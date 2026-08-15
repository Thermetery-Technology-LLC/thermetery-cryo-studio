// ============================================================================================
// floodfill.hpp — component exclusion for buildTopology (assemble.cpp): the SERIAL byte
// contract, and the parallel fast path that reproduces it bit for bit.
//
// WHAT THE FLOOD FILL ACTUALLY DECIDES. buildTopology labels the 6-connected components of the
// solid mask and accumulates, per component, a running `rSum` of the per-cell Σ h·A in DFS POP
// ORDER. Neither the component ids nor rSum ever leave that function — the ONLY thing the rest
// of assembly reads out of it is the per-cell predicate
//
//     keep[idx]  ==  solid[idx] != 0  &&  compRobin[comp[idx]] > 0
//
// i.e. WHICH CELLS SURVIVE component exclusion. `active`, `n`, `excludedSolidCells`,
// `activeIdx`, `deg` and `nbTable` are pure functions of that mask (and of the mask alone), so
// `keep` IS the whole byte contract of this pass. Both entry points below produce exactly it,
// and assemble.cpp's renumbering consumes it.
//
// WHY rSum's ORDER IS LOAD-BEARING — AND EXACTLY WHEN IT IS NOT. rSum is a running FP sum, so
// re-associating it can move its bits, and a moved bit can flip `> 0` — that is why a previous
// parallelization arc refused to touch this pass, and the refusal was right FOR THE GENERAL
// INPUT. It is not right for every input, and the difference is a pure function of the INPUT:
//
//   LEMMA. If every addend of a sum is a double in [0, +inf] (or −0.0) — never NaN, never
//   strictly negative — then, in ANY association order, `sum > 0` iff SOME addend is > 0.
//     * No NaN can appear: NaN needs a NaN input or (+inf) + (−inf), and neither exists here.
//     * Round-to-nearest is monotone and a + b >= a exactly for b >= 0, so fl(a + b) >= a: the
//       running sum never decreases and never falls below its largest addend. Some addend > 0
//       therefore forces sum >= that addend > 0.
//     * If every addend is ±0, every partial sum is ±0 ((−0.0) + (−0.0) = −0.0,
//       (−0.0) + (+0.0) = +0.0), and `> 0` is false for both.
//   The right-hand side is a boolean OR over the addends: invariant under traversal order,
//   under component-id assignment, and under thread count.
//
// The flood fill sums per-cell Σ h·A, and each of those is itself a sum of per-face `f.h·area`.
// So applying the lemma twice: when every Robin face's addend satisfies `f.h * area >= 0.0`
// (robinExclusionOrderInert below — a pure function of `robin` and `dx`, so determinism-in-input
// is preserved), a component's exclusion verdict collapses to
//
//     compRobin[c] > 0   <=>   some Robin face on some cell of component c has f.h·area > 0
//
// and the ORDER — DFS pop order, seed order, block partition, thread count — becomes INERT. The
// fast path computes exactly that OR, never forming rSum at all; the serial path stays for
// every other input (any negative h, and any h·area that is NaN — e.g. an infinite h against a
// zero dx), where the cancellation the lemma rules out really can decide the verdict.
//
// Note −0.0 passes the gate deliberately: it is admitted (`−0.0 >= 0.0` is true), it can only
// arise from h = −0.0 or from a negative h against a zero area, and in both cases the lemma's
// third bullet gives the serial path `rSum > 0 == false` and the fast path `addend > 0 == false`
// — the same verdict. The gate keys on the PRODUCT, not on h, for the same reason
// AssemblyTopology::robinHZero does: a subnormal h whose product underflows is a zero addend,
// and an infinite h against a zero area is a NaN one.
//
// THE PARALLEL SCHEME (fast path). One BlockedFor partition of [0, total), three dispatches
// through ONE pool:
//   (1) a per-cell descriptor byte — "solid", the six "in-grid solid neighbour" bits, and
//       (folded in afterwards, over faces) "carries a positive Robin addend". This is what
//       removes the three 64-bit divisions per DFS pop that dominate the serial fill; the DFS
//       then reads one byte and walks set bits.
//   (2) a BLOCK-LOCAL flood fill: each block labels only cells inside its own [lo, hi) and ORs
//       the hot bit into a per-block, per-local-component flag. Writes are confined to the
//       block's own index range, so the label array is partitioned, not shared.
//   (3) after a serial boundary merge (below), a per-cell `keep` write.
// Between (2) and (3), serially: the per-block local-component counts are prefix-summed in
// ASCENDING BLOCK ORDER (parallel.hpp's ordered-concatenation contract) into one global id
// space, and the components a cut split apart are re-joined by union-find over the CROSS-CUT
// EDGES only. Every edge (a, a+s) severed by a cut at p has s in {1, nx, nx·ny} and a >= p − s,
// so the merge visits nx·ny + nx + 1 candidate pairs per cut and provably misses none. Finally
// the hot flags are folded onto union-find roots — a boolean OR again.
//
// WHY THE BYTES CANNOT MOVE. The 6-connected partition of a mask is a mathematical invariant:
// every correct labeling agrees on it, whatever the seed order or the block decomposition. The
// per-component verdict is a boolean OR over that partition's members. `keep` is therefore a
// pure function of (solid, which cells carry a positive Robin addend) — thread count, block
// count and traversal order are unobservable in it, which is D-N5 for this pass. The internal
// ids DO vary with width; they are never read after the fold.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "cryo/conduction.hpp"
#include "parallel.hpp"

namespace cryo::conduction {

/// True ⇔ every Robin face's exclusion addend `f.h * area` is a non-NaN double >= 0, so the
/// flood fill's accumulation ORDER cannot change any component's `> 0` verdict (header lemma).
/// A pure function of `robin` and `area` — the fast-path choice is therefore determined by the
/// INPUT alone, never by scheduling.
inline bool robinExclusionOrderInert(const std::vector<RobinFace>& robin, double area) {
  for (const RobinFace& f : robin) {
    // Deliberately `!(x >= 0.0)`, not `x < 0.0`: this rejects a NaN product too.
    if (!(f.h * area >= 0.0)) return false;
  }
  return true;
}

/// The ORIGINAL serial flood fill, arithmetic verbatim: dense per-cell Σ h·A in Robin face
/// order, DFS with an explicit stack, `rSum` accumulated in pop order, one component id per
/// seed in ascending grid order. Fills `keep` (length nx·ny·nz) with the exclusion verdict.
///
/// This is the path every input takes whose addends the header lemma does not cover, and it is
/// the reference the parallel path is gated against. Do not "clean it up": its pop order is the
/// byte contract.
inline void componentKeepSerial(int64_t nx, int64_t ny, int64_t nz,
                                const std::vector<uint8_t>& solid,
                                const std::vector<RobinFace>& robin, double area,
                                std::vector<uint8_t>& keep) {
  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;

  // --- per-cell Robin accumulation -----------------------------------------
  // Dense (cell → Σ h·A) instead of a hash map. The flood fill below reads this once per solid
  // cell, and the accumulation order is Robin face order, so every cell's Σ h·A double is
  // bit-equal to the map-based original and so is every rSum built from them. Zero-initialized,
  // so an absent cell reads exactly 0.0, matching the map's miss branch. Indexing is unguarded
  // exactly as assembleValues' `active[f.cell]` already is: an out-of-range Robin cell is a
  // caller bug on both paths.
  std::vector<double> sumHA(static_cast<size_t>(total), 0.0);  // cell → Σ h·A
  for (const auto& f : robin) sumHA[static_cast<size_t>(f.cell)] += f.h * area;

  // --- connected components; keep only those with Robin coupling ------------
  // comp: -1 void/unvisited; otherwise component id.
  std::vector<int32_t> comp(static_cast<size_t>(total), -1);
  std::vector<double> compRobin;
  std::vector<int64_t> stack;
  int32_t nComp = 0;
  for (int64_t s = 0; s < total; s++) {
    if (solid[static_cast<size_t>(s)] == 0 || comp[static_cast<size_t>(s)] != -1) continue;
    const int32_t c = nComp++;
    double rSum = 0;
    comp[static_cast<size_t>(s)] = c;
    stack.push_back(s);
    while (!stack.empty()) {
      const int64_t idx = stack.back();
      stack.pop_back();
      rSum += sumHA[static_cast<size_t>(idx)];
      const int64_t i = idx % nx;
      const int64_t j = ((idx - i) / nx) % ny;
      const int64_t kk = (idx - i - nx * j) / nxny;
      const int64_t nbs[6] = {
          i > 0 ? idx - 1 : -1,       i < nx - 1 ? idx + 1 : -1,
          j > 0 ? idx - nx : -1,      j < ny - 1 ? idx + nx : -1,
          kk > 0 ? idx - nxny : -1,   kk < nz - 1 ? idx + nxny : -1,
      };
      for (int d = 0; d < 6; d++) {
        const int64_t nb = nbs[d];
        if (nb >= 0 && solid[static_cast<size_t>(nb)] == 1 && comp[static_cast<size_t>(nb)] == -1) {
          comp[static_cast<size_t>(nb)] = c;
          stack.push_back(nb);
        }
      }
    }
    compRobin.push_back(rSum);
  }

  // --- materialize the verdict ----------------------------------------------
  // Exactly the expression the renumbering loop used to evaluate inline. Splitting it out is
  // what lets the renumbering read ONE mask and stay ignorant of which fill produced it.
  keep.assign(static_cast<size_t>(total), 0);
  for (int64_t idx = 0; idx < total; idx++) {
    if (solid[static_cast<size_t>(idx)] == 0) continue;
    if (compRobin[static_cast<size_t>(comp[static_cast<size_t>(idx)])] > 0)
      keep[static_cast<size_t>(idx)] = 1;
  }
}

/// The parallel fast path. Produces the identical `keep` mask componentKeepSerial produces,
/// PROVIDED robinExclusionOrderInert(robin, area) — the caller must check that first.
///
/// Returns false, having written nothing useful, iff it DECLINES: some mask byte is neither 0
/// nor 1. The serial fill treats such a byte asymmetrically (a cell is a seed when
/// `solid[s] != 0` but is only entered as a neighbour when `solid[nb] == 1`), which makes its
/// adjacency non-symmetric and its answer seed-order dependent — there is then no "component
/// partition" for a union-find to agree with. conduction.hpp's mask contract is 0/1 so no
/// production input can reach this, but the check costs one compare inside a sweep that is
/// already reading every mask byte, and it is what makes the byte claim unconditional rather
/// than contract-conditional. The caller falls back to componentKeepSerial.
///
/// `grain` is BlockedFor's inline-below threshold, forwarded verbatim — a performance knob (and
/// the seam the ctest uses to force a real multi-block partition onto a small rig). It cannot
/// change the result; that is the whole point of the header argument.
inline bool componentKeepParallel(int64_t nx, int64_t ny, int64_t nz,
                                  const std::vector<uint8_t>& solid,
                                  const std::vector<RobinFace>& robin, double area,
                                  std::vector<uint8_t>& keep,
                                  std::size_t grain = kParallelGrain) {
  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;
  // Signed strides for the six neighbour directions, in the −x/+x/−y/+y/−z/+z order the
  // descriptor bits (and the rest of assembly) use.
  const int64_t step[6] = {-1, 1, -nx, nx, -nxny, nxny};
  constexpr uint8_t kSolid = 0x40;  ///< bit 6: this cell is solid.
  constexpr uint8_t kHot = 0x80;    ///< bit 7: this cell carries a Robin face with h·area > 0.

  BlockedFor sweep(static_cast<size_t>(total), grain);
  const std::size_t nBlocks = sweep.blocks();

  // ---- (1) per-cell descriptor ---------------------------------------------
  // Bits 0..5 mark the neighbours the serial fill would traverse (in-grid AND `solid[nb] == 1`,
  // its exact test); bit 6 marks a seed (`solid[s] != 0`, its exact test). One byte per grid
  // cell replaces both the six neighbour loads and the three 64-bit divisions the serial pop
  // does per cell — those divisions are ~all of its 33 ns/cell. Elementwise in idx, so the
  // partition is invisible; the (i, j, k) odometer is seeded per block exactly as the
  // neighbour-table sweep in assemble.cpp seeds its own.
  std::vector<uint8_t> desc(static_cast<size_t>(total), 0);
  std::vector<uint8_t> blockBinary(nBlocks, uint8_t{1});  // per-block "mask bytes were all 0/1"
  sweep.run([&](std::size_t b, std::size_t lo, std::size_t hi) {
    int64_t ii = static_cast<int64_t>(lo) % nx;
    int64_t jj = (static_cast<int64_t>(lo) / nx) % ny;
    int64_t kkk = static_cast<int64_t>(lo) / nxny;
    uint8_t binary = 1;
    for (int64_t idx = static_cast<int64_t>(lo); idx < static_cast<int64_t>(hi); idx++) {
      const int64_t i = ii, j = jj, kk = kkk;
      if (++ii == nx) {  // advance BEFORE the skip so `continue` cannot desync the odometer
        ii = 0;
        if (++jj == ny) {
          jj = 0;
          ++kkk;
        }
      }
      const uint8_t sv = solid[static_cast<size_t>(idx)];
      if (sv > 1) binary = 0;
      if (sv == 0) continue;
      uint8_t d = kSolid;
      const int64_t nbs[6] = {
          i > 0 ? idx - 1 : -1,       i < nx - 1 ? idx + 1 : -1,
          j > 0 ? idx - nx : -1,      j < ny - 1 ? idx + nx : -1,
          kk > 0 ? idx - nxny : -1,   kk < nz - 1 ? idx + nxny : -1,
      };
      for (int dd = 0; dd < 6; dd++) {
        const int64_t nb = nbs[dd];
        if (nb >= 0 && solid[static_cast<size_t>(nb)] == 1)
          d = static_cast<uint8_t>(d | (1u << dd));
      }
      desc[static_cast<size_t>(idx)] = d;
    }
    blockBinary[b] = binary;
  });
  for (std::size_t b = 0; b < nBlocks; b++)
    if (blockBinary[b] == 0) return false;  // non-0/1 mask byte: decline, see the doc comment

  // Fold the exclusion seeds in over FACES (O(faces), and an idempotent OR, so no order). A
  // face on a VOID cell sets a bit nothing ever reads — the fill only enters cells through
  // kSolid — which is exactly how the serial path's sumHA entry on a void cell behaves.
  for (const auto& f : robin) {
    if (f.h * area > 0.0)
      desc[static_cast<size_t>(f.cell)] = static_cast<uint8_t>(desc[static_cast<size_t>(f.cell)] |
                                                               kHot);
  }

  // ---- (2) block-local flood fill ------------------------------------------
  // Each block labels ONLY cells inside its own [lo, hi): the neighbour walk drops any step
  // that leaves the range, so `lab` is partitioned across threads (each index written by
  // exactly one block) and needs no synchronization. Per-block, per-local-component hot flags
  // ride in a per-block vector — parallel.hpp's "accumulate into per-block slots" form.
  std::vector<int32_t> lab(static_cast<size_t>(total), -1);
  std::vector<std::vector<uint8_t>> blockHot(nBlocks);
  sweep.run([&](std::size_t b, std::size_t lo, std::size_t hi) {
    std::vector<uint8_t>& hots = blockHot[b];
    std::vector<int64_t> stack;
    for (int64_t s = static_cast<int64_t>(lo); s < static_cast<int64_t>(hi); s++) {
      if ((desc[static_cast<size_t>(s)] & kSolid) == 0) continue;
      if (lab[static_cast<size_t>(s)] != -1) continue;
      const int32_t c = static_cast<int32_t>(hots.size());
      uint8_t hot = 0;
      lab[static_cast<size_t>(s)] = c;
      stack.push_back(s);
      while (!stack.empty()) {
        const int64_t idx = stack.back();
        stack.pop_back();
        const uint8_t d = desc[static_cast<size_t>(idx)];
        hot = static_cast<uint8_t>(hot | (d >> 7));  // bit 7 is kHot
        for (int dd = 0; dd < 6; dd++) {
          if ((d & (1u << dd)) == 0) continue;
          const int64_t nb = idx + step[dd];
          if (nb < static_cast<int64_t>(lo) || nb >= static_cast<int64_t>(hi)) continue;
          if (lab[static_cast<size_t>(nb)] != -1) continue;
          lab[static_cast<size_t>(nb)] = c;
          stack.push_back(nb);
        }
      }
      hots.push_back(hot);
    }
  });

  // ---- (3) one global id space, ascending block order ----------------------
  std::vector<int64_t> offset(nBlocks + 1, 0);
  for (std::size_t b = 0; b < nBlocks; b++)
    offset[b + 1] = offset[b] + static_cast<int64_t>(blockHot[b].size());
  const int64_t nComp = offset[nBlocks];
  std::vector<uint8_t> compHot(static_cast<size_t>(nComp), 0);
  for (std::size_t b = 0; b < nBlocks; b++)
    for (std::size_t c = 0; c < blockHot[b].size(); c++)
      compHot[static_cast<size_t>(offset[b]) + c] = blockHot[b][c];

  // ---- (4) re-join what the cuts split -------------------------------------
  // Union-find over local components, always linking to the SMALLER id, so a class's root is
  // its minimum member and the forest is a pure function of the partition it encodes.
  std::vector<int32_t> parent(static_cast<size_t>(nComp));
  for (int64_t g = 0; g < nComp; g++) parent[static_cast<size_t>(g)] = static_cast<int32_t>(g);
  auto find = [&parent](int32_t g) {
    while (parent[static_cast<size_t>(g)] != g) {  // path halving
      parent[static_cast<size_t>(g)] =
          parent[static_cast<size_t>(parent[static_cast<size_t>(g)])];
      g = parent[static_cast<size_t>(g)];
    }
    return g;
  };
  // Block b owns [b·chunk, …), and `begin(1)` IS chunk — the one shape fact the merge needs to
  // map an arbitrary cell back to the block that labelled it. (Irrelevant when there is only
  // one block: there are then no cuts at all.)
  const int64_t chunk = nBlocks > 1 ? static_cast<int64_t>(sweep.begin(1)) : (total > 0 ? total : 1);

  // Each cut's boundary layer is O(nx·ny) cells and there are nBlocks−1 of them, so at the
  // widths this box runs (chunk shrinks toward nx·ny) a serial scan costs as much as the fill it
  // is there to stitch — measured: it turned a 6.3× win at width 8 into 3.7× at width 20. So the
  // SCAN rides the pool (block b takes the cut that opens it: nBlocks−1 identical work items,
  // perfectly balanced) and emits only the DISTINCT CONSECUTIVE id pairs it sees — along a cut
  // plane the same pair repeats for thousands of cells, so a one-entry memo collapses ~nx·ny
  // candidates to a handful. The union-find itself then runs serially over the concatenated
  // lists in ASCENDING BLOCK ORDER. It is order-free regardless (union-find builds the same
  // partition from any permutation of the same edge set, and that partition is all we read), but
  // an ordered fold keeps parallel.hpp's contract literal rather than merely satisfied.
  std::vector<std::vector<std::pair<int32_t, int32_t>>> blockPairs(nBlocks);
  sweep.run([&](std::size_t b, std::size_t, std::size_t) {
    if (b == 0) return;  // block 0 opens no cut
    const int64_t p = static_cast<int64_t>(sweep.begin(b));
    std::vector<std::pair<int32_t, int32_t>>& out = blockPairs[b];
    int32_t prevA = -1, prevB = -1;
    // An edge (a, a+s) is severed by this cut iff a < p <= a+s. Only the three FORWARD strides
    // exist (the reverse ones are the same edges seen from the other end), so a ranges over
    // exactly [p−s, p) per stride — nx·ny + nx + 1 candidates, and no severed edge is missed.
    for (int dd = 1; dd < 6; dd += 2) {
      const int64_t s = step[dd];
      const uint8_t bit = static_cast<uint8_t>(1u << dd);
      int64_t a = p - s > 0 ? p - s : 0;
      // Running block indices instead of `cell / chunk` per cell: a 64-bit division here costs
      // more than everything else in the loop body put together.
      int64_t ba = a / chunk, bq = (a + s) / chunk;
      int64_t endA = (ba + 1) * chunk, endQ = (bq + 1) * chunk;
      for (; a < p; a++) {
        while (a >= endA) { ba++; endA += chunk; }
        const int64_t q = a + s;
        while (q >= endQ) { bq++; endQ += chunk; }
        if ((desc[static_cast<size_t>(a)] & bit) == 0) continue;  // no traversable neighbour
        const int32_t ga =
            static_cast<int32_t>(offset[static_cast<size_t>(ba)] + lab[static_cast<size_t>(a)]);
        const int32_t gq =
            static_cast<int32_t>(offset[static_cast<size_t>(bq)] + lab[static_cast<size_t>(q)]);
        if (ga == prevA && gq == prevB) continue;  // same pair as last emitted — union is idempotent
        prevA = ga;
        prevB = gq;
        out.push_back({ga, gq});
      }
    }
  });
  for (std::size_t b = 1; b < nBlocks; b++) {
    for (const std::pair<int32_t, int32_t>& pr : blockPairs[b]) {
      int32_t ra = find(pr.first);
      int32_t rb = find(pr.second);
      if (ra == rb) continue;
      if (ra > rb) {
        const int32_t t = ra;
        ra = rb;
        rb = t;
      }
      parent[static_cast<size_t>(rb)] = ra;
    }
  }
  // Fold the hot flags onto roots (boolean OR — order-free), then read the verdict back per
  // component so the per-cell pass below is one indexed load and no find().
  std::vector<uint8_t> rootHot(static_cast<size_t>(nComp), 0);
  for (int64_t g = 0; g < nComp; g++) {
    const int32_t r = find(static_cast<int32_t>(g));
    rootHot[static_cast<size_t>(r)] =
        static_cast<uint8_t>(rootHot[static_cast<size_t>(r)] | compHot[static_cast<size_t>(g)]);
  }
  for (int64_t g = 0; g < nComp; g++)
    compHot[static_cast<size_t>(g)] = rootHot[static_cast<size_t>(find(static_cast<int32_t>(g)))];

  // ---- (5) the verdict, per cell -------------------------------------------
  // Elementwise in idx (each block reads only the ids it assigned), so the partition is
  // invisible here too. `lab[idx] < 0` is exactly `solid[idx] == 0`.
  keep.assign(static_cast<size_t>(total), 0);
  sweep.run([&](std::size_t b, std::size_t lo, std::size_t hi) {
    const int64_t off = offset[b];
    for (int64_t idx = static_cast<int64_t>(lo); idx < static_cast<int64_t>(hi); idx++) {
      const int32_t c = lab[static_cast<size_t>(idx)];
      if (c >= 0) keep[static_cast<size_t>(idx)] = compHot[static_cast<size_t>(off + c)];
    }
  });
  return true;
}

/// The dispatcher buildTopology calls: the fast path when the input makes accumulation order
/// inert, the verbatim serial fill otherwise. Byte-identical either way (see the header).
inline void componentKeep(int64_t nx, int64_t ny, int64_t nz, const std::vector<uint8_t>& solid,
                          const std::vector<RobinFace>& robin, double area,
                          std::vector<uint8_t>& keep) {
  if (robinExclusionOrderInert(robin, area) &&
      componentKeepParallel(nx, ny, nz, solid, robin, area, keep))
    return;
  componentKeepSerial(nx, ny, nz, solid, robin, area, keep);
}

}  // namespace cryo::conduction
