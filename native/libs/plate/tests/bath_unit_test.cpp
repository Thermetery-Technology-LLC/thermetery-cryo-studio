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

}  // namespace

int main() {
  testPouredAmbiguous();
  testIpaPropsRangePush();
  testOuterNotConvergedMessage();
  return ct::exitCode();
}
