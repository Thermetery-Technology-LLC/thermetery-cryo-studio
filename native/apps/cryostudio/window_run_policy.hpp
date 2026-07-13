// ============================================================================================
// window_run_policy.hpp — UI intent retained across asynchronous native cycle solves.
//
// Navigation is invocation policy, not solver output. The top-bar Run navigates to Results;
// the Workshop HUD Run stays in Workshop. Keep that decision beside the generation token so a
// tab switch while the worker is running cannot change the completion behavior.
// ============================================================================================
#pragma once

#include <optional>

#include "cryo/app/engine_coordinator.hpp"

namespace cryostudio {

class CycleCompletionPolicy {
 public:
  void started(const cryo::app::EngineJobToken& token, bool stay) {
    pending_ = Pending{token, stay};
  }

  /// Consume the navigation intent owned by `token`. A stale/unrelated completion must not
  /// discard the current generation's intent.
  std::optional<bool> consume(const cryo::app::EngineJobToken& token) {
    if (!pending_.has_value() || pending_->token != token) return std::nullopt;
    const bool stay = pending_->stay;
    pending_.reset();
    return stay;
  }

 private:
  struct Pending {
    cryo::app::EngineJobToken token;
    bool stay{false};
  };

  std::optional<Pending> pending_;
};

}  // namespace cryostudio
