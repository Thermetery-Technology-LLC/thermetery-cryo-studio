// ============================================================================================
// loadmap_test.cpp (labels cpu;app) — the load-map editor pure module (cryo/app/loadmap.hpp),
// transliterated behaviour of src/ui/platelab/LoadMapEditor.tsx's non-rendering half:
//   - layoutLoadMap centering (xMidYMid meet) + plateFootprint default/from-bounds;
//   - dragRect Move (snap→clamp, incl. a negative-delta case + the plateW−w<0 degenerate that
//     clamps hi to 0) and Resize (floors at kSnapM), plus the dead-drag guard (idx>=count);
//   - withAddedSource (centered, label "src {n+1}", power 100, NO upper clamp);
//   - withDuplicatedSource label rules (present+non-empty → "{label} copy"; nullopt/empty → none);
//   - applyPreset for all three presets (unknown id → nullopt; byte-exact warn on a too-big
//     preset over a 40×40 plate; fits → warn cleared);
//   - applyLoadSources: linked coldplate mirrors totalPower AND re-stales even at the same total;
//     unlinked / no-coldplate never writes a node (cycleStale untouched); FIRST-match only.
// ============================================================================================
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/plate_geometry.hpp"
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
  // layoutLoadMap — xMidYMid meet centering (tsx:185-191)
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
  // plateFootprint (tsx:44-48)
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
  // dragRect — Move (tsx:91-96)
  // ============================================================================
  {
    // Positive-delta move: startX=10mm, px=30mm -> dxM=+0.02; startY=20mm, py=10mm ->
    // dyM=-fromMm(10-20)=+0.01. o=(0.01,0.01,0.01,0.01). plate 0.06 x 0.06.
    LoadMapDrag d;
    d.idx = 0;
    d.mode = DragMode::Move;
    d.startX = 10;
    d.startY = 20;
    d.orig = rect(0.01, 0.01, 0.01, 0.01, 100, std::string("die"));
    auto r = dragRect(d, 1, 30, 10, 0.06, 0.06);
    check(r.has_value(), "move+: produces a rect");
    check(r && closeTo(r->x, clamp(snapM(0.01 + 0.02), 0, 0.05), 9), "move+: x snap+clamp");
    check(r && closeTo(r->y, clamp(snapM(0.01 + 0.01), 0, 0.05), 9), "move+: y snap+clamp");
    check(r && r->power == 100 && r->label == std::string("die"), "move+: power/label ride along");
  }
  {
    // Negative-delta move landing cleanly positive: startX=30mm, px=20mm -> dxM=-0.01.
    LoadMapDrag d;
    d.idx = 0;
    d.mode = DragMode::Move;
    d.startX = 30;
    d.startY = 0;
    d.orig = rect(0.02, 0.02, 0.01, 0.01, 50, std::nullopt);
    auto r = dragRect(d, 1, 20, 0, 0.06, 0.06);
    check(r && closeTo(r->x, 0.01, 9), "move-: negative dx lands at 0.01");
    check(r && closeTo(r->y, 0.02, 9), "move-: dy=0 keeps y");
  }
  {
    // Negative-delta JS-round case: intermediate o.x+dxM = -0.00025 (q = -0.5). snapM rounds the
    // negative half UP toward +Inf (JS Math.round: floor(q+0.5)=floor(0)=0), then clamp lo 0 -> 0.
    // px=-0.25mm -> dxM=fromMm(-0.25)=-0.00025; o.x=0.
    LoadMapDrag d;
    d.idx = 0;
    d.mode = DragMode::Move;
    d.startX = 0;
    d.startY = 0;
    d.orig = rect(0.0, 0.005, 0.01, 0.01, 10, std::nullopt);
    auto r = dragRect(d, 1, -0.25, 0, 0.06, 0.06);
    check(r && r->x == 0.0, "move JS-round: snapM(-0.00025) rounds up to -0, clamp lo -> 0.0");
  }
  {
    // Snap-BEFORE-clamp ORDER pin (N7 review): an OFF-GRID clamp boundary distinguishes the
    // orders. plateW=0.0247 (not a 0.5mm multiple), o=(x 0.01, w 0.005) -> hi = 0.0197.
    // Big +dx: snap(0.11)=0.11 -> clamp to 0.0197 (snap-before-clamp, tsx order).
    // The swapped order would give snapM(clamp(0.11,0,0.0197)) = snapM(0.0197) = 0.0195.
    // Hardcoded literal expected (NOT computed with snapM/clamp — anti-tautology).
    LoadMapDrag d;
    d.idx = 0;
    d.mode = DragMode::Move;
    d.startX = 0;
    d.startY = 0;
    d.orig = rect(0.01, 0.0, 0.005, 0.005, 10, std::nullopt);
    auto r = dragRect(d, 1, 100, 0, 0.0247, 0.06);  // dxM = +0.1
    check(r && closeTo(r->x, 0.0197, 12), "move order-pin: off-grid hi keeps 0.0197 (snap->clamp)");
    check(r && !(closeTo(r->x, 0.0195, 12)), "move order-pin: NOT the clamp->snap value 0.0195");
  }
  {
    // Degenerate: source wider than the plate -> hi = max(0, plateW - o.w) = 0, so x clamps to 0
    // regardless of the (positive) snapped intermediate. o.w=0.08 > plateW=0.06.
    LoadMapDrag d;
    d.idx = 0;
    d.mode = DragMode::Move;
    d.startX = 0;
    d.startY = 0;
    d.orig = rect(0.02, 0.02, 0.08, 0.08, 10, std::nullopt);
    auto r = dragRect(d, 1, 50, -50, 0.06, 0.06);  // pushes x/y positive; hi is 0
    check(r && r->x == 0.0, "move degenerate: plateW-w<0 -> clamp hi 0 -> x=0");
    check(r && r->y == 0.0, "move degenerate: plateD-d<0 -> clamp hi 0 -> y=0");
  }

  // ============================================================================
  // dragRect — Resize (tsx:98-102) + dead-drag guard (tsx:85)
  // ============================================================================
  {
    // Shrink below the floor: o.w=0.01, dxM large-negative -> snapM(neg) clamps up to kSnapM.
    LoadMapDrag d;
    d.idx = 0;
    d.mode = DragMode::Resize;
    d.startX = 0;
    d.startY = 0;
    d.orig = rect(0.01, 0.01, 0.01, 0.01, 100, std::nullopt);
    auto r = dragRect(d, 1, -50, 50, 0.06, 0.06);  // dxM=-0.05, dyM=-0.05
    check(r && r->w == kSnapM, "resize: w floors at kSnapM");
    check(r && r->d == kSnapM, "resize: d floors at kSnapM");
    check(r && r->x == 0.01 && r->y == 0.01, "resize: x/y unchanged (Resize edits w/d only)");
  }
  {
    // Normal resize: grow. dxM=+0.01 -> w=clamp(snapM(0.01+0.01), kSnapM, plateW-o.x=0.05).
    LoadMapDrag d;
    d.idx = 0;
    d.mode = DragMode::Resize;
    d.startX = 0;
    d.startY = 0;
    d.orig = rect(0.01, 0.01, 0.01, 0.01, 100, std::nullopt);
    auto r = dragRect(d, 1, 10, -10, 0.06, 0.06);  // dxM=+0.01, dyM=+0.01
    check(r && closeTo(r->w, clamp(snapM(0.02), kSnapM, 0.05), 9), "resize: w snap+clamp hi");
    check(r && closeTo(r->d, clamp(snapM(0.02), kSnapM, 0.05), 9), "resize: d snap+clamp hi");
  }
  {
    // Dead-drag guard: idx >= sourceCount -> nullopt (tsx:85 `d.idx >= sources.length`).
    LoadMapDrag d;
    d.idx = 3;
    d.mode = DragMode::Move;
    d.orig = rect(0, 0, 0.01, 0.01, 10, std::nullopt);
    check(!dragRect(d, 2, 5, 5, 0.06, 0.06).has_value(),
          "dead-drag: idx>=count returns nullopt");
  }

  // ============================================================================
  // withAddedSource (tsx:116-131)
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
  // withDuplicatedSource (tsx:133-143)
  // ============================================================================
  {
    // Present, non-empty label -> "{label} copy"; +2mm offset snap-clamped.
    std::vector<HeatSourceRect> src{rect(0.01, 0.01, 0.01, 0.01, 200, std::string("CCD1"))};
    auto out = withDuplicatedSource(src, 0, 0.06, 0.06);
    check(out.size() == 2, "dup: appends copy");
    const HeatSourceRect& c = out.back();
    check(closeTo(c.x, clamp(snapM(0.01 + 0.002), 0, 0.05), 9), "dup: x +2mm snap+clamp");
    check(closeTo(c.y, clamp(snapM(0.01 + 0.002), 0, 0.05), 9), "dup: y +2mm snap+clamp");
    check(c.label == std::string("CCD1 copy"), "dup: label '{label} copy'");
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
  // applyPreset (tsx:150-168) — all three presets + unknown + byte-exact warn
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
  // applyLoadSources (tsx:57-60) — the store rule
  // ============================================================================
  {
    // Linked coldplate: default addPart data is {Q:400, linkedToPlateLab:true}. Applying a load
    // whose total EQUALS 400 must still re-stale (updateNodeData always marks stale).
    AppState st;
    std::string id = st.addPart(cryo::app::PartKind::Coldplate, Vec2{0, 0});
    st.cycleStale = false;
    std::vector<HeatSourceRect> next{rect(0.01, 0.01, 0.02, 0.02, 400, std::string("die"))};
    applyLoadSources(st, next);
    check(st.plate.load.sources.size() == 1, "applyLoadSources linked: sources set");
    check(coldPlateQ(st, id) == 400, "applyLoadSources linked: Q mirrors total (400)");
    check(st.cycleStale, "applyLoadSources linked: re-stales even at unchanged total");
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
    applyLoadSources(st, {rect(0, 0, 0.01, 0.01, 999, std::nullopt)});
    check(st.plate.load.sources.size() == 1, "applyLoadSources unlinked: sources set");
    check(coldPlateQ(st, id) == 400, "applyLoadSources unlinked: Q untouched");
    check(!st.cycleStale, "applyLoadSources unlinked: never re-stales");
  }
  {
    // No coldplate at all: no node write, cycleStale untouched.
    AppState st;
    st.addPart(cryo::app::PartKind::Compressor, Vec2{0, 0});
    st.cycleStale = false;
    applyLoadSources(st, {rect(0, 0, 0.01, 0.01, 500, std::nullopt)});
    check(!st.cycleStale, "applyLoadSources no-coldplate: never re-stales");
    check(st.plate.load.sources.size() == 1, "applyLoadSources no-coldplate: sources set");
  }

  return exitCode();
}
