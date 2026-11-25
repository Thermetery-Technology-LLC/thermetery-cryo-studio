/**
 * E17 W1 — the web freeze guard's store shape and its refusal selectors.
 *
 * The web app is frozen (2026-11-24). A design the desktop app wrote can carry content the web
 * neither writes back nor solves. `analyzeDesignForFreeze` (freezeGuard.ts) computes two lists when
 * a file is loaded; this module holds their shape and the pure selectors that turn them into a
 * refusal reason (or null), following the `selectFaceLoadBlock` precedent: the button is disabled
 * with the reason as its title, the reason is shown with role="alert", and the store action
 * refuses on its own so a caller that bypasses the button is refused too.
 *
 * Kept free of store-slice imports so every slice can import it without an import cycle.
 */

/** One section's lists. Paths read like `plate.generator` or `nodes[c1].data.lengthHX`. */
export interface FreezeGuardSide {
  /** Content the file has that a web save would not write back. */
  dropped: readonly string[];
  /** Content the web keeps in the file but does not use in a solve (plate side only). */
  notSolved: readonly string[];
}

/**
 * The graph side holds nodes, edges, ambient, workshop and top-level keys; the plate side holds
 * everything under `plate`. Loading a file replaces both; `setGraph` (a demo) clears the graph
 * side; a plate preset clears the plate side.
 */
export interface FreezeGuard {
  graph: FreezeGuardSide;
  plate: FreezeGuardSide;
}

export const EMPTY_FREEZE_SIDE: FreezeGuardSide = Object.freeze({
  dropped: Object.freeze([]) as readonly string[],
  notSolved: Object.freeze([]) as readonly string[],
});

export function emptyFreezeGuard(): FreezeGuard {
  return { graph: EMPTY_FREEZE_SIDE, plate: EMPTY_FREEZE_SIDE };
}

/** `notSolved` entries that change a steady result and therefore refuse a plate run. */
export const PLATE_RUN_BLOCKING_NOT_SOLVED: readonly string[] = [
  'plate.sourceBodies',
  'plate.interfaces',
];

// A store harness that builds one slice alone may hold no guard at all; that reads as no content.
function side(guard: FreezeGuard | undefined, key: keyof FreezeGuard): FreezeGuardSide {
  return guard?.[key] ?? EMPTY_FREEZE_SIDE;
}

/** The guard with one section's lists cleared (a demo clears the graph side, a preset the plate). */
export function clearFreezeSide(
  guard: FreezeGuard | undefined,
  key: keyof FreezeGuard,
): FreezeGuard {
  return {
    graph: key === 'graph' ? EMPTY_FREEZE_SIDE : side(guard, 'graph'),
    plate: key === 'plate' ? EMPTY_FREEZE_SIDE : side(guard, 'plate'),
  };
}

/** Up to three paths, then how many more there are. */
export function describeFreezePaths(paths: readonly string[]): string {
  const shown = paths.slice(0, 3).join(', ');
  const more = paths.length - 3;
  return more > 0 ? `${shown} and ${more} more` : shown;
}

/** Save refusal: either side's "dropped" list is not empty. */
export function selectSaveFreezeBlock(guard: FreezeGuard | undefined): string | null {
  const dropped = [...side(guard, 'graph').dropped, ...side(guard, 'plate').dropped];
  if (dropped.length === 0) return null;
  const pronoun = dropped.length === 1 ? 'it' : 'them';
  return (
    `Save is refused: this design carries content the web app does not model ` +
    `(${describeFreezePaths(dropped)}). A save here would remove ${pronoun} from the file. ` +
    'Open the design in the desktop app to edit and save it.'
  );
}

/** Cycle Run refusal: the graph side's "dropped" list is not empty. */
export function selectCycleRunFreezeBlock(guard: FreezeGuard | undefined): string | null {
  const dropped = side(guard, 'graph').dropped;
  if (dropped.length === 0) return null;
  return (
    `Run is refused: this design carries cycle content the web app does not model ` +
    `(${describeFreezePaths(dropped)}), so the web would solve a different system than the ` +
    'file describes. Open the design in the desktop app to run it.'
  );
}

/**
 * Plate Run refusal: the plate side's "dropped" list is not empty, or the design carries source
 * bodies or interfaces (the web solves only `load.sources`).
 */
export function selectPlateRunFreezeBlock(guard: FreezeGuard | undefined): string | null {
  const plate = side(guard, 'plate');
  const bodies = plate.notSolved.filter((path) => PLATE_RUN_BLOCKING_NOT_SOLVED.includes(path));
  if (plate.dropped.length === 0 && bodies.length === 0) return null;
  const reasons: string[] = [];
  if (plate.dropped.length > 0) {
    reasons.push(
      `this design carries plate content the web app does not model ` +
        `(${describeFreezePaths(plate.dropped)}), so the web would solve a different plate ` +
        'than the file describes',
    );
  }
  if (bodies.length > 0) {
    reasons.push(
      `this design carries ${bodies.join(' and ')}, which the web does not solve (it solves ` +
        'only load.sources), so it would run with part of its heat or none',
    );
  }
  return (
    `Plate run is refused: ${reasons.join('; ')}. ` +
    'Open the design in the desktop app to run it.'
  );
}

/**
 * The one informational line near the plate Run button: content kept in the file but not used in a
 * solve that does not refuse a run (loop, transient, powerProfile — a steady desktop run ignores
 * them too). Null when the file carries none of it.
 */
export function selectPlateIgnoredNote(guard: FreezeGuard | undefined): string | null {
  const ignored = side(guard, 'plate').notSolved.filter(
    (path) => !PLATE_RUN_BLOCKING_NOT_SOLVED.includes(path),
  );
  if (ignored.length === 0) return null;
  return (
    `This design carries ${describeFreezePaths(ignored)}; this app does not use ` +
    `${ignored.length === 1 ? 'it' : 'them'} (it runs one plate, steady state).`
  );
}
