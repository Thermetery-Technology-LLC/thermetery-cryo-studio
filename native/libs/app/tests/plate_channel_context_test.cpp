// Direct mirror gate for src/domain/graph/plateChannelContext.test.ts.
#include "cryo/app/plate_channel_context.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/demos.hpp"
#include "golden.hpp"

using cryo::LoopResult;
using cryo::SystemResult;
using cryo::app::CapTubeData;
using cryo::app::PartEdge;
using cryo::app::PartKind;
using cryo::app::PartNode;
using cryo::app::PlateChannelCycleContext;
using cryo::app::TxvData;
using cryo::app::Vec2;
using cryo::app::defaultPartData;
using cryo::app::findDemo;
using cryo::app::selectPlateChannelCycleContext;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

LoopResult loop(const std::string& loopId, double qEvap) {
  LoopResult result;
  result.loopId = loopId;
  result.refrigerant = "R290";
  result.Qevap = qEvap;
  return result;
}

SystemResult solved(std::vector<LoopResult> loops) {
  SystemResult result;
  result.ok = true;
  result.loops = std::move(loops);
  result.netCapacity = result.loops.empty() ? 0 : result.loops[0].Qevap;
  return result;
}

SystemResult cascadeResult() {
  return solved({loop("demo2-comp-lo", 400), loop("demo2-comp-hi", 434.25)});
}

PartNode part(PartKind kind, const std::string& id) {
  return PartNode{id, Vec2{0, 0}, defaultPartData(kind)};
}

PartEdge edge(const std::string& source, const std::string& target) {
  return PartEdge{"e-" + source + "-" + target, source, target, std::string("out"),
                  std::string("in"), std::nullopt};
}

void expectContext(const std::optional<PlateChannelCycleContext>& context,
                   const std::string& loopId, double qEvap,
                   std::optional<double> txvSuperheat, const std::string& label) {
  check(context.has_value(), label + ": context present");
  if (!context.has_value()) return;
  check(context->loopId == loopId, label + ": loop id");
  check(context->loopQevap == qEvap, label + ": loop duty");
  check(context->txvSuperheat == txvSuperheat, label + ": TXV setpoint");
}

const cryo::app::DemoDesign& cascadeDemo() {
  const cryo::app::DemoDesign* demo = findDemo("cascade-minus45-400w");
  if (demo == nullptr) throw std::runtime_error("cascade demo fixture missing");
  return *demo;
}

void shippedCascadeRegression() {
  const auto& demo = cascadeDemo();
  const auto firstTxv = std::find_if(demo.nodes.begin(), demo.nodes.end(), [](const PartNode& node) {
    return cryo::app::kindOf(node.data) == PartKind::Txv;
  });
  check(firstTxv != demo.nodes.end() && firstTxv->id == "demo2-txv-hi",
        "demo fixture keeps the high-stage TXV first");

  const SystemResult result = cascadeResult();
  expectContext(selectPlateChannelCycleContext(demo.nodes, demo.edges, &result),
                "demo2-comp-lo", 400, 6.0,
                "cascade binds low result to low TXV instead of first node");
}

void orderInvariant() {
  const auto& demo = cascadeDemo();
  std::vector<PartNode> nodes = demo.nodes;
  std::vector<PartEdge> edges = demo.edges;
  std::reverse(nodes.begin(), nodes.end());
  std::reverse(edges.begin(), edges.end());
  const SystemResult result = cascadeResult();
  expectContext(selectPlateChannelCycleContext(nodes, edges, &result), "demo2-comp-lo", 400,
                6.0, "node and edge order invariant");
}

void siblingTxvIgnoredForCapTube() {
  const auto& demo = cascadeDemo();
  std::vector<PartNode> nodes = demo.nodes;
  for (PartNode& node : nodes) {
    if (node.id == "demo2-txv-lo") node.data = CapTubeData{1.3e-3, 2.5, std::nullopt};
  }
  const SystemResult result = cascadeResult();
  expectContext(selectPlateChannelCycleContext(nodes, demo.edges, &result), "demo2-comp-lo", 400,
                std::nullopt, "cap-tube low loop never borrows sibling TXV");
}

void orphanTxvIgnoredForCapTube() {
  std::vector<PartNode> nodes = {
      part(PartKind::Txv, "orphan-txv"), part(PartKind::Compressor, "compressor-1"),
      part(PartKind::Condenser, "condenser-1"), part(PartKind::Captube, "captube-1"),
      part(PartKind::Coldplate, "coldplate-1"),
  };
  std::get<TxvData>(nodes[0].data).superheat = 99;
  const std::vector<PartEdge> edges = {
      edge("compressor-1", "condenser-1"), edge("condenser-1", "captube-1"),
      edge("captube-1", "coldplate-1"), edge("coldplate-1", "compressor-1"),
  };
  const SystemResult result = solved({loop("compressor-1", 275)});
  expectContext(selectPlateChannelCycleContext(nodes, edges, &result), "compressor-1", 275,
                std::nullopt, "orphan TXV ignored");
}

void invalidOrUnmatchedGraphKeepsDuty() {
  const auto& demo = cascadeDemo();
  std::vector<PartEdge> invalidEdges(demo.edges.begin() + 1, demo.edges.end());
  const SystemResult result = cascadeResult();
  expectContext(selectPlateChannelCycleContext(demo.nodes, invalidEdges, &result),
                "demo2-comp-lo", 400, std::nullopt, "invalid graph keeps duty");

  const SystemResult unmatched = solved({loop("retired-compressor", 123)});
  expectContext(selectPlateChannelCycleContext(demo.nodes, demo.edges, &unmatched),
                "retired-compressor", 123, std::nullopt, "unmatched graph keeps duty");
}

void missingCycleHasNoContext() {
  const auto& demo = cascadeDemo();
  check(!selectPlateChannelCycleContext(demo.nodes, demo.edges, nullptr).has_value(),
        "null cycle has no context");
  SystemResult failed = solved({loop("demo2-comp-lo", 400)});
  failed.ok = false;
  check(!selectPlateChannelCycleContext(demo.nodes, demo.edges, &failed).has_value(),
        "failed cycle has no context");
  const SystemResult empty = solved({});
  check(!selectPlateChannelCycleContext(demo.nodes, demo.edges, &empty).has_value(),
        "empty cycle has no context");
}

}  // namespace

int main() {
  shippedCascadeRegression();
  orderInvariant();
  siblingTxvIgnoredForCapTube();
  orphanTxvIgnoredForCapTube();
  invalidOrUnmatchedGraphKeepsDuty();
  missingCycleHasNoContext();
  return exitCode();
}
