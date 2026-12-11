// E18 2B.4 — cryostudio::port_placement_model: the Place inlet / Place outlet tools' model.
// Acceptance test 7, refusal cases (spec 2B): portClickRefusal with a SourceBody owner, the IHS
// surface index and a box overlapping the other port are each non-null. Also: the accepted pick
// sizes the box through the CAD probe, every other refusal the spec lists, the gesture rules,
// one pick inside one shell transaction is exactly one undo step whose undo restores the previous
// ports, a refused pick changes and marks nothing, and the 12-edge wireframe.
// E18 2B.5 adds the Uniform check half of test 7: checkPorts on the Waterblock preview reads
// "1 channel fed" with the preset ports, the engine's CHANNEL_PORT_UNMATCHED text byte for byte
// with the inlet moved to y 0-2 mm, and on an IHS slab preview equals resolveChannelPorts with zero
// layers. Also: the body-augmented preview passes the body layers as the solve does, the cache
// re-runs only when what it reads changes, the Adaptive status line, and [F] ruling 24's early
// return when a pick reproduces the stored port.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/plate_geometry.hpp"
#include "cryo/plate/channels/label.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"  // channelPortLayers (E18 2A.7)
#include "cryo/plate/stl.hpp"
#include "cryo/types.hpp"
#include "ui/platelab/cad_plan.hpp"
#include "ui/platelab/pick3d_model.hpp"
#include "ui/platelab/placement_preview.hpp"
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

// ---- E18 2B.5: the Uniform port check ----------------------------------------------------------

bool sameWarnings(const std::vector<cryo::SimWarning>& a, const std::vector<cryo::SimWarning>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i].code != b[i].code || a[i].severity != b[i].severity || a[i].message != b[i].message)
      return false;
  return true;
}

std::shared_ptr<const PlacementPreview> previewOf(const cryo::app::AppState& st,
    const std::vector<cryo::SourceBodySpec>& bodies = {},
    const std::optional<cryo::IhsBlockSpec>& ihs = std::nullopt) {
  return std::make_shared<const PlacementPreview>(buildPlacementPreview(*st.plate.mesh,
      st.plate.voxelSize, bodies, nullptr, nullptr, st.plate.maxTotalCells,
      st.plate.maxSolidCells, ihs));
}

// Acceptance test 7, Uniform check cases.
void testUniformCheck() {
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock");
  check(!st.plate.discretization, "the legacy Waterblock preset is Uniform/manual");
  const auto& mesh = *st.plate.mesh;
  const cryo::PortRegion inlet = *st.plate.channels.inlet;
  const cryo::PortRegion outlet = *st.plate.channels.outlet;
  const auto preview = previewOf(st);
  check(preview->ok && preview->addedLayers == 0 && preview->placements.empty(),
        "the Waterblock preview is the plain plate grid");

  // Preset ports.
  const PortCheck preset = checkPorts(*preview, mesh, inlet, outlet);
  check(preset.ran && preset.feeds && preset.fedChannels == 1 && preset.warnings.empty(),
        "preset ports feed the one channel with no port warning");
  check(preset.status == "1 channel fed", "preset ports read \"1 channel fed\": " + preset.status);
  check(preset.previewNote.empty(), "an uncoarsened preview adds no note");

  // The inlet moved to y 0-2 mm: the label.cpp CHANNEL_PORT_UNMATCHED text, byte for byte.
  const cryo::PortRegion moved = cryo::PortBox{{0.0015, 0, 0}, {0.004, 0.002, 0.008}};
  const PortCheck unmatched = checkPorts(*preview, mesh, moved, outlet);
  check(unmatched.ran && !unmatched.feeds && unmatched.fedChannels == 0,
        "the moved inlet feeds nothing");
  check(unmatched.status ==
            "The inlet port region matched no channel cell (and could not be snapped to one).",
        "the moved inlet shows the engine's unmatched text byte-equal: " + unmatched.status);
  check(std::any_of(unmatched.warnings.begin(), unmatched.warnings.end(), [](const auto& w) {
          return w.code == "CHANNEL_PORT_UNMATCHED" &&
                 w.severity == cryo::WarningSeverity::Critical;
        }),
        "the moved inlet carries the Critical CHANNEL_PORT_UNMATCHED warning");
  const auto direct = cryo::plate::resolveChannelPorts(preview->grid, moved, outlet,
                                                       cryo::plate::meshBounds(mesh).min);
  check(sameWarnings(unmatched.warnings, direct.ports.warnings),
        "the check's warnings are resolveChannelPorts' own, in engine order");

  // IHS slab: the grid gains layers, but the check passes zero layers and no top bound, as the
  // coupled solve does.
  const cryo::IhsBlockSpec slab{0.02, 0.005, 0.02, 0.01, 2};
  const auto ihsPreview = previewOf(st, {}, slab);
  check(ihsPreview->ok && ihsPreview->addedLayers > 0 && ihsPreview->ihs,
        "the IHS preview augments the grid");
  const PortCheck ihs = checkPorts(*ihsPreview, mesh, inlet, outlet);
  const auto ihsDirect = cryo::plate::resolveChannelPorts(ihsPreview->grid, inlet, outlet,
      cryo::plate::meshBounds(mesh).min, 0, std::nullopt);
  check(ihs.ran && ihs.fedChannels == ihsDirect.ports.fedChannelIds.size() &&
            sameWarnings(ihs.warnings, ihsDirect.ports.warnings) &&
            ihs.status == portCheckStatus(ihsDirect.ports.fedChannelIds.size(),
                                          ihsDirect.ports.warnings),
        "the IHS result equals resolveChannelPorts with zero layers: " + ihs.status);
  const auto ihsWithLayers = cryo::plate::resolveChannelPorts(ihsPreview->grid, inlet, outlet,
      cryo::plate::meshBounds(mesh).min, ihsPreview->addedLayers,
      ihsPreview->addedLayers + preview->grid.nz);
  check(!sameWarnings(ihsWithLayers.ports.warnings, ihsDirect.ports.warnings) ||
            ihsWithLayers.ports.fedChannelIds != ihsDirect.ports.fedChannelIds,
        "(control) the IHS case is meaningful");

  // A placed source body: the solve feeds the body trio (addedLayers, plateTopLayer). Without the
  // layers the flush-bottom preset ports touch the room air the body grid adds below the plate.
  cryo::SourceBodySpec die;
  die.id = "die";
  die.x = 0.024; die.y = 0.005; die.w = 0.012; die.d = 0.01; die.h = 0.002; die.power = 10;
  const auto bodyPreview = previewOf(st, {die});
  check(bodyPreview->ok && bodyPreview->addedLayers > 0 && bodyPreview->placements.size() == 1 &&
            bodyPreview->placements[0].status == cryo::plate::BodyPlacement::Placed,
        "the die is placed under the Waterblock");
  const PortCheck body = checkPorts(*bodyPreview, mesh, inlet, outlet);
  const auto bodyDirect = cryo::plate::resolveChannelPorts(bodyPreview->grid, inlet, outlet,
      cryo::plate::meshBounds(mesh).min, bodyPreview->addedLayers,
      bodyPreview->addedLayers + preview->grid.nz);
  check(body.fedChannels == bodyDirect.ports.fedChannelIds.size() &&
            sameWarnings(body.warnings, bodyDirect.ports.warnings),
        "a body preview passes addedLayers and addedLayers + the plate-only nz, as simulate.cpp");
  check(body.feeds && body.status == "1 channel fed",
        "the preset ports still feed the channel with a die hung below: " + body.status);
  // E18 2A.7 (F1-2B-03): the check and simulatePlate take the layers from one engine rule.
  {
    const cryo::plate::ChannelPortLayers none = cryo::plate::channelPortLayers(false, 7, 20);
    const cryo::plate::ChannelPortLayers placed = cryo::plate::channelPortLayers(true, 4, 16);
    check(none.addedLayers == 0 && !none.plateTopLayer && placed.addedLayers == 4 &&
              placed.plateTopLayer == std::optional<std::int64_t>(20),
          "channelPortLayers: zero layers without placed bodies; addedLayers and addedLayers + nz "
          "with them");
    const cryo::plate::ChannelPortLayers bodyLayers =
        cryo::plate::channelPortLayers(true, bodyPreview->addedLayers, preview->grid.nz);
    const auto viaRule = cryo::plate::resolveChannelPorts(bodyPreview->grid, inlet, outlet,
        cryo::plate::meshBounds(mesh).min, bodyLayers.addedLayers, bodyLayers.plateTopLayer);
    const cryo::plate::ChannelPortLayers ihsLayers =
        cryo::plate::channelPortLayers(false, ihsPreview->addedLayers, preview->grid.nz);
    const auto ihsViaRule = cryo::plate::resolveChannelPorts(ihsPreview->grid, inlet, outlet,
        cryo::plate::meshBounds(mesh).min, ihsLayers.addedLayers, ihsLayers.plateTopLayer);
    check(body.fedChannels == viaRule.ports.fedChannelIds.size() &&
              sameWarnings(body.warnings, viaRule.ports.warnings) &&
              ihs.fedChannels == ihsViaRule.ports.fedChannelIds.size() &&
              sameWarnings(ihs.warnings, ihsViaRule.ports.warnings),
          "checkPorts reads the layers channelPortLayers gives, for a body and for an IHS slab");
  }
  const auto bodyNoLayers = cryo::plate::resolveChannelPorts(bodyPreview->grid, inlet, outlet,
      cryo::plate::meshBounds(mesh).min, 0, std::nullopt);
  check(!sameWarnings(bodyNoLayers.ports.warnings, body.warnings),
        "(control) zero layers on the body grid would read a different verdict");

  // Status text rules.
  check(portCheckStatus(2, {}) == "2 channels fed", "plural count");
  check(portCheckStatus(0, {}) == "No channel is fed by both port regions.", "none fed");
  const std::vector<cryo::SimWarning> mixed{
      {"CHANNEL_UNFED", cryo::WarningSeverity::Warning, "Unfed."},
      {"CHANNEL_PORT_LEAK", cryo::WarningSeverity::Critical, "Leak one."},
      {"CHANNEL_PORT_LEAK", cryo::WarningSeverity::Critical, "Leak two."}};
  check(portCheckStatus(1, mixed) == "Leak one. Leak two.", "Critical texts win, joined");
  check(portCheckStatus(1, {mixed[0]}) == "1 channel fed. Unfed.", "a warning follows the count");

  // A coarsened preview: the note rides with the verdict.
  cryo::app::AppState capped;
  capped.loadPlateDesignPreset("waterblock");
  capped.plate.maxSolidCells = 500;
  const auto coarse = previewOf(capped);
  if (coarse->ok && coarse->requestedVoxelSize) {
    const PortCheck c = checkPorts(*coarse, mesh, inlet, outlet);
    check(!c.previewNote.empty() && c.previewNote == placementPreviewNote(coarse.get()),
          "a coarsened preview's note is carried: " + c.previewNote);
  } else {
    check(false, "the capped Waterblock preview is coarsened");
  }
}

// The cache re-runs checkPorts only when what it reads changes.
void testPortCheckCache() {
  using cryo::DiscretizationMode;
  using cryo::WettedMode;
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock");
  const auto* mesh = st.plate.mesh.get();
  const auto inlet = st.plate.channels.inlet;
  const auto outlet = st.plate.channels.outlet;
  const auto preview = previewOf(st);
  PortCheckCache cache;
  const auto refresh = [&](const std::shared_ptr<const PlacementPreview>& p,
                           const std::optional<cryo::PortRegion>& in,
                           const std::optional<cryo::PortRegion>& out, WettedMode mode,
                           bool enabled, DiscretizationMode method) -> const PortCheck& {
    return refreshPortCheck(cache, p, mesh, in, out, mode, enabled, method);
  };
  const auto uniform = DiscretizationMode::Uniform;
  const auto internal = WettedMode::InternalChannels;
  check(refresh(preview, inlet, outlet, internal, true, uniform).status == "1 channel fed" &&
            cache.runs == 1,
        "the first refresh runs the check");
  check(currentPortCheck(cache, inlet, outlet, internal, true, uniform) == &cache.check,
        "the cached verdict is current for these ports");
  (void)refresh(preview, inlet, outlet, internal, true, uniform);
  st.plate.load.sources[0].power = 350;  // a watts edit: not an input of the check
  st.markPlateInputChanged();
  (void)refresh(preview, inlet, outlet, internal, true, uniform);
  check(cache.runs == 1, "unchanged inputs (a watts edit included) do not re-run the check");

  const std::optional<cryo::PortRegion> moved = cryo::PortBox{{0.0015, 0, 0}, {0.004, 0.002, 0.008}};
  check(!currentPortCheck(cache, moved, outlet, internal, true, uniform),
        "a port edited this frame has no current verdict until the refresh");
  check(!refresh(preview, moved, outlet, internal, true, uniform).feeds && cache.runs == 2,
        "a port change re-runs it");
  const auto rebuilt = previewOf(st);
  (void)refresh(rebuilt, moved, outlet, internal, true, uniform);
  check(cache.runs == 3, "a rebuilt preview grid re-runs it");

  check(!refresh(rebuilt, moved, outlet, internal, true, DiscretizationMode::Adaptive).ran &&
            cache.runs == 3 &&
            !currentPortCheck(cache, moved, outlet, internal, true, DiscretizationMode::Adaptive),
        "Adaptive runs no Uniform check");
  check(!refresh(rebuilt, moved, outlet, internal, false, uniform).ran && cache.runs == 3,
        "channels off runs no check");
  check(!refresh(rebuilt, moved, outlet, WettedMode::Bath, true, uniform).ran && cache.runs == 3,
        "a bath runs no check");
  check(!refresh(rebuilt, moved, std::nullopt, internal, true, uniform).ran && cache.runs == 3,
        "a missing port runs no check");
  check(!refresh(nullptr, moved, outlet, internal, true, uniform).ran && cache.runs == 3,
        "no preview runs no check");
  check(refresh(rebuilt, inlet, outlet, internal, true, uniform).feeds && cache.runs == 4,
        "back to Uniform with both ports re-runs it");

  PlacementPreview broken;
  broken.ok = false;
  broken.error = "Voxel grid too large";
  const auto brokenPtr = std::make_shared<const PlacementPreview>(broken);
  const PortCheck& unavailable = refresh(brokenPtr, inlet, outlet, internal, true, uniform);
  check(!unavailable.ran && unavailable.status == "Port check unavailable: Voxel grid too large" &&
            cache.runs == 4,
        "a preview that failed names why and runs nothing: " + unavailable.status);
}

void testAdaptiveStatus() {
  using cryo::app::PlateSolveCompletion;
  check(adaptivePortStatus(std::nullopt, true, true) == "Prepare / check Adaptive checks the ports.",
        "no report yet");
  cryo::app::PlatePreparationReport report;
  report.completion = PlateSolveCompletion::Completed;
  check(adaptivePortStatus(report, false, true) == "Prepare / check Adaptive checks the ports.",
        "a report for earlier inputs is not shown as the verdict");
  check(adaptivePortStatus(report, true, true) ==
            "Prepare / check Adaptive: both ports feed the channels.",
        "a completed report");
  report.completion = PlateSolveCompletion::Failed;
  cryo::app::PlatePreparationDiagnostic thin;
  thin.code = "THIN_FEATURE_LOST";
  thin.severity = cryo::WarningSeverity::Warning;
  thin.message = "thin";
  cryo::app::PlatePreparationDiagnostic port;
  port.code = "E16_ADAPTIVE_UNAVAILABLE";
  port.severity = cryo::WarningSeverity::Critical;
  port.message = "An internal cavity is not fed by both physical ports; no uniform-h "
                 "substitution is permitted.";
  report.diagnostics = {thin, port};
  check(adaptivePortStatus(report, true, true) ==
            "Prepare / check Adaptive refused before the port check; review its diagnostics.",
        "a report that failed before the geometry prepared is not a port verdict");
  report.mesh = cryo::app::PlateMeshStatistics{};
  check(adaptivePortStatus(report, true, true) == port.message,
        "a prepared geometry that failed shows the port verdict's text");
  report.completion = PlateSolveCompletion::Cancelled;
  check(adaptivePortStatus(report, true, true) ==
            "Prepare / check Adaptive was cancelled before the port check.",
        "a cancelled report");
}


// 2B.5 review: preparePlateReport checks the ports only when the prepared input carries channels.
// Without them (here two-phase from a cycle that was never solved) a Completed report is no port
// verdict, so the line must not read as a pass, whatever the report says.
void testAdaptiveStatusWithoutChannelFlow() {
  using cryo::app::PlateSolveCompletion;
  const std::string neutral =
      "Prepare / check Adaptive checks the ports once the channel flow is set.";
  const std::string pass = "Prepare / check Adaptive: both ports feed the channels.";
  cryo::app::PlatePreparationReport report;
  report.completion = PlateSolveCompletion::Completed;
  report.mesh = cryo::app::PlateMeshStatistics{};
  check(adaptivePortStatus(report, true, false) == neutral,
        "a completed report without a channel flow is not a pass");
  check(adaptivePortStatus(std::nullopt, true, false) == neutral, "no report, no channel flow");
  check(adaptivePortStatus(report, false, false) == neutral, "an earlier report, no channel flow");
  report.completion = PlateSolveCompletion::Failed;
  check(adaptivePortStatus(report, true, false) == neutral,
        "a failed report without a channel flow is no port verdict either");

  // The state the review reproduced: the Waterblock, two-phase from a cycle with no cycle solved.
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock");
  st.plate.channels.phase = cryo::ChannelPhase::TwoPhase;
  st.plate.channels.source = cryo::app::ChannelsSource::FromCycle;
  st.cycleResult.reset();
  check(st.plate.channels.enabled && st.plate.channels.inlet && st.plate.channels.outlet,
        "(control) the preset has channels on with both ports");
  const auto input = st.plateInput();
  check(input.has_value() && !input->channels.has_value() && !st.effectiveChannelSpec(),
        "(control) the prepared input carries no channels, so Prepare checks no port");
  report.completion = PlateSolveCompletion::Completed;
  check(adaptivePortStatus(report, true, st.effectiveChannelSpec().has_value()) != pass,
        "the card's status for that state is not the pass text");
}

// [F] ruling 24: a pick that reproduces the stored port marks and advances nothing.
void testUnchangedPickIsNoEdit() {
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock");
  st.beginPlateEdit();
  (void)st.commitPlateEdit();
  const auto stored = std::get<cryo::PortBox>(*st.plate.channels.outlet);
  const auto revision0 = st.plateInputRevision;
  const auto depth0 = st.editHistoryStats().undoDepth;
  st.beginPlateEdit();
  applyPortPlacement(st, PortEnd::Outlet, stored);
  check(!st.hasPendingUserEdit(), "re-picking the stored box marks nothing");
  check(st.plateInputRevision == revision0, "re-picking the stored box keeps plateInputRevision");
  check(!st.commitPlateEdit() && st.editHistoryStats().undoDepth == depth0,
        "re-picking the stored box pushes no undo step");
  cryo::PortBox shifted = stored;
  shifted.max[0] += 0.0005;
  st.beginPlateEdit();
  applyPortPlacement(st, PortEnd::Outlet, shifted);
  check(st.hasPendingUserEdit() && st.plateInputRevision == revision0 + 1 && st.commitPlateEdit() &&
            st.editHistoryStats().undoDepth == depth0 + 1,
        "a different box still marks, advances and pushes one step");
  // A sphere port replaced by a box is a change even when the box spans the sphere's cube.
  st.plate.channels.inlet = cryo::PortSphere{{0.003, 0.01, 0.004}, 0.001};
  const auto revision1 = st.plateInputRevision;
  st.beginPlateEdit();
  applyPortPlacement(st, PortEnd::Inlet, cryo::PortBox{{0.002, 0.009, 0.003}, {0.004, 0.011, 0.005}});
  check(st.hasPendingUserEdit() && st.plateInputRevision == revision1 + 1,
        "a box replacing a sphere port is an edit");
  (void)st.commitPlateEdit();
}
}  // namespace

int main() {
  testToolsAndOffer();
  testRefusals();
  testCommit();
  testOnePickOneUndoStep();
  testWireframe();
  {
    const cryo::PortRegion inlet = cryo::PortBox{{0,0,0},{.004,.020,.008}};
    const cryo::PortRegion outlet = cryo::PortBox{{.050,0,0},{.054,.020,.008}};
    const Vec3 datum{.100, .200, .300};
    const cryostudio::CursorRay fromLeft{{0,.210,.304},{1,0,0}};
    const auto visible = pickPlatePort(inlet, outlet, datum, fromLeft, .100, false, 1e-9);
    check(visible && visible->end == PortEnd::Inlet && near(visible->distance, .100),
          "selects the closest exposed port in translated plate coordinates");
    check(!pickPlatePort(inlet, outlet, datum, fromLeft, .09, false, 1e-9),
          "foreground solid shields both ports");
    const auto through = pickPlatePort(std::nullopt, outlet, datum, fromLeft, .09, true, 1e-9);
    check(through && through->end == PortEnd::Outlet, "explicit through-selection reaches a buried port");
    check(!pickPlatePort(inlet, outlet, datum, {{0,.24,.304},{1,0,0}}, std::nullopt, true, 0),
          "ray parallel to and outside port envelopes misses");
  }
  testUniformCheck();
  testPortCheckCache();
  testAdaptiveStatus();
  testAdaptiveStatusWithoutChannelFlow();
  testUnchangedPickIsNoEdit();
  if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
  return failures ? 1 : 0;
}
