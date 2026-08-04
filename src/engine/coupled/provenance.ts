import type { PlateSimResult, ResultProvenance } from '../types';
import { COUPLED_ENGINE_VERSION } from './version';

/** Stamp coupled provenance on paths that were already stamped by the original coupled solver. */
export function stampCoupledProvenance(result: PlateSimResult): void {
  const base: ResultProvenance = result.provenance ?? {
    backend: 'wasm-cpu',
    precision: 'f64',
    deterministic: 'byte',
    engineVersion: COUPLED_ENGINE_VERSION,
    audits: [],
  };
  result.provenance = { ...base, coupledEngineVersion: COUPLED_ENGINE_VERSION };
}
