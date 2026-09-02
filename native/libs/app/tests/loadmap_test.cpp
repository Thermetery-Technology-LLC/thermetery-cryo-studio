// ============================================================================================
// loadmap_test.cpp (labels cpu;app) — the load-map editor pure module (cryo/app/loadmap.hpp),
// transliterated behaviour of src/ui/platelab/loadMapModel.ts (the non-rendering half of
// LoadMapEditor.tsx):
//   - layoutLoadMap centering (xMidYMid meet) + plateFootprint default/from-bounds;
//   - dragSources single-member Move (snap→clamp, incl. a negative-delta case + the plateW−w<0
//     degenerate that clamps hi to 0, the off-grid snap-before-clamp order pin) and Resize
//     (floors at kSnapM, ignores the selection), plus the dead-drag guard (idx>=count) —
//     single-member group drag ≡ the old dragRect expectations (the contract guarantee);
//   - multi-select: ctrl-click toggle (no drag), rigid anchor-snapped group drag (off-grid
//     anchor, two rects), no-move collapse-to-single, marquee replace vs ctrl-additive union,
//     bare vs ctrl background click, reindexAfterRemove;
//   - withTypedGeom X/Y/W/D snap+clamp edges (mirror commitX/Y/W/D);
//   - withAddedSource (centered, label "src {n+1}", power 100, NO upper clamp);
//   - withDuplicatedSource label rules (present+non-empty → "{label} copy"; nullopt/empty → none);
//   - applyPreset for all three presets (unknown id → nullopt; byte-exact warn on a too-big
//     preset over a 40×40 plate; fits → warn cleared);
//   - applyLoadSources: linked coldplate mirrors totalPower AND re-stales even at the same total;
//     unlinked / no-coldplate never writes a node (cycleStale untouched); FIRST-match only.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/plate_geometry.hpp"
#include "cryo/plate/voxelize.hpp"  // ihsSpreadRatio (E8β preset-slab clamp pin)
#include "cryo/types.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::HeatSourceRect;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// toBeCloseTo(expected, digits): |actual - expected| < 0.5 * 10^-digits (Vitest semantics).
bool closeTo(double actual, double expected, int digits) {
  return std::abs(actual - expected) < 0.5 * std::pow(10, -digits);
}

HeatSourceRect rect(double x, double y, double w, double d, double power,
                    std::optional<std::string> label = std::nullopt) {
  HeatSourceRect r;
  r.x = x;
  r.y = y;
  r.w = w;
  r.d = d;
  r.power = power;
  r.label = std::move(label);
  return r;
}

double coldPlateQ(const AppState& st, const std::string& id) {
  for (const PartNode& n : st.nodes)
    if (n.id == id) return std::get<ColdPlateData>(n.data).Q;
  return -1;
}

}  // namespace

int main() {
  // ============================================================================
  // layoutLoadMap — native-only xMidYMid meet centering
  // ============================================================================
  {
    // vbW=vbH=60; s=min(120/60, 100/60)=100/60; centered: originX split, originY zero.
    LoadMapLayout L = layoutLoadMap(120, 100, 54, 54);
    check(closeTo(L.pxPerMm, 100.0 / 60.0, 12), "layout: pxPerMm = min(availW/vbW, availH/vbH)");
    check(closeTo(L.originX, 10, 9), "layout: originX centered = (120 - 60*s)/2 = 10");
    check(closeTo(L.originY, 0, 9), "layout: originY = (100 - 60*s)/2 = 0 (tight axis)");
    // width-limited case: s from height instead.
    LoadMapLayout W = layoutLoadMap(100, 200, 54, 54);
    check(closeTo(W.pxPerMm, 100.0 / 60.0, 12), "layout: width-limited pxPerMm");
    check(closeTo(W.originX, 0, 9), "layout: width-limited originX = 0");
    check(closeTo(W.originY, 50, 9), "layout: width-limited originY = (200-100)/2 = 50");
  }

  // ============================================================================
  // plateFootprint
  // ============================================================================
  {
    check(plateFootprint(std::nullopt).W == 0.06 && plateFootprint(std::nullopt).D == 0.06,
          "footprint: no-mesh default 0.06 x 0.06 m");
    std::optional<std::array<std::array<double, 3>, 2>> bounds =
        std::array<std::array<double, 3>, 2>{
            std::array<double, 3>{0.01, 0.02, 0.0}, std::array<double, 3>{0.11, 0.10, 0.02}};
    PlateFootprint f = plateFootprint(bounds);
    check(closeTo(f.W, 0.10, 9), "footprint: W = bbox x extent");
    check(closeTo(f.D, 0.08, 9), "footprint: D = bbox y extent");
  }

  // ============================================================================
  // dragSources — single-member Move. The contract guarantees a single-member
  // group drag reproduces the old dragRect Move math exactly; each case starts the drag via
  // beginDrag (which captures orig = sources[idx], members = the grabbed rect alone).
  // ============================================================================
  {
    // Positive-delta move: startX=10mm, px=30mm -> dxM=+0.02; startY=20mm, py=10mm ->
    // dyM=-fromMm(10-20)=+0.01. o=(0.01,0.01,0.01,0.01). plate 0.06 x 0.06.
    LoadMapUiState st;
    std::vector<HeatSourceRect> sources{rect(0.01, 0.01, 0.01, 0.01, 100, std::string("die"))};
    beginDrag(st, sources, 0, DragMode::Move, false, 10, 20);
    auto r = dragSources(st, sources, 30, 10, 0.06, 0.06);
    check(r.has_value(), "move+: produces sources");
    check(r && closeTo(r->at(0).x, clamp(snapM(0.01 + 0.02), 0, 0.05), 9), "move+: x snap+clamp");
    check(r && closeTo(r->at(0).y, clamp(snapM(0.01 + 0.01), 0, 0.05), 9), "move+: y snap+clamp");
    check(r && r->at(0).power == 100 && r->at(0).label == std::string("die"),
          "move+: power/label ride along");
    check(st.drag.has_value() && st.drag->moved, "move+: pointer past kClickEpsMm -> moved");
  }
  {
    // Negative-delta move landing cleanly positive: startX=30mm, px=20mm -> dxM=-0.01.
    LoadMapUiState st;
    std::vector<HeatSourceRect> sources{rect(0.02, 0.02, 0.01, 0.01, 50, std::nullopt)};
    beginDrag(st, sources, 0, DragMode::Move, false, 30, 0);
    auto r = dragSources(st, sources, 20, 0, 0.06, 0.06);
    check(r && closeTo(r->at(0).x, 0.01, 9), "move-: negative dx lands at 0.01");
    check(r && closeTo(r->at(0).y, 0.02, 9), "move-: dy=0 keeps y");
  }
  {
    // Negative-delta JS-round case: intermediate o.x+dxM = -0.00025 (q = -0.5). snapM rounds the
    // negative half UP toward +Inf (JS Math.round: floor(q+0.5)=floor(0)=0), then clamp lo 0 -> 0.
    // px=-0.25mm -> dxM=fromMm(-0.25)=-0.00025; o.x=0.
    LoadMapUiState st;
    std::vector<HeatSourceRect> sources{rect(0.0, 0.005, 0.01, 0.01, 10, std::nullopt)};
    beginDrag(st, sources, 0, DragMode::Move, false, 0, 0);
    auto r = dragSources(st, sources, -0.25, 0, 0.06, 0.06);
    check(r && r->at(0).x == 0.0, "move JS-round: snapM(-0.00025) rounds up to -0, clamp lo -> 0.0");
  }
  {
    // Snap-BEFORE-clamp ORDER pin (N7 review): an OFF-GRID clamp boundary distinguishes the
    // orders. plateW=0.0247 (not a 0.5mm multiple), o=(x 0.01, w 0.005) -> hi = 0.0197.
    // Big +dx: snap(0.11)=0.11 -> anchor-snapped delta clamped so x lands 0.0197 (snap->clamp).
    // The swapped order would give 0.0195. Hardcoded literal (NOT computed — anti-tautology).
    LoadMapUiState st;
    std::vector<HeatSourceRect> sources{rect(0.01, 0.0, 0.005, 0.005, 10, std::nullopt)};
    beginDrag(st, sources, 0, DragMode::Move, false, 0, 0);
    auto r = dragSources(st, sources, 100, 0, 0.0247, 0.06);  // dxM = +0.1
    check(r && closeTo(r->at(0).x, 0.0197, 12), "move order-pin: off-grid hi keeps 0.0197");
    check(r && !(closeTo(r->at(0).x, 0.0195, 12)), "move order-pin: NOT the clamp->snap 0.0195");
  }
  {
    // Degenerate: source wider than the plate -> hi = max(0, plateW - o.w) = 0, so x clamps to 0
    // regardless of the (positive) snapped intermediate. o.w=0.08 > plateW=0.06.
    LoadMapUiState st;
    std::vector<HeatSourceRect> sources{rect(0.02, 0.02, 0.08, 0.08, 10, std::nullopt)};
    beginDrag(st, sources, 0, DragMode::Move, false, 0, 0);
    auto r = dragSources(st, sources, 50, -50, 0.06, 0.06);  // pushes x/y positive; hi is 0
    check(r && r->at(0).x == 0.0, "move degenerate: plateW-w<0 -> clamp hi 0 -> x=0");
    check(r && r->at(0).y == 0.0, "move degenerate: plateD-d<0 -> clamp hi 0 -> y=0");
  }

  // ============================================================================
  // dragSources — Resize: edits only the grabbed rect's w/d, ignores selection.
  // ============================================================================
  {
    // Shrink below the floor: o.w=0.01, dxM large-negative -> snapM(neg) clamps up to kSnapM.
    LoadMapUiState st;
    st.selected = {0, 1};  // pre-existing multi-selection must be left untouched by a resize
    std::vector<HeatSourceRect> sources{rect(0.01, 0.01, 0.01, 0.01, 100, std::nullopt),
                                        rect(0.03, 0.03, 0.01, 0.01, 200, std::nullopt)};
    beginDrag(st, sources, 0, DragMode::Resize, false, 0, 0);
    check((st.selected == std::set<int>{0, 1}), "resize: selection UNTOUCHED");
    check(st.drag.has_value() && st.drag->members.size() == 1 && st.drag->members[0].idx == 0,
          "resize: members = grabbed rect alone");
    auto r = dragSources(st, sources, -50, 50, 0.06, 0.06);  // dxM=-0.05, dyM=-0.05
    check(r && r->at(0).w == kSnapM, "resize: w floors at kSnapM");
    check(r && r->at(0).d == kSnapM, "resize: d floors at kSnapM");
    check(r && r->at(0).x == 0.01 && r->at(0).y == 0.01, "resize: x/y unchanged (edits w/d only)");
    check(r && r->at(1).w == 0.01 && r->at(1).x == 0.03, "resize: the other rect is untouched");
  }
  {
    // Normal resize: grow. dxM=+0.01 -> w=clamp(snapM(0.01+0.01), kSnapM, plateW-o.x=0.05).
    LoadMapUiState st;
    std::vector<HeatSourceRect> sources{rect(0.01, 0.01, 0.01, 0.01, 100, std::nullopt)};
    beginDrag(st, sources, 0, DragMode::Resize, false, 0, 0);
    auto r = dragSources(st, sources, 10, -10, 0.06, 0.06);  // dxM=+0.01, dyM=+0.01
    check(r && closeTo(r->at(0).w, clamp(snapM(0.02), kSnapM, 0.05), 9), "resize: w snap+clamp hi");
    check(r && closeTo(r->at(0).d, clamp(snapM(0.02), kSnapM, 0.05), 9), "resize: d snap+clamp hi");
  }
  {
    // A row editor may commit metadata after pointer-down. Pointer movement remains absolute to
    // the captured geometry, while the current power/label/contact fields must survive.
    LoadMapUiState moveState;
    moveState.selected = {0, 1};
    std::vector<HeatSourceRect> originals{
        rect(0.0073, 0.0041, 0.01, 0.01, 100, std::string("a")),
        rect(0.02, 0.02, 0.01, 0.01, 200, std::string("b"))};
    originals[0].contactResistance = 10;
    originals[1].contactResistance = 20;
    beginDrag(moveState, originals, 0, DragMode::Move, false, 0, 0);

    std::vector<HeatSourceRect> current = originals;
    current[0].x = 0.03;
    current[0].y = 0.03;
    current[0].w = 0.02;
    current[0].d = 0.02;
    current[0].power = 111;
    current[0].label = "edited a";
    current[0].contactResistance = 11;
    current[1].x = 0.04;
    current[1].y = 0.04;
    current[1].w = 0.015;
    current[1].d = 0.015;
    current[1].power = 222;
    current[1].label = "edited b";
    current[1].contactResistance = 22;

    auto moved = dragSources(moveState, current, 1.1, -1.1, 0.06, 0.06);
    check(moved && closeTo(moved->at(0).x, 0.0085, 12) &&
              closeTo(moved->at(0).y, 0.005, 12) && moved->at(0).w == originals[0].w &&
              moved->at(0).d == originals[0].d,
          "move snapshot: pointer-down geometry wins over later geometry edits");
    check(moved && moved->at(0).power == 111 && moved->at(0).label == "edited a" &&
              moved->at(0).contactResistance == std::optional<double>{11} &&
              moved->at(1).power == 222 && moved->at(1).label == "edited b" &&
              moved->at(1).contactResistance == std::optional<double>{22},
          "move snapshot: current metadata survives for every member");
    check(moved && closeTo(moved->at(1).x, 0.0212, 12) &&
              closeTo(moved->at(1).y, 0.0209, 12) && moved->at(1).w == originals[1].w &&
              moved->at(1).d == originals[1].d,
          "group snapshot: every member keeps its pointer-down geometry");

    LoadMapUiState resizeState;
    beginDrag(resizeState, originals, 0, DragMode::Resize, false, 0, 0);
    auto resized = dragSources(resizeState, current, 10, -10, 0.06, 0.06);
    check(resized && resized->at(0).x == originals[0].x && resized->at(0).y == originals[0].y &&
              closeTo(resized->at(0).w, 0.02, 12) && closeTo(resized->at(0).d, 0.02, 12),
          "resize snapshot: pointer-down geometry remains authoritative");
    check(resized && resized->at(0).power == 111 && resized->at(0).label == "edited a" &&
              resized->at(0).contactResistance == std::optional<double>{11},
          "resize snapshot: current metadata survives");
  }
  {
    // Dead-drag guard: drag.idx >= sources.size() -> nullopt.
    // Constructed directly (beginDrag would never capture an out-of-range idx).
    LoadMapUiState st;
    LoadMapDrag d;
    d.idx = 3;
    d.mode = DragMode::Move;
    d.orig = rect(0, 0, 0.01, 0.01, 10, std::nullopt);
    st.drag = d;
    std::vector<HeatSourceRect> sources{rect(0, 0, 0.01, 0.01, 10, std::nullopt),
                                        rect(0, 0, 0.01, 0.01, 10, std::nullopt)};
    check(!dragSources(st, sources, 5, 5, 0.06, 0.06).has_value(),
          "dead-drag: idx>=size returns nullopt");
  }
  {
    // No drag at all -> nullopt.
    LoadMapUiState st;
    std::vector<HeatSourceRect> sources{rect(0, 0, 0.01, 0.01, 10, std::nullopt)};
    check(!dragSources(st, sources, 5, 5, 0.06, 0.06).has_value(), "no-drag: nullopt");
  }

  // ============================================================================
  // Multi-select: ctrl-click toggle, group drag, no-move collapse.
  // ============================================================================
  {
    // ctrl-click toggles membership and starts NO drag.
    LoadMapUiState st;
    std::vector<HeatSourceRect> sources{rect(0.01, 0.01, 0.01, 0.01, 100, std::nullopt),
                                        rect(0.02, 0.02, 0.01, 0.01, 100, std::nullopt)};
    beginDrag(st, sources, 1, DragMode::Move, true, 5, 5);
    check(!st.drag.has_value(), "ctrl-click: no drag started");
    check(st.selected.size() == 1 && st.selected.count(1) == 1, "ctrl-click: idx 1 toggled IN");
    beginDrag(st, sources, 1, DragMode::Move, true, 5, 5);
    check(!st.drag.has_value() && st.selected.count(1) == 0, "ctrl-click again: idx 1 toggled OUT");
  }
  {
    // Rigid group drag with an OFF-GRID anchor: the anchor lands on the 0.5 mm grid, the whole
    // group shifts by that one delta (relative offsets preserved, power/label ride along).
    // rect0 anchor x=7.3mm y=4.1mm off-grid; drag +1.1mm both axes -> anchor -> (8.5mm, 5.0mm),
    // delta = (0.0012, 0.0009). startX=0 px=1.1 -> dxM=+0.0011; startY=0 py=-1.1 -> dyM=+0.0011.
    LoadMapUiState st;
    st.selected = {0, 1};  // both selected -> grabbing a member is a group drag
    std::vector<HeatSourceRect> sources{rect(0.0073, 0.0041, 0.01, 0.01, 100, std::string("a")),
                                        rect(0.02, 0.02, 0.01, 0.01, 200, std::string("b"))};
    beginDrag(st, sources, 0, DragMode::Move, false, 0, 0);
    check(st.drag.has_value() && st.drag->members.size() == 2 && st.drag->collapseTo == 0,
          "group drag: both members captured, collapseTo = grabbed idx");
    check((st.selected == std::set<int>{0, 1}), "group drag: selection unchanged at drag start");
    auto r = dragSources(st, sources, 1.1, -1.1, 0.06, 0.06);
    check(r.has_value() && st.drag->moved, "group drag: moved past threshold");
    // anchor snaps onto the grid
    check(r && closeTo(r->at(0).x, 0.0085, 12), "group drag: anchor x lands 0.0085 (on grid)");
    check(r && closeTo(r->at(0).y, 0.005, 12), "group drag: anchor y lands 0.005 (on grid)");
    // the SAME delta applies to member 1 (rigid: relative offset preserved)
    check(r && closeTo(r->at(1).x, 0.0212, 12), "group drag: member x = orig + same delta");
    check(r && closeTo(r->at(1).y, 0.0209, 12), "group drag: member y = orig + same delta");
    check(r && closeTo((r->at(1).x - r->at(0).x), (0.02 - 0.0073), 12),
          "group drag: rigid (relative x spacing preserved)");
    check(r && r->at(0).power == 100 && r->at(0).label == std::string("a") &&
              r->at(1).power == 200 && r->at(1).label == std::string("b"),
          "group drag: power/label ride along per member");
  }
  {
    // No-move click of a group member collapses the selection to that member.
    LoadMapUiState st;
    st.selected = {0, 1, 2};
    std::vector<HeatSourceRect> sources{rect(0.01, 0.01, 0.01, 0.01, 1, std::nullopt),
                                        rect(0.02, 0.02, 0.01, 0.01, 1, std::nullopt),
                                        rect(0.03, 0.03, 0.01, 0.01, 1, std::nullopt)};
    beginDrag(st, sources, 1, DragMode::Move, false, 5, 5);
    check(st.selected.size() == 3, "collapse: selection unchanged during the down");
    endDrag(st);  // no dragSources between down and up -> moved stays false
    check(!st.drag.has_value(), "collapse: drag cleared");
    check(st.selected.size() == 1 && st.selected.count(1) == 1,
          "collapse: no-move click single-selects the grabbed member");
  }
  {
    // A sub-threshold pointer move still applies absolute geometry (and therefore still routes
    // through applyLoadSources in the painter), but remains click-classified for release.
    LoadMapUiState st;
    st.selected = {0, 1};
    std::vector<HeatSourceRect> sources{rect(0.0073, 0.0041, 0.01, 0.01, 100, std::nullopt),
                                        rect(0.02, 0.02, 0.01, 0.01, 200, std::nullopt)};
    beginDrag(st, sources, 0, DragMode::Move, false, 0, 0);
    auto r = dragSources(st, sources, 0.1, 0, 0.06, 0.06);
    check(r.has_value() && closeTo(r->at(0).x, 0.0075, 12),
          "sub-threshold move: replacement geometry is still produced");
    check(st.drag.has_value() && !st.drag->moved,
          "sub-threshold move: moved remains false for click classification");
    endDrag(st);
    check((st.selected == std::set<int>{0}),
          "sub-threshold group move: release still collapses to grabbed member");
  }
  {
    // A MOVED group drag does NOT collapse on release (moved guard).
    LoadMapUiState st;
    st.selected = {0, 1};
    std::vector<HeatSourceRect> sources{rect(0.01, 0.01, 0.01, 0.01, 1, std::nullopt),
                                        rect(0.02, 0.02, 0.01, 0.01, 1, std::nullopt)};
    beginDrag(st, sources, 0, DragMode::Move, false, 0, 0);
    dragSources(st, sources, 5, -5, 0.06, 0.06);  // big move -> moved = true
    endDrag(st);
    check((st.selected == std::set<int>{0, 1}), "moved group drag: selection preserved (no collapse)");
  }

  // ============================================================================
  // Marquee: replace vs additive union, bare vs ctrl background click.
  // Source 0 svg AABB {10,40,10,10}; source 1 svg AABB {40,5,10,10}; Dmm=60.
  // ============================================================================
  {
    const std::vector<HeatSourceRect> src{rect(0.01, 0.01, 0.01, 0.01, 100, std::nullopt),
                                          rect(0.04, 0.045, 0.01, 0.01, 50, std::nullopt)};
    // Replace: a moved full-plate band selects both, discarding the prior selection.
    LoadMapUiState st;
    st.selected = {5};  // stale prior selection -> replaced
    beginMarquee(st, false, 0, 0);
    moveMarquee(st, 60, 60);
    check(st.marquee.has_value() && st.marquee->moved, "marquee replace: moved flips");
    endMarquee(st, src, 60, 60, 60);
    check(!st.marquee.has_value(), "marquee replace: marquee cleared");
    check((st.selected == std::set<int>{0, 1}), "marquee replace: selection = hits (prior dropped)");

    // Additive: ctrl-held band UNIONS its hits with the existing selection.
    LoadMapUiState st2;
    st2.selected = {5};
    beginMarquee(st2, true, 8, 38);  // ctrl at pointer-down -> additive
    moveMarquee(st2, 22, 52);
    endMarquee(st2, src, 60, 22, 52);  // band {8,38,14,14} hits only source 0
    check((st2.selected == std::set<int>{0, 5}), "marquee additive: union with existing selection");
  }
  {
    const std::vector<HeatSourceRect> src{rect(0.01, 0.01, 0.01, 0.01, 100, std::nullopt)};
    // Bare (no-move) background click clears the selection.
    LoadMapUiState st;
    st.selected = {0};
    beginMarquee(st, false, 5, 5);
    endMarquee(st, src, 60, 5, 5);  // no moveMarquee -> moved stays false
    check(st.selected.empty() && !st.marquee.has_value(), "bare bg click: clears selection");
    // ctrl-held (no-move) background click preserves the selection.
    LoadMapUiState st2;
    st2.selected = {0};
    beginMarquee(st2, true, 5, 5);
    endMarquee(st2, src, 60, 5, 5);
    check((st2.selected == std::set<int>{0}), "ctrl bg click: preserves selection");
  }

  // ============================================================================
  // withTypedGeom — snap+clamp exactly like the drag path.
  // ============================================================================
  {
    const std::vector<HeatSourceRect> src{rect(0.01, 0.01, 0.01, 0.01, 100, std::string("s"))};
    // X in-range: clamp(snapM(fromMm(20)), 0, plateW - w = 0.05) = 0.02.
    auto x = withTypedGeom(src, 0, GeomField::X, 20, 0.06, 0.06);
    check(x && closeTo(x->at(0).x, 0.02, 9), "typed X: in-range 20mm -> 0.02");
    check(x && x->at(0).w == 0.01 && x->at(0).power == 100 && x->at(0).label == std::string("s"),
          "typed X: other fields ride along");
    // X clamp hi: 100mm snaps to 0.1, clamps to plateW - w = 0.05.
    auto xhi = withTypedGeom(src, 0, GeomField::X, 100, 0.06, 0.06);
    check(xhi && closeTo(xhi->at(0).x, 0.05, 9), "typed X: clamps to plateW - w = 0.05");
    // X negative JS-round: -0.25mm -> snapM(-0.00025) rounds up to 0, clamp lo -> 0.
    auto xlo = withTypedGeom(src, 0, GeomField::X, -0.25, 0.06, 0.06);
    check(xlo && xlo->at(0).x == 0.0, "typed X: negative half rounds up, clamps to 0");
    // Y in-range.
    auto y = withTypedGeom(src, 0, GeomField::Y, 20, 0.06, 0.06);
    check(y && closeTo(y->at(0).y, 0.02, 9), "typed Y: in-range 20mm -> 0.02");
    // W floor: 0mm -> snapM(0)=0, clamps up to kSnapM.
    auto wlo = withTypedGeom(src, 0, GeomField::W, 0, 0.06, 0.06);
    check(wlo && wlo->at(0).w == kSnapM, "typed W: floors at kSnapM");
    // W clamp hi: 100mm -> clamps to max(kSnapM, plateW - x = 0.05) = 0.05.
    auto whi = withTypedGeom(src, 0, GeomField::W, 100, 0.06, 0.06);
    check(whi && closeTo(whi->at(0).w, 0.05, 9), "typed W: clamps to plateW - x = 0.05");
    // D floor.
    auto dlo = withTypedGeom(src, 0, GeomField::D, 0, 0.06, 0.06);
    check(dlo && dlo->at(0).d == kSnapM, "typed D: floors at kSnapM");
    // idx out of range -> nullopt.
    check(!withTypedGeom(src, 3, GeomField::X, 20, 0.06, 0.06).has_value(),
          "typed: idx out of range -> nullopt");
    check(!withTypedGeom(src, -1, GeomField::X, 20, 0.06, 0.06).has_value(),
          "typed: negative idx -> nullopt");
  }
  {
    HeatSourceRect contacted = rect(0.01, 0.01, 0.01, 0.01, 100, std::string("die"));
    contacted.contactResistance = 25;
    const std::vector<HeatSourceRect> src{contacted};
    LoadMapUiState moveState;
    beginDrag(moveState, src, 0, DragMode::Move, false, 0, 0);
    auto moved = dragSources(moveState, src, 1, -1, 0.06, 0.06);
    check(moved && moved->at(0).contactResistance == std::optional<double>{25},
          "move: contactResistance metadata rides along");
    LoadMapUiState resizeState;
    beginDrag(resizeState, src, 0, DragMode::Resize, false, 0, 0);
    auto resized = dragSources(resizeState, src, 1, -1, 0.06, 0.06);
    check(resized && resized->at(0).contactResistance == std::optional<double>{25},
          "resize: contactResistance metadata rides along");
    auto typed = withTypedGeom(src, 0, GeomField::X, 20, 0.06, 0.06);
    check(typed && typed->at(0).contactResistance == std::optional<double>{25},
          "typed geometry: contactResistance metadata rides along");
  }

  // ============================================================================
  // reindexAfterRemove.
  // ============================================================================
  {
    // Remove an UNselected row below a selected one: indices above shift down, no stale idx.
    check((reindexAfterRemove({0, 2, 3}, 1) == std::set<int>{0, 1, 2}),
          "reindex: remove unselected 1 -> {0,1,2}");
    // Remove a SELECTED row: it drops, higher survivors shift down.
    check((reindexAfterRemove({1, 3, 4}, 3) == std::set<int>{1, 3}),
          "reindex: remove selected 3 -> {1,3}");
    // Remove an index above the whole selection: unchanged.
    check((reindexAfterRemove({0, 1}, 5) == std::set<int>{0, 1}),
          "reindex: remove above selection -> unchanged");
    // Remove index 0.
    check((reindexAfterRemove({0, 1, 2}, 0) == std::set<int>{0, 1}),
          "reindex: remove 0 -> {0,1}");
  }

  // ============================================================================
  // withAddedSource
  // ============================================================================
  {
    std::vector<HeatSourceRect> src{rect(0, 0, 0.01, 0.01, 400, std::string("a"))};
    auto out = withAddedSource(src, 0.06, 0.06);
    check(out.size() == 2, "add: appends one source");
    const HeatSourceRect& n = out.back();
    // w=d=min(0.01, 0.06)=0.01; x=y=max(0, snapM((0.06-0.01)/2)=snapM(0.025)=0.025).
    check(n.w == 0.01 && n.d == 0.01, "add: w=d=min(0.01, plate)");
    check(closeTo(n.x, 0.025, 9) && closeTo(n.y, 0.025, 9), "add: centered+snapped");
    check(n.power == 100, "add: power 100");
    check(n.label == std::string("src 2"), "add: label 'src {n+1}' (pre-append count)");
  }
  {
    // Narrow plate: w=min(0.01, plateW=0.004)=0.004; x=max(0, snapM((0.004-0.004)/2))=0. NO
    // upper clamp is applied (verbatim) — here that is simply 0.
    auto out = withAddedSource({}, 0.004, 0.004);
    check(out.size() == 1 && out[0].w == 0.004, "add: w clamped to plateW when narrower");
    check(out[0].x == 0.0 && out[0].label == std::string("src 1"),
          "add: empty-list label 'src 1', x=0");
  }

  // ============================================================================
  // withDuplicatedSource
  // ============================================================================
  {
    // Present, non-empty label -> "{label} copy"; +2mm offset snap-clamped.
    std::vector<HeatSourceRect> src{rect(0.01, 0.01, 0.01, 0.01, 200, std::string("CCD1"))};
    src[0].contactResistance = 25;
    auto out = withDuplicatedSource(src, 0, 0.06, 0.06);
    check(out.size() == 2, "dup: appends copy");
    const HeatSourceRect& c = out.back();
    check(closeTo(c.x, clamp(snapM(0.01 + 0.002), 0, 0.05), 9), "dup: x +2mm snap+clamp");
    check(closeTo(c.y, clamp(snapM(0.01 + 0.002), 0, 0.05), 9), "dup: y +2mm snap+clamp");
    check(c.label == std::string("CCD1 copy"), "dup: label '{label} copy'");
    check(c.contactResistance == std::optional<double>{25},
          "dup: contactResistance metadata rides along");
  }
  {
    // No label (nullopt) -> copy has no label (verbatim undefined, not "src N copy").
    std::vector<HeatSourceRect> src{rect(0.01, 0.01, 0.01, 0.01, 200, std::nullopt)};
    auto out = withDuplicatedSource(src, 0, 0.06, 0.06);
    check(out.size() == 2 && !out.back().label.has_value(), "dup: absent label stays absent");
  }
  {
    // Empty-string label is FALSY in JS (`s.label ?`) -> copy has no label.
    std::vector<HeatSourceRect> src{rect(0.01, 0.01, 0.01, 0.01, 200, std::string(""))};
    auto out = withDuplicatedSource(src, 0, 0.06, 0.06);
    check(out.size() == 2 && !out.back().label.has_value(),
          "dup: empty-string label is falsy -> no label");
  }

  // ============================================================================
  // Native issue #61 — IHS centering, min-corner semantics, paint order, invalidation
  // ============================================================================
  {
    const cryo::IhsBlockSpec slab{0.01, 0.005, 0.03, 0.02, 3.0};
    const std::vector<HeatSourceRect> sources{
        rect(0.015, 0.01, 0.01, 0.005, 200, std::string("die"))};
    const std::vector<LoadMapPaintRect> plan = loadMapPaintPlan(slab, sources, 60.0, 50.0);
    check(plan.size() == 3 && plan[0].kind == LoadMapPaintKind::Plate &&
              plan[1].kind == LoadMapPaintKind::Ihs &&
              plan[2].kind == LoadMapPaintKind::Source && plan[2].sourceIndex == 0,
          "IHS paint plan: deterministic plate -> IHS -> source layering");
    check(closeTo(plan[1].x, 10.0, 12) && closeTo(plan[1].y, 25.0, 12) &&
              closeTo(plan[1].w, 30.0, 12) && closeTo(plan[1].d, 20.0, 12),
          "IHS paint plan: x/y are lower-left min corner before the SVG y flip");
    check(closeTo(plan[2].x, 15.0, 12) && closeTo(plan[2].y, 35.0, 12),
          "IHS paint plan: source remains in its normal top layer coordinates");
  }
  {
    const cryo::IhsBlockSpec slab{0.004, 0.009, 0.03, 0.02, 2.5};
    const cryo::IhsBlockSpec centered = centerIhsBlock(slab, 0.06, 0.05);
    check(closeTo(centered.x, 0.015, 12) && closeTo(centered.y, 0.015, 12),
          "centerIhsBlock: centers the footprint on both plate axes");
    check(centered.w == slab.w && centered.d == slab.d &&
              centered.thicknessMm == slab.thicknessMm,
          "centerIhsBlock: preserves footprint extents and thickness");
    const cryo::IhsBlockSpec oversized =
        centerIhsBlock(cryo::IhsBlockSpec{0.01, 0.01, 0.08, 0.06, 3.0}, 0.06, 0.05);
    check(oversized.x == 0.0 && oversized.y == 0.0,
          "centerIhsBlock: oversized axes clamp to the plate min corner");
  }
  {
    AppState st;
    const std::uint64_t revision = st.plateInputRevision;
    const cryo::IhsBlockSpec slab{0.01, 0.01, 0.04, 0.04, 3.0};
    applyIhsBlock(st, slab);
    check(st.plate.ihsBlock.has_value() && st.plate.ihsBlock->x == slab.x &&
              st.plateInputRevision == revision + 1,
          "applyIhsBlock: an IHS edit advances the plate input revision exactly once");
    applyIhsBlock(st, std::nullopt);
    check(!st.plate.ihsBlock.has_value() && st.plateInputRevision == revision + 2,
          "applyIhsBlock: disabling IHS also advances the plate input revision");
  }

  // ============================================================================
  // applyPreset — all three presets + unknown + byte-exact warn
  // ============================================================================
  {
    // Unknown / empty id -> nullopt.
    check(!applyPreset("", 400, 0.06, 0.06).has_value(), "preset: empty id -> nullopt");
    check(!applyPreset("nope", 400, 0.06, 0.06).has_value(), "preset: unknown id -> nullopt");
  }
  {
    // "uniform": one 40x40 die; fits on a 60x60 plate -> warn cleared; centered ox=oy=0.01.
    auto p = applyPreset("uniform", 400, 0.06, 0.06);
    check(p.has_value(), "preset uniform: has value");
    check(p && !p->warn.has_value(), "preset uniform: fits -> warn cleared");
    check(p && p->sources.size() == 1, "preset uniform: 1 source");
    check(p && closeTo(p->sources[0].x, 0.01, 9) && closeTo(p->sources[0].y, 0.01, 9),
          "preset uniform: centered on 60x60");
    check(p && p->sources[0].power == 400, "preset uniform: power = presetPower");
  }
  {
    // "threadripper": 1 IO die + 8 CCDs; on a small 40x40 plate it overhangs -> warn present.
    auto p = applyPreset("threadripper", 300, 0.04, 0.04);
    check(p.has_value() && p->sources.size() == 9, "preset threadripper: 9 sources (IO+8 CCD)");
    check(p && p->warn.has_value(), "preset threadripper: overhang -> warn present");
  }
  {
    // "a100": 55x45 mm footprint over a 40x40 plate -> byte-exact overhang warning. Every
    // dimension goes through fmtMm(v,0): 55 mm, 45 mm, 40 mm, 40 mm. '×' = U+00D7, '—' = U+2014.
    auto p = applyPreset("a100", 500, 0.04, 0.04);
    check(p.has_value(), "preset a100: has value");
    check(p && p->sources.size() == 7, "preset a100: 7 sources (die + 6 HBM)");
    const std::string expected =
        "Preset footprint 55 mm × 45 mm exceeds the plate (40 mm × 40 mm) — "
        "sources overhang the base.";
    check(p && p->warn.has_value() && *p->warn == expected,
          "preset a100: warn string byte-exact");
  }

  // ============================================================================
  // E8β preset slab clamp (β review presets MINOR-1) + edge-flush classification
  // (β review ui MINOR-1) — mirrors of the loadMapModel.test.ts pins
  // ============================================================================
  {
    // Threadripper footprint 75.4×58.5 mm on a 60×60 plate: the centered slab would span
    // x ∈ [−7.7, 67.7] mm — the apply path clamps to plate bounds exactly like defaultIhsBlock,
    // so ihsSpreadRatio never grows a cone against a fictional off-plate footprint.
    auto p = applyPreset("threadripper", 1400, 0.06, 0.06);
    check(p.has_value() && p->ihsBlock.has_value(), "preset clamp: threadripper carries a slab");
    if (p.has_value() && p->ihsBlock.has_value()) {
      const cryo::IhsBlockSpec& slab = *p->ihsBlock;
      check(slab.x == 0.0 && closeTo(slab.w, 0.06, 12), "preset clamp: slab clamped to plate x");
      check(closeTo(slab.y, (0.06 - 0.0585) / 2, 12) && closeTo(slab.d, 0.0585, 12),
            "preset clamp: y/d fit untouched");
      check(slab.x + slab.w <= 0.06 + 1e-12 && slab.thicknessMm == 3,
            "preset clamp: slab within the plate, thickness preserved");
      // The CLAMPED footprint feeds the ratio: a probe die 1 mm from the plate edge gets its
      // left cone growth clamped to 1 mm; the unclamped fictional slab would credit the full
      // t = 3 mm of copper that is not in the mesh (the anti-conservative case this closes).
      const double t = slab.thicknessMm * 1e-3;
      cryo::IhsBlockSpec unclamped = slab;
      unclamped.x = (0.06 - 0.0754) / 2;
      unclamped.w = 0.0754;
      const double clampedRatio = cryo::plate::ihsSpreadRatio(0.001, 0.02, 0.01, 0.01, slab, t);
      const double fictionalRatio =
          cryo::plate::ihsSpreadRatio(0.001, 0.02, 0.01, 0.01, unclamped, t);
      check(clampedRatio < fictionalRatio,
            "preset clamp: the clamped footprint feeds the ratio (no fictional credit)");
      check(closeTo(clampedRatio,
                    ((0.01 + 0.001 + 0.003) * (0.01 + 0.003 + 0.003)) / (0.01 * 0.01), 12),
            "preset clamp: probe ratio matches the clamped-cone arithmetic");
    }
  }
  {
    // classifyRectSlab voxel-resolution edge-flush (mirror of the web pins): a slab edge on a
    // column CENTER (10.5 mm at dx = 1 mm) with a flush source ⇒ EdgeFlush (the engine's
    // ihsLandingContained refusal class); the same geometry at dx = 0.5 mm (edge on a column
    // boundary) ⇒ Inside; nudged dx/2 inboard ⇒ Inside.
    const double dx = 1e-3;
    const cryo::IhsBlockSpec slab{0.01, 0.01, 0.04, 0.04, 3};
    check(classifyRectSlab(rect(0.02, 0.02, 0.01, 0.01, 1, std::nullopt), slab, dx) ==
              RectSlabClass::Inside,
          "classifyRectSlab: interior source -> Inside");
    check(classifyRectSlab(rect(0.01, 0.01, 0.04, 0.04, 1, std::nullopt), slab, dx) ==
              RectSlabClass::Inside,
          "classifyRectSlab: boundary-aligned flush is voxel-contained -> Inside");
    const cryo::IhsBlockSpec centerSlab{0.0105, 0.01, 0.04, 0.04, 3};
    check(classifyRectSlab(rect(0.0105, 0.02, 0.01, 0.01, 1, std::nullopt), centerSlab, dx) ==
              RectSlabClass::EdgeFlush,
          "classifyRectSlab: center-aligned flush is voxel-uncontained -> EdgeFlush");
    check(classifyRectSlab(rect(0.0105, 0.02, 0.01, 0.01, 1, std::nullopt), centerSlab, 0.5e-3) ==
              RectSlabClass::Inside,
          "classifyRectSlab: the same geometry at dx=0.5mm is contained -> Inside");
    check(classifyRectSlab(rect(0.0105 + dx / 2, 0.02, 0.01, 0.01, 1, std::nullopt), centerSlab,
                           dx) == RectSlabClass::Inside,
          "classifyRectSlab: nudged dx/2 inboard -> Inside (the hint's remedy)");
  }

  // ============================================================================
  // applyLoadSources — the store rule
  // ============================================================================
  {
    // Linked coldplate: default addPart data is {Q:400, linkedToPlateLab:true}. Applying a load
    // whose total EQUALS 400 must still re-stale (updateNodeData always marks stale).
    AppState st;
    std::string id = st.addPart(cryo::app::PartKind::Coldplate, Vec2{0, 0});
    st.cycleStale = false;
    const std::uint64_t revision = st.plateInputRevision;
    std::vector<HeatSourceRect> next{rect(0.01, 0.01, 0.02, 0.02, 400, std::string("die"))};
    applyLoadSources(st, next);
    check(st.plate.load.sources.size() == 1, "applyLoadSources linked: sources set");
    check(coldPlateQ(st, id) == 400, "applyLoadSources linked: Q mirrors total (400)");
    check(st.cycleStale, "applyLoadSources linked: re-stales even at unchanged total");
    check(st.plateInputRevision == revision + 2,
          "applyLoadSources linked: plate edit + graph write advance revision twice");
  }
  {
    // Linked, changed total: Q follows the new total.
    AppState st;
    std::string id = st.addPart(cryo::app::PartKind::Coldplate, Vec2{0, 0});
    applyLoadSources(st, {rect(0, 0, 0.01, 0.01, 150, std::nullopt),
                          rect(0, 0, 0.01, 0.01, 100, std::nullopt)});
    check(coldPlateQ(st, id) == 250, "applyLoadSources linked: Q = totalPower(next) = 250");
  }
  {
    // FIRST match only: two linked coldplates -> only the first (node order) is mirrored.
    AppState st;
    std::string a = st.addPart(cryo::app::PartKind::Coldplate, Vec2{0, 0});
    std::string b = st.addPart(cryo::app::PartKind::Coldplate, Vec2{10, 0});
    applyLoadSources(st, {rect(0, 0, 0.01, 0.01, 250, std::nullopt)});
    check(coldPlateQ(st, a) == 250, "applyLoadSources first-match: A mirrored to 250");
    check(coldPlateQ(st, b) == 400, "applyLoadSources first-match: B untouched (still 400)");
  }
  {
    // Unlinked coldplate: no node write, cycleStale untouched; sources still set.
    AppState st;
    std::string id = st.addPart(cryo::app::PartKind::Coldplate, Vec2{0, 0});
    st.updateNodeData(id, cryo::app::PartData{cryo::app::ColdPlateData{400, false, 0}});
    st.cycleStale = false;
    const std::uint64_t revision = st.plateInputRevision;
    applyLoadSources(st, {rect(0, 0, 0.01, 0.01, 999, std::nullopt)});
    check(st.plate.load.sources.size() == 1, "applyLoadSources unlinked: sources set");
    check(coldPlateQ(st, id) == 400, "applyLoadSources unlinked: Q untouched");
    check(!st.cycleStale, "applyLoadSources unlinked: never re-stales");
    check(st.plateInputRevision == revision + 1,
          "applyLoadSources unlinked: plate edit advances revision once");
  }
  {
    // No coldplate at all: no node write, cycleStale untouched.
    AppState st;
    st.addPart(cryo::app::PartKind::Compressor, Vec2{0, 0});
    st.cycleStale = false;
    const std::uint64_t revision = st.plateInputRevision;
    applyLoadSources(st, {rect(0, 0, 0.01, 0.01, 500, std::nullopt)});
    check(!st.cycleStale, "applyLoadSources no-coldplate: never re-stales");
    check(st.plate.load.sources.size() == 1, "applyLoadSources no-coldplate: sources set");
    check(st.plateInputRevision == revision + 1,
          "applyLoadSources no-coldplate: plate edit advances revision once");
  }

  return exitCode();
}
