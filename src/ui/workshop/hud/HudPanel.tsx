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
import { useState } from 'react';
import { useAppStore } from '../../../store/appStore';
import PhHud from './PhHud';
import LiveReadouts from './LiveReadouts';
import './hud.css';

function RunButton() {
  const runCycle = useAppStore((s) => s.runCycle);
  const cycleRunning = useAppStore((s) => s.cycleRunning);
  const workerStatus = useAppStore((s) => s.workerStatus);
  // Mirrors TopBar.tsx's runDisabled exactly: not ready or already solving.
  const runDisabled = workerStatus !== 'ready' || cycleRunning;

  return (
    <button
      type="button"
      className="btn btn-primary btn-run ws-hud-run"
      disabled={runDisabled}
      onClick={() => void runCycle()}
      title={workerStatus !== 'ready' ? 'Engine is not ready' : 'Compile the graph and solve the cycle'}
    >
      {cycleRunning ? <span className="spinner" aria-hidden="true" /> : <span aria-hidden="true">▶</span>}
      {cycleRunning ? 'Solving' : 'Run'}
    </button>
  );
}

export default function HudPanel() {
  const [collapsed, setCollapsed] = useState(false);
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
          onClick={() => setCollapsed((v) => !v)}
          title={collapsed ? 'Expand HUD' : 'Collapse HUD'}
        >
          <span className={`ws-hud-caret${collapsed ? ' collapsed' : ''}`} aria-hidden="true">
            ▾
          </span>
          <span className="ws-hud-title">Live physics</span>
        </button>
        <RunButton />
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
