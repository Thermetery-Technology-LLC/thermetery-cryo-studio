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
| 1A.1 | α · Document key and newDesign in AppState | [S] | IN REVIEW | `app::document_revision` passes (tests 1, 2 and 3 plus 22 mutation rows, each `documentDirty() == (serializeDesign() != baseline bytes)`); native battery 243 of 244 pass, `plate::adaptive_channels` the one baseline exception; wincross passes. `gates:web` not run (no web file changed). |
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
| 1C.1 | γ · Stamp plumbing | [O] | NOT STARTED | — |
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

### 1A.1 — Document key and newDesign in AppState (2026-11-17, branch `agent/e17/1a.1-document-key`, pull request opened by the orchestrator)

Built on `agent/e17-e18-integration`. Changed files: `native/libs/app/include/cryo/app/app_state.hpp`, `native/libs/app/src/app_state.cpp`, `native/libs/app/src/graph_io.hpp`, `native/libs/app/src/graph_io.cpp`, `native/libs/app/tests/document_revision_test.cpp` (new), `native/libs/app/CMakeLists.txt`, and the two E17 documents. No UI file, no web file, no existing test was edited, and `serializeDesign` output is unchanged (the existing save and round-trip tests pass unedited).

Commands and the lines relied on:

- `cd native && cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache` then `ninja -C build/dev-linux-gcc -j 8 app_document_revision_test`: builds with `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::document_revision' --output-on-failure`: `1/1 Test #149: app::document_revision ... Passed`.
- Test sensitivity check (scratch edit, reverted): with `documentDirty()` forced to return false the test printed `FAIL: a move to P1 reads dirty`, `FAIL: the committed plate edit reads dirty` and a `FAIL: <family>: documentDirty() equals (serializeDesign() != baseline bytes)` line for every mutating family.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `native build OK`, `99% tests passed, 1 tests failed out of 244`, `baseline exception still failing (expected on this platform): plate::adaptive_channels`, `native ctest gate PASSED`. `app::document_revision`, `app::app_state`, `app::geometry_document`, `app::graph_io`, `app::workshop_state`, `app::project_file_io` and the design round-trip tests passed with no edit.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED`.
- `npm run gates:web`: not run, no file under `src/`, `validation/`, `scripts/` or the package files changed.

Review round (2026-11-17, [F] rulings): (1) a freshly constructed `AppState` now reads clean, because the constructor ends with `markDocumentSaved()`; `documentKey()` reads only `nodes`, `edges`, `ambient`, `workshop` and `plate`, all initialised before the constructor body, needs no engine or props, and serializes a few hundred bytes for an empty design. Nothing else in the tree constructs an `AppState` and then reads `documentDirty()` (it has no caller outside `document_revision_test`), and the full battery passes. Test 1 now asserts fresh is clean, an edit is dirty, `markDocumentUnsaved` is dirty and `markDocumentSaved` is clean. (2) Test 3 now grows `nodeCounter_` before `beginRunPlate`, captures the revision just before `newDesign`, and carries a control (same state, no `newDesign`: the late `finishRunPlate` returns true). With the `newDesign` call commented out in a scratch build, test 3 failed on every post-`newDesign` check (late finish accepted, result published, serialization differs, revision not increased, node counter not reset). (3) `testGeometryAddressReuse` builds mesh A and mesh B by placement new at one address, releases every owner of A, imports B under the same name, asserts the address and the key strings are equal, and asserts `documentDirty()`. With the `expired()` check disabled in a scratch build it failed with `FAIL: a different mesh at a recycled address reads dirty`. Both scratch edits were reverted before the commit.

Recorded, accepted: the spec's tie, `documentDirty()` equals (`serializeDesign()` != the bytes at the last save), holds from a just-saved state for every mutation family, which is what test 2 proves. It does not hold in general. `serializeDesign` is const but patches the backing document in place, so a serialize between edits can normalise tokens: an integer `300` rewritten as a double, a deleted and re-added node moving to the tail of the node array, workshop junk dropped. The bytes then differ while the key is equal, and every such difference is non-semantic. Also `graphKey` spells non-finite numbers, so the key is stricter than the bytes there. [F] ruling: the document key defines "modified"; byte equality is the test oracle from a just-saved state only. The question is carried to the phase-1 adversarial review, and 1A.4 (autosave) is where it becomes reachable.

Gates after the review round, run on the committed tree (`bba1511`): `gates.sh ... native`: `native build OK`, `99% tests passed, 1 tests failed out of 244`, `baseline exception still failing (expected on this platform): plate::adaptive_channels`, `native ctest gate PASSED`; `wincross.sh`: `wincross compile check PASSED`; `gates:web` not run (no web file changed).

Review round 2 (2026-11-17): test 3's "no derived plate state survives" check was vacuous for `plate.bodies` and `plate.lastCompletedResult`. `makeInFlight` now imports a two-component mesh (so `plate.bodies` is non-empty) and completes one earlier plate run (so `plate.lastCompletedResult` is set), asserting both before the in-flight run begins. Scratch mutations, each reverted: removing `plate.bodies.clear()` from `newDesign` fails with `FAIL: no derived plate state of the old document survives`; removing `plate.lastCompletedResult.reset()` from `resetForDocumentReplace` fails with the same line. Gates after this round, on the committed tree (`c94195a`, test file only): `gates.sh ... native`: `native build OK`, `99% tests passed, 1 tests failed out of 244`, `baseline exception still failing (expected on this platform): plate::adaptive_channels`, `native ctest gate PASSED`; `wincross.sh`: `wincross compile check PASSED`; `gates:web` not run. Two review notes were left as they are: the `documentDirty` and `markDocumentSaved` header comments (a comment-only header change needs [F]'s agreement; the phase-1 adversarial review carries the key-versus-bytes question) and the non-finite string spelling in `graphKey` (cannot collide for any typed `PartData` field today; 1B should revisit if its key covers free-form strings).

Mutation families in test 2 (each from a saved baseline, equality checked in both directions and the byte change asserted so no row is vacuous): addPart, moveNode, deleteNode, updateNodeData, deleteEdge, clearGraph, workshop route write, setAmbient, setEdgeLine, workshop transform write (existing and new node), load-rect edit, component rename, importPlateMesh (empty plate and replacing a mesh), transient profile edit on a labelled source, plate.loop edit, voxelSize, solveFor toggle, view and selection, a published plate result, and an input-revision bump. The last four change no saved byte and leave the design clean. Every family held; none needed a special case.

Environment note, not a code defect: the first gate run reported `cryostudio::region_editor_model` failing ("the scan found the header's constants"). That test opens a header through `__FILE__`, and `gates.sh` sets `CCACHE_BASEDIR`, which makes ccache turn `__FILE__` into a path relative to the build directory, so the test could not find the header from ctest's working directory. The object had been rebuilt because `app_state.hpp` changed. Recompiling that one object with `CCACHE_DISABLE=1` made the test pass, and the gate was re-run clean. Any step that changes a header included by `region_editor_model_test` and builds through `gates.sh` on a cold cache can hit the same thing.

Not executed here: nothing in this step is Windows-only; the new code has no `_WIN32` branch, and the cross build compiles it.
