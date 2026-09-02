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
import { FLOODED_JET_COUNT_MAX, type FloodedJetSpec } from '../../types';
import {
  JET_CELL_MISMATCH_TOLERANCE,
  JET_CHF_MULTIPLIER_CAP,
  JET_STANDOFF_POOL_LIMIT_M,
  JET_VELOCITY_FLOOR,
  isJetChfHardDrop,
  jetArrayShape,
  jetChfMultiplier,
  jetChfRawMultiplier,
  jetStandoffPoolLimit,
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
 * aimed at a **15x15 mm** footprint.
 *
 * THE FOOTPRINT IS PART OF THE ARRAY NOW (review A-2). A_r is evaluated as N·A_n/A_s on the
 * credited surface, so the target rect is a correlation input, not decoration. 15x15 mm is the
 * array's OWN tiled area (3·5 mm square), which makes this spec REALIZABLE on three counts at
 * once: the 11 mm outer-bore envelope fits, the cells tile the rect exactly (mismatch 0), and —
 * because N·pitch² === A_s — the new A_r equals the old A_n/pitch² BIT-FOR-BIT. That last property
 * is why every realized value below is unchanged from the pre-remediation suite: the numbers did
 * not move, the geometry stopped lying. (The 10x10 mm footprint this spec used before was NOT
 * realizable: a 3x3 array on a 5 mm pitch has an 11 mm outer-bore envelope, while its nine cells
 * tile 225 mm² over a 100 mm² rect, a 2.25x mismatch.)
 */
function refSpec(un = 1.0): FloodedJetSpec {
  return {
    jets: 9,
    nozzleDiameter: 1e-3,
    nozzleVelocity: un,
    pitch: 5e-3,
    standoff: 4e-3,
    target: { x: 0.005, y: 0.005, w: 0.015, d: 0.015 },
  };
}

/**
 * The next representable double ABOVE `v` (v > 0). JS has no std::nextafter, so this walks the
 * IEEE-754 bit pattern by one — which is exactly what the native twin's std::nextafter(v, +inf)
 * does, so the two engines probe the SAME boundary at the SAME resolution. Used by the E12ε F1
 * nozzle-overlap boundary pin, where "one ulp of overlap" is the whole point.
 */
function nextAfterUp(v: number): number {
  const buf = new ArrayBuffer(8);
  const view = new DataView(buf);
  view.setFloat64(0, v);
  view.setBigUint64(0, view.getBigUint64(0) + 1n);
  return view.getFloat64(0);
}

/**
 * The cell-tiling footprint for `jets` nozzles at `pitch` — the rect that makes (N, pitch, target)
 * describe ONE array and contains the full bore envelope whenever nozzleDiameter <= pitch. Used
 * by every geometry below that varies the array, so no test silently re-introduces defect A-2.
 */
function tilingTarget(jets: number, pitch: number): FloodedJetSpec['target'] {
  const sh = jetArrayShape(jets);
  return { x: 0, y: 0, w: sh.rows * pitch, d: sh.cols * pitch };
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
// A-3: the SAME in-database jet height (H = 4.724 mm, the R-134a rig's own) at the database's
// other two nozzle diameters. These are the rows the single clean pin was missing.
const REALIZED_IN_DB_D040_RAW = 0.82904276812138089; // D_n 0.40 mm -> f_arr 0.525
const REALIZED_IN_DB_D206 = 2.6960390584143292; // D_n 2.06 mm -> f_arr 1
// A-4: the in-envelope floor pin (D_n 0.40 mm / pitch 20 mm / N 9 / U_n 0.125 m/s / H 2 mm).
const REALIZED_FLOOR_RAW = 0.22559147852996736;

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
    // A-1: the STANDING configuration transfer. The correlation is fitted on CONFINED jets and
    // this product is an unconfined open-pool jet, which [P2] §2.1 calls the LOWER-CHF
    // configuration — an optimistic-direction transfer that no geometry can remove.
    expect(r.reasons, reasonsOf(r)).toContain('configurationTransfer');
    expect(isJetChfHardDrop('configurationTransfer')).toBe(false);
    expect(r.reasons[0], reasonsOf(r)).toBe('configurationTransfer');
    expect(r.floored).toBe(false);
  });

  // --- 1b. the configuration transfer is STANDING, not conditional ------------------------------
  // A-1's whole point is that this disclosure cannot be engineered away. Pin it on the ONE geometry
  // that is otherwise completely in-envelope: if some future band-widening silences every other
  // reason, this must still fire.
  it('configuration transfer: fires ALONE on a fully in-database credit, and never on the override path', () => {
    const s = refSpec(2.0);
    s.nozzleDiameter = 0.79e-3;
    s.pitch = 8.47e-3;
    s.standoff = 4.724e-3;
    s.target = tilingTarget(9, 8.47e-3);
    const r = jetChfMultiplier(s, inDatabaseSat());
    expect(r.applied).toBe(true);
    expect(r.reasons, reasonsOf(r)).toEqual(['configurationTransfer']);
    // ...and it is bypassed on the escape-hatch path, where no correlation value was transferred.
    const ro = jetChfMultiplier({ ...s, chfMultiplier: 2.0 }, inDatabaseSat());
    expect(ro.reasons, reasonsOf(ro)).not.toContain('configurationTransfer');
  });

  // --- 1c. A-2(ii) the array-shape assumption, pinned -------------------------------------------
  // The shape rule is the one assumption the envelope gate rests on, so it is pinned directly rather
  // than inferred from which specs happen to drop. Every array the D&M database used is square and
  // must come back square; primes must degenerate to the 1-D line.
  it('array shape: nearest-square factorization, primes degenerate to the 1-D line', () => {
    const rows: [number, number, number][] = [
      [1, 1, 1], [2, 1, 2], [4, 2, 2], [7, 1, 7], [9, 3, 3],
      [12, 3, 4], [16, 4, 4], [36, 6, 6], [100, 10, 10],
    ];
    for (const [jets, r, c] of rows) {
      const sh = jetArrayShape(jets);
      expect(sh, `N = ${jets}`).toEqual({ rows: r, cols: c });
      expect(sh.rows * sh.cols, `N = ${jets}`).toBe(jets);
      expect(sh.rows, `N = ${jets}`).toBeLessThanOrEqual(sh.cols);
    }
  });

  // --- 1d. A-2(ii) the OUTER-BORE ENVELOPE gate -------------------------------------------------
  it('outer-bore envelope: an array that cannot fit its footprint is a HARD DROP', () => {
    const sat = designSat();
    // The reference envelope is (3-1)·5 + 1 = 11 mm; equality fits, one hundredth mm less does not.
    const fits = refSpec(1.0);
    const referenceEnvelope = (3 - 1) * fits.pitch + fits.nozzleDiameter;
    fits.target = { x: 0, y: 0, w: referenceEnvelope, d: 15e-3 };
    expect(jetChfMultiplier(fits, sat).applied).toBe(true);
    const tooSmall = refSpec(1.0);
    tooSmall.target = { x: 0, y: 0, w: referenceEnvelope - 0.01e-3, d: 15e-3 };
    const rt = jetChfMultiplier(tooSmall, sat);
    expect(rt.applied, reasonsOf(rt)).toBe(false);
    expect(rt.multiplier).toBe(1.0);
    expect(rt.reasons, reasonsOf(rt)).toContain('footprintSpan');
    expect(isJetChfHardDrop('footprintSpan')).toBe(true);

    // ORIENTATION-AGNOSTIC: the longer array count takes the longer side of the rect. A 1x7 array
    // needs 1 x 31 mm, including the full first and last bores; equality fits in either rotation.
    const line = refSpec(1.0);
    line.jets = 7;
    const lineEnvelopeShort = line.nozzleDiameter;
    const lineEnvelopeLong = (line.jets - 1) * line.pitch + line.nozzleDiameter;
    for (const target of [
      { x: 0, y: 0, w: lineEnvelopeShort, d: lineEnvelopeLong },
      { x: 0, y: 0, w: lineEnvelopeLong, d: lineEnvelopeShort },
    ]) {
      expect(jetChfMultiplier({ ...line, target }, sat).applied).toBe(true);
    }

    // ADVERSARIAL PAIR: these rotations have the same area and aspect ratio, and their 30 mm long
    // side exactly admits the centre span. The old span-only gate applied credit to both, despite
    // the terminal bores extending the physical envelope to 31 mm.
    const adversarialTargets = [
      { x: 0, y: 0, w: lineEnvelopeShort, d: (line.jets - 1) * line.pitch },
      { x: 0, y: 0, w: (line.jets - 1) * line.pitch, d: lineEnvelopeShort },
    ];
    expect(adversarialTargets[0].w * adversarialTargets[0].d).toBe(
      adversarialTargets[1].w * adversarialTargets[1].d,
    );
    expect(Math.max(adversarialTargets[0].w, adversarialTargets[0].d) /
      Math.min(adversarialTargets[0].w, adversarialTargets[0].d)).toBe(
      Math.max(adversarialTargets[1].w, adversarialTargets[1].d) /
        Math.min(adversarialTargets[1].w, adversarialTargets[1].d),
    );
    for (const target of adversarialTargets) {
      const r = jetChfMultiplier({ ...line, target }, sat);
      expect(r.applied, reasonsOf(r)).toBe(false);
      expect(r.multiplier).toBe(1.0);
      expect(r.reasons, reasonsOf(r)).toContain('footprintSpan');
    }

    // THE CONCRETE DEFECT A-2 FOUND: the three shipped jet goldens' ORIGINAL array — a 3x3 at a
    // 5 mm pitch aimed at the 9 x 60 mm wall band. It must hard-drop.
    const oldFixture = refSpec(1.0);
    oldFixture.target = { x: 0, y: 0, w: 9e-3, d: 60e-3 };
    expect(jetChfMultiplier(oldFixture, sat).reasons).toContain('footprintSpan');
  });

  // --- 1e. A-2(iii) the cell-consistency warn ---------------------------------------------------
  it('cell consistency: the MAE-derived tolerance bites, and the paper rigs sit at zero', () => {
    const sat = designSat();
    // The reference array tiles 225 mm²; the tolerance 0.81 puts the trip point at 407.25 mm².
    // 15 x 27 mm (405 mm², mismatch 0.800) is silent; 15 x 28 mm (420 mm², 0.867) fires.
    const inTol = refSpec(1.0);
    inTol.target = { x: 0, y: 0, w: 15e-3, d: 27e-3 };
    const ri = jetChfMultiplier(inTol, sat);
    expect(ri.applied).toBe(true);
    expect(ri.reasons, reasonsOf(ri)).not.toContain('cellConsistencyTransfer');
    const outTol = refSpec(1.0);
    outTol.target = { x: 0, y: 0, w: 15e-3, d: 28e-3 };
    const ro = jetChfMultiplier(outTol, sat);
    expect(ro.applied).toBe(true);
    expect(ro.reasons, reasonsOf(ro)).toContain('cellConsistencyTransfer');
    expect(isJetChfHardDrop('cellConsistencyTransfer')).toBe(false);
    expect(JET_CELL_MISMATCH_TOLERANCE).toBe(0.81);
    // D&M define L_c = L_h/sqrt(N), so N·L_c² === A_s identically — evaluated on the 3x3 Large
    // rig rather than asserted.
    const paper = refSpec(2.0);
    paper.nozzleDiameter = 0.79e-3;
    paper.pitch = 8.47e-3;
    paper.standoff = 4.724e-3;
    paper.target = tilingTarget(9, 8.47e-3);
    expect(jetChfMultiplier(paper, inDatabaseSat()).reasons).not.toContain('cellConsistencyTransfer');
  });

  // --- 2. the module can produce a CLEAN credit ------------------------------------------------
  // If every real run warns, a hardcoded-on warning would be indistinguishable from a working
  // envelope test. This pin evaluates a fully in-database configuration and demands silence.
  it('in-database: a fully in-envelope configuration gets a credit with no NUMERIC warning', () => {
    const s = refSpec(2.0);
    s.nozzleDiameter = 0.79e-3; // a database nozzle
    s.pitch = 8.47e-3; // the D&M "3x3 Large" jet cell
    s.standoff = 4.724e-3; // the database jet height (H/D_n = 5.98)
    s.target = tilingTarget(9, 8.47e-3); // the rig's own 25.41 mm heater (A-2: A_s is an input)
    const r = jetChfMultiplier(s, inDatabaseSat());
    expect(r.applied, reasonsOf(r)).toBe(true);
    // The ONLY reason that may fire here is the standing configuration transfer, which is a
    // property of the product and not of this geometry (A-1). Every NUMERIC envelope test passes.
    expect(r.reasons, reasonsOf(r)).toEqual(['configurationTransfer']);
    expectRel(r.multiplier, REALIZED_IN_DATABASE);
  });

  // --- 2b. A-3: the composed derate does NOT reproduce the fitted database ----------------------
  // The pin above sits at the one database nozzle where the derate is inert (6.2 · 0.79 =
  // 4.898 mm > H = 4.724 mm, so f_arr = 1). At the database's OTHER two nozzles, at that same
  // database H: D_n = 2.06 mm keeps f_arr = 1, while D_n = 0.40 mm gets a 47.5 % velocity derate
  // AND a 47.5 % excess fade — applied silently to a configuration the model itself declares
  // in-database (H/D_n = 4.724/0.40 = 11.81 IS JET_STANDOFF_RATIO_MAX, the R-134a rig's own
  // corner). There Eq. (9) gives 0.829 and the composed model FLOORS to 1.0: the shipped
  // composition under-predicts its own fitted database by up to ~32 % at the H/D_n edge. That is
  // the CONSERVATIVE direction for a ceiling, which is why it is disclosed rather than fixed.
  it('in-database: the composed derate fires INSIDE the database and under-predicts it', () => {
    const base = refSpec(2.0);
    base.pitch = 8.47e-3;
    base.standoff = 4.724e-3;
    base.target = tilingTarget(9, 8.47e-3);

    const big = { ...base, nozzleDiameter: 2.06e-3 };
    const rb = jetChfMultiplier(big, inDatabaseSat());
    expectRel(rb.arrivalFraction, 1.0);
    expectRel(rb.multiplier, REALIZED_IN_DB_D206);

    const small = { ...base, nozzleDiameter: 0.4e-3 };
    const rs = jetChfMultiplier(small, inDatabaseSat());
    // The model DECLARES this configuration in-database...
    expect(rs.reasons, reasonsOf(rs)).not.toContain('standoffRatioTransfer');
    // ...and derates it by half anyway.
    expectRel(rs.arrivalFraction, (6.2 * 0.4) / 4.724);
    expectRel(rs.rawMultiplier, REALIZED_IN_DB_D040_RAW);
    expect(rs.applied).toBe(true);
    expect(rs.floored).toBe(true);
    expect(rs.multiplier).toBe(1.0);
  });

  // --- 3. the velocity exponent (U^0.446, exact) -----------------------------------------------
  // U appears nowhere else in Eq. (9) (L_ch is U-independent), so the raw-multiplier ratio over a
  // 4x velocity change is EXACTLY 4^0.446. Pinning the ratio kills a wrong C2 even if someone
  // re-baselines the absolute values.
  it('velocity exponent: M(U 2)/M(U 0.5) == 4^0.446 == 1 - 2·C2', () => {
    const sat = designSat();
    // A_s = the reference array's own tiling footprint (A-2): 3·5 mm square.
    const m2 = jetChfRawMultiplier(2.0, 1e-3, 5e-3, 9, 225e-6, sat);
    const m05 = jetChfRawMultiplier(0.5, 1e-3, 5e-3, 9, 225e-6, sat);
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
    // A-2: the two arrays are compared on THEIR OWN tiling footprints (3·5 mm and 3·10 mm square),
    // which is what "the same array at a coarser pitch" physically means — a coarser array covers
    // more surface. Holding A_s fixed while stretching the pitch would compare a realizable array
    // with an unrealizable one and would silently drop the A_r decay out of the comparison.
    const m5 = jetChfRawMultiplier(1.0, 1e-3, 5e-3, 9, 225e-6, sat);
    const m10 = jetChfRawMultiplier(1.0, 1e-3, 10e-3, 9, 900e-6, sat);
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
  it('pool limit: min(30 mm, 25·D_n) drops the credit to EXACTLY 1.0, and the gate is what does it', () => {
    const sat = designSat();
    // A-7: the gate is min(30 mm, 25·D_n). At the reference D_n = 1 mm the DIMENSIONLESS arm binds
    // first, at 25 mm; at D_n = 5 mm the absolute observed 30 mm binds.
    expect(jetStandoffPoolLimit(1e-3)).toBe(25e-3);
    expect(jetStandoffPoolLimit(5e-3)).toBe(30e-3);
    const dead = refSpec(2.0);
    dead.standoff = 25e-3;
    const rd = jetChfMultiplier(dead, sat);
    expect(rd.applied, reasonsOf(rd)).toBe(false);
    expect(rd.multiplier).toBe(1.0); // bit-equal to no-jet
    expect(rd.reasons, reasonsOf(rd)).toContain('standoffPoolLimit');
    expect(isJetChfHardDrop('standoffPoolLimit')).toBe(true);
    // The gate BITES: just inside it a real credit survives, so the drop above is the rule firing
    // rather than the correlation having quietly decayed to nothing on its own.
    const alive = refSpec(2.0);
    alive.standoff = 24.9e-3;
    const ra = jetChfMultiplier(alive, sat);
    expect(ra.applied).toBe(true);
    expect(ra.multiplier).toBeGreaterThan(1.15);
    // ...and the surviving credit is small, which is the whole point of the excess fade: a
    // velocity-only derate would hand out ~1.93 here.
    expect(ra.multiplier).toBeLessThan(1.3);
    // The dimensionless arm on a nozzle where it CHANGES the answer: at D_n = 0.5 mm the gate moves
    // to 12.5 mm, so a 12.5 mm standoff the old absolute-30 mm rule would have credited is now
    // correctly called pool boiling. Both sides pinned so the arm cannot be no-op'd.
    const fine = refSpec(2.0);
    fine.nozzleDiameter = 0.5e-3;
    fine.standoff = 12.4e-3;
    expect(jetChfMultiplier(fine, sat).applied).toBe(true);
    fine.standoff = 12.5e-3;
    expect(jetChfMultiplier(fine, sat).reasons).toContain('standoffPoolLimit');
    expect(12.5e-3).toBeLessThan(JET_STANDOFF_POOL_LIMIT_M);
  });

  // --- 7. the cap is LOAD-BEARING --------------------------------------------------------------
  it('cap: binds at 2 m/s and 5 m/s on the reference array, and the flag discriminates', () => {
    const sat = designSat();
    // The raw value is pinned so the test records how far the cap had to reach: a cap test whose
    // raw value never exceeds the cap is vacuous.
    const raw = jetChfRawMultiplier(5.0, 1e-3, 5e-3, 9, 225e-6, sat);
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

  // --- 7b. THE FLOOR IS THE SECOND LOAD-BEARING CLAMP (review A-4) -------------------------------
  // At a coarse, slow array Eq. (9) predicts LESS than Zuber. The floor must hold the multiplier at
  // exactly 1.0 with the credit still declared applied — a jet is never allowed to make the plate
  // look worse than no jet at all — AND it must say so, exactly as the cap does.
  //
  // THE GEOMETRY IS STRICTLY IN-ENVELOPE, deliberately. The previous pin used pitch 40 mm, outside
  // JET_PITCH_MAX = 25.4 mm, which made the floor read as a pathological guard. It is not: over a
  // strictly in-envelope sweep at this design pool state more than half the sampled geometries land
  // here (see the contract sweep's realized floored count), a LARGER share of the declared envelope
  // than the cap covers.
  it('floor: a sub-unity correlation value is floored to EXACTLY 1.0, flagged, and still applied', () => {
    const weakButLegal = refSpec(0.125); // the fitted velocity FLOOR
    weakButLegal.nozzleDiameter = 0.4e-3; // a database nozzle
    weakButLegal.pitch = 20e-3; // inside JET_PITCH_MAX = 25.4 mm
    weakButLegal.standoff = 2e-3; // inside 6.2·D_n = 2.48 mm -> f_arr = 1
    weakButLegal.target = tilingTarget(9, 20e-3); // its own 60 x 60 mm tiling footprint
    const r = jetChfMultiplier(weakButLegal, designSat());
    // Every numeric band is satisfied: the ONLY reasons allowed alongside the floor are the two
    // standing ones (configuration transfer + this product's permanent density-ratio transfer).
    expect(r.reasons.slice().sort(), reasonsOf(r)).toEqual(
      ['configurationTransfer', 'densityRatioTransfer', 'floored'].sort(),
    );
    expectRel(r.arrivalVelocity, JET_VELOCITY_FLOOR);
    expectRel(r.rawMultiplier, REALIZED_FLOOR_RAW);
    expect(r.applied).toBe(true);
    expect(r.multiplier).toBe(1.0);
    // The cap's machinery, mirrored — this is what A-4 asked for and a bare clamp would fail.
    expect(r.floored).toBe(true);
    expect(isJetChfHardDrop('floored')).toBe(false);
    // `floored` DISCRIMINATES rather than being always-on, and never coexists with `capped`.
    const r1 = jetChfMultiplier(refSpec(1.0), designSat());
    expect(r1.floored).toBe(false);
    const rc = jetChfMultiplier(refSpec(5.0), designSat());
    expect(rc.capped).toBe(true);
    expect(rc.floored).toBe(false);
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
    // U_n 0.4 m/s at H = 20 mm ⇒ f_arr = 0.31 ⇒ U_arr = 0.124 m/s, just under the 0.125 floor —
    // and H = 20 mm is strictly INSIDE the D_n-aware pool gate (25 mm at D_n = 1 mm, A-7), so this
    // pin exercises the arrival floor and not the gate above it.
    const faint = refSpec(0.4);
    faint.standoff = 20e-3;
    const r = jetChfMultiplier(faint, sat);
    expect(r.applied, reasonsOf(r)).toBe(false);
    expect(r.multiplier).toBe(1.0);
    expect(r.reasons).toEqual(['arrivalVelocityFloor']); // the drop is reported ALONE, no noise
    expectRel(r.arrivalVelocity, 0.124);
    // The floor BITES: a hair more nozzle velocity and the credit survives.
    const justAlive = refSpec(0.41);
    justAlive.standoff = 20e-3;
    const ra = jetChfMultiplier(justAlive, sat);
    expect(ra.applied).toBe(true);
    expectRel(ra.arrivalVelocity, 0.1271);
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

    // No penalty: an override below 1 is floored, but it is still a user-declared jet — and the
    // floor reports itself here exactly as it does on the correlation path (A-4).
    const weak = refSpec(1.0);
    weak.chfMultiplier = 0.8;
    const rw = jetChfMultiplier(weak, sat);
    expect(rw.applied).toBe(true);
    expect(rw.multiplier).toBe(1.0);
    expect(rw.floored).toBe(true);
    expect(rw.reasons, reasonsOf(rw)).toEqual(['override', 'floored']);
    expect(rw.rawMultiplier).toBe(0); // still never evaluated the correlation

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

  // --- 11b. E12γ (R1): the FROM-CYCLE drive, and the plate engine's backstop against it ---------
  // The plate engine never learns what a cycle is. Its ONE new piece of knowledge is that
  // `fromCycle` is a drive it cannot resolve, so a spec still carrying it was not successfully
  // resolved — and the honest answer is to withdraw the credit and SAY WHY, not to invent a flow.
  // Native twin: jet_chf_test.cpp fromCycleBackstop().
  it('fromCycle: an unresolved from-cycle drive is a HARD-DROP naming its own reason', () => {
    const sat = designSat();

    // (a) THE BACKSTOP. fromCycle alone, reaching the plate engine unresolved.
    const cyc: FloodedJetSpec = { ...refSpec(1.0), nozzleVelocity: undefined, fromCycle: true };
    const r = jetChfMultiplier(cyc, sat);
    expect(r.applied, reasonsOf(r)).toBe(false);
    expect(r.multiplier).toBe(1.0); // EXACTLY 1 — bit-equal to the no-jet ceiling
    expect(r.reasons, reasonsOf(r)).toContain('fromCycleUnresolved');
    // One answer, the specific one: the generic reason must NOT also be reported.
    expect(r.reasons, reasonsOf(r)).not.toContain('specInvalid');
    expect(isJetChfHardDrop('fromCycleUnresolved')).toBe(true);
    // The union member IS the native cryo::plate::toString(JetChfReason) spelling — the string the
    // JET_CHF_DROPPED message quotes verbatim in both engines.
    expect(([...r.reasons] as string[])).toStrictEqual(['fromCycleUnresolved']);
    // The unresolved drive reports NO velocity — there was none to report.
    expect([r.nozzleVelocity, r.arrivalVelocity, r.rawMultiplier]).toStrictEqual([0, 0, 0]);

    // (b) TWO DRIVES is a DIFFERENT failure and gets a different answer. `fromCycle` alongside an
    // authored drive is ambiguous — nothing anywhere says which wins — so it is plain specInvalid,
    // and reporting fromCycleUnresolved there would send the user hunting for a missing cycle when
    // the actual defect is in the spec they wrote.
    const cycAndVel: FloodedJetSpec = { ...refSpec(1.0), fromCycle: true };
    const rv = jetChfMultiplier(cycAndVel, sat);
    expect(rv.applied, reasonsOf(rv)).toBe(false);
    expect(rv.reasons, reasonsOf(rv)).toContain('specInvalid');
    expect(rv.reasons, reasonsOf(rv)).not.toContain('fromCycleUnresolved');
    const cycAndFlow: FloodedJetSpec = {
      ...refSpec(1.0),
      nozzleVelocity: undefined,
      volumetricFlow: 1e-5,
      fromCycle: true,
    };
    const rf = jetChfMultiplier(cycAndFlow, sat);
    expect(rf.applied, reasonsOf(rf)).toBe(false);
    expect(rf.reasons, reasonsOf(rf)).toContain('specInvalid');
    expect(rf.reasons, reasonsOf(rf)).not.toContain('fromCycleUnresolved');

    // (c) R3 COMPOSITION, stated as a counterfactual on the SAME spec. Once the coupled layer has
    // rewritten the drive, what remains is the ORDINARY flow-driven path — no new envelope
    // machinery, no new constant, and the realized multiplier is this suite's own anchor value to
    // 1e-12. This is the pin that fails if resolution is ever given a private evaluation path.
    const area = 0.25 * Math.PI * 1e-3 * 1e-3;
    const resolved: FloodedJetSpec = { ...cyc, fromCycle: undefined, volumetricFlow: 9 * area * 1.0 };
    const rr = jetChfMultiplier(resolved, sat);
    expect(rr.applied, reasonsOf(rr)).toBe(true);
    expectRel(rr.multiplier, REALIZED_REF_U1);
    expectRel(rr.nozzleVelocity, 1.0);

    // (d) circulationRatio is INERT ON EVERY EVALUATED PATH. It is a resolution input, consumed
    // entirely by the coupled layer, and the plate engine must not develop an opinion about it
    // where an answer is being COMPUTED. Setting it on an otherwise-ordinary velocity-driven spec
    // must not move one bit — including a value E12δ's classifier calls out of contract, which is
    // the pin that fails if (f)'s reason logic ever leaks into the applied path.
    const withCr: FloodedJetSpec = { ...refSpec(1.0), circulationRatio: 4.0 };
    const rc = jetChfMultiplier(withCr, sat);
    expect(rc.applied).toBe(true);
    expect(rc.multiplier).toBe(jetChfMultiplier(refSpec(1.0), sat).multiplier);
    const withBadCr: FloodedJetSpec = { ...refSpec(1.0), circulationRatio: 99 };
    const rbc = jetChfMultiplier(withBadCr, sat);
    expect(rbc.applied).toBe(true);
    expect(rbc.multiplier).toBe(jetChfMultiplier(refSpec(1.0), sat).multiplier);
    expect(rbc.reasons, reasonsOf(rbc)).not.toContain('circulationRatioOutOfRange');

    // (e) PRECEDENCE, unchanged: the labeled escape hatch bypasses the correlation, and the drive
    // is the correlation's input — so an override still wins over an unresolved from-cycle drive.
    // The user asked for a specific multiplier and no flow is needed to honour it. Pinned rather
    // than left implicit, because it is the one place `fromCycle` does NOT drop.
    const cycOverride: FloodedJetSpec = { ...cyc, chfMultiplier: 2.5 };
    const ro = jetChfMultiplier(cycOverride, sat);
    expect(ro.applied).toBe(true);
    expect(ro.multiplier).toBe(2.5);
    expect(ro.reasons, reasonsOf(ro)).toContain('override');
    expect(ro.reasons, reasonsOf(ro)).not.toContain('fromCycleUnresolved');

    // The override bypasses correlation VALUES, not the from-cycle drive's structural contract.
    // The coupled resolver leaves these malformed specs authored for this classifier to reject;
    // neither ambiguity nor an invalid public-API CR may be laundered into an applied override.
    const ambiguousOverride = jetChfMultiplier(
      { ...cycOverride, nozzleVelocity: 1.0, circulationRatio: 99 },
      sat,
    );
    expect(ambiguousOverride.applied, reasonsOf(ambiguousOverride)).toBe(false);
    expect(ambiguousOverride.reasons, reasonsOf(ambiguousOverride)).toEqual(['specInvalid']);
    const invalidCrOverride = jetChfMultiplier({ ...cycOverride, circulationRatio: 99 }, sat);
    expect(invalidCrOverride.applied, reasonsOf(invalidCrOverride)).toBe(false);
    expect(invalidCrOverride.reasons, reasonsOf(invalidCrOverride)).toEqual([
      'circulationRatioOutOfRange',
    ]);

    // (f) E12δ (#60 AC-3) THE REFUSAL SAYS WHICH REFUSAL IT WAS.
    //
    // Before this, a user who authored CR = 12 and a user whose cycle simply had no readable
    // evaporator-inlet quality received the IDENTICAL sentence — "the drive was not resolved" — so
    // the reason pointed at the wrong cause for one of them. The classifier now separates the one
    // cause that is fully diagnosable from the spec alone (an out-of-contract CR, which every
    // resolver refuses by construction and no cycle state can rescue) from the umbrella.
    //
    // The sweep is the issue's own four classes on ONE otherwise-identical spec, so the CR is the
    // only thing that varies: BELOW the minimum, AT both closed endpoints, ABOVE the maximum, and
    // NON-FINITE. Both directions are pinned — the umbrella must keep its cases, or "name the CR"
    // would have been implemented as "rename the umbrella".
    const crCases: { what: string; cr: number | undefined; named: boolean }[] = [
      { what: 'absent (⇒ the 1.0 floor)', cr: undefined, named: false },
      { what: 'at the closed minimum 1.0', cr: 1, named: false },
      { what: 'mid-range 5.0', cr: 5, named: false },
      { what: 'at the closed maximum 10.0', cr: 10, named: false },
      { what: 'just below the minimum (0.999)', cr: 0.999, named: true },
      { what: 'just above the maximum (10.0001)', cr: 10.0001, named: true },
      { what: 'zero', cr: 0, named: true },
      { what: 'negative', cr: -1, named: true },
      { what: 'NaN', cr: Number.NaN, named: true },
      { what: '+infinity', cr: Number.POSITIVE_INFINITY, named: true },
      { what: '-infinity', cr: Number.NEGATIVE_INFINITY, named: true },
    ];
    for (const { what, cr, named } of crCases) {
      const s: FloodedJetSpec = {
        ...refSpec(1.0),
        nozzleVelocity: undefined,
        fromCycle: true,
        ...(cr === undefined ? {} : { circulationRatio: cr }),
      };
      const rcr = jetChfMultiplier(s, sat);
      expect(rcr.applied, what).toBe(false);
      expect(rcr.multiplier, what).toBe(1.0);
      // Exactly one reason, and exactly the right one — a set assertion, so a classifier that
      // reported BOTH spellings to be safe fails here too.
      expect([...rcr.reasons] as string[], `${what}: ${reasonsOf(rcr)}`).toStrictEqual([
        named ? 'circulationRatioOutOfRange' : 'fromCycleUnresolved',
      ]);
    }

    // …and the two registry rows the new reason has to occupy, exactly as fromCycleUnresolved does.
    expect(isJetChfHardDrop('circulationRatioOutOfRange')).toBe(true);

    // AMBIGUITY STILL OUTRANKS IT: two drives is a spec error the user can see in their own spec,
    // and it is reported as one even when the CR is also out of contract. The new reason is a
    // refinement of the from-cycle-ALONE refusal, not a new top-level classifier.
    const ambiguous: FloodedJetSpec = { ...refSpec(1.0), fromCycle: true, circulationRatio: 99 };
    const ramb = jetChfMultiplier(ambiguous, sat);
    expect(ramb.applied, reasonsOf(ramb)).toBe(false);
    expect(ramb.reasons, reasonsOf(ramb)).toContain('specInvalid');
    expect(ramb.reasons, reasonsOf(ramb)).not.toContain('circulationRatioOutOfRange');
  });

  // --- 12. the transfer-warn class fires without withdrawing the credit -------------------------
  it('transfer-warn: every band crossing warns and the credit SURVIVES', () => {
    const sat = designSat();
    const cases: { what: string; spec: FloodedJetSpec; reason: string }[] = [];
    // EVERY spec below carries its own tiling footprint (A-2): a transfer-warn case must exercise
    // the band it names, not trip the span hard-drop on the way in.
    {
      // nozzle outside the fitted set (0.40-2.06 mm)
      const s = refSpec(1.0);
      s.nozzleDiameter = 3e-3;
      s.pitch = 12e-3;
      s.standoff = 12e-3;
      s.target = tilingTarget(9, 12e-3);
      cases.push({ what: 'nozzle diameter', spec: s, reason: 'nozzleDiameterTransfer' });
    }
    {
      // jet-cell side below the fitted range (1.41-25.4 mm)
      const s = refSpec(1.0);
      s.nozzleDiameter = 0.4e-3;
      s.pitch = 1.2e-3;
      s.target = tilingTarget(9, 1.2e-3);
      cases.push({ what: 'pitch', spec: s, reason: 'pitchTransfer' });
    }
    {
      // area ratio above the fitted ceiling (0.186)
      const s = refSpec(1.0);
      s.pitch = 2e-3;
      s.target = tilingTarget(9, 2e-3);
      cases.push({ what: 'area ratio', spec: s, reason: 'areaRatioTransfer' });
    }
    {
      // jet count past the fitted 36
      const s = refSpec(1.0);
      s.jets = 100;
      s.target = tilingTarget(100, 5e-3);
      cases.push({ what: 'jet count', spec: s, reason: 'jetCountTransfer' });
    }
    {
      // in-database geometry but the product's density ratio
      const s = refSpec(2.0);
      s.nozzleDiameter = 0.79e-3;
      s.pitch = 8.47e-3;
      s.standoff = 4.724e-3;
      s.target = tilingTarget(9, 8.47e-3);
      cases.push({ what: 'density ratio', spec: s, reason: 'densityRatioTransfer' });
    }
    {
      // A-2(iii): the array fits but its cells and the credited surface disagree in area
      const s = refSpec(1.0);
      s.target = { x: 0, y: 0, w: 15e-3, d: 28e-3 };
      cases.push({ what: 'cell consistency', spec: s, reason: 'cellConsistencyTransfer' });
    }
    {
      // A-1: the standing configuration transfer, in the same class-membership loop as the rest
      cases.push({ what: 'configuration', spec: refSpec(1.0), reason: 'configurationTransfer' });
    }
    for (const c of cases) {
      const r = jetChfMultiplier(c.spec, sat);
      expect(r.applied, `${c.what}: ${reasonsOf(r)}`).toBe(true);
      expect(r.multiplier, c.what).toBeGreaterThan(1.0);
      expect(r.reasons, `${c.what}: ${reasonsOf(r)}`).toContain(c.reason);
      expect(isJetChfHardDrop(c.reason as never), c.what).toBe(false);
    }
  });

  it('enforces the shared integral jet-count domain before correlation or override', () => {
    const sat = designSat();
    const invalid = [0, 1.5, Number.NaN, Number.POSITIVE_INFINITY, Number.NEGATIVE_INFINITY,
      FLOODED_JET_COUNT_MAX + 1];
    for (const jets of invalid) {
      const spec = { ...refSpec(1.0), jets, chfMultiplier: 2 };
      const r = jetChfMultiplier(spec, sat);
      expect(r.applied, `N=${jets}`).toBe(false);
      expect(r.multiplier, `N=${jets}`).toBe(1);
      expect(r.reasons, `N=${jets}`).toEqual(['specInvalid']);
    }

    for (const jets of [1, FLOODED_JET_COUNT_MAX]) {
      const spec = { ...refSpec(1.0), jets, chfMultiplier: 2 };
      const r = jetChfMultiplier(spec, sat);
      expect(r.applied, `N=${jets}`).toBe(true);
      expect(r.multiplier, `N=${jets}`).toBe(2);
      expect(r.reasons, `N=${jets}`).toEqual(['override']);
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
    {
      // A-2(ii): the array cannot be laid out inside the surface the credit is stamped on
      const s = refSpec(1.0);
      s.target = { x: 0, y: 0, w: 6e-3, d: 6e-3 }; // outer-bore envelope is 11 x 11 mm
      cases.push({ what: 'footprint envelope', spec: s, sat, reason: 'footprintSpan' });
    }
    {
      // E12ε F1: overlapping bores. Inside this table so the hard-drop CONTRACT (exactly 1.0,
      // applied false, classified hard-drop) is asserted for the new reason too, not just its
      // boundary. 6 mm on a 5 mm pitch, on a footprint wide enough that A_r stays < 1.
      const s = refSpec(1.0);
      s.nozzleDiameter = 6e-3;
      s.target = { x: 0, y: 0, w: 60e-3, d: 60e-3 };
      cases.push({ what: 'nozzle overlap', spec: s, sat, reason: 'nozzleOverlap' });
    }
    {
      // E12ε F3: an unindexable footprint rect.
      const s = refSpec(1.0);
      s.target = { x: 0, y: 0, w: 1e17, d: 15e-3 };
      cases.push({ what: 'unindexable target rect', spec: s, sat, reason: 'targetRange' });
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

  // --- 13b. E12ε finding 1: OVERLAPPING NOZZLES ARE PHYSICALLY IMPOSSIBLE ------------------------
  // D_n > pitch means adjacent nozzle bores intersect: the "array" cannot be drilled, so Eq. (9)
  // would be evaluated on a geometry no rig can be built to. HARD DROP — and the boundary is
  // EQUALITY-INCLUSIVE, because D_n === pitch is tangent bores, which IS buildable. Tested at the
  // tightest resolution f64 has: the pitch itself, and the next representable double above it.
  //
  // The gate this does NOT duplicate: 'geometryDegenerate' (√2·L_c − D_n ≤ 0) only bites at
  // D_n ≥ √2·pitch. The band pitch < D_n < √2·pitch — a 41 % window of unbuildable arrays —
  // evaluated and published an applied credit. Native twin: jet_chf_test.cpp nozzleOverlapBoundary.
  it('nozzle overlap: D == pitch is ALLOWED (tangent), D == pitch + 1 ulp is DROPPED', () => {
    const sat = designSat();
    const pitch = 5e-3;

    // (a) EQUALITY — tangent bores, buildable, allowed.
    const tangent = refSpec(1.0);
    tangent.pitch = pitch;
    tangent.nozzleDiameter = pitch;
    const rT = jetChfMultiplier(tangent, sat);
    expect(rT.applied, reasonsOf(rT)).toBe(true);
    expect(rT.multiplier, reasonsOf(rT)).toBeGreaterThan(1);
    expect(rT.reasons, reasonsOf(rT)).not.toContain('nozzleOverlap');

    // (b) pitch + 1 ulp — the smallest overlap f64 can express.
    const overlap = refSpec(1.0);
    overlap.pitch = pitch;
    overlap.nozzleDiameter = nextAfterUp(pitch);
    expect(overlap.nozzleDiameter).toBeGreaterThan(pitch);
    const rO = jetChfMultiplier(overlap, sat);
    expect(rO.applied, reasonsOf(rO)).toBe(false);
    expect(rO.multiplier).toBe(1.0);
    expect(rO.reasons, reasonsOf(rO)).toContain('nozzleOverlap');
    expect(isJetChfHardDrop('nozzleOverlap')).toBe(true);

    // (c) mid-band: the case the old code granted a CAPPED 3.00x ceiling to. 6 mm bores on a
    // 5 mm pitch is 1.2x overlap, still short of the √2 degeneracy the old gate caught.
    const mid = refSpec(1.0);
    mid.pitch = pitch;
    mid.nozzleDiameter = 6e-3;
    mid.target = { x: 0, y: 0, w: 60e-3, d: 60e-3 }; // keep A_r < 1 so ONLY overlap bites
    expect(Math.sqrt(2) * mid.pitch - mid.nozzleDiameter).toBeGreaterThan(0);
    const rM = jetChfMultiplier(mid, sat);
    expect(rM.applied, reasonsOf(rM)).toBe(false);
    expect(rM.reasons, reasonsOf(rM)).toContain('nozzleOverlap');

    // (d) A singleton has no adjacent bore, so pitch cannot create an overlap. The diameter still
    // fits the authored target and all other correlation gates remain authoritative.
    const single = refSpec(1.0);
    single.jets = 1;
    single.pitch = 1e-3;
    single.nozzleDiameter = 1.2e-3;
    single.standoff = 1e-3;
    single.target = { x: 0, y: 0, w: 2e-3, d: 2e-3 };
    const rS = jetChfMultiplier(single, sat);
    expect(rS.applied, reasonsOf(rS)).toBe(true);
    expect(rS.reasons, reasonsOf(rS)).not.toContain('nozzleOverlap');
  });

  // --- 13c. E12ε finding 3: EXTREME-BUT-FINITE FOOTPRINT RECT ------------------------------------
  // The far edges (x+w, y+d) are what the footprint stamper divides by dx and — natively — casts
  // to int64_t. `isFinite(x) && isFinite(w) && w > 0` does not bound that quotient: two finite
  // operands can sum to Infinity, and a finite 1e17 m width on a 1 mm grid gives 1e20. On the
  // native side that cast is UNDEFINED BEHAVIOUR; here it is merely meaningless. Either way the
  // rect describes no surface a credit can be stamped on, and both engines must agree on that —
  // so the gate is a cross-engine parity mirror. Native twin: jet_chf_test.cpp extremeFootprintRect.
  it('extreme rect: an unindexable footprint is a hard drop, a merely large one is not', () => {
    const sat = designSat();
    const cases: { what: string; target: FloodedJetSpec['target'] }[] = [
      { what: 'width overflows the grid index', target: { x: 0, y: 0, w: 1e17, d: 15e-3 } },
      { what: 'depth overflows the grid index', target: { x: 0, y: 0, w: 15e-3, d: 1e17 } },
      { what: 'origin alone overflows', target: { x: 1e17, y: 1e17, w: 15e-3, d: 15e-3 } },
      { what: 'x + w overflows to non-finite', target: { x: 1.5e308, y: 0, w: 1.5e308, d: 15e-3 } },
    ];
    for (const c of cases) {
      const s = refSpec(1.0);
      s.target = c.target;
      const r = jetChfMultiplier(s, sat);
      expect(r.applied, `${c.what}: ${reasonsOf(r)}`).toBe(false);
      expect(r.multiplier, c.what).toBe(1.0);
      expect(r.reasons, `${c.what}: ${reasonsOf(r)}`).toContain('targetRange');
    }
    // The labeled escape hatch does not buy a pass: the footprint contract is structural.
    const ov = refSpec(1.0);
    ov.target = { x: 0, y: 0, w: 1e17, d: 15e-3 };
    ov.chfMultiplier = 2.0;
    const rOv = jetChfMultiplier(ov, sat);
    expect(rOv.applied, reasonsOf(rOv)).toBe(false);
    expect(rOv.reasons, reasonsOf(rOv)).toContain('targetRange');
    // ...and a merely LARGE but indexable rect is untouched: this bounds representability, it
    // does not invent a size policy.
    const big = refSpec(1.0);
    big.target = { x: 0, y: 0, w: 1, d: 1 }; // 1 m x 1 m = 1000 cells at 1 mm
    expect(jetChfMultiplier(big, sat).applied).toBe(true);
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
    let capped = 0;
    let floored = 0;
    let total = 0;
    for (const v of velocities)
      for (const d of diameters)
        for (const p of pitches)
          for (const h of standoffs) {
            const s = refSpec(v);
            s.nozzleDiameter = d;
            s.pitch = p;
            s.standoff = h;
            const r = jetChfMultiplier(s, sat);
            total++;
            const tag = `U=${v} D=${d} p=${p} H=${h}`;
            expect(Number.isFinite(r.multiplier), tag).toBe(true);
            expect(r.multiplier, tag).toBeGreaterThanOrEqual(1.0);
            expect(r.multiplier, tag).toBeLessThanOrEqual(JET_CHF_MULTIPLIER_CAP);
            if (!r.applied) expect(r.multiplier, tag).toBe(1.0);
            // applied === false ⇔ a hard-drop reason is present.
            expect(r.reasons.some(isJetChfHardDrop), tag).toBe(!r.applied);
            if (r.capped) expect(r.multiplier, tag).toBe(3.0);
            if (r.floored) expect(r.multiplier, tag).toBe(1.0);
            expect(r.capped && r.floored, tag).toBe(false);
            if (r.applied) applied++;
            else dropped++;
            if (r.capped) capped++;
            if (r.floored) floored++;
          }
    // REALIZED COUNTS, not `>= 40` (review C-7 / the house doctrine): these four numbers pin the
    // SHAPE of the grid the invariants were checked on, so a change that silently stops exercising
    // an arm (all-dropped, no cap, no floor) turns this red instead of staying green. They are the
    // native twin's numbers too (jet_chf_test.cpp contractSweep).
    expect(total).toBe(1890);
    expect(applied).toBe(200);
    expect(dropped).toBe(1690);
    expect(capped).toBe(136);
    expect(floored).toBe(18);
  });

  // --- 15. determinism ---------------------------------------------------------------------------
  it('determinism: two evaluations are bit-identical', () => {
    const a = jetChfMultiplier(refSpec(1.0), designSat());
    const b = jetChfMultiplier(refSpec(1.0), designSat());
    expect(b).toEqual(a);
  });
});
