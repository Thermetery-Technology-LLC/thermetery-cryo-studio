// ============================================================================================
// cryo/app/workshop/parts.hpp — mirror of src/ui/workshop/parts/ports.ts (93 lines) +
// registry.ts footprints (100 lines). N8.0 [F] contract; lane V2 implements
// src/workshop/parts.cpp with the DATA VERBATIM.
//
// PORT_ANCHORS data to transcribe exactly (part-local space, m; X_POS=(1,0,0), X_NEG=(−1,0,0);
// port ids ARE the 2D handle namespace — identical to graph_types partPorts ids, ctest pins):
//   compressor: in (−0.09, 0.06, 0) X_NEG · out (0.09, 0.15, 0) X_POS
//   condenser : in (−0.14, 0.07, 0) X_NEG · out (0.14, −0.07, 0) X_POS
//   evaporator: in (−0.12, 0, 0) X_NEG · out (0.12, 0, 0) X_POS
//   coldplate : in (−0.08, 0.01, 0) X_NEG · out (0.08, 0.01, 0) X_POS
//   txv       : in (−0.025, 0, 0) X_NEG · out (0.025, 0, 0) X_POS
//   captube   : in (−0.03, −0.02, 0) X_NEG · out (0.03, −0.02, 0) X_POS
//   cascadehx : hot-in (−0.08, −0.05, 0) X_NEG · hot-out (0.08, −0.05, 0) X_POS ·
//               cold-in (−0.08, 0.05, 0) X_NEG · cold-out (0.08, 0.05, 0) X_POS
//
// PART_VISUALS footprints (w, h, d), m — drive partObstacles AABBs and bench spacing:
//   compressor (0.18, 0.28, 0.18) · condenser (0.28, 0.18, 0.09) · evaporator (0.24, 0.12,
//   0.14) · coldplate (0.16, 0.02, 0.1) · txv (0.05, 0.05, 0.05) · captube (0.06, 0.06,
//   0.06) · cascadehx (0.18, 0.14, 0.12)
// ============================================================================================
#pragma once

#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/vec_math.hpp"

namespace cryo::app::workshop {

/// One port anchor: position + outward-pointing unit direction, part-local space, meters.
struct PortAnchor {
  std::string id;  ///< matches a partPorts input/output id for this PartKind
  Vec3 pos;
  Vec3 dir;
};

struct PartFootprint {
  double width{0};   ///< x extent, m
  double height{0};  ///< y extent, m
  double depth{0};   ///< z extent, m
};

/// Full anchor set for a kind (inputs + outputs combined, keyed by id). Function-local
/// static table (partPorts precedent).
const std::vector<PortAnchor>& portAnchors(PartKind kind);

/// Single anchor by (kind, port id); nullptr if unknown.
const PortAnchor* portAnchor(PartKind kind, const std::string& portId);

/// Bench-footprint size hint (registry.ts PART_VISUALS.footprint values).
const PartFootprint& partFootprint(PartKind kind);

}  // namespace cryo::app::workshop
