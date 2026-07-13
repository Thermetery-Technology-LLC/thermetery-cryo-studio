/** Pure planning of a successful parsed-design adoption into current session state. */
import type { SystemResult } from '../engine/types';
import type { PartEdge, PartNode } from './graphTypes';
import type { AmbientState, ParsedDesign } from './designFile';
import {
  adoptPersistedPlateMesh,
  type PlateMeshTransitionState,
} from './plateMeshState';
import type { PlateChannelsUI } from './plateInput';
import type { WorkshopFileSection } from './workshopState';

export interface DesignLoadContext<TPlate extends PlateMeshTransitionState> {
  ambient: AmbientState;
  plate: TPlate;
}

export interface DesignAdoptionAppPatch<TPlate extends PlateMeshTransitionState> {
  nodes: PartNode[];
  edges: PartEdge[];
  ambient: AmbientState;
  plate: TPlate;
  cycleResult: SystemResult | null;
  cycleStale: false;
  compileErrors: [];
  selectedNodeId: null;
}

export interface DesignAdoptionPlan<TPlate extends PlateMeshTransitionState> {
  appPatch: DesignAdoptionAppPatch<TPlate>;
  workshopPatch: WorkshopFileSection & { selected: null; pendingPort: null };
  observedNodes: readonly PartNode[];
}

export function planDesignAdoption<TPlate extends PlateMeshTransitionState>(
  design: ParsedDesign,
  current: DesignLoadContext<TPlate>,
): DesignAdoptionPlan<TPlate> {
  const withPersistedValues = {
    ...current.plate,
    ...design.plate.values,
  } as TPlate;
  if (design.plate.channels.present) {
    withPersistedValues.channels = design.plate.channels.value as PlateChannelsUI;
  }
  const plate = adoptPersistedPlateMesh(
    withPersistedValues,
    design.plate.meshImport,
    design.plate.meshName,
  ) as TPlate;

  return {
    appPatch: {
      nodes: design.nodes,
      edges: design.edges,
      ambient: {
        T: design.ambientPatch.T ?? current.ambient.T,
        relHumidity: design.ambientPatch.relHumidity ?? current.ambient.relHumidity,
      },
      plate,
      cycleResult: null,
      cycleStale: false,
      compileErrors: [],
      selectedNodeId: null,
    },
    workshopPatch: {
      transforms: design.workshop.transforms,
      routes: design.workshop.routes,
      selected: null,
      pendingPort: null,
    },
    observedNodes: design.nodes,
  };
}
