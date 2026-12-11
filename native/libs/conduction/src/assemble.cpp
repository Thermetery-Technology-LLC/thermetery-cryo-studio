// ============================================================================================
// assemble.cpp — port of the fdm.ts assembly (front half of solveConduction).
// Same names, same constants, same arithmetic association. Section-anchor comments preserved.
//
// Factored (byte-neutral) into buildTopology() + assembleValues() so AssemblyCache can reuse
// the O(total)-grid topology passes across solves whose Robin/Neumann/warm-start VALUES moved
// but whose topology did not (the coupled Picard ladder). FP-identity discipline:
//   * per-cell Robin sums accumulate in Robin face order — exactly the order the map-based
//     original accumulated each cell's entry, so every ΣhA / ΣhATf double is bit-equal;
//   * diag stays the two-term `G·deg + ΣhA` add; the E9 mass add and the Neumann adds keep
//     their original positions in the accumulation chain;
//   * x0's conductance-weighted mean runs the verbatim original loop.
// The topology half keeps the original flood-fill arithmetic (per-cell Σh·A added in the same
// DFS pop order) so component exclusion is bit-equal for ANY input, including pathological
// negative-h faces (which are simply never cached — their exclusion verdict depends on h
// magnitudes, not the cell set). Since the parallel fast path landed (below) that sentence
// describes the SLOW path, which every such input still takes verbatim; the fast path reaches
// the same verdict without forming rSum at all.
//
// HOST PARALLELISM (perf, byte-neutral). Assembly was the largest single-threaded block in a
// GPU-backed solve: ~2.9 s of the ~4.9 s wall time of a cold 25.5 M-cell plate solve, while the
// device idled. Two changes, neither of which moves a bit:
//   * the per-cell Σh·A lookup the component flood fill performs ONCE PER SOLID CELL moved from
//     an unordered_map to a dense per-cell array. Same values, filled in the same Robin-face
//     order, so every rSum sees the identical addend sequence — but one predictable load
//     instead of a hash probe (~2× on the flood fill at grid scale). NOTE this bullet is
//     history: that dense array now lives in floodfill.hpp's SERIAL fill, which is the only
//     path that still forms per-cell Σh·A at all. The fast path never builds it.
//   * the neighbor-table/degree sweep and the value half's two O(n) elementwise loops run
//     through parallel.hpp's fixed partition. Every one of them writes DISJOINTLY (index m owns
//     diag[m], b[m], x0[m], deg[m], nbTable[6m..6m+5]) — no cross-index accumulation — so the
//     result is a pure function of the partition and byte-identical at every width.
// What stays SERIAL, deliberately: the active renumbering (a sequential rank), and every
// per-FACE/per-SOURCE accumulation loop (the value half's Robin walk, hAll/hTAll, the Neumann
// RHS scatter), which are cross-cell FP sums in face order and are O(faces) — cheap enough that
// the risk buys nothing.
//
// THE COMPONENT FLOOD FILL (perf, byte-neutral) — this list used to name it as the largest
// deliberately-serial block, on the grounds that its rSum is one running FP sum in DFS pop
// order and re-associating it would change the bits for negative-h inputs. That reasoning was
// sound but over-broad, and the fill was the largest single-threaded host block left in a cold
// solve: MEASURED 64.3 ms (34.9 ns/cell) on the 1.84 M-cell sample plate at 0.25 mm, and
// 1267 ms (44.0 ns/cell — the rate worsens with grid size, so the earlier flat-rate estimate of
// ~0.95 s understated it) on the 28.8 M-cell transient grid shape. What it actually costs is
// three 64-bit divisions per pop; what it actually DECIDES is one bit per cell — `keep`, the
// component-exclusion verdict the renumbering below reads. rSum itself never leaves the fill.
//
// The fill now lives in floodfill.hpp behind componentKeep(), which picks between two
// implementations ON THE INPUT ALONE:
//   * every Robin face satisfies `f.h · area >= 0.0` (non-NaN, non-negative — a pure function
//     of `robin` and `dx`) ⇒ the PARALLEL path. With no negative addend there is nothing to
//     cancel: a sum of such addends is > 0 iff SOME addend is > 0 (floodfill.hpp proves the
//     round-to-nearest monotonicity step), so the verdict collapses from "the bits of a running
//     sum" to a boolean OR over each component's cells. A boolean OR does not care about DFS
//     pop order, seed order, block partition, or thread count, and the 6-connected partition of
//     a mask is a mathematical invariant every correct labeling agrees on — so `keep`, and
//     therefore every downstream byte, is identical to what the serial fill produces. The path
//     is a per-cell descriptor byte (kills the divisions), a block-local fill through
//     parallel.hpp's fixed partition, a union-find merge over the cross-cut edges only, and a
//     per-cell verdict write.
//   * anything else — any negative h, any NaN h·area — ⇒ the VERBATIM serial fill, arithmetic
//     and pop order untouched, because there the cancellation really can decide the verdict.
// Both write the same `keep` mask, so the renumbering below is one piece of code that cannot
// tell which fill ran. The choice is a function of the input, never of scheduling, so
// determinism-in-input is preserved as strictly as before.
//
// VALUE-HALF TEMPORARIES (perf, byte-neutral). The value half used to build the per-cell Robin
// sums into two throwaway arrays (sumHA/sumHAT) and then copy them into diag/b. It now
// accumulates into diag/b directly — same loop, same face order, same association, ~400 MB less
// allocation and one fewer full read+write pass per solve at 25 M active cells. The consequence
// for anyone editing assembleValues: diag and b are LIVE ACCUMULATORS from the Robin walk
// onward, so downstream code may only `+=` into them, never `=`.
// ============================================================================================
#include "assemble.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "floodfill.hpp"
#include "parallel.hpp"

namespace cryo::conduction {

namespace {
const double kNaN = std::numeric_limits<double>::quiet_NaN();

int64_t countSolid(const std::vector<uint8_t>& solid) {
  int64_t c = 0;
  for (size_t i = 0; i < solid.size(); i++) c += solid[i];
  return c;
}
double sumPower(const std::vector<NeumannSource>& neumann) {
  double s = 0;
  for (const auto& src : neumann) s += src.Q;
  return s;
}
bool isFinite(double v) { return std::isfinite(v); }

/// A shared solid mask as a plain reference. `ConductionProblem::solid` is a shared frozen
/// buffer whose NULL state is defined to read exactly like an empty mask (conduction.hpp), so
/// every consumer below goes through here and none of them needs a null branch of its own.
const std::vector<uint8_t>& derefSolid(const std::shared_ptr<const std::vector<uint8_t>>& p) {
  static const std::vector<uint8_t> kNoSolid;
  return p ? *p : kNoSolid;
}
const std::vector<uint8_t>& solidOf(const ConductionProblem& problem) {
  return derefSolid(problem.solid);
}
}  // namespace

/// Everything assembly derives from the grid shape, the solid mask, and the Robin CELL SET
/// alone. `robinCells`/`robinHZero`/`solid` (plus the dims) are the cache key; the rest is the
/// derived topology. Immutable once built (`active`/`nbTable` are shared into every
/// AssembledSystem that reuses them).
struct AssemblyTopology {
  // ---- key ----
  int64_t nx{0}, ny{0}, nz{0};
  double dx{0.0};
  /// The caller's mask, ALIASED — not a snapshot copy. It is a frozen shared buffer
  /// (conduction.hpp), so aliasing it is sound, it keeps the bytes alive for as long as the
  /// snapshot needs them, and — the point — it lets topologyMatches answer by pointer identity
  /// instead of an O(total) byte scan when the producer hands over the same buffer again.
  std::shared_ptr<const std::vector<uint8_t>> solid;
  std::vector<int64_t> robinCells;  ///< f.cell per face, Robin order.
  std::vector<uint8_t> robinHZero;  ///< f.h·area == 0.0 per face (a VANISHED h moves topology).
  /// False ⇔ some f.h is negative or non-finite: component exclusion then depends on h
  /// magnitudes (sums can cancel), so the cell set alone is not a sound key.
  bool cacheable{true};

  // ---- derived ----
  int64_t n{0};
  std::shared_ptr<const std::vector<int32_t>> active;  ///< length total; −1 = not active.
  std::vector<int64_t> activeIdx;  ///< length n; grid idx of unknown m (ascending — m is rank).
  std::vector<uint8_t> deg;        ///< length n; active-neighbor count (0..6).
  std::shared_ptr<const std::vector<int32_t>> nbTable;  ///< length 6n.
  int64_t excludedSolidCells{0};
};

namespace {

/// The fdm.ts "no Robin faces" early return, shared by both assemble() entry points.
AssembledSystem earlyNoRobin(const ConductionProblem& problem) {
  AssembledSystem A;
  ConductionSolution sol;
  sol.ok = false;
  sol.T.assign(static_cast<size_t>(problem.nx * problem.ny * problem.nz), kNaN);
  sol.iterations = 0;
  sol.residual = kNaN;
  sol.excludedSolidCells = countSolid(solidOf(problem));
  sol.excludedPower = sumPower(problem.neumann);
  sol.error = "No Robin faces: the conduction system is singular (nothing carries heat away)";
  A.earlyOut = true;
  A.solution = std::move(sol);
  return A;
}

/// Topology half: connected-component exclusion (floodfill.hpp), active renumbering, degree +
/// neighbor table. Verbatim arithmetic from the original body.
AssemblyTopology buildTopology(const ConductionProblem& problem) {
  const int64_t nx = problem.nx;
  const int64_t ny = problem.ny;
  const int64_t nz = problem.nz;
  const double dx = problem.dx;
  const std::vector<uint8_t>& solid = solidOf(problem);
  const std::vector<RobinFace>& robin = problem.robin;

  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;

  AssemblyTopology t;
  t.nx = nx;
  t.ny = ny;
  t.nz = nz;
  t.dx = dx;
  t.solid = problem.solid;  // alias the frozen buffer; no ~25 MB snapshot copy per rebuild
  t.robinCells.reserve(robin.size());
  t.robinHZero.reserve(robin.size());
  const double area = dx * dx;
  for (const auto& f : robin) {
    t.robinCells.push_back(f.cell);
    // The exclusion sums accumulate f.h * area, so THAT product's zero-ness is the key bit —
    // a subnormal h whose product underflows to exactly 0.0 excludes just like h == 0
    // (review finding: keying on the raw h literal missed the underflow case). With all
    // terms >= 0, a per-cell sum is 0 iff every term is exactly 0, so the per-face pattern
    // fully determines the component-exclusion verdict.
    t.robinHZero.push_back(f.h * area == 0.0 ? 1 : 0);
    if (!(f.h >= 0.0)) t.cacheable = false;  // negative or NaN h
  }

  // --- degenerate mask guard -------------------------------------------------
  // conduction.hpp defines a NULL solid mask as the "no solid cells" degenerate input, and every
  // sweep below indexes solid[0..total) unguarded — so that documented input has to be answered
  // here rather than read past the end of an empty vector. Any mask SHORTER than nx·ny·nz gets
  // the same answer, for the same reason: there is no cell the sweeps could legally read.
  //
  // The answer is the one an all-void mask OF THE RIGHT LENGTH already produces: an all-(-1)
  // active map, n == 0, no excluded solid cells — which sends assembleValues to its
  // "all components excluded" early-out. BYTE-NEUTRAL for every valid input: a caller honoring
  // the length contract has solid.size() == total and never reaches this branch (a mask LONGER
  // than total is untouched too — the extra tail was always ignored).
  if (solid.size() < static_cast<size_t>(total)) {
    t.active = std::make_shared<const std::vector<int32_t>>(static_cast<size_t>(total), -1);
    t.n = 0;
    t.excludedSolidCells = 0;
    return t;
  }

  // --- connected components; keep only those with Robin coupling ------------
  // One bit per cell — "solid AND my component carries Robin coupling" — from whichever of
  // floodfill.hpp's two fills the INPUT selects. See this file's header and floodfill.hpp's for
  // why the two are byte-identical; nothing here, or below, can tell which one ran.
  std::vector<uint8_t> keep;
  componentKeep(nx, ny, nz, solid, robin, area, keep);

  // --- active-cell numbering -------------------------------------------------
  // Deliberately serial: m is a sequential rank, and the neighbor-table sweep below depends on
  // m being exactly the rank of idx in this ascending walk.
  auto active = std::make_shared<std::vector<int32_t>>(static_cast<size_t>(total), -1);
  int64_t n = 0;
  int64_t excludedSolidCells = 0;
  for (int64_t idx = 0; idx < total; idx++) {
    if (solid[static_cast<size_t>(idx)] == 0) continue;
    if (keep[static_cast<size_t>(idx)] != 0)
      (*active)[static_cast<size_t>(idx)] = static_cast<int32_t>(n++);
    else
      excludedSolidCells++;
  }
  t.excludedSolidCells = excludedSolidCells;
  t.n = n;
  if (n == 0) {
    t.active = std::move(active);
    return t;  // assembleValues produces the all-excluded early-out.
  }

  // --- neighbor table + degree (the topological half of the assembly loop) ----
  // PARALLEL over the grid sweep (the single largest topology pass after the flood fill). Every
  // write is keyed on m = active[idx], and m is unique per idx, so activeIdx[m], deg[m] and the
  // six nbTable[6m+d] slots are owned by exactly one iteration: disjoint writes, no
  // accumulation, no ordering. The serial `activeIdx.push_back(idx)` becomes an indexed store —
  // identical because m IS the rank of idx in the ascending sweep (the renumbering above
  // assigns m in ascending idx order), so the vector it fills is the same one, element for
  // element. The arithmetic per cell is untouched.
  t.activeIdx.assign(static_cast<size_t>(n), 0);
  t.deg.assign(static_cast<size_t>(n), 0);
  auto nbTable = std::make_shared<std::vector<int32_t>>(static_cast<size_t>(n * 6), -1);
  {
    const std::vector<int32_t>& act = *active;
    std::vector<int32_t>& nbt = *nbTable;
    BlockedFor sweep(static_cast<size_t>(total));
    sweep.run([&](std::size_t, std::size_t lo, std::size_t hi) {
      // (i, j, k) ride an odometer seeded once per block — three 64-bit divisions per active
      // cell would otherwise dominate this body (same lesson as faces.cpp).
      int64_t ii = static_cast<int64_t>(lo) % nx;
      int64_t jj = (static_cast<int64_t>(lo) / nx) % ny;
      int64_t kkk = static_cast<int64_t>(lo) / nxny;
      for (int64_t idx = static_cast<int64_t>(lo); idx < static_cast<int64_t>(hi); idx++) {
        const int64_t i = ii, j = jj, kk = kkk;
        if (++ii == nx) {  // advance BEFORE the skip so `continue` cannot desync the odometer
          ii = 0;
          if (++jj == ny) {
            jj = 0;
            ++kkk;
          }
        }
        const int32_t m = act[static_cast<size_t>(idx)];
        if (m < 0) continue;
        t.activeIdx[static_cast<size_t>(m)] = idx;
        int64_t deg = 0;
        const int64_t nbs[6] = {
            i > 0 ? idx - 1 : -1,       i < nx - 1 ? idx + 1 : -1,
            j > 0 ? idx - nx : -1,      j < ny - 1 ? idx + nx : -1,
            kk > 0 ? idx - nxny : -1,   kk < nz - 1 ? idx + nxny : -1,
        };
        for (int d = 0; d < 6; d++) {
          const int64_t nb = nbs[d];
          if (nb >= 0 && act[static_cast<size_t>(nb)] >= 0) {
            nbt[static_cast<size_t>(m * 6 + d)] = act[static_cast<size_t>(nb)];
            deg++;
          }
        }
        t.deg[static_cast<size_t>(m)] = static_cast<uint8_t>(deg);
      }
    });
  }
  t.active = std::move(active);
  t.nbTable = std::move(nbTable);
  return t;
}

/// Value half: diag, RHS, x0, excludedPower from the current problem VALUES over a (possibly
/// reused) topology. Accumulation orders match the original exactly — see the header note.
AssembledSystem assembleValues(const ConductionProblem& problem, const AssemblyTopology& t) {
  const std::vector<RobinFace>& robin = problem.robin;
  const std::vector<NeumannSource>& neumann = problem.neumann;
  const int64_t total = t.nx * t.ny * t.nz;

  AssembledSystem A;
  A.active = t.active;

  if (t.n == 0) {
    ConductionSolution sol;
    sol.ok = false;
    sol.T.assign(static_cast<size_t>(total), kNaN);
    sol.iterations = 0;
    sol.residual = kNaN;
    sol.excludedSolidCells = t.excludedSolidCells;
    sol.excludedPower = sumPower(neumann);
    sol.error = "No solid cells are thermally coupled to a fluid (all components excluded)";
    A.earlyOut = true;
    A.solution = std::move(sol);
    return A;
  }

  const int64_t n = t.n;
  const double dx = t.dx;
  const double area = dx * dx;
  const std::vector<int32_t>& active = *t.active;

  // --- per-active-cell Robin accumulation, IN PLACE ---------------------------
  // The Robin sums accumulate straight into the arrays that will BECOME diag and b, instead of
  // into a pair of sumHA/sumHAT temporaries that were then read once and thrown away (~400 MB
  // of allocation and a full extra read+write pass at 25 M active cells). Nothing about the
  // arithmetic moves: the loop is the same deliberately SERIAL walk in Robin FACE ORDER, so
  // every cell sees the identical addend sequence with the identical association, and the
  // arrays start at exactly the 0.0 the temporaries did.
  //
  // The hazard this creates, and the invariant that answers it: from here on diag and b are
  // LIVE accumulators. Nothing downstream may ASSIGN to them — only accumulate. The elementwise
  // pass below folds G·deg into diag with `diag[m] = G·deg[m] + diag[m]` (a read-modify-write,
  // not the old `= G·deg[m] + sumHA[m]`) and leaves b's running value alone; the E9 mass add
  // and the Neumann scatter keep their exact positions in the chain after it.
  std::vector<double> diag(static_cast<size_t>(n), 0.0);  // m → Σ h·A, then G·deg + Σ h·A (+ mC)
  std::vector<double> b(static_cast<size_t>(n), 0.0);     // m → Σ h·A·Tf (+ mC·Tⁿ + Neumann)
  for (const auto& f : robin) {
    const int32_t m = active[static_cast<size_t>(f.cell)];
    if (m >= 0) {
      diag[static_cast<size_t>(m)] += f.h * area;
      b[static_cast<size_t>(m)] += f.h * area * f.Tf;
    }
  }

  // --- assemble diag, RHS ------------------------------------------------------
  const double G = problem.k * dx;  // k·dx²/dx
  // E9/α lumped-mass backward-Euler term (D-E9-3). ACTIVE iff rhoCp > 0 && dt > 0 && prevT
  // non-empty; the mass coefficient is computed ONCE here and the per-cell adds live behind
  // the guard below — when the trio is absent/zero/empty the term is SKIPPED entirely (never
  // "+ 0.0"), so the steady result stays byte-identical. Expression shape mirrors fdm.ts
  // character-for-character (exact-FP-parity rule).
  const double rhoCp = problem.rhoCp;
  const double dtStep = problem.dt;
  // `prevT` is a shared frozen field whose ABSENT state is null OR a pointer to an empty vector
  // (conduction.hpp). The `ptr && !ptr->empty()` pair keeps the D-E9-3 absent-equivalents trio
  // exactly as it was: null and empty are indistinguishable here, so a producer wrapping a
  // possibly-empty buffer skips the term at the same times the plain-vector version did.
  const std::vector<double>* massPrevT =
      rhoCp > 0 && dtStep > 0 && problem.prevT && !problem.prevT->empty() ? problem.prevT.get()
                                                                         : nullptr;
  const double mC = massPrevT ? (rhoCp * dx * dx * dx) / dtStep : 0.0;
  // PARALLEL: strictly elementwise in m — diag[m] and b[m] are touched by exactly one iteration
  // and read by no other, so no term crosses a block boundary and the expression shape (and
  // therefore every bit) is the serial one. The Robin walk above is fully sequenced before this
  // sweep starts, so its running sums are complete when they are read here.
  //
  // diag's fold is a read-modify-write of the value the Robin walk left there: the sum on the
  // right is the SAME `G·deg[m] + Σh·A` two-term add the sumHA version wrote, one addend from a
  // register and one from memory. b is NOT reassigned — the Robin sum standing in it IS the old
  // `b[m] = sumHAT[m]`, so the E9 mass add below (and the Neumann scatter after this block)
  // land on the same running value, in the same order, that they always did.
  // E13/P1 (D-E13-6/7): the PER-FACE operator, selected iff the problem carries a per-cell k
  // and/or interface faces. The scalar fold below stays the verbatim original as a SEPARATE
  // branch (never "uniform Gf": a sum of six equal G's is not guaranteed bit-equal to G·deg).
  const bool perCellK = problem.cellK && !problem.cellK->empty();
  const bool perCellRhoCp = massPrevT && problem.cellRhoCp && !problem.cellRhoCp->empty();
  const bool perFace = perCellK || !problem.interfaces.empty();
  std::vector<double> Gf;
  std::vector<double> diagScalar;
  if (perFace) {
    diagScalar.assign(static_cast<size_t>(n), 0.0);
    const std::vector<int32_t>& nbt = *t.nbTable;
    const std::vector<double>* K = perCellK ? problem.cellK.get() : nullptr;
    const double kUniform = problem.k;
    Gf.assign(static_cast<size_t>(n) * 6, 0.0);
    // Face conductances dx·harmonic(k_a, k_b), equal k reproducing k·dx exactly. PARALLEL per m:
    // disjoint writes, and a face computed from either side yields the same double.
    {
      BlockedFor sweep(static_cast<size_t>(n));
      sweep.run([&](std::size_t, std::size_t lo, std::size_t hi) {
        for (int64_t m = static_cast<int64_t>(lo); m < static_cast<int64_t>(hi); m++) {
          const size_t base = static_cast<size_t>(m) * 6;
          const double ka =
              K ? (*K)[static_cast<size_t>(t.activeIdx[static_cast<size_t>(m)])] : kUniform;
          for (int d = 0; d < 6; d++) {
            const int32_t mb = nbt[base + static_cast<size_t>(d)];
            if (mb < 0) continue;
            const double kb =
                K ? (*K)[static_cast<size_t>(t.activeIdx[static_cast<size_t>(mb)])] : kUniform;
            const double kh = (ka == kb) ? ka : (2.0 * ka * kb) / (ka + kb);
            Gf[base + static_cast<size_t>(d)] = kh * dx;
          }
        }
      });
    }
    // Interface faces: SERIAL in list order; both half-faces take the ONE computed conductance
    // (SPD). Non-adjacent pairs, excluded cells and invalid R″ are skipped.
    for (const InterfaceFace& itf : problem.interfaces) {
      if (itf.a < 0 || itf.b < 0 || itf.a >= total || itf.b >= total) continue;
      const int32_t m = active[static_cast<size_t>(itf.a)];
      const int32_t mb = active[static_cast<size_t>(itf.b)];
      if (m < 0 || mb < 0) continue;
      if (!(itf.resistance >= 0) || !isFinite(itf.resistance)) continue;
      int d = -1;
      for (int dd = 0; dd < 6; dd++) {
        if (nbt[static_cast<size_t>(m) * 6 + static_cast<size_t>(dd)] == mb) {
          d = dd;
          break;
        }
      }
      if (d < 0) continue;
      const size_t fa = static_cast<size_t>(m) * 6 + static_cast<size_t>(d);
      const size_t fb = static_cast<size_t>(mb) * 6 + static_cast<size_t>(d ^ 1);  // opposite dir
      const double Rf = itf.resistance * 1e-6 / (dx * dx);  // K/W across one dx² face
      const double g = 1.0 / (1.0 / Gf[fa] + Rf);
      Gf[fa] = g;
      Gf[fb] = g;
    }
  }
  {
    BlockedFor sweep(static_cast<size_t>(n));
    sweep.run([&](std::size_t, std::size_t lo, std::size_t hi) {
      for (int64_t m = static_cast<int64_t>(lo); m < static_cast<int64_t>(hi); m++) {
        if (perFace) {
          // diag = Σ_f Gf in fixed face order (missing faces are exact zeros), then the Robin sum
          // the walk left in place — the same read-modify-write shape as the scalar fold.
          const size_t base = static_cast<size_t>(m) * 6;
          const double s =
              ((((Gf[base] + Gf[base + 1]) + Gf[base + 2]) + Gf[base + 3]) + Gf[base + 4]) +
              Gf[base + 5];
          const double robinSum = diag[static_cast<size_t>(m)];
          diag[static_cast<size_t>(m)] = s + robinSum;
          // The preconditioner's scalar-family diagonal (assemble.hpp): the exact scalar fold on
          // the same Robin sum, so MG/Chebyshev keep operating on a consistent SPD scalar system.
          diagScalar[static_cast<size_t>(m)] =
              G * static_cast<double>(t.deg[static_cast<size_t>(m)]) + robinSum;
        } else {
          diag[static_cast<size_t>(m)] =
              G * static_cast<double>(t.deg[static_cast<size_t>(m)]) + diag[static_cast<size_t>(m)];
        }
        if (massPrevT) {
          // E9/α (D-E9-3): diag[m] += mC; b[m] += mC·Tⁿ[idx] — SPD preserved (diag grows).
          // E13/P1 (D-E13-7): a per-cell ρcp replaces the scalar coefficient for THAT cell only.
          const int64_t idx = t.activeIdx[static_cast<size_t>(m)];
          const double mCell =
              perCellRhoCp ? ((*problem.cellRhoCp)[static_cast<size_t>(idx)] * dx * dx * dx) / dtStep
                           : mC;
          diag[static_cast<size_t>(m)] += mCell;
          if (perFace) diagScalar[static_cast<size_t>(m)] += mCell;
          b[static_cast<size_t>(m)] += mCell * (*massPrevT)[static_cast<size_t>(idx)];
        }
      }
    });
  }
  double excludedPower = 0;
  for (const auto& src : neumann) {
    const int32_t m = active[static_cast<size_t>(src.cell)];
    if (m >= 0)
      b[static_cast<size_t>(m)] += src.Q;
    else
      excludedPower += src.Q;
  }

  // --- PCG (Jacobi) init -----------------------------------------------------
  // Initial guess: conductance-weighted mean fluid temperature (constant field).
  double hAll = 0;
  double hTAll = 0;
  for (const auto& f : robin) {
    if (active[static_cast<size_t>(f.cell)] >= 0) {
      hAll += f.h * area;
      hTAll += f.h * area * f.Tf;
    }
  }
  const double x0scalar = hAll > 0 ? hTAll / hAll : 0.0;

  std::vector<double> x0(static_cast<size_t>(n), x0scalar);
  if (problem.initialT && !problem.initialT->empty()) {  // absent ⇔ null OR empty
    const std::vector<double>& init = *problem.initialT;
    // Active cells in ascending grid order — the original's idx sweep visited them in exactly
    // this order (m is the rank of its grid idx). PARALLEL: a per-m copy with no accumulation,
    // so the partition is invisible in the result. This is the warm-start path a transient
    // march takes on EVERY step.
    BlockedFor sweep(static_cast<size_t>(n));
    sweep.run([&](std::size_t, std::size_t lo, std::size_t hi) {
      for (int64_t m = static_cast<int64_t>(lo); m < static_cast<int64_t>(hi); m++) {
        const int64_t idx = t.activeIdx[static_cast<size_t>(m)];
        if (isFinite(init[static_cast<size_t>(idx)]))
          x0[static_cast<size_t>(m)] = init[static_cast<size_t>(idx)];
      }
    });
  }

  A.earlyOut = false;
  A.n = n;
  A.G = G;
  A.Gf = std::move(Gf);  // E13/P1: empty on the scalar path
  A.diagScalar = std::move(diagScalar);
  A.diag = std::move(diag);
  A.b = std::move(b);
  A.nbTable = t.nbTable;
  A.x0 = std::move(x0);
  A.excludedSolidCells = t.excludedSolidCells;
  A.excludedPower = excludedPower;
  return A;
}

/// True ⇔ `t` was built from a problem with the same grid shape, solid mask, and Robin cell
/// set (with the same h·area == 0 pattern, all h ≥ 0) — the exact inputs the topology half
/// reads. The zero test is on the PRODUCT (matching the exclusion sums), so a subnormal h
/// whose h·area underflows to 0.0 keys the same as h == 0.
///
/// The mask test is IDENTITY-FIRST. Both sides are frozen shared buffers, so one pointer that
/// compares equal to the other IS the same bytes — no scan can disagree, and the O(total)
/// compare (25 MB per solve at grid scale, on the critical path of every one of a coupled
/// ladder's ~100 rungs and every step of a transient march) is skipped outright. Distinct
/// pointers fall through to the byte-exact std::equal the cache has always run, so a producer
/// that rebuilds its mask each solve gets EXACTLY its old verdict — a hit when the bytes match,
/// a miss when they do not. Null is handled by derefSolid: null and pointer-to-empty are the
/// same empty mask, so they agree by content even though their pointers differ.
///
/// DEGENERATE MASKS (null, or shorter than nx·ny·nz — buildTopology's guard) key consistently
/// under exactly the same two tests, because the size compare is the first thing the content
/// path does: a degenerate snapshot never matches a full-length mask and vice versa (sizes
/// differ ⇒ miss ⇒ rebuild), two degenerate masks of equal length and bytes hit and describe the
/// same all-excluded topology, and two degenerate masks that merely differ in bytes take a
/// conservative miss and rebuild to the same thing. No special case is needed here.
bool topologyMatches(const AssemblyTopology& t, const ConductionProblem& problem) {
  if (!t.cacheable) return false;
  if (problem.nx != t.nx || problem.ny != t.ny || problem.nz != t.nz || problem.dx != t.dx)
    return false;
  const std::vector<RobinFace>& robin = problem.robin;
  if (robin.size() != t.robinCells.size()) return false;
  const double area = problem.dx * problem.dx;  // dx already matched t.dx above
  for (size_t i = 0; i < robin.size(); i++) {
    const RobinFace& f = robin[i];
    if (f.cell != t.robinCells[i]) return false;
    if (!(f.h >= 0.0)) return false;  // negative/NaN h: exclusion sums become h-dependent
    if ((f.h * area == 0.0) != (t.robinHZero[i] != 0)) return false;
  }
  if (problem.solid == t.solid) return true;  // same frozen buffer ⇒ same bytes, by construction
  const std::vector<uint8_t>& solid = solidOf(problem);
  const std::vector<uint8_t>& tSolid = derefSolid(t.solid);
  if (solid.size() != tSolid.size()) return false;
  if (!std::equal(tSolid.begin(), tSolid.end(), solid.begin())) return false;
  return true;
}

}  // namespace

AssembledSystem assemble(const ConductionProblem& problem) {
  if (problem.robin.empty()) return earlyNoRobin(problem);
  const AssemblyTopology t = buildTopology(problem);
  return assembleValues(problem, t);
}

AssembledSystem AssemblyCache::assemble(const ConductionProblem& problem) {
  if (problem.robin.empty()) return earlyNoRobin(problem);
  std::shared_ptr<const AssemblyTopology> topo;
  {
    std::lock_guard<std::mutex> lock(mu_);
    topo = topo_;
  }
  if (topo && topologyMatches(*topo, problem)) return assembleValues(problem, *topo);
  auto built = std::make_shared<AssemblyTopology>(buildTopology(problem));
  AssembledSystem A = assembleValues(problem, *built);
  if (built->cacheable) {
    std::lock_guard<std::mutex> lock(mu_);
    topo_ = std::move(built);
  }
  return A;
}

std::uint64_t AssemblyCache::retainedBytes() const {
  std::shared_ptr<const AssemblyTopology> topo;
  {
    std::lock_guard<std::mutex> lock(mu_);
    topo = topo_;
  }
  if (!topo) return 0;
  const auto bytes = [](const auto& v) {
    return static_cast<std::uint64_t>(v.capacity()) * sizeof(v[0]);
  };
  std::uint64_t total = sizeof(AssemblyTopology) + bytes(topo->robinCells) + bytes(topo->robinHZero) +
                        bytes(topo->activeIdx) + bytes(topo->deg);
  if (topo->solid) total += bytes(*topo->solid);
  if (topo->active) total += bytes(*topo->active);
  if (topo->nbTable) total += bytes(*topo->nbTable);
  return total;
}

void AssemblyCache::clear() {
  std::lock_guard<std::mutex> lock(mu_);
  topo_.reset();
}

}  // namespace cryo::conduction
