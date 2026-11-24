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
| 2D.1 | γ · Duct module | [O] | IN REVIEW | 2026-11-24 (Linux, `ad16eb4`): `singlePhase/duct.{hpp,cpp}` with no caller; every spec 2D check value recomputed by hand and reproduced; `plate::duct` passes tests 1 and 2 (Shah-London table within 0.5 %, circle apparent friction within 3 % of Shah 1978, Leveque 1.302 and 1.490, rectangular thermal entry within 10 % of an independent H1 Graetz solve, transition continuous and nondecreasing, circle, square and parallel-plate limits, straight fixture `\alpha = 0.8`, serpentine and branched shapes); 9 mutations each fail it; native battery 256/256 with no golden or pin touched; wincross PASSED. `singlePhaseDuctNu` takes `Dh` as well (spec deviation). Review fixes `9eab9ee` (2026-11-24): `+\infty` at `x_b \leq 0` on every Re branch, ASCII tooltip minus, true fixed-`x^*` transition dip recorded for [F] (ruling 9); native 256/256 and wincross PASSED on `9eab9ee`. See the evidence log. |
| 2D.2 | γ · Momentum rewrite | [O] | IN REVIEW | 2026-11-24 (Linux, `a4ce1ab`): the single-phase march charges apparent friction from the duct shape, plenum port losses (`K_{in} = 0.5`, `K_{out} = 1.0` at `G_c = \dot{m}/A_c`) and mid-flux acceleration, with `dpFriction`, `dpPorts`, `dpAccel` and a trailing `const DuctShape* duct` (null is `ductShapeFromBins(bins, 0)`, which both orchestrators use until 2D.4); a hand-computed march and the test 3 identities pass in `plate::singlephase_unit` (7 mutations each fail it); native battery 253/256, the 3 failures exactly the single-phase pins 2D.5 and 2D.6 re-record (ruling 26: `plate::singlephase_golden_test` dP 29.1 to 62.6 Pa, `cryostudio::solver_thread` totalDP 29.11 to 62.57 Pa, the curve suction -58351.5 to -69428.3 Pa); wincross PASSED. See the evidence log. |
| 2D.3 | γ · h field and transition | [O] | IN REVIEW | 2026-11-24 (Linux, `13c3d9d`): `liquidH` calls `singlePhaseDuctNu` over each bin's edges `[j\,\Delta s, (j+1)\,\Delta s]`, and `SinglePhaseFieldPack` gains a trailing `const DuctShape* duct` (null is `ductShapeFromBins(bins, 0)`, as in the march); a hand-computed h profile (Re 1000, 3000, 6000), the fully developed limit, entrance decay, continuity at 2300 and 4000 and bin-count cases pass in `plate::singlephase_unit` (6 mutations each fail it); native battery 249/256, the 7 failures all native single-phase numbers moved by h (ruling 26): the 3 of 2D.2 (now also Tmax, Rjc and hMean), `cryostudio::plate_e2e_coolant_ceiling`, and 3 outside the spec's re-pin rows, for [F]: `plate::source_body`, `props::custom_table` and `cryostudio::plate_e2e_loop_secondary_setpoint`; the curve test's clamp arm now leads with the floor-boundary `PUMP_CURVE_NO_INTERSECTION`; wincross PASSED. See the evidence log. |
| 2D.4 | γ · Result plumbing | [O] | IN REVIEW | 2026-11-24 (Linux, `256897b`): Uniform passes `ductShapeFromBins(bins, dx)` and Adaptive `ductShapeFromBins(bins, 0)` to the march and the h field; `ChannelResult::dPParts` present only on an unfloored single-phase channel (ruling 30(c)), parts summing to dP; `ResultProvenance::channelsEngineVersion` on Adaptive single-phase results; `E7_SP_ENGINE_VERSION` = `e7-sp-native-1.0.0` (native only); `engineStamp` writes `;channels=` after `;coupled=` and before `;adaptive=`, member-count pin 8 to 9. `cryostudio::export_stamp` (spec test 5) and `cryostudio::plate_cli_json` (presence rules, real solves) pass, and each of 10 mutations fails one or both. Non-single-phase results byte-identical: 868 audited non-single-phase solves across the battery hash-identical before and after, 8 CLI dumps and 12 export files identical. Native battery 249/256, the 7 failures the same tests as 2D.3 (ruling 26, 30(d)), each with its pinned, 2D.3 and current value in the log; on the waterblock the port loss rose 3.74 %, `Nu_{H1}` fell 2.11 % and the Lévêque coefficient 0.48 %, as predicted; wincross PASSED. See the evidence log. |
| 2D.5 | γ · Self-golden | [O] | NOT STARTED | — |
| 2D.6 | γ · Re-pins and qualification | [O] | NOT STARTED | — |
| 2D.7 | γ · UI, release notes, docs, review | [O] | NOT STARTED | — |
| 2A.1 | δ · Generator core | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2A.2 | δ · File block and lowering | [O] | NOT STARTED | — |
| 2A.3 | δ · Create, apply and carry | [O] | NOT STARTED | — |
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

### 2D.1 — 2026-11-24

Branch `agent/e18/2d.1-duct-module` on this Linux aarch64 machine, based on
`agent/e17-e18-integration` at `c2ed9e0`. No pull request yet: the orchestrator opens it after review.

**Change-table rows that belong to this step** (written before any edit): the two adds
`native/libs/plate/include/cryo/plate/channels/singlePhase/duct.hpp` (DuctShape, ductShapeFromBins,
correlation declarations, uncertainty and tooltip constants) and
`native/libs/plate/src/channels/singlePhase/duct.cpp` (shape, `fRe_D`, `Nu_{H1}`, `Nu_T`, `F(x)`,
`singlePhaseDuctNu` with transition); the add `native/libs/plate/tests/duct_test.cpp` (formula check
values and fixture shapes); and the `native/libs/plate/CMakeLists.txt` row (add `duct.cpp`; add `duct`
to the test foreach list), whose two lines are the only edits to that file. Not this step: `march`,
`hField`, `couple`, `adaptive_channels`, `adaptive_plate`, `types.hpp`, `json_adapters`, the export,
UI and string-manifest rows, the self-golden and every documentation row (steps 2 to 7). Nothing calls
the module, so no result, golden, fixture or dump changes and no engine version moves. No contract
header is touched, so no E18-F1 row.

Code commit `ad16eb4`, review fixes `9eab9ee`. The last commit on the branch is a docs-only evidence commit.

**Interface added** (the spec names `DuctShape`, `ductShapeFromBins` and `singlePhaseDuctNu`; the rest
are chosen here and kept small), all in `cryo::plate`:

- `struct DuctShape { double areaC, gamma, alpha, fReD, nuH1, nuT; }` (the spec's six fields, in
  its order).
- `DuctShape ductShapeFromBins(const ChannelBins& bins, double extraLength)` and
  `DuctShape ductShapeFromGamma(double areaC, double gamma)`.
- `double ductRectFReD(double alpha)`, `ductRectNuH1(double alpha)`, `ductRectNuT(double alpha)`.
- `double ductFullyDevelopedFriction(double Re, double Dh, const DuctShape&)` (`f_{fd}`),
  `double ductApparentFrictionProduct(double x, double Re, double Dh, const DuctShape&)` (`F(x)`,
  m), `double ductPortLossDP(double Gc, double rhoIn, double rhoOut)` (Pa).
- `double ductLevequeNu(double Re, double Pr, const DuctShape&, double Dh, double xA, double xB)`,
  `double ductLaminarNu(...)` (same arguments, `Nu_{lam}`) and
  `double singlePhaseDuctNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA, double xB)`.
- Constants: `kDuctFReDCircle` 64, `kDuctNuH1Circle` 4.364, `kDuctNuTCircle` 3.657,
  `kDuctReLaminar` 2300, `kDuctReTurbulent` 4000, `kDuctRoughness` 1.5e-6 m, `kDuctDevelopingC`
  13.76, `kDuctLevequeH` 1.302, `kDuctNuBlendN` 5, `kPortKEntrance` 0.5, `kPortKExit` 1.0; the
  uncertainty fractions `kDuctHUncertaintyUp` 0.05, `kDuctHUncertaintyDown` 0.20,
  `kDuctFrictionUncertainty` 0.15, `kDuctPortUncertainty` 0.50, `kDuctTransitionUncertainty` 0.25;
  and the tooltip text `kDuctModelTooltip`.

**Formulas, sources, ranges and the check values reproduced before any code was written.** Each
value was recomputed with a short script outside the repo (`checks.py` in the session
scratchpad, Python, no repo code); `plate::duct` then asserts the same values against the module.

1. Shape factor and equivalent aspect ratio. `\gamma = A_c / D_{h,c}^2`, `A_c = V / (L + L_{extra})`,
   `D_{h,c} = \mathrm{median}(D_{h,j})`; for `\gamma \geq 1`,
   `\alpha = 2\gamma - 1 - 2\sqrt{\gamma^2 - \gamma} = \frac{1}{2\gamma - 1 + 2\sqrt{\gamma^2 - \gamma}}`;
   for `\gamma < 1`, `t = \min(1, \frac{1 - \gamma}{1 - \pi/4})` and
   `v = (1 - t)\,v_{square} + t\,v_{circle}`. Source: the rectangle identity
   `\frac{A}{D_h^2} = \frac{(1 + \alpha)^2}{4\alpha}` and the circle's `\frac{A}{D_h^2} = \frac{\pi}{4}`.
   Range: `\gamma \geq \pi/4`; branched channels take `\alpha = 1`. Check value: the 5 x 4 mm
   section, `A_c = 20` mm², `D_{h,c} = 4.444` mm, gives `\gamma = 1.0125` and `\alpha = 0.8`
   (script `0.799999999999998`); circle `\gamma = 0.7854`. Round trip `\alpha \to \gamma \to \alpha`
   exact to `10^{-12}` for `\alpha` from 1 to `10^{-8}` in the reciprocal form.
2. Fully developed laminar friction. `fRe_D = 96(1 - 1.3553\alpha + 1.9467\alpha^2 - 1.7012\alpha^3 + 0.9564\alpha^4 - 0.2537\alpha^5)`,
   circle 64. Source: Shah and London (1978). Range: `0 \leq \alpha \leq 1`, laminar. Check values:
   `\alpha = 1`: 56.918 (spec 56.9); 0.5: 62.229 (62.2); 0: 96 (96); 0.1: 84.704 (84.7). Against
   the Shah-London tabulated exact values (Darcy, `4 \times` Fanning 14.22708, 15.54806, 18.23278,
   20.58464): `+0.018\,\%`, `+0.060\,\%`, `+0.007\,\%`, `+0.025\,\%` at
   `\alpha = 1, 0.5, 0.25, 0.125`, exact at 0. Monotone decreasing over `[0, 1]`.
3. Laminar-equivalent Reynolds number. `Re^* = Re \frac{64}{fRe_D}`,
   `f_{fd} = f_{Churchill}(Re^*, \frac{1.5 \times 10^{-6}}{D_h})`. Source: Jones (1976), J. Fluids
   Eng. 98:173-181; Churchill (1977). Range: all Re; equals `fRe_D / Re` when laminar. Check
   values: `Re^*/Re` = 1.12442 for `\alpha = 1` (spec 1.125, which is Jones' closed form
   `\frac{2}{3} + \frac{11}{24}\alpha(2 - \alpha)` = 1.125 exactly; the two agree to `5 \times 10^{-4}`),
   0.66667 for `\alpha = 0`, 1.0 for the circle. In the module `f_{fd} Re / fRe_D = 1` to
   `10^{-9}` for Re 10 to 1000 on four shapes.
4. Apparent friction product. `F(x) = x f_{app} = \sqrt{13.76^2 w^2 \frac{x D_h}{Re} + (f_{fd}\,x)^2}`,
   `\Delta p_f = (F(x_b) - F(x_a)) \frac{G^2}{2 \rho D_h}`, `w = 1` for `Re \leq 2300`, 0 for
   `Re \geq 4000`, linear between. Source: Muzychka and Yovanovich (2009), J. Fluids Eng.
   131:111105, Fanning `3.44 / \sqrt{x^+}` with `n = 2` (Darcy `13.76 = 4 \times 3.44`; written in
   `f` rather than `fRe` the short-duct asymptote `f_{app} = 3.44\sqrt{\nu / (V x)}` does not
   depend on the length scale, so the `D_h` form equals the `\sqrt{A}` form). Range: `x \geq 0`,
   current bin Re and `D_h`. Check values, circle, Fanning `f_{app} Re` at
   `x^+ = \frac{x}{D_h Re}`: 0.01: `\sqrt{34.4^2 + 16^2} = 37.939` (spec 37.9) against Shah's
   (1978) correlation `\frac{3.44}{\sqrt{x^+}} + \frac{1.25/(4x^+) + 16 - 3.44/\sqrt{x^+}}{1 + 0.00021 (x^+)^{-2}}`
   = 38.545 (spec 38.55), `-1.57\,\%`; 0.05: 22.196 (22.2) against 21.718 (21.7), `+2.20\,\%`.
   Limits: `F(0) = 0`, `F` finite as `x \to 0`; `\frac{dF}{dx} \to f_{fd}` far downstream
   (within `10^{-3}` at `x^+ = 1`, `10^{-5}` at `x^+ = 10`); `F = f_{fd} x` for `Re \geq 4000`;
   continuous in Re at 2300 and 4000. The implied incremental pressure-drop number
   `K(\infty) = \frac{13.76^2}{2\,fRe_D}` is 1.48 for the circle (Shah 1978 gives 1.25), 1.66 for
   the square and 0.99 for parallel plates (not a spec check value; recorded).
5. Port losses. `\Delta p_{ports} = 0.5 \frac{G_c^2}{2\rho_{in}} + 1.0 \frac{G_c^2}{2\rho_{out}}`,
   `G_c = \dot{m} / A_c`. Source: Crane Co. (2009), Technical Paper 410 (sharp entrance 0.5, exit
   1.0). Range: a plenum at each port. Check value: constant `\rho` gives
   `1.5 \frac{G_c^2}{2\rho}` (to `10^{-15}`). The module carries the two K values and
   `ductPortLossDP`; step 2's march decides where it charges them.
6. Acceleration. `\Delta p_{acc} = \frac{1}{2}(G_a + G_b)\left(\frac{G_b}{\rho_b} - \frac{G_a}{\rho_a}\right)`.
   Source: the discretised `dp = -G\,dv`. Range: single-phase liquid. Check values, by hand
   (`G_a = 900`, `G_b = 1100`, `\rho_a = 998`, `\rho_b = 990`): constant area gives
   `G^2(\frac{1}{\rho_b} - \frac{1}{\rho_a})` = 6.5586 both ways; constant `\rho` gives
   `\frac{G_b^2 - G_a^2}{2\rho}` = 200.4008 both ways. This identity belongs to `march.cpp` (step 2)
   and is not in the duct module.
7. Fully developed laminar Nu. `Nu_{H1} = 8.235(1 - 2.0421\alpha + 3.0853\alpha^2 - 2.4765\alpha^3 + 1.0578\alpha^4 - 0.1861\alpha^5)`,
   `Nu_T = 7.541(1 - 2.610\alpha + 4.970\alpha^2 - 5.119\alpha^3 + 2.702\alpha^4 - 0.548\alpha^5)`,
   circle 4.364 and 3.657. Source: Shah and London (1978). Range: `0 \leq \alpha \leq 1`. Check
   values: `\alpha = 1`: 3.6102 / 2.9787 (spec 3.61 / 2.98); 0.5: 4.1258 / 3.3887 (4.13 / 3.39); 0:
   8.235 / 7.541. Against the tabulated exact values (`Nu_{H1}` 3.60795, 4.12330, 5.33106, 6.49033,
   8.23529; `Nu_T` 2.97653, 3.39158, 4.43875, 5.59773, 7.54060) every point is within `0.09\,\%`.
   `Nu_T / Nu_{H1}` = 0.825 on the square (the spec's 0.83 lower bound). `Nu_{H1}` is monotone over
   `[0, 1]`; the `Nu_T` fit has a shallow minimum at `\alpha = 0.937` and rises `0.32\,\%` to
   `\alpha = 1`, a property of the source's fit inside its stated accuracy (`Nu_T` never drives h).
8. Thermal entrance, bin mean.
   `Nu_{Lev} = 1.302 \left(\frac{fRe_D}{64}\right)^{1/3} (D_h Re\,Pr)^{1/3}\,\frac{1.5\,(x_b^{2/3} - x_a^{2/3})}{x_b - x_a}`,
   `Nu_{lam} = (Nu_{H1}^5 + Nu_{Lev}^5)^{1/5}`. Source: the Leveque asymptote for uniform wall flux
   scaled by wall shear, `Nu_x = \Gamma(2/3) \left(\frac{fRe}{18 x^*}\right)^{1/3} = 0.5167 \left(\frac{fRe}{x^*}\right)^{1/3}`
   (Fanning `fRe`; Muzychka and Yovanovich, "Laminar flow friction and heat transfer in
   non-circular ducts and channels, Part II", Compact Heat Exchangers, 2002, Eq. 39, read here
   from `mhtlab.uwaterloo.ca/pdf_papers/mhtl02-12.pdf`); with the circle's Fanning 16,
   `0.5167 \times 16^{1/3} = 1.30200`. The mean is `\frac{3}{2}` of the local value (their Eq. 40),
   and the same paper blends the Graetz asymptotes with "`n \approx 5`" (their Eq. 50, citing the
   AIAA 98-2586 model that became Muzychka and Yovanovich 2004, J. Heat Transfer 126:54-61; the
   journal paper itself was not reachable here). Note that M&Y modify `C_2` for a better fit; the
   spec keeps the pure Leveque constant, which is what its check values use. Range: laminar,
   liquids. Check values: local coefficient 1.302 (circle) and
   `1.302 \times 1.5^{1/3} = 1.4904` (parallel plates, spec 1.490); mean from `x_a = 0`:
   `1.5 \times 1.302 = 1.953` (circle); circle local at `x^* = 0.01`: `Nu_{Lev} = 6.0433`,
   `Nu_{lam} = 6.2640` (spec 6.26) against Shah-London's
   `4.364 + 8.68 (10^3 x^*)^{-0.506} e^{-41 x^*}` = 6.1606 (spec 6.16), `+1.7\,\%`. Fully developed
   limit: `Nu_{lam} \to Nu_{H1}` (within `10^{-4}` at `x^* = 10`, `10^{-9}` at `x^* = 10^5`).
9. Transition and turbulent blend. `N_L = Nu_{lam}(2300, x)`; for `2300 < Re \leq 4000`,
   `Nu = (1 - t) N_L + t \max(N_L, Nu_{Gn}(4000, Pr))`, `t = \frac{Re - 2300}{1700}`; for
   `Re > 4000`, `Nu = \max(Nu_{Gn}(Re, Pr), N_L)`. Source: the existing scheme in
   `correlations.cpp` and Gnielinski (1976). Range: `Re > 2300`. Check values: continuous to
   `10^{-9}` at 2300 and 4000, and nondecreasing in Re over 2000 to 5000 at `x^* = 10^{-3}`, both
   reproduced for a channel's fixed bin whose `x^* = 10^{-3}` at Re 2300 (Pr 0.7, 2, 5, 50; circle,
   square, `\alpha = 0.25`, plates). Holding `x^*` itself fixed as Re varies is a different reading,
   and there the check value does not hold for every Pr. The local value at fixed `x^*` is
   `\max(Nu_{Gn}(Re), N_L(x^*_{2300}))` above 4000 with `x^*_{2300} = \frac{x^* Re}{2300}`, so
   `N_L` falls as Re grows while `Nu_{Gn}` has not yet overtaken it. Measured with a probe linked
   to the built library (Re 2000 to 5000 in steps of 0.1), the total drop from the running
   maximum, `\max_{Re} \frac{\max_{Re' \leq Re} Nu(Re') - Nu(Re)}{\max_{Re' \leq Re} Nu(Re')}`, is:
   - at `x^* = 10^{-3}`: Pr 0.7: circle `3.6\,\%`, square `2.2\,\%`, `\alpha = 0.25` `5.4\,\%`,
     plates `11.0\,\%`; Pr 1.0: `0.20\,\%`, `0.002\,\%`, `0.79\,\%`, `3.4\,\%`; Pr 1.5: plates
     `0.057\,\%`, the other shapes rounding only (`10^{-15}`); Pr 2, 3, 5, 7 and 50: rounding only.
   - at `x^* = 10^{-4}`: Pr 0.7 to 1.5: `21` to `23\,\%` on every shape; Pr 2: `19` to `22\,\%`;
     Pr 3: `13` to `19\,\%`; Pr 5: `3.3` to `13\,\%`; Pr 7: `0.4` to `5.6\,\%`; Pr 50: rounding only.
     Liquids are therefore affected too.
   - in the fixed bin (the same probe, bin `[0.9x, 1.1x]` with `x^* = 10^{-3}` or `10^{-4}` at
     Re 2300): no drop at all, for every Pr and shape above. The bin reading is monotone by
     construction: for fixed `x_a, x_b`, `N_L` does not depend on Re, the blend is nondecreasing
     in `t` and `\max(Nu_{Gn}(Re), N_L)` is nondecreasing in Re.

   So the spec's check value "nondecreasing in Re over 2000-5000 at `x^* = 10^{-3}`" holds at a
   fixed `x^*` only for `Pr \geq 1.5` (plates from Pr 2), and holds for any Pr at a fixed bin. The
   bin is what the h field and the flow split evaluate (step 3 passes each bin's own `x_a, x_b`),
   so the test asserts the fixed-bin reading for Pr 0.7, 2, 5 and 50 and the fixed-`x^*` reading
   only for `Pr \geq 2`. **For [F] under ruling 9:** confirm that the fixed-bin reading is the one
   the spec's "monotone blend" and this check value mean. The fixed-`x^*` dip is the spec's own
   blend (`N_L` taken at Re 2300 per the formulas section), not an artefact of the code, and
   removing it would change the formula.

**Rectangular thermal-entry values (acceptance test 1).** The spec asks for Shah-London
rectangular values for `\alpha` 1, 0.5 and 0.25 and records that they were not transcribed. The
table (Wibulswas 1966) could not be reached from this machine: the DTIC report AD0736260, the
Wibulswas thesis on core.ac.uk and the Purdue and Memorial University copies all returned a
challenge page or 403. Values recalled from memory were not used: they disagreed with the solve
below by more than 10 %, so they are unreliable. The references in the test are instead the
local `Nu_{x,H1}` of the H1 Graetz problem from an independent finite-volume solver written for
this step (C++, in the session scratchpad, not in the repo): fully developed velocity from
`-\nabla^2 u = 1`, then `U \frac{\partial\theta}{\partial x^*} = \nabla^2\theta` on the
cross-section in `D_h` units, uniform cell-centred grid, Dirichlet wall at the unknown
peripherally uniform `\theta_w(x^*)`, the total wall flux fixed at the perimeter (mean flux 1),
backward Euler in `x^*` with 300 steps per doubling, `Nu_x = \frac{1}{\theta_w - 4x^*}`. It
reproduces the tabulated fully developed values (`fRe_D` 56.895, 62.175, 72.914 and `Nu_{H1}`
3.6087, 4.1242, 5.3318 for `\alpha` 1, 0.5, 0.25, against 56.908, 62.192, 72.931 and 3.6080,
4.1233, 5.3311), and in parallel-plate mode `fRe_D` 95.997, `Nu` 8.2354 and
`Nu_x(x^* = 0.0025)` = 11.858 against Shah-London's 11.858. Grid change from 48 to 96 cells
across the short side moves the entry values by at most `0.2\,\%`. Model against the solve
(`1/x^*` = 10, 20, 40, 60, 100, 200): `\alpha = 1`: `+3.5`, `+4.9`, `+5.6`, `+6.3`, `+7.2`, `+8.2\,\%`;
`\alpha = 0.5`: `+1.9`, `+2.8`, `+3.3`, `+3.8`, `+4.7`, `+5.9\,\%`; `\alpha = 0.25`: `+0.7`, `+1.2`,
`+1.3`, `+1.1`, `+1.0`, `+1.7\,\%`. All within the 10 % gate; the model reads high near the inlet of
square ducts, where the corners thicken the thermal layer. A model up to 8.2 % above the solve
puts the true h at 0.92 of the model or more, inside the spec's stated `+5\,\%/-20\,\%` band.

**Shape from fixtures (acceptance test 2)**, `channelGeodesic` on the module fixture inputs, then
`ductShapeFromBins(bins, dx)`: straight 5 x 4 mm channel `A_c = 20` mm² (to `10^{-12}`),
`\alpha = 0.8` within `10^{-9}` (script `0.8000000000000046`); serpentine `\gamma = 1.02305`,
`\alpha = 0.739`, `fRe_D = 58.01` (`+1.96\,\%` of 56.9, gate 3 %), `Nu_{H1} = 3.713`
(`+2.84\,\%` of 3.61, gate 4 %); branched: the square's values, measured `A_c` kept. Rerun bit-identical.

**Choices made where the spec is silent or inconsistent** (also in the report):

- `singlePhaseDuctNu` takes `Dh` between `shape` and the bin edges. The spec writes
  `singlePhaseDuctNu(Re, Pr, shape, x_a, x_b)`, but its formula needs `D_h` (`(D_h Re\,Pr)^{1/3}`)
  and `DuctShape` carries no diameter field. The alternative was to recover the channel diameter
  from the shape as `D_{h,c} = \sqrt{A_c / \gamma}`. It was rejected for two reasons: it is
  undefined when `\gamma` is NaN (the circle fallback), and it would mix the channel `D_{h,c}`
  with the bin Re inside `(D_h Re\,Pr)^{1/3}`, while `liquidH` divides Nu by the bin `D_h`.
  Passing the bin `D_h` keeps Nu, Re and h on one length, the same "current bin Re, `D_h`"
  convention the spec gives for `F(x)`. Only step 3 (same lane) calls it, and spec 2E does not.
  For [F] to ratify the six-argument signature when 2D.7 writes `sp-duct-model.md`.
- `\alpha` is evaluated as `\frac{1}{2\gamma - 1 + 2\sqrt{\gamma^2 - \gamma}}`, the same root without
  cancellation at large `\gamma`; `\gamma = +\infty` gives plates (`\alpha = 0`), NaN or
  `\gamma \leq 0` the circle; `\alpha` is 1 wherever `\gamma < 1` (no rectangle exists there).
  Branched shapes keep the measured `A_c` and `\gamma`.
- The interpolation and the transition blend are written as `(1 - t) v_{sq} + t\,v_{circle}` and
  `N_L + t(\max(N_L, Nu_{Gn}) - N_L)`: algebraically the spec's forms, exact at the ends and
  monotone in `t` under rounding. The one input where the rewrite differs is `N_L = +\infty`
  (`x_b \leq 0`), where it would give `\infty - \infty` = NaN; `singlePhaseDuctNu` returns a
  non-finite `N_L` before the blend, so the singularity is `+\infty` on every Re branch, as the
  spec's form gives (review fix, `plate::duct` asserts it at Re 2000, 3000, 4000 and 5000).
- `ductLevequeNu` returns the local value when `x_b \leq x_a`, `+\infty` at `x_b \leq 0` (the
  entrance singularity), and 0 when Re, Pr or `D_h` is not positive; `F(x)` is 0 for `x \leq 0`
  or `Re \leq 0`.
- The uncertainty reads "true h up to 5 % above, up to 20 % below the model". The tooltip
  constant does not name the engine version; step 7 adds it from the version constant step 4
  defines. Its minus is an ASCII hyphen (`+5 %/-20 %`): the app font
  (`native/apps/cryostudio/ui/ui_font.cpp`) does not load U+2212, and every other non-ASCII
  character in the string (é, ê, ±, the en dash, Δ) is in its glyph set (review fix; the test
  asserts the string has no U+2212).

**Commands and output relied on.**

- `python3 -I checks.py` (scratchpad): the values above.
- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`
  (new source and test), `ninja -C native/build/dev-linux-gcc -j 8` (no warnings), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'plate::duct' --output-on-failure`:
  `Test #118: plate::duct ... Passed`, `100% tests passed, 0 tests failed out of 1`.
- Negative controls, one at a time on the uncommitted module and restored after: Leveque
  constant 1.25 (10 checks fail), developing coefficient 12 (4), blend exponent 3 (23), one
  `fRe_D` coefficient (6), no Jones `Re^*` (13), no wall-shear scaling (5), no laminar floor above
  Re 4000 (20), branched not square (1), median replaced by the minimum (3).
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` on `ad16eb4`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  58.61 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-021725.log`; it shows `plate::duct ... Passed 0.03 sec`, and
  `plate::singlephase_unit`, `plate::singlephase_golden_test` and `plate::determinism_guard`
  passing unedited).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` on `ad16eb4`:
  `wincross compile check PASSED` (log `wincross-20261124-021833.log`).

No existing test, golden, fixture or dump changed, and no engine version moved: the module has no
caller. Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package
files changed). Not verified here: the Shah-London rectangular table itself (see above), the
Muzychka and Yovanovich 2004 and 2009 journal papers (the 2009 friction model is checked through
Shah's 1978 correlation and the 2004 blend through the 2002 paper), Crane TP-410, Jones 1976, and
the test on the owner's Windows build.

**Review fixes, 2026-11-24 (`9eab9ee`).** The reviewer approved with three should_fix items and
three notes.

- should_fix 1: in `2300 < Re \leq 4000`, `x_b \leq 0` gave NaN (`\infty - \infty` in the
  rewritten blend). `singlePhaseDuctNu` now returns a non-finite `N_L` before the blend.
  `plate::duct` asserts `+\infty` at Re 2000, 3000, 4000 and 5000 for Pr 0.7, 2, 5 and 50 on four
  shapes. Negative control: with the guard removed, exactly those 32 checks fail (Re 3000 and
  4000).
- should_fix 2: the tooltip's U+2212 is now an ASCII hyphen; the test asserts its absence.
- should_fix 3: item 9 above now gives the total drop at fixed `x^*` (it previously gave the
  largest drop per unit Re step, `1.4 \times 10^{-4}`), measured with a probe linked to the built
  library, and flags the fixed-bin reading for [F] under ruling 9. The test comment says the same.
- Note on the `D_h` argument: the `\sqrt{A_c / \gamma}` alternative and why it was rejected are
  in the choices list above, for [F] to ratify in 2D.7.
- Notes on the Graetz references and on `K(\infty) = 1.48`: no change. The Shah-London
  (Wibulswas) table stays outstanding for whoever can transcribe it. Non-positive `D_h` is not
  guarded in `F(x)`; callers pass a geodesic `D_h > 0`.

No result, golden, fixture or engine version changed. Gates on `9eab9ee`:
`/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native`: `native build OK`,
`100% tests passed, 0 tests failed out of 256`, `Total Test time (real) =  57.91 sec`,
`native ctest gate PASSED` (log `native-ctest-20261124-023130.log`, `plate::duct ... Passed`);
`/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5`:
`wincross compile check PASSED` (log `wincross-20261124-023232.log`).

### 2D.2 — 2026-11-24

Branch `agent/e18/2d.2-momentum-rewrite` on this Linux aarch64 machine, based on
`agent/e18/2d.1-duct-module` at `c767a00` (E18 ruling 26: 2D.2 to 2D.6 are one chain on this lane
and merge together). No pull request: the orchestrator opens it after review. Code commit
`a4ce1ab`; the last commit on the branch is this docs-only evidence commit.

**What the march does with no shape passed (the split for steps 2 to 4).** Spec 2D, "Duct shape":
"`SinglePhaseMarchInput` and `SinglePhaseFieldPack` gain a trailing `const DuctShape* duct`; null
means `ductShapeFromBins(bins, 0)`." So the spec determines it. In this step neither orchestrator
passes a shape (couple.cpp and adaptive_channels.cpp are step 4's rows and are untouched), and
both runs use `ductShapeFromBins(bins, 0)`:

- Adaptive: this is already the spec's final shape (Adaptive passes extraLength 0), so step 4's
  pointer changes no Adaptive number.
- Uniform: `A_c = V / L` until step 4 passes `ductShapeFromBins(bins, dx)`, `A_c = V / (L + dx)`.
  Step 4 then lowers `A_c` by `\frac{L}{L + dx}`, which raises the port loss by
  `\left(\frac{L + dx}{L}\right)^2` and moves `\gamma`, `\alpha` and `fRe_D` slightly (on the
  sample-plate channels, `L = 54` mm and `dx = 1` mm, the port loss rises `3.7\,\%`). Per-bin A,
  `D_h`, G and Re are not affected by either.
- `SinglePhaseFieldPack` and the h field are step 3's rows; h does not change in this step (every
  `hMean` pin still passes, see below).

**Change-table rows that belong to this step** (written before any edit):
`native/libs/plate/include/cryo/plate/channels/singlePhase/march.hpp` (input gains
`const DuctShape* duct`; result gains `dpFriction`, `dpPorts`, `dpAccel`; header text),
`native/libs/plate/src/channels/singlePhase/march.cpp` (friction, ports, mid-flux acceleration;
the `lineLoss` include goes; header text) and `native/libs/plate/tests/singlephase_unit_test.cpp`
(momentum identities and parts tests, spec acceptance test 3). Nothing else is edited. No pinned
test, golden, fixture or expected file is edited and no engine version moves (step 4 bumps it).
No contract header is touched (march.hpp carries no [F] banner), so no E18-F1 row.

**Interface.** `SinglePhaseMarchInput` gains the trailing `const DuctShape* duct{nullptr}` (the
aggregate initialiser at `adaptive_channels.cpp:523` stays valid; GCC 13 and mingw-w64 raise no
`-Wmissing-field-initializers` for a member with a default initialiser). `SinglePhaseMarchResult`
gains `double dpFriction`, `dpPorts`, `dpAccel` (Pa). `march.cpp` now includes `duct.hpp` in
place of `cryo/cycle/lineLoss.hpp` and `cryo/types.hpp`.

**The march, as built** (spec 2D "Momentum" and "Formulas"). For bin `j` with
`x_a = j\,\Delta s`, `x_b = (j + 1)\,\Delta s`, `G_j = \dot{m} / A_j`,
`Re_j = \frac{G_j D_{h,j}}{\mu_j}` and the bin-start state `\rho_j, \mu_j = f(h_j)`:

- friction `\Delta p_{f,j} = \left(F(x_b) - F(x_a)\right) \frac{G_j^2}{2 \rho_j D_{h,j}}`, with
  `F(x) = \sqrt{13.76^2 w^2 \frac{x D_h}{Re} + (f_{fd}\,x)^2}` and
  `f_{fd} = f_{Churchill}\left(Re \frac{64}{fRe_D}, \frac{1.5 \times 10^{-6}}{D_h}\right)` from the
  2D.1 module (`ductApparentFrictionProduct`);
- ports `\Delta p_{in} = K_{in} \frac{G_c^2}{2 \rho_{in}}`, charged in bin 0's step, and
  `\Delta p_{out} = K_{out} \frac{G_c^2}{2 \rho_{out}}` after the last bin, `G_c = \dot{m} / A_c`,
  `K_{in} = 0.5`, `K_{out} = 1.0` (fixed K, spec 2D open question 3);
- acceleration `\Delta p_{acc,j} = \frac{1}{2}(G_j + G_{j+1})\left(\frac{G_{j+1}}{\rho_{j+1}} - \frac{G_j}{\rho_j}\right)`,
  `G_{j+1} = \dot{m} / A_{\min(j+1, n-1)}` and `\rho_{j+1} = \rho(h_j + Q_j / \dot{m})` as before;
- `P_{j+1} = P_j - \Delta p_{in}[j = 0] - \Delta p_{f,j} - \Delta p_{acc,j}`, floored at
  `p_{floor}` after every bin and again after `P_{exit} = P_n - \Delta p_{out}`;
  `\Delta p = \max(0, p_{in} - P_{exit})` as before. The parts are accumulated as charged, so
  `\Delta p_f + \Delta p_{ports} + \Delta p_{acc} = \Delta p` whenever nothing was floored.

**Hand recomputation before any code** (`march_hand.py` in the session scratchpad, Python, no repo
code). Duct: 2 x 2 mm square, `A = 4 \times 10^{-6}` m², `D_h = 2 \times 10^{-3}` m, 10 bins of
5 mm (`L = 50` mm), `\dot{m} = 2 \times 10^{-3}` kg/s, inlet 300 K and `2 \times 10^5` Pa; fluid
the singlephase_unit fixture table, `h = 4180\,(T - 290)`, `\rho = 1000 - 0.5\,(T - 290)`,
`\mu = 10^{-3}` Pa s.

- Shape: `A_c = \frac{V}{L} = 4 \times 10^{-6}` m², `\gamma = \frac{A_c}{D_{h,c}^2} = 1`,
  `\alpha = 1`, `fRe_D = 56.9184`.
- `G = G_c = 500` kg/(m² s), `Re = \frac{G D_h}{\mu} = 1000`, `w = 1`,
  `f_{fd} = 0.0569184000000772` (`= fRe_D / Re` to `10^{-12}`),
  `F(L) = 5.19932886499998 \times 10^{-3}` m.
- Adiabatic, `\rho = 995`: `\Delta p_f = F(L) \frac{G^2}{2 \rho D_h} = 326.591009108039` Pa;
  `\Delta p_{in} = 0.5 \frac{G_c^2}{2\rho} = 62.8140703517588`,
  `\Delta p_{out} = 1.0 \frac{G_c^2}{2\rho} = 125.628140703518`,
  `\Delta p_{ports} = 188.442211055276` Pa; `\Delta p_{acc} = 0`;
  `\Delta p = 515.033220163314` Pa, equal to the closed form
  `F(L) \frac{G^2}{2 \rho D_h} + 1.5 \frac{G^2}{2 \rho} = 515.033220163315`.
- Heated, 10 W per bin (100 W): `T_{out} = 311.961722488038` K, `\rho_{out} = 989.019138755981`;
  `\Delta p_f = 327.241525752982`, `\Delta p_{ports} = 189.201917767158`,
  `\Delta p_{acc} = 1.51941342376233` (closed form `G^2 \left(\frac{1}{\rho_{out}} - \frac{1}{\rho_{in}}\right) = 1.5194134237623`),
  `\Delta p = 517.962856943923` Pa. For direction, the old model on the same duct (round pipe of
  diameter `D_h`, `G^2/\rho` acceleration): friction 256.622 Pa, acceleration 1.519 Pa, no ports.
- Bin count, 10, 20 and 40 bins over the same 50 mm: adiabatic `\Delta p` 515.033220163314,
  515.033220163343, 515.033220163314; heated `\Delta p_{acc}` 1.51941342376233 at all three;
  heated `\Delta p` 517.962856943923, 518.005932714412, 518.028305259271 (friction at the local
  `\rho_j`, not bin-count independent, as the formula says).

`plate::singlephase_unit` asserts these numbers against the built march to `10^{-9}` relative
(`testMarchHandCase`).

**March identities (acceptance test 3, `testMarchIdentities`)**, all on synthetic bins with the
fixture table, `\rho` varying with T:

- parts sum to `\Delta p` to `10^{-9}` in every unfloored case below;
- adiabatic constant area: `\Delta p = F(L) \frac{G^2}{2\rho D_h} + 1.5 \frac{G^2}{2\rho}` to
  `10^{-9}`, friction telescopes to `F(L)`, `\Delta p_{acc} = 0` exactly;
- heated constant area: `\Delta p_{acc} = G^2 \left(\frac{1}{\rho_{out}} - \frac{1}{\rho_{in}}\right)`
  to `10^{-9}`; friction, ports and acceleration all positive; ports use `\rho_{in}` and
  `\rho_{out}`;
- constant density (the fixture table with `\rho = 995`), heated: `|\Delta p_{acc}| \leq 10^{-12} \frac{G^2}{\rho}`;
- adiabatic area step (half the bins at `A_2` = 2 and 8 mm²): `\Delta p_{acc} = \frac{G_2^2 - G_1^2}{2\rho}`
  (Bernoulli) to `10^{-12}`, positive in the contraction and negative in the expansion; ports
  referenced to `G_c = \dot{m} / A_c` with `A_c = V / L`, not a bin area;
- ports: `\Delta p_{ports}` equals `ductPortLossDP(G_c, \rho_{in}, \rho_{out})` bit for bit and
  `K_{in} \frac{G_c^2}{2\rho_{in}} + K_{out} \frac{G_c^2}{2\rho_{out}}` to `10^{-12}`, so a zero
  coefficient leaves no port loss, and `\Delta p - \Delta p_{ports} = \Delta p_f + \Delta p_{acc}`
  (the `K = 0` march);
- long duct, 200 bins over 2 m at Re 100 (`x^+ = \frac{L}{D_h Re} = 10`): the outlet bin's
  friction equals `f_{fd} \Delta s \frac{G^2}{2 \rho D_h}` to `10^{-5}`, the total lies above and
  within 1 % of `f_{fd} L \frac{G^2}{2 \rho D_h}`, and `f_{fd} Re = fRe_D` to `10^{-9}`;
- bin-count independence (10, 20, 40 bins): the adiabatic constant-area `\Delta p` and the heated
  port loss to `10^{-12}`, the heated acceleration to `10^{-9}`;
- the duct pointer: `nullptr` and `&ductShapeFromBins(bins, 0)` give bit-identical results; a
  passed `ductShapeFromBins(bins, \Delta s)` scales the port loss by
  `\left(\frac{L + \Delta s}{L}\right)^2` to `10^{-12}`; reruns are bit-identical (the existing
  determinism check now also compares the three parts);
- floor: with `p_{floor} = p_{in} - 400` Pa, the outlet port takes the exit below the floor, so the
  exit is floored, `\Delta p = 400` Pa and the parts as charged exceed it.

Negative controls, one at a time on the march and restored after (number of failing checks):
the old `G^2/\rho` acceleration (2, the area-step checks: at constant area the two forms agree),
entrance K 1.0 (11), `G_c` from bin 0's area (3), `F(x_b)` in place of the increment (10), the
outlet port at the inlet density (3), no floor after the outlet port (1), the null shape built
with extraLength `\Delta s` (21).

**Tests that now fail (hand-off to steps 5 and 6).** Every failure is a native single-phase pin
that spec 2D's change table re-records in step 5 or 6. Values from the gate run and from
temporary prints added and removed again (the tree was restored and rebuilt; `git status` clean):

1. `plate::singlephase_golden_test` (step 5 re-gates it on the native self-golden): the web-oracle
   per-channel dP gate (`10^{-2}` relative) on `plate-sp-waterblock`. Pinned (web): ch0 to ch4
   29.116020, 29.106392, 29.103133, 29.108276, 29.119069 Pa. Now: 62.574505, 62.568081,
   62.565891, 62.569367, 62.576591 Pa. Tmax, TbaseAvg, Rjc, the mixed exit T, mdot and the
   warning codes still pass. Reason it rose, ch0: ports add 28.00 Pa
   (`1.5 \frac{G_c^2}{2\rho}`, `G_c = \frac{0.004}{2.074 \times 10^{-5}} = 192.9` kg/(m² s));
   friction is 30.65 Pa (developing flow on a 54 mm channel at Re 348, `\alpha = 0.642`,
   `fRe_D = 59.2`), against about 21.3 Pa before; acceleration is 3.92 Pa, half the old `G^2/\rho`
   difference (about 7.8 Pa, from the end bins' areas).
2. `cryostudio::solver_thread` (step 5 re-pins it from the self-golden), the "sp golden pin" block
   (`solver_thread_test.cpp:469` and `:472-479`, `5 \times 10^{-4}` relative). Pinned: totalDP
   29.11057797533087 Pa; per-channel dP 29.11601997044636, 29.10639218246797, 29.10313291210332,
   29.10827618034091, 29.1190685396723 Pa. Now: totalDP 62.570886966880209 Pa; per-channel dP
   62.574504740769044, 62.568081001023529, 62.56589136418188, 62.569366920448374,
   62.576590932963882 Pa. Same reason as 1. The Tmax, TbaseAvg, Rjc, mixed exit T, mdot and hMean
   pins in the same block still pass (hMean 628.5425784998703 and the rest unchanged to the
   printed digits: h is step 3's).
3. `cryostudio::plate_e2e_loop_secondary_curve` (step 6 re-records it), the suction pressure of
   the 12 mm / 22.5 L/min post-solve floor arm (`plate_e2e_loop_secondary_curve.cmake:136`).
   Pinned: -58351.5 Pa. Now: -69428.3 Pa ("the loop drops (269428 Pa) exceed the pump discharge
   pressure 200000 Pa"). Reason: the plate in the loop runs the single-phase march, whose ΔP
   rose by the port losses and the developing-flow friction, so the suction pressure falls
   further. The test stops at its first failure, so the later arms were run by a copy of the
   script in the scratchpad with only this number changed: every arm passed, ending
   `PASS (byte-replay threads 1 vs 4 = MATCH, rerun = MATCH) run-plate-loop ok=1 stations=1 dPCommon 30200.7 Pa totalDuty 200.0 W split it=0 spread 0.000e+00 solves=40`.
   So `dPCommon` has moved too (the E15 status pins 5369.2 Pa on another fixture; step 6
   re-dumps those).

Still passing unedited, of the pins the change table names: both EXPECT_ITER pins
(`cryostudio::plate_e2e_loop_secondary_ua`, `EXPECT_ITER=3`, and
`cryostudio::plate_e2e_loop_secondary_cycle`, `EXPECT_ITER=6`), `cryostudio::plate_e2e_coolant_ceiling`,
`cryostudio::plate_e2e_loop_secondary_setpoint` and `coupled::plate_loop_split`. Step 6 still
re-checks them after step 3 changes h. No two-phase, supercritical, bath, E0, transient or
Adaptive test failed.

**Commands and output relied on.**

- `python3 -I march_hand.py` (scratchpad): the numbers above.
- `ninja -C native/build/dev-linux-gcc -j 8` (no warnings), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'plate::singlephase_unit' --output-on-failure`:
  `100% tests passed, 0 tests failed out of 1`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` on `a4ce1ab`:
  `native build OK`, `99% tests passed, 3 tests failed out of 256`,
  `Total Test time (real) =  54.14 sec`; serial rerun `0% tests passed, 3 tests failed out of 3`;
  `NATIVE CTEST FAILED. Unexpected failures: cryostudio::plate_e2e_loop_secondary_curve cryostudio::solver_thread plate::singlephase_golden_test`
  (logs `native-ctest-20261124-024131.log` and `native-ctest-rerun-20261124-024131.log`). The
  three are exactly the expected set above (ruling 26), so the gate passes for this step.
  `plate::singlephase_unit ... Passed`, `props::custom_table ... Passed`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` on `a4ce1ab`:
  `wincross compile check PASSED` (log `wincross-20261124-024405.log`).

**Choices and deviations** (also in the report):

- The inlet port loss is charged inside bin 0's step, so `P[0]` stays the inlet (plenum)
  pressure as before and the existing per-step floor covers it. The spec says "port losses at
  bin 0 and after the last bin" and names only the outlet port as a new floor point, which this
  reading satisfies.
- When the pressure floor acts, the three parts are reported as charged and their sum exceeds the
  floored `\Delta p`. The spec does not say how a floored channel's split is shown; steps 4 and 7,
  whose split rows must sum to the channel ΔP, need to decide it (scale, omit, or show as charged
  with the existing `marchPressureFloor` warning).
- "No port loss with a zero coefficient": K is fixed (open question 3) and the input takes no K,
  so the test proves that the port part is exactly the two K terms (and that removing it leaves
  friction plus acceleration), rather than running the march with K = 0.
- `G_c = \dot{m} / A_c` is infinite if a channel's `L + extraLength` is zero; geodesic channels
  always have `L > 0`, so it is not guarded.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: the test on the owner's Windows build.

### 2D.3 — 2026-11-24

Branch `agent/e18/2d.3-h-field` on this Linux aarch64 machine, based on
`agent/e18/2d.2-momentum-rewrite` at `f15721a` (E18 ruling 26: 2D.2 to 2D.6 are one chain on this
lane and merge together). No pull request: the orchestrator opens it after review. Code commit
`13c3d9d`; the last commit on the branch is this docs-only evidence commit.

**What `liquidH` does with no shape passed (the split for steps 3 and 4).** Spec 2D, "Duct shape":
"`SinglePhaseMarchInput` and `SinglePhaseFieldPack` gain a trailing `const DuctShape* duct`; null
means `ductShapeFromBins(bins, 0)`." So the spec determines it, and the h field reads the same shape
as the march. In this step neither orchestrator passes a shape (couple.cpp and adaptive_channels.cpp
are step 4's rows and are untouched):

- Adaptive: `ductShapeFromBins(bins, 0)` is already the spec's final shape, so step 4's pointer moves
  no Adaptive h.
- Uniform: `A_c = V / L` until step 4 passes `ductShapeFromBins(bins, dx)`, `A_c = V / (L + dx)`.
  That lowers `\gamma` by `\frac{L}{L + dx}` and so moves `\alpha`, `Nu_{H1}` and the Lévêque
  coefficient `(fRe_D / 64)^{1/3}`. On the waterblock channels (`L = 54` mm, `dx = 1` mm,
  `\alpha = 0.642`): `\gamma` 1.0499 to 1.0308, `\alpha` 0.642 to 0.705, `Nu_{H1}` `-2.1\,\%`, the
  Lévêque coefficient `-0.48\,\%`. Per-bin A, `D_h`, G and Re are not affected.

**Change-table rows that belong to this step** (written before any edit):
`native/libs/plate/include/cryo/plate/channels/singlePhase/hField.hpp` (pack gains the duct pointer;
D-E7-8 header note superseded) and `native/libs/plate/src/channels/singlePhase/hField.cpp`
(`liquidH` calls `singlePhaseDuctNu` with the bin edges). The task adds the h-field unit cases; they
go in `native/libs/plate/tests/singlephase_unit_test.cpp` (`plate::singlephase_unit`, a row of this
spec), as new functions only: no existing check is edited. No pinned test, golden, fixture or
expected file is edited and no engine version moves (step 4 bumps it). hField.hpp carries no [F]
banner and no contract header is touched, so no E18-F1 row.

**Interface.** `SinglePhaseFieldPack` gains the trailing `const DuctShape* duct{nullptr}`; the
aggregate initialiser at `adaptive_channels.cpp:525` (`{&bins, &result, &faceCell, &faceBin}`)
stays valid. `hField.cpp` includes `duct.hpp` in place of `correlations.hpp`; `singlePhaseNu` stays
for the two-phase, supercritical and line callers. The per-bin memo now holds the bin's h rather
than its liquid state: every face of a bin had the same inputs before as well, the property lookup
still happens once per bin at the first face of that bin, in face order, so the interpolator's clamp
flags are set in the same order.

**The field, as built** (spec 2D "Heat transfer" and "Formulas", D-E18-6, open question 4 at H1).
For bin `j` with edges `x_a = j\,\Delta s`, `x_b = (j + 1)\,\Delta s` (the march's edges), the bin's
`G_j` and `D_{h,j}`, and the liquid state at the bin temperature `T_j`:

- `Re_j = \frac{G_j D_{h,j}}{\mu_j}`, `Pr_j = \frac{c_{p,j} \mu_j}{k_j}`,
  `h_j = \frac{Nu_j\,k_j}{D_{h,j}}`, `Nu_j = \mathrm{singlePhaseDuctNu}(Re_j, Pr_j, \mathrm{shape}, D_{h,j}, x_a, x_b)`;
- laminar, `Re \leq 2300`: `Nu = Nu_{lam} = \left(Nu_{H1}^5 + Nu_{Lev}^5\right)^{1/5}`,
  `Nu_{Lev} = 1.302 \left(\frac{fRe_D}{64}\right)^{1/3} (D_h\,Re\,Pr)^{1/3}\,\frac{1.5\,(x_b^{2/3} - x_a^{2/3})}{x_b - x_a}`;
- transition, `2300 < Re \leq 4000`: `N_L = Nu_{lam}(2300)`, `t = \frac{Re - 2300}{1700}`,
  `Nu = (1 - t) N_L + t \max(N_L, Nu_{Gn}(4000, Pr))`;
- turbulent, `Re > 4000`: `Nu = \max(Nu_{Gn}(Re, Pr), N_L)`, with
  `Nu_{Gn} = \frac{(f/8)(Re - 1000) Pr}{1 + 12.7 \sqrt{f/8}\,(Pr^{2/3} - 1)}`, `f = (0.79 \ln Re - 1.64)^{-2}`.

Every face of bin `j` carries `h_j`; faces with bin `-1` take the last bin, as before.
`Nu_{H1}` is the point value (open question 4): the stated lower bound is `Nu_T / Nu_{H1}` = 0.825 on
the square, carried by `kDuctHUncertaintyDown` in duct.hpp.

**Hand recomputation before any code** (`hprofile.py` in the session scratchpad, Python, no repo
code). Channel: the 2D.2 hand duct, 2 x 2 mm square, `A = 4 \times 10^{-6}` m²,
`D_h = 2 \times 10^{-3}` m, 10 bins of 5 mm; the singlephase_unit fixture table, `\mu = 10^{-3}`
Pa s, `k = 0.6` W/(m K), `c_p = 4180` J/(kg K), so `Pr = 6.96667` and h does not depend on T.

- Shape: `\gamma = \frac{A}{D_h^2} = 1`, `\alpha = 1`, `fRe_D = 56.9184`, `Nu_{H1} = 3.610224`;
  fully developed `h = \frac{Nu_{H1} k}{D_h} = 1083.0672` W/(m² K) (D-E7-8 gave
  `\frac{4.36 \times 0.6}{0.002} = 1308` in every laminar bin).
- `\dot{m} = 2` g/s, `G = 500`, `Re = 1000`: `C = 1.302 \left(\frac{56.9184}{64}\right)^{1/3} (D_h Re Pr)^{1/3} = 3.01292` m^-1/3;
  per bin `Nu_{Lev}`, `Nu`, `h`:

  | bin | `x_a`–`x_b` (mm) | `Nu_{Lev}` | `Nu` | h, W/(m² K) |
  | --- | --- | --- | --- | --- |
  | 0 | 0–5 | 26.42945 | 26.42970 | 7928.91093569906 |
  | 1 | 5–10 | 15.52469 | 15.52680 | 4658.03962962907 |
  | 2 | 10–15 | 13.02134 | 13.02560 | 3907.67978780550 |
  | 3 | 15–20 | 11.62257 | 11.62928 | 3488.78528628762 |
  | 4 | 20–25 | 10.68214 | 10.69154 | 3207.46329546948 |
  | 5 | 25–30 | 9.98794 | 10.00024 | 3000.07084393204 |
  | 6 | 30–35 | 9.44532 | 9.46068 | 2838.20336363100 |
  | 7 | 35–40 | 9.00436 | 9.02295 | 2706.88363610014 |
  | 8 | 40–45 | 8.63579 | 8.65773 | 2597.31952789829 |
  | 9 | 45–50 | 8.32105 | 8.34648 | 2503.94432059621 |

- `\dot{m} = 6` g/s, `Re = 3000` (transition, `t = 0.41176`), `Nu_{Gn}(4000) = 31.65509`: bin 0
  `N_L = 34.88712` is above it, so `Nu = N_L`, h = 10466.136265943567; bins 1 to 9 blend, h =
  7526.81358321253, 6943.80229210483, 6618.11337621579, 6399.20429976731, 6237.66458590319,
  6111.44351732467, 6008.91520886127, 5923.25558818258, 5850.14452323359.
- `\dot{m} = 12` g/s, `Re = 6000`: `Nu_{Gn}(6000) = 48.60221` is above every bin's `N_L` (34.887
  at most), h = 14580.664354551493 in every bin.
- Long duct, 200 bins of 10 mm, `Re = 10`: inlet bin `x^* = \frac{x}{D_h Re Pr} = 0.0718`,
  `Nu_{Lev} = 4.51937`, `Nu = 4.78124` (1.324 `Nu_{H1}`), h = 1434.372825067552; outlet bin
  `x^* = 14.35`, `Nu = 3.610267`, h = 1083.0800736487574 (`Nu_{H1}` to `1.2 \times 10^{-5}`).

`plate::singlephase_unit` asserts all of these against the built field to `10^{-9}` relative,
through the real march (adiabatic and heated, which agree because h does not depend on T here).

**h-field unit cases** (`plate::singlephase_unit`, the four the task names):

- fully developed limit (`testHFieldLimitAndEntrance`): with three shapes passed through the
  pointer (the bins' square, a 4:1 rectangle, the circle) the outlet h of the long duct equals
  `\frac{Nu_{H1} k}{D_h}` of that shape to `10^{-4}`, and to `10^{-12}` with the Lévêque term made
  negligible (`Re = 10^{-9}`); every bin's h equals `singlePhaseDuctNu(Re, Pr, shape, D_h, j\,\Delta s, (j+1)\,\Delta s)\,k / D_h`
  bit for bit; null and `&ductShapeFromBins(bins, 0)` are bit-identical; a passed circle gives a
  higher h than the square; reruns are bit-identical;
- entrance (`testHFieldLimitAndEntrance`): h is above the fully developed value in every bin and
  falls strictly along the channel, for all three shapes;
- transition (`testHFieldTransition`): h at `Re (1 \pm 10^{-10})` equals h at `Re` to `10^{-9}` in
  every bin at 2300 and at 4000; h is nondecreasing in Re from 2000 to 5000 (steps of 10) in every
  fixed bin (the bin reading 2D.1 recorded for [F] under ruling 9: the field evaluates each bin's own
  edges); at Re 3000 the inlet bin keeps `N_L` where it is above `Nu_{Gn}(4000)`;
- bin count (`testHFieldBinCount`): `Nu_{Lev}` is a bin-edge average of `x^{-1/3}`, so it
  telescopes. Backing it out of h, `Nu_{Lev} = (Nu^5 - Nu_{H1}^5)^{1/5}`, the mean over each coarse
  bin's sub-bins equals the coarse bin's value to `10^{-10}` for 20, 40 and 80 bins against 10; each
  coarse bin's h lies strictly inside its sub-bins' range (the only bin-count effect is the
  nonlinear `n = 5` blend inside each bin); in the fully developed tail the outlet h of 100 and 200
  bins agrees to `10^{-4}`.

Negative controls, one at a time on `hField.cpp` and restored after (failing checks): `x_a` at the
bin centre (49), the local value at the bin centre (48), `x_b` one bin late (49), the duct pointer
ignored (9), laminar `Nu_{lam}` at every Re, no transition (41), Nu = 4.36 below Re 2300 (41); a
no-op edit as control (0).

**Tests that now fail.** Values from the gate run and from temporary prints added to the tests and
removed again; the "before" values are the 2D.2 tip (`f15721a`), rebuilt for the purpose and then
restored (`git status` clean). Each is a native single-phase number that moved because h rose: on
these laminar channels the entrance term lifts the bin-mean Nu well above 4.36 (high-Pr coolants
most, since `Nu_{Lev} \propto (Re\,Pr)^{1/3}`), so walls and dies run cooler.

The three 2D.2 already listed (re-pinned in steps 5 and 6), with the new values:

1. `plate::singlephase_golden_test` (web oracle, `plate-sp-waterblock`; step 5). Pinned (web): Tmax
   367.200559 K, TbaseAvg 364.803498 K, Rjc 0.324017 K/W, ch0 to ch4 dP 29.116020, 29.106392,
   29.103133, 29.108276, 29.119069 Pa. Now: Tmax 325.077097 K, TbaseAvg 321.941707 K, Rjc 0.109709
   K/W, dP 62.500996, 62.488726, 62.484396, 62.491003, 62.505044 Pa (2D.2: 62.574505 to 62.576591).
   Tmax, TbaseAvg and Rjc are new failures in this test: h rose, so they fell. The mixed exit T
   (302.392335 against 302.392337 K), mdot and the warning codes still pass.
2. `cryostudio::solver_thread` "sp golden pin" (step 5). Pinned: Tmax 367.2005589477206, TbaseAvg
   364.8034981538483, Rjc 0.32401749076924147, totalDP 29.11057797533087, per-channel dP
   29.116020 to 29.119069, per-channel hMean 628.5425784998703, 628.5762157325089,
   628.5876036480203, 628.5696421344641, 628.5319518145499. Now: Tmax 325.07709709070843,
   TbaseAvg 321.94170749672219, Rjc 0.10970853748361094, totalDP 62.49403378056649, per-channel dP
   62.500996387389023, 62.488725994044216, 62.48439622859587, 62.49100319025456,
   62.505043873679824, hMean 2288.7054701018524, 2289.2693789811283, 2289.4684867826418,
   2289.1652754763882, 2288.5214278094695 (3.64 times; 2D.2 left hMean unchanged). The mixed exit T
   (302.39233503404546) and per-channel mdot (0.0039990 to 0.0040008, 2D.2 exactly 0.004) still pass.
   dP fell slightly from 2D.2 because the cooler, more entrance-loaded heat input shifts the bin
   temperatures and so `\rho` and `\mu`; the channels now differ in h, so the split moves by up to
   `2 \times 10^{-4}`.
3. `cryostudio::plate_e2e_loop_secondary_curve` (step 6). The 22.5 L/min floor arm: pinned
   -58351.5 Pa, now -69426.4 Pa (2D.2: -69428.3). Run past it by a scratchpad copy of the script,
   every later arm passes except the last, the clamp arm (30 kPa curve, zero-length lines): it still
   refuses with `ok=0`, but its first code is now `PUMP_CURVE_NO_INTERSECTION` ("the search ended at
   0.350472 kg/s ... the flows above it drop the manifold inlet below the pressure floor"), where
   the script pins `LOOP_PRESSURE_BELOW_FLOOR` (march floor) and 2D.2 still passed it. Reason: the
   40-probe bisection converges onto the march-floor boundary; whether its last probe lands just
   above the boundary (floored, the floor row leads) or just below it (the floor-boundary form of
   `PUMP_CURVE_NO_INTERSECTION` leads) depends on the boundary's exact flow, which the plate model
   sets. Both are the same refusal. Spec test 8 asks the refusal arms to refuse "with the same first
   code", so step 6, which owns "recheck refusal arms", decides it.

New in this step:

4. `cryostudio::plate_e2e_coolant_ceiling` (step 6 re-records the fixture: "raise power only if the
   600 W case no longer crosses 373.15 K"). The 600 W MEG-30 % twin no longer raises
   `COOLANT_TABLE_CEILING`: before, the peak wetted wall was 541.24 K (die Tmax 578.27 K, Rjc 0.4977
   K/W, 180 iterations); now die Tmax is 397.90 K (Rjc 0.1908 K/W, 54 iterations) and no
   `SP_BOILING_ONSET` fires, so the wetted wall stays below 373.15 K. Run past it by a scratchpad
   copy: thread byte-replay, the async match and every later check pass.

Three more that the spec's change table does not list, each failing only on a native single-phase
number that moved with h. They belong with the step 6 re-pins, but no step of spec 2D owns their
files, so **for [F]**:

5. `plate::source_body` (`native/libs/plate/tests/source_body_test.cpp:464`), the realized coupled
   energy-balance pin `kChannelsEnergyRelErrorMax = 5e-7` on the single-phase M0 rig. Before:
   relError `1.17667870256 \times 10^{-7}` (Qout 100.000011767 W, die Tmax 335.48 K). Now:
   `6.55314290015 \times 10^{-7}` (Qout 99.9999344686 W, Tmax 323.98 K). Reason: Qout is
   `\sum h A (T_w - T_f)` from the final field, so a given wall residual of the converged outer loop
   (and the float32 rounding of the result field the pin's comment names) is multiplied by h, which
   rose. It stays five orders inside the 1 % the outer loop promises. Every other check passes.
6. `props::custom_table` (`native/libs/props/tests/custom_table_test.cpp:158`), the realized Picard
   residual pin "`T_{exit} = T_{in} + \frac{duty}{\dot{m} c_p}` to `10^{-7}` K". Before:
   `4.49967 \times 10^{-9}` K. Now: `1.24614 \times 10^{-6}` K (got 309.99999790635428, wantWall
   309.9999991524914). Same reason: duty is extracted from the final conduction field and scales
   with h at a given outer-loop wall residual (tolerance 0.05 K). The coolant-side identity (`10^{-9}`
   K) and every other check pass.
7. `cryostudio::plate_e2e_loop_secondary_setpoint` (`native/apps/cryostudio/plate_e2e_loop_secondary.cmake:115`),
   the IPA remap arm: "the 200 W wall above IPA's 300 K ceiling" no longer holds, so the station
   carries no `COOLANT_TABLE_CEILING` (pinned exactly one). Die Tmax of that arm: before 378.73 K,
   now 298.07 K. Everything before it passes (thread byte-replay, `closureIterations` 1, the freeze
   refusal); the main dump's `dPCommon` is 34832.2 Pa (2D.2: 34833.2). Like item 4, the arm needs a
   higher power or a lower-ceiling fluid.

Still passing unedited: both EXPECT_ITER pins (`cryostudio::plate_e2e_loop_secondary_ua`
`EXPECT_ITER=3`, `cryostudio::plate_e2e_loop_secondary_cycle` `EXPECT_ITER=6`),
`coupled::plate_loop_split`, `cryostudio::e16_defaults` (the Adaptive Waterblock), `plate::system`,
`plate::adaptive_channels`, `plate::hField` and every two-phase, supercritical, bath, E0 and
transient test. `ctest -L plate`: 2 failures, `plate::singlephase_golden_test` and
`plate::source_body` (items 1 and 5).

**Commands and output relied on.**

- `python3 -I hprofile.py` (scratchpad): the numbers above.
- `ninja -C native/build/dev-linux-gcc -j 8` (no warnings), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'plate::singlephase_unit' --output-on-failure`:
  `100% tests passed, 0 tests failed out of 1`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` on `13c3d9d`:
  `native build OK`, `97% tests passed, 7 tests failed out of 256`,
  `Total Test time (real) =  57.00 sec`; serial rerun `0% tests passed, 7 tests failed out of 7`;
  `NATIVE CTEST FAILED. Unexpected failures: cryostudio::plate_e2e_coolant_ceiling cryostudio::plate_e2e_loop_secondary_curve cryostudio::plate_e2e_loop_secondary_setpoint cryostudio::solver_thread plate::singlephase_golden_test plate::source_body props::custom_table`
  (logs `native-ctest-20261124-025817.log`, `native-ctest-rerun-20261124-025817.log`);
  `plate::singlephase_unit ... Passed`, `plate::duct ... Passed`. The seven are items 1 to 7 above.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` on `13c3d9d`:
  `wincross compile check PASSED` (log `wincross-20261124-025935.log`).

**Choices and deviations** (also in the report):

- The h-field cases are in `singlephase_unit_test.cpp` (new functions only), not a new test file,
  so the CMake test list is not touched.
- `singlePhaseDuctNu` takes `D_h` (the 2D.1 signature, pending [F] in 2D.7); the field passes the
  bin's `D_h`, the same length as Re and `h = Nu\,k / D_h`.
- The memo holds the bin's h (bit-identical to evaluating each face).

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: the test on the owner's Windows build; the peak wetted wall of the
ceiling twin after the change (no result field carries it; inferred from the absent
`SP_BOILING_ONSET`).

### 2D.4 — 2026-11-24

Branch `agent/e18/2d.4-result-plumbing` on this Linux aarch64 machine, based on
`agent/e18/2d.3-h-field` at `76ca59b` (E18 ruling 26: 2D.2 to 2D.6 are one chain on this lane and
merge together). No pull request: the orchestrator opens it after review. Code commit `256897b`;
the last commit on the branch is this docs-only evidence commit.

**Prerequisites checked in the code, not taken from the spec.** 2B.1:
`cryo::plate::E7_SP_ENGINE_VERSION_NATIVE` is an alias of `cryo::E7_SP_ENGINE_VERSION`
(`singlePhase/couple.hpp:34`), the joint bump left both at `e7-sp-0.3.0` (`types.hpp:62`,
`src/engine/plate/channels/singlePhase/version.ts:12`), and `couple.cpp` resolves ports through
`resolveChannelPorts` with the plate mesh minimum (`couple.cpp:121`). 1C: `export_stamp.{hpp,cpp}`
and `tests/export_stamp_test.cpp` exist; `engineStamp(PlateSimResult)` appends `;tec=`, `;ihs=`,
`;coupled=` and `;adaptive=`; `knownEngineVersions()` lists the constants by name, including
`E7_SP_ENGINE_VERSION_NATIVE`, so `e7-sp-native-1.0.0` enters it with no literal edit; the
member-count pin read 8. The canonical plate dump (`plate_cli_json.cpp`) writes the channels
through `to_json(ChannelResult)` and does not write the provenance block.

**Change-table rows that belong to this step** (written before any edit):
`native/libs/plate/src/channels/singlePhase/couple.cpp` (shape per ChannelGeom with extraLength dx,
passed to the march and the h field, `dPParts` post-assigned),
`native/libs/plate/src/adaptive_channels.cpp` (shapes per channel with extraLength 0, FluidChannel
parts, `dPParts`), `native/libs/plate/src/adaptive_plate.cpp` (stamp `channelsEngineVersion`; see
the deviations: the stamp went into `adaptive_channels.cpp` and this file is untouched),
`native/libs/core/include/cryo/types.hpp` ([F]-owned; E18-F1 row added),
`native/libs/core/src/json_adapters.cpp`, `native/apps/cryostudio/export_stamp.{hpp,cpp}`,
`native/apps/cryostudio/tests/export_stamp_test.cpp` and
`native/apps/cryostudio/tests/plate_cli_json_test.cpp`. Not this step: `export_tables` and its test,
`docs/export-formats.md`, the results panel, the string manifest, the web tooltip and every
documentation row (2D.7); the self-golden and the `solver_thread` re-pin (2D.5); every other re-pin
and the E16 rerun (2D.6). No pinned test, golden, fixture or expected file is edited.

**What changed.**

- Shapes: Uniform builds `ChannelGeom::duct = ductShapeFromBins(bins, dx)` once per channel, right
  after `channelGeodesic`, and passes `&duct` as `SinglePhaseMarchInput::duct` and
  `SinglePhaseFieldPack::duct`. Adaptive builds `ductShapeFromBins(bins, 0)` once per channel
  (single-phase only) and passes it through the two aggregate initialisers.
- `types.hpp`: `struct ChannelDpParts { double friction, ports, acceleration; }`,
  `std::optional<ChannelDpParts> ChannelResult::dPParts` (last member),
  `std::optional<std::string> ResultProvenance::channelsEngineVersion` (after
  `coupledEngineVersion`), and `E7_SP_ENGINE_VERSION` from `e7-sp-0.3.0` to `e7-sp-native-1.0.0`,
  its comment saying the web mirror is broken on purpose. `E7_SP_ENGINE_VERSION_NATIVE` stays the
  alias, so Uniform single-phase results stamp the new value as `engineVersion` and nothing else
  holds a copy.
- `dPParts` (ruling 30(c)): post-assigned on a single-phase channel when the march's
  `pressureFloored` is false and `p_{in} - P_{exit} \geq 0` (the drop was not clamped at zero),
  so wherever it is present `\Delta p_f + \Delta p_{ports} + \Delta p_{acc} = \Delta p` to
  rounding. A floored channel keeps `CHANNEL_MARCH_PRESSURE_FLOOR` and has no split. The march's
  `dpFriction`, `dpPorts` and `dpAccel` are unchanged (as charged). Adaptive's `FluidChannel`
  gains `dpFriction`, `dpPorts`, `dpAccel`, copied only from `SinglePhaseMarchResult`, and the
  derived-observable finiteness check covers the split.
- `channelsEngineVersion`: set to `E7_SP_ENGINE_VERSION_NATIVE` at the end of Adaptive
  `solveChannels` when the phase is single-phase; `engineVersion` keeps the Adaptive
  `algorithmVersion`.
- `json_adapters.cpp`: `writeOpt`/`readOpt` for `dPParts` (object `{friction, ports,
  acceleration}`) and for `channelsEngineVersion`; absent means no key.
- `engineStamp`: `;channels=<v>` after `;coupled=` and before `;adaptive=`, documented in the
  header.

**Tests.**

- Spec test 5, `cryostudio::export_stamp`: the member-count pin reads 9 (`static_assert` and
  runtime check) and the ninth member is named; the sentinel stamp is now
  `sentinel-base;tec=…;ihs=…;coupled=…;channels=sentinel-channels;adaptive=…`; a real Adaptive
  single-phase solve (the `adaptive_channels_test` box, synthetic CoolProp-free table) stamps
  `adaptive-hmm-0.1.1;channels=e7-sp-native-1.0.0;adaptive=adaptive-hmm-0.1.1`, with a coupled
  version added `;channels=` sits between `;coupled=` and `;adaptive=`; a real Adaptive two-phase
  solve stamps `adaptive-hmm-0.1.1;adaptive=adaptive-hmm-0.1.1`; a Uniform single-phase stamp is
  `e7-sp-native-1.0.0`; `e7-sp-native-1.0.0` is in `knownEngineVersions()` and every component of
  every stamp is known.
- Presence rules, `cryostudio::plate_cli_json`, on real solves with synthetic tables: (1) Uniform
  single-phase on the sample plate: every channel carries `dPParts`, the parts sum to dP to
  `10^{-9}` relative (ch0 7.5866814 Pa = 5.51140393 + 1.82336966 + 0.251907809), the dump gains
  exactly the `dPParts` key with the same values, it round-trips through `from_json`,
  `engineVersion` is `e7-sp-native-1.0.0` and `channelsEngineVersion` is absent; the port part lies
  in the band that `A_c = \frac{V}{L + dx}` gives, which excludes `A_c = \frac{V}{L}`. (2) The same
  plate at a 10 Pa inlet (floor 5 Pa inside every channel): `CHANNEL_MARCH_PRESSURE_FLOOR`, no
  `dPParts` member and no dump key on any channel, each still a single-phase channel with a dP.
  (3) Adaptive single-phase: split present and summing, port part in the `A_c = \frac{V}{L}` band,
  `engineVersion` the algorithmVersion, `channelsEngineVersion` `e7-sp-native-1.0.0`, the provenance
  JSON gains exactly that key and reads it back. (4) Adaptive two-phase and supercritical: no split,
  no `channelsEngineVersion`, channel dump keys equal to the pre-2D key set. (5) E0, Uniform and
  Adaptive: neither field, channels null. (6) A default `ChannelResult` and `ResultProvenance` dump
  the pre-2D key sets.
- Negative controls, one at a time and restored after (failing checks in plate_cli_json /
  export_stamp): `engineStamp` without `;channels=` (0 / 5); the Uniform split ignoring the floor
  (10 / 0); `channelsEngineVersion` on every phase (5 / 1); no `writeOpt` for `dPParts` (6 / 0); the
  Adaptive split on every phase (6 / 0); Uniform extraLength 0 (5 / 0); Adaptive extraLength 1 mm
  (1 / 0); the Uniform shape not passed to the march (5 / 0); no `readOpt` for
  `channelsEngineVersion` (1 / 0); `;channels=` after `;adaptive=` (0 / 3). Not covered by a test of
  this step: dropping the shape from the Uniform h-field pack alone; it moves h, which the 2D.5
  self-golden and the `solver_thread` re-pin gate.

**Absent means byte-identical** (non-single-phase paths). Three checks, the tree restored after
each (`git status` clean, rebuilt):

- Every plate solve of the whole battery: a temporary wrapper around `simulatePlate` (scratchpad
  patch to `simulate.cpp`, never committed) appended, per call, the process command line, the
  phase, Uniform or Adaptive, and an FNV-1a hash of the serialized warnings, channels
  (`to_json(PlateChannelsResult)`), provenance (`to_json(ResultProvenance)`), Tmax, TbaseAvg, Rjc
  and the T field. The battery ran with it on the 2D.3 tip (`76ca59b`) and on `256897b`: 1090 and
  1099 solves (the 9 extra are the new cases of the two edited tests). Leaving out single-phase
  results and the two edited tests, the 868 solves (762 Uniform with no channels result, among
  them the E0, flooded, bath and TEC solves and refusals; 75 Uniform two-phase; 13 Uniform
  supercritical; 18 Adaptive with no channels) are the same multiset of (command line, hash)
  before and after. Every single-phase hash changed, as expected.
- CLI dumps and exports, 2D.3 tip against `256897b`, `cmp`: `--dump-plate-json` of
  `plate-e0-sample-200w`, `plate-e1-sample-r134a`, `plate-flooded`, `plate-2c-thin-fin` and
  `plate-e14-m0-dies-channels`, `--dump-plate-loop-json` of `plate-e13-loop-2x1` and
  `plate-e13-loop-series-e0`, `--dump-transient-json` of `plate-e9-transient-gpu`: all 8 identical
  (for example e1 SHA-256 `51cde12528cf4242…`, transient `23f1e93958f256d1…`); `--export-dir` of
  the E1, E0 and flooded designs: all 12 files (`plate_summary`, `plate_channel_march`,
  `plate_sources`, `temperature_field.vtk`) identical.
- Adaptive single-phase numbers do not move: on the `plate_cli_json` Adaptive case, passing
  `&ducts[i]` and passing `nullptr` (temporary edit) print the same Tmax 300.37729893210388 K, dP
  1522.3393741977052 Pa, hMean 10580.793020784027 and first-bin h to 17 digits; with extraLength 0
  the shape is the one the null pointer builds (2D.2 and 2D.3 test that identity bit for bit).

**Tests that fail now (hand-off to steps 5 and 6).** The same seven as 2D.3, no new one. The only
change from 2D.3 is the Uniform shape's extraLength (dx in place of 0): with a temporary switch
back to 0 the golden run reproduced the 2D.3 values exactly (dP 62.500996 Pa, Tmax 325.077097 K).
Values from the gate run, the test output and temporary prints removed again:

1. `plate::singlephase_golden_test` (step 5). Pinned (web): Tmax 367.200559 K, TbaseAvg 364.803498
   K, Rjc 0.324017 K/W, ch0 to ch4 dP 29.116020, 29.106392, 29.103133, 29.108276, 29.119069 Pa.
   2D.3: Tmax 325.077097, TbaseAvg 321.941707, Rjc 0.109709, dP 62.500996, 62.488726, 62.484396,
   62.491003, 62.505044. Now: Tmax 325.164837 K, TbaseAvg 322.026562 K, Rjc 0.110133 K/W, dP
   63.463736, 63.451645, 63.447377, 63.453894, 63.467735 Pa. Mixed exit T, mdot and the warning
   codes still pass.
2. `cryostudio::solver_thread`, "sp golden pin" (step 5). Pinned: Tmax 367.2005589477206, TbaseAvg
   364.8034981538483, Rjc 0.32401749076924147, totalDP 29.11057797533087, per-channel dP
   29.11601997044636 to 29.1190685396723, hMean 628.5425784998703 to 628.5319518145499. 2D.3: Tmax
   325.07709709070843, TbaseAvg 321.94170749672219, Rjc 0.10970853748361094, totalDP
   62.49403378056649, hMean 2288.7054701018524 to 2288.5214278094695. Now: Tmax 325.16483697722964,
   TbaseAvg 322.02656150720105, Rjc 0.11013280753600525, totalDP 63.456878022166428, per-channel
   dP 63.463736448204145, 63.451644698507152, 63.447376930940663, 63.453893945523305,
   63.467735007579904, hMean 2277.5580006941132, 2278.1109922225914, 2278.3062681669348,
   2278.0087187699446, 2277.3771915062262. Mixed exit T 302.39233509649534 and per-channel mdot
   (0.0039991 to 0.0040008) still pass.
3. `cryostudio::plate_e2e_loop_secondary_curve` (step 6). The 22.5 L/min floor arm: pinned
   -58351.5 Pa, 2D.3 -69426.4 Pa, now -69907.4 Pa ("the loop drops (269907 Pa) exceed the pump
   discharge pressure 200000 Pa"). Run past it by a scratchpad copy of the script: every later arm
   passes except the clamp arm, which still refuses with `ok=0` and still leads with the
   floor-boundary `PUMP_CURVE_NO_INTERSECTION` (search ended at 0.349454 kg/s, 2D.3 0.350472),
   ruling 30(d) for step 6; with that check relaxed the script ends
   `PASS (byte-replay threads 1 vs 4 = MATCH, rerun = MATCH) run-plate-loop ok=1 stations=1 dPCommon 30738.1 Pa totalDuty 200.0 W split it=0 spread 0.000e+00 solves=40`
   (2D.2: dPCommon 30200.7 Pa).
4. `cryostudio::plate_e2e_coolant_ceiling` (step 6): the 600 W MEG-30 % twin still raises no
   `COOLANT_TABLE_CEILING` (pinned: raised). Die Tmax 398.23 K, Rjc 0.1914 K/W, 54 iterations, no
   warning (2D.3: 397.90 K, 0.1908 K/W, 54). With the expectation off the script passes:
   `PASS (byte-replay threads 1 vs 4 = MATCH) run-plate ok=1 Tmax 398.23 K Rjc 0.1914 K/W 54 iters`.
   The dump carries `dPParts` (ch0 136.019 Pa = 104.935 + 27.366 + 3.718).
5. `plate::source_body` (ruling 30(d), step 6): realized coupled energy balance pinned below
   `5 \times 10^{-7}`; 2D.3 `6.55314290015 \times 10^{-7}`, now `6.56427686039 \times 10^{-7}`.
6. `props::custom_table` (ruling 30(d), step 6): Picard residual pinned at `10^{-7}` K; 2D.3
   `1.24614 \times 10^{-6}` K, now `1.235 \times 10^{-6}` K (T_exit 309.99999790587316 K, duty
   199.99998281902305 W); the coolant-side identity still holds to 0.
7. `cryostudio::plate_e2e_loop_secondary_setpoint` (ruling 30(d), step 6): the IPA remap arm
   expects one `COOLANT_TABLE_CEILING` and gets 0; its die Tmax is 298.15 K (2D.3 298.07 K). The
   main dump's `dPCommon` is 35630.9 Pa (2D.3 34832.2 Pa).

**The step 2 and 3 predictions** (waterblock channels, `L = 54` mm, `dx = 1` mm), read from the
shapes the orchestrator now builds (`ductShapeFromBins(bins, 0)` and `(bins, dx)`, temporary print)
and the march parts:

| Quantity | extraLength 0 (2D.3) | extraLength dx (2D.4) | Change | Predicted | Held |
| --- | --- | --- | --- | --- | --- |
| `A_c`, m² | `2.07407 \times 10^{-5}` | `2.03636 \times 10^{-5}` | `\frac{54}{55}` | | |
| `\gamma`, `\alpha` | 1.0500, 0.6417 | 1.0309, 0.7048 | | 1.0499 to 1.0308, 0.642 to 0.705 | yes |
| port loss, ch0, Pa | 27.9941 | 29.0408 | +3.739 % | +3.7 % (`(\frac{55}{54})^2 = 1.03738`) | yes |
| `Nu_{H1}` | 3.82734 | 3.74648 | -2.113 % | -2.1 % | yes |
| Lévêque coefficient `(\frac{fRe_D}{64})^{1/3}` | `fRe_D` 59.2271 | `fRe_D` 58.3747 | -0.482 % | -0.48 % | yes |
| friction, ch0, Pa | 30.5886 | 30.5046 | -0.27 % | | |
| acceleration, ch0, Pa | 3.9182 | 3.9183 | 0 | | |
| dP, ch0, Pa | 62.5010 | 63.4637 | +1.54 % | | |
| hMean, ch0 | 2288.705 | 2277.558 | -0.49 % | | |

Tmax rose 0.088 K, from the lower h.

Still passing unedited: both EXPECT_ITER pins (`cryostudio::plate_e2e_loop_secondary_ua`,
`cryostudio::plate_e2e_loop_secondary_cycle`), `coupled::plate_loop_split`,
`cryostudio::e16_defaults`, `plate::adaptive_channels`, `plate::singlephase_unit`, `plate::duct`,
`plate::system` and every two-phase, supercritical, bath, E0 and transient test.

**Commands and output relied on.**

- `ninja -C native/build/dev-linux-gcc -j 8` (no warnings), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(plate_cli_json|export_stamp)$' --output-on-failure`:
  `100% tests passed, 0 tests failed out of 2`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` on `256897b`:
  `native build OK`, `97% tests passed, 7 tests failed out of 256`,
  `Total Test time (real) =  56.85 sec`; serial rerun `0% tests passed, 7 tests failed out of 7`;
  `NATIVE CTEST FAILED. Unexpected failures: cryostudio::plate_e2e_coolant_ceiling cryostudio::plate_e2e_loop_secondary_curve cryostudio::plate_e2e_loop_secondary_setpoint cryostudio::solver_thread plate::singlephase_golden_test plate::source_body props::custom_table`
  (logs `native-ctest-20261124-034015.log`, `native-ctest-rerun-20261124-034015.log`);
  `cryostudio::plate_cli_json ... Passed`, `cryostudio::export_stamp ... Passed`,
  `plate::singlephase_unit ... Passed`, `plate::duct ... Passed`. The seven are items 1 to 7 above,
  so the gate passes for this step (ruling 26 and ruling 30(d)).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` on `256897b`:
  `wincross compile check PASSED` (log `wincross-20261124-034136.log`).
- The byte checks above: the audit patch, `cli.sh` and `compare.py` in the session scratchpad;
  `compare.py`: `non-single-phase solves (excluding the two edited tests): before 868 after 868`,
  `identical multiset: True`.

**Choices and deviations** (also in the report):

- `channelsEngineVersion` is stamped in `adaptive_channels.cpp` (`solveChannels`), not in
  `adaptive_plate.cpp`, which the change table names: the fixed-mesh loop-station evaluator
  (`libs/coupled/src/adaptive_station.cpp`) calls `solveAdaptiveChannels` directly, so a stamp in
  `adaptive_plate.cpp` would miss Adaptive single-phase loop stations. `adaptive_plate.cpp` is not
  edited.
- `dPParts` is also withheld when the march's drop was clamped at zero (`p_{in} < P_{exit}`), the
  one other case where the parts would not sum to `ChannelResult::dP`. With positive friction and
  port parts it needs a strong net expansion from bin 0 to the last bin; no fixture reaches it.
- The `dPParts` JSON adapter pair is file-local in `json_adapters.cpp` (found by ADL);
  `json_adapters.hpp` is not in the change table and is not edited.
- The test cases use synthetic CoolProp-free property tables (the singlephase_unit and
  adaptive_channels_test fixtures) so the presence rules run on real solves in the two app tests.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: the tests on the owner's Windows build; supercritical and bath designs
through the CLI (no design file in the repo reaches them headless; the in-process audit covers the
golden tests' solves).
