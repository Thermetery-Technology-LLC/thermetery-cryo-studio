// ============================================================================================
// deleteTube_test.cpp (labels cpu;app) — transliteration of src/ui/workshop/tubes/
// deleteTube.test.ts (81 lines), lane R2. The web suite runs against the REAL appStore +
// workshopStore; here a real AppState is built via setGraph and its WorkshopState member is
// seeded via syncToGraph (the beforeEach seed), one fresh AppState per case.
// ============================================================================================
#include <algorithm>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/deleteTube.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/workshop_state.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::tubes;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

PartNode node(const std::string& id, PartKind kind) {
  PartNode n;
  n.id = id;
  n.position = Vec2{0, 0};
  n.data = defaultPartData(kind);
  return n;
}

PartEdge tubeEdge() {
  PartEdge e;
  e.id = "e1";
  e.source = "compressor-1";
  e.sourceHandle = "out";
  e.target = "condenser-1";
  e.targetHandle = "in";
  return e;
}

// beforeEach seed: real graph via setGraph, workshop seeded via syncToGraph.
void seed(AppState& app) {
  const std::vector<PartNode> nodes = {node("compressor-1", PartKind::Compressor),
                                       node("condenser-1", PartKind::Condenser)};
  app.setGraph(nodes, {tubeEdge()});
  syncToGraph(app.workshop, app.nodes, app.edges);
}

/// The vi.fn() writeback mock — records cancel calls only.
class CancelSpy final : public RouteWriteback {
 public:
  explicit CancelSpy(const AppState& app) : app_(app) {}

  std::vector<std::string> cancelled;
  bool edgeExistedAtCancel{false};

  void schedule(const std::string&, const RouteGeometry&, const TubeGauge&, double) override {}
  void tick(double) override {}
  void flush(const std::string&) override {}
  void flushAll() override {}
  void cancel(const std::string& edgeId) override {
    edgeExistedAtCancel =
        std::any_of(app_.edges.begin(), app_.edges.end(), [&](const PartEdge& edge) {
          return edge.id == edgeId;
        });
    cancelled.push_back(edgeId);
  }
  void dispose() override {}

 private:
  const AppState& app_;
};

}  // namespace

int main() {
  {
    // 'removes the edge, marks the cycle stale, and clears the tube selection'
    AppState app;
    seed(app);
    select(app.workshop, WorkshopSelection{WorkshopSelection::Kind::Tube, "e1", std::nullopt});
    check(!app.cycleStale, "delete: cycle not stale before");

    check(deleteTubeEdge(app, app.workshop, "e1", nullptr), "delete: returns true");

    check(app.edges.empty(), "delete: edge removed");
    check(app.cycleStale, "delete: cycle stale (LineSpec left the compile)");
    check(!app.workshop.selected.has_value(), "delete: tube selection cleared");
    // Nodes are untouched — only the tube (edge) goes.
    check(app.nodes.size() == 2, "delete: nodes untouched");
  }

  {
    // 'prunes the orphan route on the next syncToGraph'
    AppState app;
    seed(app);
    check(app.workshop.routes.find("e1") != nullptr, "prune: route seeded before delete");
    deleteTubeEdge(app, app.workshop, "e1", nullptr);
    // WorkshopView's subscription does this on the edges identity change.
    syncToGraph(app.workshop, app.nodes, app.edges);
    check(app.workshop.routes.find("e1") == nullptr, "prune: orphan route pruned");
  }

  {
    // 'cancels any pending debounced writeback for the deleted edge'
    AppState app;
    seed(app);
    CancelSpy wb(app);
    deleteTubeEdge(app, app.workshop, "e1", &wb);
    check(wb.cancelled == std::vector<std::string>{"e1"},
          "delete: pending writeback cancelled with 'e1'");
    check(wb.edgeExistedAtCancel,
          "delete: pending writeback is cancelled before graph removal");
  }

  {
    // 'is a safe no-op for an unknown edge id'
    AppState app;
    seed(app);
    check(!deleteTubeEdge(app, app.workshop, "nope", nullptr), "no-op: returns false");
    check(app.edges.size() == 1 && app.edges[0].id == "e1", "no-op: edges untouched");
    check(!app.cycleStale, "no-op: cycle not re-staled");
  }

  {
    // 'keeps a selection that points at a different tube'
    AppState app;
    seed(app);
    select(app.workshop,
           WorkshopSelection{WorkshopSelection::Kind::Tube, "other", std::nullopt});
    deleteTubeEdge(app, app.workshop, "e1", nullptr);
    check(app.workshop.selected.has_value() &&
              app.workshop.selected->kind == WorkshopSelection::Kind::Tube &&
              app.workshop.selected->id == "other",
          "delete: unrelated tube selection kept");
  }

  return exitCode();
}
