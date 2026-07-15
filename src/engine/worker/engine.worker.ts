/// <reference lib="webworker" />
/**
 * Engine worker: owns CoolProp WASM, runs cycle and plate solves off the main thread.
 */
import { getProps } from '../props';
import { solveSystem } from '../cycle';
import { runPlateSim } from '../plate';
import type { PropsAPI } from '../props/api';
import type { WorkerRequest, WorkerResponse } from './protocol';
import { prepareBathRun, prepareChannelsRun, prepareFloodedRun } from './channelsPrep';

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
        if (!props) props = await getProps();
        // Channels prep when channels are present; else bath prep when wettedMode is bath
        // (nucleatePool Nitrogen SatTable; naturalConvection passes through); else flooded-pool
        // prep when wettedMode is floodedPool (all pass through verbatim otherwise).
        const prep = req.input.channels
          ? prepareChannelsRun(props, req.input)
          : req.input.wettedMode === 'bath'
            ? prepareBathRun(props, req.input)
            : prepareFloodedRun(props, req.input);
        const result = runPlateSim(
          prep.input,
          (pct, note) => post({ id: req.id, kind: 'progress', pct, note }),
          prep.table,
        );
        result.warnings.push(...prep.warnings);
        const transfer: Transferable[] = [result.T.buffer, result.solid.buffer];
        if (result.channels) {
          transfer.push(result.channels.channelId.buffer, result.channels.sBin.buffer);
        }
        post({ id: req.id, kind: 'plateResult', result }, transfer);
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
