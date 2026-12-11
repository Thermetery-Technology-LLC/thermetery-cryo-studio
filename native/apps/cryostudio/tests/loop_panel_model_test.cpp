// ============================================================================================
// Direct contract tests for the pure native Loop-of-plates card + results presenter
// (E13/P2, GUI acceptance (vii)). Every string is pinned byte-exactly; the loop result is
// hand-built (the results_panel_model_test convention — the REAL lane is gated in
// libs/coupled/tests/plate_loop_test.cpp).
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "cryo/app/plate_loop_config.hpp"
#include "cryo/coolant_table.hpp"
#include "ui/platelab/loop_panel_model.hpp"
#include "ui/platelab/plate_warning_codes.hpp"  // kLoopLedineggRisk / kLoopSplitNotConverged
#include "warnings_registry.hpp"                 // isRegisteredCode (core/src, public include path)

namespace {

int failures = 0;

const std::string kDegree = "\xC2\xB0";
const std::string kDelta = "\xCE\x94";
const std::string kEmDash = "\xE2\x80\x94";
const std::string kMiddleDot = "\xC2\xB7";
const std::string kMultiply = "\xC3\x97";
const std::string kSep = " " + kMiddleDot + " ";

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

cryo::CoolantState state(double T, std::optional<double> x) {
  cryo::CoolantState s;
  s.pressure = 3e5;
  s.enthalpy = 250e3;
  s.temperature = T;
  s.quality = x;
  return s;
}

cryo::PlateLoopStationResult station(const std::string& id, double xIn, double xOut, double dP,
                                     double duty, double Tmax) {
  cryo::PlateLoopStationResult s;
  s.id = id;
  s.inlet = state(273.15, xIn);
  s.outlet = state(273.15, xOut);
  s.Tref = 273.15;
  s.powerRequested = duty;
  s.duty = duty;
  s.dP = dP;
  s.plate.ok = true;
  s.plate.Tmax = Tmax;
  return s;
}

/// The hand-built 2 × 2 result: b1 carries 12 g/s, b2 8 g/s (ratio 1.5 exactly); b1s2 and b2s1
/// TIE on Tmax so the hottest pick must keep the LOWER index; b2s2 FAILED (ok == false, outlet
/// never written — the engine's record-and-return shape).
cryo::PlateLoopResult twoByTwo() {
  cryo::PlateLoopResult r;
  r.ok = true;
  cryo::PlateLoopBranchResult b1;
  b1.id = "b1";
  b1.mdot = 0.012;
  b1.dP = 9500.0;
  b1.duty = 200.0;
  b1.stations = {station("b1s1", 0.2, 0.35, 5000.0, 100.0, 300.15),
                 station("b1s2", 0.35, 0.5, 4500.0, 100.0, 310.15)};
  cryo::PlateLoopBranchResult b2;
  b2.id = "b2";
  b2.mdot = 0.008;
  b2.dP = 3000.0;
  b2.duty = 100.0;
  b2.stations = {station("b2s1", 0.2, 0.45, 3000.0, 100.0, 310.15)};
  cryo::PlateLoopStationResult failed;
  failed.id = "b2s2";
  failed.inlet = state(273.15, 0.45);
  failed.plate.ok = false;
  failed.plate.error = "station solve failed";
  b2.stations.push_back(failed);
  r.branches = {b1, b2};
  r.dPCommon = 5000.0;
  r.spread = 0.0042;
  r.splitIterations = 3;
  r.splitConverged = true;
  r.ledinegg = true;
  r.ratio = 1.5;
  r.plateSolves = 6;
  r.mixedExit = state(273.15, 0.4);
  r.totalDuty = 400.0;
  r.warnings = {cryo::SimWarning{std::string(cryostudio::ui::kLoopLedineggRisk),
                                 cryo::WarningSeverity::Warning,
                                 "a branch's pressure drop fell as its flow rose"}};
  return r;
}

bool sameRow(const cryostudio::ui::LoopStationRow& r, const std::string& id,
             const std::string& mdot, const std::string& tIn, const std::string& tOut,
             const std::string& dP, const std::string& duty, const std::string& tMax,
             bool failed) {
  return r.id == id && r.mdotGs == mdot && r.tIn == tIn && r.tOut == tOut && r.deltaPKpa == dP &&
         r.dutyW == duty && r.tMax == tMax && r.failed == failed &&
         r.tone == (failed ? cryostudio::ui::PlateResultTone::Warning
                           : cryostudio::ui::PlateResultTone::Default);
}


// ============================================================================================
// E18 2F.2 (spec 2F, "Panel model"): acceptance tests 2, 5 and 6, plus the one-undo-step rule of
// each panel setter through 1B's document history.
// ============================================================================================

void check(bool condition, const std::string& message) { check(condition, message.c_str()); }
void check(bool condition, const std::string& message, const std::string& detail) {
  if (!condition) std::fprintf(stderr, "  detail: %s\n", detail.c_str());
  check(condition, message.c_str());
}

cryo::app::PlateLoopUI enabledLoop() {
  cryo::app::PlateLoopUI ui;
  ui.enabled = true;
  return ui;
}

bool samePump(const cryo::PumpSpec& a, const cryo::PumpSpec& b) {
  return a.kind == b.kind && a.mdot == b.mdot && a.volumeFlow == b.volumeFlow && a.a0 == b.a0 &&
         a.a1 == b.a1 && a.a2 == b.a2 && a.efficiency == b.efficiency &&
         a.heatToFluid == b.heatToFluid;
}

/// Spec 2F test 2: the chiller toggle rules (pure transitions).
void chillerToggleRules() {
  using cryostudio::ui::disableChillerLoop;
  using cryostudio::ui::enableChillerLoop;
  // From a default PlateLoopUI.
  {
    cryo::app::PlateLoopUI ui;
    ui.source = cryo::app::LoopInletSource::FromCycle;
    ui.phaseManual = cryo::LoopPhase::TwoPhase;
    std::optional<cryo::SinkSpec> stash;
    enableChillerLoop(ui, stash);
    check(ui.sink.has_value() && ui.sink->kind == cryo::SinkKind::Setpoint &&
              ui.sink->supplyT == std::optional<double>(ui.temperatureManual),
          "test 2: the first enable creates a setpoint sink at temperatureManual");
    check(ui.fluid.has_value() && ui.fluid->kind == cryo::CoolantFluidKind::CoolProp &&
              ui.fluid->name == "Water" && !ui.fluid->massFraction.has_value(),
          "test 2: the first enable sets fluid {coolprop, Water}");
    check(ui.pump.has_value() && ui.pump->kind == cryo::PumpKind::FixedFlow &&
              ui.pump->mdot == std::optional<double>(0.02) && !ui.pump->volumeFlow.has_value(),
          "test 2: the first enable sets pump {fixedFlow, mdot 0.02}");
    check(ui.source == cryo::app::LoopInletSource::Manual &&
              ui.phaseManual == cryo::LoopPhase::SinglePhase,
          "test 2: the first enable sets Manual and SinglePhase");
    check(cryo::app::loopHasSecondary(ui), "test 2: enabled ⇔ a sink is present");
    ui.sink->supplyT = 250.0;
    disableChillerLoop(ui, stash);
    check(!ui.sink.has_value() && stash.has_value() && stash->supplyT == std::optional<double>(250.0),
          "test 2: disable moves the sink into the stash");
    check(ui.fluid.has_value() && ui.pump.has_value() &&
              ui.source == cryo::app::LoopInletSource::Manual &&
              ui.phaseManual == cryo::LoopPhase::SinglePhase,
          "test 2: disable keeps fluid and pump and does not restore source or phase");
    enableChillerLoop(ui, stash);
    check(ui.sink.has_value() && ui.sink->supplyT == std::optional<double>(250.0) &&
              !stash.has_value(),
          "test 2: off/on restores supplyT == 250 K and empties the stash");
    // Already on / already off: nothing moves.
    const cryo::app::PlateLoopUI before = ui;
    std::optional<cryo::SinkSpec> other = cryo::SinkSpec{cryo::SinkKind::Setpoint, 200.0, {}, {}};
    enableChillerLoop(ui, other);
    check(ui.sink->supplyT == before.sink->supplyT && other.has_value(),
          "test 2: enabling an enabled loop changes nothing and keeps the stash");
  }
  // From a loop with an authored fluid and pump.
  {
    cryo::app::PlateLoopUI ui;
    cryo::CoolantFluidSpec mca;
    mca.kind = cryo::CoolantFluidKind::Incomp;
    mca.name = "MCA";
    mca.massFraction = 0.28;
    ui.fluid = mca;
    cryo::PumpSpec pump;
    pump.kind = cryo::PumpKind::Curve;
    pump.a0 = 135000.0;
    pump.a2 = -187500.0;
    pump.efficiency = 0.5;
    ui.pump = pump;
    const cryo::app::PlateLoopUI original = ui;
    std::optional<cryo::SinkSpec> stash;
    enableChillerLoop(ui, stash);
    check(*ui.fluid == *original.fluid && samePump(*ui.pump, *original.pump),
          "test 2: an authored fluid and pump are == their originals after enable");
    ui.sink->supplyT = 250.0;
    disableChillerLoop(ui, stash);
    enableChillerLoop(ui, stash);
    check(ui.sink->supplyT == std::optional<double>(250.0) && *ui.fluid == *original.fluid &&
              samePump(*ui.pump, *original.pump),
          "test 2: after off/on supplyT == 250 K and fluid and pump are unchanged");
  }
}

/// Spec 2F test 5: every fluid row is explicit; the absent-fluid label names the inlet fluid.
void everyFluidRowIsExplicit() {
  using cryostudio::ui::loopCoolantLabel;
  using cryostudio::ui::loopCoolantOptions;
  using cryostudio::ui::selectLoopCoolant;
  const auto options = loopCoolantOptions();
  check(options.size() == cryo::coolantLibrary().size() && !options.empty(),
        "test 5: one option per coolant-library row");
  bool sawWater = false;
  for (const auto& option : options) {
    cryo::app::AppState st;
    st.plate.loop = enabledLoop();
    st.plate.loop->fluidManual = "R134a";
    const auto commit = selectLoopCoolant(st, option);
    check(commit.changed && !commit.refusal.has_value(),
          "test 5: selecting '" + option.label + "' commits");
    check(st.plate.loop->fluid.has_value(),
          "test 5: ui.fluid.has_value() after selecting '" + option.label + "'");
    if (st.plate.loop->fluid.has_value()) {
      check(*st.plate.loop->fluid == option.spec, "test 5: the row's spec is written as is");
      check(loopCoolantLabel(*st.plate.loop) == option.label,
            "test 5: the combo label is the row's label for '" + option.label + "'");
      if (option.spec.name == "Water") sawWater = true;
    }
    // Re-picking the current row changes nothing.
    check(!selectLoopCoolant(st, option).changed, "test 5: re-picking the same row is no edit");
  }
  check(sawWater, "test 5: a Water row exists and carries an explicit spec");
  cryo::app::PlateLoopUI legacy;
  legacy.fluidManual = "R134a";
  const std::string label = loopCoolantLabel(legacy);
  check(label.find("R134a") != std::string::npos && label.find("legacy") != std::string::npos,
        "test 5: the absent-fluid label contains 'R134a' and 'legacy'", label);
  cryo::app::PlateLoopUI custom;
  custom.fluid = cryo::CoolantFluidSpec{};
  custom.fluid->kind = cryo::CoolantFluidKind::Custom;
  custom.fluid->name = "custom";
  check(loopCoolantLabel(custom) == "Custom: unnamed fluid",
        "test 5: a custom fluid with no label reads 'Custom: unnamed fluid'");
}

std::string readFile(const char* path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

const cryostudio::ui::LoopCoolantOption* optionNamed(
    const std::vector<cryostudio::ui::LoopCoolantOption>& options, cryo::CoolantFluidKind kind,
    const std::string& name) {
  for (const auto& o : options) {
    if (o.spec.kind == kind && o.spec.name == name) return &o;
  }
  return nullptr;
}

/// Spec 2F test 6: authoring through the model setters reproduces the CLI fixture's plate.loop.
void panelAuthoringReproducesFixture() {
  using namespace cryostudio::ui;
  const std::string text = readFile(CRYO_LOOP_SETPOINT_FIXTURE);
  const nlohmann::json fixture = nlohmann::json::parse(text, nullptr, false);
  check(!fixture.is_discarded() && fixture.contains("plate") && fixture["plate"].contains("loop"),
        "test 6: the setpoint fixture parses and carries plate.loop");
  if (fixture.is_discarded()) return;
  nlohmann::json stripped = fixture;
  for (const char* key : {"fluid", "lines", "pump", "sink"}) stripped["plate"]["loop"].erase(key);

  cryo::app::AppState st;
  check(st.loadDesign(stripped.dump()).ok && st.plate.loop.has_value(),
        "test 6: the stripped fixture loads with a loop block");
  if (!st.plate.loop.has_value()) return;
  check(!cryo::app::loopHasSecondary(*st.plate.loop) && !st.plate.loop->fluid.has_value(),
        "test 6: the stripped loop has no sink and no fluid");

  std::optional<cryo::SinkSpec> stash;
  check(setChillerLoop(st, stash, true).changed, "test 6: the chiller loop turns on");
  const auto options = loopCoolantOptions();
  const LoopCoolantOption* mca = optionNamed(options, cryo::CoolantFluidKind::Incomp, "MCA");
  check(mca != nullptr, "test 6: an INCOMP MCA row exists");
  if (mca == nullptr) return;
  check(selectLoopCoolant(st, *mca).changed, "test 6: pick MCA");
  check(setLoopCoolantMassFraction(st, 28.0).changed, "test 6: mass fraction 28 %");
  check(setLoopPumpNumber(st, LoopPumpField::VolumeFlow, 30.0).changed, "test 6: 30 L/min");
  for (const LoopLineEnd end : {LoopLineEnd::Supply, LoopLineEnd::Return}) {
    check(addLoopLine(st, end).changed, "test 6: add a line");
    check(setLoopLineNumber(st, end, LoopLineField::Length, 6.0).changed, "test 6: 6 m");
    // 19 mm is the new-line default: typing it again is no edit.
    check(!setLoopLineNumber(st, end, LoopLineField::InnerDiameter, 19.0).changed,
          "test 6: 19 mm is already the default bore");
  }

  const nlohmann::json saved = nlohmann::json::parse(st.serializeDesign(), nullptr, false);
  check(!saved.is_discarded() && saved.contains("plate") && saved["plate"].contains("loop"),
        "test 6: serializeDesign() carries plate.loop");
  if (saved.is_discarded()) return;
  check(saved["plate"]["loop"] == fixture["plate"]["loop"],
        "test 6: the authored plate.loop equals the fixture's, as values",
        saved["plate"]["loop"].dump());
  check(st.secondaryLoopIssues().empty(), "test 6: the authored loop raises no issue");
}

/// The setters as user mutators (E17 1B, [F] rulings 32 and 38): one call inside one shell
/// transaction is one undo step; an unchanged or refused value marks nothing; the sink stash
/// never enters the history or the saved file.
void settersAreOneUndoStep() {
  using namespace cryostudio::ui;
  cryo::app::AppState st;
  st.plate.loop = enabledLoop();
  st.plate.loop->temperatureManual = 263.15;
  const auto depth = [&] { return st.editHistoryStats().undoDepth; };
  const auto gesture = [&](auto&& body) {
    st.beginDocumentEdit();
    auto out = body();
    st.commitDocumentEdit();
    return out;
  };
  std::optional<cryo::SinkSpec> stash;
  const std::size_t d0 = depth();
  const std::uint64_t r0 = st.plateInputRevision;
  LoopCommit on = gesture([&] { return setChillerLoop(st, stash, true); });
  check(on.changed && depth() == d0 + 1 && st.plateInputRevision == r0 + 1,
        "history: enable is one step and one revision");
  check(st.undoLabel() == kEnableChillerLoopLabel, "history: the enable step's label",
        st.undoLabel());
  LoopCommit edit = gesture([&] { return setLoopSinkNumber(st, LoopSinkField::SupplyT, -23.15); });
  check(edit.changed && depth() == d0 + 2, "history: a sink edit is one step");
  LoopCommit off = gesture([&] { return setChillerLoop(st, stash, false); });
  check(off.changed && depth() == d0 + 3 && off.notice == chillerLoopDisabledNotice(),
        "history: disable is one step and returns its notice");
  check(chillerLoopDisabledNotice() == "Inlet left single-phase manual; Ctrl+Z restores it.",
        "history: the disable notice, byte for byte");
  check(stash.has_value() && !st.plate.loop->sink.has_value(),
        "history: the sink is stashed off the loop");
  const std::string savedOff = st.serializeDesign();
  check(savedOff.find("\"sink\"") == std::string::npos,
        "history: the stash never reaches serializeDesign()");
  // Unchanged: no step, no revision.
  const std::uint64_t r1 = st.plateInputRevision;
  LoopCommit same = gesture([&] { return setChillerLoop(st, stash, false); });
  check(!same.changed && depth() == d0 + 3 && st.plateInputRevision == r1,
        "history: an unchanged toggle is no step");
  // Refused: no step, no write.
  LoopCommit added = gesture([&] { return addLoopLine(st, LoopLineEnd::Supply); });
  check(added.changed && depth() == d0 + 4, "history: add a line");
  LoopCommit bad = gesture([&] {
    return setLoopLineNumber(st, LoopLineEnd::Supply, LoopLineField::InnerDiameter, 0.0);
  });
  check(!bad.changed && bad.refusal == std::optional<std::string>(
                                           "supply line inner diameter must be positive (m)") &&
            depth() == d0 + 4 && st.plate.loop->lines->supply->line.innerDiameter == 0.019,
        "history: a bore the parser would drop is refused with its issue text",
        bad.refusal.value_or("<none>"));
  LoopCommit ua = gesture([&] {
    return setLoopLineNumber(st, LoopLineEnd::Supply, LoopLineField::AmbientUA, 1.5);
  });
  check(!ua.changed && ua.refusal == std::optional<std::string>(
                                         "supply line ambient UA needs an ambient temperature "
                                         "(tAmbient, K)"),
        "history: an ambient UA with no ambient T is refused", ua.refusal.value_or("<none>"));
  // Undo walks back: the line, then the disable (the sink returns), then the edit, the enable.
  st.undoEdit();
  check(!st.plate.loop->lines.has_value(), "history: undo removes the added line");
  st.undoEdit();
  check(st.plate.loop->sink.has_value() &&
            std::fabs(st.plate.loop->sink->supplyT.value_or(0.0) - 250.0) < 1e-9,
        "history: undo of disable restores the sink");
  st.undoEdit();
  st.undoEdit();
  check(!st.plate.loop->sink.has_value() && !st.plate.loop->fluid.has_value() &&
            !st.plate.loop->pump.has_value(),
        "history: undo of enable restores the loop with no sink, fluid or pump");
  // No loop block: every setter is a no-op.
  cryo::app::AppState none;
  std::optional<cryo::SinkSpec> s2;
  check(!setChillerLoop(none, s2, true).changed && !addLoopPump(none).changed,
        "setters: no loop block ⇒ nothing");
}

/// A fluid the design-file parser would drop is never committed (E18 ruling 38's note).
void droppedFluidIsRefused() {
  using namespace cryostudio::ui;
  cryo::app::AppState st;
  st.plate.loop = enabledLoop();
  cryo::CoolantFluidSpec mpg;
  mpg.kind = cryo::CoolantFluidKind::Incomp;
  mpg.name = "MPG";
  mpg.massFraction = 0.3;
  check(selectLoopCoolant(st, LoopCoolantOption{"MPG", mpg}).changed, "fluid: pick MPG");
  const auto nan = std::numeric_limits<double>::quiet_NaN();
  const LoopCommit r = setLoopCoolantMassFraction(st, nan);
  check(!r.changed && r.refusal.has_value() && st.plate.loop->fluid->massFraction == 0.3,
        "fluid: a NaN mass fraction is refused and the fraction kept");
  cryo::CoolantFluidSpec partial;
  partial.kind = cryo::CoolantFluidKind::Custom;
  partial.name = "custom";
  const LoopCommit c = selectLoopCoolant(st, LoopCoolantOption{"partial", partial});
  check(!c.changed && c.refusal.has_value() && st.plate.loop->fluid->name == "MPG",
        "fluid: a custom fluid without T0/rho0/cp0/k0/mu0 (the parser drops it) is refused",
        c.refusal.value_or("<none>"));
}

/// Card and button views.
void cardAndButtonViews() {
  using namespace cryostudio::ui;
  cryo::app::AppState st;
  check(!presentLoopChillerCard(st).chillerOn, "card: no loop ⇒ chiller off");
  st.plate.loop = enabledLoop();
  cryo::PumpSpec pump;
  pump.kind = cryo::PumpKind::FixedFlow;
  pump.mdot = 0.3;
  st.plate.loop->pump = pump;
  LoopChillerCardView off = presentLoopChillerCard(st);
  check(!off.chillerOn && !off.hideInletFields && off.ignoredNote.has_value() &&
            off.pressureLabel == "Loop inlet pressure",
        "card: a pump with no sink is listed as ignored and the inlet fields stay");
  std::optional<cryo::SinkSpec> stash;
  setChillerLoop(st, stash, true);
  LoopChillerCardView on = presentLoopChillerCard(st);
  check(on.chillerOn && on.hideInletFields && on.pressureLabel == "Pump discharge pressure" &&
            on.datumNote.has_value() &&
            on.datumNote->find("not used") != std::string::npos,
        "card: chiller on hides the inlet fields, relabels the pressure, prints the datum note");
  check(on.fluid.title == "Fluid" && on.pump.title == "Pump" && on.lines.title == "Lines" &&
            on.chiller.title == "Chiller",
        "card: the four section titles");
  check(on.fluid.selected >= 0 && on.fluid.options.size() == loopCoolantOptions().size() &&
            on.fluid.customRow == "Custom\xE2\x80\xA6",
        "card: the Water row is selected and Custom… follows the rows");
  check(on.pump.present && on.pump.mdot.value == std::optional<double>(300.0) &&
            on.pump.mdot.unit == "g/s",
        "card: the pump mass flow shows in g/s");
  check(on.chiller.showSupplyT && on.chiller.supplyT.value.has_value(),
        "card: a setpoint sink shows its supply temperature");
  // A pump issue reaches the Pump section and only it.
  setLoopPumpNumber(st, LoopPumpField::Efficiency, 1.2);
  on = presentLoopChillerCard(st);
  check(on.pump.issues.size() == 1 && on.pump.issues.front() == "pump efficiency must lie in (0, 1]" &&
            on.fluid.issues.empty() && on.lines.issues.empty() && on.chiller.issues.empty(),
        "card: the efficiency issue is listed under Pump only");

  // Buttons.
  LoopApplyButtonsView none = presentLoopApplyButtons(std::nullopt);
  check(none.showDxApply && !none.showEvaporatorApply, "buttons: no loop ⇒ DX only");
  cryo::app::PlateLoopUI ui;
  check(presentLoopApplyButtons(ui).showDxApply && !presentLoopApplyButtons(ui).showEvaporatorApply,
        "buttons: no sink ⇒ DX only");
  ui.sink = cryo::SinkSpec{cryo::SinkKind::Setpoint, 258.15, {}, {}};
  LoopApplyButtonsView sp = presentLoopApplyButtons(ui);
  check(!sp.showDxApply && !sp.showEvaporatorApply, "buttons: setpoint ⇒ no Apply button");
  for (const cryo::SinkKind kind : {cryo::SinkKind::EvaporatorUA, cryo::SinkKind::FromCycle}) {
    ui.sink->kind = kind;
    LoopApplyButtonsView v = presentLoopApplyButtons(ui);
    check(!v.showDxApply && v.showEvaporatorApply &&
              v.evaporatorApplyLabel ==
                  "Apply return T and \xE1\xB9\x81\xC2\xB7" "cp to Evaporator part",
          "buttons: UA / fromCycle ⇒ the Evaporator button only");
  }
}

// Review finding: a pump switched from curve to fixed flow keeps heatToFluid, which is a
// Run-blocking Pump issue; the heat-to-fluid control must stay visible so it can be cleared.
void heatToFluidStaysReachable() {
  using namespace cryostudio::ui;
  cryo::app::AppState st;
  st.plate.loop = enabledLoop();
  std::optional<cryo::SinkSpec> stash;
  setChillerLoop(st, stash, true);
  addLoopPump(st);
  setLoopPumpKind(st, cryo::PumpKind::Curve);
  setLoopPumpNumber(st, LoopPumpField::A0, 100.0);
  setLoopPumpNumber(st, LoopPumpField::A1, -1.0);
  setLoopPumpNumber(st, LoopPumpField::A2, -1.0);
  setLoopPumpNumber(st, LoopPumpField::Efficiency, 0.5);
  setLoopPumpHeatToFluid(st, true);
  LoopChillerCardView curve = presentLoopChillerCard(st);
  check(curve.pump.showCurve && curve.pump.showHeatToFluid && curve.pump.heatToFluid &&
            curve.pump.issues.empty(),
        "heat to fluid: a curve pump shows the control, no issue");
  setLoopPumpKind(st, cryo::PumpKind::FixedFlow);
  LoopChillerCardView fixed = presentLoopChillerCard(st);
  check(!fixed.pump.showCurve && fixed.pump.showHeatToFluid && fixed.pump.heatToFluid &&
            !fixed.pump.issues.empty(),
        "heat to fluid: a fixed-flow pump with it set lists the Pump issue and keeps the control");
  setLoopPumpHeatToFluid(st, false);
  fixed = presentLoopChillerCard(st);
  check(!fixed.pump.showHeatToFluid && !fixed.pump.heatToFluid && fixed.pump.issues.empty(),
        "heat to fluid: cleared, the issue is gone and the control hides");

  // A pure INCOMP fluid has no fraction to set: the setter does nothing.
  cryo::CoolantFluidSpec pure;
  pure.kind = cryo::CoolantFluidKind::Incomp;
  pure.name = "DowQ";
  st.plate.loop->fluid = pure;
  const std::uint64_t rev = st.plateInputRevision;
  LoopCommit c = setLoopCoolantMassFraction(st, 30.0);
  check(!c.changed && !c.refusal.has_value() && !st.plate.loop->fluid->massFraction.has_value() &&
            st.plateInputRevision == rev,
        "mass fraction: a pure INCOMP fluid is left alone");
}

/// E18 2F.3: what the authoring renderer asks of the model. The blur verdict, the kind rows, the
/// card message, and the renderer's field path (blur, then the setter, inside one shell
/// transaction): a field committed on blur is exactly one undo step, an unchanged or refused
/// value is none.
// ---- E18 2F.5: the property preview request and its presentation (CoolProp-free: the numbers are
// synthetic; cryostudio::coolant_preview checks the real ones against the prep table).
void coolantPreviewView() {
  using cryostudio::ui::CoolantPreview;
  using cryostudio::ui::CoolantPreviewAnchor;
  using cryostudio::ui::CoolantPreviewKnot;
  using cryostudio::ui::CoolantPreviewState;
  using cryostudio::ui::coolantPreviewRequest;
  using cryostudio::ui::presentLoopCoolantPreview;
  cryo::app::AppState st;
  check(!coolantPreviewRequest(st).has_value(), "2F.5: no loop block, no preview request");
  st.plate.loop = enabledLoop();
  st.plate.loop->fluidManual = "R134a";
  st.plate.loop->pressureManual = 2e5;
  check(!coolantPreviewRequest(st).has_value(), "2F.5: a loop without a sink asks for no preview");
  st.plate.loop->sink = cryo::SinkSpec{cryo::SinkKind::Setpoint, 237.15, {}, {}};
  auto req = coolantPreviewRequest(st);
  check(req.has_value() && req->fluid.kind == cryo::CoolantFluidKind::CoolProp &&
            req->fluid.name == "R134a" && req->pressure == 2e5 && req->anchorK == 237.15 &&
            req->anchor == CoolantPreviewAnchor::Setpoint,
        "2F.5: fluid absent ⇒ the HEOS liquid named by the inlet fluid, at the setpoint and the "
        "loop pressure (the prep's rule)");
  cryo::CoolantFluidSpec mca;
  mca.kind = cryo::CoolantFluidKind::Incomp;
  mca.name = "MCA";
  mca.massFraction = 0.28;
  st.plate.loop->fluid = mca;
  st.plate.loop->sink = cryo::SinkSpec{cryo::SinkKind::EvaporatorUA, {}, 400.0, 250.0};
  req = coolantPreviewRequest(st);
  check(req.has_value() && req->fluid == mca && req->anchorK == 250.0 &&
            req->anchor == CoolantPreviewAnchor::EvaporatorTsat,
        "2F.5: an evaporator-UA sink previews at Tsat");
  st.plate.loop->sink = cryo::SinkSpec{cryo::SinkKind::FromCycle, {}, {}, {}};
  check(!coolantPreviewRequest(st).has_value(), "2F.5: fromCycle without a solved cycle: no request");
  auto cycle = std::make_shared<cryo::SystemResult>();
  cycle->ok = true;
  cycle->loops.emplace_back();
  cycle->loops[0].Te = 251.9;
  st.cycleResult = cycle;
  req = coolantPreviewRequest(st);
  check(req.has_value() && req->anchorK == 251.9 && req->anchor == CoolantPreviewAnchor::SolvedCycleTe,
        "2F.5: fromCycle previews at the solved cycle Te");
  const auto fromCycleView = presentLoopCoolantPreview(req, CoolantPreviewState{});
  check(fromCycleView.show && fromCycleView.anchorNote.has_value() &&
            fromCycleView.anchorNote->find("not the run anchor") != std::string::npos,
        "2F.5: the fromCycle preview says it is not at the run anchor");
  st.plate.loop->pressureManual = std::nan("");
  check(!coolantPreviewRequest(st).has_value(), "2F.5: a non-finite pressure asks for no preview");

  // Presentation. MCA 28 % at −36 °C: the walkthrough's advisory case (freeze about 234.17 K).
  cryostudio::ui::CoolantPreviewRequest r;
  r.fluid = mca;
  r.pressure = 2e5;
  r.anchorK = 237.15;
  check(!presentLoopCoolantPreview(std::nullopt, CoolantPreviewState{}).show,
        "2F.5: no request, no preview block");
  CoolantPreviewState state;
  auto v = presentLoopCoolantPreview(r, state);
  check(v.show && v.rows.empty() && v.pendingNote.has_value() &&
            v.title == "Properties at the chiller setpoint",
        "2F.5: before its result arrives the block shows a pending note and no numbers");
  state.workerBusy = true;
  v = presentLoopCoolantPreview(r, state);
  check(v.pendingNote.has_value() &&
            v.pendingNote->find("updates after the current run") != std::string::npos,
        "2F.5: while a run holds the worker the note says the preview updates after the run");
  state.workerBusy = false;
  CoolantPreview p;
  p.fluid = r.fluid;
  p.pressure = r.pressure;
  p.anchorK = r.anchorK;
  p.knot = CoolantPreviewKnot{237.15, 1281.5, 2702.0, 0.0213, 0.512};
  p.freezeT = 234.17;
  p.ceilingT = 313.15;
  state.wanted = r;
  state.shown = p;
  v = presentLoopCoolantPreview(r, state);
  check(!v.pendingNote.has_value() && v.rows.size() == 6 && v.rows[0].label == "Density" &&
            v.rows[0].value == "1,281.5 kg/m\xC2\xB3" &&
            v.rows[2].value == "21.3 mPa\xC2\xB7s" &&
            v.rows[4].value == "-38.98 \xC2\xB0" "C" &&
            v.rows[4].label == "Freezing point" && v.rows[5].label == "Validity ceiling",
        "2F.5: density, cp, viscosity, conductivity, freeze point and ceiling rows");
  check(v.advisory.has_value() && !v.advisoryCritical &&
            v.advisory->find("Within 5 K of freezing") != std::string::npos &&
            v.advisory->find("2.98 K") != std::string::npos,
        "2F.5: a setpoint within 5 K of freezing gets the advisory before any run");
  cryostudio::ui::CoolantPreviewRequest edited = r;
  edited.anchorK = 233.15;
  v = presentLoopCoolantPreview(edited, state);
  check(v.rows.empty() && v.pendingNote.has_value(),
        "2F.5: an edit not yet previewed shows the pending note, never the old numbers");
  state.wanted = edited;
  p.anchorK = 233.15;
  p.knot->T = 234.17;  // the builder clipped the floor up to freezeT
  p.rows.push_back({cryo::COOLANT_TABLE_CLIPPED, cryo::WarningSeverity::Warning, "clipped"});
  state.shown = p;
  v = presentLoopCoolantPreview(edited, state);
  check(v.advisory.has_value() && v.advisoryCritical &&
            v.advisory->find("COOLANT_BELOW_FREEZE") != std::string::npos &&
            v.rows.size() == 7 && v.rows[0].label == "Sampled at" &&
            v.messages.size() == 1 && v.messages[0] == "COOLANT_TABLE_CLIPPED: clipped",
        "2F.5: a setpoint below freezeT is shown as refused; the builder rows are listed");
  // A fromCycle sink previews at the solved Te, which is not the run anchor: its critical advisory
  // must not say flatly that Run refuses it.
  cryostudio::ui::CoolantPreviewRequest cycleReq = edited;
  cycleReq.anchor = CoolantPreviewAnchor::SolvedCycleTe;
  state.wanted = cycleReq;
  v = presentLoopCoolantPreview(cycleReq, state);
  check(v.advisory.has_value() && v.advisoryCritical &&
            v.advisory->find("The solved cycle Te") != std::string::npos &&
            v.advisory->find("if its own evaporator anchor is also there") != std::string::npos &&
            v.advisory->find("Run refuses it") == std::string::npos &&
            v.advisory->find("COOLANT_BELOW_FREEZE") != std::string::npos,
        "2F.5: a fromCycle solved Te at or below freezeT does not claim Run refuses it");
  state.wanted = edited;
  CoolantPreview heos = p;
  heos.freezeT.reset();
  heos.ceilingT.reset();
  heos.rows.clear();
  heos.knot->T = heos.anchorK;
  state.shown = heos;
  v = presentLoopCoolantPreview(edited, state);
  check(!v.advisory.has_value() && v.rows.size() == 5 &&
            v.rows[4].value.find("not known") != std::string::npos,
        "2F.5: no freeze point (HEOS): no advisory, the row says so");
  CoolantPreview off = heos;
  off.knot.reset();
  off.unavailable = "Property preview unavailable — no CoolProp";
  state.shown = off;
  v = presentLoopCoolantPreview(edited, state);
  check(v.rows.empty() && v.messages.size() == 1 && !v.pendingNote.has_value(),
        "2F.5: an error preview shows its message and no numbers");
}

void rendererSupport() {
  using namespace cryostudio::ui;
  using K = LoopFieldBlurKind;
  LoopNumberField present{"Length", "m", 1.0, 2};
  LoopNumberField absent{"Heat gain", "W", std::nullopt, 1};
  LoopNumberField fixed{"Mass fraction", "%", 30.0, 1};
  fixed.clearable = false;
  check(resolveLoopFieldBlur("1.00", "1.00", present).kind == K::Unchanged,
        "blur: the shown text is unchanged");
  check(resolveLoopFieldBlur("", "", absent).kind == K::Unchanged &&
            resolveLoopFieldBlur("   ", "", absent).kind == K::Unchanged,
        "blur: emptied over an absent key is unchanged");
  check(resolveLoopFieldBlur("", "1.00", present).kind == K::Clear &&
            !resolveLoopFieldBlur("", "1.00", present).value.has_value(),
        "blur: emptied over an authored key clears it");
  check(resolveLoopFieldBlur("", "30.0", fixed).kind == K::Invalid,
        "blur: emptied over a field that is not clearable is invalid");
  check(resolveLoopFieldBlur("abc", "1.00", present).kind == K::Invalid &&
            resolveLoopFieldBlur("-", "1.00", present).kind == K::Invalid,
        "blur: no number is invalid");
  const LoopFieldBlur prefix = resolveLoopFieldBlur("  3.5x", "1.00", present);
  check(prefix.kind == K::Commit && prefix.value == std::optional<double>(3.5),
        "blur: a number prefix after spaces commits (parseFloat)");
  const LoopFieldBlur sci = resolveLoopFieldBlur("1e3", "", absent);
  check(sci.kind == K::Commit && sci.value == std::optional<double>(1000.0),
        "blur: a value over an absent key commits");
  check(!fixed.clearable && present.clearable, "blur: fields are clearable by default");
  // 2F.8 (ruling 43): a non-finite number is not committed, as the plate field reverts it.
  for (const char* raw : {"1e999", "-1e999", "inf", "nan", "  INFINITY"}) {
    const LoopFieldBlur nf = resolveLoopFieldBlur(raw, "1", present);
    check(nf.kind == K::Invalid && !nf.value.has_value(),
          std::string("blur: a non-finite number is invalid: ") + raw);
  }
  // 2F.8: the shown text is the model's (the renderer draws loopFieldShownText).
  check(loopFieldShownText(present) == "1" && loopFieldShownText(absent).empty() &&
            loopFieldShownText(LoopNumberField{"Mass fraction", "%", 27.98, 1}) == "28" &&
            loopFieldShownText(LoopNumberField{"Diameter", "mm", 19.05, 2}) == "19.05",
        "shown: the plate field's display rule, empty for an absent key",
        loopFieldShownText(present));
  check(resolveLoopFieldBlur(loopFieldShownText(present), loopFieldShownText(present), present)
                .kind == K::Unchanged,
        "blur: the shown text handed back is unchanged");

  check(loopPumpKindAt(0) == cryo::PumpKind::FixedFlow && loopPumpKindAt(1) == cryo::PumpKind::Curve &&
            loopPumpKindAt(7) == cryo::PumpKind::FixedFlow,
        "kinds: pump rows");
  check(loopSinkKindAt(0) == cryo::SinkKind::Setpoint &&
            loopSinkKindAt(1) == cryo::SinkKind::EvaporatorUA &&
            loopSinkKindAt(2) == cryo::SinkKind::FromCycle &&
            loopSinkKindAt(-1) == cryo::SinkKind::Setpoint,
        "kinds: sink rows");

  // The renderer's path over a real document history.
  cryo::app::AppState st;
  st.plate.loop = enabledLoop();
  std::optional<cryo::SinkSpec> stash;
  std::optional<LoopCardMessage> message;
  const auto depth = [&] { return st.editHistoryStats().undoDepth; };
  const auto frame = [&](auto&& body) {
    st.beginDocumentEdit();
    const LoopCommit out = body();
    recordLoopCommit(message, out, st.plateInputRevision);
    st.commitDocumentEdit();
    return out;
  };
  // loopNumberRow: blur, then the setter only on Commit or Clear. The shown text is the one the
  // renderer draws (loopFieldShownText), so the Unchanged verdict is tested with it (2F.8).
  K lastBlur = K::Unchanged;
  const auto blurLine = [&](const std::string& raw, LoopLineField which,
                            const LoopNumberField& view) {
    const LoopFieldBlur blur = resolveLoopFieldBlur(raw, loopFieldShownText(view), view);
    lastBlur = blur.kind;
    return frame([&] {
      if (blur.kind != K::Commit && blur.kind != K::Clear) return LoopCommit{};
      return setLoopLineNumber(st, LoopLineEnd::Supply, which, blur.value);
    });
  };
  const auto supplyView = [&] { return presentLoopChillerCard(st).lines.supply; };
  frame([&] { return setChillerLoop(st, stash, true); });
  frame([&] { return addLoopLine(st, LoopLineEnd::Supply); });
  const std::size_t d0 = depth();
  const std::uint64_t r0 = st.plateInputRevision;

  LoopCommit c = blurLine("6", LoopLineField::Length, supplyView().length);
  check(c.changed && depth() == d0 + 1 && st.plateInputRevision == r0 + 1 &&
            st.plate.loop->lines->supply->line.length == 6.0,
        "field: a length committed on blur is exactly one undo step");
  check(st.undoLabel() == "Edit loop lines", "field: the step's label", st.undoLabel());
  c = blurLine("6", LoopLineField::Length, supplyView().length);
  check(lastBlur == K::Unchanged && !c.changed && depth() == d0 + 1 &&
            st.plateInputRevision == r0 + 1,
        "field: the shown text \"6\" handed back is Unchanged and no step");
  c = blurLine("6.0", LoopLineField::Length, supplyView().length);
  check(lastBlur == K::Commit && !c.changed && depth() == d0 + 1 &&
            st.plateInputRevision == r0 + 1,
        "field: the same value in another spelling commits and is no step");
  c = blurLine("0", LoopLineField::InnerDiameter, supplyView().innerDiameter);
  check(!c.changed && c.refusal.has_value() && depth() == d0 + 1 &&
            st.plateInputRevision == r0 + 1 &&
            st.plate.loop->lines->supply->line.innerDiameter == kLoopDefaultLineDiameterM,
        "field: a refused bore is no step and writes nothing");
  const std::optional<LoopCardMessage> shownRefusal =
      visibleLoopCardMessage(message, st.plateInputRevision);
  check(shownRefusal.has_value() && shownRefusal->refusal &&
            shownRefusal->text == "supply line inner diameter must be positive (m)",
        "message: the refusal is shown with its issue text");
  c = blurLine("xyz", LoopLineField::Length, supplyView().length);
  check(!c.changed && depth() == d0 + 1, "field: an invalid text is no step");
  c = blurLine("", LoopLineField::HeatGain, supplyView().heatGain);
  check(!c.changed && depth() == d0 + 1, "field: an empty optional key stays absent, no step");
  c = blurLine("12.5", LoopLineField::HeatGain, supplyView().heatGain);
  check(c.changed && depth() == d0 + 2 &&
            st.plate.loop->lines->supply->line.heatGain == std::optional<double>(12.5),
        "field: setting an optional key is one step");
  check(!visibleLoopCardMessage(message, st.plateInputRevision).has_value(),
        "message: the next edit hides the refusal");
  c = blurLine("", LoopLineField::HeatGain, supplyView().heatGain);
  check(c.changed && depth() == d0 + 3 && !st.plate.loop->lines->supply->line.heatGain.has_value(),
        "field: emptying an optional key clears it in one step");
  c = blurLine("", LoopLineField::Length, supplyView().length);
  check(!c.changed && c.refusal.has_value() && depth() == d0 + 3,
        "field: emptying the length is refused, no step");

  // The disable notice: shown until the next revision (here, the undo of the disable).
  c = frame([&] { return setChillerLoop(st, stash, false); });
  const std::optional<LoopCardMessage> notice =
      visibleLoopCardMessage(message, st.plateInputRevision);
  check(c.changed && depth() == d0 + 4 && notice.has_value() && !notice->refusal &&
            notice->text == chillerLoopDisabledNotice(),
        "message: disabling shows the notice");
  st.undoEdit();
  check(st.plate.loop->sink.has_value() &&
            !visibleLoopCardMessage(message, st.plateInputRevision).has_value(),
        "message: undo restores the sink and hides the notice");
  // A call that did nothing keeps the slot; a plain change clears it.
  std::optional<LoopCardMessage> slot = LoopCardMessage{"x", true, 7};
  recordLoopCommit(slot, LoopCommit{}, 8);
  check(slot.has_value() && slot->revision == 7, "message: a no-op keeps the slot");
  LoopCommit changed;
  changed.changed = true;
  recordLoopCommit(slot, changed, 8);
  check(!slot.has_value(), "message: a plain change clears the slot");
}

// Acceptance test 9 (spec 2F, "Results and buttons"): synthetic PlateLoopResult values for each
// sink kind, with and without pumpCurveDP. The ΔP shares sum to 1 within 1e-12; the curve rows
// are present only with pumpCurveDP; setpoint ⇒ no Apply button; UA and fromCycle ⇒ only the
// Evaporator button. Units: the plate results' rule (Pa below 1 kPa, E18 2D.7).
const cryostudio::ui::PlateResultRow* findRow(const std::vector<cryostudio::ui::PlateResultRow>& rows,
                                              const std::string& label) {
  for (const auto& r : rows)
    if (r.label == label) return &r;
  return nullptr;
}

cryo::PlateLoopResult secondaryResult(cryo::SinkKind kind, bool curve) {
  cryo::PlateLoopResult r;
  r.ok = true;
  r.totalDuty = 200.0;
  r.dPCommon = 41234.5;
  cryo::SecondaryLoopResult s;
  s.supply.temperature = 258.15;
  s.ret.temperature = 258.265;
  s.chillerOut.temperature = 258.15;
  s.mdot = 0.53;
  s.sinkDuty = 201.25;
  s.lineDrops.supply = 13123.4;
  s.lineDrops.ret = 13145.6;
  s.lineHeatGain.supply = 0.5;
  s.lineHeatGain.ret = 0.75;
  s.reynolds.supply = 1850.0;  // laminar
  s.reynolds.ret = 4100.0;
  s.laminar.supply = true;
  s.pumpDP = s.lineDrops.supply + r.dPCommon + s.lineDrops.ret;
  s.pumpHydraulicW = 33.7;
  s.pumpShaftW = 33.7;
  s.inventory.lineVolume = 0.0034;
  s.inventory.plateVolume = 0.0001;
  s.inventory.totalMass = 3.75;
  s.freezeT = 234.17;
  s.freezeMarginK = 23.98;
  s.closureIterations = kind == cryo::SinkKind::Setpoint ? 1 : 6;
  s.closureConverged = true;
  if (kind != cryo::SinkKind::Setpoint) {
    s.sinkCapacityRate = 618.4;
    s.sinkEffectiveness = 0.271;
    s.closureResidualK = 9.0e-8;
  }
  if (kind == cryo::SinkKind::FromCycle) {
    cryo::SecondaryCycleSink c;
    c.Te = 251.897;
    c.Qevap = 201.25;
    c.COP = 2.537;
    c.cycleSolves = 6;
    s.cycle = c;
  }
  if (curve) {
    s.pumpCurveDP = s.pumpDP + 12.5;
    s.pumpCurveResidual = 12.5;
    s.pumpCurveIterations = 40;
  }
  r.secondary = s;
  return r;
}

void resultsAndButtons() {
  using namespace cryostudio::ui;
  const std::string kMdot = "\xE1\xB9\x81";

  // Pressure drops follow the plate rule.
  check(fmtLoopDeltaP(63.54) == "63.5 Pa" && fmtLoopDeltaP(67532.0) == "67.5 kPa" &&
            fmtLoopDeltaP(999.96) == "1 kPa" && fmtLoopDeltaP(999.94) == "999.9 Pa",
        "test 9: loop ΔP is Pa below 1 kPa and kPa from there (the 2D.7 rule)");
  check(fmtLoopDeltaP(-2.9e-5) == "0 Pa" && fmtLoopDeltaP(-0.04) == "0 Pa" &&
            fmtLoopDeltaP(0.04) == "0 Pa" && fmtLoopDeltaP(-0.06) == "-0.1 Pa",
        "E18 2D.8: a loop ΔP that rounds to zero prints without a sign");

  // A plain loop result has no secondary block.
  {
    cryo::PlateLoopResult plain;
    plain.ok = true;
    check(!presentLoopSecondaryResults(plain, std::nullopt, true).has_value(),
          "test 9: no secondary block ⇒ no chiller-loop results");
  }

  cryo::PumpSpec curvePump;
  curvePump.kind = cryo::PumpKind::Curve;
  curvePump.a0 = 90000.0;
  curvePump.a1 = -10000.0;
  curvePump.a2 = -50000.0;

  for (const cryo::SinkKind kind :
       {cryo::SinkKind::Setpoint, cryo::SinkKind::EvaporatorUA, cryo::SinkKind::FromCycle}) {
    const std::string tag = std::string("test 9 [") + cryo::toString(kind) + "]: ";
    for (const bool curve : {false, true}) {
      const std::string ctag = tag + (curve ? "curve pump: " : "fixed flow: ");
      const cryo::PlateLoopResult r = secondaryResult(kind, curve);
      const auto v = presentLoopSecondaryResults(r, curve ? std::optional<cryo::PumpSpec>(curvePump)
                                                           : std::nullopt,
                                                  true);
      check(v.has_value() && v->title == "Chiller loop", ctag + "the block is present");
      if (!v.has_value()) continue;

      // The ΔP bar: supply line, plates, return line; shares sum to 1.
      check(v->dpBar.has_value() && v->dpBar->segments.size() == 3, ctag + "the ΔP bar has three parts");
      if (v->dpBar.has_value() && v->dpBar->segments.size() == 3) {
        const auto& seg = v->dpBar->segments;
        const double sum = seg[0].share + seg[1].share + seg[2].share;
        check(std::abs(sum - 1.0) <= 1e-12, ctag + "the ΔP shares sum to 1 within 1e-12");
        check(seg[0].label == "supply line" && seg[1].label == "plates" &&
                  seg[2].label == "return line" && seg[0].pascals == r.secondary->lineDrops.supply &&
                  seg[1].pascals == r.dPCommon && seg[2].pascals == r.secondary->lineDrops.ret,
              ctag + "bar order and values: supply line, dPCommon, return line");
        check(seg[1].value == "41.2 kPa (61 %)", ctag + "a segment reads value and share",
              seg[1].value);
        check(v->dpBar->title == "Pump " + kDelta + "P 67.5 kPa", ctag + "the bar title is the sum",
              v->dpBar->title);
      }

      // The D-E15-13 rows.
      const auto* supply = findRow(v->rows, "Supply T");
      const auto* ret = findRow(v->rows, "Return T");
      const auto* pumpDp = findRow(v->rows, "Pump " + kDelta + "P");
      const auto* power = findRow(v->rows, "Pump power");
      const auto* re = findRow(v->rows, "Reynolds");
      const auto* margin = findRow(v->rows, "Freeze margin");
      check(supply != nullptr && supply->value == "-15 " + kDegree + "C" && ret != nullptr &&
                ret->value == "-14.88 " + kDegree + "C" &&
                findRow(v->rows, "Chiller outlet T") != nullptr &&
                findRow(v->rows, "Chiller duty") != nullptr &&
                findRow(v->rows, "Inventory") != nullptr &&
                findRow(v->rows, "Line heat gain") != nullptr &&
                findRow(v->rows, "Coolant " + kMdot) != nullptr &&
                findRow(v->rows, "Closure") != nullptr,
            ctag + "supply, return, chiller outlet, ṁ, duty, line gain, inventory and closure rows",
            ret ? ret->value : "");
      check(pumpDp != nullptr && pumpDp->value == "67.5 kPa" && power != nullptr &&
                power->value == "33.7 W",
            ctag + "pump ΔP and power");
      check(re != nullptr && re->value == "supply 1,850" + kSep + "return 4,100" &&
                re->tone == PlateResultTone::Warning,
            ctag + "Reynolds per line, warned when a line is laminar", re ? re->value : "");
      check(margin != nullptr && margin->value == "23.98 K" && margin->tone == PlateResultTone::Default,
            ctag + "freeze margin");
      const bool ua = kind != cryo::SinkKind::Setpoint;
      check((findRow(v->rows, "Medium " + kMdot + kMiddleDot + "cp") != nullptr) == ua &&
                (findRow(v->rows, "Effectiveness") != nullptr) == ua,
            ctag + "the capacity-rate rows only for a UA or fromCycle sink");
      check((findRow(v->rows, "Cycle COP") != nullptr) == (kind == cryo::SinkKind::FromCycle) &&
                (findRow(v->rows, "Cycle Te") != nullptr) == (kind == cryo::SinkKind::FromCycle),
            ctag + "the cycle rows only for a fromCycle sink");

      // Curve rows and plot only with pumpCurveDP.
      check(v->curveRows.empty() != curve, ctag + "curve rows present IFF pumpCurveDP");
      check(v->curvePlot.has_value() == curve && !v->curvePlotNote.has_value(),
            ctag + "the plot is present IFF pumpCurveDP (curve coefficients authored)");
      if (curve && v->curvePlot.has_value()) {
        const auto* op = findRow(v->curveRows, "Operating point");
        check(op != nullptr && op->value == "530 g/s" + kSep + "67.5 kPa",
              ctag + "operating point row", op ? op->value : "");
        const auto& plot = *v->curvePlot;
        check(plot.mdotKgS.size() == static_cast<std::size_t>(kLoopPumpCurveSamples) &&
                  plot.dpPa.size() == plot.mdotKgS.size() && plot.mdotKgS.front() == 0.0 &&
                  plot.mdotKgS.back() == plot.xMax && plot.dpPa.front() == 90000.0,
              ctag + "the curve is sampled from 0 to xMax, starting at the shutoff head");
        // Runout of 90000 − 10000 m − 50000 m²: m = 1.2433…; the curve reaches 0 there.
        const double runout = 2.0 * 90000.0 / (10000.0 + std::sqrt(1e8 + 4.0 * 50000.0 * 90000.0));
        check(std::abs(plot.xMax - runout) < 1e-12 && std::abs(plot.dpPa.back()) < 1e-6,
              ctag + "the plot spans to the runout");
        bool monotone = true;
        for (std::size_t i = 1; i < plot.dpPa.size(); ++i)
          monotone = monotone && plot.dpPa[i] <= plot.dpPa[i - 1] && plot.dpPa[i] >= 0;
        check(monotone, ctag + "the sampled curve falls and never goes below 0");
        check(plot.operatingMdot == 0.53 && plot.operatingDp == *r.secondary->pumpCurveDP &&
                  plot.systemDp == r.secondary->pumpDP && plot.yMax >= 90000.0 &&
                  plot.operatingMdot <= plot.xMax,
              ctag + "the operating point and the system ΔP sit inside the plot");
      }

      // The button switch, from the authored loop with this sink kind.
      cryo::app::PlateLoopUI ui;
      ui.sink = cryo::SinkSpec{kind, 258.15, 600.0, 250.0};
      const LoopApplyButtonsView b = presentLoopApplyButtons(ui);
      if (kind == cryo::SinkKind::Setpoint)
        check(!b.showDxApply && !b.showEvaporatorApply, ctag + "setpoint ⇒ no Apply button");
      else
        check(!b.showDxApply && b.showEvaporatorApply, ctag + "only the Evaporator button");
    }
  }

  // The curve plot is withheld (with a note) when the result is stale or the pump has no curve.
  {
    const cryo::PlateLoopResult r = secondaryResult(cryo::SinkKind::Setpoint, true);
    const auto stale = presentLoopSecondaryResults(r, curvePump, false);
    check(stale.has_value() && !stale->curveRows.empty() && !stale->curvePlot.has_value() &&
              stale->curvePlotNote.has_value(),
          "test 9: a stale result keeps the curve rows and plots no curve");
    cryo::PumpSpec fixed;
    fixed.mdot = 0.53;
    const auto noCurve = presentLoopSecondaryResults(r, fixed, true);
    check(noCurve.has_value() && !noCurve->curvePlot.has_value() && noCurve->curvePlotNote.has_value(),
          "test 9: no authored curve ⇒ no plot, a note");
  }

  // The Reynolds tone reads the engine's laminar flags, never a threshold of its own (2F.8, ruling
  // 43): each case below is one where a Re < 2300 rule and the flag disagree.
  {
    using cryostudio::ui::PlateResultTone;
    cryo::PlateLoopResult r = secondaryResult(cryo::SinkKind::Setpoint, false);
    r.secondary->reynolds.supply = 1850.0;  // below 2300, but the engine says turbulent
    r.secondary->reynolds.ret = 4100.0;
    r.secondary->laminar.supply = false;
    r.secondary->laminar.ret = false;
    const auto turb = presentLoopSecondaryResults(r, std::nullopt, true);
    const auto* re1 = turb ? findRow(turb->rows, "Reynolds") : nullptr;
    check(re1 != nullptr && re1->tone == PlateResultTone::Default &&
              re1->tooltip.has_value() &&
              re1->tooltip->find("laminar") == std::string::npos,
          "2F.8: Re 1850 with both laminar flags false is not warned");
    r.secondary->reynolds.supply = 5400.0;
    r.secondary->reynolds.ret = 4100.0;  // above 2300, but the engine says laminar
    r.secondary->laminar.ret = true;
    const auto lam = presentLoopSecondaryResults(r, std::nullopt, true);
    const auto* re2 = lam ? findRow(lam->rows, "Reynolds") : nullptr;
    check(re2 != nullptr && re2->tone == PlateResultTone::Warning &&
              re2->tooltip.has_value() &&
              re2->tooltip->find("LINE_LAMINAR") != std::string::npos &&
              re2->tooltip->find("2300") == std::string::npos,
          "2F.8: Re 4100 with laminar.ret true is warned, and the hint names no threshold");
  }

  // Edge rows: no freeze point; a freeze margin inside the band; no residual.
  {
    cryo::PlateLoopResult r = secondaryResult(cryo::SinkKind::Setpoint, true);
    r.secondary->freezeT.reset();
    r.secondary->freezeMarginK.reset();
    r.secondary->pumpCurveResidual.reset();
    const auto v = presentLoopSecondaryResults(r, curvePump, true);
    const auto* margin = v ? findRow(v->rows, "Freeze margin") : nullptr;
    check(margin != nullptr && margin->value == "not known (no freeze guard)",
          "test 9: a HEOS liquid has no freeze margin row value");
    const auto* res = v ? findRow(v->curveRows, "Curve \xE2\x88\x92 system") : nullptr;
    check(res != nullptr && res->value == kEmDash, "test 9: no residual ⇒ an em dash");
    r.secondary->freezeT = 254.0;
    r.secondary->freezeMarginK = 4.15;
    const auto w = presentLoopSecondaryResults(r, curvePump, true);
    const auto* m2 = w ? findRow(w->rows, "Freeze margin") : nullptr;
    check(m2 != nullptr && m2->tone == PlateResultTone::Warning,
          "test 9: a margin inside kCoolantFreezeMarginK is a warning");
    // A degenerate bar (all zero) is not drawn.
    r.dPCommon = 0;
    r.secondary->lineDrops = {};
    const auto z = presentLoopSecondaryResults(r, curvePump, true);
    check(z.has_value() && !z->dpBar.has_value(), "test 9: a zero ΔP draws no bar");
  }

  // The Evaporator Apply status: its own success text, refusals as presentPlateApplyStatus.
  check(!presentEvaporatorApplyStatus(std::nullopt).has_value(), "apply status: none until pressed");
  const auto ok = presentEvaporatorApplyStatus(cryo::app::AppState::ApplyResult{true, {}});
  check(ok.has_value() && ok->tone == PlateResultTone::Ok &&
            ok->text == "Applied return T and " + kMdot + kMiddleDot + "cp to the Evaporator part " +
                            kEmDash + " solve the cycle again to see the effect.",
        "apply status: success names the Evaporator part");
  const cryo::app::AppState::ApplyResult refused{false, "Multiple evaporator parts in the graph"};
  const auto no = presentEvaporatorApplyStatus(refused);
  check(no.has_value() && no->text == presentPlateApplyStatus(refused)->text &&
            no->tone == PlateResultTone::Critical,
        "apply status: a refusal reuses presentPlateApplyStatus");
}

}  // namespace

int main() {
  using cryo::LoopPhase;
  using cryo::app::LoopInletSource;
  using cryostudio::ui::loopCostNote;
  using cryostudio::ui::loopInletReadout;
  using cryostudio::ui::loopTopologyLabel;
  using cryostudio::ui::LoopResultsView;
  using cryostudio::ui::PlateResultTone;
  using cryostudio::ui::presentLoopResults;

  // ---- loopTopologyLabel: the four shapes + the count grammar + the clamp.
  check(loopTopologyLabel(1, 1) == "1 " + kMultiply + " 1 = 1 station" + kSep + "single station",
        "topology 1 × 1: single station (singular count)");
  check(loopTopologyLabel(1, 3) == "1 " + kMultiply + " 3 = 3 stations" + kSep + "series",
        "topology 1 × 3: series");
  check(loopTopologyLabel(3, 1) == "3 " + kMultiply + " 1 = 3 stations" + kSep + "parallel manifold",
        "topology 3 × 1: parallel manifold");
  check(loopTopologyLabel(2, 2) == "2 " + kMultiply + " 2 = 4 stations" + kSep +
                                       "parallel branches of series stations",
        "topology 2 × 2: parallel branches of series stations");
  check(loopTopologyLabel(0, -3) == loopTopologyLabel(1, 1),
        "topology: non-positive counts clamp to 1 × 1");

  // ---- loopCostNote: present-IFF N > 4.
  check(!loopCostNote(2, 2).has_value() && !loopCostNote(1, 4).has_value() &&
            !loopCostNote(4, 1).has_value(),
        "cost note: four stations or fewer ⇒ none");
  check(loopCostNote(5, 1) ==
            std::optional<std::string>("5 stations " + kEmDash +
                                       " every station is a full plate solve, and parallel "
                                       "branches re-solve each split iteration."),
        "cost note: five stations ⇒ the pinned sentence");
  check(loopCostNote(2, 3).has_value() && loopCostNote(2, 3)->rfind("6 stations ", 0) == 0,
        "cost note: 2 × 3 counts six stations");

  // ---- loopInletReadout: Manual ⇒ nullopt; FromCycle ⇒ the no-cycle advisory or the composed line
  // off cycleResult.loops[0] + state point "4" (the app_state FromCycle rule).
  {
    const std::string noCycle = "No solved cycle " + kEmDash +
                                " the loop inlet cannot be read. Solve the cycle first or pick manual.";
    cryo::app::AppState st;
    check(!loopInletReadout(st, LoopInletSource::Manual).has_value(),
          "inlet readout: manual ⇒ none (no cycle)");
    check(loopInletReadout(st, LoopInletSource::FromCycle) == std::optional<std::string>(noCycle),
          "inlet readout: from cycle without a cycle result ⇒ the no-cycle advisory");

    auto cyc = std::make_shared<cryo::SystemResult>();
    cyc->ok = false;
    cryo::LoopResult loop;
    loop.loopId = "loop-low";
    loop.refrigerant = "R134a";
    loop.massFlow = 0.0123456;  // 12.3456 g/s ⇒ "12.35" (half-expand at 2 digits)
    cyc->loops.push_back(loop);
    st.cycleResult = cyc;
    check(loopInletReadout(st, LoopInletSource::FromCycle) == std::optional<std::string>(noCycle),
          "inlet readout: a NOT-ok cycle result reads as no solved cycle");

    auto okNoP4 = std::make_shared<cryo::SystemResult>(*cyc);
    okNoP4->ok = true;
    st.cycleResult = okNoP4;
    check(loopInletReadout(st, LoopInletSource::FromCycle) == std::optional<std::string>(noCycle),
          "inlet readout: an ok cycle without state point 4 reads as no solved cycle");

    auto solved = std::make_shared<cryo::SystemResult>(*okNoP4);
    cryo::StatePoint p3;
    p3.id = "3";
    p3.P = 9e5;
    p3.h = 100e3;
    cryo::StatePoint p4;
    p4.id = "4";
    p4.P = 312345.0;  // 3.12345 bar ⇒ "3.12"
    p4.h = 251234.0;  // 251.234 kJ/kg ⇒ "251.2"
    solved->loops[0].statePoints = {p3, p4};
    st.cycleResult = solved;
    check(loopInletReadout(st, LoopInletSource::FromCycle) ==
              std::optional<std::string>("from cycle: R134a" + kSep + "12.35 g/s" + kSep +
                                         "3.12 bar" + kSep + "h 251.2 kJ/kg"),
          "inlet readout: the composed from-cycle line (refrigerant · ṁ · P4 · h4)");
    check(!loopInletReadout(st, LoopInletSource::Manual).has_value(),
          "inlet readout: manual ⇒ none even with a solved cycle");
  }

  // ---- presentLoopResults on the hand-built 2 × 2 result (two-phase).
  {
    const cryo::PlateLoopResult r = twoByTwo();
    const LoopResultsView v = presentLoopResults(r, 1, LoopPhase::TwoPhase);
    check(v.title == "Loop of plates (2 " + kMultiply + " 2)", "results: title names B × S");
    check(!v.error.has_value(), "results: an ok result carries no error");
    check(v.rows.size() == 6, "results: six whole-loop rows (Ledinegg present)");
    check(v.rows.size() == 6 && v.rows[0].label == "Total duty" && v.rows[0].value == "400 W" &&
              v.rows[0].tone == PlateResultTone::Default && !v.rows[0].chip,
          "results: Total duty row");
    check(v.rows.size() == 6 && v.rows[1].label == "Common " + kDelta + "P" &&
              v.rows[1].value == "5 kPa",
          "results: Common ΔP row in kPa");
    check(v.rows.size() == 6 && v.rows[2].label == "Split" && v.rows[2].value == "converged" &&
              v.rows[2].tone == PlateResultTone::Ok && v.rows[2].chip &&
              v.rows[2].tooltip ==
                  std::optional<std::string>("3 iterations" + kSep + "spread 0.0042"),
          "results: Split chip (converged, Ok) with the iterations · spread tooltip");
    check(v.rows.size() == 6 && v.rows[3].label == "Flow ratio" && v.rows[3].value == "1.5" &&
              v.rows[3].tone == PlateResultTone::Default && !v.rows[3].chip &&
              v.rows[3].tooltip == std::optional<std::string>("max / min branch mass flow"),
          "results: Flow ratio row — exactly 1.5 stays Default");
    check(v.rows.size() == 6 && v.rows[4].label == "Ledinegg" && v.rows[4].value == "risk" &&
              v.rows[4].tone == PlateResultTone::Warning && v.rows[4].chip &&
              v.rows[4].tooltip ==
                  std::optional<std::string>("A branch's " + kDelta + "P fell as its flow rose " +
                                             kEmDash +
                                             " the split can be multi-valued (LOOP_LEDINEGG_RISK)."),
          "results: Ledinegg chip names the code when the warning FIRED");
    check(v.rows.size() == 6 && v.rows[5].label == "Mixed exit" &&
              v.rows[5].value == "x 0.4" + kSep + "0 " + kDegree + "C",
          "results: two-phase mixed exit shows quality · temperature");

    check(v.table.size() == 4, "results: four station rows, branch-major");
    check(v.table.size() == 4 &&
              sameRow(v.table[0], "b1s1", "12", "0 " + kDegree + "C", "x 0.35", "5", "100",
                      "27 " + kDegree + "C", false),
          "results: station b1s1 cells");
    check(v.table.size() == 4 &&
              sameRow(v.table[1], "b1s2", "12", "0 " + kDegree + "C", "x 0.5", "4.5", "100",
                      "37 " + kDegree + "C", false),
          "results: station b1s2 cells");
    check(v.table.size() == 4 &&
              sameRow(v.table[2], "b2s1", "8", "0 " + kDegree + "C", "x 0.45", "3", "100",
                      "37 " + kDegree + "C", false),
          "results: station b2s1 cells");
    check(v.table.size() == 4 &&
              sameRow(v.table[3], "b2s2", "8", "0 " + kDegree + "C", kEmDash, kEmDash, kEmDash,
                      kEmDash, true),
          "results: a FAILED station keeps id/ṁ/T in, em-dashes the rest, tone Warning");
    check(v.stationChoices ==
              std::vector<std::string>{"b1s1", "b1s2 (hottest)", "b2s1", "b2s2"},
          "results: station choices — the hottest suffix lands on the LOWER index of a Tmax tie");
    check(v.selected == 1, "results: an in-range selection is kept");
    check(presentLoopResults(r, 7, LoopPhase::TwoPhase).selected == 3 &&
              presentLoopResults(r, -2, LoopPhase::TwoPhase).selected == 0 &&
              presentLoopResults(r, 2, LoopPhase::TwoPhase).selected == 2,
          "results: selection clamps into [0, N − 1]");
    check(v.warnings.size() == 1 && v.warnings[0].code == "LOOP_LEDINEGG_RISK" &&
              v.warnings[0].message == "a branch's pressure drop fell as its flow rose",
          "results: the LOOP_* warning list passes through verbatim");
  }

  // ---- Variants: tones, the code-naming rule, the absent chip, the not-converged arm.
  {
    cryo::PlateLoopResult r = twoByTwo();
    r.ratio = 1.51;
    r.warnings.clear();  // ledinegg flagged but the warning is NOT on the list
    const LoopResultsView v = presentLoopResults(r, 0, LoopPhase::TwoPhase);
    check(v.rows.size() == 6 && v.rows[3].value == "1.51" &&
              v.rows[3].tone == PlateResultTone::Warning,
          "results: Flow ratio strictly above 1.5 tones Warning");
    check(v.rows.size() == 6 && v.rows[4].label == "Ledinegg" &&
              v.rows[4].tooltip ==
                  std::optional<std::string>("A branch's " + kDelta + "P fell as its flow rose " +
                                             kEmDash + " the split can be multi-valued."),
          "results: Ledinegg tooltip names NO code when the warning did not fire");

    r.ledinegg = false;
    r.splitConverged = false;
    r.splitIterations = 12;
    r.spread = 0.123456;
    const LoopResultsView w = presentLoopResults(r, 0, LoopPhase::TwoPhase);
    check(w.rows.size() == 5 && w.rows[4].label == "Mixed exit",
          "results: no Ledinegg row when ledinegg is false");
    check(w.rows.size() == 5 && w.rows[2].value == "not converged" &&
              w.rows[2].tone == PlateResultTone::Warning && w.rows[2].chip &&
              w.rows[2].tooltip ==
                  std::optional<std::string>("12 iterations" + kSep + "spread 0.1235"),
          "results: the not-converged Split chip tones Warning (spread at 4 digits)");
  }

  // ---- Single-phase: sensible exit forms (temperature only) in the mixed-exit row and the table.
  {
    cryo::PlateLoopResult r = twoByTwo();
    r.mixedExit = state(305.15, std::nullopt);
    for (cryo::PlateLoopBranchResult& b : r.branches)
      for (cryo::PlateLoopStationResult& s : b.stations) {
        s.inlet.quality.reset();
        s.outlet.quality.reset();
      }
    r.branches[0].stations[0].outlet.temperature = 275.15;
    const LoopResultsView v = presentLoopResults(r, 0, LoopPhase::SinglePhase);
    check(v.rows.size() == 6 && v.rows[5].value == "32 " + kDegree + "C",
          "results: single-phase mixed exit is the temperature alone");
    check(v.table.size() == 4 && v.table[0].tOut == "2 " + kDegree + "C" &&
              v.table[1].tOut == "0 " + kDegree + "C",
          "results: single-phase T out cells are temperatures");
    // A two-phase call on a state WITHOUT a quality falls back to the temperature form too.
    const LoopResultsView t = presentLoopResults(r, 0, LoopPhase::TwoPhase);
    check(t.rows.size() == 6 && t.rows[5].value == "32 " + kDegree + "C" &&
              t.table[0].tOut == "2 " + kDegree + "C",
          "results: two-phase with an absent quality falls back to the temperature form");
  }

  // ---- A NOT-ok loop result: no whole-loop rows, the error surfaced, solved stations kept.
  {
    cryo::PlateLoopResult r = twoByTwo();
    r.ok = false;
    r.error = "cancelled";
    r.cancelled = true;
    const LoopResultsView v = presentLoopResults(r, 3, LoopPhase::TwoPhase);
    check(v.rows.empty() && v.error == std::optional<std::string>("cancelled") &&
              v.table.size() == 4 && v.selected == 3,
          "results: a not-ok loop shows no loop rows, carries the error, keeps the stations");
    r.error.reset();
    check(presentLoopResults(r, 0, LoopPhase::TwoPhase).error ==
              std::optional<std::string>("Unknown error"),
          "results: a not-ok loop without a message falls back to Unknown error");
  }

  // ---- Empty result: nothing to select.
  {
    cryo::PlateLoopResult r;
    r.ok = true;
    const LoopResultsView v = presentLoopResults(r, 5, LoopPhase::TwoPhase);
    check(v.title == "Loop of plates (0 " + kMultiply + " 0)" && v.table.empty() &&
              v.stationChoices.empty() && v.selected == 0 && v.rows.size() == 5,
          "results: an empty result titles 0 × 0, has no stations, selection 0");
  }

  // ---- The registry codes the model keys on are real (ui NOTE 7).
  check(cryo::isRegisteredCode(std::string(cryostudio::ui::kLoopLedineggRisk)) &&
            cryo::isRegisteredCode(std::string(cryostudio::ui::kLoopSplitNotConverged)),
        "LOOP_LEDINEGG_RISK / LOOP_SPLIT_NOT_CONVERGED are registered codes");

  // ---- E18 2F.2.
  chillerToggleRules();
  everyFluidRowIsExplicit();
  panelAuthoringReproducesFixture();
  settersAreOneUndoStep();
  droppedFluidIsRefused();
  cardAndButtonViews();
  heatToFluidStaysReachable();
  rendererSupport();

  // ---- E18 2F.5.
  coolantPreviewView();

  // ---- E18 2F.6.
  resultsAndButtons();

  if (failures == 0) std::printf("loop_panel_model_test: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
