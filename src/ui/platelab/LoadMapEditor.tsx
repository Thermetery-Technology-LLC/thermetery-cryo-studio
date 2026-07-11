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
  groupMoveDelta,
  marqueeHits,
  SNAP_M,
  snapM,
  totalPower,
} from './geometry';
import NumberField from './NumberField';

/** Movement threshold (svg mm) below which a pointer gesture counts as a click. */
const CLICK_EPS_MM = 0.5;

interface DragMember {
  idx: number;
  orig: HeatSourceRect;
}

interface DragState {
  idx: number; // grabbed rect (resize target / move anchor)
  mode: 'move' | 'resize';
  startX: number; // svg mm
  startY: number; // svg mm
  orig: HeatSourceRect; // grabbed rect's original geometry (resize uses this)
  members: DragMember[]; // rects translated by a move (single or whole selection)
  moved: boolean; // exceeded CLICK_EPS_MM at least once
  collapseTo: number | null; // on a no-move click of a group member, single-select this
}

interface MarqueeState {
  x0: number; // svg mm
  y0: number;
  x1: number;
  y1: number;
}

interface MarqueeDrag {
  startX: number; // svg mm
  startY: number;
  additive: boolean; // ctrl/meta held at start → union with existing selection
  moved: boolean;
}

export default function LoadMapEditor() {
  const plate = useAppStore((s) => s.plate);
  const nodes = useAppStore((s) => s.nodes);
  const setPlate = useAppStore((s) => s.setPlate);
  const updateNodeData = useAppStore((s) => s.updateNodeData);

  const svgRef = useRef<SVGSVGElement>(null);
  const dragRef = useRef<DragState | null>(null);
  const marqueeRef = useRef<MarqueeDrag | null>(null);
  const [selected, setSelected] = useState<Set<number>>(() => new Set());
  const [marquee, setMarquee] = useState<MarqueeState | null>(null);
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

  const toggleSelected = (idx: number) => {
    setSelected((prev) => {
      const next = new Set(prev);
      if (next.has(idx)) next.delete(idx);
      else next.add(idx);
      return next;
    });
  };

  const startDrag = (
    e: React.PointerEvent<SVGGraphicsElement>,
    idx: number,
    mode: 'move' | 'resize',
  ) => {
    e.stopPropagation();
    e.currentTarget.setPointerCapture(e.pointerId);
    const p = svgPoint(e.clientX, e.clientY);

    // Resize grips affect only their own rect and never touch the selection.
    if (mode === 'resize') {
      dragRef.current = {
        idx,
        mode,
        startX: p.x,
        startY: p.y,
        orig: { ...sources[idx] },
        members: [{ idx, orig: { ...sources[idx] } }],
        moved: false,
        collapseTo: null,
      };
      return;
    }

    // Ctrl/meta-click toggles membership; it is a selection edit, not a drag.
    if (e.ctrlKey || e.metaKey) {
      toggleSelected(idx);
      return;
    }

    const inGroup = selected.has(idx) && selected.size > 1;
    if (inGroup) {
      // Group move: translate every selected rect. A no-move click collapses to
      // single-select (today's plain-click behavior on a group member).
      const members: DragMember[] = [...selected]
        .filter((i) => i < sources.length)
        .map((i) => ({ idx: i, orig: { ...sources[i] } }));
      dragRef.current = {
        idx,
        mode,
        startX: p.x,
        startY: p.y,
        orig: { ...sources[idx] },
        members,
        moved: false,
        collapseTo: idx,
      };
    } else {
      // Plain click / single move: select just this rect and move it alone.
      setSelected(new Set([idx]));
      dragRef.current = {
        idx,
        mode,
        startX: p.x,
        startY: p.y,
        orig: { ...sources[idx] },
        members: [{ idx, orig: { ...sources[idx] } }],
        moved: false,
        collapseTo: null,
      };
    }
  };

  const moveDrag = (e: React.PointerEvent<SVGGraphicsElement>) => {
    const d = dragRef.current;
    if (!d || d.idx >= sources.length) return;
    const p = svgPoint(e.clientX, e.clientY);
    const dxMm = p.x - d.startX;
    const dyMm = p.y - d.startY;
    if (!d.moved && Math.hypot(dxMm, dyMm) >= CLICK_EPS_MM) d.moved = true;
    const dxM = fromMm(dxMm);
    const dyM = -fromMm(dyMm); // svg y is down, plate y is up
    const next = sources.slice();
    if (d.mode === 'resize') {
      const o = d.orig;
      next[d.idx] = {
        ...o,
        w: clamp(snapM(o.w + dxM), SNAP_M, Math.max(SNAP_M, plateW - o.x)),
        d: clamp(snapM(o.d + dyM), SNAP_M, Math.max(SNAP_M, plateD - o.y)),
      };
    } else {
      // Rigid group translation: snap anchored to the grabbed rect (its landing
      // position matches the single-rect path exactly), clamped to the group.
      const { dx, dy } = groupMoveDelta(
        d.orig,
        d.members.map((m) => m.orig),
        dxM,
        dyM,
        plateW,
        plateD,
      );
      for (const m of d.members) {
        if (m.idx >= next.length) continue;
        next[m.idx] = { ...m.orig, x: m.orig.x + dx, y: m.orig.y + dy };
      }
    }
    applySources(next);
  };

  const endDrag = () => {
    const d = dragRef.current;
    dragRef.current = null;
    if (d && d.mode === 'move' && !d.moved && d.collapseTo !== null) {
      setSelected(new Set([d.collapseTo]));
    }
  };

  // --- svg background: marquee select / click-to-clear --------------------------
  const startMarquee = (e: React.PointerEvent<SVGSVGElement>) => {
    const p = svgPoint(e.clientX, e.clientY);
    e.currentTarget.setPointerCapture(e.pointerId);
    marqueeRef.current = {
      startX: p.x,
      startY: p.y,
      additive: e.ctrlKey || e.metaKey,
      moved: false,
    };
    setMarquee({ x0: p.x, y0: p.y, x1: p.x, y1: p.y });
  };

  const moveMarquee = (e: React.PointerEvent<SVGSVGElement>) => {
    const m = marqueeRef.current;
    if (!m) return;
    const p = svgPoint(e.clientX, e.clientY);
    if (!m.moved && Math.hypot(p.x - m.startX, p.y - m.startY) >= CLICK_EPS_MM) m.moved = true;
    setMarquee({ x0: m.startX, y0: m.startY, x1: p.x, y1: p.y });
  };

  const endMarquee = (e: React.PointerEvent<SVGSVGElement>) => {
    const m = marqueeRef.current;
    marqueeRef.current = null;
    setMarquee(null);
    if (!m) return;
    if (!m.moved) {
      // Bare background click clears the selection (today's behavior); a
      // ctrl-held click preserves it.
      if (!m.additive) setSelected(new Set());
      return;
    }
    const p = svgPoint(e.clientX, e.clientY);
    // Intersection runs in svg-mm space; the y-flip + min-visual-size AABB
    // construction lives in the unit-tested marqueeHits helper.
    const band = {
      x: Math.min(m.startX, p.x),
      y: Math.min(m.startY, p.y),
      w: Math.abs(p.x - m.startX),
      d: Math.abs(p.y - m.startY),
    };
    const hits = marqueeHits(band, sources, Dmm);
    if (m.additive) setSelected((prev) => new Set([...prev, ...hits]));
    else setSelected(hits);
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
    setSelected(new Set([sources.length]));
  };

  // Commit a typed geometry field, snapping + clamping exactly like the drag path.
  const commitX = (idx: number, mm: number) => {
    const s = sources[idx];
    patchSource(idx, { x: clamp(snapM(fromMm(mm)), 0, Math.max(0, plateW - s.w)) });
  };
  const commitY = (idx: number, mm: number) => {
    const s = sources[idx];
    patchSource(idx, { y: clamp(snapM(fromMm(mm)), 0, Math.max(0, plateD - s.d)) });
  };
  const commitW = (idx: number, mm: number) => {
    const s = sources[idx];
    patchSource(idx, { w: clamp(snapM(fromMm(mm)), SNAP_M, Math.max(SNAP_M, plateW - s.x)) });
  };
  const commitD = (idx: number, mm: number) => {
    const s = sources[idx];
    patchSource(idx, { d: clamp(snapM(fromMm(mm)), SNAP_M, Math.max(SNAP_M, plateD - s.y)) });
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
    setSelected(new Set([sources.length]));
  };

  const removeSource = (idx: number) => {
    applySources(sources.filter((_, i) => i !== idx));
    // Reindex the surviving selection past the removed row (keeps the rest of a
    // multi-selection selected; no stale indices).
    setSelected(
      (prev) => new Set([...prev].filter((i) => i !== idx).map((i) => (i > idx ? i - 1 : i))),
    );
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
    setSelected(new Set());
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
        onPointerDown={startMarquee}
        onPointerMove={moveMarquee}
        onPointerUp={endMarquee}
        onPointerCancel={endMarquee}
      >
        {/* plate footprint, top-down; svg y runs opposite to plate y */}
        <rect className="lm-outline" x={0} y={0} width={Wmm} height={Dmm} rx={1} />
        {sources.map((s, i) => {
          const sx = toMm(s.x);
          const sy = Dmm - toMm(s.y + s.d);
          const sw = Math.max(0.1, toMm(s.w));
          const sd = Math.max(0.1, toMm(s.d));
          const isSel = selected.has(i);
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
        {marquee ? (
          <rect
            className="lm-marquee"
            x={Math.min(marquee.x0, marquee.x1)}
            y={Math.min(marquee.y0, marquee.y1)}
            width={Math.abs(marquee.x1 - marquee.x0)}
            height={Math.abs(marquee.y1 - marquee.y0)}
          />
        ) : null}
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
            className={`src-row${selected.has(i) ? ' selected' : ''}`}
            onClick={(e) => {
              if (e.ctrlKey || e.metaKey) toggleSelected(i);
              else setSelected(new Set([i]));
            }}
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
            <div className="src-geom" onClick={(e) => e.stopPropagation()}>
              <label className="src-geom-cell">
                <span>x</span>
                <NumberField
                  value={toMm(s.x)}
                  digits={1}
                  min={0}
                  step={0.5}
                  suffix="mm"
                  ariaLabel={`Source ${i + 1} x`}
                  onCommit={(mm) => commitX(i, mm)}
                />
              </label>
              <label className="src-geom-cell">
                <span>y</span>
                <NumberField
                  value={toMm(s.y)}
                  digits={1}
                  min={0}
                  step={0.5}
                  suffix="mm"
                  ariaLabel={`Source ${i + 1} y`}
                  onCommit={(mm) => commitY(i, mm)}
                />
              </label>
              <label className="src-geom-cell">
                <span>w</span>
                <NumberField
                  value={toMm(s.w)}
                  digits={1}
                  min={0}
                  step={0.5}
                  suffix="mm"
                  ariaLabel={`Source ${i + 1} width`}
                  onCommit={(mm) => commitW(i, mm)}
                />
              </label>
              <label className="src-geom-cell">
                <span>d</span>
                <NumberField
                  value={toMm(s.d)}
                  digits={1}
                  min={0}
                  step={0.5}
                  suffix="mm"
                  ariaLabel={`Source ${i + 1} depth`}
                  onCommit={(mm) => commitD(i, mm)}
                />
              </label>
              {/* E5/α: R″ contact resistance in vendor-datasheet units. Display `?? 0`,
                  commit >0 else clear — the refrigerantCharge canonical-absent pattern
                  (0 = direct contact ⇒ absent key ⇒ pre-E5-identical results). */}
              <label className="src-geom-cell src-rcell" title="0 = direct contact (no IHS/TIM stack)">
                <span>R″</span>
                <NumberField
                  value={s.contactResistance ?? 0}
                  digits={1}
                  min={0}
                  step={5}
                  suffix="K·mm²/W"
                  ariaLabel={`Source ${i + 1} contact resistance`}
                  onCommit={(v) => patchSource(i, { contactResistance: v > 0 ? v : undefined })}
                />
              </label>
            </div>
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
