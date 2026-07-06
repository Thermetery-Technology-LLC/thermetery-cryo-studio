// ============================================================================================
// solver_thread.cpp — see solver_thread.hpp.
// ============================================================================================
#include "solver_thread.hpp"

#include <utility>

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

std::string SolverThread::note() const {
  std::lock_guard<std::mutex> lk(noteM_);
  return note_;
}

void SolverThread::run() {
  for (;;) {
    cryo::PlateSimInput job;
    std::optional<cryo::SatTable> table;
    std::string label;
    {
      std::unique_lock<std::mutex> lk(m_);
      cv_.wait(lk, [this] { return stop_ || hasJob_; });
      if (stop_) return;
      job = std::move(pendingInput_);
      table = std::move(pendingTable_);
      label = std::move(pendingLabel_);
      hasJob_ = false;
    }

    busy_.store(true, std::memory_order_relaxed);
    progress_.store(-1.0, std::memory_order_relaxed);
    auto onProgress = [this](std::optional<double> pct, const std::string& msg) {
      progress_.store(pct.value_or(-1.0), std::memory_order_relaxed);
      std::lock_guard<std::mutex> lk(noteM_);
      note_ = msg;
    };

    auto result = std::make_shared<cryo::PlateSimResult>(
        cryo::plate::simulatePlate(job, table, nullptr, onProgress));

    {
      std::lock_guard<std::mutex> lk(m_);
      doneResult_ = std::move(result);
      doneLabel_ = std::move(label);
      hasResult_ = true;
    }
    busy_.store(false, std::memory_order_relaxed);
  }
}

}  // namespace cryostudio
