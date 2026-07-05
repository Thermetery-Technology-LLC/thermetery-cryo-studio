/**
 * PartGizmo (PLAN-v2 §2.5, §2.7) — one part rendered on the bench with a drei
 * PivotControls handle for bench-plane (XZ) translation + Y rotation.
 *
 * TRANSIENT-UPDATE RULE (PLAN-v2 §2.7): dragging must NOT trigger a React
 * re-render per animation frame. We achieve that with a *controlled matrix*:
 *   - `matrixRef` is a THREE.Matrix4 seeded from the store transform.
 *   - PivotControls runs with `autoTransform={false}` and `matrix={matrixRef}`,
 *     so its internal group's matrix IS our ref (its own useFrame assigns
 *     `group.matrix = matrix` every frame — the part visual is a child of that
 *     group, so it follows for free).
 *   - `onDrag` mutates `matrixRef` IN PLACE (`.copy(localMatrix)`) — no `set()`,
 *     no `useState`, no store write — so nothing re-renders; drei's own
 *     `invalidate()` schedules the redraw.
 *   - Only `onDragEnd` decomposes the matrix and COMMITS to workshopStore via
 *     `setTransform`. That single store write is the one React render per drag.
 * The store transform flowing back in (or a load/sync) re-seeds `matrixRef`
 * through the effect below, so external moves stay authoritative between drags.
 *
 * Selection: pointer-down on the part body selects it (mirrored into appStore +
 * workshopStore by the parent PartsLayer via `onSelect`). Only the selected
 * part shows its gizmo, so idle parts stay click-through-cheap.
 */
import { useEffect, useMemo, useRef } from 'react';
import type { ThreeEvent } from '@react-three/fiber';
import { Matrix4 } from 'three';
import { PivotControls } from '@react-three/drei/web/pivotControls';
import type { PartKind } from '../../../store/graphTypes';
import { useWorkshopStore, type PartTransform } from '../../../store/workshopStore';
import { partVisual } from '../parts/registry';
import { matrixFromTransform, transformFromMatrix } from './gizmoTransform';

export interface PartGizmoProps {
  nodeId: string;
  kind: PartKind;
  transform: PartTransform;
  selected: boolean;
  /** Live tint temperature for the part body, K (§2.6). NaN/undefined ⇒ base color. */
  tint?: number;
  /** Colormap range for the tint, K. */
  tintMin?: number;
  tintMax?: number;
  /** Stale solve → desaturate the tint. */
  stale?: boolean;
  /** Select this part (parent mirrors to appStore.setSelectedNode + workshopStore.select). */
  onSelect: (nodeId: string) => void;
}

// Bench-plane editing: X and Z arrows/plane-slider + Y rotator only (the drei
// Y-rotator renders when activeAxes = [true, _, true]). Scaling is meaningless
// for a physical part, so it's disabled.
const ACTIVE_AXES: [boolean, boolean, boolean] = [true, false, true];

export default function PartGizmo({
  nodeId,
  kind,
  transform,
  selected,
  tint,
  tintMin,
  tintMax,
  stale,
  onSelect,
}: PartGizmoProps) {
  const setTransform = useWorkshopStore((s) => s.setTransform);
  const Visual = partVisual(kind).Component;
  const paint = { tint, tintMin, tintMax, stale };

  // Controlled matrix handed to PivotControls. Seeded from the store transform
  // and kept in sync with it *between* drags (never written to by React during
  // a drag — see the transient-update rule above).
  const matrixRef = useRef<Matrix4>(null);
  if (matrixRef.current === null) matrixRef.current = matrixFromTransform(transform);

  // The part's original bench height — the plane-drag constraint. Read from the
  // current transform on every render so an external Y edit is respected, but
  // captured per drag through a ref so onDragEnd sees a stable value.
  const benchYRef = useRef(transform.position[1]);
  const rotYRef = useRef(transform.rotationY);
  benchYRef.current = transform.position[1];
  rotYRef.current = transform.rotationY;

  // Re-seed the controlled matrix whenever the store transform changes from the
  // outside (design load, syncToGraph auto-placement, another view). During a
  // drag PivotControls owns matrixRef, but this only fires on committed store
  // values, which already match what the drag produced — so it's idempotent.
  useEffect(() => {
    if (matrixRef.current) matrixFromTransform(transform, matrixRef.current);
  }, [transform]);

  const handlers = useMemo(
    () => ({
      // Live drag: mutate the controlled matrix in place. NO store write, NO
      // React state → zero re-renders per frame (PLAN-v2 §2.7).
      onDrag: (local: Matrix4) => {
        matrixRef.current?.copy(local);
      },
      // Commit once, on release: snap to bench-plane invariants and write the
      // store. This is the only place a drag touches React/zustand.
      onDragEnd: () => {
        if (!matrixRef.current) return;
        const next = transformFromMatrix(matrixRef.current, benchYRef.current, rotYRef.current);
        setTransform(nodeId, next);
      },
    }),
    [nodeId, setTransform],
  );

  const selectOnDown = (e: ThreeEvent<PointerEvent>) => {
    e.stopPropagation();
    if (!selected) onSelect(nodeId);
  };

  if (!selected) {
    // Idle: no gizmo. Position the part directly from the store transform.
    return (
      <group
        position={transform.position}
        rotation={[0, transform.rotationY, 0]}
        onPointerDown={selectOnDown}
      >
        <Visual selected={false} {...paint} />
      </group>
    );
  }

  // Selected: wrap in the pivot handle. The inner group carries NO position /
  // rotation — PivotControls owns the pose via its controlled matrix, so the
  // part follows the handle. autoTransform=false keeps drags off the React path
  // (see file header). depthTest off so the handle shows through the part body.
  return (
    <PivotControls
      matrix={matrixRef.current}
      autoTransform={false}
      activeAxes={ACTIVE_AXES}
      disableScaling
      depthTest={false}
      lineWidth={2.5}
      scale={0.5}
      onDrag={handlers.onDrag}
      onDragEnd={handlers.onDragEnd}
    >
      <group onPointerDown={selectOnDown}>
        <Visual selected {...paint} />
      </group>
    </PivotControls>
  );
}
