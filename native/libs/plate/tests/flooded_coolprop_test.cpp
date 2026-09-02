// ============================================================================================
// flooded_coolprop_test — the E4/P2 SYSTEM parity gate: the plate-flooded-r134a golden, whose
// saturation table is BUILT from CoolProp (satTableBuild), solved through the native flooded
// closure and gated against the web (wasm-cpu) oracle within the case's own NATIVE_GATES.
// ALSO pins the design→case equivalence: validation/designs/plate-flooded.design.json lowers
// (lowerDesign) to the SAME PlateSimInput the case builds, field-for-field — the flooded twin
// of e2e_design_test's pairing clause, CoolProp-gated because the solve needs the R134a table.
// Authored by [F] at Gate P2, independently of the port lane.
// ============================================================================================
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/solve_for.hpp"  // kSolveForChfResolutionRel (the CHF-bound landing-band gate)
#include "cryo/props.hpp"   // makeCoolPropBackend, buildSatTable
#include "design_file.hpp"  // cryo::DesignFile (core/src on cryo_core's PUBLIC include path)
#include "golden.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

std::string readText(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) throw std::runtime_error("cannot open " + p.string());
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

cryo::WettedMode parseWettedMode(const std::string& s) {
  if (s == "internalChannels") return cryo::WettedMode::InternalChannels;
  if (s == "allExceptBase") return cryo::WettedMode::AllExceptBase;
  if (s == "floodedPool") return cryo::WettedMode::FloodedPool;
  throw std::runtime_error("unknown wettedMode " + s);
}

cryo::PlateSimInput buildInput(const json& in) {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = parseWettedMode(in.at("wettedMode").get<std::string>());
  input.floodLevel = in.at("floodLevel").get<double>();
  input.floodVaporH = in.at("floodVaporH").get<double>();
  cryo::FloodedPoolSpec fl;
  fl.refrigerant = in.at("flooded").at("refrigerant").get<std::string>();
  fl.pressure = in.at("flooded").at("pressure").get<double>();
  if (in.at("flooded").contains("chargeInverse")) {  // E4/P3 M2
    const json& ci = in.at("flooded").at("chargeInverse");
    fl.chargeInverse = cryo::FloodedChargeInverse{ci.at("commandedKg").get<double>(),
                                                  ci.at("externalInventoryKg").get<double>(),
                                                  ci.at("mdotTotal").get<double>()};
  }
  if (in.at("flooded").contains("jet")) {  // E12 (D-E12-3): opt-in jet-impingement CHF block
    const json& jt = in.at("flooded").at("jet");
    cryo::FloodedJetSpec js;
    js.jets = jt.at("jets").get<int>();
    js.nozzleDiameter = jt.at("nozzleDiameter").get<double>();
    js.pitch = jt.at("pitch").get<double>();
    js.standoff = jt.at("standoff").get<double>();
    const json& tg = jt.at("target");
    js.target = cryo::FloodedJetTarget{tg.at("x").get<double>(), tg.at("y").get<double>(),
                                       tg.at("w").get<double>(), tg.at("d").get<double>()};
    // Drive: nozzleVelocity XOR volumetricFlow XOR fromCycle (E12γ) — none, or two of the three,
    // is a spec error the resolver reports, so the reader carries whatever the fixture declared
    // without normalizing it. `fromCycle` on a PLATE fixture is by construction unresolved (this
    // runner has no cycle), so it is how a fixture asks for the FromCycleUnresolved hard-drop.
    if (jt.contains("nozzleVelocity")) js.nozzleVelocity = jt.at("nozzleVelocity").get<double>();
    if (jt.contains("volumetricFlow")) js.volumetricFlow = jt.at("volumetricFlow").get<double>();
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
    if (src.contains("tim1R")) r.tim1R = src.at("tim1R").get<double>();  // E8/α (D-E8-3)
    if (src.contains("tim2R")) r.tim2R = src.at("tim2R").get<double>();
    input.load.sources.push_back(r);
  }
  if (in.contains("ihsBlock")) {  // E8/γ (D-E8γ-3): flooded now supports a meshed slab
    cryo::IhsBlockSpec ib;
    ib.x = in.at("ihsBlock").at("x").get<double>();
    ib.y = in.at("ihsBlock").at("y").get<double>();
    ib.w = in.at("ihsBlock").at("w").get<double>();
    ib.d = in.at("ihsBlock").at("d").get<double>();
    ib.thicknessMm = in.at("ihsBlock").at("thicknessMm").get<double>();
    input.ihsBlock = ib;
  }
  if (in.contains("solveFor")) {  // E5γ (D-E5-6) / D-V4-8 CHF-binding flooded solve-for
    cryo::SolveForSpec spec;
    spec.label = in.at("solveFor").at("label").get<std::string>();
    spec.maxJunctionTemp = in.at("solveFor").at("maxJunctionTemp").get<double>();
    input.solveFor = spec;
  }
  return input;
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

}  // namespace

// One flooded system case vs the web oracle. expectCharge gates the E4/P3 M2
// FloodedChargeResult parity block (present-iff-chargeInverse both sides).
void runFloodedCase(const std::string& caseId, bool expectCharge) {
  const json caseDoc = ct::loadSystemCase(caseId);
  const json& in = caseDoc.at("input");
  const json gates = caseDoc.at("toleranceGates").at("plate");
  const double dTmaxK = gates.at("dTmaxK").get<double>();
  const double rjcRelTol = gates.at("rjcRelTol").get<double>();

  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");

  // Saturation table from CoolProp over the case's satTableBuild range (the worker RANGE policy
  // 0.4·P..1.6·P), n=128. D-E8γ-4: the floodedPool prep builds in the 'eos' column mode (transport
  // soft) — mirrors channelsPrep.ts prepareFloodedRun. R134a is byte-identical to 'full'; R1150
  // (EOS-only) needs it (μ/k non-finite both phases).
  const json& stb = in.at("satTableBuild");
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  std::vector<cryo::SimWarning> tblWarnings;
  const cryo::SatTable table = cryo::buildSatTable(
      *props, stb.at("fluid").get<std::string>(), stb.at("pLo").get<double>(),
      stb.at("pHi").get<double>(), 128, tblWarnings, cryo::SatTableColumns::Eos);

  const cryo::PlateSimInput input = buildInput(in);
  const cryo::PlateSimResult r = cp::simulatePlate(input, table);

  // System-level gates vs the web oracle.
  ct::check(r.ok == ex.at("ok").get<bool>(), caseId + ": ok");
  ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= dTmaxK, caseId + ": Tmax dTmaxK",
            "native=" + std::to_string(r.Tmax) +
                " web=" + std::to_string(ex.at("Tmax").get<double>()));
  ct::check(std::abs(r.TbaseAvg - ex.at("TbaseAvg").get<double>()) <= dTmaxK,
            caseId + ": TbaseAvg dTmaxK",
            "native=" + std::to_string(r.TbaseAvg) +
                " web=" + std::to_string(ex.at("TbaseAvg").get<double>()));
  ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), rjcRelTol), caseId + ": Rjc rjcRelTol",
            "native=" + std::to_string(r.Rjc) +
                " web=" + std::to_string(ex.at("Rjc").get<double>()));

  // Warning-code multiset vs the web oracle (order-normalized; message text excluded here —
  // the byte-copied message templates are pinned by plate::flooded). γ-review MINOR-1
  // (D-E8γ-4): the table-build warnings are MERGED into the compared set — the app's
  // prepareFloodedRun pushes prep warnings onto the result (solver_thread doAuto / web
  // engine.worker.ts), and the web golden harness now mirrors that wiring, so the R1150
  // golden's warningCodes carry the eos CHANNEL_PROPS_RANGE and this gate must see it too.
  //
  // E12ε: the ACTUAL side is DE-DUPLICATED here, because the expected side is. `warningCodes` is
  // built by the web oracle as `Array.from(new Set(...)).sort()` (validation/parity.ts
  // normalizeWarningCodes) — a SET, by design. Feeding a multiset into one side of a multiset
  // comparator and a set into the other only agreed while no case emitted the same code twice;
  // finding 2's transfer split makes JET_CHF_TRANSFER appear twice on every jet case, and the
  // gate reported `extra[JET_CHF_TRANSFER/]` for a pair of engines that in fact agree exactly.
  // Nothing is weakened: the MESSAGE gate below is a true multiset against the golden's full
  // `warnings` array, so per-row duplication is still pinned — and pinned on the text, which is
  // the stronger property.
  std::set<std::string> actCodes;
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings) actCodes.insert(w.code);
  for (const cryo::SimWarning& w : tblWarnings) actCodes.insert(w.code);
  for (const std::string& c : actCodes) actW.emplace_back(c, std::string());
  for (const json& c : exWrap.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());

  // E12 review C-2: FOR JET-ENABLED FIXTURES, COMPARE THE MESSAGE TEXT, NOT ONLY THE CODES.
  //
  // Why this exists. The code multiset {FLOODED_CHF_MARGIN, JET_CHF_TRANSFER, JET_CHF_CAPPED} is
  // INVARIANT over the whole capping range: below the correlation's own value the cap always
  // binds, and the margin ratio stays above the 0.7 warn threshold even at a cap of 1.0. The
  // review demonstrated the consequence directly — moving the NATIVE cap 3.0 -> 3.7, a 23 %
  // cross-engine disagreement about the effective-CHF CEILING on this very fixture, left both
  // golden gates 100 % GREEN. The capped fixture is a plain forward, so Tmax/TbaseAvg/Rjc are
  // ceiling-independent by design (D-E12-2), and chfRatio is compared cross-engine only inside
  // the expectCharge block, which this case does not take. Nothing else could see it.
  //
  // The message text CAN see it: JET_CHF_CAPPED quotes both the cap and the correlation value,
  // and FLOODED_CHF_MARGIN now quotes the applied multiplier (review B-1/C-1). So for any case
  // that authors a jet, the (code, message) multiset is compared verbatim against the web
  // oracle's — which turns the cap-3.7 mutant RED. Restricted to jet cases deliberately: the
  // pre-E12 flooded family's messages are pinned by plate::flooded and merging table-build
  // messages into this comparison would re-gate fixtures this arc must leave alone.
  if (in.at("flooded").contains("jet")) {
    std::vector<std::pair<std::string, std::string>> actM, expM;
    for (const cryo::SimWarning& w : r.warnings) actM.emplace_back(w.code, w.message);
    for (const cryo::SimWarning& w : tblWarnings) actM.emplace_back(w.code, w.message);
    for (const json& w : ex.at("warnings"))
      expM.emplace_back(w.at("code").get<std::string>(), w.at("message").get<std::string>());
    const ct::WarningSetReport mr = ct::compareWarningSets(expM, actM);
    ct::check(mr.pass, caseId + ": jet warning MESSAGE text (review C-2)", mr.describe());
  }

  // γ-review MINOR-1 (lens2 NOTE-1): pin the D-E8γ-4 diagnostic signature on the EOS-only case —
  // the R1150 build must flag transportValid=false and emit EXACTLY ONE warning-severity
  // CHANNEL_PROPS_RANGE naming the zero-valid transport columns. Fluids with valid transport
  // (R134a) must flag/emit NEITHER (eos == full byte-identically).
  if (stb.at("fluid").get<std::string>() == "R1150") {
    ct::check(table.transportValid.has_value() && *table.transportValid == false,
              caseId + ": R1150 eos table flags transportValid=false");
    int nRange = 0;
    for (const cryo::SimWarning& w : tblWarnings) {
      if (w.code == "CHANNEL_PROPS_RANGE") {
        nRange++;
        ct::check(w.severity == cryo::WarningSeverity::Warning,
                  caseId + ": R1150 CHANNEL_PROPS_RANGE is warning-severity");
      }
    }
    ct::check(nRange == 1, caseId + ": exactly one CHANNEL_PROPS_RANGE from the eos build",
              "got " + std::to_string(nRange));
  } else {
    ct::check(!table.transportValid.has_value(),
              caseId + ": valid-transport eos build carries no transportValid flag");
    ct::check(tblWarnings.empty(), caseId + ": valid-transport eos build emits no warnings");
  }

  // E8/γ (D-E8γ-1/4): a flooded + meshed-IHS case carries the meshed contactSources decoration —
  // the on-slab die's Tj through the slab. Verify present-IFF-onIhs vs the web oracle.
  if (ex.contains("contactSources") && !ex.at("contactSources").is_null()) {
    ct::check(r.contactSources.has_value(), caseId + ": contactSources present");
    const json& ecs = ex.at("contactSources");
    ct::check(r.contactSources->size() == ecs.size(), caseId + ": contactSources count");
    for (std::size_t k = 0; k < std::min(r.contactSources->size(), ecs.size()); ++k) {
      const cryo::ContactSourceResult& a = (*r.contactSources)[k];
      const json& e = ecs[k];
      if (e.contains("onIhs")) {
        ct::check(a.onIhs.has_value() && *a.onIhs == e.at("onIhs").get<bool>(),
                  caseId + " cs onIhs@" + std::to_string(k));
        ct::check(a.spreadRatio.has_value() &&
                      relOk(*a.spreadRatio, e.at("spreadRatio").get<double>(), rjcRelTol),
                  caseId + " cs spreadRatio@" + std::to_string(k));
        ct::check(std::abs(a.junctionTemp - e.at("junctionTemp").get<double>()) <= dTmaxK,
                  caseId + " cs junctionTemp@" + std::to_string(k),
                  "native=" + std::to_string(a.junctionTemp));
        // D-V4-1: pin the PEAK junction alongside the mean.
        ct::check(std::abs(a.junctionTempPeak - e.at("junctionTempPeak").get<double>()) <= dTmaxK,
                  caseId + " cs junctionTempPeak@" + std::to_string(k),
                  "native=" + std::to_string(a.junctionTempPeak));
      }
    }
  }

  // D-V4-8: solve-for-power parity (present-iff-solveFor). Identity + allowablePower (rel) +
  // achievedJunctionTemp (abs) + the pool-boiling bindingConstraint (present-iff a pool mode ran).
  if (ex.contains("solveForResult") && !ex.at("solveForResult").is_null()) {
    ct::check(r.solveForResult.has_value(), caseId + ": solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& a = *r.solveForResult;
      const json& e = ex.at("solveForResult");
      ct::check(a.label == e.at("label").get<std::string>(), caseId + " sf label");
      ct::check(a.method == e.at("method").get<std::string>(), caseId + " sf method");
      ct::check(a.converged == e.at("converged").get<bool>(), caseId + " sf converged");
      ct::check(std::abs(a.solves - e.at("solves").get<int>()) <= 2, caseId + " sf solves abs<=2",
                "native=" + std::to_string(a.solves));
      // GATE AMENDMENT (2026-08-17, deliberate — the criterion-3 protocol: amend with the
      // rationale recorded, never widen silently). A CHF-bound solve-for landing is gated in the
      // RATIO METRIC — the returned solve's own chfRatio must sit inside (1 − band, 1) with
      // band = kSolveForChfResolutionRel — replacing the former allowablePower rel-equality
      // (rjcRelTol) for this fixture class ONLY. Rationale of record (metric CORRECTION, not a
      // widening): under the CHF-resolution exit the power-equality criterion became BIMODAL —
      // it observes 0 (both engines run the identical midpoint sequence and exit at the
      // identical probe) or ≥ 2.1e-3 rel (one cross-engine verdict flip displaces the landing a
      // full exit quantum, +1.5625 W here), never a graded tolerance — so 5e-4 stopped
      // performing graded duty on this class; its pass/fail hinged on two measured margins
      // (exit-comparison slack +1.72e-4, adjacent over-verdict margin +4.48e-4, ratio units)
      // comparable to the cross-platform noise the D3 environment-provenance policy tolerates.
      // The ratio criterion is the exit's own "same operating point" invariant, consumes the
      // same stashed chfRatio the verdicts used, and stays graded. The Tj/Tmax/TbaseAvg/Rjc and
      // solves gates are UNCHANGED.
      // SCOPE OF THIS CRITERION (E12 review C-5, and it is a real limit, not a caveat): the ratio
      // band certifies "this landing sits at the same operating point RELATIVE TO WHATEVER
      // CEILING THIS ENGINE COMPUTED" — NOT that the two engines computed the same ceiling. A
      // jet-absent native landing has its own in-band chfRatio too. Cross-engine ceiling agreement
      // is carried by the CONTINUOUS gates (Tmax / TbaseAvg / Rjc / achieved Tj, and pool
      // pressure/temp on the coupled twin) and by the warning multiset — the gate SET is
      // non-vacuous; no single gate here is sufficient. FLAKE DIAGNOSIS: a future parity failure on this case of
      // exactly +1.5625 W (one terminal bracket span) is the verdict-flip mechanism, not a
      // numerics regression — see validation/reports/chf-resolution-exit-2dd4b36.txt.
      // Non-CHF solve-for fixtures keep the power-equality gate verbatim.
      const bool chfBound =
          e.contains("bindingConstraint") && e.at("bindingConstraint").get<std::string>() == "chf";
      if (e.contains("allowablePower") && chfBound) {
        ct::check(r.solveForFloodedChf.has_value() && r.solveForFloodedChf->evaluable &&
                      r.solveForFloodedChf->ratio < 1.0 &&
                      r.solveForFloodedChf->ratio > 1.0 - cp::kSolveForChfResolutionRel,
                  caseId + " sf landing chfRatio inside (1 - band, 1) [gate amendment 2026-08-17]",
                  r.solveForFloodedChf.has_value()
                      ? "native ratio=" + std::to_string(r.solveForFloodedChf->ratio)
                      : "native ratio=absent");
      } else if (e.contains("allowablePower"))
        ct::check(a.allowablePower.has_value() &&
                      relOk(*a.allowablePower, e.at("allowablePower").get<double>(), rjcRelTol),
                  caseId + " sf allowablePower rel",
                  a.allowablePower.has_value() ? "native=" + std::to_string(*a.allowablePower)
                                               : "native=absent");
      if (e.contains("achievedJunctionTemp"))
        ct::check(a.achievedJunctionTemp.has_value() &&
                      std::abs(*a.achievedJunctionTemp -
                               e.at("achievedJunctionTemp").get<double>()) <= dTmaxK,
                  caseId + " sf achievedJunctionTemp dTmaxK",
                  a.achievedJunctionTemp.has_value()
                      ? "native=" + std::to_string(*a.achievedJunctionTemp)
                      : "native=absent");
      // D-V4-8: pool-boiling binding constraint — present-IFF a pool mode ran solve-for.
      if (e.contains("bindingConstraint"))
        ct::check(a.bindingConstraint.has_value() &&
                      *a.bindingConstraint == e.at("bindingConstraint").get<std::string>(),
                  caseId + " sf bindingConstraint",
                  a.bindingConstraint.has_value() ? "native=" + *a.bindingConstraint
                                                  : "native=absent");
      else
        ct::check(!a.bindingConstraint.has_value(),
                  caseId + " sf bindingConstraint absent (presence rule)");
    }
  } else {
    ct::check(!r.solveForResult.has_value(), caseId + ": solveForResult absent (presence rule)");
  }

  // E4/P3 M2: FloodedChargeResult parity (present-iff-chargeInverse both sides). Level and
  // swell are absolute-gated at 1e-3 (the dTmax spirit: the inner CG/libm noise feeds the
  // bisection); masses/chfRatio at rjcRelTol; iteration count and convergence exact.
  if (expectCharge) {
    ct::check(r.flooded.has_value(), caseId + ": flooded charge result present");
    ct::check(ex.contains("flooded") && !ex.at("flooded").is_null(),
              caseId + ": web expected carries flooded");
    if (r.flooded.has_value() && ex.contains("flooded")) {
      const json& ef = ex.at("flooded");
      const cryo::FloodedChargeResult& f = *r.flooded;
      ct::check(std::abs(f.levelFraction - ef.at("levelFraction").get<double>()) <= 1e-3,
                caseId + ": levelFraction",
                "native=" + std::to_string(f.levelFraction) +
                    " web=" + std::to_string(ef.at("levelFraction").get<double>()));
      ct::check(std::abs(f.swellFraction - ef.at("swellFraction").get<double>()) <= 1e-3,
                caseId + ": swellFraction");
      ct::check(relOk(f.levelHeightM, ef.at("levelHeightM").get<double>(), 1e-3),
                caseId + ": levelHeightM");
      // Masses at rel 5e-3, NOT rjcRelTol: they couple to the level through the free-volume
      // profile, so a level shift comfortably inside its own 1e-3 gate moves the masses by
      // more than 5e-4 rel — a tighter gate would silently re-tighten the level gate
      // (Gate-P3 review finding on gate self-consistency).
      ct::check(relOk(f.liquidMassKg, ef.at("liquidMassKg").get<double>(), 5e-3),
                caseId + ": liquidMassKg");
      ct::check(relOk(f.vaporMassKg, ef.at("vaporMassKg").get<double>(), 5e-3),
                caseId + ": vaporMassKg");
      ct::check(relOk(f.chfRatio, ef.at("chfRatio").get<double>(), rjcRelTol),
                caseId + ": chfRatio");
      ct::check(f.outerIterations == ef.at("outerIterations").get<int>(),
                caseId + ": outerIterations exact");
      ct::check(f.converged == ef.at("converged").get<bool>(), caseId + ": converged exact");
    }
  } else {
    ct::check(!r.flooded.has_value(), caseId + ": no charge result on the M1 path");
    ct::check(!ex.contains("flooded") || ex.at("flooded").is_null(),
              caseId + ": web expected has no flooded either");
  }
}

int main() {
  const std::vector<std::string> cases =
      ct::systemCaseIdsForGate("plate::flooded_coolprop");
  ct::check(!cases.empty(),
            "native ownership assigns plate::flooded_coolprop at least one case");
  for (const std::string& caseId : cases) {
    if (caseId == "plate-flooded-r134a") runFloodedCase(caseId, false);
    else if (caseId == "plate-flooded-charge") runFloodedCase(caseId, true);
    else if (caseId == "plate-e8-flooded-ihs-r1150") runFloodedCase(caseId, false);  // E8/γ (D-E8γ-5)
    else if (caseId == "plate-flooded-solvefor-chf-r1150") runFloodedCase(caseId, false);  // D-V4-8
    // E12 (D-E12-8): the jet-impingement effective-CHF pair on one R404A rig. The solve-for case
    // rides the RATIO-METRIC criterion above — under a jet the stashed chfRatio IS the
    // effective-CHF ratio, so the 2026-08-17 amendment gates the jet landing with no edit. The
    // capped case is a plain forward (no solveFor), so it exercises the presence rule's other
    // branch while its warning multiset records that CAPPING OCCURRED. (Review C-2: the multiset
    // records the FACT of capping, not the ceiling's VALUE — the code set is invariant over the
    // whole capping range. The VALUE is gated by the message-text comparison in runFloodedCase,
    // which is what makes a cross-engine cap disagreement visible natively.)
    else if (caseId == "plate-flooded-jet-solvefor-chf-r404a") runFloodedCase(caseId, false);
    else if (caseId == "plate-flooded-jet-capped-r404a") runFloodedCase(caseId, false);
    // E12δ (#57): the same R404A rig at floodLevel 0.8, where every canonical +z face is above the
    // liquid line. It is the ONE fixture in the population where the seam's footprint ∧ submerged
    // composition is observable — the other three author floodLevel 1, whose all-ones submerged
    // mask composes with anything. Cross-engine it is a strong case despite the withdrawn credit:
    // the warning MULTISET must carry JET_CHF_DROPPED and no transfer/cap row, and the message-text
    // comparison pins the reason verbatim, so a native engine that kept the credit (or dropped it
    // for a different reason) fails here rather than agreeing by accident.
    else if (caseId == "plate-flooded-jet-partialflood-r404a") runFloodedCase(caseId, false);
    else ct::check(false, "flooded owner does not recognize case " + caseId);
  }

  // Design→case equivalence: the committed flooded design lowers to the SAME input the
  // plate-flooded-r134a case builds (the fields the flooded solve consumes), and flags the
  // table need.
  const json in = ct::loadSystemCase("plate-flooded-r134a").at("input");
  const cryo::PlateSimInput input = buildInput(in);
  const std::filesystem::path designPath =
      ct::validationRoot() / "designs" / "plate-flooded.design.json";
  cryo::DesignFile design;
  const cryo::DesignOpenResult opened = design.open(readText(designPath));
  ct::check(opened.ok, "flooded design opens", opened.error);
  cp::DesignLowerResult low = cp::lowerDesign(design, std::nullopt);
  ct::check(low.ok, "flooded design lowers", low.error);
  ct::check(low.needsSatTable, "flooded design flags needsSatTable");
  const cryo::PlateSimInput& d = low.input;
  ct::check(d.wettedMode == input.wettedMode, "design≡case: wettedMode");
  ct::check(d.floodLevel == input.floodLevel, "design≡case: floodLevel");
  ct::check(d.floodVaporH == input.floodVaporH, "design≡case: floodVaporH");
  ct::check(d.flooded.has_value() && d.flooded->refrigerant == input.flooded->refrigerant &&
                d.flooded->pressure == input.flooded->pressure,
            "design≡case: flooded pool spec");
  ct::check(d.hCoolant == input.hCoolant, "design≡case: hCoolant");
  ct::check(d.Tcoolant == input.Tcoolant, "design≡case: Tcoolant");
  ct::check(d.voxelSize == input.voxelSize, "design≡case: voxelSize");
  ct::check(d.material.k == input.material.k, "design≡case: material.k");
  ct::check(d.load.sources.size() == input.load.sources.size(), "design≡case: load count");

  return ct::exitCode();
}
