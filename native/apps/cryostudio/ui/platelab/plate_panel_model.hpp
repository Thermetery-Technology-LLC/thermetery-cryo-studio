// ============================================================================================
// plate_panel_model.hpp - pure Geometry and Controls/Channels presentation transitions.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <array>
#include <optional>
#include <memory>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/plate_material.hpp"

namespace cryostudio::ui {

enum class MeshUnit : std::uint8_t { Mm, Inch, M };

const char* meshUnitLabel(MeshUnit unit);
double meshUnitFactor(MeshUnit unit);
const char* loadFaceLabel(cryo::app::LoadFace face);
const char* wettedHelp(cryo::WettedMode mode);
std::optional<double> estimateGridCells(
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds,
    double voxelSize);
std::string formatGridCells(double count);
std::optional<std::string> gridCellCapNote(double count);
double fromGs(double gramsPerSecond);
std::string portReadout(const std::optional<cryo::PortRegion>& region);

bool isDefaultMeshImport(const cryo::app::MeshImportSettings& settings);
bool meshImportControlsDisabled(bool hasRawImport,
                                const cryo::app::MeshImportSettings& settings);
std::optional<std::string> savedMeshImportHint(
    bool hasRawImport, const cryo::app::MeshImportSettings& settings);

struct PlateBodyPresentationRow {
  std::size_t index{0};
  std::string label;
  bool visible{true};
  std::string detail;
};

/// Weak-owner cache for O(vertices) imported-body metadata. The full settings key is deliberate:
/// centering depends on the visible-body set, so a visibility edit can translate every body.
struct PlateBodyPresentationCache {
  std::weak_ptr<const cryo::TriangleMesh> rawOwner;
  cryo::app::MeshImportSettings settings;
  bool keyed{false};
  std::uint64_t generation{0};
  std::vector<PlateBodyPresentationRow> rows;
};

const std::vector<PlateBodyPresentationRow>& presentPlateBodyRowsCached(
    PlateBodyPresentationCache& cache,
    const std::shared_ptr<const cryo::TriangleMesh>& rawImport,
    const std::vector<cryo::TriangleMesh>& bodies,
    const cryo::app::MeshImportSettings& settings);

struct BodyVisibilityIntent {
  std::size_t index{0};
  bool visible{true};
};

struct MeshImportIntent {
  std::optional<cryo::app::LoadFace> loadFace;
  std::optional<bool> center;
  std::optional<BodyVisibilityIntent> bodyVisibility;
};

struct MeshImportTransition {
  cryo::app::MeshImportSettings next;
  bool changed{false};
};

MeshImportTransition reduceMeshImportIntent(const cryo::app::MeshImportSettings& current,
                                            const MeshImportIntent& intent);

/// Leaf edits mounted under the Manual channel-source branch. The nested optional distinguishes
/// "no refrigerant edit" from "clear the manual refrigerant".
struct PlateChannelsValuePatch {
  std::optional<std::optional<std::string>> refrigerantManual;
  std::optional<double> mdotManual;
  std::optional<double> inletPressureManual;
  std::optional<double> inletQualityManual;
};

struct PlateChannelsValueTransition {
  cryo::app::PlateChannelsUI next;
  bool changed{false};
};

/// Native leaf subset of web reducePlateChannelsPatch. Equality follows Object.is for numbers,
/// so alternate textual spellings that resolve to the effective value preserve result ownership.
PlateChannelsValueTransition reducePlateChannelsValuePatch(
    const cryo::app::PlateChannelsUI& current, const PlateChannelsValuePatch& patch);

struct PlatePortSelection {
  std::optional<cryo::PortRegion> inlet;
  std::optional<cryo::PortRegion> outlet;
};

struct PlateControlSnapshot {
  cryo::PlateMaterial material;
  cryo::app::TcoolantMode tcoolantMode{cryo::app::TcoolantMode::FromCycle};
  cryo::WettedMode wettedMode{cryo::WettedMode::InternalChannels};
  bool channelsEnabled{false};
  cryo::app::ChannelsSource channelsSource{cryo::app::ChannelsSource::FromCycle};
  cryo::BoilingCorrelation correlation{cryo::BoilingCorrelation::GungorWinterton};
  PlatePortSelection ports;
};

struct PlateControlIntent {
  std::optional<cryo::app::PlateMaterialKind> materialKind;
  std::optional<cryo::app::TcoolantMode> tcoolantMode;
  std::optional<cryo::WettedMode> wettedMode;
  std::optional<bool> channelsEnabled;
  std::optional<cryo::app::ChannelsSource> channelsSource;
  std::optional<cryo::BoilingCorrelation> channelsCorrelation;
  std::optional<PlatePortSelection> ports;
};

struct PlateControlTransition {
  PlateControlSnapshot next;
  bool changed{false};
  /// A conditional NumberField subtree changed identity and its native drafts must unmount.
  bool structureChanged{false};
};

PlateControlSnapshot plateControlSnapshot(const cryo::app::PlateLabState& plate);
PlateControlTransition reducePlateControlIntent(const PlateControlSnapshot& current,
                                                const PlateControlIntent& intent);
void applyPlateControlSnapshot(cryo::app::PlateLabState& plate,
                               const PlateControlSnapshot& snapshot);

bool samePortRegion(const std::optional<cryo::PortRegion>& a,
                    const std::optional<cryo::PortRegion>& b);

struct ChannelsCardPresentation {
  bool isFlooded{false};
  /// E7δ: bath mode also bypasses the E1 per-channel march (its controls live in the Plate sim panel).
  bool isBath{false};
  bool showMissingMeshHint{false};
  bool showSourceMissingHint{false};
  bool showChannelMarchFields{false};
  bool canAutoPropose{false};
  bool canClearPorts{false};
  bool showPortsIncompleteWarning{false};
};

ChannelsCardPresentation channelsCardPresentation(
    cryo::WettedMode wettedMode, const cryo::app::PlateChannelsUI& channels,
    bool hasMesh, bool hasCycle);

/// E7δ default poured amount (SI: m³ for "volume", kg for "mass") reseeded when the basis toggles
/// (mass↔volume conversion needs the fluid density — solver knowledge, not a UI concern). Mirror
/// of defaultPouredValue in platePanelModel.ts.
double defaultPouredValue(bool massBasis);

}  // namespace cryostudio::ui
