// ============================================================================================
// ui/run_history_panel_model.hpp — everything the run-history panel decides or formats (E18
// 2E.4, spec 2E "Recording and UI"). No ImGui: ui/run_history_panel.cpp only draws what this
// returns, so the whole policy runs in a plain ctest (cryostudio::run_history_panel_model).
//
//  - RunRecord and the session stay SI. Conversion to screen units happens here, at the
//    presentation boundary: the unit comes from 2E.1's runMetricScreenUnit (the rule the GUI CSV
//    uses) and the text from cryo/app/units.hpp's formatters.
//  - A row's status is supplied by the caller (`RunStatusOf`): the panel passes 2E.2's
//    currentRunStatus through its RunFingerprintCache, so a row is current exactly when its
//    admission fingerprint equals the current-state fingerprint (E18 [F] ruling 38), and "stale:
//    engine updated" is 2E.2's engineUpdated check. Nothing here re-derives either rule.
//  - Deltas are 2E.1's runMetricDelta (same kind, same key, record minus baseline).
//  - Every action is a sidecar write through RunHistorySession, never a design-document edit:
//    RunHistory is derived state, joins no undo snapshot and never calls markUserEdit (spec 2E
//    "Data model", D-E18-7). Edit > Undo does not reach it; a delete is final.
// ============================================================================================
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "cryo/app/run_record.hpp"

namespace cryostudio {
class RunHistorySession;
}  // namespace cryostudio

namespace cryostudio::ui {

enum class RunChipTone { Ok, Warn, Danger, Muted };

struct RunHistoryChip {
  std::string text;
  RunChipTone tone{RunChipTone::Muted};
};

/// "current" (Ok), "stale: inputs changed" (Warn), "stale: engine updated" (Danger): 2E.1's
/// runStatusText for the text.
RunHistoryChip runStatusChip(cryo::app::RunStatus status);

/// Why a row is stale, for its tooltip; empty for Current.
std::string runStaleCause(cryo::app::RunStatus status, const cryo::app::RunRecord& record);

/// A metric value in screen units: "61.3 °C", "0.25 K/W", "12.40 kPa", "1.50 bar", "2.10 g/s",
/// "200 W", "3.21" (dimensionless). "—" for a non-finite value.
std::string runMetricText(const cryo::app::RunMetric& metric);

enum class RunDeltaSign { Positive, Negative, Zero, Unavailable };
RunDeltaSign runDeltaSign(double siDelta);

/// A signed delta of `metric`'s quantity in screen units: "+2.50 K" (a temperature delta is a
/// difference, so K, never °C), "-0.0300 K/W", "+3.10 kPa", "0 W". "—" when non-finite.
std::string runMetricDeltaText(const cryo::app::RunMetric& metric, double siDelta);

/// "2026-11-24 10:15:00 UTC" from "2026-11-24T10:15:00Z"; any other text unchanged.
std::string runRecordTimeText(const std::string& createdUtc);

/// A swept value in screen units, from RunRecord.sweepField's unit (sweep_runner's
/// sweepFieldUnit): "25.0 °C", "150 W", "2.00 g/s", "3000 rpm". The bare number for an unknown
/// field.
std::string runSweepValueText(const std::string& sweepField, double siValue);

struct RunMetricCell {
  std::string key;
  std::string label;  ///< "T max", "R jc", "ΔP", "Net capacity", "COP"; the key otherwise.
  std::string value;
  std::optional<std::string> delta;  ///< Set when the baseline is another record of this kind.
  RunDeltaSign sign{RunDeltaSign::Unavailable};
};

/// Which actions a row offers. Each one is a sidecar write, not a document edit.
struct RunRowActions {
  bool pin{false};     ///< An ok record that is not the baseline.
  bool unpin{false};   ///< The baseline record.
  bool rename{false};  ///< Any record (not a sweep group).
  bool remove{false};  ///< Any record, or a sweep group (all its points).
};

struct RunHistoryRowView {
  std::string id;      ///< Record id; for a group, its sweepId.
  bool group{false};   ///< A collapsed sweep: one row for every record with this sweepId.
  int depth{0};        ///< 1 for a point drawn under its expanded group.
  std::string index;   ///< "1", "2", ... over this kind's top-level rows; "" for a point.
  RunHistoryChip chip;
  std::string staleCause;  ///< Tooltip; empty when current (or a group).
  std::string label;       ///< The record label, else "Run <index>"; a group's sweep summary.
  bool labelIsPlaceholder{false};
  std::string time;
  bool ok{true};
  std::string error;   ///< A failed run's error ("solve failed" when it has none).
  bool baseline{false};
  std::vector<RunMetricCell> headline;  ///< The row's columns (see runHistoryView).
  std::vector<RunMetricCell> all;       ///< Every metric, for the tooltip.
  std::vector<std::string> memberIds;   ///< A group's record ids, in history order.
  bool expanded{false};                 ///< A group whose points are listed below it.
  RunRowActions actions;
};

struct RunHistoryView {
  std::string title;       ///< "Run history (3)".
  std::string statusLine;  ///< The session's statusLine(): a blocked sidecar or a write error.
  std::string baselineNote;
  std::string emptyText;   ///< Set when this kind has no record.
  std::vector<RunHistoryRowView> rows;
};

using RunStatusOf = std::function<cryo::app::RunStatus(const cryo::app::RunRecord&)>;

/// The panel for one kind: the records of `kind` in history order, each sweep collapsed into one
/// group row at its first point (its points follow it when its sweepId is in `expandedSweeps`).
/// Headline columns: T max, R jc and ΔP (when the record has dP) for a plate row; net capacity
/// and COP for a cycle row; each with its delta to the baseline when the baseline is another
/// record of the same kind. `statusLine` is RunHistorySession::statusLine().
RunHistoryView runHistoryView(const cryo::app::RunHistory& history, cryo::app::RunKind kind,
                              const RunStatusOf& statusOf, const std::string& statusLine,
                              const std::set<std::string>& expandedSweeps);

enum class RunHistoryActionKind { Pin, Unpin, Rename, Remove, RemoveGroup };

struct RunHistoryAction {
  RunHistoryActionKind kind{RunHistoryActionKind::Pin};
  std::string id;                    ///< Record id, or the sweepId for RemoveGroup.
  std::string label;                 ///< Rename only.
  std::vector<std::string> members;  ///< RemoveGroup only: the group's record ids.
};

/// A label pre-filled into the fixed rename buffer of `capacity` bytes (its terminating NUL
/// included): the longest prefix of `label` shorter than `capacity` that ends on a UTF-8
/// character boundary, so a long label is never cut inside a multi-byte sequence.
std::string runLabelEditPrefill(const std::string& label, std::size_t capacity);

// ---- the Plate Lab viewport's retained-result note (spec 2E: the stale cause instead of
// revision numbers) -------------------------------------------------------------------------

/// The facts the viewport has about the retained plate result it draws: its admission
/// fingerprint from the run ledger (WindowAsyncController::publishedFingerprint of the result's
/// owner; nullopt when the ledger has none), the current-state plate fingerprint
/// (RunFingerprintCache::plate) and 1C's engineStamp(result).
struct RetainedResultFacts {
  std::optional<std::string> resultFingerprint;
  std::optional<std::string> currentFingerprint;
  std::string engineStamp;
};

/// The retained result's status by the history rows' rule: "stale: engine updated" when 2E.2's
/// engineUpdated(engineStamp) fires; else nullopt when the ledger holds no fingerprint for it;
/// else Current exactly when fingerprintInputsCurrent(result, current) (E18 [F] ruling 38), and
/// "stale: inputs changed" otherwise. An undo back to the solved inputs reads Current again.
std::optional<cryo::app::RunStatus> retainedResultStatus(const RetainedResultFacts& facts);

/// The viewport's note under the Thermal results / CAD authoring switch: "" when current;
/// "Retained thermal result: stale: inputs changed. Run again to update.", the same with
/// "stale: engine updated", or "Retained thermal result; input fingerprint unavailable." No
/// revision number appears.
std::string retainedResultNote(const RetainedResultFacts& facts);

/// The short status a comparison column prints for a kept field: runStatusText of
/// retainedResultStatus, or "input fingerprint unavailable".
std::string retainedResultStatusText(const RetainedResultFacts& facts);

/// Apply one action to the session (each persists to the sidecar when the design has a path).
/// A renamed label is trimmed of surrounding blanks. Returns false when nothing changed (no
/// such record).
bool applyRunHistoryAction(RunHistorySession& session, const RunHistoryAction& action);

}  // namespace cryostudio::ui
