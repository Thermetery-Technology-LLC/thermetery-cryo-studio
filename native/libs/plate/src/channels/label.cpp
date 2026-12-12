// ============================================================================================
// label.cpp — void sealing, connected-component labeling, port resolution.
// 1:1 transliteration of src/engine/plate/channels/label.ts (verbatim semantics: same names,
// same constants, same traversal order, same arithmetic association). TS section-anchor
// comments preserved. Determinism: fixed iteration structure, ascending-linear-index scan
// orders, iterative stack fills (never recursion); map lookups are keyed (never iterated for
// output ordering) so the result is index-ordered everywhere.
// ============================================================================================
#include "cryo/plate/channels/label.hpp"

#include <algorithm>
#include <limits>
#include <map>

#include "cryo/conduction.hpp"  // SolveCancelled (E19 run window, P9)
#include "faces.hpp"  // cryo::conduction CELL_SOLID / VOID_OUTSIDE / VOID_INTERNAL constants

namespace cryo::plate {

// Reuse the authoritative void-class encoding (CELL_SOLID=0, VOID_OUTSIDE=1, VOID_INTERNAL=2)
// from cryo_conduction so the two can never drift. See faces.hpp for the definitions.
using cryo::conduction::CELL_SOLID;
using cryo::conduction::VOID_INTERNAL;
using cryo::conduction::VOID_OUTSIDE;

/**
 * Cell-center point-in-region test, plate-local meters. `x`,`y`,`z` are the
 * world/plate-local coordinates of a cell center. Box bounds are inclusive;
 * sphere uses squared distance (<=) so the surface counts as inside.
 */
bool pointInRegion(const cryo::PortRegion& r, double x, double y, double z) {
  if (std::holds_alternative<cryo::PortBox>(r)) {
    const cryo::PortBox& b = std::get<cryo::PortBox>(r);
    return (
      x >= b.min[0] &&
      x <= b.max[0] &&
      y >= b.min[1] &&
      y <= b.max[1] &&
      z >= b.min[2] &&
      z <= b.max[2]
    );
  }
  const cryo::PortSphere& s = std::get<cryo::PortSphere>(r);
  const double dx = x - s.center[0];
  const double dy = y - s.center[1];
  const double dz = z - s.center[2];
  return dx * dx + dy * dy + dz * dz <= s.radius * s.radius;
}

/** True iff the center of cell (i,j,k) lies inside `r`. */
static bool cellCenterInRegion(const VoxelGrid& grid, const cryo::PortRegion& r, int64_t i,
                               int64_t j, int64_t k) {
  const double dx = grid.dx;
  const std::array<double, 3>& origin = grid.origin;
  const double cx = origin[0] + (static_cast<double>(i) + 0.5) * dx;
  const double cy = origin[1] + (static_cast<double>(j) + 0.5) * dx;
  const double cz = origin[2] + (static_cast<double>(k) + 0.5) * dx;
  return pointInRegion(r, cx, cy, cz);
}

/**
 * Classify every cell exactly like voxelize.classifyVoids (CELL_SOLID=0,
 * VOID_OUTSIDE=1, VOID_INTERNAL=2), EXCEPT that a void cell whose center lies
 * inside the inlet or outlet region acts as a SEAL: it is never seeded by the
 * boundary flood fill and is never traversed by it. Unvisited voids end up
 * VOID_INTERNAL. Sealed void cells therefore always classify VOID_INTERNAL
 * (they are voids and the outside fill can never reach them), which is what lets
 * an open-port channel read as internal.
 *
 * On a closed mesh (ports over solid end walls, cavities already enclosed) the
 * seal changes nothing: the outside fill never reaches those cells regardless.
 *
 * E14/M4: with `plateTopLayer` the seal stops below that layer. Room air a component
 * grid adds above the plate is outside the plate; sealing it would turn it into a
 * VOID_INTERNAL "channel" that wets the plate's top faces and grows the geodesic.
 */
std::vector<uint8_t> classifyVoidsSealed(const VoxelGrid& grid, const cryo::PortRegion& inlet,
                                         const cryo::PortRegion& outlet,
                                         std::optional<int64_t> plateTopLayer,
                                         const std::function<bool()>& cancelled) {
  const int64_t nx = grid.nx;
  const int64_t ny = grid.ny;
  const int64_t nz = grid.nz;
  const std::vector<uint8_t>& solid = grid.solid;
  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;
  std::vector<uint8_t> cls(static_cast<size_t>(total), 0);  // 0 = CELL_SOLID initially

  // Precompute the seal mask: 1 where a void cell center lies in inlet/outlet.
  // Sealed cells are excluded from the outside flood fill entirely.
  std::vector<uint8_t> sealed(static_cast<size_t>(total), 0);
  const int64_t sealTop = plateTopLayer ? std::min<int64_t>(nz, *plateTopLayer) : nz;
  // E19 run window (P9): cancel polls only in the serial loops (one per k-layer here and in the
  // seed loop, one per 65,536 pops of the flood fill).
  for (int64_t k = 0; k < sealTop; k++) {
    if (cancelled && cancelled()) throw cryo::conduction::SolveCancelled{};
    for (int64_t j = 0; j < ny; j++) {
      for (int64_t i = 0; i < nx; i++) {
        const int64_t idx = i + nx * j + nxny * k;
        if (solid[static_cast<size_t>(idx)] != 0) continue;
        if (cellCenterInRegion(grid, inlet, i, j, k) || cellCenterInRegion(grid, outlet, i, j, k)) {
          sealed[static_cast<size_t>(idx)] = 1;
        }
      }
    }
  }

  std::vector<int64_t> stack;
  const auto seed = [&](int64_t idx) -> void {
    // Seed only non-solid, non-sealed, not-yet-visited cells.
    if (solid[static_cast<size_t>(idx)] == CELL_SOLID && sealed[static_cast<size_t>(idx)] == 0 &&
        cls[static_cast<size_t>(idx)] == CELL_SOLID) {
      cls[static_cast<size_t>(idx)] = VOID_OUTSIDE;
      stack.push_back(idx);
    }
  };

  // Seed from every domain-boundary void cell (same scan order as voxelize).
  for (int64_t k = 0; k < nz; k++) {
    if (cancelled && cancelled()) throw cryo::conduction::SolveCancelled{};
    for (int64_t j = 0; j < ny; j++) {
      for (int64_t i = 0; i < nx; i++) {
        if (i == 0 || i == nx - 1 || j == 0 || j == ny - 1 || k == 0 || k == nz - 1) {
          seed(i + nx * j + nxny * k);
        }
      }
    }
  }
  std::uint64_t pops = 0;
  while (stack.size() > 0) {
    if ((pops++ & 0xFFFFu) == 0 && cancelled && cancelled()) throw cryo::conduction::SolveCancelled{};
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

  // Every remaining void (unvisited by the outside fill, including all sealed
  // cells) is internal.
  for (int64_t idx = 0; idx < total; idx++) {
    if (solid[static_cast<size_t>(idx)] == CELL_SOLID && cls[static_cast<size_t>(idx)] == CELL_SOLID)
      cls[static_cast<size_t>(idx)] = VOID_INTERNAL;
  }
  return cls;
}

/**
 * Split the VOID_INTERNAL cells of `cls` into 6-connected components.
 * compId[idx] = -1 for every cell that is not VOID_INTERNAL; component ids run
 * 0..count-1 in first-encounter order of a single ascending linear scan
 * (idx = 0..total). Fill is an iterative 6-connected stack fill (same style as
 * the flood fills in voxelize.ts / fdm.ts).
 */
LabelComponentsResult labelComponents(const VoxelGrid& grid, const std::vector<uint8_t>& cls) {
  const int64_t nx = grid.nx;
  const int64_t ny = grid.ny;
  const int64_t nz = grid.nz;
  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;
  std::vector<int32_t> compId(static_cast<size_t>(total), -1);
  std::vector<int64_t> stack;
  int32_t count = 0;

  for (int64_t s = 0; s < total; s++) {
    if (cls[static_cast<size_t>(s)] != VOID_INTERNAL || compId[static_cast<size_t>(s)] != -1)
      continue;
    const int32_t c = count++;
    compId[static_cast<size_t>(s)] = c;
    stack.push_back(s);
    while (stack.size() > 0) {
      const int64_t idx = stack.back();
      stack.pop_back();
      const int64_t i = idx % nx;
      const int64_t j = ((idx - i) / nx) % ny;
      const int64_t k = (idx - i - nx * j) / nxny;
      const int64_t nbs[6] = {
        i > 0 ? idx - 1 : -1,
        i < nx - 1 ? idx + 1 : -1,
        j > 0 ? idx - nx : -1,
        j < ny - 1 ? idx + nx : -1,
        k > 0 ? idx - nxny : -1,
        k < nz - 1 ? idx + nxny : -1,
      };
      for (const int64_t nb : nbs) {
        if (nb >= 0 && cls[static_cast<size_t>(nb)] == VOID_INTERNAL &&
            compId[static_cast<size_t>(nb)] == -1) {
          compId[static_cast<size_t>(nb)] = c;
          stack.push_back(nb);
        }
      }
    }
  }
  return {compId, count};
}

/** 6-neighbor linear indices of `idx` (in-grid only), ascending-dir order. */
static std::vector<int64_t> neighbors6(const VoxelGrid& grid, int64_t idx) {
  const int64_t nx = grid.nx;
  const int64_t ny = grid.ny;
  const int64_t nz = grid.nz;
  const int64_t nxny = nx * ny;
  const int64_t i = idx % nx;
  const int64_t j = ((idx - i) / nx) % ny;
  const int64_t k = (idx - i - nx * j) / nxny;
  std::vector<int64_t> out;
  if (i > 0) out.push_back(idx - 1);
  if (i < nx - 1) out.push_back(idx + 1);
  if (j > 0) out.push_back(idx - nx);
  if (j < ny - 1) out.push_back(idx + nx);
  if (k > 0) out.push_back(idx - nxny);
  if (k < nz - 1) out.push_back(idx + nxny);
  return out;
}

/** Decompose a linear index into (i,j,k). */
static std::array<int64_t, 3> ijk(const VoxelGrid& grid, int64_t idx) {
  const int64_t nx = grid.nx;
  const int64_t ny = grid.ny;
  const int64_t nxny = nx * ny;
  const int64_t i = idx % nx;
  const int64_t j = ((idx - i) / nx) % ny;
  const int64_t k = (idx - i - nx * j) / nxny;
  return {i, j, k};
}

/**
 * Resolve inlet/outlet port regions onto the labeled components.
 *
 * Port-cell assignment: a void cell whose center lies in a region and which is
 * 6-adjacent to a component-c internal cell is a MOUTH of component c — its
 * compId is written to c (so downstream marchers see the mouth as part of the
 * channel). One region may feed several components (a manifold band across N
 * channel mouths is intended). A component with >=1 inlet-region mouth AND
 * >=1 outlet-region mouth is a fed channel.
 *
 * Warnings (all deterministic, ascending scan order / linear-index tie-breaks):
 *  - CHANNEL_UNFED (warning): a component with wetted potential (>=1 internal
 *    cell) that is NOT fed by both regions.
 *  - CHANNEL_PORT_SNAPPED (info): a SPHERE region that matched zero void cells
 *    is snapped to the nearest VOID_INTERNAL cell within 3× its radius
 *    (euclidean, linear-index tie-break); that cell's component is then treated
 *    as fed from this region.
 *  - CHANNEL_PORT_UNMATCHED (critical): a region that still matches nothing.
 *  - CHANNEL_PORT_LEAK (critical): a void component that intersects a port
 *    region but is classified VOID_OUTSIDE after sealing — the region failed to
 *    cap the opening, so the channel leaked to the exterior.
 */
ResolvePortsResult resolvePorts(const VoxelGrid& grid, const std::vector<uint8_t>& cls,
                                const std::vector<int32_t>& compIdIn, int32_t count,
                                const cryo::PortRegion& inlet, const cryo::PortRegion& outlet,
                                int64_t baseLayers, std::optional<int64_t> plateTopLayer) {
  const std::vector<uint8_t>& solid = grid.solid;
  const int64_t total = static_cast<int64_t>(grid.nx) * grid.ny * grid.nz;
  const int64_t nxnyPorts = static_cast<int64_t>(grid.nx) * grid.ny;
  std::vector<cryo::SimWarning> warnings;
  // compId is mutated in place (mouth cells adopt an adjacent component) — mirror the TS which
  // writes back into the caller's Int32Array. Work on a local copy.
  std::vector<int32_t> compId = compIdIn;
  // Per-cell index math goes through the ijk() / neighbors6() helpers below.

  // --- Leak detection ---------------------------------------------------------
  // A void component that INTERSECTS a port region but classifies VOID_OUTSIDE
  // after sealing means the seal did not cover the opening: the outside flood
  // reached the channel through an uncapped mouth. "Intersects the region" is
  // tested at cell granularity as either (a) a VOID_OUTSIDE cell whose center
  // lies in the region, or (b) a VOID_OUTSIDE cell 6-adjacent to a cell whose
  // center lies in the region (catches the case where the region sealed only a
  // one-cell tip while the rest of that same void body leaked). One critical
  // warning per leaking region. Deterministic: ascending linear scan, first hit
  // wins, inlet before outlet.
  struct NamedRegion {
    const char* name;
    const cryo::PortRegion* region;
  };
  const NamedRegion regions[2] = {
    {"inlet", &inlet},
    {"outlet", &outlet},
  };
  for (const NamedRegion& nr : regions) {
    const char* name = nr.name;
    const cryo::PortRegion& region = *nr.region;
    bool leaks = false;
    for (int64_t idx = 0; idx < total && !leaks; idx++) {
      if (solid[static_cast<size_t>(idx)] != CELL_SOLID) continue;
      if (cls[static_cast<size_t>(idx)] != VOID_OUTSIDE) continue;
      // E14/M0 (D-E13-21, fourth breakage): the body-augment space below the plate's bottom bbox
      // plane is room air by construction, never a channel. A port box flush with the plate
      // bottom is 6-adjacent to it, so without this skip a sealed plate reports a leak the
      // moment a die is hung under it. baseLayers = 0 ⇒ the scan is the shipped one, verbatim.
      if (baseLayers > 0 && idx / nxnyPorts < baseLayers) continue;
      if (plateTopLayer && idx / nxnyPorts >= *plateTopLayer) continue;
      const std::array<int64_t, 3> ijk0 = ijk(grid, idx);
      const int64_t i = ijk0[0], j = ijk0[1], k = ijk0[2];
      if (cellCenterInRegion(grid, region, i, j, k)) {
        leaks = true;
        break;
      }
      // (b) adjacent to a region cell — the sealed tip of this leaked body.
      for (const int64_t nb : neighbors6(grid, idx)) {
        const std::array<int64_t, 3> ijkn = ijk(grid, nb);
        const int64_t ni = ijkn[0], nj = ijkn[1], nk = ijkn[2];
        if (plateTopLayer && nk >= *plateTopLayer) continue;  // out of the component-free grid
        if (cellCenterInRegion(grid, region, ni, nj, nk)) {
          leaks = true;
          break;
        }
      }
    }
    if (leaks) {
      warnings.push_back({
        "CHANNEL_PORT_LEAK",
        cryo::WarningSeverity::Critical,
        std::string("The ") + name +
            " port region touches a void that stays connected to the exterior "
            "after sealing — the region does not cap the channel opening, so refrigerant "
            "would leak out of the plate. Widen the " + name + " region to cover the mouth.",
      });
    }
  }

  // --- Collect region mouths per component -----------------------------------
  // For each region, find internal-void cells whose center is inside the region
  // that are 6-adjacent to a labeled component; assign the mouth to that
  // component and record which components the region feeds.
  //
  // A region-cell may itself be internal void (its center inside the region) OR
  // it may be an internal void cell adjacent to a region cell — but the sealed
  // classifier already made every sealed void internal, so region void cells
  // are internal and already carry a compId if 6-connected to a component. We
  // therefore assign by scanning region-internal cells that lack a compId and
  // joining them to an adjacent component, then also count region cells that
  // already carry a compId. Ascending linear scan ⇒ deterministic ids.

  const auto assignRegion = [&](const cryo::PortRegion& region) -> std::map<int32_t, std::vector<int64_t>> {
    // component id -> ascending mouth linear indices
    std::map<int32_t, std::vector<int64_t>> byComp;
    for (int64_t idx = 0; idx < total; idx++) {
      if (solid[static_cast<size_t>(idx)] != CELL_SOLID) continue;
      if (cls[static_cast<size_t>(idx)] != VOID_INTERNAL) continue;
      const std::array<int64_t, 3> ijk0 = ijk(grid, idx);
      const int64_t i = ijk0[0], j = ijk0[1], k = ijk0[2];
      if (!cellCenterInRegion(grid, region, i, j, k)) continue;
      // This internal cell is inside the region. Determine its component: if it
      // already has one, use it; else adopt the smallest-id adjacent component
      // (mouth cell) and write compId so downstream marchers see it.
      int32_t c = compId[static_cast<size_t>(idx)];
      if (c < 0) {
        int32_t best = -1;
        for (const int64_t nb : neighbors6(grid, idx)) {
          const int32_t nc = compId[static_cast<size_t>(nb)];
          if (nc >= 0 && (best < 0 || nc < best)) best = nc;
        }
        if (best < 0) continue;  // isolated region void with no component — skip
        c = best;
        compId[static_cast<size_t>(idx)] = c;
      }
      auto it = byComp.find(c);
      if (it != byComp.end()) it->second.push_back(idx);
      else byComp.emplace(c, std::vector<int64_t>{idx});
    }
    return byComp;
  };

  std::map<int32_t, std::vector<int64_t>> inletByComp = assignRegion(inlet);
  std::map<int32_t, std::vector<int64_t>> outletByComp = assignRegion(outlet);

  // --- Sphere snap when a region matched nothing ------------------------------
  // Only sphere regions snap (per spec). Snap to the nearest VOID_INTERNAL cell
  // within 3× radius (euclidean center distance, linear-index tie-break).
  const auto snapRegion = [&](const cryo::PortRegion& region,
                              std::map<int32_t, std::vector<int64_t>>& byComp,
                              const char* name) -> void {
    if (byComp.size() > 0) return;  // already matched
    if (!std::holds_alternative<cryo::PortSphere>(region)) return;  // only spheres snap
    const cryo::PortSphere& sph = std::get<cryo::PortSphere>(region);
    const double maxR = 3 * sph.radius;
    const double maxR2 = maxR * maxR;
    int64_t bestIdx = -1;
    double bestD2 = std::numeric_limits<double>::infinity();
    for (int64_t idx = 0; idx < total; idx++) {
      if (cls[static_cast<size_t>(idx)] != VOID_INTERNAL) continue;
      const std::array<int64_t, 3> ijk0 = ijk(grid, idx);
      const int64_t i = ijk0[0], j = ijk0[1], k = ijk0[2];
      const double cx = grid.origin[0] + (static_cast<double>(i) + 0.5) * grid.dx;
      const double cy = grid.origin[1] + (static_cast<double>(j) + 0.5) * grid.dx;
      const double cz = grid.origin[2] + (static_cast<double>(k) + 0.5) * grid.dx;
      const double ddx = cx - sph.center[0];
      const double ddy = cy - sph.center[1];
      const double ddz = cz - sph.center[2];
      const double d2 = ddx * ddx + ddy * ddy + ddz * ddz;
      // Strictly-less keeps the first (lowest linear index) on ties.
      if (d2 <= maxR2 && d2 < bestD2) {
        bestD2 = d2;
        bestIdx = idx;
      }
    }
    if (bestIdx < 0) return;  // nothing within range — CHANNEL_PORT_UNMATCHED below
    const int32_t c = compId[static_cast<size_t>(bestIdx)];
    if (c < 0) return;  // snapped onto an unlabeled cell (shouldn't happen) — skip
    byComp[c] = std::vector<int64_t>{bestIdx};
    warnings.push_back({
      "CHANNEL_PORT_SNAPPED",
      cryo::WarningSeverity::Info,
      std::string("The ") + name +
          " sphere port matched no channel cell directly and was snapped to the "
          "nearest internal channel cell within 3× its radius.",
    });
  };

  snapRegion(inlet, inletByComp, "inlet");
  snapRegion(outlet, outletByComp, "outlet");

  // --- Unmatched regions (critical) -------------------------------------------
  if (inletByComp.size() == 0) {
    warnings.push_back({
      "CHANNEL_PORT_UNMATCHED",
      cryo::WarningSeverity::Critical,
      "The inlet port region matched no channel cell (and could not be snapped to one).",
    });
  }
  if (outletByComp.size() == 0) {
    warnings.push_back({
      "CHANNEL_PORT_UNMATCHED",
      cryo::WarningSeverity::Critical,
      "The outlet port region matched no channel cell (and could not be snapped to one).",
    });
  }

  // --- Fed channels: components in BOTH maps ----------------------------------
  std::vector<int32_t> fedChannelIds;
  std::vector<std::vector<int32_t>> inletCells;
  std::vector<std::vector<int32_t>> outletCells;
  for (int32_t c = 0; c < count; c++) {
    auto inIt = inletByComp.find(c);
    auto outIt = outletByComp.find(c);
    if (inIt != inletByComp.end() && outIt != outletByComp.end()) {
      fedChannelIds.push_back(c);
      std::vector<int64_t>& inArr = inIt->second;
      std::vector<int64_t>& outArr = outIt->second;
      // assignRegion pushes mouth cells in ascending linear-index order (single
      // idx=0..total scan), and the sphere-snap path sets a one-element array,
      // so both arrays are already ascending — no re-sort needed.
      // Explicit int64→int32 narrowing at the result boundary (MSVC /WX rejects the implicit
      // vector<int32_t>(int64_t range) constructor with C4244; GCC allows it silently).
      std::vector<int32_t> inNarrow;
      inNarrow.reserve(inArr.size());
      for (int64_t v : inArr) inNarrow.push_back(static_cast<int32_t>(v));
      inletCells.push_back(std::move(inNarrow));
      std::vector<int32_t> outNarrow;
      outNarrow.reserve(outArr.size());
      for (int64_t v : outArr) outNarrow.push_back(static_cast<int32_t>(v));
      outletCells.push_back(std::move(outNarrow));
    }
  }

  // --- Unfed channels: internal components with wetted potential, not fed -----
  std::vector<uint8_t> fedSet(static_cast<size_t>(count), 0);
  for (int32_t c : fedChannelIds) fedSet[static_cast<size_t>(c)] = 1;
  // Which components actually have >=1 internal cell (wetted potential)?
  std::vector<uint8_t> hasInternal(static_cast<size_t>(count), 0);
  for (int64_t idx = 0; idx < total; idx++) {
    if (cls[static_cast<size_t>(idx)] == VOID_INTERNAL) {
      const int32_t c = compId[static_cast<size_t>(idx)];
      if (c >= 0 && c < count) hasInternal[static_cast<size_t>(c)] = 1;
    }
  }
  for (int32_t c = 0; c < count; c++) {
    if (hasInternal[static_cast<size_t>(c)] == 1 && fedSet[static_cast<size_t>(c)] == 0) {
      warnings.push_back({
        "CHANNEL_UNFED",
        cryo::WarningSeverity::Warning,
        "Channel component " + std::to_string(c) +
            " has wetted internal volume but is not fed by both the inlet "
            "and outlet regions — it carries no refrigerant flow.",
      });
    }
  }

  return {fedChannelIds, inletCells, outletCells, warnings};
}

/** E18 2B.1: a plate-local port region moved into the mesh frame (adds meshMin; radius kept). */
static cryo::PortRegion shiftPortRegion(const cryo::PortRegion& r,
                                        const std::array<double, 3>& meshMin) {
  if (std::holds_alternative<cryo::PortBox>(r)) {
    cryo::PortBox b = std::get<cryo::PortBox>(r);
    for (std::size_t a = 0; a < 3; a++) {
      b.min[a] = b.min[a] + meshMin[a];
      b.max[a] = b.max[a] + meshMin[a];
    }
    return b;
  }
  cryo::PortSphere sph = std::get<cryo::PortSphere>(r);
  for (std::size_t a = 0; a < 3; a++) sph.center[a] = sph.center[a] + meshMin[a];
  return sph;
}

ResolveChannelPortsResult resolveChannelPorts(const VoxelGrid& grid, const cryo::PortRegion& inlet,
                                              const cryo::PortRegion& outlet,
                                              const std::array<double, 3>& meshMin,
                                              int64_t addedLayers,
                                              std::optional<int64_t> plateTopLayer) {
  const cryo::PortRegion inletMesh = shiftPortRegion(inlet, meshMin);
  const cryo::PortRegion outletMesh = shiftPortRegion(outlet, meshMin);
  ResolveChannelPortsResult out;
  out.cls = classifyVoidsSealed(grid, inletMesh, outletMesh, plateTopLayer);
  out.labeled = labelComponents(grid, out.cls);
  out.ports = resolvePorts(grid, out.cls, out.labeled.compId, out.labeled.count, inletMesh,
                           outletMesh, addedLayers, plateTopLayer);
  return out;
}

}  // namespace cryo::plate
