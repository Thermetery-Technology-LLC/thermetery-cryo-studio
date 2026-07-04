/**
 * Adiabatic capillary-tube mass-flow model — APPROXIMATE.
 *
 * Orifice-type power law with an L/D friction correction and a subcooling
 * enhancement term, in the spirit of published generalized cap-tube rating
 * correlations (Wolf & Pate, ACRC TR-53 / ASHRAE Handbook—Refrigeration,
 * "Capillary tubes" rating charts, which correlate m_dot against
 * sqrt(rho·ΔP), L/D to a negative fractional power, and inlet subcooling):
 *
 *   m_dot = Cd · A · sqrt(rho3 · (Pc − Pe)) · (L/D)^(−0.48) · (1 + 0.1·ΔT_sc)
 *
 * with Cd = 0.7, A the tube bore area, rho3 the condenser-outlet liquid
 * density and ΔT_sc the inlet subcooling in K. Typical accuracy of this class
 * of correlation is ±25%; results carry a CAPTUBE_APPROX info warning and the
 * solver treats suction superheat as an unknown bounded to [SH_MIN, SH_MAX],
 * closing the loop with the residual m_dot_tube − m_dot_compressor.
 */

export function capTubeMassFlow(
  diameter: number, // m
  length: number, // m
  rho3: number, // kg/m³ at condenser outlet
  Pc: number, // Pa
  Pe: number, // Pa
  subcoolK: number, // K
): number {
  const A = (Math.PI * diameter * diameter) / 4;
  const dP = Math.max(0, Pc - Pe);
  const LD = Math.max(1, length / diameter);
  return 0.7 * A * Math.sqrt(rho3 * dP) * Math.pow(LD, -0.48) * (1 + 0.1 * Math.max(0, subcoolK));
}
