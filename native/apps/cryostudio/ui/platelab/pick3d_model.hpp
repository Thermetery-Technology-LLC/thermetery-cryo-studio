// ============================================================================================
// pick3d_model.hpp — E14/M5: pre-solve 3-D pick infrastructure for the Plate Lab viewport.
//
// READ-ONLY BY CONSTRUCTION. Nothing here authors anything or touches the store: it answers
// "what is the cursor over, which face of it, and what would I type into the load map to land
// there". Authoring (the modal place-region/place-load tool) is M6.
//
// All logic is ImGui-free and lives here with its own ctest (cryostudio::pick3d_model), per the
// GUI model/view split; the panel file (plate_viewport.cpp) only draws the strings this returns.
// The file sits under apps/cryostudio/ui/platelab, which `cryostudio::determinism_guard` scans —
// deliberately, because D-E14-21 forbids hiding pick math in render3d.cpp to escape that scan.
// So: no clock, no randomness, no thread-count query, fixed index order everywhere. (The guard
// is a plain token grep over this directory, so even naming a forbidden primitive in a comment
// trips it — which is the point.)
//
// WHICH CAMERA. The Plate Lab already owns its ray machinery: cryostudio::cursorRay
// (render3d.hpp) inverts the SAME cryostudio::OrbitCamera the viewport renders through, so this
// model consumes a plain world-space ray and no bridging is needed. The Workshop's
// cryo::app::workshop::{WorkshopCamera, rayFromCamera, pickScene} is a DIFFERENT, incompatible
// stack (+Y up, three.js parity, position/target pose, NDC y-up input) in a different library;
// it is NOT reused and NOT bridged. See the M5 report.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/types.hpp"  // LoadFaceDir, SourceBodySpec, VoxelGridInfo
#include "render3d.hpp"    // CadSurfaceRef
#include "ui/platelab/cad_plan.hpp"

namespace cryostudio::ui {

// --------------------------------------------------------------------------------------------
// Ray-triangle pick over the CAD surfaces (the PRE-solve preview, where there is no voxel grid
// to DDA). Möller–Trumbore in f64 over the f32 position soup, DOUBLE-SIDED to match the
// renderer's DoubleSide shading, nearest-t wins, exact ties broken by ascending
// (surface index, triangle index) — order-free by construction, so a rerun is bit-stable.
// --------------------------------------------------------------------------------------------

struct CadRayHit {
  bool hit{false};
  std::size_t surface{0};   ///< index into the CadPlan::surfaces the ray was tested against
  std::size_t triangle{0};  ///< triangle index within that surface's positions soup
  double t{0};              ///< ray parameter of the hit (metres along a unit `dir`)
  std::array<double, 3> point{};   ///< world hit point
  std::array<double, 3> normal{};  ///< unit geometric normal, oriented AGAINST the ray
  /// Entered face in the shipped BoundaryFaces/`cryo::LoadFaceDir` convention (0:-x 1:+x 2:-y
  /// 3:+y 4:-z 5:+z), or -1 when the hit triangle is NOT axis-aligned — a tilted CAD facet has
  /// no face to author against and the readout says so rather than rounding to a lie.
  std::int32_t dir{-1};
};

/// Nearest hit along the ray. `dir` need not be normalized, but `t` is in units of |dir|.
/// GHOST surfaces (hidden imported bodies) are skipped unless `includeGhost`: the user hid them,
/// so naming them under the cursor would report an object that is not really there.
CadRayHit pickCadSurfaces(const std::vector<CadSurfaceRef>& surfaces,
                          const std::array<double, 3>& origin, const std::array<double, 3>& dir,
                          bool includeGhost = false);

// --------------------------------------------------------------------------------------------
// In-plane parameterisation (D-E14-7): for a face whose axis is `a`, (u, v) are the two REMAINING
// world axes in ASCENDING order — axis x ⇒ (y, z); axis y ⇒ (x, z); axis z ⇒ (x, y), the shipped
// load-map meaning. Returned as the world-axis indices (0=x, 1=y, 2=z).
// --------------------------------------------------------------------------------------------
inline std::array<int, 2> loadFaceInPlaneAxes(std::int32_t dir) {
  const int axis = (dir >= 0 && dir < 6) ? dir / 2 : 2;
  if (axis == 0) return {1, 2};
  if (axis == 1) return {0, 2};
  return {0, 1};
}
/// 'x' | 'y' | 'z' for a world-axis index; 'x' for anything out of range.
char worldAxisChar(int axis);

// --------------------------------------------------------------------------------------------
// The hover readout. One line naming the OWNER, the FACE, and the plate-local in-plane
// coordinates in MILLIMETRES — the two numbers a user would type into the load map to land a
// rect exactly there.
// --------------------------------------------------------------------------------------------

enum class PickOwnerKind : std::uint8_t { None, Plate, ImportedComponent, SourceBody };

struct Pick3dOwner {
  PickOwnerKind kind{PickOwnerKind::None};
  int index{-1};    ///< component index, or index into the sourceBodies array; -1 for the plate
  std::string id;   ///< the source body's authored id when known; empty otherwise
};

/// Attribute a picked CAD surface. `sourceBodies` is the SAME vector the plan was built from
/// (used only to recover a body's authored id); an out-of-range index degrades to the index.
Pick3dOwner cadPickOwner(const CadPlan& plan, std::size_t surfaceIndex,
                         const std::vector<cryo::SourceBodySpec>& sourceBodies);

struct Pick3dReadout {
  /// True ⇒ `text` names a real (owner, face, u, v). False ⇒ nothing is under the cursor, or the
  /// picker is off; `disabledReason` distinguishes the two (non-empty ⇒ off).
  bool valid{false};
  std::string disabledReason;
  Pick3dOwner owner;
  std::int32_t dir{-1};
  std::string ownerText;  ///< "plate" | "component 2" | "body gpu-1"
  std::string faceText;   ///< "-x" … "+z", or the not-axis-aligned marker
  double u{0};            ///< plate-local in-plane coordinate, MILLIMETRES
  double v{0};
  char uAxis{'x'};
  char vAxis{'y'};
  std::string text;  ///< the byte-pinned one-line readout the panel prints verbatim
};

/// (M5 acceptance (v)) Why the face picker is off, or nullptr when it is on. The documented
/// DDA/renderer divergence (render3d.hpp) lets a cutoff pick return a cell the renderer never
/// painted; that is tolerable for a temperature tooltip and NOT tolerable for a readout whose
/// whole purpose is to hand the user coordinates to author with. The shipped temperature
/// tooltip is deliberately left alone.
const char* pick3dDisabledReason(int cutoff3d);

/// The cutoff a viewport pick must honour. The pre-solve CAD preview never renders through the
/// z-cutoff and its slider exists only post-solve, so a cutoff left over from a dropped result
/// is not applied there (-1); the post-solve voxel views keep theirs.
int placementPickCutoff(bool cadPreview, int cutoff3d);

/// Readout for a PRE-solve CAD hit. `datum` is the plate-local origin the load map measures from
/// — the mesh bbox MIN corner (`HeatSourceRect::x` is "min-corner x from mesh bbox min"), so the
/// u/v this prints are exactly the numbers the 2-D editor shows for the same point.
Pick3dReadout cadPickReadout(const CadPlan& plan, const CadRayHit& hit,
                             const std::vector<cryo::SourceBodySpec>& sourceBodies,
                             const std::array<double, 3>& datum);

/// Readout for a POST-solve voxel hit. The function is datum-agnostic: u/v are
/// (world - datum)·1e3 (M5 acceptance (vi)). plate_viewport passes the SAME stable datum as
/// `cadPickReadout`, the plate mesh bbox MIN corner, and falls back to `grid.origin` only when
/// there are no mesh bounds (no authoring is offered then).
///
/// DATUM HAZARD (D-E14-7), resolved at the call site in M6: `augmentGridForBodies` shifts
/// `grid.origin[2]` DOWN by addedLayers·dx and leaves x/y alone, so passing `grid.origin` would
/// measure a side face's z from the augmented floor instead of the plate's bottom bbox plane.
/// Authoring never uses this readout: it picks CAD surfaces against the plate datum, and
/// `checkLoadPlacement` (region_editor_model) converts that datum to the grid origin itself.
Pick3dReadout voxelPickReadout(const cryo::VoxelGridInfo& grid, const VoxelFacePick& pick,
                               const std::array<double, 3>& datum, int cutoff3d);

/// Convenience: the whole pre-solve path from a cursor ray, including the cutoff refusal.
Pick3dReadout cadPickReadoutFromRay(const CadPlan& plan,
                                    const std::vector<cryo::SourceBodySpec>& sourceBodies,
                                    const std::array<double, 3>& datum,
                                    const std::array<double, 3>& origin,
                                    const std::array<double, 3>& dir, int cutoff3d);

}  // namespace cryostudio::ui
