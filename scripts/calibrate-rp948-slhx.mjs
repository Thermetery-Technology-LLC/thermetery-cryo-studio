#!/usr/bin/env node
/**
 * License-safe RP-948 SLHX UA′ calibration CLI.
 *
 * Usage:
 *   node scripts/calibrate-rp948-slhx.mjs \
 *     --input validation/bench/private/rp948/slhx.csv \
 *     [--baseline-uap 1.5] \
 *     [--json validation/bench/private/rp948/aggregate-report.json]
 */

import { readFileSync, writeFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  Rp948CalibrationInputError,
  buildRp948CalibrationReport,
  parseRp948SlhxCsv,
} from './lib/rp948-slhx-calibration.mjs';

const scriptDir = dirname(fileURLToPath(import.meta.url));
const repoRoot = resolve(scriptDir, '..');

function usage(stream = process.stderr) {
  stream.write(
    [
      'Usage:',
      '  calibrate-rp948-slhx --input <operator-local.csv> [--baseline-uap 1.5] [--json <out>]',
      '',
      'The input must use schema cryostudio-rp948-slhx-calibration-v1.',
      'Licensed source rows remain operator-local; output contains aggregates only.',
      '',
    ].join('\n'),
  );
}

function parseArgs(argv) {
  const allowed = new Set(['input', 'baseline-uap', 'json', 'help']);
  const args = {};
  for (let index = 0; index < argv.length; index++) {
    const token = argv[index];
    if (!token.startsWith('--')) {
      throw new Rp948CalibrationInputError(`Unexpected positional argument: ${token}`);
    }
    const key = token.slice(2);
    if (!allowed.has(key)) {
      throw new Rp948CalibrationInputError(`Unknown option: --${key}`);
    }
    if (key === 'help') {
      args.help = true;
      continue;
    }
    const value = argv[index + 1];
    if (value === undefined || value.startsWith('--')) {
      throw new Rp948CalibrationInputError(`Missing value for --${key}`);
    }
    if (args[key] !== undefined) {
      throw new Rp948CalibrationInputError(`Duplicate option: --${key}`);
    }
    args[key] = value;
    index++;
  }
  return args;
}

function number(value, name) {
  const parsed = Number(value);
  if (value === '' || !Number.isFinite(parsed) || parsed <= 0) {
    throw new Rp948CalibrationInputError(
      `${name} must be a positive finite number: ${value}`,
    );
  }
  return parsed;
}

function format(value) {
  return value.toFixed(4);
}

function printMetrics(label, metrics) {
  process.stdout.write(
    `${label.padEnd(22)} bias ${format(metrics.biasK)} K  ` +
      `MAE ${format(metrics.maeK)} K  RMSE ${format(metrics.rmseK)} K\n`,
  );
}

function printReport(report) {
  process.stdout.write('RP-948 SLHX UA′ calibration\n');
  process.stdout.write(
    `rows                  ${report.counts.total} ` +
      `(fit ${report.counts.fit}, holdout ${report.counts.holdout})\n`,
  );
  process.stdout.write(
    `baseline UA′          ${format(report.baselineUaPerMeter)} W/(K m)\n`,
  );
  process.stdout.write(
    `fitted UA′            ${format(report.fittedUaPerMeter)} W/(K m)\n`,
  );
  process.stdout.write('\n');
  printMetrics('fit / baseline', report.temperatureError.fit.baseline);
  printMetrics('fit / fitted', report.temperatureError.fit.fitted);
  printMetrics('holdout / baseline', report.temperatureError.holdout.baseline);
  printMetrics('holdout / fitted', report.temperatureError.holdout.fitted);
}

function main() {
  let args;
  try {
    args = parseArgs(process.argv.slice(2));
    if (args.help) {
      usage(process.stdout);
      return 0;
    }
    if (typeof args.input !== 'string') {
      throw new Rp948CalibrationInputError('--input is required');
    }

    const inputPath = resolve(repoRoot, args.input);
    const baseline =
      args['baseline-uap'] === undefined
        ? 1.5
        : number(args['baseline-uap'], '--baseline-uap');
    const parsed = parseRp948SlhxCsv(readFileSync(inputPath, 'utf8'));
    const report = buildRp948CalibrationReport(parsed, baseline);
    printReport(report);

    if (typeof args.json === 'string') {
      const outputPath = resolve(repoRoot, args.json);
      writeFileSync(outputPath, `${JSON.stringify(report, null, 2)}\n`, 'utf8');
      process.stdout.write(`\nwrote aggregate report: ${args.json}\n`);
    }
    return 0;
  } catch (error) {
    const prefix =
      error instanceof Rp948CalibrationInputError ? 'input error' : 'error';
    process.stderr.write(`${prefix}: ${error.message}\n`);
    if (args === undefined || args.input === undefined) usage();
    return 2;
  }
}

process.exitCode = main();
