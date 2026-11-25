// ============================================================================================
// cryo/app/compile.hpp — 1:1 port of src/domain/graph/compile.ts (E3/N5.0, tier [O]).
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
// ambient is NOT attached by the compiler (the store attaches it at run time — app_state.hpp,
// through compileGraphForRun below).
// ============================================================================================
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/graph_types.hpp"  // PartNode, PartEdge, CompileOutput

namespace cryo::app {

/// Human-readable part name, e.g. 'Compressor 1' for node id 'compressor-1'.
/// (Exported: the test contract's error strings are built via this exact formatting.)
std::string partName(const PartNode& node);

enum class GraphSegmentRole : uint8_t { Suction, Discharge, Liquid, TwoPhase };

struct GraphEdgeSegment {
  std::string loopId;
  GraphSegmentRole segment{GraphSegmentRole::Suction};
};

struct GraphCompileTrace {
  std::vector<std::pair<std::string, GraphEdgeSegment>> edgeSegments;
};

struct CompileGraphTraceResult {
  CompileOutput output;
  GraphCompileTrace trace;
};

/// Entry point — mirror of compile.ts compileGraph(nodes, edges).
CompileOutput compileGraph(const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges);

CompileGraphTraceResult compileGraphWithTrace(const std::vector<PartNode>& nodes,
                                              const std::vector<PartEdge>& edges);

/// E18 2E.8 (review note N2): the one definition of what a cycle Run submits for a graph:
/// compileGraph's output with the run-time ambient attached (the compiler leaves it out, see the
/// banner). AppState::cycleRunInputs is this over the state's graph and ambient, and the coupled
/// plate run, the plate loop's fromCycle sink, the transient's cycle spec and --plate-coupled
/// take their spec from cycleRunInputs; the cycle sweep calls it for each patched point. What a
/// Run attaches therefore changes in one place, and a sweep point at the authored value keeps
/// the hash of currentCycleFingerprint.
CompileOutput compileGraphForRun(const std::vector<PartNode>& nodes,
                                 const std::vector<PartEdge>& edges,
                                 const AmbientConditions& ambient);

}  // namespace cryo::app
