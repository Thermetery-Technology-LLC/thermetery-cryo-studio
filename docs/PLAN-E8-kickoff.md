# Cryo Studio — E8 Kickoff: Meshed IHS (spreading-resolved contact stacks)

Status: ACTIVE — proposed and adopted 2026-07-17 (decisions below are of record). Reopens the
spatially-resolved-IHS question that PLAN-E5-kickoff.md explicitly kept out of scope, on the
strength of the precision memo that plan itself scheduled: `docs/research/e5-contact-precision-memo.md`
(branch `research/e5-precision-memo`, adversarially verified 2026-07-17 — every headline number
independently reproduced; see the memo's Verification section). E5's lumped-R″ machinery is NOT
replaced — it remains the contract for arbitrary stacks; E8 adds the meshed representation where
it matters and was proven cheap.

## Why (the memo's verdict, condensed)

The shipped lumped decoration charges the full stack R″ at die-footprint flux on a flat plate. At
the user's real operating point (150 W per 8-core CCD, user-provided 2026-07-17), that overstates a
Threadripper CCD's junction temperature by **+17 to +24 K** (h 30 000 → 2 000): the 1-D IHS slab
charge (13.7 K) is largely fictitious once lateral spreading is resolved, the plate-side
constriction relief from the spread footprint goes uncredited (~2 K net), and TIM2 is over-charged
by being applied at die flux instead of post-spread (~4.6 K). The A100 lidded die is +1.7–3.4 K;
low-flux HBMs are within ±0.7 K (including one honest −0.1 K anti-conservative cell via lid
coupling). The copper-on-copper reference (IHS fused to the plate, voxelized by the EXISTING
pipeline, single material) is exact for the dominant Cu-on-Cu case and costs zero solver changes —
the memo's Option (A), adopted here.

## Decisions of record (adopted 2026-07-17)

- **D-E8-1 Geometry: one procedural slab, voxel-level augmentation, plate material.**
  New optional input `PlateSimInput.ihsBlock?: { x, y, w, d, thicknessMm }` (plate-surface mm
  coordinates like `HeatSourceRect`). Exactly ONE slab in v1 (the memo's interface-plane and
  spread-ratio definitions are unambiguous only for a single fused slab). The augmentation happens
  AFTER voxelization of the imported/procedural mesh: the grid extends downward by
  `ceil(thickness/dx)` layers and slab voxels are marked solid under the footprint — no STL
  mutation, no watertight-union edge cases (the memo's risk #1 avoided by construction). The slab
  inherits `PlateMaterial` k (Cu-on-Cu exact; a different-k IHS requires multi-material FDM and
  stays OUT of scope — recorded limitation, surfaced in the UI copy). Absent ⇒ byte-identical
  everywhere (the standard fast-path discipline).
- **D-E8-2 Load landing and coverage.** With `ihsBlock` present, every heat-source rect must lie
  fully inside the slab footprint or fully outside it. Fully-inside rects apply their flux to the
  slab's underside (the new z-min); fully-outside rects land on the plate base as today. A
  partially-overlapping rect is a critical `IHS_PARTIAL_OVERLAP` (solve refuses — clipping would
  silently misstate flux). Guard: `thickness/dx ≥ 2` voxel layers else warning `IHS_THIN_GRID`
  (the memo validated 3 layers; 1 layer cannot represent spreading).
- **D-E8-3 The split-TIM contract.** In meshed mode the single lumped `contactResistance` is
  wrong by construction (its IHS term is now geometry). New optional per-source fields
  `HeatSourceRect.tim1R?` / `tim2R?` (K·mm²/W, same canonical-absent-at-0 discipline). Semantics:
  meaningful ONLY for sources on the slab; setting them without `ihsBlock` (or on an off-slab
  source) ⇒ warning `IHS_TIM_SPLIT_IGNORED` + ignored — no silent lumped fallback, no implicit
  magic. `contactResistance` on an ON-slab source is likewise ignored with the same warning
  (the two representations never mix on one source). The stack calculator (E5β) gains a
  "meshed IHS" mode: its IHS layer writes `ihsBlock.thicknessMm`, its TIM layers write
  `tim1R`/`tim2R` — the calculator is the migration path, not a new persisted contract (D-E5-2
  spirit preserved).
- **D-E8-4 Decoration formula (the memo's, geometric-cone v1).** For on-slab sources:
  `Tj = TbaseAvg(source cells on the slab underside) + q″·tim1R·1e-6 + (q″/spreadRatio)·tim2R·1e-6`
  with `spreadRatio = ((w + 2t)(d + 2t)) / (w·d)`, t = slab thickness (mm, all in mm² — unit-safe
  by ratio). Verified properties carried from the memo: exact in the bare-die limit; conservative
  vs the measured `A_eff=(Σq)²/Σq²` ratio (1.322 vs 1.552 on the reference CCD). The measured-A_eff
  variant is RECORDED as a candidate upgrade — it requires a flux-summation pass over the
  interface plane with D-N5-style fixed-shape reductions to hold cross-engine FP parity; do not
  build it in v1. `ContactSourceResult` gains post-assigned presence-gated fields
  `{ onIhs: true, spreadRatio, tim1R, tim2R }` (absent for lumped/off-slab sources — the
  channels/flooded presence rule). Provenance: `e8-ihs-0.1.0` present-IFF-ihsBlock-active
  (the D-E7-15 pattern); no version bump on any existing path.
- **D-E8-5 Non-monotonicity is physics, not a bug.** Tj(thickness) is not monotone (underside
  temperature rises with t while the TIM2 term falls; an optimum lid thickness exists). No
  monotonicity invariant may be asserted in tests; instead a thickness-sweep unit test pins the
  measured curve on the reference case and the docs state the optimum-thickness phenomenon.
  (Verifier NOTE-1 of the memo audit.)
- **D-E8-6 Preset migration + the 150 W/CCD correction.** `threadripper` and `a100-lidded`
  presets migrate their stacks to the meshed representation (ihsBlock + split TIMs composed from
  the same materials table): Threadripper 3 mm IHS at the sTR5 lid footprint, A100-lidded 2 mm.
  `a100` (bare-die) is untouched. The lumped stack calculator path remains fully supported for
  arbitrary user stacks. Threadripper's default preset power becomes **1400 W** (8×150 W/CCD +
  IO at its 15% fraction — user-provided operating reality, 2026-07-17; the old 280 W spec-TDP
  figure moves to the description as the conservative baseline). Sanity-Tj gates re-anchored to
  the memo's verified numbers at the new default.
- **D-E8-7 Composition.** solve-for-power (E5γ) reads `contactSources[].junctionTemp` — the
  meshed decoration feeds it transparently; one round-trip test on a meshed case is required.
  The section-slice viewer needs NO changes (the slab is ordinary solid; Y/X sections through it
  show the spreading directly — the memo's pictures for free). Bath/TEC/channel modes compose
  unchanged (the slab only changes geometry + decoration; wetted-set byte-identity on
  internalChannels was verified in the memo §2.1).
- **D-E8-8 Delegation**: as D-E5-5 ([S]/[O]/[F], stuck-report, adversarial review before every
  gate closes; lanes in worktrees, local commits only).

## Milestones

### α — engine + contracts, both engines (~3–4 agent-days)

- **[F] contracts**: `IhsBlockSpec`, `tim1R`/`tim2R`, `ContactSourceResult` extras, warnings
  (`IHS_PARTIAL_OVERLAP` crit, `IHS_THIN_GRID`, `IHS_TIM_SPLIT_IGNORED`) registered both engines;
  `e8-ihs-0.1.0`.
- **[O] web engine**: voxel augmentation (grid extension + slab fill + load-landing remap),
  decoration per D-E8-4, guards per D-E8-2/3. Tests: absent⇒byte-identical (all 28 goldens
  untouched), bare-die-limit exactness, the D-E8-5 thickness sweep, partial-overlap refusal,
  split-TIM ignore paths, spreadRatio arithmetic.
- **[O] native port**: 1:1, same expressions; design-file: `ihsBlock` + tim splits ride
  PLATE_FILE_KEYS raw-adoption web-side; native reader adapter + `loadMapToOjson` writer learn the
  new optional keys explicitly (the CLAUDE.md store rule).
- **Gate α (the validation anchor)**: TWO new goldens (meshed Threadripper CCD case, meshed
  A100-lidded case) whose fixtures must agree with the MEMO's independently-verified reference
  numbers within discretization tolerance (state it; dx=1 mm) — the feature is accepted only if it
  reproduces the research. Plus cross-engine parity, count guard 28→30, full battery, adversarial
  review per D-E8-8.

### β — UI + presets + calculator mode, both engines (~2–3 agent-days)

- **[S] Plate Lab controls**: IHS block enable + footprint + thickness (wrap-aware rows; the
  single-material limitation stated in the copy), per-source TIM split fields surfaced when
  on-slab (the R″ cell relabels), results panel shows the meshed extras (spreadRatio, on-IHS
  badge).
- **[O] stack-calculator meshed mode** per D-E8-3; preset migration + 1400 W default per D-E8-6;
  app-path tests both engines (preset → load → solve → meshed decoration present; solveFor
  round-trip per D-E8-7); string manifest additions.
- **Gate β**: full battery, string parity, adversarial review, live check in both apps.

## Out of scope (explicitly)

Multi-material FDM (different-k IHS, meshed TIM layers); multiple slabs; the measured-A_eff
spread ratio (recorded upgrade path, D-E8-4); vapor-chamber/heat-pipe lids (anisotropic k).

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| Grid growth (slab layers × footprint) blows the solid-cell cap on fine meshes | growth is additive layers under one footprint (memo: +9 408 cells at dx=1); the existing cap warning covers it; D-E8-2's ≥2-layer guard sets the floor, not the cap |
| Users set a lumped R″ AND a slab expecting them to add | D-E8-3: the representations never mix per source; `IHS_TIM_SPLIT_IGNORED` fires loudly |
| spreadRatio contract drift web↔native | one shared arithmetic expression, pinned by cross-engine tests; geometric form needs no reductions |
| Preset migration changes user-visible defaults | recorded in D-E8-6 with the user's directive quoted; descriptions disclose both operating points |
