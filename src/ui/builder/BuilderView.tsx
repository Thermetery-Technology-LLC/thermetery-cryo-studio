/**
 * Builder view: part palette (left) · React Flow canvas (center) · inspector
 * (right), with a compile-diagnostics strip over the canvas. The graph itself
 * is store-controlled (nodes/edges/onNodesChange/... live in appStore).
 */
import { useCallback, useRef } from 'react';
import {
  Background,
  BackgroundVariant,
  Controls,
  MiniMap,
  ReactFlow,
  ReactFlowProvider,
  type Node,
} from '@xyflow/react';
import '@xyflow/react/dist/style.css';
import { useAppStore } from '../../store/appStore';
import type { PartNode } from '../../store/graphTypes';
import { nodeTypes } from './nodeTypes';
import { Palette } from './Palette';
import Inspector from './Inspector';
import './builder.css';

const MINIMAP_COLORS: Record<string, string> = {
  compressor: '#53d7f0',
  condenser: '#ff8a3d',
  evaporator: '#43d18a',
  coldplate: '#43d18a',
  txv: '#7e93a9',
  captube: '#7e93a9',
  cascadehx: '#b78cf5',
};

function CompileIssues() {
  const compileErrors = useAppStore((s) => s.compileErrors);
  if (compileErrors.length === 0) return null;
  return (
    <div className="compile-issues" role="alert">
      <span className="compile-issues__title">
        {compileErrors.length} issue{compileErrors.length === 1 ? '' : 's'}
      </span>
      <ul>
        {compileErrors.map((e) => (
          <li key={e}>{e}</li>
        ))}
      </ul>
    </div>
  );
}

function EmptyHint() {
  const empty = useAppStore((s) => s.nodes.length === 0);
  if (!empty) return null;
  return (
    <div className="canvas-empty-hint">
      <p>
        Add parts from the palette, then wire them <strong>out → in</strong> following the
        refrigerant flow:
      </p>
      <p className="canvas-empty-hint__loop">
        compressor → condenser → TXV / cap tube → evaporator / cold plate → compressor
      </p>
      <p>…or load a demo from the top bar.</p>
    </div>
  );
}

function BuilderCanvas() {
  const nodes = useAppStore((s) => s.nodes);
  const edges = useAppStore((s) => s.edges);
  const onNodesChange = useAppStore((s) => s.onNodesChange);
  const onEdgesChange = useAppStore((s) => s.onEdgesChange);
  const onConnect = useAppStore((s) => s.onConnect);
  const setSelectedNode = useAppStore((s) => s.setSelectedNode);
  const canvasRef = useRef<HTMLDivElement>(null);

  const onNodeClick = useCallback(
    (_ev: React.MouseEvent, node: Node) => setSelectedNode(node.id),
    [setSelectedNode],
  );
  const onPaneClick = useCallback(() => setSelectedNode(null), [setSelectedNode]);

  return (
    <>
      <Palette canvasRef={canvasRef} />
      <div className="builder-canvas" ref={canvasRef}>
        <ReactFlow
          nodes={nodes}
          edges={edges}
          nodeTypes={nodeTypes}
          onNodesChange={onNodesChange}
          onEdgesChange={onEdgesChange}
          onConnect={onConnect}
          onNodeClick={onNodeClick}
          onPaneClick={onPaneClick}
          fitView
          fitViewOptions={{ padding: 0.25, maxZoom: 1 }}
          minZoom={0.2}
          maxZoom={2}
          deleteKeyCode={['Delete', 'Backspace']}
          defaultEdgeOptions={{ type: 'smoothstep' }}
          colorMode="dark"
        >
          <Background variant={BackgroundVariant.Dots} gap={22} size={1.4} />
          <Controls showInteractive={false} />
          <MiniMap
            pannable
            zoomable
            nodeColor={(n: PartNode) => MINIMAP_COLORS[n.data.kind] ?? '#7e93a9'}
          />
        </ReactFlow>
        <EmptyHint />
        <CompileIssues />
      </div>
      <Inspector />
    </>
  );
}

export default function BuilderView() {
  return (
    <div className="builder-view">
      <ReactFlowProvider>
        <BuilderCanvas />
      </ReactFlowProvider>
    </div>
  );
}
