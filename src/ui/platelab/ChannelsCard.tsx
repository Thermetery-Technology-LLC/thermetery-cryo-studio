/**
 * E1 "Refrigerant channels" card for the plate sim controls. Enable toggle +
 * source (From cycle / Manual), manual inlet-state fields, boiling correlation,
 * and the port-region controls (auto-propose / clear + readouts). Display/input
 * only: no correlation or property math lives here — the auto-propose geometry
 * is a pure helper in src/domain/plate/proposePorts.ts, and the solver-facing spec is assembled by
 * the store's effectiveChannelSpec(). Edits reduce over the live store snapshot
 * before setPlate so blur commits and structural changes cannot overwrite each other.
 */
import { useAppStore } from '../../store/appStore';
import type { PlateChannelsUI } from '../../store/appStore';
import type { BoilingCorrelation, ChannelPhase } from '../../engine/types';
import { fromBar, fromC, toBar, toC, toGs } from '../units';
import { proposePorts } from '../../domain/plate/proposePorts';
import NumberField from './NumberField';
import {
  channelsCardPresentation,
  fromGs,
  portReadout,
  reducePlateChannelsPatch,
  reducePlateControlIntent,
  type PlateControlIntent,
} from './platePanelModel';

function dispatchPlateControlIntent(intent: PlateControlIntent): void {
  const state = useAppStore.getState();
  const patch = reducePlateControlIntent(state.plate, intent);
  if (patch) state.setPlate(patch);
}

function patchCurrentChannels(patch: Partial<PlateChannelsUI>): void {
  const state = useAppStore.getState();
  const channels = reducePlateChannelsPatch(state.plate.channels, patch);
  if (channels) state.setPlate({ channels });
}

export default function ChannelsCard() {
  const channels = useAppStore((s) => s.plate.channels);
  const bounds = useAppStore((s) => s.plate.meshBounds);
  const wettedMode = useAppStore((s) => s.plate.wettedMode);
  const cycleResult = useAppStore((s) => s.cycleResult);

  const hasMesh = bounds !== null;
  const hasCycle = Boolean(cycleResult?.ok && cycleResult.loops.length > 0);
  // floodedPool bypasses the E1 per-channel march entirely (effectiveChannelSpec
  // returns null); only the pool source (refrigerant/pressure) still matters, and
  // effectiveFloodedSpec reads it regardless of channels.enabled — so the card
  // shows just that, always visible, instead of the enable-gated march UI.
  const presentation = channelsCardPresentation(wettedMode, channels, hasMesh, hasCycle);
  const { isFlooded, isBath } = presentation;

  const autoPropose = () => {
    if (!bounds) return;
    const ports = proposePorts(bounds[0], bounds[1]);
    if (!ports) return;
    patchCurrentChannels({ inlet: ports.inlet, outlet: ports.outlet });
  };

  const clearPorts = () => patchCurrentChannels({ inlet: null, outlet: null });

  return (
    <section className="pl-panel">
      <div className="pl-panel-head">
        <h3>Refrigerant channels</h3>
        {!isFlooded && !isBath ? (
          <label className="vp-check" title="Run a per-channel two-phase march instead of the uniform coolant BC">
            <input
              type="checkbox"
              checked={channels.enabled}
              onChange={(e) =>
                dispatchPlateControlIntent({ channelsEnabled: e.currentTarget.checked })
              }
            />
            <span>enable</span>
          </label>
        ) : null}
      </div>

      {presentation.showMissingMeshHint ? (
        <p className="hint">Load a mesh to designate ports and run the per-channel march.</p>
      ) : null}

      {isBath ? (
        <p className="hint">
          Bath cooling is configured in the Plate sim panel above — the per-channel march never runs
          in bath mode.
        </p>
      ) : isFlooded ? (
        <>
          <div className="pl-field">
            <label htmlFor="pl-ch-source">Pool source</label>
            <select
              id="pl-ch-source"
              value={channels.source}
              onChange={(e) =>
                dispatchPlateControlIntent({
                  channelsSource: e.currentTarget.value as PlateChannelsUI['source'],
                })
              }
            >
              <option value="fromCycle">From cycle</option>
              <option value="manual">Manual</option>
            </select>
            {presentation.showSourceMissingHint ? (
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
                    patchCurrentChannels({ refrigerantManual: v.length > 0 ? v : null });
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
                  onCommit={(bar) =>
                    patchCurrentChannels({ inletPressureManual: fromBar(bar) })
                  }
                />
              </div>
            </>
          ) : null}

          <p className="hint">
            Sets the pool state for the flooded solve — the per-channel march never runs in
            flooded pool mode.
          </p>
        </>
      ) : presentation.showChannelMarchFields ? (
        <>
          <div className="pl-field">
            <label htmlFor="pl-ch-phase">Coolant phase</label>
            <select
              id="pl-ch-phase"
              value={channels.phase}
              onChange={(e) =>
                dispatchPlateControlIntent({
                  channelsPhase: e.currentTarget.value as ChannelPhase,
                })
              }
            >
              <option value="twoPhase">Two-phase (boiling refrigerant)</option>
              <option value="singlePhase">Single-phase (waterblock)</option>
              <option value="supercritical">Supercritical (experimental, sCO₂)</option>
            </select>
          </div>

          {presentation.isSupercritical ? (
            <>
              <div className="pl-field">
                <label>Coolant fluid</label>
                <p className="hint mono">CO₂ (R744)</p>
              </div>

              <div className="pl-field">
                <label htmlFor="pl-ch-tin">Inlet temperature</label>
                <NumberField
                  value={toC(channels.inletTemperature)}
                  digits={1}
                  min={-20}
                  max={300}
                  step={1}
                  suffix="°C"
                  ariaLabel="Supercritical inlet temperature"
                  onCommit={(c) => patchCurrentChannels({ inletTemperature: fromC(c) })}
                />
                <p className="hint">Bulk inlet above the critical point stays a single dense phase.</p>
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
                  ariaLabel="Supercritical mass flow"
                  onCommit={(gs) => patchCurrentChannels({ mdotManual: fromGs(gs) })}
                />
              </div>

              <div className="pl-field">
                <label htmlFor="pl-ch-pin">Operating pressure</label>
                <NumberField
                  value={toBar(channels.inletPressureManual)}
                  digits={2}
                  min={0.1}
                  max={2000}
                  step={0.5}
                  suffix="bar"
                  ariaLabel="Supercritical operating pressure"
                  onCommit={(bar) =>
                    patchCurrentChannels({ inletPressureManual: fromBar(bar) })
                  }
                />
                <p className="hint">
                  Must exceed the CO₂ critical pressure — a sub-critical operating pressure is
                  refused before the solve.
                </p>
              </div>
            </>
          ) : presentation.isSinglePhase ? (
            <>
              <div className="pl-field">
                <label>Coolant fluid</label>
                <p className="hint mono">Water (R718)</p>
              </div>

              <div className="pl-field">
                <label htmlFor="pl-ch-tin">Inlet temperature</label>
                <NumberField
                  value={toC(channels.inletTemperature)}
                  digits={1}
                  min={0}
                  max={95}
                  step={1}
                  suffix="°C"
                  ariaLabel="Single-phase inlet temperature"
                  onCommit={(c) => patchCurrentChannels({ inletTemperature: fromC(c) })}
                />
                <p className="hint">Subcooled water inlet; the die temperature rises above it.</p>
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
                  ariaLabel="Single-phase mass flow"
                  onCommit={(gs) => patchCurrentChannels({ mdotManual: fromGs(gs) })}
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
                  ariaLabel="Single-phase inlet pressure"
                  onCommit={(bar) =>
                    patchCurrentChannels({ inletPressureManual: fromBar(bar) })
                  }
                />
              </div>
            </>
          ) : (
            <>
              <div className="pl-field">
                <label htmlFor="pl-ch-source">Inlet state source</label>
                <select
                  id="pl-ch-source"
                  value={channels.source}
                  onChange={(e) =>
                    dispatchPlateControlIntent({
                      channelsSource: e.currentTarget.value as PlateChannelsUI['source'],
                    })
                  }
                >
                  <option value="fromCycle">From cycle</option>
                  <option value="manual">Manual</option>
                </select>
                {presentation.showSourceMissingHint ? (
                  <p className="hint">No cycle result yet — run the cycle in Builder, or switch to Manual.</p>
                ) : null}
              </div>

              {presentation.showTwoPhaseSourceFields ? (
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
                        patchCurrentChannels({ refrigerantManual: v.length > 0 ? v : null });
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
                      onCommit={(gs) => patchCurrentChannels({ mdotManual: fromGs(gs) })}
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
                      onCommit={(bar) =>
                        patchCurrentChannels({ inletPressureManual: fromBar(bar) })
                      }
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
                      onCommit={(x) => patchCurrentChannels({ inletQualityManual: x })}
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
                    dispatchPlateControlIntent({
                      channelsCorrelation: e.currentTarget.value as BoilingCorrelation,
                    })
                  }
                >
                  <option value="gungorWinterton">Gungor–Winterton (default)</option>
                  <option value="kandlikar">Kandlikar (cross-check)</option>
                </select>
              </div>
            </>
          )}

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
                disabled={!presentation.canAutoPropose}
                title={presentation.canAutoPropose ? undefined : 'Load a mesh first'}
                onClick={autoPropose}
              >
                Auto-propose ports
              </button>
              <button
                type="button"
                className="pl-btn ghost"
                disabled={!presentation.canClearPorts}
                onClick={clearPorts}
              >
                Clear
              </button>
            </div>
            <p className="hint">
              Auto-propose bands the two ends of the plate&apos;s longest horizontal axis.
            </p>
            {presentation.showPortsIncompleteWarning ? (
              <p className="warn-text">Both ports must be set before the per-channel march runs.</p>
            ) : null}
          </div>
        </>
      ) : null}
    </section>
  );
}
