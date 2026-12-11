// ============================================================================================
// sweep_panel_model_test.cpp — the Sweep window's model (E18 2E.6), ctest
// cryostudio::sweep_panel_model. The form's units and validity, which inputs apply (through
// sweep_runner's refusals, on real fixtures), the refusal cache, the void-check refusal Run
// gives, the status and Cancel wording (E18 [F] ruling 36), the table rows, the plot series and
// the CSV in screen units with 1C's stamp block. Points are driven with synthetic completions,
// as sweep_runner_test does; nothing here solves.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/run_record.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/stl.hpp"  // meshBounds (E19: the 1.5e9-cell plate)
#include "../../../libs/plate/tests/address_space_limit.hpp"  // E19: no grid-sized work
#include "export_stamp.hpp"
#include "golden.hpp"  // cryo::testing::validationRoot
#include "sweep_runner.hpp"
#include "ui/sweep_panel_model.hpp"
#include "window_async_controller.hpp"

namespace {

using cryo::app::AppState;
using cryostudio::SweepField;
using cryostudio::SweepPlan;
using cryostudio::SweepRunner;
using cryostudio::SweepTarget;
namespace ui = cryostudio::ui;

int failures = 0;
int checks = 0;

void check(bool condition, const std::string& message) {
  ++checks;
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream s;
  s << in.rdbuf();
  return s.str();
}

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

std::shared_ptr<cryo::PlateSimResult> plateResult(double tmaxK, double rjc, double power) {
  auto r = std::make_shared<cryo::PlateSimResult>();
  r->ok = true;
  r->Tmax = tmaxK;
  r->TbaseAvg = tmaxK - 5;
  r->Rjc = rjc;
  r->totalPower = power;
  return r;
}

cryo::app::EngineJobToken plateToken(uint64_t g) {
  return cryo::app::EngineJobToken{cryo::app::EngineJobKind::Plate, g};
}

/// The CSV's data lines (after the stamp block and the header).
std::vector<std::string> csvLines(const std::string& csv) {
  std::vector<std::string> lines;
  std::istringstream in(csv);
  std::string line;
  while (std::getline(in, line)) lines.push_back(line);
  return lines;
}

std::vector<std::string> splitComma(const std::string& line) {
  std::vector<std::string> out;
  std::string cell;
  for (char c : line) {
    if (c == ',') {
      out.push_back(cell);
      cell.clear();
    } else {
      cell += c;
    }
  }
  out.push_back(cell);
  return out;
}

// ---- units and the plan ------------------------------------------------------------------------

void unitsAndPlan() {
  check(ui::sweepFieldsOf(SweepTarget::Plate).size() == 5 &&
            ui::sweepFieldsOf(SweepTarget::Cycle).size() == 4,
        "five plate fields and four cycle fields are offered");
  for (SweepTarget t : {SweepTarget::Plate, SweepTarget::Cycle})
    for (SweepField f : ui::sweepFieldsOf(t))
      check(cryostudio::sweepFieldTarget(f) == t, "a field is listed under its own target");

  ui::SweepForm form;
  form.field = SweepField::CoolantT;
  form.from = 20;
  form.to = 40;
  form.points = 3;
  SweepPlan plan = ui::sweepPlanFromForm(form);
  check(plan.from == 293.15 && plan.to == 313.15 && plan.points == 3 && plan.nodeId.empty(),
        "a temperature in °C becomes K in the plan");
  form.field = SweepField::ChannelMdot;
  form.from = 2;
  form.to = 8;
  plan = ui::sweepPlanFromForm(form);
  check(plan.from == 0.002 && plan.to == 0.008, "g/s becomes kg/s");
  form.field = SweepField::CompressorSpeed;
  form.from = 3000;
  form.to = 6000;
  form.nodeId = "c1";
  plan = ui::sweepPlanFromForm(form);
  check(plan.from == 50 && plan.to == 100 && plan.nodeId == "c1", "rpm becomes rev/s");
  form.field = SweepField::HeatLoad;
  plan = ui::sweepPlanFromForm(form);
  check(plan.from == 3000 && plan.nodeId.empty(), "W stays W; a plate plan carries no node");
  for (SweepField f : {SweepField::HeatLoad, SweepField::ChannelMdot, SweepField::InletT,
                       SweepField::HCoolant, SweepField::CompressorSpeed}) {
    const double si = 123.25;
    check(std::fabs(ui::sweepValueFromScreen(f, ui::sweepValueToScreen(f, si)) - si) < 1e-9,
          std::string("screen units round-trip: ") + cryostudio::sweepFieldName(f));
  }
  check(std::string(ui::sweepFieldScreenUnit(SweepField::InletT)) == "\xC2\xB0" "C" &&
            std::string(ui::sweepFieldScreenUnit(SweepField::CompressorSpeed)) == "rpm" &&
            std::string(ui::sweepFieldScreenUnit(SweepField::ChannelMdot)) == "g/s",
        "screen units: °C, rpm, g/s");
}

// ---- validity and applicability ----------------------------------------------------------------

void plateApplicability() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  ui::SweepForm form = ui::sweepFormForField(*app, ui::SweepForm{}, SweepField::HeatLoad);
  check(form.from == 100 && form.to == 300 && form.points == 5 && form.nodeId.empty(),
        "heat load on the 200 W sample defaults to 100 to 300 W");
  check(!ui::sweepFieldRefusal(*app, form).has_value(), "heat load applies on E0");
  check(ui::sweepFieldRefusal(*app, form) == cryostudio::plateSweepRefusal(*app, SweepField::HeatLoad),
        "applicability is sweep_runner's plateSweepRefusal");
  ui::SweepForm h = ui::sweepFormForField(*app, form, SweepField::HCoolant);
  check(!ui::sweepFieldRefusal(*app, h).has_value(), "coolant h applies without channels");
  ui::SweepForm in = ui::sweepFormForField(*app, form, SweepField::InletT);
  const auto inRefusal = ui::sweepFieldRefusal(*app, in);
  check(inRefusal.has_value() && inRefusal == cryostudio::plateSweepRefusal(*app, SweepField::InletT),
        "channel inlet T does not apply without channels, with the runner's text");
  const ui::SweepFormVerdict inVerdict = ui::sweepFormVerdict(in, false, false, inRefusal);
  check(!inVerdict.canRun && inVerdict.message == *inRefusal, "the refusal is the verdict line");
  check(!ui::sweepFieldRefusal(*app, ui::sweepFormForField(*app, form, SweepField::ChannelMdot))
             .value_or("")
             .empty(),
        "channel mass flow does not apply without channels");

  // Verdict order: running, plan, refusal, busy.
  check(ui::sweepFormVerdict(form, false, false, std::nullopt).canRun, "a valid form can run");
  check(ui::sweepFormVerdict(form, true, false, std::nullopt).message == "A sweep is running.",
        "a running sweep blocks Run first");
  ui::SweepForm bad = form;
  bad.points = 1;
  check(contains(ui::sweepFormVerdict(bad, false, false, std::nullopt).message, "2 to 50"),
        "N outside 2 to 50 is named");
  bad = form;
  bad.from = -5;
  check(ui::sweepFormVerdict(bad, false, false, std::nullopt).message ==
            "Heat load cannot be negative.",
        "a negative heat load is refused in the form's words");
  bad = ui::sweepFormForField(*app, form, SweepField::CoolantT);
  bad.from = -300;
  check(contains(ui::sweepFormVerdict(bad, false, false, std::nullopt).message, "-273.15"),
        "a temperature below absolute zero is named in °C");
  bad = form;
  bad.to = std::nan("");
  check(ui::sweepFormVerdict(bad, false, false, std::nullopt).message ==
            "The sweep range must be finite.",
        "a non-finite range is refused");
  check(contains(ui::sweepFormVerdict(form, false, true, std::nullopt).message, "busy"),
        "a busy engine blocks Run last");
  check(ui::sweepFormVerdict(bad, false, true, inRefusal).message ==
            "The sweep range must be finite.",
        "the plan's error comes before the refusal and the busy engine");

  // The cache recomputes only on a revision, field or node change.
  ui::SweepRefusalCache cache;
  (void)cache.get(*app, form);
  (void)cache.get(*app, form);
  check(cache.computations() == 1, "the refusal is computed once per state");
  (void)cache.get(*app, h);
  check(cache.computations() == 2, "a field change recomputes");
  app->markPlateInputChanged();
  (void)cache.get(*app, h);
  check(cache.computations() == 3, "a plate revision recomputes");
  (void)cache.get(*app, h);
  check(cache.computations() == 3, "the next frame reuses it");

  check(ui::sweepCycleHeldFixedNote(*app, SweepField::HeatLoad).empty(),
        "no cycle result: nothing is held fixed");
}

void cycleApplicability() {
  auto app = loadFixture("demo1-r290-chiller.json");
  const auto nodes = ui::sweepNodeChoices(*app, SweepField::CondenserInletT);
  check(nodes.size() == 1 && nodes.front().id == "demo1-cond" &&
            nodes.front().label == "demo1-cond (Condenser)",
        "the node picker lists demo1's condenser");
  check(ui::sweepNodeChoices(*app, SweepField::HeatLoad).empty(), "a plate field has no picker");
  ui::SweepForm form = ui::sweepFormForField(*app, ui::SweepForm{}, SweepField::CondenserInletT);
  check(form.nodeId == "demo1-cond", "picking a cycle field picks the first node of its kind");
  check(std::fabs(form.from - 15.0) < 1e-9 && std::fabs(form.to - 35.0) < 1e-9,
        "condenser inlet T defaults to its 25 °C ± 10 K");
  check(!ui::sweepFieldRefusal(*app, form).has_value(), "condenser inlet T applies on demo1");
  check(ui::sweepFormVerdict(form, false, false, std::nullopt).canRun, "the cycle form can run");
  ui::SweepForm none = form;
  none.nodeId.clear();
  check(contains(ui::sweepFormVerdict(none, false, false, std::nullopt).message, "Pick the node"),
        "a cycle field without a node asks for one");
  ui::SweepForm wrong = form;
  wrong.field = SweepField::CompressorSpeed;  // demo1-cond is not a compressor
  check(ui::sweepFieldRefusal(*app, wrong) ==
            cryostudio::cycleSweepRefusal(*app, SweepField::CompressorSpeed, "demo1-cond"),
        "a node of another kind is refused with the runner's text");
  const ui::SweepForm speed = ui::sweepFormForField(*app, wrong, SweepField::CompressorSpeed);
  check(!speed.nodeId.empty() && speed.nodeId != "demo1-cond",
        "picking another kind moves the node to one of that kind");
}

// ---- E18 [F] rulings 39 and 40: Run's void-check text --------------------------------------------

void generatedVoidRefusal() {
  AppState s;
  s.engineReady({});
  s.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
  s.plate.discretization =
      cryo::DiscretizationSpec{1, cryo::DiscretizationMode::Uniform, std::nullopt};
  s.plate.voxelSize = 0.0025;
  s.markPlateInputChanged();
  const std::optional<std::string> voids = s.coldPlateGeneratorStatus().voidRefusal;
  check(voids.has_value(), "void: 2.5 mm cells fail the invariant");
  if (!voids.has_value()) return;
  ui::SweepForm form = ui::sweepFormForField(s, ui::SweepForm{}, SweepField::HeatLoad);
  ui::SweepRefusalCache cache;
  const std::optional<std::string> refusal = cache.get(s, form);
  check(refusal == voids, "void: the form shows Run's text");
  check(ui::sweepFormVerdict(form, false, false, refusal).message == *voids,
        "void: Run is disabled with Run's text");
  // The window's Run goes through beginSweep, which refuses at SweepRunner::create with the
  // same text and takes no claim.
  cryostudio::WindowAsyncController controller;
  const cryostudio::WindowSweepBegin begin = controller.beginSweep(s, ui::sweepPlanFromForm(form));
  check(begin.refusal == *voids && !controller.sweep().has_value() &&
            !s.engineCoordinator.active.has_value(),
        "void: beginSweep refuses with Run's text and claims nothing");
}

// E19 no-cap: the window's cached refusal is an edit-time check, bounded on the UI thread, so a
// plate edit with the Sweep window open never voxelizes the design's full grid; sweep creation
// takes Run's checks and refuses for memory before its cavity check voxelizes. A 1.5e9-cell
// generated plate under an address-space limit of the current size + 1 GiB: a check that
// voxelized would throw std::bad_alloc. Linux only (elsewhere the limit is not set).
void interactiveBound() {
  AppState big;
  big.engineReady({});
  big.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
  big.plate.discretization =
      cryo::DiscretizationSpec{1, cryo::DiscretizationMode::Uniform, std::nullopt};
  const cryo::plate::MeshBounds bb = cryo::plate::meshBounds(*big.plate.mesh);
  const double volume = (bb.max[0] - bb.min[0]) * (bb.max[1] - bb.min[1]) * (bb.max[2] - bb.min[2]);
  big.plate.voxelSize = std::cbrt(volume / 1.5e9);
  big.markPlateInputChanged();
  const ui::SweepForm form = ui::sweepFormForField(big, ui::SweepForm{}, SweepField::HeatLoad);
  bool threw = false;
  std::optional<std::string> panel;
  ui::SweepRefusalCache cache;
  if (cryo::testing::runUnderAddressSpaceLimit(1ull << 30, [&] { panel = cache.get(big, form); },
                                               &threw)) {
    check(!threw && !panel.has_value(),
          "E19: the Sweep window's refusal of a 1.5e9-cell plate does not voxelize it (no budget)");
  }
  big.hostMemoryBudget = 1;
  std::string refusal;
  bool created = true;
  if (cryo::testing::runUnderAddressSpaceLimit(
          1ull << 30, [&] { created = SweepRunner::create(big, ui::sweepPlanFromForm(form), refusal).has_value(); },
          &threw)) {
    check(!threw && !created && refusal == "Not enough memory for this run",
          "E19: sweep creation refuses for memory before its cavity check voxelizes, budget 1");
  }
  big.hostMemoryBudget.reset();
  if (cryo::testing::runUnderAddressSpaceLimit(1ull << 30, [&] { panel = cache.get(big, form); },
                                               &threw)) {
    check(!threw && !panel.has_value(), "E19: the budget does not change the window's refusal");
  }
}

// ---- status, Cancel, table, plot, CSV ------------------------------------------------------------

void cancelWording() {
  for (SweepTarget t : {SweepTarget::Plate, SweepTarget::Cycle}) {
    const ui::SweepCancelText c = ui::sweepCancelText(t);
    // Ruling 36: the solve is not said to stop.
    for (const char* claim : {"stops the solve", "stop the solve", "solve stopped",
                              "solve is stopped", "aborts", "interrupted"})
      check(!contains(c.label + " " + c.tooltip, claim),
            std::string("Cancel does not say the solve stopped: ") + claim);
    check(contains(c.tooltip, "Completed points stay") && contains(c.tooltip, "not kept"),
          "Cancel says completed points stay and the running point is not kept");
  }
  const ui::SweepCancelText cyc = ui::sweepCancelText(SweepTarget::Cycle);
  check(contains(cyc.tooltip, "finishes that point in the background"),
        "the cycle tooltip says the solver still finishes the point");
}

void runPlateSweep() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  ui::SweepForm form = ui::sweepFormForField(*app, ui::SweepForm{}, SweepField::HeatLoad);
  std::string refusal;
  std::optional<SweepRunner> sweep = SweepRunner::create(*app, ui::sweepPlanFromForm(form), refusal);
  check(sweep.has_value(), "the window's plan creates a runner");
  if (!sweep.has_value()) return;

  ui::SweepStatusView status = ui::sweepStatusView(*sweep);
  check(status.showCancel && contains(status.headline, "Sweeping Heat load"),
        "a running sweep offers Cancel");
  check(!ui::sweepCsvAvailable(*sweep), "no CSV before a point settles");

  sweep->markRunning(0, plateToken(1), "fnv1a64:0000000000000001");
  status = ui::sweepStatusView(*sweep);
  check(status.headline == "Sweeping Heat load: point 1 of 5", "progress: point 1 of 5");
  sweep->completePlate(0, plateResult(323.15, 0.1, 100), "fnv1a64:0000000000000001");
  sweep->markRunning(1, plateToken(2), "fnv1a64:0000000000000002");
  sweep->markFailed(1, "boom");
  sweep->markRunning(2, plateToken(3), "fnv1a64:0000000000000003");
  sweep->completePlate(2, plateResult(343.15, 0.1, 200), "fnv1a64:0000000000000003");
  sweep->markRunning(3, plateToken(4), "fnv1a64:0000000000000004");
  auto nan = plateResult(353.15, std::nan(""), 250);
  sweep->completePlate(3, nan, "fnv1a64:0000000000000004");
  sweep->markRunning(4, plateToken(5), "fnv1a64:0000000000000005");
  sweep->cancel();

  status = ui::sweepStatusView(*sweep);
  check(!status.showCancel && status.headline == "Cancelled; 4 of 5 points kept (1 failed).",
        "cancelled: the settled points are counted, the failure named");
  check(status.detail.empty(), "a cancelled plate sweep adds no cycle note");

  // Table.
  const ui::SweepTable table = ui::sweepTable(*sweep);
  check(table.valueHeader == "Heat load (W)", "the value column names its unit");
  check(table.rows.size() == 5, "every point has a row");
  check(!table.columns.empty() && table.columns.front().key == "Tmax" &&
            table.columns.front().header == "Tmax (\xC2\xB0" "C)",
        "the first column is Tmax in °C");
  check(table.rows[0].status == "ok" && table.rows[0].value == "100 W" &&
            table.rows[0].cells.size() == table.columns.size() &&
            table.rows[0].cells[0] == "50 \xC2\xB0" "C",
        "a done row shows its value and Tmax in screen units");
  check(table.rows[1].status == "failed: boom" && table.rows[1].error &&
            table.rows[1].cells.empty(),
        "a failed row has its error and no cells");
  check(table.rows[4].status == "cancelled" && table.rows[4].cells.empty(),
        "the cancelled point is not kept");

  // Plot: failed, cancelled and non-finite points are skipped.
  check(ui::sweepDefaultPlotMetric(table, SweepTarget::Plate) == "Tmax",
        "a plate sweep plots Tmax by default");
  const ui::SweepPlotSeries tmax = ui::sweepPlotSeries(*sweep, "Tmax");
  check(tmax.x == std::vector<double>({100, 200, 250}) &&
            tmax.y.size() == 3 && std::fabs(tmax.y[0] - 50.0) < 1e-9 &&
            std::fabs(tmax.y[2] - 80.0) < 1e-9,
        "the Tmax series holds the three ok points in °C");
  check(tmax.yLabel == "Tmax (\xC2\xB0" "C)" && tmax.xLabel == "Heat load (W)", "axis labels");
  check(tmax.xMin <= 100 && tmax.xMax >= 250 && tmax.yMin <= 50 && tmax.yMax >= 80 &&
            tmax.xTicks.size() >= 2 && tmax.yTicks.size() >= 2,
        "the axes cover the data with ticks");
  const ui::SweepPlotSeries rjc = ui::sweepPlotSeries(*sweep, "Rjc");
  check(rjc.x == std::vector<double>({100, 200}), "a NaN Rjc point is skipped in the plot");

  // CSV in screen units with 1C's stamp.
  check(ui::sweepCsvAvailable(*sweep), "the CSV is offered once a point settled");
  cryostudio::ExportStamp stamp = cryostudio::buildIdentityStamp();
  stamp.exportedUtc = "2026-11-24T10:00:00Z";
  ui::SweepCsvContext ctx;
  ctx.sweepId = "sweep-1";
  ctx.pointUtc = {"2026-11-24T09:00:01Z", "2026-11-24T09:00:02Z", "2026-11-24T09:00:03Z"};
  ctx.pointBackend = {"cpu", "gpu", "cpu"};
  ctx.stampLines = cryostudio::stampLines(stamp, cryo::app::kRunRecordsTableId);
  ctx.statusOf = [](const cryo::app::RunRecord& r) {
    return r.inputFp == "fnv1a64:0000000000000003" ? cryo::app::RunStatus::Current
                                                   : cryo::app::RunStatus::InputsChanged;
  };
  const std::vector<cryo::app::RunRecord> records = ui::sweepCsvRecords(*sweep, ctx);
  check(records.size() == 4 && records[0].id == "sweep-1-1" &&
            records[0].label == "point 1 of 5" && records[0].createdUtc == "2026-11-24T09:00:01Z" &&
            records[3].createdUtc.empty() && records[1].error == std::optional<std::string>("boom"),
        "one record per settled point, with ids, labels and times");
  check(records[0].backend == "cpu" && records[1].backend == "gpu" && records[3].backend.empty(),
        "each record carries the backend of its own point (a missing entry is empty)");
  const std::string csv = ui::sweepCsv(*sweep, ctx);
  check(csv.rfind("\xEF\xBB\xBF# format: ", 0) == 0, "the CSV starts with the BOM and the stamp");
  for (const char* line : {"# table: run_records\n", "# engine_version: per-row\n",
                           "# input_hash: per-row\n", "# inputs_current: per-row\n",
                           "# mesh: unavailable\n", "# exported_utc: 2026-11-24T10:00:00Z\n"})
    check(contains(csv, line), std::string("the stamp carries ") + line);
  std::vector<std::string> lines;
  for (const std::string& l : csvLines(csv))
    if (!l.empty() && l[0] != '#' && l.rfind("\xEF\xBB\xBF", 0) != 0) lines.push_back(l);
  check(lines.size() == 5, "a header and four data rows");
  if (lines.size() != 5) return;
  const std::vector<std::string> header = splitComma(lines[0]);
  auto col = [&](const std::string& name) {
    for (std::size_t i = 0; i < header.size(); ++i)
      if (header[i] == name) return static_cast<int>(i);
    return -1;
  };
  check(col("sweep_value_W") >= 0 && col("Tmax_C") >= 0 && col("Rjc_K_per_W") >= 0 &&
            col("Tmax_K") < 0,
        "headers are screen units with the unit as a suffix (Tmax_C, not Tmax_K)");
  const std::vector<std::string> row0 = splitComma(lines[1]);
  const std::vector<std::string> row2 = splitComma(lines[3]);
  const std::vector<std::string> row3 = splitComma(lines[4]);
  if (col("Tmax_C") >= 0 && col("status") >= 0 && col("Rjc_K_per_W") >= 0) {
    check(std::stod(row0[col("Tmax_C")]) == 50.0 && row0[col("sweep_value_W")] == "100",
          "row 1: Tmax 50 °C at 100 W");
    check(row0[col("status")] == "stale: inputs changed" && row2[col("status")] == "current",
          "the status column is each row's status against the document");
    check(row3[col("Rjc_K_per_W")].empty(), "a NaN Rjc is a blank cell");
    const std::vector<std::string> row1 = splitComma(lines[2]);
    check(col("backend") >= 0 && row0[col("backend")] == "cpu" && row1[col("backend")] == "gpu" &&
              row3[col("backend")].empty(),
          "the CSV backend column is each point's own backend");
  }

  // A cancelled cycle sweep says that the dropped point may still be finishing.
  auto cyc = loadFixture("demo1-r290-chiller.json");
  ui::SweepForm cf = ui::sweepFormForField(*cyc, ui::SweepForm{}, SweepField::CondenserInletT);
  std::optional<SweepRunner> cs = SweepRunner::create(*cyc, ui::sweepPlanFromForm(cf), refusal);
  check(cs.has_value(), "a cycle runner from the window's plan");
  if (!cs.has_value()) return;
  cs->markRunning(0, cryo::app::EngineJobToken{cryo::app::EngineJobKind::Cycle, 9}, "fnv1a64:9");
  cs->cancel();
  const ui::SweepStatusView cv = ui::sweepStatusView(*cs);
  check(cv.headline == "Cancelled; 0 of 5 points kept." &&
            contains(cv.detail, "may still be finishing") && !contains(cv.detail, "stopped"),
        "a cancelled cycle point is said to be still finishing, not stopped");
  check(ui::sweepTable(*cs).valueHeader == "Condenser inlet T (\xC2\xB0" "C)" &&
            ui::sweepTable(*cs).rows[1].value == "20 \xC2\xB0" "C",
        "a cycle sweep's values read in °C");
  check(ui::sweepCsvFileName(SweepField::CondenserInletT, "2026-11-24") ==
            "sweep-condenserInletT-2026-11-24.csv",
        "the default file name names the field and the date");
}

void noEffectAndStop() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  ui::SweepForm form = ui::sweepFormForField(*app, ui::SweepForm{}, SweepField::HeatLoad);
  form.points = 2;
  std::string refusal;
  std::optional<SweepRunner> sweep = SweepRunner::create(*app, ui::sweepPlanFromForm(form), refusal);
  if (!sweep.has_value()) {
    check(false, "runner for the no-effect case");
    return;
  }
  sweep->markRunning(0, plateToken(1), "fnv1a64:1");
  sweep->completePlate(0, plateResult(330, 0.1, 100), "fnv1a64:1");
  sweep->markRunning(1, plateToken(2), "fnv1a64:2");
  sweep->completePlate(1, plateResult(330, 0.1, 100), "fnv1a64:2");
  sweep->finishIfDone();
  const ui::SweepStatusView v = ui::sweepStatusView(*sweep);
  check(v.headline == "Finished: 2 of 2 points." && v.noEffect,
        "identical metrics read 'this input had no effect'");
  check(std::string(ui::sweepNoEffectText()) == "This input had no effect.", "no-effect text");

  std::optional<SweepRunner> stopped =
      SweepRunner::create(*app, ui::sweepPlanFromForm(form), refusal);
  if (!stopped.has_value()) return;
  stopped->stop(cryostudio::sweepEngineBusyText(0, 2));
  const ui::SweepStatusView s = ui::sweepStatusView(*stopped);
  check(s.headline == "Stopped." && s.detail == "Engine busy; 0 of 2 points kept" && !s.showCancel,
        "a stopped sweep shows the runner's stop reason");
}

void cycleHeldFixed() {
  auto app = loadFixture("plate-e1-sample-r134a.design.json");
  auto cycle = std::make_shared<cryo::SystemResult>();
  cycle->ok = true;
  cycle->loops.resize(1);
  cycle->loops[0].Te = 260;
  app->cycleResult = cycle;
  app->plate.tcoolantMode = cryo::app::TcoolantMode::FromCycle;
  check(contains(ui::sweepCycleHeldFixedNote(*app, SweepField::HeatLoad), "Cycle held fixed"),
        "a plate sweep reading the cycle says the cycle is held fixed");
  check(ui::sweepCycleHeldFixedNote(*app, SweepField::CondenserInletT).empty(),
        "a cycle sweep has no such note");
}

}  // namespace

int main() {
  unitsAndPlan();
  plateApplicability();
  cycleApplicability();
  generatedVoidRefusal();
  interactiveBound();
  cancelWording();
  runPlateSweep();
  noEffectAndStop();
  cycleHeldFixed();
  std::printf("sweep_panel_model: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
