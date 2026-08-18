/**
 * Internal pool-burnout diagnostics used by solve-for-power.
 *
 * Diagnostics travel beside the public result rather than through a hidden property, keeping
 * PlateSimResult a plain serializable value while preserving its canonical JSON bytes.
 */
import type { PlateSimInput, PlateSimResult } from '../types';
import { BATH_FILM_BOILING_SUPERHEAT_K } from './bath/outputs';
import { bathFilmBoilingSuperheatK } from './bath/fluids';

export interface FloodedChfDiagnostics {
  /** qCHF finite and positive with at least one submerged face. */
  evaluable: boolean;
  /** Peak submerged-face flux / Zuber CHF (0 when not evaluable). */
  ratio: number;
}

export interface ForwardPlateDiagnostics {
  floodedChf?: FloodedChfDiagnostics;
}

/** The pool-boiling burnout kind for this input, or undefined for a non-pool mode. */
export function poolBurnoutKind(input: PlateSimInput): 'chf' | 'filmBoiling' | undefined {
  if (input.wettedMode === 'floodedPool') return 'chf';
  if (input.wettedMode === 'bath' && input.bath?.family === 'nucleatePool') return 'filmBoiling';
  return undefined;
}

/**
 * Read the burnout state of a forward solve without adding private fields to its result.
 * The 'chf' branch also surfaces the stashed chfRatio it decided `over` from (NaN unless the
 * bound is evaluable) — the ONE value the CHF-margin resolution exit consumes, so the verdict
 * and the exit rescale together under a future effective-CHF multiplier (the jet-arc
 * composition invariant; see SOLVEFOR_CHF_RESOLUTION_REL in solveFor.ts).
 */
export function measureBurnout(
  result: PlateSimResult,
  input: PlateSimInput,
  kind: 'chf' | 'filmBoiling',
  diagnostics?: ForwardPlateDiagnostics,
): { over: boolean; evaluable: boolean; chfRatio: number } {
  if (kind === 'chf') {
    const chf = diagnostics?.floodedChf;
    if (chf === undefined || !chf.evaluable || !Number.isFinite(chf.ratio)) {
      return { over: false, evaluable: false, chfRatio: NaN };
    }
    return { over: chf.ratio >= 1, evaluable: true, chfRatio: chf.ratio };
  }

  const superheat = result.bath?.peakWallSuperheat;
  if (superheat === undefined || !Number.isFinite(superheat)) {
    return { over: false, evaluable: false, chfRatio: NaN };
  }
  const ceilingK = bathFilmBoilingSuperheatK(input.bath?.fluid, BATH_FILM_BOILING_SUPERHEAT_K);
  return { over: superheat > ceilingK, evaluable: true, chfRatio: NaN };
}

