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
  // E8/α (D-E8-8): ihsBlock is a MODELED optional — a loaded design's absence must CLEAR a stale
  // slab from the prior state (the spread above only overwrites when the key is present). Assigning
  // the parsed value (present or undefined) makes load authoritative both ways.
  withPersistedValues.ihsBlock = design.plate.values.ihsBlock;
  // D-V4-2: maxTotalCells is likewise a MODELED optional — a loaded design's absence must CLEAR a
  // stale override (load is authoritative both ways, like ihsBlock above).
  withPersistedValues.maxTotalCells = design.plate.values.maxTotalCells;
  // D-V4-7: maxSolidCells is a MODELED optional too — same clear-stale rule (load authoritative).
  withPersistedValues.maxSolidCells = design.plate.values.maxSolidCells;
  // E12β (D-E12-3): the jet array is a MODELED optional as well, and the clear-stale rule matters
  // here as much as it does for the slab — a design without a jet block must not inherit the
  // previous session's array onto a different plate, where its footprint means something else
  // entirely (or nothing at all). Load is authoritative both ways.
  withPersistedValues.jet = design.plate.values.jet;
  // E9/α (D-E9-7): the opaque transient block rides through a load→save so a native → web → native
  // trip is content-preserving. Load-authoritative both ways (absent CLEARS a stale block), the
  // ihsBlock rule — it is a sibling of `values` on ParsedPlateSection, not a modeled patch field.
  withPersistedValues.transientRaw = design.plate.transientRaw;
  withPersistedValues.discretizationRaw = design.plate.discretizationRaw;
  // E13 (D-E13-19): the three native-only blocks ride the same way — siblings of `values`, so the
  // spread cannot carry them; each explicit assignment is load-authoritative both ways (a design
  // without the key CLEARS a stale block — bodies are plate GEOMETRY and must never inherit onto a
  // different plate).
  withPersistedValues.sourceBodiesRaw = design.plate.sourceBodiesRaw;
  withPersistedValues.interfacesRaw = design.plate.interfacesRaw;
  withPersistedValues.loopRaw = design.plate.loopRaw;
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
