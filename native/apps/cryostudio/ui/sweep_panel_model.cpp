// ============================================================================================
// ui/sweep_panel_model.cpp — see sweep_panel_model.hpp (E18 2E.6).
// ============================================================================================
#include "ui/sweep_panel_model.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>
#include <variant>

#include "cryo/app/app_state.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/units.hpp"
#include "ui/run_history_panel_model.hpp"     // runMetricText, runSweepValueText
#include "ui/transient/tj_chart_model.hpp"    // niceTicks

namespace cryostudio::ui {

namespace units = cryo::app;
using cryo::app::AppState;
using cryo::app::RunRecord;

namespace {

bool isTemperature(SweepField field) {
  return field == SweepField::InletT || field == SweepField::CoolantT ||
         field == SweepField::CondenserInletT || field == SweepField::EvaporatorInletT;
}

cryo::app::PartKind nodeKindOf(SweepField field) {
  switch (field) {
    case SweepField::CondenserInletT: return cryo::app::PartKind::Condenser;
    case SweepField::EvaporatorInletT: return cryo::app::PartKind::Evaporator;
    case SweepField::CompressorSpeed: return cryo::app::PartKind::Compressor;
    default: return cryo::app::PartKind::Coldplate;
  }
}

const cryo::app::PartNode* findNode(const AppState& app, const std::string& id) {
  for (const cryo::app::PartNode& n : app.nodes)
    if (n.id == id) return &n;
  return nullptr;
}

/// The unit a header names for a screen unit from runMetricScreenUnit.
std::string prettyUnit(const std::string& screenUnit) {
  if (screenUnit == "C") return "\xC2\xB0" "C";  // °C
  if (screenUnit == "rev/s") return "rpm";
  return screenUnit;
}

std::string withUnit(const std::string& name, const std::string& unit) {
  return unit.empty() ? name : name + " (" + unit + ")";
}

/// An SI metric value in the screen unit the table and the CSV use.
double metricToScreen(const std::string& screenUnit, double si) {
  if (screenUnit == "C") return units::toC(si);
  if (screenUnit == "kPa") return units::toKPa(si);
  if (screenUnit == "bar") return units::toBar(si);
  if (screenUnit == "g/s") return units::toGs(si);
  if (screenUnit == "rev/s") return units::toRpm(si);
  return si;
}

const cryo::app::RunMetric* findMetric(const RunRecord& record, const std::string& key) {
  for (const cryo::app::RunMetric& m : record.metrics)
    if (m.key == key) return &m;
  return nullptr;
}

/// A plot axis from finite values: niceTicks over the data, padded when the span is zero.
void axis(const std::vector<double>& v, std::vector<double>& ticks, double& lo, double& hi) {
  if (v.empty()) {
    lo = 0;
    hi = 1;
    ticks = niceTicks(lo, hi, 5);
    return;
  }
  lo = *std::min_element(v.begin(), v.end());
  hi = *std::max_element(v.begin(), v.end());
  if (!(hi > lo)) {
    const double pad = lo != 0 ? std::fabs(lo) * 0.05 : 1.0;
    lo -= pad;
    hi += pad;
  }
  ticks = niceTicks(lo, hi, 5);
  if (!ticks.empty()) {
    lo = std::min(lo, ticks.front());
    hi = std::max(hi, ticks.back());
  }
}

}  // namespace

// ---- fields and units ------------------------------------------------------------------------

std::vector<SweepField> sweepFieldsOf(SweepTarget target) {
  if (target == SweepTarget::Plate)
    return {SweepField::HeatLoad, SweepField::ChannelMdot, SweepField::InletT,
            SweepField::CoolantT, SweepField::HCoolant};
  return {SweepField::CondenserInletT, SweepField::EvaporatorInletT, SweepField::CompressorSpeed,
          SweepField::ColdPlateQ};
}

const char* sweepFieldLabel(SweepField field) {
  switch (field) {
    case SweepField::HeatLoad: return "Heat load";
    case SweepField::ChannelMdot: return "Channel mass flow";
    case SweepField::InletT: return "Channel inlet T";
    case SweepField::CoolantT: return "Coolant T";
    case SweepField::HCoolant: return "Coolant h";
    case SweepField::CondenserInletT: return "Condenser inlet T";
    case SweepField::EvaporatorInletT: return "Evaporator inlet T";
    case SweepField::CompressorSpeed: return "Compressor speed";
    case SweepField::ColdPlateQ: return "Cold plate Q";
  }
  return "?";
}

const char* sweepFieldScreenUnit(SweepField field) {
  switch (field) {
    case SweepField::HeatLoad:
    case SweepField::ColdPlateQ: return "W";
    case SweepField::ChannelMdot: return "g/s";
    case SweepField::HCoolant: return "W/m\xC2\xB2K";  // W/m²K
    case SweepField::CompressorSpeed: return "rpm";
    case SweepField::InletT:
    case SweepField::CoolantT:
    case SweepField::CondenserInletT:
    case SweepField::EvaporatorInletT: return "\xC2\xB0" "C";
  }
  return "";
}

double sweepValueToScreen(SweepField field, double si) {
  if (isTemperature(field)) return units::toC(si);
  if (field == SweepField::ChannelMdot) return units::toGs(si);
  if (field == SweepField::CompressorSpeed) return units::toRpm(si);
  return si;
}

double sweepValueFromScreen(SweepField field, double screen) {
  if (isTemperature(field)) return units::fromC(screen);
  if (field == SweepField::ChannelMdot) return screen / 1e3;
  if (field == SweepField::CompressorSpeed) return units::fromRpm(screen);
  return screen;
}

// ---- the form --------------------------------------------------------------------------------

SweepPlan sweepPlanFromForm(const SweepForm& form) {
  SweepPlan plan;
  plan.field = form.field;
  plan.from = sweepValueFromScreen(form.field, form.from);
  plan.to = sweepValueFromScreen(form.field, form.to);
  plan.points = form.points;
  if (sweepFieldTarget(form.field) == SweepTarget::Cycle) plan.nodeId = form.nodeId;
  return plan;
}

std::vector<SweepNodeChoice> sweepNodeChoices(const AppState& app, SweepField field) {
  std::vector<SweepNodeChoice> out;
  if (sweepFieldTarget(field) != SweepTarget::Cycle) return out;
  const cryo::app::PartKind want = nodeKindOf(field);
  for (const cryo::app::PartNode& n : app.nodes) {
    if (cryo::app::kindOf(n.data) != want) continue;
    out.push_back({n.id, n.id + " (" + cryo::app::partLabel(want) + ")"});
  }
  return out;
}

std::optional<double> sweepFieldCurrentValue(const AppState& app, SweepField field,
                                             const std::string& nodeId) {
  switch (field) {
    case SweepField::HeatLoad: return app.totalLoad();
    case SweepField::ChannelMdot: return app.plate.channels.mdotManual;
    case SweepField::InletT: return app.plate.channels.inletTemperature;
    case SweepField::CoolantT: return app.effectiveTcoolant();
    case SweepField::HCoolant: return app.plate.hCoolant;
    default: break;
  }
  const cryo::app::PartNode* node = findNode(app, nodeId);
  if (node == nullptr) return std::nullopt;
  if (const auto* d = std::get_if<cryo::app::CondenserData>(&node->data))
    return field == SweepField::CondenserInletT ? std::optional<double>(d->mediumInletT)
                                                : std::nullopt;
  if (const auto* d = std::get_if<cryo::app::EvaporatorData>(&node->data))
    return field == SweepField::EvaporatorInletT ? std::optional<double>(d->mediumInletT)
                                                 : std::nullopt;
  if (const auto* d = std::get_if<cryo::app::CompressorData>(&node->data))
    return field == SweepField::CompressorSpeed ? std::optional<double>(d->speed) : std::nullopt;
  if (const auto* d = std::get_if<cryo::app::ColdPlateData>(&node->data))
    return field == SweepField::ColdPlateQ ? std::optional<double>(d->Q) : std::nullopt;
  return std::nullopt;
}

SweepForm sweepFormForField(const AppState& app, const SweepForm& form, SweepField field) {
  SweepForm next = form;
  next.field = field;
  if (sweepFieldTarget(field) == SweepTarget::Cycle) {
    const std::vector<SweepNodeChoice> nodes = sweepNodeChoices(app, field);
    const bool fits = std::any_of(nodes.begin(), nodes.end(),
                                  [&](const SweepNodeChoice& c) { return c.id == form.nodeId; });
    if (!fits) next.nodeId = nodes.empty() ? std::string() : nodes.front().id;
  } else {
    next.nodeId.clear();
  }
  const std::optional<double> current = sweepFieldCurrentValue(app, field, next.nodeId);
  if (current.has_value() && std::isfinite(*current) &&
      (isTemperature(field) ? *current > 10.0 : *current > 0.0)) {
    const double lo = isTemperature(field) ? *current - 10.0 : *current * 0.5;
    const double hi = isTemperature(field) ? *current + 10.0 : *current * 1.5;
    next.from = sweepValueToScreen(field, lo);
    next.to = sweepValueToScreen(field, hi);
  } else {
    next.from = 0;
    next.to = 1;
  }
  return next;
}

std::optional<std::string> sweepFieldRefusal(const AppState& app, const SweepForm& form) {
  if (sweepFieldTarget(form.field) == SweepTarget::Plate)
    return plateSweepRefusal(app, form.field);
  if (form.nodeId.empty())
    return "This design has no " +
           std::string(cryo::app::partLabel(nodeKindOf(form.field))) + " node.";
  return cycleSweepRefusal(app, form.field, form.nodeId);
}

const std::optional<std::string>& SweepRefusalCache::get(const AppState& app,
                                                         const SweepForm& form) {
  Key key{&app, app.cycleInputRevision, app.plateInputRevision, form.field,
          sweepFieldTarget(form.field) == SweepTarget::Cycle ? form.nodeId : std::string()};
  if (!key_.has_value() || !(*key_ == key)) {
    value_ = sweepFieldRefusal(app, form);
    key_ = std::move(key);
    ++computations_;
  }
  return value_;
}

SweepFormVerdict sweepFormVerdict(const SweepForm& form, bool sweepRunning, bool engineBusy,
                                  const std::optional<std::string>& refusal) {
  SweepFormVerdict v;
  if (sweepRunning) {
    v.message = "A sweep is running.";
    return v;
  }
  const SweepPlan plan = sweepPlanFromForm(form);
  if (const std::optional<std::string> bad = sweepPlanError(plan)) {
    const std::string label = sweepFieldLabel(form.field);
    if (form.points < kSweepMinPoints || form.points > kSweepMaxPoints) {
      v.message = *bad;
    } else if (!std::isfinite(plan.from) || !std::isfinite(plan.to)) {
      v.message = "The sweep range must be finite.";
    } else if (sweepFieldTarget(form.field) == SweepTarget::Cycle && form.nodeId.empty()) {
      v.message = "Pick the node to sweep " + label + " on.";
    } else if (isTemperature(form.field)) {
      v.message = label + " must be above -273.15 \xC2\xB0" "C at every point.";
    } else if (form.field == SweepField::ChannelMdot ||
               form.field == SweepField::CompressorSpeed) {
      v.message = label + " must be above 0 at every point.";
    } else {
      v.message = label + " cannot be negative.";
    }
    return v;
  }
  if (refusal.has_value()) {
    v.message = *refusal;
    return v;
  }
  if (engineBusy) {
    v.message = "The solver is busy with another run; start the sweep when it finishes.";
    return v;
  }
  v.canRun = true;
  return v;
}

std::string sweepCycleHeldFixedNote(const AppState& app, SweepField field) {
  if (sweepFieldTarget(field) != SweepTarget::Plate) return {};
  if (!app.cycleResult || !app.cycleResult->ok || app.cycleResult->loops.empty()) return {};
  const bool fromCycleCoolant = app.plate.tcoolantMode == cryo::app::TcoolantMode::FromCycle;
  const bool fromCycleChannels = app.plate.channels.enabled &&
                                 app.plate.channels.source == cryo::app::ChannelsSource::FromCycle;
  if (!fromCycleCoolant && !fromCycleChannels) return {};
  return "Cycle held fixed: the plate's coolant comes from the cycle result as it is now.";
}

// ---- progress and cancel ---------------------------------------------------------------------

SweepCancelText sweepCancelText(SweepTarget target) {
  SweepCancelText t;
  t.label = "Cancel sweep";
  if (target == SweepTarget::Cycle) {
    t.tooltip =
        "Ends the sweep now. Completed points stay. The running cycle point is not kept: the "
        "solver cannot interrupt a cycle solve, so it finishes that point in the background "
        "and its result is dropped. A run started meanwhile waits for it.";
  } else {
    t.tooltip =
        "Ends the sweep now. Completed points stay. The running plate point is not kept: its "
        "result is dropped when it arrives.";
  }
  return t;
}

const char* sweepNoEffectText() { return "This input had no effect."; }

SweepStatusView sweepStatusView(const SweepRunner& sweep) {
  SweepStatusView v;
  const std::string label = sweepFieldLabel(sweep.plan().field);
  const std::size_t total = sweep.points().size();
  const std::size_t kept = sweep.settledCount();
  std::size_t failed = 0;
  for (const SweepPoint& p : sweep.points()) {
    if (p.status == SweepPointStatus::Failed ||
        (p.status == SweepPointStatus::Done && (!p.record.has_value() || !p.record->ok)))
      ++failed;
  }
  const std::string failedText =
      failed == 0 ? std::string() : " (" + std::to_string(failed) + " failed)";
  switch (sweep.state()) {
    case SweepState::Running:
      v.headline = "Sweeping " + label + ": " + sweep.progressText();
      v.showCancel = true;
      break;
    case SweepState::Finished:
      v.headline = "Finished: " + std::to_string(kept) + " of " + std::to_string(total) +
                   " points" + failedText + ".";
      break;
    case SweepState::Cancelled: {
      v.headline = "Cancelled; " + std::to_string(kept) + " of " + std::to_string(total) +
                   " points kept" + failedText + ".";
      bool droppedPoint = false;
      for (const SweepPoint& p : sweep.points())
        droppedPoint = droppedPoint || p.status == SweepPointStatus::Cancelled;
      if (droppedPoint && sweep.target() == SweepTarget::Cycle) {
        v.detail =
            "The dropped cycle point may still be finishing on the solver; its result is not "
            "kept, and a new run starts after it.";
      }
      break;
    }
    case SweepState::Stopped:
      v.headline = "Stopped.";
      v.detail = sweep.stopReason();
      break;
  }
  v.noEffect = sweep.noEffect();
  return v;
}

// ---- table -----------------------------------------------------------------------------------

SweepTable sweepTable(const SweepRunner& sweep) {
  SweepTable table;
  const SweepField field = sweep.plan().field;
  table.valueHeader = withUnit(sweepFieldLabel(field), sweepFieldScreenUnit(field));
  std::unordered_set<std::string> seen;
  for (const SweepPoint& p : sweep.points()) {
    if (!p.record.has_value()) continue;
    for (const cryo::app::RunMetric& m : p.record->metrics) {
      if (!seen.insert(m.key).second) continue;
      table.columns.push_back(
          {m.key, withUnit(m.key, prettyUnit(cryo::app::runMetricScreenUnit(m.key, m.unit)))});
    }
  }
  const std::string fieldName = sweepFieldName(field);
  for (std::size_t k = 0; k < sweep.points().size(); ++k) {
    const SweepPoint& p = sweep.points()[k];
    SweepTableRow row;
    row.index = k;
    row.point = std::to_string(k + 1);
    row.value = runSweepValueText(fieldName, p.value);
    switch (p.status) {
      case SweepPointStatus::Pending: row.status = "pending"; break;
      case SweepPointStatus::Running: row.status = "running"; break;
      case SweepPointStatus::Cancelled: row.status = "cancelled"; break;
      case SweepPointStatus::Failed:
        row.status = "failed: " + p.error;
        row.error = true;
        break;
      case SweepPointStatus::Done:
        if (p.record.has_value() && p.record->ok) {
          row.status = "ok";
        } else {
          row.status = "failed: " + (p.record.has_value() && p.record->error.has_value()
                                         ? *p.record->error
                                         : std::string("the solve did not finish ok"));
          row.error = true;
        }
        break;
    }
    if (p.record.has_value()) {
      for (const SweepTableColumn& c : table.columns) {
        const cryo::app::RunMetric* m = findMetric(*p.record, c.key);
        row.cells.push_back(m != nullptr ? runMetricText(*m) : std::string());
      }
    }
    table.rows.push_back(std::move(row));
  }
  return table;
}

// ---- plot ------------------------------------------------------------------------------------

SweepPlotSeries sweepPlotSeries(const SweepRunner& sweep, const std::string& metricKey) {
  SweepPlotSeries s;
  const SweepField field = sweep.plan().field;
  s.xLabel = withUnit(sweepFieldLabel(field), sweepFieldScreenUnit(field));
  s.yLabel = metricKey;
  for (const SweepPoint& p : sweep.points()) {
    if (p.status != SweepPointStatus::Done || !p.record.has_value() || !p.record->ok) continue;
    const cryo::app::RunMetric* m = findMetric(*p.record, metricKey);
    if (m == nullptr) continue;
    const std::string unit = cryo::app::runMetricScreenUnit(m->key, m->unit);
    s.yLabel = withUnit(metricKey, prettyUnit(unit));
    const double x = sweepValueToScreen(field, p.value);
    const double y = metricToScreen(unit, m->value);
    if (!std::isfinite(x) || !std::isfinite(y)) continue;
    s.x.push_back(x);
    s.y.push_back(y);
  }
  axis(s.x, s.xTicks, s.xMin, s.xMax);
  axis(s.y, s.yTicks, s.yMin, s.yMax);
  return s;
}

std::string sweepDefaultPlotMetric(const SweepTable& table, SweepTarget target) {
  const std::string preferred = target == SweepTarget::Plate ? "Tmax" : "netCapacity";
  for (const SweepTableColumn& c : table.columns)
    if (c.key == preferred) return c.key;
  return table.columns.empty() ? std::string() : table.columns.front().key;
}

// ---- CSV -------------------------------------------------------------------------------------

std::vector<RunRecord> sweepCsvRecords(const SweepRunner& sweep, const SweepCsvContext& context) {
  std::vector<RunRecord> records;
  const std::size_t total = sweep.points().size();
  for (std::size_t k = 0; k < total; ++k) {
    const SweepPointStatus status = sweep.points()[k].status;
    if (status != SweepPointStatus::Done && status != SweepPointStatus::Failed) continue;
    cryo::app::RunRecordMeta meta;
    meta.id = context.sweepId + "-" + std::to_string(k + 1);
    meta.label = "point " + std::to_string(k + 1) + " of " + std::to_string(total);
    meta.createdUtc = k < context.pointUtc.size() ? context.pointUtc[k] : std::string();
    meta.backend = k < context.pointBackend.size() ? context.pointBackend[k] : std::string();
    records.push_back(sweepPointRecord(sweep, k, meta, context.sweepId));
  }
  return records;
}

std::string sweepCsv(const SweepRunner& sweep, const SweepCsvContext& context) {
  const std::vector<RunRecord> records = sweepCsvRecords(sweep, context);
  std::vector<cryo::app::RunStatus> statuses;
  if (context.statusOf) {
    statuses.reserve(records.size());
    for (const RunRecord& r : records) statuses.push_back(context.statusOf(r));
  }
  return cryo::app::runRecordsCsv(records, statuses, context.stampLines,
                                  cryo::app::RunCsvUnits::Screen,
                                  sweepFieldUnit(sweep.plan().field));
}

std::string sweepCsvFileName(SweepField field, const std::string& localDate) {
  return std::string("sweep-") + sweepFieldName(field) + "-" + localDate + ".csv";
}

bool sweepCsvAvailable(const SweepRunner& sweep) { return sweep.settledCount() > 0; }

}  // namespace cryostudio::ui
