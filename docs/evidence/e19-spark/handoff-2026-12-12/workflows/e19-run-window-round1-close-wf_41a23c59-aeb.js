export const meta = {
  name: 'e19-run-window-round1-close',
  description: 'Close round 1 of the run window: check the fixer\'s commits read-only, build the Workshop key gate and the headless cancel probe (lead rulings 26 and 30), review that, fix what is confirmed. No push.',
  phases: [
    { title: 'Check and build', detail: 'one Opus reviewer reads the fixer\'s four commits on an export; one Opus builder adds the Workshop key gate and the cancel probe', model: 'opus' },
    { title: 'Review the probe', detail: 'one Opus reviewer, read-only, on the builder\'s commits', model: 'opus' },
    { title: 'Fix', detail: 'one Opus agent confirms each finding of both reviews, fixes it with a test, re-runs the gates', model: 'opus' },
  ],
}

const STAGE = {
  type: 'object',
  properties: {
    head: { type: 'string', description: 'full SHA of HEAD at the end' },
    commits: { type: 'array', items: { type: 'string' }, description: 'full SHA and subject of each commit you made, oldest first' },
    tree_clean: { type: 'string', description: 'what git status --porcelain printed at the end (empty if clean)' },
    steps: { type: 'array', items: { type: 'object', properties: {
      step: { type: 'string' },
      status: { type: 'string', enum: ['done', 'done with a deviation', 'stopped'] },
      named_tests: { type: 'string', description: 'the ctest -R command and its verbatim pass or fail lines' },
      battery: { type: 'string', description: 'log path, the verbatim "tests passed" line, failed test names' },
      cross_build: { type: 'string', description: 'command, exit code, warnings' },
      mutants: { type: 'array', items: { type: 'string' }, description: 'one line per mutant: the edit, the test, the failing line it produced; or SURVIVED with what you then changed' },
      deviation_or_stop: { type: 'string' },
    }, required: ['step', 'status', 'named_tests', 'battery', 'cross_build', 'mutants', 'deviation_or_stop'] } },
    probe_usage: { type: 'string', description: 'the exact command lines of the cancel probe (CPU, GPU, each trigger form, the destroy form), its output lines verbatim from one small CPU run and one small GB10 run, and its exit codes' },
    contract_header_lines: { type: 'array', items: { type: 'string' }, description: 'every line you changed in types.hpp, app_state.hpp, conduction.hpp, plate_panels.hpp, workshop_view.hpp: file:line and the new text' },
    user_texts: { type: 'array', items: { type: 'string' }, description: 'every string a user can see that you added, changed or removed, verbatim, with file:line (command-line help and probe output included)' },
    plan_conflicts: { type: 'array', items: { type: 'string' }, description: 'where a ruling and the code disagree; what you did and why' },
    stale_documents: { type: 'array', items: { type: 'string' }, description: 'documents under docs/ or READMEs that your change makes stale: path, line, what is now untrue (not edited)' },
    stopped: { type: 'string', description: 'none, or the real blocker' },
    not_verified: { type: 'array', items: { type: 'string' } },
  },
  required: ['head', 'commits', 'tree_clean', 'steps', 'probe_usage', 'contract_header_lines', 'user_texts', 'plan_conflicts', 'stale_documents', 'stopped', 'not_verified'],
}

const REVIEW = {
  type: 'object',
  properties: {
    lens: { type: 'string' },
    verdict: { type: 'string', enum: ['ready for the gates', 'ready after fixes', 'not ready'] },
    findings: { type: 'array', items: { type: 'object', properties: {
      severity: { type: 'string', enum: ['blocking', 'should-fix', 'minor'] },
      where: { type: 'string', description: 'file:line (function)' },
      problem: { type: 'string' },
      failure_scenario: { type: 'string', description: 'concrete input, timing or state, and the wrong behaviour it gives: wrong bytes, a crash, a hang, a deadlock, a bar or a text that lies, a Cancel that does not stop, a probe that reports a wrong time' },
      how_checked: { type: 'string', description: 'the reading, or a small standalone program with its output; say "by reading, not run" when so' },
      probe: { type: 'string', description: 'what the fixer must build or run in the folder to confirm it (a mutant plus the test that should catch it, or a command and the output to expect); "none needed" if confirmed' },
      proposed_fix: { type: 'string' },
    }, required: ['severity', 'where', 'problem', 'failure_scenario', 'how_checked', 'probe', 'proposed_fix'] } },
    checked_and_sound: { type: 'array', items: { type: 'string' }, description: 'what you checked and found correct, with how' },
    not_checked: { type: 'array', items: { type: 'string' } },
  },
  required: ['lens', 'verdict', 'findings', 'checked_and_sound', 'not_checked'],
}

const FIXED = {
  type: 'object',
  properties: {
    head: { type: 'string' },
    commits: { type: 'array', items: { type: 'string' } },
    tree_clean: { type: 'string' },
    findings: { type: 'array', items: { type: 'object', properties: {
      finding: { type: 'string' },
      probe_result: { type: 'string', description: 'what the probe printed; confirmed or refuted' },
      action: { type: 'string', enum: ['fixed', 'refuted, no change', 'left for the lead'] },
      detail: { type: 'string' },
    }, required: ['finding', 'probe_result', 'action', 'detail'] } },
    gates: { type: 'array', items: { type: 'string' }, description: 'each gate: command, exit code, verbatim summary lines, log path' },
    probe_usage: { type: 'string', description: 'the cancel probe\'s command lines and output format as they are at your HEAD (say "unchanged" plus the builder\'s text if you did not touch it)' },
    contract_header_lines: { type: 'array', items: { type: 'string' } },
    user_texts: { type: 'array', items: { type: 'string' } },
    stale_documents: { type: 'array', items: { type: 'string' } },
    left_for_lead: { type: 'array', items: { type: 'string' } },
    not_verified: { type: 'array', items: { type: 'string' } },
  },
  required: ['head', 'commits', 'tree_clean', 'findings', 'gates', 'probe_usage', 'contract_header_lines', 'user_texts', 'stale_documents', 'left_for_lead', 'not_verified'],
}

const TIP = (args && args.tip) || 'unknown'
const BASE = (args && args.base) || 'unknown'

const FACTS = `CONTEXT. Cryo Studio is a native C++20 / Vulkan / Dear ImGui desktop app with a voxel conduction solver for cold plates (sources under native/; the web app under src/ is frozen and never touched). The default voxel cell caps were removed, so a user can start runs of tens of millions of cells that take minutes. The owner then asked (2026-12-11, verbatim, typos theirs): "if we can have a PO up window with a real (not placebo) progress bar, plus a button to cancel, it'd be breat". Round 1 of that work is built on the branch agent/e19/run-window (local, not pushed), created at ${BASE}; its tip is ${TIP}. Five builders built plan steps P0 to P6 (a solve monitor in the conduction contract; CPU and GPU reports and a cancel that throws cryo::conduction::SolveCancelled; the worker's plate-auto lane; an ImGui-free window model and its modal; the shell wiring and the removal of the cycling bars); three reviewers read it; a fixer confirmed and fixed eleven findings in four commits (acef11e3..3cb2d607) and left four points for the lead, who has now ruled on them.

READ THESE FIRST:
1. /home/jiachengliu/e19-scratch/runwin/lead-rulings.md, whole: the owner's words, the lead's rulings 1 to 30, "How every builder works" and the notes for round 2. It binds you. Where it departs from the plan, it wins. Rulings 26 to 30 ("Rulings after round 1's review and fix pass") are the newest.
2. /home/jiachengliu/e19-scratch/runwin/plan.md: "Requirements", "Design" sections 2 to 6, and "Texts". The "Scores" section is history; skip it.
3. /home/jiachengliu/e19-scratch/runwin/round1-results.json: a JSON array of the nine reports of round 1 (indices 0 to 4 the builders, 5 to 7 the reviewers, 8 the fixer). Read what bears on your task: at least the fixer's report (index 8) and builder 5's (index 4).

THIS MACHINE. DGX Spark, aarch64, 20 cores, 128 GiB unified memory, NVIDIA GB10 (Vulkan), GCC 13.3, CMake 3.28, Ninja. The same commits are built afterwards on Windows (i9-10900K, TITAN RTX) with GCC 16.1 and -Wall -Wextra -Werror: see the list in "How every builder works" and the plan's "GCC 16.1 precautions". State at ${TIP}, from the fixer: ctest -N lists 335 tests, the whole battery prints "100% tests passed, 0 tests failed out of 306" (29 spirv_current tests are disabled), ctest -L gpu 29 of 29 on the GB10.

RULES THAT HOLD FOR EVERYONE. No push, no pull request, no CI. Nothing under docs/, src/, validation/ or .github/ is edited; a document your work makes stale is listed, not edited. No golden, fixture, pin or .sha256 file is edited, and no engine version is bumped: an uncancelled run stays byte-identical. types.hpp, app_state.hpp and conduction.hpp are not changed. Never run "pkill -f" or any kill by pattern. Never use a bare "git stash". Commit messages end with the line "Claude-Session: https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K".`

phase('Check and build')
const [r1, b] = await parallel([
  () => agent(`${FACTS}

YOU ARE A REVIEWER, and your task is to find what is wrong, not to confirm. Your object is the fixer's four commits, which nobody has read yet: 4d8d9727 (conduction tests), 028086bc (solver thread: a cancelled plate-auto job frees its memory however it ends; tests on the owned backend and the GPU), 1872405c (run window: the shell's decisions moved into the model, every Cancel goes through the tracker, no cycling bar left), 3cb2d607 (a source-scan pin of the single-solve note).

WHERE YOU READ. A builder is editing the working folder /home/jiachengliu/cryo-wt/e19 while you work, so DO NOT read, build or run anything there, and run no git command there. Read only:
- /home/jiachengliu/e19-scratch/runwin/review2/tree-3cb2d607/native : a plain export of the sources at ${TIP};
- /home/jiachengliu/e19-scratch/runwin/review2/fixer-acef11e3..3cb2d607.diff : the fixer's whole diff.
You may write and compile small standalone programs under /home/jiachengliu/e19-scratch/runwin/review2/r1/ against sources of the export that compile alone (for example apps/cryostudio/run_progress.cpp and apps/cryostudio/ui/run_window_model.cpp, which are free of ImGui), and run them. You cannot run ctest.

WHAT TO LOOK FOR, most important first:
(a) 028086bc, the plate-auto lane in apps/cryostudio/solver_thread.cpp. The lane now calls releaseAfterCancel() for any cancelled token before it drops the job, "outside m_", and "goes back to release first" when a cancel lands after its check. Read the whole lane (both try blocks, the catch of SolveCancelled, the catch of std::bad_alloc, the new release-before-drop code, finishPlateTokenLocked, plateJobLive, requestPlateCancel, the destructor). Can the new loop spin or release twice? Is there any interleaving of requestPlateCancel, a second submit with the same or a new token, a coalesced job, setBackendPreference or setInjectedBackend during the job, and the destructor, that publishes a cancelled job's result, drops an uncancelled job's result, releases the retained memory of a backend another job is using, leaves plateJobLive true forever (the window would say "Cancelling…" forever) or turns it false before the release? Is a lock held across releaseAfterCancel or across a backend call? What does the lane do when the cancel arrives after the job's result is complete but before it is published: is dropping it and releasing what the documents promise? Does a bad_alloc inside releaseRetained or during the unwind have a path to std::terminate?
(b) 1872405c, the model in apps/cryostudio/ui/run_window_model.{hpp,cpp} (RunShellInput, RunShellFrame, RunWindowTracker::frame, cancelSent, stopping, blocksDocumentKeys, withdrawCancelNotice) and its use in window_app.cpp (cancelPlateRun, cancelTransientRun, cancelSweepRun, drawRunWindowFrame, the shortcut gate) and ui/transient/transient_panel.cpp. Walk the tracker as a state machine and look for a state in which: the window shows an ENABLED Cancel for a run whose cancel was already sent; the window says "Cancelling…" for a run that has stopped, or forever; a notice "Run cancelled." appears for a run that completed, or is missing for one that was cancelled; the held token outlives its job and blocks the next run's window or keys; a cancel of kind A while kind B is live (a sweep's plate point, a loop, Prepare turning into Plate, a transient started right after a plate run) latches the wrong thing; the 0.5 s opening delay hides a window that should stay. Check that nothing the model or the window shows is driven by a clock (the opening delay and the notice lifetime excepted) and that the bar cannot move backwards within what it names. A standalone program that drives the tracker through such sequences and prints what the view says is the best evidence.
(c) apps/cryostudio/tests/progress_bar_guard.cmake and libs/plate/tests/single_solve_note_pin.cmake: what exactly do they scan and with which pattern? Give one concrete edit that puts a clock-driven or cycling bar back (for example a ProgressBar fed by -ImGui::GetTime(), by a negative constant written differently, or by a sine of the frame count), or that reports the single-solve note from a second call site, and that each scan would NOT catch. Does the scan of the note cover the app's own use in solver_thread.cpp correctly?
(d) 4d8d9727 and the test additions of 028086bc: does each new check fail for the defect it is named for and only for it; is any of them timing-dependent (a sleep as a condition, a wait whose bound can pass on a loaded machine and fail on a quiet one, or the reverse)?
(e) GCC 16.1 with -Wall -Wextra -Werror on Windows: anything in the four commits likely to warn there (maybe-uninitialized on optionals, unused parameters or lambdas captures, sign comparisons, format strings with long long, shadowing, a helper named like a windows.h macro).

Return findings with a concrete failure scenario each. A suspicion you could not make concrete goes to not_checked, not to findings. Set lens to "the fixer's commits".`, { label: 'review:fixer-commits', phase: 'Check and build', schema: REVIEW, model: 'opus', effort: 'high' }),

  () => agent(`${FACTS}

YOU ARE THE BUILDER of two small additions, in /home/jiachengliu/cryo-wt/e19 on branch agent/e19/run-window (check git status --porcelain is empty and git rev-parse HEAD is ${TIP} before you start; if not, stop and say so). You are the only one who edits, builds or runs ctest in that folder now. One commit per task, in this order.

TASK A, lead ruling 26: Delete and Backspace in the Workshop view must not change the document while a run is tracked.
- native/apps/cryostudio/ui/workshop/workshop_view.hpp: WorkshopViewDeps gains "bool documentKeysBlocked{false};" with a one-line comment. The lead approves this header change; nothing else in that header changes.
- workshop_view.cpp: the Delete/Backspace handling (near the keyboard block the third reviewer named, around lines 651-668 before this change) is skipped while deps.documentKeysBlocked is true. Nothing else in the view changes.
- window_app.cpp: where the shell builds WorkshopViewDeps, feed the field from the SAME value that gates Ctrl+N/O/Z/Y (the tracker's blocksDocumentKeys for the live kind, as the fixer wired it). Do not compute it a second way.
- A test that fails when the gate is removed. First look for an existing test that compiles the Workshop view or drives its key handling headlessly (the headless ImGui pattern of cryostudio::window_view_transition and cryostudio::run_window); if the key handling can be reached that way at reasonable cost, test the behaviour (Delete with the flag set leaves the selection and the document key unchanged; with the flag clear it deletes). If not, add a source-scan test in the pattern of apps/cryostudio/tests/progress_bar_guard.cmake that pins the gate at the key handling and the feed in window_app.cpp, and say in your report that it is a text pin. Mutants: the gate removed in workshop_view.cpp; the feed in window_app.cpp replaced by false.

TASK B, lead ruling 30: the headless cancel probe of the plate command line. Read ruling 30 whole; it is the specification (option name, triggers, the ",destroy" suffix, output lines, exit codes, the three ctests). Points the ruling leaves to you, decide them from the code and report what you chose:
- Where the option is parsed (apps/cryostudio/cli_options.{hpp,cpp}; look at how --plate-async is declared, listed and dispatched in headless_dispatch.cpp) and where the mode runs: in apps/cryostudio/plate_e2e_cli.cpp, after the input is prepared exactly as --run-plate prepares it (design file, --plate-use-sample, the memory admission, the CoolProp preparation when the design needs it) and BEFORE the synchronous solve, which this mode skips. A run that is refused before a job exists (no mesh, the memory refusal, a blocker) prints the existing refusal line and exits 1, as --run-plate does.
- The worker's OWN backend: construct the SolverThread the way the window app does and choose the engine with the worker's preference setter (and the device choice of --plate-device, the way the app passes it), NOT with setInjectedBackend. The existing --plate-async path injects the synchronous side's backend; this mode has no synchronous side. Thread count as --cpu-threads gives it.
- The job must be TOKENED (an untokened job never stops on a cancel): use the token the prepared run carries (plateRun->token) or mint one the way the app does; say which.
- The fraction is ProgressSnapshot::solve->fraction of the snapshot whose token is the job's. Poll about once per millisecond with std::this_thread::sleep_for; take times from std::chrono::steady_clock, in milliseconds from the submit, printed with one decimal. Check what cryostudio::determinism_guard and the other guards forbid in apps/ before you write; wall time appears only in this mode's output.
- How the mode knows that a GPU run fell back to the CPU or has no device (exit 125): from what the worker already publishes about its engine (find it; do not add a new worker interface unless nothing exists, and if you must, keep it to one const accessor and report it).
- After the stop: assert nothing was published (takePlateAutoResult() empty); print "published=0". With ",destroy": measure only the time the destructor takes and print "plate-probe: destructor returned after X ms".
- Flush stdout after every line (the Windows session reads the output while a long run is going).
- Existing behaviour: with the option absent, every command line keeps its bytes and exit codes; --plate-cancel-probe without --run-plate, or together with --plate-async or --dump-plate-json, is a usage error (exit 2 or whatever this command line uses for bad usage; follow the existing pattern).
- Help text: if the command line prints a list of options, add one line for this option in the same style; if a test or a document pins that list, report it (a document is listed as stale, not edited).
- ctests, registered next to cryostudio::plate_e2e_ui and gpu::plate_async_gpu in apps/cryostudio/CMakeLists.txt, following their pattern for fixtures and for running a copy of a design with a changed voxel size (look how cryostudio::plate_repeat_large or the transient fallback tests build their design copies in a .cmake script): cryostudio::plate_cancel_probe (CPU; a design that solves in two to five seconds on this machine, for example native/tests/fixtures/plate-e14-die-region.design.json with --plate-use-sample at a voxel size you choose; trigger fraction:0.3; passes on exit 0 and a line matching "plate-probe: stopped after"), gpu::plate_cancel_probe (the same with --plate-backend gpu; labels gpu;app; SKIP_RETURN_CODE 125; pick a size whose GPU solve has several chunks), and cryostudio::plate_cancel_probe_no_trigger (trigger fraction:2: the job finishes, the probe exits 1; WILL_FAIL or a script that expects exit 1 and the line that says the job finished before the trigger). No test asserts a time.
- Mutants: the probe does not call requestPlateCancel (the cancel test must fail: the job finishes); the probe takes the stop from the first poll after the request instead of from plateJobLive turning false (find or add a check that tells the two apart, for example that no solve report with a higher iteration follows the "stopped" line in the worker's snapshot, or that takePlateAutoResult stays empty for a further interval; say what you did); the no-trigger case exits 0; the GPU fallback case exits 0 instead of 125 (force the fallback with CRYO_HOST_MEMORY_BYTES the way gpu::plate_gpu_fallback_skip does, as a one-off run, and report what the probe printed; add it as a test only if it is cheap and deterministic).
- Evidence at small size only (the lead measures at 20 and 40 million cells himself; you run nothing above 5 million cells): on a design of about 1.8 million cells (plate.voxelSize 0.00025 on that fixture; a copy exists at /home/jiachengliu/e19-scratch/runwin/shots/plate-e14-die-region-v250um.design.json), run the probe on the CPU with fraction:0.1, fraction:0.5, fraction:0.9, note:<the text of a preparation note you see in a first run>, and fraction:0.5,destroy; and on the GB10 with fraction:0.5. Put the full outputs under /home/jiachengliu/e19-scratch/runwin/logs/ and the command lines and the key lines into probe_usage.

GATES, each logged under /home/jiachengliu/e19-scratch/runwin/logs/ with a name starting "c1-" (never reuse a log name), with the commit, git status --porcelain and the exit code: after each task the tests it names; at the end, on your final HEAD: ninja -C native/build/dev-linux-gcc -j 8, then the whole battery (ctest --test-dir native/build/dev-linux-gcc -j 6 --output-on-failure), ctest --test-dir native/build/dev-linux-gcc -L gpu, the mingw cross build (cd native && cmake --preset check-mingw-cross && cmake --build --preset check-mingw-cross -j 8; 0 new warnings), and git diff --stat ${BASE}..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation docs src .github native/libs/core/include/cryo/types.hpp native/libs/app/include/cryo/app/app_state.hpp (must print nothing). Before you restore a mutant with git checkout, stage your real edit with git add (ruling 24). If a gate fails twice for a reason you cannot fix inside your task, stop and report both attempts.

Return the report. In "stopped" write "none" unless a real blocker remains.`, { label: 'build:P6b', phase: 'Check and build', schema: STAGE, model: 'opus', effort: 'high' }),
])

if (!b) return { stage: 'build failed', build: null, reviews: [r1].filter(Boolean), fixed: null }

phase('Review the probe')
const r2 = await agent(`${FACTS}

YOU ARE A REVIEWER, and your task is to find what is wrong, not to confirm. A builder has just added two things on top of ${TIP} in /home/jiachengliu/cryo-wt/e19 (git log ${TIP}..HEAD): the Workshop key gate of lead ruling 26 and the headless cancel probe of lead ruling 30 (--plate-cancel-probe). Its report is below. READ-ONLY in that folder: do not edit, build or run ctest there, and run no git command that writes. You may copy built binaries from native/build/dev-linux-gcc to /home/jiachengliu/e19-scratch/runwin/review2/r2/ and run the COPIES there (nothing above 5 million cells, at most two runs at a time), and compile small standalone programs there.

WHAT TO LOOK FOR, most important first:
(a) Does the probe measure what it says? The lead will quote its "stopped after X ms" as the time from a click on Cancel to the stop, on both machines. From which instant to which instant is X taken; can the poll interval, the sleep, the print or the flush inflate or deflate it, and by how much; is the stop really the worker having dropped the job (plateJobLive false) and not the first poll after the request; with ",destroy", does the measured span contain anything besides the destructor? Does "fraction:<f>" fire on the solve fraction of the job's own snapshot (token-matched), and "note:<text>" on the note? Run it on copies at about 1.8 million cells on the CPU and on the GB10 with several triggers and compare its lines with what you expect from the solve (iteration counts, the note order). Is "published=0" really checked?
(b) Exit codes and honesty of failure: find an input for which the probe exits 0 although the run was not stopped by the cancel (it finished by itself, it was refused, it never started, the GPU fell back to the CPU, the device was missing, the trigger text was malformed, the wait timed out). Try malformed triggers ("fraction:", "fraction:abc", "ms:-1", "note:", ",destroy" alone).
(c) Existing behaviour: with the option absent, is every command-line path byte-identical and with the same exit codes (option parsing order, headless_dispatch's conditions, the help text, the usage errors)? Run two existing forms on a copy before-and-after is not possible for you; instead read the diff for any line that executes when the option is absent. Does the probe mode skip the synchronous solve and still prepare the input exactly as --run-plate does (the memory admission included: try a design past the budget with CRYO_HOST_MEMORY_BYTES set low and report what the probe prints)?
(d) Does it use the worker's own backend (nothing injected), and the engine the options ask for? On the GB10, does the output or the worker's engine line show the GPU ran?
(e) The three ctests: can each pass when the feature is broken, or fail on a slow or loaded machine (a design so small that the solve ends before fraction 0.3 is seen by a 1 ms poll; a GPU solve with one chunk; a time bound)? What is each test's wall time?
(f) The Workshop gate: is the flag fed from the same value as the shortcut gate; is every document-changing key in that view covered (read the whole keyboard block and any other IsKeyPressed in ui/workshop); does the test fail when the gate is removed?
(g) GCC 16.1 with -Wall -Wextra -Werror on Windows, and Windows itself: format strings (long long, size_t, int64_t), std::chrono types, anything POSIX-only, unused variables in a branch, maybe-uninitialized optionals, a name that collides with a windows.h macro.

THE BUILDER'S REPORT: ${JSON.stringify(b)}

Return findings with a concrete failure scenario each. Set lens to "the Workshop gate and the cancel probe".`, { label: 'review:P6b', phase: 'Review the probe', schema: REVIEW, model: 'opus', effort: 'high' })

const reviews = [r1, r2].filter(Boolean)
const findings = reviews.flatMap(r => r.findings.map(f => ({ lens: r.lens, ...f })))
log(`findings: ${findings.length} (${findings.filter(f => f.severity !== 'minor').length} above minor); reviewers returned: ${reviews.length} of 2`)
if (findings.length === 0) return { stage: 'complete, nothing to fix', build: b, reviews, fixed: null }

phase('Fix')
const fixed = await agent(`${FACTS}

YOU ARE THE FIXER, in /home/jiachengliu/cryo-wt/e19 on branch agent/e19/run-window (you are the only one who edits, builds or runs ctest there now; check git status --porcelain is empty first). Two reviewers read the newest work: one the first fixer's four commits (acef11e3..3cb2d607), one the builder's two additions on top (the Workshop key gate, lead ruling 26, and the headless cancel probe --plate-cancel-probe, lead ruling 30). Their findings are below, with the builder's report.

For each finding, in order of severity: run its probe in the folder (a mutant and the test that should catch it, or the command it names) and say what it printed. If it is real, fix it with a test that fails without the fix (stage your real edit with git add before you restore a mutant with git checkout); if the probe refutes it, say so and change nothing; if the fix needs a decision that is not yours (a user-visible text, a change of a contract header, a behaviour the rulings do not cover, a change of what an uncancelled run does), leave it for the lead with the options. Keep fixes small and inside the scope of the finding. Group related fixes into a few commits; each commit message says what and why and ends with the Claude-Session line.

Then the gates on your final HEAD, each logged under /home/jiachengliu/e19-scratch/runwin/logs/ with a name starting "c2-" (never reuse a log name), with the commit, git status --porcelain and the exit code: ninja -C native/build/dev-linux-gcc -j 8; the whole battery (ctest --test-dir native/build/dev-linux-gcc -j 6 --output-on-failure); ctest --test-dir native/build/dev-linux-gcc -L gpu; the mingw cross build (cd native && cmake --preset check-mingw-cross && cmake --build --preset check-mingw-cross -j 8; no new warnings); git diff --stat ${BASE}..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation docs src .github native/libs/core/include/cryo/types.hpp native/libs/app/include/cryo/app/app_state.hpp (must print nothing). If a gate fails twice for a reason you cannot fix, stop and report both attempts. Run nothing above 5 million cells.

THE BUILDER'S REPORT: ${JSON.stringify(b)}

THE FINDINGS: ${JSON.stringify(findings)}`, { label: 'fix', phase: 'Fix', schema: FIXED, model: 'opus', effort: 'high' })
return { stage: 'complete', build: b, reviews, fixed }