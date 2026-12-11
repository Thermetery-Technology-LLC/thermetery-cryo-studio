// ============================================================================================
// compile.cpp — 1:1 transliteration of src/domain/graph/compile.ts (E3/N5.0, tier [O]).
//
// Line-locked against compile.ts (this is the module the F reviewer diffs). Function
// decomposition, names, traversal/iteration order and ERROR STRINGS are transliterated
// verbatim — the strings are the test contract. TS Map/Set iteration is INSERTION order, so
// insertion-ordered structures (vector-of-pairs + linear find; graphs are ≤ dozens of nodes,
// O(n²) is fine) replace std::map/std::set anywhere order reaches the output.
//
// Native mapping notes (documented for the F review):
//   - TS `edge?.data?.line` → the native PartEdge flattens data.line to `edge.line`
//     (graph_types.hpp / graph_io owns the data.line <-> line mapping).
//   - TS `sourceHandle ?? 'out'` / `targetHandle ?? 'in'` are applied at USE time here.
//   - CompressorData.etaVolSlope is a plain double on the node; CompressorParams.etaVolSlope
//     is optional<double>. compile.ts always copies it, so we always set the optional.
//   - Number.isFinite(x) → std::isfinite(x) (false for +/-Inf and NaN).
// ============================================================================================
#include "cryo/app/compile.hpp"

#include <cmath>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/types.hpp"

namespace cryo::app {

namespace {

// --------------------------------------------------------------------------------------------
// Insertion-ordered helpers replacing TS Map/Set (key-ordered std:: containers would reorder
// output; TS Map/Set iterate in insertion order).
// --------------------------------------------------------------------------------------------

// A Map<string, const PartNode*> replacement: linear find preserving insertion order.
struct NodeMap {
  std::vector<std::pair<std::string, const PartNode*>> items;
  const PartNode* get(const std::string& key) const {
    for (const auto& kv : items)
      if (kv.first == key) return kv.second;
    return nullptr;
  }
};

// A Map<string, const PartEdge*> replacement (outEdges/inEdges).
struct EdgeMap {
  std::vector<std::pair<std::string, const PartEdge*>> items;
  bool has(const std::string& key) const {
    for (const auto& kv : items)
      if (kv.first == key) return true;
    return false;
  }
  const PartEdge* get(const std::string& key) const {
    for (const auto& kv : items)
      if (kv.first == key) return kv.second;
    return nullptr;
  }
  void set(const std::string& key, const PartEdge* e) {
    for (auto& kv : items)
      if (kv.first == key) {
        kv.second = e;
        return;
      }
    items.emplace_back(key, e);
  }
};

// A Map<string, const PartNode*> replacement (usedBy).
struct UsedByMap {
  std::vector<std::pair<std::string, const PartNode*>> items;
  const PartNode* get(const std::string& key) const {
    for (const auto& kv : items)
      if (kv.first == key) return kv.second;
    return nullptr;
  }
  void set(const std::string& key, const PartNode* n) {
    for (auto& kv : items)
      if (kv.first == key) {
        kv.second = n;
        return;
      }
    items.emplace_back(key, n);
  }
};

// A Set<string> replacement (reportedPairs / used).
struct StringSet {
  std::vector<std::string> items;
  bool has(const std::string& key) const {
    for (const auto& s : items)
      if (s == key) return true;
    return false;
  }
  void add(const std::string& key) {
    if (!has(key)) items.push_back(key);
  }
};

// --------------------------------------------------------------------------------------------
// Naming helpers (compile.ts:34-57)
// --------------------------------------------------------------------------------------------

// compile.ts:45-51 — outletDesc.
std::string outletDesc(const PartNode& node, const std::string& outHandle) {
  if (kindOf(node.data) == PartKind::Compressor) return partName(node) + " discharge line";
  if (kindOf(node.data) == PartKind::Cascadehx) {
    return partName(node) + (outHandle == "hot-out" ? " hot-side outlet" : " cold-side outlet");
  }
  return partName(node) + " outlet";
}

// compile.ts:53-57 — countParts. `counts` is a Map<PartKind, number> iterated in insertion
// (first-seen) order; mirror with an insertion-ordered vector of (kind, count).
std::string countParts(const std::vector<PartNode>& nodes) {
  std::vector<std::pair<PartKind, int>> counts;  // insertion-ordered Map<PartKind, number>
  for (const auto& n : nodes) {
    const PartKind k = kindOf(n.data);
    bool found = false;
    for (auto& kv : counts)
      if (kv.first == k) {
        kv.second += 1;
        found = true;
        break;
      }
    if (!found) counts.emplace_back(k, 1);
  }
  std::string out;
  for (std::size_t i = 0; i < counts.size(); i++) {
    if (i > 0) out += ", ";
    out += std::to_string(counts[i].second) + " × " + partLabel(counts[i].first);
  }
  return out;
}

// --------------------------------------------------------------------------------------------
// Loop walking / classification (compile.ts:59-85)
// --------------------------------------------------------------------------------------------

// compile.ts:63 — EXPANSION_KINDS.
bool isExpansionKind(PartKind k) { return k == PartKind::Txv || k == PartKind::Captube; }

// compile.ts:65-71 — Step.
struct Step {
  const PartNode* node;
  std::string inHandle;  ///< Input handle the flow entered through ('in', 'hot-in', 'cold-in').
  const PartEdge* edge;  ///< The edge the flow arrived on — carries the routed-line spec (v2).
};

// compile.ts:73 — LoopRole.
enum class LoopRole { Single, Low, High };

// compile.ts:75-85 — LoopInfo.
struct LoopInfo {
  const PartNode* comp;
  std::vector<Step> steps;                ///< Parts traversed after the compressor.
  const PartEdge* closingEdge{nullptr};   ///< Edge that closed the loop back into the compressor.
  std::optional<LoopSpec> loop;
  std::optional<LoopRole> role;
  const PartNode* hx{nullptr};            ///< The cascade HX node this loop passes through.
  std::vector<std::pair<const PartEdge*, GraphSegmentRole>> trace;
};

// Handle defaults at use time (compile.ts `?? 'out'` / `?? 'in'`).
std::string sourceHandleOr(const PartEdge& e) { return e.sourceHandle.value_or("out"); }
std::string targetHandleOr(const PartEdge& e) { return e.targetHandle.value_or("in"); }

// --------------------------------------------------------------------------------------------
// Sequence classification → LoopSpec (compile.ts:329-518)
// --------------------------------------------------------------------------------------------

// compile.ts:333-357 — edgeLine. Copy the routed-line spec riding on an edge (known fields
// only), if any. Native `edge->line` mirrors the web `edge?.data?.line`.
std::optional<LineSpec> edgeLine(const PartEdge* edge) {
  if (edge == nullptr || !edge->line.has_value()) return std::nullopt;
  const LineSpec& l = *edge->line;
  LineSpec out;
  out.length = l.length;
  out.innerDiameter = l.innerDiameter;
  out.bendCount = l.bendCount;
  if (l.totalBendAngle.has_value()) out.totalBendAngle = l.totalBendAngle;
  if (l.heatGain.has_value()) out.heatGain = l.heatGain;
  if (l.segments.has_value()) {
    std::vector<LineSegment> segs;
    for (const auto& s : *l.segments) {
      LineSegment seg;
      seg.length = s.length;
      seg.innerDiameter = s.innerDiameter;
      seg.bendCount = s.bendCount;
      if (s.totalBendAngle.has_value()) seg.totalBendAngle = s.totalBendAngle;
      if (s.heatGain.has_value()) seg.heatGain = s.heatGain;
      segs.push_back(seg);
    }
    out.segments = segs;
  }
  return out;
}

// Index of a step in info.steps by pointer identity (TS steps.indexOf(x)).
int indexOfStep(const std::vector<Step>& steps, const Step* target) {
  for (std::size_t i = 0; i < steps.size(); i++)
    if (&steps[i] == target) return static_cast<int>(i);
  return -1;
}

// compile.ts:359-518 — classifyLoop. Classify a successfully closed walk. Fills
// info.loop/role/hx or pushes fatal errors.
void classifyLoop(LoopInfo& info, std::vector<std::string>& fatal) {
  const PartNode& comp = *info.comp;
  const std::vector<Step>& steps = info.steps;
  const std::string loopName = "The " + partName(comp) + " loop";
  const std::size_t before = fatal.size();

  // compile.ts:365-376 — rejecters / expansions / absorbers (filters preserve step order).
  std::vector<const Step*> rejecters;
  for (const auto& s : steps) {
    const PartKind k = kindOf(s.node->data);
    if (k == PartKind::Condenser || (k == PartKind::Cascadehx && s.inHandle == "hot-in"))
      rejecters.push_back(&s);
  }
  std::vector<const Step*> expansions;
  for (const auto& s : steps) {
    if (isExpansionKind(kindOf(s.node->data))) expansions.push_back(&s);
  }
  std::vector<const Step*> absorbers;
  for (const auto& s : steps) {
    const PartKind k = kindOf(s.node->data);
    if (k == PartKind::Evaporator || k == PartKind::Coldplate ||
        (k == PartKind::Cascadehx && s.inHandle == "cold-in"))
      absorbers.push_back(&s);
  }

  // compile.ts:378-404 — count checks.
  if (rejecters.empty()) {
    fatal.push_back(
        loopName +
        " has no heat rejection — the compressor must discharge into a condenser (or into "
        "the cascade HX hot side for a low stage).");
  } else if (rejecters.size() > 1) {
    std::string names;
    for (std::size_t i = 0; i < rejecters.size(); i++) {
      if (i > 0) names += ", ";
      names += partName(*rejecters[i]->node);
    }
    fatal.push_back(loopName + " has " + std::to_string(rejecters.size()) +
                    " heat-rejection stages (" + names + ") — exactly one is allowed.");
  }
  if (expansions.empty()) {
    fatal.push_back(
        loopName +
        " has no expansion device — add a TXV or cap tube between the condenser and the "
        "evaporator.");
  } else if (expansions.size() > 1) {
    std::string names;
    for (std::size_t i = 0; i < expansions.size(); i++) {
      if (i > 0) names += ", ";
      names += partName(*expansions[i]->node);
    }
    fatal.push_back(loopName + " has " + std::to_string(expansions.size()) +
                    " expansion devices (" + names + ") — exactly one is allowed.");
  }
  if (absorbers.empty()) {
    fatal.push_back(
        loopName +
        " has no heat absorber — add an evaporator or cold plate (or feed the cascade HX "
        "cold side for a high stage).");
  } else if (absorbers.size() > 1) {
    std::string names;
    for (std::size_t i = 0; i < absorbers.size(); i++) {
      if (i > 0) names += ", ";
      names += partName(*absorbers[i]->node);
    }
    fatal.push_back(loopName + " has " + std::to_string(absorbers.size()) +
                    " heat absorbers (" + names + ") — exactly one is allowed.");
  }
  if (fatal.size() > before) return;

  // compile.ts:407-419 — order check.
  const Step* rej = rejecters[0];
  const Step* exp = expansions[0];
  const Step* abs = absorbers[0];

  const int iRej = indexOfStep(steps, rej);
  const int iExp = indexOfStep(steps, exp);
  const int iAbs = indexOfStep(steps, abs);
  if (!(iRej < iExp && iExp < iAbs)) {
    fatal.push_back(
        loopName +
        " is plumbed in the wrong order — flow must run compressor → condenser (or "
        "cascade HX hot side) → expansion device → evaporator (or cold plate / cascade "
        "HX cold side) → compressor.");
    return;
  }
  // compile.ts:420-425 — both sides of the cascade HX in one loop.
  if (kindOf(rej->node->data) == PartKind::Cascadehx &&
      kindOf(abs->node->data) == PartKind::Cascadehx) {
    fatal.push_back(
        loopName +
        " uses the cascade HX for both heat rejection and heat absorption — a loop may only "
        "use one side of it.");
    return;
  }

  // compile.ts:427-439 — compressor param validation.
  const CompressorData& c = std::get<CompressorData>(comp.data);
  if (c.refrigerant.empty()) {
    fatal.push_back(partName(comp) + " has no refrigerant selected.");
    return;
  }
  if (!std::isfinite(c.displacement) || c.displacement <= 0) {
    fatal.push_back(partName(comp) + " displacement must be a positive number.");
    return;
  }
  if (!std::isfinite(c.speed) || c.speed <= 0) {
    fatal.push_back(partName(comp) + " speed must be a positive number.");
    return;
  }

  // compile.ts:441-460 — LoopSpec assembly.
  LoopSpec loop;
  loop.id = comp.id;
  loop.refrigerant = c.refrigerant;
  loop.compressor = CompressorParams{};
  loop.compressor.displacement = c.displacement;
  loop.compressor.speed = c.speed;
  loop.compressor.etaVolumetric = c.etaVolumetric;
  loop.compressor.etaVolSlope = c.etaVolSlope;  // node double → optional<double> (always set)
  loop.compressor.etaIsentropic = c.etaIsentropic;
  loop.compressor.heatLossFraction = c.heatLossFraction;
  // E4/P3: commanded charge rides the spec in kg (node stores grams); present iff > 0 —
  // the web compile.ts emit-rule mirror (--check-spec parity).
  if (c.refrigerantCharge.has_value() && *c.refrigerantCharge > 0) {
    loop.refrigerantCharge = *c.refrigerantCharge / 1000.0;
  }
  if (kindOf(exp->node->data) == PartKind::Txv) {
    loop.expansion = ExpansionTxv{std::get<TxvData>(exp->node->data).superheat};
  } else {
    const CapTubeData& ct = std::get<CapTubeData>(exp->node->data);
    loop.expansion = ExpansionCapTube{ct.diameter, ct.length, ct.lengthHX};
  }

  // compile.ts:462-495 — role + condenser/evaporator projection.
  LoopRole role = LoopRole::Single;
  const PartNode* hx = nullptr;

  if (kindOf(rej->node->data) == PartKind::Condenser) {
    const CondenserData& d = std::get<CondenserData>(rej->node->data);
    CondenserParams cp;
    cp.UA = d.UA;
    cp.mediumInletT = d.mediumInletT;
    cp.mediumFlowCapacity = d.mediumFlowCapacity;
    cp.subcooling = d.subcooling;
    loop.condenser = cp;
  } else {
    role = LoopRole::Low;
    hx = rej->node;
  }

  if (kindOf(abs->node->data) == PartKind::Evaporator) {
    const EvaporatorData& d = std::get<EvaporatorData>(abs->node->data);
    EvaporatorThermal et;
    et.UA = d.UA;
    et.mediumInletT = d.mediumInletT;
    et.mediumFlowCapacity = d.mediumFlowCapacity;
    loop.evaporator = EvaporatorSpec{et};
  } else if (kindOf(abs->node->data) == PartKind::Coldplate) {
    const ColdPlateData& d = std::get<ColdPlateData>(abs->node->data);
    EvaporatorImposedLoad imposed;
    imposed.Q = d.Q;
    // E4/P4: flooded cycle exit rides the spec iff true (canonical-absent; the web
    // compile.ts emit-rule mirror — --check-spec parity).
    if (d.flooded) imposed.flooded = true;
    loop.evaporator = EvaporatorSpec{imposed};
    // E1: plate-derived evaporator ΔP (Apply-to-loop) rides pass 2's suction term; absent/0
    // keeps the solver's prior behavior byte-identical.
    if (std::isfinite(d.evapDP) && d.evapDP > 0) loop.evapDP = d.evapDP;
  } else {
    role = LoopRole::High;
    hx = abs->node;
  }

  // compile.ts:497-513 — routed-line specs (v2).
  const std::optional<LineSpec> discharge = edgeLine(rej->edge);
  const std::optional<LineSpec> liquid = edgeLine(exp->edge);
  const std::optional<LineSpec> twoPhase = edgeLine(abs->edge);
  const std::optional<LineSpec> suction = edgeLine(info.closingEdge);
  if (discharge || liquid || twoPhase || suction) {
    LoopLines lines;
    if (suction) lines.suction = suction;
    if (discharge) lines.discharge = discharge;
    if (liquid) lines.liquid = liquid;
    if (twoPhase) lines.twoPhase = twoPhase;
    loop.lines = lines;
  }

  info.loop = loop;
  info.role = role;
  info.hx = hx;
  info.trace = {
      {rej->edge, GraphSegmentRole::Discharge},
      {exp->edge, GraphSegmentRole::Liquid},
      {abs->edge, GraphSegmentRole::TwoPhase},
      {info.closingEdge, GraphSegmentRole::Suction},
  };
}

}  // namespace

// compile.ts:38-43 — partName.
std::string partName(const PartNode& node) {
  const std::string label = partLabel(kindOf(node.data));
  // TS: /-(\d+)$/.exec(node.id) — a trailing '-' followed by one or more digits at end of id.
  const std::string& id = node.id;
  std::size_t i = id.size();
  while (i > 0 && id[i - 1] >= '0' && id[i - 1] <= '9') i--;
  const bool hasDigits = i < id.size();
  const bool hasDash = i > 0 && id[i - 1] == '-';
  if (hasDigits && hasDash) {
    return label + " " + id.substr(i);
  }
  return label + " '" + id + "'";
}

// compile.ts:87-327 — compileGraph.
static CompileOutput compileGraphImpl(const std::vector<PartNode>& nodes,
                                      const std::vector<PartEdge>& edges,
                                      GraphCompileTrace* traceOut) {
  if (traceOut != nullptr) traceOut->edgeSegments.clear();
  std::vector<std::string> fatal;
  std::vector<std::string> warnings;

  // compile.ts:91-96
  if (nodes.empty()) {
    CompileOutput out;
    out.spec = std::nullopt;
    out.errors = {"The canvas is empty — add parts from the palette to build a system."};
    return out;
  }

  // compile.ts:98 — nodeById.
  NodeMap nodeById;
  for (const auto& n : nodes) nodeById.items.emplace_back(n.id, &n);

  // compile.ts:100-127 — index edges by handle, validating handle ids and uniqueness.
  EdgeMap outEdges;  // `${source}::${sourceHandle}`
  EdgeMap inEdges;   // `${target}::${targetHandle}`
  for (const auto& e : edges) {
    const PartNode* src = nodeById.get(e.source);
    const PartNode* tgt = nodeById.get(e.target);
    if (src == nullptr || tgt == nullptr) continue;  // dangling edge — ignore
    const std::string sh = sourceHandleOr(e);
    const std::string th = targetHandleOr(e);
    const PartPorts& srcPorts = partPorts(kindOf(src->data));
    const PartPorts& tgtPorts = partPorts(kindOf(tgt->data));
    bool shOk = false;
    for (const auto& o : srcPorts.outputs)
      if (o == sh) shOk = true;
    bool thOk = false;
    for (const auto& in : tgtPorts.inputs)
      if (in == th) thOk = true;
    if (!shOk || !thOk) {
      fatal.push_back("Invalid connection from " + partName(*src) + " ('" + sh + "') to " +
                      partName(*tgt) + " ('" + th + "').");
      continue;
    }
    const std::string sKey = e.source + "::" + sh;
    const std::string tKey = e.target + "::" + th;
    if (outEdges.has(sKey)) {
      // A branching outlet makes the walk ambiguous — hard error.
      fatal.push_back(outletDesc(*src, sh) +
                      " has more than one connection — remove the extra line.");
      continue;
    }
    outEdges.set(sKey, &e);
    // Multiple feeds into one inlet are allowed here: the walks only follow outlets, so this
    // surfaces as either a shared-circuit error or an unused part.
    if (!inEdges.has(tKey)) inEdges.set(tKey, &e);
  }

  // compile.ts:129-137 — compressors present?
  std::vector<const PartNode*> compressors;
  for (const auto& n : nodes)
    if (kindOf(n.data) == PartKind::Compressor) compressors.push_back(&n);
  if (compressors.empty()) {
    CompileOutput out;
    out.spec = std::nullopt;
    out.errors = {"No compressor on the canvas — every refrigeration loop needs exactly "
                  "one. Parts present: " +
                  countParts(nodes) + "."};
    return out;
  }

  // compile.ts:139-146 — wired compressors.
  auto isWired = [&](const PartNode& c) {
    return outEdges.has(c.id + "::out") || inEdges.has(c.id + "::in");
  };
  std::vector<const PartNode*> wired;
  for (const PartNode* c : compressors)
    if (isWired(*c)) wired.push_back(c);
  if (wired.empty()) {
    for (const PartNode* c : compressors)
      fatal.push_back(partName(*c) + " discharge line is not connected.");
    CompileOutput out;
    out.spec = std::nullopt;
    out.errors = fatal;
    return out;
  }

  // compile.ts:148-203 — forward walk from each wired compressor.
  std::vector<LoopInfo> infos;
  for (const PartNode* comp : wired) {
    std::vector<Step> steps;
    const PartEdge* closingEdge = nullptr;
    const PartNode* cur = comp;
    std::string outHandle = "out";
    bool failed = false;
    for (int guard = 0;; guard++) {
      const PartEdge* edge = outEdges.get(cur->id + "::" + outHandle);
      if (edge == nullptr) {
        fatal.push_back(cur == comp
                            ? partName(*comp) + " discharge line is not connected."
                            : outletDesc(*cur, outHandle) + " is not connected.");
        failed = true;
        break;
      }
      const PartNode* next = nodeById.get(edge->target);
      if (next == nullptr) {
        fatal.push_back("A line from " + partName(*cur) +
                        " leads to a part that no longer exists.");
        failed = true;
        break;
      }
      const std::string th = targetHandleOr(*edge);
      if (next->id == comp->id) {
        closingEdge = edge;  // suction line back into the compressor
        break;               // loop closed
      }
      if (kindOf(next->data) == PartKind::Compressor) {
        fatal.push_back("The loop starting at " + partName(*comp) + " runs into " +
                        partName(*next) +
                        " — each loop must contain exactly one compressor.");
        failed = true;
        break;
      }
      bool revisit = false;
      for (const auto& s : steps) {
        if (s.node->id == next->id &&
            (kindOf(next->data) != PartKind::Cascadehx || s.inHandle == th)) {
          revisit = true;
          break;
        }
      }
      if (revisit || guard > static_cast<int>(nodes.size()) + 1) {
        fatal.push_back("The loop starting at " + partName(*comp) + " passes through " +
                        partName(*next) +
                        " more than once without returning to the compressor.");
        failed = true;
        break;
      }
      steps.push_back(Step{next, th, edge});
      cur = next;
      outHandle = kindOf(next->data) == PartKind::Cascadehx
                      ? (th == "hot-in" ? "hot-out" : "cold-out")
                      : "out";
    }
    LoopInfo info;
    info.comp = comp;
    info.steps = std::move(steps);
    info.closingEdge = closingEdge;
    if (!failed) classifyLoop(info, fatal);
    infos.push_back(std::move(info));
  }

  // compile.ts:205-224 — two loops must never share plain (non-cascade) parts.
  UsedByMap usedBy;
  StringSet reportedPairs;
  for (const auto& info : infos) {
    for (const auto& s : info.steps) {
      if (kindOf(s.node->data) == PartKind::Cascadehx) continue;
      const PartNode* prev = usedBy.get(s.node->id);
      if (prev != nullptr && prev->id != info.comp->id) {
        const std::string pair = prev->id + "|" + info.comp->id;
        if (!reportedPairs.has(pair)) {
          reportedPairs.add(pair);
          fatal.push_back("Two loops share the same refrigerant circuit: " + partName(*s.node) +
                          " belongs to both the " + partName(*prev) + " loop and the " +
                          partName(*info.comp) + " loop.");
        }
      } else {
        usedBy.set(s.node->id, info.comp);
      }
    }
  }

  // compile.ts:226-247 — cascade HX port-feed rules.
  for (const auto& hx : nodes) {
    if (kindOf(hx.data) != PartKind::Cascadehx) continue;
    const PartEdge* hotFeed = inEdges.get(hx.id + "::hot-in");
    if (hotFeed != nullptr) {
      const PartNode* src = nodeById.get(hotFeed->source);
      if (src != nullptr && kindOf(src->data) != PartKind::Compressor) {
        fatal.push_back("Cascade HX hot side must be fed by a compressor — " + partName(hx) +
                        " hot inlet is fed by " + partName(*src) + ".");
      }
    }
    const PartEdge* coldFeed = inEdges.get(hx.id + "::cold-in");
    if (coldFeed != nullptr) {
      const PartNode* src = nodeById.get(coldFeed->source);
      if (src != nullptr && !isExpansionKind(kindOf(src->data))) {
        fatal.push_back(
            "Cascade HX cold side must be fed by an expansion device (TXV or cap tube) — " +
            partName(hx) + " cold inlet is fed by " + partName(*src) + ".");
      }
    }
  }

  // compile.ts:249-311 — system assembly.
  std::optional<SystemSpec> spec = std::nullopt;
  if (fatal.empty()) {
    std::vector<const LoopInfo*> valid;
    for (const auto& i : infos)
      if (i.loop.has_value()) valid.push_back(&i);
    std::vector<const LoopInfo*> lows;
    std::vector<const LoopInfo*> highs;
    std::vector<const LoopInfo*> singles;
    for (const LoopInfo* i : valid) {
      if (i->role == LoopRole::Low) lows.push_back(i);
      if (i->role == LoopRole::High) highs.push_back(i);
      if (i->role == LoopRole::Single) singles.push_back(i);
    }

    if (valid.size() == 1) {
      const LoopInfo* only = valid[0];
      if (only->role == LoopRole::Single) {
        SystemSpec s;
        s.kind = SystemKind::Single;
        s.loops = {*only->loop};
        spec = s;
      } else if (only->role == LoopRole::Low) {
        fatal.push_back(
            partName(*only->hx) +
            " cold side is not part of any loop — a cascade needs a high-stage loop "
            "(compressor → condenser → expansion device → cascade HX cold side).");
      } else {
        fatal.push_back(
            partName(*only->hx) +
            " hot side is not part of any loop — a cascade needs a low-stage loop "
            "(compressor → cascade HX hot side → expansion device → evaporator or "
            "cold plate).");
      }
    } else if (valid.size() == 2) {
      if (lows.size() == 1 && highs.size() == 1) {
        const LoopInfo* lo = lows[0];
        const LoopInfo* hi = highs[0];
        if (lo->hx->id != hi->hx->id) {
          fatal.push_back("The low stage (" + partName(*lo->comp) + ") and the high stage (" +
                          partName(*hi->comp) +
                          ") use two different cascade HXs — both loops must share the same "
                          "one.");
        } else {
          SystemSpec s;
          s.kind = SystemKind::Cascade;
          s.loops = {*lo->loop, *hi->loop};
          s.cascadeHX = CascadeHXSpec{std::get<CascadeHxData>(lo->hx->data).UA};
          spec = s;
        }
      } else if (singles.size() == 2) {
        fatal.push_back(
            "Two independent single-stage loops found — Cryo Studio simulates one system at "
            "a time. Couple them through a cascade HX or remove one loop.");
      } else if (lows.size() == 2) {
        fatal.push_back(
            "Both loops reject heat into a cascade HX hot side — a cascade needs one "
            "high-stage loop on the cold side (compressor → condenser → expansion "
            "device → cascade HX cold side).");
      } else if (highs.size() == 2) {
        fatal.push_back(
            "Both loops absorb heat from a cascade HX cold side — a cascade needs one "
            "low-stage loop on the hot side (compressor → cascade HX hot side → "
            "expansion device → evaporator or cold plate).");
      } else {
        const LoopInfo* cas = !lows.empty() ? lows[0] : highs[0];
        const LoopInfo* single = singles[0];
        const std::string missingSide = cas->role == LoopRole::Low ? "cold" : "hot";
        fatal.push_back("Found one complete single-stage loop (" + partName(*single->comp) +
                        ") and one cascade " +
                        (cas->role == LoopRole::Low ? std::string("low") : std::string("high")) +
                        "-stage loop (" + partName(*cas->comp) + "), but the " +
                        partName(*cas->hx) + " " + missingSide +
                        " side is not connected into a loop.");
      }
    } else if (valid.size() > 2) {
      fatal.push_back(
          "Only single-stage and two-stage cascade systems are supported — found " +
          std::to_string(valid.size()) + " compressor loops.");
    }
    // valid.length === 0 with no fatal cannot happen: every failed walk/classify pushed a fatal.
  }

  // compile.ts:313-323 — orphan (unused) parts — warning level.
  StringSet used;
  for (const auto& info : infos) {
    used.add(info.comp->id);
    for (const auto& s : info.steps) used.add(s.node->id);
  }
  for (const auto& n : nodes) {
    if (!used.has(n.id)) {
      warnings.push_back("Unused part: " + partName(n) +
                         " is not connected to the refrigerant circuit.");
    }
  }

  // compile.ts:325-326
  if (!fatal.empty()) {
    CompileOutput out;
    out.spec = std::nullopt;
    out.errors = fatal;
    for (const auto& w : warnings) out.errors.push_back(w);
    return out;
  }
  if (traceOut != nullptr) {
    for (const LoopInfo& info : infos) {
      for (const auto& [edge, segment] : info.trace) {
        if (edge != nullptr) {
          traceOut->edgeSegments.emplace_back(
              edge->id, GraphEdgeSegment{info.comp->id, segment});
        }
      }
    }
  }
  CompileOutput out;
  out.spec = spec;
  out.errors = warnings;
  return out;
}

CompileOutput compileGraph(const std::vector<PartNode>& nodes,
                           const std::vector<PartEdge>& edges) {
  return compileGraphImpl(nodes, edges, nullptr);
}

CompileGraphTraceResult compileGraphWithTrace(const std::vector<PartNode>& nodes,
                                              const std::vector<PartEdge>& edges) {
  CompileGraphTraceResult result;
  result.output = compileGraphImpl(nodes, edges, &result.trace);
  return result;
}

// E18 2E.8 (native only; compile.ts has no counterpart): see compile.hpp.
CompileOutput compileGraphForRun(const std::vector<PartNode>& nodes,
                                 const std::vector<PartEdge>& edges,
                                 const AmbientConditions& ambient) {
  CompileOutput out = compileGraph(nodes, edges);
  if (out.spec.has_value()) out.spec->ambient = ambient;
  return out;
}

}  // namespace cryo::app
