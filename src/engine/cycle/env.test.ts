import { describe, expect, it } from 'vitest';
import type { LoopResult, SystemResult } from '../types';
import { decorateAmbient, dewPointK } from './env';

const C0 = 273.15;

function okResult(loops: Partial<LoopResult>[]): SystemResult {
  return {
    ok: true,
    loops: loops.map((l, i) => ({
      loopId: l.loopId ?? `loop-${i}`,
      refrigerant: 'R290',
      Pe: 1e5,
      Pc: 1e6,
      Te: l.Te ?? 250,
      Tc: 300,
      massFlow: 1e-3,
      Qevap: 400,
      Qcond: 500,
      Wcomp: 100,
      COP: 4,
      pressureRatio: 10,
      dischargeT: 350,
      suctionSuperheat: 5,
      subcooling: 3,
      statePoints: l.statePoints ?? [],
      warnings: [],
    })),
    netCapacity: 400,
    systemCOP: 4,
    iterations: 1,
    residual: 0,
    warnings: [],
  };
}

describe('dewPointK (Magnus, Sonntag coefficients)', () => {
  it('matches the textbook value at 25 °C / 50 % RH (≈13.86 °C)', () => {
    expect(dewPointK(25 + C0, 0.5) - C0).toBeCloseTo(13.86, 1);
  });

  it('returns T at saturation (RH = 1)', () => {
    expect(dewPointK(20 + C0, 1)).toBeCloseTo(20 + C0, 6);
  });

  it('is strictly increasing in RH and stays finite at tiny RH', () => {
    const t = 22 + C0;
    const points = [1e-6, 0.1, 0.4, 0.7, 1].map((rh) => dewPointK(t, rh));
    for (const p of points) expect(Number.isFinite(p)).toBe(true);
    for (let i = 1; i < points.length; i++) expect(points[i]).toBeGreaterThan(points[i - 1]);
  });
});

describe('decorateAmbient', () => {
  it('echoes ambient without dew point or warnings when RH is absent', () => {
    const r = decorateAmbient({ T: 298.15 }, okResult([{ Te: 200 }]));
    expect(r.ambient).toEqual({ T: 298.15 });
    expect(r.warnings).toHaveLength(0);
  });

  it('flags FROST_RISK when the cold surface is below dew point and 0 °C', () => {
    const r = decorateAmbient({ T: 298.15, relHumidity: 0.5 }, okResult([{ Te: 230 }]));
    expect(r.ambient?.dewPoint).toBeDefined();
    expect(r.warnings.map((w) => w.code)).toEqual(['FROST_RISK']);
    expect(r.warnings[0].message).toContain('dew point');
  });

  it('flags CONDENSATION_RISK (not frost) between 0 °C and the dew point', () => {
    const r = decorateAmbient(
      { T: 298.15, relHumidity: 0.6 }, // dew ≈ 16.7 °C
      okResult([{ Te: 5 + C0 }]),
    );
    expect(r.warnings.map((w) => w.code)).toEqual(['CONDENSATION_RISK']);
  });

  it('stays silent when surfaces are warmer than the dew point', () => {
    const r = decorateAmbient({ T: 298.15, relHumidity: 0.3 }, okResult([{ Te: 20 + C0 }]));
    expect(r.warnings).toHaveLength(0);
  });

  it('uses the colder of Te and state-point 1 as the exposed surface', () => {
    const r = decorateAmbient(
      { T: 298.15, relHumidity: 0.5 },
      okResult([
        {
          Te: 290, // above dew point on its own
          statePoints: [
            { id: '1', label: 's', P: 1e5, T: 260, h: 0, s: 0, rho: 1, quality: null },
          ],
        },
      ]),
    );
    expect(r.warnings.map((w) => w.code)).toEqual(['FROST_RISK']);
  });

  it('warns once per affected loop in a cascade', () => {
    const r = decorateAmbient(
      { T: 298.15, relHumidity: 0.5 },
      okResult([{ Te: 220, loopId: 'low' }, { Te: 240, loopId: 'high' }]),
    );
    expect(r.warnings).toHaveLength(2);
    expect(r.warnings[0].message).toContain("'low'");
    expect(r.warnings[1].message).toContain("'high'");
  });

  it('never touches error results', () => {
    const err: SystemResult = { ...okResult([]), ok: false, error: 'x' };
    const r = decorateAmbient({ T: 298.15, relHumidity: 0.5 }, err);
    expect(r.ambient).toBeUndefined();
    expect(r.warnings).toHaveLength(0);
  });
});
