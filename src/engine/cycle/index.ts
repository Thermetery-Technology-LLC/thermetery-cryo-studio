/**
 * Steady-state vapor-compression cycle solver (single stage + cascade).
 *
 * solveSystem() is a pure function of (spec, props, seed): it validates the spec,
 * wraps the PropsAPI in a per-solve memoization layer, dispatches to the
 * single-stage or cascade solver, and converts any PropsError into an
 * ok=false SystemResult instead of throwing.
 *
 * v0.7 (probe-efficiency change set) adds the optional WARM-START `seed` — the
 * previous nearby solve's unknown vector. Present + evaluable ⇒ Newton starts
 * there and the mandatory pre-sweeps are skipped; a seeded solve that fails to
 * converge cleanly is DISCARDED and the entire cold path is rerun, so worst-case
 * robustness is unchanged. ABSENT ⇒ no branch is taken and results are
 * byte-identical to pre-v0.7. Contract + determinism rationale: `seed.ts`.
 *
 * NO PRODUCTION CALLER PASSES `seed` TODAY. Wired experimentally into the coupled
 * two-stage search 2026-08-12 and UNWIRED the same day: with the run-scoped props
 * memo the cold pre-sweeps are nearly free (fixed probe grid ⇒ cache hits across
 * all stage-1 solves), and seeding replaced that cached work with fresh cache
 * misses — measured 10–25 % slower on stage-1-dominated rigs. Kept as tested,
 * zero-cost-when-absent infrastructure (`seed.test.ts`) for a later speculative-
 * evaluation lane. Re-wire only with a fresh measurement against the props memo.
 *
 * Model summary (see ARCHITECTURE.md "Cycle solver" — binding):
 *  - Primary unknowns are pressures (ln Pe, ln Pc per loop) so temperature-
 *    glide refrigerants (R404A, R407C) are handled correctly.
 *  - Damped Newton with finite-difference Jacobian, coordinate-bisection
 *    fallback, pressure bounds [max(Pmin·1.05, Pdew(Tmin+2)), 0.95·Pcrit],
 *    Pc ≥ 1.02·Pe enforced, iteration cap 150.
 */
import type { LoopSpec, SystemResult, SystemSpec } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import { makeCachedProps } from './propsCache';
import { solveSingleStage } from './singleStage';
import { solveCascade } from './cascade';
import { errorResult } from './report';
import { decorateAmbient } from './env';
import type { SystemSeed } from './seed';

export type { SystemSeed, SystemSeedLoop } from './seed';
export { readSystemSeed } from './seed';

export function solveSystem(spec: SystemSpec, props: PropsAPI, seed?: SystemSeed): SystemResult {
  try {
    const specError = validateSpec(spec);
    if (specError) return errorResult(specError, 'INVALID_SPEC');
    const cached = makeCachedProps(props);
    const result =
      spec.kind === 'single' ? solveSingleStage(spec, cached, seed) : solveCascade(spec, cached, seed);
    // Advisory only — attaches result.ambient + condensation/frost warnings;
    // absent ambient leaves the result byte-identical (determinism test).
    return spec.ambient ? decorateAmbient(spec.ambient, result) : result;
  } catch (err) {
    const message = err instanceof Error ? err.message : String(err);
    return errorResult(
      err instanceof PropsError ? `Fluid property error: ${message}` : message,
      err instanceof PropsError ? 'PROPS_ERROR' : 'INTERNAL_ERROR',
    );
  }
}

// ---------------------------------------------------------------------------
// Spec validation
// ---------------------------------------------------------------------------

function validateSpec(spec: SystemSpec): string | null {
  if (spec.ambient) {
    if (!Number.isFinite(spec.ambient.T) || !(spec.ambient.T > 0)) {
      return 'ambient.T must be a finite absolute temperature in K';
    }
    const rh = spec.ambient.relHumidity;
    if (rh !== undefined && !(rh >= 0 && rh <= 1)) {
      return 'ambient.relHumidity must be within [0, 1]';
    }
  }
  if (spec.kind === 'single') {
    if (spec.loops.length !== 1) {
      return `single system must have exactly 1 loop (got ${spec.loops.length})`;
    }
    const loop = spec.loops[0];
    if (!loop.condenser) return `loop '${loop.id}': single-stage loop needs a condenser`;
    if (!loop.evaporator) return `loop '${loop.id}': single-stage loop needs an evaporator`;
    return validateLoop(loop);
  }
  if (spec.kind === 'cascade') {
    if (spec.loops.length !== 2) return 'cascade system must have exactly 2 loops [low, high]';
    if (!spec.cascadeHX || !(spec.cascadeHX.UA > 0)) {
      return 'cascade system needs a cascadeHX with UA > 0';
    }
    const [lowLoop, highLoop] = spec.loops;
    if (!lowLoop.evaporator) return `low stage '${lowLoop.id}' needs an evaporator`;
    if (lowLoop.condenser) {
      return `low stage '${lowLoop.id}' must not have a condenser (it rejects into the cascade HX)`;
    }
    if (!highLoop.condenser) return `high stage '${highLoop.id}' needs a condenser`;
    if (highLoop.evaporator) {
      return `high stage '${highLoop.id}' must not have an evaporator (it absorbs from the cascade HX)`;
    }
    return validateLoop(lowLoop) ?? validateLoop(highLoop);
  }
  return `unknown system kind '${(spec as { kind: string }).kind}'`;
}

function validateLoop(loop: LoopSpec): string | null {
  const id = loop.id;
  if (!loop.refrigerant) return `loop '${id}': refrigerant is required`;
  const c = loop.compressor;
  if (!(c.displacement > 0)) return `loop '${id}': compressor displacement must be > 0`;
  if (!(c.speed > 0)) return `loop '${id}': compressor speed must be > 0`;
  if (!(c.etaVolumetric > 0 && c.etaVolumetric <= 1)) {
    return `loop '${id}': etaVolumetric must be in (0, 1]`;
  }
  if (!(c.etaIsentropic > 0 && c.etaIsentropic <= 1)) {
    return `loop '${id}': etaIsentropic must be in (0, 1]`;
  }
  if (!(c.heatLossFraction >= 0 && c.heatLossFraction < 1)) {
    return `loop '${id}': heatLossFraction must be in [0, 1)`;
  }
  if (loop.condenser) {
    const k = loop.condenser;
    if (!(k.UA > 0)) return `loop '${id}': condenser UA must be > 0`;
    if (!(k.mediumFlowCapacity > 0)) return `loop '${id}': condenser mediumFlowCapacity must be > 0`;
    if (!(k.subcooling >= 0)) return `loop '${id}': condenser subcooling must be >= 0`;
    if (!(k.mediumInletT > 0)) return `loop '${id}': condenser mediumInletT must be > 0 K`;
  }
  if (loop.evaporator) {
    const e = loop.evaporator;
    if (e.mode === 'thermal') {
      if (!(e.UA > 0)) return `loop '${id}': evaporator UA must be > 0`;
      if (!(e.mediumFlowCapacity > 0)) {
        return `loop '${id}': evaporator mediumFlowCapacity must be > 0`;
      }
      if (!(e.mediumInletT > 0)) return `loop '${id}': evaporator mediumInletT must be > 0 K`;
    } else if (!(e.Q > 0)) {
      return `loop '${id}': imposed load Q must be > 0 W`;
    }
  }
  if (loop.expansion.kind === 'txv') {
    if (!(loop.expansion.superheat >= 0)) return `loop '${id}': TXV superheat must be >= 0 K`;
  } else {
    if (!(loop.expansion.diameter > 0)) return `loop '${id}': cap tube diameter must be > 0`;
    if (!(loop.expansion.length > 0)) return `loop '${id}': cap tube length must be > 0`;
  }
  if (loop.cascadeSubcooling !== undefined && !(loop.cascadeSubcooling >= 0)) {
    return `loop '${id}': cascadeSubcooling must be >= 0 K`;
  }
  if (loop.evapDP !== undefined && !(Number.isFinite(loop.evapDP) && loop.evapDP >= 0)) {
    return `loop '${id}': evapDP must be a finite pressure drop >= 0 Pa`;
  }
  return null;
}
