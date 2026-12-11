// ============================================================================================
// plate_panel_model.cpp - pure mirror of src/ui/platelab/platePanelModel.ts.
// ============================================================================================
#include "ui/platelab/plate_panel_model.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "cryo/app/units.hpp"
#include "cryo/app/voxel_advisor.hpp"  // E14 (D-E14-24): the offer card's numbers
#include "cryo/conduction_memory.hpp"  // E19 no-cap: the run memory estimate (no constant here)
#include "cryo/plate/cold_plate_generator.hpp"  // E18 2A.4: the card's limits and readouts
#include "cryo/plate/stl.hpp"
#include "cryo/plate/thin_features.hpp"  // E18 2A.4: kMinCellsAcross, floorToTwoSigFigs (2C)
#include "cryo/plate/voxelize.hpp"
#include "bath_fluids.hpp"  // cryo::plate bath floor verdict/label (libs/plate/src, reached via CMake)
#include "cryo/coolant_table.hpp"  // E15/M0: coolantLibrary() (cryo_coolant, CoolProp-free)
#include "ui/platelab/plate_warning_codes.hpp"

namespace cryostudio::ui {

PlateDiscretizationPresentation plateDiscretizationPresentation(
    const std::optional<cryo::DiscretizationSpec>& spec) {
  PlateDiscretizationPresentation presentation;
  if (!spec) return presentation;
  if (const auto error = cryo::validateDiscretization(*spec)) {
    presentation.label = "Invalid method policy";
    presentation.uniformControls = false;
    presentation.canSolve = false;
    presentation.notice = *error;
    return presentation;
  }
  if (spec->mode == cryo::DiscretizationMode::Adaptive) {
    presentation.label = "Adaptive";
    presentation.uniformControls = false;
    presentation.canSolve = true;
    presentation.notice = "Adaptive supports CPU and Vulkan f64 GPU conduction. It supports prescribed cooling, three channel phases, source bodies and contacts. "
                          "Frozen pool/bath models are available within their declared scope; TEC remains unsupported. "
                          "Resolution checks and resource limits are reported with the result.";
  }
  return presentation;
}

bool applyPlateDiscretizationMode(cryo::app::PlateLabState& plate, cryo::DiscretizationMode mode) {
  const auto current = plate.discretization ? plate.discretization->mode : cryo::DiscretizationMode::Uniform;
  if (current == mode) return false;
  cryo::DiscretizationSpec next = plate.discretization.value_or(cryo::DiscretizationSpec{});
  next.mode = mode;
  if (mode == cryo::DiscretizationMode::Adaptive && !next.adaptive)
    next.adaptive = cryo::AdaptiveDiscretizationPolicy{};
  plate.discretization = std::move(next);
  return true;
}

namespace {
bool sameJsNumber(double a, double b) {
  if (std::isnan(a) && std::isnan(b)) return true;
  if (a == 0.0 && b == 0.0) return std::signbit(a) == std::signbit(b);
  return a == b;
}

bool samePoint(const std::array<double, 3>& a, const std::array<double, 3>& b) {
  return sameJsNumber(a[0], b[0]) && sameJsNumber(a[1], b[1]) &&
         sameJsNumber(a[2], b[2]);
}

bool sameMeshImport(const cryo::app::MeshImportSettings& a,
                    const cryo::app::MeshImportSettings& b) {
  return a.loadFace == b.loadFace && a.center == b.center &&
         a.hiddenBodies == b.hiddenBodies;
}

bool sameOwner(const std::weak_ptr<const cryo::TriangleMesh>& left,
               const std::shared_ptr<const cryo::TriangleMesh>& right) {
  const std::weak_ptr<const cryo::TriangleMesh> weakRight(right);
  return !left.owner_before(weakRight) && !weakRight.owner_before(left);
}

const std::string kBodySeparator = " \xC2\xB7 ";
const std::string kDimensionSeparator = " \xC3\x97 ";
}  // namespace

const char* meshUnitLabel(MeshUnit unit) {
  switch (unit) {
    case MeshUnit::Mm: return "mm (typical CAD export)";
    case MeshUnit::Inch: return "inch";
    case MeshUnit::M: return "m";
  }
  return "mm (typical CAD export)";
}

double meshUnitFactor(MeshUnit unit) {
  switch (unit) {
    case MeshUnit::Mm: return 0.001;
    case MeshUnit::Inch: return 0.0254;
    case MeshUnit::M: return 1.0;
  }
  return 1.0;
}

const char* loadFaceLabel(cryo::app::LoadFace face) {
  switch (face) {
    case cryo::app::LoadFace::NegZ: return "-z — bottom, as authored";
    case cryo::app::LoadFace::PosZ: return "+z — top";
    case cryo::app::LoadFace::NegX: return "-x";
    case cryo::app::LoadFace::PosX: return "+x";
    case cryo::app::LoadFace::NegY: return "-y";
    case cryo::app::LoadFace::PosY: return "+y";
  }
  return "-z — bottom, as authored";
}

const char* wettedHelp(cryo::WettedMode mode) {
  switch (mode) {
    case cryo::WettedMode::InternalChannels:
      return "Sealed internal voids (not connected to the outside) act as coolant channels.";
    case cryo::WettedMode::AllExceptBase:
      return "Every exterior face except the bottom is wetted — plate flooded in a sealed housing.";
    case cryo::WettedMode::FloodedPool:
      return "Flooded pool-boiling evaporator: pool-boiling below the liquid level, vapor space above.";
    case cryo::WettedMode::Bath:
      return "Bath: coolant poured into a sealed interior pot cavity (LN2 pool boiling / dry-ice natural convection).";
  }
  return "";
}

std::optional<double> estimateGridCells(
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds,
    double voxelSize) {
  if (!bounds.has_value() || !(voxelSize > 0.0)) return std::nullopt;
  const auto& b = *bounds;
  return static_cast<double>(
      cryo::plate::voxelGridEstimate(
          {b[1][0] - b[0][0], b[1][1] - b[0][1], b[1][2] - b[0][2]},
          voxelSize)
          .total);
}

std::string formatGridCells(double count) {
  if (count >= 1e6) return cryo::app::fmt(count / 1e6, 2) + " M";
  if (count >= 1e3) return cryo::app::fmt(count / 1e3, 0) + " k";
  return cryo::app::fmt(count, 0);
}

std::string formatRunMemory(std::int64_t totalCells, std::int64_t solidCells) {
  namespace mem = cryo::conduction::memory;
  const std::uint64_t bytes = mem::uniformHostBytes(static_cast<std::uint64_t>(std::max<std::int64_t>(totalCells, 0)),
                                                    static_cast<std::uint64_t>(std::max<std::int64_t>(solidCells, 0)));
  return mem::formatGigabytes(bytes) + " GB";
}

std::optional<std::string> gridMemoryNote(double totalCells, std::optional<std::uint64_t> budget) {
  namespace mem = cryo::conduction::memory;
  // Past the structural ceiling the estimate is a sentinel and the cap note already speaks.
  if (!budget || !std::isfinite(totalCells) || totalCells < 0.0 ||
      totalCells > static_cast<double>(cryo::plate::MAX_STRUCTURAL_CELLS))
    return std::nullopt;
  const auto cells = static_cast<std::uint64_t>(totalCells);
  const std::uint64_t need = mem::uniformHostBytes(cells, cells);
  if (need <= *budget) return std::nullopt;
  return " — may need more memory than this machine can give a run (up to about " +
         mem::formatGigabytes(need) + " GB of " + mem::formatGigabytes(*budget) + " GB)";
}

// D-V4-7 (review MINOR-1): both branches track the ACTIVE caps (a raised solid cap must not
// over-warn, a lowered one must not stay silent). `count` is the TOTAL bounding-box estimate — an
// upper bound on the solid count — so the solid branch stays a soft "may".
std::optional<std::string> gridCellCapNote(double count, int64_t cap, int64_t solidCap) {
  if (count > static_cast<double>(cap)) return " — exceeds the total-grid solver cap";
  if (count > static_cast<double>(solidCap)) return " — may exceed the solid-cell solver cap";
  return std::nullopt;
}

double fromGs(double gramsPerSecond) { return gramsPerSecond / 1e3; }

// E5β responsive row packing — see plate_panel_model.hpp for the clipping rationale.
float plateRowCellWidth(float labelW, float itemSpacingW, float inputW, float suffixGapW,
                        float suffixW) {
  return labelW + itemSpacingW + inputW + suffixGapW + suffixW;
}

bool plateRowWrapBefore(float availW, float nextCellW) { return availW < nextCellW; }

float plateSmallButtonWidth(float textW, float framePaddingX) {
  return textW + 2.0f * framePaddingX;
}

float plateComboWidth(float minW, float textW, float framePaddingX, float frameHeight) {
  return std::max(minW, textW + 2.0f * framePaddingX + frameHeight);
}

std::vector<int> plateRowWrapPlan(float panelW, float itemSpacingW,
                                  const std::vector<float>& cellWidths) {
  std::vector<int> lines;
  lines.reserve(cellWidths.size());
  int line = 0;
  float used = 0.0f;  // width consumed on the current line
  for (std::size_t i = 0; i < cellWidths.size(); ++i) {
    if (i == 0) {
      used = cellWidths[0];
      lines.push_back(0);
      continue;
    }
    const float cursor = used + itemSpacingW;  // SameLine: after the previous item + spacing
    const float avail = panelW - cursor;       // GetContentRegionAvail().x at that cursor
    if (plateRowWrapBefore(avail, cellWidths[i])) {
      ++line;  // NewLine — the cell starts fresh at the line origin
      used = cellWidths[i];
    } else {
      used = cursor + cellWidths[i];
    }
    lines.push_back(line);
  }
  return lines;
}

std::string portReadout(const std::optional<cryo::PortRegion>& region) {
  if (!region.has_value()) return "not set";
  if (std::holds_alternative<cryo::PortBox>(*region)) {
    const auto& box = std::get<cryo::PortBox>(*region);
    return "box (" + cryo::app::fmtMm(box.min[0], 1) + ", " +
           cryo::app::fmtMm(box.min[1], 1) + ", " + cryo::app::fmtMm(box.min[2], 1) +
           ") → (" + cryo::app::fmtMm(box.max[0], 1) + ", " +
           cryo::app::fmtMm(box.max[1], 1) + ", " + cryo::app::fmtMm(box.max[2], 1) + ")";
  }
  const auto& sphere = std::get<cryo::PortSphere>(*region);
  return "sphere r " + cryo::app::fmtMm(sphere.radius, 1) + " @ (" +
         cryo::app::fmtMm(sphere.center[0], 1) + ", " +
         cryo::app::fmtMm(sphere.center[1], 1) + ", " +
         cryo::app::fmtMm(sphere.center[2], 1) + ")";
}

std::vector<std::string> solveForSourceLabels(const cryo::LoadMap& load) {
  std::vector<std::string> labels;
  for (const cryo::HeatSourceRect& source : load.sources) {
    if (source.label.has_value() && !source.label->empty()) labels.push_back(*source.label);
  }
  return labels;
}

bool isDefaultMeshImport(const cryo::app::MeshImportSettings& settings) {
  return settings.loadFace == cryo::app::LoadFace::NegZ && !settings.center &&
         settings.hiddenBodies.empty();
}

bool meshImportControlsDisabled(bool hasRawImport,
                                const cryo::app::MeshImportSettings& settings) {
  return !hasRawImport && isDefaultMeshImport(settings);
}

std::optional<std::string> savedMeshImportHint(
    bool hasRawImport, const cryo::app::MeshImportSettings& settings) {
  if (hasRawImport || isDefaultMeshImport(settings)) return std::nullopt;
  std::string text = "Saved import settings (face ";
  text += cryo::app::toString(settings.loadFace);
  if (settings.center) text += ", centered";
  if (!settings.hiddenBodies.empty()) {
    text += ", " + std::to_string(settings.hiddenBodies.size()) + " hidden bodies";
  }
  text += ") will apply when you re-import the STL.";
  return text;
}

std::string geometryBodyLabel(std::size_t index) { return "Body " + std::to_string(index + 1); }

const std::vector<PlateBodyPresentationRow>& presentPlateBodyRowsCached(
    PlateBodyPresentationCache& cache,
    const std::shared_ptr<const cryo::TriangleMesh>& rawImport,
    const std::vector<cryo::TriangleMesh>& bodies,
    const cryo::app::MeshImportSettings& settings) {
  if (!rawImport) {
    if (cache.keyed || !cache.rows.empty()) ++cache.generation;
    cache.rawOwner.reset();
    cache.keyed = false;
    cache.rows.clear();
    return cache.rows;
  }
  if (cache.keyed && sameOwner(cache.rawOwner, rawImport) &&
      sameMeshImport(cache.settings, settings)) {
    return cache.rows;
  }

  cache.rawOwner = rawImport;
  cache.settings = settings;
  cache.keyed = true;
  ++cache.generation;
  cache.rows.clear();
  cache.rows.reserve(bodies.size());
  for (std::size_t index = 0; index < bodies.size(); ++index) {
    const cryo::TriangleMesh& body = bodies[index];
    const cryo::plate::MeshBounds bounds = cryo::plate::meshBounds(body);
    const bool hidden = std::find(settings.hiddenBodies.begin(), settings.hiddenBodies.end(),
                                  static_cast<int>(index)) != settings.hiddenBodies.end();
    cache.rows.push_back(PlateBodyPresentationRow{
        index, geometryBodyLabel(index), !hidden,
        cryo::app::fmt(static_cast<double>(body.positions.size() / 9), 0) + " tris" +
            kBodySeparator + cryo::app::fmtMm(bounds.max[0] - bounds.min[0]) +
            kDimensionSeparator + cryo::app::fmtMm(bounds.max[1] - bounds.min[1]) +
            kDimensionSeparator + cryo::app::fmtMm(bounds.max[2] - bounds.min[2])});
  }
  return cache.rows;
}

MeshImportTransition reduceMeshImportIntent(const cryo::app::MeshImportSettings& current,
                                            const MeshImportIntent& intent) {
  MeshImportTransition transition{current, false};
  if (intent.loadFace.has_value() && transition.next.loadFace != *intent.loadFace) {
    transition.next.loadFace = *intent.loadFace;
    transition.changed = true;
  }
  if (intent.center.has_value() && transition.next.center != *intent.center) {
    transition.next.center = *intent.center;
    transition.changed = true;
  }
  if (intent.bodyVisibility.has_value()) {
    if (intent.bodyVisibility->index >
        static_cast<std::size_t>(std::numeric_limits<int>::max())) {
      return transition;
    }
    const int index = static_cast<int>(intent.bodyVisibility->index);
    const auto found = std::find(transition.next.hiddenBodies.begin(),
                                 transition.next.hiddenBodies.end(), index);
    const bool currentlyVisible = found == transition.next.hiddenBodies.end();
    if (currentlyVisible != intent.bodyVisibility->visible) {
      if (intent.bodyVisibility->visible) {
        transition.next.hiddenBodies.erase(
            std::remove(transition.next.hiddenBodies.begin(),
                        transition.next.hiddenBodies.end(), index),
            transition.next.hiddenBodies.end());
      } else {
        transition.next.hiddenBodies.push_back(index);
      }
      transition.changed = true;
    }
  }
  return transition;
}

PlateChannelsValueTransition reducePlateChannelsValuePatch(
    const cryo::app::PlateChannelsUI& current, const PlateChannelsValuePatch& patch) {
  PlateChannelsValueTransition transition{current, false};
  if (patch.refrigerantManual.has_value() &&
      transition.next.refrigerantManual != *patch.refrigerantManual) {
    transition.next.refrigerantManual = *patch.refrigerantManual;
    transition.changed = true;
  }
  if (patch.mdotManual.has_value() &&
      !sameJsNumber(transition.next.mdotManual, *patch.mdotManual)) {
    transition.next.mdotManual = *patch.mdotManual;
    transition.changed = true;
  }
  if (patch.inletPressureManual.has_value() &&
      !sameJsNumber(transition.next.inletPressureManual, *patch.inletPressureManual)) {
    transition.next.inletPressureManual = *patch.inletPressureManual;
    transition.changed = true;
  }
  if (patch.inletQualityManual.has_value() &&
      !sameJsNumber(transition.next.inletQualityManual, *patch.inletQualityManual)) {
    transition.next.inletQualityManual = *patch.inletQualityManual;
    transition.changed = true;
  }
  if (patch.phase.has_value() && transition.next.phase != *patch.phase) {
    transition.next.phase = *patch.phase;
    transition.changed = true;
  }
  if (patch.inletTemperature.has_value() &&
      !sameJsNumber(transition.next.inletTemperature, *patch.inletTemperature)) {
    transition.next.inletTemperature = *patch.inletTemperature;
    transition.changed = true;
  }
  if (patch.fluid.has_value() && transition.next.fluid != *patch.fluid) {
    transition.next.fluid = *patch.fluid;
    transition.changed = true;
  }
  return transition;
}

std::vector<CoolantSelectorOption> coolantSelectorOptions() {
  std::vector<CoolantSelectorOption> out;
  for (const cryo::CoolantLibraryEntry& e : cryo::coolantLibrary()) {
    CoolantSelectorOption o;
    o.label = e.label;
    if (!(e.kind == cryo::CoolantFluidKind::CoolProp && e.name == "Water")) {
      cryo::CoolantFluidSpec s;
      s.kind = e.kind;
      s.name = e.name;
      if (e.solution) s.massFraction = kDefaultSolutionMassFraction;
      o.spec = s;
    }
    out.push_back(std::move(o));
  }
  return out;
}

std::string coolantSelectorLabel(const std::optional<cryo::CoolantFluidSpec>& fluid) {
  // The shipped default (no authored fluid) shows the web hint text verbatim: this literal is the
  // native half of the bath string-parity gate (bathStringParity.json lists "Water (R718)"), and
  // plate_panel_model_test pins it equal to the registry's first entry so the two cannot drift.
  if (!fluid.has_value()) return "Water (R718)";
  if (fluid->kind == cryo::CoolantFluidKind::Custom) {
    return "Custom: " + fluid->label.value_or("unnamed fluid");
  }
  for (const cryo::CoolantLibraryEntry& e : cryo::coolantLibrary()) {
    if (e.kind == fluid->kind && e.name == fluid->name) return e.label;
  }
  return cryo::coolantFluidName(*fluid);
}

bool coolantTakesMassFraction(const std::optional<cryo::CoolantFluidSpec>& fluid) {
  return fluid.has_value() && fluid->kind == cryo::CoolantFluidKind::Incomp &&
         fluid->massFraction.has_value();
}

std::string coolantSelectorHint(const std::optional<cryo::CoolantFluidSpec>& fluid) {
  if (!fluid.has_value()) return "Subcooled water inlet; the die temperature rises above it.";
  switch (fluid->kind) {
    case cryo::CoolantFluidKind::CoolProp:
      return "CoolProp HEOS liquid, sampled at the inlet pressure; boiling onset is checked "
             "against its saturation temperature.";
    case cryo::CoolantFluidKind::Incomp:
      return fluid->massFraction.has_value()
                 ? "CoolProp incompressible solution fit; the freeze point and the fitted "
                   "mass-fraction range are read from CoolProp at run time."
                 : "CoolProp incompressible fluid fit (no dome: the property-validity ceiling "
                   "replaces the boiling check).";
    case cryo::CoolantFluidKind::Library:
      return "Native 8-knot isopropanol table (184–" "300 K, correlation30); the deeply "
             "subcooled viscosity tail is a VFT extrapolation.";
    case cryo::CoolantFluidKind::Custom:
      return "Custom constants + slopes about T0. The custom-fluid editor is on the Loop card "
             "(Fluid, Custom\xE2\x80\xA6) and edits the loop's coolant; edit this channels fluid in the "
             "design file.";
  }
  return "";
}

bool samePortRegion(const std::optional<cryo::PortRegion>& a,
                    const std::optional<cryo::PortRegion>& b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a.has_value()) return true;
  if (a->index() != b->index()) return false;
  if (std::holds_alternative<cryo::PortBox>(*a)) {
    const auto& left = std::get<cryo::PortBox>(*a);
    const auto& right = std::get<cryo::PortBox>(*b);
    return samePoint(left.min, right.min) && samePoint(left.max, right.max);
  }
  const auto& left = std::get<cryo::PortSphere>(*a);
  const auto& right = std::get<cryo::PortSphere>(*b);
  return samePoint(left.center, right.center) && sameJsNumber(left.radius, right.radius);
}

PlateControlSnapshot plateControlSnapshot(const cryo::app::PlateLabState& plate) {
  return {
      plate.material,
      plate.tcoolantMode,
      plate.wettedMode,
      plate.channels.enabled,
      plate.channels.source,
      plate.channels.correlation,
      {plate.channels.inlet, plate.channels.outlet},
  };
}

PlateControlTransition reducePlateControlIntent(const PlateControlSnapshot& current,
                                                const PlateControlIntent& intent) {
  PlateControlTransition transition{current, false, false};
  if (intent.materialKind.has_value() &&
      cryo::app::plateMaterialKind(transition.next.material) != *intent.materialKind) {
    // E9/α (D-E9-6): switching to Custom carries the OUTGOING material's transient mass fields
    // over, resolving a preset reference first — the same carry-over `plateMaterialForKind`
    // already performs for k, and what makes the read-only preset density/cp fields in the
    // Material section lossless (picking Custom… is the app's edit affordance for a preset
    // value). A preset PICK keeps its own catalog values verbatim.
    const cryo::PlateMaterial outgoing =
        cryo::app::materialWithPresetThermalMass(transition.next.material);
    transition.next.material = cryo::app::plateMaterialForKind(
        *intent.materialKind, transition.next.material.k);
    if (*intent.materialKind == cryo::app::PlateMaterialKind::Custom) {
      transition.next.material.density = outgoing.density;
      transition.next.material.cp = outgoing.cp;
    }
    transition.changed = true;
    transition.structureChanged = true;
  }
  if (intent.tcoolantMode.has_value() &&
      transition.next.tcoolantMode != *intent.tcoolantMode) {
    transition.next.tcoolantMode = *intent.tcoolantMode;
    transition.changed = true;
  }
  if (intent.wettedMode.has_value() && transition.next.wettedMode != *intent.wettedMode) {
    transition.next.wettedMode = *intent.wettedMode;
    transition.changed = true;
    transition.structureChanged = true;
  }
  if (intent.channelsEnabled.has_value() &&
      transition.next.channelsEnabled != *intent.channelsEnabled) {
    transition.next.channelsEnabled = *intent.channelsEnabled;
    transition.changed = true;
    transition.structureChanged = true;
  }
  if (intent.channelsSource.has_value() &&
      transition.next.channelsSource != *intent.channelsSource) {
    transition.next.channelsSource = *intent.channelsSource;
    transition.changed = true;
    transition.structureChanged = true;
  }
  if (intent.channelsCorrelation.has_value() &&
      transition.next.correlation != *intent.channelsCorrelation) {
    transition.next.correlation = *intent.channelsCorrelation;
    transition.changed = true;
  }
  if (intent.ports.has_value() &&
      (!samePortRegion(transition.next.ports.inlet, intent.ports->inlet) ||
       !samePortRegion(transition.next.ports.outlet, intent.ports->outlet))) {
    transition.next.ports = *intent.ports;
    transition.changed = true;
  }
  return transition;
}

void applyPlateControlSnapshot(cryo::app::PlateLabState& plate,
                               const PlateControlSnapshot& snapshot) {
  plate.material = snapshot.material;
  plate.tcoolantMode = snapshot.tcoolantMode;
  plate.wettedMode = snapshot.wettedMode;
  plate.channels.enabled = snapshot.channelsEnabled;
  plate.channels.source = snapshot.channelsSource;
  plate.channels.correlation = snapshot.correlation;
  plate.channels.inlet = snapshot.ports.inlet;
  plate.channels.outlet = snapshot.ports.outlet;
}

namespace {
ChannelsCardPresentation channelsCardPresentationUnlocked(
    cryo::WettedMode wettedMode, const cryo::app::PlateChannelsUI& channels,
    bool hasMesh, bool hasCycle) {
  const bool isFlooded = wettedMode == cryo::WettedMode::FloodedPool;
  const bool isBath = wettedMode == cryo::WettedMode::Bath;
  const bool isSinglePhase = channels.phase == cryo::ChannelPhase::SinglePhase;
  // E7ζ (integration Part 3): the third phase — fixed CO₂ + inlet T/ṁ/operating P, EXPERIMENTAL.
  const bool isSupercritical = channels.phase == cryo::ChannelPhase::Supercritical;
  // Bath, like flooded, replaces the per-channel march — the card mounts none of its march UI.
  const bool marchBypassed = isFlooded || isBath;
  const bool sourceFieldsMounted = isFlooded || channels.enabled;
  return {
      isFlooded,
      isBath,
      isSinglePhase,
      isSupercritical,
      !marchBypassed && !hasMesh,
      // Single-phase/supercritical drive off a fixed fluid + inlet temperature (no cycle source).
      sourceFieldsMounted && !isSinglePhase && !isSupercritical &&
          channels.source == cryo::app::ChannelsSource::FromCycle && !hasCycle,
      !marchBypassed && channels.enabled,
      !marchBypassed && channels.enabled && !isSinglePhase && !isSupercritical &&
          channels.source == cryo::app::ChannelsSource::Manual,
      hasMesh,
      channels.inlet.has_value() || channels.outlet.has_value(),
      !marchBypassed && channels.enabled && hasMesh &&
          (!channels.inlet.has_value() || !channels.outlet.has_value()),
  };
}
}  // namespace

ChannelsCardPresentation channelsCardPresentation(
    cryo::WettedMode wettedMode, const cryo::app::PlateChannelsUI& channels,
    bool hasMesh, bool hasCycle, bool generatorActive) {
  ChannelsCardPresentation out = channelsCardPresentationUnlocked(wettedMode, channels, hasMesh,
                                                                  hasCycle);
  // E18 2B generator lock: 2A's generator is then the only port writer.
  out.generatorActive = generatorActive;
  out.canEditPorts = !generatorActive;
  if (generatorActive) {
    out.canAutoPropose = false;
    out.canClearPorts = false;
  }
  return out;
}

namespace {
bool portBoxField(PortField field) { return field <= PortField::MaxZ; }
}  // namespace

PortFieldEdit withPortField(cryo::app::AppState& st, PlateControlIntent& intent, PortEnd end,
                            PortField field, double valueMm) {
  PortFieldEdit out;
  PlatePortSelection ports = intent.ports ? *intent.ports
                                          : PlatePortSelection{st.plate.channels.inlet,
                                                               st.plate.channels.outlet};
  std::optional<cryo::PortRegion>& port = end == PortEnd::Inlet ? ports.inlet : ports.outlet;
  if (!port) return out;
  // Spelled here, not through portEndName: the tests that link this file alone (results, region
  // editor, plate panel) do not link port_placement_model.cpp.
  const char* name = end == PortEnd::Inlet ? "inlet" : "outlet";
  const auto reject = [&](std::string why) {
    out.rejected = true;
    out.message = std::move(why);
    return out;
  };
  if (!std::isfinite(valueMm)) return reject(std::string("Enter a number for the ") + name + ".");
  const double value = valueMm / 1000.0;
  cryo::PortRegion next = *port;
  if (auto* box = std::get_if<cryo::PortBox>(&next)) {
    if (!portBoxField(field)) return reject(std::string("The ") + name + " is a box port.");
    const int f = static_cast<int>(field);
    const std::size_t axis = static_cast<std::size_t>(f % 3);
    (f < 3 ? box->min : box->max)[axis] = value;
    if (!(box->max[axis] > box->min[axis])) {
      static constexpr const char* kAxis[3] = {"x", "y", "z"};
      return reject(std::string("The ") + name + " " + kAxis[axis] + " max must be above its " +
                    kAxis[axis] + " min.");
    }
  } else {
    auto& sphere = std::get<cryo::PortSphere>(next);
    if (portBoxField(field)) return reject(std::string("The ") + name + " is a sphere port.");
    if (field == PortField::Radius) {
      if (!(value > 0)) return reject(std::string("The ") + name + " radius must be above zero.");
      sphere.radius = value;
    } else {
      sphere.center[static_cast<std::size_t>(static_cast<int>(field) -
                                             static_cast<int>(PortField::CentreX))] = value;
    }
  }
  if (samePortRegion(port, next)) return out;
  st.markUserEdit(end == PortEnd::Inlet ? "Edit inlet port" : "Edit outlet port");
  port = std::move(next);
  intent.ports = std::move(ports);
  out.applied = true;
  return out;
}

PortFieldRejection portFieldRejection(const cryo::app::AppState& st, const PortFieldEdit& edit) {
  return PortFieldRejection{edit.message, st.plateInputRevision, st.plate.channels.inlet,
                            st.plate.channels.outlet};
}

void dropStalePortFieldRejection(std::optional<PortFieldRejection>& rejection,
                                 const cryo::app::AppState& st) {
  if (rejection && (rejection->plateInputRevision != st.plateInputRevision ||
                    !samePortRegion(rejection->inlet, st.plate.channels.inlet) ||
                    !samePortRegion(rejection->outlet, st.plate.channels.outlet)))
    rejection.reset();
}

double defaultPouredValue(bool massBasis) { return massBasis ? 0.006 : 1e-5; }

// E7γ default TEC seed: TEC1-12706 datasheet maxima @ Th_ref = 300 K, single module, 3 A drive —
// the same user-facing datasheet numbers a user would type in (byte-pinned twin of
// domain/plate/tecDefaults.ts; NOT solver knowledge — the (α,R,K) derivation lives in the engine).
cryo::TecStageSpec defaultTecStageSpec() {
  cryo::TecStageSpec t;
  t.qMax = 57;
  t.dtMax = 66;
  t.iMax = 6.4;
  t.vMax = 14.4;
  t.thRef = 300;
  t.current = 3;
  return t;
}

const std::vector<BathSelection>& bathSelections() {
  using cryo::BathFamily;
  // Byte-twin of platePanelModel.ts BATH_SELECTIONS. E7ε adds Water + Novec 649 dielectric/water
  // pools (nucleatePool). `fluid` keys the engine BATH_FLUIDS registry (label / floor / film).
  static const std::vector<BathSelection> kSelections = {
      {"LN2 pot", BathFamily::NucleatePool, "Nitrogen"},
      {"Dry-ice bath", BathFamily::NaturalConvection, "IPA"},
      {"Water bath", BathFamily::NucleatePool, "Water"},
      {"Novec 649 bath", BathFamily::NucleatePool, "Novec649"},
  };
  return kSelections;
}

std::string bathSelectionLabel(cryo::BathFamily family, const std::string& fluid) {
  for (const BathSelection& s : bathSelections()) {
    if (s.family == family && fluid == s.fluid) return s.label;
  }
  // fluid absent/unlisted ⇒ FAMILY-GENERIC fallback, never a fluid-specific guess: "LN2 pot"
  // (Nitrogen) would mislabel a Water/Novec nucleatePool bath, so nucleatePool falls back to the
  // family-generic "Nucleate pool" (ui#4 / regress#2). naturalConvection ships one fluid, so its
  // "Dry-ice bath" is already family-generic. Mirror of resultsPanelModel.ts bathTitle.
  return family == cryo::BathFamily::NaturalConvection ? "Dry-ice bath" : "Nucleate pool";
}

std::optional<std::string> bathPressureFloorNote(const std::string& fluid, double pressurePa) {
  const cryo::plate::BathFloorVerdict verdict =
      cryo::plate::bathPressureFloorVerdict(fluid, pressurePa);
  if (verdict == cryo::plate::BathFloorVerdict::Ok) return std::nullopt;
  const std::string floorKpa = cryo::app::fmt(cryo::plate::bathFluidFloorPa(fluid) / 1000.0, 2);
  if (verdict == cryo::plate::BathFloorVerdict::Below) {
    return "Below the " + floorKpa +
           " kPa floor for this fluid — the pool cannot exist and the solve is refused.";
  }
  const std::string nearKpa = cryo::app::fmt(
      cryo::plate::bathFluidFloorPa(fluid) * cryo::plate::BATH_NEAR_FLOOR_RATIO / 1000.0, 2);
  return "Near the " + floorKpa + " kPa floor (within " + nearKpa +
         " kPa) — properties are least reliable here.";
}

// --- E12β jet-impingement footprint policy (pure; see the header for the contract) ------------

std::optional<int> jetCountFromField(double value) {
  if (!std::isfinite(value) || value != std::floor(value) || value < 1.0 ||
      value > static_cast<double>(cryo::FLOODED_JET_COUNT_MAX))
    return std::nullopt;
  return static_cast<int>(value);
}

cryo::FloodedJetTarget plateFootprintTarget(
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds) {
  cryo::FloodedJetTarget t;
  if (!bounds.has_value()) return t;  // {0,0,0,0} — no geometry, no invented rect
  const double w = (*bounds)[1][0] - (*bounds)[0][0];
  const double d = (*bounds)[1][1] - (*bounds)[0][1];
  // The target origin is the mesh-bbox MIN corner, so a full cover always starts at 0.
  t.w = w > 0 ? w : 0.0;
  t.d = d > 0 ? d : 0.0;
  return t;
}

cryo::app::PlateJetUI defaultJetUi(
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds) {
  cryo::app::PlateJetUI jet;  // the struct's own defaults are the seed (single source of truth)
  jet.target = plateFootprintTarget(bounds);
  return jet;
}

std::optional<std::string> jetFootprintNote(
    const cryo::FloodedJetTarget& target,
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds) {
  if (!(target.w > 0) || !(target.d > 0)) {
    return std::string("The footprint has no extent — no face is inside it, so the solve grants "
                       "no jet credit.");
  }
  if (!bounds.has_value()) return std::nullopt;  // nothing to compare against
  const cryo::FloodedJetTarget full = plateFootprintTarget(bounds);
  if (target.x < 0 || target.y < 0 || target.x + target.w > full.w ||
      target.y + target.d > full.d) {
    return std::string("The footprint reaches past the plate — only the part over the plate can "
                       "carry credit.");
  }
  return std::nullopt;
}

// --- E12γ from-cycle drive policy (pure; see the header for the contract) ----------------------

JetFromCycleAvailability jetFromCycleAvailability(bool poolFromCycleSource,
                                                 bool poolSpecResolved) {
  JetFromCycleAvailability out;
  if (!poolFromCycleSource) {
    out.enabled = false;
    out.tooltip = "Needs a cycle-linked pool: the flow would be resolved as Q = ṁ(1 − x_in)·CR / "
                  "ρf(P_pool) — the LIQUID fraction only, at the direct-fed circulation-ratio "
                  "floor of 1 — and a manual pool has no solved loop to read ṁ and x_in from.";
    return out;
  }
  if (!poolSpecResolved) {
    out.enabled = false;
    out.tooltip = "Needs a SOLVED cycle: the flow would be resolved as Q = ṁ(1 − x_in)·CR / "
                  "ρf(P_pool) — the LIQUID fraction only, at the direct-fed circulation-ratio "
                  "floor of 1 — and this pool is cycle-linked but its loop has not been solved "
                  "yet, so there is no ṁ or x_in to read.";
    return out;
  }
  out.enabled = true;
  out.tooltip = "Resolves the array-total flow from the solved cycle as Q = ṁ(1 − x_in)·CR / "
                "ρf(P_pool) — the LIQUID fraction only, since flash gas does not pass the "
                "nozzles, with the circulation ratio at its direct-fed floor of 1 unless you set "
                "one.";
  return out;
}

std::optional<std::string> jetFromCycleDriveNote(cryo::app::JetDrive drive,
                                                bool poolFromCycleSource, bool poolSpecResolved,
                                                bool cycleGraphStale) {
  if (drive != cryo::app::JetDrive::FromCycle) return std::nullopt;
  if (!poolFromCycleSource) {
    return std::string(
        "This jet is driven from the cycle, but the pool source is manual — there is no solved "
        "loop to resolve the flow from, so the solve will refuse the credit "
        "(fromCycleUnresolved).");
  }
  if (!poolSpecResolved) {
    return std::string(
        "This jet is driven from the cycle, but the linked loop has not been solved yet — there "
        "is no solved loop to resolve the flow from, so the solve will refuse the credit "
        "(fromCycleUnresolved). Solve the cycle first.");
  }
  if (cycleGraphStale) {
    return std::string(
        "This jet is driven from the cycle, but the graph has changed since the loop was solved — "
        "the run recompiles it, and if it no longer compiles the plate solves on its own and "
        "refuses the credit (fromCycleUnresolved). Re-solve the cycle to be sure.");
  }
  return std::nullopt;
}

// --- E14 (D-E14-18) no-plate wording (pure; see the header) -----------------------------------

std::string noPlateTooltip(const cryo::app::AppState& st) {
  std::string reason = st.emptyPlateImportReason();
  return reason.empty() ? std::string("Load a mesh first") : reason;
}

std::string noPlateLoadMapNote(const cryo::app::AppState& st) {
  const std::string reason = st.emptyPlateImportReason();
  if (reason.empty())
    return "No mesh loaded \xE2\x80\x94 editing on a default 60 \xC3\x97 60 mm footprint.";
  return reason + " Editing on a default 60 \xC3\x97 60 mm footprint.";
}

std::string noPlateGeometryHint(const cryo::app::AppState& st) {
  const std::string reason = st.emptyPlateImportReason();
  return reason.empty()
             ? std::string("No mesh loaded. Import an STL (base at z-min carries the heat load).")
             : reason;
}

std::string noPlateChannelsHint(const cryo::app::AppState& st) {
  const std::string reason = st.emptyPlateImportReason();
  return reason.empty()
             ? std::string("Load a mesh to designate ports and run the per-channel march.")
             : reason;
}

// --- E13/P2 (D-E13-18) 3-D source-body advisories (pure; see the header) ----------------------

namespace {

// U+2014 EM DASH as explicit UTF-8 — the advisory sentences are UI strings.
const std::string kAdvisoryEmDash = "\xE2\x80\x94";

/// Join with ", " and a final " and " (one item ⇒ itself).
std::string joinArms(const std::vector<std::string>& arms) {
  std::string out;
  for (std::size_t i = 0; i < arms.size(); ++i) {
    if (i > 0) out += (i + 1 == arms.size()) ? " and " : ", ";
    out += arms[i];
  }
  return out;
}

/// The engine's own footprint-separation test (simulate_prep.hpp:527-528): touching edges are
/// SEPARATE, so two dies flush against each other are legal.
bool footprintsSeparate(double ax, double ay, double aw, double ad, double bx, double by,
                        double bw, double bd) {
  return ax + aw <= bx || bx + bw <= ax || ay + ad <= by || by + bd <= ay;
}

}  // namespace

std::optional<std::string> sourceBodyModeNote(const cryo::app::PlateLabState& plate) {
  if (plate.sourceBodies.empty()) return std::nullopt;
  bool anyTec = false;
  for (const cryo::HeatSourceRect& rect : plate.load.sources) {
    if (rect.tec.has_value()) anyTec = true;
  }
  // FIXED order — the sentence must not reshuffle as unrelated cards are toggled.
  // E14/M0 (D-E13-21, owner Q5 2026-09-26): `channels` is NO LONGER an arm. Bodies now solve
  // under internal channels (simulate_prep.hpp lifted the arm), so predicting a refusal here
  // would be a lie the user acts on. The other five arms still refuse in the engine.
  std::vector<std::string> arms;
  if (plate.ihsBlock.has_value()) arms.emplace_back("an IHS slab");
  if (anyTec) arms.emplace_back("a TEC stage");
  if (plate.solveFor.enabled && !plate.solveFor.label.empty()) arms.emplace_back("solve-for");
  if (plate.wettedMode == cryo::WettedMode::FloodedPool) arms.emplace_back("a flooded pool");
  if (plate.wettedMode == cryo::WettedMode::Bath) arms.emplace_back("a bath");
  if (arms.empty()) return std::nullopt;
  const std::string list = joinArms(arms);
  return "3-D bodies solve on the plain uniform-h base and internal channels only " +
         kAdvisoryEmDash + " with " + list +
         " the solve refuses (SOURCE_BODY_MODE_UNSUPPORTED). Remove the bodies, or turn " + list +
         " off.";
}

std::optional<std::string> sourceBodyRectOverlapNote(
    const cryo::SourceBodySpec& body, const std::vector<cryo::HeatSourceRect>& sources) {
  // A component's bbox does not describe its actual occupied cells or which side it mates on.
  if (body.component) return std::nullopt;
  for (const cryo::HeatSourceRect& rect : sources) {
    if (rect.face && *rect.face != cryo::LoadFaceDir::NegZ) continue;
    if (!(rect.w > 0) || !(rect.d > 0)) continue;  // the engine skips degenerate rects too
    if (footprintsSeparate(rect.x, rect.y, rect.w, rect.d, body.x, body.y, body.w, body.d))
      continue;
    return "Body \"" + body.id + "\" overlaps heat source \"" + rect.label.value_or("unnamed") +
           "\" " + kAdvisoryEmDash + " the solve refuses (SOURCE_BODY_RECT_OVERLAP). Move one of "
           "them.";
  }
  return std::nullopt;
}

std::optional<std::string> sourceBodyOverlapNote(const std::vector<cryo::SourceBodySpec>& bodies,
                                                 std::size_t index) {
  if (index >= bodies.size()) return std::nullopt;
  const cryo::SourceBodySpec& body = bodies[index];
  if (body.component) return std::nullopt;
  for (std::size_t j = 0; j < index; ++j) {  // only an EARLIER body claims the cells
    const cryo::SourceBodySpec& earlier = bodies[j];
    if (earlier.component) continue;
    if (footprintsSeparate(earlier.x, earlier.y, earlier.w, earlier.d, body.x, body.y, body.w,
                           body.d))
      continue;
    return "Body \"" + body.id + "\" overlaps \"" + earlier.id + "\" " + kAdvisoryEmDash +
           " the later body is not placed and its power is dropped (SOURCE_BODY_OVERLAP).";
  }
  return std::nullopt;
}

std::optional<std::string> sourceBodyThinNote(const cryo::SourceBodySpec& body,
                                              double voxelSize) {
  if (!(voxelSize > 0) || !(body.h > 0)) return std::nullopt;
  if (!(body.h < 2.0 * voxelSize)) return std::nullopt;
  return "Body \"" + body.id + "\" is under 2 voxel layers tall at the current voxel size " +
         kAdvisoryEmDash +
         " through-thickness under-resolved (SOURCE_BODY_TOO_THIN). Raise h or lower the voxel "
         "size.";
}

std::optional<std::string> sourceBodyDuplicateIdNote(
    const std::vector<cryo::SourceBodySpec>& bodies, std::size_t index) {
  if (index >= bodies.size()) return std::nullopt;
  const std::string& id = bodies[index].id;
  if (id.empty()) return std::nullopt;  // an empty id is normalized on the way into the store
  for (std::size_t j = 0; j < bodies.size(); ++j) {
    if (j == index || bodies[j].id != id) continue;
    return "Two bodies share the id \"" + id + "\" " + kAdvisoryEmDash +
           " interfaces bind by id, so only the first receives one. Rename one.";
  }
  return std::nullopt;
}

std::optional<std::string> sourceBodyTimHalfNote(const cryo::app::BodyInterfaceView& view) {
  if (!view.halfSpecified) return std::nullopt;
  return std::string(
      "This interface names a TIM thickness or k but not both " + kAdvisoryEmDash +
      " the engine ignores the TIM layer (SOURCE_BODY_TIM_IGNORED). Set both or turn the TIM "
      "layer off.");
}

std::optional<std::string> sourceBodyComponentNote(const cryo::app::PlateLabState& plate,
                                                   std::size_t index) {
  if (index >= plate.sourceBodies.size() || !plate.sourceBodies[index].component)
    return std::nullopt;
  const cryo::SourceBodySpec& body = plate.sourceBodies[index];
  const int c = *body.component;
  const std::string n = std::to_string(c);
  // The resolver's order (design_lower resolveSourceBodyComponents, voxelize.cpp): a missing or
  // empty mesh, then a hidden one, then the placement-order overlap with an earlier body.
  if (c < 0 || static_cast<std::size_t>(c) >= plate.bodies.size() ||
      plate.bodies[static_cast<std::size_t>(c)].positions.empty())
    return "Body \"" + body.id + "\" names assembly component " + n +
           ", which the current import does not have " + kAdvisoryEmDash +
           " it is not placed and its power is dropped (" +
           std::string(kSourceBodyComponentUnresolved) +
           "). Re-import the assembly or select Analytic box.";
  const auto& hidden = plate.meshImport.hiddenBodies;
  // The Geometry card lists this part as "Body c+1"; the note must name the row it sends you to.
  if (std::find(hidden.begin(), hidden.end(), c) != hidden.end())
    return "Body \"" + body.id + "\": component " + n + " (listed as " +
           geometryBodyLabel(static_cast<std::size_t>(c)) + " in Geometry) is hidden " +
           kAdvisoryEmDash + " it is not placed and its power is dropped (" +
           std::string(kSourceBodyComponentUnresolved) +
           "). Show it in Geometry or select Analytic box.";
  for (std::size_t j = 0; j < index; ++j) {
    if (plate.sourceBodies[j].component != body.component) continue;
    return "Body \"" + body.id + "\" tags component " + n + ", already tagged by \"" +
           plate.sourceBodies[j].id + "\" " + kAdvisoryEmDash +
           " the later body is not placed and its power is dropped (" +
           std::string(kSourceBodyOverlap) + ").";
  }
  return std::nullopt;
}

std::string sourceBodyGeometryLabel(const cryo::app::PlateLabState& plate, std::size_t index) {
  if (index >= plate.sourceBodies.size() || !plate.sourceBodies[index].component)
    return "Analytic box";
  return "Assembly component " + std::to_string(*plate.sourceBodies[index].component) +
         (sourceBodyComponentNote(plate, index) ? " (not placed)" : "");
}

std::string sourceBodyComponentChoice(const cryo::app::PlateLabState& plate, std::size_t index,
                                      std::size_t component) {
  const auto& hidden = plate.meshImport.hiddenBodies;
  std::string label = "Component " + std::to_string(component);
  if (std::find(hidden.begin(), hidden.end(), static_cast<int>(component)) != hidden.end())
    label += " (hidden)";
  for (std::size_t j = 0; j < plate.sourceBodies.size(); ++j) {
    if (j == index || plate.sourceBodies[j].component != static_cast<int>(component)) continue;
    label += " (tagged by \"" + plate.sourceBodies[j].id + "\")";
    break;
  }
  return label;
}

std::optional<std::string> sourceBodyComponentChoiceNote(const cryo::app::PlateLabState& plate,
                                                         std::size_t component) {
  const auto& hidden = plate.meshImport.hiddenBodies;
  if (std::find(hidden.begin(), hidden.end(), static_cast<int>(component)) == hidden.end())
    return std::nullopt;
  return "Hidden in Geometry (listed as " + geometryBodyLabel(component) +
         "). Selecting it shows the component again.";
}

const char* sourceBodyComponentBoundsNote() {
  return "Dimensions show the component bounds. Analytic box hides the component and hangs a "
         "box of these dimensions from the plate underside (a component above the plate moves "
         "beneath it); selecting the component again restores it.";
}

// --------------------------------------------------------------------------------------------
// E14 (D-E14-24) — the voxel-size advisor's offer card. See plate_panel_model.hpp.
// --------------------------------------------------------------------------------------------
namespace {

// U+2248 ALMOST EQUAL TO as explicit UTF-8 (the kMultiplySign discipline).
const std::string kAlmostEqual = "\xE2\x89\x88";

/// Grouped integer cell count ("88,344") — the fmt() grouping the cap fields already use.
std::string cellCount(int64_t cells) { return cryo::app::fmt(static_cast<double>(cells), 0); }

/// Voxel size for a UI sentence. 6 digits is enough for any 2-significant-figure offer and
/// fmt() strips the trailing zeros, so a round number reads round ("0.4 mm", not "0.400 mm").
std::string voxelMmText(double meters) { return cryo::app::fmtMm(meters, 6); }

}  // namespace

VoxelAdvisorCard voxelAdvisorCard(const cryo::app::PlateLabState& plate,
                                  std::uint64_t plateInputRevision,
                                  const std::optional<std::uint64_t>& dismissedRevision) {
  VoxelAdvisorCard card;
  // Never mid-solve: the running input is already submitted, and an offer to change it would be
  // an offer to supersede the result being computed.
  if (plate.running) return card;
  // Dismissed FOR THIS EDIT: any later plate edit advances the revision and re-offers.
  if (dismissedRevision.has_value() && *dismissedRevision == plateInputRevision) return card;
  // No mesh, no projection worth quoting (and no runnable solve to advise about).
  if (!plate.meshBounds.has_value()) return card;

  // A probe input avoids AppState::plateInput()'s imported mesh copy. The presentation cache
  // calls this only when inputs or offer visibility change, including tagged component bounds.
  cryo::PlateSimInput probe;
  probe.voxelSize = plate.voxelSize;
  probe.load = plate.load;
  probe.sourceBodies = plate.sourceBodies;
  probe.ihsBlock = plate.ihsBlock;
  probe.maxTotalCells = plate.maxTotalCells;
  probe.maxSolidCells = plate.maxSolidCells;
  // Pass only bounds to the advisor; never copy an assembly's triangle buffers.
  std::vector<std::optional<cryo::app::MeshBoundsPair>> componentBounds(plate.bodies.size());
  for (const auto& body : plate.sourceBodies) {
    if (!body.component || *body.component < 0 ||
        static_cast<std::size_t>(*body.component) >= plate.bodies.size() ||
        std::find(plate.meshImport.hiddenBodies.begin(), plate.meshImport.hiddenBodies.end(),
                  *body.component) != plate.meshImport.hiddenBodies.end()) continue;
    const auto index = static_cast<std::size_t>(*body.component);
    if (componentBounds[index] || plate.bodies[index].positions.empty()) continue;
    const auto bb = cryo::plate::meshBounds(plate.bodies[index]);
    componentBounds[index] = cryo::app::MeshBoundsPair{bb.min, bb.max};
  }
  const cryo::app::VoxelSizeRecommendation rec =
      cryo::app::recommendVoxelSize(probe, plate.meshBounds, &componentBounds);
  if (!rec.hasRecommendation) return card;

  const std::string rd = voxelMmText(rec.recommendedDx);
  card.visible = true;
  card.applyVoxelSize = rec.recommendedDx;
  card.question = "The voxel size may be too coarse for this setup " + kAdvisoryEmDash +
                  " adjust it to the smallest size recommended by the current data, " + rd + "?";
  card.detail = rec.reason;
  // E19 no-cap: a projection the advisor saturated is past the structural ceiling, the one limit
  // that remains without a key. Its memory figure is then a saturated number, so the projection
  // drops the memory clause and the limit line speaks instead (lead ruling 21).
  const bool pastLimit = rec.projectedTotalCells > cryo::plate::MAX_STRUCTURAL_CELLS ||
                         rec.projectedSolidCells > cryo::plate::MAX_STRUCTURAL_CELLS;
  card.projection = "At " + rd + ": grid " + kAlmostEqual + " " +
                    formatGridCells(static_cast<double>(rec.projectedTotalCells)) + " cells, " +
                    (pastLimit ? std::string()
                               : "about " +
                                     formatRunMemory(rec.projectedTotalCells,
                                                     rec.projectedSolidCells) +
                                     " of memory, ") +
                    kAlmostEqual + " " +
                    formatGridCells(static_cast<double>(rec.projectedSolidCells)) +
                    " solid unknowns.";
  if (pastLimit)
    card.limitLine = "That grid is past the solver's " + cellCount(cryo::plate::MAX_STRUCTURAL_CELLS) +
                     "-cell limit.";

  if (rec.exceedsCaps) {
    // WHICH cap and BY HOW MUCH, naming the fields the user would have to raise. Raising a cap
    // is an explicit second choice: this card never touches one.
    std::string over;
    std::string fields;
    if (rec.capToRaise == cryo::app::VoxelCapToRaise::Both) {
      over = "the Grid cell cap by " + cellCount(rec.totalCellsOverCap) + " cells and the Solid "
             "cell cap by " + cellCount(rec.solidCellsOverCap) + " cells";
      fields = "Raise both cap fields below";
    } else if (rec.capToRaise == cryo::app::VoxelCapToRaise::Total) {
      over = "the Grid cell cap by " + cellCount(rec.totalCellsOverCap) + " cells (" +
             cellCount(rec.activeTotalCap) + " now)";
      fields = "Raise the Grid cell cap field below";
    } else {
      over = "the Solid cell cap by " + cellCount(rec.solidCellsOverCap) + " cells (" +
             cellCount(rec.activeSolidCap) + " now)";
      fields = "Raise the Solid cell cap field below";
    }
    card.capLine = "That crosses " + over + ". " + fields + " to run at " + rd +
                   ", or keep the current voxel size.";
  }

  card.applyLabel = "Use " + rd;
  card.dismissLabel = "Keep " + voxelMmText(plate.voxelSize);
  return card;
}

const VoxelAdvisorCard& cachedVoxelAdvisorCard(VoxelAdvisorPresentationCache& cache,
    const cryo::app::PlateLabState& plate, std::uint64_t plateInputRevision,
    const std::optional<std::uint64_t>& dismissedRevision) {
  const bool sameOwner = !cache.meshOwner.owner_before(plate.mesh) &&
                        !plate.mesh.owner_before(cache.meshOwner);
  if (!sameOwner || cache.inputRevision != plateInputRevision ||
      cache.running != plate.running || cache.dismissedRevision != dismissedRevision) {
    cache.card = voxelAdvisorCard(plate, plateInputRevision, dismissedRevision);
    cache.meshOwner = plate.mesh;
    cache.inputRevision = plateInputRevision;
    cache.running = plate.running;
    cache.dismissedRevision = dismissedRevision;
  }
  return cache.card;
}

// --------------------------------------------------------------------------------------------
// E18 / spec 2A (step 2A.4): the "Cold plate parameters" card.
// --------------------------------------------------------------------------------------------
namespace {

using cryo::plate::ColdPlateField;
using cryo::plate::ColdPlateSpec;

std::string mmText(double metres) { return cryo::app::fmtMm(metres, 3); }

const char* kSerpentineNotice =
    "Serpentine plates solve on the Uniform grid: Adaptive does not qualify a multi-pass channel. "
    "The pressure drop leaves out the turn losses and is a lower bound.";
const char* kPortBandHint =
    "The inlet and outlet are seal bands over the channel mouths, not bored ports: the copper "
    "above them stays. Port diameter is recorded for the pressure-drop model and shapes no "
    "geometry.";

// The parser's error for a block this build cannot read, said truthfully for the plate in use:
// the parser's sentence ends "the embedded mesh is used", which is false when the plate is the
// procedural sample the design names (E18 ruling 39 (ii)) and when there is no plate at all.
std::string readOnlyReason(const std::string& verbatim, bool hasMesh, bool plateIsSample) {
  const nlohmann::ordered_json block = nlohmann::ordered_json::parse(verbatim, nullptr, false);
  std::string error = cryo::plate::parseColdPlateSpec(block).error;
  if (error.empty())
    error = "The cold plate parameters cannot be read. They are kept unchanged and are read-only.";
  if (!hasMesh || plateIsSample) {
    const std::string tail = "; the embedded mesh is used.";
    const std::size_t at = error.rfind(tail);
    if (at != std::string::npos && at + tail.size() == error.size())
      error = error.substr(0, at) +
              (!hasMesh ? ". The design embeds no plate, so there is none to solve."
                        : "; the procedural sample plate the design names is used.");
  }
  return error;
}

ColdPlateCardField numberField(ColdPlateField field, const char* label, double metres,
                               std::string limits) {
  ColdPlateCardField out;
  out.field = field;
  out.label = label;
  out.unit = "mm";
  out.value = metres * 1000.0;
  out.digits = 3;
  out.limits = std::move(limits);
  return out;
}

}  // namespace

ColdPlateCardPresentation coldPlateCardPresentation(const ColdPlateCardInput& input) {
  using namespace cryo::plate;
  ColdPlateCardPresentation out;
  out.notice = input.notice;
  out.portHint = kPortBandHint;
  out.canDetach = true;
  if (!input.block.spec.has_value()) {
    out.readOnly = true;
    out.readOnlyReason = readOnlyReason(input.block.verbatim, input.hasMesh, input.plateIsSample);
    return out;
  }
  const ColdPlateSpec& stored = *input.block.spec;
  const ColdPlateSpec& shown = input.draft.has_value() ? *input.draft : stored;
  const bool serpentine = shown.pattern == ColdPlatePattern::Serpentine;
  out.patternLabel = serpentine ? "Serpentine" : "Parallel bores";

  const std::string minWall = mmText(kMinGeneratedWall);
  const std::string maxExtent = "up to " + mmText(kMaxGeneratedExtent);
  out.fields = {
      numberField(ColdPlateField::LengthX, "Length", shown.lengthX,
                  maxExtent + "; the channels (length less two end walls) at least " +
                      mmText(kMinGeneratedChannelLength)),
      numberField(ColdPlateField::WidthY, "Width", shown.widthY,
                  maxExtent + "; side walls at least " + minWall),
      numberField(ColdPlateField::HeightZ, "Height", shown.heightZ,
                  maxExtent + "; the floor (height less channel depth and cover) at least " +
                      minWall),
      ColdPlateCardField{ColdPlateField::ChannelCount, "Channel count", "",
                         static_cast<double>(shown.channelCount), 0,
                         "at least 1, as many as the width holds with side walls of " + minWall,
                         true, std::nullopt},
      numberField(ColdPlateField::ChannelWidth, "Channel width", shown.channelWidth,
                  "at least " + minWall),
      numberField(ColdPlateField::ChannelDepth, "Channel depth", shown.channelDepth,
                  "at least " + minWall),
      numberField(ColdPlateField::FinThickness, "Fin thickness", shown.finThickness,
                  "at least " + minWall + " with more than one channel"),
      numberField(ColdPlateField::CoverThickness, "Cover thickness", shown.coverThickness,
                  "at least " + minWall),
      numberField(ColdPlateField::EndWall, "End wall", shown.endWall, "at least " + minWall),
      numberField(ColdPlateField::PortDiameter, "Port diameter", shown.portDiameter,
                  "above 0 mm"),
  };
  out.choices.push_back(ColdPlateCardChoice{ColdPlateField::InletEnd, "Inlet end",
                                            {"x min end", "x max end"},
                                            shown.inletEnd == ColdPlateInletEnd::XMax ? 1 : 0,
                                            true});
  // The first pass orders the passes of a serpentine; one pass is a straight channel.
  if (serpentine && shown.channelCount > 1)
    out.choices.push_back(ColdPlateCardChoice{ColdPlateField::FirstPass, "First pass",
                                              {"y min side", "y max side"},
                                              shown.firstPass == ColdPlateFirstPass::YMax ? 1 : 0,
                                              true});

  if (const std::optional<ColdPlateSpecError> error = validateColdPlateSpec(shown)) {
    out.error = error->message;
    out.errorField = error->field;
    for (ColdPlateCardField& f : out.fields)
      if (f.field == error->field) f.error = error->message;
  } else {
    const ColdPlateDerived derived = deriveColdPlate(shown);
    if (shown.channelCount > 1) out.readouts.push_back({"Pitch", mmText(derived.pitch)});
    out.readouts.push_back({"Floor", mmText(derived.floor)});
    out.readouts.push_back({"Side wall", mmText(derived.sideWall)});
    out.readouts.push_back({"Channel length", mmText(derived.channelLength)});
    out.readouts.push_back({"Thinnest feature", mmText(derived.minFeature)});
    // D-E18-4, spec 2C's one resolution rule: a feature needs kMinCellsAcross cells across it,
    // and floorToTwoSigFigs(t / kMinCellsAcross) is the cell size that resolves it.
    const double h = input.cellSize;
    if (std::isfinite(h) && h > 0 &&
        derived.minFeature < static_cast<double>(kMinCellsAcross) * h) {
      out.twoCellHint =
          "The thinnest feature, " + thinFeatureMmText(derived.minFeature, 3) +
          " mm, spans fewer than " + std::to_string(kMinCellsAcross) + " cells of " +
          thinFeatureMmText(h, 3) + " mm. Cells of " +
          thinFeatureMmText(floorToTwoSigFigs(derived.minFeature / kMinCellsAcross), 3) +
          " mm or smaller resolve it.";
    }
    out.showRegenerate = !input.draft.has_value() && !input.plateMatchesParameters &&
                         !validateColdPlateSpec(stored).has_value();
  }
  if (input.adaptive)
    out.adaptiveCellNote =
        "Adaptive refines down to " + thinFeatureMmText(input.cellSize, 3) +
        " mm but can keep coarser cells at a wall, so a run can still report a thin feature "
        "this card does not.";
  if (serpentine) out.serpentineNotice = kSerpentineNotice;
  out.voidRefusal = input.voidRefusal;
  return out;
}

ColdPlateSpec withColdPlateField(const ColdPlateSpec& spec, ColdPlateField field,
                                 double displayValue) {
  ColdPlateSpec out = spec;
  const double metres = displayValue / 1000.0;
  switch (field) {
    case ColdPlateField::LengthX: out.lengthX = metres; break;
    case ColdPlateField::WidthY: out.widthY = metres; break;
    case ColdPlateField::HeightZ: out.heightZ = metres; break;
    case ColdPlateField::ChannelWidth: out.channelWidth = metres; break;
    case ColdPlateField::ChannelDepth: out.channelDepth = metres; break;
    case ColdPlateField::FinThickness: out.finThickness = metres; break;
    case ColdPlateField::CoverThickness: out.coverThickness = metres; break;
    case ColdPlateField::EndWall: out.endWall = metres; break;
    case ColdPlateField::PortDiameter: out.portDiameter = metres; break;
    case ColdPlateField::ChannelCount: {
      // Validation names what is wrong with the count; here it only becomes an int.
      const double v = std::isfinite(displayValue) ? std::round(displayValue) : 0.0;
      constexpr double lo = static_cast<double>(std::numeric_limits<int>::min());
      constexpr double hi = static_cast<double>(std::numeric_limits<int>::max());
      out.channelCount = static_cast<int>(std::clamp(v, lo, hi));
      break;
    }
    default: break;  // version, pattern and the two choices are not numeric fields
  }
  return out;
}

ColdPlateSpec withColdPlateChoice(const ColdPlateSpec& spec, ColdPlateField field, int option) {
  ColdPlateSpec out = spec;
  if (field == ColdPlateField::InletEnd)
    out.inletEnd = option == 1 ? cryo::plate::ColdPlateInletEnd::XMax
                               : cryo::plate::ColdPlateInletEnd::XMin;
  else if (field == ColdPlateField::FirstPass)
    out.firstPass = option == 1 ? cryo::plate::ColdPlateFirstPass::YMax
                                : cryo::plate::ColdPlateFirstPass::YMin;
  return out;
}

std::string coldPlateBlockText(const std::optional<cryo::app::ColdPlateGeneratorBlock>& block) {
  if (!block) return {};
  if (block->spec) return cryo::plate::writeColdPlateSpec(*block->spec).dump();
  return block->verbatim;
}

void dropStaleColdPlateDraft(ColdPlateCardDraft& draft,
                             const std::optional<cryo::app::ColdPlateGeneratorBlock>& block) {
  if (draft.spec && (!block || !block->spec || coldPlateBlockText(block) != draft.blockText))
    draft = ColdPlateCardDraft{};
}

std::optional<ColdPlateSpec> coldPlateEditBase(
    const ColdPlateCardDraft& draft,
    const std::optional<cryo::app::ColdPlateGeneratorBlock>& block) {
  if (!block || !block->spec) return std::nullopt;
  if (draft.spec && draft.blockText == coldPlateBlockText(block)) return draft.spec;
  return block->spec;
}

void recordColdPlateEdit(ColdPlateCardDraft& draft,
                         const std::optional<cryo::app::ColdPlateGeneratorBlock>& block,
                         const ColdPlateSpec& attempted, bool refused) {
  if (refused) {
    draft.spec = attempted;
    draft.blockText = coldPlateBlockText(block);
  } else {
    draft = ColdPlateCardDraft{};
  }
}

ColdPlateEditOutcome coldPlateEditOutcome(
    const std::optional<cryo::app::ColdPlateGeneratorBlock>& block,
    const ColdPlateSpec& attempted) {
  if (!block || !block->spec) return ColdPlateEditOutcome::Apply;
  const ColdPlateSpec& stored = *block->spec;
  constexpr double kSameLength = 1e-12;  // one picometre, the generator's limit slack
  const auto same = [&](double a, double b) {
    return a == b || std::abs(a - b) <= kSameLength;
  };
  const bool unchanged =
      attempted.version == stored.version && attempted.pattern == stored.pattern &&
      attempted.channelCount == stored.channelCount && attempted.inletEnd == stored.inletEnd &&
      attempted.firstPass == stored.firstPass && same(attempted.lengthX, stored.lengthX) &&
      same(attempted.widthY, stored.widthY) && same(attempted.heightZ, stored.heightZ) &&
      same(attempted.channelWidth, stored.channelWidth) &&
      same(attempted.channelDepth, stored.channelDepth) &&
      same(attempted.finThickness, stored.finThickness) &&
      same(attempted.coverThickness, stored.coverThickness) &&
      same(attempted.endWall, stored.endWall) && same(attempted.portDiameter, stored.portDiameter);
  return unchanged ? ColdPlateEditOutcome::Unchanged : ColdPlateEditOutcome::Apply;
}

}  // namespace cryostudio::ui
