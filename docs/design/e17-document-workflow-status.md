# E17 document workflow — status and evidence

Kickoff: [PLAN-E17-kickoff.md](../PLAN-E17-kickoff.md).
Specs: [1A](../specs/1A-save-prompt-save-as-and-autosave.md), [1B](../specs/1B-undo-and-redo-in-every-view.md), [1C](../specs/1C-export-menu-tables-images-and-fields.md), [1D](../specs/1D-guides-and-feedback-forms.md). Plan: [Overview](../specs/plan/overview.md), [Software plan](../specs/plan/software-plan.md).

E17 opened on 2026-11-17 under the owner's instruction to execute the phase 1 and 2 plan with coding agents. No step has been built. Each step lands as one pull request into `agent/e17-e18-integration` from its own `agent/e17/...` branch, and nothing merges to main without the owner. Every row below carries command-verified evidence: a ctest name with its pass line, a vitest file with its count, or a gate's exit status, read from a run on the build machine. A lane report copied in is not evidence. A test that cannot execute on this machine is listed as not executed, never as passed.

Build machine: Linux aarch64, GCC 13.3, CMake 3.28, Ninja 1.11, Node 22.22, native preset `dev-linux-gcc`. Code inside `_WIN32` branches is compile-checked only; `release.ps1`, `run-gpu-gates.ps1` and the `native-msvc` check run on the owner's Windows machine before anything merges to main; `goldens:check` here is a tolerance gate. The kickoff's "Execution environment and gates of record" section has the detail.

## Baseline

| Gate | Command | Result |
| --- | --- | --- |
| Native ctest, main at `195252e` | `ctest --test-dir native/build/dev-linux-gcc --output-on-failure` (preset `dev-linux-gcc`, GPU-labelled tests included) | 242 of 243 pass in 79 s. `plate::adaptive_channels` fails before any change ("Curved channel section is nonconvex; branch/pocket topology is unqualified") and is the one recorded baseline exception. Recorded from the owner's kickoff instruction of 2026-11-17. |
| Web gates | `npm run gates:web` | PASS on main at `195252e` (exit 0, 908 s). Typecheck and lint clean; vitest 135 files, 2069 tests passed; `goldens:check` reports all 48 goldens match, 17 byte-identical and 31 through the off-environment tolerance gate (linux/node22 against win32/node24). `npm ci` installed the dependencies from the lockfile without changing it. Log kept on the build machine at `/home/jiachengliu/cryo-baseline/gates-web.log`. |
| Windows cross-compile | `wincross.sh <worktree>` (mingw-w64 GCC 13, compile and link only) | PASS on main at `195252e`: 763 of 763 build steps, every target including `cryostudio.exe` and all test executables. Two toolchain-level allowances, no source change: forwarding headers for mixed-case Windows includes (CoolProp's `Windows.h`), and `-Wno-error=stringop-overflow` for a GCC 13 libstdc++ false positive in `workshop/primitives.cpp`. Nothing is executed. |

## Milestone ledger

| Step | Scope | Tier | State | Verified evidence |
| --- | --- | --- | --- | --- |
| 1A.1 | α · Document key and newDesign in AppState | [S] | NOT STARTED | — |
| 1A.2 | α · Prompt, title, New, Save As, Exit, demo, lifecycle hooks | [O] | NOT STARTED | — |
| 1A.3 | α · Recent files and state dir | [S] | NOT STARTED | — |
| 1A.4 | α · Autosave and recovery | [O] | NOT STARTED | — |
| 1A.5 | α · Web minimum | [S] | NOT STARTED | — |
| 1A.6 | α · Docs, ledger and manual pass | [S] | NOT STARTED | — |
| 1B.1 | β · History core with graph, ambient and plate slices | [O] | NOT STARTED | — |
| 1B.2 | β · Document subtree preservation | [O] | NOT STARTED | — |
| 1B.3 | β · Workshop slice and settled lines | [S] | NOT STARTED | — |
| 1B.4 | β · Restore order and staleness | [O] | NOT STARTED | — |
| 1B.5 | β · Shell integration | [S] | NOT STARTED | — |
| 1B.6 | β · Docs and [F] review | [S] | NOT STARTED | — |
| 1C.1 | γ · Stamp plumbing | [O] | DONE (branch `agent/e17/1c.1-stamp-plumbing`, PR pending) | `cryostudio::export_stamp` (tests 1, 2) and `cryostudio::window_async_controller` (test 3) pass; native gate PASSED (only `plate::adaptive_channels` fails); wincross PASSED; plate dump ctests and `cryostudio::workshop_e2e` pass unedited; `release.ps1` edit not executed (Windows only). |
| 1C.2 | γ · CSV builders | [S] | NOT STARTED | — |
| 1C.3 | γ · Headless twin | [S] | NOT STARTED | — |
| 1C.4 | γ · VTK writer | [S] | NOT STARTED | — |
| 1C.5 | γ · File > Export menu | [S] | NOT STARTED | — |
| 1C.6 | γ · PNG capture (own PR) | [O] | NOT STARTED | — |
| 1D.1 | δ · Issue forms | [S] | NOT STARTED | — |
| 1D.2 | δ · Help menu, opener, About release line | [S] | NOT STARTED | — |
| 1D.3 | δ · Guides and README (after 1A, 1B and step 2 merge) | [S] | NOT STARTED | — |
| 1D.4 | δ · Importer and Waterblock pins | [S] | NOT STARTED | — |
| 1D.5 | δ · Packaging and release notes | [S] | NOT STARTED | — |
| 1D.6 | δ · New-user run-through | [S] | NOT STARTED | — |
| P1 | Platform · Curved-section crossing orientation (fixes `plate::adaptive_channels`) | [O] | BUILT, awaiting review | Crossed edges oriented by axial coordinate, and a point-error term added to the convexity tolerance. `plate::adaptive_channels` passes with 3 new swept-duct cases and an L-section refusal case; native gate 243 of 243 with no exception; wincross PASSED. Windows battery still to run (see the P1 entry below). |
| P2 | Platform · `long double` and epsilon audit | [O] | IN REVIEW | No `long double` left in numerical code: Adaptive geometry and curved sections run in a portable double-double; the shared-vertex and shared-edge excuses, T-junction collinearity and refinement are decided exactly ([F] ruling 21); `algorithmVersion` is `adaptive-hmm-0.1.1`. Wide probe (2,394 rotated and translated preparations): no valid solid refused as self-intersecting, against 26 with the old binary128 code. Cost measured: Adaptive geometry preparation 3.2 to 7.2 times the plain-`double` bound, whole E16 runs 1.0 to 2.1 times, E16 budgets keep their margin. Native gate 245 of 245, wincross PASSED. Audit: [e17-long-double-audit.md](e17-long-double-audit.md). |
| P3 | Platform · Linux build and gate documentation | [S] | NOT STARTED | — |
| P4 | Platform · mingw-w64 cross-compile check in the repo | [S] | NOT STARTED | — |

1D.6's run-through is the owner's and the named tester's. An agent fixes the guide from the tester's report, and no agent marks the run-through done.

## Evidence log

Each step appends one dated subsection here when it lands, headed with the step ID, its branch and its pull request. The subsection lists every command the step ran and the output it relied on: the build, the native ctest battery against the baseline, the step's named acceptance tests, `npm run gates:web` where web files changed, and any test that could not execute on this machine with the reason.

### P1 diagnosis — `plate::adaptive_channels` on aarch64 (2026-11-17, before any change)

Diagnosed by an [O] agent on main at `195252e` with instrumented copies built outside the repo. Nothing in the repo was changed.

- Command: `ctest --test-dir native/build/dev-linux-gcc -R 'plate::adaptive_channels' --output-on-failure`. Result: fails, deterministically, with "Curved channel section is nonconvex; branch/pocket topology is unqualified" on the curved-duct cases. The straight-channel cases pass.
- Predicate: `native/libs/plate/src/adaptive_channels.cpp`, `sectionAt` in `curvedCenterline`. For each consecutive triple of section points it forms the turn `(b_0-a_0)(c_1-b_1) - (b_1-a_1)(c_0-b_0)` and rejects a turn of the wrong sign whose magnitude exceeds `512\,\epsilon_{ld}\,(|(b_0-a_0)(c_1-b_1)| + |(b_1-a_1)(c_0-b_0)|)`. That tolerance covers rounding in the turn itself and not error already in the points.
- Source of the error: each crossed edge is ordered by vertex id and interpolated from the lower-id endpoint. On a ruled side wall, edges that share the same endpoint coordinates are interpolated from opposite ends, which is equal in exact arithmetic and rounds differently.
- Values at the first failure (aarch64 `long double`, IEEE quad, `\epsilon_{ld} = 1.93\times10^{-34}`): section coordinate 0.0020234375956533768, loop of 8 points, failing triple at index 5, turn `-2.35\times10^{-41}`, tolerance `2.32\times10^{-72}`. Points 5 and 6 share one `u`; point 7 differs by one quad ulp (`2^{-120}`). Real corners have turns near `6\times10^{-8}`.
- Why Windows passes: its `long double` is 80-bit x87. Rebuilding the unmodified file with the type aliased three ways gave: IEEE quad fails, emulated x87 (Boost `cpp_bin_float<64>`) passes, `double` fails. All three produce the 1-ulp artefacts (30, 10 and 40 of 6752 sections); on 80-bit all ten happen to lean convex. The Windows pass is luck, not correctness.
- Ruled out: libm `sin` and `cos` (every vertex sits at least `1.9\times10^{7}` double ulps from a float rounding boundary), sort order, uninitialised data, and GCC 13 against 16.
- Verified fix, in scratch copies only: orienting each crossed edge by its axial coordinate, id as tie-break, makes the whole test pass under quad, emulated x87 and `double`, with no tiny non-zero turn left. Not yet run on the Windows machine. No test exercises the nonconvex refusal with a truly concave section.
- Related and not investigated: `adaptive_geometry.cpp` also scales tolerances by `\epsilon_{ld}`, which is about `10^{15}` tighter here than on x87. This is platform step P2.
- The other Adaptive tests are sound regression gates here: `ctest -R adaptive` passes 12 of 13, and box-cavity sections have exact wall coordinates.

### P1 — curved-section crossing orientation (2026-11-17, branch `agent/e17/p1-crossing-orientation`, pull request opened by the orchestrator)

Change, all in `native/libs/plate/src/adaptive_channels.cpp`, `sectionAt` in `curvedCenterline`:

1. Each crossed triangle edge is oriented from its lower axial end, with the vertex id as the tie-break, instead of by id alone. The crossing is interpolated from endpoint `a`, so the rung and diagonal crossings of one ruled wall quad evaluate the same expression on the same operands and are bit-identical in any `long double` format. The orientation depends only on the unordered vertex pair, so the `crossing` map key stays unique per edge. Nothing else reads `a` and `b` after the swap except `xa`, `xb`, the fraction (now always in `(0,1)`) and the interpolation.
2. The turn test's tolerance gains a point-error term. The old tolerance `512\,\epsilon\,(|\Delta_{ab,0}\Delta_{bc,1}| + |\Delta_{ab,1}\Delta_{bc,0}|)` covers rounding inside the turn only. Each crossing coordinate `p = p_a + f\,(p_b - p_a)` takes six roundings, so `|\hat p - p| \leq \epsilon\,(|p| + 5|f(p_b - p_a)|) \leq 11\,\epsilon\,S` to first order, where `S` is the largest `|u|` or `|v|` over the endpoints of the section's crossed edges. Moving `a`, `b` and `c` by at most `\delta` per coordinate moves the exact turn by at most `2\delta\,(\lVert b-a\rVert_1 + \lVert c-b\rVert_1) + 8\delta^2`. The added term is `64\,\epsilon\,S\,(\lVert b-a\rVert_1 + \lVert c-b\rVert_1)`, about three times the first-order bound of `22\,\epsilon\,S\,(\ldots)`. It only decides whether a turn counts; areas, centroids and every published value are unchanged by it.

Why the second change. Orientation cannot make crossings bit-collinear on a wall that is exactly planar but tilted, because its crossings come from edges with different endpoints. A diamond-section duct with walls at 45° (vertices exact in float, so every wall is exactly planar) was refused as nonconvex under binary128, emulated x87 and `double` with the orientation fix alone. The largest artefact turn measured over the 7 diamond ducts that prepare, out of 60 variants tried, was `0.48\,\epsilon\,S\,(\ldots)` in binary128 and `0.47` in `double`, so the constant 64 leaves a margin above 100 against measured artefacts. A real reflex corner keeps a margin of at least `10^{12}`: L-section ducts with 1 mm and 1.5 mm arms (the test uses 1.5 mm) are refused at turns of `2.5\times10^{-7}` and `5.6\times10^{-7}\ \mathrm{m^2}`, at least `1.8\times10^{30}` times `roundoff + pointError` in binary128, `3.3\times10^{15}` in emulated x87 and `1.6\times10^{12}` in `double`.

Mechanism, re-checked before the change with an instrumented copy built outside the repo (scratch harness: the unmodified file compiled against the worktree's build tree and linked into the test): `ctest -R 'plate::adaptive_channels'` fails with "Curved channel section is nonconvex; branch/pocket topology is unqualified." on all seven curved-duct mappings (the default one and the six refinement and offset levels), which also fails the two dependent refinement checks per offset. At the first failure, coordinate 0.0020234375956533768, loop of 8 points, triple at index 5, turn `-2.35\times10^{-41}` against a tolerance of `2.32\times10^{-72}`. Points `a` and `b` have `u = 0.00700896935467548393560301047818490631` and point `c` has `u = 0.00700896935467548393560301047818490556`, one binary128 ulp lower. All three come from edges whose endpoints are the same two coordinates `(x,y) = (0.00200000009, 0.00700000022)` and `(0.00350000011, 0.00757402508)`; `a` (edge 14-15) and `b` (edge 11-15) were interpolated from the high-`x` end and `c` (edge 8-11) from the low-`x` end. The diagnosis holds.

Tests added to `native/libs/plate/tests/adaptive_channels_test.cpp`, existing cases unedited:

- Three convex swept ducts through the public interface (`prepareAdaptivePlate`, `prepareAdaptiveChannels`): ruled square sections with 16 rings at sine amplitude 0.0015 and 0.002, and the tilted planar diamond. Each must be accepted, and every interior centreline point (a section centroid) must lie within `10^{-12}` m of the linear interpolation of the ring centres, which is the section centroid for these centrally symmetric rings. Measured worst error: `1.7\times10^{-18}` m.
- A concave L-section duct, straight and curved: the plate prepares, and the mapping is refused with `UnsupportedTopology` and exactly the nonconvex message. This answers the diagnosis's open point: a dent made by moving vertices, notches and chevrons were refused earlier by `prepareAdaptivePlate` ("Disconnected surface sheets", "Signed winding is not a single oriented solid", ambiguous normals), but an L-shaped ring whose reflex vertex leads the cap fan prepares at 1 mm, 0.5 mm and 0.25 mm minimum cells.

Mutation checks, each the new test file built against a scratch copy of the source in three `long double` formats (native binary128, `double` by aliasing the type inside `sectionAt`, x87 by aliasing it to Boost `cpp_bin_float<64>` with x87's exponent range):

| Source variant | binary128 | `double` | x87 (emulated) |
| --- | --- | --- | --- |
| original (id order, no point term) | fails: square 0.0015, diamond, the existing curved cases | fails: square 0.002, diamond, the existing curved cases | fails: both squares, diamond; existing curved cases pass |
| orientation only | fails: diamond | fails: diamond | fails: diamond |
| point term only (id order kept) | passes | passes | passes |
| both (this change) | passes | passes | passes |
| convexity test disabled | fails: both L-section cases | — | — |

Recorded, accepted: the orientation change is not separately observable through the public interface once the point term is in. An id-order artefact is a genuine rounding error inside the `11\,\epsilon\,S` bound, so the tolerance absorbs it, and the published values are bit-identical either way in binary128 and x87 for every repo fixture. The interface was not widened. The orientation stays because it makes the common ruled-wall case exact instead of relying on the tolerance.

Byte pins and the engine-version rule:

- Searched `native/tests` (fixtures and module fixtures), `native/apps/cryostudio/goldens`, `docs/design/e16-*.json`, `docs/design/e16-adaptive-cartesian-status.md` and every test that reaches the Adaptive channel path (`prepareAdaptiveChannels` or `solveAdaptiveChannels`, called from `adaptive_plate.cpp` and `coupled/src/adaptive_station.cpp`). Nothing pins an Adaptive channel result byte for byte. The `curved-cavity` workload behind the E16 hashes (`e16-cpu-workload-evidence.json`, `e16-gpu-performance-observations.json`, `scripts/native/qualify-e16.ps1`) resets `channels`, so it never runs `curvedCenterline`, and its input and result hashes cannot move.
- Bitwise comparison (every centreline coordinate, axial edge, bin area, bin wall area, exchange area, `L`, and a full single-phase solve's `T_{max}` and mixed exit enthalpy), original against this change: the curved duct at four resolutions and two offsets is identical in emulated x87, and the straight and parallel box cavities are identical in both binary128 and emulated x87. In binary128 the original refuses the curved ducts, so there is nothing to compare. Between formats, this change's curved centrelines differ in 24 coordinates by one `double` ulp from binary128 to x87, which is P2's subject, not P1's.
- No version constant was bumped. The repo's rule names `CYCLE_ENGINE_VERSION` and `E1_ENGINE_VERSION` with regeneration of the web goldens, and neither covers this path: the web engine has no Adaptive channel code, and `E1_ENGINE_VERSION` is stamped by the uniform channel path. The Adaptive path stamps `AdaptivePlateField::algorithmVersion` (`"adaptive-hmm-0.1.0"`, `native/libs/core/include/cryo/adaptive_field.hpp`). The x87 comparison says the repo's Windows results do not move, but for other curved CAD channels the orientation change can move a section point by one `long double` ulp and occasionally a published centreline value by one `double` ulp, and geometries that used to be refused are now accepted. Whether that warrants an `algorithmVersion` bump is for [F] or the owner, alongside the engine bumps another step is making.
- To re-record on the Windows machine: nothing is known to need it. Run the native battery there after P1 and P2 merge, as the kickoff already lists. If any Adaptive channel output turns out to be pinned on a path this search missed, that is what to re-record.

Gate commands and results:

- `ctest --test-dir native/build/dev-linux-gcc -R 'plate::adaptive_channels' --output-on-failure` before the change: `0% tests passed, 1 tests failed out of 1`. After: `1/1 Test #84: plate::adaptive_channels ......... Passed`, printing `ruled square, amplitude 0.0015: centreline points=258, worst centroid error=1.73472e-18 m`, `ruled square, amplitude 0.002: ... worst centroid error=0 m` and `planar diamond: ... worst centroid error=1.73472e-18 m`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native`, first run: `99% tests passed, 1 tests failed out of 243`; `cryostudio::region_editor_model` failed on the run and on the serial re-run with "the scan found the header's constants (a wrong path would find none)". Cause, unrelated to P1: that test finds `plate_warning_codes.hpp` through `__FILE__`, and its object, built when the worktree was set up, came through ccache with the wrapper's `CCACHE_BASEDIR`, which rewrites the source path to `../../apps/cryostudio/tests/region_editor_model_test.cpp`. That path does not resolve from the test's working directory. The source was unchanged. After recompiling that one object without `CCACHE_BASEDIR` (the binary then embeds the absolute path), the test passes. Every worktree built through the wrapper can hit this; it is reported to the orchestrator.
- Same command, second run: `100% tests passed, 0 tests failed out of 243`, `native ctest gate PASSED`, `plate::adaptive_channels ... Passed 1.71 sec`. Third run, on the committed source after a comment-only edit: `100% tests passed, 0 tests failed out of 243`, `plate::adaptive_channels ... Passed 1.74 sec`, `native ctest gate PASSED`. The 29 disabled `spirv_current` tests are not counted, as at baseline.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5`: `[763/763] Linking CXX executable apps/cryoparity/cryoparity.exe`, `wincross compile check PASSED`; re-run on the committed source, `[146/146]` incremental steps, `wincross compile check PASSED`. Compile and link only; nothing executed.
- `gates:web`: not run. No file under `src/`, `validation/`, `scripts/` or the package files changed.

Not executed here: the battery on the Windows machine (x87 is emulated only in `sectionAt`, while `prepareAdaptivePlate`'s own `long double` tolerances in `adaptive_geometry.cpp` still run in binary128 here, so whether the three new swept ducts and the L-section duct prepare on Windows is unchecked; that is P2's territory).

### 1C.1 — Stamp plumbing (2026-11-17, branch `agent/e17/1c.1-stamp-plumbing`, PR opened by the orchestrator)

Built on `agent/e17-e18-integration` at `1b864f5` in worktree `/home/jiachengliu/cryo-wt/lane3`, preset `dev-linux-gcc`.

The brief's three checks, run before building on them:

- ResultProvenance member count. A brace-initialization probe (`T{AnyInit...}` with `template<class T> operator T&() const&&`) gives 8 with GCC 13.3 aarch64 and with mingw-w64 GCC 13 (`-fsyntax-only`), and 4 on a control struct of `int`, `std::string`, `std::optional<std::string>` and `std::vector<int>`. The pin is a `static_assert` in `export_stamp_test.cpp`. MSVC is not checked here.
- Headers. `cryostudio_export_stamp_test` links `cryo_app` and `cryo_plate`; `cryo_plate` links `cryo_cycle` PUBLIC, so `cryo/plate/channels/couple.hpp` (E1), `cryo/plate/channels/singlePhase/couple.hpp` (E7-SP native), `cryo/plate/transient.hpp` (E9), `cryo/plate/adaptive_plate_transient.hpp` (E16) and `cryo/cycle/constants.hpp` all compile in it. The target builds on both compilers.
- Token uniqueness. `startEngineJob` mints `{kind, nextGeneration}` and post-increments one counter shared by both job kinds. The counter lives in the one `AppState` the shell owns and nothing resets it (`grep nextGeneration` finds only `engine_coordinator.hpp`). So every token AppState admits is unique, across kinds as well. 2E's sweep tokens come from 2E; `admitWithFingerprint` refuses a token already pending.

Commands and the output relied on:

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache` printed `cryo: CRYO_GIT_SHA = 1b864f5ea35bc5d9d9d05def2627cfb03cf21b99` and `cryo: CRYO_APP_VERSION = dev`. In this git worktree `.git` is a file; `git -C native rev-parse HEAD` resolves through it to the branch head, as in a normal clone.
- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(export_stamp|window_async_controller|plate_cli_json)' --output-on-failure`: 3 of 3 passed. The export_stamp binary prints `build identity: Cryo Studio dev (1b864f5ea35b) (commit 1b864f5ea35bc5d9d9d05def2627cfb03cf21b99)`.
- The ledger cases were checked against two deliberate faults in a scratch build (binding disabled; oldest-first eviction ignoring expired owners). Each made `cryostudio::window_async_controller` fail. The source was restored before the gates.
- Byte identity of the dumps: a scratch program dumped `canonicalPlateInputJson` and `canonicalPlateLoopSpecJson` (the sample plate plus a source component) once with `plate_cli_json.cpp` from `1b864f5` and once with this step's file. Output: `cmp` equal, SHA-256 `6c680b469ca295a3b71c3306d2013007e503e988da1bd250a88e61ced87b07b1` for both (41670 bytes). `cryostudio::workshop_e2e` byte-compares the Workshop hash pins against the committed fixture and passes.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native`: `native build OK`, `99% tests passed, 1 tests failed out of 244`, `baseline exception still failing (expected on this platform): plate::adaptive_channels`, `native ctest gate PASSED`. In that run `cryostudio::export_stamp`, `cryostudio::window_async_controller`, `cryostudio::plate_cli_json`, `cryostudio::workshop_e2e`, every `cryostudio::plate_e2e_*`, `cryostudio::legacy_plate_cli`, `cryostudio::transient_cli` and `cryostudio::transient_golden` passed.
- The first gate run also failed `cryostudio::region_editor_model` ("the scan found the header's constants"). That test finds its header from `__FILE__`. Its object in this worktree was built at 05:10, before this step began, through ccache with `CCACHE_BASEDIR` set, which makes `__FILE__` relative. Recompiling that one object with `CCACHE_DISABLE=1` gave an absolute `__FILE__`, and the test passed in the second gate run above. No source changed. Any worktree whose object comes from a `CCACHE_BASEDIR` compile can hit the same failure.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3`: `wincross compile check PASSED`. The log shows `build_info.cpp`, `export_stamp.cpp`, `submission_fingerprint.cpp` and both test targets compiled.
- `npm run gates:web`: not run. No file under `src/`, `validation/`, `scripts/` (other than `release.ps1`) or the package files changed.

Recorded, accepted (differences from the spec text, none changing the design):

- The two definitions are a source property of `build_info.cpp` (`set_source_files_properties`), not `target_compile_definitions` on `cryostudio`. They reach `build_info.cpp` in `cryostudio` and in the export_stamp test target, and a new commit recompiles one file instead of the whole app.
- The fingerprint string is `fnv1a64:<16 hex>`, the exact `input_hash` value in the draft `docs/export-formats.md`.
- `engineStamp(PlateLoopResult)` returns the loop's own `engineVersion`. A second overload, `engineStamp(loop, station)`, returns `plate-loop=<v>;<station stamp>`, the draft's rule for a loop run's plate tables.
- `stampLines(stamp, tableId)` takes the table id, so its pairs are the draft's whole stamp block in order. `buildIdentityStamp()` and `meshDescriptor()` are the names chosen for the build-identity fill and the mesh descriptors, which the spec leaves unnamed.
- The ledger kind is `RunLedgerKind {Cycle, Plate, PlateLoop}`. Pending entries are `RunLedgerEntry {token, kind, fingerprint, sweep}`. `publishedFingerprint` takes `std::shared_ptr<const void>`, so a plate, loop or cycle owner all convert to it.
- A new admission also replaces a pending entry with the same token. It does not drop an older same-kind entry whose completion the running `advance()` call is consuming, so that entry stays readable until the call ends.

Not executed here: `scripts/native/release.ps1` (Windows only, consequence 2). Its edit passes `-DCRYO_APP_VERSION=$Version` to both `cmake --preset` calls, and is unrun until the owner's release lane.

Review fixes (2026-11-17, after the approve verdict on `84e100c`):

- The kickoff checkbox for 1C.1 is back to `[ ]`. The brief's file list does not include `docs/PLAN-E17-kickoff.md`; the orchestrator ticks it at merge.
- `submissionFingerprint` serialises its envelope (and the coolant-fluid round trip) with `error_handler_t::replace`. That first fix did not cover plate-loop runs: `canonicalPlateLoopSpecJson` still re-parsed the secondary block (fluid, lines, pump, sink) through strict `dump()` calls. See the round-2 fixes below for the rest.
- `admitUserRun` no longer removes a sweep-owned entry with the same token. 2E must draw sweep tokens that AppState never mints; this stays open in the spec's Not verified list. The first fix used an `assert` for this; round 2 below replaced it.
- Recorded, accepted (review notes, no change): the mesh buffers are hashed without length framing, as the draft `docs/export-formats.md` step 1 specifies (a contract change for the spec owner before any `input_hash` is pinned); the six-entry published ledger is shared by cycle, plate and loop owners, as the spec's capacity rule says; the UI-thread fingerprint time on a 2-million-triangle import is not measured and is carried to gate γ.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native`: `native build OK`, `99% tests passed, 1 tests failed out of 244`, `baseline exception still failing (expected on this platform): plate::adaptive_channels`, `native ctest gate PASSED`. `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3`: `wincross compile check PASSED`.

Review fixes, round 2 (2026-11-17, after the approve verdict on `1b8892e`):

- `canonicalPlateLoopSpecJson` now re-parses the four secondary-block writers (fluid, lines, pump, sink) through `dump(-1, ' ', false, error_handler_t::replace)`. With this and the round-1 change, invalid UTF-8 in a coolant fluid's `name` or `label` no longer throws at admission, for plate and for plate-loop runs. For valid UTF-8 the bytes equal the strict `dump()`, so no `--dump` output changes. In the gate run below, `cryostudio::plate_cli_json`, `cryostudio::workshop_e2e` and every `cryostudio::plate_e2e_loop_secondary_*` passed unedited.
- `admitUserRun` no longer relies on an `assert`. That check was compiled out under `-DNDEBUG`, which `dev-linux-gcc` and `release.ps1` both use. Now, in every build type, a user admission whose token a sweep entry already holds still supersedes older same-kind user entries. It keeps the sweep entry and records no entry of its own. So the run binds nothing, its exports stamp `unavailable`, and `pending_` never holds two entries under one token. 2E's sweep tokens must still never come from AppState's counter (Not verified, as before).
- New tests. `export_stamp_test.cpp` `invalidUtf8Labels`: a `PlateRunRequest` coolant label and a `PlateLoopRunRequest` secondary-fluid label containing `\xff` both fingerprint without throwing, and a valid secondary label still changes the hash. `window_async_controller_test.cpp` `ledgerSweepTokenCollision`: a sweep entry holds the token AppState mints next. The user run is admitted and accepted, and the test checks four things. The sweep entry keeps the token. The user result binds nothing. The sweep entry survives `advance()`. After a single `releaseLedgerEntry`, no entry is left. With the two source files reverted to `1b8892e` in a scratch build, both tests fail: `FAIL: a PlateLoopRunRequest secondary fluid label with invalid UTF-8 does not throw` and `FAIL: ledger collision: the colliding user run binds nothing (its exports stamp unavailable)`. They pass with the fix, and the source was restored before the gates.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native`: `native build OK`, `99% tests passed, 1 tests failed out of 244`, `baseline exception still failing (expected on this platform): plate::adaptive_channels`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261117-055809.log`). `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3`: `wincross compile check PASSED`.

### P2 — `long double` and epsilon audit (2026-11-17, branch `agent/e17/p2-long-double-audit`, pull request opened by the orchestrator)

Built on `agent/e17-e18-integration` at `32c63f8` in worktree `/home/jiachengliu/cryo-wt/lane5`, preset `dev-linux-gcc`. The audit, with one row per site, the fixes and the residual risks, is [e17-long-double-audit.md](e17-long-double-audit.md). Code commit `be1aff3`; this entry is the docs-only evidence commit after it.

Inventory: `long double` was used only in `libs/plate/src/adaptive_geometry.cpp`, `libs/plate/src/adaptive_channels.cpp` and `libs/conduction/src/adaptive_mesh.cpp` (plus two comments in `thin_features`). Every arithmetic site was classified width-dependent. No `L`-suffixed literal, `numeric_limits<long double>` or `long double` libm call exists elsewhere under `native/libs` or `native/apps`.

Measurement (scratch harness outside the repo, `/tmp/claude-1000/-home-jiachengliu/e9e91850-8b21-486d-ad81-fdb6115caf12/scratchpad/p2-audit/`). The three files were compiled with `long double` aliased to binary128, to emulated x87 (Boost `cpp_bin_float<64>` with x87's exponent range), to `double` and to the new double-double, and linked ahead of the worktree libraries into the 69 test executables that contain them. That gives 112 ctests, each logging hashes of every geometry, channel and mesh result, plus an 80-case probe of rotated and translated procedural meshes.

- Original code, corpus: all 112 pass in every format. Against binary128, x87 changes 7 of 14 channel records (centreline only). `double` changes 15 geometry records (normals) and 11 channel records (centreline, axial edges, bin and exchange areas; `L` by up to 22 ulps, `cadVolume` by up to 5).
- Original code, probe: x87 changes 4 of 80 outcomes and `double` changes 9. A Waterblock rotated by `(10^{-3}, 2\times10^{-3}, 3\times10^{-3})` rad prepares on binary128 and is refused with "Surface triangles intersect beyond their permitted shared edge/vertex." on x87 and `double`. The cause is line 117's shared-vertex excuse: `|1-t|` came out at 906 to `1.1\times10^{5}\,eps` in `double` and `6.3\times10^{4}` to `2.3\times10^{5}\,eps` in x87, where the exact value is 0.
- Domain anchoring search: of 4 million near-lattice CAD minima, the published `domain.min` differs from binary128 by one ulp in 133 cases on x87 and 452,324 on `double`. Double-double differs in none.
- Refinement threshold search (`exceedsTarget`): x87 and `double` disagree with binary128 at constructed near-threshold targets. The new exact rule equals binary128 on all 74,231 targets searched.
- Double-double accuracy against a 400-bit reference, 2,000,000 operand pairs: at most `1.30u^2` (+), `1.32u^2` (−), `1.83u^2` (×), `1.58u^2` (÷), `2.37u^2` (√), with `u=2^{-53}`. The bound used is `16u^2=2^{-102}`.
- First pass (before review): the production sources, run through the same logging, were identical to the original binary128 build on all 387 corpus records then present and on all 135 probe records. The review showed that this agreement did not extend to small rotations; see the review fixes below.

Mutation runs: the original source in each format, linked with the new tests.

| Test | binary128 | x87 | `double` | this change |
| --- | --- | --- | --- | --- |
| `plate::adaptive_geometry` (rotated Waterblock prepares; rotated cylinder never `SelfIntersection`; `DoubleDouble` checks) | pass | FAIL (Waterblock, cylinder) | FAIL (Waterblock, cylinder) | pass |
| `plate::adaptive_channels` (curved centreline points are the correctly rounded section centroids) | pass | FAIL (3 points) | FAIL (250 points) | pass |
| `cpu::adaptive_mesh` (two near-threshold 4 mm cubes refine to 512 cells) | pass | FAIL (second cube) | FAIL (both) | pass |

Version: `AdaptivePlateField::algorithmVersion` moves to `adaptive-hmm-0.1.1`, the single bump for P1 and P2. `git grep` finds no test, fixture or golden pinning `adaptive-hmm-0.1.0`. `export_stamp`, `plate_cli_json`, the results panel and the plate provenance read the field. The P1 entry above, spec 2D and the E16 evidence files keep `0.1.0` as records.

Gate commands and results (on the committed code, `be1aff3`):

- `ctest --test-dir native/build/dev-linux-gcc -R 'adaptive|e16|geometry' -j 6` before the commit: `100% tests passed, 0 tests failed out of 17`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native`: `native build OK`, `100% tests passed, 0 tests failed out of 245`, `native ctest gate PASSED (log: /home/jiachengliu/cryo-wt/lane5/.gate-logs/native-ctest-20261117-073718.log)`. In that run `plate::adaptive_channels` passed in 1.28 s, `plate::adaptive_geometry` in 0.64 s, `cpu::adaptive_mesh` in 0.01 s and `cryostudio::e16_defaults` in 59.67 s.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5`: `[583/583] Linking CXX executable apps/cryostudio/cryostudio_design_lower_jet_test.exe`, `wincross compile check PASSED`. The log shows `adaptive_mesh.cpp`, `adaptive_geometry.cpp`, `adaptive_channels.cpp` and their tests compiled with mingw-w64. Compile and link only; nothing executed.
- `gates:web`: not run. No file under `src/`, `validation/`, `scripts/` or the package files changed.

Not executed here: the battery on the Windows machine, and the `native-msvc` check. x87 and `double` were emulated, not run. The cost against hardware x87 on Windows is bounded by the plain-`double` measurement below, not measured. To re-record on Windows after P1 and P2 merge: run the native battery, and treat any locally kept Adaptive output (exports, Adaptive `--dump-plate-json`, an E16 `qualify-e16.ps1` summary) as superseded by `adaptive-hmm-0.1.1`. Curved-channel centrelines there can move by one `double` ulp, and rotated CAD that x87 refused can now prepare. Nothing in the repo is byte-pinned to these values.

#### P2 review fixes (2026-11-17, [F] ruling 21)

The review found that the shared-vertex excuse `|t| \le 4\,eps` or `|t-1| \le 4\,eps` assumed double-double computes the crossing parameter `t` exactly; it does not, and neither did binary128 (17 of 180 rotated Waterblocks falsely refused in binary128, 23 in double-double). [F] ruling 21 accepted double-double and set two conditions: an exact sign for the excuse, and a measured cost. Code commit `c8d3a30`; this entry is the docs-only evidence commit after it.

- Fix: `incidentOverlap` decides an edge incident to the shared vertex by an exact orientation sign (off the target's plane it touches only at the shared vertex; in the plane it overlaps iff it lies in the target's closed corner), and two triangles sharing an edge by exact coplanarity and an exact fold sign. The T-junction collinearity test falls back to the exact signs when a coordinate difference is not one double. The signs come from `detail::Expansion` (Shewchuk's nonoverlapping expansions) in `double_double.hpp`. Derivation in the code comments and the audit.
- Wide probe (`/tmp/claude-1000/-home-jiachengliu/e9e91850-8b21-486d-ad81-fdb6115caf12/scratchpad/p2-audit/fix/`): nine fixtures, rotations of `10^{-8}` to `10^{-2}` rad about x, y, z and random axes, offsets up to 100 m, 2,394 preparations per build. Valid solids refused as self-intersecting: old binary128 26, emulated x87 101, `double` 162, first pass 32, this change 0. The reviewer's 180-case probe: 0 (was 17, 23 and 74). Against binary128 the only outcome changes are those refusals (12 now prepare, 14 rotated cylinders are refused as unresolved at the requested resolution); every other preparation is bit-identical.
- Remaining refusals on the probe, identical in every build: 989 open-edge refusals on the five T-junction fixtures, where rotation and float rounding move the T-junction vertex up to `1.9\times10^{-9}` m off its edge (a real crack, never healed), and 165 unresolved-at-resolution refusals (28 prepare at half the minimum cell). Recorded in the audit with examples.
- Corpus rerun (112 ctests, instrumented): 417 records, 409 bit-identical to the binary128 build; the 8 that differ are the four new small-rotation test cases, which binary128 refused.
- Tests added: the Waterblock rotated by `10^{-8}` to `3\times10^{-5}` rad about two generic axes prepares with the axis-aligned topology (fails on binary128 4 of 12, x87 11, `double` 12, first pass 5); four bipyramids crossing beyond a shared vertex or folded over a shared edge are refused with the expected triangle pair (fail when the shared-vertex or shared-edge test is mutated away). The curved-centreline reference in `plate::adaptive_channels` is now an exact expansion bracket, not a double-double evaluation; it still fails on x87 (3 points) and `double` (250).
- Cost (min of three interleaved runs; other worktrees loaded the machine): Adaptive geometry preparation on the E16 benchmark workloads is 211.0 ms against 29.1 ms for the old code in hardware `double` (`sample-e0`, 7.24 times), 9.2 against 2.3 ms (`contact-assembly`) and 24.5 against 7.7 ms (`curved-cavity`); automatic runs are 4.67 against 3.18 s (`sample-e0`, 1.47) and 0.283 against 0.134 s (`curved-cavity`); `cryostudio::e16_defaults` is 57.3 against 54.2 s (Waterblock 27.4 against 27.5 s, pots up to 1.57 times). The predicates take 43%, 30% and 4% of those runs' samples; ray casting, the nearest-normal search and the triangle–box test dominate, the exact excuses take 0.05%. E16 budgets (60 s pots, 45 s Waterblock, recorded 41.1 s on Windows) keep their margin. A filtered predicate in `Geometry::ray`, `nearest`/`triangleDistance` and `triangleBox` would recover the preparation cost; reported in the audit, not built.

Gate commands and results (on the committed code, `c8d3a30`):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native`: `native build OK`, `100% tests passed, 0 tests failed out of 245`, `native ctest gate PASSED (log: /home/jiachengliu/cryo-wt/lane5/.gate-logs/native-ctest-20261117-103137.log)`. `plate::adaptive_geometry` passed in 1.19 s, `plate::adaptive_channels` in 1.27 s, `cpu::adaptive_mesh` in 0.01 s, `cryostudio::e16_defaults` in 58.06 s.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5`: `[150/150] Linking CXX executable apps/cryostudio/cryostudio_e16_defaults_test.exe`, `wincross compile check PASSED` (log `.gate-logs/wincross-20261117-103240.log`, which shows `adaptive_geometry.cpp`, `adaptive_channels.cpp` and both tests compiled with mingw-w64). Compile and link only.
- `gates:web`: not run. No file under `src/`, `validation/`, `scripts/` or the package files changed.
