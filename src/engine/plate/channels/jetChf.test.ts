/**
 * E12 unit gate for the jet-impingement effective-CHF multiplier (channels/jetChf.ts):
 * Devahdhanush & Mudawar (2021) IJHMT 169, 120857, Eq. (9) at saturation, over Zuber, with the
 * composed standoff derate and the 3.0 cap.
 *
 * NATIVE TWIN: native/libs/plate/tests/jet_chf_test.cpp — the SAME realized values, group for
 * group. Cross-engine agreement is asserted by construction: every REALIZED_* constant below is
 * character-identical to the native file's, so the two suites cannot drift without one of them
 * failing.
 *
 * TEST DOCTRINE (docs/PLAN-E12-kickoff.md, "Test doctrine"): every pin below is a REALIZED-VALUE
 * pin at a fixed rel tolerance, never `> 0` or `!== 1`. The suite is MUTATION-VERIFIED: flipping
 * any Eq. (9) constant, the Albertson core constant, the excess fade, the pool-limit gate, the
 * cap, or the envelope bands each kills a named pin here, and the unmutated suite passes.
 *
 * WHERE THE REFERENCE NUMBERS COME FROM. They are the realized values of the SOURCED correlation,
 * computed independently of this TypeScript (an f64 evaluation of Eq. (9) as printed in the paper)
 * and cross-checked against the sourcing agent's own sanity tables — the value pins reproduce that
 * table to every digit it published. They are NOT captured from this implementation's output.
 *
 * THE POOL STATE used for most pins is R-134a at 1.0 bar (rhoF 1377.5, rhoG 5.193, hfg 217.2
 * kJ/kg, sigma 15.24 mN/m) — this product's actual design point, where rhoF/rhoG = 265 sits far
 * outside the correlation database's 28.7-96 and the transfer warning is EXPECTED to fire. One
 * pin deliberately uses an in-database state (R-134a at 6.7 bar) to prove the module can also
 * produce a clean, warning-free credit — otherwise "the warning always fires" would be
 * indistinguishable from "the warning is hardcoded on".
 */
import { describe, expect, it } from 'vitest';
import type { FloodedJetSpec } from '../../types';
import {
  JET_CHF_MULTIPLIER_CAP,
  isJetChfHardDrop,
  jetChfMultiplier,
  jetChfRawMultiplier,
  type JetChfResult,
  type JetChfSat,
} from './jetChf';

/**
 * Rel tolerance for the correlation-value pins. The evaluation is a handful of Math.pow calls on
 * f64; 1e-12 is orders looser than the achievable ulp error (and than any libm/V8 difference
 * against the native twin) and orders tighter than any constant change the mutation checks make.
 */
const REL = 1e-12;

/** R-134a at 1.0 bar — the product design point (rhoF/rhoG = 265.3, OUT of the fitted band). */
const designSat = (): JetChfSat => ({ rhoF: 1377.5, rhoG: 5.193, hfg: 217200, sigma: 0.01524 });
/** R-134a at 6.7 bar — INSIDE the correlation database (rhoF/rhoG = 37.0). */
const inDatabaseSat = (): JetChfSat => ({ rhoF: 1205.8, rhoG: 32.58, hfg: 177600, sigma: 0.008 });

/**
 * The reference array of the sourcing spec's sanity tables: 3x3 of 1 mm nozzles on a 5 mm pitch,
 * 4 mm standoff (H/D_n = 4 — inside the 6.2·D_n potential core, so arrival == nozzle velocity),
 * aimed at a 10x10 mm footprint.
 */
function refSpec(un = 1.0): FloodedJetSpec {
  return {
    jets: 9,
    nozzleDiameter: 1e-3,
    nozzleVelocity: un,
    pitch: 5e-3,
    standoff: 4e-3,
    target: { x: 0.005, y: 0.005, w: 0.01, d: 0.01 },
  };
}

/** Realized-value assertion at a fixed RELATIVE tolerance (never a bare inequality). */
function expectRel(actual: number, expected: number, rel = REL): void {
  expect(Number.isFinite(actual)).toBe(true);
  expect(Math.abs(actual - expected) / Math.max(Math.abs(expected), 1e-300)).toBeLessThanOrEqual(rel);
}

const reasonsOf = (r: JetChfResult): string => (r.reasons.length === 0 ? '(none)' : r.reasons.join(','));

// --- realized reference values (Eq. (9) at saturation / Zuber, R-134a @ 1 bar unless noted) -----
const REALIZED_REF_U1 = 2.8674834655182933; // U_n 1 m/s, H 4 mm (f_arr = 1)
const REALIZED_REF_U2 = 3.906252390101047; // U_n 2 m/s, raw
const REALIZED_REF_U05 = 2.104948836858979; // U_n 0.5 m/s, raw
const REALIZED_REF_U5_RAW = 5.878161910490237; // U_n 5 m/s, raw — the cap binds
const REALIZED_PITCH10_U1 = 1.6168187840835035; // pitch 10 mm, U_n 1 m/s, raw
const REALIZED_PITCH_RATIO = 0.5638458960708483; // M(p=10)/M(p=5) at U_n 1
const REALIZED_H10_U1 = 1.8164790793078487; // H 10 mm, U_n 1 (f_arr 0.62)
const REALIZED_H10_U05 = 1.4344838369677504; // H 10 mm, U_n 0.5
const REALIZED_H15_U2 = 1.675423071470445; // H 15 mm, U_n 2
const REALIZED_CEILING_RAW = 8.036081260641414; // raw at the clamped 10.08 m/s
const REALIZED_IN_DATABASE = 1.5871551192650517; // in-db state, D&M 3x3 Large, U_n 2

describe('jetChf — Devahdhanush & Mudawar Eq. (9) over Zuber', () => {
  // --- 1. the anchor value ---------------------------------------------------------------------
  it('anchor: M(U_n 1 m/s, D_n 1 mm, p 5 mm, N 9, H 4 mm) == 2.8674834655182933', () => {
    const r = jetChfMultiplier(refSpec(1.0), designSat());
    expect(r.applied, reasonsOf(r)).toBe(true);
    expectRel(r.multiplier, REALIZED_REF_U1);
    expect(r.capped).toBe(false);
    // f_arr == 1 inside the 6.2·D_n potential core ⇒ arrival velocity == nozzle velocity.
    expectRel(r.arrivalFraction, 1.0);
    expectRel(r.arrivalVelocity, 1.0);
    // raw == effective when f_arr is 1 and the cap is slack.
    expectRel(r.rawMultiplier, REALIZED_REF_U1);
    // The design point is a density-ratio extrapolation and MUST say so — on every run.
    expect(r.reasons, reasonsOf(r)).toContain('densityRatioTransfer');
    // ...and the transfer warning is NOT a hard drop (the credit survives it).
    expect(isJetChfHardDrop('densityRatioTransfer')).toBe(false);
  });

  // --- 2. the module can produce a CLEAN credit ------------------------------------------------
  // If every real run warns, a hardcoded-on warning would be indistinguishable from a working
  // envelope test. This pin evaluates a fully in-database configuration and demands silence.
  it('in-database: a fully in-envelope configuration gets a credit with NO warnings', () => {
    const s = refSpec(2.0);
    s.nozzleDiameter = 0.79e-3; // a database nozzle
    s.pitch = 8.47e-3; // the D&M "3x3 Large" jet cell
    s.standoff = 4.724e-3; // the database jet height (H/D_n = 5.98)
    const r = jetChfMultiplier(s, inDatabaseSat());
    expect(r.applied, reasonsOf(r)).toBe(true);
    expect(r.reasons, reasonsOf(r)).toEqual([]);
    expectRel(r.multiplier, REALIZED_IN_DATABASE);
  });

  // --- 3. the velocity exponent (U^0.446, exact) -----------------------------------------------
  // U appears nowhere else in Eq. (9) (L_ch is U-independent), so the raw-multiplier ratio over a
  // 4x velocity change is EXACTLY 4^0.446. Pinning the ratio kills a wrong C2 even if someone
  // re-baselines the absolute values.
  it('velocity exponent: M(U 2)/M(U 0.5) == 4^0.446 == 1 - 2·C2', () => {
    const sat = designSat();
    const m2 = jetChfRawMultiplier(2.0, 1e-3, 5e-3, 9, sat);
    const m05 = jetChfRawMultiplier(0.5, 1e-3, 5e-3, 9, sat);
    expectRel(m2, REALIZED_REF_U2);
    expectRel(m05, REALIZED_REF_U05);
    expectRel(m2 / m05, Math.pow(4, 0.446), 1e-9);
  });

  // --- 4. the cell-size decay ------------------------------------------------------------------
  // The design-of-record obligation "decaying with per-jet cell size". Pinned as the COMPUTED
  // ratio 0.5638, not the p^-0.795 asymptote (they differ by 2.2 % because L_ch = sqrt(2)p - D_n
  // is not exactly proportional to p — the asymptote is for reasoning, not for gating).
  it('cell size: M(p 10)/M(p 5) == 0.5638458960708483 (the credit decays with cell size)', () => {
    const sat = designSat();
    const m5 = jetChfRawMultiplier(1.0, 1e-3, 5e-3, 9, sat);
    const m10 = jetChfRawMultiplier(1.0, 1e-3, 10e-3, 9, sat);
    expectRel(m10, REALIZED_PITCH10_U1);
    expectRel(m10 / m5, REALIZED_PITCH_RATIO);
  });

  // --- 5. the composed standoff derate ---------------------------------------------------------
  it('standoff: Albertson arrival decay composed with the engineering-closure excess fade', () => {
    const sat = designSat();
    const far = refSpec(1.0);
    far.standoff = 10e-3; // H/d = 10 > 6.2
    const r = jetChfMultiplier(far, sat);
    expect(r.applied, reasonsOf(r)).toBe(true);
    expectRel(r.arrivalFraction, 0.62);
    expectRel(r.arrivalVelocity, 0.62);
    expectRel(r.multiplier, REALIZED_H10_U1);
    // The EXCESS FADE is a separate multiplication on top of the velocity decay — pinned by the
    // gap between raw and effective, so deleting the fade cannot pass by adjusting the arrival law.
    expectRel(r.multiplier, 1 + (r.rawMultiplier - 1) * r.arrivalFraction);
    expect(r.multiplier).toBeLessThan(r.rawMultiplier);

    const slowFar = refSpec(0.5);
    slowFar.standoff = 10e-3;
    expectRel(jetChfMultiplier(slowFar, sat).multiplier, REALIZED_H10_U05);

    const mid = refSpec(2.0);
    mid.standoff = 15e-3;
    const rm = jetChfMultiplier(mid, sat);
    expectRel(rm.multiplier, REALIZED_H15_U2);
    // H/D_n = 15 is past the database's 11.81 — off-database confinement geometry must be
    // disclosed even though the derate handles the physics.
    expect(rm.reasons, reasonsOf(rm)).toContain('standoffRatioTransfer');
    expect(jetChfMultiplier(refSpec(1.0), sat).reasons).not.toContain('standoffRatioTransfer');
  });

  it('standoff: the credit is monotone non-increasing in H', () => {
    const sat = designSat();
    let prev = Number.POSITIVE_INFINITY;
    for (const h of [4e-3, 8e-3, 12e-3, 16e-3, 20e-3, 24e-3, 28e-3]) {
      const s = refSpec(2.0);
      s.standoff = h;
      const m = jetChfMultiplier(s, sat).multiplier;
      expect(m, `H = ${h}`).toBeLessThanOrEqual(prev);
      prev = m;
    }
  });

  // --- 6. the Katto & Kunihiro pool-boiling gate (H >= 30 mm) -----------------------------------
  it('pool limit: H = 30 mm drops the credit to EXACTLY 1.0, and the gate is what does it', () => {
    const sat = designSat();
    const dead = refSpec(2.0);
    dead.standoff = 30e-3;
    const rd = jetChfMultiplier(dead, sat);
    expect(rd.applied, reasonsOf(rd)).toBe(false);
    expect(rd.multiplier).toBe(1.0); // bit-equal to no-jet
    expect(rd.reasons, reasonsOf(rd)).toContain('standoffPoolLimit');
    expect(isJetChfHardDrop('standoffPoolLimit')).toBe(true);
    // The gate BITES: just inside it a real credit survives, so the drop above is the rule firing
    // rather than the correlation having quietly decayed to nothing on its own.
    const alive = refSpec(2.0);
    alive.standoff = 29.9e-3;
    const ra = jetChfMultiplier(alive, sat);
    expect(ra.applied).toBe(true);
    expect(ra.multiplier).toBeGreaterThan(1.15);
    // ...and the surviving credit is small, which is the whole point of the excess fade: a
    // velocity-only derate would hand out ~1.93 here.
    expect(ra.multiplier).toBeLessThan(1.3);
  });

  // --- 7. the cap is LOAD-BEARING --------------------------------------------------------------
  it('cap: binds at 2 m/s and 5 m/s on the reference array, and the flag discriminates', () => {
    const sat = designSat();
    // The raw value is pinned so the test records how far the cap had to reach: a cap test whose
    // raw value never exceeds the cap is vacuous.
    const raw = jetChfRawMultiplier(5.0, 1e-3, 5e-3, 9, sat);
    expectRel(raw, REALIZED_REF_U5_RAW);
    const r = jetChfMultiplier(refSpec(5.0), sat);
    expect(r.applied, reasonsOf(r)).toBe(true);
    // LITERAL 3.0, not JET_CHF_MULTIPLIER_CAP: comparing the clamp against the constant it clamped
    // with is a tautology that survives moving the cap.
    expect(r.multiplier).toBe(3.0);
    expect(JET_CHF_MULTIPLIER_CAP).toBe(3.0);
    expect(r.capped).toBe(true);
    expect(r.reasons, reasonsOf(r)).toContain('capped');
    expectRel(r.rawMultiplier, REALIZED_REF_U5_RAW); // still reported for the evidence record
    // `capped` DISCRIMINATES rather than being always-on: at 1 m/s the same array lands at 2.867
    // and the flag is clear. (At 2 m/s the raw value is already 3.906, so the cap binds there too —
    // which is exactly the "load-bearing" point: it fires in normal operation, not at extremes.)
    const r1 = jetChfMultiplier(refSpec(1.0), sat);
    expect(r1.capped).toBe(false);
    expectRel(r1.multiplier, REALIZED_REF_U1);
    const r2 = jetChfMultiplier(refSpec(2.0), sat);
    expect(r2.capped).toBe(true);
    expect(r2.multiplier).toBe(3.0);
    expectRel(r2.rawMultiplier, REALIZED_REF_U2);
  });

  // --- 7b. NO PENALTY: a jet never lowers the ceiling -------------------------------------------
  // At a coarse enough array Eq. (9) predicts LESS than Zuber (raw 0.529 at pitch 40 mm). The floor
  // must hold the multiplier at exactly 1.0 with the credit still declared applied — a jet is never
  // allowed to make the plate look worse than no jet at all.
  it('no penalty: a sub-unity correlation value is floored to EXACTLY 1.0, still applied', () => {
    const coarse = refSpec(1.0);
    coarse.pitch = 40e-3;
    const r = jetChfMultiplier(coarse, designSat());
    expectRel(r.rawMultiplier, 0.5288677717391322);
    expect(r.applied).toBe(true);
    expect(r.multiplier).toBe(1.0);
  });

  // --- 8. the velocity ceiling CLAMPS (never extrapolates upward) -------------------------------
  it('velocity ceiling: 25 m/s is CLAMPED to the 10.08 m/s envelope edge, not dropped', () => {
    const sat = designSat();
    const r = jetChfMultiplier(refSpec(25.0), sat); // far above the fitted 10.08 m/s
    expect(r.applied, reasonsOf(r)).toBe(true);
    expect(r.reasons, reasonsOf(r)).toContain('velocityCeilingClamped');
    expect(isJetChfHardDrop('velocityCeilingClamped')).toBe(false);
    expectRel(r.nozzleVelocity, 25.0); // the authored velocity is reported
    expectRel(r.evaluatedVelocity, 10.08); // evaluated at the envelope edge
    expectRel(r.rawMultiplier, REALIZED_CEILING_RAW);
    expect(r.multiplier).toBe(3.0);
    expect(r.capped).toBe(true);
  });

  // --- 9. the arrival-velocity floor HARD-DROPS -------------------------------------------------
  it('arrival floor: a jet that dies before the plate is dropped, and the floor bites', () => {
    const sat = designSat();
    // U_n 0.5 m/s at H = 25 mm ⇒ f_arr = 0.248 ⇒ U_arr = 0.124 m/s, just under the 0.125 floor.
    const faint = refSpec(0.5);
    faint.standoff = 25e-3;
    const r = jetChfMultiplier(faint, sat);
    expect(r.applied, reasonsOf(r)).toBe(false);
    expect(r.multiplier).toBe(1.0);
    expect(r.reasons).toEqual(['arrivalVelocityFloor']); // the drop is reported ALONE, no noise
    expectRel(r.arrivalVelocity, 0.124);
    // The floor BITES: a hair more nozzle velocity and the credit survives.
    const justAlive = refSpec(0.51);
    justAlive.standoff = 25e-3;
    const ra = jetChfMultiplier(justAlive, sat);
    expect(ra.applied).toBe(true);
    expectRel(ra.arrivalVelocity, 0.12648);
  });

  // --- 10. the labeled escape hatch (D-E12-6) ---------------------------------------------------
  it('escape hatch: honored verbatim, bypasses the correlation, keeps the cap and the floor', () => {
    const sat = designSat();
    const ov = refSpec(1.0);
    ov.chfMultiplier = 2.5;
    const r = jetChfMultiplier(ov, sat);
    expect(r.applied).toBe(true);
    expect(r.multiplier).toBe(2.5);
    expect(r.reasons, reasonsOf(r)).toContain('override');
    expect(r.rawMultiplier).toBe(0); // the correlation was NEVER evaluated (mutual exclusivity)

    // It bypasses every correlation envelope — including the 30 mm pool gate, which is a
    // correlation-path rule, not a physical veto on an explicit user number.
    const bypass = { ...ov, standoff: 100e-3, nozzleVelocity: 50.0 };
    const rb = jetChfMultiplier(bypass, sat);
    expect(rb.applied).toBe(true);
    expect(rb.multiplier).toBe(2.5);
    expect(rb.reasons).toEqual(['override']);

    // The cap still binds, and binds VISIBLY (spec pin: chfMultiplier 7.0 ⇒ 3.0).
    const huge = refSpec(1.0);
    huge.chfMultiplier = 7.0;
    const rh = jetChfMultiplier(huge, sat);
    expect(rh.applied).toBe(true);
    expect(rh.multiplier).toBe(3.0);
    expect(rh.capped).toBe(true);
    expect(rh.reasons).toEqual(['override', 'capped']);

    // No penalty: an override below 1 is floored, but it is still a user-declared jet.
    const weak = refSpec(1.0);
    weak.chfMultiplier = 0.8;
    const rw = jetChfMultiplier(weak, sat);
    expect(rw.applied).toBe(true);
    expect(rw.multiplier).toBe(1.0);

    // A nonsense override is a spec error, not a floor.
    const bad = refSpec(1.0);
    bad.chfMultiplier = Number.NaN;
    const rn = jetChfMultiplier(bad, sat);
    expect(rn.applied).toBe(false);
    expect(rn.multiplier).toBe(1.0);
    expect(rn.reasons, reasonsOf(rn)).toContain('specInvalid');
  });

  // --- 11. drive resolution ---------------------------------------------------------------------
  // U_n = Q/(N·pi·D_n²/4) must be EXACT: N and D_n enter the correlation again downstream, so a
  // sloppy conversion double-counts them.
  it('drive: volumetric flow resolves to the SAME multiplier; both/neither is a spec error', () => {
    const sat = designSat();
    const area = 0.25 * Math.PI * 1e-3 * 1e-3; // the native twin writes the π literal; same f64
    const byFlow: FloodedJetSpec = { ...refSpec(1.0), nozzleVelocity: undefined, volumetricFlow: 9 * area * 1.0 };
    const r = jetChfMultiplier(byFlow, sat);
    expectRel(r.nozzleVelocity, 1.0);
    expectRel(r.multiplier, REALIZED_REF_U1);

    const both: FloodedJetSpec = { ...refSpec(1.0), volumetricFlow: 9 * area };
    const rb = jetChfMultiplier(both, sat);
    expect(rb.applied).toBe(false);
    expect(rb.reasons, reasonsOf(rb)).toContain('specInvalid');

    const neither: FloodedJetSpec = { ...refSpec(1.0), nozzleVelocity: undefined };
    const rn = jetChfMultiplier(neither, sat);
    expect(rn.applied).toBe(false);
    expect(rn.reasons, reasonsOf(rn)).toContain('specInvalid');
  });

  // --- 12. the transfer-warn class fires without withdrawing the credit -------------------------
  it('transfer-warn: every band crossing warns and the credit SURVIVES', () => {
    const sat = designSat();
    const cases: { what: string; spec: FloodedJetSpec; reason: string }[] = [];
    {
      // nozzle outside the fitted set (0.40-2.06 mm)
      const s = refSpec(1.0);
      s.nozzleDiameter = 3e-3;
      s.pitch = 12e-3;
      s.standoff = 12e-3;
      cases.push({ what: 'nozzle diameter', spec: s, reason: 'nozzleDiameterTransfer' });
    }
    {
      // jet-cell side below the fitted range (1.41-25.4 mm)
      const s = refSpec(1.0);
      s.nozzleDiameter = 0.4e-3;
      s.pitch = 1.2e-3;
      cases.push({ what: 'pitch', spec: s, reason: 'pitchTransfer' });
    }
    {
      // area ratio above the fitted ceiling (0.186)
      const s = refSpec(1.0);
      s.pitch = 2e-3;
      cases.push({ what: 'area ratio', spec: s, reason: 'areaRatioTransfer' });
    }
    {
      // jet count past the fitted 36
      const s = refSpec(1.0);
      s.jets = 100;
      cases.push({ what: 'jet count', spec: s, reason: 'jetCountTransfer' });
    }
    {
      // in-database geometry but the product's density ratio
      const s = refSpec(2.0);
      s.nozzleDiameter = 0.79e-3;
      s.pitch = 8.47e-3;
      s.standoff = 4.724e-3;
      cases.push({ what: 'density ratio', spec: s, reason: 'densityRatioTransfer' });
    }
    for (const c of cases) {
      const r = jetChfMultiplier(c.spec, sat);
      expect(r.applied, `${c.what}: ${reasonsOf(r)}`).toBe(true);
      expect(r.multiplier, c.what).toBeGreaterThan(1.0);
      expect(r.reasons, `${c.what}: ${reasonsOf(r)}`).toContain(c.reason);
      expect(isJetChfHardDrop(c.reason as never), c.what).toBe(false);
    }
  });

  // --- 13. the hard-drop class -------------------------------------------------------------------
  it('hard-drop: every withdrawal returns EXACTLY 1.0 and says why', () => {
    const sat = designSat();
    const cases: { what: string; spec: FloodedJetSpec; sat: JetChfSat; reason: string }[] = [];
    {
      // Zuber unavailable (sigma invalid) — composes with the D-V4-8 chfEvaluable guard
      cases.push({ what: 'zuber unavailable', spec: refSpec(1.0), sat: { ...sat, sigma: Number.NaN }, reason: 'zuberUnavailable' });
    }
    {
      // degenerate correlation geometry: the nozzle cannot fit its own cell
      const s = refSpec(1.0);
      s.nozzleDiameter = 8e-3;
      s.pitch = 2e-3;
      cases.push({ what: 'geometry degenerate', spec: s, sat, reason: 'geometryDegenerate' });
    }
    {
      // degenerate footprint
      const s = refSpec(1.0);
      s.target = { ...s.target, w: 0 };
      cases.push({ what: 'degenerate target', spec: s, sat, reason: 'targetRange' });
    }
    {
      // zero jets
      const s = refSpec(1.0);
      s.jets = 0;
      cases.push({ what: 'jet count zero', spec: s, sat, reason: 'specInvalid' });
    }
    for (const c of cases) {
      const r = jetChfMultiplier(c.spec, c.sat);
      expect(r.applied, `${c.what}: ${reasonsOf(r)}`).toBe(false);
      expect(r.multiplier, c.what).toBe(1.0);
      expect(r.reasons, `${c.what}: ${reasonsOf(r)}`).toContain(c.reason);
      expect(isJetChfHardDrop(c.reason as never), c.what).toBe(true);
    }
    // The override cannot resurrect a jet with nowhere to land.
    const ovNoTarget = refSpec(1.0);
    ovNoTarget.target = { ...ovNoTarget.target, d: 0 };
    ovNoTarget.chfMultiplier = 2.0;
    const r = jetChfMultiplier(ovNoTarget, sat);
    expect(r.applied).toBe(false);
    expect(r.reasons, reasonsOf(r)).toContain('targetRange');
  });

  // --- 14. contract invariants over a wide sweep -------------------------------------------------
  it('contract sweep: multiplier in [1, cap], applied ⇔ no hard-drop reason, capped ⇒ 3.0', () => {
    const sat = designSat();
    const velocities = [1e-6, 0.05, 0.2, 1.0, 2.5, 9.99, 10.08, 25.0, 1e6];
    const diameters = [1e-5, 0.4e-3, 1e-3, 2.06e-3, 6e-3, 2e-2];
    const pitches = [0.5e-3, 3e-3, 5e-3, 25e-3, 0.5];
    const standoffs = [1e-4, 0.5e-3, 4e-3, 12e-3, 29.999e-3, 30e-3, 0.2];
    let applied = 0;
    let dropped = 0;
    for (const v of velocities)
      for (const d of diameters)
        for (const p of pitches)
          for (const h of standoffs) {
            const s = refSpec(v);
            s.nozzleDiameter = d;
            s.pitch = p;
            s.standoff = h;
            const r = jetChfMultiplier(s, sat);
            const tag = `U=${v} D=${d} p=${p} H=${h}`;
            expect(Number.isFinite(r.multiplier), tag).toBe(true);
            expect(r.multiplier, tag).toBeGreaterThanOrEqual(1.0);
            expect(r.multiplier, tag).toBeLessThanOrEqual(JET_CHF_MULTIPLIER_CAP);
            if (!r.applied) expect(r.multiplier, tag).toBe(1.0);
            // applied === false ⇔ a hard-drop reason is present.
            expect(r.reasons.some(isJetChfHardDrop), tag).toBe(!r.applied);
            if (r.capped) expect(r.multiplier, tag).toBe(3.0);
            if (r.applied) applied++;
            else dropped++;
          }
    // Both arms exercised — a sweep that only ever drops proves nothing about the applied arm.
    expect(applied).toBeGreaterThanOrEqual(40);
    expect(dropped).toBeGreaterThanOrEqual(40);
  });

  // --- 15. determinism ---------------------------------------------------------------------------
  it('determinism: two evaluations are bit-identical', () => {
    const a = jetChfMultiplier(refSpec(1.0), designSat());
    const b = jetChfMultiplier(refSpec(1.0), designSat());
    expect(b).toEqual(a);
  });
});
