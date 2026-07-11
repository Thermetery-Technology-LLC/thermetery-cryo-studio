// ============================================================================================
// ui/platelab/plate_panels.cpp — Geometry / Plate sim / Refrigerant channels / Results cards.
// See plate_panels.hpp for the binding contract. 1:1 ports of MeshPanel.tsx, ControlsPanel.tsx,
// ChannelsCard.tsx, ResultsPanel.tsx (src/ui/platelab/*.tsx) plus the shared plateNumberField
// (NumberField.tsx — semantics pinned in the header comment block).
//
// Card/stat-grid layout idiom, palette constants, and the disabled-tooltip
// (ImGuiHoveredFlags_AllowWhenDisabled) pattern follow ui/results_view.cpp and ui/top_bar.cpp;
// the NumberField draft-buffer + PushID discipline follows ui/builder/inspector.cpp's numRow
// (a DIFFERENT web component — NumberField.tsx commits on `text != fmtNum(value, digits)`
// computed FRESH at deactivate, not against an activation-time snapshot like NumRow).
// ============================================================================================
#include "plate_panels.hpp"

#include "../ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "cryo/app/plate_geometry.hpp"
#include "cryo/app/units.hpp"
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"        // generateSamplePlate
#include "cryo/plate/stl.hpp"           // parseSTL, scaleMesh
#include "cryo/types.hpp"

namespace cryostudio::ui {

namespace {

// index.css :root theme values (hex-verbatim — same source of truth as ui/results_view.cpp /
// ui/builder/inspector.cpp).
constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};    // --text
constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};   // --muted
constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f};  // --accent
constexpr ImVec4 kHot{0xff / 255.0f, 0x8a / 255.0f, 0x3d / 255.0f, 1.0f};     // --hot
constexpr ImVec4 kOk{0x43 / 255.0f, 0xd1 / 255.0f, 0x8a / 255.0f, 1.0f};      // --ok
constexpr ImVec4 kWarn{0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f};    // --warn
constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f};  // --danger
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);                   // --border

// pl-panel: a bordered card. Same BeginGroup/EndGroup + manual AddRect technique as
// ui/results_view.cpp's beginCardGroup/endCardGroup (ImGui child auto-sizing needs a fixed
// height up front, which variable card content doesn't have).
void beginCardGroup() { ImGui::BeginGroup(); }

void endCardGroup(ImU32 borderColor = kBorder) {
  ImGui::EndGroup();
  const ImVec2 mn = ImGui::GetItemRectMin();
  const ImVec2 mx = ImGui::GetItemRectMax();
  ImGui::GetWindowDrawList()->AddRect(mn, mx, borderColor, 6.0f * cryostudio::ui::uiScale());
}

// .pl-panel h3 / .pl-field > label: both render as small muted text (11-12px --muted in the
// web; no distinct heading font is wired here, matching the rest of this codebase).
void mutedText(const std::string& s) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(s.c_str());
  ImGui::PopStyleColor();
}

void styledWrapped(const std::string& s, ImVec4 color) {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextWrapped("%s", s.c_str());
  ImGui::PopStyleColor();
}

void hintText(const std::string& s) { styledWrapped(s, kMuted); }     // .hint
void warnText(const std::string& s) { styledWrapped(s, kWarn); }      // .warn-text
void errorText(const std::string& s) { styledWrapped(s, kDanger); }   // .error-text

// .pl-check / .vp-check: a checkbox with its label on the same line, optional tooltip on
// either the box or the label (title attribute on the wrapping <label>).
void checkboxLine(const char* imguiId, const std::string& text, bool& value,
                   const char* tooltip = nullptr) {
  ImGui::PushID(imguiId);
  ImGui::Checkbox("##cb", &value);
  bool hovered = ImGui::IsItemHovered();
  ImGui::SameLine();
  ImGui::TextUnformatted(text.c_str());
  hovered = hovered || ImGui::IsItemHovered();
  ImGui::PopID();
  if (hovered && tooltip != nullptr) ImGui::SetTooltip("%s", tooltip);
}

// .chip: a small pill badge (border + text in `color`, no fill) — non-interactive so it can
// repeat per-row in a table without ImGui id collisions (Dummy needs no id).
void chipBadge(const char* text, ImVec4 color) {
  const float us = cryostudio::ui::uiScale();
  const ImVec2 pad(8.0f * us, 2.0f * us);
  const ImVec2 textSize = ImGui::CalcTextSize(text);
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 size(textSize.x + pad.x * 2.0f, textSize.y + pad.y * 2.0f);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
  dl->AddRect(p0, ImVec2(p0.x + size.x, p0.y + size.y), col, size.y * 0.5f);
  dl->AddText(ImVec2(p0.x + pad.x, p0.y + pad.y), col, text);
  ImGui::Dummy(size);
}

// .res-grid: a 2-column (label muted left / value right-aligned) row — same idiom as
// ui/results_view.cpp's statRow. `tooltip` attaches to the label side by default (dt title=)
// or the value side when `tooltipOnValue` (dd title=).
void resRow(const std::string& label, const std::string& value, ImVec4 color = kText,
            const char* tooltip = nullptr, bool tooltipOnValue = false) {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(label.c_str());
  ImGui::PopStyleColor();
  const bool labelHovered = !tooltipOnValue && tooltip != nullptr && ImGui::IsItemHovered();
  ImGui::TableNextColumn();
  const float w = ImGui::CalcTextSize(value.c_str()).x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                        std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextUnformatted(value.c_str());
  ImGui::PopStyleColor();
  const bool valueHovered = tooltipOnValue && tooltip != nullptr && ImGui::IsItemHovered();
  if (labelHovered || valueHovered) ImGui::SetTooltip("%s", tooltip);
}

// WarningsPanel-equivalent for the plate Results card (ResultsPanel.tsx WarningList): severity
// colors verbatim from the legacy N3.2 warnings panel (main.cpp @ 2a707aa), message text with a
// bullet, code as the hover tooltip (mirrors the web's `title={w.code}`).
void warnList(const std::vector<cryo::SimWarning>& warnings) {
  for (const cryo::SimWarning& w : warnings) {
    ImVec4 col(0.70f, 0.70f, 0.72f, 1.0f);  // info
    if (w.severity == cryo::WarningSeverity::Warning) col = ImVec4(1.0f, 0.80f, 0.20f, 1.0f);
    else if (w.severity == cryo::WarningSeverity::Critical) col = ImVec4(1.0f, 0.35f, 0.30f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextWrapped("▸ %s", w.message.c_str());
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", w.code.c_str());
  }
}

// --------------------------------------------------------------------------------------------
// plateNumberField support (NumberField.tsx fmtNum + the draft-buffer map)
// --------------------------------------------------------------------------------------------

std::string fmtNum(double v, int digits) {
  if (!std::isfinite(v)) return {};
  return cryo::app::jsNumberString(cryo::app::jsRoundTo(v, digits));
}

struct PlateFieldDraft {
  char buf[64]{};
  bool editing{false};
};
std::unordered_map<ImGuiID, PlateFieldDraft>& plateFieldDrafts() {
  static std::unordered_map<ImGuiID, PlateFieldDraft> m;
  return m;
}

// --------------------------------------------------------------------------------------------
// small formatting / parsing helpers used by more than one card
// --------------------------------------------------------------------------------------------

std::string trimAscii(const std::string& s) {
  std::size_t b = 0;
  std::size_t e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

// The path's filename component (the web uses File.name; a native open-dialog gives a full
// path). Handles both path separators.
std::string filenameOf(const std::string& path) {
  const std::size_t pos = path.find_last_of("/\\");
  return pos == std::string::npos ? path : path.substr(pos + 1);
}

const char* meshUnitLabel(MeshUnit u) {
  switch (u) {
    case MeshUnit::Mm: return "mm (typical CAD export)";
    case MeshUnit::Inch: return "inch";
    case MeshUnit::M: return "m";
  }
  return "mm (typical CAD export)";
}

double meshUnitFactor(MeshUnit u) {
  switch (u) {
    case MeshUnit::Mm: return 0.001;
    case MeshUnit::Inch: return 0.0254;
    case MeshUnit::M: return 1.0;
  }
  return 1.0;
}

// MeshPanel.tsx "Load face" <select> option labels (pinned, E4/P1). Combo order matches the
// LoadFace declaration order (-z, +z, -x, +x, -y, +y).
const char* loadFaceComboLabel(cryo::app::LoadFace f) {
  switch (f) {
    case cryo::app::LoadFace::NegZ: return "-z — bottom, as authored";
    case cryo::app::LoadFace::PosZ: return "+z — top";
    case cryo::app::LoadFace::NegX: return "-x";
    case cryo::app::LoadFace::PosX: return "+x";
    case cryo::app::LoadFace::NegY: return "-y";
    case cryo::app::LoadFace::PosY: return "+y";
  }
  return "-z — bottom, as authored";
}

bool isDefaultMeshImport(const cryo::app::MeshImportSettings& m) {
  return m.loadFace == cryo::app::LoadFace::NegZ && !m.center && m.hiddenBodies.empty();
}

// "Saved import settings (face {face}{, centered}{, N hidden bodies}) will apply when you
// re-import the STL." (pinned, E4/P1) — shown when a design's meshImport is non-default but
// its STL hasn't been re-imported into this session yet (rawImport null).
std::string meshImportHint(const cryo::app::MeshImportSettings& m) {
  std::string s = "Saved import settings (face ";
  s += cryo::app::toString(m.loadFace);
  if (m.center) s += ", centered";
  if (!m.hiddenBodies.empty()) {
    s += ", " + std::to_string(m.hiddenBodies.size()) + " hidden bodies";
  }
  s += ") will apply when you re-import the STL.";
  return s;
}

// ControlsPanel.tsx fmtCells.
std::string fmtCells(double n) {
  if (n >= 1e6) return cryo::app::fmt(n / 1e6, 2) + " M";
  if (n >= 1e3) return cryo::app::fmt(n / 1e3, 0) + " k";
  return cryo::app::fmt(n, 0);
}

// ChannelsCard.tsx local fromGs (units.ts is SI->display only).
double fromGs(double gs) { return gs / 1e3; }

// E4/P3 M2: will beginRunPlate actually attach the level-from-charge inverse? TRUE iff the
// solved loops[0] carries its M10 charge inventory AND the compressor OF THAT LOOP (node
// id == loop id — compile pins loop.id = comp.id) carries a commanded charge > 0. Mirrors
// the web gate `effectiveFloodedSpec()?.chargeInverse` EXACTLY — both Gate-P3 adversarial
// findings live here: the old first-node rule cross-wired cascade circuits, and omitting
// the loop.charge condition greyed the field out while the solve ignored the charge.
bool chargeInverseArmed(const cryo::app::AppState& st) {
  if (!(st.cycleResult && st.cycleResult->ok && !st.cycleResult->loops.empty())) return false;
  const cryo::LoopResult& loop = st.cycleResult->loops[0];
  if (!loop.charge.has_value()) return false;
  for (const cryo::app::PartNode& n : st.nodes) {
    if (n.id == loop.loopId && cryo::app::kindOf(n.data) == cryo::app::PartKind::Compressor) {
      const auto& c = std::get<cryo::app::CompressorData>(n.data);
      return c.refrigerantCharge.has_value() && *c.refrigerantCharge > 0.0;
    }
  }
  return false;
}

// ControlsPanel.tsx MatKind derivation (verbatim: name AND k both match).
enum class MatKind { Copper, Aluminum, Custom };
MatKind deriveMatKind(const cryo::PlateMaterial& m) {
  if (m.name == "Copper" && m.k == 390.0) return MatKind::Copper;
  if (m.name == "Aluminum 6061" && m.k == 167.0) return MatKind::Aluminum;
  return MatKind::Custom;
}

// ChannelsCard.tsx portReadout.
std::string portReadout(const std::optional<cryo::PortRegion>& r) {
  if (!r.has_value()) return "not set";
  if (std::holds_alternative<cryo::PortBox>(*r)) {
    const cryo::PortBox& b = std::get<cryo::PortBox>(*r);
    return "box (" + cryo::app::fmtMm(b.min[0], 1) + ", " + cryo::app::fmtMm(b.min[1], 1) + ", " +
           cryo::app::fmtMm(b.min[2], 1) + ") → (" + cryo::app::fmtMm(b.max[0], 1) + ", " +
           cryo::app::fmtMm(b.max[1], 1) + ", " + cryo::app::fmtMm(b.max[2], 1) + ")";
  }
  const cryo::PortSphere& s = std::get<cryo::PortSphere>(*r);
  return "sphere r " + cryo::app::fmtMm(s.radius, 1) + " @ (" + cryo::app::fmtMm(s.center[0], 1) +
         ", " + cryo::app::fmtMm(s.center[1], 1) + ", " + cryo::app::fmtMm(s.center[2], 1) + ")";
}

// --------------------------------------------------------------------------------------------
// MeshPanel.tsx actions (Import STL… / Use sample plate)
// --------------------------------------------------------------------------------------------

void importStlFile(cryo::app::AppState& st, PlateLabUiState& ui, const std::string& path) {
  const std::string fileName = filenameOf(path);
  ui.geoError = std::nullopt;
  try {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open file");
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                      std::istreambuf_iterator<char>());
    cryo::TriangleMesh mesh = cryo::plate::parseSTL(bytes);
    if (mesh.positions.empty()) throw std::runtime_error("the file contains no triangles");
    const double factor = meshUnitFactor(ui.stlUnit);
    if (factor != 1.0) mesh = cryo::plate::scaleMesh(mesh, factor);
    // E4/P1: route through the import pipeline (rotate/split/hide/center) instead of the raw
    // setPlateMesh — importPlateMesh keeps a matching saved meshImport (expectedMeshName /
    // current meshName) and derives rawImport/bodies for the Geometry card's body list.
    st.importPlateMesh(std::make_shared<const cryo::TriangleMesh>(std::move(mesh)), fileName);
  } catch (const std::exception& e) {
    ui.geoError = "Couldn't read \"" + fileName + "\" as STL — " + e.what();
  }
}

void useSamplePlate(cryo::app::AppState& st, PlateLabUiState& ui) {
  ui.geoError = std::nullopt;
  try {
    cryo::TriangleMesh mesh = cryo::plate::generateSamplePlate();
    st.setPlateMesh(std::make_shared<const cryo::TriangleMesh>(std::move(mesh)),
                     std::string(cryo::plate::kSampleMeshName));
  } catch (const std::exception& e) {
    ui.geoError = std::string("Sample plate unavailable — ") + e.what();
  }
}

// --------------------------------------------------------------------------------------------
// ChannelsCard.tsx — drawn as the "Refrigerant channels" sibling card of drawPlateSimPanel.
// --------------------------------------------------------------------------------------------

void drawChannelsCard(cryo::app::AppState& st, PlateLabUiState&) {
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
  const bool isFlooded = st.plate.wettedMode == WettedMode::FloodedPool;

  beginCardGroup();
  mutedText("Refrigerant channels");
  if (!isFlooded) {
    ImGui::SameLine();
    checkboxLine("ch-enable", "enable", channels.enabled,
                 "Run a per-channel two-phase march instead of the uniform coolant BC");
  }

  if (!isFlooded && !hasMesh) {
    hintText("Load a mesh to designate ports and run the per-channel march.");
  }

  if (isFlooded) {
    // ---- Pool source ----
    mutedText("Pool source");
    ImGui::PushID("ch-source");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##c", channels.source == ChannelsSource::FromCycle ? "From cycle"
                                                                                : "Manual")) {
      if (ImGui::Selectable("From cycle", channels.source == ChannelsSource::FromCycle)) {
        channels.source = ChannelsSource::FromCycle;
      }
      if (ImGui::Selectable("Manual", channels.source == ChannelsSource::Manual)) {
        channels.source = ChannelsSource::Manual;
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    if (channels.source == ChannelsSource::FromCycle && !hasCycle) {
      hintText("No cycle result yet — run the cycle in Builder, or switch to Manual.");
    }

    if (channels.source == ChannelsSource::Manual) {
      // ---- Refrigerant (free text) ----
      mutedText("Refrigerant");
      {
        static char buf[64] = "";
        static bool editing = false;
        if (!editing) {
          std::snprintf(buf, sizeof(buf), "%s", channels.refrigerantManual.value_or("").c_str());
        }
        ImGui::PushID("ch-refrig");
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (ImGui::InputTextWithHint("##t", "from graph", buf, sizeof(buf))) {
          const std::string trimmed = trimAscii(std::string(buf));
          channels.refrigerantManual = trimmed.empty() ? std::nullopt
                                                        : std::optional<std::string>(trimmed);
        }
        editing = ImGui::IsItemActive();
        ImGui::PopID();
      }

      // ---- Inlet pressure ----
      mutedText("Inlet pressure");
      if (auto v = plateNumberField("Manual inlet pressure",
                                    cryo::app::toBar(channels.inletPressureManual), 2, 0.1,
                                    2000.0, "bar")) {
        channels.inletPressureManual = cryo::app::fromBar(*v);
      }
    }

    hintText("Sets the pool state for the flooded solve — the per-channel march never runs in "
             "flooded pool mode.");
  } else if (channels.enabled) {
    // ---- Inlet state source ----
    mutedText("Inlet state source");
    ImGui::PushID("ch-source");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##c", channels.source == ChannelsSource::FromCycle ? "From cycle"
                                                                                : "Manual")) {
      if (ImGui::Selectable("From cycle", channels.source == ChannelsSource::FromCycle)) {
        channels.source = ChannelsSource::FromCycle;
      }
      if (ImGui::Selectable("Manual", channels.source == ChannelsSource::Manual)) {
        channels.source = ChannelsSource::Manual;
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    if (channels.source == ChannelsSource::FromCycle && !hasCycle) {
      hintText("No cycle result yet — run the cycle in Builder, or switch to Manual.");
    }

    if (channels.source == ChannelsSource::Manual) {
      // ---- Refrigerant (free text) ----
      mutedText("Refrigerant");
      {
        static char buf[64] = "";
        static bool editing = false;
        if (!editing) {
          std::snprintf(buf, sizeof(buf), "%s", channels.refrigerantManual.value_or("").c_str());
        }
        ImGui::PushID("ch-refrig");
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (ImGui::InputTextWithHint("##t", "from graph", buf, sizeof(buf))) {
          const std::string trimmed = trimAscii(std::string(buf));
          channels.refrigerantManual = trimmed.empty() ? std::nullopt
                                                        : std::optional<std::string>(trimmed);
        }
        editing = ImGui::IsItemActive();
        ImGui::PopID();
      }

      // ---- Mass flow ṁ ----
      mutedText("Mass flow ṁ");
      if (auto v = plateNumberField("Manual refrigerant mass flow",
                                    cryo::app::toGs(channels.mdotManual), 2, 0.01, 100000.0,
                                    "g/s")) {
        channels.mdotManual = fromGs(*v);
      }

      // ---- Inlet pressure ----
      mutedText("Inlet pressure");
      if (auto v = plateNumberField("Manual inlet pressure",
                                    cryo::app::toBar(channels.inletPressureManual), 2, 0.1,
                                    2000.0, "bar")) {
        channels.inletPressureManual = cryo::app::fromBar(*v);
      }

      // ---- Inlet quality ----
      mutedText("Inlet quality");
      if (auto v = plateNumberField("Manual inlet vapor quality", channels.inletQualityManual, 2,
                                    0.0, 1.0, nullptr)) {
        channels.inletQualityManual = *v;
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
        channels.correlation = BoilingCorrelation::GungorWinterton;
      }
      if (ImGui::Selectable("Kandlikar (cross-check)",
                            channels.correlation == BoilingCorrelation::Kandlikar)) {
        channels.correlation = BoilingCorrelation::Kandlikar;
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();

    // ---- Port regions ----
    mutedText("Port regions");
    mutedText("inlet");
    ImGui::SameLine();
    ImGui::TextWrapped("%s", portReadout(channels.inlet).c_str());
    mutedText("outlet");
    ImGui::SameLine();
    ImGui::TextWrapped("%s", portReadout(channels.outlet).c_str());

    const float btnW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (!hasMesh) ImGui::BeginDisabled();
    if (ImGui::Button("Auto-propose ports", ImVec2(btnW, 0.0f))) {
      if (st.plate.meshBounds.has_value()) {
        if (auto ports = cryo::app::proposePorts((*st.plate.meshBounds)[0],
                                                  (*st.plate.meshBounds)[1])) {
          channels.inlet = ports->inlet;
          channels.outlet = ports->outlet;
        }
      }
    }
    // AllowWhenDisabled: the web keeps the title tooltip while disabled (N5.2 precedent).
    if (!hasMesh && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("Load a mesh first");
    }
    if (!hasMesh) ImGui::EndDisabled();
    ImGui::SameLine();
    const bool clearDisabled = !channels.inlet.has_value() && !channels.outlet.has_value();
    if (clearDisabled) ImGui::BeginDisabled();
    if (ImGui::Button("Clear", ImVec2(btnW, 0.0f))) {
      channels.inlet = std::nullopt;
      channels.outlet = std::nullopt;
    }
    if (clearDisabled) ImGui::EndDisabled();

    hintText("Auto-propose bands the two ends of the plate's longest horizontal axis.");
    if (hasMesh && (!channels.inlet.has_value() || !channels.outlet.has_value())) {
      warnText("Both ports must be set before the per-channel march runs.");
    }
  }

  endCardGroup();
}

// --------------------------------------------------------------------------------------------
// ResultsPanel.tsx ChannelsResults — the E1 per-channel block inside drawPlateResultsPanel.
// --------------------------------------------------------------------------------------------

void drawChannelsResults(cryo::app::AppState& st, PlateLabUiState& ui,
                         const cryo::PlateChannelsResult& channels) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  mutedText("Refrigerant channels");

  const cryo::LoopResult* loop = nullptr;
  if (st.cycleResult && st.cycleResult->ok && !st.cycleResult->loops.empty()) {
    loop = &st.cycleResult->loops[0];
  }
  const std::optional<double> loopQevap = loop ? std::optional<double>(loop->Qevap) : std::nullopt;

  if (ImGui::BeginTable("##res-ch-main", 2, ImGuiTableFlags_SizingStretchProp)) {
    resRow("Plate duty", cryo::app::fmtQ(channels.duty));
    if (loopQevap.has_value()) {
      const bool warn = *loopQevap > 0.0 &&
                        std::abs(channels.duty - *loopQevap) / *loopQevap > 0.05;
      const std::string val =
          "plate " + cryo::app::fmtQ(channels.duty) + " vs loop " + cryo::app::fmtQ(*loopQevap);
      resRow("vs loop Q_evap", val, warn ? kWarn : kText,
             "Plate-computed refrigerant duty vs the cycle's evaporator load", true);
    }
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextUnformatted("Convergence");
    ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    if (channels.converged) chipBadge("converged", kOk);
    else chipBadge("not converged", kWarn);

    resRow("Total ΔP", cryo::app::fmtDeltaP(channels.totalDP));
    resRow("Mixed exit SH", cryo::app::fmtK(channels.mixedExitSuperheat));
    ImGui::EndTable();
  }

  // TXV-setpoint discrepancy readout (first txv node; never written back).
  const cryo::app::TxvData* txv = nullptr;
  for (const cryo::app::PartNode& n : st.nodes) {
    if (cryo::app::kindOf(n.data) == cryo::app::PartKind::Txv) {
      txv = &std::get<cryo::app::TxvData>(n.data);
      break;
    }
  }
  if (txv != nullptr) {
    const double off = channels.mixedExitSuperheat - txv->superheat;
    const std::string line = "exit SH vs TXV setpoint: " +
                             cryo::app::fmtK(channels.mixedExitSuperheat) + " vs " +
                             cryo::app::fmtK(txv->superheat) + " (" + cryo::app::fmtK(off) +
                             " off)";
    hintText(line);
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip(
          "Discrepancy against the TXV setpoint — a readout only; never written back to the "
          "valve.");
    }
  }

  // ---- Per-channel table (7 columns, verbatim headers) ----
  if (ImGui::BeginTable("##res-ch-table", 7,
                        ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("id", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("ṁ (g/s)", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("ΔP (kPa)", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("exit", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("dryout", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("h̄", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("charge (g)", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();

    for (const cryo::ChannelResult& c : channels.channels) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::Text("%d", c.id);
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmt(cryo::app::toGs(c.mdot), 2).c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmt(c.dP / 1e3, 1).c_str());
      ImGui::TableNextColumn();
      if (c.exitQuality.has_value()) {
        ImGui::TextUnformatted(("x " + cryo::app::fmt(*c.exitQuality, 2)).c_str());
      } else {
        ImGui::TextUnformatted(("SH " + cryo::app::fmt(c.exitSuperheat, 1) + " K").c_str());
      }
      ImGui::TableNextColumn();
      {
        const std::string marginTip = "dryout margin " + cryo::app::fmt(c.dryoutMarginK, 1) + " K";
        if (c.dryout) chipBadge("dryout", kWarn);
        else ImGui::TextUnformatted("—");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", marginTip.c_str());
      }
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmt(c.hMean, 0).c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmt(c.charge * 1e3, 3).c_str());
    }
    ImGui::EndTable();
  }

  // Accuracy chip — verbatim hyphen/en-dash mix from the web.
  hintText("boiling h: Gungor-Winterton ±20–25% class");
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Gungor–Winterton boiling-h correlation accuracy class");
  }

  ImGui::Dummy(ImVec2(0.0f, 6.0f * cryostudio::ui::uiScale()));
  if (ImGui::Button("Apply duty + ΔP to loop", ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
    ui.applyStatus = st.applyPlateToLoop();
  }
  if (ui.applyStatus.has_value()) {
    const cryo::app::AppState::ApplyResult& r = *ui.applyStatus;
    const std::string text =
        r.ok ? "Applied duty + ΔP to the cold-plate node — re-run the cycle to see the effect."
             : (r.reason.empty() ? "Could not apply to the loop." : r.reason);
    styledWrapped(text, r.ok ? kOk : kDanger);
  }
}

// --------------------------------------------------------------------------------------------
// ResultsPanel.tsx FloodedResults (E4/P3 M2) — level-from-charge readouts, present IFF the
// input carried flooded.chargeInverse (the M1 user-set-level solve never populates this).
// --------------------------------------------------------------------------------------------

void drawFloodedResults(const cryo::FloodedChargeResult& flooded) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  mutedText("Flooded level (from charge)");
  if (ImGui::BeginTable("##res-flooded", 2, ImGuiTableFlags_SizingStretchProp)) {
    resRow("Liquid level", cryo::app::fmt(flooded.levelFraction * 100.0, 1) + " %");
    resRow("Swell", cryo::app::fmt(flooded.swellFraction * 100.0, 1) + " %");
    resRow("Liquid mass", cryo::app::fmt(flooded.liquidMassKg * 1e3, 1) + " g");
    resRow("CHF ratio", cryo::app::fmt(flooded.chfRatio * 100.0, 1) + " %");
    ImGui::EndTable();
  }
  if (!flooded.converged) hintText("level did not converge");
}

}  // namespace

// ==============================================================================================
// plateNumberField (NumberField.tsx; full semantics in plate_panels.hpp)
// ==============================================================================================

std::optional<double> plateNumberField(const char* label, double value, int digits,
                                       std::optional<double> min, std::optional<double> max,
                                       const char* suffix, bool disabled, float inputWidthPx) {
  ImGui::PushID(label);
  const ImGuiID id = ImGui::GetID("##v");
  PlateFieldDraft& fb = plateFieldDrafts()[id];

  // While NOT active, the text re-syncs to fmtNum(value, digits) every frame.
  if (!fb.editing) {
    const std::string storeText = fmtNum(value, digits);
    std::snprintf(fb.buf, sizeof(fb.buf), "%s", storeText.c_str());
  }

  const bool haveSuffix = suffix != nullptr && suffix[0] != '\0';
  const float suffixW = haveSuffix ? ImGui::CalcTextSize(suffix).x : 0.0f;
  // Fixed widths are CSS-px mirrors — scale by the session UI scale so web parity holds under
  // the Windows display scaler (the browser scales its px by devicePixelRatio for free).
  const float us = cryostudio::ui::uiScale();
  const float gap = haveSuffix ? 6.0f * us : 0.0f;
  float inputW = inputWidthPx >= 0.0f ? inputWidthPx * us
                                      : ImGui::GetContentRegionAvail().x - suffixW - gap;
  if (inputW < 24.0f * us) inputW = 24.0f * us;
  ImGui::SetNextItemWidth(inputW);

  if (disabled) ImGui::BeginDisabled();
  ImGui::InputText("##v", fb.buf, sizeof(fb.buf), ImGuiInputTextFlags_CharsScientific);
  const bool activated = ImGui::IsItemActivated();
  const bool deactivated = ImGui::IsItemDeactivated();
  if (disabled) ImGui::EndDisabled();

  if (activated) fb.editing = true;

  // Commit ONLY when the text differs from fmtNum(value, digits) computed AT DEACTIVATE (not a
  // snapshot from activation — an external value change while focused is picked up here, same
  // as the web's `e.currentTarget.value !== fmtNum(value, digits)` check at blur time).
  std::optional<double> committed;
  if (deactivated) {
    fb.editing = false;
    const std::string cur = fb.buf;
    if (cur != fmtNum(value, digits)) {
      const char* s = cur.c_str();
      char* endp = nullptr;
      const double d = std::strtod(s, &endp);
      if (endp != s && std::isfinite(d)) {  // parseFloat prefix-parse; non-finite -> no commit
        double v = d;
        if (min.has_value()) v = std::max(*min, v);
        if (max.has_value()) v = std::min(*max, v);
        committed = v;
      }
    }
  }

  if (haveSuffix) {
    ImGui::SameLine(0.0f, gap);
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextUnformatted(suffix);
    ImGui::PopStyleColor();
  }

  ImGui::PopID();
  return committed;
}

// ==============================================================================================
// drawGeometryPanel (MeshPanel.tsx)
// ==============================================================================================

void drawGeometryPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions, bool& persistCamera) {
  beginCardGroup();
  mutedText("Geometry");

  mutedText("STL units");
  ImGui::PushID("stl-unit");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::BeginCombo("##c", meshUnitLabel(ui.stlUnit))) {
    if (ImGui::Selectable("mm (typical CAD export)", ui.stlUnit == MeshUnit::Mm)) {
      ui.stlUnit = MeshUnit::Mm;
    }
    if (ImGui::Selectable("inch", ui.stlUnit == MeshUnit::Inch)) ui.stlUnit = MeshUnit::Inch;
    if (ImGui::Selectable("m", ui.stlUnit == MeshUnit::M)) ui.stlUnit = MeshUnit::M;
    ImGui::EndCombo();
  }
  ImGui::PopID();

  const float btnW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
  // Deviation (4): the native dialog + parseSTL are synchronous — no "Reading…" busy state.
  if (ImGui::Button("Import STL…", ImVec2(btnW, 0.0f))) {
    if (const std::optional<std::string> path = actions.openStlDialog()) {
      importStlFile(st, ui, *path);
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Use sample plate", ImVec2(btnW, 0.0f))) {
    useSamplePlate(st, ui);
  }

  // E4/P1: load-face / center / body-visibility controls (MeshPanel.tsx additions). Disabled
  // (but visible — feature discoverable) when there's nothing to transform yet: no import has
  // landed in this session AND the saved settings are still identity defaults.
  {
    const bool geoDisabled = !st.plate.rawImport && isDefaultMeshImport(st.plate.meshImport);
    if (geoDisabled) ImGui::BeginDisabled();

    mutedText("Load face");
    ImGui::PushID("load-face");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##c", loadFaceComboLabel(st.plate.meshImport.loadFace))) {
      for (cryo::app::LoadFace f : {cryo::app::LoadFace::NegZ, cryo::app::LoadFace::PosZ,
                                    cryo::app::LoadFace::NegX, cryo::app::LoadFace::PosX,
                                    cryo::app::LoadFace::NegY, cryo::app::LoadFace::PosY}) {
        if (ImGui::Selectable(loadFaceComboLabel(f), st.plate.meshImport.loadFace == f)) {
          cryo::app::MeshImportSettings next = st.plate.meshImport;
          next.loadFace = f;
          st.setMeshImport(next);
        }
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip(
          "Which face of the part carries the heat load — the import is rotated so that face "
          "becomes the base (z-min).");
    }
    ImGui::PopID();

    bool center = st.plate.meshImport.center;
    checkboxLine("center-on-origin", "Center on origin", center,
                 "Translate so the visible bounding box is centered in x/y with its base at "
                 "z = 0.");
    if (center != st.plate.meshImport.center) {
      cryo::app::MeshImportSettings next = st.plate.meshImport;
      next.center = center;
      st.setMeshImport(next);
    }

    if (st.plate.bodies.size() > 1) {
      ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
      mutedText("Bodies");
      // Applied AFTER the table: setMeshImport re-derives and REPLACES st.plate.bodies and
      // meshImport, so mutating mid-loop would dangle `body`/`hidden` (and the tri/bounds
      // readouts below them) on the click frame.
      std::optional<cryo::app::MeshImportSettings> pendingImport;
      if (ImGui::BeginTable("##bodies", 4, ImGuiTableFlags_SizingStretchProp)) {
        for (std::size_t i = 0; i < st.plate.bodies.size(); i++) {
          const cryo::TriangleMesh& body = st.plate.bodies[i];
          const std::vector<int>& hidden = st.plate.meshImport.hiddenBodies;
          const bool isHidden =
              std::find(hidden.begin(), hidden.end(), static_cast<int>(i)) != hidden.end();

          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::PushID(static_cast<int>(i));
          bool visible = !isHidden;
          if (ImGui::Checkbox("##vis", &visible)) {
            cryo::app::MeshImportSettings next = st.plate.meshImport;
            std::vector<int>& hb = next.hiddenBodies;
            if (visible) {
              hb.erase(std::remove(hb.begin(), hb.end(), static_cast<int>(i)), hb.end());
            } else if (std::find(hb.begin(), hb.end(), static_cast<int>(i)) == hb.end()) {
              hb.push_back(static_cast<int>(i));
            }
            pendingImport = std::move(next);
          }
          ImGui::PopID();

          ImGui::TableNextColumn();
          ImGui::TextUnformatted(("Body " + std::to_string(i + 1)).c_str());

          ImGui::TableNextColumn();
          ImGui::TextUnformatted(
              cryo::app::fmt(static_cast<double>(body.positions.size() / 9), 0).c_str());

          ImGui::TableNextColumn();
          const cryo::plate::MeshBounds bb = cryo::plate::meshBounds(body);
          const double dx = bb.max[0] - bb.min[0];
          const double dy = bb.max[1] - bb.min[1];
          const double dz = bb.max[2] - bb.min[2];
          ImGui::TextUnformatted((cryo::app::fmtMm(dx) + " × " + cryo::app::fmtMm(dy) + " × " +
                                  cryo::app::fmtMm(dz))
                                     .c_str());
        }
        ImGui::EndTable();
      }
      if (pendingImport.has_value()) st.setMeshImport(*pendingImport);
    }

    if (geoDisabled) ImGui::EndDisabled();
  }

  if (ui.geoError.has_value()) errorText(*ui.geoError);

  if (st.plate.meshName.has_value() && st.plate.meshBounds.has_value()) {
    const auto& b = *st.plate.meshBounds;
    const double dx = b[1][0] - b[0][0];
    const double dy = b[1][1] - b[0][1];
    const double dz = b[1][2] - b[0][2];
    if (ImGui::BeginTable("##meshinfo", 2, ImGuiTableFlags_SizingStretchProp)) {
      resRow("File", *st.plate.meshName, kText, st.plate.meshName->c_str(), true);
      resRow("Triangles", cryo::app::fmt(static_cast<double>(st.plate.meshTriangles), 0));
      resRow("Bounding box", cryo::app::fmtMm(dx) + " × " + cryo::app::fmtMm(dy) + " × " +
                                 cryo::app::fmtMm(dz));
      ImGui::EndTable();
    }
  } else {
    hintText("No mesh loaded. Import an STL (base at z-min carries the heat load).");
  }

  if (st.plate.expectedMeshName.has_value()) {
    hintText("Design was saved with mesh: “" + *st.plate.expectedMeshName +
             "” — re-import it to match the saved setup.");
  }

  // E4/P1: a design loaded non-default meshImport settings but its STL hasn't landed in this
  // session yet (rawImport null) — the settings are stashed and will apply on re-import.
  if (!st.plate.rawImport && !isDefaultMeshImport(st.plate.meshImport)) {
    hintText(meshImportHint(st.plate.meshImport));
  }

  ImGui::Dummy(ImVec2(0.0f, 6.0f * cryostudio::ui::uiScale()));
  checkboxLine("persist-camera", "Remember camera view", persistCamera,
               "Keep the 3D camera angle when switching tabs, in both the plate lab and the "
               "workshop, instead of re-framing to the default view.");

  endCardGroup();
  ImGui::Dummy(ImVec2(0.0f, 10.0f * cryostudio::ui::uiScale()));
}

// ==============================================================================================
// drawPlateSimPanel (ControlsPanel.tsx then ChannelsCard.tsx)
// ==============================================================================================

void drawPlateSimPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions) {
  using cryo::app::TcoolantMode;
  using cryo::WettedMode;
  cryo::app::PlateLabState& plate = st.plate;

  beginCardGroup();
  mutedText("Plate sim");

  // ---- Material ----
  const MatKind matKind = deriveMatKind(plate.material);
  {
    mutedText("Material");
    ImGui::PushID("material");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const char* preview = matKind == MatKind::Copper   ? "Copper — k = 390 W/(m·K)"
                          : matKind == MatKind::Aluminum ? "Aluminum 6061 — k = 167 W/(m·K)"
                                                         : "Custom…";
    if (ImGui::BeginCombo("##c", preview)) {
      if (ImGui::Selectable("Copper — k = 390 W/(m·K)", matKind == MatKind::Copper)) {
        plate.material = cryo::PlateMaterial{"Copper", 390};
      }
      if (ImGui::Selectable("Aluminum 6061 — k = 167 W/(m·K)", matKind == MatKind::Aluminum)) {
        plate.material = cryo::PlateMaterial{"Aluminum 6061", 167};
      }
      if (ImGui::Selectable("Custom…", matKind == MatKind::Custom)) {
        plate.material = cryo::PlateMaterial{"Custom", plate.material.k};
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    if (matKind == MatKind::Custom) {
      if (auto v = plateNumberField("Custom thermal conductivity", plate.material.k, 1, 0.1,
                                    3000.0, "W/(m·K)")) {
        plate.material = cryo::PlateMaterial{"Custom", *v};
      }
    }
  }

  // ---- Coolant HTC h ----
  mutedText("Coolant HTC h");
  {
    const bool coolantHDisabled = plate.wettedMode == WettedMode::FloodedPool;
    if (coolantHDisabled) ImGui::BeginDisabled();
    if (auto v = plateNumberField("Coolant HTC h", plate.hCoolant, 0, 10.0, 200000.0,
                                  "W/(m²·K)")) {
      plate.hCoolant = *v;
    }
    if (coolantHDisabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("unused in flooded pool — the pool boils at Tsat of the pool pressure");
    }
    if (coolantHDisabled) ImGui::EndDisabled();
  }
  hintText("two-phase evap: 2000–15000");

  // ---- Coolant temperature ----
  mutedText("Coolant temperature");
  const bool hasCycleTe = st.cycleResult && st.cycleResult->ok && !st.cycleResult->loops.empty();
  const double effT = st.effectiveTcoolant();
  ImGui::PushID("tcool-fromcycle");
  if (ImGui::RadioButton("##r", plate.tcoolantMode == TcoolantMode::FromCycle)) {
    plate.tcoolantMode = TcoolantMode::FromCycle;
  }
  ImGui::SameLine();
  ImGui::TextUnformatted("from cycle result");
  if (plate.tcoolantMode == TcoolantMode::FromCycle) {
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    ImGui::TextUnformatted(cryo::app::fmtT(effT).c_str());
    ImGui::PopStyleColor();
  }
  ImGui::PopID();
  if (plate.tcoolantMode == TcoolantMode::FromCycle && !hasCycleTe) {
    hintText(
        "No cycle result yet — run the cycle in Builder, or the manual value below is used as "
        "fallback.");
  }
  if (plate.tcoolantMode == TcoolantMode::FromCycle && hasCycleTe && st.cycleStale) {
    hintText(
        "Design changed since the last cycle solve — this temperature is stale; re-run the "
        "cycle in Builder.");
  }
  ImGui::PushID("tcool-manual");
  if (ImGui::RadioButton("##r", plate.tcoolantMode == TcoolantMode::Manual)) {
    plate.tcoolantMode = TcoolantMode::Manual;
  }
  ImGui::SameLine();
  ImGui::TextUnformatted("manual");
  ImGui::PopID();
  {
    const bool tFloodedDisabled = plate.wettedMode == WettedMode::FloodedPool;
    const bool tDisabled = plate.tcoolantMode != TcoolantMode::Manual || tFloodedDisabled;
    if (auto v = plateNumberField("Manual coolant temperature", cryo::app::toC(plate.tcoolantManual),
                                  1, -150.0, 150.0, "°C", tDisabled)) {
      plate.tcoolantManual = cryo::app::fromC(*v);
    }
    if (tFloodedDisabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("unused in flooded pool — the pool boils at Tsat of the pool pressure");
    }
  }

  // ---- Wetted surfaces ----
  {
    mutedText("Wetted surfaces");
    ImGui::PushID("wetted");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const char* preview = "Internal channels";
    switch (plate.wettedMode) {
      case WettedMode::InternalChannels: preview = "Internal channels"; break;
      case WettedMode::AllExceptBase: preview = "All except base"; break;
      case WettedMode::FloodedPool: preview = "Flooded pool"; break;
    }
    if (ImGui::BeginCombo("##c", preview)) {
      if (ImGui::Selectable("Internal channels", plate.wettedMode == WettedMode::InternalChannels)) {
        plate.wettedMode = WettedMode::InternalChannels;
      }
      if (ImGui::Selectable("All except base", plate.wettedMode == WettedMode::AllExceptBase)) {
        plate.wettedMode = WettedMode::AllExceptBase;
      }
      if (ImGui::Selectable("Flooded pool", plate.wettedMode == WettedMode::FloodedPool)) {
        plate.wettedMode = WettedMode::FloodedPool;
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    switch (plate.wettedMode) {
      case WettedMode::InternalChannels:
        hintText("Sealed internal voids (not connected to the outside) act as coolant channels.");
        break;
      case WettedMode::AllExceptBase:
        hintText("Every exterior face except the bottom is wetted — plate flooded in a sealed "
                 "housing.");
        break;
      case WettedMode::FloodedPool:
        hintText("Flooded pool-boiling evaporator: pool-boiling below the liquid level, vapor "
                 "space above.");
        break;
    }

    if (plate.wettedMode == WettedMode::FloodedPool) {
      mutedText("Liquid level");
      // E4/P3 M2: level from charge — a commanded compressor charge (fromCycle source, solved
      // cycle) drives the level via the level-from-charge inverse; the manual field is
      // read-only then (same disabled idiom as Coolant HTC h / manual coolant T above).
      const bool levelFromCharge =
          plate.channels.source == cryo::app::ChannelsSource::FromCycle &&
          chargeInverseArmed(st);
      if (levelFromCharge) ImGui::BeginDisabled();
      // While the inverse is armed the disabled field shows the SOLVED level (the number
      // that actually governs), not the ignored manual value — Gate-P3 UI-truthfulness
      // finding; ControlsPanel.tsx mirror. Falls back to the manual value pre-solve.
      const double shownLevel =
          levelFromCharge && plate.result && plate.result->flooded.has_value()
              ? plate.result->flooded->levelFraction
              : plate.floodLevel;
      if (auto v = plateNumberField("Liquid level", shownLevel * 100.0, 0, 0.0, 100.0,
                                    "%")) {
        plate.floodLevel = *v / 100.0;
      }
      if (levelFromCharge && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip(
            "level from charge — commanded charge on the compressor sets the level");
      }
      if (levelFromCharge) ImGui::EndDisabled();

      mutedText("Vapor-space h");
      if (auto v = plateNumberField("Vapor-space h", plate.floodVaporH, 0, 0.0, std::nullopt,
                                    "W/(m²·K)")) {
        plate.floodVaporH = *v;
      }
      hintText("0 = adiabatic vapor space");

      hintText("Pool refrigerant + pressure come from the Channels source fields (manual or "
               "from cycle).");
    }
  }

  // ---- Voxel size ----
  {
    mutedText("Voxel size");
    const double voxelMm = cryo::app::toMm(plate.voxelSize);
    if (auto v = plateNumberField("Voxel size", voxelMm, 2, 0.25, 3.0, "mm")) {
      plate.voxelSize = cryo::app::fromMm(*v);
    }
    if (voxelMm < 0.5) warnText("Voxels under 0.5 mm can make the solve very slow.");
    if (plate.meshBounds.has_value() && plate.voxelSize > 0.0) {
      const auto& b = *plate.meshBounds;
      const double cx = std::max(1.0, std::ceil((b[1][0] - b[0][0]) / plate.voxelSize));
      const double cy = std::max(1.0, std::ceil((b[1][1] - b[0][1]) / plate.voxelSize));
      const double cz = std::max(1.0, std::ceil((b[1][2] - b[0][2]) / plate.voxelSize));
      const double cellEstimate = cx * cy * cz;
      std::string note = "grid ≈ " + fmtCells(cellEstimate) + " cells";
      if (cellEstimate > 500000.0) note += " — may exceed the solver cap";
      hintText(note);
    }
  }

  // ---- Run button + progress ----
  {
    const bool canRun = plate.mesh != nullptr && !plate.running;
    if (!canRun) ImGui::BeginDisabled();
    if (ImGui::Button(plate.running ? "Solving…" : "Run plate sim",
                      ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
      actions.runPlate();
    }
    if (!plate.mesh && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("Load a mesh first");
    }
    if (!canRun) ImGui::EndDisabled();

    if (plate.running) {
      const std::optional<double> pct =
          plate.progress.has_value() ? plate.progress->pct : std::nullopt;
      const float frac = pct.has_value() ? static_cast<float>(*pct / 100.0)
                                         : static_cast<float>(-1.0 * ImGui::GetTime());
      ImGui::ProgressBar(frac, ImVec2(-1.0f, 0.0f), "");
      std::string line = plate.progress.has_value() ? plate.progress->note : std::string("working");
      if (pct.has_value()) line += " — " + cryo::app::fmt(*pct, 0) + "%";
      hintText(line);
    }
  }

  endCardGroup();
  ImGui::Dummy(ImVec2(0.0f, 10.0f * cryostudio::ui::uiScale()));

  drawChannelsCard(st, ui);
}

// ==============================================================================================
// drawPlateResultsPanel (ResultsPanel.tsx)
// ==============================================================================================

void drawPlateResultsPanel(cryo::app::AppState& st, PlateLabUiState& ui) {
  beginCardGroup();
  mutedText("Results");

  const std::shared_ptr<const cryo::PlateSimResult> result = st.plate.result;
  if (!result) {
    hintText(st.plate.running ? "Solving…" : "No plate result yet. Load a mesh and run the plate sim.");
    endCardGroup();
    return;
  }

  if (!result->ok) {
    beginCardGroup();
    styledWrapped("Plate solve failed", kDanger);
    styledWrapped(result->error.value_or("Unknown error"), kText);
    endCardGroup(ImGui::ColorConvertFloat4ToU32(kDanger));
    if (!result->warnings.empty()) warnList(result->warnings);
    endCardGroup();
    return;
  }

  const double dTtoCoolant = result->Rjc * result->totalPower;
  const double balancePct = result->energyBalance.relError * 100.0;
  const bool balanceOk = std::isfinite(balancePct) && std::abs(balancePct) < 1.0;

  if (ImGui::BeginTable("##res-main", 2, ImGuiTableFlags_SizingStretchProp)) {
    resRow("T max", cryo::app::fmtT(result->Tmax), kHot);
    resRow("T base avg", cryo::app::fmtT(result->TbaseAvg));
    resRow("R j–c", cryo::app::fmtRes(result->Rjc));
    resRow("ΔT to coolant", cryo::app::fmtK(dTtoCoolant));
    resRow("Total power", cryo::app::fmt(result->totalPower, 0) + " W");
    resRow("Wetted area", cryo::app::fmt(result->wettedArea * 1e4, 1) + " cm²");
    resRow("Energy balance",
           std::isfinite(balancePct) ? cryo::app::fmt(balancePct, 2) + " %" : "—",
           balanceOk ? kOk : kWarn);
    resRow("Iterations", cryo::app::fmt(static_cast<double>(result->iterations), 0));
    ImGui::EndTable();
  }

  // Junction estimates — guarded exactly like the web useMemo.
  std::vector<cryo::app::JunctionEstimate> junctions;
  if (result->ok && st.plate.meshBounds.has_value() && !result->solid.empty() &&
      result->T.size() == result->solid.size()) {
    junctions = cryo::app::junctionEstimates(result->grid, result->solid, result->T,
                                             (*st.plate.meshBounds)[0], st.plate.load.sources);
  }
  if (!junctions.empty()) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
    mutedText("Junction estimate");
    if (ImGui::BeginTable("##res-junc", 2, ImGuiTableFlags_SizingStretchProp)) {
      for (const cryo::app::JunctionEstimate& j : junctions) {
        const std::string tooltip =
            "mean of " + std::to_string(j.columns) + " loaded voxel columns";
        resRow(j.label, j.columns > 0 ? cryo::app::fmtT(j.meanT) : "—", kText, tooltip.c_str());
      }
      ImGui::EndTable();
    }
  }

  // E5/α: per-source junction/case readouts above the TIM/IHS stack — present IFF any
  // load rect carried contactResistance (ResultsPanel.tsx ContactSourcesResults; the
  // channels/flooded presence rule). Strings byte-verbatim vs the .tsx namesake.
  if (result->contactSources.has_value()) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
    mutedText("Contact stack (junction)");
    if (ImGui::BeginTable("##res-contact", 2, ImGuiTableFlags_SizingStretchProp)) {
      int idx = 0;
      for (const cryo::ContactSourceResult& e : *result->contactSources) {
        const std::string label = (e.label.has_value() && !e.label->empty())
                                      ? *e.label
                                      : "source " + std::to_string(idx + 1);
        const std::string tooltip = "R″ " + cryo::app::fmt(e.contactResistance, 1) +
                                    " K·mm²/W over " + cryo::app::fmt(e.appliedPower, 1) + " W";
        resRow(label,
               cryo::app::fmtT(e.junctionTemp) + " (+" +
                   cryo::app::fmt(e.junctionTemp - e.TbaseAvg, 1) + " K)",
               kHot, tooltip.c_str());
        ++idx;
      }
      ImGui::EndTable();
    }
  }

  if (result->channels.has_value()) {
    drawChannelsResults(st, ui, *result->channels);
  }

  if (result->flooded.has_value()) {
    drawFloodedResults(*result->flooded);
  }

  if (!result->warnings.empty()) warnList(result->warnings);

  endCardGroup();
}

}  // namespace cryostudio::ui
