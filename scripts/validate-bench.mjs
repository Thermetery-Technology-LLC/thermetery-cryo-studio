#!/usr/bin/env node
/**
 * Bench-validation CLI (M10.2, `level` kind added E4/P3.2). Compares a
 * measured campaign CSV against predicted values and prints a point table +
 * agreement verdict.
 *
 *   node scripts/validate-bench.mjs compare \
 *     --kind dpflow|rjc \
 *     --measured <measured.csv> \
 *     --predicted <predicted.csv> \
 *     [--json <out.json>]
 *
 *   node scripts/validate-bench.mjs compare \
 *     --kind level \
 *     --measured <measured.csv> \
 *     [--cases <dir, default validation/golden/cases>] \
 *     [--json <out.json>]
 *
 * `level` has no `--predicted` file: each measured row names a
 * `cryobench-golden-case-v1` case (flooded, `flooded.chargeInverse`
 * populated) that this script solves through `caseRunner.solveCase` and
 * reads `PlateSimResult.flooded.levelFraction` from — the harness IS the
 * predictor for this kind. A case that solves but never runs the
 * level-from-charge outer loop (no `result.flooded`, e.g. the M2 solver
 * has not landed yet) is a hard exit-2 error, not a silent skip.
 *
 * Exit codes (consumed by CI):
 *   0  pass / pass-with-bias
 *   1  fail
 *   2  parse error, adequacy failure, or bad usage
 *
 * The `predict` subcommand — running the simulator per point to emit a
 * predicted CSV — is OUT OF SCOPE for v2.2 (decision D-a: droppable stretch,
 * ships with the measurement campaign). It is a clear exit-2 stub here.
 * (`level` is unaffected — it solves inline under `compare`, not `predict`.)
 *
 * The bench arithmetic lives in `src/engine/validation/bench.ts` (pure, no
 * engine imports); this script loads it, and `caseRunner.ts` for `level`,
 * through the Vite SSR helper so the extensionless TS imports resolve
 * without a build step.
 */

import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import { loadModule, closeEngine } from './lib/loadEngine.mjs';

const __dirname = dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = resolve(__dirname, '..');

/** Minimal `--flag value` parser (no external deps). */
function parseArgs(argv) {
  const out = {};
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a.startsWith('--')) {
      const key = a.slice(2);
      const next = argv[i + 1];
      if (next === undefined || next.startsWith('--')) {
        out[key] = true;
      } else {
        out[key] = next;
        i++;
      }
    }
  }
  return out;
}

function usage() {
  process.stderr.write(
    [
      'Usage:',
      '  validate-bench compare --kind dpflow|rjc --measured <csv> --predicted <csv> [--json <out>]',
      '  validate-bench compare --kind level --measured <csv> [--cases <dir>] [--json <out>]',
      '  validate-bench predict  (out of scope for v2.2)',
      '',
    ].join('\n'),
  );
}

/** Format a number for the console table (fixed sig-figs, SI-plain). */
function fmt(n) {
  if (!Number.isFinite(n)) return String(n);
  if (n === 0) return '0';
  const abs = Math.abs(n);
  if (abs >= 1e4 || abs < 1e-3) return n.toExponential(4);
  return n.toPrecision(6);
}

/** Print the point table + summary to stdout. */
function printReport(report, kind) {
  const unit = kind === 'dpflow' ? 'dP_Pa' : 'Rjc_K_per_W';
  const rows = report.points.map((p) => [
    p.testId,
    fmt(p.measured),
    fmt(p.predicted),
    `${(p.relErr * 100).toFixed(2)}%`,
  ]);
  const header = ['test_id', `measured_${unit}`, `predicted_${unit}`, 'relErr'];
  const widths = header.map((h, c) =>
    Math.max(h.length, ...rows.map((r) => r[c].length)),
  );
  const line = (cells) => cells.map((c, i) => c.padEnd(widths[i])).join('  ');

  process.stdout.write(line(header) + '\n');
  process.stdout.write(widths.map((w) => '-'.repeat(w)).join('  ') + '\n');
  for (const r of rows) process.stdout.write(line(r) + '\n');
  process.stdout.write('\n');

  process.stdout.write(`metric:      ${report.metric}\n`);
  process.stdout.write(`maeRel:      ${(report.maeRel * 100).toFixed(3)}%\n`);
  process.stdout.write(`biasRel:     ${(report.biasRel * 100).toFixed(3)}%\n`);
  if (report.shapeExponent) {
    const dn = report.shapeExponent.predicted - report.shapeExponent.measured;
    process.stdout.write(
      `shape n:     measured ${report.shapeExponent.measured.toFixed(4)}, ` +
        `predicted ${report.shapeExponent.predicted.toFixed(4)} (Δn ${dn.toFixed(4)})\n`,
    );
  }
  process.stdout.write(`passBand:    ${(report.passBand * 100).toFixed(1)}%\n`);
  process.stdout.write(
    `adequate:    ${report.adequate}${report.adequacyReason ? ` (${report.adequacyReason})` : ''}\n`,
  );
  process.stdout.write(`verdict:     ${report.verdict.toUpperCase()}\n`);
}

/** Print the point table + summary to stdout for a `level` compare. */
function printLevelReport(report) {
  const rows = report.points.map((p) => [
    p.testId,
    p.caseId,
    fmt(p.measured),
    fmt(p.predicted),
    fmt(p.absErr),
    fmt(p.tolAbs),
    p.pass ? 'PASS' : 'FAIL',
  ]);
  const header = ['test_id', 'case_id', 'measured_level', 'predicted_level', 'absErr', 'tolAbs', 'result'];
  const widths = header.map((h, c) => Math.max(h.length, ...rows.map((r) => r[c].length)));
  const line = (cells) => cells.map((c, i) => c.padEnd(widths[i])).join('  ');

  process.stdout.write(line(header) + '\n');
  process.stdout.write(widths.map((w) => '-'.repeat(w)).join('  ') + '\n');
  for (const r of rows) process.stdout.write(line(r) + '\n');
  process.stdout.write('\n');

  process.stdout.write(`metric:      ${report.metric}\n`);
  process.stdout.write(`maeAbs:      ${fmt(report.maeAbs)}\n`);
  process.stdout.write(`verdict:     ${report.verdict.toUpperCase()}\n`);
}

/**
 * `--kind level`: no `--predicted` file — each measured row's `case_id` is
 * solved through `caseRunner.solveCase` right here, and the harness itself
 * is the predictor. Kept separate from {@link runCompare} because the CLI
 * surface (no `--predicted`, plus `--cases`) and the engine dependency
 * (props + caseRunner, vs. bench.ts alone) genuinely differ.
 */
async function runCompareLevel(args) {
  if (typeof args.measured !== 'string') {
    process.stderr.write('error: --measured is required\n');
    usage();
    return 2;
  }
  const casesDir = typeof args.cases === 'string' ? args.cases : 'validation/golden/cases';

  const bench = await loadModule('/src/engine/validation/bench.ts');
  const { parseLevelCsv, computeLevelAgreement, BenchParseError } = bench;

  let data;
  try {
    const measuredText = readFileSync(resolve(REPO_ROOT, args.measured), 'utf8');
    data = parseLevelCsv(measuredText);
  } catch (err) {
    if (err instanceof BenchParseError) {
      process.stderr.write(`parse error: ${err.message}\n`);
      return 2;
    }
    process.stderr.write(`error: ${err.message}\n`);
    return 2;
  }

  const runner = await loadModule('/src/engine/validation/caseRunner.ts');
  const propsMod = await loadModule('/src/engine/props/index.ts');
  const props = await propsMod.getProps();

  const predictedByTestId = new Map();
  for (const row of data.rows) {
    const casePath = resolve(REPO_ROOT, casesDir, `${row.caseId}.json`);
    let gcase;
    try {
      gcase = JSON.parse(readFileSync(casePath, 'utf8'));
    } catch (err) {
      process.stderr.write(
        `error: cannot read case "${row.caseId}" for test_id "${row.testId}" at ${casePath}: ${err.message}\n`,
      );
      return 2;
    }
    let solved;
    try {
      solved = runner.solveCase(gcase, props);
    } catch (err) {
      process.stderr.write(
        `error: solving case "${row.caseId}" for test_id "${row.testId}" failed: ${err.message}\n`,
      );
      return 2;
    }
    const { result } = solved;
    if (!result.ok || !result.flooded) {
      process.stderr.write(
        `error: case "${row.caseId}" for test_id "${row.testId}" produced no flooded level result ` +
          `(ok=${result.ok}, flooded=${result.flooded !== undefined}) — is chargeInverse populated ` +
          `and the level-from-charge solve wired up?\n`,
      );
      return 2;
    }
    predictedByTestId.set(row.testId, result.flooded.levelFraction);
  }

  let report;
  try {
    report = computeLevelAgreement(data, predictedByTestId);
  } catch (err) {
    if (err instanceof BenchParseError) {
      process.stderr.write(`parse error: ${err.message}\n`);
      return 2;
    }
    throw err;
  }

  printLevelReport(report);

  if (typeof args.json === 'string') {
    writeFileSync(resolve(REPO_ROOT, args.json), JSON.stringify(report, null, 2) + '\n', 'utf8');
    process.stdout.write(`\nwrote ${args.json}\n`);
  }

  return report.verdict === 'fail' ? 1 : 0;
}

async function runCompare(args) {
  const kind = args.kind;
  if (kind === 'level') {
    return runCompareLevel(args);
  }
  if (kind !== 'dpflow' && kind !== 'rjc') {
    process.stderr.write(`error: --kind must be "dpflow", "rjc", or "level" (got ${kind ?? '<none>'})\n`);
    usage();
    return 2;
  }
  if (typeof args.measured !== 'string' || typeof args.predicted !== 'string') {
    process.stderr.write('error: --measured and --predicted are required\n');
    usage();
    return 2;
  }

  const bench = await loadModule('/src/engine/validation/bench.ts');
  const {
    parseDpFlowCsv,
    parseRjcCsv,
    parsePredictedCsv,
    computeAgreement,
    dpFlowMeasured,
    rjcMeasured,
    BenchParseError,
  } = bench;

  const internalKind = kind === 'dpflow' ? 'dpFlow' : 'rjc';

  let report;
  try {
    const measuredText = readFileSync(resolve(REPO_ROOT, args.measured), 'utf8');
    const predictedText = readFileSync(resolve(REPO_ROOT, args.predicted), 'utf8');
    const predicted = parsePredictedCsv(predictedText);
    const measured =
      kind === 'dpflow'
        ? dpFlowMeasured(parseDpFlowCsv(measuredText))
        : rjcMeasured(parseRjcCsv(measuredText));
    report = computeAgreement(internalKind, measured, predicted);
  } catch (err) {
    if (err instanceof BenchParseError) {
      process.stderr.write(`parse error: ${err.message}\n`);
      return 2;
    }
    // ENOENT etc.
    process.stderr.write(`error: ${err.message}\n`);
    return 2;
  }

  printReport(report, kind);

  if (typeof args.json === 'string') {
    writeFileSync(resolve(REPO_ROOT, args.json), JSON.stringify(report, null, 2) + '\n', 'utf8');
    process.stdout.write(`\nwrote ${args.json}\n`);
  }

  // Adequacy is a hard gate (exit 2) even if the verdict would pass — the
  // dataset is too thin to trust.
  if (!report.adequate) {
    process.stderr.write(`\nadequacy error: ${report.adequacyReason}\n`);
    return 2;
  }

  return report.verdict === 'fail' ? 1 : 0;
}

function runPredict() {
  process.stderr.write(
    'predict: not implemented in v2.2 — predict mode ships with the measurement campaign.\n' +
      'Use "compare" against a predicted CSV produced out-of-band.\n',
  );
  return 2;
}

async function main() {
  const [sub, ...rest] = process.argv.slice(2);
  const args = parseArgs(rest);

  let code;
  try {
    if (sub === 'compare') {
      code = await runCompare(args);
    } else if (sub === 'predict') {
      code = runPredict();
    } else {
      process.stderr.write(`error: unknown subcommand ${sub ? `"${sub}"` : '<none>'}\n`);
      usage();
      code = 2;
    }
  } finally {
    await closeEngine();
  }
  process.exit(code);
}

main().catch((err) => {
  process.stderr.write(`fatal: ${err?.stack ?? err}\n`);
  process.exit(2);
});
