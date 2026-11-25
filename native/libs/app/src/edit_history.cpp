// edit_history.cpp — DocumentHistory bookkeeping (E17 spec 1B). Generalised from the
// PlateEditHistory block that lived in app_state.cpp (its trimPlateHistory bounds are kept and
// a budget for the other slices is added). See edit_history.hpp.
#include "edit_history.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <set>
#include <utility>

#include "cryo/app/tubes/routeSync.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "graph_io.hpp"

namespace cryo::app {

namespace {

std::size_t stringBytes(const std::string& s) { return sizeof(std::string) + s.size(); }

std::size_t lineBytes(const std::optional<LineSpec>& line) {
  if (!line) return 0;
  std::size_t bytes = sizeof(LineSpec);
  if (line->segments) bytes += line->segments->size() * sizeof(LineSegment);
  return bytes;
}

template <typename Visit>
void forEachState(const DocumentHistory& h, Visit&& visit) {
  for (const HistoryEntry& e : h.undo) visit(e.snapshot);
  for (const HistoryEntry& e : h.redo) visit(e.snapshot);
}

using ojson = nlohmann::ordered_json;

// The doc companion's subtrees, by top-level key. "plate" (1B.7) is held without the value of
// plate.geometry: see DocSlice.
constexpr const char* kDocKeys[] = {"nodes", "edges", "workshop", "plate"};
constexpr std::size_t kDocParts = std::size(kDocKeys);
constexpr std::size_t kPlatePart = 3;
constexpr const char* kGeometryKey = "geometry";

const std::optional<ojson>& docPart(const DocSlice& s, std::size_t i) {
  return i == 0 ? s.nodes : (i == 1 ? s.edges : (i == 2 ? s.workshop : s.plate));
}
std::optional<ojson>& docPart(DocSlice& s, std::size_t i) {
  return i == 0 ? s.nodes : (i == 1 ? s.edges : (i == 2 ? s.workshop : s.plate));
}

// Byte estimate of one JSON value: the value cells, string payloads and object keys.
std::size_t jsonBytes(const ojson& v) {
  std::size_t bytes = sizeof(ojson);
  if (v.is_string()) {
    bytes += sizeof(std::string) + v.get_ref<const std::string&>().size();
  } else if (v.is_object()) {
    for (auto it = v.begin(); it != v.end(); ++it) bytes += stringBytes(it.key()) + jsonBytes(it.value());
  } else if (v.is_array()) {
    for (const ojson& e : v) bytes += jsonBytes(e);
  } else if (v.is_binary()) {
    bytes += v.get_binary().size();
  }
  return bytes;
}

// Token-exact equality: nlohmann's operator== is numeric-aware (1 == 1.0), which would let a
// reused slice write back a different token than the document holds.
bool sameJsonExact(const ojson& a, const ojson& b) {
  if (a.type() != b.type()) return false;
  switch (a.type()) {
    case ojson::value_t::object: {
      if (a.size() != b.size()) return false;
      auto ia = a.begin();
      auto ib = b.begin();
      for (; ia != a.end(); ++ia, ++ib) {
        if (ia.key() != ib.key() || !sameJsonExact(ia.value(), ib.value())) return false;
      }
      return true;
    }
    case ojson::value_t::array: {
      if (a.size() != b.size()) return false;
      for (std::size_t i = 0; i < a.size(); ++i) {
        if (!sameJsonExact(a[i], b[i])) return false;
      }
      return true;
    }
    case ojson::value_t::number_float: {
      const double x = a.get<double>();
      const double y = b.get<double>();
      return std::memcmp(&x, &y, sizeof(double)) == 0;
    }
    case ojson::value_t::null:
    case ojson::value_t::discarded:
      return true;
    default:  // string, boolean, integer, unsigned, binary: same type, so == is exact
      return a == b;
  }
}

bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

bool sameVec3Bits(const std::array<double, 3>& a, const std::array<double, 3>& b) {
  return sameBits(a[0], b[0]) && sameBits(a[1], b[1]) && sameBits(a[2], b[2]);
}

}  // namespace

std::shared_ptr<const GraphSlice> captureGraphSlice(const std::vector<PartNode>& nodes,
                                                    const std::vector<PartEdge>& edges,
                                                    std::string key) {
  auto slice = std::make_shared<GraphSlice>();
  slice->nodes = nodes;
  slice->edges = edges;
  slice->key = std::move(key);
  std::size_t bytes = sizeof(GraphSlice) + slice->key.size();
  for (const PartNode& n : slice->nodes) bytes += sizeof(PartNode) + n.id.size();
  for (const PartEdge& e : slice->edges) {
    bytes += sizeof(PartEdge) + e.id.size() + e.source.size() + e.target.size() + lineBytes(e.line);
  }
  slice->bytes = bytes;
  return slice;
}

bool sameGraphShape(const GraphSlice& slice, const std::vector<PartNode>& nodes,
                    const std::vector<PartEdge>& edges) {
  if (slice.nodes.size() != nodes.size() || slice.edges.size() != edges.size()) return false;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    const PartNode& a = slice.nodes[i];
    const PartNode& b = nodes[i];
    if (a.id != b.id) return false;
    if (std::memcmp(&a.position.x, &b.position.x, sizeof(double)) != 0 ||
        std::memcmp(&a.position.y, &b.position.y, sizeof(double)) != 0) {
      return false;
    }
  }
  for (std::size_t i = 0; i < edges.size(); ++i) {
    if (slice.edges[i].id != edges[i].id) return false;
  }
  return true;
}

bool sameAmbientValue(const AmbientSlice& slice, double T, double relHumidity) {
  return std::memcmp(&slice.T, &T, sizeof(double)) == 0 &&
         std::memcmp(&slice.relHumidity, &relHumidity, sizeof(double)) == 0;
}

PhysicsKey physicsKey(const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges,
                      double ambientT, double ambientRelHumidity) {
  PhysicsKey key;
  key.graph = graph_io::graphKey(nodes, edges, /*includePositions=*/false);
  std::memcpy(&key.ambientTBits, &ambientT, sizeof(double));
  std::memcpy(&key.ambientRelHumidityBits, &ambientRelHumidity, sizeof(double));
  return key;
}

std::size_t estimateWorkshopBytes(const OrderedRecord<PartTransform>& transforms,
                                  const OrderedRecord<TubeRoute>& routes) {
  std::size_t bytes = sizeof(WorkshopSlice);
  for (const auto& e : transforms) bytes += sizeof(OrderedRecord<PartTransform>::Entry) + e.first.size();
  for (const auto& e : routes) {
    bytes += sizeof(OrderedRecord<TubeRoute>::Entry) + e.first.size() + e.second.gaugeId.size() +
             e.second.waypoints.size() * sizeof(e.second.waypoints[0]);
  }
  return bytes;
}

std::shared_ptr<const WorkshopSlice> captureWorkshopSlice(
    const OrderedRecord<PartTransform>& transforms, const OrderedRecord<TubeRoute>& routes) {
  auto slice = std::make_shared<WorkshopSlice>();
  slice->transforms = transforms;
  slice->routes = routes;
  slice->bytes = estimateWorkshopBytes(transforms, routes);
  return slice;
}

bool sameWorkshopValue(const WorkshopSlice& slice, const OrderedRecord<PartTransform>& transforms,
                       const OrderedRecord<TubeRoute>& routes) {
  if (slice.transforms.size() != transforms.size() || slice.routes.size() != routes.size())
    return false;
  auto ta = slice.transforms.begin();
  auto tb = transforms.begin();
  for (; ta != slice.transforms.end(); ++ta, ++tb) {
    if (ta->first != tb->first) return false;
    if (!sameVec3Bits(ta->second.position, tb->second.position) ||
        !sameBits(ta->second.rotationY, tb->second.rotationY)) {
      return false;
    }
  }
  auto ra = slice.routes.begin();
  auto rb = routes.begin();
  for (; ra != slice.routes.end(); ++ra, ++rb) {
    if (ra->first != rb->first) return false;
    const TubeRoute& a = ra->second;
    const TubeRoute& b = rb->second;
    if (a.gaugeId != b.gaugeId || a.autoRouted != b.autoRouted ||
        a.waypoints.size() != b.waypoints.size()) {
      return false;
    }
    for (std::size_t i = 0; i < a.waypoints.size(); ++i) {
      if (!sameVec3Bits(a.waypoints[i], b.waypoints[i])) return false;
    }
  }
  return true;
}

void settleWorkshopRoutes(AppState& app) {
  if (app.workshop.routes.empty()) return;
  std::unique_ptr<tubes::RouteWriteback> wb = tubes::createRouteWriteback(
      [&app](const std::string& id, const std::optional<LineSpec>& line) {
        app.setEdgeLine(id, line);
      });
  tubes::RouteSyncArgs args;
  args.edges = &app.edges;
  args.routes = &app.workshop.routes;
  args.nodes = &app.nodes;
  args.transforms = &app.workshop.transforms;
  args.setRoute = [&app](const std::string& id, const TubeRoute& r) {
    cryo::app::setRoute(app.workshop, id, r);
  };
  args.writeback = wb.get();
  args.nowMs = 0;
  // [F] ruling 35: a restore reproduces the routes its entry holds. The settle derives lines
  // from them and never re-routes, so a redone delete is not re-routed by its own settle.
  args.regenerateAutoRoutes = false;
  args.setCollisions = [&app](std::vector<TubeCollision> next) {
    cryo::app::setCollisions(app.workshop, std::move(next));
  };
  tubes::syncRoutesToEngine(args);
  wb->flushAll();
}

// "Compressor" -> "compressor", "Cold plate" -> "cold plate"; acronyms keep their case
// ("TXV", "Cascade HX" -> "cascade HX").
std::string partNoun(PartKind kind) {
  std::string s = partLabel(kind);
  if (s.size() >= 2 && s[0] >= 'A' && s[0] <= 'Z' && s[1] >= 'a' && s[1] <= 'z')
    s[0] = static_cast<char>(s[0] - 'A' + 'a');
  return s;
}

std::string nodeNoun(const std::vector<PartNode>& nodes, const std::string& id) {
  for (const PartNode& n : nodes) {
    if (n.id == id) return partNoun(kindOf(n.data));
  }
  return "part";
}

std::size_t estimatePlateBytes(const PlateLabState& p) {
  std::size_t bytes = sizeof(PlateSlice);
  bytes += p.load.sources.size() * sizeof(HeatSourceRect);
  for (const SourceBodySpec& b : p.sourceBodies) {
    bytes += sizeof(SourceBodySpec) + b.id.size() + b.regions.size() * sizeof(HeatRegionSpec);
  }
  bytes += p.interfaces.size() * sizeof(InterfaceSpec);
  for (const PlateSourcePowerProfile& profile : p.transientProfiles) {
    bytes += sizeof(PlateSourcePowerProfile) + profile.label.size() +
             profile.breakpoints.size() * sizeof(profile.breakpoints[0]);
  }
  for (const std::string& name : p.geometryComponentNames) bytes += stringBytes(name);
  for (const auto& binding : p.geometryUnresolvedBindings) {
    bytes += sizeof(binding) + binding.bodyId.size() + binding.fingerprint.size() +
             binding.reason.size();
  }
  bytes += p.meshImport.hiddenBodies.size() * sizeof(int);
  bytes += p.geometryImportNotice.size();
  return bytes;
}

// The plate subtree as the companion holds it (1B.7): every member in its place, the value of
// "geometry" replaced by null. Only the members other than the geometry are copied.
ojson plateWithoutGeometry(const ojson& plate) {
  if (!plate.is_object() || !plate.contains(kGeometryKey)) return plate;
  ojson out = ojson::object();
  for (auto it = plate.begin(); it != plate.end(); ++it)
    out[it.key()] = it.key() == kGeometryKey ? ojson(nullptr) : it.value();
  return out;
}

// sameJsonExact for the plate part: the geometry member must sit at the same position, its value
// is not compared (the slice does not hold it).
bool samePlateExact(const ojson& slicePlate, const ojson& plate) {
  if (!slicePlate.is_object() || !plate.is_object()) return sameJsonExact(slicePlate, plate);
  if (slicePlate.size() != plate.size()) return false;
  auto ia = slicePlate.begin();
  auto ib = plate.begin();
  for (; ia != slicePlate.end(); ++ia, ++ib) {
    if (ia.key() != ib.key()) return false;
    if (ia.key() == kGeometryKey) continue;
    if (!sameJsonExact(ia.value(), ib.value())) return false;
  }
  return true;
}

std::shared_ptr<const DocSlice> captureDocSlice(const ojson& document) {
  auto slice = std::make_shared<DocSlice>();
  std::size_t bytes = sizeof(DocSlice);
  for (std::size_t i = 0; i < kDocParts; ++i) {
    auto it = document.find(kDocKeys[i]);
    if (it == document.end()) continue;
    std::optional<ojson>& part = docPart(*slice, i);
    part = i == kPlatePart ? plateWithoutGeometry(*it) : *it;
    bytes += jsonBytes(*part);  // the plate without its geometry: the mesh has its own budget
  }
  slice->bytes = bytes;
  return slice;
}

bool sameDocSlice(const DocSlice& slice, const ojson& document) {
  for (std::size_t i = 0; i < kDocParts; ++i) {
    const std::optional<ojson>& part = docPart(slice, i);
    auto it = document.find(kDocKeys[i]);
    if ((it == document.end()) != !part.has_value()) return false;
    if (!part) continue;
    if (i == kPlatePart ? !samePlateExact(*part, *it) : !sameJsonExact(*part, *it)) return false;
  }
  return true;
}

void writeBackDocSlice(const DocSlice& slice, ojson& document) {
  for (std::size_t i = 0; i < kDocParts; ++i) {
    const std::optional<ojson>& part = docPart(slice, i);
    if (!part) {
      document.erase(kDocKeys[i]);
      continue;
    }
    if (i != kPlatePart) {
      document[kDocKeys[i]] = *part;  // an existing key keeps its place in the ordered object
      continue;
    }
    // The plate: the slice's members, with the geometry the document holds now moved into the
    // placeholder (no copy). Without one the null stays, and serializeDesign writes the model's.
    ojson plate = *part;
    if (plate.is_object()) {
      auto placeholder = plate.find(kGeometryKey);
      auto current = document.find(kDocKeys[i]);
      if (placeholder != plate.end() && current != document.end() && current->is_object()) {
        auto geometry = current->find(kGeometryKey);
        if (geometry != current->end()) *placeholder = std::move(*geometry);
      }
    }
    document[kDocKeys[i]] = std::move(plate);
  }
}

void DocumentHistory::clear() {
  current.reset();
  currentCycleRevision = 0;
  currentPlateRevision = 0;
  currentDocGeneration = 0;
  pending = false;
  before = HistoryEntry{};
  markLabel.reset();
  undo.clear();
  redo.clear();
  serial = ++nextSerial;
}

void DocumentHistory::push(HistoryEntry beforeState, HistoryEntry after) {
  beforeState.serial = serial;
  undo.push_back(std::move(beforeState));
  redo.clear();
  serial = ++nextSerial;
  after.serial = serial;
  current = std::move(after);
  trim();
}

std::size_t DocumentHistory::geometryBytes() const {
  std::set<const TriangleMesh*> meshes;
  std::size_t bytes = 0;
  forEachState(*this, [&](const DocumentSnapshot& s) {
    if (!s.plate) return;
    const auto& mesh = s.plate->authoring.rawImport ? s.plate->authoring.rawImport
                                                    : s.plate->authoring.mesh;
    if (mesh && meshes.insert(mesh.get()).second) bytes += mesh->positions.size() * sizeof(float);
  });
  return bytes;
}

std::size_t DocumentHistory::otherBytes() const {
  std::set<const void*> seen;
  std::size_t bytes = 0;
  forEachState(*this, [&](const DocumentSnapshot& s) {
    if (s.graph && seen.insert(s.graph.get()).second) bytes += s.graph->bytes;
    if (s.ambient && seen.insert(s.ambient.get()).second) bytes += AmbientSlice::bytes;
    if (s.workshop && seen.insert(s.workshop.get()).second) bytes += s.workshop->bytes;  // 1B.3
    if (s.plate && seen.insert(s.plate.get()).second) bytes += s.plate->bytes;
    if (s.doc && seen.insert(s.doc.get()).second) bytes += s.doc->bytes;  // 1B.2
  });
  return bytes;
}

void DocumentHistory::trim() {
  while (undo.size() > kMaxEntries ||
         (undo.size() > 1 && (geometryBytes() > kMaxGeometryBytes || otherBytes() > kMaxOtherBytes))) {
    undo.erase(undo.begin());
  }
}

}  // namespace cryo::app
