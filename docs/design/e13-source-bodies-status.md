# E13 Source Bodies — status record

Kickoff: `docs/PLAN-E13-kickoff.md` (PROPOSED 2026-09-25). Lanes P0 and P1 implemented and
verified locally on the DGX Spark (Linux/arm64, GB10) 2026-09-25; adoption gates = merge of
`feat/e13-source-bodies-p0` (PR #68) and `feat/e13-source-bodies-p1` (stacked).

## P0 — geometry

| Item | State | Evidence |
|---|---|---|
| D-E13-1 bodies as solids in the voxel domain | done | `augmentGridForBodies` (`libs/plate/src/voxelize.cpp`), `BodyTrack` scatter through `NeumannSource` (`simulate_prep.hpp`); two-dies demo places 2×960 voxels, grid 8→10 layers |
| D-E13-2 mating plane found, not typed | done (bottom bbox plane only) | recessed/stepped ⇒ `SOURCE_BODY_MATING_NONPLANAR`, power booked; explicit `z` + per-column mating = later |
| D-E13-3 mask adjacency by construction | done | body layers `[addedLayers−h, addedLayers)` under the lifted plate; overlap ⇒ `SOURCE_BODY_OVERLAP`, never a silent drop |
| D-E13-5 absent ⇒ byte-identical; rect path frozen | done | full ctest battery 175/176 (only pre-existing `cryostudio::solver_thread` CHF drift); `plate::source_body` `absentIsAbsent` |
| D-E13-9 design-file contract (v5 additive) | done | read `design_file.cpp` (malformed ⇒ block absent); write `app_state.cpp` present-IFF-non-empty after `ihsBlock`; patch chain `plate_document_patch.cpp`; `--save-roundtrip` doc-preserving=1 fresh-build=1 |
| D-E13-10 determinism & gates | done | no `*_ENGINE_VERSION` bump; grep guards untouched; CLI byte-replay threads 1 vs 4 = MATCH; warning codes registered |
| P0 acceptance (ii)–(vi) | pass | conservation 7.9e-9; 1-D layer-mean analytic to 5 mK; byte-replay; GPU vs CPU 2.8e-7 K; two dies rank by R″ |

## P1 — materials + in-matrix interfaces

| Item | State | Evidence |
|---|---|---|
| D-E13-6 precondition: GPU lane is PCG with an opaque preconditioner | verified | `cg_gpu.cpp` outer loop; `recordPrecondApply` is a swappable recording |
| D-E13-6 precondition: shader toolchain | verified | Ubuntu glslang 16.0.0 regenerates all 24 committed `.spv` byte-identically (16.3.0 reference); `spirv_current` 27/27 incl. the 3 new kernels |
| D-E13-6 CPU fine operator | done | `ConductionProblem::{cellK, interfaces, cellRhoCp}`; `AssembledSystem::{Gf, diagScalar}`; `assemble.cpp` per-face branch (harmonic-mean faces, series TIM faces, both half-faces one double); scalar fold kept verbatim as a separate branch; `cg_cpu.cpp applyA(…, Gf)` |
| D-E13-6 GPU fine operator | done | `cg_stencil_gf` / `cg_init_residual_gf` / `cg_true_residual_gf` (bindings 21 `GF`, 22 `DIAGT`); scalar `.spv` untouched; `gfActive` in the arena key; `DIAG` carries `diagScalar` for the preconditioner (`CG_KERNELS.md`) |
| D-E13-6 preconditioner stays scalar | done | MG/Chebyshev/Jacobi kernels unchanged; λmax = 2 bound holds for any `Gf ≥ 0`; measured cost +18 % CG iterations on the two-dies demo (219 → 259) |
| D-E13-7 per-body material | done | `SourceBodySpec::material` → per-cell k over body cells (`simulate_prep.hpp`); invalid ⇒ `SOURCE_BODY_MATERIAL_INVALID`, plate k used |
| D-E13-4 in-matrix interfaces | done | `BodyTrack::interfaceR`, faces `(c, c + nx \cdot ny)` per mating cell; `R″_eff = resistance + t/k·1e3` (`contactLayerResistance`); `SOURCE_BODY_TIM_IGNORED` for half-specified layers; drop recovered from face fluxes |
| P1 acceptance: Si\|Cu + TIM column closed form | pass | `cpu::conduction_perface` — every cell within 1e-6 K; the TIM face carries exactly `Q·R″·1e-6/dx²` |
| P1 acceptance: uniform `cellK` vs scalar | pass | ≤ 1e-6 K (tolerance tier; the fast path itself is bit-frozen) |
| P1 acceptance: interfaces-only ≡ cellK+interfaces | pass | bit-identical T + residualHistory (same `Gf`) |
| P1 acceptance: thread-count byte-replay | pass | threads 1/8/16 bit-identical (unit); CLI dump threads 1 vs 4 = MATCH |
| P1 acceptance: AssemblyCache | pass | same problem twice bit-identical on one backend; changed R″ on the same topology changes the answer |
| P1 acceptance: GPU vs CPU | pass | `gpu::cg_perface` on the GB10 — column + TIM-plane slab ≤ 1e-3 K, byte-rerun, scalar→per-face→scalar arena switching; demo `\lvert \Delta\text{junction} \rvert` ≤ 6.4e-6 K |
| P1 acceptance: silicon die analytic | pass | `plate::source_body` `siDieMaterial` — layer-mean ΔT = `P \cdot dx \cdot (N-1) / (2 \cdot k_{Si} \cdot A)` = 9.259 K to 5 mK |
| Transient with bodies | refused | `TRANSIENT_UNSUPPORTED_MODE` (P0 would have placed bodies and silently dropped their heat); body march + per-cell ρcp = follow-up (`cellRhoCp` plumbed in assembly) |
| Design file / app / CLI | done | body `material` object (plate.material adapter), interface `timThicknessMm`/`timK`; writer present-IFF-set; CLI input/result dumps |
| Web engine | preserves raw (sourceBodies/interfaces/loop) | D-E13-19 — transientRaw pattern; vitest pins |
| P2 loops of plates (`coupled/`) | done — see the P2 section below | D-E13-8 amended 2026-09-25 |

Demos:
- P0: `cryostudio --open native/tests/fixtures/plate-e13-two-dies.design.json --plate-use-sample --run-plate --dump-plate-json out.json`
- P1: `cryostudio --open native/tests/fixtures/plate-e13-two-dies-p1.design.json --plate-use-sample --run-plate --dump-plate-json out.json`
  (two 100 W silicon dies, 16×30×2 mm; TIM 0.05 mm vs 0.20 mm at k = 4 over a 5 K·mm²/W contact →
  R″_eff 17.5 / 55.0; recovered TIM drops 3.646 / 11.458 K = q″·R″_eff·1e-6; junctions 268.31 / 275.84 K).

## P2 — loops of plates (`coupled/`) + PlateLab 3-D load GUI

Branch `feat/e13-p2-loops-gui` (stacked on `feat/e13-source-bodies-p1`). Implemented and verified
locally on the DGX Spark (Linux/arm64, GB10) 2026-09-26 in the preset build tree
`native/build/dev-linux-gcc` (CoolProp ON, `-Werror`), `DISPLAY=:1`,
`CRYO_VALIDATION_DIR=<clone>/validation`. Every number below is from a run on THIS box at the
integration tip, not copied from a lane report.

Battery at the tip: `ctest -LE gpu` → **99% tests passed, 1 tests failed out of 198** — the single
failure is the pre-existing `cryostudio::solver_thread` arm64 CHF drift (`FAIL: app-path: realized
NATIVE CHF ratios 105.73 % (jet-less) -> 54.47 % (jet)` / `app-path 1 mm: 103.43 % -> 53.29 %`),
untouched by P2. `ctest -L gpu` → **100% tests passed, 0 tests failed out of 14**. Lane gates
(the 23-test P2 regex) → **100% tests passed, 0 tests failed out of 23**.

### Decisions

| Item | State | Evidence |
|---|---|---|
| D-E13-12 topology: parallel branches of series stations, no graph | done | `cryo/plate_loop.hpp` `PlateLoopSpec{inlet, branches[], e0Reference, split}`; `coupled::plate_loop` + `coupled::plate_loop_split` green; 1×2, 2×1 and 1×1 shapes all run end-to-end from the CLI (below) |
| D-E13-13 station thermodynamics + energy bookkeeping | done | series demo: station-2 `inlet` == station-1 `outlet` on T **and** h (`==`, python compare on `/tmp/series1.json`); `h_out = h_in + duty/ṁ` exact (112745.74907582274 → 122745.74907582274 → 132745.74907582274 at 200 W / 0.02 kg/s = 10000 J/kg per station); `Tref` = station inlet T under the default `Inlet` reference (300.0 / 302.3923367889131) |
| D-E13-14 caller's tables; lane CoolProp-free; TwoPhase + SinglePhase | done | `preparePlateLoopRun` resolved the R134a x 0.2 @ 3e5 Pa inlet to h = 240521.82416167832 J/kg and the Water 300 K @ 2e5 Pa inlet to h = 112745.74907582274 J/kg (= `liquid->h.front()`) in the two demo runs; `coupled::plate_loop_split` is registered outside the CoolProp guard |
| D-E13-15 secant split, strict-negative Ledinegg, spreadTol 1e-2 | done | real 2×1 asymmetric: `splitIterations` 4, `splitConverged` **true** at the default 1e-2, `spread` 6.30176437992121e-03, `ledinegg` false, `ratio` 1.079626034077307 — the recorded "escalate the tolerance if (ix) realizes false" follow-up does NOT fire |
| D-E13-16 public surface, layering, version, warnings, fixtures | done | dump carries `result.engineVersion == "plate-loop-0.1.0"`; `coupled.cpp` / `coupled_internal.hpp` byte-frozen (diff below); 14 LOOP_* registry rows; 5 module fixtures under `native/tests/fixtures/modules/plateLoop{,Split}/` |
| D-E13-17 design-file `plate.loop`; per-station power scale; separate Run path | done | both fixtures round-trip (`--save-roundtrip` doc-preserving=1 fresh-build=1, WP-B); `app::app_state` + `app::plate_loop_config` green; the 2×1 fixture's `powerScales [1, 1.6]` realizes station powers 120.0 W / 192.0 W in the dumped spec; `beginRunPlateLoop`/`finishRunPlateLoop`/`selectLoopStation`/`applyPlateLoopToLoop` wired through `window_app.cpp` (`startPlateLoopRun`, the `takePlateLoopResult` drain) |
| D-E13-18 GUI source bodies (advisories, catalog, Σpower mirror, drag) | done | `app::loadmap`, `app::body_material`, `app::plate_geometry`, `cryostudio::plate_panel_model`, `cryostudio::results_panel_model`, `cryostudio::render3d` all green; `geometry.sourceBodies` now set in `makePlateViewportGeometry` (window_app.cpp) so the tinted die boxes are reachable in the running app |
| D-E13-19 web preserve-raw for `sourceBodies`/`interfaces`/`loop` | done | `npx vitest run src/store` → **19 files / 290 tests passed** at the tip |
| D-E13-20 N = 1 / absent ⇒ byte-identical | done | the byte-freeze diff list is EMPTY (below); the P1 demo dump is unchanged (sha256 `c4c1a152b4eb978a3660727eb006409b4358107be66d735ff45423e6ff65fe02`, junctions/TIM drops identical to the P1 record); CLI 1×1 identity `True True True` |
| D-E13-21 bodies under channels | assessed, deferred to P2c | unchanged from the amendment; `sourceBodyModeNote` names the refusal pre-solve, `SOURCE_BODY_MODE_UNSUPPORTED` at solve time |

### P2 acceptance

| Row | State | Evidence (this box, this tip) |
|---|---|---|
| (i) byte freeze | pass | `ctest -LE gpu` 197/198 (only the pre-existing `cryostudio::solver_thread`); `git diff --stat feat/e13-source-bodies-p1..HEAD -- <the D-E13-20 list>` prints NOTHING; the P1 demo dump run twice is `cmp`-equal and sha256 `c4c1a152…fe02`; `coupled::coupled_golden`, `coupled::coupled_parallel`, `plate::system`, `cryostudio::plate_e2e_ui`, `cryostudio::plate_e2e_flooded` all green in the battery |
| (ii) split algorithm (CoolProp-free) | pass | `coupled::plate_loop_split` green. Realized: two-identical it 1 / spread 0 / ratio 1 / dPCommon 25118.864315095794; three-asym-powerlaw it 13 / spread 3.2774467753592899e-07 / ratio 1.6637102930656085; ledinegg-nshape it 12 / converged false / ledinegg true / ratio 104.87295222136267; no-hydraulics it 1 / equal thirds exactly |
| (iii) lane mock gates | pass | `coupled::plate_loop` green — two-asym-analytic splitIterations 13, plateSolves 26 = 2×13, dPCommon 87875.330173873197, totalDuty 200, realized ṁ within 1.0e-07 rel of the analytic pair; cancel and station-failure shapes pinned |
| (iv) 1×1 TwoPhase channels identity | pass | in-test (`coupled::plate_loop`) **and** by CLI: `plain.json` vs `loop11.json` → `T` equal, `Tmax` equal (280.4812651119394), `channels.totalDP` equal (101.29730805686323), `iterations` equal (78), duty 119.99945501903582; `plateSolves` 1, `splitIterations` 0, `spread` 0.0, `ratio` 1.0 |
| (v) 1×1 SinglePhase E0 identity | pass | `coupled::plate_loop` (synthetic constant-cp table) |
| (vi) series exact rise | pass | `coupled::plate_loop`; `kSeriesScalarTolK` pinned at 1.14e-11 K = 2× the worst observed 5.6843418860808015e-12 K (Mean reference), under the 1e-6 K affine-CG ceiling |
| (vii) series two-phase bookkeeping | pass | `coupled::plate_loop` (1×2 E1 R134a): x_out 0.26063198525229875 / 0.3212691989027624, totalDuty 239.99896515624499. CLI cross-check on the 2×1 fixture: `outlet.pressure == inlet.pressure − plate.channels.totalDP` exactly on BOTH stations |
| (viii) parallel identical | pass | `coupled::plate_loop`: mdot == [0.01, 0.01], dP[0] == dP[1], `dPCommon == dP[0]` exactly, spread 0.0, splitIterations 1, ratio 1.0, plateSolves 2 |
| (ix) parallel asymmetric REAL | pass | CLI 2×1 demo (below): `\lvert \Sigma \dot{m} - 0.02 \rvert` = 0.0 exactly; mdot[1] 0.00961711368884341 < mdot[0] 0.010382886311156591 (the 192 W branch carries less); `\lvert dP_i - dP_{Common} \rvert / dP_{Common}` = 3.02e-03 / 3.28e-03, both inside spreadTol 1e-2; splitConverged **true**, splitIterations 4, ledinegg false, plateSolves 8 == 2×4; the run repeated is byte-equal |
| (x) refusals | pass | `coupled::plate_loop` (LOOP_STATION_UNSUPPORTED / LOOP_SPEC_INVALID / LOOP_TABLE_MISSING); `AppState::loopRunBlocker()` strings pinned in `app::app_state` and shown by the Loop card as an amber advisory |
| (xi) app / design file | pass | `app::app_state`, `app::plate_loop_config` green; both new fixtures parse, run and dump |
| (xii) CLI | pass | `cryostudio::plate_e2e_loop_parallel` Passed 23.88 s, `cryostudio::plate_e2e_loop_series` Passed 0.91 s (both RED under WP-B's stub, GREEN with the real engine linked); `cryostudio::plate_cli_json`, `cryostudio::cli_options`, `cryostudio::headless_dispatch`, `cryostudio::headless_dispatch_e2e` green |
| (xiii) shell | pass | `cryostudio::window_async_controller` green; the loop mailbox is NOT in the red `cryostudio::solver_thread` binary (that test's two failures are unchanged CHF-drift lines) |
| (xiv) determinism | pass | `coupled::determinism_guard` + `cryostudio::determinism_guard` green; series and parallel loop dumps rerun `cmp` BYTE-EQUAL; `CRYO_HOST_THREADS=1` vs `=4` loop dumps `cmp` BYTE-EQUAL on BOTH fixtures |

### P2-GUI acceptance

| Row | State | Evidence (this box, this tip) |
|---|---|---|
| (i) `app::loadmap` | pass | Test #124 Passed. Pins: dup x' == 0.038; `withBodyGeom` X 7.3 mm → 0.0075, W 0.1 mm → 5e-4, H 0.73 mm → 0.00073 unsnapped; `defaultSourceBody` "die 1" centred 20×20×2 mm at 100 W; `totalPlatePower` 550; `applySourceBodies` +2 linked / +1 unlinked (recorded deviation — the store's own two-bump shape) |
| (ii) `app::body_material` | pass | Test #126 Passed; `bodyMaterialForKind(Silicon,_)` compares EQUAL object-wise to the P1 fixture's material read off disk |
| (iii) `cryostudio::plate_panel_model` | pass | Test #164 Passed; all six advisory sentences byte-pinned incl. the 5-arm join; wrap plans {0,0,1,1,2} @340·us / {0,0,0,1,1} @400·us |
| (iv) `cryostudio::results_panel_model` | pass | Test #166 Passed; body headline "45 °C peak · 38 °C mean", interface row "R″ 17.5 K·mm²/W · drop 2.4 K" |
| (v) `cryostudio::render3d` | pass | Test #162 Passed; `sourceBodyBoxMesh` 108 positions (12 triangles), 5-arg `buildCadPlan` adds 24 tris as owned tinted surfaces, tint probe warm vs cool. `cadPreviewBounds`' lowered z-min is NOT ctest-pinned (it is a file-static in the ImGui TU) — covered only by the headless run |
| (vi) `cryostudio::plate_lab_view_model` | pass | Test #168 Passed (Loop / LoadMapBodies generations independent; the loop run-request drains once) |
| (vii) `cryostudio::loop_panel_model` | pass | Test #165 Passed |
| (viii) web | pass | `npx vitest run src/store` 290/290. `node scripts/export-web-core.mjs --out …` fails on a **pre-existing** stale pin (`golden fixture count drift: 48 cases / 48 expected (43/43 pinned)`): the script exports from `origin/main` (58eeba1), which itself carries 48 golden cases, and this branch adds none — the same failure reproduces at the P1 tip |
| (ix) manual walkthrough | **done — interactive 2026-09-26 (owner)** | Owner-driven session on the DGX Spark desktop, fixture `native/tests/fixtures/plate-e13-loop-series-e0.design.json` via `--plate-demo`. **Bodies editor:** "dup" on `gpu-0` created "gpu-0 copy" (16×30×2 mm, 100 W); bodies drag on the canvas (`gpu-1` moved to (35, 15.5) mm). The copy landed on `gpu-1`'s footprint and the pre-solve advisory fired verbatim: `Body "gpu-0 copy" overlaps "gpu-1" — the later body is not placed and its power is dropped (SOURCE_BODY_OVERLAP)`; post-solve the warning list shows "Source body 'gpu-0 copy' overlaps an earlier body; not placed." and "Requested load partly unapplied."; Total power 200 W (300 W of bodies − the dropped 100 W), footer "Bodies: 300 W · plate total 300 W". **Per-body rows:** `gpu-0` 49.4 °C peak · 47.9 °C mean, interface R″ 17.5 K·mm²/W · drop 3.6 K; `gpu-1` 57.8 °C peak · 56.7 °C mean, R″ 55 K·mm²/W · drop 11.9 K. The 11.9 K (vs the P1 CLI demo's 11.458 K) is the half-voxel offset from the drag: `gpu-1` at y = 15.5 mm on a 1 mm grid captures 29 rows = 464 mating cells instead of 480, so the same 100 W crosses 3.3 % less area — 100 W / 464 mm² × 55 = 11.85 K; conservation holds, and `gpu-0` at integer coordinates gives 3.6 K = 3.646 K rounded. TIM-layer checkbox + ARCTIC MX-4 pick + t/k fields and the "R″ effective = 17.5 / 55 K·mm²/W" readouts render as specified; the Material combo shows "Silicon — k = 150 W/(m·K)" for the fixture's lowercase `"silicon"` dies. **Loop card:** "Enable loop of plates", 2 branches × 2 stations ("2 × 2 = 4 stations · parallel branches of series stations"), manual inlet Water single-phase 20 g/s, 2 bar, 26.9 °C; the loop ran from the card's own Run. **Loop results:** "Loop of plates (2 × 2)" — Total duty 800 W, Common ΔP 0 kPa, Split chip "converged", Flow ratio 1, Mixed exit 36.4 °C; station table b1s1 10 g/s 26.9 → 31.6 °C, ΔP 0, duty 200 W, Tmax 53 °C; b1s2 31.6 → 36.4 °C, 200 W, 57.8 °C; b2s1 == b1s1, b2s2 == b1s2. Hand check: ΔTc per station = 200/(0.010·4180) = 4.78 K (observed 4.7 / 4.8 K) and the mixed exit 36.4 °C matches the series outlet. "Show station" defaulted to "b1s2 (hottest)" (the b2s2 tie resolved to the lowest index, as specified) and the Results card follows the selection: Tmax 57.8 °C, T base avg 52.2 °C, ΔT to coolant 20.6 K (= 52.2 − 31.6, the STATION coolant), Rjc 0.103 K/W, energy balance 0 %, 271 iterations. "Apply loop duty + ΔP to loop" is present, not pressed (this fixture has no cold-plate node). **Not covered:** the 3-D view was in the post-solve temperature section (Z plan), where the pre-solve tinted boxes are not drawn by design — the pre-solve boxes were not screenshotted |

### Follow-ups from the walkthrough

- `withDuplicatedBody` places the copy at `x + w + 2 mm` without checking the other bodies, so it
  lands on an existing body when one sits there (exactly what happened above). Search for the first
  free slot (to the right, then the next row) before falling back to the fixed offset; keep the
  `SOURCE_BODY_OVERLAP` advisory as the safety net.
- Canvas labels of overlapping bodies draw over each other ("gpu-0 copy" over "gpu-1"). Offset or
  elide the later label when the footprints overlap.

### P2 demo commands + hand-checked numbers

`EXE=native/build/dev-linux-gcc/apps/cryostudio/cryostudio`, `DISPLAY=:1`,
`CRYO_VALIDATION_DIR=<clone>/validation`.

**Series E0** — `$EXE --open native/tests/fixtures/plate-e13-loop-series-e0.design.json
--plate-use-sample --run-plate-loop --dump-plate-loop-json /tmp/series1.json`
(two 100 W silicon dies per station, Water 0.02 kg/s at 2 bar, 300 K, 1 × 2):

| Quantity | Hand check | Realized | Verdict |
|---|---|---|---|
| ΔTc station 1 | 200/(0.02·4180) = 2.3923 K | 2.3923367889130986 K (implied cp 4180.013 J/(kg·K)) | MATCH, 3.2e-06 rel |
| ΔTc station 2 | same, cp drifts ~0.1 % over the rise | 2.3926429938462093 K (implied cp 4179.479) | MATCH |
| station b1s2 inlet T | ≈ 302.39 K | 302.3923367889131 K (== station 1 outlet, bit-exact) | MATCH |
| station b1s2 outlet T | ≈ 304.78 K | 304.7849797827593 K | MATCH |
| `totalDuty` | 400.0 W exactly | 400.0 | EXACT |
| mixedExit.h − inlet.h | 400/0.02 = 20000 J/kg exactly | 20000.0 (132745.74907582274 − 112745.74907582274) | EXACT |
| Tmax(b1s2) − Tmax(b1s1) | 2.39 ± 0.01 K | 2.392336788905766 K (328.2314727102383 − 325.8391359213325) | MATCH |
| `plateSolves` / `splitIterations` / `dPCommon` | 2 / 0 / 0 | 2 / 0 / 0.0 | EXACT |
| warnings | none expected | `[]` | MATCH |

**Parallel 2 × 1** — `$EXE --open native/tests/fixtures/plate-e13-loop-2x1.design.json
--plate-use-sample --run-plate-loop --dump-plate-loop-json /tmp/par1.json`
(R134a 3e5 Pa, x 0.2, 0.02 kg/s; station powers 120 W and 192 W):

| Quantity | Hand check | Realized | Verdict |
|---|---|---|---|
| Σ ṁ | 0.02 to 1e-12 | 0.02 exactly (\|err\| 0.0) | EXACT |
| branch ṁ | b2 (192 W) carries LESS | b1 0.010382886311156591, b2 0.00961711368884341 | MATCH |
| ṁ ratio | > 1 | 1.079626034077307 | MATCH |
| dP spread vs `dPCommon` | both within 1 % when converged | b1 3.021e-03, b2 3.282e-03 (dP 107.68026859012916 / 108.36098914141216, dPCommon 108.00652620298656) | MATCH |
| `splitConverged` | expected true at spreadTol 1e-2 | **true** (spread 6.30176437992121e-03) | MATCH |
| `splitIterations` | ≤ 12 | 4 | MATCH |
| `plateSolves` | == 2·splitIterations | 8 == 8 | EXACT |
| `totalDuty` | ≈ 312 W (no POWER_DROPPED) | 311.99738875907576, warnings `[]` | MATCH |
| mixedExit quality | hfg ≈ 195 kJ/kg ⇒ Δx ≈ 0.080 ⇒ x ≈ 0.28 | Δx 0.07880789995733084, x 0.27880789995733085 (implied hfg 197948 J/kg) | MATCH, 1.5 % on hfg |
| outlet P bookkeeping | `outlet.P == inlet.P − channels.totalDP` | true on BOTH stations (299892.3197314099 / 299891.6390108586) | EXACT |
| `ledinegg` | false | false | MATCH |

**Determinism** — rerun of both demos into `/tmp/series2.json` / `/tmp/par2.json`:
`cmp series1 series2` BYTE-EQUAL, `cmp par1 par2` BYTE-EQUAL.
`CRYO_HOST_THREADS=1` vs `=4`: `cmp par_t1 par_t4` BYTE-EQUAL, `cmp ser_t1 ser_t4` BYTE-EQUAL.

**1 × 1 identity by CLI** — `validation/designs/plate-e1-sample-r134a.design.json` plus a
`plate.loop` block `{enabled, 1, 1, inlet manual R134a twoPhase 0.01 kg/s 3e5 Pa quality 0.2,
temperature 300}` (the reader requires the `temperature` key even for twoPhase —
`app_state.cpp parseLoopConfig`):

```
$EXE --open validation/designs/plate-e1-sample-r134a.design.json --plate-use-sample \
     --run-plate --dump-plate-json /tmp/plain.json
$EXE --open /tmp/e1-loop-1x1.design.json --plate-use-sample \
     --run-plate-loop --dump-plate-loop-json /tmp/loop11.json
python3 -c "import json;a=json.load(open('/tmp/plain.json'))['result'];\
b=json.load(open('/tmp/loop11.json'))['result']['branches'][0]['stations'][0]['plate'];\
print(a['T']==b['T'], a['Tmax']==b['Tmax'], a['channels']['totalDP']==b['channels']['totalDP'])"
```
→ `True True True` (Tmax 280.4812651119394, totalDP 101.29730805686323, duty 119.99945501903582,
iterations 78 on both paths).

**Byte freeze** —
`git diff --stat feat/e13-source-bodies-p1..HEAD -- native/libs/plate native/libs/cycle
native/libs/conduction native/libs/coupled/src/coupled.cpp
native/libs/coupled/src/coupled_internal.hpp native/libs/core/src/json_adapters.cpp
native/libs/core/include/cryo/types.hpp` → **prints nothing**.
P1 demo dump at this tip: junctions 268.3071756020259 / 275.8391334334542 K, TIM drops
3.645831818153135 / 11.458338062416042 K, R″_eff 17.5 / 55.0 — identical to the P1 record's
268.31 / 275.84 K and 3.646 / 11.458 K at the printed precision; two runs `cmp` BYTE-EQUAL.

### P2 realized pins carried from the lanes

- `PLATE_LOOP_ENGINE_VERSION` = `"plate-loop-0.1.0"` (stamped on `PlateLoopResult.engineVersion`
  only; no `COUPLED_ENGINE_VERSION` movement).
- `canonicalPlateLoopResultJson` top-level key order:
  `{branches, cancelled, dPCommon, engineVersion, error, ledinegg, mixedExit, ok, plateSolves,
  ratio, splitConverged, splitIterations, spread, totalDuty, warnings}`;
  `canonicalPlateLoopSpecJson`: `{branches, e0Reference, inlet}`; inlet (no quality/temperature):
  `{enthalpy, fluid, mdotTotal, phase, pressure}`; `CoolantState`: `{clamped, enthalpy, pressure,
  temperature}`; `PlateLoopBranchResult`: `{dP, duty, id, mdot, stations}`;
  `PlateLoopStationResult`: `{Tref, dP, duty, id, inlet, outlet, plate, powerRequested}`.
- `kSeriesScalarTolK` = 1.14e-11 K (2× the observed 5.6843418860808015e-12 K).
- Warning order on `PlateLoopResult.warnings`: station rows (ascending branch, ascending station,
  from the ACCEPTED march only, `LOOP_STATION_FLUID_OVERRIDDEN` deduped once) then
  `LOOP_SPLIT_NO_HYDRAULICS`, `LOOP_SPLIT_NOT_CONVERGED`, `LOOP_LEDINEGG_RISK`,
  `LOOP_FLOW_MALDISTRIBUTION`, `LOOP_TABLE_RANGE`.
- Recorded deviation (WP-A): both asymmetric split fixtures carry `maxIterations 20`; the DEFAULT
  cap of 12 in `plate_loop_split.hpp` is untouched. `LoopSplitResult.spread` starts at 0, not
  +infinity.
- Recorded deviation (WP-C): `CadPlan` is move-only; `PlateViewportGeometry::sourceBodies` is set
  by the shell (`window_app.cpp makePlateViewportGeometry`).
- Recorded deviation (WP-D.1): `loopInletReadout(const AppState&, LoopInletSource)` takes the
  source explicitly; `LoopStationRow` carries a tone; `LoopResultsView` carries `error`.
