import { describe, expect, it } from 'vitest';
import type { LoopResult } from '../types';
import { floodedFromLoop } from './poolMapping';

const loop = {
  refrigerant: 'R134a',
  Pe: 250_000,
  massFlow: 0.02,
  charge: {
    items: [
      { segment: 'evaporator', mass: 0.01 },
      { segment: 'suction', mass: 0.02 },
      { segment: 'condenser', mass: 0.03 },
    ],
  },
} as LoopResult;

describe('coupled pool mapping', () => {
  it('keeps chargeInverse absent unless a positive commanded charge and loop charge are supplied', () => {
    const flooded = floodedFromLoop(loop, undefined);

    expect(flooded).toEqual({ refrigerant: 'R134a', pressure: 250_000 });
    expect('chargeInverse' in flooded).toBe(false);
  });

  it('maps only the external inventory when chargeInverse is requested', () => {
    expect(floodedFromLoop(loop, 0.5)).toEqual({
      refrigerant: 'R134a',
      pressure: 250_000,
      chargeInverse: {
        commandedKg: 0.5,
        externalInventoryKg: 0.05,
        mdotTotal: 0.02,
      },
    });
  });
});
