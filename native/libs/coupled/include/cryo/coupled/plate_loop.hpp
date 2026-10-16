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
PlateLoopResult runPlateLoopWith(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                                 const PlateLoopStationEvaluator& evaluate,
                                 const PlateLoopProgressFn& onProgress = {},
                                 const PlateLoopCancelFn& shouldCancel = {});

}  // namespace cryo::coupled
