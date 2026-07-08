/**
 * E4/P3 M2 — level-from-charge inverse: pure profile arithmetic + the pinned
 * level equation (PLAN E4/P3, user-approved deviation: bbox-minus-solid vessel
 * approximation).
 *
 * The "vessel" holding the pool is the voxel-grid bounding box minus the solid
 * cells: per z-layer k over the SOLID z-extent [kminSolid, kmaxSolid], the free
 * volume is V_k = (nx·ny − solidCount_k)·dx³. The commanded charge fills that
 * profile from the bottom with a two-phase mixture (density ρ_mix from the Zivi
 * void fraction at a pinned characteristic quality) and tops the rest with
 * saturated vapor (ρ_g). The level equation
 *
 *   f(L) = V_below(L)·ρ_mix − (commandedKg − externalInventoryKg
 *                              − (V_total − V_below(L))·ρ_g) = 0
 *
 * is MONOTONE increasing in L (ρ_mix > ρ_g), so it is solved by bisection on
 * [0, 1] to |ΔL| < 1e-6 (the inner bisection is cheap; the OUTER quasi-static
 * loop in index.ts has its own, looser tolerance).
 *
 * PURE module: no solver calls, no property lookups — everything arrives as
 * plain numbers. Strict SI (m, m³, kg, kg/m³, W, J/kg).
 */

/** Structural subset of VoxelGrid the profile build needs (tests hand-build it). */
export interface FreeVolumeGrid {
  nx: number;
  ny: number;
  /** Voxel edge length, m. */
  dx: number;
  /** 1 = solid, 0 = void. Length ≥ nx·ny·(kmaxSolid+1), x-fastest. */
  solid: Uint8Array;
}

/** Per-layer free volume over the solid z-extent (index 0 ↔ layer kminSolid). */
export interface FreeVolumeProfile {
  /** Lowest solid k-layer index (inclusive) — caller-computed, as in index.ts. */
  kminSolid: number;
  /** Highest solid k-layer index (inclusive). */
  kmaxSolid: number;
  /** Voxel edge length, m. */
  dx: number;
  /** V_k = (nx·ny − solidCount_k)·dx³ per layer, m³; index 0 ↔ layer kminSolid. */
  layerFreeVolume: Float64Array;
  /** Σ layerFreeVolume over the solid z-extent, m³. */
  totalFreeVolume: number;
}

/**
 * Build the bbox-minus-solid free-volume profile over the solid z-extent.
 * kminSolid/kmaxSolid come from the caller (index.ts already scans them).
 */
export function buildFreeVolumeProfile(
  grid: FreeVolumeGrid,
  kminSolid: number,
  kmaxSolid: number,
): FreeVolumeProfile {
  const nxny = grid.nx * grid.ny;
  const cellVolume = grid.dx * grid.dx * grid.dx;
  const nLayers = kmaxSolid - kminSolid + 1;
  const layerFreeVolume = new Float64Array(nLayers);
  let total = 0;
  for (let k = kminSolid; k <= kmaxSolid; k++) {
    let solidCount = 0;
    for (let c = k * nxny; c < (k + 1) * nxny; c++) {
      if (grid.solid[c] === 1) solidCount++;
    }
    const v = (nxny - solidCount) * cellVolume;
    layerFreeVolume[k - kminSolid] = v;
    total += v;
  }
  return { kminSolid, kmaxSolid, dx: grid.dx, layerFreeVolume, totalFreeVolume: total };
}

/**
 * Zivi (1964) void fraction:
 *   α = [1 + ((1−x)/x)·(ρg/ρf)^(2/3)]⁻¹
 *
 * Slip-ratio S = (ρf/ρg)^(1/3) minimizing kinetic-energy flux. Returns 0 at
 * x = 0 (all liquid) and 1 at x = 1 (all vapor).
 *
 * LOCAL copy of the cycle correlation (src/engine/cycle/lineLoss.ts,
 * ziviVoidFraction — same body, same argument order): the plate module must
 * not import from engine/cycle, so the correlation is duplicated here by
 * design and pinned by tests on both sides.
 */
export function ziviVoidFraction(x: number, rhoG: number, rhoF: number): number {
  const q = Math.min(1, Math.max(0, x));
  if (q <= 0) return 0;
  if (q >= 1) return 1;
  const ratio = ((1 - q) / q) * Math.pow(rhoG / rhoF, 2 / 3);
  return 1 / (1 + ratio);
}

/** PINNED characteristic-quality constants (PLAN E4/P3): x_char = clamp(0.5·Q/(ṁ·h_fg), 0, 0.3). */
export const X_CHAR_FACTOR = 0.5;
export const X_CHAR_MAX = 0.3;

/**
 * Characteristic quality of the below-level mixture column,
 * x_char = clamp(X_CHAR_FACTOR·Q_liq/(ṁ·h_fg), 0, X_CHAR_MAX).
 *
 * The 0.5 factor reads x_char as the MID-COLUMN quality of a pool that takes
 * the liquid feed from ~0 at the bottom to the exit quality at the surface.
 * Non-finite ratios degrade deterministically: 0/0 → 0 (no duty ⇒ all
 * liquid), Q > 0 with ṁ·h_fg = 0 → the X_CHAR_MAX clamp.
 */
export function characteristicQuality(qLiq: number, mdotTotal: number, hfg: number): number {
  const x = (X_CHAR_FACTOR * qLiq) / (mdotTotal * hfg);
  if (!(x > 0)) return 0; // covers NaN (0/0) and non-positive
  return Math.min(x, X_CHAR_MAX);
}

/** Mixture density of the swelled column: ρ_mix = (1−α)·ρf + α·ρg. */
export function mixtureDensity(alpha: number, rhoF: number, rhoG: number): number {
  return (1 - alpha) * rhoF + alpha * rhoG;
}

/**
 * Free volume below a level L (fraction of the solid z-extent): full layers
 * below the level plane plus the partial top layer prorated LINEARLY within
 * its own free volume. L is clamped into [0, 1].
 */
export function freeVolumeBelow(profile: FreeVolumeProfile, levelFraction: number): number {
  const n = profile.layerFreeVolume.length;
  const L = Math.min(1, Math.max(0, levelFraction));
  const layers = L * n; // level plane in layer units above the bottom of kminSolid
  const full = Math.floor(layers);
  let v = 0;
  for (let k = 0; k < full && k < n; k++) v += profile.layerFreeVolume[k];
  if (full < n) v += (layers - full) * profile.layerFreeVolume[full];
  return v;
}

/** Bisection exit tolerance on the level fraction (inner loop; pinned). */
export const LEVEL_BISECT_TOL = 1e-6;

/** Which pinned edge case (if any) the level solve hit. */
export type LevelEdge = 'insufficient' | 'overcharged' | null;

export interface LevelSolveResult {
  /** Solved level as a fraction of the solid z-extent, 0..1. */
  levelFraction: number;
  /** Mixture inventory below the level, V_below·ρ_mix, kg. */
  liquidMassKg: number;
  /** Vapor inventory above the level, (V_total − V_below)·ρ_g, kg. */
  vaporMassKg: number;
  /**
   * Edge case hit: 'insufficient' ⇒ the evaporator target charge cannot even
   * cover the vapor fill (level pinned to 0 — the reported vaporMassKg is the
   * GEOMETRIC vapor fill V_total·ρ_g, which exceeds the available charge);
   * 'overcharged' ⇒ even L = 1 cannot hold the target (level pinned to 1).
   * The caller maps these to the pinned SimWarnings and CONTINUES the solve.
   */
  edge: LevelEdge;
}

export interface LevelSolveArgs {
  profile: FreeVolumeProfile;
  /** Below-level mixture density, kg/m³ (must exceed rhoG — table sanity). */
  rhoMix: number;
  /** Saturated-vapor density at the pool pressure, kg/m³. */
  rhoG: number;
  /** Commanded total system charge, kg. */
  commandedKg: number;
  /** Charge held outside the evaporator, kg. */
  externalInventoryKg: number;
}

/**
 * Solve the level equation f(L) = 0 (module header) by bisection on [0, 1].
 *
 * Pinned edge cases (checked BEFORE bisecting):
 *  - insufficient: commandedKg − externalInventoryKg − V_total·ρ_g ≤ 0
 *    ⇔ f(0) ≥ 0 ⇒ level 0.
 *  - overcharged: V_total·ρ_mix < target ⇔ f(1) < 0 ⇒ level 1.
 * Otherwise f brackets zero on [0, 1] and the monotone bisection converges to
 * |ΔL| < LEVEL_BISECT_TOL (interval midpoint reported).
 */
export function solveLevelFromCharge(args: LevelSolveArgs): LevelSolveResult {
  const { profile, rhoMix, rhoG } = args;
  const target = args.commandedKg - args.externalInventoryKg;
  const vTotal = profile.totalFreeVolume;

  const massesAt = (L: number): { liquid: number; vapor: number } => {
    const vBelow = freeVolumeBelow(profile, L);
    return { liquid: vBelow * rhoMix, vapor: (vTotal - vBelow) * rhoG };
  };

  if (target - vTotal * rhoG <= 0) {
    const m = massesAt(0);
    return { levelFraction: 0, liquidMassKg: m.liquid, vaporMassKg: m.vapor, edge: 'insufficient' };
  }
  if (vTotal * rhoMix - target < 0) {
    const m = massesAt(1);
    return { levelFraction: 1, liquidMassKg: m.liquid, vaporMassKg: m.vapor, edge: 'overcharged' };
  }

  let lo = 0;
  let hi = 1;
  while (hi - lo > LEVEL_BISECT_TOL) {
    const mid = 0.5 * (lo + hi);
    const m = massesAt(mid);
    // f(mid) = liquid + vapor − target; monotone increasing in the level.
    if (m.liquid + m.vapor - target >= 0) hi = mid;
    else lo = mid;
  }
  const L = 0.5 * (lo + hi);
  const m = massesAt(L);
  return { levelFraction: L, liquidMassKg: m.liquid, vaporMassKg: m.vapor, edge: null };
}
