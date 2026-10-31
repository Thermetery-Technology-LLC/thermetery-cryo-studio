#pragma once
#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/adaptive_pool.hpp"
#include "cryo/plate/transient.hpp"
#include "cryo/adaptive_transient.hpp"

namespace cryo::plate {
inline constexpr const char* E16_TRANSIENT_ENGINE_VERSION="adaptive-transient-0.1.0";
// Immutable fixed-mesh context; no adaptive field is encoded as a uniform-grid keyframe.
struct AdaptivePlateTransientRun {
  std::string runFingerprint;
  TransientInput input;
  TransientSpec spec;
  TransientSchedule schedule;
  AdaptivePlatePreparation preparation;
  std::optional<AdaptivePoolState> pool;
  conduction::adaptive::DiffusionTransientResult march;
};
// backend is borrowed only for this synchronous call. The prepared run retains
// its shared adaptive executor for later replay, independent of backend lifetime
// and any subsequent session preference change.
TransientResult runAdaptivePlateTransient(const TransientInput&, const TransientSpec&,
    const TransientStepCallback& = {}, const std::function<bool()>& cancelled = {},
    const std::optional<SatTable>& table = std::nullopt,
    conduction::ConductionBackend* backend = nullptr);
// Step 0 is the real steady seed. Later steps are exact backward-Euler re-solves on the
// retained mesh/schedule. The returned result carries .adaptive, never a fake grid/T vector.
PlateSimResult replayAdaptivePlateTransient(const TransientResult&, int64_t stepIndex,
    const std::function<bool()>& cancelled = {});
} // namespace cryo::plate
