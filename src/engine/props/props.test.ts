/**
 * Reference-value tests for the CoolProp WASM PropsAPI backend.
 * Loads the REAL WASM binary (node path: resolved next to coolprop.js).
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { getProps } from './index';
import { PropsError, type PropsAPI } from './api';

let api: PropsAPI;

beforeAll(async () => {
  api = await getProps();
}, 120_000);

describe('getProps', () => {
  it('is a singleton', async () => {
    const again = await getProps();
    expect(again).toBe(api);
  });
});

describe('reference values', () => {
  it('R290 dew T at 101325 Pa = 231.04 K ± 0.3 (propane NBP −42.1 °C)', () => {
    expect(api.TdewAtP('R290', 101325)).toBeGreaterThan(231.04 - 0.3);
    expect(api.TdewAtP('R290', 101325)).toBeLessThan(231.04 + 0.3);
  });

  it('R744 Pcrit = 7.3773e6 Pa ± 2e4', () => {
    expect(Math.abs(api.Pcrit('R744') - 7.3773e6)).toBeLessThanOrEqual(2e4);
  });

  it('R134a hVap − hLiq at 273.15 K saturation = 198.6e3 J/kg ± 3e3', () => {
    const P = api.PdewAtT('R134a', 273.15);
    const hfg = api.props('H', 'P', P, 'Q', 1, 'R134a') - api.props('H', 'P', P, 'Q', 0, 'R134a');
    expect(Math.abs(hfg - 198.6e3)).toBeLessThanOrEqual(3e3);
  });

  it('R23 dew T at 101325 Pa = 191.1 K ± 0.5', () => {
    expect(Math.abs(api.TdewAtP('R23', 101325) - 191.1)).toBeLessThanOrEqual(0.5);
  });

  it('R717 dew T at 101325 Pa = 239.8 K ± 0.5', () => {
    expect(Math.abs(api.TdewAtP('R717', 101325) - 239.8)).toBeLessThanOrEqual(0.5);
  });
});

describe('blend glide', () => {
  it('R507A is a near-azeotrope: |Tdew − Tbubble| at 1e5 Pa < 0.3 K', () => {
    const glide = Math.abs(api.TdewAtP('R507A', 1e5) - api.TbubbleAtP('R507A', 1e5));
    expect(glide).toBeLessThan(0.3);
  });

  it('R404A glide at 1e5 Pa between 0.2 and 1.5 K', () => {
    const glide = api.TdewAtP('R404A', 1e5) - api.TbubbleAtP('R404A', 1e5);
    expect(glide).toBeGreaterThan(0.2);
    expect(glide).toBeLessThan(1.5);
  });
});

describe('every curated fluid', () => {
  it('fluids() is a non-empty curated list', () => {
    const list = api.fluids();
    expect(list.length).toBeGreaterThanOrEqual(10);
    for (const f of list) {
      expect(f.name.length).toBeGreaterThan(0);
      expect(f.label.length).toBeGreaterThan(0);
    }
  });

  it(
    'TdewAtP(1.5e5) finite; dome monotonic in P, finite arrays, sane critical point',
    () => {
      for (const f of api.fluids()) {
        const Tdew = api.TdewAtP(f.name, 1.5e5);
        expect(Number.isFinite(Tdew), `${f.name} TdewAtP(1.5e5)`).toBe(true);
        expect(Tdew).toBeGreaterThan(80);
        expect(Tdew).toBeLessThan(350);

        const dome = api.saturationDome(f.name);
        expect(dome.fluid).toBe(f.name);
        // sane critical point (covers R1150 Tcrit 282 K up to R717 Tcrit 406 K)
        expect(dome.Tcrit).toBeGreaterThan(250);
        expect(dome.Tcrit).toBeLessThan(450);
        expect(dome.Pcrit).toBeGreaterThan(2e6);
        expect(dome.Pcrit).toBeLessThan(13e6);

        const m = dome.P.length;
        expect(m, `${f.name} dome points`).toBeGreaterThanOrEqual(30);
        expect(dome.Tbubble.length).toBe(m);
        expect(dome.Tdew.length).toBe(m);
        expect(dome.hLiq.length).toBe(m);
        expect(dome.hVap.length).toBe(m);

        for (let i = 0; i < m; i++) {
          for (const [arr, label] of [
            [dome.P, 'P'],
            [dome.Tbubble, 'Tbubble'],
            [dome.Tdew, 'Tdew'],
            [dome.hLiq, 'hLiq'],
            [dome.hVap, 'hVap'],
          ] as const) {
            expect(Number.isFinite(arr[i]), `${f.name} ${label}[${i}]`).toBe(true);
          }
          if (i > 0) {
            expect(dome.P[i], `${f.name} P monotonic at ${i}`).toBeGreaterThan(dome.P[i - 1]);
          }
          expect(dome.Tdew[i], `${f.name} Tdew>=Tbubble-eps at ${i}`).toBeGreaterThanOrEqual(
            dome.Tbubble[i] - 1e-6,
          );
          expect(dome.hVap[i], `${f.name} hVap>hLiq at ${i}`).toBeGreaterThan(dome.hLiq[i]);
        }
        // top of the dome reaches near the critical pressure
        expect(dome.P[m - 1]).toBeGreaterThan(0.9 * dome.Pcrit);
        expect(dome.P[m - 1]).toBeLessThan(dome.Pcrit);

        // Tmin/Pmin are usable lower bounds
        const Tmin = api.Tmin(f.name);
        const Pmin = api.Pmin(f.name);
        expect(Number.isFinite(Tmin)).toBe(true);
        expect(Number.isFinite(Pmin)).toBe(true);
        expect(Tmin).toBeGreaterThan(0);
        expect(Tmin).toBeLessThan(dome.Tcrit);
        expect(Pmin).toBeGreaterThan(0);
        expect(Pmin).toBeLessThan(dome.Pcrit);
      }
    },
    180_000,
  );

  it('saturationDome results are cached per fluid+n', () => {
    const a = api.saturationDome('R290');
    const b = api.saturationDome('R290');
    expect(b).toBe(a);
    const c = api.saturationDome('R290', 20);
    expect(c).not.toBe(a);
    expect(c.P.length).toBeGreaterThanOrEqual(10);
  });
});

describe('error handling', () => {
  it('props() throws PropsError with a non-empty message for garbage input (T = 5000 K)', () => {
    let caught: unknown = null;
    try {
      api.props('P', 'T', 5000, 'Q', 1, 'R134a');
    } catch (err) {
      caught = err;
    }
    expect(caught).toBeInstanceOf(PropsError);
    const pe = caught as PropsError;
    expect(pe.message.length).toBeGreaterThan(0);
    expect(pe.call).toContain('PropsSI');
  });

  it('props() throws PropsError for negative pressure', () => {
    expect(() => api.props('T', 'P', -5, 'Q', 1, 'R290')).toThrow(PropsError);
  });

  it('props() throws PropsError for an unknown fluid, message names the fluid', () => {
    let caught: unknown = null;
    try {
      api.props('T', 'P', 101325, 'Q', 1, 'NOTAFLUID');
    } catch (err) {
      caught = err;
    }
    expect(caught).toBeInstanceOf(PropsError);
    expect((caught as PropsError).message).toContain('NOTAFLUID');
  });

  it('props() throws PropsError for an invalid output key', () => {
    expect(() => api.props('ZZZ', 'P', 101325, 'Q', 1, 'R290')).toThrow(PropsError);
  });

  it('valid calls still succeed after failures (error state does not stick)', () => {
    expect(() => api.props('T', 'P', -5, 'Q', 1, 'R290')).toThrow(PropsError);
    const T = api.TdewAtP('R290', 101325);
    expect(Number.isFinite(T)).toBe(true);
  });
});
