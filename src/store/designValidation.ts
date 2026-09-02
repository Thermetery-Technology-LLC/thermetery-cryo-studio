/** Pure design-file validation helpers. No Zustand, worker, UI, or geometry dependencies. */
import {
  FLOODED_JET_COUNT_MAX,
  type IhsBlockSpec,
  type LoadMap,
  type PlateMaterial,
  type WettedMode,
} from '../engine/types';
import {
  JET_CIRCULATION_RATIO_MAX,
  JET_CIRCULATION_RATIO_MIN,
  type PlateJetUI,
} from './plateInput';

export const MIN_DESIGN_VERSION = 1;
export const CURRENT_DESIGN_VERSION = 5;

export interface PersistedPlatePatch {
  material: PlateMaterial;
  hCoolant: number;
  TcoolantMode: 'fromCycle' | 'manual';
  TcoolantManual: number;
  wettedMode: WettedMode;
  floodLevel: number;
  floodVaporH: number;
  voxelSize: number;
  load: LoadMap;
  /** E8/α (D-E8-8): meshed-IHS slab — a modeled plate-section field (NOT raw-adoption). */
  ihsBlock: IhsBlockSpec;
  /** D-V4-2: grid-cell cap override — a modeled optional (absent ⇒ engine default 2.5M). */
  maxTotalCells: number;
  /** D-V4-7: solid-cell cap override — a modeled optional (absent ⇒ engine default 600k). */
  maxSolidCells: number;
  /** E12β (D-E12-3): the `plate.jet` array — a modeled optional (absent ⇒ no jet, byte-identical). */
  jet: PlateJetUI;
}

/** Match native DesignFile: missing/non-numeric is legacy v1; numeric tokens truncate. */
export function readDesignVersion(value: unknown): number {
  return typeof value === 'number' ? Math.trunc(value) : MIN_DESIGN_VERSION;
}

const finiteNumber = (value: unknown): value is number =>
  typeof value === 'number' && Number.isFinite(value);

/**
 * Validate the persisted load map without stripping fields the current engine does not know yet.
 * New HeatSourceRect fields deliberately ride the raw subtree without a store migration.
 */
function sanitizeLoadMap(value: unknown): LoadMap | null {
  if (value === null || typeof value !== 'object' || Array.isArray(value)) return null;
  const rawLoad = value as Record<string, unknown>;
  // Native `LoadMap::from_json` defaults a missing sources key to an empty vector, but rejects a
  // present value of the wrong type. Preserve that distinction.
  const rawSources = 'sources' in rawLoad ? rawLoad.sources : [];
  if (!Array.isArray(rawSources)) return null;

  const sources: LoadMap['sources'] = [];
  for (const rawSource of rawSources) {
    if (rawSource === null || typeof rawSource !== 'object' || Array.isArray(rawSource)) return null;
    const source = rawSource as Record<string, unknown>;
    // Native HeatSourceRect adapters default missing required scalars to zero; a present malformed
    // scalar throws and causes the whole load-map field to be ignored.
    const scalar = (key: 'x' | 'y' | 'w' | 'd' | 'power'): number | null =>
      !(key in source) ? 0 : finiteNumber(source[key]) ? source[key] : null;
    const x = scalar('x');
    const y = scalar('y');
    const w = scalar('w');
    const d = scalar('d');
    const power = scalar('power');
    if (x === null || y === null || w === null || d === null || power === null) return null;
    if (source.label != null && typeof source.label !== 'string') return null;
    if (source.contactResistance != null && !finiteNumber(source.contactResistance)) return null;
    // E8/α (D-E8-8): tim1R/tim2R ride the raw `load` subtree but get finite-number validation
    // mirroring contactResistance so a malformed persisted split cannot reach the engine unguarded.
    if (source.tim1R != null && !finiteNumber(source.tim1R)) return null;
    if (source.tim2R != null && !finiteNumber(source.tim2R)) return null;

    const clean: Record<string, unknown> = { ...source, x, y, w, d, power };
    // JSON null is the native readOpt spelling of absent for modeled optional fields.
    if (clean.label == null) delete clean.label;
    if (clean.contactResistance == null) delete clean.contactResistance;
    if (clean.tim1R == null) delete clean.tim1R;
    if (clean.tim2R == null) delete clean.tim2R;
    sources.push(clean as unknown as LoadMap['sources'][number]);
  }

  return { ...rawLoad, sources } as unknown as LoadMap;
}

/**
 * E12β (D-E12-3): parse `plate.jet` with MINIMAL validation (the ihsBlock/transient "malformed
 * stays absent" rule). An integral jet count in [1, FLOODED_JET_COUNT_MAX], nozzleDiameter/pitch
 * > 0, standoff ≥ 0, a finite target, and EXACTLY ONE SUPPLIED drive. Envelope semantics — the
 * transfer bands, the hard drops, the cap and the floor — are NOT checked here: they are the
 * engine's, and they reach the user as its warnings.
 * Mirror of native `parseJetConfig` (app_state.cpp), predicate for predicate.
 *
 * E12γ (R7) adds two rules, in lockstep with both native readers:
 *  - the drive is a THREE-way XOR, and only a literal `true` engages `fromCycle`;
 *  - `circulationRatio` rides the from-cycle drive alone, inside the closed range
 *    [JET_CIRCULATION_RATIO_MIN, JET_CIRCULATION_RATIO_MAX]. Out of range — or present with another
 *    drive, where it would silently do nothing — is MALFORMED for the WHOLE block, not a dropped
 *    key like `chfMultiplier`. The plate engine never reads CR; the coupled resolver repeats the
 *    closed range as defense in depth for callers of the public coupled API.
 * A from-cycle block is adopted regardless of the session's pool source. The selector is what stops
 * a user AUTHORING one on a manual pool; a hand-authored design that does it anyway must still load
 * and then hard-drop VISIBLY (`fromCycleUnresolved`), not vanish at parse.
 *
 * ────────────────────────────────────────────────────────────────────────────────────────────
 * E12ε findings 5/6/7 — THE ONE RULE THIS READER FOLLOWS: **structure is the reader's, value is
 * the ENGINE's.** A key is SUPPLIED iff it is present and carries a JSON number (`null` reads as
 * absent — the E9/α density/cp house rule). A supplied number is then carried VERBATIM: zero,
 * negative, out of band, whatever the author wrote. It is `jetChfMultiplier()` that decides
 * whether a spec earns credit, and it HARD-DROPS what it cannot honour (`specInvalid`,
 * `targetRange`) with a warning the user actually reads.
 *
 * WHY PRESERVE RATHER THAN REJECT (the choice the spec made us make once, for all three readers —
 * this one, `cryo::app::parseJetConfig`, and `carryJetSpec` in design_lower.cpp). Silently
 * DROPPING an authored value does not produce "no opinion", it produces a DIFFERENT AND MORE
 * GENEROUS opinion:
 *   • F5 `chfMultiplier: 0` — the old reader dropped the key, which switches the spec from the
 *     override path to the CORRELATION path, where it can earn up to the full 3.00× cap. The
 *     author asked for zero and the app silently handed them the correlation's number. The
 *     native panel's override field has min 0.0, so this is authorable in the shipped product,
 *     saved verbatim by `jetToOjson`, and inverted on the very next load.
 *   • F6 `nozzleVelocity: 0` alongside a `volumetricFlow` — the old positivity-based XOR did not
 *     see the velocity at all, so TWO supplied drives were laundered into ONE valid flow drive.
 *     The engine's own XOR (`resolveDrive`) is on `!== undefined`, i.e. KEY PRESENCE; the reader
 *     was measuring a different predicate than the contract it claims to mirror.
 *   • F7 a zero-extent target — the old reader threw away the WHOLE array, so a footprint the UI
 *     itself lets you author and merely WARNS about ("The footprint has no extent…") could not
 *     survive save→reload. That is content loss, not validation.
 * PRESERVE costs nothing: `PlateJetUI.chfMultiplier` is `number | undefined` and the target is
 * four plain numbers, so no schema contract is strained by holding the authored value.
 *
 * WHERE THE OTHER ARM STILL APPLIES. A key that is present but carries a NON-NUMBER cannot be
 * preserved — there is no number for `number | undefined` to hold — so that residue takes the
 * spec's named alternative and rejects the WHOLE block rather than silently omitting the
 * author's intent. Same rule, same three readers.
 *
 * WHAT DELIBERATELY DID NOT MOVE. `jets`, `nozzleDiameter`, `pitch` and `standoff` keep their
 * value checks. Their failure mode is the opposite one: the whole block drops, which withdraws
 * credit rather than inventing it, and the panel cannot author any of those states (the fields
 * clamp at 1 / 0.001 mm / 0.001 mm / 0 mm). Finiteness stays a reader-side floor everywhere:
 * JSON.parse can overflow a numeric token such as 1e400 to Infinity, so non-finite values are
 * corruption, not an authoring choice.
 * The E12γ THREE-way XOR keeps its shape under the E12ε rule: `nozzleVelocity` and
 * `volumetricFlow` are counted by SUPPLIED-ness (key presence + numeric), `fromCycle` by the
 * literal `true` that engages it, and the count must still be exactly 1. `circulationRatio` also
 * keeps its E12γ whole-block rejection: it is not a value the engine can hard-drop in isolation
 * (the plate engine never reads it), so preserving it out of band would create a value with no
 * authority to judge it — the exact opposite of the F5/F6/F7 situation.
 */
function sanitizeJetConfig(value: unknown): PlateJetUI | null {
  if (value === null || typeof value !== 'object' || Array.isArray(value)) return null;
  const j = value as Record<string, unknown>;
  const finitePos = (v: unknown): v is number => finiteNumber(v) && v > 0;
  /** SUPPLIED = present and finite numeric. `undefined`/`null` read as absent. */
  const supplied = (v: unknown): v is number => v !== undefined && v !== null && finiteNumber(v);
  /** Present but not a finite number — unpreservable, so it rejects the whole block. */
  const wrongType = (v: unknown): boolean => v !== undefined && v !== null && !finiteNumber(v);
  if (
    !finiteNumber(j.jets) ||
    !Number.isSafeInteger(j.jets) ||
    j.jets < 1 ||
    j.jets > FLOODED_JET_COUNT_MAX
  ) {
    return null;
  }
  if (!finitePos(j.nozzleDiameter)) return null;
  if (!finitePos(j.pitch)) return null;
  if (!finiteNumber(j.standoff) || j.standoff < 0) return null;
  if (j.target === null || typeof j.target !== 'object' || Array.isArray(j.target)) return null;
  const t = j.target as Record<string, unknown>;
  if (!finiteNumber(t.x) || !finiteNumber(t.y) || !finiteNumber(t.w) || !finiteNumber(t.d)) {
    return null;
  }
  // E12ε F7: NO sign test on w/d. A zero (or negative) extent is a state the panel authors and
  // warns about; the engine hard-drops it as `targetRange`, which is the verdict the user sees.
  // E12ε F6: the drive XOR is on KEY PRESENCE, matching resolveDrive's `!== undefined`.
  if (wrongType(j.nozzleVelocity) || wrongType(j.volumetricFlow)) return null;
  const hasVel = supplied(j.nozzleVelocity);
  const hasFlow = supplied(j.volumetricFlow);
  const hasCycle = j.fromCycle === true;
  // E12γ's THREE-way XOR, now counted with E12ε's SUPPLIED predicate on the two numeric drives.
  if (Number(hasVel) + Number(hasFlow) + Number(hasCycle) !== 1) return null; // the drive XOR
  let circulationRatio: number | undefined;
  if ('circulationRatio' in j) {
    if (!hasCycle || !finiteNumber(j.circulationRatio)) return null;
    if (
      j.circulationRatio < JET_CIRCULATION_RATIO_MIN ||
      j.circulationRatio > JET_CIRCULATION_RATIO_MAX
    ) {
      return null;
    }
    circulationRatio = j.circulationRatio;
  }

  const jet: PlateJetUI = {
    jets: j.jets,
    nozzleDiameter: j.nozzleDiameter,
    pitch: j.pitch,
    standoff: j.standoff,
    target: { x: t.x, y: t.y, w: t.w, d: t.d },
    drive: hasVel ? 'nozzleVelocity' : hasFlow ? 'volumetricFlow' : 'fromCycle',
    // The unselected drives keep their UI defaults so a toggle in the panel has a value to show;
    // only the SELECTED one is authored, lowered and re-serialized.
    nozzleVelocity: hasVel ? (j.nozzleVelocity as number) : 1.0,
    volumetricFlow: hasFlow ? (j.volumetricFlow as number) : 1e-5,
  };
  // Present-IFF-authored: absent is the absent key, and the resolver's own 1.0 floor then applies.
  if (circulationRatio !== undefined) jet.circulationRatio = circulationRatio;
  // E12ε F5: the escape hatch rides present-IFF-authored and is carried VERBATIM — the engine
  // owns the cap, the floor AND the refusal, and says so in its own warning.
  if (wrongType(j.chfMultiplier)) return null;
  if (supplied(j.chfMultiplier)) jet.chfMultiplier = j.chfMultiplier;
  return jet;
}

/**
 * Adopt only well-typed persisted plate fields. Invalid fields stay absent from the patch, except
 * floodVaporH: absent/invalid canonically means zero (adiabatic), matching native value_or(0).
 */
export function sanitizePersistedPlate(
  plate: Record<string, unknown>,
): Partial<PersistedPlatePatch> {
  const patch: Partial<PersistedPlatePatch> = {};

  const material = plate.material;
  if (material !== null && typeof material === 'object' && !Array.isArray(material)) {
    const candidate = material as Record<string, unknown>;
    // Native PlateMaterial adapters default missing fields, but reject present wrong types.
    const name = !('name' in candidate)
      ? ''
      : typeof candidate.name === 'string'
        ? candidate.name
        : null;
    const k = !('k' in candidate) ? 0 : finiteNumber(candidate.k) ? candidate.k : null;
    // E9/α (D-E9-6): optional density/cp. Absent OR null ⇒ absent (JSON null is the native
    // readOpt spelling of absent); present finite adopts; present malformed rejects the whole
    // material patch (the native from_json throws on a wrong-typed optional, dropping the
    // material field — mirror that). Previously these keys were silently rebuilt away.
    const optScalar = (key: 'density' | 'cp'): number | undefined | null =>
      !(key in candidate) || candidate[key] == null
        ? undefined
        : finiteNumber(candidate[key])
          ? (candidate[key] as number)
          : null;
    const density = optScalar('density');
    const cp = optScalar('cp');
    if (name !== null && k !== null && density !== null && cp !== null) {
      patch.material = { name, k };
      // Present-IFF post-assigned — never `density: undefined` in the literal (house rule).
      if (density !== undefined) patch.material.density = density;
      if (cp !== undefined) patch.material.cp = cp;
    }
  }
  if (finiteNumber(plate.hCoolant)) patch.hCoolant = plate.hCoolant;
  if (typeof plate.TcoolantMode === 'string') {
    patch.TcoolantMode = plate.TcoolantMode === 'manual' ? 'manual' : 'fromCycle';
  }
  if (finiteNumber(plate.TcoolantManual)) patch.TcoolantManual = plate.TcoolantManual;
  if (
    plate.wettedMode === 'internalChannels' ||
    plate.wettedMode === 'allExceptBase' ||
    plate.wettedMode === 'floodedPool' ||
    plate.wettedMode === 'bath' // E7δ: bath persists as a wettedMode value (config on channels UI)
  ) {
    patch.wettedMode = plate.wettedMode;
  }
  if (finiteNumber(plate.floodLevel)) patch.floodLevel = plate.floodLevel;
  patch.floodVaporH =
    finiteNumber(plate.floodVaporH) && plate.floodVaporH >= 0 ? plate.floodVaporH : 0;
  if (finiteNumber(plate.voxelSize)) patch.voxelSize = plate.voxelSize;
  if ('load' in plate) {
    const load = sanitizeLoadMap(plate.load);
    if (load !== null) patch.load = load;
  }
  // E8/α (D-E8-8): the meshed-IHS slab is a MODELED plate-section field (does not ride raw). A
  // present, well-typed object with finite x/y/w/d/thicknessMm is adopted; anything malformed
  // stays absent from the patch (byte-identical to no slab). Mirrors native IhsBlockSpec from_json.
  const ihs = plate.ihsBlock;
  if (ihs !== null && typeof ihs === 'object' && !Array.isArray(ihs)) {
    const c = ihs as Record<string, unknown>;
    const num = (key: 'x' | 'y' | 'w' | 'd' | 'thicknessMm'): number | null =>
      !(key in c) ? 0 : finiteNumber(c[key]) ? (c[key] as number) : null;
    const x = num('x');
    const y = num('y');
    const w = num('w');
    const d = num('d');
    const thicknessMm = num('thicknessMm');
    if (x !== null && y !== null && w !== null && d !== null && thicknessMm !== null) {
      patch.ihsBlock = { x, y, w, d, thicknessMm };
    }
  }

  // D-V4-2: grid-cell cap override — sanitize at the store boundary. A finite value ≥ 1 is FLOORED
  // to an integer and adopted; NaN / non-finite / < 1 (0, negative, fractional-below-one) is
  // rejected as absent (the default 2.5M cap applies). The value is preserved as-authored even
  // above the web UI field clamp (8M) so a native-authored design still loads and runs on web (the
  // amendment: no engine divergence); the engine itself refuses only above the structural ceiling.
  if (finiteNumber(plate.maxTotalCells) && plate.maxTotalCells >= 1) {
    patch.maxTotalCells = Math.floor(plate.maxTotalCells);
  }

  // D-V4-7: solid-cell cap override — same sanitizer as maxTotalCells (finite ≥ 1 floors; anything
  // else absent ⇒ the engine default 600k). Preserved as-authored even above the web UI clamp (2M).
  if (finiteNumber(plate.maxSolidCells) && plate.maxSolidCells >= 1) {
    patch.maxSolidCells = Math.floor(plate.maxSolidCells);
  }

  // E12β (D-E12-3): the jet array is a MODELED plate-section field (it does not ride raw) — a
  // present, well-shaped block is adopted; anything malformed stays absent from the patch, which
  // is byte-identical to no jet at all.
  if ('jet' in plate) {
    const jet = sanitizeJetConfig(plate.jet);
    if (jet !== null) patch.jet = jet;
  }

  return patch;
}
