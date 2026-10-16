// ============================================================================================
// demos_test.cpp — transliteration of src/store/demos.test.ts (structural + verbatim-value
// checks only; the TS file's compileGraph/solveSystem CoolProp integration tests are out of
// scope for this module — cryo_app never links CoolProp).
// ============================================================================================
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "cryo/app/demos.hpp"
#include "cryo/app/graph_types.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

bool finiteVal(double v) { return std::isfinite(v); }

// KINDS in PART_PORTS iteration order (mirror of `Object.keys(PART_PORTS)` in the TS test).
const std::vector<PartKind>& kinds() {
  static const std::vector<PartKind> k(PART_KINDS.begin(), PART_KINDS.end());
  return k;
}

// `${kind}-${n}` id pattern used by AppState::addPart — demo node ids must never collide.
bool looksLikeAddPartId(const std::string& id) {
  for (PartKind k : kinds()) {
    const std::string prefix = std::string(toString(k)) + "-";
    if (id.size() > prefix.size() && id.compare(0, prefix.size(), prefix) == 0) {
      bool allDigits = true;
      for (std::size_t i = prefix.size(); i < id.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(id[i]))) {
          allDigits = false;
          break;
        }
      }
      if (allDigits) return true;
    }
  }
  return false;
}

}  // namespace

int main() {
  try {
    const std::vector<DemoDesign>& all = demos();

    // ---- structural validity (mirrors describe('demos: structural validity')) ----
    check(all.size() == 4, "exactly four demos", "got " + std::to_string(all.size()));
    {
      std::set<std::string> ids;
      for (const auto& d : all) ids.insert(d.id);
      check(ids.size() == 4, "demo ids are unique");
      for (const auto& d : all) {
        check(!d.name.empty(), "demo '" + d.id + "' has non-empty name");
        check(!d.description.empty(), "demo '" + d.id + "' has non-empty description");
      }
    }

    // TS ids/labels verbatim.
    check(all[0].id == "r290-chiller-1kw", "demo[0] id verbatim", all[0].id);
    check(all[0].name == "R290 chiller, 1 kW cold plate", "demo[0] name verbatim", all[0].name);
    check(all[1].id == "cascade-minus45-400w", "demo[1] id verbatim", all[1].id);
    check(all[1].name == "Cascade \xe2\x88\x92""45 \xc2\xb0""C, 400 W", "demo[1] name verbatim",
          all[1].name);
    // User-authored Thermetery demos (byte-identical to demos.ts names — the em-dash is U+2014).
    check(all[2].id == "thermetery-cascade-neu2178-neu2183", "demo[2] id verbatim", all[2].id);
    check(all[2].name == "Thermetery cascade \xe2\x80\x94 R404A/R1150 (NEU2178 + NEU2183)",
          "demo[2] name verbatim", all[2].name);
    check(all[3].id == "thermetery-single-njx2219gk", "demo[3] id verbatim", all[3].id);
    check(all[3].name == "Thermetery 2 HP single-stage \xe2\x80\x94 R404A (NJX2219GK)",
          "demo[3] name verbatim", all[3].name);

    // findDemo lookup.
    check(findDemo("r290-chiller-1kw") == &all[0], "findDemo locates demo[0] by id");
    check(findDemo("cascade-minus45-400w") == &all[1], "findDemo locates demo[1] by id");
    check(findDemo("thermetery-cascade-neu2178-neu2183") == &all[2],
          "findDemo locates demo[2] by id");
    check(findDemo("thermetery-single-njx2219gk") == &all[3], "findDemo locates demo[3] by id");
    check(findDemo("nonexistent") == nullptr, "findDemo(unknown id) -> nullptr");

    for (const DemoDesign& demo : all) {
      std::map<std::string, const PartNode*> nodeById;
      for (const PartNode& n : demo.nodes) nodeById[n.id] = &n;

      check(nodeById.size() == demo.nodes.size(), demo.id + ": unique node ids");
      {
        std::set<std::string> edgeIds;
        for (const PartEdge& e : demo.edges) edgeIds.insert(e.id);
        check(edgeIds.size() == demo.edges.size(), demo.id + ": unique edge ids");
      }

      // node ids cannot collide with store-generated addPart ids.
      for (const PartNode& n : demo.nodes) {
        check(!looksLikeAddPartId(n.id),
              demo.id + ": node id '" + n.id + "' does not look like an addPart id");
      }

      // every node: valid kind (implicit via PartData variant), finite position.
      for (const PartNode& n : demo.nodes) {
        check(finiteVal(n.position.x) && finiteVal(n.position.y),
              demo.id + ": node '" + n.id + "' has finite position");
      }

      // every edge references existing nodes and legal handles, out -> in.
      for (const PartEdge& e : demo.edges) {
        auto srcIt = nodeById.find(e.source);
        auto tgtIt = nodeById.find(e.target);
        check(srcIt != nodeById.end(), demo.id + ": edge '" + e.id + "' source exists");
        check(tgtIt != nodeById.end(), demo.id + ": edge '" + e.id + "' target exists");
        check(e.sourceHandle.has_value(), demo.id + ": edge '" + e.id + "' has sourceHandle");
        check(e.targetHandle.has_value(), demo.id + ": edge '" + e.id + "' has targetHandle");
        if (srcIt != nodeById.end() && e.sourceHandle) {
          const PartPorts& ports = partPorts(kindOf(srcIt->second->data));
          const auto& outs = ports.outputs;
          check(std::find(outs.begin(), outs.end(), *e.sourceHandle) != outs.end(),
                demo.id + ": edge '" + e.id + "' sourceHandle valid for source kind",
                *e.sourceHandle);
        }
        if (tgtIt != nodeById.end() && e.targetHandle) {
          const PartPorts& ports = partPorts(kindOf(tgtIt->second->data));
          const auto& ins = ports.inputs;
          check(std::find(ins.begin(), ins.end(), *e.targetHandle) != ins.end(),
                demo.id + ": edge '" + e.id + "' targetHandle valid for target kind",
                *e.targetHandle);
        }
      }

      // every port of every node is connected exactly once (closed loops).
      {
        std::set<std::string> usedOutputs, usedInputs;
        std::vector<std::string> usedOutputsList, usedInputsList;
        for (const PartEdge& e : demo.edges) {
          const std::string outKey = e.source + ":" + e.sourceHandle.value_or("");
          const std::string inKey = e.target + ":" + e.targetHandle.value_or("");
          usedOutputs.insert(outKey);
          usedInputs.insert(inKey);
          usedOutputsList.push_back(outKey);
          usedInputsList.push_back(inKey);
        }
        check(usedOutputs.size() == usedOutputsList.size(),
              demo.id + ": each output port used at most once");
        check(usedInputs.size() == usedInputsList.size(),
              demo.id + ": each input port used at most once");
        for (const PartNode& n : demo.nodes) {
          const PartPorts& ports = partPorts(kindOf(n.data));
          for (const std::string& out : ports.outputs) {
            check(usedOutputs.count(n.id + ":" + out) == 1,
                  demo.id + ": " + n.id + ":" + out + " connected");
          }
          for (const std::string& in : ports.inputs) {
            check(usedInputs.count(n.id + ":" + in) == 1,
                  demo.id + ": " + n.id + ":" + in + " connected");
          }
        }
      }
    }

    // ---- demo 1: R290 chiller, 1 kW cold plate ----
    {
      const DemoDesign& demo = all[0];
      auto byKind = [&](PartKind k) {
        std::vector<const PartNode*> out;
        for (const PartNode& n : demo.nodes)
          if (kindOf(n.data) == k) out.push_back(&n);
        return out;
      };

      check(demo.nodes.size() == 4, "demo1: 4 nodes", std::to_string(demo.nodes.size()));
      check(demo.edges.size() == 4, "demo1: 4 edges", std::to_string(demo.edges.size()));
      for (PartKind k :
           {PartKind::Compressor, PartKind::Condenser, PartKind::Txv, PartKind::Coldplate}) {
        check(byKind(k).size() == 1, "demo1: exactly one node of kind " + std::string(toString(k)));
      }

      const auto& comp = std::get<CompressorData>(byKind(PartKind::Compressor)[0]->data);
      check(comp.refrigerant == "R290", "demo1 compressor refrigerant R290", comp.refrigerant);
      check(std::fabs(comp.displacement - 16e-6) < 1e-18, "demo1 compressor displacement 16e-6",
            std::to_string(comp.displacement));
      check(std::fabs(comp.speed - 48.33) < 1e-9, "demo1 compressor speed 48.33 rev/s");
      check(comp.etaVolumetric == 0.85, "demo1 compressor etaVolumetric 0.85");
      check(comp.etaVolSlope == 0.02, "demo1 compressor etaVolSlope 0.02");
      check(comp.etaIsentropic == 0.65, "demo1 compressor etaIsentropic 0.65");
      check(comp.heatLossFraction == 0.1, "demo1 compressor heatLossFraction 0.1");

      const auto& cond = std::get<CondenserData>(byKind(PartKind::Condenser)[0]->data);
      check(cond.UA == 250, "demo1 condenser UA 250 W/K");
      check(cond.mediumInletT == 298.15, "demo1 condenser mediumInletT 298.15 K");
      check(cond.mediumFlowCapacity == 800, "demo1 condenser mediumFlowCapacity 800 W/K");
      check(cond.subcooling == 3, "demo1 condenser subcooling 3 K");
      check(cond.medium == CondenserMedium::Air, "demo1 condenser medium air");
      check(cond.airflow == 0, "demo1 condenser airflow 0");

      const auto& txv = std::get<TxvData>(byKind(PartKind::Txv)[0]->data);
      check(txv.superheat == 6, "demo1 txv superheat 6 K");

      const auto& plate = std::get<ColdPlateData>(byKind(PartKind::Coldplate)[0]->data);
      check(plate.Q == 1000, "demo1 plate Q 1000 W");
      check(plate.linkedToPlateLab == false, "demo1 plate not linked to plate lab");
      check(plate.evapDP == 0, "demo1 plate evapDP 0");

      // follows compressor -> condenser -> txv -> coldplate -> compressor
      std::map<std::string, std::string> next;
      for (const PartEdge& e : demo.edges) next[e.source] = e.target;
      std::map<std::string, PartKind> kindById;
      for (const PartNode& n : demo.nodes) kindById[n.id] = kindOf(n.data);
      const PartNode* comp0 = byKind(PartKind::Compressor)[0];
      std::vector<PartKind> order;
      std::string cur = comp0->id;
      for (int i = 0; i < 4; ++i) {
        cur = next.at(cur);
        order.push_back(kindById.at(cur));
      }
      const std::vector<PartKind> expectedOrder = {PartKind::Condenser, PartKind::Txv,
                                                    PartKind::Coldplate, PartKind::Compressor};
      check(order == expectedOrder, "demo1 ring order comp->cond->txv->plate->comp");
    }

    // ---- demo 2: cascade -45 C, 400 W ----
    {
      const DemoDesign& demo = all[1];
      auto byKind = [&](PartKind k) {
        std::vector<const PartNode*> out;
        for (const PartNode& n : demo.nodes)
          if (kindOf(n.data) == k) out.push_back(&n);
        return out;
      };

      check(demo.nodes.size() == 7, "demo2: 7 nodes", std::to_string(demo.nodes.size()));
      check(demo.edges.size() == 8, "demo2: 8 edges", std::to_string(demo.edges.size()));
      check(byKind(PartKind::Compressor).size() == 2, "demo2: two compressors");
      check(byKind(PartKind::Cascadehx).size() == 1, "demo2: one cascadehx");
      check(byKind(PartKind::Condenser).size() == 1, "demo2: one condenser");
      check(byKind(PartKind::Txv).size() == 2, "demo2: two txv");
      check(byKind(PartKind::Coldplate).size() == 1, "demo2: one coldplate");

      const PartNode* cascade = byKind(PartKind::Cascadehx)[0];
      const auto& cascadeData = std::get<CascadeHxData>(cascade->data);
      check(cascadeData.UA == 120, "demo2 cascadehx UA 120 W/K");

      // low stage: cascade hot-in source is R507A compressor.
      const PartEdge* intoHot = nullptr;
      for (const PartEdge& e : demo.edges) {
        if (e.target == cascade->id && e.targetHandle == std::string("hot-in")) intoHot = &e;
      }
      check(intoHot != nullptr, "demo2: an edge feeds cascade hot-in");
      std::map<std::string, const PartNode*> nodeById;
      for (const PartNode& n : demo.nodes) nodeById[n.id] = &n;
      if (intoHot) {
        const PartNode* lowComp = nodeById.at(intoHot->source);
        const auto& low = std::get<CompressorData>(lowComp->data);
        check(low.refrigerant == "R507A", "demo2 low-stage compressor refrigerant R507A");
        check(std::fabs(low.displacement - 9e-6) < 1e-18, "demo2 low-stage displacement 9e-6");
        check(low.etaVolumetric == 0.8, "demo2 low-stage etaVolumetric 0.8");
        check(low.etaIsentropic == 0.6, "demo2 low-stage etaIsentropic 0.6");
      }

      // hot-out -> low txv (6K) -> cold plate -> low compressor
      const PartEdge* hotOut = nullptr;
      for (const PartEdge& e : demo.edges) {
        if (e.source == cascade->id && e.sourceHandle == std::string("hot-out")) hotOut = &e;
      }
      check(hotOut != nullptr, "demo2: an edge leaves cascade hot-out");
      if (hotOut) {
        const PartNode* lowTxv = nodeById.at(hotOut->target);
        const auto& txv = std::get<TxvData>(lowTxv->data);
        check(txv.superheat == 6, "demo2 low-stage txv superheat 6 K");
      }

      const auto& plate = std::get<ColdPlateData>(byKind(PartKind::Coldplate)[0]->data);
      check(plate.Q == 400, "demo2 plate Q 400 W");
      check(plate.linkedToPlateLab == true, "demo2 plate linked to plate lab");

      // high stage: cascade cold-out target is R290 compressor.
      const PartEdge* coldOut = nullptr;
      for (const PartEdge& e : demo.edges) {
        if (e.source == cascade->id && e.sourceHandle == std::string("cold-out")) coldOut = &e;
      }
      check(coldOut != nullptr, "demo2: an edge leaves cascade cold-out");
      const PartNode* hiComp = nullptr;
      if (coldOut) {
        hiComp = nodeById.at(coldOut->target);
        const auto& hi = std::get<CompressorData>(hiComp->data);
        check(hi.refrigerant == "R290", "demo2 high-stage compressor refrigerant R290");
        check(std::fabs(hi.displacement - 14e-6) < 1e-18, "demo2 high-stage displacement 14e-6");
        check(hi.etaVolumetric == 0.85, "demo2 high-stage etaVolumetric 0.85");
        check(hi.etaIsentropic == 0.65, "demo2 high-stage etaIsentropic 0.65");
      }

      // high compressor -> condenser
      if (hiComp) {
        const PartEdge* hiOut = nullptr;
        for (const PartEdge& e : demo.edges) {
          if (e.source == hiComp->id) hiOut = &e;
        }
        check(hiOut != nullptr, "demo2: an edge leaves the high-stage compressor");
        if (hiOut) {
          const PartNode* cond = nodeById.at(hiOut->target);
          check(kindOf(cond->data) == PartKind::Condenser, "demo2: high comp feeds condenser");
          const auto& condData = std::get<CondenserData>(cond->data);
          check(condData.UA == 250, "demo2 condenser UA 250 W/K");
          check(condData.mediumInletT == 298.15, "demo2 condenser mediumInletT 298.15 K");
          check(condData.mediumFlowCapacity == 800, "demo2 condenser mediumFlowCapacity 800 W/K");
          check(condData.subcooling == 3, "demo2 condenser subcooling 3 K");

          // condenser -> high txv (5K) -> cascade cold-in
          const PartEdge* condOut = nullptr;
          for (const PartEdge& e : demo.edges) {
            if (e.source == cond->id) condOut = &e;
          }
          check(condOut != nullptr, "demo2: an edge leaves the condenser");
          if (condOut) {
            const PartNode* hiTxv = nodeById.at(condOut->target);
            check(kindOf(hiTxv->data) == PartKind::Txv, "demo2: condenser feeds a txv");
            const auto& hiTxvData = std::get<TxvData>(hiTxv->data);
            check(hiTxvData.superheat == 5, "demo2 high-stage txv superheat 5 K");
            const PartEdge* txvOut = nullptr;
            for (const PartEdge& e : demo.edges) {
              if (e.source == hiTxv->id) txvOut = &e;
            }
            check(txvOut != nullptr, "demo2: an edge leaves the high-stage txv");
            if (txvOut) {
              check(txvOut->target == cascade->id, "demo2: high txv feeds the cascade");
              check(txvOut->targetHandle == std::string("cold-in"),
                    "demo2: high txv feeds cascade cold-in");
            }
          }
        }
      }
    }

    // ---- demo 3: Thermetery cascade R404A/R1150 (verbatim measured values) ----
    {
      const DemoDesign& demo = all[2];
      auto byKind = [&](PartKind k) {
        std::vector<const PartNode*> out;
        for (const PartNode& n : demo.nodes)
          if (kindOf(n.data) == k) out.push_back(&n);
        return out;
      };
      check(demo.nodes.size() == 7, "demo3: 7 nodes", std::to_string(demo.nodes.size()));
      check(demo.edges.size() == 8, "demo3: 8 edges", std::to_string(demo.edges.size()));
      check(byKind(PartKind::Compressor).size() == 2, "demo3: two compressors");
      check(byKind(PartKind::Cascadehx).size() == 1, "demo3: one cascadehx");

      std::map<std::string, const PartNode*> nodeById;
      for (const PartNode& n : demo.nodes) nodeById[n.id] = &n;

      const auto& hi = std::get<CompressorData>(nodeById.at("thm-comp-hi")->data);
      check(hi.refrigerant == "R404A", "demo3 high stage R404A", hi.refrigerant);
      check(std::fabs(hi.displacement - 1.571e-5) < 1e-18, "demo3 high stage displacement 1.571e-5");
      check(hi.etaVolumetric == 0.958, "demo3 high stage etaVolumetric 0.958");
      check(hi.etaVolSlope == 0.0225, "demo3 high stage etaVolSlope 0.0225");
      check(hi.etaIsentropic == 0.65, "demo3 high stage etaIsentropic 0.65");

      const auto& lo = std::get<CompressorData>(nodeById.at("thm-comp-lo")->data);
      check(lo.refrigerant == "R1150", "demo3 low stage R1150", lo.refrigerant);
      check(std::fabs(lo.displacement - 1.68e-5) < 1e-18, "demo3 low stage displacement 1.68e-5");
      check(lo.etaVolumetric == 0.234, "demo3 low stage etaVolumetric 0.234");
      check(lo.etaVolSlope == 0.01, "demo3 low stage etaVolSlope 0.01");
      check(lo.etaIsentropic == 0.55, "demo3 low stage etaIsentropic 0.55");

      const auto& chx = std::get<CascadeHxData>(nodeById.at("thm-chx")->data);
      check(chx.UA == 19, "demo3 cascadehx UA 19 W/K");
      const auto& cond = std::get<CondenserData>(nodeById.at("thm-cond")->data);
      check(cond.UA == 300, "demo3 condenser UA 300 W/K");
      check(cond.mediumInletT == 303.15, "demo3 condenser mediumInletT 303.15 K");
      check(cond.mediumFlowCapacity == 1200, "demo3 condenser mediumFlowCapacity 1200 W/K");
      check(cond.subcooling == 3, "demo3 condenser subcooling 3 K");
      const auto& plate = std::get<ColdPlateData>(nodeById.at("thm-plate")->data);
      check(plate.Q == 300, "demo3 plate Q 300 W");
      check(plate.linkedToPlateLab == false, "demo3 plate not linked");
      check(std::get<TxvData>(nodeById.at("thm-txv-hi")->data).superheat == 5, "demo3 hi txv SH 5 K");
      check(std::get<TxvData>(nodeById.at("thm-txv-lo")->data).superheat == 6, "demo3 lo txv SH 6 K");
    }

    // ---- demo 4: Thermetery 2 HP single-stage R404A (verbatim measured values) ----
    {
      const DemoDesign& demo = all[3];
      check(demo.nodes.size() == 4, "demo4: 4 nodes", std::to_string(demo.nodes.size()));
      check(demo.edges.size() == 4, "demo4: 4 edges", std::to_string(demo.edges.size()));
      std::map<std::string, const PartNode*> nodeById;
      for (const PartNode& n : demo.nodes) nodeById[n.id] = &n;

      const auto& comp = std::get<CompressorData>(nodeById.at("thm-comp")->data);
      check(comp.refrigerant == "R404A", "demo4 compressor R404A", comp.refrigerant);
      check(std::fabs(comp.displacement - 3.788e-5) < 1e-18, "demo4 displacement 3.788e-5");
      check(comp.etaVolumetric == 0.869, "demo4 etaVolumetric 0.869");
      check(comp.etaVolSlope == 0.02, "demo4 etaVolSlope 0.02");
      check(comp.etaIsentropic == 0.548, "demo4 etaIsentropic 0.548");
      check(comp.heatLossFraction == 0.1, "demo4 heatLossFraction 0.1");

      const auto& cond = std::get<CondenserData>(nodeById.at("thm-cond")->data);
      check(cond.UA == 400, "demo4 condenser UA 400 W/K");
      check(cond.mediumInletT == 303.15, "demo4 condenser mediumInletT 303.15 K");
      check(cond.mediumFlowCapacity == 1500, "demo4 condenser mediumFlowCapacity 1500 W/K");
      check(cond.subcooling == 4, "demo4 condenser subcooling 4 K");
      check(std::get<TxvData>(nodeById.at("thm-txv")->data).superheat == 8, "demo4 txv SH 8 K");
      const auto& plate = std::get<ColdPlateData>(nodeById.at("thm-plate")->data);
      check(plate.Q == 500, "demo4 plate Q 500 W");
      check(plate.linkedToPlateLab == false, "demo4 plate not linked");
    }

    std::printf("[demos] %zu demos checked\n", all.size());
  } catch (const std::exception& ex) {
    fail("demos_test threw", ex.what());
  }
  return exitCode();
}
