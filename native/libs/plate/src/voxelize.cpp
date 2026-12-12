// ============================================================================================
// voxelize.cpp — 1:1 port of the voxelize() rasterizer in src/engine/plate/voxelize.ts.
//
// Signed-winding ray-crossing rasterizer over a uniform grid. VERBATIM transliteration: same
// names, constants, arithmetic association, TS section-anchor comments. All rasterizer math is
// f64; mesh positions are f32 (TriangleMesh) and — exactly as JS reads a Float32Array element
// as a Number — every position is promoted to double before use.
//
// The POST-voxelization geometry (classifyVoids / collectBoundaryFaces / findLoadedCells) is NOT
// here — it is reused from cryo_conduction (faces.cpp). This module owns only mesh → VoxelGrid.
//
// HOST PARALLELISM (perf, byte-neutral): the COLUMN RAY-CAST pass runs through parallel.hpp's
// fixed partition. Every column (i, j) casts its own rays and marks only cells in its own
// column, so the writes into `solid` are disjoint by construction and the per-column arithmetic
// (jitter ladder, crossing collection, stable sort, interval build) is untouched — the scratch
// buffers it used simply become per-block instead of shared. `solidCount` and `parityColumns`
// are INTEGER counters accumulated per block and summed in ascending block order: exact in any
// order, and pinned to the serial value by that ordering anyway. The TRIANGLE BUCKETING pass
// above it stays serial — a bucket's triangle list order feeds a stable_sort tie-break inside
// the cast, so it is an ordering contract, and at ~1/3 of the pass it is not worth the
// per-block bucket concatenation that preserving it would cost.
// ============================================================================================
#include "cryo/plate/voxelize.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include "cryo/conduction.hpp"  // cryo::conduction::SolveCancelled (E19 run window, P9)
#include "parallel.hpp"  // cryo::conduction::BlockedFor (deterministic fixed partition)

namespace cryo::plate {

namespace {

/** ceil(extent/dx) with a relative epsilon guarding float32-rounded extents. */
double gridDim(double extent, double dx) {
  const double ratio = extent / dx;
  return std::max(1.0, std::ceil(ratio - std::max(1e-9, 1e-6 * ratio)));
}

// One past the largest legal grid. This is an overflow sentinel, not a voxel-size floor: any
// estimate reaching it must be refused by every supported total-cell cap.
constexpr int64_t kGridEstimateOverflow = MAX_STRUCTURAL_CELLS + 1;

int64_t boundedGridDim(double extent, double dx) {
  const double ratio = extent / dx;
  if (!std::isfinite(ratio)) return kGridEstimateOverflow;
  const double dim = gridDim(extent, dx);
  if (!std::isfinite(dim) || dim >= static_cast<double>(kGridEstimateOverflow))
    return kGridEstimateOverflow;
  return static_cast<int64_t>(dim);
}

int64_t boundedGridProduct(int64_t nx, int64_t ny, int64_t nz) {
  if (nx > kGridEstimateOverflow / ny) return kGridEstimateOverflow;
  const int64_t xy = nx * ny;
  if (xy > kGridEstimateOverflow / nz) return kGridEstimateOverflow;
  return xy * nz;
}

// Footprint bounds later become integer cell indices. Finite SI values can still overflow
// those casts after division by dx, including when x + width overflows first.
bool safeAugmentationFootprint(double x, double y, double w, double d, double dx) {
  if (!(dx > 0) || !std::isfinite(dx) || !std::isfinite(w) || !std::isfinite(d) ||
      w <= 0 || d <= 0) return false;
  for (const double coordinate : {x, y, x + w, y + d}) {
    const double cell = coordinate / dx;
    if (!std::isfinite(cell) || std::abs(cell) > MAX_STRUCTURAL_CELLS) return false;
  }
  return true;
}

/** Jitter multipliers (× dx) tried in order until the crossing parity is even. */
const double JITTERS[6] = {0, 1e-7, -3e-7, 1e-5, -3e-5, 1e-3};
/** Incommensurate y-jitter factor so diagonal edges are escaped too. */
const double JITTER_Y_FACTOR = 0.7548776662466927;

/// meshBounds (src/engine/plate/stl.ts): axis-aligned bbox; each f32 position read as a double.
struct Bounds {
  double min[3];
  double max[3];
};

Bounds meshBounds(const std::vector<float>& p) {
  Bounds b;
  for (int a = 0; a < 3; a++) {
    b.min[a] = std::numeric_limits<double>::infinity();
    b.max[a] = -std::numeric_limits<double>::infinity();
  }
  for (size_t i = 0; i < p.size(); i += 3) {
    for (int a = 0; a < 3; a++) {
      const double v = static_cast<double>(p[i + a]);
      if (v < b.min[a]) b.min[a] = v;
      if (v > b.max[a]) b.max[a] = v;
    }
  }
  return b;
}

}  // namespace

VoxelGridEstimate voxelGridEstimate(const std::array<double, 3>& extents, double voxelSize) {
  const int64_t nx = boundedGridDim(extents[0], voxelSize);
  const int64_t ny = boundedGridDim(extents[1], voxelSize);
  const int64_t nz = boundedGridDim(extents[2], voxelSize);
  return {nx, ny, nz, boundedGridProduct(nx, ny, nz)};
}

// ---------------------------------------------------------------------------
// E14/M3 (D-E14-13) — rasterizeMeshInto: the mesh → solid inner loop of voxelize(), with the grid
// GIVEN rather than derived. PURE EXTRACTION: every line below is verbatim carry from the inline
// loop voxelize() used to hold — the triangle bucketing, the JITTERS ladder, the signed-winding
// intervals, the zEps collapse, the bucket-order-dependent stable_sort tie-break and the
// ascending-block counter reduction — with `ox/oy/oz/nx/ny/nz/dx` now parameters and the mask
// owned by the caller.
//
// THE TRAP (D-E14-13), recorded because it is the one thing that decides byte identity: `xyScale`
// and `denomEps` are derived from the MESH bbox, not from the grid extent. They coincide in
// voxelize() only because origin == bbox min there. They stay MESH-derived here, so the
// vertical-wall threshold a mesh gets is a property of the mesh and not of whatever grid it is
// being rasterized into (M4 rasterizes a component mesh into the plate's grid).
// ---------------------------------------------------------------------------
RasterizeStats rasterizeMeshInto(std::vector<uint8_t>& solid, const cryo::TriangleMesh& mesh,
                                 double ox, double oy, double oz, int64_t nx, int64_t ny,
                                 int64_t nz, double dx,
                                 const std::function<bool()>& cancelled) {
  const Bounds bounds = meshBounds(mesh.positions);
  const double* min = bounds.min;
  const double* max = bounds.max;
  const std::vector<float>& positions = mesh.positions;
  const int64_t triCount = static_cast<int64_t>(positions.size()) / 9;

  // --- bucket triangles into the XY grid by XY bbox ---------------------------
  std::vector<std::vector<int64_t>> buckets(static_cast<size_t>(nx * ny));
  for (int64_t t = 0; t < triCount; t++) {
    // E19 run window (P9): a cancel poll every 4096 triangles. Serial code on the calling
    // thread, before the column pass, so the throw unwinds only locals.
    if ((t & 4095) == 0 && cancelled && cancelled()) throw cryo::conduction::SolveCancelled{};
    const int64_t b = t * 9;
    const double px0 = static_cast<double>(positions[b]);
    const double px3 = static_cast<double>(positions[b + 3]);
    const double px6 = static_cast<double>(positions[b + 6]);
    const double py1 = static_cast<double>(positions[b + 1]);
    const double py4 = static_cast<double>(positions[b + 4]);
    const double py7 = static_cast<double>(positions[b + 7]);
    const double x0 = std::min(px0, std::min(px3, px6));
    const double x1 = std::max(px0, std::max(px3, px6));
    const double y0 = std::min(py1, std::min(py4, py7));
    const double y1 = std::max(py1, std::max(py4, py7));
    int64_t i0 = std::max(static_cast<int64_t>(0), static_cast<int64_t>(std::floor((x0 - ox) / dx)));
    int64_t i1 = std::min(nx - 1, static_cast<int64_t>(std::floor((x1 - ox) / dx)));
    int64_t j0 = std::max(static_cast<int64_t>(0), static_cast<int64_t>(std::floor((y0 - oy) / dx)));
    int64_t j1 = std::min(ny - 1, static_cast<int64_t>(std::floor((y1 - oy) / dx)));
    for (int64_t j = j0; j <= j1; j++) {
      for (int64_t i = i0; i <= i1; i++) {
        const int64_t bi = i + nx * j;
        buckets[static_cast<size_t>(bi)].push_back(t);
      }
    }
  }

  // Triangles whose XY projection is thinner than this are treated as vertical
  // walls (a vertical ray cannot generically cross them).
  const double xyScale = std::max(max[0] - min[0], std::max(max[1] - min[1], dx));
  const double denomEps = 1e-14 * xyScale * xyScale;

  int64_t solidCount = 0;
  int64_t parityColumns = 0;
  const int64_t nxny = nx * ny;
  const double zEps = 1e-6 * dx;

  // --- column ray-cast pass (PARALLEL over columns; see the header note) ---------------------
  // Column c = i + nx·j, ascending — the same visitation the j→i loop nest had. Every scratch
  // buffer below is per-block, every `solid` write belongs to exactly one column, and the two
  // counters are per-block integers combined in ascending block order afterwards.
  // Grain in COLUMNS, not cells: one element here is a full jitter-ladder ray cast against the
  // column's triangle bucket, orders of magnitude more work than a per-cell body, so the pool
  // pays for itself at a far smaller count than parallel.hpp's cell-sized default.
  constexpr std::size_t kColumnGrain = 1u << 14;
  cryo::conduction::BlockedFor columns(static_cast<std::size_t>(nxny), kColumnGrain);
  std::vector<int64_t> blockSolid(columns.blocks(), 0);
  std::vector<int64_t> blockParity(columns.blocks(), 0);
  // E19 run window (P9): block 0 runs on the calling thread (ThreadPool::parallelFor runs it
  // inline), so only block 0 calls `cancelled`, once per 1024 of its columns. A true answer
  // sets `stop`; every block reads it before each column and leaves its loop. Nothing throws
  // inside the body: a throw from block 0 would skip the pool's join. The throw comes after
  // columns.run returns. Without a predicate `polls` is false and the loop is the old one.
  const bool polls = static_cast<bool>(cancelled);
  std::atomic<bool> stop{false};
  columns.run([&](std::size_t block, std::size_t colLo, std::size_t colHi) {
    /**
     * Collect SIGNED z crossings of the +z ray through (px,py) against bucket
     * triangles into crossZ/crossS. `denom` is the z-component of the triangle
     * normal (twice the signed projected area), so its sign tells whether the
     * ray enters the solid (downward-facing triangle, denom < 0 → +1) or exits
     * it (upward-facing, denom > 0 → −1).
     */
    std::vector<double> crossZ;
    std::vector<double> crossS;
    const auto castColumn = [&](double px, double py, const std::vector<int64_t>& tris) {
      crossZ.clear();
      crossS.clear();
      for (const int64_t t : tris) {
        const int64_t b = t * 9;
        const double x1 = static_cast<double>(positions[b]);
        const double y1 = static_cast<double>(positions[b + 1]);
        const double z1 = static_cast<double>(positions[b + 2]);
        const double x2 = static_cast<double>(positions[b + 3]);
        const double y2 = static_cast<double>(positions[b + 4]);
        const double z2 = static_cast<double>(positions[b + 5]);
        const double x3 = static_cast<double>(positions[b + 6]);
        const double y3 = static_cast<double>(positions[b + 7]);
        const double z3 = static_cast<double>(positions[b + 8]);
        const double denom = (y2 - y3) * (x1 - x3) + (x3 - x2) * (y1 - y3);
        if (std::abs(denom) < denomEps) continue;  // vertical wall
        const double wa = ((y2 - y3) * (px - x3) + (x3 - x2) * (py - y3)) / denom;
        const double wb = ((y3 - y1) * (px - x3) + (x1 - x3) * (py - y3)) / denom;
        const double wc = 1 - wa - wb;
        if (wa >= 0 && wb >= 0 && wc >= 0) {
          crossZ.push_back(wa * z1 + wb * z2 + wc * z3);
          crossS.push_back(denom < 0 ? 1 : -1);
        }
      }
    };

    int64_t localSolid = 0;
    int64_t localParity = 0;

    // Crossing order (indices into crossZ/crossS): ascending z; at exactly equal
    // z process entering crossings first so a mating-plane exit/enter pair keeps
    // one continuous inside interval.
    std::vector<int64_t> order;
    // byZThenEnterFirst(a,b) = crossZ[a] - crossZ[b] || crossS[b] - crossS[a]; JS sort is stable
    // (std::stable_sort) — comparator "less": a precedes b iff that expression is < 0.
    const auto byZThenEnterFirst = [&](int64_t a, int64_t b) -> bool {
      const double d = crossZ[static_cast<size_t>(a)] - crossZ[static_cast<size_t>(b)];
      if (d != 0) return d < 0;
      return (crossS[static_cast<size_t>(b)] - crossS[static_cast<size_t>(a)]) < 0;
    };

    /** Inside intervals [z0,z1] as flat pairs, rebuilt per cast. */
    std::vector<double> ivals;

    /**
     * Build the inside intervals of the current cast via winding depth
     * (increment on entering, decrement on exiting; inside where depth > 0).
     * SAME-orientation crossings closer than zEps collapse to one — a ray
     * through the shared edge/vertex of coplanar-adjacent triangles of one
     * surface registers the same geometric crossing once per triangle. Opposite
     * orientations are kept: coincident exit/enter pairs from mating faces of a
     * multi-body mesh cancel through the depth (the interval is stitched back
     * together when it would restart within zEps of where it ended).
     * Returns false when the column is degenerate — an exit with depth already
     * 0, or unmatched enters at the end — so the caller re-casts with jitter;
     * the (best-effort) intervals ignore such unmatched crossings.
     */
    const auto buildIntervals = [&]() -> bool {
      ivals.clear();
      const int64_t n = static_cast<int64_t>(crossZ.size());
      order.resize(static_cast<size_t>(n));
      for (int64_t m = 0; m < n; m++) order[static_cast<size_t>(m)] = m;
      std::stable_sort(order.begin(), order.end(), byZThenEnterFirst);
      bool balanced = true;
      int64_t depth = 0;
      double start = 0;
      double keptZ = -std::numeric_limits<double>::infinity();
      double keptS = 0;
      for (int64_t m = 0; m < n; m++) {
        const double z = crossZ[static_cast<size_t>(order[static_cast<size_t>(m)])];
        const double s = crossS[static_cast<size_t>(order[static_cast<size_t>(m)])];
        if (s == keptS && z - keptZ <= zEps) continue;  // shared-edge double hit
        keptZ = z;
        keptS = s;
        if (s > 0) {
          if (depth == 0) {
            if (ivals.size() > 0 && z - ivals[ivals.size() - 1] <= zEps) {
              // Re-entering right where the previous interval ended (mating
              // plane between two bodies): continue that interval instead.
              start = ivals[ivals.size() - 2];
              ivals.resize(ivals.size() - 2);
            } else {
              start = z;
            }
          }
          depth++;
        } else if (depth > 0) {
          depth--;
          if (depth == 0) {
            ivals.push_back(start);
            ivals.push_back(z);
          }
        } else {
          balanced = false;  // exit with no matching enter — dropped
        }
      }
      if (depth != 0) balanced = false;  // unmatched enter(s) — interval dropped
      return balanced;
    };

    // (i, j) ride an odometer seeded once per block rather than a division per column.
    int64_t ci = static_cast<int64_t>(colLo) % nx;
    int64_t cj = static_cast<int64_t>(colLo) / nx;
    for (std::size_t col = colLo; col < colHi; col++) {
      if (polls) {
        if (block == 0) {
          if (((col - colLo) & 1023u) == 0 && cancelled()) {
            stop.store(true, std::memory_order_relaxed);
            break;
          }
        } else if (stop.load(std::memory_order_relaxed)) {
          break;
        }
      }
      const int64_t i = ci, j = cj;
      if (++ci == nx) {  // advance BEFORE the empty-bucket skip below
        ci = 0;
        ++cj;
      }
      const std::vector<int64_t>& tris = buckets[col];
      if (tris.empty()) continue;
      const double cx = ox + (static_cast<double>(i) + 0.5) * dx;
      const double cy = oy + (static_cast<double>(j) + 0.5) * dx;
      bool balanced = false;
      for (const double jit : JITTERS) {
        castColumn(cx + jit * dx, cy + jit * JITTER_Y_FACTOR * dx, tris);
        if (buildIntervals()) {
          balanced = true;
          break;
        }
      }
      // Non-watertight mesh: keep the last cast's best-effort intervals.
      if (!balanced) localParity++;
      for (int64_t m = 0; m + 1 < static_cast<int64_t>(ivals.size()); m += 2) {
        const double z0 = ivals[static_cast<size_t>(m)];
        const double z1 = ivals[static_cast<size_t>(m + 1)];
        // voxel centers STRICTLY inside (z0, z1)
        int64_t kLo = static_cast<int64_t>(std::floor((z0 - oz) / dx - 0.5)) + 1;
        int64_t kHi = static_cast<int64_t>(std::ceil((z1 - oz) / dx - 0.5)) - 1;
        if (kLo < 0) kLo = 0;
        if (kHi > nz - 1) kHi = nz - 1;
        for (int64_t k = kLo; k <= kHi; k++) {
          const int64_t idx = i + nx * j + nxny * k;
          if (solid[static_cast<size_t>(idx)] == 0) {
            solid[static_cast<size_t>(idx)] = 1;
            localSolid++;
          }
        }
      }
    }
    blockSolid[block] = localSolid;
    blockParity[block] = localParity;
  });
  if (stop.load(std::memory_order_relaxed)) throw cryo::conduction::SolveCancelled{};
  for (std::size_t b = 0; b < columns.blocks(); b++) {  // ascending block order
    solidCount += blockSolid[b];
    parityColumns += blockParity[b];
  }

  return {solidCount, parityColumns};
}

VoxelizeOutcome voxelize(const cryo::TriangleMesh& mesh, double voxelSize,
                         std::optional<int64_t> maxTotalCells,
                         std::optional<int64_t> maxSolidCells,
                         const std::function<bool()>& cancelled) {
  std::vector<cryo::SimWarning> warnings;
  if (!std::isfinite(voxelSize) || voxelSize <= 0) {
    VoxelizeOutcome out;
    out.ok = false;
    out.error = "Invalid voxel size " + std::to_string(voxelSize) + " m";
    out.warnings = std::move(warnings);
    return out;
  }
  if (mesh.positions.empty()) {
    VoxelizeOutcome out;
    out.ok = false;
    out.error = "Mesh has no triangles";
    out.warnings = std::move(warnings);
    return out;
  }
  // D-V4-2: effective total-cell cap (nullopt ⇒ MAX_STRUCTURAL_CELLS, E19 no-cap). Refuse a cap above
  // the structural ceiling — index arithmetic would overflow (mirror of the TS voxelize).
  const int64_t cap = maxTotalCells.value_or(MAX_STRUCTURAL_CELLS);
  if (cap > MAX_STRUCTURAL_CELLS) {
    warnings.push_back(
        {"GRID_CAP_UNSUPPORTED", cryo::WarningSeverity::Critical, "Grid cell cap exceeds structural limit"});
    VoxelizeOutcome out;
    out.ok = false;
    out.error = "Grid cell cap exceeds structural limit";
    out.warnings = std::move(warnings);
    return out;
  }
  // D-V4-7: effective solid-cell cap (nullopt ⇒ MAX_STRUCTURAL_CELLS, E19 no-cap). Refuse a cap above
  // the structural ceiling identically to maxTotalCells — the EXISTING GRID_CAP_UNSUPPORTED code
  // (mirror of the TS voxelize; the message names the solid cap it rejected, code-only for parity).
  const int64_t solidCap = maxSolidCells.value_or(MAX_STRUCTURAL_CELLS);
  if (solidCap > MAX_STRUCTURAL_CELLS) {
    warnings.push_back(
        {"GRID_CAP_UNSUPPORTED", cryo::WarningSeverity::Critical, "Solid cell cap exceeds structural limit"});
    VoxelizeOutcome out;
    out.ok = false;
    out.error = "Solid cell cap exceeds structural limit";
    out.warnings = std::move(warnings);
    return out;
  }
  const Bounds bounds = meshBounds(mesh.positions);
  const double* min = bounds.min;
  const double* max = bounds.max;
  for (int a = 0; a < 3; a++) {
    if (!std::isfinite(min[a]) || !std::isfinite(max[a])) {
      VoxelizeOutcome out;
      out.ok = false;
      out.error = "Mesh bounding box is not finite";
      out.warnings = std::move(warnings);
      return out;
    }
  }
  const double dx = voxelSize;
  const VoxelGridEstimate estimate =
      voxelGridEstimate({max[0] - min[0], max[1] - min[1], max[2] - min[2]}, dx);
  const int64_t nx = estimate.nx;
  const int64_t ny = estimate.ny;
  const int64_t nz = estimate.nz;
  const int64_t total = estimate.total;
  if (total > cap) {
    warnings.push_back({"GRID_TOO_LARGE", cryo::WarningSeverity::Critical, "Voxel grid too large"});
    VoxelizeOutcome out;
    out.ok = false;
    out.error = "Voxel grid too large";
    out.warnings = std::move(warnings);
    return out;
  }

  const double ox = min[0];
  const double oy = min[1];
  const double oz = min[2];

  // E14/M3 (D-E14-13): the rasterizer proper now lives in rasterizeMeshInto, which takes the grid
  // as GIVEN. voxelize() stays the thin wrapper that DERIVES that grid from its one mesh (origin ==
  // bbox min, shape from voxelGridEstimate, both caps above and below) — a pure extraction, so the
  // mask, solidCount and parityColumns below are bit-for-bit what the inline loop produced.
  std::vector<uint8_t> solid(static_cast<size_t>(total), 0);
  const RasterizeStats stats =
      rasterizeMeshInto(solid, mesh, ox, oy, oz, nx, ny, nz, dx, cancelled);
  const int64_t solidCount = stats.solidCount;
  const int64_t parityColumns = stats.parityColumns;
  if (parityColumns > 0) {
    warnings.push_back({"MESH_PARITY", cryo::WarningSeverity::Warning, "mesh may not be watertight"});
  }
  // D-V4-7: gate on the EFFECTIVE solid cap (absent ⇒ MAX_STRUCTURAL_CELLS, E19 no-cap).
  if (solidCount > solidCap) {
    warnings.push_back({"TOO_MANY_SOLID_CELLS", cryo::WarningSeverity::Critical, "Too many solid voxels"});
    VoxelizeOutcome out;
    out.ok = false;
    out.error = "Too many solid voxels";
    out.warnings = std::move(warnings);
    return out;
  }

  VoxelizeOutcome out;
  out.ok = true;
  out.grid.nx = static_cast<int>(nx);
  out.grid.ny = static_cast<int>(ny);
  out.grid.nz = static_cast<int>(nz);
  out.grid.dx = dx;
  out.grid.origin = {ox, oy, oz};
  out.grid.solid = std::move(solid);
  out.solidCount = solidCount;
  out.warnings = std::move(warnings);
  return out;
}

// ---------------------------------------------------------------------------
// E8/α — meshed IHS-slab augmentation + coverage geometry (1:1 with voxelize.ts).
// ---------------------------------------------------------------------------

SlabCoverage rectSlabCoverage(double rx, double ry, double rw, double rd, const cryo::IhsBlockSpec& ihs) {
  const double eps = 1e-9;
  const double rx0 = rx, rx1 = rx + rw, ry0 = ry, ry1 = ry + rd;
  const double sx0 = ihs.x, sx1 = ihs.x + ihs.w, sy0 = ihs.y, sy1 = ihs.y + ihs.d;
  const bool inside = rx0 >= sx0 - eps && rx1 <= sx1 + eps && ry0 >= sy0 - eps && ry1 <= sy1 + eps;
  if (inside) return SlabCoverage::Inside;
  const bool disjoint = rx1 <= sx0 + eps || rx0 >= sx1 - eps || ry1 <= sy0 + eps || ry0 >= sy1 - eps;
  if (disjoint) return SlabCoverage::Outside;
  return SlabCoverage::Partial;
}

double ihsSpreadRatio(double rx, double ry, double rw, double rd, const cryo::IhsBlockSpec& ihs, double t) {
  const double growL = std::min(t, rx - ihs.x);
  const double growR = std::min(t, ihs.x + ihs.w - (rx + rw));
  const double growB = std::min(t, ry - ihs.y);
  const double growT = std::min(t, ihs.y + ihs.d - (ry + rd));
  const double spreadW = rw + growL + growR;
  const double spreadD = rd + growB + growT;
  return (spreadW * spreadD) / (rw * rd);
}

bool ihsLandingContained(int64_t nx, int64_t ny, double dx, double rx, double ry, double rw,
                         double rd, const cryo::IhsBlockSpec& ihs) {
  const double eps = 1e-9 * dx;
  // Source landing columns — the same eps-INCLUSIVE expressions findLoadedCells uses.
  int64_t i0 = static_cast<int64_t>(std::ceil((rx - eps) / dx - 0.5));
  int64_t i1 = static_cast<int64_t>(std::floor((rx + rw + eps) / dx - 0.5));
  int64_t j0 = static_cast<int64_t>(std::ceil((ry - eps) / dx - 0.5));
  int64_t j1 = static_cast<int64_t>(std::floor((ry + rd + eps) / dx - 0.5));
  if (i0 < 0) i0 = 0;
  if (j0 < 0) j0 = 0;
  if (i1 > nx - 1) i1 = nx - 1;
  if (j1 > ny - 1) j1 = ny - 1;
  if (i0 > i1 || j0 > j1) return true;  // no loaded columns — LOAD_OUTSIDE_PLATE owns this case
  // Slab fill columns — the same strict eps-EXCLUSIVE expressions augmentGridForIhs uses.
  int64_t si0 = static_cast<int64_t>(std::ceil((ihs.x + eps) / dx - 0.5));
  int64_t si1 = static_cast<int64_t>(std::floor((ihs.x + ihs.w - eps) / dx - 0.5));
  int64_t sj0 = static_cast<int64_t>(std::ceil((ihs.y + eps) / dx - 0.5));
  int64_t sj1 = static_cast<int64_t>(std::floor((ihs.y + ihs.d - eps) / dx - 0.5));
  if (si0 < 0) si0 = 0;
  if (sj0 < 0) sj0 = 0;
  if (si1 > nx - 1) si1 = nx - 1;
  if (sj1 > ny - 1) sj1 = ny - 1;
  return i0 >= si0 && i1 <= si1 && j0 >= sj0 && j1 <= sj1;
}

AugmentedGrid augmentGridForIhs(const VoxelGrid& grid, const cryo::IhsBlockSpec& ihs,
                              std::optional<int64_t> maxTotalCells,
                              std::optional<int64_t> maxSolidCells,
                              std::optional<int64_t> admissionTotalCells) {
  AugmentedGrid out;
  const int64_t nx = grid.nx, ny = grid.ny, nz = grid.nz;
  const double dx = grid.dx;
  const double t = ihs.thicknessMm * 1e-3;
  const double requestedLayers = std::ceil(t / dx);
  if (nx <= 0 || ny <= 0 || nz <= 0 || !std::isfinite(t) || t <= 0 ||
      !std::isfinite(requestedLayers) || requestedLayers > MAX_STRUCTURAL_CELLS ||
      !safeAugmentationFootprint(ihs.x, ihs.y, ihs.w, ihs.d, dx)) {
    out.capExceeded = true;
    return out;
  }
  const int64_t addedLayers = std::max<int64_t>(1, static_cast<int64_t>(std::ceil(t / dx)));
  const int64_t nz2 = nz + addedLayers;
  const int64_t nxny = nx * ny;
  if (boundedGridProduct(nx, ny, nz2) >
      std::min(maxTotalCells.value_or(MAX_STRUCTURAL_CELLS), MAX_STRUCTURAL_CELLS)) {
    out.capExceeded = true;
    return out;
  }
  // E19 no-cap: the memory admission, after the caps and before the mask is allocated.
  if (admissionTotalCells && boundedGridProduct(nx, ny, nz2) > *admissionTotalCells) {
    out.memoryRefusedTotal = boundedGridProduct(nx, ny, nz2);
    return out;
  }
  std::vector<uint8_t> solid2(static_cast<std::size_t>(nxny) * static_cast<std::size_t>(nz2), 0);
  // Lift the existing solid mask up by addedLayers (k -> k + addedLayers).
  std::copy(grid.solid.begin(), grid.solid.end(),
            solid2.begin() + static_cast<std::ptrdiff_t>(nxny) * static_cast<std::ptrdiff_t>(addedLayers));
  // Fill the slab under the footprint columns: center STRICTLY inside (edge-flush excluded), the
  // same rule as the web augmentGridForIhs (reproduces the fused-slab ray-cast, D-E8-1).
  const double eps = 1e-9 * dx;
  int64_t i0 = static_cast<int64_t>(std::ceil((ihs.x + eps) / dx - 0.5));
  int64_t i1 = static_cast<int64_t>(std::floor((ihs.x + ihs.w - eps) / dx - 0.5));
  int64_t j0 = static_cast<int64_t>(std::ceil((ihs.y + eps) / dx - 0.5));
  int64_t j1 = static_cast<int64_t>(std::floor((ihs.y + ihs.d - eps) / dx - 0.5));
  if (i0 < 0) i0 = 0;
  if (j0 < 0) j0 = 0;
  if (i1 > nx - 1) i1 = nx - 1;
  if (j1 > ny - 1) j1 = ny - 1;
  for (int64_t k = 0; k < addedLayers; ++k)
    for (int64_t j = j0; j <= j1; ++j)
      for (int64_t i = i0; i <= i1; ++i)
        solid2[static_cast<std::size_t>(i + nx * j + nxny * k)] = 1;

  out.grid.nx = static_cast<int>(nx);
  out.grid.ny = static_cast<int>(ny);
  out.grid.nz = static_cast<int>(nz2);
  out.grid.dx = dx;
  out.grid.origin = {grid.origin[0], grid.origin[1], grid.origin[2] - static_cast<double>(addedLayers) * dx};
  out.grid.solid = std::move(solid2);
  out.addedLayers = addedLayers;
  out.capExceeded = std::count(out.grid.solid.begin(), out.grid.solid.end(), uint8_t{1}) >
                    maxSolidCells.value_or(MAX_STRUCTURAL_CELLS);
  return out;
}

// E13/P0 (D-E13-1/2/3): hang N source bodies from the plate's underside. The grid extends DOWNWARD
// by the tallest body (origin.z shifts, the IHS augment mechanism); each body fills its footprint
// columns over the layers [addedLayers − layers_b, addedLayers) directly under the mating plane,
// using the slab-fill column rule (center STRICTLY inside, edge-flush excluded). Every body cell
// lies below k == addedLayers, so collectBoundaryFaces(baseLayers = addedLayers) makes all body
// faces load-face-excluded (adiabatic) and the body is mask-adjacent to the plate by construction.
// A body whose footprint has a column with no plate above it, a recessed (k_mate ≠ addedLayers)
// mating surface, or an overlap with an earlier body is NOT placed (status says why; the caller
// warns and books its power). Scan order is fixed (k, j, i) so cell lists are deterministic.
namespace {

// Component meshes keep the plate lattice and its XY datum. Extend only whole z layers so
// every pre-existing plate voxel keeps its world-space centre. The legacy box arm below is
// reused verbatim; only component inputs enter this producer.
BodyAugmentation augmentComponentBodies(
    const VoxelGrid& grid, const std::vector<const cryo::SourceBodySpec*>& bodies,
    const std::vector<std::optional<cryo::TriangleMesh>>& components,
    std::optional<int64_t> maxTotalCells, std::optional<int64_t> maxSolidCells,
    std::optional<int64_t> admissionTotalCells) {
  BodyAugmentation out;
  out.placements.resize(bodies.size());
  const int64_t nx = grid.nx, ny = grid.ny, nxny = nx * ny;
  const double dx = grid.dx;
  int64_t below = 0, above = 0;
  std::vector<const cryo::SourceBodySpec*> boxes;
  std::vector<std::size_t> boxIndices;
  std::vector<const cryo::TriangleMesh*> meshes(bodies.size(), nullptr);
  std::vector<Bounds> bounds(bodies.size());
  for (std::size_t b = 0; b < bodies.size(); ++b) {
    const cryo::SourceBodySpec& s = *bodies[b];
    if (!s.component.has_value()) {
      boxes.push_back(&s);
      boxIndices.push_back(b);
      const double depth = std::ceil(s.h / dx);
      if (!std::isfinite(depth) || depth > static_cast<double>(MAX_STRUCTURAL_CELLS)) {
        out.capExceeded = true;
        return out;
      }
      below = std::max(below, std::max<int64_t>(1, static_cast<int64_t>(depth)));
      continue;
    }
    const int c = *s.component;
    BodyPlacement& pl = out.placements[b];
    if (c < 0 || static_cast<std::size_t>(c) >= components.size() ||
        !components[static_cast<std::size_t>(c)].has_value() ||
        components[static_cast<std::size_t>(c)]->positions.empty() ||
        components[static_cast<std::size_t>(c)]->positions.size() % 9 != 0) {
      pl.status = BodyPlacement::ComponentUnresolved;
      continue;
    }
    const cryo::TriangleMesh& mesh = *components[static_cast<std::size_t>(c)];
    if (!std::all_of(mesh.positions.begin(), mesh.positions.end(),
                     [](float v) { return std::isfinite(v); })) {
      pl.status = BodyPlacement::ComponentUnresolved;
      continue;
    }
    bounds[b] = meshBounds(mesh.positions);
    const Bounds& bb = bounds[b];
    // The origin is the plate's own f32 bbox minimum, so a flush min edge compares equal. The
    // max edge is tested with the rounding voxelize used to size the plate: f32 can overshoot
    // nx·dx by up to 1e-6·nx cells, and an edge flush with the plate's must round to nx too (+z
    // as well: a part flush with the plate top must not add an empty layer).
    const double eps = dx * 1e-6;
    if (bb.min[0] < grid.origin[0] - eps || bb.min[1] < grid.origin[1] - eps ||
        boundedGridDim(bb.max[0] - grid.origin[0], dx) > nx ||
        boundedGridDim(bb.max[1] - grid.origin[1], dx) > ny) {
      pl.status = BodyPlacement::ComponentOutsideGrid;
      continue;
    }
    meshes[b] = &mesh;
    const double low = grid.origin[2] - bb.min[2];
    if (low > eps) below = std::max(below, boundedGridDim(low, dx));
    const int64_t topDim = boundedGridDim(bb.max[2] - grid.origin[2], dx);
    if (topDim > static_cast<int64_t>(grid.nz))
      above = std::max(above, topDim - static_cast<int64_t>(grid.nz));
  }
  const int64_t nz = static_cast<int64_t>(grid.nz) + below + above;
  const int64_t total = boundedGridProduct(nx, ny, nz);
  if (total > std::min(maxTotalCells.value_or(MAX_STRUCTURAL_CELLS), MAX_STRUCTURAL_CELLS)) {
    out.capExceeded = true;
    return out;
  }
  // E19 no-cap: the memory admission, after the caps and before the mask is allocated.
  if (admissionTotalCells && total > *admissionTotalCells) {
    out.memoryRefusedTotal = total;
    return out;
  }
  out.grid = grid;
  out.grid.nz = static_cast<int>(nz);
  out.grid.origin[2] = grid.origin[2] - static_cast<double>(below) * dx;
  out.grid.solid.assign(static_cast<std::size_t>(total), 0);
  out.addedLayers = below;
  const int64_t shift = below * nxny;
  std::copy(grid.solid.begin(), grid.solid.end(), out.grid.solid.begin() + shift);
  const std::vector<uint8_t> plateMask = out.grid.solid;
  for (std::size_t n = 0; n < boxes.size(); ++n) {
    BodyAugmentation analytic =
        augmentGridForBodies(grid, {boxes[n]}, {}, maxTotalCells, maxSolidCells, admissionTotalCells);
    if (analytic.capExceeded) {
      out.capExceeded = true;
      return out;
    }
    if (analytic.memoryRefusedTotal) {  // a box's grid is never taller than this one; kept whole
      BodyAugmentation refused;
      refused.placements.resize(bodies.size());
      refused.memoryRefusedTotal = analytic.memoryRefusedTotal;
      return refused;
    }
    const int64_t delta = (below - analytic.addedLayers) * nxny;
    BodyPlacement pl = std::move(analytic.placements[0]);
    for (int64_t& c : pl.cells) c += delta;
    for (int64_t& c : pl.matingCells) c += delta;
    for (int64_t& c : pl.matingNeighbours) c += delta;
    out.placements[boxIndices[n]] = std::move(pl);
  }
  const auto neighbours = [nx, ny, nxny, nz](int64_t c) {
    const int64_t i = c % nx, j = (c / nx) % ny, k = c / nxny;
    return std::array<int64_t, 6>{i > 0 ? c - 1 : -1, i + 1 < nx ? c + 1 : -1,
                                  j > 0 ? c - nx : -1, j + 1 < ny ? c + nx : -1,
                                  k > 0 ? c - nxny : -1, k + 1 < nz ? c + nxny : -1};
  };
  for (std::size_t b = 0; b < bodies.size(); ++b) {
    if (!bodies[b]->component.has_value()) {
      BodyPlacement& pl = out.placements[b];
      if (pl.status != BodyPlacement::Placed) continue;
      if (std::any_of(pl.cells.begin(), pl.cells.end(), [&](int64_t c) {
            return out.grid.solid[static_cast<std::size_t>(c)] != 0;
          })) {
        pl.status = BodyPlacement::Overlap;
        pl.cells.clear(); pl.matingCells.clear(); pl.matingNeighbours.clear();
      } else {
        for (int64_t c : pl.cells) out.grid.solid[static_cast<std::size_t>(c)] = 1;
      }
      continue;
    }
    if (meshes[b] == nullptr) continue;
    BodyPlacement& pl = out.placements[b];
    std::vector<uint8_t> mask(static_cast<std::size_t>(total), 0);
    pl.parityColumns = rasterizeMeshInto(mask, *meshes[b], out.grid.origin[0], out.grid.origin[1],
                                         out.grid.origin[2], nx, ny, nz, dx).parityColumns;
    bool intersectsPlate = false;
    bool overlap = false;
    for (int64_t c = 0; c < total; ++c) {
      if (mask[static_cast<std::size_t>(c)] == 0) continue;
      if (plateMask[static_cast<std::size_t>(c)] != 0) intersectsPlate = true;
      else if (out.grid.solid[static_cast<std::size_t>(c)] != 0) overlap = true;
      pl.cells.push_back(c);
      for (int64_t mate : neighbours(c)) {
        if (mate >= 0 && plateMask[static_cast<std::size_t>(mate)] != 0) {
          pl.matingCells.push_back(c);
          pl.matingNeighbours.push_back(mate);
        }
      }
    }
    // No cell centre strictly inside the part (sub-voxel on some axis): below grid resolution,
    // not a detached island.
    if (pl.cells.empty()) {
      pl.status = BodyPlacement::ComponentEmpty;
      continue;
    }
    // Every connected part must meet the plate, not merely one part of a rasterized outline.
    bool detached = false;
    std::vector<int64_t> queue;
    for (int64_t start : pl.cells) {
      if (mask[static_cast<std::size_t>(start)] != 1) continue;
      queue.clear();
      queue.push_back(start);
      mask[static_cast<std::size_t>(start)] = 2;
      bool meetsPlate = false;
      for (std::size_t q = 0; q < queue.size(); ++q) {
        for (int64_t c : neighbours(queue[q])) {
          if (c < 0) continue;
          if (plateMask[static_cast<std::size_t>(c)] != 0) meetsPlate = true;
          if (mask[static_cast<std::size_t>(c)] == 1) {
            mask[static_cast<std::size_t>(c)] = 2;
            queue.push_back(c);
          }
        }
      }
      if (!meetsPlate) detached = true;
    }
    if (intersectsPlate || overlap || detached) {
      pl.status = intersectsPlate ? BodyPlacement::ComponentIntersectsPlate
                  : overlap       ? BodyPlacement::Overlap
                                  : BodyPlacement::ComponentNotAdjacent;
      pl.cells.clear();
      pl.matingCells.clear();
      pl.matingNeighbours.clear();
      continue;
    }
    pl.status = BodyPlacement::Placed;
    // Realized through-thickness extent, not the CAD bbox: only centres strictly inside the mesh
    // fill, so ceil(bbox h / dx) can over-count by one. Cells are ascending, hence k-sorted.
    pl.layers = pl.cells.back() / nxny - pl.cells.front() / nxny + 1;
    for (int64_t c : pl.cells) out.grid.solid[static_cast<std::size_t>(c)] = 1;
    pl.regionDatum = std::array<double, 3>{bounds[b].min[0] - out.grid.origin[0],
                                          bounds[b].min[1] - out.grid.origin[1],
                                          bounds[b].max[2] - out.grid.origin[2]};
  }
  const int64_t solidCount = std::count(out.grid.solid.begin(), out.grid.solid.end(), uint8_t{1});
  out.capExceeded = solidCount > maxSolidCells.value_or(MAX_STRUCTURAL_CELLS);
  return out;
}

}  // namespace

BodyAugmentation augmentGridForBodies(
    const VoxelGrid& grid, const std::vector<const cryo::SourceBodySpec*>& bodies,
    const std::vector<std::optional<cryo::TriangleMesh>>& components,
    std::optional<int64_t> maxTotalCells, std::optional<int64_t> maxSolidCells,
    std::optional<int64_t> admissionTotalCells) {
  if (std::any_of(bodies.begin(), bodies.end(),
                  [](const cryo::SourceBodySpec* b) { return b->component.has_value(); }))
    return augmentComponentBodies(grid, bodies, components, maxTotalCells, maxSolidCells,
                                  admissionTotalCells);
  const int64_t nx = grid.nx, ny = grid.ny, nz = grid.nz;
  const double dx = grid.dx;
  const int64_t nxny = nx * ny;
  BodyAugmentation out;
  out.placements.resize(bodies.size());
  int64_t addedLayers = 1;
  for (std::size_t b = 0; b < bodies.size(); ++b) {
    if (!std::isfinite(bodies[b]->h / dx) || bodies[b]->h <= 0 ||
        std::ceil(bodies[b]->h / dx) > static_cast<double>(MAX_STRUCTURAL_CELLS) ||
        !safeAugmentationFootprint(bodies[b]->x, bodies[b]->y, bodies[b]->w, bodies[b]->d, dx)) {
      out.capExceeded = true;
      return out;
    }
    const int64_t layers = std::max<int64_t>(1, static_cast<int64_t>(std::ceil(bodies[b]->h / dx)));
    out.placements[b].layers = layers;
    addedLayers = std::max(addedLayers, layers);
  }
  const int64_t nz2 = nz + addedLayers;
  if (boundedGridProduct(nx, ny, nz2) >
                     std::min(maxTotalCells.value_or(MAX_STRUCTURAL_CELLS), MAX_STRUCTURAL_CELLS)) {
    out.capExceeded = true;
    return out;
  }
  // E19 no-cap: the memory admission, after the caps and before the mask is allocated.
  if (admissionTotalCells && boundedGridProduct(nx, ny, nz2) > *admissionTotalCells) {
    out.memoryRefusedTotal = boundedGridProduct(nx, ny, nz2);
    return out;
  }
  std::vector<uint8_t> solid2(static_cast<std::size_t>(nxny) * static_cast<std::size_t>(nz2), 0);
  std::copy(grid.solid.begin(), grid.solid.end(),
            solid2.begin() + static_cast<std::ptrdiff_t>(nxny) * static_cast<std::ptrdiff_t>(addedLayers));
  const double eps = 1e-9 * dx;
  for (std::size_t b = 0; b < bodies.size(); ++b) {
    const cryo::SourceBodySpec& s = *bodies[b];
    BodyPlacement& pl = out.placements[b];
    int64_t i0 = static_cast<int64_t>(std::ceil((s.x + eps) / dx - 0.5));
    int64_t i1 = static_cast<int64_t>(std::floor((s.x + s.w - eps) / dx - 0.5));
    int64_t j0 = static_cast<int64_t>(std::ceil((s.y + eps) / dx - 0.5));
    int64_t j1 = static_cast<int64_t>(std::floor((s.y + s.d - eps) / dx - 0.5));
    if (i0 < 0) i0 = 0;
    if (j0 < 0) j0 = 0;
    if (i1 > nx - 1) i1 = nx - 1;
    if (j1 > ny - 1) j1 = ny - 1;
    if (i0 > i1 || j0 > j1) {
      pl.status = BodyPlacement::NoColumns;
      continue;
    }
    // D-E13-2 (P0): the mating surface under every footprint column must be the plate's bottom
    // bbox plane — the lifted plate's lowest solid voxel sits exactly at k == addedLayers.
    bool anyMissing = false;
    bool anyRecessed = false;
    for (int64_t j = j0; j <= j1 && !anyMissing && !anyRecessed; ++j) {
      for (int64_t i = i0; i <= i1; ++i) {
        const int64_t col = i + nx * j;
        int64_t kMate = -1;
        for (int64_t k = addedLayers; k < nz2; ++k) {
          if (solid2[static_cast<std::size_t>(col + nxny * k)] == 1) {
            kMate = k;
            break;
          }
        }
        if (kMate < 0) {
          anyMissing = true;
          break;
        }
        if (kMate != addedLayers) {
          anyRecessed = true;
          break;
        }
      }
    }
    if (anyMissing) {
      pl.status = BodyPlacement::NoMating;
      continue;
    }
    if (anyRecessed) {
      pl.status = BodyPlacement::NonPlanar;
      continue;
    }
    const int64_t kLo = addedLayers - pl.layers;
    bool overlap = false;
    for (int64_t k = kLo; k < addedLayers && !overlap; ++k)
      for (int64_t j = j0; j <= j1 && !overlap; ++j)
        for (int64_t i = i0; i <= i1; ++i)
          if (solid2[static_cast<std::size_t>(i + nx * j + nxny * k)] == 1) {
            overlap = true;
            break;
          }
    if (overlap) {
      pl.status = BodyPlacement::Overlap;
      continue;
    }
    for (int64_t k = kLo; k < addedLayers; ++k) {
      for (int64_t j = j0; j <= j1; ++j) {
        for (int64_t i = i0; i <= i1; ++i) {
          const int64_t idx = i + nx * j + nxny * k;
          solid2[static_cast<std::size_t>(idx)] = 1;
          pl.cells.push_back(idx);
          if (k == addedLayers - 1) {
            pl.matingCells.push_back(idx);
            pl.matingNeighbours.push_back(idx + nxny);
          }
        }
      }
    }
    pl.status = BodyPlacement::Placed;
  }
  out.grid.nx = static_cast<int>(nx);
  out.grid.ny = static_cast<int>(ny);
  out.grid.nz = static_cast<int>(nz2);
  out.grid.dx = dx;
  out.grid.origin = {grid.origin[0], grid.origin[1], grid.origin[2] - static_cast<double>(addedLayers) * dx};
  out.grid.solid = std::move(solid2);
  out.addedLayers = addedLayers;
  out.capExceeded = std::count(out.grid.solid.begin(), out.grid.solid.end(), uint8_t{1}) >
                    maxSolidCells.value_or(MAX_STRUCTURAL_CELLS);
  return out;
}

}  // namespace cryo::plate
