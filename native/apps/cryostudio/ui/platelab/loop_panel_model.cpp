// ============================================================================================
// loop_panel_model.cpp - pure Loop-of-plates card + results formatting/presentation policy.
// No web twin — D-E13-11. Non-ASCII UI bytes are explicit UTF-8 escapes (the
// results_panel_model.cpp idiom) so the literals are independent of the host source encoding.
// ============================================================================================
#include "ui/platelab/loop_panel_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "coolant_fluid_json.hpp"    // cryo_core src: parseCoolantFluidSpec / coolantFluidSpecToOjson
#include "cryo/app/units.hpp"
#include "cryo/coolant_table.hpp"    // cryo_coolant: coolantLibrary() (CoolProp-free)
#include "secondary_loop_json.hpp"   // cryo_core src: the lines / pump / sink parser and writer
#include "ui/platelab/number_field_model.hpp"  // formatNumberFieldValue (loopFieldShownText)
#include "ui/platelab/plate_warning_codes.hpp"  // kLoopLedineggRisk (ui NOTE 7)

namespace cryostudio::ui {

namespace {

using cryo::app::fmt;
using cryo::app::fmtDeltaP;
using cryo::app::fmtH;
using cryo::app::fmtK;
using cryo::app::fmtMdot;
using cryo::app::fmtP;
using cryo::app::fmtQ;
using cryo::app::fmtT;

const std::string kDelta = "\xCE\x94";        // U+0394 Δ
const std::string kEmDash = "\xE2\x80\x94";   // U+2014 —
const std::string kMiddleDot = "\xC2\xB7";    // U+00B7 ·
const std::string kMultiply = "\xC3\x97";     // U+00D7 ×
const std::string kSeparator = " " + kMiddleDot + " ";

/// The loop card names its cost class above this many stations (the P2 risk register).
constexpr int kLoopCostNoteAbove = 4;
/// "Flow ratio" tones Warning STRICTLY above this (the engine's own info threshold — the
/// warn/info split of LOOP_FLOW_MALDISTRIBUTION stays the engine's).
constexpr double kLoopFlowRatioWarnAbove = 1.5;

PlateResultRow row(std::string label, std::string value,
                   PlateResultTone tone = PlateResultTone::Default,
                   std::optional<std::string> tooltip = std::nullopt, bool chip = false) {
  return PlateResultRow{std::move(label), std::move(value), tone, std::move(tooltip), chip,
                        false};
}

/// Is `code` on this result's warning list? A tooltip may only point at a warning that actually
/// fired (the E12β review A3/UB-2 rule).
bool hasWarning(const std::vector<cryo::SimWarning>& warnings, std::string_view code) {
  for (const cryo::SimWarning& w : warnings) {
    if (std::string_view(w.code) == code) return true;
  }
  return false;
}

/// Branch-major station count of a result.
int stationCount(const cryo::PlateLoopResult& r) {
  int n = 0;
  for (const cryo::PlateLoopBranchResult& b : r.branches) n += static_cast<int>(b.stations.size());
  return n;
}

/// argmax plate.Tmax over ok stations, branch-major; ties keep the LOWEST index; 0 when no
/// station is ok (the hottestLoopStation rule of plate_loop_config.hpp, computed locally so this
/// model links against cryo_app's headers only).
int hottestStation(const cryo::PlateLoopResult& r) {
  int best = -1;
  double bestT = 0.0;
  int flat = 0;
  for (const cryo::PlateLoopBranchResult& b : r.branches) {
    for (const cryo::PlateLoopStationResult& s : b.stations) {
      if (s.plate.ok && (best < 0 || s.plate.Tmax > bestT)) {
        best = flat;
        bestT = s.plate.Tmax;
      }
      ++flat;
    }
  }
  return best < 0 ? 0 : best;
}

std::string exitText(const cryo::CoolantState& state, cryo::LoopPhase phase) {
  if (phase == cryo::LoopPhase::TwoPhase && state.quality.has_value())
    return "x " + fmt(*state.quality, 2);
  return fmtT(state.temperature);
}

}  // namespace

std::string loopTopologyLabel(int branches, int stationsPerBranch) {
  const int B = std::max(branches, 1);
  const int S = std::max(stationsPerBranch, 1);
  const int N = B * S;
  const char* kind = B == 1 && S == 1 ? "single station"
                     : B == 1         ? "series"
                     : S == 1         ? "parallel manifold"
                                      : "parallel branches of series stations";
  return std::to_string(B) + " " + kMultiply + " " + std::to_string(S) + " = " +
         std::to_string(N) + (N == 1 ? " station" : " stations") + kSeparator + kind;
}

std::optional<std::string> loopInletReadout(const cryo::app::AppState& st,
                                            cryo::app::LoopInletSource source) {
  if (source != cryo::app::LoopInletSource::FromCycle) return std::nullopt;
  const std::string noCycle =
      "No solved cycle " + kEmDash +
      " the loop inlet cannot be read. Solve the cycle first or pick manual.";
  // The app_state FromCycle rule: loops[0] of an ok cycle result + its state point "4".
  if (!(st.cycleResult && st.cycleResult->ok && !st.cycleResult->loops.empty())) return noCycle;
  const cryo::LoopResult& loop = st.cycleResult->loops[0];
  const cryo::StatePoint* p4 = nullptr;
  for (const cryo::StatePoint& sp : loop.statePoints) {
    if (sp.id == "4") {
      p4 = &sp;
      break;
    }
  }
  if (p4 == nullptr) return noCycle;
  return "from cycle: " + loop.refrigerant + kSeparator + fmtMdot(loop.massFlow) + kSeparator +
         fmtP(p4->P) + kSeparator + "h " + fmtH(p4->h);
}

std::optional<std::string> loopCostNote(int branches, int stationsPerBranch) {
  const int N = std::max(branches, 1) * std::max(stationsPerBranch, 1);
  if (N <= kLoopCostNoteAbove) return std::nullopt;
  return std::to_string(N) + " stations " + kEmDash +
         " every station is a full plate solve, and parallel branches re-solve each split "
         "iteration.";
}

LoopResultsView presentLoopResults(const cryo::PlateLoopResult& result, int selected,
                                   cryo::LoopPhase phase) {
  LoopResultsView view;
  const int B = static_cast<int>(result.branches.size());
  const int S = result.branches.empty() ? 0 : static_cast<int>(result.branches[0].stations.size());
  view.title = "Loop of plates (" + std::to_string(B) + " " + kMultiply + " " +
               std::to_string(S) + ")";

  if (result.ok) {
    view.rows.push_back(row("Total duty", fmtQ(result.totalDuty)));
    view.rows.push_back(row("Common " + kDelta + "P", fmtDeltaP(result.dPCommon)));
    view.rows.push_back(row("Split", result.splitConverged ? "converged" : "not converged",
                            result.splitConverged ? PlateResultTone::Ok : PlateResultTone::Warning,
                            std::to_string(result.splitIterations) + " iterations" + kSeparator +
                                "spread " + fmt(result.spread, 4),
                            true));
    view.rows.push_back(row("Flow ratio", fmt(result.ratio, 2),
                            result.ratio > kLoopFlowRatioWarnAbove ? PlateResultTone::Warning
                                                                   : PlateResultTone::Default,
                            "max / min branch mass flow"));
    if (result.ledinegg) {
      // Name the registry code ONLY when it is actually on the list (review A3/UB-2).
      std::string tooltip = "A branch's " + kDelta + "P fell as its flow rose " + kEmDash +
                            " the split can be multi-valued";
      tooltip += hasWarning(result.warnings, kLoopLedineggRisk)
                     ? " (" + std::string(kLoopLedineggRisk) + ")."
                     : ".";
      view.rows.push_back(row("Ledinegg", "risk", PlateResultTone::Warning, tooltip, true));
    }
    const cryo::CoolantState& mixed = result.mixedExit;
    view.rows.push_back(row("Mixed exit",
                            phase == cryo::LoopPhase::TwoPhase && mixed.quality.has_value()
                                ? "x " + fmt(*mixed.quality, 2) + kSeparator +
                                      fmtT(mixed.temperature)
                                : fmtT(mixed.temperature)));
  } else {
    view.error = result.error.value_or("Unknown error");
  }

  const int N = stationCount(result);
  const int hottest = hottestStation(result);
  view.table.reserve(static_cast<std::size_t>(N));
  view.stationChoices.reserve(static_cast<std::size_t>(N));
  int flat = 0;
  for (const cryo::PlateLoopBranchResult& branch : result.branches) {
    for (const cryo::PlateLoopStationResult& station : branch.stations) {
      const bool failed = !station.plate.ok;
      LoopStationRow r;
      r.id = station.id;
      r.mdotGs = fmt(cryo::app::toGs(branch.mdot), 2);
      r.tIn = fmtT(station.inlet.temperature);
      r.tOut = failed ? kEmDash : exitText(station.outlet, phase);
      r.deltaPKpa = failed ? kEmDash : fmt(cryo::app::toKPa(station.dP), 1);
      r.dutyW = failed ? kEmDash : fmt(station.duty, 0);
      r.tMax = failed ? kEmDash : fmtT(station.plate.Tmax);
      r.failed = failed;
      r.tone = failed ? PlateResultTone::Warning : PlateResultTone::Default;
      view.table.push_back(std::move(r));
      view.stationChoices.push_back(station.id + (flat == hottest ? " (hottest)" : ""));
      ++flat;
    }
  }
  view.selected = N == 0 ? 0 : std::clamp(selected, 0, N - 1);
  view.warnings = result.warnings;
  return view;
}

// ============================================================================================
// E18 2F.2 — the chiller loop: transitions, coolant options, section setters and views.
// ============================================================================================

namespace {

using cryo::app::AppState;
using cryo::app::LoopIssue;
using cryo::app::LoopSection;
using cryo::app::PlateLoopUI;

const std::string kDegC = "\xC2\xB0" "C";     // °C
const std::string kSquared = "\xC2\xB2";      // ²
const std::string kMdot = "\xE1\xB9\x81";     // ṁ
const std::string kEllipsis = "\xE2\x80\xA6";  // …

/// L/min ⇄ m³/s and g/s ⇄ kg/s. Division by the exact factor is correctly rounded, so a typed
/// "30 L/min" stores the same double as the literal 0.0005 (the CLI fixture's value).
constexpr double kLitresPerMinutePerM3s = 60000.0;
constexpr double kGramsPerKg = 1e3;
constexpr double kPaPerKPa = 1e3;
constexpr double kPercent = 100.0;

/// Shown when a value would be dropped on reload and no issue text names it (a fluid number).
const char* const kDroppedOnReload =
    "This value cannot be saved: the design file would drop it when the design is reopened.";

/// The persisted bytes of each sub-object (the design-file writer), "" when absent. Two blocks
/// with the same text write the same file, so this is the setters' "did anything change" test.
std::string fluidText(const std::optional<cryo::CoolantFluidSpec>& f) {
  return f.has_value() ? cryo::coolantFluidSpecToOjson(*f).dump() : std::string();
}
std::string linesText(const std::optional<cryo::SecondaryLinesSpec>& l) {
  return l.has_value() ? cryo::secondaryLinesSpecToOjson(*l).dump() : std::string();
}
std::string pumpText(const std::optional<cryo::PumpSpec>& p) {
  return p.has_value() ? cryo::pumpSpecToOjson(*p).dump() : std::string();
}
std::string sinkText(const std::optional<cryo::SinkSpec>& s) {
  return s.has_value() ? cryo::sinkSpecToOjson(*s).dump() : std::string();
}

/// True IFF `spec` survives a save and a reload unchanged: the writer's text parses back (a
/// non-finite number is written as null, which the parser refuses) and re-writes byte for byte.
template <class Spec, class Write, class Parse>
bool survivesReload(const Spec& spec, Write write, Parse parse) {
  const std::string written = write(spec).dump();
  const nlohmann::ordered_json reread = nlohmann::ordered_json::parse(written, nullptr, false);
  if (reread.is_discarded()) return false;
  const std::optional<Spec> back = parse(reread);
  return back.has_value() && write(*back).dump() == written;
}

/// The first issue of `candidate` in `section` that `current` does not already have. Both lists
/// are taken with a setpoint sink stood in when the block has none, so a line or pump value
/// edited while the chiller loop is off is still named by its issue text.
std::optional<std::string> newIssueText(const PlateLoopUI& current, const PlateLoopUI& candidate,
                                        LoopSection section) {
  const auto withSink = [](PlateLoopUI ui) {
    if (!ui.sink.has_value()) ui.sink = cryo::SinkSpec{cryo::SinkKind::Setpoint, 300.0, {}, {}};
    return ui;
  };
  const std::vector<LoopIssue> before = cryo::app::secondaryLoopIssues(withSink(current), {});
  const std::vector<LoopIssue> after = cryo::app::secondaryLoopIssues(withSink(candidate), {});
  for (const LoopIssue& issue : after) {
    if (issue.section != section) continue;
    if (std::find(before.begin(), before.end(), issue) == before.end()) return issue.text;
  }
  return std::nullopt;
}

/// Why `candidate` cannot be committed over `current`: a sub-object it changes would not survive
/// a save and a reload. Only the changed sub-objects are checked, so a block loaded with a value
/// the panel would refuse (none can be: the parser dropped it) never blocks an unrelated edit.
std::optional<std::string> reloadRefusal(const PlateLoopUI& current, const PlateLoopUI& candidate) {
  const auto refuse = [&](LoopSection section) {
    return newIssueText(current, candidate, section).value_or(kDroppedOnReload);
  };
  if (candidate.fluid.has_value() && fluidText(candidate.fluid) != fluidText(current.fluid) &&
      !survivesReload(*candidate.fluid, cryo::coolantFluidSpecToOjson,
                      [](const nlohmann::ordered_json& j) { return cryo::parseCoolantFluidSpec(j); })) {
    return refuse(LoopSection::Fluid);
  }
  if (candidate.lines.has_value() && linesText(candidate.lines) != linesText(current.lines) &&
      !survivesReload(*candidate.lines, cryo::secondaryLinesSpecToOjson,
                      [](const nlohmann::ordered_json& j) { return cryo::parseSecondaryLinesSpec(j); })) {
    return refuse(LoopSection::Lines);
  }
  if (candidate.pump.has_value() && pumpText(candidate.pump) != pumpText(current.pump) &&
      !survivesReload(*candidate.pump, cryo::pumpSpecToOjson,
                      [](const nlohmann::ordered_json& j) { return cryo::parsePumpSpec(j); })) {
    return refuse(LoopSection::Pump);
  }
  if (candidate.sink.has_value() && sinkText(candidate.sink) != sinkText(current.sink) &&
      !survivesReload(*candidate.sink, cryo::sinkSpecToOjson,
                      [](const nlohmann::ordered_json& j) { return cryo::parseSinkSpec(j); })) {
    return refuse(LoopSection::Chiller);
  }
  return std::nullopt;
}

/// The one write path of every setter: unchanged ⇒ nothing; a value the reload would drop ⇒
/// refused, nothing written or marked; otherwise mark (the open transaction's step label), write
/// and advance plateInputRevision once.
LoopCommit commitLoop(AppState& st, const PlateLoopUI& candidate, const char* label) {
  LoopCommit out;
  const PlateLoopUI& current = *st.plate.loop;
  const bool same = current.source == candidate.source &&
                    current.phaseManual == candidate.phaseManual &&
                    fluidText(current.fluid) == fluidText(candidate.fluid) &&
                    linesText(current.lines) == linesText(candidate.lines) &&
                    pumpText(current.pump) == pumpText(candidate.pump) &&
                    sinkText(current.sink) == sinkText(candidate.sink);
  if (same) return out;
  if (std::optional<std::string> why = reloadRefusal(current, candidate)) {
    out.refusal = std::move(why);
    return out;
  }
  st.markUserEdit(label);
  *st.plate.loop = candidate;
  st.markPlateInputChanged();
  out.changed = true;
  return out;
}

const char* const kEditPumpLabel = "Edit pump";
const char* const kEditLinesLabel = "Edit loop lines";
const char* const kEditChillerLabel = "Edit chiller";

bool sameRow(const cryo::CoolantFluidSpec& a, const cryo::CoolantFluidSpec& b) {
  return a.kind == b.kind && a.name == b.name;
}

std::optional<double> scaled(const std::optional<double>& v, double factor) {
  if (!v.has_value()) return std::nullopt;
  return *v * factor;
}

std::optional<double> celsius(const std::optional<double>& kelvin) {
  if (!kelvin.has_value()) return std::nullopt;
  return cryo::app::toC(*kelvin);
}

LoopNumberField field(std::string label, std::string unit, std::optional<double> value,
                      int digits) {
  return LoopNumberField{std::move(label), std::move(unit), value, digits};
}

std::vector<std::string> issuesIn(const std::vector<LoopIssue>& issues, LoopSection section) {
  std::vector<std::string> out;
  for (const LoopIssue& issue : issues) {
    if (issue.section == section) out.push_back(issue.text);
  }
  return out;
}

std::optional<cryo::SecondaryLineSpec>& lineAt(PlateLoopUI& ui, LoopLineEnd end) {
  return end == LoopLineEnd::Supply ? ui.lines->supply : ui.lines->ret;
}

const char* lineName(LoopLineEnd end) { return end == LoopLineEnd::Supply ? "supply" : "return"; }

std::string fluidHint(const std::optional<cryo::CoolantFluidSpec>& fluid) {
  if (!fluid.has_value()) {
    return "No fluid object: the loop takes the HEOS liquid named by the inlet fluid. Pick a row "
           "to make the coolant explicit.";
  }
  switch (fluid->kind) {
    case cryo::CoolantFluidKind::CoolProp:
      return "CoolProp HEOS liquid, sampled by temperature at the loop pressure.";
    case cryo::CoolantFluidKind::Incomp:
      return fluid->massFraction.has_value()
                 ? "CoolProp incompressible solution fit; the freeze point and the fitted "
                   "mass-fraction range are read from CoolProp at run time."
                 : "CoolProp incompressible fluid fit (a pure fluid: no mass fraction).";
    case cryo::CoolantFluidKind::Library:
      return "Native knot table from the coolant library.";
    case cryo::CoolantFluidKind::Custom:
      return "Custom constants and slopes about T0.";
  }
  return "";
}

LoopLineView presentLine(const std::optional<cryo::SecondaryLinesSpec>& lines, LoopLineEnd end) {
  const bool supply = end == LoopLineEnd::Supply;
  LoopLineView view;
  view.title = supply ? "Supply line" : "Return line";
  view.addButton = supply ? "Add supply line" : "Add return line";
  view.removeButton = supply ? "Remove supply line" : "Remove return line";
  std::optional<cryo::SecondaryLineSpec> line;
  if (lines.has_value()) line = supply ? lines->supply : lines->ret;
  view.present = line.has_value();
  view.length = field("Length", "m", line ? std::optional<double>(line->line.length) : std::nullopt, 2);
  view.innerDiameter = field("Inner diameter", "mm",
      line ? std::optional<double>(cryo::app::toMm(line->line.innerDiameter)) : std::nullopt, 1);
  view.bends = field("Bends", "", line ? std::optional<double>(line->line.bendCount) : std::nullopt, 0);
  view.heatGain = field("Heat gain", "W", line ? line->line.heatGain : std::nullopt, 1);
  view.ambientUA = field("Ambient UA", "W/K", line ? line->uaAmbient : std::nullopt, 2);
  view.ambientT = field("Ambient temperature", kDegC, line ? celsius(line->tAmbient) : std::nullopt, 1);
  return view;
}

}  // namespace

std::string chillerLoopToggleTooltip() {
  return "Close the loop through a chiller: a pump, supply and return lines and a sink (a "
         "setpoint, an evaporator UA or the Builder cycle). The coolant is a single-phase "
         "liquid, and the refrigerant inlet fields are not used.";
}

std::string chillerLoopDisabledNotice() {
  return "Inlet left single-phase manual; Ctrl+Z restores it.";
}

void enableChillerLoop(PlateLoopUI& ui, std::optional<cryo::SinkSpec>& stash) {
  if (ui.sink.has_value()) return;
  if (stash.has_value()) {
    ui.sink = std::move(stash);
    stash.reset();
  } else {
    cryo::SinkSpec sink;
    sink.kind = cryo::SinkKind::Setpoint;
    sink.supplyT = ui.temperatureManual;
    ui.sink = sink;
  }
  if (!ui.fluid.has_value()) {
    cryo::CoolantFluidSpec water;
    water.kind = cryo::CoolantFluidKind::CoolProp;
    water.name = "Water";
    ui.fluid = water;
  }
  if (!ui.pump.has_value()) {
    cryo::PumpSpec pump;
    pump.kind = cryo::PumpKind::FixedFlow;
    pump.mdot = ui.mdotManual;
    ui.pump = pump;
  }
  ui.source = cryo::app::LoopInletSource::Manual;
  ui.phaseManual = cryo::LoopPhase::SinglePhase;
}

void disableChillerLoop(PlateLoopUI& ui, std::optional<cryo::SinkSpec>& stash) {
  if (!ui.sink.has_value()) return;
  stash = std::move(ui.sink);
  ui.sink.reset();
}

LoopCommit setChillerLoop(AppState& st, std::optional<cryo::SinkSpec>& stash, bool on) {
  if (!st.plate.loop.has_value() || cryo::app::loopHasSecondary(*st.plate.loop) == on) return {};
  PlateLoopUI candidate = *st.plate.loop;
  std::optional<cryo::SinkSpec> nextStash = stash;
  if (on) {
    enableChillerLoop(candidate, nextStash);
  } else {
    disableChillerLoop(candidate, nextStash);
  }
  LoopCommit out = commitLoop(st, candidate, on ? kEnableChillerLoopLabel : kDisableChillerLoopLabel);
  if (!out.changed) return out;
  stash = std::move(nextStash);
  if (!on) out.notice = chillerLoopDisabledNotice();
  return out;
}

std::vector<LoopCoolantOption> loopCoolantOptions() {
  std::vector<LoopCoolantOption> out;
  for (const cryo::CoolantLibraryEntry& e : cryo::coolantLibrary()) {
    LoopCoolantOption o;
    o.label = e.label;
    o.spec.kind = e.kind;
    o.spec.name = e.name;
    if (e.solution) o.spec.massFraction = kLoopDefaultMassFraction;
    out.push_back(std::move(o));
  }
  return out;
}

std::string loopCoolantCustomRow() { return "Custom" + kEllipsis; }

std::string loopCoolantLabel(const PlateLoopUI& ui) {
  if (!ui.fluid.has_value()) return ui.fluidManual + " (legacy: taken from the inlet name)";
  const cryo::CoolantFluidSpec& fluid = *ui.fluid;
  if (fluid.kind == cryo::CoolantFluidKind::Custom) {
    return "Custom: " + fluid.label.value_or("unnamed fluid");
  }
  for (const cryo::CoolantLibraryEntry& e : cryo::coolantLibrary()) {
    if (e.kind == fluid.kind && e.name == fluid.name) return e.label;
  }
  return cryo::coolantFluidName(fluid);
}

LoopCommit selectLoopCoolant(AppState& st, const LoopCoolantOption& option) {
  if (!st.plate.loop.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  if (candidate.fluid.has_value() && sameRow(*candidate.fluid, option.spec)) return {};
  candidate.fluid = option.spec;
  return commitLoop(st, candidate, kEditCoolantLabel);
}

LoopCommit setLoopCoolantMassFraction(AppState& st, double percent) {
  if (!st.plate.loop.has_value() || !st.plate.loop->fluid.has_value() ||
      st.plate.loop->fluid->kind != cryo::CoolantFluidKind::Incomp ||
      !st.plate.loop->fluid->massFraction.has_value()) {
    return {};
  }
  if (!(std::isfinite(percent) && percent > 0.0 && percent < kPercent)) {
    LoopCommit out;
    out.refusal = "mass fraction must lie between 0 and 100 %";
    return out;
  }
  PlateLoopUI candidate = *st.plate.loop;
  candidate.fluid->massFraction = percent / kPercent;
  return commitLoop(st, candidate, kEditCoolantLabel);
}

LoopCommit addLoopPump(AppState& st) {
  if (!st.plate.loop.has_value() || st.plate.loop->pump.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  cryo::PumpSpec pump;
  pump.kind = cryo::PumpKind::FixedFlow;
  pump.mdot = candidate.mdotManual;
  candidate.pump = pump;
  return commitLoop(st, candidate, "Add pump");
}

LoopCommit setLoopPumpKind(AppState& st, cryo::PumpKind kind) {
  if (!st.plate.loop.has_value() || !st.plate.loop->pump.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  candidate.pump->kind = kind;
  return commitLoop(st, candidate, kEditPumpLabel);
}

LoopCommit setLoopPumpNumber(AppState& st, LoopPumpField which, std::optional<double> value) {
  if (!st.plate.loop.has_value() || !st.plate.loop->pump.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  cryo::PumpSpec& pump = *candidate.pump;
  switch (which) {
    case LoopPumpField::VolumeFlow:
      pump.volumeFlow = value.has_value() ? std::optional<double>(*value / kLitresPerMinutePerM3s)
                                          : std::nullopt;
      if (value.has_value()) pump.mdot.reset();
      break;
    case LoopPumpField::Mdot:
      pump.mdot = value.has_value() ? std::optional<double>(*value / kGramsPerKg) : std::nullopt;
      if (value.has_value()) pump.volumeFlow.reset();
      break;
    case LoopPumpField::A0: pump.a0 = scaled(value, kPaPerKPa); break;
    case LoopPumpField::A1: pump.a1 = value; break;
    case LoopPumpField::A2: pump.a2 = value; break;
    case LoopPumpField::Efficiency: pump.efficiency = value; break;
  }
  return commitLoop(st, candidate, kEditPumpLabel);
}

LoopCommit setLoopPumpHeatToFluid(AppState& st, bool on) {
  if (!st.plate.loop.has_value() || !st.plate.loop->pump.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  candidate.pump->heatToFluid = on ? std::optional<bool>(true) : std::nullopt;
  return commitLoop(st, candidate, kEditPumpLabel);
}

LoopCommit addLoopLine(AppState& st, LoopLineEnd end) {
  if (!st.plate.loop.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  if (!candidate.lines.has_value()) candidate.lines = cryo::SecondaryLinesSpec{};
  std::optional<cryo::SecondaryLineSpec>& line = lineAt(candidate, end);
  if (line.has_value()) return {};
  cryo::SecondaryLineSpec fresh;
  fresh.line.length = kLoopDefaultLineLengthM;
  fresh.line.innerDiameter = kLoopDefaultLineDiameterM;
  line = fresh;
  return commitLoop(st, candidate,
                    end == LoopLineEnd::Supply ? "Add supply line" : "Add return line");
}

LoopCommit removeLoopLine(AppState& st, LoopLineEnd end) {
  if (!st.plate.loop.has_value() || !st.plate.loop->lines.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  std::optional<cryo::SecondaryLineSpec>& line = lineAt(candidate, end);
  if (!line.has_value()) return {};
  line.reset();
  if (!candidate.lines->supply.has_value() && !candidate.lines->ret.has_value()) {
    candidate.lines.reset();
  }
  return commitLoop(st, candidate,
                    end == LoopLineEnd::Supply ? "Remove supply line" : "Remove return line");
}

LoopCommit setLoopLineNumber(AppState& st, LoopLineEnd end, LoopLineField which,
                             std::optional<double> value) {
  if (!st.plate.loop.has_value() || !st.plate.loop->lines.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  std::optional<cryo::SecondaryLineSpec>& line = lineAt(candidate, end);
  if (!line.has_value()) return {};
  const std::string name = lineName(end);
  switch (which) {
    case LoopLineField::Length:
      if (!value.has_value()) {
        LoopCommit out;
        out.refusal = name + " line length must be zero or more (m)";
        return out;
      }
      line->line.length = *value;
      break;
    case LoopLineField::InnerDiameter:
      if (!value.has_value()) {
        LoopCommit out;
        out.refusal = name + " line inner diameter must be positive (m)";
        return out;
      }
      line->line.innerDiameter = cryo::app::fromMm(*value);
      break;
    case LoopLineField::Bends: line->line.bendCount = value.value_or(0.0); break;
    case LoopLineField::HeatGain: line->line.heatGain = value; break;
    case LoopLineField::AmbientUA: line->uaAmbient = value; break;
    case LoopLineField::AmbientT:
      line->tAmbient = value.has_value() ? std::optional<double>(cryo::app::fromC(*value))
                                         : std::nullopt;
      break;
  }
  return commitLoop(st, candidate, kEditLinesLabel);
}

LoopCommit setLoopSinkKind(AppState& st, cryo::SinkKind kind) {
  if (!st.plate.loop.has_value() || !st.plate.loop->sink.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  candidate.sink->kind = kind;
  return commitLoop(st, candidate, kEditChillerLabel);
}

LoopCommit setLoopSinkNumber(AppState& st, LoopSinkField which, std::optional<double> value) {
  if (!st.plate.loop.has_value() || !st.plate.loop->sink.has_value()) return {};
  PlateLoopUI candidate = *st.plate.loop;
  cryo::SinkSpec& sink = *candidate.sink;
  const auto kelvin = [](const std::optional<double>& c) {
    return c.has_value() ? std::optional<double>(cryo::app::fromC(*c)) : std::nullopt;
  };
  switch (which) {
    case LoopSinkField::SupplyT: sink.supplyT = kelvin(value); break;
    case LoopSinkField::UA: sink.UA = value; break;
    case LoopSinkField::Tsat: sink.Tsat = kelvin(value); break;
  }
  return commitLoop(st, candidate, kEditChillerLabel);
}

LoopChillerCardView presentLoopChillerCard(const AppState& st) {
  LoopChillerCardView view;
  view.toggleLabel = kChillerLoopToggleLabel;
  view.toggleTooltip = chillerLoopToggleTooltip();
  view.pressureLabel = "Loop inlet pressure";
  if (!st.plate.loop.has_value()) return view;
  const PlateLoopUI& loop = *st.plate.loop;
  view.chillerOn = cryo::app::loopHasSecondary(loop);
  if (!view.chillerOn) {
    if (loop.fluid.has_value() || loop.lines.has_value() || loop.pump.has_value()) {
      view.ignoredNote =
          "Fluid, pump and lines are kept but ignored: without a chiller the loop runs on the "
          "inlet values. Turn the chiller loop on to use them.";
    }
    return view;
  }
  view.hideInletFields = true;
  view.pressureLabel = "Pump discharge pressure";
  view.datumNote =
      "Authored inlet values kept, not used: the chiller sets the supply temperature and the "
      "pump sets the flow. The pressure is the loop's datum, read at the pump discharge.";
  const std::vector<LoopIssue> issues = st.secondaryLoopIssues();

  // ---- Fluid
  {
    LoopFluidSectionView& f = view.fluid;
    f.title = "Fluid";
    f.comboLabel = loopCoolantLabel(loop);
    const std::vector<LoopCoolantOption> options = loopCoolantOptions();
    for (std::size_t i = 0; i < options.size(); ++i) {
      f.options.push_back(options[i].label);
      if (f.selected < 0 && loop.fluid.has_value() && sameRow(*loop.fluid, options[i].spec)) {
        f.selected = static_cast<int>(i);
      }
    }
    f.customRow = loopCoolantCustomRow();
    f.showMassFraction = loop.fluid.has_value() &&
                         loop.fluid->kind == cryo::CoolantFluidKind::Incomp &&
                         loop.fluid->massFraction.has_value();
    f.massFraction = field("Mass fraction", "%",
                           f.showMassFraction ? scaled(loop.fluid->massFraction, kPercent)
                                              : std::nullopt,
                           1);
    f.massFraction.clearable = false;  // the fraction setter takes no "clear"
    f.hint = fluidHint(loop.fluid);
    if (!loop.fluid.has_value() || loop.fluid->kind == cryo::CoolantFluidKind::CoolProp) {
      f.notes.push_back(
          "HEOS liquids have no freeze guard: no freeze point is known, so no freeze advisory "
          "appears.");
    }
    if (!st.plate.channels.enabled) {
      f.notes.push_back(
          "E0 stations keep their authored hCoolant: the loop sets each station's coolant "
          "temperature, not its heat-transfer coefficient.");
    } else {
      cryo::CoolantFluidSpec loopFluid;
      if (loop.fluid.has_value()) {
        loopFluid = *loop.fluid;
      } else {
        loopFluid.name = loop.fluidManual;
      }
      const cryo::CoolantFluidSpec channelsFluid =
          st.plate.channels.fluid.value_or(cryo::CoolantFluidSpec{});
      if (!(loopFluid == channelsFluid)) {
        f.notes.push_back(
            "The Channels card names another fluid: the loop fluid wins at every station.");
      }
    }
    f.issues = issuesIn(issues, LoopSection::Fluid);
  }

  // ---- Pump
  {
    LoopPumpSectionView& p = view.pump;
    p.title = "Pump";
    p.present = loop.pump.has_value();
    p.addButton = "Add pump";
    p.kindChoices = {"Fixed flow", "Pump curve"};
    if (!p.present) {
      p.absentNote = "No pump object: fixed flow at the inlet mass flow (" +
                     cryo::app::fmtMdot(loop.mdotManual) + ").";
    }
    const bool curve = p.present && loop.pump->kind == cryo::PumpKind::Curve;
    p.kindSelected = curve ? 1 : 0;
    p.volumeFlow = field("Flow", "L/min",
                         p.present ? scaled(loop.pump->volumeFlow, kLitresPerMinutePerM3s)
                                   : std::nullopt,
                         2);
    p.mdot = field("Mass flow", "g/s",
                   p.present ? scaled(loop.pump->mdot, kGramsPerKg) : std::nullopt, 2);
    p.flowNote =
        curve ? "Optional: a flow seeds the search for the operating point; without one the "
                "inlet mass flow seeds it."
              : "Give the flow in L/min or in g/s, not both. L/min is converted once, at the "
                "coolant's density at the anchor temperature.";
    p.showCurve = curve;
    p.showHeatToFluid = curve || (p.present && loop.pump->heatToFluid.value_or(false));
    p.a0 = field("Shutoff head a0", "kPa", p.present ? scaled(loop.pump->a0, 1.0 / kPaPerKPa)
                                                     : std::nullopt, 2);
    p.a1 = field("a1", "Pa/(kg/s)", p.present ? loop.pump->a1 : std::nullopt, 2);
    p.a2 = field("a2", "Pa/(kg/s)" + kSquared, p.present ? loop.pump->a2 : std::nullopt, 2);
    p.efficiency = field("Efficiency", "", p.present ? loop.pump->efficiency : std::nullopt, 2);
    p.curveNote = "Pump head " + kDelta + "P = a0 + a1" + kMiddleDot + kMdot + " + a2" +
                  kMiddleDot + kMdot + kSquared + ", with " + kMdot +
                  " in kg/s (the stored form); a1 and a2 are 0 or negative.";
    p.heatToFluidLabel = "Pump heat goes into the fluid";
    p.heatToFluid = p.present && loop.pump->heatToFluid.value_or(false);
    p.issues = issuesIn(issues, LoopSection::Pump);
  }

  // ---- Lines
  {
    LoopLinesSectionView& l = view.lines;
    l.title = "Lines";
    l.supply = presentLine(loop.lines, LoopLineEnd::Supply);
    l.ret = presentLine(loop.lines, LoopLineEnd::Return);
    l.hint = "Supply runs from the pump to the plates, return from the plates to the chiller. "
             "Each line's " + kDelta + "P uses the coolant's properties at its mean temperature.";
    l.issues = issuesIn(issues, LoopSection::Lines);
  }

  // ---- Chiller
  {
    LoopChillerSectionView& c = view.chiller;
    const cryo::SinkSpec& sink = *loop.sink;
    c.title = "Chiller";
    c.kindChoices = {"Setpoint", "Evaporator UA", "From Builder cycle"};
    c.kindSelected = sink.kind == cryo::SinkKind::Setpoint       ? 0
                     : sink.kind == cryo::SinkKind::EvaporatorUA ? 1
                                                                 : 2;
    c.showSupplyT = sink.kind == cryo::SinkKind::Setpoint;
    c.supplyT = field("Supply temperature", kDegC, celsius(sink.supplyT), 1);
    c.showUA = sink.kind == cryo::SinkKind::EvaporatorUA;
    c.UA = field("Evaporator UA", "W/K", sink.UA, 1);
    c.Tsat = field("Saturation temperature", kDegC, celsius(sink.Tsat), 1);
    if (sink.kind == cryo::SinkKind::FromCycle) {
      c.fromCycleNote =
          "The Builder's thermal Evaporator part is the chiller: the cycle is re-solved at each "
          "closure step with the loop's return temperature and flow capacity.";
    }
    c.issues = issuesIn(issues, LoopSection::Chiller);
  }
  return view;
}

LoopApplyButtonsView presentLoopApplyButtons(const std::optional<PlateLoopUI>& loop) {
  LoopApplyButtonsView view;
  view.dxApplyLabel = "Apply loop duty + " + kDelta + "P to loop";
  view.evaporatorApplyLabel = "Apply return T and " + kMdot + kMiddleDot + "cp to Evaporator part";
  view.evaporatorApplyTooltip =
      "Writes the loop's return temperature and " + kMdot + kMiddleDot +
      "cp into the Builder's Evaporator part (medium inlet T and flow capacity); solve the cycle "
      "again afterwards. The --apply-loop-to-evaporator flag does the same without the window.";
  const bool secondary = loop.has_value() && cryo::app::loopHasSecondary(*loop);
  view.showDxApply = !secondary;
  view.showEvaporatorApply = secondary && loop->sink->kind != cryo::SinkKind::Setpoint;
  return view;
}

std::string loopFieldShownText(const LoopNumberField& field) {
  return field.value.has_value() ? formatNumberFieldValue(*field.value, field.digits)
                                 : std::string();
}

LoopFieldBlur resolveLoopFieldBlur(std::string_view raw, std::string_view shown,
                                   const LoopNumberField& field) {
  if (raw == shown) return {};
  std::size_t first = 0;
  while (first < raw.size() && (raw[first] == ' ' || raw[first] == '\t')) ++first;
  if (first == raw.size()) {
    if (!field.value.has_value()) return {};
    if (!field.clearable) return {LoopFieldBlurKind::Invalid, std::nullopt};
    return {LoopFieldBlurKind::Clear, std::nullopt};
  }
  const std::string text(raw.substr(first));
  const char* begin = text.c_str();
  char* end = nullptr;
  const double parsed = std::strtod(begin, &end);
  if (end == begin || !std::isfinite(parsed)) return {LoopFieldBlurKind::Invalid, std::nullopt};
  return {LoopFieldBlurKind::Commit, parsed};
}

cryo::PumpKind loopPumpKindAt(int index) {
  return index == 1 ? cryo::PumpKind::Curve : cryo::PumpKind::FixedFlow;
}

cryo::SinkKind loopSinkKindAt(int index) {
  switch (index) {
    case 1: return cryo::SinkKind::EvaporatorUA;
    case 2: return cryo::SinkKind::FromCycle;
    default: return cryo::SinkKind::Setpoint;
  }
}

void recordLoopCommit(std::optional<LoopCardMessage>& slot, const LoopCommit& commit,
                      std::uint64_t revisionAfter) {
  if (commit.refusal.has_value()) {
    slot = LoopCardMessage{*commit.refusal, true, revisionAfter};
  } else if (commit.notice.has_value()) {
    slot = LoopCardMessage{*commit.notice, false, revisionAfter};
  } else if (commit.changed) {
    slot.reset();
  }
}

std::optional<LoopCardMessage> visibleLoopCardMessage(const std::optional<LoopCardMessage>& slot,
                                                      std::uint64_t revisionNow) {
  if (slot.has_value() && slot->revision == revisionNow) return slot;
  return std::nullopt;
}

// ============================================================================================
// E18 2F.5 — the coolant property preview
// ============================================================================================

std::optional<CoolantPreviewRequest> coolantPreviewRequest(const cryo::app::AppState& st) {
  if (!st.plate.loop.has_value()) return std::nullopt;
  const PlateLoopUI& loop = *st.plate.loop;
  if (!loop.sink.has_value()) return std::nullopt;
  CoolantPreviewRequest request;
  // The prep's rule (preparePlateLoopRun): the loop's own fluid object, else the HEOS liquid
  // named by the inlet fluid.
  if (loop.fluid.has_value()) {
    request.fluid = *loop.fluid;
  } else {
    request.fluid = cryo::CoolantFluidSpec{};
    request.fluid.name = loop.fluidManual;
  }
  request.pressure = loop.pressureManual;
  // The anchor rule of AppState::effectiveLoopInlet: the setpoint, the evaporator Tsat, or the
  // solved cycle's Te for a fromCycle sink (the manual temperature when the sink has none).
  std::optional<double> anchor;
  switch (loop.sink->kind) {
    case cryo::SinkKind::Setpoint:
      request.anchor = CoolantPreviewAnchor::Setpoint;
      anchor = loop.sink->supplyT.value_or(loop.temperatureManual);
      break;
    case cryo::SinkKind::EvaporatorUA:
      request.anchor = CoolantPreviewAnchor::EvaporatorTsat;
      anchor = loop.sink->Tsat.value_or(loop.temperatureManual);
      break;
    case cryo::SinkKind::FromCycle:
      request.anchor = CoolantPreviewAnchor::SolvedCycleTe;
      if (st.cycleResult && st.cycleResult->ok && !st.cycleResult->loops.empty()) {
        anchor = st.cycleResult->loops[0].Te;
      }
      break;
  }
  if (!anchor.has_value() || !std::isfinite(*anchor) || *anchor <= 0) return std::nullopt;
  if (!std::isfinite(request.pressure) || request.pressure <= 0) return std::nullopt;
  request.anchorK = *anchor;
  return request;
}

namespace {

const char* previewAnchorName(CoolantPreviewAnchor anchor) {
  switch (anchor) {
    case CoolantPreviewAnchor::Setpoint: return "the chiller setpoint";
    case CoolantPreviewAnchor::EvaporatorTsat: return "the evaporator saturation temperature Tsat";
    case CoolantPreviewAnchor::SolvedCycleTe: return "the solved cycle Te";
  }
  return "the chiller setpoint";
}

std::string capitalized(std::string text) {
  if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') text[0] = static_cast<char>(text[0] - 32);
  return text;
}

}  // namespace

LoopCoolantPreviewView presentLoopCoolantPreview(const std::optional<CoolantPreviewRequest>& current,
                                                 const CoolantPreviewState& state) {
  LoopCoolantPreviewView view;
  if (!current.has_value()) return view;
  view.show = true;
  const std::string anchorName = previewAnchorName(current->anchor);
  view.title = "Properties at " + anchorName;
  view.anchorLine = fmtT(current->anchorK, 2) + ", " + fmtP(current->pressure, 2);
  if (current->anchor == CoolantPreviewAnchor::SolvedCycleTe) {
    view.anchorNote =
        "Read at the solved cycle Te, which is not the run anchor: the run anchors at its own "
        "estimate of the coupled evaporating temperature minus a margin, so its properties "
        "differ.";
  }
  // Only the preview of exactly this request is shown; anything else waits (never stale numbers).
  if (!(state.wanted == current) || !state.shown.has_value() ||
      !(state.shown->fluid == current->fluid && state.shown->pressure == current->pressure &&
        state.shown->anchorK == current->anchorK)) {
    view.pendingNote = state.workerBusy ? "The property preview updates after the current run."
                                        : "Reading properties\xE2\x80\xA6";
    return view;
  }
  const CoolantPreview& p = *state.shown;
  if (p.unavailable.has_value()) {
    view.messages.push_back(*p.unavailable);
    return view;
  }
  if (p.knot.has_value()) {
    const CoolantPreviewKnot& k = *p.knot;
    if (k.T != current->anchorK) {
      view.rows.push_back({"Sampled at", fmtT(k.T, 2) + " (the floor of the fluid's usable range)"});
    }
    view.rows.push_back({"Density", fmt(k.rho, 1) + " kg/m\xC2\xB3"});
    view.rows.push_back({"Specific heat cp", fmt(k.cp / 1000.0, 3) + " kJ/(kg\xC2\xB7K)"});
    view.rows.push_back({"Viscosity", fmt(k.mu * 1000.0, 3) + " mPa\xC2\xB7s"});
    view.rows.push_back({"Conductivity", fmt(k.k, 4) + " W/(m\xC2\xB7K)"});
    view.rows.push_back({"Freezing point", p.freezeT.has_value()
                                               ? fmtT(*p.freezeT, 2)
                                               : std::string("not known (no freeze guard)")});
    if (p.ceilingT.has_value() && std::isfinite(*p.ceilingT)) {
      view.rows.push_back({"Validity ceiling", fmtT(*p.ceilingT, 2)});
    }
  }
  if (p.freezeT.has_value()) {
    const double margin = current->anchorK - *p.freezeT;
    if (current->anchorK <= *p.freezeT) {
      if (current->anchor == CoolantPreviewAnchor::SolvedCycleTe) {
        // The run does not anchor a fromCycle loop at the solved Te (it uses its own estimate minus
        // a margin), so it may still run: do not claim that Run refuses it.
        view.advisory = capitalized(anchorName) + " " + fmtT(current->anchorK, 2) +
                        " is at or below the freezing point " + fmtT(*p.freezeT, 2) +
                        ": Run refuses the loop if its own evaporator anchor is also there "
                        "(COOLANT_BELOW_FREEZE).";
      } else {
        view.advisory = capitalized(anchorName) + " " + fmtT(current->anchorK, 2) +
                        " is at or below the freezing point " + fmtT(*p.freezeT, 2) +
                        ": Run refuses it (COOLANT_BELOW_FREEZE).";
      }
      view.advisoryCritical = true;
    } else if (margin < cryo::kCoolantFreezeMarginK) {
      view.advisory = "Within " + fmt(cryo::kCoolantFreezeMarginK, 0) +
                      " K of freezing: " + anchorName + " sits " + fmt(margin, 2) +
                      " K above the freezing point. The run warns COOLANT_FREEZE_MARGIN when a "
                      "loop state falls inside this band.";
    }
  }
  for (const cryo::SimWarning& w : p.rows) view.messages.push_back(w.code + ": " + w.message);
  return view;
}

// ============================================================================================
// E18 2F.6 — the chiller loop's results, the ΔP bar, the pump-curve plot and the Apply status.
// ============================================================================================

namespace {

constexpr double kLitresPerM3 = 1e3;
/// Headroom above the largest plotted ΔP and past the operating flow on the curve plot.
constexpr double kCurvePlotHeadroom = 1.1;
/// Without a runout (a flat curve) the plot spans twice the operating flow.
constexpr double kCurvePlotSpanWithoutRunout = 2.0;
/// A runout at or below the operating flow (not a valid run) still shows the point.
constexpr double kCurvePlotMinSpan = 1.25;

std::string watts1(double w) { return fmt(w, 1) + " W"; }

std::string reynoldsText(double re) { return re > 0 ? fmt(re, 0) : kEmDash; }

}  // namespace

std::string fmtLoopDeltaP(double pascals) {
  if (std::isfinite(pascals) && std::abs(pascals) < 999.95) {
    // E18 2D.8 (phase-2 review notes): a value that rounds to zero prints without a sign.
    std::string s = fmt(pascals, 1);
    if (!s.empty() && s[0] == '-' && s.find_first_of("123456789") == std::string::npos) s.erase(0, 1);
    return s + " Pa";
  }
  return fmtDeltaP(pascals);
}

std::optional<LoopSecondaryResultsView> presentLoopSecondaryResults(
    const cryo::PlateLoopResult& result, const std::optional<cryo::PumpSpec>& pump,
    bool resultCurrent) {
  if (!result.secondary.has_value()) return std::nullopt;
  const cryo::SecondaryLoopResult& s = *result.secondary;
  LoopSecondaryResultsView view;
  view.title = "Chiller loop";

  view.rows.push_back(row("Supply T", fmtT(s.supply.temperature, 2), PlateResultTone::Default,
                          "Into the plate manifold, after the pump and the supply line."));
  view.rows.push_back(row("Return T", fmtT(s.ret.temperature, 2), PlateResultTone::Default,
                          "Into the chiller, after the return line."));
  view.rows.push_back(row("Chiller outlet T", fmtT(s.chillerOut.temperature, 2),
                          PlateResultTone::Default, "Out of the chiller: the pump suction."));
  view.rows.push_back(row("Coolant " + kMdot, fmtMdot(s.mdot, 1)));
  view.rows.push_back(row("Chiller duty", watts1(s.sinkDuty), PlateResultTone::Default,
                          "Heat the chiller removes: the plate duty plus the line heat gains (plus "
                          "the pump heat when the pump heats the fluid)."));
  view.rows.push_back(row("Pump " + kDelta + "P", fmtLoopDeltaP(s.pumpDP), PlateResultTone::Default,
                          "The rise the pump supplies: supply line + plates + return line."));
  view.rows.push_back(row("Pump power", watts1(s.pumpShaftW), PlateResultTone::Default,
                          "Shaft power (hydraulic " + watts1(s.pumpHydraulicW) +
                              " over the pump efficiency)."));
  view.rows.push_back(row("Line heat gain",
                          "supply " + watts1(s.lineHeatGain.supply) + kSeparator + "return " +
                              watts1(s.lineHeatGain.ret),
                          PlateResultTone::Default,
                          "Heat into the coolant from the ambient and the authored gain; negative is "
                          "a loss to the ambient."));
  // The engine decides the regime (secondary_lines' LINE_LAMINAR rule); the panel only reads it.
  const bool laminar = s.laminar.supply || s.laminar.ret;
  view.rows.push_back(row("Reynolds",
                          "supply " + reynoldsText(s.reynolds.supply) + kSeparator + "return " +
                              reynoldsText(s.reynolds.ret),
                          laminar ? PlateResultTone::Warning : PlateResultTone::Default,
                          laminar ? std::string("A line runs laminar (LINE_LAMINAR): its heat "
                                                "transfer and pressure drop follow the laminar "
                                                "laws.")
                                  : std::string("At each line's mean temperature; " + kEmDash +
                                                " means no line.")));
  view.rows.push_back(row("Inventory", fmt(s.inventory.totalMass, 2) + " kg",
                          PlateResultTone::Default,
                          "Coolant in the lines " + fmt(s.inventory.lineVolume * kLitresPerM3, 2) +
                              " L" + kSeparator + "in the plates " +
                              fmt(s.inventory.plateVolume * kLitresPerM3, 2) +
                              " L (0 for uniform-h stations)."));
  if (s.freezeMarginK.has_value()) {
    const double margin = *s.freezeMarginK;
    view.rows.push_back(row(
        "Freeze margin", fmtK(margin, 2),
        margin <= 0                             ? PlateResultTone::Critical
        : margin < cryo::kCoolantFreezeMarginK ? PlateResultTone::Warning
                                                : PlateResultTone::Default,
        "Coldest loop temperature above the freezing point" +
            (s.freezeT.has_value() ? " " + fmtT(*s.freezeT, 2) : std::string()) +
            "; the run warns inside " + fmt(cryo::kCoolantFreezeMarginK, 0) + " K."));
  } else {
    view.rows.push_back(row("Freeze margin", "not known (no freeze guard)",
                            PlateResultTone::Default,
                            "HEOS liquids have no freeze guard: the table knows no freezing "
                            "point, so no margin is checked."));
  }
  view.rows.push_back(row("Closure", s.closureConverged ? "converged" : "not converged",
                          s.closureConverged ? PlateResultTone::Ok : PlateResultTone::Warning,
                          std::to_string(s.closureIterations) +
                              (s.closureIterations == 1 ? " loop evaluation" : " loop evaluations"),
                          true));
  if (s.cycle.has_value()) {
    view.rows.push_back(row("Cycle Te", fmtT(s.cycle->Te, 2), PlateResultTone::Default,
                            "The evaporating temperature the chiller outlet cannot undercut."));
    view.rows.push_back(row("Cycle Qevap", watts1(s.cycle->Qevap)));
    view.rows.push_back(row("Cycle COP", cryo::app::fmtCOP(s.cycle->COP), PlateResultTone::Default,
                            std::to_string(s.cycle->cycleSolves) +
                                (s.cycle->cycleSolves == 1 ? " cycle solve" : " cycle solves")));
  }
  if (s.sinkCapacityRate.has_value())
    view.rows.push_back(row("Medium " + kMdot + kMiddleDot + "cp", cryo::app::fmtUA(*s.sinkCapacityRate, 1),
                            PlateResultTone::Default,
                            "The capacity rate the Evaporator Apply writes into the Builder part."));
  if (s.sinkEffectiveness.has_value())
    view.rows.push_back(row("Effectiveness", fmt(*s.sinkEffectiveness, 3)));
  if (s.closureResidualK.has_value())
    view.rows.push_back(row("Closure residual", fmtK(*s.closureResidualK, 4)));
  if (s.pumpHeatW.has_value())
    view.rows.push_back(row("Pump heat to fluid", watts1(*s.pumpHeatW)));

  // The stacked ΔP bar: supply line, plates (dPCommon), return line.
  {
    const double parts[3] = {s.lineDrops.supply, result.dPCommon, s.lineDrops.ret};
    const char* labels[3] = {"supply line", "plates", "return line"};
    bool valid = true;
    for (double p : parts) valid = valid && std::isfinite(p) && p >= 0;
    const double sum = parts[0] + parts[1] + parts[2];
    if (valid && sum > 0 && std::isfinite(sum)) {
      LoopDpBarView bar;
      bar.title = "Pump " + kDelta + "P " + fmtLoopDeltaP(sum);
      bar.tooltip = "Where the pump's rise goes: the supply line, the plate manifold and the "
                    "return line.";
      for (int i = 0; i < 3; ++i) {
        LoopDpSegment seg;
        seg.label = labels[i];
        seg.pascals = parts[i];
        seg.share = parts[i] / sum;
        seg.value = fmtLoopDeltaP(parts[i]) + " (" + fmt(seg.share * kPercent, 0) + " %)";
        bar.segments.push_back(std::move(seg));
      }
      view.dpBar = std::move(bar);
    }
  }

  // The curve pump: rows present only with pumpCurveDP; the plot also needs the coefficients.
  if (s.pumpCurveDP.has_value()) {
    view.curveRows.push_back(row("Operating point", fmtMdot(s.mdot, 1) + kSeparator +
                                                        fmtLoopDeltaP(*s.pumpCurveDP),
                                 PlateResultTone::Default,
                                 "Where the pump curve meets the system: the pump's " + kDelta +
                                     "P at the reported flow."));
    view.curveRows.push_back(row(
        "Curve " + std::string("\xE2\x88\x92") + " system",
        s.pumpCurveResidual.has_value() ? fmtLoopDeltaP(*s.pumpCurveResidual) : kEmDash,
        PlateResultTone::Default,
        s.pumpCurveResidual.has_value()
            ? std::string("The pump curve minus the system curve at the reported flow.")
            : std::string("No residual: the reported probe was refused before the plates.")));
    view.curveRows.push_back(row("Bisection probes",
                                 std::to_string(s.pumpCurveIterations.value_or(0))));

    const bool curvePump = pump.has_value() && pump->kind == cryo::PumpKind::Curve &&
                           pump->a0.has_value() && std::isfinite(*pump->a0) && *pump->a0 > 0;
    if (!resultCurrent) {
      view.curvePlotNote = "Run the loop again to plot the pump curve: the inputs changed since "
                           "this result.";
    } else if (!curvePump) {
      view.curvePlotNote = "No pump curve to plot: the authored pump has no curve coefficients.";
    } else if (!(std::isfinite(s.mdot) && s.mdot > 0 && std::isfinite(*s.pumpCurveDP))) {
      view.curvePlotNote = "No pump curve to plot: the run reported no operating flow.";
    } else {
      const double a0 = *pump->a0;
      const double a1 = pump->a1.value_or(0.0);
      const double a2 = pump->a2.value_or(0.0);
      // The runout (ΔP_pump = 0), the engine's cancellation-free root.
      std::optional<double> runout;
      if (a2 < 0 || a1 < 0) {
        const double r = 2.0 * a0 / (-a1 + std::sqrt(a1 * a1 - 4.0 * a2 * a0));
        if (std::isfinite(r) && r > 0) runout = r;
      }
      double xMax = runout.value_or(kCurvePlotSpanWithoutRunout * s.mdot);
      xMax = std::max(xMax, kCurvePlotMinSpan * s.mdot);
      LoopPumpCurvePlot plot;
      plot.mdotKgS.reserve(kLoopPumpCurveSamples);
      plot.dpPa.reserve(kLoopPumpCurveSamples);
      double yTop = std::max({a0, *s.pumpCurveDP, s.pumpDP});
      for (int i = 0; i < kLoopPumpCurveSamples; ++i) {
        const double m = xMax * static_cast<double>(i) / (kLoopPumpCurveSamples - 1);
        const double dp = std::max(0.0, a0 + a1 * m + a2 * m * m);
        plot.mdotKgS.push_back(m);
        plot.dpPa.push_back(dp);
        yTop = std::max(yTop, dp);
      }
      plot.xMax = xMax;
      plot.yMax = kCurvePlotHeadroom * yTop;
      plot.operatingMdot = s.mdot;
      plot.operatingDp = *s.pumpCurveDP;
      plot.systemDp = s.pumpDP;
      plot.title = "Pump curve";
      plot.xLabel = kMdot + " (g/s)";
      plot.yLabel = kDelta + "P";
      plot.xMaxLabel = fmt(cryo::app::toGs(plot.xMax), 1) + " g/s";
      plot.yMaxLabel = fmtLoopDeltaP(plot.yMax);
      plot.operatingLabel = "operating point: " + fmtMdot(s.mdot, 1) + kSeparator +
                            fmtLoopDeltaP(*s.pumpCurveDP);
      plot.caption = "Line: the authored pump curve. Dot: the operating point the run found. "
                     "Cross: the system's " + kDelta + "P at that flow.";
      view.curvePlot = std::move(plot);
    }
  }
  return view;
}

std::optional<PlateApplyStatusPresentation> presentEvaporatorApplyStatus(
    const std::optional<AppState::ApplyResult>& status) {
  if (!status.has_value()) return std::nullopt;
  if (status->ok) {
    return PlateApplyStatusPresentation{
        "Applied return T and " + kMdot + kMiddleDot + "cp to the Evaporator part " + kEmDash +
            " solve the cycle again to see the effect.",
        PlateResultTone::Ok};
  }
  return presentPlateApplyStatus(status);
}

}  // namespace cryostudio::ui
