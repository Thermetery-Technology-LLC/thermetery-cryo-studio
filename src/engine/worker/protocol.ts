/**
 * Web Worker message protocol. Contract — do not edit.
 * Requests/responses are matched by `id`. The worker owns the CoolProp WASM instance.
 *
 * Transferables: PlateSimInput.mesh.positions should be transferred to the worker;
 * PlateSimResult.T and .solid should be transferred back.
 */

import type { PlateSimInput, PlateSimResult, SystemResult, SystemSpec } from '../types';
import type { FluidInfo, SaturationDome } from '../props/api';

export type WorkerRequest =
  | { id: number; kind: 'init' }
  | { id: number; kind: 'runCycle'; spec: SystemSpec }
  | { id: number; kind: 'runPlate'; input: PlateSimInput }
  | { id: number; kind: 'dome'; fluid: string };

export type WorkerResponse =
  | { id: number; kind: 'ready'; fluids: FluidInfo[] }
  | { id: number; kind: 'cycleResult'; result: SystemResult }
  | { id: number; kind: 'plateResult'; result: PlateSimResult }
  | { id: number; kind: 'domeResult'; dome: SaturationDome }
  /** Progress for long solves (plate FDM). pct in [0,100] or null when indeterminate. */
  | { id: number; kind: 'progress'; pct: number | null; note: string }
  | { id: number; kind: 'error'; message: string };

/** Main-thread client interface (implemented in client.ts). */
export interface EngineClient {
  /** Resolves when the worker booted and CoolProp is loaded. */
  ready(): Promise<FluidInfo[]>;
  runCycle(spec: SystemSpec): Promise<SystemResult>;
  runPlate(
    input: PlateSimInput,
    onProgress?: (pct: number | null, note: string) => void,
  ): Promise<PlateSimResult>;
  dome(fluid: string): Promise<SaturationDome>;
}
