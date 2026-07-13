import { workerStatus, type WorkerStatus } from './engineCoordinator';
import type { AppStore } from './appStoreTypes';

export function selectWorkerStatus(state: AppStore): WorkerStatus {
  return workerStatus(state.engineCoordinator);
}

export function selectCycleRunning(state: AppStore): boolean {
  return state.engineCoordinator.active?.kind === 'cycle';
}
