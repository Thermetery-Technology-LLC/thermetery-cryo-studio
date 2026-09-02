// ============================================================================================
// cryo/app/loadmap.hpp — load-map editor: pure layout + interaction state machine.
//
// [F]-OWNED CONTRACT (E3/N7.0). 1:1 behavioral port of
// src/ui/platelab/loadMapModel.ts — the NON-RENDERING half of LoadMapEditor.tsx, split per
// D-E3-1 (the N6 canvas precedent): everything here is
// ctest-able without a window; apps/cryostudio/ui/platelab/loadmap_editor.cpp paints it with
// ImDrawList and feeds pointer events in.
//
// COORDINATES. The web editor works in SVG millimeters: viewBox = (-3, -3, Wmm+6, Dmm+6)
// where Wmm/Dmm = plate footprint (mesh bbox extents; 60×60 mm DEFAULT when no mesh —
// loadMapModel.plateFootprint). SVG y runs DOWN while plate y runs UP: a source rect (plate-local
// x,y,w,d meters) renders at sx=toMm(x), sy=Dmm−toMm(y+d), sw=max(0.1,toMm(w)),
// sd=max(0.1,toMm(d)); the resize grip is a 2×2 mm square at (sx+sw−1, sy−1) — the source's
// plate-local (x+w, y+d) corner = SVG top-right. All interaction math below stays in these
// SVG-mm coordinates; the painter maps px↔mm via LoadMapLayout and never does editor math.
//
// STORE RULE (the web PlateSlice.applyLoadSources binding): EVERY sources mutation replaces
// plate.load.sources, including plateInputRevision invalidation, AND when a coldplate
// node with linkedToPlateLab==true exists
// (FIRST match in node order), updateNodeData(linked.id, {Q: totalPower(next)}). Note the web
// consequence, preserved verbatim: updateNodeData marks the cycle stale even when the total
// (hence Q) is unchanged — dragging a source on a linked plate re-flags a fresh solve.
// UX batch (E4/P1.4): multi-select (ctrl toggle, marquee, rigid group drag with the
// anchor-snapped delta), typed x/y/w/d commits, remove-reindex — same web file, verbatim.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/types.hpp"

namespace cryo::app {

// --------------------------------------------------------------------------------------------
// Layout: fit the SVG-mm viewBox into a pixel rect (preserveAspectRatio="xMidYMid meet")
// --------------------------------------------------------------------------------------------

/// Pixel mapping of the mm viewBox into an available px box: uniform scale
/// s = min(availW/(Wmm+6), availH/(Dmm+6)), centered both axes (xMidYMid meet).
/// px = origin + (mm − viewMin)·pxPerMm on each axis (same y direction — the y flip already
/// happened in the mm coordinates above).
struct LoadMapLayout {
  double originX{0};   ///< px of viewBox min-x (= mm −3)
  double originY{0};   ///< px of viewBox min-y (= mm −3)
  double pxPerMm{1};
};
LoadMapLayout layoutLoadMap(double availWpx, double availHpx, double Wmm, double Dmm);

/// Plate footprint in meters from the (optional) mesh bounds — bbox x/y extents, or the
/// 0.06×0.06 default when absent (loadMapModel.plateFootprint).
struct PlateFootprint {
  double W{0.06};
  double D{0.06};
};
PlateFootprint plateFootprint(
    const std::optional<std::array<std::array<double, 3>, 2>>& meshBounds);

/// Pure paint plan for the top-down editor. Entries are already in SVG millimetres, including
/// the plate-y -> SVG-y flip. Order is the layering contract: plate first, then the translucent
/// IHS footprint, then sources in source-index order. The ImGui adapter consumes this sequence
/// directly so a source always remains legible above its IHS.
enum class LoadMapPaintKind : uint8_t { Plate, Ihs, Source };
struct LoadMapPaintRect {
  LoadMapPaintKind kind{LoadMapPaintKind::Plate};
  double x{0};
  double y{0};
  double w{0};
  double d{0};
  int sourceIndex{-1};
};
std::vector<LoadMapPaintRect> loadMapPaintPlan(
    const std::optional<cryo::IhsBlockSpec>& ihsBlock,
    const std::vector<cryo::HeatSourceRect>& sources, double Wmm, double Dmm);

// --------------------------------------------------------------------------------------------
// Interaction state machine (DragState + the pointer handlers, verbatim math)
// --------------------------------------------------------------------------------------------

/// Movement threshold (svg mm) below which a pointer gesture counts as a click
/// (loadMapModel.CLICK_EPS_MM).
inline constexpr double kClickEpsMm = 0.5;

enum class DragMode : uint8_t { Move, Resize };

struct DragMember {
  int idx{-1};
  cryo::HeatSourceRect orig;
};

/// Mirror of the web DragState ref (UX batch). startX/startY are SVG mm at pointer-down;
/// `orig` is the GRABBED rect's copy taken at pointer-down (resize math and the group-move
/// snap anchor are orig-relative — never incremental). members = the rects a Move
/// translates: the grabbed rect alone, or the whole selection when the grab is a member of
/// a >1 selection (each with its own pointer-down copy). moved flips once the pointer
/// reaches kClickEpsMm (Euclidean, INCLUSIVE — web `>=`) from start and never unflips.
/// collapseTo: on a no-move click of a group member, endDrag single-selects this index (the
/// web plain-click-on-member behavior).
struct LoadMapDrag {
  int idx{-1};
  DragMode mode{DragMode::Move};
  double startX{0};
  double startY{0};
  cryo::HeatSourceRect orig;
  std::vector<DragMember> members;
  bool moved{false};
  std::optional<int> collapseTo;
};

/// Mirror of the web MarqueeDrag ref + MarqueeState render band. additive = ctrl/meta held
/// at pointer-down (endMarquee unions with the existing selection instead of replacing).
/// curX/curY = latest pointer (the painter derives the visual band from start..cur; the web
/// keeps that in separate React state — folding it in here is a recorded representation
/// deviation with identical behavior).
struct LoadMapMarquee {
  double startX{0};
  double startY{0};
  double curX{0};
  double curY{0};
  bool additive{false};
  bool moved{false};
};

/// Transient editor UI state (mirrors the component's useState/useRef locals). selected is
/// ordered where the web Set<number> is insertion-ordered; no ported behavior depends on
/// iteration order (the group clamp is order-independent, reindexAfterRemove rebuilds).
struct LoadMapUiState {
  std::optional<LoadMapDrag> drag;
  std::optional<LoadMapMarquee> marquee;
  std::set<int> selected;
  std::string presetId;             ///< "" ⇒ the "Preset…" placeholder option
  double presetPower{400};
  std::optional<std::string> presetWarn;
};

/// Ctrl/meta-click membership toggle (loadMapModel.toggleSelected).
void toggleSelected(std::set<int>& selected, int idx);

/// Selection reindex after removing source `idx` (loadMapModel.reindexAfterRemove): drop idx,
/// indices above
/// it shift down one — the rest of a multi-selection stays selected, no stale indices.
std::set<int> reindexAfterRemove(const std::set<int>& selected, int idx);

/// Pointer-down on a rect body or its resize grip (loadMapModel.beginDrag). Resize: members = the
/// rect alone, selection UNTOUCHED. Move with ctrl: toggleSelected only — no drag starts.
/// Move on a member of a >1 selection: group drag — members = every selected index <
/// sources.size() with pointer-down copies, collapseTo = idx. Any other Move: selection ←
/// {idx}, single-member drag. Never touches st.marquee.
void beginDrag(LoadMapUiState& st, const std::vector<cryo::HeatSourceRect>& sources, int idx,
               DragMode mode, bool ctrl, double pointerXmm, double pointerYmm);

/// Pointer-move while dragging (loadMapModel.dragSources): the full replacement sources array for the
/// current pointer, updating drag.moved. nullopt when there is no drag or drag.idx >=
/// sources.size() (the web dead-drag guard). dxM = fromMm(px − startX), dyM = −fromMm(py −
/// startY) (svg y down, plate y up). Resize (drag.idx only): w = clamp(snapM(orig.w + dxM),
/// kSnapM, max(kSnapM, plateW − orig.x)), d alike with plateD/orig.y. Move: rigid
/// translation of every member by groupMoveDelta(orig, members' origs, dxM, dyM) — member
/// idx >= size skipped, power/label ride along from each member's orig.
std::optional<std::vector<cryo::HeatSourceRect>> dragSources(
    LoadMapUiState& st, const std::vector<cryo::HeatSourceRect>& sources, double pointerXmm,
    double pointerYmm, double plateW, double plateD);

/// Pointer-up/cancel (loadMapModel.endDrag): clears drag; a no-move Move click of a group member
/// collapses the selection to {collapseTo}.
void endDrag(LoadMapUiState& st);

/// Background pointer-down (loadMapModel.beginMarquee): begins a marquee at the pointer with
/// additive = ctrl.
void beginMarquee(LoadMapUiState& st, bool ctrl, double pointerXmm, double pointerYmm);

/// Background pointer-move (loadMapModel.moveMarquee): updates cur and the moved flip (kClickEpsMm
/// from start, Euclidean). No-op without a marquee.
void moveMarquee(LoadMapUiState& st, double pointerXmm, double pointerYmm);

/// Background pointer-up (loadMapModel.endMarquee): clears the marquee. No-move: a bare click clears
/// the selection, an additive click preserves it. Moved: band = the AABB of start..the final
/// pointer, hits = marqueeHits(band, sources, Dmm); additive ⇒ selection ∪ hits, else
/// selection ← hits.
void endMarquee(LoadMapUiState& st, const std::vector<cryo::HeatSourceRect>& sources,
                double Dmm, double pointerXmm, double pointerYmm);

/// Typed-geometry commit (loadMapModel.withTypedGeom): `valueMm` in mm, snapped + clamped EXACTLY
/// like the drag path — X: x = clamp(snapM(fromMm(mm)), 0, max(0, plateW − w)); Y alike with
/// plateD/d; W: w = clamp(snapM(fromMm(mm)), kSnapM, max(kSnapM, plateW − x)); D alike with
/// plateD/y. Returns the replacement array; idx out of range ⇒ nullopt.
enum class GeomField : uint8_t { X, Y, W, D };
std::optional<std::vector<cryo::HeatSourceRect>> withTypedGeom(
    const std::vector<cryo::HeatSourceRect>& sources, int idx, GeomField f, double valueMm,
    double plateW, double plateD);

// --------------------------------------------------------------------------------------------
// E8β meshed-IHS block (D-E8-1/2/3) — pure model consumed by the loadmap editor twin.
// Mirror of src/ui/platelab/loadMapModel.ts.
// --------------------------------------------------------------------------------------------

/// Where a source lands relative to the active slab footprint. None = no active slab;
/// Inside ⇒ the R″ cell relabels to the split TIM pair; Partial ⇒ the solve would refuse.
/// EdgeFlush (β review ui MINOR-1): continuously inside BUT voxel-uncontained at the CURRENT
/// voxel size — the engine's authoritative ihsLandingContained (eps-INCLUSIVE landing vs strict
/// eps-EXCLUSIVE slab fill) would refuse with IHS_PARTIAL_OVERLAP because a shared edge sits on
/// a column center. The editor mirrors the SAME column expressions (without the engine's [0,nx)
/// domain clamps — editor geometry is already plate-clamped; the hint is advisory). Mirror of
/// loadMapModel.ts classifyRectSlab.
enum class RectSlabClass : uint8_t { None, Inside, Outside, Partial, EdgeFlush };
RectSlabClass classifyRectSlab(const cryo::HeatSourceRect& s,
                               const std::optional<cryo::IhsBlockSpec>& ihsBlock,
                               double voxelSize);

// D-E8γ-3: the D-E8-2 wetted-mode restriction is RETIRED — the meshed slab is supported in every
// wetted mode (its load-face region is adiabatic). The former ihsBlockSupported predicate and the
// UI disable-with-reason it drove are gone.

/// The footprint the IHS-block enable (or meshed calculator) seeds: the bounding box of the
/// current sources + a 2 mm margin, clamped to the plate (centered default when there are none).
/// Thickness defaults to 3 mm. Mirror of defaultIhsBlock.
cryo::IhsBlockSpec defaultIhsBlock(const std::vector<cryo::HeatSourceRect>& sources, double plateW,
                                   double plateD);

/// Typed footprint edit (mm) to the slab, snap+clamp to the plate like withTypedGeom.
cryo::IhsBlockSpec withIhsBlockGeom(cryo::IhsBlockSpec block, GeomField f, double valueMm,
                                    double plateW, double plateD);
/// Center the existing footprint on the plate while preserving w/d/thickness. Oversized extents
/// land at the corresponding minimum corner (zero), matching the editor's clamp convention.
cryo::IhsBlockSpec centerIhsBlock(cryo::IhsBlockSpec block, double plateW, double plateD);
/// Slab-thickness edit (mm, min 0.1 mm floor).
cryo::IhsBlockSpec withIhsBlockThickness(cryo::IhsBlockSpec block, double thicknessMm);

/// Store one IHS-only edit and advance the plate input revision exactly once. Combined
/// source+IHS actions may keep using applyLoadSources as their single invalidation point.
void applyIhsBlock(AppState& st, std::optional<cryo::IhsBlockSpec> next);

// --------------------------------------------------------------------------------------------
// List operations (pure builders — the caller routes results through applyLoadSources)
// --------------------------------------------------------------------------------------------

/// loadMapModel.withAddedSource: w=min(0.01, plateW), d=min(0.01, plateD), centered+snapped
/// (max(0, snapM((plateW−w)/2)) — note NO upper clamp, verbatim), power 100,
/// label "src {n+1}". Caller selects the new last index.
std::vector<cryo::HeatSourceRect> withAddedSource(std::vector<cryo::HeatSourceRect> sources,
                                                  double plateW, double plateD);

/// loadMapModel.withDuplicatedSource: copy of sources[idx] offset +2 mm on both axes
/// (snap+clamp like Move), label "{label} copy" — or NO label when the original has none
/// (verbatim: undefined, not "src N copy"). Caller selects the new last index.
std::vector<cryo::HeatSourceRect> withDuplicatedSource(std::vector<cryo::HeatSourceRect> sources,
                                                       int idx, double plateW, double plateD);

/// loadMapModel.applyLoadPreset: loadPresets()[presetId].build(presetPower) →
/// centerPresetSources(...). Returns nullopt when presetId is unknown/empty. On !fits the
/// warn string is EXACTLY: "Preset footprint {fW} × {fD} exceeds the plate ({pW} × {pD}) —
/// sources overhang the base." with every dimension through fmtMm(v, 0); on fits the warn is
/// nullopt (the web CLEARS the previous warning). Replaces all sources; caller clears
/// selection.
struct PresetApplication {
  std::vector<cryo::HeatSourceRect> sources;
  /// E8/β (D-E8-6): the preset's meshed-IHS slab, centered onto the plate with the SAME offset
  /// applied to the sources. nullopt ⇒ a lumped preset; the apply path clears any prior slab
  /// regardless (the α-remediated unconditional-seed rule).
  std::optional<cryo::IhsBlockSpec> ihsBlock;
  std::optional<std::string> warn;
};
std::optional<PresetApplication> applyPreset(const std::string& presetId, double presetPower,
                                             double plateW, double plateD);

/// PlateSlice.applyLoadSources — the STORE half; see the header comment. Sets
/// st.plate.load.sources = next, then mirrors totalPower(next) into the FIRST
/// coldplate node whose data.linkedToPlateLab is true via updateNodeData (which marks the
/// cycle stale; no linked node ⇒ no node write, no stale flag).
void applyLoadSources(AppState& st, std::vector<cryo::HeatSourceRect> next);

}  // namespace cryo::app
