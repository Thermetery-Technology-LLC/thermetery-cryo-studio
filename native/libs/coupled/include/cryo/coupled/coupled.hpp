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
  cryo::PlateSimInput input;          ///< Flooded pool, or a scalar HTC power search on a DX cold plate.
  cryo::SystemSpec cycleSpec;         ///< loops[COLD_LOOP_INDEX].evaporator overridden per candidate.
  std::optional<double> commandedChargeKg;  ///< compressor refrigerantCharge/1000 (per-candidate chargeInverse).
};

using ProgressFn = std::function<void(std::optional<double>, const std::string&)>;

/// Returns the forward E4 solve AT the loop-limited allowable power, with a post-assigned
/// solveForResult (bindingConstraint may be 'loop', + the loop readout block). Probe solves run with
/// NO progress; only the final forward solve reports it. `backend` null ⇒ CPU-f64 conduction.
///
/// `auxProps` (v0.7.2, Lane C — OPTIONAL, default null) is a SECOND, caller-owned property backend
/// used to run the stage-1 TURNDOWN-FLOOR search concurrently with the stage-1 CAPACITY search. It
/// exists because a PropsAPI is thread-confined by contract (the CoolProp backend's trivial / pmin /
/// dome / AbstractState-handle caches are unsynchronized, and this module's own run-scoped
/// makeCachedProps memo is too), so the only way to give the second search a thread is to give it a
/// property path of its own — which this module cannot construct, because props ownership belongs to
/// the caller ("the worker owns props").
///
/// Contract for the caller:
///   * `auxProps` must be a DISTINCT backend instance from `props` (never the same object, never a
///     wrapper over it), and must not be touched by anyone else for the duration of the call.
///   * Both backends must outlive the call. `runCoupledPlate` wraps each in its own memo and drops
///     both wrappers before returning; the backends themselves are untouched afterwards.
///   * null (the default) ⇒ FULLY SEQUENTIAL: the two stage-1 searches run one after the other on
///     `props`, in the pre-Lane-C order, on the pre-Lane-C single property path. Every existing
///     caller (all tests, the headless CLI) takes that path unchanged.
///
/// Cancellation is polled between stages and before/after each atomic cycle solve/table build,
/// and throughout adaptive preparation/pool/HMM work. With auxProps the predicate must be
/// thread-safe: both stage-1 searches poll it. A cancellation returns E16_CANCELLED without
/// publishing a candidate mesh/field. An in-progress cycle Newton solve remains atomic. A
/// cryo::conduction::SolveCancelled thrown by onProgress or by the backend's solve monitor is not
/// converted: it propagates out of runCoupledPlate (neither reaches the stage-1 thread).
///
/// Results are IDENTICAL either way: both searches are pure boolean searches over
/// cycleFeasible(solveSystem(withImposedLoad(spec, Q), props)), which is a deterministic function of
/// (spec, Q) alone — the property backends are memo/handle caches whose contents never enter a
/// result (the in-process guess-state pollution case is already gated by coupled::coupled (c), and
/// coupled::coupled_parallel gates parallel-vs-sequential directly). ONLY the turndown search moves;
/// the capacity search, stage 2, and every decoration solve stay on `props`.
cryo::PlateSimResult runCoupledPlate(const CoupledPlateArgs& args, cryo::PropsAPI& props,
                                     cryo::conduction::ConductionBackend* backend = nullptr,
                                     const ProgressFn& onProgress = {},
                                     cryo::PropsAPI* auxProps = nullptr,
                                     const std::function<bool()>& cancelled = {});

}  // namespace cryo::coupled
