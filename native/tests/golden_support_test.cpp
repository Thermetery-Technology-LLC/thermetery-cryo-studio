// ============================================================================================
// golden_support_test.cpp (N1.1, label cpu). Unit-tests the golden.hpp support layer:
//   - loadF64Array null->NaN; loadF32Array narrowing + null->NaN; loadI32/U8 strictness
//   - bitEqual NaN canonicalization
//   - ulpDistance: zero, monotonicity, sign/NaN/Inf sentinels
//   - approxEqual rel/abs tolerance and NaN==NaN
//   - compareF64Arrays first-fail + worst-offender reporting
//   - compareWarningSets missing/extra multiset reporting, and its THIN_FEATURE_* filter (E18/2C)
//   - real discovery + load of a committed system golden and a native module reference fixture
// ============================================================================================
#include <cmath>
#include <limits>
#include <vector>

#include <exception>

#include "golden.hpp"

using namespace cryo::testing;

static void run() {
  const double NaN = std::numeric_limits<double>::quiet_NaN();

  // ---- loadF64Array: null -> NaN ----
  {
    auto j = nlohmann::json::parse("[1.0, null, 2.5, null]");
    auto v = loadF64Array(j);
    check(v.size() == 4, "loadF64Array size");
    check(v[0] == 1.0 && v[2] == 2.5, "loadF64Array numbers");
    check(std::isnan(v[1]) && std::isnan(v[3]), "loadF64Array null->NaN");
  }
  // shortest-round-trip parse must be bit-exact (no float intermediary).
  {
    auto j = nlohmann::json::parse("[0.1]");
    auto v = loadF64Array(j);
    check(v[0] == 0.1, "loadF64Array parses 0.1 bit-exactly");
  }
  // ---- loadF32Array narrowing + null ----
  {
    auto j = nlohmann::json::parse("[0.1, null]");
    auto v = loadF32Array(j);
    check(v.size() == 2, "loadF32Array size");
    check(v[0] == static_cast<float>(0.1), "loadF32Array single round-to-nearest");
    check(std::isnan(v[1]), "loadF32Array null->NaN");
  }
  // ---- loadI32Array / loadU8Array strictness ----
  {
    auto v = loadI32Array(nlohmann::json::parse("[-1, 0, 42]"));
    check(v.size() == 3 && v[0] == -1 && v[2] == 42, "loadI32Array values");
    bool threw = false;
    try {
      loadI32Array(nlohmann::json::parse("[1.5]"));
    } catch (const std::exception&) {
      threw = true;
    }
    check(threw, "loadI32Array throws on fraction");
    threw = false;
    try {
      loadI32Array(nlohmann::json::parse("[null]"));
    } catch (const std::exception&) {
      threw = true;
    }
    check(threw, "loadI32Array throws on null");
    auto u = loadU8Array(nlohmann::json::parse("[0, 1, 255]"));
    check(u.size() == 3 && u[2] == 255, "loadU8Array values");
  }

  // ---- bitEqual NaN canonicalization ----
  {
    std::vector<double> a{1.0, NaN, 3.0};
    std::vector<double> b{1.0, NaN, 3.0};
    check(bitEqualF64(a, b), "bitEqualF64 with NaN canonicalized");
    std::vector<double> c{1.0, NaN, 3.5};
    check(!bitEqualF64(a, c), "bitEqualF64 detects diff");
    std::vector<float> fa{1.0f, std::numeric_limits<float>::quiet_NaN()};
    std::vector<float> fb{1.0f, std::numeric_limits<float>::quiet_NaN()};
    check(bitEqualF32(fa, fb), "bitEqualF32 NaN canonicalized");
    // +0 vs -0 differ in bits.
    std::vector<double> z1{0.0}, z2{-0.0};
    check(!bitEqualF64(z1, z2), "bitEqualF64 distinguishes +0/-0");
  }

  // ---- ulpDistance ----
  {
    check(ulpDistance(1.0, 1.0) == 0, "ulpDistance identical = 0");
    const double next = std::nextafter(1.0, 2.0);
    check(ulpDistance(1.0, next) == 1, "ulpDistance adjacent = 1");
    // Monotonicity: farther apart => larger ulp distance.
    const double n2 = std::nextafter(next, 2.0);
    check(ulpDistance(1.0, n2) == 2, "ulpDistance two-away = 2");
    check(ulpDistance(1.0, n2) > ulpDistance(1.0, next), "ulpDistance monotone");
    // Across zero: -eps and +eps are 2 ulp apart (through the two zeros).
    const double posMin = std::numeric_limits<double>::denorm_min();
    check(ulpDistance(-posMin, posMin) == 2, "ulpDistance across zero");
    check(ulpDistance(0.0, -0.0) == 0, "ulpDistance +0/-0 = 0");
    // Sentinels.
    check(ulpDistance(NaN, 1.0) == INT64_MAX, "ulpDistance NaN sentinel");
    check(ulpDistance(NaN, NaN) == 0, "ulpDistance NaN==NaN = 0");
    const double inf = std::numeric_limits<double>::infinity();
    check(ulpDistance(inf, 1.0) == INT64_MAX, "ulpDistance Inf-vs-finite sentinel");
    check(ulpDistance(inf, inf) == 0, "ulpDistance +Inf==+Inf = 0");
    check(ulpDistance(inf, -inf) == INT64_MAX, "ulpDistance +Inf/-Inf sentinel");
  }

  // ---- approxEqual ----
  {
    check(approxEqual(1.0, 1.0 + 1e-9, 1e-6), "approxEqual within relTol");
    check(!approxEqual(1.0, 1.1, 1e-6), "approxEqual outside relTol");
    check(approxEqual(0.0, 1e-10, 0.0, 1e-9), "approxEqual absTol near zero");
    check(approxEqual(NaN, NaN, 1e-6), "approxEqual NaN==NaN true");
    check(!approxEqual(NaN, 1.0, 1e-6), "approxEqual NaN vs number false");
  }

  // ---- compareF64Arrays first-fail + worst-offender ----
  {
    std::vector<double> exp{1.0, 2.0, 3.0, 4.0};
    std::vector<double> act{1.0, 2.0, 3.5, 4.0};  // only index 2 diverges
    auto rep = compareF64Arrays(exp, act, 1e-6);
    check(!rep.pass, "compareF64Arrays detects mismatch");
    check(rep.firstFailIndex == 2, "compareF64Arrays first-fail index");
    check(rep.worstIndex == 2, "compareF64Arrays worst index");
    check(std::fabs(rep.worstAbsErr - 0.5) < 1e-12, "compareF64Arrays worstAbsErr");

    // Worst offender is the LARGER error even when an earlier smaller error fails first.
    std::vector<double> exp2{1.0, 10.0, 100.0};
    std::vector<double> act2{1.5, 10.2, 130.0};  // errs 0.5, 0.2, 30
    auto rep2 = compareF64Arrays(exp2, act2, 1e-9);
    check(rep2.firstFailIndex == 0, "compareF64Arrays first-fail is earliest");
    check(rep2.worstIndex == 2, "compareF64Arrays worst is largest abs error");

    // Passing case.
    auto repOk = compareF64Arrays(exp, exp, 0.0);
    check(repOk.pass, "compareF64Arrays identical passes");

    // Size mismatch.
    auto repSz = compareF64Arrays({1.0, 2.0}, {1.0}, 1e-6);
    check(!repSz.pass, "compareF64Arrays size mismatch fails");

    // NaN in matching positions passes; mismatched NaN fails.
    auto repNan = compareF64Arrays({1.0, NaN}, {1.0, NaN}, 1e-6);
    check(repNan.pass, "compareF64Arrays NaN==NaN passes");
    auto repNan2 = compareF64Arrays({1.0, NaN}, {1.0, 2.0}, 1e-6);
    check(!repNan2.pass && repNan2.firstFailIndex == 1, "compareF64Arrays NaN mismatch fails");
  }

  // ---- compareWarningSets missing/extra ----
  {
    using P = std::pair<std::string, std::string>;
    std::vector<P> expected{{"A", "info"}, {"B", "warning"}, {"B", "warning"}};
    std::vector<P> actual{{"B", "warning"}, {"C", "critical"}};
    auto rep = compareWarningSets(expected, actual);
    check(!rep.pass, "compareWarningSets mismatch");
    // missing: A/info once, B/warning once (expected 2, actual 1)
    check(rep.missing.size() == 2, "compareWarningSets missing count");
    // extra: C/critical
    check(rep.extra.size() == 1 && rep.extra[0] == "C/critical", "compareWarningSets extra");

    // Order-normalized: same multiset in different order passes.
    std::vector<P> e2{{"X", "info"}, {"Y", "warning"}};
    std::vector<P> a2{{"Y", "warning"}, {"X", "info"}};
    check(compareWarningSets(e2, a2).pass, "compareWarningSets order-independent");
    // Empty == empty.
    check(compareWarningSets({}, {}).pass, "compareWarningSets empty");
  }

  // ---- compareWarningSets THIN_FEATURE_* filter (E18 / spec 2C acceptance test 6) ----
  {
    using P = std::pair<std::string, std::string>;
    const std::vector<P> expected{{"NO_LOAD", "info"}};
    // An unexpected thin-feature entry is dropped; the rest still has to match.
    auto dropped = compareWarningSets(
        expected, {{"NO_LOAD", "info"}, {"THIN_FEATURE_UNRESOLVED", "warning"}});
    check(dropped.pass && dropped.extra.empty(),
          "filter: unexpected THIN_FEATURE_UNRESOLVED is dropped", dropped.describe());
    auto droppedAll = compareWarningSets(
        expected, {{"THIN_FEATURE_LOST", "warning"}, {"NO_LOAD", "info"},
                   {"THIN_FEATURE_CHECK_SKIPPED", "info"}, {"THIN_FEATURE_LOST", "warning"}});
    check(droppedAll.pass, "filter: every unexpected THIN_FEATURE_* entry is dropped",
          droppedAll.describe());
    check(compareWarningSets({}, {{"THIN_FEATURE_LOST", "warning"}}).pass,
          "filter: thin extra against an empty expected set is dropped");
    // A non-thin extra still fails, with or without a thin extra beside it.
    auto other = compareWarningSets(
        expected, {{"NO_LOAD", "info"}, {"THIN_FEATURE_UNRESOLVED", "warning"},
                   {"MESH_PARITY", "warning"}});
    check(!other.pass && other.extra.size() == 1 && other.extra[0] == "MESH_PARITY/warning" &&
              other.missing.empty(),
          "filter: a non-thin extra still fails", other.describe());
    // A near-miss prefix is not filtered.
    auto prefix = compareWarningSets({}, {{"THIN_FEATURES_X", "warning"}, {"IHS_THIN_GRID", "warning"}});
    check(!prefix.pass && prefix.extra.size() == 2, "filter: only the THIN_FEATURE_ prefix is dropped",
          prefix.describe());
    // An expected thin code is still required, and compared like any other once expected.
    const std::vector<P> expectThin{{"NO_LOAD", "info"}, {"THIN_FEATURE_LOST", "warning"}};
    auto missing = compareWarningSets(expectThin, {{"NO_LOAD", "info"}});
    check(!missing.pass && missing.missing.size() == 1 &&
              missing.missing[0] == "THIN_FEATURE_LOST/warning",
          "filter: an expected thin code still reports missing", missing.describe());
    auto missingBesideOther = compareWarningSets(
        expectThin, {{"NO_LOAD", "info"}, {"THIN_FEATURE_UNRESOLVED", "warning"}});
    check(!missingBesideOther.pass && missingBesideOther.missing.size() == 1 &&
              missingBesideOther.extra.empty(),
          "filter: another thin code does not stand in for the expected one",
          missingBesideOther.describe());
    check(compareWarningSets(expectThin, {{"THIN_FEATURE_LOST", "warning"}, {"NO_LOAD", "info"}}).pass,
          "filter: an expected thin code that is present matches");
    auto wrongSeverity = compareWarningSets(expectThin, {{"NO_LOAD", "info"},
                                                         {"THIN_FEATURE_LOST", "critical"}});
    check(!wrongSeverity.pass && wrongSeverity.missing.size() == 1 && wrongSeverity.extra.size() == 1,
          "filter: an expected thin code at another severity is not dropped",
          wrongSeverity.describe());
    auto doubled = compareWarningSets(expectThin, {{"NO_LOAD", "info"},
                                                   {"THIN_FEATURE_LOST", "warning"},
                                                   {"THIN_FEATURE_LOST", "warning"}});
    check(!doubled.pass && doubled.extra.size() == 1, "filter: an expected thin code counts like any other",
          doubled.describe());
  }

  // ---- real discovery + load: a committed SYSTEM golden ----
  {
    auto ids = listSystemCaseIds();
    check(!ids.empty(), "listSystemCaseIds discovers cases");
    // The txv-noline case is a stable, committed fixture.
    bool haveTxv = false;
    for (const auto& id : ids)
      if (id == "cycle-single-r134a-txv-noline") haveTxv = true;
    check(haveTxv, "system case cycle-single-r134a-txv-noline discovered");
    auto expected = loadSystemExpected("cycle-single-r134a-txv-noline");
    check(expected.contains("result") && expected["result"].contains("loops"),
          "system expected has result.loops");
    // Its warningCodes block is present (empty for this case).
    check(expected.contains("warningCodes"), "system expected has warningCodes");
    auto caseInput = loadSystemCase("cycle-single-r134a-txv-noline");
    check(caseInput.contains("input"), "system case has input");

    // Every discovered case must have exactly one declared native owner. The loader throws on
    // missing/extra/malformed entries or missing expected results, so merely reaching these
    // assertions proves the manifest and fixture sets are equal.
    const auto ownership = loadSystemCaseOwnership();
    check(ownership.size() == ids.size(), "native ownership covers every system case");
    const auto cycleOwned = systemCaseIdsForGate("cycle::cycle_golden_test");
    check(!cycleOwned.empty(), "cycle golden gate owns at least one case");
    const auto plateOwned = systemCaseIdsForGate("plate::system");
    check(!plateOwned.empty(), "plate system gate owns at least one case");
    bool routedOwner = false;
    for (const SystemCaseOwnership& owned : ownership) {
      if (owned.caseId == "demo1-workshop-routed") {
        routedOwner = owned.nativeGate == "cryostudio::workshop_route_cycle" &&
                      owned.ledgerMode == "delegated";
      }
    }
    check(routedOwner, "workshop-routed golden has its specialized native owner");
  }

  // ---- real discovery + load: a native module reference fixture ----
  {
    auto ids = listModuleCaseIds("couple");
    check(!ids.empty(), "listModuleCaseIds(couple) discovers cases");
    auto mod = loadModuleCase("couple", ids.front());
    check(mod.contains("expected"), "module golden has expected block");
    // The couple fixtures carry a warningCodes list under expected.
    check(mod["expected"].contains("warningCodes"), "couple module golden has warningCodes");
  }
}

int main() {
  try {
    run();
  } catch (const std::exception& e) {
    fail("golden_support_test threw", e.what());
  }
  return exitCode();
}
