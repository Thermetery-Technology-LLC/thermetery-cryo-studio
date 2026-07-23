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
  std::vector<cc::RobinFace> frozenRobin;  ///< D-E9-9: the seed solve's accepted Robin set.
  std::optional<double> TfluidRef;         ///< Pool modes: Tsat / bath reference for Rjc.
  cc::ConductionSolution seedSol;
  double seedAppliedW{0};  ///< Σ per-source seed power (pre excluded-island drop).
  // Frozen-pool CHF diagnostic: chfRatio(t) = peakRobinFlux(t) / qCHF with qCHF derived ONCE
  // from the seed (frozen pool ⇒ frozen qCHF). Evaluable iff the seed reported an evaluable
  // ratio > 0 and a positive seed peak flux.
  bool chfEvaluable{false};
  double qCHF{0};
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

  // --- frozen-pool CHF diagnostic (α approximation, flagged honestly) -----------------------
  if (ctx.poolMode && seedChfEvaluable && seedChfRatio > 0) {
    const double peak0 = peakRobinFlux(ctx, ctx.seedSol.T);
    if (std::isfinite(peak0) && peak0 > 0) {
      ctx.qCHF = peak0 / seedChfRatio;
      ctx.chfEvaluable = true;
      ctx.warnings.push_back(W(
          "TRANSIENT_CHF_APPROX", WarningSeverity::Info,
          "transient: the chfRatio series is a FROZEN-POOL diagnostic — peak frozen-Robin flux "
          "against the t = 0 critical heat flux; it tracks the marching wall superheat but not "
          "pool-state evolution (dynamic pool is the β stage)."));
    }
  }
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

/// Deterministic keyframe plan under the byte budget: seed + final always; forced-node steps
/// (thinned deterministically only when they alone exceed the budget); regular stride frames
/// from the remaining budget (or the explicit keyframeStride, tightened to fit); one slot
/// reserved for the peak-Tj step when keepPeak.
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
  int64_t stride = fr.keyframeStride.value_or(0);
  const int64_t remaining = maxFrames - count - reservePeak;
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
  const int64_t K = static_cast<int64_t>(std::ceil(durationS / dtResampleS));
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
    const int64_t n = static_cast<int64_t>(std::ceil(len / spec.step.dtMaxS));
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
  s.ok = true;
  return s;
}

// --------------------------------------------------------------------------------------------
// runTransient — the march
// --------------------------------------------------------------------------------------------

TransientResult runTransient(const TransientInput& input, const TransientSpec& spec,
                             const TransientStepCallback& perStep,
                             const std::optional<cryo::SatTable>& table,
                             cryo::conduction::ConductionBackend* backend, int threadCount) {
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

  // --- seed row (t = 0) ----------------------------------------------------------------------
  const double seedQIn = ctx.seedAppliedW - ctx.seedSol.excludedPower;
  {
    TransientLedgerStep zero{};
    zero.qInW = seedQIn;
    const double tj0 = pushRow(0.0, ctx.seedSol.T, ctx.seedSol.residual, seedQIn, zero);
    R.peakTjK = tj0;
    R.peakTjStepIndex = 0;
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

  std::vector<double> prevT = base->T;
  for (int64_t s = base->stepIndex + 1; s <= k; ++s) {
    StepOutcome o = solveStep(ctx, be, threadCount, s, prevT);
    if (!o.sol.ok) return {};
    prevT = std::move(o.sol.T);
  }
  return prevT;
}

}  // namespace cryo::plate
