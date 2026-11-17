# E18 plate authoring — status and evidence

Kickoff: [PLAN-E18-kickoff.md](../PLAN-E18-kickoff.md).
Specs: [docs/specs/](../specs/README.md), with the [Software plan](../specs/plan/software-plan.md)
and the [reference-case sheet](../specs/plan/reference-case-ansys-twin.md).

E18 opened on 2026-11-17 under the owner's instruction to execute the phase-1 and phase-2 plan with
coding agents. No step has been built. Every row below carries command-verified evidence (a ctest
name with its pass line, a vitest count, a byte or SHA comparison read from a run on the build
machine), never a report copied from a pull request. Header diffs to the [F]-owned contract headers
are listed in the kickoff's E18-F1 table, not here.

Build machine: Linux aarch64, GCC 13.3, CMake 3.28, Ninja 1.11, Node 22.22, native preset
`dev-linux-gcc`. `_WIN32` code is only compile-checked here; `release.ps1`, `run-gpu-gates.ps1` and
the `native-msvc` check run on the owner's Windows machine before anything merges to main; web
goldens regenerated here are re-minted on win32/node24 before main. Integration branch:
`agent/e17-e18-integration`.

States: NOT STARTED, IN PROGRESS, IN REVIEW, MERGED (into the integration branch), BLOCKED. A row
leaves NOT STARTED only with a dated entry in the evidence log. Merging to main is the owner's.

## Baseline

Main at `195252e`, recorded before any E17 or E18 change.

| Gate | Command | Result |
| --- | --- | --- |
| Native ctest (`dev-linux-gcc`) | `ctest --test-dir native/build/dev-linux-gcc --output-on-failure` | 242 of 243 pass in 79 s, GPU-labelled tests included. One recorded baseline exception: `plate::adaptive_channels` fails before any change with "Curved channel section is nonconvex; branch/pocket topology is unqualified". |
| Web gates | `npm run gates:web` | PASS on main at `195252e` (exit 0, 908 s). Typecheck and lint clean; vitest 135 files, 2069 tests passed; `goldens:check` reports all 48 goldens match, 17 byte-identical and 31 through the off-environment tolerance gate (linux/node22 against win32/node24). `npm ci` installed the dependencies from the lockfile without changing it. Log kept on the build machine at `/home/jiachengliu/cryo-baseline/gates-web.log`. |

## Milestone ledger

| Step | Scope | Tier | State | Verified evidence |
| --- | --- | --- | --- | --- |
| 2B.1 | α · Port frame fix, both engines | [O] | MERGED (PR #89) | 2026-11-17: bug reproduced first (centred waterblock, Uniform solve → `CHANNEL_PORT_UNMATCHED`); `resolveChannelPorts` in both engines; `plate::label`, `plate::singlephase_unit`, `app::app_state`, `cryostudio::solver_thread` pass; native battery 242/243 (only `plate::adaptive_channels`, the baseline exception); wincross PASSED; `gates:web` PASSED (2072 tests, all 48 goldens match). All 48 web expected files regenerated: version strings only, numbers moved in none. They are now minted on linux/node22 and all 48 need re-minting on win32/node24 before anything merges to main. See the evidence log. |
| 2B.2 | α · Ports follow the plate | [O] | NOT STARTED | — |
| 2B.3 | α · Probe and box sizing | [O] | IN REVIEW | 2026-11-17: `portBoxFromFacePick` and `PortPickResult` in `plate_geometry`; acceptance test 5 passes in `app::plate_geometry` (the five spec picks, plus open bore, footprint cap and clamp, odd parity, translated frame, and probed ports feeding channel 0 through `resolveChannelPorts`); negative control fails it; native battery 245/245; wincross PASSED. Review fix `be39c2e`: the probe ray is clamped into the bbox, so a double pick on the outer edge refuses "no cavity" instead of "through the plate"; gates re-run, 245/245 and wincross PASSED. See the evidence log. |
| 2B.4 | α · Viewport tools and overlay | [O] | NOT STARTED | — |
| 2B.5 | α · Checks and Channels card | [O] | NOT STARTED | — |
| 2B.6 | α · Web warning, docs, manual pass | [S] | NOT STARTED | — |
| 2C.1 | β · Measurement module | [O] | MERGED (PR #87) | `plate::thin_features` passes (tests 1 and 2 in full, plus the module half of test 3 against the Uniform voxelizer's grid); `app::voxel_advisor` passes unedited on the moved `cryo::plate::floorToTwoSigFigs`; native gate 243 of 244 with only `plate::adaptive_channels` failing; wincross compile check passed. See the evidence log. |
| 2C.2 | β · Uniform integration and codes | [O] | NOT STARTED | — |
| 2C.3 | β · Adaptive integration | [O] | NOT STARTED | — |
| 2C.4 | β · Headless fixture and e2e | [O] | NOT STARTED | — |
| 2C.5 | β · Battery, timing, docs | [O] | NOT STARTED | — |
| 2C.6 | β · Hand-off check with 2D | [O] | NOT STARTED | — |
| 2D.1 | γ · Duct module | [O] | NOT STARTED | — |
| 2D.2 | γ · Momentum rewrite | [O] | NOT STARTED | — |
| 2D.3 | γ · h field and transition | [O] | NOT STARTED | — |
| 2D.4 | γ · Result plumbing | [O] | NOT STARTED | — |
| 2D.5 | γ · Self-golden | [O] | NOT STARTED | — |
| 2D.6 | γ · Re-pins and qualification | [O] | NOT STARTED | — |
| 2D.7 | γ · UI, release notes, docs, review | [O] | NOT STARTED | — |
| 2A.1 | δ · Generator core | [O] | NOT STARTED | — |
| 2A.2 | δ · File block and lowering | [O] | NOT STARTED | — |
| 2A.3 | δ · Create, apply and carry | [O] | NOT STARTED | — |
| 2A.4 | δ · Native UI | [O] | NOT STARTED | — |
| 2A.5 | δ · Web preservation | [O] | NOT STARTED | — |
| 2A.6 | δ · End-to-end gate and docs | [O] | NOT STARTED | — |
| 2E.1 | ε · RunRecord module | [O] | NOT STARTED | — |
| 2E.2 | ε · Fingerprints | [O] | NOT STARTED | — |
| 2E.3 | ε · Recording and persistence (2E-a) | [O] | NOT STARTED | — |
| 2E.4 | ε · History UI (2E-a) | [O] | NOT STARTED | — |
| 2E.5 | ε · SweepRunner (2E-b) | [O] | NOT STARTED | — |
| 2E.6 | ε · Sweep window | [O] | NOT STARTED | — |
| 2E.7 | ε · Headless sweep and docs | [O] | NOT STARTED | — |
| 2F.1 | ζ · Issue extraction and shared constant | [O] | NOT STARTED | — |
| 2F.2 | ζ · Panel model | [O] | NOT STARTED | — |
| 2F.3 | ζ · Authoring renderer | [O] | NOT STARTED | — |
| 2F.4 | ζ · Custom-fluid editor | [O] | NOT STARTED | — |
| 2F.5 | ζ · Property preview | [O] | NOT STARTED | — |
| 2F.6 | ζ · Results, plot and Apply | [O] | NOT STARTED | — |
| 2F.7 | ζ · Web note (separate PR) | [S] | NOT STARTED | — |
| 2F.8 | ζ · Docs, review, walkthrough | [O] | NOT STARTED | — |
| V1 | Validation · Reference case: sheet, STL and test matrix | Owner | NOT STARTED | — |
| V2 | Validation · ANSYS twin: 8 pressure-drop and 3 load points | Owner (ANSYS engineer) | NOT STARTED | — |
| V3 | Validation · Predict bridge into the harness's predicted CSVs | [O] | NOT STARTED | — |
| V4 | Validation · First comparison, today's model against the twin | [O], owner reads | NOT STARTED | — |
| V5 | Validation · Twin comparison with the corrected model (gate 2, first pass) | [O], owner reads | NOT STARTED | — |
| V6 | Validation · Bench pack with predictions filed in advance | [O] | NOT STARTED | — |
| V7 | Validation · Bench campaign (gate 2, final) | Owner and the rig | NOT STARTED | — |

## Evidence log

Each step appends one dated subsection here when it has evidence, headed
`### <step ID> — <date>`. It names the branch, the base commit and the pull request, then lists
every command it ran with the output that proves the row (pass lines, counts, byte or SHA
comparisons), and says which gates were not run here and why. Entries are append-only; a later
correction is a new entry.

### 2C.1 — 2026-11-17

Branch `agent/e18/2c.1-measurement-module`, based on `agent/e17-e18-integration` at `1b864f5`. No
pull request yet: the orchestrator opens it after review.

Built: `native/libs/plate/include/cryo/plate/thin_features.hpp` and `src/thin_features.cpp`
(`ThinFeatureMeasurement`, `ThinFeatureGroup`, `measureThinFeatures`, `classifyThinFeatures`,
`kMinCellsAcross = 2`, `floorToTwoSigFigs`), the CMake entries, the new test
`native/libs/plate/tests/thin_features_test.cpp` (ctest `plate::thin_features`, labels
`cpu;plate`), and `native/libs/app/src/voxel_advisor.cpp` calling `cryo::plate::floorToTwoSigFigs`
in place of its local copy, moved with identical arithmetic (`pow10` renamed `exactPow10`,
`positiveFinite` inlined; same exact power-of-ten reconstruction). The kept-probe rule is
`t + \epsilon < k_{min}\,h` with `k_{min} = 2`; the recommendation is
`\mathrm{floor_{2sf}}\left(\frac{t + \epsilon}{2}\right)`, where `floorToTwoSigFigs` is the floor
to two significant figures.

Commands and the lines relied on:

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`
  then `ninja -C native/build/dev-linux-gcc -j 8`: clean build, no warning under `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::thin_features|app::voxel_advisor|plate::determinism' --output-on-failure`:
  `plate::thin_features ... Passed`, `plate::determinism_guard ... Passed`, `app::voxel_advisor ... Passed`.
  The test prints `plate::thin_features: all checks passed`. It covers test 1 (one Wall group holding
  both fin side faces, minimum `t` within `10^{-8}` m of `4.0 \times 10^{-4}` m, location x in 9.8 to
  10.2 mm), test 2 (one Gap group at `3.0 \times 10^{-4}` m within `10^{-8}` m; rotated fin within 1 %
  of 0.4 mm; zero groups for the 20 x 20 x 3 mm box; two measurements of the fin compare equal), and
  the module half of test 3 classified against `voxelize()`'s own grid: fin Lost at 1 mm with a
  0.2 mm recommendation, Unresolved at 0.3 mm, silent at 0.15 mm; the 0.4 mm sheet Lost at 1 mm with
  no solid voxel; samplePlate Unresolved (none Lost, thinnest 2 mm) at 2 mm and silent at 1 mm. Also
  the budget (half the needed tests gives `skipped` with no probes; exactly enough completes) and
  `floorToTwoSigFigs` bit-exact cases.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native`:
  `native build OK`, `99% tests passed, 1 tests failed out of 244`, `Total Test time (real) =  75.25 sec`,
  `baseline exception still failing (expected on this platform): plate::adaptive_channels`,
  `native ctest gate PASSED`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4`: `wincross compile check PASSED`;
  its log shows `src/thin_features.cpp.obj`, `plate_thin_features_test.exe`, `voxel_advisor.cpp.obj` and
  `app_voxel_advisor_test.dir/tests/voxel_advisor_test.cpp.obj` built.
- Scratch timing, not a gate: `cpu-evap.stl` (5934 triangles, scaled to metres) measures in 0.03 s with
  671,043 of the 20,000,000 triangle tests and 7178 probes. Classified against its own 1 mm grid it
  gives 70 groups, most of them 0.019 mm Lost gaps between coincident-but-separate faces of the
  assembly. That count is for 2C.5 and D-E18-4, not a finding of this step.

Environment note. The first native gate run failed `cryostudio::region_editor_model` ("the scan
found the header's constants"). It is not caused by this change: that test builds a path from
`__FILE__`, and its object in this worktree's build tree (compiled at 05:10, before this step began)
had been compiled through ccache with `CCACHE_BASEDIR=/home/jiachengliu/cryo-wt`, which the gate
wrapper exports, so `__FILE__` was the relative `../../apps/cryostudio/tests/region_editor_model_test.cpp`
and did not resolve from the test's working directory. Recompiling that one object without
`CCACHE_BASEDIR` put the absolute path back, the test passed, and the second gate run above passed.
No source was changed for it. Any worktree whose objects are compiled under the gate wrapper can
hit the same failure.

Review fixes, 2026-11-17 (review of `aee7f49`). The 2C.1 checkbox in `docs/PLAN-E18-kickoff.md` is
unticked again: ticking it is for whoever merges the step. The nearest-hit tie rule in
`thin_features.cpp` is now anchored on the minimum hit distance, not on the running choice: among
every hit with `s \leq s_{min} + \epsilon_{tie}` the smallest triangle index wins, so the chosen hit is
a function of the hit set alone and no longer of the traversal order or the BVH layout. The
traversal stack and the candidate list are reused across probes instead of allocated per ray.
Re-run after the fixes:

- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::thin_features|app::voxel_advisor|plate::determinism'`:
  `100% tests passed, 0 tests failed out of 3`.
- The reviewer's scratch edge-case probe, relinked against the new library, gives the same results
  as before (translated fin Lost at 0.2 mm, subdivided fin one group of 40 triangles, two fins with a
  0.3 mm gap one Lost Gap and two Unresolved Walls, stacked boxes zero groups, budget 0 skipped with
  0 tests).
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native`: `native build OK`,
  `99% tests passed, 1 tests failed out of 244`, `Total Test time (real) =  69.32 sec`,
  `baseline exception still failing (expected on this platform): plate::adaptive_channels`,
  `native ctest gate PASSED`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4`: `wincross compile check PASSED`.

Not run: the web gate (no file under `src/`, `validation/`, `scripts/` or the package files
changed). Not built in this step: warning codes, message text, `preparePlate` and Adaptive
integration (tests 3 to 9 via `simprep::preparePlate` and later), which belong to 2C.2 to 2C.6.

### 2B.1 — 2026-11-17

Branch `agent/e18/2b.1-port-frame-fix`, from `agent/e17-e18-integration` at `1b864f5`. The pull
request is opened by the orchestrator after review.

**Step 0, reproduce (before any engine change).** Added `centredImportPortsResolve` to
`app_state_test.cpp` (spec 2B test 6(a)): the waterblock imported with `meshImport.center = true`,
auto-proposed ports, Uniform set explicitly, 0.5 mm voxels, a Uniform `simulatePlate` with the
constant-cp liquid table. On the unfixed code:

- `ctest --test-dir native/build/dev-linux-gcc -R 'app::app_state$' --output-on-failure` →
  `FAIL: centred import: Uniform solve feeds the channel (no CHANNEL_PORT_* fallback) — CHANNEL_PORT_UNMATCHED CHANNEL_UNFED`.
  Reproduced.

**After the fix and the bumps.**

- `ctest ... -R 'app::app_state$|plate::label$|plate::singlephase_unit|cryostudio::solver_thread'`
  → `100% tests passed, 0 tests failed out of 4`. Test 3 (the single-phase stamp check in
  `solver_thread_test.cpp`, compared with `cryo::E7_SP_ENGINE_VERSION` by name) passes with no
  edit to that check.
- Negative control: with `meshMin` forced to (0, 0, 0) in `singlePhase/couple.cpp` only, the
  same ctest run gave `FAIL: translation: translated run feeds the channel ... CHANNEL_PORT_UNMATCHED`
  and `FAIL: centred import: Uniform solve feeds the channel ...` (`0% tests passed, 2 tests failed
  out of 2`). The file was restored and rebuilt before the gates.
- `npx vitest run` on `label.test.ts`, `plate.test.ts`, `tec/contracts.test.ts`,
  `singlePhase/couple.test.ts`, `singlePhase/smoke.e2e.test.ts`, `supercritical/smoke.e2e.test.ts`
  → `Test Files 6 passed (6)`, `Tests 41 passed (41)`.

**Goldens.** Before any code change, `node scripts/generate-goldens.mjs --write --force` wrote
48 files; they were copied to a scratch directory outside the repo and the tree was restored
(`git checkout -- validation/golden/expected`, status clean). After the fix and the bumps,
`npm run goldens:gen` → `Wrote 48 golden(s).` A comparison of each new file against the scratch
copy, with the three old and new version strings mapped to one token: 0 byte-identical,
48 version string only, 0 numbers moved. So no number moved because of the fix; every difference
from the committed win32/node24 files is the platform header, the version strings and the
platform drift that `goldens:check` already accepted at baseline (31 of 48 through its tolerance
gate).

Version string only (48), all under `validation/golden/expected/wasm-cpu/`:
`coupled-cascade-r404a-r1150-chf`, `coupled-loop-infeasible-at-zero`,
`coupled-singlestage-loopgenerous-junction`, `coupled-singlestage-r290-jet-chf`,
`coupled-singlestage-r290-jet-fromcycle-chf`, `coupled-sole-source-cascade`,
`coupled-sole-source-defaultvapor`, `cycle-cascade-r404a-r23-lines`,
`cycle-single-r134a-seg8-suction`, `cycle-single-r134a-txv-noline`,
`cycle-single-r290-captube-lines`, `cycle-single-r290-flooded`, `demo1-system`,
`demo1-workshop-routed`, `demo2-system`, `plate-bath-dryice`, `plate-bath-ln2-overdriven`,
`plate-bath-ln2-pot`, `plate-bath-novec-closed`, `plate-bath-water-vac`, `plate-e0-a100-contact`,
`plate-e0-sample-200w`, `plate-e0-solvefor-a100`, `plate-e1-detached-solid`,
`plate-e1-sample-r134a`, `plate-e1-sample-synthetic`, `plate-e1-solvefor-synthetic`,
`plate-e8-a100-lidded-ihs`, `plate-e8-aeb-ihs`, `plate-e8-flooded-ihs-r1150`,
`plate-e8-threadripper-ihs`, `plate-e9-dynpool-pulse`, `plate-e9-gamma-film`,
`plate-e9-pulse-keyframes`, `plate-e9-step-junction`, `plate-e9-tieback-constant`,
`plate-flooded-charge`, `plate-flooded-jet-capped-r404a`, `plate-flooded-jet-partialflood-r404a`,
`plate-flooded-jet-solvefor-chf-r404a`, `plate-flooded-r134a`, `plate-flooded-solvefor-chf-r1150`,
`plate-sc-sco2-mild`, `plate-sc-sco2`, `plate-sp-waterblock`, `plate-tec-e0`, `plate-tec-flooded`,
`plate-tec-runaway` (each `.json`).

Numbers moved: none.

All 48 are now minted on linux/node22 and need re-minting on win32/node24 before anything merges
to main (`node scripts/generate-goldens.mjs --write --force`); listed under "Outstanding for the
owner" in the kickoff. No hand-authored case, tolerance gate or native module fixture was edited.

**Gates of record.**

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` →
  `native build OK`, `99% tests passed, 1 tests failed out of 243`, `baseline exception still
  failing (expected on this platform): plate::adaptive_channels`, `native ctest gate PASSED`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` →
  `[763/763] Linking CXX executable apps/cryostudio/cryostudio_design_lower_jet_test.exe`,
  `wincross compile check PASSED`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 web` → typecheck and
  lint clean, `Test Files 135 passed (135)`, `Tests 2072 passed (2072)`, `All 48 goldens match. ✓`,
  `web gates PASSED`. The check compares against the files regenerated here, so it reports no
  byte differences; against the win32/node24 originals it would be a tolerance gate.

Not run here: GPU gates (no shader or `libs/conduction/src/vk` change), `release.ps1`,
`run-gpu-gates.ps1` and the `native-msvc` check (owner's Windows machine).

### 2B.3 — 2026-11-17

Branch `agent/e18/2b.3-probe-box-sizing`, based on `agent/e17-e18-integration` at `32c63f8`. No
pull request yet: the orchestrator opens it after review.

Change-table rows this step owns, worked out from build step 3 ("portBoxFromFacePick with
app::plate_geometry cases"), the kickoff line and the "Picking" section, written down before any
edit:

- `native/libs/app/include/cryo/app/plate_geometry.hpp` — declare `portBoxFromFacePick` and
  `PortPickResult`.
- `native/libs/app/src/plate_geometry.cpp` — implement the inward probe and box sizing.
- `native/libs/app/tests/plate_geometry_test.cpp` — probe cases on the waterblock mesh (acceptance
  test 5).
- `native/libs/app/CMakeLists.txt` — link `app_plate_geometry_test` to `cryo_plate`
  (`generateWaterblockMesh`).

Left untouched as other steps' rows: `carryPortsWithDatum` and the trigger table (2B.2), the
viewport tools, `portClickRefusal`, `portCommit` and the overlay (2B.4), the port checks, the
Adaptive verdict and the Channels card (2B.5), and the web warning, docs and `CLAUDE.md` lines
(2B.6). The refusals that need the CAD plan (tilted face, source-body owner, IHS slab, overlap with
the other port) belong to `portClickRefusal` in 2B.4; this step supplies the two the probe itself
decides ("no void under the point", "a void reaching the opposite face") plus the risk table's
"geometry unreadable here" for odd crossing parity.

Built: `cryo::app::portBoxFromFacePick(mesh, bounds, face, point, w, h)` returning
`PortPickResult` (plate-local `std::optional<cryo::PortBox> box`, a `PortPickRefusal` code and its
one-line `reason`, the merged crossing depths, and the void interval and depth), plus
`portPickRefusalText` and `kPortProbeMergeM = 1e-7`. `bounds` is the
`std::array<std::array<double, 3>, 2>` the viewport geometry already carries, `face` is
`cryo::LoadFaceDir`, and `w` and `h` run along the face's two in-plane axes in ascending world
order (D-E14-7), as `placementGesture` already measures them. The probe projects each triangle on
the face plane and tests the axis-aligned ray with 2-D barycentric weights (inclusive down to
`-10^{-9}`), so a ray through a shared edge is caught and the merge folds the duplicates. The box
depth is `a + \min\left(\frac{b-a}{2}, \frac{\min(w,h)}{2}\right)` from the face plane. Probe
refusals: `NoCavity` "No cavity under this point. Pick a face over a channel.", `ThroughPlate` "The
cavity under this point runs through the plate. Pick a closed channel.", `Unreadable` "Geometry
unreadable here. Pick a nearby point." (odd crossing count), `InvalidPick` "Pick a point on a plate
face." (non-finite or non-positive input, degenerate bounds, point off the bbox in the face plane).

Commands and the lines relied on:

- `ninja -C native/build/dev-linux-gcc -j 8` (CMake re-ran for the `CMakeLists.txt` edit): clean
  build under `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::plate_geometry' --output-on-failure` →
  `1/1 Test #157: app::plate_geometry ... Passed`, `100% tests passed, 0 tests failed out of 1`.
  The spec's five picks: +z at (5, 10) mm → box x 2.5-7.5, y 7.5-12.5, z 4-8 mm; -x at (y 10, z 4)
  → x 0-4.5 mm; +z at y = 1 → `NoCavity`; -z at (5, 10) → z 0-4 mm; a slab with a through slot →
  `ThroughPlate`; all to `\pm 10^{-9}` m. Added cases: an open bore (blind pocket) anchors at the
  mouth (void [0, 4] mm, box z 6-8 mm); a 2 mm footprint caps the depth (z 5-8 mm); a 30 mm
  footprint is trimmed to the bbox (x 0-20 mm); the waterblock without its bottom face refuses
  `Unreadable` with 3 crossings; invalid picks refuse; a centred, lifted copy
  (`translateMesh` by (-30, -10, 3) mm) gives the same plate-local box to `10^{-8}` m (f32 store
  rounding); and inlet (5, 10) and outlet (55, 10) boxes probed on either copy feed
  `fedChannelIds == {0}` with no critical warning through `resolveChannelPorts` on the 0.5 mm
  voxelization.
- Negative control: with the crossing merge removed and the depth cap replaced by
  `a + \frac{b-a}{2}`, the test binary printed `FAIL: probe -x (y 10, z 4): box x 0-4.5 mm ...
  max(29.999999 ...)`, `FAIL: probe +z down an open bore ... no box` and `FAIL: probe +z, 2 mm
  footprint ...` (exit 1). The file was restored and the test passed again before the commit.

**Gates of record** (on the committed code, `91991d7`):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 245`, `native ctest gate PASSED`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` →
  `[211/211] Linking CXX executable apps/cryostudio/cryostudio_design_lower_bath_test.exe`,
  `wincross compile check PASSED`.

Not run: `npm run gates:web` (no change under `src/`, `validation/`, `scripts/` or the package
files); GPU gates (no shader or `libs/conduction/src/vk` change); `release.ps1`,
`run-gpu-gates.ps1` and the `native-msvc` check (owner's Windows machine). Not verified here: probe
robustness on real STEP-derived meshes (the spec's own "Not verified" item); the viewport call site
is 2B.4's. No [F]-owned contract header changed, so no E18-F1 row. `plate_geometry.hpp` calls
itself an "[F]-OWNED CONTRACT (E3/N7.0)" in its banner, but the kickoff's E18-F1 lists only
`app_state.hpp`, `graph_types.hpp` and `types.hpp`, and the spec's change table assigns this
declaration to 2B; recorded for the [F] review.

**Review fix, 2026-11-17** (`be39c2e`, on top of `19e3b36`). The reviewer approved with one
should_fix: a pick accepted within `10^{-7}` m outside the bbox cast its ray through the unclamped
point, so a double pick on the plate's outer edge (x = 60 mm on the waterblock, a few nm past the
f32 mesh extent) met no triangle and was refused `ThroughPlate`. Changes:

- `plate_geometry.cpp`: the ray now runs through the pick point clamped into the bbox on the two
  in-plane axes; the footprint is still centred on the unclamped point and clamped on its own.
- Zero crossings still refuse `ThroughPlate`, not `NoCavity`: the spec's through-slot pick in
  acceptance test 5 is exactly that case (hole walls parallel to the ray are skipped, the top and
  bottom faces are cut away, so the ray meets no surface). The code comment now says so.
- `plate_geometry.hpp`: the 2B.3 block comment says the probe is native-only with no `geometry.ts`
  counterpart (D-E18-8). Comment only; no declaration changed.
- `plate_geometry_test.cpp`: +z picks at (60, 10), (5, 20) and (60, 20) mm on the waterblock, each
  first checked to lie past the f32 bbox max, give crossings [0, 8] mm and refuse `NoCavity`.
  Negative control: with the ray left unclamped all three cases print `FAIL: probe +z on the bbox
  max edge ... The cavity under this point runs through the plate.` (exit 1); restored, the test
  passes.

The reviewer's note on recessed faces (a single ray from the bbox plane sees the air above a
stepped face as an open bore) follows the spec's Picking text and is left to 2B.4 and the 2B.5
leak check, as the review says.

**Gates of record** (on `be39c2e`):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 245`, `native ctest gate PASSED (log:
  .gate-logs/native-ctest-20261117-065040.log)`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` →
  `wincross compile check PASSED`.
