// ============================================================================================
// cryo/app/loadmap.hpp — load-map editor: pure layout + interaction state machine.
//
// Native authoring model, originally ported from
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
// continuous delta), exact typed x/y/w/d commits, and remove-reindex.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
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
/// IHS footprint, then the E13 3-D source bodies, then (6-arg opt-in only) the E14 heat regions,
/// then sources in source-index order. The ImGui adapter consumes this sequence directly so a
/// source always remains legible above its IHS and above a die footprint.
enum class LoadMapPaintKind : uint8_t { Plate, Ihs, Body, Source, Region };
struct LoadMapPaintRect {
  LoadMapPaintKind kind{LoadMapPaintKind::Plate};
  double x{0};
  double y{0};
  double w{0};
  double d{0};
  int sourceIndex{-1};
  /// E13/P2 (D-E13-18): index into `sourceBodies` for a Body entry; -1 on every other kind.
  /// Declared LAST with a `{}` default (the E5α arity-stability rule) so the existing positional
  /// brace-init sites stay valid.
  int bodyIndex{-1};
  int regionIndex{-1};
};
std::vector<LoadMapPaintRect> loadMapPaintPlan(
    const std::optional<cryo::IhsBlockSpec>& ihsBlock,
    const std::vector<cryo::HeatSourceRect>& sources, double Wmm, double Dmm);

/// Opt-in region layer, after all bodies and before sources. With includeRegions the plan also
/// omits ±x/±y face sources: they do not lie in this top-down XY view (they are authored in 3-D),
/// and their sourceIndex simply has no row. Existing overloads omit the region layer and paint
/// every source.
std::vector<LoadMapPaintRect> loadMapPaintPlan(
    const std::optional<cryo::IhsBlockSpec>& ihsBlock,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources, double Wmm, double Dmm, bool includeRegions);
/// E13/P2 (D-E13-18) 5-arg overload: the SAME plan with the body layer between Ihs and Source.
/// The 3-arg overload forwards here with an empty body vector, so its existing pins are untouched.
std::vector<LoadMapPaintRect> loadMapPaintPlan(
    const std::optional<cryo::IhsBlockSpec>& ihsBlock,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources, double Wmm, double Dmm);

// --------------------------------------------------------------------------------------------
// Interaction state machine (DragState + the pointer handlers, verbatim math)
// --------------------------------------------------------------------------------------------

/// Movement threshold (svg mm) below which a pointer gesture counts as a click
/// (loadMapModel.CLICK_EPS_MM).
inline constexpr double kClickEpsMm = 0.5;

/// Classify native pointer gestures in screen pixels, independent of authored model scale.
bool loadMapDragPastThreshold(double startXmm, double startYmm, double currentXmm,
                             double currentYmm, double pixelsPerMm, double thresholdPixels);

enum class DragMode : uint8_t { Move, Resize };

struct DragMember {
  int idx{-1};
  cryo::HeatSourceRect orig;
};

/// Mirror of the web DragState ref (UX batch). startX/startY are SVG mm at pointer-down;
/// `orig` is the GRABBED rect's copy taken at pointer-down (resize math and the group-move
/// movement are orig-relative — never incremental). members = the rects a Move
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

/// E13/P2 (D-E13-18) body drag: MOVE ONLY — no grip, no resize, no selection. Bodies carry no
/// multi-select (a die list is short and a marquee over dies would fight the rect marquee), so
/// this is deliberately the minimal mirror of LoadMapDrag: the pointer-down snapshot, the
/// kClickEpsMm moved flip, and nothing else. Resize/marquee membership is a recorded follow-up
/// (D-E13-22). Declared here because LoadMapUiState holds one by value.
struct LoadMapBodyDrag {
  int idx{-1};
  double startX{0};
  double startY{0};
  cryo::SourceBodySpec orig;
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
  /// E13/P2: the in-flight body move (nullopt between gestures).
  std::optional<LoadMapBodyDrag> bodyDrag;
  /// E13/P2: per-body TIM catalog pick for the interface row's combo. UI-LOCAL (never persisted —
  /// the design file stores the composed t/k, not the catalog id); the editor resizes it to the
  /// body count each frame.
  std::vector<std::string> bodyTimPick;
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

/// Full replacement sources array at the pointer, updating drag.moved. No implicit snap.
/// Resize edits the grabbed rect within the plate bounds and ignores nonpositive sizes.
/// Move translates every captured member rigidly by groupMoveDelta; current metadata survives.
/// Missing drag, invalid index or nonfinite pointer returns nullopt.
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

/// Exact typed geometry in mm, bounded to the plate. No grid floor or quantization.
/// Nonpositive sizes keep their previous value; invalid index/nonfinite input returns nullopt.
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

/// Exact typed slab footprint in mm, bounded to the plate like withTypedGeom.
cryo::IhsBlockSpec withIhsBlockGeom(cryo::IhsBlockSpec block, GeomField f, double valueMm,
                                    double plateW, double plateD);
/// Center the existing footprint on the plate while preserving w/d/thickness. Oversized extents
/// land at the corresponding minimum corner (zero), matching the editor's clamp convention.
cryo::IhsBlockSpec centerIhsBlock(cryo::IhsBlockSpec block, double plateW, double plateD);
/// Exact positive finite slab thickness in mm; invalid input keeps the previous value.
cryo::IhsBlockSpec withIhsBlockThickness(cryo::IhsBlockSpec block, double thicknessMm);

/// Store one IHS-only edit and advance the plate input revision exactly once. Combined
/// source+IHS actions may keep using applyLoadSources as their single invalidation point.
void applyIhsBlock(AppState& st, std::optional<cryo::IhsBlockSpec> next);

// --------------------------------------------------------------------------------------------
// E13/P2 3-D source bodies (D-E13-18) — NATIVE-ONLY pure helpers.
//
// A body is a die hung from the plate underside: a footprint like a source rect, a height h
// downward from the mating plane, uniform volumetric power, an optional material and an optional
// contact interface (`interfaces[]`, keyed by body id, mate "plate"). The web preserves both
// blocks raw and never authors them (D-E13-19), so there is no web twin to mirror — these
// helpers instead mirror the SIBLING native rules exactly: the geometry math is withIhsBlockGeom
// verbatim, the duplicate/add conventions are withDuplicatedSource/withAddedSource verbatim, and
// the store rule is applyLoadSources verbatim (including the linked-coldplate Q mirror, which
// now sums rects AND bodies — a behavior change only for a design that has both).
// --------------------------------------------------------------------------------------------

/// Geometry fields a typed body cell commits. H is the body height (no X/Y/W/D twin exists for
/// it on a rect), so it gets its own arm rather than overloading GeomField.
enum class BodyGeomField : uint8_t { X, Y, W, D, H };

/// The id "+ Add body" seeds: the FIRST free "die N" (N from 1), so a removed middle row's id is
/// reused rather than climbing forever.
std::string nextFreeBodyId(const std::vector<cryo::SourceBodySpec>& bodies);

/// Empty ids ⇒ nextFreeBodyId, assigned left to right against the bodies already fixed up.
/// design_file.cpp:349-353 drops the WHOLE sourceBodies block on ONE empty id, so the store must
/// never hold one: applySourceBodies normalizes on every write.
std::vector<cryo::SourceBodySpec> normalizeBodyIds(std::vector<cryo::SourceBodySpec> bodies);

/// Default body: up to 20 mm square, 2 mm tall, centered exactly on the plate, 100 W,
/// inherited material and nextFreeBodyId.
cryo::SourceBodySpec defaultSourceBody(const std::vector<cryo::SourceBodySpec>& bodies,
                                       double plateW, double plateD);

/// Exact typed body geometry in mm. The footprint stays inside the plate; positive finite
/// height has no UI cap or floor. The solver owns allocation limits and thin-body warnings.
cryo::SourceBodySpec withBodyGeom(cryo::SourceBodySpec body, BodyGeomField f, double valueMm,
                                  double plateW, double plateD);

/// Center the footprint on the plate, preserving w/d/h (the centerIhsBlock twin; oversized
/// extents land at the min corner).
cryo::SourceBodySpec centerSourceBody(cryo::SourceBodySpec body, double plateW, double plateD);

/// Duplicate: tile right with a 2 mm gap when it fits (dies sit
/// side by side on a tray, so a +2/+2 diagonal copy would overlap the original and be dropped by
/// the engine with SOURCE_BODY_OVERLAP); otherwise offset 2 mm within bounds. The id is
/// "{id} copy", made unique by appending " 2", " 3"… . The copy of a component body is an
/// analytic box at the source's extent (a tagged copy would claim the same voxels and always be
/// refused as SOURCE_BODY_OVERLAP), and its region ids are re-qualified under the copy's id and
/// made unique against every other body (normalizeRegionIds).
std::vector<cryo::SourceBodySpec> withDuplicatedBody(std::vector<cryo::SourceBodySpec> bodies,
                                                     std::size_t idx, double plateW,
                                                     double plateD);

/// A body list edit that may also move the interface rows (they bind by body id).
struct BodyListEdit {
  std::vector<cryo::SourceBodySpec> bodies;
  std::vector<cryo::InterfaceSpec> interfaces;
};

/// Rename body `idx`, CARRYING its interfaces (the F-6 rename-carry rule): every
/// `interfaces[].a == oldId` becomes newId IFF no OTHER body still keeps oldId — a shared id
/// would otherwise steal the other body's interface.
BodyListEdit renameSourceBody(std::vector<cryo::SourceBodySpec> bodies,
                              std::vector<cryo::InterfaceSpec> interfaces, std::size_t idx,
                              std::string newId);

/// Remove body `idx` and its interfaces IFF no other body keeps the id (a duplicate-id sibling
/// keeps the row alive — the engine's first-wins binding then applies to the survivor).
BodyListEdit withRemovedBody(std::vector<cryo::SourceBodySpec> bodies,
                             std::vector<cryo::InterfaceSpec> interfaces, std::size_t idx);

/// Replace body `idx`'s material (nullopt ⇒ inherit the plate material).
std::vector<cryo::SourceBodySpec> withBodyMaterial(std::vector<cryo::SourceBodySpec> bodies,
                                                   std::size_t idx,
                                                   std::optional<cryo::PlateMaterial> material);

/// The editor's view of one body's contact interface. `effective` composes the E5 way —
/// resistance + contactLayerResistance({t, k}) — and is what the engine applies; `halfSpecified`
/// flags exactly one TIM field set (the engine IGNORES the layer and warns SOURCE_BODY_TIM_IGNORED).
struct BodyInterfaceView {
  bool present{false};
  double resistance{0};
  bool tim{false};
  double timThicknessMm{0};
  double timK{0};
  double effective{0};
  bool halfSpecified{false};
};

/// First `a == id && b == "plate"` entry wins (the engine's own first-wins rule).
BodyInterfaceView bodyInterfaceView(const std::vector<cryo::InterfaceSpec>& interfaces,
                                    const std::string& id);

/// Upsert body `id`'s interface IN PLACE (a new entry is appended with b = "plate"); a zero
/// resistance with no TIM layer ERASES it — the canonical-absent rule (R″ 0 ⇒ absent key ⇒
/// pre-E13-identical results), the same convention the rect R″ cell uses.
std::vector<cryo::InterfaceSpec> withBodyInterface(
    std::vector<cryo::InterfaceSpec> interfaces, const std::string& id, double resistance,
    std::optional<std::pair<double, double>> timThicknessMmAndK);

/// Plate total power: rects + bodies. The load-map chip, the footer and the linked-coldplate Q
/// mirror all read THIS (identical to totalPower while the body list is empty).
double totalPlatePower(const std::vector<cryo::HeatSourceRect>& sources,
                       const std::vector<cryo::SourceBodySpec>& bodies);

/// D-E14-7 datum carry: side-face rect z is authored from the PLATE's bottom bbox plane, and with
/// a live import the plate is every visible, untagged component. Call BEFORE the store changes
/// (`st` still holds the old tags and hidden list): when `nextBodies` / `nextHidden` move that
/// plane, every side-face rect's z is shifted by the same amount so each load keeps its world
/// position. ±z rects and every x/y are untouched; no-op without a live import. While no plate
/// geometry remains the datum is the assembly floor (the lowest z over every component), so the
/// loads stay put through an empty plate too. E18 2A.7: the store no longer calls it; the tag
/// path and AppState::setMeshImport call carryPlateItemsWithDatum, which applies this z shift
/// together with every other plate-local carry. Kept as the side-face z rule on its own.
void carrySideLoadsWithDatum(AppState& st, const std::vector<cryo::SourceBodySpec>& nextBodies,
                             const std::vector<int>& nextHidden);

/// What carryFootprintByCentre did that the user must be told: the labels of the loads that now
/// overhang the plate (top- and bottom-face loads after the shift, a load pushed fully off the
/// plate included) and of the side-face loads it did not move. An unlabelled load is named
/// "load N" (its 1-based place in plate.load.sources). Both in plate.load.sources order.
struct FootprintCarryReport {
  std::vector<std::string> overhanging;
  std::vector<std::string> unmoved;
};

/// E18 / spec 2A (step 2A.3): the generator-resize row of the carry trigger table below
/// (D-E18-1). The plate's footprint changes from `oldSize` to `newSize` ({x extent, y extent},
/// m, both plate-local from the bbox minimum), so the plate centre moves by half the change.
/// Every top- or bottom-face load (face absent, -z or +z), the IHS block and every analytic source
/// body (no component tag) is shifted by that much in x and y, so each keeps its offset from the
/// plate centre; sizes, z, power and every other field are unchanged. Side-face loads stay where
/// they are and are reported. Runs once per applied generator edit (applyColdPlateGenerator),
/// after the new mesh is in place; no other carry function moves these items on that edit
/// (carryPortsWithDatum returns at once while plate.generator is set, and
/// carrySideLoadsWithDatum is idle without a live import). A derived writer: it never marks an
/// edit or bumps the input revision.
FootprintCarryReport carryFootprintByCentre(AppState& st, const std::array<double, 2>& oldSize,
                                            const std::array<double, 2>& newSize);

// --------------------------------------------------------------------------------------------
// CARRY TRIGGER TABLE (E18, spec 2B "Carry trigger table"; 2B owns this rule). Authored plate
// items are plate-local: loads and ports are measured from the PLATE's bounding-box minimum (the
// plate is every visible, untagged component of a live import), and
// cryo::plate::resolveChannelPorts is the one place ports become world coordinates. Every function
// that keeps an item in place when the plate frame moves lives in loadmap.hpp/.cpp or in
// plate_geometry, and is listed here. No carry function moves an item a second time.
//
//   Trigger                               What happens                     Where
//   ------------------------------------  -------------------------------  ----------------------------
//   Datum shift: tagging, releasing or    Ports shift by the change of     carryPlateItemsWithDatum,
//   hiding a component (storeSourceBodies the plate bbox minimum on all    called before the store
//   via applySourceBodies and             three axes; side-face loads      changes (E18 2A.7; before
//   tagSourceBodyComponent; the hidden    shift z with the plate's bottom  it, carryPortsWithDatum and
//   list in AppState::setMeshImport)      plane (D-E14-7)                  carrySideLoadsWithDatum)
//     (same trigger, E18 2A.7)            Top- and bottom-face loads shift carryPlateItemsWithDatum
//                                         x and y by the same change;
//                                         side-face loads shift along the
//                                         face too (+/-x: y; +/-y: x)
//     (same trigger, E18 2A.7)            The IHS block, analytic source   carryPlateItemsWithDatum
//                                         bodies and the jet target shift
//                                         x and y; the bath seal shifts
//                                         like a port; component bodies
//                                         follow their mesh
//     (same trigger, E18 2A.7)            An item off the new plate keeps  carryPlateItemsWithDatum
//                                         its world position: never
//                                         clamped, moved or deleted; the
//                                         reverse shift brings it back
//   Generator resize (2A: one applied     Top- and bottom-face loads, the  carryFootprintByCentre,
//   applyColdPlateGenerator edit)         IHS block and analytic bodies    called once per apply;
//                                         keep their offset from the plate carryPortsWithDatum
//                                         centre (D-E18-1); side-face      and carryPlateItems-
//                                         loads stay and are listed; ports WithDatum return at once
//                                         are re-derived, never carried    while plate.generator
//                                                                          is set
//   Load-face rotation                    Both ports cleared, with         AppState::setMeshImport
//   (AppState::setMeshImport loadFace)    geometryImportNotice; Ctrl+Z
//                                         restores them
//   Centre toggle                         Nothing moves: a rigid shift     (none)
//   (AppState::setMeshImport center)      of the whole assembly
// --------------------------------------------------------------------------------------------

/// E18 2B (spec "Data model and datum"): ports (plate.channels.inlet / .outlet) are plate-local,
/// relative to the plate's bbox minimum. Call BEFORE the store changes (`st` still holds the old
/// tags and hidden list), with the same arguments as carrySideLoadsWithDatum: when `nextBodies` /
/// `nextHidden` move that minimum, each port (a box's min and max, a sphere's centre) is shifted by
/// the change on all three axes, so it keeps its world position. Both minima are measured over the
/// ONE component array the store holds, so a re-centre (a rigid shift of everything) never reads as
/// a datum move. While no plate geometry remains the datum is the assembly minimum (every component),
/// so a hide/show round trip through an empty plate leaves the ports where they were. No-op without
/// a live import. A derived writer: it never marks an edit or bumps the input revision itself.
/// E18 2A (generator guard): returns at once while plate.generator is set, because a generated
/// plate's ports are derived from its parameters (applyColdPlateGenerator writes them) and a
/// carry would move them off the channel mouths. E18 2A.7: the store calls
/// carryPlateItemsWithDatum, which carries the ports by this same rule with every other item.
void carryPortsWithDatum(AppState& st, const std::vector<cryo::SourceBodySpec>& nextBodies,
                         const std::vector<int>& nextHidden);

/// E18 2A.7 (frame-and-ports F1-2B-01, [F] ruling 44): the one datum carry the store calls when
/// a tag, a release or a hide changes which components are the plate (storeSourceBodies, for
/// applySourceBodies and tagSourceBodyComponent, and AppState::setMeshImport). Call BEFORE the
/// store changes, with the same arguments as carryPortsWithDatum. When the plate's bbox minimum
/// moves by `s`, every plate-local item moves by -s, so it keeps its world position and its place
/// relative to the plate body and to every other item: both ports and the bath seal (all three
/// axes), every load (a top- or bottom-face load in x and y, a side-face load along the face and
/// in z), the IHS block, each analytic source body and the jet target (x and y; they hang from
/// the bottom plane, so z is the plate's own). A component body is placed by its mesh and is not
/// moved. Sizes, power and every other field are unchanged. An item that lies off the new plate
/// keeps its world position as well: it is never clamped, moved onto the plate or deleted, the
/// engine reports it as it reports any load off the plate (LOAD_OUTSIDE_PLATE,
/// SOURCE_BODY_OUTSIDE_PLATE), and the reverse change (showing the component again) carries it
/// back. Returns at once while plate.generator is set, as carryPortsWithDatum does. No-op without
/// a live import. A derived writer: it never marks an edit; the callers advance
/// plateInputRevision once for the whole edit, as they do for the ports.
void carryPlateItemsWithDatum(AppState& st, const std::vector<cryo::SourceBodySpec>& nextBodies,
                              const std::vector<int>& nextHidden);

/// Store one bodies edit: normalize the ids, replace, invalidate ONCE, and mirror
/// totalPlatePower into the FIRST linked coldplate exactly like applyLoadSources (which means a
/// linked design also takes updateNodeData's own graph invalidation — the same two-bump shape
/// applyLoadSources has always had). When the component tags change, the plate-only geometry is
/// refreshed and every side-face rect's z is carried with the plate's bottom bbox plane (its
/// datum, D-E14-7; carrySideLoadsWithDatum), so tagging or releasing a component below the plate
/// moves no load. The ports are carried with the plate's bbox minimum the same way
/// (carryPortsWithDatum, E18 2B).
void applySourceBodies(AppState& st, std::vector<cryo::SourceBodySpec> next);

/// Empty and repeated region ids ⇒ "region-N" (the first N no row holds), left to right.
std::vector<cryo::HeatRegionSpec> normalizeRegionIds(std::vector<cryo::HeatRegionSpec> regions);
/// The engine keys a region's placement row by its id, so ids must be unique across EVERY body.
/// An id held by an earlier row of this body or by any id in `taken` is qualified by `bodyId`
/// (the shipped "gpu-1.hot" spelling), and an empty one becomes "{bodyId}.region-N"; an id that
/// is already unique is kept verbatim.
std::vector<cryo::HeatRegionSpec> normalizeRegionIds(std::vector<cryo::HeatRegionSpec> regions,
                                                     const std::string& bodyId,
                                                     const std::set<std::string>& taken);
/// Store one body's regions: normalized against every OTHER body's region ids (which are never
/// rewritten — a loaded design keeps its ids until that body's regions are edited), then
/// applySourceBodies.
void applyHeatRegions(AppState& st, std::size_t bodyIndex,
                      std::vector<cryo::HeatRegionSpec> regions);
/// Select an imported component or return to the analytic box; invalid indices stay explicit
/// so the engine reports an unresolved component instead of silently substituting a box.
/// Selecting a component un-hides it (a body cannot be a hidden component). Returning to the
/// analytic box HIDES the released component, so the box (already at the component's CAD
/// bounds, hung from the plate underside) replaces it instead of sitting beside a plate-material
/// copy of it — unless another body still tags that component, or hiding it would leave no plate
/// geometry. Either way one invalidation.
void tagSourceBodyComponent(AppState& st, std::size_t bodyIndex, std::optional<int> component);

/// Store one interfaces edit: replace + invalidate once. NO node write — an interface changes no
/// power, so mirroring Q here would re-stale the cycle for nothing.
void applyInterfaces(AppState& st, std::vector<cryo::InterfaceSpec> next);

/// Pointer-down on a body footprint (move only — there is no grip).
void beginBodyDrag(LoadMapUiState& st, const std::vector<cryo::SourceBodySpec>& bodies, int idx,
                   double pointerXmm, double pointerYmm);

/// Pointer-move while dragging a body: the full replacement array, updating bodyDrag.moved.
/// Continuous body translation from the pointer-down snapshot, within plate bounds.
/// SVG y points down; plate y points up. Invalid index/nonfinite pointer returns nullopt.
std::optional<std::vector<cryo::SourceBodySpec>> dragBody(
    LoadMapUiState& st, const std::vector<cryo::SourceBodySpec>& bodies, double pointerXmm,
    double pointerYmm, double plateW, double plateD);

/// Pointer-up/cancel: clears the body drag (no collapse — bodies carry no selection).
void endBodyDrag(LoadMapUiState& st);

// --------------------------------------------------------------------------------------------
// List operations (pure builders — the caller routes results through applyLoadSources)
// --------------------------------------------------------------------------------------------

/// `base` when no source carries that label, else "base 2", "base 3", … (the first free number).
/// The engine keys a rect's placement row by its raw label, so the generated labels below never
/// repeat one; a label the user types by hand is theirs and is never rewritten.
std::string uniqueSourceLabel(const std::vector<cryo::HeatSourceRect>& sources,
                              const std::string& base);

/// Add a source up to 10 mm square, centered exactly on the plate, power 100 W.
/// Assigns the next free "src N" label. Caller selects the last index.
std::vector<cryo::HeatSourceRect> withAddedSource(std::vector<cryo::HeatSourceRect> sources,
                                                  double plateW, double plateD);

/// loadMapModel.withDuplicatedSource: copy of sources[idx] offset +2 mm on both axes
/// (bounded like Move, preserving precision), label "{label} copy" ("{label} copy 2", … when taken) — or NO label
/// when the original has none (verbatim: undefined, not "src N copy"). Caller selects the new
/// last index.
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
