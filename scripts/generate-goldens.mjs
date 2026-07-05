#!/usr/bin/env node
/**
 * Validation-ledger golden generator (M10.1, design §1.3).
 *
 * Re-solves every committed case through the SHARED engine path
 * (`src/engine/validation/caseRunner.ts`, loaded via Vite so the same
 * canonicalizer the vitest byte-gate uses produces byte-identical text) and
 * either byte-checks or (re)writes `validation/golden/expected/wasm-cpu/*.json`.
 *
 * CLI (design §1.3):
 *   --check   (default) re-solve, canonicalize, byte-compare against the
 *             committed expected files. Exit 0 clean; exit 1 with a per-case
 *             diff summary (first differing JSON path + both values).
 *   --write   refuses unless (a) an expected file is missing, or (b) the engine
 *             version consts differ from the fixture's `engine` block. Prints
 *             the pinned-version guidance otherwise.
 *   --force   writes regardless (fixture bootstrap / formatting migration).
 *
 * Determinism: running --write twice produces byte-identical files (the
 * canonicalizer is pure and no timestamps/paths are emitted).
 *
 * npm package installs are forbidden for this executor: if the Vite module
 * runner and its ssrLoadModule fallback both fail, loadEngine throws and this
 * script stops (the tsx last-resort fallback is [F]-approved-only).
 */
import { readFileSync, writeFileSync, existsSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { loadModule, closeEngine } from './lib/loadEngine.mjs';

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const CASES_DIR = path.join(REPO_ROOT, 'validation', 'golden', 'cases');
const EXPECTED_DIR = path.join(REPO_ROOT, 'validation', 'golden', 'expected', 'wasm-cpu');

const NODE_MAJOR = Number(process.versions.node.split('.')[0]);

// Cases added by a later milestone but not yet solvable here are skipped by id
// (design §1.1: the segmented golden lands with M11.4, after M10.1+M11.2).
const DEFERRED_CASE_IDS = new Set(['cycle-single-r134a-seg8-suction']);

function parseArgs(argv) {
  const flags = new Set(argv.slice(2));
  const mode = flags.has('--write') ? 'write' : 'check';
  const force = flags.has('--force');
  return { mode, force };
}

/** First differing JSON path between two strings' parsed trees (locator for --check). */
function firstDiff(aStr, bStr) {
  let a;
  let b;
  try {
    a = JSON.parse(aStr);
    b = JSON.parse(bStr);
  } catch {
    return { path: '(unparseable)', a: '<parse error>', b: '<parse error>' };
  }
  const walk = (x, y, p) => {
    if (typeof x !== typeof y) return { path: p, a: x, b: y };
    if (x === null || typeof x !== 'object') {
      return x === y ? null : { path: p, a: x, b: y };
    }
    if (Array.isArray(x) !== Array.isArray(y)) return { path: p, a: x, b: y };
    if (Array.isArray(x)) {
      if (x.length !== y.length) return { path: `${p}.length`, a: x.length, b: y.length };
      for (let i = 0; i < x.length; i++) {
        const d = walk(x[i], y[i], `${p}[${i}]`);
        if (d) return d;
      }
      return null;
    }
    const keys = new Set([...Object.keys(x), ...Object.keys(y)]);
    for (const k of [...keys].sort()) {
      const d = walk(x[k], y[k], p ? `${p}.${k}` : k);
      if (d) return d;
    }
    return null;
  };
  return walk(a, b, '') ?? { path: '(none)', a: null, b: null };
}

function shorten(v) {
  const s = JSON.stringify(v);
  if (s === undefined) return 'undefined';
  return s.length > 80 ? `${s.slice(0, 77)}...` : s;
}

async function main() {
  const { mode, force } = parseArgs(process.argv);

  // Shared engine surface.
  const propsMod = await loadModule('src/engine/props/index.ts');
  if (typeof propsMod.getProps !== 'function') {
    throw new Error('generate-goldens: src/engine/props did not export getProps');
  }
  const props = await propsMod.getProps();
  const runner = await loadModule('src/engine/validation/caseRunner.ts');
  const goldens = await loadModule('src/engine/validation/goldens.ts');

  const current = runner.currentEngineBlock();

  const caseFiles = readdirSync(CASES_DIR)
    .filter((f) => f.endsWith('.json'))
    .sort();

  const mismatches = [];
  const wrote = [];
  const skippedWrite = [];
  const deferred = [];

  for (const file of caseFiles) {
    const casePath = path.join(CASES_DIR, file);
    const gcase = JSON.parse(readFileSync(casePath, 'utf8'));

    if (DEFERRED_CASE_IDS.has(gcase.caseId)) {
      deferred.push(gcase.caseId);
      continue;
    }

    const t0 = Date.now();
    const expected = runner.buildExpected(gcase, props, NODE_MAJOR);
    const solveMs = Date.now() - t0;

    // Expected files: no indent (size — they carry the per-voxel arrays).
    const actualText = goldens.canonicalStringify(expected, 0);
    const expectedPath = path.join(EXPECTED_DIR, `${gcase.caseId}.json`);
    const exists = existsSync(expectedPath);

    if (mode === 'check') {
      if (!exists) {
        mismatches.push({ caseId: gcase.caseId, reason: 'expected file missing' });
        continue;
      }
      const committed = readFileSync(expectedPath, 'utf8');
      if (committed !== actualText) {
        const committedEngine = JSON.parse(committed).engine ?? {};
        const bumped =
          committedEngine.cycle !== current.cycle || committedEngine.e1 !== current.e1;
        const diff = firstDiff(committed, actualText);
        mismatches.push({
          caseId: gcase.caseId,
          reason: bumped
            ? "Engine version bumped without regenerating goldens — run 'npm run goldens:gen' and commit the reviewed fixture diff."
            : 'Numeric drift at ' +
              gcase.caseId +
              ' without an engine-version bump — either revert the change or bump ' +
              'CYCLE_ENGINE_VERSION/E1_ENGINE_VERSION and regenerate (docs/validation.md §Regeneration).',
          diffPath: diff.path,
          committedValue: shorten(diff.a),
          actualValue: shorten(diff.b),
        });
      }
      console.log(`  ${gcase.caseId}: solved in ${solveMs} ms`);
    } else {
      // --write
      const committedEngine = exists ? JSON.parse(readFileSync(expectedPath, 'utf8')).engine ?? {} : null;
      const versionDiffers =
        !committedEngine ||
        committedEngine.cycle !== current.cycle ||
        committedEngine.e1 !== current.e1;
      const allowed = force || !exists || versionDiffers;
      if (!allowed) {
        skippedWrite.push(gcase.caseId);
        continue;
      }
      writeFileSync(expectedPath, actualText);
      wrote.push({ caseId: gcase.caseId, solveMs });
      console.log(`  ${gcase.caseId}: wrote (${solveMs} ms)`);
    }
  }

  if (deferred.length) {
    console.log(`\nDeferred cases (not yet solvable here): ${deferred.join(', ')}`);
  }

  if (mode === 'check') {
    if (mismatches.length === 0) {
      console.log(`\nAll ${caseFiles.length - deferred.length} goldens match. ✓`);
      return 0;
    }
    console.error(`\n${mismatches.length} golden mismatch(es):`);
    for (const m of mismatches) {
      console.error(`\n  ${m.caseId}: ${m.reason}`);
      if (m.diffPath !== undefined) {
        console.error(`    first diff at: ${m.diffPath}`);
        console.error(`    committed: ${m.committedValue}`);
        console.error(`    actual:    ${m.actualValue}`);
      }
    }
    return 1;
  }

  // --write summary
  if (skippedWrite.length) {
    console.error(
      '\nRefused to overwrite (design §1.3): goldens are pinned to ' +
        `${current.cycle}/${current.e1} and the engine constants still match. ` +
        'If you intentionally changed numerics, bump the engine version const in the ' +
        'same commit, then rerun with --write. To overwrite anyway (NOT for numeric ' +
        'changes): --force.',
    );
    console.error(`  skipped: ${skippedWrite.join(', ')}`);
    // A refusal is not an error exit — the other files may have been written
    // legitimately; the message tells the user what to do. But if NOTHING was
    // written and everything was skipped, signal that so scripts notice.
    return wrote.length === 0 ? 1 : 0;
  }
  console.log(`\nWrote ${wrote.length} golden(s).`);
  return 0;
}

let code = 1;
try {
  code = await main();
} catch (err) {
  console.error('\ngenerate-goldens failed:', err && err.stack ? err.stack : err);
  code = 1;
} finally {
  await closeEngine();
}
process.exit(code);
