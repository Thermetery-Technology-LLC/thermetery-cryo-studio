/**
 * Custom React Flow node components — one per PartKind.
 * Compact dark cards: icon + name + 1-2 key figures.
 * Handles: target 'in' (left), source 'out' (right);
 * cascadehx: 'hot-in' left-top, 'hot-out' right-top, 'cold-in' right-bottom,
 * 'cold-out' left-bottom (hot = --hot, cold = --accent).
 */
import { memo, type ReactNode } from 'react';
import { Handle, Position, type NodeProps, type NodeTypes } from '@xyflow/react';
import type {
  CapTubeData,
  CascadeHxData,
  ColdPlateData,
  CompressorData,
  CondenserData,
  EvaporatorData,
  PartKind,
  TxvData,
} from '../../store/graphTypes';
import { PART_LABELS } from '../../store/graphTypes';
import { fmt, fmtK, fmtMm, fmtQ, fmtUA, toCm3 } from '../units';
import { PartIcon } from './icons';

function nodeTitle(kind: PartKind, id: string): string {
  const m = /-(\d+)$/.exec(id);
  return m ? `${PART_LABELS[kind]} ${m[1]}` : PART_LABELS[kind];
}

function Shell({
  kind,
  id,
  selected,
  children,
}: {
  kind: PartKind;
  id: string;
  selected?: boolean;
  children: ReactNode;
}) {
  return (
    <div className={`part-node part-node--${kind}${selected ? ' is-selected' : ''}`}>
      <div className="part-node__head">
        <span className="part-node__icon">
          <PartIcon kind={kind} />
        </span>
        <span className="part-node__title">{nodeTitle(kind, id)}</span>
      </div>
      <div className="part-node__body">{children}</div>
    </div>
  );
}

function InOut() {
  return (
    <>
      <Handle type="target" position={Position.Left} id="in" className="port--cold" />
      <Handle type="source" position={Position.Right} id="out" className="port--cold" />
    </>
  );
}

const CompressorNode = memo(function CompressorNode({ id, data, selected }: NodeProps) {
  const d = data as CompressorData;
  return (
    <Shell kind="compressor" id={id} selected={selected}>
      <span className="fluid-chip">{d.refrigerant || '—'}</span>
      <span className="fig">{fmt(toCm3(d.displacement), 1)} cm³/rev</span>
      <InOut />
    </Shell>
  );
});

const CondenserNode = memo(function CondenserNode({ id, data, selected }: NodeProps) {
  const d = data as CondenserData;
  return (
    <Shell kind="condenser" id={id} selected={selected}>
      <span className="fig">UA {fmtUA(d.UA, 0)}</span>
      <InOut />
    </Shell>
  );
});

const EvaporatorNode = memo(function EvaporatorNode({ id, data, selected }: NodeProps) {
  const d = data as EvaporatorData;
  return (
    <Shell kind="evaporator" id={id} selected={selected}>
      <span className="fig">UA {fmtUA(d.UA, 0)}</span>
      <InOut />
    </Shell>
  );
});

const ColdPlateNode = memo(function ColdPlateNode({ id, data, selected }: NodeProps) {
  const d = data as ColdPlateData;
  return (
    <Shell kind="coldplate" id={id} selected={selected}>
      <span className="fig fig--hot">{fmtQ(d.Q)}</span>
      {d.linkedToPlateLab && (
        <span className="fig fig--linked" title="Q driven by the Plate Lab load map">
          ⛓ plate lab
        </span>
      )}
      <InOut />
    </Shell>
  );
});

const TxvNode = memo(function TxvNode({ id, data, selected }: NodeProps) {
  const d = data as TxvData;
  return (
    <Shell kind="txv" id={id} selected={selected}>
      <span className="fig">SH {fmtK(d.superheat)}</span>
      <InOut />
    </Shell>
  );
});

const CapTubeNode = memo(function CapTubeNode({ id, data, selected }: NodeProps) {
  const d = data as CapTubeData;
  return (
    <Shell kind="captube" id={id} selected={selected}>
      <span className="fig">
        ⌀{fmtMm(d.diameter, 2)} × {fmt(d.length, 2)} m
      </span>
      <InOut />
    </Shell>
  );
});

const CascadeHxNode = memo(function CascadeHxNode({ id, data, selected }: NodeProps) {
  const d = data as CascadeHxData;
  return (
    <div
      className={`part-node part-node--cascadehx${selected ? ' is-selected' : ''}`}
    >
      <div className="part-node__head">
        <span className="part-node__icon">
          <PartIcon kind="cascadehx" />
        </span>
        <span className="part-node__title">{nodeTitle('cascadehx', id)}</span>
      </div>
      <div className="part-node__body part-node__body--hx">
        <div className="hx-row">
          <span className="hx-side hx-side--hot">HOT · low stage</span>
          <span className="hx-arrow hx-arrow--hot">→</span>
        </div>
        <div className="hx-row hx-row--mid">
          <span className="fig">UA {fmtUA(d.UA, 0)}</span>
        </div>
        <div className="hx-row">
          <span className="hx-arrow hx-arrow--cold">←</span>
          <span className="hx-side hx-side--cold">COLD · high stage</span>
        </div>
      </div>
      <Handle type="target" position={Position.Left} id="hot-in" className="port--hot" style={{ top: '34%' }} />
      <Handle type="source" position={Position.Right} id="hot-out" className="port--hot" style={{ top: '34%' }} />
      <Handle type="target" position={Position.Right} id="cold-in" className="port--cold" style={{ top: '82%' }} />
      <Handle type="source" position={Position.Left} id="cold-out" className="port--cold" style={{ top: '82%' }} />
    </div>
  );
});

export const nodeTypes: NodeTypes = {
  compressor: CompressorNode,
  condenser: CondenserNode,
  evaporator: EvaporatorNode,
  coldplate: ColdPlateNode,
  txv: TxvNode,
  captube: CapTubeNode,
  cascadehx: CascadeHxNode,
};
