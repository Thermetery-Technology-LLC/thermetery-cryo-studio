// Direct mirror gate for src/domain/plate/materialPresets.test.ts.
#include "cryo/app/plate_material.hpp"
#include "golden.hpp"

using cryo::app::PlateMaterialKind;
using cryo::app::plateMaterialForKind;
using cryo::app::plateMaterialKind;
using cryo::testing::check;
using cryo::testing::exitCode;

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

  return exitCode();
}
