import { beforeEach, describe, expect, it } from 'vitest';
import { useUiPrefs } from './uiPrefsStore';

/** Reset the singleton store between tests. */
beforeEach(() => {
  useUiPrefs.setState({
    hudCollapsed: false,
    plateShowCad: true,
    plateOverlayMode: 'temperature',
    plateSlicePct: 100,
    plateMeshRef: null,
    plateResultRef: null,
    persistCamera: false,
    plateCamera: null,
    workshopCamera: null,
  });
});

describe('uiPrefsStore', () => {
  it('holds the workshop HUD collapse flag', () => {
    const s = useUiPrefs.getState();
    expect(s.hudCollapsed).toBe(false);
    s.setHudCollapsed(true);
    expect(useUiPrefs.getState().hudCollapsed).toBe(true);
  });

  it('notePlateMesh reveals CAD only for a new mesh identity (remount is a no-op)', () => {
    const meshA = { positions: new Float32Array() };
    const identityA = { geometry: meshA, loadFace: null, centered: null };
    useUiPrefs.getState().setPlateShowCad(false); // user hid CAD
    // A bare remount re-runs the effect with the SAME mesh → must not override.
    useUiPrefs.setState({ plateMeshRef: identityA }); // pretend we've seen meshA
    useUiPrefs.getState().notePlateMesh({ ...identityA });
    expect(useUiPrefs.getState().plateShowCad).toBe(false); // unchanged (same mesh)

    // A genuinely new mesh reveals the CAD surface.
    const meshB = { positions: new Float32Array() };
    const identityB = { geometry: meshB, loadFace: null, centered: null };
    useUiPrefs.getState().notePlateMesh(identityB);
    expect(useUiPrefs.getState().plateShowCad).toBe(true);
    expect(useUiPrefs.getState().plateMeshRef).toBe(identityB);
  });

  it('treats load-face/centering changes as new geometry but ignores visibility-only derivation', () => {
    const rawImport = { positions: new Float32Array([1, 2, 3]) };
    const initial = { geometry: rawImport, loadFace: '-z', centered: false };
    useUiPrefs.getState().notePlateMesh(initial);
    useUiPrefs.getState().setPlateShowCad(false);

    // A re-derived bodies array is intentionally not part of the identity.
    useUiPrefs.getState().notePlateMesh({ ...initial });
    expect(useUiPrefs.getState().plateShowCad).toBe(false);

    useUiPrefs.getState().notePlateMesh({ ...initial, loadFace: '+x' });
    expect(useUiPrefs.getState().plateShowCad).toBe(true);
    useUiPrefs.getState().setPlateShowCad(false);
    useUiPrefs.getState().notePlateMesh({ ...initial, loadFace: '+x', centered: true });
    expect(useUiPrefs.getState().plateShowCad).toBe(true);
  });

  it('notePlateResult resets view to fresh-sim defaults for a new result only', () => {
    const resultA = { ok: true };
    // User customises the view.
    useUiPrefs.getState().setPlateShowCad(true);
    useUiPrefs.getState().setPlateOverlayMode('quality');
    useUiPrefs.getState().setPlateSlicePct(42);

    // First sight of resultA → reset to defaults.
    useUiPrefs.getState().notePlateResult(resultA);
    expect(useUiPrefs.getState().plateShowCad).toBe(false);
    expect(useUiPrefs.getState().plateOverlayMode).toBe('temperature');
    expect(useUiPrefs.getState().plateSlicePct).toBe(100);

    // User re-customises, then a REMOUNT re-notes the SAME result → no reset,
    // the user's view survives (this is the whole point).
    useUiPrefs.getState().setPlateOverlayMode('channels');
    useUiPrefs.getState().setPlateSlicePct(30);
    useUiPrefs.getState().notePlateResult(resultA);
    expect(useUiPrefs.getState().plateOverlayMode).toBe('channels');
    expect(useUiPrefs.getState().plateSlicePct).toBe(30);

    // A NEW result resets again.
    const resultB = { ok: true };
    useUiPrefs.getState().notePlateResult(resultB);
    expect(useUiPrefs.getState().plateOverlayMode).toBe('temperature');
    expect(useUiPrefs.getState().plateSlicePct).toBe(100);
    expect(useUiPrefs.getState().plateResultRef).toBe(resultB);
  });

  it('camera persistence: toggle defaults off, and per-viewport poses round-trip', () => {
    expect(useUiPrefs.getState().persistCamera).toBe(false);
    useUiPrefs.getState().setPersistCamera(true);
    expect(useUiPrefs.getState().persistCamera).toBe(true);

    const plate = { position: [1, 2, 3] as [number, number, number], target: [0, 0, 0] as [number, number, number] };
    const shop = { position: [4, 5, 6] as [number, number, number], target: [1, 1, 1] as [number, number, number] };
    useUiPrefs.getState().setPlateCamera(plate);
    useUiPrefs.getState().setWorkshopCamera(shop);
    expect(useUiPrefs.getState().plateCamera).toEqual(plate);
    expect(useUiPrefs.getState().workshopCamera).toEqual(shop);
  });

  it('plain setters update their fields', () => {
    const s = useUiPrefs.getState();
    s.setPlateOverlayMode('h');
    s.setPlateSlicePct(55);
    s.setPlateShowCad(false);
    const n = useUiPrefs.getState();
    expect(n.plateOverlayMode).toBe('h');
    expect(n.plateSlicePct).toBe(55);
    expect(n.plateShowCad).toBe(false);
  });
});
