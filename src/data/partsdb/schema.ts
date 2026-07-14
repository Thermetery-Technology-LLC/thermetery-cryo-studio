/**
 * Parts-DB schema — SCHEMA AND VALIDATORS ONLY.
 *
 * NO REAL MANUFACTURER DATA is shipped in this repo. See
 * `docs/legal/parts-data-legality.md` and `docs/parts-db/schema.md` for the
 * provenance discipline and legality guardrails. Any records that eventually
 * populate a database must be hand-compiled facts with per-record provenance;
 * this module only defines the shape those records take and validates them.
 *
 * STRICT SI UNITS THROUGHOUT — same convention as the engine (`src/engine/types.ts`):
 * m, m², m³, kg/s, W, W/K, K, rev/s, dimensionless efficiencies (0..1].
 * Display conversion happens only in the UI (`src/ui/units.ts`).
 *
 * Category-discriminated `params` mirror the *shape* of the engine parameter
 * types so a validated PartRecord can seed a builder node without translation.
 * Engine types are imported TYPE-ONLY (this file has no runtime dependency on
 * the engine).
 */

import type {
  CompressorParams,
  CondenserParams,
  EvaporatorSpec,
} from '../../engine/types';

// ---------------------------------------------------------------------------
// Provenance — the legal spine of every record
// ---------------------------------------------------------------------------

/**
 * How confident we are in a given record's values:
 * - `'datasheet'` — transcribed directly from a freely published datasheet
 *   (a hand-compiled fact under Feist; the strongest provenance).
 * - `'derived'`   — computed/fitted from published data (e.g. UA back-solved
 *   from a rated capacity + LMTD, or coefficients re-fit from tabulated points).
 * - `'estimated'` — an engineering estimate where no published value exists.
 */
export type ProvenanceConfidence = 'datasheet' | 'derived' | 'estimated';

/**
 * Per-record provenance. MANDATORY on every PartRecord: the legality posture
 * (see docs/legal/parts-data-legality.md §1, §7) depends on documenting where
 * each hand-compiled fact came from. Text marks only — never a logo, never a
 * bundled datasheet PDF.
 */
export interface Provenance {
  /** URL of the freely published source the fact was transcribed from. */
  sourceUrl: string;
  /** Human-readable title of the datasheet/page (text only, no reproduced graphics). */
  datasheetTitle: string;
  /** ISO-8601 date the source was accessed, e.g. '2026-07-04'. */
  retrievedAt: string;
  /**
   * License / usage basis for the fact, free text — e.g.
   * 'freely published datasheet; facts hand-compiled per Feist', or the name
   * of a negotiated data license. Never leave blank.
   */
  license: string;
  confidence: ProvenanceConfidence;
}

// ---------------------------------------------------------------------------
// Category-discriminated parameters (mirror engine parameter shapes)
// ---------------------------------------------------------------------------

export type PartCategory =
  | 'compressor'
  | 'condenser'
  | 'evaporator'
  | 'captube'
  | 'coldplate';

/**
 * Compressor params mirror `CompressorParams` from the engine and add the
 * refrigerant-side internal volume (m³) used by the v2 charge inventory.
 */
export interface CompressorPartParams extends CompressorParams {
  /** Refrigerant-side swept/shell internal volume, m³ (charge inventory). */
  internalVolume?: number;
}

/**
 * Condenser params mirror the UA-based `CondenserParams`. `mediumInletT`,
 * `mediumFlowCapacity` and `subcooling` are operating-point choices, not part
 * facts, so they are optional here — a datasheet fixes UA, the user picks the
 * rest at build time.
 */
export interface CondenserPartParams {
  /** Overall conductance, W/K. */
  UA: CondenserParams['UA'];
  /** Cooling-medium inlet temperature, K (operating point; optional in the DB). */
  mediumInletT?: CondenserParams['mediumInletT'];
  /** Medium capacity rate m_dot·cp, W/K, or Infinity for a fixed-T reservoir. */
  mediumFlowCapacity?: CondenserParams['mediumFlowCapacity'];
  /** Rated outlet subcooling below bubble point, K (>= 0). */
  subcooling?: CondenserParams['subcooling'];
  /** Refrigerant-side internal volume, m³ (charge inventory). */
  internalVolume?: number;
}

/**
 * Evaporator params — UA-based, mirroring the `'thermal'` branch of the engine
 * `EvaporatorSpec`. The DB stores the geometry/heat-exchanger fact (UA); the
 * `imposedLoad` branch is an operating scenario, not a part fact, so it is not
 * represented here.
 */
export interface EvaporatorPartParams {
  /** Overall conductance, W/K. */
  UA: Extract<EvaporatorSpec, { mode: 'thermal' }>['UA'];
  /** Cooling-medium inlet temperature, K (operating point; optional in the DB). */
  mediumInletT?: Extract<EvaporatorSpec, { mode: 'thermal' }>['mediumInletT'];
  /** Medium capacity rate, W/K, or Infinity for a fixed-T source. */
  mediumFlowCapacity?: Extract<EvaporatorSpec, { mode: 'thermal' }>['mediumFlowCapacity'];
  /** Refrigerant-side internal volume, m³ (charge inventory). */
  internalVolume?: number;
}

/**
 * Capillary-tube geometry, mirroring the `'captube'` branch of the engine
 * `ExpansionSpec` (`diameter`, `length`). Internal volume is derivable from the
 * geometry but kept optional/explicit for consistency and rounding control.
 */
export interface CapTubePartParams {
  /** Inner diameter, m. */
  diameter: number;
  /** Length, m. */
  length: number;
  /** Refrigerant-side internal volume, m³ (charge inventory). */
  internalVolume?: number;
}

/**
 * Cold-plate part. The engine cold plate is mesh-driven (`PlateSimInput`), so a
 * DB entry captures the coolant-side facts that matter for the cycle/charge:
 * the wetted internal volume and, optionally, a nominal convection coefficient.
 */
export interface ColdPlatePartParams {
  /** Refrigerant/coolant-side internal (wetted) volume, m³. Required here. */
  internalVolume: number;
  /** Nominal coolant-side convection coefficient, W/(m²·K) (optional). */
  hCoolant?: number;
}

/** Discriminated map from category to its params shape. */
export interface PartParamsByCategory {
  compressor: CompressorPartParams;
  condenser: CondenserPartParams;
  evaporator: EvaporatorPartParams;
  captube: CapTubePartParams;
  coldplate: ColdPlatePartParams;
}

/**
 * One parts-DB record. Discriminated on `category`: `params` is exactly the
 * params shape for that category. `manufacturer`/`model` are optional text
 * marks (nominative use only — see legality memo §3); when present they must be
 * plain strings, never logos.
 */
export type PartRecord = {
  [K in PartCategory]: {
    /** Stable unique id within the DB (our own key, not a manufacturer's). */
    id: string;
    category: K;
    /** Text-only brand mark, optional (nominative use). */
    manufacturer?: string;
    /** Text-only model designation, optional. */
    model?: string;
    params: PartParamsByCategory[K];
    provenance: Provenance;
  };
}[PartCategory];

// ---------------------------------------------------------------------------
// Validation
// ---------------------------------------------------------------------------

/** One validation failure, addressing a dotted path into the record. */
export interface ValidationError {
  /** Dotted path, e.g. 'params.UA', 'provenance.sourceUrl'. */
  path: string;
  /** Machine-readable reason. */
  code:
    | 'MISSING'
    | 'WRONG_TYPE'
    | 'NOT_FINITE'
    | 'OUT_OF_RANGE'
    | 'UNKNOWN_CATEGORY'
    | 'WRONG_CATEGORY_PARAMS'
    | 'EMPTY_STRING';
  message: string;
}

export interface ValidationResult {
  ok: boolean;
  errors: ValidationError[];
}

const CATEGORIES: readonly PartCategory[] = [
  'compressor',
  'condenser',
  'evaporator',
  'captube',
  'coldplate',
];

const CONFIDENCES: readonly ProvenanceConfidence[] = ['datasheet', 'derived', 'estimated'];

function isObject(v: unknown): v is Record<string, unknown> {
  return typeof v === 'object' && v !== null && !Array.isArray(v);
}

/** A real, finite JS number (rejects NaN and ±Infinity). */
function isFiniteNumber(v: unknown): v is number {
  return typeof v === 'number' && Number.isFinite(v);
}

/**
 * A number that may legitimately be `Infinity` (medium capacity for a
 * fixed-T reservoir) but never NaN.
 */
function isNonNaNNumber(v: unknown): v is number {
  return typeof v === 'number' && !Number.isNaN(v);
}

/** Require a non-empty string at `path`; push MISSING/WRONG_TYPE/EMPTY_STRING. */
function requireString(
  obj: Record<string, unknown>,
  key: string,
  path: string,
  errors: ValidationError[],
): void {
  const v = obj[key];
  if (v === undefined || v === null) {
    errors.push({ path, code: 'MISSING', message: `${path} is required` });
    return;
  }
  if (typeof v !== 'string') {
    errors.push({ path, code: 'WRONG_TYPE', message: `${path} must be a string` });
    return;
  }
  if (v.trim() === '') {
    errors.push({ path, code: 'EMPTY_STRING', message: `${path} must not be empty` });
  }
}

/**
 * Require a finite (or, if `allowInfinity`, non-NaN), optionally positive
 * number at `path`. Missing optional fields are skipped by the caller — this is
 * only called for values that must be present.
 */
function requireNumber(
  value: unknown,
  path: string,
  errors: ValidationError[],
  opts: { positive?: boolean; nonNegative?: boolean; allowInfinity?: boolean; atMost?: number } = {},
): void {
  if (value === undefined || value === null) {
    errors.push({ path, code: 'MISSING', message: `${path} is required` });
    return;
  }
  const finiteOk = opts.allowInfinity ? isNonNaNNumber(value) : isFiniteNumber(value);
  if (!finiteOk) {
    if (typeof value !== 'number') {
      errors.push({ path, code: 'WRONG_TYPE', message: `${path} must be a number` });
    } else {
      errors.push({ path, code: 'NOT_FINITE', message: `${path} must be a finite number (not NaN/Infinity)` });
    }
    return;
  }
  if (opts.positive && (value as number) <= 0) {
    errors.push({ path, code: 'OUT_OF_RANGE', message: `${path} must be > 0` });
  }
  if (opts.nonNegative && (value as number) < 0) {
    errors.push({ path, code: 'OUT_OF_RANGE', message: `${path} must be >= 0` });
  }
  if (opts.atMost !== undefined && (value as number) > opts.atMost) {
    errors.push({ path, code: 'OUT_OF_RANGE', message: `${path} must be <= ${opts.atMost}` });
  }
}

/** Validate an optional number if present (skip if undefined). */
function optionalNumber(
  obj: Record<string, unknown>,
  key: string,
  path: string,
  errors: ValidationError[],
  opts: { positive?: boolean; nonNegative?: boolean; allowInfinity?: boolean; atMost?: number } = {},
): void {
  if (obj[key] === undefined) return;
  requireNumber(obj[key], path, errors, opts);
}

function validateProvenance(v: unknown, errors: ValidationError[]): void {
  if (v === undefined || v === null) {
    errors.push({ path: 'provenance', code: 'MISSING', message: 'provenance is required' });
    return;
  }
  if (!isObject(v)) {
    errors.push({ path: 'provenance', code: 'WRONG_TYPE', message: 'provenance must be an object' });
    return;
  }
  requireString(v, 'sourceUrl', 'provenance.sourceUrl', errors);
  requireString(v, 'datasheetTitle', 'provenance.datasheetTitle', errors);
  requireString(v, 'retrievedAt', 'provenance.retrievedAt', errors);
  requireString(v, 'license', 'provenance.license', errors);

  const conf = v['confidence'];
  if (conf === undefined || conf === null) {
    errors.push({ path: 'provenance.confidence', code: 'MISSING', message: 'provenance.confidence is required' });
  } else if (!CONFIDENCES.includes(conf as ProvenanceConfidence)) {
    errors.push({
      path: 'provenance.confidence',
      code: 'OUT_OF_RANGE',
      message: `provenance.confidence must be one of ${CONFIDENCES.join(', ')}`,
    });
  }
}

function validateParams(
  category: PartCategory,
  params: unknown,
  errors: ValidationError[],
): void {
  if (params === undefined || params === null) {
    errors.push({ path: 'params', code: 'MISSING', message: 'params is required' });
    return;
  }
  if (!isObject(params)) {
    errors.push({ path: 'params', code: 'WRONG_TYPE', message: 'params must be an object' });
    return;
  }
  const p = params;

  switch (category) {
    case 'compressor':
      requireNumber(p['displacement'], 'params.displacement', errors, { positive: true });
      requireNumber(p['speed'], 'params.speed', errors, { positive: true });
      requireNumber(p['etaVolumetric'], 'params.etaVolumetric', errors, { positive: true, atMost: 1 });
      requireNumber(p['etaIsentropic'], 'params.etaIsentropic', errors, { positive: true, atMost: 1 });
      requireNumber(p['heatLossFraction'], 'params.heatLossFraction', errors, { nonNegative: true });
      optionalNumber(p, 'etaVolSlope', 'params.etaVolSlope', errors);
      optionalNumber(p, 'internalVolume', 'params.internalVolume', errors, { positive: true });
      break;
    case 'condenser':
      requireNumber(p['UA'], 'params.UA', errors, { positive: true });
      optionalNumber(p, 'mediumInletT', 'params.mediumInletT', errors, { positive: true });
      optionalNumber(p, 'mediumFlowCapacity', 'params.mediumFlowCapacity', errors, {
        positive: true,
        allowInfinity: true,
      });
      optionalNumber(p, 'subcooling', 'params.subcooling', errors, { nonNegative: true });
      optionalNumber(p, 'internalVolume', 'params.internalVolume', errors, { positive: true });
      break;
    case 'evaporator':
      requireNumber(p['UA'], 'params.UA', errors, { positive: true });
      optionalNumber(p, 'mediumInletT', 'params.mediumInletT', errors, { positive: true });
      optionalNumber(p, 'mediumFlowCapacity', 'params.mediumFlowCapacity', errors, {
        positive: true,
        allowInfinity: true,
      });
      optionalNumber(p, 'internalVolume', 'params.internalVolume', errors, { positive: true });
      break;
    case 'captube':
      requireNumber(p['diameter'], 'params.diameter', errors, { positive: true });
      requireNumber(p['length'], 'params.length', errors, { positive: true });
      optionalNumber(p, 'internalVolume', 'params.internalVolume', errors, { positive: true });
      break;
    case 'coldplate':
      requireNumber(p['internalVolume'], 'params.internalVolume', errors, { positive: true });
      optionalNumber(p, 'hCoolant', 'params.hCoolant', errors, { positive: true });
      break;
    default: {
      // Exhaustiveness guard; unreachable for a valid PartCategory.
      const _never: never = category;
      void _never;
    }
  }
}

/**
 * Validate an unknown value as a PartRecord. Returns a typed list of errors;
 * `ok` is true iff `errors` is empty. Hand-rolled (no zod / no external deps).
 */
export function validatePartRecord(record: unknown): ValidationResult {
  const errors: ValidationError[] = [];

  if (!isObject(record)) {
    return {
      ok: false,
      errors: [{ path: '', code: 'WRONG_TYPE', message: 'record must be an object' }],
    };
  }

  requireString(record, 'id', 'id', errors);

  // manufacturer / model are optional; if present they must be strings.
  if (record['manufacturer'] !== undefined && typeof record['manufacturer'] !== 'string') {
    errors.push({ path: 'manufacturer', code: 'WRONG_TYPE', message: 'manufacturer must be a string' });
  }
  if (record['model'] !== undefined && typeof record['model'] !== 'string') {
    errors.push({ path: 'model', code: 'WRONG_TYPE', message: 'model must be a string' });
  }

  const category = record['category'];
  let validCategory: PartCategory | null = null;
  if (category === undefined || category === null) {
    errors.push({ path: 'category', code: 'MISSING', message: 'category is required' });
  } else if (typeof category !== 'string' || !CATEGORIES.includes(category as PartCategory)) {
    errors.push({
      path: 'category',
      code: 'UNKNOWN_CATEGORY',
      message: `category must be one of ${CATEGORIES.join(', ')}`,
    });
  } else {
    validCategory = category as PartCategory;
  }

  // Params are only meaningful once the category is known; a wrong/unknown
  // category surfaces as UNKNOWN_CATEGORY above, and mismatched params surface
  // here because we validate against the declared category's schema.
  if (validCategory) {
    validateParams(validCategory, record['params'], errors);
  } else if (record['params'] === undefined || record['params'] === null) {
    errors.push({ path: 'params', code: 'MISSING', message: 'params is required' });
  }

  validateProvenance(record['provenance'], errors);

  return { ok: errors.length === 0, errors };
}

/** Convenience type guard built on `validatePartRecord`. */
export function isPartRecord(record: unknown): record is PartRecord {
  return validatePartRecord(record).ok;
}
