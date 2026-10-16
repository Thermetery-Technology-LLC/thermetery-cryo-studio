// ============================================================================================
// Direct contract tests for the pure native Loop-of-plates card + results presenter
// (E13/P2, GUI acceptance (vii)). Every string is pinned byte-exactly; the loop result is
// hand-built (the results_panel_model_test convention — the REAL lane is gated in
// libs/coupled/tests/plate_loop_test.cpp).
// ============================================================================================
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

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

  if (failures == 0) std::printf("loop_panel_model_test: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
