// ============================================================================================
// compile_test.cpp (labels cpu;app) — transliteration of src/domain/graph/compile.test.ts.
//
// Every case ported; expected error substrings are byte-identical to the TS regex/`.toContain`
// checks, and expected spec fields are compared field-for-field against the same values the TS
// `toEqual`s assert. Graphs are built via defaultPartData + explicit overrides exactly as the
// TS `part()` fixture does. Plain int main() (0 = pass), cryo_test_support helpers, no
// framework.
// ============================================================================================
#include <cmath>
#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/compile.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using namespace cryo;
using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kPi = 3.141592653589793;  // JS Math.PI bit pattern.

// --------------------------------------------------------------------------------------------
// Fixture helpers (compile.test.ts:16-38)
// --------------------------------------------------------------------------------------------

// part(kind, id) with default data.
PartNode part(PartKind kind, const std::string& id) {
  PartNode n;
  n.id = id;
  n.position = Vec2{0, 0};
  n.data = defaultPartData(kind);
  return n;
}

// Typed overrides: build a node then mutate its concrete data struct via a callback so the
// test reads like the TS `part(kind, id, { patch })`.
template <typename T, typename F>
PartNode partWith(PartKind kind, const std::string& id, F patch) {
  PartNode n = part(kind, id);
  patch(std::get<T>(n.data));
  return n;
}

// edge(source, sourceHandle, target, targetHandle).
PartEdge edge(const std::string& source, const std::string& sourceHandle,
              const std::string& target, const std::string& targetHandle) {
  PartEdge e;
  e.id = "e-" + source + ":" + sourceHandle + "->" + target + ":" + targetHandle;
  e.source = source;
  e.sourceHandle = sourceHandle;
  e.target = target;
  e.targetHandle = targetHandle;
  return e;
}

// PartKind alias so partWith(...) reads with a "kind" string like the TS test.
template <typename T, typename F>
PartNode partWith(const std::string& kind, const std::string& id, F patch) {
  return partWith<T>(*partKindFromString(kind), id, patch);
}

// --------------------------------------------------------------------------------------------
// Fixtures (compile.test.ts:40-84)
// --------------------------------------------------------------------------------------------

struct Graph {
  std::vector<PartNode> nodes;
  std::vector<PartEdge> edges;
};

// compressor → condenser → txv → coldplate → compressor
Graph singleStageFixture() {
  Graph g;
  g.nodes = {
      partWith<CompressorData>("compressor", "compressor-1",
                               [](CompressorData& d) { d.refrigerant = "R290"; }),
      part(PartKind::Condenser, "condenser-1"),
      part(PartKind::Txv, "txv-1"),
      partWith<ColdPlateData>("coldplate", "coldplate-1",
                              [](ColdPlateData& d) {
                                d.Q = 400;
                                d.linkedToPlateLab = false;
                              }),
  };
  g.edges = {
      edge("compressor-1", "out", "condenser-1", "in"),
      edge("condenser-1", "out", "txv-1", "in"),
      edge("txv-1", "out", "coldplate-1", "in"),
      edge("coldplate-1", "out", "compressor-1", "in"),
  };
  return g;
}

// Low stage:  compressor-1 → hx.hot → txv-1 → coldplate-1 → compressor-1
// High stage: compressor-2 → condenser-1 → txv-2 → hx.cold → compressor-2
Graph cascadeFixture() {
  Graph g;
  g.nodes = {
      partWith<CompressorData>("compressor", "compressor-1",
                               [](CompressorData& d) { d.refrigerant = "R23"; }),
      partWith<CompressorData>("compressor", "compressor-2",
                               [](CompressorData& d) { d.refrigerant = "R290"; }),
      part(PartKind::Condenser, "condenser-1"),
      partWith<TxvData>("txv", "txv-1", [](TxvData& d) { d.superheat = 5; }),
      partWith<TxvData>("txv", "txv-2", [](TxvData& d) { d.superheat = 8; }),
      partWith<ColdPlateData>("coldplate", "coldplate-1",
                              [](ColdPlateData& d) {
                                d.Q = 400;
                                d.linkedToPlateLab = false;
                              }),
      partWith<CascadeHxData>("cascadehx", "cascadehx-1", [](CascadeHxData& d) { d.UA = 80; }),
  };
  g.edges = {
      // low stage
      edge("compressor-1", "out", "cascadehx-1", "hot-in"),
      edge("cascadehx-1", "hot-out", "txv-1", "in"),
      edge("txv-1", "out", "coldplate-1", "in"),
      edge("coldplate-1", "out", "compressor-1", "in"),
      // high stage
      edge("compressor-2", "out", "condenser-1", "in"),
      edge("condenser-1", "out", "txv-2", "in"),
      edge("txv-2", "out", "cascadehx-1", "cold-in"),
      edge("cascadehx-1", "cold-out", "compressor-2", "in"),
  };
  return g;
}

// --------------------------------------------------------------------------------------------
// Assertion utilities
// --------------------------------------------------------------------------------------------

bool someMatches(const std::vector<std::string>& errors, const std::string& needle) {
  for (const auto& e : errors)
    if (e.find(needle) != std::string::npos) return true;
  return false;
}

// Exact-equality helpers for the field-for-field spec checks (mirror of TS `toEqual`).
void eqD(double got, double want, const std::string& what) {
  const bool ok =
      (std::isinf(got) && std::isinf(want) && (got > 0) == (want > 0)) || got == want;
  check(ok, what, "got " + std::to_string(got) + " want " + std::to_string(want));
}

// LineSpec deep-equality (known fields only), for the routed-line tests.
bool lineEq(const LineSpec& a, const LineSpec& b) {
  if (a.length != b.length || a.innerDiameter != b.innerDiameter || a.bendCount != b.bendCount)
    return false;
  if (a.totalBendAngle != b.totalBendAngle) return false;
  if (a.heatGain != b.heatGain) return false;
  if (a.segments.has_value() != b.segments.has_value()) return false;
  if (a.segments.has_value()) {
    if (a.segments->size() != b.segments->size()) return false;
    for (std::size_t i = 0; i < a.segments->size(); i++) {
      const LineSegment& sa = (*a.segments)[i];
      const LineSegment& sb = (*b.segments)[i];
      if (sa.length != sb.length || sa.innerDiameter != sb.innerDiameter ||
          sa.bendCount != sb.bendCount || sa.totalBendAngle != sb.totalBendAngle ||
          sa.heatGain != sb.heatGain)
        return false;
    }
  }
  return true;
}

// --------------------------------------------------------------------------------------------
// Valid single stage (compile.test.ts:90-163)
// --------------------------------------------------------------------------------------------

void test_singleStage_basic() {
  Graph g = singleStageFixture();
  CompileOutput out = compileGraph(g.nodes, g.edges);
  check(out.errors.empty(), "single: errors == []",
        out.errors.empty() ? "" : out.errors[0]);
  check(out.spec.has_value(), "single: spec not null");
  if (!out.spec) return;
  check(out.spec->kind == SystemKind::Single, "single: kind == single");
  check(out.spec->loops.size() == 1, "single: loops length 1");
  check(!out.spec->cascadeHX.has_value(), "single: cascadeHX undefined");

  const LoopSpec& loop = out.spec->loops[0];
  check(loop.id == "compressor-1", "single: loop.id");
  check(loop.refrigerant == "R290", "single: loop.refrigerant R290");
  // condenser params verbatim (defaults from graphTypes)
  check(loop.condenser.has_value(), "single: condenser present");
  if (loop.condenser) {
    eqD(loop.condenser->UA, 120, "single: condenser.UA 120");
    eqD(loop.condenser->mediumInletT, 298.15, "single: condenser.mediumInletT");
    eqD(loop.condenser->mediumFlowCapacity, 500, "single: condenser.mediumFlowCapacity");
    eqD(loop.condenser->subcooling, 3, "single: condenser.subcooling");
  }
  // coldplate → imposedLoad
  check(loop.evaporator.has_value() &&
            std::holds_alternative<EvaporatorImposedLoad>(*loop.evaporator),
        "single: evaporator imposedLoad");
  if (loop.evaporator && std::holds_alternative<EvaporatorImposedLoad>(*loop.evaporator))
    eqD(std::get<EvaporatorImposedLoad>(*loop.evaporator).Q, 400, "single: evaporator.Q 400");
  // txv → fixed superheat
  check(std::holds_alternative<ExpansionTxv>(loop.expansion), "single: expansion txv");
  if (std::holds_alternative<ExpansionTxv>(loop.expansion))
    eqD(std::get<ExpansionTxv>(loop.expansion).superheat, 7, "single: expansion.superheat 7");
  // compressor params verbatim
  eqD(loop.compressor.displacement, 12e-6, "single: compressor.displacement");
  eqD(loop.compressor.speed, 2900.0 / 60.0, "single: compressor.speed");
  eqD(loop.compressor.etaVolumetric, 0.88, "single: compressor.etaVolumetric");
  check(loop.compressor.etaVolSlope.has_value(), "single: compressor.etaVolSlope present");
  if (loop.compressor.etaVolSlope)
    eqD(*loop.compressor.etaVolSlope, 0.02, "single: compressor.etaVolSlope 0.02");
  eqD(loop.compressor.etaIsentropic, 0.65, "single: compressor.etaIsentropic");
  eqD(loop.compressor.heatLossFraction, 0.1, "single: compressor.heatLossFraction");
}

void test_evaporator_and_captube() {
  std::vector<PartNode> nodes = {
      partWith<CompressorData>("compressor", "compressor-1",
                               [](CompressorData& d) { d.refrigerant = "R134a"; }),
      partWith<CondenserData>("condenser", "condenser-1",
                              [](CondenserData& d) { d.mediumFlowCapacity = kInf; }),
      partWith<CapTubeData>("captube", "captube-1",
                            [](CapTubeData& d) {
                              d.diameter = 1.1e-3;
                              d.length = 3.2;
                            }),
      partWith<EvaporatorData>("evaporator", "evaporator-1",
                               [](EvaporatorData& d) {
                                 d.UA = 200;
                                 d.mediumInletT = 290.15;
                                 d.mediumFlowCapacity = 350;
                               }),
  };
  std::vector<PartEdge> edges = {
      edge("compressor-1", "out", "condenser-1", "in"),
      edge("condenser-1", "out", "captube-1", "in"),
      edge("captube-1", "out", "evaporator-1", "in"),
      edge("evaporator-1", "out", "compressor-1", "in"),
  };
  CompileOutput out = compileGraph(nodes, edges);
  check(out.errors.empty(), "captube: errors == []", out.errors.empty() ? "" : out.errors[0]);
  check(out.spec && out.spec->kind == SystemKind::Single, "captube: kind single");
  if (!out.spec) return;
  const LoopSpec& loop = out.spec->loops[0];
  check(std::holds_alternative<ExpansionCapTube>(loop.expansion), "captube: expansion captube");
  if (std::holds_alternative<ExpansionCapTube>(loop.expansion)) {
    const auto& ct = std::get<ExpansionCapTube>(loop.expansion);
    eqD(ct.diameter, 1.1e-3, "captube: expansion.diameter");
    eqD(ct.length, 3.2, "captube: expansion.length");
    // Native-only HX length: absent on the node ⇒ absent on the spec, so the emitted JSON
    // stays field-for-field identical to the web compile.ts output (--check-spec parity).
    check(!ct.lengthHX.has_value(), "captube: expansion.lengthHX absent when unset");
  }

  // The same graph with a heat-exchange length set must carry it through to the spec —
  // otherwise the inspector field would be inert and the solver would never see it.
  {
    std::vector<PartNode> hxNodes = nodes;
    for (PartNode& n : hxNodes)
      if (n.id == "captube-1") std::get<CapTubeData>(n.data).lengthHX = 1.6;
    CompileOutput hx = compileGraph(hxNodes, edges);
    check(hx.errors.empty(), "captube hx: errors == []", hx.errors.empty() ? "" : hx.errors[0]);
    if (hx.spec && std::holds_alternative<ExpansionCapTube>(hx.spec->loops[0].expansion)) {
      const auto& ct = std::get<ExpansionCapTube>(hx.spec->loops[0].expansion);
      check(ct.lengthHX.has_value(), "captube hx: expansion.lengthHX present when set");
      if (ct.lengthHX) eqD(*ct.lengthHX, 1.6, "captube hx: expansion.lengthHX");
    }
  }
  check(loop.evaporator && std::holds_alternative<EvaporatorThermal>(*loop.evaporator),
        "captube: evaporator thermal");
  if (loop.evaporator && std::holds_alternative<EvaporatorThermal>(*loop.evaporator)) {
    const auto& et = std::get<EvaporatorThermal>(*loop.evaporator);
    eqD(et.UA, 200, "captube: evaporator.UA");
    eqD(et.mediumInletT, 290.15, "captube: evaporator.mediumInletT");
    eqD(et.mediumFlowCapacity, 350, "captube: evaporator.mediumFlowCapacity");
  }
  // Infinity reservoir preserved verbatim
  check(loop.condenser.has_value(), "captube: condenser present");
  if (loop.condenser)
    check(std::isinf(loop.condenser->mediumFlowCapacity) &&
              loop.condenser->mediumFlowCapacity > 0,
          "captube: condenser.mediumFlowCapacity == +Infinity");
}

void test_orphan_warning() {
  Graph g = singleStageFixture();
  g.nodes.push_back(part(PartKind::Evaporator, "evaporator-9"));
  CompileOutput out = compileGraph(g.nodes, g.edges);
  check(out.spec.has_value(), "orphan: spec not null");
  check(out.spec && out.spec->kind == SystemKind::Single, "orphan: kind single");
  check(out.errors.size() == 1, "orphan: exactly one warning",
        "count " + std::to_string(out.errors.size()));
  if (out.errors.size() == 1) {
    check(someMatches(out.errors, "Unused part"), "orphan: matches /Unused part/");
    check(someMatches(out.errors, "Evaporator 9"), "orphan: matches /Evaporator 9/");
  }
}

// --------------------------------------------------------------------------------------------
// Valid cascade (compile.test.ts:165-189)
// --------------------------------------------------------------------------------------------

void test_cascade_basic() {
  Graph g = cascadeFixture();
  CompileOutput out = compileGraph(g.nodes, g.edges);
  check(out.errors.empty(), "cascade: errors == []", out.errors.empty() ? "" : out.errors[0]);
  check(out.spec.has_value(), "cascade: spec not null");
  if (!out.spec) return;
  check(out.spec->kind == SystemKind::Cascade, "cascade: kind cascade");
  check(out.spec->loops.size() == 2, "cascade: loops length 2");
  check(out.spec->cascadeHX.has_value(), "cascade: cascadeHX present");
  if (out.spec->cascadeHX) eqD(out.spec->cascadeHX->UA, 80, "cascade: cascadeHX.UA 80");

  if (out.spec->loops.size() < 2) return;
  const LoopSpec& low = out.spec->loops[0];
  const LoopSpec& high = out.spec->loops[1];
  // low stage: no condenser, has the cold-plate load, R23
  check(low.id == "compressor-1", "cascade: low.id compressor-1");
  check(low.refrigerant == "R23", "cascade: low.refrigerant R23");
  check(!low.condenser.has_value(), "cascade: low.condenser undefined");
  check(low.evaporator && std::holds_alternative<EvaporatorImposedLoad>(*low.evaporator),
        "cascade: low.evaporator imposedLoad");
  if (low.evaporator && std::holds_alternative<EvaporatorImposedLoad>(*low.evaporator))
    eqD(std::get<EvaporatorImposedLoad>(*low.evaporator).Q, 400, "cascade: low.evaporator.Q");
  check(std::holds_alternative<ExpansionTxv>(low.expansion), "cascade: low.expansion txv");
  if (std::holds_alternative<ExpansionTxv>(low.expansion))
    eqD(std::get<ExpansionTxv>(low.expansion).superheat, 5, "cascade: low.expansion.superheat 5");
  // high stage: has condenser, no evaporator, R290
  check(high.id == "compressor-2", "cascade: high.id compressor-2");
  check(high.refrigerant == "R290", "cascade: high.refrigerant R290");
  check(high.condenser.has_value(), "cascade: high.condenser defined");
  check(!high.evaporator.has_value(), "cascade: high.evaporator undefined");
  check(std::holds_alternative<ExpansionTxv>(high.expansion), "cascade: high.expansion txv");
  if (std::holds_alternative<ExpansionTxv>(high.expansion))
    eqD(std::get<ExpansionTxv>(high.expansion).superheat, 8,
        "cascade: high.expansion.superheat 8");
}

// --------------------------------------------------------------------------------------------
// Routed line specs (v2) (compile.test.ts:195-283)
// --------------------------------------------------------------------------------------------

// line(length, extra) — distinct, recognizable line specs keyed by developed length.
LineSpec line(double length) {
  LineSpec l;
  l.length = length;
  l.innerDiameter = 7.899e-3;
  l.bendCount = 2;
  return l;
}

// Attach a line spec to the edge from source→target (matched by source+target).
void withLine(std::vector<PartEdge>& edges, const std::string& source, const std::string& target,
              const LineSpec& l) {
  for (auto& e : edges)
    if (e.source == source && e.target == target) {
      e.line = l;
      return;
    }
}

void test_lines_single() {
  Graph g = singleStageFixture();
  LineSpec discharge = line(0.8);
  LineSpec liquid = line(2.5);
  LineSpec twoPhase = line(0.4);
  LineSpec suction = line(1.6);
  suction.totalBendAngle = kPi;
  suction.heatGain = 12;
  withLine(g.edges, "compressor-1", "condenser-1", discharge);
  withLine(g.edges, "condenser-1", "txv-1", liquid);
  withLine(g.edges, "txv-1", "coldplate-1", twoPhase);
  withLine(g.edges, "coldplate-1", "compressor-1", suction);

  CompileOutput out = compileGraph(g.nodes, g.edges);
  check(out.errors.empty(), "lines-single: errors == []", out.errors.empty() ? "" : out.errors[0]);
  if (!out.spec) return;
  const auto& lines = out.spec->loops[0].lines;
  check(lines.has_value(), "lines-single: lines present");
  if (!lines) return;
  check(lines->suction.has_value() && lineEq(*lines->suction, suction),
        "lines-single: suction eq");
  check(lines->discharge.has_value() && lineEq(*lines->discharge, discharge),
        "lines-single: discharge eq");
  check(lines->liquid.has_value() && lineEq(*lines->liquid, liquid), "lines-single: liquid eq");
  check(lines->twoPhase.has_value() && lineEq(*lines->twoPhase, twoPhase),
        "lines-single: twoPhase eq");
}

void test_lines_cascade() {
  Graph g = cascadeFixture();
  LineSpec lowDischarge = line(0.5);
  LineSpec lowLiquid = line(1.2);
  LineSpec highTwoPhase = line(0.3);
  LineSpec highSuction = line(0.9);
  // low stage: comp-1 → hx hot (discharge), hx hot-out → txv-1 (liquid)
  withLine(g.edges, "compressor-1", "cascadehx-1", lowDischarge);
  withLine(g.edges, "cascadehx-1", "txv-1", lowLiquid);
  // high stage: txv-2 → hx cold (twoPhase), hx cold-out → comp-2 (suction)
  withLine(g.edges, "txv-2", "cascadehx-1", highTwoPhase);
  // the cold-out → compressor-2 edge shares source 'cascadehx-1' with the hot-out → txv-1
  // edge, so match on the handle explicitly.
  for (auto& e : g.edges)
    if (e.source == "cascadehx-1" && e.sourceHandle == "cold-out") e.line = highSuction;

  CompileOutput out = compileGraph(g.nodes, g.edges);
  check(out.errors.empty(), "lines-cascade: errors == []",
        out.errors.empty() ? "" : out.errors[0]);
  if (!out.spec || out.spec->loops.size() < 2) return;
  const auto& low = out.spec->loops[0].lines;
  const auto& high = out.spec->loops[1].lines;
  check(low.has_value(), "lines-cascade: low.lines present");
  if (low) {
    check(low->discharge.has_value() && lineEq(*low->discharge, lowDischarge),
          "lines-cascade: low.discharge eq");
    check(low->liquid.has_value() && lineEq(*low->liquid, lowLiquid),
          "lines-cascade: low.liquid eq");
    check(!low->suction.has_value(), "lines-cascade: low.suction absent");
    check(!low->twoPhase.has_value(), "lines-cascade: low.twoPhase absent");
  }
  check(high.has_value(), "lines-cascade: high.lines present");
  if (high) {
    check(high->twoPhase.has_value() && lineEq(*high->twoPhase, highTwoPhase),
          "lines-cascade: high.twoPhase eq");
    check(high->suction.has_value() && lineEq(*high->suction, highSuction),
          "lines-cascade: high.suction eq");
    check(!high->discharge.has_value(), "lines-cascade: high.discharge absent");
    check(!high->liquid.has_value(), "lines-cascade: high.liquid absent");
  }
}

void test_lines_segments_deep_copy() {
  Graph g = singleStageFixture();
  LineSpec suction = line(1.6);
  suction.totalBendAngle = kPi / 2;
  std::vector<LineSegment> segs;
  {
    LineSegment s0;
    s0.length = 1.0;
    s0.innerDiameter = 7.899e-3;
    s0.bendCount = 2;
    s0.totalBendAngle = kPi / 2;
    LineSegment s1;
    s1.length = 0.6;
    s1.innerDiameter = 7.899e-3;
    s1.bendCount = 0;
    s1.totalBendAngle = 0;
    segs = {s0, s1};
  }
  suction.segments = segs;
  withLine(g.edges, "coldplate-1", "compressor-1", suction);

  CompileOutput out = compileGraph(g.nodes, g.edges);
  check(out.errors.empty(), "lines-seg: errors == []", out.errors.empty() ? "" : out.errors[0]);
  if (!out.spec || !out.spec->loops[0].lines || !out.spec->loops[0].lines->suction) return;
  const LineSpec& compiled = *out.spec->loops[0].lines->suction;
  check(compiled.segments.has_value(), "lines-seg: compiled.segments present");
  if (compiled.segments) {
    check(compiled.segments->size() == segs.size(), "lines-seg: segment count");
    bool eq = compiled.segments->size() == segs.size();
    for (std::size_t i = 0; eq && i < segs.size(); i++) {
      const LineSegment& a = (*compiled.segments)[i];
      const LineSegment& b = segs[i];
      eq = a.length == b.length && a.innerDiameter == b.innerDiameter &&
           a.bendCount == b.bendCount && a.totalBendAngle == b.totalBendAngle &&
           a.heatGain == b.heatGain;
    }
    check(eq, "lines-seg: segments deep-equal the source");
  }
  // C++ value semantics: the compiled segments are an independent copy (edgeLine builds a
  // fresh vector). Mutating the graph edge cannot reach the spec — verify the compiled copy is
  // a distinct storage from the source vector we still hold.
  if (compiled.segments)
    check(compiled.segments->data() != segs.data(),
          "lines-seg: compiled segments are a distinct copy (not the source storage)");
}

void test_lines_absent() {
  // no lines at all → the field itself is absent (engine v1 path)
  Graph bare = singleStageFixture();
  CompileOutput bareOut = compileGraph(bare.nodes, bare.edges);
  check(bareOut.errors.empty(), "lines-absent: bare errors == []",
        bareOut.errors.empty() ? "" : bareOut.errors[0]);
  if (bareOut.spec)
    check(!bareOut.spec->loops[0].lines.has_value(), "lines-absent: bare lines undefined");

  // one lined hop → only that segment key is present
  Graph partial = singleStageFixture();
  LineSpec suction = line(3.1);
  withLine(partial.edges, "coldplate-1", "compressor-1", suction);
  CompileOutput out = compileGraph(partial.nodes, partial.edges);
  check(out.errors.empty(), "lines-absent: partial errors == []",
        out.errors.empty() ? "" : out.errors[0]);
  if (out.spec && out.spec->loops[0].lines) {
    const auto& lines = *out.spec->loops[0].lines;
    check(lines.suction.has_value() && lineEq(*lines.suction, suction),
          "lines-absent: partial suction eq");
    check(!lines.discharge.has_value(), "lines-absent: partial discharge absent");
    check(!lines.liquid.has_value(), "lines-absent: partial liquid absent");
    check(!lines.twoPhase.has_value(), "lines-absent: partial twoPhase absent");
  } else {
    check(false, "lines-absent: partial lines present");
  }
}

// --------------------------------------------------------------------------------------------
// Broken graphs (compile.test.ts:289-464)
// --------------------------------------------------------------------------------------------

void test_empty_canvas() {
  CompileOutput out = compileGraph({}, {});
  check(!out.spec.has_value(), "empty: spec null");
  check(out.errors.size() == 1, "empty: one error");
  check(someMatches(out.errors, "canvas is empty"), "empty: matches /canvas is empty/i");
}

void test_no_compressor() {
  std::vector<PartNode> nodes = {
      part(PartKind::Condenser, "condenser-1"),
      part(PartKind::Condenser, "condenser-2"),
      part(PartKind::Txv, "txv-1"),
  };
  CompileOutput out = compileGraph(nodes, {});
  check(!out.spec.has_value(), "no-comp: spec null");
  check(out.errors.size() == 1, "no-comp: one error");
  check(someMatches(out.errors, "No compressor"), "no-comp: matches /No compressor/i");
  check(someMatches(out.errors, "2 × Condenser"), "no-comp: contains 2 × Condenser");
  check(someMatches(out.errors, "1 × TXV"), "no-comp: contains 1 × TXV");
}

void test_unconnected_compressor() {
  std::vector<PartNode> nodes = {part(PartKind::Compressor, "compressor-1"),
                                 part(PartKind::Condenser, "condenser-1")};
  CompileOutput out = compileGraph(nodes, {});
  check(!out.spec.has_value(), "unconn: spec null");
  check(someMatches(out.errors, "Compressor 1 discharge line is not connected"),
        "unconn: discharge-not-connected error");
}

void test_dangling_chain() {
  std::vector<PartNode> nodes = {part(PartKind::Compressor, "compressor-1"),
                                 part(PartKind::Condenser, "condenser-1")};
  std::vector<PartEdge> edges = {edge("compressor-1", "out", "condenser-1", "in")};
  CompileOutput out = compileGraph(nodes, edges);
  check(!out.spec.has_value(), "dangling: spec null");
  check(someMatches(out.errors, "Condenser 1 outlet is not connected"),
        "dangling: condenser-outlet-not-connected error");
}

void test_cascade_hot_fed_by_condenser() {
  std::vector<PartNode> nodes = {
      part(PartKind::Compressor, "compressor-1"), part(PartKind::Condenser, "condenser-1"),
      part(PartKind::Txv, "txv-1"),               part(PartKind::Evaporator, "evaporator-1"),
      part(PartKind::Cascadehx, "cascadehx-1"),
  };
  std::vector<PartEdge> edges = {
      edge("compressor-1", "out", "condenser-1", "in"),
      edge("condenser-1", "out", "cascadehx-1", "hot-in"),
      edge("cascadehx-1", "hot-out", "txv-1", "in"),
      edge("txv-1", "out", "evaporator-1", "in"),
      edge("evaporator-1", "out", "compressor-1", "in"),
  };
  CompileOutput out = compileGraph(nodes, edges);
  check(!out.spec.has_value(), "hot-fed: spec null");
  check(someMatches(out.errors, "Cascade HX hot side must be fed by a compressor"),
        "hot-fed: specific error");
}

void test_missing_expansion() {
  std::vector<PartNode> nodes = {part(PartKind::Compressor, "compressor-1"),
                                 part(PartKind::Condenser, "condenser-1"),
                                 part(PartKind::Evaporator, "evaporator-1")};
  std::vector<PartEdge> edges = {
      edge("compressor-1", "out", "condenser-1", "in"),
      edge("condenser-1", "out", "evaporator-1", "in"),
      edge("evaporator-1", "out", "compressor-1", "in"),
  };
  CompileOutput out = compileGraph(nodes, edges);
  check(!out.spec.has_value(), "no-exp: spec null");
  check(someMatches(out.errors, "no expansion device"), "no-exp: specific error");
}

void test_two_expansions() {
  std::vector<PartNode> nodes = {
      part(PartKind::Compressor, "compressor-1"), part(PartKind::Condenser, "condenser-1"),
      part(PartKind::Txv, "txv-1"),               part(PartKind::Captube, "captube-1"),
      part(PartKind::Coldplate, "coldplate-1"),
  };
  std::vector<PartEdge> edges = {
      edge("compressor-1", "out", "condenser-1", "in"),
      edge("condenser-1", "out", "txv-1", "in"),
      edge("txv-1", "out", "captube-1", "in"),
      edge("captube-1", "out", "coldplate-1", "in"),
      edge("coldplate-1", "out", "compressor-1", "in"),
  };
  CompileOutput out = compileGraph(nodes, edges);
  check(!out.spec.has_value(), "two-exp: spec null");
  check(someMatches(out.errors, "2 expansion devices") && someMatches(out.errors, "exactly one"),
        "two-exp: specific error");
}

void test_two_loops_shared_circuit() {
  Graph g = singleStageFixture();
  g.nodes.push_back(part(PartKind::Compressor, "compressor-2"));
  // second compressor discharging into the same condenser inlet
  g.edges.push_back(edge("compressor-2", "out", "condenser-1", "in"));
  CompileOutput out = compileGraph(g.nodes, g.edges);
  check(!out.spec.has_value(), "shared: spec null");
  check(someMatches(out.errors, "share the same refrigerant circuit"), "shared: specific error");
}

void test_cascade_only_low_stage() {
  Graph g = cascadeFixture();
  // drop the entire high stage
  const std::vector<std::string> highIds = {"compressor-2", "condenser-1", "txv-2"};
  auto inHigh = [&](const std::string& id) {
    for (const auto& h : highIds)
      if (h == id) return true;
    return false;
  };
  std::vector<PartNode> n2;
  for (const auto& n : g.nodes)
    if (!inHigh(n.id)) n2.push_back(n);
  std::vector<PartEdge> e2;
  for (const auto& e : g.edges)
    if (!inHigh(e.source) && !inHigh(e.target)) e2.push_back(e);
  CompileOutput out = compileGraph(n2, e2);
  check(!out.spec.has_value(), "only-low: spec null");
  check(someMatches(out.errors, "cold side is not part of any loop"),
        "only-low: cold-side-not-in-loop error");
  check(someMatches(out.errors, "high-stage"), "only-low: names high-stage");
}

void test_wrong_order() {
  // compressor → txv → condenser → coldplate → compressor
  std::vector<PartNode> nodes = {
      part(PartKind::Compressor, "compressor-1"), part(PartKind::Txv, "txv-1"),
      part(PartKind::Condenser, "condenser-1"), part(PartKind::Coldplate, "coldplate-1")};
  std::vector<PartEdge> edges = {
      edge("compressor-1", "out", "txv-1", "in"),
      edge("txv-1", "out", "condenser-1", "in"),
      edge("condenser-1", "out", "coldplate-1", "in"),
      edge("coldplate-1", "out", "compressor-1", "in"),
  };
  CompileOutput out = compileGraph(nodes, edges);
  check(!out.spec.has_value(), "wrong-order: spec null");
  check(someMatches(out.errors, "wrong order"), "wrong-order: specific error");
}

void test_three_loops() {
  std::vector<PartNode> nodes;
  std::vector<PartEdge> edges;
  for (int i = 1; i <= 3; i++) {
    const std::string si = std::to_string(i);
    nodes.push_back(part(PartKind::Compressor, "compressor-" + si));
    nodes.push_back(part(PartKind::Condenser, "condenser-" + si));
    nodes.push_back(part(PartKind::Txv, "txv-" + si));
    nodes.push_back(part(PartKind::Coldplate, "coldplate-" + si));
    edges.push_back(edge("compressor-" + si, "out", "condenser-" + si, "in"));
    edges.push_back(edge("condenser-" + si, "out", "txv-" + si, "in"));
    edges.push_back(edge("txv-" + si, "out", "coldplate-" + si, "in"));
    edges.push_back(edge("coldplate-" + si, "out", "compressor-" + si, "in"));
  }
  CompileOutput out = compileGraph(nodes, edges);
  check(!out.spec.has_value(), "three: spec null");
  check(someMatches(out.errors, "found 3 compressor loops"), "three: unsupported-system error");
}

void test_two_different_hxs() {
  Graph g = cascadeFixture();
  // give the high stage its own HX
  g.nodes.push_back(part(PartKind::Cascadehx, "cascadehx-2"));
  std::vector<PartEdge> e2;
  for (const auto& e : g.edges) {
    if (e.target == "cascadehx-1" && e.targetHandle == "cold-in") {
      e2.push_back(edge(e.source, *e.sourceHandle, "cascadehx-2", "cold-in"));
    } else if (e.source == "cascadehx-1" && e.sourceHandle == "cold-out") {
      e2.push_back(edge("cascadehx-2", "cold-out", e.target, *e.targetHandle));
    } else {
      e2.push_back(e);
    }
  }
  CompileOutput out = compileGraph(g.nodes, e2);
  check(!out.spec.has_value(), "two-hx: spec null");
  check(someMatches(out.errors, "different cascade HXs"), "two-hx: specific error");
}

}  // namespace

// E4/P3 M2: commanded charge rides the spec in kg iff the node's grams value is > 0
// (compile.test.ts 'commanded charge' describe, transliterated).
void test_commanded_charge() {
  {
    Graph g = singleStageFixture();
    std::get<CompressorData>(g.nodes[0].data).refrigerantCharge = 250.0;
    CompileOutput out = compileGraph(g.nodes, g.edges);
    check(out.errors.empty(), "charge: compiles clean");
    check(out.spec.has_value() && out.spec->loops[0].refrigerantCharge.has_value() &&
              *out.spec->loops[0].refrigerantCharge == 0.25,
          "charge: 250 g compiles to 0.25 kg on the loop");
  }
  {
    Graph g = singleStageFixture();  // absent
    CompileOutput out = compileGraph(g.nodes, g.edges);
    check(out.spec.has_value() && !out.spec->loops[0].refrigerantCharge.has_value(),
          "charge: absent node key ⇒ absent spec key");
    Graph gz = singleStageFixture();
    std::get<CompressorData>(gz.nodes[0].data).refrigerantCharge = 0.0;
    CompileOutput oz = compileGraph(gz.nodes, gz.edges);
    check(oz.spec.has_value() && !oz.spec->loops[0].refrigerantCharge.has_value(),
          "charge: zero node value ⇒ absent spec key");
  }
}

void test_compile_trace() {
  Graph g = singleStageFixture();
  const CompileGraphTraceResult traced = compileGraphWithTrace(g.nodes, g.edges);
  check(traced.output.spec.has_value(), "trace: valid graph compiles");
  check(traced.trace.edgeSegments.size() == 4, "trace: exactly four edge roles emitted");
  if (traced.trace.edgeSegments.size() == 4) {
    const auto& bindings = traced.trace.edgeSegments;
    check(bindings[0].first == g.edges[0].id &&
              bindings[0].second.loopId == "compressor-1" &&
              bindings[0].second.segment == GraphSegmentRole::Discharge,
          "trace: compressor-to-rejecter is discharge");
    check(bindings[1].first == g.edges[1].id &&
              bindings[1].second.segment == GraphSegmentRole::Liquid,
          "trace: rejecter-to-expansion is liquid");
    check(bindings[2].first == g.edges[2].id &&
              bindings[2].second.segment == GraphSegmentRole::TwoPhase,
          "trace: expansion-to-absorber is twoPhase");
    check(bindings[3].first == g.edges[3].id &&
              bindings[3].second.segment == GraphSegmentRole::Suction,
          "trace: absorber-to-compressor is suction");
  }

  g.edges.pop_back();
  const CompileGraphTraceResult failed = compileGraphWithTrace(g.nodes, g.edges);
  check(!failed.output.spec.has_value(), "trace: broken graph fails compilation");
  check(failed.trace.edgeSegments.empty(), "trace: failed compilation emits no partial trace");
}

int main() {
  try {
    // valid single stage
    test_singleStage_basic();
    test_compile_trace();
    test_commanded_charge();
    test_evaporator_and_captube();
    test_orphan_warning();
    // valid cascade
    test_cascade_basic();
    // routed line specs (v2)
    test_lines_single();
    test_lines_cascade();
    test_lines_segments_deep_copy();
    test_lines_absent();
    // broken graphs
    test_empty_canvas();
    test_no_compressor();
    test_unconnected_compressor();
    test_dangling_chain();
    test_cascade_hot_fed_by_condenser();
    test_missing_expansion();
    test_two_expansions();
    test_two_loops_shared_circuit();
    test_cascade_only_low_stage();
    test_wrong_order();
    test_three_loops();
    test_two_different_hxs();
  } catch (const std::exception& ex) {
    fail("compile_test threw", ex.what());
  }
  return exitCode();
}
