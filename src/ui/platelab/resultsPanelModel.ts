/**
 * Pure, display-ready presentation for Plate Lab results.
 *
 * The renderer supplies the result and the input provenance paired with that
 * result.  This module never reads live Plate inputs, mesh bounds, graph nodes,
 * or cycle output, so later edits cannot silently rewrite an older result's
 * interpretation.  The returned model contains no voxel arrays or result
 * reference and is therefore safe to memoize without retaining a large grid.
 */
import type {
  BathResult,
  BoilingCorrelation,
  BindingConstraint,
  ChannelResult,
  ContactSourceResult,
  FloodedChargeResult,
  PlateChannelsResult,
  PlateSimResult,
  SimWarning,
  SolveForResult,
  TecStageResult,
} from '../../engine/types';
import type { PlateResultPresentationProvenance } from '../../store/plateMeshState';
import {
  fmt,
  fmtBoiloff,
  fmtChfRatio,
  fmtDeltaP,
  fmtK,
  fmtP,
  fmtQ,
  fmtRes,
  fmtT,
  fmtTimeToDry,
  toGs,
} from '../units';
import { BATH_CHF_CRIT_RATIO, BATH_CHF_WARN_RATIO } from '../../engine/plate/bath/outputs';
import { BATH_WARNING_CODES } from '../../engine/plate/bath/warnings';
import { TEC_WARNING_CODES } from '../../engine/plate/tec/warnings';
import { junctionEstimates } from './geometry';
import { BATH_SELECTIONS } from './platePanelModel';

export type PlateResultTone = 'default' | 'hot' | 'ok' | 'warning' | 'critical';

export interface PlateResultRow {
  label: string;
  value: string;
  tone: PlateResultTone;
  tooltip?: string;
  /** Render the value as a compact status badge instead of ordinary text. */
  chip?: boolean;
  /** Match a `<dd title>` contract instead of the default `<dt title>`. */
  tooltipOnValue?: boolean;
}

export interface PlateResultHint {
  text: string;
  tooltip?: string;
  chip?: boolean;
}

export interface PlateChannelTableRow {
  id: string;
  mdotGs: string;
  deltaPKpa: string;
  exit: string;
  dryout: string;
  dryoutTone: PlateResultTone;
  dryoutTooltip: string;
  dryoutChip: boolean;
  hMean: string;
  chargeG: string;
}

export interface PlateChannelsPresentation {
  metrics: PlateResultRow[];
  txvLine: PlateResultHint | null;
  table: PlateChannelTableRow[];
  accuracy: PlateResultHint;
}

export interface PlateFloodedPresentation {
  rows: PlateResultRow[];
  hint: string | null;
}

export interface PlateBathPresentation {
  title: string;
  rows: PlateResultRow[];
}

export interface PlateTecStagePresentation {
  title: string;
  rows: PlateResultRow[];
}

export interface PlateTecPresentation {
  /** Per-stage readouts (Tc/Th/Qh/COP …). Empty on a degraded (no-steady-state) result. */
  stages: PlateTecStagePresentation[];
  /**
   * A degraded-state framing when a TEC was configured but no valid stage was produced:
   * thermal runaway renders "TEC removed — no steady state" (the γ-recorded wording), so the
   * finite degraded field above is not read as a normal operating point.
   */
  note: string | null;
}

export interface PlateSolveForPresentation {
  rows: PlateResultRow[];
  /**
   * Honest caveat when the solve did not converge; null on a clean solve. Echoes the engine
   * warning's wording ("a lower bound") without restating solver constants — the SOLVEFOR_*
   * warning itself rides the standard warning list and is not duplicated here.
   */
  note: string | null;
  /**
   * D-V5-5: shown when the COUPLED module produced this result (the `loop` block is present) — the
   * allowable already incorporates the loop capacity because the cycle was re-solved at each
   * candidate load. When the loop capacity binds (bindingConstraint === 'loop'), the second sentence
   * states the cycle has no sub-critical operating point above the load. null otherwise (a
   * plate-local solve-for carries no loop block, so no advisory).
   */
  advisory: string | null;
}

export interface PlateResultsReadyPresentation {
  kind: 'ready';
  main: PlateResultRow[];
  junctions: PlateResultRow[];
  /** null means the optional result field was absent; [] preserves a present empty field. */
  contacts: PlateResultRow[] | null;
  /** E5γ solve-for-power readout — present IFF the result carried `solveForResult`. */
  solveFor: PlateSolveForPresentation | null;
  channels: PlateChannelsPresentation | null;
  flooded: PlateFloodedPresentation | null;
  bath: PlateBathPresentation | null;
  /** E7γ TEC stage readouts (or the degraded runaway framing). null ⇒ no TEC on this result. */
  tec: PlateTecPresentation | null;
  warnings: SimWarning[];
}

export type PlateResultsPresentation =
  | { kind: 'empty'; message: string }
  | { kind: 'failed'; error: string; warnings: SimWarning[] }
  | PlateResultsReadyPresentation;

export interface PlateApplyStatus {
  ok: boolean;
  reason?: string;
}

export interface PlateApplyStatusPresentation {
  text: string;
  tone: 'ok' | 'critical';
}

const plainRow = (
  label: string,
  value: string,
  tone: PlateResultTone = 'default',
  tooltip?: string,
  tooltipOnValue = false,
): PlateResultRow => ({
  label,
  value,
  tone,
  ...(tooltip === undefined ? {} : { tooltip }),
  ...(tooltipOnValue ? { tooltipOnValue: true } : {}),
});

function mainRows(result: PlateSimResult): PlateResultRow[] {
  const dTtoCoolant = result.Rjc * result.totalPower;
  const balancePct = result.energyBalance.relError * 100;
  const balanceOk = Number.isFinite(balancePct) && Math.abs(balancePct) < 1;
  return [
    plainRow('T max', fmtT(result.Tmax), 'hot'),
    plainRow('T base avg', fmtT(result.TbaseAvg)),
    plainRow('R j–c', fmtRes(result.Rjc)),
    plainRow('ΔT to coolant', fmtK(dTtoCoolant)),
    plainRow('Total power', `${fmt(result.totalPower, 0)} W`),
    plainRow('Wetted area', `${fmt(result.wettedArea * 1e4, 1)} cm²`),
    plainRow(
      'Energy balance',
      Number.isFinite(balancePct) ? `${fmt(balancePct, 2)} %` : '—',
      balanceOk ? 'ok' : 'warning',
    ),
    plainRow('Iterations', fmt(result.iterations, 0)),
  ];
}

function junctionRows(
  result: PlateSimResult,
  provenance: PlateResultPresentationProvenance | null,
): PlateResultRow[] {
  if (!provenance || result.solid.length === 0 || result.T.length !== result.solid.length) {
    return [];
  }
  // Voxelization pins grid.origin to the solve mesh's bounding-box minimum.
  // Heat-source coordinates are local to that same minimum, so live meshBounds
  // are both redundant and incorrect for an older result.
  return junctionEstimates(
    result.grid,
    result.solid,
    result.T,
    result.grid.origin,
    provenance.loadSources,
  ).map((junction) =>
    plainRow(
      junction.label,
      junction.columns > 0 ? fmtT(junction.meanT) : '—',
      'default',
      `mean of ${junction.columns} loaded voxel columns`,
    ),
  );
}

function contactRows(entry: ContactSourceResult, index: number): PlateResultRow[] {
  const label = entry.label && entry.label.length > 0 ? entry.label : `source ${index + 1}`;
  // D-V4-1: the headline junction is the PEAK (what "Max junction temperature" means — the
  // solve-for limit constrains it) with the MEAN alongside; the gap is the die's spatial hot spot.
  // junctionTempPeak ≥ junctionTemp always. Composed-with-variable readout ⇒ manifest-exempt (the
  // slice-hover precedent), but byte-mirrored to the native results panel. The junction rise above
  // the mean base (Δ over base) moves to the tooltip.
  const value = `${fmtT(entry.junctionTempPeak)} peak · ${fmtT(entry.junctionTemp)} avg`;
  const dT = fmt(entry.junctionTemp - entry.TbaseAvg, 1);
  // E8β (D-E8-4): a meshed on-slab source shows its split TIMs + spread ratio (presence-gated on
  // `onIhs`) instead of a lumped R″; a second muted "on IHS" row surfaces the meshed extras.
  if (entry.onIhs) {
    const tooltip =
      `meshed IHS · TIM1 ${fmt(entry.tim1R ?? 0, 1)} / TIM2 ${fmt(entry.tim2R ?? 0, 1)} K·mm²/W · ` +
      `spread ×${fmt(entry.spreadRatio ?? 1, 2)} over ${fmt(entry.appliedPower, 1)} W · +${dT} K over mean base`;
    return [
      plainRow(label, value, 'hot', tooltip),
      plainRow(
        'on IHS',
        `×${fmt(entry.spreadRatio ?? 1, 2)} spread · TIM1 ${fmt(entry.tim1R ?? 0, 1)} / TIM2 ${fmt(entry.tim2R ?? 0, 1)} K·mm²/W`,
        'default',
        tooltip,
      ),
    ];
  }
  const tooltip =
    `R″ ${fmt(entry.contactResistance, 1)} K·mm²/W over ${fmt(entry.appliedPower, 1)} W · +${dT} K over mean base`;
  return [plainRow(label, value, 'hot', tooltip)];
}

// E5γ (D-E5-6) solve-for-power readout. Present IFF the result carried `solveForResult` (the
// engine's presence rule: solveFor input present AND its label matched exactly one rect — the
// SOLVEFOR_BAD_SOURCE path emits none, so no section). `allowablePower`/`achievedJunctionTemp`
// are finite-guarded optionals (absent on a degenerate path). The SOLVEFOR_* warnings ride the
// standard warning list and are NOT duplicated here; the honest not-converged framing is a short
// note echoing the warning's wording, never a restated solver constant.
// D-V4-8: human label for the pool-boiling binding constraint. Byte-mirrored with the native
// bindingConstraintLabel (results_panel_model.cpp); the three literals are manifest-pinned.
function bindingConstraintLabel(bc: BindingConstraint): string {
  switch (bc) {
    case 'chf':
      return 'critical heat flux';
    case 'filmBoiling':
      return 'film boiling';
    // D-V5-5: the coupled binder — the die is under its junction limit; the loop capped the power.
    case 'loop':
      return 'loop capacity';
    default:
      return 'junction temperature';
  }
}

function solveForPresentation(sfr: SolveForResult): PlateSolveForPresentation {
  const rows: PlateResultRow[] = [
    plainRow(
      'Allowable power',
      sfr.allowablePower !== undefined ? `${fmt(sfr.allowablePower, 0)} W` : '—',
      sfr.converged ? 'default' : 'warning',
    ),
    plainRow(
      'Achieved junction',
      sfr.achievedJunctionTemp !== undefined ? fmtT(sfr.achievedJunctionTemp) : '—',
    ),
  ];
  // D-V4-8: which constraint bound the allowable power — present-IFF a pool-boiling mode ran the
  // solve-for. A burnout bound (CHF / film boiling / loop capacity) is toned as a warning: the die
  // honestly sits below the junction limit, so the power was capped by the pool or the loop, not
  // the die.
  if (sfr.bindingConstraint !== undefined) {
    rows.push(
      plainRow(
        'Binding constraint',
        bindingConstraintLabel(sfr.bindingConstraint),
        sfr.bindingConstraint === 'junction' ? 'default' : 'warning',
      ),
    );
  }
  // D-V5-5: coupled loop readout — present-IFF the COUPLED module produced this result (the cycle
  // was re-solved at each candidate load, so the pool state IS the cycle's cold-loop state at the
  // allowable). Pool pressure in bar, pool temperature in °C, and the cycle solver's residual in the
  // cycle-results exponential style (byte-mirrored with the native results panel; the labels are
  // manifest-pinned).
  // MINOR-1 (v0.5 review): surface loop.cycleConverged — the honesty gap v0.5 exists to close. On the
  // infeasible-at-zero edge the finish() forward-solve re-solves the cycle at an INFEASIBLE load, so
  // the loop block carries a diverged Newton iterate whose poolPressure/poolTemp are NOT a real
  // operating point (a plausible-looking sub-critical pressure would contradict the advisory). Suppress
  // the pool rows to '—' when the cycle did not converge, and tone the Cycle residual as a warning —
  // the residual is then the honest non-converged tell.
  if (sfr.loop !== undefined) {
    const cycleConverged = sfr.loop.cycleConverged;
    rows.push(
      plainRow('Pool pressure', cycleConverged ? fmtP(sfr.loop.poolPressure) : '—'),
      plainRow('Pool temperature', cycleConverged ? fmtT(sfr.loop.poolTemp) : '—'),
      plainRow(
        'Cycle residual',
        Number.isFinite(sfr.loop.cycleResidual) ? sfr.loop.cycleResidual.toExponential(2) : '—',
        cycleConverged ? 'default' : 'warning',
      ),
    );
  }
  rows.push(
    plainRow('Method', sfr.method === 'affine' ? 'affine (closed form)' : 'bisection'),
    plainRow('Solves', fmt(sfr.solves, 0)),
    {
      label: 'Convergence',
      value: sfr.converged ? 'converged' : 'not converged',
      tone: sfr.converged ? 'ok' : 'warning',
      chip: true,
    },
  );
  const note = sfr.converged
    ? null
    : sfr.allowablePower !== undefined
      ? 'Not converged: the allowable power is a lower bound.'
      : 'Not converged: solved at the input powers.';
  // D-V5-5: the advisory is COUPLED-only now — gated on the loop block (present-IFF the coupled
  // module ran, which supersedes the 0.4.2 plate-local "verify loop capacity" caveat by actually
  // re-solving the cycle at each candidate). The loop-binding case adds the honest "no sub-critical
  // operating point" line. Both literals are manifest-pinned and byte-mirrored with the native panel.
  const advisory =
    sfr.loop !== undefined
      ? sfr.bindingConstraint === 'loop'
        ? 'Allowable incorporates loop capacity — the cycle was re-solved at each candidate load.' +
          ' Loop capacity binds: the cycle has no sub-critical operating point above this load.'
        : 'Allowable incorporates loop capacity — the cycle was re-solved at each candidate load.'
      : null;
  return { rows, note, advisory };
}

function correlationAccuracy(correlation: BoilingCorrelation | null): PlateResultHint {
  switch (correlation) {
    case 'gungorWinterton':
      return {
        text: 'boiling h: Gungor-Winterton ±20–25% class',
        tooltip: 'Gungor–Winterton boiling-h correlation accuracy class',
        chip: true,
      };
    case 'kandlikar':
      return {
        text: 'boiling h: Kandlikar ±20–25% class',
        tooltip: 'Kandlikar boiling-h correlation accuracy class',
        chip: true,
      };
    case null:
      return {
        text: 'boiling h: ±20–25% correlation class',
        tooltip: 'Flow-boiling correlation accuracy class',
        chip: true,
      };
  }
}

function channelTableRow(channel: ChannelResult): PlateChannelTableRow {
  // E7β single-phase / E7ζ supercritical: no quality/dryout — the exit column carries the sensible
  // exit temperature (Tf[last], the last-bin fluid temperature) and the dryout column is inert.
  const isSinglePhase = channel.phase === 'singlePhase';
  const isSupercritical = channel.phase === 'supercritical';
  const isSensible = isSinglePhase || isSupercritical;
  const exit = isSensible
    ? `${fmt(channel.Tf.length > 0 ? channel.Tf[channel.Tf.length - 1] : Number.NaN, 1)} K`
    : channel.exitQuality !== null
      ? `x ${fmt(channel.exitQuality, 2)}`
      : `SH ${fmt(channel.exitSuperheat, 1)} K`;
  return {
    id: String(channel.id),
    mdotGs: fmt(toGs(channel.mdot), 2),
    deltaPKpa: fmt(channel.dP / 1e3, 1),
    exit,
    dryout: isSensible ? '—' : channel.dryout ? 'dryout' : '—',
    dryoutTone: channel.dryout ? 'warning' : 'default',
    dryoutTooltip: isSupercritical
      ? 'supercritical — no dryout'
      : isSinglePhase
        ? 'single-phase — no dryout'
        : `dryout margin ${fmt(channel.dryoutMarginK, 1)} K`,
    dryoutChip: !isSensible && channel.dryout,
    hMean: fmt(channel.hMean, 0),
    chargeG: fmt(channel.charge * 1e3, 3),
  };
}

function channelsPresentation(
  channels: PlateChannelsResult,
  provenance: PlateResultPresentationProvenance | null,
): PlateChannelsPresentation {
  const isSinglePhase = channels.phase === 'singlePhase';
  // E7ζ: the supercritical march is sensible too (exit TEMPERATURE, no superheat/quality).
  const isSupercritical = channels.phase === 'supercritical';
  const isSensible = isSinglePhase || isSupercritical;
  const metrics: PlateResultRow[] = [plainRow('Plate duty', fmtQ(channels.duty))];
  const cycle = provenance?.channelCycleContext ?? null;
  if (cycle) {
    const dutyWarn =
      cycle.loopQevap > 0 &&
      Math.abs(channels.duty - cycle.loopQevap) / cycle.loopQevap > 0.05;
    metrics.push(
      plainRow(
        'vs loop Q_evap',
        `plate ${fmtQ(channels.duty)} vs loop ${fmtQ(cycle.loopQevap)}`,
        dutyWarn ? 'warning' : 'default',
        "Plate-computed refrigerant duty vs the cycle's evaporator load",
        true,
      ),
    );
  }
  metrics.push({
    label: 'Convergence',
    value: channels.converged ? 'converged' : 'not converged',
    tone: channels.converged ? 'ok' : 'warning',
    chip: true,
  });
  metrics.push(plainRow('Total ΔP', fmtDeltaP(channels.totalDP)));
  // E7β single-phase / E7ζ supercritical: the meaningful output is the mixed exit TEMPERATURE
  // (no superheat/quality).
  if (isSensible) {
    if (channels.mixedExitTemperature !== undefined) {
      metrics.push(plainRow('Mixed exit T', fmtT(channels.mixedExitTemperature)));
    }
  } else {
    metrics.push(plainRow('Mixed exit SH', fmtK(channels.mixedExitSuperheat)));
  }

  const txvLine =
    isSensible || cycle?.txvSuperheat === null || cycle?.txvSuperheat === undefined
      ? null
      : {
          text:
            `exit SH vs TXV setpoint: ${fmtK(channels.mixedExitSuperheat)} vs ` +
            `${fmtK(cycle.txvSuperheat)} ` +
            `(${fmtK(channels.mixedExitSuperheat - cycle.txvSuperheat)} off)`,
          tooltip:
            'Discrepancy against the TXV setpoint — a readout only; never written back to the valve.',
        };

  return {
    metrics,
    txvLine,
    table: channels.channels.map(channelTableRow),
    accuracy: isSupercritical
      ? supercriticalAccuracy()
      : isSinglePhase
        ? singlePhaseAccuracy()
        : correlationAccuracy(provenance?.channelsCorrelation ?? null),
  };
}

/** Single-phase waterblock accuracy class hint (no boiling correlation; no solver constants). */
function singlePhaseAccuracy(): PlateResultHint {
  return {
    text: 'single-phase h: fully-developed laminar (conservative)',
    tooltip:
      'Single-phase waterblock h uses the fully-developed laminar Nusselt number — it under-predicts h in short entrance-dominated channels, so the die temperature is over-predicted (conservative).',
    chip: true,
  };
}

/** E7ζ supercritical accuracy class hint — the EXPERIMENTAL badge (no solver constants). */
function supercriticalAccuracy(): PlateResultHint {
  return {
    text: 'supercritical h: Jackson correlation (EXPERIMENTAL)',
    tooltip:
      'Supercritical sCO₂ h uses the Jackson property-ratio correlation — EXPERIMENTAL: near the pseudo-critical point and past the deterioration onset the uncertainty grows well beyond the two-phase correlation classes; treat the SC_* warnings as part of the answer.',
    chip: true,
  };
}

function floodedPresentation(flooded: FloodedChargeResult): PlateFloodedPresentation {
  return {
    rows: [
      plainRow('Liquid level', `${fmt(flooded.levelFraction * 100, 1)} %`),
      plainRow('Swell', `${fmt(flooded.swellFraction * 100, 1)} %`),
      plainRow('Liquid mass', `${fmt(flooded.liquidMassKg * 1e3, 1)} g`),
      plainRow('CHF ratio', `${fmt(flooded.chfRatio * 100, 1)} %`),
    ],
    hint: flooded.converged ? null : 'level did not converge',
  };
}

/**
 * The bath section title for a (family, fluid): the BATH_SELECTIONS picker label, single-sourced.
 * When the fluid is absent/unlisted the fallback is FAMILY-GENERIC — never a fluid-specific guess:
 * "LN2 pot" (Nitrogen) would mislabel a Water/Novec nucleatePool bath, so the nucleatePool fallback
 * is the family-generic "Nucleate pool" (ui#4 / regress#2). naturalConvection ships one fluid
 * (dry-ice/IPA), so its "Dry-ice bath" fallback is already family-generic.
 */
function bathTitle(bath: BathResult, fluid: string | null): string {
  const entry = fluid
    ? BATH_SELECTIONS.find((e) => e.family === bath.family && e.fluid === fluid)
    : undefined;
  if (entry) return entry.label;
  return bath.family === 'naturalConvection' ? 'Dry-ice bath' : 'Nucleate pool';
}

// E7δ/ε bath readouts (BathResult). Level/area/duty always; the LN2-only boil-off / time-to-dry /
// CHF-margin / peak-superheat and the dry-ice-only bath temperature are present iff the solve set
// them (the D-E7-7 present-IFF-family rule — a non-finite guarded scalar is simply absent). E7ε:
// on a CLOSED loop (BATH_CONDENSER_ASSUMED) the boil-off is reinterpreted as a vapor-generation
// rate and the condenser duty is surfaced (derived ≡ poolDuty, in the UI — never a new engine
// field); time-to-dry is naturally absent (the pool is not consumed).
function bathPresentation(
  bath: BathResult,
  warnings: readonly SimWarning[],
  fluid: string | null,
): PlateBathPresentation {
  // Key on the registry code constant, not a bare string literal, so a code rename is caught at
  // compile/test time rather than silently breaking the relabel (ui NOTE 7).
  const closed = warnings.some((w) => w.code === BATH_WARNING_CODES.BATH_CONDENSER_ASSUMED);
  const rows: PlateResultRow[] = [
    plainRow('Liquid level', `${fmt(bath.levelFraction * 100, 1)} %`),
    plainRow('Submerged area', `${fmt(bath.submergedArea * 1e4, 1)} cm²`),
    plainRow('Pool duty', fmtQ(bath.poolDuty)),
  ];
  if (closed) {
    // Condenser duty ≡ pool duty (definitional for an ideal condenser — derived here, not stored).
    rows.push(
      plainRow('Condenser duty', fmtQ(bath.poolDuty), 'default', 'Ideal condenser: duty ≡ pool duty'),
    );
  }
  if (bath.boiloffLh !== undefined) {
    rows.push(plainRow(closed ? 'Vapor generation' : 'Boil-off', fmtBoiloff(bath.boiloffLh)));
  }
  if (bath.timeToDryS !== undefined) {
    rows.push(plainRow('Time to dry', fmtTimeToDry(bath.timeToDryS)));
  }
  if (bath.chfRatio !== undefined) {
    const tone: PlateResultTone =
      bath.chfRatio >= BATH_CHF_CRIT_RATIO
        ? 'critical'
        : bath.chfRatio >= BATH_CHF_WARN_RATIO
          ? 'warning'
          : 'default';
    rows.push(plainRow('CHF margin', fmtChfRatio(bath.chfRatio), tone));
  }
  if (bath.peakWallSuperheat !== undefined) {
    rows.push(plainRow('Peak wall superheat', fmtK(bath.peakWallSuperheat)));
  }
  if (bath.Tbath !== undefined) rows.push(plainRow('Bath temperature', fmtT(bath.Tbath)));
  return { title: bathTitle(bath, fluid), rows };
}

// E7γ TEC stage readouts (TecStageResult). Per stage: current, Tc, Th, Qc, Qh, COP (COP present
// iff P_elec > 0). Present IFF a TEC solve produced valid stages; on THERMAL RUNAWAY the stages are
// absent and the finite degraded field is NOT a steady state — render the γ-recorded framing.
function tecStageRows(stage: TecStageResult): PlateResultRow[] {
  const rows: PlateResultRow[] = [
    plainRow('Drive current', `${fmt(stage.current, 2)} A`),
    plainRow('T cold (die)', fmtT(stage.Tc)),
    plainRow('T hot (plate)', fmtT(stage.Th)),
    plainRow('Cooling lift', fmtK(stage.Th - stage.Tc), stage.Th - stage.Tc > 0 ? 'ok' : 'warning'),
    plainRow('Qc pumped', fmtQ(stage.Qc)),
    plainRow('Qh rejected', fmtQ(stage.Qh)),
    plainRow('Electrical power', fmtQ(stage.powerElec)),
  ];
  if (stage.COP !== undefined) rows.push(plainRow('COP', fmt(stage.COP, 2)));
  return rows;
}

function tecPresentation(
  result: PlateSimResult,
): PlateTecPresentation | null {
  const stages = result.tecStages;
  if (stages && stages.length > 0) {
    return {
      stages: stages.map((stage, index) => ({
        title: stage.label && stage.label.length > 0 ? stage.label : `TEC stage ${index + 1}`,
        rows: tecStageRows(stage),
      })),
      note: null,
    };
  }
  // No valid stages, but a TEC was configured: frame WHY it produced no stages so the configured
  // TEC never silently vanishes (only the warning list would otherwise signal it). Both notes key on
  // the registry code constants, not bare strings, so a code rename is caught at build/test (NOTE 7).
  //  - THERMAL_RUNAWAY: no steady state exists (the finite degraded field is not an operating point).
  //  - UNSUPPORTED_MODE: the plate ran on a deferred composition — E1 coupled / single-phase /
  //    supercritical channels or the E4 flooded pool — where the TEC is not applied (bath composes
  //    fully via TecFold and never emits it; 93ca32f/63a9933 emit TEC_UNSUPPORTED_MODE and no
  //    tecStages) — ui NOTE 5.
  if (result.warnings.some((w) => w.code === TEC_WARNING_CODES.TEC_THERMAL_RUNAWAY)) {
    return { stages: [], note: 'TEC removed — no steady state' };
  }
  if (result.warnings.some((w) => w.code === TEC_WARNING_CODES.TEC_UNSUPPORTED_MODE)) {
    return { stages: [], note: 'TEC not applied in this cooling mode' };
  }
  return null;
}

export function presentPlateResults(
  result: PlateSimResult | null,
  running: boolean,
  provenance: PlateResultPresentationProvenance | null,
): PlateResultsPresentation {
  if (!result) {
    return {
      kind: 'empty',
      message: running ? 'Solving…' : 'No plate result yet. Load a mesh and run the plate sim.',
    };
  }
  if (!result.ok) {
    return {
      kind: 'failed',
      error: result.error ?? 'Unknown error',
      warnings: [...result.warnings],
    };
  }
  return {
    kind: 'ready',
    main: mainRows(result),
    junctions: junctionRows(result, provenance),
    contacts: result.contactSources
      ? result.contactSources.flatMap((entry, index) => contactRows(entry, index))
      : null,
    solveFor: result.solveForResult ? solveForPresentation(result.solveForResult) : null,
    channels: result.channels ? channelsPresentation(result.channels, provenance) : null,
    flooded: result.flooded ? floodedPresentation(result.flooded) : null,
    bath: result.bath
      ? bathPresentation(result.bath, result.warnings, provenance?.bathFluid ?? null)
      : null,
    tec: tecPresentation(result),
    warnings: [...result.warnings],
  };
}

export function presentPlateApplyStatus(
  status: PlateApplyStatus | null,
): PlateApplyStatusPresentation | null {
  if (!status) return null;
  if (status.ok) {
    return {
      text: 'Applied duty + ΔP to the cold-plate node — re-run the cycle to see the effect.',
      tone: 'ok',
    };
  }
  return {
    text: status.reason && status.reason.length > 0 ? status.reason : 'Could not apply to the loop.',
    tone: 'critical',
  };
}
