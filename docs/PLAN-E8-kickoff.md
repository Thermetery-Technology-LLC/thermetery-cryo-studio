# Cryo Studio — E8 Kickoff: Meshed IHS (spreading-resolved contact stacks)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Status: CLOSED — adopted 2026-07-17; phases α–γ are complete. The original Revision 1
adversarial-plan-review record (4 BLOCKER + 8 MAJOR findings folded) remains below.
Reopens the spatially-resolved-IHS question that PLAN-E5-kickoff.md explicitly kept out of scope,
on the strength of the precision memo that plan itself scheduled:
`docs/research/e5-contact-precision-memo.md` (adversarially verified 2026-07-17 — every headline
number independently reproduced; see the memo's §12). E5's lumped-R″ machinery is NOT replaced —
it remains the contract for arbitrary stacks; E8 adds the meshed representation where it matters
and was proven cheap.

## Why (the memo's verdict, condensed)

The shipped lumped decoration charges the full stack R″ at die-footprint flux on a flat plate. At
the user's real operating point (150 W per 8-core CCD, user-provided 2026-07-17), that overstates a
Threadripper CCD's junction temperature by **+17 to +24 K** (h 30 000 → 2 000): the 1-D IHS slab
charge (13.7 K) is largely fictitious once lateral spreading is resolved, the plate-side
constriction relief goes uncredited (~2 K, net of lid coupling), and TIM2 is over-charged by being
applied at die flux instead of post-spread (~4.6 K). The A100 lidded die is +1.7–3.4 K; low-flux
HBMs are within ±0.7 K (one honest −0.1 K anti-conservative cell via lid coupling). The
copper-on-copper reference (IHS fused to the plate, voxelized by the EXISTING pipeline, single
material) is exact for the dominant Cu-on-Cu case and costs zero solver changes — the memo's
Option (A), adopted here.

## Decisions of record (adopted 2026-07-17, revised same day)

- **D-E8-1 Geometry: one procedural slab, voxel-level augmentation, plate material.**
  New optional input `PlateSimInput.ihsBlock?: { x, y, w, d, thicknessMm }` — footprint in the
  SAME units and coordinate convention as `HeatSourceRect` (**meters**, SI engine invariant;
  `thicknessMm` is the one mm-suffixed field, converted once at the boundary:
  `t = thicknessMm * 1e-3`). Exactly ONE slab in v1 (interface-plane and spread-ratio definitions
  are unambiguous only for a single fused slab). The augmentation happens AFTER voxelization: the
  grid extends downward by `ceil(t/dx)` layers (origin.z shifts accordingly — every consumer reads
  grid/origin dynamically, verified for the slice viewer and viz surface extraction; any consumer
  found assuming `origin.z` = plate base is a defect to fix in-lane) and slab voxels are marked
  solid under the footprint — no STL mutation. The slab inherits `PlateMaterial` k (Cu-on-Cu
  exact; different-k IHS requires multi-material FDM — OUT of scope, surfaced in UI copy).
  Absent ⇒ byte-identical everywhere.
- **D-E8-2 Mode compatibility, load landing, coverage (REVISED — plan-review B3).**
  v1 allows `ihsBlock` ONLY with wetted modes that do not wet the plate's exterior base region:
  `internalChannels` and the interior-cavity bath modes. Any other mode (allExceptBase,
  floodedPool, exterior-wetting E0 configurations) ⇒ critical **`IHS_WETTED_MODE_UNSUPPORTED`**
  (once per solve) and the solve refuses — because the downward grid extension re-homes the
  bottom plane and would otherwise WET the slab flanks and exposed plate underside, which is
  neither physical nor memo-validated. Extension path (recorded, not v1): explicitly marking
  slab-flank/underside faces adiabatic in face classification would lift the restriction but
  touches the Robin assembly — a solver change, deliberately excluded.
  With `ihsBlock` present, every heat-source rect must lie fully inside the slab footprint or
  fully outside it, enforced by a DEDICATED geometric pre-placement check (not `findLoadedCells`
  — plan-review NOTE): fully-inside rects apply flux to the slab underside (the new z-min);
  fully-outside rects land on the plate base as today; a partial overlap ⇒ critical
  **`IHS_PARTIAL_OVERLAP`** (once per offending source; solve refuses). Guard `t/dx \geq 2` voxel
  layers else warning **`IHS_THIN_GRID`** (once per solve).
- **D-E8-3 The split-TIM contract.** In meshed mode the single lumped `contactResistance` is
  wrong by construction. New optional per-source fields `HeatSourceRect.tim1R?` / `tim2R?`
  (K·mm²/W, canonical-absent-at-0). Semantics: meaningful ONLY for on-slab sources; setting them
  without `ihsBlock` (or on an off-slab source) ⇒ **`IHS_TIM_SPLIT_IGNORED`** (once per offending
  source — the multiset is the cross-engine gate) + ignored. `contactResistance` on an ON-slab
  source is likewise ignored with the same per-source warning (the two representations never mix
  on one source). The stack calculator (E5β) gains a "meshed IHS" mode: its IHS layer writes
  `ihsBlock.thicknessMm`, its TIM layers write `tim1R`/`tim2R`.
  Native struct placement (plan-review MINOR): the new `HeatSourceRect` fields are declared AFTER
  `tec` with `{}` default member initializers — the E5α arity-stability rule for positional
  brace-init literals.
- **D-E8-4 Decoration formula (REVISED — units pinned, cone clamped).** For on-slab sources:
  `Tj = TbaseAvg(source cells on slab underside) + q″·tim1R·1e-6 + (q″/spreadRatio)·tim2R·1e-6`
  with `q'' = power/(w \cdot d)` in W/m² exactly as E5α. `spreadRatio = area(spreadRect)/(w \cdot d)` where
  `spreadRect` is the 45°-cone rectangle **clamped per-side to the slab footprint**:
  each side of the source rect grows by `min(t, distance to that slab edge)` — all in METERS
  (`t = thicknessMm \cdot 1e-3`). This handles edge-adjacent dies and cone-exceeds-lid honestly (the
  memo's conservatism claim held only for a centered die; unclamped growth is anti-conservative
  — plan-review M3). Verified properties carried from the memo: exact in the bare-die limit
  (spreadRatio never applies — no slab); conservative vs measured `A_{eff}` (geometric 1.322 vs
  1.552 on the centered reference CCD). The measured-`A_{eff}` variant stays a RECORDED upgrade
  (needs a D-N5-style fixed-shape flux reduction for FP parity — not v1).
  `ContactSourceResult` gains post-assigned presence-gated `{ onIhs: true, spreadRatio, tim1R,
  tim2R }`. Provenance: `e8-ihs-0.1.0` present-IFF-ihsBlock-active AND registered as the SIXTH
  entry in `caseRunner.ts currentProvenanceVersions()` in the same commit (plan-review M3-repo:
  omitting it makes `goldens:gen`'s refuse-gate fight α's own fixtures).
- **D-E8-5 Non-monotonicity is physics, not a bug.** Tj(thickness) is not monotone (underside
  temperature rises with t while the TIM2 term falls; an optimum lid thickness exists). No
  monotonicity invariant in tests; a thickness-sweep unit test pins the computed curve on the
  Gate-α rig case and the docs state the optimum-thickness phenomenon.
- **D-E8-6 Preset migration + the operating-point correction (REVISED — anchor decoupled from
  default).** `threadripper` and `a100-lidded` presets migrate to the meshed representation
  (ihsBlock + split TIMs from the materials table): Threadripper 3 mm IHS at the sTR5 lid
  footprint, A100-lidded 2 mm. `a100` (bare-die) untouched. Data-model carrier (plan-review
  M4-repo): `PlateDesignPreset`/the load-preset shape gains an optional `ihsBlock` +
  per-rect tim splits — the preset-apply path seeds plate state, not just rects. The lumped
  stack-calculator path remains fully supported for arbitrary stacks. Budgeted explicitly: the
  lumped-value pins that shipped with the lidded variant (`presetContact.test.ts` :57/:79/:196,
  native `presets_test.cpp` name/contact blocks) are REWRITTEN to the meshed representation in
  the same β commit. Threadripper's default preset power becomes **1400 W** (a rounded UI
  convenience ≈ 148.75 W/CCD; description discloses both it and the 280 W spec-TDP baseline).
  THE GOLDEN ANCHOR IS DECOUPLED: Gate-α golden cases restate the memo rig EXACTLY (1411.76 W
  total = 8×150 W CCD + 15% IO — the verified numbers), independent of the preset default.
  Sanity-Tj gates re-anchor to computed-at-1400 values.
- **D-E8-7 Composition (REVISED — solveFor predicate budgeted).** solve-for-power's
  `measureJunction` (index.ts:1037 and native twin) currently reads `junctionTemp` only when
  `contactResistance != null` — a meshed source (tim splits only) would SILENTLY revert to the
  base-temp objective (plan-review B2). α therefore includes the E5γ predicate extension
  (junction-bearing ⇔ lumped R″ present OR on-slab) + a D-E5-6 addendum note + a meshed solveFor
  round-trip test. spreadRatio is power-independent, so E0 affinity is preserved. The
  section-slice viewer needs NO changes (dynamic grid/origin reads verified). Bath/TEC compose
  per D-E8-2's allowed-mode list only.
- **D-E8-8 Persistence seams (REWRITTEN — plan-review BLOCKER-1; the three-mirror checklist).**
  `ihsBlock` does NOT ride any raw-adoption path. Web (all new): `PersistedPlatePatch` + a
  validating branch in `sanitizePersistedPlate` (designValidation.ts); `DesignSavePlate` + the
  plate object in `serializeDesignFile` (designFile.ts); a `plateSlice` state slot + types; the
  worker-input assembly mapping plate state → `PlateSimInput`; the preset-apply path. Native:
  `IhsBlockSpec` + `PlateSimInput` field (types.hpp); ADL `to_json`/`from_json`
  (json_adapters.cpp); `plateSectionToOjson` (writer — NOT `loadMapToOjson`) + the design_file
  plate reader + `PlateLabState`. `tim1R`/`tim2R` DO ride raw web-side (they live inside `load`)
  but get finite-number validation mirroring `contactResistance` (designValidation.ts:54) so a
  malformed persisted split cannot reach the engine unguarded; native: json_adapters +
  `loadMapToOjson` + `buildInput`. Round-trip tests both engines (save→load→save byte-identical
  with and without the slab).
- **D-E8-9 Delegation**: as D-E5-5 ([S]/[O]/[F], stuck-report, adversarial review before every
  gate closes; lanes in worktrees, local commits only). **α and β are strictly SEQUENTIAL** —
  β edits the same LoadMapEditor/ControlsPanel/manifest surface recent epics reshaped and must
  rebase over α's merged contracts (plan-review MINOR).

## Decisions of record — γ (adopted 2026-07-17, after the β epic-close)

γ lifts the D-E8-2 v1 mode restriction (the recorded "adiabatic-flank marking" extension) and
unblocks the flooded-pool sat table for EOS-only fluids. Trigger: a user rig — the R404A/R1150
cascade design's CPU pot, pool state from the cycle result (R1150 at 5.216e5 Pa, Tsat −69.8 °C),
meshed Threadripper IHS — refused on BOTH counts (`IHS_WETTED_MODE_UNSUPPORTED`, then
`buildSatTable('R1150') 0/128`). The user's framing adopted here: the solver already owns a
load-face concept (the mesh-import "Load face" rotates the chosen face onto z-min, and every
exterior-wetting mode excludes the z-min bottom plane from wetting); the IHS is by construction
fused to that load face, so the exclusion generalizes to the whole load-face REGION rather than
gating the mode.

- **D-E8γ-1 Load-face-region exclusion (lifts D-E8-2's mode guard).**
  `collectBoundaryFaces` gains a `baseLayers` parameter (default 0). A boundary face is
  LOAD-FACE-EXCLUDED — never wetted, never an ambient candidate, in EVERY collection mode — iff:
  (a) its owning cell lies in a slab layer (`k < baseLayers`, all six directions: flanks, slab
  underside, any exposed slab top), or (b) it is a `-z` face at `k === baseLayers` (the ORIGINAL
  bottom plane, restored to its pre-augmentation treatment). With `baseLayers = 0` clause (a) is
  empty and clause (b) is byte-identically today's `isBottomPlane` rule — absent ⇒ identical.
  `simulatePlate` passes `addedLayers` when `ihsBlock` is active. Physical reading: the slab and
  the plate's mounting annulus face the package/socket, not the coolant — adiabatic, exactly the
  memo composite's treatment. INVARIANT (the γ gate's centerpiece): for geometries whose base
  plane is solid under the slab footprint — the real load-face case — the wetted face multiset
  with an active slab equals the no-slab wetted multiset with every linear index shifted by
  `nx \cdot ny \cdot baseLayers` — augmentation adds NO wetted face and removes none. (Scoped at the γ
  review, lens1 NOTE-1: a re-entrant void reaching the base plane inside the footprint is
  capped/sealed by the slab — classifyVoids reclassifies it on the augmented grid — a
  physically-correct divergence from the shift equality.)
  Refinement note: under α, `internalChannels`+slab flanks were AMBIENT candidates; γ's uniform
  rule makes them adiabatic. No golden exercises ihs+ambient (verify byte-identical goldens; any
  drift ⇒ engine-version bump per CLAUDE.md).
- **D-E8γ-2 Flooded level datum pinned to the plate.** `runFloodedPool`'s `kminSolid` scan (level
  datum, `floodedZLevel`/`buildFloodedRobin`) and the charge-inverse `buildFreeVolumeProfile`
  start at `k = baseLayers`, NOT 0 — the pool floods the PLATE; the slab must not lower the level
  datum by the IHS thickness nor donate the socket gap to the free-volume inventory. With
  `baseLayers = 0` byte-identical.
- **D-E8γ-3 Guard retirement + UI copy.** The D-E8-2 mode guard is DELETED (all four WettedModes
  now support `ihsBlock`); `IHS_WETTED_MODE_UNSUPPORTED` becomes unreachable — delete the factory,
  its web/native tests, and the registry row (it never reached a golden; the α goldens are
  warning-free), and update the D-E8-2 text pointers (`types.ts`, `types.hpp`, `loadMapModel.ts`,
  this doc's D-E8-2 stands as the historical record). UI: remove the β calculator
  disable-with-reason and the preset-apply restriction copy in BOTH engines; recount the string
  manifest. All other E8 guards (partial-overlap incl. voxel edge-flush, thin-grid, TIM-split
  ignore) stand unchanged.
- **D-E8γ-4 EOS-only sat tables (unblocks R1150 flooded).** Command-verified probe (this
  session, coolprop-wasm 6.6.0 — the native submodule is the same pinned CoolProp): R1150 ≡
  Ethylene has full EOS columns (Tsat(5.216e5 Pa) = 203.366 K ✓), cp, AND surface tension; ONLY
  `V`/`L` (μ, k — both phases) return non-finite. The flooded closure consumes NO transport
  column (Cooper: pr + M; Zuber CHF: `\rho_f/\rho_g/h_{fg}/\sigma`; charge inverse: `\rho_f/\rho_g/h_{fg}`) — the Novec 649
  finding, now generalized instead of re-worked around. `buildSatTable` gains a `columns`
  parameter: `'full'` (default — byte-identical behavior everywhere) | `'eos'`, in which
  `muF/muG/kF/kG` are evaluated SOFTLY like sigma (a transport-only failure keeps the row;
  back-fill from the nearest valid neighbor; a column with ZERO valid rows is zero-filled and
  flags the table `transportValid: false` + ONE warning-severity `CHANNEL_PROPS_RANGE` naming
  the columns). `T_{bubble}/T_{dew}/h/\rho/cp` remain row-gating in both modes. ONLY the floodedPool prep
  (web `channelsPrep.ts` flooded site + the native `channelsPrep` twin) opts into `'eos'`;
  channels (E1 needs μ/k for its correlations) and bath preps stay `'full'`. The E1/E4 engine
  versions are untouched unless a golden byte-changes (predicted none — 'full' is the default).
- **D-E8γ-5 Goldens (additive).** Two new system cases: `plate-e8-aeb-ihs` (allExceptBase +
  slab, props-free, pins D-E8γ-1 numerically) and `plate-e8-flooded-ihs-r1150` (the user rig:
  R1150 satTableBuild at the cascade pool state + meshed slab — pins D-E8γ-1/2/4 together).
  Count guard 30→32, `system_test.cpp` + `native-ownership.json` rows, ledgerMode delegated.

### Milestone γ — one lane, both engines (~2 agent-days)

- **[O] web engine**: D-E8γ-1/2/3/4 with tests — the shift-equality invariant (slab vs no-slab
  wetted multiset), flooded datum pinning (level + charge), guard-retirement test rework,
  'eos'-mode satTable unit tests (row-keep on transport failure, back-fill, zero-valid flag,
  'full' unchanged), R1150 flooded solve end-to-end.
- **[O] native port**: 1:1 twins (`voxelize.cpp` face collection, `simulate.cpp` guard removal,
  flooded datum, satTable + channelsPrep, warning registry, UI panels/strings).
- **[S] UI**: restriction copy removal per D-E8γ-3, manifest recount, results unchanged.
- **Gate γ [F]**: full battery both engines (tsc/vitest/lint/goldens 32/32/modules/manifest/
  ninja/ctest), 2-lens adversarial review (physics+determinism lens; parity+contracts lens),
  live repro of the user rig in BOTH apps (cascade design → flooded from cycle → IHS on →
  solve succeeds, meshed Tj present, section slice through the slab sane).

## Milestones

### α — engine + contracts + persistence, both engines (~4–5 agent-days)

- **[F] contracts**: `IhsBlockSpec`, `tim1R`/`tim2R` (brace-init placement per D-E8-3), the
  `ContactSourceResult` extras, four warnings registered both engines with the D-E8-2/3
  cardinalities, `e8-ihs-0.1.0` + the `currentProvenanceVersions()` sixth entry.
- **[O] web engine**: voxel augmentation (grid extension + origin shift + slab fill +
  load-landing remap), the D-E8-2 mode/coverage guards (dedicated pre-placement check),
  decoration per D-E8-4, the D-E8-7 solveFor predicate extension. Tests: absent⇒byte-identical
  (all 28 goldens untouched), bare-die-limit exactness, the D-E8-5 thickness sweep,
  partial-overlap and mode refusals, split-TIM ignore paths (per-source multiset), clamped-cone
  spreadRatio arithmetic (centered, edge-adjacent, cone>lid), meshed solveFor round-trip.
- **[O] persistence**: the full D-E8-8 seam checklist, both engines, round-trip tests.
- **[O] native port**: 1:1, same expressions; `system_test.cpp buildInput` learns `ihsBlock` +
  tim splits.
- **Gate α (the validation anchor — rig pinned)**: TWO new goldens restating the memo §2.3 rig
  EXACTLY (meshed Threadripper at 1411.76 W and meshed A100-lidded at 400 W; same plate mesh,
  slab footprints, dx=1 mm, h=10 000, Tc; comparison: engine `\Delta Tj_{pre}` values agree with the
  memo's verified table within **≤0.05 K** — dx-noise 0.01 K plus margin). Both cases
  `ledgerMode: delegated → plate::system` (cryoparity's inline `run-plate-e0` runner reads
  grid+solid from the fixture and would false-green without ever executing the augmentation —
  plan-review M2-repo), with e8-field assertions (`onIhs`/`spreadRatio`/tim splits/
  `junctionTemp`) in the `plate::system` gate and two `native-ownership.json` entries. Count
  guard 28→30. Full battery + adversarial review per D-E8-9.

### β — UI + presets + calculator mode, both engines (~2–3 agent-days, AFTER α merges)

- **[S] Plate Lab controls**: IHS block enable + footprint + thickness (wrap-aware rows;
  single-material limitation in the copy; D-E8-2 mode restriction surfaced, not just warned
  post-hoc), per-source TIM split fields when on-slab (the R″ cell relabels), results panel
  shows the meshed extras.
- **[O] stack-calculator meshed mode** per D-E8-3; preset migration + carrier + 1400 W default
  per D-E8-6 (including the budgeted test rewrites); app-path tests both engines; string
  manifest additions.
- **Gate β**: full battery, string parity, adversarial review, live check in both apps.

## Current residual boundary

Multi-material FDM (different-k IHS, meshed TIM layers); multiple slabs; the measured-`A_{eff}`
spread ratio (recorded upgrade, D-E8-4); vapor-chamber/heat-pipe lids (anisotropic k).
(The adiabatic-flank extension, originally out of scope here, was ADOPTED as the γ phase —
see "Decisions of record — γ" above.)

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| Grid growth blows the solid-cell cap on fine meshes | additive layers under one footprint (memo: +9 408 cells at dx=1); existing cap warning covers it; D-E8-2's ≥2-layer guard is the floor |
| Users set lumped R″ AND a slab expecting addition | D-E8-3: representations never mix per source; per-source `IHS_TIM_SPLIT_IGNORED` fires loudly |
| spreadRatio drift web↔native | one shared arithmetic expression (clamped-cone, meters), pinned by cross-engine tests; no reductions needed |
| Preset migration changes user-visible defaults | D-E8-6 records the user directive; descriptions disclose both operating points; golden anchor decoupled from the default |
| A consumer assumes origin.z = plate base | D-E8-1 makes any such assumption a defect to find and fix in-lane; slice/viz verified dynamic already |

## Appendix — plan-review disposition (2026-07-17, 2-lens Opus adversarial review)

Physics/contract lens: 3 BLOCKER, 5 MAJOR, 4 MINOR, 2 NOTE. Repo-integration lens: 1 BLOCKER,
3 MAJOR, 2 MINOR, 1 NOTE. All folded in Revision 1: B1 units → D-E8-4 (meters, one boundary
conversion); B2 solveFor predicate → D-E8-7 (budgeted α item); B3 exterior-wetting → D-E8-2
(mode restriction + refusal warning + recorded extension); B4/BLOCKER-1 persistence → D-E8-8
(full seam checklist, writer re-pointed to `plateSectionToOjson`); M1 gate rig → Gate α (pinned
inputs + ≤0.05 K); M2 1400 W contradiction → D-E8-6 (anchor decoupled from default); M3 cone
clamp → D-E8-4; M4 warning cardinality → D-E8-2/3; M2-repo goldens routing → Gate α (delegated +
buildInput + ownership entries); M3-repo provenance → D-E8-4; M4-repo preset carrier + test
rewrites → D-E8-6; MINORs (brace-init, sequencing, pre-placement guard) → D-E8-3/9, D-E8-2.
Verified-sound clauses retained as written (voxel-inject ≡ composite for axis-aligned slabs;
both preset footprints clear `IHS_PARTIAL_OVERLAP` with margin; absent⇒byte-identical; 1400 W
default is golden-safe; slice viewer untouched; zero-solver-changes promise holds).
