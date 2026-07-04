/**
 * STUB — replaced by the builder agent.
 * Compiles the React Flow graph into a SystemSpec (see ARCHITECTURE.md "Graph → SystemSpec").
 * Returns spec:null plus human-readable errors when the graph is not a valid system.
 */
import type { CompileOutput, PartEdge, PartNode } from '../../store/graphTypes';

export function compileGraph(nodes: PartNode[], edges: PartEdge[]): CompileOutput {
  void nodes;
  void edges;
  return { spec: null, errors: ['Builder not implemented yet'] };
}
