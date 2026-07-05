// ============================================================================================
// thread_pool.hpp — persistent std::jthread + std::latch parallel-for (D-N5).
//
// A tiny fixed-size worker pool. The ONLY parallel primitive the solver uses is `parallelFor`:
// it statically partitions [0, count) into `nThreads` contiguous chunks and runs the body on
// each chunk, blocking until all chunks finish.
//
//   * No TBB, no OpenMP — std::jthread + std::latch only (D-N5).
//   * The number of threads is fixed at construction (a solve parameter). It steers ONLY how
//     work is distributed; a correct body produces the same result for any thread count.
//   * No wall-clock reads, no pseudo-random draws, no stochastic headers — nothing that could
//     perturb results and nothing the grep-guard forbids in solver sources.
//
// Determinism note: `parallelFor` partitions the index range into contiguous halves per thread
// and each thread runs its slice sequentially in ascending index order, so which thread runs
// which slice is unobservable for pure elementwise bodies. The order-sensitive reductions do
// NOT use per-thread accumulation shape — they use the fixed K=256 block model in cg_cpu.cpp,
// which merely dispatches its 256 fixed blocks through this same partitioner. See cg_cpu.cpp.
// ============================================================================================
#pragma once

#include <cstddef>
#include <functional>
#include <latch>
#include <thread>
#include <vector>

namespace cryo::conduction {

class ThreadPool {
 public:
  explicit ThreadPool(int requested) {
    unsigned hw = std::thread::hardware_concurrency();
    unsigned n = requested > 0 ? static_cast<unsigned>(requested) : (hw > 0 ? hw : 1u);
    if (n < 1u) n = 1u;
    nThreads_ = n;
  }

  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;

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
    // Count how many blocks are non-empty so the latch has the exact count.
    std::size_t blocks = 0;
    for (std::size_t b = 0; b < B; ++b) {
      const std::size_t begin = b * chunk;
      if (begin >= count) break;
      ++blocks;
    }
    // The calling thread runs block 0; the remaining (blocks-1) run on jthreads.
    std::latch done(static_cast<std::ptrdiff_t>(blocks > 0 ? blocks - 1 : 0));
    std::vector<std::jthread> workers;
    workers.reserve(blocks > 0 ? blocks - 1 : 0);
    for (std::size_t b = 1; b < blocks; ++b) {
      const std::size_t begin = b * chunk;
      const std::size_t end = (begin + chunk < count) ? (begin + chunk) : count;
      workers.emplace_back([&body, begin, end, &done]() {
        body(begin, end);
        done.count_down();
      });
    }
    if (blocks > 0) {
      const std::size_t end0 = (chunk < count) ? chunk : count;
      body(std::size_t{0}, end0);
    }
    done.wait();
    // jthreads auto-join on destruction here.
  }

 private:
  unsigned nThreads_{1};
};

}  // namespace cryo::conduction
