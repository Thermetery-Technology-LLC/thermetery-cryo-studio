#!/usr/bin/env node
/**
 * M10.4 — per-module E1 port-parity golden exporter (design
 * docs/design/v3alpha-native-app.md §2.2/§2.3).
 *
 * Re-runs every module's fixture builder in `src/engine/validation/moduleGoldens.ts`
 * (loaded via Vite so the SAME canonicalizer + module code the vitest byte-gate
 * uses produces byte-identical text) and either byte-checks or (re)writes
 * `validation/golden/modules/<module>/<case>.json`.
 *
 * CLI (same contract as scripts/generate-goldens.mjs, design §1.3):
 *   --check   (default) re-solve, canonicalize, byte-compare against the
 *             committed fixture files. Exit 0 clean; exit 1 with a per-case
 *             diff summary (first differing JSON path + both values).
 *   --write   refuses to overwrite a fixture whose engine block already
 *             matches the current E1_ENGINE_VERSION (numeric drift without a
 *             version bump is a bug, not a golden to update) UNLESS the
 *             fixture is missing or --force is given.
 *   --force   writes regardless (fixture bootstrap / formatting migration).
 *
 * Determinism: running --write twice produces byte-identical files (every
 * builder is pure — no Date.now/Math.random; LCG/Halton with fixed seeds only,
 * grep-guarded by moduleGoldens.test.ts).
 */
import { readFileSync, writeFileSync, existsSync, mkdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { loadModule, closeEngine } from './lib/loadEngine.mjs';

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const MODULES_DIR = path.join(REPO_ROOT, 'validation', 'golden', 'modules');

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

  const propsMod = await loadModule('src/engine/props/index.ts');
  if (typeof propsMod.getProps !== 'function') {
    throw new Error('export-e1-goldens: src/engine/props did not export getProps');
  }
  const props = await propsMod.getProps();

  const mg = await loadModule('src/engine/validation/moduleGoldens.ts');
  const goldens = await loadModule('src/engine/validation/goldens.ts');

  const currentEngine = mg.engineBlock();

  // Assemble every case, grouped by module, exactly as moduleGoldens.test.ts
  // does — the two must never define different fixture sets.
  /** @type {Record<string, Array<{caseId: string, inputs: unknown, expected: unknown, marginWaiver?: string}>>} */
  const byModule = {};
  for (const [name, builder] of Object.entries(mg.SYNC_MODULE_BUILDERS)) {
    byModule[name] = builder();
  }
  byModule.couple = [
    ...mg.buildCoupleCasesSynthetic(),
    await mg.buildCoupleCaseR134a(props),
  ];

  const mismatches = [];
  const wrote = [];
  const skippedWrite = [];
  let totalCases = 0;
  let totalBytes = 0;

  for (const moduleName of mg.MODULE_NAMES) {
    const cases = byModule[moduleName] ?? [];
    const moduleDir = path.join(MODULES_DIR, moduleName);
    if (mode === 'write' && !existsSync(moduleDir)) mkdirSync(moduleDir, { recursive: true });

    for (const c of cases) {
      totalCases++;
      const file = {
        schema: mg.MODULE_SCHEMA,
        module: moduleName,
        caseId: c.caseId,
        engine: currentEngine,
        platform: process.platform,
        inputs: c.inputs,
        expected: c.expected,
        ...(c.marginWaiver ? { marginWaiver: c.marginWaiver } : {}),
      };
      const actualText = goldens.canonicalStringify(file, 0);
      totalBytes += Buffer.byteLength(actualText, 'utf8');
      const filePath = path.join(moduleDir, `${c.caseId}.json`);
      const exists = existsSync(filePath);

      if (mode === 'check') {
        if (!exists) {
          mismatches.push({ moduleName, caseId: c.caseId, reason: 'fixture file missing' });
          continue;
        }
        const committed = readFileSync(filePath, 'utf8');
        if (committed !== actualText) {
          const committedEngine = JSON.parse(committed).engine ?? {};
          const bumped = committedEngine.e1 !== currentEngine.e1;
          const diff = firstDiff(committed, actualText);
          mismatches.push({
            moduleName,
            caseId: c.caseId,
            reason: bumped
              ? "Engine version bumped without regenerating module goldens — run 'npm run goldens:modules:gen' and commit the reviewed fixture diff."
              : `Numeric drift at ${moduleName}/${c.caseId} without an engine-version bump — either revert ` +
                'the change or bump E1_ENGINE_VERSION and regenerate (docs/validation.md §Regeneration).',
            diffPath: diff.path,
            committedValue: shorten(diff.a),
            actualValue: shorten(diff.b),
          });
        }
      } else {
        const committedEngine = exists ? (JSON.parse(readFileSync(filePath, 'utf8')).engine ?? {}) : null;
        const versionDiffers = !committedEngine || committedEngine.e1 !== currentEngine.e1;
        const allowed = force || !exists || versionDiffers;
        if (!allowed) {
          skippedWrite.push(`${moduleName}/${c.caseId}`);
          continue;
        }
        writeFileSync(filePath, actualText);
        wrote.push(`${moduleName}/${c.caseId}`);
      }
    }
    console.log(`  ${moduleName}: ${cases.length} case(s)`);
  }

  console.log(`\nTotal: ${totalCases} case(s), ${(totalBytes / 1024).toFixed(1)} KiB canonicalized.`);

  if (mode === 'check') {
    if (mismatches.length === 0) {
      console.log(`\nAll ${totalCases} module goldens match. ✓`);
      return 0;
    }
    console.error(`\n${mismatches.length} module golden mismatch(es):`);
    for (const m of mismatches) {
      console.error(`\n  ${m.moduleName}/${m.caseId}: ${m.reason}`);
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
      '\nRefused to overwrite (design §1.3 contract, mirrored from generate-goldens.mjs): fixtures are ' +
        `pinned to ${currentEngine.e1} and the engine constant still matches. If you intentionally changed ` +
        'numerics, bump E1_ENGINE_VERSION in the same commit, then rerun with --write. To overwrite anyway ' +
        '(NOT for numeric changes): --force.',
    );
    console.error(`  skipped: ${skippedWrite.length} file(s)`);
    return wrote.length === 0 && skippedWrite.length > 0 ? 0 : 0;
  }
  console.log(`\nWrote ${wrote.length} module golden(s).`);
  return 0;
}

let code = 1;
try {
  const t0 = Date.now();
  code = await main();
  console.error(`\n(wall time: ${((Date.now() - t0) / 1000).toFixed(1)} s)`);
} catch (err) {
  console.error('\nexport-e1-goldens failed:', err && err.stack ? err.stack : err);
  code = 1;
} finally {
  await closeEngine();
}
process.exit(code);
