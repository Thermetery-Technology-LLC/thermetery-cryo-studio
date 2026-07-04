/**
 * P-h diagram (custom SVG): x = specific enthalpy, y = log10(P).
 * Saturation dome from PropsAPI dome samples; cycle overlay 1→2→3→4→1.
 * Renders cycle-only (with a note) when the dome is unavailable.
 */
import type { LoopResult, StatePoint } from '../../engine/types';
import type { SaturationDome } from '../../engine/props/api';
import { fmt, fmtT, toKJkg } from '../units';
import {
  computePhDomain,
  domeOutlinePoints,
  domePressureFloor,
  enthalpyTicks,
  filterDomeToFloor,
  makePhScale,
  pressureTicksBar,
  svgPath,
} from './phScale';

const W = 560;
const H = 420;
const MARGIN = { left: 62, right: 18, top: 26, bottom: 46 };
const CYCLE_IDS = ['1', '2', '3', '4'];

export interface OtherLoopBand {
  label: string;
  Pe: number; // Pa
  Pc: number; // Pa
}

interface PhDiagramProps {
  loop: LoopResult;
  dome: SaturationDome | undefined;
  /** Cascade only: the other loop's pressure band, drawn faintly. */
  otherBand?: OtherLoopBand;
}

const fmtBarTick = (bar: number): string => (bar < 1 ? fmt(bar, 2) : fmt(bar, 0));

export default function PhDiagram({ loop, dome, otherBand }: PhDiagramProps) {
  const pts = CYCLE_IDS.map((id) => loop.statePoints.find((p) => p.id === id)).filter(
    (p): p is StatePoint =>
      p !== undefined && Number.isFinite(p.h) && Number.isFinite(p.P) && p.P > 0,
  );

  // Clip the dome's low-pressure tail (CoolProp domes reach the EOS limit —
  // nano-bar for propane — which would flood the log axis with "0" ticks).
  const relevantPs = [
    ...pts.map((p) => p.P),
    ...(otherBand ? [otherBand.Pe, otherBand.Pc] : []),
  ];
  const pFloor = domePressureFloor(relevantPs);
  const clippedDome = dome !== undefined ? filterDomeToFloor(dome, pFloor) : undefined;
  const domeOk = clippedDome !== undefined && clippedDome.P.length >= 2;

  const hSamples: number[] = pts.map((p) => p.h);
  const pSamples: number[] = pts.map((p) => p.P);
  if (domeOk) {
    hSamples.push(...clippedDome.hLiq, ...clippedDome.hVap);
    pSamples.push(...clippedDome.P);
  }
  if (otherBand) pSamples.push(otherBand.Pe, otherBand.Pc);

  const domain = computePhDomain(hSamples, pSamples);
  const scale = makePhScale(domain, W, H, MARGIN);
  const { x0, x1, y0, y1 } = scale.plot;

  // saturation dome
  const domePx = domeOk
    ? domeOutlinePoints(clippedDome).map(
        ([h, P]) => [scale.x(h), scale.y(P)] as [number, number],
      )
    : [];
  const domeFillPath = svgPath(domePx, true);
  const domeStrokePath = svgPath(domePx, false);

  // cycle overlay 1→2→3→4→1 (2→3 rides P=Pc, 3→4 is the isenthalpic drop, 4→1 rides Pe)
  const cyclePx = pts.map((p) => [scale.x(p.h), scale.y(p.P)] as [number, number]);
  const cyclePath = cyclePx.length >= 2 ? svgPath([...cyclePx, cyclePx[0]]) : '';

  // other-loop pressure band (cascade overlap visualization), clamped to plot
  let band: { top: number; bot: number } | null = null;
  if (otherBand && Number.isFinite(otherBand.Pe) && Number.isFinite(otherBand.Pc)) {
    const pHi = Math.max(otherBand.Pe, otherBand.Pc);
    const pLo = Math.min(otherBand.Pe, otherBand.Pc);
    if (pLo > 0) {
      const top = Math.max(scale.y(pHi), y0);
      const bot = Math.min(scale.y(pLo), y1);
      if (Number.isFinite(top) && Number.isFinite(bot) && bot - top > 2) band = { top, bot };
    }
  }

  const pTicks = pressureTicksBar(domain.pMin, domain.pMax);
  const hTicks = enthalpyTicks(domain.hMin, domain.hMax, 6);
  const pLabelMid = Math.sqrt(domain.pMin * domain.pMax);
  const xMid = (x0 + x1) / 2;

  return (
    <svg
      className="rv-ph-svg"
      viewBox={`0 0 ${W} ${H}`}
      role="img"
      aria-label={`P-h diagram for ${loop.refrigerant}`}
    >
      {/* plot background */}
      <rect x={x0} y={y0} width={x1 - x0} height={y1 - y0} className="rv-ph-bg" />

      {/* grid + ticks */}
      {pTicks.map((bar) => {
        const y = scale.y(bar * 1e5);
        if (!Number.isFinite(y) || y < y0 - 0.5 || y > y1 + 0.5) return null;
        return (
          <g key={`p${bar}`}>
            <line x1={x0} x2={x1} y1={y} y2={y} className="rv-ph-grid" />
            <text x={x0 - 7} y={y + 3} textAnchor="end" className="rv-ph-tick">
              {fmtBarTick(bar)}
            </text>
          </g>
        );
      })}
      {hTicks.map((h) => {
        const x = scale.x(h);
        if (!Number.isFinite(x) || x < x0 - 0.5 || x > x1 + 0.5) return null;
        return (
          <g key={`h${h}`}>
            <line x1={x} x2={x} y1={y0} y2={y1} className="rv-ph-grid" />
            <text x={x} y={y1 + 15} textAnchor="middle" className="rv-ph-tick">
              {fmt(toKJkg(h), 0)}
            </text>
          </g>
        );
      })}

      {/* saturation dome (two-phase region tinted) */}
      {domeFillPath !== '' && <path d={domeFillPath} className="rv-ph-dome-fill" />}
      {domeStrokePath !== '' && <path d={domeStrokePath} className="rv-ph-dome-line" />}

      {/* other loop's pressure band (cascade HX overlap) */}
      {band !== null && otherBand !== undefined && (
        <g>
          <rect x={x0} y={band.top} width={x1 - x0} height={band.bot - band.top} className="rv-ph-band" />
          <line x1={x0} x2={x1} y1={band.top} y2={band.top} className="rv-ph-band-edge" />
          <line x1={x0} x2={x1} y1={band.bot} y2={band.bot} className="rv-ph-band-edge" />
          <text x={x1 - 6} y={Math.min(band.bot - 5, y1 - 5)} textAnchor="end" className="rv-ph-band-label">
            {otherBand.label}
          </text>
        </g>
      )}

      {/* cycle overlay */}
      {cyclePath !== '' && <path d={cyclePath} className="rv-ph-cycle" />}
      {cyclePx.map(([px, py], i) => {
        const p = pts[i];
        const isUpper = p.P >= pLabelMid;
        const anchor: 'start' | 'end' = px > xMid ? 'end' : 'start';
        const lx = anchor === 'end' ? px - 7 : px + 7;
        const ly = Math.min(Math.max(isUpper ? py - 8 : py + 15, y0 + 10), y1 - 4);
        return (
          <g key={p.id}>
            <circle cx={px} cy={py} r={4} className={p.id === '2' ? 'rv-ph-pt rv-ph-pt-hot' : 'rv-ph-pt'} />
            <text x={lx} y={ly} textAnchor={anchor} className="rv-ph-pt-label">
              {p.id} · {fmtT(p.T)}
            </text>
          </g>
        );
      })}

      {/* axes */}
      <line x1={x0} x2={x0} y1={y0} y2={y1} className="rv-ph-axis" />
      <line x1={x0} x2={x1} y1={y1} y2={y1} className="rv-ph-axis" />
      <text x={xMid} y={H - 10} textAnchor="middle" className="rv-ph-axis-label">
        h — kJ/kg
      </text>
      <text
        x={14}
        y={(y0 + y1) / 2}
        textAnchor="middle"
        transform={`rotate(-90 14 ${(y0 + y1) / 2})`}
        className="rv-ph-axis-label"
      >
        P — bar (log)
      </text>

      {!domeOk && (
        <text x={xMid} y={y0 + 16} textAnchor="middle" className="rv-ph-note">
          No saturation dome for {loop.refrigerant} — showing cycle only
        </text>
      )}
    </svg>
  );
}
