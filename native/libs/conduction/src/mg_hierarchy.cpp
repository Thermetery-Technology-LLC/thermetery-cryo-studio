// ============================================================================================
// mg_hierarchy.cpp — see mg_hierarchy.hpp. Every loop runs in fixed ascending order (cell id,
// then child slot, then direction), so the build is byte-deterministic. All multiplicity
// arithmetic is small-integer-valued f64 (exact); the ×0.5 on intMult is exact because every
// internal edge is visited exactly twice (once from each endpoint).
// ============================================================================================
#include "mg_hierarchy.hpp"

namespace cryo::conduction {

MgHierarchy buildMgHierarchy(int64_t nx, int64_t ny, int64_t nz,
                             const std::vector<int32_t>& activeGrid,
                             const std::vector<int32_t>& nbTable0, int64_t n0,
                             int64_t minCoarseN, int maxLevels) {
  MgHierarchy h;
  {
    MgLevel l0;
    l0.n = n0;
    l0.nx = nx;
    l0.ny = ny;
    l0.nz = nz;
    h.levels.push_back(std::move(l0));
  }

  // Transient full-grid map of the level being coarsened; level 0 aliases the caller's.
  const std::vector<int32_t>* fineGrid = &activeGrid;
  std::vector<int32_t> fineGridStorage;

  while (h.levels.back().n > minCoarseN &&
         static_cast<int>(h.levels.size()) < maxLevels) {
    const int64_t level = static_cast<int64_t>(h.levels.size()) - 1;  // the level to coarsen
    MgLevel& fine = h.levels.back();
    const int64_t fnx = fine.nx, fny = fine.ny, fnz = fine.nz;
    const int64_t ftotal = fnx * fny * fnz;
    const int64_t cnx = (fnx + 1) / 2, cny = (fny + 1) / 2, cnz = (fnz + 1) / 2;
    const int64_t ctotal = cnx * cny * cnz;
    const std::vector<int32_t>& fineNb = (level == 0) ? nbTable0 : fine.nbTable;

    // --- mark + renumber coarse actives (ascending coarse cell id) --------------------------
    std::vector<int32_t> coarseGrid(static_cast<size_t>(ctotal), -1);
    for (int64_t idx = 0; idx < ftotal; idx++) {
      if ((*fineGrid)[static_cast<size_t>(idx)] < 0) continue;
      const int64_t i = idx % fnx;
      const int64_t j = (idx / fnx) % fny;
      const int64_t k = idx / (fnx * fny);
      coarseGrid[static_cast<size_t>((i / 2) + cnx * (j / 2) + cnx * cny * (k / 2))] = -2;
    }
    int64_t cn = 0;
    for (int64_t c = 0; c < ctotal; c++) {
      if (coarseGrid[static_cast<size_t>(c)] == -2)
        coarseGrid[static_cast<size_t>(c)] = static_cast<int32_t>(cn++);
    }

    MgLevel co;
    co.n = cn;
    co.nx = cnx;
    co.ny = cny;
    co.nz = cnz;
    co.nbTable.assign(static_cast<size_t>(cn * 6), -1);
    co.mult.assign(static_cast<size_t>(cn * 6), 0.0);
    co.childTable.assign(static_cast<size_t>(cn * 8), -1);
    co.intMult.assign(static_cast<size_t>(cn), 0.0);

    // --- parent map on the fine level (every active cell's block is active) -----------------
    fine.parent.assign(static_cast<size_t>(fine.n), -1);
    for (int64_t idx = 0; idx < ftotal; idx++) {
      const int32_t m = (*fineGrid)[static_cast<size_t>(idx)];
      if (m < 0) continue;
      const int64_t i = idx % fnx;
      const int64_t j = (idx / fnx) % fny;
      const int64_t k = idx / (fnx * fny);
      fine.parent[static_cast<size_t>(m)] =
          coarseGrid[static_cast<size_t>((i / 2) + cnx * (j / 2) + cnx * cny * (k / 2))];
    }

    // --- childTable (fixed slot order slot = di + 2·dj + 4·dk) ------------------------------
    for (int64_t c = 0; c < ctotal; c++) {
      const int32_t M = coarseGrid[static_cast<size_t>(c)];
      if (M < 0) continue;
      const int64_t bi = c % cnx;
      const int64_t bj = (c / cnx) % cny;
      const int64_t bk = c / (cnx * cny);
      for (int64_t dk = 0; dk < 2; dk++) {
        for (int64_t dj = 0; dj < 2; dj++) {
          for (int64_t di = 0; di < 2; di++) {
            const int64_t fi = 2 * bi + di;
            const int64_t fj = 2 * bj + dj;
            const int64_t fk = 2 * bk + dk;
            if (fi >= fnx || fj >= fny || fk >= fnz) continue;  // partial boundary block
            const int64_t fidx = fi + fnx * fj + fnx * fny * fk;
            co.childTable[static_cast<size_t>(M * 8 + di + 2 * dj + 4 * dk)] =
                (*fineGrid)[static_cast<size_t>(fidx)];
          }
        }
      }
    }

    // --- Galerkin edge sums: nbTable / mult / intMult ---------------------------------------
    // For every coarse block, walk its children in slot order and their fine edges in
    // direction order. A fine edge either stays internal (both ends share the block —
    // accumulate into intMult, visited twice ⇒ ×0.5 below) or crosses to the neighbor block
    // in the SAME direction d (blocks are contiguous 2-intervals in every axis, so a d-edge
    // can only cross to the d-neighbor), accumulating into mult[d].
    for (int64_t c = 0; c < ctotal; c++) {
      const int32_t M = coarseGrid[static_cast<size_t>(c)];
      if (M < 0) continue;
      for (int64_t slot = 0; slot < 8; slot++) {
        const int32_t m = co.childTable[static_cast<size_t>(M * 8 + slot)];
        if (m < 0) continue;
        for (int d = 0; d < 6; d++) {
          const int32_t m2 = fineNb[static_cast<size_t>(static_cast<int64_t>(m) * 6 + d)];
          if (m2 < 0) continue;
          const double w = (level == 0) ? 1.0 : fine.mult[static_cast<size_t>(
                                                    static_cast<int64_t>(m) * 6 + d)];
          const int32_t P2 = fine.parent[static_cast<size_t>(m2)];
          if (P2 == M) {
            co.intMult[static_cast<size_t>(M)] += w;
          } else {
            co.nbTable[static_cast<size_t>(M * 6 + d)] = P2;
            co.mult[static_cast<size_t>(M * 6 + d)] += w;
          }
        }
      }
      co.intMult[static_cast<size_t>(M)] *= 0.5;
    }

    fineGridStorage = std::move(coarseGrid);
    fineGrid = &fineGridStorage;
    h.levels.push_back(std::move(co));
  }

  return h;
}

}  // namespace cryo::conduction
