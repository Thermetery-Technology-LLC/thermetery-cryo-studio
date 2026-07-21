// ============================================================================================
// cryo/coupled/coupled.hpp — coupled solve-for-power (v0.5, D-V5-1). 1:1 transliteration of
// src/engine/coupled/index.ts (runCoupledPlateSim). The plate-local solve-for bisects the
// designated source's power against a FIXED pool; this module re-solves the CYCLE at each
// candidate load, so the reported allowable is the LOOP-limited one (bindingConstraint may be
// 'loop'), for a From-cycle flooded pool.
//
// Deps: cryo_cycle (solveSystem) + cryo_plate (simulatePlate + the single-sourced solve-for
// feasibility helpers, cryo/plate/solve_for.hpp) + cryo_props (buildSatTable). CoolProp lane — the
// caller passes a live PropsAPI (the per-candidate cycle solve + EOS SatTable both need it).
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "cryo/conduction.hpp"  // ConductionBackend
#include "cryo/props.hpp"       // PropsAPI
#include "cryo/types.hpp"       // PlateSimInput, PlateSimResult, SystemSpec

namespace cryo::coupled {

/// Arguments for the coupled solve-for-power run (D-V5-1). Mirror of the web CoupledPlateArgs.
struct CoupledPlateArgs {
  cryo::PlateSimInput input;          ///< floodedPool + solveFor + load; `flooded` is a per-candidate seed.
  cryo::SystemSpec cycleSpec;         ///< loops[COLD_LOOP_INDEX].evaporator overridden per candidate.
  std::optional<double> commandedChargeKg;  ///< compressor refrigerantCharge/1000 (per-candidate chargeInverse).
};

using ProgressFn = std::function<void(std::optional<double>, const std::string&)>;

/// Returns the forward E4 solve AT the loop-limited allowable power, with a post-assigned
/// solveForResult (bindingConstraint may be 'loop', + the loop readout block). Probe solves run with
/// NO progress; only the final forward solve reports it. `backend` null ⇒ CPU-f64 conduction.
cryo::PlateSimResult runCoupledPlate(const CoupledPlateArgs& args, cryo::PropsAPI& props,
                                     cryo::conduction::ConductionBackend* backend = nullptr,
                                     const ProgressFn& onProgress = {});

}  // namespace cryo::coupled
