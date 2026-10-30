// CoolProp-free regression: a saved single-phase coolant must keep its authored identity when
// lowered for --check-input-vs-lower. The typed property source remains caller-owned.
#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "cryo/plate/design_lower.hpp"
#include "design_file.hpp"

namespace {
using Json = nlohmann::ordered_json;
int failures = 0;

void check(bool ok, const std::string& message) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", message.c_str());
    ++failures;
  }
}

void checkFluid(const Json& fluid, const char* expected, bool authored) {
  const Json port = {{"shape", "box"}, {"min", {0, 0, 0}}, {"max", {0.01, 0.01, 0.01}}};
  Json channels = {{"enabled", true}, {"phase", "singlePhase"}, {"source", "fromCycle"},
                   {"mdotManual", 0.02}, {"inletPressureManual", 250000},
                   {"inletTemperature", 290}, {"inlet", port}, {"outlet", port}};
  if (!fluid.is_null()) channels["fluid"] = fluid;
  Json doc = {{"version", 5}, {"app", "cryo-studio"}, {"nodes", Json::array()},
              {"edges", Json::array()},
              {"plate", {{"meshName", cryo::plate::kSampleMeshName}, {"channels", channels}}}};
  for (const char* source : {"fromCycle", "manual"}) {
    doc["plate"]["channels"]["source"] = source;
    cryo::DesignFile design;
    const auto opened = design.open(doc.dump());
    const std::string context = std::string(expected) + " / " + source;
    check(opened.ok, context + ": opens");
    if (!opened.ok) continue;
    check(design.channelsUI().fluid.has_value() == authored, context + ": fluid sanitization");
    const auto lowered = cryo::plate::lowerDesign(design);
    check(lowered.ok, context + ": lowers");
    check(!lowered.needsSatTable, context + ": no saturation table");
    check(lowered.input.channels.has_value(), context + ": channels present");
    if (!lowered.input.channels) continue;
    const auto& spec = *lowered.input.channels;
    check(spec.refrigerant == expected, context + ": authored coolant identity");
    check(spec.phase == cryo::ChannelPhase::SinglePhase && spec.inletTemperature == 290 &&
              spec.mdotTotal == 0.02 && spec.inletPressure == 250000 && spec.inletEnthalpy == 0,
          context + ": single-phase inputs preserved");
  }
}
}  // namespace

int main() {
  checkFluid(nullptr, "Water", false);
  checkFluid({{"kind", "coolprop"}, {"name", "Water"}}, "Water", true);
  checkFluid({{"kind", "coolprop"}, {"name", "Ethanol"}}, "Ethanol", true);
  checkFluid({{"kind", "incomp"}, {"name", "MEG"}, {"massFraction", 0.325}},
             "INCOMP::MEG-32.5%", true);
  checkFluid({{"kind", "library"}, {"name", "IPA"}}, "IPA", true);
  Json custom = {{"kind", "custom"}, {"T0", 290}, {"rho0", 900}, {"cp0", 2100},
                 {"k0", 0.2}, {"mu0", 0.002}};
  checkFluid(custom, "custom", true);
  custom["label"] = "Test coolant";
  checkFluid(custom, "Test coolant", true);
  checkFluid({{"kind", "unknown"}, {"name", "Ethanol"}}, "Water", false);
  checkFluid({{"kind", "custom"}, {"T0", 290}}, "Water", false);
  std::printf("design_lower_coolant: %s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
  return failures ? 1 : 0;
}
