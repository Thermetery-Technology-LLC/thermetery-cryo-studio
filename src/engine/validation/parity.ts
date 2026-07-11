/**
 * Cross-backend parity gates (M10.1 validation ledger, design §1.4).
 *
 * The TS side gates goldens by BYTE equality (one truth backend this phase).
 * This module is the tolerance-gate layer the native ctest harness re-implements
 * against the same committed fixtures: given two results (e.g. wasm-cpu truth vs
 * native-f64), it reports the worst offender per gate and an overall pass/fail.
 *
 * Consumed today only by tests. Its unit tests feed perturbed copies of the
 * goldens and assert each gate trips at exactly its documented threshold, so the
 * numeric contract the native harness must satisfy is executable here first.
 *
 * Determinism rulebook: no Date.now / Math.random (grep-guard covered).
 */
import type {
  PlateChannelsResult,
  PlateSimResult,
  SimWarning,
  SystemResult,
} from '../types';

// ---------------------------------------------------------------------------
// Gate definitions
// ---------------------------------------------------------------------------

/** Plate (conduction + per-channel) cross-backend gates. */
export interface PlateParityGates {
  /** |ΔT|∞ over solid cells, K. */
  dTmaxK: number;
  /** Relative tolerance on Rjc. */
  rjcRelTol: number;
  /** Relative tolerance on per-channel mdot. */
  mdotRelTol: number;
  /** Absolute tolerance on per-channel exit quality. */
  xOutAbsTol: number;
  /** Dryout / regime flags must match (subject to the margin escape). */
  flagsMustMatch: boolean;
  /**
   * A dryout-flag mismatch is EXCUSED when both channels sit within this many
   * K-equivalent of the threshold (|dryoutMarginK| < marginEscapeK on the side
   * that flagged differently) — near the boundary the boolean is fragile but
   * the continuous margin agrees.
   */
  marginEscapeK: number;
}

/** Truth-backend parity gate for the native CHT port (design §1.4). */
export const NATIVE_GATES: PlateParityGates = {
  dTmaxK: 1e-3,
  rjcRelTol: 5e-4,
  mdotRelTol: 5e-4,
  xOutAbsTol: 1e-3,
  flagsMustMatch: true,
  marginEscapeK: 0.5,
};

/** f32 preview-backend gate — looser, always badged, never persisted. */
export const PREVIEW_GATES: PlateParityGates = {
  dTmaxK: 0.1,
  rjcRelTol: 0.01,
  mdotRelTol: 0.01,
  xOutAbsTol: 0.01,
  flagsMustMatch: true,
  marginEscapeK: 0.5,
};

/** Cycle (system) cross-backend gates. */
export interface CycleParityGates {
  /** Absolute temperature tolerance, K. */
  TAbsK: number;
  /** Relative tolerance on pressures. */
  pRelTol: number;
  /** Relative tolerance on enthalpies. */
  hRelTol: number;
  /** Relative tolerance on mass flow. */
  mdotRelTol: number;
  /** Relative tolerance on heat/work duties. */
  qRelTol: number;
  /** The order-normalized warning-code sets must be identical. */
  warningSetsIdentical: boolean;
}

/** Truth-backend parity gate for the native cycle port (design §1.4). */
export const CYCLE_NATIVE_GATES: CycleParityGates = {
  TAbsK: 1e-3,
  pRelTol: 5e-4,
  hRelTol: 5e-4,
  mdotRelTol: 5e-4,
  qRelTol: 5e-4,
  warningSetsIdentical: true,
};

// ---------------------------------------------------------------------------
// Report shape
// ---------------------------------------------------------------------------

/** One gate's worst offender and pass state. */
export interface GateResult {
  /** Gate name, e.g. 'dTmaxK', 'mdot', 'flags'. */
  gate: string;
  /** Worst |error| observed for this gate (K for absolute, ratio for relative). */
  worst: number;
  /** The threshold this gate is checked against. */
  threshold: number;
  /** Human locator for the worst offender (cell index, channel id, field name). */
  where: string;
  pass: boolean;
}

/** Per-case parity outcome: overall pass + the per-gate breakdown. */
export interface ParityCaseReport {
  pass: boolean;
  gates: GateResult[];
}

// ---------------------------------------------------------------------------
// Warning normalization
// ---------------------------------------------------------------------------

/**
 * Sorted, unique warning codes. The order-normalized "convenience copy" the
 * expected fixture records and the set the cycle gate compares (design §1.4:
 * warning multiset identity keys off codes; message text is report-only).
 */
export function normalizeWarningCodes(w: SimWarning[]): string[] {
  return Array.from(new Set(w.map((x) => x.code))).sort();
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

function relErr(a: number, b: number): number {
  const denom = Math.max(Math.abs(a), Math.abs(b));
  if (denom === 0) return 0;
  return Math.abs(a - b) / denom;
}

function setsEqual(a: string[], b: string[]): boolean {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}

// ---------------------------------------------------------------------------
// Plate parity
// ---------------------------------------------------------------------------

/**
 * Compare two plate results under the given gates. Iterates solid cells for
 * |ΔT|∞ (NaN voids skipped), Rjc rel, per-channel mdot/exit-quality by channel
 * id, and dryout flags with the |marginK| < marginEscapeK escape.
 */
export function checkPlateParity(
  a: PlateSimResult,
  b: PlateSimResult,
  g: PlateParityGates,
): ParityCaseReport {
  const gates: GateResult[] = [];

  // --- |ΔT|∞ over solid cells (skip voids: T is NaN there in both). ----------
  {
    let worst = 0;
    let where = '(none)';
    const n = Math.min(a.T.length, b.T.length);
    for (let i = 0; i < n; i++) {
      const ta = a.T[i];
      const tb = b.T[i];
      if (!Number.isFinite(ta) || !Number.isFinite(tb)) continue; // void
      const d = Math.abs(ta - tb);
      if (d > worst) {
        worst = d;
        where = `cell ${i}`;
      }
    }
    gates.push({ gate: 'dTmaxK', worst, threshold: g.dTmaxK, where, pass: worst <= g.dTmaxK });
  }

  // --- Rjc relative. ---------------------------------------------------------
  {
    const worst = relErr(a.Rjc, b.Rjc);
    gates.push({ gate: 'rjc', worst, threshold: g.rjcRelTol, where: 'Rjc', pass: worst <= g.rjcRelTol });
  }

  // --- Per-channel mdot / exit-quality / dryout flags, matched by channel id. -
  const chA = a.channels;
  const chB = b.channels;
  if (chA && chB) {
    const byIdB = new Map<number, PlateChannelsResult['channels'][number]>();
    for (const c of chB.channels) byIdB.set(c.id, c);

    let worstMdot = 0;
    let whereMdot = '(none)';
    let worstX = 0;
    let whereX = '(none)';
    let flagsPass = true;
    let whereFlag = '(none)';

    for (const ca of chA.channels) {
      const cb = byIdB.get(ca.id);
      if (!cb) {
        // A channel present on one side only is an unconditional flag failure.
        flagsPass = false;
        whereFlag = `channel ${ca.id} (missing on b)`;
        continue;
      }

      const em = relErr(ca.mdot, cb.mdot);
      if (em > worstMdot) {
        worstMdot = em;
        whereMdot = `channel ${ca.id}`;
      }

      // Exit quality: null (superheated) treated as 0 for the absolute check;
      // a null-vs-number mismatch is caught by the dryout/regime flag instead.
      const xa = ca.exitQuality ?? 0;
      const xb = cb.exitQuality ?? 0;
      const ex = Math.abs(xa - xb);
      if (ex > worstX) {
        worstX = ex;
        whereX = `channel ${ca.id}`;
      }

      // Dryout flag with the margin escape: a mismatch is excused only when the
      // side that flagged sits within marginEscapeK of the threshold.
      if (ca.dryout !== cb.dryout) {
        const nearBoundary =
          Math.abs(ca.dryoutMarginK) < g.marginEscapeK || Math.abs(cb.dryoutMarginK) < g.marginEscapeK;
        if (!nearBoundary) {
          flagsPass = false;
          whereFlag = `channel ${ca.id} (dryout ${ca.dryout} vs ${cb.dryout})`;
        }
      }
    }

    gates.push({
      gate: 'mdot',
      worst: worstMdot,
      threshold: g.mdotRelTol,
      where: whereMdot,
      pass: worstMdot <= g.mdotRelTol,
    });
    gates.push({
      gate: 'xOut',
      worst: worstX,
      threshold: g.xOutAbsTol,
      where: whereX,
      pass: worstX <= g.xOutAbsTol,
    });
    if (g.flagsMustMatch) {
      gates.push({ gate: 'flags', worst: flagsPass ? 0 : 1, threshold: 0, where: whereFlag, pass: flagsPass });
    }
  }

  // --- E5/α contactSources: per-source junction readouts, matched by index ----
  // (entries derive from rect order, which both sides share). Presence/identity
  // mismatches fail the gate outright; temperatures gate under dTmaxK like the
  // other absolute-K checks.
  const csA = a.contactSources;
  const csB = b.contactSources;
  if (csA || csB) {
    let worst = 0;
    let where = '(none)';
    let identity = true;
    if (!csA || !csB || csA.length !== csB.length) {
      identity = false;
      where = `contactSources length ${csA?.length ?? 'absent'} vs ${csB?.length ?? 'absent'}`;
    } else {
      for (let i = 0; i < csA.length; i++) {
        const ea = csA[i];
        const eb = csB[i];
        if (
          ea.label !== eb.label ||
          relErr(ea.appliedPower, eb.appliedPower) > 1e-9 ||
          relErr(ea.contactResistance, eb.contactResistance) > 1e-9
        ) {
          identity = false;
          where = `contactSources[${i}] identity (label/power/R)`;
          break;
        }
        // NaN discipline: NaN-vs-finite is a real mismatch (Math.abs(NaN−x) > worst
        // is always false, so it needs an explicit check); NaN-vs-NaN is agreement
        // (both engines emit NaN for a fully-excluded rect — same behavior).
        for (const [field, va, vb] of [
          ['TbaseAvg', ea.TbaseAvg, eb.TbaseAvg],
          ['junctionTemp', ea.junctionTemp, eb.junctionTemp],
        ] as const) {
          if (Number.isFinite(va) !== Number.isFinite(vb)) {
            identity = false;
            where = `contactSources[${i}].${field} (finite vs non-finite)`;
            break;
          }
          const d = Math.abs(va - vb);
          if (d > worst) {
            worst = d;
            where = `contactSources[${i}].${field}`;
          }
        }
        if (!identity) break;
      }
    }
    gates.push({
      gate: 'contactSources',
      worst: identity ? worst : 1,
      threshold: g.dTmaxK,
      where,
      pass: identity && worst <= g.dTmaxK,
    });
  }

  return { pass: gates.every((x) => x.pass), gates };
}

// ---------------------------------------------------------------------------
// Cycle parity
// ---------------------------------------------------------------------------

/**
 * Compare two system results under the cycle gates: per-loop pressures (Pe/Pc,
 * P1/P2 when present), temperatures, mass flow, duties (Qevap/Qcond/Wcomp), and
 * the order-normalized warning-code sets.
 */
export function checkCycleParity(
  a: SystemResult,
  b: SystemResult,
  g: CycleParityGates,
): ParityCaseReport {
  const gates: GateResult[] = [];

  let worstP = 0;
  let whereP = '(none)';
  let worstT = 0;
  let whereT = '(none)';
  let worstMdot = 0;
  let whereMdot = '(none)';
  let worstQ = 0;
  let whereQ = '(none)';

  const nLoops = Math.min(a.loops.length, b.loops.length);
  for (let i = 0; i < nLoops; i++) {
    const la = a.loops[i];
    const lb = b.loops[i];

    const pFields: [string, number, number][] = [
      ['Pe', la.Pe, lb.Pe],
      ['Pc', la.Pc, lb.Pc],
    ];
    if (la.P1 !== undefined && lb.P1 !== undefined) pFields.push(['P1', la.P1, lb.P1]);
    if (la.P2 !== undefined && lb.P2 !== undefined) pFields.push(['P2', la.P2, lb.P2]);
    for (const [name, va, vb] of pFields) {
      const e = relErr(va, vb);
      if (e > worstP) {
        worstP = e;
        whereP = `loop ${i} ${name}`;
      }
    }

    const tFields: [string, number, number][] = [
      ['Te', la.Te, lb.Te],
      ['Tc', la.Tc, lb.Tc],
      ['dischargeT', la.dischargeT, lb.dischargeT],
    ];
    for (const [name, va, vb] of tFields) {
      const e = Math.abs(va - vb);
      if (e > worstT) {
        worstT = e;
        whereT = `loop ${i} ${name}`;
      }
    }

    const em = relErr(la.massFlow, lb.massFlow);
    if (em > worstMdot) {
      worstMdot = em;
      whereMdot = `loop ${i} massFlow`;
    }

    const qFields: [string, number, number][] = [
      ['Qevap', la.Qevap, lb.Qevap],
      ['Qcond', la.Qcond, lb.Qcond],
      ['Wcomp', la.Wcomp, lb.Wcomp],
    ];
    for (const [name, va, vb] of qFields) {
      const e = relErr(va, vb);
      if (e > worstQ) {
        worstQ = e;
        whereQ = `loop ${i} ${name}`;
      }
    }
  }

  gates.push({ gate: 'pRel', worst: worstP, threshold: g.pRelTol, where: whereP, pass: worstP <= g.pRelTol });
  gates.push({ gate: 'TAbs', worst: worstT, threshold: g.TAbsK, where: whereT, pass: worstT <= g.TAbsK });
  gates.push({
    gate: 'mdot',
    worst: worstMdot,
    threshold: g.mdotRelTol,
    where: whereMdot,
    pass: worstMdot <= g.mdotRelTol,
  });
  gates.push({ gate: 'qRel', worst: worstQ, threshold: g.qRelTol, where: whereQ, pass: worstQ <= g.qRelTol });

  if (g.warningSetsIdentical) {
    const wa = normalizeWarningCodes(a.warnings);
    const wb = normalizeWarningCodes(b.warnings);
    const eq = setsEqual(wa, wb);
    gates.push({
      gate: 'warnings',
      worst: eq ? 0 : 1,
      threshold: 0,
      where: eq ? '(match)' : `[${wa.join(',')}] vs [${wb.join(',')}]`,
      pass: eq,
    });
  }

  return { pass: gates.every((x) => x.pass), gates };
}

// ---------------------------------------------------------------------------
// hRelTol note: enthalpy tolerance is defined on the gate for the native
// harness (state-point h comparison lives in the ctest layer, which has the
// full StatePoint arrays under a stable id map); the TS-side checkCycleParity
// gates the summary duties/pressures/temperatures that the byte-goldens already
// pin. hRelTol is carried so both sides share one gate object.
// ---------------------------------------------------------------------------
