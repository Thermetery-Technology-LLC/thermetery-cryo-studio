/**
 * Demo designs (shell module). Loaded into the builder via store.setGraph().
 *
 * All values strict SI. Node ids deliberately do NOT match the `${kind}-${n}`
 * pattern used by addPart(), so loading a demo can never collide with ids the
 * store generates later. Callers should deep-clone (structuredClone) before
 * handing nodes/edges to the store so a demo can be loaded more than once
 * without aliasing.
 */
import type { PartEdge, PartNode } from './graphTypes';

export interface DemoDesign {
  id: string;
  name: string;
  description: string;
  nodes: PartNode[];
  edges: PartEdge[];
}

// ---------------------------------------------------------------------------
// Demo 1 — R290 chiller, 1 kW cold plate (single stage)
// ---------------------------------------------------------------------------

const r290ChillerNodes: PartNode[] = [
  {
    id: 'demo1-comp',
    type: 'compressor',
    position: { x: 420, y: 40 },
    data: {
      kind: 'compressor',
      refrigerant: 'R290',
      displacement: 16e-6, // 16 cm³/rev
      speed: 48.33, // ~2900 rpm
      etaVolumetric: 0.85,
      etaVolSlope: 0.02,
      etaIsentropic: 0.65,
      heatLossFraction: 0.1,
    },
  },
  {
    id: 'demo1-cond',
    type: 'condenser',
    position: { x: 760, y: 240 },
    data: {
      kind: 'condenser',
      UA: 250, // W/K
      mediumInletT: 298.15, // 25 °C air
      mediumFlowCapacity: 800, // W/K
      subcooling: 3, // K
      medium: 'air',
      airflow: 0, // mcp entered directly
    },
  },
  {
    id: 'demo1-txv',
    type: 'txv',
    position: { x: 420, y: 440 },
    data: {
      kind: 'txv',
      superheat: 6, // K
    },
  },
  {
    id: 'demo1-plate',
    type: 'coldplate',
    position: { x: 80, y: 240 },
    data: {
      kind: 'coldplate',
      Q: 1000, // W imposed load
      linkedToPlateLab: false,
      evapDP: 0,
    },
  },
];

const r290ChillerEdges: PartEdge[] = [
  {
    id: 'demo1-e-comp-cond',
    source: 'demo1-comp',
    sourceHandle: 'out',
    target: 'demo1-cond',
    targetHandle: 'in',
  },
  {
    id: 'demo1-e-cond-txv',
    source: 'demo1-cond',
    sourceHandle: 'out',
    target: 'demo1-txv',
    targetHandle: 'in',
  },
  {
    id: 'demo1-e-txv-plate',
    source: 'demo1-txv',
    sourceHandle: 'out',
    target: 'demo1-plate',
    targetHandle: 'in',
  },
  {
    id: 'demo1-e-plate-comp',
    source: 'demo1-plate',
    sourceHandle: 'out',
    target: 'demo1-comp',
    targetHandle: 'in',
  },
];

// ---------------------------------------------------------------------------
// Demo 2 — Cascade to −45 °C, 400 W plate (R290 high stage / R507A low stage)
// ---------------------------------------------------------------------------

const cascadeNodes: PartNode[] = [
  // --- high stage (heat rejection to ambient), upper ring ---
  {
    id: 'demo2-comp-hi',
    type: 'compressor',
    position: { x: 160, y: 40 },
    data: {
      kind: 'compressor',
      refrigerant: 'R290',
      displacement: 14e-6,
      speed: 48.33,
      etaVolumetric: 0.85,
      etaVolSlope: 0.02,
      etaIsentropic: 0.65,
      heatLossFraction: 0.1,
    },
  },
  {
    id: 'demo2-cond',
    type: 'condenser',
    position: { x: 560, y: 40 },
    data: {
      kind: 'condenser',
      UA: 250,
      mediumInletT: 298.15,
      mediumFlowCapacity: 800,
      subcooling: 3,
      medium: 'air',
      airflow: 0,
    },
  },
  {
    id: 'demo2-txv-hi',
    type: 'txv',
    position: { x: 800, y: 200 },
    data: {
      kind: 'txv',
      superheat: 5,
    },
  },
  // --- shared cascade heat exchanger, middle ---
  {
    id: 'demo2-cascade',
    type: 'cascadehx',
    position: { x: 420, y: 340 },
    data: {
      kind: 'cascadehx',
      UA: 120,
    },
  },
  // --- low stage (cold end), lower ring ---
  {
    id: 'demo2-txv-lo',
    type: 'txv',
    position: { x: 800, y: 500 },
    data: {
      kind: 'txv',
      superheat: 6,
    },
  },
  {
    id: 'demo2-plate',
    type: 'coldplate',
    position: { x: 560, y: 640 },
    data: {
      kind: 'coldplate',
      Q: 400,
      linkedToPlateLab: true,
      evapDP: 0,
    },
  },
  {
    id: 'demo2-comp-lo',
    type: 'compressor',
    position: { x: 160, y: 640 },
    data: {
      kind: 'compressor',
      refrigerant: 'R507A',
      displacement: 9e-6,
      speed: 48.33,
      etaVolumetric: 0.8,
      etaVolSlope: 0.02,
      etaIsentropic: 0.6,
      heatLossFraction: 0.1,
    },
  },
];

const cascadeEdges: PartEdge[] = [
  // low stage loop: comp-lo → cascade(hot) → txv-lo → cold plate → comp-lo
  {
    id: 'demo2-e-complo-cascade',
    source: 'demo2-comp-lo',
    sourceHandle: 'out',
    target: 'demo2-cascade',
    targetHandle: 'hot-in',
  },
  {
    id: 'demo2-e-cascade-txvlo',
    source: 'demo2-cascade',
    sourceHandle: 'hot-out',
    target: 'demo2-txv-lo',
    targetHandle: 'in',
  },
  {
    id: 'demo2-e-txvlo-plate',
    source: 'demo2-txv-lo',
    sourceHandle: 'out',
    target: 'demo2-plate',
    targetHandle: 'in',
  },
  {
    id: 'demo2-e-plate-complo',
    source: 'demo2-plate',
    sourceHandle: 'out',
    target: 'demo2-comp-lo',
    targetHandle: 'in',
  },
  // high stage loop: comp-hi → condenser → txv-hi → cascade(cold) → comp-hi
  {
    id: 'demo2-e-comphi-cond',
    source: 'demo2-comp-hi',
    sourceHandle: 'out',
    target: 'demo2-cond',
    targetHandle: 'in',
  },
  {
    id: 'demo2-e-cond-txvhi',
    source: 'demo2-cond',
    sourceHandle: 'out',
    target: 'demo2-txv-hi',
    targetHandle: 'in',
  },
  {
    id: 'demo2-e-txvhi-cascade',
    source: 'demo2-txv-hi',
    sourceHandle: 'out',
    target: 'demo2-cascade',
    targetHandle: 'cold-in',
  },
  {
    id: 'demo2-e-cascade-comphi',
    source: 'demo2-cascade',
    sourceHandle: 'cold-out',
    target: 'demo2-comp-hi',
    targetHandle: 'in',
  },
];

// ---------------------------------------------------------------------------
// Demo 3 — Thermetery cascade R404A / R1150 (NEU2178 + NEU2183), 300 W plate.
// User-authored, real-compressor characterization (Jiacheng, Thermetery). The
// numbers are measured compressor coefficients — preserved verbatim from the
// supplied Thermetery-复叠-NEU2178+NEU2183-R1150.cryostudio.json (v5); node ids
// and positions are the user's. High stage R404A (NEU2178) rejects to an air
// condenser at 30 °C; low stage R1150 (ethylene, NEU2183) reaches the cold
// plate through a UA 19 W/K cascade HX.
// ---------------------------------------------------------------------------

const thermeteryCascadeNodes: PartNode[] = [
  {
    id: 'thm-comp-hi',
    type: 'compressor',
    position: { x: 140, y: 40 },
    data: {
      kind: 'compressor',
      refrigerant: 'R404A',
      displacement: 1.571e-5,
      speed: 48.33,
      etaVolumetric: 0.958,
      etaVolSlope: 0.0225,
      etaIsentropic: 0.65,
      heatLossFraction: 0.1,
    },
  },
  {
    id: 'thm-cond',
    type: 'condenser',
    position: { x: 740, y: 40 },
    data: {
      kind: 'condenser',
      UA: 300,
      mediumInletT: 303.15,
      mediumFlowCapacity: 1200,
      subcooling: 3,
      medium: 'air',
      airflow: 0,
    },
  },
  {
    id: 'thm-txv-hi',
    type: 'txv',
    position: { x: 740, y: 330 },
    data: {
      kind: 'txv',
      superheat: 5,
    },
  },
  {
    id: 'thm-chx',
    type: 'cascadehx',
    position: { x: 430, y: 330 },
    data: {
      kind: 'cascadehx',
      UA: 19,
    },
  },
  {
    id: 'thm-comp-lo',
    type: 'compressor',
    position: { x: 140, y: 620 },
    data: {
      kind: 'compressor',
      refrigerant: 'R1150',
      displacement: 1.68e-5,
      speed: 48.33,
      etaVolumetric: 0.234,
      etaVolSlope: 0.01,
      etaIsentropic: 0.55,
      heatLossFraction: 0.1,
    },
  },
  {
    id: 'thm-txv-lo',
    type: 'txv',
    position: { x: 740, y: 620 },
    data: {
      kind: 'txv',
      superheat: 6,
    },
  },
  {
    id: 'thm-plate',
    type: 'coldplate',
    position: { x: 430, y: 860 },
    data: {
      kind: 'coldplate',
      Q: 300,
      linkedToPlateLab: false,
      evapDP: 0,
    },
  },
];

const thermeteryCascadeEdges: PartEdge[] = [
  {
    id: 'c1',
    source: 'thm-comp-hi',
    sourceHandle: 'out',
    target: 'thm-cond',
    targetHandle: 'in',
  },
  {
    id: 'c2',
    source: 'thm-cond',
    sourceHandle: 'out',
    target: 'thm-txv-hi',
    targetHandle: 'in',
  },
  {
    id: 'c3',
    source: 'thm-txv-hi',
    sourceHandle: 'out',
    target: 'thm-chx',
    targetHandle: 'cold-in',
  },
  {
    id: 'c4',
    source: 'thm-chx',
    sourceHandle: 'cold-out',
    target: 'thm-comp-hi',
    targetHandle: 'in',
  },
  {
    id: 'c5',
    source: 'thm-comp-lo',
    sourceHandle: 'out',
    target: 'thm-chx',
    targetHandle: 'hot-in',
  },
  {
    id: 'c6',
    source: 'thm-chx',
    sourceHandle: 'hot-out',
    target: 'thm-txv-lo',
    targetHandle: 'in',
  },
  {
    id: 'c7',
    source: 'thm-txv-lo',
    sourceHandle: 'out',
    target: 'thm-plate',
    targetHandle: 'in',
  },
  {
    id: 'c8',
    source: 'thm-plate',
    sourceHandle: 'out',
    target: 'thm-comp-lo',
    targetHandle: 'in',
  },
];

// ---------------------------------------------------------------------------
// Demo 4 — Thermetery 2 HP single-stage R404A (NJX2219GK), 500 W plate.
// User-authored, real-compressor characterization (Jiacheng, Thermetery),
// preserved verbatim from Thermetery-2匹单级-NJX2219GK.cryostudio.json (v5);
// node ids and positions are the user's. A 37.88 cc R404A compressor rejects
// to an air condenser at 30 °C driving a 500 W cold plate.
// ---------------------------------------------------------------------------

const thermeterySingleNodes: PartNode[] = [
  {
    id: 'thm-comp',
    type: 'compressor',
    position: { x: 420, y: 40 },
    data: {
      kind: 'compressor',
      refrigerant: 'R404A',
      displacement: 3.788e-5,
      speed: 48.33,
      etaVolumetric: 0.869,
      etaVolSlope: 0.02,
      etaIsentropic: 0.548,
      heatLossFraction: 0.1,
    },
  },
  {
    id: 'thm-cond',
    type: 'condenser',
    position: { x: 780, y: 260 },
    data: {
      kind: 'condenser',
      UA: 400,
      mediumInletT: 303.15,
      mediumFlowCapacity: 1500,
      subcooling: 4,
      medium: 'air',
      airflow: 0,
    },
  },
  {
    id: 'thm-txv',
    type: 'txv',
    position: { x: 420, y: 480 },
    data: {
      kind: 'txv',
      superheat: 8,
    },
  },
  {
    id: 'thm-plate',
    type: 'coldplate',
    position: { x: 60, y: 260 },
    data: {
      kind: 'coldplate',
      Q: 500,
      linkedToPlateLab: false,
      evapDP: 0,
    },
  },
];

const thermeterySingleEdges: PartEdge[] = [
  {
    id: 'e1',
    source: 'thm-comp',
    sourceHandle: 'out',
    target: 'thm-cond',
    targetHandle: 'in',
  },
  {
    id: 'e2',
    source: 'thm-cond',
    sourceHandle: 'out',
    target: 'thm-txv',
    targetHandle: 'in',
  },
  {
    id: 'e3',
    source: 'thm-txv',
    sourceHandle: 'out',
    target: 'thm-plate',
    targetHandle: 'in',
  },
  {
    id: 'e4',
    source: 'thm-plate',
    sourceHandle: 'out',
    target: 'thm-comp',
    targetHandle: 'in',
  },
];

// ---------------------------------------------------------------------------

export const demos: DemoDesign[] = [
  {
    id: 'r290-chiller-1kw',
    name: 'R290 chiller, 1 kW cold plate',
    description:
      'Single-stage propane loop: 16 cc compressor, air-cooled condenser at 25 °C, TXV at 6 K superheat, 1000 W imposed cold-plate load.',
    nodes: r290ChillerNodes,
    edges: r290ChillerEdges,
  },
  {
    id: 'cascade-minus45-400w',
    name: 'Cascade −45 °C, 400 W',
    description:
      'Two-stage cascade: R507A low stage into a UA 120 W/K cascade HX, R290 high stage rejecting to ambient. 400 W plate load linked to the Plate Lab.',
    nodes: cascadeNodes,
    edges: cascadeEdges,
  },
  {
    id: 'thermetery-cascade-neu2178-neu2183',
    name: 'Thermetery cascade — R404A/R1150 (NEU2178 + NEU2183)',
    description:
      'Thermetery two-stage cascade from measured compressor data: R404A high stage (NEU2178) ' +
      'rejecting to a UA 300 W/K air condenser at 30 °C, R1150 (ethylene) low stage (NEU2183) ' +
      'through a UA 19 W/K cascade HX to a 300 W cold plate.',
    nodes: thermeteryCascadeNodes,
    edges: thermeteryCascadeEdges,
  },
  {
    id: 'thermetery-single-njx2219gk',
    name: 'Thermetery 2 HP single-stage — R404A (NJX2219GK)',
    description:
      'Thermetery single-stage R404A loop from measured compressor data: a 37.88 cc NJX2219GK ' +
      'compressor, UA 400 W/K air condenser at 30 °C, TXV at 8 K superheat, 500 W cold plate.',
    nodes: thermeterySingleNodes,
    edges: thermeterySingleEdges,
  },
];
