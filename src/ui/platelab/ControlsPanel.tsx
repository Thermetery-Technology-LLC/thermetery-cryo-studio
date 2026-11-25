/**
 * Plate sim controls: material, coolant-side convection, coolant temperature
 * source, wetted-surface mode, voxel size, and the run button + progress bar.
 * Store state is SI; inputs edit in display units (°C, mm) via units.ts.
 */
import { selectWorkerStatus, useAppStore } from '../../store/appStore';
import type { PlateChannelsUI } from '../../store/appStore';
import {
  selectFaceLoadBlock,
  solveForSourceLabels,
  type PlateJetDrive,
  type PlateJetUI,
} from '../../store/plateInput';
import {
  selectPlateIgnoredNote,
  selectPlateRunFreezeBlock,
} from '../../store/freezeGuardSelectors';
import { FLOODED_JET_COUNT_MAX } from '../../engine/types';
import { fmt, fmtT, fromBar, fromC, fromCm3, fromMm, toBar, toC, toCm3, toGs, toMm } from '../units';
import { plateMaterialKind, type PlateMaterialKind } from '../../domain/plate/materialPresets';
import ChannelsCard from './ChannelsCard';
import NumberField from './NumberField';
import {
  WEB_MAX_SOLID_CELLS_CLAMP,
  WEB_MAX_TOTAL_CELLS_CLAMP,
  WETTED_HELP,
  WETTED_SELECT_OPTIONS,
  bathPressureFloorNote,
  defaultJetUi,
  defaultPouredValue,
  estimateGridCells,
  jetCountFromField,
  jetFootprintNote,
  jetFromCycleAvailability,
  jetFromCycleDriveNote,
  JET_CR_MAX,
  JET_CR_MIN,
  plateFootprintTarget,
  formatCellMemory,
  formatGridCells,
  fromGs,
  gridCellCapNote,
  reducePlateChannelsPatch,
  reducePlateControlIntent,
  wettedSelectionIntent,
  wettedSelectionValue,
  type PlateControlIntent,
  type WettedSelection,
} from './platePanelModel';
import { MAX_SOLID_CELLS, MAX_TOTAL_CELLS } from '../../engine/plate/voxelize';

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

/**
 * E12β: merge one edit into the authored jet array. A no-op when no array is enabled — the group
 * only renders inside the `plate.jet` branch, so this is the same read-the-current-snapshot
 * discipline the channels patcher uses, not a second enable path. `chfMultiplier: undefined` in
 * the patch CLEARS the escape hatch (the key is present, so the spread overwrites it).
 */
function patchCurrentJet(patch: Partial<PlateJetUI>): void {
  const state = useAppStore.getState();
  const jet = state.plate.jet;
  if (!jet) return;
  state.setPlate({ jet: { ...jet, ...patch } });
}

/** The target-rect fields, in the spec's own order (plate-local mm). */
const JET_TARGET_FIELDS: readonly (readonly ['x' | 'y' | 'w' | 'd', string])[] = [
  ['x', 'x'],
  ['y', 'y'],
  ['w', 'w'],
  ['d', 'd'],
];

// E5γ: toggling the solve-for block ON defaults the designated source to the first labeled
// heat source when none is chosen (or the chosen label no longer exists), so a one-click enable
// is immediately runnable; toggling OFF leaves the designation intact for a later re-enable.
function toggleSolveFor(enabled: boolean): void {
  const state = useAppStore.getState();
  const solveFor = state.plate.solveFor;
  if (!enabled) {
    state.setPlate({ solveFor: { ...solveFor, enabled: false } });
    return;
  }
  const labels = solveForSourceLabels(state.plate.load);
  const label = labels.includes(solveFor.label) ? solveFor.label : labels[0] ?? '';
  state.setPlate({ solveFor: { ...solveFor, enabled: true, label } });
}

export default function ControlsPanel() {
  const plate = useAppStore((s) => s.plate);
  const setPlate = useAppStore((s) => s.setPlate);
  const runPlate = useAppStore((s) => s.runPlate);
  const cycleResult = useAppStore((s) => s.cycleResult);
  const cycleStale = useAppStore((s) => s.cycleStale);
  const effectiveTcoolant = useAppStore((s) => s.effectiveTcoolant);
  const effectiveFloodedSpec = useAppStore((s) => s.effectiveFloodedSpec);
  const workerStatus = useAppStore(selectWorkerStatus);

  const matKind = plateMaterialKind(plate.material);

  const hasCycleTe = Boolean(cycleResult?.ok && cycleResult.loops.length > 0);
  const effT = effectiveTcoolant();

  const voxelMm = toMm(plate.voxelSize);
  const cellEstimate = estimateGridCells(plate.meshBounds, plate.voxelSize);
  // D-V4-2: the ACTIVE total-cell cap (override or the engine default). The field clamps user input
  // at the web ceiling, but a loaded design may carry more (preserved by the sanitizer) — hence the
  // over-ceiling caution below.
  const activeCellCap = plate.maxTotalCells ?? MAX_TOTAL_CELLS;
  // D-V4-7: the ACTIVE solid-cell cap (override or the engine default). Field clamps at the web
  // ceiling (2M); a loaded design may carry more (preserved by the sanitizer) — hence the caution.
  const activeSolidCap = plate.maxSolidCells ?? MAX_SOLID_CELLS;

  const faceLoadBlock = selectFaceLoadBlock(plate.load);
  // E17 W1: the freeze guard's plate refusal, after the face-load refusal (runPlate's order), and
  // the one line naming loaded content this app keeps but does not use.
  const freezeBlock = useAppStore((s) => selectPlateRunFreezeBlock(s.freezeGuard));
  const ignoredNote = useAppStore((s) => selectPlateIgnoredNote(s.freezeGuard));
  const canRun =
    plate.mesh !== null &&
    workerStatus === 'ready' &&
    !plate.running &&
    !faceLoadBlock &&
    !freezeBlock;
  const progressPct = plate.progress?.pct ?? null;
  const solveForLabels = solveForSourceLabels(plate.load);
  // E4/P3 M2: a commanded compressor charge (fromCycle source, solved cycle) drives the
  // level via the level-from-charge inverse — the manual level field is then read-only.
  const levelFromCharge = Boolean(
    plate.wettedMode === 'floodedPool' && effectiveFloodedSpec()?.chargeInverse,
  );
  // E12γ (R7, corrected by the E12γ review — lens 4 finding 1): the two conjuncts of runPlate's
  // coupled-routing predicate that a panel can answer while the design is being authored. The
  // third ("compileGraph still yields a spec") is not answerable per render, so it keys the
  // advisory through `cycleStale` instead of the gate — see platePanelModel's contract.
  const jetPoolFromCycleSource = plate.channels.source === 'fromCycle';
  const jetPoolSpecResolved = effectiveFloodedSpec() !== null;
  const jetFromCycleAvail = jetFromCycleAvailability(jetPoolFromCycleSource, jetPoolSpecResolved);
  const jetFromCycleNote = plate.jet
    ? jetFromCycleDriveNote(
        plate.jet.drive,
        jetPoolFromCycleSource,
        jetPoolSpecResolved,
        cycleStale,
      )
    : null;

  return (
    <>
    <section className="pl-panel">
      <h3>Plate sim</h3>

      <div className="pl-field">
        <label htmlFor="pl-material">Material</label>
        <select
          id="pl-material"
          value={matKind}
          onChange={(e) => {
            const kind = e.currentTarget.value as PlateMaterialKind;
            dispatchPlateControlIntent({ materialKind: kind });
          }}
        >
          <option value="copper">Copper — k = 390 W/(m·K)</option>
          <option value="aluminum">Aluminum 6061 — k = 167 W/(m·K)</option>
          <option value="custom">Custom…</option>
        </select>
        {matKind === 'custom' ? (
          <NumberField
            value={plate.material.k}
            digits={1}
            min={0.1}
            max={3000}
            suffix="W/(m·K)"
            ariaLabel="Custom thermal conductivity"
            onCommit={(k) => setPlate({ material: { name: 'Custom', k } })}
          />
        ) : null}
      </div>

      <div className="pl-field">
        <label htmlFor="pl-hcool">Coolant HTC h</label>
        <NumberField
          value={plate.hCoolant}
          digits={0}
          min={10}
          max={200000}
          step={500}
          suffix="W/(m²·K)"
          disabled={plate.wettedMode === 'floodedPool'}
          title={
            plate.wettedMode === 'floodedPool'
              ? 'unused in flooded pool — the pool boils at Tsat of the pool pressure'
              : undefined
          }
          ariaLabel="Coolant heat transfer coefficient"
          onCommit={(h) => setPlate({ hCoolant: h })}
        />
        <p className="hint">two-phase evap: 2000–15000</p>
      </div>

      <div className="pl-field">
        <label>Coolant temperature</label>
        <div className="radio-col" role="radiogroup" aria-label="Coolant temperature source">
          <label className="radio-item">
            <input
              type="radio"
              name="pl-tcool-mode"
              checked={plate.TcoolantMode === 'fromCycle'}
              onChange={() => dispatchPlateControlIntent({ tcoolantMode: 'fromCycle' })}
            />
            <span>
              from cycle result{' '}
              {plate.TcoolantMode === 'fromCycle' ? (
                <strong className="mono">{fmtT(effT)}</strong>
              ) : null}
            </span>
          </label>
          {plate.TcoolantMode === 'fromCycle' && !hasCycleTe ? (
            <p className="hint">
              No cycle result yet — run the cycle in Builder, or the manual value below is used as
              fallback.
            </p>
          ) : null}
          {plate.TcoolantMode === 'fromCycle' && hasCycleTe && cycleStale ? (
            <p className="hint">
              Design changed since the last cycle solve — this temperature is stale; re-run the
              cycle in Builder.
            </p>
          ) : null}
          <label className="radio-item">
            <input
              type="radio"
              name="pl-tcool-mode"
              checked={plate.TcoolantMode === 'manual'}
              onChange={() => dispatchPlateControlIntent({ tcoolantMode: 'manual' })}
            />
            <span>manual</span>
          </label>
          <NumberField
            value={toC(plate.TcoolantManual)}
            digits={1}
            min={-150}
            max={150}
            step={1}
            suffix="°C"
            disabled={plate.TcoolantMode !== 'manual' || plate.wettedMode === 'floodedPool'}
            title={
              plate.wettedMode === 'floodedPool'
                ? 'unused in flooded pool — the pool boils at Tsat of the pool pressure'
                : undefined
            }
            ariaLabel="Manual coolant temperature"
            onCommit={(c) => setPlate({ TcoolantManual: fromC(c) })}
          />
        </div>
      </div>

      <div className="pl-field">
        <label htmlFor="pl-wetted">Wetted surfaces</label>
        <select
          id="pl-wetted"
          value={wettedSelectionValue(
            plate.wettedMode,
            plate.channels.bathFamily,
            plate.channels.bathFluid,
          )}
          onChange={(e) =>
            dispatchPlateControlIntent(
              wettedSelectionIntent(e.currentTarget.value as WettedSelection),
            )
          }
        >
          {WETTED_SELECT_OPTIONS.map(([value, label]) => (
            <option key={value} value={value}>
              {label}
            </option>
          ))}
        </select>
        <p className="hint">{WETTED_HELP[plate.wettedMode]}</p>
      </div>

      {plate.wettedMode === 'floodedPool' ? (
        <>
          <div className="pl-field">
            <label htmlFor="pl-flood-level">Liquid level</label>
            <NumberField
              // While the inverse is armed the disabled field shows the SOLVED level (the
              // number that actually governs), not the ignored manual value — Gate-P3
              // UI-truthfulness finding. Falls back to the manual value pre-solve.
              value={
                (levelFromCharge && plate.result?.flooded
                  ? plate.result.flooded.levelFraction
                  : plate.floodLevel) * 100
              }
              digits={0}
              min={0}
              max={100}
              step={1}
              suffix="%"
              disabled={levelFromCharge}
              title={
                levelFromCharge
                  ? 'level from charge — commanded charge on the compressor sets the level'
                  : undefined
              }
              ariaLabel="Flooded pool liquid level"
              onCommit={(pct) => setPlate({ floodLevel: pct / 100 })}
            />
          </div>

          <div className="pl-field">
            <label htmlFor="pl-flood-vaporh">Vapor-space h</label>
            <NumberField
              value={plate.floodVaporH}
              digits={0}
              min={0}
              step={5}
              suffix="W/(m²·K)"
              title="0 = adiabatic vapor space"
              ariaLabel="Flooded pool vapor-space heat transfer coefficient"
              onCommit={(h) => setPlate({ floodVaporH: h })}
            />
          </div>

          <p className="hint">
            Pool refrigerant + pressure come from the Channels source fields (manual or from
            cycle).
          </p>

          {/* E12β jet impingement (D-E12-1..6) — the OPT-IN array over the pool. Absent ⇒ no
              design key, no runtime spec, the byte-frozen jet-absent solve. Every field here is
              authoring only: the engine owns the envelope (transfer bands, hard drops, the cap and
              the floor) and states its verdict in the JET_CHF_* warnings + the Jet CHF readout. */}
          <div className="pl-field">
            <label className="pl-check">
              <input
                type="checkbox"
                checked={plate.jet !== undefined}
                onChange={(e) =>
                  setPlate({
                    jet: e.currentTarget.checked ? defaultJetUi(plate.meshBounds) : undefined,
                  })
                }
              />
              <span>Jet impingement</span>
            </label>
            <p className="hint">
              Raise the CHF ceiling on the exposed top surface inside a target footprint — the
              topmost submerged (+z) face of each column, so a bore or channel floor beneath it is
              not credited — with an impinging jet array (the pool boiling closure itself does not
              change).
            </p>
          </div>

          {plate.jet ? (
            <>
              <div className="pl-field">
                <label htmlFor="pl-jet-n">Jet count</label>
                <NumberField
                  value={plate.jet.jets}
                  digits={0}
                  min={1}
                  max={FLOODED_JET_COUNT_MAX}
                  step={1}
                  ariaLabel="Jet count"
                  onCommit={(n) => {
                    const jets = jetCountFromField(n);
                    if (jets !== null) patchCurrentJet({ jets });
                  }}
                />
                <p className="hint">N nozzles in the array.</p>
              </div>

              <div className="pl-field">
                <label htmlFor="pl-jet-d">Nozzle diameter</label>
                <NumberField
                  value={toMm(plate.jet.nozzleDiameter)}
                  digits={3}
                  min={0.001}
                  step={0.1}
                  suffix="mm"
                  ariaLabel="Nozzle diameter"
                  onCommit={(mm) => patchCurrentJet({ nozzleDiameter: fromMm(mm) })}
                />
              </div>

              {/* The drive is EXCLUSIVE (D-E12-5, three-way since E12γ): the state keeps both
                  authored numbers so a toggle loses nothing, but exactly one drive is lowered and
                  exactly one is persisted.

                  E12γ (R7, corrected by the E12γ review): "From cycle" is selectable only while
                  the run would actually route through runCoupledPlateSim, which is the only place
                  the flow is ever resolved. Two of that routing predicate's conjuncts are knowable
                  at authoring time and BOTH gate the option — the pool source is cycle-linked AND
                  the pool spec resolved. The third ("compileGraph still yields a spec") keys the
                  advisory instead. A design that carries the drive anyway still loads, and gets
                  the advisory plus the engine's own hard drop.

                  The disabled copy rides TWO surfaces (review lens 4 §5): `title` on the
                  `<option>`, which Windows draws with the OS select popup and does not reliably
                  render, AND an in-panel hint that is shown whenever the option is disabled — not
                  only when the drive is already from-cycle, which was the one case the manual-pool
                  tooltip was NOT written for. Same string on both, byte-twinned with the native
                  panel model. */}
              <div className="pl-field">
                <label htmlFor="pl-jet-drive">Drive</label>
                <select
                  id="pl-jet-drive"
                  value={plate.jet.drive}
                  onChange={(e) =>
                    patchCurrentJet({ drive: e.currentTarget.value as PlateJetDrive })
                  }
                >
                  <option value="nozzleVelocity">Nozzle-exit velocity</option>
                  <option value="volumetricFlow">Volumetric flow (array total)</option>
                  <option
                    value="fromCycle"
                    disabled={!jetFromCycleAvail.enabled}
                    title={jetFromCycleAvail.tooltip}
                  >
                    From cycle
                  </option>
                </select>
                {plate.jet.drive === 'fromCycle' ? null : plate.jet.drive === 'volumetricFlow' ? (
                  <>
                    <NumberField
                      value={toCm3(plate.jet.volumetricFlow)}
                      digits={2}
                      min={0.001}
                      step={1}
                      suffix="cm³/s"
                      ariaLabel="Jet volumetric flow"
                      onCommit={(cm3) => patchCurrentJet({ volumetricFlow: fromCm3(cm3) })}
                    />
                    <p className="hint">
                      Array TOTAL; per-jet exit velocity is Q/(N·π·d²/4).
                    </p>
                  </>
                ) : (
                  <NumberField
                    value={plate.jet.nozzleVelocity}
                    digits={3}
                    min={0.001}
                    step={0.1}
                    suffix="m/s"
                    ariaLabel="Jet nozzle velocity"
                    onCommit={(u) => patchCurrentJet({ nozzleVelocity: u })}
                  />
                )}
                {plate.jet.drive === 'fromCycle' || !jetFromCycleAvail.enabled ? (
                  <p className="hint">{jetFromCycleAvail.tooltip}</p>
                ) : null}
                {jetFromCycleNote ? <p className="warn-text">{jetFromCycleNote}</p> : null}
              </div>

              <div className="pl-field">
                <label htmlFor="pl-jet-pitch">Pitch</label>
                <NumberField
                  value={toMm(plate.jet.pitch)}
                  digits={2}
                  min={0.001}
                  step={0.5}
                  suffix="mm"
                  ariaLabel="Jet pitch"
                  onCommit={(mm) => patchCurrentJet({ pitch: fromMm(mm) })}
                />
                <p className="hint">Centre-to-centre spacing of the square array cell.</p>
              </div>

              <div className="pl-field">
                <label htmlFor="pl-jet-standoff">Standoff</label>
                <NumberField
                  value={toMm(plate.jet.standoff)}
                  digits={2}
                  min={0}
                  step={0.5}
                  suffix="mm"
                  ariaLabel="Jet standoff"
                  onCommit={(mm) => patchCurrentJet({ standoff: fromMm(mm) })}
                />
                <p className="hint">Nozzle exit to plate surface.</p>
              </div>

              {/* Target footprint (plate-local, the HeatSourceRect convention) — x/y/w/d in mm. */}
              <div className="pl-field">
                <label>Target footprint</label>
                {JET_TARGET_FIELDS.map(([key, label]) => (
                  <NumberField
                    key={key}
                    value={toMm(plate.jet!.target[key])}
                    digits={2}
                    step={1}
                    suffix="mm"
                    ariaLabel={`Jet target ${label}`}
                    onCommit={(mm) =>
                      patchCurrentJet({
                        target: { ...plate.jet!.target, [key]: fromMm(mm) },
                      })
                    }
                  />
                ))}
                <button
                  type="button"
                  onClick={() => patchCurrentJet({ target: plateFootprintTarget(plate.meshBounds) })}
                >
                  Cover the plate footprint
                </button>
                {jetFootprintNote(plate.jet.target, plate.meshBounds) ? (
                  <p className="warn-text">
                    {jetFootprintNote(plate.jet.target, plate.meshBounds)}
                  </p>
                ) : null}
              </div>

              {/* E12γ (R7): the circulation ratio rides the from-cycle drive ONLY — on any other
                  drive there is no cycle flow to scale, and a stray CR is what all three
                  design-file readers call malformed. Absent is not "1 written down": it is the
                  absent key, and the resolver's own direct-fed floor of 1 applies. */}
              {plate.jet.drive === 'fromCycle' ? (
                <div className="pl-field">
                  <label className="pl-check">
                    <input
                      type="checkbox"
                      checked={plate.jet.circulationRatio !== undefined}
                      onChange={(e) =>
                        patchCurrentJet({
                          circulationRatio: e.currentTarget.checked ? JET_CR_MIN : undefined,
                        })
                      }
                    />
                    <span>Advanced: set the circulation ratio</span>
                  </label>
                  {plate.jet.circulationRatio !== undefined ? (
                    <NumberField
                      value={plate.jet.circulationRatio}
                      digits={2}
                      min={JET_CR_MIN}
                      max={JET_CR_MAX}
                      step={0.5}
                      ariaLabel="Jet circulation ratio"
                      title={`liquid pumped past the plate per unit evaporated; outside [${JET_CR_MIN}, ${JET_CR_MAX}] the design file is refused`}
                      onCommit={(cr) => patchCurrentJet({ circulationRatio: cr })}
                    />
                  ) : (
                    <p className="hint">
                      Circulation ratio 1 — the direct-fed floor the resolver applies when no ratio
                      is authored. Recirculating flooded systems pump more liquid past the plate
                      than the cycle evaporates.
                    </p>
                  )}
                </div>
              ) : null}

              {/* D-E12-6 escape hatch — LABELED as what it is. It bypasses the correlation
                  entirely (and every envelope test on its inputs); the cap and the floor still
                  apply, and the engine says so in its own JET_CHF_OVERRIDE / _CAPPED / _FLOORED
                  warning. */}
              <div className="pl-field">
                <label className="pl-check">
                  <input
                    type="checkbox"
                    checked={plate.jet.chfMultiplier !== undefined}
                    onChange={(e) =>
                      patchCurrentJet({ chfMultiplier: e.currentTarget.checked ? 1.0 : undefined })
                    }
                  />
                  <span>Advanced: override the multiplier</span>
                </label>
                <p className="hint">
                  Bypass the correlation and impose a multiplier directly — the correlation is then
                  never evaluated.
                </p>
                {plate.jet.chfMultiplier !== undefined ? (
                  <>
                    <NumberField
                      value={plate.jet.chfMultiplier}
                      digits={3}
                      min={0.001}
                      step={0.1}
                      suffix="×"
                      ariaLabel="Jet CHF multiplier override"
                      title="an authored ceiling multiplier, not a correlation result; the cap and the floor still bind"
                      onCommit={(m) => patchCurrentJet({ chfMultiplier: m })}
                    />
                    <p className="hint">
                      Override in force — the jet correlation is not evaluated.
                    </p>
                  </>
                ) : null}
              </div>

              <p className="hint">
                Raises the CHF ceiling on the topmost submerged (+z) face of each column inside the
                footprint; a bore or channel floor below that surface, and every face outside the
                footprint, keep the plain Zuber ceiling. Threshold check with a jet-informed
                ceiling.
              </p>
            </>
          ) : null}
        </>
      ) : null}

      {plate.wettedMode === 'bath' ? (
        <>
          <div className="pl-field">
            <label>Bath fluid</label>
            <p className="hint mono">{plate.channels.bathFluid}</p>
          </div>

          {plate.channels.bathFamily === 'nucleatePool' ? (
            <>
            <div className="pl-field">
              <label htmlFor="pl-bath-p">Pool pressure</label>
              <NumberField
                value={toBar(plate.channels.bathPressure)}
                digits={2}
                min={0.01}
                max={2000}
                step={0.1}
                suffix="bar"
                ariaLabel="Bath pool pressure"
                onCommit={(bar) => patchCurrentChannels({ bathPressure: fromBar(bar) })}
              />
              <p className="hint">Open-pot pressure; the pool boils at Tsat of this pressure.</p>
              {bathPressureFloorNote(plate.channels.bathFluid, plate.channels.bathPressure) ? (
                <p className="warn-text">
                  {bathPressureFloorNote(plate.channels.bathFluid, plate.channels.bathPressure)}
                </p>
              ) : null}
            </div>

            <div className="pl-field">
              <label htmlFor="pl-bath-loop">Vapor loop</label>
              <select
                id="pl-bath-loop"
                value={plate.channels.bathLoop}
                onChange={(e) =>
                  dispatchPlateControlIntent({
                    bathLoop: e.currentTarget.value as 'open' | 'closed',
                  })
                }
              >
                <option value="open">Open — boil-off vents</option>
                <option value="closed">Closed — condenser returns condensate</option>
              </select>
              <p className="hint">
                {plate.channels.bathLoop === 'closed'
                  ? 'Closed loop: nothing is consumed — the boil-off is the vapor-generation rate.'
                  : 'Open pot: boil-off leaves the system (time-to-dry applies).'}
              </p>
            </div>
            </>
          ) : (
            <div className="pl-field">
              <label htmlFor="pl-bath-t">Bath temperature</label>
              <NumberField
                value={toC(plate.channels.bathTemp)}
                digits={1}
                min={-120}
                max={40}
                step={1}
                suffix="°C"
                ariaLabel="Bath bulk temperature"
                onCommit={(c) => patchCurrentChannels({ bathTemp: fromC(c) })}
              />
              <p className="hint">Fixed bath bulk temperature (dry-ice/IPA slurry ≈ −78.5 °C).</p>
            </div>
          )}

          <div className="pl-field">
            <label htmlFor="pl-bath-basis">Poured amount</label>
            <select
              id="pl-bath-basis"
              value={plate.channels.bathPouredBasis}
              onChange={(e) => {
                const basis = e.currentTarget.value as 'volume' | 'mass';
                patchCurrentChannels({
                  bathPouredBasis: basis,
                  bathPouredValue: defaultPouredValue(basis),
                });
              }}
            >
              <option value="volume">by volume</option>
              <option value="mass">by mass</option>
            </select>
            {plate.channels.bathPouredBasis === 'volume' ? (
              <NumberField
                value={toCm3(plate.channels.bathPouredValue)}
                digits={1}
                min={0.1}
                max={1000000}
                step={1}
                suffix="mL"
                ariaLabel="Poured volume"
                onCommit={(mL) => patchCurrentChannels({ bathPouredValue: fromCm3(mL) })}
              />
            ) : (
              <NumberField
                value={toGs(plate.channels.bathPouredValue)}
                digits={1}
                min={0.1}
                max={1000000}
                step={1}
                suffix="g"
                ariaLabel="Poured mass"
                onCommit={(g) => patchCurrentChannels({ bathPouredValue: fromGs(g) })}
              />
            )}
          </div>

          {plate.channels.bathSeal === null ? (
            <p className="warn-text">
              No interior cavity seal set — load a pot design preset so the bath solve can classify
              the enclosed cavity.
            </p>
          ) : null}
        </>
      ) : null}

      <div className="pl-field">
        <label htmlFor="pl-voxel">Voxel size</label>
        {/* Resolution is hardware/workload policy. The engine's finite-positive validation and
            the authored total/solid-cell caps are the safety boundary, so this field does not
            impose a separate min/max clamp. */}
        <NumberField
          value={voxelMm}
          digits={6}
          step="any"
          suffix="mm"
          ariaLabel="Voxel size"
          onCommit={(mm) => setPlate({ voxelSize: fromMm(mm) })}
        />
        {!(Number.isFinite(voxelMm) && voxelMm > 0) ? (
          <p className="warn-text">Voxel size must be greater than 0 mm.</p>
        ) : voxelMm < 0.5 ? (
          <p className="warn-text">Voxels under 0.5 mm can make the solve very slow.</p>
        ) : null}
        {cellEstimate !== null ? (
          <p className="hint">
            grid ≈ <span className="mono">{formatGridCells(cellEstimate)}</span> cells
            {gridCellCapNote(cellEstimate, activeCellCap, activeSolidCap)}
          </p>
        ) : null}
      </div>

      <div className="pl-field">
        <label htmlFor="pl-cellcap">Grid cell cap</label>
        <NumberField
          value={activeCellCap}
          digits={0}
          min={1}
          max={WEB_MAX_TOTAL_CELLS_CLAMP}
          step={500_000}
          ariaLabel="Grid cell cap"
          onCommit={(cells) => setPlate({ maxTotalCells: cells })}
        />
        <p className="hint">Solver working set is about 64 B per cell.</p>
        <p className="hint">
          ≈ <span className="mono">{formatCellMemory(activeCellCap)}</span> at this cap
        </p>
        {/* D-V4-7: the old solid-cell-solve-limit disclosure hint is now FALSE (the Solid cell cap
            field below lifts that limit) — removed from both engines + the manifest; the two cap
            fields' own helper copy carries the story. */}
        <p className="hint">
          The browser worker is 32-bit, so a very large grid can exhaust the tab&apos;s memory.
        </p>
        {activeCellCap > WEB_MAX_TOTAL_CELLS_CLAMP ? (
          <p className="warn-text">
            This design&apos;s cap exceeds the {formatGridCells(WEB_MAX_TOTAL_CELLS_CLAMP)}-cell
            browser ceiling; it will still run but may be slow or exhaust memory.
          </p>
        ) : null}
      </div>

      {/* D-V4-7: Solid cell cap — the solver-unknown (CG) cap. Web field clamps at 2M (single-
          threaded-worker latency); native clamps at the structural ceiling (same-field-different-
          clamp divergence D-V4-2 recorded). The label is the shared manifest-pinned literal. */}
      <div className="pl-field">
        <label htmlFor="pl-solidcap">Solid cell cap</label>
        <NumberField
          value={activeSolidCap}
          digits={0}
          min={1}
          max={WEB_MAX_SOLID_CELLS_CLAMP}
          step={100_000}
          ariaLabel="Solid cell cap"
          onCommit={(cells) => setPlate({ maxSolidCells: cells })}
        />
        {/* Manifest-pinned shared literal — a JS string (not JSX text) so the apostrophe is the
            byte the native twin + bathStringParity.json carry, not an &apos; entity. */}
        <p className="hint">{"Solid cells are the linear solver's unknowns."}</p>
        <p className="hint">
          The browser worker solves on one thread, so a large solid count means long solves.
        </p>
        {activeSolidCap > WEB_MAX_SOLID_CELLS_CLAMP ? (
          <p className="warn-text">
            This design&apos;s cap exceeds the {formatGridCells(WEB_MAX_SOLID_CELLS_CLAMP)}-cell
            browser ceiling; it will still run but may be very slow.
          </p>
        ) : null}
      </div>

      <div className="pl-field">
        <label className="pl-check">
          <input
            type="checkbox"
            checked={plate.solveFor.enabled}
            onChange={(e) => toggleSolveFor(e.currentTarget.checked)}
          />
          <span>Solve for power</span>
        </label>
        <p className="hint">
          Solve for the allowable power of a designated source under a junction-temperature limit.
        </p>
        {plate.solveFor.enabled ? (
          solveForLabels.length > 0 ? (
            <>
              <label htmlFor="pl-solvefor-src">Designated source</label>
              <select
                id="pl-solvefor-src"
                value={plate.solveFor.label}
                onChange={(e) =>
                  setPlate({ solveFor: { ...plate.solveFor, label: e.currentTarget.value } })
                }
              >
                {solveForLabels.map((label, index) => (
                  <option key={`${label}-${index}`} value={label}>
                    {label}
                  </option>
                ))}
              </select>
              <label htmlFor="pl-solvefor-tj">Max junction temperature</label>
              <NumberField
                value={toC(plate.solveFor.maxJunctionTemp)}
                digits={1}
                min={-150}
                max={500}
                step={1}
                suffix="°C"
                ariaLabel="Max junction temperature"
                onCommit={(c) =>
                  setPlate({ solveFor: { ...plate.solveFor, maxJunctionTemp: fromC(c) } })
                }
              />
            </>
          ) : (
            <p className="warn-text">
              Label a heat source to designate it as the solve-for source.
            </p>
          )
        ) : null}
      </div>

      {faceLoadBlock ? <p className="warn-text" role="alert">{faceLoadBlock}</p> : null}
      {freezeBlock ? <p className="warn-text" role="alert">{freezeBlock}</p> : null}
      {ignoredNote ? <p className="hint">{ignoredNote}</p> : null}
      <button
        type="button"
        className="run-btn"
        disabled={!canRun}
        onClick={() => void runPlate()}
        title={faceLoadBlock ?? freezeBlock ?? (plate.mesh ? undefined : 'Load a mesh first')}
      >
        {plate.running ? 'Solving…' : 'Run plate sim'}
      </button>
      {plate.running ? (
        <>
          <div className="progress" role="progressbar" aria-valuenow={progressPct ?? undefined}>
            <div
              className={`progress-bar${progressPct === null ? ' indeterminate' : ''}`}
              style={progressPct === null ? undefined : { width: `${progressPct}%` }}
            />
          </div>
          <p className="progress-note">
            {plate.progress?.note ?? 'working'}
            {progressPct !== null ? ` — ${fmt(progressPct, 0)}%` : ''}
          </p>
        </>
      ) : null}
    </section>
    <ChannelsCard />
    </>
  );
}

