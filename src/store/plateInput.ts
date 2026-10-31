/**
 * Pure plate-run selectors. This module owns the translation from persisted/UI
 * plate state plus solved-cycle context into the runtime-only PlateSimInput.
 * It deliberately knows nothing about Zustand, workers, or progress state.
 */
import type {
  BathFamily,
  BathPoured,
  BathSpec,
  BoilingCorrelation,
  ChannelFlowSpec,
  ChannelPhase,
  FloodedJetSpec,
  FloodedJetTarget,
  FloodedPoolSpec,
  IhsBlockSpec,
  LoadMap,
  PlateMaterial,
  PlateSimInput,
  PortRegion,
  SolveForSpec,
  SystemResult,
  TriangleMesh,
  WettedMode,
} from '../engine/types';
import type { PartNode } from './graphTypes';

/** User/persistence-facing E1 source controls; no property math lives here. */
export interface PlateChannelsUI {
  enabled: boolean;
  /** 'fromCycle': refrigerant/ṁ/inlet state from cycleResult.loops[0]. */
  source: 'fromCycle' | 'manual';
  /** Manual-mode refrigerant; null = first compressor's refrigerant. */
  refrigerantManual: string | null;
  mdotManual: number; // kg/s
  inletPressureManual: number; // Pa
  /** 0..1; the worker converts quality → enthalpy via the saturation table. */
  inletQualityManual: number;
  inlet: PortRegion | null;
  outlet: PortRegion | null;
  correlation: BoilingCorrelation;
  /**
   * E7β single-phase waterblock (D-E7-8) UI keys. 'twoPhase' (default) ⇒ the E1 boiling march
   * (byte-identical — the persisted keys below are absent). 'singlePhase' ⇒ the sensible-enthalpy
   * waterblock march on fixed Water (R718): the store re-derives a ChannelFlowSpec with
   * `phase: 'singlePhase'` + `inletTemperature`, and the worker resolves T → inlet enthalpy off the
   * built LiquidPropTable. `inletTemperature` is the subcooled inlet, K; mass flow reuses
   * `mdotManual` and pressure reuses `inletPressureManual` (the fixed-fluid march ignores `source`).
   */
  phase: ChannelPhase;
  inletTemperature: number; // K (single-phase subcooled inlet)
  /**
   * E7ε bath vapor-loop discriminant (D-E7-22). 'open' (default) ⇒ boil-off leaves the system
   * (byte-identical — the persisted key is absent). 'closed' ⇒ an ideal condenser returns
   * condensate; the store post-assigns BathSpec.loop = 'closed' and the engine reinterprets the
   * boil-off as a vapor-generation rate (BATH_CONDENSER_ASSUMED). Meaningful only for
   * 'nucleatePool' baths (closed + naturalConvection ⇒ the engine's critical BATH_LOOP_INVALID).
   */
  bathLoop: 'open' | 'closed';
  /**
   * E7δ bath family (LN2 pot / dry-ice bath) UI keys. RUNTIME-ONLY BathSpec (types.ts) is
   * never a design-file section — the store re-derives it each session from these persisted
   * keys (the FloodedPoolSpec pattern), assembled by selectEffectiveBathSpec below. The
   * discriminant is `bathFamily`; `bathPressure` is meaningful for 'nucleatePool' (open-pot
   * pressure) and `bathTemp` for 'naturalConvection' (fixed bath bulk temperature). `bathSeal`
   * is the top-seal PortRegion over the pot rim so the interior classifies VOID_INTERNAL
   * (D-E7-18); null ⇒ no runnable bath (BATH_SOURCE_MISSING at solve).
   */
  bathFamily: BathFamily;
  bathFluid: string;
  bathPressure: number; // Pa (nucleatePool open-pot pressure)
  bathTemp: number; // K (naturalConvection bath bulk temperature)
  bathPouredBasis: 'volume' | 'mass';
  bathPouredValue: number; // m³ when basis 'volume', kg when basis 'mass'
  bathSeal: PortRegion | null;
}

export function defaultPlateChannelsUI(): PlateChannelsUI {
  return {
    enabled: false,
    source: 'fromCycle',
    refrigerantManual: null,
    mdotManual: 0.005,
    inletPressureManual: 2e5,
    inletQualityManual: 0.2,
    inlet: null,
    outlet: null,
    correlation: 'gungorWinterton',
    phase: 'twoPhase',
    inletTemperature: 300,
    bathLoop: 'open',
    bathFamily: 'nucleatePool',
    bathFluid: 'Nitrogen',
    bathPressure: 101325,
    bathTemp: 194.7,
    bathPouredBasis: 'volume',
    bathPouredValue: 1e-5,
    bathSeal: null,
  };
}

/**
 * E5γ (D-E5-6) solve-for-power UI session state. RUNTIME-ONLY — like the runtime `solveFor` on
 * PlateSimInput it derives, it is NEVER serialized into the design file (the design serializer
 * lists its keys explicitly, so this field is absent by construction ⇒ a saved design is
 * byte-identical whether the toggle is on or off). `label` is the designated HeatSourceRect
 * label (empty ⇒ no source designated); `maxJunctionTemp` is stored SI (K), edited in °C at the
 * units boundary. The derived spec is carried onto the run request only when the toggle is on
 * AND a label is set (selectEffectiveSolveFor).
 */
export interface SolveForUiState {
  enabled: boolean;
  label: string;
  maxJunctionTemp: number; // K
}

export function defaultSolveForUiState(): SolveForUiState {
  // 85 °C — a conservative silicon junction limit; a sensible default the user re-targets.
  return { enabled: false, label: '', maxJunctionTemp: 358.15 };
}

/**
 * Which drive quantity the jet array is authored with — EXCLUSIVE (D-E12-5, three-way since E12γ).
 * `fromCycle` carries NO authored number: the array-total flow is resolved in the COUPLED layer
 * from the solved cold loop, so it is offered only while the pool source is cycle-linked (R7).
 */
export type PlateJetDrive = 'nozzleVelocity' | 'volumetricFlow' | 'fromCycle';

/**
 * E12γ (R7): the closed valid range for `PlateJetUI.circulationRatio`, mirroring the range all
 * three design-file readers enforce (native `carryJetSpec` / `parseJetConfig`, web
 * `sanitizeJetConfig`) and the native `kJetCirculationRatioMin/Max` constants. Named here so the
 * UI field's clamp, the reader's rejection and the panel's copy cannot drift apart silently.
 */
export const JET_CIRCULATION_RATIO_MIN = 1;
export const JET_CIRCULATION_RATIO_MAX = 10;

/**
 * E12β (D-E12-1..6) jet-impingement UI state — the AUTHORING surface for the RUNTIME-ONLY
 * `FloodedJetSpec` (engine/types.ts). Present ⇒ selectEffectiveFloodedSpec attaches a jet spec to
 * the pool; absent ⇒ NOT ONE BYTE of change (no design key, no input field, the pre-E12 flooded
 * path). Mirror of the native `cryo::app::PlateJetUI` (app_state.hpp), field for field.
 *
 * PERSISTED as the app-owned `plate.jet` design-file block (E12β/2), beside the other pool keys —
 * unlike the runtime-only `solveFor`/bath state, which the store re-derives each session.
 * Load-authoritative: a design without the block CLEARS a stale session jet (the ihsBlock rule).
 *
 * Defaults are E1's reference array (N = 9, d = 1 mm, pitch 5 mm, H = 4 mm — inside the 6.2·d
 * potential core, so no standoff derate) at 1 m/s. `target` defaults to a ZERO rect: the enable
 * action seeds it from the mesh footprint, because a zero-extent footprint stamps no face and the
 * engine would (correctly) drop the credit.
 *
 * VALIDATION IS MINIMAL BY CONTRACT: finite shape values plus an integral jet count inside the
 * shared signed-32-bit authoring domain at the load boundary. The two-class envelope semantics
 * (transfer disclosure, hard drops, the cap and the floor) live in the engine and reach the user
 * as ITS warnings — this layer never duplicates or pre-empts them.
 */
export interface PlateJetUI {
  /** Integral jet count N in the array (1..FLOODED_JET_COUNT_MAX). */
  jets: number;
  /** Nozzle exit diameter d, m. */
  nozzleDiameter: number;
  /** Centre-to-centre jet pitch, m (square array cell). */
  pitch: number;
  /** Nozzle-exit-to-plate standoff H, m. */
  standoff: number;
  /** Footprint the credit applies inside (plate-local, m — the HeatSourceRect convention). */
  target: FloodedJetTarget;
  /** Which drive is lowered and persisted (the D-E12-5 XOR, three-way since E12γ). */
  drive: PlateJetDrive;
  /** Nozzle-exit velocity Un, m/s (drive 'nozzleVelocity'). */
  nozzleVelocity: number;
  /** ARRAY-TOTAL volumetric flow, m³/s (drive 'volumetricFlow'). */
  volumetricFlow: number;
  /**
   * E12γ (R7) ADVANCED field, riding the 'fromCycle' drive ONLY: the recirculation ratio the
   * resolver multiplies the cycle's liquid flow by, `Q = ṁ(1 − x_in)·CR / ρf(P_pool)`. Valid range
   * [JET_CIRCULATION_RATIO_MIN, JET_CIRCULATION_RATIO_MAX] — an out-of-range or misplaced value is
   * MALFORMED for the whole block, not a dropped key like `chfMultiplier`, because the engine
   * never sees CR (resolution is the coupled layer's) and a wrong CR is a wrong FLOW.
   *
   * Absent is NOT "1 written down": it is the absent key, and the resolver's own 1.0 floor
   * (direct-fed, the conservative reading) applies. The distinction is kept because the native
   * lowering reader keeps it and the two are pinned equal on the same bytes.
   */
  circulationRatio?: number;
  /**
   * D-E12-6 LABELED escape hatch: an explicit multiplier that BYPASSES the correlation (and every
   * envelope test on its inputs) while keeping the same cap/floor and the same applied labeling.
   * Absent ⇒ the correlation path.
   */
  chfMultiplier?: number;
}

/** The E1 reference array at 1 m/s over a ZERO footprint (the enable action seeds the rect). */
export function defaultPlateJetUI(): PlateJetUI {
  return {
    jets: 9,
    nozzleDiameter: 1e-3,
    pitch: 5e-3,
    standoff: 4e-3,
    target: { x: 0, y: 0, w: 0, d: 0 },
    drive: 'nozzleVelocity',
    nozzleVelocity: 1.0,
    volumetricFlow: 1e-5,
  };
}

/**
 * E12β (D-E12-3): lower the persisted jet UI state onto the RUNTIME FloodedJetSpec. Values are
 * carried VERBATIM — the engine owns every validation and the whole two-class envelope, and its
 * warnings are the user-facing verdict (this layer must not pre-empt them). The drive lowers
 * EXCLUSIVE (exactly one of nozzleVelocity / volumetricFlow / fromCycle), which is the D-E12-5 XOR
 * as E12γ R1 extended it: authoring two is the spec error that DROPS the credit, so the lowering
 * must never manufacture another half. Mirror of native `lowerJetUi` (app_state.cpp).
 *
 * E12γ (R7): the from-cycle drive lowers as the FLAG alone — the coupled layer rewrites it to a
 * concrete `volumetricFlow` before the plate solve, and a plate-local run must reach the plate
 * module unresolved so it hard-drops visibly (`fromCycleUnresolved`) rather than silently
 * inheriting some invented flow. `circulationRatio` rides that drive only, so a stale ratio left
 * over from a drive toggle can never reach the resolver.
 */
export function lowerJetUi(jet: PlateJetUI | undefined): FloodedJetSpec | undefined {
  if (!jet) return undefined;
  const spec: FloodedJetSpec = {
    jets: jet.jets,
    nozzleDiameter: jet.nozzleDiameter,
    pitch: jet.pitch,
    standoff: jet.standoff,
    target: { x: jet.target.x, y: jet.target.y, w: jet.target.w, d: jet.target.d },
  };
  if (jet.drive === 'volumetricFlow') spec.volumetricFlow = jet.volumetricFlow;
  else if (jet.drive === 'fromCycle') spec.fromCycle = true;
  else spec.nozzleVelocity = jet.nozzleVelocity;
  // Present-IFF-authored (never `chfMultiplier: undefined` in the literal — the house rule).
  if (jet.drive === 'fromCycle' && jet.circulationRatio !== undefined)
    spec.circulationRatio = jet.circulationRatio;
  if (jet.chfMultiplier !== undefined) spec.chfMultiplier = jet.chfMultiplier;
  return spec;
}

/** The plate fields that participate in a solve; session/UI-only fields are excluded. */
export interface PlateInputState {
  /** Solve mesh in meters; null means the plate is not runnable. */
  mesh: TriangleMesh | null;
  material: PlateMaterial;
  hCoolant: number; // W/(m²·K)
  TcoolantMode: 'fromCycle' | 'manual';
  TcoolantManual: number; // K
  wettedMode: WettedMode;
  voxelSize: number; // m
  load: LoadMap;
  /** E1 per-channel simulation settings (persisted in design v3). */
  channels: PlateChannelsUI;
  /** Flooded-pool liquid level as a fraction of solid z-extent, 0..1. */
  floodLevel: number;
  /** Flooded-pool vapor-side Robin h, W/(m²·K); 0 means adiabatic. */
  floodVaporH: number;
  /**
   * E12β (D-E12-3): the OPT-IN jet array over the pool. A PERSISTED plate-section field
   * (`plate.jet`, written between `floodVaporH` and `voxelSize` — the pool keys stay together, the
   * native writer's key position). Absent ⇒ no design key, no runtime `flooded.jet`, the
   * byte-frozen jet-absent solve.
   */
  jet?: PlateJetUI;
  /** E5γ solve-for-power UI session state (runtime-only; never serialized). */
  solveFor: SolveForUiState;
  /**
   * E8/α (D-E8-1/8): optional meshed-IHS slab. A PERSISTED plate-section field (unlike the
   * runtime-only solveFor/bath) — round-trips through the design file. Absent ⇒ byte-identical.
   */
  ihsBlock?: IhsBlockSpec;
  /**
   * D-V4-2: optional total grid-cell cap override. A PERSISTED plate-section field. Absent ⇒ the
   * engine default (2.5M), byte-identical. Sanitized at the store boundary (finite positive
   * integer, floored). Preserved as-authored on load even above the web UI field clamp (8M) — the
   * engine honors it identically both engines; only the UI field clamp diverges (see the panel).
   */
  maxTotalCells?: number;
  /**
   * D-V4-7: optional solid-cell (solver-unknown) cap override. A PERSISTED plate-section field.
   * Absent ⇒ the engine default (600k), byte-identical. Sanitized at the store boundary (finite
   * positive integer, floored). Preserved as-authored on load even above the web UI field clamp (2M)
   * — the engine honors it identically both engines; only the UI field clamp diverges (see the panel).
   */
  maxSolidCells?: number;
  /**
   * E9/α (D-E9-7): the OPAQUE native `plate.transient` subtree, carried through a load→save so a
   * native → web → native round-trip is content-preserving. Preserve-but-ignore: the web engine
   * NEVER reads it (transient orchestration is native-only, D-E9-2); it exists only to survive the
   * design-file round-trip. Absent ⇒ byte-identical to pre-E9 designs.
   */
  transientRaw?: unknown;
  /** E16: lossless native method block; web executes only version-1 uniform. */
  discretizationRaw?: unknown;
  /**
   * E13 (D-E13-19): the OPAQUE native `plate.sourceBodies` / `plate.interfaces` / `plate.loop`
   * subtrees (3-D heat-source bodies + contact interfaces, and the loop-of-plates card — native-only
   * features), carried through a load→save so a native → web → native round-trip is
   * content-preserving. Preserve-but-ignore, the `transientRaw` contract: the web engine NEVER
   * reads them (`derivePlateInput` does not touch them); they exist only to survive the design-file
   * round-trip. Absent ⇒ byte-identical to pre-E13 designs.
   */
  sourceBodiesRaw?: unknown;
  interfacesRaw?: unknown;
  loopRaw?: unknown;
}

/** Minimal root-state shape consumed by every selector in this module. */
export interface PlateSelectorState {
  nodes: readonly PartNode[];
  cycleResult: SystemResult | null;
  plate: PlateInputState;
}

function firstCompressorRefrigerant(nodes: readonly PartNode[]): string | null {
  const compressor = nodes.find((node) => node.data.kind === 'compressor');
  return (compressor?.data as { refrigerant?: string } | undefined)?.refrigerant ?? null;
}

/** Tcoolant actually used by the plate solve. */
export function selectEffectiveTcoolant(state: PlateSelectorState): number {
  if (state.plate.TcoolantMode === 'fromCycle') {
    const lowLoop = state.cycleResult?.ok ? state.cycleResult.loops[0] : undefined;
    if (lowLoop) return lowLoop.Te;
  }
  return state.plate.TcoolantManual;
}

/** Total load-map power, W. */
export function selectTotalLoad(state: PlateSelectorState): number {
  return state.plate.load.sources.reduce((sum, source) => sum + source.power, 0);
}

/** Assemble the optional E1 per-channel runtime input. */
export function selectEffectiveChannelSpec(
  state: PlateSelectorState,
): ChannelFlowSpec | null {
  const { plate } = state;
  // Flooded pool AND bath replace the per-channel march; the worker dispatch is channels-first,
  // so a stale enabled channels config must not route a flooded/bath run through the E1 march.
  if (plate.wettedMode === 'floodedPool' || plate.wettedMode === 'bath') return null;
  const ui = plate.channels;
  if (!ui.enabled || !ui.inlet || !ui.outlet) return null;

  // E7β single-phase waterblock (D-E7-8): a fixed-Water sensible march driven by the inlet
  // temperature + mass flow — it never reads the cycle/manual refrigerant source. `phase` and
  // `inletTemperature` are post-assigned so a two-phase spec stays byte-identical (absent ⇒
  // twoPhase exactly). The worker resolves inletTemperature → inletEnthalpy off the LiquidPropTable.
  if (ui.phase === 'singlePhase') {
    if (!(ui.mdotManual > 0) || !(ui.inletPressureManual > 0)) return null;
    return {
      refrigerant: 'Water',
      mdotTotal: ui.mdotManual,
      inletPressure: ui.inletPressureManual,
      inletEnthalpy: 0,
      inlet: ui.inlet,
      outlet: ui.outlet,
      phase: 'singlePhase',
      inletTemperature: ui.inletTemperature,
    };
  }

  // E7ζ supercritical (D-E7-25 — EXPERIMENTAL, integration Part 3): a fixed-CO₂ Jackson march
  // driven by the inlet temperature + mass flow + OPERATING pressure — like single-phase it never
  // reads the cycle/manual refrigerant source. The worker prep validates P > Pcrit (the
  // SC_SUBCRITICAL_PRESSURE refusal) and resolves inletTemperature → inletEnthalpy off the built
  // SupercriticalPropTable's low knot. Mirror: app_state.cpp effectiveChannelSpec +
  // design_lower.cpp (the store 3-mirror rule).
  if (ui.phase === 'supercritical') {
    if (!(ui.mdotManual > 0) || !(ui.inletPressureManual > 0)) return null;
    return {
      refrigerant: 'R744',
      mdotTotal: ui.mdotManual,
      inletPressure: ui.inletPressureManual,
      inletEnthalpy: 0,
      inlet: ui.inlet,
      outlet: ui.outlet,
      phase: 'supercritical',
      inletTemperature: ui.inletTemperature,
    };
  }

  if (ui.source === 'fromCycle') {
    const loop = state.cycleResult?.ok ? state.cycleResult.loops[0] : undefined;
    if (!loop) return null;
    const p4 = loop.statePoints.find((point) => point.id === '4');
    if (!p4) return null;
    return {
      refrigerant: loop.refrigerant,
      mdotTotal: loop.massFlow,
      inletPressure: p4.P,
      inletEnthalpy: p4.h,
      inlet: ui.inlet,
      outlet: ui.outlet,
      correlation: ui.correlation,
    };
  }

  const refrigerant = ui.refrigerantManual ?? firstCompressorRefrigerant(state.nodes);
  if (!refrigerant || !(ui.mdotManual > 0) || !(ui.inletPressureManual > 0)) return null;
  return {
    refrigerant,
    mdotTotal: ui.mdotManual,
    inletPressure: ui.inletPressureManual,
    inletEnthalpy: 0,
    inletQuality: Math.min(1, Math.max(0, ui.inletQualityManual)),
    inlet: ui.inlet,
    outlet: ui.outlet,
    correlation: ui.correlation,
  };
}

/**
 * Assemble the optional E4 flooded-pool runtime input.
 *
 * E12β (D-E12-3): the authored jet array is lowered onto `spec.jet` on BOTH source branches —
 * present-IFF `plate.jet` is set, so a jet-less session produces the SAME object it produced
 * before this arc (deep-equal, pinned), and the engine takes the byte-frozen jet-absent path.
 * This closes the gap the E12 review recorded as B-3: until now nothing in the store could emit a
 * `jet` block at all, so the engine capability had no authoring path on the web side.
 */
export function selectEffectiveFloodedSpec(
  state: PlateSelectorState,
): FloodedPoolSpec | null {
  const { plate } = state;
  if (plate.wettedMode !== 'floodedPool') return null;
  const ui = plate.channels;
  const jet = lowerJetUi(plate.jet);

  if (ui.source === 'fromCycle') {
    const loop = state.cycleResult?.ok ? state.cycleResult.loops[0] : undefined;
    if (!loop) return null;
    const spec: FloodedPoolSpec = { refrigerant: loop.refrigerant, pressure: loop.Pe };

    // The loop id is the owning compressor id. Never borrow charge from a sibling circuit.
    const compressor = state.nodes.find(
      (node) => node.id === loop.loopId && node.data.kind === 'compressor',
    );
    const chargeG = (
      compressor?.data as { refrigerantCharge?: number } | undefined
    )?.refrigerantCharge;
    if (typeof chargeG === 'number' && chargeG > 0 && loop.charge) {
      const externalInventoryKg = loop.charge.items
        .filter((item) => item.segment !== 'evaporator')
        .reduce((sum, item) => sum + item.mass, 0);
      spec.chargeInverse = {
        commandedKg: chargeG / 1000,
        externalInventoryKg,
        mdotTotal: loop.massFlow,
      };
    }
    // Declared LAST, after chargeInverse (the native twin's arity-stability rule for its
    // positional brace-init literals) and post-assigned so a jet-less spec carries no key.
    if (jet) spec.jet = jet;
    return spec;
  }

  const refrigerant = ui.refrigerantManual ?? firstCompressorRefrigerant(state.nodes);
  const pressure = ui.inletPressureManual;
  if (!refrigerant || refrigerant.length === 0 || !Number.isFinite(pressure) || !(pressure > 0)) {
    return null;
  }
  const manual: FloodedPoolSpec = { refrigerant, pressure };
  if (jet) manual.jet = jet;
  return manual;
}

/**
 * v0.5 coupled solve-for-power (D-V5-1): the commanded system charge (kg) for the cold loop's
 * compressor — the scalar `runCoupledPlateSim` needs for the per-candidate chargeInverse. Mirrors
 * `selectEffectiveFloodedSpec` fromCycle EXACTLY: the loop id IS the owning compressor id (compile
 * pins loop.id = comp.id), so the commanded charge is read from loops[0]'s own compressor, never a
 * sibling circuit's. Returns undefined when there is no solved cold loop or the compressor carries
 * no positive commanded charge (⇒ runCoupledPlateSim attaches no chargeInverse). The coupled route
 * is only taken when `input.flooded` resolved from-cycle, so a solved loops[0] always exists there.
 */
export function selectCommandedChargeKg(state: PlateSelectorState): number | undefined {
  const loop = state.cycleResult?.ok ? state.cycleResult.loops[0] : undefined;
  if (!loop) return undefined;
  const compressor = state.nodes.find(
    (node) => node.id === loop.loopId && node.data.kind === 'compressor',
  );
  const chargeG = (compressor?.data as { refrigerantCharge?: number } | undefined)?.refrigerantCharge;
  return typeof chargeG === 'number' && chargeG > 0 ? chargeG / 1000 : undefined;
}

/**
 * Assemble the optional E7δ bath runtime input (LN2 pot / dry-ice bath). Runtime-only — the
 * store re-derives it from the persisted PlateChannelsUI bath keys (the FloodedPoolSpec
 * pattern). null outside 'bath' mode, or when no seal is set (a bath needs a top-seal to
 * classify its interior cavity — VOID_INTERNAL, D-E7-18; unresolved ⇒ the engine emits its own
 * critical BATH_SOURCE_MISSING and never falls back to another wetted mode). `pressure` is
 * carried for 'nucleatePool', `bathTemp` for 'naturalConvection' (the discriminated closure).
 */
export function selectEffectiveBathSpec(state: PlateSelectorState): BathSpec | null {
  const { plate } = state;
  if (plate.wettedMode !== 'bath') return null;
  const ui = plate.channels;
  if (!ui.bathSeal) return null;
  const poured: BathPoured =
    ui.bathPouredBasis === 'mass'
      ? { massKg: ui.bathPouredValue }
      : { volumeM3: ui.bathPouredValue };
  const spec: BathSpec = {
    family: ui.bathFamily,
    fluid: ui.bathFluid,
    poured,
    seal: ui.bathSeal,
  };
  // E7ε (D-E7-22): post-assign `loop` only for a closed-loop NUCLEATEPOOL bath — absent ⇒ 'open',
  // byte-identical to every pre-ε design. A naturalConvection bath has no vapor loop to close, so a
  // stray `closed` there coerces to open here (ui#2) rather than deriving a spec the engine would
  // refuse (BATH_LOOP_INVALID); the sanitizers normalize the stored key too, so this is the
  // derivation-side twin of design_lower's guard (lockstep). Engine refusal stays as the backstop.
  if (ui.bathLoop === 'closed' && ui.bathFamily === 'nucleatePool') spec.loop = 'closed';
  if (ui.bathFamily === 'nucleatePool') spec.pressure = ui.bathPressure;
  else spec.bathTemp = ui.bathTemp;
  return spec;
}

/**
 * The designatable heat-source labels for the solve-for picker: the load-map sources that carry
 * a non-empty label, in load order. Sources without a label cannot be designated (the engine
 * matches on `label === spec.label`), so they are omitted here (recorded decision; duplicate
 * labels ARE listed — legal input, the engine warns SOLVEFOR_BAD_SOURCE on the multiple match,
 * the UI need not prevent it). Native mirror: solveForSourceLabels(const LoadMap&).
 */
export function solveForSourceLabels(load: LoadMap): string[] {
  const labels: string[] = [];
  for (const source of load.sources) {
    if (source.label !== undefined && source.label.length > 0) labels.push(source.label);
  }
  return labels;
}

/**
 * Assemble the optional E5γ solve-for-power runtime spec from the UI session state. Carried onto
 * the run request only when the toggle is ON and a source label is set — an incompletely
 * configured block (enabled with no designated source, e.g. no labeled sources exist) sends no
 * `solveFor` and the run is a normal forward solve. The designated label is passed through
 * verbatim; the engine owns the exactly-one-match validation (SOLVEFOR_BAD_SOURCE).
 */
export function selectEffectiveSolveFor(state: PlateSelectorState): SolveForSpec | null {
  const ui = state.plate.solveFor;
  if (!ui.enabled || ui.label.length === 0) return null;
  return { label: ui.label, maxJunctionTemp: ui.maxJunctionTemp };
}

/**
 * Build the complete worker input, or null when no solve mesh exists. Optional
 * branch inputs are post-assigned so absence is real (`key in input` is false),
 * matching the native std::optional contract.
 */
/**
 * E14 (D-E14-20): the ONE new block the web must REFUSE rather than preserve-and-ignore.
 *
 * Preserve-raw discharges parity only for blocks the web does not EXECUTE (the `transientRaw` /
 * D-E13-19 pattern). A per-source `face` is not one of those: `src/engine/plate/voxelize.ts`'s
 * `findLoadedCells` is the bit-exact twin of the native walk and IS executed by `forward.ts` and
 * `solveFor.ts`, so a preserved-but-ignored `face` would be silently solved on the BOTTOM — a
 * wrong answer, strictly worse than a refusal. The key still round-trips untouched (it rides the
 * `sanitizeLoadMap` spread at designValidation.ts:79 and `designFile.ts`'s wholesale
 * `load: snapshot.plate.load`); only EXECUTION is refused.
 *
 * An explicit `'-z'` is NOT a refusal: it is the engine's own identity face, so the web solves it
 * exactly as it solves an untagged source (the native D-E14-10 rule, mirrored).
 *
 * Returns a named reason, or null when the plate input is executable here.
 */
export function selectFaceLoadBlock(load: LoadMap): string | null {
  const blocked: string[] = [];
  for (const source of load.sources) {
    const face = (source as unknown as { face?: unknown }).face;
    if (typeof face !== 'string' || face === '-z') continue;
    const label = (source as unknown as { label?: unknown }).label;
    blocked.push(`${typeof label === 'string' && label ? label : 'unnamed'} (${face})`);
  }
  if (blocked.length === 0) return null;
  return (
    `Face-directed heat loads are solved by the native engine only (E14): ${blocked.join(', ')}. ` +
    'The web engine always loads the plate underside, so running here would silently solve the ' +
    'wrong geometry. The face tags are preserved in the design file.'
  );
}

export function derivePlateInput(state: PlateSelectorState): PlateSimInput | null {
  const { plate } = state;
  if (!plate.mesh) return null;
  // D-E14-20: refuse to execute what this engine cannot honour (see selectFaceLoadBlock).
  if (selectFaceLoadBlock(plate.load) !== null) return null;

  const input: PlateSimInput = {
    mesh: plate.mesh,
    voxelSize: plate.voxelSize,
    material: plate.material,
    hCoolant: plate.hCoolant,
    Tcoolant: selectEffectiveTcoolant(state),
    wettedMode: plate.wettedMode,
    floodLevel: plate.floodLevel,
    floodVaporH: plate.floodVaporH,
    load: plate.load,
  };
  const channels = selectEffectiveChannelSpec(state);
  if (channels) input.channels = channels;
  const flooded = selectEffectiveFloodedSpec(state);
  if (flooded) input.flooded = flooded;
  const bath = selectEffectiveBathSpec(state);
  if (bath) input.bath = bath;
  const solveFor = selectEffectiveSolveFor(state);
  if (solveFor) input.solveFor = solveFor;
  // E8/α (D-E8-1): post-assign the meshed-IHS slab iff present (absent ⇒ byte-identical input).
  if (plate.ihsBlock) input.ihsBlock = plate.ihsBlock;
  // D-V4-2: post-assign the grid-cell cap override iff present (absent ⇒ byte-identical input).
  if (plate.maxTotalCells !== undefined) input.maxTotalCells = plate.maxTotalCells;
  // D-V4-7: post-assign the solid-cell cap override iff present (absent ⇒ byte-identical input).
  if (plate.maxSolidCells !== undefined) input.maxSolidCells = plate.maxSolidCells;
  if (plate.discretizationRaw !== undefined) input.discretization = plate.discretizationRaw;
  return input;
}
