/**
 * Global app store (zustand). Contract — module agents read but do not edit.
 * All state in SI units. UI-only unit conversion lives in src/ui/units.ts.
 */
import { create } from 'zustand';
import {
  applyEdgeChanges,
  applyNodeChanges,
  type Connection,
  type EdgeChange,
  type NodeChange,
} from '@xyflow/react';
import type {
  LoadMap,
  PlateMaterial,
  PlateSimResult,
  SystemResult,
  TriangleMesh,
  WettedMode,
} from '../engine/types';
import type { FluidInfo, SaturationDome } from '../engine/props/api';
import { getEngine } from '../engine/worker/client';
import {
  defaultPartData,
  PART_LABELS,
  type PartEdge,
  type PartKind,
  type PartData,
  type PartNode,
} from './graphTypes';
import { compileGraph } from '../ui/builder/compile';

export type AppView = 'builder' | 'platelab' | 'results';
export type WorkerStatus = 'booting' | 'ready' | 'busy' | 'error';

export interface PlateLabState {
  mesh: TriangleMesh | null;
  meshName: string | null;
  meshTriangles: number;
  /** Mesh bounding box in meters: [min, max]. */
  meshBounds: [[number, number, number], [number, number, number]] | null;
  material: PlateMaterial;
  hCoolant: number; // W/(m²·K)
  TcoolantMode: 'fromCycle' | 'manual';
  TcoolantManual: number; // K
  wettedMode: WettedMode;
  voxelSize: number; // m
  load: LoadMap;
  result: PlateSimResult | null;
  running: boolean;
  progress: { pct: number | null; note: string } | null;
}

export interface AppStore {
  // --- view ---
  view: AppView;
  setView: (v: AppView) => void;

  // --- builder graph (React Flow controlled state) ---
  nodes: PartNode[];
  edges: PartEdge[];
  selectedNodeId: string | null;
  onNodesChange: (changes: NodeChange<PartNode>[]) => void;
  onEdgesChange: (changes: EdgeChange<PartEdge>[]) => void;
  onConnect: (connection: Connection) => void;
  addPart: (kind: PartKind, position: { x: number; y: number }) => void;
  updateNodeData: (id: string, patch: Partial<PartData>) => void;
  setSelectedNode: (id: string | null) => void;
  deleteNode: (id: string) => void;
  clearGraph: () => void;
  setGraph: (nodes: PartNode[], edges: PartEdge[]) => void;

  // --- engine / simulation ---
  workerStatus: WorkerStatus;
  workerError: string | null;
  fluids: FluidInfo[];
  initEngine: () => Promise<void>;
  cycleResult: SystemResult | null;
  cycleRunning: boolean;
  compileErrors: string[];
  domes: Record<string, SaturationDome>;
  runCycle: () => Promise<void>;

  // --- plate lab ---
  plate: PlateLabState;
  setPlate: (patch: Partial<PlateLabState>) => void;
  setPlateMesh: (mesh: TriangleMesh | null, name: string | null) => void;
  runPlate: () => Promise<void>;
  /** Tcoolant actually used by the plate sim (cycle low-stage Te or manual). */
  effectiveTcoolant: () => number;
  /** Total power of the current load map, W. */
  totalLoad: () => number;

  // --- persistence ---
  serializeDesign: () => string;
  loadDesign: (json: string) => { ok: boolean; error?: string };
}

let nodeCounter = 1;

function meshBoundsOf(mesh: TriangleMesh): [[number, number, number], [number, number, number]] {
  const p = mesh.positions;
  const min: [number, number, number] = [Infinity, Infinity, Infinity];
  const max: [number, number, number] = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < p.length; i += 3) {
    for (let a = 0; a < 3; a++) {
      const v = p[i + a];
      if (v < min[a]) min[a] = v;
      if (v > max[a]) max[a] = v;
    }
  }
  return [min, max];
}

const defaultPlate: PlateLabState = {
  mesh: null,
  meshName: null,
  meshTriangles: 0,
  meshBounds: null,
  material: { name: 'Copper', k: 390 },
  hCoolant: 6000,
  TcoolantMode: 'fromCycle',
  TcoolantManual: 253.15, // -20 °C
  wettedMode: 'internalChannels',
  voxelSize: 1e-3,
  load: { sources: [{ x: 0.015, y: 0.015, w: 0.03, d: 0.03, power: 400, label: 'die' }] },
  result: null,
  running: false,
  progress: null,
};

export const useAppStore = create<AppStore>((set, get) => ({
  view: 'builder',
  setView: (v) => set({ view: v }),

  nodes: [],
  edges: [],
  selectedNodeId: null,
  onNodesChange: (changes) => set({ nodes: applyNodeChanges(changes, get().nodes) }),
  onEdgesChange: (changes) => set({ edges: applyEdgeChanges(changes, get().edges) }),
  onConnect: (connection) => {
    const edge: PartEdge = {
      id: `e${connection.source}:${connection.sourceHandle ?? 'out'}-${connection.target}:${connection.targetHandle ?? 'in'}`,
      source: connection.source,
      target: connection.target,
      sourceHandle: connection.sourceHandle,
      targetHandle: connection.targetHandle,
    };
    // one edge per (source handle) and per (target handle): replace existing
    const edges = get().edges.filter(
      (e) =>
        !(e.source === edge.source && (e.sourceHandle ?? 'out') === (edge.sourceHandle ?? 'out')) &&
        !(e.target === edge.target && (e.targetHandle ?? 'in') === (edge.targetHandle ?? 'in')),
    );
    set({ edges: [...edges, edge] });
  },
  addPart: (kind, position) => {
    const id = `${kind}-${nodeCounter++}`;
    const node: PartNode = {
      id,
      type: kind,
      position,
      data: defaultPartData(kind),
    };
    set({ nodes: [...get().nodes, node], selectedNodeId: id });
  },
  updateNodeData: (id, patch) =>
    set({
      nodes: get().nodes.map((n) =>
        n.id === id ? { ...n, data: { ...n.data, ...patch } as PartData } : n,
      ),
    }),
  setSelectedNode: (id) => set({ selectedNodeId: id }),
  deleteNode: (id) =>
    set({
      nodes: get().nodes.filter((n) => n.id !== id),
      edges: get().edges.filter((e) => e.source !== id && e.target !== id),
      selectedNodeId: get().selectedNodeId === id ? null : get().selectedNodeId,
    }),
  clearGraph: () => set({ nodes: [], edges: [], cycleResult: null, compileErrors: [] }),
  setGraph: (nodes, edges) => set({ nodes, edges, cycleResult: null, compileErrors: [] }),

  workerStatus: 'booting',
  workerError: null,
  fluids: [],
  initEngine: async () => {
    try {
      const fluids = await getEngine().ready();
      set({ workerStatus: 'ready', fluids });
    } catch (err) {
      set({ workerStatus: 'error', workerError: err instanceof Error ? err.message : String(err) });
    }
  },
  cycleResult: null,
  cycleRunning: false,
  compileErrors: [],
  domes: {},
  runCycle: async () => {
    const { nodes, edges } = get();
    const { spec, errors } = compileGraph(nodes, edges);
    set({ compileErrors: errors });
    if (!spec) return;
    set({ cycleRunning: true, workerStatus: 'busy' });
    try {
      const result = await getEngine().runCycle(spec);
      // fetch saturation domes for P-h diagrams (cached)
      const domes = { ...get().domes };
      for (const loop of spec.loops) {
        if (!domes[loop.refrigerant]) {
          try {
            domes[loop.refrigerant] = await getEngine().dome(loop.refrigerant);
          } catch {
            // dome failure shouldn't kill the run; results view handles absence
          }
        }
      }
      set({ cycleResult: result, domes, view: 'results' });
    } catch (err) {
      set({
        cycleResult: {
          ok: false,
          loops: [],
          netCapacity: 0,
          systemCOP: 0,
          iterations: 0,
          residual: 0,
          warnings: [],
          error: err instanceof Error ? err.message : String(err),
        },
      });
    } finally {
      set({ cycleRunning: false, workerStatus: 'ready' });
    }
  },

  plate: defaultPlate,
  setPlate: (patch) => set({ plate: { ...get().plate, ...patch } }),
  setPlateMesh: (mesh, name) =>
    set({
      plate: {
        ...get().plate,
        mesh,
        meshName: name,
        meshTriangles: mesh ? mesh.positions.length / 9 : 0,
        meshBounds: mesh ? meshBoundsOf(mesh) : null,
        result: null,
      },
    }),
  runPlate: async () => {
    const s = get();
    const p = s.plate;
    if (!p.mesh) return;
    set({ plate: { ...p, running: true, progress: { pct: null, note: 'starting' } } });
    try {
      const result = await getEngine().runPlate(
        {
          mesh: p.mesh,
          voxelSize: p.voxelSize,
          material: p.material,
          hCoolant: p.hCoolant,
          Tcoolant: s.effectiveTcoolant(),
          wettedMode: p.wettedMode,
          load: p.load,
        },
        (pct, note) => set({ plate: { ...get().plate, progress: { pct, note } } }),
      );
      set({ plate: { ...get().plate, result, running: false, progress: null } });
    } catch (err) {
      set({
        plate: {
          ...get().plate,
          running: false,
          progress: null,
          result: {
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
            error: err instanceof Error ? err.message : String(err),
          },
        },
      });
    }
  },
  effectiveTcoolant: () => {
    const s = get();
    if (s.plate.TcoolantMode === 'fromCycle') {
      const lowLoop = s.cycleResult?.ok ? s.cycleResult.loops[0] : undefined;
      if (lowLoop) return lowLoop.Te;
    }
    return s.plate.TcoolantManual;
  },
  totalLoad: () => get().plate.load.sources.reduce((acc, r) => acc + r.power, 0),

  serializeDesign: () => {
    const s = get();
    return JSON.stringify(
      {
        version: 1,
        app: 'cryobench',
        nodes: s.nodes,
        edges: s.edges,
        plate: {
          material: s.plate.material,
          hCoolant: s.plate.hCoolant,
          TcoolantMode: s.plate.TcoolantMode,
          TcoolantManual: s.plate.TcoolantManual,
          wettedMode: s.plate.wettedMode,
          voxelSize: s.plate.voxelSize,
          load: s.plate.load,
          meshName: s.plate.meshName, // mesh geometry itself is not serialized in v1
        },
      },
      (_k, v) => (v === Number.POSITIVE_INFINITY ? 'Infinity' : v),
      2,
    );
  },
  loadDesign: (json) => {
    try {
      const data = JSON.parse(json, (_k, v) => (v === 'Infinity' ? Number.POSITIVE_INFINITY : v));
      if (data?.app !== 'cryobench' || !Array.isArray(data.nodes) || !Array.isArray(data.edges)) {
        return { ok: false, error: 'Not a CryoBench design file' };
      }
      // keep node id counter ahead of loaded ids
      for (const n of data.nodes as PartNode[]) {
        const m = /-(\d+)$/.exec(n.id);
        if (m) nodeCounter = Math.max(nodeCounter, Number(m[1]) + 1);
      }
      set({
        nodes: data.nodes,
        edges: data.edges,
        cycleResult: null,
        compileErrors: [],
        selectedNodeId: null,
        plate: { ...get().plate, ...(data.plate ?? {}), mesh: get().plate.mesh, result: null },
      });
      return { ok: true };
    } catch (err) {
      return { ok: false, error: err instanceof Error ? err.message : String(err) };
    }
  },
}));

export { PART_LABELS };
