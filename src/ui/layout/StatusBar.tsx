/**
 * Bottom status bar: engine worker health, compile diagnostics, headline KPIs.
 */
import { selectWorkerStatus, useAppStore, type WorkerStatus } from '../../store/appStore';
import { fmtCOP, fmtQ } from '../units';
import './layout.css';

const STATUS_LABEL: Record<WorkerStatus, string> = {
  booting: 'engine booting…',
  ready: 'engine ready',
  busy: 'solving…',
  error: 'engine error',
};

export default function StatusBar() {
  const workerStatus = useAppStore(selectWorkerStatus);
  const workerError = useAppStore((s) => s.workerError);
  const compileErrors = useAppStore((s) => s.compileErrors);
  const cycleResult = useAppStore((s) => s.cycleResult);
  const cycleStale = useAppStore((s) => s.cycleStale);
  const setView = useAppStore((s) => s.setView);

  return (
    <footer className="statusbar">
      <span className="status-worker" title={workerError ?? STATUS_LABEL[workerStatus]}>
        <span className={`status-dot ${workerStatus}`} aria-hidden="true" />
        <span>{STATUS_LABEL[workerStatus]}</span>
      </span>

      {workerStatus === 'error' && workerError !== null && (
        <span className="status-error-text" title={workerError}>
          {workerError}
        </span>
      )}

      {compileErrors.length > 0 && (
        <button
          type="button"
          className="status-issues"
          onClick={() => setView('builder')}
          title={compileErrors.join('\n')}
        >
          {compileErrors.length} compile {compileErrors.length === 1 ? 'error' : 'errors'}
        </button>
      )}

      {cycleResult !== null && !cycleResult.ok && cycleResult.error !== undefined && (
        <span className="status-error-text" title={cycleResult.error}>
          solve failed: {cycleResult.error}
        </span>
      )}

      {cycleResult?.ok && (
        <span
          className={`status-kpis${cycleStale ? ' stale' : ''}`}
          title={
            cycleStale
              ? 'Design changed since this solve — results are stale; hit Run'
              : undefined
          }
        >
          <span className="status-kpi">
            <span className="status-kpi-label">net capacity</span>
            <span className="status-kpi-value cold">
              {fmtQ(cycleResult.netCapacity)}
              {cycleStale ? '*' : ''}
            </span>
          </span>
          <span className="status-kpi">
            <span className="status-kpi-label">system COP</span>
            <span className="status-kpi-value">
              {fmtCOP(cycleResult.systemCOP)}
              {cycleStale ? '*' : ''}
            </span>
          </span>
        </span>
      )}
    </footer>
  );
}
