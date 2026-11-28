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
  opts.acceptLegacyBindings = true;
  opts.ws.checkWorkshop = "scene-golden.json";
  opts.ws.wsCamera = "top";
  opts.ws.autoRoute = true;
  opts.ws.wsDemo = true;
  opts.ws.checkRouteSpec = "route-case.json";
  // E9/α + v0.5: the modifiers the range added. `openTransient` matters most — its ENTIRE contract
  // is that --open-transient stages the windowed shell and must NOT select a headless command, and
  // nothing pinned that. The two numeric spec fallbacks and the gamma flag are likewise pure
  // modifiers: they tune a march but never choose one.
  opts.openTransient = true;
  opts.transientDurationS = 5.0;
  opts.transientDtMaxS = 1.0;
  opts.transientGamma = true;
  opts.plateSolveFor = cryostudio::PlatePowerTarget{"die", 85.0};

  expect(opts, std::nullopt, "modifiers and window-staging fields do not select a command");
}

void compoundSelectors() {
  Options opts;
  opts.listPlateDevices = true;
  expect(opts, HeadlessCommand::ListPlateDevices, "compute device listing needs no window");
  opts = {};
  opts.savePlateProject = "embedded.json";
  expect(opts, HeadlessCommand::PlateE2e, "--save-plate-project selects headless project migration");
  opts = {};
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
  // v0.5 (D-V5-6): the SEVENTH PlateE2e disjunct. `|| opts.plateCoupled` could be deleted and no
  // ctest, script or CI job would notice — nothing in the tree passes --plate-coupled, and the
  // recorded v0.5/v0.6 live-rig proofs all also pass --dump-plate-json, itself a PlateE2e selector.
  opts = {};
  opts.plateCoupled = true;
  expect(opts, HeadlessCommand::PlateE2e, "--plate-coupled selects plate E2E");

  // E13/P2 (D-E13-17): the two loop disjuncts. The loop path lives inside plate_e2e_cli, so
  // both flags must reach HeadlessCommand::PlateE2e on their own.
  opts = {};
  opts.runPlateLoop = true;
  expect(opts, HeadlessCommand::PlateE2e, "--run-plate-loop selects plate E2E");
  opts = {};
  opts.dumpPlateLoopJson = "loop.json";
  expect(opts, HeadlessCommand::PlateE2e, "--dump-plate-loop-json selects plate E2E");

  // E9/α: the two arms the range added. Both were absent from this "exhaustive selector contract".
  opts = {};
  opts.runTransient = true;
  expect(opts, HeadlessCommand::Transient, "--run-transient selects the transient command");
  opts = {};
  opts.dumpTransientJson = "transient.json";
  expect(opts, HeadlessCommand::Transient, "--dump-transient-json selects the transient command");
  opts = {};
  opts.checkTransientGoldens = true;
  expect(opts, HeadlessCommand::TransientGoldens,
         "--check-transient-goldens selects the golden-family gate");
  // E10β: the SLHX validation gate arm.
  opts = {};
  opts.checkSlhxValidation = true;
  expect(opts, HeadlessCommand::SlhxValidation,
         "--check-slhx-validation selects the SLHX validation gate");
  // E15/M0: the coolant property-source gate arm.
  opts = {};
  opts.checkCoolantTableIn = "fluid.json";
  opts.checkCoolantTableOut = "table.json";
  expect(opts, HeadlessCommand::CoolantTable,
         "--check-coolant-table selects the coolant table gate");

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
  opts.surfaceSmoke = true;
  opts.previewBenchmark = true;
  opts.dumpFieldPath = "field.bmp";
  opts.dump3dPath = "surface.bmp";
  opts.solveAsync = true;
  opts.saveRtIn = "in.json";
  opts.checkTransientGoldens = true;
  opts.checkSlhxValidation = true;
  opts.checkCoolantTableIn = "fluid.json";
  opts.checkCoolantTableOut = "table.json";
  opts.runTransient = true;
  opts.runPlateHeadless = true;
  opts.dumpGraphLayout = "layout.json";
  opts.ws.dumpWorkshop = "workshop.json";
  opts.runCycle = true;
  opts.printCredits = true;

  expect(opts, HeadlessCommand::WorkshopSmoke, "workshop smoke has first priority");
  opts.wsSmoke = false;
  expect(opts, HeadlessCommand::SurfaceSmoke, "surface smoke precedes preview benchmark");
  opts.surfaceSmoke = false;
  expect(opts, HeadlessCommand::PreviewBenchmark, "preview benchmark precedes field dump");
  opts.previewBenchmark = false;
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
  // E9/α: both transient arms sit between SaveRoundTrip and PlateE2e, goldens first.
  expect(opts, HeadlessCommand::TransientGoldens,
         "the golden-family gate precedes the transient march");
  opts.checkTransientGoldens = false;
  // E10β: the SLHX validation gate sits between the golden-family gate and the march.
  expect(opts, HeadlessCommand::SlhxValidation,
         "the SLHX validation gate precedes the transient march");
  opts.checkSlhxValidation = false;
  // E15/M0: the coolant table gate sits between the SLHX gate and the march.
  expect(opts, HeadlessCommand::CoolantTable,
         "the coolant table gate precedes the transient march");
  opts.checkCoolantTableIn.clear();
  expect(opts, HeadlessCommand::Transient, "the transient march precedes plate E2E");
  opts.runTransient = false;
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

// E18 2E.7: the sweep family. Each of its three flags selects the sweep on its own (the command
// reports a missing --sweep), and the sweep is selected BEFORE PlateE2e and Cycle, which share
// --open and the plate-source modifiers with it; the dedicated gates and the transient march stay
// ahead of it, as they are ahead of PlateE2e. parseArgs refuses these combinations on a real
// command line; this pins the order for an Options value built directly.
void sweepPrecedence() {
  Options opts;
  opts.sweep = cryostudio::SweepOption{"heatLoad", 100, 300, 5};
  expect(opts, HeadlessCommand::Sweep, "--sweep selects the sweep");
  opts = {};
  opts.sweepNode = "demo1-cond";
  expect(opts, HeadlessCommand::Sweep, "--sweep-node selects the sweep");
  opts = {};
  opts.dumpSweepCsv = "out.csv";
  expect(opts, HeadlessCommand::Sweep, "--dump-sweep-csv selects the sweep");

  opts = {};
  opts.sweep = cryostudio::SweepOption{"heatLoad", 100, 300, 5};
  opts.openPath = "design.json";
  opts.plateUseSample = true;
  opts.importStl = "cad.stl";
  opts.plateBackend = "gpu";
  opts.cpuThreads = 4;
  opts.exportTime = "2026-01-01T00:00:00Z";
  expect(opts, HeadlessCommand::Sweep,
         "the sweep keeps its plate-source modifiers (--plate-use-sample selects PlateE2e alone)");

  opts.runPlateHeadless = true;
  opts.runPlateLoop = true;
  opts.dumpPlateJson = "plate.json";
  opts.savePlateProject = "embedded.json";
  opts.dumpGraphLayout = "layout.json";
  opts.ws.dumpWorkshop = "workshop.json";
  opts.runCycle = true;
  opts.printCredits = true;
  expect(opts, HeadlessCommand::Sweep, "the sweep precedes PlateE2e, BuilderLayout, Workshop, "
                                       "Cycle and Credits");

  opts.runTransient = true;
  expect(opts, HeadlessCommand::Transient, "the transient march precedes the sweep");
  opts.runTransient = false;
  opts.checkCoolantTableIn = "fluid.json";
  opts.checkCoolantTableOut = "table.json";
  expect(opts, HeadlessCommand::CoolantTable, "the coolant table gate precedes the sweep");
  opts.checkCoolantTableIn.clear();
  opts.checkCoolantTableOut.clear();
  opts.saveRtIn = "in.json";
  expect(opts, HeadlessCommand::SaveRoundTrip, "save round-trip precedes the sweep");
  opts.saveRtIn.clear();
  expect(opts, HeadlessCommand::Sweep, "clearing the earlier selectors reaches the sweep again");
  opts.sweep.reset();
  expect(opts, HeadlessCommand::PlateE2e, "without the sweep flags PlateE2e is selected");
}

}  // namespace

int main() {
  expect(Options{}, std::nullopt, "default options reach the windowed shell");
  modifiersDoNotSelect();
  compoundSelectors();
  exactPrecedence();
  sweepPrecedence();
  return failures == 0 ? 0 : 1;
}
