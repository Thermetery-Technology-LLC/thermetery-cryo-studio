import type { PlateSimResult } from '../engine/types';
import { getEngine } from '../engine/worker/client';
import { selectPlateChannelCycleContext } from '../domain/graph/plateChannelContext';
import { plateDesignPresets } from '../domain/plate/designPresets';
import { canonicalHeatSources } from '../domain/plate/loadMap';
import type { AppStoreGet, AppStoreSet, PlateLabState, PlateSlice } from './appStoreTypes';
import { finishEngineJob, ownsEngineJob, startEngineJob } from './engineCoordinator';
import {
  defaultPlateChannelsUI,
  derivePlateInput,
  selectEffectiveBathSpec,
  selectEffectiveChannelSpec,
  selectEffectiveFloodedSpec,
  selectEffectiveTcoolant,
  selectTotalLoad,
} from './plateInput';
import {
  defaultMeshImportSettings,
  importPlateMeshState,
  replacePlateMesh,
  updatePlateMeshImport,
} from './plateMeshState';

export function defaultPlateLabState(): PlateLabState {
  return {
    mesh: null,
    channels: defaultPlateChannelsUI(),
    floodLevel: 0.5,
    floodVaporH: 0,
    meshImport: defaultMeshImportSettings(),
    rawImport: null,
    bodies: null,
    meshName: null,
    meshTriangles: 0,
    meshBounds: null,
    material: { name: 'Copper', k: 390 },
    hCoolant: 6000,
    TcoolantMode: 'fromCycle',
    TcoolantManual: 253.15,
    wettedMode: 'internalChannels',
    voxelSize: 1e-3,
    load: {
      sources: [{ x: 0.015, y: 0.015, w: 0.03, d: 0.03, power: 400, label: 'die' }],
    },
    result: null,
    resultPresentationProvenance: null,
    running: false,
    progress: null,
    expectedMeshName: null,
  };
}

function errorResult(message: string): PlateSimResult {
  return {
    ok: false,
    grid: { nx: 0, ny: 0, nz: 0, dx: 0, origin: [0, 0, 0] },
    solid: new Uint8Array(0),
    T: new Float32Array(0),
    Tmax: NaN,
    TmaxLocation: [0, 0, 0],
    TbaseAvg: NaN,
    Rjc: NaN,
    totalPower: 0,
    wettedArea: 0,
    energyBalance: { Qin: 0, Qout: 0, relError: NaN },
    iterations: 0,
    residual: NaN,
    warnings: [],
    error: message,
  };
}

export function createPlateSlice(set: AppStoreSet, get: AppStoreGet): PlateSlice {
  return {
    plate: defaultPlateLabState(),
    plateInputRevision: 0,
    setPlate: (patch) => {
      const state = get();
      set({
        plate: { ...state.plate, ...patch },
        plateInputRevision: state.plateInputRevision + 1,
      });
    },
    applyLoadSources: (sources) => {
      const state = get();
      const canonical = canonicalHeatSources(sources);
      state.setPlate({ load: { sources: canonical } });
      const linkedNode = state.nodes.find(
        (node) => node.data.kind === 'coldplate' && node.data.linkedToPlateLab === true,
      );
      if (linkedNode) {
        state.updateNodeData(linkedNode.id, {
          Q: canonical.reduce((total, source) => total + source.power, 0),
        });
      }
    },
    setPlateMesh: (mesh, name) => {
      const state = get();
      set({
        plate: replacePlateMesh(state.plate, mesh, name),
        plateInputRevision: state.plateInputRevision + 1,
      });
    },
    loadPlateDesignPreset: (id) => {
      const preset = plateDesignPresets.find((p) => p.id === id);
      if (!preset) return;
      const state = get();
      // Seed the mesh (clears the stale result like setPlateMesh), then the plate config +
      // channels-UI bath keys the store re-derives the runtime BathSpec from (δ.0). Absent bath
      // keys keep their current values; the preset sets every bath key so the design is runnable.
      const withMesh = replacePlateMesh(state.plate, preset.buildMesh(), preset.meshName);
      set({
        plate: {
          ...withMesh,
          material: preset.material,
          wettedMode: preset.wettedMode,
          load: preset.load,
          channels: {
            ...withMesh.channels,
            bathFamily: preset.bath.family,
            bathFluid: preset.bath.fluid,
            bathPressure: preset.bath.pressure,
            bathTemp: preset.bath.bathTemp,
            bathPouredBasis: preset.bath.pouredBasis,
            bathPouredValue: preset.bath.pouredValue,
            bathSeal: preset.bath.seal,
          },
        },
        plateInputRevision: state.plateInputRevision + 1,
      });
    },
    importPlateMesh: (mesh, name) => {
      const state = get();
      set({
        plate: importPlateMeshState(state.plate, mesh, name),
        plateInputRevision: state.plateInputRevision + 1,
      });
    },
    setMeshImport: (patch) => {
      const state = get();
      set({
        plate: updatePlateMeshImport(state.plate, patch),
        plateInputRevision: state.plateInputRevision + 1,
      });
    },
    runPlate: async () => {
      const state = get();
      const { plateInputRevision } = state;
      const input = derivePlateInput(state);
      if (!input) return;
      const resultPresentationProvenance = {
        loadSources: input.load.sources.map((source) => ({ ...source })),
        channelsCorrelation: input.channels?.correlation ?? (input.channels ? 'gungorWinterton' : null),
        channelCycleContext:
          input.channels && state.plate.channels.source === 'fromCycle'
            ? selectPlateChannelCycleContext(state.nodes, state.edges, state.cycleResult)
            : null,
        bathFluid: input.bath?.fluid ?? null,
      } as const;
      const started = startEngineJob(state.engineCoordinator, 'plate');
      if (!started) return;
      const { token } = started;
      set({
        engineCoordinator: started.coordinator,
        plate: {
          ...state.plate,
          running: true,
          progress: { pct: null, note: 'starting' },
        },
      });
      let result: PlateSimResult;
      try {
        result = await getEngine().runPlate(input, (pct, note) => {
          const current = get();
          if (
            !ownsEngineJob(current.engineCoordinator, token) ||
            current.plateInputRevision !== plateInputRevision
          ) {
            return;
          }
          set({ plate: { ...current.plate, progress: { pct, note } } });
        });
      } catch (error) {
        const current = get();
        if (!ownsEngineJob(current.engineCoordinator, token)) return;
        const engineCoordinator = finishEngineJob(current.engineCoordinator, token);
        set({
          engineCoordinator,
          plate: {
            ...current.plate,
            ...(current.plateInputRevision === plateInputRevision
              ? {
                  result: errorResult(error instanceof Error ? error.message : String(error)),
                  resultPresentationProvenance,
                }
              : {}),
            running: false,
            progress: null,
          },
        });
        return;
      }
      const current = get();
      if (!ownsEngineJob(current.engineCoordinator, token)) return;
      const engineCoordinator = finishEngineJob(current.engineCoordinator, token);
      set({
        engineCoordinator,
        plate: {
          ...current.plate,
          ...(current.plateInputRevision === plateInputRevision
            ? { result, resultPresentationProvenance }
            : {}),
          running: false,
          progress: null,
        },
      });
    },
    effectiveTcoolant: () => selectEffectiveTcoolant(get()),
    totalLoad: () => selectTotalLoad(get()),
    effectiveChannelSpec: () => selectEffectiveChannelSpec(get()),
    effectiveFloodedSpec: () => selectEffectiveFloodedSpec(get()),
    effectiveBathSpec: () => selectEffectiveBathSpec(get()),
    applyPlateToLoop: () => {
      const state = get();
      const channels = state.plate.result?.channels;
      if (!channels) {
        return {
          ok: false,
          reason: 'No per-channel plate result to apply — run the plate sim with channels enabled.',
        };
      }
      const plates = state.nodes.filter((node) => node.data.kind === 'coldplate');
      if (plates.length !== 1) {
        return {
          ok: false,
          reason:
            plates.length === 0
              ? 'The graph has no cold-plate part to receive the plate results.'
              : 'Multiple cold-plate parts in the graph — apply the values manually.',
        };
      }
      state.updateNodeData(plates[0].id, {
        Q: channels.duty,
        evapDP: channels.totalDP,
        linkedToPlateLab: false,
      });
      return { ok: true };
    },
  };
}
