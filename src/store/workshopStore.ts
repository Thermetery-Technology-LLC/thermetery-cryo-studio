/**
 * Workshop 3D sub-store (contract — see PLAN-v2 §2.2). Part transforms on the
 * bench, tube routes, and workshop selection. Strict SI: meters, radians.
 *
 * The graph store (appStore) stays the single source of truth for WHAT exists
 * (nodes/edges); this store only knows WHERE things sit in 3D. WorkshopView
 * installs a `useAppStore.subscribe` on mount and calls `syncToGraph` so that
 * deleted parts/edges are pruned and new ones get deterministic defaults.
 * Persistence rides in the design file as `workshop: { transforms, routes }`
 * (introduced in v2; current v5 parsing/commit is owned by the pure design modules and
 * app-store persistence slice).
 */
import { create } from 'zustand';
import type { PartEdge, PartNode } from './graphTypes';
import { DEFAULT_GAUGE_ID } from '../domain/workshop/gauges';
import type {
  PartTransform,
  PendingPort,
  TubeRoute,
  WorkshopSelection,
} from './workshopState';

export type {
  PartTransform,
  PendingPort,
  TubeRoute,
  WorkshopFileSection,
  WorkshopSelection,
} from './workshopState';
export { sanitizeWorkshop } from './workshopState';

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
  selected: WorkshopSelection | null;
  /** Transient output-first port connection latch. */
  pendingPort: PendingPort | null;
  /** Current tube collisions (recomputed by routeSync after every re-route pass). */
  collisions: TubeCollision[];
  setTransform(nodeId: string, t: PartTransform): void;
  setRoute(edgeId: string, r: TubeRoute): void;
  select(sel: WorkshopStore['selected']): void;
  setPendingPort(pending: PendingPort | null): void;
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
  pendingPort: null,
  collisions: [],

  setTransform: (nodeId, t) => set({ transforms: { ...get().transforms, [nodeId]: t } }),
  setRoute: (edgeId, r) => set({ routes: { ...get().routes, [edgeId]: r } }),
  select: (sel) => set({ selected: sel }),
  setPendingPort: (pendingPort) => set({ pendingPort }),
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

    // A pending port belongs to one exact graph identity. Cancel it on every graph sync so a
    // design replacement (including one that reuses node ids) can never complete a stale latch.
    let pendingPort = s.pendingPort;
    if (pendingPort !== null) {
      pendingPort = null;
      changed = true;
    }

    if (changed) set({ transforms, routes, selected, pendingPort });
  },
}));
