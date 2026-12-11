import { webPlateDiscretizationBlock } from '../engine/plate/discretization';
import type { PlateSimResult, SystemSpec } from '../engine/types';
import { getEngine } from '../engine/worker/client';
import { compileGraph } from '../domain/graph/compile';
import { selectPlateChannelCycleContext } from '../domain/graph/plateChannelContext';
import { plateDesignPresets, presetVoidClassificationHolds } from '../domain/plate/designPresets';
import { canonicalHeatSources } from '../domain/plate/loadMap';
import type { AppStoreGet, AppStoreSet, PlateLabState, PlateSlice } from './appStoreTypes';
import { finishEngineJob, ownsEngineJob, startEngineJob } from './engineCoordinator';
import { clearFreezeSide, selectPlateRunFreezeBlock } from './freezeGuardSelectors';
import {
  defaultPlateChannelsUI,
  defaultSolveForUiState,
  derivePlateInput,
  selectCommandedChargeKg,
  selectEffectiveBathSpec,
  selectEffectiveChannelSpec,
  selectEffectiveFloodedSpec,
  selectEffectiveTcoolant,
  selectFaceLoadBlock,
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
    solveFor: defaultSolveForUiState(),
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

/**
 * D-V4-2/D-V4-7: store-boundary sanitizer for the total- and solid-cell cap overrides. A finite
 * value ≥ 1 is FLOORED to an integer; NaN / non-finite / < 1 (0, negative, fractional-below-one)
 * clears the override (undefined ⇒ absent ⇒ the engine default). Mirrors the design-load sanitizer
 * in designValidation.ts so the UI and load boundaries agree. No structural-ceiling clamp here — the
 * engine refuses caps above the structural limit identically in both engines (GRID_CAP_UNSUPPORTED).
 */
function sanitizeCellCap(value: number | undefined): number | undefined {
  return typeof value === 'number' && Number.isFinite(value) && value >= 1 ? Math.floor(value) : undefined;
}

export function createPlateSlice(set: AppStoreSet, get: AppStoreGet): PlateSlice {
  return {
    plate: defaultPlateLabState(),
    plateInputRevision: 0,
    setPlate: (patch) => {
      const state = get();
      // D-V4-2/D-V4-7: sanitize the cap overrides when the patch touches them (store boundary).
      let clean = patch;
      if ('maxTotalCells' in clean)
        clean = { ...clean, maxTotalCells: sanitizeCellCap(clean.maxTotalCells) };
      if ('maxSolidCells' in clean)
        clean = { ...clean, maxSolidCells: sanitizeCellCap(clean.maxSolidCells) };
      set({
        plate: { ...state.plate, ...clean },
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
      // Seed the mesh (clears the stale result like setPlateMesh), then the plate config + the
      // channels-UI keys the store re-derives the runtime spec from (δ.0). A bath preset seeds the
      // bath keys; a waterblock preset (E7β) seeds the single-phase channel keys + ports. Untouched
      // keys keep their current values; the preset sets everything its mode needs to be runnable.
      const withMesh = replacePlateMesh(state.plate, preset.buildMesh(), preset.meshName);
      const channels = { ...withMesh.channels };
      if (preset.bath) {
        channels.bathFamily = preset.bath.family;
        channels.bathFluid = preset.bath.fluid;
        channels.bathPressure = preset.bath.pressure;
        channels.bathTemp = preset.bath.bathTemp;
        channels.bathPouredBasis = preset.bath.pouredBasis;
        channels.bathPouredValue = preset.bath.pouredValue;
        // E7ε: a closed-loop preset seeds bathLoop = 'closed'; every other bath preset resets it to
        // 'open' (the channels-UI default) — set unconditionally so a preset load is deterministic
        // regardless of the prior bathLoop (loading Novec-closed then Water-vac must not carry the
        // 'closed' over). 'open' == default ⇒ still absent on serialize (byte-identical).
        // selectEffectiveBathSpec only honors 'closed' for a nucleatePool bath.
        channels.bathLoop = preset.bath.loop ?? 'open';
        channels.bathSeal = preset.bath.seal;
      }
      // E12β: a FLOODED-POOL preset seeds the MANUAL pool source keys — the same channels-UI keys
      // selectEffectiveFloodedSpec re-derives the runtime pool spec from — so it resolves a pool
      // with no builder graph and no cycle solve. floodLevel/floodVaporH are plate-section fields,
      // set below with the rest of the plate config.
      if (preset.pool) {
        channels.source = 'manual';
        channels.refrigerantManual = preset.pool.refrigerant;
        channels.inletPressureManual = preset.pool.pressure;
      }
      if (preset.channels) {
        channels.enabled = true;
        channels.source = 'manual';
        // E7β singlePhase (default) or E7ζ supercritical; the derive hardcodes the fluid per phase.
        channels.phase = preset.channels.phase ?? 'singlePhase';
        channels.inletTemperature = preset.channels.inletTemperature;
        channels.mdotManual = preset.channels.mdot;
        channels.inletPressureManual = preset.channels.inletPressure;
        channels.inlet = preset.channels.inlet;
        channels.outlet = preset.channels.outlet;
      }
      // F10 void-classification invariant, enforced in the LOAD path before any solve (regress#3):
      // the shipped presets classify EXACTLY one enclosed cavity at the current voxel size (dx ≤ 2 mm
      // is the supported range). If not — a coarser voxel, or a regressed generator/seal — refuse
      // LOUDLY with a failed result rather than silently seeding a wrong/empty wetted set that the
      // solve would then run on. The bath's own BATH_NO_INTERIOR_VOID is a solve-time backstop; this
      // is the load-time guard the plan's "fails loudly rather than silently solving" wants.
      //
      // E12β: a FLOODED-POOL preset is EXEMPT, and not by convenience — the invariant is about a
      // SEALED coolant cavity (a pot's interior, a waterblock's bored channel), and a pool preset
      // has none: its coolant is the pool OUTSIDE the solid, so its wetted set is exterior faces.
      // The sample plate's bores are enclosed voids that carry no pool at all, so the "exactly one
      // cavity" test would fail a rig that is perfectly correct. Mirror of the native exemption.
      const invariantResult =
        preset.wettedMode === 'floodedPool' ||
        presetVoidClassificationHolds(preset, withMesh.mesh!, withMesh.voxelSize)
          ? null
          : errorResult(
              `Design preset "${preset.name}" does not classify exactly one enclosed cavity at ` +
                `the current voxel size; the wetted set would be wrong. Adjust the voxel size ` +
                `(supported <= 2 mm) before solving.`,
            );
      set({
        plate: {
          ...withMesh,
          material: preset.material,
          wettedMode: preset.wettedMode,
          load: preset.load,
          channels,
          // E12β: the two plate-section pool keys. A non-pool preset leaves the session's level
          // config alone (it is meaningless outside floodedPool and the selector excludes it).
          ...(preset.pool
            ? { floodLevel: preset.pool.floodLevel, floodVaporH: preset.pool.floodVaporH }
            : {}),
          // E12β (D-E12-3), the SAME unconditional-seed discipline as `ihsBlock`/`transientRaw`
          // below, and it matters here as much as it does for the slab: the jet array is pool
          // GEOMETRY belonging to the preset's rig, so a jet-less preset must CLEAR the previously
          // loaded preset's array rather than let it ride through onto a different plate (where
          // its footprint means something else entirely, or nothing at all).
          jet: preset.jet,
          // E8/α (D-E8-8, review persistence MAJOR-1): the preset is authoritative for the slab —
          // seed it UNCONDITIONALLY (no α preset carries one ⇒ clears; the β carrier plugs in
          // here). Without this, a loaded slab-bearing design leaks a phantom IHS lid into every
          // subsequently applied preset (the bathLoop unconditional-seed discipline).
          ihsBlock: undefined,
          // E9 (D-E9-7), same unconditional-seed discipline as `ihsBlock` above: the preset is
          // authoritative, so a transient block from the previously loaded design must NOT ride
          // through. `transientRaw` is opaque here (the web never interprets it), but it is
          // label-keyed at the native reader, and every shipped preset labels its single source
          // "die" — so a leaked block silently re-binds to the preset's own die and drives it.
          transientRaw: undefined,
          discretizationRaw: undefined,
          // E13 (D-E13-19), the same unconditional-seed discipline: the native-only source-body,
          // interface and loop blocks are geometry/topology of the previously loaded design's rig
          // and must NOT ride through onto a preset's plate (no shipped preset carries them ⇒ the
          // preset always clears). Opaque to the web; cleared, never interpreted.
          sourceBodiesRaw: undefined,
          interfacesRaw: undefined,
          loopRaw: undefined,
          result: invariantResult,
        },
        plateInputRevision: state.plateInputRevision + 1,
        // E17 W1: the preset resets the plate's raw blocks above, so the loaded file's plate-side
        // lists no longer apply.
        freezeGuard: clearFreezeSide(state.freezeGuard, 'plate'),
      });
    },
    importPlateMesh: (mesh, name) => {
      const state = get();
      // D-E14-19 (Q1, owner 2026-09-26): "anything that loads a STL/STEP loads by -y by
      // default." Mirrors the desktop app's fresh-import override (geometry_panel.cpp) at
      // the call-site layer, NOT inside importPlateMeshState itself -- that function is the
      // direct mirror of AppState::importPlateMesh, which resets a fresh import to the
      // STRUCT default (identity `-z`, app_state.cpp:1616 `MeshImportSettings{}`) and is
      // untouched by E14. keepSettings is mirrored here (computed from the PRE-call plate
      // state, matching importPlateMeshState's own internal check) so we know, before the
      // call, whether this landing is fresh or a re-import that keeps saved settings.
      const keepSettings = name === state.plate.expectedMeshName || name === state.plate.meshName;
      const imported = importPlateMeshState(state.plate, mesh, name);
      set({
        plate: keepSettings ? imported : updatePlateMeshImport(imported, { loadFace: '-y' }),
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
      const discretizationBlock = webPlateDiscretizationBlock(state.plate.discretizationRaw);
      if (discretizationBlock !== null) {
        if (!state.plate.running) set({ plate: {
          ...state.plate,
          result: errorResult(discretizationBlock),
          resultPresentationProvenance: null,
          progress: null,
        } });
        return;
      }
      const input = derivePlateInput(state);
      if (!input) {
        const faceBlock = selectFaceLoadBlock(state.plate.load);
        if (state.plate.mesh && faceBlock && !state.plate.running) {
          set({
            plate: {
              ...state.plate,
              result: errorResult(faceBlock),
              resultPresentationProvenance: null,
              progress: null,
            },
          });
        }
        return;
      }
      // E17 W1: after the discretization and face-load refusals, in that order. A plate the web
      // does not model (a generated plate, an embedded geometry, a channel coolant), or heat in
      // source bodies the web does not solve, is refused rather than solved as another plate.
      const freezeBlock = selectPlateRunFreezeBlock(state.freezeGuard);
      if (freezeBlock !== null) {
        if (!state.plate.running) {
          set({
            plate: {
              ...state.plate,
              result: errorResult(freezeBlock),
              resultPresentationProvenance: null,
              progress: null,
            },
          });
        }
        return;
      }
      // Coupled routing (D-V5-2 / D-V6-3): a From-cycle flooded pool is bound by the attached cycle,
      // not just the plate — re-solve the CYCLE. AUTOMATIC (no toggle) when the pool state came from
      // the cycle: wettedMode floodedPool ∧ channels.source fromCycle ∧ input.flooded resolved
      // (fromCycle needs a solved loops[0]). v0.6 DROPS the `input.solveFor` requirement so a plain
      // FORWARD run also routes here (the coupled-forward mode: one cycle solve at Q_total → refuse if
      // the loop cannot absorb the load, else the floated-pool solve + merged envelope warnings —
      // D-V6-3). A solve-for run takes the two-stage search. Compile the graph exactly as the cycle
      // slice does (same compileGraph + ambient attach); commandedChargeKg mirrors
      // selectEffectiveFloodedSpec's source. Any other path leaves the request byte-identical (runPlate
      // below). A graph that no longer compiles falls back to the plate-local solve (byte-frozen).
      let coupled: { cycleSpec: SystemSpec; commandedChargeKg: number | undefined } | null = null;
      if (
        input.wettedMode === 'floodedPool' &&
        state.plate.channels.source === 'fromCycle' &&
        input.flooded !== undefined
      ) {
        const { spec } = compileGraph(state.nodes, state.edges);
        if (spec) {
          // NOTE-5 (v0.5 review): attach ambient UNCONDITIONALLY, matching the sibling cycleSlice
          // (spec.ambient = { T, relHumidity }) and the native app_state mirror — state.ambient is
          // always defined (appStoreTypes: non-optional), so the old `if (state.ambient)` guard was
          // redundant and only risked a future silent divergence from the cycle the user sees.
          spec.ambient = { T: state.ambient.T, relHumidity: state.ambient.relHumidity };
          coupled = { cycleSpec: spec, commandedChargeKg: selectCommandedChargeKg(state) };
        }
      }
      const resultPresentationProvenance = {
        loadSources: input.load.sources.map((source) => ({ ...source })),
        channelsCorrelation: input.channels?.correlation ?? (input.channels ? 'gungorWinterton' : null),
        channelCycleContext:
          input.channels && state.plate.channels.source === 'fromCycle'
            ? selectPlateChannelCycleContext(state.nodes, state.edges, state.cycleResult)
            : null,
        bathFluid: input.bath?.fluid ?? null,
        // D-V4-8 (0.4.2 review MAJOR-1): the POOL state came From cycle — a floodedPool run whose
        // pool spec resolved (selectEffectiveFloodedSpec's fromCycle branch requires a solved
        // loop, so `input.flooded` present ⇔ the loop resolved). NOT keyed on channelCycleContext
        // (channels-only, mutually exclusive with a pool run) and NEVER true for a bath (its pool
        // state comes from the bath UI keys; channels.source defaults to 'fromCycle').
        poolFromCycle:
          input.wettedMode === 'floodedPool' &&
          input.flooded !== undefined &&
          state.plate.channels.source === 'fromCycle',
        // E12β (D-E12-3): read off the LOWERED input, not the UI state — an authored array that
        // did not reach the runtime spec (a non-pool mode, an unresolved pool source) never asked
        // the solve for anything, so the readout must not claim it did.
        jetRequested: input.flooded?.jet !== undefined,
        jetOverride: input.flooded?.jet?.chfMultiplier ?? null,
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
      const onProgress = (pct: number | null, note: string) => {
        const current = get();
        if (
          !ownsEngineJob(current.engineCoordinator, token) ||
          current.plateInputRevision !== plateInputRevision
        ) {
          return;
        }
        set({ plate: { ...current.plate, progress: { pct, note } } });
      };
      try {
        result = coupled
          ? await getEngine().runCoupledPlate(
              input,
              coupled.cycleSpec,
              coupled.commandedChargeKg,
              onProgress,
            )
          : await getEngine().runPlate(input, onProgress);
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
      const result = state.plate.result;
      const channels = result?.channels;
      if (!channels) {
        // v0.5 (D-V5-5 δ, Lane E): a flooded-pool run carries no per-channel block, yet a
        // converged pool solve is still applicable — impose its total absorbed power on the
        // coldplate node as a flooded imposed load ({mode:'imposedLoad', Q, flooded:true} once
        // compiled). There is no channel flow, so no evaporator ΔP rides the loop (evapDP 0).
        // linkedToPlateLab stays false exactly as the channels path leaves it. Any other
        // no-channel result (unconverged, or not a flooded pool) keeps the byte-frozen reason.
        if (result?.ok === true && state.plate.wettedMode === 'floodedPool') {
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
            Q: result.totalPower,
            evapDP: 0,
            flooded: true,
            linkedToPlateLab: false,
          });
          return { ok: true };
        }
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
