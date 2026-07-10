/**
 * Builder-graph node data types. Contract — do not edit.
 * All params in SI (see ARCHITECTURE.md). Node params intentionally mirror
 * src/engine/types.ts component params so the graph→spec compiler is a projection.
 */
import type { Edge, Node } from '@xyflow/react';
import type { LineSpec } from '../engine/types';

export type PartKind =
  | 'compressor'
  | 'condenser'
  | 'evaporator'
  | 'coldplate'
  | 'txv'
  | 'captube'
  | 'cascadehx';

export interface CompressorData extends Record<string, unknown> {
  kind: 'compressor';
  /** CoolProp fluid name — the loop's refrigerant lives on its compressor. */
  refrigerant: string;
  displacement: number; // m³/rev
  speed: number; // rev/s
  etaVolumetric: number;
  etaVolSlope: number;
  etaIsentropic: number;
  heatLossFraction: number;
  /**
   * Commanded system charge, GRAMS (UI unit; compile converts to kg) — E4/P3 M2. Present
   * iff > 0; absent = no commanded charge (the flooded level stays M1 user-set). NOT in
   * defaultPartData — the canonical form of "no charge" is an ABSENT key, so every
   * pre-P3 fixture (and every non-flooded design) stays byte-identical. sanitizeNode
   * adopts it explicitly (finite > 0, else dropped).
   */
  refrigerantCharge?: number;
}

export interface CondenserData extends Record<string, unknown> {
  kind: 'condenser';
  UA: number; // W/K
  mediumInletT: number; // K
  /** W/K; Number.POSITIVE_INFINITY = fixed-T reservoir (serialized as null in JSON). */
  mediumFlowCapacity: number;
  subcooling: number; // K
  /**
   * Fan/pump knob (UI convenience — the engine only ever sees the derived
   * mediumFlowCapacity): cooling medium and its volumetric flow in m³/h.
   * airflow 0 = "capacity entered directly"; the Inspector sets it back to 0
   * whenever mediumFlowCapacity is edited by hand, so the two never disagree.
   */
  medium: 'air' | 'water';
  airflow: number; // m³/h; 0 = unset
}

export interface EvaporatorData extends Record<string, unknown> {
  kind: 'evaporator';
  UA: number; // W/K
  mediumInletT: number; // K
  mediumFlowCapacity: number; // W/K
}

export interface ColdPlateData extends Record<string, unknown> {
  kind: 'coldplate';
  /** Imposed heat load, W. Kept in sync with the plate-lab load map total when linked. */
  Q: number;
  /** When true, Q mirrors the plate lab's load map total. */
  linkedToPlateLab: boolean;
  /**
   * Evaporator-internal pressure drop, Pa (E1: plate-computed channel ΔP
   * written by PlateLab's "Apply to loop"). 0 = none. Compiled into
   * LoopSpec.evapDP (constant suction term in the solver's pass 2).
   */
  evapDP: number;
  /**
   * Flooded evaporator cycle exit (E4/P4): the pool + accumulator pin the suction state to
   * saturated vapor (x = 1) and the TXV superheat setpoint is bypassed. Canonical-absent:
   * true is emitted, false/junk never persists (NOT in defaultPartData — the charge-key
   * pattern; sanitizeNode adopts iff === true) so every pre-P4 fixture stays byte-identical.
   */
  flooded?: boolean;
}

export interface TxvData extends Record<string, unknown> {
  kind: 'txv';
  superheat: number; // K
}

export interface CapTubeData extends Record<string, unknown> {
  kind: 'captube';
  diameter: number; // m
  length: number; // m
}

export interface CascadeHxData extends Record<string, unknown> {
  kind: 'cascadehx';
  UA: number; // W/K
}

export type PartData =
  | CompressorData
  | CondenserData
  | EvaporatorData
  | ColdPlateData
  | TxvData
  | CapTubeData
  | CascadeHxData;

export type PartNode = Node<PartData>;

/**
 * Edge data (v2): an optional routed-tube line spec written back by the 3D
 * workshop (or entered manually). Absent ⇒ engine v1 path for that segment.
 */
export interface PartEdgeData extends Record<string, unknown> {
  line?: LineSpec;
}

export type PartEdge = Edge<PartEdgeData>;

/**
 * Port (handle) ids used on nodes and edges — the compiler depends on these:
 *  - every part: 'in' (refrigerant in), 'out' (refrigerant out)
 *  - cascadehx instead has: 'hot-in', 'hot-out' (low-stage condensing side),
 *    'cold-in', 'cold-out' (high-stage evaporating side)
 * Edges connect out→in following refrigerant flow direction.
 */
export const PART_PORTS: Record<PartKind, { inputs: string[]; outputs: string[] }> = {
  compressor: { inputs: ['in'], outputs: ['out'] },
  condenser: { inputs: ['in'], outputs: ['out'] },
  evaporator: { inputs: ['in'], outputs: ['out'] },
  coldplate: { inputs: ['in'], outputs: ['out'] },
  txv: { inputs: ['in'], outputs: ['out'] },
  captube: { inputs: ['in'], outputs: ['out'] },
  cascadehx: { inputs: ['hot-in', 'cold-in'], outputs: ['hot-out', 'cold-out'] },
};

export function defaultPartData(kind: PartKind): PartData {
  switch (kind) {
    case 'compressor':
      return {
        kind,
        refrigerant: 'R290',
        displacement: 12e-6, // 12 cm³/rev
        speed: 2900 / 60,
        etaVolumetric: 0.88,
        etaVolSlope: 0.02,
        etaIsentropic: 0.65,
        heatLossFraction: 0.1,
      };
    case 'condenser':
      return {
        kind,
        UA: 120,
        mediumInletT: 298.15,
        mediumFlowCapacity: 500,
        subcooling: 3,
        medium: 'air',
        airflow: 0,
      };
    case 'evaporator':
      return { kind, UA: 150, mediumInletT: 285.15, mediumFlowCapacity: 300 };
    case 'coldplate':
      return { kind, Q: 400, linkedToPlateLab: true, evapDP: 0 };
    case 'txv':
      return { kind, superheat: 7 };
    case 'captube':
      return { kind, diameter: 1.3e-3, length: 2.5 };
    case 'cascadehx':
      return { kind, UA: 80 };
  }
}

export const PART_LABELS: Record<PartKind, string> = {
  compressor: 'Compressor',
  condenser: 'Condenser',
  evaporator: 'Evaporator',
  coldplate: 'Cold plate',
  txv: 'TXV',
  captube: 'Cap tube',
  cascadehx: 'Cascade HX',
};

export interface CompileOutput {
  spec: import('../engine/types').SystemSpec | null;
  errors: string[];
}
