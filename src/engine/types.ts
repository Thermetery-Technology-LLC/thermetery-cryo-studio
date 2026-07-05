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
}

/** One entry of the refrigerant-charge inventory. */
export interface ChargeItem {
  segment: 'suctionLine' | 'dischargeLine' | 'liquidLine' | 'twoPhaseLine' | 'condenser' | 'evaporator';
  volume: number; // m³
  meanDensity: number; // kg/m³
  mass: number; // kg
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
   * Compressor-flange pressures (P1 = Pe − ΔPsuc, P2 = Pc + ΔPdis), Pa.
   * Present iff the spec had active lines (same condition as lineDrops);
   * absent means the flange pressures equal Pe/Pc exactly (v1 fast path).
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

/** Rectangle heat source on the plate's bottom face (z = min), meters, plate-local coords. */
export interface HeatSourceRect {
  x: number; // min-corner x, m (from mesh bounding-box min)
  y: number; // min-corner y, m
  w: number; // width (x extent), m
  d: number; // depth (y extent), m
  power: number; // W, spread uniformly over the rectangle
  label?: string;
}

export interface LoadMap {
  sources: HeatSourceRect[];
}

export interface PlateMaterial {
  name: string;
  k: number; // thermal conductivity, W/(m·K)
}

export type WettedMode = 'internalChannels' | 'allExceptBase';

export interface PlateSimInput {
  mesh: TriangleMesh;
  /** Voxel edge length, m (uniform). */
  voxelSize: number;
  material: PlateMaterial;
  /** Coolant-side convection coefficient, W/(m²·K). */
  hCoolant: number;
  /** Coolant temperature (evaporating refrigerant Tsat, or manual), K. */
  Tcoolant: number;
  wettedMode: WettedMode;
  load: LoadMap;
  /** Optional convection on non-wetted, non-loaded exterior faces. Omit → adiabatic. */
  hAmbient?: number; // W/(m²·K)
  Tambient?: number; // K
  /** Solver caps. */
  maxIterations?: number; // default 5000
  tolerance?: number; // relative residual, default 1e-6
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
}
