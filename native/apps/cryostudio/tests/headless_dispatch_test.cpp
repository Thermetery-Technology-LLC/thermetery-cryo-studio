// ============================================================================================
// headless_dispatch_test.cpp — exhaustive native-shell selector and precedence contract.
// ============================================================================================
#include <cstdio>
#include <optional>

#include "headless_dispatch.hpp"

namespace {

using cryostudio::HeadlessCommand;
using cryostudio::Options;

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

void expect(const Options& opts, std::optional<HeadlessCommand> wanted, const char* message) {
  check(cryostudio::selectHeadlessCommand(opts) == wanted, message);
}

void modifiersDoNotSelect() {
  Options opts;
  opts.frameLimited = true;
  opts.frames = 12;
  opts.openPath = "design.json";
  opts.meshPath = "plate.stl";
  opts.camAz = 42.5;
  opts.camEl = -12.25;
  opts.saveRtOut = "saved.json";
  opts.loadDemo = "demo";
  opts.dumpResultsJson = "result.json";
  opts.checkGolden = "expected.json";
  opts.checkSpec = "case.json";
  opts.demoRun = "window-demo";
  opts.checkLayout = "layout-golden.json";
  opts.selectNode = "compressor-1";
  opts.plateBackend = "gpu";
  opts.plateDemo = "plate-design.json";
  opts.view3d = 7;
  opts.importStl = "cad.stl";
  opts.ws.checkWorkshop = "scene-golden.json";
  opts.ws.wsCamera = "top";
  opts.ws.autoRoute = true;
  opts.ws.wsDemo = true;
  opts.ws.checkRouteSpec = "route-case.json";

  expect(opts, std::nullopt, "modifiers and window-staging fields do not select a command");
}

void compoundSelectors() {
  Options opts;
  opts.runPlateHeadless = true;
  expect(opts, HeadlessCommand::PlateE2e, "--run-plate selects plate E2E");
  opts = {};
  opts.plateUseSample = true;
  expect(opts, HeadlessCommand::PlateE2e, "--plate-use-sample selects plate E2E");
  opts = {};
  opts.dumpPlateJson = "plate.json";
  expect(opts, HeadlessCommand::PlateE2e, "--dump-plate-json selects plate E2E");
  opts = {};
  opts.checkInputVsLower = true;
  expect(opts, HeadlessCommand::PlateE2e, "--check-input-vs-lower selects plate E2E");
  opts = {};
  opts.plateAsync = true;
  expect(opts, HeadlessCommand::PlateE2e, "--plate-async selects plate E2E");
  opts = {};
  opts.checkPlateMesh = "66x66x79,0.1";
  expect(opts, HeadlessCommand::PlateE2e, "--check-plate-mesh selects plate E2E");

  opts = {};
  opts.ws.dumpWorkshop = "scene.json";
  expect(opts, HeadlessCommand::Workshop, "--dump-workshop selects workshop CLI");
  opts = {};
  opts.ws.wsImage = "scene.bmp";
  expect(opts, HeadlessCommand::Workshop, "--ws-image selects workshop CLI");
  opts = {};
  opts.ws.wsE2eDump = "edited.json";
  expect(opts, HeadlessCommand::Workshop, "--ws-e2e-dump selects workshop CLI");
}

void exactPrecedence() {
  Options opts;
  opts.wsSmoke = true;
  opts.dumpFieldPath = "field.bmp";
  opts.dump3dPath = "surface.bmp";
  opts.solveAsync = true;
  opts.saveRtIn = "in.json";
  opts.runPlateHeadless = true;
  opts.dumpGraphLayout = "layout.json";
  opts.ws.dumpWorkshop = "workshop.json";
  opts.runCycle = true;
  opts.printCredits = true;

  expect(opts, HeadlessCommand::WorkshopSmoke, "workshop smoke has first priority");
  opts.wsSmoke = false;
  expect(opts, HeadlessCommand::FieldDump, "field dump precedes every remaining command");
  opts.dumpFieldPath.clear();
  expect(opts, HeadlessCommand::Surface3dDump, "3D dump precedes every remaining command");
  opts.dump3dPath.clear();
  expect(opts, HeadlessCommand::LegacyPlateAsync,
         "legacy async plate check precedes every remaining command");
  opts.solveAsync = false;
  expect(opts, HeadlessCommand::SaveRoundTrip,
         "save round-trip precedes every remaining command");
  opts.saveRtIn.clear();
  expect(opts, HeadlessCommand::PlateE2e, "plate E2E precedes every remaining command");
  opts.runPlateHeadless = false;
  expect(opts, HeadlessCommand::BuilderLayout,
         "builder layout precedes every remaining command");
  opts.dumpGraphLayout.clear();
  expect(opts, HeadlessCommand::Workshop, "workshop CLI precedes cycle and credits");
  opts.ws.dumpWorkshop.clear();
  expect(opts, HeadlessCommand::Cycle, "cycle precedes credits");
  opts.runCycle = false;
  expect(opts, HeadlessCommand::Credits, "credits is the final headless command");
  opts.printCredits = false;
  expect(opts, std::nullopt, "clearing every selector reaches the windowed shell");
}

}  // namespace

int main() {
  expect(Options{}, std::nullopt, "default options reach the windowed shell");
  modifiersDoNotSelect();
  compoundSelectors();
  exactPrecedence();
  return failures == 0 ? 0 : 1;
}
