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
| 2B.5 | α · Checks and Channels card | [O] | MERGED (PR #111) | 2026-11-24 (`782298e`): Uniform `checkPorts` (`resolveChannelPorts` on the placement preview, body layers only when a body is placed) with its `PortCheckCache` in `PlateLabUiState` and the shell refresh; Prepare / check Adaptive appends the `prepareAdaptiveChannels` verdict (Critical, the code `solveAdaptiveChannels` uses) and fails the report; typed port NumberFields through `withPortField` (one committed field = one undo step, max not above min refused unmarked); dormant generator lock (`generatorActive` default false, `canEditPorts`, Detach tooltip); ruling 24 early return and Orbit hint. Test 7 Uniform cases in `cryostudio::port_placement_model`, test 8 in `cryostudio::solver_thread`, tests 9 and 10 in `cryostudio::plate_panel_model` pass; negative controls fail 17 checks; native battery 255/255; wincross PASSED. GUI checks not run here. Review fixes 2026-11-24 (`09f30a6`): the Adaptive line stays neutral when the prepared input carries no channels, and a refused port value is dropped once the ports or revision change; native 255/255 and wincross PASSED on `09f30a6`. See the evidence log. |
| 2B.6 | α · Web warning, docs, manual pass | [S] | NOT STARTED | — |
| 2C.1 | β · Measurement module | [O] | MERGED (PR #87) | `plate::thin_features` passes (tests 1 and 2 in full, plus the module half of test 3 against the Uniform voxelizer's grid); `app::voxel_advisor` passes unedited on the moved `cryo::plate::floorToTwoSigFigs`; native gate 243 of 244 with only `plate::adaptive_channels` failing; wincross compile check passed. See the evidence log. |
| 2C.2 | β · Uniform integration and codes | [O] | MERGED (PR #94) | Tests 3 (`plate::thin_features` via `simprep::preparePlate`), 6 (filter cases in `cpu::golden_support_test`; `plate::system`, `plate::tec_golden_test`, `coupled::coupled_golden`, `app::voxel_advisor` pass with no expected-file edit) and 8 (`cpu::warnings_registry_test`) pass; tie-rule test added and shown to catch an order-dependent rule; native gate 245 of 245; wincross compile check passed. Review fixes (`c2320df`): the cap clause no longer prints the saturation sentinel and the Adaptive line is an offer; native gate 245 of 245 and wincross re-run. See the evidence log. |
| 2C.3 | β · Adaptive integration | [O] | MERGED (PR #97) | 2026-11-17: tests 4 (`plate::adaptive_plate`: straddling fin one THIN_FEATURE_LOST with a Warning diagnostic at x = 2 mm, in-leaf fin refuses E16_GEOMETRY_UNRESOLVED with its prefix kept and `0.4 mm` appended, 0.25 mm one UNRESOLVED) and 5 (`plate::adaptive_rebind`: rebound publish carries LOST once; `cryostudio::solver_thread`: Prepare report Completed with a Warning LOST diagnostic, worldLocation and RefineRegion, found by code; 8 mm box none) pass; negative controls fail them; no stored native golden or fixture changed; native gate 247 of 247; wincross PASSED. See the evidence log. |
| 2C.3b | β · Adaptive two-cell rule counts cell widths along the probe ([F] ruling 21, amended) | [O] | MERGED (PR #102) | 2026-11-23 (Linux, `a03cc9c`): Adaptive unresolved when `S + \epsilon / h_{min} < 2`, `S = \sum_i \ell_i / h_i`; test 4(c) restored (one UNRESOLVED, `S = 1.6`); Uniform/Adaptive parity for 1.1-cell straddles and one- and two-cell aligned walls moved by whole leaves and off a non-zero origin; e16 pins the four pool presets silent (`S = 1.999999`, `t = 5.999997` mm) and 14900k warning once (`S = 1`); e16 output identical to the PR #102 head apart from thin warnings and time; native gate 249 of 249; wincross PASSED. Review fixes `266dd34`: the mixed-probe test again guards the second-pass LOST path (mutation-checked), the 14900k pin checks its text, aligned-wall Uniform parity at both origins; native gate 249 of 249, wincross PASSED. The 2026-11-21 leaf-count evidence is superseded. See the evidence log. |
| 2C.4 | β · Headless fixture and e2e | [O] | MERGED (PR #108) | 2026-11-24 (Linux, `c5c9d4e`): `cryostudio::plate_e2e_thin` passes (both runs exit 0; one THIN_FEATURE_LOST at Warning naming the 0.4 mm wall at (10, 13.33, 5) mm, 1 mm voxels and 0.2 mm; no other thin code; 20 x 20 x 9 grid; the two dumps byte-identical); the STL is one watertight 36-triangle shell (every directed edge paired, `V - E + F = 2`, signed volume 1248 mm³); negative controls (0.2 mm voxel, design without the saved `-z` load face) fail it; native battery 250/250; wincross PASSED. See the evidence log. |
| 2C.5 | β · Battery, timing, docs | [O] | MERGED (PR #114) | 2026-11-24 (Linux aarch64, `f8212a9`; review fixes `847ebe1`, gates re-run 255/255): native battery 255/255 with no test or expected file edited (test 6: `plate::system`, `plate::tec_golden_test`, `coupled::coupled_golden`, `app::voxel_advisor` pass); no test asserts an exact warning list the thin codes break, and without the `compareWarningSets` filter exactly four fail; `cpu-evap.stl` at 1 mm: 62 groups, 3 real features and 59 sub-0.02 mm rim slivers, and both warnings name a sliver; cost crosses spec 2C's 5 percent line in repeated preparations (11.1 to 11.2 percent of the coupled searches, 6.8 to 8.2 percent of a 1 mm solve-for, 81 to 83 percent at 3 mm; Adaptive 0.08 percent), mitigation not built, follow-up step 2C.5b ([F] ruling 28); both warnings also offer Adaptive, which refuses the mesh; driver reads warnings with `string(JSON)` (ruling 25); PLAN-v2 amendment and release note; wincross PASSED. See the evidence log. |
| 2C.6 | β · Hand-off check with 2D | [O] | IN REVIEW | 2026-11-24 (Linux, on `d967c6e`, all of 2C in the tree): the `plate-sp-waterblock` golden input, run before the golden existed, gives `ok=1`, a 60 x 60 x 8 grid and no warning at all, so no `THIN_FEATURE_*` entry belongs in the first golden (`"warnings":[]`). Why: the thinnest feature is a 2 mm wall (floor, cover, end walls; probe `t = 2.00000009` mm, `\epsilon = 2.86 \times 10^{-8}` m), and at `h = 1` mm the rule `t + \epsilon < 2h` keeps no probe (0 groups); controls at 1.5 and 2.1 mm voxels raise `THIN_FEATURE_UNRESOLVED` on that wall, so the check runs on this path. See the evidence log. |
| 2D.1 | γ · Duct module | [O] | MERGED (PR #112) | 2026-11-24 (Linux, `ad16eb4`): `singlePhase/duct.{hpp,cpp}` with no caller; every spec 2D check value recomputed by hand and reproduced; `plate::duct` passes tests 1 and 2 (Shah-London table within 0.5 %, circle apparent friction within 3 % of Shah 1978, Leveque 1.302 and 1.490, rectangular thermal entry within 10 % of an independent H1 Graetz solve, transition continuous and nondecreasing, circle, square and parallel-plate limits, straight fixture `\alpha = 0.8`, serpentine and branched shapes); 9 mutations each fail it; native battery 256/256 with no golden or pin touched; wincross PASSED. `singlePhaseDuctNu` takes `Dh` as well (spec deviation). Review fixes `9eab9ee` (2026-11-24): `+\infty` at `x_b \leq 0` on every Re branch, ASCII tooltip minus, true fixed-`x^*` transition dip recorded for [F] (ruling 9); native 256/256 and wincross PASSED on `9eab9ee`. See the evidence log. |
| 2D.2 | γ · Momentum rewrite | [O] | IN REVIEW | 2026-11-24 (Linux, `a4ce1ab`): the single-phase march charges apparent friction from the duct shape, plenum port losses (`K_{in} = 0.5`, `K_{out} = 1.0` at `G_c = \dot{m}/A_c`) and mid-flux acceleration, with `dpFriction`, `dpPorts`, `dpAccel` and a trailing `const DuctShape* duct` (null is `ductShapeFromBins(bins, 0)`, which both orchestrators use until 2D.4); a hand-computed march and the test 3 identities pass in `plate::singlephase_unit` (7 mutations each fail it); native battery 253/256, the 3 failures exactly the single-phase pins 2D.5 and 2D.6 re-record (ruling 26: `plate::singlephase_golden_test` dP 29.1 to 62.6 Pa, `cryostudio::solver_thread` totalDP 29.11 to 62.57 Pa, the curve suction -58351.5 to -69428.3 Pa); wincross PASSED. See the evidence log. |
| 2D.3 | γ · h field and transition | [O] | IN REVIEW | 2026-11-24 (Linux, `13c3d9d`): `liquidH` calls `singlePhaseDuctNu` over each bin's edges `[j\,\Delta s, (j+1)\,\Delta s]`, and `SinglePhaseFieldPack` gains a trailing `const DuctShape* duct` (null is `ductShapeFromBins(bins, 0)`, as in the march); a hand-computed h profile (Re 1000, 3000, 6000), the fully developed limit, entrance decay, continuity at 2300 and 4000 and bin-count cases pass in `plate::singlephase_unit` (6 mutations each fail it); native battery 249/256, the 7 failures all native single-phase numbers moved by h (ruling 26): the 3 of 2D.2 (now also Tmax, Rjc and hMean), `cryostudio::plate_e2e_coolant_ceiling`, and 3 outside the spec's re-pin rows, for [F]: `plate::source_body`, `props::custom_table` and `cryostudio::plate_e2e_loop_secondary_setpoint`; the curve test's clamp arm now leads with the floor-boundary `PUMP_CURVE_NO_INTERSECTION`; wincross PASSED. See the evidence log. |
| 2D.4 | γ · Result plumbing | [O] | IN REVIEW | 2026-11-24 (Linux, `256897b`): Uniform passes `ductShapeFromBins(bins, dx)` and Adaptive `ductShapeFromBins(bins, 0)` to the march and the h field; `ChannelResult::dPParts` present only on an unfloored single-phase channel (ruling 30(c)), parts summing to dP; `ResultProvenance::channelsEngineVersion` on Adaptive single-phase results; `E7_SP_ENGINE_VERSION` = `e7-sp-native-1.0.0` (native only); `engineStamp` writes `;channels=` after `;coupled=` and before `;adaptive=`, member-count pin 8 to 9. `cryostudio::export_stamp` (spec test 5) and `cryostudio::plate_cli_json` (presence rules, real solves) pass, and each of 10 mutations fails one or both. Non-single-phase results byte-identical: 868 audited non-single-phase solves across the battery hash-identical before and after, 8 CLI dumps and 12 export files identical. Native battery 249/256, the 7 failures the same tests as 2D.3 (ruling 26, 30(d)), each with its pinned, 2D.3 and current value in the log; on the waterblock the port loss rose 3.74 %, `Nu_{H1}` fell 2.11 % and the Lévêque coefficient 0.48 %, as predicted; wincross PASSED. See the evidence log. |
| 2D.5 | γ · Self-golden | [O] | IN REVIEW | 2026-11-24 (Linux aarch64, `4565656`): `plate::singlephase_golden_test` byte-gates `validation/golden/expected/native-sp/plate-sp-waterblock.json` (whole canonical result, 698991 bytes, `e7-sp-native-1.0.0` in its provenance; missing file fails, `--gen` writes missing only and refuses to overwrite) and keeps the web tie-back on mixed exit T (`1.7 \times 10^{-6}` K off), mdot and warning codes; generated by `--gen` in two processes, byte-identical (SHA-256 `4eb8771e…`); deleted, one-byte and refusal controls behave; `cryostudio::solver_thread` re-pinned from it (dP 29.12 to 63.46 Pa, hMean 628.5 to 2277.6, Tmax 367.20 to 325.16 K, Rjc 0.324 to 0.110 K/W); native battery 252/257, the 5 failures exactly the 2D.6 pins (ruling 26, 30(d)); wincross PASSED. Review fix-up `b475184` (uncovered-member guard now covers `solveForFloodedChf`; CoolProp named in the per-environment note): golden bytes unchanged, native battery again 252/257 with the same 5 step-6 pins, wincross PASSED. Per-environment pin until the Windows build reproduces it ([F] rulings 8, 30; a Windows mismatch is an owner decision). See the evidence log. |
| 2D.6 | γ · Re-pins and qualification | [O] | IN REVIEW | 2026-11-24 (Linux, `b9e99bc` and `db0054b`): curve suction re-pinned -58351.5 to -69907.4 Pa; both EXPECT_ITER pins hold (3, 6) with reasons; ceiling twin 1200 W at 0.04 kg/s (wall 426.39 K, ceiling fires; power alone hits the 10 K table span); IPA arm 2 x 300 W (wall 340.81 K); `plate::source_body` `5 \times 10^{-7}` to `3 \times 10^{-6}` and `props::custom_table` `10^{-7}` to `10^{-5}` K, each far inside the solver's own limit; flow split converged everywhere; six loop fixtures re-dumped, 1 = 4 threads, SHAs and walkthrough values in the E15 status; E16 Waterblock 5 fresh processes 27.98 to 29.84 s, 204 MiB, converged (test 10 passes here). Clamp arm to [F] ruling 34: its first code is the side of the floor boundary the 40th probe lands on (30000 Pa curve row, 30001 Pa floor row), so it accepts the refusal class, as unit (iv'') does (`ok=0`, 40 probes, no runout; march-floor `LOOP_PRESSURE_BELOW_FLOOR` with no residual, or `PUMP_CURVE_NO_INTERSECTION` naming the pressure floor; any other code fails, shown); no engine change; test 8 passes under the ruling's reading; native battery 257/257 on `db0054b`, wincross PASSED. See the evidence log. |
| 2C.5b | β · Thin-measurement cache and carried engine notes ([F] ruling 28) | [O] | MERGED (PR #115) | 2026-11-24 (Linux aarch64, `2bb506f`): `ThinFeatureMeasurementCache` through a trailing `preparePlate` parameter; a 19-probe solve-for and a cycle-coupled search each measure once; warnings byte-identical with and without the cache; check share of the coupled searches on `cpu-evap.stl` 11.4 % to 3.2 %; four of ruling 18's engine items fixed, one kept with its reason. Native 256 of 256 and wincross on the step branch. |
| 2D.7 | γ · UI, release notes, docs, review | [O] | NOT STARTED | — |
| 2A.1 | δ · Generator core | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2A.2 | δ · File block and lowering | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2A.3 | δ · Create, apply and carry | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
| 2A.4 | δ · Native UI | [O] | NOT STARTED | — |
| 2A.5 | δ · Web preservation | [O] | ON HOLD (E17 [F] ruling 31) | — |
| 2A.6 | δ · End-to-end gate and docs | [O] | NOT STARTED | — |
| 2E.1 | ε · RunRecord module | [O] | MERGED (PR #116) | 2026-11-24 (Linux, `740249f`, review round 1 fixes `da496b9`): `run_record.{hpp,cpp}` in libs/app, clock-free: extractors, same-kind deltas, status, `run_records` CSV through `csv_format` with per-row stamp lines in screen and SI units, `.cryoruns` sidecar with merge by id, 500-record cap that keeps the baseline, 64 MiB read cap, read-only newer and unreadable files never overwritten. Tests 1 and 2 pass in `app::run_record` (caps at, one under and one over); eight negative controls fail it, three more after review round 1 (cycle warnings no longer doubled, unique `Tj:` keys, newer files read record by record); native battery 256/256 on `da496b9`; wincross PASSED. See the evidence log. |
| 2E.2 | ε · Fingerprints | [O] | NOT STARTED | — |
| 2E.3 | ε · Recording and persistence (2E-a) | [O] | NOT STARTED | — |
| 2E.4 | ε · History UI (2E-a) | [O] | NOT STARTED | — |
| 2E.5 | ε · SweepRunner (2E-b) | [O] | IN PROGRESS (Linux session, claimed 2026-11-24) | — |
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

### 2B.5 — 2026-11-24

Branch `agent/e18/2b.5-checks-channels-card`, from `agent/e17-e18-integration` at `c2ed9e0` (2B.1 to
2B.4 and 1B.1 merged). Code commit `782298e`; this entry is the docs-only commit after it, and the
last commit on the branch. No pull request: the orchestrator opens it after review. Linux session,
aarch64, GCC 13.3, `dev-linux-gcc`.

Change-table rows this step takes, written down before any edit:

- `port_placement_model.hpp` and `.cpp`: the PortCheck cache, `checkPorts` and the status text, in
  the section 2B.4 left marked at the end of the header; and, from [F] ruling 24, the early return
  in `applyPortPlacement`.
- `tests/port_placement_model_test.cpp`: the Uniform check cases of acceptance test 7.
- `plate_lab_view_model.hpp`: `PlateLabUiState` holds the PortCheck cache.
- `solver_thread.cpp` and `tests/solver_thread_test.cpp`: the Adaptive verdict, acceptance test 8.
- `plate_panel_model.hpp` and `.cpp`, `controls_panel.cpp`, `tests/plate_panel_model_test.cpp`:
  `withPortField`, the typed NumberFields and status line (test 9); the generator lock in
  `channelsCardPresentation` (test 10).
- `window_app.cpp`: the port-check refresh only.
- `region_editor_model.cpp` and the Orbit hint's pinned copy in `tests/region_editor_model_test.cpp`
  ([F] ruling 24); nothing else in that test changed.

Not taken: release notes, PLAN-v2, `CLAUDE.md`, `AGENTS.md` and `src/` (2B.6; web half on hold under
E17 ruling 31); the shell's edit transaction and Edit menu in `window_app.cpp` (1B.5);
`apps/cryostudio/CMakeLists.txt` needed no change (both test targets already link what they use).

What was built.

- `checkPorts(preview, plateMesh, inlet, outlet)` runs `cryo::plate::resolveChannelPorts` on the
  placement preview grid with `meshMin = meshBounds(plateMesh).min`, the couples' frame. As
  `simulate.cpp` does under `prep.bodiesActive`, it passes `addedLayers` and `plateTopLayer` only
  when a body is Placed in the preview; `plateTopLayer` is `addedLayers` plus the plate-only grid's
  `nz`, taken from `voxelGridEstimate` because the preview keeps only the augmented grid. An IHS
  preview runs at zero layers with no top bound, as the solve does.
- Status text (`portCheckStatus`): the Critical warnings' engine text, byte for byte, joined by a
  space; otherwise "1 channel fed" / "N channels fed" (or "No channel is fed by both port
  regions."), followed by the other warnings' text. `placementPreviewNote` rides with it when the
  preview was coarsened.
- `PortCheckCache` (in `PlateLabUiState::portCheck`) is keyed on the preview grid (owner and
  address), inlet, outlet, wetted mode, channels enabled and method, never on `plateInputRevision`.
  `refreshPortCheck` re-runs only on a key change; `uniformPortCheckWanted` limits it to Uniform,
  channels on, InternalChannels, both ports set. The shell calls it next to the region-cell refresh,
  building the preview through the viewport's own `PlacementPreviewCache` (same inputs, so no second
  voxelization). It writes no `AppState`, marks nothing and never claims the Engine Coordinator.
  The card shows the cached verdict only when `currentPortCheck` says it describes the ports shown.
- Adaptive: `preparePlateReport` runs `prepareAdaptiveChannels(prepared, cancelled)` after a
  successful `prepareAdaptivePlate` when `input.channels` is set (the solve's own condition). A
  refusal appends one Critical `PlatePreparationDiagnostic` with the engine's text and the code
  `solveAdaptiveChannels` gives that status (`E16_ADAPTIVE_UNAVAILABLE`, `E16_PREPARATION_INVALID`,
  `E16_RESOURCE_LIMIT`), and the report is Failed. A cancel gives Cancelled. The mesh statistics and
  the geometry preview stay in the failed report. `adaptivePortStatus` gives the card's Adaptive
  line from the current report.
- `withPortField(st, intent, end, field, valueMm)`: writes `valueMm / 1000.0` into a copy of the
  port (from `intent.ports` when an earlier field set it this frame), refuses max not above min, a
  radius not above zero, a non-finite value or a field of the other shape (rejected, nothing written,
  nothing marked), and otherwise marks `"Edit inlet port"` / `"Edit outlet port"` and sets
  `intent.ports`, which the panel's existing epilogue publishes in the frame's transaction.
- Channels card: each readout becomes NumberFields (box min and max x, y, z; an old file's sphere
  centre x, y, z and radius, in mm); a refused value shows its reason under the fields; the status
  line under the buttons. `channelsCardPresentation(..., generatorActive = false)` echoes the flag
  and sets `canEditPorts`; when true, Auto-propose, Clear and every typed field are disabled and show
  `kPortGeneratorLockTooltip`. The call in `drawChannelsCard` keeps the default, and
  `makePlateViewportGeometry` keeps 2B.4's `generatorActive = false`, so the lock is dormant.
- Ruling 24: `applyPortPlacement` returns before marking when the picked box equals the stored
  PortBox; the Orbit hint now reads "Drag to rotate. Choose Place region, Place load, Place inlet or
  Place outlet to author on a face."

Commands and the lines relied on.

- `ninja -C native/build/dev-linux-gcc -j 8`: no warnings under `-Wall -Wextra -Werror` (no new
  source or test file, so CMake did not re-run).
- `ctest --test-dir native/build/dev-linux-gcc -R 'port_placement_model|region_editor_model|plate_panel_model|plate_lab_view_model|solver_thread$|determinism_guard|plate_viewport_model|results_panel_model' --output-on-failure`
  → `100% tests passed, 0 tests failed out of 10`.
- Acceptance test 7, Uniform cases (`cryostudio::port_placement_model`), on the Waterblock preset at
  its 1 mm voxel: preset ports → `fedChannels == 1`, no warning, status `"1 channel fed"`; inlet
  moved to y 0-2 mm → status byte-equal to `"The inlet port region matched no channel cell (and could
  not be snapped to one)."` (the label.cpp CHANNEL_PORT_UNMATCHED text) and the warnings equal
  `resolveChannelPorts`' own; an IHS slab preview (20 × 10 mm, 2 mm) → fed count, warnings and status
  equal `resolveChannelPorts(..., 0, nullopt)`. Also: a die hung under the plate → equals the call
  with `addedLayers` and `addedLayers + nz`, still "1 channel fed" (zero layers there reads LEAK on
  both flush-bottom ports); a coarsened preview carries its note; the cache re-runs only on a port,
  grid or applicability change (a watts edit does not), and runs nothing for Adaptive, channels off,
  a bath, a missing port or no preview; the Adaptive status lines; re-picking the stored box marks
  nothing, keeps `plateInputRevision` and pushes no step.
- Acceptance test 8 (`cryostudio::solver_thread`), CoolProp-free: the Waterblock preset under
  `PlateCreationPolicy::NativeQualifiedDefaults` (Adaptive, `minCellSize` 0.5 mm) → Completed, with
  the same diagnostics as the input without channels and none Critical or `E16_*`; inlet moved to
  y 0-2 mm → Failed, exactly one Critical diagnostic, last, message `"An internal cavity is not fed by
  both physical ports; no uniform-h substitution is permitted."` (adaptive_channels.cpp, now line
  313; the spec's :275 is the same text before the file moved), code and text equal to
  `solveAdaptiveChannels`' refusal on the same preparation (`E16_ADAPTIVE_UNAVAILABLE`); mesh and
  geometry preview kept; a cancelled Prepare carries no verdict. This also settles the spec's
  not-verified point: the 0.5 mm leaves put centres in the preset port boxes.
- Acceptance test 9 (`cryostudio::plate_panel_model`): inlet x max = 7 mm stores `7.0/1000.0`
  exactly in `intent.ports` and, after the panel's publish, in the store; inside one
  `beginPlateEdit` / `commitPlateEdit` it marks, pushes exactly one step labelled "Edit inlet port",
  and an idle frame adds none; x max = 2 mm on a box with x min 3 mm is rejected with "The inlet x
  max must be above its x min.", leaves `intent.ports` empty, the region, `plateInputRevision` and
  the history unchanged, and marks nothing; undo restores the port; two fields in one frame are one
  step; sphere centre and radius fields; a zero radius, a box field on a sphere, min = max and NaN are
  refused.
- Acceptance test 10 (`cryostudio::plate_panel_model`): InternalChannels, mesh, both ports, the
  default argument → the eleven existing fields equal the pre-2B.5 rules for that card and
  `canEditPorts` is true; `generatorActive = true` → `canAutoPropose`, `canClearPorts` and
  `canEditPorts` false and nothing else changes; the tooltip text is pinned.
- Negative controls (scratch copies, restored, nothing committed): with the body layers dropped, the
  early return disabled, the `markUserEdit` call removed from `withPortField`, the max-above-min check
  disabled, the lock ignored and the Adaptive verdict skipped, the three tests printed 6, 8 and 3
  failures (exit 1), among them `FAIL: the preset ports still feed the channel with a die hung below:
  The inlet port region touches a void that stays connected to the exterior ...`, `FAIL: re-picking
  the stored box marks nothing`, `FAIL: 2B.5: one committed typed field is exactly one undo step,
  "Edit inlet port"`, `FAIL: 2B.5 test 10: an active generator disables Auto-propose, Clear and the
  typed fields` and `FAIL: 2B.5: the moved inlet fails the Prepare report`. Restored: the three pass.
- Cost of the Uniform check (a scratch harness, not committed; `resolveChannelPorts` on the
  Waterblock voxelized finer): 0.10 ms at 9,600 cells, 0.77 ms at 76,800, 2.29 ms at 229,448 and
  12.70 ms at 614,400 cells (542,720 solid, near the 600,000 solid cap). It runs only when the key
  changes, never per frame. A grid at the 2.5 M total-cell cap was not measured; by the linear trend
  it would be near the spec's 50 ms mark, which is when the spec moves it to a preparation mailbox.

**Gates of record** (on the committed code, `782298e`):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 255`, `Total Test time (real) =
  59.79 sec`, `native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-021454.log)`. The log
  shows `cryostudio::port_placement_model`, `region_editor_model`, `plate_panel_model`,
  `plate_lab_view_model`, `determinism_guard`, `solver_thread` and the `window_*` tests Passed.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` →
  `wincross compile check PASSED` (log `wincross-20261124-021608.log`).

Not run: `npm run gates:web` (no change under `src/`, `validation/`, `scripts/` or the package
files); GPU gates (no shader or `libs/conduction/src/vk` change); `release.ps1`, `run-gpu-gates.ps1`
and the `native-msvc` check (owner's Windows machine). No [F]-owned contract header changed, so no
E18-F1 row: `port_placement_model.hpp`, `plate_panel_model.hpp` and `plate_lab_view_model.hpp` carry
no [F] banner, and `app_state.hpp`, `types.hpp` and `plate_panels.hpp` are unchanged.

Not verified here (GUI, for the Windows session). In `cryostudio`, Plate Lab:

1. Load the Waterblock design preset (Uniform/manual via the legacy preset path, or select
   Uniform/manual). The Channels card shows, under "Port regions", "inlet" and "outlet" each with a
   "min x y z mm" and a "max x y z mm" row of three fields (inlet 1.5 0 0 / 4 20 8), and under the buttons the green line "1 channel fed".
2. Type 1 in the inlet "max x" field (x min is 1.5; 1.5 itself, equal to min, is refused too) and
   press Enter: the field returns to 4, "The inlet x max must be above its x min." shows in amber,
   and Edit > Undo has nothing new. (Corrected in the round-2 fixes: this step first said 2, which
   is above 1.5 and is accepted.)
3. Type 7 in the inlet "max x" field and press Enter: the field keeps 7, the wireframe grows,
   the amber line goes, and the status re-checks ("1 channel fed"). Ctrl+Z once: back to 4;
   Ctrl+Y: 7 again.
4. Set the inlet "max y" to 2 (min y is already 0) and press Enter: the status turns amber and reads "The
   inlet port region matched no channel cell (and could not be snapped to one)." Run is still
   enabled; a run falls back with CHANNEL_PORT_UNMATCHED.
5. Select Adaptive and press Prepare / check Adaptive: the report is refused with
   `E16_ADAPTIVE_UNAVAILABLE: An internal cavity is not fed by both physical ports; no uniform-h
   substitution is permitted.` and the Channels status line shows the same text. Auto-propose, then
   Prepare / check Adaptive again: "Prepare / check Adaptive: both ports feed the channels."
6. Load a design with sphere ports (an old file): the card shows "centre x y z mm" and "radius"
   fields; a radius of 0 is refused with "The inlet radius must be above zero."
7. With no tool armed, the 3-D view's hint reads "Drag to rotate. Choose Place region, Place load,
   Place inlet or Place outlet to author on a face."
8. Not reachable until 2A passes `generatorActive`: Auto-propose, Clear and every port field
   disabled with the tooltip "Detach the generator to edit ports".

Decisions within the spec, recorded.

- The Adaptive verdict keeps the prepared mesh statistics and geometry preview in the failed report,
  because the geometry did prepare; `adaptivePortStatus` uses that to tell a port refusal (mesh
  present, verdict last) from a refusal before the port check. No `entityId` was added to the
  diagnostic.
- The code is mapped from `AdaptiveChannelStatus` in `solver_thread.cpp` by the same table
  `solveAdaptiveChannels` uses (adaptive_channels.cpp is not in this step's files); the test pins the
  two equal on the moved inlet.
- The card shows the cached Uniform verdict only when it describes the ports shown
  (`currentPortCheck`); on the frame a field commits, the line is absent until the shell's refresh
  the same frame, so the card never shows a stale verdict for new ports.
- Typed fields round to three decimals of a millimetre (shortest spelling, as every NumberField); `withPortField` adds a sphere-shape guard and a
  non-finite guard beside the spec's max-above-min rule.
- `PlateLabUiState::portFieldRejection` (beside the cache) holds the refused field's reason with
  the plate revision and ports it was refused against, and the card drops it once either changes
  (amended by the review fixes below; first written as "until the next accepted port edit,
  Auto-propose or Clear").

#### 2B.5 review fixes — 2026-11-24

The review of `782298e` asked for changes (one blocking, one should-fix, four notes). Code commit
`09f30a6`; this addendum is the docs-only commit after it, and the last commit on the branch. Same
change-table rows as above; no new file.

- Blocking, fixed. `preparePlateReport` checks the ports only when `input.channels` is set, and
  `AppState::effectiveChannelSpec()` leaves it unset with channels on and both ports placed in common
  states (two-phase from a cycle not yet solved, a manual flow or pressure of zero), so a Completed
  report there carried no port verdict while the card read "both ports feed the channels."
  `adaptivePortStatus(report, current, portsChecked)` now takes whether the prepared input carried
  channels and, when it did not, returns "Prepare / check Adaptive checks the ports once the channel
  flow is set." whatever the report says. `drawPortCheckStatus` passes
  `st.effectiveChannelSpec().has_value()`: `plateInput()` sets `channels` from exactly that, and every
  input it reads advances `plateInputRevision` (`finishRunCycle` and `failRunCycle` included), so at
  the revision `current` requires it is what the report was prepared with. `PlatePreparationReport`
  lives in `plate_backend_contract.hpp`, not this step's file, so the flag is derived rather than
  recorded on the report. New case `testAdaptiveStatusWithoutChannelFlow` in
  `cryostudio::port_placement_model`: Completed, Failed, no report and an earlier report with
  `portsChecked` false all read the neutral line; and the reviewer's state (Waterblock preset,
  TwoPhase, FromCycle, no cycle) has channels on with both ports, `plateInput()->channels` absent, and
  a Completed report reads no pass. Negative control (scratch edit, restored): with the neutral return
  disabled the test prints 5 failures, among them `FAIL: a completed report without a channel flow is
  not a pass` and `FAIL: the card's status for that state is not the pass text`.
- Should-fix, fixed. The refused-value message outlived Ctrl+Z, a viewport pick and a design or
  preset load. It is now a `PortFieldRejection` (message, `plateInputRevision`, inlet, outlet) built by
  `portFieldRejection(st, edit)`, and `dropStalePortFieldRejection(rejection, st)` clears it in
  `drawChannelsCard` before the fields draw when the revision moved or either stored port differs. A
  refusal itself changes neither, so the message stays until something real happens. Test 9's block in
  `cryostudio::plate_panel_model` now checks the message stays while nothing changed and is dropped by
  Ctrl+Z, by a stored port changed without a revision bump, and by a revision bump alone. Negative
  control (scratch edit, restored): with the drop disabled, 3 failures, `FAIL: 2B.5: Ctrl+Z drops the
  refusal the restored port no longer matches`, `FAIL: 2B.5: a changed stored port drops the
  refusal`, `FAIL: 2B.5: a plate revision change drops the refusal`.
- Note, fixed. The IHS "(control) the IHS case is meaningful" check lost its `|| ihs.fedChannels ==
  1` clause, which always passed; it now asserts the with-layers and zero-layer verdicts differ, and
  passes (the zero-layer IHS preview reads two CHANNEL_PORT_LEAK warnings, the with-layers one none).
- Note, for the owner (no change in 2B.5). Because the check mirrors `simulate.cpp` (zero layers for
  an IHS slab), the Waterblock's flush-bottom preset ports under an IHS slab read CHANNEL_PORT_LEAK on
  both ports, and the Uniform solve falls back the same way; the card now shows it. It belongs with
  E18-FU1 (bath seal and IHS frame).
- Note, recorded. For resource refusals only the code is guaranteed equal between Prepare and the
  Adaptive run: on AllocationFailed Prepare's text is `prepareAdaptiveChannels`' "Adaptive channel
  allocation failed." while the run refuses with "Adaptive channel allocation failed; no method
  substitution." (both `E16_RESOURCE_LIMIT`). Test 8 pins code and text for the not-fed refusal only.
- Note, recorded. Cost at the cap, measured by the reviewer (`resolveChannelPorts` at -O3 on this
  machine, the Waterblock voxelized finer, caps raised): 4.5 ms at 614 k cells, 9.1 ms at 1.2 M,
  18.3 ms at 2.34 M and 17.2 ms at 2.50 M. That is well under the spec's 50 ms mark, so the check stays
  on the UI thread; the linear extrapolation above was pessimistic. The shell now builds the placement
  preview on the UI thread for any Uniform design with channels and both ports (before 2B.5 only
  authoring views with loads or component regions did), and only when the geometry key changes.

Commands. `ninja -C native/build/dev-linux-gcc -j 8` (no warnings; no new file, CMake not re-run);
`ctest ... -R 'cryostudio::(port_placement_model|solver_thread|plate_panel_model|region_editor_model|plate_lab_view_model)$'`
→ `100% tests passed, 0 tests failed out of 5`.

**Gates of record** (on the committed code, `09f30a6`):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 255`, `Total Test time (real) =
  67.39 sec`, `native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-022802.log)`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` →
  `wincross compile check PASSED` (log `wincross-20261124-022914.log`, written at 02:29:26, after
  the 02:27:59 code commit `09f30a6`, on a clean tree; it rebuilt the changed objects, among them
  `plate_panel_model.cpp.obj`, `results_panel.cpp.obj` and `window_app.cpp.obj`, and ends `[37/37]
  Linking CXX executable apps/cryostudio/cryostudio.exe`. The run reused the configured build
  directory, so the log carries no `CRYO_GIT_SHA` line; corrected in the round-2 fixes, which first
  quoted one).

Not run: `npm run gates:web` (no change under `src/`, `validation/`, `scripts/` or the package
files). No [F]-owned contract header changed.

Not verified here (GUI), added to the list above:

9. Select Adaptive, set the channels to two-phase from cycle with no cycle solved (or a manual flow
   of 0), press Prepare / check Adaptive: the Channels status line reads "Prepare / check Adaptive
   checks the ports once the channel flow is set.", never "both ports feed the channels."
10. Type 7 in the inlet "max x" field and press Enter (accepted: one undo step). Type 1 in the same
    field and press Enter: the field returns to 7 and the amber line shows. Press Ctrl+Z: the
    inlet max x goes back to 4 and the amber line goes. Again type 1 (refused, amber line), then
    pick a new inlet in the viewport, or load the Waterblock preset: the amber line goes each
    time. (Corrected in the round-2 fixes: this step first typed 2, which is accepted, and pressed
    Ctrl+Z with no earlier undo step, which changes nothing.)

#### 2B.5 round-2 review fixes — 2026-11-24

The round-2 review of `758a84d` approved the step with one should-fix and two notes, all in the
records. This addendum is a docs-only commit; no code changed since `09f30a6`.

- Should-fix, fixed. GUI checks 2 and 10 typed 2 into the inlet "max x" field, which is above the
  1.5 mm min and so accepted (`withPortField` rejects only when max is not above min). Both now type
  1. Check 10 first commits an accepted edit (max x = 7), so the Ctrl+Z after the refused 1 has an
  undo step to take back; on an empty history Ctrl+Z changes nothing and the amber line would stay.
- Note, fixed. The wincross line of the round-1 fixes quoted a `CRYO_GIT_SHA` that its log does not
  hold (CMake prints it only when it configures; that run reused the configured build directory).
  It now cites what the log shows: its time after the code commit, the rebuilt objects and the final
  link line.
- Note, recorded, no change. `portFieldRejection(st, edit)` records the stored ports and
  `plateInputRevision`, while an accepted field writes into `intent.ports` and the store takes it
  after the card returns. If one port field is accepted and another refused in the same frame, the
  refusal is recorded against the old ports, and the next frame's `dropStalePortFieldRejection`
  drops it, so the amber line shows for one frame only. ImGui commits one focused field per frame,
  so reaching this needs two fields to commit at once; the refused value still changes and marks
  nothing, only its message is lost.

**Gates of record.** The code is the same as `09f30a6` and `758a84d`. The reviewer re-ran both
gates on `758a84d`: `native build OK`, `100% tests passed, 0 tests failed out of 255`, `Total Test
time (real) = 59.33 sec`, `native ctest gate PASSED (log:
.gate-logs/native-ctest-20261124-023141.log)`; and `wincross compile check PASSED` (log
`wincross-20261124-023245.log`). Not run: `npm run gates:web` (no change under `src/`,
`validation/`, `scripts/` or the package files).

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

### Wave 7 merge on Linux aarch64 (2026-11-24)

2B.5 and 2D.1 merged into `agent/e17-e18-integration` with 1B.2 of E17. On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 256` (log `native-ctest-20261124-032526.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run: no file under `src/`, `validation/`, `scripts/` or the package files changed.

Not merged: 2D.2 and 2D.3 are approved and held on their lane ([F] ruling 26); 2A.1 goes back for the port bands of ruling 27; 2C.5 is built and waits for its review, with the cache of ruling 28 as step 2C.5b.

### 2C.5 — 2026-11-24

Branch `agent/e18/2c.5-battery-timing-docs` on this Linux aarch64 machine, based on
`agent/e17-e18-integration` at `c2ed9e0`. Code and documents commit `f8212a9`. No pull request yet:
the orchestrator opens it after review. Every timing below is from Linux aarch64 on a machine that
other lanes were building and testing on at the same time (1-minute load average 10 to 31). Each is
given as the minimum and the range of at least five runs.

**Change-table rows that belong to this step:** `docs/PLAN-v2.md` and `docs/RELEASE-NOTES.md`; the
tests that assert exact warning lists (none needed an edit, see below); and, carried by [F] rulings
18, 22 and 25, `native/tests/fixtures/README.md`, `native/apps/cryostudio/plate_e2e_thin.cmake` and
the doc comment in `native/tests/support/golden.hpp`. No engine code changed. The web app is not
changed by spec 2C, and nothing under `src/`, `validation/`, `scripts/` or the package files
changed, so the web gate was not run.

**Battery.** `ninja -C native/build/dev-linux-gcc -j 8` then
`ctest --test-dir native/build/dev-linux-gcc -j 8 --output-on-failure` on the integration tip before
any edit: `100% tests passed, 0 tests failed out of 255`. No test asserts an exact warning list that
the thin codes break. To find which tests see them, a temporary trace in `preparePlate` and
`publishAdaptivePlate` (not committed; removed with `git checkout` before the code commit) ran over
the whole battery. Uniform results carry `THIN_FEATURE_*` in `coupled_coupled_test` (LOST and
UNRESOLVED at 3 mm, the `cpu-evap.stl` rig), `coupled_golden_test`, `coupled_parallel_test` and
`plate_flooded_coolprop_test` (UNRESOLVED at 3 mm), `plate_solvefor_test`, `plate_transient_test`,
`plate_tec_golden_test`, `cryostudio_design_presets_test` and `cryostudio_solver_thread_test`
(UNRESOLVED at 2 mm, the sample plate's floor), `plate_component_body_test` and `plate_jet_seam_test`
(UNRESOLVED at 1 mm), `cryostudio` (the `cpu-evap.stl` import and the thin fin) and this spec's own
tests. Published Adaptive results carry them in `coupled_adaptive_station_test`,
`coupled_adaptive_test`, `cryostudio_e16_defaults_test`, `plate_adaptive_channels_test`,
`plate_adaptive_plate_test`, `plate_adaptive_pool_test` and `plate_adaptive_rebind_test`. All pass
unedited: they assert by code, compare a run with a rerun, or compare with web goldens through the
`compareWarningSets` filter. Negative control (temporary edit to `golden.cpp`, restored from a copy,
`git diff` empty afterwards): with the filter line disabled the battery gives
`98% tests passed, 5 tests failed out of 255`, namely `cpu::golden_support_test`,
`plate::flooded_coolprop`, `plate::tec_golden_test`, `coupled::coupled_golden` and
`plate::determinism_guard` (the last from the trace's `<chrono>` include, not the filter): the same
four filter dependants as 2C.2's control. Acceptance test 6: `plate::system`,
`plate::tec_golden_test`, `coupled::coupled_golden` and `app::voxel_advisor` pass with no expected
file edited.

**False alarms on `cpu-evap.stl`** (D-E18-4). The trace's group dump on
`cryostudio --open validation/designs/cpu-evap-import.design.json --import-stl validation/meshes/cpu-evap.stl --accept-legacy-bindings --run-plate`
(1 mm, body 0 hidden, 3,862 triangles, `\epsilon = 3.77 \times 10^{-8}` m) gives 62 groups:

| Group | Thickness | Where (solved frame) | Verdict at 1 mm | Reading |
| --- | --- | --- | --- | --- |
| 58 gaps | 0.0184 to 0.0190 mm | around the 55 mm rim, z 0 to 7 mm, 2 or 4 triangles each | LOST | sliver, artifact |
| 1 wall | 0.0136 mm | the same rim, 214 triangles | UNRESOLVED | sliver, artifact |
| 1 gap | 1.19 mm | x -0.6 to 0.6, y 18 to 27.5, z 1.4 to 2.6 mm, 152 probes | LOST | real passage, filled solid |
| 1 wall | 1.41 mm | z 0 to 1.5 mm, 31 triangles | UNRESOLVED | real floor |
| 1 wall | 1.48 mm | z 69 to 79 mm, 136 triangles | UNRESOLVED | real wall |

The two warnings the run publishes each name a sliver as the thinnest feature
(`a 0.0184 mm gap at (-0.6133, 27.48, 5.372) mm`, recommendation 0.0092 mm, and
`a 0.0136 mm wall at (-21.05, -17.66, 6) mm`, recommendation 0.0068 mm, both with the
cell-cap sentence) and count the three real features among "58 other" and "2 other". So 59 of 62
groups, and the leading feature of 2 of 2 messages, are sub-0.02 mm slivers; whether they are export
artifacts or mating faces of the assembly is for the owner to confirm against the CAD model. At 2 mm
and at 3 mm (plate-only scratch run, below) the same 59 slivers appear with 1 Unresolved 2.33 mm gap
and Unresolved walls of 3 mm (49 at 2 mm, 48 at 3 mm) and 3.73 to 3.75 mm (4), real features under
two cells at those sizes, beside the 1.41 and 1.48 mm walls. Adaptive
refuses this mesh with `E16_GEOMETRY_INVALID` ("Surface triangles intersect beyond their permitted
shared edge/vertex.") at a 0.5 to 4 mm policy, so there is no Adaptive count; the shipped presets'
Adaptive counts are 2C.3b's (pools silent, `thermetery-2hp-404a-14900k` one UNRESOLVED).

**Cost.** Instrumented build (the trace above plus a `CRYO_THIN_OFF` switch that skips the Uniform
check), A/B runs alternating on and off with the order flipped each round, 7 rounds each unless
noted (harness `abtime.py` in the session scratchpad). "Check" is the in-process time of measure,
classify and message.

| Workload | Check per run | Run with check | Run without | Check share (in-process) | A/B, minima |
| --- | --- | --- | --- | --- | --- |
| `cpu-evap.stl` 1 mm Uniform, `--plate-backend cpu`, whole process | 15.4 ms (to 28.1) | 0.311 s (to 0.445) | 0.287 s (to 0.370) | 4.54 to 8.75 % | 7.59 % |
| the same, `--plate-backend gpu` | 15.2 ms (to 15.3) | 0.375 s (to 0.446) | 0.368 s (to 0.406) | 3.43 to 4.07 % | 1.94 % |
| `cpu-evap.stl` Adaptive (refused) | 15.3 ms (to 27.9) | 0.102 s (to 0.130) | not separable | 14.96 to 21.85 % | – |
| `coupled_coupled_test` (215 preparations, 65 on `cpu-evap.stl` at 3 mm) | 0.976 s (to 0.992) | 15.27 s (to 15.69) | 14.24 s (to 14.65) | 6.32 to 6.41 % | 6.78 % |
| its 64 consecutive `cpu-evap.stl` preparations (5 runs, trace timestamps) | 0.952 s (to 0.959) | 8.49 s span (to 8.66) | – | 11.1 to 11.2 % | – |
| plate-only solve-for on the rig, 3 mm (19 solves) | 0.290 s (to 0.423) | 0.350 s (to 0.511) | 0.051 s (to 0.106) | 81.15 to 83.11 % | 85.39 % |
| the same at 1 mm | 0.308 s (to 0.518) | 4.28 s (to 6.33) | 3.97 s (to 6.85) | 6.85 to 8.18 % | 7.22 % |
| `cryostudio_e16_defaults_test` (Adaptive presets, 5 runs) | 41.5 ms (to 60.5) | 53.28 s (to 74.37) | – | 0.076 to 0.081 % | – |

The refused Adaptive run has no valid A/B because the switch did not cover the Adaptive
measurement; its in-process figure stands. The solve-for rows come from a scratch program outside the
repo (`sf_evap.cpp`: the coupled test's mesh derivation, the GPU die and two HBM sources,
`allExceptBase`, manual coolant, `solveFor` on the GPU die at 85 °C) because a design file does not
save `solveFor`. One measurement of `cpu-evap.stl` is 666,954 triangle tests and 4,802 probes. Two
items carried to this timing: `thinRefusalSuffix` costs at most 37 µs per refusal (14 refusals across
`-L 'plate|app'`, 140 probes at most), so its `O(G \cdot P \log P)` search does not matter at these
sizes; and `plate_adaptive_plate_test` takes 2.88 to 2.95 s on the clean build ([F] ruling 22 noted
about 1.3 s added by 2C.3b's preparations).

**Spec 2C's risk threshold is crossed.** The risks table says: above 5 percent of run time, pass a
cached measurement through a trailing `preparePlate` parameter, as for Adaptive. Every repeated
preparation measures the same mesh again, so the coupled searches on `cpu-evap.stl` spend 11.1 to
11.2 percent in the check and a 3 mm plate-only solve-for about 82 percent. The cache needs edits to
`preparePlate` and to its callers in the solve-for and coupled orchestrators (`simulate.cpp`,
`coupled.cpp`), which are outside 2C's change table and outside this step, whose task forbids engine
changes. It is not built; this step stopped on it and reported it to [F], and [F] ruling 28 makes
it follow-up step 2C.5b. A single 1 mm CPU run spends 4.5 to 8.8 percent on the check (A/B minima
7.6 percent; 3.4 to 4.1 percent on the GPU backend); the spec's 5 percent line concerns repeated
preparations, and a cache would not reduce a single run.

**[F] rulings carried to 2C.5.**

- Ruling 25, the driver's warning regex: fixed. `plate_e2e_thin.cmake` reads `result.warnings` with
  `string(JSON ... LENGTH/GET)` and checks code, severity and message per entry. Controls with a
  fake executable that copies a crafted dump (scratch `fake-*.sh`): a valid dump whose first warning
  is `see note [1] first` failed the old driver (`expected exactly one THIN_FEATURE_LOST, got 0`) and
  passes the new one; a dump with a bracket after the LOST entry and a critical warning after that
  passed the old driver (`-- plate_e2e_thin: PASS`) and fails the new one
  (`a critical warning would raise the red banner: FAKE_CRIT`). 2C.4's two real controls still fail
  as before: the 0.2 mm design with `expected exactly one THIN_FEATURE_LOST, got 0`, the design
  without `meshName` and `meshImport` on the location pattern.
- Ruling 25, the fixtures README: the thin-fin section now says that opening the design in the
  window and importing the STL shows "Legacy design restored. Component assignments require review
  because the original geometry was not embedded.", that nothing is pending review, and that the
  headless driver does not assert it (read from `AppState::importPlateMesh`, not run in the window).
- Ruling 22: the Adaptive Lost text naming `h_{min}`, and the pool walls at `S = 1.999999` depending
  on the tolerance term exactly as Uniform's tie at `t = 2h` does, are recorded in the PLAN-v2
  amendment; the `plate_adaptive_plate_test` time is above. The merge note is the orchestrator's;
  this entry is appended whole at the end of the file.
- Ruling 18: the `golden.hpp` comment is done (comment only; an E18-F1 row records it in case the
  banner's "[F]-AUTHORED SPEC" counts as [F]-owned). Not done, because each is engine code and this
  step changes none: the redundant saturated cap clause, the cap clause checking only the total cap,
  `mmText`'s `%g` exponent form and its Adaptive copies `thinMm` and `thinLocation`, the Adaptive
  measurement taken before the early refusals and the first cancel check (on `cpu-evap.stl` a refused
  Adaptive run spends 15 to 22 percent of its time on it), and the refusal suffix added when the
  refusal names a source body or the IHS slab. They stay open for [F].

**Documents.** `docs/PLAN-v2.md`: "Amendment 2026-11-24 — E18 2C: the thin-feature warning", appended
at the end, citing D-E18-4, D-E18-2 and D-E18-10, with the codes, the rule `t + \epsilon < 2h`, the
Adaptive sum `S + \epsilon / h_{min} < 2` and Lost text, "Recorded, accepted:" for the
`compareWarningSets` filter, and the count and cost above. `docs/RELEASE-NOTES.md`: one entry at the
top of "Unreleased", newest first as the file asks. No web change.

**Gates on `f8212a9`.**

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native`: `native build OK`,
  `100% tests passed, 0 tests failed out of 255`, `Total Test time (real) =  55.92 sec`,
  `native ctest gate PASSED` (log `native-ctest-20261124-022705.log`; it shows `plate::system`,
  `coupled::coupled_golden`, `plate::tec_golden_test`, `app::voxel_advisor`,
  `cpu::golden_support_test`, `plate::thin_features`, `plate::adaptive_plate`,
  `cryostudio::plate_e2e_import` and `cryostudio::plate_e2e_thin` `Passed`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4`:
  `wincross compile check PASSED` (log `wincross-20261124-022809.log`).
- Web gate: not run (no change under `src/`, `validation/`, `scripts/` or the package files).

Not verified here: the Windows timing (the owner's machine; x87 and MinGW may differ); the
Windows battery for this head; whether the 59 slivers are export artifacts or assembly mating faces
(needs the CAD model); acceptance test 10, the GUI script, including the Legacy notice in the window.

The last commit on the branch is this docs-only evidence commit.

**Review fixes, 2026-11-24** (commit `847ebe1`, on the approved review of `0de7457`). The three
should-fix findings and four notes:

- PLAN-v2 amendment: "14.5 to 28 ms" was wrong; the per-run minima in the cost table above are
  15.2 ms (GPU), 15.3 ms (Adaptive) and 15.4 ms (CPU), so the sentence now reads 15.2 to 28 ms.
  The false-alarm paragraph adds that both `cpu-evap.stl` messages also offer Adaptive meshing at
  the recommended minimum cell size, which this mesh cannot take (re-run on this head: both
  messages end "Adaptive meshing with a minimum cell size of 0.0092 mm (0.0068 mm) refines only
  near the feature."; Adaptive refuses the mesh with `E16_GEOMETRY_INVALID`). The offer follows
  the spec's composition-only rule, so it is a false-alarm burden for the owner, not a 2C.2 defect.
  The cache sentence now names follow-up step 2C.5b ([F] ruling 28) instead of "listed for [F]".
- Release note: the repeated cost is stated on the shipped 3,862-triangle `cpu-evap.stl` and
  attributed to coarse grids (a 3 mm plate-only solve-for about 7 times slower, 0.35 s against
  0.05 s; a 1 mm one about 7 percent; coupled searches about 11 percent of their time; a single
  1 mm run 3 to 9 percent), with 2C.5b named; "where the design supports it, offers Adaptive"
  now says the offer does not check the mesh, and the `cpu-evap.stl` sentence says Adaptive
  refuses it.
- This entry's single-run sentence now gives the CPU figures (4.5 to 8.8 percent, A/B minima 7.6)
  and says the 5 percent line concerns repeated preparations; `THIN_FEATURE_*` is in a code span
  here and in the E18-F1 row.
- `plate_e2e_thin.cmake`: `if(criticalCodes)` became `if(NOT criticalCodes STREQUAL "")`. Control
  (fake executable copying the real dump plus a critical warning whose code is `NO`): the old
  driver printed `plate_e2e_thin: PASS`, the new one fails with
  `a critical warning would raise the red banner: NO`.

Gates on `847ebe1`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native`
gives `native build OK`, `100% tests passed, 0 tests failed out of 255`,
`Total Test time (real) =  57.74 sec`, `native ctest gate PASSED` (log
`native-ctest-20261124-033009.log`; `plate::system`, `plate::tec_golden_test`,
`coupled::coupled_golden`, `app::voxel_advisor` and `cryostudio::plate_e2e_thin` `Passed`).
`/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4` gives
`wincross compile check PASSED` (log `wincross-20261124-033111.log`; no compiled file changed, so
ninja had no work). Web gate not run: nothing under `src/`, `validation/`, `scripts/` or the
package files changed.

The last commit on the branch is this docs-only evidence commit.

### 2C.5b — 2026-11-24

**Summary.** 2026-11-24 (Linux aarch64, code `2bb506f`): the thin-feature measurement is cached across the repeated preparations of one solve-for and one cycle-coupled search (one measurement each, warnings byte-identical with the cache on and off on `cpu-evap.stl` and the 2C.4 thin fin), the five [F] ruling 18 items are fixed or kept with a test, the coupled `cpu-evap.stl` span falls from 11.35–11.48 to 3.23–3.27 percent check and the 3 mm solve-for from 0.352–0.377 s to 0.068–0.090 s; native battery 255/255, wincross PASSED.

Branch `agent/e18/2c.5b-thin-measurement-cache`, based on `agent/e18/2c.5-battery-timing-docs` at
`b218aa1`. Code commit `2bb506f`. No pull request: the orchestrator opens it after review. The
status row and the kickoff line for 2C.5b are on the integration branch already ([F] ruling 28), so
this entry adds neither.

**Files.** `thin_features.{hpp,cpp}`, `simulate_prep.hpp` (`preparePlate`), `simulate.{hpp,cpp}`,
`adaptive_plate.{hpp,cpp}`, `libs/coupled/src/coupled.cpp`, and the tests `thin_features_test.cpp`,
`adaptive_plate_test.cpp` and `libs/coupled/tests/coupled_test.cpp`. No [F]-owned header changed
(`types.hpp` is untouched; none of the headers above carries an [F] banner), so there is no E18-F1
row. No golden, fixture, expected file or existing assertion changed; the new checks are additions.

**Part 1, the cache.** `ThinFeatureMeasurementCache` in `thin_features.hpp` holds one measurement as
a `shared_ptr<const ThinFeatureMeasurement>`, the shape in which Adaptive already passes a measurement
to `prepareAdaptivePlate`. `preparePlate` takes it as a trailing `ThinFeatureMeasurementCache*`
(null: `measureThinFeatures` in place, the code before the cache). `simulatePlate` and
`simulateAdaptivePlate` gain the same trailing defaulted parameter. The solve-for controller in
`simulatePlate` passes one cache, the caller's or its own, to every probe, the verification replay
and the fallback forward solves; `RunCache` in `coupled.cpp` owns one and passes it to every Uniform
candidate of the run. Only the measurement is cached: classification and text run per preparation
against that preparation's grid and input.

The key. `measureThinFeatures(mesh, maxTriangleTests)` reads `mesh.positions` (the triangles, the
tolerance from the largest coordinate, and the edge adjacency welded on exact float coordinates)
and the budget, and nothing else: no other input field and no grid. `TriangleMesh` has no other
field. So the key is the exact bytes of `mesh.positions` (element count and every float's bit
pattern, compared with `memcmp` against a copy taken at the miss) plus `maxTriangleTests`. A
different mesh, a one-ulp change, `-0` against `+0`, an in-place edit of the caller's mesh after the
lookup, or another budget is a miss that measures afresh and replaces the single entry. A different
cell size is not in the key because the measurement does not read it; it reuses the measurement and
is classified against its own grid. Test-only aids in `namespace detail` (not reachable from a design
field, flag or UI, after P5's switch): `thinFeatureMeasurementCount()` and
`setThinFeatureCacheForTesting(bool)`, which makes every lookup measure and hold nothing. They sit in
the public header because `coupled_coupled_test` has no plate `src/` include path. No clock, no
`hardware_concurrency`, no `long double`; the two process-wide atomics feed no result.

**Part 2, [F] ruling 18.**

- (a) The saturated cap clause: fixed. Past `MAX_STRUCTURAL_CELLS` the sentence is now
  "That voxel size needs more grid cells than the solver supports." with no cap after it; the
  counted case keeps ", over the total cell cap of N". Text only, on no goldened or pinned path
  (the `cpu-evap.stl` dumps of `cryostudio::plate_e2e_import` are compared run against rerun);
  which warnings a design gets is unchanged. `testUniformWarningText` adds two checks.
- (b) The cap clause checks the total cap only: kept, documented on `uniformThinFeatureWarnings`.
  The total cap is decided exactly from the bounding box (`voxelGridEstimate`); the solid-cell cap,
  IHS and body augmentation would need a voxelization at the recommended size, which costs more than
  the measurement this step removes, or a volume estimate that can be wrong either way, and
  `voxelize` refuses that grid with its own message. `testCapClauseTotalOnly`: the fin at 1 mm with
  `maxSolidCells = 2000` warns LOST naming 0.2 mm with no cap clause and no Adaptive offer, and
  `voxelize` at 0.2 mm refuses with TOO_MANY_SOLID_CELLS. No warning set changes.
- (c) One formatter: `thinFeatureMmText` and `thinFeatureLocationText` exported from
  `thin_features.hpp`, used by the Uniform text and by `thinMm` and `thinLocation` in
  `adaptive_plate.cpp`. Where `%g` prints fixed notation the bytes are `%g`'s, so no existing
  message changes; where it would print an exponent the same rounded digits are written in fixed
  notation (`1.2e-06` mm becomes `0.0000012`, `1.235e+04` becomes `12350`). `testMmText`: 15 fixed
  cases and a sweep over 61 decades, both signs, 3 and 4 figures: never an exponent, byte-equal to
  `%g` in its fixed range, the same value where rewritten.
- (d) The Adaptive measurement order: fixed. `simulateAdaptivePlateImpl` no longer measures before
  the pass loop. A holder is filled at the first pass that classifies a successful preparation or
  writes a refusal suffix, and later passes reuse it; a pass whose `E16_GEOMETRY_UNRESOLVED`
  refusal will be retried finer (and so never read) builds no suffix. `thinFeatureMeasureOrder` in
  `plate::adaptive_plate`: a TEC design refused before geometry measures 0 times, an at-once cancel
  0, a completed run 1 (with its LOST), the final in-leaf refusal 1 (with its suffix), an Adaptive
  solve-for of 17 probes 1, and a caller's cache serves a second run.
- (e) The refusal suffix: fixed. It is added only when the refusal is about the plate's own
  geometry: the front diagnostic names `plate`, or names no solid while the plate is the only solid.
  A refusal naming a source body or the IHS slab, or one that cannot be attributed among several
  solids, keeps its text. Test: the in-leaf fin with an overlapping component body refuses
  `Adaptive geometry preparation refused. chip: Body AABBs have overlapping interiors; ...` with no
  "Nearest thin feature" and no measurement; test 4(b) keeps its plate suffix.

**Commands and the lines relied on** (`ninja -C native/build/dev-linux-gcc -j 8`; no new file, so
CMake was not re-run):

- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::thin_features' --output-on-failure` and the
  binary's output: `2C.5b solve-for thin fin @1 mm: solves=19 measurements default=1 cache=1 off=19 thin=1`,
  `2C.5b solve-for cpu-evap @3 mm: solves=19 measurements default=1 cache=1 off=19 thin=2`, the
  `cpu-evap.stl` messages at 1, 2 and 3 mm and the thin-fin messages at 1 and 0.3 mm (identical with
  and without the cache), `plate::thin_features: all checks passed`. Each solve-for result's
  warnings, field bits, Tmax, Rjc, solves, allowable power and achieved junction temperature are
  equal with the default, a caller's cache and the cache forced off.
- `plate_adaptive_plate_test`: `2C.5b Adaptive solve-for: solves=17 measurements=1` and the (e) message above.
- `coupled_coupled_test` (case (b2), the loop-generous rig on `cpu-evap.stl` at 3 mm):
  `coupled 2C.5b: measurements with the cache 1, without 8, solves 8`; warnings (both thin codes),
  field bits, allowable power and solves equal.
- `ctest ... -L 'plate|coupled' -j 8` before the commit: `100% tests passed, 0 tests failed out of 67`.
- Negative controls (temporary edits, restored from copies, `git status` clean afterwards): a key that
  ignores the positions fails `a different mesh measures afresh, never the stale entry` and six other
  key checks; `%g` restored fails every `2C.5b mm text` rewrite case; the old saturated sentence fails
  `saturate: no redundant cap clause`; a solve-for without its own cache fails
  `one measurement by default` for both meshes and the Adaptive solve-for (`measurements=17`); the
  suffix on every refusal fails `no plate thin-feature suffix on a body refusal`; the eager Adaptive
  measurement fails `a run refused before geometry measures nothing`; `RunCache` passing no cache
  prints `measurements with the cache 8, without 8` and fails `one search measures the plate mesh once`.

**Timings** (2C.5's method: seven rounds, the cache on and forced off alternating with the order
flipped each round, minimum to maximum; Linux aarch64 with other lanes building and testing,
1-minute load 15.7 to 26.7). A temporary build (not committed; the three files restored with
`git checkout` before the gates) added a per-`preparePlate` trace line (check time = lookup or
measurement plus classification and text, and a timestamp) and an environment switch for the
cache; harness `abcache.py`, `sf_evap.cpp` and `ad_evap.cpp` in the session scratchpad. "Before"
is the cache forced off, which measures at every preparation as the code before this step did.
`coupled_coupled_test` was timed as of 2C.5 (its file at `b218aa1`), so the workload is the one
2C.5 timed.

| Workload | Before (cache off) | After (cache on) |
| --- | --- | --- |
| `coupled::coupled`, its 64 consecutive `cpu-evap.stl` preparations (3 mm) | 64 measurements; check 0.971 to 0.976 s of an 8.50 to 8.58 s span: 11.35 to 11.48 % | 16 measurements, one per search; check 0.252 to 0.256 s of 7.76 to 7.86 s: 3.23 to 3.27 % |
| the whole `coupled_coupled_test` | 215 measurements; 15.30 to 15.38 s, check 6.46 to 6.50 % | 54 measurements; 14.55 to 14.69 s, check 1.84 to 1.86 % |
| plate-only solve-for on the rig, 3 mm (19 solves) | 0.352 to 0.377 s; check 0.298 to 0.314 s, 83.4 to 84.9 % | 0.068 to 0.090 s; check 0.018 to 0.031 s, 26.5 to 35.4 % |
| the same at 1 mm (19 solves) | 3.23 to 5.53 s; check 0.288 to 0.394 s, 7.13 to 8.92 % | 3.26 to 3.91 s; check 0.018 to 0.031 s, 0.48 to 0.82 % |

2C.5's figures for the same rows were 11.1 to 11.2 %, 6.32 to 6.41 %, 81.15 to 83.11 % and 6.85 to
8.18 %. The 1 mm wall times overlap: the saving (about 0.28 s) is inside the run-to-run noise at this
load. After the cache the 3 mm solve-for still spends 26 to 35 percent on its one measurement, which
is the floor for a run of 0.07 s; it is no longer repeated. A refused Adaptive run on `cpu-evap.stl`
(`E16_GEOMETRY_INVALID`, policy 0.5 to 4 mm) measured once before this step (15.3 to 27.9 ms, 15 to
22 percent of the run in 2C.5) and now measures 0 times (7 runs, `measurements=0`, 0.075 to 0.104 s
in process).

**Gates on `2bb506f`.**

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native`: `native build OK`,
  `100% tests passed, 0 tests failed out of 255`, `Total Test time (real) =  56.02 sec`,
  `native ctest gate PASSED` (log `native-ctest-20261124-035844.log`; it shows `plate::thin_features`,
  `plate::adaptive_plate`, `plate::adaptive_rebind`, `plate::solvefor`, `plate::system`,
  `plate::tec_golden_test`, `coupled::coupled`, `coupled::coupled_golden`, `app::voxel_advisor`,
  `cryostudio::solver_thread`, `cryostudio::e16_defaults`, `cryostudio::plate_e2e_import`,
  `cryostudio::plate_e2e_thin` and `plate::determinism_guard` `Passed`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4`:
  `wincross compile check PASSED` (log `wincross-20261124-035952.log`).
- Web gate: not run (nothing under `src/`, `validation/`, `scripts/` or the package files changed).

**Documents.** `docs/PLAN-v2.md`: a dated paragraph appended to the 2C amendment with the before and
after timings. `docs/RELEASE-NOTES.md`: one paragraph under the 2C entry (speed, and the three wording
fixes of (a), (c) and (e)).

**Not done here, and why.** The E15 station evaluators (`plate_loop.cpp`, `secondary_loop.cpp`) also
call `simulatePlate` repeatedly on one mesh; they are outside the callers this step names and can
pass a cache through the same parameter later. The cache stores a copy of the positions (36 bytes
per triangle, about 7 MB at the 200,000-triangle Adaptive budget) for the life of one solve-for or
search.

Not verified here: the Windows timing (the owner's machine; MinGW `printf` exponent digits are
parsed, not assumed, by the formatter, but it has not run there); the Windows battery for this head;
acceptance test 10 (the GUI script).

The last commit on the branch is this docs-only evidence commit.

### 2E.1 — 2026-11-24

Branch `agent/e18/2e.1-run-record` on this Linux aarch64 machine, based on
`agent/e17-e18-integration` at `364d624`. No pull request yet: the orchestrator opens it after review.

**Change-table rows that belong to this step** (written before any code was edited). Spec 2E lists
its changes by file; of its table, step 1 owns exactly these four rows:

- `native/libs/app/include/cryo/app/run_record.hpp` (add): RunRecord, RunMetric, RunHistory,
  extractors, deltas, status, `runRecordsCsv` rows for 1C's `csv_format`, JSON and file read/write.
- `native/libs/app/src/run_record.cpp` (add): the implementation, clock-free.
- `native/libs/app/tests/run_record_test.cpp` (add): acceptance tests 1 and 2 (`app::run_record`).
- `native/libs/app/CMakeLists.txt` (modify): `run_record` in the source list and the test list.

Not this step: the `app_state.hpp` accessors and `run_fingerprint` (2E.2), recording, the session
and the lifecycle hooks (2E.3), any UI (2E.4, 2E.6), the sweep (2E.5), the CLI and
`docs/export-formats.md` (2E.7 and 2E.2). No [F]-owned header changes, so no E18-F1 row.

Code commit `740249f`. The commit after it is docs-only (this entry and the ledger row). Review
round 1 fixes are code commit `da496b9`, followed by a docs-only commit; see "Review round 1" at
the end of this entry.

**What 1C provides, and how this step uses it.** Read from the 1C.1 and 1C.2 entries in
[e17-document-workflow-status.md](e17-document-workflow-status.md) and checked against the code:
`csv_format` gives `csvField`, `csvNumber` (`%.17g`, empty for a non-finite value), `csvInt`,
`csvBool`, `writeStampLines(lines, bom = true)` and `CsvStampLines` (E17 ruling 20). `export_stamp`
(`stampLines`, `engineStamp`, `knownEngineVersions`) and the per-token ledger
(`RunLedgerEntry {token, kind, fingerprint, sweep}`) are in `apps/cryostudio`, which `libs/app`
cannot include, so the module takes the stamp pairs, the fingerprint, the engine stamp and the
known-version list as arguments. Every CSV byte goes through `csv_format`; the module has no
formatter of its own.

**Names chosen** (the spec gives `RunRecord`, `RunMetric{key, value, unit}`, `RunHistory`,
`recordFromPlate`, `recordFromCycle` and `runRecordsCsv`; the rest are this step's, kept small):

- `RunKind {Plate, Cycle}`; `RunRecordMeta {id, label, createdUtc, inputFp, engineStamp, backend}`,
  what the shell supplies; `RunRecord recordFromPlate(const cryo::PlateSimResult&, const RunRecordMeta&)`
  and `RunRecord recordFromCycle(const cryo::SystemResult&, const RunRecordMeta&)`.
- `std::optional<double> runMetricDelta(record, baseline, key)`,
  `std::vector<RunMetricDelta> runRecordDeltas(record, baseline)`, `findRunRecord(history, id)`.
- `RunStatus {Current, InputsChanged, EngineUpdated}`,
  `runRecordStatus(record, currentInputFp, knownEngineVersions)`, `runStatusText(status)`.
- `RunCsvUnits {Screen, SI}`,
  `std::string runRecordsCsv(records, statuses, stampLines, units, sweepValueUnit = "")`,
  `kRunRecordsTableId` (`run_records`), `kRunRecordsPerRow` (`per-row`).
- Sidecar: `runHistorySidecarPath`, `runHistoryToJson`, `runHistoryFromJson`, `readRunHistoryFile`
  returning `RunHistoryLoad {history, state, error, writable()}` with
  `RunHistoryFileState {Missing, Ok, Newer, TooLarge, Unreadable}`, `mergeRunHistory(onDisk,
  inMemory, RunHistoryEdits {removedIds, baselineCleared})`, `capRunHistory`, and
  `writeRunHistoryFile(path, inMemory, edits)` returning `RunHistoryWrite {ok, error, merged}`.
  Constants `kRunHistoryFormat` (`cryo-runs`), `kRunHistoryVersion` (1),
  `kRunHistoryMaxRecords` (500), `kRunHistoryMaxFileBytes` (64 MiB).

**What a record holds.** Plate: `Tmax`, `TbaseAvg`, `Rjc`, `dT_coolant` (`Rjc` times `totalPower`,
as on screen), `totalPower`, `Tj:<label>` per contact source (`junctionTemp`; `Tj:source <n>`,
counting from 1, when a source has no label or repeats one; if a label already spells that
fallback, ` #2`, ` #3`, ... is appended until the key is unique, so no two sources share a key),
`dP` (`channels.totalDP`) when
channels are present, `Tout` only when `mixedExitTemperature` has a value. Cycle: `netCapacity`,
`systemCOP`, then `loop<i>_Wcomp`, `_Pe`, `_Pc`, `_Te`, `_Tc`, `_dischargeT` and `_massFlow` for
each loop in `SystemResult.loops` order from 0. Units are SI symbols (`K`, `Pa`, `W`, `K/W`,
`kg/s`, empty). A result that is not ok gives an error row with no metrics. Warning codes are kept
in order; a cycle's come from `SystemResult.warnings` only, which `buildSystemResult`
(`libs/cycle/src/report.cpp`) already fills with the system's codes followed by every loop's, so
`loops[].warnings` is not read a second time.

**Engine versions and 2D's `channelsEngineVersion`.** Spec 2E stores 1C's `engineStamp(result)` as
an opaque string, and a row reads "stale: engine updated" when any `;`-separated component of it,
with its `key=` prefix stripped, is not in `knownEngineVersions()`. That is what
`runRecordStatus` does, with the list passed in. When 2D.4 adds
`ResultProvenance::channelsEngineVersion`, `engineStamp` gains `;channels=<v>` and
`knownEngineVersions()` gains the constant, both in `export_stamp` (2D and 2E.2); this module
needs no change, and its test already covers a `channels=` component the list does not hold.
Records written before that carry no `channels=` component and stay current as long as every
component they do carry is still known; 2D's planned bump of the desktop single-phase version
(`e7-sp-native-1.0.0`) makes older single-phase rows read "stale: engine updated", as D-E18-2
intends.

**Choices where the spec is silent** (recorded for the reviewer):

- Status precedence: "stale: engine updated" wins over "stale: inputs changed", because restoring
  the inputs cannot make such a row current. An empty fingerprint on either side reads "inputs
  changed".
- Screen units follow D-E17-4 and the draft export rules by key: absolute temperatures in C,
  keys starting `dT` stay K, keys starting `dP` in kPa and other pressures in bar, `kg/s` in g/s,
  power in W; `/` in a header suffix is written `_per_` (`Rjc_K_per_W`, as 1C writes
  `h_kJ_per_kg`). The CSV columns are `id, kind, label, created_utc, status, engine_version,
  input_hash, backend, ok, error, sweep_id, sweep_field, sweep_value[_<unit>]`, one column per
  metric key (the union over the records, in order of first appearance), then `warnings` (codes
  joined by `;`). `runRecordsCsv` writes `table: run_records`, `per-row` for `engine_version`,
  `input_hash` and `inputs_current`, and `mesh: unavailable` over whatever the caller's stamp
  pairs hold. The sweep value's unit is a parameter, because a record stores the swept field's
  name but not its unit and the field names belong to 2E.5.
- An unreadable sidecar (not `cryo-runs`, no valid version, malformed or truncated, a duplicate id,
  an unknown kind, a directory or an I/O error) gives an empty history and a status-line error, and
  a write over it is refused with the file left byte for byte. Overwriting would destroy a history
  that may be recoverable by hand; the in-memory history is kept for the session. A record that
  fails to parse fails the whole file for the same reason: skipping it would drop it on the next
  write.
- A newer version is read-only and read record by record: each record that parses as version 1
  is shown, the others are skipped, and a baseline whose record is skipped is dropped. Skipping is
  safe there because the file is never written. A file over 64 MiB is not read at all. Neither is
  ever written.
- When a write is refused (Newer, TooLarge, Unreadable), `RunHistoryWrite.merged` is the
  in-memory history unchanged and `ok` is false. The refusal lasts as long as the file is there, so
  the rows recorded in that session are lost at exit unless the user moves or deletes the file.
  Carried to 2E.3 and 2E.4: the status line for Unreadable and TooLarge must tell the user to move
  or delete the `.cryoruns` file to resume saving history.
- Unknown keys: the reader ignores unknown keys, as the spec says, but a merge rewrites on-disk
  records through `RunRecord`, so an unknown key inside a version-1 record is not preserved on the
  next write. Nothing writes such keys today; a later additive key in a record therefore needs a
  version bump (which makes older builds treat the file as read-only) rather than riding in
  version 1.
- Merge: a write keeps every on-disk record unless the in-memory history deleted it since adoption
  (`RunHistoryEdits::removedIds`), and an in-memory record replaces the on-disk one with its id.
  Without the edit list a merge would bring back a deleted record or an unpinned baseline. The
  baseline is the in-memory one, else the file's unless `baselineCleared`; a baseline that names no
  record is dropped. The merged records are ordered by `createdUtc` (stable), so the bytes depend
  only on the records.
- The cap evicts by `createdUtc`, then position, and never the baseline. Sweep points count against
  the 500 records: spec 2E's design text caps records with no exception. D-E18-10 leaves "should
  sweep points count" open for the owner, so this is provisional and changes only
  `capRunHistory`. Under E18 [F] ruling 9 the provisional ruling is [F]'s to record in the rulings
  list of `docs/PLAN-E18-kickoff.md`; this step does not edit that file (the reviewer carried it to
  the orchestrator for merge).
- Canonical JSON: `nlohmann::json` (sorted keys), two-space indent, an LF at the end, an absent
  optional is an absent key, non-finite numbers spelled `"NaN"`, `"Infinity"`, `"-Infinity"`, and
  invalid UTF-8 replaced rather than thrown on (as `submissionFingerprint` does).

**Commands and output relied on.**

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`,
  `ninja -C native/build/dev-linux-gcc -j 8` (no warning or error), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'app::run_record' --output-on-failure`:
  `1/1 Test #154: app::run_record ... Passed`, `100% tests passed, 0 tests failed out of 1`.
- Test 1 in `run_record_test.cpp`: no-channels has no `dP` or `Tout`, two-phase has `dP` and no
  `Tout`, single-phase has both; `\Delta T_{max}` equals `B.T_{max} - A.T_{max}` bit for bit;
  plate against cycle gives no delta, also when a cycle record carries a key named `Tmax`; a NaN
  `Rjc` gives an empty cell; the file starts with the BOM and the stamp lines with
  `table: run_records`, `per-row` three times and `mesh: unavailable`; GUI headers `Tmax_C`,
  `dP_kPa`, `loop0_Pe_bar`, `loop0_massFlow_g_per_s`, `dT_coolant_K`; headless headers `Tmax_K`,
  `dP_Pa`, `loop0_Pe_Pa` with `%.17g` values.
- Test 2: 501 records with baseline = record 1 and NaN, `+\infty`, `-\infty` and `-0` metrics
  write and read back as 500 records with record 1 present and record 2 evicted; every finite
  value bit for bit, the non-finite ones in the same class; the same records written twice give
  the same bytes; the cap at 499, 500 and 501 records; an extra unknown on-disk record survives
  the merge; a version-2 file is read-only and its bytes are unchanged after a write attempt; a
  truncated file gives an empty history and an error and is not overwritten; the read cap at
  `64 \cdot 2^{20} - 1`, `64 \cdot 2^{20}` and `64 \cdot 2^{20} + 1` bytes (valid JSON padded
  with trailing spaces): the first two read, the third is read-only, not loaded, and unchanged
  after a write attempt.
- Negative controls, each a scratch edit of `run_record.cpp` rebuilt and run, then restored (`cmp`
  equal to the committed file): the cap may evict the baseline (5 FAILs, "record 1 (the baseline)
  is present"); the merge drops on-disk records (6, "the extra on-disk record survives the
  merge"); writes ignore the file state (6, "version 2 bytes unchanged after a write attempt");
  NaN written as a number (15); the stamp's per-row values not written (91); deltas ignore the
  kind (2, "same key, other kind: no delta"); metric cells through `std::to_string` instead of
  `csvNumber` (10); inputs-changed checked before engine-updated (1).
- Clock-free: `grep -nE 'chrono|time\(|rand|random|system_clock|gmtime|localtime'` over
  `run_record.{hpp,cpp}` matches only the two comments that say the module has none.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` on `740249f`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  57.61 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-033436.log`; it shows `app::run_record ... Passed 1.09 sec`). No existing
  test, golden, fixture or dump file changed; the only edit to an existing file is the two list
  entries in `libs/app/CMakeLists.txt`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` on `740249f`:
  `wincross compile check PASSED` (log `wincross-20261124-033542.log`; it compiles `run_record.cpp`
  and `run_record_test.cpp` and links `app_run_record_test.exe`). Nothing was executed on Windows.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: the test on the owner's Windows build, where paths go through
`std::u8string` as in `writeProjectFileAtomic`; the module's callers, which arrive in 2E.2 to 2E.7.

**Review round 1 (2026-11-24), code commit `da496b9`.**

- Blocking, fixed: `recordFromCycle` read `loops[].warnings` after `SystemResult.warnings`, but
  `buildSystemResult` (`libs/cycle/src/report.cpp`, "Aggregate loop warnings so a system-level
  consumer misses nothing") already copies every loop warning into the system list, so each loop
  code appeared twice in the record, the sidecar and the CSV `warnings` column. It now reads
  `SystemResult.warnings` only. The test fixture `cycleTwoLoops()` now has the real shape
  (`HIGH_DISCHARGE_TEMP` on loop 1 and aggregated into `s.warnings` after `SYS_W`), and the test
  asserts `warningCodes == {"SYS_W", "HIGH_DISCHARGE_TEMP"}` with no duplicate.
- Should-fix, fixed: the fallback key `Tj:source <n>` is checked against the keys already used,
  with ` #2`, ` #3`, ... appended until unique. New case: sources labelled `source 2`, unlabelled,
  labelled `source 2 #2`, unlabelled give `Tj:source 2`, `Tj:source 2 #2`, `Tj:source 3`,
  `Tj:source 4`, each holding its own junction temperature and each with a delta.
- Notes: newer-version files are read record by record (new case: a version-2 file whose middle
  record has kind `transient` shows the other two and drops the baseline that named it);
  `RunHistoryWrite.merged` on refusal, the Unreadable / TooLarge status-line carry-forward and the
  unknown-key behaviour are stated above and in the header; the sweep-point cap ruling is left to
  [F]; the evidence-log merge conflict with the integration branch is the orchestrator's at merge
  (rebuild from whole sections, E18 ruling 22).
- `ninja -C native/build/dev-linux-gcc -j 8`, then
  `ctest --test-dir native/build/dev-linux-gcc -R 'app::run_record' --output-on-failure`:
  `1/1 Test #154: app::run_record ... Passed`, `100% tests passed, 0 tests failed out of 1`.
- Negative controls, one scratch build of `run_record.cpp` with all three fixes reverted, run,
  then restored from a copy and rebuilt (passes again): `FAIL: fallback key collides with a label:
  disambiguated`, `FAIL: each junction temperature kept under its own key`, `FAIL: cycle warning
  codes: SystemResult.warnings once, loop codes not doubled`, `FAIL: warning codes joined by ';'
  — expected "SYS_W;HIGH_DISCHARGE_TEMP" got "SYS_W;HIGH_DISCHARGE_TEMP;HIGH_DISCHARGE_TEMP"`,
  `FAIL: version 2: the unparsable record is skipped, the others shown — 0`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` on `da496b9`:
  `native build OK`, `100% tests passed, 0 tests failed out of 256`,
  `Total Test time (real) =  60.19 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-034502.log`; `app::run_record ... Passed 1.00 sec`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` on `da496b9`:
  `wincross compile check PASSED` (log `wincross-20261124-034606.log`).
- Still no existing test, golden, fixture or dump changed; the round touched only
  `run_record.{hpp,cpp}`, `run_record_test.cpp` and this file.

### Wave 8 merge on Linux aarch64 (2026-11-24)

2C.5, 2C.5b and 2E.1 merged into `agent/e17-e18-integration` with 1B.3 of E17. On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 257` (log `native-ctest-20261124-060008.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run: no file under `src/`, `validation/`, `scripts/` or the package files changed.

Not merged: 2D.4 is approved and held on its lane with 2D.2 and 2D.3 ([F] ruling 26). The account's usage limit ended the wave early: 2A.1's last fix was committed and not yet reviewed, 2E.5 had not started, and 2A.2 and 2A.3 wait for 2A.1. They continue in the next wave.

### 2C.6 — 2026-11-24

Branch `agent/e18/2d.5-self-golden` on this Linux aarch64 machine (spec 2C step 6 is run on 2D's
lane, just before 2D.5 first commits its golden). The tree is the merge `d967c6e`, which holds all
of spec 2C: 2C.1 to 2C.5 and 2C.5b ([F] rulings 28 and 33). No pull request: the orchestrator
opens it with 2D.5 after review. This step changes no file of its own; its evidence is this entry
and its status row, committed with 2D.5's evidence.

**The run, before the golden existed.** The golden's input is `plate-sp-waterblock` (sample plate,
1 mm Uniform voxels, Water at 0.02 kg/s, 200 W). It was run twice before
`validation/golden/expected/native-sp/plate-sp-waterblock.json` existed:

- A scratch probe (session scratchpad `c6/probe.cpp`, linked against this build's libraries, never
  committed) builds the input and the liquid table exactly as `singlephase_golden_test` does and
  calls `simulatePlate`: `solve voxel 0.001 m: ok=1 grid 60x60x8, 0 warning(s)`.
- The 2D.5 test, built and run with the golden absent: its only failure is the missing file
  (`FAIL: plate-sp-waterblock — missing committed native self-golden …`), its tie-back passes, and
  it prints `0 warning(s)`.

So the run produces no `THIN_FEATURE_*` entry, and no warning at all. The first golden carries
`"warnings":[]`, and the web tie-back's `compareWarningSets` has nothing to filter (the web
expected file's `warningCodes` is `[]` too).

**Why none, from the plate and the two-cell rule.** The same probe measured the mesh
(`measureThinFeatures(generateSamplePlate())`): `skipped=0 triangles=80 tests=5370
tolerance=2.86102e-08 m probes=140 (wall 80, gap 60)`. The wall probes are 2 mm (48 probes: the
floor `z` 0 to 2 mm, the cover `z` 6 to 8 mm and the two end walls `x` 0 to 2 mm and 58 to 60 mm),
3 mm and 4 mm (the outer side walls), 7 mm (the fins between the 5 mm channels at 12 mm pitch) and
60 mm; the gap probes are 4 mm (channel height), 5 mm (channel width) and 56 mm (channel length).
The thinnest probe is a wall of `t = 2.00000009` mm (the float32 corners of the mesh put every 2 mm
wall at or just above 2 mm). Uniform flags a probe when `t + \epsilon < k\,h` with `k = 2`
(`kMinCellsAcross`) and `h = 1` mm, and `2.00000009 + 0.0000286 \geq 2`, so no probe is kept: the
margin is `2h - (t + \epsilon) = -2.87 \times 10^{-8}` m, and `classifyThinFeatures` against the
solve's 60 x 60 x 8 grid returns 0 groups. The 2 mm walls sit exactly at the two-cell tie, so the
result depends on the voxel size, not on chance: the same input at 1.5 mm and at 2.1 mm voxels
(controls) raises `THIN_FEATURE_UNRESOLVED` naming `a 2 mm wall at (1, 7.333, 3.333) mm` and
recommending 1 mm, which shows the check runs on this input path. At the golden's 1 mm the wall is
two cells across and resolved.

Not run: the web gate (no file under `src/`, `validation/` apart from the native golden of 2D.5,
`scripts/` or the package files changed). Not verified here: the same run on the Windows build;
the measurement is double arithmetic over float32 corners, so a different result there is not
expected.

### 2D.5 — 2026-11-24

Branch `agent/e18/2d.5-self-golden` on this Linux aarch64 machine, which begins with the merge
`d967c6e` of the integration branch into the 2D chain (2C.5 and 2C.5b in the tree, [F] ruling
28). No pull request: 2D.2 to 2D.6 merge together ([F] ruling 26) and the orchestrator opens it.
Code commit `4565656`; the last commit on the branch is this docs-only evidence commit.

**Change-table rows that belong to this step** (written before any edit):
`native/libs/plate/tests/singlephase_golden_test.cpp` (byte-gate the native self-golden, fail when
missing, `--gen` writes missing only; keep the web tie-back on mixed exit T, mdot and the warning
codes through the 2C-filtered `compareWarningSets`), `validation/golden/expected/native-sp/plate-sp-waterblock.json`
(add, additive) and `native/apps/cryostudio/tests/solver_thread_test.cpp` (re-pin from the new
self-golden). Not this step: the curve cmake, both EXPECT_ITER pins, the ceiling fixture,
`plate::source_body`, `props::custom_table` and `plate_e2e_loop_secondary_setpoint` (2D.6, [F]
ruling 30(d)); every UI, export and documentation row (2D.7). No source file under `native/libs`,
`native/apps` or `src/`, and no web expected file, changed. No [F]-owned header changed.

**How the golden is stored, generated and gated.** It follows the native self-golden convention of
`cryostudio::transient_golden` (`transient_cli.cpp`, `expected/native-transient/`):

- Content: the whole Uniform result as canonical JSON, one compact line plus a trailing LF
  (`nlohmann::json` default object, so keys are sorted at every depth; NaN void voxels as `null`;
  optionals present only when set). The keys are the web expected file's `result` keys exactly
  (`Rjc`, `T`, `TbaseAvg`, `Tmax`, `TmaxLocation`, `channels`, `energyBalance`, `grid`,
  `iterations`, `ok`, `provenance`, `residual`, `solid`, `totalPower`, `warnings`, `wettedArea`),
  written through the `cryo_core` adapters for warnings (message text included), channels (with
  `dPParts`) and provenance (with `engineVersion`). The serializer is test-local, because the lane
  rule keeps whole-result adapters out of `cryo_core` and a `libs/plate` test cannot link the app's
  `canonicalPlateResultJson`. The test fails if the result carries any member this form does not
  cover (Adaptive field, flooded, contact sources, bodies, placements, bath, TEC, solve-for,
  forward loop, flooded-CHF solve-for), so the byte gate cannot be blind to one. The last of these,
  `solveForFloodedChf`, was added in the review fix-up below.
- Gate: a byte compare against `validation/golden/expected/native-sp/<caseId>.json`, with no
  tolerance tier on any machine. A missing file fails and names the generate command;
  `plate_singlephase_golden_test --gen` writes a missing file only and, when the file exists, says
  it refuses to overwrite it and byte-checks it. The provenance must stamp
  `E7_SP_ENGINE_VERSION_NATIVE`, and the stamp is inside the bytes, so a version bump without
  regeneration fails too.
- Web tie-back kept (spec 2D, change table): mixed exit T within the case's `dTmaxK` (0.001 K) of
  the web oracle, per-channel mdot within `mdotRelTol` (`5 \times 10^{-4}`), the warning-code
  multiset through `compareWarningSets`, and the structural single-phase checks (ok, channel count,
  phase, `exitQuality` null, superheat 0). Dropped: Tmax, TbaseAvg, Rjc and per-channel dP against
  the web, which spec 2D moves on purpose and the self-golden now gates.
- Origin: minted on Linux aarch64 (GCC 13.3, glibc) by the test's own `--gen`. It was not edited
  by hand. `std::cbrt` and `std::pow`, which the duct correlations use, are not correctly rounded by
  every C library, and neither are the `exp`, `log` and `pow` inside CoolProp Water, which seed the
  liquid property table the test builds (the `D-E9beta-libm` precedent in `transient_cli.cpp`:
  CoolProp-seeded goldens differ by ULPs between machines). So the bytes are a per-environment pin
  until the Windows build reproduces them ([F] rulings 8 and 30), and a Windows mismatch is more
  likely than the duct correlations alone suggest. The test's header comment says the same.

**Generation in two separate processes.** From `native/build/dev-linux-gcc`:

- `CRYO_VALIDATION_DIR=/home/jiachengliu/cryo-wt/lane5/validation libs/plate/plate_singlephase_golden_test --gen`:
  `native-sp: plate-sp-waterblock: WROTE missing expected (698991 bytes) …/validation/golden/expected/native-sp/plate-sp-waterblock.json`,
  `byte-match (698991 bytes)`, exit 0.
- The same binary in a second process against a scratch copy of `validation/`
  (`CRYO_VALIDATION_DIR=<scratchpad>/gen2/validation … --gen`): `WROTE missing expected (698991 bytes)`,
  exit 0.
- `cmp` of the two files: identical; `sha256sum`: both
  `4eb8771efd969d7372f69b4867046e461afe45032acb6d268c18f269d541587a`. LF endings, no CR, trailing
  newline.

**Acceptance test 4 and its negative controls.**

- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::singlephase_golden_test' -V`:
  `native-sp: plate-sp-waterblock: byte-match (698991 bytes)`,
  `engine e7-sp-native-1.0.0, Tmax 325.16483697722964 K, … 0 warning(s)`,
  `Test #126: plate::singlephase_golden_test ...   Passed`.
- Mixed exit T: native 302.39233509649534 K, web 302.3923367900877 K, difference
  `1.69 \times 10^{-6}` K, inside 0.001 K. Per-channel mdot: largest relative difference from the
  web `2.32 \times 10^{-4}`.
- The committed file deleted and the gate run: `FAIL: plate-sp-waterblock — missing committed
  native self-golden …/native-sp/plate-sp-waterblock.json (generate it with`
  `plate_singlephase_golden_test --gen` `and commit it)`, `0% tests passed, 1 tests failed out of 1`;
  restored with `git checkout`, `100% tests passed`.
- `--gen` with the file present (scratch copy, mtime set to 2020-01-01 first): `--gen refuses to
  overwrite the existing … byte-checking it`, `byte-match`, exit 0; SHA-256 and mtime unchanged.
- One byte changed in the scratch copy, the stamp `e7-sp-native-1.0.0` to `1.0.1`: `canonical dump
  differs from the committed native self-golden at byte 641271`, exit 1. One digit of the first `T`
  value changed: fails at byte 33, exit 1. The file deleted from the scratch copy: the missing-file
  failure, exit 1.

**Headline numbers of the golden against the values the old web-tied pins held** (the web oracle
`expected/wasm-cpu/plate-sp-waterblock.json`, engine `e7-sp-0.3.0`, which the old test and the old
`solver_thread` pins gated):

| Quantity | Old pin (web, `e7-sp-0.3.0`) | Self-golden (`e7-sp-native-1.0.0`) | Change |
| --- | --- | --- | --- |
| Per-channel dP, Pa | 29.103 to 29.119 (ch0 29.116020) | 63.447 to 63.468 (ch0 63.463736) | x 2.180 |
| friction part, Pa | not split (ruling 30: about 21.3 Pa of the old drop) | 30.461 to 30.515 (ch0 30.504627) | |
| ports part, Pa | none (no port loss in the old model) | 29.036 to 29.063 (ch0 29.040823) | |
| acceleration part, Pa | not split | 3.917 to 3.924 (ch0 3.918287) | |
| Total dP (`totalDP`), Pa | 29.110578 | 63.456878 | x 2.180 |
| Mean h (per channel `hMean`), W/m²K | 628.53 to 628.59 (mean 628.56) | 2277.38 to 2278.31 (mean 2277.87) | x 3.624 |
| Peak temperature Tmax, K | 367.200559 | 325.164837 | -42.036 K |
| Heated-base mean TbaseAvg, K | 364.803498 | 322.026562 | -42.777 K |
| Junction-to-coolant `R_{jc} = \frac{\bar{T}_{base} - T_{in}}{Q}`, K/W | 0.324017 | 0.110133 | x 0.340 (-66.0 %) |
| Mixed exit T, K | 302.392337 | 302.392335 | `-1.7 \times 10^{-6}` K |

In every channel the three parts sum to dP within `1.4 \times 10^{-10}` Pa. The CG solve took 53
iterations (web 170) and the outer CHT loop 4 (web 2), both converged; energy balance relative
error `8.54 \times 10^{-7}`. These agree with the 2D.4 entry's "now" values for
`plate::singlephase_golden_test` and `cryostudio::solver_thread` to every printed digit: nothing in
the engine moved between 2D.4 and this step (2C.5 and 2C.5b change no result byte, ruling 33).

**`cryostudio::solver_thread` re-pin.** The "sp golden pin" block (spec :419-437, now
`solver_thread_test.cpp` :495-560) takes its literals from the golden: Tmax 325.16483697722964,
TbaseAvg 322.02656150720105, Rjc 0.11013280753600525, mixed exit T 302.39233509649534, totalDP
63.45687802216643, per-channel dP 63.463736448204145, 63.45164469850715, 63.44737693094066,
63.453893945523305, 63.467735007579904, and hMean 2277.558000694113, 2278.1109922225914,
2278.306268166935, 2278.0087187699446, 2277.377191506226. The tolerances (0.001 K, `5 \times
10^{-4}` relative) and the per-channel mdot pin (0.004 kg/s, which still holds) are unchanged; the
comment names the golden, keeps the old web values for the reader and says to re-copy the literals
when the golden is regenerated. With the old literals the test failed (2D.4 entry, item 2); now
`cryostudio::solver_thread ... Passed`.

**Gates on `4565656`.**

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native`:
  `native build OK`, `98% tests passed, 5 tests failed out of 257`,
  `Total Test time (real) =  57.81 sec`; serial rerun `0% tests passed, 5 tests failed out of 5`;
  `NATIVE CTEST FAILED. Unexpected failures: cryostudio::plate_e2e_coolant_ceiling cryostudio::plate_e2e_loop_secondary_curve cryostudio::plate_e2e_loop_secondary_setpoint plate::source_body props::custom_table`
  (logs `native-ctest-20261124-061436.log`, `native-ctest-rerun-20261124-061436.log`). Passed among
  others: `plate::singlephase_golden_test`, `cryostudio::solver_thread`, both EXPECT_ITER pins
  (`cryostudio::plate_e2e_loop_secondary_ua`, `cryostudio::plate_e2e_loop_secondary_cycle`),
  `plate::thin_features`, `cryostudio::plate_e2e_thin`, `cryostudio::plate_cli_json`,
  `cryostudio::export_stamp`, `plate::singlephase_unit`, `plate::duct`. The five failures are
  exactly the step-6 pins of ruling 26 and ruling 30(d), each with the value it pinned and the
  value it sees now (unchanged from 2D.4):
  1. `cryostudio::plate_e2e_loop_secondary_curve`: pinned suction -58351.5 Pa on the 22.5 L/min
     arm; the dump now reads `the absolute pressure at the pump suction is -69907.4 Pa … the loop
     drops (269907 Pa)`.
  2. `cryostudio::plate_e2e_coolant_ceiling`: pinned a `COOLANT_TABLE_CEILING` warning; the 600 W
     twin now raises none (Tmax 398.230268450528 K, Rjc 0.19138876762967535 K/W, 54 iterations,
     `warnings []`).
  3. `plate::source_body`: pinned coupled energy balance below `5 \times 10^{-7}`; now
     `relError=6.56427686039e-07`.
  4. `props::custom_table`: pinned Picard residual `10^{-7}` K; now `|T - T(duty)| 1.235e-06 K`
     (T_exit 309.99999790587316 K, duty 199.99998281902305 W).
  5. `cryostudio::plate_e2e_loop_secondary_setpoint`: pinned one `COOLANT_TABLE_CEILING` on the
     IPA station; now `got 0`.

  `plate::singlephase_golden_test` and `cryostudio::solver_thread`, which failed before this step,
  pass. So the gate passes for this step.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5`:
  `wincross compile check PASSED` (log `wincross-20261124-061608.log`).

**Choices and deviations** (also in the report):

- The golden holds the result alone, with no `caseId`, `platform` or engine wrapper, as the
  native-transient goldens do; the engine version is inside it, in `provenance`. A wrapper with a
  platform field would break the byte gate across machines.
- `nlohmann::json::dump` writes doubles with its own round-trip digits, which are sometimes one
  digit longer than the shortest form (`40151.522859604724` where JavaScript writes
  `40151.52285960472`); the value is the same double. This is the native canonical form of every
  native golden and dump, and the gate compares bytes the same serializer writes.
- The structural tie-back checks (ok, channel count, phase, `exitQuality` null, superheat 0) are
  kept beside the three the change table names; they are not numbers 2D moves.
- `validation/README.md` and the `native/README.md` golden note are not in the change table and
  were not edited; neither lists `expected/native-transient/` either. The golden's origin is
  recorded in the test header and here.

Not run: the web gate (no file under `src/`, `scripts/` or the package files changed; the one
`validation/` change is the additive native golden, which no web gate reads). Not verified here:
that the Windows build reproduces the golden's bytes. On the owner's Windows machine (w64devkit,
PowerShell, PATH set as in `CLAUDE.md`):
`cd native; cmake --preset dev-w64devkit-full; ninja -C build\dev-w64devkit-full; ctest --test-dir build\dev-w64devkit-full -R "plate::singlephase_golden_test" --output-on-failure`.
It passes when the log shows `native-sp: plate-sp-waterblock: byte-match (698991 bytes)`. If it
reports a byte difference, the gate is not loosened, but the file is not simply re-minted on
Windows either: there is one file, so a Windows re-mint would make this Linux machine, the E18
gate of record, fail `plate::singlephase_golden_test` (and `cryostudio::solver_thread`, whose
literals come from it). That case is an owner decision, for the kickoff's "Outstanding for the
owner" list: a per-platform golden, or the `CRYO_GOLDEN_BYTE_REFERENCE` tolerance tier the
transient golden uses (which this golden deliberately does not have, as 2D.5's task asked).

**Review fix-up, 2026-11-24.** The reviewer approved and raised one should_fix and three notes.

- should_fix: `checkNoUncoveredMembers` did not check `PlateSimResult::solveForFloodedChf`, the
  last member of the struct (`types.hpp`), so the claim above was not quite true. The test now also
  requires `!r.solveForFloodedChf.has_value()`. Every member of `PlateSimResult` is now either
  serialized by the canonical form (`ok`, `grid`, `solid`, `T`, `Tmax`, `TmaxLocation`,
  `TbaseAvg`, `Rjc`, `totalPower`, `wettedArea`, `energyBalance`, `iterations`, `residual`,
  `warnings`, `error`, `channels`, `provenance`) or required absent (`adaptive`, `flooded`,
  `contactSources`, `sourceBodies`, `loadPlacements`, `bath`, `tecStages`, `solveForResult`,
  `forwardLoop`, `solveForFloodedChf`). The golden's bytes did not change (the member is unset on
  this path): `plate::singlephase_golden_test` still reports `byte-match (698991 bytes)`.
- note: the per-environment surface now names the CoolProp Water table build as well as `cbrt` and
  `pow`, in the test header and in the Origin item above.
- note: what happens to the Linux gate if Windows does not reproduce the bytes is recorded above as
  an owner decision (per-platform golden or `CRYO_GOLDEN_BYTE_REFERENCE`), not a re-mint. Adding it
  to the kickoff's "Outstanding for the owner" list is for the orchestrator or `[F]`; the kickoff is
  not this step's file.
- note: the mdot tie-back's `relOk` uses `max(1, |e|)`, which makes it effectively absolute for
  mdot of about 0.004 kg/s. This is the pre-existing comparison the spec keeps unchanged; the
  measured difference (`2.3 \times 10^{-4}` relative) passes either way. Left for a later step.

Gates on the fix-up commit `b475184` (this evidence commit changes docs only):

- `gates.sh … native`: `native build OK`, `98% tests passed, 5 tests failed out of 257`,
  `Total Test time (real) =  59.25 sec`; serial rerun `0% tests passed, 5 tests failed out of 5`;
  `NATIVE CTEST FAILED. Unexpected failures: cryostudio::plate_e2e_coolant_ceiling cryostudio::plate_e2e_loop_secondary_curve cryostudio::plate_e2e_loop_secondary_setpoint plate::source_body props::custom_table`
  (log `.gate-logs/native-ctest-20261124-062630.log`). The same five step-6 pins as before, on the
  same moved values: `curve` lacks the post-solve floor row at -58351.5 Pa on the 22.5 L/min
  trial; `coolant_ceiling`'s 600 W twin no longer raises `COOLANT_TABLE_CEILING`; `setpoint`'s
  IPA loop station carries 0 ceilings where 1 is pinned; `source_body` relError
  `6.56427686039e-07` against `5 \times 10^{-7}`; `custom_table` `|T - T(duty)| 1.235e-06 K`
  against `10^{-7}` K. Neither EXPECT_ITER pin fails; `plate::singlephase_golden_test` and
  `cryostudio::solver_thread` pass.
- `wincross.sh`: `wincross compile check PASSED` (log `.gate-logs/wincross-20261124-062743.log`).

### 2D.6 — 2026-11-24

Branch `agent/e18/2d.6-repins-qualification`, cut from `agent/e18/2d.5-self-golden` at `0221797`,
on this Linux aarch64 machine. No pull request: 2D.2 to 2D.6 merge together ([F] ruling 26) and the
orchestrator opens it. Code commits `b9e99bc` (re-pins, fixtures) and `db0054b` (the clamp arm under
E18 [F] ruling 34); the last commit on the branch is the docs-only evidence commit. A first session
stopped on its stop rule for item (4) of [F] ruling 30(d), the clamp arm of
`cryostudio::plate_e2e_loop_secondary_curve` (its record is kept below); [F] ruling 34 decided it, a
second session changed the arm to the ruling's form, and the native battery passes 257/257.

**Change-table rows of this step** (written before any edit): `plate_e2e_loop_secondary_curve.cmake`
(re-record the suction pressure, recheck the refusal arms), `native/apps/cryostudio/CMakeLists.txt`
(both EXPECT_ITER pins with reasons), `plate-e15-m0-meg30-ceiling.design.json` (raise power only if
600 W no longer crosses 373.15 K), `docs/design/e15-coolant-loop-status.md` (re-recorded SHAs and
walkthrough values), `docs/design/e16-default-workload-evidence.json` and
`docs/design/e16-release-qualification.md` (Waterblock rerun). By [F] ruling 30(d), also
`native/libs/plate/tests/source_body_test.cpp`, `native/libs/props/tests/custom_table_test.cpp` and
`native/apps/cryostudio/plate_e2e_loop_secondary.cmake` (the setpoint test's IPA arm). Not this
step: `docs/RELEASE-NOTES.md` and every UI, export and documentation row (2D.7). No engine file, no
file under `src/`, no web expected file and no [F]-owned header changed.

**Item (4), the clamp arm: why the first session stopped.** The arm runs the curve fixture with zero-length
lines at a 30 kPa discharge and requires `LOOP_PRESSURE_BELOW_FLOOR` (the march-floor form) as the
first warning. It now leads with the floor-boundary form of `PUMP_CURVE_NO_INTERSECTION` ("the
search ended at 0.349454 kg/s with the pump curve 99164.3 Pa off the system curve … the flows
above it drop the manifold inlet below the pressure floor"), `ok=0`. The refusal logic, in
`runSecondaryLoopWith` (`libs/coupled/src/secondary_loop.cpp`):

- A probe whose station march clamps (or whose supply line drops the manifold inlet to the floor)
  is read as "too much flow": `lnHi = lnMid`, `sawFloor = true`, `lastF` cleared.
- After the 40 probes, if the last probe was such a floored probe (`lastF` absent), nothing is
  added and that probe's own `LOOP_PRESSURE_BELOW_FLOOR` row leads (swarm review finding 3).
- If the last probe completed (`f > 0`), the search saw both signs and saw a floor, and
  `|f| > 10^{-6}` of the head, so `PUMP_CURVE_NO_INTERSECTION` is inserted first (finding 1).

On this arm the pump out-heads the system at every completed flow (the true crossing, 0.754 kg/s,
lies inside the floored band), so the bisection always closes on the floor boundary from both
sides, and the 40th probe lies within half the final bracket of it (the bracket is
`[0.00997, 0.8485]` kg/s, so `\ln(0.8485/0.00997)/2^{40} = 4.0 \times 10^{-12}` in `\ln \dot{m}`), on one side or the
other. Which side
is the 40th binary digit of the boundary's position in the bracket. The two branches describe the
same situation with two codes, so the leading code is arbitrary at the boundary by the solver's own
logic. Measured (scratch copies of the arm, the discharge pressure varied, one process each):

| Discharge, Pa | First code | Search ended at, kg/s |
|---|---|---|
| 29990 | `LOOP_PRESSURE_BELOW_FLOOR` | 0.3493925 |
| 29995 | `LOOP_PRESSURE_BELOW_FLOOR` | 0.3494234 |
| 29999 | `PUMP_CURVE_NO_INTERSECTION` | 0.3494482 |
| 30000 (the arm) | `PUMP_CURVE_NO_INTERSECTION` | 0.3494544 |
| 30001 | `LOOP_PRESSURE_BELOW_FLOOR` | 0.3494606 |
| 30005 | `LOOP_PRESSURE_BELOW_FLOOR` | 0.3494853 |
| 30010 | `PUMP_CURVE_NO_INTERSECTION` | 0.3495163 |
| 30020 | `LOOP_PRESSURE_BELOW_FLOOR` | 0.3495782 |
| 30050 | `PUMP_CURVE_NO_INTERSECTION` | 0.3497637 |
| 30100 | `PUMP_CURVE_NO_INTERSECTION` | 0.3500728 |
| 31000 | `PUMP_CURVE_NO_INTERSECTION` | 0.3555890 |
| 35000 | `LOOP_PRESSURE_BELOW_FLOOR` | 0.3790718 |

A 1 Pa change of the discharge flips the code, so no fixture of this kind is "off the boundary".
The only way to make one code lead with margin by moving the fixture is to put the floor boundary
below the bracket floor (`\dot{m}_s/64 = 0.00997` kg/s), so that every probe floors; that needs a
discharge below about 200 Pa (at 200 Pa and 500 Pa the boundary is still inside the bracket, at
0.0158 and 0.0307 kg/s, and the code is again `PUMP_CURVE_NO_INTERSECTION`), which is not a
physical fixture and would test the all-floor branch instead of the clamp the arm was written for.
Before 2D the arm passed because the 40th probe happened to land on the floored side. The first
session put two options to [F]: one leading code in the engine, or an arm that accepts either code.

**Item (4) decided: E18 [F] ruling 34, and the arm's new form (`db0054b`).** Ruling 34 reproduced
the flip on this build (29995 Pa floor row, 30000 Pa curve row, 30001 Pa floor row, 30010 Pa curve
row), found it to be the loop engine's recorded E15 behaviour and not something spec 2D introduced
(unit check "curve (iv'')" in `native/libs/coupled/tests/secondary_loop_test.cpp` accepts either code
at a floor boundary; (iv'') and (iv''') pin each side with a mock evaluator), and decided: no engine
change in 2D; the arm takes the unit test's form; spec 2D test 8's "refusal arms refuse with the
same first code" is read, for this arm, as the same refusal class. The shutoff arm and the two floor
arms keep their single code. The arm in `plate_e2e_loop_secondary_curve.cmake` now checks, in order:

1. the run exits non-zero and the engine line reads `run-plate-loop ok=0` (kept);
2. the dump does not carry the curve runout `"mdot":0.8485` (kept) and keeps the 40-probe search
   (`"pumpCurveIterations":40`, as unit (iv'') checks);
3. the loop-level warning array (the result's last `"warnings":[` before `"spec":{`, since the
   result's keys are sorted; earlier arrays are station plates' and carry only `CHANNEL_*` codes)
   leads with either
   - the march-floor row `LOOP_PRESSURE_BELOW_FLOOR` "secondary loop: station b1s1's channel
     pressure march hit its numerical floor", and then the dump must carry no `pumpCurveResidual`
     (unit (iv''), `floorLed`); or
   - `PUMP_CURVE_NO_INTERSECTION` whose message (the text up to its closing quote) contains
     "pressure floor" (unit (iv''), `guardLed`);
4. anything else fails, naming the first code. The arm prints which side it saw.

The discharge stays 30 kPa; it is not tuned to pick a side. Its comment and the script's header
comment say what the arm accepts and why, citing ruling 34. No file under `native/libs/coupled`, and
no other engine file, changed.

Both sides shown, by hand, with the clamp design (curve fixture, `"length": 0`, discharge as given),
`CRYO_HOST_THREADS=1 native/build/dev-linux-gcc/apps/cryostudio/cryostudio --open <design> --plate-use-sample --run-plate-loop --cpu-threads 1 --dump-plate-loop-json <out>`:

| Discharge, Pa | Exit | Engine line | Loop warning array leads with | `pumpCurveResidual` | Search ended at, kg/s |
|---|---|---|---|---|---|
| 30000 (the arm) | 1 | `ok=0 stations=1 dPCommon 12938.5 Pa … solves=40` | `PUMP_CURVE_NO_INTERSECTION` "pump curve: the search ended at 0.349454 kg/s with the pump curve 99164.3 Pa off the system curve (curve 112103 Pa, system 12938.5 Pa) — the flows above it drop the manifold inlet below the pressure floor, …" | 99164.26010829794 | 0.34945438651884725 |
| 30001 | 1 | `ok=0 stations=1 dPCommon 12939.0 Pa … solves=40` | `LOOP_PRESSURE_BELOW_FLOOR` "secondary loop: station b1s1's channel pressure march hit its numerical floor (half its 30001 Pa inlet) — …" (the station plate carries `CHANNEL_MARCH_PRESSURE_FLOOR`) | absent | 0.3494605759717345 |

Both dumps carry `"pumpCurveIterations":40` and neither carries the runout. The whole script then
passes at both: the committed arm (30000 Pa) prints
`clamp arm refuses, led by PUMP_CURVE_NO_INTERSECTION (floor-boundary residual guard)`, and a
scratch copy of the script with the arm's discharge at 30001 Pa prints
`clamp arm refuses, led by LOOP_PRESSURE_BELOW_FLOOR (march floor, no residual)`, each followed by
the script's `PASS` line.

The arm still fails when it should (scratch copies, not committed):

- pointed at a design that completes with an operating point (the clamp arm writes the unmodified
  curve fixture): `the clamped 30 kPa curve run did not refuse` with the engine line
  `run-plate-loop ok=1 stations=1 dPCommon 30738.1 Pa …`;
- pointed at a refusal of another form (the clamp arm writes the shutoff design, which exits 1 with
  `ok=0` and 40 probes but leads with "the system curve lies above the pump curve"):
  `the clamped run leads with neither the march-floor LOOP_PRESSURE_BELOW_FLOOR row nor the
  floor-boundary PUMP_CURVE_NO_INTERSECTION row (first: "warnings":[{"code":"PUMP_CURVE_NO_INTERSECTION")`.

**Re-pins** (old value, new value and the reason for the direction):

| Test or fixture | Old | New | Why it moved this way |
|---|---|---|---|
| `plate_e2e_loop_secondary_curve`, 22.5 L/min floor arm, pump suction | -58351.5 Pa | -69907.4 Pa | The lines keep their model (supply drop and the 76.1 kPa manifold inlet unchanged); the plate's drop rises from about 10.8 to 22.3 kPa with the duct-shape friction, developing-flow term and port losses, so the suction falls by the same 11.6 kPa. |
| `plate_e2e_loop_secondary_ua`, `EXPECT_ITER` | 3 | 3 (re-read, reason added) | The closure iterates the return enthalpy against the sink law; the plate enters only through its 200 W duty, which 2D does not change. |
| `plate_e2e_loop_secondary_cycle`, `EXPECT_ITER` | 6 | 6 (re-read, reason added) | Same: the cycle sink sees the plate only through its duty. |
| `plate-e15-m0-meg30-ceiling.design.json` | 2 × 300 W at 0.02 kg/s (peak wall 541.24 K before 2D, under 373.15 K after it: die 398.23 K, no warning) | 2 × 600 W at 0.04 kg/s (peak wall 426.39 K, one `COOLANT_TABLE_CEILING`) | 2D raises h, so the wall falls. Power alone cannot restore it: the box-body table span is the 10 K minimum (`kSpMinSpanK`; `bodyPowerForTableSpan` counts only component bodies), and at 2 × 400 W and 0.02 kg/s the bulk reaches the table top and `SP_PROPS_RANGE` fires (the script forbids it). Doubling power and flow keeps the bulk rise at 8.24 K. |
| `plate_e2e_loop_secondary_setpoint`, IPA arm | 2 × 100 W (die 378.73 K before 2D, 298.15 K after: no ceiling) | 2 × 300 W in the arm's derived design (peak wall 340.81 K, one `COOLANT_TABLE_CEILING`, no `SP_*` row) | Same cause. The arm raises the load inside the script; the committed setpoint fixture is unchanged, because its main run must stay below the brine ceiling and its dump SHA is recorded. At 2 × 200 W the wall is 313.38 K; 2 × 150 W does not cross. |
| `plate::source_body`, `kChannelsEnergyRelErrorMax` | `5 \times 10^{-7}` (realized `1.17667870256 \times 10^{-7}`) | `3 \times 10^{-6}` (realized `6.56427686039 \times 10^{-7}` m0, `4.70938024648 \times 10^{-7}` m4) | Below. |
| `props::custom_table`, Picard residual | `10^{-7}` K (realized `4.5 \times 10^{-9}` K) | `10^{-5}` K (realized `1.235 \times 10^{-6}` K) | Below. |
| `plate_e2e_loop_secondary_curve`, clamp arm, first refusal row | `LOOP_PRESSURE_BELOW_FLOOR` (march floor) only | either that row with no `pumpCurveResidual`, or `PUMP_CURVE_NO_INTERSECTION` naming the pressure floor; always `ok=0`, 40 probes, no runout ([F] ruling 34) | Not a moved number: the leading code is the side of the floor boundary the 40th probe lands on, and 2D moved the boundary (30000 Pa now gives the curve row, 30001 Pa the floor row). The E15 engine behaviour, accepted by unit (iv''); the discharge is not tuned. |

`plate::source_body`. The quantity is `relError = |Q_{in} - Q_{out}| / Q_{in}` from
`simulate_prep.hpp`, where `Q_{out} = \sum h A (T - T_f)` runs over the final solve's own Robin
faces. So it is the flux imbalance the final conduction solve leaves. The solver's own limits for
it: the final CG stops at `FINAL_TOL = 10^{-6}` relative residual (`singlePhase/couple.cpp`;
realized `9.14 \times 10^{-7}`, 65 iterations), and `simulate_prep.hpp` raises `ENERGY_IMBALANCE`
above `10^{-2}`. The realized `6.56 \times 10^{-7}` is inside both, 15,000 times inside the
`10^{-2}` limit, and no `ENERGY_IMBALANCE` fires. Why it rose: the residual is relative to `|b|`,
whose Robin terms `h A T_f` grow with h, and this rig's channel h rose from about 630 W/m²K under
`Nu = 4.36` to 1325.5 W/m²K, so the absolute imbalance the same relative residual allows grows.
Where inside that envelope the CG stop lands is not a fixed multiple of it (here 5.6 times the old
value). Re-pinned at 4.6 times the larger realized value, in the existing comment's style. The
test's old comment says the outer Picard gates `Q_{out}`; it does not (the final solve's Robin set
defines it), and the new comment says so.

`props::custom_table`. The quantity is `|T_{exit} - (T_{in} + \frac{duty}{\dot{m} c_p})|`: `duty`
comes from the final field and the exit enthalpy from the accepted iterate's march. The solver's
own tolerance is the outer loop's convergence criterion: per-channel relative duty change below
`Q_{TOL} = 10^{-2}` (`Q_TOL_REL`) and wall change below 0.05 K (`W_TOL_K`), both in
`singlePhase/couple.cpp`. On this rig 1 % of the 200 W duty is `\frac{2\,W}{\dot{m} c_p} = 0.1` K
of exit temperature; the realized `1.235 \times 10^{-6}` K (duty 199.99998281902305 W against a
march heat of 199.99995811746 W, 6 outer iterations, converged, wall change 0.0358 K) is
80,000 times inside it. Why it rose: the march heat is the damped duty of ladder solves stopped at
`LADDER_TOL = 10^{-5}` and `duty` comes from the final solve at `10^{-6}`; each solve's flux
imbalance is relative to `|b|`, whose Robin terms grow with h (1404.4 W/m²K now, about 630 before).
Re-pinned at `10^{-5}` K, an order above the realized value, as the old comment did. The
coolant-side identity (`10^{-9}` K) is unchanged and holds to 0.

The realized values came from temporary prints in the two tests (reverted before the commit):
`TMPDIAG relError 6.56427686039e-07 Qin 100 Qout 99.9999343572 cgRes 9.14263e-07 cgIt 65 Tmax
324.044401 outer 4`, `TMPDIAG duty 199.99998281902305 hmixQ 199.99995811746339 outer 6 conv 1`,
the `outerCHT` audit residuals 0.0351 and 0.0358 K, and with the constant set to 0 for one run:
`m4: upper component coupled energy balance — 4.70938024648e-07`.

**Flow-split convergence check.** The single-phase split is the finite-difference Newton balance
of `splitFlowSinglePhase`, audited against a cap of 12. Native self-golden
(`plate-sp-waterblock.json`): `flowSplit` audit converged in 2 iterations, spread
`3.21 \times 10^{-4}`. CLI dumps carry no audits, so for them the check is the warning the same flag
raises (`CHANNEL_SPLIT_NOT_CONVERGED`, `couple.cpp`, when `aSplit.converged` is false): absent from
every station of the seven loop dumps below, the two coolant dumps and the IPA arm dump; the
loop-level `splitConverged` is `true` in all seven loop dumps. `plate::flowSplit` and
`coupled::plate_loop_split` pass in the battery.

**Re-dumped loop fixtures** (the E15 record's command, never edited by hand), recorded in
`docs/design/e15-coolant-loop-status.md`, "E18 2D re-record":
`CRYO_HOST_THREADS=N native/build/dev-linux-gcc/apps/cryostudio/cryostudio --open native/tests/fixtures/<name>.design.json --plate-use-sample --run-plate-loop --cpu-threads N --dump-plate-loop-json <out>`
at N = 1 and 4; every pair `cmp`-identical. SHA-256: setpoint `3185170b88e45e28e3a730dfd461915ba71e5f3dcdad1a833ec2967ec26ab0d3`, UA
`c9c3bd121277a8d11a4735a845aea4c23ce8297bb56925b1bb75c9aa45ed367c`, cycle
`2b2eb63e5e0063425080a246f9eaf26df3da4d6b2b68e239351f8043bed2f88e`, curve
`16b43eaa6366dde743730e89d08ae253629cf809398a475374b81f765a6522c7`, curve heat arm
`9444392d8aacbec95db2af23c9038773e3273b701a3caacb780bb9daf58a8203`, series-e0
`55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` (unchanged: E0 stations) and
2x1 `0b0cf7f852dcad7815228a778e3470a1ff3885425f7768cd4ab286279a6904dc` (two-phase, not moved by
2D; the aarch64 value of the x86-64 `43c38881…`). The walkthrough values: plate ΔP 21.1 to
35.6 kPa (setpoint), 22.3 to 39.4 (UA), 22.1 to 38.4 (cycle); pump ΔP 67.5 to 82.1, 72.8 to 89.9
and 71.7 to 88.1 kPa; return pressure 132.5 to 117.9, 127.2 to 110.1 and 128.3 to 111.9 kPa; peak
T 284.05 to 282.40, 286.67 to 277.07 and 284.52 to 278.25 K; line drops, supply state, Reynolds
numbers, freeze margins, inventories and the cycle readout unchanged; the curve demo's operating
point 0.6168395 to 0.5850010 kg/s at head 70832.59 Pa. 2F has not merged, so the six E15 and E13
dumps are the whole set.

**Acceptance test 8 on this tree.** `plate_e2e_loop_secondary_{setpoint,ua,cycle}` and
`plate_e2e_coolant_{meg30,ceiling}` pass (1-vs-4-thread dumps byte-identical, ceiling arms raise
`COOLANT_TABLE_CEILING`); `plate_e2e_loop_secondary_curve` passes (byte replay and rerun, the
40-probe shape, the heat arm, both floor arms with the new pin and their single
`LOOP_PRESSURE_BELOW_FLOOR` code, the shutoff arm, which leads with `PUMP_CURVE_NO_INTERSECTION` as
before, and the clamp arm under [F] ruling 34). Passes, with the clamp arm's "same first code" read
as the same refusal class (ruling 34); every other refusal arm keeps its single first code.

**Acceptance test 10, E16 Waterblock qualification.** Five fresh processes of
`native/build/dev-linux-gcc/apps/cryostudio/cryostudio_e16_defaults_test waterblock` (binary
SHA-256 `7f147143…d8457f`, built from `0221797`, unchanged after the gate rebuild), each under
`/usr/bin/time -v`, with other lanes building (load average 10.8 to 22.2): 29.8449, 28.3777,
29.4032, 27.9838, 28.7959 s; minimum 27.9838 s, median 28.7959 s, spread 1.8611 s; maximum resident
set 203,092 to 203,644 KiB (worst 208,531,456 bytes). Every run `qualified=1`,
`channelConverged=1 outerIterations=24 transferRel=3.43334e-13 energyRel=4.80327e-12 cells=23670
levels=3`, `E16_RESOLUTION_UNMET` only. Each is within 45 s and 512 MiB: passes on this host.
Recorded in `e16-release-qualification.md` and under `e18Step2D6WaterblockRerun` in
`e16-default-workload-evidence.json`. The outer-iteration count equals the pre-2D Windows record
(24), so the entrance-peaked h added no outer iterations.

**Per-environment pins first minted here** ([F] ruling 8), for the Windows session (w64devkit,
PowerShell, PATH as in `CLAUDE.md`, from `native/` after `cmake --preset dev-w64devkit-full` and
`ninja -C build\dev-w64devkit-full`):

1. The curve suction `-69907.4 Pa`, and the realized values behind the ceiling arms (426.39 K and
   340.81 K) and the two residual pins: `ctest --test-dir build\dev-w64devkit-full -R "cryostudio::plate_e2e_loop_secondary_(curve|setpoint)|cryostudio::plate_e2e_coolant_ceiling|plate::source_body|props::custom_table" --output-on-failure`
   (the whole curve test must pass, its floor arm with the -69907.4 Pa pin).
2. `EXPECT_ITER` 3 and 6: `ctest --test-dir build\dev-w64devkit-full -R "cryostudio::plate_e2e_loop_secondary_(ua|cycle)" --output-on-failure`.
3. The E15 dump SHAs: for each fixture,
   `$env:CRYO_HOST_THREADS=1; build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open tests\fixtures\<name>.design.json --plate-use-sample --run-plate-loop --cpu-threads 1 --dump-plate-loop-json <out>; Get-FileHash <out> -Algorithm SHA256`,
   compared with the "E18 2D re-record" table; a difference is recorded there as the Windows value,
   as the E14 record does for the 2x1 plate dump, not a re-mint of this machine's values.
4. The Waterblock timing: three fresh processes of
   `build\dev-w64devkit-full\apps\cryostudio\cryostudio_e16_defaults_test.exe waterblock` on the
   i9-13900K host with nothing else running; each at most 45 s and 512 MiB (`peakWorkingSetBytes`).
5. The curve test's clamp arm ([F] ruling 34): on Windows it may lead with either code, the
   march-floor `LOOP_PRESSURE_BELOW_FLOOR` or the floor-boundary `PUMP_CURVE_NO_INTERSECTION` (the
   side of the boundary probe 40 lands on need not match this machine's), and it passes with both.
   Record which one the `-V` line `clamp arm refuses, led by …` names, from item 1's command with
   `-V`; it is not a mismatch either way. Only another first code, `ok=1` or the runout fails.

**Commands and output relied on.**

- `ninja -C native/build/dev-linux-gcc -j 8` (no warnings), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'plate::source_body|props::custom_table'`:
  `100% tests passed, 0 tests failed out of 2`; `-R cryostudio::plate_e2e_loop_secondary_setpoint`:
  `Passed`; `-R 'cryostudio::plate_e2e_coolant_(ceiling|meg30)' -V`:
  `plate_e2e_coolant: PASS (byte-replay threads 1 vs 4 = MATCH) run-plate ok=1 Tmax 500.33 K Rjc 0.1647 K/W 54 iters`
  and `… Tmax 308.30 K Rjc 0.1919 K/W 45 iters`; `-R cryostudio::plate_e2e_loop_secondary_ua -V`:
  `PASS (byte-replay threads 1 vs 4 = MATCH, closureIterations == 3)`; `_cycle`:
  `PASS (byte-replay threads 1 vs 4 = MATCH, closureIterations == 6) … seam=6.527e-08 OK ledger=0.000e+00 OK`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` on `b9e99bc`:
  `native build OK`, `99% tests passed, 1 tests failed out of 257`,
  `Total Test time (real) =  55.68 sec`; serial rerun `0% tests passed, 1 tests failed out of 1`;
  `NATIVE CTEST FAILED. Unexpected failures: cryostudio::plate_e2e_loop_secondary_curve` with
  `plate_e2e_loop_secondary_curve.cmake:185 … the clamped run does not lead with the march-floor refusal`
  (logs `.gate-logs/native-ctest-20261124-064456.log`, `.gate-logs/native-ctest-rerun-20261124-064456.log`).
  Passed among others: `plate::source_body`, `props::custom_table`,
  `cryostudio::plate_e2e_coolant_ceiling`, `cryostudio::plate_e2e_coolant_meg30`,
  `cryostudio::plate_e2e_loop_secondary_{setpoint,ua,cycle}`, `plate::flowSplit`,
  `plate::singlephase_golden_test`, `cryostudio::solver_thread`, `cryostudio::e16_defaults`. So of
  the five step-6 failures 2D.5 handed on, four pass and one remains, the clamp arm.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` on `b9e99bc`:
  `wincross compile check PASSED` (log `.gate-logs/wincross-20261124-064610.log`).
- The scratch arms, dumps and timing logs: the session scratchpad (`s6/`), not committed.

Second session, on `db0054b` (the clamp arm under [F] ruling 34):

- `ninja -C native/build/dev-linux-gcc -j 8`: `no work to do` (the change is a ctest script). Then
  `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::plate_e2e_loop_secondary_curve' -V`:
  `clamp arm refuses, led by PUMP_CURVE_NO_INTERSECTION (floor-boundary residual guard)`,
  `PASS (byte-replay threads 1 vs 4 = MATCH, rerun = MATCH) run-plate-loop ok=1 stations=1 dPCommon 30738.1 Pa totalDuty 200.0 W split it=0 spread 0.000e+00 solves=40`,
  `100% tests passed, 0 tests failed out of 1`.
- The two sides and the two negative controls: scratch copies of the script run with
  `cmake -DEXE=… -DFIXTURE=… -DSETPOINT=… -DOUT1=… -DOUT2=… -P <copy>` and the hand runs above
  (session scratchpad `clamp/`, not committed). 30001 Pa copy: exit 0 with
  `clamp arm refuses, led by LOOP_PRESSURE_BELOW_FLOOR (march floor, no residual)`; the two
  negative copies: exit 1 with the messages quoted above.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` on `db0054b`:
  `native build OK`, `100% tests passed, 0 tests failed out of 257`,
  `Total Test time (real) =  57.55 sec`, `native ctest gate PASSED`, with
  `cryostudio::plate_e2e_loop_secondary_curve ... Passed 10.11 sec` (log
  `.gate-logs/native-ctest-20261124-065652.log`). No rerun was needed; no test fails, no exception.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` on `db0054b`:
  `wincross compile check PASSED` (log `.gate-logs/wincross-20261124-065759.log`).

**Choices and deviations** (also in the report):

- The ceiling fixture doubles the flow as well as the power; spec 2D says "raise power only".
  Power alone cannot cross 373.15 K inside the 10 K table span (see the table). Spec 2D's risk
  table allows retuning "fixture flow or power".
- `plate_e2e_loop_secondary.cmake` is not in spec 2D's change table; [F] ruling 30(d) gives this
  step its IPA arm. The arm's load rises in the derived design, not in the committed fixture.
- The flow-split check is recorded evidence and adds no test: the change table gives it no file,
  and the CLI dumps carry no audits.
- The spec's EXPECT_ITER lines (:1173, :1192) are now `CMakeLists.txt` :1316 and :1335.
- The E16 rerun timed five processes (the task asks for at least three) on a loaded Linux host,
  with resident set in place of the Windows peak working set; the protocol's isolation did not hold.
- Spec 2D test 8 says the refusal arms "refuse with the same first code". For the clamp arm this is
  read as the same refusal class ([F] ruling 34): the arm accepts either of two first rows. The
  ceiling fixture's flow change and the IPA arm's in-script load are accepted by ruling 34, subject
  to review.
- The clamp arm also checks `"pumpCurveIterations":40`, which unit (iv'') checks on both sides and
  the main run already pins; the arm did not check it before.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: every item of the per-environment list on Windows (including which
code the clamp arm leads with there); acceptance test 11 (manual GUI, 2D.7).
