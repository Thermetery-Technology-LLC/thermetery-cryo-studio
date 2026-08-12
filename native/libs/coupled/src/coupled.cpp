// ============================================================================================
// coupled.cpp — 1:1 transliteration of src/engine/coupled/index.ts (runCoupledPlateSim). Same
// arithmetic expressions, same control flow, same feasibility policy (single-sourced from
// cryo/plate/solve_for.hpp). Warning CODES carried verbatim (the cross-engine gate); message text
// is report-only. See coupled.hpp.
//
// v0.6 (D-V6-1..4): the TWO-STAGE redesign replaces the zero-anchored bisection. Stage 1 (cycle-only)
// finds the loop capacity ceiling x + the turndown floor, seeded from Q_ref and bracketed UPWARD on
// the boolean cycleFeasible predicate (never from 0 — the predicate is non-monotone below the floor).
// Stage 2 (plate) finds the junction/burnout bound anchored at x. The zero probe, the
// plateDegenerate-at-zero bail, and the D-V5.1 turndown/seed-pool special-casing inside evaluate() are
// DELETED. solveFor absent ⇒ the D-V6-3 coupled-forward run (refuse if the loop cannot absorb the
// load, else the floated-pool solve + the merged cycle envelope warnings).
// ============================================================================================
#include "cryo/coupled/coupled.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "coupled_internal.hpp"       // E9/β: the mirrored internals, factored (pure code motion)
#include "cryo/cycle/cycle.hpp"       // solveSystem
#include "props_cache.hpp"            // makeCachedProps (libs/props/src — internal header)
#include "cryo/plate/simulate.hpp"    // simulatePlate (forward E4 solve when solveFor is nullopt)
#include "cryo/plate/solve_for.hpp"   // measureJunction / measureBurnout / withDesignatedPower (D-V5-1)

namespace cryo::coupled {

namespace cc = cryo::conduction;

namespace {

// --- coupled feasibility policy (D-V5-3), mirror of index.ts — the bodies moved VERBATIM to
// coupled_internal.hpp (E9/β pure code motion; the coupled goldens are the byte proof) ------------
using detail::kColdLoopIndex;
using detail::kSatTableLoFactor;
using detail::kSatTableHiFactor;
using detail::kSatTableKnots;
using detail::kStage1AbsW;
using detail::hasCode;
using detail::anyPcPinned;
using detail::cycleFeasible;
using detail::withImposedLoad;
using detail::ReferenceCtx;
using detail::resolveReference;
using detail::LoopCap;
using detail::loopCapacity;
using detail::turndownFloorOf;

cryo::SimWarning W(const char* code, cryo::WarningSeverity sev, std::string msg) {
  return {code, sev, std::move(msg)};
}

// D-V6-3: the curated cycle-envelope warnings merged into a coupled-forward plate result (codes only —
// the cross-engine gate is code-only, message text carried verbatim).
bool isCuratedCycleWarning(const std::string& code) {
  return code == "SUBATMOSPHERIC_EVAP" || code == "NEAR_CRITICAL_COND" || code == "CASCADE_DT_INVERTED" ||
         code == "HIGH_DISCHARGE_TEMP" || code == "HIGH_PRESSURE_RATIO" ||
         code == "COMPRESSOR_TURNDOWN_CLAMPED" || code == "LOOP_DEEP_VACUUM";
}

void mergeCuratedCycleWarnings(std::vector<cryo::SimWarning>& target, const cryo::SystemResult& cyc) {
  for (const cryo::SimWarning& w : cyc.warnings)
    if (isCuratedCycleWarning(w.code)) target.push_back(w);
}

// D-V5-4: stamp the coupled engine version (present-IFF-coupled). Mirror of stampCoupledProvenance
// (index.ts). ALWAYS set on the two-stage solve-for paths + the coupled-forward feasible path + the
// forward refusal; the bad-source forward path returns UNSTAMPED (harmless, mirror of index.ts).
void stampCoupledProvenance(cryo::PlateSimResult& result) {
  if (!result.provenance.has_value()) {
    cryo::ResultProvenance prov;
    prov.backend = cryo::Backend::Native;
    prov.precisionF64 = true;
    prov.deterministicByte = true;
    prov.engineVersion = cryo::COUPLED_ENGINE_VERSION;
    result.provenance = prov;
  }
  result.provenance->coupledEngineVersion = cryo::COUPLED_ENGINE_VERSION;
}

// Map a solved cold loop to a flooded pool spec — EXACTLY selectEffectiveFloodedSpec fromCycle.
cryo::FloodedPoolSpec floodedFromLoop(const cryo::LoopResult& loop,
                                      const std::optional<double>& commandedChargeKg) {
  cryo::FloodedPoolSpec flooded;
  flooded.refrigerant = loop.refrigerant;
  flooded.pressure = loop.Pe;
  if (commandedChargeKg.has_value() && *commandedChargeKg > 0 && loop.charge.has_value()) {
    double externalInventoryKg = 0;
    for (const cryo::ChargeItem& item : loop.charge->items)
      if (item.segment != cryo::ChargeSegment::Evaporator) externalInventoryKg += item.mass;
    cryo::FloodedChargeInverse ci;
    ci.commandedKg = *commandedChargeKg;
    ci.externalInventoryKg = externalInventoryKg;
    ci.mdotTotal = loop.massFlow;
    flooded.chargeInverse = ci;
  }
  return flooded;
}

// Build the SatTable for a flooded spec — [0.4·Pe, 1.6·Pe], 128, 'eos' (prepareFloodedRun). nullopt
// when the table is unusable (empty).
std::optional<cryo::SatTable> tableFor(cryo::PropsAPI& props, const cryo::FloodedPoolSpec& flooded) {
  std::vector<cryo::SimWarning> tw;
  cryo::SatTable table =
      cryo::buildSatTable(props, flooded.refrigerant, kSatTableLoFactor * flooded.pressure,
                          kSatTableHiFactor * flooded.pressure, kSatTableKnots, tw,
                          cryo::SatTableColumns::Eos);
  if (table.P.empty()) return std::nullopt;
  return table;
}

// The reference (seed) pool used by the decoration fallbacks (bad-source / stale-seed forward solves).
// Prefer the caller-supplied input.flooded; else reconstruct by solving the cycle once at Q_ref.
// Lazily resolved ONCE. (v0.6: the two-stage search never probes below the turndown floor, so the
// turndown-region seed-pool usage is retired — this survives only for the decoration fallbacks.)
struct SeedPoolCache {
  const cryo::PlateSimInput& input;
  const cryo::SystemSpec& cycleSpec;
  std::optional<double> commandedChargeKg;
  cryo::PropsAPI& props;
  double Qref;
  std::optional<cryo::SystemResult> referenceSolve;  // the as-given thermal reference solve (MAJOR-1)
  bool resolved{false};
  std::optional<cryo::FloodedPoolSpec> flooded{};
  std::optional<cryo::SatTable> table{};
  double poolTemp{std::numeric_limits<double>::quiet_NaN()};  // dew T at Pe (loop-readout convention)

  void resolve() {
    if (resolved) return;
    resolved = true;
    flooded = input.flooded;
    if (!flooded.has_value()) {
      std::optional<cryo::SystemResult> refLocal;
      const cryo::SystemResult* ref = nullptr;
      if (referenceSolve.has_value()) {
        ref = &*referenceSolve;
      } else if (Qref > 0) {
        refLocal = cryo::cycle::solveSystem(withImposedLoad(cycleSpec, Qref), props);
        ref = &*refLocal;
      }
      if (ref != nullptr && kColdLoopIndex < ref->loops.size() &&
          std::isfinite(ref->loops[kColdLoopIndex].Pe)) {
        flooded = floodedFromLoop(ref->loops[kColdLoopIndex], commandedChargeKg);
        poolTemp = ref->loops[kColdLoopIndex].Te;  // dew temperature at Pe
      }
    }
    if (flooded.has_value() && std::isfinite(flooded->pressure)) {
      table = tableFor(props, *flooded);
      if (!std::isfinite(poolTemp)) {
        try {
          poolTemp = props.TdewAtP(flooded->refrigerant, flooded->pressure);
        } catch (...) {
          poolTemp = std::numeric_limits<double>::quiet_NaN();
        }
      }
    }
  }
};

enum class PoolSource { Loop, Seed };

struct ForwardOut {
  cryo::PlateSimResult result;
  cryo::SystemResult cyc;
  PoolSource poolSource{PoolSource::Loop};
};

// One forward solve at an imposed cold-loop load (mirror of forwardAt in index.ts).
ForwardOut forwardAt(const cryo::PlateSimInput& input, const cryo::SystemSpec& cycleSpec,
                     const std::optional<double>& commandedChargeKg, cryo::PropsAPI& props,
                     cc::ConductionBackend* backend, double Qtotal, double Qref, SeedPoolCache& seed,
                     const ProgressFn& onProgress, std::optional<std::size_t> index,
                     std::optional<double> Qdes) {
  const cryo::SystemResult cyc = cryo::cycle::solveSystem(withImposedLoad(cycleSpec, Qtotal), props);
  const bool hasCold = kColdLoopIndex < cyc.loops.size();
  std::optional<cryo::FloodedPoolSpec> flooded;
  std::optional<cryo::SatTable> tableOpt;
  PoolSource poolSource;
  if (hasCold && (cycleFeasible(cyc, props) || Qtotal >= Qref)) {
    const cryo::FloodedPoolSpec spec = floodedFromLoop(cyc.loops[kColdLoopIndex], commandedChargeKg);
    flooded = spec;
    tableOpt = tableFor(props, spec);
    poolSource = PoolSource::Loop;
  } else {
    seed.resolve();
    flooded = seed.flooded;
    tableOpt = seed.table;
    poolSource = PoolSource::Seed;
  }
  cryo::PlateSimInput cand = (index.has_value() && Qdes.has_value())
                                 ? cryo::plate::withDesignatedPower(input, *index, *Qdes)
                                 : input;
  cand.flooded = flooded;
  cand.solveFor = std::nullopt;
  cryo::PlateSimResult result = cryo::plate::simulatePlate(cand, tableOpt, backend, onProgress);
  return {std::move(result), cyc, poolSource};
}

// Attach the loop readout (mirror of attachLoopReadout, index.ts).
void attachLoopReadout(cryo::SolveForResult& sfr, const cryo::SystemResult& cyc, PoolSource poolSource,
                       SeedPoolCache& seed) {
  if (poolSource == PoolSource::Loop && kColdLoopIndex < cyc.loops.size()) {
    const cryo::LoopResult& cold = cyc.loops[kColdLoopIndex];
    if (std::isfinite(cold.Pe) && std::isfinite(cold.Te) && std::isfinite(cyc.residual)) {
      cryo::SolveForLoopReadout lr;
      lr.poolPressure = cold.Pe;
      lr.poolTemp = cold.Te;
      lr.cycleResidual = cyc.residual;
      lr.cycleConverged = cyc.ok;
      sfr.loop = lr;
    }
  } else if (poolSource == PoolSource::Seed) {
    seed.resolve();
    if (seed.flooded.has_value() && std::isfinite(seed.flooded->pressure) &&
        std::isfinite(seed.poolTemp) && std::isfinite(cyc.residual)) {
      cryo::SolveForLoopReadout lr;
      lr.poolPressure = seed.flooded->pressure;
      lr.poolTemp = seed.poolTemp;
      lr.cycleResidual = cyc.residual;
      lr.cycleConverged = false;
      sfr.loop = lr;
    }
  }
}

// A bare failed forward result (D-V6-3 refusal) — the emptyResult shape, ok:false, no plate solve.
cryo::PlateSimResult failedForwardResult(std::string error, std::vector<cryo::SimWarning> warnings) {
  cryo::PlateSimResult r;
  r.ok = false;
  r.Tmax = std::numeric_limits<double>::quiet_NaN();
  r.TbaseAvg = std::numeric_limits<double>::quiet_NaN();
  r.Rjc = std::numeric_limits<double>::quiet_NaN();
  r.energyBalance.relError = std::numeric_limits<double>::quiet_NaN();
  r.residual = std::numeric_limits<double>::quiet_NaN();
  r.warnings = std::move(warnings);
  r.error = std::move(error);
  return r;
}

// D-V6-3 coupled-FORWARD run (solveFor absent). One cycle solve at Q_total = Σ input powers.
cryo::PlateSimResult coupledForward(const cryo::PlateSimInput& input, const cryo::SystemSpec& cycleSpec,
                                    const std::optional<double>& commandedChargeKg, cryo::PropsAPI& props,
                                    cc::ConductionBackend* backend, const ProgressFn& onProgress) {
  double Qtotal = 0;
  for (const auto& r : input.load.sources) Qtotal += r.power;
  const cryo::SystemResult cyc = cryo::cycle::solveSystem(withImposedLoad(cycleSpec, Qtotal), props);
  const bool hasCold = kColdLoopIndex < cyc.loops.size();
  if (!cycleFeasible(cyc, props) || !hasCold || !std::isfinite(cyc.loops[kColdLoopIndex].Pe)) {
    std::vector<cryo::SimWarning> warnings;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f", Qtotal);
    warnings.push_back(W("LOOP_CAPACITY_EXCEEDED", cryo::WarningSeverity::Critical,
                         std::string("The attached cycle has no sub-critical operating point at the "
                                     "imposed load ") +
                             buf +
                             " W — the loop capacity is exceeded; reduce the load or increase "
                             "compressor capacity."));
    cryo::PlateSimResult result = failedForwardResult("Loop capacity exceeded", std::move(warnings));
    stampCoupledProvenance(result);
    return result;
  }
  const cryo::LoopResult& cold = cyc.loops[kColdLoopIndex];
  const cryo::FloodedPoolSpec flooded = floodedFromLoop(cold, commandedChargeKg);
  const std::optional<cryo::SatTable> table = tableFor(props, flooded);
  cryo::PlateSimInput cand = input;
  cand.flooded = flooded;
  cand.solveFor = std::nullopt;
  cryo::PlateSimResult result = cryo::plate::simulatePlate(cand, table, backend, onProgress);
  cryo::CoupledForwardLoop fl;
  fl.poolPressure = cold.Pe;
  fl.poolTemp = cold.Te;
  fl.cycleResidual = cyc.residual;
  fl.cycleConverged = cyc.ok;
  result.forwardLoop = fl;  // capacity absent — a forward run does one cycle solve, no bisection
  mergeCuratedCycleWarnings(result.warnings, cyc);
  stampCoupledProvenance(result);
  return result;
}

}  // namespace

cryo::PlateSimResult runCoupledPlate(const CoupledPlateArgs& args, cryo::PropsAPI& rawProps,
                                     cc::ConductionBackend* backend, const ProgressFn& onProgress) {
  // Run-scoped props memo (byte-safe: makeCachedProps is purely functional, exact-float keys) —
  // the TS twin shadows its `props` parameter the same way. solveSystem re-wraps per solve, but
  // THIS wrapper spans the whole two-stage search: the ~48 cycle solves and ~19 table builds of
  // a solve-for overlap heavily in evaluated states (finish() re-solves a Qtotal the search
  // already solved), and per-solve caches discard all of it.
  std::unique_ptr<cryo::PropsAPI> cachedProps = cryo::makeCachedProps(rawProps);
  cryo::PropsAPI& props = *cachedProps;
  const cryo::PlateSimInput& input = args.input;
  const cryo::SystemSpec& cycleSpec = args.cycleSpec;
  const std::optional<double>& commandedChargeKg = args.commandedChargeKg;

  // --- D-V6-3 coupled-FORWARD mode -------------------------------------------------------------
  if (!input.solveFor.has_value()) {
    return coupledForward(input, cycleSpec, commandedChargeKg, props, backend, onProgress);
  }

  // --- Q_ref + the reference (seed) pool, for the decoration fallbacks + the stage-1 seed --------
  ReferenceCtx refCtx = resolveReference(cycleSpec, props);
  const double Qref = refCtx.Qref;
  SeedPoolCache seedCache{input, cycleSpec, commandedChargeKg, props, Qref, std::move(refCtx.referenceSolve)};

  // --- designation validation: the label must match EXACTLY ONE source (mirror runCoupledPlateSim) --
  std::vector<std::size_t> matches;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i) {
    const auto& lbl = input.load.sources[i].label;
    if (lbl.has_value() && *lbl == input.solveFor->label) matches.push_back(i);
  }
  if (matches.size() != 1 || !std::isfinite(input.solveFor->maxJunctionTemp)) {
    double totalInput = 0;
    for (const auto& r : input.load.sources) totalInput += r.power;
    cryo::PlateSimResult result =
        forwardAt(input, cycleSpec, commandedChargeKg, props, backend, totalInput, Qref, seedCache,
                  onProgress, std::nullopt, std::nullopt)
            .result;
    result.warnings.push_back(W("SOLVEFOR_BAD_SOURCE", cryo::WarningSeverity::Critical,
                                "solveFor is invalid (label must match exactly one heat source and "
                                "maxJunctionTemp must be finite) — solved forward at the input powers."));
    return result;
  }
  const std::size_t index = matches[0];
  const cryo::HeatSourceRect& rect = input.load.sources[index];
  const double Tlimit = input.solveFor->maxJunctionTemp;
  const std::string label = input.solveFor->label;
  double sumOthers = 0;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i)
    if (i != index) sumOthers += input.load.sources[i].power;

  const auto solveCycleAt = [&](double Qtotal) -> cryo::SystemResult {
    return cryo::cycle::solveSystem(withImposedLoad(cycleSpec, Qtotal), props);
  };
  const std::function<bool(double)> cycFeasibleAt = [&](double Qtotal) -> bool {
    return cycleFeasible(solveCycleAt(Qtotal), props);
  };

  // A stage-2 candidate: the cycle result at Q_total AND — IFF the loop was feasible — the plate probe.
  struct Candidate {
    bool loopFeasible{false};
    double Tj{0};  // NaN when the loop was infeasible (no plate solve)
    bool over{false};
    cryo::SystemResult cyc;
  };
  int plateSolves = 0;
  const auto probePlate = [&](double Qdes, const cryo::FloodedPoolSpec& flooded,
                              const std::optional<cryo::SatTable>& tableOpt) -> std::pair<double, bool> {
    cryo::PlateSimInput cand = cryo::plate::withDesignatedPower(input, index, Qdes);
    cand.flooded = flooded;
    cand.solveFor = std::nullopt;
    const cryo::PlateSimResult pr = cryo::plate::simulatePlate(cand, tableOpt, backend);
    plateSolves++;
    const double Tj = cryo::plate::measureJunction(pr, rect);
    const cryo::plate::BurnoutState b =
        cryo::plate::measureBurnout(pr, cand, cryo::plate::PoolBurnout::Chf);
    return {Tj, b.over};
  };
  const auto evaluate = [&](double Qdes) -> Candidate {
    const double Qtotal = Qdes + sumOthers;
    const cryo::SystemResult cyc = solveCycleAt(Qtotal);
    if (cycleFeasible(cyc, props)) {
      const cryo::FloodedPoolSpec flooded = floodedFromLoop(cyc.loops[kColdLoopIndex], commandedChargeKg);
      const std::pair<double, bool> tp = probePlate(Qdes, flooded, tableFor(props, flooded));
      return {true, tp.first, tp.second, cyc};
    }
    return {false, std::numeric_limits<double>::quiet_NaN(), false, cyc};
  };

  // feasible(Q_des) = loopFeasible ∧ (Tj ≤ L) ∧ !over. Bracketing strict (Tj < L); bisection ≤ L.
  const auto bracketFeasible = [&](const Candidate& c) {
    return c.loopFeasible && c.Tj < Tlimit && !c.over;
  };
  const auto acceptFeasible = [&](const Candidate& c) {
    return c.loopFeasible && c.Tj <= Tlimit && !c.over;
  };
  const auto plateDegenerate = [&](const Candidate& c) {
    return c.loopFeasible && !std::isfinite(c.Tj);
  };
  // bindingConstraint at the final infeasible upper bracket (stage 2 only reaches this when the plate
  // binds): junction → chf (loop is handled by the ceiling check).
  const auto classify = [&](const Candidate& hi) -> std::string {
    return hi.Tj > Tlimit ? "junction" : "chf";
  };

  // Final verification solve at `power` — the RETURNED result. Mirror of finish (index.ts).
  const auto finish = [&](double power, bool converged, const std::optional<cryo::SimWarning>& extra,
                          const std::string& binding, const std::optional<double>& capacity,
                          double turndownFloor) -> cryo::PlateSimResult {
    ForwardOut fo = forwardAt(input, cycleSpec, commandedChargeKg, props, backend, power + sumOthers,
                              Qref, seedCache, onProgress, index, power);
    plateSolves++;
    // C-2 (v0.6 review): surface the final operating point's cycle envelope (near-critical /
    // subatmospheric at a loop-limited ceiling) — merge the SAME curated set the coupled-forward path
    // merges, after the plate warnings and before the SOLVEFOR_* verdict. Mirror of index.ts.
    mergeCuratedCycleWarnings(fo.result.warnings, fo.cyc);
    const double achieved = cryo::plate::measureJunction(fo.result, rect);
    // D-V4-8 parity (mirror of index.ts): the coupled route is ALWAYS a flooded pool, so the
    // burnout bound is always requested — but probePlate above keeps only `.over` and discards
    // `.evaluable`, and nothing re-measured it here. A From-cycle solve whose accepted state has
    // chfEvaluable == false reported an allowable power with bindingConstraint "junction" plus a
    // "CHF ratio 0.0 %" row and NO tell, while the same geometry on the plate-local route warned.
    // The DISCLOSURE was lost, not the bound (`over` is ANDed into both feasibility predicates).
    // Emitted before `extra` so the warning order matches the web twin. (`input` is unused by
    // measureBurnout for Chf — it reads the result's flooded CHF block.)
    if (std::isfinite(achieved) &&
        !cryo::plate::measureBurnout(fo.result, input, cryo::plate::PoolBurnout::Chf).evaluable) {
      fo.result.warnings.push_back(
          W("SOLVEFOR_BURNOUT_UNBOUNDED", cryo::WarningSeverity::Warning,
            "solveFor(\"" + label +
                "\"): the pool-boiling burnout bound could not be evaluated (critical heat flux "
                "unavailable at the pool state) — the allowable power is limited by the junction "
                "temperature ONLY; verify it against the pool's dryout limit separately."));
    }
    if (extra.has_value()) fo.result.warnings.push_back(*extra);
    if (binding == "loop") {
      fo.result.warnings.push_back(
          W("SOLVEFOR_LOOP_LIMITED", cryo::WarningSeverity::Warning,
            "solveFor(\"" + label +
                "\"): the allowable power is capped by the attached cycle — the loop has no "
                "sub-critical operating point above this load, though the die stays under its junction limit."));
    }
    cryo::SolveForResult sfr;
    sfr.label = label;
    sfr.method = "bisection";
    sfr.solves = plateSolves;
    sfr.converged = converged;
    if (std::isfinite(power)) sfr.allowablePower = power;
    if (std::isfinite(achieved)) sfr.achievedJunctionTemp = achieved;
    sfr.bindingConstraint = binding;
    attachLoopReadout(sfr, fo.cyc, fo.poolSource, seedCache);
    if (sfr.loop.has_value()) {
      // NOTE-8 (v0.6 review): mirror index.ts's `capacity !== undefined && Number.isFinite(capacity)`
      // belt exactly (behaviorally identical — capacity is always finite when bounded — but faithful).
      if (capacity.has_value() && std::isfinite(*capacity)) sfr.loop->capacity = *capacity;
      if (std::isfinite(turndownFloor)) sfr.loop->turndownFloor = turndownFloor;
    }
    fo.result.solveForResult = std::move(sfr);
    stampCoupledProvenance(fo.result);
    return std::move(fo.result);
  };

  const auto notConverged = [&](const std::string& why) -> cryo::PlateSimResult {
    double totalInput = 0;
    for (const auto& r : input.load.sources) totalInput += r.power;
    ForwardOut fo = forwardAt(input, cycleSpec, commandedChargeKg, props, backend, totalInput, Qref,
                              seedCache, onProgress, std::nullopt, std::nullopt);
    plateSolves++;
    // C-2 (v0.6 review): merge the input-powers operating point's curated cycle envelope (D3:
    // finish() AND notConverged()). Byte-safe for the goldens — none reach notConverged. Mirror.
    mergeCuratedCycleWarnings(fo.result.warnings, fo.cyc);
    fo.result.warnings.push_back(W("SOLVEFOR_NOT_CONVERGED", cryo::WarningSeverity::Warning,
                                   "solveFor(\"" + label + "\") could not determine an allowable power (" +
                                       why + ") — solved forward at the input powers instead."));
    cryo::SolveForResult sfr;
    sfr.label = label;
    sfr.method = "bisection";
    sfr.solves = plateSolves;
    sfr.converged = false;
    attachLoopReadout(sfr, fo.cyc, fo.poolSource, seedCache);
    fo.result.solveForResult = std::move(sfr);
    stampCoupledProvenance(fo.result);
    return std::move(fo.result);
  };

  const auto fmt1 = [](double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return std::string(buf);
  };
  const auto fmt3 = [](double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    return std::string(buf);
  };

  // === STAGE 1 (cycle-only): the loop capacity ceiling x + the turndown floor (D-V6-1) ==========
  if (!(std::isfinite(Qref) && Qref > 0) || !cycFeasibleAt(Qref)) {
    return notConverged("the attached cycle does not converge at its reference load");
  }
  const LoopCap cap = loopCapacity(cycFeasibleAt, Qref);
  const double x = cap.x;
  const double tf = turndownFloorOf(cycFeasibleAt, Qref);
  const std::optional<double> capacity = cap.bounded ? std::optional<double>(x) : std::nullopt;
  const double xDes = x - sumOthers;

  // === STAGE 2 (plate): the junction/burnout bound y, ANCHORED at x (D-V6-1) ====================
  if (xDes <= 0) {
    return finish(0, true,
                  W("SOLVEFOR_LIMIT_UNREACHABLE", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): the attached cycle has no sub-critical operating point even at zero "
                        "designated power (the other sources alone exceed the loop capacity) — the "
                        "allowable power is 0 W."),
                  "loop", capacity, tf);
  }

  const Candidate cCeil = evaluate(xDes);
  if (plateDegenerate(cCeil))
    return notConverged("the probe at the loop ceiling " + fmt1(xDes) + " W is not finite");
  if (acceptFeasible(cCeil)) {
    return finish(xDes, true, std::nullopt, "loop", capacity, tf);
  }

  const double loDes = std::max(0.0, tf - sumOthers);
  const Candidate cLo = evaluate(loDes);
  if (plateDegenerate(cLo)) return notConverged("the probe at " + fmt3(loDes) + " W is not finite");
  if (!acceptFeasible(cLo)) {
    return finish(loDes, true,
                  W("SOLVEFOR_LIMIT_UNREACHABLE", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): even the minimum sustainable load keeps the junction above its limit — "
                        "no feasible power exists; the allowable power is the minimum sustainable load."),
                  classify(cLo), capacity, tf);
  }

  double lo = loDes;
  double hi = std::min(rect.power > 0 ? rect.power : cryo::plate::kSolveForDefaultHiW, xDes);
  if (hi <= lo) hi = xDes;
  Candidate th = evaluate(hi);
  if (plateDegenerate(th)) return notConverged("the probe at " + fmt1(hi) + " W is not finite");
  while (bracketFeasible(th) && hi < xDes) {
    lo = hi;
    hi = std::min(hi * 2, xDes);
    th = evaluate(hi);
    if (plateDegenerate(th)) return notConverged("the probe at " + fmt1(hi) + " W is not finite");
  }
  if (bracketFeasible(th)) {
    return finish(hi, true, std::nullopt, "loop", capacity, tf);
  }
  Candidate hiC = th;
  int iter = 0;
  const auto width = [&]() {
    return std::max(cryo::plate::kSolveForIntervalRel * hi, cryo::plate::kSolveForIntervalAbsW);
  };
  while (hi - lo > width() && iter < cryo::plate::kSolveForMaxBisections) {
    const double mid = 0.5 * (lo + hi);
    const Candidate tm = evaluate(mid);
    if (plateDegenerate(tm)) return notConverged("the probe at " + fmt3(mid) + " W is not finite");
    if (acceptFeasible(tm)) {
      lo = mid;
    } else {
      hi = mid;
      hiC = tm;
    }
    iter++;
  }
  if (hi - lo > width()) {
    return finish(lo, false,
                  W("SOLVEFOR_NOT_CONVERGED", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): the bisection iteration cap was reached; the reported allowable power "
                        "is the best feasible iterate."),
                  classify(hiC), capacity, tf);
  }
  return finish(lo, true, std::nullopt, classify(hiC), capacity, tf);
}

}  // namespace cryo::coupled
