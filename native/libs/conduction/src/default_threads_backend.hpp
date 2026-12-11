#pragma once
// The wrapper makeConductionBackend puts around a GPU backend when a default CPU width is
// configured: it forwards every ConductionBackend call (solve with the default width, the
// disclosure, and the E19 memory calls setHostHeadroom/retainedHostBytes/releaseRetained).
// Declared here so a test can wrap a spy backend and see each call arrive.
#include <memory>

#include "cryo/conduction.hpp"

namespace cryo::conduction {

std::unique_ptr<ConductionBackend> wrapWithDefaultThreads(std::unique_ptr<ConductionBackend> backend,
                                                          int threads);

}  // namespace cryo::conduction
