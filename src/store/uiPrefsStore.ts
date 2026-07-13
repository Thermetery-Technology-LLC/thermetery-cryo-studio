/**
 * View-local UI preferences that must survive a view remount.
 *
 * Every view fully unmounts on a tab switch (ViewHost renders
 * `{view === 'x' && <XView/>}`), so any state held in a view component's
 * `useState` is destroyed and re-initialised on return — which is why the
 * workshop HUD re-expanded and the plate-lab overlay reset every time you came
 * back. These are chrome preferences, not design data, so they live here (a
 * plain in-memory store that outlives the components) rather than in the
 * serialized design or the contract appStore.
 *
 * The plate-lab view toggles carry a wrinkle: they *should* still snap back to
 * fresh-sim defaults when a genuinely NEW plate result or mesh arrives (a new
 * sim shows the full plate on the temperature overlay). The component can't
 * tell "new result" from "same result, just remounted" — on mount its effects
 * always run — but this store can, because it outlives the mount and can
 * compare object identity. `notePlateResult` / `notePlateMesh` reset the
 * relevant toggles only when the identity actually changed.
 */
import { create } from 'zustand';

export type PlateOverlayMode = 'temperature' | 'channels' | 'quality' | 'h';

/** An orbit camera pose: eye position + look-at target, world meters. */
export interface CameraPose {
  position: [number, number, number];
  target: [number, number, number];
}

/** Geometry transition identity for Plate Lab view defaults. Visibility-only
 * hidden-body changes are deliberately excluded. */
export interface PlateMeshViewIdentity {
  geometry: unknown;
  loadFace: string | null;
  centered: boolean | null;
}

export interface UiPrefsStore {
  // --- workshop HUD (pure preference; no lifecycle reset) ---
  hudCollapsed: boolean;
  setHudCollapsed: (v: boolean) => void;

  // --- camera-pose persistence (opt-in; user toggle in the Geometry panel) ---
  /** When on, the plate-lab and workshop 3D cameras keep their angle across a
   *  tab switch instead of re-framing to the default view. Default off. */
  persistCamera: boolean;
  setPersistCamera: (v: boolean) => void;
  /** Last camera pose per viewport, saved on unmount when persistCamera is on. */
  plateCamera: CameraPose | null;
  workshopCamera: CameraPose | null;
  setPlateCamera: (p: CameraPose) => void;
  setWorkshopCamera: (p: CameraPose) => void;

  // --- plate-lab viewport view state ---
  plateShowCad: boolean;
  plateOverlayMode: PlateOverlayMode;
  /** Z-slice cutoff as a percentage of the plate thickness, 1–100. */
  plateSlicePct: number;
  setPlateShowCad: (v: boolean) => void;
  setPlateOverlayMode: (v: PlateOverlayMode) => void;
  setPlateSlicePct: (v: number) => void;

  /** Identity of the mesh/result the plate toggles were last (re)initialised
   *  for — used to distinguish a genuinely new sim from a bare remount. */
  plateMeshRef: PlateMeshViewIdentity | null;
  plateResultRef: unknown;
  /** New mesh ⇒ reveal the CAD surface so the imported geometry is visible. */
  notePlateMesh: (identity: PlateMeshViewIdentity) => void;
  /** New result ⇒ full view, temperature overlay, CAD hidden to peek at the
   *  field. No-op when the result is the same object (a remount). */
  notePlateResult: (result: unknown) => void;
}

export const useUiPrefs = create<UiPrefsStore>((set, get) => ({
  hudCollapsed: false,
  setHudCollapsed: (v) => set({ hudCollapsed: v }),

  persistCamera: false,
  setPersistCamera: (v) => set({ persistCamera: v }),
  plateCamera: null,
  workshopCamera: null,
  setPlateCamera: (p) => set({ plateCamera: p }),
  setWorkshopCamera: (p) => set({ workshopCamera: p }),

  plateShowCad: true,
  plateOverlayMode: 'temperature',
  plateSlicePct: 100,
  setPlateShowCad: (v) => set({ plateShowCad: v }),
  setPlateOverlayMode: (v) => set({ plateOverlayMode: v }),
  setPlateSlicePct: (v) => set({ plateSlicePct: v }),

  plateMeshRef: null,
  plateResultRef: null,
  notePlateMesh: (identity) => {
    const previous = get().plateMeshRef;
    if (
      previous !== null &&
      previous.geometry === identity.geometry &&
      previous.loadFace === identity.loadFace &&
      previous.centered === identity.centered
    ) {
      return;
    }
    set({ plateMeshRef: identity, plateShowCad: true });
  },
  notePlateResult: (result) => {
    if (get().plateResultRef === result) return;
    set({
      plateResultRef: result,
      plateShowCad: false,
      plateOverlayMode: 'temperature',
      plateSlicePct: 100,
    });
  },
}));
