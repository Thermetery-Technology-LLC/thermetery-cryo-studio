// ============================================================================================
// export_tables.hpp — the File > Export CSV builders (E17 1C.2). Pure: result (+ presentation
// provenance where a table needs it) + ExportStamp + bom flag in, the file's bytes out. No clock,
// no environment, no file I/O; the same inputs give the same bytes. Every builder writes through
// cryo/app/csv_format.hpp (the only CSV writer) and starts the file with the BOM (bom = true),
// '# format: cryostudio-export-1' and the stamp block from stampLines(stamp, <its own table id>),
// so the table line cannot disagree with the file. docs/specs/drafts/docs/export-formats.md is
// the byte contract (headers, row order, units).
//
// The caller fills the stamp (engine_version, input_hash, inputs_current, mesh, station,
// exported_utc) and gates on ok: a builder never refuses (D-E17-8: a stale result is exported,
// stamped as not current). Given an ok=false result it writes the stamp, the header and whatever
// rows the fields support.
// ============================================================================================
#pragma once

#include <string>

#include "cryo/app/app_state.hpp"
#include "cryo/types.hpp"
#include "export_stamp.hpp"

namespace cryostudio {

/// Table ids: the stamp's "table" line and, with '_' replaced by '-', the default file name.
inline constexpr const char* kTableCycleStatePoints = "cycle_state_points";
inline constexpr const char* kTableCycleSummary = "cycle_summary";
inline constexpr const char* kTablePlateSummary = "plate_summary";
inline constexpr const char* kTablePlateChannelMarch = "plate_channel_march";
inline constexpr const char* kTablePlateSources = "plate_sources";
inline constexpr const char* kTableTransientMarch = "transient_march";

/// One row per StatePoint: loops in SystemResult.loops order, points in statePoints order.
std::string cycleStatePointsCsv(const cryo::SystemResult& result, const ExportStamp& stamp,
                                bool bom = true);

/// Long format (scope, quantity, value, unit, note): system rows, one scope per loop
/// ("loop<i>:<loopId>", i from 0), then one warning row per collectDisplayWarnings entry.
std::string cycleSummaryCsv(const cryo::SystemResult& result, const ExportStamp& stamp,
                            bool bom = true);

/// Long format: plate, channels, channel<id>, solve_for, warning rows (those present). The
/// channel rows follow the panel: exit_T for a sensible channel, exit_quality and exit_superheat
/// for a two-phase one (ui::isSensibleChannel). E18 2D.7: a channel that carries dPParts gets
/// dP_friction, dP_ports and dP_accel in kPa directly after its length row (ui::channelDpSplit);
/// additive rows, so the format stays cryostudio-export-1.
std::string plateSummaryCsv(const cryo::PlateSimResult& result, const ExportStamp& stamp,
                            bool bom = true);

/// One row per channel per bin, in `channels` order, bins 0 to len(s) - 1; no data rows without
/// channels. `quality` is written per channel: only when that channel is not sensible
/// (ui::isSensibleChannel, the panel's rule), so a mixed result fills it on the two-phase rows only.
std::string plateChannelMarchCsv(const cryo::PlateSimResult& result, const ExportStamp& stamp,
                                 bool bom = true);

/// Rows in kind order: estimate (uniform results only, as the panel), contact, body, placement.
/// `provenance` may be null (no estimate rows then, as in the panel).
std::string plateSourcesCsv(const cryo::PlateSimResult& result,
                            const cryo::app::PlateResultPresentationProvenance* provenance,
                            const ExportStamp& stamp, bool bom = true);

}  // namespace cryostudio
