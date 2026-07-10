/**
 * Bench-validation harness — PURE parsing + agreement metrics.
 *
 * NO engine imports, NO CoolProp: this module turns measurement-campaign CSVs
 * (produced by a Thermetery rig) and a predicted CSV (from the simulator, or a
 * hand model) into an {@link AgreementReport} with a pass/pass-with-bias/fail
 * verdict. It is the M10.2 gate — the compare-mode arithmetic that decides
 * whether the engine agrees with the sample plate on the test stand.
 *
 * The `level` kind (E4/P3.2) is the exception to "predicted comes from a
 * file": a flooded-case liquid level has no standalone predicted CSV, it
 * comes from solving the case (caseRunner). This module still parses the
 * measured side and reduces the join purely — the CLI is the one that runs
 * the engine and hands the solved values to {@link computeLevelAgreement}.
 *
 * All SI. Column names carry explicit unit suffixes (`mdot_kg_per_s`, `dP_Pa`,
 * `T_in_K`, …); an unknown column is a hard parse error so a mislabelled or
 * non-SI file can never be silently interpreted.
 *
 * Four CSV schemas, each a `#`-prefixed `key: value` metadata header block
 * followed by one header row and comma-separated data rows (CRLF tolerated):
 *   - `cryobench-bench-dpflow-v1`   single-phase ΔP vs ṁ sweep
 *   - `cryobench-bench-rjc-v1`      case-to-coolant thermal resistance vs load
 *   - `cryobench-bench-predicted-v1` model output, joined on `test_id`
 *   - `cryobench-bench-level-v1`    flooded-case liquid level vs commanded charge
 *
 * Determinism: no Date.now / Math.random — every reduction runs in
 * array-index order so the report is a pure function of the file bytes.
 */

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

/**
 * Any failure parsing a bench CSV or joining measured↔predicted rows. The CLI
 * maps this to exit code 2 (parse/adequacy error), distinct from a `fail`
 * verdict (exit 1).
 */
export class BenchParseError extends Error {
  constructor(message: string) {
    super(message);
    this.name = 'BenchParseError';
  }
}

// ---------------------------------------------------------------------------
// Parsed-row shapes
// ---------------------------------------------------------------------------

/** Metadata header of a measurement CSV (dpFlow or rjc). */
export interface BenchMeta {
  schema: string;
  rig_id: string;
  fluid: string;
  stl_sha256: string;
  dp_uncertainty_rel: number;
  t_uncertainty_K: number;
  mdot_uncertainty_rel: number;
  /** Optional free text. */
  notes?: string;
}

/** One measured single-phase ΔP-vs-flow point. */
export interface DpFlowRow {
  testId: string;
  mdot: number; // kg/s
  dP: number; // Pa
  Tin: number; // K
}

/** Parsed `cryobench-bench-dpflow-v1` file. */
export interface DpFlowData {
  meta: BenchMeta;
  rows: DpFlowRow[];
}

/** One measured case-to-coolant thermal-resistance point. */
export interface RjcRow {
  testId: string;
  Q: number; // W
  Tcase: number; // K
  TcoolantIn: number; // K
  mdot: number; // kg/s
  sensorLayoutId: string;
}

/** Parsed `cryobench-bench-rjc-v1` file. */
export interface RjcData {
  meta: BenchMeta;
  rows: RjcRow[];
}

/** Metadata header of a predicted CSV. */
export interface PredictedMeta {
  schema: string;
  source: string;
}

/** One predicted value, joined to a measured row by `testId`. */
export interface PredictedRow {
  testId: string;
  value: number;
}

/** Parsed `cryobench-bench-predicted-v1` file. */
export interface PredictedData {
  meta: PredictedMeta;
  /** `'dpFlow'` for a `predicted_dP_Pa` column, `'rjc'` for `predicted_Rjc_K_per_W`. */
  metric: 'dpFlow' | 'rjc';
  rows: PredictedRow[];
}

/** Metadata header of a `cryobench-bench-level-v1` file. */
export interface LevelMeta {
  schema: string;
  rig_id: string;
  /** Level-sensor measurement uncertainty, as a level-fraction (0..1 units), not relative. */
  level_uncertainty_abs: number;
  /** Optional free text. */
  notes?: string;
}

/**
 * One measured liquid-level point for a flooded case: `caseId` names a
 * `cryobench-golden-case-v1` fixture (kind 'plate', wettedMode 'floodedPool',
 * `input.flooded.chargeInverse` populated — the commanded charge + external
 * inventory ride in the case, not the row) that the harness solves through
 * `caseRunner.solveCase`; `measuredLevel` is what the rig read at that
 * commanded charge.
 */
export interface LevelRow {
  testId: string;
  caseId: string;
  /** Measured liquid level as a fraction of the solid z-extent, 0..1. */
  measuredLevel: number;
  /** Per-row absolute-tolerance override. Absent ⇒ {@link DEFAULT_LEVEL_TOL_ABS}. */
  tolAbs?: number;
}

/** Parsed `cryobench-bench-level-v1` file. */
export interface LevelData {
  meta: LevelMeta;
  rows: LevelRow[];
}

// ---------------------------------------------------------------------------
// Report shape
// ---------------------------------------------------------------------------

/** One measured↔predicted comparison point (flow order preserved). */
export interface AgreementPoint {
  testId: string;
  measured: number;
  predicted: number;
  /** (predicted − measured) / measured. */
  relErr: number;
}

/** Log-log least-squares power-law exponent for a series (dpFlow only). */
export interface ShapeExponent {
  measured: number;
  predicted: number;
}

/** Result of {@link computeAgreement}. */
export interface AgreementReport {
  metric: 'dpFlow' | 'rjc';
  points: AgreementPoint[];
  /** Mean absolute relative error over the points. */
  maeRel: number;
  /** Mean signed relative error (systematic offset). */
  biasRel: number;
  /** dpFlow only: power-law exponent n from the log-log LSQ fit of both series. */
  shapeExponent?: ShapeExponent;
  /** Whether the dataset is rich enough to trust the verdict. */
  adequate: boolean;
  /** Why `adequate` is false (omitted when adequate). */
  adequacyReason?: string;
  verdict: 'pass' | 'pass-with-bias' | 'fail';
  /** Relative-error band the verdict was judged against (0.15 dpFlow, 0.25 rjc). */
  passBand: number;
}

/**
 * One measured↔predicted level comparison point. Unlike {@link AgreementPoint}
 * this is an ABSOLUTE comparison (level is a 0..1 fraction — a relative error
 * blows up near zero), so each point carries its own effective tolerance and
 * pass/fail rather than feeding a shared relative-error band.
 */
export interface LevelPoint {
  testId: string;
  caseId: string;
  measured: number;
  predicted: number;
  /** |predicted − measured|. */
  absErr: number;
  /** Effective tolerance for this point (row `tol_abs` override, else {@link DEFAULT_LEVEL_TOL_ABS}). */
  tolAbs: number;
  pass: boolean;
}

/**
 * Result of {@link computeLevelAgreement}. A rig-data hook, not a golden gate:
 * no adequacy tier, no bias exemption — `pass` iff every point is within its
 * tolerance, else `fail`.
 */
export interface LevelAgreementReport {
  metric: 'level';
  points: LevelPoint[];
  /** Mean absolute error over the points (level-fraction units). */
  maeAbs: number;
  verdict: 'pass' | 'fail';
}

// ---------------------------------------------------------------------------
// Constants (verdict bands + adequacy thresholds — tiering §4.3)
// ---------------------------------------------------------------------------

/** Pass band on maeRel: 15% for single-phase ΔP, 25% for Rjc. */
const PASS_BAND: Record<'dpFlow' | 'rjc', number> = { dpFlow: 0.15, rjc: 0.25 };

/** pass-with-bias: |maeRel − |biasRel|| must be within this to call it clean-offset. */
const BIAS_SCATTER_TOL = 0.05;

/** pass-with-bias (dpFlow only): the measured/predicted exponents must agree within this. */
const SHAPE_EXPONENT_TOL = 0.2;

/** dpFlow adequacy: at least this many points. */
const MIN_DPFLOW_POINTS = 8;

/** dpFlow adequacy: ṁ range must span at least this factor (max/min). */
const MIN_DPFLOW_SPAN = 3;

/**
 * level default pass band: |predicted − measured| ≤ 0.05 (the pinned ±5%
 * proposal), level-fraction units (ABSOLUTE, not relative — level is a 0..1
 * fraction). A row's `tol_abs` column overrides this per-point.
 */
export const DEFAULT_LEVEL_TOL_ABS = 0.05;

// ---------------------------------------------------------------------------
// CSV lexing
// ---------------------------------------------------------------------------

interface RawCsv {
  meta: Map<string, string>;
  header: string[];
  /** Data rows already split on commas; header row excluded. */
  rows: string[][];
}

/**
 * Split a bench CSV into its metadata map, header row, and data rows. Tolerates
 * CRLF, trims a trailing blank line, and skips blank lines inside the data
 * body. Metadata lines are `# key: value`; the first non-`#`, non-blank line is
 * the header row.
 */
function lexCsv(text: string): RawCsv {
  const meta = new Map<string, string>();
  // CRLF tolerated: normalize to LF before splitting.
  const lines = text.replace(/\r\n/g, '\n').split('\n');

  let i = 0;
  // Metadata + leading blanks.
  for (; i < lines.length; i++) {
    const line = lines[i];
    if (line.trim() === '') continue;
    if (line.startsWith('#')) {
      const body = line.slice(1).trim();
      const colon = body.indexOf(':');
      if (colon < 0) {
        throw new BenchParseError(`Malformed metadata line (expected "# key: value"): ${line}`);
      }
      const key = body.slice(0, colon).trim();
      const value = body.slice(colon + 1).trim();
      if (meta.has(key)) {
        throw new BenchParseError(`Duplicate metadata key: ${key}`);
      }
      meta.set(key, value);
      continue;
    }
    break; // first data-region line
  }

  if (i >= lines.length) {
    throw new BenchParseError('CSV has no header row');
  }

  const header = lines[i].split(',').map((c) => c.trim());
  i++;

  const rows: string[][] = [];
  for (; i < lines.length; i++) {
    const line = lines[i];
    if (line.trim() === '') continue; // skip blank lines (incl. trailing)
    rows.push(line.split(',').map((c) => c.trim()));
  }

  return { meta, header, rows };
}

/** Require `header` to equal `expected` exactly (order + names). */
function requireColumns(header: string[], expected: string[], schema: string): void {
  const extra = header.filter((c) => !expected.includes(c));
  if (extra.length > 0) {
    throw new BenchParseError(
      `Unknown column(s) in ${schema}: ${extra.join(', ')}. ` +
        `Expected exactly: ${expected.join(', ')}`,
    );
  }
  const missing = expected.filter((c) => !header.includes(c));
  if (missing.length > 0) {
    throw new BenchParseError(
      `Missing column(s) in ${schema}: ${missing.join(', ')}. ` +
        `Expected exactly: ${expected.join(', ')}`,
    );
  }
  // Exact positional match (schemas are column-order-fixed).
  for (let k = 0; k < expected.length; k++) {
    if (header[k] !== expected[k]) {
      throw new BenchParseError(
        `Column order mismatch in ${schema}: got "${header[k]}" at position ${k}, ` +
          `expected "${expected[k]}". Header must be exactly: ${expected.join(', ')}`,
      );
    }
  }
}

/** Read a required string metadata value. */
function metaString(meta: Map<string, string>, key: string, schema: string): string {
  const v = meta.get(key);
  if (v === undefined) {
    throw new BenchParseError(`Missing metadata key "${key}" in ${schema}`);
  }
  return v;
}

/** Read a required numeric metadata value (strict finite parse). */
function metaNumber(meta: Map<string, string>, key: string, schema: string): number {
  const raw = metaString(meta, key, schema);
  const n = Number(raw);
  if (raw.trim() === '' || !Number.isFinite(n)) {
    throw new BenchParseError(`Metadata "${key}" must be a finite number in ${schema}, got: ${raw}`);
  }
  return n;
}

/** Parse a required finite numeric cell, with a locating message on failure. */
function cell(
  row: string[],
  idx: number,
  colName: string,
  rowNum: number,
  schema: string,
): number {
  const raw = row[idx];
  const n = Number(raw);
  if (raw === undefined || raw.trim() === '' || !Number.isFinite(n)) {
    throw new BenchParseError(
      `Non-numeric "${colName}" in ${schema} at data row ${rowNum}: ${raw ?? '<missing>'}`,
    );
  }
  return n;
}

/**
 * Like {@link cell} but additionally requires the value to be strictly
 * positive. Used for the physical magnitudes a strict-SI measurement file can
 * never legitimately report as ≤ 0 (ṁ, ΔP, Q̇): a zero or negative reading is
 * sensor garbage, and letting it through would poison the downstream metrics
 * (span → ∞ marks the dataset adequate; the log-log fit silently skips).
 */
function positiveCell(
  row: string[],
  idx: number,
  colName: string,
  rowNum: number,
  schema: string,
): number {
  const n = cell(row, idx, colName, rowNum, schema);
  if (n <= 0) {
    throw new BenchParseError(
      `Non-positive "${colName}" in ${schema} at data row ${rowNum}: ${n} (must be > 0)`,
    );
  }
  return n;
}

/**
 * Like {@link cell} but additionally requires the value to lie in [0, 1] — the
 * physical range of a liquid-level fraction. Used for `measured_level`.
 */
function levelFractionCell(
  row: string[],
  idx: number,
  colName: string,
  rowNum: number,
  schema: string,
): number {
  const n = cell(row, idx, colName, rowNum, schema);
  if (n < 0 || n > 1) {
    throw new BenchParseError(
      `"${colName}" in ${schema} at data row ${rowNum} must be in [0, 1]: ${n}`,
    );
  }
  return n;
}

/**
 * Parse an OPTIONAL positive-numeric cell: an empty cell is a valid "use the
 * default" signal and returns `undefined`; a present cell must be a finite,
 * strictly positive number. Used for the per-row `tol_abs` override.
 */
function optionalPositiveCell(
  row: string[],
  idx: number,
  colName: string,
  rowNum: number,
  schema: string,
): number | undefined {
  const raw = row[idx];
  if (raw === undefined || raw.trim() === '') return undefined;
  const n = Number(raw);
  if (!Number.isFinite(n) || n <= 0) {
    throw new BenchParseError(
      `"${colName}" in ${schema} at data row ${rowNum} must be > 0 (or empty for the default): ${raw}`,
    );
  }
  return n;
}

/** Parse the shared measurement metadata block (dpFlow + rjc). */
function parseBenchMeta(meta: Map<string, string>, schema: string): BenchMeta {
  const out: BenchMeta = {
    schema,
    rig_id: metaString(meta, 'rig_id', schema),
    fluid: metaString(meta, 'fluid', schema),
    stl_sha256: metaString(meta, 'stl_sha256', schema),
    dp_uncertainty_rel: metaNumber(meta, 'dp_uncertainty_rel', schema),
    t_uncertainty_K: metaNumber(meta, 't_uncertainty_K', schema),
    mdot_uncertainty_rel: metaNumber(meta, 'mdot_uncertainty_rel', schema),
  };
  const notes = meta.get('notes');
  if (notes !== undefined) out.notes = notes;
  return out;
}

/** Assert the file's declared schema matches what the parser expects. */
function requireSchema(meta: Map<string, string>, expected: string): void {
  const declared = meta.get('schema');
  if (declared === undefined) {
    throw new BenchParseError(`Missing "# schema:" header (expected ${expected})`);
  }
  if (declared !== expected) {
    throw new BenchParseError(`Wrong schema: file declares "${declared}", expected "${expected}"`);
  }
}

// ---------------------------------------------------------------------------
// Parsers
// ---------------------------------------------------------------------------

const DPFLOW_SCHEMA = 'cryobench-bench-dpflow-v1';
const DPFLOW_COLUMNS = ['test_id', 'mdot_kg_per_s', 'dP_Pa', 'T_in_K'];

const RJC_SCHEMA = 'cryobench-bench-rjc-v1';
const RJC_COLUMNS = [
  'test_id',
  'Q_W',
  'T_case_K',
  'T_coolant_in_K',
  'mdot_kg_per_s',
  'sensor_layout_id',
];

const PREDICTED_SCHEMA = 'cryobench-bench-predicted-v1';
const PREDICTED_DPFLOW_COLUMNS = ['test_id', 'predicted_dP_Pa'];
const PREDICTED_RJC_COLUMNS = ['test_id', 'predicted_Rjc_K_per_W'];

const LEVEL_SCHEMA = 'cryobench-bench-level-v1';
const LEVEL_COLUMNS = ['test_id', 'case_id', 'measured_level', 'tol_abs'];

/** Guard against a `test_id` appearing twice in a data body. */
function requireUniqueIds(ids: string[], schema: string): void {
  const seen = new Set<string>();
  for (const id of ids) {
    if (id === '') throw new BenchParseError(`Empty test_id in ${schema}`);
    if (seen.has(id)) throw new BenchParseError(`Duplicate test_id "${id}" in ${schema}`);
    seen.add(id);
  }
}

/** Parse a `cryobench-bench-dpflow-v1` file. */
export function parseDpFlowCsv(text: string): DpFlowData {
  const raw = lexCsv(text);
  requireSchema(raw.meta, DPFLOW_SCHEMA);
  requireColumns(raw.header, DPFLOW_COLUMNS, DPFLOW_SCHEMA);
  const meta = parseBenchMeta(raw.meta, DPFLOW_SCHEMA);

  const rows: DpFlowRow[] = raw.rows.map((r, k) => ({
    testId: r[0],
    mdot: positiveCell(r, 1, 'mdot_kg_per_s', k + 1, DPFLOW_SCHEMA),
    dP: positiveCell(r, 2, 'dP_Pa', k + 1, DPFLOW_SCHEMA),
    Tin: cell(r, 3, 'T_in_K', k + 1, DPFLOW_SCHEMA),
  }));
  requireUniqueIds(
    rows.map((r) => r.testId),
    DPFLOW_SCHEMA,
  );
  return { meta, rows };
}

/** Parse a `cryobench-bench-rjc-v1` file. */
export function parseRjcCsv(text: string): RjcData {
  const raw = lexCsv(text);
  requireSchema(raw.meta, RJC_SCHEMA);
  requireColumns(raw.header, RJC_COLUMNS, RJC_SCHEMA);
  const meta = parseBenchMeta(raw.meta, RJC_SCHEMA);

  const rows: RjcRow[] = raw.rows.map((r, k) => ({
    testId: r[0],
    Q: positiveCell(r, 1, 'Q_W', k + 1, RJC_SCHEMA),
    Tcase: cell(r, 2, 'T_case_K', k + 1, RJC_SCHEMA),
    TcoolantIn: cell(r, 3, 'T_coolant_in_K', k + 1, RJC_SCHEMA),
    mdot: cell(r, 4, 'mdot_kg_per_s', k + 1, RJC_SCHEMA),
    sensorLayoutId: r[5],
  }));
  requireUniqueIds(
    rows.map((r) => r.testId),
    RJC_SCHEMA,
  );
  return { meta, rows };
}

/** Parse a `cryobench-bench-predicted-v1` file (dpFlow or rjc, by column). */
export function parsePredictedCsv(text: string): PredictedData {
  const raw = lexCsv(text);
  requireSchema(raw.meta, PREDICTED_SCHEMA);

  let metric: 'dpFlow' | 'rjc';
  if (raw.header.length === 2 && raw.header[1] === 'predicted_dP_Pa') {
    requireColumns(raw.header, PREDICTED_DPFLOW_COLUMNS, PREDICTED_SCHEMA);
    metric = 'dpFlow';
  } else if (raw.header.length === 2 && raw.header[1] === 'predicted_Rjc_K_per_W') {
    requireColumns(raw.header, PREDICTED_RJC_COLUMNS, PREDICTED_SCHEMA);
    metric = 'rjc';
  } else {
    throw new BenchParseError(
      `Unknown column(s) in ${PREDICTED_SCHEMA}: ${raw.header.join(', ')}. ` +
        `Expected exactly "${PREDICTED_DPFLOW_COLUMNS.join(', ')}" ` +
        `or "${PREDICTED_RJC_COLUMNS.join(', ')}"`,
    );
  }

  const source = metaString(raw.meta, 'source', PREDICTED_SCHEMA);
  const rows: PredictedRow[] = raw.rows.map((r, k) => ({
    testId: r[0],
    value: cell(r, 1, raw.header[1], k + 1, PREDICTED_SCHEMA),
  }));
  requireUniqueIds(
    rows.map((r) => r.testId),
    PREDICTED_SCHEMA,
  );
  return { meta: { schema: PREDICTED_SCHEMA, source }, metric, rows };
}

/**
 * Parse a `cryobench-bench-level-v1` file — one row per measured liquid level
 * on a flooded case (`case_id` names the `cryobench-golden-case-v1` fixture
 * the harness solves; the commanded charge rides in that case's
 * `flooded.chargeInverse`, not in this row). `tol_abs` is an OPTIONAL
 * per-row absolute-tolerance override — an empty cell defers to
 * {@link DEFAULT_LEVEL_TOL_ABS}.
 */
export function parseLevelCsv(text: string): LevelData {
  const raw = lexCsv(text);
  requireSchema(raw.meta, LEVEL_SCHEMA);
  requireColumns(raw.header, LEVEL_COLUMNS, LEVEL_SCHEMA);

  const meta: LevelMeta = {
    schema: LEVEL_SCHEMA,
    rig_id: metaString(raw.meta, 'rig_id', LEVEL_SCHEMA),
    level_uncertainty_abs: metaNumber(raw.meta, 'level_uncertainty_abs', LEVEL_SCHEMA),
  };
  const notes = raw.meta.get('notes');
  if (notes !== undefined) meta.notes = notes;

  const rows: LevelRow[] = raw.rows.map((r, k) => {
    const caseId = r[1];
    if (caseId === undefined || caseId.trim() === '') {
      throw new BenchParseError(`Empty case_id in ${LEVEL_SCHEMA} at data row ${k + 1}`);
    }
    const row: LevelRow = {
      testId: r[0],
      caseId,
      measuredLevel: levelFractionCell(r, 2, 'measured_level', k + 1, LEVEL_SCHEMA),
    };
    const tolAbs = optionalPositiveCell(r, 3, 'tol_abs', k + 1, LEVEL_SCHEMA);
    if (tolAbs !== undefined) row.tolAbs = tolAbs;
    return row;
  });
  requireUniqueIds(
    rows.map((r) => r.testId),
    LEVEL_SCHEMA,
  );
  return { meta, rows };
}

// ---------------------------------------------------------------------------
// Agreement metrics
// ---------------------------------------------------------------------------

/** A measured series reduced to `{ testId, value }` for the join. */
interface MeasuredSeries {
  metric: 'dpFlow' | 'rjc';
  points: { testId: string; value: number; mdot: number }[];
}

/**
 * Reduce a parsed dpFlow file to the measured series consumed by
 * {@link computeAgreement} (value = dP, in flow/array order).
 */
export function dpFlowMeasured(data: DpFlowData): MeasuredSeries {
  return {
    metric: 'dpFlow',
    points: data.rows.map((r) => ({ testId: r.testId, value: r.dP, mdot: r.mdot })),
  };
}

/**
 * Reduce a parsed rjc file to the measured series. Measured Rjc is derived
 * per point as `(T_case_K − T_coolant_in_K) / Q_W` (K/W).
 *
 * A derived Rjc ≤ 0 (T_case at or below T_coolant_in while dissipating Q > 0)
 * is nonphysical — a sensor-swap or wiring fault — and throws rather than
 * feeding a garbage point into the agreement metrics. Q > 0 is already
 * guaranteed by {@link parseRjcCsv}; the finiteness check covers series
 * constructed outside the parser.
 */
export function rjcMeasured(data: RjcData): MeasuredSeries {
  return {
    metric: 'rjc',
    points: data.rows.map((r) => {
      const value = (r.Tcase - r.TcoolantIn) / r.Q;
      if (!Number.isFinite(value) || value <= 0) {
        throw new BenchParseError(
          `Nonphysical derived Rjc ${value} K/W for test_id "${r.testId}" ` +
            `(T_case_K must exceed T_coolant_in_K under load)`,
        );
      }
      return { testId: r.testId, value, mdot: r.mdot };
    }),
  };
}

/**
 * Log-log least-squares power-law exponent n for `y ≈ c·x^n`, fitted over the
 * arrays x, y (array-index order). Requires all-positive samples and ≥2 points.
 */
function logLogExponent(x: number[], y: number[]): number {
  const n = x.length;
  let sx = 0;
  let sy = 0;
  let sxx = 0;
  let sxy = 0;
  for (let i = 0; i < n; i++) {
    const lx = Math.log(x[i]);
    const ly = Math.log(y[i]);
    sx += lx;
    sy += ly;
    sxx += lx * lx;
    sxy += lx * ly;
  }
  const denom = n * sxx - sx * sx;
  return (n * sxy - sx * sy) / denom;
}

/**
 * Join a measured series to a predicted file on `test_id` and compute the
 * agreement report + verdict. `kind` fixes the metric and pass band; predicted
 * metric must match.
 *
 * Throws {@link BenchParseError} on any id mismatch (missing or extra ids).
 * All reductions run in measured-array order.
 */
export function computeAgreement(
  kind: 'dpFlow' | 'rjc',
  measured: MeasuredSeries,
  predicted: PredictedData,
): AgreementReport {
  if (measured.metric !== kind) {
    throw new BenchParseError(
      `Measured series is ${measured.metric} but compare kind is ${kind}`,
    );
  }
  if (predicted.metric !== kind) {
    throw new BenchParseError(
      `Predicted file is ${predicted.metric} but compare kind is ${kind}`,
    );
  }

  // Join on test_id — missing OR extra ids are a hard error.
  const predById = new Map<string, number>();
  for (const p of predicted.rows) predById.set(p.testId, p.value);
  const measuredIds = new Set(measured.points.map((m) => m.testId));

  const missing: string[] = [];
  for (const m of measured.points) {
    if (!predById.has(m.testId)) missing.push(m.testId);
  }
  const extra: string[] = [];
  for (const p of predicted.rows) {
    if (!measuredIds.has(p.testId)) extra.push(p.testId);
  }
  if (missing.length > 0 || extra.length > 0) {
    const parts: string[] = [];
    if (missing.length > 0) parts.push(`predicted missing test_id(s): ${missing.join(', ')}`);
    if (extra.length > 0) parts.push(`predicted has extra test_id(s): ${extra.join(', ')}`);
    throw new BenchParseError(`Join mismatch — ${parts.join('; ')}`);
  }

  // Points in measured (flow) order.
  const points: AgreementPoint[] = measured.points.map((m) => {
    const predVal = predById.get(m.testId)!;
    if (m.value === 0) {
      throw new BenchParseError(`Measured value is zero for test_id "${m.testId}" — relErr undefined`);
    }
    return {
      testId: m.testId,
      measured: m.value,
      predicted: predVal,
      relErr: (predVal - m.value) / m.value,
    };
  });

  // Reductions in array-index order.
  let absSum = 0;
  let signedSum = 0;
  for (let i = 0; i < points.length; i++) {
    absSum += Math.abs(points[i].relErr);
    signedSum += points[i].relErr;
  }
  const nPts = points.length;
  const maeRel = nPts > 0 ? absSum / nPts : 0;
  const biasRel = nPts > 0 ? signedSum / nPts : 0;

  const passBand = PASS_BAND[kind];

  // Shape exponent (dpFlow only): log-log LSQ of both series vs ṁ. The fit
  // needs ≥2 points and all-positive samples (log domain); parse-time
  // positivity covers the measured side, but predicted values are not
  // constrained, so the fit can still be impossible. When it is, record that
  // fact — an uncomputed shape must never grant the bias exemption below.
  let shapeExponent: ShapeExponent | undefined;
  let deltaN = 0;
  let shapeComputed = false;
  if (kind === 'dpFlow') {
    const mdots = measured.points.map((m) => m.mdot);
    const meas = measured.points.map((m) => m.value);
    const pred = measured.points.map((m) => predById.get(m.testId)!);
    const allPositive =
      mdots.every((v) => v > 0) && meas.every((v) => v > 0) && pred.every((v) => v > 0);
    if (nPts >= 2 && allPositive) {
      const nMeas = logLogExponent(mdots, meas);
      const nPred = logLogExponent(mdots, pred);
      shapeExponent = { measured: nMeas, predicted: nPred };
      deltaN = nPred - nMeas;
      shapeComputed = true;
    }
  }

  // Adequacy (dpFlow only): ≥8 pts AND ṁ span ≥3×.
  let adequate = true;
  let adequacyReason: string | undefined;
  if (kind === 'dpFlow') {
    const mdots = measured.points.map((m) => m.mdot);
    const lo = Math.min(...mdots);
    const hi = Math.max(...mdots);
    const span = lo > 0 ? hi / lo : Infinity;
    if (nPts < MIN_DPFLOW_POINTS) {
      adequate = false;
      adequacyReason = `only ${nPts} points (need ≥${MIN_DPFLOW_POINTS})`;
    } else if (span < MIN_DPFLOW_SPAN) {
      adequate = false;
      adequacyReason = `ṁ span ${span.toFixed(2)}× (need ≥${MIN_DPFLOW_SPAN}×)`;
    }
  }

  // Verdict (tiering §4.3, verbatim):
  //   pass iff maeRel ≤ band;
  //   else pass-with-bias iff |maeRel − |biasRel|| ≤ 0.05
  //        AND (dpFlow only) |Δn| ≤ 0.2;
  //   else fail.
  // The dpFlow shape condition is evidence-based: if the exponent fit could
  // not run at all, there is no shape evidence, so the exemption is denied
  // (fail closed) rather than trivially granted with Δn = 0.
  let verdict: 'pass' | 'pass-with-bias' | 'fail';
  if (maeRel <= passBand) {
    verdict = 'pass';
  } else {
    const cleanOffset = Math.abs(maeRel - Math.abs(biasRel)) <= BIAS_SCATTER_TOL;
    const shapeOk =
      kind === 'dpFlow' ? shapeComputed && Math.abs(deltaN) <= SHAPE_EXPONENT_TOL : true;
    verdict = cleanOffset && shapeOk ? 'pass-with-bias' : 'fail';
  }

  const report: AgreementReport = {
    metric: kind,
    points,
    maeRel,
    biasRel,
    adequate,
    verdict,
    passBand,
  };
  if (shapeExponent !== undefined) report.shapeExponent = shapeExponent;
  if (adequacyReason !== undefined) report.adequacyReason = adequacyReason;
  return report;
}

/**
 * Join measured level rows to engine-solved predicted levels and gate each
 * point on an ABSOLUTE tolerance band. This module stays engine-free (module
 * docstring): the caller (the CLI, which has caseRunner + PropsAPI) solves
 * each row's `caseId` and passes the results in, keyed by `testId`.
 *
 * Throws {@link BenchParseError} if a row's `testId` has no entry in
 * `predictedByTestId` (a caller bug — every measured row must be solved).
 *
 * A rig-data hook, not a golden gate (design: E4/P3.2): no adequacy tier, no
 * bias exemption. Each point passes or fails on its own
 * `|predicted − measured| ≤ tolerance` (row `tol_abs` override, else
 * {@link DEFAULT_LEVEL_TOL_ABS}); the report verdict is `pass` iff every
 * point passes.
 */
export function computeLevelAgreement(
  data: LevelData,
  predictedByTestId: ReadonlyMap<string, number>,
): LevelAgreementReport {
  const missing: string[] = [];
  for (const r of data.rows) {
    if (!predictedByTestId.has(r.testId)) missing.push(r.testId);
  }
  if (missing.length > 0) {
    throw new BenchParseError(`Join mismatch — predicted missing test_id(s): ${missing.join(', ')}`);
  }

  const points: LevelPoint[] = data.rows.map((r) => {
    const predicted = predictedByTestId.get(r.testId)!;
    const tolAbs = r.tolAbs ?? DEFAULT_LEVEL_TOL_ABS;
    const absErr = Math.abs(predicted - r.measuredLevel);
    return {
      testId: r.testId,
      caseId: r.caseId,
      measured: r.measuredLevel,
      predicted,
      absErr,
      tolAbs,
      pass: absErr <= tolAbs,
    };
  });

  let sum = 0;
  for (const p of points) sum += p.absErr;
  const maeAbs = points.length > 0 ? sum / points.length : 0;

  const verdict: 'pass' | 'fail' = points.every((p) => p.pass) ? 'pass' : 'fail';

  return { metric: 'level', points, maeAbs, verdict };
}
