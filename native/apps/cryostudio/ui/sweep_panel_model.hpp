// ============================================================================================
// ui/sweep_panel_model.hpp — everything the Sweep window decides or formats (E18 2E.6, spec 2E
// "Sweep control flow", "Failure handling" and build step 6). No ImGui: ui/sweep_panel.cpp only
// draws what this returns, so the policy runs in a plain ctest (cryostudio::sweep_panel_model).
//
//  - The window drives the existing SweepRunner through WindowAsyncController::beginSweep and
//    cancelSweep; it adds no second way to run points. Applicability is sweep_runner's
//    plateSweepRefusal / cycleSweepRefusal, and a sweep the runner refuses at create (Run's
//    void-check text for a generated plate, E18 [F] rulings 39 and 40) shows the runner's text.
//  - SweepRunner and RunRecord stay SI. The form, the table, the plot and the CSV are in screen
//    units, converted here at the presentation boundary through cryo/app/units.hpp: W, g/s, °C,
//    W/m²K, rpm for the swept input; 2E.1's runMetricScreenUnit for the results. The CSV is
//    2E.1's runRecordsCsv in RunCsvUnits::Screen through 1C's csv_format, with 1C's stamp block.
//  - Cancel's wording (E18 [F] ruling 36): cancelling releases the coordinator claim at once
//    while the worker still solves a cycle point, so no text here says the solve has stopped.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/csv_format.hpp"
#include "cryo/app/run_record.hpp"
#include "sweep_runner.hpp"

namespace cryo::app {
class AppState;
}  // namespace cryo::app

namespace cryostudio::ui {

// ---- fields and units ------------------------------------------------------------------------

/// The fields of `target`, in the order the form lists them.
std::vector<SweepField> sweepFieldsOf(SweepTarget target);
/// "Heat load", "Channel mass flow", "Channel inlet T", "Coolant T", "Coolant h", "Condenser
/// inlet T", "Evaporator inlet T", "Compressor speed", "Cold plate Q".
const char* sweepFieldLabel(SweepField field);
/// The unit the form, the table and the plot axis use: "W", "g/s", "°C", "W/m²K", "rpm".
const char* sweepFieldScreenUnit(SweepField field);
double sweepValueToScreen(SweepField field, double si);
double sweepValueFromScreen(SweepField field, double screen);

// ---- the form --------------------------------------------------------------------------------

/// The form, in screen units. `nodeId` is the cycle node (empty for a plate field).
struct SweepForm {
  SweepField field{SweepField::HeatLoad};
  double from{100};  ///< screen units of `field`
  double to{300};    ///< screen units of `field`
  int points{5};
  std::string nodeId;
};

/// The SI plan the form describes (the SweepRunner's input).
SweepPlan sweepPlanFromForm(const SweepForm& form);

/// One entry of the node picker: the nodes of the kind a cycle field edits, in graph order.
struct SweepNodeChoice {
  std::string id;
  std::string label;  ///< "<id> (<part label>)"
};
/// Empty for a plate field.
std::vector<SweepNodeChoice> sweepNodeChoices(const cryo::app::AppState& app, SweepField field);

/// The field's value in the design now (SI), for the default range; nullopt when it has none
/// (no node, a cycle field without a node). Reads authored values only (no lowering).
std::optional<double> sweepFieldCurrentValue(const cryo::app::AppState& app, SweepField field,
                                             const std::string& nodeId);

/// The form after picking `field`: the first node of its kind when the current one does not
/// fit, and a default range around the current value (a temperature ±10 K, anything else half
/// to one and a half times it; 0 to 1 in screen units when there is no usable value). N kept.
SweepForm sweepFormForField(const cryo::app::AppState& app, const SweepForm& form,
                            SweepField field);

/// Why the selected field cannot be swept on this design (sweep_runner's plateSweepRefusal or
/// cycleSweepRefusal), or nullopt. A plate field's check lowers the plate input and, for a
/// generated plate, runs the void check, so the window reads it through SweepRefusalCache.
std::optional<std::string> sweepFieldRefusal(const cryo::app::AppState& app,
                                             const SweepForm& form);

/// sweepFieldRefusal, recomputed only when the AppState, its revision pair or the field and
/// node changed since the last call (every input a sweep snapshots advances a revision).
class SweepRefusalCache {
 public:
  const std::optional<std::string>& get(const cryo::app::AppState& app, const SweepForm& form);
  uint64_t computations() const { return computations_; }

 private:
  struct Key {
    const cryo::app::AppState* app{nullptr};
    uint64_t cycleInputRevision{0};
    uint64_t plateInputRevision{0};
    SweepField field{SweepField::HeatLoad};
    std::string nodeId;
    bool operator==(const Key&) const = default;
  };
  std::optional<Key> key_;
  std::optional<std::string> value_;
  uint64_t computations_{0};
};

/// Whether Run is offered, and the line under the form when it is not.
struct SweepFormVerdict {
  bool canRun{false};
  std::string message;  ///< Empty when canRun.
};

/// In order: a sweep is running; the plan itself is invalid (sweep_runner's sweepPlanError, the
/// range named in screen units); the field cannot be swept here (`refusal`); the engine is busy
/// with another run. `refusal` is SweepRefusalCache's value for this form.
SweepFormVerdict sweepFormVerdict(const SweepForm& form, bool sweepRunning, bool engineBusy,
                                  const std::optional<std::string>& refusal);

/// "Cycle held fixed: the plate's coolant comes from the cycle result as it is now." when a
/// plate field is swept on a design whose plate run reads the cycle result (From-cycle coolant
/// T, or From-cycle channels), else empty (spec 2E "Edge cases").
std::string sweepCycleHeldFixedNote(const cryo::app::AppState& app, SweepField field);

// ---- progress and cancel ---------------------------------------------------------------------

/// The Cancel button (E18 [F] ruling 36). Cancel releases the claim at once and drops the
/// running point; for a cycle point the worker keeps solving it, so neither text says the
/// solve stopped.
struct SweepCancelText {
  std::string label;
  std::string tooltip;
};
SweepCancelText sweepCancelText(SweepTarget target);

struct SweepStatusView {
  std::string headline;  ///< "Sweeping Heat load: point 2 of 5", "Finished: 5 of 5 points", ...
  std::string detail;    ///< The stop reason, the cancelled-cycle note; may be empty.
  bool showCancel{false};
  bool noEffect{false};  ///< "This input had no effect." is shown.
};
SweepStatusView sweepStatusView(const SweepRunner& sweep);
/// "This input had no effect."
const char* sweepNoEffectText();

// ---- table -----------------------------------------------------------------------------------

struct SweepTableColumn {
  std::string key;     ///< RunMetric key
  std::string header;  ///< "Tmax (°C)", "Rjc (K/W)", "systemCOP"
};

struct SweepTableRow {
  std::size_t index{0};
  std::string point;   ///< "1".."N"
  std::string value;   ///< swept value in screen units, "150 W"
  std::string status;  ///< "pending", "running", "ok", "failed: <error>", "cancelled"
  bool error{false};   ///< a failed or not-ok point
  std::vector<std::string> cells;  ///< one per column; empty when the point has no record
};

struct SweepTable {
  std::string valueHeader;  ///< "Heat load (W)"
  std::vector<SweepTableColumn> columns;
  std::vector<SweepTableRow> rows;
};

/// Every point of the sweep (pending ones too); the metric columns are the union of the
/// settled records' keys in order of first appearance; cells in screen units.
SweepTable sweepTable(const SweepRunner& sweep);

// ---- plot ------------------------------------------------------------------------------------

struct SweepPlotSeries {
  std::string xLabel;  ///< "Heat load (W)"
  std::string yLabel;  ///< "Tmax (°C)"
  std::vector<double> x;  ///< screen units; ok points with a finite value only
  std::vector<double> y;  ///< screen units
  std::vector<double> xTicks;
  std::vector<double> yTicks;
  double xMin{0}, xMax{1}, yMin{0}, yMax{1};
};

/// The plot of `metricKey` against the swept value. Failed points and points whose value is not
/// finite are skipped. The axes span niceTicks of the data (a single value or a flat line gets
/// a padded range).
SweepPlotSeries sweepPlotSeries(const SweepRunner& sweep, const std::string& metricKey);
/// The default plot metric: Tmax for a plate sweep, netCapacity for a cycle sweep, else the
/// first column; empty when no point has a record.
std::string sweepDefaultPlotMetric(const SweepTable& table, SweepTarget target);

// ---- CSV -------------------------------------------------------------------------------------

/// What the shell supplies for the export.
struct SweepCsvContext {
  std::string sweepId;  ///< the sweep_id column, e.g. "sweep-2"
  /// createdUtc of point k (when its completion arrived); a missing entry is empty.
  std::vector<std::string> pointUtc;
  /// Backend of point k, as it was when that point settled (metadata only: "cpu" / "gpu" for a
  /// plate sweep, "" for a cycle); a missing entry is empty.
  std::vector<std::string> pointBackend;
  /// 1C's stampLines (buildIdentityStamp with exportedUtc); runRecordsCsv writes table
  /// run_records, the per-row lines and mesh over it.
  cryo::app::CsvStampLines stampLines;
  /// A row's status against the document now (run_fingerprint's currentRunStatus); unset
  /// leaves the status column empty.
  std::function<cryo::app::RunStatus(const cryo::app::RunRecord&)> statusOf;
};

/// The records the CSV holds: one per Done or Failed point, sweepPointRecord with id
/// "<sweepId>-<k+1>" and label "point k of N".
std::vector<cryo::app::RunRecord> sweepCsvRecords(const SweepRunner& sweep,
                                                  const SweepCsvContext& context);
/// The file: runRecordsCsv(..., RunCsvUnits::Screen, sweepFieldUnit(field)).
std::string sweepCsv(const SweepRunner& sweep, const SweepCsvContext& context);
/// "sweep-<field name>-<local date>.csv".
std::string sweepCsvFileName(SweepField field, const std::string& localDate);
/// The CSV is offered once a point has settled.
bool sweepCsvAvailable(const SweepRunner& sweep);

}  // namespace cryostudio::ui
