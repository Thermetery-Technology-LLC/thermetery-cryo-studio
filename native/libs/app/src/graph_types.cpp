// graph_types.cpp — tables + tag helpers for the [F] contract header (graphTypes.ts mirror).
// Values verbatim from src/store/graphTypes.ts; do not "improve" defaults here.
#include "cryo/app/graph_types.hpp"

namespace cryo::app {

std::optional<PartKind> partKindFromString(const std::string& s) {
  for (PartKind k : PART_KINDS) {
    if (s == toString(k)) return k;
  }
  return std::nullopt;
}

std::optional<CondenserMedium> condenserMediumFromString(const std::string& s) {
  if (s == "air") return CondenserMedium::Air;
  if (s == "water") return CondenserMedium::Water;
  return std::nullopt;
}

PartKind kindOf(const PartData& data) {
  // variant alternative order == PART_KINDS order == enum order (contract).
  return static_cast<PartKind>(data.index());
}

const PartPorts& partPorts(PartKind kind) {
  static const PartPorts twoPort{{"in"}, {"out"}};
  static const PartPorts cascade{{"hot-in", "cold-in"}, {"hot-out", "cold-out"}};
  return kind == PartKind::Cascadehx ? cascade : twoPort;
}

PartData defaultPartData(PartKind kind) {
  switch (kind) {
    case PartKind::Compressor:
      return CompressorData{
          "R290",
          12e-6,       // 12 cm³/rev
          2900.0 / 60.0,
          0.88,
          0.02,
          0.65,
          0.1,
          std::nullopt,  // refrigerantCharge (E4/P3): absent = no commanded charge
      };
    case PartKind::Condenser:
      return CondenserData{120, 298.15, 500, 3, CondenserMedium::Air, 0};
    case PartKind::Evaporator:
      return EvaporatorData{150, 285.15, 300};
    case PartKind::Coldplate:
      return ColdPlateData{400, true, 0};
    case PartKind::Txv:
      return TxvData{7};
    case PartKind::Captube:
      return CapTubeData{1.3e-3, 2.5, std::nullopt};  // lengthHX absent ⇒ adiabatic tube
    case PartKind::Cascadehx:
      return CascadeHxData{80};
  }
  return CompressorData{};
}

}  // namespace cryo::app
