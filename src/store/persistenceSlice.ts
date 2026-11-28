import type { AppStoreGet, AppStoreSet, PersistenceSlice } from './appStoreTypes';
import type { NodeIdAllocator } from './graphActions';
import { parseDesignFile, serializeDesignFile } from './designFile';
import { planDesignAdoption } from './designAdoption';
import { analyzeDesignForFreeze } from './freezeGuard';
import { emptyFreezeGuard, selectSaveFreezeBlock } from './freezeGuardSelectors';
import { useWorkshopStore } from './workshopStore';

export function createPersistenceSlice(
  set: AppStoreSet,
  get: AppStoreGet,
  nodeIds: NodeIdAllocator,
): PersistenceSlice {
  return {
    freezeGuard: emptyFreezeGuard(),
    serializeDesign: () => {
      const state = get();
      // E17 W1: the store refuses on its own, so a caller that bypasses the Save button is refused.
      const refusal = selectSaveFreezeBlock(state.freezeGuard);
      if (refusal !== null) throw new Error(refusal);
      const workshop = useWorkshopStore.getState();
      return serializeDesignFile({
        nodes: state.nodes,
        edges: state.edges,
        ambient: state.ambient,
        workshop: { transforms: workshop.transforms, routes: workshop.routes },
        plate: state.plate,
      });
    },
    loadDesign: (json) => {
      const parsed = parseDesignFile(json);
      if (!parsed.ok) return parsed;
      const planned = (() => {
        try {
          return {
            ok: true as const,
            plan: planDesignAdoption(parsed.design, {
              ambient: get().ambient,
              plate: get().plate,
            }),
          };
        } catch (error) {
          return {
            ok: false as const,
            error: error instanceof Error ? error.message : String(error),
          };
        }
      })();
      if (!planned.ok) return planned;
      const { plan } = planned;
      // E17 W1: computed from the file alone (never from the session), and replaces both sides.
      const freezeGuard = analyzeDesignForFreeze(json);
      // Commits deliberately sit outside the planning error boundary. Zustand
      // installs state before notifying listeners, so a listener exception can
      // occur after mutation; propagating it avoids reporting a clean rejected
      // load after one or both stores have already adopted the design.
      const state = get();
      nodeIds.observe(plan.observedNodes);
      set({
        ...plan.appPatch,
        freezeGuard,
        cycleInputRevision: state.cycleInputRevision + 1,
        plateInputRevision: state.plateInputRevision + 1,
      });
      useWorkshopStore.setState(plan.workshopPatch);
      return { ok: true };
    },
  };
}
