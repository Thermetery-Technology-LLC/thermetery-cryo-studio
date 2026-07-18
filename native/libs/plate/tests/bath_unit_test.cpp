// ============================================================================================
// bath_unit_test — E7α bath off-nominal / honesty-warning native coverage (review contracts#2/#3/#4,
// parity#2). The three bath goldens converge in-band, so the native emission of the edge/honesty
// codes below is otherwise gated by NO native test — the web engine covers them but the native
// twin's transliteration was dark. These are the native mirrors of the sharpest web unit cases:
//   * BATH_POURED_AMBIGUOUS — the native BathPoured keeps TWO optionals (unlike the web discriminated
//     union), so "both set" is native-reachable; assert volume wins + the warning (contracts#2).
//   * BATH_IPA_PROPS_RANGE  — the decorate push (film-T out of band) mirrored from the web
//     outputs.test.ts unit case (contracts#4 / parity#2 self-flag 2).
//   * BATH_OUTER_NOT_CONVERGED — byte-pinned message factory + the native toExponential(2) mirror,
//     the flooded floodedOuterNotConverged precedent (contracts#3 / parity#2).
// COOLPROP-FREE: naturalConvection uses the internal IPA table, the decorate/factory paths are pure.
// ============================================================================================
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "bath.hpp"  // decorateBathResult, bathOuterNotConverged, BathSolveReadouts (plate src path)
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

// The dry-ice pot preset (matches validation/golden/cases/plate-bath-dryice.json), parameterized on
// the poured amount so the ambiguous (both-optionals-set) path can be driven.
cryo::PlateSimInput dryiceInput(std::optional<double> volumeM3, std::optional<double> massKg) {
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
  if (volumeM3) b.poured.volumeM3 = *volumeM3;
  if (massKg) b.poured.massKg = *massKg;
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
  in.load.sources.push_back(die);
  return in;
}

bool hasCode(const std::vector<cryo::SimWarning>& warnings, const std::string& code) {
  for (const cryo::SimWarning& w : warnings) {
    if (w.code == code) return true;
  }
  return false;
}

std::string messageOf(const std::vector<cryo::SimWarning>& warnings, const std::string& code) {
  for (const cryo::SimWarning& w : warnings) {
    if (w.code == code) return w.message;
  }
  return "";
}

// E7ε nucleatePool decoration fixture (mirror of matrix.test.ts nucleateReadouts).
cp::BathSolveReadouts nucleateReadouts() {
  cp::BathSolveReadouts r;
  r.family = cryo::BathFamily::NucleatePool;
  r.levelFraction = 0.5;
  r.levelHeightM = 0.004;
  r.submergedArea = 1e-4;
  r.poolDuty = 80;
  r.mPoured = 0.001;
  r.rhoLiq = 807;
  r.Tsat = 77.4;
  r.hfg = 199000;
  r.peakWallSuperheat = 5;
  r.peakQpp = 5e4;
  r.qCHF = 1e5;
  r.pressurePa = 101325;
  r.pr = 0.03;
  r.loopClosed = false;
  return r;
}

// A Novec 649 nucleatePool pot (embedded BathSatTable ⇒ COOLPROP-FREE), parameterized on pressure
// + loop so the ε.1 matrix / floor / condenser paths run natively without a CoolProp table.
cryo::PlateSimInput novecInput(double pressure, std::optional<cryo::BathLoop> loop) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateBathPot();
  in.voxelSize = 0.002;
  in.material.k = 390;
  in.material.name = "copper";
  in.hCoolant = 0;
  in.Tcoolant = 322;
  in.wettedMode = cryo::WettedMode::Bath;
  cryo::BathSpec b;
  b.family = cryo::BathFamily::NucleatePool;
  b.fluid = "Novec649";
  b.pressure = pressure;
  if (loop) b.loop = *loop;
  b.poured.massKg = 0.02;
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
  die.power = 20;
  die.label = "die";
  in.load.sources.push_back(die);
  return in;
}

// contracts#2 — BATH_POURED_AMBIGUOUS: the native two-optionals struct lets both a volume AND a mass
// be set (the precise divergence surface the web discriminated union prevents). Volume must win and
// the warning must fire — a native tie-break slip or a dropped emit would ship parity-green.
void testPouredAmbiguous() {
  const cryo::PlateSimResult ref = cp::simulatePlate(dryiceInput(7e-6, std::nullopt), std::nullopt);
  ct::check(ref.ok, "poured-ambiguous: volume-only reference solves");

  // Both set — a DIFFERENT mass than the volume implies, so a mass-win would move the level.
  const cryo::PlateSimResult r = cp::simulatePlate(dryiceInput(7e-6, 0.05), std::nullopt);
  ct::check(r.ok, "poured-ambiguous: both-set solves");
  ct::check(hasCode(r.warnings, "BATH_POURED_AMBIGUOUS"),
            "poured-ambiguous: BATH_POURED_AMBIGUOUS emitted");
  ct::check(r.bath.has_value() && ref.bath.has_value(), "poured-ambiguous: bath result present");
  if (r.bath.has_value() && ref.bath.has_value()) {
    // Volume wins ⇒ identical fill level to the volume-only solve (the level bisection is pure).
    ct::check(std::abs(r.bath->levelFraction - ref.bath->levelFraction) <= 1e-12,
              "poured-ambiguous: volume wins (level == volume-only)",
              "both=" + std::to_string(r.bath->levelFraction) +
                  " volOnly=" + std::to_string(ref.bath->levelFraction));
  }
}

// contracts#4 / parity#2 self-flag 2 — BATH_IPA_PROPS_RANGE decorate push: when a submerged-face
// film-T left the IPA band (ipaFilmTOutOfBand transient), decorate emits the range code BEFORE the
// slurry caveat. Guards against a dropped push or an inverted band check on the native side.
void testIpaPropsRangePush() {
  cp::BathSolveReadouts r;
  r.family = cryo::BathFamily::NaturalConvection;
  r.levelFraction = 0.5;
  r.levelHeightM = 0.004;
  r.submergedArea = 1e-4;
  r.poolDuty = 60;
  r.mPoured = 0.001;
  r.rhoLiq = 800;
  r.Tbath = 194.7;
  r.ipaFilmTOutOfBand = true;

  const cp::BathDecoration d = cp::decorateBathResult(r);
  std::vector<std::string> codes;
  for (const cryo::SimWarning& w : d.warnings) codes.push_back(w.code);
  ct::check(codes.size() == 2 && codes[0] == "BATH_IPA_PROPS_RANGE" &&
                codes[1] == "BATH_SLURRY_UNCERTAINTY",
            "ipa-props-range: emitted before the slurry caveat");

  // In band ⇒ only the slurry caveat (pins the guard is not inverted).
  r.ipaFilmTOutOfBand = false;
  const cp::BathDecoration d2 = cp::decorateBathResult(r);
  ct::check(!hasCode(d2.warnings, "BATH_IPA_PROPS_RANGE"),
            "ipa-props-range: absent when the film-T stays in band");
}

// contracts#3 / parity#2 — BATH_OUTER_NOT_CONVERGED byte-pinned message + the native toExponential(2)
// mirror (bath.cpp), the flooded floodedOuterNotConverged message-parity precedent.
void testOuterNotConvergedMessage() {
  const cryo::SimWarning w = cp::bathOuterNotConverged(0.23, 12);
  ct::check(w.code == "BATH_OUTER_NOT_CONVERGED", "outer-not-converged: code");
  ct::check(
      w.message ==
          "bath: outer CHT loop did not converge after 12 iterations (wall-field residual 2.30e-1 "
          "K) — reporting the best-iterate fallback rather than a converged solution.",
      "outer-not-converged: byte-pinned message + toExponential(2) mirror", w.message);
}

// E7ε — the D-E7-24-rev pressure-semantics matrix in decorateBathResult, with the byte-pinned
// parameterized messages (toFixed / toExponential mirror). The α slot holds exactly one caveat.
void testMatrixDecoration() {
  // open + P ∈ [95,110] kPa ⇒ BATH_OPEN_ATMOSPHERE (the pre-ε goldens' slot).
  auto open = cp::decorateBathResult(nucleateReadouts());
  ct::check(!open.warnings.empty() && open.warnings[0].code == "BATH_OPEN_ATMOSPHERE",
            "matrix: open @ 101325 ⇒ BATH_OPEN_ATMOSPHERE first");

  // open + P < 95 kPa ⇒ BATH_SUBAMBIENT_PUMPED (byte-pinned message with toFixed(kPa,2)).
  cp::BathSolveReadouts sub = nucleateReadouts();
  sub.pressurePa = 5000;
  sub.pr = 2.3e-4;
  auto subDec = cp::decorateBathResult(sub);
  ct::check(hasCode(subDec.warnings, "BATH_SUBAMBIENT_PUMPED") &&
                !hasCode(subDec.warnings, "BATH_OPEN_ATMOSPHERE"),
            "matrix: sub-ambient replaces open-atmosphere");
  ct::check(messageOf(subDec.warnings, "BATH_SUBAMBIENT_PUMPED") ==
                "sub-ambient pot (5.00 kPa): a sealed, pump-evacuated pool — boil-off leaves "
                "through the vacuum pump. The pressure is a quasi-static boundary; pump capacity "
                "is not modeled.",
            "matrix: BATH_SUBAMBIENT_PUMPED byte-pinned message",
            messageOf(subDec.warnings, "BATH_SUBAMBIENT_PUMPED"));
  // pr < COOPER_PR_FLOOR ⇒ BATH_LOWPR_COOPER (byte-pinned toExponential(2)).
  ct::check(messageOf(subDec.warnings, "BATH_LOWPR_COOPER") ==
                "nucleate pool: reduced pressure pr = 2.30e-4 is below the Cooper correlation "
                "floor (1.00e-3) — the boiling coefficient is an extrapolation below the fitted "
                "database and is reported as such.",
            "matrix: BATH_LOWPR_COOPER byte-pinned message",
            messageOf(subDec.warnings, "BATH_LOWPR_COOPER"));

  // open + P > 110 kPa ⇒ BATH_PRESSURIZED.
  cp::BathSolveReadouts hi = nucleateReadouts();
  hi.pressurePa = 200000;
  auto hiDec = cp::decorateBathResult(hi);
  ct::check(messageOf(hiDec.warnings, "BATH_PRESSURIZED") ==
                "pressurized pot (200.00 kPa): a sealed vessel above atmospheric pressure — the "
                "saturation state follows the elevated pressure.",
            "matrix: BATH_PRESSURIZED byte-pinned message",
            messageOf(hiDec.warnings, "BATH_PRESSURIZED"));

  // closed ⇒ BATH_CONDENSER_ASSUMED; time-to-dry ABSENT; boil-off (vapor-gen) kept.
  cp::BathSolveReadouts closed = nucleateReadouts();
  closed.loopClosed = true;
  auto closedDec = cp::decorateBathResult(closed);
  ct::check(hasCode(closedDec.warnings, "BATH_CONDENSER_ASSUMED") &&
                !hasCode(closedDec.warnings, "BATH_OPEN_ATMOSPHERE"),
            "matrix: closed ⇒ condenser, open-atmosphere suppressed");
  ct::check(!closedDec.result.timeToDryS.has_value(), "matrix: closed ⇒ timeToDry ABSENT");
  ct::check(closedDec.result.boiloffKgS.has_value(), "matrix: closed ⇒ boil-off (vapor-gen) kept");
}

// E7ε — the loop-invalid + fluid-floor REFUSALS + near-floor caveat, driven end-to-end through the
// Novec 649 embedded table (CoolProp-free), plus the closed-loop condenser decoration on a solve.
void testEpsilonRefusalsAndCondenser() {
  // closed + naturalConvection ⇒ BATH_LOOP_INVALID, refused.
  cryo::PlateSimInput loopBad = dryiceInput(7e-6, std::nullopt);
  loopBad.bath->loop = cryo::BathLoop::Closed;
  const cryo::PlateSimResult rLoop = cp::simulatePlate(loopBad, std::nullopt);
  ct::check(hasCode(rLoop.warnings, "BATH_LOOP_INVALID") && !rLoop.bath.has_value(),
            "loop-invalid: closed+naturalConvection refused");

  // Novec P below the 40.53 kPa band floor ⇒ BATH_BELOW_FLUID_FLOOR, refused.
  const cryo::PlateSimResult rBelow =
      cp::simulatePlate(novecInput(30000, std::nullopt), std::nullopt);
  ct::check(hasCode(rBelow.warnings, "BATH_BELOW_FLUID_FLOOR") && !rBelow.bath.has_value(),
            "below-floor: Novec @ 30 kPa refused");
  ct::check(messageOf(rBelow.warnings, "BATH_BELOW_FLUID_FLOOR") ==
                "bath: pressure 30.000 kPa is below the Novec649 floor (40.530 kPa — freezing / "
                "end of tabulated data); the bath is not solved.",
            "below-floor: byte-pinned message", messageOf(rBelow.warnings, "BATH_BELOW_FLUID_FLOOR"));

  // Novec near-floor: 50 kPa is in the near band [40530, 60795) ⇒ BATH_NEAR_FLUID_FLOOR (info),
  // still solves — the one matrix row the native engine did not exercise (review contracts#2). Also
  // pins the TABLE-fluid "low end of the tabulated band" wording (not "freezing", review physics#3).
  const cryo::PlateSimResult rNear = cp::simulatePlate(novecInput(50000, std::nullopt), std::nullopt);
  ct::check(hasCode(rNear.warnings, "BATH_NEAR_FLUID_FLOOR") && rNear.bath.has_value(),
            "near-floor: Novec @ 50 kPa caveated + still solves");
  ct::check(messageOf(rNear.warnings, "BATH_NEAR_FLUID_FLOOR") ==
                "bath: pressure 50.000 kPa is close to the Novec649 floor (40.530 kPa) — the pool "
                "is near the low end of the tabulated band.",
            "near-floor: byte-pinned table-fluid wording (review physics#3)",
            messageOf(rNear.warnings, "BATH_NEAR_FLUID_FLOOR"));

  // Novec closed @ 101325 Pa ⇒ solves; BATH_CONDENSER_ASSUMED; timeToDry ABSENT; chfRatio ABSENT
  // (σ unavailable ⇒ Zuber CHF omitted). The ε closed-loop dielectric golden shape, natively.
  const cryo::PlateSimResult rClosed =
      cp::simulatePlate(novecInput(101325, cryo::BathLoop::Closed), std::nullopt);
  ct::check(rClosed.ok && rClosed.bath.has_value(), "novec-closed: solves");
  if (rClosed.bath.has_value()) {
    ct::check(hasCode(rClosed.warnings, "BATH_CONDENSER_ASSUMED"), "novec-closed: condenser caveat");
    ct::check(!rClosed.bath->timeToDryS.has_value(), "novec-closed: timeToDry ABSENT");
    ct::check(rClosed.bath->boiloffKgS.has_value(), "novec-closed: vapor-gen (boil-off) present");
    ct::check(!rClosed.bath->chfRatio.has_value(), "novec-closed: chfRatio ABSENT (no σ ⇒ no CHF)");
    // Novec M ≈ 316 g/mol > 200 ⇒ the generic Cooper molar-mass caveat fires (review physics#4).
    ct::check(hasCode(rClosed.warnings, "COOPER_RANGE"), "novec-closed: molar-mass COOPER_RANGE");
  }
}

}  // namespace

int main() {
  testPouredAmbiguous();
  testIpaPropsRangePush();
  testOuterNotConvergedMessage();
  testMatrixDecoration();
  testEpsilonRefusalsAndCondenser();
  return ct::exitCode();
}
