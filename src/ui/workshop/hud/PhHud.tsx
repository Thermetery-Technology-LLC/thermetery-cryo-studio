/**
 * PhHud (PLAN-v2 §2.6, M4) — P-h diagram(s) for the HUD overlay.
 *
 * Reuses `PhDiagram` from `src/ui/results/PhDiagram.tsx` UNCHANGED (it already
 * renders a scalable `viewBox` SVG styled entirely by `rv-ph-*` classes) —
 * this module only supplies props sourced from appStore.cycleResult.loops +
 * domes and imports `results.css` so those classes resolve (Flag #6 in
 * PLAN-v2 §"Flags": "PhDiagram depends on results.css classes — HUD must
 * import/lift those styles"). No fork, no edits to the results module.
 */
import type { SaturationDome } from '../../../engine/props/api';
import type { SystemResult } from '../../../engine/types';
import PhDiagram, { type OtherLoopBand } from '../../results/PhDiagram';
import { stageLabels } from './hudFormat';
import '../../results/results.css';

export interface PhHudProps {
  result: SystemResult;
  domes: Record<string, SaturationDome>;
}

export default function PhHud({ result, domes }: PhHudProps) {
  const labels = stageLabels(result);
  const isCascade = result.loops.length === 2;

  return (
    <div className="ws-hud-ph-grid">
      {result.loops.map((loop, i) => {
        const other = isCascade ? result.loops[1 - i] : undefined;
        const otherBand: OtherLoopBand | undefined = other
          ? {
              label: `${labels[1 - i] ?? other.loopId} Pe–Pc (${other.refrigerant})`,
              Pe: other.Pe,
              Pc: other.Pc,
            }
          : undefined;
        return (
          <div key={loop.loopId} className="ws-hud-ph-card">
            <div className="ws-hud-ph-title">
              {labels[i] ?? loop.loopId} <span className="rv-chip">{loop.refrigerant}</span>
            </div>
            <PhDiagram loop={loop} dome={domes[loop.refrigerant]} otherBand={otherBand} />
          </div>
        );
      })}
    </div>
  );
}
