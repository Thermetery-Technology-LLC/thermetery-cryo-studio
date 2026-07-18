// ============================================================================================
// cryo/plate/channels/supercritical/jackson.hpp — the Jackson (2002) supercritical
// property-ratio Nusselt closure (1:1 port of src/engine/plate/channels/supercritical/jackson.ts
// — E7ζ, D-E7-27, EXPERIMENTAL).
//
//   Nu_b = 0.0183 · Re_b^0.82 · Pr̄_b^0.5 · (ρ_w/ρ_b)^0.3 · (c̄p/cp_b)^n
//   c̄p  = (h_w − h_b)/(T_w − T_b)      (exact with the enthalpy-state march)
//   Pr̄_b = c̄p·μ_b/k_b
//   n: the standard three-branch rule keyed on (T_b, T_w) vs Tpc.
//
// Sources: J.D. Jackson (2002); property-ratio structure Krasnoshchekov–Protopopov (1966).
// Constants transcribed verbatim, NOT tuned. Pure arithmetic — the caller passes table-sourced
// property values.
// ============================================================================================
#pragma once

namespace cryo::plate {

/// Below this Reynolds number the turbulent Jackson correlation does not apply (D-E7-27).
inline constexpr double SC_TURBULENT_RE = 4000;

/// Inputs to one Jackson evaluation — all property values sourced from the supercritical table.
struct JacksonInput {
  double Re_b{0};   ///< Bulk Reynolds number G·Dh/μ_b.
  double mu_b{0};   ///< Bulk dynamic viscosity, Pa·s.
  double k_b{0};    ///< Bulk thermal conductivity, W/(m·K).
  double cp_b{0};   ///< Bulk specific heat, J/(kg·K) — the ratio denominator.
  double h_b{0};    ///< Bulk enthalpy, J/kg.
  double T_b{0};    ///< Bulk temperature, K.
  double rho_b{0};  ///< Bulk density, kg/m³.
  double rho_w{0};  ///< Wall density (at T_w), kg/m³.
  double h_w{0};    ///< Wall enthalpy (at T_w), J/kg.
  double T_w{0};    ///< Wall temperature, K (band-CLAMPED by the caller — see hField.cpp).
  double Tpc{0};    ///< Pseudo-critical temperature, K.
};

struct JacksonResult {
  double Nu{0};     ///< Bulk Nusselt number.
  double n{0};      ///< The three-branch exponent used.
  double cpbar{0};  ///< Integrated specific heat c̄p, J/(kg·K).
  double Prbar{0};  ///< c̄p-based Prandtl number.
};

/// The standard Jackson three-branch exponent n (heated wall T_w ≥ T_b).
double jacksonN(double T_b, double T_w, double Tpc);

/// Evaluate the Jackson turbulent supercritical Nusselt number.
JacksonResult jacksonNu(const JacksonInput& inp);

}  // namespace cryo::plate
