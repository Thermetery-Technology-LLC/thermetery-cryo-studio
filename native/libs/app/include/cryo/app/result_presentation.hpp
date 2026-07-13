// ============================================================================================
// cryo/app/result_presentation.hpp — pure SystemResult presentation selectors.
//
// 1:1 mirror of src/ui/resultPresentation.ts. Returns semantic roles only: ImGui/CSS mapping
// remains in each renderer. This module owns no solver thresholds or physics arithmetic.
// ============================================================================================
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "cryo/types.hpp"

namespace cryo::app {

enum class ResultTone : uint8_t { Default, Muted, Ok, Warning, Critical };

struct TaggedWarning {
  SimWarning warning;
  std::string source;
};

std::vector<std::string> stageLabels(const SystemResult& result);

/// Logical warnings exactly once: true system warnings first, then source-tagged loop originals.
std::vector<TaggedWarning> collectDisplayWarnings(const SystemResult& result);

/// Uses HIGH_DISCHARGE_TEMP warning severity; never repeats the engine's temperature limits.
ResultTone dischargeTone(const LoopResult& loop);

/// Sum shaft power; NaN if any term or the running total is non-finite.
double totalCompressorPower(const SystemResult& result);

/// Results diagnostic display bands: <=0.5% ok, <=2% warning, otherwise critical.
ResultTone closureTone(double closurePct);

}  // namespace cryo::app
