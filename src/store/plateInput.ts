/**
 * Pure plate-run selectors. This module owns the translation from persisted/UI
 * plate state plus solved-cycle context into the runtime-only PlateSimInput.
 * It deliberately knows nothing about Zustand, workers, or progress state.
 */
import type {
  BoilingCorrelation,
  ChannelFlowSpec,
  FloodedPoolSpec,
  LoadMap,
  PlateMaterial,
  PlateSimInput,
  PortRegion,
  SystemResult,
  TriangleMesh,
  WettedMode,
} from '../engine/types';
import type { PartNode } from './graphTypes';

/** User/persistence-facing E1 source controls; no property math lives here. */
export interface PlateChannelsUI {
  enabled: boolean;
  /** 'fromCycle': refrigerant/ṁ/inlet state from cycleResult.loops[0]. */
  source: 'fromCycle' | 'manual';
  /** Manual-mode refrigerant; null = first compressor's refrigerant. */
  refrigerantManual: string | null;
  mdotManual: number; // kg/s
  inletPressureManual: number; // Pa
  /** 0..1; the worker converts quality → enthalpy via the saturation table. */
  inletQualityManual: number;
  inlet: PortRegion | null;
  outlet: PortRegion | null;
  correlation: BoilingCorrelation;
}

export function defaultPlateChannelsUI(): PlateChannelsUI {
  return {
    enabled: false,
    source: 'fromCycle',
    refrigerantManual: null,
    mdotManual: 0.005,
    inletPressureManual: 2e5,
    inletQualityManual: 0.2,
    inlet: null,
    outlet: null,
    correlation: 'gungorWinterton',
  };
}

/** The plate fields that participate in a solve; session/UI-only fields are excluded. */
export interface PlateInputState {
  /** Solve mesh in meters; null means the plate is not runnable. */
  mesh: TriangleMesh | null;
  material: PlateMaterial;
  hCoolant: number; // W/(m²·K)
  TcoolantMode: 'fromCycle' | 'manual';
  TcoolantManual: number; // K
  wettedMode: WettedMode;
  voxelSize: number; // m
  load: LoadMap;
  /** E1 per-channel simulation settings (persisted in design v3). */
  channels: PlateChannelsUI;
  /** Flooded-pool liquid level as a fraction of solid z-extent, 0..1. */
  floodLevel: number;
  /** Flooded-pool vapor-side Robin h, W/(m²·K); 0 means adiabatic. */
  floodVaporH: number;
}

/** Minimal root-state shape consumed by every selector in this module. */
export interface PlateSelectorState {
  nodes: readonly PartNode[];
  cycleResult: SystemResult | null;
  plate: PlateInputState;
}

function firstCompressorRefrigerant(nodes: readonly PartNode[]): string | null {
  const compressor = nodes.find((node) => node.data.kind === 'compressor');
  return (compressor?.data as { refrigerant?: string } | undefined)?.refrigerant ?? null;
}

/** Tcoolant actually used by the plate solve. */
export function selectEffectiveTcoolant(state: PlateSelectorState): number {
  if (state.plate.TcoolantMode === 'fromCycle') {
    const lowLoop = state.cycleResult?.ok ? state.cycleResult.loops[0] : undefined;
    if (lowLoop) return lowLoop.Te;
  }
  return state.plate.TcoolantManual;
}

/** Total load-map power, W. */
export function selectTotalLoad(state: PlateSelectorState): number {
  return state.plate.load.sources.reduce((sum, source) => sum + source.power, 0);
}

/** Assemble the optional E1 per-channel runtime input. */
export function selectEffectiveChannelSpec(
  state: PlateSelectorState,
): ChannelFlowSpec | null {
  const { plate } = state;
  // Flooded pool replaces the per-channel march; the worker dispatch is channels-first.
  if (plate.wettedMode === 'floodedPool') return null;
  const ui = plate.channels;
  if (!ui.enabled || !ui.inlet || !ui.outlet) return null;

  if (ui.source === 'fromCycle') {
    const loop = state.cycleResult?.ok ? state.cycleResult.loops[0] : undefined;
    if (!loop) return null;
    const p4 = loop.statePoints.find((point) => point.id === '4');
    if (!p4) return null;
    return {
      refrigerant: loop.refrigerant,
      mdotTotal: loop.massFlow,
      inletPressure: p4.P,
      inletEnthalpy: p4.h,
      inlet: ui.inlet,
      outlet: ui.outlet,
      correlation: ui.correlation,
    };
  }

  const refrigerant = ui.refrigerantManual ?? firstCompressorRefrigerant(state.nodes);
  if (!refrigerant || !(ui.mdotManual > 0) || !(ui.inletPressureManual > 0)) return null;
  return {
    refrigerant,
    mdotTotal: ui.mdotManual,
    inletPressure: ui.inletPressureManual,
    inletEnthalpy: 0,
    inletQuality: Math.min(1, Math.max(0, ui.inletQualityManual)),
    inlet: ui.inlet,
    outlet: ui.outlet,
    correlation: ui.correlation,
  };
}

/** Assemble the optional E4 flooded-pool runtime input. */
export function selectEffectiveFloodedSpec(
  state: PlateSelectorState,
): FloodedPoolSpec | null {
  const { plate } = state;
  if (plate.wettedMode !== 'floodedPool') return null;
  const ui = plate.channels;

  if (ui.source === 'fromCycle') {
    const loop = state.cycleResult?.ok ? state.cycleResult.loops[0] : undefined;
    if (!loop) return null;
    const spec: FloodedPoolSpec = { refrigerant: loop.refrigerant, pressure: loop.Pe };

    // The loop id is the owning compressor id. Never borrow charge from a sibling circuit.
    const compressor = state.nodes.find(
      (node) => node.id === loop.loopId && node.data.kind === 'compressor',
    );
    const chargeG = (
      compressor?.data as { refrigerantCharge?: number } | undefined
    )?.refrigerantCharge;
    if (typeof chargeG === 'number' && chargeG > 0 && loop.charge) {
      const externalInventoryKg = loop.charge.items
        .filter((item) => item.segment !== 'evaporator')
        .reduce((sum, item) => sum + item.mass, 0);
      spec.chargeInverse = {
        commandedKg: chargeG / 1000,
        externalInventoryKg,
        mdotTotal: loop.massFlow,
      };
    }
    return spec;
  }

  const refrigerant = ui.refrigerantManual ?? firstCompressorRefrigerant(state.nodes);
  const pressure = ui.inletPressureManual;
  if (!refrigerant || refrigerant.length === 0 || !Number.isFinite(pressure) || !(pressure > 0)) {
    return null;
  }
  return { refrigerant, pressure };
}

/**
 * Build the complete worker input, or null when no solve mesh exists. Optional
 * branch inputs are post-assigned so absence is real (`key in input` is false),
 * matching the native std::optional contract.
 */
export function derivePlateInput(state: PlateSelectorState): PlateSimInput | null {
  const { plate } = state;
  if (!plate.mesh) return null;

  const input: PlateSimInput = {
    mesh: plate.mesh,
    voxelSize: plate.voxelSize,
    material: plate.material,
    hCoolant: plate.hCoolant,
    Tcoolant: selectEffectiveTcoolant(state),
    wettedMode: plate.wettedMode,
    floodLevel: plate.floodLevel,
    floodVaporH: plate.floodVaporH,
    load: plate.load,
  };
  const channels = selectEffectiveChannelSpec(state);
  if (channels) input.channels = channels;
  const flooded = selectEffectiveFloodedSpec(state);
  if (flooded) input.flooded = flooded;
  return input;
}
