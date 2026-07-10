/**
 * STL import panel: file picker + source-unit dropdown (scaled to meters BEFORE
 * hitting the store), sample-plate generator, mesh info readout, and the E4/P1
 * import-transform controls (load face / center / per-body visibility) that drive
 * the store's derivation pipeline.
 */
import { useRef, useState } from 'react';
import { generateSamplePlate, parseSTL, scaleMesh } from '../../engine/plate';
import { meshBounds } from '../../engine/plate/stl';
import { useAppStore, type LoadFace } from '../../store/appStore';
import { useUiPrefs } from '../../store/uiPrefsStore';
import { fmt, fmtMm } from '../units';

type MeshUnit = 'mm' | 'inch' | 'm';

const UNIT_FACTOR: Record<MeshUnit, number> = { mm: 0.001, inch: 0.0254, m: 1 };

/** Load-face options; labels are pinned (part of the design contract). */
const FACE_OPTIONS: [LoadFace, string][] = [
  ['-z', '-z — bottom, as authored'],
  ['+z', '+z — top'],
  ['-x', '-x'],
  ['+x', '+x'],
  ['-y', '-y'],
  ['+y', '+y'],
];

export default function MeshPanel() {
  const meshName = useAppStore((s) => s.plate.meshName);
  const meshTriangles = useAppStore((s) => s.plate.meshTriangles);
  const bounds = useAppStore((s) => s.plate.meshBounds);
  const expectedMeshName = useAppStore((s) => s.plate.expectedMeshName);
  const meshImport = useAppStore((s) => s.plate.meshImport);
  const rawImport = useAppStore((s) => s.plate.rawImport);
  const bodies = useAppStore((s) => s.plate.bodies);
  const setPlateMesh = useAppStore((s) => s.setPlateMesh);
  const importPlateMesh = useAppStore((s) => s.importPlateMesh);
  const setMeshImport = useAppStore((s) => s.setMeshImport);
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
      // Through the import pipeline (rotate/split/center) — NOT setPlateMesh, which
      // is the sample-plate / non-import path that drops the transform settings.
      importPlateMesh(mesh, file.name);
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

  const dims = bounds
    ? ([0, 1, 2] as const).map((a) => bounds[1][a] - bounds[0][a])
    : null;

  // Nothing to transform yet (no import AND untouched settings): the controls stay
  // visible for discoverability but disabled. A design that carried non-default
  // settings (rawImport still null) leaves them enabled so they can be pre-adjusted.
  const importIsDefault =
    meshImport.loadFace === '-z' && !meshImport.center && meshImport.hiddenBodies.length === 0;
  const controlsDisabled = rawImport === null && importIsDefault;
  const hidden = new Set(meshImport.hiddenBodies);

  const toggleBody = (i: number, visible: boolean) => {
    const cur = meshImport.hiddenBodies;
    const next = visible ? cur.filter((h) => h !== i) : cur.includes(i) ? cur : [...cur, i];
    setMeshImport({ hiddenBodies: next });
  };

  const savedHint =
    !importIsDefault && rawImport === null
      ? `Saved import settings (face ${meshImport.loadFace}` +
        `${meshImport.center ? ', centered' : ''}` +
        `${meshImport.hiddenBodies.length > 0 ? `, ${meshImport.hiddenBodies.length} hidden bodies` : ''}` +
        `) will apply when you re-import the STL.`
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
      <div className="pl-field">
        <label htmlFor="pl-load-face">Load face</label>
        <select
          id="pl-load-face"
          value={meshImport.loadFace}
          disabled={controlsDisabled}
          title="Which face of the part carries the heat load — the import is rotated so that face becomes the base (z-min)."
          onChange={(e) => setMeshImport({ loadFace: e.currentTarget.value as LoadFace })}
        >
          {FACE_OPTIONS.map(([value, label]) => (
            <option key={value} value={value}>
              {label}
            </option>
          ))}
        </select>
      </div>
      <label
        className="pl-check"
        title="Translate so the visible bounding box is centered in x/y with its base at z = 0."
      >
        <input
          type="checkbox"
          checked={meshImport.center}
          disabled={controlsDisabled}
          onChange={(e) => setMeshImport({ center: e.currentTarget.checked })}
        />
        <span>Center on origin</span>
      </label>
      {bodies && bodies.length > 1 ? (
        <div className="pl-body-list">
          {bodies.map((body, i) => {
            const b = meshBounds(body);
            return (
              <div className="pl-body-row" key={i}>
                <label className="pl-check">
                  <input
                    type="checkbox"
                    checked={!hidden.has(i)}
                    disabled={controlsDisabled}
                    onChange={(e) => toggleBody(i, e.currentTarget.checked)}
                  />
                  <span>Body {i + 1}</span>
                </label>
                <span className="pl-body-meta">
                  {fmt(body.positions.length / 9, 0)} tris · {fmtMm(b.max[0] - b.min[0])} ×{' '}
                  {fmtMm(b.max[1] - b.min[1])} × {fmtMm(b.max[2] - b.min[2])}
                </span>
              </div>
            );
          })}
        </div>
      ) : null}
      {savedHint ? <p className="hint">{savedHint}</p> : null}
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
