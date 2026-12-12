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
#include "cryo/coupled/cycle_sink.hpp"  // E15/M3: CycleSinkEvaluator (the fromCycle sink seam)
#include "cryo/plate_loop.hpp"
#include "cryo/props.hpp"  // PropsAPI (the fromCycle production door)

namespace cryo::coupled {

using PlateLoopProgressFn = std::function<void(std::optional<double>, const std::string&)>;
/// Polled BEFORE every plate solve (a running simulatePlate is atomic). true ⇒ ok=false,
/// cancelled=true, error="cancelled"; stations already solved are returned.
/// A cryo::conduction::SolveCancelled thrown by onProgress or by the backend's solve monitor is
/// not caught: it propagates out of runPlateLoop / runSecondaryLoop and nothing is returned.
using PlateLoopCancelFn = std::function<bool()>;
/// Station evaluator seam. Production = simulatePlate(input, tables.sat, backend, {}, tables.liquid).
using PlateLoopStationEvaluator =
    std::function<PlateSimResult(const PlateSimInput& stationInput, const PlateLoopTables& tables)>;

/// Check all station methods before touching property tables, closure or injected evaluators.
std::optional<PlateLoopResult> plateLoopDiscretizationRefusal(const PlateLoopSpec& spec);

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
// hxHeatFlow, the table anchored at T_sat) and the `fromCycle` sink (M3, below) with the
// fixed-flow pump or (M4, D-E15-8) a pump CURVE: a fixed-40 bisection on ln ṁ, each probe a full
// closure (plateSolves = Σ over the 40), PUMP_CURVE_NO_INTERSECTION when no sign change falls in
// the bracket, `heatToFluid` (curve only) adding the shaft power at the pump; every loop state
// below 0 Pa absolute refuses with LOOP_PRESSURE_BELOW_FLOOR. Pure function of
// (spec, tables, backend) like the loop it wraps; `tables.liquid` is the caller's ONE coolant
// table (its `freezeT` drives the freeze guard: COOLANT_FREEZE_MARGIN below 5 K,
// COOLANT_BELOW_FREEZE refuses). The closure (D-E15-9) is a fixed point in the return state;
// with the setpoint sink the supply state does not depend on it, so exactly ONE manifold
// evaluation is the fixed point (closureIterations == 1); the evaporatorUA sink iterates it
// (damped Picard + secant, cap 20, 1 µK exit; LOOP_CLOSURE_NOT_CONVERGED returns the best iterate,
// LOOP_SINK_INCAPABLE refuses a UA that cannot hold the authored load inside the table band).
// E15/M3 (D-E15-7(c)/10): the `fromCycle` sink runs the SAME closure with the sink law replaced
// by a cycle re-solve per iterate — `cycleSink(T_ret, C)` (cycle_sink.hpp) returns the cold
// loop's realized Te / Qevap and the chiller outlet is `h_ret − Q_evap/ṁ`. The evaluator is the
// caller's (the production door below builds it from a compiled SystemSpec + PropsAPI; the lane
// test injects an analytic cycle). A fromCycle spec reaching a door WITHOUT an evaluator is
// refused (LOOP_SPEC_INVALID); a spec whose cold loop is a DX cold plate is refused with
// SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR before any solve.
// --------------------------------------------------------------------------------------------
PlateLoopResult runSecondaryLoop(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                                 cryo::conduction::ConductionBackend* backend = nullptr,
                                 const PlateLoopProgressFn& onProgress = {},
                                 const PlateLoopCancelFn& shouldCancel = {});

/// E15/M3 production door for the `fromCycle` sink: `cycleSpec` is the compiled Builder graph
/// (ambient attached, exactly beginRunCycle's spec) whose cold loop must be a THERMAL evaporator;
/// `props` is the caller's live backend (wrapped per run in the coupled module's memo).
PlateLoopResult runSecondaryLoop(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                                 const cryo::SystemSpec& cycleSpec, cryo::PropsAPI& props,
                                 cryo::conduction::ConductionBackend* backend = nullptr,
                                 const PlateLoopProgressFn& onProgress = {},
                                 const PlateLoopCancelFn& shouldCancel = {});

/// The injected-evaluator twin (the runPlateLoopWith seam carried through the wrapper).
/// `cycleSink` (E15/M3) is consulted ONLY by a fromCycle sink; the setpoint and evaporatorUA
/// paths never call it, so every pre-M3 caller is textually and behaviorally unchanged.
PlateLoopResult runSecondaryLoopWith(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                                     const PlateLoopStationEvaluator& evaluate,
                                     const PlateLoopProgressFn& onProgress = {},
                                     const PlateLoopCancelFn& shouldCancel = {},
                                     const CycleSinkEvaluator& cycleSink = {});

}  // namespace cryo::coupled
