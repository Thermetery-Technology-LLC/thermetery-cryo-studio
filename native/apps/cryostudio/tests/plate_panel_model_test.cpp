#include "ui/platelab/plate_panel_model.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"  // E12ε F7 — the warning-only footprint's save→reload round trip
#include "cryo/coolant_table.hpp"  // E15: coolantLibrary() — the bath-parity default-label pin
#include "cryo/plate/cold_plate_generator.hpp"  // E18 2A.4: test 7
#include "cryo/plate/contact_materials.hpp"
#include "cryo/plate/voxelize.hpp"  // E17 1D.9: MAX_STRUCTURAL_CELLS, the active caps with no key

#include <nlohmann/json.hpp>
#include "ui/platelab/plate_lab_view_model.hpp"

namespace {
int failures = 0;
void check(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}
}  // namespace

int main() {
  using namespace cryostudio::ui;
  using cryo::app::ChannelsSource;
  using cryo::app::LoadFace;
  using cryo::app::PlateMaterialKind;
  using cryo::app::TcoolantMode;

  {
    cryo::app::AppState state;
    state.plate.voxelSize = 0.0017;
    const auto legacy = plateDiscretizationPresentation(state.plate.discretization);
    check(legacy.uniformControls && legacy.canSolve && !legacy.notice &&
          std::string(legacy.label) == "Uniform/manual", "E16: absent policy displays legacy Uniform/manual");
    check(!applyPlateDiscretizationMode(state.plate, cryo::DiscretizationMode::Uniform) &&
          !state.plate.discretization, "E16: unchanged legacy Uniform does not invent a persisted key");
    state.beginPlateEdit();
    check(applyPlateDiscretizationMode(state.plate, cryo::DiscretizationMode::Adaptive),
          "E16: method control explicitly authors Adaptive");
    state.markPlateInputChanged();
    check(state.commitPlateEdit() && state.plate.discretization &&
          state.plate.discretization->adaptive && state.plate.voxelSize == 0.0017,
          "E16: method edit persists default policy while retaining manual voxel size");
    const auto unavailable = plateDiscretizationPresentation(state.plate.discretization);
    check(unavailable.canSolve && !unavailable.uniformControls && unavailable.notice &&
           unavailable.notice->find("CPU and Vulkan f64 GPU") != std::string::npos &&
          unavailable.notice->find("three channel phases") != std::string::npos &&
          unavailable.notice->find("Frozen pool/bath") != std::string::npos &&
          unavailable.notice->find("TEC remains unsupported") != std::string::npos,
           "E16: Adaptive discloses CPU/GPU execution and supported/unsupported compositions");
    check(state.undoPlateEdit() && !state.plate.discretization && state.plate.voxelSize == 0.0017,
          "E16: method control participates in normal undo");
    check(state.redoPlateEdit() && state.plate.discretization &&
          state.plate.discretization->mode == cryo::DiscretizationMode::Adaptive,
          "E16: method redo restores authored Adaptive policy");
    state.plate.discretization->adaptive->maxCells = 12345;
    state.beginPlateEdit();
    check(applyPlateDiscretizationMode(state.plate, cryo::DiscretizationMode::Uniform),
          "E16: actual recovery action changes Adaptive to Uniform/manual");
    state.markPlateInputChanged();
    check(state.commitPlateEdit() && state.plate.discretization->adaptive->maxCells == 12345 &&
          state.plate.voxelSize == 0.0017 && plateDiscretizationPresentation(state.plate.discretization).canSolve,
          "E16: Uniform recovery retains inactive policy and manual size");
    check(applyPlateDiscretizationMode(state.plate, cryo::DiscretizationMode::Adaptive) &&
          state.plate.discretization->adaptive->maxCells == 12345,
          "E16: switching back restores retained Adaptive policy without resetting defaults");
  }
  check(std::string(meshUnitLabel(MeshUnit::Mm)) == "mm (typical CAD export)" &&
            meshUnitFactor(MeshUnit::Mm) == 0.001 && meshUnitFactor(MeshUnit::Inch) == 0.0254 &&
            meshUnitFactor(MeshUnit::M) == 1.0,
        "mesh-unit labels and factors are pinned");
  // 1D test 6: the facts the user guides state about the STL units combo and the load face.
  check(meshUnitFactor(MeshUnit::Inch) == 0.0254 && meshUnitFactor(MeshUnit::Mm) == 0.001 &&
            std::string(meshUnitLabel(MeshUnit::Mm)) == "mm (typical CAD export)" &&
            std::string(loadFaceLabel(LoadFace::NegY)) == "-y",
        "1D test 6: inch factor 0.0254, mm factor 0.001 labelled \"mm (typical CAD export)\", load face NegY labelled \"-y\"");
  check(std::string(wettedHelp(cryo::WettedMode::FloodedPool)) ==
            "Flooded pool-boiling evaporator: pool-boiling below the liquid level, vapor space above.",
        "wetted help is pinned");
  const std::array<std::array<double, 3>, 2> bounds{{{0.0, 0.0, 0.0},
                                                     {0.010, 0.020, 0.030}}};
  {
    // E14 (D-E14-18): an import that left no plate geometry names the reason on every run
    // surface; no import (or a live plate) keeps the plain no-mesh wording.
    cryo::app::AppState noImport;
    check(noPlateTooltip(noImport) == "Load a mesh first" &&
              noPlateLoadMapNote(noImport) ==
                  "No mesh loaded \xE2\x80\x94 editing on a default 60 \xC3\x97 60 mm footprint.",
          "no import keeps the plain no-mesh tooltip and load-map line");
    cryo::app::AppState emptied;
    emptied.plate.rawImport = std::make_shared<const cryo::TriangleMesh>();  // import, no plate mesh
    const std::string reason = emptied.emptyPlateImportReason();
    check(!reason.empty() && noPlateTooltip(emptied) == reason &&
              noPlateLoadMapNote(emptied) ==
                  reason + " Editing on a default 60 \xC3\x97 60 mm footprint.",
          "an import with every component hidden or tagged shows the app's reason instead");
    // The Geometry card's line and the channels card's hint follow the same rule; each keeps its
    // own plain wording byte-for-byte when there is no import.
    check(noPlateGeometryHint(noImport) ==
                  "No mesh loaded. Import an STL (base at z-min carries the heat load)." &&
              noPlateChannelsHint(noImport) ==
                  "Load a mesh to designate ports and run the per-channel march.",
          "no import keeps the Geometry and channels cards' plain no-mesh wording");
    check(noPlateGeometryHint(emptied) == reason && noPlateChannelsHint(emptied) == reason,
          "an import with every component hidden or tagged shows the app's reason on both");
  }
  check(estimateGridCells(bounds, 0.001) == std::optional<double>(6000.0) &&
            formatGridCells(6000.0) == "6 k" && fromGs(5.0) == 0.005,
        "grid and display-unit helpers are pinned");
  // E19 no-cap: with no key the caller passes the structural ceiling for both caps, so no note at
  // 12M or 6e8 cells; only a grid past the ceiling gets the total note.
  {
    constexpr int64_t kStructural = cryo::plate::MAX_STRUCTURAL_CELLS;
    check(!gridCellCapNote(12'000'000, kStructural, kStructural).has_value() &&
              !gridCellCapNote(6e8, kStructural, kStructural).has_value() &&
              gridCellCapNote(static_cast<double>(kStructural) + 1.0, kStructural, kStructural) ==
                  std::optional<std::string>(" — exceeds the total-grid solver cap"),
          "grid cap notes: no key means no note below the structural ceiling");
  }
  // D-V4-2: an explicit total cap moves the total-grid threshold.
  check(!gridCellCapNote(10'000'001, 12'000'000, cryo::plate::MAX_STRUCTURAL_CELLS).has_value() &&
            gridCellCapNote(12'000'001, 12'000'000, cryo::plate::MAX_STRUCTURAL_CELLS) ==
                std::optional<std::string>(" — exceeds the total-grid solver cap"),
        "grid cap note honors an explicit total cap (mirror of platePanelModel.test.ts)");
  // D-V4-7 (review MINOR-1): the solid branch tracks the ACTIVE solid cap — a raised cap does not
  // over-warn, a lowered cap fires below the grid, and a total breach still wins.
  check(!gridCellCapNote(700'000, 2'500'000, 2'000'000).has_value() &&
            gridCellCapNote(500'000, 2'500'000, 100'000) ==
                std::optional<std::string>(" — may exceed the solid-cell solver cap") &&
            gridCellCapNote(2'500'001, 2'500'000, 8'000'000) ==
                std::optional<std::string>(" — exceeds the total-grid solver cap"),
        "grid cap note honors the active solid cap (mirror of platePanelModel.test.ts)");
  // E19 no-cap: the run memory is the engine's Uniform estimate (uniformHostBytes), not 64 B/cell.
  check(formatRunMemory(1'000'000, 0) == "0.1 GB" && formatRunMemory(10'000'000, 5'000'000) == "1.6 GB" &&
            formatRunMemory(0, 0) == "0.1 GB",
        "run memory is the Uniform estimate (64 MiB + 24 B per cell + 256 B per solid cell): " +
            formatRunMemory(10'000'000, 5'000'000));
  // E19 no-cap: the voxel hint's memory note, against the budget, with S = T as the upper bound.
  // 1e8 cells: 67,108,864 + 24e8 + 256e8 = 28,067,108,864 B.
  check(gridMemoryNote(1e8, 1'000'000'000) ==
            std::optional<std::string>(" — may need more memory than this machine can give a run "
                                       "(up to about 28.1 GB of 1.0 GB)"),
        "memory note: over the budget it names the estimate and the budget:" +
            gridMemoryNote(1e8, 1'000'000'000).value_or(" (none)"));
  check(!gridMemoryNote(1e3, 1'000'000'000'000).has_value(), "memory note: none under the budget");
  check(!gridMemoryNote(1e8, std::nullopt).has_value() && !gridMemoryNote(1e3, std::nullopt).has_value(),
        "memory note: none when no budget is set");
  check(!gridMemoryNote(1e8, 28'067'108'864).has_value() &&
            gridMemoryNote(1e8, 28'067'108'863).has_value(),
        "memory note: an estimate equal to the budget fits; one byte over does not");
  check(!gridMemoryNote(static_cast<double>(cryo::plate::MAX_STRUCTURAL_CELLS) + 1.0, 1).has_value(),
        "memory note: none past the structural ceiling (the cap note speaks there)");

  // ==========================================================================================
  // E5β responsive row packing — pins of the ACTUAL defect scenario (Gate-β review ui NOTE-1
  // upgrade: the user-reported R″-cell clip, not tautologies). Cell widths are built through
  // plateRowCellWidth from kLoadMapFieldWidthPx (the constant every plateNumberField call
  // site shares) + representative DejaVu-13px text widths at uiScale 1: labels x/y/w/d ≈ 8,
  // R″ ≈ 16; suffixes mm ≈ 20, K·mm²/W ≈ 56; ItemSpacing.x = 10, suffix gap = 6. The wrap
  // INDICES are exact for any text widths in the same regime (±10 px moves no break), and the
  // reachability inequalities below are what make the R″ cell un-clippable.
  // ==========================================================================================
  {
    const float spacing = 10.0f;
    const float geomCell =
        plateRowCellWidth(8.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 20.0f);  // x/y/w/d + "mm"
    const float rCell =
        plateRowCellWidth(16.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 56.0f);  // R″ + "K·mm²/W"
    check(geomCell == 108.0f && rCell == 152.0f,
          "geometry-row cell widths compose from the shared kLoadMapFieldWidthPx constant");

    // The defect: laid on ONE line (the pre-fix layout) the row needs 624 px — far beyond both
    // panel widths, so "d" clipped and R″ was off-screen (the user-reported E5α bug).
    const float singleLine = geomCell * 4.0f + rCell + spacing * 4.0f;
    check(singleLine == 624.0f && singleLine > 400.0f && singleLine > 340.0f,
          "defect magnitude: the unwrapped x/y/w/d+R2 row cannot fit either panel width");

    // NARROW panel (340·us): wrap happens BEFORE the cell that would clip — w wraps to line 1,
    // R2 to line 2 — and every line's extent stays inside the panel.
    const std::vector<float> row = {geomCell, geomCell, geomCell, geomCell, rCell};
    check(plateRowWrapPlan(340.0f, spacing, row) == std::vector<int>({0, 0, 1, 1, 2}),
          "340us panel: x,y | w,d | R2 — wraps before the would-clip cells");
    // WIDE panel (400·us): three cells fit per line; d and R2 wrap together to line 1.
    check(plateRowWrapPlan(400.0f, spacing, row) == std::vector<int>({0, 0, 0, 1, 1}),
          "400us panel: x,y,w | d,R2 — wraps before the would-clip cell");

    // Reachability (the load-bearing inequality behind 'R2 cell reachable at all widths'):
    // every real cell — geometry, R2, the widest TEC cell ("modules", suffix-less) and the
    // widest calculator cell ("k IHS" + "W/(m·K)") — is narrower than the 340·us minimum
    // column, so a wrapped cell ALWAYS fits on its fresh line.
    const float tecWidest = plateRowCellWidth(52.0f, spacing, kLoadMapFieldWidthPx, 0.0f, 0.0f);
    const float calcWidest =
        plateRowCellWidth(34.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 52.0f);
    check(geomCell < 340.0f && rCell < 340.0f && tecWidest < 340.0f && calcWidest < 340.0f,
          "reachability: every loadmap cell is narrower than the 340us minimum column");

    // Loop-free oversize property: a single cell wider than the panel takes its own line ONCE
    // (one line index per cell, no spin/zero-width recursion) and the walk continues normally.
    check(plateRowWrapPlan(340.0f, spacing, {500.0f}) == std::vector<int>({0}),
          "oversized first cell: single line, no spin");
    check(plateRowWrapPlan(340.0f, spacing, {geomCell, 500.0f, geomCell}) ==
              std::vector<int>({0, 1, 2}),
          "oversized middle cell: own line once, following cell starts fresh");

    // Decision-primitive edges (kept from the original block: strict '<', exact fit stays).
    check(plateRowWrapBefore(100.0f, 100.5f) && !plateRowWrapBefore(100.0f, 100.0f),
          "wrap decision is strict: exact fit stays on the line");
  }

  // ==========================================================================================
  // E8β meshed-IHS wrap-aware rows — pins the ACTUAL new rows the loadmap editor draws (NOT
  // tautologies): (a) the IHS-block footprint row x/y/w/d + "t IHS", and (b) the per-source
  // relabel row x/y/w/d + TIM1 + TIM2 (a source fully inside the slab). Cell widths compose
  // from the shared kLoadMapFieldWidthPx constant + REPRESENTATIVE ESTIMATES of the DejaVu-13px
  // label/suffix widths at uiScale 1 (x/y/w/d ≈ 8, "t IHS" ≈ 34, "TIM1"/"TIM2" ≈ 30, "mm" ≈ 20,
  // "K·mm²/W" ≈ 56; spacing 10, suffix gap 6) — this model test is ImGui-FREE, so the
  // production CalcTextSize metrics are unavailable; the widths are authoring estimates, not
  // measurements (β review ui MINOR-4 honesty). The wrap-decision boundary is KNIFE-EDGE for
  // the 340·us 5-cell row: cell 2 wraps iff geomCell > 320/3 ≈ 106.67 px — only ~1.3 px below
  // the pinned 108, so the real UI's break MAY sit on the other side of the flip; the flip
  // itself is asserted explicitly below, and the reachability inequalities (every cell < the
  // 340·us minimum column) are what keep every cell un-clippable WHEREVER the break lands.
  // ==========================================================================================
  {
    const float spacing = 10.0f;
    const float geomCell =
        plateRowCellWidth(8.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 20.0f);  // x/y/w/d + "mm"
    const float tIhsCell =
        plateRowCellWidth(34.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 20.0f);  // "t IHS" + "mm"
    const float timCell =
        plateRowCellWidth(30.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 56.0f);  // "TIM1" + "K·mm²/W"
    check(geomCell == 108.0f && tIhsCell == 134.0f && timCell == 166.0f,
          "E8β: IHS/TIM cell widths compose from the shared kLoadMapFieldWidthPx constant");

    // (a) IHS-block footprint row: x, y, w, d, t IHS. Unwrapped it needs 606 px — past both
    // panels, so it MUST wrap. The wrap plan matches the established geom-row idiom.
    const std::vector<float> ihsRow = {geomCell, geomCell, geomCell, geomCell, tIhsCell};
    const float ihsSingleLine = geomCell * 4.0f + tIhsCell + spacing * 4.0f;
    check(ihsSingleLine == 606.0f && ihsSingleLine > 400.0f && ihsSingleLine > 340.0f,
          "E8β: the unwrapped IHS footprint row cannot fit either panel width");
    check(plateRowWrapPlan(340.0f, spacing, ihsRow) == std::vector<int>({0, 0, 1, 1, 2}),
          "340us panel: IHS footprint x,y | w,d | t — wraps before the would-clip cells");
    check(plateRowWrapPlan(400.0f, spacing, ihsRow) == std::vector<int>({0, 0, 0, 1, 1}),
          "400us panel: IHS footprint x,y,w | d,t — wraps before the would-clip cell");

    // (b) On-slab relabel row: x, y, w, d, TIM1, TIM2 (6 cells). The two wide split-TIM cells
    // wrap onto their own lines rather than clipping past the panel edge.
    const std::vector<float> timRow = {geomCell, geomCell, geomCell, geomCell, timCell, timCell};
    check(plateRowWrapPlan(340.0f, spacing, timRow) == std::vector<int>({0, 0, 1, 1, 2, 3}),
          "340us panel: relabel x,y | w,d | TIM1 | TIM2 — each wide TIM cell takes its own line");
    check(plateRowWrapPlan(400.0f, spacing, timRow) == std::vector<int>({0, 0, 0, 1, 1, 2}),
          "400us panel: relabel x,y,w | d,TIM1 | TIM2 — wraps before the would-clip cells");

    // Reachability: every new cell is narrower than the 340·us minimum column, so a wrapped cell
    // ALWAYS fits on its fresh line (no cell is ever clipped, at either panel width).
    check(tIhsCell < 340.0f && timCell < 340.0f,
          "E8β reachability: IHS thickness + split-TIM cells fit the 340us minimum column");

    // The explicit break-flip boundary (β review ui MINOR-4): for the 5-cell row at 340·us the
    // cell-2 decision is avail = 340 − (2·g + 2·spacing) < g ⇔ g > 320/3 ≈ 106.67 px. The pinned
    // geomCell = 108 sits ~1.3 px ABOVE the flip (wraps, {0,0,1,1,2}); one representative point
    // BELOW it (g = 106) packs three-up ({0,0,0,1,1}) — both sides asserted so the knife-edge
    // margin is visible in the test, not hidden behind a robustness claim.
    check(320.0f / 3.0f < geomCell && geomCell - 320.0f / 3.0f < 2.0f,
          "E8β boundary: the pinned geomCell sits ~1.3 px above the 340us cell-2 flip");
    check(plateRowWrapPlan(340.0f, spacing, {106.0f, 106.0f, 106.0f, 106.0f, tIhsCell}) ==
              std::vector<int>({0, 0, 0, 1, 1}),
          "E8β boundary: below the 320/3 flip the same row packs three-up (the other side)");
  }

  // ==========================================================================================
  // E13/P2 (D-E13-18) 3-D source-body ADVISORIES. Every sentence is byte-pinned and names the
  // engine code it predicts; the controls they sit under stay enabled (the disable-with-reason
  // class is retired), so a wrong prediction can never block authoring.
  // ==========================================================================================
  {
    const std::string em = "\xE2\x80\x94";  // U+2014
    // E14/M0: the head names BOTH supported bases — bodies solve under internal channels now.
    const std::string head =
        "3-D bodies solve on the plain uniform-h base and internal channels only " + em + " with ";

    cryo::SourceBodySpec die;
    die.id = "gpu-0";
    die.x = 0.012;
    die.y = 0.015;
    die.w = 0.016;
    die.d = 0.030;
    die.h = 0.002;
    die.power = 100;

    cryo::app::PlateLabState plate;
    check(!sourceBodyModeNote(plate).has_value(), "modeNote: no bodies ⇒ no note");
    plate.sourceBodies = {die};
    check(!sourceBodyModeNote(plate).has_value(),
          "modeNote: bodies on a plain uniform-h base ⇒ no note");

    // E14/M0 (D-E13-21, owner Q5): channels is NOT an arm any more — bodies solve under internal
    // channels, and the engine's SOURCE_BODY_MODE_UNSUPPORTED arm was lifted with it.
    plate.channels.enabled = true;
    check(!sourceBodyModeNote(plate).has_value(),
          "modeNote: E14/M0 — channels alone is no longer an arm (bodies solve under channels)");

    plate.ihsBlock = cryo::IhsBlockSpec{0.01, 0.01, 0.04, 0.04, 3.0};
    check(sourceBodyModeNote(plate) ==
              std::optional<std::string>(
                  head + "an IHS slab the solve refuses (SOURCE_BODY_MODE_UNSUPPORTED). Remove "
                         "the bodies, or turn an IHS slab off."),
          "modeNote: the IHS arm alone, byte-pinned (channels alongside it is silent)");

    cryo::HeatSourceRect tecRect;
    tecRect.x = 0.0;
    tecRect.y = 0.0;
    tecRect.w = 0.005;
    tecRect.d = 0.005;
    tecRect.power = 10;
    tecRect.tec = defaultTecStageSpec();
    plate.load.sources = {tecRect};
    plate.solveFor.enabled = true;
    plate.solveFor.label = "die";
    plate.wettedMode = cryo::WettedMode::FloodedPool;
    check(sourceBodyModeNote(plate) ==
              std::optional<std::string>(
                  head + "an IHS slab, a TEC stage, solve-for and a flooded pool the "
                         "solve refuses (SOURCE_BODY_MODE_UNSUPPORTED). Remove the bodies, or "
                         "turn an IHS slab, a TEC stage, solve-for and a flooded pool off."),
          "modeNote: four arms in the FIXED order, ', ' then a final ' and ' (channels dropped)");
    plate.wettedMode = cryo::WettedMode::Bath;
    check(sourceBodyModeNote(plate).has_value() &&
              sourceBodyModeNote(plate)->find("and a bath the solve refuses") != std::string::npos,
          "modeNote: the bath arm replaces the flooded-pool arm");
    // solve-for with an EMPTY label is not an arm (nothing is designated).
    plate.solveFor.label.clear();
    check(sourceBodyModeNote(plate).has_value() &&
              sourceBodyModeNote(plate)->find("solve-for") == std::string::npos,
          "modeNote: solve-for without a designated label is not an arm");
  }
  {
    cryo::SourceBodySpec die;
    die.id = "gpu-0";
    die.x = 0.012;
    die.y = 0.015;
    die.w = 0.016;
    die.d = 0.030;
    die.h = 0.002;
    const std::string em = "\xE2\x80\x94";

    // Rect overlap: touching edges are SEPARATE (the engine's own `<=` test).
    cryo::HeatSourceRect flush;
    flush.x = 0.028;  // die spans x ∈ [0.012, 0.028]
    flush.y = 0.015;
    flush.w = 0.010;
    flush.d = 0.010;
    flush.power = 50;
    check(!sourceBodyRectOverlapNote(die, {flush}).has_value(),
          "rectOverlapNote: a rect flush against the die edge is separate");
    cryo::HeatSourceRect over = flush;
    over.x = 0.020;
    over.label = "CCD1";
    check(sourceBodyRectOverlapNote(die, {over}) ==
              std::optional<std::string>("Body \"gpu-0\" overlaps heat source \"CCD1\" " + em +
                                         " the solve refuses (SOURCE_BODY_RECT_OVERLAP). Move one "
                                         "of them."),
          "rectOverlapNote: byte-pinned, names the rect label");
    cryo::HeatSourceRect anonymous = over;
    anonymous.label.reset();
    check(sourceBodyRectOverlapNote(die, {anonymous}).has_value() &&
              sourceBodyRectOverlapNote(die, {anonymous})->find("\"unnamed\"") !=
                  std::string::npos,
          "rectOverlapNote: an unlabeled rect falls back to \"unnamed\" (the engine's word)");
    cryo::HeatSourceRect degenerate = over;
    degenerate.w = 0.0;
    check(!sourceBodyRectOverlapNote(die, {degenerate}).has_value(),
          "rectOverlapNote: a degenerate rect is skipped, exactly as the engine skips it");
    auto topLoad = over;
    topLoad.face = cryo::LoadFaceDir::PosZ;
    auto component = die;
    component.component = 1;
    check(!sourceBodyRectOverlapNote(die, {topLoad}) &&
              !sourceBodyRectOverlapNote(component, {over}),
          "overlap advisory does not invent opposite-face or component-bbox refusals");

    // Body-vs-body overlap: only the LATER body is flagged.
    cryo::SourceBodySpec later = die;
    later.id = "gpu-1";
    later.x = 0.020;
    const std::vector<cryo::SourceBodySpec> pair{die, later};
    check(!sourceBodyOverlapNote(pair, 0).has_value(),
          "overlapNote: the earlier body keeps its cells and is not flagged");
    check(sourceBodyOverlapNote(pair, 1) ==
              std::optional<std::string>("Body \"gpu-1\" overlaps \"gpu-0\" " + em +
                                         " the later body is not placed and its power is dropped "
                                         "(SOURCE_BODY_OVERLAP)."),
          "overlapNote: byte-pinned on the later body");
    cryo::SourceBodySpec tiled = die;
    tiled.id = "gpu-1";
    tiled.x = 0.028;  // flush, not overlapping
    check(!sourceBodyOverlapNote({die, tiled}, 1).has_value(),
          "overlapNote: two dies flush side by side are separate");
    check(!sourceBodyOverlapNote({component, later}, 1) &&
              !sourceBodyOverlapNote({later, component}, 1),
          "component outlines require actual occupied-cell overlap, not an XY bbox advisory");

    // Thin: 2 mm at dx 1 mm is exactly two layers (fine); 1.5 mm is not.
    check(!sourceBodyThinNote(die, 0.001).has_value(),
          "thinNote: 2 mm at a 1 mm voxel is exactly 2 layers ⇒ no note");
    cryo::SourceBodySpec thin = die;
    thin.h = 0.0015;
    check(sourceBodyThinNote(thin, 0.001) ==
              std::optional<std::string>(
                  "Body \"gpu-0\" is under 2 voxel layers tall at the current voxel size " + em +
                  " through-thickness under-resolved (SOURCE_BODY_TOO_THIN). Raise h or lower the "
                  "voxel size."),
          "thinNote: 1.5 mm at a 1 mm voxel is byte-pinned");
    check(!sourceBodyThinNote(thin, 0.0).has_value(),
          "thinNote: no voxel size ⇒ nothing to say");

    // Duplicate ids.
    cryo::SourceBodySpec twin = die;
    check(sourceBodyDuplicateIdNote({die, twin}, 1) ==
              std::optional<std::string>("Two bodies share the id \"gpu-0\" " + em +
                                         " interfaces bind by id, so only the first receives one. "
                                         "Rename one."),
          "duplicateIdNote: byte-pinned");
    check(sourceBodyDuplicateIdNote({die, twin}, 0).has_value(),
          "duplicateIdNote: both rows carry the note (either one can be renamed)");
    check(!sourceBodyDuplicateIdNote({die, later}, 1).has_value(),
          "duplicateIdNote: distinct ids are silent");

    // Half-specified TIM.
    cryo::app::BodyInterfaceView view;
    view.present = true;
    view.resistance = 5;
    view.halfSpecified = true;
    check(sourceBodyTimHalfNote(view) ==
              std::optional<std::string>(
                  "This interface names a TIM thickness or k but not both " + em +
                  " the engine ignores the TIM layer (SOURCE_BODY_TIM_IGNORED). Set both or turn "
                  "the TIM layer off."),
          "timHalfNote: byte-pinned");
    view.halfSpecified = false;
    check(!sourceBodyTimHalfNote(view).has_value(),
          "timHalfNote: a complete (or absent) TIM layer is silent");
  }
  {
    // E13/P2 wrap plans for the two NEW body rows the editor draws. Same authoring-estimate
    // metrics as the E8β block above (ImGui-free test): x/y/w/d/h ≈ 8 px, "mm" ≈ 20, "R″" ≈ 14,
    // "K·mm²/W" ≈ 56, "t TIM" ≈ 34, "k TIM" ≈ 30, "W/(m·K)" ≈ 56; spacing 10, suffix gap 6.
    const float spacing = 10.0f;
    const float geomCell = plateRowCellWidth(8.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 20.0f);
    const float hCell = plateRowCellWidth(8.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 20.0f);
    const float rCell = plateRowCellWidth(14.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 56.0f);
    const float tTimCell = plateRowCellWidth(34.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 20.0f);
    const float kTimCell = plateRowCellWidth(30.0f, spacing, kLoadMapFieldWidthPx, 6.0f, 56.0f);
    check(geomCell == 108.0f && hCell == 108.0f && rCell == 150.0f && tTimCell == 134.0f &&
              kTimCell == 166.0f,
          "E13: body cell widths compose from the shared kLoadMapFieldWidthPx constant");

    // (a) The body geometry row: x, y, w, d, h (the height rides the size line).
    const std::vector<float> geomRow = {geomCell, geomCell, geomCell, geomCell, hCell};
    check(plateRowWrapPlan(340.0f, spacing, geomRow) == std::vector<int>({0, 0, 1, 1, 2}),
          "340us panel: body x,y | w,d | h");
    check(plateRowWrapPlan(400.0f, spacing, geomRow) == std::vector<int>({0, 0, 0, 1, 1}),
          "400us panel: body x,y,w | d,h");

    // (b) The body interface row: R″, t TIM, k TIM — the widest new cell still fits a fresh line.
    const std::vector<float> itfRow = {rCell, tTimCell, kTimCell};
    check(plateRowWrapPlan(340.0f, spacing, itfRow) == std::vector<int>({0, 0, 1}),
          "340us panel: body R2, t TIM | k TIM");
    check(plateRowWrapPlan(400.0f, spacing, itfRow) == std::vector<int>({0, 0, 1}),
          "400us panel: body R2, t TIM | k TIM (same break)");
    check(hCell < 340.0f && tTimCell < 340.0f && kTimCell < 340.0f,
          "E13 reachability: every new body cell fits the 340us minimum column");
  }

  // E5β: the stack-calculator view-model defaults cross-pinned against the gated table —
  // ContactStackCalcState spells defaultIhs() as literals to keep plate_lab_view_model.hpp
  // cryo_plate-include-free; this pin makes a one-sided default drift fail here.
  {
    const ContactStackCalcState calcDefaults;
    const cryo::plate::IhsSpec ihs = cryo::plate::defaultIhs();
    check(calcDefaults.ihsThicknessMm == ihs.thicknessMm &&
              calcDefaults.ihsKWmK == ihs.kWmK,
          "stack-calc IHS defaults == cryo::plate::defaultIhs()");
    check(cryo::plate::contactMaterialById(calcDefaults.tim1Id) != nullptr &&
              cryo::plate::contactMaterialById(calcDefaults.tim2Id) != nullptr,
          "stack-calc default TIM ids exist in the gated table");
  }

  cryo::app::MeshImportSettings settings;
  check(meshImportControlsDisabled(false, settings), "default settings without import disable");
  check(!savedMeshImportHint(false, settings).has_value(), "default settings have no saved hint");
  MeshImportIntent sameFace;
  sameFace.loadFace = LoadFace::NegZ;
  check(!reduceMeshImportIntent(settings, sameFace).changed, "same load face is a no-op");
  MeshImportIntent face;
  face.loadFace = LoadFace::NegY;
  auto geometry = reduceMeshImportIntent(settings, face);
  check(geometry.changed && geometry.next.loadFace == LoadFace::NegY,
        "load-face change is reduced once");
  MeshImportIntent sameCenter;
  sameCenter.center = false;
  check(!reduceMeshImportIntent(settings, sameCenter).changed, "same center is a no-op");
  MeshImportIntent hide;
  hide.bodyVisibility = BodyVisibilityIntent{2, false};
  geometry = reduceMeshImportIntent(settings, hide);
  check(geometry.changed && geometry.next.hiddenBodies == std::vector<int>{2},
        "hide body appends its stable index");
  check(!reduceMeshImportIntent(geometry.next, hide).changed, "hiding hidden body is a no-op");
  MeshImportIntent show;
  show.bodyVisibility = BodyVisibilityIntent{2, true};
  check(reduceMeshImportIntent(geometry.next, show).next.hiddenBodies.empty(),
        "show body removes its index");
  settings.hiddenBodies = {1, 1, 4};
  show.bodyVisibility = BodyVisibilityIntent{1, true};
  geometry = reduceMeshImportIntent(settings, show);
  check(geometry.changed && geometry.next.hiddenBodies == std::vector<int>{4},
        "show body removes every duplicate hidden index");
  settings.loadFace = LoadFace::NegY;
  settings.center = true;
  settings.hiddenBodies = {1, 3};
  check(savedMeshImportHint(false, settings) ==
            std::optional<std::string>("Saved import settings (face -y, centered, 2 hidden bodies) will apply when you re-import the STL."),
        "saved-settings hint is byte-pinned");

  cryo::TriangleMesh body;
  body.positions = {0.0f, 0.0f, 0.0f, 0.001f, 0.0f, 0.0f,
                    0.0f, 0.002f, 0.003f};
  const std::vector<cryo::TriangleMesh> bodies{body, body};
  std::shared_ptr<const cryo::TriangleMesh> raw =
      std::make_shared<const cryo::TriangleMesh>(body);
  PlateBodyPresentationCache bodyCache;
  cryo::app::MeshImportSettings bodySettings;
  const auto& firstBodyRows =
      presentPlateBodyRowsCached(bodyCache, raw, bodies, bodySettings);
  const std::string bodyDetail = "1 tris \xC2\xB7 1 mm \xC3\x97 2 mm \xC3\x97 3 mm";
  check(firstBodyRows.size() == 2 && firstBodyRows[0].label == "Body 1" &&
            firstBodyRows[0].visible && firstBodyRows[0].detail == bodyDetail &&
            bodyCache.generation == 1,
        "body metadata cache formats triangle count and bounds once");
  (void)presentPlateBodyRowsCached(bodyCache, raw, bodies, bodySettings);
  check(bodyCache.generation == 1, "unchanged body owner/settings reuse cached metadata");
  raw = std::make_shared<const cryo::TriangleMesh>(body);
  (void)presentPlateBodyRowsCached(bodyCache, raw, bodies, bodySettings);
  check(bodyCache.generation == 2,
        "new raw-import ownership rebuilds metadata even with identical settings");
  bodySettings.hiddenBodies = {1};
  const auto& hiddenBodyRows =
      presentPlateBodyRowsCached(bodyCache, raw, bodies, bodySettings);
  check(bodyCache.generation == 3 && !hiddenBodyRows[1].visible,
        "visibility settings rebuild the cached body presentation");
  std::weak_ptr<const cryo::TriangleMesh> rawLifetime = raw;
  raw.reset();
  check(rawLifetime.expired() && bodyCache.rawOwner.expired(),
        "body metadata cache does not retain imported geometry");
  const std::shared_ptr<const cryo::TriangleMesh> noRaw;
  check(presentPlateBodyRowsCached(bodyCache, noRaw, bodies, bodySettings).empty() &&
            !bodyCache.keyed,
        "clearing an import clears body presentation rows");

  cryo::app::PlateLabState plate;
  plate.material = {"Copper", 390};
  auto current = plateControlSnapshot(plate);
  PlateControlIntent same;
  same.materialKind = PlateMaterialKind::Copper;
  same.tcoolantMode = TcoolantMode::FromCycle;
  same.wettedMode = cryo::WettedMode::InternalChannels;
  same.channelsEnabled = false;
  same.channelsSource = ChannelsSource::FromCycle;
  same.channelsCorrelation = cryo::BoilingCorrelation::GungorWinterton;
  same.ports = current.ports;
  auto controls = reducePlateControlIntent(current, same);
  check(!controls.changed && !controls.structureChanged,
        "selecting every current control value is a semantic no-op");

  PlateControlIntent structural;
  structural.materialKind = PlateMaterialKind::Custom;
  structural.tcoolantMode = TcoolantMode::Manual;
  structural.wettedMode = cryo::WettedMode::FloodedPool;
  structural.channelsEnabled = true;
  structural.channelsSource = ChannelsSource::Manual;
  controls = reducePlateControlIntent(current, structural);
  check(controls.changed && controls.structureChanged &&
            controls.next.material.name == "Custom" && controls.next.material.k == 390 &&
            controls.next.tcoolantMode == TcoolantMode::Manual &&
            controls.next.wettedMode == cryo::WettedMode::FloodedPool &&
            controls.next.channelsEnabled && controls.next.channelsSource == ChannelsSource::Manual,
        "one structural transaction reduces all requested values");
  applyPlateControlSnapshot(plate, controls.next);
  check(plate.material.name == "Custom" && plate.tcoolantMode == TcoolantMode::Manual &&
            plate.wettedMode == cryo::WettedMode::FloodedPool && plate.channels.enabled,
        "control snapshot applies without store-side policy");

  current = plateControlSnapshot(plate);
  PlateControlIntent correlation;
  correlation.channelsCorrelation = cryo::BoilingCorrelation::Kandlikar;
  controls = reducePlateControlIntent(current, correlation);
  check(controls.changed && !controls.structureChanged &&
            controls.next.correlation == cryo::BoilingCorrelation::Kandlikar,
        "correlation changes value without remounting fields");

  cryo::PortBox box;
  box.min = {0.0, 1.0, 2.0};
  box.max = {3.0, 4.0, 5.0};
  const std::string boxReadout = portReadout(cryo::PortRegion(box));
  check(boxReadout ==
            "box (0 mm, 1,000 mm, 2,000 mm) → (3,000 mm, 4,000 mm, 5,000 mm)",
        "port readout is pinned: " + boxReadout);
  PlateControlIntent ports;
  ports.ports = PlatePortSelection{cryo::PortRegion(box), std::nullopt};
  controls = reducePlateControlIntent(current, ports);
  check(controls.changed && !controls.structureChanged, "port selection is a value transition");
  check(!reducePlateControlIntent(controls.next, ports).changed,
        "repeated auto-proposed ports are a no-op");

  cryo::app::PlateChannelsUI channelValues;
  channelValues.refrigerantManual = "R134a";
  PlateChannelsValuePatch sameValues;
  sameValues.refrigerantManual.emplace("R134a");
  sameValues.mdotManual = channelValues.mdotManual;
  sameValues.inletPressureManual = channelValues.inletPressureManual;
  sameValues.inletQualityManual = channelValues.inletQualityManual;
  auto valueTransition = reducePlateChannelsValuePatch(channelValues, sameValues);
  check(!valueTransition.changed,
        "equal parsed and normalized channel leaf values are a semantic no-op");

  PlateChannelsValuePatch changedValues;
  changedValues.refrigerantManual.emplace("R290");
  changedValues.mdotManual = 0.123;
  valueTransition = reducePlateChannelsValuePatch(channelValues, changedValues);
  check(valueTransition.changed && valueTransition.next.refrigerantManual == "R290" &&
            valueTransition.next.mdotManual == 0.123 &&
            channelValues.refrigerantManual == "R134a" && channelValues.mdotManual != 0.123,
        "channel leaf reducer publishes a changed copy without mutating its input");

  cryo::app::PlateChannelsUI channelState;
  auto channelView = channelsCardPresentation(cryo::WettedMode::InternalChannels, channelState,
                                              false, false);
  check(!channelView.isFlooded && channelView.showMissingMeshHint &&
            !channelView.showChannelMarchFields && !channelView.canAutoPropose,
        "disabled channel card presentation is pure");
  channelState.enabled = true;
  channelView = channelsCardPresentation(cryo::WettedMode::InternalChannels, channelState,
                                         true, false);
  check(channelView.showChannelMarchFields && channelView.showSourceMissingHint &&
            channelView.canAutoPropose && !channelView.canClearPorts &&
            channelView.showPortsIncompleteWarning,
        "enabled incomplete channel presentation is pure");
  channelView = channelsCardPresentation(cryo::WettedMode::FloodedPool, channelState,
                                         false, true);
  check(channelView.isFlooded && !channelView.showMissingMeshHint &&
            !channelView.showChannelMarchFields,
        "flooded presentation bypasses the channel march");

  // E7δ: bath, like flooded, bypasses the per-channel march UI even with channels.enabled.
  cryo::app::PlateChannelsUI bathState;
  bathState.enabled = true;
  auto bathView = channelsCardPresentation(cryo::WettedMode::Bath, bathState, false, false);
  check(bathView.isBath && !bathView.isFlooded && !bathView.showChannelMarchFields &&
            !bathView.showMissingMeshHint && !bathView.showPortsIncompleteWarning,
        "bath presentation bypasses the channel march (E7δ)");
  check(std::string(wettedHelp(cryo::WettedMode::Bath)) ==
            "Bath: coolant poured into a sealed interior pot cavity (LN2 pool boiling / dry-ice "
            "natural convection).",
        "bath wetted help is pinned (E7δ)");
  check(defaultPouredValue(false) == 1e-5 && defaultPouredValue(true) == 0.006,
        "bath poured defaults per basis (E7δ)");

  // The renderer/store adapter calls setMeshImport only for `changed`; prove the no-op path
  // preserves a solved result and input revision rather than re-deriving the import.
  cryo::app::AppState state;
  state.plate.meshImport = {};
  state.plate.result = std::make_shared<cryo::PlateSimResult>();
  const auto resultOwner = state.plate.result;
  const std::uint64_t revision = state.plateInputRevision;
  const auto noOp = reduceMeshImportIntent(state.plate.meshImport, sameFace);
  if (noOp.changed) state.setMeshImport(noOp.next);
  check(state.plate.result == resultOwner && state.plateInputRevision == revision,
        "same load-face adapter path preserves result and revision");

  state.plate.channels.correlation = cryo::BoilingCorrelation::GungorWinterton;
  PlateControlIntent sameCorrelation;
  sameCorrelation.channelsCorrelation = cryo::BoilingCorrelation::GungorWinterton;
  auto controlNoOp =
      reducePlateControlIntent(plateControlSnapshot(state.plate), sameCorrelation);
  if (controlNoOp.changed) {
    applyPlateControlSnapshot(state.plate, controlNoOp.next);
    state.markPlateInputChanged();
  }
  check(state.plate.result == resultOwner && state.plateInputRevision == revision,
        "same correlation adapter path preserves result and revision");

  state.plate.channels.refrigerantManual = "R134a";
  PlateChannelsValuePatch sameChannelValues;
  sameChannelValues.refrigerantManual.emplace("R134a");
  sameChannelValues.mdotManual = state.plate.channels.mdotManual;
  auto channelNoOp =
      reducePlateChannelsValuePatch(state.plate.channels, sameChannelValues);
  if (channelNoOp.changed) {
    state.plate.channels = std::move(channelNoOp.next);
    state.markPlateInputChanged();
  }
  check(state.plate.result == resultOwner && state.plateInputRevision == revision,
        "same parsed/trimmed channel adapter path preserves result and revision");

  PlateControlIntent oneTransaction;
  oneTransaction.tcoolantMode = TcoolantMode::Manual;
  oneTransaction.channelsEnabled = true;
  const auto controlChange =
      reducePlateControlIntent(plateControlSnapshot(state.plate), oneTransaction);
  if (controlChange.changed) {
    applyPlateControlSnapshot(state.plate, controlChange.next);
    state.markPlateInputChanged();
  }
  check(state.plateInputRevision == revision + 1 &&
            state.plate.tcoolantMode == TcoolantMode::Manual && state.plate.channels.enabled,
        "multiple controls publish as one input revision");

  // ---- E7β/ε Plate-Lab control additions (mirror platePanelModel.test.ts) ----
  // BATH_SELECTIONS carries the ε dielectric + water rows; the (family, fluid) lookup resolves
  // each fluid to its OWN label (the regress#5 seam).
  check(bathSelections().size() == 4 &&
            std::string(bathSelections()[2].fluid) == "Water" &&
            std::string(bathSelections()[2].label) == "Water bath" &&
            std::string(bathSelections()[3].fluid) == "Novec649" &&
            std::string(bathSelections()[3].label) == "Novec 649 bath",
        "bathSelections carries the ε Water + Novec rows");
  check(bathSelectionLabel(cryo::BathFamily::NucleatePool, "Novec649") == "Novec 649 bath" &&
            bathSelectionLabel(cryo::BathFamily::NucleatePool, "Nitrogen") == "LN2 pot" &&
            bathSelectionLabel(cryo::BathFamily::NaturalConvection, "IPA") == "Dry-ice bath",
        "bathSelectionLabel resolves the (family, fluid) title");
  // ui#4 / regress#2: when the fluid is absent/unlisted the fallback is FAMILY-GENERIC, never a
  // fluid-specific guess — a Water/Novec nucleatePool bath must NOT be titled "LN2 pot".
  check(bathSelectionLabel(cryo::BathFamily::NucleatePool, "") == "Nucleate pool" &&
            bathSelectionLabel(cryo::BathFamily::NucleatePool, "FC72") == "Nucleate pool" &&
            bathSelectionLabel(cryo::BathFamily::NaturalConvection, "") == "Dry-ice bath",
        "bathSelectionLabel fallback is family-generic (never mislabels non-LN2 as LN2 pot)");
  // ui#3: the native TEC seed is pinned to the web tecDefaults.ts values {57,66,6.4,14.4,300,3};
  // a native-only edit fails loudly here instead of silently desyncing from the web copy.
  {
    const cryo::TecStageSpec seed = defaultTecStageSpec();
    check(seed.qMax == 57 && seed.dtMax == 66 && seed.iMax == 6.4 && seed.vMax == 14.4 &&
              seed.thRef == 300 && seed.current == 3 && !seed.modules.has_value(),
          "defaultTecStageSpec pinned to the web tecDefaults.ts seed (ui#3)");
  }

  // Single-phase presentation: sp fields shown, two-phase source fields hidden; no cycle hint.
  cryo::app::PlateChannelsUI spState;
  spState.enabled = true;
  spState.phase = cryo::ChannelPhase::SinglePhase;
  spState.source = cryo::app::ChannelsSource::FromCycle;
  auto spView = channelsCardPresentation(cryo::WettedMode::InternalChannels, spState, true, false);
  check(spView.isSinglePhase && spView.showChannelMarchFields && !spView.showTwoPhaseSourceFields &&
            !spView.showSourceMissingHint,
        "single-phase presentation shows sp fields, hides two-phase source (E7β)");

  // Supercritical presentation (integration Part 3): sc fields shown, two-phase source fields
  // hidden; no cycle hint. Mirror of the web platePanelModel.test.ts sc case.
  cryo::app::PlateChannelsUI scState;
  scState.enabled = true;
  scState.phase = cryo::ChannelPhase::Supercritical;
  scState.source = cryo::app::ChannelsSource::FromCycle;
  auto scView = channelsCardPresentation(cryo::WettedMode::InternalChannels, scState, true, false);
  check(scView.isSupercritical && !scView.isSinglePhase && scView.showChannelMarchFields &&
            !scView.showTwoPhaseSourceFields && !scView.showSourceMissingHint,
        "supercritical presentation shows sc fields, hides two-phase source (E7ζ)");

  // reducePlateChannelsValuePatch applies the supercritical phase too.
  cryo::app::PlateChannelsUI scPhaseState;
  PlateChannelsValuePatch scPhasePatch;
  scPhasePatch.phase = cryo::ChannelPhase::Supercritical;
  auto scPhaseT = reducePlateChannelsValuePatch(scPhaseState, scPhasePatch);
  check(scPhaseT.changed && scPhaseT.next.phase == cryo::ChannelPhase::Supercritical,
        "value patch applies the supercritical phase (E7ζ)");

  // reducePlateChannelsValuePatch applies phase + inletTemperature.
  cryo::app::PlateChannelsUI phaseState;
  PlateChannelsValuePatch phasePatch;
  phasePatch.phase = cryo::ChannelPhase::SinglePhase;
  phasePatch.inletTemperature = 293.15;
  auto phaseT = reducePlateChannelsValuePatch(phaseState, phasePatch);
  check(phaseT.changed && phaseT.next.phase == cryo::ChannelPhase::SinglePhase &&
            phaseT.next.inletTemperature == 293.15,
        "value patch applies phase + inletTemperature (E7β)");

  // ---- E15/M0 (D-E15-4): the coolant selector model + the fluid value patch ----
  {
    const std::vector<CoolantSelectorOption> options = coolantSelectorOptions();
    check(options.size() == 13 && options.front().label == "Water (R718)" &&
              !options.front().spec.has_value(),
          "coolant selector: Water first with an ABSENT spec (the shipped default)");
    bool megOk = false;
    for (const CoolantSelectorOption& o : options) {
      if (o.spec && o.spec->kind == cryo::CoolantFluidKind::Incomp && o.spec->name == "MEG") {
        megOk = o.spec->massFraction == std::optional<double>(kDefaultSolutionMassFraction) &&
                o.label == "MEG \xE2\x80\x94 ethylene glycol brine";
      }
    }
    check(megOk, "coolant selector: the MEG row carries the 30 % default fraction + its label");
    check(coolantSelectorLabel(std::nullopt) == "Water (R718)", "coolant label: absent ⇒ Water (R718)");
    check(coolantSelectorLabel(std::nullopt) == cryo::coolantLibrary().front().label,
          "coolant label: the UI default literal equals the registry's first entry (bath string parity)");
    cryo::CoolantFluidSpec meg;
    meg.kind = cryo::CoolantFluidKind::Incomp;
    meg.name = "MEG";
    meg.massFraction = 0.4;
    check(coolantSelectorLabel(meg) == "MEG \xE2\x80\x94 ethylene glycol brine",
          "coolant label: an INCOMP spec shows its registry label at any fraction");
    check(coolantTakesMassFraction(meg) && !coolantTakesMassFraction(std::nullopt),
          "coolant: the mass-fraction field mounts on a solution only");
    cryo::CoolantFluidSpec custom;
    custom.kind = cryo::CoolantFluidKind::Custom;
    custom.label = "shop brine";
    check(coolantSelectorLabel(custom) == "Custom: shop brine", "coolant label: Custom: <label>");
    custom.label.reset();
    check(coolantSelectorLabel(custom) == "Custom: unnamed fluid", "coolant label: unlabeled custom");
    check(coolantSelectorHint(std::nullopt) == "Subcooled water inlet; the die temperature rises above it.",
          "coolant hint: the Water line keeps the E7β text byte for byte");
    // The value patch: set, no-op on equal, clear back to the default.
    cryo::app::PlateChannelsUI fluidState;
    PlateChannelsValuePatch setFluid;
    setFluid.fluid.emplace(meg);
    auto fT = reducePlateChannelsValuePatch(fluidState, setFluid);
    check(fT.changed && fT.next.fluid == std::optional<cryo::CoolantFluidSpec>(meg),
          "value patch applies the coolant fluid (E15/M0)");
    check(!reducePlateChannelsValuePatch(fT.next, setFluid).changed,
          "value patch: an equal coolant fluid is a no-op");
    PlateChannelsValuePatch clearFluid;
    clearFluid.fluid.emplace(std::nullopt);
    auto cT = reducePlateChannelsValuePatch(fT.next, clearFluid);
    check(cT.changed && !cT.next.fluid.has_value(), "value patch clears the coolant fluid (Water)");
  }

  // bathPressureFloorNote flags below/near-floor pressures from the engine registry.
  check(bathPressureFloorNote("Water", 500.0).has_value() &&
            bathPressureFloorNote("Water", 800.0).has_value() &&
            !bathPressureFloorNote("Water", 5000.0).has_value() &&
            !bathPressureFloorNote("Nonesuch", 1.0).has_value(),
        "bathPressureFloorNote flags below/near, silent above / unregistered (E7ε)");

  // ---- E5γ solve-for-power picker labels (mirror plateInput.test.ts solveForSourceLabels) ----
  {
    cryo::LoadMap load;
    cryo::HeatSourceRect die;
    die.label = "die";
    cryo::HeatSourceRect noLabel;  // unlabeled ⇒ cannot be designated, omitted
    cryo::HeatSourceRect emptyLabel;
    emptyLabel.label = "";  // empty label ⇒ omitted
    cryo::HeatSourceRect dupe;
    dupe.label = "die";  // duplicate label is legal input, still listed (engine warns)
    load.sources = {die, noLabel, emptyLabel, dupe};
    check(solveForSourceLabels(load) == std::vector<std::string>{"die", "die"},
          "solveForSourceLabels lists labeled sources in order, omits unlabeled/empty, keeps dupes");
    check(solveForSourceLabels(cryo::LoadMap{}).empty(),
          "solveForSourceLabels is empty for a load with no designatable sources");
  }

  // E5γ solve-for header + "enable" toggle share ONE wrap-aware row (the chipSameLineWrap
  // idiom). γ-UI review MINOR-1 fix: pin the ACTUAL row as a wrap PLAN (the E5β idiom above),
  // not hardcoded-inequality tautologies. The toggle cell composes through the SHARED
  // plateRowCellWidth — the exact expression controls_panel.cpp passes to plateRowWrapBefore
  // ([checkbox square = frame height][SameLine gap]["enable" text] + ItemInnerSpacing.x
  // headroom) — with representative DejaVu-13px widths at uiScale 1 (the β regime): header
  // "Solve for power" ≈ 98, "enable" ≈ 44, frame height ≈ 20, ItemSpacing.x = 10, inner = 6.
  // The wrap INDICES are exact for any text widths in the same regime.
  {
    const float spacing = 10.0f;
    const float headerW = 98.0f;  // mutedText("Solve for power")
    const float toggleCell = plateRowCellWidth(20.0f, spacing, 44.0f, 6.0f, 0.0f);
    check(toggleCell == 80.0f,
          "solve-for toggle cell composes through the shared plateRowCellWidth expression");

    // The shipped layout: single-line extent 188 px fits BOTH panel widths, so the toggle stays
    // beside the header at 400·us AND the 340·us narrow panel — the evidence for "tested at
    // 340·us" is this plan, not an arithmetic identity.
    const std::vector<float> row = {headerW, toggleCell};
    check(headerW + spacing + toggleCell == 188.0f,
          "solve-for header+toggle single-line extent is 188 px in the representative regime");
    check(plateRowWrapPlan(340.0f, spacing, row) == std::vector<int>({0, 0}),
          "340us panel: the enable toggle stays beside the header (no wrap)");
    check(plateRowWrapPlan(400.0f, spacing, row) == std::vector<int>({0, 0}),
          "400us panel: the enable toggle stays beside the header (no wrap)");
    // Below the 188 px extent the toggle WRAPS to line 1 instead of clipping past the panel
    // edge (a form panel has no horizontal scrollbar).
    check(plateRowWrapPlan(180.0f, spacing, row) == std::vector<int>({0, 1}),
          "sub-extent panel: the enable toggle wraps below the header rather than clipping");
    // Reachability: each cell alone is far narrower than the 340·us minimum column, so a
    // wrapped cell always fits its fresh line. The oversized-cell no-spin property cannot be
    // hit by THIS two-cell row (cells and panel scale by the same uiScale) — it stays pinned
    // generically by the E5β block above.
    check(headerW < 340.0f && toggleCell < 340.0f,
          "reachability: both solve-for row cells are narrower than the 340us minimum column");
  }

  // E12β jet footprint policy. The target rect is PLATE-LOCAL (mesh-bbox-min origin), so a full
  // cover is {0,0,W,D}; the enable toggle seeds exactly that (E3's F-1 finding: on a symmetric rig
  // a proper sub-rect can leave the peak-flux face family untouched and the credit then moves
  // nothing — a full cover is the demo-safe seed). Without bounds nothing is invented.
  {
    using cryostudio::ui::defaultJetUi;
    using cryostudio::ui::jetCountFromField;
    using cryostudio::ui::jetFootprintNote;
    using cryostudio::ui::plateFootprintTarget;
    const std::optional<std::array<std::array<double, 3>, 2>> jetBounds =
        std::array<std::array<double, 3>, 2>{std::array<double, 3>{-0.03, -0.03, 0.0},
                                             std::array<double, 3>{0.03, 0.03, 0.008}};
    const cryo::FloodedJetTarget full = plateFootprintTarget(jetBounds);
    check(full.x == 0.0 && full.y == 0.0 && full.w == 0.06 && full.d == 0.06,
          "E12beta: the plate-covering target is {0,0,W,D} in plate-local metres");
    const cryo::FloodedJetTarget none = plateFootprintTarget(std::nullopt);
    check(none.w == 0.0 && none.d == 0.0,
          "E12beta: without mesh bounds no footprint is invented");

    const cryo::app::PlateJetUI seeded = defaultJetUi(jetBounds);
    // The seed IS the struct's own defaults — E1's reference array (N9 / d 1 mm / pitch 5 mm /
    // H 4 mm, inside the 6.2*d potential core) at 1 m/s — plus the covering footprint.
    check(seeded.jets == 9 && seeded.nozzleDiameter == 1e-3 && seeded.pitch == 5e-3 &&
              seeded.standoff == 4e-3 && seeded.drive == cryo::app::JetDrive::Velocity &&
              seeded.nozzleVelocity == 1.0 && !seeded.chfMultiplier.has_value() &&
              seeded.target.w == 0.06 && seeded.target.d == 0.06,
          "E12beta: the enable seed is the reference array over the whole plate footprint");

    check(jetCountFromField(1.0) == std::optional<int>(1) &&
              jetCountFromField(static_cast<double>(cryo::FLOODED_JET_COUNT_MAX)) ==
                  std::optional<int>(cryo::FLOODED_JET_COUNT_MAX),
          "E12beta: the jet-count field accepts both inclusive structural bounds");
    check(!jetCountFromField(0.0).has_value() && !jetCountFromField(1.5).has_value() &&
              !jetCountFromField(static_cast<double>(cryo::FLOODED_JET_COUNT_MAX) + 1.0)
                   .has_value() &&
              !jetCountFromField(std::numeric_limits<double>::quiet_NaN()).has_value() &&
              !jetCountFromField(std::numeric_limits<double>::infinity()).has_value(),
          "E12beta: the jet-count field rejects zero, fractions, overflow and non-finite values");

    check(!jetFootprintNote(full, jetBounds).has_value(),
          "E12beta: a covering footprint draws no advisory");
    check(jetFootprintNote(cryo::FloodedJetTarget{0.0, 0.0, 0.0, 0.06}, jetBounds).has_value(),
          "E12beta: a zero-extent footprint is called out (no face inside it)");
    check(jetFootprintNote(cryo::FloodedJetTarget{0.04, 0.0, 0.04, 0.06}, jetBounds).has_value(),
          "E12beta: a footprint reaching past the plate is called out");
    check(!jetFootprintNote(cryo::FloodedJetTarget{0.01, 0.01, 0.02, 0.02}, jetBounds).has_value(),
          "E12beta: an INTERIOR sub-rect is legal here — the envelope is the engine's, not the UI's");

    // E12ε F7: the note is an ADVISORY, not a gate — the panel keeps the array enabled and lets
    // the user save. So the loader has to give the SAME state back, or the advisory is a trap:
    // the user is told "the solve grants no jet credit", saves, reloads, and the whole array is
    // GONE. Before E12ε the readers rejected a zero-extent target and took the array with it.
    for (const cryo::FloodedJetTarget& warned :
         {cryo::FloodedJetTarget{0.0, 0.0, 0.0, 0.06}, cryo::FloodedJetTarget{0.0, 0.0, 0.0, 0.0},
          cryo::FloodedJetTarget{0.04, 0.0, 0.04, 0.06}}) {
      const std::optional<std::string> before = jetFootprintNote(warned, jetBounds);
      check(before.has_value(), "E12eps F7: the control state IS a warned one");
      cryo::app::AppState ui;
      ui.plate.wettedMode = cryo::WettedMode::FloodedPool;
      cryo::app::PlateJetUI authored = defaultJetUi(jetBounds);
      authored.target = warned;
      ui.plate.jet = authored;
      const std::string bytes = ui.serializeDesign();
      cryo::app::AppState back;
      const bool loaded = back.loadDesign(bytes).ok && back.plate.jet.has_value();
      check(loaded, "E12eps F7: a warning-only footprint reloads with the array intact");
      if (!loaded) continue;
      const cryo::FloodedJetTarget& after = back.plate.jet->target;
      check(after.x == warned.x && after.y == warned.y && after.w == warned.w &&
                after.d == warned.d,
            "E12eps F7: the authored footprint round-trips VERBATIM");
      check(jetFootprintNote(after, jetBounds) == before,
            "E12eps F7: the panel renders the IDENTICAL advisory after the reload");
      check(back.serializeDesign() == bytes,
            "E12eps F7: save→load→save is byte-identical (the state is a fixed point)");
    }
  }

  // E12γ (R7, corrected by the E12γ review — lens 4 finding 1) the from-cycle drive's AUTHORING
  // GATE. The selector may offer "From cycle" only while the run would actually route through
  // runCoupledPlate — the only place the drive is ever resolved. The gate carries the two
  // conjuncts of beginRunPlate's routing predicate a panel can answer at authoring time (a
  // cycle-linked source AND a resolved pool spec); the third (compileGraph still yields a spec)
  // keys the ADVISORY instead. Pure policy, so the rules are testable without ImGui.
  {
    using cryostudio::ui::jetFromCycleAvailability;
    using cryostudio::ui::jetFromCycleDriveNote;
    const auto linked = jetFromCycleAvailability(true, true);
    const auto unsolved = jetFromCycleAvailability(true, false);
    const auto manual = jetFromCycleAvailability(false, true);
    check(linked.enabled, "E12gamma: a cycle-linked pool with a RESOLVED spec ENABLES the drive");
    check(!manual.enabled, "E12gamma: a manual pool DISABLES it");
    check(!jetFromCycleAvailability(false, false).enabled,
          "E12gamma: …and so does a manual pool with nothing resolved");
    // The state the pre-review gate got wrong: cycle-linked, but no loop ever solved, so
    // effectiveFloodedSpec() is nullopt and beginRunPlate's coupled branch is not taken.
    check(!unsolved.enabled,
          "E12gamma: a cycle-linked pool whose loop is UNSOLVED also disables it (the routing "
          "predicate's second conjunct, missing from the original gate)");
    // Every tooltip is present and states the two modeling choices — a reader who cannot pick the
    // option still deserves to know what it would have done (the honesty grammar).
    for (const auto& a : {linked, unsolved, manual}) {
      check(!a.tooltip.empty(), "E12gamma: the drive tooltip is present in EVERY state");
      check(a.tooltip.find("LIQUID fraction only") != std::string::npos,
            "E12gamma: …and states the LIQUID-ONLY credit");
      check(a.tooltip.find("floor of 1") != std::string::npos,
            "E12gamma: …and the circulation ratio's direct-fed floor of 1");
      check(a.tooltip.find("x_in") != std::string::npos &&
                a.tooltip.find("ρf(P_pool)") != std::string::npos,
            "E12gamma: …and names the resolution's own quantities");
    }
    check(manual.tooltip != linked.tooltip && unsolved.tooltip != linked.tooltip &&
              unsolved.tooltip != manual.tooltip,
          "E12gamma: each disabled tooltip says a DIFFERENT why — three distinct sentences");
    check(manual.tooltip.find("no solved loop") != std::string::npos,
          "E12gamma: the manual-pool tooltip names the missing solved loop, not 'unavailable'");
    check(unsolved.tooltip.find("has not been solved yet") != std::string::npos,
          "E12gamma: the unsolved-loop tooltip names the missing SOLVE, not the missing link");

    // The advisories for the combinations the selector cannot prevent — a design that already
    // carries the drive, opened into each of them.
    const auto onManual = jetFromCycleDriveNote(cryo::app::JetDrive::FromCycle, false, true, false);
    const auto onUnsolved =
        jetFromCycleDriveNote(cryo::app::JetDrive::FromCycle, true, false, false);
    // The RESIDUAL conjunct the gate cannot carry: the loop WAS solved, the graph changed since,
    // and the run recompiles it. cycleResult survives incremental graph edits, so the pool spec
    // still resolves while compileGraph may not — the mismatch state lens 4 constructed, which
    // drew no advisory at all before this fix.
    const auto onStale = jetFromCycleDriveNote(cryo::app::JetDrive::FromCycle, true, true, true);
    check(onManual.has_value() && onUnsolved.has_value() && onStale.has_value(),
          "E12gamma: a from-cycle jet draws the pre-solve advisory in ALL THREE unresolved states");
    for (const auto& note : {onManual, onUnsolved, onStale}) {
      check(note->find("fromCycleUnresolved") != std::string::npos,
            "E12gamma: …each naming the engine reason the solve will report, not a UI paraphrase");
    }
    check(*onManual != *onUnsolved && *onManual != *onStale && *onUnsolved != *onStale,
          "E12gamma: …and each naming its OWN cause (three distinct sentences)");
    check(!jetFromCycleDriveNote(cryo::app::JetDrive::FromCycle, true, true, false).has_value(),
          "E12gamma: silent once the run will genuinely resolve");
    check(!jetFromCycleDriveNote(cryo::app::JetDrive::Velocity, false, false, true).has_value() &&
              !jetFromCycleDriveNote(cryo::app::JetDrive::VolumetricFlow, false, false, true)
                   .has_value(),
          "E12gamma: the other two drives never draw it (a manual pool is normal for them)");

    // The UI clamp and the design readers must quote the SAME range. NOTE (review lens 4 §5): the
    // shared constants are NOT the mechanism — native/libs/plate/src/design_lower.cpp:98, one of
    // the three readers, hardcodes `!(cr >= 1.0) || !(cr <= 10.0)` because R1 forbids a plate->app
    // include, so it cannot see kJetCirculationRatio{Min,Max} at all. What actually protects the
    // range is THIS value pin plus the readers' shared parity table, whose endpoint rows pin 1 and
    // 10 as ACCEPTED on every reader.
    check(cryo::app::kJetCirculationRatioMin == 1.0 && cryo::app::kJetCirculationRatioMax == 10.0,
          "E12gamma: the circulation-ratio field's clamp is the readers' closed range [1, 10]");
  }

  // ============================================================================================
  // E14 (D-E14-24) — the voxel-size advisor's OFFER CARD.
  //
  // The numbers come from cryo::app::recommendVoxelSize (pinned in its own ctest,
  // app::voxel_advisor, against the same 60 x 60 x 8 mm sample plate); what is pinned HERE is
  // the decision — when the card appears — and the exact strings it ships.
  // ============================================================================================
  {
    const std::array<std::array<double, 3>, 2> plateBounds{{{0.0, 0.0, 0.0},
                                                            {0.06, 0.06, 0.008}}};
    auto withBody = [&plateBounds](double bodyHeight) {
      cryo::app::PlateLabState plate;
      plate.meshBounds = plateBounds;
      plate.voxelSize = 1e-3;
      cryo::SourceBodySpec body;
      body.id = "gpu-1";
      body.x = 0.020;
      body.y = 0.015;
      body.w = 0.016;
      body.d = 0.030;
      body.h = bodyHeight;
      body.power = 100.0;
      plate.sourceBodies.push_back(body);
      return plate;
    };

    // ---- The offer itself, over a 0.7 mm die whose recommendation crosses the solid cap.
    // Every string below is REALIZED (first run 2026-09-26) and byte-pinned: this card is the
    // owner's Q6 sentence, and paraphrasing it is a product change, not a refactor.
    cryo::app::PlateLabState capCrossing = withBody(0.0007);
    capCrossing.maxSolidCells = 600'000;
    const VoxelAdvisorCard card = voxelAdvisorCard(capCrossing, 7, std::nullopt);
    check(card.visible, "E14 D-E14-24: an under-resolved body raises the offer card");
    check(card.question ==
              "The voxel size may be too coarse for this setup \xE2\x80\x94 adjust it to the "
              "smallest size recommended by the current data, 0.35 mm?",
          "E14 D-E14-24: the question is the owner's Q6 sentence with the number in it");
    check(card.detail ==
              "The smallest authored feature is source body \"gpu-1\", 0.7 mm across (height); "
              "two voxels through it needs 0.35 mm or finer.",
          "E14 D-E14-24: the detail line names the feature that forced it");
    check(card.projection ==
              "At 0.35 mm: grid \xE2\x89\x88 740 k cells, about 0.3 GB of memory, "
              "\xE2\x89\x88 688 k solid unknowns.",
          "E14 D-E14-24: the consequence is stated in the same breath (cells, memory, unknowns)");
    check(card.capLine ==
              std::optional<std::string>(
                  "That crosses the Solid cell cap by 88,344 cells (600,000 now). Raise the "
                  "Solid cell cap field below to run at 0.35 mm, or keep the current voxel "
                  "size."),
          "E14 D-E14-24: WHICH cap and BY HOW MUCH, with raising it offered as a second choice");
    check(card.applyLabel == "Use 0.35 mm" && card.dismissLabel == "Keep 1 mm",
          "E14 D-E14-24: two actions, both naming their value");
    check(card.applyVoxelSize == 3.5e-4,
          "E14 D-E14-24: the applied value is bit-identical to the printed one");

    // ---- A 0.8 mm die: same shape of offer, no cap crossing ----
    const VoxelAdvisorCard clean = voxelAdvisorCard(withBody(0.0008), 7, std::nullopt);
    check(clean.visible && !clean.capLine.has_value(),
          "E14 D-E14-24: an offer inside both caps ships no cap line");
    check(clean.projection ==
              "At 0.4 mm: grid \xE2\x89\x88 495 k cells, about 0.2 GB of memory, "
              "\xE2\x89\x88 456 k solid unknowns.",
          "E14 D-E14-24: the 0.4 mm projection (REALIZED; E19 no-cap: Uniform memory estimate): " +
              clean.projection);
    check(!clean.limitLine.has_value() && !card.limitLine.has_value(),
          "E19 no-cap: a projection under the structural limit ships no limit line");
    // E19 no-cap: no key, a 2 m cube at 0.4 mm saturates the projection past the structural limit.
    {
      cryo::app::PlateLabState huge = withBody(0.0008);
      huge.meshBounds = std::array<std::array<double, 3>, 2>{{{0.0, 0.0, 0.0}, {2.0, 2.0, 2.0}}};
      const VoxelAdvisorCard saturated = voxelAdvisorCard(huge, 7, std::nullopt);
      check(saturated.visible &&
                saturated.limitLine ==
                    std::optional<std::string>("That grid is past the solver's 2,147,483,647-cell limit.") &&
                !saturated.capLine.has_value(),
            "E19 no-cap: a saturated projection gets the structural-limit line and no cap line: " +
                saturated.limitLine.value_or("(none)") + " | " + saturated.projection);
      // Lead ruling 21: past the structural limit the memory figure is a saturated number, so the
      // projection carries no memory clause (the line under the limit keeps it, pinned above).
      check(saturated.projection ==
                "At 0.4 mm: grid \xE2\x89\x88 2,147.48 M cells, \xE2\x89\x88 2,147.48 M solid "
                "unknowns.",
            "E19 ruling 21: a saturated projection drops the memory clause: " +
                saturated.projection);
    }
    check(clean.applyLabel == "Use 0.4 mm" && clean.applyVoxelSize == 4e-4,
          "E14 D-E14-24: 0.4 mm reads as a round number (2 significant figures)");

    // ---- It never fires mid-solve ----
    cryo::app::PlateLabState solving = withBody(0.0007);
    solving.running = true;
    check(!voxelAdvisorCard(solving, 7, std::nullopt).visible,
          "E14 D-E14-24: the offer never fires mid-solve");

    // ---- Dismiss is FOR THIS EDIT: keyed on plateInputRevision ----
    check(!voxelAdvisorCard(capCrossing, 7, std::optional<std::uint64_t>(7)).visible,
          "E14 D-E14-24: dismissed at this revision stays hidden");
    check(voxelAdvisorCard(capCrossing, 8, std::optional<std::uint64_t>(7)).visible,
          "E14 D-E14-24: … and the next plate edit brings it back");

    // ---- Nothing to advise about ----
    cryo::app::PlateLabState noMesh = withBody(0.0007);
    noMesh.meshBounds.reset();
    check(!voxelAdvisorCard(noMesh, 7, std::nullopt).visible,
          "E14 D-E14-24: no mesh, no offer (no projection worth quoting)");
    cryo::app::PlateLabState fineEnough = withBody(0.0007);
    fineEnough.voxelSize = 1e-4;
    check(!voxelAdvisorCard(fineEnough, 7, std::nullopt).visible,
          "E14 D-E14-24: a grid already finer than the data never nags");
    cryo::app::PlateLabState bare;
    bare.meshBounds = plateBounds;
    bare.voxelSize = 1e-3;
    check(!voxelAdvisorCard(bare, 7, std::nullopt).visible,
          "E14 D-E14-24: an empty design never offers");

    // An unchanged frame must reuse the entire presentation, including component bounds.
    VoxelAdvisorPresentationCache cache;
    auto cachedPlate = withBody(0.0008);
    cachedPlate.mesh = std::make_shared<cryo::TriangleMesh>();
    cachedPlate.sourceBodies[0].component = 0;
    cryo::TriangleMesh component;
    component.positions = {0,0,0,0.016f,0.030f,0.0008f};
    cachedPlate.bodies = {component};
    const auto firstOffer = cachedVoxelAdvisorCard(cache,cachedPlate,1,{}).applyVoxelSize;
    cachedPlate.bodies[0].positions.back() = 0.0006f;
    check(cachedVoxelAdvisorCard(cache,cachedPlate,1,{}).applyVoxelSize == firstOffer,
          "advisor cache does not rescan tagged mesh positions on unchanged frames");
    check(cachedVoxelAdvisorCard(cache,cachedPlate,2,{}).applyVoxelSize < firstOffer,
          "input revision refreshes tagged bounds and recommendation");
    cachedPlate.running = true;
    check(!cachedVoxelAdvisorCard(cache,cachedPlate,2,{}).visible,
          "advisor cache invalidates when solve starts without a new input revision");
    cachedPlate.running = false;
    check(cachedVoxelAdvisorCard(cache,cachedPlate,2,{}).visible,
          "advisor cache restores the offer after solve ends");
    check(!cachedVoxelAdvisorCard(cache,cachedPlate,2,2).visible &&
          cachedVoxelAdvisorCard(cache,cachedPlate,3,2).visible,
          "advisor cache honors dismissal and the next edit");
    const std::weak_ptr<const cryo::TriangleMesh> oldOwner = cachedPlate.mesh;
    cachedPlate.mesh = std::make_shared<cryo::TriangleMesh>();
    cachedPlate.bodies[0].positions.back() = 0.0008f;
    check(oldOwner.expired(),"advisor cache never retains an old imported mesh");
    check(cachedVoxelAdvisorCard(cache,cachedPlate,3,2).applyVoxelSize == firstOffer,
          "new document mesh owner refreshes a reused input revision");
  }

  {
    const float geom = plateRowCellWidth(8, 10, kLoadMapFieldWidthPx, 6, 20);
    const float depth = plateRowCellWidth(32, 10, kLoadMapFieldWidthPx, 6, 20);
    const std::vector<float> row{geom, geom, depth, geom, geom, geom};
    check(plateRowWrapPlan(340, 10, row) == std::vector<int>({0,0,1,1,2,2}),
          "region fields at 340: x/y, depth/w, d/h remain reachable");
    check(plateRowWrapPlan(400, 10, row) == std::vector<int>({0,0,0,1,1,1}),
          "region fields at 400: x/y/depth, w/d/h remain reachable");
    check(depth < 340 && geom < 340, "every region field fits minimum panel width");
  }
  {
    // F32/F47: the region header row (id 120, watts = 80 field + 6 gap + "W", dup, remove) and
    // the Q6 advisor's button pair, measured as the editors measure them (DejaVu 15 px advances
    // "W" 15, "dup" 29, "remove" 57, "Use 0.125 mm" 110, "Keep 0.125 mm" 120; FramePadding.x 4;
    // ItemSpacing.x 8).
    const float wattsCell = plateRowCellWidth(0, 0, 80, 6, 15);
    const float dupCell = plateSmallButtonWidth(29, 4);
    const float removeCell = plateSmallButtonWidth(57, 4);
    check(wattsCell == 101 && dupCell == 37 && removeCell == 65,
          "SmallButton cells are text + 2 FramePadding; watts is field + gap + suffix");
    const std::vector<float> header{120, wattsCell, dupCell, removeCell};
    check(plateRowWrapPlan(340, 8, header) == std::vector<int>({0,0,0,1}),
          "region header at 340: remove wraps instead of clipping past the edge");
    check(plateRowWrapPlan(400, 8, header) == std::vector<int>({0,0,0,0}),
          "region header at 400: one line");
    const std::vector<float> advisor{plateSmallButtonWidth(110, 4), plateSmallButtonWidth(120, 4)};
    check(plateRowWrapPlan(340, 8, advisor) == std::vector<int>({0,0}) &&
              plateRowWrapPlan(400, 8, advisor) == std::vector<int>({0,0}),
          "Q6 advisor buttons share a line at both widths");
    // The measurement is what moves "Keep" down when the pair cannot share a line; the old
    // unmeasured SameLine kept it on the line and clipped it.
    check(plateRowWrapPlan(240, 8, advisor) == std::vector<int>({0,1}),
          "Q6 advisor: a pair wider than the line wraps the second button");
    for (const float cell : {120.0f, wattsCell, dupCell, removeCell, advisor[0], advisor[1]})
      check(cell < 340, "every header and advisor cell fits the minimum panel width");
  }
  {
    // F43: the closed Geometry combo shows the not-placed suffix, so it is sized from its label
    // (DejaVu 15 px advances: "Analytic box" 92.6, "Assembly component 0" 176.2, plus " (not
    // placed)" 271.9, "Geometry" 74.8; FramePadding.x 4; frame height 21; ItemSpacing.x 8).
    const auto near = [](float a, float b) { return a - b < 0.01f && b - a < 0.01f; };
    const float placedW = plateComboWidth(190, 176.2f, 4, 21);
    const float notPlacedW = plateComboWidth(190, 271.9f, 4, 21);
    check(plateComboWidth(190, 92.6f, 4, 21) == 190.0f,
          "a short label keeps the 190 px floor");
    check(near(placedW, 205.2f) && near(notPlacedW, 300.9f),
          "the combo is the label text + 2 FramePadding + the arrow button");
    // The old fixed 190 px left 190 - 21 (arrow) - 4 (left pad) = 165 px of text: it clipped even
    // the plain label, and the suffix that carries the not-placed state always.
    check(176.2f > 190.0f - 21.0f - 4.0f && 271.9f > 190.0f - 21.0f - 4.0f &&
              placedW - 21.0f - 8.0f >= 176.2f && notPlacedW - 21.0f - 8.0f >= 271.9f,
          "a fixed 190 px clips both labels; the measured width shows them whole");
    check(plateRowWrapPlan(340, 8, {74.8f, notPlacedW}) == std::vector<int>({0, 1}) &&
              plateRowWrapPlan(400, 8, {74.8f, notPlacedW}) == std::vector<int>({0, 0}) &&
              plateRowWrapPlan(340, 8, {74.8f, placedW}) == std::vector<int>({0, 0}),
          "Geometry row: the wide not-placed combo wraps below its label at 340, not at 400");
    check(notPlacedW < 340, "the widest combo still fits the minimum panel width");
  }
  {
    // F43: a tagged component that will not be placed says so before the solve.
    cryo::app::PlateLabState tagPlate;
    cryo::TriangleMesh part;
    part.positions = {0, 0, 0, 0.01f, 0, 0, 0, 0.01f, 0};
    tagPlate.bodies = {part, part};
    tagPlate.meshImport.hiddenBodies = {1};
    const auto tagged = [](const char* id, std::optional<int> component) {
      cryo::SourceBodySpec b;
      b.id = id;
      b.component = component;
      return b;
    };
    tagPlate.sourceBodies = {tagged("a", 0), tagged("b", 0), tagged("c", 1), tagged("d", 5),
                          tagged("e", std::nullopt)};
    const std::string em = "\xE2\x80\x94";
    check(!sourceBodyComponentNote(tagPlate, 0) && sourceBodyGeometryLabel(tagPlate, 0) ==
                                                    "Assembly component 0",
          "a resolved, first-tagged component has no note");
    check(sourceBodyComponentNote(tagPlate, 1) ==
              std::optional<std::string>("Body \"b\" tags component 0, already tagged by \"a\" " +
                                         em + " the later body is not placed and its power is "
                                         "dropped (SOURCE_BODY_OVERLAP).") &&
              sourceBodyGeometryLabel(tagPlate, 1) == "Assembly component 0 (not placed)",
          "a doubly tagged component names the earlier body");
    check(sourceBodyComponentNote(tagPlate, 2) ==
              std::optional<std::string>("Body \"c\": component 1 (listed as Body 2 in Geometry) "
                                         "is hidden " + em +
                                         " it is not placed and its power is dropped "
                                         "(SOURCE_BODY_COMPONENT_UNRESOLVED). Show it in Geometry "
                                         "or select Analytic box."),
          "a hidden component is named, with the Geometry card's 1-based row name");
    // C13: the pointer must match what the Geometry card actually lists for that part (the
    // card's rows are 0-based component N labelled "Body N+1"), so compare against the real rows.
    {
      PlateBodyPresentationCache cardCache;
      const auto rawImport = std::make_shared<const cryo::TriangleMesh>(part);
      const auto& cardRows = presentPlateBodyRowsCached(cardCache, rawImport, tagPlate.bodies,
                                                        tagPlate.meshImport);
      check(cardRows.size() == 2 && cardRows[1].label == geometryBodyLabel(1) &&
                cardRows[1].label == "Body 2" && !cardRows[1].visible,
            "the Geometry card's row for hidden component 1 is 'Body 2', hidden");
      const std::string note = sourceBodyComponentNote(tagPlate, 2).value_or("");
      check(note.find("(listed as " + cardRows[1].label + " in Geometry)") != std::string::npos &&
                note.find("Body 1 in Geometry") == std::string::npos,
            "the hidden-component note names the card's own label for that part");
    }
    check(sourceBodyComponentNote(tagPlate, 3) ==
              std::optional<std::string>("Body \"d\" names assembly component 5, which the "
                                         "current import does not have " + em +
                                         " it is not placed and its power is dropped "
                                         "(SOURCE_BODY_COMPONENT_UNRESOLVED). Re-import the "
                                         "assembly or select Analytic box.") &&
              sourceBodyGeometryLabel(tagPlate, 3) == "Assembly component 5 (not placed)",
          "a component the import does not have is named");
    check(!sourceBodyComponentNote(tagPlate, 4) &&
              sourceBodyGeometryLabel(tagPlate, 4) == "Analytic box",
          "an analytic body has no component note");
    check(sourceBodyComponentChoice(tagPlate, 4, 0) == "Component 0 (tagged by \"a\")" &&
              sourceBodyComponentChoice(tagPlate, 0, 0) == "Component 0 (tagged by \"b\")" &&
              sourceBodyComponentChoice(tagPlate, 4, 1) == "Component 1 (hidden) (tagged by \"c\")",
          "combo entries show hidden and already-tagged components");
    // Analytic box now HIDES the component and hangs the box from the plate underside; the
    // hint says so, and the hidden combo entry says choosing it shows the component again.
    check(std::string(sourceBodyComponentBoundsNote()) ==
              "Dimensions show the component bounds. Analytic box hides the component and hangs "
              "a box of these dimensions from the plate underside (a component above the plate "
              "moves beneath it); selecting the component again restores it.",
          "component bounds note pinned");
    check(!sourceBodyComponentChoiceNote(tagPlate, 0) &&
              sourceBodyComponentChoiceNote(tagPlate, 1) ==
                  std::optional<std::string>(
                      "Hidden in Geometry (listed as Body 2). Selecting it shows the component "
                      "again.") &&
              !sourceBodyComponentChoiceNote(tagPlate, 7),
          "only a hidden component's combo entry carries the shows-it-again note");
    tagPlate.bodies.clear();  // a mesh replace clears the split; the tag survives
    check(sourceBodyComponentNote(tagPlate, 0).has_value(),
          "a cleared import leaves the tagged body unresolved");
  }
  // ---- E18 2B.5, spec 2B acceptance test 9: the typed port-field reducer -----------------------
  {
    using cryostudio::ui::PortEnd;
    const auto boxOf = [](const std::optional<cryo::PortRegion>& r) {
      return std::get<cryo::PortBox>(*r);
    };
    // The panel's epilogue: reduce the intent against the post-blur state and publish it.
    const auto publish = [](cryo::app::AppState& s, const PlateControlIntent& in) {
      const auto t = reducePlateControlIntent(plateControlSnapshot(s.plate), in);
      if (t.changed) applyPlateControlSnapshot(s.plate, t.next);
      if (t.changed) s.markPlateInputChanged();
      return t.changed;
    };
    cryo::app::AppState st;
    st.plate.channels.enabled = true;
    st.plate.channels.inlet = cryo::PortBox{{0.003, 0, 0}, {0.005, 0.02, 0.008}};
    st.plate.channels.outlet = cryo::PortBox{{0.056, 0, 0}, {0.0585, 0.02, 0.008}};
    st.beginPlateEdit();
    (void)st.commitPlateEdit();
    const auto depth0 = st.editHistoryStats().undoDepth;
    const auto inlet0 = st.plate.channels.inlet;

    // inlet x max = 7 mm: stores 7.0 / 1000.0 exactly, one mark, one undo step.
    st.beginPlateEdit();
    PlateControlIntent intent;
    const auto first = withPortField(st, intent, PortEnd::Inlet, PortField::MaxX, 7.0);
    check(first.applied && !first.rejected && intent.ports && intent.ports->inlet &&
              boxOf(intent.ports->inlet).max[0] == 7.0 / 1000.0,
          "2B.5 test 9: x max = 7 mm goes into intent.ports as 7.0/1000.0 exactly");
    check(intent.ports && samePortRegion(intent.ports->outlet, st.plate.channels.outlet),
          "2B.5 test 9: the other port rides through unchanged");
    check(st.hasPendingUserEdit(), "2B.5: withPortField marks the open transaction");
    check(publish(st, intent) && boxOf(st.plate.channels.inlet).max[0] == 7.0 / 1000.0 &&
              boxOf(st.plate.channels.inlet).min[0] == 0.003,
          "2B.5 test 9: the published inlet stores 7.0/1000.0 exactly");
    check(st.commitPlateEdit() && st.editHistoryStats().undoDepth == depth0 + 1 &&
              st.undoLabel() == "Edit inlet port",
          "2B.5: one committed typed field is exactly one undo step, \"Edit inlet port\"");
    st.beginPlateEdit();
    check(!st.commitPlateEdit() && st.editHistoryStats().undoDepth == depth0 + 1,
          "2B.5: an idle frame after the field adds no step");

    // x max = 2 mm on a box with x min 3 mm: refused, nothing changes, nothing is marked.
    const auto stored = st.plate.channels.inlet;
    const auto revision = st.plateInputRevision;
    st.beginPlateEdit();
    PlateControlIntent refusedIntent;
    const auto second = withPortField(st, refusedIntent, PortEnd::Inlet, PortField::MaxX, 2.0);
    check(second.rejected && !second.applied &&
              second.message == "The inlet x max must be above its x min.",
          "2B.5 test 9: x max = 2 mm under x min 3 mm flags the field: " + second.message);
    check(!refusedIntent.ports && !st.hasPendingUserEdit() && !publish(st, refusedIntent) &&
              st.plateInputRevision == revision && samePortRegion(st.plate.channels.inlet, stored),
          "2B.5 test 9: the refused value leaves the region unchanged and marks nothing");
    check(!st.commitPlateEdit() && st.editHistoryStats().undoDepth == depth0 + 1,
          "2B.5: a refused field pushes no undo step");
    PlateControlIntent equalIntent;
    check(!withPortField(st, equalIntent, PortEnd::Inlet, PortField::MaxX, 7.0).applied &&
              !equalIntent.ports,
          "2B.5: a field committed at its stored value is a no-op");
    check(withPortField(st, equalIntent, PortEnd::Inlet, PortField::MinX, 7.0).rejected &&
              withPortField(st, equalIntent, PortEnd::Inlet, PortField::MaxX,
                            std::numeric_limits<double>::quiet_NaN()).rejected &&
              !equalIntent.ports,
          "2B.5: min = max and a non-finite value are refused");

    // 2B.5 review: the card keeps the refusal while the ports are those it was refused against,
    // and drops it once they change by any route, not only an accepted field.
    std::optional<cryostudio::ui::PortFieldRejection> shown =
        cryostudio::ui::portFieldRejection(st, second);
    cryostudio::ui::dropStalePortFieldRejection(shown, st);
    check(shown && shown->message == "The inlet x max must be above its x min.",
          "2B.5: the refusal stays while nothing has changed");

    // Undo restores the region before the typed edit.
    check(st.undoPlateEdit() && samePortRegion(st.plate.channels.inlet, inlet0),
          "2B.5: undo restores the port before the typed edit");
    cryostudio::ui::dropStalePortFieldRejection(shown, st);
    check(!shown, "2B.5: Ctrl+Z drops the refusal the restored port no longer matches");
    {
      // A port written without the revision moving (any route that changes the stored port).
      shown = cryostudio::ui::portFieldRejection(st, second);
      const auto keepInlet = st.plate.channels.inlet;
      st.plate.channels.inlet = cryo::PortBox{{0.001, 0, 0}, {0.002, 0.02, 0.008}};
      cryostudio::ui::dropStalePortFieldRejection(shown, st);
      check(!shown, "2B.5: a changed stored port drops the refusal");
      st.plate.channels.inlet = keepInlet;
      // A design or preset load advances the plate revision.
      shown = cryostudio::ui::portFieldRejection(st, second);
      st.markPlateInputChanged();
      cryostudio::ui::dropStalePortFieldRejection(shown, st);
      check(!shown, "2B.5: a plate revision change drops the refusal");
    }

    // Two fields committed in one frame are one step; the second edits the first's result.
    st.beginPlateEdit();
    PlateControlIntent both;
    check(withPortField(st, both, PortEnd::Outlet, PortField::MinY, 5.0).applied &&
              withPortField(st, both, PortEnd::Outlet, PortField::MaxY, 15.0).applied &&
              boxOf(both.ports->outlet).min[1] == 5.0 / 1000.0 &&
              boxOf(both.ports->outlet).max[1] == 15.0 / 1000.0,
          "2B.5: a second field in the same frame edits intent.ports");
    (void)publish(st, both);
    const auto depthBoth = st.editHistoryStats().undoDepth;
    check(st.commitPlateEdit() && st.editHistoryStats().undoDepth == depthBoth + 1 &&
              st.undoLabel() == "Edit outlet port",
          "2B.5: one frame's typed fields are one step");

    // Sphere ports (old files): centre and radius fields; box fields refuse.
    st.plate.channels.inlet = cryo::PortSphere{{0.003, 0.01, 0.004}, 0.001};
    PlateControlIntent sphereIntent;
    const auto radius = withPortField(st, sphereIntent, PortEnd::Inlet, PortField::Radius, 1.5);
    check(radius.applied && std::get<cryo::PortSphere>(*sphereIntent.ports->inlet).radius ==
                                1.5 / 1000.0,
          "2B.5: a sphere radius field");
    PlateControlIntent sphereRefused;
    check(withPortField(st, sphereRefused, PortEnd::Inlet, PortField::Radius, 0.0).rejected &&
              withPortField(st, sphereRefused, PortEnd::Inlet, PortField::MaxX, 9.0).rejected &&
              !sphereRefused.ports,
          "2B.5: a zero radius and a box field on a sphere port are refused");
    check(withPortField(st, sphereRefused, PortEnd::Inlet, PortField::CentreZ, 5.0).applied &&
              std::get<cryo::PortSphere>(*sphereRefused.ports->inlet).center[2] == 5.0 / 1000.0,
          "2B.5: a sphere centre field");
    st.plate.channels.outlet.reset();
    PlateControlIntent none;
    const auto missing = withPortField(st, none, PortEnd::Outlet, PortField::MaxX, 9.0);
    check(!missing.applied && !missing.rejected && !none.ports,
          "2B.5: an end without a port is untouched");
  }

  // ---- E18 2B.5, spec 2B acceptance test 10: the generator lock ---------------------------------
  {
    cryo::app::PlateChannelsUI channels;
    channels.enabled = true;
    // emplace, not assignment: GCC 16.1 with -Werror=maybe-uninitialized (2026-11-25) rejects an
    // assignment into a disengaged optional<PortRegion> (a false positive in <variant>).
    channels.inlet.emplace(cryo::PortBox{{0.0015, 0, 0}, {0.004, 0.02, 0.008}});
    channels.outlet.emplace(cryo::PortBox{{0.056, 0, 0}, {0.0585, 0.02, 0.008}});
    const auto fields = [](const ChannelsCardPresentation& p) {
      return std::array<bool, 11>{p.isFlooded, p.isBath, p.isSinglePhase, p.isSupercritical,
                                  p.showMissingMeshHint, p.showSourceMissingHint,
                                  p.showChannelMarchFields, p.showTwoPhaseSourceFields,
                                  p.canAutoPropose, p.canClearPorts,
                                  p.showPortsIncompleteWarning};
    };
    const auto byDefault =
        channelsCardPresentation(cryo::WettedMode::InternalChannels, channels, true, false);
    // Today's output for this card (the pre-2B.5 rules): two-phase from cycle with no cycle.
    check(fields(byDefault) == std::array<bool, 11>{false, false, false, false, false, true, true,
                                                    false, true, true, false},
          "2B.5 test 10: the default argument keeps every existing field");
    check(byDefault.canEditPorts && !byDefault.generatorActive,
          "2B.5 test 10: by default canEditPorts is true");
    const auto unlocked = channelsCardPresentation(cryo::WettedMode::InternalChannels, channels,
                                                   true, false, false);
    check(fields(unlocked) == fields(byDefault) && unlocked.canEditPorts,
          "2B.5: an explicit false equals the default");
    const auto locked = channelsCardPresentation(cryo::WettedMode::InternalChannels, channels,
                                                 true, false, true);
    check(locked.generatorActive && !locked.canAutoPropose && !locked.canClearPorts &&
              !locked.canEditPorts,
          "2B.5 test 10: an active generator disables Auto-propose, Clear and the typed fields");
    auto expected = fields(byDefault);
    expected[8] = expected[9] = false;
    check(fields(locked) == expected,
          "2B.5: the lock changes only the port writers");
    check(std::string(cryostudio::ui::kPortGeneratorLockTooltip) ==
              "Detach the generator to edit ports",
          "2B.5: the lock tooltip text");
  }

  {
    // E18 / spec 2A acceptance test 7, "Card presentation" (step 2A.4): coldPlateCardPresentation
    // on the default spec, on finThickness 0, and on finThickness 0.75 mm at 0.5 mm cells.
    using cryo::plate::ColdPlateField;
    using cryo::plate::ColdPlatePattern;
    const cryo::plate::ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel);
    const auto readout = [](const ColdPlateCardPresentation& p, const std::string& label) {
      for (const auto& r : p.readouts) if (r.label == label) return r.value;
      return std::string("(absent)");
    };
    const auto fieldOf = [](const ColdPlateCardPresentation& p, ColdPlateField f) {
      for (const auto& x : p.fields) if (x.field == f) return x;
      return ColdPlateCardField{};
    };
    ColdPlateCardInput input;
    input.block = cryo::app::ColdPlateGeneratorBlock{spec, {}};
    input.cellSize = 0.5e-3;
    const ColdPlateCardPresentation card = coldPlateCardPresentation(input);
    check(card.title == "Cold plate parameters" && !card.readOnly && card.patternLabel == "Parallel bores",
          "2A.4 test 7: the default Parallel card is editable");
    check(readout(card, "Pitch") == "6 mm" && readout(card, "Floor") == "3 mm" &&
              readout(card, "Side wall") == "7 mm",
          "2A.4 test 7: readouts are pitch 6 mm, floor 3 mm, side wall 7 mm — " + readout(card, "Pitch") +
              ", " + readout(card, "Floor") + ", " + readout(card, "Side wall"));
    check(readout(card, "Channel length") == "70 mm" && readout(card, "Thinnest feature") == "2 mm",
          "2A.4: channel length and the thinnest feature read out");
    check(!card.error && !card.twoCellHint && !card.serpentineNotice && !card.showRegenerate &&
              card.canDetach && !card.voidRefusal,
          "2A.4 test 7: the default spec shows no error and no hint");
    check(card.fields.size() == 10 && card.fields[0].label == "Length" && card.fields[0].unit == "mm" &&
              card.fields[0].value == 80.0 && fieldOf(card, ColdPlateField::ChannelCount).unit.empty() &&
              fieldOf(card, ColdPlateField::ChannelCount).digits == 0 &&
              fieldOf(card, ColdPlateField::ChannelCount).value == 8.0 &&
              fieldOf(card, ColdPlateField::CoverThickness).value == 3.0,
          "2A.4: ten fields, labels and units, values in mm and the count");
    check(fieldOf(card, ColdPlateField::FinThickness).limits == "at least 0.5 mm with more than one channel" &&
              fieldOf(card, ColdPlateField::LengthX).limits ==
                  "up to 1,000 mm; the channels (length less two end walls) at least 6 mm",
          "2A.4: limits text comes from the generator's constants — " +
              fieldOf(card, ColdPlateField::LengthX).limits);
    check(card.choices.size() == 1 && card.choices[0].field == ColdPlateField::InletEnd &&
              card.choices[0].selected == 0,
          "2A.4: a Parallel plate offers the inlet end only");
    check(card.portHint.find("not bored ports") != std::string::npos, "2A.4: the port bands are explained");

    // finThickness 0: the generator's error under the fin field, naming 0.5 mm.
    cryo::plate::ColdPlateSpec noFin = spec;
    noFin.finThickness = 0;
    input.draft = noFin;
    const ColdPlateCardPresentation finZero = coldPlateCardPresentation(input);
    const ColdPlateCardField fin = fieldOf(finZero, ColdPlateField::FinThickness);
    check(finZero.error && finZero.errorField == ColdPlateField::FinThickness && fin.error &&
              fin.error->find("0.5 mm") != std::string::npos && fin.value == 0.0,
          "2A.4 test 7: the fin-0 error names 0.5 mm and the field keeps the draft — " +
              finZero.error.value_or(""));
    check(*finZero.error == cryo::plate::validateColdPlateSpec(noFin)->message,
          "2A.4: the card shows the generator's own message");
    check(finZero.readouts.empty() && !finZero.twoCellHint && !finZero.showRegenerate,
          "2A.4: an invalid draft shows no readouts and no hint");
    input.draft.reset();

    // finThickness 0.75 mm at 0.5 mm cells: the two-cell hint, no error.
    cryo::plate::ColdPlateSpec thinFin = spec;
    thinFin.finThickness = 0.75e-3;
    input.block = cryo::app::ColdPlateGeneratorBlock{thinFin, {}};
    const ColdPlateCardPresentation thin = coldPlateCardPresentation(input);
    check(!thin.error && thin.twoCellHint &&
              thin.twoCellHint->find("0.75 mm") != std::string::npos &&
              thin.twoCellHint->find("fewer than 2 cells of 0.5 mm") != std::string::npos &&
              thin.twoCellHint->find("0.37 mm") != std::string::npos,
          "2A.4 test 7: the 0.75 mm fin shows the two-cell hint and no error — " +
              thin.twoCellHint.value_or("(none)"));
    input.cellSize = 0.3e-3;
    check(!coldPlateCardPresentation(input).twoCellHint, "2A.4: at 0.3 mm cells the fin is resolved");
    input.cellSize = 0.5e-3;

    // One channel: the pitch means nothing and is hidden.
    cryo::plate::ColdPlateSpec one = spec;
    one.channelCount = 1;
    input.block = cryo::app::ColdPlateGeneratorBlock{one, {}};
    const ColdPlateCardPresentation single = coldPlateCardPresentation(input);
    check(!single.error && readout(single, "Pitch") == "(absent)" && readout(single, "Floor") == "3 mm",
          "2A.4: with one channel the pitch is hidden");

    // Serpentine: D-E18-5's notice and the first-pass choice.
    const cryo::plate::ColdPlateSpec serp = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Serpentine);
    input.block = cryo::app::ColdPlateGeneratorBlock{serp, {}};
    const ColdPlateCardPresentation serpCard = coldPlateCardPresentation(input);
    check(serpCard.patternLabel == "Serpentine" && serpCard.serpentineNotice &&
              serpCard.serpentineNotice->find("Uniform") != std::string::npos &&
              serpCard.serpentineNotice->find("lower bound") != std::string::npos &&
              serpCard.choices.size() == 2 && serpCard.choices[1].field == ColdPlateField::FirstPass,
          "2A.4: a serpentine carries D-E18-5's notice and the first-pass choice");

    // Adaptive: a note that its graded cells can still warn.
    input.block = cryo::app::ColdPlateGeneratorBlock{spec, {}};
    input.adaptive = true;
    const ColdPlateCardPresentation adaptive = coldPlateCardPresentation(input);
    check(adaptive.adaptiveCellNote && !adaptive.twoCellHint, "2A.4: Adaptive adds the graded-cell note");
    input.adaptive = false;

    // Regenerate only for a plate that differs from valid parameters.
    input.plateMatchesParameters = false;
    check(coldPlateCardPresentation(input).showRegenerate, "2A.4: a mismatch offers Regenerate");
    input.block = cryo::app::ColdPlateGeneratorBlock{noFin, {}};
    check(!coldPlateCardPresentation(input).showRegenerate && coldPlateCardPresentation(input).error,
          "2A.4: invalid parameters from a file show their error and offer no Regenerate");
    input.plateMatchesParameters = true;

    // A block this build cannot read: read-only, and it says why.
    nlohmann::ordered_json future = cryo::plate::writeColdPlateSpec(spec);
    future["version"] = 99;
    input.block = cryo::app::ColdPlateGeneratorBlock{std::nullopt, future.dump()};
    const ColdPlateCardPresentation readOnly = coldPlateCardPresentation(input);
    check(readOnly.readOnly && readOnly.fields.empty() && readOnly.choices.empty() &&
              readOnly.readOnlyReason.find("version 99") != std::string::npos &&
              readOnly.readOnlyReason.find("read-only") != std::string::npos &&
              readOnly.readOnlyReason.find("embedded mesh is used") != std::string::npos && readOnly.canDetach,
          "2A.4: an unreadable block is read-only and says why — " + readOnly.readOnlyReason);
    input.hasMesh = false;
    const std::string noPlate = coldPlateCardPresentation(input).readOnlyReason;
    check(noPlate.find("embedded mesh is used") == std::string::npos &&
              noPlate.find("there is none to solve") != std::string::npos,
          "2A.4: without a plate the reason does not claim an embedded mesh — " + noPlate);
    input.hasMesh = true;
    // E18 ruling 39 (ii): when the plate is the sample the design names, the reason says so.
    input.plateIsSample = true;
    const std::string samplePlate = coldPlateCardPresentation(input).readOnlyReason;
    check(samplePlate.find("embedded mesh is used") == std::string::npos &&
              samplePlate.find("version 99") != std::string::npos &&
              samplePlate.find("sample plate the design names is used") != std::string::npos,
          "2A.4: with the sample as the plate the reason says the sample is used — " + samplePlate);
    input.plateIsSample = false;

    // Field edits in display units, and the refused draft's life.
    const auto wider = withColdPlateField(spec, ColdPlateField::WidthY, 70.0);
    check(wider.widthY == 70.0 / 1000.0 && withColdPlateField(spec, ColdPlateField::ChannelCount, 10.0).channelCount == 10 &&
              withColdPlateField(spec, ColdPlateField::ChannelCount,
                                 std::numeric_limits<double>::quiet_NaN()).channelCount == 0 &&
              withColdPlateChoice(spec, ColdPlateField::InletEnd, 1).inletEnd ==
                  cryo::plate::ColdPlateInletEnd::XMax,
          "2A.4: withColdPlateField converts mm and counts; withColdPlateChoice sets a choice");
    std::optional<cryo::app::ColdPlateGeneratorBlock> stored = cryo::app::ColdPlateGeneratorBlock{spec, {}};
    ColdPlateCardDraft draft;
    recordColdPlateEdit(draft, stored, noFin, true);
    dropStaleColdPlateDraft(draft, stored);
    check(draft.spec == noFin && coldPlateEditBase(draft, stored) == noFin,
          "2A.4: a refused edit is kept as the draft and the next edit starts from it");
    recordColdPlateEdit(draft, stored, spec, false);
    check(!draft.spec && coldPlateEditBase(draft, stored) == spec, "2A.4: an accepted edit clears the draft");
    recordColdPlateEdit(draft, stored, noFin, true);
    stored = cryo::app::ColdPlateGeneratorBlock{wider, {}};  // undo, redo or a load changed the block
    dropStaleColdPlateDraft(draft, stored);
    check(!draft.spec, "2A.4: the draft is dropped once the stored block changes");
    recordColdPlateEdit(draft, stored, noFin, true);
    dropStaleColdPlateDraft(draft, std::nullopt);
    check(!draft.spec, "2A.4: Detach drops the draft");

    // Through AppState: an invalid edit never replaces the plate; the card keeps the draft.
    cryo::app::AppState app;
    app.createColdPlate(ColdPlatePattern::Parallel);
    const auto meshBefore = app.plate.mesh;
    ColdPlateCardDraft live;
    const auto attempt = withColdPlateField(*app.plate.generator->spec, ColdPlateField::FinThickness, 0.0);
    recordColdPlateEdit(live, app.plate.generator, attempt,
                        app.applyColdPlateGenerator(attempt).has_value());
    dropStaleColdPlateDraft(live, app.plate.generator);
    check(app.plate.mesh == meshBefore && live.spec == attempt,
          "2A.4: a refused card edit keeps the plate and the user's draft");
    ColdPlateCardInput liveInput;
    liveInput.block = *app.plate.generator;
    liveInput.draft = live.spec;
    liveInput.cellSize = 0.5e-3;
    check(fieldOf(coldPlateCardPresentation(liveInput), ColdPlateField::FinThickness).error.has_value(),
          "2A.4: the card shows the error under the field it names");

    // E18 ruling 39 (i): typing the stored value back after the refusal changes nothing, so the
    // card calls no mutator (no empty "Edit cold plate" undo step, the result kept) and drops
    // the draft; a real change still applies.
    const cryo::plate::ColdPlateSpec storedSpec = *app.plate.generator->spec;
    const auto typedBack = withColdPlateField(*coldPlateEditBase(live, app.plate.generator),
                                              ColdPlateField::FinThickness,
                                              storedSpec.finThickness * 1000.0);
    check(coldPlateEditOutcome(app.plate.generator, typedBack) == ColdPlateEditOutcome::Unchanged,
          "2A.4: the stored value typed back after a refusal is no change");
    check(coldPlateEditOutcome(app.plate.generator, storedSpec) == ColdPlateEditOutcome::Unchanged,
          "2A.4: the stored spec itself is no change");
    auto lastBit = storedSpec;
    lastBit.channelWidth = std::nextafter(lastBit.channelWidth, 1.0);
    check(coldPlateEditOutcome(app.plate.generator, lastBit) == ColdPlateEditOutcome::Unchanged,
          "2A.4: a length that differs from the stored one in the last bit is no change");
    check(coldPlateEditOutcome(app.plate.generator, attempt) == ColdPlateEditOutcome::Apply &&
              coldPlateEditOutcome(app.plate.generator,
                                   withColdPlateField(storedSpec, ColdPlateField::WidthY,
                                                      storedSpec.widthY * 1000.0 + 0.01)) ==
                  ColdPlateEditOutcome::Apply &&
              coldPlateEditOutcome(app.plate.generator,
                                   withColdPlateField(storedSpec, ColdPlateField::ChannelCount,
                                                      storedSpec.channelCount + 1.0)) ==
                  ColdPlateEditOutcome::Apply &&
              coldPlateEditOutcome(app.plate.generator,
                                   withColdPlateChoice(storedSpec, ColdPlateField::InletEnd,
                                                       storedSpec.inletEnd ==
                                                               cryo::plate::ColdPlateInletEnd::XMin
                                                           ? 1
                                                           : 0)) == ColdPlateEditOutcome::Apply,
          "2A.4: a changed length, count or choice is applied");
    cryo::app::ColdPlateGeneratorBlock unreadable{std::nullopt, "{\"version\":2}"};
    check(coldPlateEditOutcome(unreadable, storedSpec) == ColdPlateEditOutcome::Apply &&
              coldPlateEditOutcome(std::nullopt, storedSpec) == ColdPlateEditOutcome::Apply,
          "2A.4: without a readable block nothing is judged unchanged");
  }

  // E17 1D.9 (second part; E17 ruling 48, the owner's rule that a template's defaults do not greet
  // the user with a warning): every plate template the app offers (each plate design preset, as
  // the Geometry panel creates it, and both cold plate patterns), when created Uniform, shows no
  // cap note on its grid line: the estimate at the authored voxel size against the active caps,
  // exactly as the Voxel size block of controls_panel.cpp computes it.
  {
    struct Created {
      std::string id;
      cryo::app::AppState app{cryo::app::PlateCreationPolicy::NativeQualifiedDefaults};
    };
    std::vector<std::unique_ptr<Created>> templates;
    for (const cryo::app::PlateDesignPreset& preset : cryo::app::plateDesignPresets()) {
      auto t = std::make_unique<Created>();
      t->id = preset.id;
      t->app.loadPlateDesignPreset(preset.id, cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
      templates.push_back(std::move(t));
    }
    for (const auto pattern :
         {cryo::plate::ColdPlatePattern::Parallel, cryo::plate::ColdPlatePattern::Serpentine}) {
      auto t = std::make_unique<Created>();
      t->id = pattern == cryo::plate::ColdPlatePattern::Parallel ? "cold-plate-parallel"
                                                                 : "cold-plate-serpentine";
      t->app.createColdPlate(pattern);
      templates.push_back(std::move(t));
    }
    bool waterblockSeen = false, parallelSeen = false, serpentineSeen = false;
    for (const auto& t : templates) {
      const cryo::app::PlateLabState& plate = t->app.plate;
      if (!plateDiscretizationPresentation(plate.discretization).uniformControls) continue;
      waterblockSeen = waterblockSeen || t->id == "waterblock";
      parallelSeen = parallelSeen || t->id == "cold-plate-parallel";
      serpentineSeen = serpentineSeen || t->id == "cold-plate-serpentine";
      const std::optional<double> estimate = estimateGridCells(plate.meshBounds, plate.voxelSize);
      const int64_t totalCap = plate.maxTotalCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS);
      const int64_t solidCap = plate.maxSolidCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS);
      const std::optional<std::string> note =
          estimate ? gridCellCapNote(*estimate, totalCap, solidCap) : std::nullopt;
      std::cout << "1D.9 template " << t->id << ": Uniform voxel " << plate.voxelSize * 1e3
                << " mm, grid estimate " << estimate.value_or(-1) << " cells, caps " << totalCap
                << "/" << solidCap << ", cap note [" << note.value_or("") << "]\n";
      check(estimate.has_value(), "1D.9: the Uniform template " + t->id + " has a grid estimate");
      check(!note.has_value(), "1D.9: the Uniform template " + t->id +
                                   " as created shows no cap note (" + note.value_or("") + ")");
    }
    check(waterblockSeen && parallelSeen && serpentineSeen,
          "1D.9: the Waterblock, the parallel and the serpentine cold plates are each created "
          "Uniform, so each was checked for a cap note");
    // The advisor's offer card on the two templates of this step, as created (item C's audit).
    for (const auto& t : templates) {
      if (t->id != "waterblock" && t->id != "cold-plate-parallel") continue;
      const VoxelAdvisorCard card =
          voxelAdvisorCard(t->app.plate, t->app.plateInputRevision, std::nullopt);
      std::cout << "1D.9 voxelAdvisorCard " << t->id << ": visible=" << card.visible
                << " question=[" << card.question << "] capLine=[" << card.capLine.value_or("")
                << "]\n";
      check(!card.visible, "1D.9: the voxel advisor offers no other size on " + t->id +
                               " as created (" + card.question + ")");
    }
  }

  // E17 1D.9 (third part; ruling 55): under NativeQualifiedDefaults a template creation authors
  // the whole discretization of the new plate, so a template as created does not depend on what
  // was created before it. For every ordered pair (first, second) over all plate design presets
  // and both cold plate patterns: create first then second on one AppState, and compare with
  // second created on a fresh AppState. No solve runs.
  {
    using cryo::app::AppState;
    using cryo::app::PlateCreationPolicy;
    std::vector<std::string> ids;
    for (const cryo::app::PlateDesignPreset& preset : cryo::app::plateDesignPresets())
      ids.push_back(preset.id);
    ids.push_back("cold-plate-parallel");
    ids.push_back("cold-plate-serpentine");
    const auto create = [](AppState& app, const std::string& id) {
      if (id == "cold-plate-parallel")
        app.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
      else if (id == "cold-plate-serpentine")
        app.createColdPlate(cryo::plate::ColdPlatePattern::Serpentine);
      else
        app.loadPlateDesignPreset(id, PlateCreationPolicy::NativeQualifiedDefaults);
    };
    // The cap note as the Voxel size block of controls_panel.cpp computes it.
    const auto capNote = [](const cryo::app::PlateLabState& plate) -> std::optional<std::string> {
      const std::optional<double> estimate = estimateGridCells(plate.meshBounds, plate.voxelSize);
      if (!estimate) return std::nullopt;
      return gridCellCapNote(*estimate, plate.maxTotalCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS),
                             plate.maxSolidCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS));
    };
    int pairs = 0, sectionsEqual = 0;
    for (const std::string& second : ids) {
      AppState fresh{PlateCreationPolicy::NativeQualifiedDefaults};
      create(fresh, second);
      const nlohmann::json freshPlate = nlohmann::json::parse(fresh.serializeDesign())["plate"];
      for (const std::string& first : ids) {
        AppState app{PlateCreationPolicy::NativeQualifiedDefaults};
        create(app, first);
        create(app, second);
        ++pairs;
        const std::string pair = first + " then " + second;
        const cryo::app::PlateLabState& a = app.plate;
        const cryo::app::PlateLabState& b = fresh.plate;
        check(a.voxelSize == b.voxelSize,
              "1D.9 ruling 55: " + pair + ": voxelSize " + std::to_string(a.voxelSize) +
                  " equals a fresh " + std::to_string(b.voxelSize));
        check(a.maxSolidCells == b.maxSolidCells,
              "1D.9 ruling 55: " + pair + ": maxSolidCells " +
                  std::to_string(a.maxSolidCells.value_or(-1)) + " equals a fresh " +
                  std::to_string(b.maxSolidCells.value_or(-1)));
        check(a.maxTotalCells == b.maxTotalCells,
              "1D.9 ruling 55: " + pair + ": maxTotalCells " +
                  std::to_string(a.maxTotalCells.value_or(-1)) + " equals a fresh " +
                  std::to_string(b.maxTotalCells.value_or(-1)));
        const nlohmann::json plateJson = nlohmann::json::parse(app.serializeDesign())["plate"];
        check(a.discretization.has_value() == b.discretization.has_value() &&
                  (!a.discretization || a.discretization->mode == b.discretization->mode) &&
                  plateJson.value("discretization", nlohmann::json()) ==
                      freshPlate.value("discretization", nlohmann::json()),
              "1D.9 ruling 55: " + pair + ": the discretization (mode and policy) equals a fresh one");
        // The notice is the method's reading of the plate's input, and createColdPlate keeps a
        // non-empty load map (E18 2A.3), which this step does not change: a TEC stage carried from
        // tec-cold-plate makes the cold plate's notice name that capability issue. So the notice
        // is compared wherever the load carried over equals a fresh one, and printed otherwise.
        if (plateJson.value("load", nlohmann::json()) == freshPlate.value("load", nlohmann::json())) {
          check(a.creationMethodNotice == b.creationMethodNotice,
                "1D.9 ruling 55: " + pair + ": the creation notice equals a fresh one");
        } else if (a.creationMethodNotice != b.creationMethodNotice) {
          std::cout << "1D.9 ruling 55: " << pair << ": the carried load changes the notice to ["
                    << a.creationMethodNotice.value_or("") << "]\n";
        }
        const std::optional<std::string> noteA = capNote(a), noteB = capNote(b);
        check(noteA == noteB, "1D.9 ruling 55: " + pair + ": the cap note [" + noteA.value_or("") +
                                  "] equals a fresh one [" + noteB.value_or("") + "]");
        if (plateJson == freshPlate) {
          ++sectionsEqual;
        } else {
          std::string fields;
          for (auto it = plateJson.begin(); it != plateJson.end(); ++it)
            if (!freshPlate.contains(it.key()) || freshPlate[it.key()] != it.value())
              fields += " " + it.key();
          for (auto it = freshPlate.begin(); it != freshPlate.end(); ++it)
            if (!plateJson.contains(it.key())) fields += " " + it.key();
          std::cout << "1D.9 ruling 55: " << pair << ": plate section differs in:" << fields << "\n";
        }
      }
    }
    std::cout << "1D.9 ruling 55: " << pairs << " ordered pairs, " << sectionsEqual
              << " with an identical serialized plate section\n";
    check(pairs == static_cast<int>(ids.size() * ids.size()),
          "1D.9 ruling 55: every ordered pair of templates was created");
  }

  if (failures != 0) {
    std::cerr << failures << " failure(s)\n";
    return 1;
  }
  std::cout << "plate_panel_model_test: ok\n";
  return 0;
}
