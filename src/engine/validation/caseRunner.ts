import { assertWebPlateDiscretization } from '../plate/discretization';
/**
 * Golden-case materialization + solve (M10.1 validation ledger, design §1.1–§1.3).
 *
 * The single shared path both the Node generator (`scripts/generate-goldens.mjs`)
 * and the vitest byte-gate (`goldens.test.ts`) run, so a case solved on either
 * side canonicalizes to byte-identical text. It:
 *   - parses a hand-authored case JSON (design §1.2 schema),
 *   - materializes the input (sample-plate generator reference, embedded
 *     synthetic SatTable, or a `satTableBuild` policy resolved through the
 *     injected PropsAPI — the same worker-side RANGE policy from channelsPrep),
 *   - solves (`solveSystem` for cycle, `runPlateSim` for plate),
 *   - builds the expected-file payload (schema, engine block, nodeMajor, sorted
 *     warning codes, canonicalized result).
 *
 * CoolProp access is injected as a PropsAPI so this module stays environment-
 * agnostic; the caller owns loading it (real WASM in Node, adapter in tests).
 *
 * Determinism rulebook: no Date.now / Math.random (grep-guard covered).
 */
import { solveSystem } from '../cycle';
import { CYCLE_ENGINE_VERSION } from '../cycle/constants';
import { E1_ENGINE_VERSION } from '../plate/channels/couple';
import { E7_BATH_ENGINE_VERSION } from '../plate/bath/version';
import { E7_SP_ENGINE_VERSION } from '../plate/channels/singlePhase/version';
import { E7_SC_ENGINE_VERSION } from '../plate/channels/supercritical/version';
import { E8_IHS_ENGINE_VERSION } from '../plate/ihs/version';
import { COUPLED_ENGINE_VERSION } from '../coupled/version';
import { buildLiquidPropTable } from '../plate/channels/singlePhase/liquidTable';
import { E7_TEC_ENGINE_VERSION } from '../plate/tec/version';
import { bathFluidUsesTable } from '../plate/bath/fluids';
import { buildSupercriticalPropTable } from '../plate/channels/supercritical/propTable';
import { buildSatTable } from '../plate/channels/satTable';
import { generateBathPot, generateSamplePlate, generateSamplePlateDetached, generateThreadripperPlate } from '../plate/sample';
import { runPlateSim } from '../plate';
import { runCoupledPlateSim, type CoupledPlateArgs } from '../coupled';
import type { PropsAPI } from '../props/api';
import type {
  BathSpec,
  FloodedPoolSpec,
  LiquidPropTable,
  PlateSimInput,
  PlateSimResult,
  SatTable,
  SimWarning,
  SupercriticalPropTable,
  SystemResult,
  SystemSpec,
} from '../types';
import { canonicalize, type CanonicalValue } from './goldens';
import { normalizeWarningCodes } from './parity';

// ---------------------------------------------------------------------------
// Fixture schema (design §1.2)
// ---------------------------------------------------------------------------

export const CASE_SCHEMA = 'cryobench-golden-case-v1';
export const EXPECTED_SCHEMA = 'cryobench-golden-expected-v1';

/** The single truth backend this phase (design §1.1). */
export const TRUTH_BACKEND = 'wasm-cpu';

export type CaseKind = 'plate' | 'cycle' | 'coupled';

/** Engine-version block recorded at authoring time and re-checked on regen. */
export interface EngineBlock {
  cycle: string;
  e1: string;
}

/** Cross-backend tolerance gates (consumed by the native ctest, not the TS byte-gate). */
export interface ToleranceGates {
  plate?: Record<string, number | boolean>;
  cycle?: Record<string, number | boolean>;
}

/** All SatTable columns as plain number arrays (the embedded synthetic case). */
export type SatTableJson = {
  fluid: string;
  Pcrit: number;
  Tcrit: number;
  molarMass: number;
  P: number[];
  Tbubble: number[];
  Tdew: number[];
  hF: number[];
  hG: number[];
  rhoF: number[];
  rhoG: number[];
  muF: number[];
  muG: number[];
  kF: number[];
  kG: number[];
  cpF: number[];
  cpG: number[];
  sigma: number[];
};

/** The worker RANGE policy written out so native reproduces the build inputs. */
export interface SatTableBuild {
  fluid: string;
  /** Low pressure bound, Pa (RANGE_LO_FACTOR · inletPressure, pre-clamp). */
  pLo: number;
  /** High pressure bound, Pa (RANGE_HI_FACTOR · inletPressure, pre-clamp). */
  pHi: number;
}

/**
 * E7β single-phase LiquidPropTable build inputs, written out explicitly (the SatTableBuild
 * precedent) so native reproduces the same CoolProp Water samples. `tLo`/`tHi` are the
 * temperature band (buildLiquidPropTable clamps `tHi` below `Tsat(pressure)`); `pressure` is the
 * operating pressure. The single-phase case authors `inletEnthalpy: 0` + `inletTemperature`, and
 * materializePlate resolves `inletEnthalpy = table.h[0]` (the worker prep behavior).
 */
export interface LiquidTableBuild {
  fluid: string;
  tLo: number;
  tHi: number;
  pressure: number;
}

/**
 * E7ζ supercritical SupercriticalPropTable build inputs, written out explicitly (the LiquidTableBuild
 * precedent). `tLo`/`tHi` are the band; `pressure` is the operating pressure (> Pcrit). The
 * accuracy-based refinement + ≥90% cp-capture assertion run inside `buildSupercriticalPropTable`;
 * the case authors `inletEnthalpy: 0` + `inletTemperature`, and materializePlate resolves
 * `inletEnthalpy = table.h[0]` (the worker prep behavior).
 */
export interface SupercriticalTableBuild {
  fluid: string;
  tLo: number;
  tHi: number;
  pressure: number;
  /** Node-set parity pin (review physics#3 / parity F2): the DETERMINISTIC refined node count both
   * engines' `buildSupercriticalPropTable` must produce over this band. A WASM-vs-native CoolProp
   * divergence that flipped a node near CP_REFINE_TOL would change this count on one engine only —
   * asserted in the native golden test + a web propTable test so it fails loudly, not silently in a
   * tolerance-absorbed result. Documentation-only for the materialize path (not read here). */
  expectedNodes?: number;
}

/** Plate input with mesh replaced by a generator reference (triangle soup never embedded). */
export interface PlateCaseInput {
  /** E16: retain authored method requests; unsupported modes must refuse before property work. */
  discretization?: unknown;
  /**
   * `samplePlate` — the 5-bore reference plate. `samplePlateDetached` — the same
   * plate plus a fully detached solid island (no wetted face), the topology that
   * exercises the ISOLATED_SOLID / POWER_DROPPED reconciliation on every branch.
   * `bathPot` — the E7α open-top copper pot (interior cavity + die on the exterior
   * base) the bath-family goldens are built on (D-E7-18).
   */
  generator: 'samplePlate' | 'samplePlateDetached' | 'bathPot' | 'threadripperPlate';
  voxelSize: number;
  material: PlateSimInput['material'];
  hCoolant: number;
  Tcoolant: number;
  wettedMode: PlateSimInput['wettedMode'];
  load: PlateSimInput['load'];
  hAmbient?: number;
  Tambient?: number;
  maxIterations?: number;
  tolerance?: number;
  /** Absent ⇒ E0 conduction path (no per-channel march, no SatTable). */
  channels?: PlateSimInput['channels'];
  /** floodedPool only (design v5): liquid level as a fraction of the solid z-extent. */
  floodLevel?: number;
  /** floodedPool only (design v5 amendment, E4/P2): vapor-side Robin h above the level. */
  floodVaporH?: number;
  /** floodedPool only (E4/P2): pool fluid + pressure the Cooper closure evaluates at. */
  flooded?: FloodedPoolSpec;
  /** bath only (E7α): the bath family/fluid/poured/seal (D-E7-1); runtime-only, authored here. */
  bath?: BathSpec;
  /** E5γ (D-E5-6): solve-for-power designation; runtime-only, authored here. */
  solveFor?: PlateSimInput['solveFor'];
  /** E8/α (D-E8-1): meshed-IHS slab; a design-file plate-section field, authored here for goldens. */
  ihsBlock?: PlateSimInput['ihsBlock'];
  /** Synthetic E1 case: the constant-property table embedded verbatim. */
  satTable?: SatTableJson;
  /** Real-fluid E1 case: rebuild the table from props with this explicit range. */
  satTableBuild?: SatTableBuild;
  /** E7β single-phase case: rebuild the LiquidPropTable from props with this explicit band. */
  liquidTableBuild?: LiquidTableBuild;
  /** E7ζ supercritical case: rebuild the SupercriticalPropTable from props with this explicit band. */
  scTableBuild?: SupercriticalTableBuild;
}

/**
 * v0.5 coupled solve-for-power case input (D-V5-6). `plate` is the existing PlateCaseInput shape
 * (floodedPool, carrying `solveFor` + `load`; `flooded` is only a per-candidate SEED — the coupled
 * module overrides it from the re-solved cold loop, so this case never needs a satTable/satTableBuild).
 * `cycleSpec` is the attached cycle, verbatim (the same SystemSpec shape the cycle cases author).
 * `commandedChargeKg` (optional) drives the per-candidate chargeInverse, exactly like
 * selectEffectiveFloodedSpec fromCycle.
 */
export interface CoupledCaseInput {
  plate: PlateCaseInput;
  cycleSpec: SystemSpec;
  commandedChargeKg?: number;
}

export interface GoldenCase {
  schema: typeof CASE_SCHEMA;
  caseId: string;
  kind: CaseKind;
  units: string;
  engine: EngineBlock;
  toleranceGates: ToleranceGates;
  /** cycle: a SystemSpec verbatim. plate: a PlateCaseInput. coupled: a CoupledCaseInput. */
  input: SystemSpec | PlateCaseInput | CoupledCaseInput;
}

export interface GoldenExpected {
  schema: typeof EXPECTED_SCHEMA;
  caseId: string;
  backend: string;
  engine: EngineBlock;
  nodeMajor: number;
  /**
   * OS platform (process.platform) that generated the fixture. Byte identity
   * is a PER-ENVIRONMENT promise (policy D3: libm/codegen drift across OS
   * builds of V8 is ulp-real) — the byte gate applies only when the running
   * platform matches; elsewhere the tolerance parity gates certify.
   */
  platform: string;
  warningCodes: string[];
  result: CanonicalValue;
}

/** Current engine-version block from the live consts. */
export function currentEngineBlock(): EngineBlock {
  return { cycle: CYCLE_ENGINE_VERSION, e1: E1_ENGINE_VERSION };
}

/**
 * E7 (D-E7-15) per-path solver versions that stamp `result.provenance.engineVersion` /
 * `tecEngineVersion` — the E7 engines version themselves HERE, NOT in the frozen `engine`
 * block (which stays `{cycle, e1}` so the 15 pre-E7 goldens never see a new key). E1 is
 * included because the E1 branch also stamps provenance.engineVersion. Extend as sp/tec land.
 */
export function currentProvenanceVersions(): Set<string> {
  return new Set<string>([
    E1_ENGINE_VERSION,
    E7_BATH_ENGINE_VERSION,
    E7_SP_ENGINE_VERSION,
    E7_TEC_ENGINE_VERSION,
    E7_SC_ENGINE_VERSION,
    E8_IHS_ENGINE_VERSION, // sixth entry (D-E8-4) — stamped present-IFF an ihsBlock is active
    COUPLED_ENGINE_VERSION, // D-V5-4 — stamped present-IFF the coupled module produced the result
  ]);
}

/**
 * Did a committed expected file's `result.provenance` carry a per-path engine version that is
 * no longer live? That is the E7 analogue of the frozen `engine` block bumping: a bath/sp/tec
 * numeric fix bumps E7_*_ENGINE_VERSION, so the committed fixture's stale version is how the
 * goldens:gen refuse-gate (and the vitest classifier) tells "regenerate" from "silent drift"
 * WITHOUT the version living in the global `engine` block (review contracts#2).
 *
 * `committedExpected` is the parsed expected JSON. A `null`/missing provenance ⇒ false (the
 * 15 pre-E7 goldens on paths that stamp no E7 provenance keep no key and never trip this).
 */
export function provenanceVersionBumped(
  committedExpected: unknown,
  current: Set<string> = currentProvenanceVersions(),
): boolean {
  const result = (committedExpected as { result?: { provenance?: Record<string, unknown> } })?.result;
  const prov = result?.provenance;
  if (!prov) return false;
  // ihsEngineVersion: the E8α composed-path sub-field (review engine MAJOR-1) — a composed IHS
  // fixture (bath/E1/TEC base + slab) must regen-gate on an E8_IHS_ENGINE_VERSION bump too.
  for (const key of ['engineVersion', 'tecEngineVersion', 'ihsEngineVersion', 'coupledEngineVersion']) {
    const v = prov[key];
    if (typeof v === 'string' && !current.has(v)) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// SatTable (de)materialization
// ---------------------------------------------------------------------------

function satTableFromJson(j: SatTableJson): SatTable {
  return {
    fluid: j.fluid,
    Pcrit: j.Pcrit,
    Tcrit: j.Tcrit,
    molarMass: j.molarMass,
    P: new Float64Array(j.P),
    Tbubble: new Float64Array(j.Tbubble),
    Tdew: new Float64Array(j.Tdew),
    hF: new Float64Array(j.hF),
    hG: new Float64Array(j.hG),
    rhoF: new Float64Array(j.rhoF),
    rhoG: new Float64Array(j.rhoG),
    muF: new Float64Array(j.muF),
    muG: new Float64Array(j.muG),
    kF: new Float64Array(j.kF),
    kG: new Float64Array(j.kG),
    cpF: new Float64Array(j.cpF),
    cpG: new Float64Array(j.cpG),
    sigma: new Float64Array(j.sigma),
  };
}

// ---------------------------------------------------------------------------
// Solve a case
// ---------------------------------------------------------------------------

/**
 * Materialize the plate input from a case, resolving the SatTable when the case
 * runs the E1 per-channel path. `table` is null for an E0 conduction case
 * (no `channels`), which `runPlateSim` runs without a table.
 *
 * γ-review MINOR-1 (D-E8γ-4): `prepWarnings` carries the FLOODED site's buildSatTable warnings
 * so the golden pins the app's prep→result wiring (engine.worker.ts pushes prep.warnings onto
 * result.warnings AFTER the solve — solveCase reproduces that ordering exactly). Scope: the
 * flooded site ONLY — the E1 channels prep has the same structural gap, RECORDED out of γ scope
 * (see the status doc's γ review disposition); every other site keeps dropping them.
 */
/**
 * Build the PlateSimInput core from a PlateCaseInput: the mesh from the generator reference plus the
 * present-IFF optional fields (the `channels`/`flooded`/`solveFor`/… presence rule). Shared by the
 * plate materialization path (which then resolves any SatTable/LiquidPropTable) and the coupled path
 * (which needs the raw seed input — it builds its own per-candidate tables). Triangle soup is never
 * embedded in a case file, so the mesh always comes from a named generator.
 */
function buildPlateInput(input: PlateCaseInput): PlateSimInput {
  assertWebPlateDiscretization(input.discretization);
  const mesh =
    input.generator === 'bathPot'
      ? generateBathPot()
      : input.generator === 'samplePlateDetached'
        ? generateSamplePlateDetached()
        : input.generator === 'threadripperPlate'
          ? generateThreadripperPlate()
          : generateSamplePlate();
  const plateInput: PlateSimInput = {
    mesh,
    voxelSize: input.voxelSize,
    material: input.material,
    hCoolant: input.hCoolant,
    Tcoolant: input.Tcoolant,
    wettedMode: input.wettedMode,
    load: input.load,
    ...(input.hAmbient !== undefined ? { hAmbient: input.hAmbient } : {}),
    ...(input.Tambient !== undefined ? { Tambient: input.Tambient } : {}),
    ...(input.maxIterations !== undefined ? { maxIterations: input.maxIterations } : {}),
    ...(input.tolerance !== undefined ? { tolerance: input.tolerance } : {}),
    ...(input.channels !== undefined ? { channels: input.channels } : {}),
    ...(input.floodLevel !== undefined ? { floodLevel: input.floodLevel } : {}),
    ...(input.floodVaporH !== undefined ? { floodVaporH: input.floodVaporH } : {}),
    ...(input.flooded !== undefined ? { flooded: input.flooded } : {}),
    ...(input.bath !== undefined ? { bath: input.bath } : {}),
    ...(input.solveFor !== undefined ? { solveFor: input.solveFor } : {}),
    ...(input.ihsBlock !== undefined ? { ihsBlock: input.ihsBlock } : {}),
  };
  if (input.discretization !== undefined) plateInput.discretization = input.discretization;
  return plateInput;
}

function materializePlate(
  input: PlateCaseInput,
  props: PropsAPI,
): {
  plateInput: PlateSimInput;
  table: SatTable | null;
  liquidTable: LiquidPropTable | null;
  scTable: SupercriticalPropTable | null;
  prepWarnings: SimWarning[];
} {
  const plateInput = buildPlateInput(input);

  // E7α bath case: nucleatePool consumes a CoolProp SatTable (built from satTableBuild, the same
  // worker RANGE policy prepareBathRun uses); naturalConvection (dry-ice/IPA) uses the hardcoded
  // IPA table inside runPlateSim and takes NO SatTable here.
  if (input.bath) {
    if (input.bath.family === 'nucleatePool') {
      // E7ε: an embedded-table fluid (e.g. Novec 649) carries NO CoolProp table — runPlateSim
      // supplies the embedded BathSatTable (plate/index.ts), the IPA/naturalConvection precedent.
      if (bathFluidUsesTable(input.bath.fluid)) {
        if (input.satTable || input.satTableBuild) {
          throw new Error(
            'caseRunner: an embedded-table nucleatePool bath case must not carry a SatTable (the table is internal)',
          );
        }
        return { plateInput, table: null, liquidTable: null, scTable: null, prepWarnings: [] };
      }
      if (!input.satTableBuild) {
        throw new Error('caseRunner: nucleatePool bath case needs satTableBuild (CoolProp pool table)');
      }
      const { table: built, warnings } = buildSatTable(
        props,
        input.satTableBuild.fluid,
        input.satTableBuild.pLo,
        input.satTableBuild.pHi,
      );
      if (!built) {
        throw new Error(
          `caseRunner: buildSatTable('${input.satTableBuild.fluid}') returned no table (${warnings.map((w) => w.code).join(', ')})`,
        );
      }
      return { plateInput, table: built, liquidTable: null, scTable: null, prepWarnings: [] };
    }
    // naturalConvection: no SatTable (IPA is internal).
    if (input.satTable || input.satTableBuild) {
      throw new Error('caseRunner: naturalConvection bath case must not carry a SatTable (IPA is internal)');
    }
    return { plateInput, table: null, liquidTable: null, scTable: null, prepWarnings: [] };
  }

  // E7β single-phase case: consumes a LiquidPropTable (Water, keyed on T), NOT a SatTable. Builds
  // it from liquidTableBuild (the worker RANGE policy written out) and resolves inletTemperature →
  // inletEnthalpy off the table's low knot (prepareSinglePhaseRun's behavior).
  if (input.channels?.phase === 'singlePhase') {
    if (input.satTable || input.satTableBuild) {
      throw new Error('caseRunner: single-phase case must not carry a SatTable (uses liquidTableBuild)');
    }
    if (!input.liquidTableBuild) {
      throw new Error('caseRunner: single-phase case needs liquidTableBuild (Water LiquidPropTable)');
    }
    const b = input.liquidTableBuild;
    const { table: built, warnings } = buildLiquidPropTable(props, b.fluid, b.tLo, b.tHi, b.pressure);
    if (!built) {
      throw new Error(
        `caseRunner: buildLiquidPropTable('${b.fluid}') returned no table (${warnings.map((w) => w.code).join(', ')})`,
      );
    }
    const spInput: PlateSimInput = {
      ...plateInput,
      channels: { ...input.channels, inletEnthalpy: built.h[0] },
    };
    return { plateInput: spInput, table: null, liquidTable: built, scTable: null, prepWarnings: [] };
  }

  // E7ζ supercritical case: consumes a SupercriticalPropTable (CO2, keyed on T at P > Pcrit), NOT a
  // SatTable. Builds it from scTableBuild (the worker RANGE policy written out) and resolves
  // inletTemperature → inletEnthalpy off the table's low knot (prepareSupercriticalRun's behavior).
  if (input.channels?.phase === 'supercritical') {
    if (input.satTable || input.satTableBuild) {
      throw new Error('caseRunner: supercritical case must not carry a SatTable (uses scTableBuild)');
    }
    if (!input.scTableBuild) {
      throw new Error('caseRunner: supercritical case needs scTableBuild (CO2 SupercriticalPropTable)');
    }
    const b = input.scTableBuild;
    const { table: built, warnings } = buildSupercriticalPropTable(props, b.fluid, b.tLo, b.tHi, b.pressure);
    if (!built) {
      throw new Error(
        `caseRunner: buildSupercriticalPropTable('${b.fluid}') returned no table (${warnings.map((w) => w.code).join(', ')})`,
      );
    }
    const scInput: PlateSimInput = {
      ...plateInput,
      channels: { ...input.channels, inletEnthalpy: built.h[0] },
    };
    return { plateInput: scInput, table: null, liquidTable: null, scTable: built, prepWarnings: [] };
  }

  // E0 conduction case: no channels and no flooded pool ⇒ no table.
  if (!input.channels && !input.flooded) {
    if (input.satTable || input.satTableBuild) {
      throw new Error('caseRunner: E0 plate case (no channels, no flooded) must not carry a SatTable');
    }
    return { plateInput, table: null, liquidTable: null, scTable: null, prepWarnings: [] };
  }

  let table: SatTable;
  let floodedPrepWarnings: SimWarning[] = [];
  if (input.satTable) {
    table = satTableFromJson(input.satTable);
  } else if (input.satTableBuild) {
    // D-E8γ-4: mirror the worker — the floodedPool prep opts into the 'eos' column mode (transport
    // soft), E1 channels stay 'full'. R134a etc. come out byte-identical in 'eos' (valid transport).
    const cols = input.wettedMode === 'floodedPool' ? 'eos' : 'full';
    const { table: built, warnings } = buildSatTable(
      props,
      input.satTableBuild.fluid,
      input.satTableBuild.pLo,
      input.satTableBuild.pHi,
      undefined,
      cols,
    );
    if (!built) {
      const codes = warnings.map((w) => w.code).join(', ');
      throw new Error(
        `caseRunner: buildSatTable('${input.satTableBuild.fluid}') returned no table (${codes})`,
      );
    }
    table = built;
    // γ-review MINOR-1: the FLOODED site's build warnings ride into the result (the worker's
    // prepareFloodedRun wiring). The E1 channels site keeps dropping them (recorded gap).
    if (input.wettedMode === 'floodedPool') floodedPrepWarnings = warnings;
  } else {
    throw new Error(
      'caseRunner: E1/flooded plate case (with channels or flooded) needs satTable or satTableBuild',
    );
  }

  return { plateInput, table, liquidTable: null, scTable: null, prepWarnings: floodedPrepWarnings };
}

/**
 * Revive the key-scoped `mediumFlowCapacity: "Infinity"` sentinel to
 * +Infinity, matching the appStore design-JSON convention (JSON has no
 * Infinity literal, and a fixed-temperature reservoir legitimately needs it).
 * Returns a deep copy so the case object stays JSON-safe.
 */
function reviveCycleSpec(spec: SystemSpec): SystemSpec {
  return JSON.parse(JSON.stringify(spec), (k, v) =>
    k === 'mediumFlowCapacity' && v === 'Infinity' ? Number.POSITIVE_INFINITY : v,
  ) as SystemSpec;
}

/** Solve one case; returns the raw engine result + its warning list. */
export function solveCase(
  gcase: GoldenCase,
  props: PropsAPI,
): { result: SystemResult | PlateSimResult; warningCodes: string[] } {
  if (gcase.kind === 'cycle') {
    const result = solveSystem(reviveCycleSpec(gcase.input as SystemSpec), props);
    return { result, warningCodes: normalizeWarningCodes(result.warnings) };
  }
  if (gcase.kind === 'coupled') {
    // v0.5 coupled solve-for-power (D-V5-6). The plate seed input comes from the existing
    // PlateCaseInput materialization (mesh from a generator + present-IFF fields); the coupled module
    // re-solves the cycle at each candidate load and builds its own per-candidate SatTables, so no
    // table is materialized here. The cycleSpec is revived (Infinity sentinel + deep copy) exactly
    // like the cycle path.
    const ci = gcase.input as CoupledCaseInput;
    const args: CoupledPlateArgs = {
      input: buildPlateInput(ci.plate),
      cycleSpec: reviveCycleSpec(ci.cycleSpec),
      ...(ci.commandedChargeKg !== undefined ? { commandedChargeKg: ci.commandedChargeKg } : {}),
    };
    const result = runCoupledPlateSim(args, props);
    return { result, warningCodes: normalizeWarningCodes(result.warnings) };
  }
  const { plateInput, table, liquidTable, scTable, prepWarnings } = materializePlate(
    gcase.input as PlateCaseInput,
    props,
  );
  const result = runPlateSim(plateInput, undefined, table, liquidTable, scTable);
  // γ-review MINOR-1: mirror the app's prep→result warning wiring EXACTLY — engine.worker.ts
  // pushes prep.warnings onto result.warnings AFTER the solve (result.warnings.push(...prepWarnings)),
  // so the golden byte-pins the same order the app produces. Empty everywhere except the flooded
  // satTableBuild site (see materializePlate).
  result.warnings.push(...prepWarnings);
  return { result, warningCodes: normalizeWarningCodes(result.warnings) };
}

/**
 * Solve a case and assemble the full expected-file payload. `nodeMajor` is
 * passed in by the caller (V8 Math-fn provenance; the generator reads it from
 * process.versions, the byte-gate reads it from the fixture it is comparing).
 */
export function buildExpected(
  gcase: GoldenCase,
  props: PropsAPI,
  nodeMajor: number,
  platform: string,
): GoldenExpected {
  const { result, warningCodes } = solveCase(gcase, props);
  return {
    schema: EXPECTED_SCHEMA,
    caseId: gcase.caseId,
    backend: TRUTH_BACKEND,
    engine: currentEngineBlock(),
    nodeMajor,
    platform,
    warningCodes,
    result: canonicalize(result),
  };
}
