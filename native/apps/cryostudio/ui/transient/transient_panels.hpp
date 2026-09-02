// ============================================================================================
// ui/transient/transient_panels.hpp — the native-only transient UI surfaces + the shell seam.
//
// D-E9-12 five surfaces: profile editor, transient controls (spec + run/CANCEL + progress), the
// Tj-vs-time chart, the timeline scrubber (into the existing field-agnostic viewport), and the
// transient results section. Each is a NEW file with its own view-model (transient_view_model /
// transient_results_model / tj_chart_model); none mirror plate_panel_model/results_panel_model.
//
// The run/cancel/scrub controller seam is coded against Lane C's SolverThread mailbox SKETCH
// (submitTransient / requestTransientCancel / submitScrub / takeTransientResult / takeScrubResult;
// progress via progressSnapshot()). The seam speaks the transient view types below; the shell
// (window_app.cpp) adapts them to Lane B's cryo::plate types + Lane C's mailbox at integration.
// ============================================================================================
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "ui/platelab/plate_viewport.hpp"  // PlateViewportGeometry / Cache / Deps
#include "ui/transient/transient_results_model.hpp"
#include "ui/transient/transient_view_model.hpp"

namespace cryo {
struct PlateSimResult;
}
namespace cryo::plate {
struct TransientResult;
}

namespace cryostudio::ui {

// --------------------------------------------------------------------------------------------
// Controller seam — ACTION callbacks the shell fills (the PlateLabActions pattern). Read-side
// data arrives via TransientLiveData below, assembled by the shell from the mailbox each frame.
// --------------------------------------------------------------------------------------------
struct TransientController {
  /// Run: assemble the PlateSimInput + TransientSpec from the store/UI and submitTransient.
  std::function<void()> submit;
  /// CANCEL: requestTransientCancel (cooperative — stops between steps, publishes the partial).
  std::function<void()> cancel;
  /// Scrub a non-keyframe step: submitScrub(stepIndex) (coalescing — newest wins).
  std::function<void(int stepIndex)> requestScrub;
  /// Compile a preset's params to a PWL profile. Defaults (set by the shell) to
  /// compilePresetProfileFallback; Lane B's canonical generator is swapped in at integration.
  std::function<TransientProfile(TransientPresetKind, const TransientPresetParams&, double)>
      compilePreset;
  /// CSV import for the selected source: open a file dialog, parse + canonical-resample via
  /// Lane B's CSV compile, return the resampled PWL (the raw CSV is never stored). nullopt ⇒
  /// cancelled or failed (the reason is surfaced by the shell). Absent callback ⇒ button hidden.
  std::function<std::optional<TransientProfile>()> importCsv;
  /// [QW-5] CSV EXPORT of the last adopted march's series (t, T_max, per-source T_j, pool
  /// state, γ film fraction): save dialog + write, columns assembled by the shell from the
  /// retained run. Absent callback ⇒ button hidden. Failures surface via the chrome toast.
  std::function<void()> exportCsv;
};

// --------------------------------------------------------------------------------------------
// One Tj-vs-time series for the chart (aligned to the shared timeS axis).
// --------------------------------------------------------------------------------------------
struct TjChartSeries {
  std::string label;
  std::vector<double> valuesK;  ///< aligned to TransientLiveData::timeS
  bool isTmax{false};           ///< the T_max envelope — drawn hot + bold
};

// --------------------------------------------------------------------------------------------
// Read-side snapshot — assembled by the shell from Lane C's mailbox + Lane B's TransientResult.
// Empty/absent members keep every surface in its honest pre-run state, so the UI compiles and
// the exe launches before Lanes B/C land.
// --------------------------------------------------------------------------------------------
struct TransientLiveData {
  bool running{false};
  std::optional<double> progressPct;  ///< 0..100 (nullopt ⇒ indeterminate)
  std::string progressNote;           ///< setup phase, cancellation acknowledgement, or "t = … s"
  int totalSteps{0};                  ///< march length (slider range; 0 ⇒ no run yet)

  /// Latest finished (or cancelled-partial) result, summarized. nullptr ⇒ no result yet.
  const TransientResultsSummary* summary{nullptr};

  /// [QW-4] the RETAINED previous march's summary (scalars + metadata kept-copy, made at
  /// submit instead of clearing) — the tweak-run-compare loop's memory. Rendered as one
  /// "Last march: …" line, including while the next march runs. nullptr ⇒ nothing retained.
  const TransientResultsSummary* previousSummary{nullptr};

  /// E9α refusal surfacing (integration seam 2e): the march REFUSES unsupported rigs honestly
  /// (Lane B's TRANSIENT_UNSUPPORTED_MODE / TRANSIENT_MATERIAL_INCAPABLE / BAD_SPEC / …) —
  /// the UI must show that instead of silently doing nothing. Set ⇒ the last march ended
  /// ok=false with this message (summary is null then).
  std::optional<std::string> error;
  /// "CODE: message" lines from the last march (info/warn — e.g. TRANSIENT_CHF_APPROX badging
  /// the frozen-qCHF chfRatio diagnostic, TRANSIENT_PROFILE_UNMATCHED). Rendered as warn rows.
  std::vector<std::string> warningLines;

  // Chart data (scalar series are always retained — negligible memory, D-E9 memory strategy).
  std::vector<double> timeS;
  std::vector<TjChartSeries> series;
  std::optional<double> junctionLimitK;

  // Scrubber metadata.
  std::vector<int> keyframeSteps;    ///< sorted; steps whose full field is in the ring
  std::vector<int> tickSteps;        ///< breakpoint + peak steps (slider tick marks)
  int peakStep{-1};

  /// Field for the currently shown step, adapted to a PlateSimResult for the field-agnostic
  /// viewport (a kept keyframe, or a re-march response). null ⇒ nothing to show yet.
  std::shared_ptr<const cryo::PlateSimResult> scrubbedResult;
  /// The step index `scrubbedResult` holds (keyframe or re-march response). -1 ⇒ none. The
  /// scrubber compares this to its selected step to clear the pending indicator once the field
  /// for the requested step has arrived.
  int scrubbedStep{-1};

  /// E9/β (D-E9β-9): SHARED handle onto the adopted march result — the pool-state series is
  /// read from here per-step (a shared_ptr, never a per-frame copy — the N-10 obligation
  /// applied to the β touch of this seam). Consumers read POOL data only; the scalar chart
  /// series above stay the copies they were in α. null ⇒ no adopted result. Frozen marches
  /// carry EMPTY pool series (present-IFF), so pool readouts self-hide.
  std::shared_ptr<const cryo::plate::TransientResult> result;

  /// [QW-3] the displayed march (summary OR refusal) no longer matches the current
  /// spec/profiles/plate input — chart, results, and scrubber render a stale marker (the
  /// cycle's asterisk idiom; audit T4-F2). Computed by the shell from its submit snapshot.
  bool stale{false};
};

// --------------------------------------------------------------------------------------------
// Shared number field (the number_field_model blur-commit pattern, transient-slice-local so it
// never depends on PlateLabUiState). Returns a committed value only on the commit frame.
// Defined in transient_view.cpp.
// --------------------------------------------------------------------------------------------
std::optional<double> transientNumberField(TransientUiState& ui, const char* id, double value,
                                           int digits, std::optional<double> minV,
                                           std::optional<double> maxV, const char* suffix = nullptr,
                                           bool disabled = false, float inputWidthPx = -1.0f,
                                           const char* tooltip = nullptr);

// --- the five surfaces ----------------------------------------------------------------------

/// Surface 1 — per-source power profile editor: source picker, PWL breakpoint table, preset row,
/// CSV import. Sources without a profile show their static-power passthrough. (profile_editor.cpp)
void drawTransientProfileEditor(cryo::app::AppState& st, TransientUiState& ui,
                                const TransientController& controller);

/// Surface 2 — transient controls: duration, dt policy, frame budget, junction limit, Run/CANCEL,
/// progress. (transient_panel.cpp)
void drawTransientControls(cryo::app::AppState& st, TransientUiState& ui,
                           const TransientController& controller, const TransientLiveData& live);

/// Surface 3 — Tj-vs-time chart with the junction-limit rule, peak marker, hover readout, and an
/// optional highlight at the scrubbed time. `filmEpisodes` (E9/γ, D-E9γ-7): film-boiling episode
/// spans drawn as translucent EXPERIMENTAL-labeled overlay bands (empty for non-γ marches).
/// (tj_chart.cpp)
void drawTjChart(const std::vector<double>& timeS, const std::vector<TjChartSeries>& series,
                 std::optional<double> junctionLimitK, std::optional<double> highlightTimeS,
                 const std::vector<std::pair<double, double>>& filmEpisodes = {});

/// Surface 4 — timeline scrubber: slider over the march, breakpoint/peak tick marks, pending
/// re-march indicator. Drives ui.scrubber + the controller's requestScrub. (transient_scrubber.cpp)
void drawTransientScrubber(TransientUiState& ui, const TransientController& controller,
                           const TransientLiveData& live);

/// Surface 5 — transient results section (peak Tj + source + when, time-to-limit,
/// time-above-limit, timeToCHF, energy ledger, march metadata; [QW-5] the Export CSV…
/// affordance via the controller). (transient_results.cpp)
void drawTransientResultsSection(const TransientLiveData& live,
                                 const TransientController& controller);

/// Window composition — lays out the five surfaces + the scrubbed-field viewport in the dockable
/// "Transient load" window. The viewport reuses the field-agnostic drawPlateViewport with
/// its own texture cache (shell-owned). (transient_view.cpp)
void drawTransientWindow(cryo::app::AppState& st, TransientUiState& ui,
                         const TransientController& controller, const TransientLiveData& live,
                         const PlateViewportGeometry& geometry, PlateViewportCache& viewportCache,
                         const PlateViewportDeps& deps, double materialK);

}  // namespace cryostudio::ui
