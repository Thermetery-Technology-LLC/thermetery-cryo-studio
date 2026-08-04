// ============================================================================================
// props_parity_test — buildSatTable('R134a', …) against the R134a SatTable embedded in the
// native-owned couple reference fixture (native/tests/fixtures/modules/couple/
// couple-sample-plate-r134a.json → inputs.satTable).
//
// The fixture's satTable is the TS buildSatTable output for R134a over the E1 range
// [0.4·300000, 1.6·300000] = [120000, 480000] Pa, n = 128 (the inletPressure in the same fixture
// is 300000 Pa; RANGE_LO_FACTOR/HI_FACTOR = 0.4/1.6 from channelsPrep.ts; neither bound is
// clamped for R134a, so the grid endpoints come out at exactly 120000 / 480000 Pa — verified).
// Same CoolProp 6.6.0 both sides ⇒ every column knot-for-knot ~1e-9-class. Gate: <0.1% rel per
// column; Pcrit/Tcrit/molarMass <0.01%. The worst per-column relerr is printed for the report.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "test_util.hpp"

using nlohmann::json;

namespace {

std::string goldenPath() {
#ifdef CRYO_NATIVE_FIXTURES_DIR
  return std::string(CRYO_NATIVE_FIXTURES_DIR) +
         "/modules/couple/couple-sample-plate-r134a.json";
#else
  return "native/tests/fixtures/modules/couple/couple-sample-plate-r134a.json";
#endif
}

// Compare one column knot-for-knot; return the worst relative error found.
double compareColumn(const char* name, const std::vector<double>& got, const json& want,
                     double tol) {
  cryotest::check(got.size() == want.size(),
                  std::string(name) + " length " + std::to_string(got.size()) + " vs golden " +
                      std::to_string(want.size()));
  double worst = 0.0;
  const std::size_t n = std::min(got.size(), want.size());
  for (std::size_t i = 0; i < n; ++i) {
    const double w = want[i].get<double>();
    const double r = cryotest::relErr(got[i], w);
    if (r > worst) worst = r;
    if (!(r <= tol)) {
      cryotest::check(false, std::string(name) + "[" + std::to_string(i) + "]");
      std::printf("      got=%.17g want=%.17g relErr=%.3e\n", got[i], w, r);
    }
  }
  std::printf("  %-8s worst relErr = %.3e over %zu knots\n", name, worst, n);
  return worst;
}

}  // namespace

int main() {
  const std::string path = goldenPath();
  std::ifstream f(path);
  if (!f) {
    std::printf("props_parity_test: cannot open golden %s\n", path.c_str());
    return 2;
  }
  json doc;
  try {
    f >> doc;
  } catch (const std::exception& e) {
    std::printf("props_parity_test: JSON parse error: %s\n", e.what());
    return 2;
  }

  const json& st = doc.at("inputs").at("satTable");

  auto props = cryo::makeCoolPropBackend();

  // Build over the exact range the fixture encodes (see header comment).
  std::vector<cryo::SimWarning> warnings;
  cryo::SatTable table = cryo::buildSatTable(*props, "R134a", 120000.0, 480000.0, 128, warnings);

  cryotest::check(table.P.size() == 128,
                  "table has 128 knots (got " + std::to_string(table.P.size()) + ")");
  for (const auto& w : warnings) {
    std::printf("  [warn] %s: %s\n", w.code.c_str(), w.message.c_str());
  }

  const double kColTol = 1e-3;    // <0.1% per column knot.
  const double kScalarTol = 1e-4; // <0.01% for Pcrit/Tcrit/molarMass.

  double worst = 0.0;
  worst = std::max(worst, compareColumn("P", table.P, st.at("P"), kColTol));
  worst = std::max(worst, compareColumn("Tbubble", table.Tbubble, st.at("Tbubble"), kColTol));
  worst = std::max(worst, compareColumn("Tdew", table.Tdew, st.at("Tdew"), kColTol));
  worst = std::max(worst, compareColumn("hF", table.hF, st.at("hF"), kColTol));
  worst = std::max(worst, compareColumn("hG", table.hG, st.at("hG"), kColTol));
  worst = std::max(worst, compareColumn("rhoF", table.rhoF, st.at("rhoF"), kColTol));
  worst = std::max(worst, compareColumn("rhoG", table.rhoG, st.at("rhoG"), kColTol));
  worst = std::max(worst, compareColumn("muF", table.muF, st.at("muF"), kColTol));
  worst = std::max(worst, compareColumn("muG", table.muG, st.at("muG"), kColTol));
  worst = std::max(worst, compareColumn("kF", table.kF, st.at("kF"), kColTol));
  worst = std::max(worst, compareColumn("kG", table.kG, st.at("kG"), kColTol));
  worst = std::max(worst, compareColumn("cpF", table.cpF, st.at("cpF"), kColTol));
  worst = std::max(worst, compareColumn("cpG", table.cpG, st.at("cpG"), kColTol));
  worst = std::max(worst, compareColumn("sigma", table.sigma, st.at("sigma"), kColTol));

  cryotest::checkRel(table.Pcrit, st.at("Pcrit").get<double>(), kScalarTol, "Pcrit");
  cryotest::checkRel(table.Tcrit, st.at("Tcrit").get<double>(), kScalarTol, "Tcrit");
  cryotest::checkRel(table.molarMass, st.at("molarMass").get<double>(), kScalarTol, "molarMass");

  std::printf("  --- WORST column relErr across all columns = %.3e (tol %.1e) ---\n", worst,
              kColTol);
  std::printf("  Pcrit relErr=%.3e Tcrit relErr=%.3e molarMass relErr=%.3e\n",
              cryotest::relErr(table.Pcrit, st.at("Pcrit").get<double>()),
              cryotest::relErr(table.Tcrit, st.at("Tcrit").get<double>()),
              cryotest::relErr(table.molarMass, st.at("molarMass").get<double>()));

  // ---- D-E8γ-4: 'eos' column mode (real CoolProp, mirrors the web satTable.test.ts eos block) ----
  // R134a: 'eos' == 'full' byte-for-byte (transport valid) — no flag, no extra warning.
  {
    std::vector<cryo::SimWarning> wf, we;
    const cryo::SatTable full =
        cryo::buildSatTable(*props, "R134a", 120000.0, 480000.0, 128, wf, cryo::SatTableColumns::Full);
    const cryo::SatTable eos =
        cryo::buildSatTable(*props, "R134a", 120000.0, 480000.0, 128, we, cryo::SatTableColumns::Eos);
    cryotest::check(eos.P.size() == full.P.size(), "eos R134a: same row count as full");
    bool identical = eos.muF.size() == full.muF.size();
    for (std::size_t i = 0; identical && i < full.muF.size(); ++i)
      identical = eos.muF[i] == full.muF[i] && eos.muG[i] == full.muG[i] &&
                  eos.kF[i] == full.kF[i] && eos.kG[i] == full.kG[i] && eos.sigma[i] == full.sigma[i];
    cryotest::check(identical, "eos R134a: transport/sigma byte-identical to full");
    cryotest::check(!eos.transportValid.has_value(), "eos R134a: transportValid absent (valid)");
    cryotest::check(we.size() == wf.size(), "eos R134a: no extra warning vs full");
  }
  // R1150 (Ethylene): EOS-only — μ/k non-finite both phases (command-verified, coolprop 6.6.0).
  // 'eos' keeps every row, zero-fills the four transport columns, flags transportValid=false, and
  // emits ONE CHANNEL_PROPS_RANGE; the EOS/cp/sigma columns are usable (the R1150 flooded unblock).
  {
    std::vector<cryo::SimWarning> w;
    const cryo::SatTable eos = cryo::buildSatTable(*props, "R1150", 0.4 * 5.216e5, 1.6 * 5.216e5,
                                                   128, w, cryo::SatTableColumns::Eos);
    cryotest::check(!eos.P.empty(), "eos R1150: table built (EOS columns valid)");
    cryotest::check(eos.transportValid.has_value() && *eos.transportValid == false,
                    "eos R1150: transportValid = false");
    int range = 0;
    for (const auto& x : w)
      if (x.code == "CHANNEL_PROPS_RANGE") range++;
    cryotest::check(range == 1, "eos R1150: exactly one CHANNEL_PROPS_RANGE warning");
    bool zeros = true;
    for (double v : eos.muF) zeros = zeros && v == 0.0;
    for (double v : eos.muG) zeros = zeros && v == 0.0;
    for (double v : eos.kF) zeros = zeros && v == 0.0;
    for (double v : eos.kG) zeros = zeros && v == 0.0;
    cryotest::check(zeros, "eos R1150: transport columns zero-filled");
    bool eosFinite = !eos.Tdew.empty();
    for (double v : eos.Tdew) eosFinite = eosFinite && std::isfinite(v) && v > 150.0 && v < 300.0;
    for (double v : eos.sigma) eosFinite = eosFinite && std::isfinite(v);
    for (double v : eos.cpF) eosFinite = eosFinite && std::isfinite(v);
    cryotest::check(eosFinite, "eos R1150: EOS/cp/sigma columns finite and physical");
  }

  return cryotest::summary("props_parity_test");
}
