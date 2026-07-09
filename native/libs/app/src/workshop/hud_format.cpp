// ============================================================================================
// workshop/hud_format.cpp — 1:1 port of src/ui/workshop/hud/hudFormat.ts (49 lines), U1a.
// Display strings are ctest-pinned (hud_format_test.cpp transliterates hudFormat.test.ts).
//
// STUCK-REPORT NOTE (recorded in the lane report): the web chargeTotalLabel uses raw
// Number.prototype.toFixed (`${kg.toFixed(2)} kg` / `${(kg*1000).toFixed(0)} g`), which keeps
// trailing zeros and never groups ("2.10 kg"); the [F] contract header pins the units.hpp
// Intl-parity fmt() instead ("MUST go through the units.hpp Intl-parity fmt"), which strips
// trailing fraction zeros and groups thousands ("2.1 kg"). Every case the web test pins
// (2.156 → "2.16 kg", 0.45 → "450 g") agrees under both; the divergence is only observable
// for values with trailing zeros at the rounding digit. The contract's explicit MUST wins
// here (conservative pin); flagged for the [F] owner at the gate.
// ============================================================================================
#include "cryo/app/workshop/hud_format.hpp"

#include <cmath>

#include "cryo/app/units.hpp"

namespace cryo::app::workshop {

// hudFormat.ts:10-13 — same convention as ResultsView.stageLabels: cascade loops get named
// stages.
std::vector<std::string> stageLabels(const SystemResult& result) {
  if (result.loops.size() == 2) return {"Low stage", "High stage"};
  std::vector<std::string> out;
  out.reserve(result.loops.size());
  for (std::size_t i = 0; i < result.loops.size(); i++) {
    out.push_back(result.loops.size() > 1 ? "Loop " + std::to_string(i + 1) : "Loop");
  }
  return out;
}

// hudFormat.ts:24-29 — role order + labels verbatim.
namespace {
struct LineDropOrderEntry {
  LineDropKey key;
  const char* label;
};
constexpr LineDropOrderEntry kLineDropOrder[] = {
    {LineDropKey::Suction, "Suction ΔP"},
    {LineDropKey::Discharge, "Discharge ΔP"},
    {LineDropKey::Liquid, "Liquid ΔP"},
    {LineDropKey::TwoPhase, "2-phase ΔP"},
};

double dropFor(const LineDrops& d, LineDropKey key) {
  switch (key) {
    case LineDropKey::Suction: return d.suction;
    case LineDropKey::Discharge: return d.discharge;
    case LineDropKey::Liquid: return d.liquid;
    case LineDropKey::TwoPhase: return d.twoPhase;
  }
  return d.suction;
}
}  // namespace

// hudFormat.ts:32-42 — only lines with a nonzero (finite) drop get a chip.
std::vector<LineDropChip> lineDropChips(const std::optional<LineDrops>& lineDrops) {
  if (!lineDrops.has_value()) return {};
  std::vector<LineDropChip> chips;
  for (const auto& entry : kLineDropOrder) {
    const double pa = dropFor(*lineDrops, entry.key);
    if (std::isfinite(pa) && pa > 0) {
      chips.push_back({entry.key, entry.label, fmtDeltaP(pa)});
    }
  }
  return chips;
}

// hudFormat.ts:45-49 — total charge KPI chip. See the file-header stuck-report note on
// toFixed vs fmt (contract pins fmt).
std::optional<std::string> chargeTotalLabel(std::optional<double> totalKg) {
  if (!totalKg.has_value() || !std::isfinite(*totalKg)) return std::nullopt;
  const double kg = *totalKg;
  return kg >= 1 ? fmt(kg, 2) + " kg" : fmt(kg * 1000, 0) + " g";
}

}  // namespace cryo::app::workshop
