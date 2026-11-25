/** Public root-store contracts, factored as composable slices. */
import type { Connection, EdgeChange, NodeChange } from '@xyflow/react';
import type { StoreApi } from 'zustand';
import type {
  BathSpec,
  ChannelFlowSpec,
  FloodedPoolSpec,
  HeatSourceRect,
  LineSpec,
  SystemResult,
  TriangleMesh,
} from '../engine/types';
import type { FluidInfo, SaturationDome } from '../engine/props/api';
import type { EngineCoordinator, WorkerStatus } from './engineCoordinator';
import type { FreezeGuard } from './freezeGuardSelectors';
import type { PartData, PartEdge, PartKind, PartNode } from './graphTypes';
import type { PlateInputState } from './plateInput';
import type { MeshImportSettings, PlateMeshSessionState } from './plateMeshState';

export type AppView = 'builder' | 'workshop' | 'platelab' | 'results';

export interface PlateLabState extends PlateInputState, PlateMeshSessionState {
  running: boolean;
  progress: { pct: number | null; note: string } | null;
}

export interface ViewSlice {
  view: AppView;
  setView(v: AppView): void;
}

export interface GraphSlice {
  nodes: PartNode[];
  edges: PartEdge[];
  selectedNodeId: string | null;
  onNodesChange(changes: NodeChange<PartNode>[]): void;
  onEdgesChange(changes: EdgeChange<PartEdge>[]): void;
  onConnect(connection: Connection): void;
  addPart(kind: PartKind, position: { x: number; y: number }): void;
  setEdgeLine(edgeId: string, line: LineSpec | undefined): void;
  updateNodeData(id: string, patch: Partial<PartData>): void;
  setSelectedNode(id: string | null): void;
  deleteNode(id: string): void;
  clearGraph(): void;
  setGraph(nodes: PartNode[], edges: PartEdge[]): void;
}

export interface CycleSlice {
  engineCoordinator: EngineCoordinator;
  workerError: string | null;
  fluids: FluidInfo[];
  initEngine(): Promise<void>;
  /** Monotonic ownership version for graph/ambient inputs captured by a cycle run. */
  cycleInputRevision: number;
  cycleResult: SystemResult | null;
  cycleStale: boolean;
  compileErrors: string[];
  domes: Record<string, SaturationDome>;
  ambient: { T: number; relHumidity: number };
  setAmbient(patch: Partial<{ T: number; relHumidity: number }>): void;
  runCycle(opts?: { stay?: boolean }): Promise<void>;
}

export interface PlateSlice {
  plate: PlateLabState;
  /** Monotonic ownership version for every input captured by a plate run. */
  plateInputRevision: number;
  /** Merge editable solve inputs; mesh/result/progress state has dedicated owners. */
  setPlate(patch: Partial<Omit<PlateInputState, 'mesh'>>): void;
  /** Replace the load map and mirror its total into the first linked cold-plate node. */
  applyLoadSources(sources: HeatSourceRect[]): void;
  setPlateMesh(mesh: TriangleMesh | null, name: string | null): void;
  /** E7δ: seed the plate slice (mesh + config + bath keys) from a parametric design preset. */
  loadPlateDesignPreset(id: string): void;
  importPlateMesh(mesh: TriangleMesh, name: string): void;
  setMeshImport(patch: Partial<MeshImportSettings>): void;
  runPlate(): Promise<void>;
  effectiveTcoolant(): number;
  totalLoad(): number;
  effectiveChannelSpec(): ChannelFlowSpec | null;
  effectiveFloodedSpec(): FloodedPoolSpec | null;
  effectiveBathSpec(): BathSpec | null;
  applyPlateToLoop(): { ok: boolean; reason?: string };
}

export interface PersistenceSlice {
  /**
   * E17 W1: what the last loaded design file carries that the frozen web would drop on a save or
   * does not solve (freezeGuard.ts). Replaced by every load; a demo clears the graph side and a
   * plate preset clears the plate side.
   */
  freezeGuard: FreezeGuard;
  /** Throws the refusal reason (selectSaveFreezeBlock) while the guard refuses a save. */
  serializeDesign(): string;
  loadDesign(json: string): { ok: boolean; error?: string };
}

export type AppStore = ViewSlice & GraphSlice & CycleSlice & PlateSlice & PersistenceSlice;
export type AppStoreSet = StoreApi<AppStore>['setState'];
export type AppStoreGet = StoreApi<AppStore>['getState'];
export type { WorkerStatus };
