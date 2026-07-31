import assert from 'node:assert/strict';
import {
  mkdtempSync,
  readFileSync,
  rmSync,
  writeFileSync,
} from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { spawnSync } from 'node:child_process';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import {
  RP948_SLHX_COLUMNS,
  Rp948CalibrationInputError,
  buildRp948CalibrationReport,
  parseRp948SlhxCsv,
} from './rp948-slhx-calibration.mjs';

const SYNTHETIC_UA_PER_METER = 2.4;

function syntheticRow({
  id,
  split,
  mdot,
  cp,
  Lhx,
  TcapillaryIn,
  TsuctionIn,
  weight = 1,
}) {
  const capacityRate = mdot * cp;
  const epsilon = -Math.expm1(
    -SYNTHETIC_UA_PER_METER * Lhx / capacityRate,
  );
  const TsuctionOut =
    TsuctionIn + epsilon * (TcapillaryIn - TsuctionIn);
  return [
    id,
    'R134a',
    'subcooled',
    0,
    split,
    0.3048,
    6.35e-3,
    mdot,
    cp,
    Lhx,
    TcapillaryIn,
    TsuctionIn,
    TsuctionOut,
    weight,
  ].join(',');
}

function syntheticCsv(rows) {
  return [
    '# schema: cryostudio-rp948-slhx-calibration-v1',
    '# source_id: generated-unit-test-data',
    '# units: SI',
    '# property_basis: generated constant-cp inputs',
    RP948_SLHX_COLUMNS.join(','),
    ...rows,
    '',
  ].join('\n');
}

const VALID_ROWS = [
  syntheticRow({
    id: 's1',
    split: 'fit',
    mdot: 0.0030,
    cp: 900,
    Lhx: 1.2,
    TcapillaryIn: 305,
    TsuctionIn: 265,
  }),
  syntheticRow({
    id: 's2',
    split: 'fit',
    mdot: 0.0040,
    cp: 980,
    Lhx: 1.8,
    TcapillaryIn: 310,
    TsuctionIn: 270,
    weight: 2,
  }),
  syntheticRow({
    id: 's3',
    split: 'fit',
    mdot: 0.0050,
    cp: 1050,
    Lhx: 2.0,
    TcapillaryIn: 315,
    TsuctionIn: 275,
  }),
  syntheticRow({
    id: 's4',
    split: 'holdout',
    mdot: 0.0035,
    cp: 930,
    Lhx: 1.5,
    TcapillaryIn: 308,
    TsuctionIn: 268,
  }),
  syntheticRow({
    id: 's5',
    split: 'holdout',
    mdot: 0.0045,
    cp: 1010,
    Lhx: 1.7,
    TcapillaryIn: 312,
    TsuctionIn: 272,
  }),
  syntheticRow({
    id: 's6',
    split: 'holdout',
    mdot: 0.0055,
    cp: 1080,
    Lhx: 2.1,
    TcapillaryIn: 318,
    TsuctionIn: 278,
  }),
];

test('recovers a known synthetic UA′ and keeps holdout error near zero', () => {
  const parsed = parseRp948SlhxCsv(syntheticCsv(VALID_ROWS));
  const report = buildRp948CalibrationReport(parsed, 1.5);

  assert.equal(report.counts.total, 6);
  assert.equal(report.counts.fit, 3);
  assert.equal(report.counts.holdout, 3);
  assert.ok(Math.abs(report.fittedUaPerMeter - SYNTHETIC_UA_PER_METER) < 1e-10);
  assert.ok(report.temperatureError.fit.fitted.rmseK < 1e-10);
  assert.ok(report.temperatureError.holdout.fitted.rmseK < 1e-10);
  assert.ok(
    report.temperatureError.holdout.fitted.maeK <
      report.temperatureError.holdout.baseline.maeK,
  );
  assert.deepEqual(Object.keys(report).includes('rows'), false);
});

test('rejects an extra or reordered column', () => {
  const csv = syntheticCsv(VALID_ROWS).replace(
    RP948_SLHX_COLUMNS.join(','),
    [...RP948_SLHX_COLUMNS.slice(1), RP948_SLHX_COLUMNS[0]].join(','),
  );
  assert.throws(
    () => parseRp948SlhxCsv(csv),
    (error) =>
      error instanceof Rp948CalibrationInputError &&
      error.message.includes('Column header must be exactly'),
  );
});

test('rejects duplicate IDs and an inadequate holdout', () => {
  const duplicate = VALID_ROWS[1].replace(/^s2,/, 's1,');
  assert.throws(
    () =>
      parseRp948SlhxCsv(
        syntheticCsv([
          VALID_ROWS[0],
          duplicate,
          VALID_ROWS[2],
          ...VALID_ROWS.slice(3),
        ]),
      ),
    /Duplicate test_id/,
  );

  assert.throws(
    () =>
      parseRp948SlhxCsv(
        syntheticCsv([...VALID_ROWS.slice(0, 3), VALID_ROWS[3]]),
      ),
    /At least 3 holdout rows/,
  );
});

test('rejects non-finite and physically impossible measurements', () => {
  const nonFinite = VALID_ROWS[0].replace(',0.003,', ',NaN,');
  assert.throws(
    () =>
      parseRp948SlhxCsv(
        syntheticCsv([nonFinite, ...VALID_ROWS.slice(1)]),
      ),
    /Non-finite "mdot_kg_per_s"/,
  );

  const cells = VALID_ROWS[0].split(',');
  cells[12] = cells[10];
  assert.throws(
    () =>
      parseRp948SlhxCsv(
        syntheticCsv([cells.join(','), ...VALID_ROWS.slice(1)]),
      ),
    /Unphysical suction temperature lift/,
  );
});

test('rejects quality-inlet, oil-bearing, and out-of-envelope geometry rows', () => {
  const quality = VALID_ROWS[0].split(',');
  quality[2] = 'quality';
  assert.throws(
    () =>
      parseRp948SlhxCsv(
        syntheticCsv([quality.join(','), ...VALID_ROWS.slice(1)]),
      ),
    /"inlet_regime".*must be "subcooled"/,
  );

  const oil = VALID_ROWS[0].split(',');
  oil[3] = '0.015';
  assert.throws(
    () =>
      parseRp948SlhxCsv(
        syntheticCsv([oil.join(','), ...VALID_ROWS.slice(1)]),
      ),
    /"oil_mass_fraction".*must be 0/,
  );

  const longEntrance = VALID_ROWS[0].split(',');
  longEntrance[5] = '3.4';
  assert.throws(
    () =>
      parseRp948SlhxCsv(
        syntheticCsv([longEntrance.join(','), ...VALID_ROWS.slice(1)]),
      ),
    /"Li_m".*must be in/,
  );
});

test('rejects a non-positive baseline UA′', () => {
  const parsed = parseRp948SlhxCsv(syntheticCsv(VALID_ROWS));
  assert.throws(
    () => buildRp948CalibrationReport(parsed, 0),
    /baseline UA′ must be a positive finite number/,
  );
});

test('CLI writes aggregate-only JSON for a valid operator-local file', () => {
  const directory = mkdtempSync(join(tmpdir(), 'rp948-slhx-test-'));
  try {
    const inputPath = join(directory, 'synthetic.rp948.csv');
    const outputPath = join(directory, 'aggregate.json');
    writeFileSync(inputPath, syntheticCsv(VALID_ROWS), 'utf8');

    const testDirectory = dirname(fileURLToPath(import.meta.url));
    const cliPath = resolve(testDirectory, '..', 'calibrate-rp948-slhx.mjs');
    const result = spawnSync(
      process.execPath,
      [cliPath, '--input', inputPath, '--json', outputPath],
      { encoding: 'utf8' },
    );

    assert.equal(result.status, 0, result.stderr);
    assert.match(result.stdout, /rows\s+6 \(fit 3, holdout 3\)/);
    const report = JSON.parse(readFileSync(outputPath, 'utf8'));
    assert.ok(
      Math.abs(report.fittedUaPerMeter - SYNTHETIC_UA_PER_METER) < 1e-10,
    );
    assert.equal(Object.hasOwn(report, 'rows'), false);
  } finally {
    rmSync(directory, { recursive: true, force: true });
  }
});
