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
| 2B.1 | α · Port frame fix, both engines | [O] | MERGED (PR #89) | 2026-11-17: bug reproduced first (centred waterblock, Uniform solve → `CHANNEL_PORT_UNMATCHED`); `resolveChannelPorts` in both engines; `plate::label`, `plate::singlephase_unit`, `app::app_state`, `cryostudio::solver_thread` pass; native battery 242/243 (only `plate::adaptive_channels`, the baseline exception); wincross PASSED; `gates:web` PASSED (2072 tests, all 48 goldens match). All 48 web expected files regenerated: against a Linux regeneration of the tree before the fix, version strings only, numbers moved in none (against the win32/node24 files on main, 6,046 values in 31 files differ by platform drift). They are now minted on linux/node22 and all 48 need re-minting on win32/node24 before anything merges to main. See the evidence log. |
| 2B.2 | α · Ports follow the plate | [O] | MERGED (PR #96) | 2026-11-17: `carryPortsWithDatum` in `loadmap` (ports shift with the plate bbox minimum on all three axes) called beside `carrySideLoadsWithDatum` in `storeSourceBodies` and `AppState::setMeshImport`; the carry trigger table comment in `loadmap.hpp`; a load-face change on a live import clears both ports with `geometryImportNotice`, undo restores them. Acceptance test 6(b) and 6(c) pass in `app::app_state` (negative control fails them); native battery 247/247; wincross PASSED. Review fixes (`cd8aa18`): the port sentence is neutral and appended to an existing import notice; legacy-migration carry recorded as a follow-up. Round 2 (`b9499e5`): the sentence is not appended a second time. See the evidence log. |
| 2B.2b | α · Follow-up E18-FU2: legacy-bindings migration restores the saved import settings | [O] | MERGED (PR #101) | 2026-11-23, to [F] ruling 20 as amended: the migration in `plate_import.cpp` assigns the saved `meshImport` as `loadDesign` does, and skips the `-y` default, so saved ports and side-face loads come back bit for bit and the notice is the migration notice alone; `cryostudio::plate_import` (5 legacy designs, plate section equal to the embedded-geometry `loadDesign`) fails 12 checks on the PR #101 importer and passes; CLI save keeps ports and loads exactly; native battery 249/249; wincross PASSED. The 2026-11-21 notice-only entry is superseded in part. See the evidence log. |
| 2B.3 | α · Probe and box sizing | [O] | MERGED (PR #93) | 2026-11-17: `portBoxFromFacePick` and `PortPickResult` in `plate_geometry`; acceptance test 5 passes in `app::plate_geometry` (the five spec picks, plus open bore, footprint cap and clamp, odd parity, translated frame, and probed ports feeding channel 0 through `resolveChannelPorts`); negative control fails it; native battery 245/245; wincross PASSED. Review fix `be39c2e`: the probe ray is clamped into the bbox, so a double pick on the outer edge refuses "no cavity" instead of "through the plate"; gates re-run, 245/245 and wincross PASSED. See the evidence log. |
| 2B.4 | α · Viewport tools and overlay | [O] | MERGED (PR #105) | 2026-11-24 (`c7d9e77`): `PlacementTool::Inlet` and `::Outlet` with their hints; `port_placement_model` (`PortEnd`, `portClickRefusal`, `portCommit`, `applyPortPlacement`, `portWireframeEdges`); radios, hidden W field, release dispatch and 12-edge wireframe in the viewport; `placePort` wired in `window_app.cpp` beside `placeLoad`, `channelsAuthorable` from a `generatorActive` fixed at false. Test 7 refusal cases pass in `cryostudio::port_placement_model` (source body, IHS slab through a real CAD pick, overlap with the other port), plus one pick in one shell transaction = one undo step labelled "Place outlet" whose undo restores the ports, and a refused pick marks nothing; negative control fails 9 checks; native battery 251/251; wincross PASSED. GUI checks not run here. See the evidence log. |
| 2B.5 | α · Checks and Channels card | [O] | MERGED (PR #111) | 2026-11-24 (`782298e`): Uniform `checkPorts` (`resolveChannelPorts` on the placement preview, body layers only when a body is placed) with its `PortCheckCache` in `PlateLabUiState` and the shell refresh; Prepare / check Adaptive appends the `prepareAdaptiveChannels` verdict (Critical, the code `solveAdaptiveChannels` uses) and fails the report; typed port NumberFields through `withPortField` (one committed field = one undo step, max not above min refused unmarked); dormant generator lock (`generatorActive` default false, `canEditPorts`, Detach tooltip); ruling 24 early return and Orbit hint. Test 7 Uniform cases in `cryostudio::port_placement_model`, test 8 in `cryostudio::solver_thread`, tests 9 and 10 in `cryostudio::plate_panel_model` pass; negative controls fail 17 checks; native battery 255/255; wincross PASSED. GUI checks not run here. Review fixes 2026-11-24 (`09f30a6`): the Adaptive line stays neutral when the prepared input carries no channels, and a refused port value is dropped once the ports or revision change; native 255/255 and wincross PASSED on `09f30a6`. See the evidence log. |
| 2B.6 | α · Docs, manual pass (web half struck, [F] ruling 46) | [S] | MERGED (PR #153) | 2026-11-24 (docs only; `433a9ae`, `8c9a8b8`, evidence commit last): release note for click-to-place ports (the 2B.1 frame-fix entry is referred to, not repeated), the PLAN-v2 amendment "2026-11-24 — E18 2B: click-to-place ports", two port rules inside the "Document state" block of `CLAUDE.md` and `AGENTS.md` (`diff <(tail -n +2 CLAUDE.md) <(tail -n +2 AGENTS.md)` prints nothing), the E18-F1 `types.hpp` row confirmed against the header at HEAD (3 value changes only; `E7_SP_ENGINE_VERSION` has since moved to `e7-sp-native-1.1.0` by rows 2D.4 and 2D.8), and the manual GUI script with labels checked against the sources, NOT RUN. Gates not run: docs only. See the evidence log. |
| 2C.1 | β · Measurement module | [O] | MERGED (PR #87) | `plate::thin_features` passes (tests 1 and 2 in full, plus the module half of test 3 against the Uniform voxelizer's grid); `app::voxel_advisor` passes unedited on the moved `cryo::plate::floorToTwoSigFigs`; native gate 243 of 244 with only `plate::adaptive_channels` failing; wincross compile check passed. See the evidence log. |
| 2C.2 | β · Uniform integration and codes | [O] | MERGED (PR #94) | Tests 3 (`plate::thin_features` via `simprep::preparePlate`), 6 (filter cases in `cpu::golden_support_test`; `plate::system`, `plate::tec_golden_test`, `coupled::coupled_golden`, `app::voxel_advisor` pass with no expected-file edit) and 8 (`cpu::warnings_registry_test`) pass; tie-rule test added and shown to catch an order-dependent rule; native gate 245 of 245; wincross compile check passed. Review fixes (`c2320df`): the cap clause no longer prints the saturation sentinel and the Adaptive line is an offer; native gate 245 of 245 and wincross re-run. See the evidence log. |
| 2C.3 | β · Adaptive integration | [O] | MERGED (PR #97) | 2026-11-17: tests 4 (`plate::adaptive_plate`: straddling fin one THIN_FEATURE_LOST with a Warning diagnostic at x = 2 mm, in-leaf fin refuses E16_GEOMETRY_UNRESOLVED with its prefix kept and `0.4 mm` appended, 0.25 mm one UNRESOLVED) and 5 (`plate::adaptive_rebind`: rebound publish carries LOST once; `cryostudio::solver_thread`: Prepare report Completed with a Warning LOST diagnostic, worldLocation and RefineRegion, found by code; 8 mm box none) pass; negative controls fail them; no stored native golden or fixture changed; native gate 247 of 247; wincross PASSED. See the evidence log. |
| 2C.3b | β · Adaptive two-cell rule counts cell widths along the probe ([F] ruling 21, amended) | [O] | MERGED (PR #102) | 2026-11-23 (Linux, `a03cc9c`): Adaptive unresolved when `S + \epsilon / h_{min} < 2`, `S = \sum_i \ell_i / h_i`; test 4(c) restored (one UNRESOLVED, `S = 1.6`); Uniform/Adaptive parity for 1.1-cell straddles and one- and two-cell aligned walls moved by whole leaves and off a non-zero origin; e16 pins the four pool presets silent (`S = 1.999999`, `t = 5.999997` mm) and 14900k warning once (`S = 1`); e16 output identical to the PR #102 head apart from thin warnings and time; native gate 249 of 249; wincross PASSED. Review fixes `266dd34`: the mixed-probe test again guards the second-pass LOST path (mutation-checked), the 14900k pin checks its text, aligned-wall Uniform parity at both origins; native gate 249 of 249, wincross PASSED. The 2026-11-21 leaf-count evidence is superseded. See the evidence log. |
| 2C.4 | β · Headless fixture and e2e | [O] | MERGED (PR #108) | 2026-11-24 (Linux, `c5c9d4e`): `cryostudio::plate_e2e_thin` passes (both runs exit 0; one THIN_FEATURE_LOST at Warning naming the 0.4 mm wall at (10, 13.33, 5) mm, 1 mm voxels and 0.2 mm; no other thin code; 20 x 20 x 9 grid; the two dumps byte-identical); the STL is one watertight 36-triangle shell (every directed edge paired, `V - E + F = 2`, signed volume 1248 mm³); negative controls (0.2 mm voxel, design without the saved `-z` load face) fail it; native battery 250/250; wincross PASSED. See the evidence log. |
| 2C.5 | β · Battery, timing, docs | [O] | MERGED (PR #114) | 2026-11-24 (Linux aarch64, `f8212a9`; review fixes `847ebe1`, gates re-run 255/255): native battery 255/255 with no test or expected file edited (test 6: `plate::system`, `plate::tec_golden_test`, `coupled::coupled_golden`, `app::voxel_advisor` pass); no test asserts an exact warning list the thin codes break, and without the `compareWarningSets` filter exactly four fail; `cpu-evap.stl` at 1 mm: 62 groups, 3 real features and 59 sub-0.02 mm rim slivers, and both warnings name a sliver; cost crosses spec 2C's 5 percent line in repeated preparations (11.1 to 11.2 percent of the coupled searches, 6.8 to 8.2 percent of a 1 mm solve-for, 81 to 83 percent at 3 mm; Adaptive 0.08 percent), mitigation not built, follow-up step 2C.5b ([F] ruling 28); both warnings also offer Adaptive, which refuses the mesh; driver reads warnings with `string(JSON)` (ruling 25); PLAN-v2 amendment and release note; wincross PASSED. See the evidence log. |
| 2C.5b | β · Thin-measurement cache and carried engine notes ([F] ruling 28) | [O] | MERGED (PR #115) | 2026-11-24 (Linux aarch64, `2bb506f`): `ThinFeatureMeasurementCache` through a trailing `preparePlate` parameter; a 19-probe solve-for and a cycle-coupled search each measure once; warnings byte-identical with and without the cache; check share of the coupled searches on `cpu-evap.stl` 11.4 % to 3.2 %; four of ruling 18's engine items fixed, one kept with its reason. Native 256 of 256 and wincross on the step branch. |
| 2C.6 | β · Hand-off check with 2D | [O] | MERGED (PR #126) | 2026-11-24 (Linux, on `d967c6e`, all of 2C in the tree): the `plate-sp-waterblock` golden input, run before the golden existed, gives `ok=1`, a 60 x 60 x 8 grid and no warning at all, so no `THIN_FEATURE_*` entry belongs in the first golden (`"warnings":[]`). Why: the thinnest feature is a 2 mm wall (floor, cover, end walls; probe `t = 2.00000009` mm, `\epsilon = 2.86 \times 10^{-8}` m), and at `h = 1` mm the rule `t + \epsilon < 2h` keeps no probe (0 groups); controls at 1.5 and 2.1 mm voxels raise `THIN_FEATURE_UNRESOLVED` on that wall, so the check runs on this path. See the evidence log. |
| 2D.1 | γ · Duct module | [O] | MERGED (PR #112) | 2026-11-24 (Linux, `ad16eb4`): `singlePhase/duct.{hpp,cpp}` with no caller; every spec 2D check value recomputed by hand and reproduced; `plate::duct` passes tests 1 and 2 (Shah-London table within 0.5 %, circle apparent friction within 3 % of Shah 1978, Leveque 1.302 and 1.490, rectangular thermal entry within 10 % of an independent H1 Graetz solve, transition continuous and nondecreasing, circle, square and parallel-plate limits, straight fixture `\alpha = 0.8`, serpentine and branched shapes); 9 mutations each fail it; native battery 256/256 with no golden or pin touched; wincross PASSED. `singlePhaseDuctNu` takes `Dh` as well (spec deviation). Review fixes `9eab9ee` (2026-11-24): `+\infty` at `x_b \leq 0` on every Re branch, ASCII tooltip minus, true fixed-`x^*` transition dip recorded for [F] (ruling 9); native 256/256 and wincross PASSED on `9eab9ee`. See the evidence log. |
| 2D.2 | γ · Momentum rewrite | [O] | MERGED (PR #123) | 2026-11-24 (Linux, `a4ce1ab`): the single-phase march charges apparent friction from the duct shape, plenum port losses (`K_{in} = 0.5`, `K_{out} = 1.0` at `G_c = \dot{m}/A_c`) and mid-flux acceleration, with `dpFriction`, `dpPorts`, `dpAccel` and a trailing `const DuctShape* duct` (null is `ductShapeFromBins(bins, 0)`, which both orchestrators use until 2D.4); a hand-computed march and the test 3 identities pass in `plate::singlephase_unit` (7 mutations each fail it); native battery 253/256, the 3 failures exactly the single-phase pins 2D.5 and 2D.6 re-record (ruling 26: `plate::singlephase_golden_test` dP 29.1 to 62.6 Pa, `cryostudio::solver_thread` totalDP 29.11 to 62.57 Pa, the curve suction -58351.5 to -69428.3 Pa); wincross PASSED. See the evidence log. |
| 2D.3 | γ · h field and transition | [O] | MERGED (PR #124) | 2026-11-24 (Linux, `13c3d9d`): `liquidH` calls `singlePhaseDuctNu` over each bin's edges `[j\,\Delta s, (j+1)\,\Delta s]`, and `SinglePhaseFieldPack` gains a trailing `const DuctShape* duct` (null is `ductShapeFromBins(bins, 0)`, as in the march); a hand-computed h profile (Re 1000, 3000, 6000), the fully developed limit, entrance decay, continuity at 2300 and 4000 and bin-count cases pass in `plate::singlephase_unit` (6 mutations each fail it); native battery 249/256, the 7 failures all native single-phase numbers moved by h (ruling 26): the 3 of 2D.2 (now also Tmax, Rjc and hMean), `cryostudio::plate_e2e_coolant_ceiling`, and 3 outside the spec's re-pin rows, for [F]: `plate::source_body`, `props::custom_table` and `cryostudio::plate_e2e_loop_secondary_setpoint`; the curve test's clamp arm now leads with the floor-boundary `PUMP_CURVE_NO_INTERSECTION`; wincross PASSED. See the evidence log. |
| 2D.4 | γ · Result plumbing | [O] | MERGED (PR #125) | 2026-11-24 (Linux, `256897b`): Uniform passes `ductShapeFromBins(bins, dx)` and Adaptive `ductShapeFromBins(bins, 0)` to the march and the h field; `ChannelResult::dPParts` present only on an unfloored single-phase channel (ruling 30(c)), parts summing to dP; `ResultProvenance::channelsEngineVersion` on Adaptive single-phase results; `E7_SP_ENGINE_VERSION` = `e7-sp-native-1.0.0` (native only); `engineStamp` writes `;channels=` after `;coupled=` and before `;adaptive=`, member-count pin 8 to 9. `cryostudio::export_stamp` (spec test 5) and `cryostudio::plate_cli_json` (presence rules, real solves) pass, and each of 10 mutations fails one or both. Non-single-phase results byte-identical: 868 audited non-single-phase solves across the battery hash-identical before and after, 8 CLI dumps and 12 export files identical. Native battery 249/256, the 7 failures the same tests as 2D.3 (ruling 26, 30(d)), each with its pinned, 2D.3 and current value in the log; on the waterblock the port loss rose 3.74 %, `Nu_{H1}` fell 2.11 % and the Lévêque coefficient 0.48 %, as predicted; wincross PASSED. See the evidence log. |
| 2D.5 | γ · Self-golden | [O] | MERGED (PR #126) | 2026-11-24 (Linux aarch64, `4565656`): `plate::singlephase_golden_test` byte-gates `validation/golden/expected/native-sp/plate-sp-waterblock.json` (whole canonical result, 698991 bytes, `e7-sp-native-1.0.0` in its provenance; missing file fails, `--gen` writes missing only and refuses to overwrite) and keeps the web tie-back on mixed exit T (`1.7 \times 10^{-6}` K off), mdot and warning codes; generated by `--gen` in two processes, byte-identical (SHA-256 `4eb8771e…`); deleted, one-byte and refusal controls behave; `cryostudio::solver_thread` re-pinned from it (dP 29.12 to 63.46 Pa, hMean 628.5 to 2277.6, Tmax 367.20 to 325.16 K, Rjc 0.324 to 0.110 K/W); native battery 252/257, the 5 failures exactly the 2D.6 pins (ruling 26, 30(d)); wincross PASSED. Review fix-up `b475184` (uncovered-member guard now covers `solveForFloodedChf`; CoolProp named in the per-environment note): golden bytes unchanged, native battery again 252/257 with the same 5 step-6 pins, wincross PASSED. Per-environment pin until the Windows build reproduces it ([F] rulings 8, 30; a Windows mismatch is an owner decision). See the evidence log. |
| 2D.6 | γ · Re-pins and qualification | [O] | MERGED (PR #127) | 2026-11-24 (Linux, `b9e99bc` and `db0054b`): curve suction re-pinned -58351.5 to -69907.4 Pa; both EXPECT_ITER pins hold (3, 6) with reasons; ceiling twin 1200 W at 0.04 kg/s (wall 426.39 K, ceiling fires; power alone hits the 10 K table span); IPA arm 2 x 300 W (wall 340.81 K); `plate::source_body` `5 \times 10^{-7}` to `3 \times 10^{-6}` and `props::custom_table` `10^{-7}` to `10^{-5}` K, each far inside the solver's own limit; flow split converged everywhere; six loop fixtures re-dumped, 1 = 4 threads, SHAs and walkthrough values in the E15 status; E16 Waterblock 5 fresh processes 27.98 to 29.84 s, 204 MiB, converged (test 10 passes here). Clamp arm to [F] ruling 34: its first code is the side of the floor boundary the 40th probe lands on (30000 Pa curve row, 30001 Pa floor row), so it accepts the refusal class, as unit (iv'') does (`ok=0`, 40 probes, no runout; march-floor `LOOP_PRESSURE_BELOW_FLOOR` with no residual, or `PUMP_CURVE_NO_INTERSECTION` naming the pressure floor; any other code fails, shown); no engine change; test 8 passes under the ruling's reading; native battery 257/257 on `db0054b`, wincross PASSED. See the evidence log. |
| 2D.7 | γ · UI, release notes, docs, review | [O] | MERGED (PR #138) | 2026-11-24 (Linux aarch64, `1f0c220`, `468d30f`, docs `f4d428f`): native chip "single-phase h: developing laminar, duct shape" with `kDuctModelTooltip` plus the stamped engine version; "ΔP split" row for the highest-ΔP channel read from `dPParts` through the shared `channelDpSplit` (none for a floored channel, which keeps its warning); channel ΔP in Pa or kPa; `plate_summary` `dP_friction`, `dP_ports`, `dP_accel` in kPa after each such channel's `length` row (test 6 passes in `cryostudio::export_tables`; test 9 in `cryostudio::results_panel_model` and both string-parity gates); manifest loses the chip and "ΔP (kPa)", web tooltip one sentence; ruling 37 items (a) to (f) done, including a floored Adaptive case in `cryostudio::plate_cli_json`; 8 negative controls fail the tests; `sp-duct-model.md`, release note, PLAN-v2 amendment, D-E7-8 annotation, export contract (draft); no native result, golden or fixture changed (self-golden byte-match); native battery 260/260, wincross PASSED, web gate PASSED (2070 tests, all 48 goldens match, no web expected file changed); test 11 (manual GUI) not run here. See the evidence log. |
| 2D.8 | γ · Duct model corrections ([F] ruling 44 and the [F] amendments of 2026-11-24) | [O] | MERGED (PR #148) | 2026-11-24 (Linux aarch64, code `a0e1448`, `b2b1a24`, `1f28980`, docs `dfc59be`, `49f4d8f`): Uniform `A_c` is the median station area between the ports and `N` the median count of 26-connected parts, the shape is one leg's and `N > 1` raises `SP_PARALLEL_LEGS` (Info), every Uniform bin runs at `G_c`; the walls of the inlet port region take the developed `h = Nu_{dev}\,k/D_{h,c}` (`singlePhaseDuctNuDeveloped`, `SinglePhaseFieldPack::inletPortFace`), the entrance origin stays at the port edge, hMean and bin 0's mean include those walls; residual: a deeper inlet box still lowers the peak by 0.015 to 0.029 K per layer (0.25 to 0.49 K before); Adaptive keeps `A_c = V/L`, `N = 1` and its numbers (dumps `cmp`-identical to `e0c9745`); `e7-sp-native-1.1.0`; self-golden `93e8594d…` (Tmax 326.4179 K, Rjc 0.11817 K/W, totalDP 64.323 Pa, ch0 hMean 1982.22), `solver_thread` pin, curve suction −69804.6 Pa, generated-serpentine dump `ee2e056e…` (design pin unchanged), E15 loop SHAs and walkthrough values re-minted with reasons; `plate_cli_json` unchanged; tests (a) to (d), (f), (h) and amendment (i) to (v) pass, (ii) as a bound of 0.004 of the peak's rise per layer (fails on the `e0c9745` field), (e) passes except `\alpha` 0.837 (accepted by [F]), (g) asserts the Adaptive refusal; review notes fixed; native 273/273, wincross PASSED, web gate PASSED (2070 tests). See the evidence log (2D.8 and 2D.8 amendment entries). |
| 2A.1 | δ · Generator core | [O] | MERGED (PR #119) | 2026-11-24 (Linux, `f7e0fdf`, then `6b883e9` for E18 [F] ruling 27, then `3a8dc61` for the re-review, then `accb9a8` for the round-2 review): `cold_plate_generator.{hpp,cpp}` with `ColdPlateSpec`, the float breakpoint-grid emitter, role-derived bands bounded to the mouth section and padded by `kPortBandPad` (1 µm), named validation errors printed in fixed notation, each breaking value and its limit at a shared figure count so the value reads on the failing side and the printed limit passes, a length within 1 pm of zero as 0, and the JSON block; `plate::cold_plate_generator` passes tests 1 (unedited: Adaptive parallel N = 1 to 3 and three larger plates qualify with one channel per bore, the 3-pass serpentine refuses `UnsupportedTopology`), 2 (Uniform 8 and 1 components, all fed, no leak or unmatched, also on eight plates off the cell lattice that the old bands failed in seven of; mouths in their bands after 100 x 70 mm) and 3 (geometry, byte-equal regeneration, mesh hash pins unmoved, 14 named errors, 11 message-format, 6 derived-limit, 2 zero-floor and 3 channel-width cases, JSON); negative controls fail it; native battery 256/256; wincross PASSED. Three per-environment hash pins for Windows. See the evidence log. |
| 2A.2 | δ · File block and lowering | [O] | MERGED (PR #120) | 2026-11-24 (Linux, `4456e0c`): `plate.generator` (`ColdPlateGeneratorBlock`: a version-1 spec or the verbatim text) written after `meshImport` and before `geometry`, patched in place with unknown keys kept, reset and adopted by `loadDesign`, copied by `copyPlateAuthoring`; a block with no embedded geometry regenerates the plate in `loadDesign` and `lowerDesign`, embedded geometry wins with a Regenerate notice, an unreadable block is kept verbatim and lowering refuses it without geometry; tests 5 (`app::document_revision`: two family rows plus the commit, undo, block-only and Parallel-firstPass cases) and 6 (`app::geometry_document`: key order, byte-equal app and lowering meshes, version-99 subtree byte-equal, both patterns) pass, and negative controls fail them; absent block: 29 committed designs save byte-identical and 27 solve to byte-identical dumps against the 2A.1 binary; native battery 256/256; wincross PASSED. Review fixes (`ed1d9ce`): a replaced unreadable or serpentine block is written whole, the app follows lowering's sample-sentinel precedence, lowering names the version from its JSON text; native battery 256/256 and wincross PASSED again. See the evidence log. |
| 2A.3 | δ · Create, apply and carry | [O] | MERGED (PR #121) | 2026-11-24 (Linux, `516b712`): `createColdPlate` (default spec, single-phase water, derived bands, a centred 200 W die only when the plate has no load, creation ids `cold-plate-parallel` Adaptive 0.5 mm and `cold-plate-serpentine` Uniform 0.5 mm with a notice) and `applyColdPlateGenerator` (invalid spec returns its error and changes nothing; one `setPlateMesh` bump; bands re-derived; `carryFootprintByCentre` in `loadmap` moves top/bottom loads, the IHS block and analytic bodies by half the footprint change and names overhanging and side-face loads); one `markUserEdit` each; generator guard in `carryPortsWithDatum`; clear in `setPlateMesh` and `importPlateMesh`; the void invariant generalised to N components; `app::cold_plate_state` (test 4) passes and five negative controls fail it; native battery 257/257; wincross PASSED. Review fix (`76973d4`): `copyPlateAuthoring` drops `generatorNotice`, so undo, redo and cancel leave no stale notice (new check in test 4); battery 257/257 and wincross PASSED again. Follow-ups for [F] or 2A.4/2A.6 are listed in the evidence log. See the evidence log. |
| 2A.4 | δ · Native UI | [O] | MERGED (PR #136) | 2026-11-24 (Linux, `f1f7afe`): "New cold plate" (Parallel or Serpentine); the "Cold plate parameters" card from the pure `coldPlateCardPresentation` (ten mm fields and the count, limits from the generator's constants, readouts with the pitch hidden for one channel, the generator's own error under its field with the refused draft kept, the two-cell hint, D-E18-5's serpentine notice, read-only with the reason for an unreadable block); `detachColdPlateGenerator` and `regenerateColdPlate` (one marked undo step each); `generatorActive` passed at `controls_panel.cpp` and `makePlateViewportGeometry`; ruling 35's items: the sample-sentinel design has the sample as its plate in `loadDesign` and `stageSamplePlate` keeps its block on all three staging paths, the void invariant is derived from the current state (`coldPlateGeneratorStatus`) and Run refuses a failing generated plate, the header comment corrected. Test 7 (`cryostudio::plate_panel_model`) passes; Detach, Regenerate and the invariant in `app::cold_plate_state`; the sentinel case in `app::geometry_document` and a save after `--plate-demo` staging in `cryostudio::window_staging`; negative controls fail them; native battery 260/260; wincross PASSED. Review round 1 (E18 ruling 39, `b7968b4`): the integration branch merged (`43fea08`; `beginRunPlate` builds from `plateRunInputs()` and refuses before the claim); `coldPlateEditOutcome` skips an unchanged card edit (no empty undo step, result kept); the sentinel notice and the read-only reason say what is true; the `channelsAuthorable` comment corrected; the sweep refuses a generated plate that fails the void invariant with Run's text (`cryostudio::sweep_runner`); native battery 263/263; wincross PASSED. Test 10 (manual) not run here. E18-F1 row added. See the evidence log. |
| 2A.5 | δ · Web preservation | [O] | STRUCK (web frozen, [F] ruling 46) | Not built. Its refusal is part of W1 (E17 kickoff). |
| 2A.6 | δ · End-to-end gate and docs | [O] | MERGED (PR #146) | 2026-11-24 (Linux aarch64, `babbeb6` code, `90bf4a5` docs): test 8 built: the serpentine fixture `validation/designs/plate-generated-serpentine.design.json` (what New cold plate > Serpentine writes, geometry removed), `plate_e2e_generator.cmake` and `cryostudio::plate_e2e_generator_mesh` (cpu;app;plate) and `cryostudio::plate_e2e_generator` (app;plate;coolprop) pass; SHA-256 pins of the saved design and the dump in `native/tests/fixtures/plate-generated-serpentine.sha256`, a per-environment pin (a Windows mismatch is an owner decision, never a re-mint); negative controls (changed cover, tampered pins, a writer that drops the block, a 90 mm plate) fail them; CAD note, PLAN-v2 amendment and kickoff owner items written; guide labels listed for 1D.3 (ruling 42); test 10 (manual) written, not run; native battery 268/268; wincross PASSED; web gate PASSED (135 files, 2070 tests, 48 goldens match). See the evidence log. |
| 2A.7 | δ · Generator and datum corrections ([F] ruling 44) | [O] | MERGED (PR #150) | 2026-11-24 (Linux; first build `d4beb5c`, review fixes `e96d6c2`, `1c01bae`, `2ef6ea5`, records `8ed4c82`; second review fixes `73e5f06`, records `1c8c19d`; third review records docs only): apply and Regenerate share `generatorCarryFootprint` (mesh-measured) and `generatedPlateName` (a sample-named design reopens on its generated plate); the window's transient Run refuses through `transientSubmitInput` with the steady Run's text; `loadDesign` and `lowerDesign` derive a generated plate's ports when the plate is the one its block builds, with a notice only when the file states a port that differs (a file with no ports is derived silently; unedited save byte-identical, 2A.6 pins unchanged); `carryPlateItemsWithDatum` is the one datum carry (ports, bath seal, loads on every face, IHS block, analytic bodies, jet target; `carryPortsWithDatum` and `carrySideLoadsWithDatum` removed) and computes each coordinate from a list of anchors (`AppState::plateDatumCarry`, session state; rule A2' of [F] amendment 2), so a coordinate that holds, at the current datum, a value the memo has seen there returns to its exact bits: a hide and a show in either order, through other hides and shows, and across an undo or a redo of a hide, a show or an edit (hide, show, undo, show; hide, edit, show, undo, undo, show; hide, show, undo, redo), and the plate fingerprint before the hide equals the one after the show, also after an undo of the show; an edited coordinate keeps its world position; a design saved while hidden and reopened has no memo, so a show anchors at the opened (authored) values; a carry that runs with a different number of carried coordinates than the memo holds (an item added or removed since the last carry) empties the memo (A2'), so it anchors every coordinate again at its current value (plain arithmetic, last digit can differ; an undo of the add or remove after that carry does not restore the earlier anchors); a pick on a lower face whose air escapes sideways sizes the box over the channel under it (+z, -z, +x and -x tested), and a pick in a walled recess with a cavity under it is refused (`RecessOverCavity`); `channelPortLayers` is the one layer rule of `simulatePlate` and `checkPorts`. Every new check fails on the tree before its change ((5d) passes at `d8d81c7`; it needs only A of `1c01bae`, since a plain carry does not reverse its show); native 273/273 and wincross passed on `73e5f06`; E18-F1 rows for `app_state.hpp` and `plate_geometry.hpp`, Reviewed cells for the [F] session; web gate for the [F] session. |
| 2E.1 | ε · RunRecord module | [O] | MERGED (PR #116) | 2026-11-24 (Linux, `740249f`, review round 1 fixes `da496b9`): `run_record.{hpp,cpp}` in libs/app, clock-free: extractors, same-kind deltas, status, `run_records` CSV through `csv_format` with per-row stamp lines in screen and SI units, `.cryoruns` sidecar with merge by id, 500-record cap that keeps the baseline, 64 MiB read cap, read-only newer and unreadable files never overwritten. Tests 1 and 2 pass in `app::run_record` (caps at, one under and one over); eight negative controls fail it, three more after review round 1 (cycle warnings no longer doubled, unique `Tj:` keys, newer files read record by record); native battery 256/256 on `da496b9`; wincross PASSED. See the evidence log. |
| 2E.2 | ε · Fingerprints | [O] | MERGED (PR #131) | 2026-11-24 (Linux, code `4c148fc`): const `AppState::plateRunInputs()` and `cycleRunInputs()` (new `PlateRunInputs`), with `beginRunPlate` and `beginRunCycle` built from them; `run_fingerprint` (current plate and cycle hashes over 1C's `submissionFingerprint`, a revision-pair cache, `engineUpdated`, `currentRunStatus`); `fingerprintInputsCurrent` in export_stamp; the sweep snapshot reads `plateRunInputs()` and its coolant-rule copy is gone. Test 3 passes in `app::app_state`, test 4 in the new `cryostudio::run_fingerprint` (89 checks; the three fixtures' current hashes equal the ledger's), the inputs_current cases in `cryostudio::export_stamp`; `cryostudio::sweep_runner` passes unedited; three negative controls fail the three tests. Native battery 261/261 on `4c148fc`; wincross PASSED. E18-F1 row added. The window export handlers (1C.5) do not exist yet, so nothing in the app calls the new rule. Review round 1 (`886d4cc`): test 3 compares every nested run-input member; the ok-only caller of `fingerprintInputsCurrent` is stated; battery 261/261 and wincross PASSED on `886d4cc`. See the evidence log. |
| 2E.2b | ε · Exports read the fingerprint rule ([F] ruling 38) | [O] | MERGED (PR #133) | 2026-11-24 (Linux, code `376204f`): `exportStampFor` stamps cycle and plain plate exports by `fingerprintInputsCurrent` against `currentCycleFingerprint` / `currentPlateFingerprint` (undo back to the run's inputs reads true again; no ledger entry reads false); loop station keeps `plateLoopResultCurrent()`; E17 ruling 39 loop tooltip; `cryostudio::export_tables` pins it; native gate 263/263, wincross PASSED. |
| 2E.3 | ε · Recording and persistence (2E-a) | [O] | MERGED (PR #134) | 2026-11-24 (Linux, `707ef1b`, review fixes `958648b`): `effects.recordedRuns` built from the ledger entry (accepted plate by `finishRunPlate`'s bool; plate and cycle failures and cycle results by pointer change; settled sweep points; solve-for, coupled and loop runs excluded per spec 2E's Out of scope), new `run_history_session.{hpp,cpp}` registered on 1A's three hooks and adopted after startup staging, and [F] ruling 32's reading rules in `readRunHistoryFile` (0-byte file is no history; orphan version-1 baseline dropped). Test 6 recording cases pass in `cryostudio::window_async_controller`, test 7 passes in `cryostudio::run_history_session` apart from its autosave case (1A.4 not built; not executed); 13 negative controls fail them. Native battery 264/264 and wincross PASSED on `707ef1b` and again on `958648b`. See the evidence log. |
| 2E.4 | ε · History UI (2E-a) | [O] | MERGED (PR #144) | 2026-11-24 (Linux, code `54e5eda`, `684e40a`): `drawRunHistory` (`ui/run_history_panel.{hpp,cpp}`, drawing only) in Plate Lab below the warning list in every results state and in the Results view; pure `ui/run_history_panel_model.{hpp,cpp}` (rows, status chip, stale cause through 2E.2's `currentRunStatus`, screen-unit metrics and signed deltas, same-kind baseline, sweep group rows, enabled actions, `applyRunHistoryAction`); 2E.1's screen-unit rule made public as `runMetricScreenUnit` (CSV unchanged). New `cryostudio::run_history_panel_model` (111 checks; 5 negative controls fail it). Every action is a sidecar write, not a document edit. Review round 1 (`9b4aaf0`): the Plate viewport prints the stale cause by the same fingerprint rule instead of revision numbers (`retainedResultNote`, `PlateViewportDeps::retainedResultFacts`). Native battery 267/267 and wincross PASSED on `382c658` (round 2 reworded the baseline note only). On-screen drawing not verified (test 10 is the owner's). See the evidence log. |
| 2E.5 | ε · SweepRunner (2E-b) | [O] | MERGED (PR #122) | 2026-11-24 (Linux, `f4e721f`, review round 1 fixes `f66b9f4`): `sweep_runner.{hpp,cpp}` (plan, spacing with the last point exactly `to`, nine fields, applicability, plate and cycle patches over a snapshot, per-point state machine) and the sweep in `WindowAsyncController`: direct claim, `admitWithFingerprint`, ledger read and release, routing before any AppState call, cancel, refused admission and token-missing intercepts. Test 5 passes in `cryostudio::sweep_runner` (391 checks after review round 1, patches byte-equal to the manual edit); the sweep cases of test 6 pass in `cryostudio::window_async_controller`, the existing cases unedited; 12 negative controls fail them. Native battery 257/257 on `f4e721f` and on `f66b9f4`; wincross PASSED on both. A sweep point keeps its RunRecord, not its full result. The plate snapshot copies beginRunPlate's coolantFluid rule until `plateRunInputs()` exists; whichever of 2E.2 and 2E.5 lands second removes the copy. See the evidence log. |
| 2E.6 | ε · Sweep window | [O] | MERGED (PR #145) | 2026-11-24 (Linux, code `466fcb5`, `1118224`): Simulate > Sweep… after "Transient load…"; `ui/sweep_panel.{hpp,cpp}` (drawing only) over the pure `ui/sweep_panel_model.{hpp,cpp}` (form units and validity, applicability through sweep_runner's refusals, Run's void-check text, status and ruling-36 Cancel wording, table, plot, screen-unit CSV with 1C's stamp); ruling 38 (a) to (g) as their own commit; new ctests `cryostudio::sweep_panel_model` and `cryostudio::sweep_cli`; review round 1 fix `8384d56` (CSV backend per point); native gate 269/269 and wincross pass. Nothing on screen was exercised (test 10 is the owner's). |
| 2E.7 | ε · Headless sweep and docs | [O] | MERGED (PR #129) | 2026-11-24 (Linux, `42c4701`): `--sweep FIELD,FROM,TO,N`, `--sweep-node`, `--dump-sweep-csv` (`sweep_cli.{hpp,cpp}`, strict parsing in `cli_options`, `HeadlessCommand::Sweep` before PlateE2e and Cycle) drive the window's `WindowAsyncController` sweep against a live `SolverThread` and write one SI `run_records` CSV through `runRecordsCsv`. Tests 8 and 9 pass in `cryostudio::sweep_plate_e0` and `cryostudio::sweep_cycle_demo1` (`sweep_e2e.cmake`): CSV byte-identical across two runs and 1 / 4 threads, every row equal at `%.17g` and by input hash to a plain run of the hand-edited design, failure, refusal and option arms, no sidecar; 6 negative controls fail them. Native battery 262/262 and wincross PASSED on `42c4701`. See the evidence log. |
| 2E.8 | ε · Fingerprint covers every run input ([F] ruling 44) | [O] | MERGED (PR #149) | 2026-11-24 (Linux, code `4546a69`): `submissionFingerprint` writes `solveFor` (plate) and `stationSolveFor` (loop) into the envelope only when set, so states without solve-for keep their hashes (three plate fixtures, demo1's cycle and a one-station loop pinned to pre-2E.8 values; the reviewer's probe reads the same forward hash `60638bf0e4ce8d83` and now three different ones); enabling solve-for, its source and its limit each move `currentPlateFingerprint`, off returns the first value, a forward history row reads stale while solve-for is on, and a solve-for export reads `inputs_current=false` after its limit, source or on/off changes; field table of `PlateSimInput`, `SystemSpec` and the envelope in the evidence (no further gap); `cancelPlateEdit` advances the revision explicitly; one ambient attach, `compileGraphForRun`; N3 open for the owner. Native gate 273/273, wincross PASSED. `app_state.cpp` changed: the web gate is for the [F] session on the merged tree. |
| 2F.1 | ζ · Issue extraction and shared constant | [O] | MERGED (PR #130) | 2026-11-24 (Linux, `e350ca1`): pure `secondaryLoopIssues(ui, SecondaryLoopContext)` in `plate_loop_config` returns section-tagged issues (Chiller, Pump, Lines) in the gate's order with every existing string byte for byte, plus the parser's line invariants; `AppState::secondaryLoopIssues()` builds the fromCycle context and `loopRunBlocker` returns the first issue; `kCoolantFreezeMarginK` in `coolant_table.hpp`, read by `secondary_loop.cpp`, message unchanged. Test 1 passes in `app::app_state` (16 rows on a meshed uniform-h plate, each invariant row dropped by save and reload, every other row's `lines` kept) and `app::secondary_loop_config` (pure rows per section); a negative control fails both. Test 10 regex 20/20; the six loop fixtures and the curve heat arm re-dump to the SHAs 2D.6 recorded, 1 = 4 threads. Native battery 260/260; wincross PASSED. `app_state.hpp` row in E18-F1. Review fix (`c50a046`): non-finite pump and sink numbers are Pump and Chiller issues after the gate's checks, with pure and save-and-reload rows; SHAs re-dumped equal; native 260/260, wincross PASSED on `c50a046`. See the evidence log. |
| 2F.2 | ζ · Panel model | [O] | MERGED (PR #137) | 2026-11-24 (Linux, `359a6ac`, review fixes `c273c4a`): `loop_panel_model` gains the pure `enableChillerLoop`/`disableChillerLoop` transitions (caller-owned sink stash), `loopCoolantOptions()` with an explicit spec on every row, `loopCoolantLabel` (legacy inlet name), the four section views, the Apply button view, every string, and setters that are user mutators (one mark, one write, one revision; a value the reload would drop is refused). Tests 2, 5, 6 and the setters' one-undo-step rule pass in `cryostudio::loop_panel_model`; test 3 toggle cases in `app::app_state`. Native 263/263; wincross PASSED. No [F] header changed. See the evidence log. |
| 2F.3 | ζ · Authoring renderer | [O] | MERGED (PR #140) | 2026-11-24 (Linux, `bcf0589`): `loop_panel.cpp` draws the chiller toggle and the Fluid, Pump, Lines and Chiller sections (one function each), hides the refrigerant inlet fields, relabels the pressure and prints the notes, all from `presentLoopChillerCard`; new model pieces `resolveLoopFieldBlur`, `loopPumpKindAt`/`loopSinkKindAt`, `recordLoopCommit`/`visibleLoopCardMessage`; `PlateLabUiState` gains `chillerSinkStash` and `loopCardMessage`; ctest case `rendererSupport` (blur-commit = one undo step, unchanged/refused = none); native 266/266 and wincross pass; nothing seen on screen (test 12 is the owner's) |
| 2F.4 | ζ · Custom-fluid editor | [O] | MERGED (PR #141) | 2026-11-24 (Linux, `d4b8bf6`): new pure `coolant_fluid_editor_model` (draft kept until T0/rho0/cp0/k0/mu0 are set, verdict by `buildCustomCoolantTable` over [anchor, anchor + 10 K] plus `customCoolantCeiling` and a reload round-trip, `commitCustomFluid` refuses any failing draft: ruling 38); the Fluid section's "Custom…" row opens the editor in `loop_panel.cpp`; `PlateLabUiState::customFluidDraft` (default closed, pinned); channels Custom hint points to the Loop card. Test 7 passes in the new `cryostudio::coolant_fluid_editor_model` (CoolProp-free; negative control fails it); native 267/267, wincross PASSED; test 10 regex 21/21; no engine file, no [F] header; nothing seen on screen. See the evidence log. |
| 2F.5 | ζ · Property preview | [O] | MERGED (PR #142) | 2026-11-24 (Linux, `4d1a34d`): `previewCoolant` beside `preparePlateLoopRun` (the prep's builder, floor and span: knot 0, freezeT, ceiling, COOLANT_* rows); a coalescing ticketed preview mailbox (`submitCoolantPreview`/`takeCoolantPreview`/`discardCoolantPreview`; error preview without CoolProp; never sets `busy()`, no claim); CoolProp-free UI-thread route for library and custom fluids; `PlateLabUiState::coolantPreview`, per-frame poll in `window_app.cpp`, Fluid-section display; `resetLoopUiOnDocumentReplace` in the `afterDocumentReplaced` hook. Test 8 passes in the new `cryostudio::coolant_preview` (bit-equal to the prep's knot 0, 255 K and 0.9 refusals, replay hash equal), test 4 in `cryostudio::plate_lab_view_model`; negative controls fail both. Review fix `8c9d0b1` (fromCycle advisory no longer claims Run refuses). Native 268/268, wincross PASSED, test 10 regex 22/22; no engine file, no [F] header; nothing seen on screen. See the evidence log. |
| 2F.6 | ζ · Results, plot and Apply | [O] | MERGED (PR #143) | 2026-11-24 (Linux, `2ba1e43`): `presentLoopSecondaryResults` (D-E15-13 rows, stacked supply line / plates / return line ΔP bar, curve rows IFF `pumpCurveDP`, sampled pump-curve plot), `fmtLoopDeltaP` (2D.7 Pa/kPa rule), `presentEvaporatorApplyStatus`; renderer draws them and switches the buttons; Evaporator Apply taken in `window_app.cpp` with `evaporatorApplyStatus` (reset on replace); Builder note names the button and keeps the flag. Tests 9 (`cryostudio::loop_panel_model`), 3 Apply case (`app::app_state`), builder-note pins; native 268/268, wincross PASSED. |
| 2F.7 | ζ · Web note (separate PR) | [S] | STRUCK (web frozen, [F] ruling 46) | Not built. |
| 2F.8 | ζ · Docs, review, walkthrough | [O] | MERGED (PR #147) | 2026-11-24 (Linux, code `d733105`; round 2 fixed the E15 status paragraph, README wrap and a link-contract comment): ruling 43's findings fixed with tests (Reynolds row reads the engine's `laminar` flags, `kLineLaminarReynolds` deleted; a non-finite blur is Invalid; one `kEditCoolantLabel`; `loopFieldShownText` owns the shown text; four comments); E15 M5 rows, deviations and the test 12 script (NOT RUN, headless CLI values labelled) in the E15 status record; PLAN-v2 amendment (E15 adopted), E15 kickoff status line, SCOPE-STATUS, README. Test 10: regex 22/22, `solver_thread` passes, the six loop SHAs and the heat arm equal 2D.6's at 1 and 4 threads. Native 273/273, wincross PASSED. No [F] header, no engine file, nothing under `src/`, `validation/`, `scripts/`, and `plate_panel_model.cpp` unchanged. See the evidence log. |
| 2F.9 | ζ · The coolant preview test no longer depends on thread timing ([F] ruling 48) | [S] | MERGED (PR #160) | The case waits until the worker has published the plate run's token with a job phase before it submits the second preview; test-only change, no product change. 2026-11-24 (Linux aarch64, code `d4b1eae2`): 600 runs under three load profiles on each side, 0 failures before and 0 after (the race did not reproduce here; the evidence entry below gives the argument from the worker's code); native 273/273, wincross passed |
| V1 | Validation · Reference case: sheet, STL and test matrix | Owner | NOT STARTED | 2026-11-24: the agent check the step line asks for is done. Every dimension of the sheet equals the generator's default parallel plate, and the heater equals the die New cold plate adds. The step itself is the owner's and stays open. See the evidence log. |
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

  Amendment, 2026-11-24 (E17 step 1D.9, E17 ruling 52 and E18 ruling 50; appended, the bullet
  above records what 2A.3 built). `cold-plate-parallel` no longer takes the Adaptive branch: it is
  created Uniform at 0.5 mm with no adaptive policy, like the serpentine pattern, and with its own
  notice, which states that its peak was measured about 0.15 K below a run at 0.25 mm, that a
  Uniform run has no Resolution check, and that Adaptive did not reach its 0.2 K target on this
  plate within the default budgets. Measured with the built code: Uniform 0.5 mm gives a plate
  peak of 343.9321 K in 2.4 s with 312,320 solid voxels; Uniform 0.25 mm gives 344.0754 K; the
  former Adaptive default (minimum cell 0.5 mm) gives 343.1833 K in 109 s and ends on the request
  budget (`E16_RESOURCE_LIMIT`). Spec 2A test 1 is unchanged: the generated parallel plate still
  prepares under Adaptive (`plate::cold_plate_generator`), and the user can still choose Adaptive
  in Plate Lab.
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

### 2E.5 — 2026-11-24

Branch `agent/e18/2e.5-sweep-runner` on this Linux aarch64 machine, created from 2E.1's last
commit `2e1de42` (the 2E.1 work is on this lane; 2E.2 to 2E.4 are not built). No pull request yet:
the orchestrator opens it after review.

**Change-table rows that belong to this step** (written before any code was edited). Spec 2E
lists its changes by file; step 5 owns these rows of its table, in part where a row is shared:

- `native/apps/cryostudio/sweep_runner.hpp` (add): SweepPlan, SweepField, applicability rules,
  patch functions, state machine.
- `native/apps/cryostudio/sweep_runner.cpp` (add): the implementation.
- `native/apps/cryostudio/tests/sweep_runner_test.cpp` (add): acceptance test 5, patch
  equivalence, applicability and spacing (`cryostudio::sweep_runner`).
- `native/apps/cryostudio/window_async_controller.hpp` (modify): the sweep-owned tokens. Its
  `effects.recordedRuns` half is 2E.3's.
- `native/apps/cryostudio/window_async_controller.cpp` (modify): sweep-point admission through
  1C's `admitWithFingerprint`, ledger reads through `runLedgerEntry` and removal through
  `releaseLedgerEntry`, sweep routing and the token-missing intercepts. Record emission and
  pointer-based acceptance are 2E.3's.
- `native/apps/cryostudio/tests/window_async_controller_test.cpp` (modify): the sweep-point
  admission and sweep routing cases of acceptance test 6. The recording cases are 2E.3's.
- `native/apps/cryostudio/CMakeLists.txt` (modify): `sweep_runner.cpp` in the app sources and the
  controller test, and the `sweep_runner` test binary. The other two test binaries and the e2e
  registrations are 2E.2's, 2E.3's and 2E.7's.

Not this step: `window_app.cpp` (the Sweep window and its menu item are 2E.6, the
`run_history_session` hooks 2E.3), the `--sweep` CLI and its ctests (2E.7), run history (2E.3,
2E.4), the `app_state.hpp` accessors and `run_fingerprint` (2E.2).

Code commit `f4e721f`. The commit after it is docs-only (this entry and the ledger row).

**What 1C provides, and how this step uses it.** Read from the 1C.1 entry in
[e17-document-workflow-status.md](e17-document-workflow-status.md) and checked against the code:
`WindowAsyncController::admitWithFingerprint(token, kind, fingerprint)` adds a sweep-owned pending
entry and refuses a token already pending; `runLedgerEntry(token)` reads any pending entry;
`releaseLedgerEntry(token)` removes it; `advance()` never binds or drops a sweep entry; the field
overload `submissionFingerprint(input, coupledCycleSpec, commandedChargeKg, coolantFluid)` and
`submissionFingerprint(CycleRunRequest)` (the token is not hashed). Sweep tokens come from
`startEngineJob` on `app.engineCoordinator`, the counter every AppState admission uses, so a sweep
token is never minted again for a user run (the collision 1C's review guarded against cannot
arise).

**Is anything from 2E.2 or 2E.3 missing?** One thing, worked around without building it. The spec
has plate sweeps snapshot `AppState::plateRunInputs()`, which is 2E.2's [F] work item and does not
exist on this lane or on the integration branch. The sweep needs only the input and
`coolantFluid` from it: `coupledCycleSpec` and `commandedChargeKg` are always absent because a
From-cycle flooded pool (the coupled case) is refused. So `plateSweepBase` takes `plateInput()`
(public and const) and copies beginRunPlate's three-line coolantFluid rule (the authored coolant on
a single-phase channels run only). The test compares the snapshot with what `beginRunPlate`
returns on an identical state, field by field, on E0, E1 Manual two-phase, E1 single-phase on
`INCOMP::MEG-30%` and E1 supercritical. When 2E.2 lands, `plateSweepBase` should call
`plateRunInputs()` and the copy goes. Cycle sweeps need nothing from 2E.2: the spec has each point
run `compileGraph(copy, edges)` plus ambient. Nothing from 2E.3 is needed: the sweep keeps its own
points (fingerprint, record, error), and `sweepPointRecord` builds a point's RunRecord for 2E.3
and 2E.6 to emit.

**Names chosen** (the spec gives `SweepPlan`, `SweepField`, `SweepRunner`, `admitWithFingerprint`,
`runLedgerEntry`, `releaseLedgerEntry`; the rest are this step's):

- `SweepField {HeatLoad, ChannelMdot, InletT, CoolantT, HCoolant, CondenserInletT,
  EvaporatorInletT, CompressorSpeed, ColdPlateQ}`, `SweepTarget {Plate, Cycle}`,
  `sweepFieldName` (`heatLoad`, `channelMdot`, `inletT`, `coolantT`, `hCoolant`,
  `condenserInletT`, `evaporatorInletT`, `compressorSpeed`, `coldPlateQ`; spec 2E's tests use
  `heatLoad` and `condenserInletT`), `sweepFieldFromName`, `sweepFieldUnit` (the SI unit for
  `runRecordsCsv`'s `sweepValueUnit`: `W`, `kg/s`, `K`, `W/m2K`, `rev/s`).
- `SweepPlan {field, from, to, points, nodeId}`, `kSweepMinPoints` 2, `kSweepMaxPoints` 50,
  `sweepPlanError`, `sweepPointValues(from, to, points)`.
- `PlateSweepBase {input, coolantFluid, baseTotalPower}`, `plateSweepBase`, `plateSweepRefusal`,
  `patchPlateInput`; `CycleSweepBase {nodes, edges, ambient}`, `cycleSweepBase`,
  `cycleSweepRefusal`, `patchCycleSpec`.
- `SweepRunner::create(app, plan, refusal)`, `SweepPoint {value, status, token, fingerprint,
  record, error}` (review round 1; it held `plateResult` and `cycleResult` before), `SweepPointStatus {Pending, Running, Done, Failed,
  Cancelled}`, `SweepState {Running, Finished, Cancelled, Stopped}`, `progressText()` ("point k of
  N"), `noEffect()`, `sweepEngineBusyText`, `sweepPointRecord(sweep, k, meta, sweepId)`.
- Controller: `beginSweep(app, plan, beforeCompile)` returning `WindowSweepBegin {refusal,
  effects}`, `cancelSweep(app)` returning the plate token for `SolverThread::requestPlateCancel`,
  `sweep()`, `sweepOwnsToken(token)`, and `WindowAsyncEffects::sweepPointsSettled` (indices of the
  points settled in that call, for 2E.3's recording and 2E.6's table).

**Choices where the spec is silent** (recorded for the reviewer):

- Heat load. The swept value is the total power; every rect and source-body power is multiplied by
  `value / base`, where the base is rects plus bodies. A body's heat regions are scaled with it,
  because regions partition the body's power: scaling the body alone would move power between the
  regions and the unclaimed cells, or leave the regions above the body total. At the base total
  the factor is exactly 1, so that point's input is the authored one byte for byte (the 200 W row
  of test 8 relies on it).
- Plan domain: every value finite; `channelMdot`, the temperatures and `compressorSpeed` strictly
  above 0 (with `channelMdot` at 0 `effectiveChannelSpec` drops the channels, so a patch could not
  equal the manual edit); `heatLoad`, `hCoolant` and `coldPlateQ` not negative. A cycle field
  needs a node id.
- Applicability is decided once, at start, from the app: no plate input (the import reason or
  "Load a plate mesh"), solve-for, and a flooded pool with the From-cycle source (whether or not
  the loop has solved) refuse every plate field. `channelMdot` needs channels in the run and is
  refused for two-phase From-cycle; `inletT` needs single-phase or supercritical; `coolantT` and
  `hCoolant` are refused with channels, a pool or a bath; `heatLoad` is refused at a 0 W base.
  Cycle fields: the node must exist and be of the field's kind, a cold plate must not be linked,
  and the graph must compile. Loop and transient runs are not offered at all: the sweep only runs
  the plain plate path (`submitPlateAuto` through `submitPlateSubmission`) or the cycle path.
- A point whose patched graph does not compile becomes an error row without a claim, and the
  sweep goes on to the next point.
- Cancel releases the running point's claim and ledger entry at once for both kinds, marks the
  point Cancelled (not kept) and retires its token; when the late completion arrives it is
  discarded before any AppState call. For a cycle point the worker cannot stop, so the sweep stops
  at that point and its result is dropped. That makes Cancel and the document-replace cancel of
  2E.3 the same operation, which test 7 needs ("no point reaches the new history"). The retired
  list holds 16 tokens.
- A token-missing event while a sweep point owns the coordinator (plate, loop or cycle mailbox)
  raises the existing notice, makes the point an error row, releases it, and stops the sweep with
  "Stopped: <message>; k of N points kept". Running on past a lost point would hide a worker
  fault.
- "k of N points kept" counts Done and Failed points (the rows the table keeps).
- A refused admission burns the token it drew (the claim is taken and released), so a later user
  run never mints a token that a stale ledger entry holds.
- A sweep point asks the worker for no saturation domes (`domesWanted` empty), and a sweep point's
  cycle completion consults no navigation policy, so the view never changes.
- `noEffect()` is true when at least two points completed with ok results whose metrics
  (`recordFromPlate` / `recordFromCycle`) are bitwise identical.

**Not changed:** `window_app.cpp`. The shell already submits `effects.plateSubmission` and
`effects.cycleSubmission` through `submitPlateSubmission` and `submitCycle`, so a sweep point
needs no shell line; 2E.6 calls `beginSweep` and `cancelSweep` and passes `WindowSweepBegin::effects`
to `applyWindowAsyncEffects`. No [F]-owned header changes, so no E18-F1 row.

**Commands and output relied on.**

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`,
  `ninja -C native/build/dev-linux-gcc -j 8` (no warning or error), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(sweep_runner|window_async_controller)' --output-on-failure`:
  `100% tests passed, 0 tests failed out of 2`. The binary prints
  `sweep_runner: all 385 checks passed` (the review counted 386 on the same test file; 391 after
  review round 1, see below).
- Test 5 in `sweep_runner_test.cpp`, every comparison a byte comparison of
  `canonicalPlateInputJson(…, MeshEncoding::Full)` or `nlohmann::json(SystemSpec)` dumps:
  `heatLoad` 100 to 300 W in 5 on `plate-e0-sample-200w` against `applyLoadSources`, and on E0
  with a 50 W source body holding a 20 W region against `applySourceBodies` plus
  `applyLoadSources`; `coolantT` against Manual tcoolant, on E0 and on a From-cycle Tcoolant
  state with a solved loop; `hCoolant` against `plate.hCoolant`; `channelMdot` against
  `mdotManual` on `plate-e1-sample-r134a` (Manual two-phase), single-phase `INCOMP::MEG-30%` and
  supercritical; `inletT` against `inletTemperature` on the last two. Cycle, against
  `updateNodeData` plus `beginRunCycle` on `demo1-r290-chiller`: `condenserInletT` 288.15 to
  308.15 K on `demo1-cond`, `compressorSpeed`, `coldPlateQ` (unlinked `demo1-plate`), and
  `evaporatorInletT` on demo1 with its cold plate replaced by an evaporator (no shipped fixture
  has one). Refused: `hCoolant` on E1, `channelMdot` on From-cycle two-phase, solve-for, a
  From-cycle flooded pool, a linked cold-plate Q (`demo2-cascade`), a 0 W base, a node of the
  wrong kind, a missing node, a graph that does not compile. Spacing: 100 to 300 in 5 gives
  100, 150, 200, 250, 300 with the last bit-equal to 300; 273.15 to 0.001 in 7, where the formula
  alone gives `0.0009999999999763531`, ends on 0.001 exactly.
- Test 6, sweep cases, in `window_async_controller_test.cpp` (the 16 existing cases unedited; a
  `check(bool, const std::string&)` overload was added beside the existing one): three heat-load
  points with completions on a state holding a published plate result and a cycle result. After
  every `advance()` the published state (plate.result, lastCompletedResult, cycleResult, both
  revisions, plate.running, progress, cycleStale, compileErrors, plateBackendJob, the view) is
  unchanged, `engineCoordinator.active` is set until the last point, each entry is sweep-owned with
  1C's fingerprint of the submitted input, which equals the patched snapshot, the 400 W point (the
  base load) hashes as the user run, each released entry is gone and none was bound. Then a
  token-missing event during a point (notice raised, no error result published, point an error
  row, sweep stopped, nothing claimed), a normal plate run, a current failure, an obsolete
  completion, a cycle run and a staged DemoPlate run, each as before. Cancel at the start, in the
  middle (point 3 of 4) and at the last point: the plate token is returned, the claim and entry
  go at once, the settled points stay, a user run is admitted, the late completion publishes
  nothing and the user run then publishes. Refused admission at the start ("Engine busy; 0 of 3
  points kept"), in the middle by a taken ledger token ("Engine busy; 1 of 3 points kept") and by
  an engine failure, a second sweep while one runs, an invalid plan. A cycle sweep: Workshop flush
  once, entries hash the point's SystemSpec, the view and cycleResult unchanged, no
  navigation-policy notice, token-missing and cancel as for the plate.
- Negative controls, each a scratch edit rebuilt and run, then restored (`cmp` equal to the
  committed file, both tests pass again): routing disabled (`FAIL: sweep: a point's completion is
  not a plate publication`); the plate completion keeps its ledger entry (`FAIL: sweep: after the
  sweep no sweep token is in the ledger`); the next point not admitted in the same call (`FAIL:
  sweep: the coordinator is claimed after every advance() until the last point`); token-missing
  calls `failRunPlate` (`FAIL: sweep: token-missing on a point calls no failRunPlate`); cancel keeps
  the claim and entry (`FAIL: cancel at the start: the claim is released at once`); a refused
  admission keeps the claim (`FAIL: refused mid-sweep: the claim is released`); the snapshot
  without the coolantFluid rule (`FAIL: E1 single-phase MEG snapshot: snapshot coolantFluid equals
  the request's`); regions not scaled (`FAIL: E0 + body heatLoad 100.000000`); ambient not attached
  (`FAIL: demo1-r290-chiller.json condenserInletT 288.150000`); the last point not set to `to`
  (`FAIL: first point is 'from', last is 'to' exactly (273.15 to 0.001 in 7)`); the `channelMdot`
  patch dropped; the evaporator patch dropped. A first spacing case (0.1 to 0.7) did not catch the
  last-point control, because the formula lands on 0.7 there; it was replaced by the 273.15 to
  0.001 case.
- Clock-free and random-free: `grep -nE 'chrono|rand\(|random|time\(|system_clock'` over
  `sweep_runner.{hpp,cpp}` and `window_async_controller.cpp` matches only the two comments that say
  the module has none.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` on `f4e721f`:
  `native build OK`, `100% tests passed, 0 tests failed out of 257`,
  `Total Test time (real) =  69.19 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-061657.log`; `cryostudio::window_async_controller ... Passed 0.01 sec`,
  `cryostudio::sweep_runner ... Passed 0.02 sec`). No existing test, golden, fixture or dump
  changed.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` on `f4e721f`:
  `wincross compile check PASSED` (log `wincross-20261124-061815.log`; it compiles
  `sweep_runner.cpp` into `cryostudio`, the controller test and the sweep_runner test). Nothing was
  executed on Windows.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed). Not verified here: a sweep against a live `SolverThread` (the tests drive `advance()`
with completions, as the existing controller tests do; the shell seams are 2E.6's and the real
solves are 2E.7's headless tests); whether an Adaptive plate point through `submitPlateAuto`
without `plateBackendJob` behaves like a normal Run (read from the code: a normal Run takes the
same `submitPlateAuto` path and `plateBackendJob` is display state only, so Adaptive is not
refused); the sweep window, the `--sweep` CLI and recording.

Carried to whichever of 2E.2 and 2E.5 lands second (review round 1): switch `plateSweepBase` to
`plateRunInputs()` and delete the copied coolantFluid rule at `sweep_runner.cpp` (the block under
"Until spec 2E's const AppState::plateRunInputs() (step 2E.2) exists"), so spec 2E's routing
rules exist once. Merge checklist for 2E.5: if 2E.2 has merged first, make this switch on 2E.5's
branch before it merges; if 2E.5 merges first, 2E.2's implementer makes it. Carried to 2E.3: record sweep points from `effects.sweepPointsSettled`
with `sweepPointRecord`, and call `cancelSweep` from the `beforeDocumentReplace` handler. Carried
to 2E.6: pass `WindowSweepBegin::effects` to `applyWindowAsyncEffects`, call
`SolverThread::requestPlateCancel` with the token `cancelSweep` returns, and show `stopReason()`.
Carried to 2E.7: the CLI parses field names with `sweepFieldFromName` and runs points through
`SweepRunner::create` and `plateInputFor` / `cycleSpecFor`.
Carried to 2E.6 (review round 1): word Cancel so that it is clear the running cycle point is
not kept (its result is dropped although the worker finishes it).

**Review round 1 (2026-11-24), code commit `f66b9f4`.** The review approved `17bbad1` with two
should-fix findings and four notes.

- Should fix, memory: every `SweepPoint` kept its full `PlateSimResult` (with the nx·ny·nz
  temperature field `T`) or `SystemResult` until the next sweep, so a 50-point sweep on a large
  plate held about 1 GB. Fixed: `completePlate` / `completeCycle` build the point's RunRecord at
  completion (`recordFromPlate` / `recordFromCycle`, `inputFp` = the ledger fingerprint,
  `engineStamp` = 1C's `engineStamp(result)` from `export_stamp`) and drop the result.
  `SweepPoint::record` replaces `plateResult` and `cycleResult`. `sweepPointRecord` copies that
  record and fills `id`, `label`, `createdUtc` and `backend` from `meta`; `meta.engineStamp` is
  now used only for a Failed point, which has no result. `noEffect()` compares the stored metrics
  and no longer rebuilds records. `export_stamp.cpp` and `build_info.cpp` join the
  `sweep_runner` and `window_async_controller` test binaries (the `cryostudio` target already
  compiles both). The step's own sweep checks that read `points()[k].plateResult` and
  `points()[1].cycleResult` now read `points()[k].record` (Tmax and netCapacity, kind,
  `inputFp`); no pre-existing controller case changed. New checks in `sweep_runner_test.cpp`: a
  Done point's record takes id, label, createdUtc and backend from `meta` and carries
  `engineStamp(result)`, not `meta`'s; it holds `recordFromPlate`'s key results; it is unchanged
  after the caller's last reference to the result is dropped; a Failed point has no record and
  its row takes `meta`'s stamp.
- Should fix, carry-forward: the switch to `plateRunInputs()` was assigned to 2E.2, which may land
  first. Fixed above: whichever of 2E.2 and 2E.5 lands second makes it, with a 2E.5 merge
  checklist line.
- Note, check count: the binary printed 386 for the review, not the 385 written down. The count
  is now 391 and is written from this round's run.
- Note, lost token: `loseSweepPoint` now retires the lost token, so a late real completion of that
  point is discarded by the sweep router like a cancelled one. New check: after a plate
  token-missing event, the lost point's late completion publishes nothing, raises no notice,
  settles no point and claims nothing. Negative control: with the retire line removed the check
  still passes, because AppState's finish guard also drops a token it does not own; the change is
  defence in depth and the check pins the outcome, not the path. A loop-mailbox token-missing
  event still stops a running plate sweep (the spec's wording, kept).
- Note, cycle cancel: kept as built. Cancel releases the claim at once, so the coordinator reads
  idle while the worker finishes a cancelled cycle point; a user run submitted then queues behind
  it on the worker, and spec 2F's preview would read the coordinator as idle in that window. This
  matches how plate cancel already behaves. Recorded here for the owner; 2E.6 words Cancel
  accordingly (carried above).
- Note, heat regions: kept as built (regions scale with their body; see "Choices where the spec
  is silent"). For the owner to confirm, as a ruling-9 provisional decision, so that 2E.7 and the
  manual walkthrough agree.

Commands and output, on `f66b9f4`:

- `ninja -C native/build/dev-linux-gcc -j 8` (after the cmake re-run for the two new sources in
  the test targets), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(sweep_runner|window_async_controller)$' -V`:
  `sweep_runner: all 391 checks passed`, `100% tests passed, 0 tests failed out of 2`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native`:
  `native build OK`, `100% tests passed, 0 tests failed out of 257`,
  `Total Test time (real) =  57.24 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-062919.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2`:
  `wincross compile check PASSED` (log `wincross-20261124-063021.log`).
- Still no [F]-owned header, `window_app.cpp`, existing test, golden, fixture or dump changed. The
  commit after `f66b9f4` is docs-only.

### Wave 9 merge on Linux aarch64 (2026-11-24)

2A.1, 2A.2, 2A.3 and 2E.5 merged into `agent/e17-e18-integration` with 1B.4 and 1B.5 of E17. On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 260` (log `native-ctest-20261124-065728.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run: no file under `src/`, `validation/`, `scripts/` or the package files changed.

Two merges needed a hand resolution, both in a test list where each side had added one name: `native/libs/plate/CMakeLists.txt` (2A.1 beside 2D.1's `duct`) and `native/libs/app/CMakeLists.txt` (2A.3 beside 2E.1's `run_record`). Both sides' names are kept. The 2A.3 branch carries one commit from the [F] read, `20251ae`, which the review did not see; this gate run covers it.

Not merged: 2D.2 to 2D.5 are approved and held on their lane ([F] ruling 26); 2D.6 resumed under ruling 34.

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

Correction, 2026-11-24 (2D.8, E18 [F] ruling 44, phase-2 review note N3): item 1 above gives the
Waterblock channel's Reynolds number as 348. The march's is about 990:
`Re = \frac{G_c D_h}{\mu} = \frac{192.9 \times 4.37 \times 10^{-3}}{8.5 \times 10^{-4}} \approx 990`, with
`G_c = 192.9` kg/(m² s) as item 1 states, the dumped `D_h` 4.37 mm and `\mu` about
`8.5 \times 10^{-4}` Pa s for water at 300 K; with Re 990, `\alpha = 0.64` and `fRe_D = 59.2` the
friction formula gives about 32 Pa, consistent with the 30.65 Pa reported, where Re 348 would give
about 64 Pa. (The review placed this sentence in the 2D.6 entry; it is in this one.)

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
- `\dot{m} = 2` g/s, `G = 500`, `Re = 1000`: `C = 1.302 \left(\frac{56.9184}{64}\right)^{1/3} (D_h Re Pr)^{1/3} = 3.01292` `m^{1/3}`;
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

Correction, 2026-11-24 (2D.7, E18 [F] ruling 37(b)): the two `-DEXPECT_ITER` lines this entry cites
as `CMakeLists.txt` `:1316` and `:1335` are `native/apps/cryostudio/CMakeLists.txt` `:1320` (`=3`)
and `:1342` (`=6`) at this step's commit `db0054b`, and `:1346` and `:1368` on the integration
branch after the 2D chain merge (`98eff2e`), read with `git show <commit>:native/apps/cryostudio/CMakeLists.txt | grep -n EXPECT_ITER`.

### 2D chain merge on Linux aarch64 (2026-11-24)

2D.2, 2D.3, 2D.4, 2D.5 with 2C.6, and 2D.6 merged into `agent/e17-e18-integration` together ([F] rulings 26 and 37). On the combined tree, which also holds wave 9's steps:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 260` (log `native-ctest-20261124-070718.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run. The one change under `validation/` is the new native golden `validation/golden/expected/native-sp/plate-sp-waterblock.json`, and no web check reads that folder (ruling 37 lists what was checked).

The union merge of this file kept two copies of five evidence sections and of the 2C.5b row, because the chain's lane had merged the integration branch once before. Each second copy was compared with the first, was identical, and was removed (`7dc3d45`).

Native single-phase results change with this merge: the engine version is `e7-sp-native-1.0.0`, and the web engine stays at `e7-sp-0.3.0`.

### V1 — agent check of the sheet against the generator (2026-11-24)

The V1 step line asks that, once 2A.1 exists, an agent checks every dimension of the reference-case sheet (`docs/specs/plan/reference-case-ansys-twin.md`) against the generator's default parallel plate. Done on the integration branch at `fb6844e`, by reading `defaultColdPlateSpec` and `generateColdPlate` in `native/libs/plate/src/cold_plate_generator.cpp`, `deriveColdPlate`'s formulas, the check "default derived: pitch 6, floor 3, side wall 7, length 70, min feature 2 mm" in `cold_plate_generator_test.cpp` (it passes in the battery), and `AppState::createColdPlate` in `native/libs/app/src/app_state.cpp`. No solve was run.

| Sheet | Generator default | Same |
| --- | --- | --- |
| Length along x, 80 mm | `lengthX = 0.08` | yes |
| Width along y, 60 mm | `widthY = 0.06` | yes |
| Height along z, 10 mm | `heightZ = 0.01` | yes |
| 8 straight channels along x, closed, no manifolds | `channelCount = 8`; Parallel emits 8 separate rectangles and no header | yes |
| Channel width 4 mm, depth 4 mm | `channelWidth = 0.004`, `channelDepth = 0.004` | yes |
| Fin 2 mm, pitch 6 mm | `finThickness = 0.002`; pitch is width plus fin, 6 mm | yes |
| Cover 3 mm, floor 3 mm | `coverThickness = 0.003`; floor is height less depth less cover, 3 mm | yes |
| Side wall 7 mm | derived: (60 less 8 x 4 less 7 x 2) / 2, 7 mm | yes |
| End wall 5 mm, channel length 70 mm | `endWall = 0.005`; length is 80 less 2 x 5, 70 mm | yes |
| Origin at a bottom corner; channels at x 5 to 75 mm, z 3 to 7 mm, channel k at y from 7 + 6(k - 1) mm | origin at the bounding-box minimum; cavity from `endWall` to `lengthX - endWall`, from the floor to floor plus depth, first channel at the side wall | yes |
| Heater 20 x 20 mm, centred, x 30 to 50 mm and y 20 to 40 mm, 200 W (TW-R02) | New cold plate's die: 20 x 20 mm at ((80 - 20) / 2, (60 - 20) / 2) mm, 200 W | yes |
| Water in at 300 K, 0.020 kg/s (TW-R02), 2 bar | New cold plate seeds 300 K, 0.02 kg/s, `2 \times 10^{5}` Pa, single-phase Water | yes |
| Copper, 390 W/m K | default `PlateMaterial{"Copper", 390}` | yes |
| Inlet at x = 5 mm, outlet at x = 75 mm | `inletEnd = XMin`; the outlet band is at the other end | yes |

So the sheet's open item "End wall" can be closed: 5 mm is the generator's default, and the item "Heater position" matches what the app builds.

Two points for the design file that V3 will run:

- New cold plate adds the centred 200 W die only when the design has no load. A fresh design keeps its default 30 x 30 mm, 400 W die at (15, 15) mm ([F] ruling 35(e)). The reference design must set the heater explicitly.
- The plate is symmetric in z (floor and cover both 3 mm), so the sheet's "bottom face" and the app's load face give the same problem.

Not checked: the STL, which V1 does not have yet. The generator can produce it; 2A.6 builds the headless path that writes and solves a generated plate. Not checked either: the Reynolds numbers and estimates in the sheet's run matrix against a solve, which is V3's work.

### 2E.7 — 2026-11-24

Branch `agent/e18/2e.7-headless-sweep` on this Linux aarch64 machine, created from
`agent/e17-e18-integration` at `b8a6c6a` (2E.1 and 2E.5 merged; 2E.2 to 2E.4 and 2E.6 not built).
No pull request: the orchestrator opens it after review. Code commit `42c4701`; the commit after it
is docs-only (this entry and the ledger row).

**Change-table rows that belong to this step** (spec 2E lists changes by file; step 7 owns these,
in part where a row is shared):

- `native/apps/cryostudio/cli_options.{hpp,cpp}` (modify): `SweepOption`, `Options::sweep`,
  `sweepNode`, `dumpSweepCsv`; parse `--sweep`, `--sweep-node`, `--dump-sweep-csv`.
- `native/apps/cryostudio/headless_dispatch.{hpp,cpp}` (modify): `HeadlessCommand::Sweep`, selected
  before PlateE2e and Cycle.
- `native/apps/cryostudio/headless_runner.cpp` (modify): dispatch to `runSweepCommand`.
- `native/apps/cryostudio/sweep_cli.{hpp,cpp}` (add): the headless entry point; SI CSV only.
- `native/apps/cryostudio/sweep_e2e.cmake` (add): the ctest driver, with the no-sidecar check.
- `native/apps/cryostudio/CMakeLists.txt` (modify): `sweep_cli.cpp` in the app and the two e2e
  registrations. The other test binaries in that row are 2E.2's and 2E.3's.
- `native/apps/cryostudio/tests/cli_options_test.cpp`, `tests/headless_dispatch_test.cpp`
  (modify): the new flags and the sweep precedence, as new blocks; no existing check edited.
- `native/apps/cryostudio/README.md` (modify): the three flags, `--export-time` on a sweep, and a
  "One-input sweep (headless)" section. The `.cryoruns` sidecar itself is documented with 2E.3,
  which builds it; this section says only that a headless sweep never reads or writes one.

Not this step and not changed: `window_app.cpp`, `main.cpp`, the Sweep window and its menu item
(2E.6), run history and its UI (2E.3, 2E.4), fingerprints and `app_state.hpp` (2E.2), `CLAUDE.md`
and `AGENTS.md`. No [F]-owned header changed, so no E18-F1 row. `docs/export-formats.md` is in
spec 2E's change table for the `run_records` section, but the file does not exist on the
integration branch (only `docs/specs/drafts/docs/export-formats.md`); it was not created here, and
the README links the draft.

**How the command runs.** `runSweepCommand` validates the options, opens the design with the
plate-e2e prologue (`loadHeadlessAppSource`, then `--plate-use-sample` or `--import-stl`), calls
`engineReady({})` and the window's `WindowAsyncController::beginSweep`, and then runs the window's
frame loop without a window: it drains the `SolverThread` plate-auto and cycle mailboxes into
`WindowAsyncEvents` (token-missing flags included, as `takeWindowAsyncEvents` does), calls
`advance()`, and submits the next point's `effects.plateSubmission` / `cycleSubmission` to the
same mailboxes `applyWindowAsyncEffects` uses. Each point is therefore claimed, fingerprinted,
admitted through `admitWithFingerprint`, solved on the worker, routed before any AppState call and
released exactly as in the window. Records come from `sweepPointRecord`; the CSV from
`runRecordsCsv(records, {}, stampLines(buildIdentityStamp() + exported_utc), RunCsvUnits::SI,
sweepFieldUnit(field))`, so every byte goes through 1C's `csv_format` (D-E17-4 SI headless,
D-E17-5 comma).

**Choices where the spec is silent** (recorded for the reviewer):

- No clock value and no machine path in the CSV: `exported_utc` is `unavailable` and `created_utc`
  is empty, unless `--export-time` is given, which is then written to both. `--export-time` is
  therefore accepted on a sweep line without `--export-dir` (the export-formats draft: "the
  `--export-time` value headless"). Row ids are `headless-<k>` (k from 1), `sweep_id` is
  `headless`, labels are `point k of N`, `backend` is the requested engine (`cpu` or `gpu`; empty
  for a cycle), never the device name.
- The `status` column is empty headless: a status compares a row with the live document, which a
  dump does not have. Each row carries its own `engine_version` and `input_hash`.
- `--sweep` requires `--open` and `--dump-sweep-csv`; `--sweep-node` and `--dump-sweep-csv` require
  `--sweep`; any flag that selects or extends another run (`--run-plate`, `--run-cycle`,
  `--export-dir`, `--load-demo`, ...) beside `--sweep` is a parse error naming that flag. The
  operand's shape (four parts, finite reals via `from_chars`, a non-negative integer N) is checked
  in `parseArgs`; the field name, N's range, the domain and `--sweep-node` against the field's
  target are checked by the command against sweep_runner's own rules, also before any file is
  read. All of these exit 2, as `parseError` does.
- Exit codes follow `--run-plate`: the CSV is written first, then 1 when any point failed, solved
  not ok or (plate) carries a Critical warning; the severity is read off the result in the poll
  adapter, before the controller keeps only the record. A sweep the design cannot run (for example
  `inletT` with no channels) is refused before any solve with exit 1 and no file. 125 when
  `--plate-backend gpu` finds no device (that backend is injected into the worker, as
  `--plate-async` does; CPU uses the window's preference path).
- Rows are the settled points (Done or Failed); a stopped sweep (refused admission or a lost
  token, neither of which can happen headless) keeps its settled rows and exits 1.
- Selection order: Sweep sits immediately before PlateE2e, after the dedicated gates and the
  transient march, as PlateE2e does; `parseArgs` refuses every such combination anyway.

**The two ctests** (`sweep_e2e.cmake`, CMake commands only):

- `cryostudio::sweep_plate_e0` (`cpu;app`): `--open plate-e0-sample-200w.design.json
  --plate-use-sample --sweep heatLoad,100,300,5 --dump-sweep-csv ...` at `CRYO_HOST_THREADS=1
  --cpu-threads 1`, at 4 and 4, and again at 1: exit 0, five `ok=1` point lines, each CSV removed
  before its run and required after it, the three files byte-identical. The CSV starts with the
  BOM and the stamp block (`table: run_records`, three `per-row` lines, `mesh: unavailable`,
  `exported_utc: unavailable`), has SI headers (`sweep_value_W`, `Tmax_K`, `TbaseAvg_K`,
  `Rjc_K_per_W`, `dT_coolant_K`, `totalPower_W`), no date-time text and none of the fixture, output
  or exe paths. Rows 100, 150, 200, 250, 300 W; Tmax rises strictly. For every row, the design with
  its one source's power set by hand to the row's own `sweep_value_W` text (the 200 W row: the
  fixture unedited) is solved with `--run-plate --dump-plate-json --export-dir`: Tmax, TbaseAvg,
  Rjc and totalPower in the CSV equal the dump's (each text normalized through CMake's JSON reader
  and writer at 17 significant digits, so equal text means the same double, and a one-ulp
  difference shows), and the row's `input_hash` equals the plain run's `plate_summary.csv` stamp.
  Arms: `--export-time` writes the time into `exported_utc` and every `created_utc` and changes
  nothing else; `hCoolant,5000,0,2` writes the file with row 2 `ok=false`, an error and blank
  metric cells, and exits 1; `inletT` on E0 is refused (exit 1, no file, "sweep: refused: ");
  `--run-plate` beside `--sweep`, N = 1, an unknown field, `--sweep-node` on a plate field and a
  missing `--dump-sweep-csv` exit 2, name the option, run no point and write no file; no
  `*.cryoruns` beside the fixture, the hand-edited copies or the outputs.
- `cryostudio::sweep_cycle_demo1` (`app;coolprop`, inside the CoolProp guard):
  `--open demo1-r290-chiller.json --sweep condenserInletT,288.15,308.15,5 --sweep-node demo1-cond`,
  the same three runs and byte comparison (the cycle solve has no thread-count dependence, and the
  files are byte-identical at 1 and 4 threads). Rows 288.15 to 308.15 K (each the double of its
  decimal literal); `netCapacity_W` differs between every pair of neighbours (spec test 9), and
  `systemCOP` falls strictly. For every row the design with `demo1-cond`'s `mediumInletT` set by
  hand (the 298.15 K row, the middle one: the fixture unedited, checked) is solved with
  `--run-cycle --dump-results-json --export-dir`: `netCapacity`, `systemCOP` and loop 0's `Wcomp`,
  `Pe`, `Pc`, `Te`, `Tc`, `dischargeT` and `massFlow` equal at 17 significant digits, and
  `input_hash` equals `cycle_summary.csv`'s. Arms: `condenserInletT,298.15,398.15,3` writes the
  file with row 3 `ok=false` (398.15 K is above R290's critical temperature; the solver reports
  NO_CONVERGENCE) and exits 1; `coldPlateQ` on the condenser is refused (exit 1, no file); a cycle
  field without `--sweep-node` and `--run-cycle` beside `--sweep` exit 2 naming the option; no
  sidecar.

**Commands and output relied on.**

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`,
  `ninja -C native/build/dev-linux-gcc -j 8` (no warning or error), then
  `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(cli_options|headless_dispatch|headless_dispatch_e2e|sweep_plate_e0|sweep_cycle_demo1|sweep_runner|window_async_controller)$' --output-on-failure`:
  `100% tests passed, 0 tests failed out of 7` (`sweep_plate_e0 ... Passed 1.68 sec`,
  `sweep_cycle_demo1 ... Passed 0.84 sec`).
- The plate sweep's CSV on this machine, row 3 (200 W): `Tmax_K` 261.86350730895975,
  `TbaseAvg_K` 260.04348661964991, `Rjc_K_per_W` 0.05021743309824956, input hash
  `fnv1a64:dd6c7aaf95a8d61b`; the plain `--run-plate --dump-plate-json` gives `"Tmax":
  261.86350730895975`. The cycle's middle row: `netCapacity_W` 1000.0000000243607, `systemCOP`
  2.6892125579383692, matching the plain `--run-cycle` dump; `netCapacity_W` moves by about
  `1.3 \times 10^{-9}` W per 5 K step, because demo1's 1000 W cold-plate load fixes the
  evaporator duty (spec 2E's "Not verified" asked whether it moves by more than solver noise: it
  does not; systemCOP is the response, 3.29 to 2.24).
- Negative controls, each a scratch edit rebuilt and run, then restored (`cmp` equal to the
  committed file, tests pass again): the heat-load factor times `1 + 2^{-52}` in `patchPlateInput`
  (`FAIL ... row 0 (100 W) TbaseAvg_K: sweep CSV 255.02174330973867 != plain`); ambient not
  attached in `patchCycleSpec` (`row 0 input_hash fnv1a64:baff15baff81c374 != the plain run's`:
  ambient is advisory in the solver, so only the hash catches it); no CSV when a point failed
  (both tests fail on the failure arm); a fixed date-time in `exported_utc` (both fail: "carries a
  clock value"); Sweep selected after Workshop instead of before PlateE2e
  (`cryostudio_headless_dispatch_test`: 3 FAILs); `--plate-coupled` dropped from the conflict list
  (`FAIL: --plate-coupled beside --sweep: got ''`).
- Manual check, not a ctest (the spec's two tests are E0 and the cycle): an E1 channel sweep
  through the worker's CoolProp prep, `--open plate-e1-sample-r134a.design.json --plate-use-sample
  --sweep channelMdot,0.004,0.006,3`, exit 0 in 3.7 s; its 0.005 kg/s row equals a plain
  `--run-plate` of the design with `mdotManual` 0.005 in Tmax, TbaseAvg, Rjc, totalPower and
  `channels.totalDP`, and in input hash (`fnv1a64:060722f6af8aca49`).
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native` on `42c4701`:
  `native build OK`, `100% tests passed, 0 tests failed out of 262`,
  `Total Test time (real) =  61.72 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-072000.log`; `cryostudio::sweep_plate_e0 ... Passed 2.68 sec`,
  `cryostudio::sweep_cycle_demo1 ... Passed 0.83 sec`, `cryostudio::cli_options ... Passed`,
  `cryostudio::headless_dispatch ... Passed`). No existing test, golden, fixture or dump changed.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2` on `42c4701`:
  `wincross compile check PASSED` (log `wincross-20261124-072109.log`; it compiles
  `sweep_cli.cpp` into `cryostudio.exe` and the extended option and dispatch tests). Nothing was
  executed on Windows.

Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
changed).

**Per-environment pins (E18 [F] ruling 8), for the Windows session.** Every numeric comparison is
between a sweep row and a plain run made in the same test, so none is an absolute pin. Three
outcomes were first seen here and are confirmed by
`ctest --test-dir native\build\dev-w64devkit-full -R "cryostudio::sweep_(plate_e0|cycle_demo1)" --output-on-failure`:
the CSV is byte-identical between 1 and 4 threads (plate and cycle); demo1's `netCapacity_W`
differs between neighbouring rows although the steps are about `10^{-9}` W; the 398.15 K
condenser point solves not ok.

**Not verified here:** a sweep with `--plate-backend gpu` (no `gpu`-labelled sweep test; the
injection copies `--plate-async`); an Adaptive plate or an `--import-stl` sweep through the CLI;
the `_WIN32` side of the parser with the new flags (compile-checked only); the tests on the owner's
Windows build; cancel against a live worker (the CLI never cancels; 2E.6 wires Cancel); the E1
channel sweep beyond the one manual comparison above.

### 2F.1 — 2026-11-24

Branch `agent/e18/2f.1-loop-issues` from `agent/e17-e18-integration` at `49784c8`. Code commit
`e350ca1`. Linux aarch64, GCC 13.3, preset `dev-linux-gcc`.

**What changed.** `native/libs/app/include/cryo/app/plate_loop_config.hpp` declares `LoopSection`
(`Fluid`, `Pump`, `Lines`, `Chiller`), `LoopIssue {section, text}`, `SecondaryLoopContext
{cycleSolved, graphCompiles, thermalEvaporator}` and `secondaryLoopIssues(ui, ctx)`;
`plate_loop_config.cpp` implements it with the admission code moved out of
`AppState::loopRunBlocker` and each string unchanged. The gate returned at the first failing check;
the function lists every independent failing check in the same order, and skips a check whose
precondition failed (the evaporator-UA "needs UA and Tsat" check, and the fromCycle chain of
solved cycle, compiling graph and thermal absorber), so its first entry is the string the gate
gave for every input. The parser invariants follow the shipped ambient-UA check, per line
(supply, then return): length finite and at least 0, inner diameter finite and above 0, bend count
finite and at least 0, the optional numbers finite, and `uaAmbient` only with `tAmbient`. Each
mirrors a drop rule of `parseSecondaryLineSpec`; the writer emits a non-finite number as `null`,
which the parser refuses, so finiteness belongs to each rule. `AppState::secondaryLoopIssues()`
(the one `app_state.hpp` addition, row in E18-F1) compiles the graph only for a fromCycle sink with
a solved cycle (the old gate also skipped the compile after an inlet-source or phase refusal; the
compile is cached). `loopRunBlocker`'s secondary
branch returns `issues.front().text`. `kCoolantFreezeMarginK = 5.0` sits in `coolant_table.hpp`
beside `COOLANT_FREEZE_MARGIN` with the E15/M5 (NO BUMP) note; `secondary_loop.cpp` drops its
file-local `kFreezeMarginK` and compares against the shared constant; the message, with its literal
"advisory band 5 K", is unchanged. No `*_ENGINE_VERSION` changes; `PLATE_LOOP_ENGINE_VERSION` stays
`plate-loop-0.1.0`.

**Acceptance test 1.** `app::app_state`, `secondaryLoopIssuesEqualRunGate`: 16 rows on a meshed
plate with channels off, each from a clean setpoint loop (fixed-flow pump, two 6 m lines of 19 mm):
both mdot and volumeFlow, curve `a0 = 0`, curve `a1 = 1`, heatToFluid on fixed flow, efficiency
1.2, UA sink without Tsat, fromCycle without a cycle, fromCycle on a graph that does not compile,
fromCycle on a DX cold plate, fromCycle inlet with a sink, negative ambient UA, and the invariant
rows ID 0, uaAmbient without tAmbient, length −1, bend count −1, and an infinite heat gain. Each
row checks the first issue's section and text against a literal, `loopRunBlocker() ==
issues.front().text`, and that the run refuses. Each row is then saved and reloaded: for the five
invariant rows the reload has no `lines`, and for the other eleven `lines` reloads unchanged, so a
line value the issue list does not flag never loses data on a save. The parser's boundary values
(length 0, bends 0, ambient UA 0 with its temperature) raise no issue and reload as authored.
`app::secondary_loop_config`, `pureIssues`: the pure function row by row per section, no sink ⇒
empty, UA 0 and Tsat 0 both listed in order, the fromCycle chain under each context, and a
five-issue input listed Chiller, Chiller, Pump, Lines, Lines whose AppState list and gate agree.
The existing blocker pins in both files pass unedited.

Negative control (source restored afterwards): with the solved-cycle check disabled and the
ambient-UA issue tagged Pump, `app::app_state` and `app::secondary_loop_config` fail 6 checks,
among them `2F.1 issues [fromCycle sink without a cycle]: the first issue's text, byte for byte`,
`2F.1 issues [negative ambient UA]: the first issue carries its section` and the shipped
`blocker: from-cycle sink without a solved cycle`.

**Acceptance test 10 (the 2F.1 part).** The spec's regex, run before the commit on the same sources:

```
ctest --test-dir native/build/dev-linux-gcc -R "cryostudio::(loop_panel_model|plate_panel_model|results_panel_model|plate_lab_view_model|builder_view_model|coolant_fluid_editor_model|coolant_preview|e16_defaults|save_roundtrip|determinism_guard|plate_e2e_loop.*)|app::(app_state|loadmap|plate_loop_config|secondary_loop_config)|coupled::(secondary_loop|determinism_guard)" -j 4
100% tests passed, 0 tests failed out of 20
```

`coolant_fluid_editor_model` and `coolant_preview` do not exist yet (2F.4, 2F.5). The SHA re-dump,
with the command 2D.6 recorded under "E18 2D re-record" in `docs/design/e15-coolant-loop-status.md`,
run from the repository root on the binary the native gate built from `e350ca1`, for each fixture
at `N = 1` and `N = 4`:
`CRYO_HOST_THREADS=N native/build/dev-linux-gcc/apps/cryostudio/cryostudio --open <fixture> --plate-use-sample --run-plate-loop --cpu-threads N --dump-plate-loop-json <out>`.
The heat arm is the curve fixture with `"heatToFluid": true` after `"efficiency": 0.6`, as
`plate_e2e_loop_secondary_curve.cmake` writes it.

| Fixture | SHA-256 (1 thread, `cmp` equal to 4 threads) | Bytes | Recorded by 2D.6 |
|---|---|---|---|
| `plate-e15-loop-secondary-setpoint` | `3185170b88e45e28e3a730dfd461915ba71e5f3dcdad1a833ec2967ec26ab0d3` | 834,744 | equal |
| `plate-e15-loop-secondary-ua` | `c9c3bd121277a8d11a4735a845aea4c23ce8297bb56925b1bb75c9aa45ed367c` | 837,328 | equal |
| `plate-e15-loop-secondary-cycle` | `2b2eb63e5e0063425080a246f9eaf26df3da4d6b2b68e239351f8043bed2f88e` | 835,928 | equal |
| `plate-e15-loop-secondary-curve` | `16b43eaa6366dde743730e89d08ae253629cf809398a475374b81f765a6522c7` | 835,018 | equal |
| curve, `heatToFluid: true` | `9444392d8aacbec95db2af23c9038773e3273b701a3caacb780bb9daf58a8203` | 835,180 | equal |
| `plate-e13-loop-series-e0` | `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` | 1,189,341 | equal |
| `plate-e13-loop-2x1` | `0b0cf7f852dcad7815228a778e3470a1ff3885425f7768cd4ab286279a6904dc` | 1,435,328 | equal |

Verdict lines, unchanged from 2D.6's: setpoint `ok=1 stations=1 dPCommon 35630.9 Pa totalDuty
200.0 W … solves=1`, UA `dPCommon 39424.8 Pa … solves=3`, cycle `dPCommon 38444.0 Pa … solves=6`,
curve `dPCommon 30738.1 Pa … solves=40`, heat arm `dPCommon 30730.6 Pa … solves=40`. These are
Linux aarch64 values (E18 [F] ruling 8). No engine byte moved, so nothing is re-recorded.

**Gates, on `e350ca1`.**

- `/home/jiachengliu/cryo-baseline/gates.sh <worktree> native`: `native build OK`,
  `100% tests passed, 0 tests failed out of 260`, `native ctest gate PASSED` (log
  `native-ctest-20261124-072607.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh <worktree>`: `wincross compile check PASSED`.
- Web gate not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

**Decided in the step, for review.** (a) The inlet-source and phase admissions are tagged Chiller,
following the spec's edge case for a fromCycle inlet with a sink; no issue is tagged Fluid yet.
(b) With no sink the function returns no issue, even for lines that break an invariant, because the
run ignores fluid, lines and pump without a sink and `loopRunBlocker` consults the list only on its
secondary branch. (c) Finiteness of the line numbers is checked as part of the invariants (one
"values must be finite numbers" issue per line for the optional numbers). (d) "No invariant row
reaches a save" is read as: every value a reload would drop is flagged before the save, which the
save and reload of each row proves; `serializeDesign` itself does not refuse, and the panel's refusal
to commit a flagged value is 2F.2's. (e) Pump and sink numbers the parser would also drop when
non-finite (an infinite `mdot`, a NaN `supplyT`) are outside the spec's invariant list and are not
added. Superseded by the review fix below. Not verified here: the Windows values of the SHAs
(ruling 8).

**Review fix — 2026-11-24, code commit `c50a046`.** The review (approve, one should_fix) found that
deviation (e) leaves values the reload drops unflagged: `parsePumpSpec` and `parseSinkSpec` drop the
whole pump or sink for any set number that is not finite, and a dropped sink reloads the chiller
loop as a plain loop. `secondaryLoopIssues` now adds two invariants after every check of the shipped
gate (after the ambient-UA check), so an input the gate refused keeps its first issue and an input
it let through gains only these: Chiller "chiller sink values must be finite numbers" when a set
`supplyT`, `UA` or `Tsat` is not finite, and Pump "pump values must be finite numbers" when a set
pump number is not finite. A value an earlier check already names is not flagged twice: an
evaporator-UA sink's `UA` and `Tsat` when both are set (the positive checks require finiteness), a
curve pump's `a0`, `a1`, `a2`, any `efficiency`, and a NaN or `-inf` flow. What remains to flag is a
`+inf` flow, `a0`/`a1`/`a2` left over on a fixed-flow pump, any non-finite `supplyT`, and `UA`/`Tsat`
otherwise. The issue list therefore runs Chiller, Pump, Lines for the gate's checks and again
Chiller, Pump, Lines for the parser invariants. New rows: `app::secondary_loop_config` `pureIssues`
(+inf `volumeFlow`, NaN `a1` on a fixed-flow pump, NaN `volumeFlow` named once, NaN `supplyT`,
`+inf` UA on a setpoint sink, `+inf` UA on a UA sink named once, and a NaN `supplyT` behind an
efficiency refusal listed Pump then Chiller); `app::app_state` `secondaryLoopIssuesEqualRunGate`
(+inf pump `mdot` and NaN sink `supplyT` on the meshed uniform-h plate: exactly that issue, the
blocker equals it, the run refuses, and the reload drops the pump, or the sink so the loop is no
longer secondary). Negative control: with the pump message altered, both tests fail 4 checks; source
restored. Also changed: the comment on the compile condition in `AppState::secondaryLoopIssues`
(review note 1). No `[F]`-owned header changed; `plate_loop_config.hpp`'s doc comment names the two
new invariants.

SHA re-dump on the binary the native gate built from `c50a046`, same command as above, at 1 and 4
threads: all seven dumps equal the table above in SHA-256 and bytes, each 1-thread dump `cmp`-equal
to its 4-thread dump.

Gates on `c50a046`: `/home/jiachengliu/cryo-baseline/gates.sh <worktree> native`: `native build
OK`, `100% tests passed, 0 tests failed out of 260`, `native ctest gate PASSED` (log
`native-ctest-20261124-074100.log`); `/home/jiachengliu/cryo-baseline/wincross.sh <worktree>`:
`wincross compile check PASSED`. Web gate not run: nothing under `src/`, `validation/`, `scripts/`
or the package files changed.

Carried to 2F.2 from the review. (a) The stricter half of test 1's pass condition: a panel-model test
that a flagged value (line, pump or sink) is never committed to `plate.loop`, recorded as closing the
carried half of test 1 (review note 4; deviation (d) above). (b) "`<line> line values must be finite
numbers`" and the new pump and sink finiteness texts do not name the field; they are pinned in no e2e
test, so 2F.2 may name it before the panel shows them (review note 3). Recorded, not done: the base
block of the app_state rows checks no issue and no blocker but not that `beginRunPlateLoop()`
succeeds (review note 2, optional); the blocker-equals-first-issue check already ties the refusal to
the issue.

### 2E.2 — 2026-11-24

Branch `agent/e18/2e.2-fingerprints` on this Linux aarch64 machine, created from
`agent/e17-e18-integration` at `49784c8` (2D.4 merged, so `channelsEngineVersion` and the
`;channels=` member are in the stamp). No pull request yet: the orchestrator opens it after review.

**Change-table rows that belong to this step.** Spec 2E lists changes by file; build step 2 owns:

- `native/libs/app/include/cryo/app/app_state.hpp` (modify, [F]): `PlateRunInputs`,
  `AppState::plateRunInputs() const` and `AppState::cycleRunInputs() const`. Row added to E18-F1.
- `native/libs/app/src/app_state.cpp` (modify): the two accessors; `beginRunPlate` and
  `beginRunCycle` build their requests from them. `beginRunCycle` still writes `compileErrors`.
- `native/libs/app/tests/app_state_test.cpp` (modify): acceptance test 3.
- `native/apps/cryostudio/run_fingerprint.{hpp,cpp}` (add) and
  `native/apps/cryostudio/tests/run_fingerprint_test.cpp` (add): acceptance test 4.
- `native/apps/cryostudio/export_stamp.{hpp,cpp}` and `tests/export_stamp_test.cpp` (modify):
  `fingerprintInputsCurrent` and its cases.
- `native/apps/cryostudio/CMakeLists.txt` (modify): `run_fingerprint.cpp` in the app sources and
  the export_stamp test, and the `run_fingerprint` test binary.
- `docs/export-formats.md` (modify): see "Differences from the spec" below.
- Carried by [F] ruling 36: `native/apps/cryostudio/sweep_runner.cpp` (the one switch) and the doc
  comment of `plateSweepBase` in `sweep_runner.hpp`.

Not this step: `window_app.cpp` (1C.5 owns the export handlers that will call the new rule), the
recording and session files (2E.3), any UI (2E.4, 2E.6) and the headless sweep (2E.7).

**What was built.**

- `PlateRunInputs` is a `PlateRunRequest` without its token, in its field order.
  `plateRunInputs()` holds the coolant-fluid rule (the authored coolant on a single-phase channels
  run only) and the coupled routing (From-cycle flooded pool: `coupledCycleSpec` compiled with
  ambient, `commandedChargeKg`). `cycleRunInputs()` returns `compileGraph(nodes, edges)` with the
  ambient attached to the spec and does not write `compileErrors`. `beginRunPlate` now calls
  `plateRunInputs()` before its claim and moves the four fields into the request;
  `beginRunCycle` calls `cycleRunInputs()`, copies the errors and claims. The coupled routing in
  `plateRunInputs()` compiles through `cycleRunInputs()`, so the ambient attach exists once. The
  only change of order is that the coupled compile now runs before the claim instead of after it;
  it reads nothing the claim writes.
- `currentPlateFingerprint(app)` and `currentCycleFingerprint(app)` call 1C's
  `submissionFingerprint` over the accessors' output (the cycle one through the
  `CycleRunRequest` overload with a default token, which is not hashed). They return nullopt when
  there is no plate input or the graph does not compile. `RunFingerprintCache` keys on the
  AppState's address and its revision pair and counts its computations. `engineUpdated(stamp)`
  asks 2E.1's `runRecordStatus` with an empty fingerprint, so the component rule exists once.
  `currentRunStatus(record, app[, cache])` is `runRecordStatus` with the current hash of the
  record's kind.
- `fingerprintInputsCurrent(resultFp, currentFp)` in export_stamp is true exactly when both are
  present, non-empty and equal.
- `plateSweepBase` takes `input` and `coolantFluid` from `plateRunInputs()`; the copied rule and
  its comment are gone.

**Commands and the output relied on.**

```
cd native && cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
ninja -C native/build/dev-linux-gcc -j 8
ctest --test-dir native/build/dev-linux-gcc -R 'app::app_state$|cryostudio::run_fingerprint|cryostudio::export_stamp|cryostudio::sweep_runner|cryostudio::window_async_controller' --output-on-failure
  1/5 Test #151: app::app_state ........................   Passed
  2/5 Test #230: cryostudio::window_async_controller ...   Passed
  3/5 Test #231: cryostudio::sweep_runner ..............   Passed
  4/5 Test #238: cryostudio::export_stamp ..............   Passed
  5/5 Test #239: cryostudio::run_fingerprint ...........   Passed
CRYO_VALIDATION_DIR=validation native/build/dev-linux-gcc/apps/cryostudio/cryostudio_run_fingerprint_test
  plate-e0-sample-200w.design.json: ledger fnv1a64:dd6c7aaf95a8d61b, current fnv1a64:dd6c7aaf95a8d61b
  plate-e1-sample-r134a.design.json: ledger fnv1a64:c5a347c6a8e349ab, current fnv1a64:c5a347c6a8e349ab
  plate-flooded.design.json: ledger fnv1a64:cb88fc52347d5595, current fnv1a64:cb88fc52347d5595
  run_fingerprint: 89 checks, 0 failures
```

Gates, on the committed code tree `4c148fc`:

```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native
  native build OK
  100% tests passed, 0 tests failed out of 261
  Total Test time (real) =  71.76 sec
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-073155.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6
  [698/698] Linking CXX executable apps/cryostudio/cryostudio_design_lower_bath_test.exe
  wincross compile check PASSED
```

The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files
changed.

**Acceptance test 3** (`app::app_state`, `constRunInputsEqualTheRequest`). (a) A flooded
From-cycle pool on the r290-chiller-1kw graph with a solved loop, a 450 g commanded charge and
ambient 301.5 K: the accessor carries the coupled spec (ambient 301.5 K) and 0.45 kg. (b) The E1
fixture switched to single phase with MEG 30 percent: the accessor carries the coolant. (b') The
same coolant on the two-phase E1 run: no coolant. In each, two accessor calls leave
`plate.running`, `engineCoordinator.active`, `compileErrors` and both revisions unchanged, and then
`beginRunPlate`'s request equals the accessor field by field: every `PlateSimInput` field
(doubles bit for bit, structs through the cryo_core JSON adapters), `coolantFluid`,
`coupledCycleSpec` (its `to_json` dump) and `commandedChargeKg`. (c) demo1 with ambient 296 K and
a sentinel in `compileErrors`: `cycleRunInputs()` leaves the five fields unchanged, attaches the
ambient, and its spec's `to_json` dump equals `beginRunCycle`'s, which then writes the (empty)
errors. (c') A graph that does not compile: the accessor reports the errors without writing them;
`beginRunCycle` writes the same errors and claims nothing. No mesh gives no run inputs.

**Acceptance test 4** (`cryostudio::run_fingerprint`). The current plate hash equals the ledger
fingerprint of the `beginPlateRun` token on plate-e0-sample-200w, plate-e1-sample-r134a and
plate-flooded, before and during the run, and admission moves no revision; demo1's current cycle
hash equals its `beginCycleRun` token's. On E1 (with the r290 graph attached and Tcoolant From
cycle), cycle results published through `beginCycleRun` and `advance` with Te 261.5 K and then
255 K give different plate hashes, and 261.5 K again gives the first one. On demo1 `moveNode`
leaves the cycle hash and `updateNodeData` (condenser `mediumInletT` plus 5 K) changes it. On E0 a
published run's row (built with `recordFromPlate` from the ledger fingerprint and 1C's
`engineStamp`) is current; a load edit committed as one undo step makes it "stale: inputs
changed"; undo restores the original hash; and after undo and after redo
`fingerprintInputsCurrent(publishedFingerprint(owner), currentPlateFingerprint(app))` equals the
row's "current" status (true, then false), where the owner is `plate.result` or else the retained
`lastCompletedResult`. A copy of the row whose stamp adds `;tec=e7-tec-99.0.0-not-built` reads
"stale: engine updated". Also: every `knownEngineVersions()` entry, a stamp with 2D's `;channels=`
member, the E0 stamp and the cycle stamp are not updated; an unknown version, one unknown member,
and an empty stamp are; the cache computes once per revision pair, recomputes on a plate or ambient
change, and a second AppState is a different key.

**export_stamp** (1C's test, extended): the truth table of `fingerprintInputsCurrent`; a plate run
on the sample mesh is current after the run, stays current after a revision bump with no change of
value (where `plateResultCurrent()` reads false), is not current with `hCoolant` doubled, is current
again when it is restored (the result is retained as `lastCompletedResult`), and is not current with
no mesh; a cycle run on the r290 demo is current, not current at ambient plus 5 K, and current again
when the ambient is restored while `cycleStale` is still true; and a loop station's fingerprint
differs from the plate hash of the same input. The existing cases are unedited.

**Negative controls**, each built and run, then reverted before the commit:
(1) `plateRunInputs()` drops the coolant and `beginRunPlate` re-adds it, and `beginRunPlate`
strips the coupled spec's ambient: `app::app_state` fails 4 checks, among them "2E.2 (b) single-phase
MEG: coolantFluid matches the request" and "2E.2 (a) flooded From-cycle: coupledCycleSpec matches
the request (ambient included)". (2) `fingerprintInputsCurrent` always true:
`cryostudio::export_stamp` fails 8 checks and `cryostudio::run_fingerprint` fails "E0: after the
edit the row reads 'stale: inputs changed' and inputs_current is false" and "E0: after redo
inputs_current equals the row's 'current' status". (3) the cache keyed without the plate revision:
`cryostudio::run_fingerprint` fails "cache: a revision change recomputes the plate hash".

**Requests unchanged.** Every plate dump, golden and self-golden ctest in the battery runs through
`beginRunPlate` or `beginRunCycle` (`plate_e2e_cli.cpp`, `transient_cli.cpp`, `cycle_cli.cpp`), and
the battery passes with no expected file touched.

**Differences from the spec, resolved here.**

- `docs/export-formats.md` does not exist yet: the committed contract is still the draft
  `docs/specs/drafts/docs/export-formats.md`, which a later 1C step moves. The "inputs_current"
  section of the draft records the split: plate and cycle by fingerprint equality, computed at
  export time, a retained `lastCompletedResult` the same way; loop, loop-station and transient
  by the revision rule with its undo and redo caveat; and the headless exports, whose just-solved
  result is current under both rules.
- 1C's window export handlers (1C.5) are not built, so the spec's "1C's export handlers here call
  currentPlateFingerprint or currentCycleFingerprint" has no caller to change. The rule is
  `fingerprintInputsCurrent` in export_stamp, documented for 1C.5 to call with
  `publishedFingerprint(owner)` and the current hash at export time. The headless CLIs
  (`plate_e2e_cli.cpp`, `cycle_cli.cpp`, not in 2E's change table) keep `plateResultCurrent()` and
  the async result, which read true for the result they export.
- The spec names no return types. `plateRunInputs()` returns `std::optional<PlateRunInputs>`, a new
  struct; `cycleRunInputs()` returns `CompileOutput` (the errors ride with the spec, so
  `beginRunCycle` can still copy them). The current-state functions return
  `std::optional<std::string>`. The cache is a class, `RunFingerprintCache`, with the two free
  functions computing on demand. `currentRunStatus` and `engineUpdated` are names added here.
- The sweep runner change also rewrites the doc comment of `plateSweepBase` in `sweep_runner.hpp`,
  which still described the copied rule.

**Not verified.** The window: nothing in the app shell calls the new functions yet (1C.5 and 2E.3
or 2E.4 do). The hash time on a large embedded mesh, and so the frame cost of a panel that misses
the cache. The cache relies on the AppState rule that every input a Run submits advances a
revision; a direct field write that skips `markPlateInputChanged` would be served a stale hash
until the next bump (the free functions do not have this exposure). The Windows build ran compile
only.

**Review round 1 — 2026-11-24.** Verdict approve, one should_fix and five notes. Fixes in
`886d4cc`:

- Should fix (test 3 compared some nested members only partly). `expectSameRunInput` now compares
  `flooded->jet` member by member (jets, nozzleDiameter, the three drives, circulationRatio, pitch,
  standoff, the target rect, chfMultiplier); every `BathSpec` member (family, fluid, loop,
  pressure, bathTemp, both poured amounts, the seal through the `PortRegion` adapter); every
  `SourceBodySpec` member (id, x, y, w, d, h, power, material through the `PlateMaterial` adapter,
  component) and every member of each region; the `InterfaceSpec` TIM members; and
  `warmStart->T` element by element, bit for bit. The helper's comment lists what goes through an
  adapter and what is compared member by member. The current fixtures leave these fields absent
  or empty, as the reviewer noted, so the test's results do not change; the compare now catches a
  future divergence in them.
- Note (`fingerprintInputsCurrent` does not read ok). The header comment and the export-formats
  draft state that the caller stamps only ok results (spec 1C disables the export of an ok=false
  result), as the revision rules it replaces required ok. No signature change.
- Notes left for the orchestrator and later steps, no change here: record in a ruling that 1C.5's
  plate and cycle export handlers stamp `inputs_current` with
  `fingerprintInputsCurrent(publishedFingerprint(owner), currentPlate/CycleFingerprint(app))` at
  export time; 2E.4 and 1C.5 flush the Workshop (`beforeCompile()`) or accept the gap before they
  read the current cycle hash; on a 2E.7 merge conflict in `plateSweepBase`'s doc comment, keep
  this step's comment; 2E.3 and 2E.4 use `RunFingerprintCache` only where the panel's writes go
  through the AppState mutators.

Gates, on the committed code tree `886d4cc`:

```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native
  native build OK
  100% tests passed, 0 tests failed out of 261
  Total Test time (real) =  56.77 sec
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-074412.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6
  wincross compile check PASSED
```

The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files
changed.

### Wave 12 and 13 merge on Linux aarch64 (2026-11-24)

2E.7 (PR #129), 2F.1 (PR #130) and 2E.2 (PR #131) merged into `agent/e17-e18-integration`, with 1C.5 and 1D.4 of E17 ([F] ruling 38). On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 263` (log `native-ctest-20261124-105902.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed (`git diff --stat ae941a4..ef51f75` over those paths is empty).

No code file conflicted. The union merge left no repeated section or row in this file (checked by listing repeated `###` headings and repeated step rows).

Two usage-limit stops ended waves 12 and 13 early. 2D.7 and 1C.6 are built and committed on their branches and wait for review; 2F.2 and 2E.3 are restarted; 2A.4 is decided in ruling 39 and waits for its fix.

### 2E.2b — 2026-11-24

Branch `agent/e18/2e.2b-export-fingerprint-rule` on this Linux aarch64 machine, created from
`agent/e17-e18-integration`. Code commit `376204f`; this evidence entry is the last, docs-only
commit. No pull request: the orchestrator opens it after review.

**Files.** `native/apps/cryostudio/ui/export_menu_model.{hpp,cpp}`,
`native/apps/cryostudio/tests/export_tables_test.cpp`, `native/apps/cryostudio/CMakeLists.txt`
(the `cryostudio_export_tables_test` target now compiles `run_fingerprint.cpp` and what it
hashes with: `submission_fingerprint.cpp`, `plate_cli_json.cpp`, and `libs/core/src` on its
include path, as the `export_stamp` target does). `window_app.cpp` is unchanged: `exportStampOf`
already passes `publishedFingerprint(owner)`. No [F]-owned header changed. No engine byte moved.

**What changed.**

1. `exportStampFor`: the two cycle items stamp `inputs_current = cycleResult->ok &&
   fingerprintInputsCurrent(inputHash, currentCycleFingerprint(app))`; the plain plate items
   `plate.result->ok && fingerprintInputsCurrent(inputHash, currentPlateFingerprint(app))`. The
   current-state fingerprint is computed at export time. A loop station keeps
   `plateLoopResultCurrent()` (now also gated on the station's own `ok`, so a result that is not
   ok is never current, as before); the transient item is untouched. The "2E.2 replaces this"
   comment is gone and the header comment of `export_menu_model.hpp` states the rule.
2. Results published with no ledger entry (`inputHash` nullopt, stamped `unavailable` and, now,
   `inputs_current false`). In the window every published cycle or plate result goes through
   `WindowAsyncController` (`settle` then `bindPending`), and that includes the startup-staged
   runs: `--demo-run` and `--plate-demo` staging only sets `startupRun`, and `advance()` admits
   them through `beginCycleRun` / `beginPlateRun`, which fingerprint at admission. The paths that
   can publish without an entry are: (a) a user run whose token collides with a token a sweep
   already holds (`admitUserRun` returns without recording, by design); (b) a live owner evicted
   from the published ledger once it holds more than `kPublishedLedgerCapacity` (6) owners with
   none expired; (c) a loop station, whose `plate.result` resolves to the loop run's entry, but the
   loop-station item does not read the fingerprint. The headless CLIs (`plate_e2e_cli.cpp`,
   `cycle_cli.cpp`) call `finishRun*` without a controller and stamp their own exports with the
   revision rule; they do not call `exportStampFor` and are not this step's files. `--open` staging
   loads a design, which holds no results, so it publishes nothing. No fingerprint is invented
   for any of these; adoption after startup staging is 2E.3's.
3. E17 ruling 39: `plateExport` tests the loop station first. A station whose own plate result
   has `ok=false` (or whose loop is not ok) gets "The last plate loop run failed, ... run the loop
   again." and is stamped as a loop station.

**Tests** (`cryostudio::export_tables`, new `fingerprintRuleChecks()`): demo 0 of
`cryo/app/demos.hpp` for the cycle and the procedural sample plate with one 100 W source for the
plate, the run's fingerprint taken as the current one at run time (2E.2's `run_fingerprint` test
proves it equals the ledger's). Cycle: current when they match; a node move stays current; false
after a condenser edit; true again after `undoEdit()` while `cycleStale` is true (the revision rule
would say false); false after redo; false with no fingerprint (and `unavailable`); a failed result
is never current. Plate: current when they match; a `markPlateInputChanged()` bump with unchanged
inputs stays current; false after a source-power edit; true again after editing back; false with
no fingerprint; a failed result is never current. Loop station: current with no or a foreign
fingerprint while `plateLoopResultCurrent()`; false after a bump that leaves the plate hash, so it
follows the loop's rule. Ruling 39: a failed station in an ok loop disables the four plate items
with the loop wording. Rewritten (in scope): the 1C.5 cases that pinned the revision rule with
made-up hashes (cycle stale, cycle stamp field `inputs_current`, plate current and plate stale,
owner equivalence), now checking the fingerprint rule.

**Commands and the lines relied on.**

```
ninja -C native/build/dev-linux-gcc -j 8                      -> [318/318] Linking ... (no errors)
ctest --test-dir native/build/dev-linux-gcc -R 'export_|run_fingerprint' --output-on-failure
                                                              -> 100% tests passed, 0 tests failed out of 6
/home/jiachengliu/cryo-baseline/gates.sh <wt> native          -> native build OK
                                                                 100% tests passed, 0 tests failed out of 263
                                                                 native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-111231.log)
/home/jiachengliu/cryo-baseline/wincross.sh <wt>              -> wincross compile check PASSED (log: .gate-logs/wincross-20261124-111339.log)
```

Web gate not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

**Differences from the task text.** (i) For the plate, an undo is not the case tested: `undoEdit()`
resets `plate.result` when it restores the plate slice (its documented rule), so after a plate undo
there is no plate result to export; the plate's "back to the run's inputs" case edits the load back
instead, and the undo case is the cycle's. (ii) The loop-station stamp is gated on the station's own
`ok`, keeping "a result that is not ok is never current" now that a failed station is classed as a
loop station. (iii) A failed station's stamp now carries its station name.

**Not verified here.** The Windows run of the menu (only the cross-compile ran); that a window
export after an undo shows `inputs_current: true` end to end (checked through `exportStampFor` and
2E.2's ledger test, not through the window).

### 2E.3 — 2026-11-24

Branch `agent/e18/2e.3-recording-persistence` on this Linux aarch64 machine, created from
`agent/e18/2e.2b-export-fingerprint-rule` (which contains the integration branch at `13b9df1`).
Code commit `707ef1b`; this evidence entry is the last, docs-only commit. No pull request: the
orchestrator opens it after review. An earlier agent on this step stopped before writing anything;
this build started clean.

**Files.** Spec 2E's change-table rows for step 3:
`native/apps/cryostudio/run_history_session.{hpp,cpp}` (add),
`native/apps/cryostudio/tests/run_history_session_test.cpp` (add, acceptance test 7),
`native/apps/cryostudio/window_async_controller.{hpp,cpp}` (the `effects.recordedRuns` half and
pointer-based acceptance), `native/apps/cryostudio/tests/window_async_controller_test.cpp` (the
recording cases of test 6, as new functions `recordingCases` and `recordingCycleSweepPoint`; no
existing check edited), `native/apps/cryostudio/window_app.cpp` (ShellState history, hook
registration, adoption after startup staging, appending each frame's records),
`native/apps/cryostudio/CMakeLists.txt` (`run_history_session.cpp` in the app and the new
`cryostudio::run_history_session` test, labels `cpu;app`) and `native/apps/cryostudio/README.md`
(the run-history and sidecar paragraph that 2E.7 left to this step). Outside step 3's rows, for
[F] ruling 32 as the task brief scopes it: `native/libs/app/src/run_record.cpp` and one comment in
`native/libs/app/include/cryo/app/run_record.hpp` (2E.1's files, see "Differences"). No [F]-owned
header changed, so no E18-F1 row. No engine byte moved; no golden changed.

**Recording (`WindowAsyncController::advance`).** Each record is built from the token's ledger
entry: `inputFp` is the entry's fingerprint and `engineStamp` is 1C's `engineStamp(result)`.

- Plate: an accepted completion (`finishRunPlate` returns true) gives `recordFromPlate` over the
  published `plate.result`. A completion with no result and a plate token-missing event go through
  `failRunPlate`; a record is emitted only when `plate.result` changed (the failure was published).
- Cycle: a completion whose `cycleResult` pointer changed gives `recordFromCycle`; a failure (no
  result, or token missing) is recorded only when `failRunCycle` changed `cycleResult`.
- Sweep points: every index in `effects.sweepPointsSettled` (from `advance` and from `beginSweep`)
  gives `sweepPointRecord(sweep, k, {}, "sweep-<n>")`, n counting this controller's sweeps. A
  point lost to a token-missing event is an error row carrying its admission fingerprint; a cycle
  point whose patched graph does not compile is an error row with no fingerprint.
- Nothing for an obsolete or cancelled completion, a loop-of-plates run (D-E18-7), a solve-for or
  coupled plate run (spec 2E "Out of scope"; review fix, see below), or a run whose token has no
  ledger entry of its kind (a record could not be validated by hash).
- `id`, `label`, `createdUtc` and `backend` are left empty. The shell fills `backend` for plate
  rows from the session's engine preference and passes the records with `utcNowText()` to
  `RunHistorySession::append`, which assigns ids, makes `sweepId` unique per session and persists.

**Session (`RunHistorySession`, names chosen here).** `adopt(path)` reads `<path>.cryoruns`
(nullopt clears: New, demo, an Untitled Recover); `append(records, createdUtc)` assigns
`<prefix>-<n>` ids (prefix `runRecordIdPrefix(utc, nonce)` = compact UTC plus 8 hex digits from
`std::random_device`, set once per window session), caps the in-memory history at 500 and
persists; `pin`, `unpin`, `rename`, `remove` persist (for 2E.4); `persist()` writes through 2E.1's
`writeRunHistoryFile` and adopts the merged result; `savedTo(path)` follows Save and Save As.
Edits (removed ids, an unpinned baseline) are passed only to the sidecar the history adopted, so a
sidecar it never adopted is merged whole. Hook handlers: `beforeDocumentReplace` calls the shell's
sweep cancel (`cancelSweep` plus `SolverThread::requestPlateCancel` for a plate point),
`afterDocumentReplaced` adopts `event.newPath`, `afterDocumentSaved` calls `savedTo`.
`registerRunHistoryHooks(session, history, cancelSweep)` is called right after the shell's own
hooks; `adopt(staged.activeDocumentPath)` runs right after `stageWindowStartup`.

**[F] ruling 32, reading and session state.** `readRunHistoryFile` reads a 0-byte file as `Ok`
with an empty history, so the next write replaces it; the strict version-1 parser drops a
`baselineId` that names no record. The session keeps `fileState()` and `sidecarBlocked()` for an
Unreadable, TooLarge or Newer file, including one that became so after adoption (a failed write
re-reads the file to learn its state), and `statusLine()` reads `<reader's error>. Runs recorded
now are not saved; move or delete <sidecar path> to save run history again.` Such a file is never
written; the rows stay in memory and are saved once the file is gone. 2E.4 draws the line.

**Staged results.** A staged `--demo-run` or `--plate-demo` run is admitted through
`beginCycleRun` / `beginPlateRun` inside `advance()`, so it has a ledger entry, its completion
emits exactly one record, and its published result has a published fingerprint equal to the
record's `inputFp` (checked for DemoPlate in `recordingCases`). With 2E.2b, its export therefore
stamps `inputs_current` by the fingerprint rule. `--open` staging publishes no result. Its record
lives in memory only: both staged-run sources are Untitled designs.

**Commands and output relied on.**

```
cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
ninja -C native/build/dev-linux-gcc -j 8
ctest --test-dir native/build/dev-linux-gcc -R 'run_history_session|window_async_controller|run_record'
  100% tests passed, 0 tests failed out of 3
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native     (on 707ef1b)
  native build OK
  100% tests passed, 0 tests failed out of 264
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-113110.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6        (on 707ef1b)
  wincross compile check PASSED
```

Window smoke on `707ef1b` (DISPLAY :1): `cryostudio --open <copy of plate-e0-sample-200w> --frames
20 --state-dir <tmp>` exits 0 and writes no `.cryoruns`; with a sidecar present its SHA-256 is the
same before and after (`465e5af1…`), so adoption never writes. `--plate-demo <copy> --frames 300`
prints `plate-demo: Run fired` and `shutdown clean` and writes no sidecar (Untitled).

**Negative controls** (each mutation built, the named test failed, the file restored): 0-byte rule
off; orphan-baseline drop off; accepted plate not recorded; settled sweep points not recorded
(both tests fail); plate failure recorded without the pointer check (the obsolete failure case);
cycle failure recorded without the pointer check; cycle result recorded without the pointer check;
plate `inputFp` not taken from the ledger; `beforeDocumentReplace` not cancelling the sweep; edits
not passed to the adopted sidecar (a deleted record comes back); the save hook off; `adopt` not
clearing the history; a write attempt not learning a blocked state.

**Test 7, autosave case: not built and not executed.** The spec's last action, "run 1A's
autosave writer", and its check "Autosave creates no `*.cryoruns` file" need 1A.4, which is
reserved for the owner's Windows machine and not built. No stand-in writer was written. Whichever
of 1A.4 and 2E.3 merges second adds that case to `run_history_session_test.cpp` (consequence 1
under "Execution environment and gates of record" in the E18 kickoff). The rest of test 7 passes.
Superseded (2026-11-25, E17 1A.4, branch `agent/e17/1a.4-autosave`): the case is built in
`cryostudio::run_history_session` (`autosaveWritesNoSidecar`) and runs; see the entry "2E.3 test 7,
the autosave case (E17 1A.4)" at the end of this log.

**Differences from the spec and the task text.**

1. `run_record.cpp` (2E.1's file) carries the two reading rules of [F] ruling 32. Building them in
   the session alone would have needed a second sidecar writer, because `writeRunHistoryFile`
   refuses a 0-byte file as Unreadable. Their checks are in `run_history_session_test.cpp`;
   `run_record_test.cpp` is unchanged.
2. Sweep points are recorded (spec test 6, "including each sweep point"; ruling 32: they count
   against the cap), as error rows when lost or not compiled.
3. Withdrawn by the review fixes (`958648b`): solve-for and coupled plate runs are now skipped,
   as spec 2E's "Out of scope" reads. Loop-of-plates runs are not recorded either.
4. Record ids, the per-session prefix and the sweep-id rewrite are this step's choices; the spec
   names no id format.

**Review fixes (`958648b`).** The review approved with one should_fix and five notes.

- should_fix, solve-for and coupled runs recorded: `beginPlateRun` now keeps the token of a request
  that carries `input.solveFor` or a `coupledCycleSpec` (the coupled routing `beginRunPlate` takes
  for a From-cycle flooded pool whose graph compiles) in `unrecordedPlateTokens_`, a private member
  pruned at each admission to tokens that still have a ledger entry and cleared when the token
  settles; `recordPlate` emits nothing for such a token, for a result or a published failure. New
  test-6 function `recordingExcludedRuns`: a solve-for result and a solve-for failure, a coupled
  run (asserting the submission carries `coupledCycleSpec`), a loop-of-plates completion and a
  plate token-missing event on a loop token each emit no record, and a plain run after the
  solve-for run is recorded again. Negative control: with the token never marked, the three
  solve-for and coupled checks fail. No existing check edited.
- Note, loop exclusion untested: covered by the two loop cases above.
- Note, doubled wording: a writer error that already starts with "Run history" is shown as is;
  only an I/O error from the atomic write keeps the "Run history not saved: " prefix.
- Note, carried to 2E.6: the Sweep window must pass `WindowSweepBegin::effects` through
  `applyWindowAsyncEffects`, so the records of points settled inside `beginSweep` (a cycle point
  whose graph does not compile) reach the run history.
- Note, carried to the next step that may edit `run_record_test.cpp` (or for the orchestrator to
  accept at merge): add `readRunHistoryFile` cases for a 0-byte file (Ok, empty, writable) and a
  version-1 orphan baseline (dropped), so `app::run_record` guards [F] ruling 32's reading rules
  on its own. Today only `cryostudio::run_history_session` checks them.
- Note, two parses per record while a sidecar is blocked as Newer: left as it is (correct, rare);
  optional later optimisation.

```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native     (on 958648b)
  native build OK
  100% tests passed, 0 tests failed out of 264
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-114117.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6        (on 958648b)
  wincross compile check PASSED (log: .gate-logs/wincross-20261124-114221.log)
```

**Not verified here.** A real Plate Lab Run writing a sidecar row in the window (no GUI
interaction here; the record path is covered by the controller test and the shell's append is
three lines); the Windows side (cross-compiled only); test 7's autosave case (above); the
engineer walkthrough (test 10, needs 2E.4's panel).

### 2A.4 — 2026-11-24

Branch `agent/e18/2a.4-native-ui` on this Linux aarch64 machine, from `agent/e17-e18-integration`
at `b8a6c6a` (2A.1 to 2A.3, 2B.5, 2C and 1B.5 merged). Code commit `f1f7afe`; this entry is the
docs-only commit after it, and the last commit on the branch. No pull request: the orchestrator
opens it after review.

**Change-table rows this step takes** (build step 4 of spec 2A): `geometry_panel.cpp` (button,
card, Detach, Regenerate), `plate_panel_model.{hpp,cpp}` (`ColdPlateCardPresentation`,
`coldPlateCardPresentation`), `controls_panel.cpp` and `window_app.cpp` (`generatorActive`),
`tests/plate_panel_model_test.cpp` (test 7), and from the `app_state.hpp` row the two mutators 2A.3
left here (`detachColdPlateGenerator`, `regenerateColdPlate`), with their tests in
`app::cold_plate_state` as the task asks. E18 [F] ruling 35's carried items add, as the task
assigns them: `app_state.cpp` (`loadDesign`'s sentinel branch, the void check, `stageSamplePlate`),
`window_staging.cpp`, `plate_e2e_cli.cpp`, `transient_cli.cpp`, `cold_plate_generator.hpp` (a
comment), `geometry_document_test.cpp` and `window_staging_test.cpp`. Not taken: `src/` (2A.5, on
hold), the fixture, `plate_e2e_generator.cmake`, `apps/cryostudio/CMakeLists.txt`, the CAD note and
the guide labels (2A.6).

**Built.**

- Geometry card: a full-width "New cold plate" button under "Import STL…" and "Use sample plate"
  opens a popup with "Parallel" and "Serpentine"; each calls `createColdPlate` (one undo step,
  "New cold plate").
- "Cold plate parameters" card (`drawColdPlateCard`), drawn only while `plate.generator` is set.
  Everything it shows comes from `coldPlateCardPresentation(ColdPlateCardInput)`: the pattern
  label; ten NumberFields (Length, Width, Height, Channel count, Channel width, Channel depth, Fin
  thickness, Cover thickness, End wall, Port diameter; mm with 3 digits, the count with 0) that
  commit on blur, each with its limit text as the tooltip (built from `kMinGeneratedWall`,
  `kMaxGeneratedExtent` and `kMinGeneratedChannelLength`); the inlet-end choice and, for a
  serpentine of more than one pass, the first-pass choice; readouts from `deriveColdPlate` (pitch,
  hidden for one channel; floor; side wall; channel length; thinnest feature); the generator's
  `validateColdPlateSpec` message under the field it names; the two-cell hint
  (`minFeature < kMinCellsAcross h`, recommending `floorToTwoSigFigs(minFeature / kMinCellsAcross)`,
  from `thin_features.hpp`); under Adaptive a note that graded cells can still warn; D-E18-5's
  serpentine notice; the port-band hint (seal bands, not bores, spec 2A risks table); the void
  refusal; `generatorNotice`; Detach always, Regenerate only while the plate differs from readable,
  valid parameters.
- An edit is committed through `applyColdPlateGenerator`. A refusal changes nothing; the card keeps
  the user's spec as a `ColdPlateCardDraft` against the written block it was refused on, shows it
  with the error, and the next field edit starts from it; the draft is dropped once the stored block
  changes (undo, redo, a load, an accepted edit, Detach). The draft and a cache of the generator
  status live in one file-local struct in `geometry_panel.cpp` (the status generates the plate and
  may voxelize it, 10 to 25 ms at 0.5 mm here, so it is recomputed only when the mesh, import,
  voxel size, method, wetted mode, ports or block change; the cache holds the meshes it compared, so
  a reallocated mesh cannot look unchanged).
- A block that cannot be read as version 1: the card is read-only, shows no field, and gives the
  parser's reason; with no plate it says there is none to solve instead of "the embedded mesh is
  used".
- `AppState::detachColdPlateGenerator()`: marks "Detach cold plate", drops the block and its notice,
  keeps mesh, name, loads and ports, and advances `plateInputRevision` once (the history's cheap
  unchanged-check reads the revision, so without it the detach was no undo step; found by the
  test).
- `AppState::regenerateColdPlate()`: marks "Regenerate cold plate" and rebuilds from the readable
  block through the same install path as apply; the footprint change is measured between the
  replaced mesh's bounding box and the generated mesh's (both float), so a plate that differs
  inside the same footprint moves no load, and a different footprint keeps each load's offset from
  the centre of the plate it was placed on; an import's file name or the sample sentinel gives way
  to "Cold plate"; an invalid spec returns its error and changes nothing.
- `generatorActive = plate.generator.has_value()` at the `channelsCardPresentation` call in
  `controls_panel.cpp` and in `makePlateViewportGeometry`; 2B.5's lock then disables Auto-propose,
  Clear, the typed port fields and Place inlet/outlet with "Detach the generator to edit ports".

**E18 [F] ruling 35, the four carried items.**

1. Sample sentinel. `loadDesign`, for a design with a generator block, no embedded geometry and
   `meshName` the sample sentinel, now makes the procedural sample the plate itself (never the
   session's mesh; a saved component tag gets the direct-geometry review), so `expectedMeshName` is
   clear and the notice ("... so the sample plate is used, not its cold plate parameters;
   Regenerate rebuilds the plate from the parameters.") is true. New
   `AppState::stageSamplePlate()` replaces the three staging calls (`window_staging.cpp`,
   `plate_e2e_cli.cpp`, `transient_cli.cpp`): it is `setPlateMesh(sample)` as before, except when a
   block is set and the plate already is the sample under the sentinel, where it changes nothing,
   so the block is kept and written back on save. `lowerDesign` already solved the sample (its
   sample branch precedes the generator branch) and is unchanged. A design without a block takes
   exactly the old path everywhere.
2. Header comment. Corrected, not changed in code: only `mmPast` (a value that breaks a limit and
   that limit) snaps a length within 1 pm of zero to 0; `mm()` prints field values as given. No
   pinned message changed.
3. Where the void check belongs. The spec places it in apply and reuses the failed-result refusal;
   it does not say what happens after undo, redo or a later cell-size change. Decided here and
   recorded as a deviation: the invariant is a function of the current state.
   `coldPlateGeneratorStatus()` derives it (only for a plate that matches its parameters, under
   Uniform with InternalChannels and both ports); apply and create still publish the refusal at
   once (spec); `beginRunPlate` and `beginRunPlateLoop` refuse a generated plate that fails it,
   publish the refusal as `plate.result` and take no engine claim; the card shows the same derived
   refusal; the CLIs name it when `beginRunPlate` returns nullopt for that reason. An embedded plate
   that differs from its parameters, or the sample a design names, is not held to the block's
   channel count.
4. New cold plate over a readable Parallel block. Spec 2A's control flow says only that
   `createColdPlate` "seeds the plate once" from the defaults; it says nothing about how the file
   block is written when one block replaces another. Left as it is (2A.2's writer keeps unknown keys
   and a hand-written `firstPass` of a readable Parallel block it cannot tell from an edit).

**Decisions within the spec, recorded.**

- Signatures the spec does not give: `detachColdPlateGenerator()` returns nothing;
  `regenerateColdPlate()` returns the validation error like apply; `coldPlateCardPresentation`
  takes one `ColdPlateCardInput` (block, draft, active cell size, Adaptive flag, match flag, mesh
  flag, void refusal, notice).
- The active cell size is `voxelSize` under Uniform and the policy's `minCellSize` under Adaptive.
  Ruling 27's carried note (an Adaptive run of a 30 x 20 x 6 mm plate warns about its 2 mm cover
  while the minimum-cell hint is silent) is answered with the Adaptive note, not by guessing the
  octree's leaf sizes in the UI.
- Pattern is not an editable field (New cold plate chooses it); port diameter and first pass are
  editable parameters.
- Regenerate measures the footprint change from the replaced mesh (above), not from the block.

**Tests.**

- Acceptance test 7, `cryostudio::plate_panel_model`: default Parallel spec at 0.5 mm cells reads
  pitch "6 mm", floor "3 mm", side wall "7 mm" (also channel length "70 mm", thinnest "2 mm"), no
  error, no hint, no Regenerate; fin 0 as the draft puts `validateColdPlateSpec`'s own message,
  which names "0.5 mm", under the fin field, keeps the field at 0, and shows no readouts; fin
  0.75 mm shows the hint "The thinnest feature, 0.75 mm, spans fewer than 2 cells of 0.5 mm. Cells
  of 0.37 mm or smaller resolve it." and no error, and none at 0.3 mm cells. Also: field labels,
  units, values and limit texts; one channel hides the pitch; the serpentine notice and first-pass
  choice; the Adaptive note; Regenerate only for a mismatch with valid parameters; version 99
  read-only with its reason, and the no-plate wording; `withColdPlateField`/`withColdPlateChoice`;
  the draft kept, used as the edit base, cleared by an accepted edit, dropped by a block change and
  by Detach; through `AppState`, a refused fin-0 edit keeps the mesh pointer and the draft.
- `app::cold_plate_state` (beside 2A.3's): Detach marks, is one step "Detach cold plate", drops the
  block and notice, keeps mesh pointer, name, ports and loads, bumps the revision once, saves with
  geometry and no block, undoes and redoes, and does nothing without a block. Regenerate on a design
  whose embedded cover (3 mm) differs from the block (4 mm): mismatch reported, marks, one step
  "Regenerate cold plate", mesh byte-equal to `generateColdPlate`, bands derived, one revision bump,
  block unchanged, notice cleared, die not moved, now matching; undo restores the embedded mesh
  pointer. Footprint 80 to 100 mm: the die keeps its centre offset (to `10^{-15}` m in the float
  frame) and moves 10 mm. Sample-sentinel design: Regenerate replaces the sample, names the plate
  "Cold plate", keeps the block. Fin 0 in the file: the named error, no mark, no step, plate
  unchanged. No block: nothing. Invariant: 0.5 mm holds; a cell-size change to 2.5 mm alone gives
  the refusal ("8 enclosed channels") and `beginRunPlate` returns nullopt, publishes it and is not
  running; undo of the cell size clears it and Run starts (then cancelled); redo resets
  `plate.result` but status and Run still refuse.
- `app::geometry_document`, the sentinel case rewritten to ruling 35's rule and extended: from a
  fresh state and from a state holding a generated serpentine (a session mesh), the design loads
  with the sample as the plate (byte-equal to `generateSamplePlate()`), no re-import hint, the
  notice, clean, the block written back on save, and `stageSamplePlate` keeping plate, revision and
  block; the session mesh is replaced; lowering still gives the sample; staging the sample over a
  generated plate still replaces it and drops the block. The earlier checks of this case (no mesh,
  the sentinel as `expectedMeshName`) pinned the behaviour ruling 35 replaces.
- `cryostudio::window_staging`: `--plate-demo` of such a design, over a session cold plate, keeps
  the block, has the sample as the plate, and a save after the staging writes the block back.
- Negative controls (scratch edits, built, run, restored; `cmp` clean): `loadDesign` keeping the
  session mesh: `FAIL: sample sentinel (fresh state): the sample is the plate, with no re-import
  hint` and four more, and in `window_staging` `FAIL: ruling 35: --plate-demo keeps the generator
  block of a sample-sentinel design` and `FAIL: ruling 35: a save after --plate-demo staging writes
  the block back`; `stageSamplePlate` always replacing: `FAIL: sample sentinel (fresh state): sample
  staging keeps the plate and the block` (twice); Run not refusing: `FAIL: invariant: Run refuses
  the coarse plate` and two more; Detach and Regenerate not marking: `FAIL: detach: exactly one undo
  step, labelled Detach cold plate — Plate edit` and three more; pitch always shown and the hint at
  one cell: `FAIL: 2A.4: with one channel the pitch is hidden` and `FAIL: 2A.4 test 7: the 0.75 mm
  fin shows the two-cell hint and no error — (none)`.
- The staging path of `plate_e2e_cli.cpp`, by hand (no ctest reaches it; 2A.6 owns that
  `CMakeLists.txt`): `cryostudio --open sentinel-generator.design.json --plate-use-sample
  --save-plate-project out-e2e.design.json --run-plate --check-input-vs-lower` (the e0 sample
  design with a default Parallel block added) → `plate-e2e: check-input-vs-lower = MATCH`,
  `plate-e2e: run-plate ok=1 Tmax 261.86 K`, exit 0, and the saved plate keys end
  `meshName, meshImport, generator, geometry, channels` with `meshName` the sentinel.
  `transient_cli.cpp` calls the same `stageSamplePlate`; it was not run.

**Commands and the output relied on.**

- `ninja -C native/build/dev-linux-gcc -j 8`: no warning under `-Wall -Wextra -Werror` (no new file,
  CMake not re-run).
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::|cryostudio::(plate_panel_model|window_staging|port_placement_model|plate_lab_view_model|region_editor_model|solver_thread)$|plate::cold_plate_generator|plate::design_lower' -j 8`
  → `100% tests passed, 0 tests failed out of 59`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `f1f7afe`:
  `native build OK`, `100% tests passed, 0 tests failed out of 260`,
  `Total Test time (real) =  89.70 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-072320.log`, with `app::cold_plate_state ... Passed 0.13 sec`,
  `cryostudio::plate_panel_model ... Passed 0.01 sec`, `app::geometry_document ... Passed`,
  `cryostudio::window_staging ... Passed`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `f1f7afe`:
  `wincross compile check PASSED` (log `wincross-20261124-072458.log`, ending
  `[490/490] Linking CXX executable apps/cryoparity/cryoparity.exe`).

Absent block: a design without `plate.generator` never reaches the new code (`stageSamplePlate`
falls through to the same `setPlateMesh(sample, sentinel)` call; the Run check returns at once
without a block; the sentinel branch sits inside the generator branch of `loadDesign`), and the
battery's byte-gated goldens and e2e dumps pass unedited. Not run: the web gate (nothing under
`src/`, `validation/`, `scripts/` or the package files changed). E18-F1 row added for the
`app_state.hpp` declarations.

Not verified here: the window. Acceptance test 10 (manual, for the Windows session; launch from a
scratch folder so no `imgui.ini` lands in the repository), Plate Lab:

1. Geometry > New cold plate > Parallel: 8 bores and two port bands in the 3-D view; the "Cold plate
   parameters" card shows Length 80, Width 60, Height 10, Channel count 8, and the readouts pitch
   6 mm, floor 3 mm, side wall 7 mm; the Channels card's Auto-propose, Clear and port fields are
   disabled with "Detach the generator to edit ports".
2. Run and note Tmax.
3. Set Cover thickness to 5, press Tab: the view rebuilds; Run: Tmax changes.
4. Set Channel count to 10, Tab, Run: 10 bores, Tmax changes.
5. Ctrl+Z twice: 8 bores and a 3 mm cover again; the card follows.
6. Save, close, reopen: the same values.
7. Set Fin thickness to 0, Tab: the error naming 0.5 mm shows under the field, the field keeps 0,
   the plate is unchanged; Ctrl+Z has no new step. Set it back to 2: the error goes, and the result
   of step 4's run is still shown (no "Edit cold plate" step is added: Ctrl+Z goes back to 8 bores).
8. New cold plate > Serpentine: the card shows the Uniform/lower-bound notice and a First pass
   choice; Run finishes without CHANNEL_PORT_LEAK.
9. Not in the spec's script: Detach: the card goes, the port tools return with the bands; Ctrl+Z
   brings the card back. With Method Uniform and voxel size 2.5 mm on a Parallel plate, the card
   shows the "8 enclosed channels" refusal and Run publishes it instead of solving; voxel size
   0.5 mm clears it.
10. Not in the spec's script: open a saved generator design after editing its `coverThickness` by
    hand: the mismatch notice and Regenerate show; Regenerate rebuilds the plate and the button
    goes.

Also not verified: the window build on Windows and the battery on the owner's Windows build; the
`transient_cli.cpp` staging path (same call as the e2e path, not executed).

#### 2A.4 review round 1 — E18 ruling 39 (2026-11-24)

The first review escalated `stageSamplePlate`, `ColdPlateGeneratorStatus` with
`coldPlateGeneratorStatus() const`, and the refusal in `beginRunPlate` and `beginRunPlateLoop`;
ruling 39 accepts all three and set five items. Commits: merge `43fea08`, code `b7968b4`, then this
docs-only evidence commit.

- (iv) Merge of `agent/e17-e18-integration` (`13b9df1`) as `43fea08`. Conflicts: the
  `beginRunPlate` doc comment in `app_state.hpp` (now both 2E.2's "returns `plateRunInputs()` plus
  its generation-owned claim" and this step's refusal sentence), the E18-F1 table in the kickoff
  and the evidence sections of this file (both sides kept; no repeated heading or step row).
  `app_state.cpp` merged without a conflict: `beginRunPlate` builds its request from
  `plateRunInputs()`, `refuseGeneratedVoidsAtRun` runs after `startEngineJob` computes the claim
  and before `engineCoordinator` takes it, and `plateRunInputs()` is const and never refuses.
  `beginRunPlateLoop` keeps the same order.
- (i) `coldPlateEditOutcome(block, attempted)` in `plate_panel_model`: Unchanged when every choice
  and count is equal and every length is within one picometre of the stored one (a value typed back
  from its mm display can differ from the stored double in the last bit); Apply otherwise and for
  an absent or unreadable block. `drawColdPlateCard` calls no mutator for Unchanged and drops the
  refused draft. `cryostudio::plate_panel_model`: the stored fin typed back over the refused draft,
  the stored spec itself and a last-bit change of a length are Unchanged; a changed length, count
  and choice are Apply; no readable block is Apply.
- (ii) `loadDesign`'s sample-sentinel notice: a readable block whose parameters generate keeps
  "Regenerate rebuilds the plate from the parameters"; an unreadable block says the sample is used
  and the parameters are kept and written back on save; parameters that cannot generate say the
  sample is used and give the generator's error. Neither of the last two names Regenerate.
  `ColdPlateCardInput::plateIsSample` (a mesh, no import, `meshName` the sentinel): the read-only
  reason then ends "the procedural sample plate the design names is used" instead of the parser's
  "the embedded mesh is used". Tested in `app::geometry_document` (three notices) and
  `cryostudio::plate_panel_model` (the reason).
- (iii) `plate_viewport_model.hpp`: the `channelsAuthorable` comment says
  `makePlateViewportGeometry` sets it to `!generatorActive`, `plate.generator.has_value()`.
- (v) `plateSweepRefusal` returns `coldPlateGeneratorStatus().voidRefusal` for a generated plate
  that fails the invariant, so `SweepRunner::create` refuses with Run's text and no point is
  submitted (see the deviation below). `cryostudio::sweep_runner`, `generatedVoidRefusal`: a
  Parallel plate at 0.5 mm cells is not refused for voids; at 2.5 mm cells every plate field is
  refused with exactly the status text, `create` returns no runner with that refusal and leaves
  `plate.result` and the revision alone, `beginRunPlate` refuses the same state with the same text,
  and after Detach the refusal is gone. Negative control: with the check disabled the case fails
  6 of 407 checks; restored.
- Deviation (v): the ruling asks for the runner's existing way of recording a refused point. No
  plate sweep field moves the geometry, the cell size or the ports, so the snapshot taken at start
  is the state of every point and the check gives one answer for all of them. Marking every point
  Failed at `create` would not reach the headless `--sweep` exit code (`sweep_cli.cpp` counts a
  point as failed only through `sweepPointsSettled`, which the controller fills while admitting,
  so the command would exit 0 with every point failed), and changing `sweep_cli.cpp` or
  `window_async_controller.cpp` is outside the step. The refusal therefore uses the runner's plate
  refusal path (`plateSweepRefusal`, as for solve-for and a coupled pool): the sweep is refused with
  the same text, nothing is submitted, and the CLI prints `sweep: refused: <text>` and exits 1.
  `sweep_runner.hpp`'s overview comment lists the new refusal (comment only).
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` on `b7968b4`:
  `native build OK`, `100% tests passed, 0 tests failed out of 263`, `native ctest gate PASSED`
  (log `native-ctest-20261124-111537.log`, with `cryostudio::sweep_runner ... Passed`,
  `app::cold_plate_state ... Passed`, `app::geometry_document ... Passed`,
  `cryostudio::plate_panel_model ... Passed`, `cryostudio::window_staging ... Passed`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` on `b7968b4`:
  `wincross compile check PASSED` (log `wincross-20261124-111642.log`, ending
  `[657/657] Linking CXX executable apps/cryostudio/cryostudio_design_lower_jet_test.exe`).
- Not run: the web gate (nothing under `src/`, `validation/`, `scripts/` or the package files
  changed). Not verified: the window (test 10 above; step 7 now also checks that typing the value
  back adds no step and keeps the result).
- E18-F1: the row lists every `app_state.hpp` declaration the step adds (checked against
  `git diff agent/e17-e18-integration -- native/libs/app/include/cryo/app/app_state.hpp`):
  `detachColdPlateGenerator`, `regenerateColdPlate`, `stageSamplePlate`,
  `ColdPlateGeneratorStatus` and `coldPlateGeneratorStatus`; the rest are doc comments.

### 2F.2 — 2026-11-24

Spec 2F, build step 2 ("Panel model"). Branch `agent/e18/2f.2-loop-panel-model`, code commit
`359a6ac`. An earlier agent on this step left uncommitted work in `loop_panel_model.{hpp,cpp}`;
it was read against the spec, kept as it stood (it compiled warning-free and matched the spec's
data model), and finished with the tests and the test target's link line.

What the step adds (`native/apps/cryostudio/ui/platelab/loop_panel_model.{hpp,cpp}`):

- Pure transitions `enableChillerLoop(ui, stash)` and `disableChillerLoop(ui, stash)` as the
  spec's data model words them. The stash is the caller's (`std::optional<cryo::SinkSpec>`);
  2F.3 keeps it in `PlateLabUiState` (`chillerSinkStash`); 2F.5 resets it in
  `afterDocumentReplaced`. Undo of an enable that consumed the stash does not refill the stash
  (the stash is outside the history, as the spec requires); redo restores the sink.
- `loopCoolantOptions()` (one row per `cryo::coolantLibrary()` row, each with an explicit spec;
  INCOMP solutions at 30 %), `loopCoolantCustomRow()`, `loopCoolantLabel(ui)`.
- Setters taking `AppState&` (`setChillerLoop`, `selectLoopCoolant`,
  `setLoopCoolantMassFraction`, `addLoopPump`, `setLoopPumpKind`, `setLoopPumpNumber`,
  `setLoopPumpHeatToFluid`, `addLoopLine`, `removeLoopLine`, `setLoopLineNumber`,
  `setLoopSinkKind`, `setLoopSinkNumber`). Each is a user mutator per E17 rulings 32 and 38:
  `markUserEdit(label)`, one `plate.loop` write, one `markPlateInputChanged()`. Unchanged ⇒
  nothing; a sub-object that would not survive the design-file writer and parser ⇒ refused with
  the matching `secondaryLoopIssues` text, nothing written or marked.
- `presentLoopChillerCard(st)` (toggle, hidden inlet fields, "Pump discharge pressure", the
  D-E15-11 datum note, the ignored-objects note, and Fluid/Pump/Lines/Chiller views whose issues
  are `st.secondaryLoopIssues()` split by section) and `presentLoopApplyButtons(loop)`.

E18 ruling 38's note: a `plate.loop.fluid` object that `parseCoolantFluidSpec` drops cannot be
committed through the panel. Every setter round-trips each changed sub-object through
`coolantFluidSpecToOjson` and `parseCoolantFluidSpec` (and the lines, pump and sink
equivalents) before it writes; `droppedFluidIsRefused` in `loop_panel_model_test` shows a custom
fluid without T0/rho0/cp0/k0/mu0 and a NaN mass fraction refused with the fluid unchanged.

Tests:

- `cryostudio::loop_panel_model`: `chillerToggleRules` (test 2: first enable gives a setpoint at
  `temperatureManual`, `{coolprop, Water}`, `{fixedFlow, mdot 0.02}`, Manual, SinglePhase;
  off/on restores 250 K; an authored MCA fluid and curve pump stay equal), `everyFluidRowIsExplicit`
  (test 5), `panelAuthoringReproducesFixture` (test 6: the setpoint fixture with
  `fluid`/`lines`/`pump`/`sink` removed, authored through the setters, `serializeDesign()`
  parsed; its `plate.loop` equals the fixture's as JSON values), `settersAreOneUndoStep`,
  `droppedFluidIsRefused`, `cardAndButtonViews`.
- `app::app_state`: `chillerLoopToggleIsOneUndoStep` (test 3, toggle cases).

Commands, on the committed tree `359a6ac`:

```
ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::loop_panel_model' --output-on-failure
  1/1 Test #219: cryostudio::loop_panel_model .....   Passed    0.00 sec
ctest --test-dir native/build/dev-linux-gcc -R 'app::app_state$' --output-on-failure
  1/1 Test #151: app::app_state ...................   Passed    0.32 sec
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native
  native build OK
  100% tests passed, 0 tests failed out of 263
  Total Test time (real) =  76.93 sec
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-111300.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4
  wincross compile check PASSED
```

The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files
changed. No [F]-owned header changed, so no E18-F1 row.

Recorded deviations:

- Test 3's toggle cases live in `app::app_state` as the spec says, but a `libs/app` test cannot
  link the shell's `loop_panel_model`, so each gesture there repeats what `setChillerLoop` does
  (mark, transition, one revision bump) inside one transaction. The real setters run through the
  same document history in `cryostudio::loop_panel_model` (`settersAreOneUndoStep`). The history
  test needed the chiller edit between the toggles to be a marked step of its own: an edit made
  outside a transaction without a revision bump is not captured (the store contract), so it is
  not a valid test step.
- Test 3's "on the cycle fixture" is the seeded chiller graph (`seedChillerGraph`) that the
  2F.1 and M3 tests use, not a file load; the Apply case is step 2F.6.
- The mass-fraction setter refuses only values outside (0, 100) %; CoolProp's fitted range is
  checked by the run and by 2F.5's preview, which own PropsAPI.
- Test 3's toggle cases perform the three actions (enable, edit, disable) and then undo three
  times (one step each), instead of undoing after each action.
- `cryostudio_loop_panel_model_test` also gets `CRYO_LOOP_SETPOINT_FIXTURE` (the fixture path)
  as a compile definition for test 6.

Review fixes (should_fix and notes of the first review). The Pump view gains `showHeatToFluid`
(`curve || heatToFluid set`), so a fixed-flow pump that kept heatToFluid (switched from a curve,
or loaded) still shows the control while its Run-blocking Pump issue stands; the other kind's
numbers stay kept. `setLoopCoolantMassFraction` now does nothing for a pure INCOMP fluid (no
fraction). New test `heatToFluidStaysReachable` covers both. Gates re-run on the fix commit `c273c4a`:

```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native
  100% tests passed, 0 tests failed out of 263
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-112203.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4
  wincross compile check PASSED
```

Not verified: nothing is drawn (the renderer is 2F.3), so no string has been seen in a window.

### 2D.7 — 2026-11-24

Branch `agent/e18/2d.7-ui-notes-docs`, cut from `agent/e17-e18-integration` at `49784c8`, on this
Linux aarch64 machine. No pull request yet: the orchestrator opens it after review. Code commits
`1f0c220` (chip, split row, units, export rows, manifest and web tooltip) and `468d30f` (the items
[F] ruling 37 carried here); `f4d428f` is the documentation; the last commit on the branch is the
docs-only evidence commit. The phase-2 adversarial review that precedes gate γ is the
orchestrator's and is not recorded here.

**Change-table rows of this step** (spec 2D build step 7, written before any edit):
`results_panel_model.cpp` (chip, tooltip, split-row helper, ΔP column text) with its header,
`results_panel.cpp` (column header 'ΔP (kPa)' to 'ΔP'), `results_panel_model_test.cpp` (new chip,
split row only for single-phase), `export_tables.cpp` and `export_tables_test.cpp` (the three
`plate_summary` rows, test 6), `docs/export-formats.md`, `src/ui/platelab/bathStringParity.json`
(delete the chip entry), `src/ui/platelab/resultsPanelModel.ts` (one tooltip sentence),
`docs/design/sp-duct-model.md` (new), `docs/PLAN-v2.md` (dated amendment), `docs/PLAN-E7-kickoff.md`
(D-E7-8 annotation) and `docs/RELEASE-NOTES.md`. From [F] ruling 37: (a)
`plate_e2e_coolant.cmake`, (b) this file's 2D.6 entry, (c) `source_body_test.cpp`, (d)
`singlephase_golden_test.cpp`, (e) `json_adapters.hpp`, (f) a floored Adaptive case, placed in
`plate_cli_json_test.cpp` beside the Uniform one. Not this step: every engine file (no native
result changes), every golden and fixture, the [F] ruling texts (item (g)). No [F]-owned contract
header changed, so no E18-F1 row.

**What was built.**

- Chip and tooltip (`results_panel_model.cpp`). A single-phase result's accuracy chip reads
  "single-phase h: developing laminar, duct shape". The tooltip is `kDuctModelTooltip` from
  `duct.hpp`, unchanged (model, uncertainty, the lower-bound sentence of D-E18-5), followed by
  " Single-phase engine <v>.", where `<v>` is the result's own stamp: `channelsEngineVersion` when
  present (Adaptive), else `provenance.engineVersion` on a Uniform result, else the compiled
  `E7_SP_ENGINE_VERSION`. The renderer shows it through the panel's wrapped tooltip, because the
  text is long. Two-phase and supercritical chips are unchanged.
- Split row. A row "ΔP split" directly after "Total ΔP" gives `friction <x> Pa · ports <y> Pa ·
  acceleration <z> Pa` for the channel with the highest ΔP (the first on a tie), with a tooltip
  naming that channel and its ΔP. It reads the parts through the new public helper
  `channelDpSplit(const ChannelResult&)`, which returns the three `dPParts` values with their
  export quantity and panel label, or nullopt when the channel has no `dPParts`; it computes
  nothing. Where the highest-ΔP channel has no `dPParts` (floored or clamped single-phase,
  two-phase, supercritical) there is no row and no other channel stands in, so a floored channel
  keeps its `CHANNEL_MARCH_PRESSURE_FLOOR` warning and shows no split (rulings 30(c), 37).
- Channel-table units. `PlateChannelTableRow::deltaPKpa` is renamed `deltaP` and carries its unit:
  `fmt(dP, 1) + " Pa"` below 999.95 Pa, `fmtDeltaP` (kPa) from there, so a waterblock channel reads
  "63.5 Pa" where it read "0.1". The column header is "ΔP".
- Export. `plateSummaryCsv` writes `channel<id>,dP_friction|dP_ports|dP_accel,<kPa>,kPa,` directly
  after each channel's `length` row, through `channelDpSplit`, only where `dPParts` is present.
  Additive: the format line stays `cryostudio-export-1`.
- Web. `bathStringParity.json` drops "single-phase h: fully-developed laminar (conservative)" and
  "ΔP (kPa)" (see the deviations); `resultsPanelModel.ts`'s single-phase tooltip gains "The desktop
  app models duct shape, entrance length and port losses, so it gives a different single-phase h
  and pressure drop for the same design." The web chip, engine (`e7-sp-0.3.0`) and goldens are
  unchanged.
- Ruling 37 items. (a) The ceiling failure message names "the 1200 W twin (2 x 600 W at
  0.04 kg/s)". (b) A dated correction line under the 2D.6 entry. (c) The older `Qout` paragraph in
  `source_body_test.cpp` is kept as history under a SUPERSEDED marker that points to the RE-PINNED
  paragraph; comments only. (d) The self-golden header says the byte gate is applied on every
  machine and that whether Windows reproduces the bytes is not known yet. (e) `to_json` and
  `from_json` for `ChannelDpParts` are declared in `json_adapters.hpp`, and the `.cpp` comment that
  called them file-local is updated. (f) `plate_cli_json` case (3b): the Adaptive box channel of
  case (3) drops 1522.3 Pa (ports 1177.8 Pa) unfloored; with a 1000 Pa inlet the run is `ok`, the
  channel stops at the 500 Pa floor (`dP` exactly 500), `CHANNEL_MARCH_PRESSURE_FLOOR` is raised,
  `dPParts` is absent from the result and from the dump, and `channelsEngineVersion` is still
  stamped.
- Documents. `docs/design/sp-duct-model.md` (model, check values, uncertainty, sources, code map,
  not verified); the release-notes entry with the changed numbers (Waterblock golden, E15
  walkthroughs); the PLAN-v2 amendment "E18 2D: the native single-phase duct model supersedes
  D-E7-8 natively" citing D-E18-6, D-E18-2, D-E18-5, D-E18-8 and D-E18-10; the dated D-E7-8
  annotation in `PLAN-E7-kickoff.md`; the split rows and the `;channels=` rule in the export
  contract. `docs/user` does not exist yet (1D.3 creates it), so no guide quotes the old chip or
  "ΔP (kPa)" and none was updated; `cryostudio::help_docs` is not affected.

**Acceptance tests.**

- Test 6, plate summary split rows (`cryostudio::export_tables`): on a single-phase result whose
  channels 0 and 7 carry the self-golden's parts and channel 3 is floored, each of channels 0 and 7
  has `dP_friction`, `dP_ports`, `dP_accel` rows in kPa directly after its `length` row, each value
  exactly the stored part divided by 1000, summing to the channel's `dP` row within `10^{-4}` kPa;
  channel 3 has none and its `length` row is followed by channel 7's `mdot`; removing the six rows
  gives byte for byte the summary of the same result without `dPParts`; the format line is
  `cryostudio-export-1`; the two-phase and supercritical summary has no split row. Passes.
- Test 9, results presentation (`cryostudio::results_panel_model`, `cryostudio::bath_string_parity`
  and the web `bathStringParity.test.ts`): new chip only for single-phase (two-phase and
  supercritical keep theirs); tooltip equals `kDuctModelTooltip` plus the version, read from the
  stamp (two sentinels); split row for the highest-ΔP channel, after Total ΔP, values
  "friction 30.5 Pa · ports 29 Pa · acceleration 3.9 Pa", `channelDpSplit` parts summing to the
  channel's `dP` within 0.1 Pa; no row for a floored highest-ΔP channel, whose warning stays; Pa and
  kPa at the 999.94 / 999.96 Pa boundary; the manifest gate green on both sides.
  `results_panel.cpp` holds no chip or split text (`grep -n "developing laminar\|split\|friction"`
  on it prints nothing). Passes.
- Test 7, other paths unchanged: the whole native battery passes with no engine file, golden or
  fixture changed (`ctest -L plate` is 59 tests and `-L app` 142, all inside the battery), and the
  web gate passes with no web expected file changed (below). Passes.
- Test 11, manual GUI check: not run; this machine cannot drive the app window. Not verified. For
  the owner's Windows machine (PowerShell, PATH as in `CLAUDE.md`, from `native/` after
  `cmake --preset dev-w64devkit-full` and `ninja -C build\dev-w64devkit-full`), run
  `build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe`, then:
  1. Plate Lab, Load design preset "Waterblock" (it opens on Adaptive); Run.
  2. Read the accuracy chip under the channel table: "single-phase h: developing laminar, duct
     shape". Hover it: the tooltip gives the uncertainty, says turn and header losses are not
     included, and ends "Single-phase engine e7-sp-native-1.0.0.". Read the "ΔP split" row under
     Total ΔP: its three parts add up to the ΔP the channel table shows for the channel its
     tooltip names (within the 0.1 Pa display rounding); the table's ΔP cells carry a unit.
  3. Double the mass flow on the Channels card; Run. The ports part rises by a factor of 3.6 to
     4.4.
  4. Switch Discretization to Uniform; Run. The chip reads the same.
  5. Run step 1 in the previous release's `cryostudio.exe` (before 2D). Its T max is higher than
     step 1's.

  Passes when every check above holds. Record the values and the result in this file.

**Negative controls** (each applied alone to the committed code with a scratch script that edits,
rebuilds, runs the named test and restores the file; the restored tree builds and passes):

| Mutation | Test | Result |
| --- | --- | --- |
| Export writes no split rows | `cryostudio::export_tables` | 10 FAIL lines (rows not after `length`) |
| Export writes the parts in Pa under the kPa unit | `cryostudio::export_tables` | 9 FAIL lines (value and sum) |
| Export writes the rows before `length` | `cryostudio::export_tables` | 5 FAIL lines |
| Panel picks the highest-ΔP channel that has parts | `cryostudio::results_panel_model` | "a floored highest-dP channel shows no split row" fails |
| Table back to `fmtDeltaP` only | `cryostudio::results_panel_model` | the Pa and boundary checks fail |
| Adaptive keeps the split on a floored channel (`!fluid.pressureFloored` dropped) | `cryostudio::plate_cli_json` | "adaptive sp floored: no dPParts" and the dump-key check fail |
| Tooltip without the version | `cryostudio::results_panel_model` | 3 checks fail |
| Old chip text | `cryostudio::results_panel_model` | 3 checks fail |

**Commands and output relied on.**

- `ninja -C native/build/dev-linux-gcc -j 8`, then
  `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(results_panel_model|plate_cli_json|bath_string_parity|export_tables)$' --output-on-failure`:
  `100% tests passed, 0 tests failed out of 4`; `-V` on `cryostudio::plate_cli_json` prints
  `adaptive sp ch0: dP 1522.33937 Pa = friction 344.563472 + ports 1177.76766 + acceleration 0.00824125577`
  and `adaptive sp floored ch0: dP 500 Pa, no dPParts`.
- `npx vitest run src/ui/platelab/bathStringParity.test.ts src/ui/platelab/resultsPanelModel.test.ts`:
  `Test Files  2 passed (2)`, `Tests  219 passed (219)`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` on `f4d428f`:
  `native build OK`, `100% tests passed, 0 tests failed out of 260`,
  `Total Test time (real) =  58.19 sec`, `native ctest gate PASSED` (log
  `.gate-logs/native-ctest-20261124-072947.log`, with `cryostudio::results_panel_model`,
  `cryostudio::export_tables`, `cryostudio::bath_string_parity`, `cryostudio::plate_cli_json`,
  `cryostudio::export_stamp`, `plate::singlephase_golden_test`, `plate::source_body` and
  `cryostudio::plate_e2e_coolant_ceiling` passing). No rerun was needed.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` on `f4d428f`:
  `wincross compile check PASSED` (log `.gate-logs/wincross-20261124-073054.log`).
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 web` on `f4d428f`:
  typecheck and lint clean, `Test Files  135 passed (135)`, `Tests  2070 passed (2070)`,
  `All 48 goldens match. ✓`, `web gates PASSED` (log `.gate-logs/gates-web-20261124-073054.log`).
  `git diff 49784c8 -- validation/golden/expected/wasm-cpu src/engine` is empty: no web expected
  file and no web engine file changed, and the web engine stays at `e7-sp-0.3.0`.

**Choices and deviations** (also in the report):

- `fmtDeltaP` prints kPa only, so the spec's "split row and per-channel ΔP use fmtDeltaP" and its
  "ΔP in Pa or kPa" cannot both hold. The panel model uses a local `fmtChannelDeltaP`: Pa below
  999.95 Pa, `fmtDeltaP` from there. `units.hpp` is not changed, and "Total ΔP" keeps `fmtDeltaP`
  (kPa), as the spec names only the channel table and the split row.
- The manifest also loses "ΔP (kPa)": the spec renames that native column header, and the native
  half of the parity gate fails while the manifest lists a string no native source contains. The
  web header is unchanged. The spec lists only the chip entry.
- `PlateChannelTableRow::deltaPKpa` is renamed `deltaP`, since it now carries a unit; the existing
  check `deltaPKpa == "12.3"` in `results_panel_model_test.cpp` becomes `deltaP == "12.3 kPa"`, the
  spec's intended change of that column, and the E7β chip check takes the new chip text (the spec's
  ":1184" row).
- `docs/export-formats.md` does not exist yet: 1C moves its draft there in a later step. This step
  edits the draft, `docs/specs/drafts/docs/export-formats.md`, which `export_tables.hpp` names as the
  byte contract.
- `docs/design/e7-noncycle-status.md` ("Status row with command-verified evidence") is in the
  spec's change table but neither in the 2D.7 milestone line nor in this step's task; it is not
  edited.
- The split row's label and value text are composed in the model ("ΔP split", the three labels);
  the spec names the row but not its words.

Not verified here: acceptance test 11 (manual GUI, steps above); how the chip tooltip and the split
row look in a running window; every per-environment pin of 2D.5 and 2D.6 on Windows (unchanged by
this step: no native result moved, the self-golden and the E15 SHAs are as 2D.6 left them, and
`plate::singlephase_golden_test` still passes on its byte match).

Review fixes, 2026-11-24 (2D.7, first review, docs only; no code, test, golden or fixture changed, so
the gate logs of `f4d428f` still stand for the code): `sp-duct-model.md` Sources and "Not verified"
now say that no citation detail (authors, titles, journals, volumes, pages, article numbers, years)
was checked against the publications, and that the Lévêque coefficient, the 3/2 mean and `n \approx 5`
are given in the spec as coming from the 2002 paper and were not checked here; the claim "checked
through the 2002 paper and Shah's 1978 correlation" is removed. The release note now says the Windows
confirmation of the Linux aarch64 pins has not been done yet. The part "ports" is written `29 Pa` in
the release note and in `sp-duct-model.md`, as the panel shows it. Open for the orchestrator at merge:
the web channel-table header "ΔP (kPa)" is no longer pinned against the native one; and whether
`docs/design/e7-noncycle-status.md` gets its 2D row in a later records commit or is ruled dropped.

### Wave 14 merge on Linux aarch64 (2026-11-24)

2E.2b (PR #133), 2E.3 (PR #134), 2A.4 (PR #136), 2F.2 (PR #137) and 2D.7 (PR #138) merged into `agent/e17-e18-integration`, with 1C.6 of E17 ([F] ruling 40). On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 265` (log `native-ctest-20261124-115052.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- `gates.sh web`: 135 test files and 2070 tests passed; all 48 goldens match (log `gates-web-20261124-115257.log`). It was run because 2D.7 changed two files under `src/`.

Conflicts outside the append-only documents: the 1C.6 merge, in three files, and the header comment of `export_tables_test.cpp` in the 2D.7 merge; both sides are kept in each (E17 ruling 41 gives the detail and the join of 1C.6 with 2E.2b). The union merge left no repeated section or row in this file.

The web gate had not been run for several earlier merges that changed `native/libs/app/src/app_state.cpp`, a file one web test reads (E17 ruling 43 lists the native files web tests read and corrects the rule). This run covers those changes as they stand.

### 2F.3 — 2026-11-24

Spec 2F, build step 3 ("Authoring renderer"). Branch `agent/e18/2f.3-loop-renderer`, code commit
`bcf0589`. The step names no acceptance test of its own; test 12 (the engineer walkthrough, the
owner's) covers it.

What the step adds:

- `native/apps/cryostudio/ui/platelab/loop_panel.cpp`: `drawLoopChillerToggle` (the "Chiller loop"
  checkbox through `setChillerLoop` with `PlateLabUiState::chillerSinkStash`, and the
  kept-but-ignored note), `drawLoopFluidSection`, `drawLoopPumpSection`, `drawLoopLinesSection`
  (with `drawLoopLine` per end), `drawLoopChillerSection` and `drawLoopChillerSections` (the four in
  order, then the card message). With the chiller loop on, the source radio, refrigerant, phase, mass
  flow and inlet temperature/quality are not drawn; the pressure is drawn alone under the model's
  `pressureLabel` ("Pump discharge pressure") with the D-E15-11 `datumNote`. Every string, issue and
  visibility flag is the view's; every write is a `loop_panel_model` setter (`markUserEdit`, one
  `plate.loop` write, one revision bump). The "Custom…" row is listed but disabled until 2F.4.
- `loop_panel_model` additions (things the renderer would otherwise decide):
  `LoopNumberField::clearable` (false only for the mass fraction), `resolveLoopFieldBlur(raw, shown,
  field)` (Unchanged / Invalid / Clear / Commit; strtod prefix, the parseFloat rule of the plate
  NumberField), `loopPumpKindAt` / `loopSinkKindAt` (combo row to kind), and `LoopCardMessage` with
  `recordLoopCommit` / `visibleLoopCardMessage` (a refusal or the disable notice is shown only while
  the `plateInputRevision` it was recorded at stands).
- `plate_lab_view_model.hpp`: `PlateLabUiState` gains `chillerSinkStash` and `loopCardMessage`
  (non-persisted UI state). 2F.5 adds the reset of both to its `afterDocumentReplaced` work.

Model case added to `cryostudio::loop_panel_model`: `rendererSupport`. It pins the blur verdicts
(unchanged text, empty over absent, empty over authored, empty over a non-clearable field, no
number, a number prefix after spaces, a value over an absent key), the kind rows, and then runs the
renderer's field path (blur verdict, then the setter only on Commit or Clear, inside one
`beginDocumentEdit`/`commitDocumentEdit` transaction) on a real document history: a supply-line
length committed on blur is exactly one undo step (label "Edit loop lines") and one revision; the
same value again, an invalid text, an empty optional key, a refused bore (0 mm) and an emptied
length (refused) are each no step and no revision; setting then clearing the heat gain are one step
each; the refusal text is visible until the next edit; the disable notice is visible until the undo
of the disable.

Commands, on the committed tree `bcf0589`:

```
ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::loop_panel_model' --output-on-failure
  1/1 Test #219: cryostudio::loop_panel_model .....   Passed    0.01 sec
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native
  native build OK
  100% tests passed, 0 tests failed out of 266
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-122436.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4
  wincross compile check PASSED
```

The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files
changed. No [F]-owned header changed, so no E18-F1 row. No engine file changed (test 10).

Recorded deviations:

- The spec lists four new `PlateLabUiState` fields; this step adds `chillerSinkStash` (one of the
  four) and one more, `loopCardMessage`, so a refusal or the disable notice outlives the frame it was
  returned in. 2F.5's reset should cover it too.
- Optional loop keys need a "clear", which `plateNumberField` (a `double`, no empty state) cannot
  give; the card uses its own field helper over the same `plateFieldDraft` drafts, and the blur
  decision lives in the model (`resolveLoopFieldBlur`), not in the renderer.
- With the chiller loop on, the pressure field is drawn whatever the inlet source (a loaded
  fromCycle source with a sink shows the existing blocker in the Chiller section, as the edge cases
  say); the remaining inlet fields are not drawn.

Not verified: nothing was drawn or seen in a window (no display session here; test 12 is the
owner's walkthrough on Windows): the layout, the field widths, the combo behaviour, the hidden
fields and every string on screen. The existing topology, pressure and inlet fields still write
`plate.loop` directly (their undo comes from the plate-authoring rule, unchanged by this step).

### 2F.4 — 2026-11-24

Spec 2F, build step 4 ("Custom-fluid editor"). Branch `agent/e18/2f.4-custom-fluid-editor`, code
commit `d4b8bf6`.

What the step adds:

- `native/apps/cryostudio/ui/platelab/coolant_fluid_editor_model.{hpp,cpp}` (new, ImGui-free):
  `CustomFluidDraft` (every member present IFF typed or loaded, SI), `customFluidDraftFrom`
  (a custom fluid's members verbatim, explicit zeros kept; any other fluid gives the empty
  draft), `setCustomFluidValue` (SI) / `setCustomFluidShown` (°C for T0 and freezeT, mPa·s for
  mu0), `setCustomFluidLabel` (blank clears; cut to the parser's 79-byte limit),
  `customFluidMissing`, `customFluidSpec` (nullopt until T0, rho0, cp0, k0 and mu0 are all set;
  name "custom"), `customFluidAnchorK` / `customFluidAnchorName` (setpoint supplyT, evaporatorUA
  Tsat, otherwise the authored inlet temperature; a fromCycle sink is named as anchoring at the
  solved Te), `customFluidVerdict` (`buildCustomCoolantTable` over [anchor, anchor + 10 K],
  `kCustomFluidCheckSpanK`, the prep's minimum span; a refusal is "<CODE>: <message>"; a clip is
  a note; the ceiling line from `customCoolantCeiling`; a reload round-trip through
  `coolantFluidSpecToOjson` / `parseCoolantFluidSpec`), `presentCustomFluidEditor` (title, model
  line, name box, ten fields as `LoopNumberField`s, span line, verdict, Use / Cancel) and
  `commitCustomFluid` (user mutator "Edit coolant": a draft whose verdict fails is refused with
  the verdict's message and nothing is written, marked or advanced; the stored fluid again is
  nothing; otherwise one mark, one write, one revision; the editor closes on success).
- `loop_panel.cpp`: the "Custom…" row is live and opens the editor on the current fluid;
  `drawCustomFluidEditor` draws the view (field blur through `resolveLoopFieldBlur` into the
  draft only; Use disabled while the verdict fails; a commit goes through `recordCommit`).
- `plate_lab_view_model.hpp`: `PlateLabUiState::customFluidDraft` (nullopt = editor closed).
  The reset in `afterDocumentReplaced` is 2F.5's.
- `plate_panel_model.cpp`: the channels Custom hint now reads "Custom constants + slopes about
  T0. The custom-fluid editor is on the Loop card (Fluid, Custom…) and edits the loop's coolant;
  edit this channels fluid in the design file." No web test or manifest pins it (`grep` for the
  old and new text under `src/` finds nothing).
- `CMakeLists.txt`: the editor model in the WP-A0 foreach list; the new target
  `cryostudio_coolant_fluid_editor_model_test` (cryo_app, cryo_coolant, `libs/core/src`, the
  fixture path as `CRYO_COOLANT_CUSTOM_CONST_FIXTURE`).

No CoolProp call and no solver-thread call on the UI thread (the builders are cryo_coolant's
CoolProp-free ones); the property preview is 2F.5.

E18 [F] ruling 38. A file whose `plate.loop.fluid` object `parseCoolantFluidSpec` drops loads
with the loop fluid absent, so the user sees the Fluid combo read "<inlet fluid> (legacy: taken
from the inlet name)" with the hint "No fluid object: the loop takes the HEOS liquid named by the
inlet fluid…", and no Fluid issue. Opening "Custom…" shows an empty draft with "Enter T0, ρ0,
cp0, k0 and μ0: the fluid is kept as a draft…" and Use disabled. `commitRules` in the new ctest
shows that draft refused (nothing written, no undo step, no revision, draft kept), a complete
draft refused at a 315 K setpoint with COOLANT_TABLE_INVALID the same way, and the valid draft
at 300 K committed as exactly one undo step ("Edit coolant") that undo removes.

Tests (`cryostudio::coolant_fluid_editor_model`, new, CoolProp-free):

- `specEqualsFixture` (test 7, first case): the fixture's values entered field by field (mu0
  through the mPa·s route) give `spec == parseCoolantFluidSpec(fixture.fluid)`, name "custom",
  slopes absent; verdict at 300 K passes; no ceiling (no negative slope).
- `negativeSlopeCeiling` (test 7, second case): rhoSlope −50: ceiling exactly 320 K, printed
  "320.00 K"; at 300 K no message; at 315 K the message contains COOLANT_TABLE_INVALID.
- `draftRules`, `anchorAndView`, `commitRules` (above).
- `cryostudio::plate_lab_view_model`: `customFluidDraft` defaults to nullopt; unmount drops it.

Negative control: `kCustomFluidCheckSpanK` set to 1 K made five checks fail (among them "anchor
315 K: the text contains COOLANT_TABLE_INVALID"); restored before the commit.

Commands, on the committed tree `d4b8bf6`:

```
ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(coolant_fluid_editor_model|plate_lab_view_model|loop_panel_model|plate_panel_model|bath_string_parity)' --output-on-failure
  100% tests passed, 0 tests failed out of 5
ctest --test-dir native/build/dev-linux-gcc -R "<acceptance test 10 regex>"
  100% tests passed, 0 tests failed out of 21
npx vitest run src/ui/platelab/platePanelModel.test.ts src/ui/platelab/bathStringParity.test.ts
  Test Files  2 passed (2)
  Tests  205 passed (205)
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native
  native build OK
  100% tests passed, 0 tests failed out of 267
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-123821.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4
  wincross compile check PASSED
```

The two vitest files were run because they read `plate_panel_model.cpp`; the full web gate was
not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed. No
[F]-owned header changed, so no E18-F1 row. No engine file changed (test 10; no `native/libs`
diff).

Recorded deviations:

- The commit is `commitCustomFluid` in the editor model, not a new `loop_panel_model` setter:
  `selectLoopCoolant` keys "unchanged" on kind and name, so it cannot replace one custom fluid
  with another, and `loop_panel_model.{hpp,cpp}` are not in this step's file list. It follows the
  same user-mutator contract (one `markUserEdit("Edit coolant")`, one write, one revision) and
  the same reload round-trip rule; the 2F review may move it into `commitLoop`.
- The editor commits on an explicit "Use this fluid" button (Cancel drops the draft), not on
  each field blur, so a half-edited draft never reaches the document.
- Test 7's "Ceiling 320 K" is checked on the rhoSlope −50 case; the constant fixture has no
  negative slope, so its ceiling is +∞ ("No ceiling").
- The anchor of a fromCycle sink is the authored inlet temperature in the editor (the solved Te
  is not in the pure model); the span line says so.

Not verified: nothing was drawn or seen in a window (no display session here; test 12 is the
owner's): the editor layout, the label box, the field units and every string on screen.

### 2F.5 — 2026-11-24

Spec 2F, build step 5 ("Property preview"). Branch `agent/e18/2f.5-property-preview` from
`agent/e18/2f.4-custom-fluid-editor` (`6e83936`), code commit `4d1a34d`. Linux aarch64, GCC 13.3,
preset `dev-linux-gcc`.

What the step adds:

- `solver_thread.{hpp,cpp}`: `previewCoolant(props, spec, P, anchor)` (CoolProp builds, beside
  `preparePlateLoopRun`): `buildCoolantTable(props, spec, P, anchor, anchor + kSpMinSpanK)`, the
  prep's own builder, floor and minimum span; it returns knot 0 (T, ρ, cp, μ, k), `freezeT`, the
  dome-less ceiling and the builder's COOLANT_* rows, adds no refusal of its own and never throws.
  `previewCoolantWithoutProps` (every build) does the same for library and custom fluids with the
  CoolProp-free builders, so the UI thread previews them; it returns nullopt for CoolProp and
  INCOMP. `kCoolantPreviewSpanK` is `static_assert`ed equal to `kSpMinSpanK`. The mailbox:
  `submitCoolantPreview(spec, P, anchor)` returns a ticket (monotone per SolverThread, never
  reused) and replaces a waiting request; `takeCoolantPreview()` returns `{ticket, preview}`;
  `discardCoolantPreview()` drops a waiting request and an untaken completion. Without CoolProp,
  or when the backend failed to start, the worker publishes an error preview (`unavailable`).
- `loop_panel_model.{hpp,cpp}`: the data types (`CoolantPreviewRequest`, `CoolantPreview`,
  `CoolantPreviewKnot`, `CoolantPreviewState`; plain cryo types, so the worker, `PlateLabUiState`
  and the presenter share one definition), `coolantPreviewRequest(st)` (the prep's fluid rule; the
  pressure datum; the anchor rule of `effectiveLoopInlet`: setpoint, evaporator Tsat, or the solved
  cycle Te for fromCycle) and `presentLoopCoolantPreview(current, state)` (every string: the
  title, the anchor line, the fromCycle "not the run anchor" note, the pending note, which reads
  "The property preview updates after the current run." while a run holds the worker, the
  property rows, the freeze advisory at or below freezeT (critical, COOLANT_BELOW_FREEZE) and
  inside `kCoolantFreezeMarginK`, and the builder rows).
- `plate_lab_view_model.{hpp,cpp}`: `PlateLabUiState::coolantPreview`; `stepCoolantPreview`,
  `coolantPreviewSubmitted`, `acceptCoolantPreview`, `acceptLocalCoolantPreview`; and
  `resetLoopUiOnDocumentReplace` (one statement per loop field: `chillerSinkStash`,
  `loopCardMessage`, `customFluidDraft`, `coolantPreview`; 2F.6 adds `evaporatorApplyStatus` as one
  more line and one more row of the test's field table).
- `window_app.cpp`: `pollCoolantPreview` once per frame after the run completions (take, accept,
  step, then submit to the worker or compute here; only while the Plate Lab is the view), and in
  the `afterDocumentReplaced` hook `resetLoopUiOnDocumentReplace` plus
  `solver.discardCoolantPreview()` before the existing unmount.
- `loop_panel.cpp`: `drawLoopCoolantPreview` under the Fluid section's issues; it draws the view
  and calls neither CoolProp nor the solver thread.
- `CMakeLists.txt`: the new target `cryostudio_coolant_preview_test` inside
  `if(CRYO_BUILD_COOLPROP)`, modelled on `e16_defaults` (plus `loop_panel_model.cpp`,
  `plate_lab_view_model.cpp`, `cryo_coolant` and `libs/core/src`); `cryo_coolant` added to
  `cryostudio_solver_thread_test`'s link line for the CoolProp-free route.

How each threading rule holds, and the test that shows it:

- The solver thread owns the property calls. CoolProp and INCOMP previews run only in
  `SolverThread::run()` on the worker's `props()`; the UI thread calls only
  `previewCoolantWithoutProps`, which refuses those kinds (`coolant_preview`: "CoolProp and INCOMP
  fluids are never previewed off the worker"; `plate_lab_view_model`: the route of each kind). The
  UI thread polls `takeCoolantPreview` (a mutex-guarded slot, like the other takes) and never waits
  for the worker.
- Coalescing. A newer submit overwrites the waiting request. `coolant_preview` holds the worker with
  a plate-auto solve, submits three previews, checks the run still holds the worker, and passes
  when the second ticket is never computed and the last completion is the third.
- Stale answers are dropped. Each request has a ticket and the card compares the ticket and the
  preview's inputs (fluid, pressure, anchor) with the request it waits for
  (`acceptCoolantPreview`). `plate_lab_view_model` (`coolantPreviewIdentity`): an answer after the
  draft changed is dropped, an answer with other inputs is dropped, a ticket answers once; test 4:
  after the reset an old completion is dropped, also once design B submits the same request.
- Not a run. No token, no engine claim, no progress publication, and `busy()` is never set by a
  preview (the batch-start `busy_` store now runs only when a run job was captured; batches without
  a preview are unchanged). `coolant_preview`: "a preview never sets busy()", and the window's poll
  sequence over an AppState with a chiller loop leaves `documentKey()`, `serializeDesign()`,
  `documentDirty()`, both input revisions, `canUndo()`, `engineCoordinator.active`,
  `plate.running` and `plate.result` unchanged. Run records and the run ledger are written only by
  the window's run completions (`RunHistorySession`), which the preview path never reaches.
- Shutdown and preference changes. The job holds only values (a spec copy, two doubles, the
  ticket) and the worker's own `props()`; it never calls `conductionBackend()`. The destructor's
  `stop_` returns before a waiting preview is captured, and a running one finishes in
  milliseconds. `coolant_preview`: a preview submitted around `setBackendPreference(Gpu)` and
  `setCpuThreadCount(2)` equals the direct preview; a SolverThread destroyed with previews
  waiting returns; `discardCoolantPreview` drops an untaken completion.

Acceptance test 8 (`cryostudio::coolant_preview`), on one PropsAPI: the 1x1 setpoint loop of INCOMP
MEG 30 % at 2e5 Pa and 263.15 K prepares, and the preview's ρ, cp, μ, k and freezeT equal
`tables.liquid` knot 0 and `freezeT` with `==` (ρ = 1047.4946054968705, cp = 3627.0719522017876,
μ = 0.0065077147138406953, k = 0.43615934787031002, freezeT = 258.57422213921586). At 255 K the prep
refuses with `warnings.front()` COOLANT_BELOW_FREEZE, and the preview's freezeT is above the
setpoint and its view gives the critical advisory naming COOLANT_BELOW_FREEZE. At fraction 0.9 the
prep refuses with COOLANT_FRACTION_OUT_OF_RANGE and the preview shows that row and no numbers.
Replay: prep, preview MPG 40 %, prep again: `liquidTableKnotHash` equal (the value the loop result
reports as `tableHash`). Also: the UI-thread route equals the worker route and the prep's knot 0
for a custom fluid at 290 K and library IPA at 250 K.

Acceptance test 4 (`cryostudio::plate_lab_view_model`, `documentReplaceResetsLoopUiState`): a
field table (name, fill, at-default) for the four loop fields; each is at its default in
`PlateLabUiState{}`, each is set after filling, each is back at its default after
`resetLoopUiOnDocumentReplace` (which leaves a non-loop field alone), and the preview completion
from before the replace is dropped. The presenter cases are in `cryostudio::loop_panel_model`
(`coolantPreviewView`): request rules per sink kind, the pending note and the after-the-run note,
the six rows, the advisory at 2.98 K above freezing (the walkthrough's MCA 28 % at −36 °C case,
synthetic numbers), the critical case, no freeze point, and the error preview.

Negative control (sources restored before the commit): `acceptCoolantPreview` without its ticket
check, `resetLoopUiOnDocumentReplace` without the draft line and the preview floor at
`anchor + 0.01` made both tests fail, 7 checks, among them "2F.5 test 4: the document-replace reset
left customFluidDraft set", "2F.5 test 4: the old ticket still answers nothing after design B
submits" and "test 8: preview rho, cp, mu, k and freezeT == tables.liquid knot 0 and freezeT".

Commands, on the committed tree `4d1a34d`:

```
ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(plate_lab_view_model|coolant_preview|loop_panel_model|solver_thread|coolant_fluid_editor_model)$' -j 4
  100% tests passed, 0 tests failed out of 5
ctest --test-dir native/build/dev-linux-gcc -R "<acceptance test 10 regex>" -j 4
  1/22 Test #251: cryostudio::coolant_preview .....................   Passed    1.05 sec
  100% tests passed, 0 tests failed out of 22
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native
  native build OK
  100% tests passed, 0 tests failed out of 268
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-130555.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4
  wincross compile check PASSED
```

Review fix (code commit `8c9d0b1`, after the review of `523fd94`): for a fromCycle sink the
preview anchors at the solved cycle Te, which is not the run anchor (the run uses its own
estimate minus a margin, and lifts the floor above freezeT), so the critical advisory at or below
freezeT no longer says flatly that Run refuses it. It now reads "...: Run refuses the loop if its
own evaporator anchor is also there (COOLANT_BELOW_FREEZE)."; Setpoint and EvaporatorTsat keep the
old text. A new row in `cryostudio::loop_panel_model` covers it. The review's notes (the header
layering, the unrun `pollCoolantPreview`, the request ignoring `loop.enabled` and source/phase, the
clipped-floor case without a refusal line, two timing-dependent checks) are not changed here.
Gates re-run on `8c9d0b1`: native 268/268 (log `.gate-logs/native-ctest-20261124-131608.log`),
wincross PASSED. The web gate was not needed (no file under `src/`, `validation/`, `scripts/` or
the package files changed). The commit after `8c9d0b1` is docs-only (this entry).

The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files
changed, and none of the native files the web tests read. No engine file changed (`git diff
6e83936 4d1a34d -- native/libs` is empty), so no loop SHA can move. No [F]-owned header changed:
E18-F1 does not list `solver_thread.hpp`, and neither it nor `loop_panel_model.hpp` or
`plate_lab_view_model.hpp` carries an [F] banner, so no E18-F1 row.

Recorded deviations:

- The preview types, `coolantPreviewRequest` and the presenter are in `loop_panel_model`, and the
  identity rules and the reset in `plate_lab_view_model`; the spec's change table names those
  files for 2F but not these declarations. The task's rule (every string and decision in a pure
  model a ctest reaches) puts them there. `solver_thread.hpp` includes `loop_panel_model.hpp` for
  the `CoolantPreview` type (plain data, no ImGui), because `PlateLabUiState`, which already
  includes that header, holds the same type.
- `SolverThread::discardCoolantPreview()` is added beside the two named mailbox methods: the
  document-replace hook uses it to drop a waiting request ("drops a pending preview").
- The hook already resets the whole `PlateLabUiState` through `plateLabViewUnmounted` (1A wired the
  unmount into `afterDocumentReplaced`). The named `resetLoopUiOnDocumentReplace` runs first, so
  the rule holds if the Plate Lab stays mounted across a replace in future.
- 2F.3 added `loopCardMessage` as a fifth loop field; the reset covers it.
- A request is made only while the Plate Lab is the view; leaving it clears the request, and the
  first frame back submits again.
- The preview's span is `[anchor, anchor + 10 K]`, not the run's wider span; knot 0 does not
  depend on the span top (the grid starts at the floor), which test 8 checks bit for bit.

Not verified:

- Nothing was drawn or seen in a window (no display session here; test 12 is the owner's): the
  preview block's layout and every string on screen.
- The CoolProp-off build. A `-fsyntax-only` compile of `solver_thread.cpp` without
  `CRYO_HAVE_COOLPROP` reports one error, at the loop job's `loopDiscretizationRefusal` call, which
  is defined only in CoolProp builds; it predates this step (untouched lines). The new preview code
  compiles in that configuration, and no preset here builds without CoolProp, so the error preview
  path has not run.
- Preview latency on the worker under a real GUI session, and the `_WIN32` branches at run time.

### 2F.6 — 2026-11-24

Spec 2F, build step 6 ("Results, plot and Apply"). Branch `agent/e18/2f.6-results-plot-apply`
from `agent/e18/2f.5-property-preview` at `9fa1ade`. Code commit `2ba1e43`. Linux aarch64, GCC
13.3, preset `dev-linux-gcc`. The last commit on the branch is this docs-only evidence commit.

What the step adds:

- `loop_panel_model.{hpp,cpp}`: `presentLoopSecondaryResults(result, pump, resultCurrent)`,
  present IFF `result.secondary`. Rows: supply, return and chiller-outlet T, coolant ṁ, chiller
  duty, pump ΔP, pump power (shaft; hydraulic in the tooltip), line heat gain, Reynolds per line
  (Warning tone when a line is laminar, Re in (0, 2300)), inventory (kg; line and plate litres in
  the tooltip), freeze margin (Critical at or below 0, Warning inside `kCoolantFreezeMarginK`;
  "not known (no freeze guard)" without a freeze point), closure chip; then the capacity rate,
  effectiveness and residual when present, the cycle Te/Qevap/COP for a fromCycle result, and the
  pump heat. The ΔP bar: supply line, plates (`dPCommon`), return line, each with its share of
  their sum; absent when a part is negative or non-finite or the sum is not positive. Curve rows
  (operating point, curve − system, bisection probes) only with `pumpCurveDP`. The plot samples
  `a_0 + a_1\dot{m} + a_2\dot{m}^2` (the stored mass-flow form, SI) at 49 points on [0, runout] (the engine's
  cancellation-free root; 2·ṁ without a runout, never less than 1.25·ṁ), clipped at 0, with the
  operating point and the system ΔP at that flow. A stale result, or an authored pump without
  curve coefficients, keeps the curve rows and plots nothing, with a note. Inputs stay SI; units
  convert in the model.
- Units and wording follow the plate results after 2D.7 ([F] ruling 40): `fmtLoopDeltaP` prints
  Pa below 1 kPa and `fmtDeltaP`'s kPa from there, with the same 999.95 Pa threshold as the plate
  formatter (which is file-local in `results_panel_model.cpp`, so the rule is repeated here, as
  2D.7's "local formatter" was accepted); labels write "ΔP" with the unit in the value.
- `presentEvaporatorApplyStatus`: its own success text ("Applied return T and ṁ·cp to the
  Evaporator part — solve the cycle again to see the effect."); a refusal is
  `presentPlateApplyStatus`, as the spec says.
- `loop_panel.cpp`: draws the secondary rows, the bar (ImDrawList, widths by share, a legend row
  per segment) and the plot (polyline, dot at the operating point, cross at the system ΔP),
  and switches the buttons by `presentLoopApplyButtons(st.plate.loop)` (2F.2): the DX button only
  without a sink; none for a setpoint sink; only the Evaporator button for UA and fromCycle sinks.
- Evaporator Apply: the button calls `requestEvaporatorApply(ui)`; `window_app.cpp` takes the
  request with `takeEvaporatorApplyRequest` after every Plate Lab column has drawn (the run-request
  order) and stores `st.app.applySecondaryLoopToEvaporator()` in
  `PlateLabUiState::evaporatorApplyStatus`. It runs inside the frame's document transaction and
  1B marks the method, so one press is one undo step; 2F adds no history code.
- `resetLoopUiOnDocumentReplace` resets `evaporatorApplyStatus` and `evaporatorApplyRequested`.
- `builder_view_model.cpp`: the Evaporator readback note now reads "… The Loop card's 'Apply
  return T and ṁ·cp to Evaporator part' button writes Return T and Medium ṁ·cp into this part (the
  --apply-loop-to-evaporator flag does the same without the window)." The flag stays.
- `CMakeLists.txt`: `cryostudio_loop_panel_model_test` and `cryostudio_coolant_preview_test` (both
  compile `loop_panel_model.cpp`) also compile `results_panel_model.cpp` and
  `plate_panel_model.cpp`, link `cryo_plate` and include `libs/plate/src` (the
  `results_panel_model_test` link line), because the status presenter calls
  `presentPlateApplyStatus`. The link-contract comment in `loop_panel_model.hpp` says so.

Tests:

- `cryostudio::loop_panel_model`, `resultsAndButtons` (test 9): synthetic results for setpoint,
  evaporator-UA and fromCycle sinks, each with and without `pumpCurveDP`. Per case: the three
  shares sum to 1 within 1e-12; bar order and values are supply line, `dPCommon`, return line;
  "41.2 kPa (61 %)", "Pump ΔP 67.5 kPa", "33.7 W", "-15 °C", "-14.88 °C", "supply 1,850 · return
  4,100" (Warning), "23.98 K"; capacity rows only for UA and fromCycle, cycle rows only for
  fromCycle; curve rows and plot IFF `pumpCurveDP`; the plot starts at the shutoff head, ends at
  the runout within 1e-12, falls monotonically and never goes below 0; setpoint ⇒ no Apply button,
  UA and fromCycle ⇒ only the Evaporator button. Also: a plain result has no block; stale or
  curve-less ⇒ rows kept, no plot, a note; no freeze point; a margin inside the band warns; a zero
  ΔP draws no bar; `fmtLoopDeltaP` at 63.54, 999.94, 999.96 and 67532 Pa; the Apply status texts.
- `app::app_state`, `evaporatorApplyIsOneUndoStep` (test 3, Apply case): seeded chiller graph,
  UA sink; a refused press adds no history entry; the run (a synthetic converged UA result,
  published outside any transaction) adds none; the Apply inside one transaction adds exactly one
  entry labelled "Apply secondary loop to evaporator" and writes T_ret and ṁ·cp; undo restores
  the Evaporator's `mediumInletT`, `mediumFlowCapacity` and UA; redo re-applies and saves the
  same bytes. Negative control (source restored afterwards): with the `markUserEdit` line of
  `applySecondaryLoopToEvaporator` commented out, the test fails "2F.6 test 3: the Evaporator
  Apply adds exactly one history entry — Edit evaporator".
- `cryostudio::plate_lab_view_model`: two rows added to the test-4 pin (`evaporatorApplyStatus`,
  `evaporatorApplyRequested`), and `evaporatorApplyRequestIsTakenOnce`.
- `cryostudio::builder_view_model`: the two pinned notes (fromCycle converged, UA refused) updated
  to the new sentence; the setpoint case (no apply sentence) is unchanged and passes.

Commands, on the committed tree `2ba1e43`:

```
ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(loop_panel_model|plate_lab_view_model|builder_view_model|coolant_preview)$'
  (before the commit) 100% tests passed
ctest --test-dir native/build/dev-linux-gcc -R 'app::app_state$' --output-on-failure
  1/1 Test #151: app::app_state ...................   Passed    0.23 sec
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane4 native
  native build OK
  100% tests passed, 0 tests failed out of 268
  Total Test time (real) =  57.49 sec
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-132801.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane4
  wincross compile check PASSED
```

The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files
changed. No [F]-owned header changed, so no E18-F1 row. No engine file changed (test 10): the
diff touches `apps/cryostudio` UI, models, tests and CMake, and `libs/app/tests` only.

Spec step 8 says to update any `docs/user` guide that quotes the changed Inspector note.
`docs/user` does not exist yet (E17 step 1D.3 creates it), so nothing was updated; 1D.3 should
quote the new note above.

Recorded deviations:

- The spec puts the Evaporator Apply wiring in `window_app.cpp`, but `drawLoopResultsPanel(st, ui)`
  is declared in the [F]-owned `loop_panel.hpp` and receives neither `PlateLabFrameCommands` nor
  `PlateLabActions`. Rather than change that header, the press is a frame request kept in
  `PlateLabUiState` (`evaporatorApplyRequested`, with `requestEvaporatorApply` /
  `takeEvaporatorApplyRequest` beside the run-request functions), drained by the shell. This is
  a sixth new `PlateLabUiState` field beyond the spec's four plus `evaporatorApplyStatus`; it is
  never persisted and the document-replace reset clears it.
- The DX Apply button keeps calling `applyPlateLoopToLoop()` from the renderer as before; only its
  visibility moved to `presentLoopApplyButtons`, and its label now comes from that view (the same
  bytes).
- Test 3's "run" is a synthetic converged evaporator-UA result on the seeded chiller graph (the
  pattern of `applySecondaryLoopToEvaporatorBranches` and 2F.2's toggle cases), not a solve of the
  cycle fixture; the toggle cases are 2F.2's.
- The two test targets that compile `loop_panel_model.cpp` link the results presenter (above).
- The pump-curve plot uses the authored pump's coefficients, because `PlateLoopResult` does not
  carry them; it is drawn only while `plateLoopResultCurrent()` holds, so the curve drawn is the
  one that ran.
- The station table's "ΔP (kPa)" column (E13) is unchanged; the new loop rows and bar use the
  2D.7 rule.

Not verified:

- Nothing was drawn or seen in a window (no display session here; test 12 is the owner's): the
  rows, the bar, the plot, the button switch and the status text on screen, and narrow widths.
- The Evaporator Apply from a real GUI press (the shell path through `takeEvaporatorApplyRequest`
  is compiled, not driven); the walkthrough values of test 12 step 6.
- The `_WIN32` branches at run time (wincross compiles them).

### 2E.4 — 2026-11-24

Branch `agent/e18/2e.4-history-ui` on this Linux aarch64 machine, from `agent/e17-e18-integration`
at `5b183a5` (2E.1, 2E.2, 2E.2b, 2E.3 merged). Code commit `54e5eda`, then `684e40a`, which
restores `native/imgui.ini` (the first commit carried a copy rewritten by a local window run).
Review round 1 fixes: code commit `9b4aaf0`; round 2 wording fix: code commit `382c658` (see
"Review round 1" and "Review round 2"). This entry's update is the last, docs-only commit. No pull request: the orchestrator opens it after review.

**Files.** Spec 2E's rows for build step 4: `native/apps/cryostudio/ui/run_history_panel.{hpp,cpp}`
(add), `ui/platelab/results_panel.cpp` and `ui/results_view.cpp` (embed), `window_app.cpp`
(wiring). Added as the task asked: `ui/run_history_panel_model.{hpp,cpp}` and
`tests/run_history_panel_model_test.cpp` (new ctest `cryostudio::run_history_panel_model`, labels
`cpu;app`), with their `CMakeLists.txt` lines. `ui/platelab/plate_viewport.cpp` (spec 2E's row:
the stale cause instead of revision numbers) and one member in `ui/platelab/plate_viewport.hpp`
(`PlateViewportDeps::retainedResultFacts`; not [F]-owned, not in E18-F1). Outside the step's rows:
`libs/app` `run_record.{hpp,cpp}` (2E.1's files, see "Differences"). No [F]-owned header changed
(`results_view.hpp` and `plate_panels.hpp` keep their signatures), so no E18-F1 row. No engine
byte moved; no golden changed.

**What is built.**

- `drawRunHistory(app, kind, context)` draws a collapsing "Run history (N)" section (open by
  default): the session's status line, the baseline note, then a table with #, status chip (stale
  cause as tooltip), label (◆ marks the baseline; inline rename), time, headline metrics (plate:
  T max, R jc, ΔP when present; cycle: net capacity, COP; every metric and its delta in the
  tooltip), Δ baseline and actions. A sweep is one group row (field, range, point count, failed
  and current counts) with +/- to list its points. Delete asks Yes/No in the row. A click becomes
  a `RunHistoryAction` applied after the table.
- Embedding: `drawPlateResultsPanel` now draws its old body (`drawPlateResultsBody`, unchanged
  apart from its early returns no longer closing the card) and then `drawRunHistory(state,
  Plate)` inside the card, so the rows show with no result, a failed result or a ready one (spec
  test 10 step 5: rows return while the results panel is empty). `drawResultsView` draws its
  three states as before, then `drawRunHistory(app, Cycle)`.
- Wiring: the two panels' signatures carry no shell state (`results_view.hpp` is [F]-owned), so
  `ShellState` gains `runFingerprints` (`RunFingerprintCache`) and two `RunHistoryPanelState`s,
  and `runWindowSession` builds one `RunHistoryPanelContext` and a `RunHistoryPanelBinding` for
  the window's life; `drawRunHistory(app, kind)` draws the bound context and nothing when none is
  bound (no headless path binds one).
- Model (`run_history_panel_model`): statuses are the caller's function; the panel passes 2E.2's
  `currentRunStatus(record, app, cache)`, so a row is current exactly when its admission
  fingerprint equals the current-state fingerprint ([F] ruling 38, `fingerprintInputsCurrent`'s
  rule) and "stale: engine updated" is 2E.2's `engineUpdated`; the chip text is 2E.1's
  `runStatusText`. Deltas are 2E.1's `runMetricDelta` against a baseline of the same kind only
  (another kind's baseline gives no delta and a note saying so). Units: the SI metric goes
  through 2E.1's `runMetricScreenUnit` and `cryo/app/units.hpp`'s formatters; a temperature delta
  is K, a pressure drop kPa, a pressure bar, a mass flow g/s. RunRecord and the session stay SI.
  Actions enabled: Pin for an ok record that is not the baseline, Unpin for the baseline, Rename
  and Delete for any record, Delete (all points) for a sweep group.
- The status cache is computed only while a section is open and only on a revision change. The
  current cycle hash reads the graph as it is: Workshop route writes still in their debounce are
  not flushed for it (flushing every frame would defeat the debounce), so for that short window a
  cycle row reads against the previous graph. Recorded, as the 2E.2 review allowed ("or accept the
  gap").

**Persistence and undo of each action** (spec 2E "Data model": RunHistory is derived state, joins
no undo snapshot, never calls `markUserEdit`; "Storage": writes after each pin, rename or delete;
D-E18-7: a run does not mark the design modified). None is a document edit:

- Set the baseline (Pin) and clear it (Unpin): `RunHistorySession::pin` / `unpin`, written to
  `<design>.cryoruns` at once when the design has a path (in memory for an Untitled design, merged
  into the sidecar on its first save). The design bytes, its modified mark and its undo stack do
  not change; Edit > Undo does not reach it.
- Rename: the same (`rename`, label trimmed).
- Delete a record, or every point of a sweep group: `remove` per id, written at once and passed as
  an edit to the adopted sidecar so a merge does not bring it back. Not undoable; the row asks
  Yes/No first and its tooltip says Undo does not bring it back.
- The Plate viewport (`plate_viewport.cpp`, spec 2E "Recording and UI"): the note under the
  Thermal results / CAD authoring switch was "Retained thermal result from revision N; current
  design revision M"; it is now `retainedResultNote` (model): nothing when current, "Retained
  thermal result: stale: inputs changed. Run again to update.", the same with "stale: engine
  updated", or "Retained thermal result; input fingerprint unavailable." when the ledger holds no
  fingerprint for the result. The rule is the history rows': the displayed result's
  `WindowAsyncController::publishedFingerprint` against `RunFingerprintCache::plate` through
  `fingerprintInputsCurrent`, and `engineUpdated(engineStamp(result))` first. So an undo back to
  the solved inputs clears the note, as it makes the history row and the export stamp current. The
  "Compare completed runs" columns printed "input revision N" for each kept field; they now print
  `retainedResultStatusText` of that field (for example "Uniform; current"), and the method only
  for a loop station or a transient frame, which have no current-state hash. The shell supplies the
  facts through `PlateViewportDeps::retainedResultFacts`; the transient window leaves it unset and
  prints neither. Neither is a document edit; `publishedResultRevision` is still kept in the
  viewport state (plate_viewport_model) but no longer printed.
- Clear the history: spec 2E has no such user action (its row actions are Pin, Rename and Delete);
  history is cleared only by New, demo or an Untitled Recover through `adopt(nullopt)` (2E.3), which
  writes nothing. Not built here: a one-write clear needs a `RunHistorySession::clear`, 2E.3's file.

**[F] ruling 32, checked against 2E.3.** (1) The move-or-delete text existed as
`RunHistorySession::statusLine()` (`runHistoryBlockedText`); this step draws it at the top of both
sections, in amber. (2) 0-byte file is no history: built by 2E.3 in `readRunHistoryFile`; checked
again here (no status line, not blocked). (3) Orphan version-1 baseline dropped: built by 2E.3;
nothing left. The test checks the status line for a version-2 file and a truncated file.

**Commands and output relied on.**

```
cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
ninja -C native/build/dev-linux-gcc -j 8                      (no warning)
ctest --test-dir native/build/dev-linux-gcc -R 'run_history_panel_model|run_record|run_history_session|export_tables'
  cryostudio::run_history_panel_model: run_history_panel_model: 111 checks passed   (88 before round 1)
  app::run_record, cryostudio::run_history_session, cryostudio::export_tables: Passed (unedited)
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native     (on 382c658)
  native build OK
  100% tests passed, 0 tests failed out of 267
  native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-124800.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6        (on 382c658)
  wincross compile check PASSED
```

`cryostudio::run_history_panel_model` checks: chip text and tone for the three statuses; stale
cause text; metric text in screen units (°C, K, kPa, bar, g/s, K/W, bare COP, NaN as a dash);
delta sign and text (temperature delta in K, kPa, bar, zero unsigned); time and sweep-value text;
plate rows filtered by kind, numbered, placeholder labels, failed row (error, no metrics, no Pin);
same-kind baseline (ΔTmax equals B − A, positive; R jc negative; no ΔP when the baseline lacks dP;
Unpin on the baseline row); a plate baseline gives a cycle row no delta; the empty text; sweep
collapse and expansion; on `plate-e0-sample-200w` through `currentRunStatus` and a
`RunFingerprintCache`: current, an unknown engine string reads "stale: engine updated", a load edit
reads "stale: inputs changed", undo reads current again, engine updated survives undo; the actions
against a sidecar in a temporary directory (pin, unpin, rename, delete, group delete reach the
file; the design file's bytes are unchanged); the ruling-32 status lines. Added in round 1: the
viewport note on the same fixture (no note when current; "stale: inputs changed" after the load
edit, with no "revision" in the text; no note again after undo, and the same status as
`currentRunStatus` of a row with that fingerprint; "stale: engine updated" for an unknown engine,
also without a fingerprint; "input fingerprint unavailable" for none or an empty one; "stale:
inputs changed" when there is no current fingerprint); the comparison status text; the baseline
note naming the pinned run as its row ("Run 1", the label "250 W", "300 W of sweep 2" for a sweep
point, never the id); the rename pre-fill cut on a UTF-8 boundary.

**Negative controls** (each built, the test failed, the file restored): a temperature delta
formatted as °C (3 checks fail); the status function ignored (3); group delete removing one point
(1); a failed run pinnable (2); a baseline of another kind used for deltas (1).

**Window smoke** (DISPLAY :1): `cryostudio --plate-demo <copy of plate-e0-sample-200w> --frames
300` prints `plate-demo: Run fired`, `rendered 300 frames`, `shutdown clean`, exit 0; `--open
<copy> --frames 60` with a hand-written 3-record sidecar beside it exits 0 and leaves the sidecar's
SHA-256 unchanged (`becaa3f3…`). A screenshot showed Plate Lab's Results card, but the history
section was below the visible part of the small window.

**Differences from the spec and the task text.**

1. `run_record.{hpp,cpp}` (2E.1's files): the screen-unit rule of `runRecordsCsv` was private;
   it is now the public `runMetricScreenUnit(key, siUnit)` and the CSV calls it, so the panel uses
   the rule rather than copying it. CSV bytes unchanged (`app::run_record`, `export_tables` pass
   unedited).
2. The embedding panels reach the history through `RunHistoryPanelBinding` rather than a new
   parameter, so `results_view.hpp` ([F]) and `plate_panels.hpp` keep their signatures.
3. No Clear-history action (above).
4. `plate_viewport.cpp:772` "prints the stale cause instead of revision numbers" (spec "Recording
   and UI"): built in round 1 (above). Round 0 skipped it on a wrong premise (the line was still
   there). Reaching the shell's ledger and cache needed one new member in `plate_viewport.hpp`
   (`PlateViewportDeps::retainedResultFacts`), a file not in spec 2E's table; it is not [F]-owned.
   The comparison columns' "input revision N" is replaced too, by the kept field's status.
5. Ruling 38's carried items (a) to (g) for 2E.7's CLI name 2E.6 or "2E.4 if it comes first; the
   task will name the items". This task names none and 2E.6 is in progress, so none is done here.
6. The 2E.3 review note asking for `readRunHistoryFile` cases in `run_record_test.cpp`: not done
   (2E.1's test file); this step's test re-checks the 0-byte and blocked cases through the session.

**Review round 1** (`9b4aaf0`). Blocking: the viewport stale cause (above). Should-fix: deviation
4 rewritten. Accepted by the reviewer pending the orchestrator: deviation 1 (`runMetricScreenUnit`).
Notes done: the always-true baseline-note check is now exact; the baseline note names the pinned
run by its row's label; the rename buffer is 512 bytes and its pre-fill (`runLabelEditPrefill`) is
cut on a UTF-8 boundary. Note carried, not done (2E.3's file): `RemoveGroup` persists once per
point; the next step that edits `run_history_session` adds `removeMany(ids)` with one persist.

**Review round 2** (`382c658`). Verdict approve. Both should-fix items are scope acceptances for the
orchestrator, no code change: `plate_viewport.hpp` gains `PlateViewportDeps::retainedResultFacts`
(and includes `ui/run_history_panel_model.hpp`), and `runMetricScreenUnit` is public in 2E.1's
`run_record.{hpp,cpp}`. Note done: the baseline note reads "Δ is against the pinned run: <label>."
(no doubled "run"); the two exact checks in `run_history_panel_model_test.cpp` follow. Note not
done (optional): moving `RetainedResultFacts` into its own header so the viewport does not depend
on the whole panel model. Gates re-run on `382c658`: native 267/267, wincross passed.

**Not verified here.** The viewport note and comparison status on screen, and the shell lambda that
feeds them from the live ledger (the model is tested with fingerprints from the fixture, not from a
run in the window). Everything on screen: the section's layout, chips, the inline rename, the
delete confirmation, group expansion and the status line were not seen or clicked (no GUI
interaction here); the engineer walkthrough (spec test 10) is the owner's. The Windows side
(cross-compiled only). The frame cost of a section open over a large embedded mesh (the hash is
cached by revision pair).

### 2E.6 — 2026-11-24

Branch `agent/e18/2e.6-sweep-window` from `agent/e18/2e.4-history-ui` (2E.5 and 2E.7 merged
there). Code commits: `466fcb5` (E18 [F] ruling 38, the seven headless-sweep corrections, a commit
of its own) and `1118224` (the Sweep window). No [F]-owned header changed, so no E18-F1 row.

**Ruling 38, one commit (`466fcb5`).**

- (a) `sweep_cli.cpp`'s poll loop is bounded per point by the sibling CLIs' bound (`--run-cycle`
  and `--plate-async`: 20000 polls 5 ms apart). The count restarts on every completion; a point
  with none stops the sweep through `cancelSweep` (plus `requestPlateCancel` for a plate point),
  the CSV is still written and the exit code is 1. `SweepPollBound`, `kSweepPollLimit`,
  `kSweepPollIntervalMs` in `sweep_cli.hpp`.
- (b) One verdict, `sweepPointVerdict`, drives both the "point k of N ... ok=" line and the
  summary count, so an ok record with a Critical warning now prints `ok=0` with the warning code.
- (c) `plateDegraded` became `sweepPlateDegradedReason(result, channelsExpected)` with the third
  `--run-plate` condition, channels expected but absent in the result (`channelsExpected` from the
  snapshot input: no plate field adds or removes channels).
- (d) A `--sweep-node` id the design does not hold exits 2 with "sweep: --sweep-node: the design
  has no node '<id>'".
- (e) `--mesh`, `--frames`, `--select`, `--demo-run`, `--plate-demo`, `--check-layout`,
  `--transient-duration`, `--transient-dtmax`, `--transient-gamma`, `--open-transient` (added; it
  is ignored on a sweep line too) and `--check-workshop` are refused by `parseArgs` on a `--sweep`
  line: "--sweep does not use <flag> (...); remove it". The flag is noted when parsed, so a 0
  operand is caught as well.
- (f) Test 9 now checks that `loop0_Pc_Pa` rises strictly between neighbouring rows (with
  `systemCOP` falling strictly, as before) instead of a `netCapacity_W` difference of solver noise.
- (g) The README says the export-format link is the draft and that the final
  `docs/export-formats.md` does not exist yet; the unit of `hCoolant` is
  `\mathrm{W\,m^{-2}\,K^{-1}}`.

Tests: new `cryostudio::sweep_cli` (`tests/sweep_cli_test.cpp`, header-only helpers, no worker)
for (a) to (c); new cases in `cli_options_test.cpp` for (e), each flag before and after the sweep
flags, and without `--sweep` no sweep message; `sweep_e2e.cmake` for (d) (cycle mode), (e)
(`--mesh` in plate mode) and (f). (a), (b) and (c) have no end-to-end case: no fixture here makes
the worker withhold a completion, raise a Critical warning on an ok plate point, or drop channels.

**The window (`1118224`).** `window_app.cpp`: Simulate > Sweep… after "Transient load…" (the menu
order of 1A.2, 1B.5, 1C.5, 1C.6, 1D.2, then 2E.6); `ShellState::sweepWindow`, `sweepPointUtc`
(when each point settled, filled from `effects.sweepPointsSettled`) and `sweepsBegun`; three
actions: Run calls `beginSweep` with the Workshop flush and passes `WindowSweepBegin::effects` to
`applyWindowAsyncEffects`, Cancel calls `cancelSweep` and `requestPlateCancel` with its token,
Export writes the model's CSV through `saveFileDialog` and `writeExportBytes`. The CSV stamp is
built as 2E.7's is: `buildIdentityStamp` with `exportedUtc` from the clock, `stampLines(..., run_records)`,
and `runRecordsCsv` writes table, the per-row lines and mesh over it; the status column is
2E.2's `currentRunStatus` against the open document, so it is each row's `inputs_current`. The
window is drawn when open in any view.

`ui/sweep_panel_model` (ctest `cryostudio::sweep_panel_model`, 114 checks): form units and the SI
plan (°C, g/s, rpm, W, `\mathrm{W\,m^{-2}\,K^{-1}}`); defaults around the design's value (the
200 W sample gives 100 to 300 W, demo1's condenser 15 to 35 °C); the node picker; applicability is
sweep_runner's `plateSweepRefusal` / `cycleSweepRefusal` (asserted equal), read through
`SweepRefusalCache` keyed by the revision pair, field and node (asserted: one computation per
state); verdict order running, plan, refusal, busy; the generated plate that fails the void check
shows Run's text in the form and `beginSweep` refuses with the same text and takes no claim
(rulings 39, 40); Cancel's label and tooltip never say the solve stopped and the cycle tooltip and
cancelled-cycle line say the solver still finishes the point (ruling 36); status headlines; table
rows (pending, running, ok, failed, cancelled) in screen units; the plot skips failed, cancelled
and NaN points; the CSV has the BOM and stamp, `Tmax_C` and `sweep_value_W` headers, Tmax 50 at
323.15 K, a blank NaN cell and the status column; "Cycle held fixed" for a plate sweep that reads
the cycle; the no-effect and stopped texts.

Choices where the spec is silent: applicability is shown for the selected field only (each plate
check lowers the input and, for a generated plate, voxelizes it, so the combo does not check all
five); Run is disabled while the coordinator is busy; Export is offered once a point settled and
the sweep is not running; `sweep_id` is "sweep-<n>" counted by the window, which need not equal
the history's sweep id; rows carry `created_utc` from when the point settled.

Deviations, recorded: the compressor-speed column in the CSV keeps 2E.1's `runMetricScreenUnit`,
so its header is `sweep_value_rev_per_s` while the form, table and plot show rpm (2E.1's file was
not changed). The README gained one paragraph on the window.

Commands and output, on `1118224`:

- `ninja -C native/build/dev-linux-gcc -j 8`: no errors, no warnings.
- `ctest -R 'cryostudio::(sweep|cli_options|headless_dispatch)'`: 7 of 7 passed (on `466fcb5`).
- `ctest -R sweep_panel_model`: "sweep_panel_model: 114 checks, 0 failures".
- `/home/jiachengliu/cryo-baseline/gates.sh <wt> native`: "native build OK", "100% tests passed,
  0 tests failed out of 269", "native ctest gate PASSED".
- `/home/jiachengliu/cryo-baseline/wincross.sh <wt>`: "wincross compile check PASSED".
- Web gate not run: nothing under `src/`, `validation/`, `scripts/`, the package files or the
  native files E17 ruling 43 lists changed.

**Review round 1 (`8384d56`).** One should_fix: the CSV's backend column came from the Plate Lab
GPU toggle at export time. The shell now records the backend per point when it settles
(`ShellState::sweepPointBackend`, filled beside `sweepPointUtc` for a plate sweep) and
`SweepCsvContext::pointBackend` replaces `backend`; the model test checks each record and the CSV
column (now 116 checks, 0 failures). Also the README clause that compressor speed stays in rev/s
(`sweep_value_rev_per_s`) in the CSV and a doc-comment fix in `sweep_panel_model.hpp`. Not done
(notes): the y-axis label in `drawPlot`, the controller `sweepId()` accessor, the ellipsis style.
Gates on `8384d56`: native 269 of 269 passed, wincross passed; web gate not run (nothing under
`src/` and so on changed).

Not verified: everything on screen. The window was never opened here: its layout, the combos,
the inputs, the Cancel tooltip, the table, the plot at real DPI, the save dialog and the file it
writes from the GUI were not seen or clicked; the engineer walkthrough (spec test 10) is the
owner's. A sweep in the window against a live worker (the headless sweep tests cover the same
controller path). The `_WIN32` save dialog (cross-compiled only). The poll-bound timeout, the
Critical-warning line and the missing-channels case end to end (unit-tested only).

### 2A.6 — 2026-11-24

Branch `agent/e18/2a.6-e2e-gate-docs` on this Linux aarch64 machine, from `agent/e17-e18-integration`
at `5b183a5` (2A.1 to 2A.4 merged). Code commit `babbeb6`, docs commit `90bf4a5`; this entry is the
docs-only evidence commit after them, and the last commit on the branch. No pull request: the
orchestrator opens it after review. Built under E18 [F] ruling 42, without the guide labels.

**Change-table rows this step takes** (build step 6 of spec 2A): the fixture
`validation/designs/plate-generated-serpentine.design.json` (added), `plate_e2e_generator.cmake`
(added), `native/apps/cryostudio/CMakeLists.txt` (the two registrations),
`docs/design/native-cad-document.md`, `docs/PLAN-v2.md`, and under ruling 4 the E18 kickoff and this
table in place of a kickoff and status table of 2A's own. One file the change table does not list:
`native/tests/fixtures/plate-generated-serpentine.sha256`, the expected pins the task asks for. Not
taken: `docs/user/getting-started.md` (ruling 42, step 1D.3) and the `src/` rows (2A.5, on hold).
No [F]-owned header changed; no E18-F1 row.

**Fixture.** Minted with a scratch program (not committed) linked against this tree's `cryo_app`:
a fresh `AppState`, its loads cleared, `createColdPlate(Serpentine)`, `serializeDesign()`, then
`plate.geometry` erased (`ordered_json`, `dump(2)`). So the fixture is exactly what New cold plate >
Serpentine writes on a design with no load: the default 80 x 60 x 10 mm, 8-pass serpentine block,
Uniform 0.5 mm, single-phase water (Manual, 300 K, 0.02 kg/s, 2e5 Pa), the centred 20 x 20 mm 200 W
die, and the derived port bands in `channels.inlet`/`outlet`; 2083 bytes, no geometry. The full
serialization with geometry (71694 bytes) is byte-identical to the CLI's `--save-plate-project`
output from the fixture (`cmp`), so opening the fixture regenerates the same plate the app built.

**Test 8.** `plate_e2e_generator.cmake`, CMake commands only, `-DSOLVE=ON|OFF`:

- `cryostudio::plate_e2e_generator` (SOLVE=ON, labels `app;plate;coolprop`, inside
  `if(CRYO_BUILD_COOLPROP)`): the spec's run 1 (`--open fixture --save-plate-project
  OUT1.design.json --check-plate-mesh 80x60x10,0.001 --run-plate --check-input-vs-lower
  --dump-plate-json OUT1`) and run 2 (`--open OUT1.design.json --run-plate --check-input-vs-lower
  --dump-plate-json OUT2`); both exit 0; run 1's stdout must say `check-plate-mesh OK`;
  OUT1.design.json has `plate.generator.kind == "coldPlate"` and an object `plate.geometry`;
  `compare_files(OUT1, OUT2)` equal; no `CHANNEL_PORT_LEAK` in the dump; `result.ok` true; then the
  two SHA-256 pins. Observed: `check-plate-mesh OK (80.0 x 60.0 x 10.0 mm ...)`,
  `check-input-vs-lower = MATCH`, `run-plate ok=1 Tmax 317.50 K Rjc 0.0719 K/W 152 iters` on both
  runs; the dump (9057703 bytes) has no warning at all; about 3.9 s.
- `cryostudio::plate_e2e_generator_mesh` (SOLVE=OFF, labels `cpu;app;plate`, unguarded): open the
  fixture and save; the block and geometry checks; the bbox of the saved positions, read in CMake,
  is 0 to 80 x 60 x 10 mm within 1 µm; reopen the save and save again, byte-identical; the
  saved-design pin. About 0.07 s.
- Deviation, recorded: the spec's mesh test runs `--save-plate-project` with `--check-plate-mesh`
  and "stops after the save and check". In `plate_e2e_cli.cpp` a save with no run flag returns
  before `--check-plate-mesh` is evaluated (shown: `--check-plate-mesh 1x1x1,0.001` after a save
  exits 0), and the check without a save goes on to solve, which needs CoolProp. So the mesh test
  passes the flag as the spec words it but checks the extents itself from the saved positions;
  the solve test, where the CLI does evaluate the flag, requires its `OK` line. The CLI is not
  changed here (not this step's file); a later step that owns `plate_e2e_cli.cpp` may make the
  check run before the early return.

**What the byte comparison pins.** `native/tests/fixtures/plate-generated-serpentine.sha256`:
`design a945346eee5d517eb3608a25638d5fa5b3a1a611d910c23410983899a12e3532` (the saved design, 71694
bytes) and `dump 6243e7f8f8bbab67c4e90d8970d5035341e5875118b04e4527894f85603c5f5d` (the canonical
dump). Minted here on Linux aarch64 (GCC 13.3, glibc, `dev-linux-gcc`), by the first run, not edited.
They are a per-environment pin, not bytes every supported machine is known to reproduce ([F] rulings
8, 30 and 34, as for 2D.5's self-golden): the saved design is float32 generator arithmetic printed by
nlohmann's formatter (no libm, so Windows is expected to match, but it was not run there, and 2A.1's
mesh hash pins carry the same status); the dump is a single-phase water solve whose property table
CoolProp seeds and whose duct correlations call `std::cbrt` and `std::pow`, so a ULP difference
moves its bytes. `OUT1 == OUT2` and the reopen-save equality hold on every machine. The script's
header and its failure message say that a mismatch on another machine, the owner's Windows build
above all, is an owner decision (a per-platform pin or a tolerance tier) and must not be settled by
re-minting or editing the pins there; the kickoff's owner list now names these pins.

**Negative controls** (each run through the driver with `cmake -P` and a modified input in the
scratchpad, or through ctest; none committed):

- Changed generator parameter (`coverThickness` 0.003 to 0.0035 in a fixture copy): both modes
  fail, `the saved design bytes changed: SHA-256 e6347e51…a4398, pinned a945346e…` (exit 1).
- Tampered expected file (first hex digit of the design pin changed): both modes fail on the design
  pin; with the dump pin changed instead, SOLVE=ON fails with `the dump bytes changed` (exit 1).
- A save that drops the generator block (`app_state.cpp`'s writer guard made `if (false && …)`,
  rebuilt, `ctest -R plate_e2e_generator`): both tests fail, `… has no plate.generator block of kind
  coldPlate`. Reverted (file restored byte-for-byte, `git status` clean of it), rebuilt, both pass.
- Wrong extents (`lengthX` 0.09 in a fixture copy, mesh mode): fails before the pin,
  `the plate's bbox maximum on axis 0 is 0.090000003576278687 m, outside [0.079999, 0.080001]`.
- Not run as a control: a fixture that leaks (ruling 27's bands leave no leaking default), and an
  OUT1 != OUT2 run (no input makes the solver non-deterministic).

**Absent block means byte-identical.** No engine, writer or app source changed in this step, so no
committed design without a generator block can change its saved bytes or its solve; the full native
battery, which byte-gates them, passes.

**Docs.** `native-cad-document.md` gains "Cold plate parameters (`plate.generator`)" (format,
open and lowering precedence, unreadable blocks, edits, ports, web) and its evidence paragraph.
`PLAN-v2.md` gains the dated amendment "E18 2A: the parametric cold-plate generator", appended,
recording 2A inside E18 (ruling 4). The E18 kickoff's "Outstanding for the owner" gains the Windows
check of the 2A.6 pins and the ruling 35 replacement decision; the 2A.6 checkbox is not ticked.

**Ruling 35's carried item** (a readable version-1 block replaced by New cold plate keeps the old
block's unknown keys, whatever the patterns, and, Parallel over Parallel only, its hand-written
`firstPass`). 2A.4 left it as built (its evidence, item 4). Still open; behaviour not changed here.
Recorded as known behaviour in the CAD note and as an owner item in the kickoff. Correction from the
2A.6 review: ruling 35, the 2A.2 evidence ("unknown keys are kept for an edit to the same block
only") and the `generatorReplacedBlock` comment in `geometry_document_test.cpp` say the narrower
thing. `patchGenerator` replaces the block whole only when the old or the new block cannot be read
as version 1; a probe with a readable serpentine block carrying an unknown key, then
`createColdPlate(Parallel)`, kept the key. The test comment is not this step's file; the owner
decides with the ruling-35 item whether to change the writer or correct the comment and add a case.

**Labels for 1D.3** (ruling 42), the on-screen strings of 2A.4, as in the source:

- Geometry card: button "New cold plate"; its popup "Parallel" and "Serpentine"
  (`geometry_panel.cpp`).
- Card title "Cold plate parameters"; pattern line "Parallel bores" or "Serpentine"; fields
  "Length", "Width", "Height", "Channel count", "Channel width", "Channel depth", "Fin thickness",
  "Cover thickness", "End wall", "Port diameter"; choices "Inlet end" ("x min end", "x max end")
  and, for a serpentine of more than one pass, "First pass" ("y min side", "y max side"); readouts
  "Pitch" (hidden for one channel), "Floor", "Side wall", "Channel length", "Thinnest feature";
  buttons "Detach" and "Regenerate" (`plate_panel_model.{hpp,cpp}`).
- Undo step names: "New cold plate", "Edit cold plate", "Detach cold plate", "Regenerate cold
  plate" (`app_state.cpp`).
- The port lock tooltip "Detach the generator to edit ports" is 2B's (`port_placement_model.hpp`);
  2B.6's line already carries the port labels.

**Test 10, manual build and iterate** (spec 2A; the owner's; NOT RUN here). In the native app
(`cryostudio.exe` on Windows, `cryostudio` here), Plate lab:

1. Geometry > "New cold plate" > "Parallel". Expect 8 bores and two port bands in the viewport.
2. Run; note Tmax.
3. "Cover thickness" to 5 mm, Tab out, Run. Expect the view rebuilt and Tmax changed.
4. "Channel count" to 10, Run. Expect the view rebuilt and Tmax changed.
5. Ctrl+Z twice. Expect 8 bores and a 3 mm cover.
6. File > Save, close the app, reopen the file. Expect the same card values.
7. "Fin thickness" to 0. Expect an error under the field naming 0.5 mm, and the plate unchanged.
8. "New cold plate" > "Serpentine", Run. Expect the Uniform notice and a run that finishes without
   `CHANNEL_PORT_LEAK`.

Not run: the app window was not opened in this agent session; the headless half of step 8
(the serpentine solves at Uniform 0.5 mm with no leak) is what test 8 covers.

**Gates.** On the committed tree (`babbeb6`; the later commits are docs only):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native` →
  `native build OK`, `100% tests passed, 0 tests failed out of 268`,
  `Total Test time (real) =  55.83 sec`, `native ctest gate PASSED` (log
  `native-ctest-20261124-122617.log`: `cryostudio::plate_e2e_generator ... Passed 3.93 sec`,
  `cryostudio::plate_e2e_generator_mesh ... Passed 0.07 sec`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3` →
  `wincross compile check PASSED` (log `wincross-20261124-122718.log`).
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 web`, run because
  `validation/` changed, on `90bf4a5` → `Test Files  135 passed (135)`, `Tests  2070 passed (2070)`, `All 48 goldens match.`,
  `web gates PASSED` (log `gates-web-20261124-122810.log`).

Not verified: the pins on Windows; the mesh test in a build without CoolProp (registered unguarded
and needs no CoolProp by construction, but no such build was run); test 10; the cross-compiled
build's tests (compile only).

### Wave 16 merge on Linux aarch64 (2026-11-24)

2F.3 (PR #140), 2F.4 (PR #141), 2F.5 (PR #142), 2F.6 (PR #143), 2E.4 (PR #144), 2E.6 (PR #145) and 2A.6 (PR #146) merged into `agent/e17-e18-integration` ([F] ruling 43). On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 273` (log `native-ctest-20261124-133618.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- `gates.sh web`: 135 test files and 2070 tests passed; all 48 goldens match (log `gates-web-20261124-133816.log`). It was run because 2F.4 changed `native/apps/cryostudio/ui/platelab/plate_panel_model.cpp`, which two web tests read, and 2A.6 added a design under `validation/designs/` (E17 ruling 43 gives the rule).

No file outside this status file conflicted. The union merge left no repeated section or row here. One formula in the 2F.6 entry was rewritten as LaTeX with this record.

### 2F.8 — 2026-11-24

Branch `agent/e18/2f.8-docs-review-walkthrough` from `agent/e17-e18-integration` at `11496fa`.
Code commit `68b1961`; this entry and the documents are the docs-only commit after it. Linux
aarch64, GCC 13.3, preset `dev-linux-gcc`.

**Review findings carried by ruling 43, fixed.**

- (a) `presentLoopSecondaryResults` decides the Reynolds row's Warning tone from
  `SecondaryLoopResult::laminar.supply || laminar.ret`; `kLineLaminarReynolds` and `isLaminar` are
  deleted, and the hint names `LINE_LAMINAR` without the 2300 threshold. New test block in
  `cryostudio::loop_panel_model`: Re 1850 with both flags false is not warned; Re 4100 with
  `laminar.ret` true is warned and the hint has no "2300".
- (b) `resolveLoopFieldBlur` answers Invalid when `strtod` reads a non-finite number; tested with
  `1e999`, `-1e999`, `inf`, `nan` and `  INFINITY`. The header comment now says what it parses
  (`strtod` after leading spaces and tabs, trailing text ignored, a non-finite result Invalid) and
  that it is not the plate field's `parseFloatPrefix`: `strtod` also reads hexadecimal.
- (c) `kEditCoolantLabel` is one `inline constexpr` in `loop_panel_model.hpp`, used by the panel
  setters and by `commitCustomFluid`; both file-local definitions are gone.
- (d) New `loopFieldShownText(const LoopNumberField&)` in the model (`formatNumberFieldValue` at the
  field's digits, "" for an absent key). `loop_panel.cpp` draws it and passes it as `shown`; the
  test's blur helper uses it in place of `std::to_string`, so re-entering the shown "6" is checked
  as Unchanged (and "6.0" as a Commit that the setter finds unchanged).
- (e) Comments: `kCustomFluidLabelMaxBytes` (79 is the longest label accepted; the parser refuses 80
  or more), the `spanText` example (now the built text), `yLabel` ("ΔP" with no unit; `yMaxLabel`
  carries it), and the `afterDocumentReplaced` comment in `window_app.cpp` (names the undrained
  Apply request; rewrapped to its neighbours' width).
- Not changed, as the brief says: `chillerSinkStash` is still wiped on a plate-changing undo and on
  leaving Plate Lab.

Negative control (source restored and rebuilt afterwards): with the `isfinite` check removed and the
Reynolds tone back on a `Re < 2300` rule, `cryostudio_loop_panel_model_test` fails 7 checks: the five
`blur: a non-finite number is invalid: …` rows, `2F.8: Re 1850 with both laminar flags false is not
warned` and `2F.8: Re 4100 with laminar.ret true is warned, and the hint names no threshold`.

**Acceptance test 10.** On the native gate's build of `68b1961`:

```
ctest --test-dir native/build/dev-linux-gcc -R "cryostudio::(loop_panel_model|plate_panel_model|results_panel_model|plate_lab_view_model|builder_view_model|coolant_fluid_editor_model|coolant_preview|e16_defaults|save_roundtrip|determinism_guard|plate_e2e_loop.*)|app::(app_state|loadmap|plate_loop_config|secondary_loop_config)|coupled::(secondary_loop|determinism_guard)" -j 4
100% tests passed, 0 tests failed out of 22
ctest --test-dir native/build/dev-linux-gcc -R "^cryostudio::solver_thread$"
1/1 Test #255: cryostudio::solver_thread ........   Passed    3.79 sec
```

`solver_thread` passed alone, with no timeout. The re-dump, with the 2D.6 command
(`CRYO_HOST_THREADS=N … --open <fixture> --plate-use-sample --run-plate-loop --cpu-threads N
--dump-plate-loop-json <out>`, `N` = 1 and 4; the heat arm is the curve fixture with
`"heatToFluid": true` after `"efficiency": 0.6`). Each 1-thread dump is `cmp`-equal to its 4-thread
dump, and every SHA-256 and size equals the value 2D.6 recorded:

| Fixture | SHA-256 | Bytes |
|---|---|---|
| `plate-e15-loop-secondary-setpoint` | `3185170b88e45e28e3a730dfd461915ba71e5f3dcdad1a833ec2967ec26ab0d3` | 834,744 |
| `plate-e15-loop-secondary-ua` | `c9c3bd121277a8d11a4735a845aea4c23ce8297bb56925b1bb75c9aa45ed367c` | 837,328 |
| `plate-e15-loop-secondary-cycle` | `2b2eb63e5e0063425080a246f9eaf26df3da4d6b2b68e239351f8043bed2f88e` | 835,928 |
| `plate-e15-loop-secondary-curve` | `16b43eaa6366dde743730e89d08ae253629cf809398a475374b81f765a6522c7` | 835,018 |
| curve, `heatToFluid: true` | `9444392d8aacbec95db2af23c9038773e3273b701a3caacb780bb9daf58a8203` | 835,180 |
| `plate-e13-loop-series-e0` | `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` | 1,189,341 |
| `plate-e13-loop-2x1` | `0b0cf7f852dcad7815228a778e3470a1ff3885425f7768cd4ab286279a6904dc` | 1,435,328 |

`git diff agent/e17-e18-integration` touches no file under `native/libs` and no `*_ENGINE_VERSION`.
The E15 M5 gate command (`cryostudio::(loop_panel_model|plate_panel_model|results_panel_model|plate_lab_view_model|determinism_guard)|app::(app_state|loadmap)`)
reads `100% tests passed, 0 tests failed out of 7`.

**Acceptance test 12, the engineer walkthrough: NOT RUN.** It is the owner's. Its script, with the
values to record and an empty "On screen" column, is in `docs/design/e15-coolant-loop-status.md`,
"M5 walkthrough (spec 2F test 12)". The same cases were run headless from the CLI and are labelled
as such there, never as seen on screen: setpoint fixture supply / return 258.150 / 258.265 K, pump
82.1 kPa / 41.0 W, margin 23.98 K, no warnings; setpoint 237.15 K runs with
`COOLANT_FREEZE_MARGIN` (2.975 K) and both lines `LINE_LAMINAR` (Re 2128 / 2141); setpoint 233.15 K
refuses with the `COOLANT_BELOW_FREEZE` text; cycle fixture with `--apply-loop-to-evaporator`:
`mediumInletT=252.98058457107925 K`, re-solved `Te=251.89657209831239 K COP=2.5374282497615361`,
`seam=6.527e-08 OK`.

**Documents.** `e15-coolant-loop-status.md`: header sentence, the M5 rows, "M5 recorded deviations"
and the walkthrough. `PLAN-v2.md`: the appended amendment "E15 adopted; M5 built by E18 2F"; it
carries no decision number (E18 assigns no D-E15 number). `PLAN-E15-kickoff.md`: the status line.
`SCOPE-STATUS.md`: E15 is adopted, not PROPOSED. `README.md`: E15 leaves the proposals sentence and
joins the later-work sentence. No rule is added to `CLAUDE.md` or `AGENTS.md`. No `docs/user` guide
exists, so none quotes the Builder note.

**Adversarial review.** Spec 2F's step 8 names one. It is the single phase-2 review under E18-F1,
which the [F] session runs on its own; it is not part of this step, and no review findings of this
step's own are written into the documents.

**Files.** Code: `loop_panel_model.{hpp,cpp}`, `loop_panel.cpp`, `coolant_fluid_editor_model.{hpp,cpp}`,
`window_app.cpp`, `tests/loop_panel_model_test.cpp`, and `apps/cryostudio/CMakeLists.txt`, which
links `ui/platelab/number_field_model.cpp` into `cryostudio_loop_panel_model_test` and
`cryostudio_coolant_preview_test` (both compile `loop_panel_model.cpp`, which now calls
`formatNumberFieldValue`). Nothing under `src/`, `validation/` or `scripts/` changed, and
`plate_panel_model.cpp` did not change, so the web gate was not run. No [F]-owned header changed.

**Review round 2 (docs and one comment).** Code commit `d733105` follows the review: the E15 status
record's Kickoff paragraph now says ADOPTED (it still read "adoption pending"), README's paragraph
is rewrapped, and the link-contract comment in `loop_panel_model.hpp` names the
`number_field_model.cpp` dependency (comment only; no code change). The gates below were re-run on
`d733105`; the test 10 and walkthrough results above are of `68b1961` and the code is unchanged
since.

**Gates, on `d733105`.**

- `/home/jiachengliu/cryo-baseline/gates.sh <worktree> native`: `native build OK`,
  `100% tests passed, 0 tests failed out of 273`, `native ctest gate PASSED` (log
  `native-ctest-20261124-141628.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh <worktree>`: `wincross compile check PASSED`.
- Web gate not run: no web-read file changed.

**Not verified.** Nothing of 2F was drawn or seen on screen, here or anywhere; the walkthrough is
the owner's, on Windows. The headless values are Linux aarch64 values (E18 [F] ruling 8). The
`_WIN32` paths compile under wincross and are not executed.

### Wave 17 merge on Linux aarch64 (2026-11-24)

2F.8 (PR #147) merged into `agent/e17-e18-integration` ([F] ruling 44). On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 273` (log `native-ctest-20261124-142318.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- Web gate not run: the merge changed no file under `src/`, `validation/` or `scripts/`, no package file, and none of the native files the web tests read (E17 ruling 43).

No file conflicted. The phase-2 adversarial review under E18-F1 ran on the tree before this merge (`11496fa`); ruling 44 holds its findings and the three steps that answer them (2D.8, 2E.8, 2A.7).

### 2D.8 — 2026-11-24

Branch `agent/e18/2d.8-duct-model-corrections`, cut from `agent/e17-e18-integration` at `1c6f11a`.
No pull request: the orchestrator opens it. Code commit `a0e1448` (engine change, tests, version
bump, re-pins), documentation commit `dfc59be`; this entry is the evidence commit. The build agent wrote this
entry and was cut off before committing it; the [F] session committed it unchanged except for the
web gate line. Linux aarch64,
GCC 13.3, `dev-linux-gcc`.

**What changed** ([F] ruling 44, findings HT-1, HT-2, HT-3 and pressure-drop F1, N1 to N3 and
F1-2B-04 of the phase-2 review).

1. Section between the ports. `ductSectionFromVoxels(input, bins)` (new, `duct.hpp`) groups the
   channel's cells that are neither inlet nor outlet port cells and have a finite `s` into
   stations of one `\mathrm{round}(s/\Delta x)`; a station's area is its count times `\Delta x^2`,
   and `A_c` is the median station area. Fewer than three stations keep spec 2D's
   `V/(L + \Delta x)` (a comment and `DuctSection::measured` say so).
2. Legs. Each station's parts are counted with 26-neighbour connectivity (union-find over the
   station's sorted linear indices); `N` is the lower median, so it stays a count.
   `ductShapeFromSection(bins, extraLength, section)` gives `\gamma = (A_c/N)/D_{h,c}^2` with
   `D_{h,c}` the median of `bins.Dh` as before, and `DuctShape::legs = N` (trailing, default 1).
   A branched channel keeps the square values and `CHANNEL_TOPOLOGY_BRANCHED`; otherwise `N > 1`
   raises `SP_PARALLEL_LEGS` (Info, registered in `warnings_registry.cpp`, factory
   `spParallelLegs` in `singlePhase/warnings.cpp`): "Single-phase channel 0: its section between
   the ports holds 4 parallel legs. They are treated as 4 equal ducts with an equal flow split, and
   the header losses are not modelled." The resolution check (`CHANNEL_RESOLUTION_LOW`) now divides
   the binned area by `N`, so it judges one leg.
3. Channel flux. `SinglePhaseMarchInput::channelFlux` (trailing, default false) marches every bin
   at `G_c = \dot{m}/A_c` for Re, friction, acceleration and the reported G;
   `SinglePhaseFieldPack::channelG` (trailing, default 0) gives the h field the same flux. The
   Uniform couple sets both (`channelG = split.mdot_i / A_c`, the same expression the march uses;
   the split returns the `\dot{m}` its results were marched at). With both defaults the march and
   field are unchanged, so spec 2D test 3 (synthetic bins, the Bernoulli area step) still passes.
4. Adaptive: `A_c = V/L`, `N = 1`, per-bin flux (see "Adaptive" below).
5. `E7_SP_ENGINE_VERSION` `e7-sp-native-1.0.0` to `e7-sp-native-1.1.0` in the code commit (E18-F1
   row added). Review notes: `fmtChannelDeltaP` and `fmtLoopDeltaP` drop the sign of a value that
   rounds to zero; the Total ΔP row uses `fmtChannelDeltaP`; the six couple banners name
   `E1_ENGINE_VERSION`, `E7_SP_ENGINE_VERSION_NATIVE` and `cryo::E7_SC_ENGINE_VERSION` instead of
   literals. The 2D.2 entry carries a dated correction of its Reynolds number (348 to about 990;
   the review called it the 2D.6 entry).

**Where the Uniform single-phase path still reads `bins.A`, and why that is right.** (a) The
march's charge, `\sum_j \rho_j A_j \Delta s`: volume bookkeeping, the binned areas sum to the
volume. (b) `CHANNEL_RESOLUTION_LOW` in `couple.cpp`: it counts voxels per section, now per leg.
(c) `meanAreas` in `couple.cpp`: only the flow split's starting share between channels; the split
iterates to equal ΔP, so the start does not set the answer. (d) `march.cpp` still reads
`bins.A[j]` and `bins.A[j+1]`, but under `channelFlux` the flux does not use them (the read stays so
the per-bin branch is one expression). `channelGeodesic`'s own branched test reads its raw bin
areas and is unchanged, as the ruling requires.

**Tests** (each fails on the code before this step; negative controls below).

- (a) and (b), `plate::singlephase_unit` `testPortDepthInvariance`: a 4 x 4 mm voxel bore at
  `\Delta x` = 1 mm, port regions 1, 2, 3 and 5 layers deep, adiabatic at constant density:
  `A_c` = 16 mm² to `10^{-9}`, `\alpha = 1`, the same shape bit for bit, ports
  `1.5\,G_c^2/(2\rho)` with the true section to `10^{-9}`, `|\Delta p_{acc}| \leq 10^{-9}` of the
  dynamic head (it is exactly 0), every bin's G equal to `G_c`, P strictly falling, parts summing to
  ΔP. Friction and h per bin agree across depths to `10^{-9}` for bins 2 to `n - 3` of the
  shortest channel. Justification: those bins hold the same section, perimeter and edges; only the
  rounding of `\Delta s = L/n_{bins}` separates them. Bins 0, 1, `n - 2` and `n - 1` differ by
  construction: the bore's end caps lie in the port layers, enter the binned perimeter of the end
  bins and, through the 3-bin smoothing, their neighbours. Heated (fixture table, 50 W):
  `\Delta p_{acc} = G_c^2(1/\rho_{out} - 1/\rho_{in})` to `10^{-9}`.
- (c) `testLegCount` and `testCoupleManifold`: the reviewers' manifold (`mkplate.py` geometry, built
  cell by cell) reads `N = 4`, `A_c` = 64 mm², `\alpha = 1` and the square's `fRe_D` and
  `Nu_{H1}` to `10^{-9}` (the voxel bores are exact); the four separate bores read one leg,
  16 mm² and the square. Through `simulatePlate` on a mesh of the same cells: one channel, one
  `SP_PARALLEL_LEGS`/info (registered, the message above byte for byte), no
  `CHANNEL_TOPOLOGY_BRANCHED`, and the port loss of one separate bore at the same per-leg flux to
  `10^{-9}`; the separate plate: four channels, no `SP_PARALLEL_LEGS`.
- (d) `testLegCount`: slots 20 x 2 and 20 x 1 mm at port depths 2 and 5: one leg, the true
  section, `\alpha` 0.1 and 0.05 with their `fRe_D` and `Nu_{H1}` to `10^{-9}`. A channel with
  fewer than three stations keeps `V/(L + \Delta x)` and one leg.
- (e) `testGeneratedSerpentine`: the default serpentine (the design's generator block) at 0.5 mm,
  through `simulatePlate`, adiabatic: one channel, no legs or branched warning, `A_c` read back
  from the port loss within 1 % of 16 mm² (16.000), acceleration under `10^{-6}` of the dynamic
  head, P falling monotonically. The `\alpha` criterion of (e) is not met; see "Not as specified".
- (f) `plate::duct` `testFixtureSections`: the straight fixture through the section: `A_c` 20 mm²
  and `\alpha = 0.8` to `10^{-9}`, bit-identical rerun; serpentine fixture within 3 % / 4 % (it
  now reads the square exactly, 56.918 / 3.610224); branched: the square values. The existing
  spec 2D test 2 checks of `ductShapeFromBins` pass unchanged.
- (g) `testCoupleManifold`: Adaptive on the manifold is refused, `E16_ADAPTIVE_UNAVAILABLE`
  "Curved channel forks or contains multiple section contours." (before and after). Single bores
  unchanged, shown by dumps below.
- (h) The two-phase and supercritical goldens and fixtures pass unedited in the battery; the
  two-phase loop dump `plate-e13-loop-2x1` and `plate-e13-loop-series-e0` re-dump to the same
  SHA-256.
- Review notes: `cryostudio::results_panel_model` (Total ΔP reads "63.5 Pa"; a split with
  acceleration `-2.908964366268671 \times 10^{-5}` Pa reads "acceleration 0 Pa"),
  `cryostudio::loop_panel_model` (`fmtLoopDeltaP` of `-2.9 \times 10^{-5}`, -0.04 and 0.04 is
  "0 Pa", of -0.06 "-0.1 Pa").

Negative controls (each restored, rebuilt and rerun green): the test march with `channelFlux`
false fails 13 checks (acceleration, flux, monotone P, the heated identity, per-bin friction); the
couple with spec 2D's `ductShapeFromBins(bins, dx)` fails the manifold warning and per-leg port
loss and the serpentine's 1 % section (17.34 mm²).

**Pins re-minted** (reasons recorded where 2D.6 recorded its own).

| Test or fixture | Old | New | Why |
| --- | --- | --- | --- |
| `validation/golden/expected/native-sp/plate-sp-waterblock.json` (`plate::singlephase_golden_test`) | SHA-256 `4eb8771e…`, 698,991 bytes, `e7-sp-native-1.0.0` | SHA-256 `97846eaa2a2f89ae496b2527360c52d87dc9163df590d39b3c1389b39904071b`, 699,277 bytes, `e7-sp-native-1.1.0` | Deleted and regenerated with `--gen` in two processes, byte-identical; `--gen` then refuses to overwrite. Tmax 325.1648 to 324.7666 K, TbaseAvg 322.0266 to 321.5318 K, Rjc 0.11013 to 0.10766 K/W, totalDP 63.457 to 64.279 Pa, ch0 friction / ports / acceleration 30.505 / 29.041 / 3.918 to 34.153 / 30.107 / 0.026 Pa, hMean 2277.56 to 2405.73; mixed exit T 302.392335 K both (`2.9 \times 10^{-6}` K apart), outer iterations 4. |
| `cryostudio::solver_thread`, sp golden pin | the values above | copied from the new golden | Its comment says to re-copy on regeneration. |
| `cryostudio::plate_cli_json`, `"the port part uses the orchestrator's A_c"` | Uniform `A_c = V/(L + dx)` | Uniform `A_c` = 20 mm², the sample bore's true section | The rule changed by ruling 44; Adaptive keeps `V/L`. Version literals 1.0.0 to 1.1.0 there, in `export_stamp_test` and `results_panel_model_test`. |
| `plate_e2e_loop_secondary_curve`, 22.5 L/min floor arm | −69907.4 Pa | −69803.7 Pa | Lines unchanged; the plate drop falls by about 0.1 kPa. |
| `native/tests/fixtures/plate-generated-serpentine.sha256`, dump | `6243e7f8…` | `f13dd0cc52afa83bb408749f200ba157487b20f7ebcf123a2ce7b1fe52e1b9a9` | The single-phase numbers; the design pin `a945346e…` did not move. |
| E15 loop dumps and walkthrough values | 2D re-record | `docs/design/e15-coolant-loop-status.md`, "E18 2D.8 re-record" and the M5 walkthrough rows | Re-dumped at 1 and 4 threads, `cmp`-identical; setpoint `1a208394…`, UA `04b95a6b…`, cycle `5e928c46…`, curve `09a70feb…`, curve heat arm `f6accdc7…`; series-e0 and 2x1 unchanged. Plate ΔP 35.6 / 39.4 / 38.4 to 34.1 / 39.2 / 38.1 kPa, pump ΔP 82.1 / 89.9 / 88.1 to 80.5 / 89.7 / 87.7 kPa; the M5 step 3 pump row and step 6 `mediumInletT`, Te and COP moved in the last digits, and are marked so. |

`EXPECT_ITER`, the ceiling twins, `plate::source_body`, `props::custom_table`,
`cryostudio::e16_defaults` and every other pin hold without an edit. The E16 Waterblock is an
Adaptive case, which this step leaves numerically unchanged.

**Demonstration** (the built `cryostudio` of this tree, the reviewers' designs and STL files under
`/home/jiachengliu/cryo-baseline/f1-review/`; command
`cryostudio --open <case>.design.json [--import-stl <stl> | --plate-use-sample] --run-plate --cpu-threads 8 --dump-plate-json <out>`).
"Before" is a build of `1c6f11a`, "after" of the code commit; `\alpha` and `A_c` were read from a
temporary print in `couple.cpp`, removed again (the committed binary's dumps are `cmp`-identical
to the printing build's for `manifold_lo`, `separate`, `serp_adiab` and the five-layer 200 W sample
plate). "Downstream h" is the range over the five bins before the last.

Manifold (one connected cavity) against the four separate bores, Uniform 1 mm, water at 300 K:

| Case | hMean before → after, W/m²K | Downstream h before → after | Friction before → after, Pa | Tmax before → after, K | Shape after |
| --- | --- | --- | --- | --- | --- |
| manifold, 0.002 kg/s, 20 W | 1501.1 → 1274.9 | 851–1185 → 699–813 | 3.851 → 3.153 | 305.625 → 306.433 | `A_c` 64 mm², `N = 4`, `\alpha = 1` (was 71.07 mm², 0.064); `SP_PARALLEL_LEGS` |
| separate, 0.002 kg/s, 20 W | 1278.4 → 1343.7 | 809–844 → 803–889 | 3.142 → 3.368 | 306.531 → 306.415 | 16 mm², `\alpha = 1` (was 16.29 mm², 0.764) |
| manifold, 0.02 kg/s, 200 W | 2901.4 → 2720.7 | 1443–1985 → 1487–1697 | 61.39 → 67.38 | 327.857 → 330.156 | as above |
| separate, 0.02 kg/s, 200 W | 2714.0 → 2862.1 | 1640–1716 → 1674–1793 | 64.92 → 72.35 | 330.496 → 330.165 | as above |

The manifold's peak now sits 0.009 K below the separate bores' at 200 W (2.64 K below before).
Its hMean and last bins include the headers' walls, so they are not the separate bores' numbers;
its friction runs over its 54.83 mm geodesic, headers included.

The sample plate, inlet box 1, 2, 3 and 5 layers deep (`water-q0*` at about 0 W for the ΔP parts,
the same boxes at 2 x 100 W for hMean and Tmax), channel 0:

| Inlet layers | ΔP before → after, Pa | Friction | Ports | Acceleration | `\alpha` before → after | hMean (200 W) | Tmax (200 W), K |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 62.984 → 65.553 | 32.882 → 35.451 | 30.102 → 30.102 | `9.3 \times 10^{-8}` → `1.3 \times 10^{-7}` | 0.800 → 0.800 | 2226.4 → 2295.8 | 339.841 → 339.551 |
| 2 | 63.907 → 64.724 | 30.968 → 34.621 | 29.037 → 30.102 | 3.902 → `1.3 \times 10^{-7}` | 0.705 → 0.800 | 2277.4 → 2405.6 | 339.464 → 339.059 |
| 3 | 63.558 → 64.077 | 29.859 → 33.974 | 27.991 → 30.102 | 5.708 → `1.3 \times 10^{-7}` | 0.642 → 0.800 | 2325.5 → 2515.3 | 339.104 → 338.594 |
| 5 | 62.741 → 63.522 | 29.088 → 33.420 | 26.963 → 30.102 | 6.689 → `1.3 \times 10^{-7}` | 0.593 → 0.800 | 2370.8 → 2624.9 | 338.758 → 338.151 |

The ports, the shape and the acceleration no longer move with the box. Friction still falls with
depth because the geodesic `L` shrinks by one layer per extra seeded layer (55 to 52 mm), as the
ruling leaves it; per bin at equal distance from the port edge it is the same (test (a)).

The generated serpentine (`validation/designs/plate-generated-serpentine.design.json`, 0.02 kg/s):

| Case | ΔP before → after, Pa | Friction | Ports | Acceleration | `A_c`, mm² | `\alpha` | hMean | Tmax, K | Largest bin-to-bin pressure rise |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| adiabatic (0.01 W) | 4963.25 → 4872.84 | 3462.87 → 3696.97 | 1000.80 → 1175.87 | 499.6 → `1.4 \times 10^{-5}` | 17.343 → 16.000 | 0.549 → 0.837 | 6189.3 → 6802.3 | 300.001 → 300.001 | +300.3 → none (every step falls, the smallest by 16.2 Pa) |
| 200 W | 4939.19 → 4847.55 | 3437.20 → 3670.07 | 1001.25 → 1176.41 | 500.7 → 1.07 | as above | as above | 6323.5 → 6934.4 | 317.496 → 317.439 | +300.4 → none |

Uniform against Adaptive on the straight bore (Adaptive before and after are the same):

| Case | Uniform before | Uniform after | Adaptive |
| --- | --- | --- | --- |
| Sample plate, about 0 W: ΔP (friction / ports / acceleration), Pa | 63.907 (30.968 / 29.037 / 3.902) | 64.724 (34.621 / 30.102 / `1.3 \times 10^{-7}`) | 63.538 (33.436 / 30.102 / `-2.9 \times 10^{-5}`) |
| Four bores, 0.02 kg/s, 200 W: ΔP (friction / ports / acceleration), Pa | 145.41 (64.92 / 70.92 / 9.57) | 145.94 (72.35 / 73.53 / 0.066) | 143.84 (70.25 / 73.53 / 0.065) |
| Four bores, 200 W: hMean, Tmax | 2714.0, 330.496 K | 2862.1, 330.165 K | 2508.3, 331.744 K |

Uniform and Adaptive now agree on the ports to the last printed digit and on the acceleration of
the heated bores within 1 %. The Adaptive dumps of `water-q0-adaptive` and `separate_ad` are
byte-identical before and after once the version string is masked (`e7-sp-native-1.0.0` to
`1.1.0` in `channelsEngineVersion` is the only difference). The manifold on Adaptive is refused
before and after.

**Adaptive** (ruling 44 point iv). The reviewers' manifold does not run on Adaptive:
`curvedCenterline` refuses any channel with more than one CAD section contour, checked between every
pair of CAD vertex planes ("Curved channel forks or contains multiple section contours."), so no
accepted Adaptive channel has more than one leg. The rule that fits the Adaptive data is therefore
`N = 1` (the contour count) and `A_c = V/L`: `L` is the CAD length between the two port mouths,
which the ports must cover in full, and no port cell is a geodesic seed, so the depth of a port box
cannot move it (the reviewers' Adaptive sample plate already read ports 30.102 Pa, the true
section). Both go through `ductShapeFromSection`; `(A_c/1)/D_{h,c}^2` is bit-identical to the old
`\gamma`, and the per-bin flux stays.

**Not as specified, and doubtful cases.**

1. Test (e)'s "`\alpha` within 0.05 of 1" is not met: the generated serpentine reads
   `\alpha = 0.837` (`\gamma = 1.00789`). `A_c` is exact (16.000 mm²); `D_{h,c}`, the median of
   `bins.Dh` that the ruling keeps, is 3.9843 mm where the channel is 4 mm, because after each
   turn the chamfer front is oblique and a bin holds unequal layer counts in different columns, and
   `\alpha` has an infinite slope at `\gamma = 1`. The quantities the model uses are close:
   `fRe_D` 57.31 (+0.7 % on the square's 56.92), `Nu_{H1}` 3.646 (+1.0 % on 3.610). A station-based
   `D_{h,c}` (median over the same stations of `4 A_{station}/P_{station}`) measured 4.000 mm on the
   serpentine (1054 stations), 4.000 mm on the manifold and 4.444 mm on the sample bore; it would
   meet (e), but it departs from the ruling's "the median of bins.Dh as today", so it is left for
   [F]. The test asserts the rest of (e) and not this criterion.
2. Test (g)'s "Adaptive on the manifold gets the per-leg shape" cannot run: Adaptive refuses the
   manifold (above). The test asserts the refusal instead.
3. Doubtful: port-box walls. Every wall face inside a port box sits at `s = 0` and takes bin 0's
   entrance h. With the channel flux that h is higher than before (bin 0's inflated binned area
   used to lower its flux), so a deeper box raises hMean and lowers the peak more than before: 1.40
   K from one to five inlet layers on the sample plate at 200 W (1.08 K before); the reviewers'
   thick-port bores (inlet box to 12 mm, outlet from 48 mm) read hMean 1343.7 → 1828.5 and Tmax
   306.415 → 305.460 K against the normal boxes (before 1278.4 → 1470.2 and 306.531 → 305.859 K).
   Part of it is the legitimately shorter channel. The ruling does not cover these faces; one
   option for [F] is to give the port-region faces the h of the first station past the port.
4. What the ruling gives up, as it records: a Uniform channel whose section truly changes runs at
   its median section, a header narrower than its legs has its friction under-predicted, and header
   losses are not modelled (now said by `SP_PARALLEL_LEGS`).
5. The 2D.2 entry, not the 2D.6 one, holds the Reynolds sentence; the correction is appended there.

**Gates, on the committed tree.**

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` (on
  `dfc59be`): `native build OK`, `100% tests passed, 0 tests failed out of 273`,
  `native ctest gate PASSED` (log `native-ctest-20261124-151040.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` (on `dfc59be`):
  `wincross compile check PASSED` (log `wincross-20261124-151144.log`).
- Web gate: not run on the branch. A file under `validation/` changed, so the [F] session runs it on
  the merged tree. The builder's own web run was cut off before it finished and gives no result.

Files the web tests read (E17 ruling 43): none changed. The one `validation/` file is the native
self-golden `validation/golden/expected/native-sp/plate-sp-waterblock.json`; no web expected file
and nothing under `src/` changed.

**Not verified.** The Windows build (the self-golden, the dump pins and the loop SHAs are Linux
aarch64 values, [F] ruling 8); the `_WIN32` paths compile under wincross only. Nothing was seen in
a window: the warning's display, the "0 Pa" split row and the Total ΔP row are checked through the
panel models. Spec 2D test 11 (manual GUI) and the M5 walkthrough stay the owner's.

### 2D.8 amendment — 2026-11-24

The [F] amendment of 2026-11-24 (model point 5) and [F] amendment 2 (decision (a)), both at the
end of the step's task. Same branch. Code commit `b2b1a24` (point 5, committed red as WIP when the
build agent stopped on test (ii)), code commit `1f28980` (test (ii) restated as a bound, the
mechanism check, the re-minted pins), documentation commit `49f4d8f`; this entry is the evidence
commit. Linux aarch64, GCC 13.3, `dev-linux-gcc`. Engine version unchanged:
`e7-sp-native-1.1.0` has not left the branch.

**The rule.** On Uniform a wall face whose void cell is an inlet-port cell takes the developed
`h = Nu_{dev}\,k/D_{h,c}`, with `Re = G_c D_{h,c}/\mu` and bin 0's properties; its `T_f` stays bin
0's and its heat still goes to bin 0 (`binOfFace` unchanged). `Nu_{dev}` is
`singlePhaseDuctNuDeveloped(Re, Pr, shape)` in `duct.cpp`: `singlePhaseDuctNu` and it now share one
template, `blendDuctNu`, that holds the Re branches (laminar, the 2300 to 4000 blend, the turbulent
maximum), so the two cannot drift apart; the developed one passes a laminar term fixed at
`Nu_{H1}`. `ductChannelDh(bins)` exposes `D_{h,c}`, the median of `bins.Dh` the shape already
uses. `SinglePhaseFieldPack::inletPortFace` (trailing, `nullptr` by default) carries the per-face
flag; the Uniform couple sets it from `inletCells` and `faceVoidCell`. The entrance origin stays at
the port edge. The outlet port region is unchanged. `channelGeodesic`, `ChannelBins` and
`binOfFace` are unchanged. No new read of `bins.A`: the list in the first 2D.8 entry stands.
`duct.hpp` and `hField.hpp` carry no [F] banner, so no E18-F1 row is added; no [F]-owned header
changed in the amendment.

hMean (channel table, summary, export) and bin 0's mean h (`hBinMean[0]`) are face means and
include the port-region faces at the developed value; the downstream bins do not.

**Adaptive.** Its walls are binned by CAD axial position and no port cell is a geodesic seed, so no
Adaptive wall sits at `s = 0` because of a port box, and Adaptive is unchanged. Confirmed with dumps
of a build of `e0c9745` (a `git archive` of that commit built in scratch) and of this tree:
`separate_ad` (the four bores on Adaptive, 0.02 kg/s, 200 W) and `water-q0-adaptive` (the sample
plate on Adaptive) are `cmp`-identical, the version string included (both builds stamp
`e7-sp-native-1.1.0`).

**Tests** (`plate::singlephase_unit` and `plate::duct`).

- (i) `testInletPortWalls`: the 4 x 4 mm bore at 1 mm, heated 50 W, inlet box 1, 2, 3 and 5 layers
  (outlet 2): the flagged faces are exactly the inlet box's walls (16 per layer plus the end cap),
  all in bin 0, every one at the developed h to `10^{-12}` (recomputed from the definition), their
  `T_f` bin 0's; every face outside the port region in bins 2 to `n - 3` has the same h at equal
  distance from the port edge at every depth to `10^{-9}` (test (a)'s tolerance and justification;
  over 100 faces compared per depth).
- The residual's mechanism, in the same test: the sum of face h changes per added layer by
  `(h_{dev} - h(L))\,P\,\Delta x` summed over the slices that leave the entrance profile at the
  outlet end, within 15 %: measured -13684, -12536 and -11827 against -12168, -12295 and -11695
  W/m²K per layer (12 %, 2 %, 1 %; the first step also moves the end-cap bins 0 and 1 and their
  smoothing, which test (a) excludes). That is 0.8 % of the sum (1.624e6 at one layer), with
  `h_{dev}` = 541.5 against about 1300 at the last interior slice. The side-wall h at x = 44 mm,
  where test (ii)'s peak sits (x = 43.5 to 44.5 mm), rises with depth: 1298.3, 1308.6, 1319.1,
  1341.3 W/m²K at 1, 2, 3, 5 layers (asserted).
- (ii) `testInletPortPeak`, restated as a bound by amendment 2: through `simulatePlate` (60 x 8 x 8
  mm copper, 20 W over x 4 to 54 mm, 0.002 kg/s, inlet 300 K) the peak moves by less than 0.004 of
  its rise above the inlet per added inlet layer (about 0.063 K). Measured: 315.6632, 315.6347,
  315.6058, 315.5536 K at 1, 2, 3, 5 layers, that is -0.0285, -0.0289 and -0.0261 K per layer, at
  most 0.0018 of the 15.66 K rise; the bound is about twice that. The peak still falls.
- (iii) `plate::duct`: `singlePhaseDuctNu` tends to `Nu_{dev}` at large x for a laminar, a
  transition and a turbulent Re (from `b2b1a24`).
- (iv) A pack without the flag, and one with an all-zero flag, give the field of `e0c9745` bit for
  bit (recomputed by its formula), and the flag moves only the inlet-port faces; Adaptive dumps as
  above.
- (v) The two-phase and supercritical goldens and fixtures pass unedited in the battery;
  `plate-e13-loop-2x1` (two-phase) and `plate-e13-loop-series-e0` re-dump to their recorded
  SHA-256.

Negative controls: with the couple's flag set to `nullptr` (the field of `e0c9745`), test (ii)
fails all three steps, at -0.2844, -0.2683 and -0.2497 K per layer against bounds of 0.060, 0.059
and 0.058 K; restored, rebuilt, green. On `e0c9745` itself the test file does not compile
(`singlePhaseDuctNuDeveloped`, `inletPortFace` do not exist there).

**Pins** (reasons recorded where 2D.6 and the first 2D.8 entry recorded theirs).

| Test or fixture | Before 2D.8 | After the first 2D.8 commits (`e0c9745`) | Now | Why |
| --- | --- | --- | --- | --- |
| `validation/golden/expected/native-sp/plate-sp-waterblock.json` (`plate::singlephase_golden_test`) | SHA-256 `4eb8771e…`, 698,991 bytes, `e7-sp-native-1.0.0`; Tmax 325.1648 K, Rjc 0.11013 K/W, totalDP 63.457 Pa, ch0 hMean 2277.56 | `97846eaa…`, 699,277 bytes, 1.1.0; Tmax 324.7666 K, TbaseAvg 321.5318 K, Rjc 0.10766 K/W, totalDP 64.279 Pa, ch0 34.153 / 30.106 / 0.026 Pa, hMean 2405.73, 4 outer iterations | `93e8594df1f4c10e8e27b81cdb78b682580012a5a0b9d1f1cbb47362206d02c0`, 699,172 bytes, 1.1.0; Tmax 326.4179 K, TbaseAvg 323.6345 K, Rjc 0.11817 K/W, totalDP 64.323 Pa, ch0 dP 64.341 (34.199 / 30.115 / 0.026 Pa), hMean 1982.22, mixed exit 302.392336 K, 3 outer iterations | The inlet port region's walls take the developed h. Deleted and regenerated with `--gen` in two processes, byte-identical; `--gen` then refuses to overwrite. The test's banner comment names the rule. |
| `cryostudio::solver_thread`, sp golden pin | values of the 1.0.0 golden | values of `97846eaa…` | copied from `93e8594d…` (Tmax, TbaseAvg, Rjc, mixed exit T, totalDP, the five per-channel dP and hMean) | Its comment says to re-copy on regeneration; the comment records both moves. |
| `cryostudio::plate_cli_json`, port part | Uniform `A_c = V/(L + dx)` | `A_c` 20 mm² | unchanged, passes unedited | The section does not move under the amendment. |
| `plate_e2e_loop_secondary_curve`, 22.5 L/min floor arm | −69907.4 Pa | −69803.7 Pa | −69804.6 Pa | Lines unchanged; the plate's drop rises by 0.9 Pa through its fluid properties. |
| `native/tests/fixtures/plate-generated-serpentine.sha256`, dump | `6243e7f8…` | `f13dd0cc…` | `ee2e056e8df533723935eab9d37fd0a7e5a03af28f51a11b5dce2cc838dccc1f` | The single-phase numbers; the design pin `a945346e…` did not move (the test checks it first and passed it). |
| E15 loop dumps, setpoint / UA / cycle / curve / curve heat arm | `3185170b…` / `c9c3bd12…` / `2b2eb63e…` / `16b43eaa…` / `9444392d…` | `1a208394…` / `04b95a6b…` / `5e928c46…` / `09a70feb…` / `f6accdc7…` | `7d6f621b…` / `925e82eb…` / `3dba0a7a…` / `8d4c6aa5…` / `3b9f915e…` | `docs/design/e15-coolant-loop-status.md`, "E18 2D.8 amendment re-record": 1 and 4 threads `cmp`-identical; series-e0 and 2x1 unchanged. |
| E15 walkthrough (M5 step 6) | `mediumInletT` 252.98058457 K, Te 251.89657210 K, COP 2.53742825 | 252.98060039 K, 251.89658696 K, 2.53742927 | 252.98051612 K, 251.89650778 K, 2.53742382; seam `6.895 \times 10^{-8}` | Rows marked in place; step 3's pump row keeps 80.5 kPa / 40.3 W. Peak T of the three walkthrough loops 282.41 / 277.13 / 278.31 → 282.56 / 277.39 / 278.54 K. |

`EXPECT_ITER`, the ceiling twins and every other pin hold without an edit.

**Demonstration** (the built `cryostudio` of `e0c9745`, from a `git archive` of that commit built in
scratch, and of this tree; command
`cryostudio --open <case>.design.json [--import-stl <stl> | --plate-use-sample] --run-plate --cpu-threads 8 --dump-plate-json <out>`;
the designs and STL files under `/home/jiachengliu/cryo-baseline/f1-review/`). The `e0c9745`
build's dump of the four-layer sample plate is `cmp`-identical to the one the build agent made
before stopping, a check that the two builds agree. hMean is channel 0's (the four separate bores
agree to 0.1 W/m²K).

| Case | `e0c9745`: hMean, W/m²K / Tmax, K | Now: hMean / Tmax | Now: warnings |
| --- | --- | --- | --- |
| `separate_lo` (inlet box x 2 to 4 mm, outlet 56 to 58 mm), 0.002 kg/s, 20 W | 1343.7 / 306.415 | 1131.4 / 306.905 | none |
| `separate_lo_thickports` (inlet box to 12 mm, outlet from 48 mm) | 1828.5 / 305.460 | 1091.7 / 306.834 | none |
| manifold `manifold_lo`, 0.002 kg/s, 20 W | 1274.9 / 306.433 | 1051.5 / 306.953 | `SP_PARALLEL_LEGS` (both) |
| four separate bores `separate_lo`, the same | 1343.7 / 306.415 | 1131.4 / 306.905 | none |
| manifold, 0.02 kg/s, 200 W | 2720.7 / 330.156 | 2200.7 / 332.036 | `SP_PARALLEL_LEGS` (both) |
| four separate bores, 0.02 kg/s, 200 W | 2862.1 / 330.165 | 2372.2 / 331.825 | none |
| generated serpentine, adiabatic (0.01 W) | 6802.3 / 300.001 | 6793.1 / 300.001 | `ENERGY_IMBALANCE` (both; the reviewers' near-zero load) |
| generated serpentine, 200 W | 6934.4 / 317.439 | 6925.1 / 317.440 | none |

The generated serpentine's ΔP does not move adiabatic (4872.844 Pa: friction 3696.972, ports
1175.872, acceleration `1.4 \times 10^{-5}`) and moves by 0.008 Pa at 200 W (4847.554 to
4847.562).

The sample plate at 2 x 100 W, inlet box from x = 1.2 or 1.5 mm to 2.8, 4.0, 4.8, 6.5 and 6.8 mm
(1, 2, 3, 4 and 5 layers; geodesic `L` 55, 54, 53, 52, 51 mm), channel 0, `e0c9745` → now:

| Inlet layers | Tmax, K | hMean, W/m²K | ΔP, Pa | Friction | Ports | Acceleration |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | 339.551 → 340.737 | 2295.8 → 2001.2 | 65.129 → 65.159 | 35.000 → 35.029 | 30.103 → 30.105 | 0.0250 → 0.0255 |
| 2 | 339.059 → 340.721 | 2405.6 → 1982.0 | 64.293 → 64.331 | 34.165 → 34.201 | 30.103 → 30.105 | 0.0250 → 0.0255 |
| 3 | 338.594 → 340.702 | 2515.3 → 1964.4 | 63.641 → 63.686 | 33.514 → 33.556 | 30.102 → 30.104 | 0.0249 → 0.0254 |
| 4 | 338.151 → 340.684 | 2624.9 → 1947.6 | 63.073 → 63.133 | 32.952 → 33.003 | 30.096 → 30.104 | 0.0248 → 0.0254 |
| 5 | 337.728 → 340.669 | 2734.5 → 1931.1 | 62.568 → 62.633 | 32.448 → 32.504 | 30.095 → 30.104 | 0.0248 → 0.0254 |

Correction to the first 2D.8 entry (appended, the entry stands as written): its sample-plate row
"5" was a four-layer box (the reviewers' `water-q0-in-wide`, x 1.5 to 6.5 mm, `L` 52 mm), so its
"1.40 K from one to five layers" is from one to four; from one to five the peak fell 1.82 K on
`e0c9745`. The table above has both rows.

**The residual.** The depth of the inlet box still moves the peak, slightly and downward:

- test bore (4 x 4 mm, 20 W, rise 15.7 K): -0.026 to -0.029 K per layer (-0.25 to -0.28 K on
  `e0c9745`);
- sample plate, 200 W (rise 40.7 K): -0.015 to -0.019 K per layer, 0.068 K from one to five layers
  (-0.42 to -0.49 K per layer, 1.82 K, on `e0c9745`);
- thick-port bores (inlet box 8 layers deeper, outlet box 8 layers deeper too): 306.905 to
  306.834 K, -0.071 K in all (-0.955 K on `e0c9745`).

Mechanism, checked against the numbers above: with the origin at the port edge, one more inlet layer
removes the last slice of the entrance profile at the outlet end and adds one slice at `h_{dev}`, so
the wall conductance changes by about `(h_{dev} - h(L))\,P\,\Delta x` per layer; on the test bore the
sum of face h follows that expression within 12 %, 2 % and 1 % and falls by 0.8 % per layer. The
total conductance therefore falls, as [F] amendment 2 expects, but the peak falls too, which a
falling total alone would not give: the whole profile moves one layer downstream, toward the hot
spot, and the h under the peak rises about 0.8 % per layer. The peak follows the local h, not the
total.

**Cost against the first 2D.8 commits.** On the sample plate at 200 W with a one-layer inlet box
the peak rises from 339.55 to 340.74 K and hMean falls from 2295.8 to 2001.2 W/m²K, because the
port-region walls no longer take the entrance value. The developed value is the lowest the model's
own correlation gives, so for those walls the model errs to the warm side. On the Waterblock golden
(two-layer box) the peak rises 1.65 K and Rjc 10 %.

**Not adopted.** Measuring the entrance profile from the start of the port region: on the test bore
the build agent measured the peak rising by 0.24 to 0.43 K per layer with it, a larger dependence on
the depth of the box than the one the rule removes ([F] amendment 2, decision (a)).

**Still wrong or doubtful.**

1. The residual above: a deeper inlet box still gives a slightly cooler peak, 0.015 to 0.029 K per
   layer on these cases (0.009 K per inlet layer on the thick-port bores), against 0.12 to 0.49 K
   before.
2. hMean now moves the other way with the box: on the sample plate it falls 3.5 % from one to five
   layers (2001.2 to 1931.1 W/m²K) while the peak hardly moves, because the mean counts the
   port-region walls at the developed value. hMean is a face mean, not a measure of the plate's
   performance; the note says which numbers include these faces.
3. The manifold now peaks 0.21 K above the four separate bores at 0.02 kg/s and 200 W (332.036
   against 331.825 K; 0.009 K below them on `e0c9745`) and 0.05 K above at 0.002 kg/s; its headers
   are inside the channel and their losses and flow are not modelled (`SP_PARALLEL_LEGS` says so).
4. A real inlet plenum, with impinging or separating flow, can have a higher h on its walls than
   the developed value; the rule is deliberately on the warm side there.
5. Test (e)'s `\alpha` and test (g)'s Adaptive manifold stand as the first entry and the [F] rulings
   recorded them (`\alpha` 0.837 accepted; Adaptive keeps `N = 1`).

**Gates, on the committed tree.**

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native` (on
  `49f4d8f`): `native build OK`, `100% tests passed, 0 tests failed out of 273`,
  `native ctest gate PASSED` (log `native-ctest-20261124-165412.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5` (on `49f4d8f`):
  `wincross compile check PASSED` (log `wincross-20261124-165515.log`).
- Web gate (on `49f4d8f`; a file under `validation/` changed): `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 web`:
  `Test Files  135 passed (135)`, `Tests  2070 passed (2070)`, `web gates PASSED` (log
  `gates-web-20261124-165536.log`).

Files the web tests read (E17 ruling 43): none changed. The one `validation/` file is the native
self-golden `validation/golden/expected/native-sp/plate-sp-waterblock.json`; no web expected file
and nothing under `src/` changed.

**Not verified.** The Windows build (the self-golden, the dump pins and the loop SHAs are Linux
aarch64 values, [F] ruling 8); the `_WIN32` paths compile under wincross only. Nothing was seen in
a window. Spec 2D test 11 (manual GUI) and the M5 walkthrough stay the owner's.

### 2E.8 — 2026-11-24

Branch `agent/e18/2e.8-fingerprint-run-inputs` from `agent/e17-e18-integration` at `1c6f11a`.
Code commit `4546a69`; this entry is the docs-only commit after it. Linux aarch64, GCC 13.3,
preset `dev-linux-gcc`. No [F]-owned header changed (`compile.hpp` is tier [O] by its banner).

**F1, the solve-for designation (blocking).** `submissionFingerprint` (field and request
overloads) adds `envelope["solveFor"] = {label, maxJunctionTemp}` when `input.solveFor` is set;
the loop overload adds `envelope["stationSolveFor"]`, one `{station, solveFor}` per station whose
input carries one, in branch then station order. Absent keys leave the sorted dump unchanged, so a
state without solve-for hashes to its pre-2E.8 bytes. Why the envelope and not
`canonicalPlateInputJson`: that dump has other readers whose output would change. `--check-input-vs-lower`
(`plate_e2e_cli.cpp`) compares the app input with the lowered design input, and a design file
never carries solve-for, so the dump would report a mismatch whenever solve-for is on;
`--dump-plate-json` writes the dump of the solved input (with solve-for under `--plate-coupled`);
the design-lower tests, `plate_cli_json_test`, `export_stamp_test`, `sweep_runner_test`,
`window_async_controller_test` and `e16_benchmark` compare or print it. The envelope changes the
hash only. The loop is included because the loop solve reads a station's solve-for too (it refuses
the station with `LOOP_STATION_UNSUPPORTED`); loop exports keep the revision rule, so this only
makes the loop's `input_hash` name the input. `docs/specs/drafts/docs/export-formats.md` lists
the two keys and says `inputs_current` covers the solve-for designation.

Tests (`cryostudio::run_fingerprint`, new blocks):
- `pinnedFingerprintsWithoutSolveFor`: E0 `fnv1a64:dd6c7aaf95a8d61b`, E1
  `fnv1a64:c5a347c6a8e349ab`, flooded `fnv1a64:cb88fc52347d5595`, demo1 cycle
  `fnv1a64:a612d24e0a612af5`, a one-station E0 loop `fnv1a64:5158a79f0bd0559c`, each read from
  the test built on the unchanged tree before the change. Linux-minted: listed for a confirming
  run on Windows.
- `solveForEntersThePlateHash` (E0 with a second labelled source): enabling solve-for, moving the
  source to the other die and changing the limit from 358.15 K to 368.15 K each change the hash
  and give three different values; the limit back gives the 85 C hash; enabled with no source
  hashes as forward (Run does a forward solve); off returns the first value, through the cache
  too. A forward run admitted and published through `WindowAsyncController`, recorded with
  `recordFromPlate`, reads `stale: inputs changed` while solve-for is on (with and without the
  cache) and `current` after it is turned off. A solve-for run is admitted with `solveFor` in its
  input and its ledger fingerprint equals the current hash. A station's solve-for and its limit
  change the loop hash.
- Run on the unchanged tree first, the new blocks failed exactly where F1 says: `run_fingerprint:
  128 checks, 7 failures` (pins of the cycle and loop still placeholders, and the five solve-for
  checks).

Test (`cryostudio::export_tables`, `fingerprintRuleChecks`): sample plate, two labelled dies,
solve-for on at 85 C, a solve-for `plate.result`: every plate item stamps `inputs_current` true;
after the limit goes to 95 C every plate item stamps false; after the source changes and after
solve-for is turned off, false; back at 85 C on the first die, true. With the envelope change
stashed the block gives 6 failures; with it, `export_tables_test: ok`.

Probe of the review, rebuilt against this branch's objects (scratch, not committed):
```
forward             : fnv1a64:60638bf0e4ce8d83 solveFor=0
solve-for Tj=85 C   : fnv1a64:7eb97db74af83bbf solveFor=1
solve-for Tj=95 C   : fnv1a64:0bf96f0e3884ac52
inputs_current(solve-for@85 result, state forward) = 0
inputs_current(solve-for@85 result, state Tj=95)   = 0
```
The forward hash is the reviewer's value from before the change.

**The walk, field by field.** Plate envelope: raw mesh bytes, then the sorted dump of `kind`,
`input` (`canonicalPlateInputJson(…, Omit)`), `coolantFluid`, `coupledCycleSpec`,
`commandedChargeKg`, `solveFor`. Cycle envelope: `kind`, `spec` (`to_json(SystemSpec)`).

| `PlateSimInput` field | Covered by |
|---|---|
| `mesh` (`TriangleMesh::positions`, its only field) | raw float32 bytes |
| `sourceBodyComponents` (positions only) | raw bytes of each non-null slot; the dump writes one `{positions: []}` or `null` per slot, so the null pattern is hashed |
| `voxelSize`, `hCoolant`, `Tcoolant`, `wettedMode` | `input` |
| `discretization` (`version`, `mode`, `adaptive` with its five limits) | `input`, `to_json(DiscretizationSpec)` |
| `material` (`name`, `k`, `density`, `cp`) | `input`, `to_json(PlateMaterial)` |
| `floodLevel`, `floodVaporH`, `hAmbient`, `Tambient`, `maxIterations`, `tolerance` | `input` (`null` when absent) |
| `flooded` (`refrigerant`, `pressure`, `chargeInverse` 3 fields, `jet`: `jets`, `nozzleDiameter`, `nozzleVelocity`, `volumetricFlow`, `fromCycle`, `circulationRatio`, `pitch`, `standoff`, `target` 4 fields, `chfMultiplier`) | `input`, hand-written block |
| `load.sources[]` (`x`, `y`, `w`, `d`, `power`, `label`, `contactResistance`, `tec` 7 fields, `tim1R`, `tim2R`, `face`) | `input`, `to_json(HeatSourceRect)`, `to_json(TecStageSpec)` |
| `channels` (`refrigerant`, `mdotTotal`, `inletPressure`, `inletEnthalpy`, `inletQuality`, `inlet`, `outlet` box or sphere, `correlation`, `maxOuterIterations`, `phase`, `inletTemperature`) | `input`, `to_json(ChannelFlowSpec)`, `to_json(PortRegion)` |
| `bath` (`family`, `fluid`, `loop`, `pressure`, `bathTemp`, `poured` 2 fields, `seal`) | `input`, hand-written block |
| `ihsBlock` (5 fields) | `input` |
| `sourceBodies[]` (`id`, `x`, `y`, `w`, `d`, `h`, `power`, `material`, `regions[]` 8 fields each, `component`) | `input` |
| `interfaces[]` (`a`, `b`, `resistance`, `timThicknessMm`, `timK`) | `input` |
| `maxTotalCells`, `maxSolidCells` | `input`, when set |
| `solveFor` (`label`, `maxJunctionTemp`) | envelope `solveFor`, when set (new in 2E.8; it was the gap) |
| `warmStart` | not an input: runtime only, never set by `plateInput()` |

| Other plate run inputs | Covered by |
|---|---|
| `coolantFluid` (`kind`, `name`, 11 optional numbers, `label`) | envelope, `coolantFluidSpecToOjson` writes every field |
| `coupledCycleSpec` | envelope, `to_json(SystemSpec)` (table below) |
| `commandedChargeKg` | envelope |
| presentation provenance (`loadSources`, `channelsCorrelation`, `channelCycleContext`, `bathFluid`, `poolFromCycle`, jet flags) | not an input: `beginRunPlate` keeps it for the result card; the solve does not read it |
| backend, threads, Adaptive execution | not inputs (runtime, CLAUDE.md) |

| `SystemSpec` field | Covered by `to_json` |
|---|---|
| `kind`, `loops`, `cascadeHX` (`UA`), `ambient` (`T`, `relHumidity`) | yes |
| `LoopSpec`: `id`, `refrigerant`, `compressor`, `condenser`, `evaporator`, `expansion`, `cascadeSubcooling`, `lines`, `volumes`, `refrigerantCharge`, `evapDP` | yes |
| `CompressorParams`: `displacement`, `speed`, `etaVolumetric`, `etaVolSlope`, `etaIsentropic`, `heatLossFraction` | yes |
| `CondenserParams`: `UA`, `mediumInletT`, `mediumFlowCapacity` (`"Infinity"` for an infinite capacity), `subcooling` | yes |
| `EvaporatorSpec`: thermal (`UA`, `mediumInletT`, `mediumFlowCapacity`) or imposed load (`Q`, `flooded`), with a `mode` tag | yes |
| `ExpansionSpec`: TXV (`superheat`) or cap tube (`diameter`, `length`, `lengthHX`), with a `kind` tag | yes |
| `LoopLines` (4 optional `LineSpec`: `length`, `innerDiameter`, `bendCount`, `totalBendAngle`, `heatGain`, `segments[]` of 5 fields), `ComponentVolumes` (2) | yes |

No further gap. Recorded, not examined: a non-finite double dumps as `null`, so two non-finite
values of one field would hash equal; the loop spec's own fields (`inlet`, `secondary`, `split`,
`e0Reference`) were outside this walk, as the loop keeps the revision rule.

**N1, `cancelPlateEdit`.** It now calls `markPlateInputChanged()` before it records the plate
revision in the history. Recorded: the review's premise was incomplete. `cancelPlateEdit`
already called `applyLoadSources`, which advances `plateInputRevision`, so the new test
`cancelPlateEditRefreshesTheCache` (begin, double `hCoolant`, mark, read the cache, cancel: the
revision moved and the cache returns the restored hash) passed before the change too. The
explicit call keeps the property when `applyLoadSources` changes.

**N2, one ambient attach.** `compileGraphForRun(nodes, edges, ambient)` in `cryo/app/compile.hpp`
is `compileGraph` plus the ambient attach. `AppState::cycleRunInputs` is that call over the
state; `transientCycleSpec`, `beginRunPlateLoop`'s fromCycle sink (which used the cached
`compiledGraphForLoop()` before; it now compiles once per Run) and `--plate-coupled` in
`plate_e2e_cli.cpp` take their spec from `cycleRunInputs`; `patchCycleSpec` calls
`compileGraphForRun` with the sweep base's ambient. What remains twice is the two-field copy of
`AppState::ambient` into `AmbientConditions`, in `cycleRunInputs` and `cycleSweepBase`; a new
attachment would change `compileGraphForRun`'s signature and so both callers. No result or
fingerprint moved: the demo1 cycle and E0 loop pins hold, the new `oneAmbientAttach` block checks
that the transient's cycle spec hashes as `cycleRunInputs`', and every existing test and golden
passes.

**N3, stays open for the owner.** After an undo back to a cycle result's exact inputs the
Results banner says stale while the export and the history row say current. The banner is not
changed here.

**Files.** `submission_fingerprint.{hpp,cpp}`, `sweep_runner.{hpp,cpp}`, `plate_e2e_cli.cpp`,
`tests/run_fingerprint_test.cpp`, `tests/export_tables_test.cpp`, `libs/app/src/app_state.cpp`,
`libs/app/include/cryo/app/compile.hpp`, `libs/app/src/compile.cpp`,
`docs/specs/drafts/docs/export-formats.md`. `app_state.cpp` is read by a web test, so the web gate
runs on the merged tree in the [F] session; it was not run here.

**Gates, on `4546a69`.**
```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native
native build OK
100% tests passed, 0 tests failed out of 273
native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-144532.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6
wincross compile check PASSED
```

Not verified: anything on Windows (the five pinned hashes are Linux-minted); the solve-for
controls and the history panel in a window; the web gate.

### 2A.7 — 2026-11-24

Branch `agent/e18/2a.7-generator-datum-corrections` from `agent/e18/2e.8-fingerprint-run-inputs`
at `b633dfa` (2E.8 built on this lane just before; its changes are kept). Code commit `d4beb5c`;
this entry is the docs-only commit after it. Linux aarch64, GCC 13.3, preset `dev-linux-gcc`. No
[F]-owned header changed: `app_state.hpp` and `plate_geometry.hpp` are untouched, so the E18-F1
table gains no row. Every new check below was run against the tree before the change (the five
changed sources stashed, the three test binaries rebuilt): each fails there, and the
`transientSubmitInput` and `channelPortLayers` checks do not compile there.

**F1-apply-carry-from-params.** `generatorCarryFootprint` in `app_state.cpp` is the one footprint
rule of `applyColdPlateGenerator` and `regenerateColdPlate`. When the plate in place is the one its
readable block builds (positions byte-equal to `generateColdPlate(block)`), it returns the block's
`lengthX`, `widthY` exactly, so an edit of a matching plate moves loads by exactly half the change
(the 1e-15 checks of acceptance test 4 still hold). Otherwise it reads both float meshes as
Regenerate did: `spec + (meshExtent - generatedExtent)`. New block `applyMeasuresFromTheMesh` in
`app::cold_plate_state`: the reviewer's S1 (embedded 80 x 60 mm plate, block lengthX 100 mm, die
10 mm left of centre) after `apply(channelCount 6)` keeps the -10 mm offset to 1e-15 m (before:
"-0.0099999991059303295" then -20 mm, the FAIL line read on the old tree), and apply and Regenerate
put the die in the same place; S1b (the sample a design names) keeps the die's offset from the
sample's centre (before: moved 10 mm).

**F1-apply-keeps-sentinel-name.** `generatedPlateName` is the one name rule: a name is kept only
when a generator block is set, the plate is not an import and the name is not `kSampleMeshName`;
otherwise "Cold plate". New block `applyNamesThePlate`: after an apply on a sample-named design
the name is "Cold plate" (old tree: "Sample cold plate (procedural)"); the saved file with
`plate.geometry` erased reopens on `generateColdPlate(spec)` positions in `loadDesign` and in
`lowerDesign` (old tree: the sample); a user name on a generated plate is kept; an import's file
name ("imported.stl") is not.

**F1-gui-transient-bypasses-void.** `transientSubmitInput(const AppState&)` in
`ui/transient/transient_view_model.{hpp,cpp}` returns either the refusal
(`coldPlateGeneratorStatus().voidRefusal`, the text `beginRunPlate`, the sweep and
`--run-transient` use) or `plateInput()`. `controller.submit` in `window_app.cpp` calls it first and
on a refusal sets `transientRun.error` (shown as "March refused: ...") and returns before the draft
is committed or anything is submitted; the previous march's display is left as it is. New block in
`cryostudio::transient_view_model`, the reviewer's rig (generated Parallel, InternalChannels,
channels disabled, Uniform 2.5 mm): `plateInput()` is set while `transientSubmitInput` refuses,
and the refusal equals the failed `plate.result->error` that `beginRunPlate` publishes, word for
word; at 0.5 mm the input is submitted; without a block the result is `plateInput()`. The window
path itself was not exercised: no window was opened.

**F1-gen-ports-stored.** `loadDesign` sets `derivedPorts` from the generated plate when a readable
block generates and the plate opened is the one it builds (regenerated because no geometry is
embedded, or embedded direct geometry byte-equal to it). After the channel adoption it compares
the stored inlet and outlet with the derived bands (`samePortRegion`); on any difference, a missing
port included, it keeps the derived bands and sets `generatorNotice` to "The inlet and outlet
stored in the design are not the ones its cold plate parameters derive. The derived ports are
used; a save writes them." `lowerDesign` applies the same rule (in its generator branch, and for
embedded direct geometry equal to the generated mesh) by replacing `ui.inlet` and `ui.outlet`
before the channel lowering, so the app and the CLI solve the same ports. An embedded plate that
differs from its block, and the sample a design names, keep their stored ports (Regenerate derives
them). New block `portsDerivedOnOpen`: the unedited save reopens with no notice and
`serializeDesign()` returns the same bytes; the reviewer's moved outlet (x 73-75.1 mm, y 6-12 mm),
embedded and with `geometry` erased, opens on the derived bands with the notice, the status still
matches its parameters, `plateInput()` and `lowerDesign` carry the derived outlet; a mismatched
embedded plate keeps the stored outlet in both. The 2A.6 pins hold:
`cryostudio::plate_e2e_generator` and `cryostudio::plate_e2e_generator_mesh` pass with
`native/tests/fixtures/plate-generated-serpentine.sha256` unchanged, and `app::geometry_document`
(the save round trip) passes.

**frame-and-ports F1-2B-01.** `carryPlateItemsWithDatum` in `loadmap.{hpp,cpp}` is the one carry
the store calls on a tag, a release (`storeSourceBodies`) and a hide (`AppState::setMeshImport`),
before the store changes; it returns at once under `plate.generator`. With `s` the change of the
plate bbox minimum (the assembly minimum while no plate geometry remains, as before), every
plate-local item moves by `-s`: both ports and the bath seal on all three axes; a top or bottom
load in x and y; a +/-x load along y and in z; a +/-y load along x and in z; the IHS block, each
analytic source body and the jet target in x and y. Component bodies follow their mesh. An axis
whose shift is zero is not touched, so its bits stay. An item that lies off the new plate keeps its
world position: it is not clamped, moved or deleted; the engine reports it as any load off the
plate (`LOAD_OUTSIDE_PLATE`, `SOURCE_BODY_OUTSIDE_PLATE`), and the reverse change carries it back.
The callers advance `plateInputRevision` once for the edit, as for the ports. `carryPortsWithDatum`
and `carrySideLoadsWithDatum` stay as public functions (tests call them) and the store no longer
calls them. The trigger table in `loadmap.hpp` gains three rows for the datum trigger. This changes
what D-E14-7 kept for x and y; [F] ruling 44 records the reason and puts it to the owner. New test
`datumCarriesEveryPlateItem` in `app::app_state`, the reviewer's case (40 x 20 x 10 mm plate, a
fitting at x -15..-1 mm) with one item of each kind: the hide moves the minimum +15 mm in x and
advances the revision once; every carried x keeps its world value to 1e-12 m; the die stays 15 mm
into the plate body and 13 mm from the inlet (old tree: "0.030000", the die moved); every y, z,
size and power keeps its bits; the load on the fitting is at plate-local x -13 mm, off the plate,
with its world position; showing the fitting returns every item to its first values exactly
(`==`) and the datum to the first one. Exactness: `fl(fl(x - s) + s) = x` holds whenever
`|x - s| <= |x|`, which covers every item the hide moves toward the plate origin; for an item
pushed further from the origin (the off-plate load here) the round trip can in general differ by
one unit in the last place. The test's off-plate value round-trips exactly; other values were not
searched.

**frame-and-ports F1-2B-02.** `portBoxFromFacePick` still probes from the bbox plane and still reads
only the in-plane coordinates of the pick, so its contract is unchanged. New: when the ray meets
air first (`c0 > 0`), `airWalledIn` casts four lateral rays from the middle of that air; it is an
open bore only if all four meet the mesh. Air that escapes sideways is outside the plate: the pick
is on a lower face, the probe starts at `c0` (the picked face), the void search begins at the next
non-solid interval, and the box spans that void from its roof to the usual depth. It does not span
the solid between the face and the void, because the outer cells of that solid border the
exterior air above a lower face and a port region there reads as `CHANNEL_PORT_LEAK` rule (b): a
first build that ran the box from the picked face (z 5-10 mm) fed the channel but reported the
leak on both ports. A box at the bbox plane is unchanged. Not covered, stated in the code: a bore
that opens in a face below the bbox plane (the probe takes its floor for the picked face); the port
check still flags such a box. New block in `app::plate_geometry` with the reviewer's stepped plate
and a variant with a second block at x 30-40 mm (a lid between ears): picks at x 18 and 28 mm give
boxes z 5-7 mm (old tree: z 11.5-13 mm), crossings 3, 6, 10, 13 mm with void 6-10 mm, and both
ports feed the channel with no critical warning at 0.5 mm; a pick over solid lid refuses "No
cavity". The existing open-bore case (a blind pocket) still anchors at the mouth. The comment block
in `plate_geometry.hpp` describing the probe does not mention the lower-face rule; it is an
[F]-owned header and was left for the [F] session.

**frame-and-ports F1-2B-03.** A plain extraction. `channelPortLayers(bodiesActive, addedLayers,
plateGridNz)` in `cryo/plate/simulate.hpp` returns `{0, absent}` without placed bodies and
`{addedLayers, addedLayers + plateGridNz}` with them; `simulatePlate` takes the two values from it
for the two-phase, single-phase and supercritical couples (inside the existing `bodiesActive`
guard that also feeds `cellK` and the interfaces), and `checkPorts` passes its result to
`resolveChannelPorts`. What stays in `port_placement_model.cpp` is the input to the rule, not a
rule: whether the preview placed a body (the preview's placements, as the prep's `anyPlaced`) and
the plate-only grid's nz, which the preview does not keep, from `voxelGridEstimate` (the function
`voxelize` itself derives nz with). To remove even those, the placement preview would have to
carry the prep's `bodiesActive` and plate-only nz, which means changing `placement_preview`. No
result moved: the whole battery, the plate goldens included, passes. New checks in
`cryostudio::port_placement_model`: the rule's two cases, and `checkPorts` equals
`resolveChannelPorts` with `channelPortLayers` for the body preview and the IHS preview.

**F1-serpentine-invariant-weak.** Recorded, not fixed, as ruling 44 says. Not attempted: no run was
made to show passes merged at a coarse cell.

**Files.** `libs/app/src/app_state.cpp`, `libs/app/src/loadmap.cpp`,
`libs/app/include/cryo/app/loadmap.hpp`, `libs/app/src/plate_geometry.cpp`,
`libs/plate/src/design_lower.cpp`, `libs/plate/src/simulate.cpp`,
`libs/plate/include/cryo/plate/simulate.hpp`, `apps/cryostudio/window_app.cpp`,
`apps/cryostudio/ui/transient/transient_view_model.{hpp,cpp}`,
`apps/cryostudio/ui/platelab/port_placement_model.cpp`, the tests `app_state_test.cpp`,
`cold_plate_state_test.cpp`, `plate_geometry_test.cpp`, `transient_view_model_test.cpp`,
`port_placement_model_test.cpp`, and `docs/RELEASE-NOTES.md` (the hide carry, the port notice and
the other user-visible changes). No engine version moved and no golden or pin changed; nothing
under `libs/plate/src/channels` was touched. Native files that web-side code or tests name:
`app_state.cpp` (and `app_state_test.cpp`, `design_lower.cpp`, `simulate.cpp`, named in comments
and in `scripts/export-web-core.mjs`); the web gate was not run here and is for the [F] session on
the merged tree.

For the [F] session: the `regenerateColdPlate` comment in `app_state.hpp` says its footprint is
measured from the replaced mesh "except" for apply; apply now uses the same rule, so that sentence
no longer marks a difference. It was left unchanged because the header is [F]-owned.

**Gates, on `d4beb5c`.**
```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native
native build OK
100% tests passed, 0 tests failed out of 273
native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-151327.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6
wincross compile check PASSED
```

Not verified: the window (the transient Run refusal, the Geometry card notice, a hide in the
viewport and a lower-face click were not seen on screen); anything on Windows; the web gate; the
reviewers' own probes (their binaries link the libraries as they were and were not rebuilt; the
new tests reproduce each probe's case).

### 2A.7 review fixes — 2026-11-24

The first review of `6c0d11e` asked for changes; the [F] amendment at the end of the task file
ruled on every finding (A to C) and is what was built. Items 1, 2, 3, 4 and 7 were reviewed as
correct and are unchanged. Commits on top of `6c0d11e`: `e96d6c2` (C1), `1c01bae` (A and C2),
`2ef6ea5` (B), `8ed4c82` (the E18-F1 rows and the release note, docs only), and this entry (docs
only). Linux aarch64, GCC 13.3, preset `dev-linux-gcc`.

**Correction to the first entry.** It said that showing the fitting returns every item to its first
values exactly. That was true of the one test's values and false in general: a carry wrote
`fl(x - s)` and its reverse `fl(x' + s)`, which on the reviewer's rig returns 0.007 as
0.0069999999999999993 and 0.0015 as 0.0014999999999999996. On a design authored with a component
hidden, a show followed by a hide moves items away from the origin first, so on-plate values come
back changed too (0.005, 0.009 and 0.013 here). One changed last digit changes the run fingerprint
and the saved bytes.

**A, the anchored base.** `carryPlateItemsWithDatum` (loadmap.cpp) lists every carried coordinate
in one fixed order with its world axis, and computes each from an anchored base held in
`AppState::plateDatumCarry` (`PlateDatumCarryMemo`: per coordinate `axis`, `base`, `anchor`,
`last`, and the memo's `endDatum`). An entry is valid when the memo has one entry per coordinate
carried now, its end datum equals `before` bit for bit on all three axes, and the coordinate holds
`last` bit for bit on the same axis; otherwise it is anchored again (`base` = the current value,
`anchor` = `before` on its axis). The new value is exactly `base` when `after` equals `anchor` on
that axis, else `base - (after - anchor)`; `last` takes it and the end datum becomes `after`. So:
the first carry of a coordinate gives the plain `x - (after - before)`, and every existing carry
test keeps its numbers; a datum that returns to an earlier value returns every coordinate not
edited in between to its earlier bits, in either order and through any number of other hides and
shows; an edited coordinate is anchored again at its edited value and keeps its world position from
there; the value depends on the current datum only. The memo is session state: it is not in the
design file, any export, the undo history or any fingerprint. It is cleared by `setPlateMesh` (the
generator taking over, Regenerate, the sample and preset staging), `importPlateMesh` and
`resetForDocumentReplace` (a design opened, a new design). Undo: the hide is one undo step
(`beginPlateEdit`, `setMeshImport`, `commitPlateEdit`); undo restores the plate slice and leaves
the memo, whose end datum then differs from the restored datum, so the next carry anchors again;
redo restores the values the memo wrote, so a show after it is exact. A design saved while a
component is hidden and opened again has no memo, and a show anchors at the opened values: by
design, those are the authored ones. The memo is an `AppState` member (A5): it belongs to one state
and follows it through copies, which a table outside AppState keyed by its address would not.
`app_state.hpp` changed, so E18-F1 has a 2A.7 row for it, Reviewed cell empty.

Tests (A6), each comparing bits (`std::bit_cast<std::uint64_t>`), new block `datumCarryIsExact` in
`app::app_state`, with every carried item kind (both ports, a box and a sphere, the bath seal, a
top, a bottom and two side loads, the IHS block, an analytic body, the jet target), and each run on
the tree with the memo disabled (plain arithmetic), where it fails: (1) hide then show on the
reviewer's rig at x = 0.007 and 0.0015, with a precondition that plain arithmetic does not return
them; (2) show then hide on a design authored with the fitting hidden, x = 0.005, 0.009 and 0.013
(plain arithmetic gives 0.005000000000000001, 0.009000000000000001 and 0.012999999999999998), and
the same design saved and reopened while hidden: no memo, the authored values, and a show and a
hide exact; (3) a third component beside the -y side: hide A, hide B, show A, show B returns the
first bits; (4) hide, edit the top load's x, show: that x equals `edited - (shown - hidden)` and
keeps its world position, every other coordinate its first bits; (5) undo returns the state before
the hide, a following hide and show is exact, and a show after undo and redo is exact; the memo is
cleared by an import, a new design and New cold plate. (6) is in `cryostudio::run_fingerprint`
(`hideShowKeepsThePlateFingerprint`, the only test binary that links `currentPlateFingerprint`):
on the same rig at x = 0.007 and 0.0015 the fingerprint after the show equals the one before the
hide (fails with plain arithmetic).

**B, the walled recess.** In `portBoxFromFacePick`, when the air above the first crossing is walled
in (the bore reading) and an interior non-solid interval of at least `kPortProbeMergeM` lies under
it (not the last interval, which is open to the opposite face), the pick is refused with the new
`PortPickRefusal::RecessOverCavity`: "The clicked face lies in a recess with a cavity under it, so
a click cannot tell an open bore from a recessed lid. Type the port box in the min x y z and max x
y z fields." (the panel's rows are labelled "min x y z mm" and "max x y z mm"). With no void under
the face the bore reading stays; air that is not walled in keeps the lower-face rule of the first
build. `plate_geometry.hpp` gains the value and, in its probe comment, the lower-face rule and this
refusal (the comment-only edit the first entry left for the [F] session): one E18-F1 row, Reviewed
cell empty. Every existing plate_geometry and port placement test passes unchanged; none has walled
air over a face with a cavity under it. The "Not covered" sentence in `plate_geometry.cpp` now says
what is true: a blind recess is read as a bore, its box sits in the recess air, and the port check
flags it. Tests in `app::plate_geometry` (meshes built face by face, closed): the reviewer's rig
(base 40 x 20 x 10 mm, rim 2 mm wide at z 10-13 mm, closed channel 15-35 x 5-15 x 3-7 mm, +z pick
at (18, 10) mm, 5 x 5 mm) refuses with the new value and text (with the rule disabled it gives box
z 11.5-13 mm, the reviewer's probe); the same rig without the channel keeps the bore reading, box
z 11.5-13 mm, and `resolveChannelPorts` on the 0.5 mm grid says fed = 0 with `CHANNEL_PORT_LEAK`
(critical) on both ports and `CHANNEL_UNFED` twice, so the port check does flag it; a flat plate
with an open bore x 16-21, y 7.5-12.5 mm down to the channel keeps its box at the bbox plane, z
7.5-10 mm; a -z pick on the bottom face between two rails (base z 2-12 mm, rails z 0-2 mm) gives
boxes z 5-7 mm in the channel (5-9 mm); picks on the -x and +x end faces between mounting ears
(ears 4 mm long at both ends) give boxes x 9-10.5 and 37.5-39 mm in the channel (9-39 mm); both
pairs feed the one channel with no critical warning.

**C1, the port notice.** `loadDesign` keeps the ports the file itself states (`fileInlet`,
`fileOutlet`, set only when the plate section has a channels key) and raises the notice only when
one of them is present and differs from the derived band; the ports are the derived bands either
way. A file with no port keys, or no channels key, is derived silently (the session's own channels,
which the adoption keeps without a channels key, are not the file's and raise nothing). New checks
in `portsDerivedOnOpen` (`app::cold_plate_state`): both forms open on the derived bands with no
notice, and lowering the first derives the same ports (a file with no channels key lowers no
channels at all, so it is not compared there); the moved-outlet notice checks still pass. The "no
inlet or outlet key" form fails on `6c0d11e` (it raised the notice).

**C2, one definition.** `carryPortsWithDatum` and `carrySideLoadsWithDatum` are removed, with
`shiftPort`, `shiftFootprint`, `datumShift` and the unused `assemblyFloorZ`; `datumChange` is the one
place the before and after datum is computed. Their tests now call `carryPlateItemsWithDatum`
with every assertion's numbers kept: the generator guard in `app::cold_plate_state` and the
"a carried port alone makes the document dirty" block of `portsFollowTheDatum` in `app::app_state`
(the one carry also moves the loads, so that block puts every plate field but the channels back
right after the carry, and restores the memo, to keep the port isolated). The trigger table in
`loadmap.hpp` names `carryPlateItemsWithDatum` as the one definition and gains the anchored-base
row; `applySourceBodies` and `carryFootprintByCentre` comments no longer name the removed
functions. In `app_state.hpp` the `setMeshImport` comment and the `regenerateColdPlate` "except"
sentence are corrected, in the same E18-F1 row as A5. The comment in
`ui/platelab/port_placement_model.hpp` that named `carryPortsWithDatum` now names the new function
(comment only).

**Files changed by the review fixes.** `libs/app/include/cryo/app/app_state.hpp`,
`libs/app/include/cryo/app/loadmap.hpp`, `libs/app/include/cryo/app/plate_geometry.hpp`,
`libs/app/src/app_state.cpp`, `libs/app/src/loadmap.cpp`, `libs/app/src/plate_geometry.cpp`,
`apps/cryostudio/ui/platelab/port_placement_model.hpp` (comment), the tests `app_state_test.cpp`,
`cold_plate_state_test.cpp`, `plate_geometry_test.cpp` and
`apps/cryostudio/tests/run_fingerprint_test.cpp`, and `docs/PLAN-E18-kickoff.md` (two E18-F1 rows),
`docs/RELEASE-NOTES.md`. No engine version moved, no golden or pin changed, nothing under
`libs/plate/src/channels` was touched. Files web-side code names: `app_state.cpp`, `app_state.hpp`
and `app_state_test.cpp` appear in comments in `src/store/` and in strings of
`scripts/export-web-core.mjs`; no web test reads their contents. The web gate was not run here.

**Gates, on `8ed4c82`.**
```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native
native build OK
100% tests passed, 0 tests failed out of 273
native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-162842.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6
wincross compile check PASSED
```

Not verified: the window (a hide and show in the Geometry card, an undo of it from the menu, the
recess refusal on a click, the Cold plate card notice); anything on Windows; the web gate; the
reviewers' own probe binaries (not rebuilt; the new tests reproduce their cases).

### 2A.7 second review fixes — 2026-11-24

The second review, of `d8d81c7`, found rule A2 not exact after an undo of a show; the [F]
amendment 2 at the end of the task file replaced A2 with A2' and is what was built. B, C1 and C2
are unchanged. Commit `73e5f06` (code and tests), then this entry and the records (docs only).
Linux aarch64, GCC 13.3, preset `dev-linux-gcc`.

**Correction to the entry above.** It said that an undo leaves the memo so that the next carry
anchors again and that "the value depends on the current datum only". Both were false after an
undo of a show: the restored hidden values were anchored again at the shown datum's end and came
back by plain arithmetic.

**A2', a list of anchors.** `PlateDatumCarryMemo` now holds, per carried coordinate (matched by
position), a list of anchors `{axis, base, anchor}`; there is no end datum and no `last`. An anchor
gives, at a datum `d`, `base` when `d` equals `anchor` bit for bit, else `base - (d - anchor)`. A
carry from `before` to `after` empties the memo when the number of carried coordinates changed,
then for each coordinate uses the newest anchor on its axis that gives its current value at
`before` bit for bit, or appends `{axis, current value, before on that axis}`; the new value is
what that anchor gives at `after`. A coordinate thus returns to its earlier bits whenever it holds,
at the current datum, a value the memo has seen there: a datum that returns, an undo, a redo, a
cancelled edit, the same number typed again. The lists are not capped: an anchor is added only by
a carry that finds no match (a coordinate that took, between two carries, a value no anchor
gives), so a list grows by at most one per such edit, 24 bytes each, and every clearing site
empties it. Still not covered, as the comment in `loadmap.cpp` says: a design saved while hidden
and opened again (by design, A4), and an item removed and another added between two carries with
the count unchanged (matched by position; the world position is kept either way). The comments in
`loadmap.cpp` and `loadmap.hpp` (the carry and its trigger-table row), `app_state.hpp` and the
release note now say this; the E18-F1 row for `app_state.hpp` carries the final declarations,
Reviewed cell empty.

**The reviewer's probe, before and after.** Hide the fitting, show it, undo the show, show it
again, on the reviewer's rig (40 x 20 x 10 mm plate, fitting at x -15 to -1 mm): at `d8d81c7` the
top load's x came back as 0.0069999999999999993 for 0.007 and 0.0014999999999999996 for 0.0015,
and the plate fingerprint differed from the one before the hide; at `73e5f06` it comes back as
0.007 and 0.0015 bit for bit and the fingerprint equals the one before the hide.

Tests, bit comparisons, in `datumCarryIsExact` (`app::app_state`) through the real undo path
(`beginPlateEdit`, the change, `commitPlateEdit`, `undoPlateEdit`, `redoPlateEdit`), with every
carried item kind: (5b) hide, show, undo the show, show, at x = 0.007 and 0.0015, and its
fingerprint half in `cryostudio::run_fingerprint` (the fingerprint after the second show equals
the one before the hide); (5c) hide, edit the top load's x, show, undo, undo, show; (5d) hide,
show, undo, redo, then a further hide and show; and a check that hides and shows of values already
seen add no anchor while an edit followed by a carry adds exactly one. Run on the `d8d81c7` carry
with the new tests: (5b) and (5c) fail (five checks in `app::app_state`, two in
`cryostudio::run_fingerprint`); (5d) passes there, since a redo restores values the memo wrote, and
fails only on the plain carry of `6c0d11e` (reasoned, not run: its show does not reverse its
hide). A6 (6) in `run_fingerprint_test.cpp` now carries the same items as case (1): the bottom
load, the +x side load and the jet target are added. The blind-recess test in
`plate_geometry_test.cpp` no longer prints (its `<cstdio>` include, added for that line, is gone);
the failure message still carries the warning codes.

**Files changed in this round.** `libs/app/include/cryo/app/app_state.hpp`,
`libs/app/include/cryo/app/loadmap.hpp`, `libs/app/src/loadmap.cpp`, the tests
`app_state_test.cpp`, `plate_geometry_test.cpp` and `apps/cryostudio/tests/run_fingerprint_test.cpp`,
`docs/PLAN-E18-kickoff.md` (the 2A.7 `app_state.hpp` row of E18-F1) and `docs/RELEASE-NOTES.md`. No
engine version, golden or pin moved. Files web-side code names: `app_state.hpp` and
`app_state_test.cpp` appear in comments in `src/store/` and in strings of
`scripts/export-web-core.mjs`; no web test reads their contents. The web gate was not run here.

**Gates, on `73e5f06`.**
```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native
native build OK
100% tests passed, 0 tests failed out of 273
native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-164444.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6
wincross compile check PASSED
```

Not verified: the window (a hide, a show and their undo from the Geometry card and the menu);
anything on Windows; the web gate; the reviewer's own probe binary (not rebuilt; the new tests
reproduce its sequence).

### 2A.7 third review records — 2026-11-24

The third review, of `1c8c19d`, approved the step with one should-fix: the release note and the
status row overclaimed. `carryPlateItemsWithDatum` empties the memo whenever the number of carried
coordinates changes (A2'), so adding or removing a placed item (a load, the IHS block, a body, the
jet) between two carries anchors every coordinate again at its current value, and those values
come back by plain arithmetic (0.007 can come back as 0.0069999999999999993 and the plate
fingerprint changes). The same holds after hide, delete a load, show, undo, undo, show, because the
carry that ran with the changed count already emptied the memo. The code comment in `loadmap.cpp`
already stated this ("Adding or removing an item changes the number of coordinates and empties the
memo"); the release note and the status row did not.

Fixed, docs only: the release note's hide paragraph now says that adding or removing a placed item
between two hides or shows starts the exactness over, that the values then present come back by
the plain move, and that an undo of the add or remove does not bring the earlier digits back; the
2A.7 status row says the same after its saved-while-hidden clause. No code, test or contract header
changed in this round, so the gates of the previous entry (native 273/273 and wincross on
`73e5f06`) still prove the code; they were run again on this commit's tree, below.

**Gates, on `709d8c1`.**
```
/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native
native build OK
100% tests passed, 0 tests failed out of 273
native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-165011.log)
/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6
wincross compile check PASSED
```

### Wave 18 merge on Linux aarch64 (2026-11-24)

2D.8 (PR #148), 2E.8 (PR #149) and 2A.7 (PR #150) merged into
`agent/e17-e18-integration` ([F] ruling 45). On the combined tree (`d6aab41`):

- `gates.sh native`: `100% tests passed, 0 tests failed out of 273` (log `native-ctest-20261124-171956.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- `gates.sh web`: `Test Files 135 passed (135); Tests 2070 passed (2070); All 48 goldens match` (log `gates-web-20261124-172431.log`). Run because 2D.8 changed a file under `validation/`
  (the native self-golden).

The status table and the kickoff conflicted in their rows, as every wave's do, and the union helper
resolved them. It dropped one row: the E18-F1 row of 2A.7 for `plate_geometry.hpp`. The records
commit restores it from the step branch (ruling 45).

**The reviewers' probes, run again on the merged build** (the condition ruling 44 set for closing
E18-F1). The probe sources and designs are the reviewers' scratch files and are not in the repo;
the compiled ones were rebuilt against the merged libraries.

- Heat transfer and pressure drop: thirteen runs of
  `cryostudio --open <case>.design.json [--import-stl <stl> | --plate-use-sample] --run-plate --cpu-threads 8 --dump-plate-json <out>`.
  Every dump is `cmp`-identical to the dump of the same case on the 2D.8 branch, so the tables of
  the "2D.8 amendment" entry hold for the merged tree.

  | Case | Tmax, K | hMean, W/m²K |
  | --- | --- | --- |
  | manifold, 0.002 kg/s, 20 W | 306.953 | 1051.5 |
  | separate, 0.002 kg/s, 20 W | 306.905 | 1131.4 |
  | separate, thick ports, 0.002 kg/s, 20 W | 306.834 | 1091.7 |
  | manifold, 0.02 kg/s, 200 W | 332.036 | 2200.7 |
  | separate, 0.02 kg/s, 200 W | 331.825 | 2372.2 |
  | sample plate, 200 W, inlet box 1 layer | 340.737 | 2001.2 |
  | sample plate, 200 W, inlet box 2 layers | 340.721 | 1982.0 |
  | sample plate, 200 W, inlet box 3 layers | 340.702 | 1964.4 |
  | sample plate, 200 W, inlet box 5 layers | 340.669 | 1931.1 |

- Hide (frame and ports, F1-2B-01): a component beside the plate is hidden and the plate's minimum
  x moves from -15 to 0 mm. The inlet stays at world x 2 to 5 mm and the die at world x 15 to 25 mm.
  Before 2A.7 the inlet followed the plate and the die did not.
- Face pick on a stepped plate (F1-2B-02): a pick on the lid at z = 10 mm, under a bounding box
  that reaches 13 mm, gives a box at z 5 to 7 mm, up to the cavity's roof, and one channel is fed.
  The reviewers' binary of the tree before 2A.7 gives z 11.5 to 13 mm, in the air above the lid,
  with no channel fed and two `CHANNEL_PORT_LEAK` warnings. On the flat plate the pick gives z 5 to
  10 mm as before.
- Solve-for (run inputs, the blocking finding): the forward state, solve-for at 85 °C and solve-for
  at 95 °C give three different fingerprints (the forward one is still
  `fnv1a64:60638bf0e4ce8d83`), and a solve-for result reads `inputs_current` 0 against the forward
  state and against the 95 °C state.
- Generator: a design whose stored outlet differs from the derived one opens with the derived
  outlet and the notice; apply and Regenerate give the same plate and the same die offset from a
  mismatched block and from the sample; the plate is named "Cold plate" after an apply and a save
  without embedded geometry reopens as the generated plate; 29 designs of `validation/` and
  `native/tests/fixtures/` without a generator block open and serialize with no block, no notice
  and no change mark.

Not run again: nothing in a window, and nothing on Windows.

### 2B.6 — 2026-11-24

Branch `agent/e18/2b.6-docs-manual-pass` on this Linux aarch64 machine, from
`agent/e17/1b.6-docs-undo` (1A.6a and 1B.6 in, so the "Document state" block exists). Commits:
`433a9ae` (the two rules in `CLAUDE.md` and `AGENTS.md`), `8c9a8b8` (release note and PLAN-v2
amendment); this entry and the status row are the docs-only evidence commit after them and the
last commit on the branch. Documentation only: no file under `native/`, `src/`, `validation/` or
`scripts/` changed, so the three gates are "not run: docs only". No pull request. The web half of
the step (frame-warning flag, card text, test 11) is struck ([F] ruling 46) and not built.

**Files.** `docs/RELEASE-NOTES.md` (one new entry at the top of "Unreleased"; the 2B.1 frame-fix
entry already there is referred to, not repeated), `docs/PLAN-v2.md` (the amendment "2026-11-24 —
E18 2B: click-to-place ports", appended; the 2026-11-17 2B.1 amendment is cited, not restated),
`CLAUDE.md` and `AGENTS.md` (two items inside the "Document state" block, after the run-history
item), this file. `docs/user/` is 1D.3's and was not touched. No decision number was invented; the
amendment cites D-E18-2, D-E18-3, D-E18-10 and rulings 13, 19, 20, 24, 27, 45 and 46 as numbered.
Ruling 25 (2C.4's fixture notice) does not touch 2B and is not cited.

**The two rules, verified in the code first.**

- `grep -n "resolveChannelPorts" native/libs/plate`: declared and defined at
  `src/channels/label.cpp:497` and called in the three couple orchestrators:
  `src/channels/couple.cpp:133`, `src/channels/singlePhase/couple.cpp:132` and
  `src/channels/supercritical/couple.cpp:133`, each with `meshBounds(input.mesh).min`.
- `grep -rn "E7_SP_ENGINE_VERSION" native/libs`: `types.hpp:69` holds the one literal,
  `"e7-sp-native-1.1.0"` (2D.8 moved it from `e7-sp-0.3.0` through `e7-sp-native-1.0.0`);
  `singlePhase/couple.hpp:35` reads `E7_SP_ENGINE_VERSION_NATIVE = cryo::E7_SP_ENGINE_VERSION;`;
  `singlePhase/couple.cpp:658` stamps the alias. The rule says "today `e7-sp-native-1.1.0`" and
  names no value that a later bump would falsify beyond that parenthesis.
- `diff <(tail -n +2 CLAUDE.md) <(tail -n +2 AGENTS.md)` prints nothing (run after the edit,
  before the commit). `git diff --stat` for that commit: `AGENTS.md | 10 +`, `CLAUDE.md | 10 +`;
  nothing outside the block.

**E18-F1 row for `types.hpp`, checked line by line** (the table is not edited: E18-F1 is closed and
its Reviewed cells are the orchestrator's).

- Row 2B.1 lists three value changes and no new declaration: `TS_E1_ENGINE_VERSION` `e1-0.2.0` to
  `e1-0.3.0`, `E7_SP_ENGINE_VERSION` `e7-sp-0.2.0` to `e7-sp-0.3.0`, `E7_SC_ENGINE_VERSION`
  `e7-sc-0.1.0` to `e7-sc-0.2.0`. `git show 588dd47 -- native/libs/core/include/cryo/types.hpp`
  (the 2B.1 commit) is exactly those three `-`/`+` line pairs and nothing else: 3 insertions, 3
  deletions.
- At HEAD: `TS_E1_ENGINE_VERSION` is `"e1-0.3.0"` (`types.hpp:53`) and `E7_SC_ENGINE_VERSION` is
  `"e7-sc-0.2.0"` (`:80`), as the row says. `E7_SP_ENGINE_VERSION` is `"e7-sp-native-1.1.0"`
  (`:69`), not the row's `e7-sp-0.3.0`: that is the value the later rows 2D.4 and 2D.8 record
  (`e7-sp-0.3.0` to `e7-sp-native-1.0.0` to `e7-sp-native-1.1.0`), so the 2B.1 row was true when
  written and the table carries the chain.
- The row's other claim, that `E7_SP_ENGINE_VERSION` is the single definition behind
  `cryo::plate::E7_SP_ENGINE_VERSION_NATIVE`, an alias in `singlePhase/couple.hpp` and not an
  [F] header, holds (`couple.hpp:35`, above).
- 2B added nothing else to the header: `git log --oneline -- native/libs/core/include/cryo/types.hpp`
  shows 2B.1's `588dd47` as the only commit of the 2B steps in it (the later commits there are
  2D.4 `256897b` and 2D.8 `a0e1448`, which have their rows). Of the commits whose subject names E18 2B
  (`588dd47`, `91991d7`, `be39c2e`, `106dfc4`, `cd8aa18`, `b9499e5`, `56bf0a4`, `1ee0a66`,
  `c7d9e77`, `782298e`, `09f30a6` and the record commits), only `588dd47` touches `types.hpp`,
  `app_state.hpp` or `graph_types.hpp` (a per-commit `--name-only` count: 1 for `588dd47`, 0 for
  every other). 2B.5's ruling 31 says the same, "No [F]-owned header changed".
- Result: the row is confirmed. One note for the orchestrator, no edit made: the row's
  `E7_SP_ENGINE_VERSION` value is the value of 2B.1, not of HEAD.

**Manual GUI script (spec 2B test 12). NOT RUN: nobody has seen the window on this machine, and
no step below is recorded as passed.** Under 10 minutes on `cryostudio` (the Windows build, or
this one with a display), Plate Lab. Labels were checked against the sources under
`native/apps/cryostudio` and `native/libs/app` (see the table below the script); where the spec's
wording differed, the script uses the code's. Plate-local millimetres are measured from the
plate's minimum corner; the Waterblock mesh starts at the origin, so they equal the mesh
coordinates.

1. Open Plate Lab. In the Geometry card, "Load design preset", open the combo "Choose a design…"
   and pick "Waterblock" (a 60 x 20 x 8 mm copper block, one straight channel, 5 mm wide, x 2 to
   58 mm, centred in y). Expect: the plate appears with the inlet (blue) and outlet (orange)
   wireframes at its two ends. Under "Discretization" the combo reads "Adaptive" (the preset is
   created Adaptive at 0.5 mm; if it reads "Uniform/manual", pick "Adaptive"). The Refrigerant
   channels card has "enable" checked and shows "Port regions".
2. In the Refrigerant channels card, under "Port regions", press "Clear" (beside "Auto-propose
   ports"). Expect: both wireframes vanish and the port fields no longer show a box. (No Edit label is
   asserted for this step; note what the Edit menu shows.)
3. In the viewport toolbar choose the radio "Place inlet". Expect: the hint reads "Click a plate
   face over a channel to place the inlet; drag to size its footprint. The box reaches into the
   cavity below. Right-drag rotates. Escape cancels." Click the top face near x 5 mm, y 10 mm.
   Expect: a blue box wireframe is drawn at the inlet end and reaches down into the channel; the
   line under the tool buttons reads "Inlet placed. Prepare or run to check that it feeds a
   channel."; Edit shows "Undo Place inlet".
4. Choose "Place outlet". Click the top face near y 1 mm (any x, over the wall beside the
   channel). Expect: the line under the tool buttons reads "No cavity under this point. Pick a face
   over a channel."; no orange box is drawn; Edit still reads "Undo Place inlet" (a refused pick
   is not an undo step).
5. With "Place outlet" still chosen, click the top face near x 55 mm, y 10 mm. Expect: an orange
   box is drawn at the far end of the channel; the line reads "Outlet placed. Prepare or run to
   check that it feeds a channel."; Edit shows "Undo Place outlet". Look at the outlet's
   orange against the load outline on the die: [F] ruling 24 carried to this pass that the two
   colours are close. Record whether you can tell them apart; that is a finding, not a failure of
   the script.
6. Press Ctrl+Z (or Edit > "Undo Place outlet"), then Ctrl+Y (or Edit > "Redo Place outlet").
   Expect: the outlet box disappears (the inlet stays), then returns in the same place.
7. In the left column press "Prepare / check Adaptive", wait, then press "Run plate sim".
   Expect after Prepare: "Preparation report (current inputs)", the line "Geometry prepared.
   Thermal resolution and physical applicability have not been assessed.", no diagnostic that
   names a channel or a port, and under "Port regions" the line "Prepare / check Adaptive: both
   ports feed the channels." Expect from the run: it completes and shows a temperature field, with
   no E16 refusal.
8. Under "Discretization" pick "Uniform/manual" and press "Run plate sim". Expect: under "Port
   regions" the status reads "1 channel fed"; the run completes with no `CHANNEL_PORT_UNMATCHED`
   or `CHANNEL_PORT_LEAK` warning among its warnings, and the results show the row "Total ΔP".
9. File > "Save" (Ctrl+S; the top bar's "Save" button does the same), choose a file name if asked.
   Then File > "Open..." (or "Open Recent") and open the same file. Expect: both boxes reappear
   where they were (blue at x about 5 mm, orange at x about 55 mm), the min and max fields under
   "Port regions" show the same numbers as before the save, and the status again reads "1 channel
   fed" in Uniform/manual.
10. (Added by 2B.6, from [F] rulings 24 and 31 and spec 2B's edge cases; not in the spec's test
    12.) Under "Port regions" type a new value into "Outlet max x" and press Enter. Expect: the
    orange box changes to match and Edit shows "Undo Edit outlet port". Type a value into "Outlet max
    x" that is not above "Outlet min x". Expect: a warning line says the value is refused and the
    box does not move. Ctrl+Z once. Expect: the outlet is back to its earlier size.
11. (Added by 2B.6.) Choose "Place inlet" and click the top face over the inlet box's own position
    again. Expect: nothing changes, and the Edit menu's Undo label does not change (ruling 24).
    Choose "Select / orbit" and press Escape; the tool radio stays on "Select / orbit".

Where the code's labels corrected the spec's script: the spec's "Clear" is the "Clear" button in the
Port regions block, not a viewport control; the spec's "Select Uniform/manual" is the
"Discretization" combo entry "Uniform/manual"; the spec's "report Completed" has no such text in
the window, the report reads "Geometry prepared. ..." (`window_app.cpp:2179`, `Completed` is the
enum behind it); the spec's "refusal shown" is the line under the tool buttons
(`plate_viewport.cpp:950`); "1 channel fed" is drawn under the port fields, not elsewhere.

| Label the script quotes | Where it is in the code |
| --- | --- |
| "Load design preset", "Choose a design…", "Waterblock" | `ui/platelab/geometry_panel.cpp:307-310`; preset name `libs/app/src/app_state.cpp:1552` |
| "Discretization", "Uniform/manual", "Adaptive" | `ui/platelab/controls_panel.cpp:1028`, `:1035-1037` |
| "Refrigerant channels", "enable", "Port regions", "Auto-propose ports", "Clear" | `ui/platelab/controls_panel.cpp:194`, `:198`, `:418`, `:427`, `:447` |
| "min x y z mm", "max x y z mm", "Outlet max x", "Outlet min x" | `ui/platelab/controls_panel.cpp:119-123` (the field ids `Inlet`/`Outlet` plus `min x`..`max z` at `:119-126`) |
| "Select / orbit", "Place region", "Place load", "Place inlet", "Place outlet" | `ui/platelab/plate_viewport.cpp:917-920` |
| The Place inlet / Place outlet hints | `ui/platelab/region_editor_model.cpp:497-501` |
| "Inlet placed. Prepare or run to check that it feeds a channel." and the Outlet twin | `ui/platelab/port_placement_model.cpp:124-126` |
| "No cavity under this point. Pick a face over a channel." | `libs/app/src/plate_geometry.cpp:134` |
| "Undo Place inlet" / "Undo Place outlet", "Undo Edit outlet port" | `port_placement_model.cpp:41` (`portEditLabel`), `plate_panel_model.cpp:621`; "Undo " + label at `window_app.cpp:2595` |
| Edit, "Redo", Ctrl+Z, Ctrl+Y, File, "Save", "Open...", "Open Recent" | `window_app.cpp:2516-2524`, `:2547`, `:2582-2598`; top bar `ui/top_bar.cpp:131` |
| "Prepare / check Adaptive", "Preparation report (current inputs)", "Geometry prepared. ..." | `window_app.cpp:2166`, `:2173`, `:2179-2180` |
| "Prepare / check Adaptive: both ports feed the channels." | `port_placement_model.cpp:303` |
| "1 channel fed" | `port_placement_model.cpp:215` |
| "Run plate sim" | `ui/platelab/controls_panel.cpp:1284` |
| "Total ΔP" | `ui/platelab/results_panel_model.cpp:131` |

Not verified here: every step of the script (no window was opened); that the Waterblock preset,
after Clear and two picks, reads "1 channel fed" and runs without a port warning (the spec's
expected result; `cryostudio::port_placement_model` and `app::plate_geometry` cover the logic
headlessly, which this step did not re-run); the line numbers in the table (they were read at
the commit before the evidence commit). Step 2's Edit label and step 10's refusal wording were
not read from source: step 2 asserts none, and step 10 says "a warning line says the value is
refused" for the text in `plate_panel_model.cpp` (`withPortField`'s `reject`).

### Wave 22 merge on Linux aarch64 (2026-11-24)

2B.6 merged with five E17 steps. The gates on the merged tree are recorded in the E17 status table under the same heading: native 273 of 273 (one timing-dependent case of `cryostudio::coolant_preview` passed on the serial re-run, E17 [F] ruling 46), the Windows cross-compile, and the web gate. [F] ruling 47 records the confirmation of the `cryo/types.hpp` row.

### 2F.9 — the coolant preview test no longer depends on thread timing (2026-11-24, Linux aarch64)

Change: `native/apps/cryostudio/tests/coolant_preview_test.cpp`, the case "a newer request replaces a waiting one". The plate run now carries a token (`EngineJobToken{Plate, 4242}`). The first preview is submitted with it, as before. Before the second preview is submitted the test polls `SolverThread::progressSnapshot()` until `token == plateToken && phase.has_value()`. A queued submit publishes the token without a phase; the worker publishes `PlateBackendJobPhase::Preparing` only after it has taken the job out of the mailbox, so from then on the run is in flight and the second and third previews can only replace each other in the mailbox. One new check, "the worker started the plate run before the second request", records that the wait succeeded. No sleep is used as synchronisation (the poll is the file's existing `pollUntil`), and `SolverThread` is unchanged.

Before and after, 200 runs each under load (script: parallel workers of the test binary plus busy-loop hogs; the machine also carried other agents' builds, load average 12 to 32):
- Before (unchanged test binary): 20 workers x 10 runs with 40 hogs, 0 failures; 50 workers x 4 runs with 100 hogs, 0 failures; 8 workers x 25 runs with 20 hogs and `ctest -j 8 -R plate` running, 0 failures. 600 runs, 0 failures. The failure is rare (one in a parallel ctest run on 2026-11-24) and did not reproduce here, so the loops do not show the defect; the argument for the fix is the mailbox code: the worker takes a pending plate job and a pending preview in one batch (solver_thread.cpp, the take block near line 1547), so a late wake can see the plate run and the second preview together.
- After (this change): the same three loads, 600 runs, 0 failures.

Gates, on the committed tree:
- `gates.sh ... native`: "native build OK", "100% tests passed, 0 tests failed out of 273", "native ctest gate PASSED".
- `wincross.sh`: "wincross compile check PASSED".
- Web gate not run: nothing under src/, validation/, scripts/ or the package files changed.

### Wave 24, first merge on Linux aarch64 (2026-11-24)

2F.9 merged with two E17 steps. Gates on the merged tree (`3f9f4cf1`): native 273 of 273 in the parallel run, and the Windows cross-compile. The race the step removes did not reproduce on demand (0 failures in 600 loaded runs before and after), so the evidence is the argument from the worker's code, which the reviewer checked.

### 2E.3 test 7, the autosave case (E17 1A.4) — 2026-11-25, Windows

Built by E17 step 1A.4 on branch `agent/e17/1a.4-autosave` (code commit `3c4c67e4`, test commit `3d4a6237`), on the owner's Windows machine. The evidence, the gates and what was not run are in the 1A.4 entry of `docs/design/e17-document-workflow-status.md`.

- Case `autosaveWritesNoSidecar` in `native/apps/cryostudio/tests/run_history_session_test.cpp`, whose header comment now names it. A design path whose sidecar holds 2 records is adopted and 1 record appended (3 records). The history's 1A hooks are registered on a `DocumentSession`. An `AppState` made modified by `setAmbient(310.0, nullopt)` is autosaved through `AutosaveSession::tick`, with the state folder under the same temporary directory, and the write is waited for.
- Checks: the autosave is queued and written, and the autosave file exists; "Autosave creates no *.cryoruns file" (one `*.cryoruns` file under the whole temporary directory, the adopted one, and none under the state folder); the adopted sidecar's bytes and the 3 in-memory records are unchanged.
- Result: `cryostudio::run_history_session` passed (`2/3 Test #238: cryostudio::run_history_session ...   Passed    0.18 sec`), and passed again in the full battery.
- Gate ε's other half, "neither headless paths ... write a sidecar", is not touched by this step.

### Windows native qualification of integration e1de999e — 2026-11-27

Fresh GCC 16.1 `dev-w64devkit-full` build; RTX 5080, NVIDIA 621.01.
Full native suite: **301/304 passed, 3 failed, no skips**. This is not a closed gate.
The existing `gpu::plate_couple_parity` repeatability failure reproduces. Two Linux-minted
pins also fail and reproduce in an independent Windows recheck:
`plate::singlephase_golden_test` and `cryostudio::plate_e2e_generator`.
Generator observed SHA-256:
`fa25b415d074a7be4e2719fad79536ac9ae8704f57a763a9adf1cea007718c76`.
No reference was re-minted and no tolerance was loosened. Per-platform golden policy
remains an owner decision. [Full evidence and limitations](../evidence/windows-regression-20261127/README.md).

### Windows release blocker correction ? 2026-11-27

Following the owner's request to investigate and fix the three blockers, code `a2ebb58c`
qualifies separate Windows x86-64 byte references without changing the Linux fixtures or
CPU physical model. The waterblock and generator gates pass at 1, 4 and 64 solver/host
threads. GPU preconditioner shader arithmetic is explicitly precise; both MG and Chebyshev
now verify three same-device solves byte-for-byte and report absent hardware as skipped.

Full Windows native suite: **305/305 passed, no skips**. Mandatory local GPU gate script:
**20/20 passed, no skips**. The prior three Windows failures are resolved; unrelated manual
and external acceptance rows are unchanged. [Investigation](windows-release-blockers.md)
and [logs](../evidence/windows-release-fixes/README.md).
