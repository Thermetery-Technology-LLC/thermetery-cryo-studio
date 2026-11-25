import type { AppStoreGet, AppStoreSet, GraphSlice } from './appStoreTypes';
import {
  addGraphPart,
  changeGraphEdges,
  changeGraphNodes,
  clearGraphState,
  connectGraph,
  deleteGraphNode,
  replaceGraphState,
  setGraphEdgeLine,
  updateGraphNodeData,
  type NodeIdAllocator,
} from './graphActions';
import { clearFreezeSide } from './freezeGuardSelectors';

export function createGraphSlice(
  set: AppStoreSet,
  get: AppStoreGet,
  nodeIds: NodeIdAllocator,
): GraphSlice {
  const invalidateInputs = (state: ReturnType<AppStoreGet>) => ({
    cycleInputRevision: state.cycleInputRevision + 1,
    plateInputRevision: state.plateInputRevision + 1,
  });
  return {
    nodes: [],
    edges: [],
    selectedNodeId: null,
    onNodesChange: (changes) => {
      const state = get();
      const patch = changeGraphNodes(state, changes);
      const structural = changes.some(
        (change) => change.type === 'add' || change.type === 'replace' || change.type === 'remove',
      );
      if (
        patch.nodes &&
        changes.some((change) => change.type === 'add' || change.type === 'replace')
      ) {
        nodeIds.observe(patch.nodes);
      }
      set(structural ? { ...patch, ...invalidateInputs(state) } : patch);
    },
    onEdgesChange: (changes) => {
      const state = get();
      const patch = changeGraphEdges(state, changes);
      const structural = changes.some(
        (change) => change.type === 'add' || change.type === 'replace' || change.type === 'remove',
      );
      set(structural ? { ...patch, ...invalidateInputs(state) } : patch);
    },
    onConnect: (connection) => {
      const state = get();
      set({ ...connectGraph(state, connection), ...invalidateInputs(state) });
    },
    addPart: (kind, position) => {
      const state = get();
      const id = nodeIds.next(kind);
      set({ ...addGraphPart(state, kind, position, id), ...invalidateInputs(state) });
    },
    setEdgeLine: (edgeId, line) => {
      const state = get();
      const patch = setGraphEdgeLine(state, edgeId, line);
      if (patch) set({ ...patch, ...invalidateInputs(state) });
    },
    updateNodeData: (id, patch) => {
      const state = get();
      set({ ...updateGraphNodeData(state, id, patch), ...invalidateInputs(state) });
    },
    setSelectedNode: (id) => set({ selectedNodeId: id }),
    deleteNode: (id) => {
      const state = get();
      set({ ...deleteGraphNode(state, id), ...invalidateInputs(state) });
    },
    clearGraph: () => {
      const state = get();
      set({
        ...clearGraphState(),
        ...invalidateInputs(state),
        // E17 W1: the graph is replaced wholesale, as by setGraph.
        freezeGuard: clearFreezeSide(state.freezeGuard, 'graph'),
      });
    },
    setGraph: (nodes, edges) => {
      const state = get();
      nodeIds.observe(nodes);
      set({
        ...replaceGraphState(nodes, edges),
        ...invalidateInputs(state),
        // E17 W1: a demo replaces the graph, so the loaded file's graph-side lists no longer apply.
        freezeGuard: clearFreezeSide(state.freezeGuard, 'graph'),
      });
    },
  };
}
