// ============================================================================================
// transient.cpp — E9/α NATIVE-ONLY transient plate orchestrator (see cryo/plate/transient.hpp).
//
// Structure:
//   1. PWL primitive + presets + CSV compile (deterministic, locale-independent).
//   2. buildTransientSchedule — the clock-free time grid (D-E9-5).
//   3. MarchContext — everything FROZEN for the march: the shared prep (simulate_prep.hpp,
//      D-E9-8), the profile bindings, the seed steady solve, and the frozen Robin set
//      (D-E9-9: pool/coolant state captured at t = 0 — the steady solver's own BC).
//   4. solveStep — ONE backward-Euler step (shared verbatim by runTransient and
//      remarchFieldAtStep so scrub re-marches are byte-equal by construction).
//   5. runTransient — the march: scalar series, energy ledger, keyframe ring, readouts,
//      cancel; finalizeResult decorates the last completed step.
//
// Determinism: no clocks, no randomness (plate::determinism_guard); every time value is
// t = segStart + i·segDt or an exact node; the result is byte-identical across runs and
// thread counts (the conduction backend's D-N5 guarantee — gated by plate::transient).
// ============================================================================================
#include "cryo/plate/transient.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <utility>

#include "bath.hpp"            // runBath, decorateBathResult (frozen bath seed)
#include "bath_ipa_props.hpp"  // ipaLiquidProps (naturalConvection seed)
#include "bath_sat_table.hpp"  // bathSatTableFor (embedded-table fluids)
#include "cryo/plate/channels/correlations.hpp"  // cooperPoolH, zuberCHF (β pool dynamics)
#include "cryo/plate/channels/satTable.hpp"      // SatInterp / SatSample (β pool state props)
#include "level.hpp"           // FreeVolumeProfile / Zivi / mixtureDensity (β level-from-inventory)
#include "simulate_prep.hpp"   // D-E9-8: shared prep + finalize (pure code motion from simulate.cpp)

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
// Profile binding (label-keyed; the solveFor designation precedent)
// ------------------------------------------------------------------------------------------

/// Per-SOURCE binding: bound[i] = the profile driving pin.load.sources[i], or nullptr (static
/// power). Warnings: TRANSIENT_PROFILE_UNMATCHED per unmatched/ambiguous/duplicate label.
struct Bindings {
  std::vector<const PowerProfile*> bySource;
  std::vector<SimWarning> warnings;
};

Bindings resolveBindings(const TransientInput& input) {
  Bindings b;
  b.bySource.assign(input.plate.load.sources.size(), nullptr);
  for (const SourceProfile& sp : input.profiles) {
    std::vector<std::size_t> matches;
    for (std::size_t i = 0; i < input.plate.load.sources.size(); ++i) {
      const auto& label = input.plate.load.sources[i].label;
      if (label.has_value() && *label == sp.label) matches.push_back(i);
    }
    if (matches.size() != 1) {
      b.warnings.push_back(W("TRANSIENT_PROFILE_UNMATCHED", WarningSeverity::Warning,
                             "transient: profile label \"" + sp.label +
                                 "\" must match exactly one heat source — binding ignored (the "
                                 "source holds its static power)."));
      continue;
    }
    if (b.bySource[matches[0]] != nullptr) {
      b.warnings.push_back(W("TRANSIENT_PROFILE_UNMATCHED", WarningSeverity::Warning,
                             "transient: heat source \"" + sp.label +
                                 "\" is bound to more than one profile — the first binding "
                                 "wins; this one is ignored."));
      continue;
    }
    b.bySource[matches[0]] = &sp.profile;
  }
  return b;
}

/// Validate one bound profile (fail-closed: a malformed profile refuses the whole transient).
bool profileValid(const PowerProfile& p, std::string& why) {
  if (p.breakpoints.empty()) {
    why = "a bound profile has no breakpoints";
    return false;
  }
  double prev = -std::numeric_limits<double>::infinity();
  for (const ProfileBreakpoint& bp : p.breakpoints) {
    if (!std::isfinite(bp.tS) || bp.tS < 0) {
      why = "a bound profile has a non-finite or negative breakpoint time";
      return false;
    }
    if (bp.tS < prev) {
      why = "a bound profile's breakpoint times decrease";
      return false;
    }
    prev = bp.tS;
    if (!std::isfinite(bp.powerW) || bp.powerW < 0) {
      why = "a bound profile has a non-finite or negative breakpoint power";
      return false;
    }
  }
  return true;
}

// ------------------------------------------------------------------------------------------
// March context — everything frozen before step 1
// ------------------------------------------------------------------------------------------

struct MarchContext {
  // Refusal channel: refused ⇒ `refusal` is the error-shaped PlateSimResult (warnings inside)
  // and `error` the message; nothing else is meaningful.
  bool refused{false};
  cryo::PlateSimResult refusal;
  std::string error;

  PreparedPlate prep;
  TransientSchedule schedule;
  Bindings bindings;                 // bySource, 1:1 with pin.load.sources
  std::vector<const PowerProfile*> trackProfile;  // 1:1 with prep.loadTracks
  double rhoCp{0};
  double k{0};
  double tolerance{1e-6};
  int64_t maxIterations{5000};
  bool poolMode{false};
  /// D-E9-9 (α) / D-E9β-5 (β): the Robin set FROZEN FOR THE CURRENT MACRO WINDOW. Frozen
  /// posture: the seed solve's accepted set for the whole march (α verbatim). Dynamic posture:
  /// rebuilt at every macro boundary from (pool state, level, wall field).
  std::vector<cc::RobinFace> frozenRobin;
  std::optional<double> TfluidRef;         ///< Pool modes: Tsat / bath reference for Rjc.
  /// β: the seed flooded solve's charge readouts (chargeInverse rigs) — seeds (m₀, level₀).
  std::optional<cryo::FloodedChargeResult> seedCharge;
  cc::ConductionSolution seedSol;
  double seedAppliedW{0};  ///< Σ per-source seed power (pre excluded-island drop).
  // Frozen-pool CHF diagnostic: chfRatio(t) = peakRobinFlux(t) / qCHF with qCHF derived ONCE
  // from the seed (frozen pool ⇒ frozen qCHF). Evaluable iff the seed reported an evaluable
  // ratio > 0 and a positive seed peak flux.
  bool chfEvaluable{false};
  double qCHF{0};
  // E9/γ (D-E9γ-1/2): EXPERIMENTAL state — engaged IFF spec.gamma.enabled (the schedule
  // validated the flag: dynamic posture required, knobs finite). faceRegime is 1:1 with the
  // prep's wetted-face ordering (0 = NUCLEATE, 1 = POST_CHF); gammaCurve is the CURRENT macro
  // window's boiling curve.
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

/// Per-step loads at time t: bound sources evaluate their profile LEFT-continuously (a step
/// ending exactly on a jump integrates the pre-jump segment); unbound sources hold their
/// static power. Same cells, same order, same perCell expression shape as the steady prep.
void buildLoads(const MarchContext& ctx, double tS, std::vector<cc::NeumannSource>& neumann,
                double& appliedW) {
  neumann.clear();
  appliedW = 0;
  for (std::size_t i = 0; i < ctx.prep.loadTracks.size(); ++i) {
    const LoadTrack& tr = ctx.prep.loadTracks[i];
    const PowerProfile* prof = ctx.trackProfile[i];
    const double p = prof != nullptr ? evalProfileLeft(*prof, tS) : tr.rect->power;
    const double perCell = p / static_cast<double>(tr.cells.size());
    for (int64_t cell : tr.cells) neumann.push_back({cell, perCell});
    appliedW += p;
  }
}

/// ONE backward-Euler step (1-based schedule index s). Shared verbatim by the march and the
/// scrub re-march — byte-equality of remarchFieldAtStep rests on this being the only step path.
struct StepOutcome {
  cc::ConductionSolution sol;
  double appliedW{0};
  double dtS{0};
  double tS{0};
};
StepOutcome solveStep(const MarchContext& ctx, cc::ConductionBackend* be, int threadCount,
                      int64_t s, const std::vector<double>& prevT) {
  StepOutcome o;
  o.tS = ctx.schedule.timeS[static_cast<std::size_t>(s - 1)];
  const double tPrev = s >= 2 ? ctx.schedule.timeS[static_cast<std::size_t>(s - 2)] : 0.0;
  o.dtS = o.tS - tPrev;
  std::vector<cc::NeumannSource> neumann;
  buildLoads(ctx, o.tS, neumann, o.appliedW);
  const VoxelGrid& grid = ctx.prep.grid();
  cc::ConductionProblem prob;
  prob.nx = grid.nx;
  prob.ny = grid.ny;
  prob.nz = grid.nz;
  prob.dx = grid.dx;
  prob.solid = grid.solid;
  prob.k = ctx.k;
  prob.robin = ctx.frozenRobin;
  prob.neumann = std::move(neumann);
  prob.tolerance = ctx.tolerance;
  prob.maxIterations = ctx.maxIterations;
  prob.initialT = prevT;  // warm start from Tⁿ
  prob.rhoCp = ctx.rhoCp;
  prob.dt = o.dtS;
  prob.prevT = prevT;  // the D-E9-3 mass-term Tⁿ
  o.sol = be->solve(prob, threadCount);
  return o;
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
                               cc::ConductionBackend* be, int threadCount) {
  MarchContext ctx;
  const cryo::PlateSimInput& pin = input.plate;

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
  if (pin.channels.has_value()) {
    refuseEmpty(ctx, "TRANSIENT_UNSUPPORTED_MODE",
                "transient: channel modes (E1 two-phase / single-phase / supercritical) are not "
                "supported in α — the per-face channel closure cannot be honestly frozen; "
                "deferred past α.");
    return ctx;
  }
  for (const cryo::HeatSourceRect& rect : pin.load.sources) {
    if (rect.tec.has_value() && tecSpecUsable(*rect.tec)) {
      refuseEmpty(ctx, "TRANSIENT_UNSUPPORTED_MODE",
                  "transient: TEC-bearing sources are not supported in α (TEC-transient nests "
                  "in a per-step re-solve; deferred past α — D-E9-5).");
      return ctx;
    }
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
  ctx.prep = preparePlate(pin, table, noProgress);
  if (ctx.prep.refusal.has_value()) {
    ctx.refusal = std::move(*ctx.prep.refusal);
    ctx.refused = true;
    ctx.error = ctx.refusal.error.value_or("plate prep refused");
    return ctx;
  }
  for (const auto& w : ctx.prep.warnings) ctx.warnings.push_back(w);
  ctx.prep.warnings.clear();
  const VoxelGrid& grid = ctx.prep.grid();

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
  ctx.bindings = resolveBindings(input);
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
  buildLoads(ctx, 0.0, seedNeumann, ctx.seedAppliedW);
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
  if (pin.wettedMode == cryo::WettedMode::FloodedPool) {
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
    prob.solid = grid.solid;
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
                "the Zuber CHF re-derived at each macro-window pool state. With the gamma "
                "film-boiling regime switch armed, a post-CHF face's flux COLLAPSES onto the "
                "transition/film curve, so the ratio can fall back below 1 while the wall "
                "excursion continues — read it beside the gamma film-area series."
              : spec.pool.posture == PoolPosture::Dynamic
              ? "transient: the chfRatio series is a QUASI-STATIC diagnostic — peak Robin flux "
                "against the Zuber CHF re-derived at each macro-window pool state; within a "
                "window the frozen-h flux grows linearly in superheat where real nucleate flux "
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
               const std::vector<double>& T) {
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
  if (ct == nullptr) return maxT;
  if (ct->meshed.has_value()) {
    const double qFlux = powerW / (tr.rect->w * tr.rect->d);
    return maxT + qFlux * ct->meshed->tim1R * 1e-6 +
           (qFlux / ct->meshed->spreadRatio) * ct->meshed->tim2R * 1e-6;
  }
  const double R = *tr.rect->contactResistance;
  return maxT + (powerW / (tr.rect->w * tr.rect->d)) * R * 1e-6;
}

/// First upward crossing of `limit` on a (timeS, value) series — linear interp inside the
/// crossing interval; 0 when the seed already exceeds. nullopt when never crossed.
std::optional<double> firstCrossing(const std::vector<double>& timeS,
                                    const std::vector<double>& v, double limit) {
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (!std::isfinite(v[i])) continue;
    if (v[i] >= limit) {
      if (i == 0) return 0.0;
      const double a = v[i - 1];
      if (!std::isfinite(a) || a >= limit) return timeS[i - 1];  // degenerate: cross at start
      const double f = (limit - a) / (v[i] - a);
      return timeS[i - 1] + f * (timeS[i] - timeS[i - 1]);
    }
  }
  return std::nullopt;
}

/// Piecewise-linear measure of {t : v(t) > limit} over the series span (NaN intervals skipped).
double timeAbove(const std::vector<double>& timeS, const std::vector<double>& v, double limit) {
  double total = 0;
  for (std::size_t i = 1; i < v.size(); ++i) {
    const double a = v[i - 1], b = v[i];
    if (!std::isfinite(a) || !std::isfinite(b)) continue;
    const double dt = timeS[i] - timeS[i - 1];
    if (a >= limit && b >= limit) total += dt;
    else if (a < limit && b > limit) total += dt * (b - limit) / (b - a);
    else if (a > limit && b < limit) total += dt * (a - limit) / (a - b);
  }
  return total;
}

// ------------------------------------------------------------------------------------------
// E9/β pool-dynamics helpers (D-E9β-2/4/5) — pure functions, shared by the march and the
// scrub re-march (which REPLAYS the stored pool trajectory and never integrates state).
// ------------------------------------------------------------------------------------------

/// Static pool geometry for one march: the bbox-minus-solid free-volume profile over the solid
/// z-extent (level.hpp machinery, D-E8γ-2 baseLayers-aware — the flooded.cpp datum rule
/// verbatim), plus the fluid constants the closure needs.
struct PoolGeom {
  FreeVolumeProfile profile;
  int64_t kminSolid{0};
  int64_t kmaxSolid{0};
  double molarG{0};        ///< g/mol — cooperPoolH takes GRAMS PER MOLE (the flooded.cpp trap).
  double floodVaporH{0};   ///< vapor-space Robin h (0 = adiabatic), the existing semantics.
};

PoolGeom buildPoolGeom(const cryo::PlateSimInput& pin, const PreparedPlate& prep,
                       const cryo::SatTable& table) {
  PoolGeom g;
  const VoxelGrid& grid = prep.grid();
  const int64_t nxny = grid.nx * grid.ny;
  const auto layerHasSolid = [&](int64_t k) -> bool {
    for (int64_t c = k * nxny; c < (k + 1) * nxny; ++c)
      if (grid.solid[static_cast<std::size_t>(c)] == 1) return true;
    return false;
  };
  const int64_t baseLayers = prep.addedLayers;  // D-E8γ-2: the level datum is the PLATE's
  g.kminSolid = baseLayers;
  for (int64_t k = baseLayers; k < grid.nz; ++k) {
    if (layerHasSolid(k)) {
      g.kminSolid = k;
      break;
    }
  }
  g.kmaxSolid = grid.nz - 1;
  for (int64_t k = grid.nz - 1; k >= 0; --k) {
    if (layerHasSolid(k)) {
      g.kmaxSolid = k;
      break;
    }
  }
  FreeVolumeGrid fv;
  fv.nx = grid.nx;
  fv.ny = grid.ny;
  fv.dx = grid.dx;
  fv.solid = &grid.solid;
  g.profile = buildFreeVolumeProfile(fv, g.kminSolid, g.kmaxSolid);
  g.molarG = table.molarMass * 1000.0;
  g.floodVaporH =
      (pin.floodVaporH.has_value() && *pin.floodVaporH > 0) ? *pin.floodVaporH : 0.0;
  return g;
}

/// Invert freeVolumeBelow(profile, L)·rhoMix = m for L on [0, 1] — monotone bisection to
/// LEVEL_BISECT_TOL (D-E9β-5). m ≤ 0 ⇒ 0; a full column ⇒ 1.
double levelFromMass(const FreeVolumeProfile& profile, double rhoMix, double m) {
  if (!(m > 0)) return 0.0;
  if (m >= profile.totalFreeVolume * rhoMix) return 1.0;
  double lo = 0.0, hi = 1.0;
  while (hi - lo > LEVEL_BISECT_TOL) {
    const double mid = 0.5 * (lo + hi);
    if (freeVolumeBelow(profile, mid) * rhoMix < m) lo = mid;
    else hi = mid;
  }
  return 0.5 * (lo + hi);
}

/// D-E9β-5: rebuild the flooded Robin set at a macro boundary — the EXACT α Cooper closure
/// evaluated ONCE at the marched wall field (no inner Picard; the march's own BE steps relax
/// the coupling), at the given pool state. Pure function of (P-derived cooperK, level, Tsat,
/// wall field) — the scrub re-march replays it byte-identically from the stored pool series.
std::vector<cc::RobinFace> rebuildPoolRobin(const MarchContext& ctx, const PoolGeom& geom,
                                            double level, double TsatNow, double cooperK,
                                            const std::vector<double>& T) {
  const VoxelGrid& grid = ctx.prep.grid();
  const std::vector<int64_t>& wetted = ctx.prep.faces.wetted;
  std::vector<double> h(wetted.size(), 0.0);
  const double zLevel = floodedZLevel(geom.kminSolid, geom.kmaxSolid, grid.dx, level);
  const std::vector<uint8_t> sub = classifySubmerged(grid.nx, grid.ny, grid.dx, wetted, zLevel);
  for (std::size_t i = 0; i < wetted.size(); ++i) {
    if (sub[i] != 1) continue;  // dried faces fall to the vapor-space BC below (or adiabatic)
    const double v = T[static_cast<std::size_t>(wetted[i])];
    if (!std::isfinite(v)) continue;
    const double dT = v - TsatNow;
    if (dT > 0) {
      // Exact Cooper closure (flooded.cpp verbatim): q = (K·dT)^(1/0.33); h = q/dT.
      const double q = std::pow(cooperK * dT, 1 / 0.33);
      h[i] = q / dT;
    }
    // dT <= 0 ⇒ h stays 0: subcooled face, no Robin entry (the pinned flooded rule).
  }
  FloodedRobinArgs ra;
  ra.nx = grid.nx;
  ra.ny = grid.ny;
  ra.dx = grid.dx;
  ra.wetted = &wetted;
  ra.kminSolid = geom.kminSolid;
  ra.kmaxSolid = geom.kmaxSolid;
  ra.floodLevel = level;
  ra.floodVaporH = geom.floodVaporH;
  ra.Tsat = TsatNow;
  ra.hFace = &h;
  return buildFloodedRobin(ra);
}

/// E9/γ (D-E9γ-2): the γ Robin rebuild — evaluate the per-face regime transitions at this
/// boundary (deadband hysteresis; a non-submerged face resets to NUCLEATE), then build h per
/// branch: NUCLEATE faces byte-VERBATIM the β Cooper expression (a γ march whose faces never
/// leave nucleate is bitwise the β march — gate D-E9γ-8a); POST_CHF faces ride the post-CHF
/// curve. `regime` is IN-OUT and owned by the caller; the scrub re-march passes the STORED
/// record with evalFlips = false (transitions are never re-evaluated on a scrub — D-E9γ-5).
std::vector<cc::RobinFace> rebuildPoolRobinGamma(const MarchContext& ctx, const PoolGeom& geom,
                                                 double level, double TsatNow,
                                                 const GammaBoilingCurve& curve,
                                                 const std::vector<double>& T,
                                                 std::vector<uint8_t>& regime, bool evalFlips,
                                                 double rewetFraction, double& filmFracOut) {
  const VoxelGrid& grid = ctx.prep.grid();
  const std::vector<int64_t>& wetted = ctx.prep.faces.wetted;
  std::vector<double> h(wetted.size(), 0.0);
  const double zLevel = floodedZLevel(geom.kminSolid, geom.kmaxSolid, grid.dx, level);
  const std::vector<uint8_t> sub = classifySubmerged(grid.nx, grid.ny, grid.dx, wetted, zLevel);
  int64_t nSub = 0, nFilm = 0;
  for (std::size_t i = 0; i < wetted.size(); ++i) {
    if (sub[i] != 1) {
      // Dried face: falls to the vapor-space BC below; its regime resets — a re-submerge is a
      // quench from the vapor space (recorded D-E9γ-2).
      if (evalFlips) regime[i] = 0;
      continue;
    }
    nSub++;
    const double v = T[static_cast<std::size_t>(wetted[i])];
    if (!std::isfinite(v)) continue;
    const double dT = v - TsatNow;
    if (evalFlips) {
      if (regime[i] == 0) {
        if (dT >= curve.dTchf) regime[i] = 1;  // the Cooper flux would exceed q_CHF
      } else if (dT <= rewetFraction * curve.dTchf) {
        regime[i] = 0;  // re-wet through the deadband (the Leidenfrost collapse, reduced)
      }
    }
    if (regime[i] == 1) {
      nFilm++;
      if (dT > 0) h[i] = gammaPostChfFlux(curve, dT) / dT;
      // dT <= 0 ⇒ h stays 0 (the pinned subcooled rule).
    } else if (dT > 0) {
      // Exact Cooper closure (flooded.cpp verbatim): q = (K·dT)^(1/0.33); h = q/dT.
      const double q = std::pow(curve.cooperK * dT, 1 / 0.33);
      h[i] = q / dT;
    }
  }
  filmFracOut = nSub > 0 ? static_cast<double>(nFilm) / static_cast<double>(nSub) : 0.0;
  FloodedRobinArgs ra;
  ra.nx = grid.nx;
  ra.ny = grid.ny;
  ra.dx = grid.dx;
  ra.wetted = &wetted;
  ra.kminSolid = geom.kminSolid;
  ra.kmaxSolid = geom.kmaxSolid;
  ra.floodLevel = level;
  ra.floodVaporH = geom.floodVaporH;
  ra.Tsat = TsatNow;
  ra.hFace = &h;
  return buildFloodedRobin(ra);
}

/// Deterministic keyframe plan under the byte budget: seed + final always; forced-node steps
/// (thinned deterministically only when they alone exceed the budget); regular stride frames
/// from the remaining budget (or the explicit keyframeStride, tightened to fit); one slot
/// reserved for the peak-Tj step when keepPeak. DYNAMIC marches (sch.macroBoundary non-empty,
/// D-E9β-8) restrict regular frames to MACRO-BOUNDARY steps — a re-march base must sit at a
/// window start — and keyframeStride then counts BOUNDARIES, not raw steps.
std::vector<uint8_t> planKeyframes(const TransientSchedule& sch, const TransientFramesSpec& fr,
                                   int64_t totalCells) {
  const int64_t N = sch.totalSteps;
  std::vector<uint8_t> keep(static_cast<std::size_t>(N) + 1, 0);
  const int64_t bytesPerFrame = totalCells * 8 + 64;
  const int64_t budget = fr.budgetBytes.value_or(kTransientDefaultFrameBudgetBytes);
  int64_t maxFrames = budget / std::max<int64_t>(bytesPerFrame, 1);
  if (maxFrames < 2) maxFrames = 2;  // physical floor: the seed + the final state
  const int64_t reservePeak = fr.keepPeak ? 1 : 0;
  keep[0] = 1;
  keep[static_cast<std::size_t>(N)] = 1;
  int64_t count = 2;

  std::vector<int64_t> forcedSteps;  // interior forced nodes (the final step is already kept)
  for (int64_t s = 1; s < N; ++s)
    if (sch.forcedNode[static_cast<std::size_t>(s - 1)]) forcedSteps.push_back(s);

  if (count + static_cast<int64_t>(forcedSteps.size()) + reservePeak <= maxFrames) {
    for (int64_t s : forcedSteps) {
      keep[static_cast<std::size_t>(s)] = 1;
      count++;
    }
  } else {
    // Budget cannot hold every breakpoint: thin them deterministically (every ceil-th),
    // seed/final/peak still guaranteed. Recorded α posture: the byte budget outranks the
    // retain-all-breakpoints preference when they conflict.
    const int64_t avail = std::max<int64_t>(maxFrames - count - reservePeak, 0);
    if (avail > 0) {
      const int64_t stride =
          (static_cast<int64_t>(forcedSteps.size()) + avail - 1) / avail;  // ceil
      for (std::size_t j = 0; j < forcedSteps.size(); j += static_cast<std::size_t>(stride)) {
        if (count + reservePeak >= maxFrames) break;
        keep[static_cast<std::size_t>(forcedSteps[j])] = 1;
        count++;
      }
    }
  }
  // Regular stride frames from the leftover budget.
  const int64_t remaining = maxFrames - count - reservePeak;
  if (!sch.macroBoundary.empty()) {
    // DYNAMIC (D-E9β-8): regular frames only on macro boundaries; the stride counts boundaries.
    std::vector<int64_t> cand;
    for (int64_t s = 1; s < N; ++s)
      if (sch.macroBoundary[static_cast<std::size_t>(s - 1)] == 1 &&
          keep[static_cast<std::size_t>(s)] == 0)
        cand.push_back(s);
    const int64_t nCand = static_cast<int64_t>(cand.size());
    int64_t stride = fr.keyframeStride.value_or(0);
    if (stride <= 0 && remaining > 0)
      stride = std::max<int64_t>(1, (nCand + remaining) / (remaining + 1));
    if (stride > 0 && remaining > 0 && nCand > 0) {
      while (stride < nCand && nCand / stride > remaining) stride *= 2;
      int64_t added = 0;
      for (int64_t j = stride - 1; j < nCand && added < remaining; j += stride) {
        keep[static_cast<std::size_t>(cand[static_cast<std::size_t>(j)])] = 1;
        added++;
      }
    }
    return keep;
  }
  int64_t stride = fr.keyframeStride.value_or(0);
  if (stride <= 0 && remaining > 0) stride = std::max<int64_t>(1, (N + remaining) / (remaining + 1));
  if (stride > 0 && remaining > 0) {
    // An explicit stride is tightened (raised) deterministically until it fits the budget.
    while (stride < N && (N - 1) / stride > remaining) stride *= 2;
    int64_t added = 0;
    for (int64_t s = stride; s < N && added < remaining; s += stride) {
      if (keep[static_cast<std::size_t>(s)]) continue;
      keep[static_cast<std::size_t>(s)] = 1;
      added++;
    }
  }
  return keep;
}

}  // namespace

// --------------------------------------------------------------------------------------------
// PWL primitive
// --------------------------------------------------------------------------------------------

double evalProfileLeft(const PowerProfile& p, double tS) {
  const auto& bp = p.breakpoints;
  if (bp.empty()) return 0.0;
  // Largest i with bp[i].tS < t. None ⇒ hold the first value (also covers t == bp[0].tS: the
  // left limit at the profile start is its initial value).
  std::size_t i = bp.size();
  while (i > 0 && !(bp[i - 1].tS < tS)) --i;
  if (i == 0) return bp.front().powerW;
  if (i == bp.size()) return bp.back().powerW;  // beyond the last breakpoint: hold.
  const ProfileBreakpoint& a = bp[i - 1];
  const ProfileBreakpoint& b = bp[i];
  // a.tS < t <= b.tS and (b.tS − a.tS) > 0 by construction. At t == b.tS this yields w = 1 ⇒
  // the FIRST breakpoint at that abscissa — exactly the left limit across a duplicated-t jump.
  const double w = (tS - a.tS) / (b.tS - a.tS);
  return a.powerW + w * (b.powerW - a.powerW);
}

// --------------------------------------------------------------------------------------------
// Presets (compile down to plain PWL)
// --------------------------------------------------------------------------------------------

PowerProfile constantProfile(double powerW) { return PowerProfile{{{0.0, powerW}}}; }

PowerProfile stepProfile(double beforeW, double afterW, double tStepS) {
  return PowerProfile{{{0.0, beforeW}, {tStepS, beforeW}, {tStepS, afterW}}};
}

PowerProfile pl1Pl2Profile(double pl2W, double pl1W, double tauS) {
  // The turbo burst holds PL2 for the τ budget window, then steps down to the sustained PL1.
  return PowerProfile{{{0.0, pl2W}, {tauS, pl2W}, {tauS, pl1W}}};
}

PowerProfile pulseTrainProfile(double lowW, double highW, double periodS, double dutyFraction,
                               double durationS) {
  PowerProfile out;
  if (!(periodS > 0) || !std::isfinite(periodS) || !(durationS > 0) || !std::isfinite(durationS))
    return out;
  const double duty = dutyFraction < 0 ? 0.0 : (dutyFraction > 1 ? 1.0 : dutyFraction);
  // Breakpoint-count guard: an over-long train truncates here; the schedule caps refuse
  // downstream (4 breakpoints per period).
  constexpr int64_t kMaxPeriods = 65536;
  for (int64_t k = 0; k < kMaxPeriods; ++k) {
    const double t0 = static_cast<double>(k) * periodS;  // period start (never summed)
    const double t1 = t0 + duty * periodS;               // falling edge
    if (t0 > durationS) break;
    if (k == 0) {
      out.breakpoints.push_back({0.0, highW});
    } else {
      out.breakpoints.push_back({t0, lowW});   // left value at the rising edge
      out.breakpoints.push_back({t0, highW});  // jump up
    }
    if (t1 >= durationS) break;
    out.breakpoints.push_back({t1, highW});  // left value at the falling edge
    out.breakpoints.push_back({t1, lowW});   // jump down
  }
  return out;
}

// --------------------------------------------------------------------------------------------
// CSV → PWL compile (locale-independent: std::from_chars, '.' decimal point by construction)
// --------------------------------------------------------------------------------------------

namespace {

bool parseDouble(const std::string& tok, double& out) {
  const char* first = tok.data();
  const char* last = tok.data() + tok.size();
  const auto res = std::from_chars(first, last, out);
  return res.ec == std::errc() && res.ptr == last && std::isfinite(out);
}

}  // namespace

CsvProfileOutcome compileCsvProfile(const std::string& csvText, double durationS,
                                    double dtResampleS) {
  CsvProfileOutcome out;
  const auto refuse = [&](const std::string& msg) {
    out.warnings.push_back(W("TRANSIENT_CSV_MALFORMED", WarningSeverity::Critical, msg));
    out.error = msg;
    out.ok = false;
    return out;
  };
  if (!(durationS > 0) || !std::isfinite(durationS) || !(dtResampleS > 0) ||
      !std::isfinite(dtResampleS))
    return refuse("transient CSV: durationS and dtResampleS must be finite and > 0");

  // Parse rows "t,power" (comma / semicolon-free grammar: comma or whitespace delimiters).
  PowerProfile raw;
  bool clampedWarned = false;
  bool sawDataRow = false;
  std::size_t lineNo = 0;
  std::size_t pos = 0;
  bool headerCandidate = true;  // only the FIRST non-empty, non-comment line may be a header
  while (pos <= csvText.size()) {
    std::size_t eol = csvText.find('\n', pos);
    if (eol == std::string::npos) eol = csvText.size();
    std::string line = csvText.substr(pos, eol - pos);
    pos = eol + 1;
    lineNo++;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
      line.pop_back();
    std::size_t begin = 0;
    while (begin < line.size() && (line[begin] == ' ' || line[begin] == '\t')) begin++;
    line = line.substr(begin);
    if (line.empty() || line[0] == '#') {
      if (pos > csvText.size()) break;
      continue;
    }
    // Tokenize on commas/whitespace.
    std::vector<std::string> toks;
    std::string cur;
    for (char ch : line) {
      if (ch == ',' || ch == ' ' || ch == '\t') {
        if (!cur.empty()) toks.push_back(std::move(cur));
        cur.clear();
      } else {
        cur.push_back(ch);
      }
    }
    if (!cur.empty()) toks.push_back(std::move(cur));
    double t = 0, p = 0;
    const bool numeric = toks.size() >= 2 && parseDouble(toks[0], t) && parseDouble(toks[1], p);
    if (!numeric) {
      if (headerCandidate) {
        headerCandidate = false;  // one header row tolerated
        if (pos > csvText.size()) break;
        continue;
      }
      return refuse("transient CSV: line " + std::to_string(lineNo) +
                    " is not a numeric \"t,power\" row");
    }
    headerCandidate = false;
    if (t < 0) return refuse("transient CSV: line " + std::to_string(lineNo) + " has t < 0");
    if (!raw.breakpoints.empty() && t < raw.breakpoints.back().tS)
      return refuse("transient CSV: line " + std::to_string(lineNo) +
                    " decreases in time (rows must be non-decreasing in t)");
    if (p < 0) {
      p = 0;
      if (!clampedWarned) {
        out.warnings.push_back(W("TRANSIENT_CSV_CLAMPED", WarningSeverity::Warning,
                                 "transient CSV: negative power value(s) clamped to 0 W."));
        clampedWarned = true;
      }
    }
    raw.breakpoints.push_back({t, p});
    sawDataRow = true;
    if (pos > csvText.size()) break;
  }
  if (!sawDataRow) return refuse("transient CSV: no numeric data rows found");

  // Deterministic canonical resample onto t_k = k·dtResampleS (+ the exact durationS end).
  // Node times are PRODUCTS, never accumulated; values use the one left-continuous evaluator.
  // Same unguarded-cast class as buildTransientSchedule: durationS and dtResampleS are each
  // validated finite and > 0 above, but their RATIO is not. durationS = 1e300 with
  // dtResampleS = 1e-300 gives +inf, and narrowing that to int64_t is UB — which then feeds
  // `reserve`, so the failure is a throw from deep inside the compiler rather than a refusal.
  const double resampleCount = std::ceil(durationS / dtResampleS);
  if (!std::isfinite(resampleCount) || !(resampleCount >= 1.0) ||
      resampleCount > static_cast<double>(kTransientDefaultMaxSteps))
    return refuse("transient CSV: durationS / dtResampleS resamples to " +
                  std::to_string(resampleCount) + " rows (limit " +
                  std::to_string(kTransientDefaultMaxSteps) + ") — coarsen dtResampleS.");
  const int64_t K = static_cast<int64_t>(resampleCount);
  PowerProfile res;
  res.breakpoints.reserve(static_cast<std::size_t>(K) + 1);
  for (int64_t k = 0; k < K; ++k) {
    const double t = static_cast<double>(k) * dtResampleS;
    if (t >= durationS) break;
    res.breakpoints.push_back({t, evalProfileLeft(raw, t)});
  }
  res.breakpoints.push_back({durationS, evalProfileLeft(raw, durationS)});
  out.profile = std::move(res);
  out.ok = true;
  return out;
}

// --------------------------------------------------------------------------------------------
// Schedule (D-E9-5)
// --------------------------------------------------------------------------------------------

TransientSchedule buildTransientSchedule(const TransientInput& input, const TransientSpec& spec) {
  TransientSchedule s;
  const auto refuse = [&](const char* code, const std::string& msg) {
    s.warnings.push_back(W(code, WarningSeverity::Critical, msg));
    s.error = msg;
    s.ok = false;
    return s;
  };
  if (!(spec.durationS > 0) || !std::isfinite(spec.durationS))
    return refuse("TRANSIENT_BAD_SPEC", "transient: durationS must be finite and > 0");
  if (!(spec.step.dtMaxS > 0) || !std::isfinite(spec.step.dtMaxS))
    return refuse("TRANSIENT_BAD_SPEC", "transient: step.dtMaxS must be finite and > 0");
  const int refine = spec.step.refineAfterBreakpoint.value_or(0);
  if (refine < 0 || refine > 32)
    return refuse("TRANSIENT_BAD_SPEC",
                  "transient: step.refineAfterBreakpoint must be in [0, 32]");
  const int64_t maxSteps = spec.step.maxSteps.value_or(kTransientDefaultMaxSteps);
  if (maxSteps <= 0)
    return refuse("TRANSIENT_BAD_SPEC", "transient: step.maxSteps must be > 0");
  if (spec.maxStepCellProduct.has_value() && *spec.maxStepCellProduct <= 0)
    return refuse("TRANSIENT_BAD_SPEC", "transient: maxStepCellProduct must be > 0");
  // E9/β (D-E9β-3): the macro cadence is part of the schedule contract.
  const bool poolDynamic = spec.pool.posture == PoolPosture::Dynamic;
  const int64_t macroK = spec.pool.macroStepK.value_or(kTransientDefaultMacroStepK);
  if (poolDynamic && macroK < 1)
    return refuse("TRANSIENT_BAD_SPEC", "transient: pool.macroStepK must be >= 1");
  // E9/γ (D-E9γ-1): the EXPERIMENTAL flag is a spec choice with hard validation — refuse,
  // never guess or silently fall back.
  if (spec.gamma.enabled) {
    if (!poolDynamic)
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: gamma (film-boiling regime switch + reduced-order loop "
                    "dynamics) requires pool.posture 'dynamic' — the gamma physics is "
                    "meaningless against a frozen pool (D-E9gamma-1).");
    const auto knobOk = [](double v) { return std::isfinite(v) && v >= 0; };
    if (!knobOk(spec.gamma.tauPulldownS) || !knobOk(spec.gamma.tauCondenserS) ||
        !knobOk(spec.gamma.evapWallJK) || !knobOk(spec.gamma.loopVaporVolM3))
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: gamma knobs (tauPulldownS / tauCondenserS / evapWallJK / "
                    "loopVaporVolM3) must be finite and >= 0");
    if (!(spec.gamma.rewetFraction > 0) || !(spec.gamma.rewetFraction < 1))
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: gamma.rewetFraction must lie strictly inside (0, 1)");
  }

  // Bound profiles only force nodes; binding warnings surface here (the schedule is the
  // validator both entry points share).
  const Bindings b = resolveBindings(input);
  for (const auto& w : b.warnings) s.warnings.push_back(w);
  std::vector<double> nodes;
  for (const PowerProfile* prof : b.bySource) {
    if (prof == nullptr) continue;
    std::string why;
    if (!profileValid(*prof, why)) return refuse("TRANSIENT_BAD_PROFILE", "transient: " + why);
    for (const ProfileBreakpoint& bp : prof->breakpoints)
      if (bp.tS > 0 && bp.tS < spec.durationS) nodes.push_back(bp.tS);
  }
  nodes.push_back(spec.durationS);
  std::sort(nodes.begin(), nodes.end());
  nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());

  // Segments: [0, n0], [n0, n1], … each subdivided into ceil(len/dtMax) EQUAL substeps at
  // t = a + i·segDt (i < n; the segment end is written EXACTLY as b — no accumulation drift),
  // with optional geometric refinement (ldexp — exact powers of two) after each forced node.
  double a = 0.0;
  for (double bEnd : nodes) {
    const double len = bEnd - a;
    if (!(len > 0)) continue;  // exact-duplicate guard (unique() above should prevent this)
    // The substep count must be checked BEFORE the cast, not after: len/dtMaxS can exceed
    // INT64_MAX (narrowing that to int64_t is UB — x86-64 lowers it to cvttsd2si, yielding
    // INT64_MIN) or underflow to +0.0 (n == 0, fully defined IEEE-754). In BOTH cases the emit
    // loop below runs zero times, so this segment contributes no node at all; with the default
    // refineAfterBreakpoint = 0 the refinement loop is skipped too, and both maxSteps refusals
    // live INSIDE those loops. The old code therefore returned ok = true with totalSteps = 0 (or,
    // with interior breakpoints, a schedule that silently stops at the last breakpoint instead of
    // durationS) — contradicting transient.hpp's "Exceeding REFUSES … never a silent truncation",
    // and non-monotonic: just under 2^63 refused loudly while just over reported success.
    const double substeps = std::ceil(len / spec.step.dtMaxS);
    if (!std::isfinite(substeps) || !(substeps >= 1.0))
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: durationS / step.dtMaxS is degenerate (the segment would emit no "
                    "step) — check both values.");
    if (substeps > static_cast<double>(maxSteps))
      return refuse("TRANSIENT_STEP_LIMIT",
                    "transient: the schedule exceeds step.maxSteps (" +
                        std::to_string(maxSteps) +
                        ") — raise maxSteps explicitly or coarsen dtMaxS.");
    const int64_t n = static_cast<int64_t>(substeps);
    const double segDt = len / static_cast<double>(n);
    for (int e = refine; e >= 1; --e) {
      const double t = a + std::ldexp(segDt, -e);
      s.timeS.push_back(t);
      s.forcedNode.push_back(0);
      if (static_cast<int64_t>(s.timeS.size()) > maxSteps)
        return refuse("TRANSIENT_STEP_LIMIT",
                      "transient: the schedule exceeds step.maxSteps (" +
                          std::to_string(maxSteps) +
                          ") — raise maxSteps explicitly or coarsen dtMaxS.");
    }
    for (int64_t i = 1; i <= n; ++i) {
      const double t = i < n ? a + static_cast<double>(i) * segDt : bEnd;
      s.timeS.push_back(t);
      s.forcedNode.push_back(i == n ? 1 : 0);
      if (static_cast<int64_t>(s.timeS.size()) > maxSteps)
        return refuse("TRANSIENT_STEP_LIMIT",
                      "transient: the schedule exceeds step.maxSteps (" +
                          std::to_string(maxSteps) +
                          ") — raise maxSteps explicitly or coarsen dtMaxS.");
    }
    a = bEnd;
  }

  // Belt-and-braces: an empty schedule must never be reported ok. The pre-cast guard above makes
  // this unreachable (durationS > 0 always yields one segment of positive length), but a silent
  // zero-step "success" is the exact failure mode this gate exists to prevent, so assert it here
  // rather than trusting the loop above to stay correct.
  if (s.timeS.empty())
    return refuse("TRANSIENT_BAD_SPEC", "transient: the schedule emitted no steps.");

  // Strict-ascent invariant (review F-2): every emitted node must strictly advance the clock
  // (t[0] > 0, t[i] > t[i-1]). Refinement inserts t = a + ldexp(segDt, -e); when
  // ldexp(segDt, -e) < ulp(a)/2 the sum rounds back to EXACTLY a (reachable at fully default
  // caps: two nearby breakpoints late in a long horizon, e.g. CSV rows at t = 1000 and
  // t = 1000.0001 with refineAfterBreakpoint near 32) — a byte-duplicate node whose step would
  // march with dt = 0 and SILENTLY degrade to a steady solve mid-transient (assemble's mass
  // guard skips the term unless dtStep > 0). Refuse loudly instead of marching wrong physics;
  // this loop also future-proofs every other node-generation edge.
  double prevT = 0.0;
  for (double t : s.timeS) {
    if (!(t > prevT))
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: schedule refinement collapses below time resolution near t = " +
                        std::to_string(prevT) +
                        " s (a node repeats the previous step time exactly, so the step would "
                        "march with dt = 0) — lower step.refineAfterBreakpoint or coarsen "
                        "dtMaxS.");
    prevT = t;
  }

  s.totalSteps = static_cast<int64_t>(s.timeS.size());
  // E9/β (D-E9β-3): macro-window boundaries — every K-th schedule step ∪ forced nodes ∪ the
  // final step. Populated only for the DYNAMIC posture (frozen keeps the α schedule shape).
  if (poolDynamic) {
    s.macroBoundary.assign(s.timeS.size(), 0);
    for (std::size_t i = 0; i < s.timeS.size(); ++i) {
      const int64_t stepIndex = static_cast<int64_t>(i) + 1;  // 1-based schedule step
      if (stepIndex % macroK == 0 || s.forcedNode[i] == 1 ||
          stepIndex == s.totalSteps)
        s.macroBoundary[i] = 1;
    }
  }
  s.ok = true;
  return s;
}

// --------------------------------------------------------------------------------------------
// E9/γ boiling curve (D-E9γ-2) — pure, deterministic. g = 9.81 (the house constant, the
// zuberCHF spelling). Citations (research-grade, EXPERIMENTAL-badged end to end):
//   - Zuber 1959: flat-plate CHF (the existing β anchor, re-derived per window).
//   - Berenson, J. Heat Transfer 83:351 (1961): minimum film-boiling flux q_min and the
//     minimum-film-boiling (Leidenfrost) superheat ΔT_MFB; the film branch is the
//     Bromley/Berenson h ∝ ΔT^(−1/4) scaling ANCHORED at the MFB point (a documented simpler
//     bound: C⁰ at the junction, no vapor-film length scale needed).
//   - Incropera & DeWitt, Fundamentals of Heat and Mass Transfer §10.4: the classical
//     boiling-curve construction (nucleate → CHF → transition → MFB → film).
//   - Witte & Lienhard, Int. J. Heat Mass Transfer 25:771 (1982): transition-boiling
//     hysteresis — the rationale for the re-wet deadband below the CHF-point superheat.
// --------------------------------------------------------------------------------------------

GammaBoilingCurve gammaBoilingCurveAt(double P, double Pcrit, double molarGramsPerMol,
                                      const SatSample& sat) {
  GammaBoilingCurve c;
  constexpr double g = 9.81;
  c.cooperK = cooperPoolH(P / Pcrit, molarGramsPerMol, 1);
  c.qCHF = zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
  c.dTchf = std::pow(c.qCHF, 0.33) / c.cooperK;
  const double drho = sat.rhoF - sat.rhoG;
  const double rhoSum = sat.rhoF + sat.rhoG;
  // Berenson q_min = 0.09·ρg·hfg·[σ·g·(ρf−ρg)/(ρf+ρg)²]^(1/4).
  c.qMin = 0.09 * sat.rhoG * sat.hfg * std::pow(sat.sigma * g * drho / (rhoSum * rhoSum), 0.25);
  // Berenson ΔT_MFB = 0.127·(ρg·hfg/kg)·[g(ρf−ρg)/(ρf+ρg)]^(2/3)·[σ/(g(ρf−ρg))]^(1/2)·
  // [μg/(g(ρf−ρg))]^(1/3) — dimensionally K; every input carried by SatSample.
  const double gd = g * drho;
  const double dTmfb = 0.127 * (sat.rhoG * sat.hfg / sat.kG) *
                       std::pow(gd / rhoSum, 2.0 / 3.0) * std::sqrt(sat.sigma / gd) *
                       std::pow(sat.muG / gd, 1.0 / 3.0);
  // Well-formedness guard (documented): the transition branch needs ΔT_MFB > ΔT_CHF.
  c.dTmfb = dTmfb > 1.05 * c.dTchf ? dTmfb : 1.05 * c.dTchf;
  return c;
}

double gammaPostChfFlux(const GammaBoilingCurve& c, double dT) {
  if (!(dT > 0)) return 0.0;
  if (dT >= c.dTmfb) return c.qMin * std::pow(dT / c.dTmfb, 0.75);  // FILM branch
  if (dT > c.dTchf) {
    // TRANSITION branch: the log-log line (ΔT_CHF, q_CHF) → (ΔT_MFB, q_min).
    const double f =
        (std::log(dT) - std::log(c.dTchf)) / (std::log(c.dTmfb) - std::log(c.dTchf));
    return std::exp(std::log(c.qCHF) + f * (std::log(c.qMin) - std::log(c.qCHF)));
  }
  // Deadband continuation (only reachable inside the re-wet hysteresis band): constant h at
  // the CHF-point value — C⁰ with the transition branch at ΔT_CHF.
  return (c.qCHF / c.dTchf) * dT;
}

// --------------------------------------------------------------------------------------------
// runTransient — the march
// --------------------------------------------------------------------------------------------

TransientResult runTransient(const TransientInput& input, const TransientSpec& spec,
                             const TransientStepCallback& perStep,
                             const std::optional<cryo::SatTable>& table,
                             cryo::conduction::ConductionBackend* backend, int threadCount,
                             const PoolDynamics* poolDyn) {
  TransientResult R;
  R.peakTjK = qnan();

  // Conduction engine: caller-supplied, else a fresh CPU-f64 backend (the simulatePlate rule).
  std::unique_ptr<cc::ConductionBackend> owned;
  cc::ConductionBackend* be = backend;
  if (be == nullptr) {
    owned = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    be = owned.get();
  }

  MarchContext ctx = buildMarchContext(input, spec, table, be, threadCount);
  if (ctx.refused) {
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
                           double qInW, const TransientLedgerStep& ledger) -> double {
    double Tmax = -std::numeric_limits<double>::infinity();
    bool anyFinite = false;
    for (int64_t i = 0; i < totalCells; ++i) {
      const double v = T[static_cast<std::size_t>(i)];
      if (std::isfinite(v)) {
        anyFinite = true;
        if (v > Tmax) Tmax = v;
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
      const double tj = trackTj(tr, it == contactByRect.end() ? nullptr : it->second, p, T);
      if (std::isfinite(tj) && (!std::isfinite(tjPeak) || tj > tjPeak)) tjPeak = tj;
    }
    for (std::size_t j = 0; j < labeledTracks.size(); ++j) {
      const LoadTrack& tr = ctx.prep.loadTracks[labeledTracks[j]];
      const PowerProfile* prof = ctx.trackProfile[labeledTracks[j]];
      const double p = prof != nullptr ? evalProfileLeft(*prof, tS) : tr.rect->power;
      const auto it = contactByRect.find(tr.rect);
      R.TjBySource[j].TjK.push_back(
          trackTj(tr, it == contactByRect.end() ? nullptr : it->second, p, T));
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
    (void)qInW;
    tjPeakSeries.push_back(tjPeak);
    return tjPeak;
  };

  // --- E9/β dynamic pool state (D-E9β-2..6) — engaged IFF posture == Dynamic -----------------
  // The frozen path takes NONE of these branches: no new arithmetic, α byte-identity.
  const bool poolDynamic = spec.pool.posture == PoolPosture::Dynamic;
  struct DynPool {
    PoolGeom geom;
    std::optional<SatInterp> interp;
    double P{0}, m{0}, m0{0}, level{0}, rhoMix{0}, Tsat{0}, cooperK{0};
    double Qpump{0}, mdotLoop{0};
    double lastWindowQpool{0};  ///< lagged pool duty (x_char input; seed = applied power)
    double windowQoutJ{0};      ///< ∫ q_pool dt over the current window, J
    double tWindowStart{0};
    double boilOff{0}, peakP{0};
    bool exceededBadged{false};
    std::optional<double> exceededEnterS;
    double exceededDurS{0};
    double capacity{std::numeric_limits<double>::quiet_NaN()};
    // E9/γ (D-E9γ-3/4): lag states + per-window film fraction — engaged IFF ctx.gammaOn.
    double gQs{0}, gLag1{0}, gLag2{0};
    double gFilmFrac{0};
    // F-1 (β+γ review): the pool energy-conservation ledger + honesty counters, accumulated
    // UNCONDITIONALLY on dynamic marches (write-only accumulators — the march arithmetic
    // never reads them, so β/γ series bytes are untouched; the ledger was γ-gated before,
    // leaving flagship β books ~86-90% open with no readout).
    double ledLatentJ{0}, ledPoolSensJ{0}, ledWallSensJ{0}, ledDefectJ{0}, ledAbsNetJ{0};
    int64_t nWindows{0}, nSlewClamped{0};
  } dp;
  if (poolDynamic) {
    // ctx guarantees a flooded rig (D-E9β-1 refusal) and the prep guard guarantees `table`.
    dp.geom = buildPoolGeom(pin, ctx.prep, *table);
    dp.interp.emplace(*table);
    dp.P = pin.flooded->pressure;
    const SatSample sat0 = dp.interp->at(dp.P);
    dp.Tsat = sat0.Tdew;
    dp.cooperK = cooperPoolH(dp.P / table->Pcrit, dp.geom.molarG, 1);
    if (poolDyn != nullptr && poolDyn->capacityW.has_value()) dp.capacity = *poolDyn->capacityW;
    if (poolDyn != nullptr && poolDyn->cycleEval) {
      const PoolCycleEval ev = poolDyn->cycleEval(dp.P, std::max(0.0, ctx.seedAppliedW));
      if (ev.ok) {
        dp.Qpump = ev.QevapW;
        dp.mdotLoop = ev.mdotKgS;
      }
    } else {
      ctx.warnings.push_back(
          W("TRANSIENT_POOL_NO_CYCLE", WarningSeverity::Info,
            "transient: dynamic pool with no attached cycle — sealed-vessel semantics "
            "(nothing pumps the pool; Q_evap = 0, so any plate heat pressurizes and boils "
            "off the inventory)."));
    }
    // Seed inventory (D-E9β-5): x_char at the seed applied power (the flooded bootstrap rule).
    dp.lastWindowQpool = std::max(0.0, ctx.seedAppliedW);
    const double xChar0 = characteristicQuality(dp.lastWindowQpool, dp.mdotLoop, sat0.hfg);
    dp.rhoMix = mixtureDensity(ziviVoidFraction(xChar0, sat0.rhoG, sat0.rhoF), sat0.rhoF,
                               sat0.rhoG);
    if (ctx.seedCharge.has_value()) {
      dp.m = ctx.seedCharge->liquidMassKg;    // the v0.6 chargeInverse semantics verbatim
      dp.level = ctx.seedCharge->levelFraction;
    } else {
      const double rawLevel = pin.floodLevel.value_or(0.5);
      dp.level = !(rawLevel >= 0) ? 0.0 : (!(rawLevel <= 1) ? 1.0 : rawLevel);
      dp.m = freeVolumeBelow(dp.geom.profile, dp.level) * dp.rhoMix;
    }
    dp.m0 = dp.m;
    dp.peakP = dp.P;
    // β CHF anchor: Zuber at the CURRENT pool state (re-derived per window). At the seed this
    // equals the α frozen anchor by construction (the flooded outcome's own ratio is
    // peak flux / zuberCHF at the same state).
    if (ctx.chfEvaluable) {
      const double qchf0 = zuberCHF(sat0.rhoF, sat0.rhoG, sat0.hfg, sat0.sigma);
      if (std::isfinite(qchf0) && qchf0 > 0) ctx.qCHF = qchf0;
      else ctx.chfEvaluable = false;
    }
    // E9/γ (D-E9γ-3): seed the lag states at the seed quasi-static operating point (τ = 0
    // knobs keep them pinned to it — the exact β limiting case) and the seed boiling curve.
    if (ctx.gammaOn) {
      dp.gQs = dp.Qpump;
      dp.gLag1 = dp.gQs;
      dp.gLag2 = dp.gQs;
      ctx.gammaCurve = gammaBoilingCurveAt(dp.P, table->Pcrit, dp.geom.molarG, sat0);
    }
  }
  const auto pushPoolRow = [&](double qPoolW) {
    R.poolPressurePa.push_back(dp.P);
    R.poolTsatK.push_back(dp.Tsat);
    R.poolLiquidMassKg.push_back(dp.m);
    R.poolLevelFraction.push_back(dp.level);
    R.poolQpoolW.push_back(qPoolW);  // per-step instantaneous plate→pool heat
    R.poolQevapPumpedW.push_back(dp.Qpump);
    // E9/γ (D-E9γ-4): the γ series ride 1:1 beside the pool series (present-IFF γ). On a γ
    // march poolQevapPumpedW above carries the DELIVERED (lagged) duty; the PRE-lag
    // quasi-static evaluation is its own series.
    if (ctx.gammaOn) {
      R.gammaFilmAreaFrac.push_back(dp.gFilmFrac);
      R.gammaQevapQsW.push_back(dp.gQs);
    }
  };
  // D-E9β-4: advance the pool state at a macro boundary (the 2×2 saturated closed-vessel
  // update), then rebuild the BC for the next window. Returns false ⇒ abort (partial, loud).
  const auto advancePool = [&](int64_t s, double tS, const std::vector<double>& field,
                               std::string& err, const char*& code) -> bool {
    const double dTau = tS - dp.tWindowStart;
    if (!(dTau > 0)) return true;  // unreachable under the strict-ascent invariant
    const double Qpool = dp.windowQoutJ / dTau;
    const double Qnet = Qpool - dp.Qpump;
    if (std::isfinite(dp.capacity) && Qpool > dp.capacity) {
      if (!dp.exceededEnterS.has_value()) dp.exceededEnterS = dp.tWindowStart;
      dp.exceededDurS += dTau;
      if (!dp.exceededBadged) {
        dp.exceededBadged = true;
        ctx.warnings.push_back(
            W("TRANSIENT_POOL_RISING", WarningSeverity::Warning,
              "transient: the pool duty exceeds the loop capacity (stage-1 x = " +
                  std::to_string(dp.capacity) +
                  " W) — no equilibrium exists at any pool state, so the pool pressure MUST "
                  "rise while the overload lasts. The transient headroom is physical (that is "
                  "why a spike above steady capacity can hold); see the capacity-exceeded "
                  "window readout."));
      }
    }
    const SatSample sat = dp.interp->at(dp.P);
    const double delta = 1e-4 * dp.P;
    const SatSample satHi = dp.interp->at(dp.P + delta);
    const SatSample satLo = dp.interp->at(dp.P - delta);
    const double dRhoG = (satHi.rhoG - satLo.rhoG) / (2 * delta);
    const double dTsatDp = (satHi.Tdew - satLo.Tdew) / (2 * delta);
    const double Vcol = dp.m / dp.rhoMix;
    double Vvap = std::max(dp.geom.profile.totalFreeVolume - Vcol, 0.0);
    // E9/γ (D-E9γ-3): the lumped loop inventory rides the vapor space as an effective extra
    // saturated-vapor volume, and the evaporator wall mass rides C_eff. Guarded — the β path
    // (γ off) takes no new arithmetic; γ-on zero knobs add bitwise zeros (gate D-E9γ-8a).
    if (ctx.gammaOn) Vvap += spec.gamma.loopVaporVolM3;
    const double Mv = sat.rhoG * Vvap;
    double Ceff = dp.m * sat.cpF + Mv * sat.cpG;
    if (ctx.gammaOn) Ceff += spec.gamma.evapWallJK;
    const double denomB = 1 - sat.rhoG / dp.rhoMix;
    const double D = sat.hfg * Vvap * dRhoG / denomB + Ceff * dTsatDp;
    if (!(denomB > 0) || !std::isfinite(D) || !(D > 0)) {
      code = "TRANSIENT_POOL_RANGE";
      err = "transient: the pool update is ill-conditioned at P = " + std::to_string(dp.P) +
            " Pa (near-critical saturation properties?) — march aborted; the partial series "
            "up to t = " + std::to_string(tS) + " s is returned.";
      return false;
    }
    // D-E9β-4 stabilization (implementation note): the DOMINANT feedback — the plate duty's
    // first-order response to the T_sat move, dQ̄/dP ≈ −G_eff·(dT_sat/dP) with G_eff = Σ h·A
    // over the current Robin set — is treated SEMI-IMPLICITLY (backward over the window):
    //   Ṗ = Q_net / (D + Δτ·G_eff·dT_sat/dP)
    // Unconditionally stabilizing for that mode (the pure-explicit form oscillates and
    // diverges into the fail-closed aborts whenever K·dtMax exceeds the pool's relaxation
    // constant — small stiff pools). Deterministic pure arithmetic; at equilibrium the term
    // is inert (Q_net → 0). A hard slew clamp |ΔP| ≤ 0.1·P per window backs it as a
    // deterministic trust region (engagements are COUNTED and badged
    // TRANSIENT_POOL_SLEW_LIMITED — F-5; zero engagements on all three flagship proof dumps).
    // F-1 honesty note: on stiff windows (Δτ ≫ the pool relaxation time ~D/(G_eff·dT_sat/dP))
    // Dimpl runs ~7-10× D, so the update TRACKS the moving quasi-static equilibrium instead
    // of conservatively integrating the imbalance — the measured energy price is the
    // UNCONDITIONAL defect ledger below, badged TRANSIENT_POOL_STABILIZED past 25% of ∫|Q_net|.
    double Geff = 0;
    for (const cc::RobinFace& f : ctx.frozenRobin) Geff += f.h * ctx.prep.faceArea;
    const double Dimpl = D + dTau * Geff * dTsatDp;
    double Pdot = Qnet / Dimpl;
    dp.nWindows++;
    const double maxStepPa = 0.10 * dp.P;
    if (Pdot * dTau > maxStepPa) {
      Pdot = maxStepPa / dTau;
      dp.nSlewClamped++;  // F-5: activation is disclosed, never silent
    } else if (Pdot * dTau < -maxStepPa) {
      Pdot = -maxStepPa / dTau;
      dp.nSlewClamped++;
    }
    const double mdot = Vvap * dRhoG * Pdot / denomB;
    const double Pnew = dp.P + Pdot * dTau;
    // The mass ledger is exact BY CONSTRUCTION (gate D-E9β-10a): m is maintained as
    // m = m₀ − Σ ṁ·Δτ, so ∫ṁ dt == m₀ − m(t) bitwise, not merely to rounding.
    dp.boilOff += mdot * dTau;
    const double mNew = dp.m0 - dp.boilOff;
    if (!(mNew > 0)) {
      code = "TRANSIENT_POOL_DRYOUT";
      err = "transient: the pool liquid inventory is exhausted at t = " + std::to_string(tS) +
            " s — dry-out / film transition is the γ regime; march aborted, the partial "
            "series is returned.";
      return false;
    }
    if (!(Pnew > table->P.front()) || !(Pnew < table->P.back())) {
      code = "TRANSIENT_POOL_RANGE";
      err = "transient: the pool pressure left the saturation table span at t = " +
            std::to_string(tS) + " s (P = " + std::to_string(Pnew) +
            " Pa) — extrapolated properties are refused; rebuild the march with a wider "
            "table span, or the pool excursion is genuinely outside the β model.";
      return false;
    }
    if (Pnew > dp.peakP) dp.peakP = Pnew;
    // F-1 (β+γ review, MAJOR — was γ-gated): the energy-conservation ledger — reservoir
    // shares per the scheme's own linearized accounting at the ACTUAL Ṗ taken — is computed
    // UNCONDITIONALLY on dynamic marches. The defect is dominated by the semi-implicit
    // DENOMINATOR (Dimpl ≈ 7-10× D on stiff windows), NOT the slew clamp (zero engagements
    // on all three flagship proof dumps): where Δτ runs long against the pool relaxation
    // time the update tracks the moving quasi-static equilibrium instead of conservatively
    // integrating the imbalance. Honesty readout, → 0 at equilibrium; write-only
    // accumulators, no march byte moves. The wall share exists only under γ (the march's
    // C_eff gains evapWallJK only there — the ledger mirrors the march's own closure).
    {
      const double dP = Pnew - dp.P;
      const double wallJK = ctx.gammaOn ? spec.gamma.evapWallJK : 0.0;
      const double dLat = mdot * dTau * sat.hfg;
      const double dSens = (dp.m * sat.cpF + Mv * sat.cpG) * dTsatDp * dP;
      const double dWall = wallJK * dTsatDp * dP;
      dp.ledLatentJ += dLat;
      dp.ledPoolSensJ += dSens;
      dp.ledWallSensJ += dWall;
      dp.ledDefectJ += Qnet * dTau - (dLat + dSens + dWall);
      dp.ledAbsNetJ += std::abs(Qnet) * dTau;
    }
    dp.P = Pnew;
    dp.m = mNew;
    dp.lastWindowQpool = Qpool;
    dp.windowQoutJ = 0;
    dp.tWindowStart = tS;
    if (s < N) {
      const SatSample satNew = dp.interp->at(dp.P);
      dp.Tsat = satNew.Tdew;
      dp.cooperK = cooperPoolH(dp.P / table->Pcrit, dp.geom.molarG, 1);
      if (poolDyn != nullptr && poolDyn->cycleEval) {
        const PoolCycleEval ev =
            poolDyn->cycleEval(dp.P, dp.Qpump > 0 ? dp.Qpump : std::max(0.0, ctx.seedAppliedW));
        const double qs = ev.ok ? ev.QevapW : 0.0;
        dp.mdotLoop = ev.ok ? ev.mdotKgS : 0.0;
        if (ctx.gammaOn) {
          // E9/γ (D-E9γ-3): two cascaded first-order lags between the quasi-static evaluation
          // and the DELIVERED pumped duty (compressor/control pulldown, condenser wall mass) —
          // relaxed over the elapsed window. Zero τ takes the assignment branch, never limit
          // arithmetic (the exact β limiting case, gate D-E9γ-8a).
          dp.gQs = qs;
          dp.gLag1 = spec.gamma.tauPulldownS > 0
                         ? qs + (dp.gLag1 - qs) * std::exp(-dTau / spec.gamma.tauPulldownS)
                         : qs;
          dp.gLag2 = spec.gamma.tauCondenserS > 0
                         ? dp.gLag1 +
                               (dp.gLag2 - dp.gLag1) * std::exp(-dTau / spec.gamma.tauCondenserS)
                         : dp.gLag1;
          dp.Qpump = dp.gLag2;
        } else {
          dp.Qpump = qs;
        }
      }
      const double xChar = characteristicQuality(dp.lastWindowQpool, dp.mdotLoop, satNew.hfg);
      dp.rhoMix = mixtureDensity(ziviVoidFraction(xChar, satNew.rhoG, satNew.rhoF), satNew.rhoF,
                                 satNew.rhoG);
      dp.level = levelFromMass(dp.geom.profile, dp.rhoMix, dp.m);
      if (ctx.gammaOn) {
        // E9/γ (D-E9γ-2/5): re-derive the boiling curve at the new window state, evaluate the
        // per-face regime transitions against the marched wall field, build the window's Robin
        // set per branch, and RECORD the post-flip regime (the re-march replays the record).
        ctx.gammaCurve = gammaBoilingCurveAt(dp.P, table->Pcrit, dp.geom.molarG, satNew);
        double filmFrac = 0.0;
        ctx.frozenRobin =
            rebuildPoolRobinGamma(ctx, dp.geom, dp.level, dp.Tsat, ctx.gammaCurve, field,
                                  ctx.faceRegime, /*evalFlips=*/true, spec.gamma.rewetFraction,
                                  filmFrac);
        dp.gFilmFrac = filmFrac;
        R.gammaRegime.push_back({s, ctx.faceRegime});
      } else {
        ctx.frozenRobin = rebuildPoolRobin(ctx, dp.geom, dp.level, dp.Tsat, dp.cooperK, field);
      }
      if (ctx.chfEvaluable) {
        const double qchf = zuberCHF(satNew.rhoF, satNew.rhoG, satNew.hfg, satNew.sigma);
        if (std::isfinite(qchf) && qchf > 0) ctx.qCHF = qchf;
      }
      ctx.TfluidRef = dp.Tsat;  // the final Rjc decoration reads the pool where it ENDS
    }
    return true;
  };

  // --- seed row (t = 0) ----------------------------------------------------------------------
  const double seedQIn = ctx.seedAppliedW - ctx.seedSol.excludedPower;
  {
    TransientLedgerStep zero{};
    zero.qInW = seedQIn;
    const double tj0 = pushRow(0.0, ctx.seedSol.T, ctx.seedSol.residual, seedQIn, zero);
    R.peakTjK = tj0;
    R.peakTjStepIndex = 0;
    if (poolDynamic) {
      double seedQPool = 0;
      for (const cc::RobinFace& f : ctx.frozenRobin) {
        const double v = ctx.seedSol.T[static_cast<std::size_t>(f.cell)];
        if (std::isfinite(v)) seedQPool += f.h * ctx.prep.faceArea * (v - f.Tf);
      }
      pushPoolRow(seedQPool);
    }
  }
  double peakTrack = std::isfinite(R.peakTjK) ? R.peakTjK : qnan();
  double peakTmaxFallback = R.TmaxK[0];
  int64_t peakStep = 0;
  std::vector<double> peakField = ctx.seedSol.T;  // the keepPeak side buffer

  // --- keyframe plan + ring ------------------------------------------------------------------
  const std::vector<uint8_t> keep = planKeyframes(ctx.schedule, spec.frames, totalCells);
  R.keyframes.push_back({0, 0.0, ctx.seedSol.T});

  // --- the march -----------------------------------------------------------------------------
  std::vector<double> prevT = ctx.seedSol.T;
  double lastCompletedT = 0.0;
  int64_t lastCompletedStep = 0;
  double lastAppliedW = ctx.seedAppliedW;
  cc::ConductionSolution lastSol = ctx.seedSol;  // the finalize target
  bool failed = false;

  for (int64_t s = 1; s <= N; ++s) {
    StepOutcome o = solveStep(ctx, be, threadCount, s, prevT);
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
    double qOut = 0;
    for (const cc::RobinFace& f : ctx.frozenRobin) {
      const double v = o.sol.T[static_cast<std::size_t>(f.cell)];
      if (std::isfinite(v)) qOut += f.h * ctx.prep.faceArea * (v - f.Tf);
    }
    led.qOutW = qOut;
    double dStored = 0;
    for (int64_t i = 0; i < totalCells; ++i) {
      const double tn = prevT[static_cast<std::size_t>(i)];
      const double tn1 = o.sol.T[static_cast<std::size_t>(i)];
      if (std::isfinite(tn) && std::isfinite(tn1)) dStored += ctx.rhoCp * cellVol * (tn1 - tn);
    }
    led.dStoredJ = dStored;
    const double qInJ = qIn * o.dtS;
    const double qOutJ = qOut * o.dtS;
    const double den = std::max(
        std::max(std::abs(qInJ), std::abs(qOutJ)), std::max(std::abs(dStored), 1e-9));
    led.relError = std::abs(qInJ - qOutJ - dStored) / den;

    const double tjPeak = pushRow(o.tS, o.sol.T, o.sol.residual, qIn, led);
    if (poolDynamic) {
      pushPoolRow(qOut);  // row s carries the state of the window CONTAINING step s
      dp.windowQoutJ += qOut * o.dtS;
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
    if (newPeak) {
      peakStep = s;
      if (spec.frames.keepPeak) peakField = o.sol.T;
    }

    if (keep[static_cast<std::size_t>(s)]) R.keyframes.push_back({s, o.tS, o.sol.T});

    lastCompletedT = o.tS;
    lastCompletedStep = s;
    lastAppliedW = o.appliedW;
    lastSol = std::move(o.sol);

    // E9/β: pool state advances at macro boundaries (D-E9β-3/4), AFTER the step's row is
    // recorded (rows carry window-start states) and BEFORE the cancel poll (a cancelled march
    // still closes its last window's ledger).
    if (poolDynamic && ctx.schedule.macroBoundary[static_cast<std::size_t>(s - 1)] == 1) {
      std::string perr;
      const char* pcode = "TRANSIENT_POOL_RANGE";
      if (!advancePool(s, o.tS, lastSol.T, perr, pcode)) {
        ctx.warnings.push_back(W(pcode, WarningSeverity::Critical, perr));
        R.error = perr;
        failed = true;
        break;
      }
    }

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
        prevT = lastSol.T;  // keep buffers coherent (unused after the break)
        break;
      }
    }
    prevT = lastSol.T;
  }

  // --- peak keyframe insertion (reserved slot) -----------------------------------------------
  if (spec.frames.keepPeak && peakStep > 0) {
    bool present = false;
    for (const auto& kf : R.keyframes) present = present || kf.stepIndex == peakStep;
    if (!present) {
      const double tPk = ctx.schedule.timeS[static_cast<std::size_t>(peakStep - 1)];
      TransientKeyframe kf{peakStep, tPk, std::move(peakField)};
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
    R.timeToLimitS = firstCrossing(R.timeS, tjPeakSeries, *spec.junctionLimitK);
    R.timeAboveLimitS = timeAbove(R.timeS, tjPeakSeries, *spec.junctionLimitK);
  }
  if (ctx.chfEvaluable) R.timeToCHFS = firstCrossing(R.timeS, R.chfRatio, 1.0);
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
          "transient: the |dP| <= 10%/window slew clamp engaged on " +
              std::to_string(dp.nSlewClamped) + " of " + std::to_string(dp.nWindows) +
              " macro windows — the pool pressure series is rate-limited there (a "
              "deterministic trust region, not physics); read the pool excursion across "
              "those windows as a lower bound."));
    }
    // F-1: threshold badge — when the stabilization defect exceeds 25% of the integrated
    // |Q_net| the pool books are materially open and the march must say so (the review
    // measured ~86-90% of net window energy never landing in the pool state on the flagship
    // rigs, with no readout and an 'exactly closes' mass row inviting false confidence).
    if (dp.ledAbsNetJ > 0 && std::abs(dp.ledDefectJ) > 0.25 * dp.ledAbsNetJ) {
      ctx.warnings.push_back(W(
          "TRANSIENT_POOL_STABILIZED", WarningSeverity::Warning,
          "transient: the pool energy books do not close on this march — stabilization "
          "defect " + std::to_string(dp.ledDefectJ) + " J against the integrated |Q_net| = " +
              std::to_string(dp.ledAbsNetJ) + " J. The macro window runs long against the "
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
      appliedFinal, droppedFinal, ctx.prep.wettedArea, ctx.prep.faceArea, finWarnings,
      ctx.TfluidRef, nullptr);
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
  prov.engineVersion = E9_ENGINE_VERSION;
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

std::vector<double> remarchFieldAtStep(const TransientInput& input, const TransientSpec& spec,
                                       const TransientResult& result, int64_t k,
                                       const std::optional<cryo::SatTable>& table,
                                       cryo::conduction::ConductionBackend* backend,
                                       int threadCount) {
  if (k < 0 || result.timeS.empty() ||
      k > static_cast<int64_t>(result.timeS.size()) - 1)
    return {};
  // Nearest keyframe at/below k (keyframes are ascending by stepIndex).
  const TransientKeyframe* base = nullptr;
  for (const TransientKeyframe& kf : result.keyframes) {
    if (kf.stepIndex <= k && (base == nullptr || kf.stepIndex > base->stepIndex)) base = &kf;
  }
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
  MarchContext ctx = buildMarchContext(input, spec, table, be, threadCount);
  if (ctx.refused) return {};
  if (k > ctx.schedule.totalSteps) return {};

  // E9/β (D-E9β-8): a DYNAMIC re-march REPLAYS the stored pool trajectory — it never
  // re-integrates state and never touches the cycle hook. The BC for the window starting at
  // boundary b reads the series row b+1 (the first step OF that window, which stores the
  // post-update state), and the base frame must sit at a window start (seed or macro
  // boundary) so every window is replayed whole.
  const bool poolDynamic = spec.pool.posture == PoolPosture::Dynamic;
  PoolGeom geom;
  if (poolDynamic) {
    const std::size_t nRows = result.timeS.size();
    if (result.poolPressurePa.size() != nRows || result.poolTsatK.size() != nRows ||
        result.poolLevelFraction.size() != nRows || !table.has_value())
      return {};
    // E9/γ (D-E9γ-5): a γ re-march REPLAYS the stored regime records — a result without them
    // (malformed/foreign) refuses with the existing empty shape.
    if (ctx.gammaOn && result.gammaFilmAreaFrac.size() != nRows) return {};
    geom = buildPoolGeom(input.plate, ctx.prep, *table);
    const auto isBoundary = [&](int64_t s) {
      return s > 0 && s <= ctx.schedule.totalSteps &&
             ctx.schedule.macroBoundary[static_cast<std::size_t>(s - 1)] == 1;
    };
    if (base->stepIndex != 0 && !isBoundary(base->stepIndex)) {
      // The nearest keyframe is off-boundary (the peak frame): fall back to the nearest
      // WINDOW-START frame at/below k.
      const TransientKeyframe* alt = nullptr;
      for (const TransientKeyframe& kf : result.keyframes) {
        if (kf.stepIndex > k) continue;
        if (kf.stepIndex != 0 && !isBoundary(kf.stepIndex)) continue;
        if (alt == nullptr || kf.stepIndex > alt->stepIndex) alt = &kf;
      }
      if (alt == nullptr) return {};
      base = alt;
    }
  }
  // E9/γ (D-E9γ-5): the γ replay derives each window's boiling curve from the STORED window P
  // through a fresh SatInterp over the SAME table (deterministic — identical to the march's),
  // and reads the STORED per-face regime record at the boundary (transitions are never
  // re-evaluated on a scrub). Built once, outside the per-boundary lambda.
  std::optional<SatInterp> gInterp;
  if (poolDynamic && ctx.gammaOn) gInterp.emplace(*table);
  const auto rebuildAt = [&](int64_t b, const std::vector<double>& field) -> bool {
    const std::size_t row = static_cast<std::size_t>(b) + 1;
    if (row >= result.poolPressurePa.size()) return true;  // no further window to march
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
      ctx.frozenRobin =
          rebuildPoolRobinGamma(ctx, geom, level, TsatNow, curve, field, ctx.faceRegime,
                                /*evalFlips=*/false, spec.gamma.rewetFraction, filmFrac);
      return true;
    }
    const double cooperK = cooperPoolH(P / table->Pcrit, geom.molarG, 1);
    ctx.frozenRobin = rebuildPoolRobin(ctx, geom, level, TsatNow, cooperK, field);
    return true;
  };

  std::vector<double> prevT = base->T;
  if (poolDynamic && base->stepIndex > 0) {
    if (!rebuildAt(base->stepIndex, prevT)) return {};
  }
  for (int64_t s = base->stepIndex + 1; s <= k; ++s) {
    StepOutcome o = solveStep(ctx, be, threadCount, s, prevT);
    if (!o.sol.ok) return {};
    prevT = std::move(o.sol.T);
    if (poolDynamic && s < k &&
        ctx.schedule.macroBoundary[static_cast<std::size_t>(s - 1)] == 1) {
      if (!rebuildAt(s, prevT)) return {};
    }
  }
  return prevT;
}

}  // namespace cryo::plate
