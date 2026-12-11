// ============================================================================================
// controls_panel.cpp - ControlsPanel.tsx + ChannelsCard.tsx native render adapters.
//
// Pure presentation/intent policy lives in plate_panel_model. This translation unit keeps the
// immediate-mode widget ordering and the shared deferred transaction boundary byte-for-byte with
// the former plate_panels.cpp implementation.
// ============================================================================================
#include "plate_panels.hpp"

#include "plate_panel_model.hpp"
#include "plate_panel_widgets.hpp"

#include "../ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "cryo/app/plate_geometry.hpp"
#include "cryo/app/plate_material.hpp"
#include "cryo/app/units.hpp"
#include "cryo/plate/voxelize.hpp"  // D-V4-2: MAX_STRUCTURAL_CELLS (app links cryo_plate)
#include "cryo/types.hpp"
#include "port_placement_model.hpp"  // E18 2B.5: the port check, PortEnd, the lock tooltip

namespace cryostudio::ui {

using namespace plate_panel_detail;

namespace {

// U+00D7 MULTIPLICATION SIGN, byte-explicit like the results-model literals (independent of the
// host source encoding). The E12β multiplier-override field's suffix.
constexpr const char* kMultiplySign = "\xC3\x97";

std::string trimAscii(const std::string& s) {
  std::size_t b = 0;
  std::size_t e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

// ChannelsCard's refrigerant input is controlled by the store on the web. Rebuild the adapter
// buffer from that value each frame too, instead of retaining a process-static editing latch that
// can survive a view unmount and later overwrite a newly loaded design.
void drawManualRefrigerantField(const cryo::app::PlateChannelsUI& channels,
                                PlateChannelsValuePatch& patch) {
  mutedText("Refrigerant");
  char buf[64]{};
  std::snprintf(buf, sizeof(buf), "%s", channels.refrigerantManual.value_or("").c_str());
  ImGui::PushID("ch-refrig");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  const bool changed = ImGui::InputTextWithHint("##t", "from graph", buf, sizeof(buf));
  ImGui::PopID();
  if (!changed) return;
  const std::string trimmed = trimAscii(std::string(buf));
  if (trimmed.empty()) patch.refrigerantManual.emplace(std::nullopt);
  else patch.refrigerantManual.emplace(trimmed);
}

// E4/P3 M2: will beginRunPlate actually attach the level-from-charge inverse? TRUE iff the
// solved loops[0] carries its M10 charge inventory AND the compressor OF THAT LOOP (node
// id == loop id — compile pins loop.id = comp.id) carries a commanded charge > 0. Mirrors
// the web gate `effectiveFloodedSpec()?.chargeInverse` EXACTLY — both Gate-P3 adversarial
// findings live here: the old first-node rule cross-wired cascade circuits, and omitting
// the loop.charge condition greyed the field out while the solve ignored the charge.
bool chargeInverseArmed(const cryo::app::AppState& st) {
  const std::optional<cryo::FloodedPoolSpec> flooded = st.effectiveFloodedSpec();
  return flooded.has_value() && flooded->chargeInverse.has_value();
}

// E18 2B.5: one port's typed fields (plate-local mm): box min / max x, y, z, or an old file's
// sphere centre x, y, z and radius. Each committed value goes through withPortField into
// intent.ports, which marks the frame's document transaction; a refused value changes and marks
// nothing and its reason shows under the fields. `locked` (the generator lock) disables every
// field with the Detach tooltip.
void drawPortFields(cryo::app::AppState& st, PlateLabUiState& ui, PlateControlIntent& intent,
                    PortEnd end, const std::optional<cryo::PortRegion>& port, bool locked) {
  const bool inlet = end == PortEnd::Inlet;
  mutedText(inlet ? "inlet" : "outlet");
  if (!port) {
    ImGui::SameLine();
    ImGui::TextWrapped("%s", portReadout(port).c_str());
    return;
  }
  const char* title = locked ? kPortGeneratorLockTooltip : nullptr;
  struct Field {
    const char* id;
    double metres;
    PortField field;
  };
  const auto row = [&](const char* label, const std::array<Field, 3>& fields) {
    mutedText(label);
    ImGui::SameLine();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float widthPx =
        std::max(1.0f, (ImGui::GetContentRegionAvail().x - 2.0f * spacing) / 3.0f) /
        cryostudio::ui::uiScale();
    for (std::size_t i = 0; i < fields.size(); ++i) {
      if (i > 0) ImGui::SameLine();
      if (auto v = plateNumberField(ui, fields[i].id, fields[i].metres * 1000.0, 3, std::nullopt,
                                    std::nullopt, nullptr, locked, widthPx, title)) {
        const PortFieldEdit edit = withPortField(st, intent, end, fields[i].field, *v);
        if (edit.rejected) ui.portFieldRejection = portFieldRejection(st, edit);
        else if (edit.applied) ui.portFieldRejection.reset();
      }
    }
  };
  if (const auto* box = std::get_if<cryo::PortBox>(&*port)) {
    row("min x y z mm", {Field{inlet ? "Inlet min x" : "Outlet min x", box->min[0], PortField::MinX},
                         Field{inlet ? "Inlet min y" : "Outlet min y", box->min[1], PortField::MinY},
                         Field{inlet ? "Inlet min z" : "Outlet min z", box->min[2], PortField::MinZ}});
    row("max x y z mm", {Field{inlet ? "Inlet max x" : "Outlet max x", box->max[0], PortField::MaxX},
                         Field{inlet ? "Inlet max y" : "Outlet max y", box->max[1], PortField::MaxY},
                         Field{inlet ? "Inlet max z" : "Outlet max z", box->max[2], PortField::MaxZ}});
    return;
  }
  const auto& sphere = std::get<cryo::PortSphere>(*port);
  row("centre x y z mm",
      {Field{inlet ? "Inlet centre x" : "Outlet centre x", sphere.center[0], PortField::CentreX},
       Field{inlet ? "Inlet centre y" : "Outlet centre y", sphere.center[1], PortField::CentreY},
       Field{inlet ? "Inlet centre z" : "Outlet centre z", sphere.center[2], PortField::CentreZ}});
  mutedText("radius");
  ImGui::SameLine();
  if (auto v = plateNumberField(ui, inlet ? "Inlet radius" : "Outlet radius",
                                sphere.radius * 1000.0, 3, std::nullopt, std::nullopt, "mm",
                                locked, -1.0f, title)) {
    const PortFieldEdit edit = withPortField(st, intent, end, PortField::Radius, *v);
    if (edit.rejected) ui.portFieldRejection = portFieldRejection(st, edit);
    else if (edit.applied) ui.portFieldRejection.reset();
  }
}

// E18 2B.5: the port verdict under the port fields. Uniform reads the shell's cached check
// (refreshed each frame in window_app.cpp) when it describes the ports shown; Adaptive reads the
// Prepare / check Adaptive report. Shown only where the check applies: channels on in
// InternalChannels with both ports set. Run is never blocked by it (D-E18-3).
void drawPortCheckStatus(const cryo::app::AppState& st, const PlateLabUiState& ui) {
  const auto& channels = st.plate.channels;
  if (!portToolsOffered(channels.enabled, st.plate.wettedMode) || !channels.inlet ||
      !channels.outlet)
    return;
  const cryo::DiscretizationMode method =
      st.plate.discretization ? st.plate.discretization->mode : cryo::DiscretizationMode::Uniform;
  if (method == cryo::DiscretizationMode::Adaptive) {
    const bool current = st.plate.preparationInputRevision == st.plateInputRevision;
    // Prepare checks the ports only when the prepared input carries channels. plateInput() sets
    // them from effectiveChannelSpec, and every input it reads (a solved cycle included) advances
    // plateInputRevision, so at the current revision this is what the report was prepared with.
    const bool portsChecked = st.effectiveChannelSpec().has_value();
    hintText(adaptivePortStatus(st.plate.preparationReport, current, portsChecked));
    return;
  }
  const PortCheck* check = currentPortCheck(ui.portCheck, channels.inlet, channels.outlet,
                                            st.plate.wettedMode, channels.enabled, method);
  if (!check) return;  // edited this frame: the shell's refresh follows before the next frame
  if (!check->status.empty()) styledWrapped(check->status, check->feeds ? kOk : kWarn);
  if (!check->previewNote.empty()) hintText(check->previewNote);
}

// ChannelsCard.tsx — drawn as the "Refrigerant channels" sibling card of drawPlateSimPanel.
bool drawChannelsCard(cryo::app::AppState& st, PlateLabUiState& ui,
                      PlateControlIntent& intent) {
  using cryo::app::ChannelsSource;
  using cryo::BoilingCorrelation;
  using cryo::WettedMode;
  cryo::app::PlateChannelsUI& channels = st.plate.channels;
  const bool hasMesh = st.plate.meshBounds.has_value();
  const bool hasCycle = st.cycleResult && st.cycleResult->ok && !st.cycleResult->loops.empty();
  // floodedPool bypasses the E1 per-channel march entirely (effectiveChannelSpec/
  // beginRunPlate never populate in.channels there); only the pool source
  // (refrigerant/pressure) still matters, and beginRunPlate's flooded branch reads it
  // regardless of channels.enabled — so the card shows just that, always visible,
  // instead of the enable-gated march UI. Mirrors ChannelsCard.tsx.
  const ChannelsCardPresentation presentation =
      channelsCardPresentation(st.plate.wettedMode, channels, hasMesh, hasCycle,
                               /*generatorActive=*/st.plate.generator.has_value());  // E18 2A.4
  const bool isFlooded = presentation.isFlooded;
  const bool isBath = presentation.isBath;
  const bool enabledAtFrameStart = channels.enabled;
  const ChannelsSource sourceAtFrameStart = channels.source;
  PlateChannelsValuePatch valuePatch;

  beginCardGroup();
  mutedText("Refrigerant channels");
  if (!isFlooded && !isBath) {
    ImGui::SameLine();
    bool enabledChoice = enabledAtFrameStart;
    if (checkboxLine("ch-enable", "enable", enabledChoice,
                     "Run a per-channel two-phase march instead of the uniform coolant BC")) {
      intent.channelsEnabled = enabledChoice;
    }
  }

  if (presentation.showMissingMeshHint) {
    hintText(noPlateChannelsHint(st));
  }

  if (isBath) {
    hintText("Bath cooling is configured under Simulation setup. The per-channel march "
             "never runs in bath mode.");
  } else if (isFlooded) {
    // ---- Pool source ----
    mutedText("Pool source");
    ImGui::PushID("ch-source");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##c", sourceAtFrameStart == ChannelsSource::FromCycle ? "From cycle"
                                                                                    : "Manual")) {
      if (ImGui::Selectable("From cycle", sourceAtFrameStart == ChannelsSource::FromCycle)) {
        if (sourceAtFrameStart != ChannelsSource::FromCycle)
          intent.channelsSource = ChannelsSource::FromCycle;
      }
      if (ImGui::Selectable("Manual", sourceAtFrameStart == ChannelsSource::Manual)) {
        if (sourceAtFrameStart != ChannelsSource::Manual)
          intent.channelsSource = ChannelsSource::Manual;
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    if (presentation.showSourceMissingHint) {
      hintText("No cycle result yet. Run the cycle or select Manual.");
    }

    if (sourceAtFrameStart == ChannelsSource::Manual) {
      // ---- Refrigerant (free text) ----
      drawManualRefrigerantField(channels, valuePatch);

      // ---- Inlet pressure ----
      mutedText("Inlet pressure");
      if (auto v = plateNumberField(ui, "Manual inlet pressure",
                                    cryo::app::toBar(channels.inletPressureManual), 2, 0.1,
                                    2000.0, "bar")) {
        valuePatch.inletPressureManual = cryo::app::fromBar(*v);
      }
    }

    hintText("Sets the pool state for the flooded solve — the per-channel march never runs in "
             "flooded pool mode.");
  } else if (presentation.showChannelMarchFields) {
    // ---- Coolant phase (E7β + E7ζ) ----
    mutedText("Coolant phase");
    ImGui::PushID("ch-phase");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const bool spNow = channels.phase == cryo::ChannelPhase::SinglePhase;
    const bool scNow = channels.phase == cryo::ChannelPhase::Supercritical;
    if (ImGui::BeginCombo("##c", scNow   ? "Supercritical (experimental, sCO₂)"
                                 : spNow ? "Single-phase (waterblock)"
                                         : "Two-phase (boiling refrigerant)")) {
      if (ImGui::Selectable("Two-phase (boiling refrigerant)", !spNow && !scNow) &&
          (spNow || scNow)) {
        valuePatch.phase = cryo::ChannelPhase::TwoPhase;
      }
      if (ImGui::Selectable("Single-phase (waterblock)", spNow) && !spNow) {
        valuePatch.phase = cryo::ChannelPhase::SinglePhase;
      }
      if (ImGui::Selectable("Supercritical (experimental, sCO₂)", scNow) && !scNow) {
        valuePatch.phase = cryo::ChannelPhase::Supercritical;
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();

    if (presentation.isSupercritical) {
      // ---- E7ζ supercritical fields (fixed CO₂, inlet T + mass flow + operating P) ----
      mutedText("Coolant fluid");
      hintText("CO₂ (R744)");

      mutedText("Inlet temperature");
      if (auto v = plateNumberField(ui, "Supercritical inlet temperature",
                                    cryo::app::toC(channels.inletTemperature), 1, -20.0, 300.0,
                                    "°C")) {
        valuePatch.inletTemperature = cryo::app::fromC(*v);
      }
      hintText("Bulk inlet above the critical point stays a single dense phase.");

      mutedText("Mass flow ṁ");
      if (auto v = plateNumberField(ui, "Supercritical mass flow",
                                    cryo::app::toGs(channels.mdotManual), 2, 0.01, 100000.0,
                                    "g/s")) {
        valuePatch.mdotManual = fromGs(*v);
      }

      mutedText("Operating pressure");
      if (auto v = plateNumberField(ui, "Supercritical operating pressure",
                                    cryo::app::toBar(channels.inletPressureManual), 2, 0.1,
                                    2000.0, "bar")) {
        valuePatch.inletPressureManual = cryo::app::fromBar(*v);
      }
      hintText("Must exceed the CO₂ critical pressure — a sub-critical operating pressure is "
               "refused before the solve.");
    } else if (presentation.isSinglePhase) {
      // ---- Single-phase coolant fields (E15/M0 fluid selector, inlet T + mass flow) ----
      mutedText("Coolant fluid");
      ImGui::PushID("ch-coolant");
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
      if (ImGui::BeginCombo("##c", coolantSelectorLabel(channels.fluid).c_str())) {
        for (const CoolantSelectorOption& opt : coolantSelectorOptions()) {
          const bool selected = opt.spec == channels.fluid;
          if (ImGui::Selectable(opt.label.c_str(), selected) && !selected) {
            valuePatch.fluid.emplace(opt.spec);
          }
        }
        ImGui::EndCombo();
      }
      ImGui::PopID();
      if (coolantTakesMassFraction(channels.fluid)) {
        mutedText("Mass fraction");
        if (auto v = plateNumberField(ui, "Coolant mass fraction",
                                      *channels.fluid->massFraction * 100.0, 1, 0.0, 100.0, "%")) {
          cryo::CoolantFluidSpec next = *channels.fluid;
          next.massFraction = *v / 100.0;
          valuePatch.fluid.emplace(next);
        }
      }

      mutedText("Inlet temperature");
      if (auto v = plateNumberField(ui, "Single-phase inlet temperature",
                                    cryo::app::toC(channels.inletTemperature), 1, -80.0, 95.0,
                                    "°C")) {
        valuePatch.inletTemperature = cryo::app::fromC(*v);
      }
      hintText(coolantSelectorHint(channels.fluid));

      mutedText("Mass flow ṁ");
      if (auto v = plateNumberField(ui, "Single-phase mass flow",
                                    cryo::app::toGs(channels.mdotManual), 2, 0.01, 100000.0,
                                    "g/s")) {
        valuePatch.mdotManual = fromGs(*v);
      }

      mutedText("Inlet pressure");
      if (auto v = plateNumberField(ui, "Single-phase inlet pressure",
                                    cryo::app::toBar(channels.inletPressureManual), 2, 0.1,
                                    2000.0, "bar")) {
        valuePatch.inletPressureManual = cryo::app::fromBar(*v);
      }
    } else {
      // ---- Inlet state source ----
      mutedText("Inlet state source");
      ImGui::PushID("ch-source");
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
      if (ImGui::BeginCombo("##c", sourceAtFrameStart == ChannelsSource::FromCycle ? "From cycle"
                                                                                      : "Manual")) {
        if (ImGui::Selectable("From cycle", sourceAtFrameStart == ChannelsSource::FromCycle)) {
          if (sourceAtFrameStart != ChannelsSource::FromCycle)
            intent.channelsSource = ChannelsSource::FromCycle;
        }
        if (ImGui::Selectable("Manual", sourceAtFrameStart == ChannelsSource::Manual)) {
          if (sourceAtFrameStart != ChannelsSource::Manual)
            intent.channelsSource = ChannelsSource::Manual;
        }
        ImGui::EndCombo();
      }
      ImGui::PopID();
      if (presentation.showSourceMissingHint) {
        hintText("No cycle result yet. Run the cycle or select Manual.");
      }

      if (presentation.showTwoPhaseSourceFields) {
        // ---- Refrigerant (free text) ----
        drawManualRefrigerantField(channels, valuePatch);

        // ---- Mass flow ṁ ----
        mutedText("Mass flow ṁ");
        if (auto v = plateNumberField(ui, "Manual refrigerant mass flow",
                                      cryo::app::toGs(channels.mdotManual), 2, 0.01, 100000.0,
                                      "g/s")) {
          valuePatch.mdotManual = fromGs(*v);
        }

        // ---- Inlet pressure ----
        mutedText("Inlet pressure");
        if (auto v = plateNumberField(ui, "Manual inlet pressure",
                                      cryo::app::toBar(channels.inletPressureManual), 2, 0.1,
                                      2000.0, "bar")) {
          valuePatch.inletPressureManual = cryo::app::fromBar(*v);
        }

        // ---- Inlet quality ----
        mutedText("Inlet quality");
        if (auto v = plateNumberField(ui, "Manual inlet vapor quality",
                                      channels.inletQualityManual, 2, 0.0, 1.0, nullptr)) {
          valuePatch.inletQualityManual = *v;
        }
        hintText("0 = saturated liquid, 1 = saturated vapor.");
      }

      // ---- Boiling correlation ----
      mutedText("Boiling correlation");
      ImGui::PushID("ch-corr");
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
      if (ImGui::BeginCombo("##c", channels.correlation == BoilingCorrelation::GungorWinterton
                                        ? "Gungor–Winterton (default)"
                                        : "Kandlikar (cross-check)")) {
        if (ImGui::Selectable("Gungor–Winterton (default)",
                              channels.correlation == BoilingCorrelation::GungorWinterton)) {
          intent.channelsCorrelation = BoilingCorrelation::GungorWinterton;
        }
        if (ImGui::Selectable("Kandlikar (cross-check)",
                              channels.correlation == BoilingCorrelation::Kandlikar)) {
          intent.channelsCorrelation = BoilingCorrelation::Kandlikar;
        }
        ImGui::EndCombo();
      }
      ImGui::PopID();
    }

    // ---- Port regions (E18 2B.5: typed fields, the port check, the generator lock) ----
    mutedText("Port regions");
    // Every port writer below is gated on the presentation; while a 2A generator drives the plate
    // each disabled writer says why (kPortGeneratorLockTooltip).
    const bool portsLocked = presentation.generatorActive;
    dropStalePortFieldRejection(ui.portFieldRejection, st);
    drawPortFields(st, ui, intent, PortEnd::Inlet, channels.inlet, !presentation.canEditPorts);
    drawPortFields(st, ui, intent, PortEnd::Outlet, channels.outlet, !presentation.canEditPorts);
    if (ui.portFieldRejection) warnText(ui.portFieldRejection->message);

    const float btnW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (!presentation.canAutoPropose) ImGui::BeginDisabled();
    if (ImGui::Button("Auto-propose ports", ImVec2(btnW, 0.0f))) {
      if (st.plate.meshBounds.has_value()) {
        if (auto ports = cryo::app::proposePorts((*st.plate.meshBounds)[0],
                                                  (*st.plate.meshBounds)[1])) {
          intent.ports = PlatePortSelection{ports->inlet, ports->outlet};
          ui.portFieldRejection.reset();
        }
      }
    }
    // AllowWhenDisabled: the web keeps the title tooltip while disabled (N5.2 precedent).
    if (!presentation.canAutoPropose &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      wrappedTooltip(portsLocked ? std::string(kPortGeneratorLockTooltip) : noPlateTooltip(st));
    }
    if (!presentation.canAutoPropose) ImGui::EndDisabled();
    ImGui::SameLine();
    const bool clearDisabled = !presentation.canClearPorts;
    if (clearDisabled) ImGui::BeginDisabled();
    if (ImGui::Button("Clear", ImVec2(btnW, 0.0f))) {
      intent.ports = PlatePortSelection{};
      ui.portFieldRejection.reset();
    }
    if (clearDisabled && portsLocked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      wrappedTooltip(kPortGeneratorLockTooltip);
    }
    if (clearDisabled) ImGui::EndDisabled();

    hintText("Auto-propose bands the two ends of the plate's longest horizontal axis.");
    if (presentation.showPortsIncompleteWarning) {
      warnText("Both ports must be set before the per-channel march runs.");
    }
    drawPortCheckStatus(st, ui);
  }

  endCardGroup();
  PlateChannelsValueTransition transition =
      reducePlateChannelsValuePatch(channels, valuePatch);
  if (transition.changed) channels = std::move(transition.next);
  return transition.changed;
}

}  // namespace

namespace {

std::string deviceChoiceLabel(const std::vector<cryo::conduction::ConductionDevice>& devices,
                              const cryo::conduction::ConductionDevice& device) {
  // A short ordinal comes first so identical board names remain distinct in a narrow inspector.
  const auto sameName = [&](const auto& candidate) { return candidate.name == device.name; };
  if (std::count_if(devices.begin(), devices.end(), sameName) == 1) return device.name;
  const auto it = std::find_if(devices.begin(), devices.end(),
      [&](const auto& candidate) { return candidate.id == device.id; });
  const auto ordinal = 1 + std::count_if(devices.begin(), it, sameName);
  return "GPU " + std::to_string(ordinal) + " · " + device.name;
}

void drawComputeDevicePicker(std::string& selectedId,
    std::optional<std::vector<cryo::conduction::ConductionDevice>>& devices) {
  const bool firstLookup = !devices;
  if (firstLookup) devices = cryo::conduction::listConductionDevices();
  const auto selected = std::find_if(devices->begin(), devices->end(),
      [&](const auto& device) { return device.id == selectedId; });
  const bool unavailable = !selectedId.empty() && selected == devices->end();
  const std::string preview = selectedId.empty() ? "Automatic" :
      unavailable ? "Unavailable GPU" : deviceChoiceLabel(*devices, *selected);
  mutedText("Compute GPU");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::BeginCombo("##computeDevice", preview.c_str())) {
    // Refresh hot-plugged adapters when the list opens. Never enumerate on each frame.
    if (!firstLookup && ImGui::IsWindowAppearing()) devices = cryo::conduction::listConductionDevices();
    if (ImGui::Selectable("Automatic", selectedId.empty())) selectedId.clear();
    if (selectedId.empty()) ImGui::SetItemDefaultFocus();
    for (const auto& device : *devices) {
      ImGui::PushID(device.id.c_str());
      const auto label = deviceChoiceLabel(*devices, device);
      if (ImGui::Selectable(label.c_str(), device.id == selectedId)) selectedId = device.id;
      if (device.id == selectedId) ImGui::SetItemDefaultFocus();
      ImGui::SetItemTooltip("%s", device.id.c_str());
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  if (!selectedId.empty()) ImGui::SetItemTooltip("%s", selectedId.c_str());
  if (!selectedId.empty() && std::none_of(devices->begin(), devices->end(),
      [&](const auto& device) { return device.id == selectedId; }))
    warnText("Selected GPU " + selectedId + " is unavailable. The next solve will fall back to CPU.");
  else if (devices->empty())
    hintText("No compatible Vulkan compute GPU is available. The next solve will use CPU.");
}

}  // namespace

void drawPlateSimPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       bool& plateGpuEngine,
                       std::string& computeGpuId,
                       std::optional<std::vector<cryo::conduction::ConductionDevice>>& computeDevices,
                       int& cpuThreads, const std::string& engineDesc) {
  using cryo::app::PlateMaterialKind;
  using cryo::app::TcoolantMode;
  using cryo::WettedMode;
  cryo::app::PlateLabState& plate = st.plate;
  beginPlateDraftDomain(ui, PlateDraftDomain::Controls);
  PlateControlIntent controlIntent;
  bool inputChanged = false;
  std::optional<cryo::DiscretizationMode> discretizationMode;
  // E14 (D-E14-24) voxel-size advisor, drained in the epilogue with every other edit.
  std::optional<double> voxelAdvisorApply;
  bool voxelAdvisorDismiss = false;

  beginCardGroup();
  mutedText("Plate sim");

  // ---- Material ----
  const PlateMaterialKind matKind = cryo::app::plateMaterialKind(plate.material);
  {
    mutedText("Material");
    ImGui::PushID("material");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const char* preview =
        matKind == PlateMaterialKind::Copper
            ? "Copper — k = 390 W/(m·K)"
            : matKind == PlateMaterialKind::Aluminum ? "Aluminum 6061 — k = 167 W/(m·K)"
                                                      : "Custom…";
    if (ImGui::BeginCombo("##c", preview)) {
      if (ImGui::Selectable("Copper — k = 390 W/(m·K)",
                            matKind == PlateMaterialKind::Copper)) {
        if (matKind != PlateMaterialKind::Copper)
          controlIntent.materialKind = PlateMaterialKind::Copper;
      }
      if (ImGui::Selectable("Aluminum 6061 — k = 167 W/(m·K)",
                            matKind == PlateMaterialKind::Aluminum)) {
        if (matKind != PlateMaterialKind::Aluminum)
          controlIntent.materialKind = PlateMaterialKind::Aluminum;
      }
      if (ImGui::Selectable("Custom…", matKind == PlateMaterialKind::Custom)) {
        if (matKind != PlateMaterialKind::Custom)
          controlIntent.materialKind = PlateMaterialKind::Custom;
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    const bool customMaterial = matKind == PlateMaterialKind::Custom;
    if (customMaterial) {
      if (auto v = plateNumberField(ui, "Custom thermal conductivity", plate.material.k, 1,
                                    0.1, 3000.0, "W/(m·K)")) {
        cryo::PlateMaterial next =
            cryo::app::plateMaterialForKind(PlateMaterialKind::Custom, *v);
        // plateMaterialForKind builds a BARE Custom record (D-E9-6: no density/cp). Carry the
        // transient mass fields through a k edit — they are independent inputs, not a function
        // of k, and dropping them here would silently un-march a custom material.
        next.density = plate.material.density;
        next.cp = plate.material.cp;
        plate.material = std::move(next);
        inputChanged = true;
      }
    }
    // ---- E9/α (D-E9-6) transient mass fields ----
    // ρcp = density·cp feeds the D-E9-3 mass term; both are transient-ONLY (the steady solve
    // reads material.k alone). Under a preset they show that preset's 300 K catalog values —
    // exactly what the march resolves via materialWithPresetThermalMass — read-only, which is the
    // idiom the k field already uses (a preset is never edited in place; Custom… is where you
    // edit, and switching carries the values over). Under Custom they are editable and
    // canonical-absent at 0, the R″/TIM1/TIM2 idiom.
    {
      const cryo::PlateMaterial shown = cryo::app::materialWithPresetThermalMass(plate.material);
      const char* presetTitle =
          customMaterial ? nullptr : "300 K preset value — pick Custom… to edit";
      mutedText("density");
      if (auto v = plateNumberField(ui, "Material density", shown.density.value_or(0.0), 1, 0.0,
                                    std::nullopt, "kg/m³", !customMaterial, -1.0f, presetTitle)) {
        plate.material.density = *v > 0.0 ? std::optional<double>(*v) : std::nullopt;
        inputChanged = true;
      }
      mutedText("cp");
      if (auto v = plateNumberField(ui, "Material cp", shown.cp.value_or(0.0), 1, 0.0,
                                    std::nullopt, "J/(kg·K)", !customMaterial, -1.0f,
                                    presetTitle)) {
        plate.material.cp = *v > 0.0 ? std::optional<double>(*v) : std::nullopt;
        inputChanged = true;
      }
      hintText(customMaterial ? "transient mass ρcp = density · cp; 0 = unset (steady-only)"
                              : "transient mass ρcp = density · cp; 300 K preset values");
    }
  }

  // ---- Coolant HTC h ----
  mutedText("Coolant HTC h");
  {
    const bool coolantHDisabled = plate.wettedMode == WettedMode::FloodedPool;
    if (auto v = plateNumberField(ui, "Coolant HTC h", plate.hCoolant, 0, 10.0, 200000.0,
                                  "W/(m²·K)", coolantHDisabled, -1.0f,
                                  coolantHDisabled
                                      ? "unused in flooded pool — the pool boils at Tsat of the pool pressure"
                                      : nullptr)) {
      plate.hCoolant = *v;
      inputChanged = true;
    }
  }
  hintText("two-phase evap: 2000–15000");

  // ---- Coolant temperature ----
  mutedText("Coolant temperature");
  const bool hasCycleTe = st.cycleResult && st.cycleResult->ok && !st.cycleResult->loops.empty();
  const bool cyclePowerSearch = st.platePowerSearchUsesCycle();
  ImGui::PushID("tcool-fromcycle");
  if (ImGui::RadioButton("##r", plate.tcoolantMode == TcoolantMode::FromCycle)) {
    controlIntent.tcoolantMode = TcoolantMode::FromCycle;
  }
  ImGui::SameLine();
  ImGui::TextUnformatted("from cycle result");
  if (plate.tcoolantMode == TcoolantMode::FromCycle && !cyclePowerSearch) {
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    ImGui::TextUnformatted(cryo::app::fmtT(st.effectiveTcoolant()).c_str());
    ImGui::PopStyleColor();
  }
  ImGui::PopID();
  if (plate.tcoolantMode == TcoolantMode::FromCycle && !cyclePowerSearch) {
    if (!hasCycleTe) {
      hintText("No cycle result yet. Run the cycle in Builder to replace the manual fallback.");
    } else if (st.cycleStale) {
      warnText("The cycle design has changed. Run the cycle in Builder to refresh this temperature.");
    }
    if (hasCycleTe && !plate.solveFor.enabled && !plate.channels.enabled &&
        (plate.wettedMode == WettedMode::InternalChannels || plate.wettedMode == WettedMode::AllExceptBase)) {
      hintText("A fixed-load plate run holds this temperature at the value from the " +
               cryo::app::fmtQ(st.cycleResult->loops.front().Qevap) + " cycle operating point.");
    }
  }
  ImGui::PushID("tcool-manual");
  if (ImGui::RadioButton("##r", plate.tcoolantMode == TcoolantMode::Manual)) {
    controlIntent.tcoolantMode = TcoolantMode::Manual;
  }
  ImGui::SameLine();
  ImGui::TextUnformatted("manual");
  ImGui::PopID();
  {
    const bool tFloodedDisabled = plate.wettedMode == WettedMode::FloodedPool;
    const bool tDisabled = plate.tcoolantMode != TcoolantMode::Manual || tFloodedDisabled;
    if (auto v = plateNumberField(ui, "Manual coolant temperature",
                                  cryo::app::toC(plate.tcoolantManual), 1, -150.0, 150.0, "°C",
                                  tDisabled, -1.0f,
                                  tFloodedDisabled
                                      ? "unused in flooded pool — the pool boils at Tsat of the pool pressure"
                                      : nullptr)) {
      plate.tcoolantManual = cryo::app::fromC(*v);
      inputChanged = true;
    }
  }

  // ---- Wetted surfaces ----
  {
    mutedText("Wetted surfaces");
    ImGui::PushID("wetted");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    using cryo::BathFamily;
    // E7δ/ε bath-selection registry (regress#5) — the shared byte-twin of platePanelModel.ts
    // BATH_SELECTIONS (bathSelections() in plate_panel_model, also used by the result title). ONE
    // row per shipped (family, fluid) bath configuration; ε adds a fluid by adding a row THERE and
    // in the web table, with no selector-logic edit. The preview/selected state keys on the
    // (family, fluid) pair — exact match first, then the family's first row.
    const std::vector<BathSelection>& kBathSelections = bathSelections();
    // Resolve the active bath row (exact (family,fluid) ?? first-of-family ?? first) — mirror of
    // wettedSelectionValue. Also gives each Selectable its selected highlight.
    const BathSelection* activeBath = nullptr;
    if (plate.wettedMode == WettedMode::Bath) {
      const BathSelection* byFamily = nullptr;
      for (const BathSelection& s : kBathSelections) {
        if (s.family == plate.channels.bathFamily) {
          if (byFamily == nullptr) byFamily = &s;
          if (plate.channels.bathFluid == s.fluid) {
            activeBath = &s;
            break;
          }
        }
      }
      if (activeBath == nullptr) activeBath = byFamily != nullptr ? byFamily : &kBathSelections[0];
    }
    const char* preview = "Internal channels";
    switch (plate.wettedMode) {
      case WettedMode::InternalChannels: preview = "Internal channels"; break;
      case WettedMode::AllExceptBase: preview = "All except base"; break;
      case WettedMode::FloodedPool: preview = "Flooded pool"; break;
      case WettedMode::Bath: preview = activeBath->label; break;
    }
    if (ImGui::BeginCombo("##c", preview)) {
      if (ImGui::Selectable("Internal channels", plate.wettedMode == WettedMode::InternalChannels)) {
        if (plate.wettedMode != WettedMode::InternalChannels)
          controlIntent.wettedMode = WettedMode::InternalChannels;
      }
      if (ImGui::Selectable("All except base", plate.wettedMode == WettedMode::AllExceptBase)) {
        if (plate.wettedMode != WettedMode::AllExceptBase)
          controlIntent.wettedMode = WettedMode::AllExceptBase;
      }
      if (ImGui::Selectable("Flooded pool", plate.wettedMode == WettedMode::FloodedPool)) {
        if (plate.wettedMode != WettedMode::FloodedPool)
          controlIntent.wettedMode = WettedMode::FloodedPool;
      }
      // Each bath entry carries the family AND its shipped fluid from the registry (v1: one per family).
      for (const BathSelection& s : kBathSelections) {
        const bool selected = activeBath == &s;
        if (ImGui::Selectable(s.label, selected) && !selected) {
          controlIntent.wettedMode = WettedMode::Bath;
          plate.channels.bathFamily = s.family;
          plate.channels.bathFluid = s.fluid;
          inputChanged = true;
        }
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    hintText(wettedHelp(plate.wettedMode));

    if (plate.wettedMode == WettedMode::FloodedPool) {
      mutedText("Liquid level");
      // E4/P3 M2: level from charge — a commanded compressor charge (fromCycle source, solved
      // cycle) drives the level via the level-from-charge inverse; the manual field is
      // read-only then (same disabled idiom as Coolant HTC h / manual coolant T above).
      const bool levelFromCharge =
          plate.channels.source == cryo::app::ChannelsSource::FromCycle &&
          chargeInverseArmed(st);
      // While the inverse is armed the disabled field shows the SOLVED level (the number
      // that actually governs), not the ignored manual value — Gate-P3 UI-truthfulness
      // finding; ControlsPanel.tsx mirror. Falls back to the manual value pre-solve.
      const double shownLevel =
          levelFromCharge && plate.result && plate.result->flooded.has_value()
              ? plate.result->flooded->levelFraction
              : plate.floodLevel;
      if (auto v = plateNumberField(ui, "Liquid level", shownLevel * 100.0, 0, 0.0, 100.0,
                                    "%", levelFromCharge, -1.0f,
                                    levelFromCharge
                                        ? "level from charge — commanded charge on the compressor sets the level"
                                        : nullptr)) {
        plate.floodLevel = *v / 100.0;
        inputChanged = true;
      }

      mutedText("Vapor-space h");
      if (auto v = plateNumberField(ui, "Vapor-space h", plate.floodVaporH, 0, 0.0,
                                    std::nullopt, "W/(m²·K)", false, -1.0f,
                                    "0 = adiabatic vapor space")) {
        plate.floodVaporH = *v;
        inputChanged = true;
      }

      hintText("Pool refrigerant + pressure come from the Channels source fields (manual or "
               "from cycle).");

      // ---- E12β jet impingement (D-E12-1..6) — the OPT-IN array over the pool ----------------
      // Absent ⇒ no design key, no runtime spec, the byte-frozen jet-absent solve. Every field
      // here is authoring only: the engine owns the envelope (transfer bands, hard drops, the cap
      // and the floor) and states its verdict in the JET_CHF_* warnings + the Jet CHF readout.
      mutedText("Jet impingement");
      ImGui::SameLine();
      bool jetOn = plate.jet.has_value();
      if (checkboxLine("jet-enable", "enable", jetOn,
                       "Raise the CHF ceiling on the EXPOSED top surface inside a target footprint "
                       "— the topmost submerged (+z) face of each column, so a bore or channel "
                       "floor beneath it is not credited — with an impinging jet array (the pool "
                       "boiling closure itself does not change)")) {
        if (jetOn) plate.jet = defaultJetUi(plate.meshBounds);
        else plate.jet.reset();
        inputChanged = true;
      }
      if (plate.jet.has_value()) {
        cryo::app::PlateJetUI& jet = *plate.jet;

        mutedText("Jets");
        if (auto v = plateNumberField(ui, "Jet count", static_cast<double>(jet.jets), 0, 1.0,
                                      static_cast<double>(cryo::FLOODED_JET_COUNT_MAX), nullptr,
                                      false, -1.0f,
                                      "N nozzles in the array")) {
          if (const std::optional<int> jets = jetCountFromField(*v)) {
            jet.jets = *jets;
            inputChanged = true;
          }
        }

        mutedText("Nozzle diameter");
        if (auto v = plateNumberField(ui, "Nozzle diameter", cryo::app::toMm(jet.nozzleDiameter), 3,
                                      0.0, std::nullopt, "mm")) {
          jet.nozzleDiameter = cryo::app::fromMm(*v);
          inputChanged = true;
        }

        // The drive is EXCLUSIVE (D-E12-5, three-way since E12γ): the state keeps both authored
        // numbers so a toggle loses nothing, but exactly one drive is lowered and exactly one is
        // persisted.
        //
        // E12γ (R7, corrected by the E12γ review): "From cycle" is selectable only while the run
        // would actually route through runCoupledPlate, which is the only place the flow is ever
        // resolved. Two of that routing predicate's conjuncts are knowable here and BOTH gate the
        // entry — the pool source is cycle-linked AND the pool spec resolved (which on this source
        // branch means a solved loops[0]). The third, "compileGraph still yields a spec", cannot be
        // answered per frame, so it keys the ADVISORY below instead (via cycleStale) rather than
        // the gate. Disabled entries keep a tooltip saying what the drive would have done and why
        // it cannot; a design that carries the drive anyway still loads, and gets the advisory plus
        // the engine's own hard drop.
        mutedText("Drive");
        const bool poolFromCycleSource =
            plate.channels.source == cryo::app::ChannelsSource::FromCycle;
        const bool poolSpecResolved = st.effectiveFloodedSpec().has_value();
        const cryostudio::ui::JetFromCycleAvailability fromCycleAvail =
            cryostudio::ui::jetFromCycleAvailability(poolFromCycleSource, poolSpecResolved);
        ImGui::PushID("jet-drive");
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        const bool byFlow = jet.drive == cryo::app::JetDrive::VolumetricFlow;
        const bool byCycle = jet.drive == cryo::app::JetDrive::FromCycle;
        const char* driveLabel = byFlow    ? "Volumetric flow (array total)"
                                 : byCycle ? "From cycle"
                                           : "Nozzle-exit velocity";
        if (ImGui::BeginCombo("##c", driveLabel)) {
          if (ImGui::Selectable("Nozzle-exit velocity", !byFlow && !byCycle) &&
              (byFlow || byCycle)) {
            jet.drive = cryo::app::JetDrive::Velocity;
            inputChanged = true;
          }
          if (ImGui::Selectable("Volumetric flow (array total)", byFlow) && !byFlow) {
            jet.drive = cryo::app::JetDrive::VolumetricFlow;
            inputChanged = true;
          }
          if (ImGui::Selectable("From cycle", byCycle,
                                fromCycleAvail.enabled ? ImGuiSelectableFlags_None
                                                       : ImGuiSelectableFlags_Disabled) &&
              !byCycle) {
            jet.drive = cryo::app::JetDrive::FromCycle;
            inputChanged = true;
          }
          // The tooltip has to reach a DISABLED item too, so it is attached with the
          // AllowWhenDisabled flag rather than the plain IsItemHovered() idiom.
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", fromCycleAvail.tooltip.c_str());
          ImGui::EndCombo();
        }
        ImGui::PopID();
        if (byFlow) {
          mutedText("Volumetric flow");
          if (auto v = plateNumberField(ui, "Jet volumetric flow", cryo::app::toCm3(jet.volumetricFlow),
                                        2, 0.0, std::nullopt, "cm³/s", false, -1.0f,
                                        "array TOTAL; per-jet exit velocity is Q/(N·π·d²/4)")) {
            jet.volumetricFlow = cryo::app::fromCm3(*v);
            inputChanged = true;
          }
        } else if (!byCycle) {
          mutedText("Nozzle velocity");
          if (auto v = plateNumberField(ui, "Jet nozzle velocity", jet.nozzleVelocity, 3, 0.0,
                                        std::nullopt, "m/s")) {
            jet.nozzleVelocity = *v;
            inputChanged = true;
          }
        }
        // The from-cycle copy rides an IN-PANEL hint as well as the combo tooltip, and it is drawn
        // whenever the entry is DISABLED — not only when the drive is already from-cycle. Twin of
        // ControlsPanel.tsx, where the `<option title>` is the unreliable surface on Windows
        // (review lens 4 §5) and this hint is the one that always renders.
        if (byCycle || !fromCycleAvail.enabled) hintText(fromCycleAvail.tooltip.c_str());
        if (auto note = cryostudio::ui::jetFromCycleDriveNote(jet.drive, poolFromCycleSource,
                                                             poolSpecResolved, st.cycleStale))
          warnText(*note);

        mutedText("Pitch");
        if (auto v = plateNumberField(ui, "Jet pitch", cryo::app::toMm(jet.pitch), 2, 0.0,
                                      std::nullopt, "mm", false, -1.0f,
                                      "centre-to-centre spacing of the square array cell")) {
          jet.pitch = cryo::app::fromMm(*v);
          inputChanged = true;
        }

        mutedText("Standoff");
        if (auto v = plateNumberField(ui, "Jet standoff", cryo::app::toMm(jet.standoff), 2, 0.0,
                                      std::nullopt, "mm", false, -1.0f,
                                      "nozzle exit to plate surface")) {
          jet.standoff = cryo::app::fromMm(*v);
          inputChanged = true;
        }

        // Target footprint (plate-local, the HeatSourceRect convention) — x/y/w/d in mm.
        mutedText("Target footprint");
        struct JetTargetField {
          const char* label;
          const char* id;
          double* value;
        };
        const JetTargetField targetFields[] = {
            {"x", "Jet target x", &jet.target.x},
            {"y", "Jet target y", &jet.target.y},
            {"w", "Jet target w", &jet.target.w},
            {"d", "Jet target d", &jet.target.d},
        };
        for (const JetTargetField& f : targetFields) {
          mutedText(f.label);
          if (auto v = plateNumberField(ui, f.id, cryo::app::toMm(*f.value), 2, std::nullopt,
                                        std::nullopt, "mm")) {
            *f.value = cryo::app::fromMm(*v);
            inputChanged = true;
          }
        }
        if (ImGui::Button("Cover the plate footprint",
                          ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
          jet.target = plateFootprintTarget(plate.meshBounds);
          inputChanged = true;
        }
        if (auto note = jetFootprintNote(jet.target, plate.meshBounds)) warnText(*note);

        // D-E12-6 escape hatch — LABELED as what it is. It bypasses the correlation entirely
        // (and every envelope test on its inputs); the cap and the floor still apply, and the
        // engine says so in its own JET_CHF_OVERRIDE / _CAPPED / _FLOORED warning.
        mutedText("Advanced");
        // E12γ (R7): the circulation ratio rides the from-cycle drive ONLY — on any other drive
        // there is no cycle flow to scale, and a stray CR is what the three design-file readers
        // call malformed. Absent is not "1.0 written down": it is the absent key, and the
        // resolver's own direct-fed floor of 1 applies.
        if (byCycle) {
          bool crOn = jet.circulationRatio.has_value();
          if (checkboxLine("jet-cr", "set the circulation ratio", crOn,
                           "Recirculating flooded systems pump more liquid past the plate than the "
                           "cycle evaporates; leave it off for a direct-fed loop")) {
            if (crOn) jet.circulationRatio = cryo::app::kJetCirculationRatioMin;
            else jet.circulationRatio.reset();
            inputChanged = true;
          }
          if (jet.circulationRatio.has_value()) {
            if (auto v = plateNumberField(ui, "Jet circulation ratio", *jet.circulationRatio, 2,
                                          cryo::app::kJetCirculationRatioMin,
                                          cryo::app::kJetCirculationRatioMax, nullptr, false,
                                          -1.0f,
                                          "liquid pumped past the plate per unit evaporated; "
                                          "outside [1, 10] the design file is refused")) {
              jet.circulationRatio = *v;
              inputChanged = true;
            }
          } else {
            hintText("Circulation ratio 1 — the direct-fed floor the resolver applies when no "
                     "ratio is authored.");
          }
        }
        bool overrideOn = jet.chfMultiplier.has_value();
        if (checkboxLine("jet-override", "override the multiplier", overrideOn,
                         "Bypass the correlation and impose a multiplier directly — the "
                         "correlation is then never evaluated")) {
          if (overrideOn) jet.chfMultiplier = 1.0;
          else jet.chfMultiplier.reset();
          inputChanged = true;
        }
        if (jet.chfMultiplier.has_value()) {
          if (auto v = plateNumberField(ui, "Jet CHF multiplier override", *jet.chfMultiplier, 3,
                                        0.0, std::nullopt, kMultiplySign, false, -1.0f,
                                        "an authored ceiling multiplier, not a correlation "
                                        "result; the cap and the floor still bind")) {
            jet.chfMultiplier = *v;
            inputChanged = true;
          }
          hintText("Override in force — the jet correlation is not evaluated.");
        }
        hintText("Raises the CHF ceiling on the topmost submerged (+z) face of each column inside "
                 "the footprint; a bore or channel floor below that surface, and every face "
                 "outside the footprint, keep the plain Zuber ceiling. Threshold check with a "
                 "jet-informed ceiling.");
      }
    }

    // ---- E7δ bath controls (mirror of ControlsPanel.tsx bath block) ----
    if (plate.wettedMode == WettedMode::Bath) {
      cryo::app::PlateChannelsUI& ch = plate.channels;

      mutedText("Bath fluid");
      hintText(ch.bathFluid);

      if (ch.bathFamily == cryo::BathFamily::NucleatePool) {
        mutedText("Pool pressure");
        if (auto v = plateNumberField(ui, "Bath pool pressure", cryo::app::toBar(ch.bathPressure), 2,
                                      0.01, 2000.0, "bar")) {
          ch.bathPressure = cryo::app::fromBar(*v);
          inputChanged = true;
        }
        hintText("Open-pot pressure; the pool boils at Tsat of this pressure.");
        if (auto note = bathPressureFloorNote(ch.bathFluid, ch.bathPressure)) warnText(*note);

        // E7ε vapor loop (D-E7-22): open (boil-off vents) vs closed (ideal condenser). nucleatePool
        // only — closed + naturalConvection is refused by the engine (BATH_LOOP_INVALID).
        mutedText("Vapor loop");
        ImGui::PushID("bath-loop");
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        const bool closed = ch.bathLoop == cryo::BathLoop::Closed;
        if (ImGui::BeginCombo("##c", closed ? "Closed — condenser returns condensate"
                                            : "Open — boil-off vents")) {
          if (ImGui::Selectable("Open — boil-off vents", !closed) && closed) {
            ch.bathLoop = cryo::BathLoop::Open;
            inputChanged = true;
          }
          if (ImGui::Selectable("Closed — condenser returns condensate", closed) && !closed) {
            ch.bathLoop = cryo::BathLoop::Closed;
            inputChanged = true;
          }
          ImGui::EndCombo();
        }
        ImGui::PopID();
        hintText(closed
                     ? "Closed loop: nothing is consumed — the boil-off is the vapor-generation rate."
                     : "Open pot: boil-off leaves the system (time-to-dry applies).");
      } else {
        mutedText("Bath temperature");
        if (auto v = plateNumberField(ui, "Bath bulk temperature", cryo::app::toC(ch.bathTemp), 1,
                                      -120.0, 40.0, "°C")) {
          ch.bathTemp = cryo::app::fromC(*v);
          inputChanged = true;
        }
        hintText("Fixed bath bulk temperature (dry-ice/IPA slurry ≈ −78.5 °C).");
      }

      mutedText("Poured amount");
      ImGui::PushID("bath-basis");
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
      const bool massBasis = ch.bathPouredBasis == "mass";
      if (ImGui::BeginCombo("##c", massBasis ? "by mass" : "by volume")) {
        if (ImGui::Selectable("by volume", !massBasis) && massBasis) {
          ch.bathPouredBasis = "volume";
          ch.bathPouredValue = defaultPouredValue(false);
          inputChanged = true;
        }
        if (ImGui::Selectable("by mass", massBasis) && !massBasis) {
          ch.bathPouredBasis = "mass";
          ch.bathPouredValue = defaultPouredValue(true);
          inputChanged = true;
        }
        ImGui::EndCombo();
      }
      ImGui::PopID();
      if (massBasis) {
        if (auto v = plateNumberField(ui, "Poured mass", cryo::app::toGs(ch.bathPouredValue), 1, 0.1,
                                      1000000.0, "g")) {
          ch.bathPouredValue = fromGs(*v);
          inputChanged = true;
        }
      } else {
        if (auto v = plateNumberField(ui, "Poured volume", cryo::app::toCm3(ch.bathPouredValue), 1,
                                      0.1, 1000000.0, "mL")) {
          ch.bathPouredValue = cryo::app::fromCm3(*v);
          inputChanged = true;
        }
      }

      if (!ch.bathSeal.has_value()) {
        warnText("No interior cavity seal set — load a pot design preset so the bath solve can "
                 "classify the enclosed cavity.");
      }
    }
  }

  // ---- Physical discretization (E16 early workflow; new designs remain legacy Uniform) ----
  const PlateDiscretizationPresentation discretization = plateDiscretizationPresentation(plate.discretization);
  mutedText("Discretization");
  if(ui.focusResolutionControls){ImGui::SetScrollHereY(.1f);ui.focusResolutionControls=false;}
  if(plate.creationMethodNotice && plate.discretization && plate.discretization->mode==cryo::DiscretizationMode::Uniform)
    hintText(*plate.creationMethodNotice);
  ImGui::PushID("plate-discretization");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::BeginCombo("##mode", discretization.label)) {
    if (ImGui::Selectable("Uniform/manual", discretization.uniformControls))
      discretizationMode = cryo::DiscretizationMode::Uniform;
    if (ImGui::Selectable("Adaptive", !discretization.uniformControls))
      discretizationMode = cryo::DiscretizationMode::Adaptive;
    ImGui::EndCombo();
  }
  if (discretization.notice) {
    // Keep policy refusals visible; explanatory capability copy is optional detail.
    if (!discretization.canSolve || discretization.uniformControls ||
        ImGui::CollapsingHeader("Capabilities and limits"))
      warnText(*discretization.notice);
    if (ImGui::Button("Use Uniform/manual")) discretizationMode = cryo::DiscretizationMode::Uniform;
    hintText("Retained manual voxel size: " + std::to_string(cryo::app::toMm(plate.voxelSize)) + " mm");
    if(plate.discretization && plate.discretization->mode==cryo::DiscretizationMode::Adaptive &&
       plate.discretization->adaptive) {
      auto& policy=*plate.discretization->adaptive;
      mutedText("Minimum cell size");
      if(auto v=plateNumberField(ui,"Minimum cell size",cryo::app::toMm(policy.minCellSize),6,
                                std::nullopt,std::nullopt,"mm")) {
        policy.minCellSize=cryo::app::fromMm(*v);inputChanged=true;
      }
      mutedText("Maximum cell size");
      if(auto v=plateNumberField(ui,"Maximum cell size",cryo::app::toMm(policy.maxCellSize),6,
                                std::nullopt,std::nullopt,"mm")) {
        policy.maxCellSize=cryo::app::fromMm(*v);inputChanged=true;
      }
      mutedText("Cell budget");
      if(auto v=plateNumberField(ui,"Cell budget",static_cast<double>(policy.maxCells),0,
                                1.0,9007199254740991.0,"cells")) {
        policy.maxCells=static_cast<int64_t>(std::round(*v));inputChanged=true;
      }
      mutedText("Refinement passes");
      if(auto v=plateNumberField(ui,"Refinement passes",static_cast<double>(policy.maxRefinementPasses),0,
                                1.0,9007199254740991.0,"passes")) {
        policy.maxRefinementPasses=static_cast<int64_t>(std::round(*v));inputChanged=true;
      }
      mutedText("Temperature tolerance");
      if(auto v=plateNumberField(ui,"Temperature tolerance",policy.temperatureTolerance,6,
                                std::nullopt,std::nullopt,"K")) {
        policy.temperatureTolerance=*v;inputChanged=true;
      }
      // E17 1D.8: the optional marking fraction shows 1 when the key is absent.
      mutedText("Marking fraction");
      if(auto v=plateNumberField(ui,"Marking fraction",policy.markingFraction.value_or(1.0),6,
                                1e-6,1.0,"")) {
        policy.markingFraction=*v;inputChanged=true;
      }
      hintText("Cells are marked for refinement above this fraction of the temperature tolerance.");
      hintText("Requested limits; realized cell sizes and thermal resolution are reported separately.");
    }
  }
  ImGui::PopID();

  // Uniform controls never act as an adaptive accuracy/budget control.
  if (discretization.uniformControls) {
  // ---- Voxel size ----
  {
    mutedText("Voxel size");
    const double voxelMm = cryo::app::toMm(plate.voxelSize);
    // Resolution is hardware/workload policy, not a UI policy. Keep this field unbounded and let
    // the engine's finite-positive validation, any authored total/solid-cell cap and (E19 no-cap)
    // the run's memory admission govern it.
    if (auto v = plateNumberField(ui, "Voxel size", voxelMm, 6, std::nullopt,
                                  std::nullopt, "mm")) {
      plate.voxelSize = cryo::app::fromMm(*v);
      inputChanged = true;
    }
    // E17 1D.9: no fixed-size slowness caution (it warned on the Waterblock template's own 0.25 mm,
    // which solves in about 2 s). The grid line and its cap note below carry the cost.
    if (!std::isfinite(voxelMm) || voxelMm <= 0.0)
      warnText("Voxel size must be greater than 0 mm.");
    if (const std::optional<double> cellEstimate =
            estimateGridCells(plate.meshBounds, plate.voxelSize)) {
      std::string note = "grid ≈ " + formatGridCells(*cellEstimate) + " cells";
      // D-V4-2/D-V4-7: the note reflects the ACTIVE caps (the design's keys; E19 no-cap: else none).
      if (const std::optional<std::string> cap = gridCellCapNote(
              *cellEstimate, plate.maxTotalCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS),
              plate.maxSolidCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS)))
        note += *cap;
      // E19 no-cap: the estimate against this machine's per-run memory budget.
      if (const std::optional<std::string> memory = gridMemoryNote(*cellEstimate, st.hostMemoryBudget))
        note += *memory;
      hintText(note);
    }

    // ---- E14 (D-E14-24): the voxel-size advisor's offer card ----
    // Every string and the whole decision come from voxelAdvisorCard (plate_panel_model.cpp,
    // ctest cryostudio::plate_panel_model); this block only draws them and reports the click.
    // It NEVER changes a value on its own — both actions are deferred to the panel epilogue so
    // they land in the same one-edit / one-markPlateInputChanged() transaction every other
    // field uses, and so a dismiss recorded on a frame that also committed a field edit keys
    // off the POST-edit revision.
    {
      const VoxelAdvisorCard& advisor = cachedVoxelAdvisorCard(ui.voxelAdvisorPresentation,
          plate, st.plateInputRevision, ui.voxelAdvisorDismissedRevision);
      if (advisor.visible) {
        warnText(advisor.question);
        hintText(advisor.detail);
        hintText(advisor.projection);
        if (advisor.limitLine.has_value()) warnText(*advisor.limitLine);
        if (advisor.capLine.has_value()) warnText(*advisor.capLine);
        ImGui::PushID("voxel-advisor");
        if (ImGui::SmallButton(advisor.applyLabel.c_str()))
          voxelAdvisorApply = advisor.applyVoxelSize;
        // Measured, wrap-aware second button (the Q6 narrow-layout gap): it drops to its own line
        // rather than clip past the 340·us column edge.
        const float dismissW = plateSmallButtonWidth(
            ImGui::CalcTextSize(advisor.dismissLabel.c_str()).x, ImGui::GetStyle().FramePadding.x);
        ImGui::SameLine();
        if (plateRowWrapBefore(ImGui::GetContentRegionAvail().x, dismissW)) ImGui::NewLine();
        if (ImGui::SmallButton(advisor.dismissLabel.c_str())) voxelAdvisorDismiss = true;
        ImGui::PopID();
      }
    }
  }

  // ---- Grid cell cap (D-V4-2) ----
  // E19 no-cap: there is no default cap. The field is drawn only for a design that carries the
  // key (a web v5 file, or a design saved with a cap), and "Remove cap" drops the key in the
  // panel's one edit transaction (inputChanged), so it is one undoable edit. No UI adds a cap.
  if (plate.maxTotalCells.has_value()) {
    mutedText("Grid cell cap");
    // The NATIVE field clamps only at the STRUCTURAL ceiling — deliberately higher than the web
    // field's 8M clamp (the recorded same-field-different-clamp divergence). Floor on commit.
    if (auto v = plateNumberField(ui, "Grid cell cap", static_cast<double>(*plate.maxTotalCells), 0, 1.0,
                                  static_cast<double>(cryo::plate::MAX_STRUCTURAL_CELLS), "")) {
      plate.maxTotalCells = static_cast<int64_t>(std::floor(*v));
      inputChanged = true;
    }
    if (ImGui::SmallButton("Remove cap##grid")) {
      plate.maxTotalCells.reset();
      inputChanged = true;
    }
    hintText("Set by this design. Runs over it are refused; remove it to run without a cap.");
  }

  // ---- Solid cell cap (D-V4-7) ----
  // E19 no-cap: as the Grid cell cap, drawn only for a design that carries the key.
  if (plate.maxSolidCells.has_value()) {
    mutedText("Solid cell cap");
    // The NATIVE field clamps only at the STRUCTURAL ceiling — deliberately higher than the web
    // field's 2M clamp (the recorded same-field-different-clamp divergence). Floor on commit.
    if (auto v = plateNumberField(ui, "Solid cell cap", static_cast<double>(*plate.maxSolidCells), 0, 1.0,
                                  static_cast<double>(cryo::plate::MAX_STRUCTURAL_CELLS), "")) {
      plate.maxSolidCells = static_cast<int64_t>(std::floor(*v));
      inputChanged = true;
    }
    if (ImGui::SmallButton("Remove cap##solid")) {
      plate.maxSolidCells.reset();
      inputChanged = true;
    }
    hintText("Set by this design. Runs over it are refused; remove it to run without a cap.");
  }

  }  // Uniform/manual resolution controls

  // ---- Conduction engine (native-only session toggle — ShellState::plateGpuEngine) ----
  // No web twin (mirror discipline retired 2026-08-04; the web engine has no GPU lane). The
  // preference applies at the next solve (submitPlateSubmission sets the worker
  // preference per submit). Both methods use their own physical operator.
  // A request without a float64-capable Vulkan device degrades to the CPU engine
  // and `engineDesc` discloses what actually ran.
  {
    mutedText("Conduction engine");
    const bool uniformBackend=discretization.uniformControls;
    ImGui::BeginDisabled(!discretization.canSolve);
    bool gpu = plateGpuEngine;
    if (checkboxLine("plate-gpu-engine", "GPU (Vulkan f64)", gpu) && discretization.canSolve) plateGpuEngine = gpu;
    if (plateGpuEngine) drawComputeDevicePicker(computeGpuId, computeDevices);
    ImGui::EndDisabled();
    if(uniformBackend) {
      if (plateGpuEngine) hintText("Applies to the next solve. GPU results are deterministic per device.");
    } else if(discretization.canSolve) {
      hintText("GPU accelerates the Adaptive linear solve. Geometry and matrix preparation run on CPU.");
      hintText("A GPU failure retries the same Adaptive problem on CPU and is reported with the result.");
    }
    mutedText("CPU solver threads");
    ImGui::BeginDisabled(!uniformBackend);
    if (auto value = plateNumberField(ui, "CPU solver threads", static_cast<double>(cpuThreads),
                                      0, 0.0, 256.0, ""); value && uniformBackend) {
      cpuThreads = static_cast<int>(std::floor(*value));
    }
    ImGui::EndDisabled();
    if(uniformBackend) {
      hintText("0 = automatic. Applies from the next Uniform solve, including CPU fallback.");
    } else if(discretization.canSolve) hintText("Uniform CPU thread preference is retained.");
    if (!engineDesc.empty()) hintText("Solver backend: " + engineDesc);
  }

  // ---- E5γ Solve for power (mirror of ControlsPanel.tsx) ----
  {
    cryo::app::SolveForUiState& sf = plate.solveFor;
    const std::vector<std::string> labels = solveForSourceLabels(plate.load);

    // Header + enable toggle on ONE wrap-aware row (the chipSameLineWrap idiom): the toggle drops
    // to a fresh line if it would clip past the panel edge at the 340·uiScale narrow width, so no
    // field is hidden behind an (absent) horizontal scrollbar.
    mutedText("Solve for power");
    {
      const ImGuiStyle& style = ImGui::GetStyle();
      // One toggle cell = [checkbox square (frame height)][SameLine gap]["enable" text], with
      // ItemInnerSpacing.x as conservative headroom — composed through the SHARED
      // plateRowCellWidth so the plate_panel_model wrap-plan test drives the same expression
      // with representative widths (γ-UI review MINOR-1; the kLoadMapFieldWidthPx precedent).
      const float toggleW =
          plateRowCellWidth(ImGui::GetFrameHeight(), style.ItemSpacing.x,
                            ImGui::CalcTextSize("enable").x, style.ItemInnerSpacing.x, 0.0f);
      ImGui::SameLine();
      if (plateRowWrapBefore(ImGui::GetContentRegionAvail().x, toggleW)) ImGui::NewLine();
      bool en = sf.enabled;
      if (checkboxLine("solvefor-enable", "enable", en)) {
        if (en) {
          // Default the designated source to the first labeled source when none is chosen (or the
          // chosen label no longer exists), so a one-click enable is immediately runnable.
          bool present = false;
          for (const std::string& l : labels)
            if (l == sf.label) { present = true; break; }
          if (!present) sf.label = labels.empty() ? std::string() : labels.front();
        }
        sf.enabled = en;
        inputChanged = true;
      }
    }
    if (sf.enabled) {
      if (auto blocker = st.platePowerSearchBlocker())
        warnText(*blocker);
      else if (st.platePowerSearchUsesCycle())
        hintText("The cycle is solved at each trial heat load. Refrigeration capacity can limit "
                 "power before the junction reaches its target.");
      else
        hintText("Plate-only power uses the supplied cooling conditions.");
      if (!labels.empty()) {
        mutedText("Designated source");
        ImGui::PushID("solvefor-src");
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (ImGui::BeginCombo("##c", sf.label.c_str())) {
          for (std::size_t i = 0; i < labels.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(labels[i].c_str(), labels[i] == sf.label) &&
                labels[i] != sf.label) {
              sf.label = labels[i];
              inputChanged = true;
            }
            ImGui::PopID();
          }
          ImGui::EndCombo();
        }
        ImGui::PopID();

        mutedText("Max junction temperature");
        if (auto v = plateNumberField(ui, "Max junction temperature",
                                      cryo::app::toC(sf.maxJunctionTemp), 1, -150.0, 500.0,
                                      "°C")) {
          sf.maxJunctionTemp = cryo::app::fromC(*v);
          inputChanged = true;
        }
      } else {
        warnText("Label a heat source to designate it as the solve-for source.");
      }
    } else {
      hintText("Find the power a heat source can dissipate within its junction-temperature limit.");
    }
  }

  endCardGroup();
  endPlateDraftDomain(ui, PlateDraftDomain::Controls);

  // E14 (D-E14-24): accepting the offer is ONE ordinary store edit — the same write the voxel
  // NumberField makes, folded into the same transaction below. Applied after every field has
  // submitted so the button's post-blur value wins over the draft it just committed.
  if (voxelAdvisorApply.has_value() && *voxelAdvisorApply != plate.voxelSize) {
    plate.voxelSize = *voxelAdvisorApply;
    inputChanged = true;
  }

  // Mode selection joins the panel's ordinary history transaction after field drafts commit.
  const bool methodChanged = discretizationMode && applyPlateDiscretizationMode(plate, *discretizationMode);
  inputChanged = methodChanged || inputChanged;

  // Reduce against the post-blur state, then publish one semantic transaction for both cards.
  const PlateControlTransition transition =
      reducePlateControlIntent(plateControlSnapshot(plate), controlIntent);
  if (transition.changed) applyPlateControlSnapshot(plate, transition.next);
  if (inputChanged || transition.changed) st.markPlateInputChanged();
  // Dismissal keys off the POST-transaction revision, so dismissing on a frame that also
  // committed an edit still hides the offer until the NEXT edit.
  if (voxelAdvisorDismiss) ui.voxelAdvisorDismissedRevision = st.plateInputRevision;
  if (transition.structureChanged || methodChanged)
    invalidatePlateDraftDomain(ui, PlateDraftDomain::Controls);
}

void drawPlateChannelsPanel(cryo::app::AppState& st, PlateLabUiState& ui) {
  beginPlateDraftDomain(ui, PlateDraftDomain::Controls);
  PlateControlIntent intent;
  const bool changed = drawChannelsCard(st, ui, intent);
  endPlateDraftDomain(ui, PlateDraftDomain::Controls);
  const auto transition = reducePlateControlIntent(plateControlSnapshot(st.plate), intent);
  if (transition.changed) applyPlateControlSnapshot(st.plate, transition.next);
  if (changed || transition.changed) st.markPlateInputChanged();
  if (transition.structureChanged) invalidatePlateDraftDomain(ui, PlateDraftDomain::Controls);
}

bool drawPlatePortPanel(cryo::app::AppState& st, PlateLabUiState& ui, PortEnd end) {
  auto& plate = st.plate;
  const bool inlet = end == PortEnd::Inlet;
  const bool offered = portToolsOffered(plate.channels.enabled, plate.wettedMode);
  const bool generated = plate.generator.has_value();
  ImGui::SeparatorText(inlet ? "Inlet port" : "Outlet port");
  if (!offered) {
    hintText("Enable internal channels to assign ports.");
    return false;
  }
  const auto& port = inlet ? plate.channels.inlet : plate.channels.outlet;
  if (generated) hintText(kPortGeneratorLockTooltip);
  if (!port) hintText(plate.mesh ? "No port assigned. Pick a face above a channel to place one."
                                  : "No port assigned. Add plate geometry to place one.");
  ImGui::BeginDisabled(generated || !plate.mesh);
  const bool place = ImGui::Button(inlet ? "Place inlet" : "Place outlet");
  ImGui::EndDisabled();

  beginPlateDraftDomain(ui, PlateDraftDomain::Controls);
  PlateControlIntent intent;
  dropStalePortFieldRejection(ui.portFieldRejection, st);
  drawPortFields(st, ui, intent, end, port, generated);
  if (ui.portFieldRejection) warnText(ui.portFieldRejection->message);
  endPlateDraftDomain(ui, PlateDraftDomain::Controls);
  const auto transition = reducePlateControlIntent(plateControlSnapshot(plate), intent);
  if (transition.changed) {
    applyPlateControlSnapshot(plate, transition.next);
    st.markPlateInputChanged();
  }
  drawPortCheckStatus(st, ui);
  return place;
}

}  // namespace cryostudio::ui
