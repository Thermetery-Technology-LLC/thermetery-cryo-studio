/**
 * Pure ownership model for the single engine worker.
 *
 * The worker executes requests serially, so the UI deliberately admits one
 * top-level solve at a time. Availability (boot/error) and activity are kept
 * separate; the familiar WorkerStatus is only a derived presentation value.
 */

export type EngineAvailability = 'booting' | 'ready' | 'error';
export type EngineJobKind = 'cycle' | 'plate';
export type WorkerStatus = EngineAvailability | 'busy';

export interface EngineJobToken {
  kind: EngineJobKind;
  generation: number;
}

export interface EngineCoordinator {
  availability: EngineAvailability;
  nextGeneration: number;
  active: EngineJobToken | null;
}

export interface StartedEngineJob {
  coordinator: EngineCoordinator;
  token: EngineJobToken;
}

export function createEngineCoordinator(
  availability: EngineAvailability = 'booting',
): EngineCoordinator {
  return { availability, nextGeneration: 1, active: null };
}

export function workerStatus(coordinator: EngineCoordinator): WorkerStatus {
  return coordinator.active ? 'busy' : coordinator.availability;
}

export function setEngineAvailability(
  coordinator: EngineCoordinator,
  availability: EngineAvailability,
): EngineCoordinator {
  return { ...coordinator, availability };
}

/**
 * Claim the worker for one top-level solve. A second solve is not queued: the
 * caller gets null and must leave its domain state untouched.
 */
export function startEngineJob(
  coordinator: EngineCoordinator,
  kind: EngineJobKind,
): StartedEngineJob | null {
  if (coordinator.availability !== 'ready' || coordinator.active) return null;
  const token = { kind, generation: coordinator.nextGeneration } as const;
  return {
    token,
    coordinator: {
      ...coordinator,
      nextGeneration: coordinator.nextGeneration + 1,
      active: token,
    },
  };
}

export function ownsEngineJob(
  coordinator: EngineCoordinator,
  token: EngineJobToken,
): boolean {
  return (
    coordinator.active?.kind === token.kind &&
    coordinator.active.generation === token.generation
  );
}

/** A stale completion cannot release a newer owner's worker claim. */
export function finishEngineJob(
  coordinator: EngineCoordinator,
  token: EngineJobToken,
): EngineCoordinator {
  return ownsEngineJob(coordinator, token) ? { ...coordinator, active: null } : coordinator;
}
