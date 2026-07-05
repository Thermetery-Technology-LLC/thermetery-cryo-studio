// ============================================================================================
// cryo/cycle/report.hpp — 1:1 transliteration of src/engine/cycle/report.ts.
//
// Assembly of LoopResult / SystemResult from solved cycle states, including convergence
// bookkeeping and warning aggregation, the M11.3 distributed-line profile/charge decoration, and
// the terminal noEvalResult / errorResult constructors.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/cycle/loopModel.hpp"    // CycleCore
#include "cryo/cycle/solverUtils.hpp"  // SolveOutcome
#include "cryo/props.hpp"              // PropsAPI
#include "cryo/types.hpp"             // LoopResult, LoopSpec, SimWarning, SystemResult

namespace cryo::cycle {

struct LoopBuildOpts {
  bool isCascadeLow{false};
  bool isCaptube{false};
  bool shPinnedLow{false};
  bool shPinnedHigh{false};
};

cryo::LoopResult buildLoopResult(cryo::PropsAPI& props, const cryo::LoopSpec& spec,
                                 const CycleCore& core, const LoopBuildOpts& opts);

struct SystemBuildArgs {
  std::vector<cryo::LoopResult> loops;
  SolveOutcome outcome;
  std::optional<double> cascadeQ;
  std::vector<cryo::SimWarning> extraSystemWarnings;
};

cryo::SystemResult buildSystemResult(const SystemBuildArgs& args);

/** Result when no evaluable state was ever found inside the pressure bounds. */
cryo::SystemResult noEvalResult(const SolveOutcome& outcome);

/** Result for hard failures (bad spec, unknown fluid, internal props error). */
cryo::SystemResult errorResult(const std::string& message, const std::string& code);

}  // namespace cryo::cycle
