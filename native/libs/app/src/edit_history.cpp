// edit_history.cpp — DocumentHistory bookkeeping (E17 spec 1B). Generalised from the
// PlateEditHistory block that lived in app_state.cpp (its trimPlateHistory bounds are kept and
// a budget for the other slices is added). See edit_history.hpp.
#include "edit_history.hpp"

#include <algorithm>
#include <cstring>
#include <set>
#include <utility>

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

void DocumentHistory::clear() {
  current.reset();
  currentCycleRevision = 0;
  currentPlateRevision = 0;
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
    if (s.plate && seen.insert(s.plate.get()).second) bytes += s.plate->bytes;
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
