import { describe, expect, it } from 'vitest';
import type { LineDrops, SystemResult } from '../../../engine/types';
import { chargeTotalLabel, lineDropChips, stageLabels } from './hudFormat';

function makeResult(loopCount: 1 | 2): SystemResult {
  const loops = Array.from({ length: loopCount }, (_, i) => ({
    loopId: `c-${i}`,
    refrigerant: 'R290',
    Pe: 5e5,
    Pc: 12e5,
    Te: 250,
    Tc: 310,
    massFlow: 0.02,
    Qevap: 1000,
    Qcond: 1300,
    Wcomp: 300,
    COP: 3.3,
    pressureRatio: 2.4,
    dischargeT: 350,
    suctionSuperheat: 5,
    subcooling: 2,
    statePoints: [],
    warnings: [],
  }));
  return {
    ok: true,
    loops,
    netCapacity: 1000,
    systemCOP: 3.3,
    iterations: 10,
    residual: 1e-8,
    warnings: [],
  } as SystemResult;
}

describe('stageLabels', () => {
  it('labels a single loop plainly', () => {
    expect(stageLabels(makeResult(1))).toEqual(['Loop']);
  });

  it('labels a cascade as Low/High stage', () => {
    expect(stageLabels(makeResult(2))).toEqual(['Low stage', 'High stage']);
  });
});

describe('lineDropChips', () => {
  it('returns no chips when lineDrops is absent (v1 designs)', () => {
    expect(lineDropChips(undefined)).toEqual([]);
  });

  it('omits zero-valued segments and formats Pa as kPa', () => {
    const drops: LineDrops = { suction: 12_340, discharge: 0, liquid: 5_000, twoPhase: 0 };
    const chips = lineDropChips(drops);
    expect(chips.map((c) => c.key)).toEqual(['suction', 'liquid']);
    expect(chips[0].value).toBe('12.3 kPa');
    expect(chips[1].value).toBe('5 kPa');
  });

  it('preserves segment order suction/discharge/liquid/twoPhase', () => {
    const drops: LineDrops = { suction: 1, discharge: 2, liquid: 3, twoPhase: 4 };
    const chips = lineDropChips(drops);
    expect(chips.map((c) => c.key)).toEqual(['suction', 'discharge', 'liquid', 'twoPhase']);
  });
});

describe('chargeTotalLabel', () => {
  it('returns undefined when no charge data present', () => {
    expect(chargeTotalLabel(undefined)).toBeUndefined();
  });

  it('formats sub-kilogram charge in grams', () => {
    expect(chargeTotalLabel({ total: 0.45 })).toBe('450 g');
  });

  it('formats kilogram-scale charge in kg', () => {
    expect(chargeTotalLabel({ total: 2.156 })).toBe('2.16 kg');
  });
});
