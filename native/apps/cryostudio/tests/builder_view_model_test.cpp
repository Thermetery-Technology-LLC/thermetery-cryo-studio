// ============================================================================================
// builder_view_model_test.cpp — Builder/Inspector component-lifetime contract.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

#include "cryo/app/builder_layout.hpp"
#include "cryo/app/condenser_thermal.hpp"
#include "cryo/app/demos.hpp"
#include "ui/builder/builder_palette_layout.hpp"
#include "ui/builder/builder_view_model.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

bool approx(double a, double b, double eps = 1e-9) { return std::abs(a - b) < eps; }

cryo::app::TextMeasurer stubMeasurer() {
  return [](const std::string& text, double size) {
    return cryo::app::Vec2{0.5 * size * static_cast<double>(text.size()), size};
  };
}

cryo::app::PartNode makeNode(const std::string& id, cryo::app::PartKind kind,
                             cryo::app::Vec2 position) {
  cryo::app::PartNode node;
  node.id = id;
  node.position = position;
  node.data = cryo::app::defaultPartData(kind);
  return node;
}

void inspectorLifetime() {
  using namespace cryostudio::ui;

  InspectorUiState first;
  InspectorUiState second;
  setInspectorDraftScope(first, std::string("compressor-1"));
  InspectorFieldDraft& draft = inspectorFieldDraft(first, 17);
  draft.editing = true;
  draft.snapshot = "12";
  draft.buf[0] = '3';
  draft.buf[1] = '4';
  draft.buf[2] = '\0';

  setInspectorDraftScope(first, std::string("compressor-1"));
  check(first.fields.size() == 1 && first.fields.at(17).editing &&
            first.fields.at(17).snapshot == "12" && first.fields.at(17).buf[0] == '3',
        "same Inspector scope retains an in-progress draft");
  check(second.fields.empty() && !second.scope.has_value(),
        "separate Inspector instances do not share drafts or scope");

  setInspectorDraftScope(first, std::string("condenser-2"));
  check(first.fields.empty() &&
            first.scope == std::optional<std::string>("condenser-2"),
        "selection change drops drafts before entering the next scope");

  inspectorFieldDraft(first, 23).editing = true;
  inspectorUnmounted(first);
  check(first.fields.empty() && !first.scope.has_value(),
        "Inspector unmount drops drafts and forgets the old scope");
  setInspectorDraftScope(first, std::string("condenser-2"));
  check(first.fields.empty(),
        "same-node remount cannot resurrect a draft from the previous component instance");
}

void deferredInspectorOrdering() {
  using namespace cryo::app;
  using namespace cryostudio::ui;

  CompressorData compressor =
      std::get<CompressorData>(defaultPartData(PartKind::Compressor));
  compressor.speed = 73.0;  // numeric blur committed after the combo was clicked
  const auto compressorResult = applyInspectorDeferredAction(
      PartData{compressor}, SetCompressorRefrigerant{"R290"}, 0.0);
  check(compressorResult.has_value(), "refrigerant action accepts a compressor payload");
  if (compressorResult.has_value()) {
    const auto& next = std::get<CompressorData>(*compressorResult);
    check(next.refrigerant == "R290" && approx(next.speed, 73.0),
          "deferred refrigerant change preserves the latest numeric commit");
  }

  CondenserData condenser =
      std::get<CondenserData>(defaultPartData(PartKind::Condenser));
  condenser.UA = 321.0;
  condenser.airflow = 88.0;  // stale flow draft committed after the checkbox click
  condenser.mediumFlowCapacity = condenserCapacityFromFlow(condenser.medium, 88.0);
  const auto fixedResult = applyInspectorDeferredAction(
      PartData{condenser}, SetCondenserFixedTemperature{true}, 0.0);
  check(fixedResult.has_value(), "fixed-temperature action accepts a condenser payload");
  if (fixedResult.has_value()) {
    const auto& next = std::get<CondenserData>(*fixedResult);
    check(!std::isfinite(next.mediumFlowCapacity) && approx(next.airflow, 0.0) &&
              approx(next.UA, 321.0),
          "deferred fixed-temperature action wins after flow blur and preserves unrelated data");
  }

  condenser.airflow = 125.0;  // latest flow value must drive the newly selected medium
  condenser.mediumFlowCapacity = condenserCapacityFromFlow(CondenserMedium::Air, 125.0);
  const auto mediumResult = applyInspectorDeferredAction(
      PartData{condenser}, SetCondenserMedium{CondenserMedium::Water}, 0.0);
  check(mediumResult.has_value(), "medium action accepts a condenser payload");
  if (mediumResult.has_value()) {
    const auto& next = std::get<CondenserData>(*mediumResult);
    check(next.medium == CondenserMedium::Water && approx(next.airflow, 125.0) &&
              approx(next.mediumFlowCapacity,
                     condenserCapacityFromFlow(CondenserMedium::Water, 125.0)),
          "deferred medium change derives capacity from the latest flow commit");
  }

  ColdPlateData plate = std::get<ColdPlateData>(defaultPartData(PartKind::Coldplate));
  plate.Q = 913.0;  // imposed-load blur committed after the link checkbox click
  plate.evapDP = 42.0;
  plate.flooded = true;
  const auto linkedResult =
      applyInspectorDeferredAction(PartData{plate}, SetColdPlateLinked{true}, 375.0);
  check(linkedResult.has_value(), "link action accepts a cold-plate payload");
  if (linkedResult.has_value()) {
    const auto& next = std::get<ColdPlateData>(*linkedResult);
    check(next.linkedToPlateLab && approx(next.Q, 375.0) && approx(next.evapDP, 42.0) &&
              next.flooded,
          "deferred link action wins after imposed-load blur and preserves unrelated data");
  }

  plate.Q = 444.0;
  plate.linkedToPlateLab = false;
  const auto floodedResult =
      applyInspectorDeferredAction(PartData{plate}, SetColdPlateFlooded{false}, 0.0);
  check(floodedResult.has_value(), "flooded action accepts a cold-plate payload");
  if (floodedResult.has_value()) {
    const auto& next = std::get<ColdPlateData>(*floodedResult);
    check(!next.flooded && !next.linkedToPlateLab && approx(next.Q, 444.0),
          "deferred flooded action changes only the structural flag");
  }

  check(!applyInspectorDeferredAction(PartData{compressor}, SetColdPlateLinked{true}, 1.0)
             .has_value(),
        "mismatched deferred action fails closed without a store patch");
}

void paletteLayoutContract() {
  using namespace cryostudio::ui;

  // Explicit-size ImDrawList text is snapped to the integer baked atlas instead of being
  // linearly resampled. Pin the full Windows scale matrix and the independent CSS line boxes.
  {
    const BuilderPalettePx px100 = builderPalettePx(1.0f);
    check(approx(px100.titleFont, 11.0) && approx(px100.titleLine, 16.0) &&
              approx(px100.nameFont, 13.0) && approx(px100.nameLine, 19.0) &&
              approx(px100.descFont, 11.0) && approx(px100.descLine, 14.0) &&
              approx(px100.hintFont, 12.0) && approx(px100.hintLine, 16.0),
          "palette typography aligns to physical pixels at 100% DPI");

    const BuilderPalettePx px125 = builderPalettePx(1.25f);
    check(approx(px125.titleFont, 14.0) && approx(px125.titleLine, 20.0) &&
              approx(px125.nameFont, 16.0) && approx(px125.nameLine, 24.0) &&
              approx(px125.descFont, 14.0) && approx(px125.descLine, 18.0) &&
              approx(px125.hintFont, 14.0) && approx(px125.hintLine, 20.0),
          "palette typography rounds explicit fonts and CSS line boxes at 125% DPI");

    const BuilderPalettePx px150 = builderPalettePx(1.5f);
    check(approx(px150.titleFont, 17.0) && approx(px150.titleLine, 24.0) &&
              approx(px150.nameFont, 20.0) && approx(px150.nameLine, 28.0) &&
              approx(px150.descFont, 17.0) && approx(px150.descLine, 21.0) &&
              approx(px150.hintFont, 17.0) && approx(px150.hintLine, 24.0),
          "palette typography rounds explicit fonts and CSS line boxes at 150% DPI");
    check(px150.titleLine > px150.titleFont && px150.nameLine > px150.nameFont &&
              px150.descLine > px150.descFont && px150.hintLine > px150.hintFont,
          "palette CSS leading leaves positive space between glyph rows at fractional DPI");

    const BuilderPalettePx px200 = builderPalettePx(2.0f);
    check(approx(px200.titleFont, 22.0) && approx(px200.titleLine, 32.0) &&
              approx(px200.nameFont, 26.0) && approx(px200.nameLine, 38.0) &&
              approx(px200.descFont, 22.0) && approx(px200.descLine, 29.0) &&
              approx(px200.hintFont, 23.0) && approx(px200.hintLine, 32.0),
          "palette typography aligns to physical pixels at 200% DPI");
    check(approx(builderPaletteSnapPx(72.5f), 73.0),
          "palette glyph origins snap to physical pixels as well as glyph sizes");
  }

  // At 100%, the web's 216px border-box minus 10px horizontal padding and its 1px right border
  // yields a 195px card. A two-line description is 19px name + 2*14px desc, and the card's own
  // border-box adds both 1px borders and both 8px paddings: 2*(1+8) + 47 = exactly 65px.
  {
    const BuilderPalettePx px = builderPalettePx(1.0f);
    const BuilderPaletteWrappedMetrics description =
        builderPaletteWrappedMetrics(2, 120.0f, px.descLine);
    const BuilderPaletteCardMetrics card =
        builderPaletteCardMetrics(px, 195.0f, 72.0f, description);
    check(approx(px.cardBorder, 1.0) && approx(px.panePadX, 10.0) &&
              approx(px.panePadY, 12.0) && approx(px.paneBorderRight, 1.0) &&
              approx(px.hintPadTop, 10.0),
          "palette carries the scaled CSS borders, pane padding, and hint padding");
    check(description.lineCount == 2 && approx(description.height, 28.0) &&
              approx(card.textColumnWidth, 133.0) && approx(card.textBlockHeight, 47.0) &&
              approx(card.rowHeight, 47.0) && approx(card.cardHeight, 65.0),
          "palette two-line card includes CSS line boxes, padding, and both borders");

    const BuilderPaletteCardMetrics card150 = builderPaletteCardMetrics(
        builderPalettePx(1.5f), 292.5f, 108.0f,
        builderPaletteWrappedMetrics(2, 180.0f, builderPalettePx(1.5f).descLine));
    check(approx(card150.textColumnWidth, 199.5) && approx(card150.cardHeight, 97.0),
          "palette two-line card remains border-box safe at 150% DPI");
  }

  // Tooltips prefer the right of the card and are never allowed to obscure it. If a detached
  // viewport offers no non-overlapping slot, the redundant tooltip is suppressed.
  {
    const BuilderPaletteRect card{{10.0f, 20.0f}, {210.0f, 85.0f}};
    const BuilderPaletteSize tooltip{100.0f, 30.0f};
    const BuilderPaletteTooltipPlacement right = placeBuilderPaletteTooltip(
        card, tooltip, {{0.0f, 0.0f}, {800.0f, 600.0f}}, 8.0f);
    check(right.visible && approx(right.pos.x, 218.0) && approx(right.pos.y, 20.0),
          "palette tooltip sits just right of the card when the viewport has room");

    const BuilderPaletteTooltipPlacement narrow = placeBuilderPaletteTooltip(
        card, tooltip, {{0.0f, 0.0f}, {215.0f, 200.0f}}, 8.0f);
    check(!narrow.visible,
          "palette tooltip is suppressed rather than covering cards in a narrow viewport");
    check(kBuilderPaletteShowsScrollbarOnOverflow,
          "palette keeps web overflow-y:auto behavior instead of hiding its scrollbar");
  }
}

void builderLifetime() {
  using namespace cryo::app;
  using namespace cryostudio::ui;

  AppState app;
  app.setGraph({makeNode("compressor-1", PartKind::Compressor, {25.0, 35.0})}, {});
  app.setSelectedNode(std::string("compressor-1"));
  const std::uint64_t cycleRevision = app.cycleInputRevision;
  const std::uint64_t plateRevision = app.plateInputRevision;
  const bool cycleStale = app.cycleStale;

  BuilderUiState state;
  state.canvas.view = ViewTransform{120.0, -45.0, 1.7};
  state.canvas.needFitView = false;
  state.canvas.selectedEdgeId = std::string("edge-local-selection");
  state.canvas.drag = DragKind::Wire;
  state.canvas.dragNodeId = "compressor-1";
  state.canvas.dragGrabOffset = {3.0, 4.0};
  state.canvas.wire = WireDraft{"compressor-1", "out", true, {90.0, 80.0}};
  state.canvas.lastPointerScreen = {55.0, 65.0};
  state.canvas.dragMoved = true;
  state.canvasSizeScreen = {800.0, 600.0};
  setInspectorDraftScope(state.inspector, std::string("compressor-1"));
  inspectorFieldDraft(state.inspector, 31).editing = true;

  builderViewUnmounted(state);

  check(app.selectedNodeId == std::optional<std::string>("compressor-1"),
        "Builder unmount preserves authoritative node selection");
  check(app.nodes.size() == 1 && approx(app.nodes[0].position.x, 25.0) &&
            approx(app.nodes[0].position.y, 35.0),
        "Builder unmount preserves already-committed graph position");
  check(app.cycleInputRevision == cycleRevision && app.plateInputRevision == plateRevision &&
            app.cycleStale == cycleStale,
        "Builder unmount does not invalidate simulation inputs or results");

  check(approx(state.canvas.view.x, 0.0) && approx(state.canvas.view.y, 0.0) &&
            approx(state.canvas.view.zoom, 1.0) && state.canvas.needFitView,
        "Builder unmount resets the old viewport and requests a remount fit");
  check(!state.canvas.selectedEdgeId.has_value() && state.canvas.drag == DragKind::None &&
            state.canvas.dragNodeId.empty() && approx(state.canvas.dragGrabOffset.x, 0.0) &&
            approx(state.canvas.dragGrabOffset.y, 0.0) && !state.canvas.wire.has_value() &&
            approx(state.canvas.lastPointerScreen.x, 0.0) &&
            approx(state.canvas.lastPointerScreen.y, 0.0) && !state.canvas.dragMoved,
        "Builder unmount drops edge selection and every in-flight gesture field");
  check(approx(state.canvasSizeScreen.x, 0.0) && approx(state.canvasSizeScreen.y, 0.0) &&
            state.inspector.fields.empty() && !state.inspector.scope.has_value(),
        "Builder unmount drops cached canvas geometry and Inspector drafts");

  const Vec2 canvasSize{800.0, 600.0};
  const GraphLayout layout = layoutGraph(app.nodes, stubMeasurer());
  const ViewTransform expected = fitViewTransform(graphBounds(layout), canvasSize);
  beginFrame(state.canvas, layout, canvasSize);
  check(!state.canvas.needFitView && approx(state.canvas.view.x, expected.x) &&
            approx(state.canvas.view.y, expected.y) &&
            approx(state.canvas.view.zoom, expected.zoom),
        "first frame after remount consumes the request and fits the live graph");

  builderViewUnmounted(state);
  builderViewUnmounted(state);
  check(state.canvas.needFitView && !state.canvas.selectedEdgeId.has_value() &&
            state.inspector.fields.empty(),
        "Builder unmount is idempotent");
  beginFrame(state.canvas, GraphLayout{}, canvasSize);
  check(!state.canvas.needFitView && approx(state.canvas.view.x, 0.0) &&
            approx(state.canvas.view.y, 0.0) && approx(state.canvas.view.zoom, 1.0),
        "empty graph remount consumes the request into the ReactFlow identity viewport");
}

}  // namespace

// E15/M3 (D-E15-10): the Evaporator Inspector readback rows — every string the panel shows,
// pinned here; present IFF the loop result carries a secondary block; the cycle rows IFF the
// sink was fromCycle; the note names the sink kind, the evaluation count and the apply scope.
void evaporatorLoopReadbackRows() {
  using namespace cryostudio::ui;
  check(!evaporatorLoopReadback(nullptr, "IPA").has_value(), "readback: no loop result ⇒ none");
  cryo::PlateLoopResult plain;
  plain.ok = true;
  check(!evaporatorLoopReadback(&plain, "IPA").has_value(), "readback: no secondary block ⇒ none");

  cryo::PlateLoopResult r;
  r.ok = true;
  cryo::SecondaryLoopResult s;
  s.supply.temperature = 252.7675004327522;
  s.ret.temperature = 253.09057214463661;
  s.mdot = 0.27641361500517464;
  s.closureIterations = 6;
  s.closureConverged = true;
  r.secondary = s;
  // Setpoint-shaped block: four rows, no apply scope.
  {
    const auto rb = evaporatorLoopReadback(&r, "IPA");
    check(rb.has_value() && rb->rows.size() == 4, "readback setpoint: four rows");
    if (rb.has_value() && rb->rows.size() == 4) {
      check(rb->rows[0].label == "Supply T" && rb->rows[0].value == "-20.38 °C", "readback: Supply T");
      check(rb->rows[1].label == "Return T" && rb->rows[1].value == "-20.06 °C", "readback: Return T");
      check(rb->rows[2].label == "Coolant ṁ" && rb->rows[2].value == "276.4 g/s", "readback: coolant flow");
      check(rb->rows[3].label == "Fluid" && rb->rows[3].value == "IPA", "readback: fluid");
      check(rb->note == "From secondary loop (setpoint sink): 6 closure evaluations, converged.",
            "readback setpoint: note");
    }
  }
  // fromCycle block: the capacity rate and the three cycle rows, the apply scope in the note.
  {
    r.secondary->sinkCapacityRate = 618.39631361439217;
    cryo::SecondaryCycleSink c;
    c.Te = 251.89662947475622;
    c.Qevap = 200.00005583620967;
    c.COP = 2.5374322019471625;
    r.secondary->cycle = c;
    const auto rb = evaporatorLoopReadback(&r, "IPA");
    check(rb.has_value() && rb->rows.size() == 8, "readback fromCycle: eight rows");
    if (rb.has_value() && rb->rows.size() == 8) {
      check(rb->rows[4].label == "Medium ṁ·cp" && rb->rows[4].value == "618.4 W/K", "readback: capacity rate");
      check(rb->rows[5].label == "Coupled Te" && rb->rows[5].value == "-21.25 °C", "readback: coupled Te");
      // fmtQ goes through jsNumberString: a whole number prints without a trailing ".0".
      check(rb->rows[6].label == "Coupled Qevap" && rb->rows[6].value == "200 W", "readback: coupled Qevap");
      check(rb->rows[7].label == "Coupled COP" && rb->rows[7].value == "2.54", "readback: coupled COP");
      check(rb->note == "From secondary loop (from-cycle sink): 6 closure evaluations, converged. "
                        "The Loop card's 'Apply return T and ṁ·cp to Evaporator part' button "
                        "writes Return T and Medium ṁ·cp into this part (the "
                        "--apply-loop-to-evaporator flag does the same without the window).",
            "readback fromCycle: note");
    }
  }
  // An unconverged, refused UA run: the note says so.
  {
    r.secondary->cycle.reset();
    r.secondary->closureConverged = false;
    r.secondary->closureIterations = 1;
    r.ok = false;
    const auto rb = evaporatorLoopReadback(&r, "MEG-30%");
    check(rb.has_value() && rb->rows.size() == 5 && rb->rows[3].value == "MEG-30%",
          "readback UA: five rows with the fluid name");
    check(rb.has_value() &&
              rb->note == "From secondary loop (evaporator-UA sink): 1 closure evaluation, NOT "
                          "converged — the loop run refused. The Loop card's 'Apply return T and "
                          "ṁ·cp to Evaporator part' button writes Return T and Medium ṁ·cp into "
                          "this part (the --apply-loop-to-evaporator flag does the same without "
                          "the window).",
          "readback UA refused: note");
    // The AUTHORED sink kind wins over the result shape: a fromCycle pass that failed before its
    // cycle block was set carries a capacity rate and no cycle, which the shape alone would name
    // "evaporator-UA sink".
    const auto fc = evaporatorLoopReadback(&r, "MEG-30%", cryo::SinkKind::FromCycle);
    check(fc.has_value() && fc->note.rfind("From secondary loop (from-cycle sink): 1 closure "
                                           "evaluation, NOT converged — the loop run refused.", 0) == 0,
          "readback: the authored sink kind names a failed fromCycle pass correctly");
    const auto sp = evaporatorLoopReadback(&r, "MEG-30%", cryo::SinkKind::Setpoint);
    check(sp.has_value() && sp->note.find("apply-loop-to-evaporator") == std::string::npos,
          "readback: an authored setpoint sink is not bound — no apply sentence");
  }
}

// E17 1B.5 (spec 1B acceptance test 9): an undo or redo restore is not a remount. The viewport
// survives, the gesture and the drafts go, and only a dangling edge selection is cleared.
void builderEditRestoredKeepsView() {
  using namespace cryo::app;
  using namespace cryostudio::ui;

  const DemoDesign* demo = findDemo("r290-chiller-1kw");
  check(demo != nullptr, "the r290-chiller-1kw demo exists");
  if (demo == nullptr) return;
  AppState app;
  app.setGraph(demo->nodes, demo->edges);
  app.setSelectedNode(demo->nodes.front().id);
  const std::uint64_t cycleRevision = app.cycleInputRevision;
  const std::uint64_t plateRevision = app.plateInputRevision;
  const bool cycleStale = app.cycleStale;
  const std::optional<std::string> selectedNode = app.selectedNodeId;

  auto makeState = [&](const std::string& edgeId) {
    BuilderUiState state;
    state.canvas.view = ViewTransform{120.0, -45.0, 1.7};
    state.canvas.needFitView = false;
    state.canvas.selectedEdgeId = edgeId;
    state.canvas.drag = DragKind::Node;
    state.canvas.dragNodeId = demo->nodes.front().id;
    state.canvas.dragGrabOffset = {3.0, 4.0};
    state.canvas.wire = WireDraft{demo->nodes.front().id, "out", true, {90.0, 80.0}};
    state.canvas.lastPointerScreen = {55.0, 65.0};
    state.canvas.dragMoved = true;
    state.canvasSizeScreen = {800.0, 600.0};
    setInspectorDraftScope(state.inspector, demo->nodes.front().id);
    inspectorFieldDraft(state.inspector, 31).editing = true;
    return state;
  };

  {
    BuilderUiState state = makeState("edge-not-in-the-graph");
    builderEditRestored(state, app);
    check(approx(state.canvas.view.x, 120.0) && approx(state.canvas.view.y, -45.0) &&
              approx(state.canvas.view.zoom, 1.7) && !state.canvas.needFitView,
          "builderEditRestored keeps pan and zoom and requests no refit");
    check(approx(state.canvasSizeScreen.x, 800.0) && approx(state.canvasSizeScreen.y, 600.0),
          "builderEditRestored keeps the canvas size");
    check(state.canvas.drag == DragKind::None && state.canvas.dragNodeId.empty() &&
              approx(state.canvas.dragGrabOffset.x, 0.0) &&
              approx(state.canvas.dragGrabOffset.y, 0.0) && !state.canvas.wire.has_value() &&
              approx(state.canvas.lastPointerScreen.x, 0.0) &&
              approx(state.canvas.lastPointerScreen.y, 0.0) && !state.canvas.dragMoved,
          "builderEditRestored clears the drag, the wire, the pointer and dragMoved");
    check(state.inspector.fields.empty() && !state.inspector.scope.has_value(),
          "builderEditRestored drops the Inspector drafts and scope");
    check(!state.canvas.selectedEdgeId.has_value(),
          "builderEditRestored clears an edge selection that names no edge");
    check(app.cycleInputRevision == cycleRevision && app.plateInputRevision == plateRevision &&
              app.cycleStale == cycleStale && app.selectedNodeId == selectedNode,
          "builderEditRestored does not touch the AppState");
  }
  {
    BuilderUiState state = makeState("demo1-e-comp-cond");
    builderEditRestored(state, app);
    check(state.canvas.selectedEdgeId == std::optional<std::string>("demo1-e-comp-cond"),
          "builderEditRestored keeps the selection of an edge that still exists");
    check(approx(state.canvas.view.zoom, 1.7) && !state.canvas.needFitView &&
              state.canvas.drag == DragKind::None,
          "builderEditRestored with a surviving edge still keeps the view and clears the drag");
  }
}

int main() {
  inspectorLifetime();
  deferredInspectorOrdering();
  paletteLayoutContract();
  builderLifetime();
  evaporatorLoopReadbackRows();  // E15/M3
  builderEditRestoredKeepsView();  // E17 1B.5
  return failures == 0 ? 0 : 1;
}
