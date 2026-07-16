// ============================================================================================
// bath_fluids.cpp — E7ε nucleatePool fluid registry twin. Byte-mirror of the BATH_FLUIDS table in
// src/engine/plate/bath/fluids.ts (source tags + per-fluid floors + verdict arithmetic). See the
// web module's header comment for the ε.0 CoolProp 6.6.0 audit verdicts (Nitrogen/Water full;
// Novec649 EOS-only via an embedded table; FC-72 absent → descoped).
// ============================================================================================
#include "bath_fluids.hpp"

namespace cryo::plate {

namespace {
struct Entry {
  const char* name;
  BathFluidSource source;
  double floorPa;
};
// Keyed by BathSpec.fluid; kept in exact sync with the web BATH_FLUIDS record.
constexpr Entry kFluids[] = {
    {"Nitrogen", BathFluidSource::CoolProp, 12520},  // triple point 12.52 kPa
    {"Water", BathFluidSource::CoolProp, 611},        // triple point 0.611 kPa
    {"Novec649", BathFluidSource::Table, 40530},      // embedded band low 40.53 kPa
};

const Entry* find(const std::string& fluid) {
  for (const Entry& e : kFluids)
    if (fluid == e.name) return &e;
  return nullptr;
}
}  // namespace

bool bathFluidEntry(const std::string& fluid, BathFluidSource& source, double& floorPa) {
  const Entry* e = find(fluid);
  if (e == nullptr) return false;
  source = e->source;
  floorPa = e->floorPa;
  return true;
}

bool bathFluidUsesTable(const std::string& fluid) {
  const Entry* e = find(fluid);
  return e != nullptr && e->source == BathFluidSource::Table;
}

BathFloorVerdict bathPressureFloorVerdict(const std::string& fluid, double pressurePa) {
  const Entry* e = find(fluid);
  if (e == nullptr) return BathFloorVerdict::Ok;
  if (pressurePa < e->floorPa) return BathFloorVerdict::Below;
  if (pressurePa < e->floorPa * BATH_NEAR_FLOOR_RATIO) return BathFloorVerdict::Near;
  return BathFloorVerdict::Ok;
}

double bathFluidFloorPa(const std::string& fluid) {
  const Entry* e = find(fluid);
  return e == nullptr ? 0.0 : e->floorPa;
}

}  // namespace cryo::plate
