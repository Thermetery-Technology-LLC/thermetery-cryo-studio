/**
 * Pure RP-948 SLHX calibration arithmetic.
 *
 * The licensed source rows are intentionally external to the repository. This
 * module accepts a strict, SI-only CSV prepared by an authorized operator and
 * returns aggregate calibration evidence only. It does not read the report,
 * bundle extracted tables, or reproduce row-level source values in its report.
 */

export const RP948_SLHX_SCHEMA = 'cryostudio-rp948-slhx-calibration-v1';

export const RP948_SLHX_COLUMNS = [
  'test_id',
  'fluid',
  'inlet_regime',
  'oil_mass_fraction',
  'split',
  'Li_m',
  'Ds_m',
  'mdot_kg_per_s',
  'cp_suction_J_per_kg_K',
  'Lhx_m',
  'T_capillary_in_K',
  'T_suction_in_K',
  'T_suction_out_K',
  'weight',
];

const REQUIRED_METADATA = ['schema', 'source_id', 'units', 'property_basis'];
const SPLITS = new Set(['fit', 'holdout']);
const ALLOWED_FLUIDS = new Set([
  'R134a',
  'R22',
  'R410A',
  'R600a',
  'R152a',
  'R12',
]);
const LI_MIN_M = 0.1524;
const LI_MAX_M = 0.6096;
const DS_MIN_M = 4.9276e-3;
const DS_MAX_M = 8.1026e-3;
const LHX_MIN_M = 0.508;
const LHX_MAX_M = 2.54;

export class Rp948CalibrationInputError extends Error {
  constructor(message) {
    super(message);
    this.name = 'Rp948CalibrationInputError';
  }
}

function parseCsv(text) {
  const lines = text.replace(/\r\n/g, '\n').split('\n');
  const metadata = new Map();
  let cursor = 0;

  for (; cursor < lines.length; cursor++) {
    const line = lines[cursor];
    if (line.trim() === '') continue;
    if (!line.startsWith('#')) break;

    const body = line.slice(1).trim();
    const colon = body.indexOf(':');
    if (colon < 0) {
      throw new Rp948CalibrationInputError(
        `Malformed metadata line (expected "# key: value"): ${line}`,
      );
    }
    const key = body.slice(0, colon).trim();
    const value = body.slice(colon + 1).trim();
    if (key === '' || value === '') {
      throw new Rp948CalibrationInputError(`Empty metadata key or value: ${line}`);
    }
    if (metadata.has(key)) {
      throw new Rp948CalibrationInputError(`Duplicate metadata key: ${key}`);
    }
    metadata.set(key, value);
  }

  if (cursor >= lines.length) {
    throw new Rp948CalibrationInputError('CSV has no column header');
  }

  const columns = lines[cursor].split(',').map((cell) => cell.trim());
  cursor++;
  if (
    columns.length !== RP948_SLHX_COLUMNS.length ||
    columns.some((column, index) => column !== RP948_SLHX_COLUMNS[index])
  ) {
    throw new Rp948CalibrationInputError(
      `Column header must be exactly: ${RP948_SLHX_COLUMNS.join(',')}`,
    );
  }

  const rows = [];
  for (; cursor < lines.length; cursor++) {
    if (lines[cursor].trim() === '') continue;
    const cells = lines[cursor].split(',').map((cell) => cell.trim());
    if (cells.length !== RP948_SLHX_COLUMNS.length) {
      throw new Rp948CalibrationInputError(
        `Data row ${rows.length + 1} has ${cells.length} columns; ` +
          `expected ${RP948_SLHX_COLUMNS.length}`,
      );
    }
    rows.push(cells);
  }

  return { metadata, rows };
}

function requiredMetadata(metadata, key) {
  const value = metadata.get(key);
  if (value === undefined) {
    throw new Rp948CalibrationInputError(`Missing "# ${key}:" metadata`);
  }
  return value;
}

function finiteCell(raw, column, rowNumber) {
  if (raw === '') {
    throw new Rp948CalibrationInputError(
      `Empty "${column}" at data row ${rowNumber}`,
    );
  }
  const value = Number(raw);
  if (!Number.isFinite(value)) {
    throw new Rp948CalibrationInputError(
      `Non-finite "${column}" at data row ${rowNumber}: ${raw}`,
    );
  }
  return value;
}

function positiveCell(raw, column, rowNumber) {
  const value = finiteCell(raw, column, rowNumber);
  if (value <= 0) {
    throw new Rp948CalibrationInputError(
      `Non-positive "${column}" at data row ${rowNumber}: ${raw}`,
    );
  }
  return value;
}

function rangedCell(raw, column, rowNumber, low, high) {
  const value = finiteCell(raw, column, rowNumber);
  if (value < low || value > high) {
    throw new Rp948CalibrationInputError(
      `"${column}" at data row ${rowNumber} must be in [${low}, ${high}]: ${raw}`,
    );
  }
  return value;
}

function deriveRow(cells, rowNumber) {
  const testId = cells[0];
  const fluid = cells[1];
  const inletRegime = cells[2];
  const oilMassFraction = finiteCell(
    cells[3],
    'oil_mass_fraction',
    rowNumber,
  );
  const split = cells[4];
  if (testId === '') {
    throw new Rp948CalibrationInputError(`Empty "test_id" at data row ${rowNumber}`);
  }
  if (!ALLOWED_FLUIDS.has(fluid)) {
    throw new Rp948CalibrationInputError(
      `"fluid" at data row ${rowNumber} is outside the RP-948 basis: ${fluid}`,
    );
  }
  if (inletRegime !== 'subcooled') {
    throw new Rp948CalibrationInputError(
      `"inlet_regime" at data row ${rowNumber} must be "subcooled": ${inletRegime}`,
    );
  }
  if (oilMassFraction !== 0) {
    throw new Rp948CalibrationInputError(
      `"oil_mass_fraction" at data row ${rowNumber} must be 0 for this pure-refrigerant ` +
        `calibration: ${oilMassFraction}`,
    );
  }
  if (!SPLITS.has(split)) {
    throw new Rp948CalibrationInputError(
      `"split" at data row ${rowNumber} must be "fit" or "holdout": ${split}`,
    );
  }

  const Li = rangedCell(cells[5], 'Li_m', rowNumber, LI_MIN_M, LI_MAX_M);
  const Ds = rangedCell(cells[6], 'Ds_m', rowNumber, DS_MIN_M, DS_MAX_M);
  const mdot = positiveCell(cells[7], 'mdot_kg_per_s', rowNumber);
  const cpSuction = positiveCell(cells[8], 'cp_suction_J_per_kg_K', rowNumber);
  const Lhx = rangedCell(
    cells[9],
    'Lhx_m',
    rowNumber,
    LHX_MIN_M,
    LHX_MAX_M,
  );
  const TcapillaryIn = positiveCell(cells[10], 'T_capillary_in_K', rowNumber);
  const TsuctionIn = positiveCell(cells[11], 'T_suction_in_K', rowNumber);
  const TsuctionOut = positiveCell(cells[12], 'T_suction_out_K', rowNumber);
  const weight = positiveCell(cells[13], 'weight', rowNumber);

  const driveK = TcapillaryIn - TsuctionIn;
  const liftK = TsuctionOut - TsuctionIn;
  if (driveK <= 0) {
    throw new Rp948CalibrationInputError(
      `Non-positive SLHX temperature drive at data row ${rowNumber}: ` +
        'T_capillary_in_K must exceed T_suction_in_K',
    );
  }
  if (liftK <= 0 || liftK >= driveK) {
    throw new Rp948CalibrationInputError(
      `Unphysical suction temperature lift at data row ${rowNumber}: ` +
        'require T_suction_in_K < T_suction_out_K < T_capillary_in_K',
    );
  }

  const epsilon = liftK / driveK;
  const heatCapacityRate = mdot * cpSuction;
  const effectiveUAPerMeter =
    -Math.log1p(-epsilon) * heatCapacityRate / Lhx;
  if (
    !Number.isFinite(heatCapacityRate) ||
    !Number.isFinite(effectiveUAPerMeter) ||
    effectiveUAPerMeter <= 0
  ) {
    throw new Rp948CalibrationInputError(
      `Non-finite derived capacity rate or UA′ at data row ${rowNumber}; ` +
        'check units and near-pinch temperatures',
    );
  }

  return {
    testId,
    fluid,
    inletRegime,
    oilMassFraction,
    split,
    Li,
    Ds,
    mdot,
    cpSuction,
    Lhx,
    TcapillaryIn,
    TsuctionIn,
    TsuctionOut,
    weight,
    driveK,
    epsilon,
    heatCapacityRate,
    effectiveUAPerMeter,
  };
}

/**
 * Parse and validate the operator-local RP-948 calibration CSV.
 */
export function parseRp948SlhxCsv(text) {
  const { metadata, rows: rawRows } = parseCsv(text);
  for (const key of REQUIRED_METADATA) requiredMetadata(metadata, key);

  if (metadata.get('schema') !== RP948_SLHX_SCHEMA) {
    throw new Rp948CalibrationInputError(
      `Wrong schema: expected "${RP948_SLHX_SCHEMA}", got "${metadata.get('schema')}"`,
    );
  }
  if (metadata.get('units') !== 'SI') {
    throw new Rp948CalibrationInputError(
      `Wrong units metadata: expected "SI", got "${metadata.get('units')}"`,
    );
  }
  if (rawRows.length === 0) {
    throw new Rp948CalibrationInputError('CSV has no data rows');
  }

  const rows = rawRows.map((cells, index) => deriveRow(cells, index + 1));
  const seen = new Set();
  for (const row of rows) {
    if (seen.has(row.testId)) {
      throw new Rp948CalibrationInputError(`Duplicate test_id: ${row.testId}`);
    }
    seen.add(row.testId);
  }

  const fitCount = rows.filter((row) => row.split === 'fit').length;
  const holdoutCount = rows.length - fitCount;
  if (fitCount < 3) {
    throw new Rp948CalibrationInputError(
      `At least 3 fit rows are required; got ${fitCount}`,
    );
  }
  if (holdoutCount < 3) {
    throw new Rp948CalibrationInputError(
      `At least 3 holdout rows are required; got ${holdoutCount}. ` +
        'A token holdout cannot qualify a new UA′',
    );
  }

  return {
    metadata: {
      schema: metadata.get('schema'),
      sourceId: metadata.get('source_id'),
      units: metadata.get('units'),
      propertyBasis: metadata.get('property_basis'),
    },
    rows,
  };
}

function predictedOutletK(row, uaPerMeter) {
  const ntu = uaPerMeter * row.Lhx / row.heatCapacityRate;
  const epsilon = -Math.expm1(-ntu);
  return row.TsuctionIn + epsilon * row.driveK;
}

function objective(rows, uaPerMeter) {
  let squaredError = 0;
  for (const row of rows) {
    const error = predictedOutletK(row, uaPerMeter) - row.TsuctionOut;
    squaredError += row.weight * error * error;
  }
  return squaredError;
}

/**
 * Fit one UA′ by minimizing weighted squared suction-outlet temperature error.
 * Each row's minimum is its effective UA′, so the aggregate global minimum is
 * bounded by the smallest/largest row values. A fixed grid finds every
 * resolved basin; fixed-iteration golden-section refinements choose the
 * lowest one deterministically without assuming the summed objective is
 * globally convex.
 */
export function fitUaPerMeter(rows) {
  if (rows.length === 0) {
    throw new Rp948CalibrationInputError('Cannot fit UA′ with zero rows');
  }

  const effectiveValues = rows.map((row) => row.effectiveUAPerMeter);
  const low = Math.min(...effectiveValues);
  const high = Math.max(...effectiveValues);
  if (low === high) return low;

  const gridIntervals = 4096;
  const step = (high - low) / gridIntervals;
  const sampled = [];
  for (let index = 0; index <= gridIntervals; index++) {
    const uaPerMeter = low + index * step;
    sampled.push({
      uaPerMeter,
      objective: objective(rows, uaPerMeter),
    });
  }

  const brackets = [];
  for (let index = 1; index < gridIntervals; index++) {
    if (
      sampled[index].objective <= sampled[index - 1].objective &&
      sampled[index].objective <= sampled[index + 1].objective
    ) {
      brackets.push([
        sampled[index - 1].uaPerMeter,
        sampled[index + 1].uaPerMeter,
      ]);
    }
  }
  if (brackets.length === 0) {
    const best = sampled.reduce((current, candidate) =>
      candidate.objective < current.objective ? candidate : current,
    );
    return best.uaPerMeter;
  }

  const goldenRatio = (Math.sqrt(5) - 1) / 2;
  const candidates = brackets.map(([bracketLow, bracketHigh]) => {
    let a = bracketLow;
    let b = bracketHigh;
    let c = b - goldenRatio * (b - a);
    let d = a + goldenRatio * (b - a);
    let fc = objective(rows, c);
    let fd = objective(rows, d);
    for (let iteration = 0; iteration < 100; iteration++) {
      if (fc <= fd) {
        b = d;
        d = c;
        fd = fc;
        c = b - goldenRatio * (b - a);
        fc = objective(rows, c);
      } else {
        a = c;
        c = d;
        fc = fd;
        d = a + goldenRatio * (b - a);
        fd = objective(rows, d);
      }
    }
    const uaPerMeter = (a + b) / 2;
    return { uaPerMeter, objective: objective(rows, uaPerMeter) };
  });
  return candidates.reduce((current, candidate) =>
    candidate.objective < current.objective ? candidate : current,
  ).uaPerMeter;
}

function weightedMedian(rows) {
  const ordered = [...rows].sort((a, b) => {
    const byUa = a.effectiveUAPerMeter - b.effectiveUAPerMeter;
    if (byUa !== 0) return byUa;
    if (a.testId < b.testId) return -1;
    if (a.testId > b.testId) return 1;
    return 0;
  });
  const totalWeight = ordered.reduce((sum, row) => sum + row.weight, 0);
  let cumulative = 0;
  for (const row of ordered) {
    cumulative += row.weight;
    if (cumulative >= totalWeight / 2) return row.effectiveUAPerMeter;
  }
  return ordered.at(-1).effectiveUAPerMeter;
}

function summarizeEffectiveUa(rows) {
  const totalWeight = rows.reduce((sum, row) => sum + row.weight, 0);
  return {
    weightedMeanWPerKm:
      rows.reduce(
        (sum, row) => sum + row.weight * row.effectiveUAPerMeter,
        0,
      ) / totalWeight,
    weightedMedianWPerKm: weightedMedian(rows),
  };
}

function errorMetrics(rows, uaPerMeter) {
  const totalWeight = rows.reduce((sum, row) => sum + row.weight, 0);
  let signed = 0;
  let absolute = 0;
  let squared = 0;
  for (const row of rows) {
    const error = predictedOutletK(row, uaPerMeter) - row.TsuctionOut;
    signed += row.weight * error;
    absolute += row.weight * Math.abs(error);
    squared += row.weight * error * error;
  }
  return {
    biasK: signed / totalWeight,
    maeK: absolute / totalWeight,
    rmseK: Math.sqrt(squared / totalWeight),
  };
}

/**
 * Build an aggregate-only calibration report. No test IDs, source rows, or
 * measured temperatures are returned.
 */
export function buildRp948CalibrationReport(parsed, baselineUaPerMeter = 1.5) {
  if (!Number.isFinite(baselineUaPerMeter) || baselineUaPerMeter <= 0) {
    throw new Rp948CalibrationInputError(
      `baseline UA′ must be a positive finite number: ${baselineUaPerMeter}`,
    );
  }

  const fitRows = parsed.rows.filter((row) => row.split === 'fit');
  const holdoutRows = parsed.rows.filter((row) => row.split === 'holdout');
  const fittedUaPerMeter = fitUaPerMeter(fitRows);

  return {
    schema: 'cryostudio-rp948-slhx-calibration-report-v1',
    sourceId: parsed.metadata.sourceId,
    propertyBasis: parsed.metadata.propertyBasis,
    units: {
      uaPerMeter: 'W/(K m)',
      temperatureError: 'K',
    },
    counts: {
      total: parsed.rows.length,
      fit: fitRows.length,
      holdout: holdoutRows.length,
    },
    baselineUaPerMeter,
    fittedUaPerMeter,
    effectiveUaPerMeter: {
      fit: summarizeEffectiveUa(fitRows),
      holdout: summarizeEffectiveUa(holdoutRows),
    },
    temperatureError: {
      fit: {
        baseline: errorMetrics(fitRows, baselineUaPerMeter),
        fitted: errorMetrics(fitRows, fittedUaPerMeter),
      },
      holdout: {
        baseline: errorMetrics(holdoutRows, baselineUaPerMeter),
        fitted: errorMetrics(holdoutRows, fittedUaPerMeter),
      },
    },
  };
}
