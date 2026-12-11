// ============================================================================================
// sweep_runner.hpp — the one-input sweep (E18 2E.5, spec 2E "Sweep control flow" and "Failure
// handling"). SweepPlan, SweepField, the applicability rules, the patch functions and the
// per-point state machine.
//
// Pure: no ImGui, no clock, no random number, no worker and no AppState mutation. A sweep varies
// one input over 2 to 50 points, x_k = from + (to - from) * k / (N - 1) with the last point set
// to `to` exactly. Each point's run inputs are exactly what the user would get by typing the
// value and pressing Run (the sweep_runner test byte-compares them against the real edit path):
//
//  - Plate fields patch the LOWERED input of a snapshot taken at start, so edits during a sweep
//    never reach it. heatLoad scales every rect and source-body power by value / base total;
//    channelMdot sets the channel mass flow (single-phase, supercritical or Manual two-phase);
//    inletT sets the channel inlet temperature (single-phase or supercritical); coolantT and
//    hCoolant set Tcoolant / hCoolant (only without channels, a pool or a bath).
//  - Cycle fields copy the snapshot's nodes, edit one named node, and compile the copy with the
//    snapshot's edges plus ambient: condenserInletT / evaporatorInletT (mediumInletT),
//    compressorSpeed, coldPlateQ (refused while the cold plate is linked to Plate Lab). Ambient
//    T is not a field: it is advisory only in the cycle solver.
//  - Refused: solve-for runs, a From-cycle flooded pool (it runs coupled with the cycle) and a
//    generated cold plate that fails the void invariant (Run's refusal text, E18 2A.4). The
//    sweep only ever runs the plain plate or cycle path, never a loop or a transient.
//
// The WindowAsyncController (window_async_controller.hpp) owns the live SweepRunner: it claims
// the Engine Coordinator for each point, admits the point through 1C's admitWithFingerprint and
// routes its completion here, so a sweep never touches plate.result, cycleResult, the revisions,
// plate.running, progress, compileErrors or plateBackendJob. The headless --sweep (2E.7) runs the
// same patch functions without a controller.
// ============================================================================================
#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/run_record.hpp"

namespace cryostudio {

enum class SweepField {
  HeatLoad,          ///< plate, W (the total over rects and source bodies)
  ChannelMdot,       ///< plate, kg/s
  InletT,            ///< plate, K (channel inlet temperature)
  CoolantT,          ///< plate, K
  HCoolant,          ///< plate, W/m2K
  CondenserInletT,   ///< cycle, K (condenser mediumInletT)
  EvaporatorInletT,  ///< cycle, K (evaporator mediumInletT)
  CompressorSpeed,   ///< cycle, rev/s
  ColdPlateQ,        ///< cycle, W
};

enum class SweepTarget { Plate, Cycle };

SweepTarget sweepFieldTarget(SweepField field);
/// Stable names, used by the CLI and stored in RunRecord.sweepField: heatLoad, channelMdot,
/// inletT, coolantT, hCoolant, condenserInletT, evaporatorInletT, compressorSpeed, coldPlateQ.
const char* sweepFieldName(SweepField field);
std::optional<SweepField> sweepFieldFromName(std::string_view name);
/// SI unit of the swept value ("W", "kg/s", "K", "W/m2K", "rev/s"), the runRecordsCsv
/// sweepValueUnit.
const char* sweepFieldUnit(SweepField field);

inline constexpr int kSweepMinPoints = 2;
inline constexpr int kSweepMaxPoints = 50;

struct SweepPlan {
  SweepField field{SweepField::HeatLoad};
  double from{0};  ///< SI
  double to{0};    ///< SI
  int points{5};   ///< N, kSweepMinPoints..kSweepMaxPoints
  /// Cycle fields: the node to edit (a picker of nodes of that kind; one id in a cascade).
  std::string nodeId;
};

/// Why the plan itself cannot run (N out of range, a value that is not finite or outside the
/// field's domain, a cycle field without a node), or nullopt. Domain: channelMdot, the
/// temperatures and compressorSpeed strictly positive; heatLoad, hCoolant and coldPlateQ not
/// negative.
std::optional<std::string> sweepPlanError(const SweepPlan& plan);

/// x_k = from + (to - from) * k / (N - 1), k = 0..N-1, with x_{N-1} = to exactly. Empty when N
/// is below 2.
std::vector<double> sweepPointValues(double from, double to, int points);

// ---- plate ------------------------------------------------------------------------------------

/// The plate run's inputs at sweep start: the request fields of a plate run, without its token.
/// coupledCycleSpec and commandedChargeKg are always absent, because a coupled run is refused.
struct PlateSweepBase {
  cryo::PlateSimInput input;
  std::optional<cryo::CoolantFluidSpec> coolantFluid;
  double baseTotalPower{0};  ///< W, rects plus source bodies of `input` (heatLoad's base).
};

/// The snapshot: the input and coolantFluid of app.plateRunInputs(), the fields beginRunPlate
/// submits. nullopt when there is no plate input.
std::optional<PlateSweepBase> plateSweepBase(const cryo::app::AppState& app);

/// Why `field` cannot be swept on this plate design, or nullopt. `atRun` (sweep creation) takes
/// Run's checks: the host memory stage A, then the cavity check at the design's voxel size.
/// Without it (the Sweep window's cached refusal, recomputed after each edit) the cavity check is
/// the edit-time one, bounded on the UI thread by AppState::kInteractiveGridCells (E19 no-cap).
std::optional<std::string> plateSweepRefusal(const cryo::app::AppState& app, SweepField field,
                                             bool atRun = false);

/// The base input with one value applied. `field` must be a plate field that
/// plateSweepRefusal accepted; the result equals the input plateInput() lowers after the same
/// edit made through the app.
cryo::PlateSimInput patchPlateInput(const PlateSweepBase& base, SweepField field, double value);

// ---- cycle ------------------------------------------------------------------------------------

/// The graph at sweep start (after the caller flushed Workshop writes once) and the ambient that
/// beginRunCycle attaches.
struct CycleSweepBase {
  std::vector<cryo::app::PartNode> nodes;
  std::vector<cryo::app::PartEdge> edges;
  cryo::AmbientConditions ambient;
};

CycleSweepBase cycleSweepBase(const cryo::app::AppState& app);

/// Why `field` cannot be swept on `nodeId`, or nullopt: the node must exist and be of the
/// field's kind, a cold plate must not be linked to Plate Lab, and the graph must compile.
std::optional<std::string> cycleSweepRefusal(const cryo::app::AppState& app, SweepField field,
                                             const std::string& nodeId);

/// compileGraphForRun(nodes with `nodeId` edited, edges, ambient): the Run's compile and attach,
/// as AppState::cycleRunInputs does it (E18 2E.8). nullopt, with the first compile error in
/// `*error`, when the patched graph does not compile.
std::optional<cryo::SystemSpec> patchCycleSpec(const CycleSweepBase& base, SweepField field,
                                               const std::string& nodeId, double value,
                                               std::string* error = nullptr);

// ---- state machine ----------------------------------------------------------------------------

enum class SweepPointStatus {
  Pending,    ///< not run (yet)
  Running,    ///< submitted; owns `token`
  Done,       ///< completed; `record` set (it may carry ok = false)
  Failed,     ///< error row: no result, `error` set
  Cancelled,  ///< was running when the sweep was cancelled; its result is discarded
};

struct SweepPoint {
  double value{0};
  SweepPointStatus status{SweepPointStatus::Pending};
  std::optional<cryo::app::EngineJobToken> token;
  /// 1C's submission fingerprint, read back from the run ledger entry of `token`.
  std::string fingerprint;
  /// Done points only: the point's key results, taken at completion so the full result (a plate
  /// result's nx*ny*nz temperature field, up to tens of MB) is not kept for every point.
  /// recordFromPlate / recordFromCycle with inputFp = `fingerprint` and engineStamp = 1C's
  /// engineStamp(result); id, label, createdUtc and backend are empty (sweepPointRecord fills
  /// them). It may carry ok = false with its error.
  std::optional<cryo::app::RunRecord> record;
  std::string error;
};

enum class SweepState {
  Running,    ///< a point is running or about to be admitted
  Finished,   ///< every point is Done or Failed
  Cancelled,  ///< the user (or a document replace) cancelled it; settled points are kept
  Stopped,    ///< admission refused or a completion lost its token; settled points are kept
};

class SweepRunner {
 public:
  /// Validate the plan and the applicability rules against `app`, take the snapshot and lay out
  /// the points. nullopt, with the reason in `refusal`, when the sweep cannot run. A cycle
  /// caller flushes Workshop writes once before this call.
  static std::optional<SweepRunner> create(const cryo::app::AppState& app, const SweepPlan& plan,
                                           std::string& refusal);

  const SweepPlan& plan() const { return plan_; }
  SweepTarget target() const { return sweepFieldTarget(plan_.field); }
  const std::vector<SweepPoint>& points() const { return points_; }
  SweepState state() const { return state_; }
  bool active() const { return state_ == SweepState::Running; }
  /// Why the sweep stopped ("Engine busy; k of N points kept", ...); empty otherwise.
  const std::string& stopReason() const { return stopReason_; }
  /// The plate snapshot (plate sweeps) and the cycle snapshot (cycle sweeps).
  const std::optional<PlateSweepBase>& plateBase() const { return plateBase_; }
  const std::optional<CycleSweepBase>& cycleBase() const { return cycleBase_; }

  /// Points that are Done or Failed (the rows a cancelled or stopped sweep keeps).
  std::size_t settledCount() const;
  /// "point k of N" for the point running now (k from 1), or the settled count when none runs.
  std::string progressText() const;
  /// The first Pending point while the sweep is Running, else nullopt.
  std::optional<std::size_t> nextPending() const;
  /// The point running under `token`, if any.
  std::optional<std::size_t> runningIndex(const cryo::app::EngineJobToken& token) const;
  /// The running point's token, if any.
  std::optional<cryo::app::EngineJobToken> runningToken() const;

  /// Point k's inputs. Plate sweeps only.
  cryo::PlateSimInput plateInputFor(std::size_t k) const;
  /// Point k's compiled spec. Cycle sweeps only; nullopt + error when it does not compile.
  std::optional<cryo::SystemSpec> cycleSpecFor(std::size_t k, std::string* error) const;

  // Transitions (the controller drives them).
  void markRunning(std::size_t k, const cryo::app::EngineJobToken& token, std::string fingerprint);
  /// An error row: the point produced no result. Pending or Running points only.
  void markFailed(std::size_t k, std::string error);
  /// Done with a result. `fingerprint` is the ledger entry's (it replaces the admission copy).
  /// Only the point's record is kept; the result itself is not retained.
  void completePlate(std::size_t k, std::shared_ptr<const cryo::PlateSimResult> result,
                     std::string fingerprint, std::string backend = {});
  void completeCycle(std::size_t k, std::shared_ptr<const cryo::SystemResult> result,
                     std::string fingerprint);
  /// Finished when no point is Pending or Running (Running state only).
  void finishIfDone();
  /// Running point (if any) becomes Cancelled; the state becomes Cancelled. No-op unless Running.
  void cancel();
  /// The state becomes Stopped with `reason`; a Running point becomes Failed with `pointError`
  /// when that is non-empty, else Cancelled. No-op unless Running.
  void stop(std::string reason, std::string pointError = {});

  /// True when at least two points completed with ok results and every metric of those results
  /// is identical (the window then says "this input had no effect").
  bool noEffect() const;

 private:
  SweepPlan plan_;
  std::vector<SweepPoint> points_;
  SweepState state_{SweepState::Running};
  std::string stopReason_;
  std::optional<PlateSweepBase> plateBase_;
  std::optional<CycleSweepBase> cycleBase_;
};

/// "Engine busy; k of N points kept".
std::string sweepEngineBusyText(std::size_t kept, std::size_t total);

/// The history record of point k (Done or Failed): the point's stored record (recordFromPlate /
/// recordFromCycle over its result, inputFp = the point's ledger fingerprint, engineStamp = 1C's
/// engineStamp(result)) with sweepId, sweepField (its name) and sweepValue set. `meta` supplies
/// id, label, createdUtc and backend; its inputFp is ignored, and its engineStamp is used only for
/// a Failed point, which has no result. A Failed point gives an error row with no metrics.
cryo::app::RunRecord sweepPointRecord(const SweepRunner& sweep, std::size_t k,
                                      const cryo::app::RunRecordMeta& meta,
                                      const std::string& sweepId);

}  // namespace cryostudio
