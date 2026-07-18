// ============================================================================================
// bath_golden_test — the E7α bath-family SYSTEM parity gate (delegated owner plate::bath_golden_test).
// The three bath goldens (plate-bath-ln2-pot / -overdriven / -dryice) are solved through the
// native bath closure and gated against the web (wasm-cpu) oracle within each case's NATIVE_GATES:
//   - nucleatePool cases build a CoolProp NITROGEN saturation table from satTableBuild (the worker
//     RANGE policy 0.4·P..1.6·P, n=128 — identical to the flooded/e1 coolprop clauses);
//   - the naturalConvection case uses the native IPA liquid-table twin (bath_ipa_props).
// Also pins the embedded IPA-table parity (review F8): the native ipaLiquidStateAt table equals the
// web bath/ipaProps.ts node arrays value-for-value. Authored by [S] independently of the port lane.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "bath_ipa_props.hpp"   // ipaLiquidStateAt, ipaInBand (plate src include path)
#include "bath_sat_table.hpp"   // bathSatTableFor (E7ε embedded Novec 649 table)
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#ifdef CRYO_BUILD_COOLPROP
#include "cryo/props.hpp"  // makeCoolPropBackend, buildSatTable (only the nucleatePool Nitrogen path)
#endif
#include "golden.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

cryo::PortRegion parsePortRegion(const json& r) {
  if (r.at("shape").get<std::string>() == "sphere") {
    cryo::PortSphere s;
    s.center = {r.at("center")[0].get<double>(), r.at("center")[1].get<double>(),
                r.at("center")[2].get<double>()};
    s.radius = r.at("radius").get<double>();
    return s;
  }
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

cryo::BathSpec buildBathSpec(const json& jb) {
  cryo::BathSpec b;
  const std::string fam = jb.at("family").get<std::string>();
  b.family = fam == "naturalConvection" ? cryo::BathFamily::NaturalConvection
                                        : cryo::BathFamily::NucleatePool;
  b.fluid = jb.at("fluid").get<std::string>();
  if (jb.contains("loop"))  // E7ε (D-E7-22): absent ⇒ open (byte-identical to the pre-ε goldens).
    b.loop = jb.at("loop").get<std::string>() == "closed" ? cryo::BathLoop::Closed : cryo::BathLoop::Open;
  if (jb.contains("pressure")) b.pressure = jb.at("pressure").get<double>();
  if (jb.contains("bathTemp")) b.bathTemp = jb.at("bathTemp").get<double>();
  const json& jp = jb.at("poured");
  if (jp.contains("volumeM3")) b.poured.volumeM3 = jp.at("volumeM3").get<double>();
  if (jp.contains("massKg")) b.poured.massKg = jp.at("massKg").get<double>();
  b.seal = parsePortRegion(jb.at("seal"));
  return b;
}

cryo::PlateSimInput buildInput(const json& in) {
  cryo::PlateSimInput input;
  input.mesh = cp::generateBathPot();  // the E7α pot geometry (case generator: "bathPot")
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = parseWettedMode(in.at("wettedMode").get<std::string>());
  input.bath = buildBathSpec(in.at("bath"));
  for (const json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>();
    r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>();
    r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    if (src.contains("label")) r.label = src.at("label").get<std::string>();
    input.load.sources.push_back(r);
  }
  return input;
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

// Present-IFF + toleranced comparison of one optional BathResult scalar vs the web oracle's bath
// block. rel/abs are OR'd (either passing counts): |a−e| ≤ abs OR relOk(a,e,rel).
void checkOpt(const std::string& caseId, const std::string& key, const json& exBath,
              const std::optional<double>& actual, double rel, double abs) {
  const bool webHas = exBath.contains(key) && !exBath.at(key).is_null();
  ct::check(webHas == actual.has_value(),
            caseId + ": bath." + key + " present-IFF (web=" + std::to_string(webHas) +
                " native=" + std::to_string(actual.has_value()) + ")");
  if (webHas && actual.has_value()) {
    const double e = exBath.at(key).get<double>();
    const bool ok = std::abs(*actual - e) <= abs || relOk(*actual, e, rel);
    ct::check(ok, caseId + ": bath." + key,
              "native=" + std::to_string(*actual) + " web=" + std::to_string(e));
  }
}

void runBathCase(const std::string& caseId) {
  const json caseDoc = ct::loadSystemCase(caseId);
  const json& in = caseDoc.at("input");
  const json gates = caseDoc.at("toleranceGates").at("plate");
  const double dTmaxK = gates.at("dTmaxK").get<double>();
  const double rjcRelTol = gates.at("rjcRelTol").get<double>();

  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");

  const cryo::PlateSimInput input = buildInput(in);

  // A CoolProp-source nucleatePool case (satTableBuild present: Nitrogen / Water) builds a CoolProp
  // table over the case range; an embedded-table case (E7ε Novec 649 — no satTableBuild) takes no
  // table (simulatePlate wires the embedded BathSatTable, CoolProp-free); the naturalConvection
  // (dry-ice) case takes no table (native IPA twin is internal to bath.cpp).
  // Split gating (review contracts#7): in a CoolProp-off build a CoolProp-source case is skipped —
  // the dry-ice case, the E7ε Novec-embedded case, and checkIpaTableParity still gate that path.
  std::optional<cryo::SatTable> table;
  if (input.bath->family == cryo::BathFamily::NucleatePool && in.contains("satTableBuild")) {
#ifdef CRYO_BUILD_COOLPROP
    const json& stb = in.at("satTableBuild");
    std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    std::vector<cryo::SimWarning> tblWarnings;
    table = cryo::buildSatTable(*props, stb.at("fluid").get<std::string>(),
                                stb.at("pLo").get<double>(), stb.at("pHi").get<double>(), 128,
                                tblWarnings);
#else
    std::printf("  plate::bath_golden_test: skipping %s (nucleatePool CoolProp fluid needs a "
                "saturation table; CoolProp-off build)\n",
                caseId.c_str());
    return;
#endif
  }

  const cryo::PlateSimResult r = cp::simulatePlate(input, table);

  // System-level gates vs the web oracle.
  ct::check(r.ok == ex.at("ok").get<bool>(), caseId + ": ok");
  ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= dTmaxK, caseId + ": Tmax dTmaxK",
            "native=" + std::to_string(r.Tmax) + " web=" + std::to_string(ex.at("Tmax").get<double>()));
  ct::check(std::abs(r.TbaseAvg - ex.at("TbaseAvg").get<double>()) <= dTmaxK,
            caseId + ": TbaseAvg dTmaxK",
            "native=" + std::to_string(r.TbaseAvg) + " web=" + std::to_string(ex.at("TbaseAvg").get<double>()));
  ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), rjcRelTol), caseId + ": Rjc rjcRelTol",
            "native=" + std::to_string(r.Rjc) + " web=" + std::to_string(ex.at("Rjc").get<double>()));

  // Warning-code multiset vs the web oracle (order-normalized; message text excluded — the
  // byte-copied templates are report-only). Codes only (severity blanked both sides), like flooded.
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings) actW.emplace_back(w.code, std::string());
  for (const json& c : exWrap.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());

  // Bath readouts parity (present-IFF the web oracle, D-E7-7/D-E7-21).
  ct::check(r.bath.has_value(), caseId + ": bath result present");
  ct::check(ex.contains("bath") && !ex.at("bath").is_null(), caseId + ": web expected carries bath");
  if (r.bath.has_value() && ex.contains("bath")) {
    const json& eb = ex.at("bath");
    const cryo::BathResult& b = *r.bath;
    ct::check(std::string(cryo::toString(b.family)) == eb.at("family").get<std::string>(),
              caseId + ": bath.family");
    // Fill geometry: the level/area come from the pure poured→level bisection (no CG), so they
    // are byte-tight except for the CoolProp-ρ conversion of a poured MASS (nucleatePool); a
    // little abs slack absorbs that.
    ct::check(std::abs(b.levelFraction - eb.at("levelFraction").get<double>()) <= 1e-3,
              caseId + ": bath.levelFraction",
              "native=" + std::to_string(b.levelFraction) +
                  " web=" + std::to_string(eb.at("levelFraction").get<double>()));
    ct::check(relOk(b.levelHeightM, eb.at("levelHeightM").get<double>(), 1e-3),
              caseId + ": bath.levelHeightM");
    ct::check(relOk(b.submergedArea, eb.at("submergedArea").get<double>(), 2e-3),
              caseId + ": bath.submergedArea");
    // poolDuty closes on the applied load — tight; the derived scalars couple to the field, gated
    // like the flooded masses (5e-3 rel), CHF/superheat at the temperature/rjc scale.
    ct::check(relOk(b.poolDuty, eb.at("poolDuty").get<double>(), 1e-3), caseId + ": bath.poolDuty",
              "native=" + std::to_string(b.poolDuty) +
                  " web=" + std::to_string(eb.at("poolDuty").get<double>()));
    checkOpt(caseId, "boiloffKgS", eb, b.boiloffKgS, 5e-3, 0.0);
    checkOpt(caseId, "boiloffLh", eb, b.boiloffLh, 5e-3, 0.0);
    checkOpt(caseId, "timeToDryS", eb, b.timeToDryS, 5e-3, 0.0);
    checkOpt(caseId, "chfRatio", eb, b.chfRatio, 5e-3, 0.0);
    checkOpt(caseId, "peakWallSuperheat", eb, b.peakWallSuperheat, 0.0, 1e-2);
    checkOpt(caseId, "Tbath", eb, b.Tbath, 0.0, 1e-6);
  }
}

// review F8 — embedded IPA-table parity: the native ipaLiquidStateAt table equals the web
// bath/ipaProps.ts node arrays value-for-value (both are the same literal doubles, so ==). At a
// node temperature the interpolation returns that node's value exactly, so this pins the table
// content 1:1 across the engines without depending on the golden solve.
void checkIpaTableParity() {
  const std::vector<double> T = {184, 195, 210, 230, 250, 270, 290, 300};
  const std::vector<double> rho = {881.5, 872.8, 860.6, 844.0, 826.8, 809.0, 790.3, 780.6};
  const std::vector<double> mu = {0.34, 0.16, 0.06, 0.022, 0.0095, 0.0047, 0.0026, 0.00195};
  const std::vector<double> k = {0.171, 0.168, 0.164, 0.158, 0.152, 0.145, 0.138, 0.134};
  const std::vector<double> cpv = {1830, 1880, 1960, 2080, 2210, 2360, 2560, 2670};
  const std::vector<double> beta = {0.000897, 0.000921, 0.000956, 0.001001,
                                    0.001058, 0.001128, 0.001198, 0.001243};
  for (std::size_t i = 0; i < T.size(); ++i) {
    const cp::BathLiquidState s = cp::ipaLiquidStateAt(T[i]);
    ct::check(s.rho == rho[i], "ipa table rho@" + std::to_string(static_cast<int>(T[i])));
    ct::check(s.mu == mu[i], "ipa table mu@" + std::to_string(static_cast<int>(T[i])));
    ct::check(s.k == k[i], "ipa table k@" + std::to_string(static_cast<int>(T[i])));
    ct::check(s.cp == cpv[i], "ipa table cp@" + std::to_string(static_cast<int>(T[i])));
    ct::check(s.beta == beta[i], "ipa table beta@" + std::to_string(static_cast<int>(T[i])));
  }
  // Band edges + edge clamp.
  ct::check(cp::ipaInBand(184) && cp::ipaInBand(300), "ipa band includes edges");
  ct::check(!cp::ipaInBand(183.9) && !cp::ipaInBand(300.1), "ipa band excludes outside");
  ct::check(cp::ipaLiquidStateAt(150).rho == rho.front(), "ipa clamps below band to first node");
  ct::check(cp::ipaLiquidStateAt(350).rho == rho.back(), "ipa clamps above band to last node");
}

// E7ε — embedded Novec 649 BathSatTable parity (the checkIpaTableParity precedent): the native
// bath_sat_table.cpp node arrays equal the web bath/bathSatTable.ts values (same literal doubles,
// CoolProp 6.6.0 HEOS EOS). 101325 Pa is node index 3; σ/transport are 0 (unavailable in build).
void checkNovecTableParity() {
  const std::optional<cryo::SatTable> t = cp::bathSatTableFor("Novec649");
  ct::check(t.has_value(), "novec embedded table present");
  ct::check(!cp::bathSatTableFor("Water").has_value(), "water is not an embedded-table fluid");
  if (!t.has_value()) return;
  ct::check(t->molarMass == 0.3160438, "novec table molarMass");
  ct::check(t->Pcrit == 1869027.1118194854, "novec table Pcrit");
  // Node index 3 = 101325 Pa (the closed golden's exact node).
  ct::check(t->P[3] == 101325, "novec table P[3]");
  ct::check(t->Tdew[3] == 322.2016497282918, "novec table Tsat@101325");
  ct::check(t->rhoF[3] == 1526.968063011764, "novec table rhoF@101325");
  ct::check(t->rhoG[3] == 12.777965762320946, "novec table rhoG@101325");
  ct::check(t->hG[3] - t->hF[3] == 342097.68991456064 - 254150.15538383342, "novec table hfg@101325");
  ct::check(t->sigma[3] == 0 && t->muF[3] == 0 && t->kF[3] == 0,
            "novec table transport + surface tension are 0 (unavailable in this build)");
}

}  // namespace

int main() {
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("plate::bath_golden_test");
  ct::check(!cases.empty(), "native ownership assigns plate::bath_golden_test at least one case");
  for (const std::string& caseId : cases) runBathCase(caseId);
  checkIpaTableParity();
  checkNovecTableParity();
  return ct::exitCode();
}
