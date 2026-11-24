// ============================================================================================
// secondary_loop_config_test.cpp (app::secondary_loop_config) — E15/M1 (D-E15-11): the persisted
// `plate.loop.{fluid, lines, pump, sink}` sub-objects through the store: the writer's key slot
// (after `inlet`, before `e0Reference`), the reader's ALL-OR-NOTHING sub-object rule, the
// document-preserving patch chain, presets clear, load-authority clears stale state, the derived
// inlet (effectiveLoopInlet) and the loopRunBlocker admissions, and the run request carrying
// PlateLoopSpec::secondary. Every numeric pin is `==` on values the test authored.
// ============================================================================================
#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "golden.hpp"

using cryo::CoolantFluidKind;
using cryo::CoolantFluidSpec;
using cryo::LoopPhase;
using cryo::PlateLoopInlet;
using cryo::PumpKind;
using cryo::PumpSpec;
using cryo::SecondaryLinesSpec;
using cryo::SecondaryLineSpec;
using cryo::SinkKind;
using cryo::SinkSpec;
using cryo::TriangleMesh;
using cryo::WettedMode;
using cryo::app::AppState;
using cryo::app::LoopInletSource;
using cryo::app::PlateLoopRunRequest;
using cryo::app::PlateLoopUI;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

PlateLoopUI singlePhaseLoopUi() {
  PlateLoopUI ui;
  ui.enabled = true;
  ui.branches = 1;
  ui.stationsPerBranch = 1;
  ui.source = LoopInletSource::Manual;
  ui.fluidManual = "Water";
  ui.phaseManual = LoopPhase::SinglePhase;
  ui.mdotManual = 0.02;
  ui.pressureManual = 2e5;
  ui.qualityManual = 0.2;
  ui.temperatureManual = 300.0;
  return ui;
}

CoolantFluidSpec meg30() {
  CoolantFluidSpec f;
  f.kind = CoolantFluidKind::Incomp;
  f.name = "MEG";
  f.massFraction = 0.3;
  return f;
}

SecondaryLineSpec line(double length, double diameter) {
  SecondaryLineSpec l;
  l.line.length = length;
  l.line.innerDiameter = diameter;
  return l;
}

PlateLoopUI fullSecondaryUi() {
  PlateLoopUI ui = singlePhaseLoopUi();
  ui.fluid = meg30();
  SecondaryLinesSpec lines;
  lines.supply = line(6.0, 0.012);
  lines.supply->line.bendCount = 4;
  lines.supply->line.heatGain = 25.0;
  lines.ret = line(6.0, 0.012);
  lines.ret->uaAmbient = 1.5;
  lines.ret->tAmbient = 298.15;
  ui.lines = lines;
  PumpSpec p;
  p.kind = PumpKind::FixedFlow;
  p.volumeFlow = 3.3333333333333333e-4;
  p.efficiency = 0.6;
  ui.pump = p;
  SinkSpec s;
  s.kind = SinkKind::Setpoint;
  s.supplyT = 263.15;
  ui.sink = s;
  return ui;
}

std::vector<std::string> keysOf(const nlohmann::ordered_json& o) {
  std::vector<std::string> keys;
  for (auto it = o.begin(); it != o.end(); ++it) keys.push_back(it.key());
  return keys;
}

void meshed(AppState& s) {
  auto mesh = std::make_shared<TriangleMesh>();
  mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  s.setPlateMesh(mesh, std::string("plate.stl"));
}

std::string designWithLoop(const std::string& loopBody) {
  return std::string(R"json({"version": 5, "app": "cryo-studio", "nodes": [], "edges": [],
    "plate": {"loop": {"enabled": true, "branches": 1, "stationsPerBranch": 1,
      "inlet": {"source": "manual", "fluid": "Water", "phase": "singlePhase",
                "mdotTotal": 0.02, "pressure": 200000, "quality": 0.2, "temperature": 300})json") +
         loopBody + "}}}";
}

// --------------------------------------------------------------------------------------------
// (ix) round-trip at the slot after `inlet`; sub-object rule; presets; stale clear
// --------------------------------------------------------------------------------------------
void persistence() {
  // No secondary ⇒ none of the four keys (absent ⇒ byte-identical to E13).
  {
    AppState s;
    s.plate.loop = singlePhaseLoopUi();
    const std::string saved = s.serializeDesign();
    const nlohmann::ordered_json doc = nlohmann::ordered_json::parse(saved);
    const std::vector<std::string> keys = keysOf(doc.at("plate").at("loop"));
    check(keys == std::vector<std::string>{"enabled", "branches", "stationsPerBranch", "inlet"},
          "no secondary ⇒ the loop block carries none of fluid/lines/pump/sink");
  }
  // The full block round-trips at the slot after `inlet`, before `e0Reference`.
  {
    AppState s;
    PlateLoopUI ui = fullSecondaryUi();
    ui.e0Reference = cryo::E0Reference::Mean;
    s.plate.loop = ui;
    const std::string saved = s.serializeDesign();
    const nlohmann::ordered_json doc = nlohmann::ordered_json::parse(saved);
    const nlohmann::ordered_json& loop = doc.at("plate").at("loop");
    check(keysOf(loop) == std::vector<std::string>{"enabled", "branches", "stationsPerBranch",
                                                   "inlet", "fluid", "lines", "pump", "sink",
                                                   "e0Reference"},
          "secondary: fluid/lines/pump/sink sit after `inlet` and before `e0Reference`",
          saved);
    check(keysOf(loop.at("fluid")) == std::vector<std::string>{"kind", "name", "massFraction"} &&
              loop.at("fluid").at("kind") == "incomp" && loop.at("fluid").at("name") == "MEG" &&
              loop.at("fluid").at("massFraction") == 0.3,
          "secondary: the fluid object is the M0 shape");
    check(keysOf(loop.at("lines")) == std::vector<std::string>{"supply", "return"},
          "secondary: lines{supply, return}");
    check(keysOf(loop.at("lines").at("supply")) ==
                  std::vector<std::string>{"length", "innerDiameter", "bendCount", "heatGain"} &&
              loop.at("lines").at("supply").at("bendCount") == 4.0 &&
              loop.at("lines").at("supply").at("heatGain") == 25.0,
          "secondary: supply line keys in order, present-IFF");
    check(keysOf(loop.at("lines").at("return")) ==
                  std::vector<std::string>{"length", "innerDiameter", "uaAmbient", "tAmbient"} &&
              loop.at("lines").at("return").at("uaAmbient") == 1.5 &&
              loop.at("lines").at("return").at("tAmbient") == 298.15,
          "secondary: return line elides bendCount 0, carries the ambient pair");
    check(keysOf(loop.at("pump")) == std::vector<std::string>{"kind", "volumeFlow", "efficiency"} &&
              loop.at("pump").at("kind") == "fixedFlow" &&
              loop.at("pump").at("volumeFlow") == 3.3333333333333333e-4 &&
              loop.at("pump").at("efficiency") == 0.6,
          "secondary: pump{kind, volumeFlow, efficiency}");
    check(keysOf(loop.at("sink")) == std::vector<std::string>{"kind", "supplyT"} &&
              loop.at("sink").at("kind") == "setpoint" && loop.at("sink").at("supplyT") == 263.15,
          "secondary: sink{kind, supplyT}");
    check(loop.at("inlet").at("temperature") == 300.0 && loop.at("inlet").at("mdotTotal") == 0.02,
          "secondary: the authored manual inlet keys persist (shadowed, never lost)");

    AppState re;
    check(re.loadDesign(saved).ok, "secondary: reload ok");
    check(re.plate.loop.has_value() && re.plate.loop->fluid.has_value() &&
              re.plate.loop->fluid == std::optional<CoolantFluidSpec>(meg30()),
          "secondary: the fluid adopts ==");
    check(re.plate.loop.has_value() && re.plate.loop->lines.has_value() &&
              re.plate.loop->lines->supply.has_value() && re.plate.loop->lines->ret.has_value() &&
              re.plate.loop->lines->supply->line.length == 6.0 &&
              re.plate.loop->lines->supply->line.innerDiameter == 0.012 &&
              re.plate.loop->lines->supply->line.bendCount == 4.0 &&
              re.plate.loop->lines->supply->line.heatGain == std::optional<double>(25.0) &&
              re.plate.loop->lines->ret->line.bendCount == 0.0 &&
              re.plate.loop->lines->ret->uaAmbient == std::optional<double>(1.5) &&
              re.plate.loop->lines->ret->tAmbient == std::optional<double>(298.15),
          "secondary: both lines adopt ==");
    check(re.plate.loop.has_value() && re.plate.loop->pump.has_value() &&
              re.plate.loop->pump->kind == PumpKind::FixedFlow &&
              re.plate.loop->pump->volumeFlow == std::optional<double>(3.3333333333333333e-4) &&
              !re.plate.loop->pump->mdot.has_value() &&
              re.plate.loop->pump->efficiency == std::optional<double>(0.6) &&
              !re.plate.loop->pump->heatToFluid.has_value(),
          "secondary: the pump adopts ==");
    check(re.plate.loop.has_value() && re.plate.loop->sink.has_value() &&
              re.plate.loop->sink->kind == SinkKind::Setpoint &&
              re.plate.loop->sink->supplyT == std::optional<double>(263.15),
          "secondary: the sink adopts ==");
    check(re.serializeDesign() == saved, "secondary: serialize is byte-idempotent through a reload");
  }
  // heatToFluid and the M2/M3/M4 kinds persist (they are refused by the run, never dropped).
  {
    AppState s;
    PlateLoopUI ui = fullSecondaryUi();
    ui.pump->kind = PumpKind::Curve;
    ui.pump->a0 = 2e5;
    ui.pump->a1 = -1e5;
    ui.pump->a2 = -5e4;
    ui.pump->heatToFluid = true;
    ui.sink->kind = SinkKind::EvaporatorUA;
    ui.sink->UA = 1200.0;
    ui.sink->Tsat = 251.15;
    s.plate.loop = ui;
    const std::string saved = s.serializeDesign();
    AppState re;
    check(re.loadDesign(saved).ok && re.plate.loop.has_value() && re.plate.loop->pump.has_value() &&
              re.plate.loop->pump->kind == PumpKind::Curve &&
              re.plate.loop->pump->a0 == std::optional<double>(2e5) &&
              re.plate.loop->pump->a2 == std::optional<double>(-5e4) &&
              re.plate.loop->pump->heatToFluid == std::optional<bool>(true) &&
              re.plate.loop->sink.has_value() && re.plate.loop->sink->kind == SinkKind::EvaporatorUA &&
              re.plate.loop->sink->UA == std::optional<double>(1200.0) &&
              re.plate.loop->sink->Tsat == std::optional<double>(251.15),
          "secondary: curve / heatToFluid / evaporatorUA persist for the later milestones");
    check(saved.find("\"heatToFluid\": true") != std::string::npos, "secondary: heatToFluid written");
  }
  // The sub-object rule: a malformed `pump` leaves `fluid` (and `sink`) adopted.
  {
    AppState s;
    const auto load = [&](const char* tail) { return s.loadDesign(designWithLoop(tail)).ok; };
    check(load(R"json(, "fluid": {"kind": "incomp", "name": "MEG", "massFraction": 0.3},
                       "pump": {"kind": "centrifugal", "mdot": 0.1},
                       "sink": {"kind": "setpoint", "supplyT": 263.15})json"),
          "sub-object: the design loads");
    check(s.plate.loop.has_value() && s.plate.loop->fluid.has_value() &&
              !s.plate.loop->pump.has_value() && s.plate.loop->sink.has_value(),
          "sub-object: an unknown pump kind drops the pump ONLY — fluid and sink adopt");
    check(load(R"json(, "fluid": {"kind": "incomp", "name": "MEG", "massFraction": 0.3},
                       "lines": {"supply": {"length": 6, "innerDiameter": -0.012}},
                       "sink": {"kind": "setpoint", "supplyT": 263.15})json") &&
              s.plate.loop.has_value() && !s.plate.loop->lines.has_value() &&
              s.plate.loop->fluid.has_value() && s.plate.loop->sink.has_value(),
          "sub-object: a non-positive line diameter drops `lines` only");
    check(load(R"json(, "lines": {"return": {"length": 6, "innerDiameter": 0.012, "uaAmbient": 2}},
                       "sink": {"kind": "setpoint", "supplyT": 263.15})json") &&
              s.plate.loop.has_value() && !s.plate.loop->lines.has_value(),
          "sub-object: uaAmbient without tAmbient drops `lines`");
    check(load(R"json(, "pump": {"kind": "fixedFlow", "mdot": "fast"},
                       "sink": {"kind": "setpoint", "supplyT": "cold"})json") &&
              s.plate.loop.has_value() && !s.plate.loop->pump.has_value() &&
              !s.plate.loop->sink.has_value(),
          "sub-object: a non-numeric member drops that sub-object");
    check(load(R"json(, "sink": {"kind": "chiller"})json") && s.plate.loop.has_value() &&
              !s.plate.loop->sink.has_value(),
          "sub-object: an unknown sink kind drops the sink (the loop still loads)");
    check(load(R"json(, "pump": {"kind": "fixedFlow", "heatToFluid": 1})json") &&
              s.plate.loop.has_value() && !s.plate.loop->pump.has_value(),
          "sub-object: a non-boolean heatToFluid drops the pump");
    check(load(R"json(, "lines": {"supply": {"length": 0, "innerDiameter": 0.012, "bendCount": 2,
                                              "totalBendAngle": 3.14159}})json") &&
              s.plate.loop.has_value() && s.plate.loop->lines.has_value() &&
              s.plate.loop->lines->supply.has_value() &&
              s.plate.loop->lines->supply->line.length == 0.0 &&
              s.plate.loop->lines->supply->line.totalBendAngle == std::optional<double>(3.14159) &&
              !s.plate.loop->lines->ret.has_value(),
          "sub-object: a zero-length line with bends is well-formed; `return` stays absent");
  }
  // E15 swarm review (9): an UNEDITED save is a true no-op on the loop block — a custom fluid
  // authored without `name` gains no "name": "custom", and an authored "bendCount": 0 survives.
  {
    AppState s;
    const std::string doc = designWithLoop(
        R"json(, "fluid": {"kind": "custom", "T0": 300, "rho0": 1000, "cp0": 4000, "k0": 0.6, "mu0": 0.001},
               "lines": {"supply": {"length": 6, "innerDiameter": 0.012, "bendCount": 0}},
               "sink": {"kind": "setpoint", "supplyT": 300})json");
    check(s.loadDesign(doc).ok && s.plate.loop.has_value() && s.plate.loop->fluid.has_value(),
          "idempotent: the unnamed custom fluid + bendCount 0 document loads");
    const nlohmann::ordered_json before = nlohmann::ordered_json::parse(doc);
    const nlohmann::ordered_json after = nlohmann::ordered_json::parse(s.serializeDesign());
    // ordered_json equality is ORDER-sensitive (ordered_map is a vector of pairs).
    check(after.at("plate").at("loop") == before.at("plate").at("loop"),
          "idempotent: an unedited save leaves the loop block member-for-member identical");
    check(!after.at("plate").at("loop").at("fluid").contains("name") &&
              after.at("plate").at("loop").at("lines").at("supply").contains("bendCount"),
          "idempotent: no injected name, the authored bendCount 0 kept");
  }
  // Load authority: a loop design WITHOUT the keys clears stale secondary state; presets clear.
  {
    AppState s;
    s.plate.loop = fullSecondaryUi();
    check(s.loadDesign(designWithLoop("")).ok, "stale: load a plain loop design over a secondary one");
    check(s.plate.loop.has_value() && !s.plate.loop->fluid.has_value() &&
              !s.plate.loop->lines.has_value() && !s.plate.loop->pump.has_value() &&
              !s.plate.loop->sink.has_value(),
          "stale: loading a loop design without the keys CLEARS fluid/lines/pump/sink");
    s.plate.loop = fullSecondaryUi();
    s.loadPlateDesignPreset("waterblock");
    check(!s.plate.loop.has_value(), "preset: apply clears the loop block (secondary included)");
    check(s.serializeDesign().find("\"sink\"") == std::string::npos,
          "preset: serialization carries no sink after the preset");
  }
  // Document-preserving patch: a foreign member inside the loop survives, the sink is inserted
  // at its anchor, and a later edit rewrites in place.
  {
    AppState s;
    const std::string doc = designWithLoop(
        R"json(, "zzForeign": {"keep": true},
               "sink": {"kind": "setpoint", "supplyT": 263.15})json");
    check(s.loadDesign(doc).ok && s.plate.loop.has_value() && s.plate.loop->sink.has_value(),
          "patch: the foreign-key document loads with the sink");
    s.plate.loop->sink->supplyT = 258.15;
    PumpSpec p;
    p.kind = PumpKind::FixedFlow;
    p.mdot = 0.3;
    s.plate.loop->pump = p;
    const std::string saved = s.serializeDesign();
    const nlohmann::ordered_json re = nlohmann::ordered_json::parse(saved);
    const nlohmann::ordered_json& loop = re.at("plate").at("loop");
    check(loop.contains("zzForeign") && loop.at("zzForeign").at("keep") == true,
          "patch: the foreign member survives the rewrite");
    check(loop.at("sink").at("supplyT") == 258.15 && loop.at("pump").at("mdot") == 0.3,
          "patch: the edited sink and the new pump are written");
    const std::vector<std::string> keys = keysOf(loop);
    const auto at = [&](const char* k) {
      return std::find(keys.begin(), keys.end(), std::string(k)) - keys.begin();
    };
    check(at("inlet") < at("pump") && at("pump") < at("sink"),
          "patch: pump is INSERTED before sink at the serializer's anchor", saved);
  }
}

// --------------------------------------------------------------------------------------------
// The derived inlet and the blockers
// --------------------------------------------------------------------------------------------
void inletAndBlocker() {
  {
    AppState s;
    s.plate.loop = fullSecondaryUi();
    const std::optional<PlateLoopInlet> inlet = s.effectiveLoopInlet();
    check(inlet.has_value() && inlet->fluid == "INCOMP::MEG-30%" &&
              inlet->phase == LoopPhase::SinglePhase && inlet->mdotTotal == 0.02 &&
              inlet->pressure == 2e5 && inlet->enthalpy == 0.0 && !inlet->quality.has_value() &&
              inlet->temperature == std::optional<double>(263.15),
          "effectiveLoopInlet secondary: fluid = the loop fluid name, T = the setpoint, ṁ = the "
          "authored placeholder under a volumeFlow pump, P = the datum",
          inlet.has_value() ? inlet->fluid : "<none>");
    s.plate.loop->pump->volumeFlow.reset();
    s.plate.loop->pump->mdot = 0.35;
    const std::optional<PlateLoopInlet> m = s.effectiveLoopInlet();
    check(m.has_value() && m->mdotTotal == 0.35,
          "effectiveLoopInlet secondary: a fixed-flow mdot shadows the authored ṁ");
    s.plate.loop->fluid.reset();
    const std::optional<PlateLoopInlet> noFluid = s.effectiveLoopInlet();
    check(noFluid.has_value() && noFluid->fluid == "Water",
          "effectiveLoopInlet secondary: no fluid object ⇒ the manual HEOS name");
    s.plate.loop->phaseManual = LoopPhase::TwoPhase;
    check(!s.effectiveLoopInlet().has_value(),
          "effectiveLoopInlet secondary: a two-phase manual phase does not derive");
  }
  {
    AppState s;
    meshed(s);
    s.plate.loop = fullSecondaryUi();
    check(!s.loopRunBlocker().has_value(), "blocker: the full setpoint loop is runnable",
          s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->source = LoopInletSource::FromCycle;
    check(s.loopRunBlocker() ==
              std::optional<std::string>(
                  "secondary loop needs a manual inlet — the chiller sink feeds the plate, not "
                  "the cycle's cold leg (pick manual, or remove the sink)"),
          "blocker: from-cycle inlet with a sink", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->source = LoopInletSource::Manual;
    s.plate.loop->phaseManual = LoopPhase::TwoPhase;
    check(s.loopRunBlocker() ==
              std::optional<std::string>(
                  "secondary loop is single-phase only (SECONDARY_LOOP_SINGLE_PHASE_ONLY) — pick "
                  "singlePhase, or remove the sink"),
          "blocker: two-phase with a sink", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->phaseManual = LoopPhase::SinglePhase;
    s.plate.loop->sink->supplyT.reset();
    check(s.loopRunBlocker() ==
              std::optional<std::string>("setpoint sink needs a supply temperature (supplyT)"),
          "blocker: setpoint without supplyT", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->sink->supplyT = 263.15;
    // E15/M2: the evaporator-UA sink is admitted once it carries UA > 0 and Tsat > 0.
    s.plate.loop->sink->kind = SinkKind::EvaporatorUA;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("evaporator-UA sink needs a conductance (UA, W/K) and a "
                                         "saturation temperature (Tsat, K)"),
          "blocker: evaporatorUA sink without UA/Tsat", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->sink->UA = 0.0;
    s.plate.loop->sink->Tsat = 251.15;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("evaporator-UA sink UA must be positive (W/K)"),
          "blocker: evaporatorUA UA 0", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->sink->UA = 1200.0;
    s.plate.loop->sink->Tsat = 0.0;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("evaporator-UA sink Tsat must be positive (K)"),
          "blocker: evaporatorUA Tsat 0", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->sink->Tsat = 251.15;
    check(!s.loopRunBlocker().has_value(), "blocker: evaporatorUA sink with UA and Tsat is admitted",
          s.loopRunBlocker().value_or("<none>"));
    {
      // effectiveLoopInlet anchors the table at Tsat for the UA sink (E15/M2).
      const std::optional<PlateLoopInlet> in = s.effectiveLoopInlet();
      check(in.has_value() && in->temperature == std::optional<double>(251.15),
            "effectiveLoopInlet secondary: the evaporatorUA sink anchors at Tsat",
            in.has_value() ? std::to_string(in->temperature.value_or(-1)) : "<none>");
    }
    s.plate.loop->sink->UA.reset();
    s.plate.loop->sink->Tsat.reset();
    s.plate.loop->sink->kind = SinkKind::FromCycle;
    // E15/M3: the fromCycle sink is admitted; its FIRST admission is a solved cycle (none here).
    // The thermal-absorber and compile admissions are pinned in app::app_state.
    check(s.loopRunBlocker() ==
              std::optional<std::string>(
                  "from-cycle sink needs a solved cycle — solve the Builder cycle first (or pick "
                  "the setpoint or evaporator-UA sink)"),
          "blocker: fromCycle sink", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->sink->kind = SinkKind::Setpoint;
    // E15/M4: the curve pump is admitted once its shape is valid; pump heat needs the curve.
    s.plate.loop->pump->kind = PumpKind::Curve;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("pump curve needs a positive shutoff head a0"),
          "blocker: pump curve without a0", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->pump->a0 = 135000.0;
    s.plate.loop->pump->a2 = 1.0;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("pump curve must be non-increasing (a1 <= 0, a2 <= 0)"),
          "blocker: rising pump curve", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->pump->a2 = -187500.0;
    s.plate.loop->pump->heatToFluid = true;
    check(!s.loopRunBlocker().has_value(), "blocker: a valid curve pump with pump heat runs",
          s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->pump->a0.reset();
    s.plate.loop->pump->a2.reset();
    s.plate.loop->pump->kind = PumpKind::FixedFlow;
    check(s.loopRunBlocker() ==
              std::optional<std::string>(
                  "pump heat to the fluid needs the pump curve — clear heatToFluid"),
          "blocker: pump heat on a fixed-flow pump", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->pump->heatToFluid = false;
    s.plate.loop->pump->volumeFlow.reset();
    check(s.loopRunBlocker() == std::optional<std::string>("fixed-flow pump needs mdot or volumeFlow"),
          "blocker: fixed-flow pump without a flow", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->pump->volumeFlow = 3.3333333333333333e-4;
    s.plate.loop->pump->mdot = 0.3;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("a pump takes mdot or volumeFlow, not both"),
          "blocker: mdot and volumeFlow both", s.loopRunBlocker().value_or("<none>"));
    // Swarm review (15): a curve pump's mdot / volumeFlow is its bisection seed — the same text.
    s.plate.loop->pump->kind = PumpKind::Curve;
    s.plate.loop->pump->a0 = 135000.0;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("a pump takes mdot or volumeFlow, not both"),
          "blocker: a curve pump with both seeds", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->pump->kind = PumpKind::FixedFlow;
    s.plate.loop->pump->a0.reset();
    s.plate.loop->pump->mdot.reset();
    s.plate.loop->pump->volumeFlow = 0.0;
    check(s.loopRunBlocker() == std::optional<std::string>("pump flow must be positive"),
          "blocker: non-positive flow", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->pump->volumeFlow = 3.3333333333333333e-4;
    s.plate.loop->pump->efficiency = 1.2;
    check(s.loopRunBlocker() == std::optional<std::string>("pump efficiency must lie in (0, 1]"),
          "blocker: efficiency out of range", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->pump->efficiency = 0.6;
    s.plate.loop->lines->ret->uaAmbient = -1.0;
    check(s.loopRunBlocker() == std::optional<std::string>("line ambient UA must be non-negative"),
          "blocker: negative ambient UA", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->lines->ret->uaAmbient = 1.5;
    s.plate.loop->pump.reset();
    check(!s.loopRunBlocker().has_value(), "blocker: no pump block ⇒ the authored ṁ, runnable",
          s.loopRunBlocker().value_or("<none>"));
    // The shipped blockers still come first.
    s.plate.wettedMode = WettedMode::FloodedPool;
    check(s.loopRunBlocker().has_value() &&
              s.loopRunBlocker()->find("flooded pool and bath") != std::string::npos,
          "blocker: the station-shape refusal precedes the secondary admissions");
  }
  // The run request carries PlateLoopSpec::secondary IFF a sink is authored.
  {
    AppState s;
    meshed(s);
    s.engineReady({});
    s.plate.loop = singlePhaseLoopUi();
    std::optional<PlateLoopRunRequest> plain = s.beginRunPlateLoop();
    check(plain.has_value() && !plain->spec.secondary.has_value(),
          "run request: no sink ⇒ no secondary block (the shipped spec)");
    if (plain.has_value()) s.failRunPlateLoop(plain->token, "test");
    s.engineReady({});
    s.plate.loop = fullSecondaryUi();
    std::optional<PlateLoopRunRequest> sec = s.beginRunPlateLoop();
    check(sec.has_value() && sec->spec.secondary.has_value(),
          "run request: a sink ⇒ the secondary block rides");
    if (sec.has_value() && sec->spec.secondary.has_value()) {
      const cryo::SecondaryLoopSpec& b = *sec->spec.secondary;
      check(b.fluid == std::optional<CoolantFluidSpec>(meg30()) && b.lines.has_value() &&
                b.lines->supply.has_value() && b.lines->ret.has_value() && b.pump.has_value() &&
                b.pump->volumeFlow == std::optional<double>(3.3333333333333333e-4) &&
                b.sink.kind == SinkKind::Setpoint && b.sink.supplyT == std::optional<double>(263.15),
            "run request: fluid / lines / pump / sink carried ==");
      check(sec->spec.inlet.temperature == std::optional<double>(263.15) &&
                sec->spec.inlet.fluid == "INCOMP::MEG-30%",
            "run request: the derived inlet carries the setpoint and the fluid name");
    }
  }
}

// --------------------------------------------------------------------------------------------
// E18 2F.1 (spec 2F test 1): the pure secondaryLoopIssues, row by row per section. The run-gate
// equality on a meshed plate is pinned in app::app_state (secondaryLoopIssuesEqualRunGate).
// --------------------------------------------------------------------------------------------
void pureIssues() {
  using cryo::app::LoopIssue;
  using cryo::app::LoopSection;
  using cryo::app::SecondaryLoopContext;
  using cryo::app::secondaryLoopIssues;
  const SecondaryLoopContext none{};
  const auto texts = [](const std::vector<LoopIssue>& v) {
    std::string out;
    for (const LoopIssue& i : v) out += "[" + i.text + "]";
    return out;
  };
  const auto only = [&](const PlateLoopUI& ui, const SecondaryLoopContext& ctx, LoopSection section,
                        const std::string& text, const std::string& name) {
    const std::vector<LoopIssue> got = secondaryLoopIssues(ui, ctx);
    check(got == std::vector<LoopIssue>{LoopIssue{section, text}}, "pure issues: " + name,
          texts(got));
  };

  // No sink ⇒ no secondary loop ⇒ no issue, even with broken fluid / lines / pump objects (the
  // run ignores them; the card says so).
  {
    PlateLoopUI ui = fullSecondaryUi();
    ui.sink.reset();
    ui.pump->mdot = 0.3;  // both flows
    ui.lines->supply->line.innerDiameter = 0.0;
    check(secondaryLoopIssues(ui, none).empty(), "pure issues: no sink ⇒ empty");
  }
  check(secondaryLoopIssues(fullSecondaryUi(), none).empty(), "pure issues: the full loop is clean");

  // Chiller rows.
  {
    PlateLoopUI ui = fullSecondaryUi();
    ui.sink->supplyT.reset();
    only(ui, none, LoopSection::Chiller, "setpoint sink needs a supply temperature (supplyT)",
         "setpoint without supplyT");
    ui = fullSecondaryUi();
    ui.sink->kind = SinkKind::EvaporatorUA;
    ui.sink->UA = 1200.0;
    only(ui, none, LoopSection::Chiller,
         "evaporator-UA sink needs a conductance (UA, W/K) and a saturation temperature (Tsat, K)",
         "UA sink without Tsat");
    // UA and Tsat are independent once both are present: both are listed, UA first.
    ui.sink->UA = 0.0;
    ui.sink->Tsat = 0.0;
    const std::vector<LoopIssue> both = secondaryLoopIssues(ui, none);
    check(both == std::vector<LoopIssue>{
                      {LoopSection::Chiller, "evaporator-UA sink UA must be positive (W/K)"},
                      {LoopSection::Chiller, "evaporator-UA sink Tsat must be positive (K)"}},
          "pure issues: UA 0 and Tsat 0 are both listed, in the gate's order", texts(both));
  }
  // The fromCycle chain: only the first missing precondition is named.
  {
    PlateLoopUI ui = fullSecondaryUi();
    ui.sink->kind = SinkKind::FromCycle;
    only(ui, none, LoopSection::Chiller,
         "from-cycle sink needs a solved cycle — solve the Builder cycle first (or pick the "
         "setpoint or evaporator-UA sink)",
         "fromCycle without a cycle (graph flags ignored)");
    only(ui, SecondaryLoopContext{true, false, true}, LoopSection::Chiller,
         "from-cycle sink: the Builder graph does not compile — fix the graph first",
         "fromCycle on a graph that does not compile (thermal flag ignored)");
    only(ui, SecondaryLoopContext{true, true, false}, LoopSection::Chiller,
         "from-cycle sink needs a thermal Evaporator part as the cold loop's heat absorber "
         "(SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR) — the absorber is a DX cold plate; swap it for "
         "an Evaporator, or pick the setpoint or evaporator-UA sink",
         "fromCycle on a DX absorber");
    check(secondaryLoopIssues(ui, SecondaryLoopContext{true, true, true}).empty(),
          "pure issues: fromCycle on a thermal Evaporator is clean");
  }
  // Pump rows.
  {
    PlateLoopUI ui = fullSecondaryUi();
    ui.pump->mdot = 0.3;
    only(ui, none, LoopSection::Pump, "a pump takes mdot or volumeFlow, not both", "both flows");
    ui = fullSecondaryUi();
    ui.pump->kind = PumpKind::Curve;
    ui.pump->a0 = -1.0;
    only(ui, none, LoopSection::Pump, "pump curve needs a positive shutoff head a0", "a0 <= 0");
    ui.pump->a0 = 135000.0;
    ui.pump->a1 = 2.0;
    only(ui, none, LoopSection::Pump, "pump curve must be non-increasing (a1 <= 0, a2 <= 0)",
         "a1 > 0");
    ui = fullSecondaryUi();
    ui.pump->heatToFluid = true;
    only(ui, none, LoopSection::Pump,
         "pump heat to the fluid needs the pump curve — clear heatToFluid", "heatToFluid on fixed flow");
    ui = fullSecondaryUi();
    ui.pump->efficiency = 1.2;
    only(ui, none, LoopSection::Pump, "pump efficiency must lie in (0, 1]", "efficiency 1.2");
    ui = fullSecondaryUi();
    ui.pump->volumeFlow.reset();
    only(ui, none, LoopSection::Pump, "fixed-flow pump needs mdot or volumeFlow", "no flow");
    ui = fullSecondaryUi();
    ui.pump->volumeFlow = -1.0;
    only(ui, none, LoopSection::Pump, "pump flow must be positive", "negative flow");
  }
  // Lines rows: the shipped UA check and the parser invariants.
  {
    PlateLoopUI ui = fullSecondaryUi();
    ui.lines->ret->uaAmbient = -1.0;
    only(ui, none, LoopSection::Lines, "line ambient UA must be non-negative", "negative UA");
    ui = fullSecondaryUi();
    ui.lines->supply->line.innerDiameter = 0.0;
    only(ui, none, LoopSection::Lines, "supply line inner diameter must be positive (m)", "ID 0");
    ui = fullSecondaryUi();
    ui.lines->ret->tAmbient.reset();
    only(ui, none, LoopSection::Lines,
         "return line ambient UA needs an ambient temperature (tAmbient, K)",
         "uaAmbient without tAmbient");
    ui = fullSecondaryUi();
    ui.lines->ret->line.length = -0.5;
    only(ui, none, LoopSection::Lines, "return line length must be zero or more (m)",
         "negative length");
    ui = fullSecondaryUi();
    ui.lines->supply->line.bendCount = -2.0;
    only(ui, none, LoopSection::Lines, "supply line bend count must be zero or more",
         "negative bends");
    ui = fullSecondaryUi();
    ui.lines->ret->tAmbient = std::numeric_limits<double>::quiet_NaN();
    only(ui, none, LoopSection::Lines, "return line values must be finite numbers", "NaN tAmbient");
  }
  // E18 2F.1 review: the pump and sink numbers parsePumpSpec / parseSinkSpec would drop on reload.
  // Each is listed AFTER the gate's checks, so a row the shipped gate refused keeps its first issue;
  // a value an earlier check already names is not flagged twice.
  {
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    PlateLoopUI ui = fullSecondaryUi();
    ui.pump->volumeFlow = inf;  // +inf passes "pump flow must be positive"
    only(ui, none, LoopSection::Pump, "pump values must be finite numbers", "+inf volumeFlow");
    ui = fullSecondaryUi();
    ui.pump->a1 = nan;  // left over on a fixed-flow pump
    only(ui, none, LoopSection::Pump, "pump values must be finite numbers",
         "NaN a1 on a fixed-flow pump");
    ui = fullSecondaryUi();
    ui.pump->volumeFlow = nan;  // already "pump flow must be positive": not flagged twice
    only(ui, none, LoopSection::Pump, "pump flow must be positive", "NaN volumeFlow named once");
    ui = fullSecondaryUi();
    ui.sink->supplyT = nan;
    only(ui, none, LoopSection::Chiller, "chiller sink values must be finite numbers",
         "NaN supplyT");
    ui = fullSecondaryUi();
    ui.sink->UA = inf;  // left over on a setpoint sink
    only(ui, none, LoopSection::Chiller, "chiller sink values must be finite numbers",
         "+inf UA on a setpoint sink");
    ui = fullSecondaryUi();
    ui.sink->kind = SinkKind::EvaporatorUA;
    ui.sink->UA = inf;
    ui.sink->Tsat = 253.15;  // the UA check already names it: not flagged twice
    only(ui, none, LoopSection::Chiller, "evaporator-UA sink UA must be positive (W/K)",
         "+inf UA on a UA sink named once");
    // The first issue stays the gate's: a NaN supplyT behind a pump refusal lists the pump first.
    ui = fullSecondaryUi();
    ui.sink->supplyT = nan;
    ui.pump->efficiency = 1.2;
    const std::vector<LoopIssue> got = secondaryLoopIssues(ui, none);
    check(got == std::vector<LoopIssue>{
                     {LoopSection::Pump, "pump efficiency must lie in (0, 1]"},
                     {LoopSection::Chiller, "chiller sink values must be finite numbers"}},
          "pure issues: a sink finiteness issue follows the gate's pump refusal", texts(got));
  }
  // Independent issues are all listed, in the gate's section order (Chiller, Pump, Lines), so
  // the first is the string the early-return gate gave.
  {
    PlateLoopUI ui = fullSecondaryUi();
    ui.source = LoopInletSource::FromCycle;
    ui.phaseManual = LoopPhase::TwoPhase;
    ui.pump->efficiency = 0.0;
    ui.lines->supply->line.innerDiameter = 0.0;
    ui.lines->ret->line.length = -1.0;
    const std::vector<LoopIssue> got = secondaryLoopIssues(ui, none);
    const std::vector<LoopSection> sections = [&] {
      std::vector<LoopSection> out;
      for (const LoopIssue& i : got) out.push_back(i.section);
      return out;
    }();
    check(sections == std::vector<LoopSection>{LoopSection::Chiller, LoopSection::Chiller,
                                               LoopSection::Pump, LoopSection::Lines,
                                               LoopSection::Lines},
          "pure issues: five independent issues, Chiller ⇒ Pump ⇒ Lines", texts(got));
    check(!got.empty() &&
              got.front().text ==
                  "secondary loop needs a manual inlet — the chiller sink feeds the plate, not the "
                  "cycle's cold leg (pick manual, or remove the sink)",
          "pure issues: the first is the inlet-source admission", texts(got));
    AppState s;
    meshed(s);
    s.plate.loop = ui;
    check(s.secondaryLoopIssues() == got && s.loopRunBlocker() == std::optional<std::string>(got.front().text),
          "pure issues: AppState builds the same list and the gate is its first entry",
          s.loopRunBlocker().value_or("<none>"));
  }
}

}  // namespace

int main() {
  persistence();
  inletAndBlocker();
  pureIssues();
  return exitCode();
}
