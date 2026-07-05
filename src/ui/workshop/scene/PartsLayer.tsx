/**
 * PartsLayer (PLAN-v2 §2.1/§2.5) — projects the graph store's nodes into the
 * 3D bench as PartGizmo instances.
 *
 *   - WHAT exists comes from appStore (`nodes`); WHERE it sits comes from
 *     workshopStore (`transforms`, seeded by syncToGraph). This split is the
 *     single-source-of-truth contract from §2.2: the workshop never invents
 *     parts, only places the ones the graph already has.
 *   - Clicking a part selects it in BOTH stores: appStore.setSelectedNode(id)
 *     drives the reused Inspector in the right dock, and workshopStore.select
 *     records the 3D selection kind. Mirroring keeps the two views agreed on
 *     the selected node (§2.5).
 *   - Per-frame drag updates never reach this layer: PartGizmo mutates a
 *     controlled matrix in place and only commits to the store on drag end
 *     (§2.7). This component therefore re-renders at most once per completed
 *     drag (the transform commit), not per animation frame.
 */
import { useCallback } from 'react';
import { useAppStore } from '../../../store/appStore';
import { useWorkshopStore } from '../../../store/workshopStore';
import PartGizmo from './PartGizmo';
import { useLiveBinding } from '../bindings/useLiveBinding';

export default function PartsLayer() {
  const nodes = useAppStore((s) => s.nodes);
  const selectedNodeId = useAppStore((s) => s.selectedNodeId);
  const setSelectedNode = useAppStore((s) => s.setSelectedNode);
  const transforms = useWorkshopStore((s) => s.transforms);
  const select = useWorkshopStore((s) => s.select);

  // Live physics binding (§2.6): per-part tint temperature + its loop's
  // colormap range + stale flag. Recomputes only on graph/solve change.
  const live = useLiveBinding();

  // Select in both stores at once: Inspector reads appStore.selectedNodeId,
  // the 3D scene reads workshopStore.selected — mirror to keep them in step.
  const onSelect = useCallback(
    (nodeId: string) => {
      setSelectedNode(nodeId);
      select({ kind: 'part', id: nodeId });
    },
    [setSelectedNode, select],
  );

  return (
    <>
      {nodes.map((n) => {
        const transform = transforms[n.id];
        // Until syncToGraph has seeded a transform for a freshly added node we
        // simply skip it (it appears next frame once the sub-store catches up);
        // rendering at [0,0,0] would flash a part at the bench origin.
        if (transform === undefined) return null;
        const tint = live.tintFor(n.id, n.data.kind);
        const range = live.rangeFor(n.id);
        return (
          <PartGizmo
            key={n.id}
            nodeId={n.id}
            kind={n.data.kind}
            transform={transform}
            selected={selectedNodeId === n.id}
            tint={tint}
            tintMin={range?.tMin}
            tintMax={range?.tMax}
            stale={live.stale}
            onSelect={onSelect}
          />
        );
      })}
    </>
  );
}
