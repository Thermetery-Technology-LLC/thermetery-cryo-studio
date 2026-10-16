// ============================================================================================
// body_material_test.cpp (labels cpu;app) — E13/P2 (D-E13-18) per-body material catalog.
//   - the five labels (byte-verbatim, non-ASCII as explicit UTF-8);
//   - classification: absent ⇒ Inherit, case-insensitive "silicon" AND k == 150 ⇒ Silicon, an
//     edited k ⇒ Custom, and the plate catalog's own Copper/Aluminum rule delegated unchanged;
//   - every kind round-trips (kind → material → kind);
//   - the SILICON BYTES: bodyMaterialForKind(Silicon, _) serialized through the shared
//     PlateMaterial adapter equals the material object the committed P1 fixture
//     (plate-e13-two-dies-p1.design.json) carries — so picking "Silicon" in the editor
//     re-serializes that fixture unchanged. The fixture is READ, not retyped.
// ============================================================================================
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "cryo/app/body_material.hpp"
#include "cryo/app/plate_material.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"
#include "json_adapters.hpp"  // the SHARED PlateMaterial writer (libs/core/src, via the app include path)

using cryo::app::BodyMaterialKind;
using cryo::app::bodyMaterialForKind;
using cryo::app::bodyMaterialKind;
using cryo::app::bodyMaterialLabel;
using cryo::app::iequals;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

std::optional<cryo::PlateMaterial> mat(std::string name, double k) {
  return cryo::PlateMaterial{std::move(name), k};
}

}  // namespace

int main() {
  // ============================================================================
  // iequals — ASCII-only folding, length-first
  // ============================================================================
  check(iequals("silicon", "Silicon") && iequals("SILICON", "silicon") &&
            !iequals("silicon", "silicone") && !iequals("silicon", "silicoN "),
        "iequals: ASCII case folding, exact length");

  // ============================================================================
  // Labels (byte-verbatim; U+2014 em dash, U+00B7 middle dot, U+2026 ellipsis)
  // ============================================================================
  check(std::string(bodyMaterialLabel(BodyMaterialKind::Inherit)) == "Inherit plate material",
        "label: Inherit");
  check(std::string(bodyMaterialLabel(BodyMaterialKind::Copper)) ==
            "Copper \xE2\x80\x94 k = 390 W/(m\xC2\xB7K)",
        "label: Copper");
  check(std::string(bodyMaterialLabel(BodyMaterialKind::Aluminum)) ==
            "Aluminum 6061 \xE2\x80\x94 k = 167 W/(m\xC2\xB7K)",
        "label: Aluminum 6061");
  check(std::string(bodyMaterialLabel(BodyMaterialKind::Silicon)) ==
            "Silicon \xE2\x80\x94 k = 150 W/(m\xC2\xB7K)",
        "label: Silicon");
  check(std::string(bodyMaterialLabel(BodyMaterialKind::Custom)) == "Custom\xE2\x80\xA6",
        "label: Custom…");

  // ============================================================================
  // bodyMaterialKind
  // ============================================================================
  check(bodyMaterialKind(std::nullopt) == BodyMaterialKind::Inherit,
        "kind: absent material ⇒ Inherit");
  check(bodyMaterialKind(mat("silicon", 150)) == BodyMaterialKind::Silicon,
        "kind: {\"silicon\",150} ⇒ Silicon");
  check(bodyMaterialKind(mat("Silicon", 150)) == BodyMaterialKind::Silicon,
        "kind: name match is case-INSENSITIVE");
  check(bodyMaterialKind(mat("silicon", 148)) == BodyMaterialKind::Custom,
        "kind: an edited k is deliberately Custom");
  check(bodyMaterialKind(mat("Copper", 390)) == BodyMaterialKind::Copper &&
            bodyMaterialKind(mat("Aluminum 6061", 167)) == BodyMaterialKind::Aluminum,
        "kind: the plate catalog's Copper/Aluminum rule is delegated unchanged");
  check(bodyMaterialKind(mat("copper", 390)) == BodyMaterialKind::Custom,
        "kind: plateMaterialKind stays case-SENSITIVE (only Silicon folds)");
  check(bodyMaterialKind(mat("Inconel", 11.4)) == BodyMaterialKind::Custom,
        "kind: an unknown material is Custom");

  // ============================================================================
  // bodyMaterialForKind + round trip
  // ============================================================================
  check(!bodyMaterialForKind(BodyMaterialKind::Inherit, 150).has_value(),
        "forKind: Inherit ⇒ absent material");
  {
    const std::optional<cryo::PlateMaterial> si =
        bodyMaterialForKind(BodyMaterialKind::Silicon, 999);
    check(si.has_value() && si->name == "silicon" && si->k == 150.0 &&
              !si->density.has_value() && !si->cp.has_value(),
          "forKind: Silicon ⇒ {\"silicon\",150}, no density/cp (the fixture shape)");
  }
  {
    const std::optional<cryo::PlateMaterial> cu =
        bodyMaterialForKind(BodyMaterialKind::Copper, 999);
    const cryo::PlateMaterial plateCu =
        cryo::app::plateMaterialForKind(cryo::app::PlateMaterialKind::Copper, 999);
    check(cu.has_value() && cu->name == plateCu.name && cu->k == plateCu.k &&
              cu->density == plateCu.density && cu->cp == plateCu.cp,
          "forKind: Copper is plateMaterialForKind verbatim (the catalogs cannot drift)");
  }
  {
    const std::optional<cryo::PlateMaterial> custom =
        bodyMaterialForKind(BodyMaterialKind::Custom, 11.4);
    check(custom.has_value() && custom->name == "Custom" && custom->k == 11.4,
          "forKind: Custom carries the current k");
  }
  for (const BodyMaterialKind kind :
       {BodyMaterialKind::Inherit, BodyMaterialKind::Copper, BodyMaterialKind::Aluminum,
        BodyMaterialKind::Silicon, BodyMaterialKind::Custom}) {
    check(bodyMaterialKind(bodyMaterialForKind(kind, 11.4)) == kind,
          "round trip: kind → material → kind");
  }

  // ============================================================================
  // The silicon BYTES vs the committed P1 fixture (D-E13-18). Read, never retyped.
  // ============================================================================
  {
    const nlohmann::json silicon = *bodyMaterialForKind(BodyMaterialKind::Silicon, 0);
    // The two facts that matter, pinned as text: the value bytes and the ABSENT density/cp keys.
    // (`nlohmann::json` is the key-SORTED alias, so this dump reads k first; the design-file
    // writer's ordered_json is what puts "name" first in the fixture — compared object-wise
    // below, which is the byte-equality the catalog actually owes the fixture.)
    check(silicon.dump() == "{\"k\":150.0,\"name\":\"silicon\"}",
          "silicon serializes to k 150.0 + name \"silicon\" and NOTHING else (no density/cp)");

    const char* env = std::getenv("CRYO_NATIVE_FIXTURES_DIR");
    const std::string root = (env != nullptr && env[0] != '\0')
                                 ? std::string(env)
                                 : std::string(CRYO_NATIVE_FIXTURES_DIR_DEFAULT);
    const std::string path = root + "/plate-e13-two-dies-p1.design.json";
    std::ifstream in(path);
    check(in.good(), "P1 fixture is readable (CRYO_NATIVE_FIXTURES_DIR)");
    if (in.good()) {
      nlohmann::json doc;
      in >> doc;
      const nlohmann::json& bodies = doc.at("plate").at("sourceBodies");
      check(bodies.size() == 2, "P1 fixture carries two dies");
      for (const nlohmann::json& body : bodies) {
        check(body.at("material") == silicon,
              "P1 fixture die material == bodyMaterialForKind(Silicon)");
      }
    }
  }

  return exitCode();
}
