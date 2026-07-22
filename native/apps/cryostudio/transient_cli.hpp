// ============================================================================================
// transient_cli.hpp — E9/α headless transient-march gate (D-E9-13 CLI row).
//
// --run-transient marches the opened design's transient config (plate.transient + per-source
// powerProfile), or a --transient-duration/--transient-dtmax flag spec when the design has none.
// --dump-transient-json writes a CANONICAL dump (scalar series + probe cells + per-frame field
// hashes; canonical JSON discipline — absent ⇔ nullopt, NaN → null). A byte-replay gate re-marches
// at a second thread count and REQUIRES byte-identical dumps (D-N5). When --plate-backend gpu is
// requested and a shaderFloat64 device exists, a CPU-vs-GPU tolerance comparison runs (NATIVE_GATES
// precedent); no device ⇒ SKIP (exit 125), never a spurious fail.
// ============================================================================================
#pragma once

#include "cli_options.hpp"

namespace cryostudio {

int runTransientCommand(const Options& opts);

}  // namespace cryostudio
