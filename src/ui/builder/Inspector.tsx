/**
 * Part inspector — right-hand panel editing the selected node's parameters.
 * Store values are strict SI; every field converts to display units
 * (cm³/rev, rpm, °C, mm) via src/ui/units.ts at this presentation boundary.
 */
import { useState } from 'react';
import { useAppStore } from '../../store/appStore';
import type {
  ColdPlateData,
  CompressorData,
  CondenserData,
  EvaporatorData,
  PartData,
  PartNode,
} from '../../store/graphTypes';
import { PART_LABELS } from '../../store/graphTypes';
import { fmtQ, fmtT, fromC, fromCm3, fromMm, fromRpm, toC, toCm3, toMm, toRpm } from '../units';
import { partName } from './compile';
import { PartIcon } from './icons';

// ---------------------------------------------------------------------------
// Small controlled number field (display units in/out via to/from converters)
// ---------------------------------------------------------------------------

function roundTo(v: number, digits: number): number {
  const f = 10 ** digits;
  return Math.round(v * f) / f;
}

interface NumRowProps {
  label: string;
  unit: string;
  /** Current SI value. */
  value: number;
  /** SI → display. Default identity. */
  toDisplay?: (si: number) => number;
  /** Display → SI. Default identity. */
  fromDisplay?: (d: number) => number;
  digits?: number;
  step?: number;
  min?: number; // display units
  max?: number; // display units
  disabled?: boolean;
  title?: string;
  onCommit: (si: number) => void;
}

function NumRow({
  label,
  unit,
  value,
  toDisplay = (v) => v,
  fromDisplay = (v) => v,
  digits = 3,
  step,
  min,
  max,
  disabled,
  title,
  onCommit,
}: NumRowProps) {
  // Buffer the text locally while the field is focused: committing (and
  // clamping) per keystroke rewrites the input under the cursor, so "0.7"
  // typed into a min-0.05 field would be clamped at "0" and end up wrong.
  // draft === null → not editing → render the store-derived value.
  const [draft, setDraft] = useState<string | null>(null);
  const display = roundTo(toDisplay(value), digits);
  const storeText = Number.isFinite(display) ? String(display) : '';

  const commit = (raw: string) => {
    const d = Number.parseFloat(raw);
    if (!Number.isFinite(d)) return; // empty/partial input: keep the store value
    const lo = min ?? -Infinity;
    const hi = max ?? Infinity;
    onCommit(fromDisplay(Math.min(hi, Math.max(lo, d))));
  };

  return (
    <label className="insp-row" title={title}>
      <span className="insp-label">{label}</span>
      <span className="insp-input">
        <input
          type="number"
          value={draft ?? storeText}
          step={step}
          min={min}
          max={max}
          disabled={disabled}
          onFocus={() => setDraft(storeText)}
          onChange={(e) => setDraft(e.target.value)}
          onBlur={(e) => {
            // untouched focus+blur must not re-commit (it would mark results stale)
            if (draft !== null && draft !== storeText) commit(e.currentTarget.value);
            setDraft(null); // re-sync to the (possibly clamped) committed value
          }}
          onKeyDown={(e) => {
            if (e.key === 'Enter') {
              e.currentTarget.blur(); // blur commits
            } else if (e.key === 'Escape') {
              setDraft(storeText); // revert the draft
            }
          }}
        />
        <span className="insp-unit">{unit}</span>
      </span>
    </label>
  );
}

// ---------------------------------------------------------------------------
// Per-kind editors
// ---------------------------------------------------------------------------

type Patch = (patch: Partial<PartData>) => void;

function CompressorEditor({ d, patch }: { d: CompressorData; patch: Patch }) {
  const fluids = useAppStore((s) => s.fluids);
  const options = fluids.length > 0 ? fluids : [{ name: d.refrigerant, label: d.refrigerant }];
  return (
    <>
      <label className="insp-row">
        <span className="insp-label">Refrigerant</span>
        <span className="insp-input">
          <select value={d.refrigerant} onChange={(e) => patch({ refrigerant: e.target.value })}>
            {!options.some((f) => f.name === d.refrigerant) && (
              <option value={d.refrigerant}>{d.refrigerant}</option>
            )}
            {options.map((f) => (
              <option key={f.name} value={f.name}>
                {f.label}
              </option>
            ))}
          </select>
        </span>
      </label>
      <NumRow
        label="Displacement"
        unit="cm³/rev"
        value={d.displacement}
        toDisplay={toCm3}
        fromDisplay={fromCm3}
        digits={2}
        step={0.5}
        min={0.01}
        onCommit={(v) => patch({ displacement: v })}
      />
      <NumRow
        label="Speed"
        unit="rpm"
        value={d.speed}
        toDisplay={toRpm}
        fromDisplay={fromRpm}
        digits={0}
        step={50}
        min={1}
        onCommit={(v) => patch({ speed: v })}
      />
      <NumRow
        label="η volumetric"
        unit=""
        value={d.etaVolumetric}
        digits={2}
        step={0.01}
        min={0.05}
        max={1}
        onCommit={(v) => patch({ etaVolumetric: v })}
      />
      <NumRow
        label="η-vol slope"
        unit="/PR"
        title="Volumetric efficiency lost per unit of pressure ratio above 1"
        value={d.etaVolSlope}
        digits={3}
        step={0.005}
        min={0}
        max={0.2}
        onCommit={(v) => patch({ etaVolSlope: v })}
      />
      <NumRow
        label="η isentropic"
        unit=""
        value={d.etaIsentropic}
        digits={2}
        step={0.01}
        min={0.05}
        max={1}
        onCommit={(v) => patch({ etaIsentropic: v })}
      />
      <NumRow
        label="Heat loss"
        unit="frac"
        title="Fraction of shaft work rejected to ambient instead of entering the gas"
        value={d.heatLossFraction}
        digits={2}
        step={0.01}
        min={0}
        max={0.5}
        onCommit={(v) => patch({ heatLossFraction: v })}
      />
      <NumRow
        label="Refrigerant charge"
        unit="g"
        title="0 = no commanded charge (flooded level stays manual)"
        value={d.refrigerantCharge ?? 0}
        digits={0}
        step={10}
        min={0}
        onCommit={(v) => patch({ refrigerantCharge: v > 0 ? v : undefined })}
      />
    </>
  );
}

/**
 * Volumetric heat capacity ρ·cp of the condenser cooling medium, J/(m³·K) —
 * the display-boundary conversion between the fan/pump flow knob (m³/h) and
 * the engine's mediumFlowCapacity (W/K): C = ρ·cp · V̇/3600.
 * Air at ~25 °C: 1.184 kg/m³ × 1006 J/(kg·K); water: 997 × 4180.
 */
const MEDIUM_RHO_CP: Record<'air' | 'water', number> = {
  air: 1191,
  water: 4.167e6,
};

function condenserMedium(d: CondenserData): 'air' | 'water' {
  return d.medium === 'water' ? 'water' : 'air';
}

function capacityFromFlow(medium: 'air' | 'water', flowM3h: number): number {
  return (MEDIUM_RHO_CP[medium] * flowM3h) / 3600;
}

function CondenserEditor({ d, patch }: { d: CondenserData; patch: Patch }) {
  const fixedT = !Number.isFinite(d.mediumFlowCapacity);
  const medium = condenserMedium(d);
  const fanDriven = d.airflow > 0 && !fixedT;
  return (
    <>
      <NumRow
        label="UA"
        unit="W/K"
        value={d.UA}
        digits={1}
        step={10}
        min={0.1}
        onCommit={(v) => patch({ UA: v })}
      />
      <NumRow
        label="Medium inlet"
        unit="°C"
        value={d.mediumInletT}
        toDisplay={toC}
        fromDisplay={fromC}
        digits={1}
        step={1}
        onCommit={(v) => patch({ mediumInletT: v })}
      />
      <label className="insp-row insp-row--check">
        <span className="insp-label">Fixed-T reservoir</span>
        <input
          type="checkbox"
          checked={fixedT}
          onChange={(e) =>
            patch(
              e.target.checked
                ? { mediumFlowCapacity: Number.POSITIVE_INFINITY, airflow: 0 }
                : { mediumFlowCapacity: 500 },
            )
          }
        />
      </label>
      {!fixedT && (
        <>
          <label className="insp-row">
            <span className="insp-label">Medium</span>
            <span className="insp-input">
              <select
                value={medium}
                onChange={(e) => {
                  const m = e.target.value === 'water' ? 'water' : 'air';
                  // keep the derived capacity in sync when the fan is driving it
                  patch(
                    d.airflow > 0
                      ? { medium: m, mediumFlowCapacity: capacityFromFlow(m, d.airflow) }
                      : { medium: m },
                  );
                }}
              >
                <option value="air">Air</option>
                <option value="water">Water</option>
              </select>
            </span>
          </label>
          <NumRow
            label="Fan / pump flow"
            unit="m³/h"
            title="Volumetric flow of the cooling medium — sets ṁ·cp below (0 = enter ṁ·cp directly)"
            value={d.airflow}
            digits={0}
            step={medium === 'air' ? 50 : 0.2}
            min={0}
            onCommit={(v) => patch({ airflow: v, mediumFlowCapacity: capacityFromFlow(medium, v) })}
          />
          <NumRow
            label="Medium ṁ·cp"
            unit="W/K"
            value={d.mediumFlowCapacity}
            digits={0}
            step={50}
            min={1}
            title={fanDriven ? 'Derived from the fan/pump flow above; editing decouples it' : undefined}
            // A hand-entered capacity takes over: zero the fan knob so the two
            // never silently disagree.
            onCommit={(v) => patch({ mediumFlowCapacity: v, airflow: 0 })}
          />
          {fanDriven && (
            <p className="insp-note">
              ṁ·cp = {medium} × {d.airflow.toFixed(0)} m³/h
            </p>
          )}
        </>
      )}
      <NumRow
        label="Subcooling"
        unit="K"
        value={d.subcooling}
        digits={1}
        step={0.5}
        min={0}
        onCommit={(v) => patch({ subcooling: v })}
      />
    </>
  );
}

function EvaporatorEditor({ d, patch }: { d: EvaporatorData; patch: Patch }) {
  return (
    <>
      <NumRow
        label="UA"
        unit="W/K"
        value={d.UA}
        digits={1}
        step={10}
        min={0.1}
        onCommit={(v) => patch({ UA: v })}
      />
      <NumRow
        label="Medium inlet"
        unit="°C"
        value={d.mediumInletT}
        toDisplay={toC}
        fromDisplay={fromC}
        digits={1}
        step={1}
        onCommit={(v) => patch({ mediumInletT: v })}
      />
      <NumRow
        label="Medium ṁ·cp"
        unit="W/K"
        value={d.mediumFlowCapacity}
        digits={0}
        step={50}
        min={1}
        onCommit={(v) => patch({ mediumFlowCapacity: v })}
      />
    </>
  );
}

function ColdPlateEditor({ d, patch }: { d: ColdPlateData; patch: Patch }) {
  const totalLoad = useAppStore((s) => s.totalLoad);
  return (
    <>
      <label className="insp-row insp-row--check">
        <span className="insp-label" title="Mirror the Plate Lab load-map total into this part's Q">
          Link to Plate Lab
        </span>
        <input
          type="checkbox"
          checked={d.linkedToPlateLab}
          onChange={(e) => {
            const linked = e.target.checked;
            patch(linked ? { linkedToPlateLab: true, Q: totalLoad() } : { linkedToPlateLab: false });
          }}
        />
      </label>
      <NumRow
        label="Imposed load"
        unit="W"
        value={d.Q}
        digits={0}
        step={25}
        min={1}
        disabled={d.linkedToPlateLab}
        title={d.linkedToPlateLab ? 'Driven by the Plate Lab load map' : undefined}
        onCommit={(v) => patch({ Q: v })}
      />
      {d.linkedToPlateLab && (
        <p className="insp-note">Q follows the Plate Lab load map ({fmtQ(d.Q)}).</p>
      )}
      <label className="insp-row insp-row--check">
        <span
          className="insp-label"
          title="Saturated suction (x = 1) via pool + accumulator — TXV superheat bypassed"
        >
          Flooded evaporator
        </span>
        <input
          type="checkbox"
          checked={d.flooded === true}
          // Canonical-absent: unchecking REMOVES the key (undefined is elided by
          // JSON.stringify in serializeDesign; sanitizeNode adopts iff === true).
          // Independent of the Plate Lab floodedPool wetted mode — do not couple.
          onChange={(e) => patch(e.target.checked ? { flooded: true } : { flooded: undefined })}
        />
      </label>
    </>
  );
}

// ---------------------------------------------------------------------------
// Environment (bench-room air) — shown when nothing is selected. SI in the
// store (K, RH fraction); dew point comes from the last solve's result so no
// psychrometrics live in this (potential-OSS) UI layer.
// ---------------------------------------------------------------------------

function EnvironmentCard() {
  const ambient = useAppStore((s) => s.ambient);
  const setAmbient = useAppStore((s) => s.setAmbient);
  const dewPoint = useAppStore((s) => s.cycleResult?.ambient?.dewPoint);
  const stale = useAppStore((s) => s.cycleStale);
  return (
    <div className="insp-fields">
      <p className="insp-sub">Environment</p>
      <NumRow
        label="Ambient T"
        unit="°C"
        title="Bench-room air temperature — drives the dew-point / condensation advisory"
        value={ambient.T}
        toDisplay={toC}
        fromDisplay={fromC}
        digits={1}
        step={0.5}
        min={-40}
        max={60}
        onCommit={(v) => setAmbient({ T: v })}
      />
      <NumRow
        label="Rel. humidity"
        unit="%"
        value={ambient.relHumidity}
        toDisplay={(f) => f * 100}
        fromDisplay={(p) => p / 100}
        digits={0}
        step={5}
        min={0}
        max={100}
        onCommit={(v) => setAmbient({ relHumidity: v })}
      />
      <p className="insp-note">
        {dewPoint !== undefined
          ? `Dew point: ${fmtT(dewPoint)}${stale ? ' (stale — re-run)' : ''} — cold surfaces below this will sweat.`
          : 'Run the cycle to compute the dew point and condensation warnings.'}
      </p>
    </div>
  );
}

// ---------------------------------------------------------------------------

function Editor({ node }: { node: PartNode }) {
  const updateNodeData = useAppStore((s) => s.updateNodeData);
  const patch: Patch = (p) => updateNodeData(node.id, p);
  const d = node.data;
  switch (d.kind) {
    case 'compressor':
      return <CompressorEditor d={d} patch={patch} />;
    case 'condenser':
      return <CondenserEditor d={d} patch={patch} />;
    case 'evaporator':
      return <EvaporatorEditor d={d} patch={patch} />;
    case 'coldplate':
      return <ColdPlateEditor d={d} patch={patch} />;
    case 'txv':
      return (
        <NumRow
          label="Superheat"
          unit="K"
          value={d.superheat}
          digits={1}
          step={0.5}
          min={0}
          onCommit={(v) => patch({ superheat: v })}
        />
      );
    case 'captube':
      return (
        <>
          <NumRow
            label="Inner ⌀"
            unit="mm"
            value={d.diameter}
            toDisplay={toMm}
            fromDisplay={fromMm}
            digits={2}
            step={0.05}
            min={0.1}
            onCommit={(v) => patch({ diameter: v })}
          />
          <NumRow
            label="Length"
            unit="m"
            value={d.length}
            digits={2}
            step={0.1}
            min={0.05}
            onCommit={(v) => patch({ length: v })}
          />
        </>
      );
    case 'cascadehx':
      return (
        <NumRow
          label="UA"
          unit="W/K"
          value={d.UA}
          digits={1}
          step={10}
          min={0.1}
          onCommit={(v) => patch({ UA: v })}
        />
      );
  }
}

export default function Inspector() {
  const selectedNodeId = useAppStore((s) => s.selectedNodeId);
  const node = useAppStore((s) =>
    s.selectedNodeId === null ? undefined : s.nodes.find((n) => n.id === s.selectedNodeId),
  );
  const deleteNode = useAppStore((s) => s.deleteNode);

  if (selectedNodeId === null || node === undefined) {
    return (
      <aside className="builder-inspector">
        <h3 className="insp-title">Inspector</h3>
        <EnvironmentCard />
        <p className="insp-empty">
          Select a part on the canvas to edit its parameters.
          <br />
          <br />
          Drag from a part's right port to another part's left port to plumb the refrigerant
          line; close the loop back into the compressor suction.
        </p>
      </aside>
    );
  }

  return (
    <aside className="builder-inspector">
      <h3 className="insp-title">
        <span className={`insp-kind insp-kind--${node.data.kind}`}>
          <PartIcon kind={node.data.kind} size={16} />
        </span>
        {partName(node)}
      </h3>
      <p className="insp-sub">{PART_LABELS[node.data.kind]}</p>
      <div className="insp-fields">
        <Editor node={node} />
      </div>
      <button type="button" className="btn insp-delete" onClick={() => deleteNode(node.id)}>
        Delete part
      </button>
    </aside>
  );
}
