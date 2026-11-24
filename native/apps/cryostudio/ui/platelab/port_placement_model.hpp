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
//   - portWireframeEdges gives the 12 world-space edges the viewport draws per port.
//
// Ports are plate-local SI metres (the frame cryo::plate::resolveChannelPorts moves to world
// space). Exactly one inlet and one outlet (ChannelFlowSpec); a pick replaces that end's port,
// a sphere from an old file included. Derived writers (carryPortsWithDatum, the load-face clear)
// live in libs/app and never mark.
//
// The file sits under apps/cryostudio/ui/platelab, which cryostudio::determinism_guard scans:
// no clock, no randomness, fixed order everywhere.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "cryo/app/plate_geometry.hpp"  // PortPickResult
#include "cryo/types.hpp"               // PortBox, PortRegion, TriangleMesh, WettedMode
#include "ui/platelab/pick3d_model.hpp"
#include "ui/platelab/region_editor_model.hpp"

namespace cryo::app {
class AppState;
}

namespace cryostudio::ui {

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
void applyPortPlacement(cryo::app::AppState& st, PortEnd end, const cryo::PortBox& box);

/// The 12 edges of a port's box in WORLD metres: the plate-local region offset by `boundsMin`
/// (the plate bbox minimum, PlateViewportGeometry::bounds[0]). A sphere draws as its bounding
/// cube. Fixed edge order: the four x-parallel edges, then y, then z.
using PortEdge = std::array<std::array<double, 3>, 2>;
std::array<PortEdge, 12> portWireframeEdges(const cryo::PortRegion& port,
                                            const std::array<double, 3>& boundsMin);

// --------------------------------------------------------------------------------------------
// E18 2B.5 adds the port check below this line: the PortCheck cache, checkPorts and the status
// text. Nothing above depends on it.
// --------------------------------------------------------------------------------------------

}  // namespace cryostudio::ui
