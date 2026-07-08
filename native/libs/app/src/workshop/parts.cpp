// ============================================================================================
// workshop/parts.cpp — PORT_ANCHORS + PART_VISUALS footprint data, VERBATIM from
// src/ui/workshop/parts/ports.ts:37-88 and registry.ts:59-95 (N8.0 [F] — shipped with the
// contracts because tubes/collision's partObstacles links partFootprint, removing a
// cross-lane dependency from Wave 1; the values are contract-grade data like the gauge
// table). Function-local static tables per the partPorts precedent.
// ============================================================================================
#include "cryo/app/workshop/parts.hpp"

namespace cryo::app::workshop {

namespace {

const Vec3 kXPos{1, 0, 0};
const Vec3 kXNeg{-1, 0, 0};

PortAnchor anchor(const char* id, double x, double y, double z, const Vec3& dir) {
  return PortAnchor{id, Vec3(x, y, z), dir};
}

}  // namespace

const std::vector<PortAnchor>& portAnchors(PartKind kind) {
  // ports.ts PORT_ANCHORS, values verbatim (part-local, m).
  static const std::vector<PortAnchor> kCompressor = {
      anchor("in", -0.09, 0.06, 0, kXNeg),
      anchor("out", 0.09, 0.15, 0, kXPos),
  };
  static const std::vector<PortAnchor> kCondenser = {
      anchor("in", -0.14, 0.07, 0, kXNeg),
      anchor("out", 0.14, -0.07, 0, kXPos),
  };
  static const std::vector<PortAnchor> kEvaporator = {
      anchor("in", -0.12, 0, 0, kXNeg),
      anchor("out", 0.12, 0, 0, kXPos),
  };
  static const std::vector<PortAnchor> kColdplate = {
      anchor("in", -0.08, 0.01, 0, kXNeg),
      anchor("out", 0.08, 0.01, 0, kXPos),
  };
  static const std::vector<PortAnchor> kTxv = {
      anchor("in", -0.025, 0, 0, kXNeg),
      anchor("out", 0.025, 0, 0, kXPos),
  };
  static const std::vector<PortAnchor> kCaptube = {
      anchor("in", -0.03, -0.02, 0, kXNeg),
      anchor("out", 0.03, -0.02, 0, kXPos),
  };
  static const std::vector<PortAnchor> kCascadehx = {
      anchor("hot-in", -0.08, -0.05, 0, kXNeg),
      anchor("hot-out", 0.08, -0.05, 0, kXPos),
      anchor("cold-in", -0.08, 0.05, 0, kXNeg),
      anchor("cold-out", 0.08, 0.05, 0, kXPos),
  };
  switch (kind) {
    case PartKind::Compressor: return kCompressor;
    case PartKind::Condenser: return kCondenser;
    case PartKind::Evaporator: return kEvaporator;
    case PartKind::Coldplate: return kColdplate;
    case PartKind::Txv: return kTxv;
    case PartKind::Captube: return kCaptube;
    case PartKind::Cascadehx: return kCascadehx;
  }
  return kCompressor;
}

const PortAnchor* portAnchor(PartKind kind, const std::string& portId) {
  for (const auto& a : portAnchors(kind)) {
    if (a.id == portId) return &a;
  }
  return nullptr;
}

const PartFootprint& partFootprint(PartKind kind) {
  // registry.ts PART_VISUALS footprints, values verbatim (w, h, d — m).
  static const PartFootprint kFootprints[] = {
      {0.18, 0.28, 0.18},  // compressor (radius 0.09 body + dome)
      {0.28, 0.18, 0.09},  // condenser
      {0.24, 0.12, 0.14},  // evaporator
      {0.16, 0.02, 0.1},   // coldplate
      {0.05, 0.05, 0.05},  // txv
      {0.06, 0.06, 0.06},  // captube (nominal coil diameter)
      {0.18, 0.14, 0.12},  // cascadehx (two stacked cores)
  };
  return kFootprints[static_cast<size_t>(kind)];
}

}  // namespace cryo::app::workshop
