// ============================================================================================
// sweep_runner.cpp — the one-input sweep's plan, applicability, patches and state machine
// (E18 2E.5). Clock-free and random-free; see the header.
// ============================================================================================
#include "sweep_runner.hpp"

#include <cmath>
#include <utility>
#include <variant>

#include "cryo/app/compile.hpp"
#include "cryo/app/loadmap.hpp"  // totalPlatePower
#include "cryo/plate/simulate.hpp"  // hostMemoryStageARefusal (E19 no-cap)
#include "export_stamp.hpp"      // 1C's engineStamp(result)

namespace cryostudio {

namespace {

using cryo::app::AppState;
using cryo::app::PartKind;

/// The node kind a cycle field edits.
PartKind sweepFieldNodeKind(SweepField field) {
  switch (field) {
    case SweepField::CondenserInletT: return PartKind::Condenser;
    case SweepField::EvaporatorInletT: return PartKind::Evaporator;
    case SweepField::CompressorSpeed: return PartKind::Compressor;
    case SweepField::ColdPlateQ: return PartKind::Coldplate;
    default: return PartKind::Compressor;  // not a cycle field; callers check the target first
  }
}

bool fieldMustBePositive(SweepField field) {
  switch (field) {
    case SweepField::ChannelMdot:
    case SweepField::InletT:
    case SweepField::CoolantT:
    case SweepField::CondenserInletT:
    case SweepField::EvaporatorInletT:
    case SweepField::CompressorSpeed:
      return true;
    case SweepField::HeatLoad:
    case SweepField::HCoolant:
    case SweepField::ColdPlateQ:
      return false;
  }
  return true;
}

const cryo::app::PartNode* findNode(const std::vector<cryo::app::PartNode>& nodes,
                                    const std::string& id) {
  for (const cryo::app::PartNode& n : nodes) {
    if (n.id == id) return &n;
  }
  return nullptr;
}

std::string firstCompileError(const cryo::app::CompileOutput& out) {
  return out.errors.empty() ? std::string("the graph does not compile") : out.errors.front();
}

/// Every metric of `a` equals the same key of `b` (same keys, same order, bitwise-equal values;
/// two NaNs compare equal).
bool sameMetrics(const cryo::app::RunRecord& a, const cryo::app::RunRecord& b) {
  if (a.metrics.size() != b.metrics.size()) return false;
  for (std::size_t i = 0; i < a.metrics.size(); ++i) {
    const cryo::app::RunMetric& x = a.metrics[i];
    const cryo::app::RunMetric& y = b.metrics[i];
    if (x.key != y.key) return false;
    const bool bothNaN = std::isnan(x.value) && std::isnan(y.value);
    if (!bothNaN && !(x.value == y.value)) return false;
  }
  return true;
}

}  // namespace

// ---- fields -----------------------------------------------------------------------------------

SweepTarget sweepFieldTarget(SweepField field) {
  switch (field) {
    case SweepField::HeatLoad:
    case SweepField::ChannelMdot:
    case SweepField::InletT:
    case SweepField::CoolantT:
    case SweepField::HCoolant:
      return SweepTarget::Plate;
    case SweepField::CondenserInletT:
    case SweepField::EvaporatorInletT:
    case SweepField::CompressorSpeed:
    case SweepField::ColdPlateQ:
      return SweepTarget::Cycle;
  }
  return SweepTarget::Plate;
}

const char* sweepFieldName(SweepField field) {
  switch (field) {
    case SweepField::HeatLoad: return "heatLoad";
    case SweepField::ChannelMdot: return "channelMdot";
    case SweepField::InletT: return "inletT";
    case SweepField::CoolantT: return "coolantT";
    case SweepField::HCoolant: return "hCoolant";
    case SweepField::CondenserInletT: return "condenserInletT";
    case SweepField::EvaporatorInletT: return "evaporatorInletT";
    case SweepField::CompressorSpeed: return "compressorSpeed";
    case SweepField::ColdPlateQ: return "coldPlateQ";
  }
  return "heatLoad";
}

std::optional<SweepField> sweepFieldFromName(std::string_view name) {
  for (SweepField f : {SweepField::HeatLoad, SweepField::ChannelMdot, SweepField::InletT,
                       SweepField::CoolantT, SweepField::HCoolant, SweepField::CondenserInletT,
                       SweepField::EvaporatorInletT, SweepField::CompressorSpeed,
                       SweepField::ColdPlateQ}) {
    if (name == sweepFieldName(f)) return f;
  }
  return std::nullopt;
}

const char* sweepFieldUnit(SweepField field) {
  switch (field) {
    case SweepField::HeatLoad: return "W";
    case SweepField::ChannelMdot: return "kg/s";
    case SweepField::InletT: return "K";
    case SweepField::CoolantT: return "K";
    case SweepField::HCoolant: return "W/m2K";
    case SweepField::CondenserInletT: return "K";
    case SweepField::EvaporatorInletT: return "K";
    case SweepField::CompressorSpeed: return "rev/s";
    case SweepField::ColdPlateQ: return "W";
  }
  return "";
}

// ---- plan -------------------------------------------------------------------------------------

std::optional<std::string> sweepPlanError(const SweepPlan& plan) {
  if (plan.points < kSweepMinPoints || plan.points > kSweepMaxPoints) {
    return "A sweep has " + std::to_string(kSweepMinPoints) + " to " +
           std::to_string(kSweepMaxPoints) + " points.";
  }
  if (!std::isfinite(plan.from) || !std::isfinite(plan.to)) {
    return "The sweep range must be finite.";
  }
  const std::string name = sweepFieldName(plan.field);
  if (fieldMustBePositive(plan.field)) {
    if (!(plan.from > 0) || !(plan.to > 0)) return name + " must be above 0 at every point.";
  } else if (plan.from < 0 || plan.to < 0) {
    return name + " cannot be negative.";
  }
  if (sweepFieldTarget(plan.field) == SweepTarget::Cycle && plan.nodeId.empty()) {
    return "Pick the node to sweep " + name + " on.";
  }
  return std::nullopt;
}

std::vector<double> sweepPointValues(double from, double to, int points) {
  std::vector<double> values;
  if (points < kSweepMinPoints) return values;
  values.reserve(static_cast<std::size_t>(points));
  const double span = to - from;
  const double last = static_cast<double>(points - 1);
  for (int k = 0; k < points; ++k) {
    values.push_back(from + span * static_cast<double>(k) / last);
  }
  values.back() = to;  // the last point is `to` exactly
  return values;
}

// ---- plate ------------------------------------------------------------------------------------

std::optional<PlateSweepBase> plateSweepBase(const AppState& app) {
  // Spec 2E: the snapshot is plateRunInputs(), the request fields beginRunPlate submits (E18
  // 2E.2), so the coolantFluid rule exists only in AppState.
  std::optional<cryo::app::PlateRunInputs> run = app.plateRunInputs();
  if (!run.has_value()) return std::nullopt;
  PlateSweepBase base;
  base.coolantFluid = std::move(run->coolantFluid);
  base.baseTotalPower =
      cryo::app::totalPlatePower(run->input.load.sources, run->input.sourceBodies);
  base.input = std::move(run->input);
  return base;
}

std::optional<std::string> plateSweepRefusal(const AppState& app, SweepField field, bool atRun) {
  const std::string name = sweepFieldName(field);
  if (sweepFieldTarget(field) != SweepTarget::Plate) return name + " is a cycle input.";
  std::optional<PlateSweepBase> base = plateSweepBase(app);
  if (!base.has_value()) {
    const std::string reason = app.emptyPlateImportReason();
    if (reason.empty() && app.plate.mesh) {
      if (auto blocker = app.platePowerSearchBlocker()) return blocker;
    }
    return reason.empty() ? std::string("Load a plate mesh before sweeping.") : reason;
  }
  const cryo::PlateSimInput& in = base->input;
  if (in.solveFor.has_value()) return std::string("Solve-for runs cannot be swept.");
  if (app.plate.wettedMode == cryo::WettedMode::FloodedPool &&
      app.plate.channels.source == cryo::app::ChannelsSource::FromCycle) {
    return std::string(
        "A From-cycle flooded pool runs coupled with the cycle and cannot be swept.");
  }
  // E18 ruling 39 (v): a generated plate that fails the void invariant is refused with Run's
  // text (beginRunPlate refuses the same state). No plate field moves the geometry, the cell size
  // or the ports, so every point of the sweep would be that plate: the check runs once, here,
  // and no point is submitted. The status generates and voxelizes the plate; create() calls this
  // once per sweep, never per frame. E19 no-cap: at creation (atRun) Run's stage A comes first,
  // so a grid this machine cannot hold is refused before the cavity check voxelizes it here; the
  // window's cached refusal (atRun false) takes the bounded edit-time check.
  if (app.plate.generator.has_value()) {
    if (atRun && (!in.discretization || in.discretization->mode == cryo::DiscretizationMode::Uniform)) {
      if (std::optional<cryo::PlateSimResult> memory = cryo::plate::hostMemoryStageARefusal(in))
        return memory->error.value_or(std::string());
    }
    if (std::optional<std::string> voids = app.coldPlateGeneratorStatus(atRun).voidRefusal)
      return voids;
  }
  const bool hasChannels = in.channels.has_value();
  const cryo::ChannelPhase phase =
      hasChannels ? in.channels->phase.value_or(cryo::ChannelPhase::TwoPhase)
                  : cryo::ChannelPhase::TwoPhase;
  switch (field) {
    case SweepField::HeatLoad:
      if (!std::isfinite(base->baseTotalPower) || !(base->baseTotalPower > 0)) {
        return std::string("The heat load is 0 W, so there is nothing to scale.");
      }
      return std::nullopt;
    case SweepField::ChannelMdot:
      if (!hasChannels) return std::string("This plate run has no channel flow.");
      if (phase == cryo::ChannelPhase::TwoPhase &&
          app.plate.channels.source == cryo::app::ChannelsSource::FromCycle) {
        return std::string("Two-phase channel flow comes from the cycle (From cycle source).");
      }
      return std::nullopt;
    case SweepField::InletT:
      if (!hasChannels) return std::string("This plate run has no channel flow.");
      if (phase == cryo::ChannelPhase::TwoPhase) {
        return std::string(
            "Inlet temperature applies to single-phase or supercritical channels.");
      }
      return std::nullopt;
    case SweepField::CoolantT:
    case SweepField::HCoolant:
      if (hasChannels || app.plate.wettedMode == cryo::WettedMode::FloodedPool ||
          app.plate.wettedMode == cryo::WettedMode::Bath) {
        return std::string("Coolant T and h apply only without channels, a pool or a bath.");
      }
      return std::nullopt;
    default:
      return name + " is a cycle input.";
  }
}

cryo::PlateSimInput patchPlateInput(const PlateSweepBase& base, SweepField field, double value) {
  cryo::PlateSimInput in = base.input;
  switch (field) {
    case SweepField::HeatLoad: {
      // value / base is exactly 1 at the base total, so that point's powers are the authored ones.
      const double factor = value / base.baseTotalPower;
      for (cryo::HeatSourceRect& s : in.load.sources) s.power = s.power * factor;
      for (cryo::SourceBodySpec& b : in.sourceBodies) {
        b.power = b.power * factor;
        // Regions partition their body's power; they scale with it so the split is kept.
        for (cryo::HeatRegionSpec& r : b.regions) r.power = r.power * factor;
      }
      break;
    }
    case SweepField::ChannelMdot:
      if (in.channels.has_value()) in.channels->mdotTotal = value;
      break;
    case SweepField::InletT:
      if (in.channels.has_value()) in.channels->inletTemperature = value;
      break;
    case SweepField::CoolantT:
      in.Tcoolant = value;
      break;
    case SweepField::HCoolant:
      in.hCoolant = value;
      break;
    default:
      break;
  }
  return in;
}

// ---- cycle ------------------------------------------------------------------------------------

CycleSweepBase cycleSweepBase(const AppState& app) {
  return CycleSweepBase{app.nodes, app.edges,
                        cryo::AmbientConditions{app.ambient.T, app.ambient.relHumidity}};
}

std::optional<std::string> cycleSweepRefusal(const AppState& app, SweepField field,
                                             const std::string& nodeId) {
  const std::string name = sweepFieldName(field);
  if (sweepFieldTarget(field) != SweepTarget::Cycle) return name + " is a plate input.";
  const cryo::app::PartNode* node = findNode(app.nodes, nodeId);
  if (node == nullptr) return "No node " + nodeId + " in the graph.";
  const PartKind want = sweepFieldNodeKind(field);
  if (cryo::app::kindOf(node->data) != want) {
    return name + " needs a " + cryo::app::partLabel(want) + " node; " + nodeId + " is a " +
           cryo::app::partLabel(cryo::app::kindOf(node->data)) + ".";
  }
  if (field == SweepField::ColdPlateQ &&
      std::get<cryo::app::ColdPlateData>(node->data).linkedToPlateLab) {
    return std::string(
        "This cold plate's Q follows the Plate Lab load; unlink it to sweep Q here.");
  }
  const cryo::app::CompileOutput compiled = cryo::app::compileGraph(app.nodes, app.edges);
  if (!compiled.spec.has_value()) {
    return "The graph does not compile: " + firstCompileError(compiled);
  }
  return std::nullopt;
}

std::optional<cryo::SystemSpec> patchCycleSpec(const CycleSweepBase& base, SweepField field,
                                               const std::string& nodeId, double value,
                                               std::string* error) {
  std::vector<cryo::app::PartNode> nodes = base.nodes;
  for (cryo::app::PartNode& n : nodes) {
    if (n.id != nodeId) continue;
    switch (field) {
      case SweepField::CondenserInletT:
        if (auto* d = std::get_if<cryo::app::CondenserData>(&n.data)) d->mediumInletT = value;
        break;
      case SweepField::EvaporatorInletT:
        if (auto* d = std::get_if<cryo::app::EvaporatorData>(&n.data)) d->mediumInletT = value;
        break;
      case SweepField::CompressorSpeed:
        if (auto* d = std::get_if<cryo::app::CompressorData>(&n.data)) d->speed = value;
        break;
      case SweepField::ColdPlateQ:
        if (auto* d = std::get_if<cryo::app::ColdPlateData>(&n.data)) d->Q = value;
        break;
      default:
        break;
    }
    break;
  }
  // E18 2E.8: compileGraphForRun is the one definition of what a cycle Run attaches to the
  // compiled graph (AppState::cycleRunInputs is the same call), so the point at the authored
  // value hashes equal to currentCycleFingerprint.
  cryo::app::CompileOutput compiled = cryo::app::compileGraphForRun(nodes, base.edges, base.ambient);
  if (!compiled.spec.has_value()) {
    if (error != nullptr) *error = firstCompileError(compiled);
    return std::nullopt;
  }
  return std::move(*compiled.spec);
}

// ---- state machine ----------------------------------------------------------------------------

std::optional<SweepRunner> SweepRunner::create(const AppState& app, const SweepPlan& plan,
                                               std::string& refusal) {
  refusal.clear();
  if (std::optional<std::string> bad = sweepPlanError(plan)) {
    refusal = *bad;
    return std::nullopt;
  }
  SweepRunner runner;
  runner.plan_ = plan;
  if (sweepFieldTarget(plan.field) == SweepTarget::Plate) {
    if (std::optional<std::string> no = plateSweepRefusal(app, plan.field, true)) {
      refusal = *no;
      return std::nullopt;
    }
    runner.plateBase_ = plateSweepBase(app);
  } else {
    if (std::optional<std::string> no = cycleSweepRefusal(app, plan.field, plan.nodeId)) {
      refusal = *no;
      return std::nullopt;
    }
    runner.cycleBase_ = cycleSweepBase(app);
  }
  for (double value : sweepPointValues(plan.from, plan.to, plan.points)) {
    SweepPoint point;
    point.value = value;
    runner.points_.push_back(std::move(point));
  }
  return runner;
}

std::size_t SweepRunner::settledCount() const {
  std::size_t n = 0;
  for (const SweepPoint& p : points_) {
    if (p.status == SweepPointStatus::Done || p.status == SweepPointStatus::Failed) ++n;
  }
  return n;
}

std::string SweepRunner::progressText() const {
  const std::string total = std::to_string(points_.size());
  for (std::size_t k = 0; k < points_.size(); ++k) {
    if (points_[k].status == SweepPointStatus::Running) {
      return "point " + std::to_string(k + 1) + " of " + total;
    }
  }
  return std::to_string(settledCount()) + " of " + total + " points";
}

std::optional<std::size_t> SweepRunner::nextPending() const {
  if (state_ != SweepState::Running) return std::nullopt;
  for (std::size_t k = 0; k < points_.size(); ++k) {
    if (points_[k].status == SweepPointStatus::Pending) return k;
  }
  return std::nullopt;
}

std::optional<std::size_t> SweepRunner::runningIndex(const cryo::app::EngineJobToken& token) const {
  for (std::size_t k = 0; k < points_.size(); ++k) {
    const SweepPoint& p = points_[k];
    if (p.status == SweepPointStatus::Running && p.token.has_value() && *p.token == token) {
      return k;
    }
  }
  return std::nullopt;
}

std::optional<cryo::app::EngineJobToken> SweepRunner::runningToken() const {
  for (const SweepPoint& p : points_) {
    if (p.status == SweepPointStatus::Running && p.token.has_value()) return p.token;
  }
  return std::nullopt;
}

cryo::PlateSimInput SweepRunner::plateInputFor(std::size_t k) const {
  return patchPlateInput(*plateBase_, plan_.field, points_.at(k).value);
}

std::optional<cryo::SystemSpec> SweepRunner::cycleSpecFor(std::size_t k, std::string* error) const {
  return patchCycleSpec(*cycleBase_, plan_.field, plan_.nodeId, points_.at(k).value, error);
}

void SweepRunner::markRunning(std::size_t k, const cryo::app::EngineJobToken& token,
                              std::string fingerprint) {
  SweepPoint& p = points_.at(k);
  p.status = SweepPointStatus::Running;
  p.token = token;
  p.fingerprint = std::move(fingerprint);
}

void SweepRunner::markFailed(std::size_t k, std::string error) {
  SweepPoint& p = points_.at(k);
  if (p.status != SweepPointStatus::Pending && p.status != SweepPointStatus::Running) return;
  p.status = SweepPointStatus::Failed;
  p.error = std::move(error);
}

void SweepRunner::completePlate(std::size_t k, std::shared_ptr<const cryo::PlateSimResult> result,
                                std::string fingerprint, std::string backend) {
  SweepPoint& p = points_.at(k);
  p.status = SweepPointStatus::Done;
  p.fingerprint = std::move(fingerprint);
  if (!result) {
    p.status = SweepPointStatus::Failed;
    p.error = "plate solve produced no result";
    return;
  }
  cryo::app::RunRecordMeta meta;
  meta.inputFp = p.fingerprint;
  meta.engineStamp = engineStamp(*result);
  meta.backend = std::move(backend);
  p.record = cryo::app::recordFromPlate(*result, meta);
}

void SweepRunner::completeCycle(std::size_t k, std::shared_ptr<const cryo::SystemResult> result,
                                std::string fingerprint) {
  SweepPoint& p = points_.at(k);
  p.status = SweepPointStatus::Done;
  p.fingerprint = std::move(fingerprint);
  if (!result) {
    p.status = SweepPointStatus::Failed;
    p.error = "cycle solve produced no result";
    return;
  }
  cryo::app::RunRecordMeta meta;
  meta.inputFp = p.fingerprint;
  meta.engineStamp = engineStamp(*result);
  p.record = cryo::app::recordFromCycle(*result, meta);
}

void SweepRunner::finishIfDone() {
  if (state_ != SweepState::Running) return;
  for (const SweepPoint& p : points_) {
    if (p.status == SweepPointStatus::Pending || p.status == SweepPointStatus::Running) return;
  }
  state_ = SweepState::Finished;
}

void SweepRunner::cancel() {
  if (state_ != SweepState::Running) return;
  for (SweepPoint& p : points_) {
    if (p.status == SweepPointStatus::Running) p.status = SweepPointStatus::Cancelled;
  }
  state_ = SweepState::Cancelled;
}

void SweepRunner::stop(std::string reason, std::string pointError) {
  if (state_ != SweepState::Running) return;
  for (SweepPoint& p : points_) {
    if (p.status != SweepPointStatus::Running) continue;
    if (pointError.empty()) {
      p.status = SweepPointStatus::Cancelled;
    } else {
      p.status = SweepPointStatus::Failed;
      p.error = pointError;
    }
  }
  state_ = SweepState::Stopped;
  stopReason_ = std::move(reason);
}

bool SweepRunner::noEffect() const {
  const cryo::app::RunRecord* first = nullptr;
  std::size_t compared = 0;
  for (const SweepPoint& p : points_) {
    if (p.status != SweepPointStatus::Done || !p.record.has_value()) continue;
    const cryo::app::RunRecord& r = *p.record;
    if (!r.ok || r.metrics.empty()) continue;
    if (first == nullptr) {
      first = &r;
    } else if (!sameMetrics(*first, r)) {
      return false;
    }
    ++compared;
  }
  return compared >= 2;
}

std::string sweepEngineBusyText(std::size_t kept, std::size_t total) {
  return "Engine busy; " + std::to_string(kept) + " of " + std::to_string(total) +
         " points kept";
}

cryo::app::RunRecord sweepPointRecord(const SweepRunner& sweep, std::size_t k,
                                      const cryo::app::RunRecordMeta& meta,
                                      const std::string& sweepId) {
  const SweepPoint& p = sweep.points().at(k);
  cryo::app::RunRecordMeta m = meta;
  m.inputFp = p.fingerprint;
  cryo::app::RunRecord record;
  if (p.record.has_value()) {
    record = *p.record;
    record.id = m.id;
    record.label = m.label;
    record.createdUtc = m.createdUtc;
    record.inputFp = m.inputFp;
    if (!m.backend.empty()) record.backend = m.backend;
  } else {
    record.id = m.id;
    record.kind = sweep.target() == SweepTarget::Plate ? cryo::app::RunKind::Plate
                                                       : cryo::app::RunKind::Cycle;
    record.label = m.label;
    record.createdUtc = m.createdUtc;
    record.inputFp = m.inputFp;
    record.engineStamp = m.engineStamp;
    record.backend = m.backend;
    record.ok = false;
    record.error = p.error.empty() ? std::string("no result") : p.error;
  }
  record.sweepId = sweepId;
  record.sweepField = sweepFieldName(sweep.plan().field);
  record.sweepValue = p.value;
  return record;
}

}  // namespace cryostudio
