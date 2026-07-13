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
  switch (kind) {
    case PlateMaterialKind::Copper: return cryo::PlateMaterial{"Copper", 390};
    case PlateMaterialKind::Aluminum: return cryo::PlateMaterial{"Aluminum 6061", 167};
    case PlateMaterialKind::Custom: return cryo::PlateMaterial{"Custom", currentConductivity};
  }
  return cryo::PlateMaterial{"Custom", currentConductivity};
}

}  // namespace cryo::app
