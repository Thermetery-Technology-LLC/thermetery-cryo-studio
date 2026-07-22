// Direct mirror gate for src/domain/plate/materialPresets.test.ts, plus (E9/α, D-E9-6) the
// plate-material data-parity gate against the SHARED provenance manifest
// src/domain/plate/plateMaterials.parity.json (the contactMaterials.parity.json pattern:
// the web test deep-equals the compiled presets, this test compares plate_material.cpp
// field-for-field via the CRYO_PLATE_MATERIALS_MANIFEST env path — a one-sided edit to any
// name/k/density/cp/provenance field fails one side's gate until manifest AND twin move
// together). Numbers compare with EXACT double equality: JSON parse and the C++ literals
// come from the same decimal text.
#include <cstdlib>
#include <string>

#include <nlohmann/json.hpp>

#include "cryo/app/plate_material.hpp"
#include "golden.hpp"

using cryo::app::PlateMaterialKind;
using cryo::app::plateMaterialForKind;
using cryo::app::plateMaterialKind;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

bool nonBlank(const std::string& s) {
  return !s.empty() && s.find_first_not_of(" \t") != std::string::npos;
}

// Mirror of the web gate's /^\d{4}-\d{2}-\d{2}$/ (the contact_materials_test twin helper).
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
  check(plateMaterialKind({"Copper", 390}) == PlateMaterialKind::Copper,
        "Copper name and conductivity identify the preset");
  check(plateMaterialKind({"Aluminum 6061", 167}) == PlateMaterialKind::Aluminum,
        "Aluminum name and conductivity identify the preset");
  check(plateMaterialKind({"Copper", 391}) == PlateMaterialKind::Custom,
        "edited preset conductivity is custom");
  check(plateMaterialKind({"Custom", 390}) == PlateMaterialKind::Custom,
        "matching conductivity without the preset name is custom");

  const cryo::PlateMaterial copper = plateMaterialForKind(PlateMaterialKind::Copper, 12);
  check(copper.name == "Copper" && copper.k == 390, "Copper preset values");
  const cryo::PlateMaterial aluminum = plateMaterialForKind(PlateMaterialKind::Aluminum, 12);
  check(aluminum.name == "Aluminum 6061" && aluminum.k == 167,
        "Aluminum preset values");
  const cryo::PlateMaterial custom = plateMaterialForKind(PlateMaterialKind::Custom, 222.5);
  check(custom.name == "Custom" && custom.k == 222.5,
        "switching to custom preserves conductivity");

  // ---- E9/α (D-E9-6): preset density/cp + kind matching stays name+k only ----
  check(copper.density.has_value() && *copper.density == 8960.0 &&
            copper.cp.has_value() && *copper.cp == 385.0,
        "Copper preset carries 300 K density/cp (8960 / 385)");
  check(aluminum.density.has_value() && *aluminum.density == 2700.0 &&
            aluminum.cp.has_value() && *aluminum.cp == 896.0,
        "Aluminum preset carries 300 K density/cp (2700 / 896)");
  check(!custom.density.has_value() && !custom.cp.has_value(),
        "Custom carries NO density/cp (steady-only until the user provides them)");
  check(plateMaterialKind({"Copper", 390}) == PlateMaterialKind::Copper,
        "a density/cp-free legacy material still identifies the preset (matching is name+k)");

  // ---- E9/α (D-E9-6): cross-engine identity vs the shared provenance manifest ----
  const char* manifestPath = std::getenv("CRYO_PLATE_MATERIALS_MANIFEST");
  check(manifestPath != nullptr && *manifestPath != '\0',
        "CRYO_PLATE_MATERIALS_MANIFEST env set");
  if (manifestPath != nullptr && *manifestPath != '\0') {
    nlohmann::json manifest;
    try {
      manifest = cryo::testing::loadJsonFile(manifestPath);
    } catch (const std::exception& e) {
      cryo::testing::fail("plate-materials manifest parses as JSON", e.what());
      return exitCode();
    }

    const auto& entries = manifest.at("materials");
    check(entries.size() == 2, "manifest entry count == 2 (copper, aluminum)",
          std::to_string(entries.size()));
    for (const auto& e : entries) {
      const std::string kind = e.at("kind").get<std::string>();
      const std::string where = "manifest[" + kind + "]";
      const cryo::PlateMaterial m =
          kind == "copper"     ? copper
          : kind == "aluminum" ? aluminum
                               : cryo::PlateMaterial{};
      check(kind == "copper" || kind == "aluminum", where + ": known preset kind");
      check(e.at("name").get<std::string>() == m.name, where + ": name identity");
      // EXACT double equality: JSON parse and the C++ literal come from the same decimal text.
      check(e.at("kWmK").get<double>() == m.k, where + ": kWmK exact identity");
      check(m.density.has_value() &&
                e.at("densityKgM3").get<double>() == *m.density,
            where + ": densityKgM3 exact identity");
      check(m.cp.has_value() && e.at("cpJPerKgK").get<double>() == *m.cp,
            where + ": cpJPerKgK exact identity");

      // Provenance mandatory + honest tier (the D-E5-3 discipline applied to D-E9-6).
      const auto& p = e.at("provenance");
      check(p.at("sourceUrl").get<std::string>().rfind("https://", 0) == 0,
            where + ": sourceUrl is https");
      check(nonBlank(p.at("datasheetTitle").get<std::string>()),
            where + ": datasheetTitle non-blank");
      check(isIsoDate(p.at("retrievedAt").get<std::string>()), where + ": retrievedAt ISO date");
      check(nonBlank(p.at("license").get<std::string>()), where + ": license non-blank");
      const std::string conf = p.at("confidence").get<std::string>();
      check(conf == "datasheet" || conf == "derived" || conf == "estimated",
            where + ": confidence tier valid");
    }

    // The 300 K-constant cp caveat (design risk #1) must stay recorded IN the manifest.
    const std::string comment = manifest.at("_comment").get<std::string>();
    check(comment.find("300 K") != std::string::npos &&
              comment.find("cp(T)") != std::string::npos,
          "manifest _comment records the 300 K-constant cp caveat + cp(T) follow-up");
  }

  return exitCode();
}
