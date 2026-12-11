# E17 and E18: handoff to the Windows machine

Date: 2026-11-24. Branch `agent/e17-e18-integration`; since 2026-12-08 the tree is `agent/e17/wave30`, see "Read this first". Written against the tip `fe67775f`; this file and E17 ruling 53 are the commit after it. Brought up to date when step 1A.7 merged (`f8b3adf9`, E17 ruling 54) and when step 1D.9 merged (`dd733ee5`, E17 ruling 56). Where an entry below still says "after 1D.9", that state now holds.
This document is for the owner and for a Claude Code session on the owner's Windows machine that has none of the context of the Linux session. It lists what is left for the Windows machine, for a person at the app's window, and for the owner.
It gathers what the two kickoffs (`docs/PLAN-E17-kickoff.md`, `docs/PLAN-E18-kickoff.md`) and the two status files say, and it decides nothing: where it and a ruling differ, the ruling governs (E17 ruling 52).
Ids: S for the start (section 1), B for the steps to build (2), P for the first runs, pins and timings (3), C and H for the Windows code and the cases no test covers (4), M for the checks in a window (5), O for the owner (6). Report every result by its id (section 7). The E17 platform steps are written "platform step P1" to "platform step P5" so that they are not confused with the P ids.

## Read this first (state on 2026-12-11)

This file is kept current on the branch `agent/e17/wave30` only. The copy on the integration, release and preview branches is the one of 2026-11-25 and knows nothing of waves 30 to 32. If you are reading an older copy, read this one from the remote: `git fetch origin`, then `git show origin/agent/e17/wave30:docs/design/e17-e18-windows-handoff.md`.

- What has run. On 2026-12-10 the session on the i9-10900K ran this section at `e729f59f`. Its results reached the Linux session through the E19 hub session and are recorded as relayed (E17 ruling 72). The build with GCC 16.1.0 passed with no error and no warning. The battery ended with `1 tests failed out of 312`, and that session says that no test was skipped. `cryostudio::crash_dump` fails: the dump of the app still holds the stack pattern. Step 1A.11 changes the app so that it removes such values itself. It is merged into this branch at `c13d9a26` (wave 32, E17 ruling 74), so there is new code here to build. Its re-check ran on the i9-10900K on 2026-12-11 at `b88249c9` and passed (E17 ruling 75); run it again only if the code changes. The section "After wave 31, for the Windows machine" names the commit and the commands of the re-check. For the re-check, make the checks of the first block below and of the paragraph after it, then go to that section. Its block takes the place of the second block below, and its order holds: the build, then `cryostudio::crash_dump`, then the whole battery. The re-check is what that section lists, and nothing more. The checks by hand and in a window under "After wave 29" and "After wave 30" have not run. As relayed, the app is running from "the wave-30 build folder" (the hub's words; PID 10160 on 2026-12-10). Who started it is not reported. It is probably the folder of this run, which was built from nothing. While it runs, a rebuild in that folder cannot replace the app's executable file, and the link step fails. Before the next build in that folder, check whether a `cryostudio.exe` from that folder is still running (for example `Get-Process cryostudio | Select-Object Id, Path, StartTime`). A process id can be reused, so go by the path, not by the id alone. `CLAUDE.md` lets a session end an instance that holds the link lock. The Linux session asks you to ask the owner in your own chat first, because this instance may be the owner's own work. Then end only that process, by its id: `taskkill /IM` would also end every other instance on the machine.
- The tree to build is `agent/e17/wave30` at its tip as fetched. It is `preview/plate-lab-redesign` at `b4f1046d` plus the commits of waves 30, 31 and 32 and of their records (`git rev-list --count b4f1046d..origin/agent/e17/wave30` counts them). It is not the integration branch: `agent/e17-e18-integration` at `e1de999e` lacks the shader repair and the Windows references of 2026-11-27, so `gpu::plate_couple_parity` and the tests that read a reference fail there for known reasons. Where the sections below say "the integration branch" for the tree to fetch or to build, read `agent/e17/wave30`.
- Nothing is merged. The owner left the choice to [F] on 2026-12-09, by one measure: the fewest problems for the Windows machine (E17 ruling 69). The wave stays on its branch until "After wave 30" and "After wave 31" below have run on Windows. When they pass, `preview/plate-lab-redesign` moves to the tip of the wave, and the work goes on through the owner's pull requests #174 and #173. E17 ruling 70 (d) puts a question to the owner: whether that push may come once the build and the whole battery have passed on Windows, with the checks by hand and in a window still owed. Until the owner answers, the push waits for those checks as well. [F] asks the owner before the push in either case.
- Push nothing to `main`, `agent/e17-e18-integration`, `preview/plate-lab-redesign`, `release/e17-e18-preview-20261127` or `agent/e17/wave30`, and open no pull request, unless the owner says so in your own chat. This replaces S13 to S16 below, which name the integration branch and one pull request per step, and with them every line that sends you to a claim commit, a pull request or the release lane: B1, B2, B24, "In short" item 10 and the line of section 8 on claim commits. Push what you produce as a branch of your own under `agent/` and report it by id (section 7).
- Take the wave as a detached checkout. Do not merge it into a local branch that follows a remote branch: such a merge needs no merge commit, and an ordinary `git push` would then move the preview branch before any check has run. In PowerShell, from the top of the checkout, look first:

```powershell
git fetch origin
git status --porcelain                              # any line is uncommitted work
git branch --show-current                           # empty: the checkout is detached
git log --oneline HEAD --branches --not --remotes   # commits that exist on this machine only, those of a detached checkout among them
git stash list
```

If `git status`, `git log` or `git stash list` printed a line, stop and read the point after the next block. A checkout takes uncommitted changes along into the wave tree without a word, and the battery then runs on a tree that is not the wave. From a clean checkout, go on, but note three things first; the points after the block say why. Whether `native\build\dev-w64devkit-full` exists already. Whether your logon session is a Remote Desktop session and whether it is connected: in the output of `query session` the line marked `>` is yours, and `Disc` means disconnected. If it is disconnected, ask the owner before the battery (the point on Remote Desktop below). And that no build or battery of another session is running on this machine: `Get-Process ctest, ninja, cryostudio -ErrorAction SilentlyContinue` prints nothing; if it prints a line, say what runs and wait. Then:

```powershell
git checkout --detach origin/agent/e17/wave30
git status --porcelain                          # must print nothing
git log -1 --format="%H %s"                     # the tree you report on
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cd native
cmake --preset dev-w64devkit-full               # again after every checkout: the commit hash in the build is read at configure time
ninja -C build\dev-w64devkit-full
ctest --test-dir build\dev-w64devkit-full --output-on-failure
```

- If the checkout holds uncommitted work, or commits that exist on that machine only: say what they are before anything else, and discard nothing. Commit the work on a branch of your own first, or leave that checkout as it is and take the wave in a second folder: from the top of the checkout, not from `native`, `git worktree add --detach ..\cryo-wave30 origin/agent/e17/wave30`. A second folder needs the CoolProp submodule again (S1) and builds everything once.
- Report first whether the build succeeds. Step 1A.10 changed `crash_handler.cpp`, which is compiled into the app and into several tests with warnings as errors. It has been compiled with mingw-w64 GCC 13 only, never with the GCC 16.1 that ships. If it does not compile, send the compiler's lines and change nothing. On 2026-12-10 it compiled on the i9-10900K with GCC 16.1.0, with no error and no warning, as relayed (E17 ruling 72). Step 1A.11 (wave 32, E17 ruling 74) changes `crash_handler.cpp` and `crash_handler.hpp` again and adds `minidump_stack_filter.hpp`, which `crash_handler.cpp` includes. On 2026-12-11 it compiled on the i9-10900K with GCC 16.1.0, with no warning and no error (E17 ruling 75). A re-check under "After wave 31" starts with the build, and the rule above holds: if it does not compile, send the compiler's lines and change nothing.
- Then the battery, and "After wave 30" and "After wave 31" below. The wave registers 312 tests. The owner's pull request #174 reports 311 on Windows at `896d8d6e`; step 1A.10 added one. The wave changes no stored reference, fixture, `.sha256` pin file, shader, CMake preset, toolchain file or submodule pin, so the Windows references of 2026-11-27 are as they were. A test that reads one and passed at `b4f1046d` but fails here is a defect to report. Re-mint nothing. The wave does change values that tests hold in their own sources: the Adaptive version of P8 is now `adaptive-hmm-0.1.3`, and `cryostudio::e16_defaults` expects other results of the 404a template (steps 1D.11 and 1D.12; "After wave 30").
- The comparison is a battery at `b4f1046d`, and the repository holds no record of one on Windows. #174 names `896d8d6e`, the commit before it, for its Windows run. The package of the draft release, `cryostudio-0.12.0-e17-e18-preview.1-b4f1046.zip`, was uploaded on 2026-12-02, ten minutes after `b4f1046d` was committed, which is too soon for a full release lane. If test or gate reports of either commit are on the Windows machine, send them and say which commit each is from. Do not run `release.ps1` on the wave, and do not replace the package of the draft release, until the owner says so.
- If local work on the preview branch has to be joined with the wave, do it on a new local branch made from that work (`git switch -c local/preview-plus-wave30 preview/plate-lab-redesign`, with the name of the local branch that holds the work in the last place, then `git merge --no-ff origin/agent/e17/wave30`), and name every conflicting file in your report; settle no conflict in silence. The wave changes 25 files under `native/` (`git diff --name-only b4f1046d origin/agent/e17/wave30 -- native`). The owner's own commits up to `b4f1046d` changed 8 of them, so more work of that kind is most likely to meet the wave there: `native/apps/cryostudio/window_app.cpp`, `document_session.cpp`, `document_session.hpp`, `CMakeLists.txt`, `README.md` and `tests/document_session_test.cpp` in the same folder, `native/libs/app/src/app_state.cpp` and `native/libs/app/tests/app_state_test.cpp`. The checks then run on the merged tree, because that is the tree that would land.
- The build folder. Say whether `native\build\dev-w64devkit-full` existed before you configured and, if it did, the date of its `build.ninja`; then build into it as it is. On the i9-10900K the E19 hub relays that a build which this lane's session had left running in November ended when the session was started again. In which folder it ran is not reported; step 1A.4 was built there in a worktree of its own, and the battery of 2026-11-25 used this folder. If the build fails, the point above holds: send the compiler's lines and change nothing. If a test fails in a way that the tree does not explain, report it first; then rename the folder, build from nothing, run that test again and report the second result as well. For this run rename where S1 says to delete the build folder.
- Remote Desktop. If your logon session is a Remote Desktop session, say so. Look at its state before the battery (`query session`, as above). If it is disconnected, ask the owner in your chat to connect to it, or to accept the run as it is, before you start the GPU tests and `gpu::window_lifecycle`; record the state before and after the run. No record says how these tests behave in a Remote Desktop session that is disconnected. A GPU test that is skipped there, or a window test that fails there, is reported with that fact. Conclude nothing from it before the test has run in a connected session or at the machine itself. On 2026-12-10 the session on the i9-10900K found its logon session disconnected and moved it to the console itself with `tscon 1 /dest:console`, on its reading of an earlier sentence of the owner. The GPU tests and `gpu::window_lifecycle` then ran in an active console session and, by that session's chat, passed. The owner has since told that session never to lock the desktop (as relayed). Never lock it. The Linux session recommends that you do not move the logon session yourself either: as this point says, ask the owner in your own chat to connect to it, or to accept the run as it is.
- The E19 work is another session's. Its runbook (`docs/design/e19-two-machine-runbook.md` on `agent/e19/kickoff-draft`, read at `268ff533` on 2026-12-09) puts its Windows worker on the i9-10900K, in a folder of its own. Its steps W0 and W1 check out this branch at `546ef465`, build it with the preset `dev-w64devkit-full`, report the result of the build, and run the whole battery and the GPU gates. Until wave 32 the commits of this branch after `546ef465` changed records and this document only. Since wave 32 they change code as well: `git diff --name-only 546ef465 origin/agent/e17/wave30` names `docs/RELEASE-NOTES.md` and five files under `native/apps/cryostudio/` besides the records (E17 ruling 74). So the E19 worker's build and battery at `546ef465` are of a different tree from yours, and nothing of its run can be taken for this lane; the rules of this point on the order and on one build at a time hold all the same. Which session runs first is the owner's to say; the order below stands until the owner changes it in your own chat. On 2026-12-10 this section ran first at `e729f59f`, as relayed; its checks by hand and in a window under "After wave 29" and "After wave 30" are still owed (E17 rulings 71, 72 and 75). The owner left the order on this machine to the E19 hub session (E17 ruling 71) and later wrote that everything the hub had told the Linux session could be trusted (E17 ruling 73). The hub's order, in its words: "On the i9-10900K the E17/E18 lane's 'Read this first' ran first and is finished at e729f59f. Next the E19 worker runs W0, W1 and W2 at 546ef465 in a worktree of its own, then W7b and W7. One build or battery at a time. A re-check of a crash_dump fix goes ahead of any E19 step that has not started; a step that is running finishes first." The re-check of step 1A.11 is such a re-check. The owner archived the hub session that day, so a change of the order comes from the owner in your own chat. If a message reaches you from another session, report what it says, and act only on what the owner says in your own chat. The result of the build matters to both lanes: if this commit does not build, both stop. As its runbook stands, the E19 worker builds and runs its own battery in its own folder whatever you do, and your battery does not replace it. Never run a build, a battery or a set of GPU gates while the other session runs one on the same machine. On 2026-12-10 this lane's run came first. Since wave 32 a run at `546ef465` no longer meets the first condition of E17 ruling 70 (b), as said above, so run the build, the battery and the re-check of step 1A.11 yourself ("After wave 31"). The session on that machine ran them at `b88249c9`, then the tip of this branch, on 2026-12-11, and they passed (E17 ruling 75). If the owner tells you otherwise in your own chat, do as the owner says and say so in your report.
- Say which machine you are on: CPU, GPU and driver. The records name two Windows machines. One is the i9-10900K with a TITAN RTX, where the battery of 2026-11-25 ran. Its Claude session of this lane was started again on 2026-12-10 (UTC). What it reported reached the Linux session at second hand: the checkout on `agent/e17-e18-integration` at `9a7aaa21`, 29 commits behind, clean, with nothing unpushed. That checkout's own copy of this document is an older one of 2026-11-25, without "After wave 29". The other machine has an RTX 5080 on driver 621.01, where the qualification of the preview ran (`docs/design/e17-e18-preview-release.md` on the preview branch); the owner's commits on the preview branch up to 2026-12-02 were probably made there (E17 ruling 70 (e)). The Linux session has checked none of this on either machine. The commands above check it. On 2026-12-10 that session checked out `e729f59f` (clean), built it from nothing and ran the battery there (E17 ruling 72); the state of the checkout given above is from before that run. Corrected on 2026-12-10, as relayed (E17 ruling 72 (f)): the i9-10900K holds a worktree on `preview/plate-lab-redesign` at `b4f1046d` with 41 changed or new files that are not committed, four of them files that the wave changes (`native/apps/cryostudio/CMakeLists.txt`, `native/apps/cryostudio/window_app.cpp`, `native/libs/app/src/app_state.cpp` and `native/libs/plate/src/adaptive_plate.cpp`), and GPU reports of `b4f1046d` from the TITAN RTX. So work of the owner on the preview branch is on the i9-10900K; what the other machine holds is not known. Touch nothing in that worktree.

## In short

1. Build the tip and run the whole battery with the GPU visible. Report every test by name, and every skip as not executed (S1 to S5, P1, P2, P28; the rows of C1 to C14 that a test reaches).
2. Settle the known Windows failures: `gpu::plate_couple_parity` by the 20-run procedure (P3, S4), and `gpu::window_lifecycle` on its changed script (P2, C13). If main fails too, the cause predates E17 and goes to the owner (O52f).
3. Done: 1A.4 is built and merged (PR #168, E17 ruling 59). B6 to B17 stay as the record of what bound it.
4. Platform step P6 and step 1A.8 are merged (PRs #171 and #172, E17 ruling 60). They close what the Linux verification of 1A.4 found. `cryostudio::document_session`, `cryostudio::plate_panel_model` and `gpu::window_lifecycle` passed by name in the battery of the wave tip on the i9-10900K on 2026-12-11 (E17 ruling 75). The checks by hand of "After wave 29" below are still owed before gate 1.
5. Read every pin minted on Linux and record the Windows value. A mismatch stays red and goes to the owner (P7 to P21, S20, O52a to O52e). An undecided mismatch also stops the release lane (P6).
6. Record the timings: the E16 Waterblock qualification and the preparation costs (P22 to P24). After 1D.9 the qualification runs on the explicit Adaptive case.
7. Run the hand cases of the Windows code: non-ASCII paths, long paths, read-only targets, logoff (H1 to H8).
8. Sit at the window in the order of 5.2: the shell and File menu now (M1 steps 1 to 7, M2 to M6); Plate Lab (M7 to M14; 1D.9 has merged, so the templates are as they ship); exports, the loop panel, history and Help (M15 to M25, with P26, P27 and P29). M19 answers O8, which must be done before 1C reaches main.
9. 1A.4 has merged, so 1A.6 can be built now: the docs, the release note and the manual pass with M1 step 8 (B18 to B20). It changes documents only and does not wait for 1A.8.
10. 1D.5 is merged (PR #169, E17 ruling 59) without a run of the release lane. Run the lane with the release cut (B24, S8, P6) and check that the package holds `docs\getting-started.md` and `docs\solidworks-export.md`. The owner picks the version; pass `-Publish` only when the owner says so (O17).
11. The new-user run-through of 1D.6 on the 1D.5 package (B25 to B27, M26). The owner's items block it: the tester and the PC (O1), D-E17-9 (O3), the labels (O5) and, as an inference, the forms reaching the default branch (O1).
12. The owner, before the merge to main: the three Windows checks (O55: S8, S9, S11, P4 to P6), then the release cut and the merge (O56). The other owner items (O3 to O8, O14 to O54) block nothing unless their entry says so.
13. Wave 30 (E17 rulings 61 to 65) is not on the integration branch. It is on `agent/e17/wave30`, built on `preview/plate-lab-redesign` (`b4f1046d`), with no pull request: steps 1D.11, 1D.12, 1D.13 and 1A.9. Its tests passed on Windows in the battery of the wave tip on 2026-12-11 (E17 ruling 75); its checks by hand and in a window have not run. What to run and what to check by hand is under "After wave 30" below; where the branch merges, and when, is the owner's (O64). Wave 31 (E17 rulings 66 and 67) added step 1A.10 on the same branch: the Windows crash dump is written without heap memory and with filtered stack memory. On 2026-12-10 it ran on Windows for the first time, as relayed, and `cryostudio::crash_dump` failed: the library's filter left a stack pattern of the test in the dump (E17 ruling 72). Wave 32 (E17 ruling 74) added step 1A.11 on the same branch: the app filters the memory of the dump itself. Its re-check under "After wave 31" ran on Windows on 2026-12-11 and passed (E17 ruling 75). Answered on 2026-12-09 (E17 ruling 69): nothing merges until these checks have run on Windows; then the preview branch moves to the tip of the wave. Ruling 68 is on the branch as well. Start with "Read this first" above.

Meanwhile on the Linux machine:
- Step 1D.9 is merged at `dd733ee5`, PR #167 (E17 rulings 52, 53 (a), 55 and 56). The Waterblock and the parallel cold plate are Uniform templates at 0.25 mm and 0.5 mm. The Waterblock template sets its Solid cell cap to 1,200,000, Plate Lab's fixed caution about voxels under 0.5 mm is gone, and every template creation now sets its own voxel size and cell caps. None of it has been seen in a window (M14).
- Step 1A.7 (E17 rulings 53 (b) and 54) is merged at `f8b3adf9`, PR #166: window startup decodes `--open` and `--plate-demo` once, and three more path flags are fixed. It answers H3 for characters inside the code page. Its Windows code has not run (H3).
- The 404a measurement is done (E17 ruling 57): a larger request budget alone does not clear the template's warning. Nothing was merged and no step is open; the owner chooses what happens to the template (O51).
- Wave 28 (2026-11-25, E17 rulings 58 and 59) merged at `d01bb854`: 1A.4 (PR #168), 1D.5 (PR #169), the two Windows evidence entries, and step 1D.10 (PR #170). In 1D.10 the getting-started guide was trimmed at the owner's word: 744 words where it had 898, numbered steps, and the accuracy caveat that did not fit before. `cryostudio::help_docs` now holds it under 800 words.
- Wave 29 (2026-11-25, E17 ruling 60) merged at `c220d974`: platform step P6 (PR #171) and step 1A.8 (PR #172). The Linux session holds no file now (S25).
- Wave 30 (2026-12-08, E17 rulings 61 to 65) is at `44713cc5` on `agent/e17/wave30`. The owner's answers of that day reached this session through the E19 hub session and are recorded as relayed (ruling 61). Four steps follow from them: the 404a template is a Uniform template at 0.25 mm (1D.11); an Adaptive run that has built its finest level ends with its resolution result and not with a resource limit (1D.12, Adaptive algorithm version `adaptive-hmm-0.1.3`); Help opens the packaged guide in Notepad when Windows has no program for `.md` (1D.13); and crash recovery is an option (1A.9). The wave is published as branches only. The Linux session holds no file now (S25).
- Wave 31 (2026-12-09, E17 rulings 66 and 67) is at `25332578` on the same branch, `agent/e17/wave30`. Two more answers of the owner reached this session through the E19 hub session and are recorded as relayed (ruling 66): no helper process for crash recovery, so 1A.9 stands as built; and "It's fine if the dump no longer contains dump data". Step 1A.10 follows from the second: the minidump is written with `MiniDumpFilterMemory` and without `MiniDumpWithIndirectlyReferencedMemory`, whatever the crash recovery option says. The owner is asked to confirm that reading, and the stack filter, which goes beyond it.
- After wave 31 (2026-12-09, E17 rulings 68 and 69, records only). The owner answered in the Linux session's own chat. The two readings of the crash dump answer and the stack filter are confirmed. The process that had loaded the Linux machine since 2026-09-26 is ended, so a time measured there from now on is not taken under it. Where the wave merges is left to [F] by one measure, the fewest problems for the Windows machine; the choice is in "Read this first". Ruling 68 records an earlier relayed answer: the files of an earlier crash are still offered once while crash recovery is off.
- After wave 31 (2026-12-10 UTC, E17 ruling 70, records only). The i9-10900K is reachable again, with this lane's session on it, and the E19 worker will build this same tree there in a folder of its own. The order of the two sessions is the owner's. If the E19 worker runs first, [F] takes its results for this lane on the conditions of ruling 70 (b). Ruling 70 (d) asks the owner whether the push of the preview branch may come before the checks by hand. Until that is answered it does not, and [F] asks the owner before that push in any case.
- After wave 31 (2026-12-10, E17 ruling 71, records only). The owner answered in the chat of the Linux session: "The Windows machine is up. Trust the hub's decision please." [F] read it as leaving to the E19 hub session the order of the two sessions on the Windows machine, and nothing else. Later the same day the owner archived the hub session and wrote that everything the hub had told [F] could be trusted (E17 ruling 73). The order that the hub gave stands until the owner changes it, and what [F] would have sent to the hub goes to the owner. The push of the preview branch waits as before, and [F] asks the owner before it. A session on the Windows machine acts on the owner's word in its own chat, as before.
- After wave 31 (2026-12-10, E17 ruling 72, records only). The first build and battery of the wave on Windows, at `e729f59f` on the i9-10900K, as relayed: the build passes with GCC 16.1.0, the battery ends with one failure in 312 tests, and that failure is `cryostudio::crash_dump`: the dump of the app still holds the stack pattern. Step 1A.11 is opened on `agent/e17/1a.11-crash-dump-own-filter`: the app filters the stack memory of the dump itself. It will need one run of `cryostudio::crash_dump` on Windows when it is merged.
- After wave 32 (2026-12-10, E17 ruling 74). Step 1A.11 is accepted on the Linux side and merged into `agent/e17/wave30` at `c13d9a26`, with no pull request. On Windows the app now filters the memory of its crash dump itself, writes the dump through a temporary file and a `.part` file, and keeps no dump that it could not filter. On Linux `cryostudio::crash_dump` passes with its 23 Windows cases skipped, and the gates pass on the step (`61ec08e2`). On the merged tree: The native gate gives `100% tests passed, 0 tests failed out of 283`, and the cross-compile gate gives `wincross compile check PASSED`. None of its Windows code has run, and only mingw-w64 GCC 13 has compiled it. The re-check, with the whole battery, is under "After wave 31, for the Windows machine". The registers of every thread stay in the dump; whether they may is put to the owner. The push of the preview branch waits as before, now for this re-check as well, and [F] asks the owner before it.
- After wave 32 (2026-12-11, E17 ruling 75, records only). The re-check of step 1A.11 ran on the i9-10900K at `b88249c9` and passed. Its logs are on `agent/10900k/e17-1a11-recheck`: the build with GCC 16.1.0 has no warning, `cryostudio::crash_dump` prints `crash_dump: 23 Windows cases ran and pass`, the battery gives `100% tests passed, 0 tests failed out of 312`, `cdb` gives call stacks from a filtered dump, and leftover files are removed at start. Step 1A.11 is accepted without the reservation of ruling 74. The registers of every thread still stay in the dump; whether they may is still the owner's. The checks by hand and in a window under "After wave 29" and "After wave 30" are still owed, and [F] asks the owner before any push of the preview branch.

After wave 29, for the Windows machine:
- Nothing on Windows had run on the tree as it is after waves 28 and 29 when this was written. On 2026-12-11 the whole battery of the wave tip, which holds that tree, passed on the i9-10900K, the three tests named below among them (E17 ruling 75); the checks by hand below have not run. The Windows session's tests ran on its own heads, before the wording fix to 1D.5 (`a5c5d882`), before 1D.10, and before P6 and 1A.8.
- Platform step P6 is merged (PR #171). It repairs, in the tests only, the three reds of 2026-11-25. Run `cryostudio::document_session`, `cryostudio::plate_panel_model` and `gpu::window_lifecycle` under ctest and report each by name. Expected: `plate_panel_model_test.cpp` compiles under GCC 16.1 (two lines now use `emplace()`; GCC 13 never showed the warning, so yours is the first test of that repair); the three recent-list cases pass; `gpu::window_lifecycle` reaches and passes `recovery_scan` and `recovery_clean` with no scratch copy of the script. Each case now has 60 s and the whole test 180 s; report the time the test takes (O59). If one of the three is still red, send the compiler's or the test's lines as they are.
- Step 1A.8 is merged (PR #172). The run of `cryostudio::document_session` above is also the first run on Windows of its new cases: the tick binding, the Recover binding, the delete order, and the stale autosave after an undo. The cases of `posixLockDetails` are compiled out on Windows. By hand, two things. (1) Recover a design whose original path has a character outside ASCII, choose Save As, and read the default name in the dialog; before 1A.8 the Windows dialog widened that name byte by byte. (2) Open a saved design, make one edit and wait for the autosave (about 60 s; a `session-*.autosave.cryostudio.json` and a `.meta.json` appear in `%APPDATA%\CryoStudio\autosave`). Undo the edit and wait another minute with no control held: both files should be gone and the `.lock` should still be there. Not asked: a folder entry whose name is not valid UTF-16, which 1A.8 now skips alone; it is hard to make by hand.
- The three pins that differ on x86-64 (P9, P14, P18) and `gpu::plate_couple_parity` wait for the owner (O52a, O52b, O52d, O52f). Do not re-mint anything until the owner chooses. State on 2026-12-08: on the preview branch the Windows session has since added Windows x86-64 references for P9 and P14 and a shader repair for `gpu::plate_couple_parity`; see the dated note in section 6.7. P18 still waits.
- Before the run-through of 1D.6, check on the tester's PC what Help > Getting started guide opens. The packaged copy opens only when Windows has a program for `.md` files; with none, Help opens the GitHub page, which a tester without access to the repository cannot read (O60). Answered on 2026-12-08: step 1D.13 opens the packaged guide in Notepad in that case; the check is still wanted, see below.

After wave 30, for the Windows machine:
- The tree is `agent/e17/wave30`, not the integration branch. It holds everything on `preview/plate-lab-redesign` at `b4f1046d`, your references and shader repair of 2026-11-27 included, plus the four steps. On Linux 282 of 282 tests pass on `44713cc5`. Nothing of the wave had run on Windows then. On 2026-12-11 the whole battery of the tip passed on the i9-10900K, the eight tests named below among them (E17 ruling 75); the checks by hand and in a window below have not run.
- Run the whole battery and report by name at least `cryostudio::e16_defaults`, `plate::adaptive_plate`, `cryostudio::help_docs`, `cryostudio::document_session`, `gpu::window_lifecycle`, `plate::singlephase_golden_test`, `cryostudio::plate_e2e_generator` and `cryostudio::plate_e2e_generator_mesh`. The golden test and the generator tests read your own Windows references. Wave 30 is meant to move no byte-gated value on either platform (E17 ruling 63 (b)): if a test that reads a stored reference passed on `b4f1046d` and fails on the wave branch, send its lines as they are and re-mint nothing.
- 1D.11. `cryostudio::e16_defaults` now runs the 404a pool template as created: Uniform at 0.25 mm, 1,484,800 solid voxels, about 20 s a run on Linux aarch64. Report the time the test takes; it grew from about 75 s to about 90 s here and has 900 s. In a window: new design from the 404a pool template, open Plate Lab, and read the notice under **Discretization**; run it and check that no resolution warning shows and that the pool-flux caution still does.
- 1D.12. `plate::adaptive_plate` has a new case for the request budget. Adaptive results now carry `adaptive-hmm-0.1.3`. In a window, open a design whose run history holds an Adaptive run made before this wave: its row should read "stale: engine updated". That is intended.
- 1D.13, by hand, and the one check of this wave that nothing else can replace. On a PC or an account with no program registered for `.md` files, start the packaged app and choose **Help** > **Getting started guide**. Record which of three things happens: Notepad opens the guide; Windows shows its own window for choosing a program; or the browser opens the GitHub page. The code starts Notepad only when `ShellExecuteW` returns 31 or 27. If Windows shows its own window instead, the call did not fail and the app does nothing more: report that, and [F] decides whether a further step is needed (E17 ruling 64 (b)). Then repeat with a program registered for `.md`: that program opens the guide, as before.
- 1A.9. `cryostudio::document_session` has the cases of the option, and `gpu::window_lifecycle` has the case `crash_recovery_off`. Both run `_WIN32` code that had only been compiled, the delete of a held lock among it; both passed in the battery of the wave tip on the i9-10900K on 2026-12-11 (E17 ruling 75). By hand, script M1a in section 5.3.
- The crash dump is not governed by the option. Until wave 31 a dump could hold parts of an open design; step 1A.10 changes what is written into it (O63, answered). See "After wave 31".

After wave 31, for the Windows machine:

- Result of 2026-12-10 on the i9-10900K, as relayed (E17 ruling 72): `cryostudio::crash_dump` fails with sixteen `LEAK` lines for the stack pattern S, in the battery and alone. The filtered dump is 31192 bytes with flags 0x1028 and the control dump 102447 bytes with flags 0x1060. The filtered dump holds no piece of the heap pattern H, as intended, and the library's filter left the stack pattern S whole in it; whether the library filtered anything else in the stack memory is not established. That session says that a debugger (cdb) shows a call stack for all three threads. Step 1A.11 has the app filter the memory of the dump itself. It is merged at `c13d9a26` (wave 32, E17 ruling 74), and the points that follow this one, up to the point on what to send back, are its re-check. The re-check ran on the i9-10900K on 2026-12-11 at `b88249c9` and passed (E17 ruling 75). It need not be run again unless the code of the step changes. Its points are kept as they were written. The points after them describe the first run and are kept as they were written. Do not run them again: where they and the re-check differ (the commit, the count of Windows cases, the expected lines, the check in a debugger), the re-check holds. The scratch dump of the first run was no longer on the machine, as that session reports, so a dump of the "library" child stood in for it in the re-check, as its point on the debugger allows.
- Re-check of step 1A.11 (wave 32, E17 ruling 74). Run it when the owner gives you the words in your own chat. The order of the E19 point in "Read this first", and one build or battery at a time on this machine, hold. None of the code of step 1A.11 has run on Windows, and only mingw-w64 GCC 13 has compiled it, never the GCC 16.1 that ships. So nothing says yet that it works there.
- The tree is the tip of `agent/e17/wave30` as fetched. It must contain `c13d9a26`, the merge of step 1A.11; the commits after it change records and this document only. Make the checks of the first block of "Read this first" and of the paragraph after it again (uncommitted work, commits that exist on this machine only, stashes, whether the build folder exists, the logon session, and no other build or battery running). Then, from the top of the checkout:

```powershell
git fetch origin
git merge-base --is-ancestor c13d9a26fbffb1d5ba4d7f4b408e25fd743ba8a0 origin/agent/e17/wave30
$LASTEXITCODE                                   # 0: the tip holds step 1A.11; anything else: stop and tell the owner
git checkout --detach origin/agent/e17/wave30
git status --porcelain                          # must print nothing
git log -1 --format="%H %s"                     # the tree you report on
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cd native
cmake --preset dev-w64devkit-full               # again after the checkout: the commit hash is read at configure time
ninja -C build\dev-w64devkit-full
```

- The build first. Step 1A.11 changes `crash_handler.cpp` and `crash_handler.hpp` and adds `minidump_stack_filter.hpp`. They are compiled with warnings as errors into the app and into four tests: `cryostudio_crash_dump_test`, `cryostudio_e16_defaults_test`, `cryostudio_coolant_preview_test` and `cryostudio_solver_thread_test`. If the build fails, send the compiler's lines as they are and change nothing. If only the link of `cryostudio.exe` fails because a `cryostudio.exe` from this build folder is running, the point on that app in "Read this first" holds: go by the path, ask the owner in your own chat, and end no process by name.
- Then the one test. From `native`, run `ctest --test-dir build\dev-w64devkit-full -R "cryostudio::crash_dump" --output-on-failure -V` and send its whole output as it is, on a pass too. The test starts itself three times as a child process, each into a folder under `%TEMP%` and not into your `%APPDATA%`. "filtered" writes the dump as the app now writes it. "library" writes the app's dump type with the app's filter off, to record what the library's filter does alone. "control" writes the type of before step 1A.10, with the app's filter off.
- What a pass looks like: these lines, in this order. ctest puts the test's number in front of each. A word in angle brackets stands for a value that the test prints. The line `crash_dump: filtered dump thread ...` comes once for each thread of the dump.

```text
crash_dump: filtered report says: minidump: <dir>\crash-<date>-<time>-<pid>.dmp (written; filtered by the app: <N> stack words kept, <N> non-zero stack words cleared, <N> other non-zero bytes cleared; <N> threads, <N> modules)
crash_dump: filtered dump <path> is <N> bytes, flags <F>, <N> streams
crash_dump: filtered dump stacks: <N> threads, <N> modules (<N> ignored), <N> words into a module, <N> into a stack, <N> zero, <N> other
crash_dump: filtered dump thread <i> (id <id>): <N> words into a module, <N> into a stack, <N> zero, <N> other
crash_dump: filtered dump: the exception stream names thread <i> (id <id>)
crash_dump: library report says: minidump: <dir>\crash-<date>-<time>-<pid>.dmp (written; not filtered by the app: test seam)
crash_dump: library dump <path> is <N> bytes, flags <F>, <N> streams
crash_dump: the library alone left S in the dump (<N> of 16 32-byte pieces of S found, Flags <F>)
crash_dump: control report says: minidump: <dir>\crash-<date>-<time>-<pid>.dmp (written; not filtered by the app: test seam)
crash_dump: control dump <path> is <N> bytes, flags <F>, <N> streams
crash_dump: 23 Windows cases ran and pass
crash_dump: dump types, minidump reading, refusals, byte search, patterns and the app's stack filter pass
```

- Reading those lines. When the filter ignored a module, the first line ends `<N> modules, <N> modules ignored (base below 0x10000 or size above 1 GiB))`; that is not a failure. In the first run, as relayed, the flags were 0x1028 and 0x1060; dbghelp may add or drop bits, and the test allows that and checks the bits that matter. The library's line on S checks nothing; it may instead read `crash_dump: the library alone removed S (0 of 16 32-byte pieces of S found, Flags <F>)`. In the first run, as relayed, a dump that only the library had filtered held S whole. Record the sizes of the three dumps and the line of the thread that the exception stream names.
- What a failure means, by its words. Each failure prints a line that starts `FAIL: `, and the last two lines of a pass do not print.
  - `LEAK, the dump holds bytes <a> to <b> of the stack pattern S` (or `of the heap pattern H`) after `[filtered]`: the dump that the app keeps holds a piece of a pattern, so the step does not do what it says. After `[library]` only the heap pattern is checked: the dump type of step 1A.10 then holds heap memory.
  - `filtered report says: minidump: not kept (the app's filter refused the dump: <reason>; <N> bytes read; no dump was written)`, with `exactly one crash-*.txt and one crash-*.dmp in <dir>, found 1 and 0`: the filter refused the dump that dbghelp wrote, and the handler kept no dump. `<reason>` names the rule; the texts are in `stackFilterStatusText` in `native/apps/cryostudio/minidump_stack_filter.hpp`. Any other `not kept (...)` names the step of the handler that failed, with its `GetLastError` where there is one; `not kept (the temporary dump is <N> bytes; the limit is <N>)` means that the dump was empty or larger than 64 MiB.
  - `expected exactly the crash-*.txt and the crash-*.dmp, found <N> entries: <names>`: the handler left another file in the crash folder, for example a `.dmp.tmp` or a `.dmp.part`.
  - `expected at least 3 words that point into a module in the stack of thread <i>, which the exception stream names`: after the filter that stack holds few return addresses. The check in a debugger below says whether a call stack can still be rebuilt.
  - `expected every non-zero stack word to point into a module or a stack`: the filter left values that it should have cleared. `expected the app's filter run again to return ok, change no byte and clear nothing`: a second run of the filter changes the dump that it wrote. `the filter's layout code reads the dump, status <reason>`: the test could not read the dump that the app kept.
  - `expected the minidump line to say "filtered by the app"` (filtered) or `expected the minidump line to say "(written; not filtered by the app: test seam)"` (library): the test seam did not work as meant, and the library's line on S is not printed.
  - `the control dump does not hold the first 256 bytes of`: not a leak. The test cannot show that it tells a filtered dump from an unfiltered one.
  - `the child did not end within 60 s`, `the child exits non-zero, its exit code is <code>`, and `found 0 and 0` with its hint on the temp folder: as for the first run, in the points below.
  - In every case send the lines as they are and change nothing. You fix nothing in this step; [F] decides what follows.
- Then the whole battery, again on this commit. The merge changes `crash_handler.cpp`, which is compiled into the app and into the four tests above. The app now removes leftover files from its crash folder at every start, so every test that starts `cryostudio.exe` runs new code. And the preview branch moves to the tip of the wave only after the checks have passed on Windows ("Read this first"), so the result of 2026-12-10 at `e729f59f` does not carry over. From `native`, run `ctest --test-dir build\dev-w64devkit-full --output-on-failure` and send the summary line, the label lines, and every failed or skipped test by name with its output. Expect 312 tests: step 1A.11 adds none. The point on Remote Desktop in "Read this first" holds for the GPU tests and `gpu::window_lifecycle`.
- By hand: whether a dump that the app filtered still gives a call stack in a debugger. The check of 2026-12-10, as relayed, was made with `cdb` on a dump that only the library had filtered; such a dump still held memory around the instruction pointers. The app's filter now sets that memory to zero, so the check has to be made again. The test removes its folders, so leave a dump yourself. From `native`, in the same PowerShell (suggested, not from the repository; the temp folder should have a short ASCII path):

```powershell
$scratch = Join-Path $env:TEMP "cryo-1a11-dump"       # must not exist yet
New-Item -ItemType Directory -Path $scratch | Out-Null
$saved = $env:APPDATA
$env:APPDATA = $scratch
.\build\dev-w64devkit-full\apps\cryostudio\cryostudio_crash_dump_test.exe --crash-dump-child filtered
$env:APPDATA = $saved
Get-ChildItem "$scratch\CryoStudio\crashes"
Select-String -Path "$scratch\CryoStudio\crashes\crash-*.txt" -Pattern "^minidump: "
```

- Open that `.dmp` in `cdb` or WinDbg and run `.ecxr`, `k` and `~*k`; with `cdb`: `cdb -z <path of the .dmp> -c ".ecxr; k; ~*k; q"` (suggested, not from the repository). Send the output, and say for each thread whether it shows a call stack beyond its first frame. Run the same commands on the scratch dump of the first run, so that the two can be compared. If that dump is no longer there, say so; a dump of the same kind comes from the block above run with another folder name in its first line and with `--crash-dump-child library`, and its `minidump:` line then ends `(written; not filtered by the app: test seam)`. If neither `cdb` nor WinDbg is on this machine, say so and install nothing unless the owner says so in your own chat.
- Also by hand, the handler's files. The listing above should show one `crash-*.txt` and one `crash-*.dmp`, and no `.dmp.tmp` and no `.dmp.part` file. The `minidump:` line should read as the first line of a pass above, after `filtered report says: `. Then the removal at start: put three empty files into that crash folder, run the child once more, and list the folder again (suggested, not from the repository):

```powershell
$crashes = "$scratch\CryoStudio\crashes"
New-Item -ItemType File -Path "$crashes\crash-leftover.dmp.tmp", "$crashes\crash-leftover.dmp.part", "$crashes\crash-leftover.txt" | Out-Null
$env:APPDATA = $scratch
.\build\dev-w64devkit-full\apps\cryostudio\cryostudio_crash_dump_test.exe --crash-dump-child filtered
$env:APPDATA = $saved
Get-ChildItem $crashes
```

- Expected: `crash-leftover.dmp.tmp` and `crash-leftover.dmp.part` are gone, `crash-leftover.txt` is still there, and there is one more `crash-*.txt` and one more `crash-*.dmp`. The steps that only a failure reaches (a failed write, flush, close, rename or delete of the `.part` file) cannot be made to happen by hand without a change to the code, and are not asked.
- Nothing to check in the app's window: the app has no way to fail on purpose. If the app does crash on that machine, keep the `.txt` and the `.dmp`, and send the `minidump:` line of the `.txt` and the size of the `.dmp`.
- What to send back, and how it comes back. To the owner, in your own chat: the output of the `git` lines above, the result of the build, the whole output of the `cryostudio::crash_dump` run, the summary and label lines of the battery with every failure and skip by name, the two folder listings with their `minidump:` lines, and the debugger output for both dumps. Also what "Read this first" and section 7 ask a report to state: the machine (CPU, GPU and driver), the compiler with the CMake and Ninja versions, whether the build folder existed and the date of its `build.ninja`, and the state of the logon session before and after the battery. As "Read this first" says, push your report and logs as a branch of your own under `agent/`, and give the owner its name. The Linux session reads nothing on this machine, and the E19 hub session is archived: your result reaches [F] only through the owner (E17 ruling 73 (f)).
- The tree is still `agent/e17/wave30`. Its last commit that changes code is `25332578`; the commits after it change records and this document only, so build the tip as fetched. It registers 312 tests, one more than after wave 30; on Linux 283 of 283 pass. The new test is `cryostudio::crash_dump`.
- From `native`, run `ctest --test-dir build\dev-w64devkit-full -R "cryostudio::crash_dump" --output-on-failure -V` and send its output as it is. This is the first run anywhere of its thirteen Windows cases; on Linux they are skipped and the test says so. The test starts itself twice as a child process. Each child writes one pattern to its stack and another to its heap and then fails on purpose, into a folder under `%TEMP%` and not into your `%APPDATA%`. The first child writes the dump as the app now writes it, the second as the app wrote it before.
- What a pass looks like: two lines `crash_dump: filtered dump ... is <N> bytes, flags 0x1028, ...` and `crash_dump: control dump ... is <N> bytes, flags 0x1060, ...`, then `crash_dump: 13 Windows cases ran and pass`. Record both sizes. The flags may differ from these numbers if dbghelp adds or drops bits; the test allows that and checks the bits that matter.
- What a failure means, by its words. `LEAK`: the dump the app writes holds a piece of a pattern, so the step does not do what it says; send the lines. `the control dump does not hold`: not a leak; the test could not show that it can tell the two dumps apart, and [F] decides what to change. `found 0 and 0`: the child wrote no files where it was told; the message says why that happens and how to run again. A child that does not end within 60 s, or that exits with 0: send the lines.
- By hand, once: whether a filtered dump still reads in a debugger. The test removes its folder, so leave a dump yourself: in a console set `APPDATA` to an empty scratch folder and run `cryostudio_crash_dump_test.exe --crash-dump-child filtered` from the build folder; the dump is under `CryoStudio\crashes` in that folder. Open it in WinDbg (`~*k`) or Visual Studio and record whether every thread shows a call stack. Microsoft's documentation does not say how `MiniDumpFilterMemory` behaves with an executable built by GCC.
- Nothing to check in the app's window: the app has no way to fail on purpose. If the app ever does crash on that machine, keep the two files and say how large the `.dmp` is.

## 1. Start here: the branch, the build, and the rules for work on the Windows machine

What is verified, and where. All of E17 and E18 was built and gated on a Linux aarch64 machine (GCC 13.3, preset `dev-linux-gcc`) on `agent/e17-e18-integration`. On the merged tree `dd733ee5`, which holds steps 1A.7 and 1D.9, that machine recorded `100% tests passed, 0 tests failed out of 275`, GPU-labelled tests included (NVIDIA 580 driver and Mesa llvmpipe). It also recorded `wincross compile check PASSED`, which is a mingw-w64 GCC 13 build that compiles and links every target with the `_WIN32` branches selected (E17 ruling 56). The commits after `dd733ee5` change only the records and this document. These are not verified for this branch: any Windows executable run, a build with the w64devkit GCC 16.1 that ships, MSVC, the `spirv_current::*` tests, any test on a Windows GPU, `release.ps1`, `run-gpu-gates.ps1`, and anything a person sees in a window. No Windows run of the whole battery at this tip is recorded. The last combined Windows battery ran at the local commit `b919cb22` with no GPU visible (P2). The 1A.3 entry in `docs/design/e17-document-workflow-status.md` covers standalone test builds and `gpu::window_lifecycle` on an RTX 5080 with driver 621.01.

### Build, test and run

**S1. Configure, build and run the full battery.** Fetch the integration branch at `fe67775f` or later (the repository gives no command). Since 2026-12-08 the tree is `agent/e17/wave30`, and "Read this first" has the commands. On a fresh clone, first run `git submodule update --init --recursive native/third_party/CoolProp` (AGENTS.md, native/README.md "CoolProp submodule"). Then, in PowerShell (AGENTS.md "Native on Windows"; native/README.md "Build on Windows" has the same block without the single-test line):

```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cd native
cmake --preset dev-w64devkit-full          # the app-dev preset (CoolProp ON); dev-w64devkit = lighter
ninja -C build\dev-w64devkit-full
ctest --test-dir build\dev-w64devkit-full --output-on-failure
ctest --test-dir build\dev-w64devkit-full -R "plate::system"   # single test; labels: -L cpu|plate|app|coolprop|gpu
```

- Expect every registered test to pass. The expected count is in P1. Record the summary line you get.
- If configure fails with `cannot execute 'as'`, the toolchain `bin` is not on a PATH that child processes inherit; use PowerShell (AGENTS.md). If configure fails after a wrong `CRYO_TOOLCHAIN_ROOT`, delete the build folder before you retry, because the value is cached (header comment of `native/cmake/toolchain-w64devkit.cmake`). If `cryostudio.exe` fails to link with "cannot open output file", a running instance holds it: run `taskkill /IM cryostudio.exe`, then `taskkill /F /IM cryostudio.exe` (AGENTS.md, authorized).
- If a test fails, run it alone with the `-R` form and `--output-on-failure`, and report it as failed with its output. Do not edit the test or its pin (S20).

**S2. Presets that matter on Windows** (`native/CMakePresets.json`; minimum CMake 3.24, generator Ninja). Every preset below is a Release build with GPU code and tests on, unless the row says otherwise.

| Preset | Build folder | What it is for | Test preset |
| --- | --- | --- | --- |
| `dev-w64devkit-full` | `native\build\dev-w64devkit-full` | `dev-w64devkit` plus CoolProp. The documented app preset; builds `cryostudio` and `cryoparity`. Use it for the full battery, by hand and in `release.ps1`. | yes |
| `dev-w64devkit` | `native\build\dev-w64devkit` | w64devkit GCC, glslang on, no CoolProp; for narrower library work. Default build folder of `run-gpu-gates.ps1` and `qualify-e16.ps1`. | yes |
| `dev-w64devkit-debug` | `native\build\dev-w64devkit-debug` | Debug build of `dev-w64devkit`. | no |
| `ci-msvc` | `native\build\ci-msvc` | MSVC, glslang off; used only by the GitHub job `native-msvc` (S11). This machine has no MSVC (native/README.md). | yes, excludes label `gpu` |
| `ci-gcc` | `native\build\ci-gcc` | w64devkit fetched by CI, glslang off. Its CI job was removed on 2026-07-11 (comment in `.github/workflows/ci.yml`). | yes, excludes label `gpu` |

`dev-linux-gcc` and `check-mingw-cross` are the Linux presets and do not apply here.

**S3. Shaders and the `spirv_current` tests** (`native/cmake/CompileShaders.cmake`, native/README.md "Shaders").

- With `dev-w64devkit(-full)`, `CRYO_GLSLANG` is ON and `native/cmake/toolchain-w64devkit.cmake` points `CRYO_GLSLANG_DEFAULT` at `%CRYO_TOOLCHAIN_ROOT%\glslang\bin\glslang.exe`. The build recompiles the 29 shaders that `native/CMakeLists.txt` lists (27 `.comp`, plus `workshop_lambert.vert` and `.frag`), and each `spirv_current::<stem>` test (label `shader`) byte-compares the fresh output with the committed file in `native/shaders/compiled`.
- Run: `ctest --test-dir build\dev-w64devkit-full -L shader --output-on-failure` (the AGENTS.md label form). Expect 29 passes.
- If the configure log says `glslang absent or disabled`, the tests are registered disabled: report them as not executed.
- No file under `native/shaders` or `native/libs/conduction/src/vk` differs between main (`195252e`) and `fe67775f` (`git diff --stat 195252e fe67775f -- native/shaders native/libs/conduction/src/vk` prints nothing). A mismatch therefore points at the toolchain, not the branch: report it, and do not commit a recompiled `.spv`.
- Manual recompile, only if a step changes a shader (native/README.md): `& "$env:CRYO_TOOLCHAIN_ROOT\glslang\bin\glslang.exe" -V --target-env vulkan1.2 -S comp shaders\smoke.comp -o shaders\compiled\smoke.comp.spv`.

**S4. GPU-labelled tests.** Run: `ctest --test-dir build\dev-w64devkit-full -L gpu --output-on-failure` (the AGENTS.md label form).

- The 19 tests: `gpu::adaptive_csr`, `gpu::cg_parity`, `gpu::cg_perface`, `gpu::cg_determinism`, `gpu::cg_cheb`, `gpu::cg_mg`, `gpu::cg_chunk`, `gpu::cg_perf`, `gpu::context_coexist` (`native/libs/conduction/CMakeLists.txt`); `gpu::plate_component_body_parity`, `gpu::plate_couple_parity`, `gpu::plate_load_face_parity` (`native/libs/plate/CMakeLists.txt`); `gpu::plate_surface_renderer`, `gpu::plate_preview_residency`, `gpu::window_lifecycle`, `gpu::workshop_renderer`, `gpu::workshop_bmp`, `cryostudio::transient_cli_gpu`, `gpu::plate_async_gpu` (`native/apps/cryostudio/CMakeLists.txt`).
- They need a Vulkan device with `shaderFloat64`. Without one, 17 of them exit 125, which ctest reports as skipped. `gpu::plate_couple_parity` and `gpu::window_lifecycle` (a real window, timeout 90 s) have no skip code and fail. This machine has a GPU, so report any skip as not executed, with its output, never as passed.
- Known open item: `gpu::plate_couple_parity` (P3).

**S5. Tests that only Windows executes.** No ctest is registered only on Windows: `if(WIN32)` in the CMake files only links `psapi`, `ole32`, `uuid` and `shell32` and selects the Win32 Vulkan and GLFW platform. The 29 `spirv_current::*` tests are disabled on Linux and enabled here (S3). The following tests take `_WIN32` branches in their own sources, and at the integration tip those branches run here for the first time: `cryostudio::cli_options`, `cryostudio::document_session`, `cryostudio::export_write`, `cryostudio::help_docs`, `cryostudio::e16_defaults`, `cryostudio::file_dialog` (its POSIX checks compile out here) and `app::project_file_io`. The 1A.3 session's older standalone runs are described at the start of section 4, and the C rows there say what each branch does. Report each of these tests by name in the result.

**S6. Start the app; headless flags.** Window: `.\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe`, with `--open my.design.json` and optionally `--mesh part.stl` (`native/apps/cryostudio/README.md`, "Run — interactive window"). The exe needs no DLLs and nothing on PATH. It keeps its layout in `%APPDATA%\CryoStudio\imgui.ini` and the recent list in `%APPDATA%\CryoStudio\recent.json`. An unknown flag, `--help` included, opens the window instead of failing (E17 ruling 49). The flags a verifier needs are below. Each is confirmed in `native/apps/cryostudio/cli_options.cpp`. Each except `--plate-async` and `--simulate-close-at` is also in the README's "Run — scripting and verification" table or text.

| Flag | Effect |
| --- | --- |
| `--state-dir <dir>` | State folder for Open Recent instead of `%APPDATA%\CryoStudio`. A window smoke with `--frames` touches the list only when this flag is given. |
| `--frames N` | Opens the real window, renders N frames, exits 0: the window smoke. |
| `--open <design.json>` | The design for a headless command or for window startup. |
| `--plate-demo <design.json>` | Window startup that stages the design's plate and runs it (used by 1C test 12). |
| `--run-plate`, `--run-plate-loop`, `--run-cycle` | Headless solves; `--dump-plate-json`, `--dump-plate-loop-json`, `--dump-results-json` write the results. |
| `--plate-use-sample`, `--plate-async`, `--plate-backend cpu\|gpu` | Sample geometry, solver-thread run, backend; no GPU gives exit 125. |
| `--export-dir <dir>`, `--export-time <YYYY-MM-DDTHH:MM:SSZ>` | After a run that ends ok, write the stamped CSV files into an existing folder, plus `temperature_field.vtk` for a plate or loop run. A fixed time makes two runs byte-identical. |
| `--sweep <FIELD,FROM,TO,N>`, `--sweep-node <id>`, `--dump-sweep-csv <out.csv>` | Headless one-input sweep; examples in the README's "One-input sweep (headless)". |
| `--simulate-close-at <frame>` | Simulated window close, used by `gpu::window_lifecycle`. |

The README gives these exit codes for a sweep: 0 ok, 1 failure, 2 invalid option, 125 when `--plate-backend gpu` finds no GPU. Its flag table gives 125 for every headless plate command. Since 1C.8, `--export-dir` and `--dump-sweep-csv` decode their path through `nativeArgToUtf8`. Ruling 29 covers `--state-dir` and `--open` (but see H3). Every other path flag still goes through the ANSI code page (E17 rulings 33, 50 and 52).

**S7. cryoparity.** From `native/` after the S1 build (native/README.md "Transitional parity tooling"):

```powershell
$env:CRYO_VALIDATION_DIR = "$PWD\..\validation"
.\build\dev-w64devkit-full\apps\cryoparity\cryoparity.exe --backend cpu --check-determinism
.\build\dev-w64devkit-full\apps\cryoparity\cryoparity.exe --backend gpu --check-determinism
```

Exit 0: every case passes and the two ledgers of `--check-determinism` are byte-identical. Exit 1: a case or the determinism check failed. Exit 2: usage or environment. Without `--out`, the ledger is written to `validation/reports/parity-<git-sha>.json`, inside the repository. Pass `--out` with a scratch path and do not commit the file (this document's advice: a change under `validation/` runs both batteries). `cryoparity::smoke` (labels `cpu;coolprop;golden`) covers the CPU path inside the battery.

**S8. `scripts/native/release.ps1`.** Command (AGENTS.md): `powershell scripts/native/release.ps1 [-Version x.y.z] [-Publish]`.

- Parameters (script header): `-Version` (default `0.1.0`), `-Ref` (default `HEAD`), `-Publish` (`gh release create v<Version>-<sha7>`), `-KeepTemp`, `-ByteReference`. `-ByteReference` arms `-DCRYO_GOLDEN_BYTE_REFERENCE=ON`; the script says to pass it only on a box that byte-matches all five `plate-e9-*` cases, and that this box did not on 2026-07-25. Do not pass `-Publish` unless the owner asks: it publishes a GitHub release (and see O17 on the tag it creates).
- What it does:
  1. It clones the committed `-Ref` to `%TEMP%\cryo-release-<sha7>`.
  2. It copies the CoolProp submodule from the local checkout, and fails if that submodule is not at the pinned commit.
  3. It configures `dev-w64devkit-full` with `-DCRYO_APP_VERSION=<Version>`.
  4. It runs the full ctest with no label excluded, then `run-gpu-gates.ps1` on the clone's build folder, then `cryoparity` on both backends.
  5. It packages `releases\cryostudio-<version>-<sha7>\` and its zip (contents in B22), then deletes the clone.
  6. It smokes the packaged exe with `--open validation\designs\plate-e1-sample-r134a.design.json --plate-use-sample --run-plate --plate-async --plate-backend gpu`.
- It needs `node` (for the third-party notices) and a `shaderFloat64` GPU. A run takes hours of machine time (`docs/specs/1D-guides-and-feedback-forms.md`, build step 5).
- Expect `release: OK - <zip>`. Any failure prints `release: FAIL - <reason>` and exits 1. A smoke exit of 125 (the packaged exe fell back to the CPU) fails the lane, and so does smoke output without `matches sync=1`.
- Step 1D.5 changes this script. Until it merges, the package carries no `docs\user` folder.

**S9. `scripts/native/run-gpu-gates.ps1`.**

- Parameters: `-BuildDir`, default `native\build\dev-w64devkit` (not the `-full` folder of S1), and `-OutDir`, default `validation\reports`. By hand, pass the S1 folder: `scripts/native/run-gpu-gates.ps1 -BuildDir native\build\dev-w64devkit-full -OutDir <scratch folder>` (parameter names from the script, values from this document).
- It runs `ctest -L gpu` and writes `gpu-<sha>.json` (schema `cryo-gpu-gate-v1`: device, test counts, perf against `gateMsPerIter` 2.0).
- Exit 0 for status `pass`, `skipped` or `no-gpu-tests`; exit 1 for `fail` or a build folder that is not configured. A `skipped` status exits 0, so report it as not executed. What to expect is in P5.
- AGENTS.md makes the script mandatory for a pull request that touches `native/shaders/**` or `libs/conduction/src/vk/**`. E17 ruling 41 lists it as not yet run for 1C.6 (the swapchain copy).

**S10. `scripts/native/qualify-e16.ps1`.**

- Parameters: `-BuildDir`, default `native/build/dev-w64devkit`; `-OutDir`, default `native/build/dev-w64devkit/e16-qualified`; `-Repeats`, 3 to 10, default 3. When you run it, pass `-BuildDir native/build/dev-w64devkit-full`, or build the lighter preset first. It needs `cryostudio_e16_benchmark.exe`, which builds with the tests.
- It throws if replay identity changes across repeats or if a named budget fails. The budgets: median solve at most 5000 ms, process peak at most 536870912 bytes, resolution target met.
- No E17 or E18 step requires it. `docs/design/e17-long-double-audit.md` asks for a Windows run as the new record after platform step P2, with its time against the E16 budgets. The Adaptive version it would now record is `adaptive-hmm-0.1.2` (1D.8), not the `0.1.1` that the audit names. On the wave tree it is `adaptive-hmm-0.1.3` (step 1D.12).

**S11. The `native-msvc` second-compiler check.**

- It is the `native-msvc` job of `.github/workflows/ci.yml` (`windows-latest`, MSVC). Its steps, from `native/`: `cmake --preset ci-msvc -DCRYO_BUILD_COOLPROP=ON`, `cmake --build build/ci-msvc`, `ctest --test-dir build/ci-msvc -LE gpu --output-on-failure`.
- The workflow runs on `workflow_dispatch` only. Its header comment names `gh workflow run ci.yml` or the Actions "Run workflow" button, and a dispatch also runs the web `build` job. The owner dispatches it; a session never does (AGENTS.md).
- Both kickoffs require it before anything from E17 or E18 merges to main. The owner records the run's result and commit in an evidence entry (section 7). What it proves and what to watch: P4.

### Floating-point and determinism rules a Windows build keeps

**S12.** From AGENTS.md "Determinism rules", native/README.md "Floating-point / determinism policy" and D-E17-12:

- GCC builds use `-std=c++20 -ffp-contract=off` on CMake's default Release flags `-O3 -DNDEBUG`. MSVC uses `/O2 /std:c++20 /fp:precise` with `cmake/fp_contract_off.h` forced in. `canary::fp_contract` fails if contraction comes back; it must pass here. Nobody has checked that the w64devkit build gets exactly these flags (platform step P3 checked Linux only). Suggested, not from the repository: `Select-String -Path build\dev-w64devkit-full\build.ninja -Pattern 'ffp-contract=off' -List`.
- `long double` is 80-bit x87 here and 128-bit on aarch64. Numerical code may not depend on its width (D-E17-12). Platform step P2 removed it from numerical code (`docs/design/e17-long-double-audit.md`).
- No `chrono` or `rand` in `native/libs/conduction`; no `hardware_concurrency` or `chrono` in `native/libs/plate` sources. The CPU conduction pool gives byte-identical results at any thread count.
- GPU results are byte-deterministic per device and are only tolerance-compared with the CPU.
- A new optional input leaves results byte-identical when it is absent; canonical JSON writes no key for an absent value.
- The floodedPool transient goldens use their tolerance tier unless the build sets `-DCRYO_GOLDEN_BYTE_REFERENCE=ON` (default OFF). Every other native golden is byte-gated here too.

### Rules for a session that works on this branch

- **S13. Claim before starting (E17 ruling 30; E18 ruling 23 applies it to E18).** Fetch the integration branch, set the step's State cell in the ledger of its status file to `IN PROGRESS (Windows session, claimed <YYYY-MM-DD>)`, which is the form the 1D.9 row uses, and push that before any other work. The claim commit goes onto `agent/e17-e18-integration` itself, as the Linux session's claim commit `007b3db3` did for 1D.8 and 1C.8. Do not start a step that another session has claimed. 1A.4 reads `RESERVED (Windows session, 2026-11-24)` and is held for this session; 1A.6, 1D.5 and 1D.6 read `NOT STARTED`.
- **S14. One branch and one pull request per step** into `agent/e17-e18-integration`, with the branch name from the kickoff's branch table: `agent/e17/1a.4-autosave`, `agent/e17/1a.6-docs-ledger`, `agent/e17/1d.5-packaging`, `agent/e17/1d.6-guide-fixes`. Nothing merges to main without the owner. A step changes only the files that its spec's change table lists (E18 kickoff, "How a step runs"). It stops and reports when the spec and the code disagree.
- **S15. Merge commit, no squash (E17 ruling 25).** A step branch takes in the integration branch by a merge commit whose message ends with the session's trailer. Fix commits go on the pull request's own branch (ruling 27).
- **S16. Records go in the step's own pull request (E17 ruling 10).** The pull request fills the step's ledger row and appends its evidence entry. The implementer sets the row to `IN REVIEW` and does not tick the kickoff checkbox. The orchestrator ticks it and writes `MERGED (PR #n)` when the step merges (E18 ruling 15). That the orchestrator is today the Linux session is this document's reading of E17 ruling 27.
- **S17. Contract headers.** These rows apply to a change to `app_state.hpp`, `graph_types.hpp` or `types.hpp`, or to a header whose banner says it is [F]-owned: `chrome_state.hpp`, `tubes/routeSync.hpp`, `plate_geometry.hpp`, `ph_diagram.hpp`, `results_view.hpp`, `plate_panels.hpp`, `loop_panel.hpp`, `presets.hpp` (E17 ruling 17, E18 ruling 16). Such a change appends one row per header, in the same pull request, to the E17-F1 table (E17 steps) or the E18-F1 table (E18 steps) of the kickoff. The row gives the step, the header and the declarations added or changed; the Reviewed cell is left for the [F] reviewer. E17-F1 reopens for the rows 1A.4 adds (E17 ruling 50).
- **S18. Verification on Linux before merge (E17 ruling 27, as it stands).** Each pull request from the Windows session is verified on the Linux machine before it merges: first the gates of record on the pull request's head, then an independent review whose blocking findings a second agent tries to refute. A step built on Linux is likewise listed for a run of the Windows battery.
- **S19. Not executed is never passed (E17 ruling 9).** A test that cannot run, or that skips, is reported as not executed, with the reason.
- **S20. Pins minted on Linux are not re-minted here.** If the Windows build does not reproduce a byte pin minted on Linux, the test fails here and is reported, not changed. The owner chooses between a golden per platform and the tolerance tier behind `CRYO_GOLDEN_BYTE_REFERENCE`. P7 to P21 give the pins and the procedure. The sources:
  - E18 ruling 8 as amended, and ruling 34, name the 2D.5 self-golden, `validation/golden/expected/native-sp/plate-sp-waterblock.json`.
  - The E18 owner list's bullet on ruling 45 extends "do not re-mint them on Windows" to 2E.8's five fingerprint pins, the 2D.8 `solver_thread` pin, the generated-serpentine dump pin and the E15 loop SHA-256 values.
  - E18 ruling 43 names the two 2A.6 tests.
  - Treating every other pin minted on Linux the same way is this document's reading of ruling 34's reason: a re-mint here would break the byte gate on Linux.
- **S21. Records are append-only.** Each step appends a dated entry to the evidence log of its status file. The E18 file's log says "Entries are append-only; a later correction is a new entry"; the E17 file's log says each step "appends one dated subsection". A wrong statement is marked "Superseded:" rather than deleted, as the 1A.3 entry does. The rows of E17-F1 and E18-F1 and the amendments in `docs/PLAN-v2.md` are append-only (the kickoffs). Changes under `validation/` are additive within an epic, and accepted deviations are recorded as "Recorded, accepted: …" (AGENTS.md).
- **S22. The web app is frozen (AGENTS.md "Web app frozen"; E17 rulings 45 to 47).** No web feature, no web/native parity work, and no new test of native behaviour or of repository documents under `src/`.
  - `npm run gates:web` runs for a change under `src/`, `validation/`, `scripts/` or the package files, and for nothing else (E17 ruling 47; the AGENTS.md paragraph spells out only the `native/` and `validation/` cases). 1D.5 edits `scripts/native/release.ps1`, so its pull request runs the web gate.
  - Re-minting the web goldens on win32/node24 closes when the owner confirms the [F] default of E17 ruling 45 (f) (O14). That default keeps the 48 files minted on linux/node22 (AGENTS.md), and they are tolerance-gated here.
  - These older texts still say win32/node24 and predate the freeze: consequence 3 of both kickoffs, the E18 status file's header and the native/README.md bullet "Web goldens".
- **S23. Never run `npm install`.** Dependencies are preinstalled on this machine; on a fresh clone run `npm ci` (AGENTS.md).
- **S24. No cloud CI dispatch.** Cloud CI is `workflow_dispatch` only; never add a trigger or start a run (AGENTS.md). `native-msvc` belongs to the owner (S11).

### What the Linux machine holds

**State on 2026-12-08, after wave 30.** The Linux session holds no file. Wave 30 is on `agent/e17/wave30` and its four step branches under `agent/e17/`, with no pull request. It changed, under `native/apps/cryostudio/`: `document_session.cpp` and `.hpp`, `window_app.cpp`, `win32_dialog.cpp` and `.hpp`, `window_lifecycle_e2e.cmake`, `CMakeLists.txt` (one comment), `README.md`, and the tests `document_session_test.cpp`, `help_docs_test.cpp` and `e16_defaults_test.cpp`; under `native/libs/`: `app/src/app_state.cpp` and its test, two literals of `app/tests/run_record_test.cpp`, `plate/src/adaptive_plate.cpp` and its test, `core/include/cryo/adaptive_field.hpp`, and one declaration in the mesher (`conduction/include/cryo/adaptive_mesh.hpp`, with the matching line of `adaptive_mesh.cpp`); outside them, `docs/RELEASE-NOTES.md` and a dated amendment to `docs/design/e16-adaptive-plate.md`. The E19 work of the other session is based on the same commit of the preview branch; compare your files with `agent/e17/wave30` and with `agent/e19/` before you start (B5). Since 2026-12-09: the first E19 steps run at that commit, and the E19 change of the default voxel caps starts from the tip of `agent/e17/wave30` (E17 ruling 69 (f)). The paragraphs below describe earlier states and are kept as the record.

**State on 2026-11-25, after wave 29.** The Linux session holds no file. Platform step P6 (PR #171) and step 1A.8 (PR #172) are merged (E17 ruling 60). Under `native/apps/cryostudio/` they changed `document_session.cpp` and `.hpp`, `window_app.cpp` (the bodies of `recoverAutosave` and `autosaveTick`, which now call `recoverWindowAutosave` and `tickWindowAutosave` in `document_session.cpp`), `win32_dialog.cpp` (one line), `CMakeLists.txt` (one time limit), `window_lifecycle_e2e.cmake`, `tests/document_session_test.cpp` and `tests/plate_panel_model_test.cpp`; outside it, `docs/RELEASE-NOTES.md`. `window_startup.cpp` and `.hpp` were not changed. All of these are free again. The next paragraph describes the state between waves 28 and 29 and is kept as the record.

**State on 2026-11-25, after wave 28.** The Linux session holds these files, one step after the other (E17 ruling 59). For platform step P6: `native/apps/cryostudio/tests/document_session_test.cpp`, `tests/plate_panel_model_test.cpp` and `window_lifecycle_e2e.cmake`. For step 1A.8, which follows it: `document_session.cpp` and `.hpp`, `window_app.cpp`, `win32_dialog.cpp` and `tests/document_session_test.cpp`, and by inference `window_startup.cpp` and `.hpp`, where the functions without ImGui are likely to go. Step 1A.6 changes documents only and does not wait. The paragraphs below describe the state before wave 28 and are kept as the record.

**S25.** Step 1D.9 is merged (`dd733ee5`, PR #167, E17 ruling 56). It changed `native/libs/app/src/app_state.cpp` (template creation), one comment in `native/libs/app/include/cryo/app/app_state.hpp`, `native/apps/cryostudio/ui/platelab/controls_panel.cpp` (the Voxel size block), one tooltip in `native/apps/cryostudio/ui/platelab/geometry_panel.cpp`, five test files (`e16_defaults_test.cpp`, `solver_thread_test.cpp`, `plate_panel_model_test.cpp`, `app_state_test.cpp`, `cold_plate_state_test.cpp`), `docs/user/getting-started.md`, `docs/RELEASE-NOTES.md` and the records. Those files are free again.

What 1A.4 should know of it: under the native creation policy a template creation now sets `plate.voxelSize`, `plate.maxSolidCells` and `plate.maxTotalCells` every time (E17 ruling 55). They are saved fields and part of the document key, so a template creation marks the document modified exactly as before.

Step 1A.7 is merged (`f8b3adf9`, PR #166, E17 ruling 54). It changed `window_staging.cpp` and `.hpp`, `plate_import.cpp`, `plate_e2e_cli.cpp`, `cycle_cli.cpp`, `CMakeLists.txt` and `tests/window_staging_test.cpp`, all under `native/apps/cryostudio/`, and none of `window_app.cpp`, `app_state.cpp` and `app_state.hpp`. Those files are free again. A command-line design path now reaches `openWindowDesign` through `openStartupDesign` (`window_staging.hpp`); if 1A.4's startup scan opens a file named on the command line, it uses that function.

The Linux session has no step open on these files. The 404a measurement ran on a scratch branch that is not merged (E17 ruling 57); no step follows from it until the owner chooses (O51). Compare your files with the open pull requests before you start all the same (B5).

The kickoff's rule, under "Landing order and shared files" in `docs/PLAN-E17-kickoff.md`: "Two changes to `window_app.cpp`, `native/libs/app/src/app_state.cpp` or `native/libs/app/include/cryo/app/app_state.hpp` never run side by side; they run one after the other. Before a step starts, its agent compares the step's files with the open pull requests." The E18 kickoff words it "a second change to any of them starts only after the first has merged". 1A.4 edits `window_app.cpp` (the kickoff's reading of spec 1A), and 1D.9 edits `app_state.cpp` and `app_state.hpp`.
- 1D.9 has merged, so on the strict reading too 1A.4 may change the three files now.
- 1D.5 and 1A.6 add to `docs/RELEASE-NOTES.md`; the kickoff resolves such conflicts at merge.
- 1D.6 fixes the guide that 1D.9 rewrites, so it starts after 1D.9 (inference).

## 2. Steps to build on the Windows machine

There are four steps, in this order: 1A.4, 1A.6, 1D.5, 1D.6. 1A.6 needs 1A.4. The release that 1D.5 proves and 1D.6 uses must be cut after 1A, 1B and 1C have landed, so 1A.4 and 1A.6 come first. The step lines are in docs/PLAN-E17-kickoff.md under "Milestones"; the rows are in the ledger of docs/design/e17-document-workflow-status.md.

### 2.1 Rules for every step

- **B1. Claim before you build.** S13 gives the rule (E17 ruling 30), the form of the State cell and today's states.
- **B2. One branch, one pull request, evidence inside it.** As S14 to S16: the branch names, the merge commit with the trailer and never a squash, and fixes on the pull request's own branch. The pull request also fills the ledger row and appends a dated evidence entry with every command and the output relied on.
- **B3. Verification on Linux before merge.** As S18. Expect findings about the POSIX side, which this machine cannot compile (B12).
- **B4. Gates on this machine.** Build and run the battery as S1. Expect the count in P1 and the known open items in P2 and P3. Record a failure that also happens on the integration tip without your change as found; do not fix it in your step. Report a test that cannot run as "not executed" (S19). The web gate is S22.
- **B5. Shared files.** As S25. Compare your files with the open pull requests before you start. 1D.9 has merged, so `app_state.cpp`, `app_state.hpp` and `window_app.cpp` are free.

### 2.2 Step 1A.4 — Autosave and recovery

**Merged on 2026-11-25 as PR #168 (E17 ruling 59).** B6 to B17 are kept as the record of what bound the step; B18 still feeds 1A.6. What the Linux verification found is in the E17 status file, entry "Wave 28 merged": no blocking finding, a departure from the spec accepted (the lock file is kept until a clean exit), and the gaps that became step 1A.8.

**B6. The step.** Kickoff line: "[O] 1A.4 — Autosave and recovery — the scheduler on the D-E17-1 interval, the writer worker and its delete ordering, the session lock and meta file, the startup scan and the Recover, Discard or Later modal, with a log line per autosave. Tests: a serialize timing on the largest validation design with geometry, recorded before merge; also `cryostudio::document_session` autosave, orphan and delete-during-write cases (8) and the recovery cases of `gpu::window_lifecycle` (9). Needs: 1A.2, 1A.3." Both are merged. Tier [O]. Effort is high, because E17 ruling 43 sets high effort for persistence and concurrency work. The design text is spec docs/specs/1A-save-prompt-save-as-and-autosave.md, section "Autosave and recovery" (file names, session id `<pid>-<start time>`, delete order, orphan rule), and the rows of its change table that the 1A.2 evidence entry marks for 1A.4. Stop and report if the spec and the code disagree.

**B7. What already exists (checked in the code at `fe67775f`).**

| Piece | Where | State |
| --- | --- | --- |
| `AppState::serializeDesignCopy()` | native/libs/app/include/cryo/app/app_state.hpp | Bytes `serializeDesign()` would return, from a copy; `doc_` and `docGeneration_` untouched. Pinned by the "K1 copy" case of `app::edit_history`. |
| `AppState::writeDesignWith(write)` | same header | Adopts the patched copy only when `write` returns true. |
| `saveDesignFileAtomic`, `writeProjectFileAtomic` | native/libs/app/src/project_file_io.cpp | Temp file `<target>.cryo-tmp-<pid>-<n>` (CreateFileW share 0 on Windows, `O_EXCL` 0600 on POSIX), flush, rename. The autosave writer can reuse `writeProjectFileAtomic`. |
| `loadDesign`, `markDocumentUnsaved`, `documentKey`, `documentDirty` | app_state.hpp | All present; `markDocumentUnsaved`'s comment names the recovered autosave. |
| `DocumentSession`, `PendingAction::Recover`, `DocumentEventKind::Recover`, the three hook lists | native/apps/cryostudio/document_session.hpp | Present. `PendingRequest::argument` is reserved for the recovery session. |
| `formatWindowTitle(path, modified, recoveredFrom)` | document_session.hpp | Builds `<file> (recovered)*`; the shell's call in `window_app.cpp` does not pass `recoveredFrom` yet. |
| `resolveStateDirectory(override, frameLimited)` | document_session.cpp | `--state-dir`, else `_wgetenv(L"APPDATA")\CryoStudio`, else XDG on POSIX. An empty result means disabled, and the result is always empty under `--frames` without `--state-dir`. |
| `RecentFiles` | document_session.hpp/.cpp | Loaded in `runWindowSession` from `resolveStateDirectory(opts.stateDir, opts.frameLimited)`. |
| Recover replace | `makeDocumentPorts`, port `replaceDocument`, in window_app.cpp | Returns "design recovery is not available yet". `chooseSavePath` defaults to the current name or `dateStampedSaveName()`. |
| Autosave scheduler, writer, lock, meta, scan, modal | — | Not built anywhere. |

**B8 to B16. Rules that bind 1A.4.** There is one rule per decision or ruling, stated from the ruling's text.

| Id | Source | Rule |
| --- | --- | --- |
| B8 | D-E17-1, E17 ruling 1, spec 1A Q1 and Q2 | Interval `\max(60\ \mathrm{s},\ 50\, t_{\mathrm{serialize}})` from the last measured serialize; no user setting. A recovered design opens as Untitled: `loadDesign`, then `markDocumentUnsaved`, with an empty path. The title shows the original file name ('<file> (recovered)*'), and Save As offers `meta.originalPath` as its default. If the owner says "a flat 60 s" before merge, use that instead (O2). |
| B9 | E17 ruling 12 | A fresh `AppState` reads clean, so a plain launch is not modified and must not autosave until a real edit. |
| B10 | E17 ruling 13 (corrected by ruling 49), spec "Autosave and recovery" | Modified means `documentKey()` differs from the key at the last save or load; it is never a byte compare. An autosave fires when four things hold: the design is modified, the key has changed since the last autosave, no item is active, and no write is in flight. An autosave calls neither `markDocumentSaved` nor `markDocumentUnsaved`, fires no lifecycle hook and never touches a `.cryoruns` sidecar. `documentDirty()` and the '*' are the same after it. Only Recover calls `markDocumentUnsaved`. |
| B11 | E17 ruling 28, D-E17-12 | Autosave, lock, meta and scan live under the folder that `resolveStateDirectory` returns. An empty result turns autosave and recovery off; that happens with no `--state-dir` under `--frames`, or with a relative or empty `XDG_STATE_HOME` and `HOME`. Inference, by analogy with ruling 28's rule for the recent list: a damaged or odd autosave folder must not stop or block startup. Spec risk row: if the lock cannot be created, disable autosave for the session, show a banner once, and never offer a session whose lock state is unknown. |
| B12 | E17 ruling 29, D-E17-12, E17 ruling 9 | Lock: on Windows, `CreateFileW` with share 0, as the spec gives it. On POSIX, an exclusive non-blocking `flock` on the lock file, held for the life of the session. Spec 1A's "Windows only" is overridden: tests 8 and 9, recovery and lock cases included, must execute on Linux (Gate α). Paths come in as UTF-8 (`--state-dir` is parsed from `GetCommandLineW` through `parseWindowsCommandLine`). Build every autosave path through `std::u8string`, as `document_session.cpp` does, never through the ANSI code page. This machine never compiles the POSIX branch (`check-mingw-cross` is the reverse check: Windows code on a Linux host), so the Linux verification (B3) is the branch's first compile and run. Keep a helper that one platform uses inside that platform's `#ifdef`; a POSIX-only helper broke wincross under `-Werror` in 1A.3. |
| B13 | E17 ruling 36, amended by 49, bound by 50 | The autosave serializes on the UI thread with `serializeDesignCopy()`, never `serializeDesign()`, and hands the bytes to the worker. Nothing is serialized off the UI thread. `t_serialize` is the time of that call. |
| B14 | E17 ruling 42 | The Help opener's child closes every descriptor from 3 up, so the POSIX lock does not leak through it. Inference: the zenity dialog child (`runZenityRaw` in native/apps/cryostudio/win32_dialog.cpp) does not close them, so open the POSIX lock file with `O_CLOEXEC`. On Windows, keep the default non-inheritable handle (null security attributes). |
| B15 | E17 ruling 43 | High effort for this step (persistence and concurrency). |
| B16 | E17-F1 (kickoff section), rulings 49 and 50 | E17-F1 is closed and reopens for the rows 1A.4 adds. If 1A.4 changes `app_state.hpp`, `graph_types.hpp`, `types.hpp` or a header whose banner says it is [F]-owned (S17), append one row per header to the E17-F1 table in this pull request. [F] reviews the row before merge and before gate 1. Inference: every AppState call that 1A.4 needs already exists (B7), so it may need no row. |

**B17. Tests for 1A.4.** Do not copy the spec's scripts; read spec 1A tests 7, 8 and 9.
- Test 8, `cryostudio::document_session` (native/apps/cryostudio/tests/document_session_test.cpp, whose header says the autosave tests land with 1A.4): the spec text stands. Changed since the spec: it runs on Linux against `flock` too; the writer-delay test hook belongs in `document_session.cpp`; the `.cryo-tmp-*` names are the ones `writeProjectFileAtomic` makes.
- Test 7, the autosave part, in the same test: an autosave logs no hook.
- Test 9, the recovery case of `gpu::window_lifecycle` (native/apps/cryostudio/window_lifecycle_e2e.cmake). Expected lines in run 1: 'recovery: 1 candidate', 'close: unsaved prompt', 'rendered 8 frames'. In run 2: 'close: clean exit', 'shutdown clean'. Changed since the spec: 1A.3 made the file set `APPDATA`, `XDG_STATE_HOME` and `HOME` to a scratch folder, and at the end assert that no `CryoStudio` folder appeared under any default; keep that assertion green. The test is labelled `app;gpu` and has no skip return code: with no Vulkan device the window exits 1 and ctest reports a failure, never a pass.
- Spec 2E test 7, the autosave case, in `cryostudio::run_history_session` (native/apps/cryostudio/tests/run_history_session_test.cpp): "Autosave creates no *.cryoruns file". 2E.3 merged first, so 1A.4 adds it (E18 kickoff, 2E.3 line; docs/design/e18-plate-authoring-status.md, 2E.3 entry "Test 7, autosave case: not built and not executed"). Update that test's header comment. Gate ε of E18 also needs "neither headless paths nor autosave write a sidecar".
- Serialize timing, before merge (step line and Gate α). The repository gives no command. No design under `validation/designs/` embeds geometry. The one validation mesh is `validation/meshes/cpu-evap.stl` (297 kB), which the 1A.2 evidence uses with `validation/designs/cpu-evap-import.design.json`. Inference: time `serializeDesignCopy()` on that pair with the mesh imported, and also on a larger real STL if one is at hand. Record bytes, ms and the resulting interval, on Windows and on Linux.
- Then the full battery (B4).
- If a result differs: fix a failing case in the step. A spec sentence that the code cannot meet is a reason to stop and report.
- Record: the 1A.4 ledger row and evidence entry in docs/design/e17-document-workflow-status.md (B2), with the timing in that entry. Also add a line to the 2E.3 part of docs/design/e18-plate-authoring-status.md saying that test 7's autosave case now runs (inference: the E18 file is where that test is tracked).

**B18. What waits on 1A.4.** Step 8 of the 1A manual script (spec 1A test 11, run in 1A.6). Two sentences in native/apps/cryostudio/README.md: "autosave (when it is built, step 1A.4) never touches one" and "(Recover does not replace the design yet in this build.)"; 1A.6 rewrites both. The `--state-dir` row there says "for Open Recent" only.

### 2.3 Step 1A.6 — Docs, ledger and manual pass

**After wave 29.** Step 1A.8 changed two things that 1A.6 documents (E17 ruling 60). When an undo takes the design back to its saved state, the session deletes its autosave at the next due check, which can be up to one autosave interval later (60 s for the designs measured); a crash after that offers nothing, and a crash before it still offers the undone edits. And the Save As dialog of a recovered design shows an original name outside ASCII correctly on Windows (compiled, not yet run). `docs/RELEASE-NOTES.md` already has an Unreleased entry for 1A.8; 1A.6 adds its own and does not rewrite that one.

**B19. The step.** Kickoff line: "[S] 1A.6 — Docs, ledger and manual pass — the cryostudio README, the dated `docs/PLAN-v2.md` amendment, the release-notes entry, and the manual script; the rule block moved to 1A.6a ([F] ruling 45). Tests: the thermal engineer walk-through (11, manual GUI). Needs: 1A.1 to 1A.4 and 1A.6a." Effort is medium (documentation, E17 ruling 43). The repository gives no command for the docs. Contents:
- native/apps/cryostudio/README.md: the File menu, the autosave location under the state folder, Recover, `--state-dir` covering autosave, and the two sentences of B18.
- docs/PLAN-v2.md: a dated, append-only amendment for 1A. None exists yet (the 2026-11-24 amendments cover 1B, 2A, 2B, 2C, 2D, E15 and the web freeze).
- docs/RELEASE-NOTES.md, Unreleased: the File menu, the save prompt, the demo reset and autosave recovery (spec 1A change table). No such entry exists yet.
- The two items of E17 ruling 26 left after 1A.6a:
  - The Python bullet of native/README.md must say that configure stops without Python 3 even when the generated headers exist (`cmake/CoolProp.cmake` fails when no interpreter is found).
  - The `dev-linux-gcc` description in native/CMakePresets.json must stop presenting the transient-golden tolerance tier as Linux-only. AGENTS.md says the floodedPool transient goldens use it on every machine unless `-DCRYO_GOLDEN_BYTE_REFERENCE=ON` is set.
- native/README.md's "Web goldens" bullet still says win32/node24. It can say what AGENTS.md says: 48 files minted on linux/node22 (S22).
- If `CLAUDE.md` or `AGENTS.md` changes, both change in one commit. Check with `diff <(tail -n +2 CLAUDE.md) <(tail -n +2 AGENTS.md)` (the 1A.6a ledger row), which must print nothing.

**B20. The manual pass.** Run spec 1A test 11 (M1) on the built `native/build/dev-w64devkit-full/apps/cryostudio/cryostudio.exe`. Changed since the spec:
- Step 8 needs 1A.4.
- Step 4's Ctrl+Z now goes through the single undo history of 1B.
- The File menu labels are New, Open..., Open Recent, Save, Save As..., Export and Exit, and 'Demos' is a top-bar button.
- Not in the spec's script, from D-E17-1: after step 8, File > Save As should offer test-a.cryostudio.json's original path.

Expect the spec's "Passes when" line for each step. If a step fails, record what the window showed and fix it in a follow-up step, not in 1A.6. Record the result in the 1A.6 evidence entry. Until a person runs the script, record test 11 as NOT RUN, the form the E15 and E18 records use for manual scripts that have not run.

### 2.4 Step 1D.5 — Packaging and release notes

**Merged on 2026-11-25 as PR #169 (E17 ruling 59), without a run of the release lane.** B21 to B23 are done. B24, the lane run and the look at the packaged exe, is still open and goes with the release cut. One thing B24 says is now qualified: Help > Getting started guide opens the local copy only when Windows has a program for `.md` files (O60).

**B21. The step.** Kickoff line: "[S] 1D.5 — Packaging and release notes — `release.ps1` copies `docs/user` into the package, the `RELEASE.json` note is reworded, and the release-notes entry is added. Tests: one full local release lane run, which needs the owner's Windows machine. Needs: 1C.1 and 1D.3." Both are merged. See spec 1D build step 5 and its `release.ps1` row.

**B22. What `scripts/native/release.ps1` does today.** The lane is described in S8. The `-DCRYO_APP_VERSION=$Version` edit came from 1C.1 and has never run. The package holds `cryostudio.exe`, `shaders\compiled\*.spv`, `THIRD-PARTY-MANIFEST.json`, `LICENSE.txt`, `NOTICE.txt`, `THIRD-PARTY-NOTICES.txt` (written with node; fails closed), `reports\` and `RELEASE.json` (name, version, sha, ref, date, toolchain, gates, notes). It copies no docs.

**B23. What to add.**
- Copy `docs\user\*.md` into `<pkg>\docs`, flat, before `RELEASE.json` is written. Help looks for `<exeDir>\docs\getting-started.md` and `<exeDir>\docs\solidworks-export.md` (`resolveHelpTarget`, native/apps/cryostudio/ui/help_links.cpp). Step 3 of docs/user/getting-started.md tells the user to keep the `docs` folder beside `cryostudio.exe`. E17 ruling 42: `planOpenExternal` opens only an existing file strictly below the executable's directory.
- Reword the `notes` value, now "... Vulkan optional - solves degrade to the CPU engine without a shaderFloat64 device.", to say that the window needs a Vulkan driver and that solves run on the CPU (spec 1D). Inference: Plate Lab's "GPU (Vulkan f64)" toggle exists and is off by default, so "by default" is the accurate wording.
- docs/RELEASE-NOTES.md, Unreleased: one entry for the Help menu, the two guides, the About Release line and the issue forms, in 1A's format.
- Limits:
  - D-E17-7: `release.ps1` is the only setter of the version, so do not touch the version flow.
  - E17 ruling 40: the package ships its own guide, and the GitHub fallback stays `blob/main`.
  - Leave "private repo release" as it is. Repository visibility is the owner's (D-E17-9, O3).

**B24. Run the lane.**
- Before you run it, rebase on 1D.9, which changes the guide and the release notes.
- The command, parameters and requirements are in S8. The default `-Version` is 0.1.0 and the last released section of docs/RELEASE-NOTES.md is 0.8.0, so the owner picks the version.
- It needs the toolchain at `CRYO_TOOLCHAIN_ROOT` or `D:\cryo-toolchain`, the local CoolProp submodule at its pin, node on PATH, and a `shaderFloat64` GPU.
- Expect `release: OK - <zip>` and the smoke line `matches sync=1`, with `docs\getting-started.md` and `docs\solidworks-export.md` in the package.
- Then, by hand, start the packaged exe. Help > Getting started guide opens the local copy. Help > About / Credits shows 'Release: Cryo Studio <version> (<commit>)' with the `RELEASE.json` name (`releaseName` refuses control characters and names over 200 bytes, E17 ruling 50).
- If ctest fails in the lane, the known candidates are `gpu::plate_couple_parity` (P3) and the Waterblock exit-rise pin of `cryostudio::e16_defaults` (P7). Both are the owner's to settle, not 1D.5's: record the failure and stop.
- The web gate runs (S22), after `npm ci` on a fresh clone (AGENTS.md).
- Record: the 1D.5 row and evidence entry, with the lane's output and the `reports\` ledgers.

### 2.5 Step 1D.6 — New-user run-through

**B25. The step.** Kickoff line: "[S] 1D.6 — New-user run-through — the owner's named tester follows the getting-started guide from the release package; the [S] work is fixing the guide from the tester's report. The run-through itself is the owner's and is never marked done by an agent. Tests: new user solves a plate from the guide (9). Needs: a release cut after 1A, 1B and 1C land, 1D.3, 1D.5 and the named tester." An agent never plays the tester and never marks the run-through done.

**B26. What the owner supplies first** (kickoff, "Gate 1"):
- a tester who has not used the app, on a PC first checked for a Vulkan driver (O1);
- the release cut with `release.ps1` after 1A, 1B and 1C land, with the package carrying `docs/user` (1D.5);
- the labels `usability`, `went-back` and `feedback` (O5), and the D-E17-9 settlement: repository visibility, the engineers' GitHub accounts, a triage owner (O3).
- The issue forms show only from the default branch (inference; O1).
- Inference: cut the release after 1D.9 merges, because 1D.9 rewrites the guide's Waterblock sentences.

**B27. Pass rule and agent work.**
- Pass rule, from spec 1D test 9 and kickoff "Gate 1":
  - the plate is solved from section 2 of the guide within 10 minutes;
  - Convergence reads 'converged';
  - Energy balance is under 1 %;
  - Mixed exit T is 29.0 to 29.4 °C (28.0 to 28.2 °C at 40 g/s);
  - the guide opens from the package's docs folder;
  - the filed issue's Version line equals the About line and the export stamp.
- Watch: Linux measures 29.24 °C (1D.4 evidence). The 40 g/s value computes to 28.046 °C, at the low edge of its band; the 1D.4 evidence notes that nobody ran 40 g/s.
- Agent work: fix the guide from the tester's report on `agent/e17/1d.6-guide-fixes`. Every bold span stays a whole string literal in the native sources. getting-started.md stays under 800 words (744 after 1D.10, by `cryostudio::help_docs`; E17 ruling 58 lowered the limit from 900) and solidworks-export.md under 450. Check with `cryostudio::help_docs` (B4).
- Record: the owner records the run-through and its reading. The agent's evidence entry lists only the guide changes.

### 2.6 What the Linux machine can check afterwards

- **Can:** compile and run the POSIX lock, scan and recovery code, spec 1A tests 7, 8 and 9 and the 2E test 7 autosave case; compile every `_WIN32` branch with `check-mingw-cross`; run the full battery and review each diff (E17 ruling 27); run `cryostudio::help_docs` on guide edits; read `release.ps1` changes; run `npm run gates:web` for 1D.5.
- **Cannot:** the `CreateFileW` lock and the `_wgetenv(L"APPDATA")` folder at run time; recovery after a Task Manager kill; spec 1A test 11; the Windows serialize timing; the release lane, `run-gpu-gates.ps1` and the packaged exe; `ShellExecuteW` opening the packaged guide; the 1D.6 run-through.

## 3. First runs on Windows: the battery, the second compiler, the GPU gates, pins and timings

This is verification that needs no new code. Run it in the order below, on the integration tip (`fe67775f` or later), after the build in S1, from `native/` in a PowerShell whose PATH holds the w64devkit `bin` directory (AGENTS.md, "Native on Windows"). The entries are P1 to P30. Report every result by its id.

One rule covers every pin here: a value minted on Linux aarch64 that Windows does not reproduce is never re-minted or edited on Windows (P21; S20 gives its sources).

### 3.1 The native battery on the tip

**P1. Run the whole battery** with S1's ctest command.

What to expect:

- Linux: 275 of 275 on `c220d974` (E17 ruling 60), the tree with waves 28 and 29. The commits after it change only the records and this document.
- Linux, wave 30: 282 of 282 on `44713cc5`, branch `agent/e17/wave30`. That branch is built on the preview branch, which registers 311 tests; the 29 `spirv_current::*` tests are disabled on Linux.
- Linux, wave 31: 283 of 283 on `25332578`, the same branch. It registers 312 tests; the new one is `cryostudio::crash_dump`, whose thirteen Windows cases are skipped on Linux.
- Linux, wave 32, the merged tree `c13d9a26` (E17 ruling 74): The native gate gives `100% tests passed, 0 tests failed out of 283`, and the cross-compile gate gives `wincross compile check PASSED`. It still registers 312 tests: step 1A.11 adds none, and `cryostudio::crash_dump` now has 23 Windows cases, which are skipped on Linux.
- Windows registers more tests, and the difference comes from the preset. No CMake file registers a test under `if(WIN32)`: the `WIN32` blocks only define `VK_USE_PLATFORM_WIN32_KHR`, switch off GLFW's X11 backend and link `psapi`, `ole32`, `uuid` and `shell32`.
  - `dev-w64devkit` sets `CRYO_GLSLANG=ON`, and `cmake/toolchain-w64devkit.cmake` points `CRYO_GLSLANG_DEFAULT` at `glslang\bin\glslang.exe`. With that, `cmake/CompileShaders.cmake` turns on the 29 `spirv_current::<shader>` byte-compare tests, one for each `cryo_compile_shader` call in `native/CMakeLists.txt`.
  - `dev-linux-gcc` sets `CRYO_GLSLANG=OFF`, which registers those 29 tests `DISABLED`. A disabled test drops out of ctest's denominator (the E14 status file records this), so the 29 are not among the 275.
  - So expect 304 tests: 275 + 29. This agrees with the run at `b919cb22`, which counted 278: the 249 Linux tests of that day plus 29. No shader has changed since main at `195252e`. State on 2026-12-09: both sentences hold for the integration branch only. The preview branch, and so the wave, holds the shader repair of 2026-11-27, and the wave registers 312 tests ("Read this first").
  - 1D.9 added cases inside `cryostudio::e16_defaults` and other existing tests, and no new ctest: the Linux count is still 275. If the toolchain has no `glslang.exe`, the count drops to 275.
- The tests that take `_WIN32` branches are listed in S5, and C1 to C14 say what each branch does. In addition, `cryostudio::e16_defaults` prints `peakWorkingSetBytes` and fails if it cannot read it.
- A `gpu`-labelled test exits 125 and shows as skipped when Vulkan finds no device with `shaderFloat64`. A skip is not a pass (S4, S19). The run counts only if the GPU is visible (P2).

If the result differs: for a pin test, go to P7 to P21; for a GPU test, go to P2 and P3. Any other failure is a defect, because D-E17-12 makes both platforms supported: report it with the output and change nothing.

Record the commit, the w64devkit GCC version, the GPU and driver, the passed, failed and skipped counts, the total time, and each failure with its output (section 7). Write it as a dated evidence entry in `docs/design/e17-document-workflow-status.md` for E17 steps and in `docs/design/e18-plate-authoring-status.md` for E18 steps, where the earlier Windows runs are recorded.

**P2. The last recorded Windows runs and what the new run must settle.**

| Run | Commit | Result | Decided | What P1 must settle |
| --- | --- | --- | --- | --- |
| Combined battery, w64devkit GCC 16.1, Release | `b919cb22` (local; heads of PRs #100 to #103) | 260 passed, 17 GPU skips, 1 failed (`gpu::window_lifecycle`), 388.42 s, exit 8. Vulkan saw no physical device, and Windows reported error 43 on the RTX 5080. | GPU and window verification left pending (E18 status, 2B.2b and 2C.3b entries of 2026-11-21) | The full battery on the tip with the GPU visible and no skips |
| `gpu::window_lifecycle` after the driver moved to 621.01 | `066f1ea` | The device came back. A second failure, an expected recent path containing `native/..`, was fixed in `066f1ea`. The Windows session reports that the test passes. | That session's evidence. It was not re-run on Linux (E17 status, 1A.3 entry). | The test passes on the tip. Its script `window_lifecycle_e2e.cmake` changed after `066f1ea` (the 1A.3 fixes `23edbbd4` and `5b1cccb7`, which move `APPDATA`, `XDG_STATE_HOME` and `HOME` to a scratch folder) |
| `gpu::plate_couple_parity` after the same driver update | not recorded | The 0.5 mm self-rerun byte-identity check fails | It passed 52 of 52 runs on Linux. No GPU or shader source differs between main `195252e` and the tip (`native/shaders` and `native/libs/conduction/src/vk`). Settling it is listed under the E17 kickoff's "Outstanding for the owner". | P3 |
| Targeted runs for 1A.3, 2B.2b and 2C.3b | `8904c276` | The standalone test executables passed | Superseded by the Linux fixes, E17 rulings 28 and 29, and E18 rulings 20 and 21 as amended on 2026-11-23. The 2B.2b entry says its test "is no longer evidence for this step". | Covered by P1 |
| E16 Waterblock qualification, i9-13900K | before 2D | 41.1431, 41.1858 and 41.0863 s; worst process peak 184,033,280 bytes | Qualified (`docs/design/e16-release-qualification.md`) | P22 |

The note of 2026-11-21 that the Waterblock warned on Linux but not on Windows was false. It was corrected on 2026-11-23 in the E18 status file's 2C.3b entry, so there is nothing to test for.

**P3. Settle `gpu::plate_couple_parity`.** The procedure comes from the E17 kickoff, "Outstanding for the owner":
1. With driver 621.01, run the test 20 times on main at `195252e` and 20 times on the tip.
2. Log `fallbackReason()`, the CG iteration count of each solve and the final-temperature hash.
3. Then run it once with `CRYO_GPU_PRECOND=cheb` and once with `CRYO_GPU_CHUNK=uniform`.

The repository gives no command. Suggested, not from the repository: `1..20 | % { ctest --test-dir build\dev-w64devkit-full -R "gpu::plate_couple_parity" --output-on-failure }` in each build. The test prints each case's `|dT|inf`, the outer iteration counts and the headroom, and it prints `fallbackReason()` only when it skips. Logging each solve's fallback, CG count and hash therefore needs a temporary print that is never committed (inference).

What to expect: if main fails too, the cause predates E17. The two candidates found on 2026-11-23 are the silent per-solve CPU fallback in `GpuBackend::solve` and a missing transfer-to-host barrier before the staging readbacks in `cg_gpu.cpp`. Two older records point the same way (an inference): `docs/design/e14-load-placement-status.md` records the same assertion failing on Windows at `88a0354`, and `docs/design/native-cpu-multicore.md` records it as intermittent. Leave the gate and its tolerance unchanged. Record in the E17 status file the pass count for each commit, the logged lines and the two runs with environment variables.

### 3.2 Second compiler, GPU gates and release lane

The records require all three of these on the Windows machine before anything merges to main (E17 and E18 kickoffs, consequence 2 and "Outstanding for the owner"). None of them has run on any E17 or E18 commit. S8, S9 and S11 give the commands and parameters.

**P4. `native-msvc`.** The job, its steps and who dispatches it are in S11.

What it proves: everything compiles under MSVC with `/W4 /WX` (`cmake/Warnings.cmake`), `/fp:precise` and a forced `#pragma fp_contract(off)`, where `long double` is plain `double`, and the CPU battery passes there. It is the only second-compiler gate (`native/README.md`).

What to watch:

- MSVC has never compiled any E17 or E18 code.
- The `static_assert` on the member count of `ResultProvenance` in `export_stamp_test.cpp` was checked with GCC only (E17 status, 1C.1 entry).
- `stb_image_write` comes in as a SYSTEM include (MSVC `/external:I`). Its warnings under `/W4 /WX` and the stability of its output bytes under MSVC are unverified (E17 status, 1C.6 entry).
- The Linux-minted pins of 3.3 run here too, under the MSVC C library, so P21 applies to any of them that fails.
- `ci.yml` says the job had never run on a real runner as of N0.2, and that a first run may need iteration.

Record the run URL, the commit and the result of each step in the E17 and E18 status files.

**P5. GPU gates, `scripts/native/run-gpu-gates.ps1`.** The parameters, report schema and exit codes are in S9; pass the full build directory, as `release.ps1` does. Because the script exits 0 when every test skips, read the report: the status must be `pass` and the device must be the machine's GPU (the latest records name the RTX 5080). No E17 or E18 change touches the paths for which AGENTS.md makes the script mandatory: `git diff 195252e` of both is empty. The records still name it for 1C.6, which changed swapchain usage and frame recording (E17 ruling 41), and for the merge to main.

Expect `pass`, except that `gpu::plate_couple_parity` follows P3. Record the JSON report and its status line.

**P6. Release lane, `scripts/native/release.ps1`.** What the lane does is in S8 and B22.

What to watch:

- The lane stops at its first failed gate. A pin mismatch from 3.3 therefore fails the lane until the owner decides it (inference).
- Do not pass `-ByteReference` (P19).

Record `releases/cryostudio-<version>-<sha7>/reports/` (the GPU report and the two parity reports) and `RELEASE.json`.

### 3.3 Pins minted on Linux aarch64

Run each pin with the AGENTS.md single-test form, `ctest --test-dir build\dev-w64devkit-full -R "<name>" --output-on-failure`, and add `-V` where the value is printed. Every value below is read from the file in this checkout.

| Id | Ctest | What is pinned | Current value | File | Governs |
| --- | --- | --- | --- | --- | --- |
| P7 | `cryostudio::e16_defaults` | Waterblock exit rise (1D test 7); on the same line, `duty` within 0.4 W of 200 W and `totalPower` exactly 200 W | `kWaterblockExitRiseK` 2.3923 K, `kWaterblockExitBandK` 0.02 K. On Linux, since 1D.9 on the Uniform default, `exitRiseK=2.39233672080172` (`mixedExitT` 302.392336720802 K, `duty` 199.999145829719 W); before 1D.9, on the Adaptive template, `exitRiseK=2.3923367888969`. Read the waterblock line with `-V`, the command given in the 1D.4 entry of the E17 status file. | `native/apps/cryostudio/tests/e16_defaults_test.cpp` | E18 ruling 8; E17 rulings 39 and 52 (step 1D.9 keeps the pin and moves its check to the Uniform default run) |
| P8 | `cryostudio::e16_defaults`, `app::run_record` | Adaptive outcomes. The four bath templates end their first run `TargetMet` with no `E16_RESOLUTION_UNMET` (1D.8). `thermetery-2hp-404a-14900k` gives exactly one `THIN_FEATURE_UNRESOLVED` naming "a 2 mm wall". `AdaptivePlateField::algorithmVersion` is a string literal. | `adaptive-hmm-0.1.2`; on the wave tree `adaptive-hmm-0.1.3` (step 1D.12), and the 404a template as created gives no `THIN_FEATURE_UNRESOLVED` (step 1D.11; "After wave 30"). No Adaptive output is byte-pinned (1D.8 entry; platform step P2 entry). The test prints levels, cells and peaks at 17 digits; they are not pinned, and the Linux values are in the 1D.8 table. | `e16_defaults_test.cpp`, `native/libs/app/tests/run_record_test.cpp`, `native/libs/core/include/cryo/adaptive_field.hpp` | E17 rulings 23 (0.1.1), 51 and 52 (0.1.2), 63 (0.1.3) |
| P9 | `plate::singlephase_golden_test` | Native single-phase self-golden, a byte gate on every machine with no tolerance tier | SHA-256 `93e8594df1f4c10e8e27b81cdb78b682580012a5a0b9d1f1cbb47362206d02c0`, 699,172 bytes, `e7-sp-native-1.1.0`. With `-V` a pass prints `native-sp: plate-sp-waterblock: byte-match (699172 bytes)`; a failure names the first differing byte. | `validation/golden/expected/native-sp/plate-sp-waterblock.json` | E18 rulings 8, 34, 37 and 45. The "698991 bytes" in the E18 kickoff and the 2D.5 entry is stale. |
| P10 | `cryostudio::solver_thread` | The sp golden's columns, within the case's gates, so a ULP-level change in P9 does not fail it (inference) | Tmax 326.4179045398034 K within 0.001 K; Rjc 0.11817267764116196 K/W and totalDP 64.32334652746684 Pa within 5e-4 relative; five per-channel dP and hMean values; CHF values at `kAppPathRealizedRel` 1e-9 and `kLibmRel` 2e-13 | `native/apps/cryostudio/tests/solver_thread_test.cpp` | E18 ruling 45 |
| P11 | `cryostudio::plate_e2e_loop_secondary_curve` | Suction pressure of the 22.5 L/min floor arm, matched as message text | `-69804.6 Pa` on a `LOOP_PRESSURE_BELOW_FLOOR` row. The 2D.6 entry's Windows command still names -69907.4 Pa, which is stale. | `native/apps/cryostudio/plate_e2e_loop_secondary_curve.cmake` | E18 rulings 8, 30(d), 34 and 45 |
| P12 | `cryostudio::plate_e2e_loop_secondary_ua`, `cryostudio::plate_e2e_loop_secondary_cycle` | Closure iterations, compared with `==` | `-DEXPECT_ITER=3` (ua), `-DEXPECT_ITER=6` (cycle) | `native/apps/cryostudio/CMakeLists.txt` | E18 rulings 30(d) and 37 |
| P13 | `plate::source_body`, `props::custom_table`, `plate::singlephase_unit` | Bounds measured on Linux, not byte pins | `kChannelsEnergyRelErrorMax` 3e-6 (realized 6.56e-7 and 4.71e-7); wall residual within 1e-5 K (realized 1.235e-6 K); inlet-box peak drop within 0.004 of the rise per layer | `native/libs/plate/tests/source_body_test.cpp`, `native/libs/props/tests/custom_table_test.cpp`, `native/libs/plate/tests/singlephase_unit_test.cpp` | E18 rulings 30(d) and 45 |
| P14 | `cryostudio::plate_e2e_generator_mesh` (design pin only, no CoolProp), `cryostudio::plate_e2e_generator` (both pins) | SHA-256 of the saved generated serpentine and of its dump. The OUT1 == OUT2 check does not depend on the machine and must hold. | design `a945346eee5d517eb3608a25638d5fa5b3a1a611d910c23410983899a12e3532`; dump `ee2e056e8df533723935eab9d37fd0a7e5a03af28f51a11b5dce2cc838dccc1f` | `native/tests/fixtures/plate-generated-serpentine.sha256` | E18 rulings 8, 43 and 45 (the fixture's header also cites rulings 30 and 34) |
| P15 | `plate::cold_plate_generator` | FNV-1a 64 of the generated meshes and of the spec JSON | parallel mesh `0x9185c86dbbd8a497`, serpentine mesh `0x9a7c695c91249a5b`, serpentine JSON `0x6c80a094b4855557` | `native/libs/plate/tests/cold_plate_generator_test.cpp` | E18 ruling 8 |
| P16 | `cryostudio::run_fingerprint` | The five run fingerprints that recorded histories hold | E0 `fnv1a64:dd6c7aaf95a8d61b`, E1 `fnv1a64:c5a347c6a8e349ab`, flooded `fnv1a64:cb88fc52347d5595`, demo1 cycle `fnv1a64:a612d24e0a612af5`, one-station E0 loop `fnv1a64:5158a79f0bd0559c` | `native/apps/cryostudio/tests/run_fingerprint_test.cpp` | E18 ruling 45 |
| P17 | `cryostudio::png_write` | FNV-1a 64 of the encoded 2x2 PNG (79 bytes), from integer arithmetic only | `740e1380aeba8d53`. Vendored `stb_image_write` v1.16 at upstream commit `a570af1f`, header SHA-256 `39338e4875cfcd13c391bc96e78757b912d9ed27c0cf9d19db06eb8ce09ec23d`. | `native/apps/cryostudio/tests/png_write_test.cpp`, `native/third_party/stb/UPSTREAM.md` | E17 ruling 41. Staying at v1.16 or moving to v1.19 is the owner's choice (O6). |
| P18 | none (manual) | SHA-256 of the seven loop dumps, 1 thread equal to 4 threads | listed below | `docs/design/e15-coolant-loop-status.md`, "E18 2D.8 amendment re-record" | E18 rulings 8 and 45 |
| P19 | `cryostudio::transient_golden` | The golden tiers of the five `plate-e9-*` native transient goldens | `pulse-keyframes`, `step-junction` and `tieback-constant` are byte-gated on every machine; they were minted on Windows. `dynpool-pulse` and `gamma-film` use the tolerance tier unless `-DCRYO_GOLDEN_BYTE_REFERENCE=ON` is set (default OFF; `release.ps1 -ByteReference` arms it). | `validation/golden/expected/native-transient/`, `native/apps/cryostudio/CMakeLists.txt` | D-E9beta-libm (CMake comment). A Windows run keeps the default OFF: on 2026-07-25 the Windows box did not byte-match `plate-e9-dynpool-pulse` at byte 30. |
| P20 | `cryostudio::plate_e2e_loop_secondary_curve` with `-V` | The first code of the clamp arm | Either `LOOP_PRESSURE_BELOW_FLOOR` (march floor) or `PUMP_CURVE_NO_INTERSECTION` naming the pressure floor. Both pass. Record which one the line `clamp arm refuses, led by …` names. The test fails only on another code, on `ok=1`, or on the runout. | `plate_e2e_loop_secondary_curve.cmake` | E18 ruling 34 |

The P18 values come from the command in the E18 status file's 2D.6 entry, run once per fixture under `tests\fixtures\`:

```powershell
$env:CRYO_HOST_THREADS=1; build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open tests\fixtures\<name>.design.json --plate-use-sample --run-plate-loop --cpu-threads 1 --dump-plate-loop-json <out>; Get-FileHash <out> -Algorithm SHA256
```

Repeat it with 4 threads and check that each pair is identical. The heat arm is the curve fixture with `"heatToFluid": true` added after `"efficiency": 0.6`. The expected values:

- setpoint `7d6f621bb34b46fc5c772774542ae649cc75cf65cf661fb977333ec01bf048f7`
- UA `925e82eb3c196fe05ccbfcc81baf9f333c39f545eaa427fc8a7d7b57146e629a`
- cycle `3dba0a7af16be42c27debc595f9baed72c5f0500e16556ff3529d32734bd5469`
- curve `8d4c6aa50dfa6dda7d195632429dfc5747055077a7882e9be8608f79a671f013`
- heat arm `3b9f915ebed19298f94d264ba1d70ba51944590c746d4cded73140eff22cced7`
- `plate-e13-loop-series-e0` `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0`
- `plate-e13-loop-2x1` `0b0cf7f852dcad7815228a778e3470a1ff3885425f7768cd4ab286279a6904dc`

The 2x1 value is the aarch64 one. The E15 record already holds a different x86-64 value, `43c38881…`.

**P21. When a pin differs on Windows.**

- Do not re-mint the file or the constant, do not widen a band, and do not add a platform branch. A re-mint would fail the Linux gate of record, and for P9 it would also fail `cryostudio::solver_thread` (S20; `plate_e2e_generator.cmake` says the same).
- Report the full observed value, the expected value and the test output by id.
- Record the observed value in the status table. For P18, enter it in the E15 table as the Windows value, the way the E14 record does for the 2x1 dump.
- The test stays red until the owner chooses between a per-platform golden or pin and the tolerance tier behind `CRYO_GOLDEN_BYTE_REFERENCE` (O52).
- `plate::singlephase_golden_test` has no tolerance tier today; the 2D.5 entry says it deliberately has none. Choosing the tier for P9 therefore means building it (inference).
- For P7, the owner chooses a per-platform centre, a band wide enough for both, or something else (E17 status, 1D.4 entry).

### 3.4 Timings and qualifications to record

| Id | What | Command | Envelope | Linux value, where |
| --- | --- | --- | --- | --- |
| P22 | E16 Waterblock qualification, spec 2D test 10 | E18 status, 2D.6 entry: three fresh processes of `build\dev-w64devkit-full\apps\cryostudio\cryostudio_e16_defaults_test.exe waterblock` on the i9-13900K with nothing else running. Read `seconds=`, `peakWorkingSetBytes`, `qualified=1`, `channelConverged=1` and `outerIterations`. | Each run at most 45 s and 512 MiB, converged | 27.98 to 29.84 s on a loaded host, resident set up to 208,531,456 bytes, 24 outer iterations, 23,670 cells, `E16_RESOLUTION_UNMET` only. These are not comparable with Windows. Recorded in `docs/design/e16-release-qualification.md` and under `e18Step2D6WaterblockRerun` in `docs/design/e16-default-workload-evidence.json`. |
| P23 | Cost of the thin-feature check (2C.5, 2C.5b) | No command in the repository; the Linux harness was a scratch script. The step must A/B the check's share of a single 1 mm Uniform CPU run on `cpu-evap.stl`, of the cycle-coupled search and of a 3 mm solve-for. | Spec 2C's 5 percent line for repeated preparations | Single 1 mm CPU run 4.5 to 8.8 percent. Coupled search 11.4 percent before the cache and 3.2 percent after. 3 mm solve-for 0.068 to 0.090 s. Sources: E18 rulings 28 and 33; the 2C.5 and 2C.5b entries of the E18 status file. |
| P24 | Adaptive geometry preparation before and after platform step P5 | No command in the repository; the Linux harness was a scratch script. Suggested, not from the repository: `scripts/native/qualify-e16.ps1 -BuildDir native/build/dev-w64devkit-full` (S10) on builds of `f8a3f01` and its parent, reading `milliseconds.prepareGeometryAndAssignments` of method `adaptive` in `summary.json`. | None for preparation. The script's own budgets are a median `totalSolvePath` of 5000 ms and 512 MiB per workload. | Preparation 191.3 to 52.8 ms (`sample-e0`), 9.3 to 4.8 ms (`contact-assembly`), 24.3 to 10.8 ms (`curved-cavity`); plain `double` gives 30.2, 2.5 and 8.3 ms. `e16_defaults` 57.05 to 53.09 s. Sources: E17 ruling 34; the platform step P5 entry of the E17 status file; `docs/design/e17-long-double-audit.md`. |
| P25 | Autosave serialize time (with 1A.4) | The procedure is in B17 (time `serializeDesignCopy()`, E17 ruling 50, not `serializeDesign()` as the spec's text says). The repository gives no command, and 1A.4 is not built. | The interval of B8, which is 60 s while a serialize takes under 1.2 s (E17 ruling 1) | None. Gate α requires the timing in 1A.4's status entry. |
| P26 | Cost of the input fingerprint on the UI thread (1C.1, 2E.2) | No command in the repository. The step must time `submissionFingerprint` or a `RunFingerprintCache` miss on the largest importable mesh. | None | Not measured anywhere. It was carried to gate γ (E17 status, 1C.1 review fixes); 2E.2 lists the frame cost of a cache miss as not verified. |
| P27 | Coolant preview latency on the worker (2F.5) | No command in the repository. The step must measure it in a real GUI session, during the 2F test 12 walkthrough (M20). | None | Not measured (E18 status, 2F.5 entry; spec 2F "Not verified"). |

Since 1D.9 merged, the `waterblock` template is Uniform, and the Adaptive policy stays in the battery as the explicit case `waterblock-explicit-adaptive`, which `cryostudio_e16_defaults_test` takes as its first argument in place of `waterblock` (E17 rulings 52 and 56). Run P22 on that case and record which commit you ran. On Linux it took 28 s. If a run exceeds 45 s or 512 MiB, report it; the records state no action for that case.

### 3.5 Other open run items

**P28. The battery covers the "run the battery on Windows" items.** Many entries ask only for the Windows battery of their step, and P1 on the tip covers all of them. Watch these tests in P1's output:

| Steps | Tests | Windows point |
| --- | --- | --- |
| 1A.3 | `cryostudio::cli_options`, `cryostudio::document_session`, `gpu::window_lifecycle` | Wide command line (E17 ruling 29), `_wgetenv`, `CompareStringOrdinal` |
| 1C.3, 1C.4, 1C.5, 1C.7, 1C.8 | `cryostudio::export_e2e_plate`, `export_e2e_cycle`, `export_field_vtk`, `export_tables`, `export_stamp`, `export_write`, `file_dialog` | `gmtime_s` and `localtime_s`, atomic writes |
| 1C.6, 1D.2 | `cryostudio::png_write`, `window_frame_renderer`, `help_docs`, `gpu::window_lifecycle` | P17 |
| 1D.4, 1D.8 | `cryostudio::e16_defaults`, `plate_import`, `plate_panel_model`, `plate::adaptive_plate`, `plate::discretization` | P7, P8 |
| Platform steps P1, P2, P5 | `plate::adaptive_channels`, `plate::adaptive_geometry` | x87 is gone from these paths: double-double gives the same bits from IEEE `double` (E17 rulings 21, 23 and 34) |
| 2B.2b, 2C.3b, 2C.4, 2C.5b | `cryostudio::plate_import`, `plate::adaptive_plate`, `cryostudio::plate_e2e_thin`, `plate::thin_features` | One `THIN_FEATURE_LOST` on the 0.4 mm wall, two dumps byte-identical; MinGW `printf` exponents in `thinFeatureMmText` |
| 2D.1 to 2D.6, 2D.8, 2C.6 | `plate::duct`, `plate::singlephase_unit`, `cryostudio::plate_cli_json`, P9 to P13 | A byte match in P9 also confirms 2C.6's "no warnings" on the golden input, because the golden holds the warnings (inference) |
| 2A.1 to 2A.3, 2A.6 | `plate::cold_plate_generator`, `app::app_state`, P14 | A round trip shows no spurious "embedded plate differs" notice |
| 2E.1 to 2E.3, 2E.7, 2E.8 | `app::run_record`, `cryostudio::run_history_session`, `cryostudio::sweep_plate_e0`, `cryostudio::sweep_cycle_demo1`, P16 | `std::u8string` paths; sweep CSVs byte-identical at 1 and 4 threads |

**P29. E17 items still open.**

- 1C.6: no test drives the swapchain copy, so its first run is the walkthrough (E17 ruling 41; C14, M15). The window smoke in the 1C.6 entry of the E17 status file, `cryostudio --demo-run r290-chiller-1kw --frames 60`, prints `swapchain format: <n>`; on Linux, llvmpipe printed 44 (`B8G8R8A8_UNORM`). Record the format and whether the surface reports `TRANSFER_SRC` under C14.
- 1C.8: an `--export-dir` with non-ASCII characters under a double-byte code page has a `_WIN32` path that has only been compiled. The procedure is H1.
- 1D.3: the guide's numbers are not pinned. Mixed exit T is about 29.2 °C (Linux 29.2423 °C), and about 28.0 °C at 40 g/s (Linux 28.046 °C). Read both values in the 1D.6 run-through (B27).

**P30. E18 items still open.**

- 2E.7: these sweep paths have not run: `--plate-backend gpu`, an Adaptive or `--import-stl` sweep, and a cancel against a live worker. The repository gives no command except the manual E1 check in the 2E.7 entry: `--open plate-e1-sample-r134a.design.json --plate-use-sample --sweep channelMdot,0.004,0.006,3`.
- 2E.3: the autosave case of 2E test 7 (B17). Until 1A.4 exists it is "not executed", not "passed" (E18 kickoff, consequence 1).
- Web golden re-mint (2B.1, 48 files): S22 and O14. `goldens:check` tolerance-gates those files on Windows.

## 4. Code that was compiled here and never run

The mingw-w64 cross build compiled every `_WIN32` branch that the integration branch wrote or changed (`cmake --preset check-mingw-cross`, then `cmake --build --preset check-mingw-cross -j 8`, from `native/`, as AGENTS.md gives it). None of these branches has run at the integration tip. One exception is older: the 1A.3 session built `cli_options_test.cpp` and `document_session_test.cpp` as standalone executables with w64devkit GCC 16.1 and ran them, and it ran `gpu::window_lifecycle` on Windows. That was before the 1A.3 fixes of 2026-11-23 (E17 rulings 28 and 29), so it does not cover the current code. The E17 kickoff's "Outstanding for the owner" asks for the battery on the integration tip and for these paths to run.

Build and run the battery as S1. To run one test, use the AGENTS.md form `ctest --test-dir build\dev-w64devkit-full -R "<ctest name>"`. A failing check prints `FAIL: <message>`, and the messages quoted below are the ones to look for. The records keep Windows evidence in the step's entry in `docs/design/e17-document-workflow-status.md` (the 1A.3 entry shows the form), so record each result there by id (section 7). Treat a difference as a defect in the function the row names, and report it to the owner. Nothing merges to main without the owner.

These ctests reach the rows below on Windows, so run them first. The command is suggested, not from the repository; it is the AGENTS.md `-R` form with a longer pattern:

```powershell
ctest --test-dir build\dev-w64devkit-full --output-on-failure -R "cryostudio::(cli_options|document_session|export_write|help_docs|png_write|export_e2e_plate|export_e2e_cycle|sweep_plate_e0|sweep_cycle_demo1)|gpu::window_lifecycle"
```

The cross build used Ubuntu's mingw-w64 GCC 13. This machine has w64devkit GCC 16.1, and MSVC has compiled none of this code (the `native-msvc` check is the owner's). A compile error under either one is new information: record it the same way.

In the "Reached by" column, "test" means a ctest runs the branch on Windows and "hand" means only a person can run it.

| Id | File | Function or branch | What it does on Windows | Reached by | How to exercise | Expect | Step |
|---|---|---|---|---|---|---|---|
| C1 | `native/apps/cryostudio/main.cpp`, `cli_options.cpp`, `cli_options.hpp` | `main` calls `parseWindowsCommandLine(GetCommandLineW())`; `encodeWindowsArgument` | Splits the wide command line with `CommandLineToArgvW` first, then converts each token to the ANSI code page (`CP_ACP`, flags 0), then calls the 4-argument `parseArgs`. | test | `cryostudio::cli_options`. Every ctest that starts `cryostudio.exe` (`gpu::window_lifecycle`, `cryostudio::export_e2e_*`, `cryostudio::sweep_*`) also goes through `main`. | Passes, including the case `Windows tokenizes before conversion so Unicode punctuation cannot change argument boundaries`. No run prints `could not read the Windows command line` or `could not encode a Windows command-line argument`. | 1A.3 (E17 ruling 29) |
| C2 | `cli_options.cpp` | `parseArgs(argc, argv, wideArgc, wideArgv)`, `--state-dir` branch | Takes only the `--state-dir` operand from the wide argv and converts it to UTF-8 (`CP_UTF8`, `WC_ERR_INVALID_CHARS`). Every other flag, `--open` and `--export-dir` included, gets the ANSI-code-page token. | test | `cryostudio::cli_options`; `gpu::window_lifecycle`, which passes `--state-dir "<build>/window-recent-<id>/récent 状態"` and reads `recent.json` back. | `only the state-dir operand uses the aligned UTF-16 argument` passes. The lifecycle test does not stop with `Staged Open did not record its path in the state override`. | 1A.3 |
| C3 | `native/apps/cryostudio/document_session.cpp` | `resolveStateDirectory`: `_wgetenv(L"APPDATA")` | Returns `%APPDATA%\CryoStudio` when there is no `--state-dir` and no `--frames`. | test, and hand | `cryostudio::document_session`. By hand: start the app without flags, open a design, then look for `%APPDATA%\CryoStudio\recent.json`. | `default state directory reads the wide APPDATA value` passes, and the file exists. | 1A.3 |
| C4 | `document_session.cpp` | `sameRecentPath`: `CompareStringOrdinal(..., TRUE)`; the `#else (void)created` branch of the `recent.json` writer | Folds case when it removes duplicates from the recent list. Windows sets no folder permissions (POSIX sets 0700). | test | `cryostudio::document_session` | `Windows: ASCII case twins are one entry`, `Windows: the merged twin freed a slot, so file2 is last` and `Windows ordinal case comparison deduplicates a non-ASCII spelling` pass. | 1A.3 |
| C5 | `native/apps/cryostudio/export_write.cpp` | `nativeArgToUtf8`, `exportDirectoryExists` | Decodes a command-line path from `CP_ACP` with `MB_ERR_INVALID_CHARS`, encodes it as UTF-8, and tests the directory through a `u8string` path. It serves the `--export-dir` check and writes of `--run-plate`, `--run-plate-loop` and `--run-cycle`, and `--dump-sweep-csv`. | test (ASCII paths only) | `cryostudio::export_write`, `cryostudio::export_e2e_plate`, `cryostudio::export_e2e_cycle`, `cryostudio::sweep_plate_e0`, `cryostudio::sweep_cycle_demo1`. Every non-ASCII case in `export_write_test.cpp` is POSIX-only, so H1 below is the only check. | Pass. On failure the CLI prints `export write failed for '<path>': the path is not valid in the ANSI code page`, or `--export-dir '<dir>' is not an existing directory`. | 1C.7; 1C.8 (E17 rulings 50 and 52) |
| C6 | `native/libs/app/src/project_file_io.cpp` (`writeProjectFileAtomic` is unchanged by the branch; new callers) | `writeProjectFileAtomic`, Windows branch | Creates a `CREATE_NEW` temporary file with share mode 0, writes it in 1 MiB chunks, calls `FlushFileBuffers`, then `MoveFileExW(REPLACE_EXISTING \| WRITE_THROUGH)`. Every export (`writeExportFileAtomic`), `recent.json` and the design save now go through it. | test, and hand | `cryostudio::export_write` covers a new file and an overwrite. Its read-only-folder and size-limit cases are POSIX-only, so H5 is the only Windows check. | `new file: the bytes are written unchanged (binary)`, `overwrite: no temporary file is left`. In error text `writeExportFileAtomic` drops the word "project ". | 1A.3, 1B.7, 1C.7 |
| C7 | `native/apps/cryostudio/cycle_cli.cpp`, `plate_e2e_cli.cpp` | `utcNowText`: `gmtime_s` | Supplies `exported_utc` when `--export-time` is absent. | test (cycle; runs, value not checked); hand (plate) | `cryostudio::export_e2e_cycle` runs it but checks only `input_hash`. `export_e2e_plate` always passes `--export-time`, so the plate side runs only by hand. No command in the repository; suggested, not from the repository: `cryostudio.exe --open validation\designs\plate-e1-sample-r134a.design.json --plate-use-sample --run-plate --export-dir <dir>`. | The `# exported_utc:` line reads `YYYY-MM-DDTHH:MM:SSZ` in UTC (not local time). | 1C.3 |
| C8 | `native/apps/cryostudio/window_app.cpp` | `localDateText` (`localtime_s`), `utcNowText` (`gmtime_s`) | Build the default file names of the export dialogs (for example `plate-summary-2026-11-24.csv`) and the `exported_utc` of menu exports. | hand | Spec 1C test 12 (`docs/specs/1C-export-menu-tables-images-and-fields.md`), steps 2 to 7 (M15). | The default name carries today's local date. `exported_utc` is UTC. | 1C.2, 1C.5 |
| C9 | `native/apps/cryostudio/win32_dialog.cpp` (code from before the branch; new callers) | `runDialog`, `saveFileDialog`, `openFileDialog`, `saveDesignDialog` | `IFileSaveDialog` / `IFileOpenDialog` with filters and a default extension; the result is converted to UTF-8. Called by Save As and the save prompt (1A.2), the Export items (1C.5; PNG filter in 1C.6) and the sweep CSV (2E.6). | hand | Spec 1A test 11 step 3; spec 1C test 12. `cryostudio::file_dialog` checks nothing on Windows: its whole body is `#ifndef _WIN32`. | Cancel writes nothing. A name typed without an extension gets it. Inference: the save dialog asks before it replaces a file, because the overwrite prompt is on by default. Watch for this: `saveFileDialog` widens the default name byte by byte (its comment says "ASCII default names only"), so Save As on a design whose file name has non-ASCII characters should show a garbled default name (inference; H7). | 1A.2, 1C.5, 1C.6, 2E.6 |
| C10 | `win32_dialog.cpp` | `executableDirectory` (`GetModuleFileNameW`, buffer grows up to 32768), `fileExists` (`GetFileAttributesW`), `openExternal` (`CoInitializeEx`, then `ShellExecuteW "open"`, success when the result is above 32); Windows path rules in `planOpenExternal` | Opens a Help target: an exe-relative file or an `http(s)` URL, never other text. | test (`executableDirectory`, path rules); hand (`openExternal`, `fileExists`) | `cryostudio::help_docs`. By hand: each Help menu item (M24). | `1D test 1: executableDirectory() is an absolute directory` passes. From a build tree the guides open the GitHub `blob/main` pages, since no `docs\` folder sits beside the exe (`release.ps1` does not copy one before 1D.5). The two issue forms open in the browser. When both openers fail, the "Open link" window shows the URL. The records leave unchecked what happens with a local `.md` that has no file association. | 1D.2 |
| C11 | `native/apps/cryostudio/ui/help_links.cpp` | `kSep = '\\'` | Builds `<exeDir>\docs\<file>` and `<exeDir>\RELEASE.json`. | test | `cryostudio::help_docs` (`resolveCases`) | `1D test 1: a guide resolves to <exeDir>/docs/<file> when it exists`, built with `\`. | 1D.2 |
| C12 | `native/third_party/stb/stb_image_write.h` (vendored v1.16, commit `a570af1f`) | `#ifdef _WIN32` CRT defines | Only the `_CRT_SECURE_NO_WARNINGS` defines are live. `png_write.cpp` sets `STBI_WRITE_NO_STDIO`, which compiles out the `STBIW_WINDOWS_UTF8` file-open branches. | test | `cryostudio::png_write` | Passes; the PNG bytes match the FNV-1a pin (P17). The choice between v1.16 and v1.19 is the owner's (O6). | 1C.6 |
| C13 | `window_app.cpp`, `native/apps/cryostudio/gpu_window.cpp` (`setTitle`, `cancelClose`, `requestClose`) | The close loop: `shouldClose`, then `cancelClose`, then `closeRequested`; `resolveCloseWhileMinimized`; `#undef DocumentEvent` (compile only) | Not `_WIN32` code, but its behaviour depends on the GLFW Win32 back end. The X button, Alt+F4 and taskbar close are withdrawn and queued as `PendingAction::Close`. A minimised window resolves Close at once, or restores itself when the design is modified. | test (simulated close); hand (real close) | `gpu::window_lifecycle` uses the hidden `--simulate-close-at`, which calls `glfwSetWindowShouldClose`, not `WM_CLOSE`. By hand: spec 1A test 11 step 5, M3 and H6. | The test prints `close: unsaved prompt` or `close: clean exit`. By hand, Alt+F4 and taskbar close on a modified design show the prompt. The spec's "Not verified" list says this has never been checked. | 1A.2 |
| C14 | `gpu_window.cpp`; `native/apps/cryostudio/window_frame_renderer.cpp` | `createOrResizeSwapchain` adds `TRANSFER_SRC` when the surface supports it; `canCapture`; the barrier from `PRESENT_SRC` to `TRANSFER_SRC` and `vkCmdCopyImageToBuffer` | Copies the presented image for File > Export > Window image (PNG) and Plate viewport image (PNG). | hand | Spec 1C test 12 step 5 (M15), also at 100, 125 and 150 percent display scaling (M16). `gpu::window_lifecycle` creates the swapchain with this bit but never copies. | A valid 8-bit RGB PNG with the legend and a footer whose hash equals the CSV `input_hash`. Without `TRANSFER_SRC`, with an unsupported format or while minimised, the items are disabled and their tooltip gives the reason. Record the GPU's swapchain format and whether it reports `TRANSFER_SRC` (P29). | 1C.6 |

### Cases no test covers

All of these are suggestions, not from the repository, except where a record is named.

- **H1.** Set the system locale to a double-byte code page (for example Japanese, 932) and give `--export-dir` a folder with Japanese characters. Expect the files to be written (C5). The records ask for this check: the 1C.8 entry says a double-byte `--export-dir` "needs a Windows machine". A folder name outside the active code page is expected to fail with `is not an existing directory`; that is the recorded limitation of an ANSI argv (1C.3 entry).
- **H2.** On the same code page, run `--state-dir` with a folder name outside it, such as Greek or emoji. Expect `recent.json` to be written there (C2).
- **H3.** Run `--open` with a design whose path has non-ASCII characters. Before step 1A.7, `--open` arrived in the ANSI code page and `openWindowDesign` (`window_startup.cpp`) read the bytes as UTF-8, so window startup failed with `cannot open design file`, even for characters inside the code page (E17 ruling 53 (b), which corrects ruling 29). Step 1A.7 is merged at `f8b3adf9` and decodes the path once (E17 ruling 54); none of its Windows code has run. Three things to do. Run `cryostudio::window_staging`: it has a Windows-only case that creates a design with a non-ASCII name of the active code page and opens it through `--open`; it prints a line and skips when no candidate character maps. If the account's temporary directory is itself outside ASCII, that case may fail for a reason that is not the code under test: record the path. Then by hand: `--open` with a path inside the code page (expect the design to open and the title to show the name), and with a character outside it (expect a refusal that names the path as given; that limit stays for every flag but `--state-dir`). Then `--open <design> --mesh <stl>` with a non-ASCII STL name inside the code page: expect the mesh name in Plate Lab to show the name correctly. The audit of all 26 path flags is in the 1A.7 evidence entry of `docs/design/e17-document-workflow-status.md`.
- **H4.** Use a path longer than 260 characters for Save As, an export and `--export-dir`. The repository has no `longPathAware` manifest. Inference: `CreateFileW` fails. Expect an error line in the window or on stderr, no crash and no stray `.cryo-tmp-*` file.
- **H5.** Export into a folder where the user may not write, and over an existing export that has the read-only attribute. Expect `CSV export: cannot write <path> (...)`, the earlier file kept and no temporary file left. This is the Windows half of the POSIX-only cases in `export_write_test.cpp`.
- **H6.** With unsaved changes, sign out of Windows, once with the window open and once minimised. Inference: GLFW's `win32_window.c` handles `WM_CLOSE` but not `WM_QUERYENDSESSION` or `WM_ENDSESSION`, so a logoff may end the process with no prompt and lose the changes. The comment on `resolveCloseWhileMinimized` and the 1A.2 entry assume a logoff arrives as a close request. Record which one happens.
- **H7.** Do Save As on a design named with non-ASCII characters, and check the default name (C9).
- **H8.** Use a profile path with non-ASCII characters (`%APPDATA%`, `%TEMP%`). `recent.json` uses `_wgetenv`, but `resolveIniPath` in `window_app.cpp` uses narrow `getenv` and `_mkdir` (code from before the branch). Also, `export_write_test.cpp` passes the UTF-8 bytes of a temp path to `exportDirectoryExists`, which reads them as ANSI. Inference: `export dir: an existing directory is found` fails when `%TEMP%` is not ASCII. That would be a fault of the test, not of the app.

### Autosave and recovery: built, and what of it nobody has run

Step 1A.4 is merged (PR #168). Its `_WIN32` code ran in the Windows session's tests: spec 1A test 8 in `cryostudio::document_session`, and the recovery cases of `gpu::window_lifecycle` in a scratch copy of the script with a longer time limit. Nobody has run: the "Recover unsaved work?" prompt and its three buttons in a window; a real end task, logoff or crash followed by a relaunch (spec 1A test 11 step 8, with 1A.6); a redirected or roaming `%APPDATA%`, or a state folder on a network drive; the banner for a lock that cannot be taken. `native/apps/cryostudio/README.md` still says "Recover does not replace the design yet in this build"; 1A.6 rewrites it (B18).

Step 1A.8 is merged (PR #172) and adds `_WIN32` code that has only been compiled: `entryName` in `document_session.cpp`, which skips one directory entry whose name cannot be converted (in the scan and in the listing of a discard), and the `toWide` default name of `saveFileDialog` in `win32_dialog.cpp`. `tickWindowAutosave` and `recoverWindowAutosave` are the same code on both platforms; their cases ran on Linux and, on 2026-12-11, in `cryostudio::document_session` in the battery of the wave tip on the i9-10900K (E17 ruling 75). The starting-name lock of 1A.8 is POSIX code: Windows still creates and locks the session's lock in one `CreateFileW` call, so the start race it repairs cannot happen there (by reading).

Wave 30 adds `_WIN32` code that has only been compiled. Step 1D.13: the second `ShellExecuteW` call in `openExternal` (`win32_dialog.cpp`), which starts `notepad.exe` from the folder `GetSystemDirectoryW` returns, and the branch that enlarges the buffer for that folder. Step 1A.9: `removeWhileHeld` in `document_session.cpp`, which marks the held lock for deletion with `SetFileInformationByHandle` before it releases it, and the retry of a delete that fails while another program holds the file open. The decision functions of both steps (`notepadFallbackParameters`, the setting file, `setCrashRecovery`) are the same code on both platforms; their tests, `cryostudio::help_docs` and `cryostudio::document_session`, ran on Linux and, on 2026-12-11, in the battery of the wave tip on the i9-10900K (E17 ruling 75). Whether those tests reach `removeWhileHeld` on Windows the log does not show.

Wave 31 added step 1A.10. Its `_WIN32` code ran once on Windows, at `e729f59f` on 2026-12-10, as relayed, and `cryostudio::crash_dump` failed there (E17 ruling 72). Wave 32 added `_WIN32` code that had only been compiled, by mingw-w64 GCC 13 (E17 ruling 74), until it ran on Windows on 2026-12-11 (E17 ruling 75). Step 1A.11, in `crash_handler.cpp`: `writeFilteredMinidump`, which has the library write into a `.dmp.tmp` opened with `DELETE` access and `FILE_FLAG_DELETE_ON_CLOSE`, reads it back into a static buffer of 4 MiB or into memory from `VirtualAlloc`, runs the app's filter, and writes a `.dmp.part` that `MoveFileExA` renames to `.dmp`, deleting the `.part` file when a step fails; `removeLeftoverDumpFiles`, which `installCrashHandler` calls at every start of the app; and the test seam `setMiniDumpAppFilterSeamForTest`. In `tests/crash_dump_test.cpp`: the 23 Windows cases. The filter, `minidump_stack_filter.hpp`, is the same code on both platforms; it has run on Linux on dumps that the test builds and, on 2026-12-11, on the i9-10900K on dumps that dbghelp wrote (E17 ruling 75). What ran is the re-check under "After wave 31". The paths that only a failure of a file step of the handler reaches have not run.

## 5. Checks in a window

Nothing on `agent/e17-e18-integration` has been drawn on screen and looked at by a person. Every manual acceptance script of specs 1A to 2F is NOT RUN, and the evidence entries list further checks that only a window can settle. A Claude Code session on the Windows machine can build, prepare files and write up the results, but a person has to drive the window.

**Build first,** as S1 without the ctest lines. The executable is `native\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe` (native/apps/cryostudio/README.md).

**Run it from a scratch folder, never from `native\`.** `native/imgui.ini` is tracked, and the records note two window runs started from `native/` that rewrote it (E17 status, 1B.5 entry; E18 status, 2E.4 entry, restored in `684e40a`). Both runs were on Linux. In `resolveIniPath` (`native/apps/cryostudio/window_app.cpp`) the app writes `%APPDATA%\CryoStudio\imgui.ini` and falls back to the working folder only when `APPDATA` is unset, so a Windows run should not touch the tracked file (an inference from the code). Run from scratch anyway, and check `git status` after each sitting. For the same reason, pass `--state-dir <scratch>\state` so that Open Recent tests do not touch your real `recent.json`; the README documents the flag. When you work from a scratch folder, give the repository files named below (fixtures under `validation/designs/` and `native/tests/fixtures/`) by full path.

**What to record for every entry:** PASS, or the step number and the exact difference you saw (text as shown, value as shown). Take a screenshot whenever the entry is about what is drawn. Write the results as a new dated entry, headed with the M ids, in the evidence log of the status file the entry names: E17 entries go in `docs/design/e17-document-workflow-status.md`, and E18 entries in `docs/design/e18-plate-authoring-status.md`. The logs are append-only (S21), so a correction is a new entry. The records give no failure rule for most of these scripts. When a check fails, record it and report it to the owner. Inference: a code fix is then a new step, claimed under E17 ruling 30. Do not change code during a sitting.

### 5.1 The ten spec scripts at a glance

| Id | Spec file, test (title) | Who runs it | Needs first | Time in spec |
| --- | --- | --- | --- | --- |
| M1 | `docs/specs/1A-save-prompt-save-as-and-autosave.md`, test 11 (Thermal engineer walk-through) | owner | steps 1 to 7: the tip as it is; step 8: 1A.4 merged | under 10 min |
| M2 | `docs/specs/1B-undo-and-redo-in-every-view.md`, test 11 (Manual undo walk-through) | owner | nothing more | under 10 min |
| M9 | `docs/specs/2B-click-to-place-ports.md`, test 12 (Manual GUI script) | owner | nothing more | under 10 min |
| M10 | `docs/specs/2A-parametric-cold-plate-generator.md`, test 10 (Manual: build and iterate) | owner | nothing more | none stated |
| M12 | `docs/specs/2C-thin-feature-warning.md`, test 10 (Thermal engineer GUI script) | a thermal engineer; recorded at E18 gate β | nothing more | none stated |
| M13 | `docs/specs/2D-corrected-coolant-pressure-drop-and-laminar-heat-transfer.md`, test 11 (Manual GUI check) | owner | a build from before 2D, for step 5 | none stated |
| M15 | `docs/specs/1C-export-menu-tables-images-and-fields.md`, test 12 (Engineer walkthrough) | owner (an engineer) | Excel and ParaView on the PC | none stated |
| M20 | `docs/specs/2F-coolant-loop-panel.md`, test 12 (Engineer walkthrough) | owner | nothing more | none stated |
| M22 | `docs/specs/2E-run-history-and-one-input-sweep.md`, test 10 (Engineer walkthrough) | owner | nothing more | none stated |
| M26 | `docs/specs/1D-guides-and-feedback-forms.md`, test 9 (New user solves a plate from the guide) | the owner's named tester; the owner reads the result | 1D.5, a release package, GitHub labels, D-E17-9 settled | a 10-minute timer |

Follow each script in its spec. Each entry below lists only what changed after the spec was written and what to watch for.

### 5.2 Order of sittings

1. Shell and File menu: M2 to M6, plus M1 steps 1 to 7. About an hour.
2. Plate Lab: M7 to M14. 1D.9 has merged, so the Waterblock and the parallel cold plate are seen as they ship. The entries give both states; the "after 1D.9" state is the one you will see.
3. Results and exports: M15 to M19. This needs Excel and ParaView.
4. Loop panel: M20, M21.
5. History and sweep: M22, M23.
6. Help: M24, M25.
7. After 1A.4 merges: M1 step 8, as part of 1A.6's manual pass.
8. Last, on an engineer's PC with the release package: M26.

### 5.3 Shell and File menu

**M1. 1A test 11.**
- What changed since the spec: B20. Steps 1 to 7 can run now. Step 8 (wait 70 s, end the app in Task Manager, relaunch, choose Recover) needs 1A.4. Until then the README says "Recover does not replace the design yet in this build". 1A.4 is RESERVED for the Windows session.
- The interval and the recovered design are described in B8. The interval is exactly 60 s for a design that serializes in under 1.2 s, so the 70 s wait covers a design that serializes in 1.4 s or less.
- The title is built in `native/apps/cryostudio/document_session.cpp` as `<name> (recovered)`, then the modified marker, then ` - Cryo Studio`. That matches the spec's expected `test-a.cryostudio.json (recovered)*`.
- If step 8 shows something else, record it against 1A.4, not 1A.2.
- Record it in the E17 status file. This is 1A.6's manual pass, and gate α stays open until it runs.

**M1a. The crash recovery option (1A.9).**
- Source: E17 status, entry "1A.9 — Crash recovery is an option", "Not verified"; E17 rulings 61 (j) and 64 (c).
- The folder is `%APPDATA%\CryoStudio\autosave`; the setting is `%APPDATA%\CryoStudio\crash-recovery.txt`. Keep the folder open in Explorer while you work.
- Step 1. Start the app with the option on (the default, no setting file). A `session-<id>.lock` appears. Edit a saved design and wait about a minute: the autosave and its `.meta.json` appear.
- Step 2. Untick **File** > **Autosave for crash recovery**. Within a second or two the three files of this session are gone, the autosave first and the lock last, and `crash-recovery.txt` holds `off`. Files of other sessions, if any, stay.
- Step 3. With the option off, edit and wait two minutes: nothing appears in the folder. End the app in Task Manager and start it again: no "Recover unsaved work?" prompt, and the folder holds nothing of that session.
- Step 4. Start with the option off: the checkbox is unticked and the app creates no lock. Tick it: the lock appears, and an autosave follows about a minute after the next edit.
- Step 5. Files of an earlier crash with the option off. With the option on, edit, wait for the autosave and end the app in Task Manager. Write `off` into `crash-recovery.txt` and start the app: the prompt still offers that design once (E17 ruling 61 (k)). Choose Recover: the design opens as recovered, and the candidate's files are deleted, because this session keeps none.
- Step 6, if you can arrange it: a delete that fails. With the option on and an autosave present, open the autosave file in a program that holds it without sharing deletes, then untick the option. The banner should name the file; the delete is tried again each second and succeeds when the program lets go, and until then the lock stays.
- Record what you saw against 1A.9, step by step.

**M2. 1B test 11.**
- The script that the step left is fuller than the spec's. Use it: E17 status file, entry "1B.5 — Shell integration", under "Not verified here".
- The expected Edit labels are "Undo Edit compressor", "Undo Delete <evaporator noun>" and "Undo Move condenser". The cross-view notice reads `Undid <label> in <tab label>` and stays for about 4 s.
- The same place has three extra checks:
  - Ctrl+Z in a focused number field undoes only the field's text.
  - Load Demo, then Ctrl+Z, leaves Undo disabled.
  - Ctrl+Z with the mouse held mid-drag does nothing.
- Since 1B.8, transient settings that are typed but not run become their own step, "Edit transient settings", on every save. Keep the Transient load window empty during step 8, or the undo after the second Save takes that step instead. This is an inference from the README's "What is not undoable".
- Watch for three things and record what you see:
  - (a) Tabbing from one typed field to the next may merge two edits into one undo step. Nobody has established this; it was sent to this pass (E17 ruling 49).
  - (b) Whether Ctrl+Z acts while a main-menu popup is open (spec "Not verified").
  - (c) Whether a Workshop part drag always ends in exactly one undo step (E17 ruling 37).
- Record it in the E17 status file.

**M3. Minimise, taskbar close, logoff (1A.2).**
- Source: E17 status, entry "1A.2 — Prompt, title, New, Save As, Exit, demo, lifecycle hooks", "Review fixes". The fix for a minimised close was tried only on X11, under gdb.
- With a clean design: minimise, then close from the taskbar. The app exits (it logs `close: clean exit`).
- With a modified design: minimise, then close from the taskbar. The window restores and shows the save prompt.
- Repeat both with a Windows logoff (H6). Do it once more with Alt+F4 and with the taskbar close on a window that is not minimised. Whether Windows honours the cancel is on spec 1A's "Not verified" list.
- From the same entry: edit a Workshop route and close within about 0.3 s. The prompt must count the edit (`DocumentPorts::modified` flushes first). No automated test covers this.

**M4. Open Recent and a stale entry (1A.3).**
- Source: E17 status, entry "1A.3 — Recent files and state directory", "Not executed here".
- Save two designs. Both appear in File > Open Recent, newest first.
- Delete one file in Explorer, then choose it from the menu. Expected: the message "Cannot open <path>: the file no longer exists.", the entry is dropped, no save prompt appears and nothing crashes. The fix for deferred selection behind this was shown only by an ASan probe.
- Also open an entry while the design is modified. The normal prompt must appear.

**M5. A failed save from each save path (1B.7).**
- Source: E17 status, entry "1B.7 — ...", "Not verified". The failure was exercised only through `saveDesignFileAtomic`.
- Make a write fail; the repository has no Windows recipe. Suggested, not from the repository: save once, set the file read-only (`attrib +R`), edit, then save.
- Expected for File > Save, Ctrl+S and the top-bar Save (README, "Editing and undo"): an error shows, the earlier file is intact, and the title keeps its modified marker. The next undo and save behave as if the save had not been tried, and undoing back to the opened state reads unmodified.

**M6. The Edit label after each kind of save with pending transient settings (1B.8).**
- Source: E17 status, entry "1B.8 — ...", "Not verified".
- Type settings into Simulate > Transient load… and do not run them. Then save, once each, by Ctrl+S, by File > Save, by the top-bar Save, by Save As, and by Save in the prompt that File > New raises. Run "Run transient march" as a sixth path.
- After each: Edit reads "Undo Edit transient settings", the title's marker clears, and Ctrl+Z brings the marker back.
- Then press an Apply button in Plate Lab and press Ctrl+Z. The "Applied ..." line under the button goes away.

### 5.4 Plate Lab

Before 1D.9: the Waterblock preset and New cold plate > Parallel open on Adaptive at a 0.5 mm minimum cell, and their first run ends with Resolution check "budget exhausted".

After 1D.9 (E17 ruling 52, E18 ruling 50):
- The Waterblock opens Uniform/manual at 0.25 mm and the parallel cold plate opens Uniform/manual at 0.5 mm.
- Each has a notice that states the voxel size, the measured accuracy of the peak, that a Uniform run has no Resolution check, and that Adaptive did not reach its target on this plate within the default budgets (the 1D.9 step line). The strings, from `app_state.cpp` at `dd733ee5`: "This new waterblock uses Uniform/manual at 0.25 mm. Its peak temperature was measured about 0.2 K below a run at half the voxel size (0.125 mm), and the finer run is not the limit either. A Uniform run has no Resolution check, so no resolution warning appears and the result carries no evidence of its own accuracy. Adaptive did not reach its 0.2 K target on this plate within the default budgets." and "This new parallel cold plate uses Uniform/manual at 0.5 mm. Its peak temperature was measured about 0.15 K below a run at half the voxel size (0.25 mm), and the finer run is not the limit either. A Uniform run has no Resolution check, so no resolution warning appears and the result carries no evidence of its own accuracy. Adaptive did not reach its 0.2 K target on this plate within the default budgets."
- Neither first run carries `E16_RESOLUTION_UNMET` or `E16_RESOURCE_LIMIT`.
- Linux measured the Waterblock at Uniform 0.25 mm: a peak of 364.75 K in 2.1 s (E17 ruling 51 (e)).

The scripts below that say "Adaptive" then need Adaptive picked by hand under Discretization.

**M7. The eight port-tool checks of 2B.4.**
- Source: E18 status, entry "2B.4 — 2026-11-24", "Not verified here (GUI, for the Windows session)". Run the eight checks there.
- Change: check 8 is now reachable, because 2A.4 passes `generatorActive`. Do it on Geometry > New cold plate > Parallel. The port tools and fields are disabled with "Detach the generator to edit ports".

**M8. The ten Channels-card checks of 2B.5.**
- Source: E18 status, entry "2B.5 — 2026-11-24", checks 1 to 8 under "Not verified here (GUI, for the Windows session)". Checks 9 and 10 are under "#### 2B.5 review fixes".
- Check 1 offers "Uniform/manual via the legacy preset path, or select Uniform/manual". The window's preset button uses the native policy (`geometry_panel.cpp` calls `loadPlateDesignPreset` with `NativeQualifiedDefaults`), so the legacy path cannot be reached from the window. Before 1D.9, select Uniform/manual by hand; after 1D.9, the Waterblock opens Uniform/manual.
- Use the corrected wording:
  - Checks 2 and 10 type 1, not 2, into inlet "max x".
  - Check 10 first commits 7, so that the later Ctrl+Z has a step to take back.
  - Check 5 continues from the state that check 4 leaves.
- Check 8 is reachable now, as in M7.
- Also judge whether the one-frame refusal line is acceptable (E18 ruling 31: one field accepted and another refused in the same frame).

**M9. 2B test 12.**
- Use the script in E18 status, entry "2B.6 — 2026-11-24". Its labels were corrected against the code, and it adds steps 10 and 11.
- Step 1 expects "Adaptive". After 1D.9, pick Adaptive by hand.
- Step 5: record whether the outlet's orange can be told apart from the die's load outline (E18 ruling 24). The record calls this a finding, not a failure.
- Step 7: before 1D.9 the Adaptive run may end with Resolution check "budget exhausted". That is not an E16 refusal. This is an inference from E17 ruling 48.

**M10. 2A test 10, the cold plate card, and 2A.7's notices.**
- Use the 2A.4 version in E18 status, entry "2A.4 — 2026-11-24", "Not verified here". It has ten steps; steps 9 and 10 are extra.
- Before 1D.9, the step 2 run is Adaptive and takes about 111 s on Linux (E17 ruling 51 (f)). After 1D.9 it is Uniform/manual at 0.5 mm with a notice. Then step 9's "Method Uniform" is already set, and step 8's Serpentine notice is no longer the only Uniform notice.
- Watch step 3's Tab for the merge that M2 describes. Step 5 must still give 8 bores and a 3 mm cover.
- Also, from E18 status, entries "2A.7 — 2026-11-24" and "2A.7 review fixes":
  - Open a generator design whose stored ports differ from the derived ones. Expected Geometry card notice: "The inlet and outlet stored in the design are not the ones its cold plate parameters derive. The derived ports are used; a save writes them."
  - On a generated Parallel plate with channels disabled at Uniform 2.5 mm, the transient Run shows "March refused: ..." and submits nothing.
  - Hide and show a component in the Geometry card, and undo each from the Edit menu. Loads, the IHS block and bodies follow the plate (E18 ruling 44).
  - A pick in a walled recess over a cavity is refused, and a lower-face pick is accepted.

**M11. Ports follow the plate (2B.2).**
- Source: E18 status, entry "2B.2 — 2026-11-17", "Not verified here".
- With the Waterblock's ports set, change the load face in the Geometry card, and import a new STL over it. Each time, the notice ends "The load face changed, so the inlet and outlet ports were cleared; place them again." after the import notice. It does not replace that notice.
- Ctrl+Z restores the load face, the ports and the earlier notice.
- The hide toggle moves no port relative to the plate and adds no notice.

**M12. 2C test 10 (thin features).**
- Fixtures: `native/tests/fixtures/plate-2c-thin-fin.design.json` and `plate-2c-thin-fin.stl`.
- Step 1 shows "Legacy design restored. Component assignments require review because the original geometry was not embedded." That is expected (`native/tests/fixtures/README.md`; E18 status, entry "2C.4 — 2026-11-24").
- Step 3: the amber line names the 0.4 mm wall at about (10, 13.33, 5) mm.
- Step 4 ran headless on Linux: `ok=1 Tmax 271.42 K Rjc 0.3394 K/W` with no warnings.
- Step 5 (the marker on the fin, and the Discretization controls scrolling into view) was not executed (entry "2C.3 — 2026-11-17").
- Record it in the E18 status file. Gate β wants this recorded.

**M13. 2D test 11.**
- Use the 2D.7 version in E18 status, entry "2D.7 — 2026-11-24", "Test 11, manual GUI check". The tooltip now ends "Single-phase engine e7-sp-native-1.1.0.", not 1.0.0 (2D.8). `results_panel_model.cpp` takes `channelsEngineVersion` for Adaptive and `E7_SP_ENGINE_VERSION` otherwise.
- After 1D.9, the Waterblock opens Uniform/manual at 0.25 mm. Pick Adaptive for step 1; step 4 is then the switch back to Uniform.
- Step 5 needs a build from before 2D, and the records name no such release. Suggested, not from the repository: a build of `main`, which has no 2D.
- 2D.8 raised the peak of the Waterblock golden by 1.25 K: from 325.1648 K to 326.4179 K in `validation/golden/expected/native-sp/plate-sp-waterblock.json`, which is 1.65 K above the first 2D.8 commits. Record both T max values, not only which one is higher.
- The 2D.7 entry says to record the values and the result in the E18 status file.

**M14. Templates and the "Marking fraction" field (1D.8, 1D.9).**
- Source: E17 status, entry "1D.8 — ...", "Not verified". Nobody has looked at this field in a window.
- Load the design presets "LN2 pot", "Dry-ice bath", "Novec immersion" and "Water vacuum bath" in turn. Each opens Adaptive with Minimum cell size 0.125 mm and "Marking fraction" 0.5. The field is placed after "Temperature tolerance", with the hint "Cells are marked for refinement above this fraction of the temperature tolerance.". It shows 1 on a design without the key.
- The first Run of each shows Resolution check "target met". Linux gave 5, 3, 4 and 5 levels; 14236, 6364, 5164 and 15496 cells; plate peaks of 86.2807, 246.1717, 335.3564 and 321.8735 K (E17 ruling 52). Record the Windows values.
- "2hp single-stage 404A + 14900K die" still ends "budget exhausted". It is the stated exception (E17 ruling 52), not a failure.
- After 1D.9, add the Waterblock and New cold plate > Parallel as described at the head of 5.4, and read their notices.
- On the fresh Waterblock, read the Voxel size block of the Plate sim card and record every line it shows. Expected after 1D.9's second part (E17 ruling 53 (a)): the grid line carries no cap note, the amber line "Voxels under 0.5 mm can make the solve very slow." is gone, and Solid cell cap reads 1,200,000. Any other caution on a template's defaults is a finding (E17 ruling 48).
- Then, in the same session, create the TEC cold plate template on top of the Waterblock and read the same block. Expected (E17 ruling 55): Voxel size reads 1 mm, Solid cell cap is empty again, the grid line carries no cap note, and the first run is accepted. One undo brings back the Waterblock with 0.25 mm and 1,200,000. Before the third part of 1D.9 this sequence left 0.25 mm and the run was refused with "Too many solid voxels". Also hover New cold plate: the tooltip ends "Both patterns solve on Uniform."

### 5.5 Results and exports

**M15. 1C test 12.**
- Use the 1C.6 version in E17 status, entry "1C.6 — PNG capture", "Not verified here". It replaces 1C.5's version, whose step 5 was "skip until 1C.6".
- Step 1 changed: start `cryostudio.exe --plate-demo <repo>\validation\designs\plate-e1-sample-r134a.design.json`. File > Open of that design loads no mesh, because the design names the sample (1C.5 entry).
- This is the first real PNG capture anywhere; the swapchain copy has never run (E17 ruling 41; C14).
- Steps 5 and 6 add the footer checks: `result: plate`, the hash equal to the CSV's `input_hash`, and `| inputs_current: false` after the hCoolant edit. Step 7 adds Window image with `result: cycle`.
- Also hover each greyed Export item before any run and read its reason, and cancel one dialog to confirm that nothing is written.
- Record it in the E17 status file. Gate γ keeps test 12 open until it runs.

**M16. PNG at Windows scaling (1C.6).**
- Repeat M15 step 5 at 100 %, 125 % and 150 % display scaling.
- Check the crop edges, and check that the footer hides neither the legend's colour bar nor its end labels (E17 ruling 41).
- A narrow viewport must wrap the footer at its separators and keep every field.
- Take a screenshot of each.

**M17. Menu file against command-line file, and the pauses (E17 rulings 39 and 41).**
- Export Plate summary (CSV) from the menu for the M15 result.
- Write the same table headless with the command that `export_e2e.cmake` uses: `cryostudio.exe --open <design> --plate-use-sample --run-plate --export-dir <dir>`.
- Expected: the two files are equal apart from `exported_utc` (README, File ▸ Export). E17 ruling 39 lists "byte for byte" as unverified; a menu export stamps the wall clock (C8), so only `exported_utc` may differ.
- Judge two recorded behaviours, and record how long each pause is:
  - `exportFieldVtk` builds the whole file before the save dialog opens, so a large Adaptive result pauses the window and Cancel throws the work away.
  - The PNG is encoded before its dialog opens.

**M18. `temperature_field.vtk` in ParaView (1C.4).**
- Run `ctest --test-dir build\dev-w64devkit-full -R "cryostudio::export_e2e_plate"` (the AGENTS.md form). The file is then at `build\dev-w64devkit-full\apps\cryostudio\export_e2e_plate\e1_a\temperature_field.vtk`.
- Open it in ParaView; no VTK reader has ever opened one. A struct parse on Linux gave `DIMENSIONS 61 61 9`, `SPACING 0.001` in metres, x and y bounds of 0 to 0.06 m, 28800 cells, and 23200 finite `T_C` values from 4.03 to 7.33 °C with 5600 NaN. Line 2 ends with the input hash and `units=m,C` (D-E17-6).
- Also open a menu export of a stale result. Its title ends `inputs_current=false`.

**M19. The Excel list separator (D-E17-5).**
- On one team PC, note the Windows list separator, then open an exported CSV in Excel by double-click. Expected: one value per column.
- The owner does this before 1C merges to main. What follows from a failure is the owner's decision (O8).

**Also in this sitting** (E18 status, entry "2E.2b — 2026-11-24"; E18 ruling 44):
- Run the plate, edit an input, edit it back by hand, and export. The stamp must read `inputs_current: true`. Edit back by hand because undoing a plate edit drops the plate result, which leaves nothing to export.
- Do the same with a cycle result, this time undoing back. The Results banner may say stale while the export and the history row say current; the owner left this unchanged until someone sees it. Record what is shown.

### 5.6 The loop panel

**M20. 2F test 12.**
- Use the script and the value table in `docs/design/e15-coolant-loop-status.md`, section "M5 walkthrough (spec 2F test 12) — NOT RUN". Fill in its "On screen" column with the date, the build commit and the machine.
- The spec's values from before 2D are out of date:
  - Step 3: the pump row is now 80.5 kPa / 40.3 W, and Reynolds is 5411 / 5433.
  - Step 4: -36 °C gives `COOLANT_FREEZE_MARGIN` (2.975 K) and `LINE_LAMINAR` (Re 2128 / 2141). -40 °C is refused with `COOLANT_BELOW_FREEZE`.
  - Step 6: Medium inlet is about 252.981 K, the re-solved Te is 251.897 K, and COP is 2.537. The Apply button reads "Apply return T and ṁ·cp to Evaporator part".
- These are Linux values (E18 ruling 8). A small difference is a finding for the owner, not a re-record.

**M21. Loop panel checks no script covers (2F.3 to 2F.6; E18 ruling 43; E18 status, ledger rows 2F.3 to 2F.6).**
- In Fluid, choose "Custom…", type the last value and click "Use this fluid" once. Record whether it needs a second click.
- The property preview block fills in after a fluid change. No test runs `pollCoolantPreview` (P27).
- Nobody has pressed the Evaporator Apply button from the window.
- Look at the layout at a narrow window width.

### 5.7 History and sweep

**M22. 2E test 10.**
- Run the spec script on a copy of `validation/designs/plate-e0-sample-200w.design.json`.
- Watch step 1: that design also names the sample mesh. If File > Open shows no plate, start with `--plate-demo <copy>` (as the 2E.4 window smoke did) and save to the copy. This is an inference from the 1C.5 entry and has not been checked.
- Stale rows read "stale: inputs changed" or "stale: engine updated".
- The Cancel label and tooltip must never say the solve stopped (E18 ruling 36).
- The plot has no y-axis label; that is recorded and accepted.
- Record it in the E18 status file. Gate ε needs it.

**M23. The history panel and the Sweep window beyond the script.**
- Source: E18 status, entries "2E.4 — 2026-11-24" and "2E.6 — 2026-11-24", "Not verified".
- History panel: inline rename, the delete confirmation, group expansion, and the status line for a `.cryoruns` file that cannot be read (README: "a status line says to move or delete the file").
- Sweep window: the combos and inputs, the table, the plot at real DPI, the save dialog, and the CSV it writes. The CSV has `Tmax_C` and `sweep_value_W`; a compressor-speed sweep keeps `sweep_value_rev_per_s`.

### 5.8 Help

**M24. The Help menu, the Open link window, About (1D.2).**
- Source: E17 status, entry "1D.2 — Help menu, opener, About release line", "Not executed here"; E17 ruling 42; C10.
- Click each of the four Help items. A development build has no `docs` folder beside the exe, so the two guides open the GitHub `blob/main` page (E17 ruling 40). In the package they open `docs\getting-started.md` beside the exe (`resolveHelpTarget`).
- On Windows the opener is `ShellExecuteW`, called on the UI thread. The 1.5 s wait in E17 ruling 42 belongs to the Linux `xdg-open` path (an inference from `win32_dialog.cpp`). Record any pause.
- The Open link window shows the address when the opener fails. Inference from the code: a package on a PC with no `.md` file association should show it. The repository gives no other way to force it.
- After step 1D.13 (wave 30) a package on a PC with no `.md` association should open the guide in Notepad, and the Open link window should appear only if Notepad and the browser both fail. The check is described under "After wave 30" in the first section.
- In About / Credits, check the release line and "Copy release line", with and without a `RELEASE.json` beside the exe.

**M25. Guide sections 3 and 4 in the app (1D.3, 1D.7).**
- Source: E17 status, entries "1D.3 — Guides and README", "Not verified here", and "1D.7 — ...", "Not seen".
- On New cold plate, **Auto-propose ports**, **Place inlet** and **Place outlet** stay greyed until **Detach**. After Detach, steps 3 and 4 work. Check the outlet of an even-pass serpentine.
- Run section 4 end to end without ticking **Link to Plate Lab**. The second **▶ Run** must read the applied duty.
- Note the displayed number formats, for example `0.500000` mm in **Minimum cell size**, and the `Save*` top-bar text.

**M26. 1D test 9, the new-user run-through (1D.6).**
- What it needs, and the pass rule, are in B26 and B27; the owner's part is O1. It runs on the release package cut after 1D.5 (S8). Before 1D.5, `release.ps1` copies no `docs/user`, so the guide would fall back to the web.
- E17 ruling 51 (h) says the exit temperature does not depend on resolution, so the pass values hold after 1D.9.
- After 1D.9, section 2 of the guide describes the Waterblock as Uniform, and its Resolution-check sentence is rewritten. Run the guide as 1D.9 leaves it.
- The owner reads the result. An agent fixes the guide from the tester's report and never marks 1D.6 done.

## 6. For the owner: decisions and outside parties

Only the owner can do the items below. The authority is the "Outstanding for the owner" list at the end of `docs/PLAN-E17-kickoff.md` and of `docs/PLAN-E18-kickoff.md`. Every [F] ruling and every D-E17 and D-E18 decision stands until the owner amends it, so nothing here stops work unless its entry says so.

How an answer is recorded, following E17 rulings 48 and 52:
- a new numbered [F] ruling in the kickoff quotes the owner's words;
- the matching "Outstanding for the owner" bullet changes to "Decided" or "Answered", with the date;
- a decision that changes the plan also gets a dated amendment at the end of `docs/PLAN-v2.md`, as the web freeze did.

### 6.1 Blocking a step now

**O1. The gate-1 tester and their PC (blocks 1D.6).** Name an engineer who has not used the app, and check their PC for a Vulkan driver first (E17 kickoff, "Gate 1"). The repository gives no command. The check must show that the packaged `cryostudio.exe` opens its window. Without a Vulkan loader and device it prints `fatal:` and exits 1, and on a double-click the console closes at once (spec `docs/specs/1D-guides-and-feedback-forms.md`, "How it works today" and "Edge cases"). The pass rule is in B27. The run-through also needs O3, O5 and the 1D.5 package. An agent fixes the guide from the tester's report; no agent marks 1D.6 done. Record it in the 1D.6 row of `docs/design/e17-document-workflow-status.md`. Watch for this (inference): GitHub offers issue forms only from the default branch (the 1D.1 record says the same), and the forms exist only on the integration branch. So the tester cannot file the usability form before the forms reach main, unless the owner names another route.

**O2. The autosave interval of D-E17-1 (blocks the merge of 1A.4).** In force: E17 ruling 1, the interval `\max(60\ \mathrm{s},\ 50\, t_{\mathrm{serialize}})`, which is 60 s for any design that serializes in under 1.2 s, with no user setting (B8). A recovered design opens as Untitled, and Save As offers its original path. If the owner meant a flat 60 s, D-E17-1 says so must be said before 1A.4 merges. Record: D-E17-1 and E17 ruling 1.

**O3. Where engineers file feedback (D-E17-9, before the forms ship).** Three answers are needed: repository visibility; GitHub accounts for the engineers, or the tracker that takes reports instead; and the triage owner (D-E17-11 gives a weekly review). The records disagree on visibility. `CLAUDE.md` and `AGENTS.md` say both apps are open source (policy of 2026-10-31), while `scripts/native/release.ps1` cuts "a private Cryo Studio release" and publishes a "private repo release". In force: the forms are merged on the integration branch (1D.1, 1D.1b) and are not shipped. Record: D-E17-9.

**O4. The internal share for customer geometry (D-E17-10).** Name it, so that the forms and the triage owner can point to it. In force: both forms forbid attaching customer-confidential geometry and name no share. Record: D-E17-10.

**O5. The GitHub labels.** The forms apply `["usability", "feedback"]` and `["went-back", "feedback"]` (`.github/ISSUE_TEMPLATE/usability-report.yml`, `went-back-to-solidworks-ansys.yml`). The E17 kickoff says to create the labels `usability`, `went-back` and `feedback` with `gh label create` before 1D.1 ships, and gives no colours or descriptions. Suggested, not from the repository: `gh label create usability`, `gh label create went-back`, `gh label create feedback`. Then, once the forms are on the default branch, open the New issue page: both forms must appear with their required fields (spec 1D build step 1). Record it in the 1D.1 row, which lists the New issue page as still open. Its evidence entry says the labels exist on GitHub "per the task" (not confirmed in the repository).

**O6. `stb_image_write` v1.16 or v1.19.** Vendored: v1.16 at upstream commit `a570af1f` (`native/third_party/stb/UPSTREAM.md`), the version spec 1C names. Upstream is at v1.19 (2026-11-19), which fixes a memory leak after a failed PNG allocation and adds image-size validation; image sizes here are bounded by the window's framebuffer. In force: v1.16. A move is a later step that re-vendors the header, `UPSTREAM.md` and `native/third_party/MANIFEST.json`, and reruns `cryostudio::png_write`, which pins encoded bytes (P17; inference that the bytes may move). Record: E17 ruling 41.

**O7. `scripts/export-web-core.mjs`: repair or retire.** It fails before any transform with `export-web-core: FAIL — golden fixture count drift: 48 cases / 48 expected (43/43 pinned)`, also on main at `195252e`. Its checksum-pinned `scripts/export-web-core-assets/cut-README.md` names the deleted `version.test.ts` (W2 evidence in the E17 status file). `docs/legal/license-posture.md` already calls it historical tooling, not the release path. In force: left as it is. Either answer is a change under `scripts/` and runs `npm run gates:web` (S22). Record: E17 ruling 47.

**O8. The Excel list separator (D-E17-5, before 1C merges to main).** The check is M19. In force: comma only. If a team PC uses another separator, amend D-E17-5; spec 1C question 5 names a `.tsv` option as the alternative. Record: D-E17-5.

### 6.2 Answered already: do not ask again

| Id | Answer | Record |
| --- | --- | --- |
| O9 | The web app is frozen, not deleted: no web feature, no parity work. 1A.5, 2A.5, 2F.7 and the web half of 2B.6 are struck; D-E17-2 and D-E18-8 are superseded. Deleting `src/` is not planned and stays the owner's decision. | `docs/PLAN-v2.md` amendment of 2026-11-24; E17 ruling 45, E18 ruling 46 |
| O10 | Web golden re-mint on win32/node24 (both owner lists): it closes once the owner confirms default (3) in O14; that confirmation is the only act left (S22). | E17 ruling 45 (f) |
| O11 | The issue forms no longer ask which app (built in 1D.1b). | E17 ruling 48 |
| O12 | No template may have defaults whose first run ends with a resolution warning. The four bath templates meet this (1D.8). | E17 rulings 48, 51 |
| O13 | The Waterblock and `cold-plate-parallel` become Uniform templates at 0.25 mm and 0.5 mm, with the measured accuracy and "no Resolution check" in each notice (step 1D.9, merged as PR #167; E17 ruling 56). `thermetery-2hp-404a-14900k` stays listed with its warning as a stated exception; a measurement has since shown that a larger request budget alone does not clear it (E17 ruling 57, O51). 1D.9 also rewrites the guide's "budget exhausted" sentence, so that item is closed (E17 ruling 56). | E17 ruling 52, E18 ruling 50 |

### 6.3 Provisional rulings awaiting confirmation

The ranges are E17 [F] rulings 1 to 52 with D-E17-1 to D-E17-11, and E18 [F] rulings 1 to 50 with D-E18-1 to D-E18-10. All are in force as written, and E17 ruling 44 needs nothing. The rows below are the points that the owner lists single out.

| Id | Ruling | The question in plain words | In force |
| --- | --- | --- | --- |
| O14 | E17 45 | The web-freeze defaults that the Linux session chose and the owner did not state: (1) W1's banner saying the web app is frozen; (2) W1's refusal to run or save a design that carries content the web would drop or ignore; (3) keeping the 48 web expected files minted on linux/node22 as the files of record, with no re-mint on win32/node24. The records count (1) and (2) as one default, W1, whose alternative is leaving the web app exactly as it was. | W1 merged on the integration branch (PR #156); nothing of it reaches main without the owner |
| O15 | E17 28 | How a damaged `recent.json` and the POSIX state folder are handled (never blocks start-up; keeps valid entries; ignores a relative `XDG_STATE_HOME`). | As ruled |
| O16 | E17 35 | Undo and redo restore the tube routes their step held and do not re-route. This changes spec 1B. | As ruled |
| O17 | E17 40 | Guide-link fallback: `blob/main` or the release tag. A tag needs two things: the release cut must publish it, and `native/apps/cryostudio/ui/help_links.cpp` must build the URL from the release name. Only the URL strings and one assertion in `help_docs_test.cpp` change. Note: `release.ps1 -Publish` runs `gh release create "v$Version-$sha7"` with no `--target`, which creates a tag of that name on GitHub, while the ruling says the script creates none (inference about `gh`, not checked). | `blob/main` |
| O18 | E17 41 | Besides O6: the PNG capture has never run anywhere, so the Windows walkthrough (M15, M16) is its first test. | Accepted as built |
| O19 | E17 49 | The phase-1 review's dispositions. The manual passes it names belong to the owner or the Windows session. | E17-F1 closed (ruling 50) |
| O20 | E17 50, 51 | Saved designs gain an optional key, `markingFraction` in the adaptive policy (absent means 1), and the Resolution check's tie band becomes `\max(10^{-8},\ 0.01\,tol)`. Both change what E16 recorded. Adaptive algorithm version `adaptive-hmm-0.1.2`. | As built in 1D.8 |
| O21 | E18 19 | A load-face change clears both ports with a notice (spec 2B question 1); rotating them is not built. | Clear with notice |
| O22 | E18 20, 22 | The legacy-bindings migration keeps saved ports bit for bit (20). Follow-up E18-FU3: a legacy design with saved ports, no hidden body and no binding, opened with a renamed STL, takes the fresh-import path and loses its ports with the notice (22). | 20 as built; FU3 not built |
| O23 | E18 21 | On Adaptive a feature is thin when `S + \epsilon / h_{min} < 2`, with `S = \sum_i \ell_i / h_i`. To be confirmed with the false-alarm count (O43). | As built (2C.3b) |
| O24 | E18 27, 28 | Generated port bands cover the mouth section padded by 1 µm, amending spec 2A (27); step 2C.5b was added (28). | As built |
| O25 | E18 30 | Four 2D questions: `Dh` as the fourth argument of `singlePhaseDuctNu`; "nondecreasing in Re" read at a fixed bin (at fixed `x^{*}` the blend falls by up to 23 % for Pr below about 2); no pressure-drop split on a floored channel; 2D.6 owned three re-pins outside spec 2D. | As built |
| O26 | E18 32, 36 | Sweep points count against the 500-record history cap, and the baseline is never evicted (32). A heat-load sweep scales source-body heat regions; cancelling a cycle point releases the claim at once while the worker still solves (36). | As built |
| O27 | E18 34 | Should a curve search that ends on the pressure-floor boundary lead with one refusal code? Today 1 Pa of discharge pressure flips between `LOOP_PRESSURE_BELOW_FLOOR` and `PUMP_CURVE_NO_INTERSECTION`, and the latter's message says "manifold inlet" when a channel march floor acted. A change belongs to the E15 loop engine. | The test accepts either code (P20) |
| O28 | E18 35 | New cold plate over an existing design: keep the default 400 W die at the corner and the previous IHS block, source bodies, interfaces, jet, loop, transient and material (items e, f)? Over a readable version-1 block, should it write a fresh block instead of keeping unknown keys and, Parallel over Parallel, a hand-written `firstPass`? | Kept, as built |
| O29 | E18 38, 39 | Exports read the fingerprint rule (step 2E.2b). Run refuses a generated plate that fails the void check, which spec 2A does not ask for. | As built |
| O30 | E18 40 | Besides O42: may the 2D.7 tooltip sentence and pressure-drop column entry under `src/` be dropped now that the web is frozen? | Merged, kept |
| O31 | E18 43 | None of seven steps (2F.3 to 2F.6, 2E.4, 2E.6, 2A.6) has been seen on screen; the walkthroughs are their first test. | Accepted |
| O32 | E18 44 | Hiding a component carries the loads, IHS block, bodies and jet target with the plate on all axes, which changes D-E14-7 for x and y. Review note N3: after an undo back to a cycle result's inputs, the Results banner says stale while the export and the history row say current. | Carry as built (2A.7); N3 left as is |
| O33 | E18 45 | A face pick in a walled recess over a cavity is refused (`RecessOverCavity`), and the user types the port box. | As built |
| O34 | E18 49 | The 2F.9 test fix rests on reading the worker's code: the race reproduced 0 times in 600 runs, both before and after. | Accepted |
| O35 | E18 3 | The one-time "results changed" notice (spec 2B question 2) is not built; D-E18-2 stands (release notes and the "engine updated" history status). | Not built until the owner decides |

### 6.4 Spec questions left open (D-E17-11, D-E18-10)

Under E17 ruling 8 and E18 ruling 9, [F] answers such a question provisionally and the step proceeds. Answered provisionally above: 1D question 2 (O17), 2B questions 1 and 2 (O21, O35), 2E question 2 (O26). These are still without an answer, each with what is in force:

- O36. 2A question 2: should `portDiameter` drive a real bore through the cover? In force: metadata only; spec 2A excludes port bores in phase 2.
- O37. 2B question 5: multi-port support (CP-08) as a phase-3 spec? Nothing built.
- O38. 2C question 3: a per-feature card with Show and Apply, or feed the measurement to the E14 advisor? Nothing built.
- O39. 2D question 2: which bend-K source for mm laminar channels, chosen when 2D-B is planned (O49).
- O40. 2D question 5: calibration multipliers now or after bench data? In force: none; the Software plan settles it with V7 data (O54).
- O41. 2E question 5: a read-only history view on the web? Nothing built; under the freeze the answer is no web work (inference).

### 6.5 Model and physics items to read

**O42. References not checked against primary sources.** Someone with access to the publications should check every citation in `docs/design/sp-duct-model.md` (authors, titles, journals, volumes, pages, years; its "Not verified" says they were written from memory). That includes the Shah and London (Wibulswas) rectangular thermal-entry table, the Muzychka and Yovanovich papers of 2004 and 2009, Crane TP-410 and Jones 1976. Today the model reads 0.7 to 8.2 % high against an independent finite-volume H1 Graetz solve, inside its stated h band of +5 % and -20 % (`docs/design/sp-duct-model.md`, "Uncertainty"). Do this before the note is cited outside the repository (E18 ruling 40). The records say nothing about what to do on a mismatch. Suggested: record it as an evidence entry in `docs/design/e18-plate-authoring-status.md` and let [F] rule.

**O43. The thin-feature false-alarm count (D-E18-4 revisit).** On `cpu-evap.stl` at 1 mm there are 62 groups: 3 real features under two cells (a 1.19 mm gap, a 1.41 mm floor, a 1.48 mm wall) and 59 slivers (58 gaps of 0.0184 to 0.0190 mm, one wall of 0.0136 mm). Both warnings name a sliver, and both offer Adaptive meshing, which refuses this mesh with `E16_GEOMETRY_INVALID`. Decide the severity, the two-cell threshold and the Adaptive offer. In force: Warning level, two cells. Record: D-E18-4, E18 ruling 33, `docs/PLAN-v2.md` amendment "E18 2C".

**O44. The slivers on `cpu-evap.stl`.** Check the 59 slivers against the CAD model: are they export artefacts or the assembly's mating faces? The records give no action after the answer.

**O45. The single-phase model changes of 2D.8 (D-E18-6, beyond the letter of spec 2D).** On the voxel grid, the section is the median station section between the ports. The duct shape is one leg's, with the leg count `N` (an Info warning `SP_PARALLEL_LEGS` when `N > 1`; header losses are not modelled). The march runs at the channel flux. The walls of the inlet port region take the developed coefficient. Against the first 2D.8 commits, that raises the sample plate's peak from 339.55 to 340.74 K at a one-layer inlet box, and the Waterblock golden's peak by 1.65 K with Rjc up 10 % (1.25 K above the value before 2D.8; M13). A deeper box still lowers the peak by 0.015 to 0.029 K per layer. A real plenum may have a higher coefficient, so the rule errs on the warm side. Engine version `e7-sp-native-1.1.0`; the figures of record are in `docs/design/sp-duct-model.md`. Record: E18 rulings 44 and 45.

**O46. The Waterblock at 0.25 mm and the voxel cap.** 542,720 solid voxels against the default cap of 600,000, about 90 %. With the default cap a slightly larger block of the same kind is refused until the user coarsens it, and Plate Lab's grid line, which counts the bounding box (614,400 cells), reads "may exceed the solid-cell solver cap" on the template's own defaults. [F] decided, for the owner to confirm, that the template sets its own Solid cell cap to 1,200,000 and that the fixed caution "Voxels under 0.5 mm can make the solve very slow." is removed (second part of step 1D.9). Whether the native app's default caps should rise at all is left open; D-V4-7 in `docs/PLAN-v0.4-batch.md` records the 600,000 default as a latency guard of the web era. Record: E17 rulings 52 and 53 (a). The step merged with both (E17 ruling 56). One more decision of [F] in the same step is yours to confirm (E17 ruling 55): creating a template now resets the voxel size and both cell caps to the template's own values, so a size or a cap that the user typed does not survive it; one undo restores it. Without that rule, a TEC cold plate or 404a jet template created after a Waterblock inherited 0.25 mm and was refused. Other plate fields still carry from one template to the next (channel keys of other cooling modes, `load`, `floodLevel`, `floodVaporH`, `jet`); whether a template should start from a wholly fresh plate section is your question.

**O47. Plate peak against source peak (an inference of [F]).** On the bath templates the plate peak is a cell value that stops moving (the hottest 0.5 mm cell is not refined again). The source peak, about 0.18 K higher and moving 0.004 K or less over the last levels, is the better estimate of the hottest point. The Resolution check stays a target on the change between levels, not an error bound. Record: E17 ruling 52.

**O48. A real SolidWorks export.** Someone with SolidWorks checks that its binary STL headers start with `solid` and that touching parts share exact vertices; no test pins the edge-sharing merge. Record: spec 1D "Not verified", 1D.4 evidence in the E17 status file.

### 6.6 Follow-ups waiting to be scheduled

- O49. 2D-B: turn, header, contraction and expansion losses, early in phase 3, with the bend-K source (D-E18-5).
- O50. E18-FU1: the bath seal is tested in world coordinates in `simulate_prep.hpp`. 2B.6 merged docs only, so a separate fix is what remains (inference). The 2B.5 note belongs with it: the Waterblock's flush-bottom ports under an IHS slab read `CHANNEL_PORT_LEAK`. Record: E18 ruling 13.
- O51. **A choice on the 404a template (E17 ruling 57).** The measurement is done. As created the template stops on the request budget one level above its floor (about 20 s). With the budget raised it reaches the floor (about 62 s) and still does not meet the check: the source peak moves 0.207 K at the last level, against a target of 0.2 K. The owner's options: leave it as the stated exception; make it a Uniform template at 0.25 mm with a solid-cell cap of about 2,000,000, like the Waterblock (19 to 28 s, no Resolution check; [F] recommends this for the tester release); or give it a floor of 0.0625 mm and 6 passes and raise the engine's three request limits, for a first run that meets the check in about 206 s and 1 GB. Separately, the measurement found an engine defect (requests that refine nothing count against the budget; the budget exit comes before the floor check) that can be fixed as its own step. Still open from rulings 51 and 52: a Resolution check for Uniform runs; marking below the target as the default for every Adaptive run. Answered on 2026-12-08, as relayed (E17 ruling 61 (a)): "yes, uniform 0.25 is fine". Built as step 1D.11.
- O65. **Crash reports on an account whose folder is outside the ANSI code page (E17 ruling 67 (e)).** `crash_handler.cpp` reads `APPDATA` with `GetEnvironmentVariableA` into `MAX_PATH` characters and makes its folder and its files with the ANSI calls. On a Windows account whose folder has characters outside the system's ANSI code page, a crash writes no report in `%APPDATA%\CryoStudio\crashes`; with no usable value at all the report goes to a folder named `crashes` in the working folder. The fix is small, the wide calls throughout, and it needs a run on Windows. Not scheduled.

### 6.7 Windows results that need the owner's decision

Pins minted on Linux are per-environment (E18 ruling 8). The rule for a mismatch is P21, and its sources are in S20. The owner chooses a per-platform pin or the tolerance tier behind `-DCRYO_GOLDEN_BYTE_REFERENCE=ON`.

| Id | Test | Pin and procedure |
| --- | --- | --- |
| O52a | `plate::singlephase_golden_test` | P9 |
| O52b | `cryostudio::plate_e2e_generator`, `cryostudio::plate_e2e_generator_mesh` | P14 |
| O52c | `cryostudio::run_fingerprint` | P16 |
| O52d | `cryostudio::solver_thread`, E15 loop tests | P10, P11, P12, P18 |
| O52e | `cryostudio::e16_defaults` | P7 |
| O52f | `gpu::plate_couple_parity` | P3 |

**Results of 2026-11-25** (i9-10900K, TITAN RTX, driver 621.24, w64devkit GCC 16.1.0; the two Windows entries of that date in the E17 status file). Read here, not re-run: the Linux machine cannot run them.

| Id | Result on Windows x86-64 | What is asked of the owner |
| --- | --- | --- |
| O52a | Differs. `Rjc` reads 0.11817267764113865 where the committed file has 0.11817267764116196; the dump is 699,169 bytes against 699,172. | Per-platform pin or tolerance tier. |
| O52b | `cryostudio::plate_e2e_generator`: the dump hash differs (`fa25b415…` against the pinned `ee2e056e…`). `plate_e2e_generator_mesh`, the design pin, passed. | Per-platform pin or tolerance tier. |
| O52c | Passed: all five fingerprints of P16 match. | Nothing. |
| O52d | P10, P11 and P12 passed. P18: five of the seven fingerprints differ (setpoint, UA, cycle, curve, heat arm); series-e0 matches; the 2x1 value equals the x86-64 value E15 recorded. One thread equals four threads for all seven. | Per-platform pin or tolerance tier for the five. |
| O52e | Passed: exit rise 2.392336720858 K against the pin of 2.3923 K within 0.02 K. | Nothing. |
| O52f | Fails 20 of 20 on the integration tip and 20 of 20 on main at `195252e`, so the cause predates E17. No solve fell back to the CPU. The second run of the 0.5 mm case in one process differs from the first from its first solve, the same way in every run; the iteration counts are equal. `CRYO_GPU_PRECOND=cheb` and `CRYO_GPU_CHUNK=uniform` fail the same check. | Whether it blocks the merge to main, and who takes it. By the rule of P3 it does not count against E17. |

[F]'s reading, for the owner to accept or not. On the three pins: the one value that can be compared, `Rjc` of P9, differs in the fourteenth significant digit, which is what two platforms' math libraries give (an inference; no one traced it, and for P14 and P18 only the hashes are known). E18 ruling 8 already says a pin minted on Linux is per environment, so a second pin minted on Windows x86-64 beside each keeps a byte gate on both machines; a tolerance tier would drop it on one. On O52f: the Windows session's evidence points at state carried from one coupled run to the next in the same process (a reused device arena or a warm start; its inference), not at a race. That is a defect in the GPU engine's claim of byte determinism per device, older than this plan, and worth its own item outside E17.

**State on 2026-12-08, on `preview/plate-lab-redesign` (`b4f1046d`).** The table and the reading above describe the integration tip `e1de999e` and main. Three later commits of 2026-11-27 by the Windows session (`a2ebb58c`, `650b880f`, `0782eeb6`) act on O52a, O52b and O52f; their record is `docs/design/windows-release-blockers.md`, and E17 ruling 62 summarises it. In short: Windows x86-64 now has its own byte reference for P9 and its own dump hash for P14, selected by CMake, with the Linux references unchanged; the P9 difference was compared value by value (873 doubles, at most 2.3e-8 in absolute terms, 4.15e-12 K at the peak; the operation where it starts was not isolated); and the CG and MG shaders qualify their floating-point results as `precise`, checked by the new test `shader::fp_contract`, after which `gpu::plate_couple_parity` passed on an RTX 5080. Not in those commits: P18, and a run of the parity test on the TITAN RTX of the i9-10900K. [F]'s reading above, that state is carried from one run to the next, is not supported by that record, which names no proven cause. Rule S20 was written before these references existed: where a Windows reference now exists, a mismatch on Windows is a mismatch against that reference.

**O57. The `sample-e0` budget on the i9-10900K.** `scripts/native/qualify-e16.ps1` ends with a failed budget on that machine: a median of 5,233 ms against 5,000 ms after platform step P5 (7,569 ms before it); memory is within budget. The budgets were recorded on the i9-13900K. Whether the older CPU is held to them is the owner's call. The preparation times themselves improved by the same ratios as on Linux (P24). Answered on 2026-12-08, as relayed (E17 ruling 61 (g)): the machine was overheating and was clocked down, the slowdown is explained, and a result is not held back only because it misses a time budget by a small margin.

**O58. `scripts/native/run-gpu-gates.ps1` under Windows PowerShell 5.1.** When a gpu test fails, line 88 (`& ctest ... -L gpu -V 2>&1`) turns ctest's line on stderr into a terminating error, and the script stops with exit 1 before it writes its report. The gate still fails closed, but there is no `gpu-<sha>.json` to read. Not fixed: it is a script only Windows can run, and it shows only while O52f is red.

**O59. `gpu::window_lifecycle` needs 29 s for 60 frames on the i9-10900K.** That is about 0.48 s a frame, with the base binary too, against a limit of 20 s a case; on Linux the whole test takes about 5 s. Platform step P6 raises the limit to 60 s so that the recovery cases can run under ctest there (E17 ruling 59). As merged (PR #171, E17 ruling 60) the whole test also has 180 s where it had 90 s: 14 cases and 110 frames at 0.5 s a frame, plus 2 s a case, is 83 s, and twice that is 166 s. Why a frame is that slow on that machine is not known. If it is the same in a window that a person uses, it is a defect and not a test matter. Answered on 2026-12-08, as relayed (E17 ruling 61 (g) and (h)): both limits are approved, for the same reason as O57.

**O60. The packaged guide and PCs with no program for `.md` files.** Help passes `<exe folder>\docs\getting-started.md` to `ShellExecuteW`; if Windows has no program for `.md`, Help opens the GitHub page instead (`openHelpLink`). Gate 1 asks that "the guide opens from the package's docs folder", and a tester without access to the repository cannot read the GitHub page (O3). So either the tester's PC gets a program for `.md` before the run-through, or the app gets a second fallback that needs none (opening the file in Notepad, or shipping the guides as `.html` as well). Nothing is built; [F] suggests the Notepad fallback as a small step if the owner wants one. Answered on 2026-12-08, as relayed (E17 ruling 61 (d)): the Notepad fallback "sounds good". Built as step 1D.13; not yet run on Windows.

**O61. The helper process for crash recovery (E17 rulings 61 (j) and 64 (d)).** The owner asked, as relayed, for crash recovery to become an option "with a watchdog that removes the relevant files". Step 1A.9 built the option without the helper: with the option off the session writes no autosave and holds no lock, so a crash leaves nothing for a helper to remove. A helper would add a second process that must itself survive the crash, find the right files and not race the next start. If the owner still wants it, for the files of a session that crashes with the option on or for another reason, it is a further step on top of 1A.9. Answered on 2026-12-09, as relayed (E17 ruling 66 (a)): "Sure, without the watchdog". No helper process; 1A.9 stands as built.

**O62. Files of an earlier crash while the option is off (E17 ruling 61 (k)).** With the option off, the files that a crashed session left while the option was on are still offered once at the next start, and Recover deletes them after the design has loaded. The other way would be to delete them unseen at start. In force: offered once. Answered on 2026-12-09, as relayed (E17 ruling 68): asked whether these files are still offered once when crash recovery is off, the owner said "62: yes". The behaviour stays as step 1A.9 built it.

**O63. The Windows crash dump (E17 ruling 61 (k)).** `crash_handler.cpp` writes `crash-*.txt` and `crash-*.dmp` under `%APPDATA%\CryoStudio\crashes` with `MiniDumpWithIndirectlyReferencedMemory`. A dump can hold parts of an open design, imported geometry among them, and the crash recovery option does not govern it. Nothing is changed. The owner says whether the dump stays as it is, is tied to the option, or gets its own setting. Answered on 2026-12-09, as relayed (E17 ruling 66 (b)): "It's fine if the dump no longer contains dump data". Built as step 1A.10 (ruling 67): no heap memory and filtered stack memory, whatever the option says. Still the owner's: to confirm that the answer means the design data and holds always, and to accept or refuse the stack filter, after which a dump shows call stacks and no values of variables. Not yet run on Windows. Confirmed by the owner on 2026-12-09 in the Linux session's chat (E17 ruling 69 (a)): both readings and the stack filter. Closed, but for the run on Windows. State on 2026-12-10 (E17 rulings 72 and 74): on Windows, as relayed, the library's filter left a test pattern whole in the stack memory of the dump. Step 1A.11 has the app filter the memory of the dump itself; it is merged, and it has not run on Windows. The registers of every thread stay in the dump, the floating-point and vector registers included; whether they may stay is put to the owner. State on 2026-12-11 (E17 ruling 75): the re-check of step 1A.11 passed on the i9-10900K. The registers of every thread still stay in the dump, and whether they may is still the owner's.

**O64. Where wave 30 merges, and the confirmation of rulings 61 to 65.** The wave is on `agent/e17/wave30`, built on the preview branch, with no pull request, at the owner's instruction as relayed. The owner says into which branch it merges and when. The E19 cap change starts from a commit of this branch that the owner names. Rulings 61 and 62 record the relayed answers; 63 is [F]'s decision on the Adaptive request count and the version `adaptive-hmm-0.1.3`; 64 and 65 accept the four steps. Since 2026-12-09 the branch also holds rulings 66 and 67 and step 1A.10; the question is the same, for rulings 61 to 67. Ruling 68 records the answer to O62; the question here now covers rulings 61 to 68. Answered on 2026-12-09 in the Linux session's chat (E17 ruling 69 (c) to (h)): "Whichever that causes less issues when the Windows machine is back on and starts working from its end." [F]'s choice under it: nothing merges now; when the Windows checks have passed, `preview/plate-lab-redesign` moves to the tip of the wave; the E19 cap change starts from the tip of this branch. Still the owner's: to confirm or amend rulings 61 to 65, 66 (a), 67 and 68. E17 ruling 70 adds what is the owner's: the order on the i9-10900K of this lane's session and the E19 worker; whether the E19 hub may pass results of its worker's run to the Linux session; and whether the push of the preview branch may come once the build and the whole battery have passed on Windows, with the checks by hand still owed. Until the owner answers the last, the push waits for those checks as well, and [F] asks before it in any case. Answered in part on 2026-12-10 (E17 ruling 71): "Trust the hub's decision please." [F] read it as leaving the first of the three things that ruling 70 adds, the order, to the E19 hub session. The owner archived that session later the same day and wrote that everything it had told [F] could be trusted (E17 ruling 73), so the order that it gave stands and nothing new passes through it. The third, the push of the preview branch, is still open. Since 2026-12-10 the branch also holds step 1A.11 (E17 ruling 74), and the push of the preview branch waits for its run on Windows as well (E17 ruling 72 (e)). State on 2026-12-11 (E17 ruling 75): that run passed. The push of the preview branch still waits for the owner, the checks by hand and in a window of "After wave 29" and "After wave 30" are still open, and [F] asks the owner before it.

### 6.8 The validation track and gate 2

**O53. What the owner supplies (V1, V2).** Settle the open items of `docs/specs/plan/reference-case-ansys-twin.md`:
- whether load and flow change together in the heated runs;
- the names `ANSYS-TWIN-01` and `SL-TWIN-AVG`;
- the case-temperature definition;
- the pass bands;
- the size of the request (13 solves; the smallest useful set is the 8 TW-P runs, TW-R02 and TW-R02-FINE).

"End wall" and "Heater position" can close: every dimension equals the generator's default parallel plate (V1 agent check, E18 status). Then supply the STL, name the ANSYS engineer, arrange the ANSYS time, delete the open-items section, and freeze and send the sheet. The sheet's line "Today's model should miss on pressure drop" predates 2D (inference: edit it before sending). The engineer returns the two bench CSVs marked as a twin.

**O54. What agents do once V2 exists, and the bench.**
- V3, the predict bridge: per E18 ruling 50 it sets and states the discretization of every predicted point itself, never taking the template's. It runs each point at two voxel sizes and files both, because a Uniform run has no Resolution check. It first confirms from the code which result field carries Rjc (E18 ruling 11).
- V4 and V5 compare with `node scripts/validate-bench.mjs compare --kind dpflow|rjc` (E18 "Gate 2"), with bands of 15 % for pressure drop and 25 % for Rjc. V5 files its report under `validation/reports/`. The owner reads both and decides whether a twin needs tighter bands. Twin agreement does not close gate 2.
- V6, the bench pack, is committed before any measurement.
- V7 is the owner's:
  - hardware, a bench plate and rig time. The sheet's plate gives about 17 to 155 Pa, which is small for a transducer, and it has no real manifolds;
  - first a water pressure-drop sweep at 8 or more points over a 3x flow range, then Rjc at 3 or more loads, then O40 with the data.

### 6.9 The end: checks, release cut, merge

**O55. The three checks before anything merges to main,** on the Windows machine (both owner lists):
- the release lane, `powershell scripts/native/release.ps1 [-Version x.y.z] [-Publish]` (S8, P6). With `-Publish` it runs `gh release create` as a private release (O3, O17);
- the GPU gates, `scripts/native/run-gpu-gates.ps1` (S9, P5), required where a step touches `native/shaders/**` or `native/libs/conduction/src/vk/**`;
- the `native-msvc` job of `.github/workflows/ci.yml`, dispatched by the owner (S11, P4). Choosing the integration branch with `--ref agent/e17-e18-integration` is suggested, not from the repository.

**O56. The release cut and the merge.** Cut the release at phase-2 close with `release.ps1` (E18 owner list), after the gate-1 package of 1D.5 and the run-through of O1. Then merge `agent/e17-e18-integration` to main; nothing merges to main without the owner. Before the merge, the Windows battery (P1), the manual GUI scripts (M1 to M26) and O8 must be done. State on 2026-12-09 (E17 ruling 69): the owner's pull requests are the path to main, #174 from the preview branch into the release branch and #173, a draft, from the release branch into main. The integration branch is contained in both, and [F] merges nothing more into it.

## 7. What to send back

For each id of this document that names an action, give one result line:
- `S<n>: passed`, with the output line it rests on (for a ctest run, its summary line, such as `100% tests passed, 0 tests failed out of <N>`);
- `S<n>: failed`, with the failing names and their output;
- or `S<n>: not executed`, with the reason (no GPU found, glslang absent, waits for 1D.9, owner's action).

The same form holds for B, P, C, H and M ids.

Results go into an evidence entry appended to the end of the evidence log of the epic's status file: `docs/design/e17-document-workflow-status.md` for E17 steps and platform runs, and `docs/design/e18-plate-authoring-status.md` for E18 items. The existing entries take this form:

- a heading `### <step or subject> — <title> (<date>, <machine>, branch `<branch>`, <pull request or state>)`, or `### <subject> on <machine> (<date>)` for a run that is not a step;
- an opening paragraph that says what was built or run and on which commits, and notes that the evidence commit after them is docs-only;
- a list "Commands and the output relied on", each item the exact command and the line it printed, in backticks, with negative controls where a test was shown to fail without the change;
- "Recorded, accepted: …" for deviations, and a closing "Not verified" or "Not executed here" list with reasons.

A Windows entry always states:
- the machine (CPU and Windows version);
- the compiler (w64devkit 2.8.0, GCC 16.1.0, and the CMake and Ninja versions);
- the GPU and driver version;
- the commit tested (full SHA);
- the preset and build folder;
- each command as run;
- the ctest summary line, with every failed or skipped test by name.

The Linux session reads these entries, verifies them under E17 ruling 27, and writes the rulings that follow from them.

State on 2026-12-10 (E17 rulings 73 (f) and 74). The Linux session cannot read anything on the Windows machine, and the E19 hub session that relayed the first run is archived. A result reaches the Linux session only through the owner. Push the entry, the report and the logs as a branch of your own under `agent/` ("Read this first"), and give the owner its name and the report in your own chat. [F] has proposed that the owner then names that branch in the Linux session's chat or pastes the report; the owner has not answered. For the re-check of step 1A.11, "After wave 31, for the Windows machine" lists what to send.

State on 2026-12-11 (E17 ruling 75). The result of the re-check of step 1A.11 came back on a branch of the Windows session's own, `agent/10900k/e17-1a11-recheck`, and its report by a direct message between the two sessions, not through the owner. The Windows session had the owner's permission in its own chat to send messages directly, as it reports. On the Linux side [F] reads the owner's words of 2026-12-11 as allowing the same (E17 ruling 75 (e)).

## 8. Doubts in the records

Settled from the repository. These texts disagree, and this document follows the reading given here:
- Linux test count (S1, P1): ctest leaves disabled tests out of its total (E14 status file), so the 275 exclude the 29 `spirv_current` tests. Expect 304 on Windows.
- Claim commits (S13) go straight onto the integration branch, as `007b3db3` did.
- Web gate (S22): E17 ruling 47 names `scripts/` explicitly. The AGENTS.md paragraph does not repeat it, and the ruling governs.
- 1D.9 files and notices (S25, 5.4): rewritten from the merged tree `dd733ee5` after the merge. The entries of section 5 that give a "before 1D.9" state were not rewritten.
- 2B.5 check 1's "legacy preset path" cannot be reached from the window (M8).
- 2D.8 peak rise (M13, O45): 1.25 K against the value before 2D.8, and 1.65 K against the first 2D.8 commits.
- Menu export against command-line export (M17): equal apart from `exported_utc`.
- "Append-only" (S21): the E18 log says it in words; the E17 log says only that steps append.

For runs on Windows:
- The Windows GPU (S1, P5). The records since 2026-11-21 name an RTX 5080 with driver 621.01. The headers of `run-gpu-gates.ps1` and `release.ps1`, native/README.md and `docs/PLAN-v2.md` still name the RX 6800M. Report the device you see.
- Re-mint scope (S20). The first sentence of E18 ruling 8 still lists the E15 loop SHA-256 values for "a confirming run or a re-mint", while the ruling 45 owner bullet says not to re-mint them. Other pins minted on Linux follow S20 by inference. The owner should confirm.
- A tolerance tier for P9 does not exist and would need code (P21).
- `gpu::plate_couple_parity` (P3): the commit and date of the failing Windows run are not recorded. The E14 record of the same failure at `88a0354` suggests that main may fail too.
- `run-gpu-gates.ps1` exits 0 when every test skips. Only the status in the report shows this (S9, P5), and in the release lane only the packaged-exe smoke (exit 125) catches a missing GPU.
- The exit codes 0, 1, 2 and 125 are documented for the sweep and for `--plate-backend gpu` only, not for every headless command (S6).
- The qualification case id `waterblock-explicit-adaptive` (P22) is confirmed on the merged tree.
- The P26 mesh size is unsettled. 1C.1 timed fingerprints on a 2-million-triangle import, while Adaptive preparation is limited to 200,000 triangles.
- That P19's three byte-gated goldens were minted on Windows is supported only indirectly (the preset note and the E18 kickoff).

For the builder of 1A.4:
- Landing rule (S25): neither kickoff says whether a 1A.4 change to `window_app.cpp` may run while 1D.9 changes `app_state.cpp`. This document takes the strict reading. 1D.9 has merged, so the question is open only for a later step.
- Spec 1A gives no rule for what Later leaves behind, or whether Later releases the lock (B6).
- B10's rule that an autosave calls neither mark function is derived from spec test 7, a header comment and ruling 13, not stated in any ruling.
- "The largest validation design with geometry" (B6, B17, P25) names nothing that exists. B17 picks `cpu-evap.stl` with its design.
- The records name no place to record the 2E test 7 autosave case (B17).
- E17 ruling 42 covers the Help opener's child but not the zenity child (B14).
- Gate α still says "tests 1 to 10 pass here", and test 10 is the struck web test of 1A.5 (E17 kickoff, Gate α).
- Who ticks the checkbox for a Windows pull request (S16): E18 ruling 15 says "the orchestrator"; that this is the Linux session is an inference.

For the Windows code (section 4):
- `--open` outside ASCII (H3): ruling 29 said it works, but the code passes the narrow token. E17 ruling 53 (b) corrects the ruling, and step 1A.7 (merged, E17 ruling 54) fixes the path for characters inside the code page; the fix has not run on Windows.
- A logoff may not reach the close path (H6).
- Save dialog: the overwrite prompt relies on a Windows default, and the default name is widened byte by byte (C9, H7).
- `export_write_test` may fail under a non-ASCII `%TEMP%` (H8).
- `imgui.ini` on Windows: the claim that a run does not touch the tracked file is an inference from `resolveIniPath` (section 5 intro).

For the window checks:
- 2D test 11 step 5 needs a build from before 2D, and none is named. The pre-2D T max of the Waterblock template is not recorded (M13).
- 2E test 10 step 1: File > Open of the copied design may show no plate, and it is unknown whether `--plate-demo` sets the document path for step 5's Save (M22).
- 2B test 12 step 7: "budget exhausted" before 1D.9 is treated as not a failure, by inference from E17 ruling 48 (M9).
- Who runs 1C test 12 and 2C test 10: the specs say an engineer, while the owner lists give all manual scripts to the owner (5.1).
- 1D test 9: the spec's check value reads 302.04 K / 29.19 °C against the measured 302.392 K / 29.24 °C. The band 29.0 to 29.4 °C holds, and the spec was not edited (B27).
- Specs 2A test 10, 2B test 12 and 2D test 11 say the Waterblock or Parallel plate "opens Adaptive". That stops being true when 1D.9 merges, and E18 ruling 50 leaves spec 2A unedited.

For the owner:
- Release tag (O17): ruling 40 says `release.ps1` creates no tag, but `-Publish` runs `gh release create` without `--target`.
- The ref of the gate-1 release is not stated, and the issue forms show only from the default branch (O1, B26).
- RELEASE.json note: "solves run on the CPU by default" is an inference from the Plate Lab GPU toggle (B23).
- Visibility: open source (AGENTS.md) against "private repo release" (`release.ps1`) (O3).
- The labels on GitHub are confirmed only "per the task" (O5).
- E18-FU1 says it is "listed for the owner" but is not in the E18 owner list (O50).
- The E18 owner list still asks to "fill in the web gate baseline row", which both status tables already hold (PASS on main at `195252e`).
- Whether v1.19 of `stb_image_write` changes the bytes that `cryostudio::png_write` pins is not checked (O6).
- The reference-case sheet's pressure-drop line predates 2D (O53).

Stale text a Windows reader may meet:
- The E17 kickoff's line "No step has been built yet", and its "Not verified" claim that no mingw cross preset exists (platform step P4 added `check-mingw-cross`).
- The E18 kickoff's "Nothing in E18 has been built or run".
- `docs/design/e17-long-double-audit.md` names `adaptive-hmm-0.1.1`; the current version is 0.1.2 (S10).
- The E18 owner list and the 2D.5 entry give "698991 bytes"; the current value is 699,172 (P9).
- The 2D.6 entry gives -69907.4 Pa; the current value is -69804.6 Pa (P11).
- The comment above `kWaterblockExitRiseK` names engine 1.0.0 at `49784c8`. The value still holds at 1.1.0 (P7).
- Spec 1A says `serializeDesign`, where E17 ruling 50 binds `serializeDesignCopy()` (B13).
- E17 ruling 41 says the swapchain copy "has not run anywhere", while the 1C.6 entry records a capture through a temporary hook on Linux (P29).
- The `native-msvc` header in `ci.yml` says the job had not run as of N0.2, and no later record says otherwise (P4).
