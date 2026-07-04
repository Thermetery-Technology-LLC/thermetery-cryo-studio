/**
 * Main-thread client for the engine worker. Singleton.
 */
import type { PlateSimInput, PlateSimResult, SystemResult, SystemSpec } from '../types';
import type { FluidInfo, SaturationDome } from '../props/api';
import type { EngineClient, WorkerRequest, WorkerResponse } from './protocol';

interface Pending {
  resolve: (v: unknown) => void;
  reject: (e: Error) => void;
  onProgress?: (pct: number | null, note: string) => void;
}

/** Omit that distributes over union members (plain Omit collapses the union). */
type DistributiveOmit<T, K extends PropertyKey> = T extends unknown ? Omit<T, K> : never;

class WorkerEngineClient implements EngineClient {
  private worker: Worker;
  private pending = new Map<number, Pending>();
  private nextId = 1;
  private readyPromise: Promise<FluidInfo[]> | null = null;

  constructor() {
    this.worker = new Worker(new URL('./engine.worker.ts', import.meta.url), {
      type: 'module',
    });
    this.worker.onmessage = (ev: MessageEvent<WorkerResponse>) => {
      const msg = ev.data;
      const p = this.pending.get(msg.id);
      if (!p) return;
      if (msg.kind === 'progress') {
        p.onProgress?.(msg.pct, msg.note);
        return; // not terminal
      }
      this.pending.delete(msg.id);
      if (msg.kind === 'error') p.reject(new Error(msg.message));
      else if (msg.kind === 'ready') p.resolve(msg.fluids);
      else if (msg.kind === 'cycleResult') p.resolve(msg.result);
      else if (msg.kind === 'plateResult') p.resolve(msg.result);
      else if (msg.kind === 'domeResult') p.resolve(msg.dome);
    };
    this.worker.onerror = (ev) => {
      const err = new Error(`Engine worker crashed: ${ev.message}`);
      for (const p of this.pending.values()) p.reject(err);
      this.pending.clear();
    };
  }

  private send<T>(
    req: DistributiveOmit<WorkerRequest, 'id'>,
    transfer: Transferable[] = [],
    onProgress?: (pct: number | null, note: string) => void,
  ): Promise<T> {
    const id = this.nextId++;
    return new Promise<T>((resolve, reject) => {
      this.pending.set(id, { resolve: resolve as (v: unknown) => void, reject, onProgress });
      this.worker.postMessage({ ...req, id }, transfer);
    });
  }

  ready(): Promise<FluidInfo[]> {
    if (!this.readyPromise) {
      this.readyPromise = this.send<FluidInfo[]>({ kind: 'init' });
    }
    return this.readyPromise;
  }

  runCycle(spec: SystemSpec): Promise<SystemResult> {
    return this.send<SystemResult>({ kind: 'runCycle', spec });
  }

  runPlate(
    input: PlateSimInput,
    onProgress?: (pct: number | null, note: string) => void,
  ): Promise<PlateSimResult> {
    // Copy positions so the store's copy survives the transfer.
    const positions = input.mesh.positions.slice();
    const payload: PlateSimInput = { ...input, mesh: { positions } };
    return this.send<PlateSimResult>(
      { kind: 'runPlate', input: payload },
      [positions.buffer],
      onProgress,
    );
  }

  dome(fluid: string): Promise<SaturationDome> {
    return this.send<SaturationDome>({ kind: 'dome', fluid });
  }
}

let client: EngineClient | null = null;

export function getEngine(): EngineClient {
  if (!client) client = new WorkerEngineClient();
  return client;
}
