/**
 * E7α.2 — bath outputs + honesty warnings (D-E7-7 / D-E7-21). Turns the runBath readouts into
 * the finite-guarded BathResult decoration and the family caveat warnings. The optional derived
 * scalars are POST-ASSIGNED only when `Number.isFinite` — the golden canonicalizer THROWS on a
 * non-finite scalar, and zero die load (poolDuty → 0) or a degenerate CHF drives timeToDry/
 * chfRatio non-finite on otherwise-valid inputs (D-E7-21). Never a sentinel.
 *
 * Anchoring (D-E7-7 / review physics#10): boil-off and time-to-dry are computed from the
 * POLISHED pool duty (readouts.poolDuty = QFinal at the accepted h), NOT an intermediate lagged Q.
 * Under the adiabatic open-pot model (D-E7-4) steady-state conduction forces Q_liq = Q_die at
 * every level, so ṁ_boil is level-independent and t_dry is NEAR-EXACT (not a lower bound).
 *
 * The message factories are byte-pinned for the native mirror (bath/warnings.ts).
 */
import type { BathResult, SimWarning } from '../../types';
import { BATH_DEFAULT_PRESSURE, type BathSolveReadouts } from './couple';
import {
  BATH_OPEN_ATM_P_HI,
  BATH_OPEN_ATM_P_LO,
  COOPER_PR_FLOOR,
  bathFilmBoilingSuperheatK,
  bathFluidLabel,
} from './fluids';
import {
  bathChfMargin,
  bathCondenserAssumed,
  bathFilmBoilingRisk,
  bathIpaPropsRange,
  bathLowPrCooper,
  bathOpenAtmosphere,
  bathPressurized,
  bathSlurryUncertainty,
  bathSubambientPumped,
} from './warnings';

/** CHF-margin warning threshold (peak pool flux / Zuber CHF) — warn ≥ 0.7, critical ≥ 1.0. */
export const BATH_CHF_WARN_RATIO = 0.7;
/**
 * CHF-margin critical threshold (peak pool flux / Zuber CHF). Single source for the `BATH_CHF_MARGIN`
 * critical severity (bathChfMargin) AND the results-panel CHF-row tone, so the readout colour tracks
 * the emitted-warning severity by construction (ui F1) rather than drifting from a re-hardcoded 1.0.
 */
export const BATH_CHF_CRIT_RATIO = 1.0;
/**
 * DEFAULT nucleate-boiling validity threshold, K, for an unregistered / fluid-less nucleatePool
 * readout. LN2-calibrated (~10 K, ≈ ΔT_CHF on the LN2 boiling curve). A REGISTERED fluid overrides
 * it with its own literature ceiling via BATH_FLUIDS[fluid].filmBoilingSuperheatK (Water ~30, Novec
 * ~25) — the single 10 K constant false-fired on sub-atmospheric water + wetting dielectrics
 * (review physics#2, the [F]-review of D-E7-7's deferred scope-widening).
 */
export const BATH_FILM_BOILING_SUPERHEAT_K = 10;

/**
 * Decorate a bath solve: the present-IFF-solve BathResult (base geometry/duty always, family-
 * specific and non-finite-guarded scalars post-assigned when finite) + the family caveat/honesty
 * warnings. The caller post-assigns `result` onto PlateSimResult.bath and appends `warnings`.
 */
export function decorateBathResult(r: BathSolveReadouts): { result: BathResult; warnings: SimWarning[] } {
  const warnings: SimWarning[] = [];
  const result: BathResult = {
    family: r.family,
    levelFraction: r.levelFraction,
    levelHeightM: r.levelHeightM,
    submergedArea: r.submergedArea,
    poolDuty: r.poolDuty,
  };

  if (r.family === 'naturalConvection') {
    // dry-ice/IPA bath: echo the bath temperature; pin the slurry caveat (D-E7-5).
    if (r.Tbath !== undefined && Number.isFinite(r.Tbath)) result.Tbath = r.Tbath;
    // A film-T left the tabulated IPA band on some submerged face ⇒ properties there were
    // edge-clamped extrapolations (D-E7-5). Pushed BEFORE the slurry caveat.
    if (r.ipaFilmTOutOfBand) warnings.push(bathIpaPropsRange());
    warnings.push(bathSlurryUncertainty());
    return { result, warnings };
  }

  // nucleatePool (LN2 pot / dielectric / water): the D-E7-24-rev loop + pressure-semantics
  // warning matrix REPLACES the α unconditional open-atmosphere emission. Exactly ONE caveat is
  // pinned in the α open-atmosphere slot (position preserved so the pre-ε goldens, open @ 101325
  // Pa, stay byte-identical). closed ⇒ ideal condenser; open ⇒ open-atm / sub-ambient / pressurized
  // keyed on the pool pressure band.
  const closed = r.loopClosed === true;
  const P = r.pressurePa ?? BATH_DEFAULT_PRESSURE;
  // Per-fluid vessel label so the family caveats name the actual fluid, not "LN2 pot" (review
  // physics#1). Nitrogen ⇒ "LN2 pot" (byte-preserves the pre-ε goldens); fluid-less ⇒ "nucleate pool".
  const label = bathFluidLabel(r.fluid);
  if (closed) {
    warnings.push(bathCondenserAssumed());
  } else if (P >= BATH_OPEN_ATM_P_LO && P <= BATH_OPEN_ATM_P_HI) {
    warnings.push(bathOpenAtmosphere(label));
  } else if (P < BATH_OPEN_ATM_P_LO) {
    warnings.push(bathSubambientPumped(P));
  } else {
    warnings.push(bathPressurized(P)); // P > BATH_OPEN_ATM_P_HI
  }
  // Correlation-envelope floor (D-E7-24 rev): pr below the Cooper fitted database ⇒ the boiling
  // coefficient is an extrapolation. Emitted right after the pressure-semantics caveat.
  if (r.pr !== undefined && r.pr < COOPER_PR_FLOOR) {
    warnings.push(bathLowPrCooper(r.pr, COOPER_PR_FLOOR));
  }

  // Peak wall superheat + film-boiling caution (per-fluid nucleate validity, review physics#2).
  if (r.peakWallSuperheat !== undefined && Number.isFinite(r.peakWallSuperheat)) {
    result.peakWallSuperheat = r.peakWallSuperheat;
    const filmThresholdK = bathFilmBoilingSuperheatK(r.fluid, BATH_FILM_BOILING_SUPERHEAT_K);
    if (r.peakWallSuperheat > filmThresholdK) {
      warnings.push(bathFilmBoilingRisk(label, r.peakWallSuperheat, filmThresholdK));
    }
  }

  // Boil-off (kg/s + L/h) anchored to the polished pool duty (D-E7-7). For a CLOSED loop these are
  // kept but REINTERPRETED as the vapor-generation rate (same numbers, same fields — the UI
  // relabels), and time-to-dry is ABSENT (the loop does not deplete, D-E7-22 post-assign rule).
  if (r.hfg !== undefined && r.hfg > 0) {
    const mdotBoil = r.poolDuty / r.hfg; // kg/s
    if (Number.isFinite(mdotBoil)) {
      result.boiloffKgS = mdotBoil;
      if (r.rhoLiq > 0) {
        const boiloffLh = (mdotBoil / r.rhoLiq) * 1000 * 3600; // kg/s → L/h
        if (Number.isFinite(boiloffLh)) result.boiloffLh = boiloffLh;
      }
      // t_dry = m_poured / ṁ_boil = m_poured·hfg/Q_liq; non-finite when poolDuty → 0 (D-E7-21).
      // Suppressed for a closed loop (D-E7-22): closed ⇒ timeToDry ABSENT via the post-assign rule.
      if (!closed) {
        const timeToDryS = r.mPoured / mdotBoil;
        if (Number.isFinite(timeToDryS)) result.timeToDryS = timeToDryS;
      }
    }
  }

  // CHF margin (peak pool flux / Zuber CHF); non-finite when CHF is unavailable (D-E7-21).
  // qCHF = 0 for Novec 649 (CoolProp 6.6.0 has no σ for it ⇒ Zuber CHF unavailable) ⇒ chfRatio
  // is ABSENT on a Novec result while present on Water/Nitrogen — deliberate, not an omission bug.
  if (r.peakQpp !== undefined && r.qCHF !== undefined && r.qCHF > 0) {
    const chfRatio = r.peakQpp / r.qCHF;
    if (Number.isFinite(chfRatio)) {
      result.chfRatio = chfRatio;
      if (chfRatio >= BATH_CHF_WARN_RATIO) warnings.push(bathChfMargin(label, chfRatio));
    }
  }

  return { result, warnings };
}
