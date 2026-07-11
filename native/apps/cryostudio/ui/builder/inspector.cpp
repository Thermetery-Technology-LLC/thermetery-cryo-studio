// ============================================================================================
// ui/builder/inspector.cpp — N6.3 Inspector pane. Port of src/ui/builder/Inspector.tsx (see
// inspector.hpp for the binding contract: NumberField semantics + panel-states block).
//
// Store values are strict SI; every field converts via cryo/app/units.hpp at this presentation
// boundary. Labels/units/digits/min/max/tooltips/notes are byte-verbatim from the TSX. `step`
// is intentionally dropped (native has no number-spinner) — recorded as an accepted deviation.
//
// NumberField (NumRow) behavioral mirror: while a field is NOT active its char buffer re-syncs
// to jsNumberString(jsRoundTo(toDisplay(si), digits)) (non-finite display -> empty). On
// activation the store text is snapshotted; the user then owns the buffer. On deactivation we
// commit ONLY when the buffer differs from the snapshot (an untouched focus+blur must not
// re-commit — it would mark results stale): strtod (parseFloat semantics — leading ws skipped,
// junk suffix ignored, parse-failure/non-finite -> revert with no commit), clamp into [min,max]
// in DISPLAY units, fromDisplay -> SI -> updateNodeData(single-field patch on a data copy).
// Enter deactivates (commit path); Escape reverts natively (accepted deviation: the web stays
// focused, ImGui deactivates).
// ============================================================================================
#include "ui/builder/inspector.hpp"

#include "ui/ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "cryo/app/compile.hpp"       // partName
#include "cryo/app/graph_types.hpp"   // PartData variants, kindOf, partLabel, CondenserMedium
#include "cryo/app/units.hpp"         // jsRoundTo, jsNumberString, unit converters, fmtT/fmtQ
#include "cryo/types.hpp"             // SystemResult (dew-point echo)
#include "ui/builder/part_icons.hpp"  // drawPartIcon, partKindColor

namespace cryostudio::ui {
namespace {

using cryo::app::CapTubeData;
using cryo::app::CascadeHxData;
using cryo::app::ColdPlateData;
using cryo::app::CompressorData;
using cryo::app::CondenserData;
using cryo::app::CondenserMedium;
using cryo::app::EvaporatorData;
using cryo::app::PartKind;
using cryo::app::TxvData;
using cryo::app::fromC;
using cryo::app::fromCm3;
using cryo::app::fromMm;
using cryo::app::fromRpm;
using cryo::app::toC;
using cryo::app::toCm3;
using cryo::app::toMm;
using cryo::app::toRpm;

// index.css :root theme values (hex-verbatim — same source of truth as ui/results_view.cpp).
constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};    // --text
constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};   // --muted
constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f};  // --accent
constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f};  // --danger
constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 0xff);                   // --panel-2 (.btn bg)
// .insp-delete border = color-mix(in srgb, --danger 40%, --border) ≈ #7c4451.
constexpr ImU32 kDeleteBorder = IM_COL32(0x7c, 0x44, 0x51, 0xff);
// .insp-delete:hover bg = color-mix(in srgb, --danger 10%, --panel-2) ≈ #2f2834.
constexpr ImU32 kDeleteHoverBg = IM_COL32(0x2f, 0x28, 0x34, 0xff);

// .insp-row grid: `1fr 118px` — the right column (input + unit) is 118px; .insp-input gap 5px.
// CSS px — scaled by the session UI scale like every fixed-px mirror (ui_scale.hpp).
inline float kColWScaled() { return 118.0f * uiScale(); }
inline float kGapScaled() { return 5.0f * uiScale(); }

double identityD(double x) { return x; }

// NumberField draft buffers, keyed by the field's FULLY-SCOPED ImGui id — drawInspector pushes
// the selected node's id (or "env") before any rows, so a "UA" field on condenser-1 and the
// same-labelled field on cascadehx-3 are distinct ids, and ImGui's own active-item edit state
// cannot bleed across a selection switch. The web's drafts are per-component React state that
// dies on unmount (reselect); resetFieldDrafts() reproduces that death on selection change —
// without BOTH the scoping and the reset, an in-progress draft would leak into (or mis-commit
// onto) the next-selected node (N6 review MAJOR finding).
struct FieldBuf {
  char buf[64]{};
  bool editing = false;
  std::string snapshot;
};
std::unordered_map<ImGuiID, FieldBuf>& fieldDrafts() {
  static std::unordered_map<ImGuiID, FieldBuf> m;
  return m;
}

// --------------------------------------------------------------------------------------------
// NumberField (NumRow)
// --------------------------------------------------------------------------------------------

struct NumField {
  const char* label;
  const char* unit = "";
  double value = 0.0;
  double (*toDisplay)(double) = &identityD;    ///< SI -> display
  double (*fromDisplay)(double) = &identityD;  ///< display -> SI
  int digits = 3;
  std::optional<double> min{};  ///< display units (clamp at commit only)
  std::optional<double> max{};  ///< display units (clamp at commit only)
  bool disabled = false;
  const char* tooltip = nullptr;  ///< web `title` on the whole row
};

// .insp-label: 12px --muted, vertically centred against the input frame.
void mutedLabel(const char* s) {
  ImGui::AlignTextToFramePadding();
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(s);
  ImGui::PopStyleColor();
}

void numRow(const NumField& f, const std::function<void(double)>& commit) {
  ImGui::PushID(f.label);

  const float rowW = ImGui::GetContentRegionAvail().x;
  const float x0 = ImGui::GetCursorPosX();

  mutedLabel(f.label);
  bool hovered = (f.tooltip != nullptr) && ImGui::IsItemHovered();

  // Store-derived text (NumRow.storeText): non-finite display -> empty field.
  std::string storeText;
  {
    const double td = f.toDisplay(f.value);
    if (std::isfinite(td)) {
      const double disp = cryo::app::jsRoundTo(td, f.digits);
      if (std::isfinite(disp)) storeText = cryo::app::jsNumberString(disp);
    }
  }

  const float unitW = (f.unit != nullptr && f.unit[0] != '\0') ? ImGui::CalcTextSize(f.unit).x : 0.0f;
  float inputW = kColWScaled() - (unitW > 0.0f ? unitW + kGapScaled() : 0.0f);
  const float minInputW = 24.0f * uiScale();
  if (inputW < minInputW) inputW = minInputW;

  ImGui::SameLine(0.0f, 0.0f);
  ImGui::SetCursorPosX(x0 + rowW - kColWScaled());

  const ImGuiID id = ImGui::GetID("##v");
  FieldBuf& fb = fieldDrafts()[id];
  if (!fb.editing) std::snprintf(fb.buf, sizeof(fb.buf), "%s", storeText.c_str());

  ImGui::SetNextItemWidth(inputW);
  if (f.disabled) ImGui::BeginDisabled();
  ImGui::InputText("##v", fb.buf, sizeof(fb.buf), ImGuiInputTextFlags_CharsScientific);
  const bool activated = ImGui::IsItemActivated();
  const bool deactivated = ImGui::IsItemDeactivated();
  if (f.disabled) ImGui::EndDisabled();
  hovered |= (f.tooltip != nullptr) &&
             ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);

  if (activated) {
    fb.snapshot = storeText;
    fb.editing = true;
  }
  if (deactivated) {
    fb.editing = false;
    const std::string cur = fb.buf;
    if (cur != fb.snapshot) {  // untouched focus+blur must not re-commit
      const char* s = cur.c_str();
      char* endp = nullptr;
      const double d = std::strtod(s, &endp);
      if (endp != s && std::isfinite(d)) {  // parse failure / non-finite -> keep store value
        const double lo = f.min ? *f.min : -std::numeric_limits<double>::infinity();
        const double hi = f.max ? *f.max : std::numeric_limits<double>::infinity();
        const double clamped = std::min(hi, std::max(lo, d));
        commit(f.fromDisplay(clamped));
      }
    }
  }

  if (f.unit != nullptr && f.unit[0] != '\0') {
    ImGui::SameLine(0.0f, kGapScaled());
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);  // .insp-unit 11px --muted
    ImGui::TextUnformatted(f.unit);
    ImGui::PopStyleColor();
  }

  if (hovered && f.tooltip != nullptr) ImGui::SetTooltip("%s", f.tooltip);

  ImGui::PopID();
}

// A combo row (label left, select in the 118px right column).
void comboRow(const char* label, const char* preview, const std::function<void()>& drawItems) {
  ImGui::PushID(label);
  const float rowW = ImGui::GetContentRegionAvail().x;
  const float x0 = ImGui::GetCursorPosX();
  mutedLabel(label);
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::SetCursorPosX(x0 + rowW - kColWScaled());
  ImGui::SetNextItemWidth(kColWScaled());
  if (ImGui::BeginCombo("##c", preview)) {
    drawItems();
    ImGui::EndCombo();
  }
  ImGui::PopID();
}

// A checkbox row (.insp-row--check: label left, checkbox right).
void checkboxRow(const char* label, bool value, const std::function<void(bool)>& onToggle,
                 const char* tooltip = nullptr) {
  ImGui::PushID(label);
  const float rowW = ImGui::GetContentRegionAvail().x;
  const float x0 = ImGui::GetCursorPosX();
  mutedLabel(label);
  bool hovered = (tooltip != nullptr) && ImGui::IsItemHovered();
  ImGui::SameLine(0.0f, 0.0f);
  const float cbw = ImGui::GetFrameHeight();
  ImGui::SetCursorPosX(x0 + rowW - cbw);
  bool b = value;
  if (ImGui::Checkbox("##k", &b)) onToggle(b);
  hovered |= (tooltip != nullptr) && ImGui::IsItemHovered();
  if (hovered && tooltip != nullptr) ImGui::SetTooltip("%s", tooltip);
  ImGui::PopID();
}

// .insp-note: 11.5px --accent, wrapped.
void noteAccent(const std::string& s) {
  ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
  ImGui::TextWrapped("%s", s.c_str());
  ImGui::PopStyleColor();
}

// --------------------------------------------------------------------------------------------
// Condenser medium helpers (Inspector.tsx MEDIUM_RHO_CP / capacityFromFlow)
// --------------------------------------------------------------------------------------------

double mediumRhoCp(CondenserMedium m) {
  // Air at ~25 °C: 1.184 kg/m³ × 1006 J/(kg·K); water: 997 × 4180.
  return m == CondenserMedium::Water ? 4.167e6 : 1191.0;
}

double capacityFromFlow(CondenserMedium m, double flowM3h) {
  return (mediumRhoCp(m) * flowM3h) / 3600.0;
}

// --------------------------------------------------------------------------------------------
// Per-kind editors
// --------------------------------------------------------------------------------------------

void compressorEditor(cryo::app::AppState& app, const CompressorData& d,
                      const std::function<void(const cryo::app::PartData&)>& patch) {
  // Refrigerant select — options = app.fluids, else a single synthetic {name/label = current}.
  const std::vector<cryo::FluidInfo>& fluids = app.fluids;
  bool presentInFluids = false;
  std::string preview = d.refrigerant;
  for (const cryo::FluidInfo& fi : fluids) {
    if (fi.name == d.refrigerant) {
      presentInFluids = true;
      preview = fi.label;
      break;
    }
  }
  comboRow("Refrigerant", preview.c_str(), [&] {
    if (fluids.empty()) {
      // options = [{ name, label: refrigerant }]: the single current option, shown by name.
      if (ImGui::Selectable((d.refrigerant + "##__cur").c_str(), true)) { /* same value */ }
      ImGui::SetItemDefaultFocus();
      return;
    }
    if (!presentInFluids) {  // current value injected first, rendered as its raw name
      if (ImGui::Selectable((d.refrigerant + "##__cur").c_str(), true)) { /* same value */ }
      ImGui::SetItemDefaultFocus();
    }
    for (const cryo::FluidInfo& fi : fluids) {
      const bool sel = fi.name == d.refrigerant;
      if (ImGui::Selectable((fi.label + "##" + fi.name).c_str(), sel)) {
        if (fi.name != d.refrigerant) {
          CompressorData c = d;
          c.refrigerant = fi.name;
          patch(c);
        }
      }
      if (sel) ImGui::SetItemDefaultFocus();
    }
  });

  numRow({.label = "Displacement", .unit = "cm³/rev", .value = d.displacement,
          .toDisplay = toCm3, .fromDisplay = fromCm3, .digits = 2, .min = 0.01},
         [d, &patch](double v) { CompressorData c = d; c.displacement = v; patch(c); });
  numRow({.label = "Speed", .unit = "rpm", .value = d.speed, .toDisplay = toRpm,
          .fromDisplay = fromRpm, .digits = 0, .min = 1.0},
         [d, &patch](double v) { CompressorData c = d; c.speed = v; patch(c); });
  numRow({.label = "η volumetric", .unit = "", .value = d.etaVolumetric, .digits = 2,
          .min = 0.05, .max = 1.0},
         [d, &patch](double v) { CompressorData c = d; c.etaVolumetric = v; patch(c); });
  numRow({.label = "η-vol slope", .unit = "/PR", .value = d.etaVolSlope, .digits = 3,
          .min = 0.0, .max = 0.2,
          .tooltip = "Volumetric efficiency lost per unit of pressure ratio above 1"},
         [d, &patch](double v) { CompressorData c = d; c.etaVolSlope = v; patch(c); });
  numRow({.label = "η isentropic", .unit = "", .value = d.etaIsentropic, .digits = 2,
          .min = 0.05, .max = 1.0},
         [d, &patch](double v) { CompressorData c = d; c.etaIsentropic = v; patch(c); });
  numRow({.label = "Heat loss", .unit = "frac", .value = d.heatLossFraction, .digits = 2,
          .min = 0.0, .max = 0.5,
          .tooltip = "Fraction of shaft work rejected to ambient instead of entering the gas"},
         [d, &patch](double v) { CompressorData c = d; c.heatLossFraction = v; patch(c); });
  // E4/P3 M2: commanded charge (grams). Mirrors Inspector.tsx's `refrigerantCharge ?? 0` /
  // `v > 0 ? v : undefined` — commit 0 clears the optional (canonical-absent).
  numRow({.label = "Refrigerant charge", .unit = "g", .value = d.refrigerantCharge.value_or(0.0),
          .digits = 0, .min = 0.0,
          .tooltip = "0 = no commanded charge (flooded level stays manual)"},
         [d, &patch](double v) {
           CompressorData c = d;
           c.refrigerantCharge = v > 0.0 ? std::optional<double>(v) : std::nullopt;
           patch(c);
         });
}

void condenserEditor(const CondenserData& d,
                     const std::function<void(const cryo::app::PartData&)>& patch) {
  const bool fixedT = !std::isfinite(d.mediumFlowCapacity);
  const CondenserMedium medium = d.medium;
  const bool fanDriven = d.airflow > 0.0 && !fixedT;

  numRow({.label = "UA", .unit = "W/K", .value = d.UA, .digits = 1, .min = 0.1},
         [d, &patch](double v) { CondenserData c = d; c.UA = v; patch(c); });
  numRow({.label = "Medium inlet", .unit = "°C", .value = d.mediumInletT, .toDisplay = toC,
          .fromDisplay = fromC, .digits = 1},
         [d, &patch](double v) { CondenserData c = d; c.mediumInletT = v; patch(c); });
  checkboxRow("Fixed-T reservoir", fixedT, [d, &patch](bool checked) {
    CondenserData c = d;
    if (checked) {
      c.mediumFlowCapacity = std::numeric_limits<double>::infinity();
      c.airflow = 0.0;
    } else {
      c.mediumFlowCapacity = 500.0;
    }
    patch(c);
  });

  if (!fixedT) {
    const char* preview = medium == CondenserMedium::Water ? "Water" : "Air";
    comboRow("Medium", preview, [d, medium, &patch] {
      struct Opt {
        CondenserMedium m;
        const char* name;
      };
      const Opt opts[2] = {{CondenserMedium::Air, "Air"}, {CondenserMedium::Water, "Water"}};
      for (const Opt& o : opts) {
        const bool sel = medium == o.m;
        if (ImGui::Selectable(o.name, sel)) {
          if (o.m != medium) {
            CondenserData c = d;
            c.medium = o.m;
            // Keep the derived capacity in sync while the fan is driving it.
            if (d.airflow > 0.0) c.mediumFlowCapacity = capacityFromFlow(o.m, d.airflow);
            patch(c);
          }
        }
        if (sel) ImGui::SetItemDefaultFocus();
      }
    });
    numRow({.label = "Fan / pump flow", .unit = "m³/h", .value = d.airflow, .digits = 0,
            .min = 0.0,
            .tooltip = "Volumetric flow of the cooling medium — sets ṁ·cp below "
                       "(0 = enter ṁ·cp directly)"},
           [d, medium, &patch](double v) {
             CondenserData c = d;
             c.airflow = v;
             c.mediumFlowCapacity = capacityFromFlow(medium, v);
             patch(c);
           });
    numRow({.label = "Medium ṁ·cp", .unit = "W/K", .value = d.mediumFlowCapacity, .digits = 0,
            .min = 1.0,
            .tooltip = fanDriven ? "Derived from the fan/pump flow above; editing decouples it"
                                 : nullptr},
           [d, &patch](double v) {
             CondenserData c = d;
             c.mediumFlowCapacity = v;
             c.airflow = 0.0;  // hand-entered capacity takes over
             patch(c);
           });
    if (fanDriven) {
      // Web renders d.airflow.toFixed(0); contract mandates jsNumberString(jsRoundTo(airflow,0)).
      const std::string note = std::string("ṁ·cp = ") + cryo::app::toString(medium) + " × " +
                               cryo::app::jsNumberString(cryo::app::jsRoundTo(d.airflow, 0)) +
                               " m³/h";
      noteAccent(note);
    }
  }

  numRow({.label = "Subcooling", .unit = "K", .value = d.subcooling, .digits = 1, .min = 0.0},
         [d, &patch](double v) { CondenserData c = d; c.subcooling = v; patch(c); });
}

void evaporatorEditor(const EvaporatorData& d,
                      const std::function<void(const cryo::app::PartData&)>& patch) {
  numRow({.label = "UA", .unit = "W/K", .value = d.UA, .digits = 1, .min = 0.1},
         [d, &patch](double v) { EvaporatorData c = d; c.UA = v; patch(c); });
  numRow({.label = "Medium inlet", .unit = "°C", .value = d.mediumInletT, .toDisplay = toC,
          .fromDisplay = fromC, .digits = 1},
         [d, &patch](double v) { EvaporatorData c = d; c.mediumInletT = v; patch(c); });
  numRow({.label = "Medium ṁ·cp", .unit = "W/K", .value = d.mediumFlowCapacity, .digits = 0,
          .min = 1.0},
         [d, &patch](double v) { EvaporatorData c = d; c.mediumFlowCapacity = v; patch(c); });
}

void coldPlateEditor(cryo::app::AppState& app, const ColdPlateData& d,
                     const std::function<void(const cryo::app::PartData&)>& patch) {
  checkboxRow(
      "Link to Plate Lab", d.linkedToPlateLab,
      [d, &app, &patch](bool checked) {
        ColdPlateData c = d;
        if (checked) {
          c.linkedToPlateLab = true;
          c.Q = app.totalLoad();
        } else {
          c.linkedToPlateLab = false;
        }
        patch(c);
      },
      "Mirror the Plate Lab load-map total into this part's Q");
  numRow({.label = "Imposed load", .unit = "W", .value = d.Q, .digits = 0, .min = 1.0,
          .disabled = d.linkedToPlateLab,
          .tooltip = d.linkedToPlateLab ? "Driven by the Plate Lab load map" : nullptr},
         [d, &patch](double v) { ColdPlateData c = d; c.Q = v; patch(c); });
  if (d.linkedToPlateLab) {
    noteAccent("Q follows the Plate Lab load map (" + cryo::app::fmtQ(d.Q) + ").");
  }
  // E4/P4 flooded cycle exit (web ColdPlateEditor mirror): plain bool on the node data;
  // graph_io emits the doc key iff true and ERASES it at false (canonical-absent).
  checkboxRow(
      "Flooded evaporator", d.flooded,
      [d, &patch](bool checked) {
        ColdPlateData c = d;
        c.flooded = checked;
        patch(c);
      },
      "Saturated suction (x = 1) via pool + accumulator — TXV superheat bypassed");
}

void drawEditor(cryo::app::AppState& app, cryo::app::PartNode& node) {
  const std::string nodeId = node.id;
  const std::function<void(const cryo::app::PartData&)> patch =
      [&app, nodeId](const cryo::app::PartData& pd) { app.updateNodeData(nodeId, pd); };
  const cryo::app::PartData& data = node.data;

  switch (cryo::app::kindOf(data)) {
    case PartKind::Compressor:
      compressorEditor(app, std::get<CompressorData>(data), patch);
      break;
    case PartKind::Condenser:
      condenserEditor(std::get<CondenserData>(data), patch);
      break;
    case PartKind::Evaporator:
      evaporatorEditor(std::get<EvaporatorData>(data), patch);
      break;
    case PartKind::Coldplate:
      coldPlateEditor(app, std::get<ColdPlateData>(data), patch);
      break;
    case PartKind::Txv: {
      const TxvData& d = std::get<TxvData>(data);
      numRow({.label = "Superheat", .unit = "K", .value = d.superheat, .digits = 1, .min = 0.0},
             [d, &patch](double v) { TxvData c = d; c.superheat = v; patch(c); });
      break;
    }
    case PartKind::Captube: {
      const CapTubeData& d = std::get<CapTubeData>(data);
      numRow({.label = "Inner ⌀", .unit = "mm", .value = d.diameter, .toDisplay = toMm,
              .fromDisplay = fromMm, .digits = 2, .min = 0.1},
             [d, &patch](double v) { CapTubeData c = d; c.diameter = v; patch(c); });
      numRow({.label = "Length", .unit = "m", .value = d.length, .digits = 2, .min = 0.05},
             [d, &patch](double v) { CapTubeData c = d; c.length = v; patch(c); });
      break;
    }
    case PartKind::Cascadehx: {
      const CascadeHxData& d = std::get<CascadeHxData>(data);
      numRow({.label = "UA", .unit = "W/K", .value = d.UA, .digits = 1, .min = 0.1},
             [d, &patch](double v) { CascadeHxData c = d; c.UA = v; patch(c); });
      break;
    }
  }
}

// --------------------------------------------------------------------------------------------
// Environment card (shown when nothing is selected)
// --------------------------------------------------------------------------------------------

void environmentCard(cryo::app::AppState& app) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);  // .insp-sub 11px --muted
  ImGui::TextUnformatted("Environment");
  ImGui::PopStyleColor();

  numRow({.label = "Ambient T", .unit = "°C", .value = app.ambient.T, .toDisplay = toC,
          .fromDisplay = fromC, .digits = 1, .min = -40.0, .max = 60.0,
          .tooltip = "Bench-room air temperature — drives the dew-point / condensation advisory"},
         [&app](double v) { app.setAmbient(v, std::nullopt); });
  numRow({.label = "Rel. humidity", .unit = "%", .value = app.ambient.relHumidity,
          .toDisplay = +[](double frac) { return frac * 100.0; },
          .fromDisplay = +[](double pct) { return pct / 100.0; }, .digits = 0, .min = 0.0,
          .max = 100.0},
         [&app](double v) { app.setAmbient(std::nullopt, v); });

  const bool haveDp = app.cycleResult && app.cycleResult->ambient.has_value() &&
                      app.cycleResult->ambient->dewPoint.has_value();
  std::string note;
  if (haveDp) {
    const double dp = *app.cycleResult->ambient->dewPoint;
    note = "Dew point: " + cryo::app::fmtT(dp);
    if (app.cycleStale) note += " (stale — re-run)";
    note += " — cold surfaces below this will sweat.";
  } else {
    note = "Run the cycle to compute the dew point and condensation warnings.";
  }
  noteAccent(note);
}

}  // namespace

void drawInspector(cryo::app::AppState& app) {
  cryo::app::PartNode* node = nullptr;
  if (app.selectedNodeId.has_value()) {
    for (cryo::app::PartNode& n : app.nodes) {
      if (n.id == *app.selectedNodeId) {
        node = &n;
        break;
      }
    }
  }

  // Web parity: NumRow drafts are per-component state and die when the editor unmounts (any
  // selection change). Kill ours the same way. The per-selection PushID below additionally
  // scopes every field's ImGui id, so the OLD selection's active InputText simply vanishes
  // (never resubmitted -> ImGui deactivates it at frame end with no IsItemDeactivated commit —
  // matching the web, where unmount drops an in-progress draft without committing).
  static std::optional<std::string> lastDraftScope;
  const std::optional<std::string> draftScope =
      node != nullptr ? app.selectedNodeId : std::nullopt;
  if (draftScope != lastDraftScope) {
    fieldDrafts().clear();
    lastDraftScope = draftScope;
  }

  if (node == nullptr) {
    ImGui::PushID("env");
    ImGui::PushStyleColor(ImGuiCol_Text, kText);  // .insp-title 13px --text
    ImGui::TextUnformatted("Inspector");
    ImGui::PopStyleColor();
    environmentCard(app);
    // .insp-empty 12.5px --muted (byte-verbatim two-paragraph hint with the blank line).
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextWrapped(
        "Select a part on the canvas to edit its parameters.\n\nDrag from a part's right port "
        "to another part's left port to plumb the refrigerant line; close the loop back into "
        "the compressor suction.");
    ImGui::PopStyleColor();
    ImGui::PopID();
    return;
  }

  ImGui::PushID(node->id.c_str());
  const PartKind kind = cryo::app::kindOf(node->data);

  // .insp-title: per-kind icon (partKindColor) at 16px + partName(node), --text.
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float ih = 16.0f * uiScale();
  const ImVec2 cp = ImGui::GetCursorScreenPos();
  const float lh = ImGui::GetTextLineHeight();
  drawPartIcon(dl, kind, ImVec2(cp.x + ih * 0.5f, cp.y + lh * 0.5f), ih, partKindColor(kind));
  ImGui::Dummy(ImVec2(ih, lh));
  ImGui::SameLine(0.0f, 7.0f * uiScale());
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::TextUnformatted(cryo::app::partName(*node).c_str());
  ImGui::PopStyleColor();

  // .insp-sub: kind label, --muted.
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(cryo::app::partLabel(kind));
  ImGui::PopStyleColor();

  drawEditor(app, *node);

  // .insp-delete: full-width danger button (margin-top 14px), border danger-40% mix, hover
  // bg danger-10% mix + danger border.
  ImGui::Dummy(ImVec2(0.0f, 8.0f * uiScale()));
  ImGui::PushStyleColor(ImGuiCol_Button, kPanel2);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kDeleteHoverBg);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, kDeleteHoverBg);
  ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
  ImGui::PushStyleColor(ImGuiCol_Border, kDeleteBorder);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
  const bool del = ImGui::Button("Delete part", ImVec2(ImGui::GetContentRegionAvail().x, 0.0f));
  const bool delHovered = ImGui::IsItemHovered();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(5);
  if (delHovered) {
    dl->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                ImGui::ColorConvertFloat4ToU32(kDanger), ImGui::GetStyle().FrameRounding, 0, 1.0f);
  }
  if (del) app.deleteNode(node->id);
  ImGui::PopID();
}

}  // namespace cryostudio::ui
