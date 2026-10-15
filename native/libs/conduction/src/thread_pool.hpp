// ============================================================================================
// thread_pool.hpp — persistent std::jthread parallel-for (D-N5).
//
// A tiny fixed-size worker pool. The ONLY parallel primitive the solver uses is `parallelFor`:
// it statically partitions [0, count) into `nThreads` contiguous chunks and runs the body on
// each chunk, blocking until all chunks finish.
//
//   * No TBB, no OpenMP — std::jthread + C++20 atomic wait/notify only (D-N5). The workers are
//     spawned ONCE at construction and dispatched per call via an epoch counter; the previous
//     revision spawned fresh jthreads on every parallelFor call (~7 calls × (N−1) threads per
//     CG iteration), which cost more in thread create/join than the µs-scale bodies did in
//     arithmetic and left the machine looking single-threaded. Workers park on epoch_.wait()
//     (futex/WaitOnAddress — no spinning) between calls.
//   * The number of threads is fixed at construction (a solve parameter). It steers ONLY how
//     work is distributed; a correct body produces the same result for any thread count.
//   * No wall-clock reads, no pseudo-random draws, no stochastic headers — nothing that could
//     perturb results and nothing the grep-guard forbids in solver sources.
//
// Determinism note: `parallelFor` partitions the index range into contiguous chunks per thread
// and each thread runs its slice sequentially in ascending index order, so which thread runs
// which slice is unobservable for pure elementwise bodies. The order-sensitive reductions do
// NOT use per-thread accumulation shape — they use the fixed K=256 block model in cg_cpu.cpp,
// which merely dispatches its 256 fixed blocks through this same partitioner. The partition
// shape (chunk = ceil(count/nThreads), block b = [b·chunk, min(count,(b+1)·chunk)), calling
// thread runs block 0) is byte-for-byte the same as the pre-persistent revision. See cg_cpu.cpp.
//
// Dispatch protocol (single dispatcher, the solve thread):
//   publish job fields → pending_ = nThreads−1 → epoch_.fetch_add(release) → notify workers.
//   EVERY worker checks in for EVERY dispatched epoch — it runs block w iff w < blocks, then
//   unconditionally pending_.fetch_sub(release); the dispatcher runs block 0 inline and waits
//   for pending_ == 0. Counting the workless workers is load-bearing, not politeness: if only
//   the blocks−1 working threads gated the dispatcher, a workless worker preempted between
//   its epoch_.load and its job-field reads could observe the NEXT epoch's fields (a data
//   race on the plain job slot) and double-run a block of the next job (adversarial-review
//   finding, 2026-07-10). With all nThreads−1 counted, the dispatcher cannot republish the
//   slot until every worker — workless included — has finished touching it, so a worker
//   parked in epoch_.wait can only ever collapse epochs it had already fully checked in for.
// ============================================================================================
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <type_traits>
#include <vector>

namespace cryo::conduction {

class ThreadPool {
 public:
  /// Resolve the caller-facing thread-count convention once. Keeping the effective width
  /// observable lets a long-lived CPU backend retain its pool for `0` and an explicit count
  /// that resolve to the same width, while still rebuilding when the actual width changes.
  static unsigned effectiveThreadCount(int requested) {
    const unsigned hw = std::thread::hardware_concurrency();
    unsigned n = requested > 0 ? static_cast<unsigned>(requested) : (hw > 0 ? hw : 1u);
    return n < 1u ? 1u : n;
  }

  explicit ThreadPool(int requested) {
    nThreads_ = effectiveThreadCount(requested);
    if (nThreads_ > 1u) {
      workers_.reserve(nThreads_ - 1u);
      try {
        for (unsigned w = 1; w < nThreads_; ++w) {
          workers_.emplace_back([this, w](std::stop_token st) { workerLoop(st, w); });
        }
      } catch (...) {
        // Thread exhaustion mid-spawn: wake + stop the workers already parked (they only
        // check stop AFTER an epoch change), or the unwinding jthread dtors join forever.
        stopAndJoinWorkers();
        throw;
      }
    }
  }

  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;

  ~ThreadPool() { stopAndJoinWorkers(); }

  unsigned size() const { return nThreads_; }

  // Run `body(begin, end)` over a static contiguous partition of [0, count) across nThreads_
  // workers (block b of B covers [b*ceil(count/B), min(count, (b+1)*ceil(count/B)))), blocking
  // until every block has run. With one thread this runs inline on the calling thread. The
  // partition shape is a pure function of (count, nThreads_) — never of runtime scheduling.
  template <class Body>
  void parallelFor(std::size_t count, Body&& body) {
    if (nThreads_ <= 1u || count == 0) {
      if (count > 0) body(std::size_t{0}, count);
      return;
    }
    const std::size_t B = nThreads_;
    const std::size_t chunk = (count + B - 1) / B;  // ceil
    std::size_t blocks = 0;
    for (std::size_t b = 0; b < B; ++b) {
      if (b * chunk >= count) break;
      ++blocks;
    }
    if (blocks <= 1u) {  // a single non-empty block — nothing to dispatch
      body(std::size_t{0}, chunk < count ? chunk : count);
      return;
    }
    // Publish the job, then advance the epoch (release) so workers see a consistent snapshot.
    ctx_ = static_cast<void*>(&body);
    invoke_ = [](void* ctx, std::size_t begin, std::size_t end) {
      (*static_cast<std::remove_reference_t<Body>*>(ctx))(begin, end);
    };
    count_ = count;
    chunk_ = chunk;
    blocks_ = blocks;
    // ALL workers check in (see the dispatch-protocol note above) — not just the ones with
    // a non-empty block. This is what makes republishing the plain job slot safe.
    pending_.store(nThreads_ - 1u, std::memory_order_relaxed);
    epoch_.fetch_add(1, std::memory_order_release);
    epoch_.notify_all();
    // The calling thread runs block 0 (same split as the pre-persistent revision).
    body(std::size_t{0}, chunk < count ? chunk : count);
    // Wait until the (blocks-1) worker blocks have completed. `body` outlives this wait, so
    // the workers' ctx_ dereference is always into a live object.
    for (;;) {
      const unsigned left = pending_.load(std::memory_order_acquire);
      if (left == 0) break;
      pending_.wait(left, std::memory_order_acquire);
    }
  }

 private:
  void stopAndJoinWorkers() {
    for (std::jthread& t : workers_) t.request_stop();
    epoch_.fetch_add(1, std::memory_order_release);
    epoch_.notify_all();
    // Join HERE, while the epoch and job slot are alive, including constructor unwinding.
    // Deferring the join to member destruction can end state lifetimes before a worker exits.
    for (std::jthread& t : workers_)
      if (t.joinable()) t.join();
  }

  void workerLoop(std::stop_token st, unsigned w) {
    std::uint64_t seen = 0;
    for (;;) {
      epoch_.wait(seen, std::memory_order_acquire);
      const std::uint64_t e = epoch_.load(std::memory_order_acquire);
      if (e == seen) continue;  // spurious wake
      seen = e;
      if (st.stop_requested()) return;
      if (w < blocks_) {
        const std::size_t begin = w * chunk_;
        const std::size_t end = (begin + chunk_ < count_) ? (begin + chunk_) : count_;
        invoke_(ctx_, begin, end);
      }
      // Unconditional check-in — workless workers gate republication too (see the
      // dispatch-protocol note). Must be the LAST touch of any job state this epoch.
      if (pending_.fetch_sub(1, std::memory_order_release) == 1) pending_.notify_one();
    }
  }

  unsigned nThreads_{1};

  // Job slot — written by the dispatching thread before the epoch bump, read by workers after
  // acquiring the epoch. Valid for the duration of the parallelFor call that published it.
  void* ctx_{nullptr};
  void (*invoke_)(void*, std::size_t, std::size_t) {nullptr};
  std::size_t count_{0};
  std::size_t chunk_{0};
  std::size_t blocks_{0};

  std::atomic<std::uint64_t> epoch_{0};
  std::atomic<unsigned> pending_{0};
  // Keep workers last as an additional lifetime guarantee: they are destroyed before state.
  std::vector<std::jthread> workers_;
};

}  // namespace cryo::conduction
