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
| P1 | Platform · Curved-section crossing orientation (fixes `plate::adaptive_channels`) | [O] | NOT STARTED | Diagnosis recorded in the evidence log below. |
| P2 | Platform · `long double` and epsilon audit | [O] | NOT STARTED | — |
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
