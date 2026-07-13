import { compileGraph } from '../domain/graph/compile';
import type { FluidInfo } from '../engine/props/api';
import { getEngine } from '../engine/worker/client';
import type { SystemResult } from '../engine/types';
import type { AppStoreGet, AppStoreSet, CycleSlice } from './appStoreTypes';
import {
  createEngineCoordinator,
  finishEngineJob,
  ownsEngineJob,
  setEngineAvailability,
  startEngineJob,
} from './engineCoordinator';

export function createCycleSlice(set: AppStoreSet, get: AppStoreGet): CycleSlice {
  return {
    engineCoordinator: createEngineCoordinator(),
    workerError: null,
    fluids: [],
    initEngine: async () => {
      let fluids: FluidInfo[];
      try {
        fluids = await getEngine().ready();
      } catch (error) {
        set((state) => ({
          engineCoordinator: setEngineAvailability(state.engineCoordinator, 'error'),
          workerError: error instanceof Error ? error.message : String(error),
        }));
        return;
      }
      set((state) => ({
        engineCoordinator: setEngineAvailability(state.engineCoordinator, 'ready'),
        workerError: null,
        fluids,
      }));
    },
    cycleInputRevision: 0,
    cycleResult: null,
    cycleStale: false,
    compileErrors: [],
    domes: {},
    ambient: { T: 298.15, relHumidity: 0.45 },
    setAmbient: (patch) =>
      set((state) => ({
        ambient: { ...state.ambient, ...patch },
        cycleStale: state.cycleResult !== null,
        cycleInputRevision: state.cycleInputRevision + 1,
      })),
    runCycle: async (options) => {
      const { nodes, edges, ambient, cycleInputRevision } = get();
      const { spec, errors } = compileGraph(nodes, edges);
      set({ compileErrors: errors });
      if (!spec) return;
      spec.ambient = { T: ambient.T, relHumidity: ambient.relHumidity };
      const started = startEngineJob(get().engineCoordinator, 'cycle');
      if (!started) return;
      const { token } = started;
      set({ engineCoordinator: started.coordinator });
      let result: SystemResult;
      try {
        result = await getEngine().runCycle(spec);
      } catch (error) {
        const current = get();
        if (!ownsEngineJob(current.engineCoordinator, token)) return;
        const engineCoordinator = finishEngineJob(current.engineCoordinator, token);
        if (current.cycleInputRevision !== cycleInputRevision) {
          set({ engineCoordinator });
          return;
        }
        set({
          engineCoordinator,
          cycleResult: {
            ok: false,
            loops: [],
            netCapacity: 0,
            systemCOP: 0,
            iterations: 0,
            residual: 0,
            warnings: [],
            error: error instanceof Error ? error.message : String(error),
          },
          cycleStale: false,
          plateInputRevision: current.plateInputRevision + 1,
        });
        return;
      }

      const domes = { ...get().domes };
      for (const loop of spec.loops) {
        if (domes[loop.refrigerant]) continue;
        try {
          domes[loop.refrigerant] = await getEngine().dome(loop.refrigerant);
        } catch {
          // Results remain useful without a saturation dome.
        }
      }
      const current = get();
      if (!ownsEngineJob(current.engineCoordinator, token)) return;
      const engineCoordinator = finishEngineJob(current.engineCoordinator, token);
      if (current.cycleInputRevision !== cycleInputRevision) {
        set({ engineCoordinator });
        return;
      }
      set({
        engineCoordinator,
        cycleResult: result,
        domes,
        cycleStale: false,
        plateInputRevision: current.plateInputRevision + 1,
        ...(options?.stay ? {} : { view: 'results' }),
      });
    },
  };
}
