// ============================================================================================
// e1_coolprop_test — specialized native owner of the plate-e1-sample-r134a SYSTEM golden,
// whose saturation table is BUILT from CoolProp (satTableBuild), not embedded. Builds the R134a
// table via cryo_props buildSatTable, runs the coupled solve (simulatePlate), and gates against
// the web (wasm-cpu) oracle within the case's own NATIVE_GATES. COOLPROP-gated (links cryo_props);
// built only with CRYO_BUILD_COOLPROP=ON, so the plate lab itself stays COOLPROP-free.
// ============================================================================================
#include <cmath>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/props.hpp"  // makeCoolPropBackend, buildSatTable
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

cryo::PlateSimInput buildInput(const json& in) {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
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
    input.load.sources.push_back(r);
  }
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
  return input;
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

}  // namespace

int main() {
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("plate::e1_coolprop");
  ct::check(cases.size() == 1,
            "native ownership assigns exactly one case to plate::e1_coolprop");
  if (cases.size() != 1) return ct::exitCode();
  const std::string& caseId = cases.front();
  const json in = ct::loadSystemCase(caseId).at("input");
  const json gates = ct::loadSystemCase(caseId).at("toleranceGates").at("plate");
  const double dTmaxK = gates.at("dTmaxK").get<double>();
  const double rjcRelTol = gates.at("rjcRelTol").get<double>();
  const double mdotRelTol = gates.at("mdotRelTol").get<double>();
  const double xOutAbsTol = gates.at("xOutAbsTol").get<double>();

  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");

  // Build the R134a saturation table from CoolProp over the case's satTableBuild range (= the
  // worker RANGE policy 0.4·P..1.6·P), n=128 (Amendment 2).
  const json& stb = in.at("satTableBuild");
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  std::vector<cryo::SimWarning> tblWarnings;
  const cryo::SatTable table = cryo::buildSatTable(*props, stb.at("fluid").get<std::string>(),
                                                   stb.at("pLo").get<double>(),
                                                   stb.at("pHi").get<double>(), 128, tblWarnings);

  const cryo::PlateSimInput input = buildInput(in);
  const cryo::PlateSimResult r = cp::simulatePlate(input, table);

  // System-level gates.
  ct::check(r.ok == ex.at("ok").get<bool>(), caseId + ": ok");
  ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= dTmaxK, caseId + ": Tmax dTmaxK",
            "native=" + std::to_string(r.Tmax) + " web=" + std::to_string(ex.at("Tmax").get<double>()));
  ct::check(std::abs(r.TbaseAvg - ex.at("TbaseAvg").get<double>()) <= dTmaxK, caseId + ": TbaseAvg dTmaxK");
  ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), rjcRelTol), caseId + ": Rjc rjcRelTol",
            "native=" + std::to_string(r.Rjc) + " web=" + std::to_string(ex.at("Rjc").get<double>()));

  // E1 per-channel gates.
  ct::check(r.channels.has_value(), caseId + ": channels present");
  if (r.channels.has_value()) {
    const json& ejc = ex.at("channels");
    ct::check(r.channels->outerIterations == ejc.at("outerIterations").get<int>(),
              caseId + ": outerIterations exact",
              "native=" + std::to_string(r.channels->outerIterations));
    ct::check(relOk(r.channels->duty, ejc.at("duty").get<double>(), rjcRelTol), caseId + ": duty");
    const json& echs = ejc.at("channels");
    ct::check(r.channels->channels.size() == echs.size(), caseId + ": channel count",
              "native=" + std::to_string(r.channels->channels.size()));
    for (std::size_t i = 0; i < std::min(r.channels->channels.size(), echs.size()); ++i) {
      const cryo::ChannelResult& a = r.channels->channels[i];
      const json& e = echs[i];
      ct::check(relOk(a.mdot, e.at("mdot").get<double>(), mdotRelTol),
                caseId + " ch mdot@" + std::to_string(i));
      ct::check(a.dryout == e.at("dryout").get<bool>(), caseId + " ch dryout@" + std::to_string(i));
      if (e.at("exitQuality").is_null()) {
        ct::check(!a.exitQuality.has_value(), caseId + " ch exitQuality null@" + std::to_string(i));
      } else {
        ct::check(a.exitQuality.has_value() &&
                      std::abs(*a.exitQuality - e.at("exitQuality").get<double>()) <= xOutAbsTol,
                  caseId + " ch exitQuality xOutAbsTol@" + std::to_string(i));
      }
    }
  }

  // Warning-code multiset vs the web oracle (order-normalized; message text excluded).
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings) actW.emplace_back(w.code, std::string());
  for (const json& c : exWrap.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());

  return ct::exitCode();
}
