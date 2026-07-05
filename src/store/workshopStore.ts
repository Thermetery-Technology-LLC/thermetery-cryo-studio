/**
 * Workshop 3D sub-store (contract — see PLAN-v2 §2.2). Part transforms on the
 * bench, tube routes, and workshop selection. Strict SI: meters, radians.
 *
 * The graph store (appStore) stays the single source of truth for WHAT exists
 * (nodes/edges); this store only knows WHERE things sit in 3D. WorkshopView
 * installs a `useAppStore.subscribe` on mount and calls `syncToGraph` so that
 * deleted parts/edges are pruned and new ones get deterministic defaults.
 * Persistence rides in the design file as `workshop: { transforms, routes }`
 * (design-file version 2, handled by appStore.serializeDesign/loadDesign).
 */
import { create } from 'zustand';
import type { PartEdge, PartNode } from './graphTypes';
import { DEFAULT_GAUGE_ID, gaugeById } from '../ui/workshop/tubes/gauges';

export interface PartTransform {
  /** Bench-space position of the part origin, m. */
  position: [number, number, number];
  /** Rotation about the vertical (Y) axis, rad. */
  rotationY: number;
}

export interface TubeRoute {
  /** INTERIOR waypoints, m; endpoints always derive from the port poses. */
  waypoints: [number, number, number][];
  /** Tube gauge id — must be a known id from src/ui/workshop/tubes/gauges.ts. */
  gaugeId: string;
  /** True while the route is auto-generated (regenerated on part move). */
  autoRouted: boolean;
}

/**
 * One detected tube collision (v2.1 — tubes/collision.ts). `kind: 'part'` ⇒
 * otherId is a node id the tube passes through; `kind: 'tube'` ⇒ otherId is the
 * other edge id (each tube of a colliding pair carries its own entry, so
 * per-tube paint is a set lookup).
 */
export interface TubeCollision {
  edgeId: string;
  kind: 'part' | 'tube';
  otherId: string;
}

export interface WorkshopStore {
  transforms: Record<string, PartTransform>;
  routes: Record<string, TubeRoute>;
  selected: { kind: 'part' | 'tube' | 'waypoint'; id: string; waypointIndex?: number } | null;
  /** Current tube collisions (recomputed by routeSync after every re-route pass). */
  collisions: TubeCollision[];
  setTransform(nodeId: string, t: PartTransform): void;
  setRoute(edgeId: string, r: TubeRoute): void;
  select(sel: WorkshopStore['selected']): void;
  /** Replace the collision list; no-ops (no store churn) when structurally unchanged. */
  setCollisions(next: TubeCollision[]): void;
  /** Seed defaults for new node/edge ids (bench-grid auto-placement), prune orphans. */
  syncToGraph(nodes: PartNode[], edges: PartEdge[]): void;
}

// ---------------------------------------------------------------------------
// Bench-grid auto-placement
// ---------------------------------------------------------------------------

/** Grid spacing between auto-placed parts, m. */
export const BENCH_GRID_SPACING = 0.6;
/** Cells per bench row before wrapping to the next row (deeper on the bench). */
const BENCH_GRID_COLS = 5;

/** Center of bench-grid cell `index` (row-major scan, centered on x). */
function benchCell(index: number): [number, number, number] {
  const col = index % BENCH_GRID_COLS;
  const row = Math.floor(index / BENCH_GRID_COLS);
  return [(col - (BENCH_GRID_COLS - 1) / 2) * BENCH_GRID_SPACING, 0, row * BENCH_GRID_SPACING];
}

function occupies(t: PartTransform, cell: [number, number, number]): boolean {
  const dx = t.position[0] - cell[0];
  const dz = t.position[2] - cell[2];
  return Math.hypot(dx, dz) < BENCH_GRID_SPACING / 2;
}

/** First free bench-grid cell given the transforms already placed. */
function nextFreeCell(placed: PartTransform[]): [number, number, number] {
  for (let i = 0; ; i++) {
    const cell = benchCell(i);
    if (!placed.some((t) => occupies(t, cell))) return cell;
  }
}

function defaultRouteSeed(): TubeRoute {
  return { waypoints: [], gaugeId: DEFAULT_GAUGE_ID, autoRouted: true };
}

// ---------------------------------------------------------------------------
// Store
// ---------------------------------------------------------------------------

/** Canonical key for structural equality of collision lists. */
function collisionKey(c: TubeCollision): string {
  return `${c.edgeId}|${c.kind}|${c.otherId}`;
}

function collisionsEqual(a: TubeCollision[], b: TubeCollision[]): boolean {
  if (a.length !== b.length) return false;
  const ka = a.map(collisionKey).sort();
  const kb = b.map(collisionKey).sort();
  return ka.every((k, i) => k === kb[i]);
}

export const useWorkshopStore = create<WorkshopStore>((set, get) => ({
  transforms: {},
  routes: {},
  selected: null,
  collisions: [],

  setTransform: (nodeId, t) => set({ transforms: { ...get().transforms, [nodeId]: t } }),
  setRoute: (edgeId, r) => set({ routes: { ...get().routes, [edgeId]: r } }),
  select: (sel) => set({ selected: sel }),
  // Structural no-op guard: routeSync calls this after every pass; an
  // unchanged list must not create new state (it would re-trigger effects
  // that depend on the store and loop).
  setCollisions: (next) => {
    if (!collisionsEqual(get().collisions, next)) set({ collisions: next });
  },

  syncToGraph: (nodes, edges) => {
    const s = get();
    const nodeIds = new Set(nodes.map((n) => n.id));
    const edgeIds = new Set(edges.map((e) => e.id));
    let changed = false;

    // prune orphan transforms, keep the rest
    const transforms: Record<string, PartTransform> = {};
    for (const [id, t] of Object.entries(s.transforms)) {
      if (nodeIds.has(id)) transforms[id] = t;
      else changed = true;
    }
    // seed new parts onto free bench-grid cells (deterministic: node order)
    const placed = Object.values(transforms);
    for (const n of nodes) {
      if (transforms[n.id] !== undefined) continue;
      const t: PartTransform = { position: nextFreeCell(placed), rotationY: 0 };
      transforms[n.id] = t;
      placed.push(t);
      changed = true;
    }

    // prune orphan routes, seed new edges
    const routes: Record<string, TubeRoute> = {};
    for (const [id, r] of Object.entries(s.routes)) {
      if (edgeIds.has(id)) routes[id] = r;
      else changed = true;
    }
    for (const e of edges) {
      if (routes[e.id] === undefined) {
        routes[e.id] = defaultRouteSeed();
        changed = true;
      }
    }

    // a selection that points at a pruned part/tube is cleared
    let selected = s.selected;
    if (selected !== null) {
      const alive = selected.kind === 'part' ? nodeIds.has(selected.id) : edgeIds.has(selected.id);
      if (!alive) {
        selected = null;
        changed = true;
      }
    }

    if (changed) set({ transforms, routes, selected });
  },
}));

// ---------------------------------------------------------------------------
// Design-file (de)serialization helpers — used by appStore (contract)
// ---------------------------------------------------------------------------

/** Shape of the `workshop` section of a version-2 design file. */
export interface WorkshopFileSection {
  transforms: Record<string, PartTransform>;
  routes: Record<string, TubeRoute>;
}

function isVec3(v: unknown): v is [number, number, number] {
  return (
    Array.isArray(v) &&
    v.length === 3 &&
    v.every((c) => typeof c === 'number' && Number.isFinite(c))
  );
}

/**
 * Validate + normalize the `workshop` section of a design file. Anything
 * malformed is dropped (it regenerates through syncToGraph): non-finite
 * vectors, unknown gauge ids, transforms for missing nodes, orphan routes.
 * v1 files (no workshop section) yield the empty section.
 */
export function sanitizeWorkshop(
  raw: unknown,
  nodeIds: ReadonlySet<string>,
  edgeIds: ReadonlySet<string>,
): WorkshopFileSection {
  const out: WorkshopFileSection = { transforms: {}, routes: {} };
  if (typeof raw !== 'object' || raw === null) return out;
  const w = raw as { transforms?: unknown; routes?: unknown };

  if (typeof w.transforms === 'object' && w.transforms !== null) {
    for (const [id, rawT] of Object.entries(w.transforms as Record<string, unknown>)) {
      if (!nodeIds.has(id)) continue; // orphan transform
      const t = rawT as { position?: unknown; rotationY?: unknown } | null;
      if (typeof t !== 'object' || t === null) continue;
      if (!isVec3(t.position)) continue;
      if (typeof t.rotationY !== 'number' || !Number.isFinite(t.rotationY)) continue;
      out.transforms[id] = {
        position: [t.position[0], t.position[1], t.position[2]],
        rotationY: t.rotationY,
      };
    }
  }

  if (typeof w.routes === 'object' && w.routes !== null) {
    for (const [id, rawR] of Object.entries(w.routes as Record<string, unknown>)) {
      if (!edgeIds.has(id)) continue; // orphan route
      const r = rawR as { waypoints?: unknown; gaugeId?: unknown; autoRouted?: unknown } | null;
      if (typeof r !== 'object' || r === null) continue;
      if (typeof r.gaugeId !== 'string' || gaugeById(r.gaugeId) === undefined) continue;
      if (!Array.isArray(r.waypoints) || !r.waypoints.every(isVec3)) continue;
      const waypoints = (r.waypoints as [number, number, number][]).map(
        (p): [number, number, number] => [p[0], p[1], p[2]],
      );
      out.routes[id] = {
        waypoints,
        gaugeId: r.gaugeId,
        // missing/invalid flag: treat hand-authored waypoints as manual routes
        autoRouted: typeof r.autoRouted === 'boolean' ? r.autoRouted : waypoints.length === 0,
      };
    }
  }

  return out;
}
