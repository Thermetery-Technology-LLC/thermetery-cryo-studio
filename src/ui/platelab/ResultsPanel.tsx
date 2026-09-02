/** Thin React adapter for the pure, solve-time-owned Plate Results presenter. */
import { Fragment, useMemo, useState } from 'react';
import type { SimWarning } from '../../engine/types';
import { useAppStore } from '../../store/appStore';
import {
  presentPlateApplyStatus,
  presentPlateResults,
  type PlateApplyStatus,
  type PlateChannelsPresentation,
  type PlateResultRow,
  type PlateResultTone,
} from './resultsPanelModel';

export default function ResultsPanel() {
  const result = useAppStore((state) => state.plate.result);
  const provenance = useAppStore((state) => state.plate.resultPresentationProvenance);
  const running = useAppStore((state) => state.plate.running);
  const presentation = useMemo(
    () => presentPlateResults(result, running, provenance),
    [result, running, provenance],
  );

  if (presentation.kind === 'empty') {
    return (
      <section className="pl-panel">
        <h3>Results</h3>
        <p className="hint">{presentation.message}</p>
      </section>
    );
  }

  if (presentation.kind === 'failed') {
    return (
      <section className="pl-panel">
        <h3>Results</h3>
        <div className="res-err-card">
          <strong>Plate solve failed</strong>
          <p>{presentation.error}</p>
        </div>
        {presentation.warnings.length > 0 ? (
          <WarningList warnings={presentation.warnings} />
        ) : null}
      </section>
    );
  }

  return (
    <section className="pl-panel">
      <h3>Results</h3>

      {presentation.criticalBanner !== null ? (
        <div className="res-err-card res-crit-banner">
          <strong>Critical warnings</strong>
          <ul className="res-crit-list">
            {presentation.criticalBanner.map((warning, index) => (
              <li key={index} title={warning.code}>
                {warning.message}
              </li>
            ))}
          </ul>
        </div>
      ) : null}

      <dl className="res-grid">
        <ResultRows rows={presentation.main} />
      </dl>

      {presentation.forwardLoop !== null ? (
        <>
          <h4 className="res-sub">{presentation.forwardLoop.title}</h4>
          <dl className="res-grid">
            <ResultRows rows={presentation.forwardLoop.rows} />
          </dl>
        </>
      ) : null}

      {presentation.solveFor !== null ? (
        <>
          <h4 className="res-sub">Solve for power</h4>
          <dl className="res-grid">
            <ResultRows rows={presentation.solveFor.rows} />
          </dl>
          {presentation.solveFor.note ? (
            <p className="warn-text">{presentation.solveFor.note}</p>
          ) : null}
          {presentation.solveFor.advisory ? (
            <p className="warn-text">{presentation.solveFor.advisory}</p>
          ) : null}
        </>
      ) : null}

      {presentation.junctions.length > 0 ? (
        <>
          <h4 className="res-sub">Junction estimate</h4>
          <dl className="res-grid">
            <ResultRows rows={presentation.junctions} />
          </dl>
        </>
      ) : null}

      {presentation.contacts !== null ? (
        <>
          <h4 className="res-sub">Contact stack (junction)</h4>
          <dl className="res-grid">
            <ResultRows rows={presentation.contacts} />
          </dl>
        </>
      ) : null}

      {presentation.channels ? <ChannelsResults view={presentation.channels} /> : null}

      {presentation.flooded ? (
        <>
          <h4 className="res-sub">Flooded level (from charge)</h4>
          <dl className="res-grid">
            <ResultRows rows={presentation.flooded.rows} />
          </dl>
          {presentation.flooded.hint ? (
            <p className="hint">{presentation.flooded.hint}</p>
          ) : null}
        </>
      ) : null}

      {/* E12β: the jet-CHF readout sits beside the flooded CHF-margin surface. Present-IFF the
          accepted run asked for a jet — including when the credit was DROPPED, which is the case
          a reader must not miss. The REASONS stay with the engine's JET_CHF_* warnings, which
          reach the list below unfiltered. */}
      {presentation.jetChf ? (
        <>
          <h4 className="res-sub">Jet CHF</h4>
          <dl className="res-grid">
            <ResultRows rows={presentation.jetChf.rows} />
          </dl>
          <p className="hint">{presentation.jetChf.hint}</p>
        </>
      ) : null}

      {presentation.bath ? (
        <>
          <h4 className="res-sub">{presentation.bath.title}</h4>
          <dl className="res-grid">
            <ResultRows rows={presentation.bath.rows} />
          </dl>
        </>
      ) : null}

      {presentation.tec ? (
        <>
          <h4 className="res-sub">TEC stage</h4>
          {presentation.tec.note ? (
            <p className="warn-text" title="Thermal runaway — the degraded field below is not a steady state">
              {presentation.tec.note}
            </p>
          ) : null}
          {presentation.tec.stages.map((stage, index) => (
            <Fragment key={`${stage.title}-${index}`}>
              {presentation.tec!.stages.length > 1 ? (
                <p className="hint mono">{stage.title}</p>
              ) : null}
              <dl className="res-grid">
                <ResultRows rows={stage.rows} />
              </dl>
            </Fragment>
          ))}
        </>
      ) : null}

      {presentation.warnings.length > 0 ? (
        <WarningList warnings={presentation.warnings} />
      ) : null}
    </section>
  );
}

function ResultRows({ rows }: { rows: PlateResultRow[] }) {
  return rows.map((row, index) => (
    <Fragment key={`${row.label}-${index}`}>
      <dt title={!row.tooltipOnValue ? row.tooltip : undefined}>{row.label}</dt>
      <dd
        className={row.chip ? undefined : toneClass(row.tone)}
        title={row.tooltipOnValue ? row.tooltip : undefined}
      >
        {row.chip ? (
          <span className={`chip ${chipToneClass(row.tone)}`}>{row.value}</span>
        ) : (
          row.value
        )}
      </dd>
    </Fragment>
  ));
}

function toneClass(tone: PlateResultTone): string | undefined {
  switch (tone) {
    case 'hot':
      return 'res-hot';
    case 'ok':
      return 'res-ok';
    case 'warning':
      return 'res-warn';
    case 'critical':
      return 'error-text';
    case 'default':
      return undefined;
  }
}

function chipToneClass(tone: PlateResultTone): string {
  switch (tone) {
    case 'ok':
      return 'chip-ok';
    case 'warning':
    case 'critical':
      return 'chip-warn';
    case 'default':
    case 'hot':
      return '';
  }
}

function ChannelsResults({ view }: { view: PlateChannelsPresentation }) {
  const applyPlateToLoop = useAppStore((state) => state.applyPlateToLoop);
  const [applyStatus, setApplyStatus] = useState<PlateApplyStatus | null>(null);
  const status = presentPlateApplyStatus(applyStatus);

  return (
    <>
      <h4 className="res-sub">Refrigerant channels</h4>
      <dl className="res-grid">
        <ResultRows rows={view.metrics} />
      </dl>

      {view.txvLine ? (
        <p className="hint" title={view.txvLine.tooltip}>
          {view.txvLine.text}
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
            {view.table.map((channel, index) => (
              <tr key={`${channel.id}-${index}`}>
                <td>{channel.id}</td>
                <td className="mono">{channel.mdotGs}</td>
                <td className="mono">{channel.deltaPKpa}</td>
                <td className="mono">{channel.exit}</td>
                <td>
                  {channel.dryoutChip ? (
                    <span
                      className={`chip ${chipToneClass(channel.dryoutTone)}`}
                      title={channel.dryoutTooltip}
                    >
                      {channel.dryout}
                    </span>
                  ) : (
                    <span className="mono" title={channel.dryoutTooltip}>
                      {channel.dryout}
                    </span>
                  )}
                </td>
                <td className="mono">{channel.hMean}</td>
                <td className="mono">{channel.chargeG}</td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>

      <p className={view.accuracy.chip ? 'chip chip-accuracy' : 'hint'} title={view.accuracy.tooltip}>
        {view.accuracy.text}
      </p>

      <div className="pl-apply-row">
        <button type="button" className="pl-btn" onClick={() => setApplyStatus(applyPlateToLoop())}>
          Apply duty + ΔP to loop
        </button>
      </div>
      {status ? (
        <p className={`${status.tone === 'ok' ? 'res-ok' : 'error-text'} pl-apply-status`}>
          {status.text}
        </p>
      ) : null}
    </>
  );
}

function WarningList({ warnings }: { warnings: SimWarning[] }) {
  return (
    <ul className="warn-list">
      {warnings.map((warning, index) => (
        <li
          key={index}
          className={`warn-item ${warning.severity}`}
          title={warning.code}
        >
          {warning.message}
        </li>
      ))}
    </ul>
  );
}
