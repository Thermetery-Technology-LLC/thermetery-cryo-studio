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
  /** Set when the worker fired onerror — the Worker object is unusable from then on. */
  private deadReason: string | null = null;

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
      this.deadReason = ev.message || 'unknown error';
      const err = new Error(`Engine worker crashed: ${this.deadReason}`);
      for (const p of this.pending.values()) p.reject(err);
      this.pending.clear();
    };
    this.worker.onmessageerror = () => {
      // A message failed structured-clone deserialization: its payload is lost,
      // so the matching request can never resolve and would strand the UI as
      // "running" forever. The undecodable message carries no recoverable id, so
      // reject every in-flight request rather than let one hang. The worker
      // process itself is still usable, so we do not mark it dead.
      const err = new Error('Engine worker sent an undeserializable message');
      for (const p of this.pending.values()) p.reject(err);
      this.pending.clear();
    };
  }

  /** True once the worker crashed; getEngine() then replaces this client. */
  get isDead(): boolean {
    return this.deadReason !== null;
  }

  /** Tear down the underlying Worker (used when a dead client is replaced). */
  terminate(): void {
    this.worker.terminate();
  }

  private send<T>(
    req: DistributiveOmit<WorkerRequest, 'id'>,
    transfer: Transferable[] = [],
    onProgress?: (pct: number | null, note: string) => void,
  ): Promise<T> {
    if (this.deadReason !== null) {
      // Posting into a dead worker would hang forever — fail fast instead.
      return Promise.reject(
        new Error(`Engine worker crashed — reload or retry. (${this.deadReason})`),
      );
    }
    const id = this.nextId++;
    return new Promise<T>((resolve, reject) => {
      this.pending.set(id, { resolve: resolve as (v: unknown) => void, reject, onProgress });
      this.worker.postMessage({ ...req, id }, transfer);
    });
  }

  ready(): Promise<FluidInfo[]> {
    if (!this.readyPromise) {
      const attempt = this.send<FluidInfo[]>({ kind: 'init' });
      this.readyPromise = attempt;
      // A failed boot must not be cached, so a retry can re-attempt init.
      attempt.catch(() => {
        if (this.readyPromise === attempt) this.readyPromise = null;
      });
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

  runCoupledPlate(
    input: PlateSimInput,
    cycleSpec: SystemSpec,
    commandedChargeKg: number | undefined,
    onProgress?: (pct: number | null, note: string) => void,
  ): Promise<PlateSimResult> {
    // Copy positions so the store's copy survives the transfer (mirror of runPlate).
    const positions = input.mesh.positions.slice();
    const payload: PlateSimInput = { ...input, mesh: { positions } };
    return this.send<PlateSimResult>(
      { kind: 'runCoupledPlate', input: payload, cycleSpec, commandedChargeKg },
      [positions.buffer],
      onProgress,
    );
  }

  dome(fluid: string): Promise<SaturationDome> {
    return this.send<SaturationDome>({ kind: 'dome', fluid });
  }
}

let client: WorkerEngineClient | null = null;

export function getEngine(): EngineClient {
  if (client?.isDead) {
    // Replace a crashed worker with a fresh one so the app can recover.
    client.terminate();
    client = null;
  }
  if (!client) client = new WorkerEngineClient();
  return client;
}
