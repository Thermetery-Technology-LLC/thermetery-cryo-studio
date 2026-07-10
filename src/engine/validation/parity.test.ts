/**
 * M10.1 — parity-gate self-tests (design §1.4/§1.5).
 *
 * Feeds perturbed copies of a baseline result to checkPlateParity /
 * checkCycleParity and asserts each gate trips at EXACTLY its documented
 * threshold: a perturbation at the threshold passes, one just past it fails,
 * and no other gate is disturbed. This is the executable contract the native
 * ctest harness must satisfy against the same fixtures.
 */
import { describe, expect, it } from 'vitest';
import type {
  ChannelResult,
  LoopResult,
  PlateSimResult,
  SimWarning,
  SystemResult,
} from '../types';
import {
  checkCycleParity,
  checkPlateParity,
  CYCLE_NATIVE_GATES,
  NATIVE_GATES,
  normalizeWarningCodes,
} from './parity';

// ---------------------------------------------------------------------------
// Minimal result builders (only the fields the gates read)
// ---------------------------------------------------------------------------

function makeChannel(id: number, over: Partial<ChannelResult> = {}): ChannelResult {
  return {
    id,
    cellCount: 100,
    length: 0.056,
    volume: 1e-6,
    avgHydraulicDiameter: 0.004,
    mdot: 0.001,
    dP: 500,
    exitQuality: 0.5,
    exitSuperheat: 0,
    dryout: false,
    dryoutS: null,
    dryoutMarginK: 5,
    hMean: 3000,
    charge: 1e-4,
    s: new Float64Array([0]),
    h: new Float64Array([3000]),
    x: new Float64Array([0.5]),
    P: new Float64Array([3e5]),
    Tf: new Float64Array([250]),
    qpp: new Float64Array([1e4]),
    ...over,
  };
}

function makePlate(over: Partial<PlateSimResult> = {}): PlateSimResult {
  return {
    ok: true,
    grid: { nx: 2, ny: 1, nz: 1, dx: 0.001, origin: [0, 0, 0] },
    solid: new Uint8Array([1, 0]),
    T: new Float32Array([300, NaN]), // one solid cell + one void
    Tmax: 300,
    TmaxLocation: [0, 0, 0],
    TbaseAvg: 295,
    Rjc: 0.05,
    totalPower: 200,
    wettedArea: 1e-3,
    energyBalance: { Qin: 200, Qout: 200, relError: 0 },
    iterations: 10,
    residual: 1e-8,
    warnings: [],
    channels: {
      channels: [makeChannel(0), makeChannel(1)],
      nBins: 1,
      totalDP: 500,
      mixedExitEnthalpy: 3e5,
      mixedExitSuperheat: 0,
      duty: 200,
      outerIterations: 5,
      converged: true,
      channelId: new Int32Array([0, -1]),
      sBin: new Int16Array([0, -1]),
    },
    ...over,
  };
}

function makeLoop(over: Partial<LoopResult> = {}): LoopResult {
  return {
    loopId: 'L',
    refrigerant: 'R134a',
    Pe: 2e5,
    Pc: 1e6,
    Te: 266,
    Tc: 316,
    massFlow: 0.01,
    Qevap: 2000,
    Qcond: 2500,
    Wcomp: 500,
    COP: 4,
    pressureRatio: 5,
    dischargeT: 340,
    suctionSuperheat: 6,
    subcooling: 3,
    statePoints: [],
    warnings: [],
    ...over,
  };
}

function makeSystem(over: Partial<SystemResult> = {}): SystemResult {
  return {
    ok: true,
    loops: [makeLoop()],
    netCapacity: 2000,
    systemCOP: 4,
    iterations: 3,
    residual: 1e-8,
    warnings: [],
    ...over,
  };
}

/** Clone a plate result, deep enough for independent typed-array edits. */
function clonePlate(p: PlateSimResult): PlateSimResult {
  return {
    ...p,
    T: new Float32Array(p.T),
    Rjc: p.Rjc,
    channels: p.channels
      ? { ...p.channels, channels: p.channels.channels.map((c) => makeChannel(c.id, c)) }
      : undefined,
  };
}

function gate(report: { gates: { gate: string; pass: boolean; worst: number }[] }, name: string) {
  const g = report.gates.find((x) => x.gate === name);
  if (!g) throw new Error(`gate '${name}' not in report`);
  return g;
}

// ---------------------------------------------------------------------------
// Warning normalization
// ---------------------------------------------------------------------------

describe('normalizeWarningCodes', () => {
  it('sorts, de-duplicates, and drops severity/message', () => {
    const w: SimWarning[] = [
      { code: 'B', severity: 'warning', message: 'b1' },
      { code: 'A', severity: 'info', message: 'a' },
      { code: 'B', severity: 'critical', message: 'b2' },
    ];
    expect(normalizeWarningCodes(w)).toEqual(['A', 'B']);
  });
});

// ---------------------------------------------------------------------------
// Plate gates
// ---------------------------------------------------------------------------

describe('checkPlateParity gate thresholds', () => {
  const base = makePlate();

  it('identical results pass every gate', () => {
    const r = checkPlateParity(base, clonePlate(base), NATIVE_GATES);
    expect(r.pass).toBe(true);
  });

  it('dTmaxK gate boundary (f32 T; void cells skipped)', () => {
    // T is a Float32Array, so an exact 1e-3 delta is not representable; use a
    // delta safely inside the gate and one safely outside so the boundary
    // behavior (<=) is unambiguous under f32 rounding.
    const inside = clonePlate(base);
    inside.T[0] = 300 + NATIVE_GATES.dTmaxK * 0.9;
    expect(checkPlateParity(base, inside, NATIVE_GATES).pass).toBe(true);

    const over = clonePlate(base);
    over.T[0] = 300 + NATIVE_GATES.dTmaxK * 1.1;
    const r = checkPlateParity(base, over, NATIVE_GATES);
    expect(r.pass).toBe(false);
    expect(gate(r, 'dTmaxK').pass).toBe(false);
    // Void cell (index 1, NaN) never contributes: worst comes from the solid cell.
    expect(gate(r, 'dTmaxK').worst).toBeGreaterThan(NATIVE_GATES.dTmaxK);
    expect(gate(r, 'dTmaxK').worst).toBeLessThan(NATIVE_GATES.dTmaxK * 1.2);
  });

  it('rjc gate boundary (relative tolerance)', () => {
    // relErr = |a-b|/max(|a|,|b|). Stay safely inside/outside the boundary.
    const inside = clonePlate(base);
    inside.Rjc = base.Rjc * (1 + NATIVE_GATES.rjcRelTol * 0.9);
    expect(gate(checkPlateParity(base, inside, NATIVE_GATES), 'rjc').pass).toBe(true);

    const over = clonePlate(base);
    over.Rjc = base.Rjc * (1 + 2 * NATIVE_GATES.rjcRelTol);
    const r = checkPlateParity(base, over, NATIVE_GATES);
    expect(gate(r, 'rjc').pass).toBe(false);
  });

  it('per-channel mdot trips at the relative tolerance, isolated to that gate', () => {
    const over = clonePlate(base);
    over.channels!.channels[0].mdot = base.channels!.channels[0].mdot * (1 + 2 * NATIVE_GATES.mdotRelTol);
    const r = checkPlateParity(base, over, NATIVE_GATES);
    expect(r.pass).toBe(false);
    expect(gate(r, 'mdot').pass).toBe(false);
    // Temperature / Rjc / xOut / flags unaffected.
    expect(gate(r, 'dTmaxK').pass).toBe(true);
    expect(gate(r, 'rjc').pass).toBe(true);
    expect(gate(r, 'xOut').pass).toBe(true);
    expect(gate(r, 'flags').pass).toBe(true);
  });

  it('exit-quality trips at the absolute tolerance', () => {
    const over = clonePlate(base);
    over.channels!.channels[1].exitQuality = (base.channels!.channels[1].exitQuality as number) + NATIVE_GATES.xOutAbsTol * 1.5;
    const r = checkPlateParity(base, over, NATIVE_GATES);
    expect(gate(r, 'xOut').pass).toBe(false);
    expect(gate(r, 'mdot').pass).toBe(true);
  });

  it('dryout-flag mismatch fails when both sides are clear of the margin', () => {
    const flipped = clonePlate(base);
    // Flip the flag AND move the margin well away from the escape band so the
    // mismatch is real, not a near-boundary flake.
    flipped.channels!.channels[0].dryout = true;
    flipped.channels!.channels[0].dryoutMarginK = 5; // >> marginEscapeK
    base.channels!.channels[0].dryoutMarginK = 5;
    const r = checkPlateParity(base, flipped, NATIVE_GATES);
    expect(gate(r, 'flags').pass).toBe(false);
  });

  it('dryout-flag mismatch is EXCUSED inside the margin escape', () => {
    const near = clonePlate(base);
    near.channels!.channels[0].dryout = true;
    near.channels!.channels[0].dryoutMarginK = 0.1; // < marginEscapeK (0.5)
    const r = checkPlateParity(base, near, NATIVE_GATES);
    expect(gate(r, 'flags').pass).toBe(true);
    expect(r.pass).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// Plate contactSources gate (E5/α)
// ---------------------------------------------------------------------------

describe('checkPlateParity — contactSources', () => {
  const entry = () => ({
    label: 'GPU die',
    TbaseAvg: 295,
    appliedPower: 340,
    contactResistance: 20,
    junctionTemp: 302.93,
  });
  const withCs = () => makePlate({ contactSources: [entry()] });

  it('absent on both sides emits no contactSources gate', () => {
    const r = checkPlateParity(makePlate(), clonePlate(makePlate()), NATIVE_GATES);
    expect(r.gates.find((x) => x.gate === 'contactSources')).toBeUndefined();
    expect(r.pass).toBe(true);
  });

  it('identical entries pass; junctionTemp drift trips at dTmaxK', () => {
    expect(gate(checkPlateParity(withCs(), withCs(), NATIVE_GATES), 'contactSources').pass).toBe(true);

    const inside = withCs();
    inside.contactSources![0].junctionTemp += NATIVE_GATES.dTmaxK * 0.5;
    expect(gate(checkPlateParity(withCs(), inside, NATIVE_GATES), 'contactSources').pass).toBe(true);

    const over = withCs();
    over.contactSources![0].junctionTemp += NATIVE_GATES.dTmaxK * 1.5;
    const r = checkPlateParity(withCs(), over, NATIVE_GATES);
    expect(gate(r, 'contactSources').pass).toBe(false);
    expect(r.pass).toBe(false);
  });

  it('TbaseAvg drift trips at dTmaxK', () => {
    const over = withCs();
    over.contactSources![0].TbaseAvg += NATIVE_GATES.dTmaxK * 1.5;
    expect(gate(checkPlateParity(withCs(), over, NATIVE_GATES), 'contactSources').pass).toBe(false);
  });

  it('presence and identity mismatches fail outright', () => {
    const missing = checkPlateParity(withCs(), makePlate(), NATIVE_GATES);
    expect(gate(missing, 'contactSources').pass).toBe(false);

    const relabeled = withCs();
    relabeled.contactSources![0].label = 'HBM1';
    expect(gate(checkPlateParity(withCs(), relabeled, NATIVE_GATES), 'contactSources').pass).toBe(false);
  });

  it('NaN-vs-finite fails; NaN-vs-NaN agrees (the excluded-island case)', () => {
    const nanSide = withCs();
    nanSide.contactSources![0].junctionTemp = NaN;
    expect(gate(checkPlateParity(withCs(), nanSide, NATIVE_GATES), 'contactSources').pass).toBe(false);

    const bothNan = withCs();
    bothNan.contactSources![0].TbaseAvg = NaN;
    bothNan.contactSources![0].junctionTemp = NaN;
    const otherNan = withCs();
    otherNan.contactSources![0].TbaseAvg = NaN;
    otherNan.contactSources![0].junctionTemp = NaN;
    expect(gate(checkPlateParity(bothNan, otherNan, NATIVE_GATES), 'contactSources').pass).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// Cycle gates
// ---------------------------------------------------------------------------

describe('checkCycleParity gate thresholds', () => {
  const base = makeSystem();

  it('identical results pass every gate', () => {
    expect(checkCycleParity(base, makeSystem(), CYCLE_NATIVE_GATES).pass).toBe(true);
  });

  it('pressure trips at the relative tolerance', () => {
    const over = makeSystem({ loops: [makeLoop({ Pc: 1e6 * (1 + 2 * CYCLE_NATIVE_GATES.pRelTol) })] });
    const r = checkCycleParity(base, over, CYCLE_NATIVE_GATES);
    expect(gate(r, 'pRel').pass).toBe(false);
    expect(gate(r, 'TAbs').pass).toBe(true);
    expect(gate(r, 'mdot').pass).toBe(true);
    expect(gate(r, 'qRel').pass).toBe(true);
  });

  it('temperature gate boundary (TAbsK)', () => {
    const inside = makeSystem({ loops: [makeLoop({ dischargeT: 340 + CYCLE_NATIVE_GATES.TAbsK * 0.9 })] });
    expect(gate(checkCycleParity(base, inside, CYCLE_NATIVE_GATES), 'TAbs').pass).toBe(true);
    const over = makeSystem({ loops: [makeLoop({ dischargeT: 340 + CYCLE_NATIVE_GATES.TAbsK * 1.1 })] });
    expect(gate(checkCycleParity(base, over, CYCLE_NATIVE_GATES), 'TAbs').pass).toBe(false);
  });

  it('mass flow trips at the relative tolerance', () => {
    const over = makeSystem({ loops: [makeLoop({ massFlow: 0.01 * (1 + 2 * CYCLE_NATIVE_GATES.mdotRelTol) })] });
    expect(gate(checkCycleParity(base, over, CYCLE_NATIVE_GATES), 'mdot').pass).toBe(false);
  });

  it('duty (Q/W) trips at the relative tolerance', () => {
    const over = makeSystem({ loops: [makeLoop({ Wcomp: 500 * (1 + 2 * CYCLE_NATIVE_GATES.qRelTol) })] });
    const r = checkCycleParity(base, over, CYCLE_NATIVE_GATES);
    expect(gate(r, 'qRel').pass).toBe(false);
    expect(gate(r, 'pRel').pass).toBe(true);
  });

  it('warning-set mismatch fails the warnings gate', () => {
    const withWarn = makeSystem({ warnings: [{ code: 'HIGH_DISCHARGE_TEMP', severity: 'warning', message: 'x' }] });
    const r = checkCycleParity(base, withWarn, CYCLE_NATIVE_GATES);
    expect(gate(r, 'warnings').pass).toBe(false);
    expect(r.pass).toBe(false);
  });

  it('identical warning sets (different order/severity/message) pass', () => {
    const a = makeSystem({
      warnings: [
        { code: 'B', severity: 'warning', message: 'm1' },
        { code: 'A', severity: 'info', message: 'm2' },
      ],
    });
    const b = makeSystem({
      warnings: [
        { code: 'A', severity: 'critical', message: 'different' },
        { code: 'B', severity: 'info', message: 'also different' },
      ],
    });
    expect(gate(checkCycleParity(a, b, CYCLE_NATIVE_GATES), 'warnings').pass).toBe(true);
  });
});
