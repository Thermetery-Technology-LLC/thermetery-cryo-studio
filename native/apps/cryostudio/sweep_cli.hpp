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
// point failed, solved not ok, (plate) carries a Critical warning or lacks the channels its input
// has, or posted no completion within the poll bound (the CSV is written first); 2 for an option
// the sweep cannot run with (unknown field, N out of range, a cycle field without --sweep-node,
// a --sweep-node the design does not hold, a window flag the sweep would ignore, ...), before
// any solve; 125 when --plate-backend gpu finds no device. The per-point "ok=" line and the
// summary count use one verdict (sweepPointVerdict), so they agree.
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "cryo/types.hpp"
#include "sweep_runner.hpp"

namespace cryostudio {

struct Options;

int runSweepCommand(const Options& opts);

// ---- the pieces of the run loop that decide (E18 [F] ruling 38 (a) to (c)); header-only so the
// cryostudio::sweep_cli test checks them without a worker ---------------------------------------

/// The bound the sibling CLIs put on waiting for the worker (--run-cycle and --plate-async: 20000
/// polls 5 ms apart, about 100 s). The sweep applies it per point: the count restarts whenever a
/// completion arrives, and a point that posts none within it stops the sweep.
inline constexpr int kSweepPollLimit = 20000;
inline constexpr int kSweepPollIntervalMs = 5;

/// Counts the polls since the worker last posted something.
class SweepPollBound {
 public:
  /// One poll that found nothing. True once the bound is used up.
  bool idlePoll() { return ++idle_ >= kSweepPollLimit; }
  /// Something arrived: the count restarts.
  void progressed() { idle_ = 0; }
  int idlePolls() const { return idle_; }

 private:
  int idle_{0};
};

/// Why a plate completion fails the plain --run-plate gate (plate_e2e_cli.cpp's three
/// conditions), or nullopt: no result or not ok, a Critical warning, or channels expected (the
/// point's input has channels) but absent in the result. The RunRecord keeps warning codes
/// without their severity, so this is read off the result while it is in hand.
inline std::optional<std::string> sweepPlateDegradedReason(const cryo::PlateSimResult* result,
                                                           bool channelsExpected) {
  if (result == nullptr || !result->ok) return std::nullopt;  // the record carries the error
  for (const cryo::SimWarning& w : result->warnings) {
    if (w.severity == cryo::WarningSeverity::Critical)
      return "critical warning " + w.code;
  }
  if (channelsExpected && !result->channels.has_value())
    return std::string("channels expected but absent in the result");
  return std::nullopt;
}

/// One point's verdict, used for both its "point k of N ... ok=" line and the summary count,
/// so the two always agree. ok only for a Done point whose record is ok and that the
/// --run-plate gate did not fail (`degradedReason`).
struct SweepPointVerdict {
  bool ok{false};
  std::string error;  ///< Empty when ok.
};

inline SweepPointVerdict sweepPointVerdict(const SweepPoint& point,
                                           const std::optional<std::string>& degradedReason) {
  SweepPointVerdict v;
  if (point.status == SweepPointStatus::Done && point.record.has_value() && point.record->ok) {
    if (degradedReason.has_value()) {
      v.error = *degradedReason;
      return v;
    }
    v.ok = true;
    return v;
  }
  if (point.status != SweepPointStatus::Done && point.status != SweepPointStatus::Failed) {
    v.error = "not run";
    return v;
  }
  if (point.record.has_value() && point.record->error.has_value()) v.error = *point.record->error;
  else if (!point.error.empty()) v.error = point.error;
  else v.error = "the solve did not finish ok";
  return v;
}

}  // namespace cryostudio
