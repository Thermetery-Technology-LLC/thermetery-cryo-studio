// ============================================================================================
// cryo/app/plate_geometry.hpp — pure geometry helpers for the plate-lab UI.
//
// [F]-OWNED CONTRACT (E3/N7.0). 1:1 port of src/ui/platelab/geometry.ts — the PORTED SUBSET.
// SI units (meters, W, K) unless noted. No ImGui, no rendering: everything ctest-able
// (transliterate geometry.test.ts for the functions below).
//
// NOT ported (recorded scope note, not an omission): extractSurfaceVoxels, finiteTempRange,
// tempColor, channelColor, qualityColor, channelProfileValue. Those exist solely for the web
// three.js Viewport3D; the native viewport keeps its own render path (cryo/plate/viz.hpp,
// N4.4 CPU painter) and the N7 plan scopes the viewport out of parity work.
// ============================================================================================
#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "cryo/types.hpp"

namespace cryo::app {

/// Editor snap step: 0.5 mm in meters (geometry.ts SNAP_M).
inline constexpr double kSnapM = 0.0005;

/// Fraction of the longest-axis extent used as the auto-proposed port band thickness
/// (geometry.ts PORT_BAND_FRAC).
inline constexpr double kPortBandFrac = 0.06;

/// Snap a length/coordinate (m) to the editor grid: Math.round(v/step)·step. JS Math.round
/// is half-UP (toward +∞) — NOT std::round's half-away-from-zero: they diverge for negative
/// quotients, which drag deltas DO produce (dragRect snaps BEFORE clamping). Implement the
/// quotient rounding as std::floor(q + 0.5) (the N6 jsRoundTo precedent); the ctest pins a
/// negative half case.
double snapM(double v, double step = kSnapM);

double clamp(double v, double lo, double hi);

/// Heat flux of a source in W/cm² (power over footprint area). NaN when the footprint area
/// is not positive (mirrors the web NaN → '—' formatting path).
double fluxWcm2(const cryo::HeatSourceRect& s);

/// E13/P2 (D-E13-18): the SAME flux over an explicit footprint (W, m, m) — a 3-D source body is
/// not a HeatSourceRect, and the load-map editor's body meta line needs the identical arithmetic.
/// The rect overload FORWARDS here, so every existing fluxWcm2 pin holds byte-for-byte.
double fluxWcm2(double powerW, double wM, double dM);

double totalPower(const std::vector<cryo::HeatSourceRect>& sources);

/// Axis-aligned rectangle by min-corner + extents, any consistent unit (geometry.ts
/// RectXYWD).
struct RectXYWD {
  double x{0}, y{0}, w{0}, d{0};
};

/// True when two AABBs overlap; edge/corner contact COUNTS (inclusive comparisons) — a
/// marquee whose border just grazes a source still selects it. AABB overlap is invariant
/// under per-axis monotonic remaps, so the plate↔svg y-flip is irrelevant here.
bool rectsIntersect(const RectXYWD& a, const RectXYWD& b);

/// Rigid group translation delta (geometry.ts groupMoveDelta, verbatim math). Snap is
/// anchored to the GRABBED rect: dxSnap = snapM(anchor.x + dx) − anchor.x (y alike) — the
/// anchor lands on the same on-grid target the single-rect move path produces, for on- AND
/// off-grid anchors (preset-centered sources are generically off-grid); snapping the raw
/// delta instead would lose the 0.5 mm grid permanently. Then per axis the delta is clamped
/// to the tightest member constraint — each member keeps x ∈ [0, max(0, plateW − w)] and
/// y ∈ [0, max(0, plateD − d)] — so a one-member group reproduces a plain move exactly.
/// Empty members ⇒ the snapped delta unclamped. Inputs in meters.
struct GroupDelta {
  double dx{0}, dy{0};
};
GroupDelta groupMoveDelta(const cryo::HeatSourceRect& anchor,
                          const std::vector<cryo::HeatSourceRect>& members, double dx,
                          double dy, double plateW, double plateD);

/// Marquee hit test (geometry.ts marqueeHits): indices of sources whose RENDERED svg-mm AABB
/// intersects the band — built exactly as the editor renders: y-flipped
/// (sy = Dmm − mm(y + d)) with the 0.1 mm minimum visual extent, so a hairline source is
/// selectable by the band that visually touches it. `band` is svg-mm min-corner + extents.
/// Ascending indices (the web returns a Set; the sorted vector is the deterministic mirror).
std::vector<int> marqueeHits(const RectXYWD& band,
                             const std::vector<cryo::HeatSourceRect>& sources, double Dmm);

/// Offset preset-built sources so the preset footprint is centered on the plate footprint.
/// `fits` is false when the preset is larger than the plate in either axis (eps 1e-9).
struct CenteredPreset {
  std::vector<cryo::HeatSourceRect> sources;
  bool fits{true};
};
CenteredPreset centerPresetSources(const std::vector<cryo::HeatSourceRect>& sources,
                                   double presetW, double presetD, double plateW, double plateD);

/// Auto-propose inlet/outlet port regions: two axis-aligned box bands at the two ends of the
/// mesh bounding box's LONGEST HORIZONTAL axis (x=0 or y=1 — z is thickness and never chosen;
/// ties resolve to x). Each band is kPortBandFrac of that axis' extent thick and spans the
/// full cross-section in the other two axes. Coordinates are PLATE-LOCAL (bbox min
/// subtracted). nullopt when the bounds are degenerate (no positive horizontal extent).
struct ProposedPorts {
  cryo::PortRegion inlet;
  cryo::PortRegion outlet;
};
std::optional<ProposedPorts> proposePorts(const std::array<double, 3>& boundsMin,
                                          const std::array<double, 3>& boundsMax);

struct JunctionEstimate {
  std::string label;
  /// Mean temperature of the lowest solid voxel in each column under the source, K.
  /// NaN if no columns hit.
  double meanT{0};
  /// Number of voxel columns that contributed.
  int columns{0};
};

/// Cheap per-source "junction" estimate: for every voxel column whose center lies inside the
/// source rectangle, take the lowest (smallest k) solid voxel's temperature and average.
/// Source rects are plate-local (relative to mesh bbox min). Label falls back to
/// "source N" (1-based) when the rect has no/empty label — verbatim geometry.ts.
std::vector<JunctionEstimate> junctionEstimates(const cryo::VoxelGridInfo& grid,
                                                const std::vector<uint8_t>& solid,
                                                const std::vector<float>& T,
                                                const std::array<double, 3>& boundsMin,
                                                const std::vector<cryo::HeatSourceRect>& sources);

}  // namespace cryo::app
