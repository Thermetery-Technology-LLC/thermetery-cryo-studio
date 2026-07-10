/**
 * Plate sim readouts: Tmax / TbaseAvg / Rjc / ΔT / wetted area / energy balance /
 * warnings, plus a cheap per-source junction estimate from the result grid.
 * Never renders NaN — everything goes through units.ts formatters ('—' fallback).
 */
import { useMemo, useState } from 'react';
import { useAppStore } from '../../store/appStore';
import type { PlateChannelsResult, PlateSimResult } from '../../engine/types';
import { fmt, fmtDeltaP, fmtK, fmtQ, fmtRes, fmtT, toGs } from '../units';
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

      {result.contactSources ? <ContactSourcesResults entries={result.contactSources} /> : null}

      {result.channels ? <ChannelsResults channels={result.channels} /> : null}

      {result.flooded ? <FloodedResults flooded={result.flooded} /> : null}

      {result.warnings.length > 0 ? <WarningList warnings={result.warnings} /> : null}
    </section>
  );
}

/**
 * E5/α: per-source junction/case temperature above the lumped TIM/IHS stack.
 * Present IFF any load rect carries contactResistance (the channels/flooded
 * presence rule). Unlike the grid-derived "Junction estimate" above, these come
 * from the engine's contactSources decoration — the solved per-source base
 * temperature plus (power/area)·R″.
 */
function ContactSourcesResults({
  entries,
}: {
  entries: NonNullable<PlateSimResult['contactSources']>;
}) {
  return (
    <>
      <h4 className="res-sub">Contact stack (junction)</h4>
      <dl className="res-grid">
        {entries.map((e, i) => {
          const label = e.label && e.label.length > 0 ? e.label : `source ${i + 1}`;
          const tooltip = `R″ ${fmt(e.contactResistance, 1)} K·mm²/W over ${fmt(e.appliedPower, 1)} W`;
          return (
            <ContactSourceRow key={i} label={label} tooltip={tooltip} e={e} />
          );
        })}
      </dl>
    </>
  );
}

function ContactSourceRow({
  label,
  tooltip,
  e,
}: {
  label: string;
  tooltip: string;
  e: NonNullable<PlateSimResult['contactSources']>[number];
}) {
  return (
    <>
      <dt title={tooltip}>{label}</dt>
      <dd className="res-hot">
        {fmtT(e.junctionTemp)} (+{fmt(e.junctionTemp - e.TbaseAvg, 1)} K)
      </dd>
    </>
  );
}

/**
 * E4/P3 M2: level-from-charge solve readouts. Present IFF the input carried
 * flooded.chargeInverse — the M1 user-set-level solve never populates result.flooded.
 */
function FloodedResults({ flooded }: { flooded: NonNullable<PlateSimResult['flooded']> }) {
  return (
    <>
      <h4 className="res-sub">Flooded level (from charge)</h4>
      <dl className="res-grid">
        <dt>Liquid level</dt>
        <dd>{fmt(flooded.levelFraction * 100, 1)} %</dd>
        <dt>Swell</dt>
        <dd>{fmt(flooded.swellFraction * 100, 1)} %</dd>
        <dt>Liquid mass</dt>
        <dd>{fmt(flooded.liquidMassKg * 1e3, 1)} g</dd>
        <dt>CHF ratio</dt>
        <dd>{fmt(flooded.chfRatio * 100, 1)} %</dd>
      </dl>
      {!flooded.converged ? <p className="hint">level did not converge</p> : null}
    </>
  );
}

/**
 * E1 per-channel readouts: duty-vs-loop discrepancy, converged badge, total ΔP,
 * mixed exit superheat; a per-channel table; a boiling-h accuracy chip; the
 * exit-superheat-vs-TXV-setpoint discrepancy (readout ONLY, never written); and
 * the "Apply duty + ΔP to loop" action with an inline {ok, reason} status line.
 */
function ChannelsResults({ channels }: { channels: PlateChannelsResult }) {
  const cycleResult = useAppStore((s) => s.cycleResult);
  const nodes = useAppStore((s) => s.nodes);
  const applyPlateToLoop = useAppStore((s) => s.applyPlateToLoop);
  const [applyStatus, setApplyStatus] = useState<{ ok: boolean; reason?: string } | null>(null);

  const loop = cycleResult?.ok ? cycleResult.loops[0] : undefined;
  const loopQevap = loop ? loop.Qevap : null;

  // TXV setpoint (first txv node), for the exit-superheat discrepancy readout.
  const txv = nodes.find((n) => n.data.kind === 'txv');
  const txvSuperheat =
    txv && typeof (txv.data as { superheat?: unknown }).superheat === 'number'
      ? (txv.data as { superheat: number }).superheat
      : null;

  return (
    <>
      <h4 className="res-sub">Refrigerant channels</h4>
      <dl className="res-grid">
        <dt>Plate duty</dt>
        <dd>{fmtQ(channels.duty)}</dd>
        {loopQevap !== null ? (
          <>
            <dt>vs loop Q_evap</dt>
            <dd
              className={
                loopQevap > 0 && Math.abs(channels.duty - loopQevap) / loopQevap > 0.05
                  ? 'res-warn'
                  : undefined
              }
              title="Plate-computed refrigerant duty vs the cycle's evaporator load"
            >
              {`plate ${fmtQ(channels.duty)} vs loop ${fmtQ(loopQevap)}`}
            </dd>
          </>
        ) : null}
        <dt>Convergence</dt>
        <dd>
          {channels.converged ? (
            <span className="chip chip-ok">converged</span>
          ) : (
            <span className="chip chip-warn">not converged</span>
          )}
        </dd>
        <dt>Total ΔP</dt>
        <dd>{fmtDeltaP(channels.totalDP)}</dd>
        <dt>Mixed exit SH</dt>
        <dd>{fmtK(channels.mixedExitSuperheat)}</dd>
      </dl>

      {txvSuperheat !== null ? (
        <p
          className="hint"
          title="Discrepancy against the TXV setpoint — a readout only; never written back to the valve."
        >
          exit SH vs TXV setpoint: {fmtK(channels.mixedExitSuperheat)} vs {fmtK(txvSuperheat)} (
          {fmtK(channels.mixedExitSuperheat - txvSuperheat)} off)
        </p>
      ) : null}

      <div className="pl-chan-table-wrap">
        <table className="pl-chan-table">
          <thead>
            <tr>
              <th>id</th>
              <th>ṁ (g/s)</th>
              <th>ΔP (kPa)</th>
              <th>exit</th>
              <th>dryout</th>
              <th>h̄</th>
              <th>charge (g)</th>
            </tr>
          </thead>
          <tbody>
            {channels.channels.map((c) => (
              <tr key={c.id}>
                <td>{c.id}</td>
                <td className="mono">{fmt(toGs(c.mdot), 2)}</td>
                <td className="mono">{fmt(c.dP / 1e3, 1)}</td>
                <td className="mono">
                  {c.exitQuality !== null
                    ? `x ${fmt(c.exitQuality, 2)}`
                    : `SH ${fmt(c.exitSuperheat, 1)} K`}
                </td>
                <td>
                  {c.dryout ? (
                    <span
                      className="chip chip-warn"
                      title={`dryout margin ${fmt(c.dryoutMarginK, 1)} K`}
                    >
                      dryout
                    </span>
                  ) : (
                    <span className="mono" title={`dryout margin ${fmt(c.dryoutMarginK, 1)} K`}>
                      —
                    </span>
                  )}
                </td>
                <td className="mono">{fmt(c.hMean, 0)}</td>
                <td className="mono">{fmt(c.charge * 1e3, 3)}</td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>

      <p className="chip chip-accuracy" title="Gungor–Winterton boiling-h correlation accuracy class">
        boiling h: Gungor-Winterton ±20–25% class
      </p>

      <div className="pl-apply-row">
        <button
          type="button"
          className="pl-btn"
          onClick={() => setApplyStatus(applyPlateToLoop())}
        >
          Apply duty + ΔP to loop
        </button>
      </div>
      {applyStatus ? (
        <p className={applyStatus.ok ? 'res-ok pl-apply-status' : 'error-text pl-apply-status'}>
          {applyStatus.ok
            ? 'Applied duty + ΔP to the cold-plate node — re-run the cycle to see the effect.'
            : (applyStatus.reason ?? 'Could not apply to the loop.')}
        </p>
      ) : null}
    </>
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
