// ============================================================================================
// plate_material.cpp — mirror of src/domain/plate/materialPresets.ts.
// ============================================================================================
#include "cryo/app/plate_material.hpp"

#include <cmath>

namespace cryo::app {

PlateMaterialKind plateMaterialKind(const cryo::PlateMaterial& material) {
  if (material.name == "Copper" && material.k == 390) return PlateMaterialKind::Copper;
  if (material.name == "Aluminum 6061" && material.k == 167) {
    return PlateMaterialKind::Aluminum;
  }
  return PlateMaterialKind::Custom;
}

cryo::PlateMaterial plateMaterialForKind(PlateMaterialKind kind, double currentConductivity) {
  // E9/α (D-E9-6): preset picks carry 300 K density (kg/m³) / cp (J/(kg·K)) — values gated
  // against native/tests/fixtures/plateMaterials.json (app::plate_material manifest gate; a
  // native-owned copy, since 2026-11-24 no longer shared with the web).
  // Custom stays density/cp-free (steady-only); kind MATCHING is name+k only (unchanged).
  switch (kind) {
    case PlateMaterialKind::Copper: return cryo::PlateMaterial{"Copper", 390, 8960.0, 385.0};
    case PlateMaterialKind::Aluminum:
      return cryo::PlateMaterial{"Aluminum 6061", 167, 2700.0, 896.0};
    case PlateMaterialKind::Custom: return cryo::PlateMaterial{"Custom", currentConductivity};
  }
  return cryo::PlateMaterial{"Custom", currentConductivity};
}

cryo::PlateMaterial materialWithPresetThermalMass(cryo::PlateMaterial material) {
  // Only a material that carries NEITHER field is an unresolved catalog reference; one set field
  // is a deliberate user value (see the header).
  if (material.density.has_value() || material.cp.has_value()) return material;
  const PlateMaterialKind kind = plateMaterialKind(material);
  if (kind == PlateMaterialKind::Custom) return material;
  // ONLY density/cp are copied out of the preset record — `material`'s own name/k are returned
  // untouched (a preset kind ignores the conductivity argument anyway).
  const cryo::PlateMaterial preset = plateMaterialForKind(kind, material.k);
  material.density = preset.density;
  material.cp = preset.cp;
  return material;
}

bool materialTransientCapable(const cryo::PlateMaterial& material) {
  const cryo::PlateMaterial resolved = materialWithPresetThermalMass(material);
  return resolved.density.has_value() && std::isfinite(*resolved.density) &&
         *resolved.density > 0 && resolved.cp.has_value() && std::isfinite(*resolved.cp) &&
         *resolved.cp > 0;
}

}  // namespace cryo::app
