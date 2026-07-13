/** Stable React Flow registry kept outside the component-only module for fast refresh. */
import type { NodeTypes } from '@xyflow/react';

import {
  CapTubeNode,
  CascadeHxNode,
  ColdPlateNode,
  CompressorNode,
  CondenserNode,
  EvaporatorNode,
  TxvNode,
} from './nodes';

export const nodeTypes: NodeTypes = {
  compressor: CompressorNode,
  condenser: CondenserNode,
  evaporator: EvaporatorNode,
  coldplate: ColdPlateNode,
  txv: TxvNode,
  captube: CapTubeNode,
  cascadehx: CascadeHxNode,
};
