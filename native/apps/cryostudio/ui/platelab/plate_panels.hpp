// ============================================================================================
// ui/platelab/plate_panels.hpp — the four plate-lab cards: Geometry (MeshPanel.tsx),
// Plate sim (ControlsPanel.tsx), Refrigerant channels (ChannelsCard.tsx), Results
// (ResultsPanel.tsx).
//
// [F]-OWNED CONTRACT (E3/N7.0). Panels are 1:1 behavioral ports of their .tsx namesakes:
// same section titles, field order, labels, hints, warning texts and formatting digits —
// strings byte-verbatim (they are the parity review's checklist). All reads/writes go to
// cryo::app::AppState (the authoritative store, N7 plan of record): panels mutate editable
// st.plate.* fields directly, then advance markPlateInputChanged() so an in-flight solve cannot
// publish against superseded inputs; mesh/result/progress use their dedicated store actions.
// Panels call store actions (setPlateMesh, applyPlateToLoop) where the web does. NO solver, dialog,
// or Vulkan calls in this TU — those are shell services injected via PlateLabActions
// (the ChromeActions precedent).
//
// NumberField: plate_panel_widgets.cpp implements the PLATE-LAB NumberField (NumberField.tsx — a DIFFERENT
// web component from the Builder Inspector's NumRow; the N6 inspector implementation stays
// untouched). Semantics: edits buffer in a draft while the item is active; commit on
// blur/deactivate ONLY when the text differs from fmtNum(value, digits) (untouched
// focus+blur never re-commits); Enter commits (blur); Escape reverts the draft (the N6
// "Escape deactivates, web stays focused" deviation carries over); commit parses via
// parseFloat semantics, rejects non-finite, clamps to [min, max]; while NOT active the text
// re-syncs through number_field_model's exact String(Number(v.toFixed(digits))) mirror
// (trailing zeros stripped). Draft buffers are keyed by the
// fully-scoped ImGui id (PushID discipline per panel — the N6 MAJOR-finding rule).
//
// Displayed-bytes deviations (recorded here, panel authors add no new ones without an [F]
// note): (1) no <input type=number> spinner/ArrowUp step behavior (N6 precedent); (2) the web's
// indeterminate progress animation renders as ImGui's cycling ProgressBar; (3) file-read
// "busy" state is skipped — the native dialog + parseSTL are synchronous. The "Remember
// camera view" checkbox is session-scoped on both sides (native ShellState; web uiPrefsStore).
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "cryo/app/app_state.hpp"
#include "ui/platelab/plate_lab_view_model.hpp"

namespace cryostudio::ui {

/// Shell services the panels invoke (the ChromeActions pattern; wired in window_app.cpp):
struct PlateLabActions {
  /// Native STL open dialog (filter "*.stl"); nullopt = cancelled. The PANEL then reads the
  /// file, parseSTL + scaleMesh(unit factor) and setPlateMesh (MeshPanel.tsx loadFile),
  /// surfacing errors in geoError — only the dialog needs the shell (hwnd).
  std::function<std::optional<std::string>()> openStlDialog;
  /// Run button (ControlsPanel.tsx runPlate): the panel emits this only after its own fields
  /// submit. The shell may queue it until sibling Plate Lab panels submit, then drives
  /// beginRunPlate() → solver thread → finish/fail via the frame poll. canRun gating is here.
  std::function<void()> runPlate;
  /// E13/P2 (D-E13-17): the Loop card's own "Run loop" button (native-only, no web twin). Same
  /// contract as runPlate: emitted after the card's fields submit; the shell queues it, then drives
  /// beginRunPlateLoop() → solver thread (submitPlateLoop) → finish/fail via the frame poll.
  std::function<void()> runPlateLoop;
};

/// Left column, card 1 — "Geometry" (geometry_panel.cpp): STL units combo, Import STL… / Use sample plate,
/// error line, mesh info grid (File / Triangles / Bounding box) or the no-mesh hint,
/// expectedMeshName re-import hint, "Remember camera view" checkbox (binds persistCamera).
void drawGeometryPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions, bool& persistCamera);

/// Left column, cards 2+3 (controls_panel.cpp) — "Plate sim" (material combo + custom k, coolant HTC, coolant
/// temperature radio pair + manual °C field, wetted surfaces combo + help line, voxel size +
/// grid-cell estimate + slow/cap warnings, Run button + progress) then the "Refrigerant
/// channels" card (ChannelsCard.tsx: enable, source, manual inlet-state fields, correlation,
/// port readouts + Auto-propose/Clear via cryo::app::proposePorts). ChannelsCard is drawn by
/// this call (the web ControlsPanel renders <ChannelsCard/> as its sibling).
/// `plateGpuEngine` binds the ShellState session toggle (native-only; the persistCamera
/// session-scope precedent) and `engineDesc` is SolverThread::engineDescription() — the last
/// backend disclosure line ("gpu — NVIDIA TITAN RTX"; empty before the first solve).
/// `cpuThreads` is the session CPU solver width, 0 for automatic sizing.
void drawPlateSimPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions, bool& plateGpuEngine,
                       int& cpuThreads, const std::string& engineDesc);

/// Right column, card 2 (results_panel.cpp) — "Results": no-result/error/ok states, readout grid (Tmax hot-
/// colored, TbaseAvg, Rjc, ΔT to coolant = Rjc·totalPower, total power, wetted area cm²,
/// energy balance % green/amber on |pct|<1, iterations), junction estimates
/// (cryo::app::junctionEstimates, web guards verbatim), the E1 channels block (duty,
/// vs-loop-Qevap 5% warn, converged chip, total ΔP, mixed exit SH, TXV-setpoint discrepancy
/// line, 7-column per-channel table, accuracy chip, "Apply duty + ΔP to loop" +
/// applyStatus line), warning list colored by severity.
void drawPlateResultsPanel(cryo::app::AppState& st, PlateLabUiState& ui);

}  // namespace cryostudio::ui
