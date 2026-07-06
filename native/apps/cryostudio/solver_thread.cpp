// ============================================================================================
// solver_thread.cpp — see solver_thread.hpp.
// ============================================================================================
#include "solver_thread.hpp"

#include <utility>

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/cycle/cycle.hpp"  // solveSystem (pulls cryo_cycle/cryo_props — CoolProp lane only)
#endif

namespace cryostudio {

SolverThread::SolverThread() { worker_ = std::thread([this] { run(); }); }

SolverThread::~SolverThread() {
  {
    std::lock_guard<std::mutex> lk(m_);
    stop_ = true;
  }
  cv_.notify_one();
  if (worker_.joinable()) worker_.join();
}

// -- plate mailbox (N3.3) — UNCHANGED --------------------------------------------------------
void SolverThread::submit(cryo::PlateSimInput input, std::optional<cryo::SatTable> table,
                          std::string label) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingInput_ = std::move(input);
    pendingTable_ = std::move(table);
    pendingLabel_ = std::move(label);
    hasJob_ = true;  // coalesce: overwrite any prior not-yet-started job
  }
  cv_.notify_one();
}

std::optional<SolverThread::Done> SolverThread::takeResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasResult_) return std::nullopt;
  hasResult_ = false;
  Done d{std::move(doneResult_), std::move(doneLabel_)};
  doneResult_.reset();
  return d;
}

// -- cycle mailbox (N5.1) --------------------------------------------------------------------
void SolverThread::submitCycle(cryo::SystemSpec spec, std::vector<std::string> domesWanted,
                               std::string label) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingSpec_ = std::move(spec);
    pendingDomes_ = std::move(domesWanted);
    pendingCycleLabel_ = std::move(label);
    hasCycleJob_ = true;  // coalesce: overwrite any prior not-yet-started cycle job
  }
  cv_.notify_one();
}

std::optional<SolverThread::CycleDone> SolverThread::takeCycleResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasCycleResult_) return std::nullopt;
  hasCycleResult_ = false;
  CycleDone d{std::move(doneCycleResult_), std::move(doneCycleDomes_), std::move(doneCycleLabel_)};
  doneCycleResult_.reset();
  doneCycleDomes_.clear();
  return d;
}

// -- boot / fluids (N5.1) --------------------------------------------------------------------
void SolverThread::submitBoot() {
  {
    std::lock_guard<std::mutex> lk(m_);
    hasBootJob_ = true;
  }
  cv_.notify_one();
}

std::optional<SolverThread::BootDone> SolverThread::takeFluids() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasFluids_) return std::nullopt;
  hasFluids_ = false;
  BootDone d = std::move(doneFluids_);
  doneFluids_ = BootDone{};
  return d;
}

std::string SolverThread::note() const {
  std::lock_guard<std::mutex> lk(noteM_);
  return note_;
}

// Lazily create the thread-confined props backend (worker thread only). One attempt: a throw is
// recorded and never retried (matches buildE1Table's once-per-process backend). Returns nullptr
// when built without CoolProp or if creation threw.
cryo::PropsAPI* SolverThread::props() {
#ifdef CRYO_HAVE_COOLPROP
  if (!propsTried_) {
    propsTried_ = true;
    try {
      props_ = cryo::makeCoolPropBackend();
    } catch (...) {
      props_.reset();  // leave nullptr — callers publish an error-shaped result
    }
  }
  return props_.get();
#else
  propsTried_ = true;
  return nullptr;
#endif
}

void SolverThread::run() {
  for (;;) {
    // Snapshot which job(s) to run this wake. A cycle and a plate job may both be pending; run
    // cycle first, then plate — each is idempotent so order is immaterial. A boot job is a
    // fluids fetch that piggybacks on the same backend.
    bool doBoot = false;
    bool doCycle = false;
    bool doPlate = false;

    cryo::PlateSimInput plateJob;
    std::optional<cryo::SatTable> plateTable;
    std::string plateLabel;

    cryo::SystemSpec cycleSpec;
    std::vector<std::string> cycleDomes;
    std::string cycleLabel;
    {
      std::unique_lock<std::mutex> lk(m_);
      cv_.wait(lk, [this] { return stop_ || hasJob_ || hasCycleJob_ || hasBootJob_; });
      if (stop_) return;
      if (hasBootJob_) {
        doBoot = true;
        hasBootJob_ = false;
      }
      if (hasCycleJob_) {
        doCycle = true;
        cycleSpec = std::move(pendingSpec_);
        cycleDomes = std::move(pendingDomes_);
        cycleLabel = std::move(pendingCycleLabel_);
        hasCycleJob_ = false;
      }
      if (hasJob_) {
        doPlate = true;
        plateJob = std::move(pendingInput_);
        plateTable = std::move(pendingTable_);
        plateLabel = std::move(pendingLabel_);
        hasJob_ = false;
      }
    }

    busy_.store(true, std::memory_order_relaxed);

    // ---- boot: publish the curated fluid list once -----------------------------------------
    if (doBoot) {
      BootDone bd;
      cryo::PropsAPI* p = props();
      if (p != nullptr) {
        try {
          bd.fluids = p->fluids();
          bd.ok = true;
        } catch (const std::exception& e) {
          bd.ok = false;
          bd.error = std::string("fluids() failed: ") + e.what();
        }
      } else {
        bd.ok = false;
        bd.error = "engine unavailable (build with CRYO_BUILD_COOLPROP=ON)";
      }
      std::lock_guard<std::mutex> lk(m_);
      doneFluids_ = std::move(bd);
      hasFluids_ = true;
    }

    // ---- cycle: solveSystem + fetch missing domes ------------------------------------------
    if (doCycle) {
      auto result = std::make_shared<cryo::SystemResult>();
      std::map<std::string, cryo::SaturationDome> outDomes;
#ifdef CRYO_HAVE_COOLPROP
      cryo::PropsAPI* p = props();
      if (p != nullptr) {
        progress_.store(-1.0, std::memory_order_relaxed);
        {
          std::lock_guard<std::mutex> lk(noteM_);
          note_ = "solving cycle...";
        }
        *result = cryo::cycle::solveSystem(cycleSpec, *p);
        // Fetch the wanted domes not already cached this session (mirrors web runCycle: cached,
        // per-dome failure non-fatal — skip it, the Results view handles absence).
        for (const std::string& fluid : cycleDomes) {
          auto it = domeCache_.find(fluid);
          if (it == domeCache_.end()) {
            try {
              cryo::SaturationDome dome = p->saturationDome(fluid);
              it = domeCache_.emplace(fluid, std::move(dome)).first;
            } catch (...) {
              continue;  // per-dome failure is non-fatal
            }
          }
          outDomes.emplace(fluid, it->second);
        }
      } else {
        result->ok = false;
        result->error =
            "cycle engine unavailable — this shell was built without CoolProp. Rebuild with "
            "CRYO_BUILD_COOLPROP=ON to run the cycle solve.";
      }
#else
      result->ok = false;
      result->error =
          "cycle engine unavailable — this shell was built without CoolProp. Rebuild with "
          "CRYO_BUILD_COOLPROP=ON to run the cycle solve.";
      (void)cycleSpec;
      (void)cycleDomes;
#endif
      std::lock_guard<std::mutex> lk(m_);
      doneCycleResult_ = std::move(result);
      doneCycleDomes_ = std::move(outDomes);
      doneCycleLabel_ = std::move(cycleLabel);
      hasCycleResult_ = true;
    }

    // ---- plate: simulatePlate (N3.3 path — UNCHANGED) --------------------------------------
    if (doPlate) {
      progress_.store(-1.0, std::memory_order_relaxed);
      auto onProgress = [this](std::optional<double> pct, const std::string& msg) {
        progress_.store(pct.value_or(-1.0), std::memory_order_relaxed);
        std::lock_guard<std::mutex> lk(noteM_);
        note_ = msg;
      };

      auto result = std::make_shared<cryo::PlateSimResult>(
          cryo::plate::simulatePlate(plateJob, plateTable, nullptr, onProgress));

      std::lock_guard<std::mutex> lk(m_);
      doneResult_ = std::move(result);
      doneLabel_ = std::move(plateLabel);
      hasResult_ = true;
    }

    busy_.store(false, std::memory_order_relaxed);
  }
}

}  // namespace cryostudio
