// ============================================================================================
// cryo/app/loadmap.hpp — load-map editor: pure layout + interaction state machine.
//
// [F]-OWNED CONTRACT (E3/N7.0). 1:1 behavioral port of src/ui/platelab/LoadMapEditor.tsx —
// the NON-RENDERING half, split per D-E3-1 (the N6 canvas precedent): everything here is
// ctest-able without a window; apps/cryostudio/ui/platelab/loadmap_editor.cpp paints it with
// ImDrawList and feeds pointer events in.
//
// COORDINATES. The web editor works in SVG millimeters: viewBox = (-3, -3, Wmm+6, Dmm+6)
// where Wmm/Dmm = plate footprint (mesh bbox extents; 60×60 mm DEFAULT when no mesh —
// LoadMapEditor.tsx:45-46). SVG y runs DOWN while plate y runs UP: a source rect (plate-local
// x,y,w,d meters) renders at sx=toMm(x), sy=Dmm−toMm(y+d), sw=max(0.1,toMm(w)),
// sd=max(0.1,toMm(d)); the resize grip is a 2×2 mm square at (sx+sw−1, sy−1) — the source's
// plate-local (x+w, y+d) corner = SVG top-right. All interaction math below stays in these
// SVG-mm coordinates; the painter maps px↔mm via LoadMapLayout and never does editor math.
//
// STORE RULE (applySources — LoadMapEditor.tsx:57-60, binding): EVERY sources mutation goes
// setPlate({load:{sources}}) AND, when a coldplate node with linkedToPlateLab==true exists
// (FIRST match in node order), updateNodeData(linked.id, {Q: totalPower(next)}). Note the web
// consequence, preserved verbatim: updateNodeData marks the cycle stale even when the total
// (hence Q) is unchanged — dragging a source on a linked plate re-flags a fresh solve.
// ============================================================================================
#pragma once

#include <optional>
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
/// 0.06×0.06 default when absent. (LoadMapEditor.tsx:44-48.)
struct PlateFootprint {
  double W{0.06};
  double D{0.06};
};
PlateFootprint plateFootprint(
    const std::optional<std::array<std::array<double, 3>, 2>>& meshBounds);

// --------------------------------------------------------------------------------------------
// Interaction state machine (DragState + the pointer handlers, verbatim math)
// --------------------------------------------------------------------------------------------

enum class DragMode : uint8_t { Move, Resize };

/// Mirror of the web DragState ref. startX/startY are SVG mm at pointer-down; `orig` is the
/// rect COPY taken at pointer-down (all drag math is orig-relative — never incremental).
struct LoadMapDrag {
  int idx{-1};
  DragMode mode{DragMode::Move};
  double startX{0};
  double startY{0};
  cryo::HeatSourceRect orig;
};

/// Transient editor UI state (mirrors the component's useState/useRef locals).
struct LoadMapUiState {
  std::optional<LoadMapDrag> drag;
  std::optional<int> selected;      ///< selected source index (null ⇒ none)
  std::string presetId;             ///< "" ⇒ the "Preset…" placeholder option
  double presetPower{400};
  std::optional<std::string> presetWarn;
};

/// moveDrag (LoadMapEditor.tsx:83-105): given the CURRENT pointer position in SVG mm and the
/// live sources array, return the replacement rect for drag.idx — or nullopt when the drag is
/// dead (no drag, or idx >= sources.size(), the web guard). dxM=fromMm(px−startX),
/// dyM=−fromMm(py−startY) (SVG y down, plate y up); Move: x=clamp(snapM(orig.x+dxM), 0,
/// max(0, plateW−orig.w)) and y alike with plateD/orig.d; Resize: w=clamp(snapM(orig.w+dxM),
/// kSnapM, max(kSnapM, plateW−orig.x)) and d alike. power/label ride along from orig.
std::optional<cryo::HeatSourceRect> dragRect(const LoadMapDrag& drag,
                                             std::size_t sourceCount, double pointerXmm,
                                             double pointerYmm, double plateW, double plateD);

// --------------------------------------------------------------------------------------------
// List operations (pure builders — the caller routes results through applyLoadSources)
// --------------------------------------------------------------------------------------------

/// addSource (tsx:116-131): w=min(0.01, plateW), d=min(0.01, plateD), centered+snapped
/// (max(0, snapM((plateW−w)/2)) — note NO upper clamp, verbatim), power 100,
/// label "src {n+1}". Caller selects the new last index.
std::vector<cryo::HeatSourceRect> withAddedSource(std::vector<cryo::HeatSourceRect> sources,
                                                  double plateW, double plateD);

/// duplicateSource (tsx:133-143): copy of sources[idx] offset +2 mm on both axes
/// (snap+clamp like Move), label "{label} copy" — or NO label when the original has none
/// (verbatim: undefined, not "src N copy"). Caller selects the new last index.
std::vector<cryo::HeatSourceRect> withDuplicatedSource(std::vector<cryo::HeatSourceRect> sources,
                                                       int idx, double plateW, double plateD);

/// applyPreset (tsx:150-168): loadPresets()[presetId].build(presetPower) →
/// centerPresetSources(...). Returns nullopt when presetId is unknown/empty. On !fits the
/// warn string is EXACTLY: "Preset footprint {fW} × {fD} exceeds the plate ({pW} × {pD}) —
/// sources overhang the base." with every dimension through fmtMm(v, 0); on fits the warn is
/// nullopt (the web CLEARS the previous warning). Replaces all sources; caller clears
/// selection.
struct PresetApplication {
  std::vector<cryo::HeatSourceRect> sources;
  std::optional<std::string> warn;
};
std::optional<PresetApplication> applyPreset(const std::string& presetId, double presetPower,
                                             double plateW, double plateD);

/// applySources (tsx:57-60) — the STORE half; see the header comment. Sets
/// st.plate.load.sources = next, then mirrors totalPower(next) into the FIRST
/// coldplate node whose data.linkedToPlateLab is true via updateNodeData (which marks the
/// cycle stale; no linked node ⇒ no node write, no stale flag).
void applyLoadSources(AppState& st, std::vector<cryo::HeatSourceRect> next);

}  // namespace cryo::app
