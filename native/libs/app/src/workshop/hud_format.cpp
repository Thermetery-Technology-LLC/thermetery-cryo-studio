// ============================================================================================
// workshop/hud_format.cpp — 1:1 port of src/ui/workshop/hud/hudFormat.ts (49 lines), U1a.
// Display strings are ctest-pinned (hud_format_test.cpp transliterates hudFormat.test.ts).
//
// GATE ADJUDICATION (U1a stuck-report, resolved [F] at the Wave-2 merge): the web
// chargeTotalLabel uses raw Number.prototype.toFixed (`${kg.toFixed(2)} kg` /
// `${(kg*1000).toFixed(0)} g`) — trailing zeros kept, no grouping ("2.10 kg") — and the
// contract header's original "MUST go through units.hpp fmt" pin was WRONG versus the web
// source (fmt strips trailing zeros). Web parity wins: snprintf %.2f/%.0f below. ECMA
// toFixed rounds the exact binary value half-UP where printf rounds half-EVEN; the tie is
// unreachable for physical charge values (recorded, same class as the accepted libm notes).
// ============================================================================================
#include "cryo/app/workshop/hud_format.hpp"

#include <cmath>
#include <cstdio>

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

// hudFormat.ts:45-49 — total charge KPI chip. JS toFixed semantics (see the file-header
// adjudication note): trailing zeros kept, never grouped.
std::optional<std::string> chargeTotalLabel(std::optional<double> totalKg) {
  if (!totalKg.has_value() || !std::isfinite(*totalKg)) return std::nullopt;
  const double kg = *totalKg;
  char buf[64];
  if (kg >= 1) {
    std::snprintf(buf, sizeof(buf), "%.2f kg", kg);
  } else {
    std::snprintf(buf, sizeof(buf), "%.0f g", kg * 1000);
  }
  return std::string(buf);
}

}  // namespace cryo::app::workshop
