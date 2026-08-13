import type { FloodedPoolSpec, PlateSimInput, SatTable, SystemResult, SystemSpec } from '../types';
import type { PropsAPI } from '../props/api';
import { solveSystem } from '../cycle';
import { buildSatTable } from '../plate/channels/satTable';
import {
  COLD_LOOP_INDEX,
  SATTABLE_BUCKET_LN,
  SATTABLE_BUCKET_RATIO,
  SATTABLE_HI_FACTOR,
  SATTABLE_KNOTS,
  SATTABLE_LO_FACTOR,
} from './constants';
import { withImposedLoad } from './feasibility';
import { floodedFromLoop } from './poolMapping';
import type { RunCache } from './types';

/** Build the coupled-path flooded table with the worker's fixed range, knot count, and EOS mode. */
function buildTableAt(props: PropsAPI, refrigerant: string, pressure: number): SatTable | null {
  return (
    buildSatTable(
      props,
      refrigerant,
      SATTABLE_LO_FACTOR * pressure,
      SATTABLE_HI_FACTOR * pressure,
      SATTABLE_KNOTS,
      'eos',
    ).table ?? null
  );
}


export function makeRunCache(cycleSpec: SystemSpec, props: PropsAPI): RunCache {
  const tables = new Map<string, SatTable | null>();
  const cycleAt = (Qtotal: number): SystemResult => solveSystem(withImposedLoad(cycleSpec, Qtotal), props);
  const table = (flooded: FloodedPoolSpec): SatTable | null => {
    const pressure = flooded.pressure;
    if (!(Number.isFinite(pressure) && pressure > 0)) return buildTableAt(props, flooded.refrigerant, pressure);
    const bucket = Math.round(Math.log(pressure) / SATTABLE_BUCKET_LN);
    const key = `${flooded.refrigerant}|${bucket}`;
    if (tables.has(key)) return tables.get(key) ?? null;
    const built = buildTableAt(props, flooded.refrigerant, Math.pow(SATTABLE_BUCKET_RATIO, bucket));
    tables.set(key, built);
    return built;
  };
  return { cycleAt, table };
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
  run: RunCache,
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
        const ref = referenceSolve ?? (Qref > 0 ? run.cycleAt(Qref) : undefined);
        const cold = ref?.loops[COLD_LOOP_INDEX];
        if (cold && Number.isFinite(cold.Pe)) {
          flooded = floodedFromLoop(cold, commandedChargeKg);
          poolTemp = cold.Te;
        }
      }
      let table: SatTable | null = null;
      if (flooded && Number.isFinite(flooded.pressure)) {
        table = run.table(flooded);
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
