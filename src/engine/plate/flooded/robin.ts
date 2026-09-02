/**
 * E4/P2 M1 — flooded-pool Robin-face builder ([F]-tier, module-golden unit).
 *
 * PURE module: no property lookups, no solver calls — takes the wetted face
 * list, a liquid level, and a per-face h vector, and emits the Robin set for
 * one conduction solve. The native transliteration lane copies this 1:1 and
 * the module-golden harness pins it, so every rule below is deliberate:
 *
 *  - zLevel spans the SOLID z-extent of the grid (kminSolid..kmaxSolid), not
 *    the full domain: zLevel = kminSolid·dx + floodLevel·((kmaxSolid+1)·dx −
 *    kminSolid·dx), all in grid-index z (origin-relative, like cell centers).
 *  - PINNED classification: the face owns cell c; k = floor(c/(nx·ny));
 *    zc = (k + 0.5)·dx; the face is SUBMERGED iff zc <= zLevel (tie → liquid).
 *  - Submerged face i → { cell, h: hFace[i], Tf: Tsat }, EXCEPT hFace[i] === 0
 *    which emits NO entry: a zero-h Robin face is a no-op in the FDM assembly,
 *    and skipping it keeps the set minimal and pins the subcooled-face rule
 *    (wall at/below Tsat ⇒ no boiling ⇒ adiabatic).
 *  - Above-level face → { cell, h: floodVaporH, Tf: Tsat } ONLY when
 *    floodVaporH > 0; at floodVaporH = 0 the vapor space is adiabatic and the
 *    face gets no entry.
 *
 * Units: strict SI (m, K, W/(m²·K)).
 */
import type { FloodedJetTarget } from '../../types';
import type { RobinFace } from '../fdm';

export interface FloodedRobinArgs {
  nx: number;
  ny: number;
  /** Voxel edge length, m. */
  dx: number;
  /** Wetted faces: owning solid cell linear index per face (a cell may repeat). */
  wetted: number[];
  /** Lowest solid k-layer index (inclusive). */
  kminSolid: number;
  /** Highest solid k-layer index (inclusive). */
  kmaxSolid: number;
  /** Liquid level as a fraction of the solid z-extent — ALREADY clamped into [0, 1]. */
  floodLevel: number;
  /** Vapor-space Robin h applied at Tsat above the level, W/(m²·K); 0 = adiabatic. */
  floodVaporH: number;
  /** Pool saturation temperature (dew at pool pressure), K. */
  Tsat: number;
  /** Per-face h for SUBMERGED faces, W/(m²·K), parallel to `wetted`. */
  hFace: Float64Array;
}

/**
 * Liquid-level height in grid-index z (origin-relative), spanning the SOLID
 * z-extent: floodLevel 0 → bottom of the lowest solid layer, 1 → top of the
 * highest solid layer.
 */
export function floodedZLevel(kminSolid: number, kmaxSolid: number, dx: number, floodLevel: number): number {
  const zBottom = kminSolid * dx;
  const zTop = (kmaxSolid + 1) * dx;
  return zBottom + floodLevel * (zTop - zBottom);
}

/**
 * The authored level fraction clamped into [0, 1] (NaN ⇒ 0, the historical arm of `!(raw >= 0)`).
 * Extracted verbatim from runFloodedPool's M1 arm (E12δ) so the level the jet-eligibility guard
 * evaluates and the level the run actually solves at are ONE expression, with no second copy to
 * drift. The FLOOD_LEVEL_CLAMPED warning stays at the M1 site — this is the value, not the
 * disclosure.
 *
 * Native twin: cryo::plate::clampFloodLevel (plate/src/flooded.{hpp,cpp}).
 */
export function clampFloodLevel(raw: number): number {
  if (!(raw >= 0)) return 0;
  if (!(raw <= 1)) return 1;
  return raw;
}

/**
 * PINNED classification (see module header): per face i owning cell c,
 * submerged (1) iff the cell-center z, zc = (k + 0.5)·dx with
 * k = floor(c/(nx·ny)), satisfies zc <= zLevel (tie → liquid); else 0.
 */
export function classifySubmerged(
  nx: number,
  ny: number,
  dx: number,
  wetted: number[],
  zLevel: number,
): Uint8Array {
  const nxny = nx * ny;
  const sub = new Uint8Array(wetted.length);
  for (let i = 0; i < wetted.length; i++) {
    const c = wetted[i];
    const k = Math.floor(c / nxny);
    const zc = (k + 0.5) * dx;
    if (zc <= zLevel) sub[i] = 1;
  }
  return sub;
}

/**
 * E12 (D-E12-1) JET FOOTPRINT STAMPING: per-wetted-face membership in the jet target region.
 * 1 iff the face is canonical +z (`dir === 5`), its owning cell COLUMN (i, j) lies inside the
 * rect, AND it is that column's SKYLINE face — the +z face of the topmost solid cell the column
 * exposes. The rect rule is the EXACT same eps-inclusive cell-centre rule findLoadedCells applies
 * to heat-source rects
 * (eps = 1e-9·dx; i in [ceil((x−eps)/dx − 0.5), floor((x+w+eps)/dx − 0.5)], same in j, clamped
 * to the grid) — so a jet aimed at a die's rect covers exactly the columns that die loads.
 *
 * E12δ (#56 AC-2/AC-3) — WHY SKYLINE AND NOT ORIENTATION ALONE. `dir === 5` is necessary but not
 * sufficient: the floor of an outside-connected bore or cross-drilled channel is a `+z` face too,
 * it is wetted under `allExceptBase` (classifyVoids marks a boundary-connected void OUTSIDE), and
 * a jet impinging from above cannot reach it — the solid above it is in the way. Exposure is what
 * `dir` cannot express, so the mask keeps, per column, the single `+z` face with the greatest
 * layer index k and drops every one beneath it. A column exposes a second wetted `+z` face only
 * where an OUTSIDE-connected void sits under solid; the reference plate's five channels are
 * sealed (VOID_INTERNAL) and therefore not wetted at all in flooded mode, so this predicate is a
 * measured IDENTITY on every committed golden (46/46 byte-identical across the change).
 *
 * `dir` and the returned mask are parallel to `wetted`, like classifySubmerged. Still purely
 * geometric with respect to the pool: submergence is classifySubmerged's job, and the two masks
 * compose at the seam (and, since E12δ, at runFloodedPool's eligibility guard).
 *
 * Native twin: cryo::plate::classifyJetFootprint (plate/src/flooded.{hpp,cpp}).
 */
export function classifyJetFootprint(
  nx: number,
  ny: number,
  dx: number,
  wetted: number[],
  dir: number[],
  target: FloodedJetTarget,
): Uint8Array {
  const mask = new Uint8Array(wetted.length);
  const eps = 1e-9 * dx;
  // E12ε F3 TWIN NOTE — the native version of these four lines had an undefined-behaviour path:
  // it casts each bound to int64_t, and a floating→integral conversion whose truncated value will
  // not fit is UB, so an extreme-but-finite far edge (1e17 m on a 1 mm grid ⇒ 1e20) was a hazard
  // there. THIS engine has no such class: JS numbers are f64 throughout, Math.floor(1e20) is a
  // well-defined 1e20, the `i1 > nx - 1` clamp below reduces it to the grid, and a NaN bound
  // leaves every comparison false so nothing is stamped and an empty mask comes back. Verified,
  // not assumed — jetSeam.test.ts pins the extreme and NaN rects here. The native side now
  // saturates before the cast, so the two engines agree on all of these inputs; the authoritative
  // gate is the resolver's (jetChfMultiplier / JET_TARGET_EDGE_MAX_M), which hard-drops such a
  // spec before either stamper is reached.
  let i0 = Math.ceil((target.x - eps) / dx - 0.5);
  let i1 = Math.floor((target.x + target.w + eps) / dx - 0.5);
  let j0 = Math.ceil((target.y - eps) / dx - 0.5);
  let j1 = Math.floor((target.y + target.d + eps) / dx - 0.5);
  if (i0 < 0) i0 = 0;
  if (j0 < 0) j0 = 0;
  if (i1 > nx - 1) i1 = nx - 1;
  if (j1 > ny - 1) j1 = ny - 1;
  if (i0 > i1 || j0 > j1) return mask; // rect off the grid ⇒ nothing stamped (all zeros)
  const nxny = nx * ny;
  const JET_IMPINGED_FACE_DIR = 5; // canonical BoundaryFaces direction: outward +z
  // Per in-rect column, the winning (highest-k) +z face and its layer, or -1 for a column that
  // exposes none. One pass to elect, one pass to stamp — O(nFaces + columns), no per-face search.
  const wCols = i1 - i0 + 1;
  const nCols = wCols * (j1 - j0 + 1);
  const topFace = new Int32Array(nCols).fill(-1);
  const topK = new Int32Array(nCols).fill(-1);
  for (let f = 0; f < wetted.length; f++) {
    if (dir[f] !== JET_IMPINGED_FACE_DIR) continue;
    const c = wetted[f];
    const col = c % nxny; // c >= 0 ⇒ the in-layer column index
    const i = col % nx;
    const j = Math.floor(col / nx);
    if (i < i0 || i > i1 || j < j0 || j > j1) continue;
    const k = Math.floor(c / nxny); // c >= 0 ⇒ the layer index
    const idx = (j - j0) * wCols + (i - i0);
    if (k > topK[idx]) {
      topK[idx] = k;
      topFace[idx] = f;
    }
  }
  for (let idx = 0; idx < nCols; idx++) {
    if (topFace[idx] >= 0) mask[topFace[idx]] = 1;
  }
  return mask;
}

/** Build the flooded-pool Robin set for one conduction solve (rules in the module header). */
export function buildFloodedRobin(args: FloodedRobinArgs): RobinFace[] {
  const zLevel = floodedZLevel(args.kminSolid, args.kmaxSolid, args.dx, args.floodLevel);
  const sub = classifySubmerged(args.nx, args.ny, args.dx, args.wetted, zLevel);
  const robin: RobinFace[] = [];
  for (let i = 0; i < args.wetted.length; i++) {
    const cell = args.wetted[i];
    if (sub[i] === 1) {
      const h = args.hFace[i];
      // Zero-h Robin face is a no-op — skip keeps the set minimal and pins
      // the subcooled-face rule.
      if (h === 0) continue;
      robin.push({ cell, h, Tf: args.Tsat });
    } else if (args.floodVaporH > 0) {
      robin.push({ cell, h: args.floodVaporH, Tf: args.Tsat });
    }
  }
  return robin;
}
