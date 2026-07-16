// ============================================================================================
// jackson.cpp — the Jackson (2002) supercritical property-ratio Nusselt closure
// (1:1 transliteration of src/engine/plate/channels/supercritical/jackson.ts). Constants
// transcribed verbatim (0.0183 / 0.82 / 0.5 / 0.3 / the three-branch n).
// ============================================================================================
#include "cryo/plate/channels/supercritical/jackson.hpp"

#include <cmath>  // std::abs, std::pow

namespace cryo::plate {

namespace {
/// |T_w − T_b| below this (K) collapses c̄p to cp_b (the derivative limit — avoids 0/0).
constexpr double DT_FLOOR_K = 1e-6;
}  // namespace

double jacksonN(double T_b, double T_w, double Tpc) {
  if (T_w <= Tpc || T_b >= 1.2 * Tpc) return 0.4;
  if (T_b <= Tpc && Tpc <= T_w) return 0.4 + 0.2 * (T_w / Tpc - 1);
  // Branch 3 (Tpc < T_b < 1.2·Tpc) is DERIVED for the HEATED wall only (T_b < T_w). Guard the
  // fall-through on that precondition (review physics#6): a cooled-wall iterate
  // (Tpc < T_w < T_b < 1.2·Tpc) is outside Jackson's derivation, so it takes the reference n = 0.4.
  if (T_b < T_w) return 0.4 + 0.2 * (T_w / Tpc - 1) * (1 - 5 * (T_b / Tpc - 1));
  return 0.4;
}

JacksonResult jacksonNu(const JacksonInput& inp) {
  const double dT = inp.T_w - inp.T_b;
  const double cpbar = std::abs(dT) > DT_FLOOR_K ? (inp.h_w - inp.h_b) / dT : inp.cp_b;
  const double Prbar = (cpbar * inp.mu_b) / inp.k_b;
  const double n = jacksonN(inp.T_b, inp.T_w, inp.Tpc);
  const double Nu = 0.0183 * std::pow(inp.Re_b, 0.82) * std::pow(Prbar, 0.5) *
                    std::pow(inp.rho_w / inp.rho_b, 0.3) * std::pow(cpbar / inp.cp_b, n);
  JacksonResult r;
  r.Nu = Nu;
  r.n = n;
  r.cpbar = cpbar;
  r.Prbar = Prbar;
  return r;
}

}  // namespace cryo::plate
