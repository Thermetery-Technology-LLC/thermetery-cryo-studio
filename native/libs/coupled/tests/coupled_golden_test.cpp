// ============================================================================================
// coupled_golden_test — v0.5 coupled solve-for-power SYSTEM parity gate (D-V5-6). The native mirror
// of the web validation ledger's coupled goldens: for every coupled-* case the ownership manifest
// delegates to `coupled::coupled_golden`, it builds the SAME CoupledPlateArgs the web caseRunner
// builds (plate seed input from the generator reference + the attached SystemSpec parsed through the
// shared cycle ADL), runs cryo::coupled::runCoupledPlate on REAL CoolProp, and gates the result
// against the web (wasm-cpu) oracle. Authored by [F] at Gate γ (Lane D), independently of the
// engine lane. CoolProp label.
//
// CROSS-ENGINE POLICY (design D-V5-7 risk 1 + CLAUDE.md "cross-engine is tolerance-compared"):
//   * The coupled result is a full flooded-pool CG solve; native CoolProp differs from the WASM
//     oracle by ulps, so the whole-result byte gate is the WEB goldens:check (web-vs-web on
//     win32/node24). This native gate is TOLERANCE, exactly like plate::flooded_coolprop.
//   * DISCRETE fields are gated EXACTLY: bindingConstraint, solveForResult.converged, the warning
//     code multiset, loop.cycleConverged, and the loop-block presence. `solves` is the plate-
//     forward count (Lane A made it forward-solves-only so the bracket path matches cross-engine);
//     it is gated within `solvesAbsTol` (the plate junction/CHF boundary can ulp-flip one bisection
//     step, the plate::flooded_coolprop ±2 precedent).
//   * SAT-BUCKET KNIFE EDGE: at the measure-zero half-integer bucket boundary, V8 and MSVC libm may
//     choose adjacent 2%-spaced canonical pressures. The observed Tj drift (~1e-4 K) remains under
//     this gate's continuous tolerances. Any resulting DISCRETE binding/warning/convergence flip is
//     still an exact-gate failure to triage, never something an epsilon bucket guard may mask.
//   * CONTINUOUS pool/plate fields (Tmax, Rjc, achievedJunctionTemp, poolPressure/Temp,
//     cycleResidual) ride the FINAL re-solved cycle. They are gated only when that cycle CONVERGED
//     (loop.cycleConverged): the infeasible-at-zero case's pool state is a non-converged Newton
//     iterate (residual ~1), path-sensitive across engines and not meaningfully gateable — its
//     PURPOSE (allowable 0, binding 'loop', SOLVEFOR_LIMIT_UNREACHABLE) is fully pinned by the
//     discrete gates above.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/coupled/coupled.hpp"
#include "cryo/plate/sample.hpp"  // generateSamplePlate
#include "cryo/plate/solve_for.hpp"  // kSolveForChfResolutionRel (the CHF-bound landing-band gate)
#include "cryo/props.hpp"         // makeCoolPropBackend
#include "cryo/types.hpp"
#include "golden.hpp"             // cryo::testing loaders + comparators
#include "json_adapters.hpp"      // cryo_core: SystemSpec ADL parse (via cryo_core PUBLIC include)

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

cryo::WettedMode parseWettedMode(const std::string& s) {
  if (s == "internalChannels") return cryo::WettedMode::InternalChannels;
  if (s == "allExceptBase") return cryo::WettedMode::AllExceptBase;
  if (s == "floodedPool") return cryo::WettedMode::FloodedPool;
  throw std::runtime_error("unknown wettedMode " + s);
}

// Build the plate seed input from the coupled case's `plate` block — the native twin of the web
// caseRunner.buildPlateInput (mesh from a named generator + the present-IFF optional fields). The
// coupled module overrides `flooded` per candidate, so the seed table is never built here.
cryo::PlateSimInput buildPlateInput(const json& in) {
  cryo::PlateSimInput input;
  const std::string generator = in.value("generator", std::string("samplePlate"));
  if (generator == "samplePlate") input.mesh = cp::generateSamplePlate();
  else throw std::runtime_error("coupled_golden_test: unsupported generator '" + generator + "'");
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = parseWettedMode(in.at("wettedMode").get<std::string>());
  input.floodLevel = in.at("floodLevel").get<double>();
  input.floodVaporH = in.at("floodVaporH").get<double>();
  cryo::FloodedPoolSpec fl;  // per-candidate SEED (overridden from the re-solved cold loop).
  fl.refrigerant = in.at("flooded").at("refrigerant").get<std::string>();
  fl.pressure = in.at("flooded").at("pressure").get<double>();
  // E12 (D-E12-3/7): the opt-in jet block, read exactly as the plate fixture reader does
  // (flooded_coolprop_test buildInput). It is the ONE part of the seed spec that must survive
  // floodedFromLoop's rebuild — carryJetSpec re-attaches it at all three candidate sites — so a
  // coupled fixture carrying it is the end-to-end gate for that carry-through.
  if (in.at("flooded").contains("jet")) {
    const json& jt = in.at("flooded").at("jet");
    cryo::FloodedJetSpec js;
    js.jets = jt.at("jets").get<int>();
    js.nozzleDiameter = jt.at("nozzleDiameter").get<double>();
    js.pitch = jt.at("pitch").get<double>();
    js.standoff = jt.at("standoff").get<double>();
    const json& tg = jt.at("target");
    js.target = cryo::FloodedJetTarget{tg.at("x").get<double>(), tg.at("y").get<double>(),
                                       tg.at("w").get<double>(), tg.at("d").get<double>()};
    if (jt.contains("nozzleVelocity")) js.nozzleVelocity = jt.at("nozzleVelocity").get<double>();
    if (jt.contains("volumetricFlow")) js.volumetricFlow = jt.at("volumetricFlow").get<double>();
    // E12γ: the from-cycle drive. On THIS runner it is the resolvable one — the coupled layer
    // rewrites it from the re-solved cold loop at each of the three carryJetSpec sites.
    if (jt.contains("fromCycle")) js.fromCycle = jt.at("fromCycle").get<bool>();
    if (jt.contains("circulationRatio"))
      js.circulationRatio = jt.at("circulationRatio").get<double>();
    if (jt.contains("chfMultiplier")) js.chfMultiplier = jt.at("chfMultiplier").get<double>();
    fl.jet = js;
  }
  input.flooded = std::move(fl);
  for (const json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>();
    r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>();
    r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    if (src.contains("label")) r.label = src.at("label").get<std::string>();
    if (src.contains("contactResistance")) r.contactResistance = src.at("contactResistance").get<double>();
    if (src.contains("tim1R")) r.tim1R = src.at("tim1R").get<double>();
    if (src.contains("tim2R")) r.tim2R = src.at("tim2R").get<double>();
    input.load.sources.push_back(r);
  }
  if (in.contains("ihsBlock")) {
    cryo::IhsBlockSpec ib;
    ib.x = in.at("ihsBlock").at("x").get<double>();
    ib.y = in.at("ihsBlock").at("y").get<double>();
    ib.w = in.at("ihsBlock").at("w").get<double>();
    ib.d = in.at("ihsBlock").at("d").get<double>();
    ib.thicknessMm = in.at("ihsBlock").at("thicknessMm").get<double>();
    input.ihsBlock = ib;
  }
  cryo::SolveForSpec sf;
  sf.label = in.at("solveFor").at("label").get<std::string>();
  sf.maxJunctionTemp = in.at("solveFor").at("maxJunctionTemp").get<double>();
  input.solveFor = sf;
  return input;
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

void runCoupledCase(const std::string& caseId) {
  const json caseDoc = ct::loadSystemCase(caseId);
  const json& in = caseDoc.at("input");
  const json g = caseDoc.at("toleranceGates").at("plate");
  const double dTmaxK = g.at("dTmaxK").get<double>();
  const double rjcRelTol = g.at("rjcRelTol").get<double>();
  const double allowableRelTol = g.value("allowableRelTol", rjcRelTol);
  const double poolPressureRelTol = g.value("poolPressureRelTol", rjcRelTol);
  const double poolTempAbsK = g.value("poolTempAbsK", dTmaxK);
  const double cycleResidualAbsTol = g.value("cycleResidualAbsTol", 1e-3);
  const int solvesAbsTol = g.value("solvesAbsTol", 2);

  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");

  // Build the coupled args exactly like the web caseRunner: plate seed + attached cycle + optional
  // commanded charge. The cycleSpec parses through the shared SystemSpec ADL (json_adapters).
  cryo::coupled::CoupledPlateArgs args;
  args.input = buildPlateInput(in.at("plate"));
  args.cycleSpec = in.at("cycleSpec").get<cryo::SystemSpec>();
  if (in.contains("commandedChargeKg")) args.commandedChargeKg = in.at("commandedChargeKg").get<double>();

  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);

  // Coupled provenance stamped (present-IFF the coupled module produced the result).
  ct::check(r.provenance.has_value() && r.provenance->coupledEngineVersion.has_value() &&
                *r.provenance->coupledEngineVersion == cryo::COUPLED_ENGINE_VERSION,
            caseId + ": coupledEngineVersion stamped");

  // ---- solveForResult vs the web oracle -----------------------------------------------------
  ct::check(ex.contains("solveForResult") && !ex.at("solveForResult").is_null(),
            caseId + ": web expected carries solveForResult");
  ct::check(r.solveForResult.has_value(), caseId + ": native solveForResult present");
  if (!r.solveForResult.has_value()) return;
  const cryo::SolveForResult& s = *r.solveForResult;
  const json& e = ex.at("solveForResult");

  // Parity-ledger diagnostic (the numbers the report cross-checks): native vs web oracle.
  std::printf("[coupled-parity] %s: binding native=%s web=%s | allowable native=%.6f web=%.6f | "
              "solves native=%d web=%d | poolPressure native=%.3f web=%.3f\n",
              caseId.c_str(), s.bindingConstraint.value_or("(none)").c_str(),
              e.value("bindingConstraint", std::string("(none)")).c_str(),
              s.allowablePower.value_or(std::nan("")), e.value("allowablePower", std::nan("")),
              s.solves, e.value("solves", -1),
              s.loop.has_value() ? s.loop->poolPressure : std::nan(""),
              e.contains("loop") && e.at("loop").contains("poolPressure")
                  ? e.at("loop").at("poolPressure").get<double>()
                  : std::nan(""));

  ct::check(s.label == e.at("label").get<std::string>(), caseId + " sf label");
  ct::check(s.method == e.at("method").get<std::string>(), caseId + " sf method");
  ct::check(s.converged == e.at("converged").get<bool>(), caseId + " sf converged (exact)");
  ct::check(std::abs(s.solves - e.at("solves").get<int>()) <= solvesAbsTol,
            caseId + " sf solves within solvesAbsTol",
            "native=" + std::to_string(s.solves) + " web=" + std::to_string(e.at("solves").get<int>()));

  // bindingConstraint EXACT (the discrete gate that pins loop vs junction vs chf).
  ct::check(e.contains("bindingConstraint"), caseId + ": web expected has bindingConstraint");
  ct::check(s.bindingConstraint.has_value() &&
                *s.bindingConstraint == e.at("bindingConstraint").get<std::string>(),
            caseId + " sf bindingConstraint (exact)",
            s.bindingConstraint.value_or("(none)"));

  // allowablePower — RATIO METRIC on a CHF-bound landing, rel-equality otherwise.
  //
  // GATE AMENDMENT (2026-08-18, E12; the deliberate-amendment protocol, and a verbatim carry of
  // the 2026-08-17 amendment already recorded at the plate gate — flooded_coolprop_test.cpp
  // runFloodedCase, rationale in validation/reports/chf-resolution-exit-2dd4b36.txt §A). The
  // coupled stage-2 bracket runs the SAME CHF-margin resolution exit (coupled-0.9.0), so on a
  // CHF-bound landing the power-equality criterion is BIMODAL here for exactly the same reason:
  // both engines run the identical doubling + midpoint sequence and exit at the identical probe
  // (rel 0), or one cross-engine verdict flip displaces the landing a FULL exit quantum — never a
  // graded tolerance, so allowableRelTol = 5e-4 stops performing graded duty on this class. The
  // ratio criterion is the exit's own "same operating point" invariant, read from the same stashed
  // chfRatio the `over` verdicts were decided from (PlateSimResult::solveForFloodedChf), and it
  // stays graded. Under a jet that stash is ALREADY the effective-CHF ratio (the multiplier moved
  // the denominator, not the metric), which is why the jet fixture needs no new constant and no
  // new branch. The five pre-E12 coupled fixtures land loop x4 / junction x1 — NONE is CHF-bound —
  // so this branch is new coverage, not a re-gating of anything committed: their power gate is
  // untouched, byte-for-byte. Every other gate (binding, solves, Tj, Tmax, Rjc, loop readout,
  // warnings) is unchanged for both classes.
  // SCOPE OF THE RATIO CRITERION (E12 review C-5, and it is a real limit, not a caveat): the
  // band certifies "this landing sits at the same operating point RELATIVE TO WHATEVER CEILING
  // THIS ENGINE COMPUTED" — NOT that the two engines computed the same ceiling. A jet-absent
  // native landing has its own in-band chfRatio too, which is why disabling the native jet parse
  // did NOT fail this criterion during E3's mutation run. Cross-engine ceiling agreement is
  // carried by the CONTINUOUS gates (achieved Tj, pool pressure/temp, Tmax, Rjc) and by the
  // warning multiset — all six of which DID fire under that mutant. The gate SET is non-vacuous;
  // no single gate here is sufficient.
  const bool chfBound =
      e.contains("bindingConstraint") && e.at("bindingConstraint").get<std::string>() == "chf";
  if (e.contains("allowablePower") && chfBound) {
    ct::check(r.solveForFloodedChf.has_value() && r.solveForFloodedChf->evaluable &&
                  r.solveForFloodedChf->ratio < 1.0 &&
                  r.solveForFloodedChf->ratio > 1.0 - cp::kSolveForChfResolutionRel,
              caseId + " sf landing chfRatio inside (1 - band, 1) [gate amendment 2026-08-18]",
              r.solveForFloodedChf.has_value()
                  ? "native ratio=" + std::to_string(r.solveForFloodedChf->ratio)
                  : "native ratio=absent");
    // E12 review B-9: a LOOSE ABSOLUTE POWER BOUND alongside the ratio criterion. The amendment
    // above dropped the cross-engine power comparison ENTIRELY on this branch, for good reason
    // (#52's bimodality: the power criterion observes 0 or a full exit quantum, never a graded
    // tolerance). But "no graded gate" is not the same as "no gate": a change that displaced the
    // native landing by several quanta — a gross drift, not a verdict flip — would pass unseen.
    //
    // This bound is deliberately COARSE and is NOT a parity gate. The exit quantum in POWER units
    // is band/slope * P, with band = kSolveForChfResolutionRel and the measured
    // dln(ratio)/dln(P) slope 1.280939 from the arc's own envelope table (band/slope = 3.90e-3,
    // validation/reports/chf-resolution-exit-2dd4b36.txt). 1.5 quanta admits the one-quantum
    // verdict flip the amendment exists to tolerate, with margin, and nothing more. If this ever
    // fires, read it as "the landing moved a lot", not as a parity failure.
    constexpr double kMeasuredRatioPowerSlope = 1.280939;
    constexpr double kExitQuantaAllowed = 1.5;
    const double expectedP = e.at("allowablePower").get<double>();
    const double quantumW =
        (cp::kSolveForChfResolutionRel / kMeasuredRatioPowerSlope) * std::abs(expectedP);
    ct::check(s.allowablePower.has_value() &&
                  std::abs(*s.allowablePower - expectedP) <= kExitQuantaAllowed * quantumW,
              caseId + " sf allowablePower within 1.5 exit quanta [gross-drift catch, review B-9]",
              s.allowablePower.has_value()
                  ? "native=" + std::to_string(*s.allowablePower) +
                        " web=" + std::to_string(expectedP) +
                        " quantum=" + std::to_string(quantumW)
                  : "native=absent");
  } else if (e.contains("allowablePower")) {
    ct::check(s.allowablePower.has_value() &&
                  relOk(*s.allowablePower, e.at("allowablePower").get<double>(), allowableRelTol),
              caseId + " sf allowablePower rel",
              s.allowablePower.has_value() ? "native=" + std::to_string(*s.allowablePower) : "native=absent");
  }

  // Loop readout: present both sides; cycleConverged EXACT (the feasibility verdict).
  ct::check(e.contains("loop") && !e.at("loop").is_null(), caseId + ": web expected carries loop block");
  ct::check(s.loop.has_value(), caseId + ": native loop block present");
  if (!s.loop.has_value()) return;
  const cryo::SolveForLoopReadout& lp = *s.loop;
  const json& el = e.at("loop");
  const bool cycleConverged = el.at("cycleConverged").get<bool>();
  ct::check(lp.cycleConverged == cycleConverged, caseId + " loop.cycleConverged (exact)");

  // Continuous pool/plate fields — gated only when the final cycle CONVERGED (see the header note).
  if (cycleConverged) {
    if (e.contains("achievedJunctionTemp"))
      ct::check(s.achievedJunctionTemp.has_value() &&
                    std::abs(*s.achievedJunctionTemp - e.at("achievedJunctionTemp").get<double>()) <= dTmaxK,
                caseId + " sf achievedJunctionTemp dTmaxK",
                s.achievedJunctionTemp.has_value() ? "native=" + std::to_string(*s.achievedJunctionTemp)
                                                   : "native=absent");
    ct::check(relOk(lp.poolPressure, el.at("poolPressure").get<double>(), poolPressureRelTol),
              caseId + " loop.poolPressure rel",
              "native=" + std::to_string(lp.poolPressure) + " web=" + std::to_string(el.at("poolPressure").get<double>()));
    ct::check(std::abs(lp.poolTemp - el.at("poolTemp").get<double>()) <= poolTempAbsK,
              caseId + " loop.poolTemp abs",
              "native=" + std::to_string(lp.poolTemp) + " web=" + std::to_string(el.at("poolTemp").get<double>()));
    ct::check(std::abs(lp.cycleResidual - el.at("cycleResidual").get<double>()) <= cycleResidualAbsTol,
              caseId + " loop.cycleResidual abs");
    ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= dTmaxK, caseId + ": Tmax dTmaxK",
              "native=" + std::to_string(r.Tmax) + " web=" + std::to_string(ex.at("Tmax").get<double>()));
    ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), rjcRelTol), caseId + ": Rjc rjcRelTol",
              "native=" + std::to_string(r.Rjc) + " web=" + std::to_string(ex.at("Rjc").get<double>()));
  }

  // ---- warning-code multiset vs the web oracle (order-normalized, EXACT) --------------------
  // MINOR-2 (v0.5 review): when the final cycle did NOT converge, the pool state is a path-sensitive
  // non-converged Newton iterate (residual ~1), so pool/plate-DERIVED warnings computed over it —
  // e.g. FLOODED_CHF_MARGIN, a soft margin-band code that fires only near a threshold — can
  // cross-engine band-flip (native vs WASM CoolProp Pe deltas) and are NOT meaningfully gateable.
  // This is exactly the header's reason for skipping the continuous pool fields when !cycleConverged:
  // gate only the SEMANTICALLY-pinned SOLVEFOR_* codes in that case. The web byte-gate (goldens:check,
  // web-vs-web) still pins the FULL honest multiset (FLOODED_CHF_MARGIN included), so nothing is lost.
  const auto gateable = [cycleConverged](const std::string& code) {
    return cycleConverged || code.rfind("SOLVEFOR_", 0) == 0;
  };
  // E12ε: the ACTUAL side is DE-DUPLICATED, because the expected side is — `warningCodes` is the
  // web oracle's `Array.from(new Set(...)).sort()` (validation/parity.ts normalizeWarningCodes).
  // Comparing a multiset against a set only agreed while no case emitted a code twice; finding 2's
  // transfer split makes JET_CHF_TRANSFER appear twice on every jet case, which this gate reported
  // as `extra[JET_CHF_TRANSFER/]` for two engines that agree exactly. Row-level duplication is
  // still pinned — by goldens:check (web byte gate, full honest multiset) and by the message-text
  // gate in flooded_coolprop_test.
  std::set<std::string> actCodes;
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings)
    if (gateable(w.code)) actCodes.insert(w.code);
  for (const std::string& c : actCodes) actW.emplace_back(c, std::string());
  for (const json& c : exWrap.at("warningCodes")) {
    const std::string code = c.get<std::string>();
    if (gateable(code)) expW.emplace_back(code, std::string());
  }
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes (SOLVEFOR_* only when !cycleConverged)", wr.describe());
}

}  // namespace

int main() {
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("coupled::coupled_golden");
  ct::check(!cases.empty(), "native ownership assigns coupled::coupled_golden at least one case");
  for (const std::string& caseId : cases) runCoupledCase(caseId);
  return ct::exitCode();
}
