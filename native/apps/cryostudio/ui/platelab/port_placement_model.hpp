// ============================================================================================
// port_placement_model.hpp — E18 2B (spec 2B "Click-to-place ports"): the Plate Lab's
// "Place inlet" / "Place outlet" tools, ImGui-free.
//
// Everything between a viewport click and the store write lives here, so the viewport
// (plate_viewport.cpp) and the shell (window_app.cpp) stay thin call sites:
//   - portClickRefusal decides EVERY refusal, and its text is what the user reads;
//   - portCommit turns a finished click or drag into a plate-local PortBox (through the CAD probe
//     cryo::app::portBoxFromFacePick) or a refusal;
//   - applyPortPlacement is the one user mutator behind PlateViewportDeps::placePort: it marks
//     the open document transaction (AppState::markUserEdit, E17 1B), so one pick is one undo
//     step, and a refused click never reaches it, so it changes and marks nothing;
//   - portWireframeEdges gives the 12 world-space edges the viewport draws per port;
//   - (E18 2B.5) checkPorts, the PortCheck cache and the status text give the Channels card the
//     engine's own port verdict (Uniform), and adaptivePortStatus reads Prepare's (Adaptive).
//
// Ports are plate-local SI metres (the frame cryo::plate::resolveChannelPorts moves to world
// space). Exactly one inlet and one outlet (ChannelFlowSpec); a pick replaces that end's port,
// a sphere from an old file included. Derived writers (carryPlateItemsWithDatum, the load-face
// clear) live in libs/app and never mark.
//
// The file sits under apps/cryostudio/ui/platelab, which cryostudio::determinism_guard scans:
// no clock, no randomness, fixed order everywhere.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/plate_backend_contract.hpp"  // PlatePreparationReport (2B.5 Adaptive status)
#include "cryo/app/plate_geometry.hpp"  // PortPickResult
#include "cryo/discretization.hpp"      // DiscretizationMode (2B.5 check key)
#include "cryo/types.hpp"               // PortBox, PortRegion, SimWarning, TriangleMesh, WettedMode
#include "ui/platelab/pick3d_model.hpp"
#include "ui/platelab/region_editor_model.hpp"

namespace cryo::app {
class AppState;
}

namespace cryostudio::ui {

/// Bounds shared by the port wireframe, picking and selection framing. Port coordinates
/// are relative to the plate mesh's minimum corner. Spherical ports draw as bounding cubes.
inline std::array<std::array<double, 3>, 2> portExtent(const cryo::PortRegion& port) {
  if (const auto* box = std::get_if<cryo::PortBox>(&port)) return {box->min, box->max};
  const auto& sphere = std::get<cryo::PortSphere>(port);
  std::array<std::array<double, 3>, 2> bounds{};
  for (std::size_t axis = 0; axis < 3; ++axis) {
    bounds[0][axis] = sphere.center[axis] - sphere.radius;
    bounds[1][axis] = sphere.center[axis] + sphere.radius;
  }
  return bounds;
}

enum class PortEnd : std::uint8_t { Inlet, Outlet };

/// The port end a placement tool writes, or nullopt for the non-port tools.
std::optional<PortEnd> portEndForTool(PlacementTool tool);
/// "inlet" | "outlet".
const char* portEndName(PortEnd end);
/// The undo label of a pick: "Place inlet" | "Place outlet".
const char* portEditLabel(PortEnd end);

/// The port tools exist only where ports mean something: channels on and the InternalChannels
/// wetted mode (flooded, bath and channels-off views hide them). The shell sets
/// PlateViewportDeps::placePort only when this holds, and the viewport shows the radios only
/// with placePort set.
bool portToolsOffered(bool channelsEnabled, cryo::WettedMode wettedMode);

/// Tooltip on every port writer the generator lock disables (spec 2B "Generator lock").
inline constexpr const char* kPortGeneratorLockTooltip = "Detach the generator to edit ports";

/// Positive-volume overlap of a candidate box with an existing port (box or sphere). Touching
/// faces do not overlap.
bool portRegionsOverlap(const cryo::PortBox& box, const cryo::PortRegion& other);

/// Why a port click is refused, or nullopt when it is accepted. The only place a port refusal is
/// decided. Refuses, in this order: a miss or a tilted face; a SourceBody owner; the IHS slab
/// (`hit.surface == ihsSurface`, the CadPlan index); then, when `probe` is given, the probe's own
/// refusal (no void under the point, a void reaching the opposite face, unreadable geometry,
/// an invalid pick); then, when `otherPort` is given, a box intersecting it. The -z face is
/// allowed. Exterior air is not refused here: an open-bore cavity stays exterior until both
/// ports seal it, so the leak verdict comes from the port check.
///
/// The viewport calls it at press time without a probe (hit, owner and IHS only), and portCommit
/// calls it again at release with the probe and the other port.
/// `end` is the port being placed; `otherPort` is the opposite end's port.
std::optional<std::string> portClickRefusal(PortEnd end, const CadRayHit& hit,
    const Pick3dOwner& owner, std::optional<std::size_t> ihsSurface,
    const cryo::app::PortPickResult* probe = nullptr,
    const std::optional<cryo::PortRegion>& otherPort = std::nullopt);

/// The release half of a port gesture. `place` is true iff the shell should write `box` (plate-
/// local metres) into `end`; `message` is what the viewport shows either way. A click uses the
/// editor's footprint (width × height mm, the shared 5 mm default) centred on the pick; a drag on
/// one face sizes it like a load drag. `plateMesh` and `bounds` are the plate mesh and its bbox
/// (PlateViewportGeometry::mesh / bounds); the probe is cryo::app::portBoxFromFacePick.
/// `canPlacePort` false (no store to write to) claims nothing: place false, empty message.
struct PortCommit {
  bool place{false};
  PortEnd end{PortEnd::Inlet};
  cryo::PortBox box;
  std::string message;
  /// The probe that sized the box (empty when no probe ran).
  cryo::app::PortPickResult probe;
};
PortCommit portCommit(const RegionEditorState& editor, const CadRayHit& start,
    const CadRayHit& end, const Pick3dOwner& endOwner, bool releasedOverViewport,
    const cryo::TriangleMesh* plateMesh,
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds,
    std::optional<std::size_t> ihsSurface, const std::optional<cryo::PortRegion>& inlet,
    const std::optional<cryo::PortRegion>& outlet, bool canPlacePort);

/// The store write behind PlateViewportDeps::placePort (window_app.cpp). A user mutator: it marks
/// the open transaction with portEditLabel(end) first, stores the box in plate.channels.inlet or
/// .outlet and advances plateInputRevision. Inside one shell transaction one call is one undo
/// step; outside a transaction the mark is a no-op (headless paths record nothing).
/// E18 2B.5 ([F] ruling 24): a box equal to the stored port (a PortBox with the same min and max)
/// returns early: nothing is marked and plateInputRevision does not advance, so the preview and
/// the result do not read as stale when nothing changed.
void applyPortPlacement(cryo::app::AppState& st, PortEnd end, const cryo::PortBox& box);

/// The 12 edges of a port's box in WORLD metres: the plate-local region offset by `boundsMin`
/// (the plate bbox minimum, PlateViewportGeometry::bounds[0]). A sphere draws as its bounding
/// cube. Fixed edge order: the four x-parallel edges, then y, then z.
struct PortSelectionHit {
  PortEnd end;
  double distance;
};
/// Pick the nearest displayed port envelope. A solid in front occludes it unless through-selection is on.
std::optional<PortSelectionHit> pickPlatePort(const std::optional<cryo::PortRegion>& inlet,
    const std::optional<cryo::PortRegion>& outlet, const std::array<double, 3>& boundsMin,
    const CursorRay& ray, std::optional<double> nearestSurface, bool selectThroughSurfaces,
    double surfaceTolerance);

using PortEdge = std::array<std::array<double, 3>, 2>;
std::array<PortEdge, 12> portWireframeEdges(const cryo::PortRegion& port,
                                            const std::array<double, 3>& boundsMin);

// --------------------------------------------------------------------------------------------
// E18 2B.5 adds the port check below this line: the PortCheck cache, checkPorts and the status
// text. Nothing above depends on it.
//
// Uniform: checkPorts runs the engine's own cryo::plate::resolveChannelPorts on the placement
// preview grid (the grid the viewport already builds, with the engine's IHS and source-body
// augmentation), so the card reads the same verdict the solve will reach. It is cached on what it
// reads (the preview grid, inlet, outlet, wetted mode, channels enabled, method), never on
// plateInputRevision, so a watts or label edit does not re-run it. The check is a derived reader:
// it writes no AppState, never marks and never claims the Engine Coordinator.
// Adaptive: the verdict is the Prepare / check Adaptive report's (solver_thread.cpp
// preparePlateReport runs prepareAdaptiveChannels after a successful prepare); adaptivePortStatus
// reads it.
// --------------------------------------------------------------------------------------------

/// The Uniform port verdict: fed channels and the engine's port warnings, in engine order.
struct PortCheck {
  /// A check ran (Uniform, channels on in InternalChannels, both ports set, a usable preview).
  bool ran{false};
  /// At least one channel is fed by both ports and no port warning is Critical (the couple runs).
  bool feeds{false};
  std::size_t fedChannels{0};
  /// resolveChannelPorts' warnings (CHANNEL_PORT_LEAK / _UNMATCHED / _SNAPPED, CHANNEL_UNFED).
  std::vector<cryo::SimWarning> warnings;
  /// The one-line verdict: "N channel(s) fed" or the engine's warning text (see portCheckStatus).
  std::string status;
  /// placementPreviewNote of the grid the check ran on, set only when that preview was coarsened
  /// (or could not be built); the status line shows it after the verdict.
  std::string previewNote;
};

/// The engine's port resolution on the preview grid. Ports are plate-local, so meshMin is the
/// plate mesh's bbox minimum (cryo::plate::meshBounds, as the couples pass it). `addedLayers` and
/// `plateTopLayer` are passed only when a source body is placed in the preview, mirroring
/// simulate.cpp (`prep.bodiesActive`): an IHS slab augments the grid too, but the coupled solve
/// runs it at zero layers with no top bound, and so does this check. `preview` must be ok.
PortCheck checkPorts(const PlacementPreview& preview, const cryo::TriangleMesh& plateMesh,
                     const cryo::PortRegion& inlet, const cryo::PortRegion& outlet);

/// The status line for a check that ran: Critical warning messages (engine text, byte for byte,
/// joined by one space) when any is Critical; otherwise "1 channel fed" / "N channels fed", or
/// "No channel is fed by both port regions." when none is, followed by ". " and the remaining
/// warning messages when there are any.
std::string portCheckStatus(std::size_t fedChannels, const std::vector<cryo::SimWarning>& warnings);

/// Whether the Uniform check applies: channels on, InternalChannels, Uniform method and both ports
/// set. Otherwise the cache holds an empty PortCheck and the check does not run.
bool uniformPortCheckWanted(bool channelsEnabled, cryo::WettedMode wettedMode,
                            cryo::DiscretizationMode method,
                            const std::optional<cryo::PortRegion>& inlet,
                            const std::optional<cryo::PortRegion>& outlet);

/// Everything checkPorts reads. The preview grid is compared by owner identity (a rebuilt preview
/// is a new allocation) and raw address, like PlacementPreviewKey compares meshes; the ports by
/// exact value.
struct PortCheckKey {
  std::weak_ptr<const PlacementPreview> grid;
  const PlacementPreview* gridPtr{nullptr};
  std::optional<cryo::PortRegion> inlet;
  std::optional<cryo::PortRegion> outlet;
  cryo::WettedMode wettedMode{cryo::WettedMode::InternalChannels};
  bool enabled{false};
  cryo::DiscretizationMode method{cryo::DiscretizationMode::Uniform};
};

/// The cached Uniform check, held by PlateLabUiState. `runs` counts checkPorts calls (cache
/// diagnostics for the tests).
struct PortCheckCache {
  std::optional<PortCheckKey> key;
  PortCheck check;
  std::uint64_t runs{0};
};

/// Re-run checkPorts only when the key changed, and return the cached verdict. `preview` is the
/// placement preview for the current plate (PlacementPreviewCache::grid after
/// ensurePlacementPreview); `plateMesh` is the mesh it was built from. When the check does not
/// apply (uniformPortCheckWanted false, no mesh or no preview) the cached check is empty
/// (`ran` false); a preview that could not be built gives a status naming why.
const PortCheck& refreshPortCheck(PortCheckCache& cache,
    const std::shared_ptr<const PlacementPreview>& preview, const cryo::TriangleMesh* plateMesh,
    const std::optional<cryo::PortRegion>& inlet, const std::optional<cryo::PortRegion>& outlet,
    cryo::WettedMode wettedMode, bool channelsEnabled, cryo::DiscretizationMode method);

/// The cached verdict when it describes these ports, wetted mode, enabled flag and method
/// (the card draws before the shell's per-frame refresh, so a port edited this frame shows no
/// stale verdict); nullptr otherwise or when no check ran.
const PortCheck* currentPortCheck(const PortCheckCache& cache,
    const std::optional<cryo::PortRegion>& inlet, const std::optional<cryo::PortRegion>& outlet,
    cryo::WettedMode wettedMode, bool channelsEnabled, cryo::DiscretizationMode method);

/// The Adaptive status line from the Prepare / check Adaptive report. `current` is false when the
/// report describes earlier inputs. `portsChecked` says whether the prepared input carried
/// channels: preparePlateReport checks the ports only then, so without them (two-phase from a
/// cycle not yet solved, a manual flow or pressure of zero; AppState::effectiveChannelSpec
/// absent) a Completed report is no port verdict and the line stays neutral, never the pass text.
/// A report that failed after the geometry was prepared (it carries mesh statistics) failed on
/// the port verdict, which preparePlateReport appends last.
std::string adaptivePortStatus(const std::optional<cryo::app::PlatePreparationReport>& report,
                               bool current, bool portsChecked);

}  // namespace cryostudio::ui
