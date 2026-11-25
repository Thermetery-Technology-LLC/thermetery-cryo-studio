// ============================================================================================
// run_record_test.cpp — E18 2E.1, spec 2E acceptance tests 1 and 2 (ctest app::run_record).
//
//  1. Record extraction, deltas, CSV: plate results with no channels, two-phase channels and
//     single-phase channels and a two-loop SystemResult; pin A, B - A, and the run_records CSV
//     through 1C's csv_format in the GUI (screen) and headless (SI) unit modes.
//  2. Sidecar round-trip and limits: 501 records with baseline = record 1 and NaN / +inf / -inf
//     metrics; merge with an unknown on-disk record; a version-2 file and a truncated file; the
//     record cap and the 64 MiB read cap at, one under and one over.
//
// Every time and id is a fixed argument: the module reads no clock.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

#include "cryo/app/csv_format.hpp"
#include "cryo/app/run_record.hpp"
#include "cryo/app/units.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
namespace fs = std::filesystem;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

void expectEq(const std::string& actual, const std::string& expected, const std::string& what) {
  check(actual == expected, what, "expected \"" + expected + "\" got \"" + actual + "\"");
}

bool bitEqual(double a, double b) {
  std::uint64_t x = 0, y = 0;
  std::memcpy(&x, &a, sizeof(x));
  std::memcpy(&y, &b, sizeof(y));
  return x == y;
}

const RunMetric* metric(const RunRecord& r, const std::string& key) {
  for (const auto& m : r.metrics)
    if (m.key == key) return &m;
  return nullptr;
}

std::vector<std::string> splitLines(const std::string& s) {
  std::vector<std::string> out;
  std::size_t begin = 0;
  while (begin < s.size()) {
    const std::size_t end = s.find('\n', begin);
    if (end == std::string::npos) {
      out.push_back(s.substr(begin));
      break;
    }
    out.push_back(s.substr(begin, end - begin));
    begin = end + 1;
  }
  return out;
}

/// One RFC 4180 line (no embedded line breaks in this test's data).
std::vector<std::string> splitCsv(const std::string& line) {
  std::vector<std::string> out(1);
  bool quoted = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (quoted) {
      if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') { out.back() += '"'; ++i; }
      else if (c == '"') quoted = false;
      else out.back() += c;
    } else if (c == '"') {
      quoted = true;
    } else if (c == ',') {
      out.emplace_back();
    } else {
      out.back() += c;
    }
  }
  return out;
}

std::string at(const std::vector<std::string>& v, std::size_t i) {
  return i < v.size() ? v[i] : std::string("<missing>");
}

std::size_t columnIndex(const std::vector<std::string>& header, const std::string& name) {
  for (std::size_t i = 0; i < header.size(); ++i)
    if (header[i] == name) return i;
  return header.size() + 1000;
}

std::string readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeFile(const fs::path& p, const std::string& bytes) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// ---- fixtures -------------------------------------------------------------------------------

cryo::PlateSimResult plateBase(double Tmax, double TbaseAvg, double Rjc, double power) {
  cryo::PlateSimResult r;
  r.ok = true;
  r.Tmax = Tmax;
  r.TbaseAvg = TbaseAvg;
  r.Rjc = Rjc;
  r.totalPower = power;
  return r;
}

/// No channels; two contact sources (one labelled, one not) and a warning.
cryo::PlateSimResult plateNoChannels() {
  cryo::PlateSimResult r = plateBase(351.25, 341.5, 0.0625, 200.0);
  cryo::ContactSourceResult a;
  a.label = "CPU";
  a.junctionTemp = 356.125;
  cryo::ContactSourceResult b;
  b.junctionTemp = 349.0;
  r.contactSources = std::vector<cryo::ContactSourceResult>{a, b};
  r.warnings.push_back(cryo::SimWarning{"THIN_FEATURE_LOST", cryo::WarningSeverity::Warning, "w"});
  return r;
}

/// Two-phase channels: dP but no mixed exit temperature.
cryo::PlateSimResult plateTwoPhase() {
  cryo::PlateSimResult r = plateBase(360.875, 345.0, 0.07, 250.0);
  cryo::PlateChannelsResult ch;
  ch.totalDP = 12345.5;
  r.channels = ch;
  return r;
}

/// Single-phase channels: dP and the mixed exit temperature.
cryo::PlateSimResult plateSinglePhase() {
  cryo::PlateSimResult r = plateBase(330.5, 320.0, 0.05, 150.0);
  cryo::PlateChannelsResult ch;
  ch.totalDP = 2500.25;
  ch.phase = cryo::ChannelPhase::SinglePhase;
  ch.mixedExitTemperature = 301.5;
  r.channels = ch;
  return r;
}

cryo::SystemResult cycleTwoLoops() {
  cryo::SystemResult s;
  s.ok = true;
  s.netCapacity = 1500.0;
  s.systemCOP = 1.75;
  for (int i = 0; i < 2; ++i) {
    cryo::LoopResult l;
    l.loopId = i == 0 ? "low" : "high";
    l.Wcomp = 400.0 + 100.0 * i;
    l.Pe = 2.0e5 + 1.0e5 * i;
    l.Pc = 1.2e6 + 1.0e5 * i;
    l.Te = 250.0 + 20.0 * i;
    l.Tc = 300.0 + 10.0 * i;
    l.dischargeT = 340.0 + 5.0 * i;
    l.massFlow = 0.0125 + 0.005 * i;
    if (i == 1) l.warnings.push_back(cryo::SimWarning{"HIGH_DISCHARGE_TEMP", cryo::WarningSeverity::Warning, "w"});
    s.loops.push_back(l);
  }
  // The real shape (cycle report.cpp buildSystemResult): the system's own warnings, then every
  // loop's warnings aggregated into SystemResult.warnings as well as kept on the loop.
  s.warnings.push_back(cryo::SimWarning{"SYS_W", cryo::WarningSeverity::Info, "i"});
  s.warnings.push_back(
      cryo::SimWarning{"HIGH_DISCHARGE_TEMP", cryo::WarningSeverity::Warning, "Loop 'high': w"});
  return s;
}

RunRecordMeta meta(const std::string& id, const std::string& utc) {
  RunRecordMeta m;
  m.id = id;
  m.label = "run " + id;
  m.createdUtc = utc;
  m.inputFp = "fnv1a64:00000000000000" + id.substr(id.size() - 2);
  m.engineStamp = "native-0.1.0";
  m.backend = "cpu";
  return m;
}

/// The stamp block 1C's stampLines(stamp, tableId) gives, in its order (libs/app cannot call
/// apps/cryostudio, so the test spells the pairs out). The values runRecordsCsv must replace are
/// deliberately wrong here.
CsvStampLines callerStamp() {
  return {{"format", "cryostudio-export-1"},
          {"table", "wrong_table"},
          {"app_version", "dev"},
          {"commit", "0123456789abcdef0123456789abcdef01234567"},
          {"engine_version", "e1-0.3.0"},
          {"input_hash", "fnv1a64:1111111111111111"},
          {"inputs_current", "true"},
          {"mesh", "uniform nx=1 ny=1 nz=1 dx_mm=1 solid_cells=1"},
          {"exported_utc", "2026-11-24T12:00:00Z"}};
}

// ---- test 1 ---------------------------------------------------------------------------------

void testExtraction() {
  const RunRecord a = recordFromPlate(plateNoChannels(), meta("p01", "2026-11-24T10:00:00Z"));
  const RunRecord tp = recordFromPlate(plateTwoPhase(), meta("p02", "2026-11-24T10:01:00Z"));
  const RunRecord sp = recordFromPlate(plateSinglePhase(), meta("p03", "2026-11-24T10:02:00Z"));
  const RunRecord cy = recordFromCycle(cycleTwoLoops(), meta("c01", "2026-11-24T10:03:00Z"));

  // Meta is carried verbatim.
  expectEq(a.id, "p01", "meta: id");
  expectEq(a.label, "run p01", "meta: label");
  expectEq(a.createdUtc, "2026-11-24T10:00:00Z", "meta: createdUtc");
  expectEq(a.inputFp, "fnv1a64:0000000000000001", "meta: inputFp");
  expectEq(a.engineStamp, "native-0.1.0", "meta: engineStamp");
  expectEq(a.backend, "cpu", "meta: backend");
  check(a.kind == RunKind::Plate && cy.kind == RunKind::Cycle, "kinds");
  check(a.ok && !a.error.has_value(), "ok plate has no error");

  // Plate metric order and values (SI).
  {
    const std::vector<std::string> keys = {"Tmax", "TbaseAvg", "Rjc", "dT_coolant", "totalPower",
                                           "Tj:CPU", "Tj:source 2"};
    check(a.metrics.size() == keys.size(), "no-channels metric count",
          std::to_string(a.metrics.size()));
    for (std::size_t i = 0; i < keys.size() && i < a.metrics.size(); ++i)
      expectEq(a.metrics[i].key, keys[i], "no-channels metric " + std::to_string(i));
    check(metric(a, "Tmax") && metric(a, "Tmax")->value == 351.25 && metric(a, "Tmax")->unit == "K",
          "Tmax value and unit");
    check(metric(a, "dT_coolant") && metric(a, "dT_coolant")->value == 0.0625 * 200.0 &&
              metric(a, "dT_coolant")->unit == "K",
          "dT_coolant = Rjc * totalPower");
    check(metric(a, "Rjc") && metric(a, "Rjc")->unit == "K/W", "Rjc unit");
    check(metric(a, "totalPower") && metric(a, "totalPower")->unit == "W", "totalPower unit");
    check(metric(a, "Tj:CPU") && metric(a, "Tj:CPU")->value == 356.125, "Tj per contact source");
    check(a.warningCodes == std::vector<std::string>{"THIN_FEATURE_LOST"}, "plate warning codes");
  }
  check(!metric(a, "dP") && !metric(a, "Tout"), "no channels: no dP and no Tout");
  check(metric(tp, "dP") && metric(tp, "dP")->value == 12345.5 && metric(tp, "dP")->unit == "Pa",
        "two-phase: dP present");
  check(!metric(tp, "Tout"), "two-phase: no Tout");
  check(metric(sp, "dP") && metric(sp, "dP")->value == 2500.25, "single-phase: dP present");
  check(metric(sp, "Tout") && metric(sp, "Tout")->value == 301.5 && metric(sp, "Tout")->unit == "K",
        "single-phase: Tout present");
  check(!sp.metrics.empty() && sp.metrics.back().key == "Tout" &&
            sp.metrics[sp.metrics.size() - 2].key == "dP",
        "single-phase: dP then Tout last");

  // Duplicate contact labels stay distinct keys.
  {
    cryo::PlateSimResult dup = plateBase(300, 300, 0.1, 10);
    cryo::ContactSourceResult s;
    s.label = "die";
    s.junctionTemp = 310;
    dup.contactSources = std::vector<cryo::ContactSourceResult>{s, s};
    const RunRecord d = recordFromPlate(dup, meta("p09", "2026-11-24T09:00:00Z"));
    check(metric(d, "Tj:die") && metric(d, "Tj:source 2"), "duplicate labels: second is by index");
  }

  // A label that spells another source's fallback key never collides with it.
  {
    cryo::PlateSimResult clash = plateBase(300, 300, 0.1, 10);
    cryo::ContactSourceResult named;
    named.label = "source 2";
    named.junctionTemp = 311;
    cryo::ContactSourceResult bare;
    bare.junctionTemp = 322;
    cryo::ContactSourceResult named3;
    named3.label = "source 2 #2";
    named3.junctionTemp = 333;
    cryo::ContactSourceResult bare4;
    bare4.junctionTemp = 344;
    clash.contactSources = std::vector<cryo::ContactSourceResult>{named, bare, named3, bare4};
    const RunRecord c = recordFromPlate(clash, meta("p10", "2026-11-24T09:00:00Z"));
    std::vector<std::string> tj;
    for (const auto& m : c.metrics)
      if (m.key.rfind("Tj:", 0) == 0) tj.push_back(m.key);
    check(tj == std::vector<std::string>{"Tj:source 2", "Tj:source 2 #2", "Tj:source 3",
                                         "Tj:source 4"},
          "fallback key collides with a label: disambiguated", at(tj, 1) + "|" + at(tj, 2));
    check(metric(c, "Tj:source 2") && metric(c, "Tj:source 2")->value == 311 &&
              metric(c, "Tj:source 2 #2") && metric(c, "Tj:source 2 #2")->value == 322 &&
              metric(c, "Tj:source 3") && metric(c, "Tj:source 3")->value == 333 &&
              metric(c, "Tj:source 4") && metric(c, "Tj:source 4")->value == 344,
          "each junction temperature kept under its own key");
    RunRecord base = c;
    base.id = "p10b";
    for (auto& m : base.metrics) m.value -= 1.0;
    check(runRecordDeltas(c, base).size() == c.metrics.size(), "every Tj key has a delta");
  }

  // Cycle metrics.
  {
    std::vector<std::string> keys = {"netCapacity", "systemCOP"};
    for (int i = 0; i < 2; ++i)
      for (const char* k : {"Wcomp", "Pe", "Pc", "Te", "Tc", "dischargeT", "massFlow"})
        keys.push_back("loop" + std::to_string(i) + "_" + k);
    check(cy.metrics.size() == keys.size(), "cycle metric count", std::to_string(cy.metrics.size()));
    for (std::size_t i = 0; i < keys.size() && i < cy.metrics.size(); ++i)
      expectEq(cy.metrics[i].key, keys[i], "cycle metric " + std::to_string(i));
    check(metric(cy, "systemCOP") && metric(cy, "systemCOP")->unit.empty(), "COP is dimensionless");
    check(metric(cy, "loop1_Wcomp") && metric(cy, "loop1_Wcomp")->value == 500.0, "loop1 Wcomp");
    check(metric(cy, "loop0_massFlow") && metric(cy, "loop0_massFlow")->unit == "kg/s",
          "massFlow unit");
    check(cy.warningCodes == std::vector<std::string>{"SYS_W", "HIGH_DISCHARGE_TEMP"},
          "cycle warning codes: SystemResult.warnings once, loop codes not doubled");
  }

  // A failed solve: an error row with no metrics.
  {
    cryo::PlateSimResult bad;
    bad.ok = false;
    bad.error = "diverged";
    const RunRecord f = recordFromPlate(bad, meta("p08", "2026-11-24T10:04:00Z"));
    check(!f.ok && f.error == std::optional<std::string>("diverged") && f.metrics.empty(),
          "failed plate: error, no metrics");
    cryo::SystemResult badc;
    const RunRecord fc = recordFromCycle(badc, meta("c08", "2026-11-24T10:04:00Z"));
    check(!fc.ok && fc.error.has_value() && fc.metrics.empty(), "failed cycle: error, no metrics");
  }

  // ---- deltas: pin A, then B - A ----
  RunHistory h;
  h.records = {a, tp, sp, cy};
  h.baselineId = a.id;
  const RunRecord* base = findRunRecord(h, *h.baselineId);
  check(base != nullptr && base->id == "p01", "findRunRecord finds the baseline");
  check(findRunRecord(h, "nope") == nullptr, "findRunRecord: unknown id is null");
  if (base != nullptr) {
    const auto d = runMetricDelta(tp, *base, "Tmax");
    check(d.has_value() && bitEqual(*d, plateTwoPhase().Tmax - plateNoChannels().Tmax),
          "dTmax equals B.Tmax - A.Tmax exactly");
    check(!runMetricDelta(tp, *base, "dP").has_value(), "no delta for a key the baseline lacks");
    check(!runMetricDelta(cy, *base, "Tmax").has_value(), "plate vs cycle: no delta");
    check(runRecordDeltas(cy, *base).empty(), "plate vs cycle: no deltas");
    check(runRecordDeltas(*base, cy).empty(), "cycle vs plate: no deltas");
    // Even when a cycle record carries a key of the same name, kinds never mix.
    RunRecord cyShared = cy;
    cyShared.metrics.push_back(RunMetric{"Tmax", 1.0, "K"});
    check(!runMetricDelta(cyShared, *base, "Tmax").has_value(), "same key, other kind: no delta");
    check(runRecordDeltas(cyShared, *base).empty(), "same key, other kind: no deltas");
    const auto all = runRecordDeltas(tp, *base);
    check(all.size() == 5, "two-phase vs A: 5 shared keys", std::to_string(all.size()));
    if (!all.empty())
      check(all[0].key == "Tmax" && bitEqual(all[0].delta, 360.875 - 351.25) && all[0].unit == "K",
            "first delta is signed Tmax");
    const auto neg = runMetricDelta(sp, *base, "Tmax");
    check(neg.has_value() && *neg < 0 && bitEqual(*neg, 330.5 - 351.25), "negative delta signed");
    const auto self = runMetricDelta(*base, *base, "Rjc");
    check(self.has_value() && *self == 0.0, "baseline against itself is 0");
  }

  // ---- status ----
  {
    const std::vector<std::string> known = {"native-0.1.0", "e1-0.3.0", "adaptive-hmm-0.1.2"};
    RunRecord r = a;
    check(runRecordStatus(r, r.inputFp, known) == RunStatus::Current, "status: current");
    check(runRecordStatus(r, "fnv1a64:ffffffffffffffff", known) == RunStatus::InputsChanged,
          "status: inputs changed");
    check(runRecordStatus(r, "", known) == RunStatus::InputsChanged, "status: no current hash");
    r.engineStamp = "e1-0.3.0;adaptive=adaptive-hmm-0.1.2";
    check(runRecordStatus(r, r.inputFp, known) == RunStatus::Current, "status: keyed components");
    r.engineStamp = "e1-0.3.0;channels=e7-sp-native-9.9.9";
    check(runRecordStatus(r, r.inputFp, known) == RunStatus::EngineUpdated,
          "status: unknown version string reads engine updated");
    check(runRecordStatus(r, "other", known) == RunStatus::EngineUpdated,
          "status: engine updated wins over inputs changed");
    expectEq(runStatusText(RunStatus::Current), "current", "status text current");
    expectEq(runStatusText(RunStatus::InputsChanged), "stale: inputs changed", "status text inputs");
    expectEq(runStatusText(RunStatus::EngineUpdated), "stale: engine updated", "status text engine");
  }

  // ---- CSV in both unit modes ----
  cryo::PlateSimResult nanPlate = plateBase(340.0, 330.0, kNaN, 0.0);
  const RunRecord n = recordFromPlate(nanPlate, meta("p04", "2026-11-24T10:05:00Z"));
  const std::vector<RunRecord> rows = {a, tp, sp, n, cy};
  const std::vector<RunStatus> st = {RunStatus::Current, RunStatus::InputsChanged,
                                     RunStatus::Current, RunStatus::EngineUpdated,
                                     RunStatus::Current};
  const std::string gui = runRecordsCsv(rows, st, callerStamp(), RunCsvUnits::Screen);
  const std::string headless = runRecordsCsv(rows, st, callerStamp(), RunCsvUnits::SI);

  const std::string expectedStamp =
      "\xEF\xBB\xBF"
      "# format: cryostudio-export-1\n"
      "# table: run_records\n"
      "# app_version: dev\n"
      "# commit: 0123456789abcdef0123456789abcdef01234567\n"
      "# engine_version: per-row\n"
      "# input_hash: per-row\n"
      "# inputs_current: per-row\n"
      "# mesh: unavailable\n"
      "# exported_utc: 2026-11-24T12:00:00Z\n";
  check(gui.compare(0, expectedStamp.size(), expectedStamp) == 0,
        "GUI CSV starts with 1C's stamp lines (run_records, per-row, mesh unavailable)");
  check(headless.compare(0, expectedStamp.size(), expectedStamp) == 0,
        "headless CSV starts with the same stamp block and BOM");
  check(gui.substr(0, 3) == writeStampLines(CsvStampLines{}, true), "BOM written through csv_format");
  check(!gui.empty() && gui.back() == '\n', "CSV ends with LF");

  const auto guiLines = splitLines(gui.substr(expectedStamp.size()));
  const auto siLines = splitLines(headless.substr(expectedStamp.size()));
  check(guiLines.size() == 1 + rows.size(), "GUI: header + one line per record",
        std::to_string(guiLines.size()));
  check(siLines.size() == 1 + rows.size(), "SI: header + one line per record");
  const auto gh = splitCsv(at(guiLines, 0));
  const auto sh = splitCsv(at(siLines, 0));
  const std::vector<std::string> fixed = {"id", "kind", "label", "created_utc", "status",
                                          "engine_version", "input_hash", "backend", "ok", "error",
                                          "sweep_id", "sweep_field", "sweep_value"};
  for (std::size_t i = 0; i < fixed.size(); ++i) {
    expectEq(at(gh, i), fixed[i], "GUI fixed column " + std::to_string(i));
    expectEq(at(sh, i), fixed[i], "SI fixed column " + std::to_string(i));
  }
  expectEq(gh.empty() ? "" : gh.back(), "warnings", "GUI last column");
  for (const char* name : {"Tmax_C", "TbaseAvg_C", "Rjc_K_per_W", "dT_coolant_K", "totalPower_W",
                           "Tj:CPU_C", "Tj:source 2_C", "dP_kPa", "Tout_C", "netCapacity_W",
                           "systemCOP", "loop0_Pe_bar", "loop1_Te_C", "loop0_massFlow_g_per_s",
                           "loop1_Wcomp_W", "loop0_dischargeT_C"})
    check(columnIndex(gh, name) < gh.size(), std::string("GUI header has ") + name);
  for (const char* name : {"Tmax_K", "TbaseAvg_K", "Rjc_K_per_W", "dT_coolant_K", "dP_Pa",
                           "Tout_K", "netCapacity_W", "systemCOP", "loop0_Pe_Pa", "loop1_Te_K",
                           "loop0_massFlow_kg_per_s"})
    check(columnIndex(sh, name) < sh.size(), std::string("SI header has ") + name);
  check(columnIndex(gh, "Tmax_K") > gh.size(), "GUI header has no Tmax_K");
  check(columnIndex(sh, "Tmax_C") > sh.size(), "SI header has no Tmax_C");

  // Row values.
  const auto g1 = splitCsv(at(guiLines, 1));  // a
  const auto g2 = splitCsv(at(guiLines, 2));  // two-phase
  const auto g4 = splitCsv(at(guiLines, 4));  // NaN Rjc
  const auto g5 = splitCsv(at(guiLines, 5));  // cycle
  const auto s1 = splitCsv(at(siLines, 1));
  const auto s3 = splitCsv(at(siLines, 3));
  expectEq(at(g1, 0), "p01", "row 1 id");
  expectEq(at(g1, 1), "plate", "row 1 kind");
  expectEq(at(g1, 4), "current", "row 1 status");
  expectEq(at(g1, 5), "native-0.1.0", "row 1 engine_version column");
  expectEq(at(g1, 6), "fnv1a64:0000000000000001", "row 1 input_hash column");
  expectEq(at(g1, 8), "true", "row 1 ok");
  expectEq(at(g2, 4), "stale: inputs changed", "row 2 status");
  expectEq(at(g1, columnIndex(gh, "Tmax_C")), csvNumber(toC(351.25)), "GUI Tmax in C");
  expectEq(at(s1, columnIndex(sh, "Tmax_K")), csvNumber(351.25), "SI Tmax in K, %.17g");
  expectEq(at(g1, columnIndex(gh, "dT_coolant_K")), csvNumber(12.5), "GUI dT stays K");
  expectEq(at(g1, columnIndex(gh, "dP_kPa")), "", "no-channels row: dP cell empty");
  expectEq(at(g2, columnIndex(gh, "dP_kPa")), csvNumber(toKPa(12345.5)), "GUI dP in kPa");
  expectEq(at(s3, columnIndex(sh, "Tout_K")), csvNumber(301.5), "SI Tout in K");
  expectEq(at(g4, columnIndex(gh, "Rjc_K_per_W")), "", "NaN Rjc gives a blank CSV cell");
  expectEq(at(g4, columnIndex(gh, "Tmax_C")), csvNumber(toC(340.0)), "NaN row keeps finite cells");
  expectEq(at(g4, 4), "stale: engine updated", "row 4 status");
  expectEq(at(g5, 1), "cycle", "row 5 kind");
  expectEq(at(g5, columnIndex(gh, "Tmax_C")), "", "cycle row: plate cells empty");
  expectEq(at(g5, columnIndex(gh, "loop0_Pe_bar")), csvNumber(toBar(2.0e5)), "GUI Pe in bar");
  expectEq(at(g5, columnIndex(gh, "loop0_massFlow_g_per_s")), csvNumber(toGs(0.0125)),
           "GUI massFlow in g/s");
  expectEq(at(g5, columnIndex(gh, "systemCOP")), csvNumber(1.75), "COP unconverted");
  expectEq(at(g5, gh.size() - 1), "SYS_W;HIGH_DISCHARGE_TEMP", "warning codes joined by ';'");

  // Sweep columns and a missing status entry.
  {
    RunRecord sw = a;
    sw.sweepId = "s1";
    sw.sweepField = "heatLoad";
    sw.sweepValue = 300.0;
    RunRecord swt = tp;
    swt.sweepId = "s2";
    swt.sweepField = "inletT";
    swt.sweepValue = 298.15;
    const std::string w = runRecordsCsv({sw}, {}, callerStamp(), RunCsvUnits::Screen, "W");
    const auto wl = splitLines(w.substr(expectedStamp.size()));
    const auto wh = splitCsv(at(wl, 0));
    const auto wr = splitCsv(at(wl, 1));
    expectEq(at(wh, 12), "sweep_value_W", "sweep value header names its unit");
    expectEq(at(wr, 10), "s1", "sweep id cell");
    expectEq(at(wr, 11), "heatLoad", "sweep field cell");
    expectEq(at(wr, 12), csvNumber(300.0), "sweep value cell");
    expectEq(at(wr, 4), "", "missing status entry gives an empty cell");
    const std::string t = runRecordsCsv({swt}, {RunStatus::Current}, callerStamp(),
                                        RunCsvUnits::Screen, "K");
    const auto tl = splitLines(t.substr(expectedStamp.size()));
    expectEq(at(splitCsv(at(tl, 0)), 12), "sweep_value_C", "temperature sweep header in C");
    expectEq(at(splitCsv(at(tl, 1)), 12), csvNumber(toC(298.15)), "temperature sweep value in C");
    const std::string tsi = runRecordsCsv({swt}, {RunStatus::Current}, callerStamp(),
                                          RunCsvUnits::SI, "K");
    const auto tsl = splitLines(tsi.substr(expectedStamp.size()));
    expectEq(at(splitCsv(at(tsl, 0)), 12), "sweep_value_K", "SI sweep header in K");
    expectEq(at(splitCsv(at(tsl, 1)), 12), csvNumber(298.15), "SI sweep value in K");
  }

  // A label with a comma and a quote is quoted through csv_format.
  {
    RunRecord q = a;
    q.label = "die \"A\", left";
    const std::string c = runRecordsCsv({q}, {RunStatus::Current}, callerStamp(), RunCsvUnits::SI);
    const auto cl = splitLines(c.substr(expectedStamp.size()));
    check(at(cl, 1).find(csvField(q.label)) != std::string::npos, "label quoted by csvField");
    expectEq(at(splitCsv(at(cl, 1)), 2), q.label, "label round-trips through RFC 4180");
  }
}

// ---- test 2 ---------------------------------------------------------------------------------

std::string utcFor(int i) {
  // Distinct, increasing, fixed: 2026-11-24T00:00:00Z + i seconds (i < 86400).
  char buf[32];
  std::snprintf(buf, sizeof(buf), "2026-11-24T%02d:%02d:%02dZ", i / 3600, (i / 60) % 60, i % 60);
  return buf;
}

RunRecord numbered(int i) {
  RunRecord r;
  char id[16];
  std::snprintf(id, sizeof(id), "r%04d", i);
  r.id = id;
  r.kind = i % 2 == 0 ? RunKind::Cycle : RunKind::Plate;
  r.label = "run " + std::to_string(i);
  r.createdUtc = utcFor(i);
  r.inputFp = "fnv1a64:0123456789abcdef";
  r.engineStamp = "native-0.1.0";
  r.backend = i % 3 == 0 ? "gpu" : "cpu";
  r.ok = true;
  r.metrics = {{"Tmax", 300.0 + 0.1 * i, "K"},
               {"nan", kNaN, "K"},
               {"pinf", kInf, "W"},
               {"ninf", -kInf, "Pa"},
               {"tiny", 4.9406564584124654e-324 * i, ""},
               {"negzero", -0.0, ""},
               {"third", 1.0 / 3.0 + i, "K/W"}};
  r.warningCodes = {"A", "B"};
  if (i % 5 == 0) {
    r.sweepId = "sw";
    r.sweepField = "heatLoad";
    r.sweepValue = 100.0 + i;
  }
  if (i % 7 == 0) {
    r.ok = false;
    r.error = "failed " + std::to_string(i);
    r.metrics.clear();
  }
  return r;
}

bool sameRecord(const RunRecord& a, const RunRecord& b) {
  if (a.id != b.id || a.kind != b.kind || a.label != b.label || a.createdUtc != b.createdUtc ||
      a.inputFp != b.inputFp || a.engineStamp != b.engineStamp || a.backend != b.backend ||
      a.ok != b.ok || a.error != b.error || a.warningCodes != b.warningCodes ||
      a.sweepId != b.sweepId || a.sweepField != b.sweepField ||
      a.sweepValue.has_value() != b.sweepValue.has_value() || a.metrics.size() != b.metrics.size())
    return false;
  if (a.sweepValue.has_value() && !bitEqual(*a.sweepValue, *b.sweepValue)) return false;
  for (std::size_t i = 0; i < a.metrics.size(); ++i) {
    const auto& x = a.metrics[i];
    const auto& y = b.metrics[i];
    if (x.key != y.key || x.unit != y.unit) return false;
    if (std::isnan(x.value)) {
      if (!std::isnan(y.value)) return false;
    } else if (std::isinf(x.value)) {
      if (!std::isinf(y.value) || (x.value > 0) != (y.value > 0)) return false;
    } else if (!bitEqual(x.value, y.value)) {
      return false;
    }
  }
  return true;
}

void testSidecar(const fs::path& dir) {
  expectEq(runHistorySidecarPath("/a/b/design.json"), "/a/b/design.json.cryoruns", "sidecar path");

  // Missing file: empty, writable, no error.
  const fs::path missing = dir / "missing.cryoruns";
  {
    const RunHistoryLoad l = readRunHistoryFile(missing.string());
    check(l.state == RunHistoryFileState::Missing && l.writable() && l.error.empty() &&
              l.history.records.empty(),
          "missing sidecar: empty, writable");
  }

  // ---- 501 records, baseline = record 1 ----
  RunHistory big;
  for (int i = 1; i <= 501; ++i) big.records.push_back(numbered(i));
  big.baselineId = "r0001";
  const fs::path p = dir / "design.json.cryoruns";
  {
    const RunHistoryWrite w = writeRunHistoryFile(p.string(), big);
    check(w.ok, "write 501 records", w.error);
    const RunHistoryLoad l = readRunHistoryFile(p.string());
    check(l.state == RunHistoryFileState::Ok && l.error.empty(), "read back: Ok", l.error);
    check(l.history.records.size() == 500, "500 records remain",
          std::to_string(l.history.records.size()));
    check(findRunRecord(l.history, "r0001") != nullptr, "record 1 (the baseline) is present");
    check(findRunRecord(l.history, "r0002") == nullptr, "record 2, the oldest non-baseline, evicted");
    check(l.history.baselineId == std::optional<std::string>("r0001"), "baseline id round-trips");
    bool allSame = true;
    for (const auto& r : l.history.records) {
      const RunRecord* orig = findRunRecord(big, r.id);
      if (orig == nullptr || !sameRecord(*orig, r)) {
        allSame = false;
        check(false, "round-trip record " + r.id);
        break;
      }
    }
    check(allSame, "finite values bit for bit, non-finite the same class, every field equal");
    const RunRecord* r3 = findRunRecord(l.history, "r0003");
    check(r3 != nullptr && r3->metrics.size() == 7 && std::isnan(r3->metrics[1].value) &&
              r3->metrics[2].value == kInf && r3->metrics[3].value == -kInf &&
              std::signbit(r3->metrics[5].value),
          "NaN, +Infinity, -Infinity and -0 come back");
    check(w.merged.records.size() == 500 && w.merged.baselineId == big.baselineId,
          "the write reports what it wrote");
    const std::string bytes = readFile(p);
    check(bytes.find("\"NaN\"") != std::string::npos &&
              bytes.find("\"Infinity\"") != std::string::npos &&
              bytes.find("\"-Infinity\"") != std::string::npos,
          "non-finite values are spelled");
    check(bytes.find("null") == std::string::npos, "no null in the sidecar");
    check(bytes.rfind("{\n  \"baselineId\": \"r0001\",\n  \"format\": \"cryo-runs\",", 0) == 0,
          "canonical form: sorted keys, 2-space indent");

    // Same records, same bytes: write the read-back history over the file again.
    const RunHistoryWrite again = writeRunHistoryFile(p.string(), l.history);
    check(again.ok, "second write", again.error);
    check(readFile(p) == bytes, "a sidecar written twice from the same records has the same bytes");
    check(runHistoryToJson(l.history) == bytes, "runHistoryToJson equals the file bytes");
  }

  // ---- the record cap: one under, at, one over ----
  for (const std::size_t n : {std::size_t{499}, std::size_t{500}, std::size_t{501}}) {
    RunHistory h;
    for (std::size_t i = 1; i <= n; ++i) h.records.push_back(numbered(static_cast<int>(i)));
    h.baselineId = "r0001";
    capRunHistory(h);
    const std::size_t expect = n > kRunHistoryMaxRecords ? kRunHistoryMaxRecords : n;
    check(h.records.size() == expect, "cap at " + std::to_string(n) + " records",
          std::to_string(h.records.size()));
    check(findRunRecord(h, "r0001") != nullptr, "cap keeps the baseline at " + std::to_string(n));
    check((findRunRecord(h, "r0002") != nullptr) == (n <= kRunHistoryMaxRecords),
          "cap evicts the oldest only when over, at " + std::to_string(n));
  }
  {
    // Without a baseline, the oldest record itself goes.
    RunHistory h;
    for (int i = 1; i <= 501; ++i) h.records.push_back(numbered(i));
    capRunHistory(h);
    check(h.records.size() == 500 && findRunRecord(h, "r0001") == nullptr &&
              findRunRecord(h, "r0002") != nullptr,
          "no baseline: record 1 evicted");
  }

  // ---- merge: an extra unknown on-disk record survives ----
  const fs::path m = dir / "merge.cryoruns";
  {
    RunHistory disk;
    disk.records = {numbered(1), numbered(2)};
    RunHistory extra;
    extra.records = {numbered(900)};
    extra.records[0].id = "extra";
    extra.records[0].createdUtc = "2026-11-24T00:00:01Z";  // same second as r0001
    disk.records.push_back(extra.records[0]);
    disk.baselineId = "r0002";
    writeFile(m, runHistoryToJson(disk));

    RunHistory mem;  // never adopted the file: it knows r0001 (renamed) and a new r0003
    RunRecord renamed = numbered(1);
    renamed.label = "renamed";
    mem.records = {renamed, numbered(3)};
    const RunHistoryWrite w = writeRunHistoryFile(m.string(), mem);
    check(w.ok, "merge write", w.error);
    const RunHistoryLoad l = readRunHistoryFile(m.string());
    check(l.history.records.size() == 4, "merge: 4 records", std::to_string(l.history.records.size()));
    check(findRunRecord(l.history, "extra") != nullptr, "the extra on-disk record survives the merge");
    check(findRunRecord(l.history, "r0002") != nullptr, "unread on-disk record kept");
    const RunRecord* r1 = findRunRecord(l.history, "r0001");
    check(r1 != nullptr && r1->label == "renamed", "in-memory record replaces the on-disk one");
    check(l.history.baselineId == std::optional<std::string>("r0002"),
          "on-disk baseline kept when memory has none");
    if (l.history.records.size() == 4) {
      expectEq(l.history.records[0].id, "r0001", "merge order 0 (memory first within a second)");
      expectEq(l.history.records[1].id, "extra", "merge order 1");
      expectEq(l.history.records[2].id, "r0002", "merge order 2");
      expectEq(l.history.records[3].id, "r0003", "merge order 3");
    }

    // An adopted history that deleted a record and cleared the baseline does not bring them back.
    RunHistory adopted = l.history;
    adopted.records.erase(adopted.records.begin() + 2);  // r0002
    adopted.baselineId.reset();
    RunHistoryEdits edits;
    edits.removedIds = {"r0002"};
    edits.baselineCleared = true;
    const RunHistoryWrite w2 = writeRunHistoryFile(m.string(), adopted, edits);
    check(w2.ok, "write with edits", w2.error);
    const RunHistoryLoad l2 = readRunHistoryFile(m.string());
    check(findRunRecord(l2.history, "r0002") == nullptr, "a deleted record stays deleted");
    check(!l2.history.baselineId.has_value(), "a cleared baseline stays cleared");
    check(l2.history.records.size() == 3, "3 records after delete");

    // A pinned baseline in memory wins over the file's.
    RunHistory pin = l2.history;
    pin.baselineId = "r0003";
    check(writeRunHistoryFile(m.string(), pin).ok, "write a new pin");
    check(readRunHistoryFile(m.string()).history.baselineId == std::optional<std::string>("r0003"),
          "in-memory baseline wins");
    // A baseline that names no record is dropped.
    RunHistory dangling;
    dangling.baselineId = "nobody";
    const RunHistory merged = mergeRunHistory(RunHistory{}, dangling);
    check(!merged.baselineId.has_value(), "dangling baseline dropped");
  }

  // ---- unknown keys are ignored ----
  {
    const std::string text =
        "{\"format\":\"cryo-runs\",\"version\":1,\"future\":{\"x\":1},\"records\":[{\"id\":\"u1\","
        "\"kind\":\"plate\",\"ok\":true,\"metrics\":[{\"key\":\"Tmax\",\"value\":300,\"unit\":\"K\","
        "\"extra\":2}],\"whatever\":[1,2]}]}";
    const RunHistoryLoad l = runHistoryFromJson(text);
    check(l.state == RunHistoryFileState::Ok && l.history.records.size() == 1 &&
              l.history.records[0].metrics.size() == 1 &&
              l.history.records[0].metrics[0].value == 300.0,
          "version 1 with unknown keys reads", l.error);
  }

  // ---- version 2: read-only, bytes unchanged after a write attempt ----
  {
    const fs::path v2 = dir / "v2.cryoruns";
    RunHistory h;
    h.records = {numbered(1), numbered(2)};
    std::string text = runHistoryToJson(h);
    const std::string from = "\"version\": 1";
    const std::size_t at1 = text.find(from);
    check(at1 != std::string::npos, "version key present in the canonical text");
    if (at1 != std::string::npos) text.replace(at1, from.size(), "\"version\": 2");
    writeFile(v2, text);
    const RunHistoryLoad l = readRunHistoryFile(v2.string());
    check(l.state == RunHistoryFileState::Newer && !l.writable() && !l.error.empty(),
          "version 2 is flagged read-only");
    check(l.history.records.size() == 2, "version 2 records shown read-only");
    // A record that no longer parses as version 1 is skipped, not the whole file.
    {
      const fs::path v2b = dir / "v2-partial.cryoruns";
      RunHistory hb;
      hb.records = {numbered(1), numbered(2), numbered(3)};
      hb.baselineId = numbered(2).id;
      std::string tb = runHistoryToJson(hb);
      const std::size_t atV = tb.find("\"version\": 1");
      check(atV != std::string::npos, "partial: version key present");
      if (atV != std::string::npos) tb.replace(atV, 12, "\"version\": 2");
      // numbered(2) is the only cycle record: give it a kind version 1 does not know.
      const std::size_t atK = tb.find("\"kind\": \"cycle\"");
      check(atK != std::string::npos && tb.find("\"kind\": \"cycle\"", atK + 1) == std::string::npos,
            "partial: exactly one cycle record");
      if (atK != std::string::npos) tb.replace(atK, 15, "\"kind\": \"transient\"");
      writeFile(v2b, tb);
      const RunHistoryLoad lb = readRunHistoryFile(v2b.string());
      check(lb.state == RunHistoryFileState::Newer, "partial version 2 is Newer");
      check(lb.history.records.size() == 2 && lb.history.records[0].id == numbered(1).id &&
                lb.history.records[1].id == numbered(3).id,
            "version 2: the unparsable record is skipped, the others shown",
            std::to_string(lb.history.records.size()));
      check(!lb.history.baselineId.has_value(), "version 2: a skipped baseline is dropped");
    }
    RunHistory mem;
    mem.records = {numbered(3)};
    const RunHistoryWrite w = writeRunHistoryFile(v2.string(), mem);
    check(!w.ok && !w.error.empty(), "write over version 2 is refused");
    check(readFile(v2) == text, "version 2 bytes unchanged after a write attempt");
  }

  // ---- truncated: empty history and an error, and never overwritten ----
  {
    const fs::path t = dir / "truncated.cryoruns";
    RunHistory h;
    h.records = {numbered(1), numbered(2), numbered(3)};
    const std::string full = runHistoryToJson(h);
    const std::string cut = full.substr(0, full.size() / 2);
    writeFile(t, cut);
    const RunHistoryLoad l = readRunHistoryFile(t.string());
    check(l.state == RunHistoryFileState::Unreadable && l.history.records.empty() &&
              !l.error.empty() && !l.writable(),
          "truncated file gives an empty history and an error");
    const RunHistoryWrite w = writeRunHistoryFile(t.string(), h);
    check(!w.ok, "write over an unreadable file is refused");
    check(readFile(t) == cut, "unreadable file bytes unchanged");
    // Other unreadable shapes.
    check(runHistoryFromJson("{\"format\":\"other\",\"version\":1,\"records\":[]}").state ==
              RunHistoryFileState::Unreadable,
          "another format is unreadable");
    check(runHistoryFromJson("{\"format\":\"cryo-runs\",\"records\":[]}").state ==
              RunHistoryFileState::Unreadable,
          "no version is unreadable");
    check(runHistoryFromJson("{\"format\":\"cryo-runs\",\"version\":1,\"records\":[{\"id\":\"a\","
                             "\"kind\":\"plate\"},{\"id\":\"a\",\"kind\":\"plate\"}]}")
                  .state == RunHistoryFileState::Unreadable,
          "duplicate ids are unreadable");
    check(runHistoryFromJson("{\"format\":\"cryo-runs\",\"version\":1,\"records\":[{\"id\":\"a\","
                             "\"kind\":\"loop\"}]}")
                  .state == RunHistoryFileState::Unreadable,
          "an unknown kind is unreadable");
  }

  // ---- the 64 MiB read cap: one under, at, one over ----
  {
    RunHistory h;
    h.records = {numbered(1)};
    const std::string text = runHistoryToJson(h);
    for (const long long delta : {-1LL, 0LL, 1LL}) {
      const std::size_t size = static_cast<std::size_t>(
          static_cast<long long>(kRunHistoryMaxFileBytes) + delta);
      std::string padded = text;
      padded.append(size - padded.size(), ' ');  // trailing whitespace keeps the JSON valid
      const fs::path c = dir / ("cap" + std::to_string(delta + 1) + ".cryoruns");
      writeFile(c, padded);
      const RunHistoryLoad l = readRunHistoryFile(c.string());
      const std::string what = "64 MiB cap " + std::to_string(delta) + " byte(s): ";
      if (delta <= 0) {
        check(l.state == RunHistoryFileState::Ok && l.history.records.size() == 1,
              what + "read", l.error);
      } else {
        check(l.state == RunHistoryFileState::TooLarge && !l.writable() &&
                  l.history.records.empty() && !l.error.empty(),
              what + "read-only, not loaded");
        const RunHistoryWrite w = writeRunHistoryFile(c.string(), h);
        check(!w.ok, what + "write refused");
        check(fs::file_size(c) == size && readFile(c) == padded, what + "bytes unchanged");
      }
      fs::remove(c);
    }
  }

  // ---- a directory at the path is unreadable and left alone ----
  {
    const fs::path d = dir / "adir.cryoruns";
    fs::create_directories(d);
    const RunHistoryLoad l = readRunHistoryFile(d.string());
    check(l.state == RunHistoryFileState::Unreadable && !l.writable(), "a directory is unreadable");
    check(!writeRunHistoryFile(d.string(), big).ok && fs::is_directory(d), "a directory is left alone");
  }
}

}  // namespace

int main() {
  testExtraction();

  const fs::path dir = fs::temp_directory_path() /
                       ("cryo-run-record-test-" + std::to_string(std::hash<std::string>{}(__FILE__)));
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  testSidecar(dir);
  fs::remove_all(dir, ec);

  return exitCode();
}
