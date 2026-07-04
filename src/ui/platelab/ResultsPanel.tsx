/**
 * Plate sim readouts: Tmax / TbaseAvg / Rjc / ΔT / wetted area / energy balance /
 * warnings, plus a cheap per-source junction estimate from the result grid.
 * Never renders NaN — everything goes through units.ts formatters ('—' fallback).
 */
import { useMemo } from 'react';
import { useAppStore } from '../../store/appStore';
import { fmt, fmtK, fmtRes, fmtT } from '../units';
import { junctionEstimates, type JunctionEstimate } from './geometry';

export default function ResultsPanel() {
  const result = useAppStore((s) => s.plate.result);
  const bounds = useAppStore((s) => s.plate.meshBounds);
  const sources = useAppStore((s) => s.plate.load.sources);
  const running = useAppStore((s) => s.plate.running);

  const junctions: JunctionEstimate[] = useMemo(() => {
    if (!result || !result.ok || !bounds) return [];
    if (result.solid.length === 0 || result.T.length !== result.solid.length) return [];
    return junctionEstimates(result.grid, result.solid, result.T, bounds[0], sources);
  }, [result, bounds, sources]);

  if (!result) {
    return (
      <section className="pl-panel">
        <h3>Results</h3>
        <p className="hint">
          {running ? 'Solving…' : 'No plate result yet. Load a mesh and run the plate sim.'}
        </p>
      </section>
    );
  }

  if (!result.ok) {
    return (
      <section className="pl-panel">
        <h3>Results</h3>
        <div className="res-err-card">
          <strong>Plate solve failed</strong>
          <p>{result.error ?? 'Unknown error'}</p>
        </div>
        {result.warnings.length > 0 ? <WarningList warnings={result.warnings} /> : null}
      </section>
    );
  }

  const dTtoCoolant = result.Rjc * result.totalPower; // = TbaseAvg − Tcoolant
  const balancePct = result.energyBalance.relError * 100;
  const balanceOk = Number.isFinite(balancePct) && Math.abs(balancePct) < 1;

  return (
    <section className="pl-panel">
      <h3>Results</h3>
      <dl className="res-grid">
        <dt>T max</dt>
        <dd className="res-hot">{fmtT(result.Tmax)}</dd>
        <dt>T base avg</dt>
        <dd>{fmtT(result.TbaseAvg)}</dd>
        <dt>R j–c</dt>
        <dd>{fmtRes(result.Rjc)}</dd>
        <dt>ΔT to coolant</dt>
        <dd>{fmtK(dTtoCoolant)}</dd>
        <dt>Total power</dt>
        <dd>{fmt(result.totalPower, 0)} W</dd>
        <dt>Wetted area</dt>
        <dd>{fmt(result.wettedArea * 1e4, 1)} cm²</dd>
        <dt>Energy balance</dt>
        <dd className={balanceOk ? 'res-ok' : 'res-warn'}>
          {Number.isFinite(balancePct) ? `${fmt(balancePct, 2)} %` : '—'}
        </dd>
        <dt>Iterations</dt>
        <dd>{fmt(result.iterations, 0)}</dd>
      </dl>

      {junctions.length > 0 ? (
        <>
          <h4 className="res-sub">Junction estimate</h4>
          <dl className="res-grid">
            {junctions.map((j, i) => (
              <JunctionRow key={i} j={j} />
            ))}
          </dl>
        </>
      ) : null}

      {result.warnings.length > 0 ? <WarningList warnings={result.warnings} /> : null}
    </section>
  );
}

function JunctionRow({ j }: { j: JunctionEstimate }) {
  return (
    <>
      <dt title={`mean of ${j.columns} loaded voxel columns`}>{j.label}</dt>
      <dd>{j.columns > 0 ? fmtT(j.meanT) : '—'}</dd>
    </>
  );
}

function WarningList({
  warnings,
}: {
  warnings: { severity: 'info' | 'warning' | 'critical'; message: string; code: string }[];
}) {
  return (
    <ul className="warn-list">
      {warnings.map((w, i) => (
        <li key={i} className={`warn-item ${w.severity}`} title={w.code}>
          {w.message}
        </li>
      ))}
    </ul>
  );
}
