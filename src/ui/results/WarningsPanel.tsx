/**
 * Warnings panel: system + per-loop SimWarnings grouped by severity
 * (critical, warning, info), each tagged with its source loop.
 */
import type { SimWarning, WarningSeverity } from '../../engine/types';

export interface TaggedWarning extends SimWarning {
  /** Where the warning came from, e.g. 'System', 'Low stage'. */
  source: string;
}

const SEVERITY_ORDER: WarningSeverity[] = ['critical', 'warning', 'info'];

const SEVERITY_TITLE: Record<WarningSeverity, string> = {
  critical: 'Critical',
  warning: 'Warnings',
  info: 'Info',
};

function SeverityIcon({ severity }: { severity: WarningSeverity }) {
  return (
    <span className={`rv-sev rv-sev-${severity}`} aria-hidden="true">
      {severity === 'info' ? 'i' : '!'}
    </span>
  );
}

export default function WarningsPanel({ warnings }: { warnings: TaggedWarning[] }) {
  return (
    <section className="rv-card">
      <h3 className="rv-card-title">Warnings</h3>
      {warnings.length === 0 ? (
        <p className="rv-no-warnings">
          <span className="rv-sev rv-sev-ok" aria-hidden="true">
            ✓
          </span>
          No warnings
        </p>
      ) : (
        SEVERITY_ORDER.map((sev) => {
          const group = warnings.filter((w) => w.severity === sev);
          if (group.length === 0) return null;
          return (
            <div key={sev} className="rv-warn-group">
              <h4 className={`rv-warn-group-title rv-warn-group-${sev}`}>
                {SEVERITY_TITLE[sev]} ({group.length})
              </h4>
              <ul className="rv-warn-list">
                {group.map((w, i) => (
                  <li key={`${w.source}-${w.code}-${i}`} className="rv-warn-row">
                    <SeverityIcon severity={sev} />
                    <div className="rv-warn-body">
                      <span className="rv-warn-msg">{w.message}</span>
                      <span className="rv-warn-meta">
                        {w.source} · {w.code}
                      </span>
                    </div>
                  </li>
                ))}
              </ul>
            </div>
          );
        })
      )}
    </section>
  );
}
