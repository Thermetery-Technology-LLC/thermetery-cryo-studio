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
| 2B.1 | α · Port frame fix, both engines | [O] | NOT STARTED | — |
| 2B.2 | α · Ports follow the plate | [O] | NOT STARTED | — |
| 2B.3 | α · Probe and box sizing | [O] | NOT STARTED | — |
| 2B.4 | α · Viewport tools and overlay | [O] | NOT STARTED | — |
| 2B.5 | α · Checks and Channels card | [O] | NOT STARTED | — |
| 2B.6 | α · Web warning, docs, manual pass | [S] | NOT STARTED | — |
| 2C.1 | β · Measurement module | [O] | IN REVIEW | `plate::thin_features` passes (tests 1 and 2 in full, plus the module half of test 3 against the Uniform voxelizer's grid); `app::voxel_advisor` passes unedited on the moved `cryo::plate::floorToTwoSigFigs`; native gate 243 of 244 with only `plate::adaptive_channels` failing; wincross compile check passed. See the evidence log. |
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
