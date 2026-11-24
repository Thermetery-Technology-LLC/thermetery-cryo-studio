// ============================================================================================
// cryostudio::run_history_panel_model (E18 2E.4) — the pure part of the run-history panel.
//
// Spec 2E names no acceptance test for step 4 (test 10, the engineer walkthrough, covers it on
// screen). This test pins everything the panel decides or formats: the status chip, the stale
// cause (2E.2's currentRunStatus over a real fixture: current, an edit makes the row stale,
// undo makes it current again, an unknown engine string reads "stale: engine updated"), metric
// text in screen units, the delta's sign and units (a temperature delta in K), the baseline
// rules (same kind only), row numbering and placeholder labels, the sweep group row, which
// actions are enabled, the actions themselves (sidecar writes through RunHistorySession, the
// design document untouched) and the blocked-sidecar status line of [F] ruling 32.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/run_record.hpp"
#include "cryo/app/units.hpp"
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"
#include "cryo/types.hpp"
#include "export_stamp.hpp"
#include "golden.hpp"  // cryo::testing::validationRoot
#include "run_fingerprint.hpp"
#include "run_history_session.hpp"
#include "ui/run_history_panel_model.hpp"

namespace {

namespace fs = std::filesystem;
namespace units = cryo::app;
using cryo::app::AppState;
using cryo::app::RunHistory;
using cryo::app::RunKind;
using cryo::app::RunMetric;
using cryo::app::RunRecord;
using cryo::app::RunStatus;
using namespace cryostudio::ui;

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

void writeFile(const fs::path& path, const std::string& bytes) {
  std::ofstream out(path, std::ios::binary);
  out << bytes;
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

RunRecord plateRecord(const std::string& id, double tmaxK, double rjc,
                      std::optional<double> dpPa = std::nullopt) {
  RunRecord r;
  r.id = id;
  r.kind = RunKind::Plate;
  r.createdUtc = "2026-11-24T10:15:00Z";
  r.ok = true;
  r.metrics.push_back({"Tmax", tmaxK, "K"});
  r.metrics.push_back({"Rjc", rjc, "K/W"});
  r.metrics.push_back({"dT_coolant", rjc * 200.0, "K"});
  r.metrics.push_back({"totalPower", 200.0, "W"});
  if (dpPa.has_value()) r.metrics.push_back({"dP", *dpPa, "Pa"});
  return r;
}

RunRecord cycleRecord(const std::string& id, double capacityW, double cop) {
  RunRecord r;
  r.id = id;
  r.kind = RunKind::Cycle;
  r.createdUtc = "2026-11-24T10:16:00Z";
  r.ok = true;
  r.metrics.push_back({"netCapacity", capacityW, "W"});
  r.metrics.push_back({"systemCOP", cop, ""});
  r.metrics.push_back({"loop0_Pe", 3.0e5, "Pa"});
  r.metrics.push_back({"loop0_Te", 268.15, "K"});
  r.metrics.push_back({"loop0_massFlow", 0.0021, "kg/s"});
  return r;
}

RunStatusOf allCurrent() {
  return [](const RunRecord&) { return RunStatus::Current; };
}

const RunHistoryRowView* rowById(const RunHistoryView& view, const std::string& id) {
  for (const RunHistoryRowView& r : view.rows)
    if (r.id == id) return &r;
  return nullptr;
}

const RunMetricCell* cell(const std::vector<RunMetricCell>& cells, const std::string& key) {
  for (const RunMetricCell& c : cells)
    if (c.key == key) return &c;
  return nullptr;
}

// ---- chips, text and units -----------------------------------------------------------------

void chipsAndText() {
  const RunHistoryChip cur = runStatusChip(RunStatus::Current);
  const RunHistoryChip inp = runStatusChip(RunStatus::InputsChanged);
  const RunHistoryChip eng = runStatusChip(RunStatus::EngineUpdated);
  check(cur.text == "current" && cur.tone == RunChipTone::Ok, "chip: current is green");
  check(inp.text == "stale: inputs changed" && inp.tone == RunChipTone::Warn,
        "chip: inputs changed is amber and reads 'stale: inputs changed'");
  check(eng.text == "stale: engine updated" && eng.tone == RunChipTone::Danger,
        "chip: engine updated reads 'stale: engine updated'");

  RunRecord r = plateRecord("a", 333.15, 0.25, 12400.0);
  r.engineStamp = "e0-9.9.9";
  check(runStaleCause(RunStatus::Current, r).empty(), "cause: none when current");
  check(contains(runStaleCause(RunStatus::InputsChanged, r), "Undo"),
        "cause: inputs changed says undo restores it");
  check(contains(runStaleCause(RunStatus::EngineUpdated, r), "e0-9.9.9"),
        "cause: engine updated names the stamp");

  // Screen units (SI in, D-E17-4 out) through 2E.1's runMetricScreenUnit.
  check(runMetricText({"Tmax", 333.15, "K"}) == units::fmtT(333.15, 1) &&
            contains(runMetricText({"Tmax", 333.15, "K"}), "60"),
        "text: an absolute temperature is °C");
  check(runMetricText({"dT_coolant", 50.0, "K"}) == units::fmtK(50.0, 2),
        "text: a temperature difference stays K");
  check(runMetricText({"dP", 12400.0, "Pa"}) == units::fmtDeltaP(12400.0, 2) &&
            contains(runMetricText({"dP", 12400.0, "Pa"}), "kPa"),
        "text: a pressure drop is kPa");
  check(contains(runMetricText({"loop0_Pe", 3.0e5, "Pa"}), "bar"), "text: a pressure is bar");
  check(contains(runMetricText({"loop0_massFlow", 0.0021, "kg/s"}), "g/s"),
        "text: a mass flow is g/s");
  check(runMetricText({"Rjc", 0.25, "K/W"}) == units::fmtRes(0.25, 4), "text: K/W");
  check(runMetricText({"systemCOP", 3.21, ""}) == units::fmtCOP(3.21, 2), "text: COP bare");
  check(runMetricText({"Rjc", std::numeric_limits<double>::quiet_NaN(), "K/W"}) ==
            "\xE2\x80\x94",
        "text: NaN is a dash");

  // Delta sign and units.
  const RunMetric tmax{"Tmax", 0, "K"};
  check(runDeltaSign(2.5) == RunDeltaSign::Positive && runDeltaSign(-1.0) == RunDeltaSign::Negative &&
            runDeltaSign(0.0) == RunDeltaSign::Zero &&
            runDeltaSign(std::numeric_limits<double>::infinity()) == RunDeltaSign::Unavailable,
        "delta: sign");
  check(runMetricDeltaText(tmax, 2.5) == "+" + units::fmtK(2.5, 2),
        "delta: a temperature delta is +K, not °C");
  check(runMetricDeltaText(tmax, -2.5) == "-" + units::fmtK(2.5, 2), "delta: negative sign");
  check(runMetricDeltaText({"dP", 0, "Pa"}, -1500.0) == "-" + units::fmtDeltaP(1500.0, 2),
        "delta: a pressure-drop delta is kPa");
  check(runMetricDeltaText({"loop0_Pe", 0, "Pa"}, 2.0e4) == "+" + units::fmtP(2.0e4, 2),
        "delta: a pressure delta is bar");
  check(runMetricDeltaText(tmax, 0.0) == units::fmtK(0.0, 2), "delta: zero has no sign");

  check(runRecordTimeText("2026-11-24T10:15:00Z") == "2026-11-24 10:15:00 UTC", "time text");
  check(runRecordTimeText("garbage") == "garbage", "time text: other text unchanged");

  check(contains(runSweepValueText("heatLoad", 150.0), "150") &&
            contains(runSweepValueText("heatLoad", 150.0), "W"),
        "sweep value: heat load in W");
  check(runSweepValueText("condenserInletT", 298.15) == units::fmtT(298.15, 1),
        "sweep value: an inlet temperature in °C");
  check(contains(runSweepValueText("channelMdot", 0.002), "g/s"), "sweep value: g/s");
  check(runSweepValueText("compressorSpeed", 50.0) == units::fmt(3000.0, 0) + " rpm",
        "sweep value: rpm, got " + runSweepValueText("compressorSpeed", 50.0));
}

// ---- rows, baseline and actions enabled ----------------------------------------------------

void rowsAndBaseline() {
  RunHistory h;
  RunRecord a = plateRecord("a", 333.15, 0.25);
  RunRecord c = cycleRecord("c", 1500.0, 3.0);
  RunRecord b = plateRecord("b", 335.65, 0.24, 9000.0);
  b.label = "250 W";
  RunRecord f;
  f.id = "f";
  f.kind = RunKind::Plate;
  f.ok = false;
  f.error = "mesh not watertight";
  h.records = {a, c, b, f};

  // No baseline.
  RunHistoryView v = runHistoryView(h, RunKind::Plate, allCurrent(), "", {});
  check(v.rows.size() == 3, "rows: only plate records in the plate view");
  check(v.title == "Run history (3)", "rows: the title counts this kind");
  check(v.emptyText.empty(), "rows: not empty");
  check(v.rows[0].index == "1" && v.rows[1].index == "2" && v.rows[2].index == "3",
        "rows: numbered in history order");
  check(v.rows[0].label == "Run 1" && v.rows[0].labelIsPlaceholder, "rows: placeholder label");
  check(v.rows[1].label == "250 W" && !v.rows[1].labelIsPlaceholder, "rows: the record's label");
  check(v.rows[0].time == "2026-11-24 10:15:00 UTC", "rows: time text");
  check(v.rows[0].headline.size() == 2 && v.rows[1].headline.size() == 3,
        "rows: plate headline is T max, R jc and ΔP only when present");
  check(cell(v.rows[0].headline, "Tmax") && !cell(v.rows[0].headline, "Tmax")->delta,
        "rows: no delta without a baseline");
  check(contains(v.baselineNote, "Pin a row"), "rows: the note says to pin a row");
  check(v.rows[0].actions.pin && !v.rows[0].actions.unpin && v.rows[0].actions.rename &&
            v.rows[0].actions.remove,
        "actions: an ok row can be pinned, renamed and deleted");
  const RunHistoryRowView* failed = rowById(v, "f");
  check(failed && !failed->ok && failed->error == "mesh not watertight" && failed->headline.empty(),
        "rows: a failed run shows its error and no metrics");
  check(failed && !failed->actions.pin && failed->actions.remove && failed->actions.rename,
        "actions: a failed run cannot be pinned");

  // Plate baseline a.
  h.baselineId = "a";
  v = runHistoryView(h, RunKind::Plate, allCurrent(), "", {});
  const RunHistoryRowView* ra = rowById(v, "a");
  const RunHistoryRowView* rb = rowById(v, "b");
  check(ra && ra->baseline && ra->actions.unpin && !ra->actions.pin,
        "baseline: the pinned row offers Unpin, not Pin");
  check(ra && !cell(ra->headline, "Tmax")->delta, "baseline: the baseline row has no delta");
  const RunMetricCell* dT = rb ? cell(rb->headline, "Tmax") : nullptr;
  check(dT && dT->delta && dT->sign == RunDeltaSign::Positive &&
            *dT->delta == runMetricDeltaText({"Tmax", 0, "K"}, 335.65 - 333.15),
        "baseline: ΔTmax is B - A, positive, in K");
  const RunMetricCell* dR = rb ? cell(rb->headline, "Rjc") : nullptr;
  check(dR && dR->sign == RunDeltaSign::Negative, "baseline: a lower R jc is a negative delta");
  check(rb && !cell(rb->headline, "dP")->delta,
        "baseline: no ΔP when the baseline has no dP (2E.1's same-key rule)");
  check(rb && cell(rb->all, "totalPower") && cell(rb->all, "totalPower")->sign == RunDeltaSign::Zero,
        "baseline: the tooltip list carries every shared metric's delta");
  check(v.baselineNote == "\xCE\x94 is against the pinned run: Run 1.",
        "baseline: the note names the pinned run as its row does (\"Run 1\", not its id)");
  h.baselineId = "b";
  check(runHistoryView(h, RunKind::Plate, allCurrent(), "", {}).baselineNote ==
            "\xCE\x94 is against the pinned run: 250 W.",
        "baseline: a labelled pinned run is named by its label");
  h.baselineId = "a";

  // The cycle view against a plate baseline: no deltas, the note says so.
  RunHistoryView cv = runHistoryView(h, RunKind::Cycle, allCurrent(), "", {});
  check(cv.rows.size() == 1 && cv.title == "Run history (1)", "cycle: one cycle row");
  check(!cell(cv.rows[0].headline, "netCapacity")->delta,
        "cycle: a plate baseline gives a cycle row no delta");
  check(contains(cv.baselineNote, "plate run"), "cycle: the note says the baseline is a plate run");
  check(cv.rows[0].headline.size() == 2 && cell(cv.rows[0].headline, "systemCOP"),
        "cycle: the headline is net capacity and COP");

  // An empty kind.
  RunHistory onlyCycle;
  onlyCycle.records = {c};
  const RunHistoryView empty = runHistoryView(onlyCycle, RunKind::Plate, allCurrent(), "", {});
  check(empty.rows.empty() && !empty.emptyText.empty() && empty.title == "Run history (0)",
        "empty: no plate runs gives the empty text");

  // The status of each row is the caller's (the panel passes currentRunStatus).
  const RunStatusOf staleB = [](const RunRecord& r) {
    return r.id == "b" ? RunStatus::InputsChanged : RunStatus::Current;
  };
  v = runHistoryView(h, RunKind::Plate, staleB, "a status", {});
  check(rowById(v, "b")->chip.text == "stale: inputs changed" &&
            !rowById(v, "b")->staleCause.empty() && rowById(v, "a")->staleCause.empty(),
        "status: chip and cause come from the status function");
  check(v.statusLine == "a status", "status: the session's status line is passed through");
}

void sweepGroups() {
  RunHistory h;
  h.records.push_back(plateRecord("p1", 330.0, 0.2));
  for (int k = 0; k < 3; ++k) {
    RunRecord r = plateRecord("s" + std::to_string(k), 320.0 + 10.0 * k, 0.2);
    r.sweepId = "S";
    r.sweepField = "heatLoad";
    r.sweepValue = 100.0 + 100.0 * k;
    if (k == 1) {
      r.ok = false;
      r.metrics.clear();
      r.error = "solve failed";
    }
    h.records.push_back(r);
  }
  h.records.push_back(plateRecord("p2", 331.0, 0.2));

  RunHistoryView v = runHistoryView(h, RunKind::Plate, allCurrent(), "", {});
  check(v.rows.size() == 3, "sweep: three points collapse into one group row");
  check(v.title == "Run history (5)", "sweep: the title counts every record");
  const RunHistoryRowView& g = v.rows[1];
  check(g.group && g.id == "S" && g.memberIds.size() == 3 && g.index == "2",
        "sweep: the group row sits at its first point and lists its members");
  check(contains(g.label, "heatLoad") && contains(g.label, "3 points") &&
            contains(g.label, "1 failed") && contains(g.label, runSweepValueText("heatLoad", 100.0)) &&
            contains(g.label, runSweepValueText("heatLoad", 300.0)),
        "sweep: the group label has the field, range, count and failures");
  check(g.actions.remove && !g.actions.pin && !g.actions.rename && !g.actions.unpin,
        "sweep: a group can only be deleted");
  check(v.rows[2].index == "3", "sweep: numbering continues after the group");

  v = runHistoryView(h, RunKind::Plate, allCurrent(), "", {"S"});
  check(v.rows.size() == 6 && v.rows[1].expanded, "sweep: an expanded group lists its points");
  check(v.rows[2].depth == 1 && v.rows[2].index.empty() &&
            v.rows[2].label == runSweepValueText("heatLoad", 100.0) &&
            v.rows[2].labelIsPlaceholder,
        "sweep: a point is labelled by its swept value");
  check(!v.rows[3].ok && !v.rows[3].actions.pin, "sweep: a failed point cannot be pinned");

  // A pinned sweep point is named by its swept value and its group's number, as the table
  // shows it, never by its internal id.
  h.baselineId = "s2";
  v = runHistoryView(h, RunKind::Plate, allCurrent(), "", {});
  check(v.baselineNote == "\xCE\x94 is against the pinned run: " +
                              runSweepValueText("heatLoad", 300.0) + " of sweep 2.",
        "sweep: a pinned point's note names its value and group, not its id");
}

void renamePrefill() {
  check(runLabelEditPrefill("250 W", 512) == "250 W", "prefill: a short label is unchanged");
  check(runLabelEditPrefill("abcdef", 4) == "abc", "prefill: a long ASCII label keeps capacity-1 bytes");
  // "a" + "°" (C2 B0) + "b": capacity 3 leaves room for two bytes, which would split the °.
  check(runLabelEditPrefill("a\xC2\xB0" "b", 3) == "a", "prefill: never cut inside a UTF-8 sequence");
  check(runLabelEditPrefill("a\xC2\xB0" "b", 4) == "a\xC2\xB0", "prefill: a whole character is kept");
  // "Δ" (CE 94) three times: capacity 6 allows 5 bytes, so two whole characters.
  check(runLabelEditPrefill("\xCE\x94\xCE\x94\xCE\x94", 6) == "\xCE\x94\xCE\x94",
        "prefill: a run of two-byte characters is cut on a boundary");
  check(runLabelEditPrefill("abc", 0).empty(), "prefill: no capacity, no text");
}

// ---- the stale cause follows the fingerprint rule ([F] ruling 38) --------------------------

void staleCauseOnFixture() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  cryostudio::RunFingerprintCache cache;
  const std::optional<std::string> fp = cache.plate(*app);
  check(fp.has_value(), "fixture: a current plate fingerprint exists");
  const std::vector<std::string> known = cryostudio::knownEngineVersions();
  check(!known.empty(), "fixture: the build knows engine versions");

  RunHistory h;
  RunRecord row = plateRecord("r", 333.15, 0.25);
  row.inputFp = fp.value_or("");
  row.engineStamp = known.empty() ? std::string() : known.front();
  RunRecord oldEngine = row;
  oldEngine.id = "old";
  oldEngine.engineStamp = "e0-0.0.0-not-in-this-build";
  h.records = {row, oldEngine};

  const RunStatusOf statusOf = [&app, &cache](const RunRecord& r) {
    return cryostudio::currentRunStatus(r, *app, cache);
  };
  RunHistoryView v = runHistoryView(h, RunKind::Plate, statusOf, "", {});
  check(rowById(v, "r")->chip.text == "current", "fixture: the row with the current hash is current");
  check(rowById(v, "old")->chip.text == "stale: engine updated" &&
            contains(rowById(v, "old")->staleCause, "e0-0.0.0-not-in-this-build"),
        "fixture: an unknown engine string reads 'stale: engine updated'");

  app->beginDocumentEdit();
  std::vector<cryo::HeatSourceRect> rects = app->plate.load.sources;
  for (cryo::HeatSourceRect& r : rects) r.power *= 1.25;
  cryo::app::applyLoadSources(*app, rects);
  check(app->commitDocumentEdit(), "fixture: the load edit is one undo step");
  v = runHistoryView(h, RunKind::Plate, statusOf, "", {});
  check(rowById(v, "r")->chip.text == "stale: inputs changed" &&
            contains(rowById(v, "r")->staleCause, "Undo"),
        "fixture: after the edit the row reads 'stale: inputs changed'");
  check(rowById(v, "old")->chip.text == "stale: engine updated",
        "fixture: engine updated wins over inputs changed");

  app->undoEdit();
  v = runHistoryView(h, RunKind::Plate, statusOf, "", {});
  check(rowById(v, "r")->chip.text == "current" && rowById(v, "r")->staleCause.empty(),
        "fixture: after undo the row reads current again");
  check(rowById(v, "old")->chip.text == "stale: engine updated",
        "fixture: undo cannot make an engine-updated row current");
}

// ---- the viewport's retained-result note (spec 2E: the stale cause, not revision numbers) --

void retainedResultNoteOnFixture() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  cryostudio::RunFingerprintCache cache;
  const std::optional<std::string> solved = cache.plate(*app);
  check(solved.has_value(), "viewport: the fixture has a plate fingerprint");
  const std::vector<std::string> known = cryostudio::knownEngineVersions();
  const std::string stamp = known.empty() ? std::string() : known.front();

  // The facts the shell builds: the result's ledger fingerprint (the inputs it was solved
  // with), the current plate fingerprint through the cache, and the engine stamp.
  const auto factsNow = [&](std::optional<std::string> resultFp, const std::string& engine) {
    RetainedResultFacts f;
    f.resultFingerprint = std::move(resultFp);
    f.currentFingerprint = cache.plate(*app);
    f.engineStamp = engine;
    return f;
  };

  RetainedResultFacts f = factsNow(solved, stamp);
  check(retainedResultStatus(f) == RunStatus::Current && retainedResultNote(f).empty(),
        "viewport: a result of the current inputs prints no note");
  check(retainedResultStatusText(f) == "current", "viewport: the comparison status reads current");

  app->beginDocumentEdit();
  std::vector<cryo::HeatSourceRect> rects = app->plate.load.sources;
  for (cryo::HeatSourceRect& r : rects) r.power *= 1.25;
  cryo::app::applyLoadSources(*app, rects);
  check(app->commitDocumentEdit(), "viewport: the load edit is one undo step");
  f = factsNow(solved, stamp);
  check(retainedResultStatus(f) == RunStatus::InputsChanged &&
            retainedResultNote(f) ==
                "Retained thermal result: stale: inputs changed. Run again to update.",
        "viewport: after an edit the note says the inputs changed");
  check(retainedResultNote(f).find("revision") == std::string::npos,
        "viewport: the note prints no revision number");
  check(retainedResultStatusText(f) == "stale: inputs changed",
        "viewport: the comparison status reads stale: inputs changed");

  app->undoEdit();
  f = factsNow(solved, stamp);
  check(retainedResultStatus(f) == RunStatus::Current && retainedResultNote(f).empty(),
        "viewport: undo back to the solved inputs clears the note (the history row agrees)");
  RunRecord row = plateRecord("r", 333.15, 0.25);
  row.inputFp = solved.value_or("");
  row.engineStamp = stamp;
  check(cryostudio::currentRunStatus(row, *app, cache) == *retainedResultStatus(f),
        "viewport: the note and the history row read the same status");

  f = factsNow(solved, "e0-0.0.0-not-in-this-build");
  check(retainedResultNote(f) ==
            "Retained thermal result: stale: engine updated. Run again to update.",
        "viewport: an unknown engine reads stale: engine updated");
  f = factsNow(std::nullopt, "e0-0.0.0-not-in-this-build");
  check(retainedResultStatus(f) == RunStatus::EngineUpdated,
        "viewport: engine updated wins over a missing fingerprint");

  f = factsNow(std::nullopt, stamp);
  check(!retainedResultStatus(f).has_value() &&
            retainedResultNote(f) == "Retained thermal result; input fingerprint unavailable." &&
            retainedResultStatusText(f) == "input fingerprint unavailable",
        "viewport: no ledger fingerprint reads 'input fingerprint unavailable'");
  f = factsNow(std::string(), stamp);
  check(!retainedResultStatus(f).has_value(), "viewport: an empty fingerprint is unavailable");

  RetainedResultFacts noCurrent;
  noCurrent.resultFingerprint = solved;
  noCurrent.engineStamp = stamp;
  check(retainedResultStatus(noCurrent) == RunStatus::InputsChanged,
        "viewport: no current fingerprint reads stale: inputs changed, as a history row does");
}

// ---- actions: sidecar writes, never design edits ------------------------------------------

void actions() {
  const fs::path dir = fs::temp_directory_path() /
                       ("cryo_run_history_panel_" + std::to_string(std::random_device{}()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string design = (dir / "plate.design.json").string();
  writeFile(design, "{}");
  const std::string designBefore = readFile(design);
  const std::string sidecar = cryo::app::runHistorySidecarPath(design);

  cryostudio::RunHistorySession session("t");
  session.adopt(design);
  std::vector<RunRecord> recs;
  recs.push_back(plateRecord("", 333.15, 0.25));
  recs.push_back(plateRecord("", 334.15, 0.25));
  for (int k = 0; k < 2; ++k) {
    RunRecord r = plateRecord("", 330.0 + k, 0.25);
    r.sweepId = "sweep-1";
    r.sweepField = "heatLoad";
    r.sweepValue = 100.0 * (k + 1);
    recs.push_back(r);
  }
  const std::vector<std::string> ids = session.append(recs, "2026-11-24T10:15:00Z");
  check(ids.size() == 4 && fs::exists(sidecar), "actions: the appended rows are in the sidecar");

  check(applyRunHistoryAction(session, {RunHistoryActionKind::Pin, ids[0], {}, {}}) &&
            session.history().baselineId == ids[0],
        "actions: Pin sets the baseline");
  check(cryo::app::readRunHistoryFile(sidecar).history.baselineId == ids[0],
        "actions: the pin is written to the sidecar");
  check(applyRunHistoryAction(session, {RunHistoryActionKind::Unpin, ids[0], {}, {}}) &&
            !session.history().baselineId.has_value() &&
            !cryo::app::readRunHistoryFile(sidecar).history.baselineId.has_value(),
        "actions: Unpin clears the baseline in memory and on disk");
  check(!applyRunHistoryAction(session, {RunHistoryActionKind::Unpin, ids[0], {}, {}}),
        "actions: Unpin with no baseline changes nothing");
  check(applyRunHistoryAction(session, {RunHistoryActionKind::Rename, ids[1], "  hot run \t", {}}) &&
            cryo::app::findRunRecord(session.history(), ids[1])->label == "hot run",
        "actions: Rename trims the label");
  check(cryo::app::findRunRecord(cryo::app::readRunHistoryFile(sidecar).history, ids[1])->label ==
            "hot run",
        "actions: the rename is written to the sidecar");
  check(applyRunHistoryAction(session, {RunHistoryActionKind::Remove, ids[0], {}, {}}) &&
            cryo::app::findRunRecord(session.history(), ids[0]) == nullptr &&
            cryo::app::findRunRecord(cryo::app::readRunHistoryFile(sidecar).history, ids[0]) ==
                nullptr,
        "actions: Delete removes the record from memory and the sidecar");
  check(!applyRunHistoryAction(session, {RunHistoryActionKind::Remove, "nope", {}, {}}),
        "actions: deleting an unknown id changes nothing");

  // The group: the view's memberIds feed RemoveGroup.
  const RunHistoryView v = runHistoryView(session.history(), RunKind::Plate, allCurrent(), "", {});
  const RunHistoryRowView* group = nullptr;
  for (const RunHistoryRowView& r : v.rows)
    if (r.group) group = &r;
  check(group != nullptr && group->memberIds.size() == 2, "actions: one sweep group of 2");
  if (group != nullptr) {
    check(applyRunHistoryAction(session, {RunHistoryActionKind::RemoveGroup, group->id, {},
                                          group->memberIds}),
          "actions: Delete on a group");
  }
  check(session.history().records.size() == 1 &&
            cryo::app::readRunHistoryFile(sidecar).history.records.size() == 1,
        "actions: the group delete removed every point, in memory and on disk");
  check(readFile(design) == designBefore, "actions: the design file is never written");

  // [F] ruling 32: a blocked sidecar gives a status line that says to move or delete it.
  const std::string newer = (dir / "newer.design.json").string();
  writeFile(cryo::app::runHistorySidecarPath(newer),
            "{\"format\":\"cryo-runs\",\"version\":2,\"records\":[]}");
  cryostudio::RunHistorySession blocked("b");
  blocked.adopt(newer);
  const RunHistoryView bv = runHistoryView(blocked.history(), RunKind::Plate, allCurrent(),
                                           blocked.statusLine(), {});
  check(contains(bv.statusLine, "move or delete") &&
            contains(bv.statusLine, cryo::app::runHistorySidecarPath(newer)),
        "ruling 32: a newer sidecar shows the move-or-delete status line");
  const std::string trunc = (dir / "trunc.design.json").string();
  writeFile(cryo::app::runHistorySidecarPath(trunc), "{\"format\":\"cryo-runs\",\"vers");
  cryostudio::RunHistorySession unreadable("u");
  unreadable.adopt(trunc);
  check(contains(unreadable.statusLine(), "move or delete"),
        "ruling 32: an unreadable sidecar shows the move-or-delete status line");
  const std::string zero = (dir / "zero.design.json").string();
  writeFile(cryo::app::runHistorySidecarPath(zero), "");
  cryostudio::RunHistorySession empty("z");
  empty.adopt(zero);
  check(empty.statusLine().empty() && !empty.sidecarBlocked(),
        "ruling 32: a 0-byte sidecar is no history and shows no status line");

  fs::remove_all(dir);
}

}  // namespace

int main() {
  chipsAndText();
  rowsAndBaseline();
  sweepGroups();
  staleCauseOnFixture();
  retainedResultNoteOnFixture();
  renamePrefill();
  actions();
  if (failures != 0) {
    std::fprintf(stderr, "%d of %d checks failed\n", failures, checks);
    return 1;
  }
  std::printf("run_history_panel_model: %d checks passed\n", checks);
  return 0;
}
