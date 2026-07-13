/**
 * Energy balance card: per-loop first-law closure including compressor work
 * delivered to the gas and any suction-line heat gain. The cycle-domain
 * analyzer owns the state-point arithmetic; this component only formats it.
 */
import { analyzeLoopEnergy } from '../../engine/cycle/resultAnalysis';
import type { SystemResult } from '../../engine/types';
import { closureTone, type ResultTone } from '../resultPresentation';
import { fmt, fmtQ } from '../units';

function toneClass(tone: ResultTone): string {
  if (tone === 'critical') return 'rv-danger-t';
  if (tone === 'warning') return 'rv-warn-t';
  if (tone === 'ok') return 'rv-ok-t';
  if (tone === 'muted') return 'rv-muted-t';
  return '';
}

const fmtResidual = (r: number): string => (Number.isFinite(r) ? r.toExponential(2) : '—');

export default function EnergyBalanceCard({
  result,
  stageLabels,
}: {
  result: SystemResult;
  stageLabels: string[];
}) {
  return (
    <section className="rv-card">
      <h3 className="rv-card-title">Energy balance</h3>
      <div className="rv-table-wrap">
        <table className="rv-table">
          <thead>
            <tr>
              <th className="rv-th-left">Loop</th>
              <th>Q̇ evap</th>
              <th>Ẇ shaft</th>
              <th>Ẇ gas</th>
              <th>Q̇ suction</th>
              <th>Q̇ evap + Ẇ gas + Q̇ suction</th>
              <th>Q̇ cond</th>
              <th>Closure</th>
            </tr>
          </thead>
          <tbody>
            {result.loops.map((loop, i) => {
              const energy = analyzeLoopEnergy(loop);
              return (
                <tr key={loop.loopId}>
                  <td className="rv-td-label">{stageLabels[i] ?? loop.loopId}</td>
                  <td className="num">{fmtQ(loop.Qevap)}</td>
                  <td className="num">{fmtQ(loop.Wcomp)}</td>
                  <td className="num">{fmtQ(energy.gasWork)}</td>
                  <td className="num">{fmtQ(energy.suctionHeatGain)}</td>
                  <td className="num">{fmtQ(energy.accountedInput)}</td>
                  <td className="num">{fmtQ(loop.Qcond)}</td>
                  <td className={`num ${toneClass(closureTone(energy.closurePct))}`}>
                    {Number.isFinite(energy.closurePct)
                      ? `${fmt(energy.closurePct, 2)} %`
                      : '—'}
                  </td>
                </tr>
              );
            })}
          </tbody>
        </table>
      </div>
      {result.cascadeQ !== undefined && (
        <p className="rv-eb-note">
          Cascade HX transfer: <span className="num">{fmtQ(result.cascadeQ)}</span> (low-stage
          Q̇cond → high-stage Q̇evap)
        </p>
      )}
      <p className="rv-eb-note">
        Solver: <span className="num">{fmt(result.iterations, 0)}</span> iterations · residual{' '}
        <span className="num">{fmtResidual(result.residual)}</span>
      </p>
    </section>
  );
}
