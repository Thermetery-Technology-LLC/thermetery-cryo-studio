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
    useUiPrefs.getState().setPlateShowCad(false); // user hid CAD
    // A bare remount re-runs the effect with the SAME mesh → must not override.
    useUiPrefs.setState({ plateMeshRef: meshA }); // pretend we've seen meshA
    useUiPrefs.getState().notePlateMesh(meshA);
    expect(useUiPrefs.getState().plateShowCad).toBe(false); // unchanged (same mesh)

    // A genuinely new mesh reveals the CAD surface.
    const meshB = { positions: new Float32Array() };
    useUiPrefs.getState().notePlateMesh(meshB);
    expect(useUiPrefs.getState().plateShowCad).toBe(true);
    expect(useUiPrefs.getState().plateMeshRef).toBe(meshB);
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
