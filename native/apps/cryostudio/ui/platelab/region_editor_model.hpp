#pragma once

#include <array>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "cryo/types.hpp"
#include "ui/platelab/pick3d_model.hpp"

namespace cryo::plate {
struct VoxelizeOutcome;
struct VoxelGrid;
}

namespace cryostudio::ui {

enum class PlacementTool { Orbit, Region, Load };
enum class RegionGeomField { X, Y, Z, W, D, H };

struct RegionEditorState {
  PlacementTool tool{PlacementTool::Orbit};
  double power{30.0};
  double widthMm{5.0};
  double heightMm{5.0};
  double depthMm{1.0};
  std::string message;
  std::optional<CadRayHit> dragStart;
  Pick3dOwner dragOwner;
};

struct PlacementGesture {
  bool valid{false};
  bool dragged{false};
  std::array<double, 3> point{};
  double widthMm{0};
  double heightMm{0};
};
PlacementGesture placementGesture(const CadRayHit& start, const CadRayHit& end,
    const Pick3dOwner& startOwner, const Pick3dOwner& endOwner,
    double defaultWidthMm, double defaultHeightMm);
std::array<std::array<double, 3>, 2> loadGestureProbePoints(const PlacementGesture& gesture,
    const CadRayHit& start, const CadRayHit& end, const cryo::HeatSourceRect& load,
    const std::array<double, 3>& plateDatum, double voxelSize);
std::set<int> planarSourceSelection(const std::set<int>& selected,
                                    const std::vector<cryo::HeatSourceRect>& sources);

cryo::HeatRegionSpec withRegionGeom(cryo::HeatRegionSpec region, RegionGeomField field,
                                    double valueMm, const cryo::SourceBodySpec& body);
cryo::HeatRegionSpec regionFromPick(const cryo::SourceBodySpec& body, int dir,
                                    const std::array<double, 3>& worldPoint,
                                    const std::array<double, 3>& plateDatum,
                                    double widthMm, double heightMm, double depthMm,
                                    double power);
cryo::HeatRegionSpec withRegionFace(cryo::HeatRegionSpec region, int oldDir, int newDir,
                                    const cryo::SourceBodySpec& body);
std::vector<cryo::HeatRegionSpec> withDuplicatedRegion(
    std::vector<cryo::HeatRegionSpec> regions, std::size_t index,
    const cryo::SourceBodySpec& body);
cryo::HeatSourceRect loadFromPick(int dir, const std::array<double, 3>& worldPoint,
                                 const std::array<double, 3>& plateDatum,
                                 double widthMm, double heightMm, double power);

struct PlacementCheck {
  bool ok{false};
  std::int64_t pickedCell{-1};
  std::vector<std::int64_t> chargedCells;
  std::string reason;
};
/// Compare the actual picked surface with the engine's first-solid face walk. Coordinates are
/// corrected from the stable plate datum to the (possibly augmented) grid datum before the walk.
PlacementCheck checkLoadPlacement(const cryo::VoxelGridInfo& grid,
                                   const std::vector<std::uint8_t>& solid,
                                   const std::array<double, 3>& plateDatum,
                                   const std::array<double, 3>& pickedPoint,
                                   const cryo::HeatSourceRect& load);

/// Fixed-order advisory sentences; authors can keep editing every field while these are shown.
std::string regionAdvisory(const cryo::SourceBodySpec& body, double voxelSize);
const char* placementToolHint(PlacementTool tool);
std::array<double, 3> sourceBodyRegionDatum(const cryo::SourceBodySpec& body,
    std::array<double, 3> plateDatum, const std::vector<cryo::TriangleMesh>* components);
int nearestRegionFace(const cryo::HeatRegionSpec& region, const cryo::SourceBodySpec& body);

struct PlacementQuad {
  std::array<std::array<double, 3>, 4> points{};
  bool region{false};
};
/// Geometry-only engine preview, shared by authoring agreement checks and realized face tints.
cryo::plate::VoxelizeOutcome buildPlacementPreview(const cryo::TriangleMesh& plateMesh,
    double voxelSize, const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::TriangleMesh>* components, const std::vector<int>* hiddenComponents,
    std::optional<std::int64_t> maxTotalCells, std::optional<std::int64_t> maxSolidCells,
    const std::optional<cryo::IhsBlockSpec>& ihs = std::nullopt);
std::vector<PlacementQuad> placementQuads(
    const std::array<std::array<double, 3>, 2>& bounds,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::TriangleMesh>* components = nullptr,
    const cryo::plate::VoxelGrid* placementGrid = nullptr,
    const std::vector<int>* hiddenComponents = nullptr);

}  // namespace cryostudio::ui
