/**
 * Cold-plate thermal solver (plate module entry point).
 *
 * Pipeline: TriangleMesh → voxelize (z-column ray parity) → void classification
 * (flood fill from the domain boundary) → wetted/ambient face enumeration →
 * heat-load placement on the lowest solid voxel per column → 7-point
 * finite-volume steady conduction solved with Jacobi-preconditioned CG.
 *
 * See voxelize.ts / fdm.ts for the numerical details and documented
 * approximations (no half-cell Robin correction, edge-hit jitter, etc.).
 *
 * Conventions adopted where the contract leaves latitude:
 *  - `totalPower` in the result is the power actually APPLIED to solved cells:
 *    rects that cover no solid column are dropped with a LOAD_OUTSIDE_PLATE
 *    warning, and load landing on solid islands with no wetted face is dropped
 *    with an ISOLATED_SOLID warning. Rjc and the energy balance use this
 *    applied power so they stay physically meaningful.
 *  - The ambient Robin BC requires BOTH hAmbient and Tambient; if only one is
 *    given it is ignored with an AMBIENT_BC_INCOMPLETE warning.
 *
 * Quality / ownership notes (2026-08-04 pass):
 *  - This dispatcher is dense by design (E0–E10 feature composition). It is not
 *    classic spaghetti: each mode owns its Robin set / outer loop, provenance is
 *    present-IFF, and deferred TEC compositions are explicit product boundaries
 *    (recorded, accepted) rather than incomplete work.
 *  - TEC composition is wired for linear E0 (direct affine) and bath (folded).
 *    Composition with E1 / single-phase / supercritical / flooded remains deferred
 *    for geometric and closure reasons; those paths emit TEC_UNSUPPORTED_MODE and
 *    apply the rect as plain die load.
 *  - Residual maintainability risks are tracked in docs/design/quality-pass-2026-08-04.md
 *    and the July 11 maintainability audit. Prefer pure-policy extraction over
 *    rearranging this arithmetic surface.
 */
