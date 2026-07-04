/**
 * Energy balance card: per-loop first-law closure (Qevap + W_gas vs Qcond)
 * plus solver iterations/residual. W_gas (work entering the gas, i.e. shaft
 * work minus ambient heat loss) is reconstructed from state points 1 and 2:
 * W_gas = m_dot · (h2 − h1); falls back to Qcond − Qevap when points are
 * missing, since LoopResult does not echo heatLossFraction.
 */
import type { LoopResult, SystemResult } from '../../engine/types';
import { fmt, fmtQ } from '../units';

function gasWork(loop: LoopResult): number {
  const h1 = loop.statePoints.find((p) => p.id === '1')?.h;
  const h2 = loop.statePoints.find((p) => p.id === '2')?.h;
  if (h1 !== undefined && h2 !== undefined && Number.isFinite(h1) && Number.isFinite(h2)) {
    return loop.massFlow * (h2 - h1);
  }
  return loop.Qcond - loop.Qevap;
}

function closureClass(pctAbs: number): string {
  if (!Number.isFinite(pctAbs)) return 'rv-muted-t';
  if (pctAbs <= 0.5) return 'rv-ok-t';
  if (pctAbs <= 2) return 'rv-warn-t';
  return 'rv-danger-t';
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
              <th>Q̇ evap + Ẇ gas</th>
              <th>Q̇ cond</th>
              <th>Closure</th>
            </tr>
          </thead>
          <tbody>
            {result.loops.map((loop, i) => {
              const Wgas = gasWork(loop);
              const lhs = loop.Qevap + Wgas;
              const closurePct =
                loop.Qcond !== 0 && Number.isFinite(loop.Qcond)
                  ? ((lhs - loop.Qcond) / Math.abs(loop.Qcond)) * 100
                  : NaN;
              return (
                <tr key={loop.loopId}>
                  <td className="rv-td-label">{stageLabels[i] ?? loop.loopId}</td>
                  <td className="num">{fmtQ(loop.Qevap)}</td>
                  <td className="num">{fmtQ(loop.Wcomp)}</td>
                  <td className="num">{fmtQ(Wgas)}</td>
                  <td className="num">{fmtQ(lhs)}</td>
                  <td className="num">{fmtQ(loop.Qcond)}</td>
                  <td className={`num ${closureClass(Math.abs(closurePct))}`}>
                    {Number.isFinite(closurePct) ? `${fmt(closurePct, 2)} %` : '—'}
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
