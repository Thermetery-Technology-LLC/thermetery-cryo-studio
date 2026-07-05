/**
 * M7.4 — single home for E1 per-channel two-phase march SimWarning codes and
 * message factories. The M8 solver modules ([F]-tier: split, march, outer CHT
 * loop, correlation lookups) call these instead of constructing SimWarning
 * literals inline. Does NOT cover port-labeling warnings (CHANNEL_UNFED,
 * CHANNEL_PORT_SNAPPED, CHANNEL_PORT_UNMATCHED, CHANNEL_PORT_LEAK) — those stay
 * inline in label.ts — nor the cycle-solver codes in ../../cycle/warnings.ts.
 *
 * Threshold model (per module contract):
 *  - Dryout: constant-threshold flag, x_di = 0.95 in interior bins, x_di = 0.90
 *    at the exit bin (a slightly looser bar because a marginal exit crossing is
 *    less certain than an interior one). This is a POSITION FLAG, not a
 *    predictive dryout correlation — the message says so explicitly.
 *  - Flow maldistribution: ratio = max(mdot)/min(mdot) across parallel
 *    channels; info above 1.5, warning above 2.0.
 *  - Correlation range (Gungor–Winterton envelope): G in [50, 4000] kg/(m²·s),
 *    Dh >= 2 mm. Outside this box the boiling-h correlation is extrapolated.
 */
import type { SimWarning } from '../../types';

/** Every warning code this module can emit — kept in exact sync with the factories below. */
export const E1_WARNING_CODES = {
  DRYOUT_RISK: 'DRYOUT_RISK',
  LEDINEGG_RISK: 'LEDINEGG_RISK',
  FLOW_MALDISTRIBUTION: 'FLOW_MALDISTRIBUTION',
  CHANNEL_SPLIT_NOT_CONVERGED: 'CHANNEL_SPLIT_NOT_CONVERGED',
  CHANNEL_OUTER_NOT_CONVERGED: 'CHANNEL_OUTER_NOT_CONVERGED',
  CHANNEL_MARCH_PRESSURE_FLOOR: 'CHANNEL_MARCH_PRESSURE_FLOOR',
  PROPS_TABLE_CLAMP: 'PROPS_TABLE_CLAMP',
  CORRELATION_RANGE: 'CORRELATION_RANGE',
  CHANNEL_RESOLUTION_LOW: 'CHANNEL_RESOLUTION_LOW',
  CHANNEL_TOPOLOGY_BRANCHED: 'CHANNEL_TOPOLOGY_BRANCHED',
  KANDLIKAR_FFL_FALLBACK: 'KANDLIKAR_FFL_FALLBACK',
} as const;

// Gungor–Winterton validity envelope, named here in the docstring of
// correlationRange() below: G in [50, 4000] kg/(m²·s), Dh >= 2 mm. The caller
// (M8 correlation module) owns the actual range check; this factory only
// formats the message once the caller has decided the warning fires.

/**
 * A channel crossed the constant vapor-quality dryout threshold (x_di = 0.95
 * interior, x_di = 0.90 at the exit-only bin). This is a threshold MODEL, not
 * a predicted dryout point — the message is explicit about that distinction.
 * 'warning' when only the (looser) exit bin crossed; 'critical' when an
 * interior bin crossed the tighter 0.95 threshold.
 */
export function dryoutRisk(
  channelId: number,
  onsetS: number | null,
  exitOnly: boolean,
  marginK: number,
): SimWarning {
  const sText = onsetS === null ? 'unknown position' : `s = ${onsetS.toFixed(4)} m`;
  const marginText = `margin ${marginK.toFixed(2)} K-equivalent`;
  if (exitOnly) {
    return {
      code: E1_WARNING_CODES.DRYOUT_RISK,
      severity: 'warning',
      message:
        `Channel ${channelId}: exit vapor quality crossed the dryout threshold model ` +
        `(x_di = 0.95, exit bin uses a looser x >= 0.90 bar) at ${sText} — position is ` +
        `flagged, not predicted; ${marginText}.`,
    };
  }
  return {
    code: E1_WARNING_CODES.DRYOUT_RISK,
    severity: 'critical',
    message:
      `Channel ${channelId}: an interior bin crossed the dryout threshold model ` +
      `(x_di = 0.95) at ${sText} — position is flagged, not predicted; ${marginText}. ` +
      `Wall superheat and h are unreliable downstream of this point.`,
  };
}

/**
 * The channel's dP–mdot characteristic is non-monotonic (Ledinegg instability
 * risk): multiple steady flow distributions solve the same imposed dP, so the
 * split the outer iteration converged to is only one of possibly several
 * solutions, and real hardware may settle on a worse one.
 */
export function ledineggRisk(channelId: number): SimWarning {
  return {
    code: E1_WARNING_CODES.LEDINEGG_RISK,
    severity: 'warning',
    message:
      `Channel ${channelId}: the pressure-drop vs. mass-flow characteristic is ` +
      `non-monotonic (Ledinegg instability risk) — multiple flow distributions satisfy ` +
      `the same imposed pressure drop, so the converged split is one solution and real ` +
      `hardware may settle on a worse one.`,
  };
}

/**
 * Ratio of max/min channel mass flow across the parallel split. 'info' above
 * 1.5, 'warning' above 2.0 (severity picked from the ratio itself).
 */
export function flowMaldistribution(ratio: number): SimWarning {
  const severity = ratio > 2.0 ? 'warning' : 'info';
  return {
    code: E1_WARNING_CODES.FLOW_MALDISTRIBUTION,
    severity,
    message: `Flow maldistribution across parallel channels: max/min mass-flow ratio is ${ratio.toFixed(2)}.`,
  };
}

/** The parallel-channel flow-split iteration did not converge; spread is the final relative mdot spread. */
export function splitNotConverged(spread: number): SimWarning {
  return {
    code: E1_WARNING_CODES.CHANNEL_SPLIT_NOT_CONVERGED,
    severity: 'warning',
    message: `Parallel-channel flow split did not converge — final relative spread ${(spread * 100).toFixed(2)}%.`,
  };
}

/**
 * The outer conjugate heat-transfer loop (plate conduction <-> channel march)
 * did not converge within its iteration cap; the reported result is the
 * best-iterate fallback, not a converged solution.
 */
export function outerNotConverged(qResidual: number, iterations: number): SimWarning {
  return {
    code: E1_WARNING_CODES.CHANNEL_OUTER_NOT_CONVERGED,
    severity: 'warning',
    message:
      `Outer CHT loop did not converge after ${iterations} iterations (heat-duty residual ` +
      `${qResidual.toExponential(2)} W) — reporting the best-iterate fallback rather than a ` +
      `converged solution.`,
  };
}

/**
 * The per-channel pressure march hit its numerical pressure floor before
 * reaching the outlet — the march was clamped rather than allowed to go
 * non-physical (negative/near-zero absolute pressure).
 */
export function marchPressureFloor(channelId: number): SimWarning {
  return {
    code: E1_WARNING_CODES.CHANNEL_MARCH_PRESSURE_FLOOR,
    severity: 'critical',
    message:
      `Channel ${channelId}: the pressure march hit its numerical floor before reaching the ` +
      `outlet — pressure was clamped to keep the solve finite; results downstream of the ` +
      `clamp point are not physical.`,
  };
}

/** The saturation-property table clamped at least one lookup to its P range. Emitted once per solve. */
export function propsTableClamp(fluid: string): SimWarning {
  return {
    code: E1_WARNING_CODES.PROPS_TABLE_CLAMP,
    severity: 'info',
    message: `Saturation-property table for ${fluid} clamped one or more lookups to its tabulated pressure range.`,
  };
}

/**
 * Mass flux G or hydraulic diameter Dh fell outside the Gungor–Winterton
 * validity envelope (G in [50, 4000] kg/(m²·s), Dh >= 2 mm) — the boiling-h
 * correlation is being extrapolated outside its fitted range.
 */
export function correlationRange(G: number, Dh: number): SimWarning {
  return {
    code: E1_WARNING_CODES.CORRELATION_RANGE,
    severity: 'info',
    message:
      `Mass flux G = ${G.toFixed(1)} kg/(m²·s) or hydraulic diameter Dh = ${(Dh * 1e3).toFixed(2)} mm ` +
      `falls outside the Gungor–Winterton validity envelope (G in [50, 4000] kg/(m²·s), Dh >= 2 mm) ` +
      `— the boiling-h correlation is extrapolated here.`,
  };
}

/**
 * The channel cross-section is resolved by fewer than 3 voxels — hydraulic
 * diameter and h degrade fast at this resolution.
 */
export function resolutionLow(minCrossSectionVoxels: number): SimWarning {
  return {
    code: E1_WARNING_CODES.CHANNEL_RESOLUTION_LOW,
    severity: 'warning',
    message:
      `Channel cross-section is resolved by only ${minCrossSectionVoxels} voxel(s) (< 3) — ` +
      `hydraulic diameter and convection coefficient accuracy degrade quickly below this resolution.`,
  };
}

/**
 * The component contains parallel legs internally (a single labeled channel
 * with branch topology); they are homogenized to an equal split rather than
 * solved as independent parallel paths.
 */
export function topologyBranched(channelId: number): SimWarning {
  return {
    code: E1_WARNING_CODES.CHANNEL_TOPOLOGY_BRANCHED,
    severity: 'info',
    message: `Channel ${channelId}: parallel legs inside this component were homogenized to an equal flow split.`,
  };
}

/** Kandlikar's F_fl fluid-surface parameter was unavailable for this fluid; a fallback value was used. */
export function kandlikarFflFallback(fluid: string): SimWarning {
  return {
    code: E1_WARNING_CODES.KANDLIKAR_FFL_FALLBACK,
    severity: 'info',
    message: `Kandlikar fluid-surface parameter F_fl is not tabulated for ${fluid} — a fallback value was used.`,
  };
}
