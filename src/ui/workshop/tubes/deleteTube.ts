/**
 * Delete a tube = delete its graph edge (PLAN-v2 §3.3 / ARCHITECTURE-v2 §4.3).
 *
 * The graph store owns WHAT exists, so tube deletion goes through the same
 * removal path the 2D builder uses (`appStore.onEdgesChange` with a 'remove'
 * change — marks the cycle stale). The workshop route is pruned by
 * `syncToGraph` via WorkshopView's subscription; the selection is cleared here
 * as well so the flow works even without a mounted view (tests). Any pending
 * debounced writeback for the edge is cancelled first — a LineSpec write for a
 * deleted edge must never fire (or be flushed) later.
 *
 * Kept out of TubesLayer.tsx (R3F) so it is unit-testable in plain node.
 */
import { useAppStore } from '../../../store/appStore';
import { useWorkshopStore } from '../../../store/workshopStore';
import type { RouteWriteback } from './writeback';

/** Remove the edge behind a tube. Returns false when the edge doesn't exist. */
export function deleteTubeEdge(edgeId: string, writeback?: RouteWriteback): boolean {
  const app = useAppStore.getState();
  if (!app.edges.some((e) => e.id === edgeId)) return false;
  writeback?.cancel(edgeId);
  app.onEdgesChange([{ type: 'remove', id: edgeId }]);
  const ws = useWorkshopStore.getState();
  if (ws.selected !== null && ws.selected.id === edgeId) ws.select(null);
  return true;
}
