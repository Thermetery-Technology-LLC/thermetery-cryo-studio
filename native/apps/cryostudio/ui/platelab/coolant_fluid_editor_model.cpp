// coolant_fluid_editor_model.cpp - E18 2F.4: the pure custom-fluid editor (see the header).
#include "ui/platelab/coolant_fluid_editor_model.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "coolant_fluid_json.hpp"  // cryo_core PRIVATE src: the one fluid parser / writer
#include "cryo/coolant_table.hpp"
#include "cryo/types.hpp"
#include "ui/platelab/number_field_model.hpp"  // kExactNumberFieldDigits

namespace cryostudio::ui {

namespace {

using cryo::app::PlateLoopUI;

constexpr double kZeroCelsiusK = 273.15;
constexpr double kMilliPerUnit = 1000.0;
const std::string kDegC = "\xC2\xB0" "C";   // °C
const std::string kCubed = "\xC2\xB3";      // ³
const std::string kSquared = "\xC2\xB2";    // ²
const std::string kRho = "\xCF\x81";        // ρ
const std::string kMu = "\xCE\xBC";         // μ
const std::string kMiddot = "\xC2\xB7";     // ·
// The undo label every coolant setter uses (loop_panel_model's kEditCoolantLabel).
const char* const kEditCoolantLabel = "Edit coolant";

std::optional<double>& member(CustomFluidDraft& d, CustomFluidField f) {
  switch (f) {
    case CustomFluidField::T0: return d.T0;
    case CustomFluidField::Rho0: return d.rho0;
    case CustomFluidField::RhoSlope: return d.rhoSlope;
    case CustomFluidField::Cp0: return d.cp0;
    case CustomFluidField::CpSlope: return d.cpSlope;
    case CustomFluidField::K0: return d.k0;
    case CustomFluidField::KSlope: return d.kSlope;
    case CustomFluidField::Mu0: return d.mu0;
    case CustomFluidField::MuLogSlope: return d.muLogSlope;
    case CustomFluidField::FreezeT: return d.freezeT;
  }
  return d.T0;
}

bool isTemperature(CustomFluidField f) {
  return f == CustomFluidField::T0 || f == CustomFluidField::FreezeT;
}

std::optional<double> shownOf(CustomFluidDraft d, CustomFluidField f) {
  const std::optional<double> v = member(d, f);
  if (!v.has_value()) return std::nullopt;
  if (isTemperature(f)) return *v - kZeroCelsiusK;
  if (f == CustomFluidField::Mu0) return *v * kMilliPerUnit;
  return *v;
}

std::string fmtK(double k) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%.2f", k);
  return buf;
}

std::string fmtSpan(double k) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%.0f", k);
  return buf;
}

std::string withCode(const cryo::SimWarning& w) { return w.code + ": " + w.message; }

/// True IFF `spec` survives a save and a reload unchanged (the loop_panel_model rule).
bool survivesReload(const cryo::CoolantFluidSpec& spec) {
  const std::string written = cryo::coolantFluidSpecToOjson(spec).dump();
  const nlohmann::ordered_json reread = nlohmann::ordered_json::parse(written, nullptr, false);
  if (reread.is_discarded()) return false;
  const std::optional<cryo::CoolantFluidSpec> back = cryo::parseCoolantFluidSpec(reread);
  return back.has_value() && cryo::coolantFluidSpecToOjson(*back).dump() == written;
}

CustomFluidFieldView fieldView(const CustomFluidDraft& d, CustomFluidField f, const char* id,
                               std::string label, std::string unit, int digits) {
  CustomFluidFieldView v;
  v.field = f;
  v.id = id;
  v.number.label = std::move(label);
  v.number.unit = std::move(unit);
  v.number.value = shownOf(d, f);
  v.number.digits = digits;
  v.number.clearable = true;  // a cleared member only makes the draft incomplete
  return v;
}

}  // namespace

CustomFluidDraft customFluidDraftFrom(const std::optional<cryo::CoolantFluidSpec>& fluid) {
  CustomFluidDraft d;
  if (!fluid.has_value() || fluid->kind != cryo::CoolantFluidKind::Custom) return d;
  d.T0 = fluid->T0;
  d.rho0 = fluid->rho0;
  d.rhoSlope = fluid->rhoSlope;
  d.cp0 = fluid->cp0;
  d.cpSlope = fluid->cpSlope;
  d.k0 = fluid->k0;
  d.kSlope = fluid->kSlope;
  d.mu0 = fluid->mu0;
  d.muLogSlope = fluid->muLogSlope;
  d.freezeT = fluid->freezeT;
  d.label = fluid->label;
  return d;
}

void setCustomFluidValue(CustomFluidDraft& draft, CustomFluidField field, std::optional<double> si) {
  member(draft, field) = si;
}

void setCustomFluidShown(CustomFluidDraft& draft, CustomFluidField field,
                         std::optional<double> shown) {
  if (!shown.has_value()) {
    member(draft, field) = std::nullopt;
    return;
  }
  double si = *shown;
  if (isTemperature(field)) si = *shown + kZeroCelsiusK;
  else if (field == CustomFluidField::Mu0) si = *shown / kMilliPerUnit;
  member(draft, field) = si;
}

void setCustomFluidLabel(CustomFluidDraft& draft, const std::string& text) {
  bool blank = true;
  for (char c : text) {
    if (c != ' ' && c != '\t') {
      blank = false;
      break;
    }
  }
  if (blank) {
    draft.label = std::nullopt;
    return;
  }
  std::string label = text;
  if (label.size() > kCustomFluidLabelMaxBytes) {
    std::size_t cut = kCustomFluidLabelMaxBytes;
    // Back off any UTF-8 continuation byte so the cut lands on a character boundary.
    while (cut > 0 && (static_cast<unsigned char>(label[cut]) & 0xC0U) == 0x80U) --cut;
    label.resize(cut);
  }
  draft.label = std::move(label);
}

std::vector<std::string> customFluidMissing(const CustomFluidDraft& d) {
  std::vector<std::string> out;
  if (!d.T0) out.push_back("T0");
  if (!d.rho0) out.push_back(kRho + "0");
  if (!d.cp0) out.push_back("cp0");
  if (!d.k0) out.push_back("k0");
  if (!d.mu0) out.push_back(kMu + "0");
  return out;
}

std::optional<cryo::CoolantFluidSpec> customFluidSpec(const CustomFluidDraft& d) {
  if (!customFluidMissing(d).empty()) return std::nullopt;
  cryo::CoolantFluidSpec s;
  s.kind = cryo::CoolantFluidKind::Custom;
  s.name = "custom";
  s.T0 = d.T0;
  s.rho0 = d.rho0;
  s.rhoSlope = d.rhoSlope;
  s.cp0 = d.cp0;
  s.cpSlope = d.cpSlope;
  s.k0 = d.k0;
  s.kSlope = d.kSlope;
  s.mu0 = d.mu0;
  s.muLogSlope = d.muLogSlope;
  s.freezeT = d.freezeT;
  s.label = d.label;
  return s;
}

double customFluidAnchorK(const PlateLoopUI& loop) {
  if (loop.sink.has_value()) {
    if (loop.sink->kind == cryo::SinkKind::Setpoint && loop.sink->supplyT.has_value())
      return *loop.sink->supplyT;
    if (loop.sink->kind == cryo::SinkKind::EvaporatorUA && loop.sink->Tsat.has_value())
      return *loop.sink->Tsat;
  }
  return loop.temperatureManual;
}

std::string customFluidAnchorName(const PlateLoopUI& loop) {
  if (loop.sink.has_value()) {
    if (loop.sink->kind == cryo::SinkKind::Setpoint && loop.sink->supplyT.has_value())
      return "the chiller setpoint";
    if (loop.sink->kind == cryo::SinkKind::EvaporatorUA && loop.sink->Tsat.has_value())
      return "the evaporator saturation temperature";
    if (loop.sink->kind == cryo::SinkKind::FromCycle)
      return "the authored inlet temperature (a fromCycle run anchors at the solved cycle's Te)";
  }
  return "the authored inlet temperature";
}

CustomFluidVerdict customFluidVerdict(const CustomFluidDraft& draft, double anchorK,
                                      double pressurePa) {
  CustomFluidVerdict v;
  v.spec = customFluidSpec(draft);
  if (!v.spec.has_value()) {
    std::string names;
    const std::vector<std::string> missing = customFluidMissing(draft);
    for (std::size_t i = 0; i < missing.size(); ++i) {
      if (i > 0) names += (i + 1 == missing.size()) ? " and " : ", ";
      names += missing[i];
    }
    v.message = "Enter " + names +
                ": the fluid is kept as a draft and not written until T0, " + kRho + "0, cp0, k0 "
                "and " + kMu + "0 are all set.";
    return v;
  }
  const double ceiling = cryo::customCoolantCeiling(*v.spec);
  v.ceilingK = ceiling;
  v.ceilingText = std::isfinite(ceiling)
                      ? "Valid up to " + fmtK(ceiling) + " K (" + fmtK(ceiling - kZeroCelsiusK) +
                            " " + kDegC + "), where " + kRho + ", k or cp reaches zero."
                      : "No ceiling: no " + kRho + ", k or cp slope is negative.";
  const cryo::CoolantTableBuild build = cryo::buildCustomCoolantTable(
      *v.spec, pressurePa, anchorK, anchorK + kCustomFluidCheckSpanK);
  for (const cryo::SimWarning& w : build.warnings) {
    if (w.severity == cryo::WarningSeverity::Critical || !build.table.has_value()) {
      if (!v.message.has_value()) v.message = withCode(w);
    } else {
      v.notes.push_back(withCode(w));
    }
  }
  if (!build.table.has_value() && !v.message.has_value()) {
    v.message = std::string(cryo::COOLANT_TABLE_INVALID) + ": the table could not be built.";
  }
  if (!v.message.has_value() && !survivesReload(*v.spec)) {
    v.message = "This fluid would not survive a save and reload (a value is not a finite number "
                "or the name is too long).";
  }
  v.canCommit = !v.message.has_value();
  return v;
}

CustomFluidEditorView presentCustomFluidEditor(const CustomFluidDraft& d, const PlateLoopUI& loop) {
  CustomFluidEditorView view;
  view.title = "Custom fluid";
  view.intro = kRho + ", cp and k are linear in T about T0; " + kMu +
               " follows ln " + kMu + " = ln " + kMu + "0 " + "\xE2\x88\x92" +
               " b(T " "\xE2\x88\x92" " T0). A slope left empty is zero.";
  view.labelLabel = "Name";
  view.labelText = d.label.value_or("");
  view.labelHint = "Optional; without one the fluid shows as \"Custom: unnamed fluid\".";
  using F = CustomFluidField;
  const std::string perK = "/K";
  view.fields.push_back(fieldView(d, F::T0, "cf_T0", "Reference temperature T0", kDegC, 2));
  view.fields.push_back(fieldView(d, F::Rho0, "cf_rho0", "Density " + kRho + "0", "kg/m" + kCubed,
                                  kExactNumberFieldDigits));
  view.fields.push_back(fieldView(d, F::RhoSlope, "cf_rhoS", "Density slope",
                                  "kg/(m" + kCubed + kMiddot + "K)", kExactNumberFieldDigits));
  view.fields.push_back(fieldView(d, F::Cp0, "cf_cp0", "Specific heat cp0", "J/(kg" + kMiddot + "K)",
                                  kExactNumberFieldDigits));
  view.fields.push_back(fieldView(d, F::CpSlope, "cf_cpS", "Specific heat slope",
                                  "J/(kg" + kMiddot + "K" + kSquared + ")",
                                  kExactNumberFieldDigits));
  view.fields.push_back(fieldView(d, F::K0, "cf_k0", "Conductivity k0", "W/(m" + kMiddot + "K)",
                                  kExactNumberFieldDigits));
  view.fields.push_back(fieldView(d, F::KSlope, "cf_kS", "Conductivity slope",
                                  "W/(m" + kMiddot + "K" + kSquared + ")",
                                  kExactNumberFieldDigits));
  view.fields.push_back(fieldView(d, F::Mu0, "cf_mu0", "Viscosity " + kMu + "0", "mPa" + kMiddot + "s",
                                  kExactNumberFieldDigits));
  view.fields.push_back(fieldView(d, F::MuLogSlope, "cf_muB", "Viscosity log slope b", "1" + perK,
                                  kExactNumberFieldDigits));
  view.fields.push_back(fieldView(d, F::FreezeT, "cf_freezeT", "Freezing point", kDegC, 2));

  const double anchor = customFluidAnchorK(loop);
  view.spanText = "Checked over [" + fmtK(anchor) + ", " + fmtK(anchor + kCustomFluidCheckSpanK) +
                  "] K: " + customFluidAnchorName(loop) + " plus " + fmtSpan(kCustomFluidCheckSpanK) +
                  " K.";
  view.verdict = customFluidVerdict(d, anchor, loop.pressureManual);
  view.commitButton = "Use this fluid";
  view.cancelButton = "Cancel";
  return view;
}

LoopCommit commitCustomFluid(cryo::app::AppState& st, std::optional<CustomFluidDraft>& draft) {
  LoopCommit out;
  if (!draft.has_value() || !st.plate.loop.has_value()) return out;
  cryo::app::PlateLoopUI& loop = *st.plate.loop;
  const CustomFluidVerdict v =
      customFluidVerdict(*draft, customFluidAnchorK(loop), loop.pressureManual);
  if (!v.canCommit || !v.spec.has_value()) {
    out.refusal = v.message.value_or("The custom fluid cannot be used.");
    return out;
  }
  if (loop.fluid.has_value() && *loop.fluid == *v.spec) {
    draft.reset();
    return out;
  }
  st.markUserEdit(kEditCoolantLabel);
  loop.fluid = *v.spec;
  st.markPlateInputChanged();
  out.changed = true;
  draft.reset();
  return out;
}

void openCustomFluidEditor(const cryo::app::AppState& st, std::optional<CustomFluidDraft>& draft) {
  if (!st.plate.loop.has_value()) return;
  draft = customFluidDraftFrom(st.plate.loop->fluid);
}

}  // namespace cryostudio::ui
