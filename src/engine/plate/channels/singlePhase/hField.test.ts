/**
 * E7β single-phase h-field tests — h = singlePhaseNu(Re, Pr)·k/Dh at the local liquid state,
 * checked against the shipped correlation directly (laminar 4.36 and Gnielinski turbulent), plus
 * the Tf echo. Pure (no WASM).
 */
import { describe, expect, it } from 'vitest';
import { singlePhaseNu } from '../correlations';
import type { ChannelBins } from '../geodesic';
import { makeLiquidInterp } from './liquidTable';
import type { SinglePhaseMarchResult } from './march';
import { evaluateSinglePhaseHField, type SinglePhaseFieldPack } from './hField';
import { fixtureTable } from './liquidTable.test';

function bins2(Dh: number): ChannelBins {
  const mk = (v: number) => Float64Array.from([v, v]);
  return {
    nBins: 2,
    ds: 0.005,
    L: 0.01,
    sOfCell: new Float64Array(0),
    binOfCell: new Int16Array(0),
    binOfFace: Int16Array.from([0, 1]),
    A: mk(2e-5),
    Pw: mk((4 * 2e-5) / Dh),
    Dh: mk(Dh),
    volume: 0.01 * 2e-5,
    avgDh: Dh,
    branched: false,
  };
}

describe('evaluateSinglePhaseHField', () => {
  it('h = singlePhaseNu(Re,Pr)·k/Dh at the local state (laminar + turbulent bins)', () => {
    const Dh = 0.004;
    const interp = makeLiquidInterp(fixtureTable());
    const T0 = 300;
    const st = interp.atT(T0); // mu 1e-3, k 0.6, cp 4180
    const Pr = (st.cp * st.mu) / st.k;
    const G = Float64Array.from([100, 1e5]); // Re = 400 (laminar), 4e5 (turbulent)

    const march = {
      P: Float64Array.from([3e5, 3e5]),
      h: Float64Array.from([interp.hAtT(T0), interp.hAtT(T0)]),
      T: Float64Array.from([T0, T0]),
      G,
      dTdiag: new Float64Array(2),
      exit: { P: 3e5, h: interp.hAtT(T0), T: T0 },
      dP: 0,
      charge: 0,
      pressureFloored: false,
    } satisfies SinglePhaseMarchResult;

    const pack: SinglePhaseFieldPack = {
      bins: bins2(Dh),
      march,
      faceSolidCell: Int32Array.from([10, 20]),
      binOfFace: Int16Array.from([0, 1]),
    };
    const res = evaluateSinglePhaseHField([pack], { interp });
    const ch = res.channels[0];

    for (let f = 0; f < 2; f++) {
      const Re = (G[f] * Dh) / st.mu;
      const expected = (singlePhaseNu(Re, Pr) * st.k) / Dh;
      expect(ch.h[f]).toBeCloseTo(expected, 9);
      expect(ch.Tf[f]).toBe(T0);
    }
    // Laminar bin uses the fully-developed Nu = 4.36 (the recorded fidelity limitation).
    expect(ch.h[0]).toBeCloseTo((4.36 * st.k) / Dh, 9);
    // Per-bin mean equals the single face in each bin.
    expect(ch.hBinMean[0]).toBeCloseTo(ch.h[0], 12);
    expect(ch.hBinMean[1]).toBeCloseTo(ch.h[1], 12);
  });

  it('byte-deterministic repeat', () => {
    const interp = makeLiquidInterp(fixtureTable());
    const march = {
      P: Float64Array.from([3e5, 3e5]),
      h: Float64Array.from([interp.hAtT(300), interp.hAtT(310)]),
      T: Float64Array.from([300, 310]),
      G: Float64Array.from([500, 2000]),
      dTdiag: new Float64Array(2),
      exit: { P: 3e5, h: interp.hAtT(310), T: 310 },
      dP: 0,
      charge: 0,
      pressureFloored: false,
    } satisfies SinglePhaseMarchResult;
    const pack: SinglePhaseFieldPack = {
      bins: bins2(0.004),
      march,
      faceSolidCell: Int32Array.from([10, 20]),
      binOfFace: Int16Array.from([0, 1]),
    };
    const a = evaluateSinglePhaseHField([pack], { interp });
    const b = evaluateSinglePhaseHField([pack], { interp });
    expect(Array.from(a.channels[0].h)).toEqual(Array.from(b.channels[0].h));
  });
});
