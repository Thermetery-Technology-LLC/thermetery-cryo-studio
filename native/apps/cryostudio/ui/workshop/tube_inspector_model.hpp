// ============================================================================================
// Pure, display-ready Tube Inspector presentation and gauge-change policy.
//
// Mirrors src/ui/workshop/tubes/tubeInspectorModel.ts. The ImGui adapter owns dispatch and
// layout only; this model owns tube/waypoint selection, route resolution, display formatting,
// status branches, and the exact writeback payload produced by a gauge change.
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "cryo/app/workshop/workshop_live.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryostudio::ui {

struct TubeInspectorReadout {
  std::string label;
  std::string value;
};

struct TubeInspectorGaugeOption {
  std::string value;
  std::string label;
};

struct TubeInspectorGaugeView {
  std::string label;
  std::string currentValue;
  std::vector<TubeInspectorGaugeOption> options;
};

struct TubeInspectorLiveView {
  std::string heading;
  std::optional<std::string> staleBadge;
  std::vector<TubeInspectorReadout> readouts;
  std::optional<std::string> staleHint;
};

struct TubeInspectorBendViolationsView {
  std::string heading;
  std::vector<std::string> items;
  std::string hint;
};

struct TubeInspectorBendOkView {
  std::string message;
};

struct TubeInspectorBendUnplacedView {
  std::string message;
};

using TubeInspectorBendView =
    std::variant<TubeInspectorBendViolationsView, TubeInspectorBendOkView,
                 TubeInspectorBendUnplacedView>;

struct TubeInspectorCollisionView {
  std::string heading;
  std::vector<std::string> items;
};

struct TubeInspectorDeleteAction {
  std::string label;
  std::string title;
};

struct TubeInspectorEmptyView {
  std::string heading;
  std::string hint;
};

enum class TubeInspectorMissingReason { Edge, Route };

/// A selected tube/waypoint whose edge or route disappeared between store reads. It renders
/// with the empty-state copy; reason is adapter/test evidence only.
struct TubeInspectorMissingView {
  TubeInspectorMissingReason reason{TubeInspectorMissingReason::Edge};
  std::string edgeId;
  std::string heading;
  std::string hint;
};

struct TubeInspectorReadyView {
  std::string heading;
  std::string edgeId;
  std::string run;
  TubeInspectorGaugeView gauge;
  std::vector<TubeInspectorReadout> readouts;
  std::optional<TubeInspectorLiveView> live;
  TubeInspectorBendView bends;
  std::optional<TubeInspectorCollisionView> collisions;
  TubeInspectorDeleteAction deleteAction;
};

using TubeInspectorView =
    std::variant<TubeInspectorEmptyView, TubeInspectorMissingView, TubeInspectorReadyView>;

/// The Tube Inspector consumes only the segment/stale subset of LiveBinding, matching the web
/// model's input contract. References are read during the call only; every output value owns its
/// display data.
struct TubeInspectorLiveInput {
  const cryo::app::OrderedRecord<cryo::app::workshop::SegmentLive>& segments;
  bool stale{false};
};

struct TubeInspectorPresentationInput {
  std::optional<cryo::app::WorkshopSelection> selected;
  const std::vector<cryo::app::PartEdge>& edges;
  const cryo::app::OrderedRecord<cryo::app::TubeRoute>& routes;
  /// Native lookup source corresponding to the web model's ReadonlyMap `nodeById`.
  const std::vector<cryo::app::PartNode>& nodeById;
  const cryo::app::OrderedRecord<cryo::app::PartTransform>& transforms;
  const std::vector<cryo::app::TubeCollision>& collisions;
  TubeInspectorLiveInput liveBinding;
};

TubeInspectorView presentTubeInspector(const TubeInspectorPresentationInput& input);

struct TubeGaugeChangeInput {
  std::string edgeId;
  const cryo::app::PartEdge& edge;
  const cryo::app::TubeRoute& route;
  std::string gaugeId;
  /// Native lookup source corresponding to the web model's ReadonlyMap `nodeById`.
  const std::vector<cryo::app::PartNode>& nodeById;
  const cryo::app::OrderedRecord<cryo::app::PartTransform>& transforms;
};

struct TubeGaugeChangeNoop {};

struct TubeGaugeChangeWriteback {
  cryo::app::tubes::RouteGeometry geometry;
  cryo::app::tubes::TubeGauge gauge;
};

struct TubeGaugeChange {
  std::string edgeId;
  cryo::app::TubeRoute route;
  std::optional<TubeGaugeChangeWriteback> writeback;
};

using TubeGaugeChangePlan = std::variant<TubeGaugeChangeNoop, TubeGaugeChange>;

struct TubeGaugeChangeAdapter {
  /// Required route-store mutation. A change plan always invokes this first.
  std::function<void(const std::string&, const cryo::app::TubeRoute&)> setRoute;
  /// Optional because the native inspector can run without a writeback owner.
  std::function<void(const std::string&, const cryo::app::tubes::RouteGeometry&,
                     const cryo::app::tubes::TubeGauge&)>
      schedule;
};

/// Plan setRoute followed by optional debounced writeback. Exact stored-id equality and unknown
/// requested ids are no-ops. A known change still returns the route update when endpoints cannot
/// resolve, but its writeback is absent.
TubeGaugeChangePlan planTubeGaugeChange(const TubeGaugeChangeInput& input);

/// Execute a change plan in store-then-writeback order. Returns false for a no-op plan.
bool applyTubeGaugeChangePlan(const TubeGaugeChangePlan& plan,
                              const TubeGaugeChangeAdapter& adapter);

}  // namespace cryostudio::ui
