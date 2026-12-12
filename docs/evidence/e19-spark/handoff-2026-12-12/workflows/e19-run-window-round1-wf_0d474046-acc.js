export const meta = {
  name: 'e19-run-window-round1',
  description: 'Build round 1 of the run window (real progress and a Cancel that stops a solve): plan steps P0 to P6 on agent/e19/run-window, review from three sides, confirm and apply the findings. No push.',
  phases: [
    { title: 'Build P0+P3', detail: 'conduction contract plumbing; the pure fraction and the single-solve note', model: 'sonnet' },
    { title: 'Build P1+P2', detail: 'CPU PCG reports and cancel; GPU chunk reports and cancel (GPU gates)', model: 'opus' },
    { title: 'Build P4', detail: 'the worker: plate-auto lane, snapshot, stop acknowledgement, destructor', model: 'opus' },
    { title: 'Build P5', detail: 'run window model and ImGui adapter with headless tests', model: 'sonnet' },
    { title: 'Build P6', detail: 'shell wiring, placebo bars removed, closing gates', model: 'opus' },
    { title: 'Review', detail: 'three Opus reviewers, read-only: engine and determinism; worker and threads; window and honesty of the progress', model: 'opus' },
    { title: 'Fix', detail: 'one Opus agent confirms each finding, fixes it with a test, re-runs the gates', model: 'opus' },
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
      cross_build: { type: 'string', description: 'command, exit code, warnings; or "not required for this step"' },
      mutants: { type: 'array', items: { type: 'string' }, description: 'one line per mutant: the edit, the test, the failing line it produced; or SURVIVED with what you then changed' },
      deviation_or_stop: { type: 'string' },
    }, required: ['step', 'status', 'named_tests', 'battery', 'cross_build', 'mutants', 'deviation_or_stop'] } },
    contract_header_lines: { type: 'array', items: { type: 'string' }, description: 'every line you changed in types.hpp, app_state.hpp, conduction.hpp, plate_panels.hpp: file:line and the new text' },
    user_texts: { type: 'array', items: { type: 'string' }, description: 'every string a user can see that you added, changed or removed, verbatim, with file:line' },
    plan_conflicts: { type: 'array', items: { type: 'string' }, description: 'where the plan or a ruling and the code disagree; what you did and why' },
    stale_documents: { type: 'array', items: { type: 'string' }, description: 'documents under docs/ or READMEs that your change makes stale: path, line, what is now untrue (not edited)' },
    stopped: { type: 'string', description: 'none, or: the step whose stop means the NEXT builder cannot start, and why, with both attempts if it failed twice' },
    not_verified: { type: 'array', items: { type: 'string' } },
    notes_for_next_builder: { type: 'array', items: { type: 'string' }, description: 'exact names and signatures you introduced, where things live, what differed from the plan' },
  },
  required: ['head', 'commits', 'tree_clean', 'steps', 'contract_header_lines', 'user_texts', 'plan_conflicts', 'stale_documents', 'stopped', 'not_verified', 'notes_for_next_builder'],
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
      failure_scenario: { type: 'string', description: 'concrete input, timing or state, and the wrong behaviour it gives: wrong bytes, a crash, a hang, a bar that lies, a Cancel that does not stop, a wrong text' },
      how_checked: { type: 'string', description: 'the reading, or a small standalone program or a run of a binary copy outside the folder, with its output; say "by reading, not run" when so' },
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
    contract_header_lines: { type: 'array', items: { type: 'string' } },
    user_texts: { type: 'array', items: { type: 'string' } },
    stale_documents: { type: 'array', items: { type: 'string' } },
    left_for_lead: { type: 'array', items: { type: 'string' } },
    not_verified: { type: 'array', items: { type: 'string' } },
  },
  required: ['head', 'commits', 'tree_clean', 'findings', 'gates', 'contract_header_lines', 'user_texts', 'stale_documents', 'left_for_lead', 'not_verified'],
}

const BASE = (args && args.base) || 'unknown'

const FACTS = `CONTEXT. Cryo Studio is a native C++20 / Vulkan / Dear ImGui desktop app with a voxel conduction solver for cold plates (sources under native/; the web app under src/ is frozen and never touched). The default voxel cell caps have just been removed, so a user can start runs of tens of millions of cells that take minutes to an hour. The owner then asked (2026-12-11, verbatim, typos theirs): "if we can have a PO up window with a real (not placebo) progress bar, plus a button to cancel, it'd be breat". Today a steady plate solve cannot be stopped once it runs, and its bar is a cycling animation whenever no fixed stage mark is published. A design workflow (four readers, three designers, one judge) wrote a build plan; the lead of this session ruled on it; two more readers made a throw-safety inventory.

READ THESE FIRST, IN THIS ORDER:
1. /home/jiachengliu/e19-scratch/runwin/lead-rulings.md, whole: the owner's words, the lead's rulings 1 to 21, "How every builder works" and the notes for round 2. It binds you. Where it departs from the plan, it wins.
2. /home/jiachengliu/e19-scratch/runwin/plan.md: the plan. Read "Requirements", "Design" (sections 1 to 8), "Decisions" and "Contract headers" whole, then the steps that are yours, then "Texts", "Gates", "Rule conflicts" and "Risks". The "Scores" section at the top is history; skip it.
3. /home/jiachengliu/e19-scratch/runwin/throw-safety.json: in both entries, the advice_for_builders lines that name your step, and the throw_sites and surviving_state entries they point to.
Sources when you need a fact behind the plan: /home/jiachengliu/e19-scratch/runwin/maps.json (four code maps with file:line) and designs.json.

WHERE YOU WORK. /home/jiachengliu/cryo-wt/e19, branch agent/e19/run-window, created at ${BASE} (the gated tip of the no-cap branch). On that commit: ctest -N "Total Tests: 326", whole battery "100% tests passed, 0 tests failed out of 297" (29 spirv_current tests are disabled), ctest -L gpu 27 of 27 on the GB10, mingw cross build 973 of 973 targets with the 6 known -Wstringop-overflow warnings. The plan's line numbers were read a few commits earlier: go by the function name and check each line against the tree. This round is P0 to P6 only: P7, P8 and P9 are not built now.

THIS MACHINE. DGX Spark, aarch64, 20 cores, 128 GiB unified memory, NVIDIA GB10 (Vulkan), GCC 13.3, CMake 3.28, Ninja. The same commits are built afterwards on Windows (i9-10900K, TITAN RTX) with GCC 16.1 and -Wall -Wextra -Werror: see the list in "How every builder works" and the plan's "GCC 16.1 precautions".

REPORTING. status 'stopped' in a step and a text in the top-level field "stopped" are for a real blocker that the next builder cannot work past. A sub-check that cannot pass as written, while the rest of the step is built and the battery is green, is 'done with a deviation' with both sides in deviation_or_stop and in plan_conflicts, and "stopped" stays "none".`

const prev = (xs) => xs.length ? `\n\nREPORTS OF THE BUILDERS BEFORE YOU (their commits are on the branch; trust the tree over a report where they differ):\n${JSON.stringify(xs)}` : ''
const isStopped = (s) => !s || (s.stopped && !s.stopped.trim().toLowerCase().startsWith('none'))

const reports = []

phase('Build P0+P3')
const b1 = await agent(`${FACTS}

YOU ARE BUILDER 1. Build plan steps P0 and P3, in that order, one commit per step:
- P0: the conduction contract plumbing with no behaviour change: SolveIteration, SolveMonitor, SolveCancelled and the defaulted virtual setSolveMonitor in native/libs/conduction/include/cryo/conduction.hpp exactly as the plan's "Contract headers" section writes them; the forwarding override in DefaultThreadsBackend (solve.cpp); the first cases of the new test cpu::conduction_monitor. Nothing calls the monitor yet. Before you write a word into a file under native/libs/conduction, read the source of cpu::conduction_grep_guard and list what it forbids (the plan says: no "time(" or "rand(" substring anywhere in new conduction text, comments included; check that yourself).
- P3: the pure fraction and tracker in the new native/apps/cryostudio/run_progress.{hpp,cpp} with its test cryostudio::run_progress; kSingleSolveProgressNote in native/libs/plate/include/cryo/plate/simulate.hpp with the doc line of lead ruling 21 (not the plan's wording), used at the plain Uniform branch of simulatePlateForward (same characters as today, so no result byte changes); the new test plate::single_solve_note with its counting backend. For the fixtures of that test (E0 sample, bath natural convection, flooded pool, TEC E0, solve-for affine and bisection) find existing designs or rigs in native/libs/plate/tests and native/tests/fixtures; a fixture that needs CoolProp follows the existing CoolProp gating of the plate tests. run_progress.cpp is app code, not a UI file: it may include the conduction contract header; it must not include ImGui.
Do the mutation evidence of each step as the rulings say. Run the mingw cross build after P0 and at the end.

Return the report. notes_for_next_builder must give the exact names, signatures, file paths and test names you introduced.`, { label: 'build:P0+P3', phase: 'Build P0+P3', schema: STAGE, model: 'sonnet', effort: 'high' })
if (isStopped(b1)) return { stage: 'P0+P3', reports: [b1], reviews: [], fixed: null }
reports.push({ builder: 1, steps: 'P0, P3', report: b1 })

const LATER = `\n\nLEAD NOTE, ADDED AFTER BUILDER 1. The rulings file now also holds rulings 22 to 24 ("Rulings after builder 1"); they bind you like rulings 1 to 21. In short: (22) the builder of P2 corrects the doc comment of SolveMonitor in conduction.hpp as ruling 22 words it; (23) the branch carries one merge commit of the no-cap branch (a fix of the test gpu::cg_buffer_guard, one test file, not part of this change and not to be edited), so git diff ${BASE}..HEAD also lists native/libs/conduction/tests/gpu_cg_buffer_guard_test.cpp, and the first two commits of this change (P0 6e5648cb, P3 7c9efec8) sit below that merge; (24) before you restore a mutant with git checkout, stage your real edit with git add.`

phase('Build P1+P2')
const b2 = await agent(`${FACTS}${LATER}

YOU ARE BUILDER 2. Build plan steps P1 and P2, in that order, one commit per step, with lead rulings 16, 17 and 18:
- P1: the CPU PCG reports and cancel: the trailing monitor pointer through every solveAssembled overload (cg_cpu.hpp, cg_cpu.cpp), the first report and the per-iteration report at the places the plan and ruling 16 name, CpuBackend's stored monitor with its setter under solveMutex_ and the set-up poll (solve.cpp), and the tests (d) to (j) of cpu::conduction_monitor with (g) widened as ruling 16 says. The byte-neutrality test (d) at widths 1, 8 and 16 is the heart of this step: an uncancelled solve with a monitor must give the same T bytes, residualHistory bytes and iteration count as one without.
- P2: the GPU chunk-boundary reports and cancel in native/libs/conduction/src/vk/cg_gpu.{hpp,cpp} (GpuBackend::solve, solveOnDevice, the CPU fallback passing the monitor) and the new test gpu::cg_monitor (label gpu, SKIP_RETURN_CODE 125), with rulings 17 and 18. No shader, buffer, chunk schedule or recorded command changes. Never "return false" on a cancel. This step changes Vulkan code: run ctest --test-dir native/build/dev-linux-gcc -L gpu --output-on-failure on the GB10 after it (log it), and run gpu::cg_monitor once more with llvmpipe alone (VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json) and say what it did there.
Existing tests that must stay green and unedited: cpu::conduction_determinism, cpu::conduction_golden, cpu::conduction_grep_guard, gpu::cg_determinism, gpu::cg_chunk, gpu::cg_mg, gpu::plate_couple_parity, gpu::plate_couple_cheb_parity, shader::fp_contract, and the whole battery. Do the mutation evidence. Run the mingw cross build after P2.${prev(reports)}

Return the report, with notes_for_next_builder (the exact report sequence a caller sees on the CPU and on the GPU, what lastStats and fallbackReason hold after a throw at each point).`, { label: 'build:P1+P2', phase: 'Build P1+P2', schema: STAGE, model: 'opus', effort: 'high' })
if (isStopped(b2)) return { stage: 'P1+P2', reports: [b1, b2], reviews: [], fixed: null }
reports.push({ builder: 2, steps: 'P1, P2', report: b2 })

phase('Build P4')
const b3 = await agent(`${FACTS}${LATER}

YOU ARE BUILDER 3. Build plan step P4 (the worker, plate-auto lane only), one commit, with lead rulings 12, 13, 14 and 19:
- First do ruling 12's list: every call site of a progress callback that a plate-auto job can reach, with thread and context. The throw-safety inventory (reader A's throw_sites) has it; check it against the tree (spot-check at least ten sites, and every site in a file the inventory lists as not read) and put the list, with any difference you found, into /home/jiachengliu/e19-scratch/runwin/p4-callsites.md. A site inside a pool body, a std::thread, a destructor or a noexcept function is a stop.
- Then build P4 as the plan's nine points say: MonitorScope inside each of the two plate-auto try blocks; the lane locals before the try; the throwing onProgress; the monitor that polls the cancel predicate and publishes SolveProgress through the tracker; the SolveCancelled catch beside the bad_alloc catch on both blocks with releaseAfterCancel(); publishSolve, plateJobLive, publishProgress keeping "solve" for the same token; the destructor of design section 5; the comment rewrites. The legacy, cycle, coupled, loop, transient, scrub, boot and preview lanes are not touched.
- Tests (a) to (g) of the plan in native/apps/cryostudio/tests/solver_thread_test.cpp, clock-free (a gate in a wrapping backend decides the moment of the cancel; time is used only as a generous upper bound of a wait), plus ruling 12's thread-recording test and ruling 19's Adaptive case (a cancelled Adaptive job publishes nothing).
- The byte proof for the monitored path is the set of existing --plate-async gates (plate_e2e_ui, plate_e2e_flooded, plate_e2e_cycle_power, gpu::plate_async_gpu: "matches sync=1") and the worker-versus-direct memcmp tests: they must pass unedited. If one changes, stop.
Two locks are taken per report (m_ for the predicate, progressM_ for the publish), never nested: keep it so. No breadcrumb per iteration. Do the mutation evidence, including a local -fsanitize=address,undefined build of cryostudio_solver_thread_test in a separate build folder under /home/jiachengliu/e19-scratch/runwin/asan/ if the toolchain allows it (say what it printed; if it cannot be built in fifteen minutes, say so and go on). Run the mingw cross build after the step.${prev(reports)}

Return the report, with notes_for_next_builder (the exact ProgressSnapshot fields, what the UI must call to cancel, to know a job is live, and to read progress; what happens to each on a second Run).`, { label: 'build:P4', phase: 'Build P4', schema: STAGE, model: 'opus', effort: 'high' })
if (isStopped(b3)) return { stage: 'P4', reports: [b1, b2, b3], reviews: [], fixed: null }
reports.push({ builder: 3, steps: 'P4', report: b3 })

phase('Build P5')
const b4 = await agent(`${FACTS}${LATER}

YOU ARE BUILDER 4. Build plan step P5 (the run window model and its ImGui adapter), one commit, with lead rulings 4, 9 and 15:
- native/apps/cryostudio/ui/run_window_model.{hpp,cpp}: ImGui-free; every text of the plan's "Texts" table plus ruling 4's overlay comes from here; runWindowView, runCancelledNotice, RunWindowTracker (opening delay 0.5 s from a "now" the caller passes in, the cancelling latch, the stop confirmation, the notice), and the pure helper liveRunKind(plateRunning, preparing, activeIsLoop, sweepActive, transientRunning) that P6 will call (its tests are listed under P6 in the plan: build them now).
- The bar, per rulings 4 and 15: without a solve report, no fraction; a single-solve run shows min(fraction, 0.99) with the overlay "NN%"; a run with several solves shows min(fraction, 0.99) of the solve in progress with the overlay "Solve K · NN%"; the transient shows step k of N from the snapshot's pct; the sweep shows settled of total with "k of N". Nothing in the model reads a clock except the tracker's "now" argument, and that never feeds a fraction.
- native/apps/cryostudio/ui/run_window.{hpp,cpp}: the ImGui adapter (a modal in the house pattern of the existing prompts: read drawSavePrompt and drawRecoveryPrompt in window_app.cpp for ids, flags, sizes, button order), with bool drawRunWindow(const RunWindowView&, bool hidden).
- Tests: cryostudio::run_window_model (every text verbatim, the fraction rules, the tracker rules, liveRunKind) and cryostudio::run_window (headless ImGui in the pattern of window_view_transition_test: popup level, the click returns true exactly once, a disabled button returns false, another modal stays open when hidden is true, Escape returns false, the button stays inside a 380 px display at font scale 1.5). Register both in native/apps/cryostudio/CMakeLists.txt with the labels the neighbouring tests use.
Solver knowledge stays out: the model takes SolveProgress as data and formats it; it does not compute a fraction from residuals (that is run_progress.cpp). cryostudio::determinism_guard and the other grep guards stay green and unedited: read what they forbid in ui/ before writing. Do the mutation evidence with the plan's mutants as changed by ruling 15. Run the mingw cross build after the step.${prev(reports)}

Return the report, with notes_for_next_builder (exact signatures, how the shell is expected to call the tracker each frame, what "hidden" means).`, { label: 'build:P5', phase: 'Build P5', schema: STAGE, model: 'sonnet', effort: 'high' })
if (isStopped(b4)) return { stage: 'P5', reports: [b1, b2, b3, b4], reviews: [], fixed: null }
reports.push({ builder: 4, steps: 'P5', report: b4 })

phase('Build P6')
const b5 = await agent(`${FACTS}${LATER}

YOU ARE BUILDER 5. Build plan step P6 (the shell wiring and the removal of the placebo bars), one commit, then the closing gates of round 1:
- native/apps/cryostudio/window_app.cpp as the plan's P6 and design section 6 say: the shell state (tracker, stopping token, loop token), cancelPlateRun factored from the top bar's onCancelPlate (the top bar keeps calling it), cancelSweepFromWindow returning whether a plate point's cancel was accepted, startPlateLoopRun recording the loop token, recoveryPromptPending extracted from drawRecoveryPrompt, the run window drawn at the tail of buildUi before the recovery and save prompts and hidden while one of them owns the popup level, the snapshot matched by token per kind, Ctrl+N, Ctrl+O, Ctrl+Z and Ctrl+Y ignored while a run is tracked (Ctrl+S still saves), the notice through the existing chrome.undoNotice.
- Removed: the cycling -ImGui::GetTime() ProgressBar in drawPlateLabView, the Loop card's bar and hint line in drawLoopPanel (the "Solving…" label stays), the percentage in drawStatusBar. plate_panels.hpp changes as a comment only (deviation (2), as the plan words it).
- Existing tests green and unedited: cryostudio::window_view_transition, cryostudio::help_docs, the sweep panel model's cancel wording, controls_panel_wiring, loop_panel_model, window_async_controller, gpu::window_lifecycle, cryostudio::determinism_guard. If a source-text test pins a line you must remove (the cycling bar, the status-bar percentage), that is a plan conflict: report both sides; change the test only if it pins exactly the placebo this change removes, and say so.
- Try to see the window. Look for an existing way to render the app to an image during a run (the PNG capture path, gpu::window_lifecycle, a --capture or --screenshot option, an offscreen mode): if one exists, produce a PNG of the run window during a run of a design that takes several seconds (for example native/tests/fixtures/plate-e14-die-region.design.json with plate.voxelSize 0.00025 copied under /home/jiachengliu/e19-scratch/runwin/shots/), save it under /home/jiachengliu/e19-scratch/runwin/shots/, and say exactly how. Add no product code for this. If there is no such way, say so in not_verified.
- Closing gates of round 1 on your final HEAD, each logged under /home/jiachengliu/e19-scratch/runwin/logs/ with the commit, git status --porcelain and the exit code: the whole battery; ctest -L gpu on the GB10; the mingw cross build from a fresh folder (move native/build/check-mingw-cross aside first and delete the old one only after success); git diff --stat ${BASE}..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation docs src .github native/libs/core/include/cryo/types.hpp native/libs/app/include/cryo/app/app_state.hpp must print nothing; list every file of the diff that is a grep-guard script or a determinism-guard source (there must be none).
Do the mutation evidence. In stale_documents list every document the whole round makes stale (the plan's "Rule conflicts" has a first list; check each line against the tree).${prev(reports)}

Return the report.`, { label: 'build:P6', phase: 'Build P6', schema: STAGE, model: 'opus', effort: 'high' })
reports.push({ builder: 5, steps: 'P6 and closing gates', report: b5 })
if (!b5) return { stage: 'P6', reports, reviews: [], fixed: null }
if (isStopped(b5)) log('builder 5 reported a stop; the review and the fix pass still run on what is built')

phase('Review')
const REVIEW_COMMON = `${FACTS}${LATER}

YOU ARE A REVIEWER, and your task is to find what is wrong, not to confirm. Five builders built plan steps P0 to P6 on the branch (git log ${BASE}..HEAD in /home/jiachengliu/cryo-wt/e19); their reports are below. READ-ONLY in that folder: do not edit, build or run ctest there, no git command that writes. You may compile small standalone programs, or copy built binaries from native/build/dev-linux-gcc and run the copies with small designs (under 5 million cells, one run at a time), under /home/jiachengliu/e19-scratch/runwin/review/<your lens>/ only; say exactly what you ran and what it printed. Read the code itself, not only the reports: a builder's claim is not evidence. Every finding needs a concrete failing scenario (input, timing or state, and the wrong outcome) and a probe the fixer can run in the folder to confirm it. Say what you checked and found sound, and what you did not check. The requirements you hold the code to are R1 to R7 of the plan as changed by the lead's rulings.`
const LENSES = [
  { key: 'engine', text: `YOUR LENS: THE ENGINE AND DETERMINISM (P0, P1, P2 and the libs/plate part of P3). Is an uncancelled run byte-identical to before, at every thread width, on the CPU and on the GPU: does any report sit before a reduction has joined, feed a value back into the loop, change an iteration count, a chunk schedule, a branch, a floating-point expression or the contents of residualHistory? Is every report on the calling thread and outside every pool body? After a throw at each report point and at each set-up poll, is the backend sound for the next solve without a release (workspace, topology cache, GPU arena, hierarchy cache, mapped staging memory, command buffers, fences, lastField_, lastStats, fallbackReason_ as ruling 18 says)? Can the GPU path turn a cancel into a CPU fallback or a published field? Does the CPU fallback of the GPU backend report correctly (a second iteration-0 report)? Are the new tests able to fail: read each mutant the builders recorded and think of one they did not try. Does anything new trip the grep guards on another machine (line endings, comments)? GCC 16.1 -Werror hygiene in the new conduction code and tests. Is the single-solve note pinned on every path that exists (which paths have no fixture in plate::single_solve_note)?` },
  { key: 'worker', text: `YOUR LENS: THE WORKER AND ITS THREADS (P4, with the tracker of P3). Lifetimes: can the backend ever hold a monitor that captures a dead stack frame (the order of MonitorScope, the tracker and the catch; a bad_alloc that resets the backend; an injected backend; a backend swapped by setBackendPreference during a job)? Locks: the order of m_, progressM_ and the backend's solveMutex_ on every path, a self-deadlock through setSolveMonitor inside a report, a UI call that blocks behind a long solve. Tokens: a cancel that arrives before capture, between capture and the first report, after the last report, twice; a second Run pressed during "Cancelling…"; a coalesced job; an untokened job running while another token is cancelled; plateJobLive true or false at each moment and whether the window could wait forever or close early. The destructor: does it stop every kind of running job it claims to, can it deadlock with a job that is publishing, what does a captured batch with more lanes do. Exceptions: can SolveCancelled escape SolverThread::run (it would end the process): every path from a throwing callback to a catch, including the prep branch, the Adaptive branch and the out-of-memory path; a throw while the lane holds a lock. The progress snapshot: can a reader see a solve of one token under another token, a fraction that goes backwards within a solve index, a stale solve after a new stage note. Are the tests clock-free and able to fail; which claimed property has no test.` },
  { key: 'window', text: `YOUR LENS: THE WINDOW AND THE HONESTY OF WHAT IT SHOWS (P5, P6, and the fraction of P3). The owner asked for a real, not placebo, progress bar and a cancel button. Is everything the window shows measured: trace each shown value back to solver state; is there any animation, clock-driven value or fixed stage mark left in the window, the status bar, the Plate Lab view or the Loop card? Can the bar go backwards within what its overlay names, reach its end early, or sit at a value that misleads (a solve that hits the iteration cap, a restart, a GPU-to-CPU fallback mid-run)? Is the fraction formula right at its edges (r0 at or below the tolerance, a non-finite residual, tolerance zero, maxIterations zero)? The modal: which run kind shows which title, bar, detail and button; what happens with the save prompt, the recovery prompt, a menu or combo open when it appears, closing the app during a run, Escape, Enter, a second click on Cancel, a cancel just as the run ends, a run shorter than the 0.5 s delay, a result that is refused or fails. After Cancel: does the app say so, is the previous result still shown, can the user run again at once. Shortcuts and other ways to change the document during a run (the file drop, menus behind the modal). Solver knowledge in UI files (a residual formula, a tolerance, an iteration cap, a stage-mark number in ui/ or window_app.cpp). Texts: short, as the plan's table and ruling 4 say. Tests: what of the drawing code has no test; whether a source-text test was weakened. Windows and GCC 16.1 hygiene of the new UI code. If a screenshot exists under /home/jiachengliu/e19-scratch/runwin/shots/, look at it and say what a user would see.` },
]
const reviews = (await parallel(LENSES.map(l => () => agent(`${REVIEW_COMMON}

${l.text}

THE BUILDERS' REPORTS: ${JSON.stringify(reports)}`, { label: `review:${l.key}`, phase: 'Review', schema: REVIEW, model: 'opus', effort: 'high' })))).filter(Boolean)

const findings = reviews.flatMap(r => r.findings.map(f => ({ lens: r.lens, ...f })))
if (findings.length === 0 && !isStopped(b5)) return { stage: 'complete', reports, reviews, fixed: null }

phase('Fix')
const fixed = await agent(`${FACTS}${LATER}

YOU ARE THE FIXER. Five builders built plan steps P0 to P6 on the branch and three reviewers (engine and determinism; worker and threads; window and honesty) read it; their findings are below, with the last builder's report. For each finding, in order of severity: run its probe in the folder (a mutant and the test that should catch it, or the command it names) and say what it printed; if it is real, fix it with a test that fails without the fix, one commit per fix or per group of related fixes; if the probe refutes it, say so and change nothing; if it needs a decision the plan and the rulings do not give (a new or changed user text, a change of a contract header beyond the plan, a change of the design), leave it for the lead with the options. If the last builder reported a stop, treat it like a blocking finding. Never weaken a test to make it pass. Then the closing gates on your final HEAD, each logged under /home/jiachengliu/e19-scratch/runwin/logs/ with new names (fix-*.log), with the commit, git status --porcelain and the exit code: the whole battery; ctest -L gpu on the GB10; the mingw cross build (incremental is enough unless a header used widely changed); the diff check git diff --stat ${BASE}..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation docs src .github native/libs/core/include/cryo/types.hpp native/libs/app/include/cryo/app/app_state.hpp (must print nothing).

THE LAST BUILDER'S REPORT: ${JSON.stringify(b5)}

THE FINDINGS: ${JSON.stringify(findings)}`, { label: 'fix', phase: 'Fix', schema: FIXED, model: 'opus', effort: 'high' })
return { stage: 'complete', reports, reviews, fixed }
