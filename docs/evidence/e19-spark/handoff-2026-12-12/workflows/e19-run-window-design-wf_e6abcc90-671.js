export const meta = {
  name: 'e19-run-window-design',
  description: 'Design the run pop-up window the owner asked for: real progress and a working Cancel for every run kind. Four readers map the code, three designers propose, one judge writes the build plan. Read-only.',
  phases: [
    { title: 'Map', detail: 'four Opus readers: solver thread and jobs; engine loops; the window and panels; tests, gates and rules', model: 'opus' },
    { title: 'Design', detail: 'three Opus designers from different angles', model: 'opus' },
    { title: 'Judge', detail: 'one Opus judge scores the designs and writes the build plan', model: 'opus' },
  ],
}

const MAP = {
  type: 'object',
  properties: {
    area: { type: 'string' },
    summary: { type: 'string', description: 'ten lines at most: what exists today in this area for progress and for cancel' },
    facts: { type: 'array', items: { type: 'object', properties: {
      topic: { type: 'string' },
      detail: { type: 'string', description: 'what the code does, precisely; quote signatures and short code where it matters' },
      refs: { type: 'array', items: { type: 'string' }, description: 'file:line (function name) for each claim' },
    }, required: ['topic', 'detail', 'refs'] } },
    per_run_kind: { type: 'array', items: { type: 'object', properties: {
      kind: { type: 'string', description: 'steady Uniform CPU, steady Uniform GPU, Adaptive, transient, loop, coupled or solve-for, sweep, other' },
      progress_today: { type: 'string' },
      cancel_today: { type: 'string' },
      refs: { type: 'array', items: { type: 'string' } },
    }, required: ['kind', 'progress_today', 'cancel_today', 'refs'] } },
    constraints: { type: 'array', items: { type: 'string' }, description: 'rules, guards and invariants a change here must keep, each with its source (file:line, test name or document)' },
    hooks: { type: 'array', items: { type: 'string' }, description: 'places where a progress report or a cancel check could be added with no effect on arithmetic, each with file:line and what state is at hand there' },
    not_read: { type: 'array', items: { type: 'string' } },
  },
  required: ['area', 'summary', 'facts', 'per_run_kind', 'constraints', 'hooks', 'not_read'],
}

const DESIGN = {
  type: 'object',
  properties: {
    angle: { type: 'string' },
    summary: { type: 'string' },
    design: { type: 'string', description: 'the design in full, as markdown: the window (what it shows per run kind, every text verbatim), what "real progress" is computed from per run kind, how Cancel works per run kind and how fast, the threading model, the data that crosses threads, what happens on every exit (done, refused, failed, cancelled, out of memory, app close)' },
    contract_changes: { type: 'array', items: { type: 'string' }, description: 'every change to types.hpp, app_state.hpp, conduction.hpp and other public headers, as code' },
    steps: { type: 'array', items: { type: 'object', properties: {
      id: { type: 'string' }, files: { type: 'array', items: { type: 'string' } }, change: { type: 'string' }, tests: { type: 'string' }, mutants: { type: 'string' },
    }, required: ['id', 'files', 'change', 'tests', 'mutants'] } },
    determinism_argument: { type: 'string', description: 'why a run that is not cancelled gives the same bytes as today, per changed loop' },
    risks: { type: 'array', items: { type: 'string' } },
    owner_questions: { type: 'array', items: { type: 'string' }, description: 'choices only the owner can make, each with the default you would take' },
    not_covered: { type: 'array', items: { type: 'string' } },
  },
  required: ['angle', 'summary', 'design', 'contract_changes', 'steps', 'determinism_argument', 'risks', 'owner_questions', 'not_covered'],
}

const PLAN = {
  type: 'object',
  properties: {
    scores: { type: 'string', description: 'each design scored on correctness, honesty of the progress shown, cancel latency, determinism safety, size of change, testability; which parts were taken from which' },
    plan_markdown: { type: 'string', description: 'the whole build plan as one markdown document, sections: Requirements; Design (numbered sections); Decisions; Contract headers; Steps (P0, P1, ...: files, change, tests, mutants); Behaviour table (per run kind: what the window shows, where the fraction comes from, cancel latency, what remains after cancel); Texts (every user-visible string verbatim); Gates (Linux and Windows); Owner questions (with defaults); Rule conflicts; Risks; Not verified' },
    steps: { type: 'array', items: { type: 'object', properties: {
      id: { type: 'string' }, title: { type: 'string' }, files: { type: 'array', items: { type: 'string' } }, depends_on: { type: 'array', items: { type: 'string' } }, tier: { type: 'string', description: 'who should build it: Opus or Sonnet, and why' },
    }, required: ['id', 'title', 'files', 'depends_on', 'tier'] } },
    owner_questions: { type: 'array', items: { type: 'object', properties: {
      question: { type: 'string' }, default: { type: 'string' }, consequence: { type: 'string' },
    }, required: ['question', 'default', 'consequence'] } },
    not_verified: { type: 'array', items: { type: 'string' } },
  },
  required: ['scores', 'plan_markdown', 'steps', 'owner_questions', 'not_verified'],
}

const FACTS = `CONTEXT. Cryo Studio is a native C++20 / Vulkan / Dear ImGui desktop app with a voxel conduction solver for cold plates (repository worktree /home/jiachengliu/cryo-wt/e19, sources under native/; the web app under src/ is frozen and never touched). The branch there, agent/e19/cap-default-voxel-caps, has just removed the default voxel cell caps: a run is now refused only when the machine cannot hold it. So a user can start runs of tens or hundreds of millions of cells. Measured on the DGX Spark today: 40M grid cells (27M solid) take 2.5 minutes on the CPU path and 23 s on the GPU path; the estimate for a 50M-cell run on the other machine (i9-10900K) is 15 to 95 minutes.

THE OWNER'S REQUEST (2026-12-11, verbatim, typos theirs): "Excellent. This is exactly what I wanted. Although, if we can have a PO up window with a real (not placebo) progress bar, plus a button to cancel, it'd be breat"
That is: a pop-up window with a real progress bar and a Cancel button.

WHAT THE LEAD ALREADY KNOWS (check it, do not trust it):
- native/apps/cryostudio/solver_thread.hpp says near line 32: "Mid-solve cancellation is not offered". A steady plate solve cannot be stopped once it runs; requestPlateCancel only stops publication of a queued job. The transient march, the loop and the Adaptive paths have cooperative cancel between steps or stations.
- native/apps/cryostudio/window_app.cpp near line 2555 draws the plate run's progress as ImGui::ProgressBar with the published percentage when there is one, and with a cycling animation (-ImGui::GetTime()) when there is none. The cycling bar is what the owner calls placebo.
- The engine passes progress callbacks of the form std::function<void(double, const std::string&)> (for example progress(2, "voxelizing mesh") in native/libs/plate/src/simulate_prep.hpp); the percentages are fixed stage marks, not measurements.
- The conduction contract (native/libs/conduction/include/cryo/conduction.hpp) has tolerance and maxIterations in its solve options and no cancel or progress hook.

THE LEAD'S READING OF THE REQUEST (the designers may argue with a point, with reasons):
R1. While a run is in progress the app shows a pop-up (modal) window with a progress bar and a Cancel button.
R2. Real progress: everything the window shows comes from measured solver state (a phase that finished, an iteration count, a residual against its target, step k of N), never from a clock or an animation. Where a fraction cannot be known, the window says what is known instead of inventing a percentage. The bar does not move backwards and reaches the end only when the work is done.
R3. Real cancel: Cancel stops the running work within a bounded, short time (aim: under one second on the CPU path and within a few GPU dispatches on the GPU path, also during voxelization and cavity classification of a huge grid), frees what the run held, leaves the design and the previous result untouched, and the app says it was cancelled.
R4. Every run the window can start is covered: steady Uniform on the CPU and on the GPU, Adaptive, transient, loop, coupled and solve-for, sweep. Where a kind already has progress or cancel, it is brought into the same window; where it has none, it is added.
R5. Determinism: a run that is not cancelled gives byte-identical results to today's, at every thread width: no change of arithmetic, of reduction order or of iteration counts; no golden, fixture, pin or .sha256 file edited; no engine-version bump.
R6. Repository rules hold: solver knowledge never in a UI file; the contract headers types.hpp, app_state.hpp and conduction.hpp change only as the plan names; the grep guards stay green and unedited; a change under native/shaders or native/libs/conduction/src/vk makes the GPU gates mandatory; the code is clean under GCC 13 here and GCC 16.1 with -Wall -Wextra -Werror on Windows; texts for the user are short (the owner: "Intimidatingly verbose text is also bad user experience").
R7. The command-line runs keep their behaviour and their output bytes.

READ-ONLY. Another agent is at this moment editing files in the same folder for a different change (review fixes of the no-cap round: app_state.cpp, simulate_prep.hpp, cg_gpu.cpp, sweep_runner.cpp, plate_e2e_cli.cpp, transient_cli.cpp and tests). Do not change, create or delete any file in /home/jiachengliu/cryo-wt/e19, do not build, do not run ctest or the app, do not run git commands that write. Read with your file tools and read-only git (git log, git show, git grep). Line numbers may move by a few lines while you read: always give the function name with the line. If you need to compile a small standalone program to check a claim, do it under /home/jiachengliu/e19-scratch/runwin/<your name>/ only.
A model for the kind of plan this ends in: /home/jiachengliu/e19-scratch/w5/nocap/plan.md with /home/jiachengliu/e19-scratch/w5/nocap/lead-rulings.md (the no-cap change: design sections, steps with files, tests and mutants, behaviour table, gates, owner questions).
Report only what you read. A guess is called a guess.`

phase('Map')
const AREAS = [
  { key: 'solver-thread', text: `YOUR AREA: THE SOLVER THREAD AND THE LIFE OF A JOB. Read native/apps/cryostudio/solver_thread.hpp and .cpp whole, and what they call in native/libs/app (AppState: beginPlateJob, beginRunPlateLoop, cancelRunPlate, the engine claims and EngineJobToken, plate.running, plate.preparing, plate.progress, plate.result, lastCompletedResult), native/apps/cryostudio/window_app.cpp where it submits jobs and polls results, sweep_runner.cpp, transient_pool_context.cpp and the transient view model's submit path. Map: every job kind and its lane; how a job is submitted, captured, run and published; the progress transport (publishProgress, ProgressSnapshot, who writes, who reads, how often); every cancel path that exists (requestPlateCancel, requestTransientCancel, requestPlateLoopCancel, the Adaptive and coupled ones), what each can stop and what it cannot ("Running atomic solver work may finish"), the sequence-scoped cancel design and the bugs it was built to avoid; coalescing and what happens when a second Run is pressed during a run; previews; the std::bad_alloc catch of the no-cap round; what the solver thread holds after a run (backends, caches) and how it is released; what happens when the window closes during a run (join? how long can it block?). For each run kind fill per_run_kind.` },
  { key: 'engine-loops', text: `YOUR AREA: THE ENGINE'S LOOPS. Read native/libs/conduction (include/cryo/conduction.hpp, src/solve.cpp and the CPU PCG and multigrid code, the thread pool, src/vk/cg_gpu.cpp and its dispatch and readback loop, the adaptive solvers with their existing cancel hooks), native/libs/plate (src/simulate.cpp, src/simulate_prep.hpp preparePlate and its phases, voxelize.cpp, the void classification, transient.cpp, the adaptive_plate files), native/libs/coupled (coupled.cpp ladder and solve-for, plate_loop.cpp, secondary_loop.cpp, transient_pool.cpp). Map for each long-running loop: what it iterates over, what state is at hand per iteration (iteration number, residual norm and its definition, tolerance, maximum iterations, step k of N), how often control returns to code that could report or check a flag, and how long one iteration or one GPU dispatch batch takes at 10M to 40M cells (use /home/jiachengliu/e19-scratch/w5/nocap/s12/s12-r2-results.md: 20M cells, 2133 CPU iterations in 60 s; 150 GPU iterations in 11 s; 40M cells, 2834 iterations in 150 s). Say whether the PCG residual is monotone and what an honest fraction could be computed from (for example the logarithm of the residual between its first value and the target, kept monotone by a running minimum), and where no fraction can be known (solve-for probes, a ladder). Existing signatures for progress and cancel in these libraries (ProgressFn, PlateLoopCancelFn, the transient step callback, the adaptive cancel), exactly. The determinism rules: read the determinism guard tests and the grep guards (plate::determinism_guard, coupled::determinism_guard, cryostudio::determinism_guard, cpu::conduction_grep_guard and their sources) and say exactly which tokens and patterns they forbid in which files (chrono, atomics, clocks, thread ids?), because a cancel flag and a progress report must pass them unedited. In hooks, list every place where a check or a report can go with no effect on arithmetic, and say for each why it has none (it reads state, it does not reorder a reduction). Also: can voxelization and cavity classification of a 400M-cell grid be interrupted, and where.` },
  { key: 'window-ui', text: `YOUR AREA: THE WINDOW AND THE PANELS. Read native/apps/cryostudio/window_app.cpp (the frame loop, the status line near the ProgressBar, every OpenPopup and BeginPopupModal and their conventions, how the window polls the solver thread), native/apps/cryostudio/ui/platelab/*, ui/transient/*, the loop panel, the sweep panel and their models (plate_panel_model, sweep_panel_model, transient_view_model, plate_panels.hpp), and the UI tests (cryostudio::plate_panel_model, cryostudio::controls_panel_wiring and the other source-text tests, any headless window or screenshot harness). Map: for each run kind, which button starts it, where its progress is drawn today and from which data, whether a Cancel or Stop control exists and what it calls; what the user can do while a run is in progress (edit the design? start another run? change pages?) and what the code does about a result that has gone stale; the existing modal windows (the unsaved-changes prompt, the recovery prompt) as the house pattern for a pop-up: ids, flags, sizes, button order, keyboard handling (Escape, Enter), DPI and font conventions; the split between a pure model (testable) and ImGui drawing, and how the existing tests cover drawing code that cannot run headless; the rule that solver knowledge stays out of UI files and how existing code keeps it (which functions the UI calls for numbers and texts); how texts are written (length, capitalisation, units, the warnings registry). Also native/docs or docs/user pages that describe running a simulation, and the cryostudio::help_docs test that ties documents to code (what it checks), because a new window may make a document stale and documents cannot be edited in this round without the owner.` },
  { key: 'tests-gates-rules', text: `YOUR AREA: TESTS, GATES, RULES, COMMAND LINE AND WINDOWS. Read CLAUDE.md and AGENTS.md at the repository root and any under native/, the README's working rules, native/CMakeLists.txt and the test registration in native/apps/cryostudio/CMakeLists.txt and native/libs/*/CMakeLists.txt, scripts/native/run-gpu-gates.ps1, and the tests that touch progress or cancel (cryostudio::solver_thread and its test file, the transient cancel tests, the loop cancel tests, the adaptive cancel tests, plate async tests). Map: every existing test of progress or cancel, what it asserts and how it makes a cancel happen at a chosen moment (spy backends, injected backends, setBackendFactoryForTesting, counters); the byte-identity tests that would catch a change of numerics (goldens, the repeat test, the determinism tests at several thread widths), by name; the ctest labels and which gates a change under native/libs/conduction/src/vk triggers; the rules of CLAUDE.md that bear on this change, quoted with their line; how the command-line runs (plate_e2e_cli, transient_cli, sweep_cli, legacy_plate_cli) call the engine, which progress callbacks they pass and what they print, so that the plan can keep their output bytes; the --plate-async path. Windows and GCC 16.1: what in threading, atomics, condition variables or ImGui modal code has caused trouble in this code base before (search the git log and docs/design or docs/evidence for notes on Windows failures), and what a cross build cannot show. Finally: how a test could prove a cancel latency bound and a "progress is real" property without a clock (for example: a backend spy that counts iterations after the cancel request; a progress sequence that must be non-decreasing and must equal a function of the recorded residuals).` },
]
const maps = (await parallel(AREAS.map(a => () => agent(`${FACTS}

YOU ARE A READER. ${a.text}

Return the map. Be exact and complete in your area: three designers will work from your map without reading the code again, so a missing fact becomes a design error. Quote signatures. Give file:line with the function name for every claim.`, { label: `map:${a.key}`, phase: 'Map', schema: MAP, model: 'opus', effort: 'high' })))).filter(Boolean)
if (maps.length < 3) return { stage: 'map', maps, designs: [], plan: null }

phase('Design')
const ANGLES = [
  { key: 'smallest', text: `YOUR ANGLE: THE SMALLEST CHANGE THAT IS CORRECT. Reuse what exists (the progress transport, the sequence-scoped cancel pattern, the existing callbacks) and add the least new surface: one cancel-and-report hook threaded to the loops that lack it, one window. Argue for every new type you add. Where requirement R4 would cost much for a run kind, say what the cheapest honest treatment is.` },
  { key: 'one-monitor', text: `YOUR ANGLE: ONE RUN MONITOR FOR EVERY RUN KIND. Design a single object (a run monitor, or whatever name fits the code base) that every run kind reports into and polls for cancel, with a tree of phases (run > station > solve > iteration), so that the window is one piece of code for all kinds and nested runs (a sweep of loops of solves) show honestly where they are. Say how it replaces or wraps the existing per-kind progress and cancel mechanisms without breaking their tests, and what it costs.` },
  { key: 'user-first', text: `YOUR ANGLE: THE USER'S VIEW FIRST. Start from what the person at the window needs: what do they see in the first second, during voxelization of a huge grid, during 2,800 solver iterations, during a sweep of 20 points; what does the bar mean and can they trust it; what happens when they press Cancel (how fast, what is kept, what the app says), when they press it twice, when the run ends at the same moment, when the machine runs out of memory, when they close the app. Write every text verbatim and keep it short. Then derive what the engine must report and how fast it must react, and design that. Consider whether the window should be modal (blocking the design while a run is in progress) or a pop-up that leaves the rest usable, from what the code allows today.` },
]
const designs = (await parallel(ANGLES.map(a => () => agent(`${FACTS}

YOU ARE A DESIGNER. Four readers have mapped the code; their maps are below. Design the change the owner asked for. You may read the code yourself to settle a doubt (read-only, as above), and you should check any map fact your design leans on.
${a.text}

Your design must cover requirements R1 to R7, or say which it does not cover and why. For "real progress" define, per run kind, the exact quantity the bar shows and the formula it is computed from, and show that it cannot go backwards or reach the end early. For "real cancel" give, per run kind, the longest time between the click and the stop, from the loop structure and the measured iteration times, and what is freed. Give the determinism argument per changed loop. Give the steps as a build order with files, tests and mutants (a mutant is a small wrong edit that a named test must catch).

THE MAPS: ${JSON.stringify(maps)}`, { label: `design:${a.key}`, phase: 'Design', schema: DESIGN, model: 'opus', effort: 'high' })))).filter(Boolean)
if (designs.length === 0) return { stage: 'design', maps, designs, plan: null }

phase('Judge')
const plan = await agent(`${FACTS}

YOU ARE THE JUDGE. Four readers mapped the code and ${designs.length} designers each proposed a design from a different angle; all are below. Write the build plan.
1. Check the designs against the code where they disagree with each other or with a map (read-only, as above). A design claim you could not check is listed in not_verified.
2. Score each design (correctness against the code, honesty of the progress shown, cancel latency, determinism safety, size of the change, testability) and say what you take from each.
3. Write one plan that a team of builders can follow step by step without the designs: the design in numbered sections; every decision with its reason; every change to a public header as code; the steps in build order (each with files, the change, the tests with what they assert, and the mutants each test must catch); the behaviour table per run kind; every user-visible text verbatim (short); the gates on Linux and on Windows (the Windows machine builds with GCC 16.1 and -Werror and runs scripts/native/run-gpu-gates.ps1 when the Vulkan code changes); the owner questions, each with the default the builders take if the owner does not answer; where a repository rule and the design pull against each other; the risks; what nobody verified.
Rules for the plan: no engine-version bump, no golden, fixture, pin or .sha256 edit, no tolerance added; nothing under docs/, src/, validation/ or .github/ is edited (list the documents that will be stale instead); an uncancelled run is byte-identical to today's and a test shows it; the first step must be safe to build alone (plumbing with no behaviour change) and each later step leaves the whole test battery green; prefer steps that one builder can finish with its tests in an hour or two. If the whole of R4 is too large for one round, order the steps so that the steady Uniform run on the CPU and the GPU and the window come first, and say plainly what a later round holds.

THE MAPS: ${JSON.stringify(maps)}

THE DESIGNS: ${JSON.stringify(designs)}`, { label: 'judge', phase: 'Judge', schema: PLAN, model: 'opus', effort: 'high' })
return { stage: 'complete', maps, designs, plan }
