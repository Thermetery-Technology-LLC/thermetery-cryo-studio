/**
 * Refrigerant-charge inventory (v2, PLAN-v2 §1.4).
 *
 * Decoration-time only: `report.ts` (owned by a parallel agent) calls
 * {@link computeCharge} ONCE at the converged cycle state. Nothing here runs
 * inside the residual evaluation, so CoolProp cost is one-shot.
 *
 * The estimate sums refrigerant mass over each modelled control volume:
 *
 *   - Line runs: geometric volume V = (π/4)·ID²·L times a representative mean
 *     density. Single-phase lines use the arithmetic mean of the two endpoint
 *     densities; the two-phase line uses the Zivi slip-corrected mean density
 *     (liquid holdup dominates the inventory, so a homogeneous mean would badly
 *     under-count mass — see PLAN-v2 §1.3).
 *   - Evaporator internal volume: mean liquid fraction 1 − ᾱ from a 20-point
 *     quadrature of the local Zivi void fraction over quality x ∈ [x4, 1],
 *     assuming linear-quality-with-length (uniform heat flux). Density blends
 *     saturated liquid/vapor by that liquid fraction.
 *   - Condenser internal volume: three zones (desuperheat / condensing /
 *     subcooled) split by their per-zone enthalpy change as a proxy for length
 *     share; the wet condensing zone uses the Zivi mean density integrated over
 *     x ∈ [0, 1], the dry zones use single-phase endpoint densities.
 *
 * EXCLUSIONS (documented per PLAN-v2 §1.4 — deliberately NOT counted):
 *   - Compressor shell gas volume (suction-cooled hermetic shells hold a large,
 *     hard-to-characterise vapor mass).
 *   - Refrigerant dissolved in the compressor oil charge (needs an oil model /
 *     solubility data not available here).
 *   - Receiver / accumulator liquid holdup (component not modelled in v1/v2).
 *
 * This module has NO CoolProp imports of its own; every property value arrives
 * through the injected {@link PropsAPI} (same pass-through the cycle solver
 * uses). Zivi correlations are imported from ./lineLoss (parallel agent).
 */
import type { ChargeItem, LoopSpec } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import { ziviMeanDensity, ziviVoidFraction } from './lineLoss';
import type { LineMarchResult, LineRole } from './lineSegments';

/** Number of quadrature nodes for the evaporator/condenser wet-zone integrals. */
const QUADRATURE_POINTS = 20;

/**
 * Solved-state inputs for the charge inventory, populated by `report.ts` from
 * the converged `CycleCore` plus the loop `LoopSpec`. Every quantity here is
 * available at the decoration point.
 *
 * All pressures Pa, temperatures K, enthalpies J/kg, densities kg/m³.
 */
export interface ChargeStateInputs {
  /** Evaporating (heat-exchanger) saturation pressure, Pa. */
  Pe: number;
  /** Condensing (heat-exchanger) saturation pressure, Pa. */
  Pc: number;
  /** Compressor suction-flange pressure P1 = Pe − ΔP_suc, Pa (= Pe when no suction line). */
  P1: number;
  /** Compressor discharge-flange pressure P2 = Pc + ΔP_dis, Pa (= Pc when no discharge line). */
  P2: number;

  /** Evaporator-outlet enthalpy h_eo (state before the suction line), J/kg. */
  hEvapOut: number;
  /** Suction (state 1) enthalpy at P1, J/kg. */
  h1: number;
  /** Discharge (state 2) enthalpy at P2, J/kg. */
  h2: number;
  /** Condenser-outlet (state 3) temperature, K. */
  T3: number;
  /** Condenser-outlet (state 3) enthalpy, J/kg. */
  h3: number;
  /** Evaporator-inlet (state 4) enthalpy, J/kg. */
  h4: number;

  /**
   * Per-line pressure drops, Pa. Individual fields default to 0 when the
   * corresponding line is absent. Used to place the liquid- and two-phase-line
   * mean-property evaluation points.
   */
  dpLiquid: number;
  dpTwoPhase: number;
}

export interface ChargeResult {
  /** Total charge over all counted control volumes, kg. */
  total: number;
  items: ChargeItem[];
}

/**
 * Per-role converged marches (M11) handed in from `report.ts` decoration.
 * Present only for roles whose LineSpec carries `segments`; a role listed here
 * emits a single `model: 'segmented'` ChargeItem instead of the lumped one.
 */
export type SegmentMarches = Partial<Record<LineRole, LineMarchResult>>;

/** One row of a segmented line's per-segment inventory breakdown. */
type ChargeSegment = { length: number; volume: number; meanDensity: number; mass: number };

/** Circular-tube internal volume, m³. */
function lineVolume(innerDiameter: number, length: number): number {
  return (Math.PI / 4) * innerDiameter * innerDiameter * length;
}

/**
 * Per-segment charge mean density (M11), consistent with the lumped Zivi policy
 * in this file:
 *   - single-phase segment (vapor role, or a liquid/two-phase segment whose
 *     segment-mid quality is 0): trapezoid of the two boundary densities.
 *   - two-phase segment: Zivi slip-corrected mean at the segment-mid quality,
 *     with rhoF/rhoG evaluated at the segment-mid pressure.
 * `role` selects the property model exactly like {@link marchLine}: vapor roles
 * never flash, so their segments are always single-phase.
 */
function segmentMeanDensity(
  props: PropsAPI,
  fluid: string,
  role: LineRole,
  march: LineMarchResult,
  i: number,
): number {
  const a = march.boundaries[i];
  const b = march.boundaries[i + 1];
  const vapor = role === 'suction' || role === 'discharge';
  if (!vapor) {
    // Segment-mid state; decide the phase from the mid quality (matches the
    // march's clamped-x flash policy, continuous across flash onset).
    const Pmid = 0.5 * (a.P + b.P);
    const hmid = 0.5 * (a.h + b.h);
    const hF = props.props('H', 'P', Pmid, 'Q', 0, fluid);
    const hG = props.props('H', 'P', Pmid, 'Q', 1, fluid);
    const xMid = Math.max(0, Math.min(1, (hmid - hF) / Math.max(hG - hF, 1e-9)));
    if (xMid > 0) {
      const rhoFmid = props.props('D', 'P', Pmid, 'Q', 0, fluid);
      const rhoGmid = props.props('D', 'P', Pmid, 'Q', 1, fluid);
      return ziviMeanDensity(xMid, rhoGmid, rhoFmid);
    }
  }
  // Single-phase: trapezoid of the boundary densities.
  return 0.5 * (a.rho + b.rho);
}

/**
 * Build the per-segment inventory + total mass for a segmented line role,
 * mass = Σ V_i·ρ̄_i, with V_i from the segment geometry the march recorded.
 */
function segmentedLineItem(
  props: PropsAPI,
  fluid: string,
  role: LineRole,
  march: LineMarchResult,
): { volume: number; mass: number; segments: ChargeSegment[] } {
  const segments: ChargeSegment[] = [];
  let volume = 0;
  let mass = 0;
  for (let i = 0; i < march.perSegment.length; i++) {
    const V = march.perSegment[i].volume;
    const length = march.boundaries[i + 1].s - march.boundaries[i].s;
    const meanDensity = segmentMeanDensity(props, fluid, role, march, i);
    const m = V * meanDensity;
    segments.push({ length, volume: V, meanDensity, mass: m });
    volume += V;
    mass += m;
  }
  return { volume, mass, segments };
}

/**
 * Vapor quality of a (P, h) state, clamped to [0, 1]. Returns 0 for a
 * subcooled/liquid state and 1 for a superheated/vapor state (CoolProp reports
 * Q = −1 for single phase; a PropsError on a two-phase-only flash is treated as
 * saturated). `hint` disambiguates the single-phase side.
 */
function qualityAt(
  props: PropsAPI,
  fluid: string,
  P: number,
  h: number,
  hint: 'liquid' | 'vapor',
): number {
  let q: number;
  try {
    q = props.props('Q', 'P', P, 'H', h, fluid);
  } catch (e) {
    if (e instanceof PropsError) return hint === 'liquid' ? 0 : 1;
    throw e;
  }
  if (q < 0 || q > 1) return hint === 'liquid' ? 0 : 1;
  return q;
}

/**
 * Mean liquid volume fraction (1 − ᾱ) over quality x ∈ [xLo, xHi] using the
 * Zivi void fraction and a composite trapezoidal rule with QUADRATURE_POINTS
 * nodes. Quality is assumed linear with length (uniform flux), so an integral
 * in x equals the length-averaged liquid fraction.
 */
function meanLiquidFraction(xLo: number, xHi: number, rhoG: number, rhoF: number): number {
  const lo = Math.max(0, Math.min(1, xLo));
  const hi = Math.max(0, Math.min(1, xHi));
  if (hi <= lo) {
    // Degenerate span (e.g. x4 ≈ 1): evaluate the pointwise liquid fraction.
    return 1 - ziviVoidFraction(lo, rhoG, rhoF);
  }
  const n = QUADRATURE_POINTS;
  let sum = 0;
  for (let i = 0; i <= n; i++) {
    const x = lo + ((hi - lo) * i) / n;
    const w = i === 0 || i === n ? 0.5 : 1;
    sum += w * (1 - ziviVoidFraction(x, rhoG, rhoF));
  }
  return sum / n;
}

/**
 * Density of a two-phase mixture at saturation pressure P given a liquid volume
 * fraction: ρ = (1 − α)·ρf + α·ρg where α = 1 − liquidFraction.
 */
function twoPhaseDensity(rhoG: number, rhoF: number, liquidFraction: number): number {
  const lf = Math.max(0, Math.min(1, liquidFraction));
  return lf * rhoF + (1 - lf) * rhoG;
}

/**
 * Compute the refrigerant-charge inventory at the solved cycle point.
 *
 * @param props  Fluid-property API (injected; no CoolProp import here).
 * @param fluid  CoolProp fluid name (`spec.refrigerant`).
 * @param spec   Loop spec — supplies `lines` and `volumes`.
 * @param state  Solved-state scalars (see {@link ChargeStateInputs}).
 * @param segmentMarches  Optional per-role converged marches (M11). A role
 *   present here emits one `model: 'segmented'` line item (per-segment ρ̄); when
 *   ANY role is present every OTHER item in the loop is stamped `model: 'lumped'`.
 *   Omitted/empty ⇒ no `model` field anywhere (pre-M11 byte-identical output).
 * @returns `{ total, items }`; `total` is the exact sum of item masses.
 */
export function computeCharge(
  props: PropsAPI,
  fluid: string,
  spec: LoopSpec,
  state: ChargeStateInputs,
  segmentMarches?: SegmentMarches,
): ChargeResult {
  const items: ChargeItem[] = [];
  const lines = spec.lines;
  const volumes = spec.volumes;

  // Whether THIS loop carries at least one segmented line — decides the `model`
  // tagging policy. When false, `model` is omitted everywhere (byte-compat).
  const marches = segmentMarches;
  const hasSegmented = !!marches && Object.keys(marches).length > 0;

  // Saturated-phase densities at the two heat-exchanger pressures. Used by the
  // two-phase line, evaporator, and condenser wet-zone models.
  const rhoGe = props.props('D', 'P', state.Pe, 'Q', 1, fluid); // sat vapor @ Pe
  const rhoFe = props.props('D', 'P', state.Pe, 'Q', 0, fluid); // sat liquid @ Pe

  // Lumped push: the pre-M11 arithmetic. `model: 'lumped'` is stamped only when
  // the loop has ≥1 segmented line; otherwise the field stays absent.
  const push = (
    segment: ChargeItem['segment'],
    volume: number,
    meanDensity: number,
  ): void => {
    const item: ChargeItem = { segment, volume, meanDensity, mass: volume * meanDensity };
    if (hasSegmented) item.model = 'lumped';
    items.push(item);
  };

  // Segmented push: one item per line role, `model: 'segmented'` + breakdown.
  const pushSegmented = (
    segment: ChargeItem['segment'],
    role: LineRole,
    march: LineMarchResult,
  ): void => {
    const { volume, mass, segments } = segmentedLineItem(props, fluid, role, march);
    const meanDensity = volume > 0 ? mass / volume : 0;
    items.push({ segment, volume, meanDensity, mass, model: 'segmented', segments });
  };

  // ---- Suction line ------------------------------------------------------
  // Volume at the mean of the two endpoint densities: evaporator outlet
  // (Pe, h_eo) and compressor suction (P1, h1). Both single-phase vapor.
  if (lines?.suction && lines.suction.length > 0) {
    if (marches?.suction) {
      pushSegmented('suctionLine', 'suction', marches.suction);
    } else {
      const rhoEo = props.props('D', 'P', state.Pe, 'H', state.hEvapOut, fluid);
      const rho1 = props.props('D', 'P', state.P1, 'H', state.h1, fluid);
      const mean = 0.5 * (rhoEo + rho1);
      push('suctionLine', lineVolume(lines.suction.innerDiameter, lines.suction.length), mean);
    }
  }

  // ---- Discharge line ----------------------------------------------------
  // Superheated vapor at the discharge flange (P2, h2).
  if (lines?.discharge && lines.discharge.length > 0) {
    if (marches?.discharge) {
      pushSegmented('dischargeLine', 'discharge', marches.discharge);
    } else {
      const rho = props.props('D', 'P', state.P2, 'H', state.h2, fluid);
      push('dischargeLine', lineVolume(lines.discharge.innerDiameter, lines.discharge.length), rho);
    }
  }

  // ---- Liquid line -------------------------------------------------------
  // Subcooled/saturated liquid at the mid-line pressure (Pc − ΔP_liq/2) and the
  // condenser-outlet temperature T3.
  //
  // PHASE GUARD: when the mid-line saturation-temperature shift exceeds the
  // subcooling (long line / low subcool — exactly the LIQUID_LINE_FLASH
  // regime), T3 sits ABOVE Tsat(Pmid) and a bare (P,T) flash returns the
  // superheated-VAPOR root, silently under-counting the largest inventory
  // item ~20×. Decide the phase from enthalpy instead: h3 ≤ hLiq(Pmid) ⇒
  // genuinely subcooled, the PT flash is safe; otherwise the line contents
  // have begun to flash ⇒ Zivi slip-corrected mean density at the local
  // quality (liquid holdup still dominates a barely-flashed line, so the
  // mean stays liquid-dominated and continuous across the threshold).
  if (lines?.liquid && lines.liquid.length > 0 && marches?.liquid) {
    pushSegmented('liquidLine', 'liquid', marches.liquid);
  } else if (lines?.liquid && lines.liquid.length > 0) {
    const Pmid = state.Pc - 0.5 * state.dpLiquid;
    const hLiqMid = props.props('H', 'P', Pmid, 'Q', 0, fluid);
    const rhoFmid = props.props('D', 'P', Pmid, 'Q', 0, fluid);
    let rho: number;
    if (state.h3 > hLiqMid) {
      const rhoGmid = props.props('D', 'P', Pmid, 'Q', 1, fluid);
      const xMid = qualityAt(props, fluid, Pmid, state.h3, 'liquid');
      rho = ziviMeanDensity(xMid, rhoGmid, rhoFmid);
    } else {
      try {
        rho = props.props('D', 'P', Pmid, 'T', state.T3, fluid);
      } catch (e) {
        if (!(e instanceof PropsError)) throw e;
        rho = rhoFmid; // PT flash rejected at the exact saturation boundary
      }
      // Belt-and-braces: a (sub)cooled liquid can never be less dense than
      // sat liquid at Pmid — clamp kills any residual vapor-root escape.
      if (rho < rhoFmid) rho = rhoFmid;
    }
    push('liquidLine', lineVolume(lines.liquid.innerDiameter, lines.liquid.length), rho);
  }

  // ---- Two-phase line ----------------------------------------------------
  // Slip-corrected Zivi mean density at the evaporator-inlet quality x4,
  // evaluated with the saturated-phase densities at Pe.
  if (lines?.twoPhase && lines.twoPhase.length > 0) {
    if (marches?.twoPhase) {
      pushSegmented('twoPhaseLine', 'twoPhase', marches.twoPhase);
    } else {
      const x4 = qualityAt(props, fluid, state.Pe, state.h4, 'liquid');
      const mean = ziviMeanDensity(x4, rhoGe, rhoFe);
      push('twoPhaseLine', lineVolume(lines.twoPhase.innerDiameter, lines.twoPhase.length), mean);
    }
  }

  // ---- Evaporator internal volume ---------------------------------------
  // Mean liquid fraction 1 − ᾱ over x ∈ [x4, 1]; density blends the saturated
  // phases at Pe by that fraction. Higher inlet quality x4 ⇒ less liquid holdup
  // ⇒ lower inventory (monotone by construction).
  if (volumes?.evaporator && volumes.evaporator > 0) {
    const x4 = qualityAt(props, fluid, state.Pe, state.h4, 'liquid');
    const liquidFrac = meanLiquidFraction(x4, 1, rhoGe, rhoFe);
    const mean = twoPhaseDensity(rhoGe, rhoFe, liquidFrac);
    push('evaporator', volumes.evaporator, mean);
  }

  // ---- Condenser internal volume ----------------------------------------
  // Three zones split by per-zone enthalpy change (as a length-share proxy):
  //   desuperheat  h2      → hVapC   (sat vapor @ Pc)   — single-phase vapor
  //   condensing   hVapC   → hLiqC   (sat liquid @ Pc)  — Zivi wet zone
  //   subcooled    hLiqC   → h3                          — single-phase liquid
  if (volumes?.condenser && volumes.condenser > 0) {
    const V = volumes.condenser;
    const hVapC = props.props('H', 'P', state.Pc, 'Q', 1, fluid);
    const hLiqC = props.props('H', 'P', state.Pc, 'Q', 0, fluid);
    const rhoGc = props.props('D', 'P', state.Pc, 'Q', 1, fluid);
    const rhoFc = props.props('D', 'P', state.Pc, 'Q', 0, fluid);

    const dhDesup = Math.max(0, state.h2 - hVapC);
    const dhCond = Math.max(0, hVapC - hLiqC);
    const dhSub = Math.max(0, hLiqC - state.h3);
    const dhTot = dhDesup + dhCond + dhSub;

    let mean: number;
    if (dhTot <= 0) {
      // Degenerate (should not happen at a real condensing state): fall back to
      // the condensing-zone Zivi mean density.
      mean = ziviMeanDensity(0.5, rhoGc, rhoFc);
    } else {
      // Vapor-zone representative density: mean of discharge vapor and sat vapor.
      const rhoDesup = 0.5 * (props.props('D', 'P', state.Pc, 'H', state.h2, fluid) + rhoGc);
      // Wet-zone Zivi mean density over the full condensing span x ∈ [0, 1].
      const rhoWet = meanZiviDensityOverSpan(0, 1, rhoGc, rhoFc);
      // Subcooled-zone representative density: mean of sat liquid and outlet.
      const rhoSub = 0.5 * (rhoFc + props.props('D', 'P', state.Pc, 'H', state.h3, fluid));
      // Volume-share ≈ enthalpy-share (uniform flux assumption); charge is the
      // Σ ρ_zone·V_zone, so mean density is the enthalpy-weighted mean.
      const massPerVol =
        (dhDesup * rhoDesup + dhCond * rhoWet + dhSub * rhoSub) / dhTot;
      mean = massPerVol;
    }
    push('condenser', V, mean);
  }

  const total = items.reduce((acc, it) => acc + it.mass, 0);
  return { total, items };
}

/**
 * Mean Zivi mixture density over a quality span [xLo, xHi], using the same
 * composite trapezoidal rule as the evaporator liquid-fraction integral. Used
 * for the condenser wet (condensing) zone.
 */
function meanZiviDensityOverSpan(
  xLo: number,
  xHi: number,
  rhoG: number,
  rhoF: number,
): number {
  const lo = Math.max(0, Math.min(1, xLo));
  const hi = Math.max(0, Math.min(1, xHi));
  if (hi <= lo) return ziviMeanDensity(lo, rhoG, rhoF);
  const n = QUADRATURE_POINTS;
  let sum = 0;
  for (let i = 0; i <= n; i++) {
    const x = lo + ((hi - lo) * i) / n;
    const w = i === 0 || i === n ? 0.5 : 1;
    sum += w * ziviMeanDensity(x, rhoG, rhoF);
  }
  return sum / n;
}
