// ============================================================================================
// parts_test.cpp — transliteration of src/ui/workshop/parts/registry.test.ts (the ids-match-
// PART_PORTS invariant) + the pinned anchor/footprint data (N8.0 [F]).
// ============================================================================================
#include <cmath>
#include <set>
#include <string>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/workshop/parts.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;

int main() {
  // registry.test.ts invariant: every PartKind has anchors, every anchor id is a registered
  // 2D handle id for that kind, and every 2D handle id has an anchor (bijection).
  for (const PartKind kind : PART_KINDS) {
    const auto& anchors = workshop::portAnchors(kind);
    check(!anchors.empty(), std::string("anchors non-empty: ") + toString(kind));
    const PartPorts& ports = partPorts(kind);
    std::set<std::string> handleIds(ports.inputs.begin(), ports.inputs.end());
    handleIds.insert(ports.outputs.begin(), ports.outputs.end());
    std::set<std::string> anchorIds;
    for (const auto& a : anchors) {
      anchorIds.insert(a.id);
      check(handleIds.count(a.id) == 1,
            std::string("anchor id is a handle id: ") + toString(kind) + ":" + a.id);
      // Outward directions are unit ±X (ports.ts X_POS/X_NEG).
      check(std::abs(std::abs(a.dir.x) - 1.0) < 1e-15 && a.dir.y == 0 && a.dir.z == 0,
            std::string("anchor dir is ±X: ") + toString(kind) + ":" + a.id);
    }
    check(anchorIds.size() == handleIds.size(),
          std::string("every handle id has an anchor: ") + toString(kind));
    check(anchorIds.size() == anchors.size(),
          std::string("anchor ids unique: ") + toString(kind));
  }

  // Spot-pin the exact anchor values (ports.ts data) — compressor + cascadehx cover both the
  // asymmetric-height case and the four-port case.
  {
    const auto* in = workshop::portAnchor(PartKind::Compressor, "in");
    const auto* out = workshop::portAnchor(PartKind::Compressor, "out");
    check(in != nullptr && out != nullptr, "compressor anchors present");
    check(in->pos.x == -0.09 && in->pos.y == 0.06 && in->pos.z == 0, "compressor in pos");
    check(out->pos.x == 0.09 && out->pos.y == 0.15 && out->pos.z == 0, "compressor out pos");
    check(in->dir.x == -1 && out->dir.x == 1, "compressor dirs");
    const auto* coldIn = workshop::portAnchor(PartKind::Cascadehx, "cold-in");
    check(coldIn != nullptr && coldIn->pos.x == -0.08 && coldIn->pos.y == 0.05,
          "cascadehx cold-in pos");
    check(workshop::portAnchor(PartKind::Txv, "bogus") == nullptr, "unknown port id -> null");
  }

  // Footprints verbatim (registry.ts) — these drive partObstacles AABBs and bench spacing.
  {
    const auto& comp = workshop::partFootprint(PartKind::Compressor);
    check(comp.width == 0.18 && comp.height == 0.28 && comp.depth == 0.18, "compressor fp");
    const auto& cond = workshop::partFootprint(PartKind::Condenser);
    check(cond.width == 0.28 && cond.height == 0.18 && cond.depth == 0.09, "condenser fp");
    const auto& evap = workshop::partFootprint(PartKind::Evaporator);
    check(evap.width == 0.24 && evap.height == 0.12 && evap.depth == 0.14, "evaporator fp");
    const auto& cp = workshop::partFootprint(PartKind::Coldplate);
    check(cp.width == 0.16 && cp.height == 0.02 && cp.depth == 0.1, "coldplate fp");
    const auto& txv = workshop::partFootprint(PartKind::Txv);
    check(txv.width == 0.05 && txv.height == 0.05 && txv.depth == 0.05, "txv fp");
    const auto& cap = workshop::partFootprint(PartKind::Captube);
    check(cap.width == 0.06 && cap.height == 0.06 && cap.depth == 0.06, "captube fp");
    const auto& chx = workshop::partFootprint(PartKind::Cascadehx);
    check(chx.width == 0.18 && chx.height == 0.14 && chx.depth == 0.12, "cascadehx fp");
  }

  return exitCode();
}
