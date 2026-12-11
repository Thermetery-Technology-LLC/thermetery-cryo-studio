# 2C · Thin-feature warning

Every Uniform solve and every Adaptive preparation now measures fin, wall and coolant-gap thickness on the plate mesh itself. It warns with location, thickness, cell size and a resolving cell size when a feature vanished or spans fewer than 2 cells, so an engineer sees a lost fin field before trusting Tmax or Rjc.

**Size:** L, 10.5 to 13.5 engineer-days. **Depends on:** no other spec.

Basis for the estimate: One new geometric module, integration at the two existing prep points plus one publisher, a test-support filter, one headless fixture and a half-day golden hand-off with 2D, with no GUI or file-format work.

## What the user gets

- A Uniform run with a sub-cell fin shows an amber THIN_FEATURE_LOST line in the results warning list: wall thickness in mm, location in mm, voxel size and the voxel size that resolves it.
- A feature that survives with fewer than 2 cells gives THIN_FEATURE_UNRESOLVED with the same facts. When the resolving grid exceeds the total cell cap, the line says so and offers Adaptive only when the composition supports it.
- A plate thinner than one voxel still refuses with NO_SOLID_VOXELS, but the refusal now also lists THIN_FEATURE_LOST with the thickness and a voxel size.
- Prepare / check Adaptive lists thin features as Warning diagnostics. Their 'Review global minimum cell size' button moves the viewport marker onto the feature. An E16_GEOMETRY_UNRESOLVED refusal now ends with the measured thickness and a minimum cell size.
- Headless --dump-plate-json output carries the codes in result.warnings for Uniform and Adaptive results, so scripts can fail on them.

## How it works today

| Behaviour | Code |
| --- | --- |
| The uniform voxelizer casts z rays at cell-centre columns and fills a voxel only if its centre lies strictly inside a crossing interval. A wall or gap that holds no centre leaves no trace. | [voxelize.cpp:303](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/voxelize.cpp#L303), [voxelize.cpp:318](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/voxelize.cpp#L318), [voxelize.cpp:414](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/voxelize.cpp#L414) |
| preparePlate voxelizes the plate mesh and then only checks for zero solid voxels. Nothing measures imported feature thickness. | [simulate_prep.hpp:516](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/simulate_prep.hpp#L516), [simulate_prep.hpp:523](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/simulate_prep.hpp#L523) |
| Thin checks exist only for authored parts: IHS_THIN_GRID and SOURCE_BODY_TOO_THIN are non-refusing Warnings below 2 voxel layers, emitted once per solve or body. | [simulate_prep.hpp:590](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/simulate_prep.hpp#L590), [simulate_prep.hpp:695](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/simulate_prep.hpp#L695), [warnings_registry.cpp:84](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/src/warnings_registry.cpp#L84), [warnings_registry.cpp:94](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/src/warnings_registry.cpp#L94) |
| CHANNEL_RESOLUTION_LOW fires only in channel modes and tests cross-section AREA below 3 dx squared, not 3 voxels across as GEO-03 and CP-07 state. | [couple.cpp:226](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/couple.cpp#L226), [warnings.cpp:99](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/warnings.cpp#L99) |
| The E14 voxel advisor (E14, the 3-D load placement work) sizes voxels from authored loads, regions, bodies and the IHS slab only. Its GUI probe input never carries the imported mesh. | [voxel_advisor.hpp:14](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/voxel_advisor.hpp#L14), [voxel_advisor.cpp:161](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/voxel_advisor.cpp#L161), [plate_panel_model.cpp:950](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L950) |
| Adaptive (E16, the adaptive mesher) refuses only when two sheets cut one minimum leaf, or a closed component fits inside it. Solidity comes from the leaf centre. Global checks count components, voids and Euler characteristic only. A fin straddling a leaf face therefore vanishes silently; GEO-03's 'refuses rather than drops' is partly wrong. | [adaptive_geometry.cpp:461](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_geometry.cpp#L461), [adaptive_geometry.cpp:597](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_geometry.cpp#L597), [adaptive_geometry.cpp:670](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_geometry.cpp#L670), [adaptive_geometry.cpp:691](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_geometry.cpp#L691), [adaptive_geometry.cpp:555](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_geometry.cpp#L555) |
| The Adaptive geometry refusal names the solid and the topology reason but gives no thickness or target size. The pass loop retries finer levels on that code. | [adaptive_plate.cpp:328](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_plate.cpp#L328), [adaptive_plate.cpp:775](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_plate.cpp#L775) |
| New native designs start on Adaptive (waterblock 0.5 mm minimum cell). The controls_panel comment saying new designs stay Uniform is stale. | [window_app.cpp:136](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L136), [app_state.cpp:1086](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1086), [app_state.cpp:1073](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1073), [controls_panel.cpp:925](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L925) |
| GUI: result warnings render as coloured wrapped lines; Critical ones also feed a banner. Prepare diagnostics render with action buttons, disabled when stale or running, that move the viewport marker to worldLocation. | [results_panel.cpp:69](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/results_panel.cpp#L69), [results_panel_model.cpp:285](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/results_panel_model.cpp#L285), [window_app.cpp:1412](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1412), [plate_viewport_model.cpp:397](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport_model.cpp#L397) |
| preparePlateReport copies every preparationDiagnostics entry into the report, with its severity, worldLocation and actions; RefineRegion maps to the RefineRegion corrective action. | [solver_thread.cpp:54](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/solver_thread.cpp#L54), [solver_thread.cpp:56](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/solver_thread.cpp#L56), [solver_thread.cpp:62](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/solver_thread.cpp#L62) |
| The quoted GUI labels are source literals: 'Prepare / check Adaptive', 'Review global minimum cell size' and 'Run plate sim'. | [window_app.cpp:1392](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1392), [window_app.cpp:1418](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1418), [controls_panel.cpp:1183](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L1183) |
| Native byte gates compare a run with a rerun, not with a stored file. SHA-256 tables in status docs are historical records of byte freezes, not gates. | [component_authoring_e2e.cmake:11](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/component_authoring_e2e.cmake#L11), [plate_e2e_coolant.cmake:48](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/plate_e2e_coolant.cmake#L48), [e14-load-placement-status.md:195](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e14-load-placement-status.md#L195) |
| Headless: the canonical dump writes result.warnings; plate-e2e exits non-zero only on Critical. Fifteen tests compare native codes with web goldens through compareWarningSets, and plate-tec-e0 runs the sample plate (2 mm floor) at 2 mm voxels. | [plate_cli_json.cpp:248](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/plate_cli_json.cpp#L248), [plate_e2e_cli.cpp:557](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/plate_e2e_cli.cpp#L557), [golden.cpp:465](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/tests/support/golden.cpp#L465), [system_test.cpp:267](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/tests/system_test.cpp#L267), [sample.cpp:21](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/sample.cpp#L21), [plate-tec-e0.json:22](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/validation/golden/cases/plate-tec-e0.json#L22) |

## Design

### Algorithm choice

Candidates: (A) paired ray probes from the source triangles; (B) three-axis lattice scans reusing voxelizer intervals; (C) supersampled re-voxelization at dx/k; (D) a signed-distance or medial-axis field. B and C depend on the grid, miss features between lattice lines and do not serve Adaptive. D needs new numerics and memory. Pick A: it is grid-independent, deterministic and O(T log T), and it sees vanished features because it reads the CAD.

### Measurement module

New cryo/plate/thin_features.hpp. measureThinFeatures(mesh) builds a private BVH copying the stable-sort midpoint split of adaptive_geometry.cpp:160-172; adaptive code is untouched. From each triangle centroid it casts one ray along the inward and one along the outward normal. The normal comes from vertex winding, the orientation the rasterizer's signed crossings already assume (voxelize.cpp:249-289). Nearest hit wins; ties go to the smaller triangle index. A hit counts only if its normal opposes the source (dot at most -0.866) and its distance exceeds 64 float epsilons of the bbox span. Inward hits are wall probes, outward hits gap probes. Each probe keeps thickness t, midpoint, source and hit ids. tol = 4 FLT_EPSILON times the largest absolute coordinate absorbs float32 STL rounding. A 20,000,000 triangle-test budget (the Adaptive default, adaptive_geometry.hpp:34) stops the pass with THIN_FEATURE_CHECK_SKIPPED (Info). No threads, chrono or rand.

### Classification and codes

classifyThinFeatures keeps probes with t + tol < 2h, h being the size of the cell holding the midpoint (the 2-cell rule, voxel_advisor.hpp:14). Union-find joins each source triangle with its hit triangle and with edge-adjacent flagged triangles, so both fin faces form one group. Groups under h squared area are dropped. A group is Lost when over half its midpoints fall in a cell of the wrong occupancy (void for a wall, solid for a gap); otherwise Unresolved. Recommendation = floorToTwoSigFigs((t + tol)/2), moved unchanged from voxel_advisor.cpp:101. thin_features.hpp exports kMinCellsAcross = 2 beside floorToTwoSigFigs. Together they are the one resolution rule shared by all specs. 2A's soft hint for a wall under two minimum cells calls them; kMinGeneratedWall stays 2A's hard floor. Registered in warnings_registry.cpp beside IHS_THIN_GRID, once per result like it: THIN_FEATURE_LOST {Warning}, THIN_FEATURE_UNRESOLVED {Warning}, THIN_FEATURE_CHECK_SKIPPED {Info}. The message names the thinnest group (kind, t, location in mm, h, recommendation, count of others), as engine mm text already does (simulate_prep.hpp:1247). Its recommendation resolves every thicker group. Uniform text names the total cap when voxelGridEstimate exceeds it, and offers Adaptive only when adaptivePlateCapabilityIssue returns null.

### Control flow

Uniform: preparePlate measures and classifies against vox.grid between the vox.ok check and the NO_SOLID_VOXELS guard (simulate_prep.hpp:519-523), so that refusal also carries the warning. Warnings join prep.warnings, which every forward branch passes to finalizeResult (simulate.cpp:77) and the transient forwards (transient.cpp:235). Adaptive: prepareAdaptivePlate gains a trailing defaulted shared_ptr\<const ThinFeatureMeasurement>; null means measure. simulateAdaptivePlateImpl measures once before its pass loop. A successful prepareAdaptivePlateImpl classifies before its final return (adaptive_plate.cpp:582), locating leaves in p.partition and p.solid through a std::map keyed by (level, i, j, k). It stores thinWarnings on AdaptivePlatePreparation and appends Warning preparationDiagnostics with worldLocation and RefineRegion. publishAdaptivePlate appends thinWarnings; pool, channels, station and transient all publish through it, and prep copies keep the field. The geometry refusal (adaptive_plate.cpp:328) appends the nearest group's thickness and a minimum cell size after its unchanged text.

### Prepare report and worker

2E owns preparePlateReport (solver_thread.cpp:40-79), and 2C does not edit it. 2C's diagnostics arrive only through preparationDiagnostics, which its loop already copies with worldLocation and RefineRegion (solver_thread.cpp:54-70). 2B appends its port verdict after a successful prepare, so 2C's tests find diagnostics by code, never by index or count. The thin check runs inside the existing run or prepare job on the worker. It never claims 2E's Engine Coordinator, the lock that only runs and sweep points take.

### Where it shows

No GUI code changes. Results: warnList lines (results_panel.cpp:69-80). The text is the engine message; results_panel_model, owned by 2D, gains no row or string for it, and 2E's history section sits below this list. Adaptive: the Prepare report list (window_app.cpp:1407-1435). Headless: result.warnings (plate_cli_json.cpp:248); Warning severity keeps plate-e2e at exit 0. 2C renames no quoted label (window_app.cpp:1392, :1418; controls_panel.cpp:1183), so 1D's help_docs label check needs no docs/user edit. SimWarning has no location field (types.hpp:424-430), and adding one breaks hundreds of brace initializers under -Wextra -Werror (Warnings.cmake:19). A per-feature card would need a result block against the presence rule, so it is deferred.

### Retired parity gate

compareWarningSets (golden.cpp:465) drops actual THIN_FEATURE\_\* entries whose code the expected side lacks, and nothing else. One edit keeps all fifteen web-golden callers green. 2D's web tie-back calls this same filtered comparison and adds no filter of its own. PLAN-v2 records it as an accepted deviation in a dated, append-only amendment, under the decision number the kickoff owner assigns. 2C writes no CLAUDE.md or AGENTS.md text.

### Versions and goldens

2C defines no version string; 2B owns the stamp constants and their sequence. Native byte gates today compare a run with a rerun (component_authoring_e2e.cmake:11), so 2C changes no stored native fixture. Status-doc SHA-256 tables are records, not gates (e14-load-placement-status.md:195), and are not regenerated. 2C lands before 2D first commits its byte-gated native self-golden. Before that commit, run 2D's golden input on a tree with 2C and confirm any THIN_FEATURE\_\* entries are in the golden. If 2D's golden lands first, a THIN_FEATURE change to it takes a recorded engine-version bump (CLAUDE.md:137-140, :166-167).

## Design file

- **Change:** None. No design-file key is added; thresholds are engine constants and the output is warnings only.
- **Versioning:** No design-version change. 2C defines no engine-version string; 2B owns the stamp constants. No engine-version bump: temperatures and every numeric result field stay byte-identical, and only warnings are added on meshes that trigger. 2C lands before 2D first commits its byte-gated native self-golden, so that golden is generated with 2C's warnings. Any byte-gated native fixture that changes is regenerated under a recorded bump (CLAUDE.md:137-140, :166-167). docs/design/e16-cpu-workload-evidence.json and the SHA-256 tables in docs/design status files are historical records; the refusal text keeps its prefix and they are not regenerated.
- **Web app:** None. Nothing new is stored, so files round-trip unchanged. The web voxelizer still has no thin check; that gap predates this spec.

## Changes by file

| File | Kind | Change |
| --- | --- | --- |
| `native/libs/plate/include/cryo/plate/thin_features.hpp` | add | ThinFeatureMeasurement, ThinFeatureGroup, measureThinFeatures, classifyThinFeatures, kMinCellsAcross = 2, floorToTwoSigFigs (the shared resolution rule 2A also calls). |
| `native/libs/plate/src/thin_features.cpp` | add | BVH, paired probes, tolerance, union-find grouping, Lost/Unresolved rule, message text, budget. |
| `native/libs/plate/CMakeLists.txt` | modify | Add src/thin_features.cpp to cryo_plate; add thin_features to the test foreach list (lines 152-159). |
| `native/libs/plate/tests/thin_features_test.cpp` | add | Synthetic fin, slot, rotated fin, plain box, sheet plate, samplePlate and budget cases. |
| `native/libs/plate/src/simulate_prep.hpp` | modify | Measure and classify before the NO_SOLID_VOXELS guard; push warnings into prep.warnings. |
| `native/libs/plate/include/cryo/plate/adaptive_plate.hpp` | modify | AdaptivePlatePreparation::thinWarnings; trailing measurement parameter on prepareAdaptivePlate. |
| `native/libs/plate/src/adaptive_plate.cpp` | modify | Measure once per simulate; classify against the partition; diagnostics; publish append; refusal suffix. |
| `native/libs/core/src/warnings_registry.cpp` | modify | Register the three codes and severities. |
| `native/tests/warnings_registry_test.cpp` | modify | Assert the three pairs and reject THIN_FEATURE_LOST at Critical. |
| `native/tests/support/golden.cpp` | modify | compareWarningSets drops unexpected THIN_FEATURE\_\* actual entries and nothing else; 2D's web tie-back reuses it. |
| `native/tests/golden_support_test.cpp` | modify | Filter cases: dropped, other extras kept, expected thin code still required. |
| `native/libs/plate/tests/adaptive_plate_test.cpp` | modify | Straddling Lost, in-leaf refusal suffix, 0.25 mm Unresolved. |
| `native/libs/plate/tests/adaptive_rebind_test.cpp` | modify | Rebound publish carries THIN_FEATURE_LOST once. |
| `native/apps/cryostudio/tests/solver_thread_test.cpp` | modify | preparePlateReport returns the Warning diagnostic with worldLocation and RefineRegion, found by code. No edit to solver_thread.cpp. |
| `native/libs/app/src/voxel_advisor.cpp` | modify | Call cryo::plate::floorToTwoSigFigs instead of the local copy (no numeric change). |
| `native/apps/cryostudio/plate_e2e_thin.cmake` | add | Headless driver: two runs, exit codes, regex checks, byte compare. |
| `native/apps/cryostudio/CMakeLists.txt` | modify | Register cryostudio::plate_e2e_thin, LABELS app, beside plate_e2e_import. |
| `native/tests/fixtures/plate-2c-thin-fin.design.json` | add | v5 design: Uniform 1 mm voxel, allExceptBase, one load rect. |
| `native/tests/fixtures/plate-2c-thin-fin.stl` | add | 20 x 20 x 3 mm base; fin x 9.8-10.2 mm, y 0-20 mm, z 3-9 mm; watertight. |
| `native/tests/fixtures/README.md` | modify | List the two fixtures. |
| `docs/PLAN-v2.md` | modify | Dated, append-only amendment under the kickoff-assigned decision number: codes, rule `t + \epsilon < 2h` in LaTeX, Adaptive Lost, recorded compareWarningSets deviation. |
| `docs/RELEASE-NOTES.md` | modify | User-facing note. |

## Build steps

1. **Measurement module** (3 days). thin_features.{hpp,cpp}, kMinCellsAcross, floorToTwoSigFigs move, plate::thin_features synthetic-mesh tests; app::voxel_advisor stays green. Land the header early: 2A's wall hint calls it.
2. **Uniform integration and codes** (2 days). preparePlate call, registry and registry test, compareWarningSets filter and golden_support_test, sheet-plate and samplePlate cases. The filter must exist before 2D's web tie-back lands.
3. **Adaptive integration** (3 days). Measure-once parameter, partition lookup, diagnostics, publish append, refusal suffix; adaptive_plate, adaptive_rebind and solver_thread tests. No edit to preparePlateReport (2E owns it).
4. **Headless fixture and e2e** (1 days). STL and design fixtures, plate_e2e_thin.cmake, ctest registration.
5. **Battery, timing, docs** (1.5 days). Full local ctest; fix tests asserting exact warning lists; time on cpu-evap.stl; PLAN-v2 amendment and release notes.
6. **Hand-off check with 2D** (0.5 days). Before 2D first commits its byte-gated native self-golden, run its input on a tree with 2C. Confirm any THIN_FEATURE\_\* entries appear in that first golden. Needs only 2D's golden input; it is not a prerequisite of 2C.

## Acceptance tests

1. **Fin measured as one group** (unit)
    - Where: native/libs/plate/tests/thin_features_test.cpp (ctest plate::thin_features, labels cpu;plate)
    - How: Fixture geometry built in code. Measure, then classify at h = 1 mm.
    - Passes when: Exactly one Wall group containing both fin side faces; minimum t within 1e-8 m of 4.0e-4 m; location x within 9.8-10.2 mm.
2. **Gap, rotated fin, plain box, determinism** (unit)
    - Where: native/libs/plate/tests/thin_features_test.cpp
    - How: Two blocks with a 0.3 mm slot; the fin rotated 45 degrees about z; a plain 20 x 20 x 3 mm box at h = 1 mm; measure the fin twice.
    - Passes when: One Gap group, t within 1e-8 m of 3.0e-4 m; rotated Wall within 1 percent of 4.0e-4 m; zero groups for the box; the two probe vectors compare equal.
3. **Uniform Lost, Unresolved, clean, refusal** (unit)
    - Where: native/libs/plate/tests/thin_features_test.cpp via simprep::preparePlate
    - How: Fin mesh at 1, 0.3 and 0.15 mm voxels; a 0.4 mm sheet plate at 1 mm; samplePlate at 2 mm and 1 mm.
    - Passes when: 1 mm: one THIN_FEATURE_LOST naming '0.2 mm' (= floorToTwoSigFigs((t + tol)/2)); 0.3 mm: one UNRESOLVED; 0.15 mm: none. Sheet: refusal holds NO_SOLID_VOXELS and THIN_FEATURE_LOST. samplePlate: UNRESOLVED at 2 mm, none at 1 mm.
4. **Adaptive straddle, in-leaf refusal, unresolved** (unit)
    - Where: native/libs/plate/tests/adaptive_plate_test.cpp (plate::adaptive_plate)
    - How: 4 x 4 x 3 mm base, 0.4 mm fin 2 mm tall, minCellSize = maxCellSize. (a) fin x 1.8-2.2 mm at 1 mm; (b) fin x 1.3-1.7 mm at 1 mm; (c) fin x 1.8-2.2 mm at 0.25 mm.
    - Passes when: (a) ok, one THIN_FEATURE_LOST, diagnostic worldLocation x within 1.8-2.2 mm. (b) E16_GEOMETRY_UNRESOLVED; message keeps its prefix and contains '0.4 mm'. (c) ok, one THIN_FEATURE_UNRESOLVED.
5. **Adaptive bypass paths** (unit)
    - Where: native/libs/plate/tests/adaptive_rebind_test.cpp; native/apps/cryostudio/tests/solver_thread_test.cpp
    - How: Case (a): rebindAdaptivePlate then publishAdaptivePlate; preparePlateReport on the same input. Find diagnostics by code, so 2B's appended port verdict does not break the test.
    - Passes when: Published warnings hold THIN_FEATURE_LOST once. Report completion is Completed, with a Warning THIN_FEATURE_LOST diagnostic carrying worldLocation and a RefineRegion action. The existing 8 mm box case has no THIN_FEATURE diagnostic.
6. **Parity filter and existing gates** (golden)
    - Where: native/tests/golden_support_test.cpp; ctest -L plate and the coupled tests
    - How: Filter cases, then the local battery.
    - Passes when: Unexpected THIN_FEATURE_UNRESOLVED is dropped; a non-thin extra still fails; an expected thin code still reports missing. plate::system, plate::tec_golden, coupled golden and app::voxel_advisor pass with no expected-file edits.
7. **2D native self-golden hand-off** (golden)
    - Where: 2D's byte-gated native self-golden ctest (its path is 2D's)
    - How: Before 2D's first commit of that golden, generate it on a tree that contains 2C.
    - Passes when: The first committed golden already holds any THIN_FEATURE\_\* entries its input triggers. No later THIN_FEATURE-only diff to it lands without a recorded bump.
8. **Registry** (unit)
    - Where: native/tests/warnings_registry_test.cpp
    - How: isRegisteredWarning for each pair and one wrong severity.
    - Passes when: Three pairs register; THIN_FEATURE_LOST at Critical is rejected.
9. **Headless end-to-end** (headless)
    - Where: native/apps/cryostudio/plate_e2e_thin.cmake (ctest cryostudio::plate_e2e_thin)
    - How: cryostudio --open plate-2c-thin-fin.design.json --import-stl plate-2c-thin-fin.stl --run-plate --dump-plate-json OUT, run twice.
    - Passes when: Both exits 0; the dump matches THIN_FEATURE_LOST and '0\.2 mm'; the two dumps are byte-identical.
10. **Thermal engineer GUI script** (manual-gui)
    - Where: cryostudio.exe
    - How: 1. Open plate-2c-thin-fin.design.json and import plate-2c-thin-fin.stl. 2. Confirm Uniform/manual at 1 mm; press Run plate sim. 3. Read the results warnings. 4. Set voxel size 0.2 mm; press Run plate sim. 5. Select Adaptive, minimum and maximum cell 1 mm; press Prepare / check Adaptive, then 'Review global minimum cell size' under THIN_FEATURE_LOST.
    - Passes when: Step 3: an amber line names a 0.4 mm wall near x = 10 mm, 1 mm voxels and 0.2 mm; no red banner above Tmax. Step 4: no THIN_FEATURE line. Step 5: the diagnostic names 0.4 mm, the marker sits on the fin and the Discretization controls scroll into view.

## Edge cases

- Open STL (MESH_PARITY): missing hits give no probe; inconsistent winding can swap wall and gap, but the location stays right and MESH_PARITY already flags the mesh.
- Coincident assembly faces are skipped by the distance floor; a real 0.01 mm clearance reports as a gap, which is correct.
- Source-body components and hidden bodies leave input.mesh; SOURCE_BODY_TOO_THIN and IHS_THIN_GRID still cover authored parts.
- A feature exactly 2h thick stays silent through tol; the sample-plate floor at 1 mm voxels does not fire.
- Chamfers and fillet tips are filtered by the opposing-angle test and the h squared area floor.
- Channel modes: a gap warning and CHANNEL_RESOLUTION_LOW can both fire; they measure different things and both stay.
- The E14 advisor card and the warning can name different sizes; the smaller one resolves both.
- An Adaptive run that meets its target at a coarse level is classified against that level's mesh, the field actually published.
- Every Adaptive transient frame carries the warnings, because each frame is a published result.
- Budget exhausted: CHECK_SKIPPED only; no partial groups are reported.
- A 2A generated wall at or above kMinGeneratedWall but under two minimum cells gets 2A's soft hint and, after meshing, this warning; both use the same rule and number.

## Risks

| Risk | Mitigation |
| --- | --- |
| False alarms on real CAD fillets and chamfers. | Once-per-code messages and the angle and area filters. Run cpu-evap.stl and record the count before merge. |
| Repeated cost: solve-for probes and cycle-coupled Uniform searches re-run preparePlate (coupled.cpp:542). | Time it. Above 5 percent of run time, pass a cached measurement through a trailing preparePlate parameter, as for Adaptive. |
| Sample-plate templates at coarse voxels warn by default, and users learn to ignore it. | The message names the fix; severity is an open team decision. |
| Native tests asserting exact warning lists break. | Run the full battery in step 5; widen only the THIN_FEATURE filter, never other codes. |
| Edits near adaptive geometry break E16 byte identity. | Private BVH; Adaptive only appends after success, and the refusal keeps its prefix. |
| 2D commits its native self-golden before 2C lands, so 2C changes a byte-gated file. | Build order puts 2C first; the hand-off step checks the golden input. Otherwise regenerate under a recorded bump. |

## Out of scope

- Sub-grid fin-array or porous-media models (GEO-03, CP-07 fix).
- Mesh repair and the bounding-box overlap rule (GEO-04).
- Adaptive serpentine qualification (CP-07); default cap and budget changes (OPS-01).
- Resolution bands on Tmax and loop refinement checks (VAL-05).
- A per-feature results card, Show for Uniform, one-click apply, and feeding the E14 advisor.
- A web port of the check.
- Edits to preparePlateReport (2E), results_panel_model (2D), engine-version constants (2B) and docs/user guides (1D).

## Open questions

1. Should THIN_FEATURE_LOST be Critical? It would join the banner above Tmax and make plate-e2e runs exit 1. Recommended: keep Warning for phase 2, so plate-e2e exit codes and the 2A defaults stay quiet; revisit after the false-alarm count on cpu-evap.stl.
2. Should coolant gaps need 3 cells across, matching CHANNEL_RESOLUTION_LOW, instead of 2? Recommended: keep two cells for phase 2; revisit after the false-alarm count on cpu-evap.stl.
3. Later: add a per-feature card with Show and Apply (needs a result block and an accepted presence-rule deviation), or feed the measurement into the E14 advisor?
4. Should the web app get the check in a later phase (GEO-03 is app=both)? Recommended: preserve-and-note only for phase 2; port the thin check to the web later.
5. Which epic and decision number does the 2C PLAN-v2 amendment carry? Recommended: one owner assigns numbers at kickoff in landing order.

## Shared with other specs

- native/libs/core/src/warnings_registry.cpp (2D, 2F)
- native/libs/plate/include/cryo/plate/thin_features.hpp kMinCellsAcross and floorToTwoSigFigs (2A calls them for its wall hint)
- native/libs/plate/src/simulate_prep.hpp preparePlate (2A, 2B, 2D)
- native/libs/plate/src/adaptive_plate.cpp and AdaptivePlatePreparation (2B, 2F)
- native/apps/cryostudio/solver_thread.cpp preparePlateReport (owned by 2E; 2B appends its port verdict; 2C reaches it only through preparationDiagnostics)
- native/tests/support/golden.cpp compareWarningSets (2D's web tie-back reuses the filter)
- 2D's byte-gated native self-golden (hand-off check before its first commit; version stamps owned by 2B)
- native/libs/app/src/voxel_advisor.cpp (changed only by 2C; 2A calls floorToTwoSigFigs from thin_features.hpp, not from this file)
- results_panel warnList, results_panel_model (owned by 2D) and result.warnings in plate_cli_json.cpp (1C, 2E)
- window_app.cpp Prepare report labels quoted by 1D's guides (help_docs)
- docs/PLAN-v2.md and docs/RELEASE-NOTES.md (all specs; ledger owned by 1A)

## Not verified

These points could not be confirmed without building or running the app.

- Probe runtime on cpu-evap.stl and the largest shipped STL, alone and repeated in solve-for and cycle-coupled searches.
- False-alarm counts on shipped STLs and presets at their default voxel sizes.
- Which native tests assert exact warning lists or counts outside compareWarningSets.
- Whether the new fixture imports with --import-stl alone or also needs --accept-legacy-bindings (plate_e2e_import.cmake:22-31).
- That the GUI policy fields accept minimum = maximum = 1 mm.
- That the viewport marker frame equals the mesh frame for every import transform.
- Which input and voxel size 2D's native self-golden uses, and so whether it triggers any THIN_FEATURE code; the golden does not exist yet.
