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
| 2B.2 | α · Ports follow the plate | [O] | MERGED (PR #96) | 2026-11-17: `carryPortsWithDatum` in `loadmap` (ports shift with the plate bbox minimum on all three axes) called beside `carrySideLoadsWithDatum` in `storeSourceBodies` and `AppState::setMeshImport`; the carry trigger table comment in `loadmap.hpp`; a load-face change on a live import clears both ports with `geometryImportNotice`, undo restores them. Acceptance test 6(b) and 6(c) pass in `app::app_state` (negative control fails them); native battery 247/247; wincross PASSED. Review fixes (`cd8aa18`): the port sentence is neutral and appended to an existing import notice; legacy-migration carry recorded as a follow-up. Round 2 (`b9499e5`): the sentence is not appended a second time. See the evidence log. |
| 2B.2b | α · Follow-up E18-FU2: legacy-bindings migration restores the saved import settings | [O] | MERGED (PR #101) | 2026-11-23, to [F] ruling 20 as amended: the migration in `plate_import.cpp` assigns the saved `meshImport` as `loadDesign` does, and skips the `-y` default, so saved ports and side-face loads come back bit for bit and the notice is the migration notice alone; `cryostudio::plate_import` (5 legacy designs, plate section equal to the embedded-geometry `loadDesign`) fails 12 checks on the PR #101 importer and passes; CLI save keeps ports and loads exactly; native battery 249/249; wincross PASSED. The 2026-11-21 notice-only entry is superseded in part. See the evidence log. |
| 2B.3 | α · Probe and box sizing | [O] | MERGED (PR #93) | 2026-11-17: `portBoxFromFacePick` and `PortPickResult` in `plate_geometry`; acceptance test 5 passes in `app::plate_geometry` (the five spec picks, plus open bore, footprint cap and clamp, odd parity, translated frame, and probed ports feeding channel 0 through `resolveChannelPorts`); negative control fails it; native battery 245/245; wincross PASSED. Review fix `be39c2e`: the probe ray is clamped into the bbox, so a double pick on the outer edge refuses "no cavity" instead of "through the plate"; gates re-run, 245/245 and wincross PASSED. See the evidence log. |
| 2B.4 | α · Viewport tools and overlay | [O] | MERGED (PR #105) | 2026-11-24 (`c7d9e77`): `PlacementTool::Inlet` and `::Outlet` with their hints; `port_placement_model` (`PortEnd`, `portClickRefusal`, `portCommit`, `applyPortPlacement`, `portWireframeEdges`); radios, hidden W field, release dispatch and 12-edge wireframe in the viewport; `placePort` wired in `window_app.cpp` beside `placeLoad`, `channelsAuthorable` from a `generatorActive` fixed at false. Test 7 refusal cases pass in `cryostudio::port_placement_model` (source body, IHS slab through a real CAD pick, overlap with the other port), plus one pick in one shell transaction = one undo step labelled "Place outlet" whose undo restores the ports, and a refused pick marks nothing; negative control fails 9 checks; native battery 251/251; wincross PASSED. GUI checks not run here. See the evidence log. |
| 2B.5 | α · Checks and Channels card | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2B.6 | α · Web warning, docs, manual pass | [S] | NOT STARTED | — |
| 2C.1 | β · Measurement module | [O] | MERGED (PR #87) | `plate::thin_features` passes (tests 1 and 2 in full, plus the module half of test 3 against the Uniform voxelizer's grid); `app::voxel_advisor` passes unedited on the moved `cryo::plate::floorToTwoSigFigs`; native gate 243 of 244 with only `plate::adaptive_channels` failing; wincross compile check passed. See the evidence log. |
| 2C.2 | β · Uniform integration and codes | [O] | MERGED (PR #94) | Tests 3 (`plate::thin_features` via `simprep::preparePlate`), 6 (filter cases in `cpu::golden_support_test`; `plate::system`, `plate::tec_golden_test`, `coupled::coupled_golden`, `app::voxel_advisor` pass with no expected-file edit) and 8 (`cpu::warnings_registry_test`) pass; tie-rule test added and shown to catch an order-dependent rule; native gate 245 of 245; wincross compile check passed. Review fixes (`c2320df`): the cap clause no longer prints the saturation sentinel and the Adaptive line is an offer; native gate 245 of 245 and wincross re-run. See the evidence log. |
| 2C.3 | β · Adaptive integration | [O] | MERGED (PR #97) | 2026-11-17: tests 4 (`plate::adaptive_plate`: straddling fin one THIN_FEATURE_LOST with a Warning diagnostic at x = 2 mm, in-leaf fin refuses E16_GEOMETRY_UNRESOLVED with its prefix kept and `0.4 mm` appended, 0.25 mm one UNRESOLVED) and 5 (`plate::adaptive_rebind`: rebound publish carries LOST once; `cryostudio::solver_thread`: Prepare report Completed with a Warning LOST diagnostic, worldLocation and RefineRegion, found by code; 8 mm box none) pass; negative controls fail them; no stored native golden or fixture changed; native gate 247 of 247; wincross PASSED. See the evidence log. |
| 2C.3b | β · Adaptive two-cell rule counts cell widths along the probe ([F] ruling 21, amended) | [O] | MERGED (PR #102) | 2026-11-23 (Linux, `a03cc9c`): Adaptive unresolved when `S + \epsilon / h_{min} < 2`, `S = \sum_i \ell_i / h_i`; test 4(c) restored (one UNRESOLVED, `S = 1.6`); Uniform/Adaptive parity for 1.1-cell straddles and one- and two-cell aligned walls moved by whole leaves and off a non-zero origin; e16 pins the four pool presets silent (`S = 1.999999`, `t = 5.999997` mm) and 14900k warning once (`S = 1`); e16 output identical to the PR #102 head apart from thin warnings and time; native gate 249 of 249; wincross PASSED. Review fixes `266dd34`: the mixed-probe test again guards the second-pass LOST path (mutation-checked), the 14900k pin checks its text, aligned-wall Uniform parity at both origins; native gate 249 of 249, wincross PASSED. The 2026-11-21 leaf-count evidence is superseded. See the evidence log. |
| 2C.4 | β · Headless fixture and e2e | [O] | MERGED (PR #108) | 2026-11-24 (Linux, `c5c9d4e`): `cryostudio::plate_e2e_thin` passes (both runs exit 0; one THIN_FEATURE_LOST at Warning naming the 0.4 mm wall at (10, 13.33, 5) mm, 1 mm voxels and 0.2 mm; no other thin code; 20 x 20 x 9 grid; the two dumps byte-identical); the STL is one watertight 36-triangle shell (every directed edge paired, `V - E + F = 2`, signed volume 1248 mm³); negative controls (0.2 mm voxel, design without the saved `-z` load face) fail it; native battery 250/250; wincross PASSED. See the evidence log. |
| 2C.5 | β · Battery, timing, docs | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2C.6 | β · Hand-off check with 2D | [O] | NOT STARTED | — |
| 2D.1 | γ · Duct module | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2D.2 | γ · Momentum rewrite | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2D.3 | γ · h field and transition | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2D.4 | γ · Result plumbing | [O] | NOT STARTED | — |
| 2D.5 | γ · Self-golden | [O] | NOT STARTED | — |
| 2D.6 | γ · Re-pins and qualification | [O] | NOT STARTED | — |
| 2D.7 | γ · UI, release notes, docs, review | [O] | NOT STARTED | — |
| 2A.1 | δ · Generator core | [O] | IN REVIEW | 2026-11-24 (Linux, `f7e0fdf`, then `6b883e9` for E18 [F] ruling 27, then `3a8dc61` for the re-review, then `accb9a8` for the round-2 review): `cold_plate_generator.{hpp,cpp}` with `ColdPlateSpec`, the float breakpoint-grid emitter, role-derived bands bounded to the mouth section and padded by `kPortBandPad` (1 µm), named validation errors printed in fixed notation, each breaking value and its limit at a shared figure count so the value reads on the failing side and the printed limit passes, a length within 1 pm of zero as 0, and the JSON block; `plate::cold_plate_generator` passes tests 1 (unedited: Adaptive parallel N = 1 to 3 and three larger plates qualify with one channel per bore, the 3-pass serpentine refuses `UnsupportedTopology`), 2 (Uniform 8 and 1 components, all fed, no leak or unmatched, also on eight plates off the cell lattice that the old bands failed in seven of; mouths in their bands after 100 x 70 mm) and 3 (geometry, byte-equal regeneration, mesh hash pins unmoved, 14 named errors, 11 message-format, 6 derived-limit, 2 zero-floor and 3 channel-width cases, JSON); negative controls fail it; native battery 256/256; wincross PASSED. Three per-environment hash pins for Windows. See the evidence log. |
| 2A.2 | δ · File block and lowering | [O] | IN REVIEW | 2026-11-24 (Linux, `4456e0c`): `plate.generator` (`ColdPlateGeneratorBlock`: a version-1 spec or the verbatim text) written after `meshImport` and before `geometry`, patched in place with unknown keys kept, reset and adopted by `loadDesign`, copied by `copyPlateAuthoring`; a block with no embedded geometry regenerates the plate in `loadDesign` and `lowerDesign`, embedded geometry wins with a Regenerate notice, an unreadable block is kept verbatim and lowering refuses it without geometry; tests 5 (`app::document_revision`: two family rows plus the commit, undo, block-only and Parallel-firstPass cases) and 6 (`app::geometry_document`: key order, byte-equal app and lowering meshes, version-99 subtree byte-equal, both patterns) pass, and negative controls fail them; absent block: 29 committed designs save byte-identical and 27 solve to byte-identical dumps against the 2A.1 binary; native battery 256/256; wincross PASSED. Review fixes (`ed1d9ce`): a replaced unreadable or serpentine block is written whole, the app follows lowering's sample-sentinel precedence, lowering names the version from its JSON text; native battery 256/256 and wincross PASSED again. See the evidence log. |
| 2A.3 | δ · Create, apply and carry | [O] | IN REVIEW | 2026-11-24 (Linux, `516b712`): `createColdPlate` (default spec, single-phase water, derived bands, a centred 200 W die only when the plate has no load, creation ids `cold-plate-parallel` Adaptive 0.5 mm and `cold-plate-serpentine` Uniform 0.5 mm with a notice) and `applyColdPlateGenerator` (invalid spec returns its error and changes nothing; one `setPlateMesh` bump; bands re-derived; `carryFootprintByCentre` in `loadmap` moves top/bottom loads, the IHS block and analytic bodies by half the footprint change and names overhanging and side-face loads); one `markUserEdit` each; generator guard in `carryPortsWithDatum`; clear in `setPlateMesh` and `importPlateMesh`; the void invariant generalised to N components; `app::cold_plate_state` (test 4) passes and five negative controls fail it; native battery 257/257; wincross PASSED. Review fix (`76973d4`): `copyPlateAuthoring` drops `generatorNotice`, so undo, redo and cancel leave no stale notice (new check in test 4); battery 257/257 and wincross PASSED again. Follow-ups for [F] or 2A.4/2A.6 are listed in the evidence log. See the evidence log. |
| 2A.4 | δ · Native UI | [O] | NOT STARTED | — |
| 2A.5 | δ · Web preservation | [O] | ON HOLD (E17 [F] ruling 31) | — |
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
| 2F.7 | ζ · Web note (separate PR) | [S] | ON HOLD (E17 [F] ruling 31) | — |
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

### 2C.2 — 2026-11-17

Branch `agent/e18/2c.2-uniform-integration`, based on `agent/e17-e18-integration` at `32c63f8`. No
pull request yet: the orchestrator opens it after review.

**Change-table rows that belong to this step** (written before any edit). The spec lists changes by
file; step 2 ("preparePlate call, registry and registry test, compareWarningSets filter and
golden_support_test, sheet-plate and samplePlate cases") owns these rows, plus the items carried
from 2C.1 and its review:

- `native/libs/plate/include/cryo/plate/thin_features.hpp` and `native/libs/plate/src/thin_features.cpp`
  (modify): the "message text" and "budget" parts the 2C.1 entry deferred, namely the three code
  names, the Uniform warning text (thinnest group, kind, `t`, location in mm, `h`, recommendation,
  count of others; the total-cell cap and the Adaptive offer) and THIN_FEATURE_CHECK_SKIPPED; plus
  the 2C.1 review carry-over that makes the BVH leaf padding cover the ray test's barycentric slack.
- `native/libs/plate/tests/thin_features_test.cpp` (modify): acceptance test 3 through
  `simprep::preparePlate` (fin at 1, 0.3 and 0.15 mm, the 0.4 mm sheet refusal, samplePlate at 2 and
  1 mm), and the 2C.1 review carry-over: a tie-rule test through the public interface (one mesh
  measured twice, triangle order permuted so the BVH differs, probes hitting shared edges and
  vertices, hit indices mapped back).
- `native/libs/plate/src/simulate_prep.hpp` (modify): measure and classify between the `vox.ok`
  check and the NO_SOLID_VOXELS guard; push the warnings into `prep.warnings`.
- `native/libs/core/src/warnings_registry.cpp` and `native/tests/warnings_registry_test.cpp`
  (modify): the three codes and severities; acceptance test 8.
- `native/tests/support/golden.cpp` and `native/tests/golden_support_test.cpp` (modify): the
  `compareWarningSets` filter; acceptance test 6 (filter cases).

Not this step: `adaptive_plate.{hpp,cpp}`, `adaptive_plate_test`, `adaptive_rebind_test`,
`solver_thread_test` (2C.3); the fixtures, `plate_e2e_thin.cmake` and its CMake registration (2C.4);
`docs/PLAN-v2.md` and `docs/RELEASE-NOTES.md` (2C.5). `native/libs/plate/CMakeLists.txt` and
`voxel_advisor.cpp` were done in 2C.1 and need no change here.

**Built.** `thin_features.hpp` gains the three code names (`kThinFeatureLostCode`,
`kThinFeatureUnresolvedCode`, `kThinFeatureCheckSkippedCode`) and
`uniformThinFeatureWarnings(const PlateSimInput&, const ThinFeatureMeasurement&, const std::vector<ThinFeatureGroup>&)`,
implemented in `thin_features.cpp`: CHECK_SKIPPED (Info) alone when the budget ran out, else at
most one LOST and one UNRESOLVED (Warning), each naming the thinnest group of its outcome (kind,
`t`, location in mm, `h`, the recommendation `\mathrm{floor_{2sf}}\left(\frac{t + \epsilon}{2}\right)`, the
count of others). When `voxelGridEstimate` over the mesh bounding box at the recommendation exceeds
the total cell cap (`maxTotalCells`, else `MAX_TOTAL_CELLS`), the text names the cap and offers
Adaptive only when `adaptivePlateCapabilityIssue` is null. `preparePlate` measures and classifies
against `vox.grid` between the `vox.ok` check and the NO_SOLID_VOXELS guard. The registry carries
`THIN_FEATURE_LOST {Warning}`, `THIN_FEATURE_UNRESOLVED {Warning}`, `THIN_FEATURE_CHECK_SKIPPED {Info}`
beside IHS_THIN_GRID. `compareWarningSets` drops an actual entry whose code starts with
`THIN_FEATURE_` when the expected side has no entry with that code, and nothing else. From the 2C.1
review: the BVH box padding is now `(4 \cdot 10^{-9} + 10^{-9})\,\mathrm{span}`
(`kBvhPadSpanFraction = 4 * kBarycentricSlack + 1e-9`), which covers the
`2 \cdot \mathrm{slack} \cdot \mathrm{span}` an accepted hit can lie outside its triangle's bounds,
and `testTieRulePermutation` measures a 12 x 12 x 0.4 mm slab twice, the second time with its faces
reordered (sides, top, bottom; each face keeps its own order, so every tie set keeps its relative
index order). All 32 bottom probes hit a vertex shared by six top triangles and 96 of the 288 top
probes hit a shared bottom edge (both counts asserted); the two traversals spend different triangle-test counts (different BVH); the
328 probes compare equal after mapping indices back.

Messages as the test prints them:

- fin at 1 mm: `Thin wall lost by the voxel grid: a 0.4 mm wall at (10, 13.33, 5) mm is mostly missing from the voxel grid at a voxel size of 1 mm. A voxel size of 0.2 mm or finer resolves it (2 cells across).`
- fin at 0.3 mm: `Thin wall under-resolved: a 0.4 mm wall at (10, 13.33, 5) mm spans fewer than 2 voxels at a voxel size of 0.3 mm. A voxel size of 0.2 mm or finer resolves it (2 cells across).`
- sheet at 1 mm (refusal, before NO_SOLID_VOXELS): `Thin wall lost by the voxel grid: a 0.4 mm wall at (6.667, 13.33, 0.2) mm is mostly missing from the voxel grid at a voxel size of 1 mm. A voxel size of 0.2 mm or finer resolves it (2 cells across).`
- samplePlate at 2 mm: `Thin wall under-resolved: a 2 mm wall at (1, 7.333, 3.333) mm spans fewer than 2 voxels at a voxel size of 2 mm. A voxel size of 1 mm or finer resolves it (2 cells across).`
- fin at 1 mm under a 5000-cell cap: `... That voxel size needs 450000 grid cells, over the total cell cap of 5000. Adaptive meshing with a minimum cell size of 0.2 mm refines only near the feature.`
- a 0.02 mm gap across a 100 x 100 x 5 mm plate at 1 mm (the 0.01 mm recommendation saturates
  `voxelGridEstimate`): `... That voxel size needs more grid cells than the solver supports, over the total cell cap of 2500000. Adaptive meshing with a minimum cell size of 0.01 mm refines only near the feature.`

(Text as of `c2320df`; the review fixes below changed the Lost wording and the cap clause.)

Commands and the lines relied on (code commit `767586a`):

- `ninja -C native/build/dev-linux-gcc -j 8`: clean build under `-Wall -Wextra -Werror` (no new file,
  so CMake was not re-run).
- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::thin_features|golden_support|warnings_registry' --output-on-failure`:
  `100% tests passed, 0 tests failed out of 3`; the test prints the messages above and
  `plate::thin_features: all checks passed`. Test 3: fin at 1 mm exactly one THIN_FEATURE_LOST
  naming `0.2 mm`, the `0.4 mm wall` and `at (10, `, no refusal; 0.3 mm exactly one UNRESOLVED;
  0.15 mm none; the sheet refusal holds NO_SOLID_VOXELS (still last) and THIN_FEATURE_LOST with
  `0.4 mm wall` and `0.2 mm`; samplePlate one UNRESOLVED at 2 mm and none at 1 mm. Test 6 filter
  cases: an unexpected THIN_FEATURE_UNRESOLVED is dropped, a non-thin extra (`MESH_PARITY/warning`)
  still fails, an expected THIN_FEATURE_LOST still reports missing (also when another thin code is
  present), a near-miss prefix is not dropped. Test 8: the three pairs register and
  THIN_FEATURE_LOST at Critical is rejected.
- Negative control, tie rule (temporary edit, restored): choosing the first tied candidate visited
  instead of the smallest index gave `FAIL: tie: permuted triangle order gives the same probes`
  and `first differing probe — source 6 hit 52 vs 51`. A second control with zero BVH padding still
  passes: on these meshes rounding never puts a hit outside its box, so the padding change is the
  guarantee the `nearest()` comment states, not a fix for an observed miss.
- Negative control, filter (temporary edit, restored): with the filter disabled,
  `plate::tec_golden_test`, `plate::flooded_coolprop`, `coupled::coupled_golden` and
  `cpu::golden_support_test` fail; `plate::system`, `plate::solvefor`, `coupled::plate_loop` and
  `coupled::plate_loop_split` pass.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native` on `767586a`:
  `native build OK`, `100% tests passed, 0 tests failed out of 245`,
  `Total Test time (real) =  72.68 sec`, `native ctest gate PASSED`. Its log shows
  `plate::system`, `plate::tec_golden_test`, `coupled::coupled_golden`, `plate::flooded_coolprop`,
  `app::voxel_advisor`, `cryostudio::plate_e2e_import`, `plate::thin_features`,
  `cpu::golden_support_test` and `cpu::warnings_registry_test` `Passed`. No test or expected file
  was edited apart from this step's own tests.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4` on `767586a`:
  `wincross compile check PASSED`; its log shows `warnings_registry.cpp.obj`, `golden.cpp.obj`,
  `golden_support_test.cpp.obj`, `thin_features.cpp.obj`, `simulate.cpp.obj` and
  `plate_thin_features_test.exe` built.

**Which existing tests now see the warnings.** A temporary stderr trace in `preparePlate` (removed,
not committed) over the whole battery, GPU-labelled tests included, found THIN_FEATURE_* entries in:
`plate::thin_features`, `plate::transient` (UNRESOLVED, 2 mm), `plate::solvefor` (UNRESOLVED, 2 mm),
`plate::tec_golden_test` (UNRESOLVED, 2 mm), `plate::flooded_coolprop` (UNRESOLVED, 3 mm),
`plate::jet_seam` and `plate::component_body` (UNRESOLVED, 1 mm), `coupled::coupled`,
`coupled::coupled_parallel` and `coupled::coupled_golden` (UNRESOLVED and LOST, 3 mm),
`cryostudio::solver_thread`, `cryostudio::transient_golden`, `cryostudio::design_presets`,
`cryostudio::plate_e2e_import` (LOST and UNRESOLVED, 1 mm, the `cpu-evap.stl` import) and
`gpu::plate_component_body_parity`. All pass unedited: the web-golden comparisons go through the
filter, and the rest assert by code or compare a run with a rerun. Stored native goldens, fixtures
and expected files: none changed (`git status` clean after the battery). Byte-compared dumps whose
content now differs from before this step: `cryostudio::plate_e2e_import`'s two canonical dumps
(run against rerun, both carry the new entries, still byte-identical); the spec predicts this
(native byte gates compare a run with a rerun). `plate::system` and `app::voxel_advisor` see no
thin warning at all.

Re-run after `fa94e32` (the tie-rule test now asserts the exact 96 edge hits instead of a lower
bound of 16; no other change):

- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::thin_features' --output-on-failure`:
  `100% tests passed, 0 tests failed out of 1`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native` on `fa94e32`:
  `native build OK`, `100% tests passed, 0 tests failed out of 245`,
  `Total Test time (real) =  62.54 sec`, `native ctest gate PASSED`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4` on `fa94e32`:
  `wincross compile check PASSED`.

Review fixes, code commit `c2320df` (verdict approve; two should_fix items in the warning text):

- The cap clause printed `voxelGridEstimate`'s saturation sentinel as a count (`needs 2147483648
  grid cells` on `cryostudio::plate_e2e_import`). When `est.total > MAX_STRUCTURAL_CELLS` it now
  says `needs more grid cells than the solver supports`. New case in `testUniformWarningText`: a
  0.02 mm gap across a 100 x 100 x 5 mm plate (estimate at 0.01 mm asserted to saturate) warns
  once, recommends `0.01 mm`, says `more grid cells than the solver supports` and contains neither
  `2147483648` nor `2147483647`; the 5000-cell cap case now asserts `needs 450000 grid cells, over`.
- The Adaptive offer promised a resolution "within the cap" that nothing checks. It now reads
  `Adaptive meshing with a minimum cell size of X mm refines only near the feature.`; the
  `cap: the line offers Adaptive` check matches the new text (the edit the review asked for), and
  a new check rejects `within the cap`.
- Review note taken: a Lost wall now `is mostly missing from the voxel grid` and a Lost gap
  `is mostly filled solid`, matching the over-half-of-midpoints rule.
- Review notes recorded, not changed here: `mmText`'s `%g` exponent form for residues near zero
  (cosmetic, deterministic); the cap clause checks only the total cap, not `maxSolidCells` or grid
  augmentation (the spec words it as the total cap; for 2C.5 or later); `golden.hpp`'s doc comment
  does not mention the THIN_FEATURE_* filter (`golden.hpp` is not in the change table; for 2C.5);
  a grazing hit whose `s` carries a large rounding error can still make pruning layout-dependent
  (rare corner); the measurement's per-`preparePlate` cost and the `cpu-evap.stl` false-alarm
  count (59 LOST gaps, 3 UNRESOLVED walls) are 2C.5's, for D-E18-4.

Commands and the lines relied on:

- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::thin_features' -V`:
  `plate::thin_features: all checks passed`, `100% tests passed, 0 tests failed out of 1`.
- `cryostudio::plate_e2e_import`'s dump after the battery: the LOST line ends `That voxel size needs
  more grid cells than the solver supports, over the total cell cap of 2500000. Adaptive meshing
  with a minimum cell size of 0.0092 mm refines only near the feature.`
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native` on `c2320df`:
  `native build OK`, `100% tests passed, 0 tests failed out of 245`,
  `Total Test time (real) =  61.99 sec`, `native ctest gate PASSED`
  (log `native-ctest-20261117-070410.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4` on `c2320df`:
  `wincross compile check PASSED` (log `wincross-20261117-070519.log`).
- No stored golden, fixture or expected file changed.

The last commit on the branch is this docs-only evidence commit.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed; the web engine does not get this feature). Not built in this step: Adaptive integration,
the headless fixture and e2e, the PLAN-v2 amendment and release note (2C.3 to 2C.5). The timing of
the extra measurement inside repeated `preparePlate` calls (solve-for, coupled searches) and the
false-alarm count on `cpu-evap.stl` are 2C.5's.

### 2B.2 — 2026-11-17

Branch `agent/e18/2b.2-ports-follow-plate`, based on `agent/e17-e18-integration` at `3aa23d3`. No
pull request yet: the orchestrator opens it after review.

**Change-table rows that belong to this step** (worked out from build step 2, the kickoff line and
the "Data model and datum" and "Carry trigger table" sections, written down before any edit):

- `native/libs/app/include/cryo/app/loadmap.hpp`: declare `carryPortsWithDatum(AppState&,
  nextBodies, nextHidden)`, the same arguments as `carrySideLoadsWithDatum`, and add the carry
  trigger table comment.
- `native/libs/app/src/loadmap.cpp`: implement it and call it in `storeSourceBodies` beside
  `carrySideLoadsWithDatum`. No generator check (2A adds that guard in its own pull request).
- `native/libs/app/src/app_state.cpp`: `setMeshImport` carries ports on hide/show and clears both
  ports with a notice on a load-face change.
- `native/libs/app/tests/app_state_test.cpp`: the datum-carry and load-face cases (acceptance test
  6, parts (b) and (c)); part (a) is 2B.1's and already there.

Left to other steps: `resolveChannelPorts` and the version bumps (2B.1, merged), the probe (2B.3,
merged), the viewport tools, refusals and overlay (2B.4), the port checks, the Adaptive verdict,
the Channels card and the generator lock (2B.5), and the web warning and docs (2B.6). No
[F]-owned contract header is in this step's rows.

Built:

- `cryo::app::carryPortsWithDatum(AppState&, nextBodies, nextHidden)`, declared in `loadmap.hpp`
  beside `carrySideLoadsWithDatum` with the same arguments. Called before the store changes: it
  measures the plate's bbox minimum (every visible, untagged component, the selection
  `resolveSourceBodyComponents` makes for the solve) over the one component array the store holds,
  for the old and the new tag and hidden lists, and shifts each port by the difference (a box's min
  and max, a sphere's centre; a radius or box size never changes). While no plate geometry remains
  the datum is the minimum of every component, as for the side-face loads. No-op without a live
  import or without ports. No generator guard. It never marks an edit or bumps the revision: its
  callers already do.
- In `loadmap.cpp`, `plateBottomZ` and `assemblyFloorZ` are now the z of two new three-axis helpers
  (`plateBoundsMin`, `assemblyMin`), over the same vertices, so the side-face carry is unchanged.
- `storeSourceBodies` calls it beside `carrySideLoadsWithDatum` when the component tags or the
  hidden list change (tagging, releasing, `applySourceBodies`).
- `AppState::setMeshImport`: a changed hidden list calls it beside `carrySideLoadsWithDatum`; a
  changed load face on a live import, with a port set, clears both ports and sets
  `geometryImportNotice` (as first built: "Load face changed, so the plate was rotated and the
  inlet and outlet ports were cleared. Place them again, or undo to restore them."; changed in
  review, see "Review fixes" below). A centre toggle moves nothing.
- The carry trigger table comment in `loadmap.hpp`: the datum shift row (`carryPortsWithDatum` and
  `carrySideLoadsWithDatum`), 2A's generator resize row (`carryFootprintByCentre`, plate centre,
  D-E18-1, marked not built yet), the load-face row (ports cleared with a notice) and the centre
  toggle row (nothing moves), and "No carry function moves an item a second time."

Resolved here, small: the spec says `setMeshImport` "clears both ports and sets
`geometryImportNotice`" on a load-face change. It does so only with a live import (without one
`setMeshImport` stores the settings and rotates nothing, and `importPlateMesh` resets them on a
first import) and only when a port is set (so no notice says ports were cleared when there were
none). Both cases are pinned by the test. The spec's open question 1 (clear or rotate) has no
recommendation and D-E18-10 lists it open for the owner; this step builds the spec's design text,
which clears.

Tests added to `app_state_test.cpp`, beside 2B.1's `centredImportPortsResolve`:

- `portsFollowTheDatum` (6(b)): a plate, a die below it that also overhangs `-x` and `-y`, and a
  bracket beside it, imported as three components; a box inlet and a sphere outlet. Tagging the die
  moves the solve mesh minimum (`meshBounds(plateInput()->mesh).min`) in y and z, and port + minimum
  is unchanged to `10^{-12}` m for both ports; the box keeps its size and the sphere its radius;
  `documentDirty()` is true after the carry with nothing else called. Hiding the bracket from the
  Geometry card moves the minimum in x, and the ports follow to `10^{-12}` m. Showing it, releasing
  the die and showing the die return the datum and the ports to their first values. A centre toggle
  moves no port; on a centred import a hide re-centres the assembly and the port stays fixed to the
  plate component to `10^{-9}` m (f32 re-centre rounding).
- `loadFaceChangeClearsPorts` (6(c)): the waterblock imported with auto-proposed ports. A centre
  toggle leaves the ports and the notice alone. Inside `beginPlateEdit`/`commitPlateEdit` (1B's
  `markUserEdit` does not exist on this branch) the load face changes to `+z`: one undo step, both
  ports cleared, the notice set and different from before, `documentDirty()` true.
  `undoPlateEdit` restores the load face, both ports exactly and the earlier notice, and
  `documentDirty()` is false again. With no ports set a load-face change adds no notice; without a
  live import the ports stay.

Commands and the lines relied on:

- `ninja -C native/build/dev-linux-gcc -j 8`: clean build under `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::app_state$' --output-on-failure` →
  `1/1 Test #148: app::app_state ... Passed`, `100% tests passed, 0 tests failed out of 1`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::'` → `100% tests passed, 0 tests failed out
  of 47`.
- Negative control: with `carryPortsWithDatum` returning at once and the load-face clear disabled,
  `app::app_state` printed `FAIL: ports datum (6b): tagging the die leaves port + plate bbox minimum
  unchanged to 1e-12 m`, `FAIL: ports datum: hiding a component keeps every port's world position
  to 1e-12 m`, `FAIL: ports datum: on a centred import a hide keeps the port fixed to the plate
  (f32 re-centre)` and `FAIL: load face (6c): both ports cleared, geometryImportNotice set`
  (`0% tests passed, 1 tests failed out of 1`). Both files were restored and the test passed again
  before the commit.

**Gates of record** (on the committed code, `106dfc4`, with the working tree clean):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 247`, `Total Test time (real) =
  93.14 sec`, `native ctest gate PASSED (log: .gate-logs/native-ctest-20261117-095822.log)`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` →
  `[330/330] Linking CXX executable apps/cryostudio/cryostudio_design_lower_jet_test.exe`,
  `wincross compile check PASSED` (log `wincross-20261117-100003.log`).

The last commit on the branch is this docs-only evidence commit.

Not run: `npm run gates:web` (nothing under `src/`, `validation/`, `scripts/` or the package files
changed); GPU gates (no shader or `libs/conduction/src/vk` change); `release.ps1`,
`run-gpu-gates.ps1` and the `native-msvc` check (owner's Windows machine). Not verified here: the
GUI path (the Geometry card's hide toggle and load-face selector showing the notice); acceptance
test 12 is 2B.6's manual script. No [F]-owned contract header changed, so no E18-F1 row:
`loadmap.hpp` carries no [F] banner, and `app_state.hpp` is untouched (its `setMeshImport` doc
comment still names only the side-face carry).

**Review fixes — 2026-11-17** (reviewer verdict approve; two should-fix findings):

1. Fresh import over a design with ports. The GUI (`geometry_panel.cpp`) and headless
   (`plate_import.cpp`) import paths apply the `-y` load-face default through `setMeshImport`
   right after `importPlateMesh`, so the clear runs there too: loading the waterblock preset and
   importing a new STL clears the preset's ports. The clear is kept (the ports were authored
   against other geometry), but the notice was wrong: it replaced "Geometry is embedded when this
   project is saved." with a claim that the user rotated the plate, and offered an undo that, in
   the GUI, rolls back the whole import. In `cd8aa18` the sentence is now "The load face changed,
   so the inlet and outlet ports were cleared; place them again." and is appended (after one
   space) to a non-empty `geometryImportNotice` instead of replacing it. New case in
   `loadFaceChangeClearsPorts`: waterblock preset with ports, fresh `importPlateMesh`, then
   `setMeshImport` with `-y`; the ports are cleared, the notice starts with the import notice and
   carries the port sentence, and does not say "rotated". Negative control: with `setMeshImport`
   from `833c50d` the case printed `FAIL: load face (fresh import): the import notice is kept and a
   neutral port sentence appended — Load face changed, so the plate was rotated ...`. If the owner
   would rather keep ports on a fresh import, that is a change at the two import call sites, not in
   this step.
2. Legacy-bindings migration (`plate_import.cpp`, `--accept-legacy-bindings`). It runs
   `importPlateMesh` (which empties the hidden list) and then restores the saved hidden list with
   `app.setMeshImport(savedImport)`, which now also calls `carryPortsWithDatum`; the saved ports
   were authored with that hidden list already applied, so the carry moves them (reviewer's probe:
   inlet min x 0.002 m became -0.010 m). The same call has carried side-face loads wrongly since
   E14, and a migration that also resets the load face would now clear the ports. Not fixed here:
   `plate_import.cpp` is not in 2B's change table. **Proposed follow-up for the orchestrator or
   [F]** (like E18-FU1): in the legacy branch restore `savedImport` without the carry or the clear
   (assign `app.plate.meshImport = savedImport`, then `refreshSourceBodyGeometry`, as `loadDesign`
   does), with a `plate_import_test` case that has a saved port, a saved side-face load and a saved
   hidden list. The `cpu-evap-import` fixture has no ports, so `cryostudio::plate_e2e_import` does
   not catch it.

Notes taken: 6(b) now also isolates the port in its dirty check (a saved state, then
`carryPortsWithDatum` with a hidden list that is never stored, reads dirty; putting the ports back
reads clean). Spec open question 1 (clear or rotate) still needs [F]'s provisional ruling at
merge; nothing for the implementer.

Commands on `cd8aa18` (working tree clean):

- `ctest --test-dir native/build/dev-linux-gcc -R 'app::app_state$' --output-on-failure` →
  `100% tests passed, 0 tests failed out of 1`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 247`, `Total Test time (real) =
  68.26 sec`, `native ctest gate PASSED (log: .gate-logs/native-ctest-20261117-100858.log)`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` →
  `[84/84] Linking CXX executable libs/app/app_app_state_test.exe`, `wincross compile check
  PASSED` (log `wincross-20261117-101011.log`).

The last commit on the branch is the docs-only commit that adds this paragraph.

**Review fixes, round 2 — 2026-11-17** (reviewer verdict approve; one should-fix finding):

1. The port sentence repeated. `geometryImportNotice` is reset only by `importPlateMesh`,
   `loadDesign` and the rebind path, so re-placing the ports and changing the load face a second
   time appended the same sentence again. In `b9499e5` `setMeshImport` appends it only when the
   notice does not already contain it. The fresh-import case of `loadFaceChangeClearsPorts` now
   checks the sentence appears once after the `-y` clear, then re-places auto-proposed ports,
   changes the load face to `+x`, and checks that both ports are cleared and the notice is
   unchanged, with the sentence exactly once. Negative control: with `setMeshImport` from `cd8aa18`
   the case printed `FAIL: load face (repeat): the port sentence appears exactly once — Geometry is
   embedded when this project is saved. The load face changed, so the inlet and outlet ports were
   cleared; place them again. The load face changed, so the inlet and outlet ports were cleared;
   place them again.`; the fix was restored and the test passed again before the commit.

Still open for the orchestrator or [F] at merge, unchanged: the legacy-migration follow-up (item 2
of round 1) and the provisional ruling on spec open question 1.

Commands on `b9499e5` (working tree clean):

- `ctest --test-dir native/build/dev-linux-gcc -R 'app::app_state$' --output-on-failure` →
  `100% tests passed, 0 tests failed out of 1`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 247`, `Total Test time (real) =
  60.89 sec`, `native ctest gate PASSED (log: .gate-logs/native-ctest-20261117-101508.log)`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` →
  `[84/84] Linking CXX executable libs/app/app_app_state_test.exe`, `wincross compile check
  PASSED` (log `wincross-20261117-101614.log`).

The last commit on the branch is the docs-only commit that adds this paragraph.

### 2C.3 — 2026-11-17

Branch `agent/e18/2c.3-adaptive-integration`, based on `agent/e17-e18-integration` at `3aa23d3`. No
pull request yet: the orchestrator opens it after review.

**Change-table rows that belong to this step** (written before any edit). Step 3 of spec 2C
("Measure-once parameter, partition lookup, diagnostics, publish append, refusal suffix;
adaptive_plate, adaptive_rebind and solver_thread tests. No edit to preparePlateReport") owns:

- `native/libs/plate/include/cryo/plate/adaptive_plate.hpp` (modify):
  `AdaptivePlatePreparation::thinWarnings`; a trailing, defaulted
  `std::shared_ptr<const ThinFeatureMeasurement>` parameter on `prepareAdaptivePlate` (null means
  measure).
- `native/libs/plate/src/adaptive_plate.cpp` (modify): measure once per `simulateAdaptivePlate`
  before the pass loop; classify a successful preparation against `p.partition` and `p.solid`
  through a `std::map` keyed by (level, i, j, k); Warning `preparationDiagnostics` with
  `worldLocation` and `RefineRegion`; `publishAdaptivePlate` appends `thinWarnings`; the geometry
  refusal appends the nearest group's thickness and a minimum cell size after its unchanged text.
- `native/libs/plate/tests/adaptive_plate_test.cpp` (modify): acceptance test 4 (straddling Lost,
  in-leaf refusal suffix, 0.25 mm Unresolved).
- `native/libs/plate/tests/adaptive_rebind_test.cpp` (modify): acceptance test 5, rebound publish
  carries THIN_FEATURE_LOST once.
- `native/apps/cryostudio/tests/solver_thread_test.cpp` (modify): acceptance test 5,
  `preparePlateReport` returns the Warning diagnostic with `worldLocation` and `RefineRegion`,
  found by code; the existing 8 mm box case has no THIN_FEATURE diagnostic. No edit to
  `solver_thread.cpp`.

Not this step: `thin_features.{hpp,cpp}`, the registry, `golden.cpp` and their tests (2C.1, 2C.2,
merged); the fixtures, `plate_e2e_thin.cmake` and its registration (2C.4); the battery timing, the
`cpu-evap.stl` count, `docs/PLAN-v2.md` and `docs/RELEASE-NOTES.md` (2C.5).

**Built.** `adaptive_plate.hpp`: `AdaptivePlatePreparation::thinWarnings` (`std::vector<SimWarning>`)
and a trailing `std::shared_ptr<const ThinFeatureMeasurement> thinFeatures = nullptr` on
`prepareAdaptivePlate` (forward-declared; null means measure). `adaptive_plate.cpp`:

- `simulateAdaptivePlateImpl` calls `measureThinFeatures(input.mesh)` once, before the pass loop,
  and hands the same `shared_ptr` to every pass. `prepareAdaptivePlateImpl` measures only when
  given none, and only on first use (a successful preparation or a geometry refusal), so early
  refusals cost nothing. Rebinding copies the preparation and never measures.
- A successful preparation classifies against `p.partition` and `p.solid` (`PartitionLeaves`: a
  `std::map` keyed by (level, i, j, k) of every leaf; a point's index at level `L` is
  `\lfloor 2^{L}\,\frac{p - d_{min}}{d_{max} - d_{min}} \rfloor`, clamped; `h` is the leaf's longest
  edge, occupancy its solidity). It stores at most one THIN_FEATURE_LOST and one
  THIN_FEATURE_UNRESOLVED (Warning) in `thinWarnings`, each naming the thinnest group of its
  outcome and counting the others, and pushes one `preparationDiagnostics` entry per warning with
  `severity` Warning, `entityId` "plate", `worldLocation` = that group's location and the
  `RefineRegion` action. A skipped measurement gives THIN_FEATURE_CHECK_SKIPPED (Info) and an Info
  diagnostic with no location or action.
- `publishAdaptivePlate` appends `thinWarnings` to a successful result only. Pool, channels,
  station, rebind and transient frames publish through it from copies of the preparation.
- The geometry refusal, for `GeometryStatus::Unresolved` only, appends
  ` Nearest thin feature: a <t> mm <kind> at (<x>, <y>, <z>) mm; a minimum cell size of <r> mm or finer resolves it (2 cells across).`
  after its unchanged text. The groups are those kept against the pass's minimum cell size; the
  nearest is the one with a probe midpoint closest to the refused region (thinnest first on a tie
  or with no region). Nothing is appended when no feature is thin.
- `preparePlateReport` (`solver_thread.cpp`) is not edited.

Messages as the tests print them:

- (a) `Thin wall lost by the adaptive mesh: a 0.4 mm wall at (2, 2.667, 3.667) mm is mostly missing from the adaptive mesh at a cell size of 1 mm. A cell size of 0.2 mm or finer resolves it (2 cells across).`
- (b) `Adaptive geometry preparation refused. plate: Disconnected surface sheets intersect one minimum-resolution leaf; refine to resolve the wall or gap. Nearest thin feature: a 0.4 mm wall at (1.5, 2.667, 3.667) mm; a minimum cell size of 0.2 mm or finer resolves it (2 cells across).`
- (c) `Thin wall under-resolved: a 0.4 mm wall at (2, 2.667, 3.667) mm spans fewer than 2 cells at a cell size of 0.25 mm. A cell size of 0.2 mm or finer resolves it (2 cells across).`

Commands and the lines relied on (code commit `db4c0aa`):

- `ninja -C native/build/dev-linux-gcc -j 8`: clean build under `-Wall -Wextra -Werror` (no new
  file, so CMake was not re-run).
- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::adaptive|cryostudio::solver_thread|coupled::adaptive' -j 6`:
  `100% tests passed, 0 tests failed out of 10`. `plate::adaptive_plate` prints the three
  messages above and `adaptive plate preparation, slab, sources/contact, dispatch and failure tests passed`.
  Test 4: (a) 4 x 4 x 3 mm base, 0.4 mm fin x 1.8 to 2.2 mm, `minCellSize = maxCellSize = 1` mm:
  the preparation is ok with exactly one LOST and no UNRESOLVED, its LOST diagnostic is Warning
  with `worldLocation` x in 1.8 to 2.2 mm and actions `{RefineRegion}`; `simulatePlate` is ok and
  its warnings hold LOST once. A supplied measurement classifies exactly as one taken in place, a
  supplied skipped measurement gives CHECK_SKIPPED only (so the supplied one is used, not a fresh
  one), and neither changes the mesh or physical fingerprint. (b) fin x 1.3 to 1.7 mm: refusal
  E16_GEOMETRY_UNRESOLVED, message starts `Adaptive geometry preparation refused. plate: `,
  contains ` Nearest thin feature: a 0.4 mm wall at (1.5, ` and `a minimum cell size of 0.2 mm or finer`;
  the refusal diagnostic carries the same text and no thin diagnostic is added; `simulatePlate`
  refuses with the same code and `0.4 mm`. (c) at 0.25 mm: ok, one UNRESOLVED, no LOST. The 8 mm
  box fixture prepares with no thin warning. Test 5: `plate::adaptive_rebind`, case (a) prepared,
  rebound with new power and coolant temperature (thin warnings equal the prepared ones),
  published: LOST once, no UNRESOLVED; the existing 8 x 8 x 4 mm box has none.
  `cryostudio::solver_thread`, case (a) through `preparePlateReport`: completion Completed, the
  THIN_FEATURE_LOST diagnostic found by code is Warning, carries the report's revision,
  `worldLocation` x in 1.8 to 2.2 mm and a RefineRegion action; the existing 8 mm box report has
  no THIN_FEATURE_* diagnostic.
- Negative controls (temporary edits, restored from a copy): with the publish append, the
  diagnostic push and the refusal suffix all removed, `plate::adaptive_rebind` fails
  `2C: the rebound publish carries THIN_FEATURE_LOST once`, `plate::adaptive_plate` fails on the
  (a) diagnostic and `cryostudio::solver_thread` fails both diagnostic checks; with only the publish
  append removed, `plate::adaptive_plate` fails `2C (a): the published result carries THIN_FEATURE_LOST once`;
  with only the suffix removed, it fails `2C (b): the refusal ends with the measured 0.4 mm and a minimum cell size`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native` on `db4c0aa`:
  `native build OK`, `100% tests passed, 0 tests failed out of 247`,
  `Total Test time (real) =  70.61 sec`, `native ctest gate PASSED`
  (log `native-ctest-20261117-100646.log`; it shows `plate::adaptive_plate`, `plate::adaptive_rebind`,
  `cryostudio::solver_thread`, `plate::adaptive_channels`, `plate::adaptive_pool`,
  `coupled::adaptive`, `coupled::adaptive_station`, `cryostudio::e16_defaults` and
  `plate::thin_features` `Passed`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4` on `db4c0aa`:
  `wincross compile check PASSED` (log `wincross-20261117-100804.log`; it shows
  `adaptive_plate.cpp.obj`, `adaptive_plate_test.cpp.obj`, `adaptive_rebind_test.cpp.obj` and
  `solver_thread_test.cpp.obj` built).

**Which existing tests now see the warnings.** A temporary trace in `publishAdaptivePlate` (removed,
not committed) over the whole battery found THIN_FEATURE_UNRESOLVED on published Adaptive results
in `coupled::adaptive_station` (1 mm wall at 1 mm), `coupled::adaptive` (8 mm wall at 8 mm),
`cryostudio::e16_defaults` (2 mm walls at 2 mm; the waterblock's 6 mm walls in 4 mm leaves),
`plate::adaptive_channels` (1 mm walls, 1.87 mm gaps at 1 mm), `plate::adaptive_plate` (sample
plate 2 mm floor at 2 mm; the procedural 2 mm walls at 1 mm; the waterblock at 4 mm) and
`plate::adaptive_pool`; THIN_FEATURE_LOST only in this step's own cases. All pass unedited: none
asserts an exact Adaptive warning list. Stored native goldens, fixtures and expected files: none
changed (`git status` clean after the battery apart from this step's files), and none stores an
Adaptive result. Byte-compared dumps: no headless `cryostudio` run published an Adaptive result
with a thin warning, so no run-against-rerun dump changed content. The `adaptive-hmm` version
string is untouched (the result stamps `AdaptivePlateField::algorithmVersion` by name, as before).

For 2C.5 and D-E18-4, not a finding of this step: on the shipped waterblock (`e16_defaults`), the
published Adaptive result carries THIN_FEATURE_UNRESOLVED for 6 mm walls whose probe midpoints sit
in 4 mm interior leaves. That follows the rule `t + \epsilon < 2h` with `h` the leaf holding the
midpoint; the minimum cell size cannot fix it there, which is why the Adaptive text names a local
"cell size", not a minimum cell size.

**Correction, 2026-11-23.** Two statements in this entry are wrong about the Waterblock.
Verification of PR #102 measured every Adaptive thin-feature group on the integration tip at
`8904c27`: the shipped Waterblock's published pass carries no thin-feature warning. In
`cryostudio::e16_defaults` the 6 mm walls reported in 4 mm leaves belong to the four pool presets
(`ln2-pot`, `dry-ice-pot`, `novec-immersion`, `water-vacuum-bath`), whose probes cross a 2 mm leaf
for 2 mm and a 4 mm leaf for 4 mm, and the 2 mm walls reported at 2 mm belong to
`thermetery-2hp-404a-14900k`. Read "the waterblock's 6 mm walls in 4 mm leaves" above and below as
"the pool presets' 6 mm walls". [F] ruling 21 was first written on the wrong statement and was
amended on 2026-11-23.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not built in this step: the headless fixture and e2e (2C.4); the battery timing, the
`cpu-evap.stl` count, the PLAN-v2 amendment and the release note (2C.5). The manual GUI script
(test 10, step 5: the marker on the fin) needs the window and is not executed here.

The last commit on the branch is this docs-only evidence commit.

**Review follow-up (2026-11-17).** The review approved `db4c0aa` and `f06026d`. No code changed in
response:

- should_fix, `adaptive_plate_test.cpp:432` and `:457` (unguarded `d->message` and
  `prep.refusal->warnings.front()`): not applied. The file's `check()` (line 19) calls
  `std::exit(1)` on failure, so neither read runs after a failed check. Negative control (a
  temporary edit, restored from a copy): with the THIN_FEATURE_LOST `preparationDiagnostics`
  push removed, `plate::adaptive_plate` exits `Failed` and prints
  `2C (a): Warning THIN_FEATURE_LOST diagnostic located on the fin (x within 1.8-2.2 mm)`. It does
  not crash.
- Carried to 2C.5 with ruling 18: the `mmText` exponent fix must also reach `thinMm` and
  `thinLocation` in `adaptive_plate.cpp`, which copy the private formatters in `thin_features.cpp`.
  The better fix is one formatter exported from `thin_features.hpp` and called by both paths.
- Carried to 2C.5's timing: `thinRefusalSuffix` finds the nearest group in
  `O(G \cdot P \log P)` on every Unresolved refusal, including the discarded intermediate passes. It
  also counts probes that classification dropped as thicker. The fix is one triangle-to-group
  index and a single pass over the probes. Neither the measurement in
  `simulateAdaptivePlateImpl` nor the lazy one in `prepareAdaptivePlateImpl` can be cancelled.
  If the timing shows this matters, add a cancel check between BVH batches.
- For D-E18-4: on Adaptive, `h` is the leaf holding the probe midpoint, usually the coarse
  interior leaf. Walls with `t < 2 h_{max}` are reported UNRESOLVED even when finer surface leaves
  resolve them (the waterblock's 6 mm walls in 4 mm leaves). The options are to sample `h` along
  the probe or to name the maximum cell size in the Adaptive action.
- Optional: the straddling-fin mesh builder is copied in three test targets
  (`adaptive_plate_test.cpp`, `adaptive_rebind_test.cpp`, `solver_thread_test.cpp`). 2C.4's
  fixture may replace the copies.

Gates re-run on `f06026d`, whose code is unchanged since `db4c0aa`:

- `gates.sh ... native`: `native build OK`, `100% tests passed, 0 tests failed out of 247`,
  `Total Test time (real) =  63.42 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261117-101721.log`).
- `wincross.sh`: `wincross compile check PASSED` (log `wincross-20261117-101826.log`).

The commit that records this follow-up is docs-only.

### 2B.2b — Preserve the migration port notice (2026-11-21)

*Superseded in part by [F] ruling 20 as amended on 2026-11-23; see the 2B.2b entry of 2026-11-23 below for which statements no longer hold.*

`importStlIntoApp` sets the legacy-bindings migration notice before either call to
`setMeshImport` can change the load face. `setMeshImport` appends the existing port-clear
sentence when it clears authored ports. The import still validates and restores the same
component mapping and load face. This follows [F] ruling 20, which scopes the follow-up to the
notice. The earlier 2B.2 review proposed changing how geometry and port positions are restored.

`plate_import_test` loads a legacy design with saved ports and a valid source component
binding. A matching STL filename keeps both ports and displays the migration notice alone.
A different filename takes the fresh-import path, which clears the ports when applying the
default load face. Explicit migration restores the saved load face and component binding and
displays the migration notice followed by the port-clear sentence exactly once.

Windows w64devkit Release verification compiled the candidate test and linked it twice against
the same eleven static archives built from integration `8904c276`. Commands from the local
audit workspace:

- `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\e17-e18-evidence\2b2b\verify-regression.ps1`
  compiled and linked both controls. It recorded the complete commands and results in
  `e17-e18-evidence/2b2b/regression.log`.
- `& .\e17-e18-evidence\2b2b\plate_import_baseline.exe` exited 1 with one failure,
  `migration keeps the port-clear sentence after the migration notice`.
- `& .\e17-e18-evidence\2b2b\plate_import_candidate.exe` exited 0.
- `git diff --check` in the step worktree passed.

PR #101 remains IN REVIEW. Combined Windows verification at local commit `b919cb22`
incorporates the reviewed heads of PRs #100–#103. The Release build succeeds, and
`ctest --test-dir build/dev-w64devkit-full --output-on-failure` records 260 passed,
17 GPU skips and one failure, `gpu::window_lifecycle`, in 388.42 seconds (exit 8).
Vulkan sees no physical device; Windows reports RTX 5080 error 43. This is a combined
run, not a standalone full-battery claim for this branch. GPU/window and POSIX
verification remain pending. The local evidence is in `e17-e18-evidence/combined-ctest.log`.

### 2C.3b — 2026-11-21

**Superseded, 2026-11-23.** This entry records the first form of [F] ruling 21, which counted
crossed leaves. Verification of PR #102 found that form wrong and the ruling was amended to the
cell-width sum; see "2C.3b — 2026-11-23" below. Every statement here about the leaf count, the
two-leaf threshold, the "smallest crossed leaf" text and the 0.25 mm fin no longer warning describes
code that has been replaced. The correction marked below is of statements that were false when
written.

Branch `agent/e18/2c.3b-probe-leaf-count`, based on integration `8904c276`. Implements kickoff
ruling 21. Adaptive counts the distinct leaves crossed by a positive-length portion of each
probe. The minimal threshold is two leaves. A surviving feature with a one-leaf probe is
under-resolved. Loss still uses the existing midpoint-occupancy majority so the straddling
fin stays LOST when it vanishes. The message reports the smallest crossed leaf for the
representative probe. Uniform uses the existing thickness threshold, area filter, and warning
rules. The classifier remains outside thermal assembly and result fingerprints.

Targeted Windows evidence used the existing `dev-w64devkit-full` Ninja commands and archives
from integration `8904c276`, with an overlay in the local evidence directory. The overlay
recompiles the plate translation units using the updated probe layout and relinks the test
executables. The baseline worktree and build metadata are unchanged. Logs are in the local
`e17-e18-evidence/2c3b/` directory.

- `plate_adaptive_plate_test.exe` exited 0 and printed
  `adaptive plate preparation, slab, sources/contact, dispatch and failure tests passed`.
  The 1 mm straddling fin still emits one LOST with its location, refinement action and
  0.2 mm recommendation. The in-leaf disconnected-sheet case still refuses with the same
  prefix and measured thickness. The surviving 0.25 mm-grid fin now emits no thin warning
  because its probes cross at least two leaves. The test also covers one traversed leaf
  with endpoint and parallel face touches, reversed probe direction, a graded coarse/fine
  wall, a lost gap that names the smaller leaf, and a one-leaf minority probe in a feature
  that survives the loss test.
- The old-classifier control relinks that same test with `adaptive_plate.cpp` from
  `8904c276`, compiled against the updated probe layout. It exits 1 at
  `2C ruling 21: the surviving 0.25 mm-grid fin spans at least two leaves and no longer warns`.
- `plate_adaptive_rebind_test.exe` and `plate_thin_features_test.exe` exit 0. The
  `cryostudio_solver_thread_test.exe` exits 0 with the Prepare-report LOST check intact.
- `cryostudio_e16_defaults_test.exe waterblock` exits 0 for candidate and exact integration
  baseline. Both report `qualified=1`, 23,306 cells, three levels, 24 channel iterations,
  `transferRel=1.42109e-15` and `energyRel=7.39732e-12`. The captured output is identical
  after removing elapsed time and peak working set. Neither Windows run emits a thin warning.
  The false warning recorded in 2C.3's earlier Linux evidence did not reproduce on
  `8904c276` on this Windows machine. The new Waterblock assertion guards the default,
  and the fin control demonstrates the changed verdict on this platform.
  **Correction, 2026-11-23.** Two statements in this bullet are false. There is no platform
  difference: the Waterblock's published pass carries no thin-feature warning on Linux either
  (integration tip `8904c27`, and again in the 2026-11-23 entry below). The warning that 2C.3's
  Linux evidence attributed to the Waterblock came from the four pool presets (6 mm walls in 4 mm
  leaves). And the Waterblock assertion did not guard anything: it passed under the midpoint rule
  too, so it could not detect a regression. It is replaced by pins on the cases that change.
- (Superseded 2026-11-23: replaced by the translated-wall ctests in `adaptive_plate_test.cpp`.)
  Review checked the translated-coordinate boundary convention. For the reviewed double
  example the physical split is `0.00096374999999999998` m, its normalized position is
  `0.12499999999999996`, and both point lookup and parallel probe routing pick the lower
  child. This arithmetic check is separate from the origin-centered integration fixture.

PR #102 remains IN REVIEW. Combined Windows verification at local commit `b919cb22`
incorporates the reviewed heads of PRs #100–#103. The Release build succeeds, and
`ctest --test-dir build/dev-w64devkit-full --output-on-failure` records 260 passed,
17 GPU skips and one failure, `gpu::window_lifecycle`, in 388.42 seconds (exit 8).
Vulkan sees no physical device; Windows reports RTX 5080 error 43. This is a combined
run, not a standalone full-battery claim for this branch. GPU/window and POSIX
verification remain pending. The local evidence is in `e17-e18-evidence/combined-ctest.log`.
No golden or expected result files changed. The 2C.5 battery and timing remain separate.

### 2B.2b — 2026-11-23

Follow-up E18-FU2, rebuilt to [F] ruling 20 as amended on 2026-11-23. Branch
`agent/e18/2b.2b-port-notice` (PR #101's branch, after the merge of the integration branch at
`d97f701`); the code commit is `56bf0a4`. No pull request is opened from here: the orchestrator
updates PR #101 after review. The verifier's findings are in
`/home/jiachengliu/cryo-baseline/verify-100-103/findings-v101.md`; the unreviewed local build
`local/2b.2b-migration-port-notice-opus` (`345bdc0`) was the candidate, and its change is adopted
here after review.

**Built** (`native/apps/cryostudio/plate_import.cpp` only; nothing in `libs/app`):

- On the migration path (`migrateLegacyBindings`, PR #101's name for
  `acceptLegacyBindings && legacy && hasSavedBindings`) the `-y` fresh-import default is skipped.
  Through `setMeshImport` it was a load-face change on a live import, so it cleared both ports,
  and the saved face then came straight back.
- The saved settings are restored by assignment, `app.plate.meshImport = savedImport`, then
  `markPlateInputChanged()` and the existing `refreshSourceBodyGeometry()`, as `loadDesign` adopts
  them, instead of `setMeshImport(savedImport)`. So neither the datum carry (`carrySideLoadsWithDatum`,
  `carryPortsWithDatum`) nor ruling 19's load-face clear runs.
- The migration notice is set once, at the end of the migration block, where it was before PR #101.
  PR #101 moved it ahead of the `setMeshImport` calls so that the port sentence survived. Nothing
  is cleared now, so that move has no effect and is reverted. Only PR #101's variable name is kept.

**What `setMeshImport` did on this path, against what the migration now does.** `setMeshImport`
(`app_state.cpp`) does six things:

1. It filters hidden indices to `[0, 10000)`. `loadDesign` applies the same filter when it adopts
   `meshImport`, and the migration already refuses any hidden index outside the STL's component
   count before it changes state, which is stricter.
2. It carries ports and side-face loads when the hidden list changes. This is the defect, and it
   is dropped.
3. It clears both ports when the load face changes on a live import. The final face equals the
   saved face, so this is dropped too.
4. It assigns the settings. The migration now assigns them directly.
5. It re-derives the import. `refreshSourceBodyGeometry()` calls the same `rederivePlateImport`.
6. It bumps `plateInputRevision`. The migration calls `markPlateInputChanged()`.

`setMeshImport` touches no undo history, no document key and no saved baseline, so the migration
loses nothing else. Every caller reaches `importStlIntoApp` after `loadDesign`:
`plate_e2e_cli.cpp:58-71`, `transient_cli.cpp:762-775` and `window_staging.cpp` (the `--plate-demo`
path after its `loadDesign`; `--open` with `--mesh` passes no consent). In each, `--plate-use-sample`
or the sample mesh sets a mesh first, which makes `legacy` false. `savedImport` is therefore always
a `loadDesign`-sanitised value or the identity default.

**Undo after a migration** (temporary diagnostic in the test binary, removed before the commit):
none of the three callers opens a plate edit, so the migration leaves no undo entry, as
`loadDesign` leaves none. `canUndoPlateEdit()` reads 0, `undoPlateEdit()` returns false and
nothing changes. If an edit were pending, the whole migration would commit as one step. Undo would
then return to the legacy state (no geometry, the same ports and loads, clean), and redo would
bring back the migrated state with the ports unchanged (inlet min z 0.001, load y 0.002 throughout).
Neither contradicts the ruling, so no change was made. `documentDirty()` reads 1 after a migration,
which is correct because the geometry is not yet saved.

**Tests** (`native/apps/cryostudio/tests/plate_import_test.cpp`). PR #101's renamed-STL case,
which asserted that both ports are cleared and that the port sentence follows the migration notice,
is replaced; the amended ruling makes it wrong. The atomic-failure cases (a missing source
component and a missing hidden component) are kept unchanged. `migrationRestoresSavedSettings` runs
five legacy designs on `plate-e14-component-assembly.stl` (component 0 is the 60 x 60 x 8 mm plate;
component 1 is the die, which hangs 2 mm below it). Each design has a box inlet, a sphere outlet
and a `+x` side-face load:

- (i) same STL name, die hidden, saved `-z`;
- (ii) renamed STL in the shape of `validation/designs/cpu-evap-import.design.json`: saved `-y`,
  centred, die hidden;
- (iii) same STL name with the die bound as source body `chip`; renamed STL with the die bound and
  saved `+z`; renamed STL with the die hidden and bound and saved `-y`.

Each case checks the following:

- the saved settings and mapping are restored;
- both ports and the side-face load equal their saved values bit for bit;
- the notice equals the migration notice exactly, with no port sentence;
- `plateInputRevision` advanced (v);
- (iv) the plate section of `serializeDesign()` equals the plate section `loadDesign` gives for the
  same legacy JSON with the `geometry` block a fresh import of the same STL writes (the raw import,
  independent of the settings). The geometry, `meshName`, `meshImport`, channels and loads are all
  included, and the derived mesh bounds, body count and triangle count must match too.

(vi), the atomic failure, is covered by the kept cases. Paths outside the migration are checked as
unchanged:

- a fresh import still lands with `-y`;
- without consent, a renamed legacy STL still takes the fresh path, so `-y` clears the ports with
  the port sentence and leaves the binding for review;
- after a migration, an interactive `setMeshImport` to `+x` still clears both ports and appends the
  port sentence once after the migration notice (ruling 19).

Commands and the lines relied on:

- Negative control, with the test built against PR #101's importer (`git show
  HEAD:native/apps/cryostudio/plate_import.cpp` at `d97f701`, then restored):
  `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::plate_import$' --output-on-failure`
  gives `0% tests passed, 1 tests failed out of 1` with 12 failures. They include, for case (i),
  `FAIL: migration (same STL name, die hidden, saved -z): both saved ports are kept bit for bit,
  neither carried nor cleared`, `FAIL: ... the saved side-face load is kept bit for bit, not
  carried` and `FAIL: ... the plate section equals loadDesign of the same design with its geometry
  embedded — differing keys: channels load`. For each renamed case with ports they include
  `... both saved ports are kept bit for bit ...` and `... the notice is the migration notice alone
  ... — Legacy component indices explicitly accepted for migration. Save this project to embed its
  geometry. The load face changed, so the inlet and outlet ports were cleared; place them again.`
  The same-name die-bound case passes there, as the verifier found (no datum shift).
- Second control, with the assignment kept and the `-y` skip removed: 6 failures, the ports and the
  plate section of the three renamed cases. Both halves of the change are therefore needed.
- After the fix: `ninja -C native/build/dev-linux-gcc -j 8` built clean.
  `ctest ... -R 'cryostudio::plate_import|app::app_state|cryostudio::plate_e2e' --output-on-failure`
  gives `100% tests passed, 0 tests failed out of 13`.
- End to end, with the verifier's legacy designs (`legacy_same.design.json`,
  `legacy_renamed.design.json` in `.../scratchpad/v101/`):
  `cryostudio --open <legacy> --import-stl native/tests/fixtures/plate-e14-component-assembly.stl
  --accept-legacy-bindings --save-plate-project <out>` exits 0 for both. In the saved files the
  inlet (`min [0.002, 0.002, 0.001]`, `max [0.006, 0.006, 0.004]`), the outlet (centre
  `[0.05, 0.05, 0.003]`, radius 0.002), the `+x` load (`x 0.01`, `y 0.002`) and `meshImport`
  (`-z`, hidden `[1]`) equal the originals as parsed doubles, and a geometry block is embedded.
  With PR #101's binary the verifier recorded inlet z `[-0.0010000000949949026,
  0.0019999999050050975]` and load y `-9.499490256914545e-11` for the same name, and null ports for
  the renamed STL.

**Gates of record**, on the committed code `56bf0a4` with the working tree clean:

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` gives
  `native build OK`, `100% tests passed, 0 tests failed out of 249`, `Total Test time (real) =
  59.63 sec` and `native ctest gate PASSED` (log `native-ctest-20261123-104803.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` gives
  `[9/9] Linking CXX executable apps/cryostudio/cryostudio_plate_import_test.exe` and
  `wincross compile check PASSED` (log `wincross-20261123-104909.log`).
- The web gate was not run, because nothing under `src/`, `validation/`, `scripts/` or the package
  files changed.

**Statements in the 2026-11-21 entry that the amended ruling supersedes.** Kept above as recorded:

- "This follows [F] ruling 20, which scopes the follow-up to the notice." This was the ruling's
  first form, now withdrawn. The amended ruling restores the saved settings, and the notice
  follows from that.
- "A different filename takes the fresh-import path, which clears the ports when applying the
  default load face," and "displays the migration notice followed by the port-clear sentence
  exactly once." Under the migration the `-y` default is now skipped, the ports are kept and the
  notice is the migration notice alone. The clear still happens without consent, and the test
  checks it there.
- The Windows focused regression (baseline exits 1 on the missing notice, candidate exits 0) proved
  the first form. The test it ran has been replaced, so it is no longer evidence for this step.
- Still valid: the atomic-failure behaviour, the restored mapping and load face, and the record of
  the combined Windows run, which was not a standalone claim for this branch.

**Recorded:**

- The side-face load shift on this path predates E18. `setMeshImport` has carried side-face loads
  with the datum since E14 (D-E14-7), and the port shift arrived with 2B.2. This step fixes both.
- One residual risk, carried from the verifier: behaviour that a later step adds to `setMeshImport`
  (for example 2A's generator guard) will not reach this path, as it does not reach `loadDesign`.

**Not verified here:** the owner's Windows w64devkit run of this branch (only the wincross compile
check ran), MSVC, and the GUI. No GUI path calls `importStlIntoApp` with consent today.

The commit that records this entry is docs-only.

### 2C.3b — 2026-11-23

Branch `agent/e18/2c.3b-probe-leaf-count` on this Linux aarch64 machine, on top of PR #102 (`84e05fe`)
and the merge of integration `773af2c` (`9bb7a59`). Code commit `a03cc9c`. Implements [F] ruling 21 as
amended on 2026-11-23 and replaces the leaf count of the 2026-11-21 entry above, following the
verification findings for PR #102.

**Rule.** For a probe segment, `S = \sum_i \ell_i / h_i` over the leaves it crosses, with `\ell_i` the
length inside leaf `i` and `h_i` its size. A surviving feature is unresolved when
`S + \epsilon / h_{min} < kMinCellsAcross`, where `\epsilon` is `ThinFeatureMeasurement::tolerance`
(the Uniform rule's tolerance) and `h_{min}` is the smallest leaf crossed over a length greater than
`\epsilon`. On leaves of one size `S = t / h` and the rule is `t + \epsilon < 2h`. In
`adaptive_plate.cpp`, `PartitionLeaves::cross` adds `\ell_i / h_i` at each leaf in ascending parameter
order; `crossedBy` walks a probe and its reverse in one canonical orientation (first non-zero
component of `halfSegment` positive), so both give the same bits, and stops once `S` reaches
`kMinCellsAcross`. A crossing no longer than `\epsilon` adds its share to `S` but never sets `h_{min}`;
if no crossing is longer than `\epsilon`, the readout falls back to the smallest leaf crossed at all.
The Lost rule (midpoint occupancy majority) is unchanged; its readout is `h_{min}` of the thinnest
probe. Both messages are back to the spec wording ("spans fewer than 2 cells at a cell size of …",
"… at a cell size of …"), naming `h_{min}`. `halfSegment`, `ThinFeatureProbeLookup` and
`classifyThinFeatureProbes` are kept from PR #102; `thin_features.hpp` and `thin_features.cpp` are not
changed by this entry, so no E18-F1 row. The Uniform path is not touched.
`AdaptivePlateField::algorithmVersion` is unchanged.

**Tests** (`native/libs/plate/tests/adaptive_plate_test.cpp`, `plate::adaptive_plate`):

- Acceptance test 4(c) restored to the spec: one THIN_FEATURE_UNRESOLVED, no LOST; prints
  `2C (c) Thin wall under-resolved: a 0.4 mm wall at (2, 2.667, 3.667) mm spans fewer than 2 cells at a cell size of 0.25 mm.`
- PR #102's coarse/fine wall (0.5 mm in a 2 mm leaf, 1.5 mm in a 4 mm leaf, `S = 0.625`) now expects
  one UNRESOLVED at a cell size of 2 mm; the lost gap on the same segment reads "at a cell size of 2 mm".
- Graded `S = 2.0` (2 mm in a 2 mm leaf plus 4 mm in a 4 mm leaf, the pool presets' wall): no warning,
  in both directions.
- A probe exactly one 2 mm leaf long with overshoot 0, `+10^{-10}`, `-10^{-10}` and `+10^{-12}` m:
  unresolved at a cell size of 2 mm in all four; the reversed probe gives the identical message.
- The 4 mm coarse leaf exactly, overshooting `10^{-10}` m into a 2 mm leaf: unresolved at a cell size
  of 4 mm (the sliver does not set `h_{min}`), identical when reversed.
- Uniform/Adaptive parity on the fin mesh at the same `h` (Adaptive `minCellSize = maxCellSize = h`,
  Uniform `voxelSize = h`): a 1.1-cell wall straddling a leaf face (x 1.8625–2.1375 mm at 0.25 mm,
  x 1.45–2.55 mm at 1 mm) gives one UNRESOLVED and no LOST on both paths; a one-cell aligned wall at
  x 2.00–2.25, 2.25–2.50 and 1.50–1.75 mm at 0.25 mm warns on Uniform and on Adaptive with the domain
  origin at 0 and at (12.3, −4.7, 31.1) mm; a two-cell aligned wall at x 1.50–2.00, 2.00–2.50 and
  2.25–2.75 mm is silent on both paths at both origins.

`native/apps/cryostudio/tests/e16_defaults_test.cpp` (`cryostudio::e16_defaults`): the vacuous
Waterblock check is replaced by two pins on the default run (no minimum-cell override): `ln2-pot`,
`dry-ice-pot`, `novec-immersion` and `water-vacuum-bath` publish no THIN_FEATURE_UNRESOLVED, and
`thermetery-2hp-404a-14900k` publishes exactly one.

**Negative controls** (temporary instrumentation, not committed, selecting the rule by environment
variable on the same build): under the midpoint rule `plate_adaptive_plate_test` exits 1 at
`2C ruling 21: a lost gap reports the crossed fine leaf instead of its coarse midpoint leaf`, and
`cryostudio_e16_defaults_test` exits 1 with `qualified=0` on the four pool presets; under the leaf
count `plate_adaptive_plate_test` exits 1 at `2C (c): one THIN_FEATURE_UNRESOLVED and no LOST`, and
`cryostudio_e16_defaults_test` exits 1 with `qualified=0` on `thermetery-2hp-404a-14900k` only.

**Evidence table.** The same instrumentation ran all three rules on each Adaptive classification and
recorded the groups of the pass each run published, with `S`, `h_{min}` and the crossed-leaf count of
the thinnest group's thinnest probe. "Midpoint" is the integration-branch rule, "count" PR #102
(`84e05fe`), "sum" this entry. e16 rows are the final published pass of each preset, run one preset
per process.

| Case | Thinnest group (final published pass) | `S` | `h_{min}` | Leaves crossed | Midpoint | Count | Sum |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `ln2-pot` | 6 mm wall (`t = 5.999997` mm), midpoint leaf 4 mm, `\epsilon = 1.91 \times 10^{-8}` m | 1.999999 | 2 mm | 2 | warns | silent | silent |
| `dry-ice-pot` | same wall, `\epsilon = 2.86 \times 10^{-8}` m | 1.999999 (group 1.999999 to 3) | 2 mm | 2 | warns | silent | silent |
| `waterblock` | none | – | – | – | silent | silent | silent |
| `novec-immersion` | as `ln2-pot` | 1.999999 | 2 mm | 2 | warns | silent | silent |
| `water-vacuum-bath` | as `ln2-pot` | 1.999999 | 2 mm | 2 | warns | silent | silent |
| `thermetery-2hp-404a-14900k` | 2 mm wall at (1, 7.333, 3.333) mm in 2 mm leaves | 1.000000 | 2 mm | 2 (float sliver) | warns | silent | warns |
| `plate::adaptive_pool` | 2 mm wall in 2 mm leaves (6 of 16 published passes, 112 probes) | 1.000000 | 2 mm | 2 | warns | silent | warns |
| `plate::adaptive_pool` | 6 mm wall, final pass | 1.999999 | 2 mm | 2 | warns | silent | silent |
| `coupled::adaptive` | 8 mm wall in 8 mm leaves (11 of 11) | 1.000000 | 8 mm | 2 | warns | silent | warns |
| `coupled::adaptive_station` | 1 mm wall in 1 mm leaves (2 of 9; the other 7 have no group) | 1.000000 | 1 mm | 2 | warns | silent | warns |
| `plate::adaptive_channels` | 1 mm walls in 1 mm leaves (8 of 11) | 1.000000 | 1 mm | 2 | warns | silent | warns |
| `plate::adaptive_channels` | 1.867897 mm gaps at 1 mm (3 of 11) | 1.8679 | 1 mm | 4 | warns | silent | warns |
| `plate::adaptive_plate` | 4(a) 0.4 mm fin at 1 mm, LOST | 0.4 | 1 mm | 2 | LOST | LOST | LOST |
| `plate::adaptive_plate` | 4(c) 0.4 mm fin at 0.25 mm | 1.600000 | 0.25 mm | 2 | warns | silent | warns |
| `plate::adaptive_plate` | 1.997591 mm walls in 1 mm leaves | 1.9976 | 1 mm | 3 | warns | silent | warns |
| `plate::adaptive_plate` | same walls at the finer pass | 2.83 to 3.65 | 0.5 mm | 5 | warns | silent | silent |
| `plate::adaptive_plate` | 2 mm walls in 2 mm leaves (sample plate floor) | 1.000000 | 2 mm | 2 | warns | silent | warns |

The three measured outcomes the ruling rests on hold. The pool walls come to `S = 1.999999`, which is
2.000 to four figures: the 3 nm float32 shortfall of `t = 5.999997` mm is absorbed by
`\epsilon / h_{min} \approx 9.5 \times 10^{-6}` (`ln2-pot`), exactly as the Uniform tie rule absorbs it at
`t = 2h`, so they stop warning. `thermetery-2hp-404a-14900k` has `S = 1.0` and still warns, with the
same text as the integration tip:
`a 2 mm wall at (1, 7.333, 3.333) mm spans fewer than 2 cells at a cell size of 2 mm`. Test 4(c) has
`S = 1.6` and still warns. Every battery row matches the verifier's measurements. No shipped preset
changed in a way the ruling does not predict, and the Waterblock warns under none of the three rules
in its published pass.

**e16 outputs.** `cryostudio_e16_defaults_test` before (PR #102 head build, `9bb7a59`) and after
(`a03cc9c`), with `seconds=` and THIN_FEATURE warnings removed: `diff` empty
(`IDENTICAL_EXCEPT_TIME_AND_THIN`). The only thin warning after is the 14900k line above. The
midpoint-rule run (the integration rule) against the after run, also with `qualified=` removed: `diff`
empty. No thermal value moved, as `algorithmVersion` claims.

**Cost.** Wall time on a shared machine (load average about 11):

| Run | Before (`9bb7a59`) | After (`a03cc9c`) |
| --- | --- | --- |
| `plate_adaptive_plate_test` | 3.45, 3.46, 3.46 s | 4.75, 4.71, 4.89 s |
| `cryostudio_e16_defaults_test` | 58.19, 59.63 s | 62.72, 58.71 s |

The adaptive_plate increase is the new cases (14 Adaptive fin preparations and 8 Uniform solves at
0.25 to 1 mm, plus 12 synthetic-probe preparations), not classification. Classification time, accumulated inside
`classifyAdaptiveThinFeatures` by the temporary instrumentation on one build with all three e16 runs
started together: 22 calls, midpoint 0.0405 s, count 0.0422 s, sum 0.0431 s, against about 60 s per
run. Single runs: `plate_adaptive_pool_test` 0.89 / 1.36 / 1.04 ms, `plate_adaptive_channels_test`
4.9 / 6.2 / 5.7 ms, `coupled_adaptive_test` 0.22 / 0.19 / 0.24 ms (midpoint / count / sum). The
growth is within noise.

**Commands and output relied on.**

- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::adaptive_plate|plate::thin_features|cryostudio::e16_defaults|plate::adaptive_pool|plate::adaptive_channels|coupled::adaptive' --output-on-failure`
  before the commit: `100% tests passed, 0 tests failed out of 7`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native` on `a03cc9c`:
  `native build OK`, `100% tests passed, 0 tests failed out of 249`,
  `Total Test time (real) =  61.27 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261123-110012.log`; it shows `plate::adaptive_plate`, `plate::thin_features`,
  `plate::adaptive_rebind`, `plate::adaptive_pool`, `plate::adaptive_channels`, `coupled::adaptive`,
  `coupled::adaptive_station`, `cryostudio::solver_thread` and `cryostudio::e16_defaults` `Passed`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4` on `a03cc9c`:
  `wincross compile check PASSED` (log `wincross-20261123-110117.log`; it shows
  `adaptive_plate.cpp.obj`, `adaptive_plate_test.cpp.obj` and `e16_defaults_test.cpp.obj` built).
- The instrumentation diff and its outputs stay in the session scratchpad; `git status` was clean
  before the gates.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: the Windows battery for this head (listed for the owner's machine under
E17 ruling 27); 2C.5's `cpu-evap.stl` false-alarm count, which the ruling's confirmation waits for.
For 2A, 2C.5 and 2C.6: the Adaptive post-mesh warning now applies the cell-width sum, which equals
2A's two-minimum-cell hint wherever the leaves have one size, and the Adaptive messages are back to
the spec wording (a THIN_FEATURE text change relative to PR #102, none relative to the integration
tip apart from naming `h_{min}`).

The last commit on the branch is this docs-only evidence commit.

**Review fixes, 2026-11-23** (code commit `266dd34`, on top of `a4f9de9`; no rule change):

- The mixed-probe test from PR #102 again covers the path it was written for. Its two solid-midpoint
  probes are now `segment(Wall, -fineSize, coarseSize)` (`S = 2.0`, resolved), so in the midpoint pass
  all three probes still form one group that is not lost, and only the void-midpoint probe enters the
  second pass, where its group is majority void (`lost == true`). The test expects exactly one
  THIN_FEATURE_UNRESOLVED. Mutation check (temporary, not committed): reporting a second-pass group
  with `lost` set as LOST (`adaptiveThinWarning(set, isLost || set.front().lost)`) makes
  `plate::adaptive_plate` fail at
  `2C ruling 21: a feature that is not majority LOST warns UNRESOLVED once, though its only unresolved probe has a void midpoint`;
  restored, it passes.
- `cryostudio::e16_defaults`: the 14900k pin also requires the UNRESOLVED text to contain
  "a 2 mm wall" and "spans fewer than 2 cells at a cell size of 2 mm".
- The one-cell and two-cell aligned-wall parity now runs Uniform at the offset origin as well as at
  0: one UNRESOLVED and silent respectively, the same verdicts as Adaptive.
- The `crossedBy` comment says the reverse-probe bit identity holds under exact negation; a reverse
  measured from the other face is protected by the tolerance term instead.

`plate_adaptive_plate_test` wall time after: 4.85, 4.80, 4.78 s (load average about 13), against
4.75 to 4.89 s at `a03cc9c`; the three added Uniform solves at 0.25 mm are within noise.
`/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native` on `266dd34`:
`native build OK`, `100% tests passed, 0 tests failed out of 249`, `Total Test time (real) =  74.80 sec`,
`native ctest gate PASSED` (log `native-ctest-20261123-111006.log`).
`/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4` on `266dd34`:
`wincross compile check PASSED` (log `wincross-20261123-111128.log`). The web gate was not run (no
change under `src/`, `validation/`, `scripts/` or the package files). The last commit on the branch
is the docs-only commit that adds this paragraph.

### Verification of PRs #101 and #102 on Linux aarch64 (2026-11-23)

How the four pull requests of 2026-11-21 were verified, and the gate results, are in the E17 status
file under the same date. For the E18 pair:

- #101 (2B.2b) passed the gates and built [F] ruling 20 as first written. Not sound as a fix: three
  blocking findings, none refuted. The first wording of ruling 20 asked for the symptom to be kept
  visible; the defect was the carry and the clear. Ruling 20 was amended and the step rebuilt on the
  same branch (entry "2B.2b — 2026-11-23"). One fix review round, approved.
- #102 (2C.3b) passed the gates and built [F] ruling 21 as first written. Not sound: five blocking
  findings, none refuted. The ruling's premise was false and a leaf count is not a cell count.
  Ruling 21 was amended to the cell-width sum and the step rebuilt on the same branch (entry "2C.3b
  — 2026-11-23"). Two fix review rounds, approved. [F] read the `adaptive_plate.cpp` change before
  the merge and re-ran `cryostudio_e16_defaults_test` per preset on the integration tip beforehand:
  the four pool presets warned, the Waterblock did not.
- Both errors were [F]'s, not the second session's. The lesson recorded for later rulings: run a
  reviewer's stated premise before ruling on it, and make a ruling and the step line it adds say the
  same thing.
- Merge mechanics: both branches append to this file, and the automatic resolution interleaved their
  sections where the appended text shared lines. The tail of this file was rebuilt from each
  branch's whole sections before the merge commit was pushed.

### 2B.4 — 2026-11-24

Branch `agent/e18/2b.4-viewport-tools`, based on `agent/e17/1b.1-history-core` at `cf4de5b` (1B.1,
which adds the document history and `AppState::markUserEdit`, on the integration branch's 2B.1 to
2B.3). Code commit `c7d9e77`; this entry is the docs-only commit after it. No pull request yet: the
orchestrator opens it after review. Linux session, aarch64, GCC 13.3, `dev-linux-gcc`.

Change-table rows this step takes, written down before any edit:

- `native/apps/cryostudio/ui/platelab/port_placement_model.hpp` and `.cpp` (add): `PortEnd`,
  `portClickRefusal`, `portCommit`. Not the PortCheck cache, `checkPorts` or the status text (2B.5);
  the header ends with a marked section where 2B.5 adds them.
- `native/apps/cryostudio/tests/port_placement_model_test.cpp` (add): the refusal cases of
  acceptance test 7. The Uniform check half is 2B.5's.
- `native/apps/cryostudio/CMakeLists.txt`: the model in the app sources and the
  `cryostudio::port_placement_model` test, LABELS `cpu;app`.
- `region_editor_model.hpp` and `.cpp`: `PlacementTool::Inlet`, `::Outlet` and their
  `placementToolHint` text.
- `plate_viewport.hpp`: `PlateViewportDeps::placePort`.
- `plate_viewport_model.hpp`: `PlateViewportGeometry::inlet`, `::outlet`, `::channelsAuthorable`.
- `plate_viewport.cpp`: `authoringAvailable`, radios, hidden W field, release dispatch, wireframe.
- `window_app.cpp`: the `placePort` lambda beside `placeLoad`, the geometry ports, and
  `channelsAuthorable` from a `generatorActive` value fixed at false.

Not taken: the port-check refresh in `window_app.cpp`, `plate_lab_view_model.hpp`,
`controls_panel.cpp`, `plate_panel_model.*`, `solver_thread.cpp` and their tests (2B.5); the web
files, release notes, PLAN-v2, `CLAUDE.md` and `AGENTS.md` (2B.6, web half on hold under E17 ruling
31).

What was built.

- `portClickRefusal(end, hit, owner, ihsSurface, probe, otherPort)` is the only place a port
  refusal is decided. In order: a miss or tilted face ("Choose an axis-aligned plate face."); a
  SourceBody owner ("Ports go on the plate, not on a source body. Pick a plate face."); the IHS slab,
  `hit.surface == ihsSurface` ("Ports go on the plate, not on the IHS slab. Pick a plate face."); then,
  with a probe, the probe's own refusal with 2B.3's text (no cavity, through the plate, unreadable,
  invalid pick); then a box with positive-volume overlap of the other port, box or sphere ("This
  outlet would overlap the inlet. Pick a point away from it."). The -z face is allowed; exterior air
  is not refused. The viewport calls it at press time without a probe, `portCommit` again at release.
- `portCommit(editor, start, end, endOwner, releasedOverViewport, plateMesh, bounds, ihsSurface,
  inlet, outlet, canPlacePort)` takes the gesture through `placementGesture` (a click uses the
  shared 5 mm footprint, a drag on one face sizes it), checks both gesture ends, probes with
  `cryo::app::portBoxFromFacePick` and returns `PortCommit {place, end, box, message, probe}`. A pick
  replaces its own end, so only the opposite port counts for overlap. Without `placePort` it claims
  nothing.
- `applyPortPlacement(AppState&, end, box)` is the store write behind `placePort`: it calls
  `markUserEdit("Place inlet" | "Place outlet")` first, stores the box and advances
  `plateInputRevision`. The shell's `placePort` lambda calls only it, inside the per-frame
  transaction `placeLoad` already runs in (`beginPlateEdit` at the top of `buildUi`, commit when no
  mouse button or item is active). A refused click never reaches it, so it changes and marks nothing.
- `portToolsOffered(channelsEnabled, wettedMode)` (channels on and InternalChannels). The shell sets
  `placePort` and the geometry ports only when it holds; the viewport shows Place inlet and Place
  outlet only with `placePort` set. `channelsAuthorable` false disables both radios with the tooltip
  `kPortGeneratorLockTooltip` ("Detach the generator to edit ports"), and a port tool armed when the
  tools go away or lock disarms to orbit.
- `portWireframeEdges(port, boundsMin)`: 12 world-space edges, a sphere as its bounding cube; the
  viewport draws them after the load quads, inlet blue and outlet orange.

Commands and the lines relied on.

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`
  (new source and test), then `ninja -C native/build/dev-linux-gcc -j 8`: no warnings under
  `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'port_placement_model|region_editor_model|plate_viewport_model|pick3d_model|determinism_guard|edit_history|plate_panel_model|app::app_state|app::plate_geometry' --output-on-failure`
  → `100% tests passed, 0 tests failed out of 11`. `cryostudio::region_editor_model` passes
  unedited, so the existing hint and refusal strings are unchanged.
- Acceptance test 7, refusal cases, in `cryostudio::port_placement_model`: a SourceBody owner, the
  IHS slab (a `buildCadPlan` with an IHS slab picked from below at (30, 10) mm, `hit.surface ==
  *plan.ihsSurface`, also refused through `portCommit`) and a box overlapping the other port (a box
  and a sphere port; separate and face-touching ports are accepted) each give a non-null refusal.
  Also: a miss and a tilted face refuse; a +z pick at y = 1 mm refuses with 2B.3's "no cavity" text;
  a through-plate probe passes its text through; an outlet picked over the preset inlet refuses
  through `portCommit`. Accepted picks on the Waterblock through real CAD picks: +z inlet at (5, 10)
  mm → box x 2.5-7.5, y 7.5-12.5, z 4-8 mm; -z outlet at (55, 10) mm → z 0-4 mm; a drag from (3, 9) to
  (7, 11) mm → x 3-7, y 9-11, z 5-8 mm; all to `\pm 10^{-9}` m.
- Undo: on the Waterblock preset, one accepted outlet pick inside one `beginPlateEdit` /
  `commitPlateEdit` marks the transaction, advances `plateInputRevision` once, pushes exactly one
  step (`undoDepth` +1) labelled "Place outlet"; an idle frame after it pushes nothing; undo restores
  both previous ports and redo re-applies the box. A refused pick (y = 1 mm) leaves the ports,
  `plateInputRevision`, the history depth and `documentEditSerial()` unchanged and marks nothing.
  Outside a transaction the write lands and records nothing.
- Negative control: with the SourceBody, IHS and overlap checks disabled and the `markUserEdit` call
  removed, the test printed nine failures, among them `FAIL: a source-body owner refuses: <none>`,
  `FAIL: hit.surface == plan.ihsSurface refuses: <none>`, `FAIL: a box overlapping the other port
  refuses: <none>` and `FAIL: the step is labelled "Place outlet": Plate edit` (exit 1). Without the
  mark the plate change still pushes a step, so the label is what proves the mark. The file was
  restored from a copy and the test passed again; nothing of the mutation was committed.

**Gates of record** (on the committed code, `c7d9e77`):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 251`, `native ctest gate PASSED (log:
  .gate-logs/native-ctest-20261124-004952.log)`. The window tests in the battery pass:
  `cryostudio::window_startup`, `window_async_controller`, `window_view_transition`,
  `window_frame_renderer`, `window_run_policy`, `window_staging`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1` →
  `wincross compile check PASSED`.

Not run: `npm run gates:web` (no change under `src/`, `validation/`, `scripts/` or the package
files); GPU gates (no shader or `libs/conduction/src/vk` change); `release.ps1`, `run-gpu-gates.ps1`
and the `native-msvc` check (owner's Windows machine). No [F]-owned contract header changed, so no
E18-F1 row: `plate_viewport.hpp`, `plate_viewport_model.hpp` and `region_editor_model.hpp` carry no
[F] banner, and `app_state.hpp` and `plate_geometry.hpp` are unchanged.

Not verified here (GUI, for the Windows session). In `cryostudio`, Plate Lab:

1. Load the Waterblock design preset. The 3-D view shows "Place inlet" and "Place outlet" after
   "Place load"; both ports show as wireframes, inlet blue, outlet orange, at the two ends.
2. Choose "Place inlet": the W field is gone, width mm and height mm remain, and the inlet hint is
   shown. Click the top face near x 5, y 10 mm: the blue box moves there at once and the message
   reads "Inlet placed. Prepare or run to check that it feeds a channel."
3. Choose "Place outlet", click the top face near y 1 mm: "No cavity under this point. Pick a face
   over a channel." and nothing moves. Click near x 5, y 10 mm: "This outlet would overlap the inlet.
   Pick a point away from it." Click near x 55, y 10 mm: the orange box moves there.
4. Ctrl+Z: the outlet returns to its previous place (one step); Ctrl+Z again: the inlet returns.
   Ctrl+Y twice re-applies both.
5. Orbit to the bottom, click the bottom face near x 55, y 10 mm with "Place outlet": accepted (the
   -z face is allowed).
6. Turn channels off, or switch the wetted mode to a bath or flooded pool: both port radios disappear
   and an armed port tool drops back to "Select / orbit"; turning channels on brings them back.
7. Drag on the top face with a port tool armed: the box footprint follows the drag; a drag that
   leaves the face cancels with "Placement cancelled: keep the drag on the same face."
8. The disabled state and the tooltip "Detach the generator to edit ports" cannot be reached in the
   GUI until 2A passes `generatorActive`.

Decisions within the spec, recorded.

- The undo label of a pick is "Place inlet" or "Place outlet", the radio's own words.
- A sphere port from an old file draws as its bounding cube, and a pick replaces it with a box; the
  overlap test treats a sphere as a sphere.
- The wireframe draws in the authoring views (the CAD preview and the full-solid 3-D views) while
  the tools are offered, beside the load quads it follows; it is not drawn with a z-cutoff, where
  the load quads are not drawn either.
- A recessed plate face is probed from the bbox plane as the spec's Picking text says, so the air
  above it reads as an open bore; the leak verdict is 2B.5's port check (left there by 2B.3's review).

### 2C.4 — 2026-11-24

Branch `agent/e18/2c.4-headless-fixture` on this Linux aarch64 machine, based on
`agent/e17-e18-integration` at `750efbb`. Code commit `c5c9d4e`. No pull request yet: the orchestrator
opens it after review.

**Change-table rows that belong to this step:** `native/tests/fixtures/plate-2c-thin-fin.stl` and
`plate-2c-thin-fin.design.json` (add), `native/apps/cryostudio/plate_e2e_thin.cmake` (add), its
registration in `native/apps/cryostudio/CMakeLists.txt` beside `plate_e2e_import`, and
`native/tests/fixtures/README.md`. No engine code, no existing test and no contract header changed, so
no E18-F1 row. Not this step: the battery timing, the `cpu-evap.stl` false-alarm count, the PLAN-v2
amendment and the release note (2C.5).

**The STL.** ASCII, millimetres, 36 triangles, SHA-256
`9bfe92f6f1b85e6bdd1286de505e418a5e818a6fd25645264e9ef3e35ff2345e`. Generated by a Python script kept
outside the repo (`gen_thin_fin_stl.py` in the session scratchpad), which is a transcription of
`finSoup()` in `native/libs/plate/tests/thin_features_test.cpp`, so the fixture and the unit test's fin
are the same shell. To rebuild it: take the (x, z) profile, counter-clockwise,
(0, 0), (9.8, 0), (10.2, 0), (20, 0), (20, 3), (10.2, 3), (10.2, 9), (9.8, 9), (9.8, 3), (0, 3), and sweep
each profile edge from a to b along y in [0, 20] as the quad (a at y0, a at y1, b at y1, b at y0). Tile
each end cap with the rectangles {x0, z0, x1, z1} = {0, 0, 9.8, 3}, {9.8, 0, 10.2, 3}, {10.2, 0, 20, 3},
{9.8, 3, 10.2, 9}, every corner a profile vertex: at y = 0 the quad (x0, z0), (x1, z0), (x1, z1),
(x0, z1), at y = 20 the quad (x0, z0), (x0, z1), (x1, z1), (x1, z0). Each quad (a, b, c, d) is the two
triangles (a, b, c) and (a, c, d), written in that order (sides first, then caps), with the vertex
coordinates printed as the decimal strings above (`0`, `9.8`, `10.2`, `20`, `3`, `9`), the axis-aligned
unit normal as `facet normal` integers, `solid plate_2c_thin_fin_mm` / `endsolid plate_2c_thin_fin_mm`,
two-space indentation per level and LF line ends.

Watertightness was checked by parsing the written file back with exact rationals
(`python3 -I gen_thin_fin_stl.py --check native/tests/fixtures/plate-2c-thin-fin.stl`):

- `triangles 36, vertices 20, edges 54, Euler V-E+F = 2`
- `directed edges used more than once: 0; edges without the reverse twin: 0` (a closed, consistently
  wound 2-manifold)
- `signed volume 1248.0 mm^3 (expected 20*20*3 + 0.4*20*6 = 1248.0)`, positive, so the winding is
  outward, which is the orientation the rasterizer and the probes read
- `bbox min [0.0, 0.0, 0.0] max [20.0, 20.0, 9.0] mm`, `WATERTIGHT OK`

**The design.** v5, `TcoolantMode` `manual` at 253.15 K (E0, no CoolProp), copper, `hCoolant` 5000,
`wettedMode` `allExceptBase`, `voxelSize` 0.001 (Uniform: no Adaptive block), one 50 W load rect
10 x 10 mm at (5, 5) mm, SHA-256 `e3a945ae02703aa9e8f33e6b11c2b47bad0d3f5f452c32b5930702ca962689cf`. It
names the mesh (`meshName` `plate-2c-thin-fin.stl`) and saves `meshImport` `{loadFace: "-z", center:
false, hiddenBodies: []}`. That is required: `importStlIntoApp` gives a fresh import the `-y` load face
(E14/Q1), which turns the fin. Without the two keys the warning reads `a 0.4 mm wall at (10, -5, 13.33) mm`
(negative control below). With them the import keeps the saved settings, and with no saved hidden body
and no component binding it is not a legacy-bindings migration, so `--import-stl` alone suffices and
`--accept-legacy-bindings` is not needed (this settles the spec's "Not verified" item on it). The
native reader loads the file with nothing on stderr: the run prints only the banner,
`plate-e2e: run-plate ok=1 Tmax 274.34 K Rjc 0.3948 K/W 44 iters` and the `wrote` line.

**The driver.** `plate_e2e_thin.cmake` runs
`cryostudio --open plate-2c-thin-fin.design.json --import-stl plate-2c-thin-fin.stl --run-plate --dump-plate-json OUT`
twice (OUT1, OUT2, both removed first) and fails on: a non-zero exit or a missing dump on either run;
other than exactly one `THIN_FEATURE_LOST` in the first dump's `result.warnings`, or any other
`THIN_FEATURE_*` code; a LOST entry that does not match `a 0\.4 mm wall at \(10, [0-9.]+, 5\) mm`,
`at a voxel size of 1 mm`, `A voxel size of 0\.2 mm or finer resolves it` and severity `warning`; any
`critical` warning (the red banner above Tmax); a grid other than `dx` 0.001 and 20 x 20 x 9 cells; and
`cmake -E compare_files OUT1 OUT2` reporting a difference. The byte compare is a run against a rerun on
the same machine, as in `plate_e2e_import`; no expected output is committed, so the test behaves the
same on Windows and needs no re-minting there. Registered as `cryostudio::plate_e2e_thin`, `LABELS app`,
directly after `cryostudio::plate_e2e_import` and outside the CoolProp guard.

The warning as the dump carries it:
`Thin wall lost by the voxel grid: a 0.4 mm wall at (10, 13.33, 5) mm is mostly missing from the voxel grid at a voxel size of 1 mm. A voxel size of 0.2 mm or finer resolves it (2 cells across).`
(identical to the 2C.2 unit-test text for the same fin, which is expected: same shell, same rule).

**Commands and output relied on.**

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`
  (new test registered), `ninja -C native/build/dev-linux-gcc -j 8`, then
  `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::plate_e2e_thin' --output-on-failure -V`:
  `-- plate_e2e_thin: PASS`, `100% tests passed, 0 tests failed out of 1`.
- Both dumps of the gate run: SHA-256
  `3de341ee362267a68d7ff1dd68a2319c258541c4dd5df6c26a20095e621a300f` (a record, not a gate).
- GUI script step 4 headless (not in the driver): the design with `voxelSize` 0.0002 gives exit 0,
  `run-plate ok=1 Tmax 271.42 K Rjc 0.3394 K/W 340 iters` and `"warnings":[]`.
- Negative controls, running the committed driver with `cmake -P` on scratch designs: the 0.2 mm
  design fails at `plate_e2e_thin: expected exactly one THIN_FEATURE_LOST, got 0` (exit 1); the design
  without `meshName` and `meshImport` fails on the location pattern with
  `a 0.4 mm wall at (10, -5, 13.33) mm` (exit 1).
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native` on `c5c9d4e`:
  `native build OK`, `100% tests passed, 0 tests failed out of 250`,
  `Total Test time (real) =  82.14 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-002429.log`; it shows `cryostudio::plate_e2e_thin ... Passed 0.04 sec`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4` on `c5c9d4e`:
  `wincross compile check PASSED` (log `wincross-20261124-002600.log`). No C++ changed; it was run
  because the step changed files under `native/`.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files changed).
Not verified here: the test on the owner's Windows build; acceptance test 10 (the GUI script), whose
step 1 on this design should show, by reading `AppState::importPlateMesh` (`legacyNamed`) and not by running it, the import notice "Legacy design restored. Component assignments require
review because the original geometry was not embedded." because the design names a mesh it does not
embed (a notice only: the headless run is not blocked and nothing is pending review); the Adaptive
half of the GUI script (step 5).

The last commit on the branch is this docs-only evidence commit.

### 2A.1 — 2026-11-24

Branch `agent/e18/2a.1-generator-core` on this Linux aarch64 machine, based on
`agent/e17-e18-integration` at `c2ed9e0`. No pull request yet: the orchestrator opens it after review.

**Change-table rows that belong to this step** (spec 2A lists changes by file, not by step; written
here before any edit): `native/libs/plate/include/cryo/plate/cold_plate_generator.hpp` (add),
`native/libs/plate/src/cold_plate_generator.cpp` (add), `native/libs/plate/CMakeLists.txt` (modify:
the source in `cryo_plate` and `cold_plate_generator` in the test foreach) and
`native/libs/plate/tests/cold_plate_generator_test.cpp` (add). Every other row is steps 2 to 6:
`design_lower.cpp`, `app_state.{hpp,cpp}`, `plate_document_patch.cpp` and `geometry_document_test.cpp`
(2A.2); `loadmap.{hpp,cpp}`, `libs/app/CMakeLists.txt`, `cold_plate_state_test.cpp` and
`document_revision_test.cpp` (2A.2 and 2A.3); the platelab UI files, `window_app.cpp` and
`plate_panel_model_test.cpp` (2A.4); the `src/` files and their tests (2A.5, on hold); the fixture,
`plate_e2e_generator.cmake`, `apps/cryostudio/CMakeLists.txt` and the docs (2A.6). No [F]-owned
contract header is in this step's rows.

**Built** (code commit `f7e0fdf`). `cold_plate_generator.hpp` and `.cpp` in `cryo_plate`, and
`plate::cold_plate_generator` (labels `cpu;plate`) through the module test foreach. Nothing calls the
module yet, so no result, golden, fixture or dump changed. The spec gives names but not signatures.
The ones chosen here, for 2A.2 to 2A.4, 2B and 2C to call:

- `ColdPlateSpec` {`version`, `pattern`, `lengthX`, `widthY`, `heightZ`, `channelCount` (int),
  `channelWidth`, `channelDepth`, `finThickness`, `coverThickness`, `endWall`, `portDiameter`,
  `inletEnd`, `firstPass`}, metres, defaulted `operator==`. The enums are `ColdPlatePattern`
  {`Parallel`, `Serpentine`}, `ColdPlateInletEnd` {`XMin`, `XMax`} and `ColdPlateFirstPass`
  {`YMin`, `YMax`}.
- `GeneratedColdPlate generateColdPlate(const ColdPlateSpec&)` returns {`mesh`, `inlet`, `outlet`
  (`PortBox`, plate-local), `minFeature`, `std::optional<ColdPlateSpecError> error`, `ok()`}. On an
  error the mesh is empty.
- `std::optional<ColdPlateSpecError> validateColdPlateSpec(const ColdPlateSpec&)`.
  `ColdPlateSpecError` is {`ColdPlateSpecErrorKind kind`, `ColdPlateField field` (the field the
  error shows under), `std::string message`}.
- `ColdPlateSpec defaultColdPlateSpec(ColdPlatePattern)`.
- `ColdPlateDerived deriveColdPlate(const ColdPlateSpec&)` returns {`pitch`, `floor`, `sideWall`,
  `channelLength`, `minFeature`}, the readouts 2A.4's card needs, with the generator's own arithmetic.
- `ColdPlateSpecParse parseColdPlateSpec(const nlohmann::ordered_json&)` returns
  {`std::optional<ColdPlateSpec> spec`, `std::string verbatim`, `std::string error`}, and
  `nlohmann::ordered_json writeColdPlateSpec(const ColdPlateSpec&)`.
- Constants: `kMinGeneratedWall` = 0.5 mm; `kMaxGeneratedExtent` = 1 m; `kMinGeneratedChannelLength`
  = 6 mm; `kColdPlateSpecVersion` = 1.

**Decisions the spec left open, made here and open to review:**

1. Default plate: 80 x 60 x 10 mm, 8 channels 4 x 4 mm, 2 mm fins, 3 mm cover, so a 6 mm pitch, 3 mm
   floor and 7 mm side walls, as spec tests 7 and 10 imply. The end wall is 5 mm, from the
   reference-case sheet's proposal. The port diameter is 4 mm: no document gives one, and it is
   metadata that shapes no geometry, which is what the spec's "Out of scope" and D-E18-10's open
   2A question 2 leave it as. The inlet is at xMin and the first pass at yMin. The serpentine
   default has the same dimensions and 8 passes, so its outlet is at the inlet end.
2. A serpentine turn rectangle sits inside the channel run, at `[L - e - w, L - e]` or
   `[e, e + w]`, so the end wall keeps its full thickness at a turn. Turn `p` joins passes `p` and
   `p + 1` at the far end for even `p` and at the inlet end for odd `p`.
3. Validation adds rules the spec's list implies but does not name. The channel width and depth
   have the same 0.5 mm floor as the walls (a gap under one Adaptive minimum cell). The fin is
   checked only when `N > 1`: a one-channel plate has no fin. Outer dimensions are capped at 1 m,
   so float narrowing cannot overflow and the mesh stays bounded. For a serpentine with `N > 1`,
   the channel length must be at least `w + 2\,\mathrm{mm} + 0.5\,\mathrm{mm}`, so a turn stays
   0.5 mm clear of the 2 mm port band at the other end of its pass (`TurnTooClose`). A too-narrow
   side wall is reported as too many channels, with the largest count that fits,
   `\lfloor (W - 1\,\mathrm{mm} + f) / (w + f) \rfloor`. The count is checked against the side-wall
   expression itself, so the count reported always generates. When not even one channel fits, the
   error is `PlateTooNarrow`, under the width field. Limits are inclusive to within 1 pm of
   arithmetic slack.
4. Ports. A one-pass serpentine is a straight channel (the spec's first edge case), so its bands
   span the full y, as Parallel's do. There is no fin to take half of. A serpentine band also
   spanned the full z of the plate. The spec gives a serpentine band only its y extent (the end
   pass plus or minus fin/2), so the full z was this step's choice and not the spec's rule, which the
   first header comment and this entry wrongly called it. Superseded by E18 [F] ruling 27: see
   "Ruling 27 and the review's notes" below.
5. JSON. Only a serpentine writes `firstPass`, so a Parallel spec always reads back with `YMin`.
   So `parse(write(spec)) == spec` holds for every serpentine, and for every Parallel spec whose
   `firstPass` is the default. The parser checks structure only:
   `kind`, an integer `version`, number types, an integer `channelCount`, and the enum strings. It
   ignores unknown keys. A block it cannot read as version 1 (another version, or a missing or
   mistyped key) gives no spec, keeps `block.dump()` verbatim, and gives an error naming the
   version or the key.

**Geometry.** Each rectangle coordinate is narrowed to float first. The sorted, de-duplicated float
breakpoints form the plan grid, which is why the test's volume reference can be built from
float-narrowed breakpoints alone. The outer box is `makeBoxMesh`'s six quads. The cavity follows: a
floor and a roof per inside cell, then one wall quad per grid edge between an inside and an outside
cell, all in `sample.cpp`'s `quad()` triangle order. Emission order is fixed (box, floors, roofs,
x-walls, y-walls, ascending grid order). There is no clock and no `long double`.

**Commands and the output relied on.**

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`
  (new source and test) and `ninja -C native/build/dev-linux-gcc -j 8`: built with no warning under
  `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::cold_plate_generator|plate::determinism'`:
  `plate::cold_plate_generator ...... Passed`, `plate::determinism_guard ... Passed`,
  `100% tests passed, 0 tests failed out of 2`. The binary prints
  `plate::cold_plate_generator: all checks passed`, and these lines:
  - Test 1. `Adaptive qualification pinned to AdaptivePlateField::algorithmVersion = adaptive-hmm-0.1.1`.
    The test reads the version by name, as `cryo::AdaptivePlateField{}.algorithmVersion`, and
    checks that each preparation carries it; no literal is pinned. The 30 x 20 x 6 mm plate (4 x 2 mm
    channels, 2 mm fins, floor and cover 2 mm, 5 mm end walls, a 10 x 10 mm 50 W die, single-phase
    water, Adaptive at the template policy with `minCellSize` 0.5 mm): `parallel N=1: status ok=1
    channels=1` (367 leaves), `N=2: ok=1 channels=2` (914), `N=3: ok=1 channels=3` (572). The
    3-pass serpentine prepares (596 leaves), and `prepareAdaptiveChannels` refuses it with
    `UnsupportedTopology`, "Curved channel forks or contains multiple section contours.". For the
    spec's risk row ("the qualification test sweeps N and sizes"), the test also qualifies three
    larger parallel plates with one channel per bore: the default plate (8 channels, 14,624
    leaves), the default resized to 100 x 70 mm (15,206 leaves), and 10 channels from xMax (17,480
    leaves). This answers the spec's "Not verified" item: the Adaptive cells at a generated mouth do
    fall inside the band.
  - Test 2. Uniform `voxelize(0.5 mm)`, then `classifyVoidsSealed`, `labelComponents` and
    `resolvePorts`. `default parallel: grid 160x120x20, 8 components, 8 fed, 0 warnings`. `default
    serpentine: 1 components, 1 fed, 0 warnings`. The same holds after the resize to 100 x 70 mm
    (grid 200x140x20), for a 7-pass serpentine from xMax and yMax, and for the six 30 x 20 x 6 mm
    plates. After the resize, every mouth centre lies inside its own band and inside no other, and
    every other pass end of a serpentine lies outside both bands.
  - Test 3. The default parallel plate has 108 triangles and 9 shells. The default serpentine has
    264 triangles and 2 shells. Every plate generated, 13 of them (both defaults, the odd
    serpentine, parallel and serpentine at dimensions off the 0.5 mm lattice, the six 30 x 20 x 6 mm
    plates, a serpentine whose turn spans overlap in x, and the minimum-wall plate), passes these
    checks:
    - each directed edge is used once, and its reverse once (watertight, consistently wound, no
      T-junction);
    - no triangle is degenerate;
    - `V - E + F = 2` per shell;
    - the outer shell's signed volume is positive and each cavity's is negative;
    - the bbox minimum is exactly (0,0,0) and the maximum is (L, W, H) in float;
    - the signed volume is at most `2.1 \times 10^{-15}` relative from the float-breakpoint reference
      (the gate is `10^{-9}`);
    - regenerating gives byte-equal positions and equal ports.

    Fourteen invalid specs each return their named kind, their field, an empty mesh and a message
    that says what to change. Examples: "Fin thickness is 0 mm; the generator needs at least
    0.5 mm of solid between channels. Increase the fin thickness to 0.5 mm or more."; "11 channels
    need 65 mm of width with 0.5 mm side walls, but the plate is 60 mm wide. At most 10 fit:
    reduce the channel count to 10, or widen the plate, or narrow the channels or fins." Walls of
    exactly 0.5 mm and a channel of exactly 6 mm generate. Ten channels fit 60 mm. A 0.75 mm fin is
    valid and is the `minFeature`, which is 2C's soft hint and not an error.

    JSON: the keys come in the design-file order, and a parallel block has no `firstPass`.
    `parse(write(spec)) == spec`, both directly and through the dumped text, for five specs.
    Version 99 (with an extra array key) gives no spec, `verbatim == block.dump()` and "These cold
    plate parameters are version 99, written by a newer Cryo Studio; this build reads version 1.
    They are kept unchanged and are read-only; the embedded mesh is used." A missing key, an
    unknown `firstPass`, a fractional `channelCount` and a non-object block each give no spec.
- Negative controls, on scratch edits of the generator that were reverted before the commit:
  - One y-wall winding flipped: 84 checks fail, among them "every directed edge used once and its
    reverse once", the shell count, the shell-sign check, the volume (0.093 relative) and the
    Adaptive preparation.
  - The xMax port band moved off the mouth: Test 2 fails with "every component fed" and "no
    CHANNEL_PORT_UNMATCHED".
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `f7e0fdf`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  67.81 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-021545.log`; it shows `plate::cold_plate_generator ... Passed 1.55 sec`
  and `plate::determinism_guard ... Passed`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `f7e0fdf`:
  `wincross compile check PASSED` (log `wincross-20261124-021700.log`). It built
  `cold_plate_generator.cpp.obj` and `cold_plate_generator_test.exe`.

**Thin features (spec 2C as amended by E18 rulings 21 and 22).** No Uniform 0.5 mm grid in the test
warns: `classifyThinFeatures` gives 0 groups for both defaults, both resized defaults, the 7-pass
serpentine and the six 30 x 20 x 6 mm plates. Every wall and gap there is at least 2 mm, which is
four cells. On Adaptive, at the template policy (`minCellSize` 0.5 mm, `maxCellSize` 4 mm), the
following plates warn and the following stay quiet. The test prints these lines and does not assert
them:

- The four 30 x 20 x 6 mm plates of test 1 each carry one `THIN_FEATURE_UNRESOLVED`, for the 2 mm
  cover at z = 5 mm. It lies in 2 mm leaves, so `S = 1`.
- The default parallel plate is quiet.
- The default resized to 100 x 70 mm warns: "a 2 mm wall at (65, 35, 4.333) mm ... at a cell size
  of 2 mm", plus 6 others.
- Ten channels from xMax (1 mm side walls) warn: "a 1 mm wall ... at a cell size of 1 mm".

So at the template policy the two-cell rule flags generated walls of 2 mm and less whenever they
fall in leaves of their own size. Whether the default stays quiet depends on how its walls line up
with the dyadic leaves. This does not affect 2A.4's card hint, which compares `minFeature` with the
minimum cell, but the warning will show on Adaptive runs of resized plates.

**Per-environment pins (E18 [F] ruling 8), first pinned here on Linux aarch64, for the Windows
session to confirm.** These are the FNV-1a 64 hashes of the float bit patterns:

- default parallel mesh: `0x9185c86dbbd8a497`
- default serpentine mesh: `0x9a7c695c91249a5b`
- `writeColdPlateSpec(default serpentine).dump()`: `0x6c80a094b4855557`

The mesh arithmetic is IEEE double with FP contraction off, narrowed to float once, so the pins are
expected to hold on Windows. No other value in the test is a platform pin.

**Finding for [F], ruled on (E18 [F] ruling 27) and fixed in `6b883e9`: the port bands leaked on
Uniform off the cell lattice.** A Parallel band spanned the full y and z of the plate, as the spec
said, and a serpentine band the full z, which was this step's choice (the spec gives a serpentine
band only its y extent). Both reached 0.5 mm into the end wall. The leak condition: W or H not a
whole multiple of the cell size. Uniform `voxelize` then adds a last row or layer whose centre lies
outside the plate. (The 0.5 mm reach into the end wall could meet the same layer past the far end
when L is not a whole multiple and the end wall is thin; ruling 27 adds that case to test 2.) Those cells are `VOID_OUTSIDE` and were
6-adjacent to band cells, so `resolvePorts`' leak scan reported `CHANNEL_PORT_LEAK` (Critical) on a
sealed plate with every component fed: the default 80 x 60 x 10 mm plate of both patterns at
0.7 mm cells, widthY 59.7 mm (Parallel) and heightZ 10.2 mm (both patterns) at 0.5 mm cells. The fix,
per the ruling: a band covers the mouth section and nothing more (x from the mouth 2 mm into the
channel, y over the channels it feeds, z over the channel depth), each bound padded outward by
`kPortBandPad` = 1 µm. A band cell is then beside an outside cell only when a wall is thinner than
one cell and the grid misses it, which is a true leak in the voxel model. The measurements and the
negative control are in the entry below.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: the per-environment pins on the owner's Windows build. The `_WIN32`
side is compile-checked only, and there is no `_WIN32` code in this step. No E18-F1 row: no [F]-owned
contract header changed.

The last commit on the branch at that point was the docs-only evidence commit `afb55e0`.

### 2A.1 — ruling 27 and the review's notes (2026-11-24)

Same branch, on top of `afb55e0`. The review found the emitter, the tests and the records sound and
escalated the port-band leak; E18 [F] ruling 27 (on the integration branch, not merged into this
branch) decided it. Code commit `6b883e9`; files changed: `cold_plate_generator.hpp`,
`cold_plate_generator.cpp` and `cold_plate_generator_test.cpp`, all in this step's change-table
rows, plus this status file. `native/libs/plate/CMakeLists.txt` is unchanged this round.

**The bands (ruling 27).** `generateColdPlate` now gives each band the mouth section of the cavity:
x from the mouth 2 mm into the channel (`[e, e + 2\,\mathrm{mm}]` at xMin, `[L - e - 2\,\mathrm{mm},
L - e]` at xMax), no longer 0.5 mm into the end wall; y over the channels it feeds, from the first
channel's `y_0` to the last channel's `y_1` for Parallel and for a one-pass serpentine, the end pass's
`[y_0, y_1]` for a serpentine with more passes (no more plus or minus fin/2); z over
`[floor, floor + d]`, no longer the full height. Each bound is moved outward by the new header
constant `kPortBandPad = 1e-6` m. The old 0.5 mm `kBandIntoWall` constant is gone. The turn
clearance rule (`TurnTooClose`) is unchanged: the band reaches 2 mm plus 1 µm, so the clearance is
0.5 mm less 1 µm. The mesh is not touched, so the two mesh hash pins did not move:
`default parallel: 108 triangles, 9 shells, ... mesh fnv1a 9185c86dbbd8a497` and
`default serpentine: 264 triangles, 2 shells, ... mesh fnv1a 9a7c695c91249a5b`, byte for byte the
values pinned in `f7e0fdf`; the JSON pin `0x6c80a094b4855557` holds too.

**Acceptance test 1, unedited, passes with the new bands.** The same lines as before:
`Adaptive parallel N=1: status ok=1 channels=1`, `N=2: status ok=1 channels=2`,
`N=3: status ok=1 channels=3` (367, 914 and 572 leaves), the default plate (14,624 leaves), the
100 x 70 mm plate (15,206) and ten channels from xMax (17,480) each `ok()` with one channel per bore,
and `Adaptive serpentine 3 passes: refused "Curved channel forks or contains multiple section
contours."`. Adaptive refuses no plate it accepted before.

**Acceptance test 2, new cases.** `checkBand` pins the band to the mouth section padded by
`kPortBandPad` (within `10^{-15}` m) for the default parallel inlet and outlet (y 7 to 53 mm, z 3 to
7 mm), the default serpentine's two end passes (y 7 to 11 and 49 to 53 mm, both at xMin) and a
one-pass serpentine. `portCase` runs `voxelize`, `classifyVoidsSealed`, `labelComponents` and
`resolvePorts`, asserts the component count, every component fed, no `CHANNEL_PORT_LEAK` and no
`CHANNEL_PORT_UNMATCHED`, and also asserts that the grid's last cell centre on some axis lies outside
the plate, so each case really has an outside layer. Output:

| Case | Grid | Result |
| --- | --- | --- |
| default parallel at 0.7 mm | 115x86x15 | 8 components, 8 fed, warnings: none |
| parallel widthY 59.7 mm, 0.5 mm | 160x120x20 | 8 components, 8 fed, warnings: none |
| parallel heightZ 10.2 mm, 0.5 mm | 160x120x21 | 8 components, 8 fed, warnings: none |
| parallel endWall 0.5 mm, lengthX 80.2 mm, 0.5 mm | 161x120x20 | 8 components, 8 fed, warnings: none |
| default serpentine at 0.7 mm | 115x86x15 | 1 components, 1 fed, warnings: none |
| serpentine widthY 59.7 mm, 0.5 mm | 160x120x20 | 1 components, 1 fed, warnings: none |
| serpentine heightZ 10.2 mm, 0.5 mm | 160x120x21 | 1 components, 1 fed, warnings: none |
| serpentine endWall 0.5 mm, lengthX 80.2 mm, 0.5 mm | 161x120x20 | 1 components, 1 fed, warnings: none |

The serpentine end-wall case takes its inlet at xMax. With the default 8 passes both of its ports
then sit at the far end, past which the 80.2 mm length leaves an outside layer (cell centre
80.25 mm). From the default xMin both ports would sit at the xMin end, where the grid has no
outside layer, and the case would test nothing.

**Negative control: the old bands.** On a scratch edit of the generator (the `f7e0fdf` band code
restored, everything else as committed), reverted by copying the committed file back (`cmp` clean)
before any commit: 13 checks fail. The six `checkBand` checks fail, and seven of the eight new cases
report `CHANNEL_PORT_LEAK`, every one still with every component fed: `default parallel at 0.7 mm`,
`parallel widthY 59.7 mm`, `parallel heightZ 10.2 mm` (two leaks each), `parallel endWall 0.5 mm,
lengthX 80.2 mm` (one leak, the outlet), `default serpentine at 0.7 mm`, `serpentine heightZ
10.2 mm` and `serpentine endWall 0.5 mm, lengthX 80.2 mm` (two leaks each). `serpentine widthY
59.7 mm` passes with the old bands too, as the 2A.1 probe table found: its old band spanned only the
end pass plus or minus fin/2 in y and never reached the outside row. Test 1 passed with the old bands
as well.

**The review's notes.**

- (a) Message lengths. `mm()` printed `%.4g`, so 0.49999999 mm read "0.5" and 5e6 m read "5e+09".
  Lengths are now built with `std::to_chars` (so the C locale and the C runtime's printf play no
  part) in fixed notation, four significant figures, at most 15 decimals, trailing zeros dropped and
  "-0" read as "0", never with an exponent. A value that breaks a limit goes through
  `mmBelow`/`mmAbove`, which in `6b883e9` added significant figures (up to 17) until the value's
  text read strictly on the failing side of the four-figure text `mm(limit)`. That holds for the
  fixed limits (0.5, 6 and 1000 mm are exact at four figures) but not for a derived limit whose
  four-figure text rounds toward the value: the re-review found it, and `3a8dc61` prints the value
  and the limit at a shared figure count (see "Re-review: derived limits" below). The wall, channel-section, floor, side-wall (the width
  against the width needed), plate-width, channel-length and turn-clearance values print below, and
  `TooLarge` prints above. Test 3 now prints, among others: "Cover thickness is 0.49999999 mm; the
  generator needs at least 0.5 mm"; "End wall is 0.4999999 mm"; "Width is 4.99999 mm, too narrow
  for one 4 mm channel"; "8 channels need 47 mm of width ... but the plate is 46.999999 mm wide";
  "Length is 1000.0001 mm; the generator builds plates up to 1000 mm"; "Length is 5000000000 mm";
  a 1e300 m height as a 304-digit integer; "Channel width is 0.000002 mm" for 2 nm; "Channel depth
  is 0 mm" for 1e-300 m; "Port diameter is 0 mm" for -1e-300 m and "-2 mm" for -2 mm. Every
  length in the fourteen earlier error messages is checked to be in plain fixed notation, and those
  messages are unchanged byte for byte: each of the fourteen lines the binary prints is identical in
  the run of the `%.4g` negative control below and in the committed run. Negative control, on a scratch edit restoring `%.4g` and
  making `mmBelow`/`mmAbove` plain `mm()`, reverted the same way: 15 checks fail, every new
  formatting case except the -2 mm control (for example "prints 0.4999999 (got 0.5)", "prints
  5000000000 (got 5e+09)", "prints 0.000002 (got 2e-06)").
- (b) `ColdPlateDerived::pitch` now says it has no meaning for one channel (no fin, and the fin is
  not validated then), so 2A.4's readout should hide it at `channelCount` 1.
- (c) `writeColdPlateSpec`'s comment says a Parallel spec does not keep `firstPass` through write
  and parse, so a Parallel spec with YMax reads back unequal, and 2A.2's dirty and key comparisons
  should compare written blocks.
- (d) The leak condition and the fix are stated in the corrected finding above: W or H not a whole
  multiple of the cell size, fixed by bounding each band to the mouth section plus 1 µm.

The header's port comment is rewritten to the ruling and says that the full-z serpentine band of
the first form was this step's choice, not the spec's rule; decision 4 and the finding in the entry
above are corrected to match, and the finding's probe table is replaced by the ruling's outcome.

**Commands and the output relied on.**

- `ninja -C native/build/dev-linux-gcc -j 8`: no warning under `-Wall -Wextra -Werror` (no new file,
  so CMake did not re-run).
- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::cold_plate_generator|plate::determinism'
  --output-on-failure`: `plate::cold_plate_generator ...... Passed`, `plate::determinism_guard ...
  Passed`, `100% tests passed, 0 tests failed out of 2`; the binary prints
  `plate::cold_plate_generator: all checks passed`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `6b883e9`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  54.92 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-033044.log`, with `plate::cold_plate_generator ... Passed 0.92 sec`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `6b883e9`:
  `wincross compile check PASSED` (log `wincross-20261124-033146.log`; it built
  `cold_plate_generator.cpp.obj` and linked `plate_cold_plate_generator_test.exe`, so the
  `std::to_chars` and `std::from_chars` overloads for `double` resolve on mingw-w64 GCC 13).

**Per-environment pins (E18 [F] ruling 8), for the Windows session to confirm.** Unchanged from the
entry above: default parallel mesh `0x9185c86dbbd8a497`, default serpentine mesh
`0x9a7c695c91249a5b`, `writeColdPlateSpec(default serpentine).dump()` `0x6c80a094b4855557`. The
message texts are now built from `std::to_chars`, which is exact on every conforming library, so the
new message pins (for example "0.49999999", the 304-digit height) are expected to hold on Windows
as well; they too are for the Windows run of the battery to confirm.

Rules kept: fixed evaluation order, no clock, no randomness, no `long double`; names and signatures
unchanged apart from the new constant `kPortBandPad`; no result, golden, fixture or dump changed
(nothing calls the module yet). Not run: the web gate (nothing under `src/`, `validation/`,
`scripts/` or the package files changed). Not verified here: the pins and the battery on the
owner's Windows build. No E18-F1 row: `cold_plate_generator.hpp` is not an [F]-owned contract
header. Spec 2A's three amended sentences are not edited: the spec is outside this step's files,
and ruling 27 records the amendment.

The last commit on the branch at that point was the docs-only evidence commit `1ea23a4`.

### 2A.1 — re-review: derived limits (2026-11-24)

Same branch, on top of `1ea23a4`. The re-review found ruling 27 applied correctly (the bands, the
unchanged mesh, test 1 unedited, the eight port cases, and a sweep of 288 plates through Uniform
with no leak, no unmatched port and every component fed) and blocked on note (a). Code commit
`3a8dc61`; files changed: `cold_plate_generator.hpp` (comment only), `cold_plate_generator.cpp` and
`cold_plate_generator_test.cpp`, plus this status file.

**The defect.** `mmBelow`/`mmAbove` compared the value's text only with `mm(limit)`, the limit at
four significant figures. For a derived limit that four-figure text can round toward the value, and
then no number of the value's figures reads on the failing side; the loop ran out at 17 figures and
printed binary noise. Reproduced on `6b883e9`: "8 channels need 15.62 mm ... but the plate is
15.6226 mm wide" (channel width 1.2345 mm, fin 0.6781 mm, width 15.6226 mm); "Width is 5.0002 mm
... Widen the plate to at least 5 mm" (one 4.0004 mm channel); "8 channels need 47 mm ... but the
plate is 47.000030000000002 mm wide" (fin 2.000006 mm, width 47.00003 mm). The same held for the
suggestions of the floor and short-channel rules, which printed the entered height or length with
`mm()` ("height 7.5 mm ... Increase the height to at least 7.5 mm" for 7.4999 mm), and for the
turn-clearance suggestion ("at least 16.5 mm" for an entered 16.5002 mm). The 6b883e9 report's
deviation 5 called the rounded-down suggestion a cosmetic rounding; it is the same defect, fixed
here.

**The fix.** `mmPast(value, limit, above)` now returns both texts, printed at one shared count of
significant figures: the fewest, from four up, at which the value's text reads strictly on the
failing side of the limit's text, and the limit's text is not past the limit on the failing side by
more than `kLengthTolerance` (1 pm), so the limit as printed passes the rule when entered. The
limit in the message and in the "at least" suggestion come from that text. The floor rule pairs the
height with `d + c + 0.5\,\mathrm{mm}`, the short-channel rule pairs the length with
`2e + 6\,\mathrm{mm}`, and the turn rule pairs the entered length with `2e + w + 2.5\,\mathrm{mm}`.
At 17 figures (or the 15-decimal cap) each text reads back within `5 \times 10^{-16}` mm of its
double, and a rule fails only by more than 1 pm, so the loop ends there at the latest. The
guarantee is therefore: the value and the limit are printed at a shared figure count chosen so that
they read in the right order and the printed limit is a passing entry. The header comment now says
this. Descriptive lengths that are not compared with a limit (the channel width in "too narrow for
one 4 mm channel", the depth, cover and end wall in the floor and length messages) still print at
four figures.

**Test 3, new cases.** The binary prints each message. Every case checks the value's text, the
limit's text, their order, plain fixed notation, and no run of more than 10 figures in the message.

| Case | Kind | Value | Limit |
| --- | --- | --- | --- |
| 8 channels of 1.2345 mm in 15.6226 mm | `TooManyChannels` | 15.6226 | 15.6227 |
| one 4.0004 mm channel in 5.0002 mm | `PlateTooNarrow` | 5.0002 | 5.0004 |
| 2.000006 mm fins in 47.00003 mm | `TooManyChannels` | 47.00003 | 47.000042 |
| height 7.4999 mm | `WallTooThin` (floor) | 7.4999 | 7.5 |
| length 15.9999 mm | `ChannelTooShort` | 15.9999 | 16 |
| serpentine 4.0004 mm turns in 16.5002 mm | `TurnTooClose` | 16.5002 (entered) | 16.5004 |

The fourteen earlier error messages and the eleven message-format lines are unchanged byte for
byte: the binary's output on `3a8dc61` differs from its output on `1ea23a4` only by the six new
lines (`diff` of the two runs).

**Negative controls**, on scratch copies of the generator, reverted by copying the committed file
back (`cmp` clean) before any commit:

- The whole `6b883e9` generator with the new test: 14 checks fail, in all six new cases, for example
  "limit prints 15.6227 (got 15.62)", "value reads below the limit (5.0002 < 5)", "value prints
  47.00003 (got 47.000030000000002)", "no run of more than 10 figures", "value prints 7.4999 (got
  7.5)", "value prints 15.9999 (got 16)", "limit prints 16.5004 (got 16.5)".
- Only `mmPast` restored to the old value-against-`mm(limit)` loop, the new call sites kept: 10
  checks fail, in the review's three cases and the turn case.

**Scratch sweep** (scratchpad, linked to `libcryo_plate.a`, not committed): 4000 deterministic
parallel plates with four-decimal channel widths, fins from 0.5 to 2.2 mm and a width 0.1 to 5 µm
short of the need. Each gives `TooManyChannels` or `PlateTooNarrow` with the value reading strictly
below the limit, and entering the printed limit as the width clears the rule in all 4000.

**Commands and the output relied on.**

- `ninja -C native/build/dev-linux-gcc -j 8`: no warning under `-Wall -Wextra -Werror` (no new
  file, so CMake did not re-run). `ctest ... -R 'plate::cold_plate_generator|plate::determinism'`:
  2 of 2 passed; the binary prints `plate::cold_plate_generator: all checks passed`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `3a8dc61`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  58.79 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-034301.log`, with `plate::cold_plate_generator ... Passed 0.92 sec`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `3a8dc61`:
  `wincross compile check PASSED` (log `wincross-20261124-034407.log`).

**Per-environment pins (E18 [F] ruling 8), for the Windows session to confirm.** Unchanged: the mesh
is not touched, so the default parallel mesh `0x9185c86dbbd8a497`, the default serpentine mesh
`0x9a7c695c91249a5b` and `writeColdPlateSpec(default serpentine).dump()` `0x6c80a094b4855557` hold.
The message texts, the six new ones included, are built from `std::to_chars` and `std::from_chars`,
which are exact on every conforming library; the Windows run of the battery confirms them.

Rules kept: fixed evaluation order, no clock, no randomness, no `long double`; names and signatures
unchanged (`mmPast`, `mmBelow` and `mmAbove` are file-local); nothing outside the step's
change-table files and this status file changed; no result, golden, fixture or dump changed.
Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: the pins and the battery on the owner's Windows build. No E18-F1 row:
`cold_plate_generator.hpp` is not an [F]-owned contract header. Left as recorded, from the
review's optional notes: an absurd length still prints as a long integer (a 1e300 m height as 304
digits), and the turn-clearance comment is unchanged.

The last commit on the branch is this docs-only evidence commit.

### 2A.1 — round-2 review: a zero floor and the channel width in a sum (2026-11-24)

Code commit `accb9a8` (generator, its header comment and test 3); this entry is the docs-only
commit after it. The round-2 review approved `affcdbe` with one should_fix and one optional note;
both are taken.

**The defect (should_fix).** When the height equals the channel depth plus the cover, the floor
`H - d - c` is zero in decimal but binary rounding noise in double, a few `10^{-16}` mm either side
of zero, and `mmPast` printed that noise: height 9, depth 6, cover 3 mm gave "The floor under the
channels is 0.000000000000001 mm", and 10, 6.9, 3.1 mm gave "-0.000000000000001 mm". The defect
dates from `f7e0fdf`.

**The fix.** `mmPast` snaps a value or limit whose magnitude is below `kLengthTolerance` (1 pm,
`10^{-9}` mm) to 0 before formatting. The rules already treat lengths that close as equal, so the
ordering is unaffected: the floor reads 0 against the limit 0.5. Both cases now read "The floor
under the channels is 0 mm", and the suggestion is unchanged (at least 9.5 and 10.5 mm).

**The note (optional, taken).** Deviation 4 of the previous entry left descriptive lengths at four
figures, so the `PlateTooNarrow` message read "too narrow for one 4 mm channel with 0.5 mm side
walls. Widen the plate to at least 5.0004 mm", where `4 + 2 \times 0.5 = 5`. `MmPast` now also
records the figure count the pair settled on, and a new file-local `mmUpTo(metres, maxSig)` prints
the channel width at the fewest figures, from four up to that count, that read back within 1 pm.
It is used for the channel width in `PlateTooNarrow` and in `TurnTooClose`. The message now reads
"one 4.0004 mm channel ... at least 5.0004 mm" and "each 4.0004 mm turn ... at least 16.5004 mm".
A width that is exact at four figures still prints as before ("one 4 mm channel"). The depth,
cover and end wall in the floor and length messages are not in a sum the message prints, so they
still print at four figures.

**Test 3, new cases** (appended; no existing case edited):

| Case | Checks |
| --- | --- |
| floor 9 - 6 - 3 mm | `WallTooThin` under `HeightZ`; "The floor under the channels is 0 mm"; no run of more than 10 figures |
| floor 10 - 6.9 - 3.1 mm | the same |
| one 4.0004 mm channel in 5.0002 mm | "too narrow for one 4.0004 mm channel"; no long run |
| serpentine 4.0004 mm turns in 16.5002 mm | "each 4.0004 mm turn"; no long run |
| one 4 mm channel in 4 mm | "too narrow for one 4 mm channel" (unchanged where four figures are exact) |

**Byte comparison.** The test binary built from `affcdbe` and the one built from `accb9a8` print
the same output except for the two new zero-floor lines and the channel width in the two
`4.0004 mm` lines, which are the intended changes (`diff` of the two runs). The fourteen named-error
messages and the eleven message-format lines are byte-identical.

**Negative control.** The new test built against the `affcdbe` generator, swapped in from
`git show` and restored before the commit: `plate::cold_plate_generator: 6 check(s) failed`. The
failures are the two "floor prints 0" checks (got `0.000000000000001` and `-0.000000000000001`),
their two "no run of more than 10 figures" checks, and the two channel-width checks (got "one 4 mm
channel" and "each 4 mm turn").

**Fuzz probe.** The reviewer's scratch probe (about 284k near-limit specs over `TooManyChannels`,
`PlateTooNarrow`, the floor rule, `ChannelTooShort` and `TurnTooClose`, both patterns), relinked
against `accb9a8` (scratchpad, not committed): `checked 284124, fails 0`, longest digit run 9, and
no message with a run of more than 10 figures (128 on `affcdbe`, all floor-at-zero).

**Commands and the output relied on.**

- `ninja -C native/build/dev-linux-gcc -j 8`: no warning under `-Wall -Wextra -Werror` (no new file,
  so CMake did not re-run). `ctest ... -R 'cold_plate_generator'`: 1 of 1 passed.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `accb9a8`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  57.13 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-035357.log`, with `plate::cold_plate_generator ... Passed 0.91 sec`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `accb9a8`:
  `wincross compile check PASSED` (log `wincross-20261124-035459.log`).

**Per-environment pins (E18 [F] ruling 8), for the Windows session to confirm.** Unchanged: the
port bands and the mesh are not touched this round, so the default parallel mesh
`0x9185c86dbbd8a497`, the default serpentine mesh `0x9a7c695c91249a5b` and
`writeColdPlateSpec(default serpentine).dump()` `0x6c80a094b4855557` hold. The new message texts
come from `std::to_chars` and `std::from_chars`, exact on every conforming library; the Windows run
of the battery confirms them.

Rules kept: fixed evaluation order, no clock, no randomness, no `long double`; public names and
signatures unchanged (`MmPast`, `mmPast` and `mmUpTo` are file-local; the header gains two comment
sentences only); nothing outside the step's change-table files and this status file changed; no
result, golden, fixture or dump changed. Not run: the web gate (nothing under `src/`,
`validation/`, `scripts/` or the package files changed). Not verified here: the pins and the
battery on the owner's Windows build. Still left as recorded: an absurd length prints as a long
integer (a 1e300 m height as 304 digits).

The last commit on the branch is this docs-only evidence commit.

### 2A.2 — 2026-11-24

Branch `agent/e18/2a.2-file-block-lowering` on this Linux aarch64 machine, from
`agent/e18/2a.1-generator-core` at `66c6071`. No pull request yet: the orchestrator opens it after
review.

**Change-table rows that belong to this step** (spec 2A lists changes by file, not by step; written
here before any code edit):

- `native/libs/plate/src/design_lower.cpp` (modify): regenerate when geometry is absent and a
  supported block exists; refuse on an unsupported one.
- `native/libs/app/include/cryo/app/app_state.hpp` (modify, [F]-owned): `ColdPlateGeneratorBlock`,
  `PlateLabState::generator` and `generatorNotice`. The four mutators (`createColdPlate`,
  `applyColdPlateGenerator`, `detachColdPlateGenerator`, `regenerateColdPlate`) are 2A.3's.
- `native/libs/app/src/app_state.cpp` (modify): `loadDesign` reset and adoption, `copyPlateAuthoring`
  and the writer (`plateSectionToOjson`). Create, apply and carry, the clear in `setPlateMesh` and
  `importPlateMesh`, the creation-method ids, the generalised invariant and `markUserEdit` are 2A.3's.
- `native/libs/app/src/plate_document_patch.cpp` (modify): the `generator` member between
  `meshImport` and `geometry`.
- `native/libs/app/tests/document_revision_test.cpp` (modify): the generator row in the
  mutation-family test (acceptance test 5).
- `native/libs/app/tests/geometry_document_test.cpp` (modify): key order, regeneration parity with
  `lowerDesign`, unsupported-version round trip (acceptance test 6).
- `native/libs/app/CMakeLists.txt` (modify): see "Deviations" below; the `cold_plate_state` test
  foreach entry stays 2A.3's.

Every other row is 2A.3 (`loadmap.{hpp,cpp}`, `cold_plate_state_test.cpp`), 2A.4 (the platelab UI
files, `window_app.cpp`, `plate_panel_model_test.cpp`), 2A.5 (the `src/` files, on hold) or 2A.6
(the fixture, `plate_e2e_generator.cmake`, `apps/cryostudio/CMakeLists.txt`, the docs).

**Built** (code commit `4456e0c`).

- `app_state.hpp` ([F]-owned; row added to the kickoff's E18-F1 table): `ColdPlateGeneratorBlock`
  {`std::optional<cryo::plate::ColdPlateSpec> spec`, `std::string verbatim`}, and
  `PlateLabState::generator` (after `meshImport`) and `PlateLabState::generatorNotice` (runtime
  only). `verbatim` is set only when `spec` is not.
- Writer (`plateSectionToOjson`): `generator` after `meshImport` and before `geometry`, present IFF
  set, from `writeColdPlateSpec(spec)` or from the verbatim text. Absent ⇒ no key.
- Patch (`plate_document_patch.cpp`): `patch.object(desired, "generator", patchGenerator)` between
  `meshImport` and `geometry`. A version-1 desired block owns the keys `writeColdPlateSpec` emits,
  in its order, so an unknown key in the document's block survives an edit in place; `firstPass`
  is owned only by a serpentine block. Any other desired block replaces the document's whole, and
  only when it differs. (Narrowed by the review fixes below: unknown keys are kept only when the
  document's block is itself a readable version-1 block, and `firstPass` is owned when either side
  is a serpentine.)
- `copyPlateAuthoring` copies `generator`; `generatorNotice` is not copied (spec: UI state). The
  plate slice, `plateDocumentKey` and `plateAuthoringKey` therefore carry the written block, so
  dirty, key and undo compare written blocks, not `ColdPlateSpec` values (E18 [F] ruling 27's
  carried note).
- `loadDesign`: resets `generator` and `generatorNotice` beside `jet` and `loop`, then adopts the
  block through `parseColdPlateSpec`. With embedded geometry the embedded plate is used; a notice is
  set when the block is unreadable, when its spec does not generate, or when the generated
  positions differ from the embedded ones (or the embedded geometry is an import): "The embedded
  plate differs from its cold plate parameters. The embedded plate is used; Regenerate rebuilds it
  from the parameters." Without embedded geometry the plate is regenerated (direct geometry:
  `rawImport` null, the file's `meshName`, a saved component tag becomes the
  `direct-mesh-component` review the embedded direct path already uses). When it cannot be
  regenerated the plate has no mesh and the notice says why. `newDesign` clears the notice.
- `lowerDesign`: after the sample-sentinel branch, a design with a `generator` block and no
  embedded geometry regenerates the mesh; a block this build cannot read ("Design plate.generator
  is version 99, which this build cannot read (it reads version 1), and the design embeds no plate
  geometry to solve instead.") or a spec that fails validation ("Design plate.generator cannot be
  generated: <validation message> The design embeds no plate geometry to solve instead.") refuses.
  Like the sample sentinel, the block wins over a `--mesh` override. (Since `ed1d9ce` the
  version is named from the block's JSON text; see the review fixes below.)

**Decisions the spec left open, made here and open to review:**

1. The regeneration rule. Spec 2A says "With no geometry it regenerates. Embedded geometry wins",
   and for lowering "Regenerate when geometry is absent and a supported block exists; refuse on an
   unsupported one". Read here as: the block is consulted only when `plate.geometry` is absent; a
   present but malformed `geometry` is the existing refusal, not a fallback. A version-1 block whose
   spec fails validation is treated like an unsupported one (lowering refuses; the app has no
   plate), because the spec's "an invalid spec never replaces the plate" leaves nothing else to
   solve.
2. A generator design with no embedded geometry never keeps the session's previous mesh, even when
   the block cannot be regenerated. Today a legacy design without geometry keeps the session mesh
   and shows a re-import hint; for a generator design that would solve another plate, which is the
   failure spec 2A's web section is written to prevent. Designs without the block are unchanged.
3. Notice texts. The spec names a "Regenerate notice" without wording; the texts above are this
   step's. An unreadable block with embedded geometry reuses `parseColdPlateSpec`'s own error.
4. `firstPass` in a Parallel block (hand-authored, or left by a pattern change) is kept on save:
   the writer never emits it for Parallel and the parser ignores it there, so dropping it would
   change the bytes of an unedited save. It is not in the key either way.

**Deviations from the spec:**

- `native/libs/app/CMakeLists.txt` links `cryo_plate_headers` PUBLIC on `cryo_app` (and on
  `cryo_app_headers`). The file's comment said `cryo_app`'s public headers expose no `cryo_plate`
  type; spec 2A's data model puts a `ColdPlateSpec` in `app_state.hpp`, so the plate include path
  must reach every consumer of `app_state.hpp`. Headers only: the `cryo_plate` library link stays
  PRIVATE. The comment is updated. The file is in spec 2A's change table (its test foreach row is
  2A.3's).
- The patch uses `patch.object(desired, "generator", patchGenerator)` where the change table says
  `patch.member(desired, "generator")`. `member` replaces the block whole, which drops unknown keys
  inside a version-1 block on any edit; the brief asks that unknown keys be kept. The position and
  the erase-on-absence are the same. Negative control below.
- Acceptance test 5 calls `applyColdPlateGenerator`, which is 2A.3's. The row here applies the
  change the way the spec's control flow says `applyColdPlateGenerator` will (`setPlateMesh` with
  the regenerated mesh, then the block, inside one plate transaction); 2A.3 can switch the row to
  the mutator. Test 6's fixture is seeded the same way, standing in for `createColdPlate`. The
  spec's "plateAuthoringKey changes" is checked through `documentKey()` (its plate part is
  `plateDocumentKey`, which `plateAuthoringKey` extends with two runtime fields and is file-local)
  and through `commitPlateEdit` returning true, which happens only when `samePlateAuthoring` is
  false.
- `generatorNotice` is added in this step (the spec's header row lists it with the 2A.3 mutators),
  because `loadDesign`'s mismatch notice is this step's.

**Tests.**

- Acceptance test 5, `app::document_revision`: two rows in 1A's mutation-family table
  ("plate.generator block", "plate.generator block kept verbatim"), each holding
  `documentDirty() == (serializeDesign() != baseline bytes)` with the bytes changed; and
  `testGeneratorRow`: from a clean saved default parallel plate, one changed field (cover 3 → 4 mm)
  commits one step, changes the document key, reads dirty with changed bytes; undo restores the
  block and both the key and the bytes are clean. A change to the block alone (`portDiameter`, same
  mesh) is a step and dirty, and undoes to clean. `firstPass = YMax` on the Parallel plate is no
  step and leaves the document clean (ruling 27's carried note).
- Acceptance test 6, `app::geometry_document`, for both default patterns: plate keys in the order
  `meshName`, `meshImport`, `generator`, `geometry`, `channels`; the saved block equals
  `writeColdPlateSpec(spec)`; reopen restores the spec with no notice, the mesh byte-equal
  (`memcmp`) and save, reopen, save byte-stable; with `plate.geometry` erased, the app (replacing a
  different session mesh) and `lowerDesign` both give the saved positions byte for byte, and the
  resave embeds the plate again; version 99 with an unknown nested key opens with no spec, the text
  verbatim and a notice, keeps the embedded mesh, and its subtree is byte-equal after a save, after
  a save with another edit and through save and reopen; version 99 without geometry has no plate,
  is still written verbatim, and lowering refuses naming "version 99"; an unknown key in a
  version-1 block survives an edit in place at its position; a mismatched cover keeps the embedded
  mesh with the Regenerate notice; `finThickness` 0 without geometry has no plate and lowering
  refuses "cannot be generated"; a design without the block clears it and saves without it. Plus a
  Parallel block carrying `firstPass` keeps it, byte-stable.
- Negative controls, each built and run against the two tests and restored before the commit
  (sources compared with `cmp` afterwards): `generator` out of `copyPlateAuthoring` (8 failures in
  `document_revision`, including "undo restores the block through copyPlateAuthoring"); the patch
  line removed (key order, block content, reopen and regeneration failures); `patch.member` in
  place of `patchGenerator` ("the unknown key survives an edit in place" for both patterns and
  "parallel firstPass: an unedited save keeps it"); `firstPass` always owned (the Parallel
  firstPass case); `loadDesign` without regeneration (8 failures); `lowerDesign` without the
  branch (6 failures, the regeneration one printing the old "Design references imported mesh"
  refusal).

**Absent block ⇒ byte-identical, on the committed fixtures.** The `cryostudio` binary built from
`66c6071` (2A.1's tip, kept in the scratchpad) against the one built from `4456e0c`, over every
tracked `*.json` file (235). No tracked design has a `plate.generator` key (Python check: 0).
- `cryostudio --save-roundtrip <file> <out>` (document-preserving save and fresh-build save): 29
  files load as designs; for all 29 both outputs are byte-identical between the two binaries
  (`cmp`) and the exit codes match.
- `cryostudio --open <file> --plate-use-sample --run-plate --dump-plate-json <out>` on the same 29:
  27 solve on both binaries with byte-identical canonical dumps; 2
  (`plate-e14-component-authoring`, `plate-e14-component-no-plate`) refuse on both with "Geometry
  revision needs review" and the same exit code. Without `--plate-use-sample` all 29 stop before
  the solve on both binaries (no mesh: the fixtures name STLs), which is why the sample was used.
- The native battery's byte-gated goldens and e2e dumps pass unedited (below).

**Commands and the output relied on.**

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`
  (CMake file changed) and `ninja -C native/build/dev-linux-gcc -j 8`: no warning under
  `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::(geometry_document|document_revision)' --output-on-failure`:
  `app::geometry_document ... Passed`, `app::document_revision ... Passed`,
  `100% tests passed, 0 tests failed out of 2`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `4456e0c`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  56.86 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-061514.log`, with `app::geometry_document ... Passed 0.07 sec`,
  `app::document_revision ... Passed 0.01 sec`, `plate::cold_plate_generator ... Passed 0.90 sec`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `4456e0c`:
  `wincross compile check PASSED` (log `wincross-20261124-061618.log`).

Left for 2A.3, as spec 2A splits it: `setPlateMesh` and `importPlateMesh` do not clear `generator`
yet, so until 2A.3 a "Use sample plate" or an STL import after opening a generator design keeps the
block, and the next open shows the mismatch notice. The four mutators, the carry and the
generalised void invariant are 2A.3's; the card and its read-only state are 2A.4's. Not run: the
web gate (nothing under `src/`, `validation/`, `scripts/` or the package files changed). Not
verified here: the battery on the owner's Windows build. The mismatch check compares float
positions read back from the file with freshly generated ones, which is exact here; the Windows run
confirms it there.

**Review fixes — 2026-11-24 (code commit `ed1d9ce`).** The review approved with one should_fix
and four notes.

- should_fix, `plate_document_patch.cpp` `patchGenerator`: it merged a new version-1 block into
  whatever block the document held, so a version-99 block replaced by a fresh Parallel block was
  saved with the version-99 `futureKey`, and a serpentine replaced by Parallel kept its old
  `firstPass`. Fixed as the reviewer proposed: the target block is parsed too; if it does not read
  as version 1 it is replaced whole (`target = desired`); `firstPass` is owned (`patch.member`) when
  either the desired or the target block is a serpentine, so a Parallel-to-Parallel edit still
  keeps a hand-authored `firstPass`. Unknown keys are kept for an edit to the same block only. The
  model cannot tell a fresh Parallel block from an edit of a readable Parallel one, so a readable
  version-1 Parallel block replaced by another Parallel block keeps its unknown keys and its
  `firstPass`; as far as the file can show, that is the same block. New `generatorReplacedBlock`
  in `app::geometry_document`: a serpentine (with `firstPass: "yMax"`), a version-99 (with
  `futureKey`) and a `null` block, each replaced by `seedGenerated(par)` (standing in for 2A.3's
  `createColdPlate`), save exactly `writeColdPlateSpec(par).dump()`; a Parallel block with
  `firstPass` and an unknown key keeps both through a `channelWidth` edit. Negative control: with
  the previous `plate_document_patch.cpp` the serpentine and version-99 cases fail.
- note, sample-sentinel precedence: a hand-edited design with `meshName` the sample sentinel, a
  block and no geometry lowered to the sample (the spec puts the generator branch after the
  sample branch) while `loadDesign` regenerated. One precedence now, the spec's: `loadDesign` does
  not regenerate for the sentinel. The block is adopted and written back, the mesh follows the
  ordinary `meshName` hint (`expectedMeshName` is the sentinel, which the shell stages as the
  sample; the legacy keep-session rule applies), and the notice reads "The design names the
  procedural sample plate and embeds no plate geometry, so the sample plate is used, not its cold
  plate parameters; Regenerate rebuilds the plate from the parameters." New
  `generatorSampleSentinel` in `app::geometry_document` checks the app (no regeneration, the hint,
  the notice, the block written back) and that `lowerDesign` gives `generateSamplePlate()`'s
  positions byte for byte. Negative control: with the previous `app_state.cpp` the app check
  fails.
- note, lowering's version text: the refusal named the version through `get<long long>()`, which
  wraps for an unsigned value above `LLONG_MAX`. It now prints the version's JSON text
  (`block["version"].dump()`) and compares that text with `"1"`. The parser's own error is not
  reused, as the reviewer offered, because it ends "the embedded mesh is used", which is false
  when lowering refuses for want of geometry; the app's no-geometry notice has its own wording too.
- note, non-object block: recorded as intended. `"generator": null`, or any other non-object
  value, counts as a present block that cannot be read, not as an absent one: it is kept verbatim
  (written back as `null`), and with no embedded geometry the app has no plate and lowering
  refuses. Replacing it with a version-1 block writes that block whole (covered above).
- note, `newDesign`: `app_state.cpp`'s `newDesign` gains one line, `plate.generatorNotice =
  std::nullopt;` (UI state outside `copyPlateAuthoring`). It sits outside the regions the brief
  lists for this lane (plate authoring copy, writer, loader, lowering); whoever merges this with
  lane 1B's `app_state.cpp` restore changes should expect it there.

Absent block: none of the fixes runs without a `generator` key (`patchGenerator` is reached only
through `patch.object(desired, "generator", ...)`, the sentinel test sits inside the
`generatorParse` branch, and lowering's refusal inside the generator branch), so the
byte-identical result above stands; the native battery's byte-gated goldens pass unedited.

Commands and output for the fixes:

- `ninja -C native/build/dev-linux-gcc -j 8`: no warning.
  `ctest ... -R 'app::(document_revision|geometry_document)$|plate::cold_plate_generator|plate::design_lower|cryostudio::.*lower'`:
  `100% tests passed, 0 tests failed out of 6`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `ed1d9ce`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  56.91 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-062534.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `ed1d9ce`:
  `wincross compile check PASSED` (log `wincross-20261124-062638.log`).

The last commit on the branch is this docs-only evidence commit.

### 2A.3 — 2026-11-24

Branch `agent/e18/2a.3-create-apply-carry` on this Linux aarch64 machine, from
`agent/e18/2a.2-file-block-lowering` at `ba0c6be`. No pull request yet: the orchestrator opens it
after review. 1B.1's `markUserEdit` and 2B.2's `carryPortsWithDatum` were already on that base.

**Change-table rows that belong to this step** (build step 3 of spec 2A, written down before any
edit): `app_state.hpp` (the create and apply mutators; [F]-owned, row added to E18-F1),
`app_state.cpp` (create, apply and carry; clear in `setPlateMesh` and `importPlateMesh`;
creation-method ids; generalised invariant; `markUserEdit` in the mutators), `loadmap.{hpp,cpp}`
(`carryFootprintByCentre` and the generator guard in `carryPortsWithDatum`),
`native/libs/app/CMakeLists.txt` (the test foreach entry) and the new `cold_plate_state_test.cpp`.
Left to 2A.4: the button, the card, Detach and Regenerate (with `detachColdPlateGenerator` and
`regenerateColdPlate`); to 2A.6: the fixture, the e2e script and the docs. Nothing under `src/`.

**Built** (code commit `516b712`).

- `AppState::createColdPlate(ColdPlatePattern)`: marks "New cold plate", then seeds once from
  `defaultColdPlateSpec`: wettedMode InternalChannels; channels enabled, Manual, SinglePhase,
  `fluid` cleared, 300 K, 0.02 kg/s, 2e5 Pa (the waterblock preset's keys); a 20 x 20 mm 200 W
  "die" centred on the plate when `plate.load.sources` is empty; the mesh through `setPlateMesh`
  named "Cold plate"; the block and the derived bands; then the creation method from
  `nativePlateTemplateCreationMethod(input, "cold-plate-parallel" | "cold-plate-serpentine")`. A
  Uniform result sets `voxelSize` to `kMinGeneratedWall` (0.5 mm). No carry: loads keep their
  coordinates.
- `nativePlateTemplateCreationMethod`: `cold-plate-parallel` takes the waterblock's Adaptive branch
  (`minCellSize` 0.5 mm); `cold-plate-serpentine` joins the `sco2-block` Uniform branch with its own
  notice: "This new serpentine cold plate uses Uniform/manual at 0.5 mm: Adaptive coupling does not
  qualify a multi-pass channel, so the solve is coarser and slower than a parallel-bore plate's. Its
  pressure drop leaves out the turn losses and is a lower bound." (D-E18-5). A capability issue
  still wins over both, as before.
- `AppState::applyColdPlateGenerator(spec)` returns `std::optional<ColdPlateSpecError>`. An
  invalid spec returns its named error before anything is marked or changed. Otherwise it marks
  "Edit cold plate", records the old footprint (the old block's `lengthX`, `widthY`; the mesh bbox
  extent when no readable block is set), calls `setPlateMesh` (which clears the block and bumps the
  revision once), assigns the block and the bands with no second bump, runs
  `carryFootprintByCentre`, and sets `generatorNotice` from its report (or clears it). wettedMode and
  the channel settings other than the ports are never written. The name is kept while a block is
  set, else "Cold plate".
- `carryFootprintByCentre(AppState&, oldSize, newSize)` in `loadmap` returns a
  `FootprintCarryReport {overhanging, unmoved}`: each load with no face, `-z` or `+z` moves by
  `\Delta x = \frac{L' - L}{2}`, `\Delta y = \frac{W' - W}{2}` and is listed when it then
  overhangs the plate (1 nm tolerance, so a flush load is not listed; a load fully off is kept);
  each side-face load is not moved and is listed; the IHS block and every source body with no
  component tag move by the same amount. An unlabelled load is named "load N". The carry trigger
  table row in `loadmap.hpp` is filled in.
- The generator guard: `carryPortsWithDatum` returns at once while `plate.generator` is set.
- Clear-on-replace: `setPlateMesh` and `importPlateMesh` reset `generator` and `generatorNotice`,
  so a preset load, "Use sample plate", an STL import and the CLI sample staging drop the block.
- Generalised invariant: `presetVoidClassificationHolds` is now a wrapper over
  `voidClassificationHolds(mesh, voxelSize, sealA, sealB, expectedComponents, sealed)` (presets
  pass 1, unchanged), and the failed result is built by `voidClassificationRefusal(error)` (the
  preset's message unchanged byte for byte). A generated plate under Uniform with InternalChannels
  must classify `channelCount` components (Parallel) or 1 (Serpentine) with its bands as seals,
  else `plate.result` is the refusal "The cold plate does not classify exactly 8 enclosed channels
  at the current voxel size; the wetted set would be wrong. Reduce the voxel size before solving."

**Decisions the spec left open, made here and open to review:**

1. Return types. The spec names the mutators but gives no signatures. `applyColdPlateGenerator`
   returns the validation error so 2A.4 can show it under the field; `createColdPlate` returns
   nothing (the default specs always generate).
2. The "die when no load exists" rule is read literally: a fresh `AppState` already carries the
   default 30 x 30 mm 400 W "die", so `createColdPlate` on a new design keeps that die and adds
   none. The spec's "What the user gets" line ("a 200 W die") therefore holds only after the loads
   were cleared. If the owner wants the 200 W die always, that is a one-line change here.
3. The invariant runs only with wettedMode InternalChannels. Under another mode the sealed cavity
   is not the wetted set (the reasoning that exempts the pool presets), and the spec's edge case
   says edits then rebuild only the mesh and ports, so nothing is refused.
4. `createColdPlate` sets `voxelSize` 0.5 mm only when the method is Uniform; a parallel plate on
   Adaptive keeps the design's voxel size. It does not clear the IHS block, source bodies, jet,
   loop or transient blocks the way a preset load does (the spec says nothing of them, and loads
   are kept).
5. The notice wording ("Loads keep their offset from the plate centre; "edge" now overhangs the
   plate. Side-face loads were not moved: "side".") is this step's; the spec gives none.

**Deviations from the spec:**

- `detachColdPlateGenerator` and `regenerateColdPlate`, listed with the four mutators in the
  `app_state.hpp` row, are not added: the brief for this step assigns Detach and Regenerate to
  2A.4. The E18-F1 row says so.
- The generated band is 2A.1's ruling-27 band (the mouth section of the cavity padded by
  `kPortBandPad`), not the spec's full-span band; test 4 checks it by value.
- The spec places the invariant in apply; `createColdPlate` runs it too (after the creation method
  is known), because a new serpentine is Uniform from the start.
- Observation, not changed: `window_staging.cpp` (`--plate-demo`) and `plate_e2e_cli.cpp`
  (`--plate-use-sample`) stage the sample through `setPlateMesh` after `loadDesign`, so a
  hand-edited design that names the sample sentinel and carries a block (2A.2's sentinel case)
  now loses the block when the shell stages the sample. That follows the spec's clear-on-replace
  rule; the 2A.2 sentinel notice's "Regenerate rebuilds the plate" then has no block to rebuild
  from in that path. Those files are not this step's.

**Tests.** `app::cold_plate_state` (new; spec 2A acceptance test 4):

- Edit: `createColdPlate(Parallel)`, wettedMode set to AllExceptBase, then `beginPlateEdit`,
  `applyColdPlateGenerator` with lengthX 100 mm, `commitPlateEdit`: the die's centre-to-plate-centre
  offset is unchanged to `10^{-15}` m and its size and power too; `channels.inlet` and `.outlet`
  equal `generateColdPlate(spec).inlet/outlet` and, by value, the ruling-27 bands (inlet x 5 to
  7 mm, y 7 to 53 mm, z 3 to 7 mm; outlet x 93 to 95 mm; each bound padded by 1 µm); the revision
  rose by exactly 1 and the commit added none; the transaction carried a mark; exactly one undo
  step, labelled "Edit cold plate"; wettedMode still AllExceptBase; the other channel settings
  unchanged; no refusal. `undoPlateEdit`: lengthX 80 mm, the old mesh pointer, the old inlet band,
  the die back, wettedMode still AllExceptBase. An invalid spec (fin 0) returns `WallTooThin` on
  `FinThickness`, marks nothing, pushes no step and changes no mesh, revision or block. A carry
  alone in a transaction does not mark.
- Carry: shrinking x 80 to 60 mm and growing y 60 to 70 mm moves an edge load to x = -10 mm (listed
  as overhanging), a `+z` load the same way, the IHS block and an analytic body by (-10, +5) mm;
  the `+x` side load is unmoved and listed; the die is not named. A load pushed fully off is kept
  and named "load 1"; a load flush with every edge is not listed; a component body is not moved;
  an apply with nothing to report clears a stale notice.
- Guard: 2B's datum case (plate, die below, bracket beside, a box inlet and a sphere outlet), the
  die tagged in `nextBodies`: with `plate.generator` set by hand `carryPortsWithDatum` leaves both
  ports unchanged; in a fresh state without it the same call moves both.
- Creation and invariant: with no load, create adds the centred 20 x 20 mm 200 W die, one revision
  bump, Adaptive with `minCellSize` 0.5 mm and no notice, Manual single-phase water; a serpentine
  is Uniform at 0.5 mm with the notice and no refusal, and five passes still classify one channel;
  a Parallel plate forced to Uniform classifies 8 channels at 0.5 mm, and at 2.5 mm (the 2 mm fins
  lost) the refusal names "8 enclosed channels" and the block is kept.
- Clear-on-replace, undo and the legacy load: `setPlateMesh`, `importPlateMesh` and a preset load
  each clear the block (and the notice); undo past `createColdPlate` (step labelled "New cold
  plate") restores the sample mesh pointer with no generator and redo brings the plate back;
  `loadDesign` of `validation/designs/plate-e0-sample-200w.design.json` over a generated plate
  leaves no generator and `serializeDesign()` contains no `"generator"`.

Negative controls, each a scratch edit built and run against the test and reverted by copying the
committed file back (`cmp` clean) before the gates:

- No guard in `carryPortsWithDatum`: `FAIL: guard: with plate.generator set, carryPortsWithDatum
  leaves both ports unchanged`.
- No load shift in `carryFootprintByCentre`: five failures, among them `FAIL: apply: the die centre
  to plate centre offset is unchanged — -0.010000000000000002,0 -> -0.020000000000000004,0`.
- `markUserEdit` in apply replaced by a second `++plateInputRevision`: `FAIL: apply: the user
  mutator marks the open transaction`, `FAIL: apply: the plate input revision rose by exactly 1 —
  2`, `FAIL: apply: exactly one undo step was recorded, labelled Edit cold plate — 1 Plate edit`.
- No clear in `setPlateMesh` and `importPlateMesh`: the three replace checks fail.
- The invariant expecting 1 component for Parallel: `FAIL: invariant: Parallel under Uniform at 0.5
  mm classifies channelCount (8) channels` and the 2.5 mm refusal names "one enclosed channel".

**Commands and the output relied on.**

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`
  (new test file) and `ninja -C native/build/dev-linux-gcc -j 8`: no warning under
  `-Wall -Wextra -Werror`.
- `native/build/dev-linux-gcc/libs/app/app_cold_plate_state_test` →
  `app::cold_plate_state: all checks passed`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::|design_preset|cryostudio::.*preset' -j 8` →
  `100% tests passed, 0 tests failed out of 51`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `516b712`:
  `native build OK`, `100% tests passed, 0 tests failed out of 257`,
  `Total Test time (real) =  55.55 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-064154.log`, with `app::cold_plate_state ... Passed 0.05 sec`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `516b712`:
  `wincross compile check PASSED` (log `wincross-20261124-064256.log`).

Absent block: a design without `plate.generator` never reaches the new code (the mutators are
called by nothing yet, the clear resets an already empty optional, the guard reads an empty
optional, and the preset invariant's wrapper and refusal text are unchanged), and the native
battery's byte-gated goldens and e2e dumps pass unedited. Not run: the web gate (nothing under
`src/`, `validation/`, `scripts/` or the package files changed). Not verified here: the battery on
the owner's Windows build; the GUI path (2A.4 adds the button and card). E18-F1 row added for the
two `app_state.hpp` declarations.

**Review fixes (2026-11-24, after the approving review of `e6e0c2d`).** Code commit `76973d4`.

- should_fix, stale notice across undo and redo: `copyPlateAuthoring` (the helper every restore
  path calls: `restoreFromHistory`, `cancelPlateEdit`, `newDesign`) now resets
  `generatorNotice` after copying the authored fields. The notice describes the edit or load that
  wrote it, so any state a copy lands on drops it. The reset sits in that helper, on 2A.2's line,
  and not in `restoreFromHistory`, whose plate branch the 1B lane (`agent/e17/1b.5-shell-integration`)
  rewrites; this keeps the two branches free of a conflict. Consequences, accepted: redo does not
  bring back the notice the redone edit produced, and undo does not bring back a notice that apply
  cleared (for example `loadDesign`'s Regenerate mismatch notice), because the history keeps no
  notice. 2A.4's card re-derives what it needs from the block. New check in
  `app::cold_plate_state`: narrow an 80 mm plate to 60 mm with an "edge" load at x = 0, commit;
  the notice names "edge"; undo gives the 80 mm plate and no notice; redo gives no notice. Negative
  control (the reset removed, rebuilt, run, file copied back): `FAIL: notice: undo leaves no
  overhang notice on the restored plate — Loads keep their offset from the plate centre; "edge"
  now overhangs the plate.` and `FAIL: notice: redo brings back no stale notice`.
- note, stale comment: the 2B sentence "No generator check here: spec 2A adds that guard..." above
  the guard in `carryPortsWithDatum` is deleted.
- note, component-body skip: the comment in `carryFootprintByCentre` now says that on the apply
  path `setPlateMesh` has already untagged every component body, so those bodies are carried as
  analytic boxes and the skip serves only a direct call.

Left open for [F], the owner or a later step (notes, no change here):

- Decision 2 (the die rule): on a fresh design `createColdPlate` keeps the default 30 x 30 mm 400 W
  "die" at (15, 15) mm and adds no 200 W centred die. Needs owner or [F] confirmation; the
  alternative is a one-line change in `createColdPlate`.
- Sample staging after a sentinel load (`window_staging.cpp`, `plate_e2e_cli.cpp`,
  `transient_cli.cpp`): `setPlateMesh(sample)` now drops a block that `loadDesign` kept, so a save
  on those paths loses it. For [F] or 2A.6: keep the block on those staging paths, or reword
  2A.2's sentinel notice for them.
- Decision 4: `createColdPlate` keeps the previous design's IHS block, source bodies, interfaces,
  jet, loop, transient and material. For 2A.6's headless test or [F]: whether "seeds the plate
  once" should clear them as `loadPlateDesignPreset` does.
- Known limitation: the invariant's refusal lives in `plate.result`, which undo and redo reset, so
  a redone edit that failed the invariant shows no refusal, and a later `voxelSize` change does not
  re-check. Same as the preset invariant today; 2A.4 may re-run the check if the card needs it.

Gates on `76973d4`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native`
→ `native build OK`, `100% tests passed, 0 tests failed out of 257`,
`Total Test time (real) =  55.13 sec`, `native ctest gate PASSED` (log
`native-ctest-20261124-065118.log`, `app::cold_plate_state ... Passed 0.04 sec`);
`/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` →
`wincross compile check PASSED` (log `wincross-20261124-065218.log`, incremental: it rebuilt
`app_state.cpp`, `loadmap.cpp` and the test). Not run: the web gate (nothing under `src/`,
`validation/`, `scripts/` or the package files changed). No `app_state.hpp` change in the fix.

The last commit on the branch is the docs-only commit that records these review fixes.
