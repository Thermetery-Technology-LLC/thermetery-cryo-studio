// ============================================================================================
// coupled.cpp — 1:1 transliteration of src/engine/coupled/index.ts (runCoupledPlateSim). Same
// arithmetic expressions, same control flow, same feasibility policy (single-sourced from
// cryo/plate/solve_for.hpp). Warning CODES carried verbatim (the cross-engine gate); message text
// is report-only. See coupled.hpp.
//
// v0.5.1 (D-V5.1): cycle feasibility in load is an INTERVAL [turndown, capacity], not [0, capacity].
// A cycle failure at Q_total < Q_ref (the reference load the seed cycle converged at) is TURNDOWN —
// the loop is treated as FEASIBLE and the plate probe runs against the conservative reference (seed)
// pool; a failure at Q_total >= Q_ref stays a genuine capacity bound ('loop'). The decoration solve
// always builds a table for whatever pool it uses ⇒ FLOODED_TABLE_MISSING is unreachable here.
// ============================================================================================
#include "cryo/coupled/coupled.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/cycle/cycle.hpp"       // solveSystem
#include "cryo/plate/simulate.hpp"    // simulatePlate (forward E4 solve when solveFor is nullopt)
#include "cryo/plate/solve_for.hpp"   // measureJunction / measureBurnout / withDesignatedPower (D-V5-1)

namespace cryo::coupled {

namespace cc = cryo::conduction;

namespace {

// --- coupled feasibility policy (D-V5-3), mirror of index.ts -------------------------------------
constexpr std::size_t kColdLoopIndex = 0;    // adopted D-V5-7: the flooded evaporator rides loops[0].
constexpr double kPcCeilingFraction = 0.95;  // loopModel.ts:474 — the condensing-pressure bound.
constexpr double kPinTol = 1e-4;             // Pc-pin tolerance (cross-engine determinism guard).
constexpr double kSatTableLoFactor = 0.4;    // prepareFloodedRun RANGE: [0.4·Pe, 1.6·Pe], 128, 'eos'.
constexpr double kSatTableHiFactor = 1.6;
constexpr int kSatTableKnots = 128;

cryo::SimWarning W(const char* code, cryo::WarningSeverity sev, std::string msg) {
  return {code, sev, std::move(msg)};
}

bool hasCode(const cryo::SystemResult& cyc, const char* code) {
  for (const cryo::SimWarning& w : cyc.warnings)
    if (w.code == code) return true;
  return false;
}

// anyPcPinned is the AUTHORITATIVE monotone boundary: any loop with Pc ≥ 0.95·Pcrit·(1 − PIN_TOL).
bool anyPcPinned(const cryo::SystemResult& cyc, cryo::PropsAPI& props) {
  for (const cryo::LoopResult& loop : cyc.loops)
    if (loop.Pc >= kPcCeilingFraction * props.Pcrit(loop.refrigerant) * (1 - kPinTol)) return true;
  return false;
}

// Raw `ok` is the least monotone signal (a backstop only); NEAR_CRITICAL_COND is deliberately NOT a
// gate (it is a soft 0.9·Pcrit precursor).
bool cycleFeasible(const cryo::SystemResult& cyc, cryo::PropsAPI& props) {
  return cyc.ok && !hasCode(cyc, "CASCADE_DT_INVERTED") && !anyPcPinned(cyc, props);
}

// D-V5-4: stamp the coupled engine version (present-IFF-coupled). Mirror of stampCoupledProvenance
// (index.ts): on a flooded base with no provenance the coupled module CREATES the block; on a base
// that already stamps provenance (an IHS-lidded flooded plate) the version rides as a sub-field.
// coupledEngineVersion is ALWAYS set (the uniform present-IFF-coupled marker), even standalone.
// NOTE-4 (v0.5 review): "always" is scoped to the solve-for paths that reach this stamp — the
// degenerate SOLVEFOR_BAD_SOURCE forward path returns UNSTAMPED (harmless, mirror of index.ts, and
// not golden-reachable), so the marker is present-IFF (coupled AND a valid designation solved).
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

// Build the overridden cycle spec: loops[kColdLoopIndex].evaporator = {imposedLoad, Qtotal, flooded}.
cryo::SystemSpec withImposedLoad(const cryo::SystemSpec& cycleSpec, double Qtotal) {
  cryo::SystemSpec spec2 = cycleSpec;
  if (kColdLoopIndex < spec2.loops.size()) {
    cryo::EvaporatorImposedLoad ev;
    ev.Q = Qtotal;
    ev.flooded = true;
    spec2.loops[kColdLoopIndex].evaporator = ev;
  }
  return spec2;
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

// Q_ref + the reference solve (D-V5.1-1; MAJOR-1 v0.5.1 review), mirror of resolveReference (index.ts).
// imposedLoad (COLD-PLATE node): Q_ref = the imposed evaporator Q (exact, no solve). thermal / UA
// (EVAPORATOR node): solve the cycle AS-GIVEN once and read the SOLVED cold-loop heat (loops[0].Qevap)
// as Q_ref; that same solve's cold loop is the reference pool (returned so SeedPoolCache reuses it — no
// second solve). Before this fix a thermal loop returned Q_ref=0, collapsing the turndown interval to
// Q_total==0 AND (via the old Q_ref>0 seed gate) voiding the CLI seed-pool reconstruction.
struct ReferenceCtx {
  double Qref{0};
  std::optional<cryo::SystemResult> referenceSolve;
};
ReferenceCtx resolveReference(const cryo::SystemSpec& cycleSpec, cryo::PropsAPI& props) {
  if (kColdLoopIndex < cycleSpec.loops.size()) {
    const std::optional<cryo::EvaporatorSpec>& evOpt = cycleSpec.loops[kColdLoopIndex].evaporator;
    if (evOpt.has_value()) {
      if (const auto* imp = std::get_if<cryo::EvaporatorImposedLoad>(&*evOpt))
        if (std::isfinite(imp->Q)) return {imp->Q, std::nullopt};
    }
  }
  cryo::SystemResult referenceSolve = cryo::cycle::solveSystem(cycleSpec, props);  // as-given
  double Qref = 0;
  if (kColdLoopIndex < referenceSolve.loops.size() &&
      std::isfinite(referenceSolve.loops[kColdLoopIndex].Qevap))
    Qref = referenceSolve.loops[kColdLoopIndex].Qevap;
  return {Qref, std::move(referenceSolve)};
}

// The reference (seed) pool for turndown-region probes + the empty-loops decoration fallback
// (D-V5.1-1). Prefer the caller-supplied input.flooded (the store's selectEffectiveFloodedSpec
// snapshot at the reference load); when absent (CLI/native do not pre-snapshot) reconstruct it by
// solving the cycle once at Q_ref. Both are the reference-load pool — WARMER than a true part-load
// pool ⇒ conservative. Lazily resolved ONCE.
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
      // Reconstruct the reference pool when the caller did not snapshot one (the CLI/native path).
      // Thermal: reuse the as-given reference solve (MAJOR-1 — no Q_ref>0 gate). imposedLoad: solve the
      // cycle at Q_ref, matching the per-candidate imposedLoad solves.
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

// One forward solve at an imposed cold-loop load (mirror of forwardAt in index.ts): solve the cycle at
// Qtotal, choose the pool, build its SatTable, run the forward E4 plate solve. index/Qdes set ⇒ the
// designated source is set to Qdes; else the input powers ride through. Pool choice (D-V5.1-3): the
// solved/pinned cold loop when the cycle yields one AND (feasible OR Qtotal >= Qref — the byte-frozen
// pre-v0.5.1 path); otherwise the reference (seed) pool. A table is ALWAYS built for the pool used ⇒
// FLOODED_TABLE_MISSING is unreachable from the coupled path.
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
    // Turndown (Qtotal < Qref) or empty loops (Qtotal == 0 ⇒ INVALID_SPEC): the reference pool.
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

// Attach the loop readout (present-IFF a cold loop OR a seed pool is resolvable, D-V5-4 / D-V5.1-3).
// Loop: the final solve used the solved/pinned cold loop ⇒ report its state (cycleConverged = cyc.ok).
// Seed: the final load fell in the loop's turndown region ⇒ the plate used the reference pool, report
// that pool with cycleConverged=false (the MINOR-1 presenter suppresses the pool rows when !converged).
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

}  // namespace

cryo::PlateSimResult runCoupledPlate(const CoupledPlateArgs& args, cryo::PropsAPI& props,
                                     cc::ConductionBackend* backend, const ProgressFn& onProgress) {
  const cryo::PlateSimInput& input = args.input;
  const cryo::SystemSpec& cycleSpec = args.cycleSpec;
  const std::optional<double>& commandedChargeKg = args.commandedChargeKg;

  // --- Q_ref + the reference (seed) pool, established up front (independent of the designation) ----
  ReferenceCtx refCtx = resolveReference(cycleSpec, props);
  const double Qref = refCtx.Qref;
  SeedPoolCache seedCache{input, cycleSpec, commandedChargeKg, props, Qref, std::move(refCtx.referenceSolve)};

  // --- designation validation: the label must match EXACTLY ONE source (mirror runCoupledPlateSim) --
  std::vector<std::size_t> matches;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i) {
    const auto& lbl = input.load.sources[i].label;
    if (args.input.solveFor.has_value() && lbl.has_value() && *lbl == input.solveFor->label)
      matches.push_back(i);
  }
  if (!input.solveFor.has_value() || matches.size() != 1 ||
      !std::isfinite(input.solveFor->maxJunctionTemp)) {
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

  // A candidate: the cycle result at Q_total, and — IFF the loop was feasible (converged, OR turndown
  // below Q_ref) — the plate probe. `turndown` ⇒ the probe used the reference (seed) pool (D-V5.1-1).
  struct Candidate {
    bool loopFeasible{false};
    bool turndown{false};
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
    const cryo::SystemResult cyc = cryo::cycle::solveSystem(withImposedLoad(cycleSpec, Qtotal), props);
    if (cycleFeasible(cyc, props)) {
      const cryo::FloodedPoolSpec flooded = floodedFromLoop(cyc.loops[kColdLoopIndex], commandedChargeKg);
      const std::pair<double, bool> tp = probePlate(Qdes, flooded, tableFor(props, flooded));
      return {true, false, tp.first, tp.second, cyc};
    }
    // Cycle failed. Below Q_ref (or at Q_total == 0) this is TURNDOWN, not a capacity bound — the loop
    // is FEASIBLE; probe the plate against the conservative reference (seed) pool (D-V5.1-1).
    if (Qtotal <= 0 || Qtotal < Qref) {
      seedCache.resolve();
      if (seedCache.flooded.has_value() && seedCache.table.has_value()) {
        const std::pair<double, bool> tp = probePlate(Qdes, *seedCache.flooded, seedCache.table);
        return {true, true, tp.first, tp.second, cyc};
      }
    }
    // Genuine capacity bound (Q_total >= Q_ref), or turndown with no resolvable seed pool.
    return {false, false, std::numeric_limits<double>::quiet_NaN(), false, cyc};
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
  // bindingConstraint at the final infeasible upper bracket: loop → junction → chf (D-V5-3).
  const auto classify = [&](const Candidate& hi) -> std::string {
    if (!hi.loopFeasible) return "loop";
    return hi.Tj > Tlimit ? "junction" : "chf";
  };

  // Final verification solve at `power` — the RETURNED result (with progress). Re-solves the cycle at
  // the allowable Q_total for the loop readout, appends SOLVEFOR_LOOP_LIMITED when binding is 'loop',
  // and stamps the coupled provenance. Mirror of finish (index.ts).
  const auto finish = [&](double power, bool converged, const std::optional<cryo::SimWarning>& extra,
                          const std::string& binding) -> cryo::PlateSimResult {
    ForwardOut fo = forwardAt(input, cycleSpec, commandedChargeKg, props, backend, power + sumOthers,
                              Qref, seedCache, onProgress, index, power);
    plateSolves++;
    const double achieved = cryo::plate::measureJunction(fo.result, rect);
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

  // --- shared leading probe at Q_des = 0 --------------------------------------------------------
  const Candidate t0 = evaluate(0);
  // Infeasible-at-zero: the cycle has no sub-critical operating point even at Σ others alone — AND that
  // is a genuine capacity bound (Q_total = Σ others ≥ Q_ref) ⇒ the other sources really do exceed the
  // loop capacity. A sole-source rig (Σ others = 0 ⇒ Q_total = 0 < Q_ref) is TURNDOWN, never here.
  if (!t0.loopFeasible) {
    return finish(0, true,
                  W("SOLVEFOR_LIMIT_UNREACHABLE", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): the attached cycle has no sub-critical operating point even at zero "
                        "designated power (the other sources alone exceed the loop capacity) — the "
                        "allowable power is 0 W."),
                  "loop");
  }
  if (plateDegenerate(t0)) return notConverged("the zero-power junction temperature is not finite");
  if (t0.Tj > Tlimit) {
    return finish(0, true,
                  W("SOLVEFOR_LIMIT_UNREACHABLE", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): the junction limit is below the zero-power junction temperature — no "
                        "positive power satisfies it; the allowable power is 0 W."),
                  "junction");
  }

  // --- deterministic bracket + bisection over Q_des (reusing the SOLVEFOR_* policy) --------------
  double lo = 0;
  bool loFeasible = !t0.over;
  double hi = std::min(rect.power > 0 ? rect.power : cryo::plate::kSolveForDefaultHiW,
                       cryo::plate::kSolveForPowerCapW);
  Candidate th = evaluate(hi);
  if (plateDegenerate(th)) return notConverged("a probe junction temperature is not finite");
  while (bracketFeasible(th) && hi < cryo::plate::kSolveForPowerCapW) {
    lo = hi;
    loFeasible = true;
    hi = std::min(hi * 2, cryo::plate::kSolveForPowerCapW);
    th = evaluate(hi);
    if (plateDegenerate(th)) return notConverged("a probe junction temperature is not finite");
  }
  if (bracketFeasible(th)) {
    return finish(hi, false,
                  W("SOLVEFOR_NOT_CONVERGED", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): the junction limit is not reached even at the bracketing cap — the "
                        "reported allowable power is a lower bound."),
                  "junction");
  }
  Candidate hiC = th;
  int iter = 0;
  const auto width = [&]() {
    return std::max(cryo::plate::kSolveForIntervalRel * hi, cryo::plate::kSolveForIntervalAbsW);
  };
  while (hi - lo > width() && iter < cryo::plate::kSolveForMaxBisections) {
    const double mid = 0.5 * (lo + hi);
    const Candidate tm = evaluate(mid);
    if (plateDegenerate(tm)) return notConverged("a probe junction temperature is not finite");
    if (acceptFeasible(tm)) {
      lo = mid;
      loFeasible = true;
    } else {
      hi = mid;
      hiC = tm;
    }
    iter++;
  }
  if (!loFeasible) {
    return finish(0, true,
                  W("SOLVEFOR_LIMIT_UNREACHABLE", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): no probed power above 0 W keeps the run feasible — the allowable power is 0 W."),
                  classify(hiC));
  }
  if (hi - lo > width()) {
    return finish(lo, false,
                  W("SOLVEFOR_NOT_CONVERGED", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): the bisection iteration cap was reached; the reported allowable power "
                        "is the best feasible iterate."),
                  classify(hiC));
  }
  return finish(lo, true, std::nullopt, classify(hiC));
}

}  // namespace cryo::coupled
