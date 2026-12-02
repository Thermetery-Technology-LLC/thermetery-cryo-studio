#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "cryo/types.hpp"
#include "ui/platelab/pick3d_model.hpp"

namespace cryo::plate {
struct VoxelGrid;
}

namespace cryostudio::ui {

/// Defined in placement_preview.hpp (it needs cryo_plate's voxelize.hpp, which the cryo_core-only
/// viewport-model tests that include this header do not have on their include path).
struct PlacementPreview;

/// Inlet / Outlet (E18 2B): the port tools; port_placement_model owns their refusals and commit.
enum class PlacementTool { Orbit, Region, Load, Inlet, Outlet, Measure };
enum class RegionGeomField { X, Y, Z, W, D, H };

struct RegionEditorState {
  PlacementTool tool{PlacementTool::Orbit};
  double power{30.0};
  double widthMm{5.0};
  double heightMm{5.0};
  /// Region extent along the picked face's NORMAL. Not the body list's "depth", which is the
  /// region's offset below the body top (HeatRegionSpec::z).
  double thicknessMm{1.0};
  std::string message;
  std::optional<CadRayHit> dragStart;
  Pick3dOwner dragOwner;
  bool dragMoved{false};  ///< screen-pixel drag threshold, independent of physical model scale
};

/// Arm a tool (Orbit disarms) the way the tool radios and Escape do: a drag in flight and the
/// last outcome message are dropped.
void selectPlacementTool(RegionEditorState& editor, PlacementTool tool);
/// Escape disarms only while the viewport column has focus or the pointer and no text field is
/// being edited, so cancelling a field edit or a combo elsewhere leaves the tool armed.
bool placementEscapeCancels(bool escapePressed, bool viewportFocusedOrHovered,
                            bool textInputActive);
/// Recover invalid/nonpositive tool dimensions to defaults; preserve all positive precision.
void clampPlacementFields(RegionEditorState& editor);

/// Which mouse button orbits the view this frame. Right-drag always orbits a 3-D view; left-drag
/// orbits only while no tool is armed, so an armed left drag authors instead (M6 iv).
enum class OrbitDrag { None, Left, Right };
OrbitDrag placementOrbitDrag(bool viewCanOrbit, bool armed, bool leftDragging,
                             bool rightDragging);
/// Why a press cannot start a placement drag on this hit, or nullptr when it can.
const char* placementClickRefusal(PlacementTool tool, const CadRayHit& hit,
                                  const Pick3dOwner& owner);

struct PlacementGesture {
  bool valid{false};
  bool dragged{false};
  std::array<double, 3> point{};
  double widthMm{0};
  double heightMm{0};
};
PlacementGesture placementGesture(const CadRayHit& start, const CadRayHit& end,
    const Pick3dOwner& startOwner, const Pick3dOwner& endOwner,
    double defaultWidthMm, double defaultHeightMm, bool screenDragged = false);
std::array<std::array<double, 3>, 2> loadGestureProbePoints(const PlacementGesture& gesture,
    const CadRayHit& start, const CadRayHit& end, const cryo::HeatSourceRect& load,
    const std::array<double, 3>& plateDatum, double voxelSize);
// Exact face context. Absence is legacy -Z; original indices and other-face selection survive.
std::vector<std::size_t> plateFaceSourceIndices(const std::vector<cryo::HeatSourceRect>&, int face,
    const std::optional<std::array<std::array<double,3>,2>>& plateBounds = {},
    const std::optional<cryo::IhsBlockSpec>& ihs = {});
std::set<int> plateFaceSourceSelection(const std::set<int>&,
    const std::vector<cryo::HeatSourceRect>&, int face);
std::set<int> planarSourceSelection(const std::set<int>& selected,
                                    const std::vector<cryo::HeatSourceRect>& sources);

cryo::HeatRegionSpec withRegionGeom(cryo::HeatRegionSpec region, RegionGeomField field,
                                    double valueMm, const cryo::SourceBodySpec& body);
cryo::HeatRegionSpec regionFromPick(const cryo::SourceBodySpec& body, int dir,
                                    const std::array<double, 3>& worldPoint,
                                    const std::array<double, 3>& plateDatum,
                                    double widthMm, double heightMm, double thicknessMm,
                                    double power);
cryo::HeatRegionSpec withRegionFace(cryo::HeatRegionSpec region, int oldDir, int newDir,
                                    const cryo::SourceBodySpec& body);
std::vector<cryo::HeatRegionSpec> withDuplicatedRegion(
    std::vector<cryo::HeatRegionSpec> regions, std::size_t index,
    const cryo::SourceBodySpec& body);
cryo::HeatSourceRect loadFromPick(int dir, const std::array<double, 3>& worldPoint,
                                 const std::array<double, 3>& plateDatum,
                                 double widthMm, double heightMm, double power);
/// Move source `index` to `face` (4, -z, is stored as no face). The coordinate along the world
/// axis both faces share is carried over, the remaining slot takes the old face's other axis,
/// and the exact rect is then clamped onto the new face like a typed edit
/// (position first, so a stale offset never collapses the size). `plateExtent` is the plate bbox
/// size (x, y, z).
std::vector<cryo::HeatSourceRect> withSourceFace(std::vector<cryo::HeatSourceRect> sources,
                                                 std::size_t index, int face,
                                                 const std::array<double, 3>& plateExtent);
/// The note a source on a non -z face carries in the source list.
const char* faceLoadWettingNote();

struct PlacementCheck {
  bool ok{false};
  std::int64_t pickedCell{-1};
  std::vector<std::int64_t> chargedCells;
  std::string reason;
};
/// Compare the actual picked surface with the engine's first-solid face walk. Coordinates are
/// corrected from the stable plate datum to the (possibly augmented) grid datum before the walk.
/// With `cellOwner`, every column of the rectangle must land on the picked cell's owner: a rect
/// whose skyline reaches a source body or the IHS slab would charge that body, not the face.
PlacementCheck checkLoadPlacement(const cryo::VoxelGridInfo& grid,
                                   const std::vector<std::uint8_t>& solid,
                                   const std::array<double, 3>& plateDatum,
                                   const std::array<double, 3>& pickedPoint,
                                   const cryo::HeatSourceRect& load,
                                   const std::vector<std::int32_t>* cellOwner = nullptr);
/// The engine's two plan-view guards (simulate_prep.hpp), which test the RAW rectangle before any
/// cell exists and so cannot be predicted from cell owners: the IHS coverage loop (every rect
/// with a footprint, face loads included) refuses a partial overlap of the slab footprint or an
/// edge-flush landing at this voxel size (IHS_PARTIAL_OVERLAP); an analytic body refuses any
/// non-face rect whose plan rectangle is not separate from its footprint
/// (SOURCE_BODY_RECT_OVERLAP). `nx`, `ny`, `dx` are the preview grid's columns. The reason the
/// solve would refuse, or nullopt.
std::optional<std::string> loadPlanRefusal(const cryo::HeatSourceRect& load,
    const std::vector<cryo::SourceBodySpec>& bodies, const std::optional<cryo::IhsBlockSpec>& ihs,
    std::int64_t nx, std::int64_t ny, double dx);

/// The release half of a placement gesture: everything between mouse-up and the store write.
/// A region keeps an empty id (applyHeatRegions' normalizeRegionIds assigns the next free one);
/// a load is agreement-checked at both probe points against `preview` and gets a unique label.
/// `kind` None means nothing is written; `message` is what the viewport shows either way.
/// `canPlaceRegion` / `canPlaceLoad` say whether the shell can write that kind: without it a
/// successful gesture commits nothing and claims nothing (None, empty message).
struct PlacementCommit {
  enum class Kind { None, Region, Load };
  Kind kind{Kind::None};
  std::size_t bodyIndex{0};
  cryo::HeatRegionSpec region;
  cryo::HeatSourceRect load;
  std::string message;
};
PlacementCommit placementCommit(const RegionEditorState& editor, const CadRayHit& start,
    const CadRayHit& end, const Pick3dOwner& endOwner, bool releasedOverViewport,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources, const std::array<double, 3>& plateDatum,
    const std::vector<cryo::TriangleMesh>* components, const PlacementPreview* preview,
    bool canPlaceRegion, bool canPlaceLoad,
    const std::optional<std::array<std::array<double,3>,2>>& adaptiveBounds = {},
    const std::optional<cryo::IhsBlockSpec>& ihs = {});

/// Fixed-order advisory sentences; authors can keep editing every field while these are shown.
/// `regionCells` (one count per region, from previewRegionCellCounts) adds the outline sentence
/// for a component body; absent, the advisory is the bbox-only one.
std::string regionAdvisory(const cryo::SourceBodySpec& body, double voxelSize,
                           const std::vector<std::int64_t>* regionCells = nullptr, bool adaptive = false);
const char* placementToolHint(PlacementTool tool);
std::array<double, 3> sourceBodyRegionDatum(const cryo::SourceBodySpec& body,
    std::array<double, 3> plateDatum, const std::vector<cryo::TriangleMesh>* components);
int nearestRegionFace(const cryo::HeatRegionSpec& region, const cryo::SourceBodySpec& body);

struct PlacementQuad {
  std::array<std::array<double, 3>, 4> points{};
  bool region{false};
  /// The authored rectangle on the plate's bounding box, drawn as an outline only because no
  /// realized surface was available: it claims no contact area (see placementQuads).
  bool outlineOnly{false};
  /// Authored identity shared by selection/highlighting and the existing overlay renderer.
  std::size_t sourceIndex{0};
  std::size_t bodyIndex{0};
  std::size_t regionIndex{0};
  int dir{-1};
};
/// Geometry-only engine preview, shared by authoring agreement checks, realized face tints and
/// the component region cell counts (see placement_preview.hpp).
PlacementPreview buildPlacementPreview(const cryo::TriangleMesh& plateMesh,
    double voxelSize, const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::TriangleMesh>* components, const std::vector<int>* hiddenComponents,
    std::optional<std::int64_t> maxTotalCells, std::optional<std::int64_t> maxSolidCells,
    const std::optional<cryo::IhsBlockSpec>& ihs = std::nullopt);
/// One standing line about the preview, or empty when it is exactly what the solve will build:
/// said when the preview had to be coarsened (the requested voxel size trips a solve cap, so
/// placement still works but the solve will refuse) or was refused outright.
std::string placementPreviewNote(const PlacementPreview* preview);
/// Per body, the cells the engine's own partition (partitionBodyRegions over the preview's body
/// cells) gives each region; -1 for a region the engine skips as invalid. Only a component body
/// PLACED in the preview gets counts — its outline, not its CAD bbox, decides membership. Every
/// other body has an empty list.
std::vector<std::vector<std::int64_t>> previewRegionCellCounts(
    const PlacementPreview& preview, const std::vector<cryo::SourceBodySpec>& bodies);
/// `regionCells` (previewRegionCellCounts) drops the overlay of a component region that selects
/// no cell, the same no-fabricated-overlay rule an unresolved component follows.
std::vector<PlacementQuad> placementQuads(
    const std::array<std::array<double, 3>, 2>& bounds,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::TriangleMesh>* components = nullptr,
    const cryo::plate::VoxelGrid* placementGrid = nullptr,
    const std::vector<int>* hiddenComponents = nullptr,
    const std::vector<std::vector<std::int64_t>>* regionCells = nullptr,
    const std::optional<cryo::IhsBlockSpec>& ihs = std::nullopt);

/// Everything buildPlacementPreview reads, so the viewport re-voxelizes only when one of these
/// changes and never on a label, id, watts, coolant or region-rect edit. The mesh is compared by
/// OWNER identity (every mesh, component or hidden-list re-derive allocates a new plate mesh) and
/// by the raw address the preview is built from, which still tells meshes apart when no owner is
/// set (two empty owners always compare equal).
struct PlacementPreviewKey {
  std::weak_ptr<const cryo::TriangleMesh> mesh;
  const cryo::TriangleMesh* meshPtr{nullptr};
  double voxelSize{0};
  std::optional<std::int64_t> maxTotalCells;
  std::optional<std::int64_t> maxSolidCells;
  std::optional<std::array<double, 5>> ihs;  ///< x, y, w, d, thicknessMm
  std::vector<int> hidden;
  struct Body {
    std::optional<int> component;
    std::array<double, 5> box{};  ///< x, y, w, d, h
  };
  std::vector<Body> bodies;
};
PlacementPreviewKey placementPreviewKey(const std::shared_ptr<const cryo::TriangleMesh>& owner,
    const cryo::TriangleMesh* mesh, double voxelSize,
    const std::vector<cryo::SourceBodySpec>& bodies, const std::vector<int>* hiddenComponents,
    std::optional<std::int64_t> maxTotalCells, std::optional<std::int64_t> maxSolidCells,
    const std::optional<cryo::IhsBlockSpec>& ihs);
bool samePlacementPreviewKey(const PlacementPreviewKey& a, const PlacementPreviewKey& b);

/// Everything buildPlacementPreview reads, BORROWED for one frame. Key vectors are constructed
/// only on cache rebuild; camera/load/region frames never copy component or authoring arrays.
/// A null `mesh` means there is no plate to preview.
struct PlacementPreviewInputs {
  const cryo::TriangleMesh* mesh{nullptr};
  double voxelSize{0};
  const std::vector<cryo::SourceBodySpec>* bodies{nullptr};
  const std::vector<cryo::TriangleMesh>* components{nullptr};
  const std::vector<int>* hiddenComponents{nullptr};
  std::optional<std::int64_t> maxTotalCells;
  std::optional<std::int64_t> maxSolidCells;
  std::optional<cryo::IhsBlockSpec> ihs;
  std::weak_ptr<const cryo::TriangleMesh> meshOwner;
};
PlacementPreviewInputs makePlacementPreviewInputs(
    const std::weak_ptr<const cryo::TriangleMesh>& owner, const cryo::TriangleMesh* mesh,
    double voxelSize, const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::TriangleMesh>* components, const std::vector<int>* hiddenComponents,
    std::optional<std::int64_t> maxTotalCells, std::optional<std::int64_t> maxSolidCells,
    const std::optional<cryo::IhsBlockSpec>& ihs);

/// The engine preview shared by the viewport's authoring views and the load-map advisory, kept
/// until its key changes (a label, watts or region edit never re-voxelizes). `regionCells` is
/// previewRegionCellCounts at `regionCellsRevision`, the plateInputRevision it describes;
/// `quadRevision` is the revision the viewport's quad cache was last built for.
struct PlacementPreviewCache {
  std::shared_ptr<PlacementPreview> grid;
  PlacementPreviewKey key;
  std::optional<std::uint64_t> quadRevision;
  std::vector<std::vector<std::int64_t>> regionCells;
  std::optional<std::uint64_t> regionCellsRevision;
  std::uint64_t builds{0};  ///< actual geometry builds, for cache/performance diagnostics
};
/// The cached preview while it still matches `in`; nullptr otherwise. Never builds.
const PlacementPreview* currentPlacementPreview(const PlacementPreviewCache& cache,
                                                const PlacementPreviewInputs& in);
/// Rebuild the preview when what it reads changed (the quad and region-count caches follow the
/// new grid), then return it. nullptr without a mesh.
const PlacementPreview* ensurePlacementPreview(PlacementPreviewCache& cache,
                                               const PlacementPreviewInputs& in);
/// Bring `regionCells` to `inputRevision`. Component bodies' region counts come from the
/// engine's own partition over the preview, and the load-map advisory reads them whatever
/// viewport mode is showing, so the owner of the advisory calls this each frame — not only the
/// 3-D authoring views. The preview is built only when some body is a component with regions.
void refreshRegionCellCounts(PlacementPreviewCache& cache, const PlacementPreviewInputs& in,
                             std::uint64_t inputRevision);
/// The counts for the load-map advisory: the cached ones iff they describe `inputRevision`,
/// otherwise nullopt (the advisory then stays bbox-only rather than read a stale outline).
std::optional<std::vector<std::vector<std::int64_t>>> regionCellsForAdvisory(
    const PlacementPreviewCache& cache, std::uint64_t inputRevision);

}  // namespace cryostudio::ui
