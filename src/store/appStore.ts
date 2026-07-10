/**
 * Global app store (zustand). Contract — module agents read but do not edit.
 * All state in SI units. UI-only unit conversion lives in src/ui/units.ts.
 */
import { create } from 'zustand';
import {
  applyEdgeChanges,
  applyNodeChanges,
  type Connection,
  type EdgeChange,
  type NodeChange,
} from '@xyflow/react';
import type {
  FloodedPoolSpec,
  LineSpec,
  LoadMap,
  PlateMaterial,
  PlateSimResult,
  SystemResult,
  TriangleMesh,
  WettedMode,
} from '../engine/types';
import { sanitizeWorkshop, useWorkshopStore } from './workshopStore';
import type { FluidInfo, SaturationDome } from '../engine/props/api';
import { getEngine } from '../engine/worker/client';
// Pure geometry helpers only (from stl.ts, not the plate index) so the solver
// subtree stays in the worker bundle and out of the store.
import { loadFaceRotation, rotateMesh90, splitComponents, translateMesh } from '../engine/plate/stl';
import {
  defaultPartData,
  PART_LABELS,
  type PartEdge,
  type PartKind,
  type PartData,
  type PartNode,
} from './graphTypes';
import { compileGraph } from '../ui/builder/compile';
import type { BoilingCorrelation, ChannelFlowSpec, LineSegment, PortRegion } from '../engine/types';

export type AppView = 'builder' | 'workshop' | 'platelab' | 'results';
export type WorkerStatus = 'booting' | 'ready' | 'busy' | 'error';

/**
 * E1 per-channel simulation UI state. The solver-facing ChannelFlowSpec is
 * assembled by effectiveChannelSpec() — this holds only what the user set.
 * Display/input only; no property math lives here.
 */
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
}

/**
 * Which mesh face carries the heat load: baked as a rotation at STL import so that face
 * lands at z-min (the solver's base contract is untouched). '-z' = identity.
 */
export type LoadFace = '-z' | '+z' | '-x' | '+x' | '-y' | '+y';

/**
 * Mesh-import transform params (design v5, E4/P1). Persisted INSTEAD of geometry (mesh
 * positions are never serialized) and re-applied when the named STL is re-imported.
 * hiddenBodies = connected-component indices (deterministic first-triangle order) excluded
 * from the merged solve mesh and the bounding box.
 */
export interface MeshImportSettings {
  loadFace: LoadFace;
  center: boolean;
  hiddenBodies: number[];
}

export interface PlateLabState {
  mesh: TriangleMesh | null;
  meshName: string | null;
  meshTriangles: number;
  /** Mesh bounding box in meters: [min, max]. */
  meshBounds: [[number, number, number], [number, number, number]] | null;
  material: PlateMaterial;
  hCoolant: number; // W/(m²·K)
  TcoolantMode: 'fromCycle' | 'manual';
  TcoolantManual: number; // K
  wettedMode: WettedMode;
  voxelSize: number; // m
  load: LoadMap;
  result: PlateSimResult | null;
  running: boolean;
  progress: { pct: number | null; note: string } | null;
  /**
   * meshName recorded in the most recently loaded design file when it differs
   * from the session's current mesh (geometry itself is not serialized in v1);
   * surfaced as a re-import hint in the Plate Lab mesh panel. null = no mismatch.
   */
  expectedMeshName: string | null;
  /** E1 per-channel simulation settings (persisted in design v3). */
  channels: PlateChannelsUI;
  /** floodedPool liquid level as a FRACTION of the solid z-extent, 0..1 (design v5). */
  floodLevel: number;
  /**
   * floodedPool vapor-side Robin h above the level, W/(m²·K); 0 = adiabatic (design v5
   * amendment, E4/P2). Serialized iff > 0 — the canonical form of 0 is an ABSENT key.
   */
  floodVaporH: number;
  /** Mesh-import transform params (design v5) — see MeshImportSettings. */
  meshImport: MeshImportSettings;
  /** Post-unit-scale, PRE-transform import (the derivation re-runs from this when
   *  meshImport changes). null ⇒ non-import geometry (sample plate / legacy setPlateMesh). */
  rawImport: TriangleMesh | null;
  /** Derived: rotated + split bodies of the import, ALL of them (hidden included), with the
   *  final translation applied so ghosts render in place. null ⇔ rawImport null. */
  bodies: TriangleMesh[] | null;
}

export interface AppStore {
  // --- view ---
  view: AppView;
  setView: (v: AppView) => void;

  // --- builder graph (React Flow controlled state) ---
  nodes: PartNode[];
  edges: PartEdge[];
  selectedNodeId: string | null;
  onNodesChange: (changes: NodeChange<PartNode>[]) => void;
  onEdgesChange: (changes: EdgeChange<PartEdge>[]) => void;
  onConnect: (connection: Connection) => void;
  addPart: (kind: PartKind, position: { x: number; y: number }) => void;
  /**
   * Set (or clear, with undefined) the routed-line spec on an edge (v2 —
   * written back by the 3D tube router or a manual line editor). Marks the
   * cycle result stale. No-ops (no new edges identity, no stale re-flag) when
   * the edge is missing (e.g. a flushed write for a deleted tube) or the spec
   * is deep-equal to the current one — a redundant write must not re-flag a
   * fresh solve or feed the workshop's re-route effect a fresh `edges`
   * identity (debounce-loop hazard).
   */
  setEdgeLine: (edgeId: string, line: LineSpec | undefined) => void;
  updateNodeData: (id: string, patch: Partial<PartData>) => void;
  setSelectedNode: (id: string | null) => void;
  deleteNode: (id: string) => void;
  clearGraph: () => void;
  setGraph: (nodes: PartNode[], edges: PartEdge[]) => void;

  // --- engine / simulation ---
  workerStatus: WorkerStatus;
  workerError: string | null;
  fluids: FluidInfo[];
  initEngine: () => Promise<void>;
  cycleResult: SystemResult | null;
  /** True when the graph changed after cycleResult was produced — results are stale. */
  cycleStale: boolean;
  cycleRunning: boolean;
  compileErrors: string[];
  domes: Record<string, SaturationDome>;
  /**
   * Bench-room air state (SI: K, RH fraction). Attached to every SystemSpec at
   * run time for the dew-point/condensation advisory; edited in the Inspector's
   * Environment card. Changing it marks results stale (the warnings depend on it).
   */
  ambient: { T: number; relHumidity: number };
  setAmbient: (patch: Partial<{ T: number; relHumidity: number }>) => void;
  /**
   * Compile the graph and solve the cycle. By default a successful solve
   * navigates to the Results view; pass `{ stay: true }` to keep the current
   * view (the workshop HUD's Run — PLAN-v2 §2.6/M4 "run from workshop" —
   * must not unmount the workshop the moment the result exists).
   */
  runCycle: (opts?: { stay?: boolean }) => Promise<void>;

  // --- plate lab ---
  plate: PlateLabState;
  setPlate: (patch: Partial<PlateLabState>) => void;
  setPlateMesh: (mesh: TriangleMesh | null, name: string | null) => void;
  /**
   * Import an STL as the plate geometry through the mesh-import pipeline (E4/P1).
   * Keeps the current meshImport when `name` matches the loaded design's expected
   * mesh or the current mesh (a saved design's transforms re-apply when its named
   * STL is re-imported); otherwise resets meshImport to the identity defaults
   * before deriving.
   */
  importPlateMesh: (mesh: TriangleMesh, name: string) => void;
  /**
   * Patch the mesh-import transform params and, when a raw import is present,
   * re-derive bodies + merged mesh + bounds + triangles. Without a raw import the
   * patch is stored only (it applies at the next import) — the current mesh is untouched.
   */
  setMeshImport: (patch: Partial<MeshImportSettings>) => void;
  runPlate: () => Promise<void>;
  /** Tcoolant actually used by the plate sim (cycle low-stage Te or manual). */
  effectiveTcoolant: () => number;
  /** Total power of the current load map, W. */
  totalLoad: () => number;
  /**
   * E1: assemble the solver-facing ChannelFlowSpec from the UI state and the
   * cycle result. Null when disabled, ports unset, or the source is
   * unavailable (e.g. fromCycle without a solved cycle).
   */
  effectiveChannelSpec: () => ChannelFlowSpec | null;
  /**
   * E4/P2: assemble the solver-facing FloodedPoolSpec from the same channels
   * UI source keys (manual refrigerant/pressure, or fromCycle loop[0]
   * refrigerant/Pe) — the pool has no channel geometry of its own, so it
   * reuses those fields rather than duplicating them. Null unless wettedMode
   * is 'floodedPool', or the source is unavailable (manual: refrigerant
   * empty or pressure not finite > 0; fromCycle: no solved cycle). Unlike
   * effectiveChannelSpec, channels.enabled is NOT required — flooded mode
   * always needs the pool refrigerant/pressure regardless of the E1 toggle.
   */
  effectiveFloodedSpec: () => FloodedPoolSpec | null;
  /**
   * E1 "Apply to loop" (scope per user decision 2026-07-05: duty Q + evapDP
   * ONLY — exit superheat is a discrepancy readout, never written to the TXV
   * setpoint). Writes into the single cold-plate node; marks the cycle stale.
   */
  applyPlateToLoop: () => { ok: boolean; reason?: string };

  // --- persistence ---
  serializeDesign: () => string;
  loadDesign: (json: string) => { ok: boolean; error?: string };
}

let nodeCounter = 1;

/** Keep the addPart id counter ahead of externally supplied node ids. */
function advanceNodeCounter(nodes: PartNode[]): void {
  for (const n of nodes) {
    const m = /-(\d+)$/.exec(n.id);
    if (m) nodeCounter = Math.max(nodeCounter, Number(m[1]) + 1);
  }
}

const PART_KINDS = Object.keys(PART_LABELS) as PartKind[];

function isPartKind(v: unknown): v is PartKind {
  return typeof v === 'string' && (PART_KINDS as string[]).includes(v);
}

/**
 * Validate + normalize one node from a design file. The kind must be a known
 * PartKind (otherwise the whole file is rejected, naming the offending node);
 * data is rebuilt as defaults overlaid with only the known fields that have
 * the correct primitive type (numbers finite — except mediumFlowCapacity,
 * which may legitimately be +Infinity for a fixed-T reservoir).
 */
function sanitizeNode(raw: unknown, index: number): { node: PartNode } | { error: string } {
  const n = raw as { id?: unknown; position?: unknown; data?: unknown } | null;
  if (typeof n !== 'object' || n === null || typeof n.id !== 'string' || n.id === '') {
    return { error: `Design file node #${index + 1} is malformed (missing string id)` };
  }
  const d = n.data as Record<string, unknown> | null;
  if (typeof d !== 'object' || d === null || !isPartKind(d.kind)) {
    const kind = typeof d?.kind === 'string' ? `'${d.kind}'` : 'missing';
    return { error: `Design file node '${n.id}' has an unknown part kind (${kind})` };
  }
  const kind = d.kind;
  const clean = { ...defaultPartData(kind) } as Record<string, unknown>;
  for (const key of Object.keys(clean)) {
    const dv = clean[key];
    const rv = d[key];
    if (typeof rv !== typeof dv) continue;
    if (typeof dv === 'number') {
      const num = rv as number;
      if (
        Number.isFinite(num) ||
        (key === 'mediumFlowCapacity' && num === Number.POSITIVE_INFINITY)
      ) {
        clean[key] = num;
      }
    } else if (typeof dv === 'boolean' || typeof dv === 'string') {
      clean[key] = rv;
    }
  }
  // E4/P3: commanded charge — OPTIONAL key outside defaultPartData's key set (canonical
  // form of "no charge" is ABSENT, so pre-P3 fixtures stay byte-identical). Adopt iff a
  // finite positive number; anything else (junk, 0, negative) is dropped.
  if (
    kind === 'compressor' &&
    typeof d.refrigerantCharge === 'number' &&
    Number.isFinite(d.refrigerantCharge) &&
    d.refrigerantCharge > 0
  ) {
    clean.refrigerantCharge = d.refrigerantCharge;
  }
  // E4/P4: flooded cycle exit — the same canonical-absent pattern (true persists; false or
  // junk never does).
  if (kind === 'coldplate' && d.flooded === true) {
    clean.flooded = true;
  }
  const pos = n.position as { x?: unknown; y?: unknown } | null;
  const x = typeof pos?.x === 'number' && Number.isFinite(pos.x) ? pos.x : 0;
  const y = typeof pos?.y === 'number' && Number.isFinite(pos.y) ? pos.y : 0;
  return { node: { id: n.id, type: kind, position: { x, y }, data: clean as PartData } };
}

function isEdgeLike(e: unknown): e is PartEdge {
  const r = e as { id?: unknown; source?: unknown; target?: unknown } | null;
  return (
    typeof r === 'object' &&
    r !== null &&
    typeof r.id === 'string' &&
    typeof r.source === 'string' &&
    typeof r.target === 'string'
  );
}

/**
 * Rebuild a LineSpec from untrusted design-file data: known fields only,
 * finite positive numbers (bendCount/totalBendAngle/heatGain ≥ 0). Any
 * violation drops the whole line spec (the engine then takes the v1 path
 * for that segment) — never let NaN/garbage reach the solver.
 */
function cleanLineSpec(raw: unknown): LineSpec | null {
  if (typeof raw !== 'object' || raw === null) return null;
  const l = raw as Record<string, unknown>;
  const pos = (v: unknown): v is number => typeof v === 'number' && Number.isFinite(v) && v > 0;
  const nonNeg = (v: unknown): v is number => typeof v === 'number' && Number.isFinite(v) && v >= 0;
  if (!pos(l.length) || !pos(l.innerDiameter) || !nonNeg(l.bendCount)) return null;
  if (l.totalBendAngle !== undefined && !nonNeg(l.totalBendAngle)) return null;
  if (l.heatGain !== undefined && !nonNeg(l.heatGain)) return null;
  const line: LineSpec = {
    length: l.length,
    innerDiameter: l.innerDiameter,
    bendCount: l.bendCount,
  };
  if (l.totalBendAngle !== undefined) line.totalBendAngle = l.totalBendAngle;
  if (l.heatGain !== undefined) line.heatGain = l.heatGain;
  if (l.segments !== undefined) {
    const segments = cleanLineSegments(l.segments, line);
    if (segments !== null) line.segments = segments;
    // null ⇒ segments dropped, lumped scalars kept (fail-safe to the proven path)
  }
  return line;
}

/**
 * Validate LineSpec.segments from untrusted data (M11). Returns null —
 * "drop the segments, keep the lumped scalars" — when any segment is
 * malformed OR the aggregates disagree with the denormalized scalars beyond
 * 0.1%: segments are authoritative only when they demonstrably describe the
 * same line. Never rejects the whole spec; the lumped path is the fallback.
 */
function cleanLineSegments(raw: unknown, line: LineSpec): LineSegment[] | null {
  if (!Array.isArray(raw) || raw.length === 0) return null;
  const pos = (v: unknown): v is number => typeof v === 'number' && Number.isFinite(v) && v > 0;
  const nonNeg = (v: unknown): v is number => typeof v === 'number' && Number.isFinite(v) && v >= 0;
  const segs: LineSegment[] = [];
  for (const rawSeg of raw) {
    if (typeof rawSeg !== 'object' || rawSeg === null) return null;
    const s = rawSeg as Record<string, unknown>;
    if (!pos(s.length) || !pos(s.innerDiameter) || !nonNeg(s.bendCount)) return null;
    if (s.totalBendAngle !== undefined && !nonNeg(s.totalBendAngle)) return null;
    if (s.heatGain !== undefined && !nonNeg(s.heatGain)) return null;
    const seg: LineSegment = { length: s.length, innerDiameter: s.innerDiameter, bendCount: s.bendCount };
    if (s.totalBendAngle !== undefined) seg.totalBendAngle = s.totalBendAngle;
    if (s.heatGain !== undefined) seg.heatGain = s.heatGain;
    segs.push(seg);
  }
  let len = 0;
  let bends = 0;
  let angle = 0;
  for (const s of segs) {
    len += s.length;
    bends += s.bendCount;
    angle += s.totalBendAngle ?? 0;
  }
  if (Math.abs(len - line.length) > 1e-3 * line.length) return null;
  if (bends !== line.bendCount) return null;
  if (
    line.totalBendAngle !== undefined &&
    Math.abs(angle - line.totalBendAngle) > Math.max(1e-3 * line.totalBendAngle, 1e-4)
  ) {
    return null;
  }
  return segs;
}

/**
 * Exact element-wise equality on LineSpec.segments; undefined-vs-array is
 * unequal. Keep in sync with writeback.lineSegmentsEqual (duplicated here so
 * the store never imports from src/ui).
 */
function sameSegments(a: LineSegment[] | undefined, b: LineSegment[] | undefined): boolean {
  if (a === undefined || b === undefined) return a === b;
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) {
    const x = a[i];
    const y = b[i];
    if (
      x.length !== y.length ||
      x.innerDiameter !== y.innerDiameter ||
      x.bendCount !== y.bendCount ||
      x.totalBendAngle !== y.totalBendAngle ||
      x.heatGain !== y.heatGain
    ) {
      return false;
    }
  }
  return true;
}

/**
 * Sanitize `edge.data.line` on a loaded edge (isEdgeLike passes arbitrary
 * extra props, so this is mandatory): keep a validated copy or drop the field.
 */
function sanitizeEdgeLine(edge: PartEdge): PartEdge {
  const data = edge.data as Record<string, unknown> | undefined;
  if (data === undefined || !('line' in data)) return edge;
  const { line: rawLine, ...rest } = data;
  const line = cleanLineSpec(rawLine);
  return { ...edge, data: line !== null ? { ...rest, line } : rest };
}

/** Finite-triple check for port-region corners/centers. */
function finiteTriple(v: unknown): v is [number, number, number] {
  return Array.isArray(v) && v.length === 3 && v.every((x) => typeof x === 'number' && Number.isFinite(x));
}

/** Sanitize a persisted PortRegion; anything malformed becomes null (unset). */
function sanitizePortRegion(v: unknown): PortRegion | null {
  if (v === null || typeof v !== 'object') return null;
  const r = v as Record<string, unknown>;
  if (r.shape === 'box' && finiteTriple(r.min) && finiteTriple(r.max)) {
    return { shape: 'box', min: r.min, max: r.max };
  }
  if (r.shape === 'sphere' && finiteTriple(r.center) && typeof r.radius === 'number' && r.radius > 0) {
    return { shape: 'sphere', center: r.center, radius: r.radius };
  }
  return null;
}

/**
 * Sanitize the persisted E1 channels UI state (design v3). Field-by-field:
 * unknown/malformed values fall back to the defaults — a hostile or stale
 * file can disable the feature but never inject NaN into a solve.
 */
function sanitizeChannelsUI(v: unknown): PlateChannelsUI {
  const d = defaultChannelsUI;
  if (v === null || typeof v !== 'object') return { ...d };
  const c = v as Record<string, unknown>;
  const num = (x: unknown, fb: number, min: number, max: number): number =>
    typeof x === 'number' && Number.isFinite(x) && x > min && x < max ? x : fb;
  return {
    enabled: c.enabled === true,
    source: c.source === 'manual' ? 'manual' : 'fromCycle',
    refrigerantManual:
      typeof c.refrigerantManual === 'string' && c.refrigerantManual.length > 0 && c.refrigerantManual.length < 40
        ? c.refrigerantManual
        : null,
    mdotManual: num(c.mdotManual, d.mdotManual, 0, 100),
    inletPressureManual: num(c.inletPressureManual, d.inletPressureManual, 0, 2e8),
    inletQualityManual:
      typeof c.inletQualityManual === 'number' && c.inletQualityManual >= 0 && c.inletQualityManual <= 1
        ? c.inletQualityManual
        : d.inletQualityManual,
    inlet: sanitizePortRegion(c.inlet),
    outlet: sanitizePortRegion(c.outlet),
    correlation: c.correlation === 'kandlikar' ? 'kandlikar' : 'gungorWinterton',
  };
}

/** Plate-section keys that serializeDesign writes (meshName is handled separately). */
const PLATE_FILE_KEYS = [
  'material',
  'hCoolant',
  'TcoolantMode',
  'TcoolantManual',
  'wettedMode',
  'floodLevel', // v5 (E4)
  'floodVaporH', // v5 amendment (E4/P2) — canonical-absent at 0
  'voxelSize',
  'load',
] as const;

const LOAD_FACES: readonly LoadFace[] = ['-z', '+z', '-x', '+x', '-y', '+y'];

/**
 * Sanitize the persisted mesh-import params (design v5). Field-by-field like
 * sanitizeChannelsUI: unknown/malformed values fall back to the identity defaults — a stale
 * or hostile file can at worst re-import the mesh untransformed.
 */
function sanitizeMeshImport(v: unknown): MeshImportSettings {
  const d: MeshImportSettings = { loadFace: '-z', center: false, hiddenBodies: [] };
  if (v === null || typeof v !== 'object') return d;
  const m = v as Record<string, unknown>;
  return {
    loadFace: (LOAD_FACES as string[]).includes(m.loadFace as string)
      ? (m.loadFace as LoadFace)
      : d.loadFace,
    center: m.center === true,
    hiddenBodies: Array.isArray(m.hiddenBodies)
      ? m.hiddenBodies.filter(
          (i): i is number => typeof i === 'number' && Number.isInteger(i) && i >= 0 && i < 10000,
        )
      : d.hiddenBodies,
  };
}

function meshBoundsOf(mesh: TriangleMesh): [[number, number, number], [number, number, number]] {
  const p = mesh.positions;
  const min: [number, number, number] = [Infinity, Infinity, Infinity];
  const max: [number, number, number] = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < p.length; i += 3) {
    for (let a = 0; a < 3; a++) {
      const v = p[i + a];
      if (v < min[a]) min[a] = v;
      if (v > max[a]) max[a] = v;
    }
  }
  return [min, max];
}

/**
 * Re-derive the imported-mesh pipeline from the untransformed import. PINNED order:
 *  1. rotate the raw import so `loadFace` lands at z-min (exact 90° permutation).
 *  2. split into connected components (deterministic first-triangle order).
 *  3. visible = components whose index is NOT in hiddenBodies; out-of-range/unknown
 *     hidden indices match no component here (ignored) and are preserved in state.
 *  4. offset: when `center` and at least one body is visible, translate so the VISIBLE
 *     bounding box centers in x/y and its z-min sits at 0; otherwise zero. The SAME
 *     offset is applied to EVERY component (hidden included) so ghosts line up.
 *  5. merged = the visible (translated) components concatenated in component order;
 *     null when nothing is visible (everything hidden).
 * Component indices are stable across loadFace changes — the rotation is an exact
 * coordinate permutation, so welding (and therefore the split) is unaffected — hence
 * persisted hiddenBodies keeps hiding the same physical body after a face change.
 */
export function deriveImportedMesh(
  raw: TriangleMesh,
  s: MeshImportSettings,
): { bodies: TriangleMesh[]; merged: TriangleMesh | null } {
  const rot = loadFaceRotation(s.loadFace);
  const rotated = rotateMesh90(raw, rot.axis, rot.turns);
  const comps = splitComponents(rotated);
  const hidden = new Set(s.hiddenBodies);
  const isVisible = (i: number): boolean => !hidden.has(i);

  let dx = 0;
  let dy = 0;
  let dz = 0;
  if (s.center) {
    const min: [number, number, number] = [Infinity, Infinity, Infinity];
    const max: [number, number, number] = [-Infinity, -Infinity, -Infinity];
    let any = false;
    for (let i = 0; i < comps.length; i++) {
      if (!isVisible(i)) continue;
      any = true;
      const p = comps[i].positions;
      for (let j = 0; j < p.length; j += 3) {
        for (let a = 0; a < 3; a++) {
          const v = p[j + a];
          if (v < min[a]) min[a] = v;
          if (v > max[a]) max[a] = v;
        }
      }
    }
    if (any) {
      dx = -(min[0] + max[0]) / 2;
      dy = -(min[1] + max[1]) / 2;
      dz = -min[2];
    }
  }

  // Skip the copy when the offset is exactly zero (non-centering / already at origin):
  // translateMesh by 0 is a value-identical no-op, so comps can be reused directly.
  const bodies =
    dx !== 0 || dy !== 0 || dz !== 0 ? comps.map((c) => translateMesh(c, dx, dy, dz)) : comps;

  let total = 0;
  for (let i = 0; i < bodies.length; i++) if (isVisible(i)) total += bodies[i].positions.length;
  let merged: TriangleMesh | null = null;
  if (total > 0) {
    const positions = new Float32Array(total);
    let w = 0;
    for (let i = 0; i < bodies.length; i++) {
      if (!isVisible(i)) continue;
      positions.set(bodies[i].positions, w);
      w += bodies[i].positions.length;
    }
    merged = { positions };
  }
  return { bodies, merged };
}

const defaultChannelsUI: PlateChannelsUI = {
  enabled: false,
  source: 'fromCycle',
  refrigerantManual: null,
  mdotManual: 0.005,
  inletPressureManual: 2e5,
  inletQualityManual: 0.2,
  inlet: null,
  outlet: null,
  correlation: 'gungorWinterton',
};

const defaultPlate: PlateLabState = {
  mesh: null,
  channels: defaultChannelsUI,
  floodLevel: 0.5,
  floodVaporH: 0,
  meshImport: { loadFace: '-z', center: false, hiddenBodies: [] },
  rawImport: null,
  bodies: null,
  meshName: null,
  meshTriangles: 0,
  meshBounds: null,
  material: { name: 'Copper', k: 390 },
  hCoolant: 6000,
  TcoolantMode: 'fromCycle',
  TcoolantManual: 253.15, // -20 °C
  wettedMode: 'internalChannels',
  voxelSize: 1e-3,
  load: { sources: [{ x: 0.015, y: 0.015, w: 0.03, d: 0.03, power: 400, label: 'die' }] },
  result: null,
  running: false,
  progress: null,
  expectedMeshName: null,
};

export const useAppStore = create<AppStore>((set, get) => ({
  view: 'builder',
  setView: (v) => set({ view: v }),

  nodes: [],
  edges: [],
  selectedNodeId: null,
  onNodesChange: (changes) =>
    set({
      nodes: applyNodeChanges(changes, get().nodes),
      // only removals change the system being solved; position/selection don't
      ...(changes.some((c) => c.type === 'remove') ? { cycleStale: true } : {}),
    }),
  onEdgesChange: (changes) =>
    set({
      edges: applyEdgeChanges(changes, get().edges),
      ...(changes.some((c) => c.type === 'remove') ? { cycleStale: true } : {}),
    }),
  onConnect: (connection) => {
    const edge: PartEdge = {
      id: `e${connection.source}:${connection.sourceHandle ?? 'out'}-${connection.target}:${connection.targetHandle ?? 'in'}`,
      source: connection.source,
      target: connection.target,
      sourceHandle: connection.sourceHandle,
      targetHandle: connection.targetHandle,
    };
    // one edge per (source handle) and per (target handle): replace existing
    const edges = get().edges.filter(
      (e) =>
        !(e.source === edge.source && (e.sourceHandle ?? 'out') === (edge.sourceHandle ?? 'out')) &&
        !(e.target === edge.target && (e.targetHandle ?? 'in') === (edge.targetHandle ?? 'in')),
    );
    set({ edges: [...edges, edge], cycleStale: true });
  },
  addPart: (kind, position) => {
    const id = `${kind}-${nodeCounter++}`;
    const node: PartNode = {
      id,
      type: kind,
      position,
      data: defaultPartData(kind),
    };
    set({ nodes: [...get().nodes, node], selectedNodeId: id, cycleStale: true });
  },
  setEdgeLine: (edgeId, line) => {
    const edges = get().edges;
    const edge = edges.find((e) => e.id === edgeId);
    if (!edge) return; // e.g. a flushed write for a just-deleted tube
    const current = edge.data?.line;
    const unchanged =
      line === undefined
        ? current === undefined
        : current !== undefined &&
          current.length === line.length &&
          current.innerDiameter === line.innerDiameter &&
          current.bendCount === line.bendCount &&
          current.totalBendAngle === line.totalBendAngle &&
          current.heatGain === line.heatGain &&
          sameSegments(current.segments, line.segments);
    if (unchanged) return;
    set({
      edges: edges.map((e) => {
        if (e.id !== edgeId) return e;
        const data = { ...(e.data ?? {}) };
        if (line !== undefined) data.line = line;
        else delete data.line;
        return { ...e, data };
      }),
      cycleStale: true,
    });
  },
  updateNodeData: (id, patch) =>
    set({
      nodes: get().nodes.map((n) =>
        n.id === id ? { ...n, data: { ...n.data, ...patch } as PartData } : n,
      ),
      cycleStale: true,
    }),
  setSelectedNode: (id) => set({ selectedNodeId: id }),
  deleteNode: (id) =>
    set({
      nodes: get().nodes.filter((n) => n.id !== id),
      edges: get().edges.filter((e) => e.source !== id && e.target !== id),
      selectedNodeId: get().selectedNodeId === id ? null : get().selectedNodeId,
      cycleStale: true,
    }),
  clearGraph: () =>
    set({ nodes: [], edges: [], cycleResult: null, cycleStale: false, compileErrors: [] }),
  setGraph: (nodes, edges) => {
    advanceNodeCounter(nodes); // ids from loaded graphs must not collide with addPart
    set({ nodes, edges, cycleResult: null, cycleStale: false, compileErrors: [] });
  },

  workerStatus: 'booting',
  workerError: null,
  fluids: [],
  initEngine: async () => {
    try {
      const fluids = await getEngine().ready();
      set({ workerStatus: 'ready', fluids });
    } catch (err) {
      set({ workerStatus: 'error', workerError: err instanceof Error ? err.message : String(err) });
    }
  },
  cycleResult: null,
  cycleStale: false,
  cycleRunning: false,
  compileErrors: [],
  domes: {},
  ambient: { T: 298.15, relHumidity: 0.45 },
  setAmbient: (patch) =>
    set((s) => ({ ambient: { ...s.ambient, ...patch }, cycleStale: s.cycleResult !== null })),
  runCycle: async (opts) => {
    const { nodes, edges, ambient } = get();
    const { spec, errors } = compileGraph(nodes, edges);
    set({ compileErrors: errors });
    if (!spec) return;
    spec.ambient = { T: ambient.T, relHumidity: ambient.relHumidity };
    set({ cycleRunning: true, workerStatus: 'busy' });
    try {
      const result = await getEngine().runCycle(spec);
      // fetch saturation domes for P-h diagrams (cached)
      const domes = { ...get().domes };
      for (const loop of spec.loops) {
        if (!domes[loop.refrigerant]) {
          try {
            domes[loop.refrigerant] = await getEngine().dome(loop.refrigerant);
          } catch {
            // dome failure shouldn't kill the run; results view handles absence
          }
        }
      }
      set({
        cycleResult: result,
        domes,
        cycleStale: false,
        ...(opts?.stay ? {} : { view: 'results' }),
      });
    } catch (err) {
      set({
        cycleResult: {
          ok: false,
          loops: [],
          netCapacity: 0,
          systemCOP: 0,
          iterations: 0,
          residual: 0,
          warnings: [],
          error: err instanceof Error ? err.message : String(err),
        },
        // the error result was produced from the current graph — not stale
        cycleStale: false,
      });
    } finally {
      set({ cycleRunning: false, workerStatus: 'ready' });
    }
  },

  plate: defaultPlate,
  setPlate: (patch) => set({ plate: { ...get().plate, ...patch } }),
  setPlateMesh: (mesh, name) => {
    const p = get().plate;
    set({
      plate: {
        ...p,
        mesh,
        meshName: name,
        meshTriangles: mesh ? mesh.positions.length / 9 : 0,
        meshBounds: mesh ? meshBoundsOf(mesh) : null,
        result: null,
        // New (non-import) geometry: the previous import pipeline and its saved
        // transforms are meaningless, so drop them back to identity.
        rawImport: null,
        bodies: null,
        meshImport: { loadFace: '-z', center: false, hiddenBodies: [] },
        // importing the mesh the design file expected resolves the mismatch hint
        expectedMeshName:
          name !== null && name === p.expectedMeshName ? null : p.expectedMeshName,
      },
    });
  },
  importPlateMesh: (mesh, name) => {
    const p = get().plate;
    // Re-apply the saved transforms when this is the design's expected STL (or a
    // re-import of the current one); a genuinely different file starts from identity.
    const keep = name === p.expectedMeshName || name === p.meshName;
    const meshImport: MeshImportSettings = keep
      ? p.meshImport
      : { loadFace: '-z', center: false, hiddenBodies: [] };
    const { bodies, merged } = deriveImportedMesh(mesh, meshImport);
    set({
      plate: {
        ...p,
        meshImport,
        rawImport: mesh,
        bodies,
        // merged carries the same invariants setPlateMesh maintains; meshTriangles/
        // meshBounds come from the MERGED mesh (0/null when everything is hidden).
        mesh: merged,
        meshName: name,
        meshTriangles: merged ? merged.positions.length / 9 : 0,
        meshBounds: merged ? meshBoundsOf(merged) : null,
        result: null,
        expectedMeshName: name === p.expectedMeshName ? null : p.expectedMeshName,
      },
    });
  },
  setMeshImport: (patch) => {
    const p = get().plate;
    const meshImport = sanitizeMeshImport({ ...p.meshImport, ...patch });
    if (!p.rawImport) {
      // No geometry to transform yet: keep the patch so it applies at the next import.
      set({ plate: { ...p, meshImport } });
      return;
    }
    const { bodies, merged } = deriveImportedMesh(p.rawImport, meshImport);
    set({
      plate: {
        ...p,
        meshImport,
        bodies,
        mesh: merged,
        meshTriangles: merged ? merged.positions.length / 9 : 0,
        meshBounds: merged ? meshBoundsOf(merged) : null,
        // the merged solve mesh changed — any prior result no longer matches it
        result: null,
      },
    });
  },
  runPlate: async () => {
    const s = get();
    const p = s.plate;
    if (!p.mesh) return;
    set({ plate: { ...p, running: true, progress: { pct: null, note: 'starting' } } });
    try {
      const result = await getEngine().runPlate(
        {
          mesh: p.mesh,
          voxelSize: p.voxelSize,
          material: p.material,
          hCoolant: p.hCoolant,
          Tcoolant: s.effectiveTcoolant(),
          wettedMode: p.wettedMode,
          floodLevel: p.floodLevel, // consumed by floodedPool only (guarded until E4/P2)
          floodVaporH: p.floodVaporH, // floodedPool only; 0 = adiabatic vapor space
          load: p.load,
          channels: s.effectiveChannelSpec() ?? undefined,
          flooded: s.effectiveFloodedSpec() ?? undefined,
        },
        (pct, note) => set({ plate: { ...get().plate, progress: { pct, note } } }),
      );
      set({ plate: { ...get().plate, result, running: false, progress: null } });
    } catch (err) {
      set({
        plate: {
          ...get().plate,
          running: false,
          progress: null,
          result: {
            ok: false,
            grid: { nx: 0, ny: 0, nz: 0, dx: 0, origin: [0, 0, 0] },
            solid: new Uint8Array(0),
            T: new Float32Array(0),
            Tmax: NaN,
            TmaxLocation: [0, 0, 0],
            TbaseAvg: NaN,
            Rjc: NaN,
            totalPower: 0,
            wettedArea: 0,
            energyBalance: { Qin: 0, Qout: 0, relError: NaN },
            iterations: 0,
            residual: NaN,
            warnings: [],
            error: err instanceof Error ? err.message : String(err),
          },
        },
      });
    }
  },
  effectiveTcoolant: () => {
    const s = get();
    if (s.plate.TcoolantMode === 'fromCycle') {
      const lowLoop = s.cycleResult?.ok ? s.cycleResult.loops[0] : undefined;
      if (lowLoop) return lowLoop.Te;
    }
    return s.plate.TcoolantManual;
  },
  totalLoad: () => get().plate.load.sources.reduce((acc, r) => acc + r.power, 0),

  effectiveChannelSpec: () => {
    const s = get();
    // floodedPool replaces the E1 per-channel march entirely (E4/P2) — never
    // both at once, even if the channels UI is still enabled from a mode switch.
    if (s.plate.wettedMode === 'floodedPool') return null;
    const ui = s.plate.channels;
    if (!ui.enabled || !ui.inlet || !ui.outlet) return null;
    if (ui.source === 'fromCycle') {
      const loop = s.cycleResult?.ok ? s.cycleResult.loops[0] : undefined;
      if (!loop) return null;
      const p4 = loop.statePoints.find((sp) => sp.id === '4');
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
    const comp = s.nodes.find((n) => n.data.kind === 'compressor');
    const refrigerant =
      ui.refrigerantManual ?? ((comp?.data as { refrigerant?: string } | undefined)?.refrigerant ?? null);
    if (!refrigerant || !(ui.mdotManual > 0) || !(ui.inletPressureManual > 0)) return null;
    return {
      refrigerant,
      mdotTotal: ui.mdotManual,
      inletPressure: ui.inletPressureManual,
      inletEnthalpy: 0, // worker resolves from inletQuality via the sat table
      inletQuality: Math.min(1, Math.max(0, ui.inletQualityManual)),
      inlet: ui.inlet,
      outlet: ui.outlet,
      correlation: ui.correlation,
    };
  },

  effectiveFloodedSpec: () => {
    const s = get();
    if (s.plate.wettedMode !== 'floodedPool') return null;
    const ui = s.plate.channels;
    if (ui.source === 'fromCycle') {
      const loop = s.cycleResult?.ok ? s.cycleResult.loops[0] : undefined;
      if (!loop) return null;
      const spec: FloodedPoolSpec = { refrigerant: loop.refrigerant, pressure: loop.Pe };
      // E4/P3 M2: level-from-charge inverse inputs — fromCycle ONLY (manual has no
      // cycle charge inventory to invert against, so M1 user-set level always wins
      // there). The commanded charge comes from THE COMPRESSOR OF loops[0] — its node
      // id IS the loop id (compile pins loop.id = comp.id), so in a cascade the charge
      // is inverted against ITS OWN circuit's inventory/ṁ, never a sibling's (Gate-P3
      // adversarial finding: the old first-node rule cross-wired hermetic circuits).
      // Also needs the loop's forward charge inventory (the external subtrahend).
      const comp = s.nodes.find((n) => n.id === loop.loopId && n.data.kind === 'compressor');
      const chargeG = (comp?.data as { refrigerantCharge?: number } | undefined)?.refrigerantCharge;
      if (typeof chargeG === 'number' && chargeG > 0 && loop.charge) {
        const externalInventoryKg = loop.charge.items
          .filter((it) => it.segment !== 'evaporator')
          .reduce((sum, it) => sum + it.mass, 0);
        spec.chargeInverse = {
          commandedKg: chargeG / 1000,
          externalInventoryKg,
          mdotTotal: loop.massFlow,
        };
      }
      return spec;
    }
    // Manual: same refrigerant fallback as effectiveChannelSpec (UI value, else
    // the first graph compressor's refrigerant); channels.enabled is deliberately
    // NOT checked — flooded mode needs the pool source regardless of the E1 toggle.
    const comp = s.nodes.find((n) => n.data.kind === 'compressor');
    const refrigerant =
      ui.refrigerantManual ?? ((comp?.data as { refrigerant?: string } | undefined)?.refrigerant ?? null);
    const pressure = ui.inletPressureManual;
    if (!refrigerant || refrigerant.length === 0 || !Number.isFinite(pressure) || !(pressure > 0)) {
      return null;
    }
    return { refrigerant, pressure };
  },

  applyPlateToLoop: () => {
    const s = get();
    const ch = s.plate.result?.channels;
    if (!ch) return { ok: false, reason: 'No per-channel plate result to apply — run the plate sim with channels enabled.' };
    const plates = s.nodes.filter((n) => n.data.kind === 'coldplate');
    if (plates.length !== 1) {
      return {
        ok: false,
        reason:
          plates.length === 0
            ? 'The graph has no cold-plate part to receive the plate results.'
            : 'Multiple cold-plate parts in the graph — apply the values manually.',
      };
    }
    // Apply scope (user decision 2026-07-05): duty Q + evapDP ONLY. Unlink
    // from the load-map mirror so the applied duty is not overwritten.
    s.updateNodeData(plates[0].id, { Q: ch.duty, evapDP: ch.totalDP, linkedToPlateLab: false });
    return { ok: true };
  },

  serializeDesign: () => {
    const s = get();
    const ws = useWorkshopStore.getState();
    return JSON.stringify(
      {
        // v5 (E4/P1) adds plate.floodLevel + plate.meshImport + wettedMode 'floodedPool';
        // loaders accept 1–5 (v4 added LineSpec.segments; v3 added plate.channels).
        version: 5,
        app: 'cryo-studio',
        nodes: s.nodes,
        edges: s.edges,
        ambient: s.ambient,
        workshop: { transforms: ws.transforms, routes: ws.routes },
        plate: {
          material: s.plate.material,
          hCoolant: s.plate.hCoolant,
          TcoolantMode: s.plate.TcoolantMode,
          TcoolantManual: s.plate.TcoolantManual,
          wettedMode: s.plate.wettedMode,
          floodLevel: s.plate.floodLevel, // v5 (E4) — floodedPool liquid level fraction
          // v5 amendment (E4/P2) — vapor-space h; canonical form of 0 is ABSENT (keeps
          // every pre-P2 v5 fixture byte-identical; JSON.stringify elides undefined).
          floodVaporH: s.plate.floodVaporH > 0 ? s.plate.floodVaporH : undefined,
          voxelSize: s.plate.voxelSize,
          load: s.plate.load,
          meshName: s.plate.meshName, // mesh geometry itself is not serialized in v1
          meshImport: s.plate.meshImport, // v5 (E4) — import transform params, sanitized on load
          channels: s.plate.channels, // v3 (E1) — sanitized on load
        },
      },
      // Only mediumFlowCapacity may legitimately be Infinity (fixed-T reservoir);
      // key-scoping keeps user text that happens to say "Infinity" intact.
      (k, v: unknown) =>
        k === 'mediumFlowCapacity' && v === Number.POSITIVE_INFINITY ? 'Infinity' : v,
      2,
    );
  },
  loadDesign: (json) => {
    try {
      const data = JSON.parse(json, (k, v: unknown) =>
        k === 'mediumFlowCapacity' && v === 'Infinity' ? Number.POSITIVE_INFINITY : v,
      ) as Record<string, unknown>;
      if (data?.app !== 'cryo-studio' && data?.app !== 'cryobench' || !Array.isArray(data.nodes) || !Array.isArray(data.edges)) {
        return { ok: false, error: 'Not a Cryo Studio design file' };
      }
      // validate + normalize every node; an unknown kind rejects the whole file
      const nodes: PartNode[] = [];
      for (let i = 0; i < data.nodes.length; i++) {
        const res = sanitizeNode(data.nodes[i], i);
        if ('error' in res) return { ok: false, error: res.error };
        nodes.push(res.node);
      }
      // drop edges that don't reference existing nodes (dangling) silently;
      // sanitize any routed-line spec riding on edge.data (v2)
      const ids = new Set(nodes.map((n) => n.id));
      const edges = (data.edges as unknown[])
        .filter((e): e is PartEdge => isEdgeLike(e) && ids.has(e.source) && ids.has(e.target))
        .map(sanitizeEdgeLine);
      // keep node id counter ahead of loaded ids
      advanceNodeCounter(nodes);

      // workshop section: v2 files carry { transforms, routes } (sanitized:
      // finite vectors, known gauge ids, orphans dropped); v1 files have none,
      // so the workshop state resets and regenerates through syncToGraph.
      const workshop = sanitizeWorkshop(
        data.workshop,
        ids,
        new Set(edges.map((e) => e.id)),
      );

      const plateIn: Record<string, unknown> =
        data.plate !== null && typeof data.plate === 'object' && !Array.isArray(data.plate)
          ? (data.plate as Record<string, unknown>)
          : {};
      const platePatch: Record<string, unknown> = {};
      for (const key of PLATE_FILE_KEYS) {
        if (key in plateIn) platePatch[key] = plateIn[key];
      }
      // v3 (E1): channels UI state — sanitized field-by-field, never trusted.
      if ('channels' in plateIn) {
        platePatch.channels = sanitizeChannelsUI(plateIn.channels);
      }
      // v5 (E4): mesh-import transform params — sanitized field-by-field, never trusted.
      if ('meshImport' in plateIn) {
        platePatch.meshImport = sanitizeMeshImport(plateIn.meshImport);
      }
      // v5 (E4): floodLevel is adopted only as a finite number (native-parity — the native
      // reader isFinite-gates it; a malformed value would poison state and re-serialize).
      if (
        'floodLevel' in platePatch &&
        !(typeof platePatch.floodLevel === 'number' && Number.isFinite(platePatch.floodLevel))
      ) {
        delete platePatch.floodLevel;
      }
      // v5 amendment (E4/P2): floodVaporH — UNLIKE floodLevel, always set: valid (finite,
      // ≥ 0) value adopted, absent/invalid ⇒ 0. Absence is the CANONICAL serialized form of
      // 0 (adiabatic vapor space), not a pre-schema file; keep-session would silently
      // override an adiabatic design with stale session state (native adoption mirrors).
      platePatch.floodVaporH =
        typeof platePatch.floodVaporH === 'number' &&
        Number.isFinite(platePatch.floodVaporH) &&
        platePatch.floodVaporH >= 0
          ? platePatch.floodVaporH
          : 0;
      const fileMeshName = typeof plateIn.meshName === 'string' ? plateIn.meshName : null;
      // ambient (v2.1+): finite plausible values or keep the current setting
      const ambIn =
        data.ambient !== null && typeof data.ambient === 'object' && !Array.isArray(data.ambient)
          ? (data.ambient as Record<string, unknown>)
          : {};
      const curAmb = get().ambient;
      const ambient = {
        T:
          typeof ambIn.T === 'number' && Number.isFinite(ambIn.T) && ambIn.T > 200 && ambIn.T < 350
            ? ambIn.T
            : curAmb.T,
        relHumidity:
          typeof ambIn.relHumidity === 'number' &&
          ambIn.relHumidity >= 0 &&
          ambIn.relHumidity <= 1
            ? ambIn.relHumidity
            : curAmb.relHumidity,
      };

      const cur = get().plate;
      // Live import pipeline (E4/P1): when the file's meshImport differs from the session's
      // AND an import is live, re-derive from rawImport with the adopted settings — a stale
      // derivation would show a bodies list and solve mesh that contradict the Geometry
      // card. Geometry itself stays session state; a name mismatch still gets the hint.
      const fileImport = platePatch.meshImport as MeshImportSettings | undefined;
      const importChanged =
        fileImport !== undefined && JSON.stringify(fileImport) !== JSON.stringify(cur.meshImport);
      const derived =
        importChanged && cur.rawImport ? deriveImportedMesh(cur.rawImport, fileImport) : null;
      set({
        nodes,
        edges,
        ambient,
        cycleResult: null,
        cycleStale: false,
        compileErrors: [],
        selectedNodeId: null,
        plate: {
          ...cur,
          ...(platePatch as Partial<PlateLabState>),
          // The mesh is session state (geometry is not serialized): keep name,
          // triangle count and bounds pinned to the CURRENT (re-derived when the
          // import settings changed) mesh; surface the file's meshName as a hint.
          mesh: derived ? derived.merged : cur.mesh,
          meshName: cur.meshName,
          meshTriangles: derived
            ? derived.merged
              ? derived.merged.positions.length / 9
              : 0
            : cur.meshTriangles,
          meshBounds: derived
            ? derived.merged
              ? meshBoundsOf(derived.merged)
              : null
            : cur.meshBounds,
          bodies: derived ? derived.bodies : cur.bodies,
          result: null,
          expectedMeshName:
            fileMeshName !== null && fileMeshName !== cur.meshName ? fileMeshName : null,
        },
      });
      useWorkshopStore.setState({
        transforms: workshop.transforms,
        routes: workshop.routes,
        selected: null,
      });
      return { ok: true };
    } catch (err) {
      return { ok: false, error: err instanceof Error ? err.message : String(err) };
    }
  },
}));

export { PART_LABELS };
