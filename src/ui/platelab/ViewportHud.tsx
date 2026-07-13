/** Presentational controls and legend for the Plate Lab Three.js viewport. */
import { fmtMm, fmtT } from '../units';
import type { ViewportOverlayMode } from './viewportModel';

const OVERLAY_OPTIONS: readonly [ViewportOverlayMode, string][] = [
  ['temperature', 'Temp'],
  ['channels', 'Channels'],
  ['quality', 'Quality'],
  ['h', 'h'],
];

export interface ViewportHudProps {
  showCad: boolean;
  onShowCad(show: boolean): void;
  hasChannels: boolean;
  effectiveMode: ViewportOverlayMode;
  onOverlayMode(mode: ViewportOverlayMode): void;
  hasField: boolean;
  slicePct: number;
  sliceZ: number | null;
  onSlicePct(value: number): void;
  tempRange: [number, number] | null;
}

export default function ViewportHud({
  showCad,
  onShowCad,
  hasChannels,
  effectiveMode,
  onOverlayMode,
  hasField,
  slicePct,
  sliceZ,
  onSlicePct,
  tempRange,
}: ViewportHudProps) {
  return (
    <>
      <div className="vp-overlay">
        <label className="vp-check">
          <input
            type="checkbox"
            checked={showCad}
            onChange={(event) => onShowCad(event.currentTarget.checked)}
          />
          <span>CAD surface</span>
        </label>
        {hasChannels ? (
          <div className="vp-seg" role="radiogroup" aria-label="Overlay mode">
            {OVERLAY_OPTIONS.map(([mode, label]) => (
              <button
                key={mode}
                type="button"
                role="radio"
                aria-checked={effectiveMode === mode}
                className={`vp-seg-btn${effectiveMode === mode ? ' active' : ''}`}
                onClick={() => onOverlayMode(mode)}
              >
                {label}
              </button>
            ))}
          </div>
        ) : null}
        {hasField ? (
          <label className="vp-slice">
            <span>
              Z slice{sliceZ !== null ? <span className="mono"> ≤ {fmtMm(sliceZ, 1)}</span> : null}
            </span>
            <input
              type="range"
              min={1}
              max={100}
              value={slicePct}
              onChange={(event) => onSlicePct(Number(event.currentTarget.value))}
            />
          </label>
        ) : null}
      </div>
      {hasField && tempRange ? <OverlayLegend mode={effectiveMode} tempRange={tempRange} /> : null}
    </>
  );
}

/** Color legend for the active overlay: gradient + endpoint labels, or channel swatches. */
function OverlayLegend({
  mode,
  tempRange,
}: {
  mode: ViewportOverlayMode;
  tempRange: [number, number];
}) {
  if (mode === 'channels') {
    return (
      <div className="vp-legend">
        <span>channel id</span>
        <div className="vp-grad vp-grad-channels" />
      </div>
    );
  }
  if (mode === 'quality') {
    return (
      <div className="vp-legend">
        <span className="mono">x 0</span>
        <div className="vp-grad vp-grad-quality" />
        <span className="mono">1</span>
      </div>
    );
  }
  if (mode === 'h') {
    return (
      <div className="vp-legend">
        <span className="mono">h low</span>
        <div className="vp-grad" />
        <span className="mono">high</span>
      </div>
    );
  }
  return (
    <div className="vp-legend">
      <span className="mono">{fmtT(tempRange[0])}</span>
      <div className="vp-grad" />
      <span className="mono">{fmtT(tempRange[1])}</span>
    </div>
  );
}
