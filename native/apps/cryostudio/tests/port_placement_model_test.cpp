// E18 2B.4 — cryostudio::port_placement_model: the Place inlet / Place outlet tools' model.
// Acceptance test 7, refusal cases (spec 2B): portClickRefusal with a SourceBody owner, the IHS
// surface index and a box overlapping the other port are each non-null. Also: the accepted pick
// sizes the box through the CAD probe, every other refusal the spec lists, the gesture rules,
// one pick inside one shell transaction is exactly one undo step whose undo restores the previous
// ports, a refused pick changes and marks nothing, and the 12-edge wireframe.
// 2B.5 adds the Uniform check half of test 7 to this file.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/plate_geometry.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/types.hpp"
#include "ui/platelab/cad_plan.hpp"
#include "ui/platelab/pick3d_model.hpp"
#include "ui/platelab/port_placement_model.hpp"
#include "ui/platelab/region_editor_model.hpp"

namespace {
int failures = 0;
void check(bool ok, const std::string& message) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  }
}
using namespace cryostudio::ui;
using Vec3 = std::array<double, 3>;
using Bounds = std::array<std::array<double, 3>, 2>;
constexpr double mm = 1e-3;

bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }
bool boxIs(const cryo::PortBox& b, Vec3 lo, Vec3 hi) {
  for (int a = 0; a < 3; ++a)
    if (!near(b.min[a], lo[a] * mm) || !near(b.max[a], hi[a] * mm)) return false;
  return true;
}
bool samePort(const std::optional<cryo::PortRegion>& a, const std::optional<cryo::PortRegion>& b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a) return true;
  const auto* x = std::get_if<cryo::PortBox>(&*a);
  const auto* y = std::get_if<cryo::PortBox>(&*b);
  if (!x || !y) return false;
  return x->min == y->min && x->max == y->max;
}
std::string text(const std::optional<std::string>& why) { return why ? *why : "<none>"; }

// The shipped Waterblock: 60 × 20 × 8 mm, channel x 2-58, y 7.5-12.5, z 2-6 mm.
cryo::TriangleMesh waterblock() {
  return cryo::plate::generateWaterblockMesh(0.06, 0.02, 0.008, 0.005, 0.002, 0.058, 0.002, 0.006);
}
Bounds boundsOf(const cryo::TriangleMesh& mesh) {
  Bounds b{{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}}};
  for (std::size_t i = 0; i + 2 < mesh.positions.size(); i += 3)
    for (int a = 0; a < 3; ++a) {
      b[0][a] = std::min(b[0][a], static_cast<double>(mesh.positions[i + a]));
      b[1][a] = std::max(b[1][a], static_cast<double>(mesh.positions[i + a]));
    }
  return b;
}
// A real CAD pick straight down (+z face) or straight up (-z face) through (x, y) mm.
CadRayHit pickZ(const CadPlan& plan, double xMm, double yMm, bool fromAbove) {
  return pickCadSurfaces(plan.surfaces, {xMm * mm, yMm * mm, fromAbove ? 1.0 : -1.0},
                         {0, 0, fromAbove ? -1.0 : 1.0});
}

const Pick3dOwner kPlate{PickOwnerKind::Plate, -1, {}};

RegionEditorState armed(PlacementTool tool) {
  RegionEditorState editor;
  selectPlacementTool(editor, tool);
  editor.dragOwner = kPlate;
  return editor;
}

void testToolsAndOffer() {
  check(portEndForTool(PlacementTool::Inlet) == PortEnd::Inlet, "Place inlet writes the inlet");
  check(portEndForTool(PlacementTool::Outlet) == PortEnd::Outlet, "Place outlet writes the outlet");
  for (const auto tool : {PlacementTool::Orbit, PlacementTool::Region, PlacementTool::Load})
    check(!portEndForTool(tool), "the load, region and orbit tools are not port tools");
  check(std::string(portEditLabel(PortEnd::Inlet)) == "Place inlet" &&
            std::string(portEditLabel(PortEnd::Outlet)) == "Place outlet",
        "undo labels");
  check(portToolsOffered(true, cryo::WettedMode::InternalChannels), "channels on: tools offered");
  check(!portToolsOffered(false, cryo::WettedMode::InternalChannels), "channels off: tools hidden");
  check(!portToolsOffered(true, cryo::WettedMode::Bath) &&
            !portToolsOffered(true, cryo::WettedMode::FloodedPool),
        "bath and flooded views hide the port tools");
  const std::string inletHint = placementToolHint(PlacementTool::Inlet);
  const std::string outletHint = placementToolHint(PlacementTool::Outlet);
  check(inletHint.find("inlet") != std::string::npos &&
            outletHint.find("outlet") != std::string::npos && inletHint != outletHint,
        "each port tool has its own hint");
  check(std::string(kPortGeneratorLockTooltip) == "Detach the generator to edit ports",
        "generator lock tooltip (spec text)");
  // Selecting a port tool behaves like the other tools (drag and message dropped).
  RegionEditorState editor;
  editor.message = "old";
  selectPlacementTool(editor, PlacementTool::Outlet);
  check(editor.tool == PlacementTool::Outlet && editor.message.empty() && !editor.dragStart,
        "arming a port tool clears the last message");
}

// Acceptance test 7, refusal cases.
void testRefusals() {
  const auto mesh = waterblock();
  const auto bounds = boundsOf(mesh);
  const CadPlan plan = buildCadPlan(&mesh, {}, {});
  const CadRayHit top = pickZ(plan, 5, 10, true);
  check(top.hit && top.dir == 5, "a top pick enters the +z face");

  // SourceBody owner.
  const Pick3dOwner die{PickOwnerKind::SourceBody, 0, "gpu"};
  const auto body = portClickRefusal(PortEnd::Inlet, top, die, std::nullopt);
  check(body.has_value(), "a source-body owner refuses: " + text(body));

  // The IHS surface index, through a real pick of the slab from below.
  cryo::IhsBlockSpec ihs;
  ihs.x = 0.02; ihs.y = 0.005; ihs.w = 0.02; ihs.d = 0.01; ihs.thicknessMm = 1;
  const CadPlan ihsPlan = buildCadPlan(&mesh, {}, {}, {}, bounds, ihs);
  check(ihsPlan.ihsSurface.has_value(), "the plan carries the IHS slab");
  const CadRayHit slab = pickZ(ihsPlan, 30, 10, false);
  const Pick3dOwner slabOwner = cadPickOwner(ihsPlan, slab.surface, {});
  check(slab.hit && ihsPlan.ihsSurface && slab.surface == *ihsPlan.ihsSurface && slab.dir == 4,
        "the ray from below hits the slab's -z face");
  const auto ihsWhy = portClickRefusal(PortEnd::Outlet, slab, slabOwner, ihsPlan.ihsSurface);
  check(ihsWhy.has_value(), "hit.surface == plan.ihsSurface refuses: " + text(ihsWhy));
  {
    auto editor = armed(PlacementTool::Outlet);
    editor.dragOwner = slabOwner;
    const auto commit = portCommit(editor, slab, slab, slabOwner, true, &mesh, bounds,
                                   ihsPlan.ihsSurface, std::nullopt, std::nullopt, true);
    check(!commit.place && commit.message == text(ihsWhy), "portCommit refuses the IHS slab too");
  }

  // A box overlapping the other port (box, then a sphere from an old file).
  cryo::app::PortPickResult probe;
  probe.box = cryo::PortBox{{2.5 * mm, 7.5 * mm, 4 * mm}, {7.5 * mm, 12.5 * mm, 8 * mm}};
  const cryo::PortRegion presetInlet = cryo::PortBox{{1.5 * mm, 0, 0}, {4 * mm, 20 * mm, 8 * mm}};
  const auto overlap = portClickRefusal(PortEnd::Outlet, top, kPlate, std::nullopt, &probe,
                                        presetInlet);
  check(overlap.has_value(), "a box overlapping the other port refuses: " + text(overlap));
  check(text(overlap) == "This outlet would overlap the inlet. Pick a point away from it.",
        "overlap text names both ends");
  const cryo::PortRegion sphere = cryo::PortSphere{{5 * mm, 10 * mm, 9 * mm}, 1.5 * mm};
  check(portClickRefusal(PortEnd::Outlet, top, kPlate, std::nullopt, &probe, sphere).has_value(),
        "a box reaching into a sphere port refuses");
  const cryo::PortRegion apart = cryo::PortBox{{56 * mm, 0, 0}, {58.5 * mm, 20 * mm, 8 * mm}};
  const cryo::PortRegion touching = cryo::PortBox{{7.5 * mm, 0, 0}, {9 * mm, 20 * mm, 8 * mm}};
  const cryo::PortRegion sphereAway = cryo::PortSphere{{5 * mm, 10 * mm, 9.6 * mm}, 1.5 * mm};
  check(!portClickRefusal(PortEnd::Outlet, top, kPlate, std::nullopt, &probe, apart) &&
            !portClickRefusal(PortEnd::Outlet, top, kPlate, std::nullopt, &probe, touching) &&
            !portClickRefusal(PortEnd::Outlet, top, kPlate, std::nullopt, &probe, sphereAway),
        "separate or face-touching ports are accepted");

  // The rest of the spec's list: a miss or tilted face, and the probe's own refusals.
  CadRayHit miss, tilted = top;
  tilted.dir = -1;
  check(portClickRefusal(PortEnd::Inlet, miss, kPlate, std::nullopt).has_value() &&
            portClickRefusal(PortEnd::Inlet, tilted, kPlate, std::nullopt).has_value(),
        "a miss or a tilted face refuses");
  check(!portClickRefusal(PortEnd::Inlet, top, kPlate, std::nullopt),
        "a plate face with no probe yet is accepted at press time");
  const Pick3dOwner component{PickOwnerKind::ImportedComponent, 1, {}};
  check(!portClickRefusal(PortEnd::Inlet, top, component, std::nullopt),
        "an imported plate component is a plate face");
  cryo::app::PortPickResult through;
  through.refusal = cryo::app::PortPickRefusal::ThroughPlate;
  through.reason = cryo::app::portPickRefusalText(through.refusal);
  check(text(portClickRefusal(PortEnd::Inlet, top, kPlate, std::nullopt, &through)) ==
            through.reason,
        "a void reaching the opposite face refuses with the probe's text");
  {
    auto editor = armed(PlacementTool::Outlet);
    const CadRayHit edge = pickZ(plan, 30, 1, true);
    const auto commit = portCommit(editor, edge, edge, kPlate, true, &mesh, bounds, std::nullopt,
                                   presetInlet, std::nullopt, true);
    check(!commit.place &&
              commit.message ==
                  cryo::app::portPickRefusalText(cryo::app::PortPickRefusal::NoCavity),
          "no void under y = 1 mm refuses \"no cavity\": " + commit.message);
  }
  {
    auto editor = armed(PlacementTool::Outlet);
    const auto commit = portCommit(editor, top, top, kPlate, true, &mesh, bounds, std::nullopt,
                                   presetInlet, std::nullopt, true);
    check(!commit.place && commit.message == text(overlap),
          "an outlet picked over the inlet refuses through portCommit: " + commit.message);
    check(commit.probe.box && boxIs(*commit.probe.box, {2.5, 7.5, 4}, {7.5, 12.5, 8}),
          "the refused overlap still reports the probed box");
  }
}

void testCommit() {
  const auto mesh = waterblock();
  const auto bounds = boundsOf(mesh);
  const CadPlan plan = buildCadPlan(&mesh, {}, {});
  const CadRayHit top = pickZ(plan, 5, 10, true);
  // An inlet click replaces the inlet: only the outlet is the "other" port.
  const cryo::PortRegion presetInlet = cryo::PortBox{{1.5 * mm, 0, 0}, {4 * mm, 20 * mm, 8 * mm}};
  const cryo::PortRegion presetOutlet = cryo::PortBox{{56 * mm, 0, 0}, {58.5 * mm, 20 * mm, 8 * mm}};
  {
    auto editor = armed(PlacementTool::Inlet);
    const auto commit = portCommit(editor, top, top, kPlate, true, &mesh, bounds, std::nullopt,
                                   presetInlet, presetOutlet, true);
    check(commit.place && commit.end == PortEnd::Inlet &&
              boxIs(commit.box, {2.5, 7.5, 4}, {7.5, 12.5, 8}),
          "+z click at (5, 10) mm: box x 2.5-7.5, y 7.5-12.5, z 4-8 mm");
    check(commit.message == "Inlet placed. Prepare or run to check that it feeds a channel.",
          "accepted message: " + commit.message);
    const auto noStore = portCommit(editor, top, top, kPlate, true, &mesh, bounds, std::nullopt,
                                    presetInlet, presetOutlet, false);
    check(!noStore.place && noStore.message.empty(), "no placePort: nothing claimed");
  }
  {
    // The -z face is allowed.
    auto editor = armed(PlacementTool::Outlet);
    const CadRayHit bottom = pickZ(plan, 55, 10, false);
    check(bottom.hit && bottom.dir == 4, "a pick from below enters the -z face");
    const auto commit = portCommit(editor, bottom, bottom, kPlate, true, &mesh, bounds,
                                   std::nullopt, presetInlet, presetOutlet, true);
    check(commit.place && boxIs(commit.box, {52.5, 7.5, 0}, {57.5, 12.5, 4}),
          "-z outlet at (55, 10) mm: box z 0-4 mm");
  }
  {
    // A drag sizes the footprint like a load drag: 4 × 2 mm centred on (5, 10) mm; the depth is
    // a + min((b - a)/2, min(w, h)/2) = 2 + 1 mm below the face plane.
    auto editor = armed(PlacementTool::Inlet);
    editor.dragMoved = true;
    const CadRayHit from = pickZ(plan, 3, 9, true), to = pickZ(plan, 7, 11, true);
    const auto commit = portCommit(editor, from, to, kPlate, true, &mesh, bounds, std::nullopt,
                                   std::nullopt, presetOutlet, true);
    check(commit.place && boxIs(commit.box, {3, 9, 5}, {7, 11, 8}),
          "drag (3, 9)-(7, 11) mm: box x 3-7, y 9-11, z 5-8 mm");
  }
  {
    auto editor = armed(PlacementTool::Inlet);
    CadRayHit side = top;
    side.dir = 1;
    const auto offFace = portCommit(editor, top, side, kPlate, true, &mesh, bounds, std::nullopt,
                                    std::nullopt, std::nullopt, true);
    const auto outside = portCommit(editor, top, top, kPlate, false, &mesh, bounds, std::nullopt,
                                    std::nullopt, std::nullopt, true);
    check(!offFace.place && !outside.place &&
              offFace.message == "Placement cancelled: keep the drag on the same face." &&
              outside.message == offFace.message,
          "a drag off the face or out of the viewport cancels");
    const auto noMesh = portCommit(editor, top, top, kPlate, true, nullptr, bounds, std::nullopt,
                                   std::nullopt, std::nullopt, true);
    check(!noMesh.place && !noMesh.message.empty(), "no plate mesh refuses");
    auto load = armed(PlacementTool::Load);
    const auto notPort = portCommit(load, top, top, kPlate, true, &mesh, bounds, std::nullopt,
                                    std::nullopt, std::nullopt, true);
    check(!notPort.place && notPort.message.empty(), "a non-port tool commits no port");
  }
}

// One pick inside one transaction (the shell's per-frame beginPlateEdit / commitPlateEdit, the
// one placeLoad runs in) is exactly one undo step, and its undo restores the previous ports.
void testOnePickOneUndoStep() {
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock");
  check(st.plate.mesh && st.plate.meshBounds && st.plate.channels.enabled &&
            st.plate.channels.inlet && st.plate.channels.outlet,
        "the Waterblock preset has a mesh and both ports");
  st.beginPlateEdit();
  (void)st.commitPlateEdit();
  const auto inlet0 = st.plate.channels.inlet;
  const auto outlet0 = st.plate.channels.outlet;
  const auto depth0 = st.editHistoryStats().undoDepth;
  const auto serial0 = st.documentEditSerial();
  const auto revision0 = st.plateInputRevision;
  const CadPlan plan = buildCadPlan(st.plate.mesh.get(), {}, {});

  // A refused pick changes nothing and marks nothing.
  st.beginPlateEdit();
  {
    auto editor = armed(PlacementTool::Outlet);
    const CadRayHit edge = pickZ(plan, 30, 1, true);
    const auto commit = portCommit(editor, edge, edge, kPlate, true, st.plate.mesh.get(),
        st.plate.meshBounds, std::nullopt, st.plate.channels.inlet, st.plate.channels.outlet, true);
    check(!commit.place, "the y = 1 mm pick is refused");
    if (commit.place) applyPortPlacement(st, commit.end, commit.box);
  }
  check(!st.hasPendingUserEdit(), "a refused pick marks nothing");
  check(!st.commitPlateEdit(), "a refused pick pushes no undo step");
  check(st.editHistoryStats().undoDepth == depth0 && st.documentEditSerial() == serial0 &&
            st.plateInputRevision == revision0 && samePort(st.plate.channels.inlet, inlet0) &&
            samePort(st.plate.channels.outlet, outlet0),
        "a refused pick leaves ports, revision and history unchanged");

  // An accepted pick: one mark, one step.
  st.beginPlateEdit();
  cryo::PortBox placed;
  {
    auto editor = armed(PlacementTool::Outlet);
    const CadRayHit hit = pickZ(plan, 55, 10, true);
    const auto commit = portCommit(editor, hit, hit, kPlate, true, st.plate.mesh.get(),
        st.plate.meshBounds, std::nullopt, st.plate.channels.inlet, st.plate.channels.outlet, true);
    check(commit.place && boxIs(commit.box, {52.5, 7.5, 4}, {57.5, 12.5, 8}),
          "the outlet pick at (55, 10) mm is accepted");
    placed = commit.box;
    if (commit.place) applyPortPlacement(st, commit.end, commit.box);
  }
  check(st.hasPendingUserEdit(), "placePort marks the open transaction");
  check(st.plateInputRevision == revision0 + 1, "placePort advances plateInputRevision once");
  check(st.commitPlateEdit(), "the pick pushes an undo step");
  check(st.editHistoryStats().undoDepth == depth0 + 1, "exactly one undo step");
  check(st.undoLabel() == "Place outlet", "the step is labelled \"Place outlet\": " + st.undoLabel());
  check(samePort(st.plate.channels.outlet, cryo::PortRegion{placed}) &&
            samePort(st.plate.channels.inlet, inlet0),
        "the outlet is the picked box, the inlet untouched");
  // The next frame's empty transaction pushes nothing more.
  st.beginPlateEdit();
  check(!st.commitPlateEdit() && st.editHistoryStats().undoDepth == depth0 + 1,
        "an idle frame after the pick adds no step");

  check(st.undoPlateEdit(), "undo runs");
  check(samePort(st.plate.channels.outlet, outlet0) && samePort(st.plate.channels.inlet, inlet0),
        "undo restores the previous ports");
  check(st.editHistoryStats().undoDepth == depth0, "one undo consumes the pick's one step");
  check(st.redoPlateEdit() && samePort(st.plate.channels.outlet, cryo::PortRegion{placed}),
        "redo re-applies the pick");

  // Headless: outside a transaction the mark is a no-op and nothing records.
  cryo::app::AppState headless;
  headless.loadPlateDesignPreset("waterblock");
  applyPortPlacement(headless, PortEnd::Inlet, placed);
  check(!headless.hasPendingUserEdit() && headless.editHistoryStats().undoDepth == 0 &&
            samePort(headless.plate.channels.inlet, cryo::PortRegion{placed}),
        "outside a transaction the write lands and records nothing");
}

void testWireframe() {
  const cryo::PortRegion box = cryo::PortBox{{1 * mm, 2 * mm, 3 * mm}, {4 * mm, 6 * mm, 8 * mm}};
  const Vec3 origin{-30 * mm, -10 * mm, 5 * mm};
  const auto edges = portWireframeEdges(box, origin);
  const Vec3 lo{-29 * mm, -8 * mm, 8 * mm}, hi{-26 * mm, -4 * mm, 13 * mm};
  std::array<int, 3> perAxis{};
  bool ok = true;
  for (const auto& e : edges) {
    int moving = -1, changed = 0;
    for (int a = 0; a < 3; ++a) {
      for (const auto& p : e)
        ok &= near(p[a], lo[a], 1e-15) || near(p[a], hi[a], 1e-15);
      if (e[0][a] != e[1][a]) { moving = a; ++changed; }
    }
    ok &= changed == 1 && moving >= 0 && near(std::abs(e[1][moving] - e[0][moving]),
                                              hi[moving] - lo[moving], 1e-15);
    if (moving >= 0) ++perAxis[static_cast<std::size_t>(moving)];
  }
  check(ok && perAxis == std::array<int, 3>{4, 4, 4},
        "12 axis-aligned edges on the box corners, offset by the bounds min, 4 per axis");
  for (std::size_t i = 0; i < edges.size(); ++i)
    for (std::size_t j = i + 1; j < edges.size(); ++j)
      check(edges[i] != edges[j], "no duplicate edge");
  const cryo::PortRegion sphere = cryo::PortSphere{{5 * mm, 5 * mm, 5 * mm}, 1 * mm};
  const auto cube = portWireframeEdges(sphere, {0, 0, 0});
  check(near(cube[0][0][0], 4 * mm, 1e-15) && near(cube[0][1][0], 6 * mm, 1e-15) &&
            near(cube[11][0][2], 4 * mm, 1e-15) && near(cube[11][1][2], 6 * mm, 1e-15),
        "a sphere port draws as its bounding cube");
}
}  // namespace

int main() {
  testToolsAndOffer();
  testRefusals();
  testCommit();
  testOnePickOneUndoStep();
  testWireframe();
  if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
  return failures ? 1 : 0;
}
