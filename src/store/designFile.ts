/** Pure Cryo Studio design-file parsing, sanitization, and canonical web serialization. */
import type { LineSegment, LineSpec, PortRegion } from '../engine/types';
import {
  CURRENT_DESIGN_VERSION,
  MIN_DESIGN_VERSION,
  readDesignVersion,
  sanitizePersistedPlate,
  type PersistedPlatePatch,
} from './designValidation';
import {
  defaultPartData,
  PART_LABELS,
  type PartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from './graphTypes';
import {
  defaultPlateChannelsUI,
  type PlateChannelsUI,
  type PlateInputState,
} from './plateInput';
import {
  sanitizeMeshImport,
  type MeshImportSettings,
} from './plateMeshState';
import {
  sanitizeWorkshop,
  type WorkshopFileSection,
} from './workshopState';
import type { OptionalField } from './optionalField';

export type { OptionalField } from './optionalField';

export interface AmbientState {
  T: number;
  relHumidity: number;
}

export interface ParsedPlateSection {
  values: Partial<PersistedPlatePatch>;
  channels: OptionalField<PlateChannelsUI>;
  meshImport: OptionalField<MeshImportSettings>;
  meshName: string | null;
  /**
   * E9/α (D-E9-7): the OPAQUE `plate.transient` subtree (native-authored TransientSpec +
   * per-source powerProfile). Preserve-but-ignore: captured verbatim on parse, re-emitted at the
   * SAME key position the native writer uses (beside `ihsBlock`) so a native → web → native trip
   * is content-preserving; the web engine NEVER interprets it. `undefined` ⇔ the key was absent
   * (pre-E9 designs stay byte-identical).
   */
  transientRaw?: unknown;
  /** E16: preserve authored discretization, including future or malformed requests. */
  discretizationRaw?: unknown;
  /**
   * E13 (D-E13-19): the OPAQUE `plate.sourceBodies` / `plate.interfaces` / `plate.loop` subtrees
   * (3-D heat-source bodies, their contact interfaces, and the loop-of-plates card — all authored
   * and executed ONLY by the native app). The same preserve-but-ignore contract as
   * `transientRaw`: captured verbatim on parse, re-emitted at the native app's writer
   * key position (after `ihsBlock`, before `transient`) so a native → web → native trip is
   * content-preserving; the web engine NEVER interprets them. `undefined` ⇔ the key was absent
   * (pre-E13 designs stay byte-identical).
   */
  sourceBodiesRaw?: unknown;
  interfacesRaw?: unknown;
  loopRaw?: unknown;
}

export interface ParsedDesign {
  version: number;
  nodes: PartNode[];
  edges: PartEdge[];
  ambientPatch: Partial<AmbientState>;
  workshop: WorkshopFileSection;
  plate: ParsedPlateSection;
}

export type ParseDesignResult =
  | { ok: true; design: ParsedDesign }
  | { ok: false; error: string };

const PART_KINDS = Object.keys(PART_LABELS) as PartKind[];

function isPartKind(value: unknown): value is PartKind {
  return typeof value === 'string' && (PART_KINDS as string[]).includes(value);
}

function sanitizeNode(raw: unknown, index: number): { node: PartNode } | { error: string } {
  const candidate = raw as { id?: unknown; position?: unknown; data?: unknown } | null;
  if (
    typeof candidate !== 'object' ||
    candidate === null ||
    typeof candidate.id !== 'string' ||
    candidate.id === ''
  ) {
    return { error: `Design file node #${index + 1} is malformed (missing string id)` };
  }
  const rawData = candidate.data as Record<string, unknown> | null;
  if (typeof rawData !== 'object' || rawData === null || !isPartKind(rawData.kind)) {
    const kind = typeof rawData?.kind === 'string' ? `'${rawData.kind}'` : 'missing';
    return { error: `Design file node '${candidate.id}' has an unknown part kind (${kind})` };
  }

  const kind = rawData.kind;
  const clean = { ...defaultPartData(kind) } as Record<string, unknown>;
  for (const key of Object.keys(clean)) {
    const defaultValue = clean[key];
    const rawValue = rawData[key];
    if (typeof rawValue !== typeof defaultValue) continue;
    if (typeof defaultValue === 'number') {
      const number = rawValue as number;
      if (
        Number.isFinite(number) ||
        (key === 'mediumFlowCapacity' && number === Number.POSITIVE_INFINITY)
      ) {
        clean[key] = number;
      }
    } else if (typeof defaultValue === 'boolean' || typeof defaultValue === 'string') {
      clean[key] = rawValue;
    }
  }
  if (
    kind === 'compressor' &&
    typeof rawData.refrigerantCharge === 'number' &&
    Number.isFinite(rawData.refrigerantCharge) &&
    rawData.refrigerantCharge > 0
  ) {
    clean.refrigerantCharge = rawData.refrigerantCharge;
  }
  if (kind === 'coldplate' && rawData.flooded === true) clean.flooded = true;

  const position = candidate.position as { x?: unknown; y?: unknown } | null;
  const x =
    typeof position?.x === 'number' && Number.isFinite(position.x) ? position.x : 0;
  const y =
    typeof position?.y === 'number' && Number.isFinite(position.y) ? position.y : 0;
  return {
    node: {
      id: candidate.id,
      type: kind,
      position: { x, y },
      data: clean as PartData,
    },
  };
}

function isEdgeLike(value: unknown): value is PartEdge {
  const edge = value as { id?: unknown; source?: unknown; target?: unknown } | null;
  return (
    typeof edge === 'object' &&
    edge !== null &&
    typeof edge.id === 'string' &&
    typeof edge.source === 'string' &&
    typeof edge.target === 'string'
  );
}

function cleanLineSegments(raw: unknown, line: LineSpec): LineSegment[] | null {
  if (!Array.isArray(raw) || raw.length === 0) return null;
  const positive = (value: unknown): value is number =>
    typeof value === 'number' && Number.isFinite(value) && value > 0;
  const nonNegative = (value: unknown): value is number =>
    typeof value === 'number' && Number.isFinite(value) && value >= 0;
  const segments: LineSegment[] = [];
  for (const rawSegment of raw) {
    if (typeof rawSegment !== 'object' || rawSegment === null) return null;
    const segment = rawSegment as Record<string, unknown>;
    if (
      !positive(segment.length) ||
      !positive(segment.innerDiameter) ||
      !nonNegative(segment.bendCount)
    ) {
      return null;
    }
    if (segment.totalBendAngle !== undefined && !nonNegative(segment.totalBendAngle)) return null;
    if (segment.heatGain !== undefined && !nonNegative(segment.heatGain)) return null;
    const clean: LineSegment = {
      length: segment.length,
      innerDiameter: segment.innerDiameter,
      bendCount: segment.bendCount,
    };
    if (segment.totalBendAngle !== undefined) clean.totalBendAngle = segment.totalBendAngle;
    if (segment.heatGain !== undefined) clean.heatGain = segment.heatGain;
    segments.push(clean);
  }

  let length = 0;
  let bends = 0;
  let angle = 0;
  for (const segment of segments) {
    length += segment.length;
    bends += segment.bendCount;
    angle += segment.totalBendAngle ?? 0;
  }
  if (Math.abs(length - line.length) > 1e-3 * line.length) return null;
  if (bends !== line.bendCount) return null;
  if (
    line.totalBendAngle !== undefined &&
    Math.abs(angle - line.totalBendAngle) > Math.max(1e-3 * line.totalBendAngle, 1e-4)
  ) {
    return null;
  }
  return segments;
}

function cleanLineSpec(raw: unknown): LineSpec | null {
  if (typeof raw !== 'object' || raw === null) return null;
  const candidate = raw as Record<string, unknown>;
  const positive = (value: unknown): value is number =>
    typeof value === 'number' && Number.isFinite(value) && value > 0;
  const nonNegative = (value: unknown): value is number =>
    typeof value === 'number' && Number.isFinite(value) && value >= 0;
  if (
    !positive(candidate.length) ||
    !positive(candidate.innerDiameter) ||
    !nonNegative(candidate.bendCount)
  ) {
    return null;
  }
  if (candidate.totalBendAngle !== undefined && !nonNegative(candidate.totalBendAngle)) return null;
  if (candidate.heatGain !== undefined && !nonNegative(candidate.heatGain)) return null;
  const line: LineSpec = {
    length: candidate.length,
    innerDiameter: candidate.innerDiameter,
    bendCount: candidate.bendCount,
  };
  if (candidate.totalBendAngle !== undefined) line.totalBendAngle = candidate.totalBendAngle;
  if (candidate.heatGain !== undefined) line.heatGain = candidate.heatGain;
  if (candidate.segments !== undefined) {
    const segments = cleanLineSegments(candidate.segments, line);
    if (segments !== null) line.segments = segments;
  }
  return line;
}

/** Accept malformed edge.data as no modeled data instead of rejecting the whole design. */
function sanitizeEdgeLine(edge: PartEdge): PartEdge {
  const data = edge.data as unknown;
  if (data === undefined) return edge;
  if (data === null || typeof data !== 'object' || Array.isArray(data)) {
    const { data: _discarded, ...rest } = edge as PartEdge & { data?: unknown };
    return rest as PartEdge;
  }
  const record = data as Record<string, unknown>;
  if (!('line' in record)) return edge;
  const { line: rawLine, ...rest } = record;
  const line = cleanLineSpec(rawLine);
  return { ...edge, data: line !== null ? { ...rest, line } : rest };
}

function finiteTriple(value: unknown): value is [number, number, number] {
  return (
    Array.isArray(value) &&
    value.length === 3 &&
    value.every((component) => typeof component === 'number' && Number.isFinite(component))
  );
}

function sanitizePortRegion(value: unknown): PortRegion | null {
  if (value === null || typeof value !== 'object') return null;
  const region = value as Record<string, unknown>;
  if (region.shape === 'box' && finiteTriple(region.min) && finiteTriple(region.max)) {
    return { shape: 'box', min: region.min, max: region.max };
  }
  if (
    region.shape === 'sphere' &&
    finiteTriple(region.center) &&
    typeof region.radius === 'number' &&
    region.radius > 0
  ) {
    return { shape: 'sphere', center: region.center, radius: region.radius };
  }
  return null;
}

function sanitizeChannelsUI(value: unknown): PlateChannelsUI {
  const defaults = defaultPlateChannelsUI();
  if (value === null || typeof value !== 'object') return defaults;
  const channels = value as Record<string, unknown>;
  const number = (raw: unknown, fallback: number, min: number, max: number): number =>
    typeof raw === 'number' && Number.isFinite(raw) && raw > min && raw < max
      ? raw
      : fallback;
  return {
    enabled: channels.enabled === true,
    source: channels.source === 'manual' ? 'manual' : 'fromCycle',
    refrigerantManual:
      typeof channels.refrigerantManual === 'string' &&
      channels.refrigerantManual.length > 0 &&
      channels.refrigerantManual.length < 40
        ? channels.refrigerantManual
        : null,
    mdotManual: number(channels.mdotManual, defaults.mdotManual, 0, 100),
    inletPressureManual: number(
      channels.inletPressureManual,
      defaults.inletPressureManual,
      0,
      2e8,
    ),
    inletQualityManual:
      typeof channels.inletQualityManual === 'number' &&
      channels.inletQualityManual >= 0 &&
      channels.inletQualityManual <= 1
        ? channels.inletQualityManual
        : defaults.inletQualityManual,
    inlet: sanitizePortRegion(channels.inlet),
    outlet: sanitizePortRegion(channels.outlet),
    correlation:
      channels.correlation === 'kandlikar' ? 'kandlikar' : 'gungorWinterton',
    // E7β single-phase / E7ζ supercritical keys. Additive optionals with defaults ⇒ design stays
    // v5; absent phase ⇒ 'twoPhase' EXACTLY (byte-identical two-phase path). inletTemperature is
    // bounded like the other scalars (open interval, so a persisted 300 survives).
    phase:
      channels.phase === 'singlePhase' || channels.phase === 'supercritical'
        ? channels.phase
        : 'twoPhase',
    inletTemperature: number(channels.inletTemperature, defaults.inletTemperature, 0, 1000),
    // E7ε bath vapor-loop discriminant. Absent/malformed ⇒ 'open' (byte-identical to pre-ε).
    // A closed loop is meaningful only for a nucleatePool (boiling) bath; a naturalConvection
    // (slurry) bath has no vapor loop to close, and the loop selector is not even rendered for it,
    // so a persisted `closed` there is a dead-end the engine refuses (BATH_LOOP_INVALID). Coerce it
    // to 'open' at the store boundary so the design loads runnable (ui#2); the engine refusal stays
    // as the defensive backstop. Lockstep with design_file.cpp + selectEffectiveBathSpec/design_lower.
    bathLoop:
      channels.bathLoop === 'closed' && channels.bathFamily !== 'naturalConvection'
        ? 'closed'
        : 'open',
    // E7δ bath UI keys (runtime-only BathSpec re-derived from these; the FloodedPoolSpec
    // pattern). Additive optionals with defaults ⇒ the design file stays v5.
    bathFamily:
      channels.bathFamily === 'naturalConvection' ? 'naturalConvection' : 'nucleatePool',
    bathFluid:
      typeof channels.bathFluid === 'string' &&
      channels.bathFluid.length > 0 &&
      channels.bathFluid.length < 40
        ? channels.bathFluid
        : defaults.bathFluid,
    bathPressure: number(channels.bathPressure, defaults.bathPressure, 0, 2e8),
    bathTemp: number(channels.bathTemp, defaults.bathTemp, 0, 1000),
    bathPouredBasis: channels.bathPouredBasis === 'mass' ? 'mass' : 'volume',
    bathPouredValue: number(channels.bathPouredValue, defaults.bathPouredValue, 0, 1e6),
    bathSeal: sanitizePortRegion(channels.bathSeal),
  };
}

/** Deep-equal for a persisted seal PortRegion (null-aware; mirror of platePanelModel samePortRegion). */
function samePortRegion(a: PortRegion | null, b: PortRegion | null): boolean {
  if (a === b) return true;
  if (!a || !b || a.shape !== b.shape) return false;
  if (a.shape === 'box' && b.shape === 'box') {
    return (
      a.min.every((value, axis) => Object.is(value, b.min[axis])) &&
      a.max.every((value, axis) => Object.is(value, b.max[axis]))
    );
  }
  if (a.shape === 'sphere' && b.shape === 'sphere') {
    return Object.is(a.radius, b.radius) && a.center.every((value, axis) => Object.is(value, b.center[axis]));
  }
  return false;
}

/**
 * True when every bath UI key equals its default (defaultPlateChannelsUI). The serializer omits
 * the bath keys in that case so pre-E7δ v5 designs stay byte-identical (the floodVaporH
 * "canonical form of the default is an ABSENT key" pattern). A runnable bath always carries a
 * non-default seal, so its config is always persisted. Every key — the seal included — compares
 * to the single-source default (`defaultPlateChannelsUI`), so a future non-null default seal keeps
 * the emit gate correct and parallel to the native `PlateChannelsUI{}` compare (persist#2 / regress#3).
 */
function isDefaultBathConfig(channels: PlateChannelsUI): boolean {
  const d = defaultPlateChannelsUI();
  return (
    channels.bathFamily === d.bathFamily &&
    channels.bathFluid === d.bathFluid &&
    channels.bathPressure === d.bathPressure &&
    channels.bathTemp === d.bathTemp &&
    channels.bathPouredBasis === d.bathPouredBasis &&
    channels.bathPouredValue === d.bathPouredValue &&
    channels.bathLoop === d.bathLoop && // E7ε: a non-default loop persists the bath block
    samePortRegion(channels.bathSeal, d.bathSeal)
  );
}

/** The persisted channels object: the base E1 keys always, the E7δ bath keys iff non-default. */
function serializeChannelsSection(channels: PlateChannelsUI): Record<string, unknown> {
  const base: Record<string, unknown> = {
    enabled: channels.enabled,
    source: channels.source,
    refrigerantManual: channels.refrigerantManual,
    mdotManual: channels.mdotManual,
    inletPressureManual: channels.inletPressureManual,
    inletQualityManual: channels.inletQualityManual,
    inlet: channels.inlet,
    outlet: channels.outlet,
    correlation: channels.correlation,
  };
  // E7β/E7ζ: the phase pair rides iff phase is non-default ('singlePhase' or 'supercritical'),
  // so every pre-δ two-phase design stays byte-identical (absent phase ⇒ 'twoPhase' on load).
  if (channels.phase === 'singlePhase' || channels.phase === 'supercritical') {
    base.phase = channels.phase;
    base.inletTemperature = channels.inletTemperature;
  }
  if (isDefaultBathConfig(channels)) return base;
  base.bathFamily = channels.bathFamily;
  base.bathFluid = channels.bathFluid;
  base.bathPressure = channels.bathPressure;
  base.bathTemp = channels.bathTemp;
  base.bathPouredBasis = channels.bathPouredBasis;
  base.bathPouredValue = channels.bathPouredValue;
  // E7ε vapor-loop discriminant: strictly default⇒absent (open = default = absent), like the sp
  // pair above — so re-saving a pre-δ-final non-default-bath design does NOT insert bathLoop:"open"
  // between bathPouredValue and bathSeal (persist F3). A closed loop is non-default ⇒ persisted;
  // isDefaultBathConfig still gates the whole block on bathLoop so a closed loop on an otherwise
  // default bath persists too.
  if (channels.bathLoop === 'closed') base.bathLoop = channels.bathLoop;
  base.bathSeal = channels.bathSeal;
  return base;
}

/**
 * E12β (D-E12-3): the `plate.jet` block in the CANONICAL INPUT DUMP's key order (jets,
 * nozzleDiameter, pitch, standoff, target{x,y,w,d}, the drive, circulationRatio?, chfMultiplier?)
 * — the order the native writer emits (app_state.cpp jetToOjson) and the order plate_cli_json
 * dumps, so a design block and a canonical input read identically. The drive is EXCLUSIVE: exactly
 * the selected one is written, because writing two is the spec error that drops the credit
 * (D-E12-5, three-way since E12γ) — the writer must never manufacture another half.
 *
 * E12γ (R7): `fromCycle` is written present-IFF-ENGAGED (never a `false` key), which is what keeps
 * every velocity- and flow-driven design — and every pre-E12γ design — byte-identical.
 * `circulationRatio` rides that drive alone and is present-IFF-authored, so switching the drive
 * away removes BOTH keys rather than leaving a ratio behind that all three readers call malformed.
 */
function serializeJetSection(jet: NonNullable<PlateInputState['jet']>): Record<string, unknown> {
  const out: Record<string, unknown> = {
    jets: jet.jets,
    nozzleDiameter: jet.nozzleDiameter,
    pitch: jet.pitch,
    standoff: jet.standoff,
    target: { x: jet.target.x, y: jet.target.y, w: jet.target.w, d: jet.target.d },
  };
  if (jet.drive === 'volumetricFlow') out.volumetricFlow = jet.volumetricFlow;
  else if (jet.drive === 'fromCycle') out.fromCycle = true;
  else out.nozzleVelocity = jet.nozzleVelocity;
  if (jet.drive === 'fromCycle' && jet.circulationRatio !== undefined)
    out.circulationRatio = jet.circulationRatio;
  if (jet.chfMultiplier !== undefined) out.chfMultiplier = jet.chfMultiplier;
  return out;
}

export function parseDesignFile(json: string): ParseDesignResult {
  try {
    const data = JSON.parse(json, (key, value: unknown) =>
      key === 'mediumFlowCapacity' && value === 'Infinity'
        ? Number.POSITIVE_INFINITY
        : value,
    ) as Record<string, unknown>;
    if (
      ((data?.app !== 'cryo-studio' && data?.app !== 'cryobench') ||
        !Array.isArray(data.nodes) ||
        !Array.isArray(data.edges))
    ) {
      return { ok: false, error: 'Not a Cryo Studio design file' };
    }

    const version = readDesignVersion(data.version);
    if (version < MIN_DESIGN_VERSION || version > CURRENT_DESIGN_VERSION) {
      return {
        ok: false,
        error: `Unsupported design file version ${version} (this build accepts ${MIN_DESIGN_VERSION}-${CURRENT_DESIGN_VERSION})`,
      };
    }

    const nodes: PartNode[] = [];
    for (let index = 0; index < data.nodes.length; index++) {
      const result = sanitizeNode(data.nodes[index], index);
      if ('error' in result) return { ok: false, error: result.error };
      nodes.push(result.node);
    }
    const nodeIds = new Set(nodes.map((node) => node.id));
    const edges = (data.edges as unknown[])
      .filter(
        (edge): edge is PartEdge =>
          isEdgeLike(edge) && nodeIds.has(edge.source) && nodeIds.has(edge.target),
      )
      .map(sanitizeEdgeLine);
    const edgeIds = new Set(edges.map((edge) => edge.id));

    const plateObject =
      data.plate !== null && typeof data.plate === 'object' && !Array.isArray(data.plate)
        ? (data.plate as Record<string, unknown>)
        : {};
    const plate: ParsedPlateSection = {
      values: sanitizePersistedPlate(plateObject),
      channels:
        'channels' in plateObject
          ? { present: true, value: sanitizeChannelsUI(plateObject.channels) }
          : { present: false },
      meshImport:
        'meshImport' in plateObject
          ? { present: true, value: sanitizeMeshImport(plateObject.meshImport) }
          : { present: false },
      meshName: typeof plateObject.meshName === 'string' ? plateObject.meshName : null,
      // E9/α (D-E9-7): capture the `transient` subtree VERBATIM (JSON.parse preserves key order;
      // the web never touches it). Present-IFF the key existed, so an absent block stays absent.
      transientRaw: 'transient' in plateObject ? plateObject.transient : undefined,
      discretizationRaw: 'discretization' in plateObject ? plateObject.discretization : undefined,
      // E13 (D-E13-19): the three native-only blocks, captured VERBATIM under the same
      // present-IFF-the-key-existed rule (an absent block stays absent; the web never reads them).
      sourceBodiesRaw: 'sourceBodies' in plateObject ? plateObject.sourceBodies : undefined,
      interfacesRaw: 'interfaces' in plateObject ? plateObject.interfaces : undefined,
      loopRaw: 'loop' in plateObject ? plateObject.loop : undefined,
    };

    const ambientObject =
      data.ambient !== null && typeof data.ambient === 'object' && !Array.isArray(data.ambient)
        ? (data.ambient as Record<string, unknown>)
        : {};
    const ambientPatch: Partial<AmbientState> = {};
    if (
      typeof ambientObject.T === 'number' &&
      Number.isFinite(ambientObject.T) &&
      ambientObject.T > 200 &&
      ambientObject.T < 350
    ) {
      ambientPatch.T = ambientObject.T;
    }
    if (
      typeof ambientObject.relHumidity === 'number' &&
      ambientObject.relHumidity >= 0 &&
      ambientObject.relHumidity <= 1
    ) {
      ambientPatch.relHumidity = ambientObject.relHumidity;
    }

    return {
      ok: true,
      design: {
        version,
        nodes,
        edges,
        ambientPatch,
        workshop: sanitizeWorkshop(data.workshop, nodeIds, edgeIds),
        plate,
      },
    };
  } catch (error) {
    return { ok: false, error: error instanceof Error ? error.message : String(error) };
  }
}

export interface DesignSavePlate {
  material: PlateInputState['material'];
  hCoolant: number;
  TcoolantMode: PlateInputState['TcoolantMode'];
  TcoolantManual: number;
  wettedMode: PlateInputState['wettedMode'];
  floodLevel: number;
  floodVaporH: number;
  /** E12β (D-E12-3): the pool's jet array; present-IFF-authored (absent ⇒ byte-identical). */
  jet?: PlateInputState['jet'];
  voxelSize: number;
  load: PlateInputState['load'];
  /** E8/α (D-E8-8): meshed-IHS slab; present-IFF-set (absent ⇒ byte-identical, no slab). */
  ihsBlock?: PlateInputState['ihsBlock'];
  /**
   * E9/α (D-E9-7): the opaque native `transient` subtree preserved through a load. Re-emitted at
   * the native writer's key position (after `ihsBlock`); `undefined` ⇒ no key (byte-identical).
   */
  transientRaw?: PlateInputState['transientRaw'];
  discretizationRaw?: PlateInputState['discretizationRaw'];
  /**
   * E13 (D-E13-19): the opaque native `sourceBodies` / `interfaces` / `loop` subtrees preserved
   * through a load. Re-emitted at the native app's writer key positions (after
   * `ihsBlock`, before `transient`); `undefined` ⇒ no key (byte-identical).
   */
  sourceBodiesRaw?: PlateInputState['sourceBodiesRaw'];
  interfacesRaw?: PlateInputState['interfacesRaw'];
  loopRaw?: PlateInputState['loopRaw'];
  /** D-V4-2: grid-cell cap override; present-IFF-set (absent ⇒ byte-identical, engine default). */
  maxTotalCells?: PlateInputState['maxTotalCells'];
  /** D-V4-7: solid-cell cap override; present-IFF-set (absent ⇒ byte-identical, engine default). */
  maxSolidCells?: PlateInputState['maxSolidCells'];
  meshName: string | null;
  meshImport: MeshImportSettings;
  channels: PlateChannelsUI;
}

export interface DesignSaveSnapshot {
  nodes: readonly PartNode[];
  edges: readonly PartEdge[];
  ambient: AmbientState;
  workshop: WorkshopFileSection;
  plate: DesignSavePlate;
}

export function serializeDesignFile(snapshot: DesignSaveSnapshot): string {
  return JSON.stringify(
    {
      version: CURRENT_DESIGN_VERSION,
      app: 'cryo-studio',
      nodes: snapshot.nodes,
      edges: snapshot.edges,
      ambient: snapshot.ambient,
      workshop: snapshot.workshop,
      plate: {
        material: snapshot.plate.material,
        hCoolant: snapshot.plate.hCoolant,
        TcoolantMode: snapshot.plate.TcoolantMode,
        TcoolantManual: snapshot.plate.TcoolantManual,
        wettedMode: snapshot.plate.wettedMode,
        floodLevel: snapshot.plate.floodLevel,
        floodVaporH:
          snapshot.plate.floodVaporH > 0 ? snapshot.plate.floodVaporH : undefined,
        // E12β (D-E12-3): the jet block sits with the OTHER pool keys (right after floodVaporH,
        // before voxelSize) rather than in the trailing optional-object run — a reader looking for
        // the pool configuration finds level, vapor-space h and the jet array together. This is
        // the native writer's key position. `undefined` is dropped by JSON.stringify ⇒ every
        // pre-E12β design stays byte-identical.
        jet: snapshot.plate.jet ? serializeJetSection(snapshot.plate.jet) : undefined,
        voxelSize: snapshot.plate.voxelSize,
        load: snapshot.plate.load,
        // E8/α (D-E8-8): present-IFF a slab is set — absent keeps pre-E8 designs byte-identical.
        ihsBlock: snapshot.plate.ihsBlock,
        // E13 (D-E13-19): the three opaque native-only blocks, re-emitted in the
        // native app's writer order (ihsBlock, sourceBodies, interfaces, loop, transient).
        // `undefined` is dropped by JSON.stringify ⇒ pre-E13 designs stay byte-identical. The web
        // NEVER interprets these — it carries them so a native → web → native trip preserves them.
        sourceBodies: snapshot.plate.sourceBodiesRaw,
        interfaces: snapshot.plate.interfacesRaw,
        loop: snapshot.plate.loopRaw,
        // E9/α (D-E9-7): the opaque native transient block, re-emitted at the native writer's key
        // position (right after `ihsBlock`, before the cap overrides). `undefined` is dropped by
        // JSON.stringify ⇒ pre-E9 designs stay byte-identical. The web NEVER interprets this.
        transient: snapshot.plate.transientRaw,
        discretization: snapshot.plate.discretizationRaw,
        // D-V4-2: present-IFF an override is set — undefined is dropped by JSON.stringify, so
        // pre-V4 designs (and any design leaving the default cap) stay byte-identical.
        maxTotalCells: snapshot.plate.maxTotalCells,
        // D-V4-7: solid-cell cap override — emitted right after maxTotalCells (same key order both
        // engines), present-IFF-set (undefined dropped by JSON.stringify ⇒ byte-identical when absent).
        maxSolidCells: snapshot.plate.maxSolidCells,
        meshName: snapshot.plate.meshName,
        meshImport: snapshot.plate.meshImport,
        channels: serializeChannelsSection(snapshot.plate.channels),
      },
    },
    (key, value: unknown) =>
      key === 'mediumFlowCapacity' && value === Number.POSITIVE_INFINITY
        ? 'Infinity'
        : value,
    2,
  );
}
