/**
 * Swept tube mesh (PLAN-v2 §3.2, §3.3).
 *
 * Renders a routed tube as a THREE.TubeGeometry sweep of the route curve, plus
 * a red overlay tube on any arc whose fillet radius had to be clamped below the
 * gauge minimum (a min-bend violation). Geometry is rebuilt IMPERATIVELY: on a
 * drag frame the parent calls `rebuild(routeGeometry, { dragging: true })` (via
 * the forwarded ref) to swap in a fresh sweep without a React render.
 *
 * BVH throttling during drag: the visible sweep (mesh.geometry) always swaps
 * every drag frame for smooth visual feedback, but recomputing the
 * three-mesh-bvh boundsTree is comparatively expensive and picking accuracy
 * during an active drag is not load-bearing (nothing needs to raycast against
 * a tube mid-drag). So while `dragging` is true the boundsTree recompute is
 * throttled to at most once per DRAG_BVH_THROTTLE_MS; the drag-end call (props
 * update via `useEffect`, i.e. `dragging` unset) always recomputes immediately
 * so picking is exact once the drag settles. Non-drag rebuilds (initial mount,
 * gauge change, part move re-route) are never throttled.
 *
 * Sweep params (§3.2): TubeGeometry(curve, ceil(length/od)·2 clamped [16,400],
 * od/2, 12 radial segments).
 *
 * Strict SI: meters.
 */
import {
  forwardRef,
  useEffect,
  useImperativeHandle,
  useMemo,
  useRef,
  useState,
} from 'react';
import {
  CurvePath,
  Mesh,
  TubeGeometry,
  Vector3,
} from 'three';
import { useFrame, type ThreeEvent } from '@react-three/fiber';
import { ArcCurve3 } from './ArcCurve3';
import type { RouteGeometry } from './routeMath';
import { cssColor } from '../parts/procedural/materials';
import {
  makeFlowPaint,
  makeTubeAlertMaterials,
  makeTubeMaterial,
  type FlowPaint,
} from '../materials';
import type { LoopTempRange, SegmentLive } from '../bindings/liveValues';
import {
  disposeGeometryWithTree,
  installAcceleratedRaycast,
  refreshBoundsTree,
  replaceGeometryWithTree,
} from '../picking/bvh';

/** Radial segments around the tube cross-section (§3.2). */
const RADIAL_SEGMENTS = 12;
/** Tubular-segment clamp along the sweep (§3.2). */
const MIN_TUBULAR = 16;
const MAX_TUBULAR = 400;
/** Emissive intensity for the selected-state highlight (matches part meshes). */
const SELECTED_EMISSIVE_INTENSITY = 0.5;
/**
 * Minimum interval between boundsTree recomputes while `dragging` (ms). The
 * visible sweep still swaps every frame; only the picking BVH is throttled.
 */
const DRAG_BVH_THROTTLE_MS = 150;

/**
 * Flow-animation scroll gain: texture-units of gradient offset per (kg/s · s).
 * The scroll speed is proportional to refrigerant mass flow (§2.6), so a
 * higher-flow line visibly moves faster. Tuned so a typical 10–50 g/s line
 * scrolls at a readable ~0.5–2.5 texture-repeats/s (the gradient tiles once per
 * tube, so this reads as refrigerant moving along the run). Capped per frame in
 * the scroll step so a huge flow can't alias.
 */
const FLOW_SCROLL_GAIN = 50;
/** Max gradient offset advanced in a single frame (anti-alias clamp). */
const MAX_FLOW_STEP = 0.25;

export interface RebuildOptions {
  /** True for a per-frame drag update — throttles the BVH recompute (see file header). */
  dragging?: boolean;
}

export interface TubeMeshHandle {
  /** Swap in a freshly-built sweep for `geometry` (drag frame — no React render). */
  rebuild(geometry: RouteGeometry, options?: RebuildOptions): void;
}

export interface TubeMeshProps {
  /** The routed geometry to sweep (initial + on prop change). */
  geometry: RouteGeometry;
  /** Tube outside diameter, m (sweep radius = od/2). */
  od: number;
  /** True while this tube is the current selection (emissive highlight). */
  selected?: boolean;
  /**
   * Live segment values from the solved cycle (PLAN-v2 §2.6). When present the
   * tube is painted with a temperature gradient (tStart→tEnd) and animates flow
   * (scroll speed ∝ massFlow). Absent (no solve, or this edge isn't on a solved
   * loop) → the neutral copper material.
   */
  live?: SegmentLive;
  /** Colormap normalization range for this segment's loop, K (§2.6). */
  range?: LoopTempRange;
  /** Stale solve → desaturate the paint toward gray (§2.6). */
  stale?: boolean;
  /**
   * v2.1 collision detection: the tube passes through a part or another tube.
   * Overrides live/base paint with the shared danger (violation) material so
   * the offending run reads instantly on the bench.
   */
  collided?: boolean;
  /** Click handler — selects the tube (TubesLayer wires selection + picking). */
  onClick?: (e: ThreeEvent<MouseEvent>) => void;
  /** Double-click handler — inserts a waypoint at the nearest segment (§3.3). */
  onDoubleClick?: (e: ThreeEvent<MouseEvent>) => void;
}

/** Tubular-segment count for a curve of given developed length (§3.2). */
function tubularSegments(developedLength: number, od: number): number {
  const raw = Math.ceil(developedLength / Math.max(od, 1e-6)) * 2;
  return Math.min(MAX_TUBULAR, Math.max(MIN_TUBULAR, raw));
}

/** The ArcCurve3 sub-curves of clamped (not-ok) bends, in route order. */
function violationArcs(geometry: RouteGeometry): ArcCurve3[] {
  const arcs = geometry.curve.curves.filter((c): c is ArcCurve3 => c instanceof ArcCurve3);
  // Arcs appear in the same order as bends; a bend produces an arc only when its
  // radius is > 0 (a near-180° degenerate collapses to a kink with no arc).
  const out: ArcCurve3[] = [];
  let ai = 0;
  for (const b of geometry.bends) {
    if (b.radius <= 0) continue; // no arc emitted for this bend
    const arc = arcs[ai++];
    if (arc && !b.ok) out.push(arc);
  }
  return out;
}

/** Build the main sweep TubeGeometry for a route. */
function buildSweep(geometry: RouteGeometry, od: number): TubeGeometry {
  const segs = tubularSegments(geometry.developedLength, od);
  return new TubeGeometry(geometry.curve, segs, od / 2, RADIAL_SEGMENTS, false);
}

/** Build the red overlay sweep spanning only the violating arcs (or null if none). */
function buildViolationSweep(geometry: RouteGeometry, od: number): TubeGeometry | null {
  const arcs = violationArcs(geometry);
  if (arcs.length === 0) return null;
  const path = new CurvePath<Vector3>();
  for (const a of arcs) path.add(a);
  // Slightly fatter so the red band reads clearly over the base tube.
  const radius = (od / 2) * 1.12;
  const segs = Math.min(MAX_TUBULAR, Math.max(MIN_TUBULAR, arcs.length * 8));
  return new TubeGeometry(path, segs, radius, RADIAL_SEGMENTS, false);
}

/**
 * TubeMesh — the swept tube + violation overlay. Exposes an imperative
 * `rebuild` so drag frames re-sweep without re-rendering React.
 */
export const TubeMesh = forwardRef<TubeMeshHandle, TubeMeshProps>(function TubeMesh(
  { geometry, od, selected, live, range, stale, collided, onClick, onDoubleClick },
  ref,
) {
  const meshRef = useRef<Mesh>(null);
  const violationMeshRef = useRef<Mesh>(null);
  // The geometries currently mounted, tracked here (not read off the mesh refs)
  // so unmount disposal never touches a possibly-stale ref in cleanup.
  const baseGeomRef = useRef<TubeGeometry | null>(null);
  const violGeomRef = useRef<TubeGeometry | null>(null);
  // A single reusable empty geometry the violation mesh parks on whenever there
  // are no violations, so drag frames don't allocate + dispose a throwaway
  // TubeGeometry every frame (the overlay is empty the vast majority of the
  // time). Created lazily on the first violation→none transition, disposed on
  // unmount. Kept out of `violGeomRef` (which tracks only real sweeps to
  // dispose) so it survives across transitions.
  const emptyViolGeomRef = useRef<TubeGeometry | null>(null);

  // Materials are stable across rebuilds and all come from the material factory
  // (materials/index.ts — the TSL/WebGPU seam), never `new`'d here. Collision
  // paint and the min-bend overlay are deliberately distinct instances: only
  // the whole-tube role participates in active-material selection policy.
  const baseMat = useMemo(
    () => makeTubeMaterial({ color: cssColor('--accent-2', '#b08d57'), metalness: 0.7, roughness: 0.3 }),
    [],
  );
  const { collision: collisionMat, violationOverlay: violationMat } = useMemo(
    () => makeTubeAlertMaterials(),
    [],
  );

  // Selection-highlight emissive colors, resolved from the theme once (the theme
  // is fixed after load — no runtime switch). Resolving these via `cssColor`
  // (`getComputedStyle`) in the render body every frame would force a style
  // recalc on the drag hot path; memoizing matches the `useMemo(() => cssColor
  // (...), [])` convention used for the base color above. Read-only sources —
  // copied into the active material's own emissive Color, never mutated.
  const selectedEmissive = useMemo(() => cssColor('--accent', '#53d7f0'), []);
  const clearedEmissive = useMemo(() => cssColor('--bg', '#000000'), []);

  // Live temperature/flow paint (PLAN-v2 §2.6) — a FlowPaint owns a gradient
  // texture scrolled per frame (below) and re-pointed when live values change.
  // Lazily created when a solve first paints this tube; the gradient texture +
  // material are minted by the factory (materials/index.ts — the TSL seam),
  // never here. `bumpFlow` forces one re-render whenever the paint is created or
  // dropped so the JSX `material=` prop below reflects the active material (R3F
  // re-applies that prop each render, so it must be render-derived — the copper
  // base shows for the single frame between a solve arriving and this effect
  // creating the paint, then the bump swaps it in).
  const flowRef = useRef<FlowPaint | null>(null);
  const [, bumpFlow] = useState(0);
  const tMin = range?.tMin ?? NaN;
  const tMax = range?.tMax ?? NaN;
  const isStale = stale ?? false;
  // Create / re-point / drop the flow paint from the live values. Kept in a ref
  // (not a memo) so its GPU texture is disposed deterministically here + on
  // unmount. `bumpFlow` only fires on a create/drop transition — not on a
  // gradient re-point — so a re-solve doesn't churn React.
  useEffect(() => {
    if (live) {
      if (!flowRef.current) {
        flowRef.current = makeFlowPaint({
          tStart: live.tStart,
          tEnd: live.tEnd,
          tMin,
          tMax,
          stale: isStale,
        });
        bumpFlow((v) => v + 1);
      } else {
        flowRef.current.setGradient(live.tStart, live.tEnd, tMin, tMax, isStale);
      }
    } else if (flowRef.current) {
      flowRef.current.dispose();
      flowRef.current = null;
      bumpFlow((v) => v + 1);
    }
  }, [live, tMin, tMax, isStale]);

  // Scroll the flow gradient each frame, speed ∝ mass flow (§2.6). Transient:
  // mutates the texture offset only — no React render, no store write (§2.7).
  useFrame((_state, dt) => {
    const flow = flowRef.current;
    if (!flow || !live) return;
    const step = Math.min(MAX_FLOW_STEP, Math.abs(live.massFlow) * FLOW_SCROLL_GAIN * dt);
    if (step > 0) flow.advance(step);
  });

  // The material actually shown: collision danger paint trumps everything,
  // else flow paint when live, else copper base. Derived in render so
  // R3F's per-render `material=` reconciliation stays consistent.
  const activeMat = collided
    ? collisionMat
    : live && flowRef.current
      ? flowRef.current.material
      : baseMat;
  // Collision paint retains the factory's authored danger emissive. For the
  // ordinary base/flow roles, selection owns emissive exactly as before —
  // recolor the active material's own emissive in place from the memoized
  // theme colors (no per-render `getComputedStyle`/allocation).
  if (!collided) {
    activeMat.emissive.copy(selected ? selectedEmissive : clearedEmissive);
    activeMat.emissiveIntensity = selected ? SELECTED_EMISSIVE_INTENSITY : 0;
  }

  // Wall-clock time (ms) of the last boundsTree recompute, so drag-frame
  // rebuilds can throttle it (see file header). `null` forces the next call to
  // recompute unconditionally (first mount / any non-drag rebuild resets it).
  const lastBvhAt = useRef<number | null>(null);

  // Imperative sweep swap: build the new geometry, then dispose the old
  // geometry and any tree it already owns. Used both by prop-driven effects and
  // by the parent's per-frame drag rebuild. Held in a ref whose closure is kept
  // fresh (so `od` stays current) without changing the imperative handle.
  //
  // The visible sweep always swaps every call — smooth drag feedback never
  // regresses. Only the boundsTree recompute (expensive; picking-only) is
  // throttled, and only while `dragging` is true: at most once per
  // DRAG_BVH_THROTTLE_MS. A non-drag call (mount, gauge change, re-route,
  // drag-end via the props useEffect) always recomputes immediately and resets
  // the throttle clock, so picking is exact as soon as the drag settles.
  const applyGeometry = useRef<(g: RouteGeometry, options?: RebuildOptions) => void>(() => {});
  applyGeometry.current = (g: RouteGeometry, options?: RebuildOptions) => {
    const mesh = meshRef.current;
    if (!mesh) return;
    installAcceleratedRaycast();
    const next = buildSweep(g, od);
    const now = performance.now();
    const throttling = options?.dragging === true;
    const dueForBvh =
      !throttling || lastBvhAt.current === null || now - lastBvhAt.current >= DRAG_BVH_THROTTLE_MS;
    if (dueForBvh) {
      refreshBoundsTree(next);
      lastBvhAt.current = now;
    }
    // `dueForBvh` describes only the new geometry. The previous geometry may
    // own a tree from an earlier due frame, so replacement is always tree-aware.
    replaceGeometryWithTree(mesh, baseGeomRef, next);

    const vMesh = violationMeshRef.current;
    if (vMesh) {
      const built = buildViolationSweep(g, od);
      const vPrev = violGeomRef.current;
      if (built) {
        vMesh.geometry = built;
        vMesh.visible = true;
        violGeomRef.current = built;
        if (vPrev) vPrev.dispose();
      } else {
        // No violations (the common case): hide the overlay without churning a
        // fresh empty TubeGeometry every drag frame. Only when a real sweep was
        // previously mounted do we swap the mesh onto the shared empty geometry
        // and release that sweep; with no prior sweep the mesh keeps its inert
        // placeholder and nothing is allocated.
        vMesh.visible = false;
        if (vPrev) {
          if (!emptyViolGeomRef.current) emptyViolGeomRef.current = new TubeGeometry();
          vMesh.geometry = emptyViolGeomRef.current;
          violGeomRef.current = null;
          vPrev.dispose();
        }
      }
    }
  };

  useImperativeHandle(
    ref,
    (): TubeMeshHandle => ({
      rebuild: (g, options) => applyGeometry.current(g, options),
    }),
    [],
  );

  // Rebuild whenever the route geometry or gauge changes via props. Never
  // throttled — this is the drag-end / mount / re-route path.
  useEffect(() => {
    applyGeometry.current(geometry);
  }, [geometry, od]);

  // Dispose geometries + materials on unmount. Geometries are read from the
  // refs this component owns (baseGeomRef/violGeomRef), never off the mesh refs,
  // so the cleanup is stable.
  useEffect(() => {
    const base = baseMat;
    const collision = collisionMat;
    const viol = violationMat;
    const baseGeom = baseGeomRef;
    const violGeom = violGeomRef;
    const emptyViolGeom = emptyViolGeomRef;
    const flow = flowRef;
    return () => {
      disposeGeometryWithTree(baseGeom.current);
      if (violGeom.current) violGeom.current.dispose();
      if (emptyViolGeom.current) emptyViolGeom.current.dispose();
      base.dispose();
      collision.dispose();
      viol.dispose();
      if (flow.current) {
        flow.current.dispose();
        flow.current = null;
      }
    };
  }, [baseMat, collisionMat, violationMat]);

  return (
    <group>
      <mesh
        ref={meshRef}
        material={activeMat}
        onClick={onClick}
        onDoubleClick={onDoubleClick}
        castShadow={false}
        receiveShadow={false}
      >
        {/* Placeholder geometry replaced on mount by applyGeometry. */}
        <bufferGeometry />
      </mesh>
      <mesh ref={violationMeshRef} material={violationMat} visible={false} raycast={() => null}>
        <bufferGeometry />
      </mesh>
    </group>
  );
});
