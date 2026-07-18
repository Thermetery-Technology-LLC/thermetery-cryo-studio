// ============================================================================================
// singlephase_golden_test — the E7β single-phase (waterblock) SYSTEM parity gate (delegated owner
// plate::singlephase_golden_test). The plate-sp-waterblock golden is solved through the native
// single-phase closure and gated against the web (wasm-cpu) oracle within the case's NATIVE_GATES.
//
// Single-phase uses CoolProp WATER, so the whole test is CRYO_BUILD_COOLPROP-gated (the simple
// case — the α split pattern exists if ever needed). The LiquidPropTable is built here from the
// case's liquidTableBuild band (the worker RANGE policy written out: n=64 linear T grid, tHi
// clamped below Tsat(P)) — a faithful mirror of buildLiquidPropTable — then inletEnthalpy is
// resolved off the low knot (prepareSinglePhaseRun's behavior). Registered UNCONDITIONALLY so the
// cryoparity delegated-owner→registered-ctest gate is satisfied; a CoolProp-off build skips.
// Authored by [S] independently of the port lane.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#ifdef CRYO_BUILD_COOLPROP
#include "cryo/props.hpp"  // makeCoolPropBackend, PropsAPI
#endif
#include "golden.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

#ifdef CRYO_BUILD_COOLPROP

cryo::PortRegion parsePortRegion(const json& r) {
  cryo::PortBox b;
  b.min = {r.at("min")[0].get<double>(), r.at("min")[1].get<double>(), r.at("min")[2].get<double>()};
  b.max = {r.at("max")[0].get<double>(), r.at("max")[1].get<double>(), r.at("max")[2].get<double>()};
  return b;
}

cryo::PlateSimInput buildInput(const json& in) {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();  // case generator: "samplePlate"
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = cryo::WettedMode::InternalChannels;
  const json& jc = in.at("channels");
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = jc.at("refrigerant").get<std::string>();
  spec.mdotTotal = jc.at("mdotTotal").get<double>();
  spec.inletPressure = jc.at("inletPressure").get<double>();
  spec.inletEnthalpy = jc.at("inletEnthalpy").get<double>();  // resolved from the table below
  spec.phase = cryo::ChannelPhase::SinglePhase;
  spec.inletTemperature = jc.at("inletTemperature").get<double>();
  spec.inlet = parsePortRegion(jc.at("inlet"));
  spec.outlet = parsePortRegion(jc.at("outlet"));
  if (jc.contains("maxOuterIterations")) spec.maxOuterIterations = jc.at("maxOuterIterations").get<int>();
  input.channels = spec;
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

// Mirror of buildLiquidPropTable (liquidTable.ts): n=64 linear T grid over [tLo, min(tHi, Tsat−0.5)],
// sampling H/D/V/L/C at (T, pressure) via CoolProp. LOSSY vs the source (review parity#3, recorded):
// it omits the lo>0 && hi>lo guard, the per-point PropsError row-drop, and the MIN_VALID_POINTS=4
// floor, and it consumes the case's `tHi` directly instead of re-deriving the worker RANGE policy.
// None of these can diverge on plate-sp-waterblock: Water over [300,310] at 2 bar has all 64 points
// valid (no PropsError), Tsat−0.5 = 392.5 K > 310 K (no clamp trim), and the case tHi is pinned to
// the worker policy by the guard in runSpCase — so this stays byte-equivalent on the shipped fixture.
cryo::LiquidPropTable buildLiquidTable(cryo::PropsAPI& props, const json& ltb) {
  const std::string fluid = ltb.at("fluid").get<std::string>();
  const double tLo = ltb.at("tLo").get<double>();
  const double tHi = ltb.at("tHi").get<double>();
  const double pressure = ltb.at("pressure").get<double>();
  const int n = 64;  // DEFAULT_N
  const double Tsat = props.props("T", "P", pressure, "Q", 0, fluid);
  const double lo = tLo;
  const double hi = std::min(tHi, Tsat - 0.5);
  cryo::LiquidPropTable t;
  t.fluid = fluid;
  t.pressure = pressure;
  t.Tsat = Tsat;
  for (int i = 0; i < n; ++i) {
    const double Ti = lo + (hi - lo) * i / (n - 1);
    t.T.push_back(Ti);
    t.h.push_back(props.props("H", "T", Ti, "P", pressure, fluid));
    t.rho.push_back(props.props("D", "T", Ti, "P", pressure, fluid));
    t.mu.push_back(props.props("V", "T", Ti, "P", pressure, fluid));
    t.k.push_back(props.props("L", "T", Ti, "P", pressure, fluid));
    t.cp.push_back(props.props("C", "T", Ti, "P", pressure, fluid));
  }
  return t;
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

void runSpCase(const std::string& caseId) {
  const json caseDoc = ct::loadSystemCase(caseId);
  const json& in = caseDoc.at("input");
  const json gates = caseDoc.at("toleranceGates").at("plate");
  const double dTmaxK = gates.at("dTmaxK").get<double>();
  const double rjcRelTol = gates.at("rjcRelTol").get<double>();
  const double mdotRelTol = gates.at("mdotRelTol").get<double>();

  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");

  cryo::PlateSimInput input = buildInput(in);
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  cryo::LiquidPropTable table = buildLiquidTable(*props, in.at("liquidTableBuild"));
  // Resolve inletTemperature → inletEnthalpy off the table's low knot (the worker prep behavior).
  input.channels->inletEnthalpy = table.h.front();

  // parity#3 guard: pin that the case's liquidTableBuild band = the worker RANGE policy
  // (channelsPrep.ts:237) tHi = Tin + max(SP_MIN_SPAN_K=10, SP_RANGE_MARGIN=1.5·ΔT_adiabatic), so the
  // lossy re-derivation above cannot silently couple to a hand-tuned tHi. On this fixture the 10 K
  // floor dominates (1.5·2.39 ≈ 3.6 < 10) and the full 64-point band computes with no clamp trim.
  {
    const json& ltb = in.at("liquidTableBuild");
    const double tLo = ltb.at("tLo").get<double>();
    const double tHiCase = ltb.at("tHi").get<double>();
    const double pressure = ltb.at("pressure").get<double>();
    const std::string fluid = ltb.at("fluid").get<std::string>();
    double totalPower = 0;
    for (const cryo::HeatSourceRect& s : input.load.sources)
      if (s.power > 0) totalPower += s.power;
    const double cpIn = props->props("C", "T", tLo, "P", pressure, fluid);
    const double dTest =
        (input.channels->mdotTotal > 0 && cpIn > 0) ? totalPower / (input.channels->mdotTotal * cpIn) : 0.0;
    const double tHiPolicy = tLo + std::max(10.0, 1.5 * dTest);
    ct::check(std::abs(tHiCase - tHiPolicy) < 1e-9,
              caseId + ": liquidTableBuild band = worker RANGE policy",
              "case tHi=" + std::to_string(tHiCase) + " policy=" + std::to_string(tHiPolicy));
    ct::check(table.T.size() == 64 && std::abs(table.T.back() - std::min(tHiCase, table.Tsat - 0.5)) < 1e-9,
              caseId + ": full 64-point band, no clamp trim");
  }

  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt, nullptr, {}, table);

  // System-level gates vs the web oracle.
  ct::check(r.ok == ex.at("ok").get<bool>(), caseId + ": ok");
  ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= dTmaxK, caseId + ": Tmax dTmaxK",
            "native=" + std::to_string(r.Tmax) + " web=" + std::to_string(ex.at("Tmax").get<double>()));
  ct::check(std::abs(r.TbaseAvg - ex.at("TbaseAvg").get<double>()) <= dTmaxK,
            caseId + ": TbaseAvg dTmaxK",
            "native=" + std::to_string(r.TbaseAvg) + " web=" + std::to_string(ex.at("TbaseAvg").get<double>()));
  ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), rjcRelTol), caseId + ": Rjc rjcRelTol",
            "native=" + std::to_string(r.Rjc) + " web=" + std::to_string(ex.at("Rjc").get<double>()));

  // Warning-code multiset (codes only; message text excluded).
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings) actW.emplace_back(w.code, std::string());
  for (const json& c : exWrap.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());

  // Single-phase channel-result parity (D-E7-10).
  ct::check(r.channels.has_value(), caseId + ": channels present");
  ct::check(ex.contains("channels") && !ex.at("channels").is_null(), caseId + ": web carries channels");
  if (r.channels.has_value() && ex.contains("channels")) {
    const cryo::PlateChannelsResult& ch = *r.channels;
    const json& ec = ex.at("channels");
    ct::check(ch.phase.has_value() && *ch.phase == cryo::ChannelPhase::SinglePhase,
              caseId + ": channels.phase == singlePhase");
    ct::check(ec.value("phase", std::string()) == "singlePhase", caseId + ": web channels.phase");
    // The meaningful single-phase output: mixed exit temperature (temperature scale ⇒ dTmaxK).
    ct::check(ch.mixedExitTemperature.has_value(), caseId + ": mixedExitTemperature present");
    if (ch.mixedExitTemperature.has_value() && ec.contains("mixedExitTemperature")) {
      const double e = ec.at("mixedExitTemperature").get<double>();
      ct::check(std::abs(*ch.mixedExitTemperature - e) <= dTmaxK, caseId + ": mixedExitTemperature",
                "native=" + std::to_string(*ch.mixedExitTemperature) + " web=" + std::to_string(e));
    }
    ct::check(std::abs(ch.mixedExitSuperheat - ec.at("mixedExitSuperheat").get<double>()) <= 1e-9,
              caseId + ": mixedExitSuperheat == 0");
    // Per-channel ṁ (mdotRelTol) + exitQuality null (single-phase signal).
    const json& ecc = ec.at("channels");
    ct::check(ch.channels.size() == ecc.size(), caseId + ": channel count");
    for (std::size_t i = 0; i < ch.channels.size() && i < ecc.size(); ++i) {
      const cryo::ChannelResult& c = ch.channels[i];
      const json& e = ecc[i];
      ct::check(relOk(c.mdot, e.at("mdot").get<double>(), mdotRelTol),
                caseId + ": ch" + std::to_string(i) + ".mdot",
                "native=" + std::to_string(c.mdot) + " web=" + std::to_string(e.at("mdot").get<double>()));
      ct::check(relOk(c.dP, e.at("dP").get<double>(), 1e-2), caseId + ": ch" + std::to_string(i) + ".dP",
                "native=" + std::to_string(c.dP) + " web=" + std::to_string(e.at("dP").get<double>()));
      ct::check(!c.exitQuality.has_value() && e.at("exitQuality").is_null(),
                caseId + ": ch" + std::to_string(i) + ".exitQuality null");
      ct::check(c.phase.has_value() && *c.phase == cryo::ChannelPhase::SinglePhase,
                caseId + ": ch" + std::to_string(i) + ".phase singlePhase");
    }
  }
}

#endif  // CRYO_BUILD_COOLPROP

}  // namespace

int main() {
#ifdef CRYO_BUILD_COOLPROP
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("plate::singlephase_golden_test");
  ct::check(!cases.empty(), "native ownership assigns plate::singlephase_golden_test at least one case");
  for (const std::string& caseId : cases) runSpCase(caseId);
  return ct::exitCode();
#else
  std::printf("  plate::singlephase_golden_test: skipping (single-phase needs a CoolProp Water "
              "table; CoolProp-off build)\n");
  return 0;
#endif
}
