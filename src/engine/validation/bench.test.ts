import { describe, it, expect } from 'vitest';
import {
  parseDpFlowCsv,
  parseRjcCsv,
  parsePredictedCsv,
  parseLevelCsv,
  computeAgreement,
  computeLevelAgreement,
  dpFlowMeasured,
  rjcMeasured,
  BenchParseError,
  DEFAULT_LEVEL_TOL_ABS,
} from './bench';

// ---------------------------------------------------------------------------
// Synthetic construction (§1.6 B1–B5)
//
//   Measured single-phase law: dP = 2.9e6 · mdot^1.78 at 8 log-spaced points
//   mdot ∈ [0.010, 0.032] (3.2× span). All B1–B3 predicted files are exact
//   analytic transforms of this, so the metrics have closed-form values the
//   assertions pin to <1e-12.
// ---------------------------------------------------------------------------

const DP_C = 2.9e6;
const DP_N = 1.78;
const MDOT_LO = 0.01;
const MDOT_HI = 0.032;
const N_PTS = 8;

/** 8 log-spaced ṁ points spanning [0.010, 0.032] (3.2×). */
function logSpacedMdots(): number[] {
  const out: number[] = [];
  for (let i = 0; i < N_PTS; i++) {
    out.push(MDOT_LO * Math.pow(MDOT_HI / MDOT_LO, i / (N_PTS - 1)));
  }
  return out;
}

/** Measured dP for the synthetic power law. */
function measuredDp(mdot: number): number {
  return DP_C * Math.pow(mdot, DP_N);
}

/** A plausible measurement metadata header block. */
const DPFLOW_META = [
  '# schema: cryobench-bench-dpflow-v1',
  '# rig_id: THM-RIG-01',
  '# fluid: Water',
  `# stl_sha256: ${'0'.repeat(64)}`,
  '# dp_uncertainty_rel: 0.02',
  '# t_uncertainty_K: 0.2',
  '# mdot_uncertainty_rel: 0.01',
  '# notes: synthetic dpFlow self-test fixture',
].join('\n');

/** Build a dpFlow measured CSV from ṁ/dP arrays. */
function dpFlowCsv(mdots: number[], dps: number[], eol = '\n'): string {
  const lines = [DPFLOW_META, 'test_id,mdot_kg_per_s,dP_Pa,T_in_K'];
  for (let i = 0; i < mdots.length; i++) {
    const id = `P${String(i + 1).padStart(2, '0')}`;
    lines.push(`${id},${mdots[i]},${dps[i]},298.2`);
  }
  return lines.join(eol) + eol;
}

/** Build a predicted-dP CSV keyed to the same test_ids as {@link dpFlowCsv}. */
function predictedDpCsv(values: number[], source = 'synthetic'): string {
  const lines = ['# schema: cryobench-bench-predicted-v1', `# source: ${source}`, 'test_id,predicted_dP_Pa'];
  for (let i = 0; i < values.length; i++) {
    const id = `P${String(i + 1).padStart(2, '0')}`;
    lines.push(`${id},${values[i]}`);
  }
  return lines.join('\n') + '\n';
}

// ---------------------------------------------------------------------------
// B1 — predicted ≡ measured → maeRel < 1e-12, shape 1.78 both, verdict pass
// ---------------------------------------------------------------------------

describe('B1 — perfect agreement (dpFlow)', () => {
  const mdots = logSpacedMdots();
  const dps = mdots.map(measuredDp);
  const measured = dpFlowMeasured(parseDpFlowCsv(dpFlowCsv(mdots, dps)));
  const predicted = parsePredictedCsv(predictedDpCsv(dps));
  const report = computeAgreement('dpFlow', measured, predicted);

  it('maeRel is essentially zero', () => {
    expect(report.maeRel).toBeLessThan(1e-12);
  });

  it('recovers the 1.78 power-law exponent in both series (±1e-9)', () => {
    expect(report.shapeExponent).toBeDefined();
    expect(Math.abs(report.shapeExponent!.measured - 1.78)).toBeLessThan(1e-9);
    expect(Math.abs(report.shapeExponent!.predicted - 1.78)).toBeLessThan(1e-9);
  });

  it('verdict is pass and data is adequate', () => {
    expect(report.verdict).toBe('pass');
    expect(report.adequate).toBe(true);
    expect(report.passBand).toBe(0.15);
  });

  it('preserves flow order in the point table', () => {
    expect(report.points.map((p) => p.testId)).toEqual([
      'P01',
      'P02',
      'P03',
      'P04',
      'P05',
      'P06',
      'P07',
      'P08',
    ]);
  });
});

// ---------------------------------------------------------------------------
// B2 — predicted = 1.20 × measured → maeRel 0.20, bias +0.20, Δn 0 → bias-pass
// ---------------------------------------------------------------------------

describe('B2 — uniform +20% bias (dpFlow)', () => {
  const mdots = logSpacedMdots();
  const dps = mdots.map(measuredDp);
  const measured = dpFlowMeasured(parseDpFlowCsv(dpFlowCsv(mdots, dps)));
  const predicted = parsePredictedCsv(predictedDpCsv(dps.map((d) => 1.2 * d)));
  const report = computeAgreement('dpFlow', measured, predicted);

  it('maeRel = 0.20 (±1e-12)', () => {
    expect(Math.abs(report.maeRel - 0.2)).toBeLessThan(1e-12);
  });

  it('biasRel = +0.20 (±1e-12)', () => {
    expect(Math.abs(report.biasRel - 0.2)).toBeLessThan(1e-12);
  });

  it('shape exponent unchanged (Δn ≈ 0)', () => {
    expect(Math.abs(report.shapeExponent!.predicted - report.shapeExponent!.measured)).toBeLessThan(
      1e-9,
    );
  });

  it('verdict is pass-with-bias', () => {
    expect(report.verdict).toBe('pass-with-bias');
  });
});

// ---------------------------------------------------------------------------
// B3 — predicted = c·mdot^0.90, c matched at geometric-mid ṁ → |Δn|≈0.88 → fail
// ---------------------------------------------------------------------------

describe('B3 — broken shape (dpFlow)', () => {
  const mdots = logSpacedMdots();
  const dps = mdots.map(measuredDp);
  const midG = Math.sqrt(MDOT_LO * MDOT_HI);
  // c·mid^0.90 = measured(mid) ⇒ c = 2.9e6·mid^(1.78−0.90).
  const c = DP_C * Math.pow(midG, DP_N - 0.9);
  const predVals = mdots.map((m) => c * Math.pow(m, 0.9));

  const measured = dpFlowMeasured(parseDpFlowCsv(dpFlowCsv(mdots, dps)));
  const predicted = parsePredictedCsv(predictedDpCsv(predVals));
  const report = computeAgreement('dpFlow', measured, predicted);

  it('exponent gap |Δn| ≈ 0.88 (> 0.2)', () => {
    const dn = report.shapeExponent!.predicted - report.shapeExponent!.measured;
    expect(Math.abs(dn)).toBeGreaterThan(0.2);
    expect(Math.abs(Math.abs(dn) - 0.88)).toBeLessThan(1e-9);
  });

  it('scatter exceeds the clean-offset tolerance', () => {
    expect(Math.abs(report.maeRel - Math.abs(report.biasRel))).toBeGreaterThan(0.05);
  });

  it('verdict is fail', () => {
    expect(report.verdict).toBe('fail');
  });
});

// ---------------------------------------------------------------------------
// B4 — rjc trio (flat Rjc = 0.048)
// ---------------------------------------------------------------------------

const RJC_META = [
  '# schema: cryobench-bench-rjc-v1',
  '# rig_id: THM-RIG-01',
  '# fluid: Water',
  `# stl_sha256: ${'0'.repeat(64)}`,
  '# dp_uncertainty_rel: 0.02',
  '# t_uncertainty_K: 0.2',
  '# mdot_uncertainty_rel: 0.01',
].join('\n');

const RJC_FLAT = 0.048; // K/W, load-independent

/** Three loads with measured Rjc pinned to RJC_FLAT via (Tcase−Tin)/Q. */
const RJC_LOADS = [100, 200, 300]; // W

/** Build the 3-load rjc measured CSV. Tcase = Tin + Rjc·Q. */
function rjcCsv(): string {
  const lines = [RJC_META, 'test_id,Q_W,T_case_K,T_coolant_in_K,mdot_kg_per_s,sensor_layout_id'];
  const Tin = 295.1;
  for (let i = 0; i < RJC_LOADS.length; i++) {
    const Q = RJC_LOADS[i];
    const Tcase = Tin + RJC_FLAT * Q;
    const id = `R${String(i + 1).padStart(2, '0')}`;
    lines.push(`${id},${Q},${Tcase},${Tin},0.0480,SL-A`);
  }
  return lines.join('\n') + '\n';
}

/** Build a predicted-Rjc CSV keyed to R01..R0N. */
function predictedRjcCsv(values: number[]): string {
  const lines = [
    '# schema: cryobench-bench-predicted-v1',
    '# source: synthetic',
    'test_id,predicted_Rjc_K_per_W',
  ];
  for (let i = 0; i < values.length; i++) {
    const id = `R${String(i + 1).padStart(2, '0')}`;
    lines.push(`${id},${values[i]}`);
  }
  return lines.join('\n') + '\n';
}

describe('B4 — rjc trio', () => {
  const measured = rjcMeasured(parseRjcCsv(rjcCsv()));

  it('derives flat Rjc = 0.048 from (Tcase − Tin)/Q', () => {
    for (const p of measured.points) {
      expect(Math.abs(p.value - RJC_FLAT)).toBeLessThan(1e-12);
    }
  });

  it('perfect predicted → pass', () => {
    const pred = parsePredictedCsv(predictedRjcCsv(RJC_LOADS.map(() => RJC_FLAT)));
    const report = computeAgreement('rjc', measured, pred);
    expect(report.passBand).toBe(0.25);
    expect(report.maeRel).toBeLessThan(1e-12);
    expect(report.verdict).toBe('pass');
  });

  it('×1.30 predicted → pass-with-bias (zero scatter)', () => {
    const pred = parsePredictedCsv(predictedRjcCsv(RJC_LOADS.map(() => RJC_FLAT * 1.3)));
    const report = computeAgreement('rjc', measured, pred);
    expect(Math.abs(report.maeRel - 0.3)).toBeLessThan(1e-12);
    expect(Math.abs(report.biasRel - 0.3)).toBeLessThan(1e-12);
    expect(report.verdict).toBe('pass-with-bias');
  });

  it('alternating ±30% → fail (scatter, near-zero bias)', () => {
    const signs = [1.3, 0.7, 1.3];
    const pred = parsePredictedCsv(predictedRjcCsv(RJC_LOADS.map((_, i) => RJC_FLAT * signs[i])));
    const report = computeAgreement('rjc', measured, pred);
    expect(report.maeRel).toBeGreaterThan(0.25);
    expect(Math.abs(report.maeRel - Math.abs(report.biasRel))).toBeGreaterThan(0.05);
    expect(report.verdict).toBe('fail');
  });
});

// ---------------------------------------------------------------------------
// B5 — parser edge cases
// ---------------------------------------------------------------------------

describe('B5 — parser', () => {
  const mdots = logSpacedMdots();
  const dps = mdots.map(measuredDp);

  it('round-trips the metadata header', () => {
    const data = parseDpFlowCsv(dpFlowCsv(mdots, dps));
    expect(data.meta.schema).toBe('cryobench-bench-dpflow-v1');
    expect(data.meta.rig_id).toBe('THM-RIG-01');
    expect(data.meta.fluid).toBe('Water');
    expect(data.meta.stl_sha256).toBe('0'.repeat(64));
    expect(data.meta.dp_uncertainty_rel).toBe(0.02);
    expect(data.meta.t_uncertainty_K).toBe(0.2);
    expect(data.meta.mdot_uncertainty_rel).toBe(0.01);
    expect(data.meta.notes).toBe('synthetic dpFlow self-test fixture');
  });

  it('rejects an unknown column as a hard parse error', () => {
    const bad = dpFlowCsv(mdots, dps).replace(
      'test_id,mdot_kg_per_s,dP_Pa,T_in_K',
      'test_id,mdot_kg_per_s,dP_Pa,T_in_K,bogus_col',
    );
    expect(() => parseDpFlowCsv(bad)).toThrow(BenchParseError);
    expect(() => parseDpFlowCsv(bad)).toThrow(/Unknown column/);
  });

  it('accepts CRLF line endings', () => {
    const data = parseDpFlowCsv(dpFlowCsv(mdots, dps, '\r\n'));
    expect(data.rows).toHaveLength(8);
    expect(data.rows[0].testId).toBe('P01');
  });

  it('flags a 5-point dpFlow as inadequate (span/count) and still parses', () => {
    const m5 = mdots.slice(0, 5);
    const d5 = m5.map(measuredDp);
    const measured = dpFlowMeasured(parseDpFlowCsv(dpFlowCsv(m5, d5)));
    const predicted = parsePredictedCsv(predictedDpCsv(d5));
    const report = computeAgreement('dpFlow', measured, predicted);
    expect(report.adequate).toBe(false);
    expect(report.adequacyReason).toMatch(/points/);
    // Metrics still computed (verdict independent of adequacy — CLI gates on it).
    expect(report.verdict).toBe('pass');
  });

  it('rejects a schema mismatch', () => {
    const bad = dpFlowCsv(mdots, dps).replace(
      'cryobench-bench-dpflow-v1',
      'cryobench-bench-rjc-v1',
    );
    expect(() => parseDpFlowCsv(bad)).toThrow(/Wrong schema/);
  });

  it('rejects a missing required metadata key', () => {
    const bad = dpFlowCsv(mdots, dps).replace('# rig_id: THM-RIG-01\n', '');
    expect(() => parseDpFlowCsv(bad)).toThrow(/rig_id/);
  });

  it('rejects a duplicate test_id', () => {
    const dup = dpFlowCsv(mdots, dps).replace(/^P02,/m, 'P01,');
    expect(() => parseDpFlowCsv(dup)).toThrow(/Duplicate test_id/);
  });

  it('rejects a join mismatch (extra predicted id)', () => {
    const measured = dpFlowMeasured(parseDpFlowCsv(dpFlowCsv(mdots, dps)));
    const extra = predictedDpCsv(dps) + 'P99,1234\n';
    const predicted = parsePredictedCsv(extra);
    expect(() => computeAgreement('dpFlow', measured, predicted)).toThrow(/Join mismatch/);
  });

  it('rejects a join mismatch (missing predicted id)', () => {
    const measured = dpFlowMeasured(parseDpFlowCsv(dpFlowCsv(mdots, dps)));
    // Drop the last predicted row.
    const rows = predictedDpCsv(dps).trimEnd().split('\n');
    const predicted = parsePredictedCsv(rows.slice(0, rows.length - 1).join('\n') + '\n');
    expect(() => computeAgreement('dpFlow', measured, predicted)).toThrow(/Join mismatch/);
  });

  it('rejects a non-numeric data cell', () => {
    const bad = dpFlowCsv(mdots, dps).replace(/^P01,[^,]+/m, 'P01,not_a_number');
    expect(() => parseDpFlowCsv(bad)).toThrow(/Non-numeric/);
  });

  it('parses a predicted-rjc file by its column name', () => {
    const pred = parsePredictedCsv(predictedRjcCsv([0.048, 0.048, 0.048]));
    expect(pred.metric).toBe('rjc');
    expect(pred.rows).toHaveLength(3);
  });
});

// ---------------------------------------------------------------------------
// Review hardening — both former fail-open paths must fail closed:
//   (1) non-positive physical magnitudes are parse errors, never metrics fuel;
//   (2) an uncomputed shape fit denies (not grants) the dpFlow bias exemption.
// ---------------------------------------------------------------------------

describe('review hardening — parse-time positivity', () => {
  const mdots = logSpacedMdots();
  const dps = mdots.map(measuredDp);

  it('rejects a zero mdot_kg_per_s with a locating message', () => {
    const badM = [...mdots];
    badM[0] = 0;
    const csv = dpFlowCsv(badM, dps);
    expect(() => parseDpFlowCsv(csv)).toThrow(BenchParseError);
    expect(() => parseDpFlowCsv(csv)).toThrow(/Non-positive "mdot_kg_per_s".*row 1/);
  });

  it('rejects a negative dP_Pa with a locating message', () => {
    const badD = [...dps];
    badD[2] = -badD[2];
    expect(() => parseDpFlowCsv(dpFlowCsv(mdots, badD))).toThrow(/Non-positive "dP_Pa".*row 3/);
  });

  it('rejects a negative Q_W in an rjc file', () => {
    const bad = rjcCsv().replace('R01,100,', 'R01,-100,');
    expect(() => parseRjcCsv(bad)).toThrow(/Non-positive "Q_W".*row 1/);
  });

  it('rejects a zero Q_W in an rjc file', () => {
    const bad = rjcCsv().replace('R01,100,', 'R01,0,');
    expect(() => parseRjcCsv(bad)).toThrow(/Non-positive "Q_W"/);
  });

  it('rejects T_case ≤ T_coolant_in (nonphysical derived Rjc), naming the test_id', () => {
    // Tin = 295.1; push R01's T_case below it. The parse itself succeeds
    // (all cells finite, Q > 0) — the physics check lives in rjcMeasured.
    const bad = rjcCsv().replace(/^R01,100,[^,]+,/m, 'R01,100,294.0,');
    const data = parseRjcCsv(bad);
    expect(() => rjcMeasured(data)).toThrow(BenchParseError);
    expect(() => rjcMeasured(data)).toThrow(/Nonphysical derived Rjc.*"R01"/);
  });
});

describe('review hardening — uncomputed shape denies the bias exemption', () => {
  it('1-point series: clean +30% offset but no shape evidence → fail', () => {
    const m = [0.02];
    const d = m.map(measuredDp);
    const measured = dpFlowMeasured(parseDpFlowCsv(dpFlowCsv(m, d)));
    const predicted = parsePredictedCsv(predictedDpCsv(d.map((v) => 1.3 * v)));
    const report = computeAgreement('dpFlow', measured, predicted);
    // MAE beyond band with zero scatter — the exact profile the bias
    // exemption exists for...
    expect(Math.abs(report.maeRel - 0.3)).toBeLessThan(1e-12);
    expect(Math.abs(report.maeRel - Math.abs(report.biasRel))).toBeLessThan(1e-12);
    // ...but one point cannot support a fit: no evidence, no exemption.
    expect(report.shapeExponent).toBeUndefined();
    expect(report.verdict).toBe('fail');
    expect(report.adequate).toBe(false);
  });

  it('non-positive predicted values: fit skipped → fail, not pass-with-bias', () => {
    const mdots = logSpacedMdots();
    const dps = mdots.map(measuredDp);
    const measured = dpFlowMeasured(parseDpFlowCsv(dpFlowCsv(mdots, dps)));
    // predicted = −1.2 × measured: relErr = −2.2 at every point, so
    // maeRel = |biasRel| = 2.2 (perfectly clean offset) — but the log-log
    // fit cannot run on negative values, so the exemption must be denied.
    const predicted = parsePredictedCsv(predictedDpCsv(dps.map((v) => -1.2 * v)));
    const report = computeAgreement('dpFlow', measured, predicted);
    expect(Math.abs(report.maeRel - Math.abs(report.biasRel))).toBeLessThan(1e-12);
    expect(report.shapeExponent).toBeUndefined();
    expect(report.verdict).toBe('fail');
  });
});

// ---------------------------------------------------------------------------
// B6 — level kind (E4/P3.2 bench-harness level hook)
//
// bench.ts stays engine-free: the CLI is the one that runs caseRunner and
// hands solved levels to computeLevelAgreement, keyed by testId. These tests
// synthesize that predicted map directly rather than solving a real case.
// ---------------------------------------------------------------------------

const LEVEL_META = [
  '# schema: cryobench-bench-level-v1',
  '# rig_id: THM-RIG-01',
  '# level_uncertainty_abs: 0.01',
  '# notes: synthetic level self-test fixture',
].join('\n');

/** Build a level measured CSV. `tolAbs` entries of `undefined` render as an empty cell. */
function levelCsv(
  rows: { testId: string; caseId: string; measured: number; tolAbs?: number }[],
  eol = '\n',
): string {
  const lines = [LEVEL_META, 'test_id,case_id,measured_level,tol_abs'];
  for (const r of rows) {
    lines.push(`${r.testId},${r.caseId},${r.measured},${r.tolAbs ?? ''}`);
  }
  return lines.join(eol) + eol;
}

describe('B6 — level kind', () => {
  it('parses the metadata header and rows, tol_abs absent by default', () => {
    const csv = levelCsv([
      { testId: 'L01', caseId: 'plate-flooded-charge-01', measured: 0.60 },
      { testId: 'L02', caseId: 'plate-flooded-charge-02', measured: 0.72 },
    ]);
    const data = parseLevelCsv(csv);
    expect(data.meta.schema).toBe('cryobench-bench-level-v1');
    expect(data.meta.rig_id).toBe('THM-RIG-01');
    expect(data.meta.level_uncertainty_abs).toBe(0.01);
    expect(data.meta.notes).toBe('synthetic level self-test fixture');
    expect(data.rows).toHaveLength(2);
    expect(data.rows[0]).toEqual({
      testId: 'L01',
      caseId: 'plate-flooded-charge-01',
      measuredLevel: 0.6,
    });
    expect(data.rows[1].tolAbs).toBeUndefined();
  });

  it('parses a per-row tol_abs override', () => {
    const csv = levelCsv([
      { testId: 'L01', caseId: 'case-a', measured: 0.5, tolAbs: 0.1 },
    ]);
    const data = parseLevelCsv(csv);
    expect(data.rows[0].tolAbs).toBe(0.1);
  });

  it('rejects a measured_level outside [0, 1]', () => {
    const csv = levelCsv([{ testId: 'L01', caseId: 'case-a', measured: 1.2 }]);
    expect(() => parseLevelCsv(csv)).toThrow(/must be in \[0, 1\]/);
  });

  it('rejects a non-positive tol_abs override', () => {
    const csv = levelCsv([{ testId: 'L01', caseId: 'case-a', measured: 0.5, tolAbs: -0.1 }]);
    expect(() => parseLevelCsv(csv)).toThrow(/must be > 0/);
  });

  it('rejects an empty case_id', () => {
    const bad = levelCsv([{ testId: 'L01', caseId: 'case-a', measured: 0.5 }]).replace(
      'L01,case-a,0.5,',
      'L01,,0.5,',
    );
    expect(() => parseLevelCsv(bad)).toThrow(/Empty case_id/);
  });

  it('rejects an unknown column', () => {
    const bad = levelCsv([{ testId: 'L01', caseId: 'case-a', measured: 0.5 }]).replace(
      'test_id,case_id,measured_level,tol_abs',
      'test_id,case_id,measured_level,tol_abs,bogus',
    );
    expect(() => parseLevelCsv(bad)).toThrow(/Unknown column/);
  });

  it('accepts CRLF line endings', () => {
    const csv = levelCsv(
      [{ testId: 'L01', caseId: 'case-a', measured: 0.5 }],
      '\r\n',
    );
    const data = parseLevelCsv(csv);
    expect(data.rows).toHaveLength(1);
  });

  it('rejects a duplicate test_id', () => {
    const bad = levelCsv([
      { testId: 'L01', caseId: 'case-a', measured: 0.5 },
      { testId: 'L01', caseId: 'case-b', measured: 0.6 },
    ]);
    expect(() => parseLevelCsv(bad)).toThrow(/Duplicate test_id/);
  });

  describe('computeLevelAgreement — pass', () => {
    it('within the default ±0.05 absolute band → pass', () => {
      const data = parseLevelCsv(
        levelCsv([
          { testId: 'L01', caseId: 'case-a', measured: 0.60 },
          { testId: 'L02', caseId: 'case-b', measured: 0.72 },
        ]),
      );
      const predicted = new Map([
        ['L01', 0.63], // |0.63 - 0.60| = 0.03 ≤ 0.05
        ['L02', 0.68], // |0.68 - 0.72| = 0.04 ≤ 0.05
      ]);
      const report = computeLevelAgreement(data, predicted);
      expect(report.metric).toBe('level');
      expect(report.points.every((p) => p.pass)).toBe(true);
      expect(report.points[0].tolAbs).toBe(DEFAULT_LEVEL_TOL_ABS);
      expect(Math.abs(report.maeAbs - 0.035)).toBeLessThan(1e-12);
      expect(report.verdict).toBe('pass');
    });
  });

  describe('computeLevelAgreement — fail', () => {
    it('outside the default ±0.05 absolute band → fail', () => {
      const data = parseLevelCsv(
        levelCsv([{ testId: 'L01', caseId: 'case-a', measured: 0.60 }]),
      );
      const predicted = new Map([['L01', 0.70]]); // |0.70 - 0.60| = 0.10 > 0.05
      const report = computeLevelAgreement(data, predicted);
      expect(report.points[0].pass).toBe(false);
      expect(Math.abs(report.points[0].absErr - 0.1)).toBeLessThan(1e-12);
      expect(report.verdict).toBe('fail');
    });

    it('one failing point fails the whole report even if others pass', () => {
      const data = parseLevelCsv(
        levelCsv([
          { testId: 'L01', caseId: 'case-a', measured: 0.60 },
          { testId: 'L02', caseId: 'case-b', measured: 0.50 },
        ]),
      );
      const predicted = new Map([
        ['L01', 0.61], // pass
        ['L02', 0.65], // |0.65-0.50| = 0.15 > 0.05, fail
      ]);
      const report = computeLevelAgreement(data, predicted);
      expect(report.points[0].pass).toBe(true);
      expect(report.points[1].pass).toBe(false);
      expect(report.verdict).toBe('fail');
    });
  });

  describe('computeLevelAgreement — per-row tol_abs override', () => {
    it('a wider row override rescues a point that would otherwise fail', () => {
      const data = parseLevelCsv(
        levelCsv([{ testId: 'L01', caseId: 'case-a', measured: 0.60, tolAbs: 0.2 }]),
      );
      const predicted = new Map([['L01', 0.70]]); // |Δ|=0.10 > default 0.05, ≤ override 0.2
      const report = computeLevelAgreement(data, predicted);
      expect(report.points[0].tolAbs).toBe(0.2);
      expect(report.points[0].pass).toBe(true);
      expect(report.verdict).toBe('pass');
    });

    it('a tighter row override fails a point that would otherwise pass', () => {
      const data = parseLevelCsv(
        levelCsv([{ testId: 'L01', caseId: 'case-a', measured: 0.60, tolAbs: 0.02 }]),
      );
      const predicted = new Map([['L01', 0.63]]); // |Δ|=0.03 ≤ default 0.05, > override 0.02
      const report = computeLevelAgreement(data, predicted);
      expect(report.points[0].tolAbs).toBe(0.02);
      expect(report.points[0].pass).toBe(false);
      expect(report.verdict).toBe('fail');
    });
  });

  describe('computeLevelAgreement — join', () => {
    it('throws BenchParseError when a measured row has no predicted entry', () => {
      const data = parseLevelCsv(
        levelCsv([{ testId: 'L01', caseId: 'case-a', measured: 0.60 }]),
      );
      expect(() => computeLevelAgreement(data, new Map())).toThrow(BenchParseError);
      expect(() => computeLevelAgreement(data, new Map())).toThrow(/Join mismatch/);
    });
  });
});
