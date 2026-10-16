// ThreadPool lifecycle and generation handoff regression coverage. All job records outlive
// the pool and use atomic counters, so a skipped, duplicate, or late slice is a test failure
// rather than a data race in the test itself. No floating-point computation or timing gates.
#include <array>
#include <atomic>
#include <cstddef>
#include <exception>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "golden.hpp"
#include "thread_pool.hpp"

using cryo::conduction::ThreadPool;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

struct RecordedJob {
  RecordedJob(std::size_t size, unsigned sequence) : count(size), generation(sequence), visits(size) {
    for (auto& visit : visits) visit.store(0, std::memory_order_relaxed);
  }

  void operator()(std::size_t begin, std::size_t end) {
    if (begin >= end || end > count) {
      invalidRanges.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    // Deterministic yield sites vary which slices finish first without depending on a clock.
    if ((generation + begin) % 3 == 0) std::this_thread::yield();
    for (std::size_t i = begin; i < end; ++i) {
      visits[i].fetch_add(1, std::memory_order_relaxed);
      if ((i + generation) % 127 == 0) std::this_thread::yield();
    }
  }

  bool completeExactlyOnce() const {
    if (invalidRanges.load(std::memory_order_relaxed) != 0) return false;
    for (const auto& visit : visits)
      if (visit.load(std::memory_order_relaxed) != 1) return false;
    return true;
  }

  const std::size_t count;
  const unsigned generation;
  std::vector<std::atomic<unsigned>> visits;
  std::atomic<unsigned> invalidRanges{0};
};

void generationHandoff(unsigned width) {
  // Alternate full dispatches with workless-worker dispatches and inline/empty calls. In
  // particular, count=2 on a 64-thread pool still requires EVERY worker to check in before
  // the dispatcher can publish the next job; count=257 also leaves workers idle at width=64.
  const std::array<std::size_t, 8> sizes{0, 1, 2, 257, width - 1, width + 3, 1025, 3};
  std::vector<std::unique_ptr<RecordedJob>> jobs;
  constexpr unsigned kGenerations = 128;
  jobs.reserve(kGenerations);
  for (unsigned generation = 0; generation < kGenerations; ++generation)
    jobs.push_back(std::make_unique<RecordedJob>(sizes[generation % sizes.size()], generation));

  bool completedBeforeReturn = true;
  {
    ThreadPool pool(static_cast<int>(width));
    for (auto& job : jobs) {
      pool.parallelFor(job->count, *job);
      completedBeforeReturn = job->completeExactlyOnce() && completedBeforeReturn;
    }
  }
  bool finalRecordsMatch = true;
  for (const auto& job : jobs)
    finalRecordsMatch = job->completeExactlyOnce() && finalRecordsMatch;
  const std::string label = "generation handoff (threads=" + std::to_string(width) + ")";
  check(completedBeforeReturn, label + ": every index completes exactly once before return");
  check(finalRecordsMatch, label + ": no late or duplicate writes through pool destruction");
}

void repeatedLifetime(unsigned width) {
  bool allComplete = true;
  for (unsigned repetition = 0; repetition < 12; ++repetition) {
    // Destroy some pools before any dispatch, including workers that may still be starting.
    // Other pools stop immediately after a dispatch with either many idle workers or full work.
    const std::size_t count = repetition % 3 == 0 ? 0 : (repetition % 3 == 1 ? 2 : 1025);
    RecordedJob job(count, repetition);
    {
      ThreadPool pool(static_cast<int>(width));
      if (count != 0) pool.parallelFor(count, job);
    }
    allComplete = job.completeExactlyOnce() && allComplete;
  }
  check(allComplete, "repeated startup/dispatch/shutdown (threads=" + std::to_string(width) + ")");
}

}  // namespace

int main() {
  try {
    for (unsigned width : {1u, 2u, 3u, 8u, 32u, 64u}) {
      generationHandoff(width);
      repeatedLifetime(width);
    }
  } catch (const std::exception& e) {
    fail("thread_pool_test threw", e.what());
  }
  return exitCode();
}
