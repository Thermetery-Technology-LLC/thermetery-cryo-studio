// loadmap_editor.cpp — "Heat load map" card: ImDrawList painter + pointer plumbing.
// See loadmap_editor.hpp for the binding contract. ALL editor math lives in cryo/app/loadmap.hpp
// and is consumed here, never re-derived.
//
// Card / label / hint strings are byte-verbatim from src/ui/platelab/LoadMapEditor.tsx; colors
// mirror the .lm-* palette using src/index.css :root hexes (the N5.3 rule; matches
// ui/results_view.cpp / ui/builder/builder_canvas.cpp).
#include "loadmap_editor.hpp"

#include "../ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/app/body_material.hpp"   // E13/P2: the per-body material catalog
#include "cryo/app/graph_types.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/plate_geometry.hpp"  // plateFootprint, totalPower, fluxWcm2
#include "cryo/app/units.hpp"           // toMm, fmt, fmtMm, fmtQ
#include "cryo/plate/contact_materials.hpp"  // E5β stack calculator (table + breakdown)
#include "cryo/plate/presets.hpp"       // loadPresets (combo)
#include "ui/transient/transient_view_model.hpp"  // renameTransientProfileLabel (F-6 rename-carry)
#include "plate_panel_model.hpp"        // defaultTecStageSpec (E7γ TEC seed, single-sourced)
#include "number_field_model.hpp"
#include "plate_panel_widgets.hpp"      // plateNumberField
#include "region_editor_model.hpp"

namespace cryostudio::ui {

namespace {

using cryo::HeatSourceRect;
namespace ca = cryo::app;

// src/index.css :root theme values (hex-verbatim). --panel/--panel-2/--border/--text/--muted/
// --accent/--hot map the .lm-* fills+strokes. rgba() overlays keep the CSS alpha.
constexpr ImU32 kPanel = IM_COL32(0x11, 0x18, 0x23, 255);   // --panel  (lm-outline fill)
constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 255);  // --panel-2 (lm-svg bg)
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);  // --border
constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};   // --text
constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};  // --muted
constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f}; // --accent
constexpr ImU32 kText32 = IM_COL32(0xd8, 0xe4, 0xef, 255);
constexpr ImU32 kAccent32 = IM_COL32(0x53, 0xd7, 0xf0, 255);
constexpr ImU32 kHot = IM_COL32(0xff, 0x8a, 0x3d, 255);  // --hot (lm-rect stroke)
// .lm-rect fill rgba(255,138,42, .26); .selected .42.
constexpr ImU32 kRectFill = IM_COL32(0xff, 0x8a, 0x2a, 66);       // 0.26 * 255 ≈ 66
constexpr ImU32 kRectFillSel = IM_COL32(0xff, 0x8a, 0x2a, 107);   // 0.42 * 255 ≈ 107
// IHS footprint: cool cyan and deliberately translucent. It is painted between the plate and
// source layers, so overlapping orange source rectangles and labels stay authoritative.
constexpr ImU32 kIhsFill = IM_COL32(0x53, 0xd7, 0xf0, 38);
constexpr ImU32 kIhsBorder = IM_COL32(0x53, 0xd7, 0xf0, 190);
constexpr ImU32 kIhsText = IM_COL32(0x9a, 0xe9, 0xf7, 220);
// E13/P2 3-D source body: the --hot family one layer back from a source rect (fill 46 vs 66),
// so a die reads as a load without ever outshouting the rect painted over it.
constexpr ImU32 kBodyFill = IM_COL32(0xff, 0x8a, 0x2a, 46);
constexpr ImU32 kBodyText = IM_COL32(0xff, 0xc2, 0x94, 210);
// .lm-marquee fill rgba(90,200,250, .12); stroke --accent (dashed in the web — a thin solid
// outline here; the dash pattern is a recorded rendering deviation, ImDrawList has no dashes).
constexpr ImU32 kMarqueeFill = IM_COL32(90, 200, 250, 31);  // 0.12 * 255 ≈ 31

const ca::ColdPlateData* firstLinkedColdplate(const ca::AppState& st) {
  for (const ca::PartNode& n : st.nodes) {
    if (ca::kindOf(n.data) != ca::PartKind::Coldplate) continue;
    const ca::ColdPlateData& cpd = std::get<ca::ColdPlateData>(n.data);
    if (cpd.linkedToPlateLab) return &cpd;
  }
  return nullptr;
}

void textColored(const ImVec4& col, const char* s) {
  ImGui::PushStyleColor(ImGuiCol_Text, col);
  ImGui::TextUnformatted(s);
  ImGui::PopStyleColor();
}

// E5β responsive row wrap — the workshop chipSameLineWrap idiom (workshop_panel_widgets.cpp)
// adopted here: SameLine, then drop to a new line when the next cell would clip past the
// panel edge. ImGui::SameLine never wraps and the platelab-right child has no horizontal
// scrollbar, so overflow was silently unreachable (the E5α R″-cell bug: the x/y/w/d + R″ row
// measured ≈ 565+ px in the 400·uiScale column, 340·uiScale in narrow mode). The wrap
// decision + cell width live in plate_panel_model (pure, unit-tested); a horizontal
// scrollbar was considered and REJECTED — a form panel must never hide fields behind a
// scroll, and the web twin wraps via CSS grid rows instead.
void sameLineWrap(float nextCellW) {
  ImGui::SameLine();
  if (plateRowWrapBefore(ImGui::GetContentRegionAvail().x, nextCellW)) ImGui::NewLine();
}

// Width of one `label  [input] suffix` cell of the loadmap rows: measured label + item
// spacing + the fixed kLoadMapFieldWidthPx field (plateNumberField uiScale-multiplies
// internally, so scale here too; the SAME constant every field call site passes — Gate-β
// review ui NOTE-1) + suffix gap/text (plate_panel_widgets.cpp: 6-px gap before a suffix).
float numberCellWidth(const char* lbl, const char* suffix) {
  const float us = uiScale();
  const bool haveSuffix = suffix != nullptr && suffix[0] != '\0';
  return plateRowCellWidth(ImGui::CalcTextSize(lbl).x, ImGui::GetStyle().ItemSpacing.x,
                           kLoadMapFieldWidthPx * us, haveSuffix ? 6.0f * us : 0.0f,
                           haveSuffix ? ImGui::CalcTextSize(suffix).x : 0.0f);
}

// TIM catalog combo: names from the gated table; per-entry tooltip carries k + the datasheet
// title (composed-with-variable — exempt from the string gate, fmt-pinned). Extracted from the
// E5β stack calculator's local lambda when E13 gained a second call site (the per-body interface
// row): the two must offer the identical table, so there is exactly ONE of these.
void timCombo(const char* id, std::string& target) {
  const cryo::plate::ContactMaterial* cur = cryo::plate::contactMaterialById(target);
  ImGui::SetNextItemWidth(200.0f * uiScale());
  if (ImGui::BeginCombo(id, cur != nullptr ? cur->name.c_str() : target.c_str())) {
    for (const cryo::plate::ContactMaterial& m : cryo::plate::contactMaterials()) {
      const bool selected = m.id == target;
      if (ImGui::Selectable(m.name.c_str(), selected)) target = m.id;
      if (ImGui::IsItemHovered()) {
        const std::string tip =
            "k = " + ca::fmt(m.kWmK, 2) + " W/(m·K) — " + m.provenance.datasheetTitle;
        ImGui::SetTooltip("%s", tip.c_str());
      }
    }
    ImGui::EndCombo();
  }
}

// E13/P2 (D-E13-18): the TIM bond line a freshly-ticked "TIM layer" checkbox seeds. Both fields
// are written together so SOURCE_BODY_TIM_IGNORED is unreachable from the GUI (the half-set
// advisory exists for hand-authored design files only).
constexpr double kBodyTimSeedThicknessMm = 0.05;
constexpr const char* kBodyTimDefaultId = "arctic-mx4";

/// k of a TIM pick, falling back to the seed default when the id is unknown (a design authored
/// against a future catalog).
double bodyTimK(const std::string& pickId) {
  if (const cryo::plate::ContactMaterial* m = cryo::plate::contactMaterialById(pickId))
    return m->kWmK;
  if (const cryo::plate::ContactMaterial* d = cryo::plate::contactMaterialById(kBodyTimDefaultId))
    return d->kWmK;
  return 1.0;
}

}  // namespace

void drawLoadMapEditor(cryo::app::AppState& st, PlateLabUiState& ui) {
  enum class StructuralActionKind : std::uint8_t { ApplyPreset, Duplicate, Remove, Add };
  struct StructuralAction {
    StructuralActionKind kind;
    std::size_t index{0};
  };

  ca::LoadMapUiState& lm = ui.loadmap;
  ImGuiIO& io = ImGui::GetIO();
  const bool ctrl = io.KeyCtrl || io.KeySuper;  // web: e.ctrlKey || e.metaKey

  // Footprint via the mirrored pure helper; Wmm/Dmm are the SVG viewBox extents.
  const bool hasMesh = st.plate.meshBounds.has_value();
  const ca::PlateFootprint fp = ca::plateFootprint(st.plate.meshBounds);
  const double plateW = fp.W;
  const double plateD = fp.D;
  const double Wmm = ca::toMm(plateW);
  const double Dmm = ca::toMm(plateD);

  // E13/P2 (D-E13-18): the queued body list edit — the rect StructuralAction twin. Structural
  // work runs AFTER every row is submitted so it consumes the latest committed state.
  enum class BodyActionKind : std::uint8_t { Add, Duplicate, Remove };
  struct BodyStructuralAction {
    BodyActionKind kind;
    std::size_t index{0};
  };

  std::vector<HeatSourceRect> sources = st.plate.load.sources;      // frame snapshot
  std::vector<cryo::SourceBodySpec> bodies = st.plate.sourceBodies;  // frame snapshot (E13/P2)
  // The linked-coldplate chip mirrors what the store mirrors: rects AND bodies (D-E13-18).
  const double total = ca::totalPlatePower(sources, bodies);
  std::optional<StructuralAction> pendingStructuralAction;
  std::optional<BodyStructuralAction> pendingBodyAction;

  // ---- panel head (LoadMapEditor) ----
  textColored(kText, "Heat load map");
  if (firstLinkedColdplate(st) != nullptr) {
    const std::string chip = "→ drives Cold plate node (" + ca::fmtQ(total) + ")";
    // E5β: wrap-aware — the chip drops below the heading instead of clipping when narrow
    // (SmallButton width = text + 2·FramePadding.x).
    sameLineWrap(ImGui::CalcTextSize(chip.c_str()).x +
                 ImGui::GetStyle().FramePadding.x * 2.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    ImGui::PushStyleColor(ImGuiCol_Border, kAccent);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 999.0f);
    ImGui::SmallButton(chip.c_str());
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
  }

  // ---- no-mesh hint ----
  if (!hasMesh) {
    // E14 (D-E14-18): an import whose every visible component is hidden or tagged says so; the
    // reason is a sentence, so it wraps.
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextWrapped("%s", noPlateLoadMapNote(st).c_str());
    ImGui::PopStyleColor();
  }

  // ============================================================================
  // SVG canvas mirror. LoadMapLayout maps the mm viewBox into the card width;
  // height = width·(Dmm+6)/(Wmm+6) (the web intrinsic-aspect sizing).
  // ============================================================================
  const double vbW = Wmm + 6;
  const double vbH = Dmm + 6;
  float availW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
  float availH = static_cast<float>(availW * vbH / vbW);
  const ca::LoadMapLayout L = ca::layoutLoadMap(availW, availH, Wmm, Dmm);
  const ImVec2 canvasOrigin = ImGui::GetCursorScreenPos();

  // Background item first, allowing later rect/grip items to overlap it (grips submitted last are
  // hit-tested first — loadmap_editor.hpp). A press on the empty background begins a marquee
  // (svg onPointerDown = startMarquee); a source press captures that item instead (web:
  // rect/grip stopPropagation), so the marquee begin is guarded on !itemActivated. Submitted
  // BEFORE the wheel-zoom block below (bug fix) so SetItemKeyOwner has an item to claim the wheel
  // for — see there.
  ImGui::SetNextItemAllowOverlap();
  ImGui::SetCursorScreenPos(canvasOrigin);
  ImGui::InvisibleButton("##lm_canvas", ImVec2(availW, availH));
  const bool bgAct = ImGui::IsItemActivated();
  const bool bgActive = ImGui::IsItemActive();
  const bool bgDeact = ImGui::IsItemDeactivated();
  // Bug fix (live-only shimmer no screenshot can catch): scrolling the wheel over the canvas used
  // to BOTH zoom the map below AND scroll the enclosing "platelab-right" panel underneath it in
  // the same gesture — nothing had claimed the wheel, so ImGui's default scroll-the-hovered-
  // window behavior fired in addition to this card's own zoom handling. Two competing transforms
  // landing in the same frame reads exactly like the reported doubling while it's live (each
  // wheel tick jumps the whole card AND rescales the map inside it), yet vanishes on a screenshot
  // (a still frame only ever shows one consistent, already-composited result). SetItemKeyOwner
  // (the documented idiom: "Button(...); if (SetItemKeyOwner(...)) {...} to make hovering/
  // activating a button disable wheel for scrolling", imgui.h) claims MouseWheelY for the
  // just-submitted canvas item so the panel no longer double-consumes the same wheel event.
  ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
  bool itemActivated = false;  // a rect/grip took this frame's press

  // Native-only mouse-wheel zoom (no web twin — the SVG has no zoom control): scroll centered on
  // the cursor, clamped 0.5x-8x. availH above is derived to match the mm viewBox aspect exactly,
  // so layoutLoadMap's "meet" fit never letterboxes here (L.originX/Y are always 0) — panPx is
  // therefore the WHOLE effective origin, not an addition to it.
  if (ImGui::IsMouseHoveringRect(canvasOrigin, ImVec2(canvasOrigin.x + availW, canvasOrigin.y + availH))) {
    const float wheel = ImGui::GetIO().MouseWheel;
    if (wheel != 0.0f) {
      const double oldZoom = ui.loadmapZoom.zoom;
      const double newZoom =
          std::clamp(oldZoom * std::pow(1.1, static_cast<double>(wheel)), 0.5, 8.0);
      if (newZoom != oldZoom) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const double oldPxPerMm = L.pxPerMm * oldZoom;
        const double mmUnderCursorX =
            (mouse.x - canvasOrigin.x - ui.loadmapZoom.panPxX) / oldPxPerMm - 3.0;
        const double mmUnderCursorY =
            (mouse.y - canvasOrigin.y - ui.loadmapZoom.panPxY) / oldPxPerMm - 3.0;
        const double newPxPerMm = L.pxPerMm * newZoom;
        ui.loadmapZoom.panPxX =
            (mouse.x - canvasOrigin.x) - (mmUnderCursorX + 3.0) * newPxPerMm;
        ui.loadmapZoom.panPxY =
            (mouse.y - canvasOrigin.y) - (mmUnderCursorY + 3.0) * newPxPerMm;
        ui.loadmapZoom.zoom = newZoom;
      }
    }
  }
  const double effPxPerMm = L.pxPerMm * ui.loadmapZoom.zoom;
  const double effOriginX = ui.loadmapZoom.panPxX;
  const double effOriginY = ui.loadmapZoom.panPxY;

  // mm → screen px and its inverse (px = origin + (mm − viewMin)·pxPerMm, viewMin = −3). origin/
  // pxPerMm fold in the zoom above (identity at the 1x/no-pan default), so painting and hit-
  // testing (drag/resize/marquee below) automatically stay pointer-accurate at any zoom.
  auto toScreen = [&](double mmX, double mmY) -> ImVec2 {
    return ImVec2(static_cast<float>(canvasOrigin.x + effOriginX + (mmX + 3.0) * effPxPerMm),
                  static_cast<float>(canvasOrigin.y + effOriginY + (mmY + 3.0) * effPxPerMm));
  };
  auto pointerMm = [&]() -> std::pair<double, double> {
    const ImVec2 m = ImGui::GetIO().MousePos;
    return {(m.x - canvasOrigin.x - effOriginX) / effPxPerMm - 3.0,
            (m.y - canvasOrigin.y - effOriginY) / effPxPerMm - 3.0};
  };

  // E13/P2 (D-E13-18): per-body MOVE items, submitted BEFORE the rect items so a rect always
  // wins the press where the two overlap. That overlap is illegal anyway (the solve refuses with
  // SOURCE_BODY_RECT_OVERLAP), so the ordering only decides which one the user grabs while
  // fixing it — and the rect is the thing that must stay grabbable. There is no grip: bodies
  // move only (resize is a recorded follow-up, D-E13-22).
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    const cryo::SourceBodySpec& b = bodies[i];
    if (b.component) continue;  // component geometry comes from the imported assembly
    const double bx = ca::toMm(b.x);
    const double by = Dmm - ca::toMm(b.y + b.d);
    const double bw = std::max(0.1, ca::toMm(b.w));
    const double bd = std::max(0.1, ca::toMm(b.d));

    ImGui::PushID(10000 + static_cast<int>(i));  // disjoint from the per-source PushID(i) space
    ImGui::SetNextItemAllowOverlap();
    ImGui::SetCursorScreenPos(toScreen(bx, by));
    ImGui::InvisibleButton("##lm_body", ImVec2(static_cast<float>(bw * effPxPerMm),
                                               static_cast<float>(bd * effPxPerMm)));
    const bool bodyAct = ImGui::IsItemActivated();
    const bool bodyActive = ImGui::IsItemActive();
    const bool bodyDeact = ImGui::IsItemDeactivated();
    if (bodyAct) {
      itemActivated = true;  // suppress the background marquee, exactly like a rect press
      const auto [mx, my] = pointerMm();
      ca::beginBodyDrag(lm, bodies, static_cast<int>(i), mx, my);
    }
    // Sample active motion AND the final release position. A click never writes geometry;
    // the gesture threshold is measured in pixels so zoom cannot impose a physical size floor.
    if ((bodyActive || (bodyDeact && ImGui::IsMouseReleased(ImGuiMouseButton_Left))) &&
        !bodyAct && lm.bodyDrag.has_value() &&
        lm.bodyDrag->idx == static_cast<int>(i)) {
      const auto [mx, my] = pointerMm();
      if (lm.bodyDrag->moved || ca::loadMapDragPastThreshold(lm.bodyDrag->startX,
            lm.bodyDrag->startY, mx, my, effPxPerMm, ImGui::GetIO().MouseDragThreshold)) {
        lm.bodyDrag->moved = true;
        std::optional<std::vector<cryo::SourceBodySpec>> nb =
            ca::dragBody(lm, bodies, mx, my, plateW, plateD);
        if (nb.has_value() && ((*nb)[i].x != bodies[i].x || (*nb)[i].y != bodies[i].y)) {
          ca::applySourceBodies(st, *nb);
          bodies = st.plate.sourceBodies;  // reflect the update in this frame's paint
        }
      }
    }
    if (bodyDeact && lm.bodyDrag.has_value() && lm.bodyDrag->idx == static_cast<int>(i))
      ca::endBodyDrag(lm);
    ImGui::PopID();
  }

  // Per-source interaction items (rect = move, grip = resize; grip AFTER rect).
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const HeatSourceRect& s = sources[i];
    if (s.face && static_cast<int>(*s.face) < 4) continue;  // side faces are authored in 3-D
    const double sx = ca::toMm(s.x);
    const double sy = Dmm - ca::toMm(s.y + s.d);
    const double sw = std::max(0.1, ca::toMm(s.w));
    const double sd = std::max(0.1, ca::toMm(s.d));

    ImGui::PushID(static_cast<int>(i));

    // rect (move)
    ImGui::SetNextItemAllowOverlap();
    ImGui::SetCursorScreenPos(toScreen(sx, sy));
    // Sized with effPxPerMm (not L.pxPerMm) to match toScreen — otherwise a zoomed hit-test rect
    // would drift from the visually zoomed/painted rect below.
    ImGui::InvisibleButton("##lm_rect",
                           ImVec2(static_cast<float>(sw * effPxPerMm),
                                  static_cast<float>(sd * effPxPerMm)));
    const bool rectAct = ImGui::IsItemActivated();
    const bool rectActive = ImGui::IsItemActive();
    const bool rectDeact = ImGui::IsItemDeactivated();

    // grip (resize) — 2×2 mm at plate-local (x+w, y+d) = svg top-right corner.
    ImGui::SetCursorScreenPos(toScreen(sx + sw - 1.0, sy - 1.0));
    ImGui::InvisibleButton("##lm_grip",
                           ImVec2(static_cast<float>(2.0 * effPxPerMm),
                                  static_cast<float>(2.0 * effPxPerMm)));
    const bool gripAct = ImGui::IsItemActivated();
    const bool gripActive = ImGui::IsItemActive();
    const bool gripDeact = ImGui::IsItemDeactivated();

    // Start drag on activation: beginDrag dispatches resize / ctrl-toggle /
    // group-move / single-move and updates the selection; it never applies geometry (the N7
    // apply-on-activation-frame guard) — a ctrl-toggle even starts no drag at all.
    if (rectAct || gripAct) {
      itemActivated = true;
      lm.selected = planarSourceSelection(lm.selected, sources);
      const auto [mx, my] = pointerMm();
      ca::beginDrag(lm, sources, static_cast<int>(i),
                    gripAct ? ca::DragMode::Resize : ca::DragMode::Move, ctrl, mx, my);
    }

    // Final release coordinates matter even when no intermediate move frame was delivered.
    if ((rectActive || gripActive || ((rectDeact || gripDeact) &&
          ImGui::IsMouseReleased(ImGuiMouseButton_Left))) &&
        !(rectAct || gripAct) && lm.drag.has_value() &&
        lm.drag->idx == static_cast<int>(i)) {
      const auto [mx, my] = pointerMm();
      if (lm.drag->moved || ca::loadMapDragPastThreshold(lm.drag->startX,
            lm.drag->startY, mx, my, effPxPerMm, ImGui::GetIO().MouseDragThreshold)) {
        lm.drag->moved = true;
        std::optional<std::vector<HeatSourceRect>> nr =
            ca::dragSources(lm, sources, mx, my, plateW, plateD);
        const bool changed = nr && std::any_of(lm.drag->members.begin(), lm.drag->members.end(),
            [&](const auto& member) {
              const auto index = static_cast<std::size_t>(member.idx);
              if (member.idx < 0 || index >= sources.size()) return false;
              const auto& a = (*nr)[index]; const auto& b = sources[index];
              return a.x != b.x || a.y != b.y || a.w != b.w || a.d != b.d;
            });
        if (changed) {
          ca::applyLoadSources(st, *nr);
          sources = st.plate.load.sources;  // reflect the update in this frame's paint
        }
      }
    }
    if ((rectDeact || gripDeact) && lm.drag.has_value() && lm.drag->idx == static_cast<int>(i)) {
      ca::endDrag(lm);  // clears drag; a no-move group-member click collapses to single-select
    }
    ImGui::PopID();
  }

  // Marquee lifecycle on the background (mirrors loadMapModel transitions). A no-move
  // endMarquee clears the selection (bare) or preserves it (ctrl-additive); a moved band
  // replaces / unions via marqueeHits.
  if (bgAct && !itemActivated) {
    const auto [mx, my] = pointerMm();
    ca::beginMarquee(lm, ctrl, mx, my);
  }
  if (bgActive && !bgAct && lm.marquee.has_value()) {
    const auto [mx, my] = pointerMm();
    if (lm.marquee->moved || ca::loadMapDragPastThreshold(lm.marquee->startX,
          lm.marquee->startY, mx, my, effPxPerMm, ImGui::GetIO().MouseDragThreshold)) {
      lm.marquee->moved = true;
      ca::moveMarquee(lm, mx, my);
    }
  }
  if (bgDeact && lm.marquee.has_value()) {
    const auto [mx, my] = pointerMm();
    if (ca::loadMapDragPastThreshold(lm.marquee->startX, lm.marquee->startY, mx, my,
                                    effPxPerMm, ImGui::GetIO().MouseDragThreshold))
      lm.marquee->moved = true;
    ca::endMarquee(lm, sources, Dmm, mx, my);
    lm.selected = planarSourceSelection(lm.selected, sources);
  }

  // ---- paint the canvas (uses the possibly-updated snapshot) ----
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(canvasOrigin, ImVec2(canvasOrigin.x + availW, canvasOrigin.y + availH),
                    kPanel2, 6.0f * uiScale());
  dl->AddRect(canvasOrigin, ImVec2(canvasOrigin.x + availW, canvasOrigin.y + availH), kBorder,
              6.0f * uiScale());
  // Consume the pure plan in order: plate -> IHS -> 3-D bodies -> sources. This makes overlap
  // deterministic and keeps sources legible above the translucent IHS footprint and the dies.
  for (const ca::LoadMapPaintRect& item :
       ca::loadMapPaintPlan(st.plate.ihsBlock, bodies, sources, Wmm, Dmm, true)) {
    const ImVec2 a = toScreen(item.x, item.y);
    const ImVec2 b = toScreen(item.x + item.w, item.y + item.d);
    if (item.kind == ca::LoadMapPaintKind::Plate) {
      dl->AddRectFilled(a, b, kPanel, static_cast<float>(1.0 * effPxPerMm));
      dl->AddRect(a, b, kBorder, static_cast<float>(1.0 * effPxPerMm));
      continue;
    }
    if (item.kind == ca::LoadMapPaintKind::Ihs) {
      const float rounding = static_cast<float>(0.5 * effPxPerMm);
      dl->AddRectFilled(a, b, kIhsFill, rounding);
      dl->AddRect(a, b, kIhsBorder, rounding, 0, 1.0f * uiScale());
      const char* label = "IHS";
      const ImVec2 ts = ImGui::CalcTextSize(label);
      const ImVec2 mid = toScreen(item.x + item.w / 2.0, item.y + item.d / 2.0);
      dl->AddText(ImVec2(mid.x - ts.x * 0.5f, mid.y - ts.y * 0.5f), kIhsText, label);
      continue;
    }
    if (item.kind == ca::LoadMapPaintKind::Body) {
      // E13/P2: the --hot orange at a LIGHTER fill than a source rect (46 vs 66) — a die reads
      // as the same family as its load, one layer back.
      const std::size_t bi = static_cast<std::size_t>(item.bodyIndex);
      dl->AddRectFilled(a, b, kBodyFill);
      dl->AddRect(a, b, kHot, 0.0f, 0, 1.5f * uiScale());
      const std::string label = bodies[bi].id;
      const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
      const ImVec2 mid = toScreen(item.x + item.w / 2.0, item.y + item.d / 2.0);
      dl->AddText(ImVec2(mid.x - ts.x * 0.5f, mid.y - ts.y * 0.5f), kText32, label.c_str());
      // The height only fits when the footprint is at least two text lines tall; printing it
      // over a 2 mm sliver would just smear over the id.
      if ((b.y - a.y) >= ts.y * 2.0f) {
        const std::string hLine = "h " + ca::fmtMm(bodies[bi].h, 2);
        const ImVec2 hs = ImGui::CalcTextSize(hLine.c_str());
        dl->AddText(ImVec2(mid.x - hs.x * 0.5f, mid.y + ts.y * 0.5f), kBodyText, hLine.c_str());
      }
      continue;
    }

    if (item.kind == ca::LoadMapPaintKind::Region) {
      dl->AddRectFilled(a, b, IM_COL32(240, 76, 105, 95));
      dl->AddRect(a, b, IM_COL32(250, 130, 145, 220), 0.0f, 0, 1.0f * uiScale());
      continue;
    }
    const std::size_t i = static_cast<std::size_t>(item.sourceIndex);
    const HeatSourceRect& s = sources[i];
    const bool sel = lm.selected.count(item.sourceIndex) > 0;  // .selected (multi-select)
    dl->AddRectFilled(a, b, sel ? kRectFillSel : kRectFill);
    dl->AddRect(a, b, kHot, 0.0f, 0,
                (sel ? 2.0f : 1.0f) * uiScale());  // .selected -> heavier accent stroke

    // Centered label — s.label ?? `src {i+1}`: NULLISH coalescing, so an
    // empty-string label renders BLANK (web behavior; the truthy test is only for
    // duplicate/junction). N7 review MINOR fix.
    const std::string label =
        s.label.has_value() ? *s.label : ("src " + std::to_string(i + 1));
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
    const ImVec2 mid = toScreen(item.x + item.w / 2.0, item.y + item.d / 2.0);
    dl->AddText(ImVec2(mid.x - ts.x * 0.5f, mid.y - ts.y * 0.5f), kText32, label.c_str());

    // resize grip (2×2 mm), fill --accent.
    const ImVec2 g0 = toScreen(item.x + item.w - 1.0, item.y - 1.0);
    const ImVec2 g1 = toScreen(item.x + item.w + 1.0, item.y + 1.0);
    dl->AddRectFilled(g0, g1, kAccent32);
  }
  // Marquee band, painted last like the web svg child: derived from start..cur.
  if (lm.marquee.has_value()) {
    const ca::LoadMapMarquee& mq = *lm.marquee;
    const ImVec2 a = toScreen(std::min(mq.startX, mq.curX), std::min(mq.startY, mq.curY));
    const ImVec2 b = toScreen(std::max(mq.startX, mq.curX), std::max(mq.startY, mq.curY));
    dl->AddRectFilled(a, b, kMarqueeFill);
    dl->AddRect(a, b, kAccent32, 0.0f, 0, 0.6f);  // thin --accent outline
  }
  // advance the ImGui cursor past the canvas (InvisibleButton left it mid-canvas).
  ImGui::SetCursorScreenPos(ImVec2(canvasOrigin.x, canvasOrigin.y + availH + 8.0f * uiScale()));
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextWrapped(
      "%s", "x/y locate each footprint's lower-left (minimum) corner from the plate's "
            "lower-left; drag a source's upper-right grip to resize it.");
  // E13/P2 (D-E13-18) — native-only (no web twin: the web preserves source bodies raw and
  // neither draws nor solves them).
  ImGui::TextWrapped("%s",
                     "3-D bodies paint in the same frame, labelled by id; drag a footprint to "
                     "move it (no resize grip).");
  ImGui::PopStyleColor();

  // ============================================================================
  // Preset row
  // ============================================================================
  const std::vector<cryo::plate::LoadPreset>& presets = cryo::plate::loadPresets();
  beginPlateDraftDomain(ui, PlateDraftDomain::LoadMapPreset);
  {
    const char* preview = "Preset…";
    for (const cryo::plate::LoadPreset& p : presets) {
      if (p.id == lm.presetId) preview = p.name.c_str();
    }
    ImGui::SetNextItemWidth(
        std::max(1.0f, ImGui::GetContentRegionAvail().x - 220.0f * uiScale()));
    if (ImGui::BeginCombo("##lm_preset", preview)) {
      if (ImGui::Selectable("Preset…", lm.presetId.empty())) lm.presetId.clear();
      for (const cryo::plate::LoadPreset& p : presets) {
        const bool selected = (p.id == lm.presetId);
        if (ImGui::Selectable(p.name.c_str(), selected)) {
          lm.presetId = p.id;
          // E8/β (D-E8-6): selecting a preset seeds its default total power (Threadripper →
          // 1400 W); presets without a default leave the field as-is. Mirror of selectPreset().
          if (p.defaultPower.has_value()) lm.presetPower = *p.defaultPower;
        }
        if (ImGui::IsItemHovered() && !p.description.empty())
          ImGui::SetTooltip("%s", p.description.c_str());
      }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    // Preset total power (NumberField.tsx: digits 0, min 1, no upper bound, suffix "W"). Fixed
    // input width so Apply keeps fitting on the row (N7 gate fix — the fill-width default
    // pushed it past the column edge).
    std::optional<double> committed = plateNumberField(
        ui, "##lm_preset_pw", lm.presetPower, 0, 1.0, std::nullopt, "W", false, 110.0f);
    if (committed.has_value()) lm.presetPower = *committed;
    ImGui::SameLine();
    const bool canApply = !lm.presetId.empty();
    ImGui::BeginDisabled(!canApply);
    if (ImGui::Button("Apply")) {
      pendingStructuralAction = StructuralAction{StructuralActionKind::ApplyPreset};
    }
    ImGui::EndDisabled();
  }
  endPlateDraftDomain(ui, PlateDraftDomain::LoadMapPreset);
  if (presets.empty()) textColored(kMuted, "No presets available (plate engine not loaded).");
  if (lm.presetWarn.has_value()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f));
    ImGui::TextWrapped("%s", lm.presetWarn->c_str());
    ImGui::PopStyleColor();
  }

  // ============================================================================
  // E8β meshed-IHS block (D-E8-1/2): one fused-copper slab under the sources, solved in the
  // mesh (spreading-resolved) rather than a lumped R″. The D-E8-2 mode restriction is surfaced
  // HERE (the enable disables + explains) — not just a post-solve warning. Byte-verbatim from
  // LoadMapEditor.tsx (the src-calc IHS block). Mirror of LoadMapEditor.tsx.
  // ============================================================================
  {
    // D-E8γ-3: the slab is supported in EVERY wetted mode (the base-wetting restriction is retired).
    const bool ihsActive = st.plate.ihsBlock.has_value();
    bool enabled = ihsActive;
    if (ImGui::Checkbox("Meshed IHS block", &enabled)) {
      ca::applyIhsBlock(st, enabled
                               ? std::optional<cryo::IhsBlockSpec>(
                                     ca::defaultIhsBlock(sources, plateW, plateD))
                               : std::nullopt);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s",
                        "Enable a fused copper IHS/lid slab under the sources — solved in the "
                        "mesh (spreading-resolved), not a lumped R″.");
    if (st.plate.ihsBlock.has_value()) {
      const cryo::IhsBlockSpec blk = *st.plate.ihsBlock;
      textColored(kMuted, "x min / y min = lower-left (minimum) corner");
      const struct {
        const char* lbl;
        ca::GeomField f;
        double mm;
      } cells[4] = {
          {"x min", ca::GeomField::X, ca::toMm(blk.x)},
          {"y min", ca::GeomField::Y, ca::toMm(blk.y)},
          {"w", ca::GeomField::W, ca::toMm(blk.w)},
          {"d", ca::GeomField::D, ca::toMm(blk.d)},
      };
      for (int c = 0; c < 4; ++c) {
        if (c > 0) sameLineWrap(numberCellWidth(cells[c].lbl, "mm"));
        ImGui::PushID(200 + c);
        textColored(kMuted, cells[c].lbl);
        ImGui::SameLine();
        std::optional<double> v = plateNumberField(ui, "##ihs_geom", cells[c].mm, kExactNumberFieldDigits, 0.0,
                                                   std::nullopt, "mm", false, kLoadMapFieldWidthPx);
        ImGui::PopID();
        if (v.has_value() && st.plate.ihsBlock.has_value())
          ca::applyIhsBlock(
              st, ca::withIhsBlockGeom(*st.plate.ihsBlock, cells[c].f, *v, plateW, plateD));
      }
      if (ImGui::SmallButton("Center IHS"))
        ca::applyIhsBlock(st, ca::centerIhsBlock(*st.plate.ihsBlock, plateW, plateD));
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", "Center the IHS footprint on the plate; x/y remain its min corner");
      sameLineWrap(numberCellWidth("t IHS", "mm"));
      textColored(kMuted, "t IHS");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", "IHS slab thickness (the mesh grows down by ceil(t/dx) layers)");
      ImGui::SameLine();
      std::optional<double> tv =
          plateNumberField(ui, "##ihs_t", st.plate.ihsBlock->thicknessMm, kExactNumberFieldDigits, 0.0, std::nullopt,
                           "mm", false, kLoadMapFieldWidthPx);
      if (tv.has_value())
        ca::applyIhsBlock(st, ca::withIhsBlockThickness(*st.plate.ihsBlock, *tv));
      ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
      ImGui::TextWrapped("%s",
                         "The IHS inherits the plate material (single-material — a different-k "
                         "IHS is out of scope). Sources fully inside the slab use split "
                         "TIM1/TIM2 instead of a lumped R″.");
      ImGui::PopStyleColor();
    }
  }

  // ============================================================================
  // Source list
  // ============================================================================
  beginPlateDraftDomain(ui, PlateDraftDomain::LoadMapSources);
  ImGui::PushID("loadmap-source-generation");
  ImGui::PushID(static_cast<int>(
      plateDraftGeneration(ui, PlateDraftDomain::LoadMapSources)));
  for (std::size_t i = 0; i < sources.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));

    // label input (controlled: value = s.label ?? '', placeholder `src {i+1}`).
    char buf[128];
    const std::string cur = sources[i].label.value_or("");
    std::snprintf(buf, sizeof(buf), "%s", cur.c_str());
    const std::string hint = "src " + std::to_string(i + 1);
    ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - 210.0f * uiScale()));
    if (ImGui::InputTextWithHint("##lm_label", hint.c_str(), buf, sizeof(buf))) {
      const std::string newLabel(buf);
      std::vector<HeatSourceRect> next = sources;
      next[i].label = newLabel;
      // F-6 rename-carry: the transient profile store is LABEL-keyed, so a label edit must
      // carry this source's keyed entry along — otherwise it orphans and the design-file
      // writer loses it on the next save. Fires per keystroke (the entry tracks the text);
      // shared/clobbering renames are refused inside the hook (see its contract).
      bool otherHasOld = false;
      for (std::size_t k = 0; k < sources.size(); ++k) {
        if (k != i && sources[k].label.has_value() && *sources[k].label == cur) {
          otherHasOld = true;
          break;
        }
      }
      renameTransientProfileLabel(st.plate.transientProfiles, cur, newLabel, otherHasOld);
      ca::applyLoadSources(st, next);
      sources = st.plate.load.sources;
    }
    // Row click: plain ⇒ single-select, ctrl ⇒ toggle. Bound to the label
    // field's activation (the row's primary affordance in the ImGui port).
    if (ImGui::IsItemActivated()) {
      if (ctrl)
        ca::toggleSelected(lm.selected, static_cast<int>(i));
      else
        lm.selected = {static_cast<int>(i)};
    }

    // power NumberField (digits 1, min 0, no upper bound, suffix "W"). Fixed input width so
    // dup/× keep fitting on the row (N7 gate fix).
    ImGui::SameLine();
    std::optional<double> pw = plateNumberField(
        ui, "##lm_power", sources[i].power, 1, 0.0, std::nullopt, "W", false, 108.0f);
    if (pw.has_value()) {
      std::vector<HeatSourceRect> next = sources;
      next[i].power = *pw;
      ca::applyLoadSources(st, next);
      sources = st.plate.load.sources;
    }

    // duplicate / remove
    ImGui::SameLine();
    if (ImGui::SmallButton("dup")) {
      pendingStructuralAction = StructuralAction{StructuralActionKind::Duplicate, i};
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("×")) {
      pendingStructuralAction = StructuralAction{StructuralActionKind::Remove, i};
    }

    // Label/power commits replace the local vector snapshot. Reacquire the row by value before
    // using it below; never retain a vector element reference across applyLoadSources.
    textColored(kMuted, "Load face");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110.0f * uiScale());
    const double plateH = st.plate.meshBounds
        ? (*st.plate.meshBounds)[1][2] - (*st.plate.meshBounds)[0][2] : plateD;
    const std::array<double, 3> faceExtent{plateW, plateD, plateH};
    const int currentFace = static_cast<int>(sources[i].face.value_or(cryo::LoadFaceDir::NegZ));
    if (ImGui::BeginCombo("##source_face", cryo::toString(static_cast<cryo::LoadFaceDir>(currentFace)))) {
      for (int face = 0; face < 6; ++face) {
        if (!ImGui::Selectable(cryo::toString(static_cast<cryo::LoadFaceDir>(face)), face == currentFace))
          continue;
        // One clamped edit: x/y are re-read on the new face's axes and held on that face.
        ca::applyLoadSources(st, withSourceFace(sources, i, face, faceExtent));
        sources = st.plate.load.sources;
      }
      ImGui::EndCombo();
    }
    const auto faceAxes = loadFaceInPlaneAxes(static_cast<int>(sources[i].face.value_or(cryo::LoadFaceDir::NegZ)));
    const double faceW = faceExtent[faceAxes[0]], faceD = faceExtent[faceAxes[1]];
    if (sources[i].face && *sources[i].face != cryo::LoadFaceDir::NegZ)
      ImGui::TextWrapped("%s", faceLoadWettingNote());
    const HeatSourceRect rowSnapshot = sources[i];

    // meta line: "{w} × {d} @ ({x}, {y}) — {flux} W/cm²".
    const std::string meta = ca::fmtMm(rowSnapshot.w, 1) + " × " +
                             ca::fmtMm(rowSnapshot.d, 1) + " @ (" +
                             ca::fmtMm(rowSnapshot.x, 1) + ", " +
                             ca::fmtMm(rowSnapshot.y, 1) + ") — " +
                             ca::fmt(ca::fluxWcm2(rowSnapshot), 1) + " W/cm²";
    textColored(kMuted, meta.c_str());

    // Typed x/y and w/d pairs: NumberField digits 1, min 0, suffix "mm", fixed input width —
    // commits retain exact precision within the plate bounds. Regrouped onto two
    // explicit lines (position, then size) instead of one width-wrapped run — "w" riding on the
    // x/y line read as confusing; position and size now always start their own line, and R″/
    // TIM1+TIM2 below still wrap onto the size line via sameLineWrap when they fit.
    const HeatSourceRect gs = rowSnapshot;  // snapshot the mm values before any cell commits
    const struct {
      const char* lbl;
      ca::GeomField field;
      double mm;
    } posCells[2] = {
        {faceAxes[0] == 0 ? "x min" : "y min", ca::GeomField::X, ca::toMm(gs.x)},
        {faceAxes[1] == 1 ? "y min" : "z min", ca::GeomField::Y, ca::toMm(gs.y)},
    };
    for (int c = 0; c < 2; ++c) {
      if (c > 0) sameLineWrap(numberCellWidth(posCells[c].lbl, "mm"));
      ImGui::PushID(c);
      textColored(kMuted, posCells[c].lbl);
      ImGui::SameLine();
      std::optional<double> v = plateNumberField(ui, "##lm_geom", posCells[c].mm, kExactNumberFieldDigits, 0.0,
                                                 std::nullopt, "mm", false, kLoadMapFieldWidthPx);
      ImGui::PopID();
      if (v.has_value()) {
        std::optional<std::vector<HeatSourceRect>> nr = ca::withTypedGeom(
            sources, static_cast<int>(i), posCells[c].field, *v, faceW, faceD);
        if (nr.has_value()) {
          ca::applyLoadSources(st, *nr);
          sources = st.plate.load.sources;
        }
      }
    }
    // "center": one-click x/y so the rect sits centered on the plate footprint — same
    // convention withAddedSource seeds a brand-new source with (loadmap.hpp): x = (plateW −
    // w)/2, y = (plateD − d)/2. Routed through withTypedGeom (not written directly) so it gets
    // the same bounds as a typed edit or a drag, using the source's CURRENT w/d.
    // Lives at the END of the position line (wrap-aware) — its first placement rode the
    // name/power row after "×" via plain SameLine, which never wraps: that row is already
    // width-exhausted in the side panel, so the button rendered PAST the right edge, clipped
    // invisible. sameLineWrap drops it to its own line when the panel is truly narrow.
    sameLineWrap(ImGui::CalcTextSize("center").x + 2.0f * ImGui::GetStyle().FramePadding.x);
    if (ImGui::SmallButton("center")) {
      const double cxMm = ca::toMm((faceW - sources[i].w) / 2.0);
      const double cyMm = ca::toMm((faceD - sources[i].d) / 2.0);
      std::optional<std::vector<HeatSourceRect>> nr = ca::withTypedGeom(
          sources, static_cast<int>(i), ca::GeomField::X, cxMm, faceW, faceD);
      if (nr.has_value()) {
        ca::applyLoadSources(st, *nr);
        sources = st.plate.load.sources;
      }
      nr = ca::withTypedGeom(sources, static_cast<int>(i), ca::GeomField::Y, cyMm, faceW, faceD);
      if (nr.has_value()) {
        ca::applyLoadSources(st, *nr);
        sources = st.plate.load.sources;
      }
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", "Center this source on the plate (no dragging)");

    // No sameLineWrap before "w": omitting SameLine drops to a fresh line unconditionally (the
    // size pair never rides the position line, regardless of available width).
    const struct {
      const char* lbl;
      ca::GeomField field;
      double mm;
    } sizeCells[2] = {
        {"w", ca::GeomField::W, ca::toMm(gs.w)},
        {"d", ca::GeomField::D, ca::toMm(gs.d)},
    };
    for (int c = 0; c < 2; ++c) {
      // E5β: wrap-aware packing — never lets a cell clip past the panel edge (was a plain
      // SameLine: "d" clipped and the R″ cell after it was off-screen at both panel widths).
      if (c > 0) sameLineWrap(numberCellWidth(sizeCells[c].lbl, "mm"));
      ImGui::PushID(2 + c);
      textColored(kMuted, sizeCells[c].lbl);
      ImGui::SameLine();
      std::optional<double> v = plateNumberField(ui, "##lm_geom", sizeCells[c].mm, kExactNumberFieldDigits, 0.0,
                                                 std::nullopt, "mm", false, kLoadMapFieldWidthPx);
      ImGui::PopID();
      if (v.has_value()) {
        std::optional<std::vector<HeatSourceRect>> nr = ca::withTypedGeom(
            sources, static_cast<int>(i), sizeCells[c].field, *v, faceW, faceD);
        if (nr.has_value()) {
          ca::applyLoadSources(st, *nr);
          sources = st.plate.load.sources;
        }
      }
    }

    // E5/α R″ contact cell (web .src-geom 5th cell): display `contactResistance ?? 0`,
    // commit >0 else clear — the refrigerantCharge canonical-absent pattern (0 = direct
    // contact ⇒ absent key ⇒ pre-E5-identical results). Units K·mm²/W (vendor datasheet).
    // E5β: wrap-aware (web parity semantic: the E5α web review moved R″ to a second grid
    // row — wrapping to a new line at current panel widths is the expected visual outcome).
    // E8β (D-E8-3): a source fully INSIDE the active slab relabels R″ to the split TIM1/TIM2
    // pair (the lumped R″ is wrong by construction — the two never mix). An edge-flush source
    // (β review ui MINOR-1: continuously inside but voxel-uncontained at the CURRENT voxel size)
    // keeps the relabel (on-slab intent) plus the hint below. Mirror of LoadMapEditor.tsx.
    const ca::RectSlabClass slabClass =
        ca::classifyRectSlab(sources[i], st.plate.ihsBlock, st.plate.voxelSize);
    const bool onSlab =
        slabClass == ca::RectSlabClass::Inside || slabClass == ca::RectSlabClass::EdgeFlush;
    if (onSlab) {
      sameLineWrap(numberCellWidth("TIM1", "K·mm²/W"));
      textColored(kMuted, "TIM1");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s",
                          "Die→IHS interface R″, charged at die flux (the meshed slab replaces "
                          "the lumped R″)");
      ImGui::SameLine();
      std::optional<double> t1 = plateNumberField(ui, "##lm_tim1", sources[i].tim1R.value_or(0.0),
                                                  2, 0.0, std::nullopt, "K·mm²/W", false,
                                                  kLoadMapFieldWidthPx);
      if (t1.has_value()) {
        std::vector<HeatSourceRect> next = sources;
        next[i].tim1R = *t1 > 0.0 ? std::optional<double>(*t1) : std::nullopt;
        next[i].contactResistance = std::nullopt;  // the two representations never mix on one source
        ca::applyLoadSources(st, next);
        sources = st.plate.load.sources;
      }
      sameLineWrap(numberCellWidth("TIM2", "K·mm²/W"));
      textColored(kMuted, "TIM2");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s",
                          "IHS→plate interface R″, charged post-spread (the meshed slab replaces "
                          "the lumped R″)");
      ImGui::SameLine();
      std::optional<double> t2 = plateNumberField(ui, "##lm_tim2", sources[i].tim2R.value_or(0.0),
                                                  2, 0.0, std::nullopt, "K·mm²/W", false,
                                                  kLoadMapFieldWidthPx);
      if (t2.has_value()) {
        std::vector<HeatSourceRect> next = sources;
        next[i].tim2R = *t2 > 0.0 ? std::optional<double>(*t2) : std::nullopt;
        next[i].contactResistance = std::nullopt;
        ca::applyLoadSources(st, next);
        sources = st.plate.load.sources;
      }
    } else {
      sameLineWrap(numberCellWidth("R″", "K·mm²/W"));
      textColored(kMuted, "R″");
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("0 = direct contact (no IHS/TIM stack)");
      ImGui::SameLine();
      std::optional<double> rv = plateNumberField(
          ui, "##lm_rcontact", sources[i].contactResistance.value_or(0.0), 1, 0.0,
          std::nullopt, "K·mm²/W", false, kLoadMapFieldWidthPx);
      if (rv.has_value()) {
        std::vector<HeatSourceRect> next = sources;
        next[i].contactResistance = *rv > 0.0 ? std::optional<double>(*rv) : std::nullopt;
        ca::applyLoadSources(st, next);
        sources = st.plate.load.sources;
      }
    }
    if (slabClass == ca::RectSlabClass::Partial) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f));
      ImGui::TextWrapped("%s",
                         "This source straddles the IHS slab edge — the solve refuses (a source "
                         "must lie fully inside or fully outside the slab). Move it or resize the "
                         "slab.");
      ImGui::PopStyleColor();
    }
    if (slabClass == ca::RectSlabClass::EdgeFlush) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f));
      ImGui::TextWrapped("%s",
                         "This source is edge-flush with the IHS slab and may refuse at this "
                         "voxel size — nudge it ≥ dx/2 inboard or grow the slab.");
      ImGui::PopStyleColor();
    }

    // E5β stack calculator — stateless convenience (D-E5-2). Mirror of LoadMapEditor.tsx's
    // .src-calc block: TIM1 pick + bond line, optional analytic IHS slab, optional TIM2, the
    // unit-labeled per-layer breakdown, and the Apply-to-R″ write through the canonical-
    // absent-at-0 path. Table + breakdown arithmetic live in cryo::plate contact_materials —
    // never re-derived here. Inputs are UI-local (PlateLabUiState), NOT persisted.
    {
      ContactStackCalcState& calc = ui.stackCalc;
      bool calcOpen = calc.openFor.has_value() && *calc.openFor == static_cast<int>(i);
      if (ImGui::Checkbox("Stack calculator", &calcOpen)) {
        calc.openFor = calcOpen ? std::optional<int>(static_cast<int>(i)) : std::nullopt;
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s",
                          "Compose R″ from a TIM/IHS stack and write the single R″ field "
                          "(stateless convenience — inputs are not saved)");
      if (calcOpen) {
        // E8β (D-E8-3): mode toggle. Meshed ⇒ the IHS layer feeds the mesh slab thickness and the
        // TIMs write this source's split tim1R/tim2R; lumped ⇒ one R″. Mirror of LoadMapEditor.tsx.
        // D-E8γ-3: the wetted-mode restriction is retired — the slab is supported in every mode.
        ImGui::Checkbox("Meshed IHS mode", &calc.meshed);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("%s",
                            "Meshed: the IHS is solved in the mesh (spreading-resolved) and the "
                            "two TIMs write split tim1R/tim2R. Lumped: compose one R″ (arbitrary "
                            "stacks, no slab).");

        textColored(kMuted, "TIM1");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("%s", "TIM between the die and the IHS (or the plate when no IHS)");
        ImGui::SameLine();
        timCombo("##calc_tim1", calc.tim1Id);
        sameLineWrap(numberCellWidth("BLT1", "mm"));
        textColored(kMuted, "BLT1");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Bond-line thickness of TIM1");
        ImGui::SameLine();
        std::optional<double> b1 = plateNumberField(ui, "##calc_blt1", calc.tim1BltMm, 3, 0.0,
                                                    std::nullopt, "mm", false, kLoadMapFieldWidthPx);
        if (b1.has_value()) calc.tim1BltMm = *b1;

        if (calc.meshed) {
          // Meshed: the slab is always present and single-material (plate k); only its thickness
          // is a calculator input (it feeds ihsBlock.thicknessMm on apply).
          textColored(kMuted, "t IHS");
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "IHS slab thickness");
          ImGui::SameLine();
          std::optional<double> ti = plateNumberField(ui, "##calc_ihs_t", calc.ihsThicknessMm,
                                                      kExactNumberFieldDigits, 0.0, std::nullopt, "mm", false, kLoadMapFieldWidthPx);
          if (ti.has_value() && *ti > 0) calc.ihsThicknessMm = *ti;
          ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
          ImGui::TextWrapped("%s",
                             "The meshed IHS is solved in the grid at the plate material k "
                             "(single-material — a different-k IHS is out of scope).");
          ImGui::PopStyleColor();
        } else {
          ImGui::Checkbox("IHS", &calc.ihsOn);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s",
                              "Analytic IHS slab R″ = t/k — a 1-D term; lateral spreading in "
                              "the IHS is not modeled");
          if (calc.ihsOn) {
            textColored(kMuted, "t IHS");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "IHS slab thickness");
            ImGui::SameLine();
            std::optional<double> ti = plateNumberField(ui, "##calc_ihs_t", calc.ihsThicknessMm,
                                                        2, 0.0, std::nullopt, "mm", false, kLoadMapFieldWidthPx);
            if (ti.has_value()) calc.ihsThicknessMm = *ti;
            sameLineWrap(numberCellWidth("k IHS", "W/(m·K)"));
            textColored(kMuted, "k IHS");
            if (ImGui::IsItemHovered())
              ImGui::SetTooltip("%s", "IHS thermal conductivity (390 = copper, the default)");
            ImGui::SameLine();
            std::optional<double> ki = plateNumberField(ui, "##calc_ihs_k", calc.ihsKWmK, 0, 1.0,
                                                        std::nullopt, "W/(m·K)", false, kLoadMapFieldWidthPx);
            if (ki.has_value()) calc.ihsKWmK = *ki;
          }
        }

        ImGui::Checkbox("TIM2", &calc.tim2On);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("%s", "Second interface: IHS to cold plate");
        if (calc.tim2On) {
          textColored(kMuted, "TIM2 pick");
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "TIM between the IHS and the plate");
          ImGui::SameLine();
          timCombo("##calc_tim2", calc.tim2Id);
          sameLineWrap(numberCellWidth("BLT2", "mm"));
          textColored(kMuted, "BLT2");
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Bond-line thickness of TIM2");
          ImGui::SameLine();
          std::optional<double> b2 = plateNumberField(ui, "##calc_blt2", calc.tim2BltMm, 3, 0.0,
                                                      std::nullopt, "mm", false, kLoadMapFieldWidthPx);
          if (b2.has_value()) calc.tim2BltMm = *b2;
        }

        const cryo::plate::ContactStackInputs inputs{
            calc.tim1Id, calc.tim1BltMm, calc.ihsOn,  calc.ihsThicknessMm,
            calc.ihsKWmK, calc.tim2On,  calc.tim2Id, calc.tim2BltMm};
        if (!calc.meshed) {
          const std::optional<cryo::plate::ContactStackBreakdown> bd =
              cryo::plate::contactStackBreakdown(inputs);
          if (bd.has_value()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
            for (const cryo::plate::ContactStackRow& row : bd->rows) {
              // Byte-mirrors the web line: `{label}: {t} mm / {k} W/(m·K) = {r} K·mm²/W`
              // (composed-with-variable, fmt digits pinned 3/2/2 on both sides).
              const std::string line = row.label + ": " + ca::fmt(row.thicknessMm, 3) + " mm / " +
                                       ca::fmt(row.kWmK, 2) + " W/(m·K) = " +
                                       ca::fmt(row.rKmm2W, 2) + " K·mm²/W";
              ImGui::TextWrapped("%s", line.c_str());
            }
            const std::string totalLine =
                "Total R″ = " + ca::fmt(bd->totalKmm2W, 2) + " K·mm²/W";
            ImGui::TextWrapped("%s", totalLine.c_str());
            ImGui::PopStyleColor();
            if (ImGui::Button("Apply to R″")) {
              std::vector<HeatSourceRect> next = sources;
              next[i].contactResistance = bd->totalKmm2W > 0.0
                                              ? std::optional<double>(bd->totalKmm2W)
                                              : std::nullopt;
              ca::applyLoadSources(st, next);
              sources = st.plate.load.sources;
            }
            if (ImGui::IsItemHovered())
              ImGui::SetTooltip(
                  "%s", "Write the composed total into this source's R″ field (0 clears)");
          }
        } else {
          // E8β (D-E8-3) meshed apply: the IHS layer writes the mesh slab thickness (seeding a
          // default footprint over the sources when none exists yet); the TIMs write this source's
          // split tim1R/tim2R (clearing any lumped R″ — the two never mix). Composed breakdown
          // lines ride the composed-with-variable exemption (fmt digits pinned both sides).
          const std::optional<cryo::plate::ContactStackMeshed> md =
              cryo::plate::contactStackMeshed(inputs);
          if (md.has_value()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
            ImGui::TextWrapped("%s",
                               ("TIM1 (die→IHS) = " + ca::fmt(md->tim1R, 2) + " K·mm²/W").c_str());
            ImGui::TextWrapped(
                "%s", ("IHS slab = " + ca::fmt(md->thicknessMm, 2) + " mm (meshed, solved)").c_str());
            ImGui::TextWrapped("%s",
                               ("TIM2 (IHS→plate) = " + ca::fmt(md->tim2R, 2) + " K·mm²/W").c_str());
            ImGui::PopStyleColor();
            // β review ui MINOR-2: the apply is disabled for a source outside/straddling a
            // pre-existing slab (writing engine-ignored splits would look like it worked). The
            // no-slab case stays enabled: it creates a covering slab. D-E8γ-3 dropped the mode gate.
            const bool applyOffSlab =
                st.plate.ihsBlock.has_value() && (slabClass == ca::RectSlabClass::Outside ||
                                                  slabClass == ca::RectSlabClass::Partial);
            ImGui::BeginDisabled(applyOffSlab);
            if (ImGui::Button("Apply to split TIMs")) {
              cryo::IhsBlockSpec nextIhs =
                  st.plate.ihsBlock.has_value()
                      ? *st.plate.ihsBlock
                      : ca::defaultIhsBlock(sources, plateW, plateD);
              nextIhs.thicknessMm = md->thicknessMm;
              st.plate.ihsBlock = nextIhs;
              std::vector<HeatSourceRect> next = sources;
              next[i].tim1R = md->tim1R > 0.0 ? std::optional<double>(md->tim1R) : std::nullopt;
              next[i].tim2R = md->tim2R > 0.0 ? std::optional<double>(md->tim2R) : std::nullopt;
              next[i].contactResistance = std::nullopt;
              ca::applyLoadSources(st, next);
              sources = st.plate.load.sources;
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered())
              ImGui::SetTooltip(
                  "%s",
                  "Seed the mesh slab thickness and write this source's split tim1R/tim2R "
                  "(0 clears)");
            if (applyOffSlab)
              textColored(kMuted, "source outside the IHS footprint");
          }
        }
      }
    }

    // E7γ TEC (Peltier) stage — datasheet maxima @ Th_ref + drive current + module count. Mirror
    // of LoadMapEditor.tsx. The (α,R,K) derivation and the coupled solve live in the engine.
    {
      bool tecOn = sources[i].tec.has_value();
      if (ImGui::Checkbox("TEC stage", &tecOn)) {
        std::vector<HeatSourceRect> next = sources;
        next[i].tec = tecOn ? std::optional<cryo::TecStageSpec>(
                                  next[i].tec.value_or(defaultTecStageSpec()))
                            : std::nullopt;
        ca::applyLoadSources(st, next);
        sources = st.plate.load.sources;
      }
      // ui NOTE 6: the per-field datasheet tooltips, byte-verbatim from LoadMapEditor.tsx (title=).
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", "Insert a thermoelectric cooler stage between the die and the plate");
      if (sources[i].tec.has_value()) {
        const cryo::TecStageSpec ts = *sources[i].tec;
        // Each committed field patches the tec sub-object; modules ≤ 1 clears (canonical-absent).
        auto commitTec = [&](const cryo::TecStageSpec& t) {
          std::vector<HeatSourceRect> next = sources;
          cryo::TecStageSpec u = t;
          if (u.modules.has_value() && !(*u.modules > 1)) u.modules.reset();
          next[i].tec = u;
          ca::applyLoadSources(st, next);
          sources = st.plate.load.sources;
        };
        struct TecField {
          const char* lbl;
          double value;
          int digits;
          double min;
          const char* suffix;
          int which;  // 0=qMax 1=dtMax 2=iMax 3=vMax 4=thRef 5=current 6=modules
          const char* tip;  // ui NOTE 6: per-field datasheet tooltip, byte-verbatim from the web
        };
        const TecField fields[] = {
            {"Qmax", ts.qMax, 1, 0.0, "W", 0, "Datasheet max cooling Qmax @ ΔT=0, per module"},
            {"ΔTmax", ts.dtMax, 1, 0.0, "K", 1, "Datasheet max lift ΔTmax @ Qc=0, per module"},
            {"Imax", ts.iMax, 2, 0.0, "A", 2, "Datasheet max drive current Imax"},
            {"Vmax", ts.vMax, 2, 0.0, "V", 3, "Datasheet max voltage Vmax, per module"},
            {"Th_ref", ts.thRef, 1, 1.0, "K", 4, "Hot-side reference temperature the maxima are quoted at"},
            {"I drive", ts.current, 2, 0.0, "A", 5, "User-set drive current — the independent knob"},
            {"modules", ts.modules.value_or(1), 0, 1.0, nullptr, 6, "Series/parallel module count (blank = 1)"},
        };
        for (int f = 0; f < 7; ++f) {
          // E5β: wrap-aware packing (was a fixed 4-per-row grid, ≈ 500+ px — clipped at both
          // 400·us and 340·us panel widths; the web's 4-column CSS grid was never a pixel
          // contract, per the recorded E5α deviation).
          if (f > 0) sameLineWrap(numberCellWidth(fields[f].lbl, fields[f].suffix));
          ImGui::PushID(100 + f);
          textColored(kMuted, fields[f].lbl);
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", fields[f].tip);
          ImGui::SameLine();
          std::optional<double> v = plateNumberField(ui, "##lm_tec", fields[f].value,
                                                      fields[f].digits, fields[f].min,
                                                      std::nullopt, fields[f].suffix, false, kLoadMapFieldWidthPx);
          ImGui::PopID();
          if (v.has_value()) {
            cryo::TecStageSpec t = ts;
            switch (fields[f].which) {
              case 0: t.qMax = *v; break;
              case 1: t.dtMax = *v; break;
              case 2: t.iMax = *v; break;
              case 3: t.vMax = *v; break;
              case 4: t.thRef = *v; break;
              case 5: t.current = *v; break;
              case 6: t.modules = *v; break;
            }
            commitTec(t);
          }
        }
      }
    }
    ImGui::PopID();
  }
  ImGui::PopID();
  ImGui::PopID();
  endPlateDraftDomain(ui, PlateDraftDomain::LoadMapSources);
  if (sources.empty()) textColored(kMuted, "No heat sources — add one below.");

  // ============================================================================
  // Footer
  // ============================================================================
  if (ImGui::Button("+ Add source")) {
    pendingStructuralAction = StructuralAction{StructuralActionKind::Add};
  }
  ImGui::SameLine();
  const std::string totalStr = "Total: " + ca::fmtQ(ca::totalPower(sources));
  textColored(kText, totalStr.c_str());

  // ============================================================================
  // E13/P2 (D-E13-18) 3-D source bodies. Its OWN draft domain: a body list edit must not
  // unmount the rect rows' NumberField drafts (and vice versa).
  // ============================================================================
  ImGui::Dummy(ImVec2(0.0f, 6.0f * uiScale()));
  textColored(kMuted, "3-D source bodies");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s",
                      "Dies as solids hung from the plate underside (E13): a footprint like a "
                      "source, a height h downward, uniform volumetric power, an optional "
                      "material and a contact interface. Native-only — the web engine preserves "
                      "them but does not solve them.");
  // Pre-solve advisory for the whole section: the composition refusal. The controls below stay
  // ENABLED (the disable-with-reason class is retired) — this says what the solve will do.
  if (const std::optional<std::string> modeNote = sourceBodyModeNote(st.plate)) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f));
    ImGui::TextWrapped("%s", modeNote->c_str());
    ImGui::PopStyleColor();
  }

  beginPlateDraftDomain(ui, PlateDraftDomain::LoadMapBodies);
  ImGui::PushID("loadmap-body-generation");
  ImGui::PushID(static_cast<int>(plateDraftGeneration(ui, PlateDraftDomain::LoadMapBodies)));
  // The TIM picks are UI-local and positional: keep them in step with the list every frame.
  if (lm.bodyTimPick.size() != bodies.size())
    lm.bodyTimPick.resize(bodies.size(), std::string(kBodyTimDefaultId));
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));

    // ---- id + power + dup/× ----
    char idBuf[128];
    const std::string curId = bodies[i].id;
    std::snprintf(idBuf, sizeof(idBuf), "%s", curId.c_str());
    const std::string idHint = "die " + std::to_string(i + 1);
    ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - 210.0f * uiScale()));
    if (ImGui::InputTextWithHint("##body_id", idHint.c_str(), idBuf, sizeof(idBuf))) {
      // F-6 rename-carry: `interfaces[]` binds by body id, so the interface has to ride along —
      // renameSourceBody refuses the carry when a sibling still owns the old id.
      ca::BodyListEdit edit =
          ca::renameSourceBody(bodies, st.plate.interfaces, i, std::string(idBuf));
      ca::applySourceBodies(st, std::move(edit.bodies));
      ca::applyInterfaces(st, std::move(edit.interfaces));
      st.carryGeometryBindingReview(curId, st.plate.sourceBodies[i].id);
      bodies = st.plate.sourceBodies;
    }
    // Leaving the field empty is not a state the store may hold (design_file.cpp drops the WHOLE
    // block on one empty id), so the blur normalizes it to the next free "die N".
    if (ImGui::IsItemDeactivatedAfterEdit() && bodies[i].id.empty()) {
      ca::applySourceBodies(st, bodies);
      bodies = st.plate.sourceBodies;
    }
    ImGui::SameLine();
    std::optional<double> bodyPower = plateNumberField(ui, "##body_power", bodies[i].power, 1,
                                                       0.0, std::nullopt, "W", false, 108.0f);
    if (bodyPower.has_value()) {
      std::vector<cryo::SourceBodySpec> next = bodies;
      next[i].power = *bodyPower;
      ca::applySourceBodies(st, std::move(next));
      bodies = st.plate.sourceBodies;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("dup"))
      pendingBodyAction = BodyStructuralAction{BodyActionKind::Duplicate, i};
    ImGui::SameLine();
    if (ImGui::SmallButton("×")) pendingBodyAction = BodyStructuralAction{BodyActionKind::Remove, i};

    // Never retain a vector element reference across an apply; snapshot the row by value.
    const cryo::SourceBodySpec bodySnapshot = bodies[i];

    // ---- meta line: "{w} × {d} × {h} @ ({x}, {y}) — {flux} W/cm²" ----
    const std::string meta = ca::fmtMm(bodySnapshot.w, 1) + " × " + ca::fmtMm(bodySnapshot.d, 1) +
                             " × " + ca::fmtMm(bodySnapshot.h, 1) + " @ (" +
                             ca::fmtMm(bodySnapshot.x, 1) + ", " + ca::fmtMm(bodySnapshot.y, 1) +
                             ") — " +
                             ca::fmt(ca::fluxWcm2(bodySnapshot.power, bodySnapshot.w,
                                                  bodySnapshot.d),
                                     1) +
                             " W/cm²";
    textColored(kMuted, meta.c_str());

    textColored(kMuted, "Geometry");
    // The closed preview is the not-placed state's on-screen signal and ImGui clips a combo's text
    // with no ellipsis, so the width follows the label (never under 190 px) and the cell wraps
    // below "Geometry" when the column cannot hold both.
    const std::string geometryLabel = sourceBodyGeometryLabel(st.plate, i);
    const float geometryComboW =
        plateComboWidth(190.0f * uiScale(), ImGui::CalcTextSize(geometryLabel.c_str()).x,
                        ImGui::GetStyle().FramePadding.x, ImGui::GetFrameHeight());
    sameLineWrap(geometryComboW);
    ImGui::SetNextItemWidth(geometryComboW);
    if (ImGui::BeginCombo("##body_component", geometryLabel.c_str())) {
      if (ImGui::Selectable("Analytic box", !bodies[i].component)) {
        ca::tagSourceBodyComponent(st, i, std::nullopt);
        bodies = st.plate.sourceBodies;
      }
      for (std::size_t component = 0; component < st.plate.bodies.size(); ++component) {
        const std::string label = sourceBodyComponentChoice(st.plate, i, component);
        const bool picked =
            ImGui::Selectable(label.c_str(), bodies[i].component == static_cast<int>(component));
        // A hidden component's entry says that choosing it shows it again.
        if (const std::optional<std::string> choiceNote =
                sourceBodyComponentChoiceNote(st.plate, component);
            choiceNote && ImGui::IsItemHovered())
          plate_panel_detail::wrappedTooltip(*choiceNote);
        if (!picked) continue;
        ca::tagSourceBodyComponent(st, i, static_cast<int>(component));
        bodies = st.plate.sourceBodies;
      }
      ImGui::EndCombo();
    }
    // The bounds line holds only for a component that resolves; otherwise the dimensions are
    // stale and the per-row advisory below says why the body will not be placed.
    if (bodies[i].component && !sourceBodyComponentNote(st.plate, i))
      ImGui::TextWrapped("%s", sourceBodyComponentBoundsNote());

    // ---- position cells + center ----
    if (!bodies[i].component) {
    const struct {
      const char* lbl;
      ca::BodyGeomField field;
      double mm;
    } bodyPos[2] = {
        {"x min", ca::BodyGeomField::X, ca::toMm(bodySnapshot.x)},
        {"y min", ca::BodyGeomField::Y, ca::toMm(bodySnapshot.y)},
    };
    for (int c = 0; c < 2; ++c) {
      if (c > 0) sameLineWrap(numberCellWidth(bodyPos[c].lbl, "mm"));
      ImGui::PushID(c);
      textColored(kMuted, bodyPos[c].lbl);
      ImGui::SameLine();
      std::optional<double> v = plateNumberField(ui, "##body_geom", bodyPos[c].mm, kExactNumberFieldDigits, 0.0,
                                                 std::nullopt, "mm", false, kLoadMapFieldWidthPx);
      ImGui::PopID();
      if (v.has_value() && i < bodies.size()) {
        std::vector<cryo::SourceBodySpec> next = bodies;
        next[i] = ca::withBodyGeom(next[i], bodyPos[c].field, *v, plateW, plateD);
        ca::applySourceBodies(st, std::move(next));
        bodies = st.plate.sourceBodies;
      }
    }
    sameLineWrap(ImGui::CalcTextSize("center").x + 2.0f * ImGui::GetStyle().FramePadding.x);
    if (ImGui::SmallButton("center")) {
      std::vector<cryo::SourceBodySpec> next = bodies;
      next[i] = ca::centerSourceBody(next[i], plateW, plateD);
      ca::applySourceBodies(st, std::move(next));
      bodies = st.plate.sourceBodies;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Center this body on the plate.");

    // ---- size cells on their own line (w, d, h) ----
    const struct {
      const char* lbl;
      ca::BodyGeomField field;
      double mm;
      int digits;
      double min;
      const char* tip;
    } bodySize[3] = {
        {"w", ca::BodyGeomField::W, ca::toMm(bodySnapshot.w), kExactNumberFieldDigits, 0.0, nullptr},
        {"d", ca::BodyGeomField::D, ca::toMm(bodySnapshot.d), kExactNumberFieldDigits, 0.0, nullptr},
        {"h", ca::BodyGeomField::H, ca::toMm(bodySnapshot.h), kExactNumberFieldDigits, 0.0,
         "Body height below the plate underside (the mating plane). Under 2 voxel layers the "
         "engine warns SOURCE_BODY_TOO_THIN."},
    };
    for (int c = 0; c < 3; ++c) {
      if (c > 0) sameLineWrap(numberCellWidth(bodySize[c].lbl, "mm"));
      ImGui::PushID(10 + c);
      textColored(kMuted, bodySize[c].lbl);
      if (bodySize[c].tip != nullptr && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", bodySize[c].tip);
      ImGui::SameLine();
      std::optional<double> v =
          plateNumberField(ui, "##body_geom", bodySize[c].mm, bodySize[c].digits, bodySize[c].min,
                           std::nullopt, "mm", false, kLoadMapFieldWidthPx);
      ImGui::PopID();
      if (v.has_value() && i < bodies.size()) {
        std::vector<cryo::SourceBodySpec> next = bodies;
        next[i] = ca::withBodyGeom(next[i], bodySize[c].field, *v, plateW, plateD);
        ca::applySourceBodies(st, std::move(next));
        bodies = st.plate.sourceBodies;
      }
    }

    }
    // ---- material ----
    {
      const ca::BodyMaterialKind kind = ca::bodyMaterialKind(bodies[i].material);
      const double currentK = bodies[i].material.has_value() ? bodies[i].material->k : 0.0;
      textColored(kMuted, "Material");
      ImGui::SameLine();
      ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - 120.0f * uiScale()));
      if (ImGui::BeginCombo("##body_mat", ca::bodyMaterialLabel(kind))) {
        for (const ca::BodyMaterialKind option :
             {ca::BodyMaterialKind::Inherit, ca::BodyMaterialKind::Copper,
              ca::BodyMaterialKind::Aluminum, ca::BodyMaterialKind::Silicon,
              ca::BodyMaterialKind::Custom}) {
          if (!ImGui::Selectable(ca::bodyMaterialLabel(option), option == kind)) continue;
          // Custom seeds from whatever k the row already carries (the plate-material idiom).
          const double seedK = currentK > 0 ? currentK : 150.0;
          ca::applySourceBodies(
              st, ca::withBodyMaterial(bodies, i, ca::bodyMaterialForKind(option, seedK)));
          bodies = st.plate.sourceBodies;
        }
        ImGui::EndCombo();
      }
      if (ca::bodyMaterialKind(bodies[i].material) == ca::BodyMaterialKind::Custom) {
        sameLineWrap(numberCellWidth("k", "W/(m·K)"));
        textColored(kMuted, "k");
        ImGui::SameLine();
        std::optional<double> kv =
            plateNumberField(ui, "##body_k", bodies[i].material->k, kExactNumberFieldDigits, 0.0, std::nullopt, "W/(m·K)",
                             false, kLoadMapFieldWidthPx);
        if (kv.has_value() && *kv > 0) {
          ca::applySourceBodies(st, ca::withBodyMaterial(bodies, i,
                                                         ca::bodyMaterialForKind(
                                                             ca::BodyMaterialKind::Custom, *kv)));
          bodies = st.plate.sourceBodies;
        }
      }
    }

    // ---- contact interface (R″ + an optional TIM layer) ----
    {
      const std::string bodyId = bodies[i].id;
      ca::BodyInterfaceView itf = ca::bodyInterfaceView(st.plate.interfaces, bodyId);
      const auto commitInterface = [&](double resistance,
                                       std::optional<std::pair<double, double>> tim) {
        ca::applyInterfaces(st,
                            ca::withBodyInterface(st.plate.interfaces, bodyId, resistance, tim));
        itf = ca::bodyInterfaceView(st.plate.interfaces, bodyId);
      };
      const auto currentTim = [&]() -> std::optional<std::pair<double, double>> {
        if (!itf.tim) return std::nullopt;
        return std::make_pair(itf.timThicknessMm, itf.timK);
      };

      textColored(kMuted, "R″");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", "Body→plate contact R″; 0 with no TIM layer = a perfect bond "
                                "(the interface is then not written at all)");
      ImGui::SameLine();
      std::optional<double> rv =
          plateNumberField(ui, "##body_r", itf.resistance, 1, 0.0, std::nullopt, "K·mm²/W", false,
                           kLoadMapFieldWidthPx);
      if (rv.has_value()) commitInterface(*rv, currentTim());

      sameLineWrap(ImGui::CalcTextSize("TIM layer").x + ImGui::GetFrameHeight() +
                   ImGui::GetStyle().ItemInnerSpacing.x);
      bool timOn = itf.tim;
      if (ImGui::Checkbox("TIM layer", &timOn)) {
        // Seed BOTH fields together — a half-set layer is silently ignored by the engine
        // (SOURCE_BODY_TIM_IGNORED), so the GUI must never be able to author one.
        if (timOn)
          commitInterface(itf.resistance,
                          std::make_pair(kBodyTimSeedThicknessMm, bodyTimK(lm.bodyTimPick[i])));
        else
          commitInterface(itf.resistance, std::nullopt);
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s",
                          "Add a TIM bond line: R″_eff = R″ + t/k·1e3, the same composition the "
                          "contact-stack calculator uses.");
      if (itf.tim) {
        timCombo("##body_tim", lm.bodyTimPick[i]);
        if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemEdited())
          commitInterface(itf.resistance,
                          std::make_pair(itf.timThicknessMm, bodyTimK(lm.bodyTimPick[i])));
        sameLineWrap(numberCellWidth("t TIM", "mm"));
        textColored(kMuted, "t TIM");
        ImGui::SameLine();
        std::optional<double> tv = plateNumberField(ui, "##body_tim_t", itf.timThicknessMm, kExactNumberFieldDigits,
                                                    0.0, std::nullopt, "mm", false,
                                                    kLoadMapFieldWidthPx);
        if (tv.has_value() && *tv > 0) commitInterface(itf.resistance, std::make_pair(*tv, itf.timK));
        sameLineWrap(numberCellWidth("k TIM", "W/(m·K)"));
        textColored(kMuted, "k TIM");
        ImGui::SameLine();
        std::optional<double> kv = plateNumberField(ui, "##body_tim_k", itf.timK, kExactNumberFieldDigits, 0.0,
                                                    std::nullopt, "W/(m·K)", false,
                                                    kLoadMapFieldWidthPx);
        if (kv.has_value() && *kv > 0)
          commitInterface(itf.resistance, std::make_pair(itf.timThicknessMm, *kv));
        const std::string eff = "R″ effective = " + ca::fmt(itf.effective, 2) + " K·mm²/W";
        textColored(kMuted, eff.c_str());
      }

      // ---- per-row advisories ----
      const auto amber = [](const std::string& s) {
        ImGui::PushStyleColor(ImGuiCol_Text,
                              ImVec4(0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f));
        ImGui::TextWrapped("%s", s.c_str());
        ImGui::PopStyleColor();
      };
      if (i < bodies.size()) {
        if (const std::optional<std::string> n = sourceBodyRectOverlapNote(bodies[i], sources))
          amber(*n);
        if (const std::optional<std::string> n = sourceBodyOverlapNote(bodies, i)) amber(*n);
        if (const std::optional<std::string> n =
                sourceBodyThinNote(bodies[i], st.plate.voxelSize))
          amber(*n);
        if (const std::optional<std::string> n = sourceBodyDuplicateIdNote(bodies, i)) amber(*n);
        if (const std::optional<std::string> n = sourceBodyComponentNote(st.plate, i)) amber(*n);
      }
      if (const std::optional<std::string> n = sourceBodyTimHalfNote(itf)) amber(*n);
    }

    // Regions own watts inside the body. All typed lengths are body-local; z is depth below
    // the body's top datum. Structural edits are applied after the row's drafts commit.
    textColored(kMuted, "Heat regions (body-local mm)");
    std::optional<std::size_t> removeRegion, duplicateRegion;
    for (std::size_t ri = 0; ri < bodies[i].regions.size(); ++ri) {
      ImGui::PushID(static_cast<int>(ri + 1000));
      auto regions = bodies[i].regions;
      char regionId[128];
      std::snprintf(regionId, sizeof(regionId), "%s", regions[ri].id.c_str());
      ImGui::SetNextItemWidth(120.0f * uiScale());
      if (ImGui::InputText("##region_id", regionId, sizeof(regionId))) {
        regions[ri].id = regionId;
        ca::applyHeatRegions(st, i, regions);
        bodies = st.plate.sourceBodies;
      }
      // Measured cells, never literals (Gate-β NOTE-1): the watts cell is its field plus the 6-px
      // suffix gap and "W" (no label item), and each SmallButton gets its own wrap check so
      // "remove" can never clip past the 340·us column edge.
      constexpr float kRegionWattsFieldPx = 80.0f;
      const float us = uiScale();
      sameLineWrap(plateRowCellWidth(0.0f, 0.0f, kRegionWattsFieldPx * us, 6.0f * us,
                                     ImGui::CalcTextSize("W").x));
      const auto watts = plateNumberField(ui, "##region_power", bodies[i].regions[ri].power,
          1, 0.0, std::nullopt, "W", false, kRegionWattsFieldPx);
      if (watts) {
        regions = bodies[i].regions; regions[ri].power = *watts;
        ca::applyHeatRegions(st, i, std::move(regions)); bodies = st.plate.sourceBodies;
      }
      const float buttonPadX = ImGui::GetStyle().FramePadding.x;
      sameLineWrap(plateSmallButtonWidth(ImGui::CalcTextSize("dup").x, buttonPadX));
      if (ImGui::SmallButton("dup")) duplicateRegion = ri;
      sameLineWrap(plateSmallButtonWidth(ImGui::CalcTextSize("remove").x, buttonPadX));
      if (ImGui::SmallButton("remove")) removeRegion = ri;
      const int regionFace = nearestRegionFace(bodies[i].regions[ri], bodies[i]);
      ImGui::SetNextItemWidth(100.0f * uiScale());
      if (ImGui::BeginCombo("Project to face", cryo::toString(static_cast<cryo::LoadFaceDir>(regionFace)))) {
        for (int dir = 0; dir < 6; ++dir) {
          if (!ImGui::Selectable(cryo::toString(static_cast<cryo::LoadFaceDir>(dir)), dir == regionFace)) continue;
          regions = bodies[i].regions;
          regions[ri] = withRegionFace(regions[ri], regionFace, dir, bodies[i]);
          ca::applyHeatRegions(st, i, std::move(regions)); bodies = st.plate.sourceBodies;
        }
        ImGui::EndCombo();
      }
      const auto r = bodies[i].regions[ri];
      const double values[]{r.x, r.y, r.z, r.w, r.d, r.h};
      const char* labels[]{"x", "y", "depth", "w", "d", "h"};
      for (int f = 0; f < 6; ++f) {
        if (f > 0) sameLineWrap(numberCellWidth(labels[f], "mm"));
        ImGui::PushID(f);
        textColored(kMuted, labels[f]); ImGui::SameLine();
        const auto value = plateNumberField(ui, "##region_geom", values[f] * 1000, kExactNumberFieldDigits,
            0.0, std::nullopt, "mm", false, kLoadMapFieldWidthPx);
        if (value) {
          regions = bodies[i].regions;
          regions[ri] = withRegionGeom(regions[ri], static_cast<RegionGeomField>(f), *value, bodies[i]);
          ca::applyHeatRegions(st, i, std::move(regions)); bodies = st.plate.sourceBodies;
        }
        ImGui::PopID();
      }
      ImGui::PopID();
    }
    if (removeRegion || duplicateRegion) {
      auto regions = bodies[i].regions;
      if (removeRegion) regions.erase(regions.begin() + static_cast<std::ptrdiff_t>(*removeRegion));
      else regions = withDuplicatedRegion(std::move(regions), *duplicateRegion, bodies[i]);
      ca::applyHeatRegions(st, i, std::move(regions)); bodies = st.plate.sourceBodies;
      invalidatePlateDraftDomain(ui, PlateDraftDomain::LoadMapBodies);
    }
    if (ImGui::SmallButton("+ Add region")) {
      auto regions = bodies[i].regions;
      cryo::HeatRegionSpec r;
      r.w = std::min(0.005, bodies[i].w); r.d = std::min(0.005, bodies[i].d);
      r.h = std::min(st.plate.voxelSize, bodies[i].h);
      double used = 0; for (const auto& existing : regions) used += existing.power;
      r.power = std::max(0.0, bodies[i].power - used);
      regions.push_back(r);
      ca::applyHeatRegions(st, i, std::move(regions)); bodies = st.plate.sourceBodies;
      invalidatePlateDraftDomain(ui, PlateDraftDomain::LoadMapBodies);
    }
    // A tagged component's outline (from the viewport's engine-built preview, this revision
    // only) tells a region inside its bbox but outside its cells; absent, bbox-only.
    const std::vector<std::int64_t>* regionCells =
        ui.previewRegionCells && i < ui.previewRegionCells->size()
            ? &(*ui.previewRegionCells)[i] : nullptr;
    const std::string regionNote = regionAdvisory(bodies[i], st.plate.voxelSize, regionCells);
    if (!regionNote.empty()) ImGui::TextWrapped("%s", regionNote.c_str());
    ImGui::PopID();
  }
  ImGui::PopID();
  ImGui::PopID();
  endPlateDraftDomain(ui, PlateDraftDomain::LoadMapBodies);
  if (bodies.empty())
    textColored(kMuted, "No 3-D source bodies — add one below to model dies as solids.");

  if (ImGui::Button("+ Add body")) pendingBodyAction = BodyStructuralAction{BodyActionKind::Add};
  ImGui::SameLine();
  double bodyTotal = 0;
  for (const cryo::SourceBodySpec& b : bodies) bodyTotal += b.power;
  const std::string bodyFooter = "Bodies: " + ca::fmtQ(bodyTotal) + " · plate total " +
                                 ca::fmtQ(ca::totalPlatePower(sources, bodies));
  textColored(kMuted, bodyFooter.c_str());

  // DOM order is blur/commit, then click. All old rows have now been submitted, so structural
  // operations consume the latest committed sources and win last. A new generation prevents
  // ImGui's positional row ids (including its internal InputText state) from rebinding to a
  // different source on the next frame.
  bool structureChanged = false;
  std::optional<LoadMapStructuralIntent> structuralIntent;
  if (pendingStructuralAction.has_value()) {
    switch (pendingStructuralAction->kind) {
      case StructuralActionKind::ApplyPreset: {
        std::optional<ca::PresetApplication> res =
            ca::applyPreset(lm.presetId, lm.presetPower, plateW, plateD);
        if (res.has_value()) {
          lm.presetWarn = res->warn;
          // E8/β (D-E8-6): seed the meshed slab UNCONDITIONALLY (mirror of LoadMapEditor.tsx) — a
          // slab-bearing preset sets it, a lumped preset clears any prior slab (α-remediated rule).
          st.plate.ihsBlock = res->ihsBlock;
          structuralIntent = LoadMapStructuralIntent{
              LoadMapStructuralKind::Replace, 0, std::move(res->sources)};
        }
        break;
      }
      case StructuralActionKind::Duplicate: {
        structuralIntent = LoadMapStructuralIntent{
            LoadMapStructuralKind::Duplicate, pendingStructuralAction->index, {}};
        break;
      }
      case StructuralActionKind::Remove: {
        structuralIntent = LoadMapStructuralIntent{
            LoadMapStructuralKind::Remove, pendingStructuralAction->index, {}};
        break;
      }
      case StructuralActionKind::Add: {
        structuralIntent =
            LoadMapStructuralIntent{LoadMapStructuralKind::Add, 0, {}};
        break;
      }
    }
  }
  if (structuralIntent.has_value()) {
    LoadMapStructuralResult transition = applyLoadMapStructuralIntent(
        sources, lm.selected, *structuralIntent, plateW, plateD);
    if (transition.applied) {
      ca::applyLoadSources(st, transition.sources);
      lm.selected = std::move(transition.selected);
      structureChanged = true;
    }
  }
  if (structureChanged) {
    invalidatePlateDraftDomain(ui, PlateDraftDomain::LoadMapSources);
    ui.stackCalc.openFor.reset();  // E5β: structural change closes the stack calculator (web parity)
  }

  // E13/P2 (D-E13-18): the body list's own structural apply, in its own domain. Add/Duplicate
  // reach the store through applySourceBodies (which normalizes the ids); Remove also rewrites
  // `interfaces`, since a removed body's row can never bind again.
  if (pendingBodyAction.has_value()) {
    const std::vector<cryo::SourceBodySpec> current = st.plate.sourceBodies;
    bool bodiesChanged = false;
    switch (pendingBodyAction->kind) {
      case BodyActionKind::Add: {
        std::vector<cryo::SourceBodySpec> next = current;
        next.push_back(ca::defaultSourceBody(current, plateW, plateD));
        ca::applySourceBodies(st, std::move(next));
        bodiesChanged = true;
        break;
      }
      case BodyActionKind::Duplicate: {
        if (pendingBodyAction->index < current.size()) {
          ca::applySourceBodies(
              st, ca::withDuplicatedBody(current, pendingBodyAction->index, plateW, plateD));
          st.carryGeometryBindingReview(current[pendingBodyAction->index].id,
                                         st.plate.sourceBodies.back().id);
          bodiesChanged = true;
        }
        break;
      }
      case BodyActionKind::Remove: {
        if (pendingBodyAction->index < current.size()) {
          ca::BodyListEdit edit =
              ca::withRemovedBody(current, st.plate.interfaces, pendingBodyAction->index);
          ca::applySourceBodies(st, std::move(edit.bodies));
          ca::applyInterfaces(st, std::move(edit.interfaces));
          bodiesChanged = true;
        }
        break;
      }
    }
    if (bodiesChanged) {
      // A new generation keeps ImGui's positional row ids (and their InputText buffers) from
      // rebinding to a different body next frame — the rect list's rule, applied per domain.
      invalidatePlateDraftDomain(ui, PlateDraftDomain::LoadMapBodies);
      lm.bodyTimPick.assign(st.plate.sourceBodies.size(), std::string(kBodyTimDefaultId));
    }
  }
}

}  // namespace cryostudio::ui
