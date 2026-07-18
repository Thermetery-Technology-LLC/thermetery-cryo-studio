/**
 * E7ζ SupercriticalPropTable tests. Two tiers:
 *  - PURE (a fake PropsAPI with a synthetic Gaussian cp spike) for the deterministic accuracy-based
 *    refinement, the ≥90% cp-capture assertion, and interpolator round-trips — fast, no WASM.
 *  - REAL CoolProp (R744 CO2 at 8 MPa) for the physical cp-capture, Tpc, and byte-determinism.
 */
import { beforeAll, describe, expect, it } from 'vitest';
import type { PropsAPI } from '../../../props/api';
import { getProps } from '../../../props';
import { buildSupercriticalPropTable, makeSupercriticalInterp } from './propTable';

/**
 * Fake PropsAPI with a sharp Gaussian cp spike at `Tpc0` (width `w`), an ascending h = ∫cp dT, and
 * smooth ρ/μ/k. Reproduces the sCO2 pathology (a narrow ~9× cp peak) deterministically without WASM.
 */
function spikeProps(Tpc0 = 307.8, w = 0.4, cpBase = 4000, cpPeak = 36000): PropsAPI {
  const cpAt = (T: number) => cpBase + (cpPeak - cpBase) * Math.exp(-((T - Tpc0) ** 2) / (2 * w * w));
  // h(T) = ∫ cp dT from 300 K via a fine deterministic trapezoid (analytic-enough, monotone).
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
          return 600 - 8 * (T - 300);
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

describe('buildSupercriticalPropTable — refinement + cp-capture (synthetic spike)', () => {
  it('captures ≥ 90% of the cp maximum from a COARSE base grid via refinement', () => {
    // 12 base points over [300, 330] (2.7 K spacing) would MISS a 0.4 K-wide spike; the refinement
    // bisects the Tpc-containing interval until it lands on the peak.
    const { table, warnings } = buildSupercriticalPropTable(spikeProps(), 'R744', 300, 330, 8e6, 12);
    expect(warnings).toEqual([]);
    expect(table).not.toBeNull();
    if (!table) return;
    let cpMaxTab = -Infinity;
    for (const c of table.cp) if (c > cpMaxTab) cpMaxTab = c;
    expect(cpMaxTab).toBeGreaterThanOrEqual(0.9 * table.cpMax);
    expect(table.T.length).toBeGreaterThan(12); // nodes were inserted
    expect(table.Tpc).toBeCloseTo(307.8, 1);
  });

  it('does NOT false-stop on a coincidental midpoint match ([300,400]/32 — the native-found miss)', () => {
    // At this band/base-count the FIRST bisection midpoint's spike value coincidentally matches the
    // linear average within ~1% while the peak between the nodes is still at 82% capture — a
    // midpoint-error stop rule alone quits there (the review-physics#3 miss). The capture-driven
    // stop (CP_REFINE_CAPTURE) must keep bisecting until the peak is resolved.
    const { table, warnings } = buildSupercriticalPropTable(spikeProps(), 'R744', 300, 400, 8e6, 32);
    expect(warnings).toEqual([]);
    expect(table).not.toBeNull();
    if (!table) return;
    let cpMaxTab = -Infinity;
    for (const c of table.cp) if (c > cpMaxTab) cpMaxTab = c;
    expect(cpMaxTab).toBeGreaterThanOrEqual(0.9 * table.cpMax);
  });

  it('is byte-deterministic: the same inputs produce identical nodes twice', () => {
    const a = buildSupercriticalPropTable(spikeProps(), 'R744', 300, 330, 8e6, 12).table!;
    const b = buildSupercriticalPropTable(spikeProps(), 'R744', 300, 330, 8e6, 12).table!;
    expect(a.T.length).toBe(b.T.length);
    for (let i = 0; i < a.T.length; i++) {
      expect(a.T[i]).toBe(b.T[i]);
      expect(a.cp[i]).toBe(b.cp[i]);
      expect(a.h[i]).toBe(b.h[i]);
    }
  });

  it('T ascending, h ascending (cp > 0), non-uniform after refinement', () => {
    const { table } = buildSupercriticalPropTable(spikeProps(), 'R744', 300, 330, 8e6, 16);
    expect(table).not.toBeNull();
    if (!table) return;
    for (let i = 1; i < table.T.length; i++) {
      expect(table.T[i]).toBeGreaterThan(table.T[i - 1]);
      expect(table.h[i]).toBeGreaterThan(table.h[i - 1]);
    }
  });

  it('returns null + critical SC_PROPS_RANGE on an empty band', () => {
    const { table, warnings } = buildSupercriticalPropTable(spikeProps(), 'R744', 330, 300, 8e6);
    expect(table).toBeNull();
    expect(warnings.some((w) => w.code === 'SC_PROPS_RANGE' && w.severity === 'critical')).toBe(true);
  });
});

describe('makeSupercriticalInterp round-trips (synthetic spike)', () => {
  it('atH ∘ hAtT is the identity in T; clamps set the sticky flags', () => {
    const { table } = buildSupercriticalPropTable(spikeProps(), 'R744', 300, 330, 8e6, 24);
    if (!table) throw new Error('no table');
    const interp = makeSupercriticalInterp(table);
    // Round-trip within ~0.05 K — the h(T) inverse has high curvature near the spike, so the C¹
    // interpolation carries a small (sub-0.01 K) error between the refined nodes; that is fine.
    for (const T of [303, 306, 307.8, 312, 325]) {
      const h = interp.hAtT(T);
      expect(interp.TfromH(h)).toBeCloseTo(T, 1);
    }
    interp.atT(1000);
    expect(interp.clampedHigh).toBe(true);
  });
});

describe('buildSupercriticalPropTable — REAL CoolProp CO2 at 8 MPa', () => {
  let api: PropsAPI;
  beforeAll(async () => {
    api = await getProps();
  }, 120_000);

  it('Tpc ≈ 307.82 K, cp-capture ≥ 90%, carries Pcrit and i_pc', () => {
    const { table, warnings } = buildSupercriticalPropTable(api, 'R744', 305, 345, 8e6);
    expect(warnings).toEqual([]);
    expect(table).not.toBeNull();
    if (!table) return;
    expect(table.Tpc).toBeGreaterThan(307.5);
    expect(table.Tpc).toBeLessThan(308.2);
    expect(table.Pcrit).toBeCloseTo(7.3773e6, -4); // ± ~2e4
    expect(table.ipc).toBeGreaterThan(3.3e5); // ~341 kJ/kg
    let cpMaxTab = -Infinity;
    for (const c of table.cp) if (c > cpMaxTab) cpMaxTab = c;
    expect(cpMaxTab).toBeGreaterThanOrEqual(0.9 * table.cpMax);
    expect(table.cpMax).toBeGreaterThan(3e4); // the ~35 kJ/kgK spike is present
  });

  // R744 REFERENCE-STATE PIN (review physics#2 / contracts#6). The SBO deterioration criterion
  // divides by the ABSOLUTE enthalpy i_pc = h(Tpc, P) — reference-offset-dependent — and is gated
  // against Zhu 2019's 5.126e-4 constant, which assumes the Span–Wagner R744 reference. CoolProp
  // HEOS R744 shares that reference; this pin asserts the absolute enthalpy at fixed, spike-free
  // anchors, so a future CoolProp bump that shifted R744's reference (a change of 100s of kJ/kg)
  // fails HERE loudly instead of silently mis-scaling the deterioration threshold. The native twin
  // pins the SAME nominals (supercritical_golden_test.cpp). Tolerance 2 kJ/kg: tight enough to catch
  // a reference shift, loose enough for WASM-vs-native last-digit + patch-version differences.
  it('R744 absolute-enthalpy reference state matches Zhu 2019 (SBO i_pc anchor)', () => {
    // Fixed T past/below the cp spike ⇒ h insensitive to sub-0.01 K differences (cp ≈ 7.3/2.6 kJ/kgK).
    const h305 = api.props('H', 'T', 305, 'P', 8e6, 'R744');
    const h320 = api.props('H', 'T', 320, 'P', 8e6, 'R744');
    expect(Math.abs(h305 - 295306)).toBeLessThan(2000); // inlet enthalpy anchor (table.h[0])
    expect(Math.abs(h320 - 427926)).toBeLessThan(2000); // past-spike anchor
    // i_pc itself (absolute h at the discretized Tpc) — the SBO denominator.
    const { table } = buildSupercriticalPropTable(api, 'R744', 305, 345, 8e6);
    expect(table).not.toBeNull();
    if (table) expect(Math.abs(table.ipc - 341400)).toBeLessThan(2000);
  });

  // NODE-SET PARITY PIN (review physics#3 / parity F2) — the WEB half (the native half is in
  // supercritical_golden_test.cpp). The refinement inserts a node iff the midpoint cp interpolation
  // error exceeds CP_REFINE_TOL; a WASM-vs-native CoolProp last-digit difference near that threshold
  // could flip a node, giving the engines a different node SET (absorbed by the result tolerance
  // gates today, but structurally unguarded). Pinning the DETERMINISTIC refined node count over BOTH
  // committed golden bands to the SAME literal the native gate pins makes any such divergence fail
  // loudly on whichever engine drifted. The `expectedNodes` field in each case JSON carries 65.
  it('refined node count over the committed golden bands is the pinned 65 (node-set parity)', () => {
    const main = buildSupercriticalPropTable(api, 'R744', 305, 410.37317331150786, 8e6).table;
    const mild = buildSupercriticalPropTable(api, 'R744', 305, 405.8945295861622, 8e6).table;
    expect(main).not.toBeNull();
    expect(mild).not.toBeNull();
    expect(main?.T.length).toBe(65); // plate-sc-sco2 scTableBuild.expectedNodes
    expect(mild?.T.length).toBe(65); // plate-sc-sco2-mild scTableBuild.expectedNodes
  });

  it('build is byte-deterministic on real CoolProp', () => {
    const a = buildSupercriticalPropTable(api, 'R744', 305, 345, 8e6).table!;
    const b = buildSupercriticalPropTable(api, 'R744', 305, 345, 8e6).table!;
    expect(a.T.length).toBe(b.T.length);
    for (let i = 0; i < a.T.length; i++) {
      expect(a.T[i]).toBe(b.T[i]);
      expect(a.cp[i]).toBe(b.cp[i]);
    }
  });
});
