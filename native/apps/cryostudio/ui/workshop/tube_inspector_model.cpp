// ============================================================================================
// tube_inspector_model.cpp - pure Tube Inspector formatting and gauge-change policy.
// ============================================================================================
#include "ui/workshop/tube_inspector_model.hpp"

#include <numbers>
#include <utility>

#include "cryo/app/compile.hpp"
#include "cryo/app/tubes/resolveRoute.hpp"
#include "cryo/app/units.hpp"

namespace cryostudio::ui {

namespace {

using cryo::app::PartEdge;
using cryo::app::PartNode;
using cryo::app::TubeCollision;
using cryo::app::TubeRoute;
using cryo::app::WorkshopSelection;
using cryo::app::fmt;
using cryo::app::fmtMdot;
using cryo::app::fmtMm;
using cryo::app::fmtP;
using cryo::app::fmtT;
using cryo::app::tubes::RouteGeometry;
using cryo::app::tubes::TubeGauge;
using cryo::app::workshop::SegmentLive;
using cryo::app::workshop::SegmentRole;

// Byte-verbatim UTF-8 display fragments. Keeping non-ASCII bytes explicit makes this source
// independent of the compiler's execution/source encoding.
const std::string kArrow = "\xE2\x86\x92";
const std::string kDegree = "\xC2\xB0";
const std::string kDelta = "\xCE\x94";
const std::string kDiameter = "\xE2\x8C\x80";
const std::string kEmDash = "\xE2\x80\x94";

constexpr const char* kHeading = "Tube";
constexpr const char* kEmptyHint = "Select a tube to inspect it.";

const PartNode* findNode(const std::vector<PartNode>& nodes, const std::string& id) {
  for (const PartNode& node : nodes) {
    if (node.id == id) return &node;
  }
  return nullptr;
}

const PartEdge* findEdge(const std::vector<PartEdge>& edges, const std::string& id) {
  for (const PartEdge& edge : edges) {
    if (edge.id == id) return &edge;
  }
  return nullptr;
}

std::optional<std::string> selectedTubeEdgeId(
    const std::optional<WorkshopSelection>& selected) {
  if (!selected.has_value()) return std::nullopt;
  if (selected->kind != WorkshopSelection::Kind::Tube &&
      selected->kind != WorkshopSelection::Kind::Waypoint) {
    return std::nullopt;
  }
  return selected->id;
}

const TubeGauge& canonicalGauge(const std::string& gaugeId) {
  const TubeGauge* gauge = cryo::app::tubes::gaugeById(gaugeId);
  if (gauge != nullptr) return *gauge;
  return *cryo::app::tubes::gaugeById(cryo::app::tubes::kDefaultGaugeId);
}

std::vector<TubeInspectorGaugeOption> gaugeOptions() {
  std::vector<TubeInspectorGaugeOption> options;
  options.reserve(cryo::app::tubes::tubeGauges().size());
  for (const TubeGauge& gauge : cryo::app::tubes::tubeGauges()) {
    options.push_back({gauge.id, gauge.label});
  }
  return options;
}

std::string segmentLabel(SegmentRole segment) {
  switch (segment) {
    case SegmentRole::Suction: return "Suction line";
    case SegmentRole::Discharge: return "Discharge line";
    case SegmentRole::Liquid: return "Liquid line";
    case SegmentRole::TwoPhase: return "Two-phase line";
  }
  return cryo::app::workshop::toString(segment);
}

TubeInspectorLiveView presentLive(const SegmentLive& live, bool stale) {
  TubeInspectorLiveView view;
  view.heading = segmentLabel(live.segment);
  if (stale) view.staleBadge = "stale";
  view.readouts = {
      {"Temperature", live.tStart == live.tEnd
                          ? fmtT(live.tPoint)
                          : fmtT(live.tStart) + " " + kArrow + " " + fmtT(live.tEnd)},
      {"Pressure", fmtP(live.pressure)},
  };
  if (live.pressureDrop.has_value()) {
    view.readouts.push_back(
        {"Line " + kDelta + "P", fmt(*live.pressureDrop / 1000.0, 2) + " kPa"});
  }
  view.readouts.push_back({"Mass flow", fmtMdot(live.massFlow)});
  if (stale) {
    view.staleHint =
        "Design changed since the last solve " + kEmDash + " values are stale; re-run.";
  }
  return view;
}

std::string violationLocation(int waypointIndex, std::size_t waypointCount) {
  if (waypointIndex < 0) return "Start lead-out";
  if (static_cast<std::size_t>(waypointIndex) >= waypointCount) return "End lead-out";
  return "Waypoint " + std::to_string(waypointIndex + 1);
}

TubeInspectorBendView presentBends(const RouteGeometry* geometry, std::size_t waypointCount) {
  if (geometry != nullptr && !geometry->violations.empty()) {
    TubeInspectorBendViolationsView view;
    view.heading = "Min-bend violations";
    view.items.reserve(geometry->violations.size());
    for (const cryo::app::tubes::RouteViolation& violation : geometry->violations) {
      view.items.push_back(violationLocation(violation.waypointIndex, waypointCount) +
                           ": radius " + fmtMm(violation.achievedRadius) + " < required " +
                           fmtMm(violation.requiredRadius));
    }
    view.hint =
        "Bends tighter than the gauge minimum are painted red. They don't block simulation "
        "but aren't physically bendable at this radius.";
    return view;
  }
  if (geometry != nullptr) {
    return TubeInspectorBendOkView{"No min-bend violations."};
  }
  return TubeInspectorBendUnplacedView{"Tube endpoints are not placed yet."};
}

std::optional<TubeInspectorCollisionView> presentCollisions(
    const std::string& edgeId, const std::vector<TubeCollision>& allCollisions,
    const std::vector<PartNode>& nodeById) {
  TubeInspectorCollisionView view;
  view.heading = "Collisions";
  for (const TubeCollision& collision : allCollisions) {
    if (collision.edgeId != edgeId) continue;
    if (collision.kind != TubeCollision::Kind::Part) {
      view.items.push_back("Crosses another tube " + kEmDash +
                           " offset a waypoint or change decks");
      continue;
    }
    const PartNode* node = findNode(nodeById, collision.otherId);
    view.items.push_back("Passes through " +
                         (node != nullptr ? cryo::app::partName(*node) : collision.otherId) +
                         " " + kEmDash + " move the part or reroute");
  }
  if (view.items.empty()) return std::nullopt;
  return view;
}

}  // namespace

TubeInspectorView presentTubeInspector(const TubeInspectorPresentationInput& input) {
  const std::optional<std::string> selectedEdgeId = selectedTubeEdgeId(input.selected);
  if (!selectedEdgeId.has_value()) {
    return TubeInspectorEmptyView{kHeading, kEmptyHint};
  }

  const PartEdge* edge = findEdge(input.edges, *selectedEdgeId);
  if (edge == nullptr) {
    return TubeInspectorMissingView{TubeInspectorMissingReason::Edge, *selectedEdgeId,
                                    kHeading, kEmptyHint};
  }
  const TubeRoute* route = input.routes.find(*selectedEdgeId);
  if (route == nullptr) {
    return TubeInspectorMissingView{TubeInspectorMissingReason::Route, *selectedEdgeId,
                                    kHeading, kEmptyHint};
  }

  const std::optional<cryo::app::tubes::ResolvedRoute> resolved =
      cryo::app::tubes::resolveRoute(*edge, *route, input.nodeById, input.transforms);
  const RouteGeometry* geometry = resolved.has_value() ? &resolved->geometry : nullptr;
  // Design loading sanitizes invalid ids, but defensive presentation and geometry must agree on
  // the same canonical 3/8 fallback.
  const TubeGauge& gauge = canonicalGauge(route->gaugeId);
  const PartNode* source = findNode(input.nodeById, edge->source);
  const PartNode* target = findNode(input.nodeById, edge->target);

  TubeInspectorReadyView view;
  view.heading = kHeading;
  view.edgeId = *selectedEdgeId;
  view.run = (source != nullptr ? cryo::app::partName(*source) : edge->source) + " " +
             kArrow + " " +
             (target != nullptr ? cryo::app::partName(*target) : edge->target);
  view.gauge = {"Gauge", gauge.id, gaugeOptions()};
  view.readouts = {
      {"Inner " + kDiameter, fmtMm(cryo::app::tubes::innerDiameter(gauge))},
      {"Min bend R", fmtMm(gauge.minBendRadius)},
      {"Developed length", geometry != nullptr ? fmtMm(geometry->developedLength) : kEmDash},
      {"Bends",
       geometry != nullptr
           ? std::to_string(geometry->bendCount) + " (" +
                 fmt((geometry->totalBendAngle * 180.0) / std::numbers::pi, 0) + kDegree + ")"
           : kEmDash},
      {"Waypoints", std::to_string(route->waypoints.size())},
      {"Routing", route->autoRouted ? "auto" : "manual"},
  };
  if (const SegmentLive* live = input.liveBinding.segments.find(*selectedEdgeId)) {
    view.live = presentLive(*live, input.liveBinding.stale);
  }
  view.bends = presentBends(geometry, route->waypoints.size());
  view.collisions = presentCollisions(*selectedEdgeId, input.collisions, input.nodeById);
  view.deleteAction = {"Delete tube", "Remove this tube (deletes the graph edge)"};
  return view;
}

TubeGaugeChangePlan planTubeGaugeChange(const TubeGaugeChangeInput& input) {
  if (input.gaugeId == input.route.gaugeId ||
      cryo::app::tubes::gaugeById(input.gaugeId) == nullptr) {
    return TubeGaugeChangeNoop{};
  }

  TubeRoute nextRoute = input.route;
  nextRoute.gaugeId = input.gaugeId;
  const std::optional<cryo::app::tubes::ResolvedRoute> resolved =
      cryo::app::tubes::resolveRoute(input.edge, nextRoute, input.nodeById, input.transforms);

  TubeGaugeChange change;
  change.edgeId = input.edgeId;
  change.route = std::move(nextRoute);
  if (resolved.has_value()) {
    change.writeback = TubeGaugeChangeWriteback{resolved->geometry, resolved->gauge};
  }
  return change;
}

bool applyTubeGaugeChangePlan(const TubeGaugeChangePlan& plan,
                              const TubeGaugeChangeAdapter& adapter) {
  const auto* change = std::get_if<TubeGaugeChange>(&plan);
  if (change == nullptr) return false;

  adapter.setRoute(change->edgeId, change->route);
  if (change->writeback.has_value() && adapter.schedule) {
    adapter.schedule(change->edgeId, change->writeback->geometry,
                     change->writeback->gauge);
  }
  return true;
}

}  // namespace cryostudio::ui
