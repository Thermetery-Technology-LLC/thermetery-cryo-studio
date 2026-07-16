// ============================================================================================
// supercritical_golden_test — the E7ζ supercritical (sCO2) SYSTEM parity gate (delegated owner
// plate::supercritical_golden_test). The plate-sc-sco2 golden is solved through the native
// Jackson closure and gated against the web (wasm-cpu) oracle within the case's NATIVE_GATES.
//
// Supercritical uses CoolProp CO2 (R744), so the body is CRYO_BUILD_COOLPROP-gated (the sp
// pattern). The SupercriticalPropTable is built here via the EXACT build mirror
// (buildSupercriticalPropTable, scTable.cpp — the injected-ScPropsSource port of propTable.ts,
// NOT a lossy test-side re-expression: the refinement's node placement feeds every interpolation,
// the β parity#3 lesson) over the case's authored scTableBuild band, then inletEnthalpy is
// resolved off the low knot (prepareSupercriticalRun's behavior). Registered UNCONDITIONALLY so
// the cryoparity delegated-owner→registered-ctest gate is satisfied; a CoolProp-off build skips.
//
// Gate ζ extras pinned HERE (the closure-sensitive companion lives in the web gate test):
//   * Tpc(8 MPa) cross-checked against CoolProp DIRECTLY (an independent coarse argmax scan via
//     PropsSI, not the table's own scan) — ≈ 307.8 K;
//   * the ≥90% cp-capture assertion on the built table vs the CoolProp cp maximum;
//   * SC_EXPERIMENTAL present on the golden result (a supercritical solve produced it).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/channels/supercritical/scTable.hpp"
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
  spec.phase = cryo::ChannelPhase::Supercritical;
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

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

void runScCase(const std::string& caseId) {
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

  // R744 REFERENCE-STATE PIN (review physics#2 / contracts#6) — the NATIVE half of the cross-engine
  // pin (the web half is propTable.test.ts). The SBO deterioration criterion divides by the ABSOLUTE
  // enthalpy i_pc = h(Tpc,P), gated against Zhu 2019's 5.126e-4 constant (Span–Wagner R744 reference,
  // shared by CoolProp HEOS). Assert the absolute enthalpy at fixed spike-free anchors matches the
  // SAME nominals the web pins, so a future CoolProp bump that shifted R744's reference (100s of
  // kJ/kg) fails HERE loudly rather than silently mis-scaling the threshold. Tolerance 2 kJ/kg.
  {
    const std::string refFluid = in.at("scTableBuild").at("fluid").get<std::string>();
    const double refP = in.at("scTableBuild").at("pressure").get<double>();
    if (refFluid == "R744" && std::abs(refP - 8e6) < 1e3) {
      const double h305 = props->props("H", "T", 305.0, "P", refP, refFluid);
      const double h320 = props->props("H", "T", 320.0, "P", refP, refFluid);
      ct::check(std::abs(h305 - 295306.0) < 2000.0, caseId + ": R744 h(305 K,8 MPa) reference anchor",
                "h305=" + std::to_string(h305));
      ct::check(std::abs(h320 - 427926.0) < 2000.0, caseId + ": R744 h(320 K,8 MPa) reference anchor",
                "h320=" + std::to_string(h320));
    }
  }

  // The EXACT build mirror over the case's authored band: wrap CoolProp as the ScPropsSource
  // (PropsError → NaN mirrors the web row-drop) and run the ported buildSupercriticalPropTable
  // (uniform base + accuracy/capture-driven refinement + the ≥90% assertion).
  const json& stb = in.at("scTableBuild");
  const std::string fluid = stb.at("fluid").get<std::string>();
  const double tLo = stb.at("tLo").get<double>();
  const double tHi = stb.at("tHi").get<double>();
  const double pressure = stb.at("pressure").get<double>();
  cp::ScPropsSource src;
  src.Pcrit = props->Pcrit(fluid);
  cryo::PropsAPI* papi = props.get();
  src.at = [papi, pressure, fluid](char output, double T) -> double {
    try {
      switch (output) {
        case 'C': return papi->props("C", "T", T, "P", pressure, fluid);
        case 'H': return papi->props("H", "T", T, "P", pressure, fluid);
        case 'D': return papi->props("D", "T", T, "P", pressure, fluid);
        case 'V': return papi->props("V", "T", T, "P", pressure, fluid);
        case 'L': return papi->props("L", "T", T, "P", pressure, fluid);
        default: return std::nan("");
      }
    } catch (...) {
      return std::nan("");
    }
  };
  const cp::ScBuildResult built = cp::buildSupercriticalPropTable(src, fluid, tLo, tHi, pressure);
  ct::check(built.ok, caseId + ": SupercriticalPropTable builds",
            built.warnings.empty() ? std::string() : built.warnings[0].message);
  if (!built.ok) return;
  const cryo::SupercriticalPropTable& table = built.table;

  // Gate ζ: Tpc cross-checked against CoolProp DIRECTLY — an independent coarse argmax (1000
  // points, a different resolution than the build's 4096 scan) must land within one coarse step.
  {
    double bT = tLo, bc = -1;
    for (int i = 0; i <= 1000; ++i) {
      const double T = tLo + ((tHi - tLo) * i) / 1000.0;
      double c;
      try {
        c = props->props("C", "T", T, "P", pressure, fluid);
      } catch (...) {
        continue;
      }
      if (c > bc) {
        bc = c;
        bT = T;
      }
    }
    ct::check(std::abs(table.Tpc - bT) <= (tHi - tLo) / 1000.0 + 1e-9,
              caseId + ": Tpc matches an independent CoolProp argmax",
              "table=" + std::to_string(table.Tpc) + " scan=" + std::to_string(bT));
    ct::check(table.Tpc > 307.5 && table.Tpc < 308.2, caseId + ": Tpc(8 MPa) ≈ 307.8 K");
  }
  // Gate ζ: the ≥90% cp-capture assertion on the shipped table.
  {
    double cpTab = -1;
    for (double c : table.cp)
      if (c > cpTab) cpTab = c;
    ct::check(cpTab >= 0.9 * table.cpMax, caseId + ": cp-capture ≥ 90%",
              "tab=" + std::to_string(cpTab) + " true=" + std::to_string(table.cpMax));
  }
  // NODE-SET PARITY PIN (review physics#3 / parity F2). The refinement is a discrete threshold on
  // cross-engine CoolProp cp values; a WASM-vs-native last-digit difference near CP_REFINE_TOL could
  // flip one node, giving the two engines a DIFFERENT node set (absorbed by the result tolerance
  // gates, but structurally unguarded for the gated warning multiset). The case pins the
  // DETERMINISTIC refined node count both engines must reproduce; a divergence fails HERE loudly on
  // whichever engine drifted, instead of silently in a near-threshold future case.
  if (stb.contains("expectedNodes")) {
    const std::size_t expectedNodes = stb.at("expectedNodes").get<std::size_t>();
    ct::check(table.T.size() == expectedNodes, caseId + ": refined node-set parity (count)",
              "native=" + std::to_string(table.T.size()) + " pinned=" + std::to_string(expectedNodes));
  }

  // Provenance guard (the sp parity#3 pattern): the case's authored band = the worker RANGE
  // policy (channelsPrep.ts prepareSupercriticalRun): tHi = max(Tin+60, T(h(Tin)+1.5·ΣP/ṁ)+100).
  // Tolerance 0.01 K — T(H,P) is an EOS inverse whose solver tolerance may differ per build.
  {
    double totalPower = 0;
    for (const cryo::HeatSourceRect& s : input.load.sources)
      if (s.power > 0) totalPower += s.power;
    const double hIn = props->props("H", "T", tLo, "P", pressure, fluid);
    const double hAdb = hIn + (1.5 * totalPower) / input.channels->mdotTotal;
    const double tExit = props->props("T", "H", hAdb, "P", pressure, fluid);
    const double tHiPolicy = std::max(tLo + 60.0, tExit + 100.0);
    ct::check(std::abs(tHi - tHiPolicy) < 0.01, caseId + ": scTableBuild band = worker RANGE policy",
              "case tHi=" + std::to_string(tHi) + " policy=" + std::to_string(tHiPolicy));
  }

  // Resolve inletTemperature → inletEnthalpy off the table's low knot (the worker prep behavior).
  input.channels->inletEnthalpy = table.h.front();

  const cryo::PlateSimResult r =
      cp::simulatePlate(input, std::nullopt, nullptr, {}, std::nullopt, table);

  // System-level gates vs the web oracle.
  ct::check(r.ok == ex.at("ok").get<bool>(), caseId + ": ok");
  ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= dTmaxK, caseId + ": Tmax dTmaxK",
            "native=" + std::to_string(r.Tmax) + " web=" + std::to_string(ex.at("Tmax").get<double>()));
  ct::check(std::abs(r.TbaseAvg - ex.at("TbaseAvg").get<double>()) <= dTmaxK,
            caseId + ": TbaseAvg dTmaxK",
            "native=" + std::to_string(r.TbaseAvg) + " web=" + std::to_string(ex.at("TbaseAvg").get<double>()));
  ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), rjcRelTol), caseId + ": Rjc rjcRelTol",
            "native=" + std::to_string(r.Rjc) + " web=" + std::to_string(ex.at("Rjc").get<double>()));

  // Warning-code multiset (codes only; message text excluded). SC_EXPERIMENTAL presence is part
  // of the multiset — the golden result MUST carry it (D-E7-28).
  std::vector<std::pair<std::string, std::string>> actW, expW;
  bool expPresent = false;
  for (const cryo::SimWarning& w : r.warnings) {
    actW.emplace_back(w.code, std::string());
    if (w.code == "SC_EXPERIMENTAL") expPresent = true;
  }
  bool expClamp = false, expDeterioration = false, expCrossed = false;
  for (const json& c : exWrap.at("warningCodes")) {
    const std::string code = c.get<std::string>();
    expW.emplace_back(code, std::string());
    if (code == "SC_PROPS_RANGE") expClamp = true;
    if (code == "SC_DETERIORATION_RISK") expDeterioration = true;
    if (code == "SC_PSEUDOCRITICAL_CROSSED") expCrossed = true;
  }
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());
  ct::check(expPresent, caseId + ": SC_EXPERIMENTAL present on the solved golden");

  // Honest-regime witness (review physics#1): the in-band mild golden carries NEITHER the
  // band-edge clamp (SC_PROPS_RANGE) NOR the deterioration warning — it exercises the un-clamped
  // Jackson closure through a real solve. The flagship golden is the deterioration-hot artifact.
  // Assert the NATIVE result's clamp/deterioration state matches the (web) expected multiset
  // explicitly, so the mild case cannot silently regress into the clamped regime on the native
  // engine (beyond the multiset gate, this pins the intent per case).
  bool actClamp = false, actDeterioration = false;
  for (const cryo::SimWarning& w : r.warnings) {
    if (w.code == "SC_PROPS_RANGE") actClamp = true;
    if (w.code == "SC_DETERIORATION_RISK") actDeterioration = true;
  }
  ct::check(actClamp == expClamp,
            caseId + ": SC_PROPS_RANGE parity (the in-band witness stays clamp-free)");
  ct::check(actDeterioration == expDeterioration, caseId + ": SC_DETERIORATION_RISK parity");

  // Supercritical channel-result parity.
  ct::check(r.channels.has_value(), caseId + ": channels present");
  ct::check(ex.contains("channels") && !ex.at("channels").is_null(), caseId + ": web carries channels");
  if (r.channels.has_value() && ex.contains("channels")) {
    const cryo::PlateChannelsResult& ch = *r.channels;
    const json& ec = ex.at("channels");
    ct::check(ch.phase.has_value() && *ch.phase == cryo::ChannelPhase::Supercritical,
              caseId + ": channels.phase == supercritical");
    ct::check(ec.value("phase", std::string()) == "supercritical", caseId + ": web channels.phase");
    ct::check(ch.mixedExitTemperature.has_value(), caseId + ": mixedExitTemperature present");
    if (ch.mixedExitTemperature.has_value() && ec.contains("mixedExitTemperature")) {
      const double e = ec.at("mixedExitTemperature").get<double>();
      ct::check(std::abs(*ch.mixedExitTemperature - e) <= dTmaxK, caseId + ": mixedExitTemperature",
                "native=" + std::to_string(*ch.mixedExitTemperature) + " web=" + std::to_string(e));
      // Crossing state keyed off the expected multiset: the flagship deterioration-hot golden
      // crosses Tpc on the BULK (mixed exit above Tpc); the mild in-band witness does NOT (its bulk
      // stays below Tpc while only the WALL rises past it — the property-ratio is still exercised
      // across the spike on the wall side).
      if (expCrossed)
        ct::check(*ch.mixedExitTemperature > table.Tpc, caseId + ": bulk exit crossed Tpc");
      else
        ct::check(*ch.mixedExitTemperature < table.Tpc,
                  caseId + ": in-band witness bulk stays below Tpc (only the wall crosses)");
    }
    ct::check(std::abs(ch.mixedExitSuperheat - ec.at("mixedExitSuperheat").get<double>()) <= 1e-9,
              caseId + ": mixedExitSuperheat == 0");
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
      ct::check(c.phase.has_value() && *c.phase == cryo::ChannelPhase::Supercritical,
                caseId + ": ch" + std::to_string(i) + ".phase supercritical");
    }
  }
}

#endif  // CRYO_BUILD_COOLPROP

}  // namespace

int main() {
#ifdef CRYO_BUILD_COOLPROP
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("plate::supercritical_golden_test");
  ct::check(!cases.empty(), "native ownership assigns plate::supercritical_golden_test at least one case");
  for (const std::string& caseId : cases) runScCase(caseId);
  return ct::exitCode();
#else
  std::printf("  plate::supercritical_golden_test: skipping (supercritical needs a CoolProp CO2 "
              "table; CoolProp-off build)\n");
  return 0;
#endif
}
