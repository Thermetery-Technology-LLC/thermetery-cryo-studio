// ============================================================================================
// faces.cpp — verbatim-semantics port of classifyVoids / collectBoundaryFaces / findLoadedCells
// from src/engine/plate/voxelize.ts. Section-anchor comments preserved for side-by-side review.
//
// HOST PARALLELISM (perf, byte-neutral): collectBoundaryFaces is an O(6·grid) sweep and was the
// second-largest single-threaded prep pass. It is parallelized through parallel.hpp's fixed
// partition with PER-BLOCK output buffers concatenated in ASCENDING BLOCK ORDER — the block
// ranges are contiguous and ascending, so the concatenation reproduces the serial emission
// sequence element for element. That ordering is a contract, not a convenience: the wetted list
// is the index space for the E9/γ per-face regime state, and it becomes the Robin face order
// that assembly's per-cell Σh·A sums accumulate in, so a reordered list would move bits
// downstream. classifyVoids' flood fill stays serial (see the note there).
// ============================================================================================
#include "faces.hpp"

#include <cmath>

#include "parallel.hpp"

namespace cryo::conduction {

// ---------------------------------------------------------------------------
// Void classification
// ---------------------------------------------------------------------------
std::vector<uint8_t> classifyVoids(const GridView& grid) {
  const int64_t nx = grid.nx;
  const int64_t ny = grid.ny;
  const int64_t nz = grid.nz;
  const std::vector<uint8_t>& solid = *grid.solid;
  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;
  std::vector<uint8_t> cls(static_cast<size_t>(total), 0);  // 0 initially
  std::vector<int64_t> stack;

  auto seed = [&](int64_t idx) {
    if (solid[static_cast<size_t>(idx)] == 0 && cls[static_cast<size_t>(idx)] == 0) {
      cls[static_cast<size_t>(idx)] = VOID_OUTSIDE;
      stack.push_back(idx);
    }
  };
  for (int64_t k = 0; k < nz; k++) {
    for (int64_t j = 0; j < ny; j++) {
      for (int64_t i = 0; i < nx; i++) {
        if (i == 0 || i == nx - 1 || j == 0 || j == ny - 1 || k == 0 || k == nz - 1) {
          seed(i + nx * j + nxny * k);
        }
      }
    }
  }
  // The exterior flood fill stays SERIAL. Its result (a reachability set) is order-free, so a
  // parallel labeling would be byte-safe in principle — but it is a rewrite of the traversal
  // for a pass that measures ~1% of a plate solve, so the risk buys nothing here.
  while (!stack.empty()) {
    const int64_t idx = stack.back();
    stack.pop_back();
    const int64_t i = idx % nx;
    const int64_t j = ((idx - i) / nx) % ny;
    const int64_t k = (idx - i - nx * j) / nxny;
    if (i > 0) seed(idx - 1);
    if (i < nx - 1) seed(idx + 1);
    if (j > 0) seed(idx - nx);
    if (j < ny - 1) seed(idx + nx);
    if (k > 0) seed(idx - nxny);
    if (k < nz - 1) seed(idx + nxny);
  }
  // PARALLEL: strictly elementwise — cell idx reads and writes only its own slot.
  {
    BlockedFor sweep(static_cast<size_t>(total));
    sweep.run([&](std::size_t, std::size_t lo, std::size_t hi) {
      for (size_t idx = lo; idx < hi; idx++) {
        if (solid[idx] == 0 && cls[idx] == 0) cls[idx] = VOID_INTERNAL;
      }
    });
  }
  return cls;
}

// ---------------------------------------------------------------------------
// Boundary-face enumeration
// ---------------------------------------------------------------------------
BoundaryFaces collectBoundaryFaces(const GridView& grid, const std::vector<uint8_t>& cls,
                                   WettedMode mode, int64_t baseLayers) {
  const int64_t nx = grid.nx;
  const int64_t ny = grid.ny;
  const int64_t nz = grid.nz;
  const std::vector<uint8_t>& solid = *grid.solid;
  const int64_t nxny = nx * ny;
  const int64_t total = nx * ny * nz;
  BoundaryFaces out;

  // The original triple loop k→j→i visits cells in ASCENDING linear index, and within a cell
  // emits dir 0..5 in order. The parallel sweep partitions that same ascending index range into
  // fixed contiguous blocks and concatenates the per-block emissions in ascending block order,
  // which is exactly the serial sequence. (i, j, k) are seeded once per block and CARRIED by an
  // odometer, not re-derived per cell: three 64-bit divisions per cell cost more than the whole
  // rest of the body (measured 4× on a 230 k-cell grid when this was written as `idx % nx` &c.).
  BlockedFor sweep(static_cast<size_t>(total));
  const std::size_t nBlocks = sweep.blocks();
  std::vector<BoundaryFaces> part(nBlocks);
  sweep.run([&](std::size_t block, std::size_t lo, std::size_t hi) {
    BoundaryFaces& local = part[block];
    int64_t ii = static_cast<int64_t>(lo) % nx;
    int64_t jj = (static_cast<int64_t>(lo) / nx) % ny;
    int64_t kk = static_cast<int64_t>(lo) / nxny;
    for (int64_t idx = static_cast<int64_t>(lo); idx < static_cast<int64_t>(hi); idx++) {
      const int64_t i = ii, j = jj, k = kk;
      if (++ii == nx) {  // advance BEFORE the skip so `continue` cannot desync the odometer
        ii = 0;
        if (++jj == ny) {
          jj = 0;
          ++kk;
        }
      }
      if (solid[static_cast<size_t>(idx)] == 0) continue;
      // dir: 0:-x 1:+x 2:-y 3:+y 4:-z 5:+z
      for (int dir = 0; dir < 6; dir++) {
        int64_t nIdx = -1;
        bool inGrid = true;
        switch (dir) {
          case 0:
            if (i == 0) inGrid = false;
            else nIdx = idx - 1;
            break;
          case 1:
            if (i == nx - 1) inGrid = false;
            else nIdx = idx + 1;
            break;
          case 2:
            if (j == 0) inGrid = false;
            else nIdx = idx - nx;
            break;
          case 3:
            if (j == ny - 1) inGrid = false;
            else nIdx = idx + nx;
            break;
          case 4:
            if (k == 0) inGrid = false;
            else nIdx = idx - nxny;
            break;
          default:
            if (k == nz - 1) inGrid = false;
            else nIdx = idx + nxny;
            break;
        }
        if (inGrid && solid[static_cast<size_t>(nIdx)] == 1) continue;  // interior face
        // D-E8γ-1: load-face-region exclusion (baseLayers=0 ⇒ the old isBottomPlane rule).
        const bool loadFaceExcluded = k < baseLayers || (dir == 4 && k == baseLayers);
        const bool isExterior = !inGrid || cls[static_cast<size_t>(nIdx)] == VOID_OUTSIDE;
        const bool isInternal = inGrid && cls[static_cast<size_t>(nIdx)] == VOID_INTERNAL;
        const bool isWetted = loadFaceExcluded
                                  ? false
                                  : (mode == WettedMode::InternalChannels ? isInternal : isExterior);
        if (isWetted) {
          local.wetted.push_back(idx);
          local.wettedVoid.push_back(inGrid ? nIdx : -1);
          local.dir.push_back(dir);  // E7α, D-E7-19 — outward face-normal index, parallel to wetted.
        } else if (isExterior && !loadFaceExcluded) {
          local.exteriorUnwetted.push_back(idx);
        }
      }
    }
  });
  std::size_t nWet = 0;
  std::size_t nExt = 0;
  for (const BoundaryFaces& p : part) {
    nWet += p.wetted.size();
    nExt += p.exteriorUnwetted.size();
  }
  out.wetted.reserve(nWet);
  out.wettedVoid.reserve(nWet);
  out.dir.reserve(nWet);
  out.exteriorUnwetted.reserve(nExt);
  for (const BoundaryFaces& p : part) {  // ASCENDING block order == the serial emission order
    out.wetted.insert(out.wetted.end(), p.wetted.begin(), p.wetted.end());
    out.wettedVoid.insert(out.wettedVoid.end(), p.wettedVoid.begin(), p.wettedVoid.end());
    out.dir.insert(out.dir.end(), p.dir.begin(), p.dir.end());
    out.exteriorUnwetted.insert(out.exteriorUnwetted.end(), p.exteriorUnwetted.begin(),
                                p.exteriorUnwetted.end());
  }
  return out;
}

// ---------------------------------------------------------------------------
// Heat-load placement
// ---------------------------------------------------------------------------
std::vector<int64_t> findLoadedCells(const GridView& grid, const LoadRect& rect) {
  const int64_t nx = grid.nx;
  const int64_t ny = grid.ny;
  const int64_t nz = grid.nz;
  const double dx = grid.dx;
  const std::vector<uint8_t>& solid = *grid.solid;
  const int64_t nxny = nx * ny;
  const double eps = 1e-9 * dx;
  int64_t i0 = static_cast<int64_t>(std::ceil((rect.x - eps) / dx - 0.5));
  int64_t i1 = static_cast<int64_t>(std::floor((rect.x + rect.w + eps) / dx - 0.5));
  int64_t j0 = static_cast<int64_t>(std::ceil((rect.y - eps) / dx - 0.5));
  int64_t j1 = static_cast<int64_t>(std::floor((rect.y + rect.d + eps) / dx - 0.5));
  if (i0 < 0) i0 = 0;
  if (j0 < 0) j0 = 0;
  if (i1 > nx - 1) i1 = nx - 1;
  if (j1 > ny - 1) j1 = ny - 1;
  std::vector<int64_t> cells;
  for (int64_t j = j0; j <= j1; j++) {
    for (int64_t i = i0; i <= i1; i++) {
      const int64_t col = i + nx * j;
      for (int64_t k = 0; k < nz; k++) {
        const int64_t idx = col + nxny * k;
        if (solid[static_cast<size_t>(idx)] == 1) {
          cells.push_back(idx);
          break;
        }
      }
    }
  }
  return cells;
}

}  // namespace cryo::conduction
