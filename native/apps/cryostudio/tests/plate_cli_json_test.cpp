// ============================================================================================
// plate_cli_json_test.cpp — independent app dump shape and optional-presence contract.
//
// E18 2D.4 (spec 2D "Results and user interface", [F] ruling 30(c)): the presence rules of
// ChannelResult::dPParts and ResultProvenance::channelsEngineVersion, on real solves with synthetic
// CoolProp-free property tables. dPParts: present on every single-phase channel the pressure floor
// did not act on, its three parts summing to that channel's dP; absent on a floored channel (which
// keeps CHANNEL_MARCH_PRESSURE_FLOOR; Uniform and, since E18 2D.7, Adaptive) and on every two-phase
// and supercritical channel.
// channelsEngineVersion: present only on Adaptive single-phase results; Uniform single-phase stamps
// the version as engineVersion. Absent ⇒ no key, so the dump of every other path keeps its keys.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/adaptive_field.hpp"
#include <memory>
#include "cryo/plate/sample.hpp"  // generateSamplePlate, makeBoxMesh (E18 2D.4 presence cases)
#include "cryo/plate/simulate.hpp"
#include "cryo/plate_loop.hpp"
#include "json_adapters.hpp"      // to_json/from_json for ResultProvenance and ChannelResult
#include "plate_cli_json.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

// ---- E18 2D.4 fixtures (CoolProp-free) -------------------------------------------------------

// Constant-cp water (the singlephase_unit fixture): h = 4180 (T - 290), rho = 1000 - 0.5 (T - 290).
cryo::LiquidPropTable liquidTable() {
  cryo::LiquidPropTable t;
  t.fluid = "Water";
  t.pressure = 1e5;
  t.Tsat = 372.76;
  for (int i = 0; i < 8; ++i) {
    const double T = 290.0 + 70.0 * i / 7.0;
    t.T.push_back(T);
    t.h.push_back(4180.0 * (T - 290.0));
    t.rho.push_back(1000.0 - 0.5 * (T - 290.0));
    t.mu.push_back(1e-3);
    t.k.push_back(0.6);
    t.cp.push_back(4180.0);
  }
  return t;
}

// The adaptive_channels_test saturation and supercritical tables.
cryo::SatTable saturationTable() {
  cryo::SatTable t;
  t.fluid = "R134a";
  t.Pcrit = 4e6;
  t.Tcrit = 374;
  t.molarMass = 0.102;
  for (double P : {200000., 300000., 400000., 500000.}) {
    t.P.push_back(P);
    t.Tbubble.push_back(260);
    t.Tdew.push_back(260);
    t.hF.push_back(200000);
    t.hG.push_back(400000);
    t.rhoF.push_back(1200);
    t.rhoG.push_back(15);
    t.muF.push_back(0.0002);
    t.muG.push_back(0.00001);
    t.kF.push_back(0.1);
    t.kG.push_back(0.02);
    t.cpF.push_back(2000);
    t.cpG.push_back(1000);
    t.sigma.push_back(0.01);
  }
  return t;
}

cryo::SupercriticalPropTable supercriticalTable() {
  cryo::SupercriticalPropTable t;
  t.fluid = "CO2";
  t.pressure = 8e6;
  t.Pcrit = 7.38e6;
  t.Tpc = 310;
  t.cpMax = 1000;
  t.ipc = 320000;
  for (double T : {290., 300., 310., 330., 380.}) {
    t.T.push_back(T);
    t.h.push_back(300000 + 1000 * (T - 290));
    t.rho.push_back(700);
    t.mu.push_back(0.00004);
    t.k.push_back(0.08);
    t.cp.push_back(1000);
  }
  return t;
}

// Uniform single-phase on the 5-bore sample plate (the singlephase_unit buildSpInput).
cryo::PlateSimInput uniformSinglePhaseInput(double inletPressure) {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material.k = 390;
  input.material.name = "copper";
  input.hCoolant = 5000;
  input.Tcoolant = 300;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = "Water";
  spec.mdotTotal = 0.005;
  spec.inletPressure = inletPressure;
  spec.inletEnthalpy = 4180.0 * (300.0 - 290.0);
  spec.phase = cryo::ChannelPhase::SinglePhase;
  spec.inletTemperature = 300.0;
  spec.inlet = cryo::PortBox{{0.0015, 0.0, 0.0}, {0.004, 0.06, 0.008}};
  spec.outlet = cryo::PortBox{{0.056, 0.0, 0.0}, {0.0585, 0.06, 0.008}};
  input.channels = spec;
  cryo::HeatSourceRect r;
  r.x = 0.01;
  r.y = 0.01;
  r.w = 0.04;
  r.d = 0.04;
  r.power = 200.0;
  r.label = "die";
  input.load.sources.push_back(r);
  return input;
}

// Adaptive: the adaptive_channels_test box, one straight 6 x 2 x 2 mm cavity (inward winding).
cryo::PlateSimInput adaptiveChannelInput(cryo::ChannelPhase phase) {
  cryo::PlateSimInput in;
  in.mesh = cryo::plate::makeBoxMesh({0, 0, 0}, {0.008, 0.008, 0.008});
  const cryo::TriangleMesh box = cryo::plate::makeBoxMesh({0.001, 0.003, 0.003}, {0.007, 0.005, 0.005});
  for (std::size_t t = 0; t < box.positions.size(); t += 9)
    for (std::size_t v = 0; v < 3; ++v)
      for (std::size_t d = 0; d < 3; ++d) in.mesh.positions.push_back(box.positions[t + (2 - v) * 3 + d]);
  in.material = {"Copper", 390};
  in.hCoolant = 1000;
  in.Tcoolant = 300;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect source;
  source.x = 0;
  source.y = 0;
  source.w = 0.008;
  source.d = 0.008;
  source.power = 0.2;
  in.load.sources = {source};
  cryo::ChannelFlowSpec channel;
  channel.mdotTotal = 0.005;
  channel.inlet = cryo::PortBox{{0.0005, 0.0025, 0.0025}, {0.002, 0.0055, 0.0055}};
  channel.outlet = cryo::PortBox{{0.006, 0.0025, 0.0025}, {0.0075, 0.0055, 0.0055}};
  channel.maxOuterIterations = 30;
  if (phase == cryo::ChannelPhase::SinglePhase) {
    channel.refrigerant = "Water";
    channel.inletPressure = 300000;
    channel.inletTemperature = 300;
    channel.phase = phase;
  } else if (phase == cryo::ChannelPhase::TwoPhase) {
    channel.refrigerant = "R134a";
    channel.inletPressure = 300000;
    channel.inletQuality = 0.1;
  } else {
    channel.refrigerant = "CO2";
    channel.inletPressure = 8e6;
    channel.inletTemperature = 300;
    channel.phase = phase;
  }
  in.channels = channel;
  cryo::AdaptiveDiscretizationPolicy policy;
  policy.minCellSize = 0.001;
  policy.maxCellSize = 0.002;
  policy.maxCells = 50000;
  cryo::DiscretizationSpec spec;
  spec.mode = cryo::DiscretizationMode::Adaptive;
  spec.adaptive = policy;
  in.discretization = spec;
  return in;
}

bool hasWarning(const cryo::PlateSimResult& r, const std::string& code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return true;
  return false;
}

std::vector<std::string> keysOf(const nlohmann::json& j) {
  std::vector<std::string> keys;
  for (auto it = j.begin(); it != j.end(); ++it) keys.push_back(it.key());
  return keys;
}

// The ChannelResult and ResultProvenance dump keys before spec 2D (sorted, nlohmann::json order);
// `phase` is present on single-phase and supercritical channels only.
const std::vector<std::string> kChannelKeysTwoPhase{
    "P",     "Tf",       "avgHydraulicDiameter", "cellCount",     "charge", "dP",
    "dryout", "dryoutMarginK", "dryoutS",          "exitQuality",   "exitSuperheat", "h",
    "hMean", "id",       "length",               "mdot",          "qpp",    "s",
    "volume", "x"};
const std::vector<std::string> kProvenanceKeys{"audits", "backend", "deterministic",
                                                "engineVersion", "precision"};

std::vector<std::string> withKey(std::vector<std::string> keys, const std::string& key) {
  keys.push_back(key);
  std::set<std::string> sorted(keys.begin(), keys.end());
  return {sorted.begin(), sorted.end()};
}

// Every channel of a single-phase result: dPParts present, parts sum to dP, the dump carries it
// as {acceleration, friction, ports} with the same values, and it round-trips through from_json.
void checkSplitPresent(const cryo::PlateSimResult& r, const char* label) {
  const std::string what(label);
  check(r.channels.has_value() && !r.channels->channels.empty(),
        (what + ": single-phase channels result present").c_str());
  if (!r.channels) return;
  const nlohmann::json dump = cryostudio::canonicalPlateResultJson(r);
  for (std::size_t i = 0; i < r.channels->channels.size(); ++i) {
    const cryo::ChannelResult& c = r.channels->channels[i];
    check(c.dPParts.has_value(), (what + ": an unfloored single-phase channel carries dPParts").c_str());
    if (!c.dPParts) continue;
    const double sum = c.dPParts->friction + c.dPParts->ports + c.dPParts->acceleration;
    std::printf("%s ch%d: dP %.9g Pa = friction %.9g + ports %.9g + acceleration %.9g\n", label,
                c.id, c.dP, c.dPParts->friction, c.dPParts->ports, c.dPParts->acceleration);
    check(c.dP > 0 && std::abs(sum - c.dP) <= 1e-9 * c.dP,
          (what + ": friction + ports + acceleration = dP to 1e-9").c_str());
    check(c.dPParts->friction > 0 && c.dPParts->ports > 0,
          (what + ": friction and port parts are positive").c_str());
    const nlohmann::json& e = dump.at("channels").at("channels").at(i);
    check(keysOf(e) == withKey(withKey(kChannelKeysTwoPhase, "phase"), "dPParts"),
          (what + ": the channel dump gains exactly the dPParts key").c_str());
    if (!e.contains("dPParts")) continue;
    check(keysOf(e.at("dPParts")) == std::vector<std::string>{"acceleration", "friction", "ports"} &&
              e.at("dPParts").at("friction") == c.dPParts->friction &&
              e.at("dPParts").at("ports") == c.dPParts->ports &&
              e.at("dPParts").at("acceleration") == c.dPParts->acceleration,
          (what + ": dPParts dumps {acceleration, friction, ports} verbatim").c_str());
    const cryo::ChannelResult back = e.get<cryo::ChannelResult>();
    check(back.dPParts.has_value() && back.dPParts->friction == c.dPParts->friction &&
              back.dPParts->ports == c.dPParts->ports &&
              back.dPParts->acceleration == c.dPParts->acceleration,
          (what + ": dPParts round-trips through readOpt").c_str());
  }
}

// The orchestrator's duct shape reaches the march: the port part is referenced to
// G_c = mdot / A_c, so it lies between the constant-density bounds at the inlet density and at the
// lowest density the heated fixture fluid can reach (rho falls with T). Adaptive (sectionArea 0):
// A_c = volume / (length + extraLength), extraLength 0. Uniform since E18 2D.8 ([F] ruling 44):
// A_c is the section between the ports, passed as sectionArea (the sample plate's 5 x 4 mm bore,
// 20 mm^2), where spec 2D's volume / (length + dx) read 20.36 mm^2 with the two-layer inlet box
// here. The candidates differ by more than the band ((55/54)^2, 3.7 %), so the check tells them
// apart.
void checkPortsUseShape(const cryo::PlateSimResult& r, double extraLength, double rhoIn,
                        double rhoMin, const char* label, double sectionArea = 0) {
  if (!r.channels) return;
  for (const cryo::ChannelResult& c : r.channels->channels) {
    if (!c.dPParts) continue;
    const double areaC = sectionArea > 0 ? sectionArea : c.volume / (c.length + extraLength);
    const double Gc2 = (c.mdot / areaC) * (c.mdot / areaC);
    const double lo = 0.5 * Gc2 / (2 * rhoIn) + 1.0 * Gc2 / (2 * rhoIn);
    const double hi = 0.5 * Gc2 / (2 * rhoIn) + 1.0 * Gc2 / (2 * rhoMin);
    std::printf("%s ch%d: ports %.9g Pa within [%.9g, %.9g] (extraLength %g m)\n", label, c.id,
                c.dPParts->ports, lo, hi, extraLength);
    check(c.dPParts->ports >= lo * (1 - 1e-12) && c.dPParts->ports <= hi * (1 + 1e-12),
          (std::string(label) + ": the port part uses the orchestrator's A_c").c_str());
  }
}

// A result whose channels must carry no split: no dPParts member and no dump key.
void checkSplitAbsent(const cryo::PlateSimResult& r, const char* label) {
  const std::string what(label);
  check(r.channels.has_value() && !r.channels->channels.empty(), (what + ": channels result present").c_str());
  if (!r.channels) return;
  const nlohmann::json dump = cryostudio::canonicalPlateResultJson(r);
  for (std::size_t i = 0; i < r.channels->channels.size(); ++i) {
    check(!r.channels->channels[i].dPParts.has_value(), (what + ": no dPParts").c_str());
    check(!dump.at("channels").at("channels").at(i).contains("dPParts"),
          (what + ": the channel dump has no dPParts key").c_str());
  }
}

void provenanceAbsent(const cryo::PlateSimResult& r, const char* label) {
  const std::string what(label);
  check(!r.provenance || !r.provenance->channelsEngineVersion.has_value(),
        (what + ": no channelsEngineVersion").c_str());
  if (r.provenance) {
    const nlohmann::json p = *r.provenance;
    check(!p.contains("channelsEngineVersion"), (what + ": the provenance JSON has no key").c_str());
  }
}

void dpPartsPresenceRule() {
  const cryo::LiquidPropTable liquid = liquidTable();

  // (1) Uniform single-phase, unfloored: every channel carries its split; the engine version is
  //     the native one in engineVersion and channelsEngineVersion is absent.
  const cryo::PlateSimResult sp =
      cryo::plate::simulatePlate(uniformSinglePhaseInput(200000), std::nullopt, nullptr, {}, liquid);
  check(sp.ok && !hasWarning(sp, "CHANNEL_MARCH_PRESSURE_FLOOR"), "uniform sp: ok and unfloored");
  checkSplitPresent(sp, "uniform sp");
  // Uniform passes extraLength dx (the 1 mm voxel); the inlet is 300 K (rho 995) and the fixture
  // fluid cannot pass 360 K (rho 965).
  checkPortsUseShape(sp, 0.001, 995.0, 965.0, "uniform sp", 20e-6);  // E18 2D.8: the true section
  check(sp.provenance.has_value() &&
            sp.provenance->engineVersion == std::string(cryo::E7_SP_ENGINE_VERSION) &&
            sp.provenance->engineVersion == "e7-sp-native-1.1.0",
        "uniform sp: provenance.engineVersion is e7-sp-native-1.1.0");
  provenanceAbsent(sp, "uniform sp");

  // (2) Uniform single-phase, floored ([F] ruling 30(c)): the channels drop about 7.6 Pa, so a
  //     10 Pa inlet puts the 5 Pa floor (half the inlet) inside every channel: each is floored,
  //     keeps the floor warning and carries no split.
  const cryo::PlateSimResult floored =
      cryo::plate::simulatePlate(uniformSinglePhaseInput(10), std::nullopt, nullptr, {}, liquid);
  check(hasWarning(floored, "CHANNEL_MARCH_PRESSURE_FLOOR"),
        "uniform sp floored: CHANNEL_MARCH_PRESSURE_FLOOR is raised");
  checkSplitAbsent(floored, "uniform sp floored");
  if (floored.channels) {
    for (const cryo::ChannelResult& c : floored.channels->channels)
      check(c.phase.has_value() && *c.phase == cryo::ChannelPhase::SinglePhase && c.dP > 0,
            "uniform sp floored: the channel is still a single-phase result with a dP");
  }

  // (3) Adaptive single-phase: split present, channelsEngineVersion stamped beside the Adaptive
  //     algorithmVersion; the provenance JSON carries the key and reads it back.
  const cryo::PlateSimResult asp = cryo::plate::simulatePlate(
      adaptiveChannelInput(cryo::ChannelPhase::SinglePhase), std::nullopt, nullptr, {}, liquid);
  check(asp.ok && asp.adaptive != nullptr, "adaptive sp: ok");
  checkSplitPresent(asp, "adaptive sp");
  checkPortsUseShape(asp, 0.0, 995.0, 965.0, "adaptive sp");  // Adaptive passes extraLength 0
  check(asp.provenance.has_value() && asp.adaptive &&
            asp.provenance->engineVersion == asp.adaptive->algorithmVersion &&
            asp.provenance->channelsEngineVersion == std::string(cryo::E7_SP_ENGINE_VERSION),
        "adaptive sp: engineVersion is the algorithmVersion, channelsEngineVersion e7-sp-native-1.1.0");
  if (asp.provenance) {
    const nlohmann::json p = *asp.provenance;
    check(keysOf(p) == withKey(kProvenanceKeys, "channelsEngineVersion") &&
              p.at("channelsEngineVersion") == "e7-sp-native-1.1.0",
          "adaptive sp: the provenance JSON gains exactly channelsEngineVersion");
    const cryo::ResultProvenance back = p.get<cryo::ResultProvenance>();
    check(back.channelsEngineVersion == asp.provenance->channelsEngineVersion,
          "adaptive sp: channelsEngineVersion round-trips through readOpt");
  }

  // (3b) Adaptive single-phase, floored (E18 2D.7, [F] ruling 37(f)): adaptive_channels.cpp keeps
  //      its own copy of the ruling 30(c) condition, so it gets its own case. The unfloored run
  //      above drops about 1522 Pa (ports 1178 Pa); a 1000 Pa inlet puts the 500 Pa floor (half the
  //      inlet) inside the channel: the result stays ok, the channel stops at the floor, keeps
  //      CHANNEL_MARCH_PRESSURE_FLOOR and carries no split. channelsEngineVersion is still stamped:
  //      the floor removes the split, not the single-phase closure.
  check(asp.channels && asp.channels->channels.size() == 1 &&
            asp.channels->channels[0].dP > 1000.0,
        "adaptive sp: the unfloored drop exceeds the floored case's 1000 Pa inlet");
  cryo::PlateSimInput flooredAdaptiveInput = adaptiveChannelInput(cryo::ChannelPhase::SinglePhase);
  flooredAdaptiveInput.channels->inletPressure = 1000;
  const cryo::PlateSimResult aspFloored =
      cryo::plate::simulatePlate(flooredAdaptiveInput, std::nullopt, nullptr, {}, liquid);
  check(aspFloored.ok && aspFloored.adaptive != nullptr, "adaptive sp floored: ok");
  check(hasWarning(aspFloored, "CHANNEL_MARCH_PRESSURE_FLOOR"),
        "adaptive sp floored: CHANNEL_MARCH_PRESSURE_FLOOR is raised");
  checkSplitAbsent(aspFloored, "adaptive sp floored");
  if (aspFloored.channels) {
    for (const cryo::ChannelResult& c : aspFloored.channels->channels) {
      std::printf("adaptive sp floored ch%d: dP %.9g Pa, no dPParts\n", c.id, c.dP);
      check(c.phase.has_value() && *c.phase == cryo::ChannelPhase::SinglePhase && c.dP == 500.0,
            "adaptive sp floored: a single-phase channel stopped at the floor, half the inlet");
    }
  }
  check(aspFloored.provenance.has_value() &&
            aspFloored.provenance->channelsEngineVersion == std::string(cryo::E7_SP_ENGINE_VERSION),
        "adaptive sp floored: channelsEngineVersion is still stamped");

  // (4) Adaptive two-phase and supercritical: no split, no channelsEngineVersion, and the channel
  //     dump keys are exactly the pre-2D set (absent ⇒ byte-identical).
  const cryo::PlateSimResult tp = cryo::plate::simulatePlate(
      adaptiveChannelInput(cryo::ChannelPhase::TwoPhase), saturationTable(), nullptr, {});
  check(tp.ok, "adaptive two-phase: ok");
  checkSplitAbsent(tp, "adaptive two-phase");
  provenanceAbsent(tp, "adaptive two-phase");
  if (tp.channels) {
    const nlohmann::json dump = cryostudio::canonicalPlateResultJson(tp);
    for (const nlohmann::json& e : dump.at("channels").at("channels"))
      check(keysOf(e) == kChannelKeysTwoPhase, "adaptive two-phase: channel dump keys are the pre-2D set");
  }
  if (tp.provenance) {
    check(keysOf(nlohmann::json(*tp.provenance)) == kProvenanceKeys,
          "adaptive two-phase: provenance JSON keys are the pre-2D set");
  }
  const cryo::PlateSimResult sc = cryo::plate::simulatePlate(
      adaptiveChannelInput(cryo::ChannelPhase::Supercritical), std::nullopt, nullptr, {},
      std::nullopt, supercriticalTable());
  check(sc.ok, "adaptive supercritical: ok");
  checkSplitAbsent(sc, "adaptive supercritical");
  provenanceAbsent(sc, "adaptive supercritical");
  if (sc.channels) {
    const nlohmann::json dump = cryostudio::canonicalPlateResultJson(sc);
    for (const nlohmann::json& e : dump.at("channels").at("channels"))
      check(keysOf(e) == withKey(kChannelKeysTwoPhase, "phase"),
            "adaptive supercritical: channel dump keys are the pre-2D set");
  }

  // (5) No channels at all (E0, Uniform and Adaptive): neither field anywhere.
  cryo::PlateSimInput e0 = uniformSinglePhaseInput(200000);
  e0.channels.reset();
  const cryo::PlateSimResult e0r = cryo::plate::simulatePlate(e0, std::nullopt);
  check(e0r.ok && !e0r.channels.has_value(), "E0: ok with no channels result");
  provenanceAbsent(e0r, "E0");
  check(cryostudio::canonicalPlateResultJson(e0r).at("channels").is_null(), "E0: channels dump null");
  cryo::PlateSimInput ae0 = adaptiveChannelInput(cryo::ChannelPhase::SinglePhase);
  ae0.channels.reset();
  const cryo::PlateSimResult ae0r = cryo::plate::simulatePlate(ae0, std::nullopt);
  check(ae0r.ok && ae0r.provenance.has_value() && !ae0r.channels.has_value(),
        "adaptive E0: ok with provenance and no channels");
  provenanceAbsent(ae0r, "adaptive E0");

  // (6) Synthetic: a default (two-phase) channel and a default provenance dump the pre-2D keys.
  check(keysOf(nlohmann::json(cryo::ChannelResult{})) == kChannelKeysTwoPhase,
        "a channel without dPParts dumps the pre-2D key set");
  check(keysOf(nlohmann::json(cryo::ResultProvenance{})) == kProvenanceKeys,
        "a provenance without channelsEngineVersion dumps the pre-2D key set");
}

}  // namespace

int main() {
  dpPartsPresenceRule();  // E18 2D.4
  {  // E19 no-cap: the machine's budget is runtime-only — never in a dump or a fingerprint.
    cryo::PlateSimInput input;
    input.voxelSize = 0.001;
    input.maxSolidCells = 600000;
    const auto without = cryostudio::canonicalPlateInputJson(input);
    const auto withoutOmit = cryostudio::canonicalPlateInputJson(input, cryostudio::MeshEncoding::Omit);
    input.hostMemoryBudgetBytes = 123;
    check(cryostudio::canonicalPlateInputJson(input).dump() == without.dump(),
          "E19: hostMemoryBudgetBytes leaves the canonical input unchanged");
    check(cryostudio::canonicalPlateInputJson(input, cryostudio::MeshEncoding::Omit).dump() ==
              withoutOmit.dump(),
          "E19: hostMemoryBudgetBytes leaves the fingerprinted input unchanged");
  }
  {  // E16: the comparison seam cannot hide a method/policy mismatch.
    cryo::PlateSimInput input;
    const auto legacy = cryostudio::canonicalPlateInputJson(input);
    check(!legacy.contains("discretization"), "E16: legacy canonical input omits policy");
    input.discretization = cryo::DiscretizationSpec{};
    const auto uniform = cryostudio::canonicalPlateInputJson(input);
    check(uniform["discretization"] == nlohmann::json({{"version", 1}, {"mode", "uniform"}}),
          "E16: canonical input exposes explicit Uniform");
    input.discretization->mode = cryo::DiscretizationMode::Adaptive;
    input.discretization->adaptive = cryo::AdaptiveDiscretizationPolicy{};
    const auto adaptive = cryostudio::canonicalPlateInputJson(input);
    check(adaptive["discretization"]["mode"] == "adaptive" &&
          adaptive["discretization"]["adaptive"]["maxCells"] == 600000 &&
          adaptive["discretization"]["adaptive"]["minCellSize"] == 0.00025,
          "E16: canonical input exposes complete SI Adaptive policy");
    input.discretization.reset();
    check(cryostudio::canonicalPlateInputJson(input) == legacy,
          "E16: removing optional policy restores complete legacy canonical input");
  }
  {  // E17 1D.8: markingFraction is printed, in the input and the result, only when it is set.
    cryo::PlateSimInput input;
    input.discretization =
        cryo::DiscretizationSpec{1, cryo::DiscretizationMode::Adaptive, cryo::AdaptiveDiscretizationPolicy{}};
    const auto without = cryostudio::canonicalPlateInputJson(input);
    check(!without["discretization"]["adaptive"].contains("markingFraction") &&
              without["discretization"]["adaptive"].size() == 5,
          "E17 1D.8: canonical input omits an absent markingFraction");
    input.discretization->adaptive->markingFraction = 0.5;
    check(cryostudio::canonicalPlateInputJson(input)["discretization"]["adaptive"]["markingFraction"] == 0.5,
          "E17 1D.8: canonical input prints a set markingFraction");
    auto field = std::make_shared<cryo::AdaptivePlateField>();
    cryo::PlateSimResult result;
    result.ok = true;
    result.adaptive = field;
    const auto plain = cryostudio::canonicalPlateResultJson(result).at("adaptive").at("requestedPolicy");
    check(!plain.contains("markingFraction") && plain.size() == 5,
          "E17 1D.8: the result's requestedPolicy omits an absent markingFraction");
    field->requestedPolicy.markingFraction = 0.5;
    const auto marked = cryostudio::canonicalPlateResultJson(result).at("adaptive").at("requestedPolicy");
    check(marked.contains("markingFraction") && marked.at("markingFraction") == 0.5,
          "E17 1D.8: the result's requestedPolicy prints a set markingFraction");
  }
  {
    cryo::PlateSimInput input;
    const nlohmann::json json = cryostudio::canonicalPlateInputJson(input);
    check(json.at("channels").is_null() && json.at("flooded").is_null() &&
              json.at("floodLevel").is_null() && json.at("floodVaporH").is_null() &&
              json.at("hAmbient").is_null() && json.at("Tambient").is_null() &&
              json.at("maxIterations").is_null() && json.at("tolerance").is_null(),
          "input CLI schema null-emits its unavailable optional fields");

    cryo::FloodedPoolSpec flooded;
    flooded.refrigerant = "R290";
    flooded.pressure = 300000;
    flooded.chargeInverse = cryo::FloodedChargeInverse{0.5, 0.1, 0.02};
    input.flooded = flooded;
    const nlohmann::json present = cryostudio::canonicalPlateInputJson(input);
    check(present.at("flooded").at("refrigerant") == "R290" &&
              present.at("flooded").at("chargeInverse").at("commandedKg") == 0.5,
          "input CLI schema includes flooded charge-inverse data when present");
  }

  // E14/M4: `component` and `sourceBodyComponents` ride the canonical INPUT dump only when set —
  // --check-input-vs-lower is blind to a lowering that drops or invents either otherwise.
  {
    cryo::PlateSimInput input;
    cryo::SourceBodySpec body;
    body.id = "gpu";
    body.power = 10;
    input.sourceBodies = {body};
    nlohmann::json json = cryostudio::canonicalPlateInputJson(input);
    check(!json.at("sourceBodies").at(0).contains("component") &&
              !json.contains("sourceBodyComponents"),
          "an untagged body emits no component key and no sourceBodyComponents array");

    cryo::TriangleMesh mesh;
    mesh.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    input.sourceBodies[0].component = 1;
    input.sourceBodyComponents = {std::nullopt, mesh};
    json = cryostudio::canonicalPlateInputJson(input);
    check(json.at("sourceBodies").at(0).at("component").is_number_integer() &&
              json.at("sourceBodies").at(0).at("component") == 1,
          "component emits as one integer");
    check(json.at("sourceBodyComponents").size() == 2 &&
              json.at("sourceBodyComponents").at(0).is_null() &&
              json.at("sourceBodyComponents").at(1).at("positions").size() ==
                  mesh.positions.size(),
          "a hidden or untagged slot is null at its ORIGINAL index; a resolved slot is its mesh");
  }

  {
    cryo::PlateSimResult result;
    check(!cryostudio::canonicalPlateResultJson(result).contains("adaptive"),
          "legacy canonical result omits adaptive field entirely");
    auto field=std::make_shared<cryo::AdaptivePlateField>();
    field->domainMin={0,0,0};field->domainMax={1,1,1};field->meshFingerprint="physical-test";
    field->resolution=cryo::AdaptiveResolutionState::BudgetExhausted;
    cryo::AdaptivePlateCell cell;cell.min={0,0,0};cell.max={1,1,1};cell.temperature=301;
    cell.heatFlux=std::array<double,3>{1,2,3};field->cells.push_back(cell);
    cryo::AdaptiveResolutionLevel level;level.pass=2;level.cells=1;level.maxIndicator=.3;level.markedCells=1;
    field->levels.push_back(level);result.adaptive=field;
    auto published=cryostudio::canonicalPlateResultJson(result);
    check(published["adaptive"]["resolution"]=="budgetExhausted" &&
          published["adaptive"]["cells"][0]["heatFlux"][2]==3 &&
          published["adaptive"]["levels"][0]["markedCells"]==1 &&
          !published["adaptive"]["levels"][0].contains("temperatureChange"),
          "physical field, unmet target and optional level evidence export faithfully");
    result.adaptive.reset();
    field->transientFrame=cryo::AdaptiveTransientFrameIdentity{"run-a",3,.75};result.adaptive=field;
    published=cryostudio::canonicalPlateResultJson(result);
    check(published["adaptive"]["transientFrame"]["runFingerprint"]=="run-a" &&
          published["adaptive"]["transientFrame"]["stepIndex"]==3 &&
          published["adaptive"]["transientFrame"]["timeS"]==.75,
          "real adaptive transient run/frame identity survives canonical export");
    result.adaptive.reset();
    result.T = {std::numeric_limits<float>::quiet_NaN()};
    nlohmann::json json = cryostudio::canonicalPlateResultJson(result);
    check(json.at("error").is_null() && json.at("channels").is_null(),
          "result CLI schema retains its established null error/channels diagnostics");
    check(!json.contains("flooded") && !json.contains("contactSources"),
          "result-only opt-in decorations are absent when unavailable");
    const nlohmann::json reparsed = nlohmann::json::parse(json.dump());
    check(reparsed.at("T").at(0).is_null(), "non-finite temperature serializes as null");

    cryo::FloodedChargeResult flooded;
    flooded.levelFraction = 0.4;
    flooded.converged = true;
    result.flooded = flooded;
    cryo::ContactSourceResult unlabeled;
    unlabeled.TbaseAvg = 280;
    cryo::ContactSourceResult labeled;
    labeled.label = "CPU";
    labeled.junctionTemp = 300;
    result.contactSources = std::vector<cryo::ContactSourceResult>{unlabeled, labeled};
    json = cryostudio::canonicalPlateResultJson(result);
    check(json.contains("flooded") && json.at("flooded").at("converged") == true,
          "flooded result decoration is emitted when present");
    check(!json.at("contactSources").at(0).contains("label") &&
              json.at("contactSources").at(1).at("label") == "CPU",
          "contact label is elided or emitted per-entry");
    check(!json.contains("solveForResult"),
          "solveForResult is absent when unavailable (E5-gamma presence rule)");

    // E5γ: present iff set; allowablePower/achievedJunctionTemp elided when nullopt (the
    // finite-guard rule — the engine only assigns them finite).
    cryo::SolveForResult degenerate;
    degenerate.label = "die";
    degenerate.method = "bisection";
    degenerate.solves = 3;
    degenerate.converged = false;
    result.solveForResult = degenerate;
    json = cryostudio::canonicalPlateResultJson(result);
    check(json.at("solveForResult").at("label") == "die" &&
              json.at("solveForResult").at("converged") == false &&
              json.at("solveForResult").at("solves") == 3 &&
              !json.at("solveForResult").contains("allowablePower") &&
              !json.at("solveForResult").contains("achievedJunctionTemp"),
          "solveForResult emits identity fields and elides absent finite-guarded optionals");
    result.solveForResult->allowablePower = 123.5;
    result.solveForResult->achievedJunctionTemp = 301.25;
    json = cryostudio::canonicalPlateResultJson(result);
    check(json.at("solveForResult").at("allowablePower") == 123.5 &&
              json.at("solveForResult").at("achievedJunctionTemp") == 301.25,
          "solveForResult emits allowablePower/achievedJunctionTemp when present");
  }

  // ---- E13/P2 (D-E13-17): the loop dump's key order + presence rules --------------------------
  {
    cryo::PlateLoopSpec spec;
    spec.inlet.fluid = "R134a";
    spec.inlet.phase = cryo::LoopPhase::TwoPhase;
    spec.inlet.mdotTotal = 0.02;
    spec.inlet.pressure = 3e5;
    spec.inlet.enthalpy = 2.4e5;
    cryo::PlateLoopBranchSpec branch;
    branch.id = "b1";
    cryo::PlateLoopStationSpec station;
    station.id = "b1s1";
    branch.stations.push_back(station);
    spec.branches.push_back(branch);

    nlohmann::json specJson = cryostudio::canonicalPlateLoopSpecJson(spec);
    std::vector<std::string> specKeys;
    for (auto it = specJson.begin(); it != specJson.end(); ++it) specKeys.push_back(it.key());
    check(specKeys == std::vector<std::string>{"branches", "e0Reference", "inlet"},
          "loop spec dump key order is pinned");
    std::vector<std::string> inletKeys;
    for (auto it = specJson.at("inlet").begin(); it != specJson.at("inlet").end(); ++it) {
      inletKeys.push_back(it.key());
    }
    check(inletKeys == std::vector<std::string>{"enthalpy", "fluid", "mdotTotal", "phase",
                                                "pressure"},
          "loop spec inlet elides quality/temperature when absent");
    check(specJson.at("inlet").at("phase") == "twoPhase" &&
              specJson.at("e0Reference") == "inlet",
          "loop spec inlet phase and e0Reference are spelled");
    check(specJson.at("branches").at(0).at("id") == "b1" &&
              specJson.at("branches").at(0).at("stations").at(0).at("id") == "b1s1" &&
              specJson.at("branches").at(0).at("stations").at(0).at("input").contains("voxelSize"),
          "each station carries its canonical plate input");
    spec.inlet.quality = 0.2;
    spec.inlet.temperature = 300.0;
    spec.inlet.phase = cryo::LoopPhase::SinglePhase;
    spec.e0Reference = cryo::E0Reference::Mean;
    specJson = cryostudio::canonicalPlateLoopSpecJson(spec);
    check(specJson.at("inlet").at("quality") == 0.2 &&
              specJson.at("inlet").at("temperature") == 300.0 &&
              specJson.at("inlet").at("phase") == "singlePhase" &&
              specJson.at("e0Reference") == "mean",
          "loop spec emits quality/temperature/mean when set");

    cryo::PlateLoopResult result;
    result.ok = true;
    result.plateSolves = 2;
    result.splitIterations = 1;
    result.splitConverged = true;
    result.ratio = 1.0;
    result.dPCommon = 1234.5;
    result.totalDuty = 640.0;
    result.mixedExit.pressure = 2.9e5;
    result.mixedExit.enthalpy = 2.6e5;
    result.mixedExit.temperature = 273.0;
    cryo::PlateLoopBranchResult br;
    br.id = "b1";
    br.mdot = 0.02;
    br.dP = 1234.5;
    br.duty = 640.0;
    cryo::PlateLoopStationResult st;
    st.id = "b1s1";
    st.Tref = 273.0;
    st.powerRequested = 120.0;
    st.duty = 640.0;
    st.dP = 1234.5;
    br.stations.push_back(st);
    result.branches.push_back(br);

    nlohmann::json resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    std::vector<std::string> resultKeys;
    for (auto it = resultJson.begin(); it != resultJson.end(); ++it) {
      resultKeys.push_back(it.key());
    }
    check(resultKeys ==
              std::vector<std::string>{"branches", "cancelled", "dPCommon", "engineVersion",
                                       "error", "ledinegg", "mixedExit", "ok", "plateSolves",
                                       "ratio", "splitConverged", "splitIterations", "spread",
                                       "totalDuty", "warnings"},
          "loop result dump key order is pinned");
    check(resultJson.at("engineVersion") == "plate-loop-0.1.0",
          "the loop dump stamps PLATE_LOOP_ENGINE_VERSION");
    check(resultJson.at("plateSolves").is_number_integer() &&
              resultJson.at("plateSolves") == 2 && resultJson.at("splitIterations") == 1,
          "plateSolves / splitIterations serialize as integers");
    check(resultJson.at("error").is_null(), "an ok result writes a null error");
    std::vector<std::string> stateKeys;
    for (auto it = resultJson.at("mixedExit").begin(); it != resultJson.at("mixedExit").end();
         ++it) {
      stateKeys.push_back(it.key());
    }
    check(stateKeys ==
              std::vector<std::string>{"clamped", "enthalpy", "pressure", "temperature"},
          "a CoolantState elides quality when absent");
    result.mixedExit.quality = 0.85;
    resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    check(resultJson.at("mixedExit").at("quality") == 0.85,
          "a CoolantState emits quality when present");
    std::vector<std::string> branchKeys;
    for (auto it = resultJson.at("branches").at(0).begin();
         it != resultJson.at("branches").at(0).end(); ++it) {
      branchKeys.push_back(it.key());
    }
    check(branchKeys == std::vector<std::string>{"dP", "duty", "id", "mdot", "stations"},
          "loop branch key order is pinned");
    std::vector<std::string> stationKeys;
    const nlohmann::json& stationJson = resultJson.at("branches").at(0).at("stations").at(0);
    for (auto it = stationJson.begin(); it != stationJson.end(); ++it) {
      stationKeys.push_back(it.key());
    }
    check(stationKeys == std::vector<std::string>{"Tref", "dP", "duty", "id", "inlet", "outlet",
                                                  "plate", "powerRequested"},
          "loop station key order is pinned");
    check(stationJson.at("plate").contains("Tmax") && stationJson.at("plate").contains("grid"),
          "each station carries its canonical plate result");
    // Non-finite doubles serialize as null (the canonical writer rule the plate dump relies on
    // — the stored value is still a number; it is the DUMP that renders null).
    result.dPCommon = std::numeric_limits<double>::quiet_NaN();
    resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    check(resultJson.dump().find("\"dPCommon\":null") != std::string::npos,
          "a NaN loop scalar serializes as null");

    // E15/M1 (D-E15-11/13): the secondary block — absent ⇒ no key on either side (the pins
    // above hold), present ⇒ the spec's four sub-objects and the result's block in sorted order.
    check(!specJson.contains("secondary") && !resultJson.contains("secondary"),
          "loop dumps carry no `secondary` key when the spec/result have none");
    cryo::SecondaryLoopSpec sec;
    cryo::CoolantFluidSpec fluid;
    fluid.kind = cryo::CoolantFluidKind::Incomp;
    fluid.name = "MEG";
    fluid.massFraction = 0.3;
    sec.fluid = fluid;
    cryo::SecondaryLinesSpec lines;
    cryo::SecondaryLineSpec supply;
    supply.line.length = 6.0;
    supply.line.innerDiameter = 0.012;
    lines.supply = supply;
    sec.lines = lines;
    cryo::PumpSpec pump;
    pump.kind = cryo::PumpKind::FixedFlow;
    pump.volumeFlow = 3.3333e-4;
    sec.pump = pump;
    sec.sink.kind = cryo::SinkKind::Setpoint;
    sec.sink.supplyT = 263.15;
    spec.secondary = sec;
    specJson = cryostudio::canonicalPlateLoopSpecJson(spec);
    std::vector<std::string> secSpecKeys;
    for (auto it = specJson.at("secondary").begin(); it != specJson.at("secondary").end(); ++it) {
      secSpecKeys.push_back(it.key());
    }
    check(secSpecKeys == std::vector<std::string>{"fluid", "lines", "pump", "sink"},
          "loop spec dump: secondary{fluid, lines, pump, sink} present-IFF, sorted");
    check(specJson.at("secondary").at("fluid").at("name") == "MEG" &&
              specJson.at("secondary").at("lines").at("supply").at("length") == 6.0 &&
              !specJson.at("secondary").at("lines").contains("return") &&
              specJson.at("secondary").at("pump").at("kind") == "fixedFlow" &&
              specJson.at("secondary").at("sink").at("supplyT") == 263.15,
          "loop spec dump: the secondary values ride verbatim");
    spec.secondary->fluid.reset();
    spec.secondary->lines.reset();
    spec.secondary->pump.reset();
    specJson = cryostudio::canonicalPlateLoopSpecJson(spec);
    secSpecKeys.clear();
    for (auto it = specJson.at("secondary").begin(); it != specJson.at("secondary").end(); ++it) {
      secSpecKeys.push_back(it.key());
    }
    check(secSpecKeys == std::vector<std::string>{"sink"},
          "loop spec dump: only the sink is mandatory inside secondary");

    cryo::SecondaryLoopResult sr;
    sr.supply.pressure = 199000.0;
    sr.supply.enthalpy = 1.0e4;
    sr.supply.temperature = 263.3;
    sr.ret.temperature = 265.0;
    sr.chillerOut.temperature = 263.15;
    sr.mdot = 0.35;
    sr.sinkDuty = 230.0;
    sr.lineDrops.supply = 1000.0;
    sr.lineDrops.ret = 1100.0;
    sr.reynolds.supply = 1500.0;
    sr.laminar.supply = true;
    sr.pumpDischargeP = 2e5;
    sr.pumpDP = 3334.5;
    sr.inventory.lineVolume = 1.357e-3;
    sr.inventory.plateVolume = 2.0e-5;
    sr.inventory.totalMass = 1.45;
    sr.freezeT = 258.574;
    sr.freezeMarginK = 4.576;
    sr.closureIterations = 1;
    sr.closureConverged = true;
    sr.tableHash = "b9d9594223ad6f00";
    result.secondary = sr;
    resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    std::vector<std::string> secKeys;
    for (auto it = resultJson.at("secondary").begin(); it != resultJson.at("secondary").end();
         ++it) {
      secKeys.push_back(it.key());
    }
    check(secKeys == std::vector<std::string>{"chillerOut", "closureConverged", "closureIterations",
                                              "freezeMarginK", "freezeT", "inventory", "laminar",
                                              "lineDrops", "lineHeatGain", "lineMeanTemperature",
                                              "mdot", "pumpDP", "pumpDischargeP", "pumpHydraulicW",
                                              "pumpShaftW", "return", "reynolds", "sinkDuty",
                                              "supply", "tableHash"},
          "loop result dump: the secondary block's key set is pinned");
    check(resultJson.at("secondary").at("lineDrops").at("return") == 1100.0 &&
              resultJson.at("secondary").at("laminar").at("supply") == true &&
              resultJson.at("secondary").at("closureIterations").is_number_integer() &&
              resultJson.at("secondary").at("inventory").at("totalMass") == 1.45 &&
              resultJson.at("secondary").at("tableHash") == "b9d9594223ad6f00",
          "loop result dump: pairs use supply/return keys, ints stay ints, the hash rides");
    result.secondary->freezeT.reset();
    result.secondary->freezeMarginK.reset();
    resultJson = cryostudio::canonicalPlateLoopResultJson(result);
    check(!resultJson.at("secondary").contains("freezeT") &&
              !resultJson.at("secondary").contains("freezeMarginK"),
          "loop result dump: freezeT / freezeMarginK are present-IFF");
  }

  return failures == 0 ? 0 : 1;
}
