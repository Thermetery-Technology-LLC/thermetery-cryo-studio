// ============================================================================================
// design_roundtrip_test.cpp (N1.1, label cpu). Exercises the document-preserving design-file
// model (design_file.hpp):
//   - every committed validation/designs/*.json opens, saves, and is byte-idempotent
//     (open(save())->save() reproduces the same text);
//   - versions 1..5 accepted, version 6 rejected;
//   - unknown node kind rejects the whole file, naming the node;
//   - the "Infinity" mediumFlowCapacity rule revives to +inf and re-encodes to "Infinity";
//   - the cleanLineSegments drop-segments case (>0.1% aggregate mismatch) keeps lumped scalars;
//   - untouched sections (workshop, extra keys) survive a load-patch-save byte-for-byte.
// ============================================================================================
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

#include "design_file.hpp"
#include "golden.hpp"

namespace fs = std::filesystem;
using namespace cryo;
using namespace cryo::testing;

static std::string readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

static void run() {
  // ---- every committed design fixture: open, save, byte-idempotent ----
  const fs::path designsDir = validationRoot() / "designs";
  check(fs::exists(designsDir) && fs::is_directory(designsDir),
        "validation/designs exists", designsDir.string());
  size_t fixtureCount = 0;
  if (fs::exists(designsDir)) {
    for (const auto& entry : fs::directory_iterator(designsDir)) {
      if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
      ++fixtureCount;
      const std::string name = entry.path().filename().string();
      const std::string text = readFile(entry.path());

      DesignFile df;
      auto r = df.open(text);
      check(r.ok, "fixture opens: " + name, r.error);
      if (!r.ok) continue;

      const std::string saved = df.save();
      // Idempotency: reopening the saved text and saving again reproduces it byte-for-byte.
      DesignFile df2;
      auto r2 = df2.open(saved);
      check(r2.ok, "fixture re-opens after save: " + name, r2.error);
      if (r2.ok) {
        check(df2.save() == saved, "fixture save is byte-idempotent: " + name);
      }
      // The writer always stamps version 5 (E4/P1: floodLevel + meshImport + floodedPool).
      check(df2.version() == 5, "saved fixture is v5: " + name);
    }
  }
  check(fixtureCount >= 3, "at least 3 committed design fixtures",
        std::to_string(fixtureCount) + " found");

  // ---- versions 1..5 accepted, 6 rejected ----
  {
    auto make = [](int ver) {
      std::ostringstream os;
      os << R"({"version":)" << ver
         << R"(,"app":"cryo-studio","nodes":[],"edges":[]})";
      return os.str();
    };
    for (int v = 1; v <= 5; ++v) {
      DesignFile df;
      auto r = df.open(make(v));
      check(r.ok, "version " + std::to_string(v) + " accepted", r.error);
    }
    DesignFile df6;
    auto r6 = df6.open(make(6));
    check(!r6.ok, "version 6 rejected");
    DesignFile fractional;
    auto r59 = fractional.open(
        R"({"version":5.9,"app":"cryo-studio","nodes":[],"edges":[]})");
    check(r59.ok && fractional.version() == 5, "fractional version 5.9 truncates to v5",
          r59.error);
    DesignFile huge;
    auto rHuge = huge.open(
        R"({"version":4294967297,"app":"cryo-studio","nodes":[],"edges":[]})");
    check(!rHuge.ok, "oversized integer version rejected before int narrowing");
    // A file with no version field is treated as legacy v1 and accepted.
    DesignFile dfNo;
    auto rNo = dfNo.open(R"({"app":"cryobench","nodes":[],"edges":[]})");
    check(rNo.ok, "missing version accepted as legacy (cryobench app tag)", rNo.error);
  }

  // ---- unknown node kind rejects the whole file, naming the node ----
  {
    const std::string bad =
        R"({"version":4,"app":"cryo-studio","nodes":[{"id":"n-7","data":{"kind":"reactor"}}],"edges":[]})";
    DesignFile df;
    auto r = df.open(bad);
    check(!r.ok, "unknown node kind rejects file");
    check(r.error.find("n-7") != std::string::npos, "rejection names the node", r.error);
    check(r.error.find("reactor") != std::string::npos, "rejection names the bad kind", r.error);
  }

  // ---- Infinity rule: "Infinity" -> +inf -> "Infinity" ----
  {
    const std::string withInf =
        R"({"version":4,"app":"cryo-studio","nodes":[{"id":"cond-1","position":{"x":0,"y":0},)"
        R"("data":{"kind":"condenser","UA":250,"mediumInletT":305,"mediumFlowCapacity":"Infinity","subcooling":3,"medium":"air","airflow":0}}],"edges":[]})";
    DesignFile df;
    auto r = df.open(withInf);
    check(r.ok, "Infinity fixture opens", r.error);
    // The in-memory document holds a real +inf under mediumFlowCapacity.
    const auto& doc = df.document();
    const auto& node = doc["nodes"][0]["data"];
    check(node.contains("mediumFlowCapacity") && node["mediumFlowCapacity"].is_number() &&
              std::isinf(node["mediumFlowCapacity"].get<double>()),
          "mediumFlowCapacity revived to +inf");
    // Save re-encodes it as the STRING "Infinity" (and no other numeric key is stringified).
    const std::string saved = df.save();
    check(saved.find(R"("mediumFlowCapacity": "Infinity")") != std::string::npos,
          "mediumFlowCapacity saved as \"Infinity\" string", saved);
    check(saved.find(R"("UA": 250)") != std::string::npos, "UA stays numeric (not stringified)");
    // A finite capacity round-trips as a number, never as the string.
    const std::string finite =
        R"({"version":4,"app":"cryo-studio","nodes":[{"id":"c","position":{"x":0,"y":0},)"
        R"("data":{"kind":"condenser","UA":120,"mediumInletT":298,"mediumFlowCapacity":500,"subcooling":3,"medium":"air","airflow":0}}],"edges":[]})";
    DesignFile dff;
    check(dff.open(finite).ok, "finite-capacity fixture opens");
    check(dff.save().find(R"("Infinity")") == std::string::npos,
          "finite capacity never becomes \"Infinity\"");
  }

  // ---- cleanLineSegments drop-segments case: aggregate length mismatch > 0.1% ----
  {
    // Lumped length 6 m, but segments sum to 5 m (16.7% off) -> segments dropped, scalars kept.
    nlohmann::json line = {
        {"length", 6.0},
        {"innerDiameter", 0.01},
        {"bendCount", 2.0},
        {"segments",
         nlohmann::json::array(
             {{{"length", 2.5}, {"innerDiameter", 0.01}, {"bendCount", 1.0}},
              {{"length", 2.5}, {"innerDiameter", 0.01}, {"bendCount", 1.0}}})}};
    auto cleaned = cleanLineSpec(line);
    check(cleaned.has_value(), "cleanLineSpec keeps the line");
    check(cleaned && !cleaned->segments.has_value(),
          "drop-segments: segments dropped on >0.1% length mismatch, lumped scalars kept");

    // A consistent 2-segment line (sums to the lumped scalars) keeps its segments.
    nlohmann::json good = {
        {"length", 5.0},
        {"innerDiameter", 0.01},
        {"bendCount", 2.0},
        {"segments",
         nlohmann::json::array(
             {{{"length", 2.5}, {"innerDiameter", 0.01}, {"bendCount", 1.0}},
              {{"length", 2.5}, {"innerDiameter", 0.01}, {"bendCount", 1.0}}})}};
    auto goodClean = cleanLineSpec(good);
    check(goodClean && goodClean->segments.has_value() && goodClean->segments->size() == 2,
          "consistent segments retained");

    // A malformed line (length <= 0) drops the whole spec.
    nlohmann::json badLine = {{"length", 0.0}, {"innerDiameter", 0.01}, {"bendCount", 0.0}};
    check(!cleanLineSpec(badLine).has_value(), "malformed line (length 0) drops whole spec");
  }

  // ---- untouched sections preserved through a load-patch-save of an unrelated field ----
  {
    // A file with a workshop section the native app does not model, plus an extra unknown
    // top-level key. Patch only the ambient.T, save, and confirm the workshop + extra key are
    // byte-identical to a from-scratch dump of the same untouched subtrees.
    const std::string src =
        R"({"version":3,"app":"cryo-studio","nodes":[],"edges":[],)"
        R"("ambient":{"T":298.15,"relHumidity":0.45},)"
        R"("workshop":{"transforms":{"a":[1,2,3]},"routes":["r1","r2"]},)"
        R"("customKey":{"nested":true,"n":7})"
        R"(})";
    DesignFile df;
    auto r = df.open(src);
    check(r.ok, "workshop+extra fixture opens", r.error);
    // Patch an unrelated field directly on the document.
    df.mutableDocument()["ambient"]["T"] = 300.0;
    const std::string saved = df.save();
    // Re-parse the saved output; the untouched subtrees must be intact and unchanged.
    auto reparsed = nlohmann::json::parse(saved);
    check(reparsed["workshop"]["transforms"]["a"] == nlohmann::json::array({1, 2, 3}),
          "workshop.transforms preserved");
    check(reparsed["workshop"]["routes"] == nlohmann::json::array({"r1", "r2"}),
          "workshop.routes preserved");
    check(reparsed["customKey"]["nested"] == true && reparsed["customKey"]["n"] == 7,
          "unknown top-level key preserved");
    check(reparsed["ambient"]["T"] == 300.0, "patched field applied");
    check(reparsed["version"] == 5, "save stamps v5");
    // And the save is still byte-idempotent after the patch.
    DesignFile df2;
    check(df2.open(saved).ok, "patched file re-opens");
    check(df2.save() == saved, "patched file save is byte-idempotent");
  }
}

int main() {
  try {
    run();
  } catch (const std::exception& e) {
    fail("design_roundtrip_test threw", e.what());
  }
  return exitCode();
}
