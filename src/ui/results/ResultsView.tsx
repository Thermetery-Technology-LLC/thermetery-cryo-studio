/**
 * Results & analysis view: KPI strip, per-loop cards, P-h diagrams,
 * state-point tables, energy balance, warnings.
 *
 * Handles all three data states:
 *  - store.cycleResult === null  → empty state (with compile errors if any)
 *  - result.ok === false         → solver error card + warnings
 *  - full results                → the whole dashboard
 */
import { useAppStore } from '../../store/appStore';
import type { LoopResult, SystemResult } from '../../engine/types';
import type { SaturationDome } from '../../engine/props/api';
import { fmt, fmtCOP, fmtMdot, fmtP, fmtQ, fmtT, toC } from '../units';
import PhDiagram, { type OtherLoopBand } from './PhDiagram';
import StatePointTable from './StatePointTable';
import EnergyBalanceCard from './EnergyBalanceCard';
import WarningsPanel, { type TaggedWarning } from './WarningsPanel';
import './results.css';

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

function stageLabels(result: SystemResult): string[] {
  if (result.loops.length === 2) return ['Low stage', 'High stage'];
  return result.loops.map((_, i) => (result.loops.length > 1 ? `Loop ${i + 1}` : 'Loop'));
}

function collectWarnings(result: SystemResult): TaggedWarning[] {
  const labels = stageLabels(result);
  const tagged: TaggedWarning[] = result.warnings.map((w) => ({ ...w, source: 'System' }));
  result.loops.forEach((loop, i) => {
    for (const w of loop.warnings) {
      tagged.push({ ...w, source: `${labels[i] ?? loop.loopId} (${loop.refrigerant})` });
    }
  });
  return tagged;
}

function dischargeClass(dischargeT: number): string {
  const tC = toC(dischargeT);
  if (!Number.isFinite(tC)) return '';
  if (tC > 135) return 'rv-danger-t';
  if (tC > 110) return 'rv-warn-t';
  return '';
}

const totalCompressorPower = (result: SystemResult): number =>
  result.loops.reduce((acc, l) => acc + (Number.isFinite(l.Wcomp) ? l.Wcomp : 0), 0);

// ---------------------------------------------------------------------------
// small presentational pieces
// ---------------------------------------------------------------------------

function Kpi({ label, value, sub }: { label: string; value: string; sub?: string }) {
  return (
    <div className="rv-card rv-kpi">
      <div className="rv-kpi-label">{label}</div>
      <div className="rv-kpi-value">{value}</div>
      {sub !== undefined && <div className="rv-kpi-sub">{sub}</div>}
    </div>
  );
}

function FluidChip({ fluid }: { fluid: string }) {
  return <span className="rv-chip">{fluid}</span>;
}

function StatRow({
  label,
  value,
  valueClass,
}: {
  label: string;
  value: string;
  valueClass?: string;
}) {
  return (
    <>
      <div className="rv-stat-label">{label}</div>
      <div className={`rv-stat-value num ${valueClass ?? ''}`}>{value}</div>
    </>
  );
}

function LoopCard({ loop, title }: { loop: LoopResult; title: string }) {
  return (
    <section className="rv-card rv-loop-card">
      <header className="rv-card-header">
        <h3 className="rv-card-title">{title}</h3>
        <FluidChip fluid={loop.refrigerant} />
      </header>
      <div className="rv-stat-grid">
        <StatRow
          label="Te / Tc — evap/cond (dew)"
          value={`${fmtT(loop.Te)} / ${fmtT(loop.Tc)}`}
        />
        <StatRow label="Pe / Pc" value={`${fmtP(loop.Pe)} / ${fmtP(loop.Pc)}`} />
        <StatRow label="Mass flow" value={fmtMdot(loop.massFlow)} />
        <StatRow label="Pressure ratio" value={fmt(loop.pressureRatio, 2)} />
        <StatRow
          label="Discharge temp"
          value={fmtT(loop.dischargeT)}
          valueClass={dischargeClass(loop.dischargeT)}
        />
        <StatRow
          label="Superheat / Subcool"
          value={`${fmt(loop.suctionSuperheat, 1)} K / ${fmt(loop.subcooling, 1)} K`}
        />
        <StatRow label="Loop COP" value={fmtCOP(loop.COP)} />
      </div>
    </section>
  );
}

function CompileErrorList({ errors }: { errors: string[] }) {
  return (
    <ul className="rv-error-list">
      {errors.map((e, i) => (
        <li key={i}>{e}</li>
      ))}
    </ul>
  );
}

function StaleBanner() {
  return (
    <div className="rv-card rv-banner">
      <strong>Design changed since this solve</strong> — these results are stale; hit{' '}
      <strong>Run</strong> to refresh them.
    </div>
  );
}

// ---------------------------------------------------------------------------
// top-level states
// ---------------------------------------------------------------------------

function EmptyState({ compileErrors }: { compileErrors: string[] }) {
  const setView = useAppStore((s) => s.setView);
  return (
    <div className="results-view">
      <div className="rv-empty">
        <div className="rv-empty-glyph" aria-hidden="true">
          ❄
        </div>
        {compileErrors.length > 0 ? (
          <>
            <h2 className="rv-empty-title">System doesn’t compile yet</h2>
            <div className="rv-card rv-card-danger rv-empty-errors">
              <h3 className="rv-card-title rv-danger-t">Graph errors</h3>
              <CompileErrorList errors={compileErrors} />
            </div>
          </>
        ) : (
          <>
            <h2 className="rv-empty-title">No results yet</h2>
            <p className="rv-empty-hint">
              Assemble a refrigeration loop in the Builder — compressor, condenser, expansion
              device, evaporator — then press <strong>Run</strong> to solve the cycle.
            </p>
          </>
        )}
        <button type="button" className="rv-btn" onClick={() => setView('builder')}>
          Open builder
        </button>
      </div>
    </div>
  );
}

function ErrorState({ result, stale }: { result: SystemResult; stale: boolean }) {
  return (
    <div className="results-view">
      {stale && <StaleBanner />}
      <div className="rv-card rv-card-danger">
        <h3 className="rv-card-title rv-danger-t">Solver failed</h3>
        <p className="rv-error-msg">{result.error ?? 'Unknown solver error'}</p>
        <p className="rv-eb-note">
          Solver: <span className="num">{fmt(result.iterations, 0)}</span> iterations · residual{' '}
          <span className="num">
            {Number.isFinite(result.residual) ? result.residual.toExponential(2) : '—'}
          </span>
        </p>
      </div>
      <WarningsPanel warnings={collectWarnings(result)} />
    </div>
  );
}

function FullResults({
  result,
  domes,
  compileErrors,
  stale,
}: {
  result: SystemResult;
  domes: Record<string, SaturationDome>;
  compileErrors: string[];
  stale: boolean;
}) {
  const labels = stageLabels(result);
  const isCascade = result.loops.length === 2;

  return (
    <div className="results-view">
      {stale && <StaleBanner />}
      {compileErrors.length > 0 && (
        <div className="rv-card rv-banner">
          <strong>Current graph doesn’t compile</strong> — showing the last successful run.
          <CompileErrorList errors={compileErrors} />
        </div>
      )}

      {/* KPI strip */}
      <div className="rv-kpis">
        <Kpi label="Net capacity" value={fmtQ(result.netCapacity)} sub="cold-end Q̇evap" />
        <Kpi label="System COP" value={fmtCOP(result.systemCOP)} sub="Q̇ / ΣẆshaft" />
        <Kpi
          label="Compressor power"
          value={fmtQ(totalCompressorPower(result))}
          sub={isCascade ? 'both stages, shaft' : 'shaft'}
        />
        {result.cascadeQ !== undefined && (
          <Kpi label="Cascade HX" value={fmtQ(result.cascadeQ)} sub="inter-stage transfer" />
        )}
      </div>

      {/* per-loop summary cards */}
      <div className="rv-loop-grid">
        {result.loops.map((loop, i) => (
          <LoopCard key={loop.loopId} loop={loop} title={labels[i] ?? loop.loopId} />
        ))}
      </div>

      {/* P-h diagrams */}
      <h2 className="rv-section-title">P–h diagrams</h2>
      <div className="rv-diagrams">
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
            <section key={loop.loopId} className="rv-card rv-diagram-card">
              <header className="rv-card-header">
                <h3 className="rv-card-title">{labels[i] ?? loop.loopId}</h3>
                <FluidChip fluid={loop.refrigerant} />
              </header>
              <PhDiagram loop={loop} dome={domes[loop.refrigerant]} otherBand={otherBand} />
            </section>
          );
        })}
      </div>

      {/* state points */}
      <h2 className="rv-section-title">State points</h2>
      <div className="rv-tables">
        {result.loops.map((loop, i) => (
          <section key={loop.loopId} className="rv-card">
            <header className="rv-card-header">
              <h3 className="rv-card-title">{labels[i] ?? loop.loopId}</h3>
              <FluidChip fluid={loop.refrigerant} />
            </header>
            <StatePointTable points={loop.statePoints} />
          </section>
        ))}
      </div>

      {/* energy balance + warnings */}
      <div className="rv-bottom">
        <EnergyBalanceCard result={result} stageLabels={labels} />
        <WarningsPanel warnings={collectWarnings(result)} />
      </div>
    </div>
  );
}

// ---------------------------------------------------------------------------

export default function ResultsView() {
  const result = useAppStore((s) => s.cycleResult);
  const stale = useAppStore((s) => s.cycleStale);
  const domes = useAppStore((s) => s.domes);
  const compileErrors = useAppStore((s) => s.compileErrors);

  if (result === null) return <EmptyState compileErrors={compileErrors} />;
  if (!result.ok) return <ErrorState result={result} stale={stale} />;
  return <FullResults result={result} domes={domes} compileErrors={compileErrors} stale={stale} />;
}
