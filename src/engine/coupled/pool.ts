import type { FloodedPoolSpec, PlateSimInput, SatTable, SystemResult, SystemSpec } from '../types';
import type { PropsAPI } from '../props/api';
import { solveSystem } from '../cycle';
import { buildSatTable } from '../plate/channels/satTable';
import {
  COLD_LOOP_INDEX,
  SATTABLE_HI_FACTOR,
  SATTABLE_KNOTS,
  SATTABLE_LO_FACTOR,
} from './constants';
import { withImposedLoad } from './feasibility';
import { floodedFromLoop } from './poolMapping';

/** Build the coupled-path flooded table with the worker's fixed range, knot count, and EOS mode. */
export function tableFor(props: PropsAPI, flooded: FloodedPoolSpec): SatTable | null {
  return (
    buildSatTable(
      props,
      flooded.refrigerant,
      SATTABLE_LO_FACTOR * flooded.pressure,
      SATTABLE_HI_FACTOR * flooded.pressure,
      SATTABLE_KNOTS,
      'eos',
    ).table ?? null
  );
}

/** Resolve the stage-one reference load and, for thermal evaporators, retain the reference solve. */
export function resolveReference(
  cycleSpec: SystemSpec,
  props: PropsAPI,
): { Qref: number; referenceSolve?: SystemResult } {
  const ev = cycleSpec.loops[COLD_LOOP_INDEX]?.evaporator;
  if (ev && ev.mode === 'imposedLoad' && Number.isFinite(ev.Q)) return { Qref: ev.Q };
  const referenceSolve = solveSystem(cycleSpec, props);
  const cold = referenceSolve.loops[COLD_LOOP_INDEX];
  const Qref = cold && Number.isFinite(cold.Qevap) ? cold.Qevap : 0;
  return { Qref, referenceSolve };
}

/** Reference pool used only for stale-seed and bad-designation decoration fallbacks. */
export interface SeedPool {
  flooded?: FloodedPoolSpec;
  table: SatTable | null;
  poolTemp: number;
}

/** Lazily resolve the reference pool exactly once. */
export function makeSeedPool(
  input: PlateSimInput,
  cycleSpec: SystemSpec,
  commandedChargeKg: number | undefined,
  props: PropsAPI,
  Qref: number,
  referenceSolve: SystemResult | undefined,
): () => SeedPool {
  let resolved: SeedPool | undefined;
  return () => {
    if (resolved === undefined) {
      let flooded: FloodedPoolSpec | undefined = input.flooded;
      let poolTemp = Number.NaN;
      if (!flooded) {
        const ref = referenceSolve ?? (Qref > 0 ? solveSystem(withImposedLoad(cycleSpec, Qref), props) : undefined);
        const cold = ref?.loops[COLD_LOOP_INDEX];
        if (cold && Number.isFinite(cold.Pe)) {
          flooded = floodedFromLoop(cold, commandedChargeKg);
          poolTemp = cold.Te;
        }
      }
      let table: SatTable | null = null;
      if (flooded && Number.isFinite(flooded.pressure)) {
        table = tableFor(props, flooded);
        if (!Number.isFinite(poolTemp)) {
          try {
            poolTemp = props.TdewAtP(flooded.refrigerant, flooded.pressure);
          } catch {
            poolTemp = Number.NaN;
          }
        }
      }
      resolved = { flooded, table, poolTemp };
    }
    return resolved;
  };
}
