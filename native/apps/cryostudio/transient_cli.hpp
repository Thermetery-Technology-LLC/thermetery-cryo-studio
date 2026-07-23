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

#include <vector>

#include "cli_options.hpp"
#include "cryo/app/plate_transient_config.hpp"
#include "cryo/plate/transient.hpp"

namespace cryostudio {

// Shared app→engine lowering across the cryo_plate boundary (see plate_transient_config.hpp) —
// ONE definition used by both the headless CLI and the windowed shell's transient controller so
// the two seams cannot drift (E9α integration hoist out of the CLI's anonymous namespace).
// lowerTransientSpec maps the persisted PlateTransientConfig 1:1 onto cryo::plate::TransientSpec
// (absent optional ⇒ engine default); lowerTransientProfiles maps the persisted label-keyed
// breakpoint rows onto Lane B's SourceProfile label bindings.
cryo::plate::TransientSpec lowerTransientSpec(const cryo::app::PlateTransientConfig& cfg);
std::vector<cryo::plate::SourceProfile> lowerTransientProfiles(
    const std::vector<cryo::app::PlateSourcePowerProfile>& src);

int runTransientCommand(const Options& opts);

// plate-e9-* golden family gate (cryostudio::transient_golden): march every case the ownership
// ledger delegates here and byte-gate the committed native-transient canonical dumps; the
// constant-profile case additionally tie-backs against its wasm-cpu steady fixture. See the
// banner in transient_cli.cpp. --gen-transient-goldens writes MISSING expected files only.
int runTransientGoldensCommand(const Options& opts);

}  // namespace cryostudio
