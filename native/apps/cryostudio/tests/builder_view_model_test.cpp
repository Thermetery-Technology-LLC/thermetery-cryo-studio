// ============================================================================================
// builder_view_model_test.cpp — Builder/Inspector component-lifetime contract.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

#include "cryo/app/builder_layout.hpp"
#include "cryo/app/condenser_thermal.hpp"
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

int main() {
  inspectorLifetime();
  deferredInspectorOrdering();
  builderLifetime();
  return failures == 0 ? 0 : 1;
}
