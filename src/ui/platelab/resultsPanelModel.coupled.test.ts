/**
 * Coupled solve-for-power PRESENTATION (v0.5, D-V5-5/D-V5-6). The `solveForResult` fed to the
 * presenter comes from a REAL runCoupledPlateSim run over REAL CoolProp — hand-assembled
 * presentation state is BANNED (the 0.4.2 lesson: a fabricated result/provenance combination can
 * validate a state the engine never produces). The compact cascade CHF rig is transcribed from
 * scratchpad/rig-cascade-pot-ihs.cryostudio.json (the same rig Lane A's coupled.test.ts uses); the
 * mesh is the committed validation/meshes/cpu-evap.stl at a coarsened voxel so the whole coupled
 * solve stays inside a unit-test budget. This exercises the presenter's loop rows + 'loop capacity'
 * binding + advisory against the loop block a coupled run actually emits.
 */
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { beforeAll, describe, expect, it } from 'vitest';
import { getProps } from '../../engine/props';
import type { PropsAPI } from '../../engine/props/api';
import type { PlateSimInput, PlateSimResult, SystemSpec } from '../../engine/types';
import { parseSTL, scaleMesh } from '../../engine/plate';
import { deriveImportedMesh } from '../../store/plateMeshState';
import { compileGraph } from '../../domain/graph/compile';
import type { PartEdge, PartNode } from '../../store/graphTypes';
import { runCoupledPlateSim } from '../../engine/coupled';
import type { PlateResultPresentationProvenance } from '../../store/plateMeshState';
import { fmt, fmtP, fmtT } from '../units';
import {
  presentPlateResults,
  type PlateResultRow,
  type PlateSolveForPresentation,
} from './resultsPanelModel';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, '..', '..', '..');
const MESH_PATH = path.join(REPO_ROOT, 'validation', 'meshes', 'cpu-evap.stl');

// --- rig graph (transcribed from scratchpad/rig-cascade-pot-ihs.cryostudio.json) ----------------
const RIG_NODES = [
  { id: 'thm-comp-hi', type: 'compressor', position: { x: 140, y: 40 }, data: { kind: 'compressor', refrigerant: 'R404A', displacement: 1.571e-5, speed: 48.33, etaVolumetric: 0.958, etaVolSlope: 0.0225, etaIsentropic: 0.65, heatLossFraction: 0.1 } },
  { id: 'thm-cond', type: 'condenser', position: { x: 740, y: 40 }, data: { kind: 'condenser', UA: 300, mediumInletT: 303.15, mediumFlowCapacity: 1200, subcooling: 3, medium: 'air', airflow: 0 } },
  { id: 'thm-txv-hi', type: 'txv', position: { x: 740, y: 330 }, data: { kind: 'txv', superheat: 5 } },
  { id: 'thm-chx', type: 'cascadehx', position: { x: 430, y: 330 }, data: { kind: 'cascadehx', UA: 19 } },
  { id: 'thm-comp-lo', type: 'compressor', position: { x: 140, y: 620 }, data: { kind: 'compressor', refrigerant: 'R1150', displacement: 1.68e-5, speed: 48.33, etaVolumetric: 0.234, etaVolSlope: 0.01, etaIsentropic: 0.55, heatLossFraction: 0.1 } },
  { id: 'thm-txv-lo', type: 'txv', position: { x: 740, y: 620 }, data: { kind: 'txv', superheat: 6 } },
  { id: 'thm-plate', type: 'coldplate', position: { x: 430, y: 860 }, data: { kind: 'coldplate', Q: 300, linkedToPlateLab: false, evapDP: 0 } },
] as unknown as PartNode[];
const RIG_EDGES = [
  { id: 'c1', source: 'thm-comp-hi', sourceHandle: 'out', target: 'thm-cond', targetHandle: 'in' },
  { id: 'c2', source: 'thm-cond', sourceHandle: 'out', target: 'thm-txv-hi', targetHandle: 'in' },
  { id: 'c3', source: 'thm-txv-hi', sourceHandle: 'out', target: 'thm-chx', targetHandle: 'cold-in' },
  { id: 'c4', source: 'thm-chx', sourceHandle: 'cold-out', target: 'thm-comp-hi', targetHandle: 'in' },
  { id: 'c5', source: 'thm-comp-lo', sourceHandle: 'out', target: 'thm-chx', targetHandle: 'hot-in' },
  { id: 'c6', source: 'thm-chx', sourceHandle: 'hot-out', target: 'thm-txv-lo', targetHandle: 'in' },
  { id: 'c7', source: 'thm-txv-lo', sourceHandle: 'out', target: 'thm-plate', targetHandle: 'in' },
  { id: 'c8', source: 'thm-plate', sourceHandle: 'out', target: 'thm-comp-lo', targetHandle: 'in' },
] as unknown as PartEdge[];

// Plate load (GPU die + 6 HBM), transcribed from the rig plate section.
const RIG_SOURCES = [
  { x: 0.02, y: 0.0165, w: 0.026, d: 0.033, power: 340, label: 'GPU die', tim1R: 5.882352941176471, tim2R: 4 },
  { x: 0.01125, y: 0.0155, w: 0.00775, d: 0.011, power: 10, label: 'HBM1', tim1R: 17.647058823529413, tim2R: 4 },
  { x: 0.01125, y: 0.0275, w: 0.00775, d: 0.011, power: 10, label: 'HBM2', tim1R: 17.647058823529413, tim2R: 4 },
  { x: 0.01125, y: 0.0395, w: 0.00775, d: 0.011, power: 10, label: 'HBM3', tim1R: 17.647058823529413, tim2R: 4 },
  { x: 0.047, y: 0.0155, w: 0.00775, d: 0.011, power: 10, label: 'HBM4', tim1R: 17.647058823529413, tim2R: 4 },
  { x: 0.047, y: 0.0275, w: 0.00775, d: 0.011, power: 10, label: 'HBM5', tim1R: 17.647058823529413, tim2R: 4 },
  { x: 0.047, y: 0.0395, w: 0.00775, d: 0.011, power: 10, label: 'HBM6', tim1R: 17.647058823529413, tim2R: 4 },
];
const RIG_IHS = { x: 0.0055, y: 0.0105, w: 0.055, d: 0.045, thicknessMm: 2 };
const RIG_MESH_IMPORT = { loadFace: '-y' as const, center: false, hiddenBodies: [0] };

// The rig mesh at a COARSENED voxel (loop-binding is mesh-independent — the cascade cycle caps
// Q_total regardless of plate resolution). 3 mm keeps the whole coupled solve inside a unit-test
// budget (Lane A's coupled.test.ts uses the same voxel).
const VOXEL = 0.003;

// A loop-GENEROUS single-stage R134a loop condensing at 300 K sits far below 0.95·Pcrit — it never
// pins, so the loop is always feasible and the allowable is bound by the DIE/plate, not the loop
// (Lane A's coupled.test.ts loop-generous case). The loop block still rides the result.
const singleSpec: SystemSpec = {
  kind: 'single',
  loops: [
    {
      id: 'loop-ss',
      refrigerant: 'R134a',
      compressor: { displacement: 1.5e-5, speed: 50, etaVolumetric: 0.9, etaIsentropic: 0.7, heatLossFraction: 0.1 },
      condenser: { UA: 800, mediumInletT: 300, mediumFlowCapacity: 3000, subcooling: 3 },
      evaporator: { mode: 'imposedLoad', Q: 300 }, // overridden per candidate
      expansion: { kind: 'txv', superheat: 5 },
    },
  ],
};

let props: PropsAPI;
let mesh: PlateSimInput['mesh'];
let cascadeSpec: SystemSpec;
beforeAll(async () => {
  props = await getProps();
  const buf = readFileSync(MESH_PATH);
  // cpu-evap.stl is a binary CAD export in MILLIMETERS; production scales it to SI meters on import
  // (MeshPanel's 'mm (typical CAD export)' factor 0.001) BEFORE the loadFace/split transform.
  const raw = scaleMesh(parseSTL(buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength)), 0.001);
  const derived = deriveImportedMesh(raw, RIG_MESH_IMPORT);
  if (!derived.merged) throw new Error('rig mesh failed to import');
  mesh = derived.merged;
  const out = compileGraph(RIG_NODES, RIG_EDGES);
  if (!out.spec) throw new Error(`rig compile failed: ${out.errors?.join('; ')}`);
  cascadeSpec = out.spec;
}, 120_000);

function rigInput(
  solveForLabel: string | null,
  maxJunctionTemp: number,
  sources: typeof RIG_SOURCES = RIG_SOURCES,
  opts: { floodVaporH?: number; floodLevel?: number } = {},
): PlateSimInput {
  return {
    mesh,
    voxelSize: VOXEL,
    material: { name: 'copper', k: 390 },
    hCoolant: 6000,
    Tcoolant: 203.35,
    wettedMode: 'floodedPool',
    floodLevel: opts.floodLevel ?? 0.8,
    floodVaporH: opts.floodVaporH ?? 40,
    load: { sources: sources.map((s) => ({ ...s })) },
    ihsBlock: { ...RIG_IHS },
    flooded: { refrigerant: 'R1150', pressure: 300000 }, // seed — overridden per candidate
    // solveFor absent ⇒ the D-V6-3 coupled-forward run (the store gate drops the solveFor requirement).
    ...(solveForLabel === null ? {} : { solveFor: { label: solveForLabel, maxJunctionTemp } }),
  };
}

// A From-cycle presentation provenance — poolFromCycle is the presenter's forward-loop reader signal
// (write-only until v0.6). The store sets it for a floodedPool + fromCycle + resolved-pool run.
function fromCycleProvenance(input: PlateSimInput): PlateResultPresentationProvenance {
  return {
    loadSources: input.load.sources.map((s) => ({ ...s })),
    channelsCorrelation: null,
    channelCycleContext: null,
    bathFluid: null,
    poolFromCycle: true,
    jetRequested: false,
    jetOverride: null,
  };
}

/** Present a coupled result through the (provenance-independent) solve-for presenter. */
function solveForOf(r: PlateSimResult): PlateSolveForPresentation {
  const view = presentPlateResults(r, false, null);
  if (view.kind !== 'ready') throw new Error(`expected ready, got ${view.kind}`);
  if (!view.solveFor) throw new Error('expected a solve-for section on a coupled result');
  return view.solveFor;
}

function namedRow(rows: PlateResultRow[], label: string): PlateResultRow {
  const row = rows.find((candidate) => candidate.label === label);
  if (!row) throw new Error(`missing row ${label}`);
  return row;
}

describe('coupled solve-for-power presentation (D-V5-5)', () => {
  it('a loop-limited coupled result renders the loop rows, the "loop capacity" binding, and BOTH advisory sentences', () => {
    const r = runCoupledPlateSim({ input: rigInput('GPU die', 358.15), cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    // Real-run sanity: the reported cascade rig is loop-limited and carries the loop block.
    expect(sfr?.bindingConstraint).toBe('loop');
    expect(sfr?.loop).toBeDefined();

    const view = solveForOf(r);
    // The binding row uses the coupled label with a warning tone (the die is under its junction
    // limit — the loop capped the power).
    expect(namedRow(view.rows, 'Binding constraint')).toMatchObject({
      value: 'loop capacity',
      tone: 'warning',
    });
    // The loop rows format the REAL loop state through the same units helpers the presenter uses.
    expect(namedRow(view.rows, 'Pool pressure').value).toBe(fmtP(sfr!.loop!.poolPressure));
    expect(namedRow(view.rows, 'Pool temperature').value).toBe(fmtT(sfr!.loop!.poolTemp));
    expect(namedRow(view.rows, 'Cycle residual').value).toBe(sfr!.loop!.cycleResidual.toExponential(2));
    // Shape sanity: bar / °C / exponential.
    expect(namedRow(view.rows, 'Pool pressure').value).toMatch(/ bar$/);
    expect(namedRow(view.rows, 'Pool temperature').value).toMatch(/°C$/);
    expect(namedRow(view.rows, 'Cycle residual').value).toMatch(/e[+-]?\d/);
    // Advisory: the base sentence AND the loop-binds sentence.
    expect(view.advisory).toBe(
      'Allowable incorporates loop capacity — the cycle was re-solved at each candidate load.' +
        ' Loop capacity binds: the cycle has no sub-critical operating point above this load.',
    );
  }, 180_000);

  it('a plate-bound coupled result still renders the loop rows but only the BASE advisory (no loop-binds line)', () => {
    const r = runCoupledPlateSim({ input: rigInput('GPU die', 270), cycleSpec: singleSpec }, props);
    const sfr = r.solveForResult;
    // The cycle WAS re-solved at each candidate (loop block present), but the DIE/plate bound.
    expect(sfr?.loop).toBeDefined();
    expect(sfr?.bindingConstraint).not.toBe('loop');

    const view = solveForOf(r);
    expect(namedRow(view.rows, 'Binding constraint').value).not.toBe('loop capacity');
    // The loop rows ride every coupled result.
    expect(namedRow(view.rows, 'Pool pressure').value).toBe(fmtP(sfr!.loop!.poolPressure));
    expect(namedRow(view.rows, 'Pool temperature').value).toBe(fmtT(sfr!.loop!.poolTemp));
    expect(namedRow(view.rows, 'Cycle residual').value).toBe(sfr!.loop!.cycleResidual.toExponential(2));
    // Advisory: the base sentence only — the loop did not bind.
    expect(view.advisory).toBe(
      'Allowable incorporates loop capacity — the cycle was re-solved at each candidate load.',
    );
  }, 240_000);

  // MINOR-1 (v0.5 review): on the infeasible-at-zero edge the finish() forward-solve re-solves the
  // cycle at an INFEASIBLE load (the other sources alone exceed the loop capacity), so the loop block
  // carries a diverged Newton iterate (cycleConverged=false, residual ~1). The presenter must NOT
  // render that iterate's poolPressure/poolTemp as a real operating point (a ~12-bar pressure would
  // look sub-critical and contradict the advisory). REAL run (hand-assembled state is BANNED here):
  // designate a small HBM and crank the GPU die (now an "other") past the cascade capacity — the same
  // rig Lane A's coupled.test.ts uses for its infeasible-at-zero case.
  it('a non-converged (infeasible-at-zero) coupled result suppresses the pool rows and tones the residual as a warning', () => {
    const cranked = RIG_SOURCES.map((s) => (s.label === 'GPU die' ? { ...s, power: 6000 } : s));
    const r = runCoupledPlateSim(
      { input: rigInput('HBM1', 358.15, cranked), cycleSpec: cascadeSpec },
      props,
    );
    const sfr = r.solveForResult;
    // Real-run sanity: the loop block rides the result but the final re-solve did NOT converge.
    expect(sfr?.loop).toBeDefined();
    expect(sfr!.loop!.cycleConverged).toBe(false);

    const view = solveForOf(r);
    // The diverged pool iterate is suppressed — not shown as a real sub-critical operating point.
    expect(namedRow(view.rows, 'Pool pressure').value).toBe('—');
    expect(namedRow(view.rows, 'Pool temperature').value).toBe('—');
    // The residual row still shows the value (the honest non-converged tell) but is toned as a warning.
    const residual = namedRow(view.rows, 'Cycle residual');
    expect(residual.value).toBe(sfr!.loop!.cycleResidual.toExponential(2));
    expect(residual.tone).toBe('warning');
  }, 180_000);
});

// D-V6-2/D-V6-3/D-V6-5 presentation — the two-stage loop-capacity readouts, the coupled-forward
// loop section (keyed on poolFromCycle), the overload refusal, and the ok:true critical banner. All
// through REAL runCoupledPlateSim runs on the SHIPPING-DEFAULT rig shape (floodVaporH = 0, level 0.5);
// hand-assembled coupled/loop state remains BANNED (the 0.4.2 lesson).
describe('coupled two-stage / forward-honesty presentation (D-V6-2/D-V6-3/D-V6-5)', () => {
  const soleDie = (power: number) => [{ ...RIG_SOURCES[0], power }];

  it('a loop-limited solve-for renders the Loop capacity + Loop turndown floor rows (D-V6-2)', () => {
    const input = rigInput('GPU die', 358.15, RIG_SOURCES, { floodVaporH: 0, floodLevel: 0.5 });
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    // Real-run sanity: the loop block carries the stage-1 capacity ceiling + the turndown floor.
    expect(sfr?.loop?.capacity).toBeDefined();
    expect(sfr?.loop?.turndownFloor).toBeDefined();

    const view = solveForOf(r);
    const capacity = namedRow(view.rows, 'Loop capacity');
    expect(capacity.value).toBe(`${fmt(sfr!.loop!.capacity!, 0)} W`);
    // The tooltip states the capacity is a Q_total (imposed-load ceiling), NOT the allowable.
    expect(capacity.tooltip).toBe(
      'Stage-1 loop capacity ceiling: the maximum imposed load the attached cycle sustains sub-critically.',
    );
    const turndown = namedRow(view.rows, 'Loop turndown floor');
    expect(turndown.value).toBe(`${fmt(sfr!.loop!.turndownFloor!, 0)} W`);
    // The turndown floor is labeled a numeric solver limit, not a validated compressor minimum.
    expect(turndown.tooltip).toBe('Numeric solver limit, not a validated compressor minimum.');
  }, 240_000);

  it('a coupled-forward FEASIBLE run renders the load-labeled Pool state section, keyed on poolFromCycle (D-V6-3/5)', () => {
    // A sole 50 W die sits well within [turndown ≈ 2.25, ≈ 329 W]: a feasible forward run with the
    // honest floated pool. No solve-for (a forward run), so no solveForResult; forwardLoop attaches.
    const input = rigInput(null, 0, soleDie(50), { floodVaporH: 0, floodLevel: 0.5 });
    expect(input.solveFor).toBeUndefined();
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    expect(r.ok).toBe(true);
    expect(r.forwardLoop).toBeDefined();
    expect(r.forwardLoop!.cycleConverged).toBe(true);

    const view = presentPlateResults(r, false, fromCycleProvenance(input));
    if (view.kind !== 'ready') throw new Error(`expected ready, got ${view.kind}`);
    expect(view.forwardLoop).not.toBeNull();
    // The section header names the imposed load it describes (the two-"converged" coherence fix).
    expect(view.forwardLoop!.title).toBe(`Pool state (at ${fmt(r.totalPower, 0)} W)`);
    // The pool rows format the REAL floated operating point through the same units helpers.
    expect(namedRow(view.forwardLoop!.rows, 'Pool pressure').value).toBe(fmtP(r.forwardLoop!.poolPressure));
    expect(namedRow(view.forwardLoop!.rows, 'Pool temperature').value).toBe(fmtT(r.forwardLoop!.poolTemp));
    expect(namedRow(view.forwardLoop!.rows, 'Cycle residual').value).toBe(
      r.forwardLoop!.cycleResidual.toExponential(2),
    );
    // A forward run does ONE cycle solve (no stage-1 bisection) ⇒ capacity absent ⇒ no Loop capacity row.
    expect(r.forwardLoop!.capacity).toBeUndefined();
    expect(view.forwardLoop!.rows.find((row) => row.label === 'Loop capacity')).toBeUndefined();
    // The poolFromCycle READER gate: the same result WITHOUT the provenance flag shows no section.
    const notFromCycle = presentPlateResults(r, false, {
      ...fromCycleProvenance(input),
      poolFromCycle: false,
      jetRequested: false,
      jetOverride: null,
    });
    if (notFromCycle.kind !== 'ready') throw new Error('expected ready');
    expect(notFromCycle.forwardLoop).toBeNull();
    const nullProv = presentPlateResults(r, false, null);
    if (nullProv.kind !== 'ready') throw new Error('expected ready');
    expect(nullProv.forwardLoop).toBeNull();
  }, 180_000);

  it('a coupled-forward OVERLOAD refuses via the failed path with LOOP_CAPACITY_EXCEEDED (D-V6-3)', () => {
    // 8 kW on a sole die: the cascade cannot absorb it, so the run REFUSES (ok:false) rather than
    // showing a confident junction temperature — rendered through the existing failure path.
    const input = rigInput(null, 0, soleDie(8000), { floodVaporH: 0, floodLevel: 0.5 });
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    expect(r.ok).toBe(false);
    const view = presentPlateResults(r, false, fromCycleProvenance(input));
    expect(view.kind).toBe('failed');
    if (view.kind !== 'failed') throw new Error('expected failed');
    expect(view.error.length).toBeGreaterThan(0);
    // The critical refusal warning rides the failed view's warning list.
    expect(
      view.warnings.some((w) => w.code === 'LOOP_CAPACITY_EXCEEDED' && w.severity === 'critical'),
    ).toBe(true);
  }, 120_000);

  it('a SUCCESSFUL (ok:true) forward run carrying a critical warning renders the critical banner (D-V6-5)', () => {
    // At 10 W the cascade low side sits at deep vacuum (Pe ≈ 0.3 bar); the low compressor pressure
    // ratio escalates HIGH_PRESSURE_RATIO to CRITICAL, merged into the ok:true forward result. The
    // banner must surface it near the headline (it would otherwise be buried below every readout).
    const input = rigInput(null, 0, soleDie(10), { floodVaporH: 0, floodLevel: 0.5 });
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    expect(r.ok).toBe(true);
    const criticals = r.warnings.filter((w) => w.severity === 'critical');
    expect(criticals.length).toBeGreaterThan(0);

    const view = presentPlateResults(r, false, fromCycleProvenance(input));
    if (view.kind !== 'ready') throw new Error(`expected ready, got ${view.kind}`);
    expect(view.criticalBanner).not.toBeNull();
    // The banner lists exactly the result's critical warnings (the warnings list below is unchanged).
    expect(view.criticalBanner!.map((w) => w.message)).toEqual(criticals.map((w) => w.message));
    expect(view.criticalBanner!.every((w) => w.severity === 'critical')).toBe(true);
  }, 120_000);
});
