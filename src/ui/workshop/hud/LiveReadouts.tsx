/**
 * LiveReadouts (PLAN-v2 §2.6, M4) — per-loop KPI chip strip for the workshop
 * HUD: capacity, COP, Te/Tc, discharge T, per-line ΔP (v2 lineDrops, Pa→kPa
 * via units.ts), and charge total when the spec carried line/volume data.
 * Stale badge matches StatusBar's convention (dim + trailing '*' + title).
 */
import type { SystemResult } from '../../../engine/types';
import { fmtCOP, fmtQ, fmtT } from '../../units';
import { chargeTotalLabel, lineDropChips, stageLabels } from './hudFormat';

export interface LiveReadoutsProps {
  result: SystemResult;
  stale: boolean;
}

const STALE_TITLE = 'Design changed since this solve — these readouts are stale; hit Run';

export default function LiveReadouts({ result, stale }: LiveReadoutsProps) {
  const labels = stageLabels(result);

  return (
    <div className={`ws-hud-readouts${stale ? ' stale' : ''}`} title={stale ? STALE_TITLE : undefined}>
      {result.loops.map((loop, i) => {
        const chips = lineDropChips(loop.lineDrops);
        const chargeLabel = chargeTotalLabel(loop.charge);
        return (
          <div key={loop.loopId} className="ws-hud-loop">
            <div className="ws-hud-loop-title">
              {labels[i] ?? loop.loopId}
              <span className="rv-chip">{loop.refrigerant}</span>
              {stale && <span className="ws-hud-stale-badge">stale</span>}
            </div>
            <div className="ws-hud-chips">
              <span className="ws-hud-chip">
                <span className="ws-hud-chip-label">capacity</span>
                <span className="ws-hud-chip-value num">
                  {fmtQ(loop.Qevap)}
                  {stale ? '*' : ''}
                </span>
              </span>
              <span className="ws-hud-chip">
                <span className="ws-hud-chip-label">COP</span>
                <span className="ws-hud-chip-value num">
                  {fmtCOP(loop.COP)}
                  {stale ? '*' : ''}
                </span>
              </span>
              <span className="ws-hud-chip">
                <span className="ws-hud-chip-label">Te / Tc</span>
                <span className="ws-hud-chip-value num">
                  {fmtT(loop.Te)} / {fmtT(loop.Tc)}
                </span>
              </span>
              <span className="ws-hud-chip">
                <span className="ws-hud-chip-label">discharge T</span>
                <span className="ws-hud-chip-value num">{fmtT(loop.dischargeT)}</span>
              </span>
              {chips.map((c) => (
                <span key={c.key} className="ws-hud-chip">
                  <span className="ws-hud-chip-label">{c.label}</span>
                  <span className="ws-hud-chip-value num">{c.value}</span>
                </span>
              ))}
              {chargeLabel !== undefined && (
                <span className="ws-hud-chip">
                  <span className="ws-hud-chip-label">charge</span>
                  <span className="ws-hud-chip-value num">{chargeLabel}</span>
                </span>
              )}
            </div>
          </div>
        );
      })}
    </div>
  );
}
