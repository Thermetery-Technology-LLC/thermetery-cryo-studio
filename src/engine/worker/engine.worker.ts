/// <reference lib="webworker" />
/**
 * Engine worker: owns CoolProp WASM, runs cycle and plate solves off the main thread.
 */
import { assertWebPlateDiscretization } from '../plate/discretization';
import { getProps } from '../props';
import { solveSystem } from '../cycle';
import { assertNever, runPlateSim } from '../plate';
import { runCoupledPlateSim } from '../coupled';
import type { PropsAPI } from '../props/api';
import type { LiquidPropTable, SatTable, SimWarning, SupercriticalPropTable } from '../types';
import type { WorkerRequest, WorkerResponse } from './protocol';
import {
  prepareBathRun,
  prepareChannelsRun,
  prepareFloodedRun,
  prepareSinglePhaseRun,
  prepareSupercriticalRun,
} from './channelsPrep';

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
        assertWebPlateDiscretization(req.input.discretization);
        if (!props) props = await getProps();
        // Prep the property source per path: E7β single-phase channels ⇒ a LiquidPropTable
        // (Water, keyed on T); E1 two-phase channels ⇒ the SatTable; bath ⇒ the nucleatePool
        // SatTable (naturalConvection passes through); floodedPool ⇒ the pool SatTable (all pass
        // through verbatim otherwise). runPlateSim takes both slots (one is null per path).
        const channels = req.input.channels;
        let prepInput = req.input;
        let satTable: SatTable | null = null;
        let liquidTable: LiquidPropTable | null = null;
        let scTable: SupercriticalPropTable | null = null;
        let prepWarnings: SimWarning[] = [];
        if (channels) {
          // Exhaustive phase dispatch (review contracts#2): singlePhase ⇒ the LiquidPropTable
          // prep; supercritical ⇒ the SupercriticalPropTable prep (E7ζ); twoPhase/absent ⇒ the
          // SatTable prep. An unknown ChannelPhase fails closed at assertNever.
          const phase = channels.phase ?? 'twoPhase';
          if (phase === 'singlePhase') {
            const prep = prepareSinglePhaseRun(props, req.input);
            prepInput = prep.input;
            liquidTable = prep.liquidTable;
            prepWarnings = prep.warnings;
          } else if (phase === 'supercritical') {
            const prep = prepareSupercriticalRun(props, req.input);
            prepInput = prep.input;
            scTable = prep.scTable;
            prepWarnings = prep.warnings;
          } else if (phase === 'twoPhase') {
            const prep = prepareChannelsRun(props, req.input);
            prepInput = prep.input;
            satTable = prep.table;
            prepWarnings = prep.warnings;
          } else {
            assertNever(phase, 'channels.phase');
          }
        } else if (req.input.wettedMode === 'bath') {
          const prep = prepareBathRun(props, req.input);
          prepInput = prep.input;
          satTable = prep.table;
          prepWarnings = prep.warnings;
        } else {
          const prep = prepareFloodedRun(props, req.input);
          prepInput = prep.input;
          satTable = prep.table;
          prepWarnings = prep.warnings;
        }
        const result = runPlateSim(
          prepInput,
          (pct, note) => post({ id: req.id, kind: 'progress', pct, note }),
          satTable,
          liquidTable,
          scTable,
        );
        result.warnings.push(...prepWarnings);
        const transfer: Transferable[] = [result.T.buffer, result.solid.buffer];
        if (result.channels) {
          transfer.push(result.channels.channelId.buffer, result.channels.sBin.buffer);
        }
        post({ id: req.id, kind: 'plateResult', result }, transfer);
        break;
      }
      case 'runCoupledPlate': {
        assertWebPlateDiscretization(req.input.discretization);
        if (!props) props = await getProps();
        // v0.5 coupled solve-for-power (D-V5-1): the module owns the whole pipeline — per-candidate
        // cycle re-solve + EOS SatTable build + forward E4 plate solve — using the worker's props.
        // It runs the probe solves silently and reports progress only on the final forward solve,
        // so the same `progress` transport as runPlate carries through unchanged.
        const result = runCoupledPlateSim(
          { input: req.input, cycleSpec: req.cycleSpec, commandedChargeKg: req.commandedChargeKg },
          props,
          (pct, note) => post({ id: req.id, kind: 'progress', pct, note }),
        );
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
