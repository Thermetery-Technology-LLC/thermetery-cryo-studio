// ============================================================================================
// result_presentation.cpp — 1:1 port of src/ui/resultPresentation.ts.
// ============================================================================================
#include "cryo/app/result_presentation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace cryo::app {

std::vector<std::string> stageLabels(const SystemResult& result) {
  if (result.loops.size() == 2) return {"Low stage", "High stage"};
  std::vector<std::string> out;
  out.reserve(result.loops.size());
  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    out.push_back(result.loops.size() > 1 ? "Loop " + std::to_string(i + 1) : "Loop");
  }
  return out;
}

namespace {

bool sameWarning(const SimWarning& a, const SimWarning& b) {
  return a.code == b.code && a.severity == b.severity && a.message == b.message;
}

}  // namespace

std::vector<TaggedWarning> collectDisplayWarnings(const SystemResult& result) {
  std::vector<SimWarning> pendingAggregates;
  for (const LoopResult& loop : result.loops) {
    for (const SimWarning& warning : loop.warnings) {
      SimWarning aggregate = warning;
      aggregate.message = "Loop '" + loop.loopId + "': " + warning.message;
      pendingAggregates.push_back(std::move(aggregate));
    }
  }

  std::vector<TaggedWarning> tagged;
  for (const SimWarning& warning : result.warnings) {
    const auto aggregate = std::find_if(
        pendingAggregates.begin(), pendingAggregates.end(),
        [&](const SimWarning& candidate) { return sameWarning(candidate, warning); });
    if (aggregate != pendingAggregates.end()) {
      pendingAggregates.erase(aggregate);
    } else {
      tagged.push_back(TaggedWarning{warning, "System"});
    }
  }

  const std::vector<std::string> labels = stageLabels(result);
  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    const LoopResult& loop = result.loops[i];
    const std::string label = i < labels.size() ? labels[i] : loop.loopId;
    for (const SimWarning& warning : loop.warnings) {
      tagged.push_back(TaggedWarning{warning, label + " (" + loop.refrigerant + ")"});
    }
  }
  return tagged;
}

ResultTone dischargeTone(const LoopResult& loop) {
  ResultTone tone = ResultTone::Default;
  for (const SimWarning& warning : loop.warnings) {
    if (warning.code != "HIGH_DISCHARGE_TEMP") continue;
    if (warning.severity == WarningSeverity::Critical) return ResultTone::Critical;
    if (warning.severity == WarningSeverity::Warning) tone = ResultTone::Warning;
  }
  return tone;
}

double totalCompressorPower(const SystemResult& result) {
  double total = 0;
  for (const LoopResult& loop : result.loops) {
    if (!std::isfinite(loop.Wcomp)) return std::numeric_limits<double>::quiet_NaN();
    total += loop.Wcomp;
    if (!std::isfinite(total)) return std::numeric_limits<double>::quiet_NaN();
  }
  return total;
}

ResultTone closureTone(double closurePct) {
  if (!std::isfinite(closurePct)) return ResultTone::Muted;
  const double pctAbs = std::abs(closurePct);
  if (pctAbs <= 0.5) return ResultTone::Ok;
  if (pctAbs <= 2) return ResultTone::Warning;
  return ResultTone::Critical;
}

}  // namespace cryo::app
