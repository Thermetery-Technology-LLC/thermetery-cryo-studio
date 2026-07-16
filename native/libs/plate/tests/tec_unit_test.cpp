// ============================================================================================
// tec_unit_test — E7γ TEC native coverage (γ.2). Mirrors the web src/engine/plate/tec/engine.test.ts
// sharpest cases and pins native↔web PARITY on the TEC E0 direct solve + folded bath (the tec
// goldens land in γ.3; this catches transliteration drift early). COOLPROP-FREE: E0 is uniform-h
// and the folded bath uses naturalConvection's internal IPA table, so no CoolProp is linked.
//
// Datasheet fixture: TEC1-12706 at Th_ref = 300 K (Qmax 57, ΔTmax 66, Imax 6.4, Vmax 14.4).
// ============================================================================================
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "golden.hpp"
#include "tec.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

cryo::TecStageSpec tec1_12706(double current) {
  cryo::TecStageSpec s;
  s.qMax = 57;
  s.dtMax = 66;
  s.iMax = 6.4;
  s.vMax = 14.4;
  s.thRef = 300;
  s.current = current;
  return s;
}

bool hasCode(const std::vector<cryo::SimWarning>& ws, const std::string& code) {
  for (const auto& w : ws)
    if (w.code == code) return true;
  return false;
}

cryo::PlateSimInput e0Input(const cryo::TecStageSpec& tec, double power) {
  cryo::PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.006});
  in.voxelSize = 0.002;
  in.material.k = 400;
  in.material.name = "Cu";
  in.hCoolant = 5000;
  in.Tcoolant = 300;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  cryo::HeatSourceRect die;
  die.x = 0.005;
  die.y = 0.005;
  die.w = 0.01;
  die.d = 0.01;
  die.power = power;
  die.label = "die";
  die.tec = tec;
  in.load.sources = {die};
  return in;
}

cryo::PlateSimInput dryiceTecInput(double current) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateBathPot();
  in.voxelSize = 0.002;
  in.material.k = 390;
  in.material.name = "copper";
  in.hCoolant = 0;
  in.Tcoolant = 194.7;
  in.wettedMode = cryo::WettedMode::Bath;
  cryo::BathSpec b;
  b.family = cryo::BathFamily::NaturalConvection;
  b.fluid = "IPA";
  b.bathTemp = 194.7;
  b.poured.volumeM3 = 7e-6;
  cryo::PortBox seal;
  seal.min = {0.006, 0.006, 0.0225};
  seal.max = {0.034, 0.034, 0.05};
  b.seal = seal;
  in.bath = b;
  cryo::HeatSourceRect die;
  die.x = 0.014;
  die.y = 0.014;
  die.w = 0.012;
  die.d = 0.012;
  die.power = 4;
  die.label = "die";
  die.tec = tec1_12706(current);
  in.load.sources = {die};
  return in;
}

constexpr double REL = 1e-9;  // native↔web parity tolerance (fp-strict f64)
bool close(double a, double b) { return std::abs(a - b) <= REL * std::max(std::abs(b), 1.0); }

void testDerivation() {
  const cp::TecModule m = cp::deriveTecModule(tec1_12706(3));
  ct::check(close(m.alpha, 0.048), "derive: alpha = Vmax/Th");
  ct::check(close(m.R, 1.755), "derive: R");
  ct::check(close(m.K, 0.5445818181818183), "derive: K");
  ct::check(close(m.qMaxImplied, 56.2176), "derive: qMaxImplied");
  ct::check(!cp::tecDatasheetInconsistent(m), "derive: consistent with datasheet Qmax");
  // modules scale α,R,K linearly.
  cryo::TecStageSpec three = tec1_12706(3);
  three.modules = 3;
  const cp::TecModule m3 = cp::deriveTecModule(three);
  ct::check(close(m3.alpha, 3 * m.alpha) && close(m3.R, 3 * m.R) && close(m3.K, 3 * m.K),
            "derive: modules scale α,R,K");
}

void testColdSideAndRunaway() {
  const cp::TecModule m = cp::deriveTecModule(tec1_12706(3));
  const cp::TecColdSide c = cp::tecColdSide(m, 3, 20, 302);
  ct::check(c.Qc == 20 && c.Tc < 302, "cold-side: pumps Qdie, Tc below Th");
  ct::check(close(c.Qh - c.Qc, c.powerElec), "cold-side: Qh − Qc = P_elec");
  ct::check(c.COP.has_value() && close(*c.COP, c.Qc / c.powerElec), "cold-side: COP finite");
  const cp::TecColdSide off = cp::tecColdSide(m, 0, 20, 302);
  ct::check(!off.COP.has_value() && off.Tc > 302, "cold-side: I=0 ⇒ COP absent, no cooling");
  // runaway sign analysis (scalar).
  const cp::TecCoeff co = cp::tecCoefficients(m, 3, 20);
  const double Acrit = 1 / co.C;
  ct::check(!cp::directSolveBaseTemps({{Acrit * 0.5}}, {300}, {co.C}, {co.d}).runaway, "runaway: A·C<1 stable");
  ct::check(cp::directSolveBaseTemps({{Acrit * 1.001}}, {300}, {co.C}, {co.d}).runaway, "runaway: A·C>1 runaway");
  ct::check(cp::directSolveBaseTemps({{Acrit}}, {300}, {co.C}, {co.d}).runaway, "runaway: boundary is runaway");
}

void testE0Parity() {
  const cryo::PlateSimResult r = cp::simulatePlate(e0Input(tec1_12706(3), 20), std::nullopt);
  ct::check(r.ok && r.tecStages.has_value() && r.tecStages->size() == 1, "E0: tecStages present");
  const cryo::TecStageResult& s = (*r.tecStages)[0];
  // Native == web (src/engine/plate/tec/engine.test.ts captured values).
  ct::check(close(s.Tc, 286.40081749788163), "E0 parity: Tc");
  ct::check(close(s.Th, 310.9044224185287), "E0 parity: Th");
  ct::check(close(s.Qh, 39.32351910857318), "E0 parity: Qh");
  ct::check(close(s.powerElec, 19.32351910857318), "E0 parity: P_elec");
  ct::check(s.COP.has_value() && close(*s.COP, 1.0350081622103031), "E0 parity: COP");
  ct::check(r.provenance.has_value() && r.provenance->engineVersion == cryo::E7_TEC_ENGINE_VERSION,
            "E0: TEC provenance (engineVersion=E7_TEC)");
  ct::check(!hasCode(r.warnings, "TEC_THERMAL_RUNAWAY") && !hasCode(r.warnings, "TEC_NO_COOLING"),
            "E0: healthy point — no TEC honesty warnings");
}

void testFoldedBathParity() {
  const cryo::PlateSimResult r = cp::simulatePlate(dryiceTecInput(2), std::nullopt);
  ct::check(r.ok && r.tecStages.has_value(), "folded bath: converged + tecStages present");
  ct::check(!hasCode(r.warnings, "BATH_OUTER_NOT_CONVERGED") && !hasCode(r.warnings, "TEC_NOT_CONVERGED"),
            "folded bath: outer loop converged");
  const cryo::TecStageResult& s = (*r.tecStages)[0];
  ct::check(s.Tc < s.Th && s.Qc == 4, "folded bath: cooling, pumps die");
  ct::check(close(s.Tc, 216.35805583898747), "folded bath parity: Tc");
  ct::check(close(s.Th, 240.70769976359531), "folded bath parity: Th");
  ct::check(close(s.Qh, 13.357565816762353), "folded bath parity: Qh");
  ct::check(r.provenance.has_value() && r.provenance->engineVersion == cryo::E7_BATH_ENGINE_VERSION &&
                r.provenance->tecEngineVersion.has_value() &&
                *r.provenance->tecEngineVersion == cryo::E7_TEC_ENGINE_VERSION,
            "folded bath: bath engineVersion + TEC tecEngineVersion");
}

}  // namespace

int main() {
  testDerivation();
  testColdSideAndRunaway();
  testE0Parity();
  testFoldedBathParity();
  return ct::exitCode();
}
