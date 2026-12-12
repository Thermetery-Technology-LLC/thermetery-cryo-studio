export const meta = {
  name: 'e19-run-window-round2-close',
  description: 'Close round 2 of the run window: drop a finished solve from the window between solves, keep "Done" off a running coupled or loop run, trace a run started while another is stopping (lead rulings 49, 50, 53); review; fix. No push.',
  phases: [
    { title: 'Build', detail: 'one Opus builder in the E19 folder', model: 'opus' },
    { title: 'Review', detail: 'one Opus reviewer, read-only', model: 'opus' },
    { title: 'Fix', detail: 'one Opus agent, only if the review finds something', model: 'opus' },
  ],
}

const STAGE = {
  type: 'object',
  properties: {
    head: { type: 'string', description: 'full SHA of HEAD at the end' },
    commits: { type: 'array', items: { type: 'string' }, description: 'full SHA and subject of each commit you made, oldest first' },
    tree_clean: { type: 'string' },
    steps: { type: 'array', items: { type: 'object', properties: {
      step: { type: 'string' },
      status: { type: 'string', enum: ['done', 'done with a deviation', 'stopped'] },
      named_tests: { type: 'string', description: 'the ctest -R command and its verbatim pass or fail lines' },
      mutants: { type: 'array', items: { type: 'string' }, description: 'one line per mutant: the edit, the test, the failing line it produced; or SURVIVED with what you then changed' },
      deviation_or_stop: { type: 'string' },
    }, required: ['step', 'status', 'named_tests', 'mutants', 'deviation_or_stop'] } },
    trace: { type: 'string', description: 'ruling 53: can a run start while another is stopping; by which path; what the tracker, the window and the status bar then say; what you changed or why nothing needs to change' },
    gates: { type: 'array', items: { type: 'string' }, description: 'each gate: command, exit code, verbatim summary lines, log path' },
    public_header_lines: { type: 'array', items: { type: 'string' }, description: 'every line you changed in a public or shared header: file:line and the new text' },
    user_texts: { type: 'array', items: { type: 'string' }, description: 'every string a user can see that you added, changed or removed, with file:line; and every probe output line that changed for any mode' },
    stale_documents: { type: 'array', items: { type: 'string' } },
    stopped: { type: 'string', description: 'none, or the real blocker' },
    not_verified: { type: 'array', items: { type: 'string' } },
  },
  required: ['head', 'commits', 'tree_clean', 'steps', 'trace', 'gates', 'public_header_lines', 'user_texts', 'stale_documents', 'stopped', 'not_verified'],
}

const REVIEW = {
  type: 'object',
  properties: {
    verdict: { type: 'string', enum: ['ready for the gates', 'ready after fixes', 'not ready'] },
    findings: { type: 'array', items: { type: 'object', properties: {
      severity: { type: 'string', enum: ['blocking', 'should-fix', 'minor'] },
      where: { type: 'string' },
      problem: { type: 'string' },
      failure_scenario: { type: 'string' },
      how_checked: { type: 'string' },
      probe: { type: 'string', description: 'what the fixer must build or run to confirm it; "none needed" if confirmed' },
      proposed_fix: { type: 'string' },
    }, required: ['severity', 'where', 'problem', 'failure_scenario', 'how_checked', 'probe', 'proposed_fix'] } },
    checked_and_sound: { type: 'array', items: { type: 'string' } },
    not_checked: { type: 'array', items: { type: 'string' } },
  },
  required: ['verdict', 'findings', 'checked_and_sound', 'not_checked'],
}

const FIXED = {
  type: 'object',
  properties: {
    head: { type: 'string' },
    commits: { type: 'array', items: { type: 'string' } },
    tree_clean: { type: 'string' },
    findings: { type: 'array', items: { type: 'object', properties: {
      finding: { type: 'string' },
      probe_result: { type: 'string' },
      action: { type: 'string', enum: ['fixed', 'refuted, no change', 'left for the lead'] },
      detail: { type: 'string' },
    }, required: ['finding', 'probe_result', 'action', 'detail'] } },
    gates: { type: 'array', items: { type: 'string' } },
    user_texts: { type: 'array', items: { type: 'string' } },
    left_for_lead: { type: 'array', items: { type: 'string' } },
    not_verified: { type: 'array', items: { type: 'string' } },
  },
  required: ['head', 'commits', 'tree_clean', 'findings', 'gates', 'user_texts', 'left_for_lead', 'not_verified'],
}

const TIP = (args && args.tip) || 'unknown'
const BASE = (args && args.base) || 'unknown'
const opts = (label, ph, schema) => ({ label, phase: ph, schema, model: 'opus', effort: 'high' })

const FACTS = `CONTEXT. Cryo Studio is a native C++20 / Vulkan / Dear ImGui desktop app with a voxel conduction solver for cold plates (sources under native/; the web app under src/ is frozen and never touched). The owner asked (2026-12-11, verbatim, typos theirs): "if we can have a PO up window with a real (not placebo) progress bar, plus a button to cancel, it'd be breat". That work is on the branch agent/e19/run-window: round 1 (pushed at b118f4b1) and round 2 (local, 14 commits more, tip ${TIP}): a solve monitor in the conduction contract, measured progress, a cancel that throws cryo::conduction::SolveCancelled and reaches inside plate, coupled, loop and transient solves and inside grid preparation, a modal run window driven by an ImGui-free model, a headless cancel probe (--plate-cancel-probe) with plate, loop, coupled and transient modes.

READ THESE FIRST:
1. /home/jiachengliu/e19-scratch/runwin/lead-rulings.md, whole (about 500 lines): the owner's words and the lead's rulings 1 to 53. The last section, "Rulings after round 2's review and fix pass" (48 to 53), is your specification. It binds you. Where it departs from the plan, it wins.
2. /home/jiachengliu/e19-scratch/runwin/plan.md: "Requirements", "Design" section 3 (what the worker publishes) and sections 4 to 6 (the window model), the behaviour table and "Texts".
3. /home/jiachengliu/e19-scratch/runwin/round2-results.json: a JSON array of round 2's nine reports (indices 0 to 4 the builders P10, P7, P8, P9, UI; 5 to 7 the reviewers; 8 the fixer). Read at least the UI reviewer's finding about the finished solve's bar (index 6, the first finding, with its standalone model driver under /home/jiachengliu/e19-scratch/runwin/review3/) and the fixer's left_for_lead.

THIS MACHINE. DGX Spark, aarch64, 20 cores, NVIDIA GB10, GCC 13.3. The same commits are built afterwards on Windows with GCC 16.1 and -Wall -Wextra -Werror ("How every builder works" in the rulings and the plan's "GCC 16.1 precautions"). State at ${TIP}: ctest -N lists 350 tests; the whole battery prints "100% tests passed, 0 tests failed out of 321"; ctest -L gpu 34 of 34 on the GB10.

RULES THAT HOLD FOR EVERYONE. No push, no pull request, no CI. Nothing under docs/, src/, validation/ or .github/ is edited. No golden, fixture, pin or .sha256 file is edited and no engine version is bumped: an uncancelled run stays byte-identical. types.hpp, app_state.hpp and conduction.hpp are not changed. Solver knowledge never goes into a UI file. The probe's plate-mode lines and exit codes stay exactly as they are (the Windows session is using them). Never run "pkill -f" or any kill by pattern. Never use a bare "git stash". Run nothing above 5 million cells. Commit messages say what and why in plain words and end with the line "Claude-Session: https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K".`

const GATES = (prefix) => `GATES on your final HEAD, each logged under /home/jiachengliu/e19-scratch/runwin/logs/ with a name starting "${prefix}" (never reuse a log name), each log carrying the commit, git status --porcelain and the exit code: ninja -C native/build/dev-linux-gcc -j 8; the whole battery (ctest --test-dir native/build/dev-linux-gcc -j 6 --output-on-failure); ctest --test-dir native/build/dev-linux-gcc -L gpu; the mingw cross build (cd native && cmake --preset check-mingw-cross && cmake --build --preset check-mingw-cross -j 8; no new warnings beyond the 6 known -Wstringop-overflow ones of primitives.cpp); git diff --stat ${BASE}..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation docs src .github native/libs/core/include/cryo/types.hpp native/libs/app/include/cryo/app/app_state.hpp (must print nothing); and the two identity dumps: cryostudio --open /home/jiachengliu/e19-scratch/probe-0p25mm-nokeys.design.json --plate-use-sample --run-plate --cpu-threads 0 --dump-plate-json <out> must have sha256 5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3, and cryostudio --open /home/jiachengliu/e19-scratch/w3c/probe-0p175mm.design.json --plate-use-sample --run-plate --plate-backend gpu --cpu-threads 0 --dump-plate-json <out> must have sha256 c21d2fe84a9bb3a2f279731f4453f2ff9db17994834e47ef5b099c3830112455. If a gate fails twice for a reason you cannot fix inside your task, stop and report both attempts.`

phase('Build')
const b = await agent(`${FACTS}

YOU ARE THE BUILDER, in /home/jiachengliu/cryo-wt/e19 on branch agent/e19/run-window. You are the only one who edits, builds or runs ctest in that folder now. Before you start: git status --porcelain must print nothing and git rev-parse HEAD must be ${TIP}; if not, stop and say so. Small commits, one per ruling. Every behaviour gets a test that fails without it; show it with mutants (stage your real edit with git add before you restore a mutant with git checkout: ruling 24).

TASK 1, lead ruling 49 (read it whole): a finished solve's bar and detail line do not stay on screen under the next stage. Where: apps/cryostudio/solver_thread.cpp, the function that publishes a note into the progress snapshot (round 1's plan section 3: "publishProgress keeps solve when the token is unchanged") and the lanes that call it; tests in cryostudio::solver_thread; a model-level check in cryostudio::run_window_model that a snapshot without a solve shows the stage alone (it may exist already; then name it). Check every lane that publishes solve progress (plate-auto with a single solve, plate-auto closures and solve-for, coupled, loop, transient, a sweep's plate point) and say for each what the snapshot holds right after a note change. Watch these: a note re-published with the same text must not drop the solve; a single solve keeps its solve through "post-processing" and "done"; the transient lane's step notes ("T = 0.25 s") and its bar "step k of N" (which does not come from the solve) are untouched; the probe reads the same snapshot, so run every probe ctest and compare the plate-mode output of one small CPU run before and after (it must be the same lines; if a "solve=" line could now be missing for a multi-solve mode, say which and why that is right).

TASK 2, lead ruling 50 (read it whole): a coupled or loop run does not say "Done" while it is still going. Name the literal (kDoneProgressNote next to kSingleSolveProgressNote in the plate library's public header), use it at the engine's emit sites in libs/plate and libs/coupled without changing an emitted byte, and make the coupled and the loop lane skip publishing that note. Tests in cryostudio::solver_thread (a coupled job with several probes and a loop job: the snapshot's note is never the done note while the job is live; an uncancelled result is unchanged). Then check what plate::single_solve_note_pin and any other source scan say about the new constant. Report, do not change, whether a closure run (bath, flooded, E1, single-phase, supercritical, TEC) on the plate-auto lane publishes "done" between its solves.

TASK 3, lead ruling 53: trace whether a plate, loop or transient run can be started, by a key, a menu shortcut, a command the modal does not block, a sweep, or the recovery prompt, while a cancelled job of another or the same kind is still stopping (the window says "Cancelling…"), and what RunWindowTracker, the window and the status bar then say. Read window_app.cpp's run entry points (every call of the run starters and what gates them), the engine coordinator's tokens, and drive the model with a standalone program (the UI reviewer's driver under /home/jiachengliu/e19-scratch/runwin/review3/ui/model/ is a starting point; build yours under /home/jiachengliu/e19-scratch/runwin/review4/). If a run can start and something shown is then untrue, fix it in the ImGui-free model with a test; if it cannot start, give the gate that prevents it, file:line. Put the result into "trace".

${GATES('r2c-')}

Return the report. In "stopped" write "none" unless a real blocker remains.`, opts('build:close', 'Build', STAGE))

if (!b) return { stage: 'build failed', build: null, review: null, fixed: null }

phase('Review')
const r = await agent(`${FACTS}

YOU ARE A REVIEWER, and your task is to find what is wrong, not to confirm. A builder has just made the changes of lead rulings 49, 50 and 53 on top of ${TIP} in /home/jiachengliu/cryo-wt/e19 (git log ${TIP}..HEAD). Its report is below. READ-ONLY in that folder: do not edit, build or run ctest there, and run no git command that writes. You may copy built binaries from native/build/dev-linux-gcc to /home/jiachengliu/e19-scratch/runwin/review4/r/ and run the COPIES (nothing above 5 million cells, at most two at a time), and compile small standalone programs there.

Look for, most important first:
(a) Ruling 49: a state in which the window now shows LESS than is true or something untrue: the bar or detail line of a solve that is still running disappears (a note published during a solve, by the engine or by another lane under the same token; a note change racing a report on another thread: which lock orders the two?); a single solve loses its bar; the solve of the previous stage still shows; a dropped solve comes back from a stale report; the transient bar "step k of N" or the sweep bar changes; the probe's fraction trigger, its "went-on" check or its solve lines break for any mode (run the probe modes on copies: plate CPU and GB10, loop, coupled solve-for, transient, and compare the plate mode with /home/jiachengliu/e19-scratch/runwin/logs/c2-c-probe-repro-1.log line for line apart from times).
(b) Ruling 50: is any emitted byte changed (notes that go into a dump, a log line a test pins, the probe's plate-mode "note=" lines); can the filter hide a note that is not the engine's done note; does a coupled or loop job's window ever show nothing or a stale stage because the done note was the only one; is the constant used at every emit site or is a literal left that the lanes would not match.
(c) Ruling 53's trace: is the builder's conclusion right? Try to find a path it missed (keyboard shortcuts while the modal is open, the top bar's buttons, a sweep advancing to its next point while the previous plate point is stopping, the app's startup demo flags, crash recovery).
(d) The tests: does each fail for the defect it is named for and only for it; is any timing-dependent?
(e) GCC 16.1 with -Wall -Wextra -Werror on Windows for the changed lines.

THE BUILDER'S REPORT: ${JSON.stringify(b)}

Return findings with a concrete failure scenario each; a suspicion you could not make concrete goes to not_checked.`, opts('review:close', 'Review', REVIEW))

if (!r || r.findings.length === 0) return { stage: r ? 'complete, nothing to fix' : 'review failed', build: b, review: r, fixed: null }
log(`findings: ${r.findings.length} (${r.findings.filter(f => f.severity !== 'minor').length} above minor)`)

phase('Fix')
const fixed = await agent(`${FACTS}

YOU ARE THE FIXER, in /home/jiachengliu/cryo-wt/e19 on branch agent/e19/run-window (you are the only one who edits, builds or runs ctest there now; check git status --porcelain is empty first). A reviewer read the builder's changes for lead rulings 49, 50 and 53 (git log ${TIP}..HEAD). For each finding, in order of severity: run its probe and say what it printed. If it is real, fix it with a test that fails without the fix (stage your real edit with git add before you restore a mutant with git checkout); if the probe refutes it, say so and change nothing; if the fix needs a decision that is not yours (a new user-visible text, a public header beyond what rulings 49 and 50 name, a behaviour the rulings do not cover, a changed byte of an uncancelled run or of the probe's plate-mode output), leave it for the lead with the options. Keep fixes small. Each commit message says what and why and ends with the Claude-Session line.

${GATES('r2cf-')}

THE BUILDER'S REPORT: ${JSON.stringify(b)}

THE FINDINGS: ${JSON.stringify(r.findings)}`, opts('fix:close', 'Fix', FIXED))
return { stage: 'complete', build: b, review: r, fixed }