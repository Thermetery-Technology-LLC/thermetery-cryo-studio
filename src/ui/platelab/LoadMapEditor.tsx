/**
 * Top-down 2D load-map editor (SVG, mm coordinates). Heat-source rects are
 * draggable (0.5 mm snap) and resizable via a corner grip; a side list edits
 * label + power. Presets from the plate engine are centered onto the plate
 * footprint. Interaction and edit policy live in loadMapModel; this component
 * only binds SVG/DOM events, renders, and dispatches committed source arrays.
 */
import { useRef, useState, type PointerEvent } from 'react';
import type { HeatSourceRect, TecStageSpec } from '../../engine/types';
import { loadPresets } from '../../engine/plate';
import {
  contactMaterials,
  contactStackBreakdown,
  contactStackMeshed,
  defaultIhs,
  type ContactStackInputs,
} from '../../engine/plate/contactMaterials';
import { useAppStore } from '../../store/appStore';
import { fmt, fmtMm, fmtQ, toMm } from '../units';
import { fluxWcm2, totalPower } from './geometry';
import {
  applyLoadPreset,
  beginDrag,
  beginMarquee,
  centerIhsBlock,
  classifyRectSlab,
  defaultIhsBlock,
  dragSources,
  endDrag,
  endMarquee,
  initialLoadMapUiState,
  ihsSvgRect,
  marqueeBand,
  moveMarquee,
  plateFootprint,
  reindexAfterRemove,
  selectSource,
  sourceSvgRect,
  withAddedSource,
  withDuplicatedSource,
  withIhsBlockGeom,
  withIhsBlockThickness,
  withoutSource,
  withPatchedSource,
  withPatchedTec,
  withToggledTec,
  withTypedGeom,
  type IhsGeomField,
  type LoadMapDragMode,
  type LoadMapUiState,
} from './loadMapModel';
import NumberField from './NumberField';

/** E5β stack-calculator UI state: ONE calculator instance, opened per source row. Stateless
 * convenience (D-E5-2) — inputs are component-local, NOT persisted (recorded decision); they
 * survive row switches, and any structural change (add/dup/remove/preset) closes the panel. */
interface StackCalcUiState extends ContactStackInputs {
  openFor: number | null;
  /** E8β (D-E8-3): meshed mode — the IHS layer writes ihsBlock.thicknessMm, the TIMs write the
   * per-source split tim1R/tim2R. Off ⇒ the lumped mode (composes one R″, arbitrary stacks). */
  meshed: boolean;
}

const initialStackCalcState: StackCalcUiState = {
  openFor: null,
  meshed: false,
  tim1Id: 'arctic-mx4',
  tim1BltMm: 0.05,
  ihsOn: false,
  ihsThicknessMm: defaultIhs.thicknessMm,
  ihsKWmK: defaultIhs.kWmK,
  tim2On: false,
  tim2Id: 'arctic-mx4',
  tim2BltMm: 0.05,
};

export default function LoadMapEditor() {
  const plate = useAppStore((s) => s.plate);
  const nodes = useAppStore((s) => s.nodes);
  const applySources = useAppStore((s) => s.applyLoadSources);
  const setPlate = useAppStore((s) => s.setPlate);

  const svgRef = useRef<SVGSVGElement>(null);
  const [ui, setUi] = useState(initialLoadMapUiState);
  const uiRef = useRef<LoadMapUiState>(ui);
  const [calc, setCalc] = useState<StackCalcUiState>(initialStackCalcState);
  // Table + arithmetic live in the engine (contactMaterials.ts) — never re-derived here.
  const calcBreakdown = calc.openFor !== null && !calc.meshed ? contactStackBreakdown(calc) : null;
  const calcMeshed = calc.openFor !== null && calc.meshed ? contactStackMeshed(calc) : null;

  const commitUi = (next: LoadMapUiState) => {
    uiRef.current = next;
    setUi(next);
  };

  const bounds = plate.meshBounds;
  const { W: plateW, D: plateD } = plateFootprint(bounds);
  const Wmm = toMm(plateW);
  const Dmm = toMm(plateD);

  const sources = plate.load.sources;
  const total = totalPower(sources);

  // E8β meshed-IHS block (D-E8-1/2): one slab per plate, edited here alongside the load map.
  // D-E8γ-3: the slab is supported in EVERY wetted mode (the base-wetting restriction is retired).
  const ihsBlock = plate.ihsBlock;
  const ihsActive = ihsBlock !== undefined;

  const linkedNode = nodes.find(
    (n) => n.data.kind === 'coldplate' && n.data.linkedToPlateLab === true,
  );

  // --- svg pointer plumbing ---------------------------------------------------
  const svgPoint = (clientX: number, clientY: number): { x: number; y: number } => {
    const svg = svgRef.current;
    const ctm = svg?.getScreenCTM();
    if (!svg || !ctm) return { x: 0, y: 0 };
    const p = new DOMPoint(clientX, clientY).matrixTransform(ctm.inverse());
    return { x: p.x, y: p.y };
  };

  const startDrag = (
    e: PointerEvent<SVGGraphicsElement>,
    idx: number,
    mode: LoadMapDragMode,
  ) => {
    e.stopPropagation();
    e.currentTarget.setPointerCapture(e.pointerId);
    const p = svgPoint(e.clientX, e.clientY);
    commitUi(
      beginDrag(uiRef.current, sources, idx, mode, e.ctrlKey || e.metaKey, p.x, p.y),
    );
  };

  const moveDrag = (e: PointerEvent<SVGGraphicsElement>) => {
    const p = svgPoint(e.clientX, e.clientY);
    const transition = dragSources(uiRef.current, sources, p.x, p.y, plateW, plateD);
    commitUi(transition.state);
    if (transition.sources) applySources(transition.sources);
  };

  const finishDrag = () => {
    commitUi(endDrag(uiRef.current));
  };

  // --- svg background: marquee select / click-to-clear --------------------------
  const startMarquee = (e: PointerEvent<SVGSVGElement>) => {
    const p = svgPoint(e.clientX, e.clientY);
    e.currentTarget.setPointerCapture(e.pointerId);
    commitUi(beginMarquee(uiRef.current, e.ctrlKey || e.metaKey, p.x, p.y));
  };

  const moveMarqueeEvent = (e: PointerEvent<SVGSVGElement>) => {
    const p = svgPoint(e.clientX, e.clientY);
    commitUi(moveMarquee(uiRef.current, p.x, p.y));
  };

  const finishMarquee = (e: PointerEvent<SVGSVGElement>) => {
    const p = svgPoint(e.clientX, e.clientY);
    commitUi(endMarquee(uiRef.current, sources, Dmm, p.x, p.y));
  };

  // --- list operations ----------------------------------------------------------
  const patchSource = (idx: number, patch: Partial<HeatSourceRect>) => {
    const next = withPatchedSource(sources, idx, patch);
    if (next) applySources(next);
  };

  // E7γ TEC stage (D-E7-11): toggle a Peltier stage on a source, or patch its datasheet maxima.
  const toggleTec = (idx: number, enabled: boolean) => {
    const next = withToggledTec(sources, idx, enabled);
    if (next) applySources(next);
  };

  const patchTec = (idx: number, patch: Partial<TecStageSpec>) => {
    const next = withPatchedTec(sources, idx, patch);
    if (next) applySources(next);
  };

  const addSource = () => {
    applySources(withAddedSource(sources, plateW, plateD));
    commitUi({ ...uiRef.current, selected: new Set([sources.length]) });
    setCalc((c) => ({ ...c, openFor: null })); // structural change closes the stack calculator
  };

  const commitGeometry = (idx: number, field: 'x' | 'y' | 'w' | 'd', mm: number) => {
    const next = withTypedGeom(sources, idx, field, mm, plateW, plateD);
    if (next) applySources(next);
  };

  const duplicateSource = (idx: number) => {
    applySources(withDuplicatedSource(sources, idx, plateW, plateD));
    commitUi({ ...uiRef.current, selected: new Set([sources.length]) });
    setCalc((c) => ({ ...c, openFor: null })); // structural change closes the stack calculator
  };

  const removeSource = (idx: number) => {
    applySources(withoutSource(sources, idx));
    commitUi({ ...uiRef.current, selected: reindexAfterRemove(uiRef.current.selected, idx) });
    setCalc((c) => ({ ...c, openFor: null })); // structural change closes the stack calculator
  };

  const applyPreset = () => {
    const application = applyLoadPreset(
      uiRef.current.presetId,
      uiRef.current.presetPower,
      plateW,
      plateD,
    );
    if (!application) return;
    applySources(application.sources);
    // E8/β (D-E8-6): seed the meshed slab UNCONDITIONALLY (mirror of native loadmap_editor.cpp) —
    // a slab-bearing preset sets it, a lumped preset clears any prior slab (α-remediated discipline).
    setPlate({ ihsBlock: application.ihsBlock });
    commitUi({ ...uiRef.current, selected: new Set(), presetWarn: application.warn });
    setCalc((c) => ({ ...c, openFor: null })); // structural change closes the stack calculator
  };

  // E8/β (D-E8-6): selecting a preset seeds its default total power into the preset-power field
  // (Threadripper → 1400 W, the user operating point); presets without a default leave it as-is.
  const selectPreset = (presetId: string) => {
    const preset = loadPresets.find((p) => p.id === presetId);
    commitUi({
      ...uiRef.current,
      presetId,
      presetPower: preset?.defaultPower ?? uiRef.current.presetPower,
    });
  };

  // E8β meshed-IHS block handlers (D-E8-1/2). Toggle seeds a default footprint over the sources /
  // clears; footprint + thickness commit snap+clamp through the pure model.
  const toggleIhs = (enabled: boolean) => {
    setPlate({ ihsBlock: enabled ? defaultIhsBlock(sources, plateW, plateD) : undefined });
  };
  const commitIhsGeom = (field: IhsGeomField, mm: number) => {
    if (!ihsBlock) return;
    setPlate({ ihsBlock: withIhsBlockGeom(ihsBlock, field, mm, plateW, plateD) });
  };
  const commitIhsThickness = (mm: number) => {
    if (!ihsBlock) return;
    setPlate({ ihsBlock: withIhsBlockThickness(ihsBlock, mm) });
  };
  const centerIhs = () => {
    if (!ihsBlock) return;
    setPlate({ ihsBlock: centerIhsBlock(ihsBlock, plateW, plateD) });
  };

  // E8β (D-E8-3) meshed calculator apply: the IHS layer writes the mesh slab thickness (seeding a
  // default footprint over the sources when none exists yet); the TIM layers write this source's
  // split tim1R/tim2R (clearing any lumped R″ — the two representations never mix on one source).
  const applyMeshedStack = (idx: number) => {
    const meshed = contactStackMeshed(calc);
    if (!meshed) return;
    const nextIhs = ihsBlock
      ? { ...ihsBlock, thicknessMm: meshed.thicknessMm }
      : { ...defaultIhsBlock(sources, plateW, plateD), thicknessMm: meshed.thicknessMm };
    setPlate({ ihsBlock: nextIhs });
    patchSource(idx, {
      tim1R: meshed.tim1R > 0 ? meshed.tim1R : undefined,
      tim2R: meshed.tim2R > 0 ? meshed.tim2R : undefined,
      contactResistance: undefined,
    });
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
        onPointerMove={moveMarqueeEvent}
        onPointerUp={finishMarquee}
        onPointerCancel={finishMarquee}
      >
        {/* plate footprint, top-down; svg y runs opposite to plate y */}
        <rect className="lm-outline" x={0} y={0} width={Wmm} height={Dmm} rx={1} />
        {ihsBlock
          ? (() => {
              const rect = ihsSvgRect(ihsBlock, Dmm);
              return (
                <g className="lm-ihs-layer">
                  <rect
                    className="lm-ihs"
                    x={rect.x}
                    y={rect.y}
                    width={rect.w}
                    height={rect.d}
                  >
                    <title>Meshed IHS footprint beneath the heat sources</title>
                  </rect>
                  <text
                    className="lm-ihs-label"
                    x={rect.x + rect.w / 2}
                    y={rect.y + rect.d / 2}
                  >
                    IHS
                  </text>
                </g>
              );
            })()
          : null}
        {sources.map((s, i) => {
          const { x: sx, y: sy, w: sw, d: sd } = sourceSvgRect(s, Dmm);
          const isSel = ui.selected.has(i);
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
                onPointerUp={finishDrag}
                onPointerCancel={finishDrag}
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
                aria-label={`Source ${i + 1} cyan upper-right resize-only handle`}
                onPointerDown={(e) => startDrag(e, i, 'resize')}
                onPointerMove={moveDrag}
                onPointerUp={finishDrag}
                onPointerCancel={finishDrag}
              >
                <title>
                  Cyan upper-right handle: resize only; drag the source body to move it
                </title>
              </rect>
            </g>
          );
        })}
        {ui.marquee
          ? (() => {
              const band = marqueeBand(ui.marquee);
              return (
                <rect
                  className="lm-marquee"
                  x={band.x}
                  y={band.y}
                  width={band.w}
                  height={band.d}
                />
              );
            })()
          : null}
      </svg>
      <p className="hint lm-coordinate-hint">
        x min / y min locate each footprint&apos;s lower-left (minimum) corner from the plate&apos;s
        lower-left; the cyan upper-right grip resizes only (drag the source body to move it).
      </p>

      <div className="lm-preset-row">
        <select
          value={ui.presetId}
          aria-label="Load preset"
          onChange={(e) => selectPreset(e.currentTarget.value)}
        >
          <option value="">Preset…</option>
          {loadPresets.map((p) => (
            <option key={p.id} value={p.id} title={p.description}>
              {p.name}
            </option>
          ))}
        </select>
        <NumberField
          value={ui.presetPower}
          digits={0}
          min={1}
          max={100000}
          step={50}
          suffix="W"
          ariaLabel="Preset total power"
          onCommit={(presetPower) => commitUi({ ...uiRef.current, presetPower })}
        />
        <button
          type="button"
          className="pl-btn"
          disabled={ui.presetId === ''}
          onClick={applyPreset}
        >
          Apply
        </button>
      </div>
      {loadPresets.length === 0 ? (
        <p className="hint">No presets available (plate engine not loaded).</p>
      ) : null}
      {ui.presetWarn ? <p className="warn-text">{ui.presetWarn}</p> : null}

      {/* E8β meshed-IHS block (D-E8-1/2): one fused-copper slab under the sources, solved in the
          mesh (spreading-resolved) rather than a lumped R″. D-E8γ-3 retired the D-E8-2 mode
          restriction — the slab is adiabatic on its load-face region in every wetted mode. */}
      <div className="src-calc" onClick={(e) => e.stopPropagation()}>
        <div className="lm-ihs-head">
          <label
            className="vp-check"
            title="Enable a fused copper IHS/lid slab under the sources — solved in the mesh (spreading-resolved), not a lumped R″."
          >
            <input
              type="checkbox"
              checked={ihsActive}
              onChange={(e) => toggleIhs(e.currentTarget.checked)}
            />
            <span>Meshed IHS block</span>
          </label>
          {ihsActive ? (
            <button
              type="button"
              className="pl-btn lm-ihs-center"
              title="Center the IHS footprint on the plate; x/y remain its minimum corner"
              aria-label="Center IHS block on plate"
              onClick={centerIhs}
            >
              Center IHS
            </button>
          ) : null}
        </div>
        {ihsActive ? (
          <>
            <p className="hint lm-ihs-origin">
              x min / y min = lower-left (minimum) corner
            </p>
            <div className="src-geom src-calc-grid">
              {(['x', 'y', 'w', 'd'] as const).map((field) => (
                <label
                  key={field}
                  className="src-geom-cell"
                  title={
                    field === 'x' || field === 'y'
                      ? `${field} is measured to the IHS footprint's lower-left (minimum) corner`
                      : undefined
                  }
                >
                  <span>{field === 'x' || field === 'y' ? `${field} min` : field}</span>
                  <NumberField
                    value={toMm(ihsBlock[field])}
                    digits={1}
                    min={0}
                    step={0.5}
                    suffix="mm"
                    ariaLabel={`IHS block ${field}`}
                    onCommit={(mm) => commitIhsGeom(field, mm)}
                  />
                </label>
              ))}
              <label className="src-geom-cell" title="IHS slab thickness (the mesh grows down by ceil(t/dx) layers)">
                <span>t IHS</span>
                <NumberField
                  value={ihsBlock.thicknessMm}
                  digits={2}
                  min={0.1}
                  step={0.5}
                  suffix="mm"
                  ariaLabel="IHS block thickness"
                  onCommit={commitIhsThickness}
                />
              </label>
            </div>
            <p className="hint">
              The IHS inherits the plate material (single-material — a different-k IHS is out of
              scope). Sources fully inside the slab use split TIM1/TIM2 instead of a lumped R″.
            </p>
          </>
        ) : null}
      </div>

      <div className="src-list">
        {sources.map((s, i) => {
          // E8β (review ui MINOR-1): classified ONCE per row at the CURRENT voxel size — the
          // voxel-resolution 'edgeFlush' class mirrors the engine's ihsLandingContained refusal.
          const slabClass = classifyRectSlab(s, ihsBlock, plate.voxelSize);
          const onSlab = slabClass === 'inside' || slabClass === 'edgeFlush';
          return (
          <div
            key={i}
            className={`src-row${ui.selected.has(i) ? ' selected' : ''}`}
            onClick={(e) => {
              commitUi({
                ...uiRef.current,
                selected: selectSource(uiRef.current.selected, i, e.ctrlKey || e.metaKey),
              });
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
              <label
                className="src-geom-cell"
                title="x is measured to the source footprint's lower-left (minimum) corner"
              >
                <span>x min</span>
                <NumberField
                  value={toMm(s.x)}
                  digits={1}
                  min={0}
                  step={0.5}
                  suffix="mm"
                  ariaLabel={`Source ${i + 1} x`}
                  onCommit={(mm) => commitGeometry(i, 'x', mm)}
                />
              </label>
              <label
                className="src-geom-cell"
                title="y is measured to the source footprint's lower-left (minimum) corner"
              >
                <span>y min</span>
                <NumberField
                  value={toMm(s.y)}
                  digits={1}
                  min={0}
                  step={0.5}
                  suffix="mm"
                  ariaLabel={`Source ${i + 1} y`}
                  onCommit={(mm) => commitGeometry(i, 'y', mm)}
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
                  onCommit={(mm) => commitGeometry(i, 'w', mm)}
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
                  onCommit={(mm) => commitGeometry(i, 'd', mm)}
                />
              </label>
              {/* E5/α: R″ contact resistance in vendor-datasheet units. Display `?? 0`,
                  commit >0 else clear — the refrigerantCharge canonical-absent pattern
                  (0 = direct contact ⇒ absent key ⇒ pre-E5-identical results). E8β (D-E8-3): a
                  source fully INSIDE the active slab relabels R″ to the split TIM1/TIM2 pair (the
                  lumped R″ is wrong by construction — the two representations never mix). An
                  edge-flush source keeps the relabel (on-slab intent) plus the voxel hint below. */}
              {onSlab ? (
                <>
                  <label
                    className="src-geom-cell src-rcell"
                    title="Die→IHS interface R″, charged at die flux (the meshed slab replaces the lumped R″)"
                  >
                    <span>TIM1</span>
                    <NumberField
                      value={s.tim1R ?? 0}
                      digits={2}
                      min={0}
                      step={1}
                      suffix="K·mm²/W"
                      ariaLabel={`Source ${i + 1} TIM1 split`}
                      onCommit={(v) =>
                        patchSource(i, { tim1R: v > 0 ? v : undefined, contactResistance: undefined })
                      }
                    />
                  </label>
                  <label
                    className="src-geom-cell src-rcell"
                    title="IHS→plate interface R″, charged post-spread (the meshed slab replaces the lumped R″)"
                  >
                    <span>TIM2</span>
                    <NumberField
                      value={s.tim2R ?? 0}
                      digits={2}
                      min={0}
                      step={1}
                      suffix="K·mm²/W"
                      ariaLabel={`Source ${i + 1} TIM2 split`}
                      onCommit={(v) =>
                        patchSource(i, { tim2R: v > 0 ? v : undefined, contactResistance: undefined })
                      }
                    />
                  </label>
                </>
              ) : (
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
              )}
            </div>
            {slabClass === 'partial' ? (
              <p className="warn-text">
                This source straddles the IHS slab edge — the solve refuses (a source must lie fully
                inside or fully outside the slab). Move it or resize the slab.
              </p>
            ) : null}
            {slabClass === 'edgeFlush' ? (
              <p className="warn-text">
                This source is edge-flush with the IHS slab and may refuse at this voxel size —
                nudge it ≥ dx/2 inboard or grow the slab.
              </p>
            ) : null}
            {/* E5β stack calculator — stateless convenience (D-E5-2): composes the single R″
                from a TIM/IHS stack and writes it through the canonical-absent-at-0 path.
                Inputs are UI-local and NOT persisted; per-layer terms render unit-labeled
                (risks table: R″ K·mm²/W vs bare K/W confusion). */}
            <div className="src-calc" onClick={(e) => e.stopPropagation()}>
              <label
                className="vp-check"
                title="Compose R″ from a TIM/IHS stack and write the single R″ field (stateless convenience — inputs are not saved)"
              >
                <input
                  type="checkbox"
                  checked={calc.openFor === i}
                  onChange={(e) =>
                    setCalc({ ...calc, openFor: e.currentTarget.checked ? i : null })
                  }
                />
                <span>Stack calculator</span>
              </label>
              {calc.openFor === i ? (
                <>
                  {/* E8β (D-E8-3): mode toggle. Meshed ⇒ the IHS layer feeds the mesh slab
                      thickness and the TIMs write this source's split tim1R/tim2R; lumped ⇒ one R″. */}
                  <label
                    className="vp-check"
                    title="Meshed: the IHS is solved in the mesh (spreading-resolved) and the two TIMs write split tim1R/tim2R. Lumped: compose one R″ (arbitrary stacks, no slab)."
                  >
                    <input
                      type="checkbox"
                      checked={calc.meshed}
                      onChange={(e) => setCalc({ ...calc, meshed: e.currentTarget.checked })}
                    />
                    <span>Meshed IHS mode</span>
                  </label>
                  <div className="src-geom src-calc-grid">
                    <label
                      className="src-geom-cell src-rcell"
                      title="TIM between the die and the IHS (or the plate when no IHS)"
                    >
                      <span>TIM1</span>
                      <select
                        value={calc.tim1Id}
                        aria-label={`Source ${i + 1} TIM1 material`}
                        onChange={(e) => setCalc({ ...calc, tim1Id: e.currentTarget.value })}
                      >
                        {contactMaterials.map((m) => (
                          <option
                            key={m.id}
                            value={m.id}
                            title={`k = ${fmt(m.kWmK, 2)} W/(m·K) — ${m.provenance.datasheetTitle}`}
                          >
                            {m.name}
                          </option>
                        ))}
                      </select>
                    </label>
                    <label className="src-geom-cell" title="Bond-line thickness of TIM1">
                      <span>BLT1</span>
                      <NumberField
                        value={calc.tim1BltMm}
                        digits={3}
                        min={0}
                        step={0.01}
                        suffix="mm"
                        ariaLabel={`Source ${i + 1} TIM1 bond line`}
                        onCommit={(v) => setCalc({ ...calc, tim1BltMm: v })}
                      />
                    </label>
                  </div>
                  {calc.meshed ? (
                    // Meshed: the slab is always present and single-material (plate k); only its
                    // thickness is a calculator input (it feeds ihsBlock.thicknessMm on apply).
                    <>
                      <div className="src-geom src-calc-grid">
                        <label className="src-geom-cell" title="IHS slab thickness">
                          <span>t IHS</span>
                          <NumberField
                            value={calc.ihsThicknessMm}
                            digits={2}
                            min={0.1}
                            step={0.5}
                            suffix="mm"
                            ariaLabel={`Source ${i + 1} IHS thickness`}
                            onCommit={(v) => setCalc({ ...calc, ihsThicknessMm: v })}
                          />
                        </label>
                      </div>
                      <p className="hint">
                        The meshed IHS is solved in the grid at the plate material k (single-material
                        — a different-k IHS is out of scope).
                      </p>
                    </>
                  ) : (
                    <>
                      <label
                        className="vp-check"
                        title="Analytic IHS slab R″ = t/k — a 1-D term; lateral spreading in the IHS is not modeled"
                      >
                        <input
                          type="checkbox"
                          checked={calc.ihsOn}
                          onChange={(e) => setCalc({ ...calc, ihsOn: e.currentTarget.checked })}
                        />
                        <span>IHS</span>
                      </label>
                      {calc.ihsOn ? (
                        <div className="src-geom src-calc-grid">
                          <label className="src-geom-cell" title="IHS slab thickness">
                            <span>t IHS</span>
                            <NumberField
                              value={calc.ihsThicknessMm}
                              digits={2}
                              min={0}
                              step={0.5}
                              suffix="mm"
                              ariaLabel={`Source ${i + 1} IHS thickness`}
                              onCommit={(v) => setCalc({ ...calc, ihsThicknessMm: v })}
                            />
                          </label>
                          <label
                            className="src-geom-cell"
                            title="IHS thermal conductivity (390 = copper, the default)"
                          >
                            <span>k IHS</span>
                            <NumberField
                              value={calc.ihsKWmK}
                              digits={0}
                              min={1}
                              step={10}
                              suffix="W/(m·K)"
                              ariaLabel={`Source ${i + 1} IHS conductivity`}
                              onCommit={(v) => setCalc({ ...calc, ihsKWmK: v })}
                            />
                          </label>
                        </div>
                      ) : null}
                    </>
                  )}
                  <label className="vp-check" title="Second interface: IHS to cold plate">
                    <input
                      type="checkbox"
                      checked={calc.tim2On}
                      onChange={(e) => setCalc({ ...calc, tim2On: e.currentTarget.checked })}
                    />
                    <span>TIM2</span>
                  </label>
                  {calc.tim2On ? (
                    <div className="src-geom src-calc-grid">
                      <label
                        className="src-geom-cell src-rcell"
                        title="TIM between the IHS and the plate"
                      >
                        <span>TIM2 pick</span>
                        <select
                          value={calc.tim2Id}
                          aria-label={`Source ${i + 1} TIM2 material`}
                          onChange={(e) => setCalc({ ...calc, tim2Id: e.currentTarget.value })}
                        >
                          {contactMaterials.map((m) => (
                            <option
                              key={m.id}
                              value={m.id}
                              title={`k = ${fmt(m.kWmK, 2)} W/(m·K) — ${m.provenance.datasheetTitle}`}
                            >
                              {m.name}
                            </option>
                          ))}
                        </select>
                      </label>
                      <label className="src-geom-cell" title="Bond-line thickness of TIM2">
                        <span>BLT2</span>
                        <NumberField
                          value={calc.tim2BltMm}
                          digits={3}
                          min={0}
                          step={0.01}
                          suffix="mm"
                          ariaLabel={`Source ${i + 1} TIM2 bond line`}
                          onCommit={(v) => setCalc({ ...calc, tim2BltMm: v })}
                        />
                      </label>
                    </div>
                  ) : null}
                  {calcBreakdown ? (
                    <>
                      {calcBreakdown.rows.map((row, ri) => (
                        <span key={ri} className="src-meta src-calc-row">
                          {row.label}: {fmt(row.thicknessMm, 3)} mm / {fmt(row.kWmK, 2)} W/(m·K) ={' '}
                          {fmt(row.rKmm2W, 2)} K·mm²/W
                        </span>
                      ))}
                      <span className="src-meta src-calc-row">
                        Total R″ = {fmt(calcBreakdown.totalKmm2W, 2)} K·mm²/W
                      </span>
                      <button
                        type="button"
                        className="pl-btn"
                        title="Write the composed total into this source's R″ field (0 clears)"
                        onClick={(e) => {
                          e.stopPropagation();
                          patchSource(i, {
                            contactResistance:
                              calcBreakdown.totalKmm2W > 0 ? calcBreakdown.totalKmm2W : undefined,
                          });
                        }}
                      >
                        Apply to R″
                      </button>
                    </>
                  ) : null}
                  {calcMeshed ? (
                    <>
                      <span className="src-meta src-calc-row">
                        TIM1 (die→IHS) = {fmt(calcMeshed.tim1R, 2)} K·mm²/W
                      </span>
                      <span className="src-meta src-calc-row">
                        IHS slab = {fmt(calcMeshed.thicknessMm, 2)} mm (meshed, solved)
                      </span>
                      <span className="src-meta src-calc-row">
                        TIM2 (IHS→plate) = {fmt(calcMeshed.tim2R, 2)} K·mm²/W
                      </span>
                      {/* β review ui MINOR-2: the apply is disabled for a source outside/straddling
                          a pre-existing slab (writing engine-ignored splits would look like it
                          worked). The no-slab case stays enabled: it creates a covering slab
                          (defaultIhsBlock over all sources). D-E8γ-3 dropped the wetted-mode gate. */}
                      <button
                        type="button"
                        className="pl-btn"
                        disabled={ihsActive && (slabClass === 'outside' || slabClass === 'partial')}
                        title="Seed the mesh slab thickness and write this source's split tim1R/tim2R (0 clears)"
                        onClick={(e) => {
                          e.stopPropagation();
                          applyMeshedStack(i);
                        }}
                      >
                        Apply to split TIMs
                      </button>
                      {ihsActive && (slabClass === 'outside' || slabClass === 'partial') ? (
                        <p className="hint">source outside the IHS footprint</p>
                      ) : null}
                    </>
                  ) : null}
                </>
              ) : null}
            </div>
            {/* E7γ TEC (Peltier) stage — datasheet maxima @ Th_ref + drive current + module count.
                The (α,R,K) derivation and the coupled solve live in the engine, never here. */}
            <div className="src-tec" onClick={(e) => e.stopPropagation()}>
              <label className="vp-check" title="Insert a thermoelectric cooler stage between the die and the plate">
                <input
                  type="checkbox"
                  checked={s.tec !== undefined}
                  onChange={(e) => toggleTec(i, e.currentTarget.checked)}
                />
                <span>TEC stage</span>
              </label>
              {s.tec ? (
                <div className="src-geom src-tec-grid">
                  <label className="src-geom-cell" title="Datasheet max cooling Qmax @ ΔT=0, per module">
                    <span>Qmax</span>
                    <NumberField
                      value={s.tec.qMax}
                      digits={1}
                      min={0}
                      step={1}
                      suffix="W"
                      ariaLabel={`Source ${i + 1} TEC Qmax`}
                      onCommit={(v) => patchTec(i, { qMax: v })}
                    />
                  </label>
                  <label className="src-geom-cell" title="Datasheet max lift ΔTmax @ Qc=0, per module">
                    <span>ΔTmax</span>
                    <NumberField
                      value={s.tec.dtMax}
                      digits={1}
                      min={0}
                      step={1}
                      suffix="K"
                      ariaLabel={`Source ${i + 1} TEC dtMax`}
                      onCommit={(v) => patchTec(i, { dtMax: v })}
                    />
                  </label>
                  <label className="src-geom-cell" title="Datasheet max drive current Imax">
                    <span>Imax</span>
                    <NumberField
                      value={s.tec.iMax}
                      digits={2}
                      min={0}
                      step={0.1}
                      suffix="A"
                      ariaLabel={`Source ${i + 1} TEC Imax`}
                      onCommit={(v) => patchTec(i, { iMax: v })}
                    />
                  </label>
                  <label className="src-geom-cell" title="Datasheet max voltage Vmax, per module">
                    <span>Vmax</span>
                    <NumberField
                      value={s.tec.vMax}
                      digits={2}
                      min={0}
                      step={0.1}
                      suffix="V"
                      ariaLabel={`Source ${i + 1} TEC Vmax`}
                      onCommit={(v) => patchTec(i, { vMax: v })}
                    />
                  </label>
                  <label className="src-geom-cell" title="Hot-side reference temperature the maxima are quoted at">
                    <span>Th_ref</span>
                    <NumberField
                      value={s.tec.thRef}
                      digits={1}
                      min={1}
                      step={1}
                      suffix="K"
                      ariaLabel={`Source ${i + 1} TEC Th_ref`}
                      onCommit={(v) => patchTec(i, { thRef: v })}
                    />
                  </label>
                  <label className="src-geom-cell" title="User-set drive current — the independent knob">
                    <span>I drive</span>
                    <NumberField
                      value={s.tec.current}
                      digits={2}
                      min={0}
                      step={0.1}
                      suffix="A"
                      ariaLabel={`Source ${i + 1} TEC drive current`}
                      onCommit={(v) => patchTec(i, { current: v })}
                    />
                  </label>
                  <label className="src-geom-cell" title="Series/parallel module count (blank = 1)">
                    <span>modules</span>
                    <NumberField
                      value={s.tec.modules ?? 1}
                      digits={0}
                      min={1}
                      step={1}
                      ariaLabel={`Source ${i + 1} TEC module count`}
                      onCommit={(v) => patchTec(i, { modules: v })}
                    />
                  </label>
                </div>
              ) : null}
            </div>
          </div>
          );
        })}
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
