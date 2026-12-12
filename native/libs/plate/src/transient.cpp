// ============================================================================================
// transient.cpp — E9 transient plate orchestrator (see cryo/plate/transient.hpp).
// Composition root for the deterministic transient march. Focused internal modules own
// profile/schedule construction, frame/replay selection, per-step assembly, and pool dynamics.
// Time is composed from exact schedule nodes; the result is byte-identical across runs and
// supported thread counts (the conduction backend's D-N5 guarantee).
// ============================================================================================
#include "cryo/plate/transient.hpp"
#include "cryo/plate/adaptive_plate_transient.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <utility>

#include "bath.hpp"            // runBath, decorateBathResult (frozen bath seed)
#include "bath_ipa_props.hpp"  // ipaLiquidProps (naturalConvection seed)
#include "bath_sat_table.hpp"  // bathSatTableFor (embedded-table fluids)
#include "cryo/plate/channels/correlations.hpp"  // Cooper closure during pool replay
#include "cryo/plate/channels/satTable.hpp"      // SatInterp / SatSample (β pool state props)
#include "parallel.hpp"        // cryo::conduction::BlockedFor (deterministic fixed partition)
#include "simulate_prep.hpp"   // D-E9-8: shared prep + finalize (pure code motion from simulate.cpp)
#include "transient_frames.hpp"
#include "transient_pool_dynamics.hpp"
#include "transient_profile_schedule.hpp"
#include "transient_step.hpp"

namespace cryo::plate {
namespace {

namespace cc = cryo::conduction;
using cryo::SimWarning;
using cryo::WarningSeverity;
using simprep::ContactTrack;
using simprep::LoadTrack;
using simprep::PreparedPlate;
using simprep::W;
using simprep::emptyResult;
using simprep::finalizeResult;
using simprep::gridResult;
using simprep::preparePlate;
using simprep::qnan;

// ------------------------------------------------------------------------------------------
// March context — everything frozen before step 1
// ------------------------------------------------------------------------------------------

struct MarchContext {
  // Refusal channel: refused ⇒ `refusal` is the error-shaped PlateSimResult (warnings inside)
  // and `error` the message; nothing else is meaningful.
  bool refused{false};
  cryo::PlateSimResult refusal;
  std::string error;
  /// E19 run window (P8): refused because a cryo::conduction::SolveCancelled stopped the seed
  /// (marchContextOrStopped); nothing else in the context is meaningful, not even `refusal`.
  bool solveCancelled{false};

  PreparedPlate prep;
  /// The march's ONE frozen solid mask, built once in buildMarchContext. The seed problem and
  /// StepSolver share THIS pointer, so the backend's AssemblyCache matches it by identity from
  /// the first step instead of content-scanning ~25 MB on every solve. Empty until prep runs.
  std::shared_ptr<const std::vector<std::uint8_t>> solidMask;
  TransientSchedule schedule;
  transient_detail::ProfileBindings bindings;  // bySource, 1:1 with pin.load.sources
  std::vector<const PowerProfile*> trackProfile;  // 1:1 with prep.loadTracks
  double rhoCp{0};
  double k{0};
  double tolerance{1e-6};
  int64_t maxIterations{5000};
  bool poolMode{false};
  /// D-E9-9 (α) / D-E9β-5 (β): the Robin set used by the CURRENT schedule step. Frozen
  /// posture: the seed solve's accepted set for the whole march (α verbatim). Dynamic posture:
  /// rebuilt after every step from (pool state, level, wall field) for the next step.
  std::vector<cc::RobinFace> frozenRobin;
  std::optional<double> TfluidRef;         ///< Pool modes: Tsat / bath reference for Rjc.
  /// β: the seed flooded solve's charge readouts (chargeInverse rigs) — seeds (m₀, level₀).
  std::optional<cryo::FloodedChargeResult> seedCharge;
  cc::ConductionSolution seedSol;
  double seedAppliedW{0};  ///< Σ per-source seed power (pre excluded-island drop).
  std::optional<SinglePhaseCoupleArgs> waterArgs;
  std::optional<SinglePhaseCoupleOutcome> seedWater;
  // Frozen-pool CHF diagnostic: chfRatio(t) = peakRobinFlux(t) / qCHF with qCHF derived ONCE
  // from the seed (frozen pool ⇒ frozen qCHF). Evaluable iff the seed reported an evaluable
  // ratio > 0 and a positive seed peak flux.
  bool chfEvaluable{false};
  double qCHF{0};
  // E9/γ (D-E9γ-1/2): EXPERIMENTAL state — engaged IFF spec.gamma.enabled (the schedule
  // validated the flag: dynamic posture required, knobs finite). faceRegime is 1:1 with the
  // prep's wetted-face ordering (0 = NUCLEATE, 1 = POST_CHF); gammaCurve is the latest
  // schedule-node boiling curve.
  bool gammaOn{false};
  std::vector<uint8_t> faceRegime;
  GammaBoilingCurve gammaCurve;
  std::vector<SimWarning> warnings;  ///< schedule + capability + prep + seed accumulations.
};

void refuseEmpty(MarchContext& ctx, const char* code, const std::string& msg) {
  ctx.warnings.push_back(W(code, WarningSeverity::Critical, msg));
  ctx.refusal = emptyResult(msg, ctx.warnings);
  ctx.refused = true;
  ctx.error = msg;
}

void refuseGrid(MarchContext& ctx, const VoxelGrid& grid, const char* code,
                const std::string& msg) {
  ctx.warnings.push_back(W(code, WarningSeverity::Critical, msg));
  ctx.refusal = gridResult(grid, ctx.warnings, msg);
  ctx.refused = true;
  ctx.error = msg;
}


/// Peak positive-side Robin flux over the FROZEN set (the chf diagnostic numerator).
double peakRobinFlux(const MarchContext& ctx, const std::vector<double>& T) {
  double peak = -std::numeric_limits<double>::infinity();
  for (const cc::RobinFace& f : ctx.frozenRobin) {
    const double v = T[static_cast<std::size_t>(f.cell)];
    if (std::isfinite(v)) {
      const double q = f.h * (v - f.Tf);
      if (q > peak) peak = q;
    }
  }
  return peak;
}

/// Build the frozen march context: validation → schedule → prep → bindings → seed solve →
/// frozen Robin + CHF setup. Everything runTransient AND remarchFieldAtStep share.
MarchContext buildMarchContext(const TransientInput& input, const TransientSpec& spec,
                               const std::optional<cryo::SatTable>& table,
                               cc::ConductionBackend* be, int threadCount,
                               const std::function<bool()>& cancelled) {
  MarchContext ctx;
  const cryo::PlateSimInput& pin = input.plate;
  if (auto refusal = simprep::discretizationRefusal(pin)) {
    ctx.refused = true;
    ctx.error = refusal->error.value_or("Discretization refused");
    ctx.refusal = std::move(*refusal);
    return ctx;
  }

  // --- schedule (validates spec + profiles, grid-independent caps) -------------------------
  ctx.schedule = buildTransientSchedule(input, spec);
  for (const auto& w : ctx.schedule.warnings) ctx.warnings.push_back(w);
  if (!ctx.schedule.ok) {
    ctx.refusal = emptyResult(ctx.schedule.error, ctx.warnings);
    ctx.refused = true;
    ctx.error = ctx.schedule.error;
    return ctx;
  }

  // --- capability checks (input-determined, before any geometry work) ----------------------
  // D-E9β-1: DYNAMIC pool posture supports floodedPool rigs ONLY. Bath pots are open,
  // pressure-pinned systems (a different dynamic model); E0/uniform-h rigs have no pool.
  // Refuse loudly — never a silent fallback to frozen.
  if (spec.pool.posture == PoolPosture::Dynamic &&
      pin.wettedMode != cryo::WettedMode::FloodedPool) {
    refuseEmpty(ctx, "TRANSIENT_BAD_SPEC",
                "transient: pool.posture 'dynamic' requires a floodedPool rig in β — bath pots "
                "and uniform-h rigs have no dynamic-pool model (D-E9β-1); use the frozen "
                "posture or switch the wetted mode.");
    return ctx;
  }
  const bool detailedWater = pin.channels && pin.channels->phase == cryo::ChannelPhase::SinglePhase;
  if (pin.channels && !detailedWater) {
    refuseEmpty(ctx, "TRANSIENT_UNSUPPORTED_MODE",
                "Transient channel cooling requires a single-phase liquid with a prescribed inlet and flow.");
    return ctx;
  }
  if (detailedWater && (!input.liquidTable || pin.wettedMode != cryo::WettedMode::InternalChannels)) {
    refuseEmpty(ctx, "TRANSIENT_UNSUPPORTED_MODE",
                "Transient single-phase cooling requires internal channels and a prepared liquid-property table.");
    return ctx;
  }
  for (const cryo::HeatSourceRect& rect : pin.load.sources) {
    // preparePlate validates and places every authored TEC on the detailed-water path.
    if (!detailedWater && rect.tec && tecSpecUsable(*rect.tec)) {
      refuseEmpty(ctx, "TRANSIENT_UNSUPPORTED_MODE",
                  "Transient TEC operation requires detailed single-phase liquid channels.");
      return ctx;
    }
  }
  // E13/P1: source bodies are not marched yet — preparePlate would PLACE them, but the step
  // loads rebuild from rect tracks only, so body heat would be silently absent from the march
  // (the P0 gap). Refuse loudly; body heat + per-body thermal mass are a recorded follow-up.
  if (!pin.sourceBodies.empty()) {
    refuseEmpty(ctx, "TRANSIENT_UNSUPPORTED_MODE",
                "transient: source bodies (E13) are not supported by the march yet — body heat "
                "and per-body thermal mass are a recorded follow-up; run a steady solve.");
    return ctx;
  }
  const bool densityOk = pin.material.density.has_value() &&
                         std::isfinite(*pin.material.density) && *pin.material.density > 0;
  const bool cpOk =
      pin.material.cp.has_value() && std::isfinite(*pin.material.cp) && *pin.material.cp > 0;
  if (!densityOk || !cpOk) {
    refuseEmpty(ctx, "TRANSIENT_MATERIAL_INCAPABLE",
                "transient: the plate material \"" + pin.material.name +
                    "\" carries no density/cp — it is not transient-capable; pick a "
                    "transient-capable material preset (D-E9-6: never silently defaulted).");
    return ctx;
  }
  ctx.rhoCp = *pin.material.density * *pin.material.cp;  // ρcp, J/(m³·K) — D-E9-6 seam
  // E9/γ (D-E9γ-1): badge every γ march that clears the capability gate (the SC_EXPERIMENTAL
  // pattern: on the result — including mid-march abort partials — absent on the spec/mode
  // refusals above). The schedule already refused gamma+frozen and bad knobs.
  if (spec.gamma.enabled) {
    ctx.gammaOn = true;
    ctx.warnings.push_back(
        W("TRANSIENT_GAMMA_EXPERIMENTAL", WarningSeverity::Info,
          "transient: gamma is EXPERIMENTAL (research-grade) — per-face film-boiling regime "
          "switch (Cooper nucleate -> Zuber CHF -> transition/Berenson film with a re-wet "
          "deadband) + reduced-order refrigerant-side dynamics (pulldown/condenser lags, "
          "evaporator wall mass, lumped loop inventory). The correlations are literature "
          "forms at research-grade confidence; every gamma readout is EXPERIMENTAL."));
  }
  // The dominant α model bias, badged machine-readably on EVERY march (review F-4; the CHF
  // approximation already gets a per-march badge — the bigger bias must not ride prose only).
  // Direction (review F-1): constant 300 K cp OVERSTATES thermal mass at cryo temperatures.
  ctx.warnings.push_back(
      W("TRANSIENT_CP_CONSTANT", WarningSeverity::Info,
        "transient: material cp/density are 300 K reference constants (cp(T) tables are the "
        "recorded follow-up). cp drops toward cryogenic temperatures, so thermal mass is "
        "OVERSTATED and the modeled rise is SLOWER than reality: below ~250 K timeToLimitS "
        "is biased LATE (optimistic for heat-up limit crossings; cool-down readings are the "
        "conservative side, and timeAboveLimitS is phase-dependent — a horizon-truncated "
        "heat-up UNDER-reads it)."));
  if (pin.solveFor.has_value())
    ctx.warnings.push_back(W("TRANSIENT_SOLVEFOR_IGNORED", WarningSeverity::Info,
                             "transient: solveFor is ignored — the transient is a forward "
                             "march (the power-vs-duration envelope is staged later)."));

  // --- shared prep (D-E9-8) ----------------------------------------------------------------
  const std::function<void(double, const std::string&)> noProgress = [](double,
                                                                        const std::string&) {};
  // E19 no-cap: the march adds its per-cell fields and its keyframe budget to the estimate.
  const int64_t frameBudget = spec.frames.budgetBytes.value_or(kTransientDefaultFrameBudgetBytes);
  const simprep::AdmissionExtras marchExtras{
      cryo::conduction::memory::kTransientBytesPerTotalCell,
      frameBudget > 0 ? static_cast<std::uint64_t>(frameBudget) : std::uint64_t{0}, true};
  ctx.prep = preparePlate(pin, table, noProgress, nullptr, marchExtras, cancelled);
  if (ctx.prep.refusal.has_value()) {
    ctx.refusal = std::move(*ctx.prep.refusal);
    ctx.refused = true;
    ctx.error = ctx.refusal.error.value_or("plate prep refused");
    return ctx;
  }
  simprep::applyHostHeadroom(pin, ctx.prep, *be);
  for (const auto& w : ctx.prep.warnings) ctx.warnings.push_back(w);
  ctx.prep.warnings.clear();
  const VoxelGrid& grid = ctx.prep.grid();
  // The march's single frozen mask (see MarchContext::solidMask). One copy here; every
  // conduction problem this march builds — the seed below and every StepSolver step — shares it.
  ctx.solidMask = cc::freezeMask(std::vector<std::uint8_t>(grid.solid));

  // --- structural ceiling: steps × cells (D-E9-5; the D-V4-2/7 override style) --------------
  const int64_t totalCells = static_cast<int64_t>(grid.nx) * grid.ny * grid.nz;
  const int64_t stepCellCap =
      spec.maxStepCellProduct.value_or(kTransientDefaultMaxStepCellProduct);
  if (ctx.schedule.totalSteps > stepCellCap / std::max<int64_t>(totalCells, 1)) {
    refuseGrid(ctx, grid, "TRANSIENT_STEP_LIMIT",
               "transient: totalSteps × gridCells exceeds the structural ceiling (" +
                   std::to_string(ctx.schedule.totalSteps) + " steps × " +
                   std::to_string(totalCells) +
                   " cells > " + std::to_string(stepCellCap) +
                   ") — raise maxStepCellProduct explicitly or coarsen dtMaxS.");
    return ctx;
  }

  // --- bindings → per-track profiles ---------------------------------------------------------
  ctx.bindings = transient_detail::resolveProfileBindings(input);
  // (binding warnings already surfaced through the schedule, which resolves identically —
  // do not double-push them here.)
  ctx.trackProfile.assign(ctx.prep.loadTracks.size(), nullptr);
  const cryo::HeatSourceRect* base = pin.load.sources.data();
  for (std::size_t i = 0; i < ctx.prep.loadTracks.size(); ++i) {
    const std::size_t idx = static_cast<std::size_t>(ctx.prep.loadTracks[i].rect - base);
    ctx.trackProfile[i] = ctx.bindings.bySource[idx];
  }
  // N-6 (β polish): a profile bound to a source the prep DROPPED (LOAD_OUTSIDE_PLATE — no
  // loaded cells) is silently inert: the label matched exactly one source so
  // TRANSIENT_PROFILE_UNMATCHED never fires. Warn explicitly.
  for (std::size_t idx = 0; idx < ctx.bindings.bySource.size(); ++idx) {
    if (ctx.bindings.bySource[idx] == nullptr) continue;
    bool applied = false;
    for (const LoadTrack& tr : ctx.prep.loadTracks) applied = applied || tr.rect == &pin.load.sources[idx];
    if (!applied)
      ctx.warnings.push_back(
          W("TRANSIENT_PROFILE_INERT", WarningSeverity::Warning,
            "transient: the profile bound to source \"" +
                pin.load.sources[idx].label.value_or("unnamed") +
                "\" is INERT — the source applies no load (it covers no solid column), so the "
                "profile drives nothing."));
  }

  ctx.k = pin.material.k;
  ctx.tolerance = pin.tolerance.value_or(1e-6);
  ctx.maxIterations = pin.maxIterations.value_or(5000);

  // --- the SEED steady solve at the t = 0⁻ powers (D-E9-9) ----------------------------------
  std::vector<cc::NeumannSource> seedNeumann;
  transient_detail::buildStepLoads(ctx.prep, ctx.trackProfile, 0.0, seedNeumann,
                                   ctx.seedAppliedW);
  // The honest seed input: profile-driven sources carry their seed power (the pool closures
  // read appliedPower/neumann, but the input copy keeps every consumer consistent).
  cryo::PlateSimInput seedInput = pin;
  for (std::size_t i = 0; i < ctx.prep.loadTracks.size(); ++i) {
    if (ctx.trackProfile[i] == nullptr) continue;
    const std::size_t idx = static_cast<std::size_t>(ctx.prep.loadTracks[i].rect - base);
    seedInput.load.sources[idx].power = evalProfileLeft(*ctx.trackProfile[i], 0.0);
  }

  double seedChfRatio = 0;
  bool seedChfEvaluable = false;
  if (detailedWater) {
    auto& args = ctx.waterArgs.emplace();
    args.input = std::move(seedInput);
    args.grid = grid;
    args.table = *input.liquidTable;
    args.backend = be;
    args.threadCount = threadCount;
    args.solidMask = ctx.solidMask;
    args.requireConvergence = true;
    args.cancelled = cancelled;
    auto seed = transient_detail::solveWaterStep(args, ctx.prep, ctx.trackProfile, 0, 0, nullptr);
    for (const auto& w : seed.water->warnings) ctx.warnings.push_back(w);
    if (!seed.sol.ok) {
      refuseGrid(ctx, grid, "TRANSIENT_STEP_FAILED", "Transient single-phase seed failed. " + seed.sol.error);
      return ctx;
    }
    args.rhoCp = ctx.rhoCp;
    ctx.seedWater = std::move(seed.water);
    ctx.frozenRobin = std::move(ctx.seedWater->robin);
    ctx.seedAppliedW = seed.appliedW;
    ctx.seedSol = std::move(seed.sol);
    ctx.TfluidRef = pin.channels->inletTemperature;
    ctx.warnings.push_back(W("TRANSIENT_WATER_QUASISTEADY", WarningSeverity::Info,
        "Single-phase liquid and any TEC equilibrate at each solid time step. Inlet and flow are "
        "prescribed. Fluid residence time and module thermal mass are omitted."));
  } else if (pin.wettedMode == cryo::WettedMode::FloodedPool) {
    ctx.poolMode = true;
    FloodedArgs fargs;
    fargs.input = seedInput;
    fargs.grid = grid;
    fargs.cls = ctx.prep.cls;
    fargs.faces = ctx.prep.faces;
    fargs.table = *table;  // presence guaranteed by the prep's floodedTableMissing guard
    fargs.neumann = seedNeumann;
    fargs.appliedPower = ctx.seedAppliedW;
    fargs.baseLayers = ctx.prep.addedLayers;
    fargs.threadCount = threadCount;
    fargs.backend = be;
    const FloodedOutcome outcome = runFloodedPool(fargs);
    for (const auto& w : outcome.warnings) ctx.warnings.push_back(w);
    if (!outcome.ok) {
      refuseGrid(ctx, grid, "TRANSIENT_STEP_FAILED",
                 "transient: the t = 0 flooded-pool seed solve failed — " + outcome.error);
      return ctx;
    }
    ctx.frozenRobin = outcome.robin;
    ctx.seedSol = outcome.sol;
    ctx.TfluidRef = outcome.Tsat;
    ctx.seedCharge = outcome.charge;  // β: seeds (m₀, level₀) on chargeInverse rigs
    seedChfRatio = outcome.chfRatio;
    seedChfEvaluable = outcome.chfEvaluable;
  } else if (ctx.prep.isBath) {
    ctx.poolMode = true;
    BathArgs bargs;
    bargs.input = seedInput;
    bargs.grid = grid;
    bargs.cls = ctx.prep.cls;
    bargs.faces = ctx.prep.faces;
    // E7ε: embedded-table fluids never touch CoolProp; a CoolProp fluid rides the caller's
    // table (the simulate.cpp bath-branch resolution, minus TEC — refused above).
    const std::optional<cryo::SatTable> embedded = bathSatTableFor(pin.bath->fluid);
    if (embedded.has_value()) bargs.table = *embedded;
    else if (table.has_value()) bargs.table = *table;
    if (pin.bath->family == cryo::BathFamily::NaturalConvection)
      bargs.naturalProps = ipaLiquidProps();
    bargs.neumann = seedNeumann;
    bargs.appliedPower = ctx.seedAppliedW;
    bargs.threadCount = threadCount;
    bargs.backend = be;
    const BathOutcome outcome = runBath(bargs);
    for (const auto& w : outcome.warnings) ctx.warnings.push_back(w);
    if (!outcome.ok) {
      refuseGrid(ctx, grid, "TRANSIENT_STEP_FAILED",
                 "transient: the t = 0 bath seed solve failed — " + outcome.error);
      return ctx;
    }
    ctx.frozenRobin = outcome.robin;
    ctx.seedSol = outcome.sol;
    ctx.TfluidRef = outcome.TfluidRef;
    // The bath decoration's finite-guarded chfRatio (nucleatePool; absent for
    // naturalConvection). Decoration warnings (family caveats/honesty) ride the seed.
    const BathDecoration dec = decorateBathResult(outcome.readouts);
    for (const auto& w : dec.warnings) ctx.warnings.push_back(w);
    if (dec.result.chfRatio.has_value()) {
      seedChfRatio = *dec.result.chfRatio;
      seedChfEvaluable = true;
    }
  } else {
    // E0 uniform-h (+ambient): the prep's Robin set IS the frozen BC.
    ctx.frozenRobin = ctx.prep.robin;
    cc::ConductionProblem prob;
    prob.nx = grid.nx;
    prob.ny = grid.ny;
    prob.nz = grid.nz;
    prob.dx = grid.dx;
    prob.solid = ctx.solidMask;  // the march's mask — primes the cache for step 1's identity hit
    prob.k = ctx.k;
    prob.robin = ctx.frozenRobin;
    prob.neumann = seedNeumann;
    prob.tolerance = ctx.tolerance;
    prob.maxIterations = ctx.maxIterations;
    ctx.seedSol = be->solve(prob, threadCount);
  }
  if (!ctx.seedSol.ok) {
    ctx.warnings.push_back(W("NO_CONVERGENCE", WarningSeverity::Critical,
                             ctx.seedSol.error.empty() ? "Conduction solve did not converge."
                                                       : ctx.seedSol.error));
    refuseGrid(ctx, grid, "TRANSIENT_STEP_FAILED",
               "transient: the t = 0 seed solve did not converge");
    return ctx;
  }
  if (ctx.seedSol.excludedSolidCells > 0)
    ctx.warnings.push_back(
        W("ISOLATED_SOLID", WarningSeverity::Warning, "Isolated solid island(s) excluded."));

  // --- pool CHF diagnostic (α frozen approximation / β state-tracking), flagged honestly ----
  if (ctx.poolMode && seedChfEvaluable && seedChfRatio > 0) {
    const double peak0 = peakRobinFlux(ctx, ctx.seedSol.T);
    if (std::isfinite(peak0) && peak0 > 0) {
      ctx.qCHF = peak0 / seedChfRatio;
      ctx.chfEvaluable = true;
      // N-3 (β discharge): the message now states the late-biased/optimistic direction during
      // ramps and the posture-dependent validity window. Message-only — dumps serialize no
      // warnings, so no golden impact.
      ctx.warnings.push_back(W(
          "TRANSIENT_CHF_APPROX", WarningSeverity::Info,
          ctx.gammaOn
              ? "transient: the chfRatio series reports the ACTUAL peak submerged flux against "
                "the Zuber CHF re-derived at each schedule-step pool state. With the gamma "
                "film-boiling regime switch armed, a post-CHF face's flux COLLAPSES onto the "
                "transition/film curve, so the ratio can fall back below 1 while the wall "
                "excursion continues — read it beside the gamma film-area series."
              : spec.pool.posture == PoolPosture::Dynamic
              ? "transient: the chfRatio series is a QUASI-STATIC diagnostic — peak Robin flux "
                "against the Zuber CHF re-derived at each schedule-step pool state; within a "
                "step the frozen-h flux grows linearly in superheat where real nucleate flux "
                "grows superlinearly, so during ramps the ratio under-reads and timeToCHFS "
                "lands late (optimistic). The film-boiling regime switch is γ."
              : "transient: the chfRatio series is a FROZEN-POOL diagnostic — peak frozen-Robin "
                "flux against the t = 0 critical heat flux; it tracks the marching wall "
                "superheat but not pool-state evolution (dynamic pool is the β posture), and "
                "during ramps the frozen-h flux grows linearly in superheat where real "
                "nucleate flux grows superlinearly, so the ratio under-reads and timeToCHFS "
                "lands late (optimistic)."));
    }
  }
  // E9/γ (D-E9γ-2): seed regime = all NUCLEATE (the seed IS the steady nucleate Picard by
  // contract; a seed already above CHF flips at the first boundary — recorded).
  if (ctx.gammaOn) ctx.faceRegime.assign(ctx.prep.faces.wetted.size(), 0);
  return ctx;
}

// Per-source junction temperature at the CURRENT power (the measureJunction rule, peak
// anchor): contact-bearing sources use the finalizeResult junctionTempPeak stack arithmetic
// with power(t); plain sources read their peak finite base T.
double trackTj(const LoadTrack& tr, const ContactTrack* ct, double powerW,
               const std::vector<double>& T, const SinglePhaseCoupleOutcome* water) {
  double maxT = -std::numeric_limits<double>::infinity();
  int64_t n = 0;
  for (int64_t cell : tr.cells) {
    const double v = T[static_cast<std::size_t>(cell)];
    if (std::isfinite(v)) {
      n++;
      if (v > maxT) maxT = v;
    }
  }
  if (n == 0) return qnan();
  if (water) {
    const auto cold = water->coldByRect.find(tr.rect);
    if (cold != water->coldByRect.end()) maxT = cold->second;
  }
  if (ct == nullptr) return maxT;
  if (ct->meshed.has_value()) {
    const double qFlux = powerW / (tr.rect->w * tr.rect->d);
    return maxT + qFlux * ct->meshed->tim1R * 1e-6 +
           (qFlux / ct->meshed->spreadRatio) * ct->meshed->tim2R * 1e-6;
  }
  const double R = *tr.rect->contactResistance;
  return maxT + (powerW / (tr.rect->w * tr.rect->d)) * R * 1e-6;
}

/// E19 run window (P8): buildMarchContext for runTransient. A cryo::conduction::SolveCancelled
/// thrown inside the seed (by the backend's solve monitor, in any seed solve: E0, bath, flooded
/// pool or detailed water) or, since P9, inside the plate preparation (preparePlate polls
/// `cancelled`) unwinds out of buildMarchContext, which destroys the partial context;
/// it comes back here as a refused context flagged `solveCancelled`, which runTransient turns
/// into the set-up cancel's shape (ok, cancelled, empty series). Uncancelled, the context is
/// buildMarchContext's own, returned in place.
MarchContext marchContextOrStopped(const TransientInput& input, const TransientSpec& spec,
                                   const std::optional<cryo::SatTable>& table,
                                   cc::ConductionBackend* be, int threadCount,
                                   const std::function<bool()>& cancelled) {
  try {
    return buildMarchContext(input, spec, table, be, threadCount, cancelled);
  } catch (const cc::SolveCancelled&) {
    MarchContext stopped;
    stopped.refused = true;
    stopped.solveCancelled = true;
    return stopped;
  }
}
}  // namespace
// --------------------------------------------------------------------------------------------
// runTransient — the march
// --------------------------------------------------------------------------------------------

TransientResult runTransient(const TransientInput& input, const TransientSpec& spec,
                             const TransientStepCallback& perStep,
                             const std::optional<cryo::SatTable>& table,
                             cryo::conduction::ConductionBackend* backend, int threadCount,
                             const PoolDynamics* poolDyn, const std::function<bool()>& cancelled) {
  if (input.plate.discretization && input.plate.discretization->mode==DiscretizationMode::Adaptive)
    return runAdaptivePlateTransient(input,spec,perStep,cancelled,table,backend);
  TransientResult R;
  R.peakTjK = qnan();
  if (auto refusal = simprep::discretizationRefusal(input.plate)) {
    R.ok = false;
    R.error = refusal->error;
    R.warnings = refusal->warnings;
    R.lastStep = std::move(*refusal);
    return R;
  }

  // Conduction engine: caller-supplied, else a fresh CPU-f64 backend (the simulatePlate rule).
  std::unique_ptr<cc::ConductionBackend> owned;
  cc::ConductionBackend* be = backend;
  if (be == nullptr) {
    owned = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    be = owned.get();
  }

  MarchContext ctx = marchContextOrStopped(input, spec, table, be, threadCount, cancelled);
  if (ctx.refused) {
    // A set-up cancel: the predicate refused the preparation, or a SolveCancelled stopped the
    // seed. Either way nothing is completed, so the series stays empty.
    if (ctx.solveCancelled || (cancelled && cancelled())) {
      R.ok = true;
      R.cancelled = true;
      return R;
    }
    R.ok = false;
    R.error = ctx.error;
    R.lastStep = std::move(ctx.refusal);
    R.warnings = R.lastStep.warnings;
    return R;
  }

  const cryo::PlateSimInput& pin = input.plate;
  const VoxelGrid& grid = ctx.prep.grid();
  const int64_t N = ctx.schedule.totalSteps;
  const int64_t totalCells = static_cast<int64_t>(grid.nx) * grid.ny * grid.nz;
  const double cellVol = grid.dx * grid.dx * grid.dx;

  // Contact lookup for the per-step Tj series.
  std::map<const cryo::HeatSourceRect*, const ContactTrack*> contactByRect;
  for (const ContactTrack& ct : ctx.prep.contactTracks) contactByRect[ct.rect] = &ct;
  // Labeled tracks → TjBySource series (input order).
  std::vector<std::size_t> labeledTracks;
  for (std::size_t i = 0; i < ctx.prep.loadTracks.size(); ++i)
    if (ctx.prep.loadTracks[i].rect->label.has_value()) labeledTracks.push_back(i);

  const auto reserve = static_cast<std::size_t>(N) + 1;
  R.timeS.reserve(reserve);
  R.TmaxK.reserve(reserve);
  R.TbaseAvgK.reserve(reserve);
  R.residual.reserve(reserve);
  R.chfRatio.reserve(reserve);
  R.energyLedger.reserve(reserve);
  R.TjBySource.resize(labeledTracks.size());
  for (std::size_t j = 0; j < labeledTracks.size(); ++j) {
    R.TjBySource[j].label = *ctx.prep.loadTracks[labeledTracks[j]].rect->label;
    R.TjBySource[j].TjK.reserve(reserve);
  }
  std::vector<double> tjPeakSeries;
  tjPeakSeries.reserve(reserve);

  // Scalar extraction shared by the seed row and every step row.
  const auto pushRow = [&](double tS, const std::vector<double>& T, double residual,
                           const TransientLedgerStep& ledger, const SinglePhaseCoupleOutcome* water) -> double {
    // PARALLEL (byte-neutral): a per-block max + finiteness flag over a fixed partition, folded
    // in ASCENDING block order with the same strict `>` the serial scan used. Max over a fixed
    // partition is exact in any association (no rounding), and `anyFinite` is a boolean OR, so
    // both scalars are identical at every width. This scan runs once per march STEP over the
    // whole grid — it was the largest per-step host cost outside the solve.
    double Tmax = -std::numeric_limits<double>::infinity();
    bool anyFinite = false;
    {
      cc::BlockedFor sweep(static_cast<std::size_t>(totalCells));
      std::vector<double> blockMax(sweep.blocks(), -std::numeric_limits<double>::infinity());
      std::vector<uint8_t> blockAny(sweep.blocks(), 0);
      sweep.run([&](std::size_t block, std::size_t lo, std::size_t hi) {
        double best = -std::numeric_limits<double>::infinity();
        bool any = false;
        for (std::size_t i = lo; i < hi; ++i) {
          const double v = T[i];
          if (std::isfinite(v)) {
            any = true;
            if (v > best) best = v;
          }
        }
        blockMax[block] = best;
        blockAny[block] = any ? 1 : 0;
      });
      for (std::size_t b = 0; b < sweep.blocks(); ++b) {
        if (blockAny[b] == 0) continue;
        anyFinite = true;
        if (blockMax[b] > Tmax) Tmax = blockMax[b];
      }
    }
    if (!anyFinite) Tmax = qnan();
    double baseSum = 0;
    int64_t baseN = 0;
    for (const auto& [cell, power] : ctx.prep.loadedCellPower) {
      (void)power;
      const double v = T[static_cast<std::size_t>(cell)];
      if (std::isfinite(v)) {
        baseSum += v;
        baseN++;
      }
    }
    const double TbaseAvg = baseN > 0 ? baseSum / static_cast<double>(baseN) : qnan();
    double tjPeak = qnan();
    for (std::size_t i = 0; i < ctx.prep.loadTracks.size(); ++i) {
      const LoadTrack& tr = ctx.prep.loadTracks[i];
      const PowerProfile* prof = ctx.trackProfile[i];
      const double p = prof != nullptr ? evalProfileLeft(*prof, tS) : tr.rect->power;
      const auto it = contactByRect.find(tr.rect);
      const double tj = trackTj(tr, it == contactByRect.end() ? nullptr : it->second, p, T, water);
      if (std::isfinite(tj) && (!std::isfinite(tjPeak) || tj > tjPeak)) tjPeak = tj;
    }
    for (std::size_t j = 0; j < labeledTracks.size(); ++j) {
      const LoadTrack& tr = ctx.prep.loadTracks[labeledTracks[j]];
      const PowerProfile* prof = ctx.trackProfile[labeledTracks[j]];
      const double p = prof != nullptr ? evalProfileLeft(*prof, tS) : tr.rect->power;
      const auto it = contactByRect.find(tr.rect);
      R.TjBySource[j].TjK.push_back(
          trackTj(tr, it == contactByRect.end() ? nullptr : it->second, p, T, water));
    }
    double chf = qnan();
    if (ctx.chfEvaluable) {
      const double pk = peakRobinFlux(ctx, T);
      if (std::isfinite(pk)) chf = pk / ctx.qCHF;
    }
    R.timeS.push_back(tS);
    R.TmaxK.push_back(Tmax);
    R.TbaseAvgK.push_back(TbaseAvg);
    R.residual.push_back(residual);
    R.chfRatio.push_back(chf);
    R.energyLedger.push_back(ledger);
    tjPeakSeries.push_back(tjPeak);
    return tjPeak;
  };
  const auto popRow = [&]() {
    R.timeS.pop_back();
    R.TmaxK.pop_back();
    R.TbaseAvgK.pop_back();
    R.residual.pop_back();
    R.chfRatio.pop_back();
    R.energyLedger.pop_back();
    for (TransientSourceSeries& source : R.TjBySource) source.TjK.pop_back();
    tjPeakSeries.pop_back();
  };

  // --- E9/beta dynamic pool state (engaged only for the Dynamic posture) -------------------
  // The frozen path does not instantiate or advance pool state.
  const bool poolDynamic = spec.pool.posture == PoolPosture::Dynamic;
  transient_detail::PoolRuntimeState dp;
  std::optional<transient_detail::PoolMarchBindings> poolBindings;
  if (poolDynamic) {
    poolBindings.emplace(transient_detail::PoolMarchBindings{
        pin,
        spec,
        *table,
        poolDyn,
        ctx.gammaOn,
        ctx.seedAppliedW,
        ctx.seedCharge,
        grid,
        ctx.prep.faces.wetted,
        ctx.prep.addedLayers,
        ctx.prep.faceArea,
        ctx.frozenRobin,
        ctx.faceRegime,
        ctx.gammaCurve,
        ctx.chfEvaluable,
        ctx.qCHF,
        ctx.TfluidRef,
        ctx.warnings,
        R,
    });
    transient_detail::initializePoolRuntime(dp, *poolBindings);
  }

  // The same endpoint feeds the cold-side series, independently marched water energy,
  // and final decoration. Keep the most recent accepted endpoint across failures/cancellation.
  auto lastWater = std::move(ctx.seedWater);
  auto* waterArgs = ctx.waterArgs ? &*ctx.waterArgs : nullptr;
  const auto robinHeat = [&](const std::vector<cc::RobinFace>& robin, const std::vector<double>& T) {
    double q = 0;
    for (const auto& face : robin) {
      const double temp = T[static_cast<std::size_t>(face.cell)];
      if (std::isfinite(temp)) q += face.h * ctx.prep.faceArea * (temp - face.Tf);
    }
    return q;
  };
  const auto waterLedger = [&](TransientLedgerStep& ledger, const SinglePhaseCoupleOutcome& water) {
    ledger.waterEnthalpyGainW = pin.channels->mdotTotal *
        (water.channels.mixedExitEnthalpy - pin.channels->inletEnthalpy);
    // Replace only fed-channel wall flux with energy transported through the liquid ports.
    // Exterior and unfed-face flux remain independently evaluated from the solid field.
    ledger.qOutW += *ledger.waterEnthalpyGainW - water.channels.duty;
    if (!water.tecStages.empty()) {
      double electricalW = 0;
      for (const auto& stage : water.tecStages) electricalW += stage.powerElec;
      ledger.tecElectricalW = electricalW;
    }
  };
  // --- seed row (t = 0) ----------------------------------------------------------------------
  const double seedQIn = ctx.seedAppliedW - ctx.seedSol.excludedPower;
  {
    TransientLedgerStep zero{};
    zero.qInW = seedQIn;
    if (lastWater) {
      zero.qOutW = robinHeat(ctx.frozenRobin, ctx.seedSol.T);
      waterLedger(zero, *lastWater);
      // Steady seed: both instantaneous powers exist, but no interval has elapsed.
      zero.relError = std::abs(zero.qInW - zero.qOutW) /
                      std::max({std::abs(zero.qInW), std::abs(zero.qOutW), 1e-9});
    }
    const double tj0 = pushRow(0.0, ctx.seedSol.T, ctx.seedSol.residual, zero,
                               lastWater ? &*lastWater : nullptr);
    R.peakTjK = tj0;
    R.peakTjStepIndex = 0;
    if (poolDynamic) {
      double seedQPool = 0;
      for (const cc::RobinFace& f : ctx.frozenRobin) {
        const double v = ctx.seedSol.T[static_cast<std::size_t>(f.cell)];
        if (std::isfinite(v)) seedQPool += f.h * ctx.prep.faceArea * (v - f.Tf);
      }
      transient_detail::appendPoolRow(R, dp, ctx.gammaOn, seedQPool, dp.Qpump, dp.gQs);
    }
  }
  double peakTrack = std::isfinite(R.peakTjK) ? R.peakTjK : qnan();
  double peakTmaxFallback = R.TmaxK[0];
  int64_t peakStep = 0;

  // --- keyframe plan + ring ------------------------------------------------------------------
  const std::vector<uint8_t> keep =
      transient_detail::planKeyframes(ctx.schedule, spec.frames, totalCells);
  R.keyframes.push_back({0, 0.0, ctx.seedSol.T});

  // --- the march -----------------------------------------------------------------------------
  // OWNERSHIP INVARIANT held across the whole loop: `prevTShared` OWNS the bytes `lastSol.T`
  // carries, and lastSol.T is left moved-from. Every in-loop reader of "the field of the last
  // completed step" therefore reads *prevTShared — the SAME bytes lastSol.T used to hand them —
  // and the uniform post-loop restore puts them back into lastSol.T for finalizeResult. That
  // restore covers all four exits (horizon reached, cancel, step non-convergence, pool-advance
  // failure) with one statement, so no path can reach finalize with a moved-from field.
  //
  // The seed field is thereby shared instead of copied three ways: `peakShared` starts as an
  // ALIAS of it (the keepPeak side buffer materializes at most once, at ring insertion) and the
  // per-step warm start / Tⁿ pair is one refcounted buffer. Only the ring keyframe below still
  // takes its own copy, because the ring outlives the chain.
  cc::ConductionSolution lastSol = ctx.seedSol;  // the finalize target
  auto prevTShared = cc::freezeField(std::move(lastSol.T));
  std::shared_ptr<const std::vector<double>> peakShared = prevTShared;
  double lastCompletedT = 0.0;
  int64_t lastCompletedStep = 0;
  double lastAppliedW = ctx.seedAppliedW;
  bool failed = false;

  transient_detail::StepSolver solver(grid, ctx.solidMask, ctx.k, ctx.tolerance,
                                      ctx.maxIterations, ctx.rhoCp, be, threadCount);
  solver.setRobin(ctx.frozenRobin);

  for (int64_t s = 1; s <= N; ++s) {
    if (cancelled && cancelled()) {
      R.cancelled = true;
      break;
    }
    // E19 run window (P8): a SolveCancelled thrown inside the step's solves (the backend's solve
    // monitor) is a cancel of this step: it LEAVES the loop, exactly like the cancel checks
    // around it, so R, the keyframes, prevTShared and lastWater stay the coherent prefix of the
    // completed steps and the restore below finalizes step s-1. Only solver.step is inside the
    // try: nothing the step loop writes after it can be half done.
    transient_detail::StepOutcome o;
    try {
      o = solver.step(ctx.schedule, ctx.prep, ctx.trackProfile, s, prevTShared, waterArgs);
    } catch (const cc::SolveCancelled&) {
      R.cancelled = true;
      break;
    }
    if (cancelled && cancelled()) {
      R.cancelled = true;
      break;
    }
    if (o.water) {
      for (const auto& w : o.water->warnings) {
        const auto matches = [&](const SimWarning& seen) { return seen.code == w.code; };
        if (std::none_of(ctx.warnings.begin(), ctx.warnings.end(), matches)) ctx.warnings.push_back(w);
      }
    }
    if (!o.sol.ok) {
      const std::string msg =
          "transient: step " + std::to_string(s) + " (t = " + std::to_string(o.tS) +
          " s) did not converge — march aborted; the partial series up to the previous step "
          "is returned. " + (o.sol.error.empty() ? std::string() : o.sol.error);
      ctx.warnings.push_back(W("TRANSIENT_STEP_FAILED", WarningSeverity::Critical, msg));
      R.error = msg;
      failed = true;
      break;
    }
    const double qIn = o.appliedW - o.sol.excludedPower;
    // Per-step energy ledger: the discrete BE identity Σ hA(T−Tf) + Σ mC(T−Tⁿ) = Σ Q holds
    // up to the CG residual; report it over the step interval.
    TransientLedgerStep led{};
    led.qInW = qIn;
    const auto& stepRobin = o.water ? o.water->robin : ctx.frozenRobin;
    led.qOutW = robinHeat(stepRobin, o.sol.T);
    if (o.water) waterLedger(led, *o.water);
    const double qOut = led.qOutW;
    double dStored = 0;
    // Tⁿ for this step — still the PREVIOUS step's field: prevTShared is not advanced until
    // after every reader below. (Deliberately serial: one running FP sum in index order.)
    const std::vector<double>& prevField = *prevTShared;
    for (int64_t i = 0; i < totalCells; ++i) {
      const double tn = prevField[static_cast<std::size_t>(i)];
      const double tn1 = o.sol.T[static_cast<std::size_t>(i)];
      if (std::isfinite(tn) && std::isfinite(tn1)) dStored += ctx.rhoCp * cellVol * (tn1 - tn);
    }
    led.dStoredJ = dStored;
    const double qInJ = qIn * o.dtS;
    const double qOutJ = qOut * o.dtS;
    const double den = std::max(
        std::max(std::abs(qInJ), std::abs(qOutJ)), std::max(std::abs(dStored), 1e-9));
    led.relError = std::abs(qInJ - qOutJ - dStored) / den;
    if (o.water) {
      // One milliwatt per liquid branch plus 1% of the largest step energy accommodates
      // near-zero duties and the separately bounded channel and solid residuals.
      const double absoluteJ = .001 * static_cast<double>(o.water->channels.channels.size()) * o.dtS;
      if (!(std::abs(qInJ - qOutJ - dStored) <= absoluteJ + .01 * den)) {
        R.error = "Heat input, liquid enthalpy gain, other losses and solid storage did not "
                  "balance at transient step " + std::to_string(s) + ".";
        ctx.warnings.push_back(W("TRANSIENT_STEP_FAILED", WarningSeverity::Critical, *R.error));
        failed = true;
        break;
      }
    }

    const double tjPeak = pushRow(o.tS, o.sol.T, o.sol.residual, led, o.water ? &*o.water : nullptr);
    if (poolDynamic) {
      // The wall solve consumed the state/Robin set at t[s-1]. Advance every physical pool
      // variable over this one schedule interval (dt <= dtMax), then store the synchronized
      // endpoint state. K controls only whether the expensive cycle target is refreshed for
      // future intervals; the terminal node deliberately skips a useless refresh.
      const double intervalQpump = dp.Qpump;
      const double intervalQevapQs = dp.gQs;
      const bool refreshCycle =
          s < N && ctx.schedule.macroBoundary[static_cast<std::size_t>(s - 1)] == 1;
      std::string perr;
      const char* pcode = "TRANSIENT_POOL_RANGE";
      if (!transient_detail::advancePoolRuntime(dp, *poolBindings, s, o.tS, o.dtS, qOut,
                                                refreshCycle, o.sol.T, perr, pcode)) {
        // A coupled step is atomic in the public series: discard the already-extracted wall row
        // when its pool endpoint refuses, leaving a coherent prefix at the previous node.
        popRow();
        ctx.warnings.push_back(W(pcode, WarningSeverity::Critical, perr));
        R.error = perr;
        failed = true;
        break;
      }
      transient_detail::appendPoolRow(R, dp, ctx.gammaOn, qOut, intervalQpump,
                                      intervalQevapQs);
      if (s < N) solver.setRobin(ctx.frozenRobin);
    }

    // Peak-Tj tracking (Tmax fallback when no source Tj is evaluable).
    bool newPeak = false;
    if (std::isfinite(tjPeak)) {
      if (!std::isfinite(peakTrack) || tjPeak > peakTrack) {
        peakTrack = tjPeak;
        newPeak = true;
      }
    } else if (!std::isfinite(peakTrack)) {
      const double tm = R.TmaxK.back();
      if (std::isfinite(tm) && (!std::isfinite(peakTmaxFallback) || tm > peakTmaxFallback)) {
        peakTmaxFallback = tm;
        newPeak = true;
      }
    }
    if (newPeak) peakStep = s;

    if (keep[static_cast<std::size_t>(s)]) R.keyframes.push_back({s, o.tS, o.sol.T});

    lastCompletedT = o.tS;
    lastCompletedStep = s;
    lastAppliedW = o.appliedW;
    if (o.water) {
      ctx.frozenRobin = std::move(o.water->robin);
      lastWater = std::move(o.water);
    }
    lastSol = std::move(o.sol);
    // Re-establish the invariant: prevTShared takes ownership of the field lastSol just
    // received, leaving lastSol.T moved-from until the post-loop restore. Everything after this
    // point in the iteration reads *prevTShared, which is the same storage lastSol.T held.
    prevTShared = cc::freezeField(std::move(lastSol.T));
    // keepPeak becomes an ALIAS of the winning step's field instead of a 204 MB side copy per
    // new peak; it materializes at most once, below, if the ring does not already carry it.
    if (newPeak && spec.frames.keepPeak) peakShared = prevTShared;

    if (perStep) {
      TransientStepScalars sc;
      sc.TmaxK = R.TmaxK.back();
      sc.TbaseAvgK = R.TbaseAvgK.back();
      sc.TjPeakK = tjPeak;
      sc.residual = R.residual.back();
      sc.qInW = qIn;
      sc.chfRatio = R.chfRatio.back();
      if (!perStep(s, N, o.tS, sc)) {
        R.cancelled = true;
        break;
      }
    }
  }
  // UNIFORM RESTORE — the one statement that covers every exit. On the horizon, cancel and
  // pool-failure paths prevTShared holds the field of the step lastSol carries; on the
  // step-failure path lastSol is still the PREVIOUS step's solution and prevTShared holds
  // exactly that step's field (moved out on the previous iteration). Before the loop it holds
  // the seed field, which is what an N == 0 march must finalize on.
  lastSol.T = *prevTShared;

  // --- peak keyframe insertion (reserved slot) -----------------------------------------------
  if (spec.frames.keepPeak && peakStep > 0) {
    bool present = false;
    for (const auto& kf : R.keyframes) present = present || kf.stepIndex == peakStep;
    if (!present) {
      const double tPk = ctx.schedule.timeS[static_cast<std::size_t>(peakStep - 1)];
      TransientKeyframe kf{peakStep, tPk, *peakShared};  // the one materialization
      const auto at = std::lower_bound(
          R.keyframes.begin(), R.keyframes.end(), kf,
          [](const TransientKeyframe& x, const TransientKeyframe& y) {
            return x.stepIndex < y.stepIndex;
          });
      R.keyframes.insert(at, std::move(kf));
    }
  }

  // --- readouts ------------------------------------------------------------------------------
  R.peakTjK = qnan();
  for (std::size_t i = 0; i < tjPeakSeries.size(); ++i) {
    const double v = tjPeakSeries[i];
    if (std::isfinite(v) && (!std::isfinite(R.peakTjK) || v > R.peakTjK)) {
      R.peakTjK = v;
      R.peakTjStepIndex = static_cast<int64_t>(i);
    }
  }
  if (!std::isfinite(R.peakTjK)) R.peakTjStepIndex = peakStep;
  if (spec.junctionLimitK.has_value()) {
    R.timeToLimitS =
        transient_detail::firstCrossing(R.timeS, tjPeakSeries, *spec.junctionLimitK);
    R.timeAboveLimitS =
        transient_detail::timeAbove(R.timeS, tjPeakSeries, *spec.junctionLimitK);
  }
  if (ctx.chfEvaluable)
    R.timeToCHFS = transient_detail::firstCrossing(R.timeS, R.chfRatio, 1.0);
  if (poolDynamic) {
    R.poolBoilOffKg = dp.boilOff;
    R.poolPeakPressurePa = dp.peakP;
    if (std::isfinite(dp.capacity)) {
      R.loopCapacityW = dp.capacity;
      R.poolCapacityExceededDurationS = dp.exceededDurS;
    }
    R.poolCapacityExceededEnterS = dp.exceededEnterS;
    // F-1: the pool energy books, UNCONDITIONAL on every dynamic march (β and γ; on γ the
    // gamma* mirrors below carry the same values, keeping the committed γ dump block frozen).
    R.poolLatentJ = dp.ledLatentJ;
    R.poolSensibleJ = dp.ledPoolSensJ;
    R.poolWallSensibleJ = dp.ledWallSensJ;
    R.poolEnergyDefectJ = dp.ledDefectJ;
    R.poolAbsNetJ = dp.ledAbsNetJ;
    // F-5: slew-clamp activation is disclosed on EVERY dynamic march (it was invisible on β
    // — the identical stabilization residue earned a readout only under γ). Message-only:
    // dumps serialize no warnings, so this is golden-safe.
    if (dp.nSlewClamped > 0) {
      ctx.warnings.push_back(W(
          "TRANSIENT_POOL_SLEW_LIMITED", WarningSeverity::Warning,
          "transient: the |dP| <= 10%/step slew clamp engaged on " +
              std::to_string(dp.nSlewClamped) + " of " + std::to_string(dp.nSteps) +
              " schedule steps — the pool pressure series is rate-limited there (a "
              "deterministic trust region, not physics); read the pool excursion across "
              "those steps as a lower bound."));
    }
    // F-1: threshold badge — when the stabilization defect exceeds 25% of the integrated
    // |Q_net| the pool books are materially open and the march must say so (the review
    // measured ~86-90% of net interval energy never landing in the pool state on the flagship
    // rigs, with no readout and an 'exactly closes' mass row inviting false confidence).
    if (dp.ledAbsNetJ > 0 && std::abs(dp.ledDefectJ) > 0.25 * dp.ledAbsNetJ) {
      ctx.warnings.push_back(W(
          "TRANSIENT_POOL_STABILIZED", WarningSeverity::Warning,
          "transient: the pool energy books do not close on this march — stabilization "
          "defect " + std::to_string(dp.ledDefectJ) + " J against the integrated |Q_net| = " +
              std::to_string(dp.ledAbsNetJ) + " J. A schedule step runs long against the "
              "pool relaxation time, so the semi-implicit update TRACKS the moving "
              "quasi-static equilibrium rather than conservatively integrating the "
              "imbalance: the pool series is quasi-static tracking, not conservative "
              "integration. The mass ledger stays exact as BOOKKEEPING (m = m0 - ∫mdot dt "
              "by construction), not as an energy closure."));
    }
    // E9/γ (D-E9γ-4): γ scalar readouts (present-IFF γ; EXPERIMENTAL).
    if (ctx.gammaOn) {
      R.gammaLatentJ = dp.ledLatentJ;
      R.gammaPoolSensibleJ = dp.ledPoolSensJ;
      R.gammaWallSensibleJ = dp.ledWallSensJ;
      R.gammaDefectJ = dp.ledDefectJ;
      double peakF = 0.0;
      std::optional<double> onset, rewet;
      // F-2 (β+γ review, MAJOR): re-wet is the end of the LAST film episode — the first
      // film-free time after the FINAL film sample (absent while any film persists at the
      // horizon). The shipped first-gap semantics reported a wrong safety number on
      // multi-episode marches (the waterline regime flap makes those the norm on real rigs):
      // the acceptance dump read 17.25 s while film demonstrably persisted to 46.25 s.
      std::optional<std::size_t> lastFilm;
      for (std::size_t i = 0; i < R.gammaFilmAreaFrac.size(); ++i) {
        const double f = R.gammaFilmAreaFrac[i];
        if (f > peakF) peakF = f;
        if (f > 0) {
          if (!onset.has_value()) onset = R.timeS[i];
          lastFilm = i;
        }
      }
      if (lastFilm.has_value() && *lastFilm + 1 < R.gammaFilmAreaFrac.size())
        rewet = R.timeS[*lastFilm + 1];
      R.gammaPeakFilmAreaFrac = peakF;
      R.gammaFilmOnsetS = onset;
      R.gammaRewetS = rewet;
    }
  }

  // --- lastStep finalize at the last completed state ----------------------------------------
  // Powers at the last completed time (rect.power feeds the contact decoration arithmetic).
  cryo::PlateSimInput finalInput = pin;
  const cryo::HeatSourceRect* srcBase = pin.load.sources.data();
  for (std::size_t i = 0; i < ctx.prep.loadTracks.size(); ++i) {
    if (ctx.trackProfile[i] == nullptr) continue;
    const std::size_t idx = static_cast<std::size_t>(ctx.prep.loadTracks[i].rect - srcBase);
    finalInput.load.sources[idx].power = evalProfileLeft(*ctx.trackProfile[i], lastCompletedT);
  }
  std::vector<ContactTrack> finalTracks;
  finalTracks.reserve(ctx.prep.contactTracks.size());
  for (const ContactTrack& ct : ctx.prep.contactTracks) {
    const std::size_t idx = static_cast<std::size_t>(ct.rect - srcBase);
    finalTracks.push_back({&finalInput.load.sources[idx], ct.cells, ct.meshed});
  }
  std::map<const cryo::HeatSourceRect*, double> finalCold;
  if (lastWater) {
    for (const auto& [rect, temp] : lastWater->coldByRect)
      finalCold.emplace(&finalInput.load.sources[static_cast<std::size_t>(rect - srcBase)], temp);
    // Face-placement rows follow load-track order. The placement reports watts applied to
    // the solid, while contact rows below use the scheduled die watts.
    for (std::size_t i = 0, stage = 0; i < ctx.prep.loadPlacements.size(); ++i) {
      const auto* rect = ctx.prep.loadTracks[i].rect;
      auto& placement = ctx.prep.loadPlacements[i];
      placement.appliedPower = rect->tec ? lastWater->depositedStageWatts[stage++]
          : finalInput.load.sources[static_cast<std::size_t>(rect - srcBase)].power;
      placement.fluxDensity = placement.appliedPower / placement.landedArea;
    }
  }
  double appliedFinal = lastAppliedW;
  double droppedFinal = ctx.prep.droppedPower;
  if (lastSol.excludedSolidCells > 0) {
    appliedFinal -= lastSol.excludedPower;
    droppedFinal += lastSol.excludedPower;  // ISOLATED_SOLID already warned once at the seed
  }
  std::vector<SimWarning> finWarnings = ctx.warnings;
  const std::size_t preCount = finWarnings.size();
  cryo::PlateSimResult last = finalizeResult(
      finalInput, grid, lastSol, ctx.frozenRobin, ctx.prep.loadedCellPower, finalTracks,
      appliedFinal, droppedFinal, lastWater ? lastWater->wettedArea : ctx.prep.wettedArea,
      ctx.prep.faceArea, finWarnings, ctx.TfluidRef, lastWater ? &finalCold : nullptr, nullptr,
      // E14 (D-E14-11): present-IFF-placed; empty on every pre-E14 march.
      ctx.prep.loadPlacements.empty() ? nullptr : &ctx.prep.loadPlacements);
  if (lastWater) {
    last.channels = std::move(lastWater->channels);
    if (!lastWater->tecStages.empty()) last.tecStages = std::move(lastWater->tecStages);
    last.provenance = std::move(lastWater->provenance);
  }
  // Mid-transient the STEADY energy-imbalance check is not meaningful (stored energy is the
  // point) — strip only the entries this finalize call appended with that code; the per-step
  // ledger series is the transient truth. lastStep.energyBalance stays as the honest
  // instantaneous steady-style numbers.
  if (last.warnings.size() > preCount) {
    auto it = last.warnings.begin() + static_cast<std::ptrdiff_t>(preCount);
    while (it != last.warnings.end()) {
      if (it->code == "ENERGY_IMBALANCE") it = last.warnings.erase(it);
      else ++it;
    }
  }
  R.warnings = last.warnings;
  R.lastStep = std::move(last);

  // Provenance: native, f64, byte-deterministic, E9 version; one CG audit for the last step.
  cryo::ResultProvenance prov;
  prov.backend = cryo::Backend::Native;
  prov.precisionF64 = true;
  prov.deterministicByte = true;
  prov.engineVersion = lastWater ? E9_WATER_ENGINE_VERSION : E9_ENGINE_VERSION;
  prov.audits = {{cryo::AuditLevel::Cg, static_cast<int>(lastSol.iterations),
                  static_cast<int>(ctx.maxIterations),
                  std::isfinite(lastSol.residual) ? lastSol.residual : 0.0, lastSol.ok}};
  R.provenance = prov;

  R.ok = !failed;
  if (failed && !R.error.has_value()) R.error = "transient march failed";
  (void)lastCompletedStep;
  return R;
}

// --------------------------------------------------------------------------------------------
// remarchFieldAtStep — deterministic scrub re-march (byte-equal by shared solveStep)
// --------------------------------------------------------------------------------------------

namespace {
std::vector<double> remarchFieldAtStepUncaught(const TransientInput& input,
                                               const TransientSpec& spec,
                                               const TransientResult& result, int64_t k,
                                               const std::optional<cryo::SatTable>& table,
                                               cryo::conduction::ConductionBackend* backend,
                                               int threadCount,
                                               const std::function<bool()>& cancelled) {
  if (cancelled && cancelled()) return {};
  if (result.adaptiveRun) return {}; // use replayAdaptivePlateTransient: no uniform-grid surrogate
  if (k < 0 || result.timeS.empty() ||
      k > static_cast<int64_t>(result.timeS.size()) - 1)
    return {};
  // Nearest keyframe at/below k (keyframes are ascending by stepIndex).
  const TransientKeyframe* base =
      transient_detail::nearestKeyframeAtOrBefore(result.keyframes, k);
  if (base == nullptr) return {};
  if (base->stepIndex == k) return base->T;

  std::unique_ptr<cc::ConductionBackend> owned;
  cc::ConductionBackend* be = backend;
  if (be == nullptr) {
    owned = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    be = owned.get();
  }
  // Rebuild the frozen context (prep + seed BC + schedule) — deterministic, so the frozen
  // Robin set is identical to the original march's. Pool rigs re-run their seed and therefore
  // need the SAME `table` the march used (absent ⇒ the prep/seed refuses ⇒ empty).
  MarchContext ctx = buildMarchContext(input, spec, table, be, threadCount, cancelled);
  if (ctx.refused) return {};
  if (k > ctx.schedule.totalSteps) return {};

  // E9/β (D-E9β-8): a DYNAMIC re-march REPLAYS the stored endpoint pool trajectory — it
  // never re-integrates state and never touches the cycle hook. Row b is the synchronized pool
  // state after step b and therefore rebuilds the Robin set consumed by step b+1. Every
  // keyframe, including an off-cadence peak frame, is a valid replay start.
  const bool poolDynamic = spec.pool.posture == PoolPosture::Dynamic;
  transient_detail::PoolGeometry geom;
  if (poolDynamic) {
    const std::size_t nRows = result.timeS.size();
    if (result.poolPressurePa.size() != nRows || result.poolTsatK.size() != nRows ||
        result.poolLevelFraction.size() != nRows || !table.has_value())
      return {};
    // E9/γ (D-E9γ-5): a γ re-march REPLAYS the stored regime records — a result without them
    // (malformed/foreign) refuses with the existing empty shape.
    if (ctx.gammaOn && result.gammaFilmAreaFrac.size() != nRows) return {};
    geom = transient_detail::buildPoolGeometry(input.plate, ctx.prep.grid(),
                                               ctx.prep.addedLayers, *table);
  }
  // E9/γ (D-E9γ-5): replay derives each step's boiling curve from the stored endpoint P
  // through a fresh SatInterp over the same table and reads the stored per-face regime record;
  // transitions are never re-evaluated on a scrub.
  std::optional<SatInterp> gInterp;
  if (poolDynamic && ctx.gammaOn) gInterp.emplace(*table);
  const auto rebuildAt = [&](int64_t b, const std::vector<double>& field) -> bool {
    const std::size_t row = static_cast<std::size_t>(b);
    if (row >= result.poolPressurePa.size()) return false;
    const double P = result.poolPressurePa[row];
    const double level = result.poolLevelFraction[row];
    const double TsatNow = result.poolTsatK[row];
    if (ctx.gammaOn) {
      const cryo::plate::TransientResult::GammaRegimeRecord* rec = nullptr;
      for (const auto& g : result.gammaRegime) {
        if (g.stepIndex == b) {
          rec = &g;
          break;
        }
      }
      if (rec == nullptr || rec->faceRegime.size() != ctx.faceRegime.size()) return false;
      ctx.faceRegime = rec->faceRegime;
      const SatSample sat = gInterp->at(P);
      const GammaBoilingCurve curve = gammaBoilingCurveAt(P, table->Pcrit, geom.molarG, sat);
      double filmFrac = 0.0;
      ctx.frozenRobin = transient_detail::rebuildPoolRobinGamma(
          ctx.prep.grid(), ctx.prep.faces.wetted, geom, level, TsatNow, curve, field,
          ctx.faceRegime, /*evalFlips=*/false, spec.gamma.rewetFraction, filmFrac);
      return true;
    }
    const double cooperK = cooperPoolH(P / table->Pcrit, geom.molarG, 1);
    ctx.frozenRobin = transient_detail::rebuildPoolRobin(ctx.prep.grid(), ctx.prep.faces.wetted,
                                                          geom, level, TsatNow, cooperK, field);
    return true;
  };

  // The same shared chain the march runs: each step's field is handed to the next step by
  // refcount rather than copied into a `prevT` vector, and the step the caller asked for is
  // MOVED straight out of its StepOutcome.
  auto prevTShared = cc::freezeField(std::vector<double>(base->T));
  if (poolDynamic && base->stepIndex > 0) {
    if (!rebuildAt(base->stepIndex, *prevTShared)) return {};
  }
  transient_detail::StepSolver solver(ctx.prep.grid(), ctx.solidMask, ctx.k, ctx.tolerance,
                                      ctx.maxIterations, ctx.rhoCp, be, threadCount);
  solver.setRobin(ctx.frozenRobin);
  for (int64_t s = base->stepIndex + 1; s <= k; ++s) {
    if (cancelled && cancelled()) return {};
    transient_detail::StepOutcome o =
        solver.step(ctx.schedule, ctx.prep, ctx.trackProfile, s, prevTShared,
                    ctx.waterArgs ? &*ctx.waterArgs : nullptr);
    if (!o.sol.ok || (cancelled && cancelled())) return {};
    if (s == k) return std::move(o.sol.T);  // the answer — no chain link needed
    prevTShared = cc::freezeField(std::move(o.sol.T));
    if (poolDynamic) {
      if (!rebuildAt(s, *prevTShared)) return {};
      solver.setRobin(ctx.frozenRobin);  // endpoint state supplies the next step's BC
    }
  }
  return *prevTShared;
}
}  // namespace

std::vector<double> remarchFieldAtStep(const TransientInput& input, const TransientSpec& spec,
                                       const TransientResult& result, int64_t k,
                                       const std::optional<cryo::SatTable>& table,
                                       cryo::conduction::ConductionBackend* backend,
                                       int threadCount, const std::function<bool()>& cancelled) {
  // E19 run window (P8): a SolveCancelled thrown inside the re-march's seed or step solves (a
  // solve monitor installed on `backend`) or, since P9, inside its plate preparation (`cancelled`
  // polled by preparePlate) answers with the empty shape a cancel already gives.
  // The rebuilt context and step solver are locals; the retained result is only read.
  try {
    return remarchFieldAtStepUncaught(input, spec, result, k, table, backend, threadCount,
                                      cancelled);
  } catch (const cryo::conduction::SolveCancelled&) {
    return {};
  }
}

}  // namespace cryo::plate
