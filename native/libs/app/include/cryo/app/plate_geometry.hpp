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
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/types.hpp"

namespace cryo::app {

/// Explicit snap utility step, 0.5 mm in metres. Authoring does not snap implicitly.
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

/// Continuous rigid group translation, clamped to the tightest member bounds on each axis.
/// No quantization: an off-grid anchor and a zero delta preserve authored geometry.
/// Empty members leave the delta unclamped. Inputs in metres; anchor retained for API stability.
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

// --------------------------------------------------------------------------------------------
// E18 2B.3 (spec 2B "Picking"): size a port box from a click on a plate face.
//
// The probe is a CAD ray cast, not a voxel pass: Adaptive builds no placement preview grid and
// no UI voxel pass runs, so the mesh itself is the only thing that knows where the cavity is.
// It starts on the picked face's BBOX PLANE (not at the clicked triangle), above the footprint
// centre, and runs inward along the face normal to the opposite bbox plane. Every triangle the
// ray crosses gives a depth; depths closer than kPortProbeMergeM merge (a ray through a shared
// edge or vertex hits each triangle that owns it). Parity then splits the ray into alternating
// non-solid and solid intervals, starting non-solid at the face plane:
//   [0, c0] [c0, c1] [c1, c2] ... [c(n-1), D]   (non-solid, solid, non-solid, ...).
// The first non-solid interval longer than the merge tolerance is the void [a, b]. A closed lid
// gives c0 = 0, so the void is [c1, c2]; an open bore gives c0 > 0, so the void is [0, c0] and a
// click straight down a bore still anchors the box at the mouth.
//
// E18 2A.7: a face below the bbox plane. When c0 > 0 the air [0, c0] is sampled halfway down:
//   * not walled in on all four in-plane sides: the click is on a lower face (a stepped lid, an
//     end face between mounting ears), whose CAD hit is c0. The probe starts there: the void is
//     the next non-solid interval under that face, and the box runs from that void's roof (not
//     from the face plane) to the depth below;
//   * walled in, and a void under c0 inside the plate (an interior non-solid interval of at least
//     kPortProbeMergeM, not the last one, which is open to the opposite face): an open bore and a
//     recessed lid cannot be told apart, and the pick is refused (RecessOverCavity);
//   * walled in, with no void under c0: an open bore, as above. A blind recess reads the same
//     way, and the port check flags the box it gives.
//
// Box: in-plane it spans the w × h footprint centred on `point`, clamped to the bbox; along the
// normal it runs from the face plane to depth a + min((b − a)/2, min(w, h)/2). So the box reaches
// halfway into the cavity, never deeper than half the footprint's short side past its roof.
// Coordinates are PLATE-LOCAL (bounds min subtracted), the frame every port writer uses and
// cryo::plate::resolveChannelPorts moves to world space (E18 2B.1).
//
// Refusals the probe decides (portClickRefusal in the viewport model adds the ones that need the
// CAD plan: tilted face, source-body owner, IHS slab, overlap with the other port):
//   NoCavity      — solid all the way down (or empty), no void under the point;
//   ThroughPlate  — the first void runs out of the opposite face (a through slot or hole);
//   Unreadable    — an odd crossing count, so inside and outside cannot be told apart
//                   (an open mesh, or a ray grazing a silhouette edge);
//   InvalidPick   — non-finite or non-positive inputs, degenerate bounds, or a point outside
//                   the bbox in the face plane;
//   RecessOverCavity — walled-in air above the first crossing with a void under it (E18 2A.7):
//                   a bore and a recessed lid cannot be told apart; the typed fields place it.
// No clock, no randomness, fixed triangle order: a rerun is bit-stable.
// Native-only: no src/ui/platelab/geometry.ts counterpart (web click-to-place is out of scope,
// D-E18-8), so this block sits outside the ported subset the banner above describes.
// --------------------------------------------------------------------------------------------

/// Probe crossings closer than this along the ray merge into one (metres).
inline constexpr double kPortProbeMergeM = 1e-7;

enum class PortPickRefusal : std::uint8_t {
  None,
  InvalidPick,
  NoCavity,
  ThroughPlate,
  Unreadable,
  RecessOverCavity,  // E18 2A.7 ([F] amendment B)
};

/// The one-line reason shown for a refusal; empty for None.
const char* portPickRefusalText(PortPickRefusal refusal);

struct PortPickResult {
  /// The sized box, plate-local metres. Set iff refusal == None.
  std::optional<cryo::PortBox> box;
  PortPickRefusal refusal{PortPickRefusal::None};
  /// portPickRefusalText(refusal): empty iff the box is set.
  std::string reason;
  /// Merged crossing depths along the inward normal, metres from the face plane, ascending.
  /// Filled whenever the probe ran (also on NoCavity / ThroughPlate / Unreadable).
  std::vector<double> crossings;
  /// The void interval [voidStart, voidEnd] and the box depth, metres from the face plane.
  /// Meaningful iff the box is set.
  double voidStart{0};
  double voidEnd{0};
  double depth{0};
};

/// Size a port box from a pick on `face` of the plate mesh. `mesh` and `point` are in the mesh
/// (world) frame; `bounds` is the plate mesh bbox {min, max}; `w` and `h` (metres) are the
/// footprint along the face's two in-plane axes in ascending world order (axis x ⇒ (y, z),
/// axis y ⇒ (x, z), axis z ⇒ (x, y), the D-E14-7 convention). Only the in-plane coordinates of
/// `point` are read. See the block comment above.
PortPickResult portBoxFromFacePick(const cryo::TriangleMesh& mesh,
                                   const std::array<std::array<double, 3>, 2>& bounds,
                                   cryo::LoadFaceDir face, const std::array<double, 3>& point,
                                   double w, double h);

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
