// ============================================================================================
// tec_golden_test — the E7γ TEC SYSTEM parity gate (delegated owner plate::tec_golden_test).
// The three tec goldens (plate-tec-e0 / -flooded / -runaway) are solved through the native TEC
// composition (E0 direct solve + folded bath) and gated against the web (wasm-cpu) oracle within
// each case's plate tolerance gates:
//   - plate-tec-e0:      E0 uniform-h + a die carrying BOTH tec and contactResistance — pins the
//                        tecStages parity AND the TEC-aware contactSources anchor (junction off Tc).
//   - plate-tec-flooded: TEC folded into the dry-ice/IPA natural-convection bath (the nonlinear
//                        composition) — pins tecStages + the bath readouts + the dual provenance.
//   - plate-tec-runaway: A·C ≥ 1 — asserts TEC_THERMAL_RUNAWAY (NOT TEC_NOT_CONVERGED) and that no
//                        tecStages are emitted (no steady state). COOLPROP-FREE (E0 uniform-h +
//                        naturalConvection internal IPA table).
// Authored by [S] independently of the port lane (review F8).
// ============================================================================================
#include <cmath>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "golden.hpp"
#include "tec.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

cryo::PortRegion parsePortRegion(const json& r) {
  cryo::PortBox b;
  b.min = {r.at("min")[0].get<double>(), r.at("min")[1].get<double>(), r.at("min")[2].get<double>()};
  b.max = {r.at("max")[0].get<double>(), r.at("max")[1].get<double>(), r.at("max")[2].get<double>()};
  return b;
}

cryo::WettedMode parseWettedMode(const std::string& s) {
  if (s == "internalChannels") return cryo::WettedMode::InternalChannels;
  if (s == "allExceptBase") return cryo::WettedMode::AllExceptBase;
  if (s == "floodedPool") return cryo::WettedMode::FloodedPool;
  if (s == "bath") return cryo::WettedMode::Bath;
  throw std::runtime_error("unknown wettedMode " + s);
}

cryo::TecStageSpec parseTec(const json& t) {
  cryo::TecStageSpec s;
  s.qMax = t.at("qMax").get<double>();
  s.dtMax = t.at("dtMax").get<double>();
  s.iMax = t.at("iMax").get<double>();
  s.vMax = t.at("vMax").get<double>();
  s.thRef = t.at("thRef").get<double>();
  s.current = t.at("current").get<double>();
  if (t.contains("modules")) s.modules = t.at("modules").get<double>();
  return s;
}

cryo::PlateSimInput buildInput(const json& in) {
  cryo::PlateSimInput input;
  const std::string gen = in.at("generator").get<std::string>();
  input.mesh = gen == "bathPot" ? cp::generateBathPot() : cp::generateSamplePlate();
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = parseWettedMode(in.at("wettedMode").get<std::string>());
  if (in.contains("bath")) {
    const json& jb = in.at("bath");
    cryo::BathSpec b;
    b.family = jb.at("family").get<std::string>() == "naturalConvection"
                   ? cryo::BathFamily::NaturalConvection
                   : cryo::BathFamily::NucleatePool;
    b.fluid = jb.at("fluid").get<std::string>();
    if (jb.contains("pressure")) b.pressure = jb.at("pressure").get<double>();
    if (jb.contains("bathTemp")) b.bathTemp = jb.at("bathTemp").get<double>();
    const json& jp = jb.at("poured");
    if (jp.contains("volumeM3")) b.poured.volumeM3 = jp.at("volumeM3").get<double>();
    if (jp.contains("massKg")) b.poured.massKg = jp.at("massKg").get<double>();
    b.seal = parsePortRegion(jb.at("seal"));
    input.bath = b;
  }
  for (const json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>();
    r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>();
    r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    if (src.contains("label")) r.label = src.at("label").get<std::string>();
    if (src.contains("contactResistance")) r.contactResistance = src.at("contactResistance").get<double>();
    if (src.contains("tec")) r.tec = parseTec(src.at("tec"));
    input.load.sources.push_back(r);
  }
  return input;
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

// Toleranced parity of one tecStages entry vs the web oracle (rel OR abs), including the
// finite-guarded optional COP.
void checkStage(const std::string& caseId, const cryo::TecStageResult& s, const json& es) {
  auto chk = [&](const char* key, double actual, double rel, double abs) {
    const double e = es.at(key).get<double>();
    ct::check(std::abs(actual - e) <= abs || relOk(actual, e, rel), caseId + ": tecStages." + key,
              "native=" + std::to_string(actual) + " web=" + std::to_string(e));
  };
  chk("alpha", s.alpha, 1e-9, 0.0);
  chk("R", s.R, 1e-9, 0.0);
  chk("K", s.K, 1e-9, 0.0);
  chk("current", s.current, 1e-9, 0.0);
  chk("Tc", s.Tc, 0.0, 1e-3);
  chk("Th", s.Th, 0.0, 1e-3);
  chk("Qc", s.Qc, 1e-6, 1e-6);
  chk("Qh", s.Qh, 5e-4, 1e-4);
  chk("powerElec", s.powerElec, 5e-4, 1e-4);
  const bool webCop = es.contains("COP") && !es.at("COP").is_null();
  ct::check(webCop == s.COP.has_value(), caseId + ": tecStages.COP present-IFF");
  if (webCop && s.COP.has_value()) chk("COP", *s.COP, 5e-4, 0.0);
  // The die junction sits at the TEC COLD side (D-E7-13): the first-law identity Qh − Qc = P_elec
  // is hand-recomputed here (not read from an accumulator).
  ct::check(std::abs((s.Qh - s.Qc) - s.powerElec) <= 1e-9 * std::max(1.0, std::abs(s.powerElec)),
            caseId + ": tecStages first law Qh − Qc = P_elec");
}

void runTecCase(const std::string& caseId) {
  const json caseDoc = ct::loadSystemCase(caseId);
  const json& in = caseDoc.at("input");
  const json gates = caseDoc.at("toleranceGates").at("plate");
  const double dTmaxK = gates.at("dTmaxK").get<double>();
  const double rjcRelTol = gates.at("rjcRelTol").get<double>();

  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");
  const cryo::PlateSimInput input = buildInput(in);
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);

  ct::check(r.ok == ex.at("ok").get<bool>(), caseId + ": ok");
  ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= dTmaxK, caseId + ": Tmax dTmaxK",
            "native=" + std::to_string(r.Tmax) + " web=" + std::to_string(ex.at("Tmax").get<double>()));
  ct::check(std::abs(r.TbaseAvg - ex.at("TbaseAvg").get<double>()) <= dTmaxK, caseId + ": TbaseAvg dTmaxK",
            "native=" + std::to_string(r.TbaseAvg) + " web=" + std::to_string(ex.at("TbaseAvg").get<double>()));
  ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), rjcRelTol), caseId + ": Rjc rjcRelTol");

  // Warning-code multiset vs the web oracle (order-normalized; message text excluded).
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings) actW.emplace_back(w.code, std::string());
  for (const json& c : exWrap.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());

  // tecStages present-IFF a valid steady solve (absent on runaway — D-E7-14/D-E7-20).
  const bool webStages = ex.contains("tecStages") && !ex.at("tecStages").is_null();
  ct::check(webStages == r.tecStages.has_value(), caseId + ": tecStages present-IFF");
  if (webStages && r.tecStages.has_value()) {
    const json& esArr = ex.at("tecStages");
    ct::check(r.tecStages->size() == esArr.size(), caseId + ": tecStages count");
    for (std::size_t i = 0; i < r.tecStages->size() && i < esArr.size(); ++i)
      checkStage(caseId, (*r.tecStages)[i], esArr[i]);
    // TEC provenance present-IFF-tec (dual keys on a bath base — D-E7-15/contracts#7).
    ct::check(r.provenance.has_value(), caseId + ": TEC provenance present");
  } else {
    // Runaway: TEC_THERMAL_RUNAWAY fired, no stages.
    ct::check(!r.tecStages.has_value(), caseId + ": runaway emits no tecStages");
    bool hasRunaway = false;
    for (const cryo::SimWarning& w : r.warnings)
      if (w.code == "TEC_THERMAL_RUNAWAY") hasRunaway = true;
    ct::check(hasRunaway, caseId + ": runaway asserts TEC_THERMAL_RUNAWAY");
    // parity NOTE 7 / contracts NOTE 7 (γ-review): the two present-IFF predicates DIVERGE on the
    // runaway row — provenance is present-IFF-tec (survives runaway, engineVersion = E7_TEC on the
    // E0 base) while tecStages is present-IFF-a-solve-produced-valid-stages (absent here). Pin it so
    // a refactor cannot silently drop provenance on runaway.
    ct::check(r.provenance.has_value() && r.provenance->engineVersion == cryo::E7_TEC_ENGINE_VERSION,
              caseId + ": runaway still stamps TEC provenance (present-IFF-tec)");
  }

  // TEC-aware contactSources (D-E7-13/contracts#5): when a rect carries BOTH tec and
  // contactResistance the junction anchors on the COLD side Tc, not the plate base. Assert the
  // contactSources TbaseAvg equals the tecStages Tc (off the hot Th).
  if (ex.contains("contactSources") && !ex.at("contactSources").is_null() && r.contactSources.has_value() &&
      r.tecStages.has_value()) {
    const cryo::ContactSourceResult& c0 = (*r.contactSources)[0];
    const cryo::TecStageResult& s0 = (*r.tecStages)[0];
    ct::check(std::abs(c0.TbaseAvg - s0.Tc) <= 1e-9 * std::max(1.0, std::abs(s0.Tc)),
              caseId + ": contactSources anchors on TEC cold-side Tc (not Th)");
    ct::check(std::abs(c0.TbaseAvg - s0.Th) > 1.0,
              caseId + ": contactSources anchor is distinct from the hot-side Th");
    // D-V4-1: a TEC-anchored source has a SCALAR cold-side anchor (no spatial field), so the peak
    // and mean junction expressions coincide bit-for-bit.
    ct::check(c0.junctionTempPeak == c0.junctionTemp,
              caseId + ": TEC-anchored junctionTempPeak === junctionTemp (scalar cold-side anchor)");
  }
}

}  // namespace

int main() {
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("plate::tec_golden_test");
  ct::check(!cases.empty(), "native ownership assigns plate::tec_golden_test at least one case");
  for (const std::string& caseId : cases) runTecCase(caseId);
  return ct::exitCode();
}
