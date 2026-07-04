/**
 * Top-down 2D load-map editor (SVG, mm coordinates). Heat-source rects are
 * draggable (0.5 mm snap) and resizable via a corner grip; a side list edits
 * label + power. Presets from the plate engine are centered onto the plate
 * footprint. Every change is pushed to the store AND, when a coldplate node is
 * linked to the plate lab, mirrored into that node's Q so the load drives the cycle.
 */
import { useRef, useState } from 'react';
import type { HeatSourceRect } from '../../engine/types';
import { loadPresets } from '../../engine/plate';
import { useAppStore } from '../../store/appStore';
import { fmt, fmtMm, fmtQ, fromMm, toMm } from '../units';
import {
  centerPresetSources,
  clamp,
  fluxWcm2,
  SNAP_M,
  snapM,
  totalPower,
} from './geometry';
import NumberField from './NumberField';

interface DragState {
  idx: number;
  mode: 'move' | 'resize';
  startX: number; // svg mm
  startY: number; // svg mm
  orig: HeatSourceRect;
}

export default function LoadMapEditor() {
  const plate = useAppStore((s) => s.plate);
  const nodes = useAppStore((s) => s.nodes);
  const setPlate = useAppStore((s) => s.setPlate);
  const updateNodeData = useAppStore((s) => s.updateNodeData);

  const svgRef = useRef<SVGSVGElement>(null);
  const dragRef = useRef<DragState | null>(null);
  const [selected, setSelected] = useState<number | null>(null);
  const [presetId, setPresetId] = useState<string>('');
  const [presetPower, setPresetPower] = useState(400);
  const [presetWarn, setPresetWarn] = useState<string | null>(null);

  const bounds = plate.meshBounds;
  const plateW = bounds ? bounds[1][0] - bounds[0][0] : 0.06;
  const plateD = bounds ? bounds[1][1] - bounds[0][1] : 0.06;
  const Wmm = toMm(plateW);
  const Dmm = toMm(plateD);

  const sources = plate.load.sources;
  const total = totalPower(sources);

  const linkedNode = nodes.find(
    (n) => n.data.kind === 'coldplate' && n.data.linkedToPlateLab === true,
  );

  const applySources = (next: HeatSourceRect[]) => {
    setPlate({ load: { sources: next } });
    if (linkedNode) updateNodeData(linkedNode.id, { Q: totalPower(next) });
  };

  // --- svg pointer plumbing ---------------------------------------------------
  const svgPoint = (clientX: number, clientY: number): { x: number; y: number } => {
    const svg = svgRef.current;
    const ctm = svg?.getScreenCTM();
    if (!svg || !ctm) return { x: 0, y: 0 };
    const p = new DOMPoint(clientX, clientY).matrixTransform(ctm.inverse());
    return { x: p.x, y: p.y };
  };

  const startDrag = (
    e: React.PointerEvent<SVGGraphicsElement>,
    idx: number,
    mode: 'move' | 'resize',
  ) => {
    e.stopPropagation();
    e.currentTarget.setPointerCapture(e.pointerId);
    setSelected(idx);
    const p = svgPoint(e.clientX, e.clientY);
    dragRef.current = { idx, mode, startX: p.x, startY: p.y, orig: { ...sources[idx] } };
  };

  const moveDrag = (e: React.PointerEvent<SVGGraphicsElement>) => {
    const d = dragRef.current;
    if (!d || d.idx >= sources.length) return;
    const p = svgPoint(e.clientX, e.clientY);
    const dxM = fromMm(p.x - d.startX);
    const dyM = -fromMm(p.y - d.startY); // svg y is down, plate y is up
    const o = d.orig;
    const next = sources.slice();
    if (d.mode === 'move') {
      next[d.idx] = {
        ...o,
        x: clamp(snapM(o.x + dxM), 0, Math.max(0, plateW - o.w)),
        y: clamp(snapM(o.y + dyM), 0, Math.max(0, plateD - o.d)),
      };
    } else {
      next[d.idx] = {
        ...o,
        w: clamp(snapM(o.w + dxM), SNAP_M, Math.max(SNAP_M, plateW - o.x)),
        d: clamp(snapM(o.d + dyM), SNAP_M, Math.max(SNAP_M, plateD - o.y)),
      };
    }
    applySources(next);
  };

  const endDrag = () => {
    dragRef.current = null;
  };

  // --- list operations ----------------------------------------------------------
  const patchSource = (idx: number, patch: Partial<HeatSourceRect>) => {
    applySources(sources.map((s, i) => (i === idx ? { ...s, ...patch } : s)));
  };

  const addSource = () => {
    const w = Math.min(0.01, plateW);
    const d = Math.min(0.01, plateD);
    applySources([
      ...sources,
      {
        x: Math.max(0, snapM((plateW - w) / 2)),
        y: Math.max(0, snapM((plateD - d) / 2)),
        w,
        d,
        power: 100,
        label: `src ${sources.length + 1}`,
      },
    ]);
    setSelected(sources.length);
  };

  const duplicateSource = (idx: number) => {
    const s = sources[idx];
    const copy: HeatSourceRect = {
      ...s,
      x: clamp(snapM(s.x + 0.002), 0, Math.max(0, plateW - s.w)),
      y: clamp(snapM(s.y + 0.002), 0, Math.max(0, plateD - s.d)),
      label: s.label ? `${s.label} copy` : undefined,
    };
    applySources([...sources, copy]);
    setSelected(sources.length);
  };

  const removeSource = (idx: number) => {
    applySources(sources.filter((_, i) => i !== idx));
    setSelected(null);
  };

  const applyPreset = () => {
    const preset = loadPresets.find((p) => p.id === presetId);
    if (!preset) return;
    const built = preset.build(presetPower);
    const { sources: centered, fits } = centerPresetSources(
      built,
      preset.footprintW,
      preset.footprintD,
      plateW,
      plateD,
    );
    setPresetWarn(
      fits
        ? null
        : `Preset footprint ${fmtMm(preset.footprintW, 0)} × ${fmtMm(preset.footprintD, 0)} exceeds the plate (${fmtMm(plateW, 0)} × ${fmtMm(plateD, 0)}) — sources overhang the base.`,
    );
    applySources(centered);
    setSelected(null);
  };

  return (
    <section className="pl-panel">
      <div className="pl-panel-head">
        <h3>Heat load map</h3>
        {linkedNode ? (
          <span className="chip" title="Load total is mirrored into the linked Cold plate node's Q">
            → drives Cold plate node ({fmtQ(total)})
          </span>
        ) : null}
      </div>

      {!bounds ? (
        <p className="hint">No mesh loaded — editing on a default 60 × 60 mm footprint.</p>
      ) : null}

      <svg
        ref={svgRef}
        className="lm-svg"
        viewBox={`${-3} ${-3} ${Wmm + 6} ${Dmm + 6}`}
        preserveAspectRatio="xMidYMid meet"
        onPointerDown={() => setSelected(null)}
      >
        {/* plate footprint, top-down; svg y runs opposite to plate y */}
        <rect className="lm-outline" x={0} y={0} width={Wmm} height={Dmm} rx={1} />
        {sources.map((s, i) => {
          const sx = toMm(s.x);
          const sy = Dmm - toMm(s.y + s.d);
          const sw = Math.max(0.1, toMm(s.w));
          const sd = Math.max(0.1, toMm(s.d));
          const isSel = selected === i;
          return (
            <g key={i}>
              <rect
                className={`lm-rect${isSel ? ' selected' : ''}`}
                x={sx}
                y={sy}
                width={sw}
                height={sd}
                onPointerDown={(e) => startDrag(e, i, 'move')}
                onPointerMove={moveDrag}
                onPointerUp={endDrag}
                onPointerCancel={endDrag}
              />
              <text className="lm-label" x={sx + sw / 2} y={sy + sd / 2}>
                {s.label ?? `src ${i + 1}`}
              </text>
              {/* corner grip at plate-local (x+w, y+d) = svg top-right */}
              <rect
                className="lm-grip"
                x={sx + sw - 1}
                y={sy - 1}
                width={2}
                height={2}
                onPointerDown={(e) => startDrag(e, i, 'resize')}
                onPointerMove={moveDrag}
                onPointerUp={endDrag}
                onPointerCancel={endDrag}
              />
            </g>
          );
        })}
      </svg>

      <div className="lm-preset-row">
        <select
          value={presetId}
          aria-label="Load preset"
          onChange={(e) => setPresetId(e.currentTarget.value)}
        >
          <option value="">Preset…</option>
          {loadPresets.map((p) => (
            <option key={p.id} value={p.id} title={p.description}>
              {p.name}
            </option>
          ))}
        </select>
        <NumberField
          value={presetPower}
          digits={0}
          min={1}
          max={100000}
          step={50}
          suffix="W"
          ariaLabel="Preset total power"
          onCommit={setPresetPower}
        />
        <button type="button" className="pl-btn" disabled={presetId === ''} onClick={applyPreset}>
          Apply
        </button>
      </div>
      {loadPresets.length === 0 ? (
        <p className="hint">No presets available (plate engine not loaded).</p>
      ) : null}
      {presetWarn ? <p className="warn-text">{presetWarn}</p> : null}

      <div className="src-list">
        {sources.map((s, i) => (
          <div
            key={i}
            className={`src-row${selected === i ? ' selected' : ''}`}
            onClick={() => setSelected(i)}
          >
            <input
              type="text"
              value={s.label ?? ''}
              placeholder={`src ${i + 1}`}
              aria-label={`Source ${i + 1} label`}
              onChange={(e) => patchSource(i, { label: e.currentTarget.value })}
            />
            <NumberField
              value={s.power}
              digits={1}
              min={0}
              max={100000}
              step={10}
              suffix="W"
              ariaLabel={`Source ${i + 1} power`}
              onCommit={(p) => patchSource(i, { power: p })}
            />
            <span className="src-actions">
              <button
                type="button"
                className="icon-btn"
                title="Duplicate source"
                onClick={(e) => {
                  e.stopPropagation();
                  duplicateSource(i);
                }}
              >
                dup
              </button>
              <button
                type="button"
                className="icon-btn"
                title="Remove source"
                onClick={(e) => {
                  e.stopPropagation();
                  removeSource(i);
                }}
              >
                ×
              </button>
            </span>
            <span className="src-meta">
              {fmtMm(s.w, 1)} × {fmtMm(s.d, 1)} @ ({fmtMm(s.x, 1)}, {fmtMm(s.y, 1)}) —{' '}
              {fmt(fluxWcm2(s), 1)} W/cm²
            </span>
          </div>
        ))}
        {sources.length === 0 ? <p className="hint">No heat sources — add one below.</p> : null}
      </div>

      <div className="lm-footer">
        <button type="button" className="pl-btn ghost" onClick={addSource}>
          + Add source
        </button>
        <span className="lm-total mono">Total: {fmtQ(total)}</span>
      </div>
    </section>
  );
}
