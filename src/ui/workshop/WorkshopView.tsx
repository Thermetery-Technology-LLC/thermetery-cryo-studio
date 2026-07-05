/**
 * 3D workshop view: R3F canvas hosting the editable bench scene + a right dock
 * that reuses the builder's store-driven Inspector (PLAN-v2 §2.5).
 *
 * Editing wiring (PLAN-v2 §2.2 / §2.5 / §2.7):
 *   - On mount we install a `useAppStore.subscribe` that calls
 *     workshopStore.syncToGraph whenever the graph's nodes/edges change, so new
 *     parts get bench-grid placement and deleted parts/edges are pruned. We
 *     also sync once immediately for the graph that already exists at mount.
 *   - Parts render through PartsLayer/PartGizmo; selecting one mirrors into
 *     appStore.selectedNodeId (drives the Inspector) and workshopStore.selected.
 *   - Escape or a click on empty canvas deselects; Delete removes the selected
 *     part via appStore.deleteNode. Keyboard handlers ignore typing in the
 *     Inspector's inputs so editing a field doesn't delete the part.
 *
 * NOTE (contractIssue): PLAN-v2 §2.2 assigns the syncToGraph subscription to
 * "WorkshopView on mount"; the contracts agent left it as a placeholder here,
 * so this file installs it. It also uses the plain `subscribe(listener)` form
 * with a manual [nodes, edges] identity guard because appStore is not wired
 * with zustand's `subscribeWithSelector` middleware (contract file — not
 * edited), so the selector form of `subscribe` is unavailable.
 */
import { Suspense, useEffect, useMemo, type ComponentProps } from 'react';
import { Canvas } from '@react-three/fiber';
import { useAppStore } from '../../store/appStore';
import { useWorkshopStore } from '../../store/workshopStore';
import Inspector from '../builder/Inspector';
import '../builder/builder.css';
import WorkshopScene from './scene/WorkshopScene';
import PartsLayer from './scene/PartsLayer';
import TubesLayer from './scene/TubesLayer';
import CameraRig from './scene/CameraRig';
import { getRendererPreference, makeWorkshopGL } from './renderer';
import { installAcceleratedRaycast } from './picking/bvh';
import { createRouteWriteback } from './tubes/writeback';
import { TubeInspector } from './tubes/TubeInspector';
import HudPanel from './hud/HudPanel';
import './workshop.css';

function cssColor(name: string, fallback: string): string {
  const v = getComputedStyle(document.documentElement).getPropertyValue(name).trim();
  return v !== '' ? v : fallback;
}

/** True when the event target is a form control (don't hijack its keys). */
function isEditingTarget(target: EventTarget | null): boolean {
  const el = target as HTMLElement | null;
  if (el === null) return false;
  const tag = el.tagName;
  return tag === 'INPUT' || tag === 'SELECT' || tag === 'TEXTAREA' || el.isContentEditable;
}

export default function WorkshopView() {
  // Read once per mount: the scene background does not need to react live to
  // a theme change, matching PlateLab's viewport (see Viewport3D.tsx).
  const bg = useMemo(() => cssColor('--bg', '#0b0f14'), []);

  // Resolve the workshopRenderer preference (?renderer= / localStorage, default
  // 'webgl') once per mount and build the matching R3F gl factory. The webgpu
  // path is async and self-falls-back to WebGL — see renderer.ts. Bound once so
  // toggling the flag takes effect on remount, not mid-session.
  //
  // The cast narrows makeWorkshopGL's declared union return
  // (`Renderer | Promise<Renderer>`) to the exact `gl` prop type the Canvas
  // accepts. R3F accepts both a sync `(props) => Renderer` and an async
  // `(props) => Promise<Renderer>` factory at runtime, but its GLProps type
  // doesn't admit a factory whose return is the *union* of the two, and
  // renderer.ts redeclares DefaultGLProps locally (OffscreenCanvas identity
  // clash) rather than importing fiber's. See contractIssues — the proper fix
  // lives in renderer.ts (§2.7 owner); this keeps the workshop wiring green.
  type CanvasGL = ComponentProps<typeof Canvas>['gl'];
  const gl = useMemo(
    () => makeWorkshopGL(getRendererPreference()) as unknown as CanvasGL,
    [],
  );

  // One debounced route→engine writeback for the whole view (tube layer +
  // inspector + HUD share it), bound to the stable setEdgeLine action.
  // Install the accelerated-raycast patch once for tube picking.
  const writeback = useMemo(
    () => createRouteWriteback(useAppStore.getState().setEdgeLine),
    [],
  );
  useEffect(() => {
    installAcceleratedRaycast();
    return () => {
      // FLUSH (never drop) pending debounced writes on unmount: a route
      // commit inside the 300 ms window must still reach edge.data.line, or
      // the engine keeps a stale LineSpec with no stale flag while the stored
      // route (and the serialized design) carry the new geometry. setEdgeLine
      // no-ops for edges deleted in the meantime. dispose() afterwards is
      // pure timer hygiene — flush already drained the queue.
      writeback.flush();
      writeback.dispose();
    };
  }, [writeback]);

  // Dock switches between the part Inspector and the TubeInspector by the
  // workshop selection kind (§2.5): a tube/waypoint selection shows tube info.
  const selectedKind = useWorkshopStore((s) => s.selected?.kind);
  const showTube = selectedKind === 'tube' || selectedKind === 'waypoint';

  // Keep the workshop sub-store in step with the graph store. PLAN-v2 §2.2:
  // subscribe on mount, sync once for the current graph, unsubscribe on unmount.
  useEffect(() => {
    const sync = () => {
      const { nodes, edges } = useAppStore.getState();
      useWorkshopStore.getState().syncToGraph(nodes, edges);
    };
    sync(); // seed transforms/routes for whatever already exists
    let prevNodes = useAppStore.getState().nodes;
    let prevEdges = useAppStore.getState().edges;
    const unsub = useAppStore.subscribe((state) => {
      // Manual shallow guard on [nodes, edges] — only their identity changing
      // means the graph's shape changed (position/selection edits reuse arrays
      // only when nothing structural moved). appStore lacks subscribeWithSelector.
      if (state.nodes === prevNodes && state.edges === prevEdges) return;
      prevNodes = state.nodes;
      prevEdges = state.edges;
      useWorkshopStore.getState().syncToGraph(state.nodes, state.edges);
    });
    return unsub;
  }, []);

  // Deselect (Escape) / delete selected part (Delete/Backspace) — but never
  // while a field in the Inspector has focus.
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (isEditingTarget(e.target)) return;
      if (e.key === 'Escape') {
        useAppStore.getState().setSelectedNode(null);
        useWorkshopStore.getState().select(null);
      } else if (e.key === 'Delete' || e.key === 'Backspace') {
        const id = useAppStore.getState().selectedNodeId;
        if (id !== null) {
          e.preventDefault();
          useAppStore.getState().deleteNode(id); // clears selectedNodeId; syncToGraph prunes the rest
          useWorkshopStore.getState().select(null);
        }
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, []);

  // Click on empty canvas (no part hit) deselects. R3F fires onPointerMissed
  // for pointer events that didn't intersect any mesh with a handler.
  const deselect = () => {
    useAppStore.getState().setSelectedNode(null);
    useWorkshopStore.getState().select(null);
  };

  return (
    <div className="workshop">
      <div className="workshop-canvas-wrap">
        <Canvas
          className="workshop-canvas"
          gl={gl}
          dpr={[1, 2]}
          shadows={false}
          onPointerMissed={deselect}
        >
          <color attach="background" args={[bg]} />
          <Suspense fallback={null}>
            <CameraRig />
            <WorkshopScene />
            <PartsLayer />
            <TubesLayer writeback={writeback} />
          </Suspense>
        </Canvas>
        <HudPanel writeback={writeback} />
      </div>

      <div className="workshop-dock" aria-label="Inspector">
        {showTube ? <TubeInspector writeback={writeback} /> : <Inspector />}
      </div>
    </div>
  );
}
