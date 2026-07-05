#!/usr/bin/env node
/**
 * Bundle-size gate (PLAN-v2 §2.7 / §4 M5 "Perf/bundle pass + CI budget").
 *
 * Runs AFTER `npm run build`. Reads `dist/assets`, prints a size table for
 * every emitted JS chunk, and asserts the workshop chunk — the code split
 * off `src/ui/workshop/WorkshopView.tsx` — stays under the ~350 kB budget
 * from PLAN-v2 §2.7:
 *
 *   "Bundles: manualChunks: { three: ['three'], r3f: [...] } → PlateLab and
 *   Workshop share one three chunk. CI bundle budget: workshop chunk (excl.
 *   shared three) < ~350 kB."
 *
 * The shared `three` and `r3f` chunks (vite.config.ts manualChunks — three
 * itself, and @react-three/fiber + @react-three/drei + three-mesh-bvh) are
 * excluded from the workshop budget: they're amortized across every 3D view
 * (PlateLab today, Workshop once wired in) and tracked separately, same as
 * the existing CI "Bundle report" step excludes them from the general
 * per-chunk budget.
 *
 * Chunk identification is by filename, matching Rollup/Rolldown's default of
 * keeping the originating module's basename in code-split chunk names (see
 * the existing BuilderView-*.js / PlateLabView-*.js / ResultsView-*.js output)
 * and the exact names vite.config.ts assigns via manualChunks:
 *   - workshop chunk:  WorkshopView-*.js   (the lazy-loaded view module)
 *   - shared three:    three-*.js
 *   - shared r3f:      r3f-*.js
 *
 * WorkshopView is not wired into ViewHost yet in this tree (that's a
 * separate, shell-agent task per PLAN-v2 §2.1/M2) — no WorkshopView-*.js
 * chunk is emitted until it lands. When absent, this script prints the size
 * table and WARNS (does not fail): there is nothing to budget-check yet, and
 * failing the build for another module's not-yet-landed wiring would be
 * wrong. Once WorkshopView is lazy-imported, its chunk appears automatically
 * and the assertion becomes live.
 */
import { readdir, stat } from 'node:fs/promises';
import { join } from 'node:path';

const ASSETS_DIR = join(process.cwd(), 'dist', 'assets');
const WORKSHOP_BUDGET_BYTES = 350 * 1024; // 350 kB per PLAN-v2 §2.7

const SHARED_THREE_RE = /^three-/i;
const SHARED_R3F_RE = /^r3f-/i;
const WORKSHOP_RE = /^WorkshopView-/;

function fmtKB(bytes) {
  return `${(bytes / 1024).toFixed(2)} kB`;
}

function classify(name) {
  if (WORKSHOP_RE.test(name)) return 'workshop';
  if (SHARED_THREE_RE.test(name)) return 'three (shared)';
  if (SHARED_R3F_RE.test(name)) return 'r3f (shared)';
  return 'other';
}

async function main() {
  let entries;
  try {
    entries = await readdir(ASSETS_DIR);
  } catch (err) {
    console.error(`check-bundle: ${ASSETS_DIR} not found (did the build run?)`);
    console.error(String(err && err.message ? err.message : err));
    process.exitCode = 1;
    return;
  }

  const jsFiles = entries.filter((f) => f.endsWith('.js'));
  if (jsFiles.length === 0) {
    console.error(`check-bundle: no .js files found in ${ASSETS_DIR}`);
    process.exitCode = 1;
    return;
  }

  const rows = [];
  for (const name of jsFiles) {
    const full = join(ASSETS_DIR, name);
    const { size } = await stat(full);
    rows.push({ name, size, group: classify(name) });
  }
  rows.sort((a, b) => b.size - a.size);

  const nameWidth = Math.max(4, ...rows.map((r) => r.name.length));
  const groupWidth = Math.max(5, ...rows.map((r) => r.group.length));
  console.log('== Bundle size report (dist/assets/*.js) ==');
  console.log(
    `${'chunk'.padEnd(nameWidth)}  ${'size'.padStart(12)}  ${'group'.padEnd(groupWidth)}`,
  );
  for (const r of rows) {
    console.log(
      `${r.name.padEnd(nameWidth)}  ${fmtKB(r.size).padStart(12)}  ${r.group.padEnd(groupWidth)}`,
    );
  }
  const total = rows.reduce((sum, r) => sum + r.size, 0);
  console.log(`${'TOTAL'.padEnd(nameWidth)}  ${fmtKB(total).padStart(12)}`);
  console.log('');

  const workshopChunks = rows.filter((r) => r.group === 'workshop');
  if (workshopChunks.length === 0) {
    console.warn(
      'check-bundle: WARN — no WorkshopView-*.js chunk found (WorkshopView is not yet ' +
        'wired into ViewHost/lazy-loaded in this tree). Skipping the workshop budget ' +
        'assertion; nothing to check yet.',
    );
    return;
  }

  const workshopBytes = workshopChunks.reduce((sum, r) => sum + r.size, 0);
  console.log(
    `Workshop chunk(s) (excl. shared three/r3f): ${fmtKB(workshopBytes)} ` +
      `/ budget ${fmtKB(WORKSHOP_BUDGET_BYTES)}`,
  );
  for (const r of workshopChunks) console.log(`  - ${r.name}: ${fmtKB(r.size)}`);

  if (workshopBytes > WORKSHOP_BUDGET_BYTES) {
    console.error(
      `check-bundle: FAIL — workshop chunk is ${fmtKB(workshopBytes)}, budget is ` +
        `${fmtKB(WORKSHOP_BUDGET_BYTES)} (PLAN-v2 §2.7).`,
    );
    process.exitCode = 1;
    return;
  }

  console.log('check-bundle: OK — workshop chunk within budget.');
}

main().catch((err) => {
  console.error('check-bundle: unexpected error');
  console.error(err);
  process.exitCode = 1;
});
