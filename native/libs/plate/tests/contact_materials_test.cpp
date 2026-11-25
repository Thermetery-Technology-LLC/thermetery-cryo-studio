// ============================================================================================
// contact_materials_test.cpp — E5β contact-materials data gate (D-E5-3).
//
// Reads the native-owned manifest native/tests/fixtures/contactMaterials.json and compares the
// compiled contact_materials.cpp table field-for-field: ids, names, k values (EXACT double
// equality — the JSON and the C++ literals parse from the same decimal text) and the full
// provenance identity. An edit to any entry fails this gate until the manifest moves with it
// (the demos-payload defect-class guard). E17 W2 (2026-11-24, web freeze) copied the manifest
// from the frozen web file src/engine/plate/contactMaterials.parity.json, which this test no
// longer reads; the web keeps its copy.
//
// Also pins the D-E5-3 provenance discipline (no blank fields, valid confidence tier) and the
// analytic-slab unit contract: a 3 mm copper slab @ k=390 contributes exactly 3/390·1e3
// K·mm²/W (the same FP expression the web asserts).
//
// The manifest path arrives via the CRYO_CONTACT_MANIFEST env var (the CRYO_VALIDATION_DIR
// convention), set by the ctest registration in libs/plate/CMakeLists.txt.
// ============================================================================================
#include <cstdlib>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/contact_materials.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
using cryo::plate::ContactLayer;
using cryo::plate::ContactMaterial;
using cryo::plate::composeContactResistance;
using cryo::plate::contactLayerResistance;
using cryo::plate::contactMaterialById;
using cryo::plate::contactMaterials;
using cryo::plate::defaultIhs;

namespace {

bool nonBlank(const std::string& s) { return !s.empty() && s.find_first_not_of(" \t") != std::string::npos; }

// Mirror of the web gate's /^\d{4}-\d{2}-\d{2}$/ (Gate-β review data NOTE-2: the previous
// length-only check let a malformed 10-char date pass native while only the web caught it).
bool isIsoDate(const std::string& s) {
  if (s.size() != 10) return false;
  for (std::size_t i = 0; i < 10; ++i) {
    if (i == 4 || i == 7) {
      if (s[i] != '-') return false;
    } else if (s[i] < '0' || s[i] > '9') {
      return false;
    }
  }
  return true;
}

}  // namespace

int main() {
  const char* manifestPath = std::getenv("CRYO_CONTACT_MANIFEST");
  ct::check(manifestPath != nullptr && *manifestPath != '\0', "CRYO_CONTACT_MANIFEST env set");
  if (manifestPath == nullptr || *manifestPath == '\0') return 1;

  nlohmann::json manifest;
  try {
    manifest = ct::loadJsonFile(manifestPath);
  } catch (const std::exception& e) {
    ct::fail("manifest parses as JSON", e.what());
    return ct::exitCode();
  }

  const auto& table = contactMaterials();

  // ---- table shape: 6–10 entries (D-E5-3), unique ids, lookup works ----
  ct::check(table.size() >= 6 && table.size() <= 10, "table: 6–10 entries (D-E5-3)",
            "got " + std::to_string(table.size()));
  for (const ContactMaterial& m : table) {
    ct::check(contactMaterialById(m.id) == &m, "contactMaterialById(" + m.id + ") finds the entry");
  }
  ct::check(contactMaterialById("no-such-material") == nullptr,
            "contactMaterialById(unknown) == nullptr");

  // ---- cross-engine identity vs the shared manifest (index-matched, exact) ----
  const auto& entries = manifest.at("materials");
  ct::check(entries.size() == table.size(), "manifest entry count == compiled table size",
            std::to_string(entries.size()) + " vs " + std::to_string(table.size()));
  const size_t n = std::min(entries.size(), table.size());
  for (size_t i = 0; i < n; ++i) {
    const auto& e = entries[i];
    const ContactMaterial& m = table[i];
    const std::string where = "materials[" + std::to_string(i) + "] (" + m.id + ")";
    ct::check(e.at("id").get<std::string>() == m.id, where + ": id identity");
    ct::check(e.at("name").get<std::string>() == m.name, where + ": name identity");
    // EXACT double equality: JSON parse and the C++ literal come from the same decimal text.
    ct::check(e.at("kWmK").get<double>() == m.kWmK, where + ": kWmK exact identity");
    const auto& p = e.at("provenance");
    ct::check(p.at("sourceUrl").get<std::string>() == m.provenance.sourceUrl,
              where + ": provenance.sourceUrl identity");
    ct::check(p.at("datasheetTitle").get<std::string>() == m.provenance.datasheetTitle,
              where + ": provenance.datasheetTitle identity");
    ct::check(p.at("retrievedAt").get<std::string>() == m.provenance.retrievedAt,
              where + ": provenance.retrievedAt identity");
    ct::check(p.at("license").get<std::string>() == m.provenance.license,
              where + ": provenance.license identity");
    ct::check(p.at("confidence").get<std::string>() == m.provenance.confidence,
              where + ": provenance.confidence identity");
  }

  // ---- D-E5-3 provenance mandatory + honest confidence tier ----
  for (const ContactMaterial& m : table) {
    ct::check(nonBlank(m.name), m.id + ": name non-blank");
    ct::check(m.kWmK > 0, m.id + ": kWmK > 0");
    ct::check(m.provenance.sourceUrl.rfind("https://", 0) == 0, m.id + ": sourceUrl is https");
    ct::check(nonBlank(m.provenance.datasheetTitle), m.id + ": datasheetTitle non-blank");
    ct::check(isIsoDate(m.provenance.retrievedAt), m.id + ": retrievedAt ISO date (regex-equivalent)");
    ct::check(nonBlank(m.provenance.license), m.id + ": license non-blank");
    ct::check(m.provenance.confidence == "datasheet" || m.provenance.confidence == "derived" ||
                  m.provenance.confidence == "estimated",
              m.id + ": confidence tier valid");
  }

  // ---- defaultIhs identity vs the manifest ----
  {
    const auto& ihs = manifest.at("defaultIhs");
    const cryo::plate::IhsSpec d = defaultIhs();
    ct::check(ihs.at("thicknessMm").get<double>() == d.thicknessMm,
              "defaultIhs.thicknessMm identity");
    ct::check(ihs.at("kWmK").get<double>() == d.kWmK, "defaultIhs.kWmK identity");
  }

  // ---- analytic-slab unit contract (the web contactMaterials.test.ts twin assertions) ----
  {
    const double r = contactLayerResistance(ContactLayer{3, 390});
    ct::check(r == (3.0 / 390.0) * 1e3, "3 mm Cu @ 390 == 3/390*1e3 exactly (7.6923…)");
    const cryo::plate::IhsSpec d = defaultIhs();
    ct::check(contactLayerResistance(ContactLayer{d.thicknessMm, d.kWmK}) == (3.0 / 390.0) * 1e3,
              "defaultIhs IS the 3 mm Cu slab");
    const std::vector<ContactLayer> layers = {{0.1, 86}, {3, 390}, {0.05, 12.5}};
    const double perLayerSum = contactLayerResistance(layers[0]) +
                               contactLayerResistance(layers[1]) +
                               contactLayerResistance(layers[2]);
    ct::check(composeContactResistance(layers) == perLayerSum,
              "compose == Σ per-layer t/k·1e3 (order-preserving)");
    ct::check(composeContactResistance({}) == 0, "empty stack composes to 0");
  }

  // ---- contactStackBreakdown — the stack-calculator model (web twin assertions) ----
  {
    cryo::plate::ContactStackInputs full;
    full.tim1Id = "indium-solder";
    full.tim1BltMm = 0.1;
    full.ihsOn = true;
    full.ihsThicknessMm = 3;
    full.ihsKWmK = 390;
    full.tim2On = true;
    full.tim2Id = "tg-kryonaut";
    full.tim2BltMm = 0.05;

    const auto b = cryo::plate::contactStackBreakdown(full);
    ct::check(b.has_value(), "breakdown: full stack resolves");
    if (b.has_value()) {
      ct::check(b->rows.size() == 3, "breakdown: 3 rows for TIM1+IHS+TIM2");
      ct::check(b->rows[0].label == "TIM1 — Indium solder-TIM (reference)",
                "breakdown: TIM1 label byte-pinned");
      ct::check(b->rows[1].label == "IHS slab", "breakdown: IHS label byte-pinned");
      ct::check(b->rows[2].label == "TIM2 — Thermal Grizzly Kryonaut (paste)",
                "breakdown: TIM2 label byte-pinned");
      ct::check(b->rows[0].rKmm2W == (0.1 / 86) * 1e3, "breakdown: TIM1 term exact");
      ct::check(b->rows[1].rKmm2W == (3.0 / 390) * 1e3, "breakdown: IHS term exact");
      ct::check(b->rows[2].rKmm2W == (0.05 / 12.5) * 1e3, "breakdown: TIM2 term exact");
      ct::check(b->totalKmm2W ==
                    composeContactResistance({{0.1, 86}, {3, 390}, {0.05, 12.5}}),
                "breakdown: total == composeContactResistance over the same layers");
    }

    cryo::plate::ContactStackInputs solo = full;
    solo.ihsOn = false;
    solo.tim2On = false;
    const auto s = cryo::plate::contactStackBreakdown(solo);
    ct::check(s.has_value() && s->rows.size() == 1 && s->totalKmm2W == s->rows[0].rKmm2W,
              "breakdown: IHS/TIM2 off => single TIM1 row, total == its term");

    cryo::plate::ContactStackInputs bad1 = full;
    bad1.tim1Id = "no-such-material";
    ct::check(!cryo::plate::contactStackBreakdown(bad1).has_value(),
              "breakdown: unknown TIM1 id => nullopt");
    cryo::plate::ContactStackInputs bad2 = full;
    bad2.tim2Id = "no-such-material";
    ct::check(!cryo::plate::contactStackBreakdown(bad2).has_value(),
              "breakdown: unknown TIM2 id => nullopt");
    bad2.tim2On = false;
    ct::check(cryo::plate::contactStackBreakdown(bad2).has_value(),
              "breakdown: stale tim2Id irrelevant while TIM2 is off");
  }

  return ct::exitCode();
}
