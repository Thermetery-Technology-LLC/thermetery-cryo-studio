// ============================================================================================
// submission_fingerprint.hpp — the export input hash (E17 1C.1).
//
// FNV-1a 64 (fnv1a64.hpp) over a submission envelope, computed when a run is ADMITTED (the
// WindowAsyncController ledger, user and startup-staged alike) or, headless, on the request the
// CLI already holds. The byte stream, in order:
//   1. mesh buffers as raw little-endian float32 bytes: input.mesh.positions, then every non-null
//      sourceBodyComponents[i]->positions in ascending i (a loop does this per station input in
//      branch then station order; a cycle has no buffers);
//   2. the compact sorted-key nlohmann::json dump of the envelope, each key only when present:
//      kind ("cycle" | "plate" | "plateLoop"), input (canonicalPlateInputJson(…, Omit)) or spec
//      (canonicalPlateLoopSpecJson(…, Omit) / to_json(SystemSpec)), coolantFluid,
//      coupledCycleSpec, commandedChargeKg, cycleSpec, and (E18 2E.8) solveFor ({label,
//      maxJunctionTemp} of a plate input) or stationSolveFor (one {station, solveFor} per loop
//      station whose input carries one, in branch then station order). The solve-for keys are
//      written only when set, so every submission without solve-for keeps its pre-2E.8 hash;
//      canonicalPlateInputJson leaves solveFor out because the dump is also --dump-plate-json and
//      the --check-input-vs-lower comparison, and a design file never carries it.
// Runtime choices (backend, threads) are not inputs. The result reads "fnv1a64:<16 hex>", the
// exact `input_hash` stamp value. Spec 2E calls the field overload over its plateRunInputs().
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "cryo/app/app_state.hpp"

namespace cryostudio {

/// The field overload: a plate submission given as its parts (2E's sweep and current-state hash).
std::string submissionFingerprint(const cryo::PlateSimInput& input,
                                  const std::optional<cryo::SystemSpec>& coupledCycleSpec,
                                  const std::optional<double>& commandedChargeKg,
                                  const std::optional<cryo::CoolantFluidSpec>& coolantFluid);

/// Forwards to the field overload (the token is not an input).
std::string submissionFingerprint(const cryo::app::PlateRunRequest& request);
std::string submissionFingerprint(const cryo::app::PlateLoopRunRequest& request);
std::string submissionFingerprint(const cryo::app::CycleRunRequest& request);

}  // namespace cryostudio
