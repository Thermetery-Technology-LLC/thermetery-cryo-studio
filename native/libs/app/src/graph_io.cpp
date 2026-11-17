// ============================================================================================
// graph_io.cpp — DesignFile-document graph reification + patch-back (document-preserving).
// Ports the reification half of src/store/designFile.ts parseDesignFile (node/edge sanitization)
// and the node/edge/ambient shape of serializeDesignFile, plus (N8/W1) the workshop section:
// sanitizeWorkshop (workshopState.ts, silent-drop rules pinned in workshop_state.hpp)
// and patchWorkshop (the two-step sanitize-compare / compare-then-write guard). See
// graph_io.hpp for the DesignFile / graph_io split. The header for DesignFile (typed views +
// document access) is a private core header reached through the cryo_app PRIVATE include path.
// ============================================================================================
#include "graph_io.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>

#include "cryo/app/tubes/gauges.hpp"  // gaugeById (sanitizeWorkshop's unknown-gauge drop)
#include "design_file.hpp"            // cryo::DesignFile (private core header)

namespace cryo::app::graph_io {

using ojson = nlohmann::ordered_json;

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// ---- sanitizeNode field-overlay primitives (designFile.ts sanitizeNode) --------------------

// Finite number, or (for the mediumFlowCapacity key only) +Infinity — the one legitimate
// non-finite value in the graph (fixed-T reservoir). Mirrors the sanitizeNode number guard.
bool acceptableNumber(double v, bool allowPosInf) {
  if (std::isfinite(v)) return true;
  return allowPosInf && std::isinf(v) && v > 0;
}

// Overlay one known numeric field of node.data onto `dst`: keep the default unless the raw
// value is a number of acceptable magnitude. (sanitizeNode: same-primitive-type + finite.)
void overlayNum(const ojson& data, const char* key, double& dst) {
  auto it = data.find(key);
  if (it == data.end() || !it->is_number()) return;  // wrong primitive type ⇒ keep default
  const double v = it->template get<double>();
  const bool allowInf = (std::string(key) == "mediumFlowCapacity");
  if (acceptableNumber(v, allowInf)) dst = v;
}

void overlayBool(const ojson& data, const char* key, bool& dst) {
  auto it = data.find(key);
  if (it != data.end() && it->is_boolean()) dst = it->template get<bool>();
}

void overlayString(const ojson& data, const char* key, std::string& dst) {
  auto it = data.find(key);
  if (it != data.end() && it->is_string()) dst = it->template get<std::string>();
}

// Reify one node's PartData: defaults(kind) overlaid with the known keys present in the raw
// document data object (same-primitive-type, finite except mediumFlowCapacity). The kind is
// trusted — DesignFile::open already rejected unknown kinds.
PartData reifyData(PartKind kind, const ojson& data) {
  PartData pd = defaultPartData(kind);
  switch (kind) {
    case PartKind::Compressor: {
      auto& d = std::get<CompressorData>(pd);
      overlayString(data, "refrigerant", d.refrigerant);
      overlayNum(data, "displacement", d.displacement);
      overlayNum(data, "speed", d.speed);
      overlayNum(data, "etaVolumetric", d.etaVolumetric);
      overlayNum(data, "etaVolSlope", d.etaVolSlope);
      overlayNum(data, "etaIsentropic", d.etaIsentropic);
      overlayNum(data, "heatLossFraction", d.heatLossFraction);
      // E4/P3 commanded charge (grams): canonical-absent — adopt iff finite > 0 (web
      // sanitizeNode mirror; junk/0/negative stays nullopt).
      if (data.contains("refrigerantCharge") && data["refrigerantCharge"].is_number()) {
        const double g = data["refrigerantCharge"].get<double>();
        if (std::isfinite(g) && g > 0) d.refrigerantCharge = g;
      }
      break;
    }
    case PartKind::Condenser: {
      auto& d = std::get<CondenserData>(pd);
      overlayNum(data, "UA", d.UA);
      overlayNum(data, "mediumInletT", d.mediumInletT);
      overlayNum(data, "mediumFlowCapacity", d.mediumFlowCapacity);
      overlayNum(data, "subcooling", d.subcooling);
      // medium is a string union ('air'/'water'); sanitizeNode treats it as a same-type string
      // overlay (any string passes the typeof guard), so an unknown string survives verbatim in
      // the web. We mirror that on the DOCUMENT (patch preserves it); the typed view maps a
      // known string to the enum and falls back to the default otherwise.
      auto mit = data.find("medium");
      if (mit != data.end() && mit->is_string()) {
        if (auto m = condenserMediumFromString(mit->template get<std::string>()); m.has_value())
          d.medium = *m;
      }
      overlayNum(data, "airflow", d.airflow);
      break;
    }
    case PartKind::Evaporator: {
      auto& d = std::get<EvaporatorData>(pd);
      overlayNum(data, "UA", d.UA);
      overlayNum(data, "mediumInletT", d.mediumInletT);
      overlayNum(data, "mediumFlowCapacity", d.mediumFlowCapacity);
      break;
    }
    case PartKind::Coldplate: {
      auto& d = std::get<ColdPlateData>(pd);
      overlayNum(data, "Q", d.Q);
      overlayBool(data, "linkedToPlateLab", d.linkedToPlateLab);
      overlayNum(data, "evapDP", d.evapDP);
      // E4/P4 flooded exit: canonical-absent — adopt iff boolean true (web sanitizeNode
      // mirror: false/junk never persists).
      d.flooded = data.contains("flooded") && data["flooded"].is_boolean() &&
                  data["flooded"].get<bool>();
      break;
    }
    case PartKind::Txv: {
      auto& d = std::get<TxvData>(pd);
      overlayNum(data, "superheat", d.superheat);
      break;
    }
    case PartKind::Captube: {
      auto& d = std::get<CapTubeData>(pd);
      overlayNum(data, "diameter", d.diameter);
      overlayNum(data, "length", d.length);
      // Native-only suction-line heat-exchange length: canonical-absent — adopt iff finite
      // > 0 (refrigerantCharge mirror; junk/0/negative stays nullopt).
      if (data.contains("lengthHX") && data["lengthHX"].is_number()) {
        const double m = data["lengthHX"].get<double>();
        if (std::isfinite(m) && m > 0) d.lengthHX = m;
      }
      break;
    }
    case PartKind::Cascadehx: {
      auto& d = std::get<CascadeHxData>(pd);
      overlayNum(data, "UA", d.UA);
      break;
    }
  }
  return pd;
}

double posComponent(const ojson& pos, const char* key) {
  if (!pos.is_object()) return 0.0;
  auto it = pos.find(key);
  if (it != pos.end() && it->is_number()) {
    const double v = it->template get<double>();
    if (std::isfinite(v)) return v;
  }
  return 0.0;  // sanitizeNode: non-number / non-finite ⇒ 0
}

// ---- patch helpers: compare-then-write to stay byte-lossless on a no-op ---------------------

// Assign a double to a document member ONLY when it differs from the value already stored,
// so an unchanged field keeps its exact source token (an integer 100 stays 100, never 100.0).
// +inf compares equal to +inf (the mediumFlowCapacity reservoir sentinel round-trips).
void writeNumIfChanged(ojson& obj, const char* key, double v) {
  auto it = obj.find(key);
  if (it != obj.end() && it->is_number()) {
    const double cur = it->template get<double>();
    if (cur == v) return;                       // exact match ⇒ leave the source token intact
    if (std::isinf(cur) && std::isinf(v) && (cur > 0) == (v > 0)) return;  // inf sentinel
  }
  obj[key] = v;
}

void writeBoolIfChanged(ojson& obj, const char* key, bool v) {
  auto it = obj.find(key);
  if (it != obj.end() && it->is_boolean() && it->template get<bool>() == v) return;
  obj[key] = v;
}

void writeStringIfChanged(ojson& obj, const char* key, const std::string& v) {
  auto it = obj.find(key);
  if (it != obj.end() && it->is_string() && it->template get<std::string>() == v) return;
  obj[key] = v;
}

// Build an ordered_json LineSpec subtree in the web/adapter key order
// (length, innerDiameter, bendCount, totalBendAngle?, heatGain?, segments?). Optionals are
// emitted only when present (absent ⇔ key absent).
ojson lineToOjson(const LineSpec& line) {
  ojson j = ojson::object();
  j["length"] = line.length;
  j["innerDiameter"] = line.innerDiameter;
  j["bendCount"] = line.bendCount;
  if (line.totalBendAngle.has_value()) j["totalBendAngle"] = *line.totalBendAngle;
  if (line.heatGain.has_value()) j["heatGain"] = *line.heatGain;
  if (line.segments.has_value()) {
    ojson segs = ojson::array();
    for (const auto& s : *line.segments) {
      ojson sj = ojson::object();
      sj["length"] = s.length;
      sj["innerDiameter"] = s.innerDiameter;
      sj["bendCount"] = s.bendCount;
      if (s.totalBendAngle.has_value()) sj["totalBendAngle"] = *s.totalBendAngle;
      if (s.heatGain.has_value()) sj["heatGain"] = *s.heatGain;
      segs.push_back(std::move(sj));
    }
    j["segments"] = std::move(segs);
  }
  return j;
}

// Exact structural equality of a document line subtree vs a LineSpec, so an unchanged edge
// line is never rewritten (its source tokens survive). Compares only the modelled keys.
bool lineMatchesDoc(const ojson& docLine, const LineSpec& line) {
  return docLine == lineToOjson(line);
}

}  // namespace

// ---- exported builders (declared in graph_io.hpp; shared with graphKey and 1B) -------------

// Build a fresh document node object with the web key order: {id, type, position, data}.
// data starts with `kind`, then the per-kind fields in defaultPartData order. Used only for
// APPENDED nodes (existing ones are patched in place).
ojson buildNodeObject(const PartNode& n) {
  ojson node = ojson::object();
  node["id"] = n.id;
  node["type"] = std::string(toString(kindOf(n.data)));
  ojson pos = ojson::object();
  pos["x"] = n.position.x;
  pos["y"] = n.position.y;
  node["position"] = std::move(pos);
  ojson data = ojson::object();
  data["kind"] = std::string(toString(kindOf(n.data)));
  std::visit(
      [&](const auto& d) {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, CompressorData>) {
          data["refrigerant"] = d.refrigerant;
          data["displacement"] = d.displacement;
          data["speed"] = d.speed;
          data["etaVolumetric"] = d.etaVolumetric;
          data["etaVolSlope"] = d.etaVolSlope;
          data["etaIsentropic"] = d.etaIsentropic;
          data["heatLossFraction"] = d.heatLossFraction;
          // E4/P3 commanded charge: emitted iff set (canonical-absent).
          if (d.refrigerantCharge.has_value()) data["refrigerantCharge"] = *d.refrigerantCharge;
        } else if constexpr (std::is_same_v<T, CondenserData>) {
          data["UA"] = d.UA;
          data["mediumInletT"] = d.mediumInletT;
          data["mediumFlowCapacity"] = d.mediumFlowCapacity;  // +inf encoded on save()
          data["subcooling"] = d.subcooling;
          data["medium"] = std::string(toString(d.medium));
          data["airflow"] = d.airflow;
        } else if constexpr (std::is_same_v<T, EvaporatorData>) {
          data["UA"] = d.UA;
          data["mediumInletT"] = d.mediumInletT;
          data["mediumFlowCapacity"] = d.mediumFlowCapacity;
        } else if constexpr (std::is_same_v<T, ColdPlateData>) {
          data["Q"] = d.Q;
          data["linkedToPlateLab"] = d.linkedToPlateLab;
          data["evapDP"] = d.evapDP;
          // E4/P4 flooded exit: emitted iff true (canonical-absent).
          if (d.flooded) data["flooded"] = true;
        } else if constexpr (std::is_same_v<T, TxvData>) {
          data["superheat"] = d.superheat;
        } else if constexpr (std::is_same_v<T, CapTubeData>) {
          data["diameter"] = d.diameter;
          data["length"] = d.length;
          // Native-only HX length: emitted iff set (canonical-absent).
          if (d.lengthHX.has_value()) data["lengthHX"] = *d.lengthHX;
        } else if constexpr (std::is_same_v<T, CascadeHxData>) {
          data["UA"] = d.UA;
        }
      },
      n.data);
  node["data"] = std::move(data);
  return node;
}

namespace {

// Patch the modelled fields of an EXISTING document node object in place (id/type untouched;
// unknown data/node keys preserved). position.x/y and the per-kind data fields are
// compare-then-written so an unchanged node leaves the document byte-identical.
void patchNodeObject(ojson& node, const PartNode& n) {
  // position (create the object if the source lacked it — should not happen post-sanitize).
  if (!node.contains("position") || !node["position"].is_object())
    node["position"] = ojson::object();
  writeNumIfChanged(node["position"], "x", n.position.x);
  writeNumIfChanged(node["position"], "y", n.position.y);

  if (!node.contains("data") || !node["data"].is_object()) node["data"] = ojson::object();
  ojson& data = node["data"];
  std::visit(
      [&](const auto& d) {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, CompressorData>) {
          writeStringIfChanged(data, "refrigerant", d.refrigerant);
          writeNumIfChanged(data, "displacement", d.displacement);
          writeNumIfChanged(data, "speed", d.speed);
          writeNumIfChanged(data, "etaVolumetric", d.etaVolumetric);
          writeNumIfChanged(data, "etaVolSlope", d.etaVolSlope);
          writeNumIfChanged(data, "etaIsentropic", d.etaIsentropic);
          writeNumIfChanged(data, "heatLossFraction", d.heatLossFraction);
          // E4/P3 commanded charge: set ⇒ write-if-changed; cleared/unadopted ⇒ ERASE the
          // doc key (web parity: sanitizeNode drops junk/0/negative on open and serialize
          // omits it, so the key vanishes through a web open→save too; a stale doc value
          // must not survive a native clear).
          if (d.refrigerantCharge.has_value()) {
            writeNumIfChanged(data, "refrigerantCharge", *d.refrigerantCharge);
          } else if (data.contains("refrigerantCharge")) {
            data.erase("refrigerantCharge");
          }
        } else if constexpr (std::is_same_v<T, CondenserData>) {
          writeNumIfChanged(data, "UA", d.UA);
          writeNumIfChanged(data, "mediumInletT", d.mediumInletT);
          writeNumIfChanged(data, "mediumFlowCapacity", d.mediumFlowCapacity);
          writeNumIfChanged(data, "subcooling", d.subcooling);
          writeStringIfChanged(data, "medium", std::string(toString(d.medium)));
          writeNumIfChanged(data, "airflow", d.airflow);
        } else if constexpr (std::is_same_v<T, EvaporatorData>) {
          writeNumIfChanged(data, "UA", d.UA);
          writeNumIfChanged(data, "mediumInletT", d.mediumInletT);
          writeNumIfChanged(data, "mediumFlowCapacity", d.mediumFlowCapacity);
        } else if constexpr (std::is_same_v<T, ColdPlateData>) {
          writeNumIfChanged(data, "Q", d.Q);
          writeBoolIfChanged(data, "linkedToPlateLab", d.linkedToPlateLab);
          writeNumIfChanged(data, "evapDP", d.evapDP);
          // E4/P4 flooded exit: true ⇒ write-if-changed; false ⇒ ERASE the doc key (web
          // drop-on-open parity — the canonical form of false is an ABSENT key).
          if (d.flooded) {
            writeBoolIfChanged(data, "flooded", true);
          } else if (data.contains("flooded")) {
            data.erase("flooded");
          }
        } else if constexpr (std::is_same_v<T, TxvData>) {
          writeNumIfChanged(data, "superheat", d.superheat);
        } else if constexpr (std::is_same_v<T, CapTubeData>) {
          writeNumIfChanged(data, "diameter", d.diameter);
          writeNumIfChanged(data, "length", d.length);
          // Native-only HX length: set ⇒ write-if-changed; cleared/unadopted ⇒ ERASE the doc
          // key, so a stale value cannot survive a native clear (refrigerantCharge mirror).
          if (d.lengthHX.has_value()) {
            writeNumIfChanged(data, "lengthHX", *d.lengthHX);
          } else if (data.contains("lengthHX")) {
            data.erase("lengthHX");
          }
        } else if constexpr (std::is_same_v<T, CascadeHxData>) {
          writeNumIfChanged(data, "UA", d.UA);
        }
      },
      n.data);
}

}  // namespace

// Build a fresh document edge object with the web key order:
// {id, source, sourceHandle?, target, targetHandle?, [data]}. sourceHandle/targetHandle are
// emitted only when the PartEdge carries them (absent ⇔ key absent, defaults applied at use
// time). A line is written under data.line. Used only for APPENDED edges.
ojson buildEdgeObject(const PartEdge& e) {
  ojson edge = ojson::object();
  edge["id"] = e.id;
  edge["source"] = e.source;
  if (e.sourceHandle.has_value()) edge["sourceHandle"] = *e.sourceHandle;
  edge["target"] = e.target;
  if (e.targetHandle.has_value()) edge["targetHandle"] = *e.targetHandle;
  if (e.line.has_value()) {
    ojson data = ojson::object();
    data["line"] = lineToOjson(*e.line);
    edge["data"] = std::move(data);
  }
  return edge;
}

namespace {

// Patch an EXISTING document edge object in place: source/target/handles compare-then-written,
// and the line <-> data.line mapping applied (add/replace/remove data.line per PartEdge.line).
// Unknown edge/data keys are preserved.
void patchEdgeObject(ojson& edge, const PartEdge& e) {
  writeStringIfChanged(edge, "source", e.source);
  writeStringIfChanged(edge, "target", e.target);
  // Handles: present-optional. When absent on the PartEdge, remove any doc key (they were
  // reified present-only, so a round-trip preserves the original presence). When present,
  // compare-then-write.
  if (e.sourceHandle.has_value()) writeStringIfChanged(edge, "sourceHandle", *e.sourceHandle);
  else if (edge.contains("sourceHandle")) edge.erase("sourceHandle");
  if (e.targetHandle.has_value()) writeStringIfChanged(edge, "targetHandle", *e.targetHandle);
  else if (edge.contains("targetHandle")) edge.erase("targetHandle");

  // line <-> data.line mapping.
  const bool hasDataObj = edge.contains("data") && edge["data"].is_object();
  if (e.line.has_value()) {
    if (!hasDataObj) edge["data"] = ojson::object();
    ojson& data = edge["data"];
    auto lit = data.find("line");
    if (lit == data.end() || !lit->is_object() || !lineMatchesDoc(*lit, *e.line)) {
      data["line"] = lineToOjson(*e.line);  // add or replace only on real change
    }
  } else if (hasDataObj && edge["data"].contains("line")) {
    edge["data"].erase("line");  // line removed ⇒ drop data.line (preserve any sibling keys)
  }
}

}  // namespace

// --------------------------------------------------------------------------------------------
// graphKey (E17 1A.1) — value key of the builder graph, built from the same builders the save
// path uses for appended objects. Values only: no cache, no revision.
// --------------------------------------------------------------------------------------------
namespace {

// JSON has no spelling for +/-inf or NaN: dump() writes null for all three, so two distinct
// values (a fixed-T reservoir's +inf mediumFlowCapacity, a NaN) would share a key. Spell them.
void spellNonFinite(ojson& obj) {
  for (auto& el : obj.items()) {
    ojson& v = el.value();
    if (v.is_structured()) {
      spellNonFinite(v);
    } else if (v.is_number_float()) {
      const double d = v.template get<double>();
      if (std::isnan(d)) v = "NaN";
      else if (std::isinf(d)) v = d > 0 ? "Infinity" : "-Infinity";
    }
  }
}

}  // namespace

std::string graphKey(const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges,
                     bool includePositions) {
  ojson key = ojson::object();
  ojson ns = ojson::array();
  for (const PartNode& n : nodes) {
    ojson o = buildNodeObject(n);
    if (!includePositions) o.erase("position");
    spellNonFinite(o);
    ns.push_back(std::move(o));
  }
  ojson es = ojson::array();
  for (const PartEdge& e : edges) {
    ojson o = buildEdgeObject(e);
    spellNonFinite(o);
    es.push_back(std::move(o));
  }
  key["nodes"] = std::move(ns);
  key["edges"] = std::move(es);
  return key.dump();
}

// --------------------------------------------------------------------------------------------
// readGraph
// --------------------------------------------------------------------------------------------
ReadResult readGraph(const cryo::DesignFile& df) {
  ReadResult out;
  const ojson& doc = df.document();
  static const ojson kEmptyObj = ojson::object();  // safe fallback for reference binding

  // Nodes: reify each already-validated node. (Kinds/ids were checked by DesignFile::open.)
  if (doc.contains("nodes") && doc["nodes"].is_array()) {
    for (const auto& n : doc["nodes"]) {
      const std::string id = (n.contains("id") && n["id"].is_string())
                                 ? n["id"].template get<std::string>()
                                 : std::string{};
      const ojson& data = (n.contains("data") && n["data"].is_object()) ? n["data"] : kEmptyObj;
      const std::string kindStr = (data.contains("kind") && data["kind"].is_string())
                                      ? data["kind"].template get<std::string>()
                                      : std::string{};
      auto kind = partKindFromString(kindStr);
      if (id.empty() || !kind.has_value()) {
        // Should not occur on an opened document; report defensively rather than fabricate a node.
        out.ok = false;
        out.error = "graph_io.readGraph: node failed reification (open() should have rejected it)";
        return out;
      }
      PartNode node;
      node.id = id;
      const ojson& pos = (n.contains("position")) ? n["position"] : kEmptyObj;
      node.position.x = posComponent(pos, "x");
      node.position.y = posComponent(pos, "y");
      node.data = reifyData(*kind, data);
      out.nodes.push_back(std::move(node));
    }
  }

  // Edges: reify id/source/target/handles; attach the cleaned line from DesignFile::edgeLines()
  // (open() already sanitized + extracted it — do not re-clean here).
  std::unordered_map<std::string, LineSpec> lineById;
  for (const auto& el : df.edgeLines()) lineById.emplace(el.edgeId, el.line);
  if (doc.contains("edges") && doc["edges"].is_array()) {
    for (const auto& e : doc["edges"]) {
      PartEdge edge;
      edge.id = (e.contains("id") && e["id"].is_string()) ? e["id"].template get<std::string>()
                                                          : std::string{};
      edge.source = (e.contains("source") && e["source"].is_string())
                        ? e["source"].template get<std::string>()
                        : std::string{};
      edge.target = (e.contains("target") && e["target"].is_string())
                        ? e["target"].template get<std::string>()
                        : std::string{};
      if (e.contains("sourceHandle") && e["sourceHandle"].is_string())
        edge.sourceHandle = e["sourceHandle"].template get<std::string>();
      if (e.contains("targetHandle") && e["targetHandle"].is_string())
        edge.targetHandle = e["targetHandle"].template get<std::string>();
      if (auto it = lineById.find(edge.id); it != lineById.end()) edge.line = it->second;
      out.edges.push_back(std::move(edge));
    }
  }

  // Ambient (raw): read whatever finite numbers sit in the block; plausibility is app_state's.
  if (doc.contains("ambient") && doc["ambient"].is_object()) {
    const auto& a = doc["ambient"];
    if (a.contains("T") && a["T"].is_number()) {
      const double t = a["T"].template get<double>();
      if (std::isfinite(t)) out.ambient.T = t;
    }
    if (a.contains("relHumidity") && a["relHumidity"].is_number()) {
      const double rh = a["relHumidity"].template get<double>();
      if (std::isfinite(rh)) out.ambient.relHumidity = rh;
    }
  }

  return out;
}

// --------------------------------------------------------------------------------------------
// patchGraph
// --------------------------------------------------------------------------------------------
void patchGraph(cryo::DesignFile& df, const std::vector<PartNode>& nodes,
                const std::vector<PartEdge>& edges) {
  ojson& doc = df.mutableDocument();
  if (!doc.contains("nodes") || !doc["nodes"].is_array()) doc["nodes"] = ojson::array();
  if (!doc.contains("edges") || !doc["edges"].is_array()) doc["edges"] = ojson::array();

  // ---- nodes ----
  // Index existing document node objects by id, in place.
  std::unordered_map<std::string, ojson*> docNodeById;
  for (auto& n : doc["nodes"]) {
    if (n.is_object() && n.contains("id") && n["id"].is_string())
      docNodeById[n["id"].template get<std::string>()] = &n;
  }
  // The desired id set (to erase removed nodes) and the desired ORDER (append new ones at the
  // end, in the order they appear in the vector — matches how addPart pushes to the tail).
  std::unordered_set<std::string> wantNodeIds;
  wantNodeIds.reserve(nodes.size());
  for (const auto& n : nodes) wantNodeIds.insert(n.id);

  // Patch existing, THEN append new — in two separate passes. The pointers in docNodeById alias
  // the elements of doc["nodes"]; appending to that array can reallocate its backing storage and
  // dangle every stored pointer (WP3 use-after-free). Patching every existing node first (no
  // push_back yet) keeps those pointers valid for the whole pass; the append pass touches no
  // stored pointer (docNodeById.find only reads keys). The observable result is identical to the
  // single interleaved loop — existing objects stay at their document positions, new ones append
  // at the tail in vector order (matching addPart's tail push).
  for (const auto& n : nodes) {
    auto it = docNodeById.find(n.id);
    if (it != docNodeById.end()) patchNodeObject(*it->second, n);
  }
  for (const auto& n : nodes) {
    if (docNodeById.find(n.id) == docNodeById.end()) doc["nodes"].push_back(buildNodeObject(n));
  }
  // Erase document nodes whose id is no longer wanted (preserve the order of the survivors).
  {
    ojson kept = ojson::array();
    for (auto& n : doc["nodes"]) {
      if (n.is_object() && n.contains("id") && n["id"].is_string() &&
          wantNodeIds.count(n["id"].template get<std::string>()) == 0) {
        continue;  // removed
      }
      kept.push_back(std::move(n));
    }
    doc["nodes"] = std::move(kept);
  }

  // ---- edges ----
  std::unordered_map<std::string, ojson*> docEdgeById;
  for (auto& e : doc["edges"]) {
    if (e.is_object() && e.contains("id") && e["id"].is_string())
      docEdgeById[e["id"].template get<std::string>()] = &e;
  }
  std::unordered_set<std::string> wantEdgeIds;
  wantEdgeIds.reserve(edges.size());
  for (const auto& e : edges) wantEdgeIds.insert(e.id);

  // Same two-pass discipline as nodes: patch existing edges (pointers into doc["edges"] stay
  // valid) before any append reallocates the array and dangles them (WP3 use-after-free).
  for (const auto& e : edges) {
    auto it = docEdgeById.find(e.id);
    if (it != docEdgeById.end()) patchEdgeObject(*it->second, e);
  }
  for (const auto& e : edges) {
    if (docEdgeById.find(e.id) == docEdgeById.end()) doc["edges"].push_back(buildEdgeObject(e));
  }
  {
    ojson kept = ojson::array();
    for (auto& e : doc["edges"]) {
      if (e.is_object() && e.contains("id") && e["id"].is_string() &&
          wantEdgeIds.count(e["id"].template get<std::string>()) == 0) {
        continue;
      }
      kept.push_back(std::move(e));
    }
    doc["edges"] = std::move(kept);
  }
}

// --------------------------------------------------------------------------------------------
// patchAmbient
// --------------------------------------------------------------------------------------------
void patchAmbient(cryo::DesignFile& df, double T, double relHumidity) {
  ojson& doc = df.mutableDocument();
  if (!doc.contains("ambient") || !doc["ambient"].is_object()) doc["ambient"] = ojson::object();
  ojson& a = doc["ambient"];
  writeNumIfChanged(a, "T", T);
  writeNumIfChanged(a, "relHumidity", relHumidity);
}

// --------------------------------------------------------------------------------------------
// sanitizeWorkshop (workshopState.ts; rules byte-pinned in workshop_state.hpp)
// --------------------------------------------------------------------------------------------

namespace {

// isVec3 (workshopState.ts): length-3 array, every component a finite number. JSON
// booleans are not numbers on either side (JS typeof true !== 'number'; is_number() excludes
// them too).
bool isVec3(const ojson& v) {
  if (!v.is_array() || v.size() != 3) return false;
  for (const auto& c : v) {
    if (!c.is_number() || !std::isfinite(c.template get<double>())) return false;
  }
  return true;
}

// Fresh copy of an isVec3-validated array (web: `[p[0], p[1], p[2]]`).
std::array<double, 3> toVec3(const ojson& v) {
  return {v[0].template get<double>(), v[1].template get<double>(),
          v[2].template get<double>()};
}

}  // namespace

WorkshopFileSection sanitizeWorkshop(const cryo::DesignFile& df,
                                     const std::vector<PartNode>& nodes,
                                     const std::vector<PartEdge>& edges) {
  WorkshopFileSection out;
  const ojson& doc = df.document();
  auto wIt = doc.find("workshop");
  if (wIt == doc.end()) return out;  // v1 file: no workshop key ⇒ empty section
  const ojson& raw = *wIt;
  // Web guard `typeof raw !== 'object' || raw === null` (:204): JSON objects AND arrays are
  // typeof 'object' in JS; every other JSON value yields the empty section. (An array section
  // then fails both member lookups below — find() on a non-object returns end(), exactly the
  // web's `arr.transforms === undefined` — so it comes out empty the same way.)
  if (!raw.is_object() && !raw.is_array()) return out;

  std::unordered_set<std::string> nodeIds;
  nodeIds.reserve(nodes.size());
  for (const PartNode& n : nodes) nodeIds.insert(n.id);
  std::unordered_set<std::string> edgeIds;
  edgeIds.reserve(edges.size());
  for (const PartEdge& e : edges) edgeIds.insert(e.id);

  // transforms (:207-219). items() over an ARRAY subtree yields index-string keys — exactly
  // what JS Object.entries does on an array (typeof [] === 'object' passes the web guard).
  auto tIt = raw.find("transforms");
  if (tIt != raw.end() && (tIt->is_object() || tIt->is_array())) {
    for (const auto& el : tIt->items()) {
      const std::string& id = el.key();
      if (nodeIds.count(id) == 0) continue;  // orphan transform
      const ojson& t = el.value();
      // The web gates entries on `typeof t === 'object' && t !== null`; an ARRAY entry passes
      // that but has no position/rotationY member, so is_object() drops the same entries.
      if (!t.is_object()) continue;
      auto pIt = t.find("position");
      if (pIt == t.end() || !isVec3(*pIt)) continue;
      auto rotIt = t.find("rotationY");
      if (rotIt == t.end() || !rotIt->is_number()) continue;
      const double rotationY = rotIt->template get<double>();
      if (!std::isfinite(rotationY)) continue;
      out.transforms.upsert(id, PartTransform{toVec3(*pIt), rotationY});
    }
  }

  // routes (:221-238).
  auto rIt = raw.find("routes");
  if (rIt != raw.end() && (rIt->is_object() || rIt->is_array())) {
    for (const auto& el : rIt->items()) {
      const std::string& id = el.key();
      if (edgeIds.count(id) == 0) continue;  // orphan route
      const ojson& r = el.value();
      if (!r.is_object()) continue;
      auto gIt = r.find("gaugeId");
      if (gIt == r.end() || !gIt->is_string()) continue;
      const std::string gaugeId = gIt->template get<std::string>();
      if (tubes::gaugeById(gaugeId) == nullptr) continue;  // unknown gauge DROPS the route
      auto wpIt = r.find("waypoints");
      if (wpIt == r.end() || !wpIt->is_array()) continue;
      bool allVec3 = true;
      for (const auto& p : *wpIt) {
        if (!isVec3(p)) {
          allVec3 = false;
          break;
        }
      }
      if (!allVec3) continue;
      TubeRoute route;
      route.waypoints.reserve(wpIt->size());
      for (const auto& p : *wpIt) route.waypoints.push_back(toVec3(p));
      route.gaugeId = gaugeId;
      // missing/invalid flag: treat hand-authored waypoints as manual routes (:234-235).
      auto aIt = r.find("autoRouted");
      route.autoRouted = (aIt != r.end() && aIt->is_boolean()) ? aIt->template get<bool>()
                                                               : route.waypoints.empty();
      out.routes.upsert(id, std::move(route));
    }
  }

  return out;
}

// --------------------------------------------------------------------------------------------
// workshopSectionToOjson (E17 1A.1; factored out of patchWorkshop step b, body unchanged)
// --------------------------------------------------------------------------------------------
ojson workshopSectionToOjson(const WorkshopFileSection& section) {
  // Exactly
  // {transforms, routes} in that order, records in state insertion order, transform objects
  // {position, rotationY}, route objects {waypoints, gaugeId, autoRouted}.
  ojson transforms = ojson::object();
  for (const auto& [id, t] : section.transforms) {
    ojson obj = ojson::object();
    obj["position"] = ojson::array({t.position[0], t.position[1], t.position[2]});
    obj["rotationY"] = t.rotationY;
    transforms[id] = std::move(obj);
  }
  ojson routes = ojson::object();
  for (const auto& [id, r] : section.routes) {
    ojson obj = ojson::object();
    ojson waypoints = ojson::array();
    for (const auto& p : r.waypoints) waypoints.push_back(ojson::array({p[0], p[1], p[2]}));
    obj["waypoints"] = std::move(waypoints);
    obj["gaugeId"] = r.gaugeId;
    obj["autoRouted"] = r.autoRouted;
    routes[id] = std::move(obj);
  }
  ojson desired = ojson::object();
  desired["transforms"] = std::move(transforms);
  desired["routes"] = std::move(routes);
  return desired;
}

// --------------------------------------------------------------------------------------------
// patchWorkshop (two-step guard pinned in workshop_state.hpp)
// --------------------------------------------------------------------------------------------
void patchWorkshop(cryo::DesignFile& df, const WorkshopFileSection& section,
                   const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges) {
  // (a) Reify-compare guard: when the document's CURRENT workshop subtree already sanitizes
  // to exactly `section`, leave the subtree completely untouched. Unvisited designs stay
  // byte-identical INCLUDING malformed junk the sanitizer would drop (the
  // design_roundtrip_test fixture) — a recorded deviation from the web, which re-emits the
  // sanitized store on every save; the junk still drops the moment the state actually
  // changes (step b below), which is web parity for every edited file.
  if (sanitizeWorkshop(df, nodes, edges) == section) return;

  // (b) Desired subtree in the web serializeDesignFile shape (workshopSectionToOjson).
  ojson desired = workshopSectionToOjson(section);

  // Assign iff different (nlohmann numeric-aware deep compare) so semantically-equal original
  // integer/float tokens survive (the writeNumIfChanged precedent); create the key when
  // absent (appended — an existing key keeps its document position).
  ojson& doc = df.mutableDocument();
  if (!doc.contains("workshop") || doc["workshop"] != desired) {
    doc["workshop"] = std::move(desired);
  }
}

}  // namespace cryo::app::graph_io
