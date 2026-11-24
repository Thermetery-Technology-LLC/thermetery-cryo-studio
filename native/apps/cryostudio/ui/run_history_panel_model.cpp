// ui/run_history_panel_model.cpp — see the header. No ImGui, no clock.
#include "run_history_panel_model.hpp"

#include <cmath>
#include <cstddef>
#include <map>
#include <utility>

#include "../export_stamp.hpp"      // fingerprintInputsCurrent
#include "../run_fingerprint.hpp"   // engineUpdated
#include "../run_history_session.hpp"
#include "../sweep_runner.hpp"
#include "cryo/app/units.hpp"

namespace cryostudio::ui {

namespace units = cryo::app;
using cryo::app::RunKind;
using cryo::app::RunMetric;
using cryo::app::RunRecord;
using cryo::app::RunStatus;

RunHistoryChip runStatusChip(RunStatus status) {
  RunHistoryChip chip;
  chip.text = cryo::app::runStatusText(status);
  switch (status) {
    case RunStatus::Current: chip.tone = RunChipTone::Ok; break;
    case RunStatus::InputsChanged: chip.tone = RunChipTone::Warn; break;
    case RunStatus::EngineUpdated: chip.tone = RunChipTone::Danger; break;
  }
  return chip;
}

std::string runStaleCause(RunStatus status, const RunRecord& record) {
  switch (status) {
    case RunStatus::Current: return {};
    case RunStatus::InputsChanged:
      return "The inputs a Run would submit now differ from the ones this run was submitted "
             "with. Undo back to them and the row reads current again.";
    case RunStatus::EngineUpdated:
      return "This run was solved by an engine version this build does not have (" +
             (record.engineStamp.empty() ? std::string("no engine stamp") : record.engineStamp) +
             "). Run it again to compare with this build.";
  }
  return {};
}

namespace {

/// The text of an SI value in a screen unit; `difference` formats a temperature as K.
std::string screenText(const std::string& screenUnit, double si, bool difference) {
  if (!std::isfinite(si)) return "\xE2\x80\x94";  // —
  if (screenUnit == "C") return difference ? units::fmtK(si, 2) : units::fmtT(si, 1);
  if (screenUnit == "K") return units::fmtK(si, 2);
  if (screenUnit == "bar") return units::fmtP(si, 2);
  if (screenUnit == "kPa") return units::fmtDeltaP(si, 2);
  if (screenUnit == "g/s") return units::fmtMdot(si, 2);
  if (screenUnit == "W") return units::fmtQ(si, 1);
  if (screenUnit == "K/W") return units::fmtRes(si, 4);
  if (screenUnit == "rev/s") return units::fmt(units::toRpm(si), 0) + " rpm";
  if (screenUnit.empty()) return units::fmtCOP(si, 2);
  return units::fmt(si, 3) + " " + screenUnit;
}

std::string metricScreenUnit(const RunMetric& metric) {
  return cryo::app::runMetricScreenUnit(metric.key, metric.unit);
}

std::string metricLabel(const std::string& key) {
  if (key == "Tmax") return "T max";
  if (key == "Rjc") return "R jc";
  if (key == "dP") return "\xCE\x94P";  // ΔP
  if (key == "netCapacity") return "Net capacity";
  if (key == "systemCOP") return "COP";
  return key;
}

const RunMetric* findMetric(const RunRecord& record, const std::string& key) {
  for (const RunMetric& m : record.metrics)
    if (m.key == key) return &m;
  return nullptr;
}

RunMetricCell metricCell(const RunMetric& metric, const RunRecord& record,
                         const RunRecord* baseline) {
  RunMetricCell cell;
  cell.key = metric.key;
  cell.label = metricLabel(metric.key);
  cell.value = runMetricText(metric);
  if (baseline != nullptr && baseline->id != record.id) {
    if (const std::optional<double> d = cryo::app::runMetricDelta(record, *baseline, metric.key)) {
      cell.delta = runMetricDeltaText(metric, *d);
      cell.sign = runDeltaSign(*d);
    }
  }
  return cell;
}

std::vector<std::string> headlineKeys(RunKind kind) {
  if (kind == RunKind::Cycle) return {"netCapacity", "systemCOP"};
  return {"Tmax", "Rjc", "dP"};
}

RunHistoryRowView recordRow(const RunRecord& record, RunKind kind, const RunStatusOf& statusOf,
                            const RunRecord* baseline, const std::string& baselineId) {
  RunHistoryRowView row;
  row.id = record.id;
  const RunStatus status = statusOf ? statusOf(record) : RunStatus::InputsChanged;
  row.chip = runStatusChip(status);
  row.staleCause = runStaleCause(status, record);
  row.label = record.label;
  row.time = runRecordTimeText(record.createdUtc);
  row.ok = record.ok;
  if (!record.ok) row.error = record.error.value_or("solve failed");
  row.baseline = !baselineId.empty() && record.id == baselineId;
  for (const std::string& key : headlineKeys(kind))
    if (const RunMetric* m = findMetric(record, key))
      row.headline.push_back(metricCell(*m, record, baseline));
  for (const RunMetric& m : record.metrics) row.all.push_back(metricCell(m, record, baseline));
  row.actions.pin = record.ok && !row.baseline;
  row.actions.unpin = row.baseline;
  row.actions.rename = true;
  row.actions.remove = true;
  return row;
}

}  // namespace

std::string runMetricText(const RunMetric& metric) {
  return screenText(metricScreenUnit(metric), metric.value, false);
}

RunDeltaSign runDeltaSign(double siDelta) {
  if (!std::isfinite(siDelta)) return RunDeltaSign::Unavailable;
  if (siDelta > 0) return RunDeltaSign::Positive;
  if (siDelta < 0) return RunDeltaSign::Negative;
  return RunDeltaSign::Zero;
}

std::string runMetricDeltaText(const RunMetric& metric, double siDelta) {
  const RunDeltaSign sign = runDeltaSign(siDelta);
  if (sign == RunDeltaSign::Unavailable) return "\xE2\x80\x94";
  const std::string magnitude = screenText(metricScreenUnit(metric), std::fabs(siDelta), true);
  if (sign == RunDeltaSign::Positive) return "+" + magnitude;
  if (sign == RunDeltaSign::Negative) return "-" + magnitude;
  return magnitude;
}

std::string runRecordTimeText(const std::string& createdUtc) {
  // YYYY-MM-DDTHH:MM:SSZ
  if (createdUtc.size() == 20 && createdUtc[10] == 'T' && createdUtc[19] == 'Z')
    return createdUtc.substr(0, 10) + " " + createdUtc.substr(11, 8) + " UTC";
  return createdUtc;
}

std::string runSweepValueText(const std::string& sweepField, double siValue) {
  const std::optional<SweepField> field = sweepFieldFromName(sweepField);
  if (!field.has_value()) return units::fmt(siValue, 3);
  const std::string screenUnit =
      cryo::app::runMetricScreenUnit(sweepField, sweepFieldUnit(*field));
  return screenText(screenUnit, siValue, false);
}

RunHistoryView runHistoryView(const cryo::app::RunHistory& history, RunKind kind,
                              const RunStatusOf& statusOf, const std::string& statusLine,
                              const std::set<std::string>& expandedSweeps) {
  RunHistoryView view;
  view.statusLine = statusLine;

  const std::string baselineId = history.baselineId.value_or("");
  const RunRecord* baseline =
      baselineId.empty() ? nullptr : cryo::app::findRunRecord(history, baselineId);
  const RunRecord* sameKindBaseline =
      baseline != nullptr && baseline->kind == kind ? baseline : nullptr;

  const char* kindWord = kind == RunKind::Cycle ? "cycle" : "plate";
  const char* otherWord = kind == RunKind::Cycle ? "plate" : "cycle";
  // The pinned run's note names it as its row does (set below, once the rows are numbered).
  std::string baselineLabel;
  if (sameKindBaseline != nullptr) {
    baselineLabel = sameKindBaseline->label;
  } else if (baseline != nullptr) {
    view.baselineNote = std::string("The pinned baseline is a ") + otherWord + " run; pin a " +
                        kindWord + " row to show \xCE\x94 here.";
  } else {
    view.baselineNote = "Pin a row to show \xCE\x94 against it.";
  }

  // Group sweep points by sweepId, at the position of the first point.
  std::map<std::string, std::vector<const RunRecord*>> groups;
  std::size_t count = 0;
  for (const RunRecord& r : history.records) {
    if (r.kind != kind) continue;
    ++count;
    if (r.sweepId.has_value()) groups[*r.sweepId].push_back(&r);
  }

  std::set<std::string> emitted;
  std::size_t index = 0;
  for (const RunRecord& r : history.records) {
    if (r.kind != kind) continue;
    if (!r.sweepId.has_value()) {
      RunHistoryRowView row = recordRow(r, kind, statusOf, sameKindBaseline, baselineId);
      row.index = std::to_string(++index);
      if (row.label.empty()) {
        row.label = "Run " + row.index;
        row.labelIsPlaceholder = true;
      }
      if (sameKindBaseline == &r) baselineLabel = row.label;
      view.rows.push_back(std::move(row));
      continue;
    }
    const std::string& sweepId = *r.sweepId;
    if (!emitted.insert(sweepId).second) continue;
    const std::vector<const RunRecord*>& members = groups[sweepId];

    RunHistoryRowView group;
    group.id = sweepId;
    group.group = true;
    group.index = std::to_string(++index);
    group.chip = {"sweep", RunChipTone::Muted};
    group.time = runRecordTimeText(r.createdUtc);
    std::size_t failed = 0;
    std::size_t current = 0;
    std::optional<double> lo;
    std::optional<double> hi;
    for (const RunRecord* m : members) {
      group.memberIds.push_back(m->id);
      if (!m->ok) ++failed;
      if (statusOf && statusOf(*m) == RunStatus::Current) ++current;
      if (m->sweepValue.has_value()) {
        if (!lo || *m->sweepValue < *lo) lo = *m->sweepValue;
        if (!hi || *m->sweepValue > *hi) hi = *m->sweepValue;
      }
    }
    const std::string field = r.sweepField.value_or("sweep");
    for (const RunRecord* m : members) {
      if (m != sameKindBaseline || !m->label.empty()) continue;
      baselineLabel = (m->sweepValue.has_value() ? runSweepValueText(field, *m->sweepValue)
                                                 : std::string("point")) +
                      " of sweep " + group.index;
    }
    group.label = "Sweep " + field;
    if (lo.has_value() && hi.has_value())
      group.label += " " + runSweepValueText(field, *lo) + " \xE2\x80\x93 " +
                     runSweepValueText(field, *hi);
    group.label += ", " + std::to_string(members.size()) +
                   (members.size() == 1 ? " point" : " points");
    if (failed > 0) group.label += " (" + std::to_string(failed) + " failed)";
    if (current > 0) group.label += ", " + std::to_string(current) + " current";
    group.ok = failed == 0;
    group.actions.remove = true;
    group.expanded = expandedSweeps.count(sweepId) != 0;
    const bool expanded = group.expanded;
    view.rows.push_back(std::move(group));
    if (!expanded) continue;
    for (const RunRecord* m : members) {
      RunHistoryRowView row = recordRow(*m, kind, statusOf, sameKindBaseline, baselineId);
      row.depth = 1;
      if (row.label.empty()) {
        row.label = m->sweepValue.has_value() ? runSweepValueText(field, *m->sweepValue)
                                              : std::string("point");
        row.labelIsPlaceholder = true;
      }
      view.rows.push_back(std::move(row));
    }
  }

  if (sameKindBaseline != nullptr)
    view.baselineNote = "\xCE\x94 is against the pinned run: " +
                        (baselineLabel.empty() ? sameKindBaseline->id : baselineLabel) + ".";

  view.title = "Run history (" + std::to_string(count) + ")";
  if (count == 0)
    view.emptyText = std::string("No ") + kindWord +
                     " runs recorded yet. Each run adds a row; rows are kept beside the saved "
                     "design in <design>.cryoruns.";
  return view;
}

std::string runLabelEditPrefill(const std::string& label, std::size_t capacity) {
  if (capacity == 0) return {};
  if (label.size() < capacity) return label;
  std::size_t end = capacity - 1;
  // Back off continuation bytes (10xxxxxx) so the cut falls before a lead byte.
  while (end > 0 && (static_cast<unsigned char>(label[end]) & 0xC0u) == 0x80u) --end;
  return label.substr(0, end);
}

std::optional<RunStatus> retainedResultStatus(const RetainedResultFacts& facts) {
  if (engineUpdated(facts.engineStamp)) return RunStatus::EngineUpdated;
  if (!facts.resultFingerprint.has_value() || facts.resultFingerprint->empty())
    return std::nullopt;
  return fingerprintInputsCurrent(facts.resultFingerprint, facts.currentFingerprint)
             ? RunStatus::Current
             : RunStatus::InputsChanged;
}

std::string retainedResultNote(const RetainedResultFacts& facts) {
  const std::optional<RunStatus> status = retainedResultStatus(facts);
  if (!status.has_value()) return "Retained thermal result; input fingerprint unavailable.";
  if (*status == RunStatus::Current) return {};
  return std::string("Retained thermal result: ") + cryo::app::runStatusText(*status) +
         ". Run again to update.";
}

std::string retainedResultStatusText(const RetainedResultFacts& facts) {
  const std::optional<RunStatus> status = retainedResultStatus(facts);
  return status.has_value() ? std::string(cryo::app::runStatusText(*status))
                            : std::string("input fingerprint unavailable");
}

namespace {
std::string trimmed(const std::string& s) {
  const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  std::size_t b = 0;
  std::size_t e = s.size();
  while (b < e && blank(s[b])) ++b;
  while (e > b && blank(s[e - 1])) --e;
  return s.substr(b, e - b);
}
}  // namespace

bool applyRunHistoryAction(RunHistorySession& session, const RunHistoryAction& action) {
  switch (action.kind) {
    case RunHistoryActionKind::Pin: return session.pin(action.id);
    case RunHistoryActionKind::Unpin:
      if (!session.history().baselineId.has_value()) return false;
      session.unpin();
      return true;
    case RunHistoryActionKind::Rename: return session.rename(action.id, trimmed(action.label));
    case RunHistoryActionKind::Remove: return session.remove(action.id);
    case RunHistoryActionKind::RemoveGroup: {
      bool any = false;
      for (const std::string& id : action.members) any = session.remove(id) || any;
      return any;
    }
  }
  return false;
}

}  // namespace cryostudio::ui
