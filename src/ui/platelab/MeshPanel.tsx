/**
 * STL import panel: file picker + source-unit dropdown (scaled to meters BEFORE
 * hitting the store), sample-plate generator, and mesh info readout.
 */
import { useRef, useState } from 'react';
import { generateSamplePlate, parseSTL, scaleMesh } from '../../engine/plate';
import { useAppStore } from '../../store/appStore';
import { useUiPrefs } from '../../store/uiPrefsStore';
import { fmt, fmtMm } from '../units';

type MeshUnit = 'mm' | 'inch' | 'm';

const UNIT_FACTOR: Record<MeshUnit, number> = { mm: 0.001, inch: 0.0254, m: 1 };

export default function MeshPanel() {
  const meshName = useAppStore((s) => s.plate.meshName);
  const meshTriangles = useAppStore((s) => s.plate.meshTriangles);
  const meshBounds = useAppStore((s) => s.plate.meshBounds);
  const expectedMeshName = useAppStore((s) => s.plate.expectedMeshName);
  const setPlateMesh = useAppStore((s) => s.setPlateMesh);
  const persistCamera = useUiPrefs((s) => s.persistCamera);
  const setPersistCamera = useUiPrefs((s) => s.setPersistCamera);

  const [unit, setUnit] = useState<MeshUnit>('mm');
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);
  const fileRef = useRef<HTMLInputElement>(null);

  const loadFile = async (file: File) => {
    setBusy(true);
    setError(null);
    try {
      const buffer = await file.arrayBuffer();
      let mesh = parseSTL(buffer);
      if (mesh.positions.length === 0) {
        throw new Error('the file contains no triangles');
      }
      const factor = UNIT_FACTOR[unit];
      if (factor !== 1) mesh = scaleMesh(mesh, factor);
      setPlateMesh(mesh, file.name);
    } catch (err) {
      const msg = err instanceof Error ? err.message : String(err);
      setError(`Couldn't read "${file.name}" as STL — ${msg}`);
    } finally {
      setBusy(false);
    }
  };

  const useSample = () => {
    setError(null);
    try {
      const mesh = generateSamplePlate();
      setPlateMesh(mesh, 'Sample cold plate (procedural)');
    } catch (err) {
      const msg = err instanceof Error ? err.message : String(err);
      setError(`Sample plate unavailable — ${msg}`);
    }
  };

  const dims = meshBounds
    ? ([0, 1, 2] as const).map((a) => meshBounds[1][a] - meshBounds[0][a])
    : null;

  return (
    <section className="pl-panel">
      <h3>Geometry</h3>
      <div className="pl-field">
        <label htmlFor="pl-stl-unit">STL units</label>
        <select
          id="pl-stl-unit"
          value={unit}
          onChange={(e) => setUnit(e.currentTarget.value as MeshUnit)}
        >
          <option value="mm">mm (typical CAD export)</option>
          <option value="inch">inch</option>
          <option value="m">m</option>
        </select>
      </div>
      <div className="pl-btn-row">
        <button
          type="button"
          className="pl-btn"
          disabled={busy}
          onClick={() => fileRef.current?.click()}
        >
          {busy ? 'Reading…' : 'Import STL…'}
        </button>
        <button type="button" className="pl-btn ghost" disabled={busy} onClick={useSample}>
          Use sample plate
        </button>
      </div>
      <input
        ref={fileRef}
        type="file"
        accept=".stl"
        style={{ display: 'none' }}
        onChange={(e) => {
          const input = e.currentTarget;
          const file = input.files?.[0];
          if (file) {
            void loadFile(file).finally(() => {
              input.value = '';
            });
          }
        }}
      />
      {error ? <p className="error-text">{error}</p> : null}
      {meshName && dims ? (
        <dl className="res-grid pl-mesh-info">
          <dt>File</dt>
          <dd title={meshName}>{meshName}</dd>
          <dt>Triangles</dt>
          <dd>{fmt(meshTriangles, 0)}</dd>
          <dt>Bounding box</dt>
          <dd>
            {fmtMm(dims[0])} × {fmtMm(dims[1])} × {fmtMm(dims[2])}
          </dd>
        </dl>
      ) : (
        <p className="hint">No mesh loaded. Import an STL (base at z-min carries the heat load).</p>
      )}
      {expectedMeshName ? (
        <p className="hint">
          Design was saved with mesh: “{expectedMeshName}” — re-import it to match the saved setup.
        </p>
      ) : null}
      <label
        className="pl-check"
        title="Keep the 3D camera angle when switching tabs, in both the plate lab and the workshop, instead of re-framing to the default view."
      >
        <input
          type="checkbox"
          checked={persistCamera}
          onChange={(e) => setPersistCamera(e.currentTarget.checked)}
        />
        <span>Remember camera view</span>
      </label>
    </section>
  );
}
