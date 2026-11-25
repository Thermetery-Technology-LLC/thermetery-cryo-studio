// ============================================================================================
// document_revision_test.cpp (labels cpu;app) — E17 1A.1: the value-based document key.
//   1. dirty is value-based, solver-neutral and undo-safe (moveNode out and back, view and
//      selection, a plate edit and its undo; input revisions untouched by markDocumentSaved);
//   2. every mutation family matches saved bytes: for each case, from a saved baseline,
//      documentDirty() == (serializeDesign() != the bytes at the save). The point of the step;
//   3. newDesign drops in-flight work (a late finishRunPlate is rejected, nothing of the old
//      document survives, the engine side is kept).
// Plus the graphKey contract spec 1B reuses (positions out of the physics identity) and a few
// guards on the key's own corner cases (geometry address reuse, non-finite values).
// E18 2A.2 (spec 2A acceptance test 5): the plate.generator rows: a block in the family table, and
// one changed generator field from a clean saved design, committed and undone.
// E17 1B.7 ([F] ruling 49, H3): every row's edit is made inside a transaction as the shell makes
// it, and the row asserts canUndo() too: a saved, modified edit is also an undo step.
// ============================================================================================
#include <array>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include "graph_io.hpp"
#include "golden.hpp"

using namespace cryo;
using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

TriangleMesh box(double x0, double y0, double z0, double x1, double y1, double z1) {
  const std::array<std::array<double, 3>, 8> c{{
      {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
      {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
  }};
  const int faces[6][4] = {
      {0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7},
  };
  std::vector<float> pos;
  auto push = [&](int i) {
    for (std::size_t a = 0; a < 3; ++a)
      pos.push_back(static_cast<float>(c[static_cast<std::size_t>(i)][a]));
  };
  for (const auto& f : faces) {
    push(f[0]); push(f[1]); push(f[2]);
    push(f[0]); push(f[2]); push(f[3]);
  }
  return {pos};
}

TriangleMesh twoBoxes(double offset) {
  TriangleMesh a = box(0, 0, 0, 0.02, 0.02, 0.01);
  const TriangleMesh b = box(0.03 + offset, 0, 0, 0.05 + offset, 0.02, 0.01);
  a.positions.insert(a.positions.end(), b.positions.begin(), b.positions.end());
  return a;
}

std::shared_ptr<const TriangleMesh> shared(TriangleMesh m) {
  return std::shared_ptr<const TriangleMesh>(new TriangleMesh(std::move(m)));
}

// Baseline design of the mutation table: the R290 demo graph, a Workshop transform, an imported
// two-component mesh with named components, and the default labelled "die" load source.
void makeBaseline(AppState& s, bool withMesh) {
  const DemoDesign* demo = findDemo("r290-chiller-1kw");
  if (!demo) fail("demo r290-chiller-1kw missing", "");
  s.setGraph(demo->nodes, demo->edges);
  setTransform(s.workshop, s.nodes.front().id, PartTransform{{0.1, 0.0, 0.2}, 0.5});
  if (withMesh) {
    s.importPlateMesh(shared(twoBoxes(0)), "base.stl");
    s.plate.geometryComponentNames = {"Plate", "Chip"};
  }
}

void testDirtyIsValueBased() {
  AppState s(PlateCreationPolicy::NativeQualifiedDefaults);
  const DemoDesign* demo = findDemo("r290-chiller-1kw");
  check(demo != nullptr, "demo available");
  check(!s.documentDirty(), "a freshly constructed AppState reads clean");
  s.setGraph(demo->nodes, demo->edges);
  check(s.documentDirty(), "an edit to a fresh AppState reads dirty");
  const uint64_t cycleRevBefore = s.cycleInputRevision;
  const uint64_t plateRevBefore = s.plateInputRevision;
  s.markDocumentSaved();
  check(s.cycleInputRevision == cycleRevBefore && s.plateInputRevision == plateRevBefore,
        "markDocumentSaved reads and bumps no input revision");
  check(!s.documentDirty(), "clean right after markDocumentSaved");

  const std::string id = s.nodes.front().id;
  const Vec2 p0 = s.nodes.front().position;
  const Vec2 p1{p0.x + 37.5, p0.y - 12.25};
  const std::string physicsKey0 = graph_io::graphKey(s.nodes, s.edges, false);
  s.moveNode(id, p1);
  check(s.documentDirty(), "a move to P1 reads dirty");
  check(graph_io::graphKey(s.nodes, s.edges, false) == physicsKey0,
        "graphKey without positions is identical at P0 and P1");
  check(graph_io::graphKey(s.nodes, s.edges, true) !=
            graph_io::graphKey(std::vector<PartNode>(s.nodes), s.edges, false),
        "graphKey with positions differs from the position-free key");
  s.moveNode(id, p0);
  check(!s.documentDirty(), "back at P0 reads clean again");
  check(graph_io::graphKey(s.nodes, s.edges, false) == physicsKey0,
        "graphKey without positions is identical after the round trip");

  s.setView(AppView::Platelab);
  s.setSelectedNode(id);
  check(!s.documentDirty(), "view and selection changes leave the document clean");
  check(s.cycleInputRevision == cycleRevBefore && s.plateInputRevision == plateRevBefore,
        "moves, views and selection touched no input revision");

  // A plate edit and its undo, on a preset with real geometry.
  AppState w(PlateCreationPolicy::NativeQualifiedDefaults);
  w.loadPlateDesignPreset("waterblock", PlateCreationPolicy::NativeQualifiedDefaults);
  w.markDocumentSaved();
  check(!w.documentDirty(), "waterblock preset clean after markDocumentSaved");
  const double voxel = w.plate.voxelSize;
  w.beginPlateEdit();
  w.plate.voxelSize = voxel * 2;
  w.markPlateInputChanged();
  check(w.commitPlateEdit(), "voxel edit commits");
  check(w.documentDirty(), "the committed plate edit reads dirty");
  check(w.undoPlateEdit(), "undo applies");
  check(!w.documentDirty(), "undo back to the saved state reads clean");

  // markDocumentUnsaved forces dirty until the next save.
  w.markDocumentUnsaved();
  check(w.documentDirty(), "markDocumentUnsaved reads dirty with no edit");
  w.markDocumentSaved();
  check(!w.documentDirty(), "markDocumentSaved clears it again");

  // A fresh AppState is clean under both creation policies and agrees with newDesign.
  AppState legacy(PlateCreationPolicy::LegacyUniform);
  check(!legacy.documentDirty(), "a fresh LegacyUniform AppState reads clean");
  AppState u(PlateCreationPolicy::NativeQualifiedDefaults);
  u.markDocumentUnsaved();
  check(u.documentDirty(), "markDocumentUnsaved on a fresh AppState reads dirty");
  u.newDesign(PlateCreationPolicy::NativeQualifiedDefaults);
  check(!u.documentDirty(), "newDesign reads clean, like a fresh AppState");
}

struct Family {
  const char* name;
  bool withMesh;
  bool changesBytes;  ///< the case must change the saved bytes (guards against a vacuous row)
  std::function<void(AppState&)> mutate;
};

void testMutationFamilies() {
  const std::vector<Family> families = {
      {"addPart", true, true, [](AppState& s) { s.addPart(PartKind::Txv, Vec2{500, 40}); }},
      {"moveNode", true, true,
       [](AppState& s) { s.moveNode(s.nodes.front().id, Vec2{999, -3}); }},
      {"deleteNode", true, true, [](AppState& s) { s.deleteNode(s.nodes.back().id); }},
      {"updateNodeData", true, true,
       [](AppState& s) {
         for (PartNode& n : s.nodes) {
           if (auto* c = std::get_if<CompressorData>(&n.data)) {
             CompressorData d = *c;
             d.speed += 7;
             s.updateNodeData(n.id, PartData{d});
             return;
           }
         }
       }},
      {"deleteEdge", true, true, [](AppState& s) { s.deleteEdge(s.edges.front().id); }},
      {"clearGraph", true, true,
       [](AppState& s) {
         s.markUserEdit("Clear graph");  // no shell path today: a caller making it an edit marks
         s.clearGraph();
       }},
      {"workshop route write", true, true,
       [](AppState& s) {
         s.markUserEdit("Move tube route");  // as interaction.cpp marks before the store write
         TubeRoute r;
         r.waypoints = {{0.0, 0.1, 0.0}, {0.2, 0.1, 0.0}};
         r.gaugeId = "1/4";
         r.autoRouted = false;
         setRoute(s.workshop, s.edges.front().id, r);
       }},
      {"setAmbient", true, true, [](AppState& s) { s.setAmbient(305.5, std::nullopt); }},
      {"setEdgeLine", true, true,
       [](AppState& s) {
         s.markUserEdit("Edit line");  // a derived writer: only a marking caller makes it a step
         LineSpec line;
         line.length = 1.25;
         line.innerDiameter = 0.008;
         line.bendCount = 3;
         s.setEdgeLine(s.edges.front().id, line);
       }},
      {"workshop transform write", true, true,
       [](AppState& s) {
         s.markUserEdit("Move part");  // interaction.cpp's Workshop drag mark
         setTransform(s.workshop, s.nodes.front().id, PartTransform{{0.4, 0.0, -0.1}, 1.25});
       }},
      {"workshop transform for a second node", true, true,
       [](AppState& s) {
         s.markUserEdit("Move part");
         setTransform(s.workshop, s.nodes.back().id, PartTransform{{0.0, 0.0, 0.0}, 0.0});
       }},
      {"load-rect edit", true, true,
       [](AppState& s) {
         std::vector<HeatSourceRect> next = s.plate.load.sources;  // window_app's store rule
         next[0].power += 25;
         applyLoadSources(s, std::move(next));
       }},
      {"component rename", true, true,
       [](AppState& s) { s.plate.geometryComponentNames[1] = "Renamed chip"; }},
      {"importPlateMesh", false, true,
       [](AppState& s) { s.importPlateMesh(shared(twoBoxes(0.01)), "other.stl"); }},
      {"importPlateMesh replacing a mesh", true, true,
       [](AppState& s) { s.importPlateMesh(shared(twoBoxes(0.01)), "other.stl"); }},
      {"transient profile edit on a labelled source", true, true,
       [](AppState& s) {
         PlateSourcePowerProfile sp;
         sp.label = *s.plate.load.sources[0].label;
         sp.breakpoints = {{0.0, 0.0}, {5.0, 2000.0}};
         s.plate.transientProfiles = {sp};
         s.markPlateInputChanged();  // profile_editor's rule
       }},
      {"plate.generator block", true, true,
       [](AppState& s) {
         s.plate.generator = ColdPlateGeneratorBlock{
             cryo::plate::defaultColdPlateSpec(cryo::plate::ColdPlatePattern::Serpentine), {}};
         s.markPlateInputChanged();  // authored plate writes advance the revision
       }},
      {"plate.generator block kept verbatim", true, true,
       [](AppState& s) {
         s.plate.generator = ColdPlateGeneratorBlock{
             std::nullopt, R"({"kind":"coldPlate","version":99,"future":[1,2]})"};
         s.markPlateInputChanged();
       }},
      {"plate.loop edit", true, true,
       [](AppState& s) {
         PlateLoopUI loop;
         loop.branches = 2;
         s.plate.loop = loop;
         s.markPlateInputChanged();  // loop_panel's rule
       }},
      {"voxelSize", true, true,
       [](AppState& s) {
         s.plate.voxelSize *= 2;
         s.markPlateInputChanged();  // controls_panel's inputChanged
       }},
      {"adaptive markingFraction", true, true,
       [](AppState& s) {
         // E17 1D.8: the Plate Lab "Marking fraction" field's write, as the tolerance field's.
         const bool authored = s.plate.discretization && s.plate.discretization->adaptive &&
                               !s.plate.discretization->adaptive->markingFraction;
         check(authored, "adaptive markingFraction: the baseline authors an adaptive policy without the key");
         if (!authored) return;
         s.plate.discretization->adaptive->markingFraction = 0.5;
         s.markPlateInputChanged();  // controls_panel's inputChanged
       }},
      {"solveFor toggle", true, false,
       [](AppState& s) {
         s.plate.solveFor.enabled = true;
         s.plate.solveFor.label = "die";
         s.markPlateInputChanged();
       }},
      {"view and selection", true, false,
       [](AppState& s) {
         s.setView(AppView::Platelab);
         s.setSelectedNode(s.nodes.front().id);
       }},
      {"published plate result", true, false,
       [](AppState& s) {
         auto r = std::make_shared<PlateSimResult>();
         r->ok = true;
         s.plate.result = r;
       }},
      {"input revision bump", true, false, [](AppState& s) { s.markPlateInputChanged(); }},
  };

  // E17 1B.7 ([F] ruling 49, H3): each row's edit is made inside a document transaction, as the
  // shell makes it (its mutator's own mark, or the mark and revision bump its caller adds), and
  // a row that changes the bytes asserts canUndo() as well as documentDirty(). A row that changes the saved bytes and
  // pushes no step writes a persisted field without advancing its revision (or joining
  // samePlateMetadata): saved and modified, but not undoable, and reverted by the next step's
  // undo.
  for (const Family& f : families) {
    AppState s(PlateCreationPolicy::NativeQualifiedDefaults);
    makeBaseline(s, f.withMesh);
    s.markDocumentSaved();
    const std::string baseline = s.serializeDesign();
    check(!s.documentDirty(), std::string(f.name) + ": clean at the baseline");
    s.beginDocumentEdit();
    check(!s.commitDocumentEdit() && !s.canUndo(), std::string(f.name) + ": no step at the baseline");
    s.beginDocumentEdit();
    f.mutate(s);
    s.commitDocumentEdit();
    const bool bytesDiffer = s.serializeDesign() != baseline;
    check(bytesDiffer == f.changesBytes,
          std::string(f.name) + ": the case changes the saved bytes exactly when expected");
    check(s.documentDirty() == bytesDiffer,
          std::string(f.name) + ": documentDirty() equals (serializeDesign() != baseline bytes)");
    // An edit that changes the bytes must be a step. The converse is not asked: an authored
    // field that is never saved (solveFor, the Plate Lab rule) is a step with the same bytes.
    check(!bytesDiffer || s.canUndo(),
          std::string(f.name) + ": an edit that changes the saved bytes is an undo step (canUndo())");
  }
}

// Spec 2A acceptance test 5. From a clean saved generated plate, one changed generator field
// (a new cover thickness), committed as one plate transaction, then undone. The change is
// applied the way spec 2A's applyColdPlateGenerator (step 2A.3) applies it: setPlateMesh with
// the regenerated mesh, then the block. Plus the two corner cases the registry rule decides:
// a change to the block alone (a metadata field, same mesh) is still a document change, and a
// ColdPlateSpec value the block does not write (firstPass on a Parallel plate, E18 [F] ruling
// 27) is none.
void testGeneratorRow() {
  using cryo::plate::ColdPlateSpec;
  const ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(cryo::plate::ColdPlatePattern::Parallel);
  const cryo::plate::GeneratedColdPlate generated = cryo::plate::generateColdPlate(spec);
  check(generated.ok(), "generator row: the default parallel plate generates");
  AppState s(PlateCreationPolicy::NativeQualifiedDefaults);
  makeBaseline(s, false);
  s.setPlateMesh(shared(generated.mesh), "Cold plate");
  s.plate.generator = ColdPlateGeneratorBlock{spec, {}};
  s.markDocumentSaved();
  const std::string savedBytes = s.serializeDesign();
  const std::string savedKey = s.documentKey();
  check(!s.documentDirty(), "generator row: clean at the saved baseline");
  check(savedBytes.find("\"generator\"") != std::string::npos, "generator row: the saved design carries the block");

  ColdPlateSpec next = spec;
  next.coverThickness = 4e-3;
  const cryo::plate::GeneratedColdPlate regenerated = cryo::plate::generateColdPlate(next);
  check(regenerated.ok(), "generator row: the 4 mm cover generates");
  s.beginPlateEdit();
  s.setPlateMesh(shared(regenerated.mesh), "Cold plate");
  s.plate.generator = ColdPlateGeneratorBlock{next, {}};
  check(s.commitPlateEdit(), "generator row: the changed field commits one step");
  check(s.documentKey() != savedKey, "generator row: the document key (plateAuthoringKey's saved part) changes");
  const bool bytesDiffer = s.serializeDesign() != savedBytes;
  check(bytesDiffer && s.documentDirty(), "generator row: dirty, and documentDirty() equals (serializeDesign() != saved bytes)");
  check(s.undoPlateEdit(), "generator row: undo applies");
  check(s.plate.generator.has_value() && s.plate.generator->spec == spec,
        "generator row: undo restores the block through copyPlateAuthoring");
  check(!s.documentDirty() && s.documentKey() == savedKey && s.serializeDesign() == savedBytes,
        "generator row: after undo both the key and the bytes are back to clean");

  s.beginPlateEdit();
  s.plate.generator->spec->portDiameter = 6e-3;  // metadata: the mesh does not change
  s.markPlateInputChanged();  // authored plate edits advance the revision (the store contract)
  check(s.commitPlateEdit(), "generator row: a change to the block alone is a step (it is in plateAuthoringKey)");
  check(s.documentDirty() && s.serializeDesign() != savedBytes, "generator row: the block-only change reads dirty and changes the bytes");
  check(s.undoPlateEdit() && !s.documentDirty() && s.serializeDesign() == savedBytes,
        "generator row: the block-only change undoes to clean");

  s.beginPlateEdit();
  s.plate.generator->spec->firstPass = cryo::plate::ColdPlateFirstPass::YMax;
  s.markPlateInputChanged();  // so the commit compares values and does not stop at the revision
  check(!s.commitPlateEdit(), "generator row: firstPass on a Parallel plate is not written, so it is no step");
  check(!s.documentDirty() && s.serializeDesign() == savedBytes,
        "generator row: firstPass on a Parallel plate leaves the document clean (written blocks compare)");
}

// A state with a plate run in flight, nodeCounter_ already grown by an addPart made BEFORE the
// run began (an edit after beginRunPlate would bump plateInputRevision and reject the late
// finish by itself, which would prove nothing about newDesign).
struct InFlight {
  AppState s{PlateCreationPolicy::NativeQualifiedDefaults};
  PlateRunRequest run;
};

std::unique_ptr<InFlight> makeInFlight() {
  auto f = std::make_unique<InFlight>();
  AppState& s = f->s;
  FluidInfo fluid;
  fluid.name = "R290";
  fluid.label = "R-290";
  s.engineReady({fluid});
  s.loadPlateDesignPreset("waterblock", PlateCreationPolicy::NativeQualifiedDefaults);
  s.addPart(PartKind::Txv, Vec2{1, 2});  // grow nodeCounter_
  // Derived plate state of the old document that newDesign must drop: split bodies of an imported
  // mesh, and a completed earlier run (lastCompletedResult). Without these the "no derived state
  // survives" check below would be vacuous for both.
  s.importPlateMesh(shared(twoBoxes(0)), "x.stl");
  check(!s.plate.bodies.empty(), "the in-flight state carries split bodies");
  {
    const auto earlier = s.beginRunPlate();
    check(earlier.has_value(), "an earlier plate run began");
    auto done = std::make_shared<PlateSimResult>();
    done->ok = true;
    check(earlier && s.finishRunPlate(earlier->token, done), "the earlier plate run completed");
    check(s.plate.lastCompletedResult != nullptr, "the in-flight state carries a completed result");
  }
  s.beginPlateEdit();
  s.plate.voxelSize *= 2;
  s.markPlateInputChanged();
  check(s.commitPlateEdit() && s.canUndoPlateEdit(), "one voxelSize edit committed");
  const auto run = s.beginRunPlate();
  check(run.has_value() && s.plate.running, "a plate run is in flight");
  f->run = *run;
  return f;
}

void testNewDesignDropsInFlightWork() {
  auto ok = std::make_shared<PlateSimResult>();
  ok->ok = true;

  // Control: the identical state without newDesign accepts the late finish. This is what makes
  // the rejection below attributable to newDesign and nothing else.
  {
    auto c = makeInFlight();
    check(c->s.finishRunPlate(c->run.token, ok), "control: without newDesign the finish is accepted");
    check(c->s.plate.result != nullptr, "control: the finished run published its result");
  }

  auto f = makeInFlight();
  AppState& s = f->s;
  const uint64_t revisionBefore = s.plateInputRevision;

  s.newDesign(PlateCreationPolicy::NativeQualifiedDefaults);

  check(!s.finishRunPlate(f->run.token, ok), "a late finishRunPlate for the old run is rejected");
  check(s.plate.result == nullptr, "the old run published nothing");
  AppState fresh(PlateCreationPolicy::NativeQualifiedDefaults);
  check(s.serializeDesign() == fresh.serializeDesign(),
        "serializeDesign equals a fresh AppState's");
  check(s.fluids.size() == 1 && s.fluids[0].name == "R290", "fluids are kept");
  check(s.plateInputRevision > revisionBefore, "plateInputRevision increased");
  check(!s.documentDirty(), "the new design reads clean");
  check(!s.canUndoPlateEdit() && !s.canRedoPlateEdit(), "plate undo history is gone");
  check(s.plate.mesh == nullptr && s.plate.rawImport == nullptr && s.plate.bodies.empty() &&
            s.plate.lastCompletedResult == nullptr,
        "no derived plate state of the old document survives");
  check(s.addPart(PartKind::Txv, Vec2{0, 0}) == "txv-1", "nodeCounter_ restarts at 1");

  // The new design is editable and reads dirty again.
  check(s.documentDirty(), "an edit after newDesign reads dirty");

  // Other policy: a LegacyUniform new design carries no adaptive discretization.
  s.newDesign(PlateCreationPolicy::LegacyUniform);
  AppState legacy(PlateCreationPolicy::LegacyUniform);
  check(s.serializeDesign() == legacy.serializeDesign(),
        "newDesign honours the creation policy it is given");
}

// A mesh constructed in caller-owned storage, owned by a shared_ptr whose deleter only runs the
// destructor. Two meshes built in turn in one buffer have the same address by construction.
struct FixedSlot {
  alignas(TriangleMesh) unsigned char storage[sizeof(TriangleMesh)];
  std::shared_ptr<const TriangleMesh> make(TriangleMesh m) {
    return std::shared_ptr<const TriangleMesh>(
        new (storage) TriangleMesh(std::move(m)), [](const TriangleMesh* p) { p->~TriangleMesh(); });
  }
};

void testGeometryAddressReuse() {
  // The key names geometry by address. Save with mesh A, release every owner of A, build a
  // different mesh B at A's exact address and import it under the same name: every string in the
  // key matches, so only the expired weak_ptr guard can make the document read dirty.
  FixedSlot slot;
  AppState s(PlateCreationPolicy::NativeQualifiedDefaults);
  auto a = slot.make(twoBoxes(0));
  const TriangleMesh* addressOfA = a.get();
  s.importPlateMesh(a, "a.stl");
  a.reset();
  s.markDocumentSaved();
  check(!s.documentDirty(), "clean after saving with mesh A");
  const std::string savedKey = s.documentKey();

  s.setPlateMesh(nullptr, std::nullopt);  // the last owner of A goes
  check(s.plate.rawImport == nullptr && s.plate.mesh == nullptr, "every owner of mesh A is gone");
  auto b = slot.make(twoBoxes(0.004));
  check(b.get() == addressOfA, "mesh B was built at mesh A's address");
  s.importPlateMesh(b, "a.stl");
  b.reset();
  check(s.documentKey() == savedKey,
        "the key strings are equal: the address token cannot tell A from B");
  check(s.documentDirty(), "a different mesh at a recycled address reads dirty");

  // Saving again re-anchors the guard on the live mesh B: clean, and dirty again once B is gone.
  s.markDocumentSaved();
  check(!s.documentDirty(), "clean after saving with mesh B");
  s.setPlateMesh(nullptr, std::nullopt);
  check(s.documentDirty(), "removing the saved mesh reads dirty");
}

void testNonFiniteKeys() {
  AppState s(PlateCreationPolicy::NativeQualifiedDefaults);
  const DemoDesign* demo = findDemo("r290-chiller-1kw");
  s.setGraph(demo->nodes, demo->edges);
  std::string condenser;
  for (const PartNode& n : s.nodes)
    if (std::holds_alternative<CondenserData>(n.data)) condenser = n.id;
  check(!condenser.empty(), "demo has a condenser");
  auto setCapacity = [&](double v) {
    for (PartNode& n : s.nodes)
      if (n.id == condenser) std::get<CondenserData>(n.data).mediumFlowCapacity = v;
  };
  setCapacity(std::numeric_limits<double>::infinity());
  const std::string inf = graph_io::graphKey(s.nodes, s.edges, true);
  setCapacity(std::numeric_limits<double>::quiet_NaN());
  const std::string nan = graph_io::graphKey(s.nodes, s.edges, true);
  check(inf != nan, "+inf and NaN capacity give different graph keys");
}

void run() {
  testDirtyIsValueBased();
  testMutationFamilies();
  testGeneratorRow();
  testNewDesignDropsInFlightWork();
  testGeometryAddressReuse();
  testNonFiniteKeys();
}

}  // namespace

int main() {
  try {
    run();
  } catch (const std::exception& e) {
    fail("document_revision_test threw", e.what());
  }
  return exitCode();
}
