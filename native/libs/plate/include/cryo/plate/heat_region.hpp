// ============================================================================================
// cryo/plate/heat_region.hpp — E14/M1 (D-E14-3/4/16): partition a placed source body's cell
// list among its heat regions.
//
// The whole engine change E14/M1 makes is that `simulate_prep.hpp`'s single uniform expression
//     const double perCell = t.body->power / static_cast<double>(t.cells.size());
// becomes a PARTITION: a per-region `perCell` over each region's member cells plus a remainder
// `perCell` over the unclaimed ones. The operator never learns about regions — heat still enters
// as per-cell RHS power through the SAME `cc::NeumannSource` path (assemble.cpp:464-471).
//
// Conventions, each declared rather than inherited (D-E14-16):
//   * Membership is the body fill's eps-EXCLUSIVE rule (voxelize.cpp:527-530, eps = 1e-9·dx):
//     a cell belongs iff its CENTRE is strictly inside the region box. A region is a sub-volume
//     of a body, so it uses the body's own rule, not `findLoadedCells`'s eps-INCLUSIVE one.
//   * x/y are BODY-LOCAL, measured from the body's footprint min corner.
//   * z is measured DOWNWARD from the MATING PLANE — the datum `SourceBodySpec::h` already uses
//     — so a region survives a body drag and matches a package drawing. Depth index
//     kd = addedLayers − 1 − k; kd == 0 is the layer touching the plate. BOX bodies only.
//   * E14/M4: a COMPONENT body has no single mating plane, so x/y run from its CAD bbox min
//     corner and z DOWNWARD from its CAD bbox MAX z (`componentDatum`). For a component above
//     the plate, z == 0 is the face farthest from the plate, not the mating face.
//   * Power is absolute WATTS (D-E14-4, owner Q3). Σ over a body's regions must be ≤ the body's
//     power; oversubscription REFUSES rather than silently renormalising the user's numbers.
//
// HEADER-ONLY BY DECISION: no CMake source-list edit, so the parallel E14 lanes never collide in
// `libs/plate/CMakeLists.txt`. Pure, allocation-bounded and deterministic (fixed index order, no
// hashing, no set iteration — D-E14-21); the ctest calls it directly for the exact power-sum pin.
// ============================================================================================
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "cryo/types.hpp"

namespace cryo::plate {

/// One body's region partition. Vectors indexed `[r]` are parallel to `body.regions`; vectors
/// indexed `[n]` are parallel to the body's cell list, in its fixed (k, j, i) scan order.
struct RegionPartition {
  /// Per body cell: the watts to scatter onto it — the value `simulate_prep` pushes as a
  /// `cc::NeumannSource`. Σ over this vector == `appliedPower` up to FP rounding.
  std::vector<double> cellPower;
  /// Per body cell: owning region index, or -1 when the cell is unclaimed (remainder).
  std::vector<int> owner;

  std::vector<uint8_t> regionValid;       ///< 0 ⇒ geometry rejected (BAD_HEAT_REGION), skipped.
  std::vector<int64_t> regionCellCount;   ///< cells claimed (0 ⇒ SOURCE_BODY_REGION_EMPTY).
  std::vector<int64_t> regionColumnCount; ///< DISTINCT (i, j) columns claimed — the landed footprint.
  std::vector<int> regionDepthSpan;       ///< layers spanned (kmax − kmin + 1), 0 when empty.
  std::vector<double> regionApplied;      ///< W actually scattered by this region (0 when empty).

  int64_t unclaimedCount{0};  ///< body cells owned by no region; they share `remainderPower`.
  double claimedPower{0};     ///< Σ power over VALID regions (empty ones included).
  double remainderPower{0};   ///< body.power − claimedPower; ≥ 0 unless oversubscribed.
  double droppedPower{0};     ///< watts that landed nowhere (empty regions; an unspreadable
                              ///< remainder when regions claim every cell). Books POWER_DROPPED.
  double appliedPower{0};     ///< body.power − droppedPower — what the solve actually receives.

  bool oversubscribed{false}; ///< Σ region power > body.power + 1e-12 ⇒ refuse (Critical).
  bool overlap{false};        ///< two regions claim one cell ⇒ refuse (Critical).
  int overlapA{-1};           ///< first offending pair, in region input order.
  int overlapB{-1};

  /// True when the partition is usable — no refusal condition fired.
  bool ok() const { return !oversubscribed && !overlap; }
};

/// Oversubscription slack, in watts. Absolute (not relative): region watts are authored numbers
/// of order 1..1000 W, so a fixed 1e-12 W is well below any authored resolution while absorbing
/// the rounding of a Σ written as "700 + 50" against a body power written as "750".
inline constexpr double kRegionPowerSlack = 1e-12;

/// Whether `g` is usable geometry: finite everywhere, a positive footprint and height, a
/// non-negative depth and power. A region failing it is skipped (BAD_HEAT_REGION) and its watts
/// stay with the remainder; the authoring UI calls this too, so its claimed-power sum agrees.
inline bool heatRegionGeometryValid(const cryo::HeatRegionSpec& g) {
  return std::isfinite(g.x) && std::isfinite(g.y) && std::isfinite(g.z) &&
         std::isfinite(g.w) && std::isfinite(g.d) && std::isfinite(g.h) &&
         std::isfinite(g.power) && g.w > 0 && g.d > 0 && g.h > 0 && g.z >= 0 &&
         g.power >= 0;
}

/// Partition `cells` (one PLACED body's voxels, augmented-grid indices, fixed (k, j, i) order)
/// among `body.regions`. `addedLayers` is the augmentation depth, so the mating layer is
/// `addedLayers - 1`. Pure: emits no warnings and touches no global state — the caller maps the
/// flags onto the registered codes. Returns a fully-sized result even for a refusal so the caller
/// can report WHICH region offended.
/// For a component outline, componentDatum is its CAD bbox minimum x/y and maximum z in
/// grid-local metres. Depth runs downward from that maximum; the actual body mask still bounds
/// membership. Absent keeps every legacy box-region expression unchanged.
inline RegionPartition partitionBodyRegions(int64_t nx, int64_t ny, double dx, int64_t addedLayers,
                                            const cryo::SourceBodySpec& body,
                                            const std::vector<int64_t>& cells,
                                            std::optional<std::array<double, 3>> componentDatum = std::nullopt) {
  RegionPartition out;
  const std::size_t nr = body.regions.size();
  out.regionValid.assign(nr, 0);
  out.regionCellCount.assign(nr, 0);
  out.regionColumnCount.assign(nr, 0);
  out.regionDepthSpan.assign(nr, 0);
  out.regionApplied.assign(nr, 0.0);
  out.cellPower.assign(cells.size(), 0.0);
  out.owner.assign(cells.size(), -1);
  out.remainderPower = body.power;
  out.appliedPower = body.power;
  if (cells.empty() || nr == 0) return out;

  const int64_t nxny = nx * ny;
  // The body fill's epsilon, verbatim (voxelize.cpp:526) — a region is a sub-volume of a body.
  const double eps = 1e-9 * dx;

  struct Box {
    int64_t i0{1}, i1{0}, j0{1}, j1{0}, k0{1}, k1{0};  // default = empty
  };
  std::vector<Box> boxes(nr);
  for (std::size_t r = 0; r < nr; ++r) {
    const cryo::HeatRegionSpec& g = body.regions[r];
    // BAD_HEAT_REGION — skipped; its watts stay with the remainder.
    if (!heatRegionGeometryValid(g)) continue;
    out.regionValid[r] = 1;
    out.claimedPower += g.power;
    // In-plane: the body-local origin plus the body's own min corner, then the eps-EXCLUSIVE
    // centre rule (voxelize.cpp:527-530, character for character).
    const double ax = (componentDatum ? (*componentDatum)[0] : body.x) + g.x;
    const double ay = (componentDatum ? (*componentDatum)[1] : body.y) + g.y;
    Box b;
    b.i0 = static_cast<int64_t>(std::ceil((ax + eps) / dx - 0.5));
    b.i1 = static_cast<int64_t>(std::floor((ax + g.w - eps) / dx - 0.5));
    b.j0 = static_cast<int64_t>(std::ceil((ay + eps) / dx - 0.5));
    b.j1 = static_cast<int64_t>(std::floor((ay + g.d - eps) / dx - 0.5));
    // Depth: the SAME rule applied to the downward axis, then mapped back to a layer index.
    // kd == 0 is the mating layer, so a deeper kd is a SMALLER k.
    const int64_t kd0 = static_cast<int64_t>(std::ceil((g.z + eps) / dx - 0.5));
    const int64_t kd1 = static_cast<int64_t>(std::floor((g.z + g.h - eps) / dx - 0.5));
    b.k1 = addedLayers - 1 - kd0;  // shallowest layer (nearest the plate)
    b.k0 = addedLayers - 1 - kd1;  // deepest layer
    if (componentDatum) {
      // A non-planar component has no single mating plane. Its CAD bbox maximum z is the
      // stable depth datum; membership still intersects the ACTUAL outline's cells.
      const double top = (*componentDatum)[2] - g.z;
      b.k0 = static_cast<int64_t>(std::ceil((top - g.h + eps) / dx - 0.5));
      b.k1 = static_cast<int64_t>(std::floor((top - eps) / dx - 0.5));
    }
    boxes[r] = b;
  }

  // Ownership: regions in INPUT order (first claim wins, a second claim is the overlap refusal);
  // cells in the body's fixed scan order. No hash, no set — D-E14-21.
  std::vector<int> columnStamp(static_cast<std::size_t>(nxny), -1);
  for (std::size_t r = 0; r < nr; ++r) {
    if (out.regionValid[r] == 0) continue;
    const Box& b = boxes[r];
    const int stamp = static_cast<int>(r);
    int64_t kmin = 0, kmax = 0;
    bool any = false;
    for (std::size_t n = 0; n < cells.size(); ++n) {
      const int64_t idx = cells[n];
      const int64_t i = idx % nx;
      const int64_t j = (idx / nx) % ny;
      const int64_t k = idx / nxny;
      if (i < b.i0 || i > b.i1 || j < b.j0 || j > b.j1 || k < b.k0 || k > b.k1) continue;
      if (out.owner[n] >= 0) {
        if (!out.overlap) {
          out.overlap = true;
          out.overlapA = out.owner[n];
          out.overlapB = stamp;
        }
        continue;
      }
      out.owner[n] = stamp;
      out.regionCellCount[r]++;
      const std::size_t col = static_cast<std::size_t>(i + nx * j);
      if (columnStamp[col] != stamp) {
        columnStamp[col] = stamp;
        out.regionColumnCount[r]++;
      }
      if (!any) {
        kmin = kmax = k;
        any = true;
      } else {
        if (k < kmin) kmin = k;
        if (k > kmax) kmax = k;
      }
    }
    out.regionDepthSpan[r] = any ? static_cast<int>(kmax - kmin + 1) : 0;
  }
  for (std::size_t n = 0; n < cells.size(); ++n)
    if (out.owner[n] < 0) out.unclaimedCount++;

  out.oversubscribed = out.claimedPower > body.power + kRegionPowerSlack;
  out.remainderPower = body.power - out.claimedPower;
  if (!out.ok()) return out;  // a refusal never scatters power

  // An EMPTY region (finer than a voxel, or off the body) books its watts to droppedPower rather
  // than folding them back into the remainder — the LOAD_OUTSIDE_PLATE precedent: a load that
  // landed nowhere is reported as dropped, never silently redistributed.
  for (std::size_t r = 0; r < nr; ++r) {
    if (out.regionValid[r] == 0) continue;
    if (out.regionCellCount[r] == 0) {
      out.droppedPower += body.regions[r].power;
      continue;
    }
    out.regionApplied[r] = body.regions[r].power;
  }
  // The remainder needs somewhere to go. Regions claiming EVERY cell while Σ < body.power leaves
  // it unspreadable — dropped and reported (POWER_DROPPED), never silently added to a region.
  if (out.unclaimedCount == 0 && out.remainderPower > 0) out.droppedPower += out.remainderPower;
  out.appliedPower = body.power - out.droppedPower;

  const double remPerCell = out.unclaimedCount > 0
                                ? out.remainderPower / static_cast<double>(out.unclaimedCount)
                                : 0.0;
  std::vector<double> perRegion(nr, 0.0);
  for (std::size_t r = 0; r < nr; ++r)
    if (out.regionCellCount[r] > 0)
      perRegion[r] = body.regions[r].power / static_cast<double>(out.regionCellCount[r]);
  for (std::size_t n = 0; n < cells.size(); ++n)
    out.cellPower[n] =
        out.owner[n] >= 0 ? perRegion[static_cast<std::size_t>(out.owner[n])] : remPerCell;
  return out;
}

}  // namespace cryo::plate
