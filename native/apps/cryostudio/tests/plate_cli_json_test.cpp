// ============================================================================================
// plate_cli_json_test.cpp — independent app dump shape and optional-presence contract.
// ============================================================================================
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/simulate.hpp"
#include "cryo/plate_loop.hpp"
#include "plate_cli_json.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

}  // namespace

int main() {
  {  // E16: the comparison seam cannot hide a method/policy mismatch.
    cryo::PlateSimInput input;
    const auto legacy = cryostudio::canonicalPlateInputJson(input);
    check(!legacy.contains("discretization"), "E16: legacy canonical input omits policy");
    input.discretization = cryo::DiscretizationSpec{};
    const auto uniform = cryostudio::canonicalPlateInputJson(input);
    check(uniform["discretization"] == nlohmann::json({{"version", 1}, {"mode", "uniform"}}),
          "E16: canonical input exposes explicit Uniform");
    input.discretization->mode = cryo::DiscretizationMode::Adaptive;
    input.discretization->adaptive = cryo::AdaptiveDiscretizationPolicy{};
    const auto adaptive = cryostudio::canonicalPlateInputJson(input);
    check(adaptive["discretization"]["mode"] == "adaptive" &&
          adaptive["discretization"]["adaptive"]["maxCells"] == 600000 &&
          adaptive["discretization"]["adaptive"]["minCellSize"] == 0.00025,
          "E16: canonical input exposes complete SI Adaptive policy");
    input.discretization.reset();
    check(cryostudio::canonicalPlateInputJson(input) == legacy,
          "E16: removing optional policy restores complete legacy canonical input");
  }
  {
    cryo::PlateSimInput input;
    const nlohmann::json json = cryostudio::canonicalPlateInputJson(input);
    check(json.at("channels").is_null() && json.at("flooded").is_null() &&
              json.at("floodLevel").is_null() && json.at("floodVaporH").is_null() &&
              json.at("hAmbient").is_null() && json.at("Tambient").is_null() &&
              json.at("maxIterations").is_null() && json.at("tolerance").is_null(),
          "input CLI schema null-emits its unavailable optional fields");

    cryo::FloodedPoolSpec flooded;
    flooded.refrigerant = "R290";
    flooded.pressure = 300000;
    flooded.chargeInverse = cryo::FloodedChargeInverse{0.5, 0.1, 0.02};
    input.flooded = flooded;
    const nlohmann::json present = cryostudio::canonicalPlateInputJson(input);
    check(present.at("flooded").at("refrigerant") == "R290" &&
              present.at("flooded").at("chargeInverse").at("commandedKg") == 0.5,
          "input CLI schema includes flooded charge-inverse data when present");
  }

  // E14/M4: `component` and `sourceBodyComponents` ride the canonical INPUT dump only when set —
  // --check-input-vs-lower is blind to a lowering that drops or invents either otherwise.
  {
    cryo::PlateSimInput input;
    cryo::SourceBodySpec body;
    body.id = "gpu";
    body.power = 10;
    input.sourceBodies = {body};
    nlohmann::json json = cryostudio::canonicalPlateInputJson(input);
    check(!json.at("sourceBodies").at(0).contains("component") &&
              !json.contains("sourceBodyComponents"),
          "an untagged body emits no component key and no sourceBodyComponents array");

    cryo::TriangleMesh mesh;
    mesh.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    input.sourceBodies[0].component = 1;
    input.sourceBodyComponents = {std::nullopt, mesh};
    json = cryostudio::canonicalPlateInputJson(input);
    check(json.at("sourceBodies").at(0).at("component").is_number_integer() &&
              json.at("sourceBodies").at(0).at("component") == 1,
          "component emits as one integer");
    check(json.at("sourceBodyComponents").size() == 2 &&
              json.at("sourceBodyComponents").at(0).is_null() &&
              json.at("sourceBodyComponents").at(1).at("positions").size() ==
                  mesh.positions.size(),
          "a hidden or untagged slot is null at its ORIGINAL index; a resolved slot is its mesh");
  }

  {
    cryo::PlateSimResult result;
    check(!cryostudio::canonicalPlateResultJson(result).contains("adaptive"),
          "legacy canonical result omits adaptive field entirely");
    auto field=std::make_shared<cryo::AdaptivePlateField>();
    field->domainMin={0,0,0};field->domainMax={1,1,1};field->meshFingerprint="physical-test";
    field->resolution=cryo::AdaptiveResolutionState::BudgetExhausted;
    cryo::AdaptivePlateCell cell;cell.min={0,0,0};cell.max={1,1,1};cell.temperature=301;
    cell.heatFlux=std::array<double,3>{1,2,3};field->cells.push_back(cell);
    cryo::AdaptiveResolutionLevel level;level.pass=2;level.cells=1;level.maxIndicator=.3;level.markedCells=1;
    field->levels.push_back(level);result.adaptive=field;
    auto published=cryostudio::canonicalPlateResultJson(result);
    check(published["adaptive"]["resolution"]=="budgetExhausted" &&
          published["adaptive"]["cells"][0]["heatFlux"][2]==3 &&
          published["adaptive"]["levels"][0]["markedCells"]==1 &&
          !published["adaptive"]["levels"][0].contains("temperatureChange"),
          "physical field, unmet target and optional level evidence export faithfully");
    result.adaptive.reset();
    field->transientFrame=cryo::AdaptiveTransientFrameIdentity{"run-a",3,.75};result.adaptive=field;
    published=cryostudio::canonicalPlateResultJson(result);
    check(published["adaptive"]["transientFrame"]["runFingerprint"]=="run-a" &&
          published["adaptive"]["transientFrame"]["stepIndex"]==3 &&
          published["adaptive"]["transientFrame"]["timeS"]==.75,
          "real adaptive transient run/frame identity survives canonical export");
    result.adaptive.reset();
    result.T = {std::numeric_limits<float>::quiet_NaN()};
    nlohmann::json json = cryostudio::canonicalPlateResultJson(result);
    check(json.at("error").is_null() && json.at("channels").is_null(),
          "result CLI schema retains its established null error/channels diagnostics");
    check(!json.contains("flooded") && !json.contains("contactSources"),
          "result-only opt-in decorations are absent when unavailable");
    const nlohmann::json reparsed = nlohmann::json::parse(json.dump());
    check(reparsed.at("T").at(0).is_null(), "non-finite temperature serializes as null");

    cryo::FloodedChargeResult flooded;
    flooded.levelFraction = 0.4;
    flooded.converged = true;
    result.flooded = flooded;
    cryo::ContactSourceResult unlabeled;
    unlabeled.TbaseAvg = 280;
    cryo::ContactSourceResult labeled;
    labeled.label = "CPU";
    labeled.junctionTemp = 300;
    result.contactSources = std::vector<cryo::ContactSourceResult>{unlabeled, labeled};
    json = cryostudio::canonicalPlateResultJson(result);
    check(json.contains("flooded") && json.at("flooded").at("converged") == true,
          "flooded result decoration is emitted when present");
    check(!json.at("contactSources").at(0).contains("label") &&
              json.at("contactSources").at(1).at("label") == "CPU",
          "contact label is elided or emitted per-entry");
    check(!json.contains("solveForResult"),
          "solveForResult is absent when unavailable (E5-gamma presence rule)");

    // E5γ: present iff set; allowablePower/achievedJunctionTemp elided when nullopt (the
    // finite-guard rule — the engine only assigns them finite).
    cryo::SolveForResult degenerate;
    degenerate.label = "die";
    degenerate.method = "bisection";
    degenerate.solves = 3;
    degenerate.converged = false;
    result.solveForResult = degenerate;
    json = cryostudio::canonicalPlateResultJson(result);
    check(json.at("solveForResult").at("label") == "die" &&
              json.at("solveForResult").at("converged") == false &&
              json.at("solveForResult").at("solves") == 3 &&
              !json.at("solveForResult").contains("allowablePower") &&
              !json.at("solveForResult").contains("achievedJunctionTemp"),
          "solveForResult emits identity fields and elides absent finite-guarded optionals");
    result.solveForResult->allowablePower = 123.5;
    result.solveForResult->achievedJunctionTemp = 301.25;
    json = cryostudio::canonicalPlateResultJson(result);
    check(json.at("solveForResult").at("allowablePower") == 123.5 &&
              json.at("solveForResult").at("achievedJunctionTemp") == 301.25,
          "solveForResult emits allowablePower/achievedJunctionTemp when present");
  }

  // ---- E13/P2 (D-E13-17): the loop dump's key order + presence rules --------------------------
  {
    cryo::PlateLoopSpec spec;
    spec.inlet.fluid = "R134a";
    spec.inlet.phase = cryo::LoopPhase::TwoPhase;
    spec.inlet.mdotTotal = 0.02;
    spec.inlet.pressure = 3e5;
    spec.inlet.enthalpy = 2.4e5;
    cryo::PlateLoopBranchSpec branch;
    branch.id = "b1";
    cryo::PlateLoopStationSpec station;
    station.id = "b1s1";
    branch.stations.push_back(station);
    spec.branches.push_back(branch);

    nlohmann::json specJson = cryostudio::canonicalPlateLoopSpecJson(spec);
    std::vector<std::string> specKeys;
    for (auto it = specJson.begin(); it != specJson.end(); ++it) specKeys.push_back(it.key());
    check(specKeys == std::vector<std::string>{"branches", "e0Reference", "inlet"},
          "loop spec dump key order is pinned");
    std::vector<std::string> inletKeys;
    for (auto it = specJson.at("inlet").begin(); it != specJson.at("inlet").end(); ++it) {
      inletKeys.push_back(it.key());
    }
    check(inletKeys == std::vector<std::string>{"enthalpy", "fluid", "mdotTotal", "phase",
                                                "pressure"},
          "loop spec inlet elides quality/temperature when absent");
    check(specJson.at("inlet").at("phase") == "twoPhase" &&
              specJson.at("e0Reference") == "inlet",
          "loop spec inlet phase and e0Reference are spelled");
    check(specJson.at("branches").at(0).at("id") == "b1" &&
              specJson.at("branches").at(0).at("stations").at(0).at("id") == "b1s1" &&
              specJson.at("branches").at(0).at("stations").at(0).at("input").contains("voxelSize"),
          "each station carries its canonical plate input");
    spec.inlet.quality = 0.2;
    spec.inlet.temperature = 300.0;
    spec.inlet.phase = cryo::LoopPhase::SinglePhase;
    spec.e0Reference = cryo::E0Reference::Mean;
    specJson = cryostudio::canonicalPlateLoopSpecJson(spec);
    check(specJson.at("inlet").at("quality") == 0.2 &&
              specJson.at("inlet").at("temperature") == 300.0 &&
              specJson.at("inlet").at("phase") == "singlePhase" &&
              specJson.at("e0Reference") == "mean",
          "loop spec emits quality/temperature/mean when set");

    cryo::PlateLoopResult result;
    result.ok = true;
    result.plateSolves = 2;
    result.splitIterations = 1;
    result.splitConverged = true;
    result.ratio = 1.0;
    result.dPCommon = 1234.5;
    result.totalDuty = 640.0;
    result.mixedExit.pressure = 2.9e5;
    result.mixedExit.enthalpy = 2.6e5;
    result.mixedExit.temperature = 273.0;
    cryo::PlateLoopBranchResult br;
    br.id = "b1";
    br.mdot = 0.02;
    br.dP = 1234.5;
    br.duty = 640.0;
    cryo::PlateLoopStationResult st;
    st.id = "b1s1";
    st.Tref = 273.0;
    st.powerRequested = 120.0;
    st.duty = 640.0;
    st.dP = 1234.5;
    br.stations.push_back(st);
    result.branches.push_back(br);

    nlohmann::json resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    std::vector<std::string> resultKeys;
    for (auto it = resultJson.begin(); it != resultJson.end(); ++it) {
      resultKeys.push_back(it.key());
    }
    check(resultKeys ==
              std::vector<std::string>{"branches", "cancelled", "dPCommon", "engineVersion",
                                       "error", "ledinegg", "mixedExit", "ok", "plateSolves",
                                       "ratio", "splitConverged", "splitIterations", "spread",
                                       "totalDuty", "warnings"},
          "loop result dump key order is pinned");
    check(resultJson.at("engineVersion") == "plate-loop-0.1.0",
          "the loop dump stamps PLATE_LOOP_ENGINE_VERSION");
    check(resultJson.at("plateSolves").is_number_integer() &&
              resultJson.at("plateSolves") == 2 && resultJson.at("splitIterations") == 1,
          "plateSolves / splitIterations serialize as integers");
    check(resultJson.at("error").is_null(), "an ok result writes a null error");
    std::vector<std::string> stateKeys;
    for (auto it = resultJson.at("mixedExit").begin(); it != resultJson.at("mixedExit").end();
         ++it) {
      stateKeys.push_back(it.key());
    }
    check(stateKeys ==
              std::vector<std::string>{"clamped", "enthalpy", "pressure", "temperature"},
          "a CoolantState elides quality when absent");
    result.mixedExit.quality = 0.85;
    resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    check(resultJson.at("mixedExit").at("quality") == 0.85,
          "a CoolantState emits quality when present");
    std::vector<std::string> branchKeys;
    for (auto it = resultJson.at("branches").at(0).begin();
         it != resultJson.at("branches").at(0).end(); ++it) {
      branchKeys.push_back(it.key());
    }
    check(branchKeys == std::vector<std::string>{"dP", "duty", "id", "mdot", "stations"},
          "loop branch key order is pinned");
    std::vector<std::string> stationKeys;
    const nlohmann::json& stationJson = resultJson.at("branches").at(0).at("stations").at(0);
    for (auto it = stationJson.begin(); it != stationJson.end(); ++it) {
      stationKeys.push_back(it.key());
    }
    check(stationKeys == std::vector<std::string>{"Tref", "dP", "duty", "id", "inlet", "outlet",
                                                  "plate", "powerRequested"},
          "loop station key order is pinned");
    check(stationJson.at("plate").contains("Tmax") && stationJson.at("plate").contains("grid"),
          "each station carries its canonical plate result");
    // Non-finite doubles serialize as null (the canonical writer rule the plate dump relies on
    // — the stored value is still a number; it is the DUMP that renders null).
    result.dPCommon = std::numeric_limits<double>::quiet_NaN();
    resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    check(resultJson.dump().find("\"dPCommon\":null") != std::string::npos,
          "a NaN loop scalar serializes as null");

    // E15/M1 (D-E15-11/13): the secondary block — absent ⇒ no key on either side (the pins
    // above hold), present ⇒ the spec's four sub-objects and the result's block in sorted order.
    check(!specJson.contains("secondary") && !resultJson.contains("secondary"),
          "loop dumps carry no `secondary` key when the spec/result have none");
    cryo::SecondaryLoopSpec sec;
    cryo::CoolantFluidSpec fluid;
    fluid.kind = cryo::CoolantFluidKind::Incomp;
    fluid.name = "MEG";
    fluid.massFraction = 0.3;
    sec.fluid = fluid;
    cryo::SecondaryLinesSpec lines;
    cryo::SecondaryLineSpec supply;
    supply.line.length = 6.0;
    supply.line.innerDiameter = 0.012;
    lines.supply = supply;
    sec.lines = lines;
    cryo::PumpSpec pump;
    pump.kind = cryo::PumpKind::FixedFlow;
    pump.volumeFlow = 3.3333e-4;
    sec.pump = pump;
    sec.sink.kind = cryo::SinkKind::Setpoint;
    sec.sink.supplyT = 263.15;
    spec.secondary = sec;
    specJson = cryostudio::canonicalPlateLoopSpecJson(spec);
    std::vector<std::string> secSpecKeys;
    for (auto it = specJson.at("secondary").begin(); it != specJson.at("secondary").end(); ++it) {
      secSpecKeys.push_back(it.key());
    }
    check(secSpecKeys == std::vector<std::string>{"fluid", "lines", "pump", "sink"},
          "loop spec dump: secondary{fluid, lines, pump, sink} present-IFF, sorted");
    check(specJson.at("secondary").at("fluid").at("name") == "MEG" &&
              specJson.at("secondary").at("lines").at("supply").at("length") == 6.0 &&
              !specJson.at("secondary").at("lines").contains("return") &&
              specJson.at("secondary").at("pump").at("kind") == "fixedFlow" &&
              specJson.at("secondary").at("sink").at("supplyT") == 263.15,
          "loop spec dump: the secondary values ride verbatim");
    spec.secondary->fluid.reset();
    spec.secondary->lines.reset();
    spec.secondary->pump.reset();
    specJson = cryostudio::canonicalPlateLoopSpecJson(spec);
    secSpecKeys.clear();
    for (auto it = specJson.at("secondary").begin(); it != specJson.at("secondary").end(); ++it) {
      secSpecKeys.push_back(it.key());
    }
    check(secSpecKeys == std::vector<std::string>{"sink"},
          "loop spec dump: only the sink is mandatory inside secondary");

    cryo::SecondaryLoopResult sr;
    sr.supply.pressure = 199000.0;
    sr.supply.enthalpy = 1.0e4;
    sr.supply.temperature = 263.3;
    sr.ret.temperature = 265.0;
    sr.chillerOut.temperature = 263.15;
    sr.mdot = 0.35;
    sr.sinkDuty = 230.0;
    sr.lineDrops.supply = 1000.0;
    sr.lineDrops.ret = 1100.0;
    sr.reynolds.supply = 1500.0;
    sr.laminar.supply = true;
    sr.pumpDischargeP = 2e5;
    sr.pumpDP = 3334.5;
    sr.inventory.lineVolume = 1.357e-3;
    sr.inventory.plateVolume = 2.0e-5;
    sr.inventory.totalMass = 1.45;
    sr.freezeT = 258.574;
    sr.freezeMarginK = 4.576;
    sr.closureIterations = 1;
    sr.closureConverged = true;
    sr.tableHash = "b9d9594223ad6f00";
    result.secondary = sr;
    resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    std::vector<std::string> secKeys;
    for (auto it = resultJson.at("secondary").begin(); it != resultJson.at("secondary").end();
         ++it) {
      secKeys.push_back(it.key());
    }
    check(secKeys == std::vector<std::string>{"chillerOut", "closureConverged", "closureIterations",
                                              "freezeMarginK", "freezeT", "inventory", "laminar",
                                              "lineDrops", "lineHeatGain", "lineMeanTemperature",
                                              "mdot", "pumpDP", "pumpDischargeP", "pumpHydraulicW",
                                              "pumpShaftW", "return", "reynolds", "sinkDuty",
                                              "supply", "tableHash"},
          "loop result dump: the secondary block's key set is pinned");
    check(resultJson.at("secondary").at("lineDrops").at("return") == 1100.0 &&
              resultJson.at("secondary").at("laminar").at("supply") == true &&
              resultJson.at("secondary").at("closureIterations").is_number_integer() &&
              resultJson.at("secondary").at("inventory").at("totalMass") == 1.45 &&
              resultJson.at("secondary").at("tableHash") == "b9d9594223ad6f00",
          "loop result dump: pairs use supply/return keys, ints stay ints, the hash rides");
    result.secondary->freezeT.reset();
    result.secondary->freezeMarginK.reset();
    resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    check(!resultJson.at("secondary").contains("freezeT") &&
              !resultJson.at("secondary").contains("freezeMarginK"),
          "loop result dump: freezeT / freezeMarginK are present-IFF");
  }

  return failures == 0 ? 0 : 1;
}
