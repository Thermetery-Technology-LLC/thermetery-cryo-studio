// ============================================================================================
// tube_inspector_model_test.cpp - native mirror of tubeInspectorModel.test.ts.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "ui/workshop/tube_inspector_model.hpp"

namespace {

using cryo::app::OrderedRecord;
using cryo::app::PartEdge;
using cryo::app::PartKind;
using cryo::app::PartNode;
using cryo::app::PartTransform;
using cryo::app::TubeCollision;
using cryo::app::TubeRoute;
using cryo::app::WorkshopSelection;
using cryo::app::workshop::SegmentLive;
using cryo::app::workshop::SegmentRole;
using cryostudio::ui::TubeGaugeChangeAdapter;
using cryostudio::ui::TubeGaugeChange;
using cryostudio::ui::TubeGaugeChangeInput;
using cryostudio::ui::TubeGaugeChangeNoop;
using cryostudio::ui::TubeGaugeChangePlan;
using cryostudio::ui::TubeInspectorBendOkView;
using cryostudio::ui::TubeInspectorBendUnplacedView;
using cryostudio::ui::TubeInspectorBendViolationsView;
using cryostudio::ui::TubeInspectorEmptyView;
using cryostudio::ui::TubeInspectorLiveInput;
using cryostudio::ui::TubeInspectorMissingReason;
using cryostudio::ui::TubeInspectorMissingView;
using cryostudio::ui::TubeInspectorPresentationInput;
using cryostudio::ui::TubeInspectorReadout;
using cryostudio::ui::TubeInspectorReadyView;
using cryostudio::ui::TubeInspectorView;

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

const std::string kArrow = "\xE2\x86\x92";
const std::string kDegree = "\xC2\xB0";
const std::string kDelta = "\xCE\x94";
const std::string kDiameter = "\xE2\x8C\x80";
const std::string kDoublePrime = "\xE2\x80\xB3";
const std::string kEmDash = "\xE2\x80\x94";

PartNode node(std::string id, PartKind kind) {
  PartNode result;
  result.id = std::move(id);
  result.data = cryo::app::defaultPartData(kind);
  return result;
}

PartEdge edge(std::string id, const PartNode& source, const PartNode& target) {
  PartEdge result;
  result.id = std::move(id);
  result.source = source.id;
  result.sourceHandle = "out";
  result.target = target.id;
  result.targetHandle = "in";
  return result;
}

struct Fixture {
  std::optional<WorkshopSelection> selected;
  std::vector<PartNode> nodes;
  std::vector<PartEdge> edges;
  OrderedRecord<TubeRoute> routes;
  OrderedRecord<PartTransform> transforms;
  std::vector<TubeCollision> collisions;
  OrderedRecord<SegmentLive> segments;
  bool stale{false};
};

Fixture fixture() {
  Fixture result;
  result.nodes = {
      node("compressor-1", PartKind::Compressor),
      node("condenser-2", PartKind::Condenser),
  };
  result.edges = {edge("edge-1", result.nodes[0], result.nodes[1])};
  result.routes.upsert("edge-1", TubeRoute{{}, "3/8", true});
  result.transforms.upsert("compressor-1", PartTransform{{0.0, 0.0, 0.0}, 0.0});
  result.transforms.upsert("condenser-2", PartTransform{{0.8, 0.08, 0.0}, 0.0});
  result.selected = WorkshopSelection{WorkshopSelection::Kind::Tube, "edge-1", std::nullopt};
  return result;
}

TubeInspectorPresentationInput presentationInput(const Fixture& data) {
  return TubeInspectorPresentationInput{
      data.selected,
      data.edges,
      data.routes,
      data.nodes,
      data.transforms,
      data.collisions,
      TubeInspectorLiveInput{data.segments, data.stale},
  };
}

TubeInspectorReadyView ready(const Fixture& data) {
  TubeInspectorView view = cryostudio::ui::presentTubeInspector(presentationInput(data));
  const auto* result = std::get_if<TubeInspectorReadyView>(&view);
  check(result != nullptr, "presentation branch is ready");
  return result != nullptr ? *result : TubeInspectorReadyView{};
}

SegmentLive segment() {
  SegmentLive result;
  result.loopId = "compressor-1";
  result.segment = SegmentRole::Suction;
  result.tStart = 280.0;
  result.tEnd = 280.0;
  result.tPoint = 281.0;
  result.pressure = 800000.0;
  result.massFlow = 0.01234;
  return result;
}

bool sameReadouts(const std::vector<TubeInspectorReadout>& actual,
                  const std::vector<TubeInspectorReadout>& expected) {
  if (actual.size() != expected.size()) return false;
  for (std::size_t index = 0; index < actual.size(); ++index) {
    if (actual[index].label != expected[index].label ||
        actual[index].value != expected[index].value) {
      return false;
    }
  }
  return true;
}

const TubeInspectorReadout* readout(const TubeInspectorReadyView& view,
                                    const std::string& label) {
  for (const TubeInspectorReadout& candidate : view.readouts) {
    if (candidate.label == label) return &candidate;
  }
  return nullptr;
}

TubeGaugeChangeInput gaugeInput(const Fixture& data, std::string gaugeId) {
  return TubeGaugeChangeInput{"edge-1", data.edges[0], *data.routes.find("edge-1"),
                              std::move(gaugeId), data.nodes, data.transforms};
}

void testSelectionAndOwnership() {
  {
    Fixture data = fixture();
    data.selected.reset();
    const TubeInspectorView view =
        cryostudio::ui::presentTubeInspector(presentationInput(data));
    const auto* empty = std::get_if<TubeInspectorEmptyView>(&view);
    check(empty != nullptr && empty->heading == "Tube" &&
              empty->hint == "Select a tube to inspect it.",
          "no selection presents exact empty copy");
  }
  {
    Fixture data = fixture();
    data.selected =
        WorkshopSelection{WorkshopSelection::Kind::Part, "compressor-1", std::nullopt};
    const TubeInspectorView view =
        cryostudio::ui::presentTubeInspector(presentationInput(data));
    const auto* empty = std::get_if<TubeInspectorEmptyView>(&view);
    check(empty != nullptr && empty->heading == "Tube" &&
              empty->hint == "Select a tube to inspect it.",
          "part selection presents exact empty copy");
  }
  {
    Fixture data = fixture();
    data.selected =
        WorkshopSelection{WorkshopSelection::Kind::Tube, "gone-edge", std::nullopt};
    const TubeInspectorView view =
        cryostudio::ui::presentTubeInspector(presentationInput(data));
    const auto* missing = std::get_if<TubeInspectorMissingView>(&view);
    check(missing != nullptr && missing->reason == TubeInspectorMissingReason::Edge &&
              missing->edgeId == "gone-edge" && missing->heading == "Tube" &&
              missing->hint == "Select a tube to inspect it.",
          "missing edge is distinguished while preserving empty copy");
  }
  {
    Fixture data = fixture();
    data.routes.clear();
    const TubeInspectorView view =
        cryostudio::ui::presentTubeInspector(presentationInput(data));
    const auto* missing = std::get_if<TubeInspectorMissingView>(&view);
    check(missing != nullptr && missing->reason == TubeInspectorMissingReason::Route &&
              missing->edgeId == "edge-1" && missing->heading == "Tube" &&
              missing->hint == "Select a tube to inspect it.",
          "missing route is distinguished while preserving empty copy");
  }
  {
    Fixture data = fixture();
    const TubeInspectorReadyView tube = ready(data);
    data.selected = WorkshopSelection{WorkshopSelection::Kind::Waypoint, "edge-1", 7};
    const TubeInspectorReadyView waypoint = ready(data);
    check(waypoint.edgeId == tube.edgeId && waypoint.run == tube.run &&
              waypoint.gauge.currentValue == tube.gauge.currentValue &&
              sameReadouts(waypoint.readouts, tube.readouts),
          "tube and interior-waypoint selections share one inspector owner");
  }
}

void testReadyPresentation() {
  {
    const TubeInspectorReadyView view = ready(fixture());
    check(view.heading == "Tube" && view.edgeId == "edge-1" &&
              view.run == "Compressor 1 " + kArrow + " Condenser 2",
          "ready heading, edge id, and endpoint names are exact");
    check(view.gauge.label == "Gauge" && view.gauge.currentValue == "3/8" &&
              view.gauge.options.size() == 6,
          "gauge label, current value, and option count are exact");
    const std::vector<std::string> ids{"1/4", "3/8", "1/2", "5/8", "3/4", "7/8"};
    bool optionsExact = view.gauge.options.size() == ids.size();
    for (std::size_t index = 0; optionsExact && index < ids.size(); ++index) {
      optionsExact = view.gauge.options[index].value == ids[index] &&
                     view.gauge.options[index].label == ids[index] + kDoublePrime + " ACR";
    }
    check(optionsExact, "gauge options preserve web catalog order and UTF-8 labels");
    check(sameReadouts(
              view.readouts,
              {{"Inner " + kDiameter, "7.9 mm"},
               {"Min bend R", "33.3 mm"},
               {"Developed length", "570 mm"},
               {"Bends", "0 (0" + kDegree + ")"},
               {"Waypoints", "0"},
               {"Routing", "auto"}}),
          "readout order, units, precision, and geometry are exact");
    const auto* bends = std::get_if<TubeInspectorBendOkView>(&view.bends);
    check(bends != nullptr && bends->message == "No min-bend violations.",
          "resolved route with no violation presents ok copy");
    check(!view.live.has_value() && !view.collisions.has_value(),
          "absent live data and collisions remain absent");
    check(view.deleteAction.label == "Delete tube" &&
              view.deleteAction.title == "Remove this tube (deletes the graph edge)",
          "delete action owns exact label and title");
  }
  {
    Fixture data = fixture();
    TubeRoute invalid = *data.routes.find("edge-1");
    invalid.gaugeId = "bogus";
    data.routes.upsert("edge-1", invalid);
    const TubeInspectorReadyView view = ready(data);
    check(view.gauge.currentValue == cryo::app::tubes::kDefaultGaugeId &&
              view.readouts.size() >= 2 &&
              view.readouts[0].label == "Inner " + kDiameter &&
              view.readouts[0].value == "7.9 mm" &&
              view.readouts[1].label == "Min bend R" &&
              view.readouts[1].value == "33.3 mm",
          "invalid stored gauge uses canonical 3/8 display and geometry fallback");
  }
  {
    Fixture data = fixture();
    data.edges[0].source = "missing-compressor";
    data.nodes.erase(data.nodes.begin());
    const TubeInspectorReadyView view = ready(data);
    const TubeInspectorReadout* length = readout(view, "Developed length");
    const TubeInspectorReadout* bendsRow = readout(view, "Bends");
    const auto* bends = std::get_if<TubeInspectorBendUnplacedView>(&view.bends);
    check(view.run == "missing-compressor " + kArrow + " Condenser 2" &&
              length != nullptr && length->value == kEmDash && bendsRow != nullptr &&
              bendsRow->value == kEmDash && bends != nullptr &&
              bends->message == "Tube endpoints are not placed yet.",
          "missing endpoint falls back to id and presents unplaced route");
  }
}

void testLivePresentation() {
  {
    Fixture data = fixture();
    data.segments.upsert("edge-1", segment());
    const TubeInspectorReadyView view = ready(data);
    const std::vector<TubeInspectorReadout> expected{
        {"Temperature", "7.9 " + kDegree + "C"},
        {"Pressure", "8 bar"},
        {"Mass flow", "12.34 g/s"},
    };
    check(view.live.has_value() && view.live->heading == "Suction line" &&
              !view.live->staleBadge.has_value() && !view.live->staleHint.has_value() &&
              sameReadouts(view.live->readouts, expected),
          "equal endpoint temperatures use named point and omit optional delta-P");
  }
  {
    Fixture data = fixture();
    SegmentLive live = segment();
    live.segment = SegmentRole::TwoPhase;
    live.tStart = 280.0;
    live.tEnd = 290.0;
    live.pressure = 1234567.0;
    live.pressureDrop = 12345.0;
    live.massFlow = 0.001234;
    data.segments.upsert("edge-1", live);
    data.stale = true;
    const TubeInspectorReadyView view = ready(data);
    const std::vector<TubeInspectorReadout> expected{
        {"Temperature", "6.9 " + kDegree + "C " + kArrow + " 16.9 " + kDegree + "C"},
        {"Pressure", "12.35 bar"},
        {"Line " + kDelta + "P", "12.35 kPa"},
        {"Mass flow", "1.23 g/s"},
    };
    check(view.live.has_value() && view.live->heading == "Two-phase line" &&
              view.live->staleBadge == std::optional<std::string>("stale") &&
              sameReadouts(view.live->readouts, expected) &&
              view.live->staleHint ==
                  std::optional<std::string>("Design changed since the last solve " + kEmDash +
                                             " values are stale; re-run."),
          "range, optional delta-P, and stale copy are exact");
  }
  {
    Fixture data = fixture();
    SegmentLive live = segment();
    live.segment = SegmentRole::Discharge;
    data.segments.upsert("edge-1", live);
    check(ready(data).live->heading == "Discharge line", "discharge role label is exact");
    live.segment = SegmentRole::Liquid;
    data.segments.upsert("edge-1", live);
    check(ready(data).live->heading == "Liquid line", "liquid role label is exact");
  }
}

void testBendsCollisionsAndOwnedValues() {
  {
    Fixture data = fixture();
    data.nodes = {
        node("compressor-hairpin", PartKind::Compressor),
        node("condenser-hairpin", PartKind::Condenser),
    };
    data.edges = {edge("edge-1", data.nodes[0], data.nodes[1])};
    data.transforms.clear();
    data.transforms.upsert("compressor-hairpin",
                           PartTransform{{-0.09, -0.15, 0.0}, 0.0});
    data.transforms.upsert("condenser-hairpin",
                           PartTransform{{-0.14, 0.03, 0.0}, std::acos(-1.0)});
    data.routes.upsert("edge-1", TubeRoute{{{1.0, 0.0, 0.0}}, "3/8", false});
    const TubeInspectorReadyView view = ready(data);
    const TubeInspectorReadout* waypoints = readout(view, "Waypoints");
    const TubeInspectorReadout* routing = readout(view, "Routing");
    const auto* bends = std::get_if<TubeInspectorBendViolationsView>(&view.bends);
    check(waypoints != nullptr && waypoints->value == "1" && routing != nullptr &&
              routing->value == "manual" && bends != nullptr &&
              bends->heading == "Min-bend violations" && bends->items.size() == 1 &&
              bends->items[0] == "Waypoint 1: radius 24.9 mm < required 33.3 mm" &&
              bends->hint ==
                  "Bends tighter than the gauge minimum are painted red. They don't block "
                  "simulation but aren't physically bendable at this radius.",
          "manual hairpin presents exact violation label, radii, and hint");
  }
  {
    Fixture data = fixture();
    data.transforms.upsert("condenser-2", PartTransform{{-0.2, 0.08, 0.0}, 0.0});
    const TubeInspectorReadyView view = ready(data);
    const auto* bends = std::get_if<TubeInspectorBendViolationsView>(&view.bends);
    const std::vector<std::string> expected{
        "Start lead-out: radius 0 mm < required 33.3 mm",
        "End lead-out: radius 0 mm < required 33.3 mm",
    };
    check(bends != nullptr && bends->heading == "Min-bend violations" &&
              bends->items == expected,
          "start and end lead-out boundary labels are exact");
  }
  {
    Fixture data = fixture();
    data.collisions = {
        {"other-edge", TubeCollision::Kind::Tube, "edge-1"},
        {"edge-1", TubeCollision::Kind::Part, "condenser-2"},
        {"edge-1", TubeCollision::Kind::Part, "missing-part"},
        {"edge-1", TubeCollision::Kind::Tube, "edge-2"},
    };
    const TubeInspectorReadyView view = ready(data);
    check(view.collisions.has_value() && view.collisions->heading == "Collisions" &&
              view.collisions->items ==
                  std::vector<std::string>{
                      "Passes through Condenser 2 " + kEmDash + " move the part or reroute",
                      "Passes through missing-part " + kEmDash + " move the part or reroute",
                      "Crosses another tube " + kEmDash +
                          " offset a waypoint or change decks"},
          "collisions filter in store order and apply node-name fallback");
  }
  {
    Fixture data = fixture();
    data.collisions = {{"edge-1", TubeCollision::Kind::Part, "condenser-2"}};
    data.segments.upsert("edge-1", segment());
    TubeInspectorReadyView view = ready(data);
    data.nodes[0].id = "changed-source";
    data.edges[0].source = "changed-source";
    data.routes.find("edge-1")->gaugeId = "7/8";
    data.collisions.clear();
    data.segments.clear();
    check(view.run == "Compressor 1 " + kArrow + " Condenser 2" &&
              view.gauge.currentValue == "3/8" && view.live.has_value() &&
              view.collisions.has_value() &&
              view.collisions->items[0] ==
                  "Passes through Condenser 2 " + kEmDash + " move the part or reroute",
          "presentation owns all display values after input stores mutate");
  }
}

void testGaugeChangePlan() {
  {
    const Fixture data = fixture();
    const auto plan = cryostudio::ui::planTubeGaugeChange(gaugeInput(data, "3/8"));
    check(std::holds_alternative<TubeGaugeChangeNoop>(plan),
          "currently stored gauge id is an exact no-op");
  }
  {
    const Fixture data = fixture();
    const auto plan =
        cryostudio::ui::planTubeGaugeChange(gaugeInput(data, "not-a-gauge"));
    check(std::holds_alternative<TubeGaugeChangeNoop>(plan),
          "unknown requested gauge is rejected without invalid route state");
  }
  {
    Fixture data = fixture();
    const TubeRoute original = *data.routes.find("edge-1");
    auto plan = cryostudio::ui::planTubeGaugeChange(gaugeInput(data, "5/8"));
    const auto* change = std::get_if<TubeGaugeChange>(&plan);
    check(change != nullptr && change->edgeId == "edge-1" &&
              change->route == TubeRoute{{}, "5/8", true} &&
              *data.routes.find("edge-1") == original && change->writeback.has_value() &&
              change->writeback->gauge.id == "5/8" &&
              std::abs(change->writeback->geometry.developedLength - 0.57) < 1e-12,
          "real gauge change owns route replacement and new-gauge resolved writeback");
    data.routes.find("edge-1")->waypoints.push_back({9.0, 9.0, 9.0});
    check(change != nullptr && change->route.waypoints.empty(),
          "change plan owns route payload independently of source store");
  }
  {
    Fixture data = fixture();
    data.nodes.clear();
    const auto plan = cryostudio::ui::planTubeGaugeChange(gaugeInput(data, "1/2"));
    const auto* change = std::get_if<TubeGaugeChange>(&plan);
    check(change != nullptr && change->edgeId == "edge-1" &&
              change->route == TubeRoute{{}, "1/2", true} &&
              !change->writeback.has_value(),
          "unresolved change still updates store route and omits writeback");
  }
  {
    Fixture data = fixture();
    TubeRoute invalid = *data.routes.find("edge-1");
    invalid.gaugeId = "bogus";
    data.routes.upsert("edge-1", invalid);
    const auto plan = cryostudio::ui::planTubeGaugeChange(
        gaugeInput(data, cryo::app::tubes::kDefaultGaugeId));
    const auto* change = std::get_if<TubeGaugeChange>(&plan);
    check(change != nullptr && change->route.gaugeId == cryo::app::tubes::kDefaultGaugeId &&
              change->writeback.has_value() &&
              change->writeback->gauge.id == cryo::app::tubes::kDefaultGaugeId,
          "choosing canonical fallback sanitizes an invalid stored id");
  }
  {
    const Fixture data = fixture();
    const TubeGaugeChangePlan plan =
        cryostudio::ui::planTubeGaugeChange(gaugeInput(data, "5/8"));
    std::vector<std::string> calls;
    TubeRoute appliedRoute;
    std::string scheduledGauge;
    const TubeGaugeChangeAdapter adapter{
        [&](const std::string& edgeId, const TubeRoute& route) {
          calls.push_back("setRoute:" + edgeId);
          appliedRoute = route;
        },
        [&](const std::string& edgeId, const cryo::app::tubes::RouteGeometry&,
            const cryo::app::tubes::TubeGauge& gauge) {
          calls.push_back("schedule:" + edgeId);
          scheduledGauge = gauge.id;
        }};
    check(cryostudio::ui::applyTubeGaugeChangePlan(plan, adapter) &&
              calls == std::vector<std::string>{"setRoute:edge-1", "schedule:edge-1"} &&
              appliedRoute.gaugeId == "5/8" && scheduledGauge == "5/8",
          "change executor applies store route before resolved writeback");

    calls.clear();
    const TubeGaugeChangePlan noop = TubeGaugeChangeNoop{};
    check(!cryostudio::ui::applyTubeGaugeChangePlan(noop, adapter) && calls.empty(),
          "change executor reports no-op without side effects");
  }
  {
    Fixture data = fixture();
    data.nodes.clear();
    const TubeGaugeChangePlan unresolved =
        cryostudio::ui::planTubeGaugeChange(gaugeInput(data, "1/2"));
    std::vector<std::string> calls;
    const TubeGaugeChangeAdapter adapter{
        [&](const std::string&, const TubeRoute&) { calls.push_back("setRoute"); },
        [&](const std::string&, const cryo::app::tubes::RouteGeometry&,
            const cryo::app::tubes::TubeGauge&) { calls.push_back("schedule"); }};
    check(cryostudio::ui::applyTubeGaugeChangePlan(unresolved, adapter) &&
              calls == std::vector<std::string>{"setRoute"},
          "unresolved change executes store update without writeback");

    data = fixture();
    const TubeGaugeChangePlan resolved =
        cryostudio::ui::planTubeGaugeChange(gaugeInput(data, "5/8"));
    const TubeGaugeChangeAdapter noWriter{
        [&](const std::string&, const TubeRoute&) { calls.push_back("setRoute-no-writer"); },
        {}};
    check(cryostudio::ui::applyTubeGaugeChangePlan(resolved, noWriter) &&
              calls == std::vector<std::string>{"setRoute", "setRoute-no-writer"},
          "change executor tolerates an absent writeback owner");
  }
}

}  // namespace

int main() {
  testSelectionAndOwnership();
  testReadyPresentation();
  testLivePresentation();
  testBendsCollisionsAndOwnedValues();
  testGaugeChangePlan();
  return failures == 0 ? 0 : 1;
}
