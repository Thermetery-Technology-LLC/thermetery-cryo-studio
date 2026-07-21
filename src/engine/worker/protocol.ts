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
  /**
   * v0.5 coupled solve-for-power (D-V5-1). A From-cycle flooded-pool solve-for whose allowable is
   * bound by the attached cycle: the worker re-solves the CYCLE (owning props) at each candidate
   * load via runCoupledPlateSim. `cycleSpec` is compiled from the graph (loops[0].evaporator is
   * overridden per candidate); `commandedChargeKg` = compressor refrigerantCharge/1000 (absent ⇒ no
   * per-candidate chargeInverse). Response reuses `plateResult`; probes are silent, only the final
   * forward solve reports progress (runCoupledPlateSim owns that). */
  | {
      id: number;
      kind: 'runCoupledPlate';
      input: PlateSimInput;
      cycleSpec: SystemSpec;
      commandedChargeKg?: number;
    }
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
  /** v0.5 coupled solve-for-power (D-V5-1): runCoupledPlateSim on the worker (which owns props),
   *  re-solving `cycleSpec` at each candidate load. Response reuses the plate result. */
  runCoupledPlate(
    input: PlateSimInput,
    cycleSpec: SystemSpec,
    commandedChargeKg: number | undefined,
    onProgress?: (pct: number | null, note: string) => void,
  ): Promise<PlateSimResult>;
  dome(fluid: string): Promise<SaturationDome>;
}
