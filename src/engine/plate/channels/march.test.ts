/**
 * M8.1 march tests — synthetic constant-property tables make every anchor
 * analytic. Pure (no WASM).
 */
import { describe, expect, it } from 'vitest';
import { singlePhaseDP } from '../../cycle/lineLoss';
import type { ChannelBins } from './geodesic';
import { marchChannel, type MarchInput } from './march';
import type { SatInterp, SatSample } from './satTable';

/** Constant-property fake sample (R134a-ish magnitudes, exactly representable). */
const BASE: SatSample = {
  Tbubble: 250,
  Tdew: 250,
  hF: 200_000,
  hG: 400_000,
  hfg: 200_000,
  rhoF: 1200,
  rhoG: 10,
  muF: 2e-4,
  muG: 1e-5,
  kF: 0.09,
  kG: 0.012,
  cpF: 1400,
  cpG: 900,
  sigma: 0.01,
};

/** Fake interp: constant properties, optionally P-dependent saturation T. */
function fakeInterp(tSlopePerPa = 0, pRef = 300_000): SatInterp {
  return {
    at(P: number): SatSample {
      const T = 250 + tSlopePerPa * (P - pRef);
      return { ...BASE, Tbubble: T, Tdew: T };
    },
    clampedLow: false,
    clampedHigh: false,
  };
}

/** Uniform straight-channel bins: only nBins/ds/A/Pw/Dh are used by the march. */
function uniformBins(nBins: number, ds: number, A: number, Dh: number): ChannelBins {
  const mk = (v: number) => {
    const a = new Float64Array(nBins);
    a.fill(v);
    return a;
  };
  return {
    nBins,
    ds,
    L: nBins * ds,
    sOfCell: new Float64Array(0),
    binOfCell: new Int16Array(0),
    binOfFace: new Int16Array(0),
    A: mk(A),
    Pw: mk((4 * A) / Dh),
    Dh: mk(Dh),
    volume: nBins * ds * A,
    avgDh: Dh,
    branched: false,
  };
}

const A0 = 2e-5; // 5×4 mm
const DH0 = 4 * A0 / 0.018;

function baseInput(over: Partial<MarchInput> = {}): MarchInput {
  const bins = uniformBins(20, 0.005, A0, DH0);
  return {
    mdot: 0.01,
    bins,
    inletP: 300_000,
    inletH: 240_000, // x = 0.2
    Q: new Float64Array(bins.nBins).fill(10),
    interp: fakeInterp(),
    pFloor: 50_000,
    ...over,
  };
}

describe('marchChannel', () => {
  it('energy invariant: mdot·(h_out − h_in) = ΣQ to 1e-12; h and x exactly linear', () => {
    const inp = baseInput();
    const r = marchChannel(inp);
    const sumQ = 20 * 10;
    const lhs = inp.mdot * (r.exit.h - inp.inletH);
    expect(Math.abs(lhs - sumQ) / sumQ).toBeLessThan(1e-12);
    for (let j = 0; j < 20; j++) {
      expect(r.h[j]).toBe(240_000 + j * (10 / 0.01)); // exact fp sums at these magnitudes
    }
    // x linear ⇒ vanishing second differences (constant hF/hfg fake).
    for (let j = 2; j < 20; j++) {
      expect(Math.abs(r.x[j] - 2 * r.x[j - 1] + r.x[j - 2])).toBeLessThan(1e-12);
    }
  });

  it('all-liquid, Q=0: ΣΔP_bins equals one-shot Churchill over the full length; charge = ρF·V', () => {
    const inp = baseInput({
      inletH: 200_000 - 1400 * 5, // 5 K subcooled
      Q: new Float64Array(20), // adiabatic
    });
    const r = marchChannel(inp);
    // Same Re/f every bin ⇒ dP is linear in length: 20 bins of ds ≡ one call at 20·ds.
    const oneShot = singlePhaseDP(
      inp.mdot,
      { length: 20 * 0.005, innerDiameter: DH0, bendCount: 0 },
      BASE.rhoF,
      BASE.muF,
    );
    expect(Math.abs(r.dP - oneShot) / oneShot).toBeLessThan(1e-9);
    expect(r.pressureFloored).toBe(false);
    // Constant A + constant density ⇒ zero acceleration term contributed.
    const vol = 20 * 0.005 * A0;
    expect(r.charge).toBeCloseTo(BASE.rhoF * vol, 12);
    // Subcooled fluid temperature: Tbubble − (hF−h)/cpF = 250 − 5.
    expect(r.Tf[0]).toBeCloseTo(245, 10);
  });

  it('two-phase: P strictly decreasing and local Tsat follows it down (glide-free fake)', () => {
    const inp = baseInput({ Q: new Float64Array(20), interp: fakeInterp(1e-4) });
    const r = marchChannel(inp);
    for (let j = 1; j < 20; j++) {
      expect(r.P[j]).toBeLessThan(r.P[j - 1]);
      expect(r.Tf[j]).toBeLessThan(r.Tf[j - 1]); // Tsat(P) drops with P
    }
    // Adiabatic + P-independent hF/hfg in the fake ⇒ x constant.
    expect(r.x[19]).toBeCloseTo(r.x[0], 12);
  });

  it('charge ordering: liquid > two-phase > vapor for the same geometry', () => {
    const qz = new Float64Array(20);
    const liquid = marchChannel(baseInput({ inletH: 190_000, Q: qz })).charge;
    const twoPhase = marchChannel(baseInput({ inletH: 240_000, Q: qz })).charge;
    const vapor = marchChannel(baseInput({ inletH: 410_000, Q: qz })).charge;
    expect(liquid).toBeGreaterThan(twoPhase);
    expect(twoPhase).toBeGreaterThan(vapor);
  });

  it('pressure floor: clamps, flags, stays finite, never NaN', () => {
    const bins = uniformBins(20, 0.005, 1e-8, 1e-4); // absurdly tight channel
    const r = marchChannel(baseInput({ bins, mdot: 0.05 }));
    expect(r.pressureFloored).toBe(true);
    for (let j = 0; j < 20; j++) {
      expect(r.P[j]).toBeGreaterThanOrEqual(50_000);
      expect(Number.isFinite(r.h[j])).toBe(true);
      expect(Number.isFinite(r.Tf[j])).toBe(true);
    }
    expect(Number.isFinite(r.exit.P)).toBe(true);
  });

  it('superheated exit reports quality null + positive superheat', () => {
    const inp = baseInput({ inletH: 390_000, Q: new Float64Array(20).fill(20) }); // +40 kJ/kg total
    const r = marchChannel(inp);
    expect(r.exit.quality).toBeNull();
    expect(r.exit.superheat).toBeGreaterThan(0);
    // (430000 − 400000)/900 ≈ 33.3 K at the exit sample (constant-prop fake).
    expect(r.exit.superheat).toBeCloseTo((390_000 + 40_000 - 400_000) / 900, 6);
  });

  it('byte-deterministic repeat', () => {
    const a = marchChannel(baseInput());
    const b = marchChannel(baseInput());
    expect(Array.from(a.P)).toEqual(Array.from(b.P));
    expect(Array.from(a.h)).toEqual(Array.from(b.h));
    expect(Object.is(a.dP, b.dP)).toBe(true);
    expect(Object.is(a.charge, b.charge)).toBe(true);
  });
});
