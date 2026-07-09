// ============================================================================================
// hud_format_test.cpp — case-for-case transliteration of src/ui/workshop/hud/hudFormat.test.ts
// (78 lines), U1a test contract. Display strings are byte-pinned against the web output.
// ============================================================================================
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/workshop/hud_format.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using namespace cryo;
using namespace cryo::app::workshop;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// hudFormat.test.ts makeResult(loopCount) — only the fields the formatter reads matter, but
// the fixture values are carried verbatim.
SystemResult makeResult(int loopCount) {
  SystemResult result;
  result.ok = true;
  for (int i = 0; i < loopCount; i++) {
    LoopResult loop;
    loop.loopId = "c-" + std::to_string(i);
    loop.refrigerant = "R290";
    loop.Pe = 5e5;
    loop.Pc = 12e5;
    loop.Te = 250;
    loop.Tc = 310;
    loop.massFlow = 0.02;
    loop.Qevap = 1000;
    loop.Qcond = 1300;
    loop.Wcomp = 300;
    loop.COP = 3.3;
    loop.pressureRatio = 2.4;
    loop.dischargeT = 350;
    loop.suctionSuperheat = 5;
    loop.subcooling = 2;
    result.loops.push_back(loop);
  }
  result.netCapacity = 1000;
  result.systemCOP = 3.3;
  result.iterations = 10;
  result.residual = 1e-8;
  return result;
}

}  // namespace

int main() {
  // stageLabels: labels a single loop plainly.
  {
    const auto labels = stageLabels(makeResult(1));
    check(labels == std::vector<std::string>{"Loop"}, "single loop labelled 'Loop'");
  }

  // stageLabels: labels a cascade as Low/High stage.
  {
    const auto labels = stageLabels(makeResult(2));
    check(labels == std::vector<std::string>{"Low stage", "High stage"},
          "cascade labelled Low/High stage");
  }

  // lineDropChips: returns no chips when lineDrops is absent (v1 designs).
  check(lineDropChips(std::nullopt).empty(), "absent lineDrops yields no chips");

  // lineDropChips: omits zero-valued segments and formats Pa as kPa.
  {
    LineDrops drops;
    drops.suction = 12340;
    drops.discharge = 0;
    drops.liquid = 5000;
    drops.twoPhase = 0;
    const auto chips = lineDropChips(drops);
    check(chips.size() == 2, "two nonzero segments yield two chips");
    check(chips.size() == 2 && chips[0].key == LineDropKey::Suction &&
              chips[1].key == LineDropKey::Liquid,
          "zero-valued segments omitted");
    check(chips.size() == 2 && chips[0].value == "12.3 kPa", "suction formatted as kPa",
          chips.empty() ? "" : chips[0].value);
    check(chips.size() == 2 && chips[1].value == "5 kPa", "liquid formatted as kPa",
          chips.size() < 2 ? "" : chips[1].value);
  }

  // lineDropChips: preserves segment order suction/discharge/liquid/twoPhase.
  {
    LineDrops drops;
    drops.suction = 1;
    drops.discharge = 2;
    drops.liquid = 3;
    drops.twoPhase = 4;
    const auto chips = lineDropChips(drops);
    check(chips.size() == 4 && chips[0].key == LineDropKey::Suction &&
              chips[1].key == LineDropKey::Discharge && chips[2].key == LineDropKey::Liquid &&
              chips[3].key == LineDropKey::TwoPhase,
          "segment order preserved");
    // Labels byte-pinned (hudFormat.ts LINE_DROP_ORDER).
    check(chips.size() == 4 && chips[0].label == "Suction ΔP" &&
              chips[1].label == "Discharge ΔP" && chips[2].label == "Liquid ΔP" &&
              chips[3].label == "2-phase ΔP",
          "chip labels verbatim");
  }

  // chargeTotalLabel: returns undefined when no charge data present.
  check(!chargeTotalLabel(std::nullopt).has_value(), "absent charge yields no label");

  // chargeTotalLabel: formats sub-kilogram charge in grams.
  {
    const auto label = chargeTotalLabel(0.45);
    check(label.has_value() && *label == "450 g", "sub-kg charge in grams",
          label.value_or("(none)"));
  }

  // chargeTotalLabel: formats kilogram-scale charge in kg.
  {
    const auto label = chargeTotalLabel(2.156);
    check(label.has_value() && *label == "2.16 kg", "kg-scale charge in kg",
          label.value_or("(none)"));
  }

  // chargeTotalLabel: JS toFixed keeps trailing zeros ("2.10 kg", NOT "2.1 kg") — the gate
  // adjudication pin (web `${kg.toFixed(2)} kg`; see hud_format.cpp header).
  {
    const auto label = chargeTotalLabel(2.1);
    check(label.has_value() && *label == "2.10 kg", "toFixed trailing zero kept",
          label.value_or("(none)"));
  }

  return exitCode();
}
