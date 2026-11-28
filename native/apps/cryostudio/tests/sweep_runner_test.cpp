// ============================================================================================
// sweep_runner_test.cpp — spec 2E acceptance test 5, "Sweep patch equals manual edit" (E18 2E.5).
//
// For each plate field the patched input is compared with a second AppState edited through the
// real path (applyLoadSources / applySourceBodies, mdotManual, inletTemperature, Manual tcoolant,
// hCoolant) and then plateInput(): canonicalPlateInputJson dumps (mesh included) byte-equal. For
// each cycle field the patched spec is compared with updateNodeData plus beginRunCycle's spec:
// to_json(SystemSpec) dumps byte-equal. The snapshot's request fields are compared with the ones
// beginRunPlate returns. Then the refusals, the plan checks and the spacing for 100 to 300 W in 5.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "coolant_fluid_json.hpp"  // cryo_core src: coolantFluidSpecToOjson
#include "cryo/app/loadmap.hpp"
#include "cryo/app/run_record.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "golden.hpp"         // cryo::testing::validationRoot
#include "json_adapters.hpp"  // cryo_core src: to_json(SystemSpec)
#include "plate_cli_json.hpp"
#include "export_stamp.hpp"
#include "sweep_runner.hpp"

namespace {

using cryo::app::AppState;
using cryostudio::SweepField;
using cryostudio::SweepPlan;
using cryostudio::SweepRunner;

int failures = 0;
int checks = 0;

void check(bool condition, const std::string& message) {
  ++checks;
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream s;
  s << in.rdbuf();
  return s.str();
}

/// A fixture from validation/designs, loaded the way --open does (the procedural sample mesh is
/// restored when the design names it), with the engine ready.
std::unique_ptr<AppState> loadFixture(const std::string& name) {
  auto app = std::make_unique<AppState>();
  const std::string path = (cryo::testing::validationRoot() / "designs" / name).string();
  const AppState::LoadResult loaded = app->loadDesign(readFile(path));
  check(loaded.ok, "fixture loads: " + name + " " + loaded.error);
  if (app->plate.expectedMeshName.has_value() &&
      *app->plate.expectedMeshName == cryo::plate::kSampleMeshName) {
    app->setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                      std::string(cryo::plate::kSampleMeshName));
  }
  app->engineReady({});
  return app;
}

std::string plateDump(const cryo::PlateSimInput& input) {
  return cryostudio::canonicalPlateInputJson(input, cryostudio::MeshEncoding::Full).dump();
}

std::string specDump(const cryo::SystemSpec& spec) {
  return nlohmann::json(spec).dump();
}

std::string fluidDump(const std::optional<cryo::CoolantFluidSpec>& fluid) {
  return fluid.has_value() ? cryo::coolantFluidSpecToOjson(*fluid).dump() : std::string("absent");
}

/// The patched input equals the input the twin lowers after the manual edit.
void expectPlateEqual(const cryo::PlateSimInput& patched, const AppState& twin,
                      const std::string& what) {
  const std::optional<cryo::PlateSimInput> manual = twin.plateInput();
  check(manual.has_value(), what + ": the manual edit lowers an input");
  if (!manual.has_value()) return;
  check(plateDump(patched) == plateDump(*manual),
        what + ": canonicalPlateInputJson of the patch equals the manual edit");
}

/// The snapshot's request fields equal those beginRunPlate returns on an identical state.
void expectSnapshotEqualsRequest(AppState& twin, const std::string& what) {
  const std::optional<cryostudio::PlateSweepBase> base = cryostudio::plateSweepBase(twin);
  check(base.has_value(), what + ": the snapshot exists");
  const std::optional<cryo::app::PlateRunRequest> request = twin.beginRunPlate();
  check(request.has_value(), what + ": beginRunPlate admits the run");
  if (!base.has_value() || !request.has_value()) return;
  check(plateDump(base->input) == plateDump(request->input),
        what + ": snapshot input equals the request input");
  check(fluidDump(base->coolantFluid) == fluidDump(request->coolantFluid),
        what + ": snapshot coolantFluid equals the request's");
  check(!request->coupledCycleSpec.has_value() && !request->commandedChargeKg.has_value(),
        what + ": the request is not coupled (the sweep refuses coupled runs)");
}

std::vector<cryo::HeatSourceRect> scaledRects(const AppState& app, double factor) {
  std::vector<cryo::HeatSourceRect> rects = app.plate.load.sources;
  for (cryo::HeatSourceRect& r : rects) r.power = r.power * factor;
  return rects;
}

// ---- spacing and plan -------------------------------------------------------------------------

void spacingAndPlan() {
  const std::vector<double> v = cryostudio::sweepPointValues(100, 300, 5);
  check(v == std::vector<double>{100, 150, 200, 250, 300}, "from 100 to 300 in 5: 100..300 by 50");
  const double to300 = 300.0;
  check(!v.empty() && std::memcmp(&v.back(), &to300, sizeof(double)) == 0,
        "the last point is 'to' bit for bit");

  // A span where the interpolation alone does not land on `to` (it gives 0.0009999999999763531):
  // the last point is still `to`.
  const double from = 273.15;
  const double to = 0.001;
  check(from + (to - from) * 6.0 / 6.0 != to, "the formula alone misses 'to' on this span");
  const std::vector<double> w = cryostudio::sweepPointValues(from, to, 7);
  check(w.size() == 7 && w.front() == from && w.back() == to,
        "first point is 'from', last is 'to' exactly (273.15 to 0.001 in 7)");
  for (std::size_t k = 0; k < w.size(); ++k) {
    const double expect = k + 1 == w.size()
                              ? to
                              : from + (to - from) * static_cast<double>(k) / 6.0;
    check(w[k] == expect, "x_k = from + (to - from) k / (N - 1), k = " + std::to_string(k));
  }
  check(cryostudio::sweepPointValues(1, 2, 1).empty(), "fewer than 2 points gives no values");
  const std::vector<double> down = cryostudio::sweepPointValues(300, 100, 3);
  check(down == std::vector<double>{300, 200, 100}, "a descending sweep");

  SweepPlan plan;
  plan.field = SweepField::HeatLoad;
  plan.from = 100;
  plan.to = 300;
  plan.points = 5;
  check(!cryostudio::sweepPlanError(plan).has_value(), "a valid plan has no error");
  plan.points = 1;
  check(cryostudio::sweepPlanError(plan).has_value(), "1 point is refused");
  plan.points = 51;
  check(cryostudio::sweepPlanError(plan).has_value(), "51 points are refused");
  plan.points = 50;
  check(!cryostudio::sweepPlanError(plan).has_value(), "50 points are allowed");
  plan.points = 2;
  check(!cryostudio::sweepPlanError(plan).has_value(), "2 points are allowed");
  plan.to = std::nan("");
  check(cryostudio::sweepPlanError(plan).has_value(), "a NaN end is refused");
  plan.to = -1;
  check(cryostudio::sweepPlanError(plan).has_value(), "a negative heat load is refused");
  plan.to = 0;
  check(!cryostudio::sweepPlanError(plan).has_value(), "a 0 W point is allowed");
  plan.field = SweepField::ChannelMdot;
  check(cryostudio::sweepPlanError(plan).has_value(), "a zero mass flow is refused");
  plan.field = SweepField::CondenserInletT;
  plan.from = 288.15;
  plan.to = 308.15;
  check(cryostudio::sweepPlanError(plan).has_value(), "a cycle field without a node is refused");
  plan.nodeId = "demo1-cond";
  check(!cryostudio::sweepPlanError(plan).has_value(), "a cycle field with a node is accepted");

  for (SweepField f : {SweepField::HeatLoad, SweepField::ChannelMdot, SweepField::InletT,
                       SweepField::CoolantT, SweepField::HCoolant, SweepField::CondenserInletT,
                       SweepField::EvaporatorInletT, SweepField::CompressorSpeed,
                       SweepField::ColdPlateQ}) {
    const std::optional<SweepField> back = cryostudio::sweepFieldFromName(
        cryostudio::sweepFieldName(f));
    check(back.has_value() && *back == f,
          std::string("field name round-trips: ") + cryostudio::sweepFieldName(f));
    check(std::strlen(cryostudio::sweepFieldUnit(f)) > 0,
          std::string("field has an SI unit: ") + cryostudio::sweepFieldName(f));
  }
  check(!cryostudio::sweepFieldFromName("ambientT").has_value(), "ambient T is not a field");
}

// ---- plate patches ----------------------------------------------------------------------------

void heatLoadPatches() {
  const std::vector<double> values = cryostudio::sweepPointValues(100, 300, 5);
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  check(!cryostudio::plateSweepRefusal(*app, SweepField::HeatLoad).has_value(),
        "heatLoad applies to E0");
  const std::optional<cryostudio::PlateSweepBase> base = cryostudio::plateSweepBase(*app);
  check(base.has_value() && base->baseTotalPower == 200, "E0 base total is 200 W");
  if (!base.has_value()) return;
  {
    auto twin = loadFixture("plate-e0-sample-200w.design.json");
    expectSnapshotEqualsRequest(*twin, "E0 snapshot");
  }
  for (double x : values) {
    auto twin = loadFixture("plate-e0-sample-200w.design.json");
    cryo::app::applyLoadSources(*twin, scaledRects(*twin, x / 200.0));
    expectPlateEqual(cryostudio::patchPlateInput(*base, SweepField::HeatLoad, x), *twin,
                     "E0 heatLoad " + std::to_string(x));
  }
  check(plateDump(cryostudio::patchPlateInput(*base, SweepField::HeatLoad, 200)) ==
            plateDump(*app->plateInput()),
        "E0 heatLoad at the base total equals the unedited input");

  // Rects plus a source body with a region: every power scales, the region with its body.
  auto withBody = [](AppState& st) {
    cryo::SourceBodySpec body;
    body.id = "gpu";
    body.x = 0.015;
    body.y = 0.015;
    body.w = 0.02;
    body.d = 0.02;
    body.h = 0.002;
    body.power = 50;
    cryo::HeatRegionSpec region;
    region.id = "hot";
    region.w = 0.005;
    region.d = 0.005;
    region.h = 0.001;
    region.power = 20;
    body.regions.push_back(region);
    cryo::app::applySourceBodies(st, {body});
  };
  auto bodied = loadFixture("plate-e0-sample-200w.design.json");
  withBody(*bodied);
  const std::optional<cryostudio::PlateSweepBase> bodyBase = cryostudio::plateSweepBase(*bodied);
  check(bodyBase.has_value() && bodyBase->baseTotalPower == 250,
        "base total counts rects and bodies (200 + 50 W)");
  if (bodyBase.has_value()) {
    for (double x : values) {
      auto twin = loadFixture("plate-e0-sample-200w.design.json");
      withBody(*twin);
      const double factor = x / 250.0;
      std::vector<cryo::SourceBodySpec> bodies = twin->plate.sourceBodies;
      for (cryo::SourceBodySpec& b : bodies) {
        b.power = b.power * factor;
        for (cryo::HeatRegionSpec& r : b.regions) r.power = r.power * factor;
      }
      cryo::app::applySourceBodies(*twin, bodies);
      cryo::app::applyLoadSources(*twin, scaledRects(*twin, factor));
      expectPlateEqual(cryostudio::patchPlateInput(*bodyBase, SweepField::HeatLoad, x), *twin,
                       "E0 + body heatLoad " + std::to_string(x));
    }
  }

  // A base total of 0 W is refused.
  auto zero = loadFixture("plate-e0-sample-200w.design.json");
  cryo::app::applyLoadSources(*zero, scaledRects(*zero, 0.0));
  check(cryostudio::plateSweepRefusal(*zero, SweepField::HeatLoad).has_value(),
        "heatLoad with a 0 W base total is refused");
}

void coolantPatches() {
  const std::vector<double> temps = cryostudio::sweepPointValues(240, 300, 4);
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  const auto base = cryostudio::plateSweepBase(*app);
  check(!cryostudio::plateSweepRefusal(*app, SweepField::CoolantT).has_value() &&
            !cryostudio::plateSweepRefusal(*app, SweepField::HCoolant).has_value(),
        "coolantT and hCoolant apply to E0");
  if (!base.has_value()) return;
  for (double x : temps) {
    auto twin = loadFixture("plate-e0-sample-200w.design.json");
    twin->plate.tcoolantMode = cryo::app::TcoolantMode::Manual;
    twin->plate.tcoolantManual = x;
    twin->markPlateInputChanged();
    expectPlateEqual(cryostudio::patchPlateInput(*base, SweepField::CoolantT, x), *twin,
                     "E0 coolantT " + std::to_string(x));
  }
  for (double h : cryostudio::sweepPointValues(1000, 9000, 5)) {
    auto twin = loadFixture("plate-e0-sample-200w.design.json");
    twin->plate.hCoolant = h;
    twin->markPlateInputChanged();
    expectPlateEqual(cryostudio::patchPlateInput(*base, SweepField::HCoolant, h), *twin,
                     "E0 hCoolant " + std::to_string(h));
  }

  // Tcoolant From cycle (a solved loop's Te): the sweep value equals the Manual tcoolant edit.
  auto fromCycleState = [](AppState& st) {
    auto r = std::make_shared<cryo::SystemResult>();
    r->ok = true;
    cryo::LoopResult loop;
    loop.loopId = "loop";
    loop.refrigerant = "R134a";
    loop.Te = 261.5;
    loop.massFlow = 0.01;
    r->loops.push_back(loop);
    st.cycleResult = r;
    st.plate.tcoolantMode = cryo::app::TcoolantMode::FromCycle;
  };
  auto fc = loadFixture("plate-e0-sample-200w.design.json");
  fromCycleState(*fc);
  const auto fcBase = cryostudio::plateSweepBase(*fc);
  check(fcBase.has_value() && fcBase->input.Tcoolant == 261.5, "From-cycle Tcoolant is the Te");
  if (fcBase.has_value()) {
    for (double x : temps) {
      auto twin = loadFixture("plate-e0-sample-200w.design.json");
      fromCycleState(*twin);
      twin->plate.tcoolantMode = cryo::app::TcoolantMode::Manual;
      twin->plate.tcoolantManual = x;
      twin->markPlateInputChanged();
      expectPlateEqual(cryostudio::patchPlateInput(*fcBase, SweepField::CoolantT, x), *twin,
                       "From-cycle coolantT " + std::to_string(x));
    }
  }
}

/// E1 with its channels switched to single-phase on a non-default coolant, or to supercritical.
void makeSinglePhase(AppState& st) {
  st.plate.channels.phase = cryo::ChannelPhase::SinglePhase;
  st.plate.channels.inletTemperature = 300;
  cryo::CoolantFluidSpec fluid;
  fluid.kind = cryo::CoolantFluidKind::Incomp;
  fluid.name = "MEG";
  fluid.massFraction = 0.3;
  st.plate.channels.fluid = fluid;
  st.markPlateInputChanged();
}

void makeSupercritical(AppState& st) {
  st.plate.channels.phase = cryo::ChannelPhase::Supercritical;
  st.plate.channels.inletTemperature = 290;
  st.plate.channels.inletPressureManual = 8.5e6;
  st.markPlateInputChanged();
}

void channelPatches() {
  const std::vector<double> flows = cryostudio::sweepPointValues(0.004, 0.02, 5);
  const std::vector<double> inlets = cryostudio::sweepPointValues(280, 320, 5);
  using Setup = void (*)(AppState&);
  struct Variant {
    const char* name;
    Setup setup;
    bool inletT;
  };
  const Variant variants[] = {
      {"E1 Manual two-phase", [](AppState&) {}, false},
      {"E1 single-phase MEG", makeSinglePhase, true},
      {"E1 supercritical", makeSupercritical, true},
  };
  for (const Variant& v : variants) {
    auto app = loadFixture("plate-e1-sample-r134a.design.json");
    v.setup(*app);
    {
      auto twin = loadFixture("plate-e1-sample-r134a.design.json");
      v.setup(*twin);
      expectSnapshotEqualsRequest(*twin, std::string(v.name) + " snapshot");
    }
    const auto base = cryostudio::plateSweepBase(*app);
    check(base.has_value() && base->input.channels.has_value(),
          std::string(v.name) + ": channels lower");
    if (!base.has_value()) continue;
    check(!cryostudio::plateSweepRefusal(*app, SweepField::ChannelMdot).has_value(),
          std::string(v.name) + ": channelMdot applies");
    for (double m : flows) {
      auto twin = loadFixture("plate-e1-sample-r134a.design.json");
      v.setup(*twin);
      twin->plate.channels.mdotManual = m;
      twin->markPlateInputChanged();
      expectPlateEqual(cryostudio::patchPlateInput(*base, SweepField::ChannelMdot, m), *twin,
                       std::string(v.name) + " channelMdot " + std::to_string(m));
    }
    check(cryostudio::plateSweepRefusal(*app, SweepField::InletT).has_value() == !v.inletT,
          std::string(v.name) + ": inletT applies only to single-phase or supercritical");
    if (v.inletT) {
      for (double t : inlets) {
        auto twin = loadFixture("plate-e1-sample-r134a.design.json");
        v.setup(*twin);
        twin->plate.channels.inletTemperature = t;
        twin->markPlateInputChanged();
        expectPlateEqual(cryostudio::patchPlateInput(*base, SweepField::InletT, t), *twin,
                         std::string(v.name) + " inletT " + std::to_string(t));
      }
    }
    check(cryostudio::plateSweepRefusal(*app, SweepField::HCoolant).has_value() &&
              cryostudio::plateSweepRefusal(*app, SweepField::CoolantT).has_value(),
          std::string(v.name) + ": hCoolant and coolantT are refused with channels");
  }
}

// ---- plate refusals ---------------------------------------------------------------------------

/// A solved loop whose state point 4 lets From-cycle two-phase channels lower.
void solvedLoop(AppState& st) {
  auto r = std::make_shared<cryo::SystemResult>();
  r->ok = true;
  cryo::LoopResult loop;
  loop.loopId = "loop";
  loop.refrigerant = "R134a";
  loop.Te = 263.15;
  loop.massFlow = 0.012;
  cryo::StatePoint p4;
  p4.id = "4";
  p4.P = 2.0e5;
  p4.h = 2.4e5;
  loop.statePoints.push_back(p4);
  r->loops.push_back(loop);
  st.cycleResult = r;
}

void plateRefusals() {
  {
    auto e1 = loadFixture("plate-e1-sample-r134a.design.json");
    check(cryostudio::plateSweepRefusal(*e1, SweepField::HCoolant).has_value(),
          "hCoolant is refused on the E1 fixture");
    check(!cryostudio::plateSweepRefusal(*e1, SweepField::HeatLoad).has_value(),
          "heatLoad applies on the E1 fixture");
  }
  {
    auto fc = loadFixture("plate-e1-sample-r134a.design.json");
    fc->plate.channels.source = cryo::app::ChannelsSource::FromCycle;
    solvedLoop(*fc);
    fc->markPlateInputChanged();
    check(fc->plateInput().has_value() && fc->plateInput()->channels.has_value(),
          "From-cycle two-phase channels lower from the solved loop");
    const auto why = cryostudio::plateSweepRefusal(*fc, SweepField::ChannelMdot);
    check(why.has_value() && why->find("cycle") != std::string::npos,
          "channelMdot is refused on From-cycle two-phase channels");
  }
  {
    auto sf = loadFixture("plate-e0-sample-200w.design.json");
    sf->plate.solveFor.enabled = true;
    sf->plate.solveFor.label = "die";
    sf->markPlateInputChanged();
    for (SweepField f : {SweepField::HeatLoad, SweepField::CoolantT, SweepField::HCoolant}) {
      const auto why = cryostudio::plateSweepRefusal(*sf, f);
      check(why.has_value() && why->find("Solve-for") != std::string::npos,
            std::string("solve-for is refused: ") + cryostudio::sweepFieldName(f));
    }
  }
  {
    auto pool = loadFixture("plate-flooded.design.json");  // a Manual-source pool
    check(!cryostudio::plateSweepRefusal(*pool, SweepField::HeatLoad).has_value(),
          "heatLoad applies to a Manual flooded pool");
    check(cryostudio::plateSweepRefusal(*pool, SweepField::HCoolant).has_value() &&
              cryostudio::plateSweepRefusal(*pool, SweepField::CoolantT).has_value(),
          "coolant T and h are refused on a pool");
    pool->plate.channels.source = cryo::app::ChannelsSource::FromCycle;
    solvedLoop(*pool);
    pool->markPlateInputChanged();
    const auto why = cryostudio::plateSweepRefusal(*pool, SweepField::HeatLoad);
    check(why.has_value() && why->find("coupled") != std::string::npos,
          "a From-cycle flooded pool (coupled) is refused");
  }
  {
    AppState empty;
    check(cryostudio::plateSweepRefusal(empty, SweepField::HeatLoad).has_value(),
          "no plate mesh: refused");
    check(cryostudio::plateSweepRefusal(empty, SweepField::CondenserInletT).has_value(),
          "a cycle field is not a plate field");
  }
}

// ---- cycle patches ----------------------------------------------------------------------------

void expectCycleEqual(const AppState& source, SweepField field, const std::string& nodeId,
                      double value, void (*edit)(cryo::app::PartData&, double),
                      void (*setup)(AppState&), const std::string& fixture,
                      const std::string& what) {
  const cryostudio::CycleSweepBase base = cryostudio::cycleSweepBase(source);
  std::string error;
  const std::optional<cryo::SystemSpec> patched =
      cryostudio::patchCycleSpec(base, field, nodeId, value, &error);
  check(patched.has_value(), what + ": the patched graph compiles " + error);
  auto twin = loadFixture(fixture);
  if (setup) setup(*twin);
  for (const cryo::app::PartNode& n : twin->nodes) {
    if (n.id != nodeId) continue;
    cryo::app::PartData data = n.data;
    edit(data, value);
    twin->updateNodeData(nodeId, data);
    break;
  }
  const std::optional<cryo::app::CycleRunRequest> request = twin->beginRunCycle();
  check(request.has_value(), what + ": beginRunCycle admits the edited graph");
  if (!patched.has_value() || !request.has_value()) return;
  check(request->spec.ambient.has_value(), what + ": the request carries ambient");
  check(specDump(*patched) == specDump(request->spec),
        what + ": to_json(SystemSpec) of the patch equals updateNodeData + beginRunCycle");
}

/// demo1 with its cold plate replaced by an evaporator (no shipped fixture has one).
void evaporatorInsteadOfColdPlate(AppState& st) {
  std::vector<cryo::app::PartNode> nodes = st.nodes;
  for (cryo::app::PartNode& n : nodes) {
    if (n.id == "demo1-plate") {
      cryo::app::EvaporatorData evap;
      evap.UA = 120;
      evap.mediumInletT = 285.15;
      evap.mediumFlowCapacity = 400;
      n.data = evap;
    }
  }
  st.setGraph(nodes, st.edges);
}

void cycleConditions(const std::string& fixture, void (*setup)(AppState&)) {
  auto app = loadFixture(fixture);
  if (setup) setup(*app);
  struct Case {
    SweepField field;
    const char* node;
    double from;
    double to;
    void (*edit)(cryo::app::PartData&, double);
  };
  const Case cases[] = {
      {SweepField::CondenserInletT, "demo1-cond", 288.15, 308.15,
       [](cryo::app::PartData& d, double v) { std::get<cryo::app::CondenserData>(d).mediumInletT = v; }},
      {SweepField::CompressorSpeed, "demo1-comp", 30, 60,
       [](cryo::app::PartData& d, double v) { std::get<cryo::app::CompressorData>(d).speed = v; }},
      {SweepField::ColdPlateQ, "demo1-plate", 500, 1500,
       [](cryo::app::PartData& d, double v) { std::get<cryo::app::ColdPlateData>(d).Q = v; }},
      {SweepField::EvaporatorInletT, "demo1-plate", 275.15, 295.15,
       [](cryo::app::PartData& d, double v) { std::get<cryo::app::EvaporatorData>(d).mediumInletT = v; }},
  };
  for (const Case& c : cases) {
    const bool wantEvaporator = c.field == SweepField::EvaporatorInletT;
    if (wantEvaporator != (setup != nullptr)) continue;
    const std::string label = fixture + " " + cryostudio::sweepFieldName(c.field);
    check(!cryostudio::cycleSweepRefusal(*app, c.field, c.node).has_value(),
          label + ": applies on " + c.node);
    for (double v : cryostudio::sweepPointValues(c.from, c.to, 5)) {
      expectCycleEqual(*app, c.field, c.node, v, c.edit, setup, fixture,
                       label + " " + std::to_string(v));
    }
  }
}

void cyclePatches() {
  cycleConditions("demo1-r290-chiller.json", nullptr);
  cycleConditions("demo1-r290-chiller.json", evaporatorInsteadOfColdPlate);

  // The node's own value reproduces the unedited run's spec.
  auto app = loadFixture("demo1-r290-chiller.json");
  const auto same = cryostudio::patchCycleSpec(cryostudio::cycleSweepBase(*app),
                                               SweepField::CondenserInletT, "demo1-cond", 298.15);
  auto twin = loadFixture("demo1-r290-chiller.json");
  const auto plain = twin->beginRunCycle();
  check(same.has_value() && plain.has_value() && specDump(*same) == specDump(plain->spec),
        "condenserInletT at the node's own 298.15 K equals the plain run's spec");

  // Refusals.
  check(cryostudio::cycleSweepRefusal(*app, SweepField::CondenserInletT, "demo1-comp").has_value(),
        "a field on a node of another kind is refused");
  check(cryostudio::cycleSweepRefusal(*app, SweepField::CondenserInletT, "nope").has_value(),
        "a missing node is refused");
  check(cryostudio::cycleSweepRefusal(*app, SweepField::HeatLoad, "demo1-cond").has_value(),
        "a plate field is not a cycle field");
  auto cascade = loadFixture("demo2-cascade.json");
  const auto linked = cryostudio::cycleSweepRefusal(*cascade, SweepField::ColdPlateQ, "demo2-plate");
  check(linked.has_value() && linked->find("unlink") != std::string::npos,
        "a linked cold-plate Q is refused");
  check(!cryostudio::cycleSweepRefusal(*cascade, SweepField::CondenserInletT, "demo2-cond")
             .has_value(),
        "a cascade sweeps the named condenser");
  AppState broken;
  broken.setGraph({app->nodes.front()}, {});
  check(cryostudio::cycleSweepRefusal(broken, SweepField::CompressorSpeed, "demo1-comp")
            .has_value(),
        "a graph that does not compile is refused");
}

// ---- runner -----------------------------------------------------------------------------------

/// Point 0's record rebuilt now equals `expected` (built while the result was alive).
bool sweepPointRecordStable(const SweepRunner& runner, const cryo::app::RunRecordMeta& meta,
                            const cryo::app::RunRecord& expected) {
  const cryo::app::RunRecord again = cryostudio::sweepPointRecord(runner, 0, meta, "sweep-1");
  if (again.metrics.size() != expected.metrics.size()) return false;
  for (std::size_t i = 0; i < again.metrics.size(); ++i) {
    if (again.metrics[i].key != expected.metrics[i].key ||
        again.metrics[i].value != expected.metrics[i].value) {
      return false;
    }
  }
  return again.ok == expected.ok && again.engineStamp == expected.engineStamp &&
         again.inputFp == expected.inputFp;
}

void runnerBasics() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  SweepPlan plan;
  plan.field = SweepField::HeatLoad;
  plan.from = 100;
  plan.to = 300;
  plan.points = 5;
  std::string refusal;
  std::optional<SweepRunner> runner = SweepRunner::create(*app, plan, refusal);
  check(runner.has_value() && refusal.empty(), "a heat-load sweep on E0 is created");
  if (!runner.has_value()) return;
  check(runner->points().size() == 5 && runner->points()[2].value == 200, "five points, 200 W third");
  check(runner->nextPending() == std::optional<std::size_t>(0), "the first point is next");
  check(plateDump(runner->plateInputFor(2)) == plateDump(*app->plateInput()),
        "point 3 (200 W) equals the unedited input");

  // Edits after the snapshot do not reach the sweep.
  cryo::app::applyLoadSources(*app, scaledRects(*app, 3.0));
  check(plateDump(runner->plateInputFor(2)) != plateDump(*app->plateInput()),
        "an edit after start does not change the sweep's points");

  const cryo::app::EngineJobToken t0{cryo::app::EngineJobKind::Plate, 7};
  runner->markRunning(0, t0, "fnv1a64:0000000000000001");
  check(runner->progressText() == "point 1 of 5", "progress reads point 1 of 5");
  check(runner->runningToken() == std::optional<cryo::app::EngineJobToken>(t0),
        "the running token is the point's");
  auto r = std::make_shared<cryo::PlateSimResult>();
  r->ok = true;
  r->Tmax = 350;
  r->TbaseAvg = 340;
  r->Rjc = 0.1;
  r->totalPower = 100;
  runner->completePlate(0, r, "fnv1a64:0000000000000001");
  runner->markFailed(1, "boom");
  check(runner->settledCount() == 2, "two settled points");
  check(!runner->noEffect(), "one ok point is not 'no effect'");

  const cryo::app::RunRecordMeta meta{"rec-1", "sweep", "2026-11-24T00:00:00Z", "ignored",
                                      "native=x", "cpu"};
  const cryo::app::RunRecord rec0 = cryostudio::sweepPointRecord(*runner, 0, meta, "sweep-1");
  check(rec0.ok && rec0.inputFp == "fnv1a64:0000000000000001" && rec0.sweepId == "sweep-1" &&
            rec0.sweepField == std::optional<std::string>("heatLoad") &&
            rec0.sweepValue == std::optional<double>(100) && !rec0.metrics.empty(),
        "a done point's record carries its fingerprint and sweep fields");
  check(rec0.id == "rec-1" && rec0.label == "sweep" && rec0.createdUtc == "2026-11-24T00:00:00Z" &&
            rec0.backend == "cpu" && rec0.kind == cryo::app::RunKind::Plate,
        "a done point's record takes id, label, createdUtc and backend from meta");
  check(rec0.engineStamp == cryostudio::engineStamp(*r) && rec0.engineStamp != "native=x",
        "a done point's record carries engineStamp(result), taken at completion");
  check(runner->points()[0].record.has_value() &&
            runner->points()[0].record->metrics.size() ==
                cryo::app::recordFromPlate(*r, {}).metrics.size() &&
            runner->points()[0].record->metrics.front().value == 350,
        "a done point keeps recordFromPlate's key results, not the full result");
  r.reset();
  check(sweepPointRecordStable(*runner, meta, rec0),
        "the point's record does not depend on the result staying alive");
  const cryo::app::RunRecord rec1 = cryostudio::sweepPointRecord(*runner, 1, meta, "sweep-1");
  check(!rec1.ok && rec1.error == std::optional<std::string>("boom") && rec1.metrics.empty(),
        "a failed point's record is an error row");
  check(rec1.engineStamp == "native=x" && !runner->points()[1].record.has_value(),
        "a failed point has no record of its own; its row takes meta's engineStamp");

  auto r2 = std::make_shared<cryo::PlateSimResult>();
  r2->ok = true;
  r2->Tmax = 350;
  r2->TbaseAvg = 340;
  r2->Rjc = 0.1;
  r2->totalPower = 100;
  const cryo::app::EngineJobToken t2{cryo::app::EngineJobKind::Plate, 8};
  runner->markRunning(2, t2, "fnv1a64:0000000000000002");
  runner->completePlate(2, r2, "fnv1a64:0000000000000002");
  check(runner->noEffect(), "two identical ok results read 'no effect'");
  runner->cancel();
  check(runner->state() == cryostudio::SweepState::Cancelled && !runner->nextPending().has_value(),
        "cancel stops the sweep and keeps the settled points");
  check(runner->settledCount() == 3, "cancel keeps the three settled points");

  plan.points = 0;
  check(!SweepRunner::create(*app, plan, refusal).has_value() && !refusal.empty(),
        "an invalid plan is refused with a reason");
}

}  // namespace

// ---- E18 ruling 39 (v): a generated plate that fails the void invariant ------------------------
// beginRunPlate refuses it; the sweep, which submits through plateRunInputs(), refuses it with
// the same text and submits no point.
void generatedVoidRefusal() {
  const std::vector<SweepField> plateFields{SweepField::HeatLoad, SweepField::ChannelMdot,
                                            SweepField::InletT, SweepField::CoolantT,
                                            SweepField::HCoolant};
  AppState s;
  s.engineReady({});
  s.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
  s.plate.discretization =
      cryo::DiscretizationSpec{1, cryo::DiscretizationMode::Uniform, std::nullopt};
  s.plate.voxelSize = 0.0005;
  s.markPlateInputChanged();
  check(!s.coldPlateGeneratorStatus().voidRefusal, "void sweep: 8 bores at 0.5 mm hold");
  for (SweepField f : plateFields) {
    const auto why = cryostudio::plateSweepRefusal(s, f);
    check(!why.has_value() || why->find("enclosed") == std::string::npos,
          std::string("void sweep: a plate that holds is not refused for voids: ") +
              cryostudio::sweepFieldName(f));
  }
  // The cell size alone makes the plate fail (no edit of the plate).
  s.plate.voxelSize = 0.0025;
  s.markPlateInputChanged();
  const std::optional<std::string> voids = s.coldPlateGeneratorStatus().voidRefusal;
  check(voids.has_value() && s.plateRunInputs().has_value(),
        "void sweep: 2.5 mm cells fail the invariant while plateRunInputs() still lowers");
  for (SweepField f : plateFields) {
    check(voids.has_value() && cryostudio::plateSweepRefusal(s, f) == voids,
          std::string("void sweep: refused with Run's text: ") + cryostudio::sweepFieldName(f));
  }
  SweepPlan plan;
  plan.field = SweepField::HeatLoad;
  plan.from = 10.0;
  plan.to = 30.0;
  plan.points = 3;
  std::string refusal;
  const auto resultBefore = s.plate.result;
  const auto revisionBefore = s.plateInputRevision;
  check(!SweepRunner::create(s, plan, refusal).has_value() && voids && refusal == *voids,
        "void sweep: the runner refuses the sweep with Run's text, so no point is submitted");
  check(s.plate.result == resultBefore && s.plateInputRevision == revisionBefore &&
            !s.plate.running,
        "void sweep: the refusal leaves plate.result and the revision alone");
  // Run refuses the same state with the same text.
  check(!s.beginRunPlate() && s.plate.result && !s.plate.result->ok &&
            s.plate.result->error == voids,
        "void sweep: beginRunPlate refuses the same state with the same text");
  // Detach: the plate is no longer generated, so the invariant no longer applies.
  s.detachColdPlateGenerator();
  const auto after = cryostudio::plateSweepRefusal(s, SweepField::HeatLoad);
  check(!after.has_value() || after->find("enclosed") == std::string::npos,
        "void sweep: a detached plate is not refused for voids");
}

int main() {
  spacingAndPlan();
  heatLoadPatches();
  coolantPatches();
  channelPatches();
  plateRefusals();
  generatedVoidRefusal();
  cyclePatches();
  runnerBasics();
  if (failures != 0) {
    std::fprintf(stderr, "sweep_runner: %d of %d checks failed\n", failures, checks);
    return 1;
  }
  std::printf("sweep_runner: all %d checks passed\n", checks);
  return 0;
}
