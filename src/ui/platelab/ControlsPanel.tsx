/**
 * Plate sim controls: material, coolant-side convection, coolant temperature
 * source, wetted-surface mode, voxel size, and the run button + progress bar.
 * Store state is SI; inputs edit in display units (°C, mm) via units.ts.
 */
import { useAppStore } from '../../store/appStore';
import { fmt, fmtT, fromC, fromMm, toC, toMm } from '../units';
import ChannelsCard from './ChannelsCard';
import NumberField from './NumberField';

type MatKind = 'copper' | 'aluminum' | 'custom';

const MATERIALS: Record<Exclude<MatKind, 'custom'>, { name: string; k: number }> = {
  copper: { name: 'Copper', k: 390 },
  aluminum: { name: 'Aluminum 6061', k: 167 },
};

const WETTED_HELP: Record<'internalChannels' | 'allExceptBase' | 'floodedPool', string> = {
  internalChannels:
    'Sealed internal voids (not connected to the outside) act as coolant channels.',
  allExceptBase:
    'Every exterior face except the bottom is wetted — plate flooded in a sealed housing.',
  floodedPool:
    'Flooded pool-boiling evaporator: pool-boiling below the liquid level, vapor space above.',
};

function fmtCells(n: number): string {
  if (n >= 1e6) return `${fmt(n / 1e6, 2)} M`;
  if (n >= 1e3) return `${fmt(n / 1e3, 0)} k`;
  return fmt(n, 0);
}

export default function ControlsPanel() {
  const plate = useAppStore((s) => s.plate);
  const setPlate = useAppStore((s) => s.setPlate);
  const runPlate = useAppStore((s) => s.runPlate);
  const cycleResult = useAppStore((s) => s.cycleResult);
  const cycleStale = useAppStore((s) => s.cycleStale);
  const effectiveTcoolant = useAppStore((s) => s.effectiveTcoolant);
  const effectiveFloodedSpec = useAppStore((s) => s.effectiveFloodedSpec);

  const matKind: MatKind =
    plate.material.name === MATERIALS.copper.name && plate.material.k === MATERIALS.copper.k
      ? 'copper'
      : plate.material.name === MATERIALS.aluminum.name && plate.material.k === MATERIALS.aluminum.k
        ? 'aluminum'
        : 'custom';

  const hasCycleTe = Boolean(cycleResult?.ok && cycleResult.loops.length > 0);
  const effT = effectiveTcoolant();

  const voxelMm = toMm(plate.voxelSize);
  const bounds = plate.meshBounds;
  let cellEstimate: number | null = null;
  if (bounds && plate.voxelSize > 0) {
    cellEstimate =
      Math.max(1, Math.ceil((bounds[1][0] - bounds[0][0]) / plate.voxelSize)) *
      Math.max(1, Math.ceil((bounds[1][1] - bounds[0][1]) / plate.voxelSize)) *
      Math.max(1, Math.ceil((bounds[1][2] - bounds[0][2]) / plate.voxelSize));
  }

  const canRun = plate.mesh !== null && !plate.running;
  const progressPct = plate.progress?.pct ?? null;
  // E4/P3 M2: a commanded compressor charge (fromCycle source, solved cycle) drives the
  // level via the level-from-charge inverse — the manual level field is then read-only.
  const levelFromCharge = Boolean(
    plate.wettedMode === 'floodedPool' && effectiveFloodedSpec()?.chargeInverse,
  );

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
            const v = e.currentTarget.value as MatKind;
            if (v === 'custom') setPlate({ material: { name: 'Custom', k: plate.material.k } });
            else setPlate({ material: { ...MATERIALS[v] } });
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
              onChange={() => setPlate({ TcoolantMode: 'fromCycle' })}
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
              onChange={() => setPlate({ TcoolantMode: 'manual' })}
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
          value={plate.wettedMode}
          onChange={(e) =>
            setPlate({
              wettedMode: e.currentTarget.value as 'internalChannels' | 'allExceptBase' | 'floodedPool',
            })
          }
        >
          <option value="internalChannels">Internal channels</option>
          <option value="allExceptBase">All except base</option>
          <option value="floodedPool">Flooded pool</option>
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
        </>
      ) : null}

      <div className="pl-field">
        <label htmlFor="pl-voxel">Voxel size</label>
        <NumberField
          value={voxelMm}
          digits={2}
          min={0.25}
          max={3}
          step={0.25}
          suffix="mm"
          ariaLabel="Voxel size"
          onCommit={(mm) => setPlate({ voxelSize: fromMm(mm) })}
        />
        {voxelMm < 0.5 ? (
          <p className="warn-text">Voxels under 0.5 mm can make the solve very slow.</p>
        ) : null}
        {cellEstimate !== null ? (
          <p className="hint">
            grid ≈ <span className="mono">{fmtCells(cellEstimate)}</span> cells
            {cellEstimate > 500000 ? ' — may exceed the solver cap' : ''}
          </p>
        ) : null}
      </div>

      <button
        type="button"
        className="run-btn"
        disabled={!canRun}
        onClick={() => void runPlate()}
        title={plate.mesh ? undefined : 'Load a mesh first'}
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
