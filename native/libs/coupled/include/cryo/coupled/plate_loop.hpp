// ============================================================================================
// cryo/coupled/plate_loop.hpp — E13/P2 ENTRY POINT: loops of plates (D-E13-8 amended, D-E13-12..16).
//
// NATIVE-ONLY capability surface (the transient_pool.hpp precedent — no web twin exists or is
// planned). Never touches runCoupledPlate: coupled.cpp / coupled_internal.hpp stay textually
// unchanged (the 7 plate-coupled goldens are the byte proof). Pure function of (spec, tables,
// backend): no rand/chrono/threads of its own (coupled::determinism_guard globs this lane).
//
// Layering: coupled/ includes plate/ (simulatePlate) and the plain spec/result types in
// cryo/plate_loop.hpp (cryo_core); plate/ never learns about loops. The lane REWRITES the
// loop-derived coolant inlet into concrete PlateSimInput fields on a copy of each station (the
// carryJetSpec "coupled rewrites cycle-derived quantities into concrete plate inputs" rule) and
// calls simulatePlate per station. Property tables are the CALLER's (the simulatePlate
// table-argument contract): cryostudio::preparePlateLoopRun builds them once per loop.
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "cryo/conduction.hpp"  // ConductionBackend
#include "cryo/plate_loop.hpp"

namespace cryo::coupled {

using PlateLoopProgressFn = std::function<void(std::optional<double>, const std::string&)>;
/// Polled BEFORE every plate solve (a running simulatePlate is atomic). true ⇒ ok=false,
/// cancelled=true, error="cancelled"; stations already solved are returned.
using PlateLoopCancelFn = std::function<bool()>;
/// Station evaluator seam. Production = simulatePlate(input, tables.sat, backend, {}, tables.liquid).
using PlateLoopStationEvaluator =
    std::function<PlateSimResult(const PlateSimInput& stationInput, const PlateLoopTables& tables)>;

/// One deterministic evaluation of the loop: validate → march every branch (series stations,
/// carried coolant state) → secant-to-common-ΔP split across branches (plate_loop_split.hpp) →
/// aggregate. `backend` null ⇒ a fresh CPU-f64 engine per station solve. NEVER throws for a
/// property/table failure (LOOP_TABLE_MISSING / LOOP_SPEC_INVALID refusals, ok=false).
PlateLoopResult runPlateLoop(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                             cryo::conduction::ConductionBackend* backend = nullptr,
                             const PlateLoopProgressFn& onProgress = {},
                             const PlateLoopCancelFn& shouldCancel = {});

/// Test seam (the stage1_cancel synthetic-predicate precedent): the SAME orchestration with an
/// injected evaluator, so split/march bookkeeping is pinned analytically without a plate solve.
/// E15/M1: when `spec.secondary` is present BOTH entry points dispatch to the secondary driver
/// below (absent ⇒ the shipped orchestration, textually unchanged).
PlateLoopResult runPlateLoopWith(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                                 const PlateLoopStationEvaluator& evaluate,
                                 const PlateLoopProgressFn& onProgress = {},
                                 const PlateLoopCancelFn& shouldCancel = {});

// --------------------------------------------------------------------------------------------
// E15/M1 (D-E15-5/6/7/8/9): the SECONDARY coolant loop — pump → supply line → manifold (the
// shipped runPlateLoop as the evaluator) → return line → sink → pump. Single-phase only
// (SECONDARY_LOOP_SINGLE_PHASE_ONLY refuses two-phase); the `setpoint` sink (M1) and the
// `evaporatorUA` sink (M2, D-E15-7(b): `Q = (1 - e^{-UA/C}) C (T_ret - T_sat)` via the shipped
// hxHeatFlow, the table anchored at T_sat) with the fixed-flow pump (the fromCycle sink, the
// pump curve and pump heat are refused with LOOP_SPEC_INVALID until M3/M4). Pure function of
// (spec, tables, backend) like the loop it wraps; `tables.liquid` is the caller's ONE coolant
// table (its `freezeT` drives the freeze guard: COOLANT_FREEZE_MARGIN below 5 K,
// COOLANT_BELOW_FREEZE refuses). The closure (D-E15-9) is a fixed point in the return state;
// with the setpoint sink the supply state does not depend on it, so exactly ONE manifold
// evaluation is the fixed point (closureIterations == 1); the evaporatorUA sink iterates it
// (damped Picard + secant, cap 20, 1 µK exit; LOOP_CLOSURE_NOT_CONVERGED returns the best iterate,
// LOOP_SINK_INCAPABLE refuses a UA that cannot hold the authored load inside the table band).
// --------------------------------------------------------------------------------------------
PlateLoopResult runSecondaryLoop(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                                 cryo::conduction::ConductionBackend* backend = nullptr,
                                 const PlateLoopProgressFn& onProgress = {},
                                 const PlateLoopCancelFn& shouldCancel = {});

/// The injected-evaluator twin (the runPlateLoopWith seam carried through the wrapper).
PlateLoopResult runSecondaryLoopWith(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                                     const PlateLoopStationEvaluator& evaluate,
                                     const PlateLoopProgressFn& onProgress = {},
                                     const PlateLoopCancelFn& shouldCancel = {});

}  // namespace cryo::coupled
