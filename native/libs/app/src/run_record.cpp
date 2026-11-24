// cryo/app/run_record.hpp implementation — see the header for the contract. Clock-free: no
// clock, no random number; every time and id arrives as an argument.
#include "cryo/app/run_record.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <set>
#include <system_error>
#include <unordered_set>
#include <utility>

#include <nlohmann/json.hpp>

#include "cryo/app/project_file_io.hpp"
#include "cryo/app/units.hpp"
#include "cryo/types.hpp"

namespace cryo::app {

namespace {

using json = nlohmann::json;

void addMetric(RunRecord& r, std::string key, double value, const char* unit) {
  r.metrics.push_back(RunMetric{std::move(key), value, unit});
}

RunRecord recordShell(RunKind kind, const RunRecordMeta& meta) {
  RunRecord r;
  r.id = meta.id;
  r.kind = kind;
  r.label = meta.label;
  r.createdUtc = meta.createdUtc;
  r.inputFp = meta.inputFp;
  r.engineStamp = meta.engineStamp;
  r.backend = meta.backend;
  return r;
}

}  // namespace

// ---- extractors -----------------------------------------------------------------------------

RunRecord recordFromPlate(const cryo::PlateSimResult& result, const RunRecordMeta& meta) {
  RunRecord r = recordShell(RunKind::Plate, meta);
  for (const auto& w : result.warnings) r.warningCodes.push_back(w.code);
  r.ok = result.ok;
  if (!result.ok) {
    r.error = result.error.value_or("solve failed");
    return r;
  }
  addMetric(r, "Tmax", result.Tmax, "K");
  addMetric(r, "TbaseAvg", result.TbaseAvg, "K");
  addMetric(r, "Rjc", result.Rjc, "K/W");
  addMetric(r, "dT_coolant", result.Rjc * result.totalPower, "K");
  addMetric(r, "totalPower", result.totalPower, "W");
  if (result.contactSources.has_value()) {
    std::set<std::string> used;
    const auto& sources = *result.contactSources;
    for (std::size_t i = 0; i < sources.size(); ++i) {
      std::string key;
      if (sources[i].label.has_value() && !sources[i].label->empty())
        key = "Tj:" + *sources[i].label;
      if (key.empty() || used.count(key) != 0) key = "Tj:source " + std::to_string(i + 1);
      // A label may spell another source's fallback ("source 2"): disambiguate until unique.
      if (used.count(key) != 0) {
        const std::string stem = key;
        for (int n = 2; used.count(key) != 0; ++n) key = stem + " #" + std::to_string(n);
      }
      used.insert(key);
      addMetric(r, key, sources[i].junctionTemp, "K");
    }
  }
  if (result.channels.has_value()) {
    addMetric(r, "dP", result.channels->totalDP, "Pa");
    if (result.channels->mixedExitTemperature.has_value())
      addMetric(r, "Tout", *result.channels->mixedExitTemperature, "K");
  }
  return r;
}

RunRecord recordFromCycle(const cryo::SystemResult& result, const RunRecordMeta& meta) {
  RunRecord r = recordShell(RunKind::Cycle, meta);
  // buildSystemResult already appends every loop's warnings to SystemResult.warnings (after the
  // system's own), so that list alone is complete; reading loops[].warnings too would double them.
  for (const auto& w : result.warnings) r.warningCodes.push_back(w.code);
  r.ok = result.ok;
  if (!result.ok) {
    r.error = result.error.value_or("solve failed");
    return r;
  }
  addMetric(r, "netCapacity", result.netCapacity, "W");
  addMetric(r, "systemCOP", result.systemCOP, "");
  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    const cryo::LoopResult& l = result.loops[i];
    const std::string p = "loop" + std::to_string(i) + "_";
    addMetric(r, p + "Wcomp", l.Wcomp, "W");
    addMetric(r, p + "Pe", l.Pe, "Pa");
    addMetric(r, p + "Pc", l.Pc, "Pa");
    addMetric(r, p + "Te", l.Te, "K");
    addMetric(r, p + "Tc", l.Tc, "K");
    addMetric(r, p + "dischargeT", l.dischargeT, "K");
    addMetric(r, p + "massFlow", l.massFlow, "kg/s");
  }
  return r;
}

// ---- deltas ---------------------------------------------------------------------------------

namespace {
const RunMetric* findMetric(const RunRecord& r, const std::string& key) {
  for (const auto& m : r.metrics)
    if (m.key == key) return &m;
  return nullptr;
}
}  // namespace

std::optional<double> runMetricDelta(const RunRecord& record, const RunRecord& baseline,
                                     const std::string& key) {
  if (record.kind != baseline.kind) return std::nullopt;
  const RunMetric* a = findMetric(record, key);
  const RunMetric* b = findMetric(baseline, key);
  if (a == nullptr || b == nullptr) return std::nullopt;
  return a->value - b->value;
}

std::vector<RunMetricDelta> runRecordDeltas(const RunRecord& record, const RunRecord& baseline) {
  std::vector<RunMetricDelta> out;
  if (record.kind != baseline.kind) return out;
  for (const auto& m : record.metrics) {
    const RunMetric* b = findMetric(baseline, m.key);
    if (b == nullptr) continue;
    out.push_back(RunMetricDelta{m.key, m.value - b->value, m.unit});
  }
  return out;
}

const RunRecord* findRunRecord(const RunHistory& history, const std::string& id) {
  for (const auto& r : history.records)
    if (r.id == id) return &r;
  return nullptr;
}

// ---- status ---------------------------------------------------------------------------------

RunStatus runRecordStatus(const RunRecord& record, const std::string& currentInputFp,
                          const std::vector<std::string>& knownEngineVersions) {
  const std::string& s = record.engineStamp;
  bool unknown = s.empty();
  std::size_t begin = 0;
  while (!unknown && begin <= s.size()) {
    std::size_t end = s.find(';', begin);
    if (end == std::string::npos) end = s.size();
    std::string component = s.substr(begin, end - begin);
    const std::size_t eq = component.find('=');
    if (eq != std::string::npos) component = component.substr(eq + 1);
    if (std::find(knownEngineVersions.begin(), knownEngineVersions.end(), component) ==
        knownEngineVersions.end())
      unknown = true;
    begin = end + 1;
  }
  if (unknown) return RunStatus::EngineUpdated;
  if (record.inputFp.empty() || currentInputFp.empty() || record.inputFp != currentInputFp)
    return RunStatus::InputsChanged;
  return RunStatus::Current;
}

const char* runStatusText(RunStatus status) {
  switch (status) {
    case RunStatus::Current: return "current";
    case RunStatus::InputsChanged: return "stale: inputs changed";
    case RunStatus::EngineUpdated: return "stale: engine updated";
  }
  return "current";
}

// ---- CSV ------------------------------------------------------------------------------------

namespace {

const char* kindName(RunKind k) { return k == RunKind::Cycle ? "cycle" : "plate"; }

/// The metric's base name: "loop0_Pe" -> "Pe"; other keys unchanged.
std::string baseKey(const std::string& key) {
  if (key.rfind("loop", 0) == 0) {
    const std::size_t us = key.find('_');
    if (us != std::string::npos) return key.substr(us + 1);
  }
  return key;
}

std::string suffixOf(std::string unit) {
  std::string out;
  for (char c : unit) {
    if (c == '/') out += "_per_";
    else out.push_back(c);
  }
  return out;
}

struct UnitView {
  std::string unit;  ///< Header suffix before '/' replacement; empty = no suffix.
  bool celsius{false};
};

/// The presentation of one SI quantity in `units` mode. Screen units follow D-E17-4 and 1C's
/// export rules: absolute temperatures in C, temperature differences in K, pressures in bar,
/// pressure drops in kPa, mass flow in g/s, power in W.
UnitView viewFor(const std::string& key, const std::string& siUnit, RunCsvUnits units) {
  UnitView v;
  v.unit = siUnit;
  if (units == RunCsvUnits::SI) return v;
  const std::string base = baseKey(key);
  if (siUnit == "K") {
    const bool difference = base.rfind("dT", 0) == 0;
    if (!difference) {
      v.unit = "C";
      v.celsius = true;
    }
  } else if (siUnit == "Pa") {
    v.unit = base.rfind("dP", 0) == 0 ? "kPa" : "bar";
  } else if (siUnit == "kg/s") {
    v.unit = "g/s";
  }
  return v;
}

double present(const UnitView& v, double si) {
  if (v.celsius) return toC(si);
  if (v.unit == "kPa") return toKPa(si);
  if (v.unit == "bar") return toBar(si);
  if (v.unit == "g/s") return toGs(si);
  return si;
}

std::string header(const std::string& name, const UnitView& v) {
  if (v.unit.empty()) return name;
  return name + "_" + suffixOf(v.unit);
}

}  // namespace

std::string runRecordsCsv(const std::vector<RunRecord>& records,
                          const std::vector<RunStatus>& statuses, const CsvStampLines& stampLines,
                          RunCsvUnits units, const std::string& sweepValueUnit) {
  CsvStampLines lines = stampLines;
  for (auto& kv : lines) {
    if (kv.first == "table") kv.second = kRunRecordsTableId;
    else if (kv.first == "engine_version" || kv.first == "input_hash" ||
             kv.first == "inputs_current")
      kv.second = kRunRecordsPerRow;
    else if (kv.first == "mesh") kv.second = "unavailable";
  }

  // Metric columns: the union of keys in order of first appearance; the first record that
  // carries a key names its unit.
  std::vector<std::pair<std::string, std::string>> columns;
  std::unordered_set<std::string> seen;
  for (const auto& r : records)
    for (const auto& m : r.metrics)
      if (seen.insert(m.key).second) columns.emplace_back(m.key, m.unit);

  const UnitView sweepView = viewFor("sweep_value", sweepValueUnit, units);

  std::string out = writeStampLines(lines, true);
  out += "id,kind,label,created_utc,status,engine_version,input_hash,backend,ok,error,sweep_id,"
         "sweep_field,";
  out += csvField(header("sweep_value", sweepView));
  std::vector<UnitView> views;
  views.reserve(columns.size());
  for (const auto& c : columns) {
    views.push_back(viewFor(c.first, c.second, units));
    out += ",";
    out += csvField(header(c.first, views.back()));
  }
  out += ",warnings\n";

  for (std::size_t i = 0; i < records.size(); ++i) {
    const RunRecord& r = records[i];
    out += csvField(r.id) + "," + kindName(r.kind) + "," + csvField(r.label) + "," +
           csvField(r.createdUtc) + ",";
    if (i < statuses.size()) out += csvField(runStatusText(statuses[i]));
    out += "," + csvField(r.engineStamp) + "," + csvField(r.inputFp) + "," + csvField(r.backend) +
           "," + csvBool(r.ok) + "," + csvField(r.error.value_or("")) + "," +
           csvField(r.sweepId.value_or("")) + "," + csvField(r.sweepField.value_or("")) + ",";
    if (r.sweepValue.has_value()) out += csvNumber(present(sweepView, *r.sweepValue));
    for (std::size_t c = 0; c < columns.size(); ++c) {
      out += ",";
      const RunMetric* m = findMetric(r, columns[c].first);
      if (m != nullptr) out += csvNumber(present(views[c], m->value));
    }
    std::string codes;
    for (std::size_t w = 0; w < r.warningCodes.size(); ++w) {
      if (w != 0) codes += ";";
      codes += r.warningCodes[w];
    }
    out += "," + csvField(codes) + "\n";
  }
  return out;
}

// ---- sidecar JSON ---------------------------------------------------------------------------

std::string runHistorySidecarPath(const std::string& designPath) {
  return designPath + ".cryoruns";
}

namespace {

json numberJson(double v) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
  return v;
}

json recordJson(const RunRecord& r) {
  json o = json::object();
  o["id"] = r.id;
  o["kind"] = kindName(r.kind);
  o["label"] = r.label;
  o["createdUtc"] = r.createdUtc;
  o["inputFp"] = r.inputFp;
  o["engineStamp"] = r.engineStamp;
  o["backend"] = r.backend;
  o["ok"] = r.ok;
  if (r.error.has_value()) o["error"] = *r.error;
  json metrics = json::array();
  for (const auto& m : r.metrics) {
    json mj = json::object();
    mj["key"] = m.key;
    mj["value"] = numberJson(m.value);
    mj["unit"] = m.unit;
    metrics.push_back(std::move(mj));
  }
  o["metrics"] = std::move(metrics);
  o["warningCodes"] = r.warningCodes;
  if (r.sweepId.has_value()) o["sweepId"] = *r.sweepId;
  if (r.sweepField.has_value()) o["sweepField"] = *r.sweepField;
  if (r.sweepValue.has_value()) o["sweepValue"] = numberJson(*r.sweepValue);
  return o;
}

/// Thrown (and caught inside this file) for a value of the wrong shape.
struct ShapeError : std::exception {
  std::string what_;
  explicit ShapeError(std::string w) : what_(std::move(w)) {}
  const char* what() const noexcept override { return what_.c_str(); }
};

std::string readString(const json& o, const char* key, bool required, const std::string& where) {
  const auto it = o.find(key);
  if (it == o.end()) {
    if (required) throw ShapeError(where + ": missing \"" + key + "\"");
    return std::string();
  }
  if (!it->is_string()) throw ShapeError(where + ": \"" + key + "\" is not a string");
  return it->get<std::string>();
}

double readNumber(const json& v, const std::string& where) {
  if (v.is_number()) return v.get<double>();
  if (v.is_string()) {
    const std::string s = v.get<std::string>();
    if (s == "NaN") return std::numeric_limits<double>::quiet_NaN();
    if (s == "Infinity") return std::numeric_limits<double>::infinity();
    if (s == "-Infinity") return -std::numeric_limits<double>::infinity();
  }
  throw ShapeError(where + ": not a number");
}

RunRecord parseRecord(const json& o, std::size_t index) {
  const std::string where = "record " + std::to_string(index + 1);
  if (!o.is_object()) throw ShapeError(where + ": not an object");
  RunRecord r;
  r.id = readString(o, "id", true, where);
  if (r.id.empty()) throw ShapeError(where + ": empty \"id\"");
  const std::string kind = readString(o, "kind", true, where);
  if (kind == "plate") r.kind = RunKind::Plate;
  else if (kind == "cycle") r.kind = RunKind::Cycle;
  else throw ShapeError(where + ": unknown kind \"" + kind + "\"");
  r.label = readString(o, "label", false, where);
  r.createdUtc = readString(o, "createdUtc", false, where);
  r.inputFp = readString(o, "inputFp", false, where);
  r.engineStamp = readString(o, "engineStamp", false, where);
  r.backend = readString(o, "backend", false, where);
  if (const auto it = o.find("ok"); it != o.end()) {
    if (!it->is_boolean()) throw ShapeError(where + ": \"ok\" is not a boolean");
    r.ok = it->get<bool>();
  }
  if (o.contains("error")) r.error = readString(o, "error", true, where);
  if (const auto it = o.find("metrics"); it != o.end()) {
    if (!it->is_array()) throw ShapeError(where + ": \"metrics\" is not an array");
    for (const auto& mj : *it) {
      if (!mj.is_object()) throw ShapeError(where + ": a metric is not an object");
      RunMetric m;
      m.key = readString(mj, "key", true, where);
      m.unit = readString(mj, "unit", false, where);
      const auto v = mj.find("value");
      if (v == mj.end()) throw ShapeError(where + ": metric \"" + m.key + "\" has no value");
      m.value = readNumber(*v, where + " metric \"" + m.key + "\"");
      r.metrics.push_back(std::move(m));
    }
  }
  if (const auto it = o.find("warningCodes"); it != o.end()) {
    if (!it->is_array()) throw ShapeError(where + ": \"warningCodes\" is not an array");
    for (const auto& c : *it) {
      if (!c.is_string()) throw ShapeError(where + ": a warning code is not a string");
      r.warningCodes.push_back(c.get<std::string>());
    }
  }
  if (o.contains("sweepId")) r.sweepId = readString(o, "sweepId", true, where);
  if (o.contains("sweepField")) r.sweepField = readString(o, "sweepField", true, where);
  if (const auto it = o.find("sweepValue"); it != o.end())
    r.sweepValue = readNumber(*it, where + " sweepValue");
  return r;
}

/// Newer files: keep every record that still parses as version 1 and skip the rest (the file
/// is read-only, so nothing skipped is ever lost). A baseline whose record was skipped, or that
/// is not a string, is dropped. Never throws.
void parseBodyLenient(const json& doc, RunHistory& history) {
  const auto it = doc.find("records");
  if (it == doc.end() || !it->is_array()) return;
  std::unordered_set<std::string> ids;
  for (std::size_t i = 0; i < it->size(); ++i) {
    try {
      RunRecord r = parseRecord((*it)[i], i);
      if (!ids.insert(r.id).second) continue;
      history.records.push_back(std::move(r));
    } catch (const std::exception&) {
      // Skipped: not a version-1 record.
    }
  }
  const auto b = doc.find("baselineId");
  if (b != doc.end() && b->is_string() && ids.count(b->get<std::string>()) != 0)
    history.baselineId = b->get<std::string>();
}

/// Parse the records array and baseline into `history`. Throws ShapeError or json errors.
void parseBody(const json& doc, RunHistory& history) {
  if (doc.contains("baselineId")) {
    const auto& b = doc["baselineId"];
    if (!b.is_string()) throw ShapeError("\"baselineId\" is not a string");
    history.baselineId = b.get<std::string>();
  }
  const auto it = doc.find("records");
  if (it == doc.end()) throw ShapeError("missing \"records\"");
  if (!it->is_array()) throw ShapeError("\"records\" is not an array");
  std::unordered_set<std::string> ids;
  for (std::size_t i = 0; i < it->size(); ++i) {
    RunRecord r = parseRecord((*it)[i], i);
    if (!ids.insert(r.id).second) throw ShapeError("duplicate record id \"" + r.id + "\"");
    history.records.push_back(std::move(r));
  }
  // E18 2E.3 ([F] ruling 32): a baseline that names no record is dropped on read.
  if (history.baselineId.has_value() && ids.count(*history.baselineId) == 0)
    history.baselineId.reset();
}

}  // namespace

std::string runHistoryToJson(const RunHistory& history) {
  json doc = json::object();
  doc["format"] = kRunHistoryFormat;
  doc["version"] = kRunHistoryVersion;
  if (history.baselineId.has_value()) doc["baselineId"] = *history.baselineId;
  json records = json::array();
  for (const auto& r : history.records) records.push_back(recordJson(r));
  doc["records"] = std::move(records);
  return doc.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

RunHistoryLoad runHistoryFromJson(const std::string& bytes) {
  RunHistoryLoad load;
  json doc;
  try {
    doc = json::parse(bytes);
  } catch (const std::exception& e) {
    load.state = RunHistoryFileState::Unreadable;
    load.error = std::string("Run history cannot be read: ") + e.what();
    return load;
  }
  if (!doc.is_object() || !doc.contains("format") || !doc["format"].is_string() ||
      doc["format"].get<std::string>() != kRunHistoryFormat) {
    load.state = RunHistoryFileState::Unreadable;
    load.error = "Run history cannot be read: not a cryo-runs file";
    return load;
  }
  const auto v = doc.find("version");
  if (v == doc.end() || !v->is_number_integer() || v->get<long long>() < 1) {
    load.state = RunHistoryFileState::Unreadable;
    load.error = "Run history cannot be read: missing or invalid version";
    return load;
  }
  const long long version = v->get<long long>();
  if (version > kRunHistoryVersion) {
    // Newer: shown read-only, record by record where each still parses as version 1; never
    // written.
    load.state = RunHistoryFileState::Newer;
    load.error = "Run history was written by a newer version (" + std::to_string(version) +
                 "); it is read-only";
    try {
      parseBodyLenient(doc, load.history);
    } catch (const std::exception&) {
      load.history = RunHistory{};
    }
    return load;
  }
  try {
    parseBody(doc, load.history);
  } catch (const std::exception& e) {
    load.history = RunHistory{};
    load.state = RunHistoryFileState::Unreadable;
    load.error = std::string("Run history cannot be read: ") + e.what();
    return load;
  }
  load.state = RunHistoryFileState::Ok;
  return load;
}

RunHistoryLoad readRunHistoryFile(const std::string& path) {
  RunHistoryLoad load;
  try {
    const std::filesystem::path p(std::u8string(path.begin(), path.end()));
    std::error_code ec;
    const auto status = std::filesystem::status(p, ec);
    if (ec || !std::filesystem::exists(status)) {
      if (ec && ec != std::errc::no_such_file_or_directory) {
        load.state = RunHistoryFileState::Unreadable;
        load.error = "Run history cannot be read: " + ec.message();
      }
      return load;  // Missing.
    }
    if (!std::filesystem::is_regular_file(status)) {
      load.state = RunHistoryFileState::Unreadable;
      load.error = "Run history cannot be read: not a regular file";
      return load;
    }
    const auto size = std::filesystem::file_size(p, ec);
    if (ec) {
      load.state = RunHistoryFileState::Unreadable;
      load.error = "Run history cannot be read: " + ec.message();
      return load;
    }
    if (size == 0) {
      // E18 2E.3 ([F] ruling 32): a 0-byte file is no history, not an unreadable file. It is
      // read as an empty version-1 history, so the next write replaces it.
      load.state = RunHistoryFileState::Ok;
      return load;
    }
    if (size > kRunHistoryMaxFileBytes) {
      load.state = RunHistoryFileState::TooLarge;
      load.error = "Run history is larger than 64 MiB; it is not loaded and is read-only";
      return load;
    }
    std::ifstream in(p, std::ios::binary);
    if (!in) {
      load.state = RunHistoryFileState::Unreadable;
      load.error = "Run history cannot be read: the file cannot be opened";
      return load;
    }
    std::string bytes;
    bytes.resize(static_cast<std::size_t>(size));
    in.read(bytes.data(), static_cast<std::streamsize>(size));
    if (static_cast<std::size_t>(in.gcount()) != bytes.size() || in.peek() != std::char_traits<char>::eof()) {
      // The file changed size while it was read; treat as unreadable rather than guess.
      load.state = RunHistoryFileState::Unreadable;
      load.error = "Run history cannot be read: the file changed while it was read";
      return load;
    }
    return runHistoryFromJson(bytes);
  } catch (const std::exception& e) {
    RunHistoryLoad failed;
    failed.state = RunHistoryFileState::Unreadable;
    failed.error = std::string("Run history cannot be read: ") + e.what();
    return failed;
  }
}

void capRunHistory(RunHistory& history) {
  auto& recs = history.records;
  if (recs.size() <= kRunHistoryMaxRecords) return;
  // Order of eviction: earliest createdUtc first, then earliest position.
  std::vector<std::size_t> order(recs.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return recs[a].createdUtc < recs[b].createdUtc;
  });
  std::vector<bool> evict(recs.size(), false);
  std::size_t excess = recs.size() - kRunHistoryMaxRecords;
  for (std::size_t k = 0; k < order.size() && excess > 0; ++k) {
    const RunRecord& r = recs[order[k]];
    if (history.baselineId.has_value() && r.id == *history.baselineId) continue;
    evict[order[k]] = true;
    --excess;
  }
  std::vector<RunRecord> kept;
  kept.reserve(kRunHistoryMaxRecords);
  for (std::size_t i = 0; i < recs.size(); ++i)
    if (!evict[i]) kept.push_back(std::move(recs[i]));
  recs = std::move(kept);
}

RunHistory mergeRunHistory(const RunHistory& onDisk, const RunHistory& inMemory,
                           const RunHistoryEdits& edits) {
  const std::unordered_set<std::string> removed(edits.removedIds.begin(), edits.removedIds.end());
  RunHistory out;
  std::unordered_set<std::string> ids;
  for (const auto& r : inMemory.records)
    if (ids.insert(r.id).second) out.records.push_back(r);
  for (const auto& r : onDisk.records) {
    if (removed.count(r.id) != 0) continue;
    if (ids.insert(r.id).second) out.records.push_back(r);
  }
  std::stable_sort(out.records.begin(), out.records.end(),
                   [](const RunRecord& a, const RunRecord& b) { return a.createdUtc < b.createdUtc; });
  if (inMemory.baselineId.has_value()) out.baselineId = inMemory.baselineId;
  else if (!edits.baselineCleared) out.baselineId = onDisk.baselineId;
  if (out.baselineId.has_value() && findRunRecord(out, *out.baselineId) == nullptr)
    out.baselineId.reset();
  capRunHistory(out);
  return out;
}

RunHistoryWrite writeRunHistoryFile(const std::string& path, const RunHistory& inMemory,
                                    const RunHistoryEdits& edits) {
  RunHistoryWrite result;
  try {
    const RunHistoryLoad disk = readRunHistoryFile(path);
    if (!disk.writable()) {
      result.merged = inMemory;
      result.error = disk.error.empty() ? std::string("Run history file is read-only") : disk.error;
      result.error += "; not overwritten";
      return result;
    }
    result.merged = mergeRunHistory(disk.history, inMemory, edits);
    const std::string bytes = runHistoryToJson(result.merged);
    if (bytes.size() > kRunHistoryMaxFileBytes) {
      result.error = "Run history would exceed 64 MiB; not written";
      return result;
    }
    std::string error;
    if (!writeProjectFileAtomic(path, bytes, error)) {
      result.error = error;
      return result;
    }
    result.ok = true;
    return result;
  } catch (const std::exception& e) {
    result.ok = false;
    result.error = std::string("Run history not written: ") + e.what();
    return result;
  }
}

}  // namespace cryo::app
