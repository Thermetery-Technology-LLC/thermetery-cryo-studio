// ============================================================================================
// export_stamp.hpp — the stamp every File > Export file carries (E17 1C.1).
//
// ExportStamp is the value; stampLines() turns it into the ordered '# key: value' pairs that
// csv_format's writeStampLines (step 1C.2) writes. engineStamp() is the ONLY engine stamp (exports
// write it as engine_version; spec 2E compares it for "stale: engine updated"), and
// knownEngineVersions() lists every engine version constant this build defines. Constants are
// referenced by name, never copied as literals. docs/export-formats.md is the byte contract.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cryo {
struct SystemResult;
struct PlateSimResult;
struct PlateLoopResult;
}  // namespace cryo
namespace cryo::plate {
struct TransientResult;
}  // namespace cryo::plate

namespace cryostudio {

/// The export format id, written first in every stamp block.
inline constexpr const char* kExportFormatId = "cryostudio-export-1";
/// input_hash / mesh value when no value exists (transient input hash, a missing ledger entry).
inline constexpr const char* kStampUnavailable = "unavailable";
/// mesh value of the cycle tables.
inline constexpr const char* kStampMeshNone = "none";

struct ExportStamp {
  std::string appVersion;     ///< build_info appVersion().
  std::string commit;         ///< build_info gitCommit(): 40 hex or "unknown".
  std::string engineVersion;  ///< engineStamp(result).
  std::string inputHash{kStampUnavailable};  ///< "fnv1a64:<16 hex>" or "unavailable".
  bool inputsCurrent{false};
  std::string mesh{kStampUnavailable};       ///< meshDescriptor(result), "none" or "unavailable".
  std::optional<std::string> station;        ///< "<branch id>/<station id>" (loop runs only).
  std::string exportedUtc;                   ///< YYYY-MM-DDTHH:MM:SSZ.
};

/// An ExportStamp with appVersion and commit filled from build_info; the rest left default.
ExportStamp buildIdentityStamp();

/// The stamp block as ordered key/value pairs: format, table, app_version, commit,
/// engine_version, input_hash, inputs_current, mesh, station (only when set), exported_utc.
std::vector<std::pair<std::string, std::string>> stampLines(const ExportStamp& stamp,
                                                            const std::string& tableId);

/// Cycle results carry no version: the exporting build's CYCLE_ENGINE_VERSION.
std::string engineStamp(const cryo::SystemResult& result);
/// No provenance (E0): NATIVE_ENGINE_VERSION. Otherwise provenance.engineVersion, then
/// ";tec=", ";ihs=", ";coupled=", ";channels=" for each optional version present, then
/// ";adaptive=" with the adaptive field's algorithmVersion. Every optional ResultProvenance version
/// is named here; a new one fails export_stamp_test's member-count pin until it is.
/// channelsEngineVersion (E18 spec 2D) is present only when Adaptive single-phase channels ran, so
/// such a stamp reads <algorithmVersion>;channels=<E7_SP_ENGINE_VERSION>;adaptive=<algorithmVersion>
/// and every other stamp is unchanged.
std::string engineStamp(const cryo::PlateSimResult& result);
/// A transient march ([F] ruling 19): the plate rule applied to the transient's own provenance,
/// so the export names the transient engine that ran (E9_ENGINE_VERSION, or
/// E16_TRANSIENT_ENGINE_VERSION for an adaptive march); NATIVE_ENGINE_VERSION when the result has
/// no provenance. The ";adaptive=" suffix is taken from lastStep's adaptive field when present.
std::string engineStamp(const cryo::plate::TransientResult& result);
/// The loop run's own version (PlateLoopResult::engineVersion).
std::string engineStamp(const cryo::PlateLoopResult& result);
/// A loop station's plate table: "plate-loop=<loop engineVersion>;" + engineStamp(station).
std::string engineStamp(const cryo::PlateLoopResult& loop, const cryo::PlateSimResult& station);

/// Every engine version constant this build defines, without duplicates. Each ';'-separated
/// component of an engineStamp(), with any "key=" prefix stripped, is one of these.
std::vector<std::string> knownEngineVersions();

/// inputs_current of a plate or cycle export (E18 2E.2, D-E17-8): true exactly when the result's
/// admission fingerprint and the current-state fingerprint are both present and equal. The
/// caller passes WindowAsyncController::publishedFingerprint(owner) for the exported result
/// (plate.result, a retained plate.lastCompletedResult, or cycleResult) and
/// currentPlateFingerprint / currentCycleFingerprint (run_fingerprint) computed at export time.
/// An undo back to the run's inputs therefore reads true again, and a retained
/// lastCompletedResult compares the same way. Loop and loop-station exports keep the revision
/// rule (plateLoopResultCurrent()) and transient exports the QW-3 stale expression: there is no
/// loop or transient current-state hash.
/// It does not read result.ok: the caller stamps only ok results (spec 1C disables the export of
/// an ok=false result), as the revision rules it replaces required ok.
bool fingerprintInputsCurrent(const std::optional<std::string>& resultFingerprint,
                              const std::optional<std::string>& currentFingerprint);

/// The mesh stamp of a plate result (numbers are %.6g):
///   uniform nx=<nx> ny=<ny> nz=<nz> dx_mm=<v> solid_cells=<count of solid == 1>
///   adaptive leaves=<cells> min_cell_mm=<v> max_cell_mm=<v> resolution=<state>
std::string meshDescriptor(const cryo::PlateSimResult& result);

}  // namespace cryostudio
