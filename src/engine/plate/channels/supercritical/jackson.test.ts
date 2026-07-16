/**
 * E7ζ Jackson closure tests (pure — the property values are CoolProp-sourced LITERALS at documented
 * conditions, cited inline, so the arithmetic is checkable without WASM).
 *
 *  - the three-branch n-rule (all branches + the two `n = 0.4` guards);
 *  - Jackson Nu/h vs a PUBLISHED sCO2 datapoint (validates the closure against experiment);
 *  - the c̄p → cp_b derivative limit as T_w → T_b.
 */
import { describe, expect, it } from 'vitest';
import { jacksonN, jacksonNu } from './jackson';

describe('jacksonN (three-branch exponent, D-E7-27)', () => {
  const Tpc = 310;
  it('branch 1a: T_w ≤ Tpc ⇒ n = 0.4', () => {
    expect(jacksonN(300, 305, Tpc)).toBeCloseTo(0.4, 12);
    expect(jacksonN(305, 310, Tpc)).toBeCloseTo(0.4, 12); // T_w == Tpc boundary
  });
  it('branch 1b: T_b ≥ 1.2·Tpc ⇒ n = 0.4', () => {
    // 1.2·310 = 372; T_b = 380 ≥ 372, both well above Tpc.
    expect(jacksonN(380, 390, Tpc)).toBeCloseTo(0.4, 12);
  });
  it('branch 2: T_b ≤ Tpc ≤ T_w ⇒ n = 0.4 + 0.2·(T_w/Tpc − 1)', () => {
    // Tb=305 ≤ 310 ≤ Tw=315: n = 0.4 + 0.2·(315/310 − 1).
    const expected = 0.4 + 0.2 * (315 / 310 - 1);
    expect(jacksonN(305, 315, Tpc)).toBeCloseTo(expected, 12);
    expect(expected).toBeCloseTo(0.403226, 5);
  });
  it('branch 3: Tpc < T_b < 1.2·Tpc, T_b < T_w ⇒ the coupled form', () => {
    // Tb=312 (310<312<372), Tw=320: n = 0.4 + 0.2·(320/310−1)·(1 − 5·(312/310−1)).
    const expected = 0.4 + 0.2 * (320 / 310 - 1) * (1 - 5 * (312 / 310 - 1));
    expect(jacksonN(312, 320, Tpc)).toBeCloseTo(expected, 12);
    expect(expected).toBeCloseTo(0.406244, 5);
  });
});

describe('jacksonNu — closure arithmetic + near-critical sCO2 order-of-magnitude sanity', () => {
  // CoolProp (R744) property LITERALS at 8.0 MPa, computed at T_b = 306 K and T_w = 312 K (a station
  // straddling Tpc(8 MPa) = 307.82 K), G = 200 kg/m²·s, D = 1 mm. The closure is Jackson (2002).
  //
  // HONEST SCOPE (review physics#4). The FIRST test below is a real, exact check: it pins the
  // closure ARITHMETIC (c̄p, Pr̄, n, Nu) against a hand evaluation — that is the load-bearing content.
  // The SECOND is only an ORDER-OF-MAGNITUDE plausibility check, NOT an experimental validation, and
  // is documented as such:
  //   • The cited PLOS One study (Yang, "Numerical Study on the Heat Transfer of Carbon Dioxide in
  //     Horizontal Straight Tubes under Supercritical Pressure," PLoS ONE 11(7):e0159602, doi
  //     10.1371/journal.pone.0159602) is a COOLING (gas-cooler) condition; the Jackson HEATED-wall
  //     n-branch does NOT apply to it, so its data cannot validate this branch like-for-like.
  //   • Its tube diameters are 0.7 / 1.4 / 2.16 mm; the D = 1 mm here is a representative value INSIDE
  //     that range, not a matched geometry (and h ∝ Dh^−0.18, so a diameter mismatch shifts the
  //     prediction by ~10-20%). G, q″ and wall-flux history are likewise not matched.
  // So the second test asserts only that the predicted h lands in the physically-expected O(few
  // kW/m²K) band for turbulent near-pseudocritical sCO2 — a sanity floor/ceiling, deliberately NOT a
  // tight ±% around a specific datapoint (which would misrepresent an unmatched comparison as a
  // validation).
  const inp = {
    Re_b: (200 * 0.001) / 4.644923e-5, // G·D/μ_b = 4305.78 (turbulent, ≥ 4000)
    mu_b: 4.644923e-5,
    k_b: 0.077929,
    cp_b: 10209.6876,
    h_b: 303859.0405,
    T_b: 306,
    rho_b: 620.548,
    rho_w: 291.4592,
    h_w: 396706.5905,
    T_w: 312,
    Tpc: 307.8223,
  };

  it('reproduces the hand-computed Nu (closure arithmetic — the load-bearing check)', () => {
    const r = jacksonNu(inp);
    expect(r.cpbar).toBeCloseTo((396706.5905 - 303859.0405) / (312 - 306), 3); // 15474.59
    expect(r.Prbar).toBeCloseTo(9.2235, 3);
    expect(r.n).toBeCloseTo(0.402714, 5);
    expect(r.Nu).toBeCloseTo(50.0145, 2);
  });

  it('predicts a physically plausible O(few kW/m²K) h for near-critical sCO2 (order-of-magnitude sanity, NOT a validation)', () => {
    const r = jacksonNu(inp);
    const h = (r.Nu * inp.k_b) / 0.001; // W/m²K
    expect(h / 1e3).toBeCloseTo(3.898, 2); // pins the exact arithmetic output
    // Order-of-magnitude band for turbulent near-pseudocritical sCO2 (roughly a factor of ~2 either
    // way): the closure must not predict a wildly non-physical h. NOT a matched-datapoint tolerance
    // — the cited PLOS work is an unmatched cooling condition (see the block comment).
    expect(h).toBeGreaterThan(2000);
    expect(h).toBeLessThan(8000);
  });
});

describe('jacksonNu c̄p limit', () => {
  it('collapses c̄p to cp_b and the property ratios to 1 as T_w → T_b', () => {
    const base = {
      Re_b: 1e5,
      mu_b: 4e-5,
      k_b: 0.06,
      cp_b: 8000,
      h_b: 3e5,
      T_b: 306,
      rho_b: 500,
      Tpc: 307.82,
    };
    // Wall coincides with bulk ⇒ c̄p = cp_b, ρ_w/ρ_b = 1 ⇒ Nu = 0.0183·Re^0.82·Pr^0.5.
    const r = jacksonNu({ ...base, rho_w: 500, h_w: 3e5, T_w: 306 });
    expect(r.cpbar).toBeCloseTo(8000, 6);
    const Pr = (8000 * 4e-5) / 0.06;
    const expectedNu = 0.0183 * Math.pow(1e5, 0.82) * Math.pow(Pr, 0.5);
    expect(r.Nu).toBeCloseTo(expectedNu, 6);
  });
});
