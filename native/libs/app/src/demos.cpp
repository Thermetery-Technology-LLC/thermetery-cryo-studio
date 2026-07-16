// ============================================================================================
// demos.cpp — 1:1 transliteration of src/store/demos.ts.
//
// All values strict SI, verbatim from the TS source. Node ids deliberately do NOT match the
// `${kind}-${n}` pattern used by AppState::addPart(), so loading a demo can never collide with
// ids the store generates later.
// ============================================================================================
#include "cryo/app/demos.hpp"

namespace cryo::app {

namespace {

// ----------------------------------------------------------------------------------------
// Demo 1 — R290 chiller, 1 kW cold plate (single stage)
// ----------------------------------------------------------------------------------------

std::vector<PartNode> r290ChillerNodes() {
  return {
      PartNode{
          "demo1-comp",
          Vec2{420, 40},
          CompressorData{
              "R290",
              16e-6,  // 16 cm^3/rev
              48.33,  // ~2900 rpm
              0.85,
              0.02,
              0.65,
              0.1,
              std::nullopt,  // refrigerantCharge (E4/P3): absent = no commanded charge
          },
      },
      PartNode{
          "demo1-cond",
          Vec2{760, 240},
          CondenserData{
              250,     // W/K
              298.15,  // 25 C air
              800,     // W/K
              3,       // K
              CondenserMedium::Air,
              0,  // mcp entered directly
          },
      },
      PartNode{
          "demo1-txv",
          Vec2{420, 440},
          TxvData{6},  // K
      },
      PartNode{
          "demo1-plate",
          Vec2{80, 240},
          ColdPlateData{
              1000,  // W imposed load
              false,
              0,
          },
      },
  };
}

std::vector<PartEdge> r290ChillerEdges() {
  return {
      PartEdge{"demo1-e-comp-cond", "demo1-comp", "demo1-cond", std::string("out"),
               std::string("in"), std::nullopt},
      PartEdge{"demo1-e-cond-txv", "demo1-cond", "demo1-txv", std::string("out"),
               std::string("in"), std::nullopt},
      PartEdge{"demo1-e-txv-plate", "demo1-txv", "demo1-plate", std::string("out"),
               std::string("in"), std::nullopt},
      PartEdge{"demo1-e-plate-comp", "demo1-plate", "demo1-comp", std::string("out"),
               std::string("in"), std::nullopt},
  };
}

// ----------------------------------------------------------------------------------------
// Demo 2 — Cascade to -45 C, 400 W plate (R290 high stage / R507A low stage)
// ----------------------------------------------------------------------------------------

std::vector<PartNode> cascadeNodes() {
  return {
      // --- high stage (heat rejection to ambient), upper ring ---
      PartNode{
          "demo2-comp-hi",
          Vec2{160, 40},
          CompressorData{
              "R290",
              14e-6,
              48.33,
              0.85,
              0.02,
              0.65,
              0.1,
              std::nullopt,  // refrigerantCharge (E4/P3): absent = no commanded charge
          },
      },
      PartNode{
          "demo2-cond",
          Vec2{560, 40},
          CondenserData{
              250,
              298.15,
              800,
              3,
              CondenserMedium::Air,
              0,
          },
      },
      PartNode{
          "demo2-txv-hi",
          Vec2{800, 200},
          TxvData{5},
      },
      // --- shared cascade heat exchanger, middle ---
      PartNode{
          "demo2-cascade",
          Vec2{420, 340},
          CascadeHxData{120},
      },
      // --- low stage (cold end), lower ring ---
      PartNode{
          "demo2-txv-lo",
          Vec2{800, 500},
          TxvData{6},
      },
      PartNode{
          "demo2-plate",
          Vec2{560, 640},
          ColdPlateData{
              400,
              true,
              0,
          },
      },
      PartNode{
          "demo2-comp-lo",
          Vec2{160, 640},
          CompressorData{
              "R507A",
              9e-6,
              48.33,
              0.8,
              0.02,
              0.6,
              0.1,
              std::nullopt,  // refrigerantCharge (E4/P3): absent = no commanded charge
          },
      },
  };
}

std::vector<PartEdge> cascadeEdges() {
  return {
      // low stage loop: comp-lo -> cascade(hot) -> txv-lo -> cold plate -> comp-lo
      PartEdge{"demo2-e-complo-cascade", "demo2-comp-lo", "demo2-cascade", std::string("out"),
               std::string("hot-in"), std::nullopt},
      PartEdge{"demo2-e-cascade-txvlo", "demo2-cascade", "demo2-txv-lo", std::string("hot-out"),
               std::string("in"), std::nullopt},
      PartEdge{"demo2-e-txvlo-plate", "demo2-txv-lo", "demo2-plate", std::string("out"),
               std::string("in"), std::nullopt},
      PartEdge{"demo2-e-plate-complo", "demo2-plate", "demo2-comp-lo", std::string("out"),
               std::string("in"), std::nullopt},
      // high stage loop: comp-hi -> condenser -> txv-hi -> cascade(cold) -> comp-hi
      PartEdge{"demo2-e-comphi-cond", "demo2-comp-hi", "demo2-cond", std::string("out"),
               std::string("in"), std::nullopt},
      PartEdge{"demo2-e-cond-txvhi", "demo2-cond", "demo2-txv-hi", std::string("out"),
               std::string("in"), std::nullopt},
      PartEdge{"demo2-e-txvhi-cascade", "demo2-txv-hi", "demo2-cascade", std::string("out"),
               std::string("cold-in"), std::nullopt},
      PartEdge{"demo2-e-cascade-comphi", "demo2-cascade", "demo2-comp-hi", std::string("cold-out"),
               std::string("in"), std::nullopt},
  };
}

// ----------------------------------------------------------------------------------------
// Demo 3 — Thermetery cascade R404A / R1150 (NEU2178 + NEU2183), 300 W plate.
// User-authored, real measured-compressor characterization (Jiacheng, Thermetery). Values
// verbatim from Thermetery-复叠-NEU2178+NEU2183-R1150.cryostudio.json (v5) — do not "improve".
// ----------------------------------------------------------------------------------------

std::vector<PartNode> thermeteryCascadeNodes() {
  return {
      // high stage — R404A (NEU2178), rejects to a 30 °C air condenser
      PartNode{
          "thm-comp-hi",
          Vec2{140, 40},
          CompressorData{
              "R404A",
              1.571e-5,
              48.33,
              0.958,
              0.0225,
              0.65,
              0.1,
              std::nullopt,
          },
      },
      PartNode{
          "thm-cond",
          Vec2{740, 40},
          CondenserData{
              300,
              303.15,
              1200,
              3,
              CondenserMedium::Air,
              0,
          },
      },
      PartNode{
          "thm-txv-hi",
          Vec2{740, 330},
          TxvData{5},
      },
      PartNode{
          "thm-chx",
          Vec2{430, 330},
          CascadeHxData{19},
      },
      // low stage — R1150 ethylene (NEU2183)
      PartNode{
          "thm-comp-lo",
          Vec2{140, 620},
          CompressorData{
              "R1150",
              1.68e-5,
              48.33,
              0.234,
              0.01,
              0.55,
              0.1,
              std::nullopt,
          },
      },
      PartNode{
          "thm-txv-lo",
          Vec2{740, 620},
          TxvData{6},
      },
      PartNode{
          "thm-plate",
          Vec2{430, 860},
          ColdPlateData{
              300,
              false,
              0,
          },
      },
  };
}

std::vector<PartEdge> thermeteryCascadeEdges() {
  return {
      PartEdge{"c1", "thm-comp-hi", "thm-cond", std::string("out"), std::string("in"),
               std::nullopt},
      PartEdge{"c2", "thm-cond", "thm-txv-hi", std::string("out"), std::string("in"), std::nullopt},
      PartEdge{"c3", "thm-txv-hi", "thm-chx", std::string("out"), std::string("cold-in"),
               std::nullopt},
      PartEdge{"c4", "thm-chx", "thm-comp-hi", std::string("cold-out"), std::string("in"),
               std::nullopt},
      PartEdge{"c5", "thm-comp-lo", "thm-chx", std::string("out"), std::string("hot-in"),
               std::nullopt},
      PartEdge{"c6", "thm-chx", "thm-txv-lo", std::string("hot-out"), std::string("in"),
               std::nullopt},
      PartEdge{"c7", "thm-txv-lo", "thm-plate", std::string("out"), std::string("in"),
               std::nullopt},
      PartEdge{"c8", "thm-plate", "thm-comp-lo", std::string("out"), std::string("in"),
               std::nullopt},
  };
}

// ----------------------------------------------------------------------------------------
// Demo 4 — Thermetery 2 HP single-stage R404A (NJX2219GK), 500 W plate.
// User-authored, real measured-compressor characterization (Jiacheng, Thermetery). Values
// verbatim from Thermetery-2匹单级-NJX2219GK.cryostudio.json (v5) — do not "improve".
// ----------------------------------------------------------------------------------------

std::vector<PartNode> thermeterySingleNodes() {
  return {
      PartNode{
          "thm-comp",
          Vec2{420, 40},
          CompressorData{
              "R404A",
              3.788e-5,
              48.33,
              0.869,
              0.02,
              0.548,
              0.1,
              std::nullopt,
          },
      },
      PartNode{
          "thm-cond",
          Vec2{780, 260},
          CondenserData{
              400,
              303.15,
              1500,
              4,
              CondenserMedium::Air,
              0,
          },
      },
      PartNode{
          "thm-txv",
          Vec2{420, 480},
          TxvData{8},
      },
      PartNode{
          "thm-plate",
          Vec2{60, 260},
          ColdPlateData{
              500,
              false,
              0,
          },
      },
  };
}

std::vector<PartEdge> thermeterySingleEdges() {
  return {
      PartEdge{"e1", "thm-comp", "thm-cond", std::string("out"), std::string("in"), std::nullopt},
      PartEdge{"e2", "thm-cond", "thm-txv", std::string("out"), std::string("in"), std::nullopt},
      PartEdge{"e3", "thm-txv", "thm-plate", std::string("out"), std::string("in"), std::nullopt},
      PartEdge{"e4", "thm-plate", "thm-comp", std::string("out"), std::string("in"), std::nullopt},
  };
}

std::vector<DemoDesign> buildDemos() {
  std::vector<DemoDesign> d;
  d.push_back(DemoDesign{
      "r290-chiller-1kw",
      "R290 chiller, 1 kW cold plate",
      "Single-stage propane loop: 16 cc compressor, air-cooled condenser at 25 °C, TXV at "
      "6 K superheat, 1000 W imposed cold-plate load.",
      r290ChillerNodes(),
      r290ChillerEdges(),
  });
  d.push_back(DemoDesign{
      "cascade-minus45-400w",
      "Cascade −45 °C, 400 W",
      "Two-stage cascade: R507A low stage into a UA 120 W/K cascade HX, R290 high stage "
      "rejecting to ambient. 400 W plate load linked to the Plate Lab.",
      cascadeNodes(),
      cascadeEdges(),
  });
  d.push_back(DemoDesign{
      "thermetery-cascade-neu2178-neu2183",
      "Thermetery cascade — R404A/R1150 (NEU2178 + NEU2183)",
      "Thermetery two-stage cascade from measured compressor data: R404A high stage (NEU2178) "
      "rejecting to a UA 300 W/K air condenser at 30 °C, R1150 (ethylene) low stage (NEU2183) "
      "through a UA 19 W/K cascade HX to a 300 W cold plate.",
      thermeteryCascadeNodes(),
      thermeteryCascadeEdges(),
  });
  d.push_back(DemoDesign{
      "thermetery-single-njx2219gk",
      "Thermetery 2 HP single-stage — R404A (NJX2219GK)",
      "Thermetery single-stage R404A loop from measured compressor data: a 37.88 cc NJX2219GK "
      "compressor, UA 400 W/K air condenser at 30 °C, TXV at 8 K superheat, 500 W cold plate.",
      thermeterySingleNodes(),
      thermeterySingleEdges(),
  });
  return d;
}

}  // namespace

const std::vector<DemoDesign>& demos() {
  static const std::vector<DemoDesign> instance = buildDemos();
  return instance;
}

const DemoDesign* findDemo(const std::string& id) {
  for (const DemoDesign& d : demos()) {
    if (d.id == id) return &d;
  }
  return nullptr;
}

}  // namespace cryo::app
