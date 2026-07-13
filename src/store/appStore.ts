/**
 * Public Zustand composition root. Behavioral policy lives in the slice and
 * pure-domain modules composed here. The established action/type re-export
 * surface remains; raw workerStatus/cycleRunning fields were intentionally
 * replaced by selectWorkerStatus/selectCycleRunning, derived from engineCoordinator.
 */
import { create } from 'zustand';
import type { AppStore } from './appStoreTypes';
import { createNodeIdAllocator } from './graphActions';
import { createViewSlice } from './viewSlice';
import { createGraphSlice } from './graphSlice';
import { createCycleSlice } from './cycleSlice';
import { createPlateSlice } from './plateSlice';
import { createPersistenceSlice } from './persistenceSlice';

export type {
  AppStore,
  AppView,
  PlateLabState,
  WorkerStatus,
} from './appStoreTypes';
export type { PlateChannelsUI } from './plateInput';
export type { LoadFace, MeshImportSettings } from './plateMeshState';
export { deriveImportedMesh } from './plateMeshState';
export { selectCycleRunning, selectWorkerStatus } from './appStoreSelectors';
export { PART_LABELS } from './graphTypes';

const nodeIds = createNodeIdAllocator();

export const useAppStore = create<AppStore>((set, get) => ({
  ...createViewSlice(set),
  ...createGraphSlice(set, get, nodeIds),
  ...createCycleSlice(set, get),
  ...createPlateSlice(set, get),
  ...createPersistenceSlice(set, get, nodeIds),
}));
