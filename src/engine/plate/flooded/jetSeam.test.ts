/**
 * E12 seam gate: the jet-impingement effective-CHF multiplier applied FACE-LOCALLY inside the jet
 * footprint at exactly one place in the flooded post-solve peak walk (flooded/index.ts), driven
 * end-to-end through runPlateSimForward.
 *
 * NATIVE TWIN: native/libs/plate/tests/jet_seam_test.cpp — same rig (the flooded_test box at
 * 60 W on the synthetic TESTFLUID pool), same realized multipliers, same seven groups.
 *
 * What this file exists to pin, beyond "a number changed":
 *   * FOOTPRINT EQUIVALENCE — classifyJetFootprint stamps EXACTLY the columns findLoadedCells
 *     stamps for the same rect, compared against the real placement function rather than
 *     against a re-derivation of its arithmetic.
 *   * FACE LOCALITY — a footprint that misses the peak face leaves chfRatio BIT-IDENTICAL.
 *   * COOPER UNTOUCHED (D-E12-2) — an APPLIED jet leaves the whole temperature field and Tmax
 *     bit-identical; only the ceiling moves. This is the pin that would catch a multiplier that
 *     leaked into the Robin build or the Picard closure.
 *   * DROP SEMANTICS — a hard-dropped credit is bit-identical to no jet at all, everywhere.
 *   * chfEvaluable COMPOSITION (D-V4-8) — an unenforceable Zuber bound stays unenforceable and
 *     takes the jet credit down with it, rather than scaling a bogus number.
 *   * The exact ratio arithmetic — chfRatio scales by 1/M when the peak is inside the footprint.
 *
 * Doctrine: realized-value pins, mutation-verified. The synthetic TESTFLUID pool (the same one
 * flooded.test.ts and solveFor.test.ts use; rhoF 1200, rhoG 10, hfg 2e5, sigma 0.01, Zuber
 * 272336.1436905426 W/m2) makes every number here reproducible by hand.
 */
import { describe, expect, it } from 'vitest';
import type { FloodedJetSpec, FloodedJetTarget, PlateSimInput, SatTable } from '../../types';
import { type ForwardPlateDiagnostics, runPlateSimForward } from '../index';
import { makeBoxMesh } from '../sample';
import { classifyVoids, collectBoundaryFaces, findLoadedCells, type VoxelGrid } from '../voxelize';
import { classifyJetFootprint } from './robin';

const TSAT = 250;
const POOL_P = 3e5;
/**
 * Realized: the jet multiplier for the reference array on the TESTFLUID pool at U_n = 1 m/s
 * (D_n 1 mm, pitch 5 mm, N 9, H 4 mm ⇒ f_arr = 1, no cap).
 */
const M_AT_1MS = 2.3443605927573712;
/** Same array at 2 m/s: the raw correlation gives 3.4003250524289594 and the cap binds. */
const M_RAW_AT_2MS = 3.1936240535782656;
/**
 * The FACE-LOCALITY probe arrays. Under the A-2 area-ratio fix A_r = N·A_n/A_s is evaluated on the
 * CREDITED surface, so aiming "the same array" at a different rect is not a thing that exists any
 * more: a different footprint is a different array and a different multiplier. Each probe
 * therefore carries an array that TILES its own rect exactly (N·pitch² === A_s), which is what
 * makes all four of these specs realizable and their A_r comparable.
 * Native twin: jet_seam_test.cpp M_CORNER / M_HALF / M_DIE.
 */
const M_CORNER = 2.328166911265666; // N 1 at 0.5 m/s on the 5x5 mm corner
const M_HALF = 2.5283470241244306; // N 8 at 1 m/s on the 20x10 mm half-plate
const M_DIE = 2.7267727900510983; // N 4 at 1 m/s on the 10x10 mm die rect

function syntheticTable(overrides?: Partial<SatTable>): SatTable {
  const n = 16;
  const P = new Float64Array(n);
  const pLo = 5e4;
  const pHi = 5e5;
  for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(pLo) + ((Math.log(pHi) - Math.log(pLo)) * i) / (n - 1));
  const c = (v: number) => {
    const a = new Float64Array(n);
    a.fill(v);
    return a;
  };
  return {
    fluid: 'TESTFLUID',
    Pcrit: 4e6,
    Tcrit: 374,
    molarMass: 0.102,
    P,
    Tbubble: c(TSAT),
    Tdew: c(TSAT),
    hF: c(200_000),
    hG: c(400_000),
    rhoF: c(1200),
    rhoG: c(10),
    muF: c(2e-4),
    muG: c(1e-5),
    kF: c(0.09),
    kG: c(0.012),
    cpF: c(1400),
    cpG: c(900),
    sigma: c(0.01),
    ...overrides,
  };
}

/** The flooded/solveFor box: a 10x10 mm die centred on a 20x20x10 mm block, submerged to half. */
function boxInput(): PlateSimInput {
  return {
    mesh: makeBoxMesh([0, 0, 0], [0.04, 0.04, 0.004]),
    voxelSize: 1e-3,
    material: { name: 'copper', k: 390 },
    hCoolant: 0,
    Tcoolant: Number.NaN,
    wettedMode: 'floodedPool',
    floodLevel: 1,
    floodVaporH: 40,
    flooded: { refrigerant: 'TESTFLUID', pressure: POOL_P },
    load: { sources: [{ x: 0.015, y: 0.015, w: 0.01, d: 0.01, power: 60, label: 'die' }] },
  };
}

/**
 * The reference in-envelope array (only the pool's density ratio is off-database, which is a
 * transfer warning, not a drop), aimed at `target`.
 */
function jetSpec(un: number, target: FloodedJetTarget, jets = 16, pitch = 5e-3): FloodedJetSpec {
  return { jets, nozzleDiameter: 1e-3, nozzleVelocity: un, pitch, standoff: 4e-3, target };
}

/** A centered 20x20 mm top patch / a 5x5 mm corner far from the die / the die's own rect. */
const WHOLE_PLATE: FloodedJetTarget = { x: 0.01, y: 0.01, w: 0.02, d: 0.02 };
const CORNER: FloodedJetTarget = { x: 0, y: 0, w: 0.005, d: 0.005 };
const DIE_RECT: FloodedJetTarget = { x: 0.015, y: 0.015, w: 0.01, d: 0.01 };

interface Run {
  result: ReturnType<typeof runPlateSimForward>;
  chf: NonNullable<ForwardPlateDiagnostics['floodedChf']>;
}

/** One forward solve, returning the result together with its stashed CHF diagnostics. */
function run(input: PlateSimInput, table: SatTable = syntheticTable()): Run {
  const diagnostics: ForwardPlateDiagnostics = {};
  const result = runPlateSimForward(input, undefined, table, null, null, diagnostics);
  expect(diagnostics.floodedChf, 'the flooded CHF stash is present on every flooded forward').toBeDefined();
  return { result, chf: diagnostics.floodedChf! };
}

function withJet(jet: FloodedJetSpec, base?: PlateSimInput): PlateSimInput {
  const input = base ? structuredClone(base) : boxInput();
  input.flooded = { ...input.flooded!, jet };
  return input;
}

const hasCode = (r: Run, code: string): boolean => r.result.warnings.some((w) => w.code === code);
const messageOf = (r: Run, code: string): string =>
  r.result.warnings.find((w) => w.code === code)?.message ?? '(absent)';
const fieldsEqual = (a: Run, b: Run): boolean =>
  a.result.T.length === b.result.T.length && Array.from(a.result.T).every((v, i) => Object.is(v, b.result.T[i]));

function expectRel(actual: number, expected: number, rel = 1e-12): void {
  expect(Number.isFinite(actual)).toBe(true);
  expect(Math.abs(actual - expected) / Math.max(Math.abs(expected), 1e-300)).toBeLessThanOrEqual(rel);
}

describe('E12 jet footprint stamping', () => {
  // The claim in robin.ts is that "aim the jet at the die's rect" covers exactly the columns that
  // die loads. It is checked against the REAL findLoadedCells, not a re-derivation of its
  // arithmetic — a copied-but-drifted formula would pass the latter and fail this.
  it('stamps exactly the findLoadedCells columns on the physical +z surface', () => {
    const nx = 8;
    const ny = 8;
    const nz = 3;
    const dx = 1e-3;
    const grid: VoxelGrid = {
      nx,
      ny,
      nz,
      dx,
      origin: [0, 0, 0],
      solid: new Uint8Array(nx * ny * nz).fill(1),
    };
    // One physical top-facing surface face per column.
    const wetted: number[] = [];
    for (let col = 0; col < nx * ny; col++) wetted.push(col + nx * ny * (nz - 1));
    const dir = Array.from({ length: wetted.length }, () => 5);

    const rects: { what: string; rect: FloodedJetTarget; expectedColumns: number }[] = [
      { what: 'die-shaped 3x3 columns', rect: { x: 0.002, y: 0.002, w: 0.003, d: 0.003 }, expectedColumns: 9 },
      { what: 'single column', rect: { x: 0.002, y: 0.002, w: 0.001, d: 0.001 }, expectedColumns: 1 },
      { what: 'whole grid', rect: { x: 0, y: 0, w: 0.008, d: 0.008 }, expectedColumns: 64 },
      // Corners landing EXACTLY on cell centres (x/dx - 0.5 integral) — the only shape where the
      // eps-inclusive rule differs from an eps-exclusive one, on BOTH edges at once. Without this
      // case an inclusive/exclusive drift is invisible (mutation-verified).
      { what: 'cell-centre-aligned corners', rect: { x: 0.0025, y: 0.0025, w: 0.003, d: 0.003 }, expectedColumns: 16 },
      { what: 'off-grid', rect: { x: 0.02, y: 0.02, w: 0.002, d: 0.002 }, expectedColumns: 0 },
    ];
    for (const { what, rect, expectedColumns } of rects) {
      const mask = classifyJetFootprint(nx, ny, dx, wetted, dir, rect);
      const loaded = findLoadedCells(grid, { ...rect, power: 0 });
      const maskCols = new Set<number>();
      for (let f = 0; f < wetted.length; f++) if (mask[f] === 1) maskCols.add(wetted[f] % (nx * ny));
      const loadCols = new Set<number>(loaded.map((c) => c % (nx * ny)));
      expect([...maskCols].sort((a, b) => a - b), what).toEqual([...loadCols].sort((a, b) => a - b));
      expect(maskCols.size, what).toBe(expectedColumns);
      let stamped = 0;
      for (let f = 0; f < wetted.length; f++) stamped += mask[f];
      expect(stamped, what).toBe(expectedColumns);
    }
  });

  it('credits only the top-facing member when one cell owns faces in every direction', () => {
    const wetted = [9, 9, 9, 9, 9, 9];
    const dir = [0, 1, 2, 3, 4, 5];
    const mask = classifyJetFootprint(4, 4, 1e-3, wetted, dir, {
      x: 1e-3,
      y: 2e-3,
      w: 1e-3,
      d: 1e-3,
    });
    // Side/bore walls (0..3) and the underside (4) are not impinged by a top-face jet.
    expect(Array.from(mask)).toEqual([0, 0, 0, 0, 0, 1]);
  });

  // E12ε F3, THE TWIN CHECK — asserted, not assumed. The finding is a NATIVE undefined-behaviour
  // defect: there the four column bounds are cast to int64_t, and a conversion whose truncated
  // value will not fit is UB, so an extreme-but-finite far edge was a hazard. THIS engine cannot
  // have that class — f64 all the way, Math.floor(1e20) is a well-defined 1e20 and the `i1 > nx-1`
  // clamp reduces it — but "cannot" is a claim, so it gets a pin. Both engines must return an
  // EMPTY mask (not a wrong one, not a crash) for every rect the resolver would now hard-drop.
  it('E12ε F3 twin: extreme, infinite and NaN footprint rects stamp nothing and never misbehave', () => {
    const dx = 1e-3;
    const wetted = [0, 1, 2, 3];
    const dir = [5, 5, 5, 5];
    const stampedCount = (t: FloodedJetTarget): number => {
      const m = classifyJetFootprint(4, 4, dx, wetted, dir, t);
      let n = 0;
      for (let f = 0; f < wetted.length; f++) n += m[f];
      return n;
    };
    // The control: a sane rect over the whole 4x4 grid stamps all four columns.
    expect(stampedCount({ x: 0, y: 0, w: 4 * dx, d: 4 * dx })).toBe(4);
    // A rect starting past the grid stamps nothing however extreme its far edge is.
    expect(stampedCount({ x: 1e17, y: 1e17, w: 15e-3, d: 15e-3 })).toBe(0);
    expect(stampedCount({ x: Infinity, y: 0, w: 15e-3, d: 15e-3 })).toBe(0);
    // NaN bounds describe no column at all — empty mask, no exception, no NaN index.
    expect(stampedCount({ x: Number.NaN, y: 0, w: 15e-3, d: 15e-3 })).toBe(0);
    expect(stampedCount({ x: 0, y: 0, w: Number.NaN, d: 15e-3 })).toBe(0);
    // A rect that COVERS the grid with an unindexable far edge clamps to the grid rather than
    // producing a garbage column count. (This is the leg the native cast could not do at all.)
    expect(stampedCount({ x: 0, y: 0, w: 1e17, d: 1e17 })).toBe(4);
  });

  // #56 AC-3, the case the orientation filter alone cannot close (E12δ). A cross-drilled channel
  // is open at both x walls, so classifyVoids marks it VOID_OUTSIDE and `allExceptBase` WETS it —
  // and the solid immediately beneath it presents a canonical `+z` FLOOR. `dir` cannot tell that
  // floor apart from the plate's own top surface; only exposure can. Built on the REAL geometry
  // plumbing (classifyVoids → collectBoundaryFaces), not on hand-written parallel arrays, so the
  // bore faces this asserts about are the ones the engine would actually hand the classifier.
  it('#56 AC-3: an outside-connected BORE floor is never credited — only the column skyline is', () => {
    const nx = 5;
    const ny = 5;
    const nz = 5;
    const dx = 1e-3;
    const solid = new Uint8Array(nx * ny * nz).fill(1);
    const at = (i: number, j: number, k: number): number => i + nx * j + nx * ny * k;
    // A channel through the whole x extent at (j = 2, k = 2) — open at both x walls.
    for (let i = 0; i < nx; i++) solid[at(i, 2, 2)] = 0;
    // A one-cell PIT at the top of column (0,0): that column's skyline is k = 3, not k = 4. Without
    // it, "topmost solid cell" and "the nz−1 layer" would be indistinguishable here (mutation:
    // stamping k === nz−1 instead of the per-column max passes every other assertion below).
    solid[at(0, 0, 4)] = 0;
    const grid: VoxelGrid = { nx, ny, nz, dx, origin: [0, 0, 0], solid };
    const faces = collectBoundaryFaces(grid, classifyVoids(grid), 'allExceptBase');

    // The premise, asserted rather than assumed: the channel IS wetted and DOES present +z floors.
    const upFaces = faces.wetted.filter((_c, f) => faces.dir[f] === 5);
    const boreFloors = upFaces.filter((c) => Math.floor(c / (nx * ny)) === 1);
    expect(boreFloors.length).toBe(nx); // the five k = 1 cells under the channel
    expect(upFaces.length).toBe(nx * ny + nx); // 24 skyline + the pit floor + 5 bore floors
    const wholeGrid: FloodedJetTarget = { x: 0, y: 0, w: nx * dx, d: ny * dx };
    const mask = classifyJetFootprint(nx, ny, dx, faces.wetted, faces.dir, wholeGrid);

    // Exactly one credited face per column — 25, not the 30 an orientation-only predicate stamps.
    let stamped = 0;
    for (let f = 0; f < faces.wetted.length; f++) stamped += mask[f];
    expect(stamped).toBe(nx * ny);
    // ...and per column it is the TOPMOST solid cell's +z face: k = 4 everywhere except the pit
    // column (0,0), where it is k = 3. No bore floor (k = 1) is among them.
    const creditedK = new Map<number, number>();
    for (let f = 0; f < faces.wetted.length; f++) {
      if (mask[f] !== 1) continue;
      const c = faces.wetted[f];
      expect(faces.dir[f]).toBe(5);
      creditedK.set(c % (nx * ny), Math.floor(c / (nx * ny)));
    }
    expect(creditedK.size).toBe(nx * ny);
    expect(creditedK.get(at(0, 0, 0))).toBe(3); // the pit column's skyline dropped by one layer
    for (const [col, k] of creditedK) if (col !== at(0, 0, 0)) expect(k).toBe(4);
  });
});

describe('E12 effective-CHF seam (flooded post-solve peak walk)', () => {
  it('scales chfRatio by exactly 1/M and touches NOTHING else', { timeout: 120_000 }, () => {
    const base = run(boxInput());
    expect(base.result.ok).toBe(true);
    expect(base.chf.evaluable).toBe(true);
    expect(base.chf.jetApplied).toBe(false);
    expect(base.chf.jetMultiplier).toBe(1);
    const ratio0 = base.chf.ratio;
    // Rig sanity band (NOT a physics pin — the incumbent base ratio is already gated by
    // flooded.test.ts/solveFor.test.ts): 60 W on this thin, fully flooded box lands at ~0.451
    // of the Zuber ceiling,
    // i.e. meaningfully loaded but below CHF, which is where a ceiling change is worth measuring.
    expect(ratio0).toBeGreaterThan(0.44);
    expect(ratio0).toBeLessThan(0.46);

    const jet = run(withJet(jetSpec(1.0, WHOLE_PLATE)));
    expect(jet.result.ok).toBe(true);
    expect(jet.chf.jetApplied).toBe(true);
    expectRel(jet.chf.jetMultiplier, M_AT_1MS);
    expect(jet.chf.jetCapped).toBe(false);
    // THE seam arithmetic: every submerged face is inside the footprint, so the peak face's own
    // ceiling is M*qCHF and the ratio scales by exactly 1/M.
    expectRel(jet.chf.ratio, ratio0 / M_AT_1MS);

    // D-E12-2, THE pin that catches a multiplier leaking into the closure: the temperature field
    // and every thermal readout are BIT-IDENTICAL. The jet moves a ceiling, not a solve.
    expect(fieldsEqual(jet, base)).toBe(true);
    expect(Object.is(jet.result.Tmax, base.result.Tmax)).toBe(true);
    expect(Object.is(jet.result.TbaseAvg, base.result.TbaseAvg)).toBe(true);
    expect(Object.is(jet.result.Rjc, base.result.Rjc)).toBe(true);
    expect(Object.is(jet.result.totalPower, base.result.totalPower)).toBe(true);
    // The transfer disclosure fires (this pool's rhoF/rhoG is 120, off-database; and the standing
    // confined→unconfined configuration transfer fires on EVERY applied correlation credit) and no
    // drop did. The message text is byte-pinned against the native twin.
    expect(hasCode(jet, 'JET_CHF_TRANSFER'), messageOf(jet, 'JET_CHF_TRANSFER')).toBe(true);
    // E12ε F2: TWO rows now. `messageOf` returns the first, which is the standing configuration
    // claim; the quantified envelope row follows it and no longer lists configurationTransfer.
    // The full split is pinned in its own case below.
    expect(messageOf(jet, 'JET_CHF_TRANSFER')).toBe(
      'jet CHF: the correlation is fitted on CONFINED jets and this product is an unconfined ' +
        'submerged jet (configurationTransfer) - an UNQUANTIFIED bias, OPTIMISTIC for a ceiling; ' +
        'no numeric range is claimed.',
    );
    expect(hasCode(jet, 'JET_CHF_DROPPED')).toBe(false);
  });

  it('FACE LOCALITY: a footprint that misses the peak leaves chfRatio BIT-IDENTICAL', { timeout: 120_000 }, () => {
    const base = run(boxInput());
    const ratio0 = base.chf.ratio;

    const corner = run(withJet(jetSpec(0.5, CORNER, 1, 5e-3)));
    expect(corner.result.ok).toBe(true);
    // The credit WAS granted — it just landed where the peak is not. `jetApplied` reports the
    // credit, not whether it happened to move the reported scalar.
    expect(corner.chf.jetApplied).toBe(true);
    // NOT "the same number" any more, and that is the A-2 fix showing through: A_r is evaluated on
    // the credited surface, so a 5x5 mm corner with one jet is a DIFFERENT array from a 20x20 mm
    // plate with sixteen. What face locality pins is that a footprint missing the peak family
    // leaves chfRatio bit-identical WHATEVER its multiplier — the stronger claim.
    expectRel(corner.chf.jetMultiplier, M_CORNER);
    expect(corner.chf.jetMultiplier).toBeGreaterThan(2.0); // not a small-number accident
    expect(Object.is(corner.chf.ratio, ratio0)).toBe(true);

    // A PARTIAL footprint that leaves any near-peak face uncovered changes NOTHING, because
    // chfRatio is a MAX over faces and an uncovered face keeps its 1x ceiling. Half the plate on a
    // symmetric rig leaves the mirror-image peak on the +y wall uncovered, so the reported ceiling
    // is still set by that face. This is the honest semantics of a region-local credit, and it is
    // pinned rather than left as a comment.
    const half = run(withJet(jetSpec(1.0, { x: 0, y: 0, w: 0.02, d: 0.01 }, 8, 5e-3)));
    expect(half.chf.jetApplied).toBe(true);
    expectRel(half.chf.jetMultiplier, M_HALF);
    expect(Object.is(half.chf.ratio, ratio0)).toBe(true);

    // A footprint aimed at the DIE's own rect reaches part of the governing top-face family. The
    // reported max moves down, but an uncovered neighbouring face takes over before the ideal
    // whole-family 1/M scaling is reached.
    const die = run(withJet(jetSpec(1.0, DIE_RECT, 4, 5e-3)));
    expectRel(die.chf.jetMultiplier, M_DIE);
    expect(die.chf.ratio).toBeLessThan(ratio0);
    expect(die.chf.ratio).toBeGreaterThan(ratio0 / M_DIE);
  });

  // A-2(ii) through the seam: a 3x3 array of 1 mm bores on a 5 mm pitch needs an 11 mm outer-bore
  // envelope. A 10 mm-wide target admits the centre span but not the terminal half-bores, so this
  // is the exact case the old span-only gate accepted. A hard drop must remain bit-identical to no
  // jet at all end-to-end.
  it('A-2: an array that does not FIT its footprint is a hard drop, bit-for-bit', { timeout: 120_000 }, () => {
    const base = run(boxInput());
    const bad = run(withJet(jetSpec(1.0, { x: 0, y: 0, w: 0.01, d: 0.02 }, 9, 5e-3)));
    expect(bad.result.ok).toBe(true);
    expect(bad.chf.jetApplied).toBe(false);
    expect(bad.chf.jetMultiplier).toBe(1);
    expect(Object.is(bad.chf.ratio, base.chf.ratio)).toBe(true);
    expect(fieldsEqual(bad, base)).toBe(true);
    expect(hasCode(bad, 'JET_CHF_DROPPED')).toBe(true);
    expect(messageOf(bad, 'JET_CHF_DROPPED')).toBe(
      'jet CHF: no jet credit applied (footprintSpan) - the effective ceiling stays at the ' +
        'Zuber value everywhere.',
    );
  });

  it('DROP semantics: the 30 mm pool gate reproduces the no-jet run bit-for-bit', { timeout: 120_000 }, () => {
    const base = run(boxInput());
    const dead = { ...jetSpec(1.0, WHOLE_PLATE), standoff: 30e-3 }; // past min(30 mm, 25·D_n)
    const r = run(withJet(dead));
    expect(r.result.ok).toBe(true);
    expect(r.chf.jetApplied).toBe(false);
    expect(r.chf.jetMultiplier).toBe(1);
    expect(Object.is(r.chf.ratio, base.chf.ratio)).toBe(true);
    expect(fieldsEqual(r, base)).toBe(true);
    expect(hasCode(r, 'JET_CHF_DROPPED')).toBe(true);
    expect(messageOf(r, 'JET_CHF_DROPPED')).toBe(
      'jet CHF: no jet credit applied (standoffPoolLimit) - the effective ceiling stays at the ' +
        'Zuber value everywhere.',
    );
    expect(r.result.warnings.find((w) => w.code === 'JET_CHF_DROPPED')?.severity).toBe('warning');
    // A withdrawn credit must not also advertise a transfer or a cap.
    expect(hasCode(r, 'JET_CHF_TRANSFER')).toBe(false);
    expect(hasCode(r, 'JET_CHF_CAPPED')).toBe(false);
  });

  // --- E12γ (R1): an UNRESOLVED from-cycle drive, through the real seam ------------------------
  // A plate-LOCAL solve has no cycle, so a from-cycle drive can never be resolved here. The whole
  // point of the backstop is that this failure is LOUD and SPECIFIC rather than a jet that quietly
  // does nothing: the user asked for a credit, did not get one, and is told which of the two
  // possible reasons applies. Pinned at the seam (not just in the unit suite) because the seam is
  // what decides whether the ceiling actually moved.
  // Native twin: jet_seam_test.cpp fromCycleUnresolvedThroughTheSeam().
  it('E12γ: an unresolved fromCycle drive reproduces the no-jet run bit-for-bit, and says why', { timeout: 120_000 }, () => {
    const base = run(boxInput());
    const cyc: FloodedJetSpec = {
      ...jetSpec(1.0, WHOLE_PLATE, 1, 20e-3),
      nozzleVelocity: undefined,
      fromCycle: true,
      circulationRatio: 3.0, // carried, and just as unresolvable
    };
    const r = run(withJet(cyc));

    expect(r.result.ok).toBe(true);
    expect(r.chf.jetApplied).toBe(false); // the credit is WITHDRAWN
    expect(r.chf.jetMultiplier).toBe(1);
    // The strongest statement available: the ceiling did not move AT ALL. An unresolved drive that
    // silently guessed a flow would move these bits.
    expect(Object.is(r.chf.ratio, base.chf.ratio)).toBe(true);
    expect(fieldsEqual(r, base)).toBe(true);
    expect(hasCode(r, 'JET_CHF_DROPPED')).toBe(true);
    // The message names fromCycleUnresolved — NOT the generic specInvalid — byte for byte, and the
    // spelling inside the parentheses is the native toString(JetChfReason) spelling.
    expect(messageOf(r, 'JET_CHF_DROPPED')).toBe(
      'jet CHF: no jet credit applied (fromCycleUnresolved) - the effective ceiling stays at the ' +
        'Zuber value everywhere.',
    );
    expect(messageOf(r, 'JET_CHF_DROPPED')).not.toContain('specInvalid');
    expect(r.result.warnings.find((w) => w.code === 'JET_CHF_DROPPED')?.severity).toBe('warning');
    expect(hasCode(r, 'JET_CHF_TRANSFER')).toBe(false);
    expect(hasCode(r, 'JET_CHF_CAPPED')).toBe(false);
    // The coupled layer's disclosure belongs to the coupled layer: a plate-local run must not
    // pretend a resolution happened.
    expect(hasCode(r, 'JET_FLOW_FROM_CYCLE')).toBe(false);
  });

  it('chfEvaluable COMPOSITION (D-V4-8): no sigma ⇒ no bound AND no jet credit', { timeout: 120_000 }, () => {
    const noSigma = syntheticTable();
    noSigma.sigma.fill(Number.NaN); // Zuber CHF → non-finite

    const base = run(boxInput(), noSigma);
    expect(base.result.ok).toBe(true);
    expect(base.chf.evaluable).toBe(false);
    expect(base.chf.ratio).toBe(0);

    const r = run(withJet(jetSpec(1.0, WHOLE_PLATE)), noSigma);
    expect(r.result.ok).toBe(true);
    // An unenforceable bound stays unenforceable AND takes the jet credit with it — there is no
    // state in which a jet-scaled bogus ceiling could be enforced.
    expect(r.chf.evaluable).toBe(false);
    expect(r.chf.ratio).toBe(0);
    expect(r.chf.jetApplied).toBe(false);
    expect(r.chf.jetMultiplier).toBe(1);
    expect(hasCode(r, 'JET_CHF_DROPPED')).toBe(true);
    expect(messageOf(r, 'JET_CHF_DROPPED')).toContain('zuberUnavailable');
    expect(fieldsEqual(r, base)).toBe(true);
  });

  it('the cap and the escape hatch, through the seam', { timeout: 120_000 }, () => {
    const base = run(boxInput());
    const ratio0 = base.chf.ratio;

    // Cap: at 2 m/s the raw correlation gives 3.1936240535782656 and the 3.0 cap binds.
    const capped = run(withJet(jetSpec(2.0, WHOLE_PLATE)));
    expect(capped.chf.jetCapped).toBe(true);
    expect(capped.chf.jetMultiplier).toBe(3.0);
    expectRel(capped.chf.ratio, ratio0 / 3.0);
    expect(hasCode(capped, 'JET_CHF_CAPPED')).toBe(true);
    // The message must quote BOTH the cap and the correlation value it replaced, so a reader can
    // never mistake the printed ceiling for the correlation's own answer.
    const capMsg = messageOf(capped, 'JET_CHF_CAPPED');
    expect(capMsg).toContain('3.00x cap');
    expect(capMsg).toContain('3.19x');
    expect(capMsg).toBe(
      'jet CHF: multiplier clamped to the 3.00x cap (correlation gave 3.19x) - the ceiling claim ' +
        'is the cap, not the correlation value.',
    );
    expect(M_RAW_AT_2MS.toFixed(2)).toBe('3.19'); // the realized raw value the message quotes

    // Escape hatch: the labeled override, through the same seam.
    const over = run(withJet({ ...jetSpec(1.0, WHOLE_PLATE), chfMultiplier: 2.0 }));
    expect(over.chf.jetApplied).toBe(true);
    expect(over.chf.jetMultiplier).toBe(2.0);
    expectRel(over.chf.ratio, ratio0 / 2.0);
    expect(hasCode(over, 'JET_CHF_OVERRIDE')).toBe(true);
    expect(messageOf(over, 'JET_CHF_OVERRIDE')).toBe(
      'jet CHF: explicit chfMultiplier override 2.00x in force - the correlation was not evaluated.',
    );
    // The correlation was bypassed, so no transfer disclosure is manufactured for it — including
    // the standing configuration transfer (A-1): nothing was transferred from the confined database.
    expect(hasCode(over, 'JET_CHF_TRANSFER')).toBe(false);
    expect(fieldsEqual(over, base)).toBe(true);

    // C-3: THE OVERRIDE-ABOVE-CAP PATH. Reachable, and until this remediation it emitted two
    // mutually contradictory sentences — "override 3.00x in force" (the CLAMPED value, mislabelled
    // as the user's) next to "correlation gave 7.00x" (a correlation that was never evaluated).
    // Neither engine's suite exercised this path at all.
    const over7 = run(withJet({ ...jetSpec(1.0, WHOLE_PLATE), chfMultiplier: 7.0 }));
    expect(over7.chf.jetApplied).toBe(true);
    expect(over7.chf.jetMultiplier).toBe(3.0);
    expect(over7.chf.jetCapped).toBe(true);
    expect(messageOf(over7, 'JET_CHF_OVERRIDE')).toBe(
      'jet CHF: explicit chfMultiplier override 7.00x in force - the correlation was not evaluated.',
    );
    expect(messageOf(over7, 'JET_CHF_CAPPED')).toBe(
      'jet CHF: explicit chfMultiplier override 7.00x clamped to the 3.00x cap - the ceiling ' +
        'claim is the cap, not the authored value.',
    );
    expect(messageOf(over7, 'JET_CHF_CAPPED')).not.toContain('correlation');
    expectRel(over7.chf.ratio, ratio0 / 3.0);

    // A-4: the FLOOR's mirror of the same disclosure, on the override path...
    const overWeak = run(withJet({ ...jetSpec(1.0, WHOLE_PLATE), chfMultiplier: 0.8 }));
    expect(overWeak.chf.jetApplied).toBe(true);
    expect(overWeak.chf.jetMultiplier).toBe(1.0);
    expect(overWeak.chf.jetFloored).toBe(true);
    expect(messageOf(overWeak, 'JET_CHF_FLOORED')).toBe(
      'jet CHF: explicit chfMultiplier override 0.80x floored to 1.00x - a jet never lowers the ' +
        'ceiling, so the claim is the plain Zuber value.',
    );
    expect(Object.is(overWeak.chf.ratio, ratio0)).toBe(true);
    expect(hasCode(overWeak, 'JET_CHF_DROPPED')).toBe(false); // floored is APPLIED, not dropped

    // ...and on the CORRELATION path, where a legal-but-weak array floors, warns, and leaves the
    // ceiling exactly where no jet would have.
    const faint = run(
      withJet({
        ...jetSpec(0.125, WHOLE_PLATE, 1, 20e-3),
        nozzleDiameter: 0.4e-3,
        standoff: 2e-3,
      }),
    );
    expect(faint.chf.jetApplied).toBe(true);
    expect(faint.chf.jetFloored).toBe(true);
    expect(faint.chf.jetMultiplier).toBe(1.0);
    expect(messageOf(faint, 'JET_CHF_FLOORED')).toContain('correlation gave');
    expect(Object.is(faint.chf.ratio, ratio0)).toBe(true);
  });

  // E12ε F2: THE CONFIGURATION TRANSFER IS ITS OWN, UNQUANTIFIED ROW. The confined→unconfined
  // transfer has NO magnitude anywhere in the model ([P2] §2.1 gives a DIRECTION and no number).
  // Folding it into the same sentence as the numeric-envelope transfers lent it the "+/-30-50%"
  // band, which is the FITTED-DATABASE transfer figure and says nothing about confinement. The two
  // claims differ in KIND and get separate rows. Native twin: jet_seam_test.cpp
  // configurationTransferIsItsOwnRow.
  it('JET_CHF_TRANSFER: the standing configuration claim is a SEPARATE, number-free row', { timeout: 120_000 }, () => {
    const jet = run(withJet(jetSpec(1.0, WHOLE_PLATE)));
    expect(jet.chf.jetApplied).toBe(true);
    const rows = jet.result.warnings.filter((w) => w.code === 'JET_CHF_TRANSFER').map((w) => w.message);
    expect(rows.length, rows.join(' | ')).toBe(2);

    // Row 1 — the STANDING configuration transfer: names the reason, states the direction, quotes
    // NO numeric range at all. Byte-identical to the native factory.
    expect(rows[0]).toBe(
      'jet CHF: the correlation is fitted on CONFINED jets and this product is an unconfined ' +
        'submerged jet (configurationTransfer) - an UNQUANTIFIED bias, OPTIMISTIC for a ceiling; ' +
        'no numeric range is claimed.',
    );
    expect(rows[0]).not.toContain('%');
    expect(rows[0]).not.toContain('30-50');
    expect(rows[0]).not.toContain('25-45');

    // Row 2 — the QUANTIFIED envelope transfers: text byte-unchanged, minus the reason that never
    // belonged in it.
    expect(rows[1]).toBe(
      'jet CHF: correlation transfer outside the fitted database (densityRatioTransfer) - the ' +
        'jet-informed ceiling carries +/-30-50% uncertainty.',
    );
    expect(rows[1]).not.toContain('configurationTransfer');
  });

  // E12ε F4: THE MARGIN SENTENCE IS KEYED ON THE EFFECTIVE STATE. A FLOORED credit is `applied`
  // with M = 1.00, so the effective ceiling inside the footprint IS the plain Zuber ceiling.
  // Printing "of the jet-informed CHF ceiling (up to 1.00x Zuber inside the footprint)" dresses
  // the plain pool limit up as a jet result and quotes a multiplier that bought nothing.
  // The rig is LOADED to 250 W so the margin warning actually fires — without that every
  // assertion about its text is vacuous. Native twin: jet_seam_test.cpp
  // flooredMarginUsesTheEffectiveState.
  it('FLOODED_CHF_MARGIN: a FLOORED credit prints the plain-Zuber sentence, not a 1.00x jet one', { timeout: 240_000 }, () => {
    const loaded = boxInput();
    loaded.load.sources[0].power = 250;
    const base = run(loaded);
    const baseMsg = messageOf(base, 'FLOODED_CHF_MARGIN');
    expect(baseMsg, 'the jet-absent rig really does warn (non-vacuous)').not.toBe('(absent)');

    // (a) OVERRIDE path: an authored 0.80x is floored to 1.00x.
    const ov = run(withJet({ ...jetSpec(1.0, WHOLE_PLATE), chfMultiplier: 0.8 }, loaded));
    expect(ov.chf.jetApplied).toBe(true);
    expect(ov.chf.jetFloored).toBe(true);
    expect(ov.chf.jetMultiplier).toBe(1.0);
    const ovMsg = messageOf(ov, 'FLOODED_CHF_MARGIN');
    expect(ovMsg).toBe(baseMsg);
    expect(ovMsg).not.toContain('jet-informed');
    expect(ovMsg).not.toContain('up to 1.00x');
    // The floor is still DISCLOSED — the wording change hides nothing.
    expect(hasCode(ov, 'JET_CHF_FLOORED')).toBe(true);

    // (b) CORRELATION path: an in-envelope weak array floors on its own.
    const faint = run(
      withJet(
        { ...jetSpec(0.125, WHOLE_PLATE, 1, 20e-3), nozzleDiameter: 0.4e-3, standoff: 2e-3 },
        loaded,
      ),
    );
    expect(faint.chf.jetApplied).toBe(true);
    expect(faint.chf.jetFloored).toBe(true);
    expect(messageOf(faint, 'FLOODED_CHF_MARGIN')).toBe(baseMsg);
    expect(hasCode(faint, 'JET_CHF_FLOORED')).toBe(true);

    // (c) CONTROL — an UNfloored applied credit still gets the jet wording. The fix keys on the
    // effective state, it does not delete the jet arm.
    const live = run(withJet(jetSpec(2.0, WHOLE_PLATE), loaded)); // the cap binds: M = 3.00
    expect(live.chf.jetMultiplier).toBe(3.0);
    expect(live.chf.jetFloored).toBe(false);
    expect(messageOf(live, 'FLOODED_CHF_MARGIN')).toContain(
      '% of the jet-informed CHF ceiling (up to 3.00x Zuber inside the footprint)',
    );
  });

  // B-1/C-1: THE MARGIN SENTENCE NAMES THE DENOMINATOR IT ACTUALLY USED. The one string a user
  // reads said "% of Zuber CHF" while the number underneath it was a fraction of a ceiling up to
  // 3x Zuber — on the capped golden it printed 92.22 % for a rig sitting at 276.7 % of the plain
  // pool limit. The rig here is loaded to 250 W so the 0.7 warn threshold is crossed on BOTH the
  // jet-absent run and the (3x-credited) jet run, the only condition under which the two sentences
  // can be compared at all.
  it('FLOODED_CHF_MARGIN names the effective ceiling under a jet, and is byte-frozen without one', { timeout: 120_000 }, () => {
    const loaded = boxInput();
    loaded.load.sources[0].power = 250;
    const base = run(loaded);
    const baseMsg = messageOf(base, 'FLOODED_CHF_MARGIN');
    // THE BYTE-FROZEN ARM. 9 committed jet-absent goldens carry this text.
    expect(baseMsg).toContain(
      '% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)',
    );

    const jet = run(withJet(jetSpec(2.0, WHOLE_PLATE), loaded)); // the cap binds: M = 3.00
    expect(jet.chf.jetCapped).toBe(true);
    expect(jet.chf.jetMultiplier).toBe(3.0);
    const jetMsg = messageOf(jet, 'FLOODED_CHF_MARGIN');
    expect(jetMsg).toContain('% of the jet-informed CHF ceiling');
    expect(jetMsg).toContain('up to 3.00x Zuber inside the footprint');
    expect(jetMsg).not.toContain('of Zuber CHF');
    expect(jetMsg).toContain('fin-tip dryout risk (threshold check, not a prediction)');
    // A DROPPED credit falls back to the byte-frozen arm — `applied`, not "a jet was authored",
    // is what switches the wording.
    const dead = run(withJet({ ...jetSpec(1.0, WHOLE_PLATE), standoff: 30e-3 }, loaded));
    expect(messageOf(dead, 'FLOODED_CHF_MARGIN')).toBe(baseMsg);
  });

  it('hard-drops wholly off-plate and edge-touch-only targets', { timeout: 120_000 }, () => {
    const base = run(boxInput());
    const emptyTargets: FloodedJetTarget[] = [
      { x: 0.5, y: 0.5, w: 0.01, d: 0.01 },
      { x: -0.01, y: 0, w: 0.01, d: 0.001 },
    ];
    for (const target of emptyTargets) {
      const off = run(withJet({ ...jetSpec(1.0, target, 1, 5e-3), chfMultiplier: 2 }));
      expect(off.result.ok).toBe(true);
      expect(off.chf.jetApplied).toBe(false);
      expect(off.chf.jetMultiplier).toBe(1);
      expect(Object.is(off.chf.ratio, base.chf.ratio)).toBe(true);
      expect(fieldsEqual(off, base)).toBe(true);
      expect(messageOf(off, 'JET_CHF_DROPPED')).toContain('targetNoOverlap');
      expect(hasCode(off, 'JET_CHF_TRANSFER')).toBe(false);
      expect(hasCode(off, 'JET_CHF_OVERRIDE')).toBe(false);
      expect(hasCode(off, 'JET_CHF_CAPPED')).toBe(false);
    }

    // Move the same edge inward just enough to include the first cell centre: it is not empty.
    const touchingCell = run(
      withJet({
        ...jetSpec(1.0, { x: -0.01, y: 0, w: 0.0105, d: 0.001 }, 1, 5e-3),
        chfMultiplier: 2,
      }),
    );
    expect(touchingCell.chf.jetApplied).toBe(true);
  });

  // E12δ (#57) — THE PARTIALLY-FLOODED ARM, and the coverage the re-authoring to floodLevel 1 lost.
  // The seam credits `footprint ∧ submerged`; the guard used to test `footprint` alone. On a solid
  // plate every `+z` face lives in the top layer, so at ANY floodLevel < 1 the eligible set is
  // EMPTY and the credit is structurally impossible — yet the run reported `applied` with a full
  // transfer/cap/override advisory surface and a UI ceiling nothing received. This rig is the one
  // that state: a 4 mm plate at floodLevel 0.8 puts the liquid line at 3.2 mm and the `+z` cell
  // centres at 3.5 mm. With floodLevel 1 everywhere else in this suite, nothing else pins it.
  it('E12δ: a jet on DRY +z faces is a hard drop, not a silent no-op', { timeout: 120_000 }, () => {
    const dryBase = boxInput();
    dryBase.floodLevel = 0.8;
    const base = run(dryBase);
    expect(base.result.ok).toBe(true);
    expect(base.chf.jetApplied).toBe(false);

    // The SAME spec that applies at floodLevel 1 (the first case in this describe): non-empty
    // footprint, in-envelope array, an override on top so the drop cannot be blamed on the
    // correlation. Nothing about the jet changed — only the liquid line.
    const dry = run(withJet({ ...jetSpec(1.0, WHOLE_PLATE), chfMultiplier: 2 }, dryBase));
    expect(dry.result.ok).toBe(true);
    expect(dry.chf.jetApplied).toBe(false);
    expect(dry.chf.jetMultiplier).toBe(1);
    expect(dry.chf.jetCapped).toBe(false);
    expect(dry.chf.jetFloored).toBe(false);
    expect(Object.is(dry.chf.ratio, base.chf.ratio)).toBe(true);
    expect(fieldsEqual(dry, base)).toBe(true);
    expect(messageOf(dry, 'JET_CHF_DROPPED')).toBe(
      'jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling stays at the ' +
        'Zuber value everywhere.',
    );
    // NOT ONE applied-credit advisory survives the withdrawal — the whole point of #57.
    expect(hasCode(dry, 'JET_CHF_TRANSFER')).toBe(false);
    expect(hasCode(dry, 'JET_CHF_OVERRIDE')).toBe(false);
    expect(hasCode(dry, 'JET_CHF_CAPPED')).toBe(false);
    expect(hasCode(dry, 'JET_CHF_FLOORED')).toBe(false);

    // THE DISCRIMINATOR. The footprint is NOT what changed: raise the level to 1 and the identical
    // spec on the identical mesh applies at its full override multiplier. A guard that tested the
    // footprint alone would pass every assertion above with `applied` still true, so this pair is
    // what makes the eligible-set intersection a tested rule rather than an accident of geometry.
    const wet = run(withJet({ ...jetSpec(1.0, WHOLE_PLATE), chfMultiplier: 2 }));
    expect(wet.chf.jetApplied).toBe(true);
    expect(wet.chf.jetMultiplier).toBe(2);
    expect(hasCode(wet, 'JET_CHF_DROPPED')).toBe(false);

    // A PARTIAL level that still submerges the top layer keeps the credit: the rule is the liquid
    // line against the +z cell CENTRES (3.5 mm here), not "floodLevel must be exactly 1".
    const nearlyFull = boxInput();
    nearlyFull.floodLevel = 0.9; // zLevel 3.6 mm > 3.5 mm ⇒ the +z faces are submerged
    const partial = run(withJet({ ...jetSpec(1.0, WHOLE_PLATE), chfMultiplier: 2 }, nearlyFull));
    expect(partial.chf.jetApplied).toBe(true);
    expect(partial.chf.jetMultiplier).toBe(2);
    expect(hasCode(partial, 'JET_CHF_DROPPED')).toBe(false);
  });
});

