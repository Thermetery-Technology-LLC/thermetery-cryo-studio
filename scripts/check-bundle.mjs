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
 *   - lazy WebGPU:     three-webgpu-*.js   (renderer-flag dynamic import)
 *   - shared r3f:      r3f-*.js
 *
 * WorkshopView is lazy-imported by ViewHost, so a WorkshopView-*.js chunk is
 * expected; when absent this script prints the size table and WARNS (does
 * not fail) so a tree mid-refactor can still build.
 *
 * WEBGPU SPLIT REGRESSION GATE: the eager shared three chunk must NOT
 * contain the three/webgpu build. renderer.ts pulls `three/webgpu` via a
 * dynamic import behind the workshopRenderer flag (default 'webgl'), and
 * vite.config.ts's manualChunks routes it to its own `three-webgpu` chunk —
 * if a manualChunks regression folds it back into `three`, every
 * workshop/platelab user re-downloads the whole WebGPU backend + TSL node
 * system with the flag off. We detect it by scanning the three chunk for
 * WebGPU backend markers.
 */
import { readdir, readFile, stat } from 'node:fs/promises';
import { join } from 'node:path';

const ASSETS_DIR = join(process.cwd(), 'dist', 'assets');
const WORKSHOP_BUDGET_BYTES = 350 * 1024; // 350 kB per PLAN-v2 §2.7

const THREE_WEBGPU_RE = /^three-webgpu-/i;
const SHARED_THREE_RE = /^three-/i;
const SHARED_R3F_RE = /^r3f-/i;
const WORKSHOP_RE = /^WorkshopView-/;

/** Strings that only appear in the three/webgpu build, never in core three. */
const WEBGPU_MARKERS = ['WGSLNodeBuilder', 'WebGPUBackend'];

function fmtKB(bytes) {
  return `${(bytes / 1024).toFixed(2)} kB`;
}

function classify(name) {
  if (WORKSHOP_RE.test(name)) return 'workshop';
  if (THREE_WEBGPU_RE.test(name)) return 'three-webgpu (lazy)';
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

  // --- WebGPU split gate: the eager three chunk must stay WebGPU-free. -----
  const threeChunks = rows.filter((r) => r.group === 'three (shared)');
  for (const r of threeChunks) {
    const code = await readFile(join(ASSETS_DIR, r.name), 'utf8');
    const hit = WEBGPU_MARKERS.find((m) => code.includes(m));
    if (hit) {
      console.error(
        `check-bundle: FAIL — shared three chunk ${r.name} contains '${hit}' ` +
          '(the three/webgpu build leaked into the eager chunk; it must stay in ' +
          "its own lazily-imported 'three-webgpu' chunk — see vite.config.ts " +
          'manualChunks).',
      );
      process.exitCode = 1;
      return;
    }
  }
  if (threeChunks.length > 0) {
    console.log('check-bundle: OK — shared three chunk is WebGPU-free (lazy split holds).');
  }

  const workshopChunks = rows.filter((r) => r.group === 'workshop');
  if (workshopChunks.length === 0) {
    console.warn(
      'check-bundle: WARN — no WorkshopView-*.js chunk found (is the ViewHost ' +
        'lazy import missing?). Skipping the workshop budget assertion.',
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
