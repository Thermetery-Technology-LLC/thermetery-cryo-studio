/**
 * HudPanel (PLAN-v2 §2.6, M4) — collapsible overlay dock over the workshop
 * Canvas: live P-h diagram(s) (PhHud, reusing results/PhDiagram unchanged),
 * per-loop KPI chips (LiveReadouts), and a Run button that mirrors TopBar's
 * run-disabled logic (worker not ready / already solving) so the workshop
 * doesn't need to switch views to (re)solve the cycle.
 *
 * Data states mirror ResultsView: no result yet / solver error / full result.
 * Uses theme CSS vars only (--bg/--panel/--border/--text/--muted/--accent/
 * --radius/--mono) so it matches the shell regardless of view.
 */
import {
  selectCycleRunning,
  selectWorkerStatus,
  useAppStore,
} from '../../../store/appStore';
import { selectCycleRunFreezeBlock } from '../../../store/freezeGuardSelectors';
import { useUiPrefs } from '../../../store/uiPrefsStore';
import type { RouteWriteback } from '../tubes/writeback';
import PhHud from './PhHud';
import LiveReadouts from './LiveReadouts';
import './hud.css';

interface RunButtonProps {
  /** The view's debounced route→engine writeback, flushed before a solve. */
  writeback?: RouteWriteback;
}

function RunButton({ writeback }: RunButtonProps) {
  const runCycle = useAppStore((s) => s.runCycle);
  const cycleRunning = useAppStore(selectCycleRunning);
  const workerStatus = useAppStore(selectWorkerStatus);
  // E17 W1: the freeze guard's cycle refusal (selectCycleRunFreezeBlock), as in TopBar.
  const runBlock = useAppStore((s) => selectCycleRunFreezeBlock(s.freezeGuard));
  // Mirrors TopBar.tsx's runDisabled exactly: not ready, already solving, or refused.
  const runDisabled = workerStatus !== 'ready' || cycleRunning || runBlock !== null;

  const onRun = (): void => {
    // Push any pending debounced route writes into the graph first so the
    // compile sees the drawn geometry, then solve WITHOUT leaving the
    // workshop: runCycle's default success path navigates to Results, which
    // would unmount this HUD (and the live paint) the moment a result exists
    // — the opposite of the M4 gate "run from workshop; HUD live".
    writeback?.flush();
    void runCycle({ stay: true });
  };

  return (
    <button
      type="button"
      className="btn btn-primary btn-run ws-hud-run"
      disabled={runDisabled}
      onClick={onRun}
      title={
        runBlock ??
        (workerStatus !== 'ready' ? 'Engine is not ready' : 'Compile the graph and solve the cycle')
      }
    >
      {cycleRunning ? <span className="spinner" aria-hidden="true" /> : <span aria-hidden="true">▶</span>}
      {cycleRunning ? 'Solving' : 'Run'}
    </button>
  );
}

export interface HudPanelProps {
  /** Shared debounced route→engine writeback (owned by WorkshopView). */
  writeback?: RouteWriteback;
}

export default function HudPanel({ writeback }: HudPanelProps) {
  // Collapse state lives in the UI-prefs store so it survives a tab switch
  // (the whole workshop view unmounts on switch — see uiPrefsStore).
  const collapsed = useUiPrefs((s) => s.hudCollapsed);
  const setCollapsed = useUiPrefs((s) => s.setHudCollapsed);
  const result = useAppStore((s) => s.cycleResult);
  const stale = useAppStore((s) => s.cycleStale);
  const domes = useAppStore((s) => s.domes);
  const compileErrors = useAppStore((s) => s.compileErrors);

  return (
    <div className={`ws-hud${collapsed ? ' collapsed' : ''}`}>
      <div className="ws-hud-header">
        <button
          type="button"
          className="ws-hud-toggle"
          aria-expanded={!collapsed}
          onClick={() => setCollapsed(!collapsed)}
          title={collapsed ? 'Expand HUD' : 'Collapse HUD'}
        >
          <span className={`ws-hud-caret${collapsed ? ' collapsed' : ''}`} aria-hidden="true">
            ▾
          </span>
          <span className="ws-hud-title">Live physics</span>
        </button>
        <RunButton writeback={writeback} />
      </div>

      {!collapsed && (
        <div className="ws-hud-body">
          {result === null ? (
            <p className="ws-hud-hint">
              {compileErrors.length > 0
                ? 'System doesn’t compile yet — fix the graph errors, then Run.'
                : 'No results yet — press Run to solve the cycle.'}
            </p>
          ) : !result.ok ? (
            <p className="ws-hud-hint ws-hud-error">Solver failed: {result.error ?? 'Unknown solver error'}</p>
          ) : (
            <>
              <LiveReadouts result={result} stale={stale} />
              <PhHud result={result} domes={domes} />
            </>
          )}
        </div>
      )}
    </div>
  );
}
