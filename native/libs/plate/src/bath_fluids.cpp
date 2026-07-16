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
  const char* label;             // family-caveat vessel label (review physics#1)
  double filmBoilingSuperheatK;  // per-fluid nucleate-validity superheat, K (review physics#2)
};
// Keyed by BathSpec.fluid; kept in exact sync with the web BATH_FLUIDS record.
constexpr Entry kFluids[] = {
    // Nitrogen keeps "LN2 pot" so the pre-ε goldens' warning text stays byte-identical; superheat
    // 10 K = α-[F]-reviewed ΔT_CHF. Water 611.657 Pa = triple-point pressure (no sub-triple sliver,
    // parity#4); superheat 30 K = saturated-pool-boiling CHF at 1 atm (Nukiyama, Incropera §10.3).
    // Novec 25 K = wetting-dielectric nucleate/CHF band ΔT≈20-30 K (review physics#2).
    {"Nitrogen", BathFluidSource::CoolProp, 12520, "LN2 pot", 10},         // triple point 12.52 kPa
    {"Water", BathFluidSource::CoolProp, 611.657, "water bath", 30},        // triple point 0.611657 kPa
    {"Novec649", BathFluidSource::Table, 40530, "Novec 649 bath", 25},      // embedded band low 40.53 kPa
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

std::string bathFluidLabel(const std::string& fluid) {
  const Entry* e = find(fluid);
  return e == nullptr ? std::string("nucleate pool") : std::string(e->label);
}

double bathFilmBoilingSuperheatK(const std::string& fluid, double fallbackK) {
  const Entry* e = find(fluid);
  return e == nullptr ? fallbackK : e->filmBoilingSuperheatK;
}

}  // namespace cryo::plate
