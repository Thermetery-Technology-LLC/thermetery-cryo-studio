// ============================================================================================
// system_test — N3.A: the full plate orchestrator (simulatePlate) vs the deferred plate-e1/e0
// SYSTEM goldens (validation/golden/cases + expected/wasm-cpu), under NATIVE_GATES
// (dTmaxK 1e-3, rjcRelTol 5e-4, mdotRelTol 5e-4, xOutAbsTol 1e-3, flags match). Closes two of
// the COOLPROP-free cases assigned to plate::system by native-ownership.json. The real-fluid
// R134a variant remains owned by the separate CoolProp-gated test.
// ============================================================================================
#include <cmath>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "golden.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

cryo::PortRegion parsePortRegion(const json& r) {
  if (r.at("shape").get<std::string>() == "sphere") {
    cryo::PortSphere s;
    const auto c = ct::loadF64Array(r.at("center"));
    s.center = {c[0], c[1], c[2]};
    s.radius = r.at("radius").get<double>();
    return s;
  }
  cryo::PortBox b;
  const auto mn = ct::loadF64Array(r.at("min"));
  const auto mx = ct::loadF64Array(r.at("max"));
  b.min = {mn[0], mn[1], mn[2]};
  b.max = {mx[0], mx[1], mx[2]};
  return b;
}

cryo::SatTable parseSatTable(const json& t) {
  cryo::SatTable s;
  s.fluid = t.at("fluid").get<std::string>();
  s.Pcrit = t.at("Pcrit").get<double>();
  s.Tcrit = t.at("Tcrit").get<double>();
  s.molarMass = t.at("molarMass").get<double>();
  s.P = ct::loadF64Array(t.at("P"));
  s.Tbubble = ct::loadF64Array(t.at("Tbubble"));
  s.Tdew = ct::loadF64Array(t.at("Tdew"));
  s.hF = ct::loadF64Array(t.at("hF"));
  s.hG = ct::loadF64Array(t.at("hG"));
  s.rhoF = ct::loadF64Array(t.at("rhoF"));
  s.rhoG = ct::loadF64Array(t.at("rhoG"));
  s.muF = ct::loadF64Array(t.at("muF"));
  s.muG = ct::loadF64Array(t.at("muG"));
  s.kF = ct::loadF64Array(t.at("kF"));
  s.kG = ct::loadF64Array(t.at("kG"));
  s.cpF = ct::loadF64Array(t.at("cpF"));
  s.cpG = ct::loadF64Array(t.at("cpG"));
  s.sigma = ct::loadF64Array(t.at("sigma"));
  return s;
}

cryo::PlateSimInput buildInput(const json& in) {
  cryo::PlateSimInput input;
  // Mesh is a generator reference (triangle soup never embedded, mirrors caseRunner.ts):
  // samplePlate is the 5-bore reference; samplePlateDetached adds a fully detached solid island
  // (no wetted face) that exercises ISOLATED_SOLID / POWER_DROPPED on the E1 branch.
  {
    const std::string gen = in.value("generator", std::string("samplePlate"));
    if (gen == "samplePlateDetached") input.mesh = cp::generateSamplePlateDetached();
    else if (gen == "threadripperPlate") input.mesh = cp::generateThreadripperPlate();  // E8/α Gate-α rig
    else input.mesh = cp::generateSamplePlate();
  }
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = in.at("wettedMode").get<std::string>() == "allExceptBase"
                         ? cryo::WettedMode::AllExceptBase
                         : cryo::WettedMode::InternalChannels;
  for (const json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>(); r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>(); r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    if (src.contains("label")) r.label = src.at("label").get<std::string>();
    if (src.contains("contactResistance"))  // E5/α
      r.contactResistance = src.at("contactResistance").get<double>();
    if (src.contains("tim1R")) r.tim1R = src.at("tim1R").get<double>();  // E8/α (D-E8-3)
    if (src.contains("tim2R")) r.tim2R = src.at("tim2R").get<double>();
    input.load.sources.push_back(r);
  }
  if (in.contains("ihsBlock")) {  // E8/α (D-E8-1)
    cryo::IhsBlockSpec ib;
    ib.x = in.at("ihsBlock").at("x").get<double>();
    ib.y = in.at("ihsBlock").at("y").get<double>();
    ib.w = in.at("ihsBlock").at("w").get<double>();
    ib.d = in.at("ihsBlock").at("d").get<double>();
    ib.thicknessMm = in.at("ihsBlock").at("thicknessMm").get<double>();
    input.ihsBlock = ib;
  }
  if (in.contains("hAmbient")) input.hAmbient = in.at("hAmbient").get<double>();
  if (in.contains("Tambient")) input.Tambient = in.at("Tambient").get<double>();
  if (in.contains("solveFor")) {  // E5γ (D-E5-6)
    cryo::SolveForSpec spec;
    spec.label = in.at("solveFor").at("label").get<std::string>();
    spec.maxJunctionTemp = in.at("solveFor").at("maxJunctionTemp").get<double>();
    input.solveFor = spec;
  }
  if (in.contains("channels")) {
    const json& jc = in.at("channels");
    cryo::ChannelFlowSpec spec;
    spec.refrigerant = jc.at("refrigerant").get<std::string>();
    spec.mdotTotal = jc.at("mdotTotal").get<double>();
    spec.inletPressure = jc.at("inletPressure").get<double>();
    spec.inletEnthalpy = jc.at("inletEnthalpy").get<double>();
    spec.inlet = parsePortRegion(jc.at("inlet"));
    spec.outlet = parsePortRegion(jc.at("outlet"));
    if (jc.contains("maxOuterIterations")) spec.maxOuterIterations = jc.at("maxOuterIterations").get<int>();
    input.channels = spec;
  }
  return input;
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

void runCase(const std::string& caseId) {
  const json in = ct::loadSystemCase(caseId).at("input");
  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");

  const cryo::PlateSimInput input = buildInput(in);
  std::optional<cryo::SatTable> table;
  if (in.contains("satTable")) table = parseSatTable(in.at("satTable"));

  const cryo::PlateSimResult r = cp::simulatePlate(input, table);

  // NATIVE_GATES on the system-level scalars.
  ct::check(r.ok == ex.at("ok").get<bool>(), caseId + ": ok");
  ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= 1e-3,
            caseId + ": Tmax dTmaxK<=1e-3 K", "native=" + std::to_string(r.Tmax));
  ct::check(std::abs(r.TbaseAvg - ex.at("TbaseAvg").get<double>()) <= 1e-3, caseId + ": TbaseAvg<=1e-3 K");
  ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), 5e-4), caseId + ": Rjc rjcRelTol<=5e-4",
            "native=" + std::to_string(r.Rjc));
  ct::check(relOk(r.totalPower, ex.at("totalPower").get<double>(), 1e-9), caseId + ": totalPower");
  ct::check(relOk(r.wettedArea, ex.at("wettedArea").get<double>(), 1e-9), caseId + ": wettedArea");
  ct::check(static_cast<int>(r.iterations) == ex.at("iterations").get<int>(), caseId + ": iterations exact",
            "native=" + std::to_string(r.iterations));
  ct::check(r.energyBalance.relError < 0.01, caseId + ": energy closes (<1%)",
            "relError=" + std::to_string(r.energyBalance.relError));

  // E1 per-channel gates.
  if (ex.contains("channels") && !ex.at("channels").is_null()) {
    ct::check(r.channels.has_value(), caseId + ": channels present");
    const json& ejc = ex.at("channels");
    ct::check(r.channels->outerIterations == ejc.at("outerIterations").get<int>(),
              caseId + ": outerIterations exact");
    ct::check(relOk(r.channels->duty, ejc.at("duty").get<double>(), 5e-4), caseId + ": duty");
    const json& echs = ejc.at("channels");
    ct::check(r.channels->channels.size() == echs.size(), caseId + ": channel count");
    for (std::size_t i = 0; i < std::min(r.channels->channels.size(), echs.size()); ++i) {
      const cryo::ChannelResult& a = r.channels->channels[i];
      const json& e = echs[i];
      ct::check(relOk(a.mdot, e.at("mdot").get<double>(), 5e-4), caseId + " ch mdot@" + std::to_string(i));
      ct::check(a.dryout == e.at("dryout").get<bool>(), caseId + " ch dryout@" + std::to_string(i));
      if (e.at("exitQuality").is_null())
        ct::check(!a.exitQuality.has_value(), caseId + " ch exitQuality null@" + std::to_string(i));
      else
        ct::check(a.exitQuality.has_value() && std::abs(*a.exitQuality - e.at("exitQuality").get<double>()) <= 1e-3,
                  caseId + " ch exitQuality xOutAbsTol@" + std::to_string(i));
    }
  }

  // E5/α contactSources gates: presence rule + per-entry identity and temperatures.
  if (ex.contains("contactSources")) {
    ct::check(r.contactSources.has_value(), caseId + ": contactSources present");
    const json& ecs = ex.at("contactSources");
    ct::check(r.contactSources.has_value() && r.contactSources->size() == ecs.size(),
              caseId + ": contactSources count");
    // ct::check records-and-continues, so guard the loop bound: a presence-rule
    // regression must report FAIL above, not dereference an empty optional here.
    const std::size_t nCs =
        r.contactSources.has_value() ? std::min(r.contactSources->size(), ecs.size()) : 0;
    for (std::size_t i = 0; i < nCs; ++i) {
      const cryo::ContactSourceResult& a = (*r.contactSources)[i];
      const json& e = ecs[i];
      const std::string at = "@" + std::to_string(i);
      if (e.contains("label"))
        ct::check(a.label.has_value() && *a.label == e.at("label").get<std::string>(),
                  caseId + " cs label" + at);
      ct::check(relOk(a.appliedPower, e.at("appliedPower").get<double>(), 1e-9),
                caseId + " cs appliedPower" + at);
      ct::check(relOk(a.contactResistance, e.at("contactResistance").get<double>(), 1e-9),
                caseId + " cs contactResistance" + at);
      ct::check(std::abs(a.TbaseAvg - e.at("TbaseAvg").get<double>()) <= 1e-3,
                caseId + " cs TbaseAvg dTmaxK<=1e-3" + at, "native=" + std::to_string(a.TbaseAvg));
      ct::check(std::abs(a.junctionTemp - e.at("junctionTemp").get<double>()) <= 1e-3,
                caseId + " cs junctionTemp dTmaxK<=1e-3" + at,
                "native=" + std::to_string(a.junctionTemp));
      // D-V4-1: pin the PEAK junction wherever the mean is pinned (both engines' decoration).
      ct::check(std::abs(a.junctionTempPeak - e.at("junctionTempPeak").get<double>()) <= 1e-3,
                caseId + " cs junctionTempPeak dTmaxK<=1e-3" + at,
                "native=" + std::to_string(a.junctionTempPeak));
      // E8/α (D-E8-4) meshed-IHS extras: presence rule (onIhs/spreadRatio/tim1R/tim2R present IFF
      // on-slab) + identity. spreadRatio is a pure geometric ratio (exact cross-engine); tim splits
      // echo the inputs; onIhs is the boolean flag.
      if (e.contains("onIhs")) {
        ct::check(a.onIhs.has_value() && *a.onIhs == e.at("onIhs").get<bool>(), caseId + " cs onIhs" + at);
        ct::check(a.spreadRatio.has_value() && relOk(*a.spreadRatio, e.at("spreadRatio").get<double>(), 1e-9),
                  caseId + " cs spreadRatio" + at);
        ct::check(a.tim1R.has_value() && relOk(*a.tim1R, e.at("tim1R").get<double>(), 1e-9),
                  caseId + " cs tim1R" + at);
        ct::check(a.tim2R.has_value() && relOk(*a.tim2R, e.at("tim2R").get<double>(), 1e-9),
                  caseId + " cs tim2R" + at);
      } else {
        ct::check(!a.onIhs.has_value(), caseId + " cs onIhs absent (presence rule)" + at);
      }
    }
  } else {
    ct::check(!r.contactSources.has_value(), caseId + ": contactSources absent (presence rule)");
  }

  // E5γ solveForResult gates: presence rule + identity (label/method/converged/solves) +
  // allowablePower (rel, the Rjc class) + achievedJunctionTemp (abs, the dTmaxK class).
  if (ex.contains("solveForResult")) {
    ct::check(r.solveForResult.has_value(), caseId + ": solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& a = *r.solveForResult;
      const json& e = ex.at("solveForResult");
      ct::check(a.label == e.at("label").get<std::string>(), caseId + " sf label");
      ct::check(a.method == e.at("method").get<std::string>(), caseId + " sf method");
      ct::check(a.converged == e.at("converged").get<bool>(), caseId + " sf converged");
      // γ-review MINOR-1: `solves` is DIAGNOSTIC metadata whose bisection inputs are only
      // tolerance-matched cross-engine (the f64 objective carries libm ulps) — a decision flip
      // near the crossover legitimately changes the count by ~1 on a numerically-fine case, so
      // the gate is abs <= 2, NOT exact (cross-engine equality is empirical per-case, D-E5-6).
      ct::check(std::abs(a.solves - e.at("solves").get<int>()) <= 2, caseId + " sf solves abs<=2",
                "native=" + std::to_string(a.solves));
      if (e.contains("allowablePower"))
        ct::check(a.allowablePower.has_value() &&
                      relOk(*a.allowablePower, e.at("allowablePower").get<double>(), 5e-4),
                  caseId + " sf allowablePower rel<=5e-4",
                  a.allowablePower.has_value() ? "native=" + std::to_string(*a.allowablePower)
                                               : "native=absent");
      else
        ct::check(!a.allowablePower.has_value(), caseId + " sf allowablePower absent");
      if (e.contains("achievedJunctionTemp"))
        ct::check(a.achievedJunctionTemp.has_value() &&
                      std::abs(*a.achievedJunctionTemp -
                               e.at("achievedJunctionTemp").get<double>()) <= 1e-3,
                  caseId + " sf achievedJunctionTemp dTmaxK<=1e-3",
                  a.achievedJunctionTemp.has_value()
                      ? "native=" + std::to_string(*a.achievedJunctionTemp)
                      : "native=absent");
      else
        ct::check(!a.achievedJunctionTemp.has_value(), caseId + " sf achievedJunctionTemp absent");
    }
  } else {
    ct::check(!r.solveForResult.has_value(), caseId + ": solveForResult absent (presence rule)");
  }

  // Warning-code multiset.
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings) actW.emplace_back(w.code, std::string());
  for (const json& c : exWrap.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());

  // Determinism: a second solve is byte-identical (same backend, same threadCount).
  const cryo::PlateSimResult r2 = cp::simulatePlate(input, table);
  bool same = r.T.size() == r2.T.size();
  for (std::size_t i = 0; i < std::min(r.T.size(), r2.T.size()); ++i) {
    const float a = r.T[i], b = r2.T[i];
    same = same && (a == b || (std::isnan(a) && std::isnan(b)));
  }
  ct::check(same, caseId + ": rerun T byte-identical");
}

bool hasWarning(const cryo::PlateSimResult& r, const char* code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return true;
  return false;
}

// Focused regression for the E1 (coupled-channels) isolated-solid reconciliation (mirror of the
// web plate.test.ts block). The plate-e1-detached-solid case carries a detached solid island
// (no wetted face). The converged run asserts ISOLATED_SOLID/POWER_DROPPED + totalPower reduced
// by the excluded island load; a machine-unreachable tolerance with a mid-window iteration budget
// drives ONLY the final polish solve non-converged (bootstrap/outer stay on the 1e-5 ladder), so
// the E1 branch surfaces NO_CONVERGENCE — the path the converging golden case cannot exercise.
void runDetachedFocused() {
  const std::string caseId = "plate-e1-detached-solid";
  const json in = ct::loadSystemCase(caseId).at("input");
  const cryo::PlateSimInput base = buildInput(in);
  std::optional<cryo::SatTable> table;
  if (in.contains("satTable")) table = parseSatTable(in.at("satTable"));

  // Converged path: the 50 W island load is excluded, the 200 W plate load is applied.
  const cryo::PlateSimResult r = cp::simulatePlate(base, table);
  ct::check(r.ok, caseId + " focused: ok");
  ct::check(r.channels.has_value(), caseId + " focused: E1 ran (channels present)");
  ct::check(hasWarning(r, "ISOLATED_SOLID"), caseId + " focused: ISOLATED_SOLID emitted");
  ct::check(hasWarning(r, "POWER_DROPPED"), caseId + " focused: POWER_DROPPED emitted");
  ct::check(std::abs(r.totalPower - 200.0) <= 1e-9,
            caseId + " focused: totalPower==200 (island 50 W excluded)",
            "totalPower=" + std::to_string(r.totalPower));
  ct::check(std::abs(r.energyBalance.Qin - 200.0) <= 1e-9, caseId + " focused: Qin==200");

  // Non-converged final inner solve → NO_CONVERGENCE from the E1 branch (350 sits mid-window:
  // above the bootstrap's need to reach 1e-5, below what the final needs to reach 1e-20).
  cryo::PlateSimInput nc = base;
  nc.tolerance = 1e-20;
  nc.maxIterations = 350;
  const cryo::PlateSimResult rnc = cp::simulatePlate(nc, table);
  ct::check(rnc.channels.has_value(), caseId + " focused: E1 ran under tight tol (no E0 fallback)");
  ct::check(hasWarning(rnc, "NO_CONVERGENCE"), caseId + " focused: NO_CONVERGENCE from E1 branch");
  ct::check(!rnc.ok, caseId + " focused: ok==false when the inner solve fails");
  ct::check(hasWarning(rnc, "ISOLATED_SOLID"),
            caseId + " focused: ISOLATED_SOLID alongside NO_CONVERGENCE");
}

}  // namespace

int main() {
  // COOLPROP-free plate cases assigned by the fail-closed native ownership ledger.
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("plate::system");
  ct::check(!cases.empty(), "native ownership assigns plate::system at least one case");
  for (const std::string& caseId : cases) runCase(caseId);
  // Focused E1 isolated-solid reconciliation regression (incl. the NO_CONVERGENCE branch the
  // converging golden case cannot reach).
  runDetachedFocused();
  return ct::exitCode();
}
