// ============================================================================================
// sweep_cli.hpp — the headless one-input sweep (E18 2E.7, spec 2E "Sweep control flow" and the
// --sweep CLI).
//
//   cryostudio --open <design.json> [--plate-use-sample | --import-stl <stl>]
//              --sweep FIELD,FROM,TO,N [--sweep-node <node id>] --dump-sweep-csv <out.csv>
//              [--cpu-threads N] [--plate-backend cpu|gpu] [--export-time <UTC>]
//
// The command drives the window's own sweep path against a live SolverThread: the
// WindowAsyncController admits each point (a direct Engine Coordinator claim, 1C's
// admitWithFingerprint, the SweepRunner's patch of the snapshot), the worker solves it, and the
// completion is routed back through advance() point by point, exactly as the window's frame poll
// does. Nothing is published to AppState and no .cryoruns sidecar is read or written.
//
// Output: one run_records CSV through 2E.1's runRecordsCsv in SI units (D-E17-4: headless dumps
// stay SI) with 1C's stamp block and BOM, comma-separated (D-E17-5). One row per settled point;
// a failed or refused point is an error row with blank metric cells. No clock value reaches the
// file: exported_utc and created_utc are the --export-time value, or "unavailable" and empty.
//
// Exit codes (the headless convention): 0 when every point solved ok; 1 when the design cannot
// be opened, the sweep is refused before its first point, the CSV cannot be written, or any
// point failed, solved not ok or (plate) carries a Critical warning (the CSV is written first);
// 2 for an option the sweep cannot run with (unknown field, N out of range, a cycle field
// without --sweep-node, ...), before any solve; 125 when --plate-backend gpu finds no device.
// ============================================================================================
#pragma once

namespace cryostudio {

struct Options;

int runSweepCommand(const Options& opts);

}  // namespace cryostudio
