import { describe, expect, it } from 'vitest';
import type { LoopResult, StatePoint } from '../types';
import { analyzeLoopEnergy } from './resultAnalysis';

const point = (id: string, h: number): StatePoint => ({
  id,
  label: id,
  P: 1e5,
  T: 300,
  h,
  s: 0,
  rho: 1,
  quality: null,
});

function loop(overrides: Partial<LoopResult> = {}): LoopResult {
  return {
    loopId: 'L',
    refrigerant: 'R134a',
    Pe: 2e5,
    Pc: 10e5,
    Te: 270,
    Tc: 315,
    massFlow: 1,
    Qevap: 150,
    Qcond: 200,
    Wcomp: 60,
    COP: 2.5,
    pressureRatio: 5,
    dischargeT: 350,
    suctionSuperheat: 5,
    subcooling: 3,
    statePoints: [point('1', 400), point('2', 450), point('4', 250)],
    warnings: [],
    ...overrides,
  };
}

describe('analyzeLoopEnergy', () => {
  it('reconstructs the no-suction-heat first-law balance', () => {
    const out = analyzeLoopEnergy(loop());
    expect(out).toEqual({
      available: true,
      gasWork: 50,
      suctionHeatGain: 0,
      accountedInput: 200,
      closurePct: 0,
    });
  });

  it('accounts explicitly for suction-line heat gain', () => {
    const out = analyzeLoopEnergy(
      loop({
        Qcond: 250,
        statePoints: [point('1', 450), point('2', 500), point('4', 250)],
      }),
    );
    expect(out.gasWork).toBe(50);
    expect(out.suctionHeatGain).toBe(50);
    expect(out.accountedInput).toBe(250);
    expect(out.closurePct).toBe(0);
  });

  it('does not manufacture a green closure when required evidence is missing', () => {
    const out = analyzeLoopEnergy(
      loop({ statePoints: [point('1', 400), point('2', 450)] }),
    );
    expect(out.available).toBe(false);
    expect(Number.isNaN(out.gasWork)).toBe(true);
    expect(Number.isNaN(out.suctionHeatGain)).toBe(true);
    expect(Number.isNaN(out.accountedInput)).toBe(true);
    expect(Number.isNaN(out.closurePct)).toBe(true);
  });

  it('keeps derived terms available but leaves closure unavailable at zero Qcond', () => {
    const out = analyzeLoopEnergy(loop({ Qcond: 0 }));
    expect(out.available).toBe(true);
    expect(out.gasWork).toBe(50);
    expect(Number.isNaN(out.closurePct)).toBe(true);
  });

  it('fails closed on non-finite inputs and derived overflow', () => {
    expect(analyzeLoopEnergy(loop({ massFlow: Number.NaN })).available).toBe(false);
    expect(
      analyzeLoopEnergy(
        loop({
          massFlow: Number.MAX_VALUE,
          statePoints: [point('1', -Number.MAX_VALUE), point('2', Number.MAX_VALUE), point('4', 0)],
        }),
      ).available,
    ).toBe(false);
  });
});
