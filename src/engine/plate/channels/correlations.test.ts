/**
 * M7.2 — correlation anchor tests. Every expected number below is a hand-derived
 * literal; the derivation is written in the comment above it. Intermediates are
 * checked to ±0.2%, finals to ±0.5% (relative), per the acceptance spec.
 *
 * HONESTY CHECK: GW and Kandlikar legitimately disagree ~15% at identical
 * inputs; this IS the correlation accuracy class. Do not 'fix' this test by
 * changing constants.
 */
import { describe, expect, it } from 'vitest';
import {
  LAMINAR_NU,
  KANDLIKAR_FFL,
  cooperPoolH,
  convectionNumber,
  dittusBoelterNu,
  froudeL,
  gnielinskiNu,
  gungorWinterton,
  gwFactors,
  kandlikar,
  kandlikarFfl,
  singlePhaseNu,
  zuberCHF,
} from './correlations';

// ---------------------------------------------------------------------------
// Relative-tolerance helpers.
// ---------------------------------------------------------------------------

/** Assert |got/expected − 1| ≤ rel (relative tolerance). */
function expectRel(got: number, expected: number, rel: number): void {
  expect(Number.isFinite(got)).toBe(true);
  expect(Math.abs(got / expected - 1)).toBeLessThanOrEqual(rel);
}

// Shared GW-1 / K-1 fluid state (R134a-ish two-phase point).
const STATE = {
  Dh: 0.005, // m
  G: 300, // kg/(m²·s)
  x: 0.2, // quality
  qpp: 20000, // W/m²
  rhoF: 1295, // kg/m³
  rhoG: 14.4, // kg/m³
  muF: 2.67e-4, // Pa·s
  muG: 1.07e-5, // Pa·s
  kF: 0.092, // W/(m·K)
  PrF: 3.8, // dimensionless
  hfg: 1.986e5, // J/kg
  pr: 0.072, // reduced pressure
  mGramsPerMol: 102, // g/mol (Cooper term — see cooperPoolH unit note)
};

// ---------------------------------------------------------------------------
// Single-phase correlations
// ---------------------------------------------------------------------------

describe('single-phase Nusselt', () => {
  it('Dittus-Boelter matches the ReL=4494.4 GW-1 liquid value', () => {
    // Nu = 0.023·4494.4^0.8·3.8^0.4 = 32.793 ⇒ hL = Nu·kF/Dh = 32.793·0.092/0.005 = 603.4
    const Nu = dittusBoelterNu(4494.38202247191, 3.8);
    expectRel(Nu, 32.7927, 2e-3);
    expectRel((Nu * 0.092) / 0.005, 603.4, 2e-3);
  });

  it('laminar Nu is exactly 48/11 ≈ 4.36', () => {
    expect(LAMINAR_NU).toBe(4.36);
  });

  it('Gnielinski at Re=1e4, Pr=3.8: f=0.031480, Nu=62.79', () => {
    // f = (0.79·ln(1e4) − 1.64)^−2 = (0.79·9.2103 − 1.64)^−2 = (5.636)^−2 = 0.031480
    // Nu = (f/8)(Re−1000)Pr / (1 + 12.7·√(f/8)·(Pr^(2/3)−1))
    //    = (0.0039350)(9000)(3.8) / (1 + 12.7·0.062730·(2.4203−1)) = 134.58/2.1435 = 62.79
    const f = Math.pow(0.79 * Math.log(1e4) - 1.64, -2);
    expectRel(f, 0.03148, 1e-3);
    const Nu = gnielinskiNu(1e4, 3.8);
    expectRel(Nu, 62.79, 3e-3);
  });

  it('singlePhaseNu is C0-continuous at both blend endpoints (±1e-9)', () => {
    // At Re=2300 the blend returns the laminar value exactly; at Re=4000 it
    // returns Gnielinski(4000,Pr) exactly (the blend anchors on that value).
    const Pr = 3.8;
    expect(Math.abs(singlePhaseNu(2300, Pr) - LAMINAR_NU)).toBeLessThanOrEqual(1e-9);
    expect(Math.abs(singlePhaseNu(4000, Pr) - gnielinskiNu(4000, Pr))).toBeLessThanOrEqual(1e-9);
  });

  it('singlePhaseNu is monotone non-decreasing across the blend for fixed Pr', () => {
    const Pr = 3.8;
    let prev = -Infinity;
    for (let Re = 2300; Re <= 4000; Re += 10) {
      const v = singlePhaseNu(Re, Pr);
      expect(v).toBeGreaterThanOrEqual(prev - 1e-12);
      prev = v;
    }
  });

  it('singlePhaseNu picks laminar below 2300 and Gnielinski above 4000', () => {
    expect(singlePhaseNu(1000, 3.8)).toBe(LAMINAR_NU);
    expect(singlePhaseNu(1e4, 3.8)).toBe(gnielinskiNu(1e4, 3.8));
  });
});

// ---------------------------------------------------------------------------
// Cooper pool boiling
// ---------------------------------------------------------------------------

describe('Cooper pool boiling', () => {
  it('GW-1 pool coefficient: cooperPoolH(0.072, 102 g/mol, 20000) = 2810.4', () => {
    // h = 55·0.072^0.12·(−log10 0.072)^−0.55·102^−0.5·20000^0.67
    //   = 55·0.7295·(1.1427)^−0.55·0.099015·754.1 = 2810.4  [W/(m²·K)]
    expectRel(cooperPoolH(0.072, 102, 20000), 2810.4, 5e-3);
  });

  it('qpp=0 ⇒ h=0 with no NaN (Bo=0 guard)', () => {
    const h = cooperPoolH(0.072, 102, 0);
    expect(h).toBe(0);
    expect(Number.isNaN(h)).toBe(false);
  });

  it('near-critical pr does not blow up to NaN (−log10 guard)', () => {
    const h = cooperPoolH(1.0, 102, 20000); // pr clamped just below 1
    expect(Number.isFinite(h)).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// Gungor-Winterton
// ---------------------------------------------------------------------------

describe('Gungor-Winterton', () => {
  it('GW-1 (vertical / no-Fr via horizontal:false): all intermediates + final', () => {
    // ReL = G(1−x)Dh/muF = 300·0.8·0.005/2.67e-4 = 4494.4
    // hL  = 0.023·4494.4^0.8·3.8^0.4·0.092/0.005 = 603.4
    // Bo  = qpp/(G·hfg) = 20000/(300·1.986e5) = 3.3568e-4
    // Xtt = (0.8/0.2)^0.9·(14.4/1295)^0.5·(2.67e-4/1.07e-5)^0.1
    //     = 3.4822·0.10545·1.3799 = 0.50654
    // E   = 1 + 24000·Bo^1.16 + 1.37·(1/Xtt)^0.86 = 1 + 0.09989 + 4.5993 = 5.699
    // S   = 1/(1 + 1.15e-6·E²·ReL^1.17) = 1/(1 + 1.15e-6·32.48·18497) = 0.58777
    const f = gwFactors({ ...STATE, horizontal: false });
    expectRel(f.ReL, 4494.4, 2e-3);
    expectRel(f.hL, 603.4, 2e-3);
    expectRel(f.Bo, 3.3568e-4, 2e-3);
    expectRel(f.Xtt, 0.50654, 2e-3);
    expectRel(f.E, 5.699, 2e-3);
    expectRel(f.S, 0.58777, 2e-3);

    // h_tp = E·hL + S·cooperPoolH = 5.699·603.4 + 0.58777·2810.4 = 3438.8 + 1651.9 = 5090
    const { h } = gungorWinterton({ ...STATE, horizontal: false });
    expectRel(h, 5090, 5e-3);
  });

  it('GW-2 (horizontal, G=50): Froude multipliers applied to E and S', () => {
    // Fr = G²/(rhoF²·g·Dh) = 50²/(1295²·9.81·0.005) = 2500/82238 = 0.0304
    // E-multiplier = Fr^(0.1−2·Fr) = 0.0304^(0.1−0.06078) = 0.0304^0.03922 = 0.8720
    // S-multiplier = √Fr = √0.0304 = 0.17436
    const Fr = froudeL(50, STATE.rhoF, STATE.Dh);
    expectRel(Fr, 0.0304, 2e-3);
    const eMult = Math.pow(Fr, 0.1 - 2 * Fr);
    const sMult = Math.sqrt(Fr);
    expectRel(eMult, 0.872, 2e-3);
    expectRel(sMult, 0.17436, 2e-3);

    // gwFactors must apply exactly those multipliers vs the horizontal:false baseline.
    const base = gwFactors({ ...STATE, G: 50, horizontal: false });
    const horiz = gwFactors({ ...STATE, G: 50, horizontal: true });
    expectRel(horiz.Fr, Fr, 1e-9);
    expectRel(horiz.E, base.E * eMult, 2e-3);
    expectRel(horiz.S, base.S * sMult, 2e-3);
  });

  it('qpp=0 ⇒ no NaN; h reduces to E(Bo=0)·hL (Cooper term drops out)', () => {
    const { h, factors } = gungorWinterton({ ...STATE, qpp: 0, horizontal: false });
    expect(Number.isNaN(h)).toBe(false);
    expect(factors.Bo).toBe(0);
    // With Bo=0: E = 1 + 0 + 1.37·(1/Xtt)^0.86, cooper=0 ⇒ h = E·hL exactly.
    expectRel(h, factors.E * factors.hL, 1e-12);
  });

  it('x→0 and x→1 are clamped (no NaN / Infinity from Xtt)', () => {
    const lo = gwFactors({ ...STATE, x: 0, horizontal: false });
    const hi = gwFactors({ ...STATE, x: 1, horizontal: false });
    expect(Number.isFinite(lo.Xtt)).toBe(true);
    expect(Number.isFinite(lo.E)).toBe(true);
    expect(Number.isFinite(hi.Xtt)).toBe(true);
    expect(Number.isFinite(hi.E)).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// Kandlikar
// ---------------------------------------------------------------------------

describe('Kandlikar', () => {
  // Shared: Co from GW-1 state, Bo from GW-1, hL=603.4, ffl=1.63, horizontal so
  // fFr=1 (FrL well above 0.04 here — pass a large FrL to keep fFr=1).
  const Bo = 20000 / (300 * 1.986e5); // 3.3568e-4
  const FR_HIGH = 1; // >> 0.04 ⇒ fFr = 1

  it('convectionNumber (Co) at x=0.2 = 0.31967', () => {
    // Co = ((1−0.2)/0.2)^0.8·(14.4/1295)^0.5 = 4^0.8·0.10545 = 3.0314·0.10545 = 0.31967
    expectRel(convectionNumber(0.2, 14.4, 1295), 0.31967, 2e-3);
  });

  it('K-1: both branches + max-pick (nucleate wins by 0.4%)', () => {
    // Co = 0.31967, Bo = 3.3568e-4, hL = 603.4, ffl = 1.63, fFr = 1
    // convective/hL = 1.1360·Co^−0.9 + 667.2·Bo^0.7·1.63 = 3.1707 + 4.0234 = 7.194
    // nucleate/hL   = 0.6683·Co^−0.2 + 1058.0·Bo^0.7·1.63 = 0.8395 + 6.3800 = 7.219
    // h = 7.219·603.4 = 4356  (max ⇒ nucleate; branches sit ~0.35% apart)
    const Co = 0.31967;
    const { h, convective, nucleate } = kandlikar({ Co, Bo, FrL: FR_HIGH, hL: 603.4, ffl: 1.63 });
    expectRel(convective / 603.4, 7.194, 3e-3);
    expectRel(nucleate / 603.4, 7.219, 3e-3);
    // Max-pick is the nucleate branch (deliberately only ~0.4% above convective).
    expect(h).toBe(nucleate);
    expect(nucleate).toBeGreaterThan(convective);
    expectRel(h, 4356, 5e-3);
  });

  it('K-2 (x=0.5, hL=450): convective branch wins', () => {
    // Co = ((1−0.5)/0.5)^0.8·(14.4/1295)^0.5 = 1·0.10545 = 0.10545
    // convective/hL = 1.1360·Co^−0.9 + 667.2·Bo^0.7·1.63 = 8.6027 + 4.0234 = 12.626
    // nucleate/hL   = 0.6683·Co^−0.2 + 1058.0·Bo^0.7·1.63 = 1.0480 + 6.3800 = 7.428
    // h = 12.626·450 = 5682  (max ⇒ convective)
    const Co = convectionNumber(0.5, 14.4, 1295);
    expectRel(Co, 0.10545, 2e-3);
    const { h, convective, nucleate } = kandlikar({ Co, Bo, FrL: FR_HIGH, hL: 450, ffl: 1.63 });
    expectRel(convective / 450, 12.626, 3e-3);
    expectRel(nucleate / 450, 7.428, 3e-3);
    expect(h).toBe(convective);
    expectRel(h, 5682, 5e-3);
  });

  it('horizontal Froude factor fFr = (25·FrL)^0.3 fires only for FrL < 0.04', () => {
    // At FrL=0.02: fFr = (25·0.02)^0.3 = 0.5^0.3 = 0.8123 < 1 ⇒ convective Co-terms suppressed.
    const Co = 0.31967;
    const withFr = kandlikar({ Co, Bo, FrL: 0.02, hL: 603.4, ffl: 1.63, horizontal: true });
    const noFr = kandlikar({ Co, Bo, FrL: 0.02, hL: 603.4, ffl: 1.63, horizontal: false });
    // The Co (convective) portion shrinks with fFr; nucleate Bo-terms unaffected.
    expect(withFr.convective).toBeLessThan(noFr.convective);
  });
});

// ---------------------------------------------------------------------------
// Kandlikar Ffl table
// ---------------------------------------------------------------------------

describe('Kandlikar Ffl', () => {
  it('known fluids match the 1990 table', () => {
    expect(KANDLIKAR_FFL.R11).toBe(1.3);
    expect(KANDLIKAR_FFL.R12).toBe(1.5);
    expect(KANDLIKAR_FFL.R22).toBe(2.2);
    expect(KANDLIKAR_FFL.R113).toBe(1.3);
    expect(KANDLIKAR_FFL.R114).toBe(1.24);
    expect(KANDLIKAR_FFL.R134a).toBe(1.63);
    expect(KANDLIKAR_FFL.R152a).toBe(1.1);
    expect(KANDLIKAR_FFL.water).toBe(1.0);
  });

  it('known lookup: no fallback', () => {
    expect(kandlikarFfl('R134a')).toEqual({ ffl: 1.63, fallback: false });
  });

  it('unknown fluid ⇒ 1.63 with fallback flag', () => {
    expect(kandlikarFfl('R290')).toEqual({ ffl: 1.63, fallback: true });
  });
});

// ---------------------------------------------------------------------------
// Zuber CHF
// ---------------------------------------------------------------------------

describe('Zuber CHF', () => {
  it('R134a-ish values give a positive flux ≈ my hand computation', () => {
    // q_CHF = 0.131·hfg·√rhoG·(sigma·g·(rhoF−rhoG))^0.25
    //       = 0.131·1.986e5·√14.4·(0.0106·9.81·(1295−14.4))^0.25
    //       = 0.131·1.986e5·3.7947·(133.20)^0.25
    //       = 0.131·1.986e5·3.7947·3.3985 = 335374  [W/m²]
    const q = zuberCHF(1295, 14.4, 1.986e5, 0.0106);
    expect(q).toBeGreaterThan(0);
    expectRel(q, 335374, 5e-3);
  });
});

// ---------------------------------------------------------------------------
// HONESTY CHECK — GW vs Kandlikar disagree ~15% at identical inputs.
// ---------------------------------------------------------------------------

describe('honesty: GW and Kandlikar legitimately disagree', () => {
  it('gungorWinterton(GW-1) / kandlikar(K-1) h ratio > 1.10', () => {
    // GW and Kandlikar legitimately disagree ~15% at identical inputs; this IS
    // the correlation accuracy class. Do not 'fix' this test by changing constants.
    const { h: hGW } = gungorWinterton({ ...STATE, horizontal: false }); // 5090
    const { h: hK } = kandlikar({ Co: 0.31967, Bo: STATE.qpp / (STATE.G * STATE.hfg), FrL: 1, hL: 603.4, ffl: 1.63 }); // 4356
    expect(hGW / hK).toBeGreaterThan(1.1);
  });
});
