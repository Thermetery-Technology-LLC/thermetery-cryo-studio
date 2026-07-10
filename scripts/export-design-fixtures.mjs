#!/usr/bin/env node
/**
 * N1.1 — design-file fixture exporter (Gate C3 seed).
 *
 * Emits a small set of Cryo Studio design JSON files under validation/designs/ for the native
 * design-file model's round-trip ctests (native/tests/design_roundtrip_test.cpp). The two
 * demo-derived fixtures go through the REAL web store's serializeDesign() (loaded via
 * scripts/lib/loadEngine.mjs so the byte layout matches what the app writes), guaranteeing the
 * native reader is tested against genuine app output — not a hand-rolled approximation.
 *
 * Fixtures:
 *   demo1-r290-chiller.json        demos[0] (single-stage R290) via serializeDesign() — carries
 *                                  a finite mediumFlowCapacity.
 *   demo2-cascade.json             demos[1] (cascade) via serializeDesign().
 *   minimal-v1.json                hand-written v1-era file (no version field beyond 1, no
 *                                  workshop/plate.channels) — legacy-acceptance fixture.
 *   segmented-suction-v4.json      v4 file whose suction edge carries the 8-segment line
 *                                  borrowed from validation/golden/cases/cycle-single-r134a-seg8-suction.json
 *                                  and a fixed-T condenser (mediumFlowCapacity = Infinity) to
 *                                  exercise the "Infinity" string rule.
 *
 * CLI:
 *   (default)  write the fixtures, then re-parse each to confirm it is valid JSON.
 *   --check    re-generate in memory and byte-compare against the committed files; exit 1 on
 *              any drift (so CI/regen discipline mirrors the golden exporters).
 */
import { readFileSync, writeFileSync, existsSync, mkdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { loadModule, closeEngine } from './lib/loadEngine.mjs';

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const DESIGNS_DIR = path.join(REPO_ROOT, 'validation', 'designs');

/** Deep-clone via structuredClone so a demo can be loaded without aliasing the source arrays. */
function clone(x) {
  return structuredClone(x);
}

/**
 * Drive the real app store: reset workshop, load the demo graph via setGraph(), then call
 * serializeDesign(). Returns the exact string the app would persist.
 */
function serializeDemo(appStore, demo) {
  const store = appStore.useAppStore.getState();
  store.setGraph(clone(demo.nodes), clone(demo.edges));
  return store.serializeDesign();
}

/** Hand-written legacy v1 fixture (no workshop/channels; single R290 loop, TXV). */
function minimalV1() {
  return (
    JSON.stringify(
      {
        version: 1,
        app: 'cryobench',
        nodes: [
          {
            id: 'v1-comp',
            type: 'compressor',
            position: { x: 100, y: 100 },
            data: {
              kind: 'compressor',
              refrigerant: 'R290',
              displacement: 12e-6,
              speed: 48.33,
              etaVolumetric: 0.88,
              etaVolSlope: 0.02,
              etaIsentropic: 0.65,
              heatLossFraction: 0.1,
            },
          },
          {
            id: 'v1-cond',
            type: 'condenser',
            position: { x: 300, y: 100 },
            data: {
              kind: 'condenser',
              UA: 120,
              mediumInletT: 298.15,
              mediumFlowCapacity: 500,
              subcooling: 3,
              medium: 'air',
              airflow: 0,
            },
          },
          {
            id: 'v1-txv',
            type: 'txv',
            position: { x: 300, y: 300 },
            data: { kind: 'txv', superheat: 7 },
          },
          {
            id: 'v1-plate',
            type: 'coldplate',
            position: { x: 100, y: 300 },
            data: { kind: 'coldplate', Q: 400, linkedToPlateLab: true, evapDP: 0 },
          },
        ],
        edges: [
          { id: 'v1-e1', source: 'v1-comp', sourceHandle: 'out', target: 'v1-cond', targetHandle: 'in' },
          { id: 'v1-e2', source: 'v1-cond', sourceHandle: 'out', target: 'v1-txv', targetHandle: 'in' },
          { id: 'v1-e3', source: 'v1-txv', sourceHandle: 'out', target: 'v1-plate', targetHandle: 'in' },
          { id: 'v1-e4', source: 'v1-plate', sourceHandle: 'out', target: 'v1-comp', targetHandle: 'in' },
        ],
      },
      null,
      2,
    ) + '\n'
  );
}

/**
 * v4 fixture with a segmented suction line (borrowed 8-segment spec) on the plate->comp edge
 * and a fixed-T condenser (mediumFlowCapacity = Infinity). Written directly with the same
 * 2-space indent and "Infinity"-string encoding serializeDesign() uses, so it exercises the
 * native reader's Infinity-revival + segments paths.
 */
function segmentedSuctionV4() {
  const seg8Case = JSON.parse(
    readFileSync(
      path.join(REPO_ROOT, 'validation', 'golden', 'cases', 'cycle-single-r134a-seg8-suction.json'),
      'utf8',
    ),
  );
  const suction = seg8Case.input.loops[0].lines.suction; // { length, innerDiameter, bendCount, segments[8] }

  const doc = {
    version: 5, // the current writer version (E4/P1)
    app: 'cryo-studio',
    nodes: [
      {
        id: 'seg-comp',
        type: 'compressor',
        position: { x: 420, y: 40 },
        data: {
          kind: 'compressor',
          refrigerant: 'R134a',
          displacement: 30e-6,
          speed: 50,
          etaVolumetric: 0.92,
          etaVolSlope: 0.02,
          etaIsentropic: 0.7,
          heatLossFraction: 0.1,
        },
      },
      {
        id: 'seg-cond',
        type: 'condenser',
        position: { x: 760, y: 240 },
        data: {
          kind: 'condenser',
          UA: 250,
          mediumInletT: 305,
          mediumFlowCapacity: Number.POSITIVE_INFINITY, // -> "Infinity" on serialize
          subcooling: 3,
          medium: 'air',
          airflow: 0,
        },
      },
      {
        id: 'seg-txv',
        type: 'txv',
        position: { x: 420, y: 440 },
        data: { kind: 'txv', superheat: 6 },
      },
      {
        id: 'seg-plate',
        type: 'coldplate',
        position: { x: 80, y: 240 },
        data: { kind: 'coldplate', Q: 800, linkedToPlateLab: false, evapDP: 0 },
      },
    ],
    edges: [
      { id: 'seg-e-comp-cond', source: 'seg-comp', sourceHandle: 'out', target: 'seg-cond', targetHandle: 'in' },
      { id: 'seg-e-cond-txv', source: 'seg-cond', sourceHandle: 'out', target: 'seg-txv', targetHandle: 'in' },
      { id: 'seg-e-txv-plate', source: 'seg-txv', sourceHandle: 'out', target: 'seg-plate', targetHandle: 'in' },
      {
        // suction leg (evap outlet -> compressor): carries the 8-segment line spec
        id: 'seg-e-plate-comp',
        source: 'seg-plate',
        sourceHandle: 'out',
        target: 'seg-comp',
        targetHandle: 'in',
        data: { line: suction },
      },
    ],
    ambient: { T: 298.15, relHumidity: 0.45 },
    workshop: { transforms: {}, routes: {} },
    plate: {
      material: { name: 'Copper', k: 390 },
      hCoolant: 6000,
      TcoolantMode: 'fromCycle',
      TcoolantManual: 253.15,
      wettedMode: 'internalChannels',
      floodLevel: 0.5, // v5 (E4/P1) — writer key order: after wettedMode
      voxelSize: 1e-3,
      load: { sources: [{ x: 0.015, y: 0.015, w: 0.03, d: 0.03, power: 400, label: 'die' }] },
      meshName: null,
      meshImport: { loadFace: '-z', center: false, hiddenBodies: [] }, // v5 — after meshName
      channels: {
        enabled: false,
        source: 'fromCycle',
        refrigerantManual: null,
        mdotManual: 0.005,
        inletPressureManual: 2e5,
        inletQualityManual: 0.2,
        inlet: null,
        outlet: null,
        correlation: 'gungorWinterton',
      },
    },
  };
  return (
    JSON.stringify(
      doc,
      (k, v) => (k === 'mediumFlowCapacity' && v === Number.POSITIVE_INFINITY ? 'Infinity' : v),
      2,
    ) + '\n'
  );
}

async function buildAll() {
  const appStore = await loadModule('src/store/appStore.ts');
  if (typeof appStore.useAppStore?.getState !== 'function') {
    throw new Error('export-design-fixtures: src/store/appStore did not export useAppStore');
  }
  const demosMod = await loadModule('src/store/demos.ts');
  const demos = demosMod.demos;
  if (!Array.isArray(demos) || demos.length < 2) {
    throw new Error('export-design-fixtures: expected >= 2 demo designs from src/store/demos');
  }

  return {
    'demo1-r290-chiller.json': serializeDemo(appStore, demos[0]) + '\n',
    'demo2-cascade.json': serializeDemo(appStore, demos[1]) + '\n',
    'minimal-v1.json': minimalV1(),
    'segmented-suction-v4.json': segmentedSuctionV4(),
  };
}

async function main() {
  const check = process.argv.includes('--check');
  const files = await buildAll();

  if (!check && !existsSync(DESIGNS_DIR)) mkdirSync(DESIGNS_DIR, { recursive: true });

  let drift = 0;
  for (const [name, text] of Object.entries(files)) {
    const filePath = path.join(DESIGNS_DIR, name);
    if (check) {
      if (!existsSync(filePath)) {
        console.error(`  MISSING: ${name}`);
        drift++;
        continue;
      }
      const committed = readFileSync(filePath, 'utf8');
      if (committed !== text) {
        console.error(`  DRIFT:   ${name}`);
        drift++;
      } else {
        console.log(`  ok:      ${name}`);
      }
    } else {
      // Validate it parses (revive the Infinity string as the app's loader would).
      JSON.parse(text, (k, v) => (k === 'mediumFlowCapacity' && v === 'Infinity' ? Number.POSITIVE_INFINITY : v));
      writeFileSync(filePath, text);
      console.log(`  wrote:   ${name} (${Buffer.byteLength(text, 'utf8')} B)`);
    }
  }

  if (check && drift > 0) {
    console.error(`\n${drift} design fixture(s) drifted — re-run 'node scripts/export-design-fixtures.mjs' and commit.`);
    return 1;
  }
  console.log(`\n${Object.keys(files).length} design fixture(s) ${check ? 'checked' : 'written'}.`);
  return 0;
}

let code = 1;
try {
  code = await main();
} catch (err) {
  console.error('\nexport-design-fixtures failed:', err && err.stack ? err.stack : err);
  code = 1;
} finally {
  await closeEngine();
}
process.exit(code);
