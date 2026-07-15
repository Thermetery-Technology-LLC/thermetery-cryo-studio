/**
 * E7α — bath fill: poured amount → liquid level on the CAVITY-RESTRICTED free-volume profile
 * (D-E7-3 / D-E7-18).
 *
 * The bath holds liquid INSIDE the sealed interior cavity, so — unlike flooded/level.ts, whose
 * bbox-minus-solid profile counts the room AROUND an immersed plate — the bath profile counts
 * ONLY the enclosed VOID_INTERNAL cells per layer. The user pours a known amount (volume or
 * mass); the level L solves `freeVolumeBelow(cavityProfile, L) = V_pour` by the SAME monotone
 * bisection the flooded level inverse uses (reused verbatim from flooded/level.ts). This is
 * simpler than the E4 charge inverse (no external inventory, no vapor-inventory constraint — the
 * pot is OPEN, vapor escapes), so no cycle result is consumed. Boiling void-swell of the below-
 * level column is NOT modeled (quasi-static liquid displacement — out of scope, D-E7-3).
 *
 * PURE module: no solver calls, no property lookups (ρ_liq arrives as a plain number). Strict SI
 * (m, m³, kg, kg/m³). Determinism: fixed bisection count, no Date.now / Math.random.
 */
import { VOID_INTERNAL } from '../voxelize';
import { freeVolumeBelow, LEVEL_BISECT_TOL, type FreeVolumeProfile } from '../flooded/level';

/** Structural subset of VoxelGrid the cavity profile build needs (tests hand-build it). */
export interface CavityGrid {
  nx: number;
  ny: number;
  /** Voxel edge length, m. */
  dx: number;
}

/**
 * Build the interior-cavity free-volume profile over the solid z-extent [kminSolid, kmaxSolid]:
 * per layer k, V_k = (count of VOID_INTERNAL cells in that layer)·dx³ (NOT bbox-minus-solid).
 * `cls` is the sealed classification from classifyVoidsSealed (the pot rim seal made the interior
 * an enclosed cavity, D-E7-18). Returns the same FreeVolumeProfile shape flooded/level.ts uses so
 * freeVolumeBelow interpolates it identically.
 */
export function buildCavityFreeVolumeProfile(
  grid: CavityGrid,
  cls: Uint8Array,
  kminSolid: number,
  kmaxSolid: number,
): FreeVolumeProfile {
  const nxny = grid.nx * grid.ny;
  const cellVolume = grid.dx * grid.dx * grid.dx;
  const nLayers = kmaxSolid - kminSolid + 1;
  const layerFreeVolume = new Float64Array(nLayers);
  let total = 0;
  for (let k = kminSolid; k <= kmaxSolid; k++) {
    let internalCount = 0;
    for (let c = k * nxny; c < (k + 1) * nxny; c++) {
      if (cls[c] === VOID_INTERNAL) internalCount++;
    }
    const v = internalCount * cellVolume;
    layerFreeVolume[k - kminSolid] = v;
    total += v;
  }
  return { kminSolid, kmaxSolid, dx: grid.dx, layerFreeVolume, totalFreeVolume: total };
}

/** Which pinned edge the fill hit. */
export type FillEdge = 'empty' | 'overfilled' | null;

export interface PouredResolution {
  /** Poured volume, m³ (≥ 0; 0 on the empty case). */
  volumeM3: number;
  /** Poured mass, kg = volumeM3·ρ_liq (used by the boil-off outputs, D-E7-3). */
  massKg: number;
  /** True ⇒ BOTH volume and mass were given (volume won; caller emits BATH_POURED_AMBIGUOUS). */
  ambiguous: boolean;
}

/**
 * Resolve the discriminated `poured` choice to a volume AND a mass at the bath liquid density
 * (D-E7-3 / D-E7-3a). volumeM3 wins when both are present (with `ambiguous` set); a mass input
 * converts by V = m/ρ_liq. Neither / non-positive ⇒ volume 0 (the caller pins level 0 with
 * BATH_EMPTY). ρ_liq ≤ 0 is treated as unusable ⇒ mass cannot convert to a volume (volume 0).
 */
export function resolvePouredVolume(
  poured: { volumeM3?: number; massKg?: number },
  rhoLiq: number,
): PouredResolution {
  const hasVol = typeof poured.volumeM3 === 'number' && poured.volumeM3 > 0;
  const hasMass = typeof poured.massKg === 'number' && poured.massKg > 0;
  const ambiguous = hasVol && hasMass;
  if (hasVol) {
    const volumeM3 = poured.volumeM3 as number;
    return { volumeM3, massKg: rhoLiq > 0 ? volumeM3 * rhoLiq : 0, ambiguous };
  }
  if (hasMass && rhoLiq > 0) {
    const massKg = poured.massKg as number;
    return { volumeM3: massKg / rhoLiq, massKg, ambiguous };
  }
  return { volumeM3: 0, massKg: 0, ambiguous };
}

export interface BathLevelResult {
  /** Solved level as a fraction of the solid z-extent, 0..1. */
  levelFraction: number;
  edge: FillEdge;
}

/**
 * Solve the fill level: the smallest L with `freeVolumeBelow(profile, L) = V_pour`, by monotone
 * bisection on [0, 1] (freeVolumeBelow is monotone increasing in L). Pinned edges checked first:
 *  - V_pour ≤ 0            ⇒ level 0 ('empty'  — nothing to solve; caller emits BATH_EMPTY).
 *  - V_pour ≥ totalFree    ⇒ level 1 ('overfilled' — pin full; caller emits BATH_OVERFILLED).
 * A cavity with zero total free volume (should not reach here — BATH_NO_INTERIOR_VOID guards it)
 * pins level 0 as 'empty'.
 */
export function solveBathLevel(profile: FreeVolumeProfile, vPour: number): BathLevelResult {
  const vTotal = profile.totalFreeVolume;
  if (!(vPour > 0) || !(vTotal > 0)) return { levelFraction: 0, edge: 'empty' };
  if (vPour >= vTotal) return { levelFraction: 1, edge: 'overfilled' };

  let lo = 0;
  let hi = 1;
  while (hi - lo > LEVEL_BISECT_TOL) {
    const mid = 0.5 * (lo + hi);
    // freeVolumeBelow(mid) − V_pour is monotone increasing in the level.
    if (freeVolumeBelow(profile, mid) - vPour >= 0) hi = mid;
    else lo = mid;
  }
  return { levelFraction: 0.5 * (lo + hi), edge: null };
}
