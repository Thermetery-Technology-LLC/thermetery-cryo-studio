/**
 * E7ε — bath nucleatePool fluid registry + pressure-semantics constants (D-E7-23 rev / D-E7-24
 * rev). Maps a `BathSpec.fluid` name to its property SOURCE (live CoolProp vs an embedded
 * provenance-cited BathSatTable) and its per-fluid pressure FLOOR (below which the pool solve
 * REFUSES with BATH_BELOW_FLUID_FLOOR; within a named margin of which it caveats with
 * BATH_NEAR_FLUID_FLOOR). Home for the D-E7-24-rev warning-matrix thresholds as NAMED constants.
 *
 * ε.0 two-part CoolProp audit — BOTH engines pinned at CoolProp 6.6.0 (`coolprop-wasm@6.6.0`
 * WASM / native submodule tag `v6.6.0`, commit ba21c74) so cross-engine value agreement is
 * STRUCTURAL (same HEOS, same code). Per-fluid verdict (command-verified, ε.0 probe):
 *   - Nitrogen : CoolProp-full (EOS + transport + σ). Floor = triple point 12.52 kPa (ptriple
 *                12519.8 Pa). Sanity ✓ (unchanged α).
 *   - Water    : CoolProp-full (all columns incl. σ over [2,8] kPa → Zuber CHF available).
 *                Tsat(5 kPa) = 306.02 K (published steam-table point). Floor = triple-point
 *                pressure 611.657 Pa (0.611657 kPa — the liquid freezes below it; full precision,
 *                like the N2 ptriple entry, so no sub-triple sliver solves — review parity#4).
 *   - Novec649 : CoolProp has the HEOS EOS (Tsat/ρf/ρg/hfg/cp/Pcrit 1.869 MPa/M 316 g/mol) but
 *                `V` (μ), `L` (k) and `surface_tension` ALL return non-finite in this build, so
 *                `buildSatTable` drops EVERY saturation row. Cooper needs only pr + M (both
 *                available) ⇒ boiling physics is intact; σ absent ⇒ Zuber CHF omitted (D-E7-21).
 *                Ships via an embedded BathSatTable LIFTED from CoolProp 6.6.0 EOS
 *                (bathSatTable.ts) — byte-identical across engines (the α ipaProps precedent).
 *                Floor = the embedded band low 40.53 kPa (D-E7-24 rev "table fluids per their
 *                cited band").
 *   - FC72     : ABSENT from CoolProp entirely (a perfluorohexane-isomer MIXTURE, 3M Fluorinert,
 *                not pure n-C6F14). DESCOPED at ε (no CoolProp EOS; full 3M-cited saturation-band
 *                sourcing is disproportionate — D-E7-23 rev descope rule). Reintroduce later with
 *                a provenance-cited table + the mixture-vs-pure caveat; ε ships {Nitrogen, Water,
 *                Novec649} + the loop/pressure machinery (minimum ship {Novec 649 or Water} met).
 */

/** Property source for a nucleatePool bath fluid. */
export type BathFluidSource = 'coolprop' | 'table';

export interface BathFluidEntry {
  /** 'coolprop' ⇒ live SatTable (prepareBathRun); 'table' ⇒ embedded BathSatTable (bathSatTable.ts). */
  source: BathFluidSource;
  /**
   * Refuse floor, Pa. CoolProp fluids: the triple-point pressure (freeze / data end). Table
   * fluids: the low end of the embedded cited band. `pressure < floorPa` ⇒ BATH_BELOW_FLUID_FLOOR
   * (critical, refuse); `pressure < floorPa·BATH_NEAR_FLOOR_RATIO` ⇒ BATH_NEAR_FLUID_FLOOR (info).
   */
  floorPa: number;
  /**
   * Human vessel/fluid label the family caveat messages name themselves after (review physics#1 /
   * parity#1 / contracts#1). The α factories hardcoded "LN2 pot" — correct for Nitrogen (it IS an
   * LN2 pot), FALSE once ε widened nucleatePool to Water/Novec. Per-fluid so a Novec bath calls
   * itself a "Novec 649 bath", not an "LN2 pot"; Nitrogen keeps "LN2 pot" so the pre-ε goldens'
   * warning text stays byte-identical.
   */
  label: string;
  /**
   * Per-fluid nucleate-boiling validity superheat, K — the peak-wall-superheat above which the
   * Cooper correlation is out of validity and BATH_FILM_BOILING_RISK fires (D-E7-7). LN2-calibrated
   * ~10 K is NOT a cross-fluid limit: sub-atmospheric water and highly-wetting dielectrics stay in
   * valid nucleate boiling to far higher superheat, so a single 10 K constant false-fires on them
   * (review physics#2, the [F]-review of D-E7-7's deferred scope-widening). Literature ceilings:
   * LN2 ~10 (α-[F]-reviewed, ≈ ΔT_CHF on the LN2 boiling curve); Water ~30 (saturated pool boiling
   * at 1 atm reaches CHF near ΔT_e ≈ 30 K — the Nukiyama curve, Incropera Fundamentals of Heat and
   * Mass Transfer §10.3; sub-atmospheric nucleation needs even more superheat, so 30 K is
   * conservative for the 5 kPa water bath); Novec 649 ~25 (highly-wetting dielectric; nucleate
   * boiling / CHF at ΔT ≈ 20-30 K on plain surfaces — review physics#2 recommended 20-25).
   * `correlation30`-class: a screen, not a solver cutoff — ±few K only shifts when the caution fires.
   */
  filmBoilingSuperheatK: number;
}

/**
 * The nucleatePool fluid registry. Keyed by the CoolProp fluid name / embedded-table key stored
 * in `BathSpec.fluid`. An UNLISTED fluid has no floor and is not floor-refused here — a CoolProp
 * name simply rides prepareBathRun (BATH_TABLE_MISSING if the build fails), an unknown table name
 * yields no embedded table (BATH_TABLE_MISSING). Kept in exact sync with the native bath_fluids twin.
 */
export const BATH_FLUIDS: Readonly<Record<string, BathFluidEntry>> = {
  Nitrogen: { source: 'coolprop', floorPa: 12520, label: 'LN2 pot', filmBoilingSuperheatK: 10 },
  Water: { source: 'coolprop', floorPa: 611.657, label: 'water bath', filmBoilingSuperheatK: 30 },
  Novec649: { source: 'table', floorPa: 40530, label: 'Novec 649 bath', filmBoilingSuperheatK: 25 },
};

/** Reduced-pressure floor for the Cooper (1984) fitted database (D-E7-24 rev). Below pr this the
 *  boiling coefficient is an extrapolation ⇒ BATH_LOWPR_COOPER. Equals the flooded COOPER_PR_LO. */
export const COOPER_PR_FLOOR = 1e-3;

/** Open-atmosphere pressure band, Pa (D-E7-24 rev). open + P ∈ [LO, HI] ⇒ BATH_OPEN_ATMOSPHERE
 *  (unchanged α behavior — the two LN2 goldens are authored at 101325 Pa, inside this band). */
export const BATH_OPEN_ATM_P_LO = 95000;
export const BATH_OPEN_ATM_P_HI = 110000;

/** Near-floor margin: `pressure ∈ [floor, floor·RATIO)` emits BATH_NEAR_FLUID_FLOOR (D-E7-24 rev). */
export const BATH_NEAR_FLOOR_RATIO = 1.5;

/** Floor verdict for a nucleatePool pressure. Unknown fluids ⇒ 'ok' (no floor recorded). */
export type BathFloorVerdict = 'ok' | 'below' | 'near';
export function bathPressureFloorVerdict(fluid: string, pressurePa: number): BathFloorVerdict {
  const entry = BATH_FLUIDS[fluid];
  if (!entry) return 'ok';
  if (pressurePa < entry.floorPa) return 'below';
  if (pressurePa < entry.floorPa * BATH_NEAR_FLOOR_RATIO) return 'near';
  return 'ok';
}

/** True iff `fluid` rides an embedded BathSatTable (source 'table') rather than live CoolProp. */
export function bathFluidUsesTable(fluid: string): boolean {
  return BATH_FLUIDS[fluid]?.source === 'table';
}

/** The refuse floor (Pa) for `fluid`, or 0 when unregistered (used only for the warning message). */
export function bathFluidFloorPa(fluid: string): number {
  return BATH_FLUIDS[fluid]?.floorPa ?? 0;
}

/**
 * The family-caveat vessel label for `fluid` (review physics#1). Unregistered / absent ⇒ the
 * fluid-neutral "nucleate pool" so a message is never mislabeled after a fluid-set widening.
 */
export function bathFluidLabel(fluid: string | undefined): string {
  return (fluid !== undefined ? BATH_FLUIDS[fluid]?.label : undefined) ?? 'nucleate pool';
}

/**
 * The per-fluid nucleate-boiling validity superheat (K) for `fluid`; `fallbackK` (the LN2-calibrated
 * default) for an unregistered / absent fluid. Drives BATH_FILM_BOILING_RISK (review physics#2).
 */
export function bathFilmBoilingSuperheatK(fluid: string | undefined, fallbackK: number): number {
  return (fluid !== undefined ? BATH_FLUIDS[fluid]?.filmBoilingSuperheatK : undefined) ?? fallbackK;
}
