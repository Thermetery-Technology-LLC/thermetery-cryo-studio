// ============================================================================================
// plate_material.cpp — mirror of src/domain/plate/materialPresets.ts.
// ============================================================================================
#include "cryo/app/plate_material.hpp"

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
  // against src/domain/plate/plateMaterials.parity.json (app::plate_material manifest gate).
  // Custom stays density/cp-free (steady-only); kind MATCHING is name+k only (unchanged).
  switch (kind) {
    case PlateMaterialKind::Copper: return cryo::PlateMaterial{"Copper", 390, 8960.0, 385.0};
    case PlateMaterialKind::Aluminum:
      return cryo::PlateMaterial{"Aluminum 6061", 167, 2700.0, 896.0};
    case PlateMaterialKind::Custom: return cryo::PlateMaterial{"Custom", currentConductivity};
  }
  return cryo::PlateMaterial{"Custom", currentConductivity};
}

}  // namespace cryo::app
