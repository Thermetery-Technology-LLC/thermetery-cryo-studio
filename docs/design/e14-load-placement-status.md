# E14 3-D Load Placement — status record

Kickoff: `docs/PLAN-E14-kickoff.md` (PROPOSED 2026-09-26, APPROVED 2026-09-26). Adoption gate =
merge of the stacked increments onto `feat/e14-load-placement`.

**This round shipped M0, M1, M2, M3, M5, Q1 and Q6** — engine + CLI + one GUI advisor. **M4
(component-shaped bodies) and M6 (click authoring) were NOT started** and every row below says so.

Integration branch `feat/e14-load-placement`, branched from `plan/e14-3d-load` at the A0 shared
contract `871191a`. Merge order: M3, M0, M1, M2, M5, Q1, Q6. NOT pushed — the lead does the final
review.

## How to read the Evidence column

Every entry is from a run on the **integrated branch**, in the build tree
`native/build/dev-linux-gcc` (preset `dev-linux-gcc`, CoolProp ON, `-Werror`, arm64/gcc 13.3 on the
DGX Spark), with `DISPLAY=:1 CRYO_VALIDATION_DIR=<repo>/validation`. Where a row is discharged by a
lane's own ctest assertions rather than by a number the integrator re-derived by hand, it says
`ctest <name> green` — that test ran and passed here, but the integrator did not independently
re-derive its pins. Rows the integrator DID re-derive carry the arithmetic.

### The two headline runs, verbatim

```
ctest --test-dir native/build/dev-linux-gcc -LE gpu
99% tests passed, 1 tests failed out of 175
Total Test time (real) = 999.65 sec
The following tests FAILED:
	189 - cryostudio::solver_thread (Failed)
```

```
DISPLAY=:1 ctest --test-dir native/build/dev-linux-gcc -L gpu
100% tests passed, 0 tests failed out of 14
Total Test time (real) =  38.34 sec
```

`cryostudio::solver_thread` is the **declared pre-existing arm64 CHF drift**, character-identical to
what all seven lanes reported independently:
`FAIL: app-path: realized NATIVE CHF ratios 105.73 % (jet-less) -> 54.47 % (jet)` /
`FAIL: app-path 1 mm: realized NATIVE CHF ratios 103.43 % (jet-less) -> 53.29 % (jet)`.
It links none of the files this epic touches. **No test was skipped in the gpu run** — all 14 Passed.

(175, not the plan's 197/198: this preset has glslang disabled, so the 27 `spirv_current::*` cases
report `Not Run (Disabled)` and drop out of the denominator. 202 registered, 27 disabled, 175 run.)

## Byte freeze — the epic's central claim, proved not asserted

| Check | State | Evidence |
|---|---|---|
| Operator untouched | **PASS** | `git diff --stat feat/e13-p2-loops-gui..HEAD -- native/libs/conduction/src/assemble.cpp native/libs/conduction/src/cg_cpu.cpp native/libs/conduction/shaders` ⇒ **EMPTY** (`\| wc -c` = **0 bytes**). The only conduction change in the epic is M2's additive `faces.{hpp,cpp}` (+84/−3), outside the frozen set. `git diff --stat ...-- src/engine` ⇒ EMPTY. |
| Canonical dump, E0 two dies | **PASS, byte-identical** | `plate-e13-two-dies-p1.design.json --plate-use-sample --run-plate --dump-plate-json`, 597,286 B. Pre-E14 tip `feat/e13-p2-loops-gui` (built in a scratch worktree) **and** integrated branch both `sha256 c4c1a152b4eb978a3660727eb006409b4358107be66d735ff45423e6ff65fe02`; `cmp` silent. Tmax 275.84 K, Rjc 0.1032 K/W, 259 iters on both. |
| Canonical dump, channels loop | **PASS, byte-identical** | `plate-e13-loop-2x1.design.json`, same flags, 717,030 B. Both sides `sha256 51cde12528cf4242e04500ff466803b6a2692e56941547351d6e73a2cb95a541`; `cmp` silent. Tmax 280.48 K, Rjc 0.0543 K/W, 78 iters on both. |
| 48-case web golden ledger | **NOT CLEARED ON THIS BOX — environment** | `npm run goldens:check` exits 1, `48 golden mismatch(es)`, and **every one of the 48 differs at exactly one field, `nodeMajor` (committed 24, actual 22)** — this box has only node v22.22.2. **Zero numeric fields differ anywhere; zero files were modified** (`git status` clean after the run). See the honesty note below — a node-24 box must re-run this before the PR. |

**Honesty note on the ledger.** Each lane argued the check outcome was A0's because `src/` was
byte-untouched in its worktree. **That argument does not survive integration**: M2 changes
`src/store/plateInput.ts` and Q1 changes `src/store/plateSlice.ts`, and
`scripts/generate-goldens.mjs` transitively loads `src/store/appStore.ts`, which imports
`createPlateSlice` from `./plateSlice` and re-exports from `./plateInput`. Both changed files are
therefore inside the generator's import graph. What clears the ledger here is the **empirical**
result instead — 48/48 mismatches at the `nodeMajor` provenance field alone, no numeric drift — which
directly covers the risk that Q1's store change moved a golden. The generator itself and its data
inputs are unchanged: `git diff --stat 871191a..HEAD -- src/engine scripts/ validation/ package.json
package-lock.json` ⇒ EMPTY.

## Decisions of record

| Item | State | Evidence |
|---|---|---|
| D-E14-1 regions land first; one epic, two lanes, M0..M6 | **done (M0–M3, M5 only)** | M0/M1/M2/M3/M5 + Q1/Q6 merged in that dependency order; M4 and M6 not started. |
| D-E14-2 M0 = the recorded D-E13-21, sequenced first | **done** | M0 merged second (after inert M3). The lane found a **FOURTH** breakage beyond D-E13-21's three — see the M0 section. |
| D-E14-3 regions are a partition of the body cell list | **done** | `plate::heat_region` green; 72 + 728 == 800 re-derived below. |
| D-E14-4 region power in absolute watts; Σ ≤ body power | **done** | `plate::heat_region` green (oversubscription refuses); `app::plate_loop_config` green for `powerScale` coherence. |
| D-E14-5 `findLoadedCellsOnFace` sibling; `findLoadedCells` frozen | **done** | New free function in `native/libs/conduction/src/faces.hpp`, purely additive; `cpu::conduction_golden` + `conduction::*` green. |
| D-E14-6 `HeatSourceRect::face{}` declared LAST | **done** | A0 contract used verbatim; `native/libs/core/include/cryo/types.hpp` carries no E14 change beyond M0's comment-only ledger block. |
| D-E14-7 ascending world-axis in-plane pair; bottom-bbox z datum | **done, with a live trap** | `plate::load_face` (vi) green (side-face datum stability with/without a body). M5 records the **pre/post-solve datum split** for side faces (`addedLayers·dx`) in `pick3d_model.hpp` — M6 must compensate. |
| D-E14-8 additive per-(cell,dir) load-face exclusion mask | **done** | RAM case re-derived below: +z wetted faces 3600 → 3600 while ±x drop 240 → 160. A per-cell flag would have dropped 40 top faces. |
| D-E14-9 no-warning placement pre-pass (warning order frozen) | **done** | `plate::load_face` asserts warning content AND order between an untagged run and an explicit-NegZ run. |
| D-E14-10 degenerate `-z` load unwets nothing extra | **done** | `plate::load_face` green; byte-freeze dumps above are the end-to-end proof. |
| D-E14-11 watts in, landedArea/fluxDensity out; `loadPlacements` block | **done, UNIFIED** | M1 (regions) and M2 (rects) resolved onto **one** parameter, one `PreparedPlate` member and one result block. Union verified live — see "Integration fixes". |
| D-E14-12 mesh bodies from assembly components, not a 2nd STL | **not started (M4)** | Out of this round by scope instruction. |
| D-E14-13 `rasterizeMeshInto` extraction (mesh-derived xyScale) | **done** | `plate::voxelize` green; extraction is character-identical to the inline loop it replaces (lane-verified by difflib, zero hunks). |
| D-E14-14 post-augment cap re-check, gated on E14 inputs | **not started (M4)** | The Q6 advisor *projects* the post-augment cap crossing (see Q6 row); the engine-side re-check is M4's. |
| D-E14-15 no `*_ENGINE_VERSION` bump; `(NO BUMP)` ledger entry | **done** | `types.hpp:267` carries the E14/M0 `(NO BUMP)` block. `NATIVE_ENGINE_VERSION` still `native-0.3.0`, `COUPLED_ENGINE_VERSION` still `coupled-0.9.0`. Only M0 wrote an entry, so no textual conflict arose. |
| D-E14-16 four eps conventions; each new consumer declares one | **partial** | Declared at each new consumer in M1/M2/M3. **Not independently audited by integration.** Q6 deliberately mirrors the engine's epsilon-free `ceil` (see Q6 row). |
| D-E14-17 `TbaseAvg`/`Rjc` frozen; drop-recovery fix scheduled M4 | **done (freeze); fix not started** | Byte-freeze dumps carry identical `TbaseAvg`/`Rjc`. Drop-recovery is M4. |
| D-E14-18 refusal set registered; retire per lane | **done for M0/M1/M2** | `warnings_registry_test` green; all emitted codes registered at their registered severity. M2 chose and gated a rule for where `LOAD_FACE_UNSUPPORTED` still fires (body-owned side faces). |
| D-E14-19 `-y`/`-z` mesh-import defaults all frozen | **done, and widened to a FOURTH door** | See the Q1 row — the plan enumerated three doors; a fourth (`--import-stl`) was found and fixed this round. |
| D-E14-20 web preserves the face key AND refuses to execute it | **done** | `npx vitest run src/store` ⇒ **Test Files 20 passed (20) / Tests 302 passed (302)**, including M2's 11 `faceLoadGuard` cases. `git diff --stat -- src/engine` EMPTY. |
| D-E14-21 determinism: fixed index order for every new cell set | **done** | `CRYO_HOST_THREADS=1` vs `=4` and a repeat run all byte-equal, `sha256 aa145b720f4206c4aa3e3e75fdf08daa4a9901bc82c2bdbe7db9d71785c215f7` (matches M1's independently-reported hash). `*::determinism_guard` (4 tests) green. |
| D-E14-22 additive `modules/voxelize` fixtures incl. a pedestal case | **done** | `voxelize-face-load-pedestal.json` added; `plate::voxelize` and `plate::load_face` green; the five pre-existing fixtures untouched. |
| D-E14-23 rects/bodies/regions deliberately not unified | **done** | Three kinds kept distinct; the single `loadPlacements` block reports `kind` per row (`"rect"` / `"region"`). |
| D-E14-24 voxel-size advisor with one-click apply | **done (Q6)** | See the Q6 row. |

## M0 — bodies under channels

| Item | State | Evidence |
|---|---|---|
| (i) 48 goldens + coupled/plate suites byte-identical | **PASS (native) / ledger see note** | Both canonical dumps byte-identical (hashes above). `coupled::coupled_golden`, `coupled::coupled_parallel`, `cpu::conduction_golden` green. Web ledger: the `nodeMajor` environment block above. |
| (ii) channelled plate + 1 body solves, `cellCount == 800` | **PASS (gate widened, honestly)** | `plate::source_body` green. **Deviation kept from the lane:** the plan's `relError < 1e-8` is unreachable on a coupled run (Qout is the EXTRACTED duty, gated at 1 %/channel and 0.05 K on the wall); realized **1.17667870256e-07**, pinned at 5e-7 with the reasoning written beside the constant. Not silently weakened. |
| (iii) body faces adiabatic under InternalChannels | **PASS** | `plate::source_body` green; negative control `kPreM0BodyAmbientFaces = 160` (exact) with `baseLayers = 0`, and 0 for both `wetted` and `exteriorUnwetted` with `args.addedLayers` passed. |
| (iv) `cellK` harmonic-mean faces to 1e-12 rel; absent ⇒ bitEqualF32 | **PASS** | `plate::source_body` green (`kMatingIdentityRelTol` realized 5.10e-08; `kLayerMeanTolK` realized 6.61e-07 K against the exact discrete analytic). Absent-half proved by the byte-identical dumps above. |
| (v) thread-count byte-replay 1 vs 4 | **PASS** | Section D below; byte-equal on the E14 demo dump. |
| (vi) no version bump; ledger entry present | **PASS** | `types.hpp:267` `(NO BUMP) E14/M0 SOURCE BODIES UNDER INTERNAL CHANNELS`. Versions unmoved. |
| **A FOURTH breakage, not in D-E13-21** | **FOUND AND FIXED by the lane** | The body augment extends the grid DOWNWARD, making the room air below the plate `VOID_OUTSIDE` and 6-adjacent to any port box with `min.z == 0` (every shipped sample port) — `resolvePorts`' leak scan fired `CHANNEL_PORT_LEAK` (critical) on a **perfectly sealed plate** and the whole coupled solve fell back to E0, making M0 a no-op. Fixed with a trailing defaulted `int64_t baseLayers = 0` on `resolvePorts`; `baseLayers = 0` reproduces the shipped scan verbatim. `plate::label` green. |
| Demo: two dies on a channelled plate | **PASS, re-derived** | See "Demo commands and realized numbers" §C1. |

## M1 — heat regions inside a source body

| Item | State | Evidence |
|---|---|---|
| (i) absent ⇒ byte-identical | **PASS** | `plate::heat_region` green; and the control run in §C2 (same fixture, `regions` stripped) reproduces the frozen two-dies baseline exactly: Tmax **275.8391334334542 K**, `loadPlacements` **absent**. |
| (ii) partition completeness 72 + 728 == 800 | **PASS** | `plate::heat_region` green (`==`, all three counts, 36 distinct columns, depthSpan 2). |
| (iii) power exactness + `relError < 1e-8` | **PASS on the die rig; non-regression on the reference rig** | Σ per-cell Neumann == 100.0 W to 1e-12; `appliedPower == 100.0` exactly. **Deviation kept:** on the reference two-die rig the SHIPPED UNIFORM baseline is already 4.79158413213554e-08, so 1e-8 never held there; re-derived in §C2 — with the region **3.508273962893327e-08**, i.e. *better* than the uniform baseline. |
| (iv) dimensionless ratio gate 2.000 ± 5e-4 rel | **PASS, far better than the plan dared** | `plate::heat_region` green; realized worst 4.6e-7 relative (the plan allowed 5e-4). Lateral flux cancels exactly when the FV equation is summed over a horizontal layer. Mating-layer-only span gate moved 1e-9 K → 1e-5 K because `PlateSimResult::T` is **f32 by contract** (1 ULP at 300 K ≈ 3.05e-5 K), so 1e-9 K is unreachable through the published field at any solver tolerance. |
| (v) uniform closed form to 5 mK; full-cover region ≤ 1e-9 K | **PASS (stronger)** | A region covering the whole body at 100 % of its power is **bitEqualF32** to the uniform field, not merely ≤ 1e-9 K. |
| (vi) landedArea 112.0/120.0 mm², `LOAD_FOOTPRINT_QUANTIZED` | **PASS, re-derived by hand** | §C2: 224 cells / depthSpan 2 ⇒ 112 columns × (1 mm)² = **1.12e-4 m²** vs authored 120.0 mm² ⇒ 6.67 % short ⇒ `LOAD_FOOTPRINT_QUANTIZED` fires ×1 (it did). `fluxDensity = 100/1.12e-4 = 892857.1428571428 W/m²` — matches the dump to the last digit. |
| (vii) junction payoff | **PASS, re-derived** | §C2: **275.8391334334542 K → 295.47102484353917 K, rise +19.6318914101 K**, bracketed strictly below the 325.64617 K shrunken-die bound. **Correction carried from the lane:** the plan's "49.1071 K interface drop" is NOT `SourceBodyResult::interfaceDrop` (conservation pins the body mean at 11.4583 K regardless of where inside the die the heat is made) — it is `q″_region·R″ = 892857.1428571428 × 55e-6 = 49.1071 K`, computable for the first time *because* of the new `fluxDensity` readout. Re-derived in §C2. |
| (viii) four refusals, exact multiset + text | **PASS** | `plate::heat_region` green. |
| (ix) design-file round trip, malformed ⇒ block absent | **PASS** | `app::app_state` green (`heatRegionRoundTrips`), `cryostudio::plate_cli_json` green. `plate_document_patch.cpp` needed no change (verified as a correct no-op). |
| (x) thread replay, GPU vs CPU ≤ 1e-3 K, in-process rerun | **PASS, re-run by integration** | Thread replay §D. GPU vs CPU on the die-region fixture, re-run here: **\|ΔTmax\| = 5.048197e-06 K**, **max per-cell \|ΔT\| = 9.155273e-05 K over 25,120 finite cells** (gate 1e-3 K), and the `loadPlacements` row is **identical** CPU vs GPU. |
| Demo: `plate-e14-die-region.design.json` through the CLI | **PASS** | §C2. |

## M2 — loads on any face

| Item | State | Evidence |
|---|---|---|
| (i) byte freeze with `face` absent; operator diff EMPTY | **PASS** | Operator diff **0 bytes** (byte-freeze table). Byte-identical canonical dumps. Byte identity is *structural*: nothing runs unless some rect carries a face other than absent-or-NegZ. |
| (ii) `dir = 4` order-equality on 4 fixtures + 5 jet-seam rects | **PASS** | `plate::voxelize`, `plate::jet_seam`, `plate::load_face` green. |
| (iii) ±X and ±Y mirror isotropy | **PASS (stronger than the gate)** | Worst mirror distance **0 f32 ULP (bit-exact)**; ±X Rjc relative gap 4.26e-16, ±Y 7.10e-16. **Deviation kept:** the plan's "≤ 1e-9 K over every finite cell" is not expressible in an f32 field; gated in ULPs on the published field and at 1e-9 relative on the f64 scalars. |
| (iv) ±Z closed form at the conduction layer ≤ 1e-6 K | **PASS** | Worst 8.41e-12 K over six rotations; all six bit-identical after the index permutation. |
| (v) masked-vs-unmasked delta realized and pinned (sign asserted) | **PASS, and physically louder than the plan said** | ΔTmax = **6.3007278874879376 K** (masked 330.425 K vs open 324.125 K) — ~24 % of the 25 K rise, in the conservative direction. The plan's prose estimates "about 1.3 %" (a per-face conductance figure); **a reader who takes 1.3 % as the answer will be surprised.** Only the sign is asserted as physics. |
| (vi) side-face datum stability with/without a body | **PASS** | `plate::load_face` green. This gate is the only thing standing between the one-line `addedLayers·dx` datum compensation in `faceLoadRect()` and a geometry bug no other test sees. |
| (vii) pedestal fixture: skyline landing, `LOAD_FACE_NON_PLANAR` | **PASS** | `voxelize-face-load-pedestal.json` (10×10×6, solidCount 432, solidHash 4bb11915); per-face landed sets order-equal and pinned `==`. |
| (viii) overhang ⇒ `LOAD_FOOTPRINT_QUANTIZED` | **PASS** | 8 cells, landedArea 8.0e-6 m² vs authored 1.6e-5 m², fluxDensity 1.25e7 W/m² — the 2× silent-clip hazard, now reported. |
| (ix) web round-trip + unexecutable guard; `src/engine` diff EMPTY | **PASS** | `npx vitest run src/store` ⇒ 20 files / **302 tests** passed. `git diff --stat -- src/engine` EMPTY. |
| (x) thread replay; GPU vs CPU ≤ 1e-3 K | **PARTIAL — thread half PASS, GPU half NOT RUN** | Thread replay green (§D). **The GPU-vs-CPU half on a +z case was never run, by M2 or by integration.** `plate::load_face` is a cpu-labelled ctest; adding a `gpu::` sibling is ~30 lines against the existing `plate_couple_gpu_parity` pattern. **Carried forward as the one outstanding M2 acceptance bullet.** |
| Demo: six-face dump with realized isotropy spread | **PASS** | §C3b. |
| **THE RAM CASE (owner's scope instruction)** | **PASS, re-derived** | §C3. |

## M3 — `rasterizeMeshInto` extraction

| Item | State | Evidence |
|---|---|---|
| (i) five voxelize fixtures bit-exact (incl. shifted origin, oversized) | **PASS** | `plate::voxelize` green; `expected.dx` now bit-checked alongside nx/ny/nz/origin (the shipped test did not check dx; additive). |
| (ii) differential vs `voxelize()`; solidCount 23,200 / 185,600 | **PASS** | `plate::voxelize` green, both pins asserted through the HELPER as well as through `voxelize()`. |
| (iii) two-mesh union `1000 + 64` | **PASS** | `plate::voxelize` green; plus a translation gate (the 4 mm box in a shared 24×10×10 grid occupies exactly the cells its own 4×4×4 grid does, translated) — the behavioural form of the D-E14-13 trap. |
| (iv) thread-count byte-replay on the two-mesh case | **PASS** | Replay partition reported by the child, not assumed: width=1 ⇒ blocks=1, width=4 ⇒ blocks=4 (18,200 columns clear the 16,384 `kColumnGrain`, so the thread gate is not vacuous). |
| (v) `conduction`/`core` diff EMPTY | **PASS for M3's own diff** | M3's three-file diff touches only `native/libs/plate`. (At integration `native/libs/conduction` is non-empty — that is M2's additive `faces.{hpp,cpp}`, not M3.) |
| Demo: five-fixture rerun + two-box union | **PASS** | `plate::voxelize` green in the integrated tree. |
| **Inertness** | **PASS** | The extracted body is character-identical to the inline loop it replaces (lane-verified: difflib reports zero hunks after removing only the now-parameter `solid` declaration). |

## M4 — mesh-backed bodies from assembly components

| Item | State | Evidence |
|---|---|---|
| (i)–(viii) and the Demo | **NOT STARTED — out of this round** | Explicit scope instruction: M4 is not in this round and was not begun. M3 prepared the ground (`rasterizeMeshInto` with mesh-derived `xyScale`/`denomEps`, documented at the definition); M1's partition already takes an arbitrary cell list, so a component body's non-box cell set works unchanged. |

## M5 — pre-solve 3-D pick infrastructure

| Item | State | Evidence |
|---|---|---|
| (i) `pickVoxelFace` 294 analytic assertions, bit-stable | **PASS** | `cryostudio::render3d` green; entered face, hit cell and `pickVoxelFace(...).cell == pickVoxelRay(...)` all `==` analytic on 294/294 probes; entry parameter t == 5.0 to 1e-12. |
| (ii) slab-entry face; ray-starts-inside sentinel | **PASS** | Ray from inside the AABB ⇒ cell 171, dir −1, t == 0.0 exactly; +x slab entry ⇒ dir 1. |
| (iii) ray-triangle vs `sourceBodyBoxMesh` to 1e-12; grazing ⇒ miss | **PASS** | `cryostudio::pick3d_model` green. **Deviation kept:** the 1e-12 pin is against the **f32-rounded** face plane (`stl.hpp`'s single-rounding pin), not the authored decimal — pinning `0.01` would be off by ~2.2e-10 and fabricated. Grazing ray at 89.9° returns MISS. |
| (iv) `bodyIndex` absent ⇒ pixel probes byte-unchanged | **PASS** | `cryostudio::render3d` green (`testBodyIndexIsInert`). |
| (v) picker disabled under `cutoff3d >= 0`, pinned string | **PASS** | `cryostudio::pick3d_model` green; refusal string byte-pinned. **Scoped deliberately:** only the NEW face/owner readout is disabled under a cutoff; the SHIPPED post-solve temperature tooltip keeps running exactly as today (disabling it would be a silent feature removal). |
| (vi) plate-local readback to 1e-9, agrees with the 2-D editor | **PASS** | u/v == (world − datum)·1e3 to 1e-9 mm on +z, −z and a −x side face; agreement with the 2-D editor discharged by pinning that both paths run `cryo::app::fmtMm` over the SAME plate-local metre offset. |
| (vii) measured hover cost < 4 ms on the largest assembly | **PASS** | 64-ray sweep over `validation/meshes/cpu-evap.stl` (5,934 triangles, pinned `==`): median **0.0165 ms/pick** = 242× under budget; worst observed 0.0527 ms = 76× under. **The 4 ms budget is the assertion; the realized value is recorded, not asserted** (the box is shared, and five runs already spread 3.3×). Conclusion: brute force stands, M6 needs no BVH. |
| (viii) `cryostudio::determinism_guard` green | **PASS** | Green in the M5 gate and in the full battery. |
| Demo: hover any pre-solve face and read back coordinates | **PARTIAL — headless only** | The full pre-solve path is exercised end-to-end headlessly and the readout strings are byte-pinned. **No interactive GUI walkthrough was performed** (no mouse-driven screenshot). Carried forward. |
| **Camera question the lane was asked** | **ANSWERED: no bridge needed** | Plate Lab (`cryostudio::OrbitCamera`, z-up, pixel input) and Workshop (`cryo::app::workshop::WorkshopCamera`, +Y-up, NDC, proxy hit targets) do NOT share a camera type and none was built. Plate Lab already had `cursorRay`. Bridging would have meant converting a z-up matrix camera into a +Y-up pose camera to reach a picker that cannot test triangles — strictly worse than 40 lines of Möller–Trumbore. |

## M6 — region and face authoring in the 3-D preview

| Item | State | Evidence |
|---|---|---|
| (i)–(viii) and the Demo | **NOT STARTED — out of this round** | Explicit scope instruction. M5 hands M6, ready and gated: `cursorRay`, `makeCadPreviewCamera`, `pickVoxelFace`, `pickCadSurfaces`, `cadPickOwner` / `CadPlan::sourceBodyFirst` / `CadSurfaceRef::bodyIndex`, `loadFaceInPlaneAxes`, `cadPickReadout` / `voxelPickReadout`. **Two hazards recorded in `pick3d_model.hpp`:** the pre/post-solve side-face datum split (`addedLayers·dx`), and `cadPreviewBounds` not being the datum. **One contract wart:** `LoadPlacementResult::key` for a region is the bare region id, so two bodies with a region called "hot" collide in a keyed lookup — M6 must qualify it or take a minimal contract amendment. M0 also left M6 a **4-arm** `sourceBodyModeNote`, not 5. |

## Q1 — unify the STL/CAD import default on `-y` (D-E14-19)

| Item | State | Evidence |
|---|---|---|
| Native GUI panel door | **already correct, untouched** | `geometry_panel.cpp:71` verified untouched and already `NegY`. |
| Legacy CLI `--mesh` door | **done** | §C4: a design with an explicit `-z` block ⇒ 60×50 field slice at z=10 (Tmax 261.50 K, Rjc 0.1005 K/W); the otherwise byte-identical design with **no** `meshImport` block ⇒ 60×20 slice at z=25 (Tmax 261.68 K, Rjc 0.1026 K/W). The `-y` rotation swaps the 50 mm and 20 mm extents — the grid shows it. `cryostudio::legacy_plate_cli` + `legacy_plate_cli_e1` green. |
| Web store door | **done, via a reasoned deviation from the plan's line citation** | The plan named `plateMeshState.ts:81` (`defaultMeshImportSettings()`); that function is shared by **three** roles — fresh import, `sanitizeMeshImport`'s malformed-block fallback, and `replacePlateMesh`'s non-import reset. Changing it would have flipped the latter two, contradicting the plan's own "struct default stays NegZ" non-goal. The override was applied one layer up in `plateSlice.ts`'s `importPlateMesh` action instead, **mirroring the C++ precedent** (`AppState::importPlateMesh` resets to the struct identity internally; `geometry_panel.cpp:71` applies `-y` at the call site). `plateMeshState.ts` untouched. `npx vitest run src/store` ⇒ 302 passed. |
| **FOURTH door — `--import-stl` (`plate_import.cpp`)** | **FOUND BY Q1, FIXED BY INTEGRATION** | `importStlIntoApp` backs `--import-stl` for `plate_e2e_cli`, `transient_cli` and `window_staging`; the plan's enumeration missed it and it still landed the struct identity `-z`. Fixed the same gated way (keepSettings computed before the call, `NegY` only on a fresh landing), mirroring `geometry_panel.cpp:59-73`. **A/B proof in §C4b.** New pins in `cryostudio::window_staging`. |
| Struct/identity default unmoved | **PASS** | `MeshImportSettings{}.loadFace == LoadFace::NegZ` asserted in `cryostudio::window_staging`. |
| Existing e2e gates unaffected | **PASS, and not by luck** | `cryostudio::plate_e2e_import` uses `cpu-evap-import.design.json`, whose `meshName` "cpu-evap.stl" matches the imported file and which stores an explicit `meshImport` — so it takes the keepSettings arm. Verified in §C4b: derived bbox **66.0 × 66.0 × 79.0 mm before and after**. **No fixture was re-baselined.** |

## Q6 — the voxel-size advisor (D-E14-24)

| Item | State | Evidence |
|---|---|---|
| Pure `recommendVoxelSize` in `cryo_app`, ImGui-free, own ctest | **PASS** | `app::voxel_advisor` green. |
| Offer card in the Plate sim panel, one-click apply + dismiss | **PASS (model-level)** | `cryostudio::plate_panel_model` green with the GUI strings byte-pinned; `cryostudio::plate_lab_view_model` green. |
| Recommendation + cell/memory consequence | **PASS, re-derived** | §C5. On the shipped die-region fixture the advisor is correctly **silent** (recommendedDx 1 mm == authored 1 mm). On the same design with the region shrunk to 0.5 mm: recommendedDx **0.25 mm**, limiting feature named as `heat region "gpu-1.hot" in source body "gpu-1"`, projected **2,304,000 total / 1,966,080 solid** cells, **140.625 MB @ 64 B/cell**, crossing the **Solid** cap by **1,366,080** cells while the total cap (2,500,000) stays clear. Arithmetic re-derived in §C5. |
| Names the cap, not just the voxel size | **PASS — reproduces the plan's own risk number independently** | The advisor says *Solid* cap, exactly as the plan's risk section predicted. |
| IHS three-added-layers quirk | **DELIBERATE, pinned** | `augmentGridForIhs` uses a plain `ceil(t/dx)` with no epsilon, so 0.9/0.45 = 2.0000000000000004 ⇒ 3 layers. Q6 **mirrors the engine rather than adding an epsilon the engine does not have** — a projection that disagreed with the solve would be worse. |
| `floorToTwoSigFigs` exactness | **PASS** | Reconstructs through an exact power of ten (45/1e5, not 45·pow(10,−5)); the first `pow()` implementation was one ULP off for 0.00045 and 0.00061, which would make the applied value stop comparing equal to the number the card printed. Bit-compared in the test. |
| Interactive GUI walkthrough | **NOT DONE** | Smoke-launched only (12 s under `DISPLAY=:1`, no crash). Every card transition is covered by the model ctest, but the recorded walkthrough (the E13/P2 precedent) still needs doing. Carried forward. |
| Narrow-layout button wrap | **KNOWN GAP** | The card uses two `ImGui::SmallButton` calls without the E5β wrap-aware measurement; at 340·uiScale a long pair ("Use 0.35 mm" + "Keep 0.125 mm") could clip. Carried forward. |

## Integration fixes made by the integrator

| # | File:line | Why |
|---|---|---|
| 1 | `native/libs/plate/src/simulate.cpp` — the three coupled `finalizeResult` sites (single-phase ≈340, supercritical ≈400, two-phase E1 ≈456) | **M0 × M1 composition defect, invisible to both lanes.** M1 wired `loadPlacements` to the plain-E0 site only, on the then-true reasoning "regions live on bodies, which every other mode refuses" — M0 lifted exactly that refusal. Reproduced before fixing: a region on a body under channels solved (`ok=1`, Tmax 315.11 K) with `channels` and `sourceBodies` present but **`loadPlacements` silently absent**. After: same Tmax, block present, carrying M1's pinned dx=1 mm footprint (224 cells, 1.12e-4 m², 892857.1428571428 W/m², depth 2). Readout-only; empty ⇒ nullptr ⇒ absent, so the byte freeze is untouched. Commit `63b611e`. |
| 2 | `native/libs/plate/src/simulate_prep.hpp` — `PreparedPlate` | **Silent double-merge that would not compile.** M1 and M2 each appended a `std::vector<cryo::LoadPlacementResult> loadPlacements;` member at a different offset, so the textual merge kept **both**. Collapsed to one, and documented the emission ORDER the merged code actually implements (M1 had left this open): **rect rows first in source order, then region rows** per body then per region in input order. |
| 3 | `native/libs/plate/src/simulate_prep.hpp` — `finalizeResult` body | **Silent double-merge, dead store.** Both lanes added the same `if (loadPlacements != nullptr && !loadPlacements->empty()) r.loadPlacements = *loadPlacements;` line at different offsets. Kept the one grouped with the other present-IFF decorations; removed the second rather than leaving it. |
| 4 | `native/apps/cryostudio/plate_import.cpp` | The **fourth import door** (see Q1 row). Commit `32b6257`. |
| 5 | `native/apps/cryostudio/tests/window_staging_test.cpp` | Three pins for the fourth door: struct default still `-z`; fresh landing ⇒ `-y`; re-import keeps a saved `+z`. |

**The one known collision, as resolved.** `simprep::finalizeResult`'s trailing defaulted
`const std::vector<cryo::LoadPlacementResult>* loadPlacements` — the SAME parameter from both lanes.
Kept one. Adopted M2's hoisted `placements` local over M1's three inline copies of the same ternary
(one expression, six call sites). Every call site takes the union: the three coupled arms keep M0's
`&prep.bodyTracks` **and** gain `placements`; the plain-E0 site keeps both; bath/flooded/transient
take `placements` unchanged. In `plate_cli_json.cpp` both sides emitted the identical seven keys in
identical order — kept M2's explicit `nlohmann::json{...}` form (unambiguous against the
init-list object/array reading) with the comments merged. **No test was deleted to resolve anything.**

Union verified live, not assumed: a design carrying **both** a `+x` face load and a heat region emits
**both** rows in one block, in the documented order — `rect side-posx 120 cells` (M2's pinned ±x
count) then `region gpu-1.hot 224 cells` (M1's pinned dx=1 mm count).

## Not verified / carried forward

| Item | Why |
|---|---|
| `npm run goldens:check` clean exit 0 | Needs a **node-24** box. On this machine (node v22.22.2) all 48 cases differ at the `nodeMajor` provenance field alone, zero numeric drift, zero files modified. Note that the lanes' "src/ is untouched" argument no longer holds at integration — see the honesty note above. |
| M2 (x) second half: GPU vs CPU ≤ 1e-3 K on a **+z face load** | Never run, by M2 or by integration. `plate::load_face` is cpu-labelled. ~30 lines against the `plate_couple_gpu_parity` pattern. **The one outstanding acceptance bullet in this round.** |
| M5 demo: interactive hover walkthrough | Headless coverage only; no mouse-driven walkthrough or screenshot. |
| Q6 demo: interactive card walkthrough | Smoke launch only (12 s, no crash). |
| Supercritical-specific body test | The E7ζ orchestrator got the identical edits and `plate::supercritical_unit` passes, but nothing exercises a body under a **supercritical** run. |
| GPU-backend body+channels parity | Not run; not in M0's acceptance. |
| LOOP-STATION refusal for bodies+channels | `libs/coupled/src/plate_loop.cpp` still emits `LOOP_STATION_UNSUPPORTED` for bodies-with-channels, now **inconsistent with the single-plate path** M0 just enabled. Left green and untouched (out of M0's stated gate). `plate_loop_config.cpp` already scales `body.power` per station, so the plumbing exists — this should be lifted next. |
| D-E14-16 eps-convention audit | Declared per consumer by the lanes; not independently audited by integration. |
| Q1 fixture unit mismatch (observation, not a defect) | `native/tests/fixtures/modules/legacy_cli/box-plate.stl` is authored in **metres** (0.060 × 0.050 × 0.020) because the legacy CLI `--mesh` path does not rescale, while `importStlIntoApp` unconditionally applies `scaleMesh(1e-3)`. So that fixture cannot double as an `--import-stl` demo — it collapses sub-voxel to `NO_SOLID_VOXELS`. **Pre-existing and unrelated to the loadFace default**: reproduced identically on the Q1 lane binary without the fourth-door fix. |
| Plan prose vs M2 (v) | The plan estimates the wetting effect at "about 1.3 %" (a per-face conductance figure); the realized whole-plate Tmax response is **6.30 K**, ~24 % of the junction rise. Somebody should decide whether the prose wants updating. |

## Demo commands and realized numbers

All run from the repo root with
`export DISPLAY=:1 CRYO_VALIDATION_DIR=$PWD/validation` and
`BIN=native/build/dev-linux-gcc/apps/cryostudio/cryostudio`.

### C1 — M0: two dies on a CHANNELLED plate

```
$BIN --open native/tests/fixtures/plate-e14-m0-dies-channels.design.json \
     --plate-use-sample --run-plate --dump-plate-json m0-dies-channels.json
```

`ok=1`, **Tmax 296.11581058340755 K**, **Rjc 0.20631560557263953 K/W**, **72 CG iters**,
**warnings EMPTY**, channels `converged=true` in **6 outer iterations**, duty **200.00146468926292 W**,
totalDP **354.1106505751032 Pa**, `energyBalance.relError` **7.32344631458659e-06**.
Per body: `gpu-0` 960 cells, Tpeak 288.46316535049476 K, R″ 17.5, interfaceDrop 3.645835360734895 K;
`gpu-1` 960 cells, Tpeak 296.11581058340755 K, R″ 55.0, interfaceDrop 11.45835867902313 K. Both
`p1-in-matrix`. `loadPlacements` **absent** (no regions on this fixture) — present-IFF holds.

**Hand check (mating-plane identity `interfaceDrop == q″·R″`):** body 16 × 30 mm = 4.8e-4 m², 100 W
⇒ q″ = 208333.3333333333 W/m². `gpu-0`: 208333.33 × 17.5e-6 = **3.6458333333 K** vs realized
3.6458353607 K, **Δ = 2.03e-6 K**. `gpu-1`: 208333.33 × 55e-6 = **11.4583333333 K** vs realized
11.4583586790 K, **Δ = 2.54e-5 K** (f32 result-field quantization; 1 ULP at 300 K ≈ 3.05e-5 K).

### C2 — M1: the die-region fixture, with and without the region

```
# control: same fixture with `regions` stripped
$BIN --open die-NOregion.design.json --plate-use-sample --run-plate --dump-plate-json m1-noregion.json
# the shipped fixture
$BIN --open native/tests/fixtures/plate-e14-die-region.design.json \
     --plate-use-sample --run-plate --dump-plate-json m1-region.json
```

| | WITHOUT region | WITH region |
|---|---|---|
| Tmax | 275.8391334334542 K | **295.47102484353917 K** |
| Rjc | 0.10318827470201455 | 0.10450765994669836 |
| iterations | 259 | 265 |
| `energyBalance.relError` | 4.79158413213554e-08 | **3.508273962893327e-08** (better) |
| `gpu-1` interfaceDrop | 11.458338062416042 K | 11.458336461830504 K |
| `loadPlacements` | **absent** | 1 row, `kind "region"` |

**THE RISE: +19.6318914101 K.** Row: `key "gpu-1.hot"`, `appliedPower 100.0`, `cellCount 224`,
`landedArea 0.000112`, `fluxDensity 892857.1428571428`, `depthSpanCells 2`. One
`LOAD_FOOTPRINT_QUANTIZED` warning.

**Hand checks.** 224 cells / depthSpan 2 ⇒ 112 columns × (1 mm)² = **1.12e-4 m²** ✓ dump. Authored
8 × 15 = 120.0 mm² ⇒ landed 112.0 mm² ⇒ **6.67 % short**, > 5 % ⇒ the warning must fire, and it did.
`fluxDensity = 100/1.12e-4 = 892857.1428571428 W/m²` ✓ dump to the last digit. Shrunken-die
emulation `q″·R″ = 892857.1428571428 × 55e-6 = 49.1071 K` ✓ the plan's number, in its correct form.
**Conservation:** the body-mean interfaceDrop moves by only **1.601e-06 K** — all 100 W still crosses
the same 480 mating faces, so the unweighted mean is pinned by construction regardless of where
inside the die the heat is made. Rise bracketed strictly below the 325.64617 K shrunken-die bound.

### C3 — M2: THE RAM CASE (bar cooled on +z, 40 W NegX + 40 W PosX simultaneously)

```
native/build/dev-linux-gcc/libs/plate/plate_load_face_test
```

```
REALIZED (xii) +z wetted faces bare=3600 loaded=3600; -x 240->160, +x 240->160
REALIZED (xii) worst mirror_x ULP = 0
```

**The +z wetted-face count is UNCHANGED by the side loads — 3600 both ways — and the +z wetted CELL
SET is identical, not merely its size.**

**Hand check.** 120 × 30 × 8 mm bar at dx = 1 mm. Top face 120 × 30 = **3600** faces ✓ unchanged.
Each side face is 30 × 8 = 240; each rect is 20 mm (y) × 4 mm (z) = 80 faces ⇒ 240 − 80 = **160** ✓
on both sides. `appliedPower == 80.0`, `relError < 1e-8`, exactly two placement rows, mirror_x
symmetry **0 f32 ULP**. The rects sit at z 4–8 mm so their cells DO own a top face — **a per-cell
mask (rather than per-(cell,dir)) would drop 40 of the 3600 and this gate would catch it.**

### C3b — M2: six faces in one solve

```
$BIN --open native/tests/fixtures/plate-e14-six-faces.design.json --plate-use-sample \
     --run-plate --check-input-vs-lower --dump-plate-json union-sixfaces.json
```

`check-input-vs-lower = MATCH`, `ok=1`, Tmax 313.00 K, Rjc 0.0650 K/W, 224 iters. Six rows:
`ic-negx / ic-posx / ic-negy / ic-posy` 120 cells each, `die-negz / die-posz` 400 cells each.

### C3c — the M1×M2 union (both kinds in one block)

```
$BIN --open probe-union.design.json --plate-use-sample --run-plate --dump-plate-json probe-union.json
```

(die-region fixture + one `+x` face load.) `ok=1`, Tmax 297.08 K. Rows, in the documented order:
`("rect","side-posx",120)` then `("region","gpu-1.hot",224)`.

### C4 — Q1: legacy CLI import default

```
$BIN --plate-legacy-cli --open native/tests/fixtures/modules/legacy_cli/fresh-import-identity.design.json \
     --mesh native/tests/fixtures/modules/legacy_cli/box-plate.stl --dump-field q1-identity.bmp
$BIN --plate-legacy-cli --open native/tests/fixtures/modules/legacy_cli/fresh-import-no-meshimport.design.json \
     --mesh native/tests/fixtures/modules/legacy_cli/box-plate.stl --dump-field q1-fresh.bmp
```

Explicit `-z` block ⇒ `dumped 60x50 field slice z=10` (Tmax 261.50 K, Rjc 0.1005 K/W).
No `meshImport` block (FRESH) ⇒ `dumped 60x20 field slice z=25` (Tmax 261.68 K, Rjc 0.1026 K/W).
The `-y` rotation swaps the 50 mm and 20 mm extents; the slice index moves from mid-20 to mid-50.

### C4b — Q1: the FOURTH door (`--import-stl`), A/B against the pre-fix binary

```
$BIN --open <design> --import-stl validation/meshes/cpu-evap.stl --check-plate-mesh "1x1x1,1"
```

(`--check-plate-mesh` is given a deliberately wrong value so the app prints the **realized** bbox.)

| design | PRE-fix (Q1 lane binary) | POST-fix (integrated) |
|---|---|---|
| A: `cpu-evap-import.design.json` — saved explicit `meshImport`, matching `meshName` (keepSettings arm) | 66.0 × 66.0 × 79.0 mm | **66.0 × 66.0 × 79.0 mm — UNCHANGED** |
| B: same design with `meshImport` removed and `meshName` made non-matching (FRESH landing) | 110.0 × 139.0 × 90.0 mm (raw envelope, `-z` identity) | **110.0 × 90.0 × 139.0 mm (`-y` rotated)** |

**Hand check:** the `-y` rotation swaps the y and z extents, 139 ↔ 90 — and it fires **only** on the
fresh landing. Case A is the one `cryostudio::plate_e2e_import` asserts (66×66×79) and it does not move.

### C5 — Q6: the voxel-size advisor

Driven through a throwaway harness that loads a design, lowers it with `AppState::plateInput()` and
calls `cryo::app::recommendVoxelSize(input, plate.meshBounds)` — the same call the panel makes.

On the shipped `plate-e14-die-region.design.json` (voxelSize 1 mm): `hasRecommendation` **false** —
recommendedDx 1 mm == authored, limiting feature `source body "gpu-0"`, 2 mm across (height). The
card correctly stays silent.

On the same design with the region shrunk to **0.5 mm** across:

```
hasRecommendation : true (card fires)
recommendedDx     : 0.00025 m (0.25 mm)
limitingFeature   : heat region "gpu-1.hot" in source body "gpu-1"
reason            : The smallest authored feature is heat region "gpu-1.hot" in source body
                    "gpu-1", 0.5 mm across (width); two voxels through it needs 0.25 mm or finer.
projectedTotalCells: 2304000     projectedSolidCells: 1966080
memory @64 B/cell : 140.625 MB
exceedsCaps       : true (capToRaise Solid)
totalCellsOverCap : 0            solidCellsOverCap : 1366080
activeTotalCap    : 2500000      activeSolidCap    : 600000
```

**Hand check.** 0.5 mm feature, two voxels through it ⇒ 0.25 mm, quantized down to 2 sig figs ⇒
**0.00025 m** ✓. Memory 2,304,000 × 64 B = 147,456,000 B = **140.625 MB** ✓. `totalCellsOverCap =
max(0, 2,304,000 − 2,500,000) = 0` ✓. `solidCellsOverCap = 1,966,080 − 600,000 = 1,366,080` ✓.
**The SOLID cap binds first while the total cap is still clear** — the offer names the cap, not the
voxel size the user was reaching for, exactly as the plan's risk section predicted.

### C6 — web

```
npx vitest run src/store
Test Files  20 passed (20)
      Tests  302 passed (302)
```

### D — determinism on an E14 demo dump

```
CRYO_HOST_THREADS=1 $BIN --open native/tests/fixtures/plate-e14-die-region.design.json \
    --plate-use-sample --run-plate --dump-plate-json det-t1.json
CRYO_HOST_THREADS=4 ... det-t4.json          # thread-count replay
CRYO_HOST_THREADS=4 ... det-t4b.json         # repeat run
cmp det-t1.json det-t4.json && cmp det-t4.json det-t4b.json
```

All three **byte-equal**, `sha256 aa145b720f4206c4aa3e3e75fdf08daa4a9901bc82c2bdbe7db9d71785c215f7`
— which matches the M1 lane's independently-reported thread-replay hash exactly, so the integration
preserved M1's bytes.

### GPU vs CPU on the E14 region demo

```
$BIN --open native/tests/fixtures/plate-e14-die-region.design.json --plate-use-sample \
     --run-plate --plate-backend gpu --dump-plate-json m1-gpu.json
```

CPU Tmax 295.47102484353917 K vs GPU 295.47101979534182 K ⇒ **|ΔTmax| = 5.048197e-06 K**;
**max per-cell |ΔT| = 9.155273e-05 K over 25,120 finite cells** (gate 1e-3 K); the `loadPlacements`
row is **identical** on both backends.

## Owner confirmations

| Item | State | Evidence |
|---|---|---|
| Q1 `-y` reading + log the native/web/CLI default divergence as a bug | **done, and widened** | Answer 1 implemented across **four** doors (the plan named three). The divergence is no longer a bug to log — it is closed for every door that loads an STL. |
| Q2 outline fidelity (M4) vs stack fidelity (follow-on epic) | **deferred with M4** | M4 not started this round. |
| Q3 region power in watts | **done** | D-E14-4; oversubscription refuses (`plate::heat_region`). |
| Q4 no separate 2-D face-patch region kind | **done** | A one-layer region IS the face patch; no second kind added. |
| Q5 M0 inside E14 | **done** | M0 merged; two dies on a channelled cold plate demoed in §C1. |
| Q6 smallest die feature the product must resolve | **tooling done; the TARGET NUMBER is still unset** | The advisor makes the cost of any target computable (§C5), but the owner has not stated the target resolution the product must hit. Still open. |
| Q7 modal placement tool vs modifier-key gesture | **deferred with M6** | M6 not started; M5 confirms the modal toggle stays the right call (no Workshop interaction state machine is inherited). |
