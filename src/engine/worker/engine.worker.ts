/// <reference lib="webworker" />
/**
 * Engine worker: owns CoolProp WASM, runs cycle and plate solves off the main thread.
 */
import { getProps } from '../props';
import { solveSystem } from '../cycle';
import { runPlateSim } from '../plate';
import type { PropsAPI } from '../props/api';
import type { WorkerRequest, WorkerResponse } from './protocol';

let props: PropsAPI | null = null;

function post(msg: WorkerResponse, transfer: Transferable[] = []) {
  (self as unknown as DedicatedWorkerGlobalScope).postMessage(msg, transfer);
}

self.onmessage = async (ev: MessageEvent<WorkerRequest>) => {
  const req = ev.data;
  try {
    switch (req.kind) {
      case 'init': {
        props = await getProps();
        post({ id: req.id, kind: 'ready', fluids: props.fluids() });
        break;
      }
      case 'runCycle': {
        if (!props) props = await getProps();
        const result = solveSystem(req.spec, props);
        post({ id: req.id, kind: 'cycleResult', result });
        break;
      }
      case 'runPlate': {
        const result = runPlateSim(req.input, (pct, note) =>
          post({ id: req.id, kind: 'progress', pct, note }),
        );
        post({ id: req.id, kind: 'plateResult', result }, [
          result.T.buffer,
          result.solid.buffer,
        ]);
        break;
      }
      case 'dome': {
        if (!props) props = await getProps();
        post({ id: req.id, kind: 'domeResult', dome: props.saturationDome(req.fluid) });
        break;
      }
    }
  } catch (err) {
    post({ id: req.id, kind: 'error', message: err instanceof Error ? err.message : String(err) });
  }
};
