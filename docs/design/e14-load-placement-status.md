# E14 3-D Load Placement — status record

Kickoff: `docs/PLAN-E14-kickoff.md` (PROPOSED 2026-09-26, APPROVED 2026-09-26). Adoption gate =
merge of the stacked increments onto `feat/e14-load-placement`.

**PR #71 shipped M0, M1, M2, M3, M5, Q1 and Q6** — engine + CLI + one GUI advisor. PR #72
integrated that partial E14 delivery with CPU optimization; it did not complete E14.
The original integration records below predate the M4/M6 completion work. **Draft PR #74 adds M4
and M6**; its two dated sections follow (2026-10-17 as delivered, 2026-10-28 after the audit).

## M4/M6 completion — 2026-10-17

The owner's request to finish E14 adopts the remaining work on `feat/e14-completion`, based on
merged main `88a03547`. The existing decisions already specify component-outline fidelity and
the modal placement gesture; no additional owner choice is needed. Q6's accepted outcome is the
voxel-size advisor, not a mandatory target-resolution number.

M4 resolves the original imported component index, preserving hidden slots and the assembly's
world transform. Tagged triangles leave the plate mesh and become a separate source mask on the
same voxel lattice. Region depth is measured downward from the component's CAD top; six-neighbour
interfaces support stepped mating surfaces and recover the reported drop using each face's
materials. Exterior body faces stay adiabatic. Region/component inputs re-check both grid caps
after augmentation. Legacy box-only inputs retain their existing placement and cap behavior.

M6 adds modal Place region / Place load tools, typed region and face fields, component selection,
overlays, and per-placement result rows. The editor uses the plate-only datum before and after a
solve. A face load is checked against the engine's first-solid walk before it is committed, so
clicking behind an overhang produces an explanation instead of charging another surface.

Recorded implementation boundary: component shapes can extend above and below the plate and
mate on any voxel face, but must remain within its XY lattice. Lateral protrusion is explicitly
refused with `SOURCE_BODY_COMPONENT_OUTSIDE_GRID`; it is never silently clipped. Extending XY
would require translating every plate-local load and channel datum and is not included here.
STEP import, adaptive grids, per-region materials, and transient source bodies remain the
kickoff's non-goals.

Reproducible integration example: open `native/tests/fixtures/plate-e14-component-authoring.design.json`
and import the adjacent `plate-e14-component-assembly.stl`. Component 1 is a silicon source body
with a 60 W hot region inside its 100 W body budget; a separate +z plate load supplies 30 W.
The design uses the saved -z import transform; fresh imports retain their existing -y default.

Independent review found and fixed app/CLI component-bound differences, incorrect STL example
units, a false underside-load overlap under an upper component, and false channel-port leaks
through the extra air layers above the plate. All three channel phases now receive the original
plate's upper bound, while the component-absent path retains its previous behavior. Recessed and
stepped face overlays now follow the engine's realized surface instead of a bounding plane.
The advisor includes both extension directions from the rounded voxel lattice.

Acceptance clarification: the kickoff's `TpeakRegion` wording names the temperature measured
over the selected region cells in M4's test. It is not a new serialized result member in the
D-E14-11 schema. The implementation keeps that schema and the existing region-result bytes;
the test reads the selected published field and pins the hotspot rise above 50 K.

The new assembly CLI example solves with 800 component cells, a 60 W region on 100 cells,
and a 30 W plate load on 100 cells. Total applied power is 130 W. CPU runs with 1 and 64
threads produce byte-identical canonical dumps (SHA-256
`41236353bbd95412e35365177f289e3e5cc0374f5188bae0983d12b5dcdaa0e4`). CPU/GPU placement rows
match; the worst field difference is `6.10351563 \times 10^{-5}\ \text{K}` over 29,600 finite
cells, below the `10^{-3}\ \text{K}` gate. The advisory correctly reports 100 removed wetted
faces and 0.0001 square metres.

M4 regressions pin the flush 800-cell/400-contact analytic-box match; stepped six-face
contacts; and a 600-cell L-shaped source with a 32-cell region. The peak in those same 32
published-field cells rises from 309.496032715 K to 364.393981934 K, a 54.8979492188 K increase.
The two-material stepped solve recovers the expected 10 K interface drop within
`10^{-9}\ \text{K}`. Bottom, top and stepped component GPU comparisons have zero published-field
difference on the RTX 5080. The editor test covers 294 rays on the actual generated sample plate,
294 box rays, and recessed/stepped overlays; the original hover gate remains in force.

Final Windows gates use the Threadripper 3970X (32 cores / 64 threads), 32 GB RAM, RTX 5080,
GCC 16.1, Node 24.17.0 and the full Release preset with CoolProp, Vulkan and strict FP enabled.
The complete native build passes. All **209/209 non-GPU CTests pass**, with no failures or
skips (203.24 seconds), including the 27 shader byte checks and the new assembly input gate.
The GPU battery passes **15/16** tests: the new component and existing face-load comparisons pass,
but `gpu::plate_couple_parity` fails its 0.5 mm same-device byte-replay assertion. One targeted
candidate replay fails the same assertion; all CPU/GPU tolerances and timing checks pass in both
runs. One control using the untouched #70 binary at `4b9a45e` passes. A fresh clean build of the
exact PR #72 base, `88a03547`, fails the same sole assertion; compiler, Release options and shader
hashes match the candidate. This reproduces the failure without the E14 patch, but does not
establish its cause. The initial failures are retained and the gate and its tolerance are unchanged.
The full `npm run gates:web` exits zero: TypeScript and lint pass, **2,038/2,038 tests across
132 files pass**, and **all 48 golden fixtures match**. Vitest takes 1,338.43 seconds; the complete
web battery takes about 28 minutes. Package manifests, lockfile, web source and golden fixtures
remain unchanged. Evidence logs are retained locally under `cryo-multicore-audit/e14-completion`,
including `web-full-gates.log`, `gpu-main72-control.log` and its build and shader provenance.

Interactive acceptance remains open: the required DGX Spark walkthrough has not been performed
on this Windows host. The built app launches, but both screenshot attempts fail with
`IGraphicsCaptureItemInterop.CreateForMonitor: Class not registered (0x80040154)`, and accessibility
exposes only window controls. No mouse placement or visual layout result is claimed. The committed
assembly fixture and automated authoring/solver checks are reproducible substitutes for debugging,
not a claim that this manual gate passed. M4/M6 implementation is delivered for review; complete
epic acceptance still requires that walkthrough and review of the lateral-protrusion boundary.

Editor previews and advisor results are cached by input identity; passive previews enforce
allocation/conversion bounds, include the meshed IHS, and hide unresolved component regions.
Face authoring preserves the actual picked depth when validating snapped drag endpoints.
CPU thread budgets, fixed-block reductions, backend ownership and retained conduction workspace
are unchanged. Plate-loop station copies preserve tagged meshes and scale region/body watts
together. Each station owns its mesh copy, so large assemblies multiplied across many stations
still consume additional memory; this change does not introduce an outer thread pool.

The integration example can be rerun from the repository root:

```powershell
$bin = 'native/build/dev-w64devkit-full/apps/cryostudio/cryostudio.exe'
& $bin --open native/tests/fixtures/plate-e14-component-authoring.design.json `
  --import-stl native/tests/fixtures/plate-e14-component-assembly.stl `
  --check-input-vs-lower --run-plate --cpu-threads 64 --dump-plate-json component-demo.json
```

Integration branch `feat/e14-load-placement`, branched from `plan/e14-3d-load` at the A0 shared
contract `871191a`. Merge order: M3, M0, M1, M2, M5, Q1, Q6.

## Audit and completion — 2026-10-28

On 2026-10-28 a 110-agent audit checked PR #74 against the kickoff's M4 and M6 acceptance items and
verified 73 findings (about 45 distinct). Three file-disjoint lanes fixed them; each lane was
reviewed twice and fixed up, the lanes were merged into `e14-finish`, and a follow-up pass closed
the cross-lane items. Each bug-fix regression was shown to fail with its fix reverted (lane
mutation runs); the missing-test items pin existing behaviour and pass on unmodified code. For the
final tree this section and the M4/M6 tables govern; the 2026-10-17 section remains the record for
`ca4175e`.

| Lane | Scope | Commits on top of `ca4175e` |
|---|---|---|
| Engine | `native/libs/plate`, `native/libs/core` | `7748768`, `042be47`, `c33af2b`, `5fdd464`, `6621add` (merged by `2899fa1`) |
| App | `native/libs/app`, CLI lowering, solver thread | `f4a2b43`, `589631f`, `e4d55a4`, `729cc03`, `6129d49` |
| UI | `native/apps/cryostudio/ui/platelab` | `431f07b`, `163d5d2`, `96bca6c`, `61491a1`, `8817fc1` (merged by `0b7b5c9`) |
| Follow-up | cross-lane | `038663d`, `5450e97`, `f6dfaf4` |
| Final review | engine/app | `d8cd143`, `a64020b`, `ee7d4ff`, `133aa20`, `c3208c3`, `ce435af` |
| Final review | UI | `06e7ea1`, `3c59eb8`, `3fa03b0`, `5bb7f95`, `76d60ab`, `91308a9` (merged by `7dc1c6f`), `30e5178` |

A final adversarial review of the merged fix layer (four reviewers, each finding checked by an
independent skeptic) confirmed 14 further problems, all fixed in the two "Final review" rows except
one recorded below: the single-phase/supercritical table change had moved results for v0.10.0
box-body designs (now gated on component bodies, so no shipped population moves); a part flush with
the plate top added an empty layer (`+z` now uses the plate's own rounding, engine and advisor
alike); loading a design over a differently named live mesh kept stale component tags; side-face
loads drifted through a hide/show of every component; the UI's copies of engine guards had no
real-engine pin (now `region_editor_model` `testPlanGuardsAgainstRealEngine` and
`testAugmentationCapsAgainstRealEngine`); placement rows that share a label could take each other's
warnings; component region cell counts depended on the viewport mode; GUI no-mesh text ignored the
empty-plate reason; new component refusal codes were unmapped in the UI; a component was named
0-based beside the Geometry card's 1-based "Body" rows; and the 2-D add/duplicate paths could repeat
a rect label after a delete.

- **Engine.** The component arm's `+x`/`+y` edge test uses `voxelize`'s own grid rounding, so a part
  flush with an f32-rounded-up plate edge places instead of refusing; a component's layer count is
  its realized k-extent; `SOURCE_BODY_COMPONENT_EMPTY` and `SOURCE_BODY_COMPONENT_INTERSECTS_PLATE`
  are new critical refusals that replace misleading `NOT_ADJACENT` and `SOURCE_BODY_OVERLAP` text;
  `MESH_PARITY` is reported for components; `LOAD_FACE_UNSUPPORTED` is decided per landed cell; the
  original plate's upper bound reaches the port seal and the leak scan in all three channel phases
  whenever bodies are placed; colliding region placement keys are qualified.
- **App.** `component` is written last; component tags, hidden slots and the side-face datum stay
  coherent through tag, release, hide and re-import (a differently named import clears stale tags);
  an import that leaves no plate geometry is named instead of reported as "no mesh"; `totalLoad()`
  counts body watts and the single-phase and supercritical table prep counts component-body watts;
  the voxel advisor applies the engine's f32 edge tolerance to components;
  `--check-input-vs-lower` re-derives its lowering side from the raw STL instead of borrowing the
  app's components.
- **UI.** Load placement is refused at authoring time when the rectangle would land on a source body
  or the IHS slab, or trips the engine's two plan-view guards; every placement decision (tool,
  clamp, click refusal, Escape, orbit routing, commit) moved ImGui-free into
  `region_editor_model`; placement rows name only their own warning codes and 3-D loads get unique
  labels; the placement preview re-voxelizes on geometry only; the region header, advisor buttons
  and Geometry combo are sized from measured text.

**Environment (every row below).** Windows 11, Intel i9-13900K, GCC 16.1.0 from w64devkit 2.8.0
(fetched by `scripts/native/fetch-ci-toolchain.ps1`, SHA-256 verified), preset `dev-w64devkit-full`
with `-DCRYO_GLSLANG=OFF` (no glslang on this box, so the 27 `spirv_current::*` shader byte checks
are Disabled), CoolProp submodule at the pinned revision. The NVIDIA driver on this box does not
respond, so **no GPU test ran on the final tree**. Node is not installed, so no web gate ran.

| Gate | State | Evidence |
|---|---|---|
| Native build | **PASS** | Warning-free at `-Werror`. |
| `ctest --test-dir native/build/dev-w64devkit-full -LE gpu` | **185/185 PASS** | 212 registered, 27 `spirv_current::*` Disabled. PR head `ca4175e` on this box: 182/182 runnable of 209 registered (the PR body's 209/209 with the shader checks run). Three ctests are new: `cryostudio::component_authoring_e2e`, `cryostudio::component_no_plate_refusal`, `cryostudio::component_no_plate_refusal_transient`. |
| Byte freeze, final tree vs base `88a0354` | **PASS, all seven byte-identical** | Table below. |
| E14 assembly demo | **PASS** | Below. |
| GPU battery (`scripts/native/run-gpu-gates.ps1`) | **NOT RUN on the final tree** | Driver unresponsive. At `ca4175e` the battery passed 15/16 on the RTX 5080 (2026-10-17 section), `gpu::plate_component_body_parity` among the passes; the engine has changed since. |
| Web gates | **NOT RE-RUN** | No Node here. `git diff 88a0354 -- src validation package.json package-lock.json` is empty, so the inputs of the 2026-10-17 result (2,038 tests, 48 goldens) are unchanged. |
| MSVC 14.51 second compiler (VS 2026 Community, preset `ci-msvc` with CoolProp) | **Pre-existing failures, not this PR's** | At `88a0354` and at `ca4175e` the same 12 test targets fail to compile (`windows.h` `small`/`min` macros; C4244 treated as an error in `libs/conduction` tests) and the same 7 tests are Not Run; everything else passes (175/182 at `ca4175e`). `042be47` renames `voxelize_test`'s `small` mesh for this check. Final tree: see below. |

**MSVC, final tree:** 9 test targets fail to compile, all in `libs/conduction` (the C4244 and
`min` macro cases above, a subset of the base's 12); the fix layer makes `voxelize_test`,
`plate_panel_model_test` and `results_panel_model_test` compile. `ctest -LE gpu`: 181/185 pass, and
the 4 Not Run are the uncompiled `cpu::conduction_*` tests. Nothing new fails.

Byte freeze: `cryostudio --open <fixture> --plate-use-sample --run-plate --dump-plate-json <out>`
built at `88a0354` and at the final tree (CoolProp on both sides); `<out>` is byte-identical for
each of the seven pre-M4 fixtures. `plate-e14-component-authoring` and
`plate-e14-component-no-plate` are new in PR #74 and have no base counterpart.

| Fixture | SHA-256 of the dump (base == final) |
|---|---|
| `plate-e13-two-dies-p1` | `c4c1a152b4eb978a3660727eb006409b4358107be66d735ff45423e6ff65fe02` — the historical byte-freeze hash above |
| `plate-e13-two-dies` | `f7652811313cdcd3ad586bcf967b4090d3ccafbf2f6d4776eb8c62b7ee49d4f4` |
| `plate-e13-loop-series-e0` | `d67809ed2d26b4581300b05fe087fb182364a31dee66bb5e6f66adb4f26addae` |
| `plate-e13-loop-2x1` | `3c22a6ecfa6921e3f133ba7d3a41282366afd39eaa513ef1b71738ff5ec4d9b5` — the x86-64 value; the `51cde125…` above is the earlier arm64 DGX value |
| `plate-e14-die-region` | `aa145b720f4206c4aa3e3e75fdf08daa4a9901bc82c2bdbe7db9d71785c215f7` — D-E14-21's hash |
| `plate-e14-m0-dies-channels` | `15ad5e9ee0b087314d7db49e9e08260343afc7008b82d51b5a5c7ed1fa2a64f9` |
| `plate-e14-six-faces` | `f6ebfce2ef85cb3eec12a3d0d6a93a56e8f63b05f3a85571a3e673753597394c` |

E14 assembly demo, `--open native/tests/fixtures/plate-e14-component-authoring.design.json
--import-stl native/tests/fixtures/plate-e14-component-assembly.stl --check-input-vs-lower
--run-plate --cpu-threads {1,64} --dump-plate-json`: `check-input-vs-lower = MATCH`; both dumps
are `sha256 41236353bbd95412e35365177f289e3e5cc0374f5188bae0983d12b5dcdaa0e4`, unchanged from
`ca4175e`; Tmax 273.55 K in 232 iterations. Rows: rect `top-load` 30 W on 100 cells; region `hot`
60 W on 100 cells; body `gpu` 800 cells, 100 W, `p1-in-matrix`, `interfaceDrop`
4.374999377717508 K; one `LOAD_FACE_UNWETTED` (100 wetted faces, 0.0001 m²). Hand check:
`q'' = 100 / (4 \times 10^{-4}) = 2.5 \times 10^{5}\ \text{W/m}^{2}` and
`R'' = 5 + \frac{0.05}{4} \times 10^{3} = 17.5\ \text{K}\,\text{mm}^{2}/\text{W}`, so
`q'' \cdot R'' \cdot 10^{-6} = 4.375\ \text{K}`, against 4.374999377717508 K realized.

**Recorded deviations and boundaries** (each verified against the code on the final tree):

- Recorded, accepted (deviation from D-E14-3): for a component body the heat-region datum is its
  CAD bbox — x/y from the min corner, z downward from the max z — not the mating plane, so for a
  component above the plate z = 0 is the face farthest from the plate (`types.hpp` `HeatRegionSpec`,
  `heat_region.hpp`; pinned by `plate::component_body`'s lower and upper half-depth region checks).
  Box bodies keep the mating-plane datum.
- Recorded, accepted (stricter than D-E14-18's "touches no other solid"): every component voxel
  island must be six-neighbour face-adjacent to the untagged plate mask; a component whose only
  contact is another source body (a tagged component or an analytic box) refuses with
  `SOURCE_BODY_COMPONENT_NOT_ADJACENT`, because interfaces mate only to `plate` (D-E13-4) and
  body-to-body mating is not modelled (pinned by `plate::component_body` `componentGeometryEdges`,
  "stacked component touching only another body refuses").
- Recorded, accepted (D-E14-14): region-bearing box source bodies whose augmentation crosses
  `maxTotalCells` or `maxSolidCells` now refuse with `GRID_CAP_EXCEEDED_AFTER_AUGMENT` (the gate
  fires for regions OR components, as D-E14-14 states) where v0.10.0 solved them through the cap
  hole. This is not an engine-version bump because the population is an opt-in E14 input; it is
  ledgered as the E14/M4 `(NO BUMP)` entry in `types.hpp`. No committed fixture or golden is such a
  design, and region-free box bodies and the IHS augment keep the hole.
- Recorded, accepted: a heat-region placement key that would repeat a key already emitted in the
  same `loadPlacements` block (an earlier rect row, or the same id on another body) is qualified as
  `<bodyId>.<regionId>`, then `#2`, `#3` in emission order, and the region's
  `SOURCE_BODY_REGION_EMPTY` and `LOAD_FOOTPRINT_QUANTIZED` text uses the same key; non-colliding
  designs, including every committed fixture, keep their bytes, and a hand-authored v0.10.0 design
  that repeated a key now reports qualified keys (D-E14-15: result text only, no number moves).
- Recorded, accepted: the app store keeps heat-region ids unique across bodies for every region
  edit made in the session (`applyHeatRegions` qualifies a colliding or empty id as
  `<bodyId>.<id>` or `<bodyId>.region-N`), but a design loaded from disk that already repeats a
  region id across bodies keeps its ids verbatim until that body's regions are edited; the engine's
  solve-time qualification disambiguates such placement rows.
- Recorded, accepted: a component that overlaps an EARLIER BODY drops like a box
  (`SOURCE_BODY_OVERLAP`, its power in `droppedPower`); because its triangles already left the
  plate mesh its volume is also absent from the solve, and the warning says so for a component
  ("Its volume is excluded from the solve."; the box text is unchanged). Interference with the
  plate refuses instead (`SOURCE_BODY_COMPONENT_INTERSECTS_PLATE`).
- Recorded, accepted: choosing "Analytic box" on a tagged component replaces it. The released
  component is hidden (`hiddenBodies` gains its index) unless another body still tags it or it is
  the last plate geometry. The box keeps the component's CAD x/y/w/d/h and, like every analytic
  box, hangs from the plate underside, so a component that sat above the plate relocates beneath
  it. Selecting a component un-hides it and re-binds the tag.
- Recorded, accepted: with Center on, binding or releasing a component hides or shows it exactly as
  the Geometry card's own toggle does, so the assembly re-centres and absolute-coordinate items
  (channel port boxes) move with it; plate-relative items (side-face loads, body bounds, regions)
  are carried and do not move.
- Recorded, accepted: the single-phase and supercritical property-table prep
  (`apps/cryostudio/solver_thread.cpp`, `bodyPowerForTableSpan`) counts source-body watts in the
  total power only when some body is a mesh-backed component (native-only; a tagged die carries
  all of its power as body power, and regions only split the body total). A component-body design
  gets the table of the same watts authored as a rect, where the base prep summed rect power only
  and gave a component-only design the 10 K floor span or the flat supercritical band. Analytic
  box bodies, with or without regions, keep the rect-only span they shipped with at v0.10.0, so
  the change moves no shipped population; rect-only, two-phase, bath and flooded runs and every
  committed fixture are byte-identical. Pinned by `cryostudio::solver_thread`
  `checkBodyPowerTableSpan` (CoolProp): a component body builds the rect's table, a box body and a
  region-bearing box body build the zero-power table (`d8cd143`). The box-body table span is the
  shipped (narrow) one; widening it would move v0.10.0 results and is a version event.
- Recorded, accepted: a +z or side-face load gets no junction-estimate row, because the estimate is
  a -z column walk; its placement row reports it instead (applied power, landed area, flux). A
  face-aware estimate waits on `libs/app`.
- Recorded, accepted: the 3-D placement preview (`region_editor_model.cpp`
  `buildPlacementPreview`) still repeats the engine's augmentation preflight — the total-cell cap
  `\min(\text{maxTotalCells}, \text{MAX\_STRUCTURAL\_CELLS})`, the per-column layer allowance, and
  the IHS and box layer counts `\max(1, \lceil h/\Delta x \rceil)` — and `loadPlanRefusal` repeats
  the engine's two plan-view load guards, because `cryo_plate` exports no preflight helper. Each
  copy cites its engine source and `region_editor_model_test` pins the observable behaviour
  against the real engine. The region geometry predicate is no longer copied
  (`heatRegionGeometryValid` is shared, `f6dfaf4`).
- Recorded, accepted: the original-plate upper bound is pinned in all three channel phases on a
  CoolProp-free rig. For each phase the port seal (ports reaching z = 9.5 mm beside an upper
  component), the leak scan (flush ports) and the bound being set whenever bodies are placed (a
  riser that drops with `SOURCE_BODY_OVERLAP`, leaving two room-air rows) each fail only that
  phase's assertions when removed (`plate::load_face` `channelsUpperComponentAllPhases`).
  Real-fluid property tables are not exercised.
- Recorded, accepted (owner review open): a component must stay inside the plate's XY lattice;
  lateral protrusion refuses with `SOURCE_BODY_COMPONENT_OUTSIDE_GRID` and is never clipped. A
  component flush with an f32-rounded-up plate edge places (the max-edge test uses `voxelize`'s own
  grid rounding); a real protrusion refuses on both +x and +y (`componentGeometryEdges`).
- Recorded, accepted: the engine's IHS coverage guard and on-slab classification
  (`simulate_prep.hpp`) compare every rect's raw x/y/w/d, face loads included, to the slab's plan
  footprint, so a +z or side-face rect can draw a spurious `IHS_PARTIAL_OVERLAP` refusal or an
  on-slab decoration. That is shipped M2 behaviour, left unchanged with a code comment
  (`ce435af`); 3-D authoring mirrors it so authoring and solve agree.
- Recorded, accepted: opening a design whose `meshName` differs from the live import releases its
  component tags (as a differently named import already did), so indices never bind to the wrong
  parts. Tags released this way are not restored if the named mesh is imported afterwards; the
  author re-tags (`app::app_state` `componentBodyRoundTrips`).
- Recorded, accepted: new rect labels from the 2-D add and duplicate paths and from 3-D placement
  take the first free number (`uniqueSourceLabel`), where the web's add path numbers by source
  count; labels of a loaded design are never rewritten.

What remains open is in the "Not verified / carried forward" table: the DGX Spark walkthrough, the
lateral-protrusion review, the final-tree GPU and web gates, and the scoped-out items.

## Merge readiness — 2026-10-16

PR #71's conflicts came from the restacked E13 ancestry: current `main` at `a5dbdc9` has exactly
the same tree as the original E13/P2 base `4b9a45e`, but different commits. Merge `b42b130` records
`main` as a parent while preserving the complete E14 tree, including the LaTeX conversion.

Adversarial readiness review found four defects, fixed in `6660cca`:

- Native saves now serialize and patch the optional source `face`, including fresh or renamed
  sources. Adding, changing, clearing, saving and reopening a face preserves the modeled state.
- All three channel phases retain the directional load mask when they collect boundary faces,
  preventing ambient Robin cooling through a loaded face.
- The underside-body overlap guard applies only to underside loads; valid top and side plate
  loads are no longer refused by an unrelated underside body's plan-view footprint.
- The web displays its named native-only face-load refusal and disables the run button.
  Programmatic runs also replace stale results with the refusal without dispatching the worker.

Each defect has a regression that failed before the fix and passed afterward. Independent
cross-review found no remaining issue in these changes. Focused checks passed: `app::app_state`,
the seven related plate tests (coupling goldens/invariants, both additional channel phases,
bodies, regions and face loads), and the web refusal regression. Build, bundle, benchmark smoke,
license, TypeScript and lint checks also passed.

The independent D-E14-16 audit is complete: face selection retains its inherited inclusive
convention, region selection matches body-fill bounds and downward depth mapping, and the
extracted rasterizer loop is identical to the original. Picking retains its declared tolerances,
ascending coordinate axes and presentation-only unit conversion; the advisor retains the
engine's layer-rounding convention.

Validation on Windows at source revision `6660cca` uses Node 24.17.0, GCC 16.2.0 and the full
`dev-w64devkit-full` Release preset (CoolProp and GPU enabled, FP contraction disabled). The
CoolProp tree and all recursive dependencies match their pinned revisions.

| Gate | Result |
|---|---|
| Full native build | **PASS**, all 667 build steps |
| `ctest --test-dir native/build/dev-w64devkit-full -LE gpu --output-on-failure` | **202/202 PASS**, zero failures or skips; includes all 27 shader source/SPIR-V byte checks |
| `scripts/native/run-gpu-gates.ps1` on NVIDIA GeForce RTX 3070 Ti | **15/15 PASS**, zero failures or skips; includes face-load parity. Recorded GPU CG performance is 0.4635 ms/iteration, inside the 2.0 ms gate. |
| Full Vitest run within `npm run gates:web` | **132 files / 2038 tests PASS** |
| Node 24 `npm run goldens:check` | **48/48 PASS**; the complete `npm run gates:web` exits 0 and no golden fixtures were rewritten |
| TypeScript, lint, production build, bundle budget, licenses and benchmark CLI smoke | **PASS** |

The historical evidence below describes the original DGX integration run; the Windows results
above supersede its environment-specific merge-readiness gaps where explicitly closed.

The native app launched and closed successfully during a Windows walkthrough attempt. Screenshot
capture timed out twice on its Vulkan window, and accessibility exposed only window controls.
The M5 hover and Q6 advisor mouse-driven walkthroughs therefore remain **unverified**; no workspace
input or save was performed. Their model/headless tests remain the automated evidence.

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
Total Test time (real) = 938.52 sec
The following tests FAILED:
	190 - cryostudio::solver_thread (Failed)
```

(Re-run 2026-09-27 after the follow-up round below; the integration round reported the identical
`1 of 175` at 999.65 sec and index 189. The index moved 189 → 190 only because the follow-up
registered one new **gpu-labelled** test earlier in the list — `-LE gpu` still runs 175.)

```
DISPLAY=:1 ctest --test-dir native/build/dev-linux-gcc -L gpu
100% tests passed, 0 tests failed out of 15
Total Test time (real) =  41.41 sec
```

(14 → 15: the follow-up round added `gpu::plate_load_face_parity`, the M2 (x) second half. It
**Passed — it did not SKIP** — at 3.28 s; see §C3d. Still no SKIPs anywhere in the gpu run.)

**Follow-up round, 2026-09-27 — the two genuine gaps closed.** (1) M2 acceptance (x)'s GPU half
(§C3d, new `gpu::plate_load_face_parity`); (2) the loop-station bodies+channels refusal that M0 had
made inconsistent (lifted in `plate_loop.cpp`, gated by `coupled::plate_loop` (m)). Both rows below
carry the realized evidence. Both headline runs above and the byte freeze below were **re-run after
those changes**, on a fully rebuilt tree at `-Werror`: same 1-of-175 failure (the declared arm64 CHF
drift, and nothing else), 15/15 gpu, and the canonical dump still
`sha256 c4c1a152b4eb978a3660727eb006409b4358107be66d735ff45423e6ff65fe02` at 597,286 B.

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
| D-E14-1 regions land first; one epic, two lanes, M0..M6 | **done (M0–M6 landed; final acceptance OPEN)** | M0/M1/M2/M3/M5 + Q1/Q6 merged in PR #71 in that dependency order; M4 and M6 landed in draft PR #74 and were audited 2026-10-28 (see that section and the M4/M6 tables). Recorded, accepted: M5 landed before M4, the reverse of the order D-E14-1 names — M5 is read-only pick infrastructure with no M4 dependency, and M6, which needs both, landed with M4. Open: the DGX Spark walkthrough (Not verified table). |
| D-E14-2 M0 = the recorded D-E13-21, sequenced first | **done** | M0 merged second (after inert M3). The lane found a **FOURTH** breakage beyond D-E13-21's three — see the M0 section. |
| D-E14-3 regions are a partition of the body cell list | **done** | `plate::heat_region` green; 72 + 728 == 800 re-derived below. **M4 (2026-10-28):** Recorded, accepted: for a component body the datum is its CAD bbox, not the mating plane (first item of the 2026-10-28 list). Box bodies keep the mating-plane datum. |
| D-E14-4 region power in absolute watts; Σ ≤ body power | **done** | `plate::heat_region` green (oversubscription refuses); `app::plate_loop_config` green for `powerScale` coherence. |
| D-E14-5 `findLoadedCellsOnFace` sibling; `findLoadedCells` frozen | **done** | New free function in `native/libs/conduction/src/faces.hpp`, purely additive; `cpu::conduction_golden` + `conduction::*` green. |
| D-E14-6 `HeatSourceRect::face{}` declared LAST | **done** | A0 contract used verbatim; `native/libs/core/include/cryo/types.hpp` carries no E14 change beyond M0's comment-only ledger block. |
| D-E14-7 ascending world-axis in-plane pair; bottom-bbox z datum | **done; the trap M5 recorded is closed by M6 (2026-10-28)** | `plate::load_face` (vi) green (side-face datum stability with/without a body). The **pre/post-solve datum split** for side faces (`\text{addedLayers} \cdot \Delta x`) that M5 recorded in `pick3d_model.hpp` is handled in M6: authoring picks CAD surfaces and `checkLoadPlacement` converts the datum itself. `app::app_state` `componentDatumCarriesSideLoads` pins that tagging, releasing or hiding a component (the Geometry card toggle included) carries every side-face load at its world z, while ±z loads and every x/y stay put. |
| D-E14-8 additive per-(cell,dir) load-face exclusion mask | **done** | RAM case re-derived below: +z wetted faces 3600 → 3600 while ±x drop 240 → 160. A per-cell flag would have dropped 40 top faces. |
| D-E14-9 no-warning placement pre-pass (warning order frozen) | **done** | `plate::load_face` asserts warning content AND order between an untagged run and an explicit-NegZ run. |
| D-E14-10 degenerate `-z` load unwets nothing extra | **done** | `plate::load_face` green; byte-freeze dumps above are the end-to-end proof. |
| D-E14-11 watts in, landedArea/fluxDensity out; `loadPlacements` block | **done, UNIFIED** | M1 (regions) and M2 (rects) resolved onto **one** parameter, one `PreparedPlate` member and one result block. Union verified live — see "Integration fixes". |
| D-E14-12 mesh bodies from assembly components, not a 2nd STL | **done (M4)** | `SourceBodySpec::component` is one integer naming the original split-component index; hidden slots keep their indices; tagged triangles leave the plate mesh and the body becomes a separate source mask on the plate's lattice (M4 table). A differently named import clears stale tags and hidden slots instead of re-binding them to whatever part now has that index (`app::app_state` `componentBodyRoundTrips`). Owner Q2's outline fidelity is delivered; STEP/CAD stays unscheduled, and the export-to-STL path works today (the assembly demo). |
| D-E14-13 `rasterizeMeshInto` extraction (mesh-derived xyScale) | **done** | `plate::voxelize` green; extraction is character-identical to the inline loop it replaces (lane-verified by difflib, zero hunks). |
| D-E14-14 post-augment cap re-check, gated on E14 inputs | **done (M4)** | `GRID_CAP_EXCEEDED_AFTER_AUGMENT`, gated on regions OR components. `plate::component_body` `refusalsAndCaps`: a component past either cap refuses; the same design with an equal-extent box body still succeeds; a region-bearing box refuses the same way; a huge region-body height refuses before integer conversion or allocation. Recorded, accepted: the gate reaches v0.10.0 region-bearing box designs (2026-10-28 list). The Q6 advisor still *projects* the crossing before the solve (see Q6 row). |
| D-E14-15 no `*_ENGINE_VERSION` bump; `(NO BUMP)` ledger entry | **done** | `types.hpp:267` carries the E14/M0 `(NO BUMP)` block and `types.hpp:287` a second, E14/M4 entry (the cap re-check and three text-only changes: the `LOAD_FACE_UNSUPPORTED` wording, the component clause on `SOURCE_BODY_OVERLAP`, and region-key qualification), both ending with the unchanged next-bump statement. `NATIVE_ENGINE_VERSION` still `native-0.3.0`, `COUPLED_ENGINE_VERSION` still `coupled-0.9.0`; `git diff 88a0354..HEAD -- native` changes no `*_ENGINE_VERSION` constant. |
| D-E14-16 four eps conventions; each new consumer declares one | **partial** | Declared at each new consumer in M1/M2/M3. **Not independently audited by integration.** Q6 deliberately mirrors the engine's epsilon-free `ceil` (see Q6 row). |
| D-E14-17 `TbaseAvg`/`Rjc` frozen; drop-recovery fix scheduled M4 | **done (freeze and fix)** | Freeze: byte-freeze dumps carry identical `TbaseAvg`/`Rjc`, and all seven pre-M4 fixture dumps are byte-identical to base on the final tree. Fix (M4): `finalizeResult` now reads `cellK` per mating face and the track's neighbour index instead of one `ka` and `cell + nxny`; `plate::component_body` `steppedAdjacencyAndRecovery` pins a real two-material stepped solve at 10 K within `10^{-9}` (six 1 mm² faces at 6 W through a 10 K mm²/W interface, so `q'' \cdot R'' \cdot 10^{-6} = 10\ \text{K}`) and a manufactured two-face field at 0.15 K. |
| D-E14-18 refusal set registered; retire per lane | **done for M0–M4** | `warnings_registry_test` green; all emitted codes registered at their registered severity. M2 chose and gated a rule for where `LOAD_FACE_UNSUPPORTED` still fires (body-owned side faces). M4 retires it for component-owned faces and keeps it, per landed cell, for analytic box bodies and the IHS slab (`plate::component_body` `shapedRegionsAndWetting`: a box body's side face beside a placed component still refuses with one Critical code, the component's own side face is accepted; `plate::load_face` `sideFaceOnABodyRowIsRefused` for a box-only design). M4 added two critical codes, `SOURCE_BODY_COMPONENT_EMPTY` (no voxel centre inside the component at this dx) and `SOURCE_BODY_COMPONENT_INTERSECTS_PLATE` (CAD interference); `SOURCE_BODY_COMPONENT_OUTSIDE_GRID` and the stricter adjacency rule are in the 2026-10-28 list, and the `SOURCE_BODY_COMPONENT_NOT_ADJACENT` registry comment now states that rule. |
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
| (vii) junction payoff | **PASS, re-derived** | §C2: **275.8391334334542 K → 295.47102484353917 K, rise +19.6318914101 K**, bracketed strictly below the 325.64617 K shrunken-die bound. **Correction carried from the lane:** the plan's "49.1071 K interface drop" is NOT `SourceBodyResult::interfaceDrop` (conservation pins the body mean at 11.4583 K regardless of where inside the die the heat is made) — it is `q''_{region} \cdot R'' = 892857.1428571428 \times 55e-6 = 49.1071 K`, computable for the first time *because* of the new `fluxDensity` readout. Re-derived in §C2. |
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
| (x) thread replay; GPU vs CPU ≤ 1e-3 K | **PASS — both halves, 2026-09-27** | Thread replay green (§D). The GPU half now runs as **`gpu::plate_load_face_parity`** (`native/libs/plate/tests/load_face_gpu_parity_test.cpp`, gpu-labelled, `SKIP_RETURN_CODE 125`, so CI's `-LE gpu` is unaffected) on the M2 (v) +z rig verbatim. **Realized on the GB10, at BOTH sides of the GPU multigrid floor:** dx = 1 mm (28,800 cells, below `kMgMinCoarseN` ⇒ Chebyshev) `\|ΔT\|∞ = 0 K` over 23,200 finite cells — the published f32 field is **bit-identical** across backends — Tmax rel **2.70e-14**, Rjc rel **1.15e-13**; dx = 0.5 mm (230,400 cells, **V-cycle engaged**) `\|ΔT\|∞ = 3.051758e-05 K` (exactly 1 f32 ULP at 330 K, 32.8× headroom under the 1e-3 K gate), Tmax rel **1.19e-12**, Rjc rel **1.55e-11**. Full numbers in §C3d. |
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
| (i) two-component STL (60×60×8 mm plate, flush 20×20×2 mm box beneath) tagged `component = 1` ⇒ cell set EXACTLY EQUAL to the analytic box, `cellCount == 800`, bitEqualF32 solves | **PASS** | `plate::component_body`. `boxEquivalenceAndReplay`: 800 cells and 400 mating faces, cell, mate and lattice sets all equal to the analytic box, `bitEqualF32` on every finite cell, result `cellCount == 800`, `p1-in-matrix`. `assemblySplitMatchesAnalyticBox` runs the real producer chain from a binary STL in mm (`parseSTL`, `scaleMesh`, `splitComponents`, `resolveSourceBodyComponents`): split component 1 is the tagged box, the untagged part alone becomes the plate mesh (same f32 bits), stale analytic `x`/`h` are rewritten from CAD bounds within `10^{-9}`, then the same 800/400/`bitEqualF32`. `cryostudio::component_authoring_input`: `--check-input-vs-lower` MATCH, with the lowering side re-derived from the raw STL. |
| (ii) derived mating: `matingCells.size() == 400` for the flush box; stepped component equals the hand-enumerated adjacency | **PASS** | `plate::component_body`: flush box 400 faces. `steppedAdjacencyAndRecovery`: a plate at k = 1 everywhere and at k = 0 only where `x \geq 3` gives cells `{7, 8, 13, 14}`, six faces in cell/dir order `{7, 8, 8, 13, 14, 14}` with neighbours `{31, 9, 32, 37, 15, 38}` — four +z and two +x mates, hand-enumerated, which a flat-layer rule cannot describe. |
| (iii) L-shaped component: hand-counted `cellCount`, `fidelity == "p1-in-matrix"`, energy balance | **PASS** | `shapedRegionsAndWetting`: the L outline places `cellCount == 600` at `p1-in-matrix` with an energy-balance `\text{relError} < 10^{-8}`; a bare L (no material, no interface) is still `p1-in-matrix`, so the component arm alone sets the tier. A component's layer count is its realized k-extent (`componentGeometryEdges`: a 1.2 mm part flush under the plate places one layer and raises `SOURCE_BODY_TOO_THIN` once). |
| (iv) regions on a component select the hand-enumerated cell set; the region peak exceeds uniform by a realized, pinned margin | **PASS** | `shapedRegionsAndWetting`: the 4×4×2 CAD-local region selects `regionCellCount[0] == 32` and every cell's ownership equals the hand enumeration (stale analytic `x`/`y` do not move it). Half-depth regions: on the lower L a 1 mm region owns exactly the plate-adjacent layer (k = 1); on an upper component (nz = 10) it owns the CAD-top layer k = 9. Over the same 32 published cells the peak goes 309.49603271484375 K → 364.39398193359375 K, a rise of **54.89794921875 K**, pinned at `10^{-6}` relative beside the readable floor of 50 K. `TpeakRegion` stays a test reading, not a result member (clarification above). |
| (v) refusals: unresolved ⇒ `SOURCE_BODY_COMPONENT_UNRESOLVED` + `droppedPower`; non-adjacent ⇒ `SOURCE_BODY_COMPONENT_NOT_ADJACENT` critical; past the caps ⇒ `GRID_CAP_EXCEEDED_AFTER_AUGMENT` while the equal-extent box still succeeds | **PASS** | `refusalsAndCaps`: out-of-range index, hidden slot and no imported mesh each warn once and drop all 60 W; a detached component refuses `!ok`, and one attached part cannot hide a detached voxel island; lateral protrusion refuses `SOURCE_BODY_COMPONENT_OUTSIDE_GRID`; either cap refuses `GRID_CAP_EXCEEDED_AFTER_AUGMENT` while "equal-extent legacy box still succeeds with same cap" (proving the gate), and a region-bearing box refuses likewise. Added by the audit (`componentGeometryEdges`): `SOURCE_BODY_COMPONENT_EMPTY` for a 0.4 mm part flush under the plate and a 0.8 mm fin between two column centres, while a 0.4 mm part straddling a centre places 400 cells; `SOURCE_BODY_COMPONENT_INTERSECTS_PLATE` for a die spanning z −2 to +2 mm into the plate. |
| (vi) reported interface drop after the D-E14-17 fix matches the analytic `q'' \cdot R'' \cdot 10^{-6}` to `10^{-9}` on a two-material stepped body | **PASS** | `steppedAdjacencyAndRecovery`: the real stepped solve reports `interfaceDrop` 10 K within `10^{-9}`, and a manufactured two-face field with different material pairs per face recovers 0.15 K within `10^{-9}`, independent of the half-cell conductivity. See the D-E14-17 row. |
| (vii) byte freeze with `component` absent; `component` round-trips as one integer key after `material` | **PASS (native); web goldens not re-run** | All seven pre-M4 fixture dumps are byte-identical to base (table above). `git diff 88a0354 -- src validation package.json package-lock.json` is empty, so the 48-golden inputs are unchanged; `npm run goldens:check` was not re-run here. `app::app_state` `componentBodyRoundTrips`: the written key order is `{id, x, y, w, d, h, power, material, regions, component}` (`component` last — after `material` as required, and the struct's declaration order and the committed fixture's), the value is one integer token equal to 1, save→load→save is byte-identical, and a malformed index (−1, 1.5, "1", null) leaves the whole array absent instead of becoming an analytic box. `cryostudio::plate_cli_json`: the canonical input dump carries `component` and `sourceBodyComponents` only when set, with null at a hidden or untagged slot's original index. |
| (viii) thread-count byte-replay; GPU vs CPU `\leq 10^{-3}\ \text{K}` | **CPU half PASS; GPU half passed at `ca4175e`, NOT re-run on the final tree** | CPU: `boxEquivalenceAndReplay` replays the flush-box fixture at widths 8, 32 and 64 against width 1 — field `bitEqualF32`, the f64 scalars, iteration count and interface drop bit-equal (the L-region peaks are pinned at width 1). `cryostudio::component_authoring_e2e`: the assembly solved at 1 and 64 CPU threads dumps byte-identical JSON, and the async solve matches the sync one. GPU: `gpu::plate_component_body_parity` (bottom, top and stepped component, regions on the first two) passed on the RTX 5080 at `ca4175e` per the PR body, with zero published-field difference (2026-10-17 section). The NVIDIA driver on this box does not respond, so it has **not been re-run** on the final tree, which changed the engine after that run. |
| Demo: an assembly STL whose package component is tagged as a die, solved, with per-body numbers | **CLI PASS; interactive OPEN** | The 2026-10-28 section's assembly run: `MATCH`, 1- and 64-thread dumps `sha256 41236353…0e4`, body `gpu` 800 cells, 100 W, `interfaceDrop` 4.374999377717508 K against the hand-checked 4.375 K. `cryostudio::component_authoring_e2e` pins the same numbers on every run. **OPEN — the owner's DGX Spark interactive walkthrough has not been performed.** |

## M5 — pre-solve 3-D pick infrastructure

| Item | State | Evidence |
|---|---|---|
| (i) `pickVoxelFace` 294 analytic assertions, bit-stable | **PASS** | `cryostudio::render3d` green; entered face, hit cell and `pickVoxelFace(...).cell == pickVoxelRay(...)` all `==` analytic on 294/294 probes; entry parameter t == 5.0 to 1e-12. |
| (ii) slab-entry face; ray-starts-inside sentinel | **PASS** | Ray from inside the AABB ⇒ cell 171, dir −1, t == 0.0 exactly; +x slab entry ⇒ dir 1. |
| (iii) ray-triangle vs `sourceBodyBoxMesh` to 1e-12; grazing ⇒ miss | **PASS** | `cryostudio::pick3d_model` green. **Deviation kept:** the 1e-12 pin is against the **f32-rounded** face plane (`stl.hpp`'s single-rounding pin), not the authored decimal — pinning `0.01` would be off by ~2.2e-10 and fabricated. Grazing ray at 89.9° returns MISS. |
| (iv) `bodyIndex` absent ⇒ pixel probes byte-unchanged | **PASS** | `cryostudio::render3d` green (`testBodyIndexIsInert`). |
| (v) picker disabled under `cutoff3d >= 0`, pinned string | **PASS** | `cryostudio::pick3d_model` green; refusal string byte-pinned. **Scoped deliberately:** only the NEW face/owner readout is disabled under a cutoff; the SHIPPED post-solve temperature tooltip keeps running exactly as today (disabling it would be a silent feature removal). **Refined 2026-10-28:** in the pre-solve CAD preview, which never draws through the z-cutoff, `placementPickCutoff` returns −1 so a cutoff left over from a dropped result no longer switches the picker off; post-solve views keep `state.cutoff3d` (`cryostudio::pick3d_model` `testCutoffRefusal`). |
| (vi) plate-local readback to 1e-9, agrees with the 2-D editor | **PASS** | u/v == (world − datum)·1e3 to 1e-9 mm on +z, −z and a −x side face; agreement with the 2-D editor discharged by pinning that both paths run `cryo::app::fmtMm` over the SAME plate-local metre offset. |
| (vii) measured hover cost < 4 ms on the largest assembly | **PASS** | 64-ray sweep over `validation/meshes/cpu-evap.stl` (5,934 triangles, pinned `==`): median **0.0165 ms/pick** = 242× under budget; worst observed 0.0527 ms = 76× under. **The 4 ms budget is the assertion; the realized value is recorded, not asserted** (the box is shared, and five runs already spread 3.3×). Conclusion: brute force stands, M6 needs no BVH. |
| (viii) `cryostudio::determinism_guard` green | **PASS** | Green in the M5 gate and in the full battery. |
| Demo: hover any pre-solve face and read back coordinates | **PARTIAL — headless only** | The full pre-solve path is exercised end-to-end headlessly and the readout strings are byte-pinned. **No interactive GUI walkthrough was performed** (no mouse-driven screenshot). Carried forward. |
| **Camera question the lane was asked** | **ANSWERED: no bridge needed** | Plate Lab (`cryostudio::OrbitCamera`, z-up, pixel input) and Workshop (`cryo::app::workshop::WorkshopCamera`, +Y-up, NDC, proxy hit targets) do NOT share a camera type and none was built. Plate Lab already had `cursorRay`. Bridging would have meant converting a z-up matrix camera into a +Y-up pose camera to reach a picker that cannot test triangles — strictly worse than 40 lines of Möller–Trumbore. |

## M6 — region and face authoring in the 3-D preview

| Item | State | Evidence |
|---|---|---|
| (i) pick↔engine agreement over `\geq 200` rays; an overhang reports the disagreement at authoring time | **PASS** | `cryostudio::region_editor_model`. `testPickEngineAgreement`: 294/294 rays (six faces × a 7×7 probe grid) each enter the analytic face and pick the cell `checkLoadPlacement` charges; `testActualSampleAndRecessedOverlay`: 294/294 on the actual generated five-channel sample plate through `pickCadSurfaces` and `pickVoxelFace`. The overhang case refuses at authoring time with a pinned reason. The audit made the check whole-rectangle and engine-complete: with the preview's cell-owner map a rectangle that reaches a hanging die, a component top or the IHS slab is refused (pinned reason; a deeper plate skyline stays legal), and `loadPlanRefusal` mirrors the engine's IHS-coverage and analytic-body plan-view guards (`testOwnerAwareLoadCommit`, `testPlanViewRefusals`). `testRealEnginePlacementRows` runs the real engine, so a reworded warning fails here. |
| (ii) `regionFromPick` on all six faces with exact mm values; snap/clamp ladder; `withRegionFace`; `withDuplicatedRegion`; `normalizeRegionIds` | **PASS** | `testRegionTransitions`: a per-face table of all six fields with id `region` and 60 W; the +z off-grid snap and the low- and high-edge clamps; `withRegionGeom` on every field, including snap-before-clamp (18.3 mm with a 4.3 mm width gives 15.7 mm, where clamp-then-snap would give 15.5 mm); `withRegionFace` +z → +x u/v; `withDuplicatedRegion` ("hot copy", "hot copy 2", the +2/+2 fallback); `normalizeRegionIds` fills empty ids. `app::loadmap`: ids are unique across bodies (`gpu-1.region-1`, `gpu-2.region-1`; a name another body holds is qualified by the editing body). |
| (iii) `loadMapPaintPlan` layering plate → IHS → body → region → source with exact mm values and the y flip; 5-arg forward; `applyHeatRegions` advances `plateInputRevision` by exactly 1 | **PASS** | `app::loadmap`: the six-argument plan orders the five layers with exact mm values and the y flip, a +x source gets no row, the five-argument overload paints no region layer and keeps the +x source; `applyHeatRegions` advances `plateInputRevision` by exactly 1 and a stale body index edits nothing. |
| (iv) gesture: controls drawn before the available-height measurement; an armed tool places instead of orbiting; disarmed, the drag is the shipped orbit; right-drag still orbits | **PASS (model); interactive gesture OPEN** | `testPlacementGestureModel` pins the `placementOrbitDrag` truth table (armed left → no orbit, disarmed left → orbit, right → orbit in both states and wins a two-button drag, a 2-D view never orbits), `placementClickRefusal`, `placementEscapeCancels` (only with the viewport focused or hovered and no text field active), and `placementCommit`'s refusals and outcomes, byte-pinned. By inspection, not by run: `plate_viewport.cpp` draws the authoring controls before `GetContentRegionAvail`, and the image `InvisibleButton` takes `ImGuiButtonFlags_MouseButtonLeft \| ImGuiButtonFlags_MouseButtonRight`. How the drag feels is part of the DGX Spark walkthrough, which has not been performed. |
| (v) advisory sentences byte-pinned in fixed join order; wrap plans at 340·us and 400·us with every new cell < 340; controls stay enabled | **PASS** | `testRegionTransitions`: whole-string pins for each combination in fixed join order (all five bbox sentences at once, the component-outline sentence "A region selects no cell of the component's voxel outline; the solve drops its watts.", an empty advisory with no regions), the three tool hints and the face-load wetting note; `testComponentOutlineRegions`: the L's notch region reports {32, 0} cells, and overlapped regions are not called empty. `cryostudio::plate_panel_model`: the region header row {120, 101, 37, 65} plans {0, 0, 0, 1} at 340 and {0, 0, 0, 0} at 400, the Q6 advisor pair shares a line at 340 and 400, the Geometry combo is sized from its label, and every cell is < 340. Controls are never disabled (by inspection of `plate_viewport.cpp`). |
| (vi) result rows present-IFF `loadPlacements`; an unresolved region ⇒ tone Warning naming only fired codes; every new constant `isRegisteredCode` | **PASS** | `cryostudio::results_panel_model`: rows absent when the engine optional is absent and present-empty when empty; an unresolved region row has `tone == Warning` and names only `SOURCE_BODY_REGION_EMPTY`; each row names only the codes whose message quotes its own key (`region "<key>"`, `source "<key>"`), so qualified twins "hot" and "b.hot" stay distinct; `LOAD_FACE_UNWETTED` appears only on a rect row whose source is a face load other than -z; a +z or side-face load gets no junction row. The engine side of that contract is pinned in `plate::heat_region` and `plate::load_face` (the quoted-key wording). `cryostudio::region_editor_model` checks the six placement constants with `isRegisteredCode`. |
| (vii) `geometry_panel.cpp:71` untouched; fresh-import load face still `NegY` | **PASS** | `git diff 88a0354 -- native/apps/cryostudio/ui/platelab/geometry_panel.cpp` is empty; `cryostudio::window_staging` pins the fresh `--import-stl` default at `-y` and the struct default at `NegZ`. |
| (viii) `cryostudio::determinism_guard` green; no `*_ENGINE_VERSION` bump | **PASS** | Green in the 185/185 run, over every file under `ui/platelab`; `NATIVE_ENGINE_VERSION` and `COUPLED_ENGINE_VERSION` unchanged (D-E14-15 row). |
| Demo (owner rule): import an assembly STL, tag a component as a die, click a 60 W hot-spot region onto its top face, click a 30 W load onto the plate's +z face, solve, read both placement rows, confirm the advisory names the wetted-area delta | **OPEN — interactive** | Headless equivalents: the assembly run solves the same fixture (region `hot` 60 W on 100 cells, `top-load` 30 W on 100 cells, `LOAD_FACE_UNWETTED` reporting 100 faces and 0.0001 m²), and `testOwnerAwareLoadCommit` and the region commit pin the gesture results. **OPEN — the owner's DGX Spark interactive walkthrough has not been performed.** |
| Handed over by M5: `LoadPlacementResult::key` for a region is the bare region id, so two bodies with a "hot" region collide in a keyed lookup | **RESOLVED (2026-10-28)** | The engine qualifies only colliding keys (`<bodyId>.<regionId>`, then `#2`, `#3`); the app makes authored ids unique across bodies; non-colliding designs are byte-identical. `plate::component_body` `regionKeysStayUnique`: a +z rect "hot" plus regions "hot" and "die2.hot" on body "die" and an empty "hot" on "die2" emit the keys `hot`, `die.hot`, `die2.hot`, `die2.hot#2`, the empty region's warning names `region "die2.hot#2"`, and a lone region keeps its bare key. The UI matches each warning on the key it quotes (`cryostudio::results_panel_model`). The two hazards M5 recorded in `pick3d_model.hpp` (the pre/post-solve side-face datum split, and `cadPreviewBounds` not being the datum) are closed: authoring picks CAD surfaces against the plate mesh's bbox min and `checkLoadPlacement` converts that datum itself (D-E14-7 row). |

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
| ~~Narrow-layout button wrap~~ | **CLOSED 2026-10-28** | `controls_panel.cpp` now measures the second `SmallButton` with `plateSmallButtonWidth` and wraps it with `plateRowWrapBefore`, the E5β idiom. `cryostudio::plate_panel_model`: the pair "Use 0.125 mm" / "Keep 0.125 mm" (about 118 and 128 px) shares a line at 340 and 400 and the second button wraps at 240. |
| Component flush with the plate's f32 top | **PASS (2026-10-28)** | `recommendVoxelSize`'s component branch applies the engine's f32 edge tolerance (a layer is added only when an overhang exceeds `\Delta x \cdot 10^{-6}`), so a flush component no longer projects a phantom layer: `app::voxel_advisor` projects 28,800 cells (60×60×8) where the ungated projection gave 32,400. |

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
| ~~`npm run goldens:check` clean exit 0~~ | **CLOSED 2026-10-16** — all 48 goldens match on Windows/Node 24.17.0; `npm run gates:web` exits 0. No fixtures were regenerated. The original Node 22 provenance mismatch is historical. |
| ~~M2 (x) second half: GPU vs CPU ≤ 1e-3 K on a **+z face load**~~ | **CLOSED 2026-09-27** — `gpu::plate_load_face_parity`. See the M2 (x) row and §C3d. |
| M5 demo: interactive hover walkthrough | Model/headless coverage only. Windows app launch/close succeeded on 2026-10-16, but two Vulkan-window capture timeouts prevented mouse-driven inspection. |
| Q6 demo: interactive card walkthrough | Model/headless coverage and successful launch/close; the 2026-10-16 capture limitation also prevented this walkthrough. |
| ~~Supercritical-specific body test~~ | **CLOSED 2026-10-28** — `plate::load_face` `channelsUpperComponentAllPhases` runs a component body through a coupled supercritical solve (and two-phase and single-phase) on a CoolProp-free rig, and `cryostudio::solver_thread` `checkBodyPowerTableSpan` (CoolProp) builds the supercritical band from a 900 W component body. The rig does not exercise real-fluid property tables (2026-10-28 list). |
| GPU-backend body+channels parity | Not run; not in M0's acceptance. |
| ~~LOOP-STATION refusal for bodies+channels~~ | **CLOSED 2026-09-27** — lifted at `native/libs/coupled/src/plate_loop.cpp:185` (the arm is gone; the replacing comment records why). Every other station refusal is untouched and still gated: flooded pool, bath, solve-for, empty branches, missing table. New gate **(m)** in `coupled::plate_loop` (`native/libs/coupled/tests/plate_loop_test.cpp:873-988`): a one-branch/one-station R134a loop whose station is the sample plate carrying ONE 20×20×2 mm die at 100 W and NO rects — `ok`, **zero** loop-level warnings, `plateSolves == 1`, station `duty == plate.channels->duty` (`==`) at **100.00154990134078 W**, `dP == totalDP` at **97.019235297476627 Pa**, `powerRequested == 100.0`, the per-body readout present (`cellCount == 800`, `appliedPower == 100.0`, `grid.nz == 10`, TpeakBody **283.73998136480571 K**, TmatingAvg **282.607380057885 K**, Tmax **283.73998136480571 K**), and `SOURCE_BODY_MODE_UNSUPPORTED` absent. The gate additionally proves the equivalence the refusal was breaking: the station's plate is **bitEqualF32** to the standalone `simulatePlate` run of the same input, with `Tmax`/`Rjc`/duty/body readout `==` and warnings identical in content AND order. `coupled::coupled_golden` (7 cases) and `coupled::coupled_parallel` re-run unchanged. The stale `simulate_prep.hpp:571` comment that still claimed the loop refuses was corrected with it. |
| ~~D-E14-16 eps-convention audit~~ | **CLOSED 2026-10-16** — independent audit of face loads, regions, body overlap, rasterizer extraction, picking and advisor rounding found no mismatch. See the merge-readiness record above. |
| Q1 fixture unit mismatch (observation, not a defect) | `native/tests/fixtures/modules/legacy_cli/box-plate.stl` is authored in **metres** (0.060 × 0.050 × 0.020) because the legacy CLI `--mesh` path does not rescale, while `importStlIntoApp` unconditionally applies `scaleMesh(1e-3)`. So that fixture cannot double as an `--import-stl` demo — it collapses sub-voxel to `NO_SOLID_VOXELS`. **Pre-existing and unrelated to the loadFace default**: reproduced identically on the Q1 lane binary without the fourth-door fix. |
| Plan prose vs M2 (v) | The plan estimates the wetting effect at "about 1.3 %" (a per-face conductance figure); the realized whole-plate Tmax response is **6.30 K**, ~24 % of the junction rise. Somebody should decide whether the prose wants updating. |
| **DGX Spark interactive walkthrough** (M4 demo, M6 demo, M5 hover, Q6 card) | **OPEN.** The owner's walkthrough has not been performed on any host. The model and headless checks, the CLI assembly run and the 2026-10-16 launch/close on Windows are substitutes, not that gate. It subsumes the M5 and Q6 walkthrough rows above. |
| **Lateral-protrusion boundary** (`SOURCE_BODY_COMPONENT_OUTSIDE_GRID`) | **OPEN for owner review.** A component must stay inside the plate's XY lattice and is refused, never clipped; extending XY would retranslate every plate-local load and channel datum. Recorded as accepted in the 2026-10-28 list; the boundary itself awaits the owner's decision. |
| **GPU battery on the final tree** | **NOT RE-RUN.** The NVIDIA driver on the verification box does not respond. `gpu::plate_component_body_parity` and the rest of the battery last ran at `ca4175e` (15/16 on the RTX 5080); the engine, app and UI changed after that. M4 (viii)'s GPU half needs a box with a working driver; the PR touches neither `native/shaders/**` nor `libs/conduction/src/vk/**`, so `scripts/native/run-gpu-gates.ps1` is not otherwise mandatory. |
| **Web gates on the final tree** | **NOT RE-RUN.** No Node on the verification box. `git diff 88a0354 -- src validation package.json package-lock.json` is empty, so nothing the 2026-10-17 web result ran on has changed. |
| **`gpu::plate_couple_parity` 0.5 mm byte-replay** | **Inherited, still open.** Fails its 0.5 mm same-device byte-replay assertion; reproduced at base `88a0354` per the PR body, so it is not E14's. Cause not established; the gate and its tolerance are unchanged. Not re-run on the final tree. |
| **UI copies of engine preflight arithmetic** (audit finding F48, scoped out) | `buildPlacementPreview` still repeats the engine's cap, per-column layer allowance and IHS/box layer counts, and `loadPlanRefusal` repeats the two plan-view load guards (see the 2026-10-28 list). They go when `libs/plate` exports a public preflight. The region predicate copy is already gone (`heatRegionGeometryValid`). |
| **"Load a mesh…" strings that do not show the empty-plate reason** (audit finding F52, GUI half) | The run, auto-propose and loop tooltips and the load-map note now show `AppState::emptyPlateImportReason` (`038663d`; `cryostudio::plate_panel_model`), and the plate and transient CLIs print it (`cryostudio::component_no_plate_refusal`, `cryostudio::component_no_plate_refusal_transient`). The Geometry and channels hints, the results empty line and the transient gate followed in `5bb7f95` (`cryostudio::plate_panel_model`, `results_panel_model`, `transient_view_model`). Only `AppState::loopRunBlocker` ("no mesh loaded", `app_state.cpp`) still reads as if nothing were imported. Recorded, not fixed. |
| **`cryostudio::solver_thread` transient race pin is timing-dependent** | Reported by two lanes: `checkTransientMailbox` (cancel A, submit B) failed and then polled for ten minutes or more when the test ran alone on an idle box, and did the same with a binary built before any lane edit; it passed inside the full battery (185/185). Reproduced on 2026-10-28 with MSVC 14.51: run alone, the base `88a0354` binary and the final-tree binary both fail "race pin: the first completion is march A's" and "cancel(A) -> submit(B) leaves A CANCELLED" (a lost cancel lets A march its full 480-step schedule past the test's wait loops). Pre-existing in the transient cancel path, which E14 does not touch; not fixed here. |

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
emulation `q'' \cdot R'' = 892857.1428571428 \times 55e-6 = 49.1071 K` ✓ the plan's number, in its correct form.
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

### C3d — M2 (x) second half: GPU vs CPU on a **+z FACE LOAD**

```
ctest --test-dir native/build/dev-linux-gcc -L gpu -R plate_load_face_parity --output-on-failure
# or directly:
native/build/dev-linux-gcc/libs/plate/plate_load_face_gpu_parity_test
```

Rig = the M2 (v) rig **verbatim**: the 60×60×8 mm sample plate, copper 390, `AllExceptBase`,
`hCoolant` 5000, `Tcoolant` 300, one 20 × 20 mm `LoadFaceDir::PosZ` rect at 200 W,
`tolerance = 1e-12`. Run at TWO resolutions on purpose — the sample plate at dx = 1 mm is 28,800
cells, **below** the shipped GPU multigrid floor `kMgMinCoarseN = 30000`, so it degenerates to the
Chebyshev apply and would be a vacuous test of the DEFAULT preconditioner; dx = 0.5 mm (230,400
cells) clears the floor. This is `couple_gpu_parity_test.cpp:212-228`'s reasoning applied to a face
load.

```
E14/M2 (x) +z FACE LOAD GPU-vs-CPU parity (gpu — NVIDIA GB10 [precond=mg l<=4 nu=1 nuc=12 as=4 ac=200 nmin=30000] [chunk=twotier f=10 p=50])
  gates: |dT|inf <= 1e-03 K on the f32 field, Tmax/Rjc/TbaseAvg <= 1e-09 relative on the f64 scalars
REALIZED 1.0mm(cheb)    |dT|inf = 0 K over 23200 finite cells — the published f32 field is BIT-IDENTICAL across backends (observed, not gated)
REALIZED 1.0mm(cheb)    Tmax cpu 330.42546764327255  gpu 330.42546764326363  rel 2.700886e-14
REALIZED 1.0mm(cheb)    Rjc  cpu 0.12364102516540328  gpu 0.12364102516538907  rel 1.149364e-13
REALIZED 1.0mm(cheb)    TbaseAvg rel 8.752461e-15   iterations cpu=351 gpu=150   cells=28800 (mg=0)
REALIZED 1.0mm(cheb)    placement row: rect/top cells=400 landedArea=0.00039999999999999996 fluxDensity=500000.00000000006 wettedArea=0.0051199999999999996
REALIZED 0.5mm(mg)      |dT|inf = 3.051758e-05 K over 185600 finite cells (gate 1e-03, headroom 32.8x)
REALIZED 0.5mm(mg)      Tmax cpu 330.43993792699462  gpu 330.43993792738866  rel 1.192467e-12
REALIZED 0.5mm(mg)      Rjc  cpu 0.12417562957179996  gpu 0.12417562957372752  rel 1.552282e-11
REALIZED 0.5mm(mg)      TbaseAvg rel 1.186793e-12   iterations cpu=721 gpu=50   cells=230400 (mg=1)
REALIZED 0.5mm(mg)      placement row: rect/top cells=1600 landedArea=0.00039999999999999996 fluxDensity=500000.00000000006 wettedArea=0.0051199999999999996
```

**Gates, and why these two tiers.** The published field is gated at M2 (x)'s own **1e-3 K**; the
**f64** scalars Tmax / Rjc / TbaseAvg are gated at **1e-9 relative**, the tier
`load_face_test.cpp`'s `kMirrorRjcRelTol` already applies to those same two scalars (they are
computed from the f64 solution at `simulate_prep.hpp:180-231`, before the f32 publish, so unlike
the FIELD they can carry a band tighter than an f32 ULP). Realized worst across both cases:
**1.552282e-11** relative (Rjc at 0.5 mm) — **64× inside** the 1e-9 tier; the other five scalar
comparisons sit between 8.75e-15 and 1.19e-12, i.e. 840× to 10⁵× inside it. Nothing was weakened
to get there, and nothing had to be: the GPU path honours a face load without qualification.

**Hand check of the 0.5 mm field number.** 3.051758e-05 K is exactly 2⁻¹⁵ = one f32 ULP at 330 K
(2⁸ · 2⁻²³ = 3.0517578125e-05), i.e. the two backends' published fields differ by at most a single
last-place bit — the floor the f32 contract allows, not a convergence gap.

**What is actually gated besides the two numbers** (a parity gate agrees trivially if the load
never landed, or landed on the BOTTOM — the shipped convention this lane exists to break): the
placement row is pinned `==` per case (400 cells at 1 mm, 1600 at 0.5 mm, both 4.0e-4 m² landed,
depthSpan 1), `appliedPower == 200.0`, `LOAD_FACE_UNWETTED` fires exactly once on each backend (the
D-E14-8 mask engaged on the +z face — a `-z` load would not do this), `energyBalance.relError <
1e-8`, the finite-cell count of the comparison is pinned `==` (23,200 / 185,600), the
`loadPlacements` row and `wettedArea` are `==` across backends, and the GPU is byte-identical
against ITSELF on a same-device rerun. Cross-backend byte identity is **observed and printed, never
gated** — the GPU CG iteration count is chunk-quantized (cpu 351 vs gpu 150; cpu 721 vs gpu 50), so
the trajectory may legitimately differ and round elsewhere.

**Surprise worth recording:** at dx = 1 mm the two backends agree to **zero ULP on every one of the
23,200 finite cells** despite taking 351 vs 150 iterations. The f32 publish quantizes away a f64
disagreement of order 1e-12 relative, so bit-identity here is the f32 contract hiding a real (tiny)
difference — which is exactly why the f64 scalars carry the tight gate and the field does not.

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
| Q2 outline fidelity (M4) vs stack fidelity (follow-on epic) | **done (outline); stack fidelity stays the follow-on epic** | M4 delivered in PR #74 and audited 2026-10-28: a component body places exactly its CAD voxel outline at `p1-in-matrix` fidelity (M4 table). The CAD bonus works through the export-to-STL path (the assembly demo); STEP stays unscheduled (D-E14-12). The owner's walkthrough of the result is still open. |
| Q3 region power in watts | **done** | D-E14-4; oversubscription refuses (`plate::heat_region`). |
| Q4 no separate 2-D face-patch region kind | **done** | A one-layer region IS the face patch; no second kind added. |
| Q5 M0 inside E14 | **done** | M0 merged; two dies on a channelled cold plate demoed in §C1. |
| Q6 smallest die feature the product must resolve | **tooling done; the TARGET NUMBER is still unset** | The advisor makes the cost of any target computable (§C5), but the owner has not stated the target resolution the product must hit. Still open. |
| Q7 modal placement tool vs modifier-key gesture | **done (modal); interactive confirmation OPEN** | M5 confirmed the modal toggle stays the right call (no Workshop interaction state machine is inherited). M6 ships Orbit / Place region / Place load: an armed left-drag authors, a right-drag always orbits, a disarmed left-drag is the shipped orbit (`cryostudio::region_editor_model` `testPlacementGestureModel`, the `placementOrbitDrag` truth table). How the drag feels has not been tried by hand: the DGX Spark walkthrough has not been performed. |
