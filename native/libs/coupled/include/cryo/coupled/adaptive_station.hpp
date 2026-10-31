#pragma once

#include "cryo/coupled/plate_loop.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cryo::coupled {
struct AdaptiveStationCacheStats {
  size_t preparations{0};
  size_t evaluations{0};
  std::vector<std::pair<std::string,std::string>> meshes; // authored station id, frozen mesh identity
};

// One serial loop-run evaluator. Captures authored adaptive station snapshots;
// preparation is lazy (normal loop validation still precedes every geometry job).
// Once prepared at the authored finest target, a physical model stays fixed for
// ALL branch-split / secondary closure / pump operating-point probes in this run.
// Full structural rebind checks, not fingerprint equality, authorize reuse.
// Identical immutable physical stations may share a preparation. Results retain
// resolution NotChecked; fixed mesh is not proof of an adaptive target/error bound.
// Uniform stations use the existing simulatePlate call unchanged. backend remains
// caller-owned; prepared Adaptive stations retain its shared execution handle.
PlateLoopStationEvaluator makeFixedMeshPlateStationEvaluator(
    const PlateLoopSpec&, conduction::ConductionBackend* backend = nullptr,
    const PlateLoopCancelFn& cancelled = {},
    std::shared_ptr<AdaptiveStationCacheStats> stats = {});
} // namespace cryo::coupled
