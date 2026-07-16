// ============================================================================================
// cryo/app/demos.hpp — 1:1 port of src/store/demos.ts.
//
// Canned demo designs loaded into the builder via AppState::setGraph(). All values verbatim
// from the TS source (node ids, positions, SI params, edge wiring) — do not "improve" them.
// ============================================================================================
#pragma once

#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"

namespace cryo::app {

/// Mirror of demos.ts DemoDesign.
struct DemoDesign {
  std::string id;
  std::string name;
  std::string description;
  std::vector<PartNode> nodes;
  std::vector<PartEdge> edges;
};

/// Mirror of demos.ts `export const demos` — the four canned designs, in order:
/// [0] r290-chiller-1kw, [1] cascade-minus45-400w, [2] thermetery-cascade-neu2178-neu2183,
/// [3] thermetery-single-njx2219gk (the last two are user-authored Thermetery designs).
const std::vector<DemoDesign>& demos();

/// Convenience lookup by id (not a TS export — demos.ts only exports the array — but useful
/// to callers that would otherwise re-scan `demos()` themselves; nullptr when not found).
const DemoDesign* findDemo(const std::string& id);

}  // namespace cryo::app
