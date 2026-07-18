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

/**
 * Fail-closed relative error. When exactly one of `a`/`b` is non-finite (finite
 * on one backend, NaN/Inf on the other) the value is a real cross-backend
 * divergence and this returns `Infinity` so the gate trips — never silently
 * masked by `NaN > worst` being false (or by `Inf/Inf → NaN`). When BOTH are
 * non-finite it returns 0 (agreement: both engines emit NaN for the same
 * void/excluded quantity). Otherwise `|a-b| / max(|a|,|b|)`.
 */
function relErr(a: number, b: number): number {
  const fa = Number.isFinite(a);
  const fb = Number.isFinite(b);
  if (fa !== fb) return Infinity;
  if (!fa) return 0; // both non-finite ⇒ agreement
  const denom = Math.max(Math.abs(a), Math.abs(b));
  if (denom === 0) return 0;
  return Math.abs(a - b) / denom;
}

/**
 * Fail-closed absolute error with the same non-finite discipline as
 * {@link relErr}: `Infinity` on an asymmetric non-finite, 0 when both are
 * non-finite, else `|a-b|`.
 */
function absErr(a: number, b: number): number {
  const fa = Number.isFinite(a);
  const fb = Number.isFinite(b);
  if (fa !== fb) return Infinity;
  if (!fa) return 0; // both non-finite ⇒ agreement
  return Math.abs(a - b);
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
      // Skip only a SHARED void (NaN on both backends). A cell finite on one and
      // NaN on the other is a real divergence, not a void: absErr returns
      // Infinity ⇒ the gate trips (the old `||` skip masked it).
      if (!Number.isFinite(ta) && !Number.isFinite(tb)) continue;
      const d = absErr(ta, tb);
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

    // Channel-id set identity, BOTH directions + count. A channel present on only
    // one backend (or a count mismatch) is always a structural failure — a
    // one-directional scan over A alone would never see a channel that exists
    // only on B. Gated unconditionally (not behind flagsMustMatch).
    const idsA = chA.channels.map((c) => c.id).sort((x, y) => x - y);
    const idsB = chB.channels.map((c) => c.id).sort((x, y) => x - y);
    const setMatch = idsA.length === idsB.length && idsA.every((v, i) => v === idsB[i]);
    gates.push({
      gate: 'channelSet',
      worst: setMatch ? 0 : 1,
      threshold: 0,
      where: setMatch ? '(match)' : `channel ids [${idsA.join(',')}] vs [${idsB.join(',')}]`,
      pass: setMatch,
    });

    let worstMdot = 0;
    let whereMdot = '(none)';
    let worstX = 0;
    let whereX = '(none)';
    let worstMargin = 0;
    let whereMargin = '(none)';
    let flagsPass = true;
    let whereFlag = '(none)';

    for (const ca of chA.channels) {
      const cb = byIdB.get(ca.id);
      if (!cb) continue; // missing on b — already failed by the channelSet gate.

      const em = relErr(ca.mdot, cb.mdot);
      if (em > worstMdot) {
        worstMdot = em;
        whereMdot = `channel ${ca.id}`;
      }

      // Exit quality: null (superheated) maps to NaN so a null-vs-number mismatch
      // fails closed (absErr ⇒ Infinity, superheated ≠ saturated-0); both-null
      // agrees (⇒ 0); number-vs-number is the ordinary absolute check.
      const ex = absErr(ca.exitQuality ?? NaN, cb.exitQuality ?? NaN);
      if (ex > worstX) {
        worstX = ex;
        whereX = `channel ${ca.id}`;
      }

      // Continuous dryout margin as a gated QUANTITY (not merely the boolean's
      // escape hatch): the backends' margins must agree within marginEscapeK.
      // Also fails closed on an asymmetric NaN margin.
      const emg = absErr(ca.dryoutMarginK, cb.dryoutMarginK);
      if (emg > worstMargin) {
        worstMargin = emg;
        whereMargin = `channel ${ca.id}`;
      }

      // Dryout flag with the margin escape: a mismatch is excused only when BOTH
      // sides sit within marginEscapeK of the threshold (near the boundary the
      // boolean is fragile but the continuous margins agree). If EITHER side is
      // clear of the band the disagreement is real — hence AND, not OR.
      if (ca.dryout !== cb.dryout) {
        const nearBoundary =
          Math.abs(ca.dryoutMarginK) < g.marginEscapeK && Math.abs(cb.dryoutMarginK) < g.marginEscapeK;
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
    gates.push({
      gate: 'dryoutMargin',
      worst: worstMargin,
      threshold: g.marginEscapeK,
      where: whereMargin,
      pass: worstMargin <= g.marginEscapeK,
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
          ['junctionTempPeak', ea.junctionTempPeak, eb.junctionTempPeak], // D-V4-1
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
      const e = absErr(va, vb);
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
