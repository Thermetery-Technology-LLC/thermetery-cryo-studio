/**
 * E1 "Refrigerant channels" card for the plate sim controls. Enable toggle +
 * source (From cycle / Manual), manual inlet-state fields, boiling correlation,
 * and the port-region controls (auto-propose / clear + readouts). Display/input
 * only: no correlation or property math lives here — the auto-propose geometry
 * is a pure helper in geometry.ts, and the solver-facing spec is assembled by
 * the store's effectiveChannelSpec(). All state edits go through
 * setPlate({ channels: { ...current, ...patch } }).
 */
import { useAppStore } from '../../store/appStore';
import type { PlateChannelsUI } from '../../store/appStore';
import type { BoilingCorrelation, PortRegion } from '../../engine/types';
import { fmtMm, fromBar, toBar, toGs } from '../units';

/** g/s → kg/s (units.ts is a contract and has only the SI→display direction). */
const fromGs = (gs: number): number => gs / 1e3;
import { proposePorts } from './geometry';
import NumberField from './NumberField';

/** One-line mm readout of a port box/sphere in plate-local coordinates. */
function portReadout(r: PortRegion | null): string {
  if (!r) return 'not set';
  if (r.shape === 'box') {
    const [x0, y0, z0] = r.min;
    const [x1, y1, z1] = r.max;
    return `box (${fmtMm(x0, 1)}, ${fmtMm(y0, 1)}, ${fmtMm(z0, 1)}) → (${fmtMm(x1, 1)}, ${fmtMm(y1, 1)}, ${fmtMm(z1, 1)})`;
  }
  const [cx, cy, cz] = r.center;
  return `sphere r ${fmtMm(r.radius, 1)} @ (${fmtMm(cx, 1)}, ${fmtMm(cy, 1)}, ${fmtMm(cz, 1)})`;
}

export default function ChannelsCard() {
  const channels = useAppStore((s) => s.plate.channels);
  const bounds = useAppStore((s) => s.plate.meshBounds);
  const wettedMode = useAppStore((s) => s.plate.wettedMode);
  const setPlate = useAppStore((s) => s.setPlate);
  const cycleResult = useAppStore((s) => s.cycleResult);

  const patch = (p: Partial<PlateChannelsUI>) =>
    setPlate({ channels: { ...channels, ...p } });

  const hasMesh = bounds !== null;
  const hasCycle = Boolean(cycleResult?.ok && cycleResult.loops.length > 0);
  // floodedPool bypasses the E1 per-channel march entirely (effectiveChannelSpec
  // returns null); only the pool source (refrigerant/pressure) still matters, and
  // effectiveFloodedSpec reads it regardless of channels.enabled — so the card
  // shows just that, always visible, instead of the enable-gated march UI.
  const isFlooded = wettedMode === 'floodedPool';

  const autoPropose = () => {
    if (!bounds) return;
    const ports = proposePorts(bounds[0], bounds[1]);
    if (!ports) return;
    patch({ inlet: ports.inlet, outlet: ports.outlet });
  };

  const clearPorts = () => patch({ inlet: null, outlet: null });

  return (
    <section className="pl-panel">
      <div className="pl-panel-head">
        <h3>Refrigerant channels</h3>
        {!isFlooded ? (
          <label className="vp-check" title="Run a per-channel two-phase march instead of the uniform coolant BC">
            <input
              type="checkbox"
              checked={channels.enabled}
              onChange={(e) => patch({ enabled: e.currentTarget.checked })}
            />
            <span>enable</span>
          </label>
        ) : null}
      </div>

      {!isFlooded && !hasMesh ? (
        <p className="hint">Load a mesh to designate ports and run the per-channel march.</p>
      ) : null}

      {isFlooded ? (
        <>
          <div className="pl-field">
            <label htmlFor="pl-ch-source">Pool source</label>
            <select
              id="pl-ch-source"
              value={channels.source}
              onChange={(e) =>
                patch({ source: e.currentTarget.value as PlateChannelsUI['source'] })
              }
            >
              <option value="fromCycle">From cycle</option>
              <option value="manual">Manual</option>
            </select>
            {channels.source === 'fromCycle' && !hasCycle ? (
              <p className="hint">No cycle result yet — run the cycle in Builder, or switch to Manual.</p>
            ) : null}
          </div>

          {channels.source === 'manual' ? (
            <>
              <div className="pl-field">
                <label htmlFor="pl-ch-refrig">Refrigerant</label>
                <input
                  id="pl-ch-refrig"
                  type="text"
                  value={channels.refrigerantManual ?? ''}
                  placeholder="from graph"
                  aria-label="Manual refrigerant fluid name"
                  onChange={(e) => {
                    const v = e.currentTarget.value.trim();
                    patch({ refrigerantManual: v.length > 0 ? v : null });
                  }}
                />
              </div>

              <div className="pl-field">
                <label htmlFor="pl-ch-pin">Inlet pressure</label>
                <NumberField
                  value={toBar(channels.inletPressureManual)}
                  digits={2}
                  min={0.1}
                  max={2000}
                  step={0.5}
                  suffix="bar"
                  ariaLabel="Manual inlet pressure"
                  onCommit={(bar) => patch({ inletPressureManual: fromBar(bar) })}
                />
              </div>
            </>
          ) : null}

          <p className="hint">
            Sets the pool state for the flooded solve — the per-channel march never runs in
            flooded pool mode.
          </p>
        </>
      ) : channels.enabled ? (
        <>
          <div className="pl-field">
            <label htmlFor="pl-ch-source">Inlet state source</label>
            <select
              id="pl-ch-source"
              value={channels.source}
              onChange={(e) =>
                patch({ source: e.currentTarget.value as PlateChannelsUI['source'] })
              }
            >
              <option value="fromCycle">From cycle</option>
              <option value="manual">Manual</option>
            </select>
            {channels.source === 'fromCycle' && !hasCycle ? (
              <p className="hint">No cycle result yet — run the cycle in Builder, or switch to Manual.</p>
            ) : null}
          </div>

          {channels.source === 'manual' ? (
            <>
              <div className="pl-field">
                <label htmlFor="pl-ch-refrig">Refrigerant</label>
                <input
                  id="pl-ch-refrig"
                  type="text"
                  value={channels.refrigerantManual ?? ''}
                  placeholder="from graph"
                  aria-label="Manual refrigerant fluid name"
                  onChange={(e) => {
                    const v = e.currentTarget.value.trim();
                    patch({ refrigerantManual: v.length > 0 ? v : null });
                  }}
                />
              </div>

              <div className="pl-field">
                <label htmlFor="pl-ch-mdot">Mass flow ṁ</label>
                <NumberField
                  value={toGs(channels.mdotManual)}
                  digits={2}
                  min={0.01}
                  max={100000}
                  step={0.1}
                  suffix="g/s"
                  ariaLabel="Manual refrigerant mass flow"
                  onCommit={(gs) => patch({ mdotManual: fromGs(gs) })}
                />
              </div>

              <div className="pl-field">
                <label htmlFor="pl-ch-pin">Inlet pressure</label>
                <NumberField
                  value={toBar(channels.inletPressureManual)}
                  digits={2}
                  min={0.1}
                  max={2000}
                  step={0.5}
                  suffix="bar"
                  ariaLabel="Manual inlet pressure"
                  onCommit={(bar) => patch({ inletPressureManual: fromBar(bar) })}
                />
              </div>

              <div className="pl-field">
                <label htmlFor="pl-ch-xin">Inlet quality</label>
                <NumberField
                  value={channels.inletQualityManual}
                  digits={2}
                  min={0}
                  max={1}
                  step={0.05}
                  ariaLabel="Manual inlet vapor quality"
                  onCommit={(x) => patch({ inletQualityManual: x })}
                />
                <p className="hint">0 = saturated liquid, 1 = saturated vapor.</p>
              </div>
            </>
          ) : null}

          <div className="pl-field">
            <label htmlFor="pl-ch-corr">Boiling correlation</label>
            <select
              id="pl-ch-corr"
              value={channels.correlation}
              onChange={(e) =>
                patch({ correlation: e.currentTarget.value as BoilingCorrelation })
              }
            >
              <option value="gungorWinterton">Gungor–Winterton (default)</option>
              <option value="kandlikar">Kandlikar (cross-check)</option>
            </select>
          </div>

          <div className="pl-field">
            <label>Port regions</label>
            <dl className="res-grid pl-port-grid">
              <dt>inlet</dt>
              <dd className="pl-port-read">{portReadout(channels.inlet)}</dd>
              <dt>outlet</dt>
              <dd className="pl-port-read">{portReadout(channels.outlet)}</dd>
            </dl>
            <div className="pl-btn-row">
              <button
                type="button"
                className="pl-btn"
                disabled={!hasMesh}
                title={hasMesh ? undefined : 'Load a mesh first'}
                onClick={autoPropose}
              >
                Auto-propose ports
              </button>
              <button
                type="button"
                className="pl-btn ghost"
                disabled={!channels.inlet && !channels.outlet}
                onClick={clearPorts}
              >
                Clear
              </button>
            </div>
            <p className="hint">
              Auto-propose bands the two ends of the plate&apos;s longest horizontal axis.
            </p>
            {hasMesh && (!channels.inlet || !channels.outlet) ? (
              <p className="warn-text">Both ports must be set before the per-channel march runs.</p>
            ) : null}
          </div>
        </>
      ) : null}
    </section>
  );
}
