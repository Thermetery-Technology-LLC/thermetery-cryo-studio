// ============================================================================================
// solver_thread.hpp — N3.3: run the CHT solve OFF the UI thread.
//
// A single dedicated worker thread pulls the latest submitted PlateSimInput from a coalescing
// mailbox (newest job wins — rapid param edits don't pile up N solves), runs simulatePlate, and
// publishes the result as shared_ptr<const PlateSimResult>. The UI thread polls takeResult() once
// per frame and does the GPU field upload itself — the solver thread NEVER touches Vulkan (the
// only cross-thread payload is a CPU-side result). Progress (pct + note) is published atomically
// for a status/spinner.
//
// The worker runs simulatePlate single-threaded (default backend), so results stay deterministic
// (no thread-count variance). Mid-solve cancellation is not offered yet — simulatePlate takes no
// cancel token; coalescing keeps the queue bounded to one pending job, which is what interactive
// editing needs. A cancel token at the outer-loop boundary is a later plate-lib refinement.
// ============================================================================================
#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "cryo/plate/simulate.hpp"

namespace cryostudio {

class SolverThread {
 public:
  SolverThread();
  ~SolverThread();
  SolverThread(const SolverThread&) = delete;
  SolverThread& operator=(const SolverThread&) = delete;

  // Submit a job (UI thread). Coalescing: replaces any not-yet-started pending job. `table` is the
  // E1 saturation table (nullopt ⇒ E0). `label` is a status prefix echoed back with the result.
  void submit(cryo::PlateSimInput input, std::optional<cryo::SatTable> table, std::string label);

  struct Done {
    std::shared_ptr<const cryo::PlateSimResult> result;
    std::string label;
  };
  // Poll (UI thread): the most recently finished solve since the last call, or nullopt. Clears
  // the ready flag so each finished solve is returned exactly once.
  std::optional<Done> takeResult();

  bool busy() const { return busy_.load(std::memory_order_relaxed); }
  // Last reported progress fraction in [0,1], or -1 when unknown/indeterminate.
  double progress() const { return progress_.load(std::memory_order_relaxed); }
  std::string note() const;  // last progress note (copied under lock)

 private:
  void run();

  std::thread worker_;
  mutable std::mutex m_;  // guards the mailbox + the done slot
  std::condition_variable cv_;
  bool stop_{false};
  bool hasJob_{false};
  cryo::PlateSimInput pendingInput_;
  std::optional<cryo::SatTable> pendingTable_;
  std::string pendingLabel_;
  bool hasResult_{false};
  std::shared_ptr<const cryo::PlateSimResult> doneResult_;
  std::string doneLabel_;

  std::atomic<bool> busy_{false};
  std::atomic<double> progress_{-1.0};
  mutable std::mutex noteM_;  // guards note_ (updated from the worker, read from UI)
  std::string note_;
};

}  // namespace cryostudio
