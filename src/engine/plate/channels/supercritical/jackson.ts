/**
 * E7ζ — the Jackson (2002) supercritical property-ratio Nusselt closure (D-E7-27 — EXPERIMENTAL).
 * Pure arithmetic, no property source (the caller passes CoolProp-table-sourced values), so it is
 * unit-testable against a published sCO2 datapoint AND hand-checkable at the ζ gate.
 *
 *   Nu_b = 0.0183 · Re_b^0.82 · Pr̄_b^0.5 · (ρ_w/ρ_b)^0.3 · (c̄p/cp_b)^n
 *
 * with the INTEGRATED specific heat  c̄p = (h_w − h_b)/(T_w − T_b)  (exact with the enthalpy-state
 * march — the β physics#8 reason the enthalpy march is the right substrate through the cp spike),
 * the c̄p-based Prandtl number  Pr̄_b = c̄p · μ_b / k_b, and the standard three-branch exponent `n`
 * keyed on where the bulk (T_b) and wall (T_w) temperatures sit relative to the pseudo-critical
 * temperature Tpc:
 *
 *   n = 0.4                                            for  T_w ≤ Tpc   OR   T_b ≥ 1.2·Tpc
 *   n = 0.4 + 0.2·(T_w/Tpc − 1)                        for  T_b ≤ Tpc ≤ T_w
 *   n = 0.4 + 0.2·(T_w/Tpc − 1)·(1 − 5·(T_b/Tpc − 1))  for  Tpc < T_b < 1.2·Tpc  and  T_b < T_w
 *
 * Sources: J.D. Jackson, "Consideration of the heat transfer properties of supercritical pressure
 * water in connection with the cooling of advanced nuclear reactors" (2002); the underlying
 * property-ratio form is Krasnoshchekov–Protopopov (1966). The exponents 0.0183 / 0.82 / 0.5 / 0.3
 * and the three-branch n-rule are transcribed verbatim (NOT tuned).
 *
 * Wall coupling: ρ_w and h_w are looked up at the current outer-loop wall-temperature iterate (the
 * wall field is already iterated — no new loop, D-E7-26). Because the closure depends on the wall
 * temperature, the supercritical h-field is WALL-DEPENDENT (unlike the β single-phase field), so the
 * orchestrator threads the wall temperatures into the h-field each outer iteration.
 */

/** Below this Reynolds number the turbulent Jackson correlation does not apply (D-E7-27). */
export const SC_TURBULENT_RE = 4000;
/** |T_w − T_b| below this (K) collapses c̄p to cp_b (the derivative limit — avoids 0/0). */
const DT_FLOOR_K = 1e-6;

/** Inputs to one Jackson evaluation — all property values sourced from the supercritical table. */
export interface JacksonInput {
  /** Bulk Reynolds number G·Dh/μ_b. */
  Re_b: number;
  /** Bulk dynamic viscosity, Pa·s. */
  mu_b: number;
  /** Bulk thermal conductivity, W/(m·K). */
  k_b: number;
  /** Bulk specific heat, J/(kg·K) — the ratio denominator cp_b. */
  cp_b: number;
  /** Bulk enthalpy, J/kg. */
  h_b: number;
  /** Bulk temperature, K. */
  T_b: number;
  /** Bulk density, kg/m³. */
  rho_b: number;
  /** Wall density (at T_w), kg/m³. */
  rho_w: number;
  /** Wall enthalpy (at T_w), J/kg. */
  h_w: number;
  /** Wall temperature, K. */
  T_w: number;
  /** Pseudo-critical temperature, K. */
  Tpc: number;
}

export interface JacksonResult {
  /** Bulk Nusselt number. */
  Nu: number;
  /** The three-branch exponent used. */
  n: number;
  /** Integrated specific heat c̄p = (h_w − h_b)/(T_w − T_b), J/(kg·K). */
  cpbar: number;
  /** c̄p-based Prandtl number Pr̄_b. */
  Prbar: number;
}

/**
 * The standard Jackson three-branch exponent `n` (D-E7-27). Keyed on (T_b, T_w) vs Tpc; defined for
 * the heated wall case T_w ≥ T_b (the plate wall is heated by the die — the wall is always hotter
 * than the bulk). Defensive for T_w ≤ T_b via the T_w ≤ Tpc / T_b ≥ 1.2·Tpc guards.
 */
export function jacksonN(T_b: number, T_w: number, Tpc: number): number {
  if (T_w <= Tpc || T_b >= 1.2 * Tpc) return 0.4;
  if (T_b <= Tpc && Tpc <= T_w) return 0.4 + 0.2 * (T_w / Tpc - 1);
  // Branch 3 (Tpc < T_b < 1.2·Tpc) is DERIVED for the HEATED wall only (T_b < T_w). Guard the
  // fall-through on that precondition (review physics#6): a cooled-wall iterate
  // (Tpc < T_w < T_b < 1.2·Tpc, self-flag 7) is outside Jackson's derivation, so it takes the
  // reference-condition n = 0.4 rather than the branch-3 factor evaluated out of regime. The plate
  // wall is heated at physical convergence (T_w > T_b), so this only affects transient cooled-wall
  // iterates; verified byte-neutral on the committed goldens.
  if (T_b < T_w) return 0.4 + 0.2 * (T_w / Tpc - 1) * (1 - 5 * (T_b / Tpc - 1));
  return 0.4;
}

/** Evaluate the Jackson turbulent supercritical Nusselt number. */
export function jacksonNu(inp: JacksonInput): JacksonResult {
  const dT = inp.T_w - inp.T_b;
  // c̄p = (h_w − h_b)/(T_w − T_b); the derivative limit cp_b when the wall≈bulk (avoids 0/0).
  const cpbar = Math.abs(dT) > DT_FLOOR_K ? (inp.h_w - inp.h_b) / dT : inp.cp_b;
  const Prbar = (cpbar * inp.mu_b) / inp.k_b;
  const n = jacksonN(inp.T_b, inp.T_w, inp.Tpc);
  const Nu =
    0.0183 *
    Math.pow(inp.Re_b, 0.82) *
    Math.pow(Prbar, 0.5) *
    Math.pow(inp.rho_w / inp.rho_b, 0.3) *
    Math.pow(cpbar / inp.cp_b, n);
  return { Nu, n, cpbar, Prbar };
}
