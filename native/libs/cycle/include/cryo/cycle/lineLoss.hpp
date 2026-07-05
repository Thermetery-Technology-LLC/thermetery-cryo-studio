// ============================================================================================
// cryo/cycle/lineLoss.hpp — 1:1 transliteration of src/engine/cycle/lineLoss.ts.
//
// Pure line-loss correlations for refrigerant runs — NO CoolProp imports.
//
// All SI: mdot kg/s, length/diameter m, density kg/m³, viscosity Pa·s, ΔP Pa.
//
// The free functions (churchillF, singlePhaseDP, twoPhaseDP, ziviMeanDensity, …) are exported
// here for the E1 march port (request R3, native sibling libs/conduction/…): the signatures are
// deliberately free-standing (plain scalars + LineSpec), never coupled to a cycle-solver object.
// ============================================================================================
#pragma once

#include "cryo/types.hpp"  // LineSpec

namespace cryo::cycle {

/** Absolute wall roughness of drawn copper tube, m (default single-phase ε). */
inline constexpr double DRAWN_COPPER_ROUGHNESS = 1.5e-6;

/**
 * Churchill (1977) Darcy friction factor. Reduces to 64/Re in the laminar
 * limit and tracks the Colebrook curve in the turbulent regime through a
 * single continuous, differentiable expression.
 *
 * @param Re       Reynolds number (must be > 0).
 * @param relRough relative roughness ε/D (dimensionless, ≥ 0).
 */
double churchillF(double Re, double relRough);

/**
 * Single-phase Darcy–Weisbach pressure drop across a line, Pa.
 *
 *   Re = 4·mdot / (π·μ·D)
 *   ΔP = f · (L_eq/D) · (ρ·v²/2),  v = mdot / (ρ·A),  A = π·D²/4
 *
 * Zero length with no bends ⇒ 0. Roughness fixed at drawn-copper ε.
 */
double singlePhaseDP(double mdot, const cryo::LineSpec& line, double rho, double mu);

/**
 * Two-phase homogeneous-model pressure drop across a line, Pa.
 *
 * Mixture density is the void-weighted (homogeneous) harmonic blend in quality;
 * viscosity uses the McAdams (1942) weighting 1/μ_h = x/μg + (1−x)/μf. Darcy /
 * Churchill is then applied to the mixture. ±30% accuracy class.
 */
double twoPhaseDP(double mdot, const cryo::LineSpec& line, double rhoF, double rhoG, double muF,
                  double muG, double x);

/**
 * Zivi (1964) void fraction:
 *   α = [1 + ((1−x)/x)·(ρg/ρf)^(2/3)]⁻¹
 *
 * Slip-ratio S = (ρf/ρg)^(1/3) minimizing kinetic-energy flux. Returns 0 at
 * x = 0 (all liquid) and 1 at x = 1 (all vapor).
 */
double ziviVoidFraction(double x, double rhoG, double rhoF);

/**
 * Mean two-phase density using the Zivi void fraction, kg/m³:
 *   ρ̄ = α·ρg + (1−α)·ρf
 *
 * Monotonically decreasing in x from ρf (x=0) to ρg (x=1).
 */
double ziviMeanDensity(double x, double rhoG, double rhoF);

}  // namespace cryo::cycle
