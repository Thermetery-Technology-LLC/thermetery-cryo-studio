// ============================================================================================
// parallel.hpp — deterministic fixed-partition parallel-for for the O(grid) HOST passes.
//
// The D-N5 discipline the CPU solver established (thread_pool.hpp), applied outside the solver:
// voxelization, boundary-face collection, assembly, and result finalization are all O(grid)
// sweeps that ran on one thread while the GPU sat idle. They are parallelized HERE and only
// here, through one primitive, so the determinism argument is made once.
//
// The contract every caller must satisfy:
//
//   * The partition is a PURE FUNCTION of (count, width): block b of B covers
//     [b·chunk, min(count, (b+1)·chunk)) with chunk = ceil(count/B) — the same shape
//     ThreadPool::parallelFor uses, and never a function of runtime scheduling.
//   * A body either writes DISJOINTLY (each index owns its outputs — no cross-index
//     accumulation), or accumulates into PER-BLOCK slots that the caller then combines in
//     ASCENDING BLOCK ORDER. Both forms make the output a pure function of the partition, and
//     combining in ascending block order over contiguous ascending ranges reproduces the serial
//     sweep exactly — including floating-point association, which is why an ordered per-block
//     concatenation is byte-safe where a per-thread running sum would not be.
//   * A body that performs CROSS-INDEX FLOATING-POINT ACCUMULATION (one running sum over the
//     whole range) does NOT qualify and must stay serial: re-associating it changes the bits.
//     Those passes are called out at their sites.
//   * A third form, admitted 2026-08-15 with floodfill.hpp's component fill as its only current
//     user: PARTITION-DEPENDENT INTERMEDIATES projected back through a PARTITION-INVARIANT
//     function. The two forms above both keep every intermediate identical at every width; this
//     one does not even try. The block-local component ids the fill assigns, how many of them
//     there are, and which cut-crossing edges the merge sees are ALL functions of the partition
//     and all differ at different widths. What is published is `keep`, one bit per cell, and
//     that bit is a boolean OR over the 6-connected component the cell belongs to — a
//     mathematical invariant of the mask that no labeling scheme can disagree about. The
//     determinism obligation for this form is therefore stated at the OUTPUT, not the
//     intermediates: prove the published result is invariant under the partition, and prove no
//     partition-dependent intermediate leaks past the projection. A body claiming this form
//     must carry that proof at its site, because — unlike the first two — it cannot be checked
//     by inspecting the loop shape. Note also that such a body typically needs MORE THAN ONE
//     dispatch: the moment a worker reads an index another block wrote, the read must be in a
//     later run() call, since only the dispatch boundary provides the happens-before.
//
// Width comes from the same source the CPU solver uses (ThreadPool::effectiveThreadCount).
// CRYO_HOST_THREADS overrides it, latched once — a PERFORMANCE knob only: every pass dispatched
// through here is order-free across blocks, so its output is byte-identical at every width, and
// the ctest determinism gates compare exactly that (width 1 vs width N).
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdlib>

#include "thread_pool.hpp"

namespace cryo::conduction {

/// Ranges shorter than this run INLINE on the calling thread, with no pool created at all.
///
/// The threshold is set by the pool's spin-up cost, not by the body's: each BlockedFor owns its
/// own short-lived ThreadPool (see the note on hostPool below for why it cannot be cached), and
/// spawning/joining ~20 workers measures ~1 ms. A grid of a few hundred thousand cells — the
/// 0.5 mm and 1 mm sample plates, i.e. most interactive solves — runs these passes in single
/// -digit milliseconds, so it must stay entirely serial or the machinery costs more than it
/// saves. ~1 M elements is where the O(grid) passes reach ~10 ms and the spin-up disappears
/// into the noise. A pure performance knob: the output is identical either way.
inline constexpr std::size_t kParallelGrain = 1u << 20;

/// Effective host-pass width. CRYO_HOST_THREADS (>= 1) overrides the solver's default width;
/// anything else falls through to ThreadPool::effectiveThreadCount(0). Latched on first use so
/// one process cannot straddle two widths mid-run.
inline unsigned hostParallelWidth() {
  static const unsigned width = [] {
    if (const char* env = std::getenv("CRYO_HOST_THREADS"); env != nullptr && env[0] != '\0') {
      const long v = std::strtol(env, nullptr, 10);
      if (v >= 1) return static_cast<unsigned>(v);
    }
    return ThreadPool::effectiveThreadCount(0);
  }();
  return width;
}

/// One deterministic blocked sweep over [0, count).
///
/// Construct it, read `blocks()` to size any per-block accumulator, then `run(body)` with
/// `body(block, begin, end)`. The block ranges are available before the run (`begin`/`end`), so
/// a caller can pre-size per-block output buffers exactly.
///
/// LIFETIME — why the pool is per-object and not cached (deadlock found 2026-08-14, keep it
/// this way). Caching the pool in a `thread_local` is the obvious optimization and it HANGS the
/// app: winpthreads dispatches a thread's TLS destructors from inside `pthread_create_wrapper`
/// while holding its internal thread-registry lock, so a pooled ThreadPool destructor running
/// there does `pthread_join` on workers that are themselves blocked in `pthread_create_wrapper`
/// waiting for that same lock. Reproduced as a permanent hang of `cryostudio --plate-async`
/// (SolverThread's worker exiting, main thread joining it, ~20 half-started pool workers stuck
/// in `pthread_mutex_lock`; gate `cryostudio::plate_e2e_import`). A stack-scoped pool destructs
/// in ordinary code, never in TLS-cleanup context, so it cannot reach that state. kParallelGrain
/// pays for the resulting spin-up by keeping small grids off the pool entirely.
///
/// Contract: host-pass bodies must NEVER open another BlockedFor — the job slot is single-entry,
/// so nesting on one thread would corrupt the dispatch. No current caller nests.
class BlockedFor {
 public:
  /// `grain` is the count below which the sweep stays inline. It defaults to kParallelGrain,
  /// which is sized for a body that touches ONE grid cell; a sweep whose element is much more
  /// expensive (voxelize's per-column ray cast is ~1000× a per-cell body) amortizes the spin-up
  /// far sooner and passes its own, smaller value. It is a performance knob only.
  explicit BlockedFor(std::size_t count, std::size_t grain = kParallelGrain)
      : count_(count), pool_(count >= grain ? static_cast<int>(hostParallelWidth()) : 1) {
    if (count_ == 0) return;
    const std::size_t width = pool_.size();
    chunk_ = (count_ + width - 1) / width;  // ceil — ThreadPool::parallelFor's shape
    for (std::size_t b = 0; b < width; ++b) {
      if (b * chunk_ >= count_) break;
      ++blocks_;
    }
  }

  BlockedFor(const BlockedFor&) = delete;
  BlockedFor& operator=(const BlockedFor&) = delete;

  /// Number of NON-EMPTY blocks (0 when count == 0).
  std::size_t blocks() const { return blocks_; }
  std::size_t begin(std::size_t block) const { return block * chunk_; }
  std::size_t end(std::size_t block) const {
    const std::size_t e = block * chunk_ + chunk_;
    return e < count_ ? e : count_;
  }

  /// Invoke `body(block, begin, end)` once per non-empty block. Blocks may run concurrently and
  /// in any order — the caller's combination step, not the dispatch, defines the result order.
  template <class Body>
  void run(Body&& body) {
    if (count_ == 0) return;
    const std::size_t chunk = chunk_;
    pool_.parallelFor(count_, [&body, chunk](std::size_t b, std::size_t e) {
      body(b / chunk, b, e);
    });
  }

 private:
  std::size_t count_{0};
  ThreadPool pool_;
  std::size_t chunk_{1};
  std::size_t blocks_{0};
};

}  // namespace cryo::conduction
