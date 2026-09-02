/**
 * Coupled solve-for-power (v0.5, D-V5-6). REAL CoolProp via getProps — the same backend the
 * goldens use — and the REAL run path (runCoupledPlateSim). No hand-assembled presentation state.
 *
 * The cascade CHF rig is the 1hp/1hp R404A/R1150 flooded pot from the D-V4-8 report
 * (scratchpad/rig-cascade-pot-ihs.cryostudio.json). Its graph nodes/edges + plate load/IHS are
 * transcribed inline here so the test is self-contained; the mesh is the committed
 * validation/meshes/cpu-evap.stl. The cascade SystemSpec comes from compileGraph — which IS
 * importable from an engine test (a pure domain function, used by the store tests) — so the test
 * exercises the same compile path production uses (D-V5-6 documents this choice).
 */
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { beforeAll, describe, expect, it } from 'vitest';
import { getProps } from '../props';
import type { PropsAPI } from '../props/api';
import type { FloodedJetSpec, PlateSimInput, PlateSimResult, SystemSpec } from '../types';
import { withImposedLoad } from './feasibility';
import { SOLVEFOR_CHF_RESOLUTION_REL, parseSTL, scaleMesh } from '../plate';
import { makeBoxMesh } from '../plate/sample';
import { deriveImportedMesh } from '../../store/plateMeshState';
import { compileGraph } from '../../domain/graph/compile';
import type { PartEdge, PartNode } from '../../store/graphTypes';
import { solveSystem } from '../cycle';
import { runCoupledPlateSim } from './index';
import {
  JET_FROM_CYCLE_NOT_APPLIED_EARLY_EXIT,
  JET_FROM_CYCLE_NOT_APPLIED_NO_CHECK,
} from './poolMapping';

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
// Q_total regardless of plate resolution; a coarser plate keeps junction/CHF non-binding and the
// per-candidate solve fast). 3 mm keeps the whole coupled solve (~15-20 plate solves + the same
// number of cycle solves) inside a unit-test budget.
const VOXEL = 0.003;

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

/** Build the rig plate input; `sources` override lets the infeasible-at-zero case crank a source.
 *  `opts` exposes the two axes that masked the zero-flux bug for three releases (D-V6-6): floodVaporH
 *  (default 0 = adiabatic vapor space, the SHIPPING default) and floodLevel; and lets a forward run
 *  drop solveFor entirely (the D-V6-3 coupled-forward path). */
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
    ...(solveForLabel === null ? {} : { solveFor: { label: solveForLabel, maxJunctionTemp } }),
  };
}

describe('coupled solve-for-power (D-V5-6)', () => {
  it('the cascade CHF rig is loop-limited: binding "loop", allowable < 620 W, cycle converged at the boundary', () => {
    const input = rigInput('GPU die', 358.15);
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.bindingConstraint).toBe('loop');
    expect(sfr!.allowablePower).toBeLessThan(620);
    expect(sfr!.allowablePower).toBeGreaterThan(0);
    expect(sfr!.loop).toBeDefined();
    expect(sfr!.loop!.cycleConverged).toBe(true);
    expect(sfr!.loop!.poolPressure).toBeGreaterThan(0);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LOOP_LIMITED')).toBe(true);
    expect(r.provenance?.coupledEngineVersion).toBe('coupled-0.9.0');
    // R1 remediation (web twin of the native pins): the loop-limited path is ONE plate solve —
    // the ceiling probe, whose accepted result the finish() replay cache returns verbatim — and
    // the replayed finish ran AT the returned power (totalPower == allowable + Σothers of 60 W).
    expect(sfr!.solves).toBe(1);
    expect(Math.abs(r.totalPower - (sfr!.allowablePower! + 60))).toBeLessThan(1e-6);
    // D-V6-2: the loop block now carries the capacity ceiling x (≈329.4 W = allowable + Σothers) and
    // the turndown floor (~2.25 W). capacity is a Q_total (imposed load), distinct from allowablePower.
    expect(r.solveForResult!.loop!.capacity).toBeGreaterThan(320);
    expect(r.solveForResult!.loop!.capacity).toBeLessThan(340);
    expect(r.solveForResult!.loop!.turndownFloor).toBeGreaterThan(1);
    expect(r.solveForResult!.loop!.turndownFloor).toBeLessThan(6);

    // The next power up is cycle-INFEASIBLE (the authoritative loop boundary): at allowable + Σothers
    // + a step the cascade has no sub-critical operating point — Pc pins to 0.95·Pcrit(R1150) OR the
    // cascade HX ΔT inverts. Both are the coupled feasibility oracle's infeasibility (cycleFeasible).
    const sumOthers = RIG_SOURCES.filter((s) => s.label !== 'GPU die').reduce((a, s) => a + s.power, 0);
    const spec2: SystemSpec = {
      ...cascadeSpec,
      loops: cascadeSpec.loops.map((lp, i) =>
        i === 0 ? { ...lp, evaporator: { mode: 'imposedLoad' as const, Q: sfr!.allowablePower! + sumOthers + 5, flooded: true } } : lp,
      ),
    };
    const cycUp = solveSystem(spec2, props);
    const pinnedUp = cycUp.loops.some((lp) => lp.Pc >= 0.95 * props.Pcrit(lp.refrigerant) * (1 - 1e-4));
    const cycFeasibleUp =
      cycUp.ok && !cycUp.warnings.some((w) => w.code === 'CASCADE_DT_INVERTED') && !pinnedUp;
    expect(cycFeasibleUp).toBe(false);
  }, 180_000);

  it('infeasible-at-zero: the other sources alone exceed the loop capacity → 0 W, "loop", SOLVEFOR_LIMIT_UNREACHABLE', () => {
    // Designate a small HBM but crank the GPU die (now an "other") past the cascade capacity.
    const cranked = RIG_SOURCES.map((s) => (s.label === 'GPU die' ? { ...s, power: 6000 } : s));
    const input = rigInput('HBM1', 358.15, cranked);
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.bindingConstraint).toBe('loop');
    expect(sfr!.allowablePower).toBe(0);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LIMIT_UNREACHABLE')).toBe(true);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LOOP_LIMITED')).toBe(true);
    // R1 remediation: this finish(0) has NO probe behind it (xDes <= 0 — stage 2 never ran), so
    // the replay cache must MISS and the verification forward must still run: exactly one solve.
    expect(sfr!.solves).toBe(1);
  }, 120_000);

  it('R1: LIMIT_UNREACHABLE at the floor is CERTIFIED by an actual floor probe under the demoted order (coupled-0.8.1)', () => {
    // The native (c2) rig, mirrored: the die at 200 W + 5 HBMs pin Q_total >= 250 W (the pool
    // cannot ride the turndown into deep vacuum), so a 150 K junction limit is genuinely
    // unreachable at every load. New order: cCeil (junction-infeasible) -> the INTERIOR
    // authored-power probe p0 = 10 W (infeasible -> tightens hi) -> the floor probe at
    // loDes = 0 (infeasible -> the certificate) -> a REPLAYED finish. Exactly three plate
    // solves; the certificate's own junction EXCEEDS the limit; the returned artifact ran AT
    // the landing (0 W designated + 250 W others).
    const reduced = RIG_SOURCES.map((s) => (s.label === 'GPU die' ? { ...s, power: 200 } : s));
    const input = rigInput('HBM1', 150.0, reduced);
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.converged).toBe(true);
    expect(sfr!.bindingConstraint).toBe('junction');
    expect(sfr!.allowablePower).toBe(0);
    expect(sfr!.achievedJunctionTemp).toBeGreaterThan(150);
    expect(sfr!.solves).toBe(3);
    expect(Math.abs(r.totalPower - 250)).toBeLessThan(1e-6);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LIMIT_UNREACHABLE')).toBe(true);
  }, 180_000);

  it('a loop-generous single-stage lands junction-bound at or below the requested limit', () => {
    // A single-stage R134a loop condensing at 300 K sits far below 0.95·Pcrit (~3.8 MPa) — it never
    // pins ⇒ the loop is always feasible, so the allowable is bound by the DIE/plate, not the loop.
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
    const limit = 245;
    const input = rigInput('GPU die', limit);
    const r = runCoupledPlateSim({ input, cycleSpec: singleSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.bindingConstraint).toBe('junction');
    expect(sfr!.allowablePower).toBeGreaterThan(0);
    // v0.7.2 remediation A: finish must reproduce the accepted feasible probe, so its published
    // junction can never cross back above the limit because of a different warm-start field.
    expect(sfr!.achievedJunctionTemp).toBeLessThanOrEqual(limit + 1e-9);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LOOP_LIMITED')).toBe(false);
    // The loop readout is still present (the cycle WAS re-solved at each candidate), and the cold loop
    // is sub-critical (converged).
    expect(sfr!.loop?.cycleConverged).toBe(true);
  }, 240_000);

  it('is deterministic: a double solve is byte-identical', () => {
    const input = rigInput('GPU die', 358.15);
    const a = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const b = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    expect(JSON.stringify(a.solveForResult)).toBe(JSON.stringify(b.solveForResult));
    expect(JSON.stringify(a.warnings)).toBe(JSON.stringify(b.warnings));
    expect(JSON.stringify(a.energyBalance)).toBe(JSON.stringify(b.energyBalance));
  }, 300_000);

  it('CHF-bound bracket FIRES the CHF-resolution exit: binding "chf", solves == 13, landing inside the band (coupled-0.9.0)', () => {
    // The web twin of the native geometric-tightening rig (coupled_test (n)): a generous R290
    // chiller whose FLOODED box plate (1 cm² die, submerged to 80 %) hits the pool CHF bound far
    // below the loop's multi-kW ceiling, so the stage-2 ceiling probe is CHF-OVER, the C3
    // tightening doubles up from the feasible authored 20 W, and the midpoint tail terminates on
    // the CHF-MARGIN RESOLUTION EXIT (chfResolved). Before this rig existed the web chfResolved
    // had ZERO firing coverage — no committed web rig landed a multi-probe CHF bracket, so a
    // web-side guard drift would have passed every gate (the disease-class this rig closes).
    // solves == 13 is the native twin's realized count (18 under the pure width() grind) — the
    // two engines run the identical doubling + midpoint sequence and exit at the identical probe.
    const r290Spec: SystemSpec = {
      kind: 'single',
      loops: [
        {
          id: 'loop-r290',
          refrigerant: 'R290',
          compressor: { displacement: 1.6e-5, speed: 48.33, etaVolumetric: 0.85, etaVolSlope: 0.02, etaIsentropic: 0.65, heatLossFraction: 0.1 },
          condenser: { UA: 250, mediumInletT: 298.15, mediumFlowCapacity: 800, subcooling: 3 },
          evaporator: { mode: 'imposedLoad', Q: 300 }, // overridden per candidate
          expansion: { kind: 'txv', superheat: 6 },
        },
      ],
    };
    const input: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'floodedPool',
      floodLevel: 0.8,
      floodVaporH: 40,
      flooded: { refrigerant: 'R290', pressure: 100000 }, // seed — overridden per candidate
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 20, label: 'die', contactResistance: 20 }] },
      solveFor: { label: 'die', maxJunctionTemp: 358.15 },
    };
    const r = runCoupledPlateSim({ input, cycleSpec: r290Spec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.converged).toBe(true);
    expect(sfr!.bindingConstraint).toBe('chf');
    expect(sfr!.allowablePower).toBeGreaterThan(20); // authored power was feasible; tightening doubled up
    expect(sfr!.solves).toBe(13);
    // Landing-band pin, read through the same stash the verdicts used: FLOODED_CHF_MARGIN at the
    // returned solve is generated from the landing's chfRatio — severity 'warning' (not critical)
    // proves ratio < 1, and the message's own percentage proves ratio > 1 − band.
    const margin = r.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN');
    expect(margin?.severity).toBe('warning');
    // B-1/C-1: under an APPLIED credit the sentence names the jet-informed ceiling, so the
    // percentage is read out of that arm. Both arms are matched here rather than assuming one.
    const pct = Number(
      /peak pool flux is ([\d.]+)% of (?:Zuber CHF|the jet-informed CHF ceiling)/.exec(
        margin!.message,
      )?.[1],
    );
    expect(Number.isFinite(pct)).toBe(true);
    expect(pct / 100).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
    expect(pct / 100).toBeLessThanOrEqual(1);
  }, 300_000);

  // E12 (D-E12-7) — THE COUPLED HALF OF THE COMPOSITION-INVARIANT PIN, and the carry-through gate
  // for all three sites where a cycle-derived pool spec becomes a candidate's spec.
  //
  // The coupled controller reads the SAME stashed chfRatio the plate-local one does
  // (measureBurnout ← ForwardPlateDiagnostics.floodedChf), so a jet-raised ceiling must reach it
  // with ZERO change to coupled/solveFor.ts — no second constant, no new branch, no edit to the
  // CHF-resolution exit. Run on the SAME generous-R290 CHF-bound rig as the case above so the two
  // are directly comparable. Native twin: coupled_test (n2).
  //
  // floodedFromLoop REBUILDS the pool spec from the solved cold loop, so without carryJetSpec the
  // coupled path would silently DROP a jet the user asked for while the plate-local controller
  // kept it. The three sites are exercised separately here (each is mutation-verified on its own):
  //   site 1 runCoupledForward — the plain forward run;
  //   site 2 probePlate (coupled/solveFor.ts) — the stage-2 search probe, i.e. the inheritance;
  //   site 3 forwardAt — the finish replay and the solve-for fallbacks (reached via BAD_SOURCE).
  it('E12: a jet-enabled coupled solve-for inherits the effective ceiling, and all three carry sites keep the jet', { timeout: 600_000 }, () => {
    const r290Spec: SystemSpec = {
      kind: 'single',
      loops: [
        {
          id: 'loop-r290',
          refrigerant: 'R290',
          compressor: { displacement: 1.6e-5, speed: 48.33, etaVolumetric: 0.85, etaVolSlope: 0.02, etaIsentropic: 0.65, heatLossFraction: 0.1 },
          condenser: { UA: 250, mediumInletT: 298.15, mediumFlowCapacity: 800, subcooling: 3 },
          evaporator: { mode: 'imposedLoad', Q: 300 },
          expansion: { kind: 'txv', superheat: 6 },
        },
      ],
    };
    // In-envelope array; only the R290 pool's density ratio and the standing confined→unconfined
    // configuration transfer are off-database (both transfer warnings, not drops). Standoff 4 mm ⇒
    // inside the 6.2·D_n potential core ⇒ f_arr = 1. The whole top surface is inside the footprint,
    // so the ceiling rises across the governing +z family. A-2: the 8x8 array at a 5 mm pitch TILES
    // the 40x40 mm target exactly (64·25 mm² = 1600 mm², span 35 mm ≤ 40 mm, mismatch 0), so the
    // spec is realizable.
    const jet = {
      jets: 64,
      nozzleDiameter: 1e-3,
      nozzleVelocity: 1.0,
      pitch: 5e-3,
      standoff: 4e-3,
      target: { x: 0, y: 0, w: 0.04, d: 0.04 },
    };
    // E12δ (#56/#57) — WHY THIS RIG MOVED. The 20x20x10 mm block this case used to run on cannot
    // demonstrate the property any more, in two independent ways, and both are the arc's own fixes
    // showing through rather than a fixture being tuned until it agreed:
    //   * at floodLevel 0.8 the block's only `+z` faces (the top layer, cell centre 9.5 mm) are
    //     ABOVE the 8 mm liquid line, so the eligible set footprint ∧ submerged is empty and the
    //     credit is a hard drop — the very state #57 exists to report (this was the red the guard
    //     fix produced, and it is now pinned below as an assertion instead of a casualty);
    //   * on a 10 mm-thick block even at floodLevel 1 the governing face is a SIDEWALL, which a
    //     top-face jet never credits after #56, so the uplift is exactly zero (measured: 167.8125 W
    //     both with and without the jet).
    // The thin 40x40x4 mm plate is the same shape the seam suite re-aimed to for the same reason
    // (jetSeam.test.ts boxInput), and on it the +z family governs. `floodLevel` is a PARAMETER now
    // because both of its values are load-bearing: 0.8 pins the honesty property, 1.0 the uplift.
    // The same array at 2 m/s, used by the two carry sites that pin the CAP: on the thinner plate
    // the landing pressure moved, so 1 m/s no longer reaches the clamp on this rig and the cap
    // claim has to be made where the cap actually binds (realized raw 3.95x, below).
    const jetFast = { ...jet, nozzleVelocity: 2.0 };
    const rigInput = (
      withJet: boolean,
      solveFor: PlateSimInput['solveFor'],
      floodLevel = 1.0,
      spec = jet,
    ): PlateSimInput => ({
      mesh: makeBoxMesh([0, 0, 0], [0.04, 0.04, 0.004]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'floodedPool',
      floodLevel,
      floodVaporH: 40,
      flooded: withJet
        ? { refrigerant: 'R290', pressure: 100000, jet: spec } // seed — overridden per candidate
        : { refrigerant: 'R290', pressure: 100000 },
      load: { sources: [{ x: 0.015, y: 0.015, w: 0.01, d: 0.01, power: 20, label: 'die', contactResistance: 20 }] },
      solveFor,
    });
    const solveFor = { label: 'die', maxJunctionTemp: 358.15 };

    // --- E12δ (#57): THE PARTIALLY-FLOODED ARM — an ineligible credit is WITHDRAWN, coupled-wide -
    // The identical spec on the identical rig at floodLevel 0.8. Every `+z` face is dry, so the
    // eligible set is empty and the credit is hard-dropped BEFORE any advisory is built: the
    // coupled solve-for lands exactly where the jet-absent one does, bit for bit, and the only jet
    // sentence a user sees names `targetNoOverlap`. Before the guard fix this run reported
    // `applied` with a 3.00x capped ceiling that no face received.
    const rDryBase = runCoupledPlateSim({ input: rigInput(false, solveFor, 0.8), cycleSpec: r290Spec }, props);
    const rDryJet = runCoupledPlateSim({ input: rigInput(true, solveFor, 0.8), cycleSpec: r290Spec }, props);
    // (The web PlateSimResult does not surface the jet stash — the arc's owed one-line result lift
    // — so the withdrawal is read where a USER reads it: the warning surface and the landing.)
    const dryCodes = rDryJet.warnings.map((w) => w.code);
    expect(rDryBase.solveForResult!.allowablePower!).toBeCloseTo(74.6875, 6); // realized, jet-absent
    expect(Object.is(rDryJet.solveForResult!.allowablePower!, rDryBase.solveForResult!.allowablePower!)).toBe(true);
    expect(rDryJet.solveForResult!.solves).toBe(11);
    expect(rDryJet.solveForResult!.solves).toBe(rDryBase.solveForResult!.solves);
    expect(rDryJet.warnings.find((w) => w.code === 'JET_CHF_DROPPED')?.message).toBe(
      'jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling stays at the ' +
        'Zuber value everywhere.',
    );
    expect(dryCodes).not.toContain('JET_CHF_TRANSFER');
    expect(dryCodes).not.toContain('JET_CHF_CAPPED');
    expect(dryCodes).not.toContain('JET_CHF_OVERRIDE');
    // ...and the margin sentence falls back to the byte-frozen Zuber arm, word for word what the
    // jet-absent run prints. `applied`, not "a jet was authored", is what switches the wording.
    expect(rDryJet.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')?.message).toBe(
      rDryBase.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')?.message,
    );

    // --- site 2 + the inheritance claim -------------------------------------------------------
    const rBase = runCoupledPlateSim({ input: rigInput(false, solveFor), cycleSpec: r290Spec }, props);
    const r = runCoupledPlateSim({ input: rigInput(true, solveFor), cycleSpec: r290Spec }, props);
    const sBase = rBase.solveForResult!;
    const s = r.solveForResult!;
    expect(sBase.converged).toBe(true);
    expect(s.converged).toBe(true);
    // The binding must STAY 'chf' — the jet raised the CHF bound, it did not hand the binding to
    // the junction or the loop (either of which would silently change what the number means).
    expect(s.bindingConstraint).toBe('chf');
    expect(sBase.bindingConstraint).toBe('chf');
    // Allowable power RISES. Realized on the re-aimed rig: 87.5 W jet-absent → 170 W under the jet
    // (1.943x), each candidate re-solving its own pool pressure so the ceiling and the cycle move
    // together. A BAND rather than an equality because #52 documented an exit-quantum verdict flip
    // on CHF-bound landings; the same band is pinned by the native twin (coupled_test.cpp, C-4).
    expect(sBase.allowablePower!).toBeCloseTo(87.5, 6);
    expect(s.allowablePower!).toBeGreaterThan(1.88 * sBase.allowablePower!);
    expect(s.allowablePower!).toBeLessThan(2.0 * sBase.allowablePower!);
    expect(s.solves).toBe(14); // realized probe count
    // THE inheritance pin: the landing's own stashed chfRatio sits in the SAME resolution band the
    // jet-absent path lands in — now measured against the EFFECTIVE ceiling, by an exit that has
    // never heard of jets. Read the same way the case above does: severity 'warning' (not
    // critical) proves ratio < 1, and the message's own percentage proves ratio > 1 − band.
    const margin = r.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN');
    expect(margin?.severity).toBe('warning');
    // B-1/C-1: under an APPLIED credit the sentence names the jet-informed ceiling, so the
    // percentage is read out of that arm. Both arms are matched here rather than assuming one.
    const pct = Number(
      /peak pool flux is ([\d.]+)% of (?:Zuber CHF|the jet-informed CHF ceiling)/.exec(
        margin!.message,
      )?.[1],
    );
    expect(Number.isFinite(pct)).toBe(true);
    expect(pct / 100).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
    expect(pct / 100).toBeLessThanOrEqual(1);
    // The credit really was live inside the search (site 2 carried it): the transfer disclosure
    // fires on the landing solve, and the jet-absent rig is silent.
    expect(r.warnings.map((w) => w.code)).toContain('JET_CHF_TRANSFER');
    expect(rBase.warnings.map((w) => w.code)).not.toContain('JET_CHF_TRANSFER');

    // --- site 1: the plain coupled-FORWARD run ------------------------------------------------
    const rf = runCoupledPlateSim({ input: rigInput(true, undefined, 1.0, jetFast), cycleSpec: r290Spec }, props);
    const rfCodes = rf.warnings.map((w) => w.code);
    expect(rfCodes).toContain('JET_CHF_TRANSFER');
    // Realized: on the R290 pool at the AUTHORED 20 W load's solved evaporating pressure this
    // array's correlation value is 3.95x, so the applied multiplier is EXACTLY the 3.0 cap. That
    // is the "the cap is load-bearing, not a safety belt" claim showing up on a real coupled rig
    // rather than only in the unit suite — the printed ceiling here is the cap, not the
    // correlation's own answer, and the message says so.
    expect(rfCodes).toContain('JET_CHF_CAPPED');
    expect(rf.warnings.find((w) => w.code === 'JET_CHF_CAPPED')!.message).toBe(
      'jet CHF: multiplier clamped to the 3.00x cap (correlation gave 3.95x) - the ceiling claim ' +
        'is the cap, not the correlation value.',
    );

    // --- E12δ review F-A4: the cap binding INSIDE a search ------------------------------------
    // The re-aim moved the "the cap binds at exactly 3.0" claim from the coupled SOLVE-FOR arm to
    // the coupled FORWARD arm just above, because on the thinner plate 1 m/s no longer reaches the
    // clamp. That left "the cap binds inside a search" — where the multiplier is re-resolved at
    // every candidate's own solved pool state rather than once at an authored load — unpinned.
    // Same jetFast spec, same re-aimed rig, under a solve-for label.
    const rc = runCoupledPlateSim({ input: rigInput(true, solveFor, 1.0, jetFast), cycleSpec: r290Spec }, props);
    const rcCodes = rc.warnings.map((w) => w.code);
    expect(rc.solveForResult!.converged).toBe(true);
    expect(rc.solveForResult!.bindingConstraint).toBe('chf');
    expect(rcCodes).toContain('JET_CHF_CAPPED');
    expect(rcCodes).toContain('JET_CHF_TRANSFER');
    expect(rcCodes).not.toContain('JET_CHF_DROPPED');
    // The landing candidate's OWN clamp, not the authored-load one: the cap advisory is emitted by
    // the accepted solve, so its correlation figure is the landing candidate's.
    expect(rc.warnings.find((w) => w.code === 'JET_CHF_CAPPED')!.message).toContain(
      'clamped to the 3.00x cap',
    );
    // A capped credit is not an excuse for a looser exit: the landing is still CHF-bound and still
    // inside the resolution band, measured against the CAPPED ceiling.
    const capMargin = rc.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN');
    expect(capMargin?.severity).toBe('warning');
    const capPct = Number(
      /peak pool flux is ([\d.]+)% of (?:Zuber CHF|the jet-informed CHF ceiling)/.exec(
        capMargin!.message,
      )?.[1],
    );
    expect(Number.isFinite(capPct)).toBe(true);
    expect(capPct / 100).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
    expect(capPct / 100).toBeLessThanOrEqual(1);
    // The cap really did bind: the sentence names 3.00x as the ceiling in force.
    expect(capMargin!.message).toContain('up to 3.00x Zuber inside the footprint');

    // --- site 3: forwardAt, reached through the SOLVEFOR_BAD_SOURCE fallback ------------------
    const rb = runCoupledPlateSim(
      {
        input: rigInput(true, { label: 'nosuchdie', maxJunctionTemp: 358.15 }, 1.0, jetFast),
        cycleSpec: r290Spec,
      },
      props,
    );
    const rbCodes = rb.warnings.map((w) => w.code);
    expect(rbCodes).toContain('SOLVEFOR_BAD_SOURCE'); // the fallback path was actually taken
    expect(rbCodes).toContain('JET_CHF_TRANSFER');
    expect(rbCodes).toContain('JET_CHF_CAPPED');
  });

  // E12γ (R1/R2/R3) — THE FROM-CYCLE DRIVE, RESOLVED AGAINST A REAL SOLVED LOOP.
  // Native twin: coupled_test.cpp (n3), same rig, same realized numbers, same six parts.
  //
  // Same cycle and same box as the case above — only the DRIVE changes, from an authored velocity
  // to `fromCycle`. Everything below is measured against numbers this test derives INDEPENDENTLY:
  // the cycle is re-solved here at the same imposed load through the same `withImposedLoad` the
  // coupled path uses, and ρf comes from a first-principles CoolProp saturated-liquid call, so no
  // pin can be satisfied by the resolution agreeing with itself.
  it('E12γ: a fromCycle jet drive resolves from the solved loop, discloses what it used, and composes', { timeout: 900_000 }, () => {
    const r290Spec: SystemSpec = {
      kind: 'single',
      loops: [
        {
          id: 'loop-r290',
          refrigerant: 'R290',
          compressor: { displacement: 1.6e-5, speed: 48.33, etaVolumetric: 0.85, etaVolSlope: 0.02, etaIsentropic: 0.65, heatLossFraction: 0.1 },
          condenser: { UA: 250, mediumInletT: 298.15, mediumFlowCapacity: 800, subcooling: 3 },
          evaporator: { mode: 'imposedLoad', Q: 300 },
          expansion: { kind: 'txv', superheat: 6 },
        },
      ],
    };
    // NOT the 16x1 mm array of the case above, and the reason is the physics the from-cycle drive
    // exists to surface: a 20 W load on this chiller circulates well under 0.1 g/s, and the LIQUID
    // part of that is a trickle — 16 one-millimetre nozzles would see ~7 mm/s, fifteen times below
    // the correlation's fitted 0.125 m/s floor, and the credit would (correctly) hard-drop on
    // arrival velocity. An array actually fed by this cycle is a SMALL one: a single 0.4 mm nozzle
    // (the database's own minimum diameter) on the 20x20 mm target it tiles exactly, at a 2 mm
    // standoff — inside the 6.2·D_n potential core, so f_arr = 1. That lands ~0.6 m/s, comfortably
    // inside the fitted band, and it is the honest geometry for this duty rather than one chosen
    // to make a number come out.
    const fromCycleJet = (circulationRatio?: number): FloodedJetSpec => ({
      jets: 1,
      nozzleDiameter: 0.4e-3,
      pitch: 20e-3,
      standoff: 2e-3,
      target: { x: 0, y: 0, w: 0.02, d: 0.02 },
      fromCycle: true,
      ...(circulationRatio === undefined ? {} : { circulationRatio }),
    });
    // E12δ (#56/#57) — THE FROM-CYCLE RIG'S FLOOD LEVEL. This rig was authored at floodLevel 0.8,
    // and every eligibility pin below needs a landing that actually GRANTS the credit. After E12δ
    // it cannot: on a 20x20x10 mm block the only canonical +z faces sit at cell centre 9.5 mm,
    // above the 8 mm liquid line, so `footprint ∧ submerged` is EMPTY and the seam hard-drops as
    // 'targetNoOverlap'. That is correct engine behavior — it is what #57 asked for — and it makes
    // the 0.8 rig a HARD-DROP rig, not a resolution rig.
    //
    // Re-aim, do not widen (the owner's own move in 13c7a1a/00d03ef): the same block fully flooded
    // is the default. Nothing else about the rig moves, and in particular NOTHING about the
    // DISCLOSED numbers moves, because they come from the cycle solve at Q_total, which the plate's
    // flood level cannot touch. The 0.8 arm is kept and pinned as exactly what it is, in (vii).
    // Native twin: coupled_test.cpp's `fromCycleRig`.
    const rig = (
      jet: FloodedJetSpec | undefined,
      solveFor: PlateSimInput['solveFor'],
      label = 'die',
      floodLevel = 1,
    ): PlateSimInput => ({
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'floodedPool',
      floodLevel,
      floodVaporH: 40,
      flooded: jet ? { refrigerant: 'R290', pressure: 100000, jet } : { refrigerant: 'R290', pressure: 100000 },
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 20, label, contactResistance: 20 }] },
      solveFor,
    });
    const countOf = (r: PlateSimResult, code: string): number => r.warnings.filter((w) => w.code === code).length;
    const msgOf = (r: PlateSimResult, code: string): string =>
      r.warnings.find((w) => w.code === code)?.message ?? '(absent)';
    // Pull one realized number back out of the disclosure message. The message IS the R2 surface,
    // so reading it is reading the product's own report of what it ran on — not an internal.
    const numberAfter = (s: string, label: string): number => {
      const at = s.indexOf(label);
      return at < 0 ? Number.NaN : Number.parseFloat(s.slice(at + label.length));
    };

    // --- THE INDEPENDENT ANCHOR ---------------------------------------------------------------
    // The coupled FORWARD path solves the cycle once, at Q_total = Σ input powers, through
    // `withImposedLoad`. Re-solve that exact cycle here and read mdot and x_in straight off it, so
    // the pins below compare the resolution against the CYCLE rather than against the resolver.
    const FWD_LOAD = 20;
    const refCyc = solveSystem(withImposedLoad(r290Spec, FWD_LOAD), props);
    expect(refCyc.ok).toBe(true);
    const refLoop = refCyc.loops[0]!;
    const mdotRef = refLoop.massFlow;
    const peRef = refLoop.Pe;
    const xRef = refLoop.statePoints.find((p) => p.id === '4')?.quality ?? Number.NaN;
    expect(Number.isFinite(mdotRef) && mdotRef > 0).toBe(true);
    // The liquid-only pins below are only meaningful if this rig actually flashes. Pinned, so a rig
    // change that made x_in zero would turn the (1 − x_in) pins vacuous LOUDLY.
    expect(xRef).toBeGreaterThan(0.05);
    expect(xRef).toBeLessThan(0.95);
    const rhoFRef = props.props('D', 'P', peRef, 'Q', 0, 'R290');

    // --- (i) THE RESOLUTION, on the coupled FORWARD path --------------------------------------
    const rfc = runCoupledPlateSim({ input: rig(fromCycleJet(), undefined), cycleSpec: r290Spec }, props);
    expect(countOf(rfc, 'JET_FLOW_FROM_CYCLE'), msgOf(rfc, 'JET_FLOW_FROM_CYCLE')).toBe(1);
    expect(rfc.warnings.find((w) => w.code === 'JET_FLOW_FROM_CYCLE')!.severity).toBe('info');
    const m = msgOf(rfc, 'JET_FLOW_FROM_CYCLE');
    const qMsg = numberAfter(m, 'jet flow from cycle: ');
    const mdotMsg = numberAfter(m, 'mdot ');
    const xMsg = numberAfter(m, 'x_in ');
    const crMsg = numberAfter(m, 'CR ');
    const rhoMsg = numberAfter(m, 'rhoF ');
    const unMsg = numberAfter(m, 'nozzle velocity ');

    // WHERE THE INPUTS CAME FROM — the claim this whole arc rests on, checked field by field
    // against the independently solved cycle.
    expect(Math.abs(mdotMsg - mdotRef)).toBeLessThanOrEqual(1e-6 * mdotRef);
    expect(Math.abs(xMsg - xRef)).toBeLessThanOrEqual(1e-3);
    expect(crMsg).toBe(1.0); // an absent circulationRatio resolves at the CONSERVATIVE 1.0 floor
    // ρf is the SatTable interpolant at the pool pressure, so it is not bit-equal to a direct
    // CoolProp call — but it must be the SAME QUANTITY AT THE SAME PRESSURE, which 1 % pins.
    expect(Math.abs(rhoMsg - rhoFRef)).toBeLessThanOrEqual(0.01 * rhoFRef);

    // THE FORMULA, on the disclosed realized numbers, to the message's own printed precision.
    const qHand = (mdotMsg * (1 - xMsg) * crMsg) / rhoMsg;
    expect(Math.abs(qMsg - qHand)).toBeLessThanOrEqual(1e-4 * qHand);

    // LIQUID-ONLY CREDIT, as a REALIZED DIFFERENCE rather than a direction. The counterfactual that
    // ignores flash gas would resolve mdot·CR/ρf; the liquid-only rule resolves (1 − x_in) of that,
    // and the pin states the realized shortfall — a change that quietly dropped the factor would
    // move Q by exactly this much and fail here, not merely "still be positive".
    const qIgnoringFlash = (mdotMsg * crMsg) / rhoMsg;
    expect(Math.abs(qMsg / qIgnoringFlash - (1 - xMsg))).toBeLessThanOrEqual(1e-5);
    expect(qMsg).toBeLessThan(qIgnoringFlash);

    // U_n is the number the correlation is actually written in — Q/(N·A_n).
    const unHand = qMsg / (1 * 0.25 * Math.PI * 0.4e-3 * 0.4e-3);
    expect(Math.abs(unMsg - unHand)).toBeLessThanOrEqual(1e-3 * unHand);

    // THE REALIZED OPERATING POINT, pinned as NUMBERS and CHARACTER-IDENTICAL to the native twin's
    // constants (coupled_test.cpp (n3)) — cross-engine agreement asserted by construction. The R290
    // chiller at 20 W settles at Pe ≈ 26.8 kPa, circulating 8.446e-5 kg/s that arrives 47.57 %
    // flashed; the liquid remainder at rhoF ≈ 610.3 kg/m3 is 7.255e-8 m3/s, which through one
    // 0.4 mm nozzle is 0.577 m/s — 4.6x above the fitted 0.125 m/s floor, which is what makes this
    // rig a CREDIT rather than an arrival-velocity drop. Bands are ±2 %, loose enough for a
    // CoolProp point release and far tighter than any mutant this suite kills.
    expect(Math.abs(mdotMsg / 8.44576e-5 - 1)).toBeLessThanOrEqual(0.02);
    expect(Math.abs(xMsg / 0.475716 - 1)).toBeLessThanOrEqual(0.02);
    expect(Math.abs(rhoMsg / 610.305 - 1)).toBeLessThanOrEqual(0.02);
    expect(Math.abs(qMsg / 7.25534e-8 - 1)).toBeLessThanOrEqual(0.02);
    expect(Math.abs(unMsg / 0.5774 - 1)).toBeLessThanOrEqual(0.02);
    expect(unMsg).toBeGreaterThan(0.125);

    // --- (ii) CR SCALES THE FLOW EXACTLY ------------------------------------------------------
    const rcr = runCoupledPlateSim({ input: rig(fromCycleJet(2.5), undefined), cycleSpec: r290Spec }, props);
    const mCr = msgOf(rcr, 'JET_FLOW_FROM_CYCLE');
    expect(numberAfter(mCr, 'CR ')).toBe(2.5); // disclosed verbatim
    expect(Math.abs(numberAfter(mCr, 'jet flow from cycle: ') / qMsg - 2.5)).toBeLessThanOrEqual(1e-4);

    // --- (ii-b) THE PUBLIC API ENFORCES THE CLOSED CR CONTRACT ------------------------------
    // Design-file readers already reject these values, but runCoupledPlateSim is public and can be
    // called with a hand-built FloodedJetSpec. The resolver therefore owns the same [1, 10] guard.
    // Refusal leaves the drive authored for the plate-side backstop: no successful resolution
    // disclosure, and one hard drop.
    //
    // E12δ (#60 AC-3): that hard drop now NAMES THE CAUSE. Before, a user who typed CR = 12 got the
    // identical sentence as a user whose cycle simply had no readable quality
    // ('fromCycleUnresolved'), i.e. the reason pointed at the wrong thing. The refusal is still the
    // resolver's; the spelling is decided from the spec's own out-of-contract CR, with no cycle
    // state consulted to say it. The umbrella-keeps-its-other-causes discriminator lives one layer
    // down on the classifier itself (plate/channels/jetChf.test.ts).
    const endpointRuns = [
      [1, runCoupledPlateSim({ input: rig(fromCycleJet(1), undefined), cycleSpec: r290Spec }, props)],
      [10, runCoupledPlateSim({ input: rig(fromCycleJet(10), undefined), cycleSpec: r290Spec }, props)],
    ] as const;
    for (const [cr, result] of endpointRuns) {
      expect(countOf(result, 'JET_FLOW_FROM_CYCLE'), `CR ${cr}: ${msgOf(result, 'JET_FLOW_FROM_CYCLE')}`).toBe(1);
      expect(numberAfter(msgOf(result, 'JET_FLOW_FROM_CYCLE'), 'CR ')).toBe(cr);
      expect(countOf(result, 'JET_CHF_DROPPED'), `CR ${cr}: ${msgOf(result, 'JET_CHF_DROPPED')}`).toBe(0);
    }

    const invalidCrCases = [
      ['below minimum', 0.999],
      ['above maximum', 10.0001],
      ['NaN', Number.NaN],
      ['positive infinity', Number.POSITIVE_INFINITY],
      ['negative infinity', Number.NEGATIVE_INFINITY],
    ] as const;
    const expectedDrop =
      'jet CHF: no jet credit applied (circulationRatioOutOfRange) - the effective ceiling stays at the Zuber value everywhere.';
    // …and it is NOT the umbrella any more. A realized-value discriminator, so a mutant that
    // reverted the classifier to the generic reason fails here and not only on the string above.
    const umbrellaDrop =
      'jet CHF: no jet credit applied (fromCycleUnresolved) - the effective ceiling stays at the Zuber value everywhere.';
    for (const [label, cr] of invalidCrCases) {
      const result = runCoupledPlateSim(
        { input: rig(fromCycleJet(cr), undefined), cycleSpec: r290Spec },
        props,
      );
      expect(result.ok, label).toBe(true);
      expect(countOf(result, 'JET_FLOW_FROM_CYCLE'), label).toBe(0);
      expect(countOf(result, 'JET_CHF_DROPPED'), label).toBe(1);
      expect(msgOf(result, 'JET_CHF_DROPPED'), label).toBe(expectedDrop);
      expect(msgOf(result, 'JET_CHF_DROPPED'), label).not.toBe(umbrellaDrop);
      expect(result.warnings.map((w) => w.code), label).not.toContain('JET_CHF_TRANSFER');
      expect(result.warnings.map((w) => w.code), label).not.toContain('JET_CHF_CAPPED');
    }
    const invalidCrOverride = runCoupledPlateSim(
      {
        input: rig({ ...fromCycleJet(10.0001), chfMultiplier: 2 }, undefined),
        cycleSpec: r290Spec,
      },
      props,
    );
    expect(countOf(invalidCrOverride, 'JET_FLOW_FROM_CYCLE')).toBe(0);
    expect(msgOf(invalidCrOverride, 'JET_CHF_DROPPED')).toBe(expectedDrop);
    expect(invalidCrOverride.warnings.map((w) => w.code)).not.toContain('JET_CHF_OVERRIDE');

    // --- (iii) R3 COMPOSITION: the resolved flow feeds the EXISTING drive path -----------------
    // Author the disclosed flow directly as a volumetricFlow drive. The two runs must produce the
    // SAME warning surface — same transfer reasons, same cap/floor verdict, same margin sentence
    // with the same quoted multiplier — because after the rewrite the specs ARE the same spec.
    // That is the pin that fails if resolution is ever given a private evaluation path. (This side
    // reads the multiplier out of the product's own report rather than a stash: the web engine
    // keeps jetApplied/jetMultiplier on an internal diagnostics channel that never leaves
    // src/engine — the standing E12β divergence, disclosed, not worked around.)
    const authored: FloodedJetSpec = { ...fromCycleJet(), fromCycle: undefined, volumetricFlow: qMsg };
    const raf = runCoupledPlateSim({ input: rig(authored, undefined), cycleSpec: r290Spec }, props);
    expect(countOf(raf, 'JET_FLOW_FROM_CYCLE')).toBe(0); // no resolution happened, so nothing is disclosed
    expect(raf.warnings.map((w) => `${w.code}|${w.severity}|${w.message}`)).toStrictEqual(
      rfc.warnings.filter((w) => w.code !== 'JET_FLOW_FROM_CYCLE').map((w) => `${w.code}|${w.severity}|${w.message}`),
    );
    // …and the credit really was applied on both (a shared hard-drop would satisfy the equality
    // above vacuously).
    expect(rfc.warnings.map((w) => w.code)).toContain('JET_CHF_TRANSFER');
    expect(rfc.warnings.map((w) => w.code)).not.toContain('JET_CHF_DROPPED');

    // --- (iv) SOLVE-FOR INHERITANCE under an OPERATING-POINT-DEPENDENT multiplier --------------
    // The composition invariant of R3 at its hardest: the search moves the load, which moves mdot
    // and x_in, which moves the resolved flow and therefore M — so unlike a fixed velocity drive,
    // the ceiling this solve bisects against MOVES WITH THE PROBE. The invariant holds anyway and
    // needs NO code change, because the exit consumes the SAME stashed chfRatio measureBurnout
    // stashes at each probe: the band is relative to THAT SOLVE'S OWN ceiling, whatever it turned
    // out to be. Verified here; the exit is never edited.
    const solveFor = { label: 'die', maxJunctionTemp: 358.15 };
    const rsf = runCoupledPlateSim({ input: rig(fromCycleJet(), solveFor), cycleSpec: r290Spec }, props);
    const s = rsf.solveForResult!;
    expect(s.converged).toBe(true);
    // The binding must STAY 'chf' — the jet raised the CHF bound, it did not hand the binding
    // elsewhere.
    expect(s.bindingConstraint).toBe('chf');
    const margin = rsf.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN');
    expect(margin?.severity).toBe('warning'); // 'warning' not 'critical' ⇒ landing ratio < 1
    const pct = Number(
      /peak pool flux is ([\d.]+)% of (?:Zuber CHF|the jet-informed CHF ceiling)/.exec(margin!.message)?.[1],
    );
    expect(pct / 100).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
    expect(pct / 100).toBeLessThanOrEqual(1);
    // The landing was measured against the JET-INFORMED ceiling, not the plain Zuber one.
    expect(margin!.message).toContain('of the jet-informed CHF ceiling');
    // The landing carries its OWN disclosure — the probe finish() replayed, at the operating point
    // it actually landed on, and exactly once.
    expect(countOf(rsf, 'JET_FLOW_FROM_CYCLE')).toBe(1);
    // …and it is the LANDING's operating point, not the 20 W forward one: a CHF-bound solve-for on
    // this rig lands far above the authored power, so its mdot — and its resolved flow — must
    // differ from the forward run's. A resolution frozen at the first probe fails here.
    const qLanding = numberAfter(msgOf(rsf, 'JET_FLOW_FROM_CYCLE'), 'jet flow from cycle: ');
    expect(qLanding).toBeGreaterThan(qMsg * 1.05);

    // --- (v) THE LABELED ESCAPE HATCH SUPPRESSES RESOLUTION ------------------------------------
    // An override bypasses the correlation, so the drive is never read and a resolved flow would
    // determine nothing. Disclosing one anyway would be the product reporting a number that did not
    // shape the answer — so nothing is resolved and nothing is disclosed, and the override applies
    // exactly as it would on a plate-local run.
    const rov = runCoupledPlateSim(
      { input: rig({ ...fromCycleJet(), chfMultiplier: 2.0 }, undefined), cycleSpec: r290Spec },
      props,
    );
    expect(countOf(rov, 'JET_FLOW_FROM_CYCLE')).toBe(0);
    expect(rov.warnings.map((w) => w.code)).toContain('JET_CHF_OVERRIDE');
    expect(rov.warnings.map((w) => w.code)).not.toContain('JET_CHF_DROPPED');

    // --- (vi) THE THIRD SITE: forwardAt, via the bad-label fallback ----------------------------
    const rbf = runCoupledPlateSim(
      { input: rig(fromCycleJet(), { label: 'nosuchdie', maxJunctionTemp: 358.15 }), cycleSpec: r290Spec },
      props,
    );
    expect(rbf.warnings.map((w) => w.code)).toContain('SOLVEFOR_BAD_SOURCE'); // fallback taken
    expect(countOf(rbf, 'JET_FLOW_FROM_CYCLE')).toBe(1); // forwardAt resolves too
    expect(rbf.warnings.map((w) => w.code)).not.toContain('JET_CHF_DROPPED');

    // --- (vii) E12δ (#57's COUPLED HALF): A DISCLOSURE IS NOT A GRANT --------------------------
    // The R2 disclosure is produced BEFORE the plate solve, so on its own it can only report the
    // drive that was OFFERED. Whether the seam GRANTS the credit is decided afterwards. Until E12δ
    // the sentence was published verbatim either way, so a run that resolved a flow and then
    // hard-dropped it printed a confident array flow and nozzle velocity that nothing received —
    // #57's own defect, one layer up, and the from-cycle artifact recorded it as behavior.
    //
    // Pinned across ALL THREE trigger classes, because they enter by three different doors:
    //   (a) targetNoOverlap  — the target rect overlaps no eligible face at all;
    //   (b) partial flood    — the target overlaps +z faces that are DRY (the 0.8 arm of the rig
    //                          re-aimed above, kept and now pinned as what it is);
    //   (c) CR out of range  — the resolver refuses, so there is NO disclosure to annotate. The
    //                          honest surface there is its ABSENCE plus the named drop, pinned as
    //                          an explicit member of this set rather than left implied.
    // Plus the POSITIVE control: on a landing that granted the credit the sentence is unchanged,
    // byte for byte. Without it "annotate always" would pass (a) and (b) vacuously.
    const NOT_APPLIED =
      ' NOT APPLIED: the plate landing granted no jet credit, so these are the drive numbers that ' +
      'were offered, not a ceiling this result used - JET_CHF_DROPPED names the reason.';

    // (a) the resolved drive lands on a target that is wholly off-plate.
    const rOff = runCoupledPlateSim(
      {
        input: rig({ ...fromCycleJet(), target: { x: 0.5, y: 0.5, w: 0.02, d: 0.02 } }, undefined),
        cycleSpec: r290Spec,
      },
      props,
    );
    expect(countOf(rOff, 'JET_FLOW_FROM_CYCLE')).toBe(1); // still resolved, still reported
    expect(msgOf(rOff, 'JET_FLOW_FROM_CYCLE').endsWith(NOT_APPLIED)).toBe(true);
    // Severity stays 'info' — JET_CHF_DROPPED is the alarm, this is its footnote, and the native
    // registry row ({Info}) is untouched.
    expect(rOff.warnings.find((w) => w.code === 'JET_FLOW_FROM_CYCLE')!.severity).toBe('info');
    expect(msgOf(rOff, 'JET_CHF_DROPPED')).toBe(
      'jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling stays at the Zuber value everywhere.',
    );
    // The realized numbers are NOT suppressed: a reader still needs to see what was offered.
    expect(numberAfter(msgOf(rOff, 'JET_FLOW_FROM_CYCLE'), 'jet flow from cycle: ')).toBeGreaterThan(0);
    expect(numberAfter(msgOf(rOff, 'JET_FLOW_FROM_CYCLE'), 'CR ')).toBe(1);

    // (b) the same resolved drive on the PARTIALLY FLOODED arm of this rig — the +z faces the
    // target does overlap are above the liquid line, so the eligible set is empty for a different
    // physical reason than (a). floodLevel 0.8 is this rig's originally authored value.
    const rDry = runCoupledPlateSim(
      { input: rig(fromCycleJet(), undefined, 'die', 0.8), cycleSpec: r290Spec },
      props,
    );
    expect(countOf(rDry, 'JET_FLOW_FROM_CYCLE')).toBe(1);
    expect(msgOf(rDry, 'JET_FLOW_FROM_CYCLE').endsWith(NOT_APPLIED)).toBe(true);
    // …and the credit really was withdrawn — the annotation reports a fact, it does not decorate a
    // granted credit. (The web result surfaces the withdrawal on the warning surface: the jet stash
    // is engine-internal on this side, the standing E12β divergence.)
    expect(msgOf(rDry, 'JET_CHF_DROPPED')).toBe(
      'jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling stays at the Zuber value everywhere.',
    );
    expect(rDry.warnings.map((w) => w.code)).not.toContain('JET_CHF_TRANSFER');
    expect(rDry.warnings.map((w) => w.code)).not.toContain('JET_CHF_CAPPED');

    // (c) CR out of contract: the resolver refuses, so there is nothing to annotate. Absence of the
    // disclosure IS the honest surface — pinned here as a member of the trigger set so the three
    // classes are enumerated in one place.
    const rCr12 = runCoupledPlateSim(
      { input: rig(fromCycleJet(12), undefined), cycleSpec: r290Spec },
      props,
    );
    expect(countOf(rCr12, 'JET_FLOW_FROM_CYCLE')).toBe(0);
    expect(msgOf(rCr12, 'JET_CHF_DROPPED')).toBe(expectedDrop);

    // --- E12δ review F-A2: THE SAME CLASS, AT THE forwardAt CARRY SITE ------------------------
    // (a) and (b) above both run with `solveFor` undefined, so they land on the plain
    // coupled-FORWARD carry site; the goldens ledger's from-cycle case covers the solve-for probe
    // site. That leaves `forwardAt` — the finish-replay and fallback door — covered by (vi) only
    // on a landing that GRANTS the credit, where the annotation is invisible by construction. The
    // review demonstrated the gap: a mutant that pushes the RAW disclosure at forwardAt survives
    // the full battery. This is the closing case — (a)'s trigger, routed through that door.
    const rBadOff = runCoupledPlateSim(
      {
        input: rig(
          { ...fromCycleJet(), target: { x: 0.5, y: 0.5, w: 0.02, d: 0.02 } },
          { label: 'nosuchdie', maxJunctionTemp: 358.15 },
        ),
        cycleSpec: r290Spec,
      },
      props,
    );
    // The fallback path was actually taken, so this really is forwardAt and not the forward site.
    expect(rBadOff.warnings.map((w) => w.code)).toContain('SOLVEFOR_BAD_SOURCE');
    expect(countOf(rBadOff, 'JET_FLOW_FROM_CYCLE')).toBe(1);
    expect(msgOf(rBadOff, 'JET_FLOW_FROM_CYCLE').endsWith(NOT_APPLIED)).toBe(true);
    expect(rBadOff.warnings.find((w) => w.code === 'JET_FLOW_FROM_CYCLE')!.severity).toBe('info');
    // ...and the landing really granted no credit, so the annotation reports a fact.
    expect(msgOf(rBadOff, 'JET_CHF_DROPPED')).toBe(
      'jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling stays at the Zuber value everywhere.',
    );

    // POSITIVE CONTROL: the granted landing's sentence is untouched. `rfc` is the (i) forward run,
    // whose credit applied — its message must not carry the annotation anywhere in it.
    expect(m).not.toContain(NOT_APPLIED);
    expect(rfc.warnings.map((w) => w.code)).toContain('JET_CHF_TRANSFER'); // …and it really applied

    // --- (viii) E12ε FINDING 8: EXCLUSIVITY IS CHECKED BEFORE RESOLUTION -----------------------
    // A spec that carries `fromCycle` AND an authored drive is TWO SUPPLIED DRIVES — the D-E12-5
    // spec error, which every design-file reader rejects outright. But `runCoupledPlateSim` is
    // PUBLIC, so such a spec can arrive here hand-built, and the resolver used to look only at
    // `jet.fromCycle`: it resolved a flow, OVERWROTE the authored `volumetricFlow` with it, and
    // cleared the flag. What reached the plate seam was then an ordinary, perfectly well-formed
    // flow-driven spec that EARNED A CREDIT — the spec error laundered into a valid spec, and the
    // authored number silently discarded on the way. The exclusivity test now runs BEFORE any
    // resolution at every carry site, so the drive is left exactly as authored and the plate
    // module's own classifier hard-drops it as `specInvalid` (jetChf.ts: `fromCycle` is refused
    // first, and `fromCycleAlone` is false here, so it is NOT the from-cycle backstop's umbrella).
    const LAUNDER_DROP =
      'jet CHF: no jet credit applied (specInvalid) - the effective ceiling stays at the Zuber value everywhere.';
    // `1e-4` is ~1400x the flow this rig actually resolves (7.26e-8), so a run that credits at the
    // AUTHORED flow and a run that credits at the RESOLVED one are both visibly wrong here, and
    // both are excluded: the only accepted outcome is no credit at all.
    const launderCases = [
      ['fromCycle + authored flow', { ...fromCycleJet(), volumetricFlow: 1e-4 }],
      ['fromCycle + authored velocity', { ...fromCycleJet(), nozzleVelocity: 1 }],
      ['fromCycle + both authored drives', { ...fromCycleJet(), nozzleVelocity: 1, volumetricFlow: 1e-4 }],
      ['fromCycle + authored flow + override', { ...fromCycleJet(), volumetricFlow: 1e-4, chfMultiplier: 2 }],
    ] as const;
    // Site 1 of 2: the plain coupled-FORWARD carry site (solveFor undefined).
    for (const [label, jet] of launderCases) {
      const r = runCoupledPlateSim({ input: rig(jet as FloodedJetSpec, undefined), cycleSpec: r290Spec }, props);
      expect(r.ok, label).toBe(true);
      // NOTHING was resolved, so there is no disclosure to publish. (Before the fix this was 1.)
      expect(countOf(r, 'JET_FLOW_FROM_CYCLE'), `forward/${label}`).toBe(0);
      // The credit is REFUSED, and named for what it is — an ambiguous drive, not a missing cycle.
      expect(msgOf(r, 'JET_CHF_DROPPED'), `forward/${label}`).toBe(LAUNDER_DROP);
      expect(r.warnings.map((w) => w.code), `forward/${label}`).not.toContain('JET_CHF_TRANSFER');
      expect(r.warnings.map((w) => w.code), `forward/${label}`).not.toContain('JET_CHF_CAPPED');
      expect(r.warnings.map((w) => w.code), `forward/${label}`).not.toContain('JET_CHF_FLOORED');
      expect(r.warnings.map((w) => w.code), `forward/${label}`).not.toContain('JET_CHF_OVERRIDE');
    }
    // Site 2 of 2: the SOLVE-FOR probe site — the most-used door in the product, and the one where
    // a laundered credit would move the reported allowable power rather than just a sentence.
    const rLaunderSf = runCoupledPlateSim(
      {
        input: rig({ ...fromCycleJet(), volumetricFlow: 1e-4 } as FloodedJetSpec, {
          label: 'die',
          maxJunctionTemp: 358.15,
        }),
        cycleSpec: r290Spec,
      },
      props,
    );
    expect(rLaunderSf.solveForResult?.converged).toBe(true); // the solve-for path really ran
    expect(countOf(rLaunderSf, 'JET_FLOW_FROM_CYCLE')).toBe(0);
    expect(msgOf(rLaunderSf, 'JET_CHF_DROPPED')).toBe(LAUNDER_DROP);
    expect(rLaunderSf.warnings.map((w) => w.code)).not.toContain('JET_CHF_TRANSFER');
    // …and the landing is measured against the PLAIN Zuber ceiling, so the refusal reached the
    // number the user acts on and not only the warning list.
    expect(msgOf(rLaunderSf, 'FLOODED_CHF_MARGIN')).toContain('% of Zuber CHF');
    expect(msgOf(rLaunderSf, 'FLOODED_CHF_MARGIN')).not.toContain('jet-informed');

    // --- (ix) E12ε FINDING 9: THE NOT-APPLIED SUFFIX MUST NOT PROMISE A WARNING THAT NEVER FIRED
    // The VAPOR-ONLY solve (no submerged face) returns before the jet warnings are merged, so it
    // publishes NO JET_CHF_* code whatsoever — see flooded/index.ts ("the vapor-only path runs NO
    // CHF check at all, so it stays silent about the jet too"). The resolution still happens (it
    // reads the cycle, not the pool), so the disclosure is still published — and it used to end
    // "JET_CHF_DROPPED names the reason" on a run where JET_CHF_DROPPED does not exist. That sends
    // a reader looking for a warning that never fired.
    //
    // The honest copy for this state already exists: it is the plate arm of the results readout
    // (resultsPanelModel.ts jetChfPresentation / results_panel_model.cpp), which keys the same
    // choice on the same predicate — JET_CHF_DROPPED present or not — and says why it cannot name
    // a reason. The suffix below REUSES that clause, transliterated to the plain ASCII every jet
    // engine message is written in (the em dash becomes " - ", exactly as the confident arm
    // already spells "used - JET_CHF_DROPPED").
    const rVapor = runCoupledPlateSim(
      { input: rig(fromCycleJet(), undefined, 'die', 0), cycleSpec: r290Spec },
      props,
    );
    expect(rVapor.ok).toBe(true);
    // The rig really is the no-check class: vapor-only, and NOT ONE jet code on the surface.
    expect(rVapor.warnings.map((w) => w.code)).toContain('FLOODED_NO_SUBMERGED');
    expect(rVapor.warnings.filter((w) => w.code.startsWith('JET_CHF')).map((w) => w.code)).toStrictEqual([]);
    // The resolution still happened and is still reported — the numbers are not suppressed.
    expect(countOf(rVapor, 'JET_FLOW_FROM_CYCLE')).toBe(1);
    expect(numberAfter(msgOf(rVapor, 'JET_FLOW_FROM_CYCLE'), 'jet flow from cycle: ')).toBeGreaterThan(0);
    // …but it does NOT promise JET_CHF_DROPPED, because none was emitted.
    expect(msgOf(rVapor, 'JET_FLOW_FROM_CYCLE')).not.toContain('JET_CHF_DROPPED');
    expect(msgOf(rVapor, 'JET_FLOW_FROM_CYCLE').endsWith(NOT_APPLIED)).toBe(false);
    expect(msgOf(rVapor, 'JET_FLOW_FROM_CYCLE').endsWith(JET_FROM_CYCLE_NOT_APPLIED_NO_CHECK)).toBe(true);
    expect(rVapor.warnings.find((w) => w.code === 'JET_FLOW_FROM_CYCLE')!.severity).toBe('info');
    // The two arms are DISJOINT, so neither can be reached by accident from the other's state:
    // (a) above is a hard-dropped landing that DOES carry JET_CHF_DROPPED, and it keeps the
    // confident-refusal wording.
    expect(msgOf(rOff, 'JET_FLOW_FROM_CYCLE').endsWith(JET_FROM_CYCLE_NOT_APPLIED_NO_CHECK)).toBe(false);
    expect(JET_FROM_CYCLE_NOT_APPLIED_NO_CHECK).not.toContain('JET_CHF_DROPPED');
    // The vapor-only arm still says the drive numbers were OFFERED, not used — the annotation's
    // whole job — and it reuses the plate arm's own clause verbatim.
    expect(JET_FROM_CYCLE_NOT_APPLIED_NO_CHECK).toContain('no CHF check at all');
    expect(JET_FROM_CYCLE_NOT_APPLIED_NO_CHECK).toContain('offered');

    // A plate refusal can also happen before flooded/CHF classification. It has neither
    // JET_CHF_DROPPED nor FLOODED_NO_SUBMERGED, so it must report the earlier failure without
    // inventing a vapor-only diagnosis.
    const earlyInput = rig(fromCycleJet(), undefined);
    earlyInput.mesh = { positions: new Float32Array() };
    const rEarly = runCoupledPlateSim({ input: earlyInput, cycleSpec: r290Spec }, props);
    expect(rEarly.ok).toBe(false);
    expect(rEarly.warnings.map((w) => w.code)).toContain('EMPTY_MESH');
    expect(rEarly.warnings.map((w) => w.code)).not.toContain('FLOODED_NO_SUBMERGED');
    expect(countOf(rEarly, 'JET_FLOW_FROM_CYCLE')).toBe(1);
    expect(
      msgOf(rEarly, 'JET_FLOW_FROM_CYCLE').endsWith(
        JET_FROM_CYCLE_NOT_APPLIED_EARLY_EXIT,
      ),
    ).toBe(true);
    expect(msgOf(rEarly, 'JET_FLOW_FROM_CYCLE')).not.toContain('empty or vapor-only');
    expect(msgOf(rEarly, 'JET_FLOW_FROM_CYCLE')).not.toContain('JET_CHF_DROPPED');
  });
});

// A generous single-stage R134a loop (never pins) — shared by the sole-source single-stage case.
const SINGLE_GENEROUS_SPEC: SystemSpec = {
  kind: 'single',
  loops: [
    {
      id: 'loop-ss',
      refrigerant: 'R134a',
      compressor: { displacement: 1.5e-5, speed: 50, etaVolumetric: 0.9, etaIsentropic: 0.7, heatLossFraction: 0.1 },
      condenser: { UA: 800, mediumInletT: 300, mediumFlowCapacity: 3000, subcooling: 3 },
      evaporator: { mode: 'imposedLoad', Q: 300 }, // Q_ref = 300; overridden per candidate
      expansion: { kind: 'txv', superheat: 5 },
    },
  ],
};

// A single-stage R134a loop with a THERMAL (UA) cold-loop evaporator — the MAJOR-1 input class the
// compiler emits for an EVAPORATOR node (vs a cold-plate node's imposedLoad). Its load is NOT in the
// spec; the coupled module solves the cycle AS-GIVEN to recover Q_ref (= solved Qevap) + the reference
// pool. Solved reference: Qevap ≈ 409 W, Pe ≈ 78.9 kPa, Te ≈ 241.7 K.
const THERMAL_SINGLE_SPEC: SystemSpec = {
  kind: 'single',
  loops: [
    {
      id: 'loop-thermal',
      refrigerant: 'R134a',
      compressor: { displacement: 1.5e-5, speed: 50, etaVolumetric: 0.9, etaIsentropic: 0.7, heatLossFraction: 0.1 },
      condenser: { UA: 800, mediumInletT: 300, mediumFlowCapacity: 3000, subcooling: 3 },
      evaporator: { mode: 'thermal', UA: 60, mediumInletT: 250, mediumFlowCapacity: 150 },
      expansion: { kind: 'txv', superheat: 5 },
    },
  ],
};

describe('coupled solve-for-power — sole-source / zero-load turndown (D-V5.1)', () => {
  // The v0.5.1 field report: a SOLE-SOURCE From-cycle flooded pool. The shared leading probe evaluates
  // the cycle at Q_total = Q_des(0) + Σothers = 0 W; with no other sources solveSystem rejects the
  // imposed load (Q>0 validation) → INVALID_SPEC → empty loops, so the pre-fix engine returned a false
  // allowable 0 W ("the other sources exceed the loop capacity") plus a raw FLOODED_TABLE_MISSING.
  const soleDie = () => [RIG_SOURCES[0]]; // GPU die only (sumOthers = 0)

  it('a SOLE-SOURCE cascade is loop-limited to a POSITIVE allowable — no false 0 W, no failed decoration', () => {
    const input = rigInput('GPU die', 358.15, soleDie());
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    // The fix: a positive allowable, NOT the false 0 W (the zero probe is TURNDOWN, treated feasible).
    expect(sfr!.allowablePower).toBeGreaterThan(0);
    expect(['loop', 'chf']).toContain(sfr!.bindingConstraint);
    // The raw pool-prep error must be UNREACHABLE from the coupled path (D-V5.1-3).
    expect(r.warnings.some((w) => w.code === 'FLOODED_TABLE_MISSING')).toBe(false);
    expect(r.warnings.some((w) => w.code === 'FLOODED_SOURCE_MISSING')).toBe(false);
    // The false "the other sources alone exceed the loop capacity" message must NOT appear.
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LIMIT_UNREACHABLE')).toBe(false);
    // Loop-limited (the die is far under 85 °C): cycle converged at the boundary + the loop warning.
    if (sfr!.bindingConstraint === 'loop') {
      expect(sfr!.loop).toBeDefined();
      expect(sfr!.loop!.cycleConverged).toBe(true);
      expect(sfr!.loop!.poolPressure).toBeGreaterThan(0);
      expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LOOP_LIMITED')).toBe(true);
    }
    expect(r.provenance?.coupledEngineVersion).toBe('coupled-0.9.0');
  }, 180_000);

  it('a SOLE-SOURCE single-stage binds on the PLATE with a positive allowable — no false 0 W', () => {
    const input = rigInput('GPU die', 270, soleDie());
    const r = runCoupledPlateSim({ input, cycleSpec: SINGLE_GENEROUS_SPEC }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.allowablePower).toBeGreaterThan(0);
    expect(['junction', 'chf']).toContain(sfr!.bindingConstraint);
    expect(sfr!.bindingConstraint).not.toBe('loop');
    expect(r.warnings.some((w) => w.code === 'FLOODED_TABLE_MISSING')).toBe(false);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LIMIT_UNREACHABLE')).toBe(false);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LOOP_LIMITED')).toBe(false);
    // The generous loop is sub-critical at the allowable ⇒ the final cycle converged.
    expect(sfr!.loop?.cycleConverged).toBe(true);
  }, 240_000);

  it('reconstructs the reference (seed) pool from Q_ref when input.flooded is ABSENT — the turndown probes still resolve a pool (D-V5.1-1)', () => {
    // The CLI/native path does NOT pre-snapshot input.flooded. With the seed absent, the leading zero
    // probe (Q_total = 0, TURNDOWN) can only run a plate solve if the module reconstructs the reference
    // pool by solving the cycle at Q_ref. Without that, the zero probe would be non-feasible and the
    // answer would collapse to 0 W. A POSITIVE loop-bound answer therefore proves the derived seed pool
    // was used for the turndown region — and the derived pool matches the cycle solved at Q_ref.
    const seeded = rigInput('GPU die', 358.15, soleDie());
    const input: PlateSimInput = { ...seeded, flooded: undefined };
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.allowablePower).toBeGreaterThan(0);
    expect(['loop', 'chf']).toContain(sfr!.bindingConstraint);
    expect(r.warnings.some((w) => w.code === 'FLOODED_TABLE_MISSING')).toBe(false);
    expect(r.warnings.some((w) => w.code === 'FLOODED_SOURCE_MISSING')).toBe(false);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LIMIT_UNREACHABLE')).toBe(false);
    // The reference (seed) pool the module reconstructs = the cold loop solved at Q_ref (evaporator.Q).
    const Qref = 300;
    const ref = solveSystem(
      { ...cascadeSpec, loops: cascadeSpec.loops.map((lp, i) => (i === 0 ? { ...lp, evaporator: { mode: 'imposedLoad' as const, Q: Qref, flooded: true } } : lp)) },
      props,
    );
    expect(ref.loops[0].Pe).toBeGreaterThan(0);
  }, 240_000);

  it('MAJOR-1: a THERMAL/UA cold-loop evaporator resolves Q_ref from the SOLVED load and reconstructs the seed pool (no CLI re-leak)', () => {
    // A thermal (UA) cold-loop evaporator NODE is reachable via the coupled route
    // (selectEffectiveFloodedSpec binds the From-cycle pool to loops[0].Pe regardless of absorber
    // kind). Pre-fix referenceLoad returned Q_ref=0 for thermal → with input.flooded ABSENT (the raw
    // --plate-coupled / native-direct path) the seed reconstruction was skipped and the ORIGINAL
    // defects re-leaked (false 0 W + FLOODED_TABLE/SOURCE_MISSING). The fix solves the cycle as-given,
    // takes Q_ref = the solved cold-loop Qevap, and reconstructs the reference pool from that solve.
    const input: PlateSimInput = { ...rigInput('GPU die', 358.15, soleDie()), flooded: undefined };
    const r = runCoupledPlateSim({ input, cycleSpec: THERMAL_SINGLE_SPEC }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.allowablePower).toBeGreaterThan(0); // NOT the pre-fix false 0 W
    expect(['junction', 'chf', 'loop']).toContain(sfr!.bindingConstraint);
    expect(r.warnings.some((w) => w.code === 'FLOODED_TABLE_MISSING')).toBe(false);
    expect(r.warnings.some((w) => w.code === 'FLOODED_SOURCE_MISSING')).toBe(false);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LIMIT_UNREACHABLE')).toBe(false);
    // Q_ref for a thermal loop is the SOLVED cold-loop heat; the reconstructed pool is its Pe (both > 0).
    const ref = solveSystem(THERMAL_SINGLE_SPEC, props);
    expect(ref.loops[0].Qevap).toBeGreaterThan(0);
    expect(ref.loops[0].Pe).toBeGreaterThan(0);
  }, 240_000);

  it('regression: a genuine multi-source infeasible-at-zero STILL reports 0 W + "loop" (Σothers ≥ capacity ≥ Q_ref)', () => {
    // The turndown rule must NOT swallow a genuine capacity bound: cranking the GPU die (an "other")
    // to 6000 W puts Q_total = Σothers ≈ 6050 W ≥ Q_ref, so the cycle fails as CAPACITY, not turndown.
    const cranked = RIG_SOURCES.map((s) => (s.label === 'GPU die' ? { ...s, power: 6000 } : s));
    const input = rigInput('HBM1', 358.15, cranked);
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr!.bindingConstraint).toBe('loop');
    expect(sfr!.allowablePower).toBe(0);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LIMIT_UNREACHABLE')).toBe(true);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_LOOP_LIMITED')).toBe(true);
  }, 120_000);
});

// D-V6-6: the SHIPPING-DEFAULT rig shape (floodVaporH = 0 = adiabatic vapor space) + the two-stage
// redesign. The three field failures were all the zero anchor on a default-vapor / fully-flooded rig;
// the two-stage search never probes at zero, so a sole-source default-vapor rig returns a positive
// loop-bound answer with no NaN. Plus the D-V6-3 coupled-forward path.
describe('coupled two-stage — default-vapor rig + forward honesty (D-V6-6)', () => {
  const soleDie = () => [RIG_SOURCES[0]]; // GPU die only (sumOthers = 0)

  it('sole-source, floodVaporH = 0, level 0.5 (the user rig shape) → a POSITIVE loop bound, no NaN', () => {
    const input = rigInput('GPU die', 358.15, soleDie(), { floodVaporH: 0, floodLevel: 0.5 });
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    // The zero anchor is GONE: a positive allowable, never the false 0 W nor a non-finite-junction bail.
    expect(sfr!.allowablePower).toBeGreaterThan(0);
    expect(Number.isFinite(sfr!.allowablePower!)).toBe(true);
    expect(Number.isFinite(r.Tmax)).toBe(true);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_NOT_CONVERGED')).toBe(false);
    expect(r.warnings.some((w) => w.code === 'FLOODED_TABLE_MISSING')).toBe(false);
    // Stage-1 x is the empirical cascade ceiling (329.45 ± 1 W) — reported on the loop block.
    expect(['loop', 'chf', 'junction']).toContain(sfr!.bindingConstraint);
    expect(sfr!.loop!.capacity).toBeGreaterThan(328);
    expect(sfr!.loop!.capacity).toBeLessThan(331);
    // Turndown floor readout (~2.25 W band): a distinct lower bound, not the same object as capacity.
    expect(sfr!.loop!.turndownFloor).toBeGreaterThan(1);
    expect(sfr!.loop!.turndownFloor).toBeLessThan(6);
    expect(r.provenance?.coupledEngineVersion).toBe('coupled-0.9.0');
  }, 240_000);

  it('fully-flooded (floodLevel = 1.0) + floodVaporH = 0 is the zero-anchor class — no NaN now', () => {
    // The second uncovered axis: at 100% liquid there are NO above-level faces, so the old zero probe
    // was singular even with vapor h. The two-stage search never probes zero flux ⇒ a finite answer.
    const input = rigInput('GPU die', 358.15, soleDie(), { floodVaporH: 0, floodLevel: 1.0 });
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    expect(sfr!.allowablePower).toBeGreaterThan(0);
    expect(Number.isFinite(sfr!.allowablePower!)).toBe(true);
    expect(r.warnings.some((w) => w.code === 'SOLVEFOR_NOT_CONVERGED')).toBe(false);
  }, 240_000);

  it('coupled-FORWARD overload (8 kW, solveFor OFF) → LOOP_CAPACITY_EXCEEDED refusal, ok:false', () => {
    // The 8 kW forward run: the cascade cannot absorb it, so the run REFUSES rather than showing a
    // confident junction temperature. No solveForResult (it is a forward run), no plate field.
    const cranked = RIG_SOURCES.map((s) => (s.label === 'GPU die' ? { ...s, power: 8000 } : s));
    const input = rigInput(null, 0, cranked, { floodVaporH: 0, floodLevel: 0.5 });
    expect(input.solveFor).toBeUndefined();
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    expect(r.ok).toBe(false);
    expect(r.warnings.some((w) => w.code === 'LOOP_CAPACITY_EXCEEDED' && w.severity === 'critical')).toBe(true);
    expect(r.solveForResult).toBeUndefined();
    expect(r.forwardLoop).toBeUndefined(); // the refusal attaches no loop block
    expect(r.provenance?.coupledEngineVersion).toBe('coupled-0.9.0');
  }, 120_000);

  it('coupled-FORWARD feasible (solveFor OFF) → floated pool block + merged cycle envelope warnings', () => {
    // A feasible forward run at a LOW load (a sole 50 W die, well within [turndown ≈2.25, ≈329 W])
    // shows the HONEST floated pool at the imposed load (forwardLoop); at 50 W the cascade low side
    // sits SUBATMOSPHERIC (Pe ≈ 0.73 bar, sweep), and that cycle warning is MERGED into the plate
    // result so the Plate Lab surfaces it (the coupled module merged NOTHING before v0.6).
    // NOTE: the authored rig sums to 400 W, which itself EXCEEDS the ≈329 W cascade capacity — that is
    // exactly why the solve-for finds a loop-limited allowable; a feasible forward needs less load.
    const lowDie = [{ ...RIG_SOURCES[0], power: 50 }];
    const input = rigInput(null, 0, lowDie, { floodVaporH: 0, floodLevel: 0.5 });
    expect(input.solveFor).toBeUndefined();
    const r = runCoupledPlateSim({ input, cycleSpec: cascadeSpec }, props);
    expect(r.ok).toBe(true);
    expect(r.forwardLoop).toBeDefined();
    expect(r.forwardLoop!.poolPressure).toBeGreaterThan(0);
    expect(r.forwardLoop!.cycleConverged).toBe(true);
    expect(r.forwardLoop!.capacity).toBeUndefined(); // forward runs do not run the stage-1 bisection
    // The cascade low side runs subatmospheric at 50 W — a curated cycle warning is merged in.
    expect(r.warnings.some((w) => w.code === 'SUBATMOSPHERIC_EVAP')).toBe(true);
    expect(r.provenance?.coupledEngineVersion).toBe('coupled-0.9.0');
  }, 120_000);
});

// D-V6-1 LOOSE hardening — a determinism regression (found by Lane B on head 9b64a4c). The
// loop-generous R134a rig's loop capacity is a NO_CONVERGENCE boundary, NOT a Pc pin: the cycle
// converges cleanly up to ~4798 W (residual ~3e-8) then degrades to LOOSE_CONVERGENCE by ~4799-4800 W
// (residual ~9e-5..9.4e-4, a hair under OK_RESIDUAL 1e-3). The v0.5 `ok`-only feasibility oracle
// accepted that LOOSE point, so the stage-1 capacity bisection landing — serialized as loop.capacity —
// sat on a CoolProp-guess-state knife-edge and was NOT byte-repeatable across call histories (an
// intermittent double-solve failure). The hardened oracle rejects LOOSE, landing capacity on the sharp
// residual cliff (a true, state-insensitive Newton root, ×30–×900 margins).
describe('coupled two-stage — loop-capacity determinism (D-V6-1 LOOSE hardening)', () => {
  const atLoad = (Q: number) =>
    solveSystem(
      {
        ...SINGLE_GENEROUS_SPEC,
        loops: SINGLE_GENEROUS_SPEC.loops.map((lp, i) =>
          i === 0 ? { ...lp, evaporator: { mode: 'imposedLoad' as const, Q, flooded: true } } : lp,
        ),
      },
      props,
    );

  it('the `ok`-only oracle would accept a LOOSE knife-edge that the hardened oracle rejects', () => {
    const loose = atLoad(4799);
    expect(loose.ok).toBe(true); // `ok` alone (residual < 1e-3) accepts it — the old boundary
    expect(loose.warnings.some((w) => w.code === 'LOOSE_CONVERGENCE')).toBe(true); // but it is LOOSE
    const clean = atLoad(4798);
    expect(clean.warnings.some((w) => w.code === 'LOOSE_CONVERGENCE')).toBe(false); // cleanly converged
  }, 120_000);

  it('the reported loop capacity lands in the CLEAN region and is byte-repeatable', () => {
    const input = rigInput('GPU die', 270, [RIG_SOURCES[0]]); // sole die, junction-bound (loop generous)
    const a = runCoupledPlateSim({ input, cycleSpec: SINGLE_GENEROUS_SPEC }, props);
    const cap = a.solveForResult!.loop!.capacity!;
    expect(cap).toBeGreaterThan(4700);
    expect(cap).toBeLessThan(4799); // strictly below the LOOSE band — the clean cliff (~4798.8 W)
    // The capacity is a cleanly-converged operating point, never the LOOSE knife-edge.
    expect(atLoad(cap).warnings.some((w) => w.code === 'LOOSE_CONVERGENCE')).toBe(false);
    // NOTE-4 (v0.6 review): harden the 2-sample gate against guess-state history sensitivity — force
    // maximally divergent CoolProp state between the repeats (a throwaway solve deep past the boundary
    // AND one just inside the LOOSE band, exactly the guess-caches the intermittent failure rode), then
    // assert a third solve is STILL byte-identical. This is the property the failure violated.
    atLoad(2 * cap);
    atLoad(4799);
    const b = runCoupledPlateSim({ input, cycleSpec: SINGLE_GENEROUS_SPEC }, props);
    atLoad(9600);
    const c = runCoupledPlateSim({ input, cycleSpec: SINGLE_GENEROUS_SPEC }, props);
    expect(JSON.stringify(a.solveForResult)).toBe(JSON.stringify(b.solveForResult));
    expect(JSON.stringify(a.solveForResult)).toBe(JSON.stringify(c.solveForResult));
    // Timeout is LIVENESS only (no assertion rides it): the test needs ~210 s solo on the
    // reference box (measured 2026-07-22: 210.45 s at e9/alpha HEAD, 209.27 s at main d9735fb —
    // the E9 primitive adds ~0.6%), and full-suite worker contention (~2.5× file parallelism)
    // pushes it past the old 300 s budget (~315 s observed, twice). 600 s keeps the gate
    // honest about liveness without ever masking a determinism failure.
  }, 600_000);
});
