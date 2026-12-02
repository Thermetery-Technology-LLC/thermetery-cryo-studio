#include "ui/platelab/viewport_edit_model.hpp"

#include <cmath>
#include <cstdio>
#include <limits>

using namespace cryostudio;
using namespace cryostudio::ui;
namespace {
int failures = 0;
void check(bool valid, const char* message) {
  if (!valid) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}
bool close(double a, double b) { return std::abs(a - b) < 1e-12; }
}

int main() {
  const std::array<std::array<double, 3>, 2> bounds{{{0, 0, 0}, {0.1, 0.08, 0.01}}};
  cryo::HeatSourceRect load;
  load.x = 0.01; load.y = 0.02; load.w = 0.02; load.d = 0.01; load.power = 30;
  load.label = "precise load";
  std::vector<cryo::HeatSourceRect> sources{load};
  cryo::SourceBodySpec body;
  body.id = "body"; body.w = 0.08; body.d = 0.06; body.h = 0.03;
  body.regions.push_back({"region", 0.01, 0.02, 0.003, 0.02, 0.01, 0.005, 12});
  const std::vector<cryo::SourceBodySpec> bodies{body};
  PlacementQuad q;
  q.dir = 4;
  q.points = {{{0.01, 0.02, 0}, {0.03, 0.02, 0}, {0.03, 0.03, 0}, {0.01, 0.03, 0}}};
  const CursorRay start{{0.017, 0.024, -1}, {0, 0, 1}};
  const auto hit = pickViewportEditQuad({q}, start, 1.0, false);
  check(hit && hit->selection.index == 0 && !hit->selection.region && close(hit->point[0], 0.017),
        "click picks authored load overlay and records actual grab point");
  check(!pickViewportEditQuad({q}, {{0.017, 0.024, 1}, {0, 0, 1}}, std::nullopt, false),
        "quad behind ray origin cannot be selected");
  auto unsupported = q; unsupported.dir = -1;
  check(!pickViewportEditQuad({unsupported}, start, std::nullopt, false), "unsupported faces cannot be selected");
  check(!pickViewportEditQuad({q}, {{0.017, 0.024, -1}, {1, 0, 0}}, std::nullopt, false),
        "parallel cursor ray cannot select a face");
  check(!pickViewportEditQuad({q}, start, 0.5, false, 0.001),
        "opaque foreground surface blocks selection of a rear overlay");
  check(pickViewportEditQuad({q}, start, 0.9999, false, 0.001).has_value(),
        "small voxel-surface tolerance keeps a coincident overlay selectable");
  check(pickViewportEditQuad({q}, start, 0.5, true, 0.001).has_value(),
        "explicit through-surface selection can select embedded geometry");
  ViewportEditState s;
  check(selectViewportEditObject(s, {false, 0, 0, 4}, sources, bodies, 10) &&
        s.selected && !s.drag && !s.dirty && s.load.power == 30 && s.identity == "precise load",
        "tree selection seeds an exact editable draft without a canvas drag");
  check(hit && beginViewportEditDrag(s, *hit, sources, bodies, 10), "press starts selection drag");
  check(!finishViewportEditDrag(s, true, 10, bounds, bodies), "simple click selects without committing");
  check(s.selected.has_value() && !s.drag && !s.dirty, "simple click preserves selection only");
  s.load.w = 0.012345678912345;
  s.load.power = 33.7;
  s.dirty = true;
  const auto typed = s.load;
  check(!beginSelectedDieHandleDrag(s, *hit, sources, bodies, 11),
        "a stale handle cannot start from a replaced draft");
  check(beginSelectedDieHandleDrag(s, *hit, sources, bodies, 10) && s.drag->load.w == typed.w,
        "a handle starts from precise typed values");
  s.load.w += 0.002;
  s.drag->moved = true;
  check(syncViewportEditSelection(s, sources, bodies, 10) && s.load.w == typed.w + 0.002 &&
        sources[0].w == load.w, "the inspector reads the live drag width without a document write");
  cancelViewportEditDrag(s);
  check(!s.drag && s.dirty && s.load.w == typed.w && s.load.power == typed.power,
        "cancelling a handle restores unapplied typed edits");
  (void)beginSelectedDieHandleDrag(s, *hit, sources, bodies, 10);
  s.drag->moved = true;
  check(!finishViewportEditDrag(s, true, 10, bounds, bodies) && s.dirty && s.load.w == typed.w,
        "a handle returning to its original size leaves the typed draft pending");
  (void)beginSelectedDieHandleDrag(s, *hit, sources, bodies, 10);
  s.load.w += 0.002;
  s.drag->moved = true;
  check(finishViewportEditDrag(s, true, 10, bounds, bodies) &&
        !finishViewportEditDrag(s, true, 10, bounds, bodies) && s.load.power == typed.power,
        "a changed handle returns one commit and preserves unrelated typed fields");
  (void)beginViewportEditDrag(s, *hit, sources, bodies, 10);
  const bool releaseMoved = viewportEditPointerMoved({100, 100}, {120, 100}, 6);
  (void)moveViewportEditDrag(s, {{0.027, 0.024, -1}, {0, 0, 1}}, bounds, bodies, releaseMoved);
  check(finishViewportEditDrag(s, true, 10, bounds, bodies),
        "fast down/up gesture commits from absolute release displacement without a dragging frame");
  check(!viewportEditPointerMoved({100, 100}, {101, 101}, 6),
        "pointer noise remains a selection click");
  (void)beginViewportEditDrag(s, *hit, sources, bodies, 10);
  check(moveViewportEditDrag(s, {{0.027123456789, 0.029876543211, -1}, {0, 0, 1}},
                              bounds, bodies, true), "drag updates a local draft");
  check(close(s.load.x, 0.020123456789) && close(s.load.y, 0.025876543211) &&
        s.load.w == load.w && s.load.d == load.d,
        "load drag preserves grab offset, precision and dimensions");
  check(sources[0].x == load.x, "drag does not mutate authored sources before release");
  check(!finishViewportEditDrag(s, false, 10, bounds, bodies), "release outside viewport never commits");
  check(s.load.x == load.x && s.load.y == load.y && !s.dirty,
        "outside release restores draft to original");
  (void)beginViewportEditDrag(s, *hit, sources, bodies, 10);
  (void)moveViewportEditDrag(s, {{0.027, 0.024, -1}, {0, 0, 1}}, bounds, bodies, true);
  check(!finishViewportEditDrag(s, true, 11, bounds, bodies), "stale input revision cannot commit");
  (void)beginViewportEditDrag(s, *hit, sources, bodies, 10);
  (void)moveViewportEditDrag(s, {{0.027, 0.024, -1}, {0, 0, 1}}, bounds, bodies, true);
  check(finishViewportEditDrag(s, true, 10, bounds, bodies), "valid release commits one draft");
  (void)beginViewportEditDrag(s, *hit, sources, bodies, 10);
  (void)moveViewportEditDrag(s, {{0.027, 0.024, -1}, {0, 0, 1}}, bounds, bodies, true);
  cancelViewportEditDrag(s);
  check(!s.drag && !s.dirty && s.load.x == load.x, "Escape cancels an in-flight draft");
  (void)beginViewportEditDrag(s, *hit, sources, bodies, 10);
  s.load.w = std::numeric_limits<double>::quiet_NaN();
  check(!viewportEditDraftRefusal(s, bounds, bodies).empty(), "numeric NaN dimensions are refused");
  s.load = load; s.load.w = 0.2;
  check(!viewportEditDraftRefusal(s, bounds, bodies).empty(), "numeric resize beyond face is refused");
  s.load = load; s.load.x = 0.010123456789; s.load.w = 0.001234567891;
  check(viewportEditDraftRefusal(s, bounds, bodies).empty(), "precise valid numeric edits remain exact");
  auto badHit = *hit; badHit.selection.dir = 5;
  check(!beginViewportEditDrag(s, badHit, sources, bodies, 10),
        "a load cannot be dragged from a different normal face");

  // Side-face movement maps u to y and v to z, without changing the selected face.
  sources[0].face = cryo::LoadFaceDir::PosX;
  sources[0].x = 0.01; sources[0].y = 0.001; sources[0].w = 0.005; sources[0].d = 0.002;
  const ViewportEditHit side{{false, 0, 0, 1}, {0.1, 0.012, 0.002}, 1};
  (void)beginViewportEditDrag(s, side, sources, bodies, 10);
  (void)moveViewportEditDrag(s, {{1, 0.014123456789, 0.003123456789}, {-1, 0, 0}}, bounds, bodies, true);
  check(close(s.load.x, 0.012123456789) && close(s.load.y, 0.002123456789) &&
        s.load.face == cryo::LoadFaceDir::PosX, "side-face drag preserves face and uses own plane axes");
  auto differentFace = sources;
  differentFace[0].face = cryo::LoadFaceDir::PosY;
  check(!syncViewportEditSelection(s, differentFace, bodies, 11) && !s.selected,
        "external load face change clears stale selection axes");

  const ViewportEditHit regionHit{{true, 0, 0, 1}, {0.03, 0.024, -0.006}, 1};
  check(beginViewportEditDrag(s, regionHit, sources, bodies, 10), "existing region can be selected");
  (void)moveViewportEditDrag(s, {{1, 0.027, -0.008}, {-1, 0, 0}}, bounds, bodies, true);
  check(close(s.region.x, 0.01) && close(s.region.y, 0.023) && close(s.region.z, 0.005),
        "region side-face drag keeps normal position and converts world z to body depth");
  check(finishViewportEditDrag(s, true, 10, bounds, bodies), "region draft commits on valid release");
  check(syncViewportEditSelection(s, sources, bodies, 11) && !s.dirty,
        "external revision resynchronizes a still-valid selected object");
  auto removed = bodies; removed[0].regions.clear();
  check(!syncViewportEditSelection(s, sources, removed, 12) && !s.selected,
        "removed objects cannot leave a stale selection");
  (void)beginViewportEditDrag(s,regionHit,sources,bodies,11);s.drag.reset();
  check(viewportEditContextMatches(s,sources,bodies,11,11),
        "context command remains attached to captured region identity and revision");
  check(!viewportEditContextMatches(s,sources,bodies,11,12),
        "external edit invalidates context before delete or numeric apply");
  auto renamed=bodies;renamed[0].regions[0].id="replacement";
  check(!viewportEditContextMatches(s,sources,renamed,11,11),
        "context cannot retarget a replacement object at the same array index");
  s.region.w=.000123456789;s.region.power=99;s.dirty=true;
  check(discardViewportEditDraft(s,sources,bodies,11) && !s.dirty && !s.drag &&
        s.region.w==bodies[0].regions[0].w && s.region.power==bodies[0].regions[0].power,
        "context Close or Escape discards every uncommitted numeric draft");
  if (!failures) std::puts("viewport_edit_model_test: OK");
  return failures ? 1 : 0;
}
