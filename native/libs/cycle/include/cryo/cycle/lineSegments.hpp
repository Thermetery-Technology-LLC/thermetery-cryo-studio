// ============================================================================================
// cryo/cycle/lineSegments.hpp — 1:1 transliteration of src/engine/cycle/lineSegments.ts.
//
// Distributed-line march (M11.2): a fixed single forward pass over the legs of a segmented
// refrigerant line. A DISCRETIZATION of the lumped line-loss physics in lineLoss, not an
// iteration — no adaptive steps, no tolerance loops. The pass count equals segments.size(), so
// the residual surface stays smooth for the FD Jacobian in evalCycleCore.
//
// LOAD-BEARING IDENTITY (byte-reproducibility): segment 0 consumes the caller-provided inlet
// ρ/μ VERBATIM and feeds them into the SAME singlePhaseDP / twoPhaseDP call the lumped path in
// loopModel makes. Segments ≥ 1 re-evaluate properties at their local inlet state (P_i, h_i).
//
// TS→C++ mapping (documented for the F reviewer):
//   LineRole (string union)  -> enum class LineRole
//   heatGain? / pFloorFrac?  -> std::optional<double> (absent == TS undefined)
//   onFallback?: () => void  -> std::function<void()> (empty == absent)
//   PropsAPI (DI)            -> cryo::PropsAPI& (dependency injection, same as TS)
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <vector>

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // LineSegment, LineProfilePoint

namespace cryo::cycle {

/** Which physical line a march is stepping through; sets the property model and anchor. */
enum class LineRole { Suction, Discharge, Liquid, TwoPhase };

/**
 * Flow-inlet state handed to the march by the caller. For segment 0 the ρ/μ here are used
 * VERBATIM (see the module header identity construction); P and h seed the pressure/enthalpy walk.
 */
struct LineMarchInlet {
  double P{0};    ///< Inlet pressure, Pa.
  double h{0};    ///< Inlet specific enthalpy, J/kg.
  double rho{0};  ///< Inlet density, kg/m³ (used verbatim for segment 0).
  double mu{0};   ///< Inlet viscosity, Pa·s (used verbatim for segment 0).
};

/**
 * Per-role options. The fallback constants, pressure floor / march direction are role-specific;
 * the fallback callback lets the caller raise its own viscosityFallback flag without the march
 * emitting warnings.
 */
struct LineMarchOpts {
  /**
   * Total line heat gain to distribute by length share when the segments carry no per-segment
   * heatGain, W. Ignored when any segment has its own heatGain. Absent ⇒ 0. Suction role only.
   */
  std::optional<double> heatGain;
  /** Vapor viscosity fallback constant (VAPOR_MU_FALLBACK), Pa·s. */
  double vaporMuFallback{0};
  /** Liquid viscosity fallback constant (LIQUID_MU_FALLBACK), Pa·s. */
  double liquidMuFallback{0};
  /**
   * Suction-flange pressure floor as a fraction of the inlet Pe (SUCTION_P1_FLOOR). Suction role
   * only; the marched pressure never drops below pFloorFrac · inlet.P.
   */
  std::optional<double> pFloorFrac;
  /** Raised (once per failed lookup) when a viscosity fallback constant is used. Empty == absent. */
  std::function<void()> onFallback;
};

/** Per-segment drop and charge-mean inputs, array-index order. */
struct LineMarchSegment {
  double dP{0};
  double meanRho{0};
  double volume{0};
};

/** Result of a distributed-line march. */
struct LineMarchResult {
  /**
   * Total line pressure drop, Pa — the exact Σ of per-segment |ΔP_i| in array-index order,
   * always ≥ 0; the caller applies the role's direction to the flange pressure.
   */
  double dP{0};
  /** n+1 boundary states, s cumulative from the flow inlet. */
  std::vector<cryo::LineProfilePoint> boundaries;
  /** Per-segment drop and charge-mean inputs, array-index order. */
  std::vector<LineMarchSegment> perSegment;
};

/**
 * Single distributed-line march. Fixed forward pass over `segments`; see the module header for
 * the segment-0 identity construction and the per-role anchor semantics.
 */
LineMarchResult marchLine(cryo::PropsAPI& props, const std::string& fluid, LineRole role,
                          double mdot, const std::vector<cryo::LineSegment>& segments,
                          const LineMarchInlet& inlet, const LineMarchOpts& opts);

}  // namespace cryo::cycle
