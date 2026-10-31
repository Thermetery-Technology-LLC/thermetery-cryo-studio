/**
 * Shared engine types. STRICT SI UNITS THROUGHOUT:
 * Pa, K, J/kg, J/(kg·K), kg/s, W, m, m², m³, kg/m³, W/K, W/(m²·K), W/(m·K).
 * Display conversion happens only in the UI (src/ui/units.ts).
 *
 * This file is a contract — module agents must not edit it.
 */

// ---------------------------------------------------------------------------
// Warnings
// ---------------------------------------------------------------------------

export type WarningSeverity = 'info' | 'warning' | 'critical';

export interface SimWarning {
  code: string; // e.g. 'HIGH_DISCHARGE_TEMP', 'SUBATMOSPHERIC_EVAP', 'NO_CONVERGENCE'
  severity: WarningSeverity;
  message: string;
}

// ---------------------------------------------------------------------------
// Observability / provenance (E1+) — solvers report what they actually did
// ---------------------------------------------------------------------------

/** Honest accuracy tier for a reported number (the UI communicates the class). */
export type AccuracyClass =
  | 'exact' // geometry/mass bookkeeping (e.g. line volume)
  | 'discretization' // grid-limited only (e.g. conduction Rjc at fixed h)
  | 'correlation20' // boiling h, Gungor-Winterton/Kandlikar class (±20–25%)
  | 'correlation30'; // homogeneous two-phase ΔP class (±30%)

/** Iteration audit for one nested solver level. */
export interface SolveAudit {
  level: 'outerCHT' | 'flowSplit' | 'channelMarch' | 'wallFlux' | 'cg';
  /** Iterations actually used. */
  iterations: number;
  /** Fixed cap — never adapts at runtime (determinism rulebook). */
  cap: number;
  /** Final residual, level-appropriate norm. */
  residual: number;
  /** false ⇒ a warning was emitted alongside; result is the best iterate. */
  converged: boolean;
}

/**
 * Stamped on results from E1+ solver paths. Absent on E0 paths — existing
 * results stay byte-identical. Determinism policy: truth backends are
 * byte-identical per backend; f32 previews are device-stable, always badged,
 * never persisted.
 */
export interface ResultProvenance {
  backend: 'wasm-cpu' | 'webgpu-preview' | 'native';
  precision: 'f32' | 'f64';
  deterministic: 'byte' | 'device-stable';
  /** Solver semver — never a build timestamp. */
  engineVersion: string;
  /**
   * E7γ (D-E7-15): the TEC engine version, present IFF any rect carries `tec`. On an E0/flooded
   * base (which stamps no provenance of its own) TEC CREATES the provenance block with
   * `engineVersion = E7_TEC_ENGINE_VERSION` and no `tecEngineVersion`; on a base that already
   * stamps `engineVersion` (E1 / bath), the TEC version rides HERE so the base version is not
   * overwritten. The goldens:gen provenance gate detects a stale value on either key.
   */
  tecEngineVersion?: string;
  /**
   * E8/α (D-E8-4, review engine MAJOR-1): the meshed-IHS engine version, present IFF an `ihsBlock`
   * is active AND another block owns the top level (bath/E1/sp/sc bases, or TEC-on-E0 — the
   * `tecEngineVersion` sub-field precedent). On the plain E0 base the IHS CREATES the block with
   * `engineVersion = E8_IHS_ENGINE_VERSION` and no `ihsEngineVersion` (the standalone shape the α
   * goldens byte-pin). The goldens:gen provenance gate detects a stale value on this key too.
   */
  ihsEngineVersion?: string;
  /**
   * D-V5-4: the coupled solve-for-power engine version (COUPLED_ENGINE_VERSION), present IFF the
   * coupled module (src/engine/coupled/) produced this result. On a flooded base that stamps no
   * provenance of its own the coupled module CREATES the block with
   * `engineVersion = COUPLED_ENGINE_VERSION` and leaves this absent (the standalone shape, mirroring
   * the tec/ihs-on-E0 precedent); on a base that already stamps `engineVersion` (an IHS-lidded
   * flooded plate) the coupled version rides HERE. The goldens:gen provenance gate detects a stale
   * value on this key too (caseRunner currentProvenanceVersions/provenanceVersionBumped).
   */
  coupledEngineVersion?: string;
  audits: SolveAudit[];
}

// ---------------------------------------------------------------------------
// Cycle: state points and components
// ---------------------------------------------------------------------------

export interface StatePoint {
  id: string; // '1' suction, '2' discharge, '2s' isentropic discharge, '3' cond outlet, '4' evap inlet
  label: string;
  P: number; // Pa
  T: number; // K
  h: number; // J/kg
  s: number; // J/(kg·K)
  rho: number; // kg/m³
  /** Vapor quality 0..1, or null when single-phase (subcooled/superheated). */
  quality: number | null;
}

export interface CompressorParams {
  /** Swept volume per revolution, m³. */
  displacement: number;
  /** Shaft speed, rev/s. */
  speed: number;
  /** Volumetric efficiency at reference pressure ratio (0..1]. */
  etaVolumetric: number;
  /**
   * Optional linear degradation of volumetric efficiency with pressure ratio:
   * etaVol_eff = etaVolumetric - etaVolSlope * (PR - 1), clamped to [0.05, 1].
   * Default 0 (constant).
   */
  etaVolSlope?: number;
  /** Isentropic efficiency (0..1]. */
  etaIsentropic: number;
  /** Fraction of shaft work rejected to ambient instead of entering the gas (0..0.5). */
  heatLossFraction: number;
}

export interface CondenserParams {
  /** Overall conductance, W/K. */
  UA: number;
  /** Cooling medium (air/water) inlet temperature, K. */
  mediumInletT: number;
  /**
   * Medium capacity rate m_dot·cp, W/K. Use Infinity for a fixed-temperature reservoir
   * (e.g. huge water loop); finite values give realistic medium temperature rise.
   */
  mediumFlowCapacity: number;
  /** Condenser outlet subcooling below bubble point, K (>= 0). */
  subcooling: number;
}

export type EvaporatorSpec =
  | {
      /** Cooling a medium stream (chiller / air coil): ε-NTU balance. */
      mode: 'thermal';
      UA: number; // W/K
      mediumInletT: number; // K
      mediumFlowCapacity: number; // W/K, Infinity = fixed-T source
    }
  | {
      /**
       * Fixed heat load in watts (electronics / cold plate). The solver floats the
       * evaporating pressure until compressor capacity matches this load.
       */
      mode: 'imposedLoad';
      Q: number; // W
      /**
       * Flooded evaporator cycle exit (E4/P4): suction pinned to saturated vapor (x = 1);
       * the TXV superheat setpoint is bypassed (accumulator assumption). Present iff true
       * (compile emit rule — native mirrors for --check-spec parity).
       */
      flooded?: boolean;
    };

export type ExpansionSpec =
  | {
      /** Thermostatic expansion valve: enforces fixed suction superheat. */
      kind: 'txv';
      /** Superheat above dew point at evaporating pressure, K. */
      superheat: number;
    }
  | {
      /**
       * Capillary tube, approximate empirical model (power-law in pressure drop and
       * subcooling). Superheat becomes an output; solver matches tube and compressor
       * mass flow.
       */
      kind: 'captube';
      /** Inner diameter, m. */
      diameter: number;
      /** Length, m. */
      length: number;
    };

// ---------------------------------------------------------------------------
// Refrigerant lines (v2) — optional everywhere; absent ⇒ v1 behavior exactly
// ---------------------------------------------------------------------------

/** One refrigerant line run. Absent or zero length ⇒ v1 behavior exactly. */
export interface LineSpec {
  /** Developed centerline length, m (from 3D router or manual). */
  length: number;
  /** Inner diameter, m. */
  innerDiameter: number;
  /** Fillet arcs along the route. */
  bendCount: number;
  /**
   * Sum of bend angles, rad. Optional refinement over bendCount (router provides
   * it); when absent each bend is treated as 90°.
   */
  totalBendAngle?: number;
  /** Heat gain from ambient into the line, W (meaningful on suction). Default 0. */
  heatGain?: number;
  /**
   * Per-leg refinement (M11). AUTHORITATIVE for the ΔP/charge march when
   * present — the scalar fields above then act as a denormalized summary
   * (the loader drops `segments` and keeps the lumped scalars when the
   * aggregates disagree beyond 0.1%). Absent ⇒ lumped v2 behavior exactly.
   */
  segments?: LineSegment[];
}

/**
 * One physical leg of a refrigerant line, in flow order (M11). Same units
 * and semantics as the LineSpec scalars it refines. A leg is one straight
 * run plus its trailing fillet arc; a trailing straight has bendCount 0.
 */
export interface LineSegment {
  /** Developed length of this segment (straight + its arc), m. > 0. */
  length: number;
  /** Inner diameter, m. > 0 (may differ per segment — reducers). */
  innerDiameter: number;
  /** Fillet arcs inside this segment. ≥ 0. */
  bendCount: number;
  /** Sum of bend angles in this segment, rad. */
  totalBendAngle?: number;
  /**
   * This segment's share of the line heat gain, W (meaningful on suction).
   * When absent on a segmented line, LineSpec.heatGain is distributed by
   * length share; when present, the segment values are authoritative.
   */
  heatGain?: number;
}

export interface LoopLines {
  /** Evaporator outlet → compressor suction. */
  suction?: LineSpec;
  /** Compressor discharge → condenser (or cascade HX hot) inlet. */
  discharge?: LineSpec;
  /** Condenser outlet → expansion device inlet. */
  liquid?: LineSpec;
  /** Expansion outlet → evaporator inlet. */
  twoPhase?: LineSpec;
}

/** Per-component refrigerant-side internal volumes for charge inventory, m³. */
export interface ComponentVolumes {
  condenser?: number;
  evaporator?: number;
}

/** Pressure drop per line segment, Pa. */
export interface LineDrops {
  suction: number;
  discharge: number;
  liquid: number;
  twoPhase: number;
  /**
   * Segment-boundary state profiles per role (M11). Decoration-time only —
   * computed once at the converged state, never inside the residual. Present
   * only for roles whose LineSpec carries `segments`.
   */
  profiles?: {
    suction?: LineProfilePoint[];
    discharge?: LineProfilePoint[];
    liquid?: LineProfilePoint[];
    twoPhase?: LineProfilePoint[];
  };
}

/** One state sample at a segment boundary of a segmented line march (M11). */
export interface LineProfilePoint {
  /** Cumulative position from the flow inlet, m. */
  s: number;
  /** Pressure, Pa. */
  P: number;
  /** Specific enthalpy, J/kg. */
  h: number;
  /** Vapor quality 0..1; null in single-phase vapor roles. */
  x: number | null;
  /** Local (mixture) density, kg/m³. */
  rho: number;
}

/** One entry of the refrigerant-charge inventory. */
export interface ChargeItem {
  segment: 'suctionLine' | 'dischargeLine' | 'liquidLine' | 'twoPhaseLine' | 'condenser' | 'evaporator';
  volume: number; // m³
  meanDensity: number; // kg/m³
  mass: number; // kg
  /**
   * Charge model for this item (M11). Present only when the loop contains at
   * least one segmented line — absent keeps pre-M11 results byte-identical.
   * There is exactly one ChargeItem per line role either way ('lumped' and
   * 'segmented' never coexist for the same role).
   */
  model?: 'lumped' | 'segmented';
  /** Per-segment inventory when model === 'segmented' (line roles only). */
  segments?: { length: number; volume: number; meanDensity: number; mass: number }[];
}

/** One refrigeration loop. Heat rejection/absorption side may be replaced by the cascade HX. */
export interface LoopSpec {
  id: string;
  /** CoolProp fluid name, e.g. 'R290', 'R507A', 'R404A', 'R23', 'R744', 'R134a'. */
  refrigerant: string;
  compressor: CompressorParams;
  /** Present unless this loop rejects heat into the cascade HX (low stage of a cascade). */
  condenser?: CondenserParams;
  /** Present unless this loop absorbs heat from the cascade HX (high stage of a cascade). */
  evaporator?: EvaporatorSpec;
  expansion: ExpansionSpec;
  /** Subcooling used when condensing into the cascade HX (low stage only), K. Default 2. */
  cascadeSubcooling?: number;
  /** Refrigerant line runs (v2). Absent ⇒ v1 behavior exactly. */
  lines?: LoopLines;
  /** Component internal volumes for charge inventory (v2). */
  volumes?: ComponentVolumes;
  /**
   * Commanded system charge, kg (E4/P3 M2) — compiled from the compressor node's
   * refrigerantCharge (grams, UI). The CYCLE solver never reads it (computeCharge stays
   * forward/output-only); it rides the spec so the flooded level-from-charge inverse and
   * the bench harness see a self-contained system. Present iff the node key was > 0.
   */
  refrigerantCharge?: number;
  /**
   * Evaporator-internal pressure drop, Pa (E1: plate-computed channel ΔP,
   * written by the PlateLab "Apply to loop" action). Added as a constant term
   * to the suction-line ΔP inside pass 2 of the existing fixed two-pass
   * update — no new iteration, FD-Jacobian smoothness preserved. Absent or 0
   * ⇒ v1/v2 behavior exactly.
   */
  evapDP?: number;
}

export interface CascadeHXSpec {
  /** Overall conductance between low-stage condensing and high-stage evaporating refrigerant, W/K. */
  UA: number;
}

/**
 * Room/ambient air state around the bench. Optional on SystemSpec; when present
 * the solver reports it back (with the Magnus dew point when relHumidity is
 * given) and emits condensation/frost warnings for cold surfaces below the dew
 * point. Never changes the cycle numbers — absent ⇒ results byte-identical.
 */
export interface AmbientConditions {
  /** Ambient dry-bulb temperature, K. */
  T: number;
  /** Relative humidity, 0–1. Optional; enables dew point + condensation warnings. */
  relHumidity?: number;
}

export interface SystemSpec {
  kind: 'single' | 'cascade';
  /**
   * kind 'single': loops = [only]. kind 'cascade': loops = [low, high];
   * low stage has evaporator + no condenser, high stage has condenser + no evaporator.
   */
  loops: LoopSpec[];
  cascadeHX?: CascadeHXSpec;
  /** Ambient air state (dew point / condensation advisory only). */
  ambient?: AmbientConditions;
}

// ---------------------------------------------------------------------------
// Cycle: results
// ---------------------------------------------------------------------------

export interface LoopResult {
  loopId: string;
  refrigerant: string;
  Pe: number; // evaporating pressure, Pa
  Pc: number; // condensing pressure, Pa
  /** Dew temperature at Pe, K. */
  Te: number;
  /** Dew temperature at Pc, K. */
  Tc: number;
  massFlow: number; // kg/s
  Qevap: number; // W absorbed
  Qcond: number; // W rejected
  Wcomp: number; // W shaft power
  COP: number; // Qevap / Wcomp
  pressureRatio: number;
  dischargeT: number; // K
  suctionSuperheat: number; // K
  subcooling: number; // K
  statePoints: StatePoint[];
  warnings: SimWarning[];
  /** Per-line pressure drops, Pa. Present iff the spec had active lines. */
  lineDrops?: LineDrops;
  /** Refrigerant-charge inventory. Present iff any line/volume was given. */
  charge?: { total: number; items: ChargeItem[] };
  /**
   * Compressor-flange pressures (P1 = Pe − ΔPsuc − evapDP, P2 = Pc + ΔPdis),
   * Pa. Present iff the spec had active lines OR evapDP > 0 (same condition
   * as lineDrops); absent means the flange pressures equal Pe/Pc exactly
   * (v1 fast path).
   */
  P1?: number;
  P2?: number;
  /**
   * Evaporator-outlet temperature (dew(Pe) + evaporator superheat), K — the
   * UPSTREAM end of the suction line, before any suction-line heat gain.
   * Present iff the spec had active lines (same condition as lineDrops);
   * absent means it equals state 1 exactly. Note `Te + suctionSuperheat` is
   * NOT a substitute: suctionSuperheat is defined at the compressor flange
   * (T1 − Te), so that sum is algebraically T1.
   */
  TevapOut?: number;
}

export interface SystemResult {
  ok: boolean;
  /** Same order as SystemSpec.loops. */
  loops: LoopResult[];
  /** Cold-end capacity, W (low-stage Qevap). */
  netCapacity: number;
  /** netCapacity / total compressor shaft power. */
  systemCOP: number;
  /** Heat through cascade HX, W (cascade only). */
  cascadeQ?: number;
  iterations: number;
  residual: number;
  warnings: SimWarning[];
  /** Set when ok=false. */
  error?: string;
  /**
   * Echo of SystemSpec.ambient plus the computed Magnus dew point (K; present
   * iff relHumidity was given). Present iff the spec carried ambient conditions.
   */
  ambient?: { T: number; relHumidity?: number; dewPoint?: number };
}

// ---------------------------------------------------------------------------
// Cold plate / evaporator FDM
// ---------------------------------------------------------------------------

/** Triangle soup in meters. positions has 9 floats per triangle (x,y,z × 3 vertices). */
export interface TriangleMesh {
  positions: Float32Array;
}

/**
 * E7γ (D-E7-11/D-E7-12): a single-stage thermoelectric (Peltier) cooler inserted between the die
 * and the plate on ONE heat source. Datasheet MAXIMA at the reference hot-side temperature
 * `thRef` (the figures a TEC vendor publishes) plus the user-set drive `current` and an optional
 * series/parallel `modules` count. The engine (`plate/tec.ts`) inverts the maxima to the ideal
 * single-stage module constants (α, R, K) — the derivation NEVER lives in UI (the
 * solver-knowledge rule). Absent ⇒ this source is a direct load and results stay byte-identical
 * (the E5 fast-path discipline). Single-stage only for v1 (cascaded/stacked TECs are out of scope).
 */
export interface TecStageSpec {
  /** Datasheet max cooling power at ΔT = 0, W (per single module). Cross-check only (D-E7-12). */
  qMax: number;
  /** Datasheet max temperature lift ΔTmax at Qc = 0, K (per module). */
  dtMax: number;
  /** Datasheet max drive current Imax, A. */
  iMax: number;
  /** Datasheet max voltage Vmax, V (per module). */
  vMax: number;
  /** Reference hot-side temperature the maxima are quoted at, K (e.g. 300 or 323.15). */
  thRef: number;
  /** User-set drive current, A. The independent knob; Qc/Tc/COP all follow from it. */
  current: number;
  /** Series/parallel module count scaling (α, R, K), default 1. */
  modules?: number;
}

/** Rectangle heat source on the plate's bottom face (z = min), meters, plate-local coords. */
export interface HeatSourceRect {
  x: number; // min-corner x, m (from mesh bounding-box min)
  y: number; // min-corner y, m
  w: number; // width (x extent), m
  d: number; // depth (y extent), m
  power: number; // W, spread uniformly over the rectangle
  label?: string;
  /**
   * E5/α: effective die→plate contact resistance R″ above this source (the lumped
   * TIM(s)+IHS stack), K·mm²/W — the area-specific figure TIM vendors publish
   * (D-E5-2). Decoration-only: never feeds back into the solve (D-E5-1). Absent ⇒
   * this source emits no contactSources entry and results stay byte-identical.
   * Declared AFTER label on both sides — native brace-init literals stay arity-stable.
   */
  contactResistance?: number;
  /**
   * E7γ (D-E7-11): optional single-stage TEC (Peltier) stage on this source. Unlike
   * `contactResistance` (decoration-only), a TEC CHANGES the solve — it applies `Qh` (die power +
   * electrical power) as the Neumann load at this rect instead of `power`, and the die junction
   * sits at the cold-side `Tc` below the plate base. Composes with any cooling mode (E0/E1/E4/
   * bath). Declared AFTER `contactResistance` — native brace-init literals stay arity-stable.
   * Absent ⇒ direct load, byte-identical (D-E7-11). Persists by placement (rides the `load`
   * section) — no runtime-spec assembly, unlike bath/single-phase.
   */
  tec?: TecStageSpec;
  /**
   * E8/α (D-E8-3): split-TIM contact for a MESHED-IHS source. When `PlateSimInput.ihsBlock` is
   * present and this source lands fully INSIDE the slab footprint, the lumped `contactResistance`
   * is wrong by construction (the IHS is now in the mesh); the die→plate stack splits into
   * `tim1R` (die-flux, above the die) and `tim2R` (post-spread, below the IHS), both K·mm²/W,
   * canonical-absent-at-0. Meaningful ONLY for on-slab sources: setting either without an active
   * `ihsBlock`, or on an off-slab source, ⇒ IHS_TIM_SPLIT_IGNORED (once per offending source) and
   * both are ignored. `contactResistance` on an on-slab source is likewise ignored with the same
   * per-source warning (the two representations never mix on one source). Declared AFTER `tec`
   * with (native) `{}` default member initializers — the E5α arity-stability rule for positional
   * brace-init literals. Absent ⇒ byte-identical.
   */
  tim1R?: number;
  tim2R?: number;
}

export interface LoadMap {
  sources: HeatSourceRect[];
}

export interface PlateMaterial {
  name: string;
  k: number; // thermal conductivity, W/(m·K)
  /**
   * E9/α (D-E9-6): optional solid density, kg/m³ (300 K reference). Together with `cp` it
   * makes the material transient-capable (ρcp = density·cp feeds the D-E9-3 mass term).
   * Absent ⇒ steady-only material, byte-identical everywhere; presets carry provenanced
   * values gated by `src/domain/plate/plateMaterials.parity.json`.
   */
  density?: number;
  /** E9/α (D-E9-6): optional specific heat capacity, J/(kg·K) (300 K constant — see the
   * manifest caveat: cp(Cu) at 80 K is roughly half the 300 K value; cp(T) tables are the
   * recorded follow-up). Absent ⇒ steady-only material, byte-identical. */
  cp?: number;
}

/**
 * 'floodedPool' (design v5, E4): flooded pool-boiling evaporator — pool-boiling h on wetted
 * cells below the liquid level, low vapor-space h above. Schema-accepted since E4/P1; the
 * SOLVER branch lands in E4/P2 (runPlateSim rejects it until then — never a silent
 * allExceptBase fallback).
 *
 * 'bath' (E7α, D-E7-1): the bath family — LN2 pot (nucleate pool boiling) and dry-ice/IPA bath
 * (natural convection). Unlike floodedPool (a plate IMMERSED in a pool, all exterior faces
 * wetted), a bath holds liquid INSIDE a sealed interior cavity: the wetted set is the ENCLOSED
 * interior void (VOID_INTERNAL) collected internalChannels-style, NOT allExceptBase (D-E7-18).
 * The concrete pool state comes from a runtime-only `bath?: BathSpec` (never a design-file
 * section — assembled by the store, like FloodedPoolSpec). Absent ⇒ byte-identical.
 */
export type WettedMode = 'internalChannels' | 'allExceptBase' | 'floodedPool' | 'bath';

/**
 * E7α bath family discriminant (D-E7-1). The PHYSICS closure, not the fluid: LN2-pot ≡
 * 'nucleatePool' + Nitrogen + open atmosphere; dry-ice bath ≡ 'naturalConvection' + IPA +
 * fixed bath temperature.
 */
export type BathFamily = 'nucleatePool' | 'naturalConvection';

/**
 * Poured-coolant amount (D-E7-3a). A DISCRIMINATED union so exactly one of volume/mass is
 * expressible (two optionals would admit both/neither with no deterministic tie-break). The
 * native mirror keeps two optionals for brace-init simplicity and pins the rule: volumeM3
 * wins when both present (BATH_POURED_AMBIGUOUS info); neither ⇒ BATH_EMPTY.
 */
export type BathPoured = { volumeM3: number } | { massKg: number };

/**
 * Bath pool conditions (E7α, D-E7-1/D-E7-3a/D-E7-18). RUNTIME-ONLY — never a design-file
 * section; the store assembles it from persisted plate UI keys (the FloodedPoolSpec pattern).
 * `family` selects the per-face closure; `pressure` is meaningful for 'nucleatePool' (open-pot
 * pressure, default 101325 Pa — Tsat/pr/props derive from it) and `bathTemp` for
 * 'naturalConvection' (fixed bath bulk temperature, default 194.7 K). `seal` is a logical
 * top-seal PortRegion over the pot's open rim so the interior classifies VOID_INTERNAL (a
 * classification device, not a physical lid — open-atmosphere vapor semantics are unchanged).
 */
export interface BathSpec {
  /** Per-face closure family (the discriminant). */
  family: BathFamily;
  /** CoolProp fluid name (nucleatePool) or liquid-table key (naturalConvection). */
  fluid: string;
  /**
   * E7ε (D-E7-22): vapor-loop discriminant. Absent ⇒ 'open' (all pre-ε bath goldens are
   * byte-frozen — they never author the key). 'closed' is valid ONLY with family
   * 'nucleatePool' (a slurry natural-convection bath has no vapor loop to close ⇒
   * BATH_LOOP_INVALID, critical). At steady state the pool solve is IDENTICAL; 'closed' only
   * changes interpretation/decoration (timeToDry ABSENT; boil-off REINTERPRETED as vapor-
   * generation; BATH_OPEN_ATMOSPHERE suppressed, BATH_CONDENSER_ASSUMED emitted).
   */
  loop?: 'open' | 'closed';
  /** nucleatePool: open-pot pressure, Pa. Absent ⇒ 101325 (open atmosphere). */
  pressure?: number;
  /** naturalConvection: fixed bath bulk temperature, K. Absent ⇒ 194.7 (dry-ice/IPA). */
  bathTemp?: number;
  /** Poured coolant amount (volume or mass), resolved to a level on the interior cavity. */
  poured: BathPoured;
  /** Interior top-seal over the pot rim so the cavity classifies VOID_INTERNAL (D-E7-18). */
  seal: PortRegion;
}

/**
 * Bath solve readouts (E7α, D-E7-7). Present IFF a bath solve produced a result (post-assigned,
 * the channels/flooded presence rule — early-error bath paths, e.g. BATH_NO_INTERIOR_VOID,
 * return a bare grid result and set nothing here). Declared field order is for the native
 * mirror + readability only (the golden canonicalizer sorts keys). LN2-only, dry-ice-only, and
 * non-finite-guarded scalars are OPTIONAL and post-assigned only when finite (D-E7-21 — the
 * golden canonicalizer THROWS on a non-finite scalar).
 */
export interface BathResult {
  /** Echo of the solved family. */
  family: BathFamily;
  /** Solved liquid level as a fraction of the interior-cavity z-extent, 0..1. */
  levelFraction: number;
  /** The same level as a height above the solid z-min, m. */
  levelHeightM: number;
  /** Submerged interior wetted area at the solved level, m². */
  submergedArea: number;
  /** Polished pool duty at the converged field (QFinal with accepted h), W. */
  poolDuty: number;
  /** LN2 boil-off rate, kg/s (nucleatePool only). */
  boiloffKgS?: number;
  /** LN2 boil-off rate, L/h (nucleatePool only). */
  boiloffLh?: number;
  /** Quasi-static time-to-dry, s (nucleatePool only; omitted when non-finite, D-E7-21). */
  timeToDryS?: number;
  /** Peak pool flux / Zuber CHF (nucleatePool; omitted when non-finite, D-E7-21). */
  chfRatio?: number;
  /** Bath bulk temperature, K (naturalConvection only). */
  Tbath?: number;
  /** Peak wall superheat max(Tw − Tsat), K (nucleatePool only). */
  peakWallSuperheat?: number;
}

/**
 * E12 (D-E12-1): the jet-impingement target region — a rect on the plate in plate-local
 * METERS (mesh-bbox-min origin), the SAME convention as HeatSourceRect / IhsBlockSpec. Carried
 * as a nested member rather than flattened onto FloodedJetSpec so `d` (rect depth) can never be
 * confused with the nozzle diameter. On the correlation path, this rect must contain the full
 * nozzle-bore envelope — (rows−1)·pitch + nozzleDiameter by (cols−1)·pitch + nozzleDiameter — in
 * either orientation. Native twin: cryo::FloodedJetTarget (core types.hpp).
 */
export interface FloodedJetTarget {
  /** min-corner x, m (plate-local). */
  x: number;
  /** min-corner y, m. */
  y: number;
  /** width (x extent), m. */
  w: number;
  /** depth (y extent), m. */
  d: number;
}

/**
 * Structural upper bound for an authored flooded-jet count. This is the shared signed 32-bit
 * domain carried by the native engine; it is deliberately distinct from the correlation's fitted
 * database ceiling (36), above which valid arrays merely receive a transfer warning.
 */
export const FLOODED_JET_COUNT_MAX = 2_147_483_647;

/**
 * E12δ (#60 AC-3). The published CLOSED contract range for `FloodedJetSpec.circulationRatio`,
 * named once so the sites that enforce it cannot drift apart: the design readers, the coupled
 * resolver (`poolMapping.ts` `resolveJetFromCycle`) and the plate engine's reason classifier
 * (`channels/jetChf.ts` — `'circulationRatioOutOfRange'`). Closed on both ends: 1 and 10 are
 * VALID. Native twins: `cryo::FLOODED_JET_CIRCULATION_RATIO_MIN` / `_MAX` (core types.hpp).
 */
export const FLOODED_JET_CIRCULATION_RATIO_MIN = 1;
export const FLOODED_JET_CIRCULATION_RATIO_MAX = 10;

/**
 * E12 (D-E12-1..6) OPT-IN jet-impingement effective-CHF spec on the flooded pool. Present ⇒ the
 * flooded post-solve peak walk divides the local face flux by a CLAMPED multiplier inside the
 * target footprint (M_face·qCHF inside, qCHF outside) — the CHF CEILING moves, the Cooper
 * closure does NOT. Absent ⇒ byte-identical to the pre-E12 flooded path (the byte-frozen
 * guarantee, D-E12-3). Native twin: cryo::FloodedJetSpec (core types.hpp) — field names and
 * semantics are identical, so a fixture's `input.flooded.jet` block parses into both engines
 * unchanged.
 *
 * AUTHORED, since E12β, from the design file — the B-3 "no authoring surface anywhere" note this
 * comment used to carry is superseded. The design-file key is `plate.jet` (a block of jets,
 * nozzleDiameter, pitch, standoff, target{x,y,w,d}, the drive — nozzleVelocity XOR volumetricFlow
 * XOR fromCycle, three-way since E12γ R7 — the optional circulationRatio that rides the from-cycle
 * drive, and the optional chfMultiplier: the canonical input dump's key order, written between
 * `floodVaporH` and `voxelSize`). Its producers on this side:
 *   - the builder's jet group (src/ui/platelab/ControlsPanel.tsx) over the store's `PlateJetUI`,
 *     serialized by `serializeJetSection` (src/store/designFile.ts), sanitized on load by
 *     `sanitizeJetConfig` (src/store/designValidation.ts), and lowered onto this type by
 *     `selectEffectiveFloodedSpec` (src/store/plateInput.ts) — which DOES emit one now, on both
 *     the manual and the from-cycle branch;
 *   - the shipped `thermetery-2hp-404a-14900k-jet` design preset
 *     (src/domain/plate/designPresets.ts);
 *   - the engine API and the golden-fixture readers, as before.
 * Native twins, key for key: cryo::app::PlateJetUI / parseJetConfig / plateSectionToOjson, and
 * cryo::plate::lowerDesign's carryJetSpec for the standalone CLI path.
 * Absent block ⇒ absent spec ⇒ the byte-identical pre-E12 flooded path, unchanged.
 *
 * Drive is `nozzleVelocity` XOR `volumetricFlow` XOR `fromCycle` (E12γ) — the array total; the
 * per-jet exit velocity is Q/(N·π·d²/4). Supplying two of the three, or none, is a spec error
 * that DROPS the credit rather than guessing — the clamp-and-warn rule of record (D-E12-5).
 */
export interface FloodedJetSpec {
  /** Integer jet count N in the array (1..FLOODED_JET_COUNT_MAX). */
  jets: number;
  /** Nozzle exit diameter d, m; included once on each axis of the full array envelope. */
  nozzleDiameter: number;
  /** Nozzle-exit velocity Un, m/s. XOR the other drives. */
  nozzleVelocity?: number;
  /** ARRAY-TOTAL volumetric flow, m³/s. XOR the others. */
  volumetricFlow?: number;
  /**
   * E12γ (R1) THE THIRD DRIVE. True ⇒ the array-total volumetric flow is not authored at all: it
   * is RESOLVED FROM THE SOLVED COLD LOOP, in the COUPLED layer, before the plate solve ever sees
   * this spec —
   *
   *     volumetricFlow = mdot_cycle · (1 − x_in) · circulationRatio / ρf(P_pool)
   *
   * with mdot_cycle the solved cycle mass flow (`LoopResult.massFlow`) and x_in the
   * EVAPORATOR-INLET (post-expansion) vapour quality (`LoopResult.statePoints`, id `'4'`). The
   * (1 − x_in) factor is the recorded modeling choice — LIQUID-ONLY CREDIT: flash gas does not
   * pass through liquid nozzles, so only the liquid fraction of the circulated mass is credited
   * as jet flow. It is conservative in the ceiling's direction.
   *
   * LAYERING (R1): the plate engine NEVER learns about cycles. The coupled `carryJetSpec` sites
   * REWRITE this drive into a concrete `volumetricFlow` and clear `fromCycle`, so everything
   * downstream of resolution is the ordinary flow-driven path (R3: no new envelope machinery).
   * A spec that reaches `jetChfMultiplier` with `fromCycle` still set was not successfully
   * resolved — because the run had no usable cycle state, or because the coupled resolver refused
   * an invalid public-API input — and is a HARD-DROP (`'fromCycleUnresolved'`), never a silent guess
   * at a flow.
   *
   * Native twin `cryo::FloodedJetSpec::fromCycle` is a plain `bool{false}`; here the key is
   * OPTIONAL, which is the same contract in JSON — absent ⇔ false ⇔ bit-identical to a pre-E12γ
   * input, and the native canonical dump emits the key present-iff-engaged for exactly that
   * reason.
   */
  fromCycle?: boolean;
  /**
   * E12γ (R1) recirculation multiplier on the resolved flow, dimensionless. Absent ⇒ 1.0, the
   * CONSERVATIVE FLOOR (a direct-fed jet passes the cycle's own liquid throughput exactly once).
   * Recirculating flooded systems run a pump loop at several times the evaporated flow, and this
   * is the labeled escape hatch for them. Valid range [1, 10]; outside it is MALFORMED at parse
   * in the DESIGN-FILE readers — never clamped, because a CR the user did not mean is a wrong
   * flow, not an out-of-envelope one. Meaningful ONLY with `fromCycle`; the two authored drives
   * carry their own array total already. A valid value is consumed entirely at resolution (it is
   * cleared from the rewritten spec), so it never reaches the correlation. All THREE design-file
   * readers enforce the range at parse (ruling R7 landed the last two): the native CLI
   * lowering `carryJetSpec`, the native app reader `cryo::app::parseJetConfig`, and this side's
   * `sanitizeJetConfig` (src/store/designValidation.ts), which is held in lockstep with the app
   * reader predicate for predicate. The coupled resolver independently enforces the same closed
   * range as a public-API invariant: an invalid value produces no flow and no successful
   * `JET_FLOW_FROM_CYCLE` disclosure, leaving the authored drive for the plate-side hard drop.
   *
   * E12δ (#60 AC-3): that hard drop NAMES THE CAUSE — `circulationRatioOutOfRange`, not the
   * generic `fromCycleUnresolved` umbrella, which keeps its other causes (no solved loop, no
   * SatTable, an unclassifiable evaporator-inlet flash). The plate engine reads CR for THAT
   * classification only: it never derives a flow from it, never lets it reach the correlation,
   * and never consults a cycle to make the call — it checks this field against the domain this
   * comment publishes, which is ordinary spec well-formedness. The range is named once, as
   * FLOODED_JET_CIRCULATION_RATIO_MIN / _MAX.
   */
  circulationRatio?: number;
  /** Centre-to-centre jet pitch, m (square array cell). */
  pitch: number;
  /** Nozzle-exit-to-plate standoff H, m. */
  standoff: number;
  /** Footprint the credit applies inside; on the correlation path it must contain the full bore
   * envelope (plate-local, m). */
  target: FloodedJetTarget;
  /**
   * D-E12-6 LABELED escape hatch: an explicit user multiplier that BYPASSES the correlation
   * (and every envelope test on the correlation inputs) but NOT the structural jet-count, target,
   * drive-XOR, or from-cycle circulation-ratio contracts. It keeps the SAME cap and the same
   * jetChfApplied labeling. Mutually exclusive with the correlation path by precedence — when
   * present the correlation is never evaluated. Absent ⇒ the correlation path.
   */
  chfMultiplier?: number;
}

/**
 * floodedPool pool conditions (E4/P2). Runtime-only — never a design-file section; the
 * store assembles it from the same source keys the channels UI persists.
 */
export interface FloodedPoolSpec {
  /** CoolProp fluid name of the pool refrigerant. */
  refrigerant: string;
  /** Pool (evaporating) pressure, Pa. Tsat/pr/properties all derive from this. */
  pressure: number;
  /**
   * Level-from-charge inverse inputs (E4/P3 M2). Present iff the compressor carries a
   * commanded charge AND the cycle result supplies the external inventory — assembled by
   * the store; absent ⇒ M1 user-set level (input.floodLevel). Runtime-only.
   */
  chargeInverse?: {
    /** Commanded total system charge, kg. */
    commandedKg: number;
    /** Charge held OUTSIDE the evaporator: Σ ChargeItem.mass over segments ≠ 'evaporator'
     *  from the cycle result's forward inventory, kg. */
    externalInventoryKg: number;
    /** Loop mass flow, kg/s — sets the characteristic quality for the Zivi void term. */
    mdotTotal: number;
  };
  /**
   * E12 (D-E12-3): OPT-IN jet-impingement effective-CHF spec. Present ⇒ the flooded post-solve
   * peak walk divides the local face flux by a clamped multiplier inside the target footprint.
   * Declared LAST (the native twin's arity-stability rule for its positional brace-init
   * literals). Absent ⇒ BYTE-IDENTICAL to the pre-E12 flooded path.
   */
  jet?: FloodedJetSpec;
}

/**
 * E8/α (D-E8-1): procedural integrated-heat-spreader (IHS/lid) slab, voxel-level augmentation.
 * Footprint `{x, y, w, d}` is in the SAME units and coordinate convention as HeatSourceRect
 * (METERS, plate-local from the mesh bbox min — the SI engine invariant). `thicknessMm` is the
 * ONE mm-suffixed field, converted once at the boundary (`t = thicknessMm * 1e-3`). Exactly ONE
 * slab in v1. After voxelization the grid extends DOWNWARD by `ceil(t/dx)` layers (origin.z
 * shifts down by that many · dx) and slab voxels are marked solid under the footprint — no STL
 * mutation. The slab inherits `PlateMaterial` k (Cu-on-Cu exact; different-k IHS is out of
 * scope). Allowed ONLY with wetted modes that do not wet the plate's exterior base
 * (internalChannels / bath — D-E8-2). Absent ⇒ byte-identical everywhere.
 */
export interface IhsBlockSpec {
  x: number; // footprint min-corner x, m (plate-local, mesh-bbox-min origin)
  y: number; // footprint min-corner y, m
  w: number; // footprint width (x extent), m
  d: number; // footprint depth (y extent), m
  /** Slab thickness, MILLIMETERS — the one mm-suffixed field; `t = thicknessMm * 1e-3` at the boundary. */
  thicknessMm: number;
}

export interface PlateSimInput {
  /** E16: raw authored method; unsupported requests refuse before uniform preparation. */
  discretization?: unknown;
  mesh: TriangleMesh;
  /** Voxel edge length, m (uniform). */
  voxelSize: number;
  material: PlateMaterial;
  /** Coolant-side convection coefficient, W/(m²·K). */
  hCoolant: number;
  /** Coolant temperature (evaporating refrigerant Tsat, or manual), K. */
  Tcoolant: number;
  wettedMode: WettedMode;
  /**
   * floodedPool only (design v5): liquid level as a FRACTION of the solid z-extent (0..1).
   * Ignored by the other modes; solver consumption lands in E4/P2.
   */
  floodLevel?: number;
  /**
   * floodedPool only (design v5 amendment, E4/P2): vapor-side Robin h applied at Tsat to
   * wetted-set faces ABOVE the liquid level, W/(m²·K). 0 (and absent) = adiabatic — those
   * faces get no Robin entry. Canonical serialized form of 0 is ABSENT.
   */
  floodVaporH?: number;
  /**
   * floodedPool only (E4/P2): pool fluid + pressure the Cooper closure evaluates at.
   * RUNTIME-ONLY — assembled by the store from the channels source keys (fromCycle loop[0]
   * Pe, or manual refrigerant+pressure); never serialized into the design file. (E12β: the `jet`
   * SUB-block is the one exception — it has no channels-UI source to be reassembled from, so it
   * persists in its own right as `plate.jet`; see FloodedJetSpec.)
   */
  flooded?: FloodedPoolSpec;
  load: LoadMap;
  /** Optional convection on non-wetted, non-loaded exterior faces. Omit → adiabatic. */
  hAmbient?: number; // W/(m²·K)
  Tambient?: number; // K
  /** Solver caps. */
  maxIterations?: number; // default 5000
  tolerance?: number; // relative residual, default 1e-6
  /**
   * D-V4-2 total grid-cell cap override. Absent ⇒ MAX_TOTAL_CELLS (2.5M) — byte-identical to
   * pre-V4 including the GRID_TOO_LARGE refusal text. An explicit value raises (or lowers) the
   * cap identically in BOTH engines; the engine refuses any value above MAX_STRUCTURAL_CELLS
   * (2^31−1) with GRID_CAP_UNSUPPORTED (linear cell indices must fit int32). The default 2.5M cap
   * exists to bound the WASM32 browser worker's memory + interactive latency, not the solver — so
   * this override is honored; per-engine UI *field clamps* diverge (web 8M / native structural),
   * but the ENGINE behavior does not. Persists as an additive optional plate-section design key.
   */
  maxTotalCells?: number;
  /**
   * D-V4-7 solid-cell cap override. Absent ⇒ MAX_SOLID_CELLS (600,000) — byte-identical to
   * pre-V4.1 INCLUDING the TOO_MANY_SOLID_CELLS refusal text and its suggested-voxel-size formula
   * (both parameterize on the effective cap). An explicit value raises (or lowers) the solver's
   * solid-unknown cap identically in BOTH engines; a value above MAX_STRUCTURAL_CELLS (2^31−1) is
   * refused with the EXISTING GRID_CAP_UNSUPPORTED (linear cell indices must fit int32 — same guard
   * as maxTotalCells, no new warning code). The default 600k cap is a WASM32 single-threaded-worker
   * latency guard (solid cells are the CG unknowns; the E1/E4 outer loops and solve-for bisection
   * multiply per-solve cost), not a correctness limit — so this override is honored; per-engine UI
   * *field clamps* diverge (web 2M / native structural), but the ENGINE behavior does not. Persists
   * as an additive optional plate-section design key.
   */
  maxSolidCells?: number;
  /**
   * E1: per-channel two-phase march — replaces the uniform hCoolant/Tcoolant
   * BC on fed channels. Absent ⇒ E0 behavior byte-identical.
   */
  channels?: ChannelFlowSpec;
  /**
   * E7α bath family (LN2 pot / dry-ice bath). Present ⇒ the wettedMode 'bath' interior-cavity
   * pool solve runs; hCoolant/Tcoolant are unused (the pool state comes from here). RUNTIME-ONLY
   * — never serialized into the design file. Absent ⇒ byte-identical.
   */
  bath?: BathSpec;
  /**
   * E5γ (D-E5-6): inverse solve-for-power under a junction-temperature limit. Present ⇒ the
   * returned result is the FORWARD SOLVE AT THE FOUND ALLOWABLE POWER of the designated source
   * (all other sources held fixed), plus a `solveForResult` readout. `label` must match exactly
   * one HeatSourceRect (zero/multiple ⇒ SOLVEFOR_BAD_SOURCE, forward solve at input powers).
   * A designated source with absent `contactResistance` solves with R″ = 0 (the limit is then
   * effectively a base-temperature limit). RUNTIME-ONLY — never serialized into the design
   * file. Absent ⇒ byte-identical.
   */
  solveFor?: SolveForSpec;
  /**
   * E8/α (D-E8-1): optional meshed-IHS slab. Present ⇒ the grid is augmented downward by a fused
   * copper slab under `ihsBlock`'s footprint (origin.z shifts), on-slab sources land on the slab
   * underside and get the split-TIM decoration (D-E8-4). Supported in EVERY wetted mode (D-E8γ-3
   * lifted the D-E8-2 base-wetting restriction): the slab and mounting annulus are adiabatic
   * load-face-region faces (collectBoundaryFaces baseLayers, D-E8γ-1), so exterior-wetting modes no
   * longer wet the flanks. Absent ⇒ byte-identical. Persists (D-E8-8) — a design-file plate-section
   * field, not raw-adoption.
   */
  ihsBlock?: IhsBlockSpec;
  /**
   * v0.7 (coupled probe-efficiency change set): CROSS-SOLVE warm start — a full-grid temperature
   * field from a PREVIOUS solve of the SAME geometry, used only as an initial guess. RUNTIME-ONLY —
   * assembled by the coupled orchestrator between its candidate solves (the FloodedPoolSpec /
   * SolveForSpec pattern); never serialized into the design file, never authored by a user.
   * Absent ⇒ byte-identical (the flooded goldens are frozen against this).
   *
   * Consumed by the floodedPool solver ONLY: it seeds the first ladder conduction solve and, in place
   * of the uniform-flux bootstrap EVALUATION, bootstraps the Picard wall field by sampling the field
   * at the wetted faces. A field whose length does not match the voxel grid total is IGNORED (the
   * cheap, explicit guard against a geometry mismatch); convergence tests are untouched either way,
   * so the warm start can only change how many evaluations the fixed point costs — never whether the
   * accepted iterate satisfies the tolerances.
   */
  warmStart?: PlateWarmStart;
}

/**
 * v0.7 cross-solve warm start (see `PlateSimInput.warmStart`). `T` is a FULL-GRID temperature field
 * indexed exactly like `PlateSimResult.T`/`ConductionSolution.T` (length nx·ny·nz, NaN allowed at
 * void cells — non-finite entries fall back to the cold guess per cell).
 *
 * APPROXIMATE BY DESIGN: the coupled orchestrator's source is `PlateSimResult.T`, which is Float32Array
 * (the published-rounding contract), widened back to f64 here. The warm start is therefore a rounded
 * copy of the previous field, and it is used ONLY as a starting guess — no result is derived from it.
 */
export interface PlateWarmStart {
  /** Full-grid temperature field, K (length nx·ny·nz). */
  T: Float64Array;
}

/** E5γ (D-E5-6) solve-for-power designation. */
export interface SolveForSpec {
  /** Label of the designated HeatSourceRect — must match exactly one source. */
  label: string;
  /** Junction-temperature limit the designated source must not exceed, K. */
  maxJunctionTemp: number;
}

/**
 * Level-from-charge solve readouts (E4/P3 M2) — the pinned result contract for the
 * quasi-static duty↔void↔level↔h outer loop.
 */
export interface FloodedChargeResult {
  /** Solved liquid level as a fraction of the solid z-extent, 0..1. */
  levelFraction: number;
  /** The same level as a height above the solid z-min, m. */
  levelHeightM: number;
  /** Void (swell) fraction of the below-level liquid column at operating flux, 0..1. */
  swellFraction: number;
  /** Liquid inventory held below the level, kg. */
  liquidMassKg: number;
  /** Vapor-space inventory above the level (within the bbox-minus-solid profile), kg. */
  vaporMassKg: number;
  /**
   * Peak pool flux / EFFECTIVE CHF at the converged state — i.e. the FLOODED_CHF_MARGIN ratio.
   * Under E12 the denominator is the jet-multiplied ceiling inside the jet footprint and the
   * plain Zuber value outside it; with no jet spec it is Zuber CHF exactly, as before. This is a
   * SERIALIZED M2 output, and it is the second carrier of the effective ratio alongside the
   * (never-serialized) FloodedChfDiagnostics side channel — review B-4/MINOR-4.
   */
  chfRatio: number;
  /** Outer quasi-static iterations consumed (cap 6). */
  outerIterations: number;
  /** False ⇒ FLOODED_LEVEL_NOT_CONVERGED was pushed and the level is the best iterate. */
  converged: boolean;
}

/**
 * E5/α per-source contact-resistance readouts. One entry per load rect that
 * carries `contactResistance` AND landed on solid cells (rects dropped with
 * LOAD_OUTSIDE_PLATE emit nothing — they were not simulated). Field order is
 * the pinned serialization order (parity/golden discipline).
 */
export interface ContactSourceResult {
  /** Echo of HeatSourceRect.label; omitted when the rect carries none. */
  label?: string;
  /** Mean base temperature over THIS rect's loaded cells (finite T only), K. */
  TbaseAvg: number;
  /** Power this rect applied to the solve, W. */
  appliedPower: number;
  /** Echo of the input R″, K·mm²/W. */
  contactResistance: number;
  /**
   * Implied die/junction-side temperature above the TIM/IHS stack, K.
   * Lumped (E5α): TbaseAvg + (appliedPower / (w·d)) · R″ · 1e-6 (the 1e-6 is mm²→m²).
   * Meshed on-slab (E8α, D-E8-4): TbaseAvg(slab underside) + q″·tim1R·1e-6 +
   * (q″/spreadRatio)·tim2R·1e-6, with q″ = appliedPower/(w·d).
   */
  junctionTemp: number;
  /**
   * D-V4-1 PEAK-anchored junction temperature, K — the honest "max junction
   * temperature" the solve-for-power limit constrains. Identical stack arithmetic
   * to `junctionTemp` with the base anchor replaced by the PEAK finite base T over
   * THIS rect's loaded cells (TbasePeak) instead of the mean (TbaseAvg). Because
   * the peak base T ≥ the mean base T over the same cells and the stack term is
   * shared, junctionTempPeak ≥ junctionTemp always. A TEC-anchored rect anchors on
   * the SCALAR cold-side Tc with no spatial field, so peak and mean coincide:
   * junctionTempPeak === junctionTemp EXACTLY (same expression, same anchor, no
   * recompute divergence). NaN rules mirror TbaseAvg/junctionTemp (all-excluded ⇒
   * NaN). `junctionTemp` (mean) is UNCHANGED — the two ship side by side.
   */
  junctionTempPeak: number;
  /**
   * E8/α (D-E8-4): meshed-IHS extras. Present IFF this source is ON-SLAB (an active `ihsBlock`
   * whose footprint fully contains this rect). Post-assigned, never in the literal — absent on
   * every lumped/off-slab source so pre-E8 results stay byte-identical. `contactResistance` on an
   * on-slab source is 0 (its lumped R″ is ignored — the split TIMs replace it); `tim1R`/`tim2R`
   * echo the (canonical-absent-at-0) inputs. `spreadRatio = area(clamped 45° cone)/(w·d) ≥ 1`.
   */
  onIhs?: boolean;
  spreadRatio?: number;
  tim1R?: number;
  tim2R?: number;
}

/**
 * E7γ (D-E7-14) per-stage TEC readouts. One entry per load rect that carries `tec` AND landed on
 * solid cells. Declared field order is for the native mirror + readability only (the golden
 * canonicalizer sorts keys alphabetically, so struct order does not affect golden bytes). `COP`
 * is OPTIONAL and post-assigned only when `P_elec > 0` (D-E7-21): at I = 0 the stage is off,
 * `P_elec = 0`, and `COP = Qc/P_elec` is non-finite — the golden canonicalizer THROWS on a
 * non-finite scalar, so it is omitted (never a sentinel 0).
 */
export interface TecStageResult {
  /** Echo of HeatSourceRect.label; omitted when the rect carries none. */
  label?: string;
  /** Drive current used, A (echo of the input). */
  current: number;
  /** Derived Seebeck coefficient α (scaled by modules), V/K. */
  alpha: number;
  /** Derived electrical resistance R (scaled by modules), Ω. */
  R: number;
  /** Derived thermal conductance K (scaled by modules), W/K. */
  K: number;
  /** Solved cold-side (die-junction) temperature, K. */
  Tc: number;
  /** Solved hot-side (plate-base) temperature, K. */
  Th: number;
  /** Cold-side heat pumped (= die load Q_die), W. */
  Qc: number;
  /** Hot-side heat rejected into the plate (= Qc + P_elec), W. */
  Qh: number;
  /** Electrical power drawn, W (= V·I = Qh − Qc). */
  powerElec: number;
  /** Coefficient of performance Qc/P_elec; omitted when P_elec ≤ 0 (D-E7-21). */
  COP?: number;
}

export interface VoxelGridInfo {
  nx: number;
  ny: number;
  nz: number;
  dx: number; // voxel size, m
  /** World position of voxel (0,0,0) min corner, m. */
  origin: [number, number, number];
}

export interface PlateSimResult {
  ok: boolean;
  grid: VoxelGridInfo;
  /** 1 = solid, 0 = void. Length nx·ny·nz, x-fastest (i + nx*(j + ny*k)). */
  solid: Uint8Array;
  /** Temperature per voxel, K. NaN for void voxels. Same indexing as solid. */
  T: Float32Array;
  Tmax: number; // K
  TmaxLocation: [number, number, number]; // world coords, m
  /** Area-weighted average temperature over heated base cells, K. */
  TbaseAvg: number;
  /** (TbaseAvg - Tcoolant) / totalPower, K/W. */
  Rjc: number;
  totalPower: number; // W
  wettedArea: number; // m²
  energyBalance: { Qin: number; Qout: number; relError: number };
  iterations: number;
  residual: number;
  warnings: SimWarning[];
  error?: string;
  /** E1 per-channel results. Present iff the input carried `channels`. */
  channels?: PlateChannelsResult;
  /**
   * Flooded level-from-charge readouts (E4/P3 M2). Present IFF the input carried
   * `flooded.chargeInverse` (the M1 user-set-level solve emits nothing here, keeping the
   * P2 golden byte-stable — the channels-result presence rule).
   */
  flooded?: FloodedChargeResult;
  /**
   * E5/α per-source junction/case readouts. Present IFF any load rect carries
   * `contactResistance` (the channels/flooded presence rule) — inputs without
   * it keep results byte-identical to pre-E5.
   */
  contactSources?: ContactSourceResult[];
  /**
   * E7α bath solve readouts. Present IFF a bath solve produced a result (post-assigned, the
   * channels/flooded presence rule — early-error bath paths return a bare grid result and set
   * nothing here). Absent on every non-bath path ⇒ results byte-identical.
   */
  bath?: BathResult;
  /**
   * E7γ per-stage TEC readouts (D-E7-14, rev. post-γ-review contracts#5). Present IFF a TEC solve
   * produced VALID stages (post-assigned, the channels/flooded presence rule) — NOT merely "IFF a
   * rect carries `tec`": it is ABSENT on thermal runaway (no steady state, D-E7-20), on an unusable
   * datasheet (flagged TEC_DATASHEET_INCONSISTENT), and on the deferred E1/E4 base modes (flagged
   * TEC_UNSUPPORTED_MODE). So a consumer must NOT rely on "rect has `tec` ⇒ tecStages exists".
   * Absent on every non-TEC path ⇒ results byte-identical.
   */
  tecStages?: TecStageResult[];
  /**
   * E5γ (D-E5-6) solve-for-power readout. Present IFF the input carried `solveFor` AND its
   * label matched exactly one HeatSourceRect (post-assigned, the channels/flooded presence
   * rule; the SOLVEFOR_BAD_SOURCE path emits nothing here). The carrying result IS the forward
   * solve at the found allowable power — its warnings (CHF, film-boiling, LOWPR, …) are the
   * honest readouts at that power; solveFor's own warnings are appended after them.
   */
  solveForResult?: SolveForResult;
  /**
   * D-V6-2/D-V6-3: coupled-FORWARD loop readout. Present IFF a plain (non-solve-for) From-cycle
   * flooded-pool run was routed through the coupled module and the cycle was FEASIBLE at the imposed
   * load (the coupled-forward refusal path — LOOP_CAPACITY_EXCEEDED, ok:false — attaches nothing
   * here). Post-assigned; absent on every plate-local forward run and every solve-for run so all
   * existing results stay byte-identical.
   */
  forwardLoop?: CoupledForwardLoop;
  /** Present on E1+ solver paths only (E0 results stay byte-identical). */
  provenance?: ResultProvenance;
}

/**
 * E5γ (D-E5-6) solve-for-power readouts. `allowablePower`/`achievedJunctionTemp` are
 * finite-guarded optionals (the D-E7-21 rule — the golden canonicalizer throws on a
 * non-finite scalar); both are present on every non-degenerate path. Field order is the
 * pinned serialization order (parity/golden discipline; the canonicalizer sorts keys).
 */
export interface SolveForResult {
  /** Echo of the matched designated-source label. */
  label: string;
  /**
   * 'affine' — the pure-E0 closed form (two probe solves + superposition, fact #5);
   * 'bisection' — the generic deterministic scalar root-find every other path uses.
   */
  method: 'affine' | 'bisection';
  /** Total forward solves consumed (probes + bracketing + bisection + verification). */
  solves: number;
  /**
   * False ⇒ SOLVEFOR_NOT_CONVERGED was pushed: a non-finite probe objective, an unbracketable
   * limit at the 1e6 W cap, or the bisection iteration cap. The result is the forward solve at
   * the best-known power (the original input powers when no finite estimate exists).
   */
  converged: boolean;
  /** Found allowable power for the designated source, W. Absent when no finite estimate exists. */
  allowablePower?: number;
  /** Junction temperature achieved at `allowablePower` in the returned solve, K. Absent when non-finite. */
  achievedJunctionTemp?: number;
  /**
   * D-V4-8: which constraint bound the allowable power. Present-IFF a POOL-BOILING wetted mode
   * (floodedPool, or a nucleatePool bath) ran the solve-for — the presence rule keeps every
   * non-pool solve-for (E0/E1/single-phase/TEC) byte-identical (the two frozen E0/E1 solve-for
   * goldens gain no key). 'junction' — the maxJunctionTemp limit bound first; 'chf' — the flooded
   * Zuber-CHF burnout bound (chfRatio ≥ 1) bound below the junction limit, so `achievedJunctionTemp`
   * honestly sits BELOW the limit; 'filmBoiling' — the bath's per-fluid nucleate-boiling superheat
   * ceiling bound first. Post-assigned (never in the result literal).
   */
  bindingConstraint?: BindingConstraint;
  /**
   * D-V5-4: coupled solve-for-power loop readout — the CYCLE state at the loop-limited allowable.
   * Post-assigned present-IFF the COUPLED module (src/engine/coupled/) produced this result (the
   * presence rule ⇒ the 33 plate goldens, which never run the coupled path, gain no key). Absent on
   * every plate-local solve-for. Present whenever `bindingConstraint === 'loop'` and also on the
   * junction/chf coupled paths (the cycle was still re-solved at each candidate). Native mirror:
   * std::optional<SolveForLoopReadout>.
   */
  loop?: {
    /** Pool (evaporating) pressure at the allowable, Pa — the low loop's Pe. */
    poolPressure: number;
    /** Pool boiling temperature at the allowable, K — the low loop's dew temperature at Pe. */
    poolTemp: number;
    /** The cycle solver's max scaled residual at the final (allowable) re-solve. */
    cycleResidual: number;
    /** The cycle solver's `ok` at the final (allowable) re-solve. */
    cycleConverged: boolean;
    /**
     * D-V6-2: the stage-1 loop capacity ceiling `x` — the maximum cold-loop imposed load (Q_total,
     * W) for which the cycle stays sub-critical (the `cycleFeasible` triad). Post-assigned present-IFF
     * the loop capped BELOW SOLVEFOR_POWER_CAP_W (a loop generous to the cap leaves this absent — its
     * capacity is beyond the search range). This is the total imposed load, NOT the designated-source
     * allowable (`allowablePower` = `capacity − Σ other sources` when the loop binds).
     */
    capacity?: number;
    /**
     * D-V6-2: the loop turndown floor — the minimum cold-loop imposed load (Q_total, W) at which the
     * cycle still converges (the lower edge of the feasible interval; below it the deep-turndown
     * coupling no longer converges). Post-assigned when finite. A NUMERIC solver limit, not a
     * validated compressor minimum-capacity — a real machine's practical floor is higher.
     */
    turndownFloor?: number;
  };
}

/**
 * D-V6-2/D-V6-3: coupled-FORWARD loop readout — the CYCLE state at the imposed load on a plain
 * (non-solve-for) From-cycle flooded-pool run. Attached to PlateSimResult.forwardLoop present-IFF
 * the coupled-forward path produced the result (the `poolFromCycle` presence rule — the presenter
 * keys the "Loop capacity"/pool rows on the store's poolFromCycle flag). Distinct from
 * SolveForResult.loop (which rides the solve-for result); this is the honest floated operating point
 * of a forward run. Native mirror: std::optional<CoupledForwardLoop>.
 */
export interface CoupledForwardLoop {
  /** Pool (evaporating) pressure at the imposed load, Pa — the low loop's Pe. */
  poolPressure: number;
  /** Pool boiling temperature at the imposed load, K — the low loop's dew temperature at Pe. */
  poolTemp: number;
  /** The cycle solver's max scaled residual at the forward re-solve. */
  cycleResidual: number;
  /** The cycle solver's `ok` at the forward re-solve. */
  cycleConverged: boolean;
  /**
   * The stage-1 loop capacity ceiling, W — present only when cheaply known. A forward run does ONE
   * cycle solve (no stage-1 bisection), so it is ABSENT on the forward path (D-V6-2/D-V6-3).
   */
  capacity?: number;
}

/**
 * D-V4-8 / D-V5-4 solve-for-power binding constraint. 'junction'|'chf'|'filmBoiling' are the
 * pool-boiling PLATE-LOCAL binders (D-V4-8); 'loop' (D-V5-4) is emitted ONLY by the coupled
 * module when the attached vapor-compression cycle has no sub-critical operating point above the
 * candidate load (the die itself stays under its junction limit — the loop capacity capped it).
 */
export type BindingConstraint = 'junction' | 'chf' | 'filmBoiling' | 'loop';

// ---------------------------------------------------------------------------
// E1: refrigerant-channel simulation (per-channel two-phase march)
// ---------------------------------------------------------------------------

/**
 * User-designated port region, plate-local meters. Doubles as a flood-fill
 * seal: void cells inside a port region are never traversed by the outside
 * flood fill, so a channel open to the exterior only through its ports still
 * classifies as internal.
 */
export type PortRegion =
  | { shape: 'box'; min: [number, number, number]; max: [number, number, number] }
  | { shape: 'sphere'; center: [number, number, number]; radius: number };

export type BoilingCorrelation = 'gungorWinterton' | 'kandlikar';

/**
 * E7β single-phase discriminant on ChannelFlowSpec (D-E7-8). Absent ⇒ `'twoPhase'`
 * EXACTLY (the two `plate-e1-*` goldens stay byte-identical — the presence rule).
 * `'singlePhase'` swaps the two-phase march/h-field for the sensible-enthalpy march
 * and the single-phase liquid h-field; the boiling closure is NEVER reached.
 * `'supercritical'` (E7ζ, D-E7-25 — EXPERIMENTAL) rides the same enthalpy-state march
 * but with a dense CO2 property table and the Jackson property-ratio Nusselt closure;
 * requires operating P > Pcrit (else `SC_SUBCRITICAL_PRESSURE` REFUSES). Absent ⇒
 * `'twoPhase'` still, so the β sp golden and both E1 goldens stay byte-identical.
 */
export type ChannelPhase = 'twoPhase' | 'singlePhase' | 'supercritical';

/**
 * Present ⇒ the E1 per-channel march replaces the uniform coolant BC.
 * Absent ⇒ E0 behavior byte-identical (no new work, no new result fields).
 */
export interface ChannelFlowSpec {
  /** CoolProp fluid name. */
  refrigerant: string;
  /** Total refrigerant mass flow into the plate, kg/s (cycle massFlow or manual). */
  mdotTotal: number;
  /** Inlet pressure, Pa (cycle Pe or manual). */
  inletPressure: number;
  /** Inlet enthalpy, J/kg (cycle h4, or derived from a manual inlet quality). */
  inletEnthalpy: number;
  /**
   * Optional inlet quality, 0–1. When present the WORKER overwrites
   * inletEnthalpy with hF + x·hfg from the built saturation table at
   * inletPressure (the UI layer has no property access; callers pass
   * inletEnthalpy = 0 alongside it).
   */
  inletQuality?: number;
  inlet: PortRegion;
  outlet: PortRegion;
  /** Default 'gungorWinterton'. */
  correlation?: BoilingCorrelation;
  /** Outer CHT iteration cap. Default 12, clamped to [2, 30]. */
  maxOuterIterations?: number;
  /**
   * E7β (D-E7-8). Absent ⇒ `'twoPhase'` EXACTLY (byte-identical two-phase path).
   * `'singlePhase'` selects the sensible-enthalpy waterblock march.
   */
  phase?: ChannelPhase;
  /**
   * E7β single-phase drive input, K (D-E7-8). The subcooled inlet temperature.
   * `inletEnthalpy` STAYS REQUIRED (do NOT loosen it — that would let malformed
   * two-phase specs typecheck, review contracts#10): single-phase callers author
   * `inletEnthalpy: 0` alongside `inletTemperature`, and the WORKER resolves it to
   * the real inlet enthalpy `h(inletTemperature, inletPressure)` off the built
   * LiquidPropTable (the `inletQuality` precedent).
   */
  inletTemperature?: number;
}

/**
 * Precomputed saturation-property table, built worker-side (the plate module
 * stays CoolProp-free). All arrays share one length, P ascending log-spaced;
 * interpolation is Fritsch–Carlson monotone cubic in ln P (C¹ — smooth for
 * every layer that finite-differences through it). Accessors clamp to the
 * table range and warn (PROPS_TABLE_CLAMP) — never NaN.
 */
export interface SatTable {
  fluid: string;
  Pcrit: number; // Pa
  Tcrit: number; // K
  molarMass: number; // kg/mol
  P: Float64Array;
  Tbubble: Float64Array;
  Tdew: Float64Array;
  hF: Float64Array;
  hG: Float64Array;
  rhoF: Float64Array;
  rhoG: Float64Array;
  muF: Float64Array;
  muG: Float64Array;
  kF: Float64Array;
  kG: Float64Array;
  cpF: Float64Array;
  cpG: Float64Array;
  /** Surface tension, N/m (future correlations; range-guarded like the rest). */
  sigma: Float64Array;
  /**
   * E8/γ (D-E8γ-4): present (and false) IFF the table was built in the 'eos' column mode AND at
   * least one transport column (muF/muG/kF/kG) had zero valid saturation points and was zero-filled
   * — the transport-dependent closures are unavailable, but the EOS/cp/sigma columns are usable
   * (the flooded pool closure consumes no transport column). Absent ⇒ transport is valid (the 'full'
   * default and every eos build whose transport resolved). Post-assigned, never in the literal.
   */
  transportValid?: boolean;
}

/**
 * E7β subcooled-liquid property table for the single-phase waterblock march (D-E7-9).
 * A SatTable-shaped twin, but keyed on TEMPERATURE at a single operating pressure (the
 * `SatTable` liquid side is explicitly REJECTED — it samples saturated-liquid props at
 * `Tsat(P)`, ~2× wrong for a cold subcooled block). Built worker-side from
 * `PropsSI('H'/'D'/'V'/'L'/'C', 'T', T, 'P', pressure, fluid)` over `[T_in, T_in + ΔT_max]`,
 * C¹-interpolated in T (Fritsch–Carlson, reusing satTable.ts). All arrays share one length,
 * T ascending; `h` is therefore ascending too (cp > 0) — its own monotone knot set is what the
 * march inverts to resolve the local `T = T(h_local)` (review physics#8). The plate module
 * stays CoolProp-free — it only ever receives the finished table.
 */
export interface LiquidPropTable {
  fluid: string;
  /** Operating pressure the table was sampled at, Pa. */
  pressure: number;
  /** Saturation temperature at `pressure`, K — the `SP_BOILING_ONSET` reference (`T_w > Tsat`). */
  Tsat: number;
  /** Temperature knots, K (ascending; band = [first, last]). */
  T: Float64Array;
  /** Specific enthalpy h(T, pressure), J/kg (ascending — the T↔h inverse key). */
  h: Float64Array;
  /** Density ρ(T, pressure), kg/m³. */
  rho: Float64Array;
  /** Dynamic viscosity μ(T, pressure), Pa·s. */
  mu: Float64Array;
  /** Thermal conductivity k(T, pressure), W/(m·K). */
  k: Float64Array;
  /** Specific heat cp(T, pressure), J/(kg·K). */
  cp: Float64Array;
}

/**
 * E7ζ supercritical property table for the sCO2 Jackson march (D-E7-26 rev — EXPERIMENTAL). The
 * LiquidPropTable's structural twin (T-keyed at one operating pressure P > Pcrit, C¹-interpolated
 * in T; `h` ascending because cp > 0 at supercritical pressure, so its knot set inverts to
 * `T = T(h_local)`), but the node placement is NOT uniform: a stated uniform base grid PLUS an
 * accuracy-based DETERMINISTIC refinement that bisects the interval containing `Tpc` (argmax cp,
 * located by a fixed fine scan — inputs are (P, band) ONLY, never solver state) until the midpoint
 * cp interpolation error falls below `cpTol` or a fixed max depth is hit. `buildSupercriticalPropTable`
 * ASSERTS the tabulated cp maximum captures ≥ 90 % of the CoolProp cp maximum over the band (the
 * 8 MPa spike is ~9× and only a fraction of a K wide — a coarse grid corrupts the `cp_b` denominator
 * in the Jackson ratio). `Tpc` and `cpMax`/`ipc` are carried for the pseudo-critical crossing
 * detector and the SBO deterioration criterion. No `Tsat` (supercritical — no saturation dome).
 */
export interface SupercriticalPropTable {
  fluid: string;
  /** Operating pressure the table was sampled at, Pa (> Pcrit). */
  pressure: number;
  /** Critical pressure of the fluid, Pa — the P > Pcrit guard reference. */
  Pcrit: number;
  /** Pseudo-critical temperature at `pressure`, K (argmax cp over the band). */
  Tpc: number;
  /** CoolProp cp maximum over the band, J/(kg·K) — the ≥90%-capture assertion reference. */
  cpMax: number;
  /** Specific enthalpy at Tpc, J/kg — the SBO deterioration denominator `i_pc` (D-E7-28). */
  ipc: number;
  /** Temperature knots, K (ascending; non-uniform after refinement; band = [first, last]). */
  T: Float64Array;
  /** Specific enthalpy h(T, pressure), J/kg (ascending — the T↔h inverse key). */
  h: Float64Array;
  /** Density ρ(T, pressure), kg/m³. */
  rho: Float64Array;
  /** Dynamic viscosity μ(T, pressure), Pa·s. */
  mu: Float64Array;
  /** Thermal conductivity k(T, pressure), W/(m·K). */
  k: Float64Array;
  /** Specific heat cp(T, pressure), J/(kg·K). */
  cp: Float64Array;
}

export interface ChannelResult {
  /** 0-based, deterministic (first-encounter order in the linear voxel scan). */
  id: number;
  cellCount: number;
  /** Geodesic inlet→outlet length, m. */
  length: number;
  volume: number; // m³
  avgHydraulicDiameter: number; // m
  mdot: number; // kg/s
  dP: number; // Pa
  /** Vapor quality at exit; null when superheated at exit. */
  exitQuality: number | null;
  /** K; 0 when still two-phase at exit. */
  exitSuperheat: number;
  dryout: boolean;
  /** Onset position (first bin with x ≥ threshold), m; null when no dryout. */
  dryoutS: number | null;
  /**
   * Continuous margin to the dryout threshold (positive = margin remaining),
   * K-equivalent. Mandated by the validation lane: flag-parity gates between
   * preview and truth backends key off this margin, not the boolean.
   */
  dryoutMarginK: number;
  /** Area-weighted mean h over this channel's wetted faces, W/(m²·K). */
  hMean: number;
  /** Refrigerant mass in this channel (Zivi mean density per bin), kg. */
  charge: number;
  /** Per-bin profiles, sized to THIS channel's bin count (self-describing). */
  s: Float64Array; // m
  h: Float64Array; // W/(m²·K)
  x: Float64Array; // quality (clamped for regime tests)
  P: Float64Array; // Pa
  Tf: Float64Array; // K, local fluid temperature
  qpp: Float64Array; // W/m², wall heat flux
  /**
   * E7β (D-E7-10). Present ⇒ this channel ran the single-phase sensible march
   * (`exitQuality = null`, `exitSuperheat = 0`, `dryout = false`; `Tf` carries the
   * sensible temperature rise, exit T = `Tf[last]`). Absent ⇒ two-phase (byte-identical).
   * `'supercritical'` (E7ζ, D-E7-25) is the sCO2 Jackson march — same non-two-phase
   * signal (`exitQuality = null`), `Tf` carries the supercritical temperature profile.
   * Post-assigned — never in the result literal (the presence rule).
   */
  phase?: 'singlePhase' | 'supercritical';
}

export interface PlateChannelsResult {
  channels: ChannelResult[];
  /** Largest per-channel bin count (channels may differ; profiles are self-sized). */
  nBins: number;
  /** Common inlet→outlet ΔP across the parallel channels, Pa. */
  totalDP: number;
  mixedExitEnthalpy: number; // J/kg
  mixedExitSuperheat: number; // K
  /** Heat into the refrigerant at convergence, W. */
  duty: number;
  outerIterations: number;
  converged: boolean;
  /** Per-voxel channel id, -1 = not a fed channel. Indexing = solid. Transferable. */
  channelId: Int32Array;
  /** Per-voxel s-bin index, -1 = n/a. Indexing = solid. Transferable. */
  sBin: Int16Array;
  /**
   * E7β (D-E7-10). Present ⇒ the single-phase waterblock path ran. `'supercritical'`
   * (E7ζ) ⇒ the sCO2 Jackson path ran. Absent ⇒ two-phase (byte-identical).
   * Post-assigned (the presence rule).
   */
  phase?: 'singlePhase' | 'supercritical';
  /**
   * E7β mixed exit TEMPERATURE, K (D-E7-10) — the meaningful single-phase / supercritical
   * output (the enthalpy-conserving mix `T(mixedExitEnthalpy)` of the per-channel exits).
   * Present IFF `phase` is `'singlePhase'` or `'supercritical'`; post-assigned.
   */
  mixedExitTemperature?: number;
}

// ---------------------------------------------------------------------------
// Load-map presets
// ---------------------------------------------------------------------------

export interface LoadPreset {
  id: string;
  name: string;
  description: string;
  /** Footprint the sources are laid out for, m. */
  footprintW: number;
  footprintD: number;
  /** Sources with power expressed as FRACTION of total (sums to 1). */
  build: (totalPower: number) => HeatSourceRect[];
  /**
   * E8/β (D-E8-6): the preset total-power the UI seeds into the preset-power field when this
   * preset is selected. Absent ⇒ the field keeps its current value (the pre-E8 behavior). The
   * meshed Threadripper preset carries 1400 W (≈ 148.75 W/CCD — the user operating point of
   * record; its description discloses that and the 280 W spec-TDP baseline).
   */
  defaultPower?: number;
  /**
   * E8/β (D-E8-6): optional meshed-IHS slab this preset seeds alongside its sources. Footprint is
   * in the SAME preset-LOCAL coordinate convention as `build`'s rects (meters, relative to the
   * preset footprint's min corner); the apply path centers it onto the plate with the identical
   * offset it applies to the sources (centerPresetSources), so every on-slab source stays fully
   * inside it. Present ⇒ the preset's sources carry `tim1R`/`tim2R` split TIMs instead of a lumped
   * `contactResistance` (the meshed representation, D-E8-3). Absent ⇒ the preset is lumped and the
   * apply path CLEARS any prior slab (the α-remediated unconditional-seed discipline).
   */
  ihsBlock?: IhsBlockSpec;
}

