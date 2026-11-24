// Native load-map layout and continuous precision authoring.
// Bounds constrain authoring; the solver voxel grid never quantizes the design.
#include "cryo/app/loadmap.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/plate_geometry.hpp"  // clamp, totalPower, centerPresetSources
#include "cryo/app/units.hpp"           // fromMm, fmtMm
#include "cryo/plate/contact_materials.hpp"  // E13: contactLayerResistance (the E5 TIM compose)
#include "cryo/plate/presets.hpp"       // loadPresets, LoadPreset

namespace cryo::app {
namespace {
// Reject invalid dimensions instead of inventing a physical size. The solver owns grid limits.
double boundedSize(double value, double available, double previous) {
  if (!std::isfinite(value) || value <= 0 || !std::isfinite(available) || available <= 0)
    return previous;
  return std::min(value, available);
}
}  // namespace

bool loadMapDragPastThreshold(double startXmm, double startYmm, double currentXmm,
                             double currentYmm, double pixelsPerMm, double thresholdPixels) {
  if (!std::isfinite(pixelsPerMm) || pixelsPerMm <= 0 ||
      !std::isfinite(thresholdPixels) || thresholdPixels < 0) return false;
  const double distance = std::hypot(currentXmm - startXmm, currentYmm - startYmm) * pixelsPerMm;
  return std::isfinite(distance) && distance > 0 && distance >= thresholdPixels;
}

// --------------------------------------------------------------------------------------------
// Native-only layout mirror of the SVG viewBox (-3, -3, Wmm+6, Dmm+6), xMidYMid meet.
// --------------------------------------------------------------------------------------------
LoadMapLayout layoutLoadMap(double availWpx, double availHpx, double Wmm, double Dmm) {
  const double vbW = Wmm + 6;
  const double vbH = Dmm + 6;
  const double s = std::min(availWpx / vbW, availHpx / vbH);  // "meet": uniform min scale
  LoadMapLayout out;
  out.pxPerMm = s;
  // xMidYMid: leftover space split evenly; originX/originY = device px of viewBox min (mm −3).
  out.originX = (availWpx - vbW * s) / 2.0;
  out.originY = (availHpx - vbH * s) / 2.0;
  return out;
}

// loadMapModel.plateFootprint — bbox extents, 0.06×0.06 m default when no mesh.
PlateFootprint plateFootprint(
    const std::optional<std::array<std::array<double, 3>, 2>>& meshBounds) {
  if (!meshBounds.has_value()) return PlateFootprint{0.06, 0.06};
  const std::array<std::array<double, 3>, 2>& b = *meshBounds;
  return PlateFootprint{b[1][0] - b[0][0], b[1][1] - b[0][1]};
}

std::vector<LoadMapPaintRect> loadMapPaintPlan(
    const std::optional<cryo::IhsBlockSpec>& ihsBlock,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources, double Wmm, double Dmm, bool includeRegions) {
  std::vector<LoadMapPaintRect> plan;
  plan.reserve(1 + (ihsBlock.has_value() ? 1 : 0) + bodies.size() + sources.size());
  plan.push_back(LoadMapPaintRect{LoadMapPaintKind::Plate, 0, 0, Wmm, Dmm, -1, -1});
  if (ihsBlock.has_value()) {
    const cryo::IhsBlockSpec& b = *ihsBlock;
    plan.push_back(LoadMapPaintRect{LoadMapPaintKind::Ihs,
                                    toMm(b.x),
                                    Dmm - toMm(b.y + b.d),
                                    std::max(0.1, toMm(b.w)),
                                    std::max(0.1, toMm(b.d)),
                                    -1,
                                    -1});
  }
  // E13/P2 (D-E13-18): bodies sit between the IHS and the sources — a die footprint must stay
  // under an (illegal, refusing) rect so the rect and its label remain authoritative, exactly
  // the argument that puts the IHS under both.
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    const cryo::SourceBodySpec& b = bodies[i];
    plan.push_back(LoadMapPaintRect{LoadMapPaintKind::Body,
                                    toMm(b.x),
                                    Dmm - toMm(b.y + b.d),
                                    std::max(0.1, toMm(b.w)),
                                    std::max(0.1, toMm(b.d)),
                                    -1,
                                    static_cast<int>(i)});
  }
  if (includeRegions) {
    for (std::size_t i = 0; i < bodies.size(); ++i) {
      const auto& body = bodies[i];
      for (std::size_t g = 0; g < body.regions.size(); ++g) {
        const auto& region = body.regions[g];
        plan.push_back({LoadMapPaintKind::Region, toMm(body.x + region.x),
                        Dmm - toMm(body.y + region.y + region.d),
                        std::max(0.1, toMm(region.w)), std::max(0.1, toMm(region.d)),
                        -1, static_cast<int>(i), static_cast<int>(g)});
      }
    }
  }
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const cryo::HeatSourceRect& s = sources[i];
    if (includeRegions && s.face && *s.face != cryo::LoadFaceDir::NegZ &&
        *s.face != cryo::LoadFaceDir::PosZ) continue;  // side faces do not lie in this XY view
    plan.push_back(LoadMapPaintRect{LoadMapPaintKind::Source,
                                    toMm(s.x),
                                    Dmm - toMm(s.y + s.d),
                                    std::max(0.1, toMm(s.w)),
                                    std::max(0.1, toMm(s.d)),
                                    static_cast<int>(i),
                                    -1});
  }
  return plan;
}

std::vector<LoadMapPaintRect> loadMapPaintPlan(
    const std::optional<cryo::IhsBlockSpec>& ihsBlock,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources, double Wmm, double Dmm) {
  return loadMapPaintPlan(ihsBlock, bodies, sources, Wmm, Dmm, false);
}

// The 3-arg overload forwards with no bodies — the pre-E13 plan, byte-identical.
std::vector<LoadMapPaintRect> loadMapPaintPlan(
    const std::optional<cryo::IhsBlockSpec>& ihsBlock,
    const std::vector<cryo::HeatSourceRect>& sources, double Wmm, double Dmm) {
  static const std::vector<cryo::SourceBodySpec> kNoBodies;
  return loadMapPaintPlan(ihsBlock, kNoBodies, sources, Wmm, Dmm);
}

// --------------------------------------------------------------------------------------------
// Selection edits (loadMapModel.toggleSelected / reindexAfterRemove).
// --------------------------------------------------------------------------------------------
void toggleSelected(std::set<int>& selected, int idx) {
  if (selected.count(idx) > 0)
    selected.erase(idx);
  else
    selected.insert(idx);
}

std::set<int> reindexAfterRemove(const std::set<int>& selected, int idx) {
  std::set<int> next;
  for (const int i : selected) {
    if (i == idx) continue;  // drop the removed row
    next.insert(i > idx ? i - 1 : i);
  }
  return next;
}

// --------------------------------------------------------------------------------------------
// beginDrag — resize / ctrl-toggle / group-move / single-move dispatch.
// --------------------------------------------------------------------------------------------
void beginDrag(LoadMapUiState& st, const std::vector<cryo::HeatSourceRect>& sources, int idx,
               DragMode mode, bool ctrl, double pointerXmm, double pointerYmm) {
  const cryo::HeatSourceRect grabbed = sources[static_cast<std::size_t>(idx)];

  // Resize grips affect only their own rect and never touch the selection.
  if (mode == DragMode::Resize) {
    LoadMapDrag d;
    d.idx = idx;
    d.mode = mode;
    d.startX = pointerXmm;
    d.startY = pointerYmm;
    d.orig = grabbed;
    d.members = {DragMember{idx, grabbed}};
    d.moved = false;
    d.collapseTo = std::nullopt;
    st.drag = std::move(d);
    return;
  }

  // Ctrl/meta-click toggles membership; a selection edit, not a drag.
  if (ctrl) {
    toggleSelected(st.selected, idx);
    return;
  }

  const bool inGroup = st.selected.count(idx) > 0 && st.selected.size() > 1;
  if (inGroup) {
    // Group move: translate every selected rect; a no-move click collapses to single-select.
    LoadMapDrag d;
    d.idx = idx;
    d.mode = mode;
    d.startX = pointerXmm;
    d.startY = pointerYmm;
    d.orig = grabbed;
    for (const int i : st.selected) {  // model: valid selected members captured at pointer-down
      if (static_cast<std::size_t>(i) < sources.size())
        d.members.push_back(DragMember{i, sources[static_cast<std::size_t>(i)]});
    }
    d.moved = false;
    d.collapseTo = idx;
    st.drag = std::move(d);
  } else {
    // Plain click / single move: select just this rect and move it alone.
    st.selected = {idx};
    LoadMapDrag d;
    d.idx = idx;
    d.mode = mode;
    d.startX = pointerXmm;
    d.startY = pointerYmm;
    d.orig = grabbed;
    d.members = {DragMember{idx, grabbed}};
    d.moved = false;
    d.collapseTo = std::nullopt;
    st.drag = std::move(d);
  }
}

// --------------------------------------------------------------------------------------------
// dragSources — dead-drag guard, moved flip, resize / rigid group translation.
// --------------------------------------------------------------------------------------------
std::optional<std::vector<cryo::HeatSourceRect>> dragSources(
    LoadMapUiState& st, const std::vector<cryo::HeatSourceRect>& sources, double pointerXmm,
    double pointerYmm, double plateW, double plateD) {
  if (!st.drag.has_value()) return std::nullopt;
  LoadMapDrag& d = *st.drag;
  // Dead-drag guard (`d.idx >= sources.length`).
  if (d.idx < 0 || static_cast<std::size_t>(d.idx) >= sources.size()) return std::nullopt;

  if (!std::isfinite(pointerXmm) || !std::isfinite(pointerYmm)) return std::nullopt;
  const double dxMm = pointerXmm - d.startX;
  const double dyMm = pointerYmm - d.startY;
  if (!d.moved && std::hypot(dxMm, dyMm) >= kClickEpsMm) d.moved = true;
  const double dxM = fromMm(dxMm);
  const double dyM = -fromMm(dyMm);  // svg y down, plate y up

  std::vector<cryo::HeatSourceRect> next = sources;
  if (d.mode == DragMode::Resize) {
    const cryo::HeatSourceRect& o = d.orig;
    // Geometry is an absolute pointer-down snapshot; metadata may have committed meanwhile.
    cryo::HeatSourceRect r = next[static_cast<std::size_t>(d.idx)];
    r.x = o.x;
    r.y = o.y;
    r.w = boundedSize(o.w + dxM, plateW - o.x, r.w);
    r.d = boundedSize(o.d + dyM, plateD - o.y, r.d);
    next[static_cast<std::size_t>(d.idx)] = r;
  } else {
    // Rigid group translation, clamped to the group.
    std::vector<cryo::HeatSourceRect> memberOrigs;
    memberOrigs.reserve(d.members.size());
    for (const DragMember& m : d.members) memberOrigs.push_back(m.orig);
    const GroupDelta gd = groupMoveDelta(d.orig, memberOrigs, dxM, dyM, plateW, plateD);
    for (const DragMember& m : d.members) {
      if (m.idx < 0 || static_cast<std::size_t>(m.idx) >= next.size()) continue;
      // Keep the pointer-down geometry, but merge it over each source's current metadata.
      cryo::HeatSourceRect r = next[static_cast<std::size_t>(m.idx)];
      r.x = m.orig.x + gd.dx;
      r.y = m.orig.y + gd.dy;
      r.w = m.orig.w;
      r.d = m.orig.d;
      next[static_cast<std::size_t>(m.idx)] = r;
    }
  }
  return next;
}

// endDrag — clears drag; no-move Move click of a group member collapses.
void endDrag(LoadMapUiState& st) {
  if (!st.drag.has_value()) return;
  const LoadMapDrag d = *st.drag;
  st.drag.reset();
  if (d.mode == DragMode::Move && !d.moved && d.collapseTo.has_value())
    st.selected = {*d.collapseTo};
}

// --------------------------------------------------------------------------------------------
// Marquee transitions (loadMapModel begin/move/endMarquee).
// --------------------------------------------------------------------------------------------
void beginMarquee(LoadMapUiState& st, bool ctrl, double pointerXmm, double pointerYmm) {
  LoadMapMarquee m;
  m.startX = pointerXmm;
  m.startY = pointerYmm;
  m.curX = pointerXmm;
  m.curY = pointerYmm;
  m.additive = ctrl;
  m.moved = false;
  st.marquee = m;
}

void moveMarquee(LoadMapUiState& st, double pointerXmm, double pointerYmm) {
  if (!st.marquee.has_value()) return;
  LoadMapMarquee& m = *st.marquee;
  if (!m.moved && std::hypot(pointerXmm - m.startX, pointerYmm - m.startY) >= kClickEpsMm)
    m.moved = true;
  m.curX = pointerXmm;
  m.curY = pointerYmm;
}

void endMarquee(LoadMapUiState& st, const std::vector<cryo::HeatSourceRect>& sources, double Dmm,
                double pointerXmm, double pointerYmm) {
  if (!st.marquee.has_value()) return;
  const LoadMapMarquee m = *st.marquee;
  st.marquee.reset();
  if (!m.moved) {
    // Bare background click clears the selection; a ctrl-held click preserves it.
    if (!m.additive) st.selected.clear();
    return;
  }
  // Intersection runs in svg-mm space; the AABB of start..the final pointer.
  const RectXYWD band{
      std::min(m.startX, pointerXmm),
      std::min(m.startY, pointerYmm),
      std::abs(pointerXmm - m.startX),
      std::abs(pointerYmm - m.startY),
  };
  const std::vector<int> hits = marqueeHits(band, sources, Dmm);
  if (m.additive) {
    for (const int h : hits) st.selected.insert(h);  // union with existing selection
  } else {
    st.selected = std::set<int>(hits.begin(), hits.end());
  }
}

// --------------------------------------------------------------------------------------------
// withTypedGeom — typed geometry, exact values within the plate bounds.
// --------------------------------------------------------------------------------------------
std::optional<std::vector<cryo::HeatSourceRect>> withTypedGeom(
    const std::vector<cryo::HeatSourceRect>& sources, int idx, GeomField f, double valueMm,
    double plateW, double plateD) {
  if (idx < 0 || static_cast<std::size_t>(idx) >= sources.size()) return std::nullopt;
  if (!std::isfinite(valueMm)) return std::nullopt;
  std::vector<cryo::HeatSourceRect> next = sources;
  cryo::HeatSourceRect& s = next[static_cast<std::size_t>(idx)];
  const double v = fromMm(valueMm);
  switch (f) {
    case GeomField::X:
      s.x = clamp(v, 0, std::max(0.0, plateW - s.w));
      break;
    case GeomField::Y:
      s.y = clamp(v, 0, std::max(0.0, plateD - s.d));
      break;
    case GeomField::W:
      s.w = boundedSize(v, plateW - s.x, s.w);
      break;
    case GeomField::D:
      s.d = boundedSize(v, plateD - s.y, s.d);
      break;
  }
  return next;
}

// --- E8β meshed-IHS block (D-E8-1/2/3) — mirror of loadMapModel.ts ---------------------------

RectSlabClass classifyRectSlab(const cryo::HeatSourceRect& s,
                               const std::optional<cryo::IhsBlockSpec>& ihsBlock,
                               double voxelSize) {
  if (!ihsBlock.has_value()) return RectSlabClass::None;
  const double eps = 1e-9;
  const double sx0 = s.x;
  const double sx1 = s.x + s.w;
  const double sy0 = s.y;
  const double sy1 = s.y + s.d;
  const double bx0 = ihsBlock->x;
  const double bx1 = ihsBlock->x + ihsBlock->w;
  const double by0 = ihsBlock->y;
  const double by1 = ihsBlock->y + ihsBlock->d;
  const bool inside = sx0 >= bx0 - eps && sx1 <= bx1 + eps && sy0 >= by0 - eps && sy1 <= by1 + eps;
  if (!inside) {
    const bool disjoint =
        sx1 <= bx0 + eps || sx0 >= bx1 - eps || sy1 <= by0 + eps || sy0 >= by1 - eps;
    return disjoint ? RectSlabClass::Outside : RectSlabClass::Partial;
  }
  // Voxel-resolution containment at the current dx — the SAME expressions ihsLandingContained
  // (voxelize.cpp) compares: landing columns eps-INCLUSIVE vs slab fill strict eps-EXCLUSIVE.
  const double dx = voxelSize;
  if (!(dx > 0)) return RectSlabClass::Inside;
  const double veps = 1e-9 * dx;
  const double i0 = std::ceil((s.x - veps) / dx - 0.5);
  const double i1 = std::floor((s.x + s.w + veps) / dx - 0.5);
  const double j0 = std::ceil((s.y - veps) / dx - 0.5);
  const double j1 = std::floor((s.y + s.d + veps) / dx - 0.5);
  if (i0 > i1 || j0 > j1) return RectSlabClass::Inside;  // no loaded columns — LOAD_OUTSIDE_PLATE
  const double si0 = std::ceil((ihsBlock->x + veps) / dx - 0.5);
  const double si1 = std::floor((ihsBlock->x + ihsBlock->w - veps) / dx - 0.5);
  const double sj0 = std::ceil((ihsBlock->y + veps) / dx - 0.5);
  const double sj1 = std::floor((ihsBlock->y + ihsBlock->d - veps) / dx - 0.5);
  const bool contained = i0 >= si0 && i1 <= si1 && j0 >= sj0 && j1 <= sj1;
  return contained ? RectSlabClass::Inside : RectSlabClass::EdgeFlush;
}

// D-E8γ-3: ihsBlockSupported is retired — the meshed slab is supported in every wetted mode.

cryo::IhsBlockSpec defaultIhsBlock(const std::vector<cryo::HeatSourceRect>& sources, double plateW,
                                   double plateD) {
  const double margin = 0.002;
  if (sources.empty()) {
    const double w = std::min(0.04, plateW);
    const double d = std::min(0.04, plateD);
    return {(plateW - w) / 2, (plateD - d) / 2, w, d, 3};
  }
  double x0 = std::numeric_limits<double>::infinity();
  double y0 = std::numeric_limits<double>::infinity();
  double x1 = -std::numeric_limits<double>::infinity();
  double y1 = -std::numeric_limits<double>::infinity();
  for (const cryo::HeatSourceRect& s : sources) {
    x0 = std::min(x0, s.x);
    y0 = std::min(y0, s.y);
    x1 = std::max(x1, s.x + s.w);
    y1 = std::max(y1, s.y + s.d);
  }
  const double bx0 = std::max(0.0, x0 - margin);
  const double by0 = std::max(0.0, y0 - margin);
  const double bx1 = std::min(plateW, x1 + margin);
  const double by1 = std::min(plateD, y1 + margin);
  return {bx0, by0, bx1 - bx0, by1 - by0, 3};
}

cryo::IhsBlockSpec withIhsBlockGeom(cryo::IhsBlockSpec block, GeomField f, double valueMm,
                                    double plateW, double plateD) {
  if (!std::isfinite(valueMm)) return block;
  const double v = fromMm(valueMm);
  switch (f) {
    case GeomField::X:
      block.x = clamp(v, 0, std::max(0.0, plateW - block.w));
      break;
    case GeomField::Y:
      block.y = clamp(v, 0, std::max(0.0, plateD - block.d));
      break;
    case GeomField::W:
      block.w = boundedSize(v, plateW - block.x, block.w);
      break;
    case GeomField::D:
      block.d = boundedSize(v, plateD - block.y, block.d);
      break;
  }
  return block;
}

cryo::IhsBlockSpec centerIhsBlock(cryo::IhsBlockSpec block, double plateW, double plateD) {
  block.x = std::max(0.0, (plateW - block.w) / 2.0);
  block.y = std::max(0.0, (plateD - block.d) / 2.0);
  return block;
}

cryo::IhsBlockSpec withIhsBlockThickness(cryo::IhsBlockSpec block, double thicknessMm) {
  if (std::isfinite(thicknessMm) && thicknessMm > 0) block.thicknessMm = thicknessMm;
  return block;
}

void applyIhsBlock(AppState& st, std::optional<cryo::IhsBlockSpec> next) {
  st.plate.ihsBlock = std::move(next);
  st.markPlateInputChanged();
}

// Generated rect labels never repeat a surviving one: the engine keys a rect's placement row by it.
namespace {
bool labelTaken(const std::vector<cryo::HeatSourceRect>& sources, const std::string& label) {
  return std::any_of(sources.begin(), sources.end(), [&](const cryo::HeatSourceRect& s) {
    return s.label.has_value() && *s.label == label;
  });
}
}  // namespace

std::string uniqueSourceLabel(const std::vector<cryo::HeatSourceRect>& sources,
                              const std::string& base) {
  std::string candidate = base;
  for (int n = 2; labelTaken(sources, candidate); ++n) candidate = base + " " + std::to_string(n);
  return candidate;
}

// --------------------------------------------------------------------------------------------
// withAddedSource — NO upper clamp on x/y (verbatim).
// --------------------------------------------------------------------------------------------
std::vector<cryo::HeatSourceRect> withAddedSource(std::vector<cryo::HeatSourceRect> sources,
                                                  double plateW, double plateD) {
  const double w = std::min(0.01, plateW);
  const double d = std::min(0.01, plateD);
  // "src {n+1}" from the pre-append source count, or the next number up while that label is taken
  // (a delete leaves a gap, so the count alone can collide with a surviving label).
  std::size_t n = sources.size();
  while (labelTaken(sources, std::string("src ") + std::to_string(n + 1))) ++n;
  cryo::HeatSourceRect r;
  r.x = std::max(0.0, (plateW - w) / 2);
  r.y = std::max(0.0, (plateD - d) / 2);
  r.w = w;
  r.d = d;
  r.power = 100;
  r.label = std::string("src ") + std::to_string(n + 1);
  sources.push_back(std::move(r));
  return sources;
}

// --------------------------------------------------------------------------------------------
// withDuplicatedSource — exact +2 mm offset within bounds; label only when the
// original label is present AND non-empty (web `s.label ?` truthiness), else undefined.
// --------------------------------------------------------------------------------------------
std::vector<cryo::HeatSourceRect> withDuplicatedSource(std::vector<cryo::HeatSourceRect> sources,
                                                       int idx, double plateW, double plateD) {
  if (idx < 0 || static_cast<std::size_t>(idx) >= sources.size()) return sources;
  const cryo::HeatSourceRect s = sources[static_cast<std::size_t>(idx)];
  cryo::HeatSourceRect copy = s;
  copy.x = clamp(s.x + 0.002, 0, std::max(0.0, plateW - s.w));
  copy.y = clamp(s.y + 0.002, 0, std::max(0.0, plateD - s.d));
  if (s.label.has_value() && !s.label->empty())
    copy.label = uniqueSourceLabel(sources, *s.label + " copy");
  else
    copy.label = std::nullopt;
  sources.push_back(std::move(copy));
  return sources;
}

// --------------------------------------------------------------------------------------------
// applyPreset (loadMapModel.applyLoadPreset)
// --------------------------------------------------------------------------------------------
std::optional<PresetApplication> applyPreset(const std::string& presetId, double presetPower,
                                             double plateW, double plateD) {
  const std::vector<cryo::plate::LoadPreset>& presets = cryo::plate::loadPresets();
  const cryo::plate::LoadPreset* preset = nullptr;
  for (const cryo::plate::LoadPreset& p : presets) {
    if (p.id == presetId) {
      preset = &p;
      break;
    }
  }
  if (preset == nullptr) return std::nullopt;  // unknown/empty presetId: complete no-op

  std::vector<cryo::HeatSourceRect> built = preset->build(presetPower);
  CenteredPreset centered =
      centerPresetSources(built, preset->footprintW, preset->footprintD, plateW, plateD);

  PresetApplication out;
  out.sources = std::move(centered.sources);
  // E8/β (D-E8-6): center the meshed slab with the identical offset centerPresetSources applies to
  // the rects (ox/oy = (plate − footprint)/2), so on-slab sources keep their inside-the-slab margin.
  // β review presets MINOR-1: then CLAMP to plate bounds exactly like defaultIhsBlock — on an
  // undersized plate the mesh fill silently trims an overhanging slab, but ihsSpreadRatio grows
  // the cone against the SPEC footprint (anti-conservative). Mirror of applyLoadPreset.
  if (preset->ihsBlock.has_value()) {
    const double cx = preset->ihsBlock->x + (plateW - preset->footprintW) / 2;
    const double cy = preset->ihsBlock->y + (plateD - preset->footprintD) / 2;
    const double bx0 = std::max(0.0, cx);
    const double by0 = std::max(0.0, cy);
    const double bx1 = std::min(plateW, cx + preset->ihsBlock->w);
    const double by1 = std::min(plateD, cy + preset->ihsBlock->d);
    out.ihsBlock =
        cryo::IhsBlockSpec{bx0, by0, bx1 - bx0, by1 - by0, preset->ihsBlock->thicknessMm};
  }
  // Warn string byte-verbatim, every dimension through fmtMm(v, 0); fits ⇒ clear.
  if (centered.fits) {
    out.warn = std::nullopt;
  } else {
    out.warn = "Preset footprint " + fmtMm(preset->footprintW, 0) + " × " +
               fmtMm(preset->footprintD, 0) + " exceeds the plate (" + fmtMm(plateW, 0) + " × " +
               fmtMm(plateD, 0) + ") — sources overhang the base.";
  }
  return out;
}

// --------------------------------------------------------------------------------------------
// E13/P2 3-D source bodies (D-E13-18). See the loadmap.hpp block for the contract; the math is
// the sibling rules verbatim (withIhsBlockGeom / withAddedSource / withDuplicatedSource /
// applyLoadSources), never re-derived.
// --------------------------------------------------------------------------------------------

namespace {

bool bodyIdTaken(const std::vector<cryo::SourceBodySpec>& bodies, const std::string& id) {
  for (const cryo::SourceBodySpec& b : bodies) {
    if (b.id == id) return true;
  }
  return false;
}

/// Does any body OTHER than `skip` still carry `id`? (The rename/remove interface-carry rule.)
bool otherBodyKeepsId(const std::vector<cryo::SourceBodySpec>& bodies, std::size_t skip,
                      const std::string& id) {
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    if (i == skip) continue;
    if (bodies[i].id == id) return true;
  }
  return false;
}

/// Every region id held by a body OTHER than `skip` (pass bodies.size() for all of them). The
/// engine keys a region's placement row by its id, so an id must be unique across the WHOLE body
/// list, not just within its own body.
std::set<std::string> regionIdsOutside(const std::vector<cryo::SourceBodySpec>& bodies,
                                       std::size_t skip) {
  std::set<std::string> ids;
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    if (i == skip) continue;
    for (const cryo::HeatRegionSpec& r : bodies[i].regions) ids.insert(r.id);
  }
  return ids;
}

}  // namespace

std::string nextFreeBodyId(const std::vector<cryo::SourceBodySpec>& bodies) {
  // FIRST free "die N" — bounded by size + 1, since N ids cannot occupy N + 1 slots.
  for (std::size_t n = 1; n <= bodies.size() + 1; ++n) {
    const std::string candidate = "die " + std::to_string(n);
    if (!bodyIdTaken(bodies, candidate)) return candidate;
  }
  return "die " + std::to_string(bodies.size() + 1);
}

std::vector<cryo::SourceBodySpec> normalizeBodyIds(std::vector<cryo::SourceBodySpec> bodies) {
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    if (!bodies[i].id.empty()) continue;
    bodies[i].id = nextFreeBodyId(bodies);  // the already-fixed rows count as taken
  }
  return bodies;
}

cryo::SourceBodySpec defaultSourceBody(const std::vector<cryo::SourceBodySpec>& bodies,
                                       double plateW, double plateD) {
  const double w = std::min(0.02, plateW);
  const double d = std::min(0.02, plateD);
  cryo::SourceBodySpec b;
  b.id = nextFreeBodyId(bodies);
  b.x = std::max(0.0, (plateW - w) / 2);  // exact centered position
  b.y = std::max(0.0, (plateD - d) / 2);
  b.w = w;
  b.d = d;
  b.h = 0.002;
  b.power = 100;
  b.material = std::nullopt;  // inherit the plate material (the P0 rule)
  return b;
}

cryo::SourceBodySpec withBodyGeom(cryo::SourceBodySpec body, BodyGeomField f, double valueMm,
                                  double plateW, double plateD) {
  if (!std::isfinite(valueMm)) return body;
  const double v = fromMm(valueMm);
  if (f == BodyGeomField::H) {
    if (v > 0) body.h = v;
    return body;
  }
  switch (f) {
    case BodyGeomField::X:
      body.x = clamp(v, 0, std::max(0.0, plateW - body.w));
      break;
    case BodyGeomField::Y:
      body.y = clamp(v, 0, std::max(0.0, plateD - body.d));
      break;
    case BodyGeomField::W:
      body.w = boundedSize(v, plateW - body.x, body.w);
      break;
    case BodyGeomField::D:
      body.d = boundedSize(v, plateD - body.y, body.d);
      break;
    case BodyGeomField::H:
      break;  // handled above
  }
  return body;
}

cryo::SourceBodySpec centerSourceBody(cryo::SourceBodySpec body, double plateW, double plateD) {
  body.x = std::max(0.0, (plateW - body.w) / 2.0);
  body.y = std::max(0.0, (plateD - body.d) / 2.0);
  return body;
}

std::vector<cryo::SourceBodySpec> withDuplicatedBody(std::vector<cryo::SourceBodySpec> bodies,
                                                     std::size_t idx, double plateW,
                                                     double plateD) {
  if (idx >= bodies.size()) return bodies;
  const cryo::SourceBodySpec src = bodies[idx];
  cryo::SourceBodySpec copy = src;
  // Tile right when the tile fits; otherwise offset by 2 mm within plate bounds.
  const double tiled = src.x + src.w + 0.002;
  if (tiled + src.w <= plateW) {
    copy.x = tiled;
  } else {
    copy.x = clamp(src.x + 0.002, 0, std::max(0.0, plateW - src.w));
    copy.y = clamp(src.y + 0.002, 0, std::max(0.0, plateD - src.d));
  }
  std::string candidate = src.id + " copy";
  for (int n = 2; bodyIdTaken(bodies, candidate); ++n) {
    candidate = src.id + " copy " + std::to_string(n);
  }
  copy.id = candidate;
  // A component body's cells come from its mesh, so a tagged copy would claim the original's
  // voxels and always be refused as SOURCE_BODY_OVERLAP. The copy is an analytic box at the
  // source's (CAD-resolved) extent, tiled as above.
  copy.component.reset();
  // Region ids are unique across the body list: "gpu-1.hot" re-qualifies as "gpu-1 copy.hot",
  // and any other id the source already holds is made unique by normalizeRegionIds.
  const std::string srcPrefix = src.id + ".";
  for (cryo::HeatRegionSpec& r : copy.regions) {
    if (r.id.size() > srcPrefix.size() && r.id.compare(0, srcPrefix.size(), srcPrefix) == 0)
      r.id = copy.id + "." + r.id.substr(srcPrefix.size());
  }
  copy.regions = normalizeRegionIds(std::move(copy.regions), copy.id,
                                    regionIdsOutside(bodies, bodies.size()));
  bodies.push_back(std::move(copy));
  return bodies;
}

BodyListEdit renameSourceBody(std::vector<cryo::SourceBodySpec> bodies,
                              std::vector<cryo::InterfaceSpec> interfaces, std::size_t idx,
                              std::string newId) {
  if (idx >= bodies.size()) return BodyListEdit{std::move(bodies), std::move(interfaces)};
  const std::string oldId = bodies[idx].id;
  bodies[idx].id = std::move(newId);
  // F-6 rename-carry: only when THIS body was the sole owner of the old id — otherwise the
  // rename would steal a sibling's interface row.
  if (oldId != bodies[idx].id && !otherBodyKeepsId(bodies, idx, oldId)) {
    for (cryo::InterfaceSpec& itf : interfaces) {
      if (itf.a == oldId) itf.a = bodies[idx].id;
    }
  }
  return BodyListEdit{std::move(bodies), std::move(interfaces)};
}

BodyListEdit withRemovedBody(std::vector<cryo::SourceBodySpec> bodies,
                             std::vector<cryo::InterfaceSpec> interfaces, std::size_t idx) {
  if (idx >= bodies.size()) return BodyListEdit{std::move(bodies), std::move(interfaces)};
  const std::string id = bodies[idx].id;
  const bool orphaned = !otherBodyKeepsId(bodies, idx, id);
  bodies.erase(bodies.begin() + static_cast<std::ptrdiff_t>(idx));
  if (orphaned) {
    std::vector<cryo::InterfaceSpec> kept;
    kept.reserve(interfaces.size());
    for (cryo::InterfaceSpec& itf : interfaces) {
      if (itf.a == id) continue;  // the row can never bind again
      kept.push_back(std::move(itf));
    }
    interfaces = std::move(kept);
  }
  return BodyListEdit{std::move(bodies), std::move(interfaces)};
}

std::vector<cryo::SourceBodySpec> withBodyMaterial(std::vector<cryo::SourceBodySpec> bodies,
                                                   std::size_t idx,
                                                   std::optional<cryo::PlateMaterial> material) {
  if (idx >= bodies.size()) return bodies;
  bodies[idx].material = std::move(material);
  return bodies;
}

BodyInterfaceView bodyInterfaceView(const std::vector<cryo::InterfaceSpec>& interfaces,
                                    const std::string& id) {
  BodyInterfaceView view;
  for (const cryo::InterfaceSpec& itf : interfaces) {
    if (itf.a != id || itf.b != "plate") continue;  // first valid entry wins (the engine's rule)
    view.present = true;
    view.resistance = itf.resistance;
    const bool hasT = itf.timThicknessMm.has_value();
    const bool hasK = itf.timK.has_value();
    view.tim = hasT && hasK;
    view.halfSpecified = hasT != hasK;
    view.timThicknessMm = itf.timThicknessMm.value_or(0.0);
    view.timK = itf.timK.value_or(0.0);
    view.effective = itf.resistance;
    if (view.tim) {
      view.effective += cryo::plate::contactLayerResistance(
          cryo::plate::ContactLayer{view.timThicknessMm, view.timK});
    }
    return view;
  }
  return view;
}

std::vector<cryo::InterfaceSpec> withBodyInterface(
    std::vector<cryo::InterfaceSpec> interfaces, const std::string& id, double resistance,
    std::optional<std::pair<double, double>> timThicknessMmAndK) {
  const bool erase = resistance == 0.0 && !timThicknessMmAndK.has_value();
  if (erase) {
    std::vector<cryo::InterfaceSpec> kept;
    kept.reserve(interfaces.size());
    for (cryo::InterfaceSpec& itf : interfaces) {
      if (itf.a == id && itf.b == "plate") continue;  // canonical-absent
      kept.push_back(std::move(itf));
    }
    return kept;
  }
  for (cryo::InterfaceSpec& itf : interfaces) {
    if (itf.a != id || itf.b != "plate") continue;  // upsert IN PLACE — list order is preserved
    itf.resistance = resistance;
    itf.timThicknessMm = timThicknessMmAndK.has_value()
                             ? std::optional<double>(timThicknessMmAndK->first)
                             : std::nullopt;
    itf.timK = timThicknessMmAndK.has_value()
                   ? std::optional<double>(timThicknessMmAndK->second)
                   : std::nullopt;
    return interfaces;
  }
  cryo::InterfaceSpec added;
  added.a = id;
  added.b = "plate";
  added.resistance = resistance;
  if (timThicknessMmAndK.has_value()) {
    added.timThicknessMm = timThicknessMmAndK->first;
    added.timK = timThicknessMmAndK->second;
  }
  interfaces.push_back(std::move(added));
  return interfaces;
}

double totalPlatePower(const std::vector<cryo::HeatSourceRect>& sources,
                       const std::vector<cryo::SourceBodySpec>& bodies) {
  double acc = totalPower(sources);
  for (const cryo::SourceBodySpec& b : bodies) acc += b.power;
  return acc;
}

namespace {

/// The component tags in body order, untagged bodies skipped: what the plate/source split and
/// the CAD-bounds rewrite depend on. Adding or removing an analytic box leaves it unchanged.
std::vector<int> componentTags(const std::vector<cryo::SourceBodySpec>& bodies) {
  std::vector<int> tags;
  for (const cryo::SourceBodySpec& b : bodies)
    if (b.component.has_value()) tags.push_back(*b.component);
  return tags;
}

/// Fold one component's vertices into a running per-axis minimum (f32 store values widened to
/// double, exactly as meshBounds reads them in the solve).
void foldMinimum(std::optional<std::array<double, 3>>& acc, const cryo::TriangleMesh& body) {
  const std::vector<float>& p = body.positions;
  for (std::size_t k = 0; k + 2 < p.size(); k += 3) {
    if (!acc.has_value()) acc = std::array<double, 3>{static_cast<double>(p[k]),
                                                      static_cast<double>(p[k + 1]),
                                                      static_cast<double>(p[k + 2])};
    for (std::size_t a = 0; a < 3; ++a) {
      const double v = static_cast<double>(p[k + a]);
      if (v < (*acc)[a]) (*acc)[a] = v;
    }
  }
}

/// D-E14-7 / E18 2B: the PLATE's bbox minimum, the datum both side-face loads (its z) and ports
/// (all three axes) are authored from. With a live import the plate is every visible, untagged
/// component (resolveSourceBodyComponents' own selection). Measured over the ONE component array
/// the store holds, so a re-derive that re-centres the assembly (a rigid shift of everything)
/// never reads as a datum move. nullopt without a live import or with no plate geometry left.
std::optional<std::array<double, 3>> plateBoundsMin(const AppState& st,
                                                    const std::vector<cryo::SourceBodySpec>& bodies,
                                                    const std::vector<int>& hidden) {
  if (!st.plate.rawImport) return std::nullopt;
  std::optional<std::array<double, 3>> lowest;
  for (std::size_t i = 0; i < st.plate.bodies.size(); ++i) {
    const int index = static_cast<int>(i);
    if (std::find(hidden.begin(), hidden.end(), index) != hidden.end()) continue;
    if (std::any_of(bodies.begin(), bodies.end(),
                    [index](const cryo::SourceBodySpec& b) { return b.component == index; }))
      continue;
    foldMinimum(lowest, st.plate.bodies[i]);
  }
  return lowest;
}

/// The z of plateBoundsMin: the plate's bottom bbox plane, the side-face z datum.
std::optional<double> plateBottomZ(const AppState& st,
                                   const std::vector<cryo::SourceBodySpec>& bodies,
                                   const std::vector<int>& hidden) {
  const std::optional<std::array<double, 3>> lowest = plateBoundsMin(st, bodies, hidden);
  return lowest.has_value() ? std::optional<double>((*lowest)[2]) : std::nullopt;
}

/// Minimum of EVERY imported component in the one array the store holds (hidden and tagged
/// included). A re-centre shifts it with everything and it ignores which parts are plate, so it is
/// the stand-in datum while no plate geometry remains (an empty plate has no bbox).
std::optional<std::array<double, 3>> assemblyMin(const AppState& st) {
  if (!st.plate.rawImport) return std::nullopt;
  std::optional<std::array<double, 3>> lowest;
  for (const cryo::TriangleMesh& body : st.plate.bodies) foldMinimum(lowest, body);
  return lowest;
}

/// The z of assemblyMin: the assembly floor.
std::optional<double> assemblyFloorZ(const AppState& st) {
  const std::optional<std::array<double, 3>> lowest = assemblyMin(st);
  return lowest.has_value() ? std::optional<double>((*lowest)[2]) : std::nullopt;
}

/// Move one plate-local port by -shift, so plate minimum + port is unchanged when the minimum
/// moves by +shift. A box moves its min and max, a sphere its centre; nothing else changes.
void shiftPort(std::optional<cryo::PortRegion>& port, const std::array<double, 3>& shift) {
  if (!port.has_value()) return;
  std::visit(
      [&shift](auto& region) {
        using Region = std::decay_t<decltype(region)>;
        for (std::size_t a = 0; a < 3; ++a) {
          if (shift[a] == 0.0) continue;
          if constexpr (std::is_same_v<Region, cryo::PortBox>) {
            region.min[a] -= shift[a];
            region.max[a] -= shift[a];
          } else {
            region.center[a] -= shift[a];
          }
        }
      },
      *port);
}

/// E18 2A.7: the change of the plate's bbox minimum that `nextBodies` / `nextHidden` make, the
/// one shift every datum carry applies. The datum falls back to the assembly minimum while no
/// plate geometry remains (an empty plate has no bbox), so a round trip through an empty plate
/// carries every item back. nullopt without a live import, or when the minimum does not move.
std::optional<std::array<double, 3>> datumShift(const AppState& st,
                                                const std::vector<cryo::SourceBodySpec>& nextBodies,
                                                const std::vector<int>& nextHidden) {
  const std::optional<std::array<double, 3>> assembly = assemblyMin(st);
  const std::optional<std::array<double, 3>> beforePlate =
      plateBoundsMin(st, st.plate.sourceBodies, st.plate.meshImport.hiddenBodies);
  const std::optional<std::array<double, 3>> afterPlate = plateBoundsMin(st, nextBodies, nextHidden);
  const std::optional<std::array<double, 3>> before = beforePlate.has_value() ? beforePlate : assembly;
  const std::optional<std::array<double, 3>> after = afterPlate.has_value() ? afterPlate : assembly;
  if (!before.has_value() || !after.has_value() || *after == *before) return std::nullopt;
  return std::array<double, 3>{(*after)[0] - (*before)[0], (*after)[1] - (*before)[1],
                               (*after)[2] - (*before)[2]};
}

/// Move one plate-local footprint min corner by -shift on its two world axes (a zero shift
/// leaves the coordinate untouched, so an axis that did not move keeps its bits).
void shiftFootprint(double& x, double& y, double sx, double sy) {
  if (sx != 0.0) x -= sx;
  if (sy != 0.0) y -= sy;
}

}  // namespace

void carryPlateItemsWithDatum(AppState& st, const std::vector<cryo::SourceBodySpec>& nextBodies,
                              const std::vector<int>& nextHidden) {
  // E18 2A.7 (frame-and-ports F1-2B-01, [F] ruling 44): every plate-local item is measured from
  // the plate's bbox minimum, so when a tag, a release or a hide moves that minimum, every item is
  // shifted by the same change and keeps its world position: no item moves relative to the plate
  // or to another item. Before 2A.7 only the ports (all three axes) and the side-face loads (z)
  // followed, and a hide beside the plate moved the dies on it (D-E14-7 left x and y alone, for a
  // reason that covers tagging and not hiding). An item that lies off the new plate after the
  // shift (a load on the component just hidden) keeps its world position too: nothing is
  // clamped, moved onto the plate or deleted, the solve treats it as any load off the plate
  // (LOAD_OUTSIDE_PLATE, SOURCE_BODY_OUTSIDE_PLATE), and showing the component carries it back.
  // A generated plate is skipped (its ports are derived from its parameters, and it has no live
  // import to shift anyway).
  if (st.plate.generator.has_value()) return;
  const std::optional<std::array<double, 3>> shift = datumShift(st, nextBodies, nextHidden);
  if (!shift.has_value()) return;
  const double sx = (*shift)[0];
  const double sy = (*shift)[1];
  const double sz = (*shift)[2];
  shiftPort(st.plate.channels.inlet, *shift);
  shiftPort(st.plate.channels.outlet, *shift);
  shiftPort(st.plate.channels.bathSeal, *shift);  // the bath seal is a plate-local region too
  for (cryo::HeatSourceRect& r : st.plate.load.sources) {
    // (x, w) and (y, d) are the face's in-plane axes in ascending world order (D-E14-7): a top or
    // bottom face takes (x, y), a +/-x face (y, z) and a +/-y face (x, z).
    const cryo::LoadFaceDir face = r.face.value_or(cryo::LoadFaceDir::NegZ);
    if (face == cryo::LoadFaceDir::NegX || face == cryo::LoadFaceDir::PosX)
      shiftFootprint(r.x, r.y, sy, sz);
    else if (face == cryo::LoadFaceDir::NegY || face == cryo::LoadFaceDir::PosY)
      shiftFootprint(r.x, r.y, sx, sz);
    else
      shiftFootprint(r.x, r.y, sx, sy);
  }
  // The IHS slab and analytic source bodies hang from the plate's bottom plane, so z needs no
  // carry; their footprints are plate-local in x and y. A component body is placed by its mesh.
  if (st.plate.ihsBlock.has_value()) shiftFootprint(st.plate.ihsBlock->x, st.plate.ihsBlock->y, sx, sy);
  for (cryo::SourceBodySpec& body : st.plate.sourceBodies) {
    if (body.component.has_value()) continue;
    shiftFootprint(body.x, body.y, sx, sy);
  }
  // The jet-impingement target is a plate-local footprint on the plate too (E12, D-E12-1).
  if (st.plate.jet.has_value())
    shiftFootprint(st.plate.jet->target.x, st.plate.jet->target.y, sx, sy);
}

void carrySideLoadsWithDatum(AppState& st, const std::vector<cryo::SourceBodySpec>& nextBodies,
                             const std::vector<int>& nextHidden) {
  // D-E14-7 / D-E14-13: tagging, releasing or hiding a component that reaches below the plate
  // moves the plate's bottom bbox plane, which is the side-face z datum. Carry every side-face
  // rect with it so each load keeps its world position. ±z rects take z from the column walk,
  // and x/y never move: a component outside the plate's XY lattice is refused by the engine
  // (SOURCE_BODY_COMPONENT_OUTSIDE_GRID) rather than solved. While no plate geometry remains
  // (everything hidden or tagged) the datum is the assembly floor on that side, measured on the
  // same array, so a hide/show round trip through an empty plate leaves every load where it was.
  const std::optional<double> floorZ = assemblyFloorZ(st);
  const std::optional<double> beforePlate =
      plateBottomZ(st, st.plate.sourceBodies, st.plate.meshImport.hiddenBodies);
  const std::optional<double> afterPlate = plateBottomZ(st, nextBodies, nextHidden);
  const std::optional<double> before = beforePlate.has_value() ? beforePlate : floorZ;
  const std::optional<double> after = afterPlate.has_value() ? afterPlate : floorZ;
  if (!before.has_value() || !after.has_value() || *after == *before) return;
  const double dz = *after - *before;
  for (cryo::HeatSourceRect& r : st.plate.load.sources) {
    if (r.face && *r.face != cryo::LoadFaceDir::NegZ && *r.face != cryo::LoadFaceDir::PosZ)
      r.y -= dz;
  }
}

void carryPortsWithDatum(AppState& st, const std::vector<cryo::SourceBodySpec>& nextBodies,
                         const std::vector<int>& nextHidden) {
  // E18 2B (carry trigger table, loadmap.hpp): ports are plate-local, relative to the plate's bbox
  // minimum, and resolveChannelPorts adds that minimum back in the solve. Tagging, releasing or
  // hiding a component can move the minimum on any axis (a die hanging below, a bracket beside),
  // so each port is shifted by the change and keeps its world position. The datum falls back to
  // the assembly minimum while no plate geometry remains, as carrySideLoadsWithDatum's does, so a
  // round trip through an empty plate leaves the ports where they were.
  // E18 2A (the generator guard): a generated plate's ports are derived from its parameters, so
  // no carry moves them while the block is set.
  if (st.plate.generator.has_value()) return;
  PlateChannelsUI& ch = st.plate.channels;
  if (!ch.inlet.has_value() && !ch.outlet.has_value()) return;
  const std::optional<std::array<double, 3>> assembly = assemblyMin(st);
  const std::optional<std::array<double, 3>> beforePlate =
      plateBoundsMin(st, st.plate.sourceBodies, st.plate.meshImport.hiddenBodies);
  const std::optional<std::array<double, 3>> afterPlate =
      plateBoundsMin(st, nextBodies, nextHidden);
  const std::optional<std::array<double, 3>> before = beforePlate.has_value() ? beforePlate : assembly;
  const std::optional<std::array<double, 3>> after = afterPlate.has_value() ? afterPlate : assembly;
  if (!before.has_value() || !after.has_value() || *after == *before) return;
  const std::array<double, 3> shift{(*after)[0] - (*before)[0], (*after)[1] - (*before)[1],
                                    (*after)[2] - (*before)[2]};
  shiftPort(ch.inlet, shift);
  shiftPort(ch.outlet, shift);
}

FootprintCarryReport carryFootprintByCentre(AppState& st, const std::array<double, 2>& oldSize,
                                            const std::array<double, 2>& newSize) {
  // E18 / spec 2A (D-E18-1): items are plate-local from the bbox minimum, and a generated plate's
  // minimum is the origin before and after, so its centre moves from oldSize/2 to newSize/2. Each
  // top- or bottom-face item moves by that much in x and y and keeps its offset from the centre.
  // Side-face loads are authored along the face and up from the plate bottom; no single rule
  // places them on a resized face, so they stay where they are and are reported.
  const double dx = (newSize[0] - oldSize[0]) / 2.0;
  const double dy = (newSize[1] - oldSize[1]) / 2.0;
  // A load flush with an edge must not read as overhanging through rounding: 1 nm is far below
  // the float32 rounding of the plate mesh and far below any cell.
  constexpr double kOverhangTolerance = 1e-9;
  FootprintCarryReport report;
  std::vector<cryo::HeatSourceRect>& sources = st.plate.load.sources;
  for (std::size_t i = 0; i < sources.size(); ++i) {
    cryo::HeatSourceRect& r = sources[i];
    const std::string name = r.label ? *r.label : "load " + std::to_string(i + 1);
    const bool topOrBottom =
        !r.face || *r.face == cryo::LoadFaceDir::NegZ || *r.face == cryo::LoadFaceDir::PosZ;
    if (!topOrBottom) {
      report.unmoved.push_back(name);
      continue;
    }
    r.x += dx;
    r.y += dy;
    if (r.x < -kOverhangTolerance || r.y < -kOverhangTolerance ||
        r.x + r.w > newSize[0] + kOverhangTolerance || r.y + r.d > newSize[1] + kOverhangTolerance)
      report.overhanging.push_back(name);
  }
  if (st.plate.ihsBlock.has_value()) {
    st.plate.ihsBlock->x += dx;
    st.plate.ihsBlock->y += dy;
  }
  for (cryo::SourceBodySpec& body : st.plate.sourceBodies) {
    // A component body is placed by its mesh. On the apply path none is left: setPlateMesh
    // untags every component body first, so those bodies are carried here as analytic boxes.
    if (body.component.has_value()) continue;
    body.x += dx;
    body.y += dy;
  }
  return report;
}

namespace {

/// The plate total mirrored into the FIRST coldplate node (node order) with linkedToPlateLab ==
/// true, as a partial patch {Q} that preserves linkedToPlateLab and evapDP. No linked node: no
/// node write and no stale flag. The writes are exactly updateNodeData's (the node data,
/// cycleStale = true even when Q is unchanged, and invalidateGraphInputs' two revision bumps)
/// WITHOUT its markUserEdit: the mirror is a derived writer, and derived writers never mark
/// (E17 1B.4, [F] ruling 32), so a Plate Lab load or body edit keeps its plate label instead of
/// becoming "Edit cold plate". It stays in the same step: the open transaction captures the
/// graph change with the plate change.
void mirrorPlateTotalToLinkedColdPlate(AppState& st, double total) {
  for (PartNode& n : st.nodes) {
    if (kindOf(n.data) != PartKind::Coldplate) continue;
    const ColdPlateData& cpd = std::get<ColdPlateData>(n.data);
    if (!cpd.linkedToPlateLab) continue;
    ColdPlateData patched = cpd;  // partial patch {Q}: preserve linkedToPlateLab + evapDP
    patched.Q = total;
    n.data = PartData{patched};
    st.cycleStale = true;
    // updateNodeData's invalidateGraphInputs (private to AppState): both input revisions.
    ++st.cycleInputRevision;
    st.markPlateInputChanged();
    break;
  }
}

/// applySourceBodies with the hidden-component list as a second input, which
/// tagSourceBodyComponent changes when it binds or releases a component. Invalidates ONCE.
void storeSourceBodies(AppState& st, std::vector<cryo::SourceBodySpec> next,
                       std::vector<int> hidden) {
  next = normalizeBodyIds(std::move(next));  // never store an empty id (design_file.cpp:349-353)
  const bool resplit = componentTags(st.plate.sourceBodies) != componentTags(next) ||
                       hidden != st.plate.meshImport.hiddenBodies;
  // E18 2A.7: every plate-local item keeps its world position (ports, loads, IHS block, analytic
  // bodies and the jet target), measured on the old tags and hidden list, before they change.
  if (resplit) carryPlateItemsWithDatum(st, next, hidden);
  const double newTotal = totalPlatePower(st.plate.load.sources, next);
  st.plate.sourceBodies = std::move(next);
  st.plate.meshImport.hiddenBodies = std::move(hidden);
  if (resplit) st.refreshSourceBodyGeometry();
  st.markPlateInputChanged();
  // The applyLoadSources mirror — body power is plate power (loadmap.hpp).
  mirrorPlateTotalToLinkedColdPlate(st, newTotal);
}

}  // namespace

void applySourceBodies(AppState& st, std::vector<cryo::SourceBodySpec> next) {
  storeSourceBodies(st, std::move(next), st.plate.meshImport.hiddenBodies);
}

std::vector<cryo::HeatRegionSpec> normalizeRegionIds(std::vector<cryo::HeatRegionSpec> regions) {
  return normalizeRegionIds(std::move(regions), std::string(), {});
}

std::vector<cryo::HeatRegionSpec> normalizeRegionIds(std::vector<cryo::HeatRegionSpec> regions,
                                                     const std::string& bodyId,
                                                     const std::set<std::string>& taken) {
  // Never GENERATE an id some row already holds: every non-empty id in play is reserved first.
  std::set<std::string> reserved = taken;
  for (const auto& r : regions) if (!r.id.empty()) reserved.insert(r.id);
  const std::string prefix = bodyId.empty() ? std::string() : bodyId + ".";
  std::set<std::string> seen = taken;
  for (auto& r : regions) {
    if (!r.id.empty() && seen.insert(r.id).second) continue;
    // A taken name keeps the author's word, qualified by its body ("gpu-2.hot").
    if (!r.id.empty() && !prefix.empty() && reserved.insert(prefix + r.id).second) {
      r.id = prefix + r.id;
      seen.insert(r.id);
      continue;
    }
    for (std::size_t n = 1;; ++n) {
      const std::string id = prefix + "region-" + std::to_string(n);
      if (reserved.insert(id).second) { r.id = id; seen.insert(id); break; }
    }
  }
  return regions;
}

void applyHeatRegions(AppState& st, std::size_t bodyIndex,
                      std::vector<cryo::HeatRegionSpec> regions) {
  if (bodyIndex >= st.plate.sourceBodies.size()) return;
  auto bodies = st.plate.sourceBodies;
  // Only THIS body's ids are rewritten; other bodies' ids (even repeats a loaded design carries)
  // are left exactly as authored and only reserve their names here.
  bodies[bodyIndex].regions = normalizeRegionIds(std::move(regions), bodies[bodyIndex].id,
                                                 regionIdsOutside(bodies, bodyIndex));
  applySourceBodies(st, std::move(bodies));
}

void tagSourceBodyComponent(AppState& st, std::size_t bodyIndex, std::optional<int> component) {
  if (bodyIndex >= st.plate.sourceBodies.size()) return;
  auto bodies = st.plate.sourceBodies;
  st.resolveGeometryBinding(bodies[bodyIndex].id);
  const std::optional<int> released = bodies[bodyIndex].component;
  bodies[bodyIndex].component = component;
  std::vector<int> hidden = st.plate.meshImport.hiddenBodies;
  // The body IS the selected component, and a hidden component can be nobody's: selecting one
  // shows it (this is also how "Analytic box" below is undone).
  if (component.has_value())
    hidden.erase(std::remove(hidden.begin(), hidden.end(), *component), hidden.end());
  // Back to the analytic box: the box (already sized to the component's CAD bounds) REPLACES the
  // component, so the component is hidden rather than rejoining the plate solid beside its own
  // box. It stays visible while another body still is that component, or when it is the last
  // plate geometry the box could hang from.
  if (!component.has_value() && released.has_value() && *released >= 0 &&
      static_cast<std::size_t>(*released) < st.plate.bodies.size() &&
      std::find(hidden.begin(), hidden.end(), *released) == hidden.end() &&
      std::none_of(bodies.begin(), bodies.end(),
                   [&](const cryo::SourceBodySpec& b) { return b.component == released; })) {
    std::vector<int> replaced = hidden;
    replaced.push_back(*released);
    if (plateBottomZ(st, bodies, replaced).has_value()) hidden = std::move(replaced);
  }
  storeSourceBodies(st, std::move(bodies), std::move(hidden));
}

void applyInterfaces(AppState& st, std::vector<cryo::InterfaceSpec> next) {
  st.plate.interfaces = std::move(next);
  st.markPlateInputChanged();
}

void beginBodyDrag(LoadMapUiState& st, const std::vector<cryo::SourceBodySpec>& bodies, int idx,
                   double pointerXmm, double pointerYmm) {
  if (idx < 0 || static_cast<std::size_t>(idx) >= bodies.size()) return;
  LoadMapBodyDrag d;
  d.idx = idx;
  d.startX = pointerXmm;
  d.startY = pointerYmm;
  d.orig = bodies[static_cast<std::size_t>(idx)];
  d.moved = false;
  st.bodyDrag = std::move(d);
}

std::optional<std::vector<cryo::SourceBodySpec>> dragBody(
    LoadMapUiState& st, const std::vector<cryo::SourceBodySpec>& bodies, double pointerXmm,
    double pointerYmm, double plateW, double plateD) {
  if (!st.bodyDrag.has_value()) return std::nullopt;
  LoadMapBodyDrag& d = *st.bodyDrag;
  if (d.idx < 0 || static_cast<std::size_t>(d.idx) >= bodies.size())
    return std::nullopt;  // dead-drag guard (the list shrank mid-gesture)

  if (!std::isfinite(pointerXmm) || !std::isfinite(pointerYmm)) return std::nullopt;
  const double dxMm = pointerXmm - d.startX;
  const double dyMm = pointerYmm - d.startY;
  if (!d.moved && std::hypot(dxMm, dyMm) >= kClickEpsMm) d.moved = true;
  const double dxM = fromMm(dxMm);
  const double dyM = -fromMm(dyMm);  // svg y down, plate y up

  std::vector<cryo::SourceBodySpec> next = bodies;
  cryo::SourceBodySpec& b = next[static_cast<std::size_t>(d.idx)];
  // Geometry is the pointer-down snapshot (never incremental); metadata rides along from the
  // CURRENT row, so a power/material commit mid-drag is not reverted.
  b.x = clamp(d.orig.x + dxM, 0, std::max(0.0, plateW - d.orig.w));
  b.y = clamp(d.orig.y + dyM, 0, std::max(0.0, plateD - d.orig.d));
  b.w = d.orig.w;
  b.d = d.orig.d;
  return next;
}

void endBodyDrag(LoadMapUiState& st) { st.bodyDrag.reset(); }

// --------------------------------------------------------------------------------------------
// applyLoadSources — the STORE half. See loadmap.hpp STORE RULE.
// --------------------------------------------------------------------------------------------
void applyLoadSources(AppState& st, std::vector<cryo::HeatSourceRect> next) {
  // E13/P2 (D-E13-18): the mirror is the PLATE total — rects + bodies. Identical to
  // totalPower(next) while the body list is empty (every pre-E13 design).
  const double newTotal = totalPlatePower(next, st.plate.sourceBodies);
  st.plate.load.sources = std::move(next);
  st.markPlateInputChanged();
  // FIRST coldplate node (node order) with linkedToPlateLab == true: mirror Q. The cycle is
  // marked stale even when Q is unchanged — preserved verbatim (loadmap.hpp STORE RULE); the
  // write is updateNodeData's without its mark (mirrorPlateTotalToLinkedColdPlate).
  mirrorPlateTotalToLinkedColdPlate(st, newTotal);
}

}  // namespace cryo::app
