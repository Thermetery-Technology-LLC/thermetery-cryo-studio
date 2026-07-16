/**
 * E7β single-phase march tests — the sensible-enthalpy march against hand-computed enthalpy
 * chains (review physics#8). A constant-cp fixture table makes T(h) exact; a cp(T)-varying table
 * demonstrates that `dT = q/(ṁ·cp)` is a DIAGNOSTIC that diverges from the enthalpy state update.
 * Pure (no WASM).
 */
import { describe, expect, it } from 'vitest';
import { singlePhaseDP } from '../../../cycle/lineLoss';
import type { ChannelBins } from '../geodesic';
import { makeLiquidInterp } from './liquidTable';
import { marchSinglePhaseChannel, type SinglePhaseMarchInput } from './march';
import { fixtureTable } from './liquidTable.test';

/** Uniform straight-channel bins: only nBins/ds/A/Dh are read by the march. */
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

const A0 = 2e-5;
const DH0 = (4 * A0) / 0.018;

function baseInput(over: Partial<SinglePhaseMarchInput> = {}): SinglePhaseMarchInput {
  const bins = uniformBins(20, 0.005, A0, DH0);
  const interp = makeLiquidInterp(fixtureTable());
  return {
    mdot: 0.01,
    bins,
    inletP: 300_000,
    inletH: interp.hAtT(300), // 300 K inlet
    Q: new Float64Array(bins.nBins).fill(10),
    interp,
    pFloor: 150_000,
    ...over,
  };
}

describe('marchSinglePhaseChannel', () => {
  it('energy invariant: ṁ·(h_out − h_in) = ΣQ to 1e-12; h[j] exactly linear', () => {
    const inp = baseInput();
    const r = marchSinglePhaseChannel(inp);
    const sumQ = 20 * 10;
    const lhs = inp.mdot * (r.exit.h - inp.inletH);
    expect(Math.abs(lhs - sumQ) / sumQ).toBeLessThan(1e-12);
    for (let j = 0; j < 20; j++) expect(r.h[j]).toBe(inp.inletH + j * (10 / 0.01));
  });

  it('resolves local T from enthalpy: constant-cp ⇒ T[j] = 290 + h[j]/4180', () => {
    const inp = baseInput();
    const r = marchSinglePhaseChannel(inp);
    for (let j = 0; j < 20; j++) expect(r.T[j]).toBeCloseTo(290 + r.h[j] / 4180, 6);
    // Exit T after +ΣQ/ṁ = +20000 J/kg over cp 4180 ⇒ +4.785 K above the 300 K inlet.
    expect(r.exit.T).toBeCloseTo(300 + 20000 / 4180, 6);
  });

  it('dTdiag is a DIAGNOSTIC: agrees with the enthalpy T-rise for constant cp, diverges for cp(T)', () => {
    // Duty sized so the ~38 K rise stays INSIDE the table band [290, 360] K (no clamping) while
    // the cp variation is still significant.
    const Q = new Float64Array(20).fill(80); // ΣQ = 1600 W ⇒ ~38 K rise at ṁ = 0.01
    const constInp = baseInput({ Q });
    const rc = marchSinglePhaseChannel(constInp);
    let sumDtC = 0;
    for (let j = 0; j < 20; j++) sumDtC += rc.dTdiag[j];
    // Constant cp: Σ dTdiag == actual enthalpy-derived T rise (to fp).
    expect(Math.abs(sumDtC - (rc.exit.T - rc.T[0]))).toBeLessThan(1e-6);

    const interpV = makeLiquidInterp(fixtureTable({ cpVaries: true }));
    const varInp = baseInput({ Q, interp: interpV, inletH: interpV.hAtT(300) });
    const rv = marchSinglePhaseChannel(varInp);
    let sumDtV = 0;
    for (let j = 0; j < 20; j++) sumDtV += rv.dTdiag[j];
    // cp(T)-varying: the left-Riemann Σ q/(ṁ·cp_local) DIVERGES from the exact enthalpy-derived
    // T rise (a genuine, deterministic difference — the diagnostic is NOT the state).
    expect(Math.abs(sumDtV - (rv.exit.T - rv.T[0]))).toBeGreaterThan(0.1);
  });

  it('adiabatic (Q=0): ΣΔP_bins equals one-shot Churchill; charge = ρ·V; T flat', () => {
    const inp = baseInput({ Q: new Float64Array(20) });
    const r = marchSinglePhaseChannel(inp);
    const oneShot = singlePhaseDP(
      inp.mdot,
      { length: 20 * 0.005, innerDiameter: DH0, bendCount: 0 },
      1000 - 0.5 * (300 - 290), // ρ at 300 K
      1e-3,
    );
    expect(Math.abs(r.dP - oneShot) / oneShot).toBeLessThan(1e-9);
    expect(r.pressureFloored).toBe(false);
    const rho300 = 1000 - 0.5 * (300 - 290);
    expect(r.charge).toBeCloseTo(rho300 * 20 * 0.005 * A0, 10);
    for (let j = 0; j < 20; j++) expect(r.T[j]).toBeCloseTo(300, 9);
  });

  it('pressure floor: clamps, flags, stays finite, never NaN', () => {
    const bins = uniformBins(20, 0.005, 1e-8, 1e-4);
    const r = marchSinglePhaseChannel(baseInput({ bins, mdot: 0.05 }));
    expect(r.pressureFloored).toBe(true);
    for (let j = 0; j < 20; j++) {
      expect(r.P[j]).toBeGreaterThanOrEqual(150_000);
      expect(Number.isFinite(r.h[j])).toBe(true);
      expect(Number.isFinite(r.T[j])).toBe(true);
    }
    expect(Number.isFinite(r.exit.P)).toBe(true);
  });

  it('byte-deterministic repeat', () => {
    const a = marchSinglePhaseChannel(baseInput());
    const b = marchSinglePhaseChannel(baseInput());
    expect(Array.from(a.P)).toEqual(Array.from(b.P));
    expect(Array.from(a.h)).toEqual(Array.from(b.h));
    expect(Array.from(a.T)).toEqual(Array.from(b.T));
    expect(Object.is(a.dP, b.dP)).toBe(true);
  });
});
