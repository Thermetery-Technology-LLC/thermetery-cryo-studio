// E13/P2 (D-E13-17) — the persisted `plate.loop` block's pure helpers (cryo/app/plate_loop_config):
// station ids, branch-major power scales (lookup / resize / canonical form), the N × M station
// instantiation off ONE plate input (rect AND body powers scaled, scale-1 stations byte-untouched),
// the flat-index station accessor and the hottest-station selection on a hand-built result.
// Every numeric pin is an exact `==` on values the test itself authored.
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/plate_loop_config.hpp"
#include "golden.hpp"
#include "json_adapters.hpp"  // to_json(LoadMap) — the byte-untouched comparison on scale-1 stations

using cryo::HeatSourceRect;
using cryo::PlateLoopBranchResult;
using cryo::PlateLoopBranchSpec;
using cryo::PlateLoopResult;
using cryo::PlateLoopStationResult;
using cryo::PlateLoopStationSpec;
using cryo::PlateSimInput;
using cryo::SourceBodySpec;
using cryo::app::PlateLoopUI;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

PlateSimInput baseInput() {
  PlateSimInput in;
  in.mesh.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"copper", 390};
  in.hCoolant = 5000;
  in.Tcoolant = 300;
  in.load.sources = {HeatSourceRect{0.01, 0.01, 0.04, 0.04, 120.0, std::string("die")}};
  SourceBodySpec body;
  body.id = "gpu-0";
  body.x = 0.012;
  body.y = 0.015;
  body.w = 0.016;
  body.d = 0.03;
  body.h = 0.002;
  body.power = 100.0;
  // E14/M1 (D-E14-4): region watts are ABSOLUTE, so they must ride the same guarded scale
  // branch as the body's own power or a scaled station under-applies / oversubscribes.
  cryo::HeatRegionSpec hot;
  hot.id = "gpu-0.hot";
  hot.x = 0.004;
  hot.y = 0.0075;
  hot.w = 0.008;
  hot.d = 0.015;
  hot.h = 0.002;
  hot.power = 60.0;
  body.regions = {hot};
  in.sourceBodies = {body};
  return in;
}

PlateLoopStationResult station(const std::string& id, bool ok, double Tmax) {
  PlateLoopStationResult s;
  s.id = id;
  s.plate.ok = ok;
  s.plate.Tmax = Tmax;
  return s;
}

void idsAndCounts() {
  check(cryo::app::loopBranchId(1) == "b1" && cryo::app::loopBranchId(16) == "b16",
        "loopBranchId is the 1-based ASCII b{i}");
  check(cryo::app::loopStationId(1, 1) == "b1s1" && cryo::app::loopStationId(2, 8) == "b2s8",
        "loopStationId is the 1-based ASCII b{i}s{j}");
  PlateLoopUI ui;
  ui.branches = 3;
  ui.stationsPerBranch = 4;
  check(cryo::app::loopStationCount(ui) == 12, "loopStationCount = branches * stationsPerBranch");
  check(cryo::app::kLoopMaxBranches == 16 && cryo::app::kLoopMaxStationsPerBranch == 8,
        "the authoring ceilings are 16 branches x 8 stations");
}

void powerScaleLookup() {
  PlateLoopUI ui;
  ui.branches = 2;
  ui.stationsPerBranch = 2;
  check(cryo::app::powerScaleAt(ui, 1, 1) == 1.0 && cryo::app::powerScaleAt(ui, 2, 2) == 1.0,
        "an EMPTY scale vector reads 1 everywhere (the canonical form)");
  ui.powerScales = {1.0, 1.0, 1.5, 1.5};
  check(cryo::app::powerScaleAt(ui, 1, 1) == 1.0 && cryo::app::powerScaleAt(ui, 1, 2) == 1.0 &&
            cryo::app::powerScaleAt(ui, 2, 1) == 1.5 && cryo::app::powerScaleAt(ui, 2, 2) == 1.5,
        "powerScaleAt is branch-major: (b, s) -> scales[(b-1)*S + (s-1)]");
  check(cryo::app::powerScaleAt(ui, 0, 1) == 1.0 && cryo::app::powerScaleAt(ui, 3, 1) == 1.0 &&
            cryo::app::powerScaleAt(ui, 1, 3) == 1.0,
        "an out-of-range (b, s) reads 1 rather than indexing past the vector");
  ui.powerScales = {2.0};  // shorter than B*S — the missing tail reads 1
  check(cryo::app::powerScaleAt(ui, 1, 1) == 2.0 && cryo::app::powerScaleAt(ui, 2, 2) == 1.0,
        "a short scale vector reads 1 past its end");
}

void resizeAndCanonical() {
  // 2 x 2 -> 3 x 1: b1s1 and b2s1 survive (their (b, s) still exists), the new b3s1 pads 1.
  const std::vector<double> old{1.1, 1.2, 1.3, 1.4};
  const std::vector<double> resized = cryo::app::resizedPowerScales(old, 2, 2, 3, 1);
  check(resized.size() == 3 && resized[0] == 1.1 && resized[1] == 1.3 && resized[2] == 1.0,
        "resize 2x2 -> 3x1 keeps b1s1, b2s1 and pads b3s1 with 1");
  // 2 x 2 -> 2 x 3: every old (b, s) survives at its NEW branch-major slot, s = 3 pads 1.
  const std::vector<double> widened = cryo::app::resizedPowerScales(old, 2, 2, 2, 3);
  check(widened.size() == 6 && widened[0] == 1.1 && widened[1] == 1.2 && widened[2] == 1.0 &&
            widened[3] == 1.3 && widened[4] == 1.4 && widened[5] == 1.0,
        "resize 2x2 -> 2x3 re-slots every surviving (b, s) and pads the new column");
  check(cryo::app::resizedPowerScales({}, 0, 0, 2, 2) == std::vector<double>(4, 1.0),
        "resize from an empty (canonical) vector pads 1 everywhere");
  check(cryo::app::resizedPowerScales(old, 2, 2, 0, 2).empty(),
        "resize to a zero-branch shape yields an empty vector");

  check(cryo::app::canonicalPowerScales({1.0, 1.0, 1.0, 1.0}).empty(),
        "all-ones canonicalizes to EMPTY (no powerScales key)");
  check(cryo::app::canonicalPowerScales({}).empty(), "empty stays empty");
  const std::vector<double> mixed = cryo::app::canonicalPowerScales({1.0, 1.0, 1.5, 1.5});
  check(mixed.size() == 4 && mixed[2] == 1.5, "a non-canonical vector is returned verbatim");
}

void instantiation() {
  const PlateSimInput base = baseInput();
  PlateLoopUI ui;
  ui.branches = 2;
  ui.stationsPerBranch = 2;
  ui.powerScales = {1.0, 1.0, 1.5, 1.5};
  const std::vector<PlateLoopBranchSpec> branches = cryo::app::instantiateLoopStations(base, ui);
  check(branches.size() == 2 && branches[0].id == "b1" && branches[1].id == "b2",
        "2x2 instantiates two branches b1, b2");
  check(branches[0].stations.size() == 2 && branches[1].stations.size() == 2,
        "2x2 instantiates two stations per branch");
  if (branches.size() != 2 || branches[0].stations.size() != 2 ||
      branches[1].stations.size() != 2) {
    return;
  }
  check(branches[0].stations[0].id == "b1s1" && branches[0].stations[1].id == "b1s2" &&
            branches[1].stations[0].id == "b2s1" && branches[1].stations[1].id == "b2s2",
        "station ids are [b1s1, b1s2, b2s1, b2s2] in branch-major order");
  // Scale 1 ⇒ the copied input is byte-untouched (load map + bodies + every other field).
  for (const PlateLoopStationSpec& s : branches[0].stations) {
    check(nlohmann::json(s.input.load) == nlohmann::json(base.load),
          "a scale-1 station carries the base load map byte-for-byte");
    check(s.input.sourceBodies.size() == 1 && s.input.sourceBodies[0].power == 100.0,
          "a scale-1 station carries the base body power untouched");
    check(s.input.sourceBodies[0].regions.size() == 1 &&
              s.input.sourceBodies[0].regions[0].power == 60.0,
          "a scale-1 station carries the base REGION power untouched (no arithmetic at all)");
    check(s.input.mesh.positions == base.mesh.positions && s.input.voxelSize == base.voxelSize &&
              s.input.material.k == base.material.k && s.input.hCoolant == base.hCoolant &&
              s.input.Tcoolant == base.Tcoolant,
          "a scale-1 station copies the whole plate input");
  }
  // Scale 1.5 ⇒ rect AND body power multiplied (exact doubles: 120 * 1.5, 100 * 1.5).
  for (const PlateLoopStationSpec& s : branches[1].stations) {
    check(s.input.load.sources.size() == 1 && s.input.load.sources[0].power == 180.0,
          "a scaled station multiplies the rect power: 120 -> 180.0");
    check(s.input.sourceBodies.size() == 1 && s.input.sourceBodies[0].power == 150.0,
          "a scaled station multiplies the body power: 100 -> 150.0");
    check(s.input.sourceBodies[0].regions.size() == 1 &&
              s.input.sourceBodies[0].regions[0].power == 90.0,
          "a scaled station multiplies the region power too: 60 -> 90.0");
    check(s.input.sourceBodies[0].regions[0].power <= s.input.sourceBodies[0].power,
          "the scaled region stays within the scaled body (no synthetic oversubscription)");
    check(s.input.load.sources[0].label == std::optional<std::string>("die") &&
              s.input.sourceBodies[0].id == "gpu-0" &&
              s.input.sourceBodies[0].regions[0].id == "gpu-0.hot" &&
              s.input.sourceBodies[0].regions[0].w == 0.008,
          "scaling touches ONLY power — labels/ids/geometry ride verbatim");
  }
  // An empty scale vector ⇒ every station is the base input (a 1x1 loop IS the plain plate).
  PlateLoopUI one;
  const std::vector<PlateLoopBranchSpec> single = cryo::app::instantiateLoopStations(base, one);
  check(single.size() == 1 && single[0].stations.size() == 1 && single[0].stations[0].id == "b1s1" &&
            nlohmann::json(single[0].stations[0].input.load) == nlohmann::json(base.load),
        "the default PlateLoopUI instantiates exactly one b1s1 station carrying the base input");
  // Out-of-range counts clamp to the authoring ceilings rather than allocating past them.
  PlateLoopUI wild;
  wild.branches = 99;
  wild.stationsPerBranch = 0;
  const std::vector<PlateLoopBranchSpec> clamped = cryo::app::instantiateLoopStations(base, wild);
  check(clamped.size() == static_cast<std::size_t>(cryo::app::kLoopMaxBranches) &&
            clamped[0].stations.size() == 1,
        "branches clamp to kLoopMaxBranches and stationsPerBranch floors at 1");
}

void stationAccessAndHottest() {
  PlateLoopResult r;
  PlateLoopBranchResult b1;
  b1.id = "b1";
  b1.stations = {station("b1s1", true, 310.0), station("b1s2", true, 325.0)};
  PlateLoopBranchResult b2;
  b2.id = "b2";
  b2.stations = {station("b2s1", true, 325.0), station("b2s2", false, 999.0)};
  r.branches = {b1, b2};

  check(cryo::app::loopStationCount(r) == 4, "loopStationCount sums every branch");
  check(cryo::app::loopStationAt(r, 0) != nullptr && cryo::app::loopStationAt(r, 0)->id == "b1s1" &&
            cryo::app::loopStationAt(r, 2)->id == "b2s1" && cryo::app::loopStationAt(r, 3)->id == "b2s2",
        "loopStationAt walks the flat branch-major index across branches");
  check(cryo::app::loopStationAt(r, -1) == nullptr && cryo::app::loopStationAt(r, 4) == nullptr,
        "loopStationAt is nullptr outside [0, count)");
  check(cryo::app::loopStationAt(r, 3) == &r.branches[1].stations[1],
        "loopStationAt returns a pointer INTO the result (the aliasing contract)");

  // argmax Tmax over ok stations: b1s2 (325) and b2s1 (325) tie ⇒ the LOWER flat index (1); the
  // failed b2s2 with Tmax 999 is excluded outright.
  check(cryo::app::hottestLoopStation(r) == 1,
        "hottest = argmax Tmax over ok stations, ties to the lowest flat index, failed excluded");
  r.branches[1].stations[0].plate.Tmax = 330.0;
  check(cryo::app::hottestLoopStation(r) == 2, "a strictly hotter later station wins");
  r.branches[1].stations[0].plate.Tmax = std::numeric_limits<double>::quiet_NaN();
  check(cryo::app::hottestLoopStation(r) == 1, "a NaN Tmax never wins the argmax");

  PlateLoopResult none;
  check(cryo::app::hottestLoopStation(none) == 0 && cryo::app::loopStationCount(none) == 0 &&
            cryo::app::loopStationAt(none, 0) == nullptr,
        "an empty result: hottest 0, count 0, no station");
  PlateLoopResult allFailed;
  allFailed.branches = {b2};
  allFailed.branches[0].stations[0].plate.ok = false;
  check(cryo::app::hottestLoopStation(allFailed) == 0, "no ok station ⇒ 0");
}

}  // namespace

int main() {
  idsAndCounts();
  powerScaleLookup();
  resizeAndCanonical();
  instantiation();
  stationAccessAndHottest();
  return exitCode();
}
