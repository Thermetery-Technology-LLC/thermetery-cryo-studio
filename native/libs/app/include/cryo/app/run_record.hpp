// ============================================================================================
// cryo/app/run_record.hpp — run history records and the .cryoruns sidecar (E18 2E.1, spec 2E
// "Data model: RunRecord" and "Storage: sidecar file").
//
// Pure and clock-free: no ImGui, no clock, no random number. Every time and id a record carries
// (createdUtc, id) and everything only the app layer can compute (the input fingerprint from
// 1C's submissionFingerprint, the engine stamp from 1C's engineStamp, the backend name) comes in
// as an argument through RunRecordMeta.
//
//  - Metrics are SI (K, Pa, W, K/W, kg/s). Unit conversion happens only at the presentation
//    boundary: runRecordsCsv in RunCsvUnits::Screen mode, through cryo/app/units.hpp.
//  - Deltas are only between records of the same kind and the same metric key.
//  - CSV rows go through 1C's csv_format (no second formatter). The caller passes export_stamp's
//    stampLines; this module writes table run_records, the per-row engine_version, input_hash and
//    inputs_current values and mesh unavailable over them.
//  - The sidecar is '<design path>.cryoruns': canonical JSON (sorted keys, 2-space indent, LF at
//    the end, absent optional = absent key) {format:"cryo-runs", version:1, baselineId, records}.
//    Non-finite numbers are written as "NaN", "Infinity" and "-Infinity". Every write reads the
//    file on disk first and merges by record id; a file that is newer, over the read cap or
//    unreadable is never overwritten.
//
// Later 2E steps call these names; keep them stable.
// ============================================================================================
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/csv_format.hpp"

namespace cryo {
struct PlateSimResult;
struct SystemResult;
}  // namespace cryo

namespace cryo::app {

enum class RunKind { Plate, Cycle };

/// One key result. `unit` is the SI unit symbol ("K", "Pa", "W", "K/W", "kg/s", or "" for a
/// dimensionless value). Temperatures and temperature differences are both "K"; the key tells
/// them apart (see runRecordsCsv).
struct RunMetric {
  std::string key;
  double value{0};
  std::string unit;
};

struct RunRecord {
  std::string id;
  RunKind kind{RunKind::Plate};
  std::string label;
  std::string createdUtc;   ///< Supplied by the shell, YYYY-MM-DDTHH:MM:SSZ.
  std::string inputFp;      ///< 1C's submissionFingerprint ("fnv1a64:<16 hex>").
  std::string engineStamp;  ///< 1C's engineStamp(result).
  std::string backend;      ///< Metadata only; never part of a hash or a status.
  bool ok{false};
  std::optional<std::string> error;  ///< Set on a failed run, which has no metrics.
  std::vector<RunMetric> metrics;    ///< SI.
  std::vector<std::string> warningCodes;
  std::optional<std::string> sweepId;
  std::optional<std::string> sweepField;
  std::optional<double> sweepValue;  ///< SI value of the swept input.
};

struct RunHistory {
  std::vector<RunRecord> records;
  std::optional<std::string> baselineId;
};

/// What the shell supplies beside the result.
struct RunRecordMeta {
  std::string id;
  std::string label;
  std::string createdUtc;
  std::string inputFp;
  std::string engineStamp;
  std::string backend;
};

// ---- extractors -----------------------------------------------------------------------------

/// Plate metrics, in this order: Tmax, TbaseAvg, Rjc, dT_coolant (Rjc * totalPower, as on
/// screen), totalPower, then Tj:<label> for each contact source (Tj:source <n>, counting from 1,
/// when it has no label or its label is taken; when that key is taken too, by a label that spells
/// it, " #2", " #3", ... is appended until the key is unique; the value is junctionTemp), then dP (channels.totalDP) when channels are
/// present, then Tout when channels.mixedExitTemperature has a value. A result that is not ok
/// gives ok false, its error (or "solve failed") and no metrics. Warning codes are copied in order.
RunRecord recordFromPlate(const cryo::PlateSimResult& result, const RunRecordMeta& meta);

/// Cycle metrics: netCapacity, systemCOP, then for each loop i (SystemResult.loops order, from 0)
/// loop<i>_Wcomp, loop<i>_Pe, loop<i>_Pc, loop<i>_Te, loop<i>_Tc, loop<i>_dischargeT and
/// loop<i>_massFlow. Warning codes: SystemResult.warnings in order only (buildSystemResult
/// already appends each loop's warnings there after the system's own; loops[].warnings are not
/// read again).
RunRecord recordFromCycle(const cryo::SystemResult& result, const RunRecordMeta& meta);

// ---- deltas ---------------------------------------------------------------------------------

struct RunMetricDelta {
  std::string key;
  double delta{0};  ///< record - baseline, SI.
  std::string unit;
};

/// Signed delta of one metric, record minus baseline; nullopt when the kinds differ or either
/// record lacks the key.
std::optional<double> runMetricDelta(const RunRecord& record, const RunRecord& baseline,
                                     const std::string& key);
/// Every metric of `record` that the baseline also has, in the record's metric order. Empty when
/// the kinds differ.
std::vector<RunMetricDelta> runRecordDeltas(const RunRecord& record, const RunRecord& baseline);

/// The record with this id, or nullptr.
const RunRecord* findRunRecord(const RunHistory& history, const std::string& id);

// ---- status ---------------------------------------------------------------------------------

enum class RunStatus { Current, InputsChanged, EngineUpdated };

/// EngineUpdated when any ';'-separated component of record.engineStamp, with a "key=" prefix
/// stripped, is not in `knownEngineVersions` (1C's knownEngineVersions()). Otherwise
/// InputsChanged when record.inputFp differs from `currentInputFp` (or either is empty), else
/// Current. Engine updated wins: restoring the inputs cannot make such a row current.
RunStatus runRecordStatus(const RunRecord& record, const std::string& currentInputFp,
                          const std::vector<std::string>& knownEngineVersions);
/// "current", "stale: inputs changed", "stale: engine updated".
const char* runStatusText(RunStatus status);

// ---- CSV ------------------------------------------------------------------------------------

/// The table id of a run-records CSV.
inline constexpr const char* kRunRecordsTableId = "run_records";
/// The value the stamp lines engine_version, input_hash and inputs_current carry in a
/// run-records CSV: each row has its own.
inline constexpr const char* kRunRecordsPerRow = "per-row";

/// Screen: GUI exports, screen units with the unit as a header suffix (Tmax_C, dP_kPa, Pe_bar,
/// massFlow_g_per_s; temperature differences stay K). SI: the headless dump (Tmax_K, dP_Pa).
enum class RunCsvUnits { Screen, SI };

/// The screen unit of one SI metric (D-E17-4 and 1C's export rules), shared by runRecordsCsv in
/// Screen mode and the history panel (E18 2E.4): "C" for an absolute temperature ("K" whose base
/// key, without a "loop<i>_" prefix, does not start with "dT"), "K" for a temperature difference,
/// "kPa" for a pressure drop ("Pa" whose base key starts with "dP"), "bar" for another pressure,
/// "g/s" for "kg/s", otherwise the SI unit unchanged ("W", "K/W", "").
std::string runMetricScreenUnit(const std::string& key, const std::string& siUnit);

/// The whole file: 1C's stamp block (BOM first), the header row, one row per record.
///
/// Stamp: `stampLines` in its order, with table = run_records, engine_version, input_hash and
/// inputs_current = per-row and mesh = unavailable written over the caller's values.
///
/// Columns: id, kind, label, created_utc, status, engine_version, input_hash, backend, ok,
/// error, sweep_id, sweep_field, sweep_value[_<unit>], then one column per metric key (the union
/// over the records, in order of first appearance) named <key>[_<unit>], then warnings (codes
/// joined by ';'). `statuses[i]` is record i's status (runStatusText); a missing entry gives an
/// empty cell. `sweepValueUnit` is the SI unit of the swept input ("" when dimensionless or no
/// sweep). A missing or non-finite value is an empty cell. Units: '/' in a suffix is written
/// "_per_" (K_per_W, kg_per_s).
std::string runRecordsCsv(const std::vector<RunRecord>& records,
                          const std::vector<RunStatus>& statuses, const CsvStampLines& stampLines,
                          RunCsvUnits units, const std::string& sweepValueUnit = "");

// ---- sidecar --------------------------------------------------------------------------------

inline constexpr const char* kRunHistoryFormat = "cryo-runs";
inline constexpr int kRunHistoryVersion = 1;
/// Records kept on write; the oldest go first, never the baseline (D-E18-7). Sweep points count.
inline constexpr std::size_t kRunHistoryMaxRecords = 500;
/// Read cap: a larger file is not read, loads read-only and is never overwritten.
inline constexpr std::size_t kRunHistoryMaxFileBytes = std::size_t{64} * 1024 * 1024;

/// "<designPath>.cryoruns".
std::string runHistorySidecarPath(const std::string& designPath);

/// Canonical sidecar bytes. Same history, same bytes.
std::string runHistoryToJson(const RunHistory& history);

enum class RunHistoryFileState {
  Missing,     ///< No file at the path: empty history, writable.
  Ok,          ///< Version 1, read in full (a baseline that names no record is dropped), or a
               ///< 0-byte file, which is no history (E18 2E.3, [F] ruling 32): writable.
  Newer,       ///< A version above 1: read-only; each record that parses as version 1 is shown,
               ///< the rest are skipped (a baseline whose record is skipped is dropped).
  TooLarge,    ///< Over kRunHistoryMaxFileBytes: not read, read-only.
  Unreadable,  ///< Not a cryo-runs file, malformed or truncated, or an I/O error: empty
               ///< history, never overwritten.
};

struct RunHistoryLoad {
  RunHistory history;
  RunHistoryFileState state{RunHistoryFileState::Missing};
  std::string error;  ///< Status-line text; empty for Missing and Ok.
  /// Missing and Ok only: a write may replace the file.
  bool writable() const {
    return state == RunHistoryFileState::Missing || state == RunHistoryFileState::Ok;
  }
};

/// Parse sidecar bytes (no size cap here; readRunHistoryFile applies it). Never throws.
RunHistoryLoad runHistoryFromJson(const std::string& bytes);
/// Read the sidecar at `path` (a .cryoruns path, not the design path). Never throws.
RunHistoryLoad readRunHistoryFile(const std::string& path);

/// What the in-memory history changed since it was adopted, so a merge does not bring back a
/// deleted record or an unpinned baseline. A history that never adopted the file passes none.
struct RunHistoryEdits {
  std::vector<std::string> removedIds;
  bool baselineCleared{false};
};

/// Merge by record id: every on-disk record is kept unless its id is in edits.removedIds; an
/// in-memory record replaces the on-disk one with the same id. The result is ordered by
/// createdUtc (stable: in-memory order first, then on-disk-only records in file order). The
/// baseline is the in-memory one, else the on-disk one unless edits.baselineCleared; a baseline
/// whose record is absent is dropped. Then capped (capRunHistory).
RunHistory mergeRunHistory(const RunHistory& onDisk, const RunHistory& inMemory,
                           const RunHistoryEdits& edits = {});

/// Evict the oldest records (earliest createdUtc, then earliest position) until at most
/// kRunHistoryMaxRecords remain; the baseline record is never evicted.
void capRunHistory(RunHistory& history);

struct RunHistoryWrite {
  bool ok{false};
  std::string error;
  RunHistory merged;  ///< On success, what was written: adopt it. On refusal (file not writable),
                      ///< the in-memory history unchanged; on a size or I/O failure, the merge
                      ///< that was not written.
};

/// Read the file at `path`, refuse when it is not writable (Newer, TooLarge, Unreadable: the
/// file is left byte for byte), merge `inMemory` into it, cap, and replace it atomically
/// (writeProjectFileAtomic). Never throws.
RunHistoryWrite writeRunHistoryFile(const std::string& path, const RunHistory& inMemory,
                                    const RunHistoryEdits& edits = {});

}  // namespace cryo::app
