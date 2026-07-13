import { describe, expect, it } from 'vitest';
import {
  createEngineCoordinator,
  finishEngineJob,
  ownsEngineJob,
  setEngineAvailability,
  startEngineJob,
  workerStatus,
} from './engineCoordinator';

describe('engineCoordinator', () => {
  it('keeps availability separate from derived worker activity', () => {
    const booting = createEngineCoordinator();
    expect(workerStatus(booting)).toBe('booting');

    const ready = setEngineAvailability(booting, 'ready');
    expect(workerStatus(ready)).toBe('ready');

    const started = startEngineJob(ready, 'plate');
    expect(started).not.toBeNull();
    expect(workerStatus(started!.coordinator)).toBe('busy');
    expect(started!.coordinator.availability).toBe('ready');
  });

  it('admits one job and advances its generation only after a successful claim', () => {
    const ready = createEngineCoordinator('ready');
    const first = startEngineJob(ready, 'cycle')!;

    expect(first.token).toEqual({ kind: 'cycle', generation: 1 });
    expect(startEngineJob(first.coordinator, 'plate')).toBeNull();

    const released = finishEngineJob(first.coordinator, first.token);
    const second = startEngineJob(released, 'plate')!;
    expect(second.token).toEqual({ kind: 'plate', generation: 2 });
  });

  it('ignores stale ownership checks and completions', () => {
    const started = startEngineJob(createEngineCoordinator('ready'), 'plate')!;
    const stale = { kind: 'plate', generation: started.token.generation + 1 } as const;

    expect(ownsEngineJob(started.coordinator, stale)).toBe(false);
    expect(finishEngineJob(started.coordinator, stale)).toBe(started.coordinator);
    expect(workerStatus(started.coordinator)).toBe('busy');
    expect(finishEngineJob(started.coordinator, started.token).active).toBeNull();
  });

  it('does not start work before boot or after an engine error', () => {
    expect(startEngineJob(createEngineCoordinator('booting'), 'cycle')).toBeNull();
    expect(startEngineJob(createEngineCoordinator('error'), 'plate')).toBeNull();
  });
});
