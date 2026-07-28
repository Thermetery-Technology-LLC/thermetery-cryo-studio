// ============================================================================================
// graph_io_test.cpp (labels cpu;app) — byte-stability gates for the document-preserving graph
// reifier (graph_io.hpp). Ports designFile.ts parsing/serialization graph semantics.
//
// For each of the 4 committed builder-graph fixtures:
//   1. NO-OP BYTE GATE: open → readGraph → patchGraph(UNMODIFIED vectors) + patchAmbient(same)
//      → save() must equal save() of a freshly opened untouched document, byte-for-byte. Proves
//      patch-in-place is a true no-op (integer tokens, "Infinity", segments all survive).
//   2. EDIT GATE: add a coldplate node (defaultPartData, fresh id) + connect an edge, patch,
//      save, re-open, readGraph → the additions round-trip; the ORIGINAL nodes' JSON is
//      unchanged (the pre-existing serialization is a prefix-preserved subset of the edited one).
// Then error ownership: malformed node id / unknown kind are rejected by DesignFile::open with
// the EXACT web error strings (that layer owns them — readGraph assumes an opened document).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/graph_types.hpp"
#include "design_file.hpp"
#include "golden.hpp"
#include "graph_io.hpp"

namespace fs = std::filesystem;
using namespace cryo;
using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::validationRoot;

namespace {

std::string readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

const std::vector<std::string> kFixtures = {
    "demo1-r290-chiller.json",
    "demo2-cascade.json",
    "segmented-suction-v4.json",
    "minimal-v1.json",
};

// ---- gate 1: readGraph → patchGraph(unchanged) → save is a byte no-op --------------------
void noopByteGate(const fs::path& designsDir) {
  for (const auto& name : kFixtures) {
    const fs::path path = designsDir / name;
    check(fs::exists(path), "fixture present: " + name, path.string());
    if (!fs::exists(path)) continue;
    const std::string text = readFile(path);

    // Reference: a freshly opened, untouched document's save().
    DesignFile ref;
    auto rr = ref.open(text);
    check(rr.ok, "fixture opens (ref): " + name, rr.error);
    if (!rr.ok) continue;
    const std::string refSaved = ref.save();

    // Subject: open → readGraph → patchGraph with the UNMODIFIED reified vectors + patchAmbient
    // with the raw ambient (or the store default 298.15/0.45 when the file omitted it — that
    // matches the loadDesign rule of keeping the current setting; the fixtures all carry it).
    DesignFile sub;
    auto sr = sub.open(text);
    check(sr.ok, "fixture opens (subject): " + name, sr.error);
    if (!sr.ok) continue;

    auto g = graph_io::readGraph(sub);
    check(g.ok, "readGraph ok: " + name, g.error);
    // Node/edge counts reified must match the sanitized document arrays.
    check(g.nodes.size() == sub.document()["nodes"].size(),
          "readGraph node count matches doc: " + name);
    check(g.edges.size() == sub.document()["edges"].size(),
          "readGraph edge count matches doc: " + name);

    graph_io::patchGraph(sub, g.nodes, g.edges);
    // Only patch ambient when the file actually had one (otherwise leave the block absent so the
    // no-op stays byte-clean). All 4 fixtures except minimal-v1 carry ambient; minimal-v1 has
    // none, so we skip the patch there and the block stays absent.
    if (g.ambient.T.has_value() || g.ambient.relHumidity.has_value()) {
      graph_io::patchAmbient(sub, g.ambient.T.value_or(298.15),
                             g.ambient.relHumidity.value_or(0.45));
    }
    const std::string subSaved = sub.save();

    check(subSaved == refSaved, "no-op patch is byte-lossless: " + name,
          subSaved == refSaved ? "" : "first diff at byte " +
              std::to_string(std::distance(
                  subSaved.begin(),
                  std::mismatch(subSaved.begin(), subSaved.end(), refSaved.begin(),
                                refSaved.begin() + std::min(subSaved.size(), refSaved.size()))
                      .first)));
  }
}

// ---- gate 2: add a node + edge, patch, re-open, additions round-trip; originals intact ----
void editGate(const fs::path& designsDir) {
  for (const auto& name : kFixtures) {
    const fs::path path = designsDir / name;
    if (!fs::exists(path)) continue;
    const std::string text = readFile(path);

    DesignFile df;
    auto r = df.open(text);
    if (!r.ok) {
      fail("edit-gate fixture opens: " + name, r.error);
      continue;
    }
    const std::string before = df.save();

    auto g = graph_io::readGraph(df);
    const size_t origNodeCount = g.nodes.size();
    const size_t origEdgeCount = g.edges.size();
    check(origNodeCount >= 1, "fixture has >=1 node: " + name);

    // Add a new cold-plate node with defaults and a fresh id, then connect an edge from the
    // first existing node to it (out -> in). Mirrors addPart + onConnect appending to the tail.
    const std::string newNodeId = "gio-test-plate-1";
    PartNode added;
    added.id = newNodeId;
    added.position = Vec2{123.0, 456.0};
    added.data = defaultPartData(PartKind::Coldplate);
    g.nodes.push_back(added);

    const std::string srcId = g.nodes.front().id;
    PartEdge addedEdge;
    addedEdge.id = "e" + srcId + ":out-" + newNodeId + ":in";
    addedEdge.source = srcId;
    addedEdge.target = newNodeId;
    addedEdge.sourceHandle = "out";
    addedEdge.targetHandle = "in";
    g.edges.push_back(addedEdge);

    graph_io::patchGraph(df, g.nodes, g.edges);
    const std::string after = df.save();

    // The added objects must appear.
    check(after.find("\"" + newNodeId + "\"") != std::string::npos,
          "edit: new node id present in save: " + name);
    check(after.find("\"" + addedEdge.id + "\"") != std::string::npos,
          "edit: new edge id present in save: " + name);

    // Re-open + reify: the additions round-trip and node/edge counts grew by exactly one.
    DesignFile df2;
    auto r2 = df2.open(after);
    check(r2.ok, "edited file re-opens: " + name, r2.error);
    if (!r2.ok) continue;
    auto g2 = graph_io::readGraph(df2);
    check(g2.nodes.size() == origNodeCount + 1, "edit: node count grew by 1: " + name);
    check(g2.edges.size() == origEdgeCount + 1, "edit: edge count grew by 1: " + name);

    // The added node reifies as a coldplate with the default payload.
    auto nit = std::find_if(g2.nodes.begin(), g2.nodes.end(),
                            [&](const PartNode& n) { return n.id == newNodeId; });
    check(nit != g2.nodes.end() && kindOf(nit->data) == PartKind::Coldplate,
          "edit: added node reifies as coldplate: " + name);
    if (nit != g2.nodes.end() && kindOf(nit->data) == PartKind::Coldplate) {
      const auto& cp = std::get<ColdPlateData>(nit->data);
      check(cp.Q == 400.0 && cp.linkedToPlateLab == true && cp.evapDP == 0.0,
            "edit: added coldplate carries defaultPartData: " + name);
      check(nit->position.x == 123.0 && nit->position.y == 456.0,
            "edit: added node position round-trips: " + name);
    }
    // The added edge reifies with its endpoints/handles.
    auto eit = std::find_if(g2.edges.begin(), g2.edges.end(),
                            [&](const PartEdge& e) { return e.id == addedEdge.id; });
    check(eit != g2.edges.end() && eit->source == srcId && eit->target == newNodeId &&
              eit->sourceHandle == std::optional<std::string>("out") &&
              eit->targetHandle == std::optional<std::string>("in"),
          "edit: added edge reifies with endpoints/handles: " + name);

    // Pre-existing objects survive verbatim: every ORIGINAL node/edge object (matched by id) is
    // structurally identical between the untouched save() and the edited save() — the additions
    // appended new objects at the tail and never rewrote an existing one. (A bare id-substring
    // count would false-positive: the new edge id legitimately embeds the source node id.)
    auto beforeJson = nlohmann::json::parse(before);
    auto afterJson = nlohmann::json::parse(after);
    auto findById = [](const nlohmann::json& arr,
                       const std::string& wantId) -> const nlohmann::json* {
      for (const auto& o : arr)
        if (o.contains("id") && o["id"] == wantId) return &o;
      return nullptr;
    };
    for (const auto& bn : beforeJson["nodes"]) {
      const std::string oid = bn["id"].get<std::string>();
      const nlohmann::json* an = findById(afterJson["nodes"], oid);
      check(an != nullptr && *an == bn,
            "edit: original node object unchanged (" + oid + "): " + name);
    }
    for (const auto& be : beforeJson["edges"]) {
      const std::string oid = be["id"].get<std::string>();
      const nlohmann::json* ae = findById(afterJson["edges"], oid);
      check(ae != nullptr && *ae == be,
            "edit: original edge object unchanged (" + oid + "): " + name);
    }
    // Original objects still lead the arrays (additions appended at the tail), and exactly one
    // node + one edge were added.
    check(afterJson["nodes"].size() == beforeJson["nodes"].size() + 1,
          "edit: exactly one node appended: " + name);
    check(afterJson["edges"].size() == beforeJson["edges"].size() + 1,
          "edit: exactly one edge appended: " + name);
    check(afterJson["nodes"].back()["id"] == newNodeId,
          "edit: new node is last in the array: " + name);
    check(afterJson["edges"].back()["id"] == addedEdge.id,
          "edit: new edge is last in the array: " + name);
  }
}

// ---- error ownership: id/kind rejections live in DesignFile::open (exact web strings) -----
void errorOwnershipGate() {
  // Malformed node id (missing string id) → exact web string, owned by DesignFile::open.
  {
    const std::string bad =
        R"({"version":4,"app":"cryo-studio","nodes":[{"data":{"kind":"compressor"}}],"edges":[]})";
    DesignFile df;
    auto r = df.open(bad);
    check(!r.ok, "malformed node id rejected");
    check(r.error == "Design file node #1 is malformed (missing string id)",
          "exact web string for missing id", r.error);
  }
  // Empty-string id also rejects with the same string.
  {
    const std::string bad =
        R"({"version":4,"app":"cryo-studio","nodes":[{"id":"","data":{"kind":"txv"}}],"edges":[]})";
    DesignFile df;
    auto r = df.open(bad);
    check(!r.ok && r.error == "Design file node #1 is malformed (missing string id)",
          "empty id rejected with exact web string", r.error);
  }
  // Unknown part kind → exact web string naming the id and the quoted kind.
  {
    const std::string bad =
        R"({"version":4,"app":"cryo-studio","nodes":[{"id":"n-7","position":{"x":0,"y":0},"data":{"kind":"reactor"}}],"edges":[]})";
    DesignFile df;
    auto r = df.open(bad);
    check(!r.ok, "unknown kind rejected");
    check(r.error == "Design file node 'n-7' has an unknown part kind ('reactor')",
          "exact web string for unknown kind", r.error);
  }
  // Missing kind (data present, no kind) → the "(missing)" variant.
  {
    const std::string bad =
        R"({"version":4,"app":"cryo-studio","nodes":[{"id":"n-9","data":{}}],"edges":[]})";
    DesignFile df;
    auto r = df.open(bad);
    check(!r.ok && r.error == "Design file node 'n-9' has an unknown part kind (missing)",
          "exact web string for missing kind", r.error);
  }
}

// ---- malformed edge.data is tolerated as an edge without modeled line data ----------------
void primitiveEdgeDataGate() {
  const std::string src =
      R"({"version":5,"app":"cryo-studio","nodes":[)"
      R"({"id":"a","position":{"x":0,"y":0},"data":{"kind":"compressor"}},)"
      R"({"id":"b","position":{"x":1,"y":0},"data":{"kind":"condenser"}}],)"
      R"("edges":[{"id":"e1","source":"a","target":"b","data":7}]})";
  DesignFile df;
  const auto opened = df.open(src);
  check(opened.ok, "primitive edge.data fixture opens", opened.error);
  if (!opened.ok) return;
  auto graph = graph_io::readGraph(df);
  check(graph.ok && graph.edges.size() == 1 && !graph.edges[0].line.has_value(),
        "primitive edge.data reifies as an edge without a modeled line");
  graph_io::patchGraph(df, graph.nodes, graph.edges);
  const auto saved = nlohmann::json::parse(df.save());
  check(saved["edges"][0]["data"] == 7,
        "native document preservation retains the tolerated primitive edge.data subtree");
}

// ---- ambient reification is RAW (no plausibility clamp — that is app_state's job) ---------
void ambientRawGate() {
  // An implausible ambient (T=1000, RH=5) is read raw by readGraph; app_state would reject it.
  const std::string src =
      R"({"version":4,"app":"cryo-studio","nodes":[],"edges":[],"ambient":{"T":1000,"relHumidity":5}})";
  DesignFile df;
  auto r = df.open(src);
  check(r.ok, "ambient fixture opens", r.error);
  if (!r.ok) return;
  auto g = graph_io::readGraph(df);
  check(g.ambient.T.has_value() && *g.ambient.T == 1000.0,
        "readGraph reports raw ambient T (no clamp)");
  check(g.ambient.relHumidity.has_value() && *g.ambient.relHumidity == 5.0,
        "readGraph reports raw ambient RH (no clamp)");
}

// ---- a real edit is applied (compare-then-write actually writes on change) ----------------
void realEditWritesGate() {
  const std::string src =
      R"({"version":4,"app":"cryo-studio","nodes":[{"id":"c","position":{"x":10,"y":20},)"
      R"("data":{"kind":"txv","superheat":7}}],"edges":[]})";
  DesignFile df;
  check(df.open(src).ok, "real-edit fixture opens");
  auto g = graph_io::readGraph(df);
  check(g.nodes.size() == 1, "one node reified");
  // Change superheat and move the node.
  std::get<TxvData>(g.nodes[0].data).superheat = 9.5;
  g.nodes[0].position = Vec2{11.0, 20.0};
  graph_io::patchGraph(df, g.nodes, g.edges);
  const std::string saved = df.save();
  check(saved.find("\"superheat\": 9.5") != std::string::npos, "edited superheat written", saved);
  check(saved.find("\"x\": 11") != std::string::npos, "edited x written");
  // y unchanged (20) must remain the integer token.
  check(saved.find("\"y\": 20") != std::string::npos, "unchanged y keeps integer token");

  // Removing the node erases it from the document.
  graph_io::patchGraph(df, {}, {});
  const std::string emptied = df.save();
  check(emptied.find("\"superheat\"") == std::string::npos, "node removal erased the node");
  auto reparsed = nlohmann::json::parse(emptied);
  check(reparsed["nodes"].is_array() && reparsed["nodes"].empty(), "nodes array emptied");
}

// ---- cap-tube lengthHX: native-only optional key survives a save→open round trip ----------
// The suction-line heat-exchange length is reachable from the inspector, so it MUST persist.
// It is canonical-absent (refrigerantCharge semantics): adopted iff finite > 0, emitted iff
// set, and ERASED from the document when cleared — a design without heat exchange must never
// gain a "lengthHX" key, or --check-spec parity against the web-authored case JSON breaks.
void capTubeLengthHxGate() {
  const std::string src =
      R"({"version":4,"app":"cryo-studio","nodes":[{"id":"ct","position":{"x":0,"y":0},)"
      R"("data":{"kind":"captube","diameter":0.0013,"length":2.5}}],"edges":[]})";

  // 1. Absent in the document ⇒ absent in the reified data, and a no-op patch adds no key.
  {
    DesignFile df;
    check(df.open(src).ok, "lengthHX fixture opens");
    auto g = graph_io::readGraph(df);
    check(g.nodes.size() == 1, "captube node reified");
    const auto& d = std::get<CapTubeData>(g.nodes[0].data);
    check(!d.lengthHX.has_value(), "absent lengthHX reifies to nullopt (adiabatic)");
    graph_io::patchGraph(df, g.nodes, g.edges);
    check(df.save().find("lengthHX") == std::string::npos,
          "unset lengthHX is never written (canonical-absent)", df.save());
  }

  // 2. Set in the UI ⇒ written, and survives save → reopen → readGraph. This is the gate that
  //    fails if graph_io forgets the key: the inspector value would silently reset to 0.
  {
    DesignFile df;
    check(df.open(src).ok, "lengthHX fixture opens (set)");
    auto g = graph_io::readGraph(df);
    std::get<CapTubeData>(g.nodes[0].data).lengthHX = 1.75;
    graph_io::patchGraph(df, g.nodes, g.edges);
    const std::string saved = df.save();
    check(saved.find("\"lengthHX\": 1.75") != std::string::npos, "set lengthHX written", saved);

    DesignFile reopened;
    check(reopened.open(saved).ok, "saved document reopens");
    auto g2 = graph_io::readGraph(reopened);
    const auto& d2 = std::get<CapTubeData>(g2.nodes[0].data);
    check(d2.lengthHX.has_value() && *d2.lengthHX == 1.75,
          "lengthHX round-trips through save → open");
  }

  // 3. Cleared in the UI ⇒ the stale document key is ERASED, not left behind.
  {
    const std::string withHx =
        R"({"version":4,"app":"cryo-studio","nodes":[{"id":"ct","position":{"x":0,"y":0},)"
        R"("data":{"kind":"captube","diameter":0.0013,"length":2.5,"lengthHX":1.2}}],"edges":[]})";
    DesignFile df;
    check(df.open(withHx).ok, "lengthHX-bearing fixture opens");
    auto g = graph_io::readGraph(df);
    const auto& d = std::get<CapTubeData>(g.nodes[0].data);
    check(d.lengthHX.has_value() && *d.lengthHX == 1.2, "document lengthHX is adopted");
    std::get<CapTubeData>(g.nodes[0].data).lengthHX = std::nullopt;
    graph_io::patchGraph(df, g.nodes, g.edges);
    check(df.save().find("lengthHX") == std::string::npos,
          "cleared lengthHX erases the document key", df.save());
  }

  // 4. Junk / zero / negative never adopts (web sanitizeNode mirror).
  for (const char* bad : {"0", "-3", "\"1.5\"", "null"}) {
    const std::string doc =
        std::string(R"({"version":4,"app":"cryo-studio","nodes":[{"id":"ct",)")
        + R"("position":{"x":0,"y":0},"data":{"kind":"captube","diameter":0.0013,)"
        + R"("length":2.5,"lengthHX":)" + bad + R"(}}],"edges":[]})";
    DesignFile df;
    check(df.open(doc).ok, std::string("lengthHX junk fixture opens: ") + bad);
    auto g = graph_io::readGraph(df);
    check(!std::get<CapTubeData>(g.nodes[0].data).lengthHX.has_value(),
          std::string("lengthHX rejects non-positive/non-number: ") + bad);
  }
}

// ---- WP3: appending many nodes/edges must not dangle the in-place patch pointers ------------
// patchGraph indexes the existing document nodes/edges by raw ojson* into doc["nodes"]/["edges"],
// then appends new elements. If a stored pointer is dereferenced AFTER an append reallocates the
// backing array, the patch writes into freed memory and is silently lost (or crashes). This gate
// orders the patch vectors so a MODIFIED existing element trails a large block of NEW elements,
// forcing several reallocations before the existing element is patched: on the buggy code the
// edit lands in the stale buffer and the live document keeps the OLD value; the fix patches the
// live element first, so the new value survives to save().
void reallocUseAfterFreeGate() {
  constexpr int kNew = 128;  // enough appends to force multiple std::vector reallocations

  // ---- nodes ----
  {
    const std::string src =
        R"({"version":4,"app":"cryo-studio","nodes":[)"
        R"({"id":"keepA","position":{"x":0,"y":0},"data":{"kind":"compressor"}},)"
        R"({"id":"keepB","position":{"x":1,"y":0},"data":{"kind":"txv","superheat":7}}],)"
        R"("edges":[]})";
    DesignFile df;
    check(df.open(src).ok, "realloc(nodes): fixture opens");
    auto g = graph_io::readGraph(df);
    check(g.nodes.size() == 2, "realloc(nodes): two existing nodes reified");

    // Build a patch vector: many NEW coldplate nodes first, then the two EXISTING nodes at the
    // tail — keepB with a CHANGED superheat so a lost patch is observable. The existing nodes are
    // patched only after every append has already reallocated the array.
    std::vector<PartNode> patch;
    patch.reserve(kNew + 2);
    for (int i = 0; i < kNew; ++i) {
      PartNode np;
      np.id = "new-node-" + std::to_string(i);
      np.position = Vec2{static_cast<double>(i), 0.0};
      np.data = defaultPartData(PartKind::Coldplate);
      patch.push_back(np);
    }
    PartNode keepA = *std::find_if(g.nodes.begin(), g.nodes.end(),
                                   [](const PartNode& n) { return n.id == "keepA"; });
    PartNode keepB = *std::find_if(g.nodes.begin(), g.nodes.end(),
                                   [](const PartNode& n) { return n.id == "keepB"; });
    std::get<TxvData>(keepB.data).superheat = 42.0;  // the edit that must survive
    patch.push_back(keepA);
    patch.push_back(keepB);

    graph_io::patchGraph(df, patch, {});
    const auto saved = nlohmann::json::parse(df.save());
    check(saved["nodes"].size() == static_cast<size_t>(kNew + 2),
          "realloc(nodes): all appended nodes present");

    auto findNode = [&](const std::string& id) -> const nlohmann::json* {
      for (const auto& n : saved["nodes"])
        if (n.contains("id") && n["id"] == id) return &n;
      return nullptr;
    };
    const nlohmann::json* kb = findNode("keepB");
    check(kb != nullptr, "realloc(nodes): existing node keepB survives");
    // The load-bearing assertion: the trailing existing node's edit landed in the LIVE document
    // (buggy code deref'd a dangling pointer and lost it, leaving superheat == 7).
    check(kb != nullptr && (*kb)["data"]["superheat"] == 42.0,
          "realloc(nodes): trailing existing-node patch survived array reallocation (no UAF)",
          kb ? (*kb)["data"].dump() : std::string("keepB missing"));
    check(findNode("keepA") != nullptr, "realloc(nodes): existing node keepA survives");
  }

  // ---- edges ----
  {
    const std::string src =
        R"({"version":4,"app":"cryo-studio","nodes":[)"
        R"({"id":"a","position":{"x":0,"y":0},"data":{"kind":"compressor"}},)"
        R"({"id":"b","position":{"x":1,"y":0},"data":{"kind":"condenser"}}],)"
        R"("edges":[{"id":"eKeep","source":"a","target":"b","sourceHandle":"out",)"
        R"("targetHandle":"in"}]})";
    DesignFile df;
    check(df.open(src).ok, "realloc(edges): fixture opens");
    auto g = graph_io::readGraph(df);
    check(g.edges.size() == 1, "realloc(edges): one existing edge reified");

    std::vector<PartEdge> patch;
    patch.reserve(kNew + 1);
    for (int i = 0; i < kNew; ++i) {
      PartEdge ne;
      ne.id = "new-edge-" + std::to_string(i);
      ne.source = "a";
      ne.target = "b";
      patch.push_back(ne);
    }
    PartEdge keep = g.edges.front();          // "eKeep"
    keep.targetHandle = std::string("inX");   // the edit that must survive
    patch.push_back(keep);

    graph_io::patchGraph(df, g.nodes, patch);
    const auto saved = nlohmann::json::parse(df.save());
    check(saved["edges"].size() == static_cast<size_t>(kNew + 1),
          "realloc(edges): all appended edges present");
    const nlohmann::json* ek = nullptr;
    for (const auto& e : saved["edges"])
      if (e.contains("id") && e["id"] == "eKeep") ek = &e;
    check(ek != nullptr, "realloc(edges): existing edge eKeep survives");
    check(ek != nullptr && (*ek)["targetHandle"] == "inX",
          "realloc(edges): trailing existing-edge patch survived array reallocation (no UAF)",
          ek ? ek->dump() : std::string("eKeep missing"));
  }
}

void run() {
  const fs::path designsDir = validationRoot() / "designs";
  check(fs::exists(designsDir), "validation/designs exists", designsDir.string());
  noopByteGate(designsDir);
  editGate(designsDir);
  errorOwnershipGate();
  primitiveEdgeDataGate();
  ambientRawGate();
  realEditWritesGate();
  capTubeLengthHxGate();
  reallocUseAfterFreeGate();
}

}  // namespace

int main() {
  try {
    run();
  } catch (const std::exception& e) {
    fail("graph_io_test threw", e.what());
  }
  return exitCode();
}
