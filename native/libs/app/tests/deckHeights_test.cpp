// ============================================================================================
// deckHeights_test.cpp (labels cpu;app) — transliteration of src/ui/workshop/tubes/
// deckHeights.test.ts (92 lines), lane R2. Same expected values/tolerances as the web suite
// (toFixed(6) uniqueness mirrors as %.6f formatting).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/deckHeights.hpp"
#include "cryo/app/tubes/defaultRoute.hpp"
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

PartNode compressor(const std::string& id, const std::string& refrigerant = "R290") {
  PartNode n = node(id, PartKind::Compressor);
  std::get<CompressorData>(n.data).refrigerant = refrigerant;
  return n;
}

PartEdge edge(const std::string& source, const std::string& target,
              const std::string& sourceHandle = "out", const std::string& targetHandle = "in") {
  PartEdge e;
  e.id = "e:" + source + ":" + sourceHandle + "->" + target + ":" + targetHandle;
  e.source = source;
  e.target = target;
  e.sourceHandle = sourceHandle;
  e.targetHandle = targetHandle;
  return e;
}

// vitest toBeCloseTo(expected, precision): |received-expected| < 0.5 * 10^-precision.
bool closeTo(double a, double b, int precision) {
  return std::abs(a - b) < 0.5 * std::pow(10.0, -precision);
}

// JS number.toFixed(6) stand-in for the uniqueness check.
std::string fixed6(double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.6f", v);
  return buf;
}

}  // namespace

int main() {
  {
    // 'gives each segment role of a loop a distinct deck, ordered liquid < twoPhase <
    //  suction < discharge' — comp → cond → txv → evap → comp.
    const std::vector<PartNode> nodes = {compressor("comp"), node("cond", PartKind::Condenser),
                                         node("txv", PartKind::Txv),
                                         node("evap", PartKind::Evaporator)};
    const std::vector<PartEdge> edges = {
        edge("comp", "cond"),  // discharge
        edge("cond", "txv"),   // liquid
        edge("txv", "evap"),   // twoPhase
        edge("evap", "comp"),  // suction
    };
    const OrderedRecord<double> decks = assignDeckHeights(nodes, edges);
    const double* discharge = decks.find(edges[0].id);
    const double* liquid = decks.find(edges[1].id);
    const double* twoPhase = decks.find(edges[2].id);
    const double* suction = decks.find(edges[3].id);
    check(discharge && liquid && twoPhase && suction, "single loop: all four decks assigned");
    if (discharge && liquid && twoPhase && suction) {
      check(closeTo(*liquid, kDeckHeight, 9), "single loop: liquid at DECK_HEIGHT");
      check(closeTo(*twoPhase, kDeckHeight + kLayerStep, 9),
            "single loop: twoPhase at DECK_HEIGHT + LAYER_STEP");
      check(closeTo(*suction, kDeckHeight + 2 * kLayerStep, 9),
            "single loop: suction at DECK_HEIGHT + 2*LAYER_STEP");
      check(closeTo(*discharge, kDeckHeight + 3 * kLayerStep, 9),
            "single loop: discharge at DECK_HEIGHT + 3*LAYER_STEP");
    }
  }

  {
    // 'separates every pair of decks by at least LOOP_STEP in a cascade (8 unique decks)'
    const std::vector<PartNode> nodes = {
        compressor("lowComp", "R507A"), compressor("highComp", "R290"),
        node("hx", PartKind::Cascadehx), node("cond", PartKind::Condenser),
        node("txvL", PartKind::Txv),     node("txvH", PartKind::Txv),
        node("plate", PartKind::Coldplate)};
    const std::vector<PartEdge> edges = {
        // low stage: comp → hx(hot) → txv → coldplate → comp
        edge("lowComp", "hx", "out", "hot-in"),
        edge("hx", "txvL", "hot-out", "in"),
        edge("txvL", "plate"),
        edge("plate", "lowComp"),
        // high stage: comp → cond → txv → hx(cold) → comp
        edge("highComp", "cond"),
        edge("cond", "txvH"),
        edge("txvH", "hx", "out", "cold-in"),
        edge("hx", "highComp", "cold-out", "in"),
    };
    const OrderedRecord<double> decks = assignDeckHeights(nodes, edges);
    std::vector<double> heights;
    for (const PartEdge& e : edges) {
      const double* h = decks.find(e.id);
      check(h != nullptr, "cascade: deck assigned for " + e.id);
      if (h != nullptr) heights.push_back(*h);
    }
    std::sort(heights.begin(), heights.end());
    std::set<std::string> unique;
    for (double h : heights) unique.insert(fixed6(h));
    check(unique.size() == 8, "cascade: 8 unique decks");
    for (std::size_t i = 1; i < heights.size(); i++) {
      check(heights[i] - heights[i - 1] >= kLoopStep - 1e-9,
            "cascade: adjacent decks >= LOOP_STEP apart");
    }
    // clearance beats the fattest tube pair (7/8" OD = 22.2 mm)
    check(kLoopStep > 0.0223, "LOOP_STEP > 22.3 mm");
  }

  {
    // 'falls back to the legacy shared deck for unclassifiable edges'
    const std::vector<PartNode> nodes = {compressor("comp"), node("cond", PartKind::Condenser)};
    const std::vector<PartEdge> dangling = {edge("comp", "cond")};  // open loop
    const OrderedRecord<double> decks = assignDeckHeights(nodes, dangling);
    const double* h = decks.find(dangling[0].id);
    check(h != nullptr && *h == kDeckHeight, "dangling edge falls back to DECK_HEIGHT");
  }

  return exitCode();
}
