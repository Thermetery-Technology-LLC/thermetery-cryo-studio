/**
 * E7ζ supercritical h-field tests (pure — synthetic spike table, no WASM).
 *
 *  - the Re ≥ 4000 turbulent Jackson path vs the Re < 4000 laminar fallback (+ lowRe/reMin flags);
 *  - the CLAMP-CONSISTENCY regression: a wall temperature far above the tabulated band must
 *    evaluate the Jackson closure at the CLAMPED wall state (finite band-edge h), NOT collapse
 *    c̄p → 0 — the raw-T_w/clamped-h_w inconsistency that produced a spurious ~5000 K hot fixed
 *    point in the outer loop (found at ζ.1; the fix is hField.ts's T_w clamp).
 */
import { describe, expect, it } from 'vitest';
import { buildSupercriticalPropTable, makeSupercriticalInterp } from './propTable';
import { evaluateSupercriticalHField, type SupercriticalFieldPack } from './hField';
import type { SupercriticalMarchResult } from './march';
import type { PropsAPI } from '../../../props/api';

/** Same synthetic Gaussian-spike PropsAPI as propTable.test.ts (kept local — test files stay leaf). */
function spikeProps(Tpc0 = 307.8, w = 0.4, cpBase = 4000, cpPeak = 36000): PropsAPI {
  const cpAt = (T: number) => cpBase + (cpPeak - cpBase) * Math.exp(-((T - Tpc0) ** 2) / (2 * w * w));
  const hAt = (T: number) => {
    const lo = 300;
    const N = 2000;
    let acc = 0;
    let prev = cpAt(lo);
    for (let i = 1; i <= N; i++) {
      const t = lo + ((T - lo) * i) / N;
      const c = cpAt(t);
      acc += 0.5 * (c + prev) * ((T - lo) / N);
      prev = c;
    }
    return acc;
  };
  const api = {
    props(output: string, n1: string, v1: number, _n2: string, _v2: number, _fluid: string): number {
      const T = n1 === 'T' ? v1 : 300;
      switch (output) {
        case 'C':
          return cpAt(T);
        case 'H':
          return hAt(T);
        case 'D':
          return Math.max(60, 600 - 8 * (T - 300));
        case 'V':
          return 4e-5;
        case 'L':
          return 0.07;
        default:
          return 0;
      }
    },
    Pcrit(_fluid: string): number {
      return 7.3773e6;
    },
  } as Partial<PropsAPI>;
  return api as PropsAPI;
}

/** One-bin, one-face pack at a prescribed bulk state and wall temperature. */
function onePack(interp: ReturnType<typeof makeSupercriticalInterp>, G: number, Dh: number, Tb: number, Tw: number): SupercriticalFieldPack {
  const hb = interp.hAtT(Tb);
  const march = {
    P: Float64Array.from([8e6]),
    h: Float64Array.from([hb]),
    T: Float64Array.from([Tb]),
    G: Float64Array.from([G]),
    dTdiag: Float64Array.from([0]),
    exit: { P: 8e6, h: hb, T: Tb },
    dP: 0,
    charge: 0,
    Tmin: Tb,
    Tmax: Tb,
    dPacc: 0,
    pressureFloored: false,
  } as SupercriticalMarchResult;
  return {
    bins: { nBins: 1, ds: 0.01, L: 0.01, volume: 1e-8, avgDh: Dh, A: Float64Array.from([1e-6]), Dh: Float64Array.from([Dh]), binOfFace: Int16Array.from([0]), binOfCell: Int16Array.from([0]), branched: false } as never,
    march,
    faceSolidCell: Int32Array.from([0]),
    binOfFace: Int16Array.from([0]),
    wallT: Float64Array.from([Tw]),
  };
}

function table() {
  const { table: t } = buildSupercriticalPropTable(spikeProps(), 'R744', 300, 360, 8e6, 24);
  if (!t) throw new Error('no table');
  return t;
}

describe('evaluateSupercriticalHField — turbulent vs laminar dispatch', () => {
  it('Re ≥ 4000 takes Jackson; Re < 4000 takes singlePhaseNu and flags lowRe/reMin', () => {
    const t = table();
    const interp = makeSupercriticalInterp(t);
    // mu = 4e-5 ⇒ Re = G·Dh/mu. G=400, Dh=1e-3 ⇒ Re=10000 (turbulent); G=100 ⇒ Re=2500 (laminar).
    const turb = evaluateSupercriticalHField([onePack(interp, 400, 1e-3, 306, 312)], { interp, Tpc: t.Tpc });
    expect(turb.lowRe).toBe(false);
    expect(turb.channels[0].h[0]).toBeGreaterThan(0);

    const lam = evaluateSupercriticalHField([onePack(interp, 100, 1e-3, 306, 312)], { interp, Tpc: t.Tpc });
    expect(lam.lowRe).toBe(true);
    expect(lam.reMin).toBeCloseTo(2500, 0);
    // Laminar h = Nu(2500, Pr)·k/Dh is far below the turbulent Jackson h.
    expect(lam.channels[0].h[0]).toBeLessThan(turb.channels[0].h[0]);
  });
});

describe('CLAMP-CONSISTENCY regression (the spurious hot-fixed-point collapse)', () => {
  it('a wall far above the band evaluates at the clamped wall state — h does NOT collapse to ~0', () => {
    const t = table(); // band [300, 360]
    const interp = makeSupercriticalInterp(t);
    const Tpc = t.Tpc;

    // In-band reference: wall at the band top (360 K).
    const ref = evaluateSupercriticalHField([onePack(interp, 400, 1e-3, 306, 360)], { interp, Tpc });
    const hRef = ref.channels[0].h[0];
    expect(hRef).toBeGreaterThan(0);

    // Runaway wall: 2000 K, far outside the band. With the raw-T_w bug this gave
    // c̄p = (h(360) − h(306))/(2000 − 306) ≈ h-span/1694 → ~0 ⇒ h → ~0 (the collapse).
    // With the clamp-consistent closure it must EQUAL the band-top evaluation exactly.
    const hot = evaluateSupercriticalHField([onePack(interp, 400, 1e-3, 306, 2000)], { interp, Tpc });
    const hHot = hot.channels[0].h[0];
    expect(hHot).toBe(hRef);

    // And the sticky honesty flag fired (the SC_PROPS_RANGE info signal upstream).
    expect(interp.clampedHigh).toBe(true);
  });

  it('quantifies the collapse the fix prevents: raw-T_w c̄p would be ~30× smaller', () => {
    const t = table();
    const interp = makeSupercriticalInterp(t);
    const hSpan = interp.hAtT(360) - interp.hAtT(306);
    const cpbarClamped = hSpan / (360 - 306); // what the fixed closure uses
    const cpbarRaw = hSpan / (2000 - 306); // what the bug used
    expect(cpbarClamped / cpbarRaw).toBeGreaterThan(30); // ≈ 1694/54 ≈ 31×
  });
});
