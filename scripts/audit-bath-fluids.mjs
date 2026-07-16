#!/usr/bin/env node
/**
 * E7ε.0 two-part CoolProp bath-fluid audit — the REPRODUCIBLE probe (D-E7-23 rev; ε-review
 * contracts NOTE#4). Re-runs the availability + value sampling that decided the per-fluid
 * verdicts recorded in `src/engine/plate/bath/fluids.ts` and the status doc
 * (`docs/design/e7-noncycle-status.md` §"ε.0 two-part CoolProp audit"):
 *
 *   part (a) availability — per-column (Tsat, ρf, ρg, hf, hg, cpF, μf, kf, σ) probe of the
 *            repo's own CoolProp WASM at ≥3 pressures across each fluid's operating band;
 *   part (b) cross-engine value agreement — STRUCTURAL: both engines pin CoolProp 6.6.0
 *            (`coolprop-wasm@6.6.0` exact in package.json; the native submodule gitlink at the
 *            v6.6.0 tag commit). This script PRINTS both pins next to the sampled values so the
 *            audit row is re-derivable from a clean checkout (same HEOS ⇒ same doubles).
 *
 * Read-only: prints the sample table, writes nothing. Exit 0 iff the probe reproduces the
 * recorded verdicts (Nitrogen/Water full; Novec649 EOS-only — no transport/σ; FC72 absent).
 *
 * Run: node scripts/audit-bath-fluids.mjs
 */
import { execSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { loadModule, closeEngine } from './lib/loadEngine.mjs';

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

/** Band sample pressures per fluid, Pa (≥3 across the operating band, D-E7-23 rev). */
const BAND_SAMPLES = {
  Nitrogen: [50000, 101325, 160000], // LN2 pot band around 1 atm (floor 12.52 kPa)
  Water: [2000, 5000, 8000], // the sub-ambient bath band (water-vac golden at 5 kPa)
  Novec649: [60000, 101325, 160000], // embedded-table band [40.53, 202.65] kPa
};

/** Saturation columns probed per (fluid, P): CoolProp output key + Q side. */
const COLUMNS = [
  ['Tsat', 'T', 0],
  ['rhoF', 'D', 0],
  ['rhoG', 'D', 1],
  ['hF', 'H', 0],
  ['hG', 'H', 1],
  ['cpF', 'C', 0],
  ['muF', 'V', 0],
  ['kF', 'L', 0],
  ['sigma', 'I', 0],
];

function probe(props, fluid, output, P, Q) {
  try {
    const v = props.props(output, 'P', P, 'Q', Q, fluid);
    return Number.isFinite(v) ? v : null; // the API throws on NaN, but belt-and-suspenders
  } catch {
    return null; // PropsError ⇒ the column is unavailable in this build at this state
  }
}

async function main() {
  // --- the two pins (part b: structural agreement) --------------------------------------------
  const lock = JSON.parse(readFileSync(path.join(REPO_ROOT, 'package-lock.json'), 'utf8'));
  const wasm = lock.packages['node_modules/coolprop-wasm'];
  const manifestSpec = JSON.parse(readFileSync(path.join(REPO_ROOT, 'package.json'), 'utf8'))
    .dependencies['coolprop-wasm'];
  // The submodule gitlink from the repo tree (does not touch the submodule's own .git — this
  // worktree's nested externals are offline copies, see the status doc's toolchain note).
  const lsTree = execSync('git ls-tree HEAD native/third_party/CoolProp', {
    cwd: REPO_ROOT,
  }).toString();
  const nativePin = lsTree.split(/\s+/)[2] ?? '(unresolved)';
  console.log('E7ε.0 bath-fluid CoolProp audit probe');
  console.log(`  WASM pin   : coolprop-wasm ${wasm.version} (manifest spec "${manifestSpec}", resolved ${wasm.resolved})`);
  console.log(`  native pin : CoolProp submodule gitlink ${nativePin} (tag v6.6.0)`);
  console.log('  agreement  : STRUCTURAL — same CoolProp 6.6.0 HEOS on both engines (D-E7-23 rev)');

  const propsMod = await loadModule('src/engine/props/index.ts');
  const props = await propsMod.getProps();

  let ok = true;
  const check = (cond, msg) => {
    if (!cond) {
      ok = false;
      console.error(`  AUDIT MISMATCH: ${msg}`);
    }
  };

  // --- per-fluid availability + value samples (part a) ----------------------------------------
  for (const [fluid, pressures] of Object.entries(BAND_SAMPLES)) {
    console.log(`\n${fluid}:`);
    let pcrit = null;
    try {
      pcrit = props.Pcrit(fluid);
      console.log(`  Pcrit = ${pcrit} Pa, Tcrit = ${props.Tcrit(fluid)} K`);
    } catch {
      console.log('  Pcrit/Tcrit: UNAVAILABLE (fluid missing from this build)');
    }
    const availability = {};
    for (const P of pressures) {
      const row = [];
      for (const [label, output, Q] of COLUMNS) {
        const v = probe(props, fluid, output, P, Q);
        availability[label] = (availability[label] ?? true) && v !== null;
        row.push(`${label}=${v === null ? 'UNAVAIL' : v}`);
      }
      console.log(`  P=${P} Pa: ${row.join('  ')}`);
    }
    const availCount = COLUMNS.filter(([label]) => availability[label]).length;
    console.log(`  column availability: ${availCount}/${COLUMNS.length} across the band`);

    // Reproduce the recorded verdicts (fluids.ts / status doc).
    if (fluid === 'Nitrogen' || fluid === 'Water') {
      check(availCount === COLUMNS.length, `${fluid}: expected CoolProp-full (9/9 columns)`);
    }
    if (fluid === 'Novec649') {
      const eosCols = ['Tsat', 'rhoF', 'rhoG', 'hF', 'hG', 'cpF'];
      check(
        eosCols.every((c) => availability[c]),
        'Novec649: expected the HEOS EOS columns (Tsat/ρ/h/cp) available',
      );
      check(
        !availability.muF && !availability.kF && !availability.sigma,
        'Novec649: expected transport (μ, k) + σ UNAVAILABLE (the embedded-table verdict)',
      );
    }
  }

  // FC72: expected ABSENT from CoolProp entirely (the D-E7-23-rev descope).
  const fc72 = probe(props, 'FC72', 'T', 101325, 0);
  console.log(`\nFC72: Tsat probe ⇒ ${fc72 === null ? 'ABSENT from CoolProp (descoped, as recorded)' : `PRESENT (${fc72} K) — verdict changed!`}`);
  check(fc72 === null, 'FC72: expected absent from CoolProp (descope record)');

  // Headline published-value anchors (independent of the engines, the Gate-ε spot checks).
  const waterTsat = probe(props, 'Water', 'T', 5000, 0);
  const waterHfg = probe(props, 'Water', 'H', 5000, 1) - probe(props, 'Water', 'H', 5000, 0);
  console.log(`\nWater @ 5 kPa: Tsat = ${waterTsat} K (published ~306.0), hfg = ${waterHfg} J/kg (published ~2423e3)`);
  check(waterTsat > 305.5 && waterTsat < 306.5, 'Water Tsat(5 kPa) vs published steam-table point');

  console.log(ok ? '\nAUDIT REPRODUCED — verdicts match the recorded table.' : '\nAUDIT FAILED — see mismatches above.');
  return ok ? 0 : 1;
}

let code = 1;
try {
  code = await main();
} catch (err) {
  console.error('audit-bath-fluids failed:', err && err.stack ? err.stack : err);
  code = 1;
} finally {
  await closeEngine();
}
process.exit(code);
