// ============================================================================================
// ui/platelab/plate_panels.hpp — the four plate-lab cards: Geometry (MeshPanel.tsx),
// Plate sim (ControlsPanel.tsx), Refrigerant channels (ChannelsCard.tsx), Results
// (ResultsPanel.tsx).
//
// [F]-OWNED CONTRACT (E3/N7.0). Panels are 1:1 behavioral ports of their .tsx namesakes:
// same section titles, field order, labels, hints, warning texts and formatting digits —
// strings byte-verbatim (they are the parity review's checklist). All reads/writes go to
// cryo::app::AppState (the authoritative store, N7 plan of record): panels mutate
// st.plate.* fields directly (the web setPlate is a plain merge with no side effects) and
// call store actions (setPlateMesh, applyPlateToLoop) where the web does. NO solver, dialog,
// or Vulkan calls in this TU — those are shell services injected via PlateLabActions
// (the ChromeActions precedent).
//
// NumberField: this TU implements the PLATE-LAB NumberField (NumberField.tsx — a DIFFERENT
// web component from the Builder Inspector's NumRow; the N6 inspector implementation stays
// untouched). Semantics: edits buffer in a draft while the item is active; commit on
// blur/deactivate ONLY when the text differs from fmtNum(value, digits) (untouched
// focus+blur never re-commits); Enter commits (blur); Escape reverts the draft (the N6
// "Escape deactivates, web stays focused" deviation carries over); commit parses via
// parseFloat semantics, rejects non-finite, clamps to [min, max]; while NOT active the text
// re-syncs to fmtNum(value, digits) = jsNumberString(jsRoundTo(v, digits)) (String(Number(
// v.toFixed(digits))) — trailing zeros stripped). Draft buffers are keyed by the
// fully-scoped ImGui id (PushID discipline per panel — the N6 MAJOR-finding rule).
//
// Displayed-bytes deviations (recorded here, panel authors add no new ones without an [F]
// note): (1) no <input type=number> spinner arrows (N6 precedent); (2) the web's
// indeterminate progress animation renders as ImGui's cycling ProgressBar; (3) the
// "Remember camera view" checkbox binds the shell's session bool (persistCamera) — the web
// persists it in localStorage (uiPrefsStore), the native scope is the process lifetime;
// (4) file-read "busy" state is skipped — the native dialog + parseSTL are synchronous.
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "cryo/app/app_state.hpp"
#include "cryo/app/loadmap.hpp"

namespace cryostudio::ui {

/// STL source-unit dropdown (MeshPanel.tsx MeshUnit). Factors: mm 0.001, inch 0.0254, m 1.
/// Option labels verbatim: "mm (typical CAD export)", "inch", "m".
enum class MeshUnit : uint8_t { Mm, Inch, M };

/// Transient plate-lab panel state (mirrors the components' useState locals). Owned by the
/// shell (ShellState), reset never — mirrors the web components staying mounted per session.
struct PlateLabUiState {
  MeshUnit stlUnit{MeshUnit::Mm};
  /// Geometry-panel error line (STL import / sample failures), verbatim formats:
  /// "Couldn't read \"{file}\" as STL — {msg}" / "Sample plate unavailable — {msg}".
  std::optional<std::string> geoError;
  cryo::app::LoadMapUiState loadmap;
  /// Results-panel "Apply duty + ΔP to loop" inline status (ok ⇒ the fixed success line,
  /// else the store-returned reason). nullopt until first pressed.
  std::optional<cryo::app::AppState::ApplyResult> applyStatus;
};

/// Shell services the panels invoke (the ChromeActions pattern; wired in main.cpp):
struct PlateLabActions {
  /// Native STL open dialog (filter "*.stl"); nullopt = cancelled. The PANEL then reads the
  /// file, parseSTL + scaleMesh(unit factor) and setPlateMesh (MeshPanel.tsx loadFile),
  /// surfacing errors in geoError — only the dialog needs the shell (hwnd).
  std::function<std::optional<std::string>()> openStlDialog;
  /// Run button (ControlsPanel.tsx runPlate): the shell drives beginRunPlate() → solver
  /// thread (sat table built worker-side when the spec needs it) → finish/fail via the
  /// frame poll. Panels only call this thunk; canRun gating (mesh && !running) is theirs.
  std::function<void()> runPlate;
};

/// The plate-lab NumberField (NumberField.tsx; semantics in the header comment above) as a
/// shared widget — the load-map editor's preset/power fields use it too. Draws the input (+
/// optional suffix) at the current cursor; returns the committed value IN DISPLAY UNITS when
/// (and only when) a commit happened this frame, else nullopt. Draft text is keyed by the
/// fully-scoped ImGui id of `label` (callers PushID their row/selection scope). The web
/// `step` prop is dropped with the spinner arrows (recorded deviation (1)).
/// `inputWidthPx` < 0 ⇒ the input fills the remaining row minus the suffix (the panel
/// .pl-field default); ≥ 0 ⇒ fixed input width — the load-map preset/source rows use this so
/// their trailing buttons (Apply / dup / ×) keep fitting on the row (N7 gate fix: the
/// fill-width default clipped them past the column edge).
std::optional<double> plateNumberField(const char* label, double value, int digits,
                                       std::optional<double> min, std::optional<double> max,
                                       const char* suffix, bool disabled = false,
                                       float inputWidthPx = -1.0f);

/// Left column, card 1 — "Geometry": STL units combo, Import STL… / Use sample plate,
/// error line, mesh info grid (File / Triangles / Bounding box) or the no-mesh hint,
/// expectedMeshName re-import hint, "Remember camera view" checkbox (binds persistCamera).
void drawGeometryPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions, bool& persistCamera);

/// Left column, cards 2+3 — "Plate sim" (material combo + custom k, coolant HTC, coolant
/// temperature radio pair + manual °C field, wetted surfaces combo + help line, voxel size +
/// grid-cell estimate + slow/cap warnings, Run button + progress) then the "Refrigerant
/// channels" card (ChannelsCard.tsx: enable, source, manual inlet-state fields, correlation,
/// port readouts + Auto-propose/Clear via cryo::app::proposePorts). ChannelsCard is drawn by
/// this call (the web ControlsPanel renders <ChannelsCard/> as its sibling).
void drawPlateSimPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions);

/// Right column, card 2 — "Results": no-result/error/ok states, readout grid (Tmax hot-
/// colored, TbaseAvg, Rjc, ΔT to coolant = Rjc·totalPower, total power, wetted area cm²,
/// energy balance % green/amber on |pct|<1, iterations), junction estimates
/// (cryo::app::junctionEstimates, web guards verbatim), the E1 channels block (duty,
/// vs-loop-Qevap 5% warn, converged chip, total ΔP, mixed exit SH, TXV-setpoint discrepancy
/// line, 7-column per-channel table, accuracy chip, "Apply duty + ΔP to loop" +
/// applyStatus line), warning list colored by severity.
void drawPlateResultsPanel(cryo::app::AppState& st, PlateLabUiState& ui);

}  // namespace cryostudio::ui
