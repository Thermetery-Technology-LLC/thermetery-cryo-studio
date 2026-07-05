/**
 * Part-visual registry (PLAN-v2 §2.3) — THE art swap boundary. Maps each
 * PartKind to a { Component, ports, footprint } triple. v2.0 ships procedural
 * meshes (procedural/); a later glTF pass replaces only `Component` per kind —
 * `ports` stay data-driven (ports.ts) so tube routing is unaffected by art
 * swaps, and `footprint` stays a plain size hint for bench auto-placement /
 * camera framing.
 *
 * No store wiring here — PartsLayer (parallel work) reads this registry and
 * positions/selects Components using workshopStore + appStore.
 */
import type { ComponentType } from 'react';
import type { PartKind } from '../../../store/graphTypes';
import { PORT_ANCHORS, type PortAnchor } from './ports';
import { CompressorMesh } from './procedural/CompressorMesh';
import { CondenserMesh } from './procedural/CondenserMesh';
import { EvaporatorMesh } from './procedural/EvaporatorMesh';
import { ColdPlateMesh } from './procedural/ColdPlateMesh';
import { TxvMesh } from './procedural/TxvMesh';
import { CapTubeMesh } from './procedural/CapTubeMesh';
import { CascadeHxMesh } from './procedural/CascadeHxMesh';

/** Props every part visual Component receives. Selection state drives an emissive highlight. */
export interface PartVisualProps {
  /** True while this part is the current workshop/appStore selection. */
  selected?: boolean;
  /**
   * Live tint temperature for the part body, K (PLAN-v2 §2.6 per-part tints).
   * Non-finite / undefined ⇒ the part keeps its authored base color ("no live
   * data"). Meshes pass this + [tMin,tMax] to the material factory's
   * `applyTint`; the selection emissive stacks on top.
   */
  tint?: number;
  /** Colormap normalization range for the tint, K. */
  tintMin?: number;
  tintMax?: number;
  /** Stale solve → desaturate the tint toward gray (§2.6). */
  stale?: boolean;
}

/** Bench-footprint size hint, part-local axes, meters. Used for auto-placement spacing / camera framing. */
export interface PartFootprint {
  width: number; // x extent, m
  height: number; // y extent, m
  depth: number; // z extent, m
}

export interface PartVisual {
  Component: ComponentType<PartVisualProps>;
  ports: readonly PortAnchor[];
  footprint: PartFootprint;
}

function footprint(width: number, height: number, depth: number): PartFootprint {
  return { width, height, depth };
}

/** PartKind -> visual triple. Every PartKind must have an entry (registry.test.ts enforces it). */
export const PART_VISUALS: Record<PartKind, PartVisual> = {
  compressor: {
    Component: CompressorMesh,
    ports: PORT_ANCHORS.compressor,
    footprint: footprint(0.18, 0.28, 0.18), // radius 0.09 body + dome
  },
  condenser: {
    Component: CondenserMesh,
    ports: PORT_ANCHORS.condenser,
    footprint: footprint(0.28, 0.18, 0.09),
  },
  evaporator: {
    Component: EvaporatorMesh,
    ports: PORT_ANCHORS.evaporator,
    footprint: footprint(0.24, 0.12, 0.14),
  },
  coldplate: {
    Component: ColdPlateMesh,
    ports: PORT_ANCHORS.coldplate,
    footprint: footprint(0.16, 0.02, 0.1),
  },
  txv: {
    Component: TxvMesh,
    ports: PORT_ANCHORS.txv,
    footprint: footprint(0.05, 0.05, 0.05),
  },
  captube: {
    Component: CapTubeMesh,
    ports: PORT_ANCHORS.captube,
    footprint: footprint(0.06, 0.06, 0.06), // nominal coil diameter
  },
  cascadehx: {
    Component: CascadeHxMesh,
    ports: PORT_ANCHORS.cascadehx,
    footprint: footprint(0.18, 0.14, 0.12), // two stacked cores
  },
};

/** Convenience lookup mirroring PART_VISUALS but as a function (parity with ports.ts's portAnchor). */
export function partVisual(kind: PartKind): PartVisual {
  return PART_VISUALS[kind];
}
