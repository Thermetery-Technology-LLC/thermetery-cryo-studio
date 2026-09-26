// ============================================================================================
// loop_panel_model.cpp - pure Loop-of-plates card + results formatting/presentation policy.
// No web twin — D-E13-11. Non-ASCII UI bytes are explicit UTF-8 escapes (the
// results_panel_model.cpp idiom) so the literals are independent of the host source encoding.
// ============================================================================================
#include "ui/platelab/loop_panel_model.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

#include "cryo/app/units.hpp"
#include "ui/platelab/plate_warning_codes.hpp"  // kLoopLedineggRisk (ui NOTE 7)

namespace cryostudio::ui {

namespace {

using cryo::app::fmt;
using cryo::app::fmtDeltaP;
using cryo::app::fmtH;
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

}  // namespace cryostudio::ui
