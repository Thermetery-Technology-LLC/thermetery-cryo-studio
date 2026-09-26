// ============================================================================================
// loop_panel_model.hpp - pure, display-ready Loop-of-plates card + results presentation
// (E13/P2, D-E13-17). Renderers own layout only; this model owns every string, threshold,
// note and row. ImGui-free; links cryo_app only (the plain cryo/plate_loop.hpp types — never the
// CoolProp-gated cryo_coupled entry point). No web twin — D-E13-11.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/plate_loop_config.hpp"
#include "cryo/plate_loop.hpp"
#include "ui/platelab/results_panel_model.hpp"

namespace cryostudio::ui {

/// "{B} × {S} = {N} station(s) · {single station|series|parallel manifold|parallel branches of
/// series stations}". Non-positive counts clamp to 1.
std::string loopTopologyLabel(int branches, int stationsPerBranch);

/// The FromCycle inlet line: "from cycle: {refrigerant} · {ṁ g/s} · {P4 bar} · h {h4 kJ/kg}"
/// read off cycleResult.loops[0] + state point "4" (the app_state FromCycle rule), or the
/// "No solved cycle …" advisory when no solved loop / no p4 is available. Manual ⇒ nullopt.
/// `source` is passed explicitly: the persisted `plate.loop` block is WP-B's (the panel hands
/// `st.plate.loop->source`).
std::optional<std::string> loopInletReadout(const cryo::app::AppState& st,
                                            cryo::app::LoopInletSource source);

/// Present-IFF the loop has MORE than four stations: names the cost class of a loop run.
std::optional<std::string> loopCostNote(int branches, int stationsPerBranch);

/// One station of the 7-column loop table (branch-major). A FAILED station (plate.ok == false)
/// keeps its id / ṁ / T in (the inlet state was resolved before the solve) and em-dashes the
/// rest; tone Warning.
struct LoopStationRow {
  std::string id;
  std::string mdotGs;
  std::string tIn;
  std::string tOut;
  std::string deltaPKpa;
  std::string dutyW;
  std::string tMax;
  bool failed{false};
  PlateResultTone tone{PlateResultTone::Default};
};

struct LoopResultsView {
  std::string title;                        ///< "Loop of plates ({B} × {S})"
  /// Whole-loop rows: Total duty / Common ΔP / Split (chip) / Flow ratio / [Ledinegg chip] /
  /// Mixed exit. EMPTY when the loop result is not ok (see `error`).
  std::vector<PlateResultRow> rows;
  std::vector<LoopStationRow> table;        ///< branch-major, every recorded station
  std::vector<std::string> stationChoices;  ///< id + " (hottest)" on the hottest station
  int selected{0};                          ///< clamped into [0, table.size() − 1] (0 when empty)
  std::vector<cryo::SimWarning> warnings;   ///< the LOOP_* list, verbatim and unreordered
  /// Present IFF the loop result is not ok (the engine's message, "Unknown error" fallback).
  std::optional<std::string> error;
};

/// Pure presentation of a PlateLoopResult. `phase` picks the two-phase ("x …") or sensible
/// (temperature) exit forms; `selected` is the branch-major station index to clamp.
LoopResultsView presentLoopResults(const cryo::PlateLoopResult& result, int selected,
                                   cryo::LoopPhase phase);

}  // namespace cryostudio::ui
