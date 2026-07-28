// ============================================================================================
// cryo/cycle/loopModel.hpp — 1:1 transliteration of src/engine/cycle/loopModel.ts.
//
// Thermodynamic evaluation of one vapor-compression loop at given (Pe, Pc, superheat,
// subcooling). Pressures are the primary unknowns so glide refrigerants are handled correctly.
//
// v2: evalCycleCore optionally folds refrigerant-line losses into the state construction. Lines
// absent or zero-length take a fast path that is the v1 code verbatim (byte-identical
// determinism). See loopModel.ts for the fixed two-pass mdot↔ΔP update.
//
// TS→C++ mapping:
//   number             -> double (everywhere)
//   LoopLines? / evapDP=0 -> std::optional<cryo::LoopLines>, double evapDP defaulted 0
//   lineDrops?         -> std::optional<cryo::LineDrops> on CycleCore
//   PropsAPI (DI)      -> cryo::PropsAPI&
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // CompressorParams, LoopLines, LineDrops, StatePoint

namespace cryo::cycle {

/**
 * Suction-flange pressure floor as a fraction of Pe. pressureBounds() clamps Pe near the EOS
 * floor, and P1 = Pe − ΔP_suc could undercut it — flooring P1 keeps CoolProp from throwing
 * mid-Newton; SUCTION_DP_EXCESSIVE fires (at decoration) long before the floor is reached.
 * (Value mirrors cryo::SUCTION_P1_FLOOR in the contract header — loopModel.ts exports its own.)
 */
inline constexpr double SUCTION_P1_FLOOR = 0.6;

/**
 * Representative fallback viscosities for refrigerants whose EOS lacks transport data (some
 * blends), Pa·s. Used with a LINE_VISCOSITY_FALLBACK info warning — never NaN propagation.
 */
inline constexpr double VAPOR_MU_FALLBACK = 12e-6;
inline constexpr double LIQUID_MU_FALLBACK = 200e-6;

struct CycleCore {
  double Pe{0};
  double Pc{0};
  double superheat{0};
  double subcooling{0};
  double TdewE{0};
  double TbubbleE{0};
  double TdewC{0};
  double TbubbleC{0};
  /** Saturation mid-temperature at Pe (isothermal-refrigerant ε-NTU side). */
  double TsatE{0};
  /** Saturation mid-temperature at Pc. */
  double TsatC{0};
  double T1{0};
  double h1{0};
  double s1{0};
  double rho1{0};
  double h2s{0};
  double h2{0};
  double T3{0};
  double h3{0};
  double rho3{0};
  double h4{0};
  double pressureRatio{0};
  double etaVolEff{0};
  double mdot{0};
  /** Specific shaft work (h2s − h1)/etaIsentropic, J/kg. */
  double wShaft{0};
  /** m_dot·(h_evapOut − h4), W (suction heat gain is NOT capacity). */
  double Qevap{0};
  /** m_dot·(h2 − h3), W. */
  double Qcond{0};
  /** Shaft power m_dot·wShaft, W. */
  double Wcomp{0};
  /** Compressor suction-flange pressure max(Pe − ΔP_suc − evapDP, 0.6·Pe); = Pe without lines. */
  double P1{0};
  /** Compressor discharge-flange pressure Pc + ΔP_dis; = Pc without lines. */
  double P2{0};
  /** Evaporator-outlet enthalpy, upstream of the suction line; = h1 without lines. */
  double hEvapOut{0};
  /** Evaporator-outlet temperature TdewE + superheat; = T1 without lines. */
  double TevapOut{0};
  /** Heat picked up along the suction line, W (mdot·(h1 − hEvapOut)). 0 without lines. */
  double suctionHeatGain{0};
  /** SLHX duty q_hx, W; > 0 IFF the cap-tube lengthHX term is active. */
  double slhxQhx{0};
  /** E10γ: true when REVERSE SLHX transfer (qHx < 0) cooled the compressor-inlet state below
   *  the dew line (h1 < hdew(P1)) — the sensible-heat ε-NTU closure is then extrapolating and
   *  the real machine would see wet suction. Detection only, never a floor (a state-conditional
   *  clamp is the A1 derivative kink); surfaced as SUCTION_WET_VAPOR. */
  bool slhxWetSuction{false};
  /** Correlation-facing tube-inlet subcooling: ALWAYS the design (condenser) subcooling, by
   *  A2 — the empirical (1 + 0.1*dTsc) lever in capTubeMassFlow stays condenser-referenced
   *  even when the SLHX shifts the physical state 3 (which rho3/h3/h4 carry instead). */
  double subcoolEff{0};
  /** Per-line pressure drops, Pa. Present iff any line was active. */
  std::optional<cryo::LineDrops> lineDrops;
  /** True when a viscosity lookup failed and a representative fallback was used. */
  bool viscosityFallback{false};
};

/**
 * Evaluate one loop core. `lines` absent or all zero-length ⇒ v1 fast path (byte-identical).
 * `evapDP` rides the suction ΔP as an additive constant (E1 plate ΔP); absent/0 ⇒ prior behavior.
 * `slhxLengthHX` is the native-only cap-tube/suction-line HX length (D-E10-1..3;
 * ExpansionCapTube.lengthHX) — 0 (default) ⇒ inactive, byte-identical to the pre-E10 model;
 * > 0 forces the v2 path even when `lines`/`evapDP` are absent, because the SLHX add needs the
 * h1 ≠ hEvapOut split.
 */
CycleCore evalCycleCore(cryo::PropsAPI& props, const std::string& fluid,
                        const cryo::CompressorParams& comp, double Pe, double Pc, double superheat,
                        double subcooling, const std::optional<cryo::LoopLines>& lines = std::nullopt,
                        double evapDP = 0, double slhxLengthHX = 0);

// ---------------------------------------------------------------------------
// Cap-tube post-line conditions (PLAN-v2 §1.2)
// ---------------------------------------------------------------------------

struct CapTubeConditions {
  /** Liquid density at the tube inlet: D(P3', h3); rho3 without line drops. */
  double rho3{0};
  /** Tube inlet pressure P3' = Pc − ΔP_liq. */
  double Pin{0};
  /** Tube outlet pressure P4 = Pe + ΔP_2ph. */
  double Pout{0};
  /** Effective inlet subcooling max(0, Tbubble(P3') − T3), K. */
  double subcool{0};
};

CapTubeConditions capTubeConditions(cryo::PropsAPI& props, const std::string& fluid,
                                    const CycleCore& core);

// ---------------------------------------------------------------------------
// Pressure bounds & guess helpers
// ---------------------------------------------------------------------------

struct PressureBounds {
  double lo{0};
  double hi{0};
};

PressureBounds pressureBounds(cryo::PropsAPI& props, const std::string& fluid);

double pdewClamped(cryo::PropsAPI& props, const std::string& fluid, double T, double lo, double hi);

// ---------------------------------------------------------------------------
// State-point decoration (final result only)
// ---------------------------------------------------------------------------

struct DecoratedPoints {
  std::vector<cryo::StatePoint> points;
  /** Discharge temperature T(P2, h2), K (P2 = Pc without lines). */
  double T2{0};
};

DecoratedPoints buildStatePoints(cryo::PropsAPI& props, const std::string& fluid,
                                 const CycleCore& core, const std::string& condOutletLabel);

}  // namespace cryo::cycle
