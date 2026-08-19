/**
 * STL import panel: file picker + source-unit dropdown (scaled to meters BEFORE
 * hitting the store), sample-plate generator, mesh info readout, and the E4/P1
 * import-transform controls (load face / center / per-body visibility) that drive
 * the store's derivation pipeline.
 */
import { useMemo, useRef, useState } from 'react';
import { generateSamplePlate, parseSTL, scaleMesh } from '../../engine/plate';
import { useAppStore, type LoadFace } from '../../store/appStore';
import { useUiPrefs } from '../../store/uiPrefsStore';
import { plateDesignPresets } from '../../domain/plate/designPresets';
import { fmt, fmtMm } from '../units';
import {
  LOAD_FACE_OPTIONS,
  MESH_UNIT_OPTIONS,
  meshImportControlsDisabled,
  meshUnitFactor,
  presentPlateBodyRows,
  reduceMeshImportIntent,
  savedMeshImportHint,
  type MeshImportIntent,
  type MeshUnit,
} from './platePanelModel';

function dispatchMeshImportIntent(intent: MeshImportIntent): void {
  const state = useAppStore.getState();
  const patch = reduceMeshImportIntent(state.plate.meshImport, intent);
  if (patch) state.setMeshImport(patch);
}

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
  const loadPlateDesignPreset = useAppStore((s) => s.loadPlateDesignPreset);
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
      const factor = meshUnitFactor(unit);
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
  const controlsDisabled = meshImportControlsDisabled(meshImport, rawImport !== null);
  const bodyRows = useMemo(
    () => presentPlateBodyRows(bodies, meshImport.hiddenBodies),
    [bodies, meshImport.hiddenBodies],
  );

  const toggleBody = (i: number, visible: boolean) => {
    dispatchMeshImportIntent({ kind: 'bodyVisible', index: i, visible });
  };

  const savedHint = savedMeshImportHint(meshImport, rawImport !== null);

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
          {MESH_UNIT_OPTIONS.map((option) => (
            <option key={option.value} value={option.value}>
              {option.label}
            </option>
          ))}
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
      <div className="pl-field">
        <label htmlFor="pl-design-preset">Load design preset</label>
        <select
          id="pl-design-preset"
          value=""
          disabled={busy}
          onChange={(e) => {
            const id = e.currentTarget.value;
            if (id) loadPlateDesignPreset(id);
            e.currentTarget.value = '';
          }}
        >
          <option value="">Choose a design…</option>
          {plateDesignPresets.map((preset) => (
            <option key={preset.id} value={preset.id} title={preset.description}>
              {preset.name}
            </option>
          ))}
        </select>
        {/* Twin of geometry_panel.cpp's hint, byte-for-byte. It has to name all THREE preset
            families now (E12beta review A4): the E7delta pots, the E7beta waterblocks, and the
            flooded pools, which seed a manual pool source, the level keys and — for the jet
            variant — a whole jet array. */}
        <p className="hint">
          Design presets rebuild the mesh and seed their cooling mode: a pot&apos;s bath keys and
          interior cavity seal, a waterblock&apos;s channel keys and ports, or a flooded
          pool&apos;s source, liquid level and jet array. Each load is authoritative — the
          previously loaded design&apos;s IHS lid, transient profiles and jet array are cleared,
          not carried.
        </p>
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
          onChange={(e) =>
            dispatchMeshImportIntent({
              kind: 'loadFace',
              value: e.currentTarget.value as LoadFace,
            })
          }
        >
          {LOAD_FACE_OPTIONS.map(([value, label]) => (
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
          onChange={(e) =>
            dispatchMeshImportIntent({ kind: 'center', value: e.currentTarget.checked })
          }
        />
        <span>Center on origin</span>
      </label>
      {bodyRows.length > 1 ? (
        <div className="pl-body-list">
          {bodyRows.map((body) => (
              <div className="pl-body-row" key={body.index}>
                <label className="pl-check">
                  <input
                    type="checkbox"
                    checked={body.visible}
                    disabled={controlsDisabled}
                    onChange={(e) => toggleBody(body.index, e.currentTarget.checked)}
                  />
                  <span>{body.label}</span>
                </label>
                <span className="pl-body-meta">{body.detail}</span>
              </div>
            ))}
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
