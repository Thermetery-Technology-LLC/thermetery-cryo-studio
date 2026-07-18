/**
 * Worker-side prep for the E1 per-channel march: builds the saturation table
 * that `runPlateSim` needs when `PlateSimInput.channels` is present, and
 * resolves an optional inlet-quality spec into `inletEnthalpy` (the plate
 * module itself stays CoolProp-free — it only ever sees a finished SatTable).
 *
 * Pure-ish: takes a PropsAPI + PlateSimInput, returns a (possibly copied)
 * input, a table (or null), and warnings. Never mutates the input it is
 * given. All PropsAPI failures are caught here — this function never throws.
 */
import { bathFluidUsesTable } from '../plate/bath/fluids';
import { buildSatTable, makeSatInterp } from '../plate/channels/satTable';
import { buildLiquidPropTable } from '../plate/channels/singlePhase/liquidTable';
import { buildSupercriticalPropTable } from '../plate/channels/supercritical/propTable';
import { scPropsRange, scSubcriticalPressure } from '../plate/channels/supercritical/warnings';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { LiquidPropTable, PlateSimInput, SatTable, SimWarning, SupercriticalPropTable } from '../types';

/** SimWarning code emitted when the saturation table cannot be built at all. */
export const CHANNEL_TABLE_MISSING = 'CHANNEL_TABLE_MISSING';

/** Table range: [0.4·inletPressure, 1.6·inletPressure] (buildSatTable clamps further). */
const RANGE_LO_FACTOR = 0.4;
const RANGE_HI_FACTOR = 1.6;

export interface ChannelsPrepResult {
  input: PlateSimInput;
  table: SatTable | null;
  warnings: SimWarning[];
}

/**
 * Prepare a `runPlateSim` call for the E1 per-channel path.
 *
 *  - `input.channels` absent ⇒ verbatim pass-through, no table, no warnings.
 *  - Otherwise builds a saturation table spanning the requested inlet
 *    pressure (buildSatTable clamps internally to the fluid's valid range).
 *  - If the table build fails (or any other PropsAPI call throws), returns
 *    `table: null` with a critical CHANNEL_TABLE_MISSING warning — the caller
 *    (plate/index.ts) then emits its own E0-fallback warning, so this
 *    function's warning is the ONLY extra one added for a failed build.
 *  - If `channels.inletQuality` is present, resolves it to `inletEnthalpy` via
 *    the built table's interpolator and returns a COPY of `input` (the
 *    original object and its `channels` sub-object are never mutated).
 */
export function prepareChannelsRun(props: PropsAPI, input: PlateSimInput): ChannelsPrepResult {
  const channels = input.channels;
  if (!channels) {
    return { input, table: null, warnings: [] };
  }

  try {
    const pLo = RANGE_LO_FACTOR * channels.inletPressure;
    const pHi = RANGE_HI_FACTOR * channels.inletPressure;
    const { table, warnings } = buildSatTable(props, channels.refrigerant, pLo, pHi);

    if (!table) {
      return { input, table: null, warnings };
    }

    if (channels.inletQuality !== undefined) {
      const interp = makeSatInterp(table);
      const sample = interp.at(channels.inletPressure);
      const x = Math.min(1, Math.max(0, channels.inletQuality));
      const h = sample.hF + x * sample.hfg;
      const copiedInput: PlateSimInput = {
        ...input,
        channels: { ...channels, inletEnthalpy: h },
      };
      return { input: copiedInput, table, warnings };
    }

    return { input, table, warnings };
  } catch (err) {
    const message = err instanceof PropsError ? err.message : err instanceof Error ? err.message : String(err);
    return {
      input,
      table: null,
      warnings: [
        {
          code: CHANNEL_TABLE_MISSING,
          severity: 'critical',
          message: `prepareChannelsRun('${channels.refrigerant}'): ${message}`,
        },
      ],
    };
  }
}

/**
 * Prepare a `runPlateSim` call for the E4/P2 flooded-pool path: builds the
 * saturation table for `input.flooded` over the same relative pressure range
 * (and grid density) the channels prep uses, centered on the pool pressure.
 *
 *  - Not a floodedPool input (or `flooded` absent) ⇒ verbatim pass-through,
 *    no table, no warnings. (A missing `flooded` on a floodedPool input is
 *    the engine's FLOODED_SOURCE_MISSING case — diagnosed in plate/index.ts,
 *    not here.)
 *  - Table build failure ⇒ `table: null` + the builder's own warnings (same
 *    shape as prepareChannelsRun); the engine dispatch turns a null table
 *    into a critical FLOODED_TABLE_MISSING.
 *  - Never mutates or copies the input (nothing to resolve — the pool spec is
 *    already in SI).
 */
export function prepareFloodedRun(props: PropsAPI, input: PlateSimInput): ChannelsPrepResult {
  const flooded = input.flooded;
  if (input.wettedMode !== 'floodedPool' || !flooded) {
    return { input, table: null, warnings: [] };
  }

  try {
    const pLo = RANGE_LO_FACTOR * flooded.pressure;
    const pHi = RANGE_HI_FACTOR * flooded.pressure;
    // D-E8γ-4: the flooded pool closure consumes NO transport column (Cooper: pr + M; Zuber CHF:
    // ρf/ρg/hfg/σ; charge inverse: ρf/ρg/hfg), so build in the 'eos' column mode — an EOS-only
    // fluid (e.g. R1150/Ethylene, whose μ/k return non-finite both phases) is unblocked while
    // R134a etc. (valid transport) come out byte-identical. Channels/bath preps stay 'full'.
    const { table, warnings } = buildSatTable(props, flooded.refrigerant, pLo, pHi, undefined, 'eos');
    return { input, table, warnings };
  } catch (err) {
    const message = err instanceof PropsError ? err.message : err instanceof Error ? err.message : String(err);
    return {
      input,
      table: null,
      warnings: [
        {
          code: CHANNEL_TABLE_MISSING,
          severity: 'critical',
          message: `prepareFloodedRun('${flooded.refrigerant}'): ${message}`,
        },
      ],
    };
  }
}

/** Default open-pot pressure (nucleatePool) used to center the SatTable when `bath.pressure`
 *  is absent (D-E7-4, open atmosphere) — mirrors BATH_DEFAULT_PRESSURE in bath/couple.ts. */
const BATH_DEFAULT_PRESSURE = 101325;

/**
 * Prepare a `runPlateSim` call for the E7α bath path (the `prepareFloodedRun` twin, D-E7-4).
 *
 *  - Not a `bath` input (or `bath` absent) ⇒ verbatim pass-through, no table, no warnings. (A
 *    missing `bath` on a bath input is the engine's BATH_SOURCE_MISSING case — diagnosed in
 *    plate/index.ts, not here.)
 *  - `naturalConvection` bath (dry-ice/IPA): NO saturation table — the natural-convection
 *    closure uses the hardcoded IPA liquid table (bath/ipaProps.ts), wired inside runPlateSim.
 *    Pass-through, no table, no warnings.
 *  - `nucleatePool` bath (LN2 pot): build the pool saturation table over the same relative
 *    pressure range the flooded/channels prep uses, centered on the open-pot pressure (absent ⇒
 *    101325 Pa). A build failure ⇒ `table: null` + the builder's own warnings; the engine
 *    dispatch turns a null table into a critical BATH_TABLE_MISSING (runBath). Never mutates the
 *    input (the pool spec is already SI).
 */
export function prepareBathRun(props: PropsAPI, input: PlateSimInput): ChannelsPrepResult {
  const bath = input.bath;
  if (input.wettedMode !== 'bath' || !bath) {
    return { input, table: null, warnings: [] };
  }
  if (bath.family !== 'nucleatePool') {
    // naturalConvection: IPA liquid table (not CoolProp) — no SatTable to build here.
    return { input, table: null, warnings: [] };
  }
  if (bathFluidUsesTable(bath.fluid)) {
    // E7ε: an embedded-table nucleatePool fluid (e.g. Novec 649) — the engine (plate/index.ts)
    // supplies the embedded BathSatTable, exactly as it supplies the IPA table for
    // naturalConvection. No CoolProp call here (its transport props are unavailable anyway).
    return { input, table: null, warnings: [] };
  }

  const pressure = bath.pressure ?? BATH_DEFAULT_PRESSURE;
  try {
    const pLo = RANGE_LO_FACTOR * pressure;
    const pHi = RANGE_HI_FACTOR * pressure;
    const { table, warnings } = buildSatTable(props, bath.fluid, pLo, pHi);
    return { input, table, warnings };
  } catch (err) {
    const message = err instanceof PropsError ? err.message : err instanceof Error ? err.message : String(err);
    return {
      input,
      table: null,
      warnings: [
        {
          code: CHANNEL_TABLE_MISSING,
          severity: 'critical',
          message: `prepareBathRun('${bath.fluid}'): ${message}`,
        },
      ],
    };
  }
}

/** Table span safety factor over the estimated adiabatic ΔT (headroom for cp variation). */
const SP_RANGE_MARGIN = 1.5;
/** Minimum table span, K — so a zero/low-load single-phase case still gets a usable table. */
const SP_MIN_SPAN_K = 10;

export interface SinglePhasePrepResult {
  input: PlateSimInput;
  liquidTable: LiquidPropTable | null;
  warnings: SimWarning[];
}

/**
 * Prepare a `runPlateSim` call for the E7β single-phase (waterblock) path (D-E7-8/D-E7-9), the
 * `prepareChannelsRun` twin for subcooled liquid:
 *
 *  - `channels` absent OR `channels.phase !== 'singlePhase'` ⇒ verbatim pass-through (the E1 /
 *    other paths own their own prep).
 *  - Otherwise builds a `LiquidPropTable` over `[T_in, T_in + ΔT_max]` at the operating pressure
 *    via CoolProp (R718 Water default). `ΔT_max` is `SP_RANGE_MARGIN × Σpower/(ṁ·cp(T_in))` (the
 *    adiabatic max with headroom), floored at `SP_MIN_SPAN_K`; `buildLiquidPropTable` clamps the
 *    top to just below `Tsat(P)` so every row is unambiguously subcooled liquid.
 *  - Resolves `inletTemperature → inletEnthalpy` (the `inletQuality` precedent): the built table's
 *    low knot `h[0] = h(T_in, P)` overwrites the authored `inletEnthalpy = 0`, so the march starts
 *    exactly at the table's low knot (T(h_in) = T_in). Returns a COPY of `input` (never mutates).
 *  - Build failure (or any PropsAPI throw) ⇒ `liquidTable: null` + a critical `SP_PROPS_RANGE`;
 *    the engine dispatch then degrades to the uniform-h (E0) solve (the E1 table-missing
 *    discipline, D-E7-9).
 */
export function prepareSinglePhaseRun(props: PropsAPI, input: PlateSimInput): SinglePhasePrepResult {
  const channels = input.channels;
  if (!channels || channels.phase !== 'singlePhase') {
    return { input, liquidTable: null, warnings: [] };
  }

  const fluid = channels.refrigerant;
  const Tin = channels.inletTemperature;
  // Dedup (review contracts#1): the prep NEVER emits the terminal SP_PROPS_RANGE — a null table
  // degrades to the uniform-h (E0) path and the engine dispatch (plate/index.ts) is the SOLE
  // emitter of one critical SP_PROPS_RANGE. Emitting it here too would double the code in the
  // result's warning multiset (codes are the gated surface). So every failure path returns a null
  // table with no warning.
  if (Tin === undefined || !Number.isFinite(Tin)) {
    return { input, liquidTable: null, warnings: [] };
  }

  try {
    const P = channels.inletPressure;
    // Estimate the adiabatic ΔT for the table span; a cp read failure just uses the minimum span.
    const totalPower = input.load.sources.reduce((s, r) => s + (r.power > 0 ? r.power : 0), 0);
    let dTest = 0;
    try {
      const cpIn = props.props('C', 'T', Tin, 'P', P, fluid);
      if (channels.mdotTotal > 0 && cpIn > 0) dTest = totalPower / (channels.mdotTotal * cpIn);
    } catch (err) {
      if (!(err instanceof PropsError)) throw err;
    }
    const tHi = Tin + Math.max(SP_MIN_SPAN_K, SP_RANGE_MARGIN * dTest);

    const { table } = buildLiquidPropTable(props, fluid, Tin, tHi, P);
    if (!table) {
      // Build failed — drop buildLiquidPropTable's SP_PROPS_RANGE; the dispatch emits the single
      // terminal one (dedup, review contracts#1).
      return { input, liquidTable: null, warnings: [] };
    }
    // Resolve inletTemperature → inletEnthalpy off the built table's low knot (T(h_in) = T_in).
    const copiedInput: PlateSimInput = {
      ...input,
      channels: { ...channels, inletEnthalpy: table.h[0] },
    };
    return { input: copiedInput, liquidTable: table, warnings: [] };
  } catch {
    // Any PropsAPI throw ⇒ no table; the dispatch emits the single terminal SP_PROPS_RANGE (dedup,
    // review contracts#1). Resilient: the prep never throws out (the E1 table-missing discipline).
    return { input, liquidTable: null, warnings: [] };
  }
}

/** Safety factor on the adiabatic exit-enthalpy rise for the supercritical band top. */
const SC_RANGE_MARGIN = 1.5;
/**
 * Wall allowance ABOVE the adiabatic bulk exit temperature, K. The Jackson closure looks props up
 * at the WALL temperature (ρ_w, h_w), which runs above the bulk — near/past the deterioration
 * onset by hundreds of K — so the band must extend beyond the bulk exit. Beyond the band the
 * clamp-consistent closure (hField.ts) pins the wall state at the band edge (finite, deterministic)
 * and flags SC_PROPS_RANGE (info); the allowance keeps ordinary well-cooled cases un-clamped.
 */
const SC_WALL_ALLOWANCE_K = 100;
/** Minimum supercritical table span, K — a zero/low-load case still straddles Tpc with headroom. */
const SC_MIN_SPAN_K = 60;

export interface SupercriticalPrepResult {
  input: PlateSimInput;
  scTable: SupercriticalPropTable | null;
  warnings: SimWarning[];
}

/**
 * Prepare a `runPlateSim` call for the E7ζ supercritical (sCO2) path (D-E7-25/26 — EXPERIMENTAL),
 * the `prepareSinglePhaseRun` twin for a supercritical fluid:
 *
 *  - `channels` absent OR `channels.phase !== 'supercritical'` ⇒ verbatim pass-through.
 *  - **P > Pcrit validation (the refusal, D-E7-25):** reads `Pcrit(fluid)` from CoolProp; if the
 *    operating pressure is at or below it, emits a CRITICAL `SC_SUBCRITICAL_PRESSURE` and returns a
 *    null table — the engine dispatch then falls through to the bare E0 result (no e7-sc provenance,
 *    no SC_EXPERIMENTAL). This lives HERE (not in the CoolProp-free plate module) because it needs
 *    `Pcrit`; consequently this prep — not the dispatch — is the SOLE emitter of the SC no-table
 *    warnings (the recorded deviation from the β dispatch-is-sole-emitter rule).
 *  - Otherwise builds the dense deterministic `SupercriticalPropTable` over `[T_in, T_in + ΔT_max]`
 *    at the operating pressure via CoolProp (R744 CO2). `ΔT_max = SC_RANGE_MARGIN × Σpower/(ṁ·cp(T_in))`
 *    floored at `SC_MIN_SPAN_K` (wide so the band straddles Tpc and the hot wall); the accuracy-based
 *    refinement + the ≥90% cp-capture assertion live inside `buildSupercriticalPropTable`.
 *  - Resolves `inletTemperature → inletEnthalpy` off the built table's low knot `h[0] = h(T_in, P)`.
 *  - Build failure ⇒ a CRITICAL `SC_PROPS_RANGE` + null table (uniform-h fallback). This prep IS the
 *    emitter (see above), so — unlike the β prep — it does NOT drop the terminal code.
 */
export function prepareSupercriticalRun(props: PropsAPI, input: PlateSimInput): SupercriticalPrepResult {
  const channels = input.channels;
  if (!channels || channels.phase !== 'supercritical') {
    return { input, scTable: null, warnings: [] };
  }

  const fluid = channels.refrigerant;
  const Tin = channels.inletTemperature;
  if (Tin === undefined || !Number.isFinite(Tin)) {
    return { input, scTable: null, warnings: [scPropsRange(fluid, 'inlet temperature missing')] };
  }
  const P = channels.inletPressure;

  // --- P > Pcrit refusal (D-E7-25) --------------------------------------------------------------
  try {
    const Pcrit = props.Pcrit(fluid);
    if (!(P > Pcrit)) {
      return { input, scTable: null, warnings: [scSubcriticalPressure(P, Pcrit)] };
    }
  } catch (err) {
    if (!(err instanceof PropsError)) throw err;
    return { input, scTable: null, warnings: [scPropsRange(fluid, `could not read Pcrit — ${err.message}`)] };
  }

  try {
    const totalPower = input.load.sources.reduce((s, r) => s + (r.power > 0 ? r.power : 0), 0);
    // Band top from the ADIABATIC EXIT ENTHALPY, not cp(T_in): near the pseudo-critical line the
    // inlet cp is spike-inflated (~7 kJ/kgK at 305 K/8 MPa vs ~2 kJ/kgK past the spike), so a
    // Q/(ṁ·cp_in) temperature estimate collapses across the very region the march must traverse.
    // T(h_in + margin·Q/ṁ) via CoolProp's H,P inverse is exact through the spike; the wall
    // allowance then covers the Jackson wall lookups (see SC_WALL_ALLOWANCE_K).
    let tExit = Tin;
    try {
      const hIn = props.props('H', 'T', Tin, 'P', P, fluid);
      if (channels.mdotTotal > 0 && totalPower > 0) {
        const hAdb = hIn + (SC_RANGE_MARGIN * totalPower) / channels.mdotTotal;
        tExit = props.props('T', 'H', hAdb, 'P', P, fluid);
      }
    } catch (err) {
      if (!(err instanceof PropsError)) throw err;
    }
    const tHi = Math.max(Tin + SC_MIN_SPAN_K, tExit + SC_WALL_ALLOWANCE_K);

    const { table, warnings } = buildSupercriticalPropTable(props, fluid, Tin, tHi, P);
    if (!table) {
      // Build failed (or cp-capture below floor) — this prep is the sole emitter, so surface the
      // critical SC_PROPS_RANGE (the build returns its own message; keep it).
      return { input, scTable: null, warnings: warnings.length > 0 ? warnings : [scPropsRange(fluid, 'table build failed')] };
    }
    const copiedInput: PlateSimInput = {
      ...input,
      channels: { ...channels, inletEnthalpy: table.h[0] },
    };
    return { input: copiedInput, scTable: table, warnings: [] };
  } catch (err) {
    if (!(err instanceof PropsError)) throw err;
    return { input, scTable: null, warnings: [scPropsRange(fluid, `table build threw — ${err.message}`)] };
  }
}
