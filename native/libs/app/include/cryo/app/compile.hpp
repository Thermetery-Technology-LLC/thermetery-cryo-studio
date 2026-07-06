// ============================================================================================
// cryo/app/compile.hpp — 1:1 port of src/ui/builder/compile.ts (E3/N5.0, tier [O]).
//
// Graph → SystemSpec compiler. Walks forward from each compressor's 'out' handle following
// edges until the walk returns to the same compressor, classifies the collected part sequence
// against the valid loop patterns, and assembles a SystemSpec (see compile.ts header block for
// the three loop patterns and cascade rules).
//
// The port keeps the TS function decomposition/names (partName, the walk, classifyLoop,
// edgeLine, cascade assembly) and traversal/iteration order. Error strings are VERBATIM from
// compile.ts — they are the test contract. Map/Set iteration is INSERTION order in the TS, so
// insertion-ordered structures are used wherever iteration order affects output.
//
// ambient is NOT attached by the compiler (the store attaches it at run time — app_state.hpp).
// ============================================================================================
#pragma once

#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"  // PartNode, PartEdge, CompileOutput

namespace cryo::app {

/// Human-readable part name, e.g. 'Compressor 1' for node id 'compressor-1'.
/// (Exported: the test contract's error strings are built via this exact formatting.)
std::string partName(const PartNode& node);

/// Entry point — mirror of compile.ts compileGraph(nodes, edges).
CompileOutput compileGraph(const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges);

}  // namespace cryo::app
