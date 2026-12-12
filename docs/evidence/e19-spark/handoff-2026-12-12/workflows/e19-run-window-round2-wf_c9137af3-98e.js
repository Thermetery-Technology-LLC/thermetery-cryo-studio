export const meta = {
  name: 'e19-run-window-round2',
  description: 'Round 2 of the run window: GPU sub-chunks for a faster cancel (P10), cancel inside coupled, loop and transient solves (P7, P8) and inside grid preparation (P9), a small UI step; three reviewers; one fixer. No push.',
  phases: [
    { title: 'Build', detail: 'five Opus builders, one after another in the E19 folder: P10, P7, P8, P9, UI', model: 'opus' },
    { title: 'Review', detail: 'three Opus reviewers, read-only: engine, worker lanes, what the user sees and the probe', model: 'opus' },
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
      status: { type: 'string', enum: ['done', 'done with a deviation', 'dropped by its drop rule', 'stopped'] },
      named_tests: { type: 'string', description: 'the ctest -R command and its verbatim pass or fail lines' },
      battery: { type: 'string', description: 'log path, the verbatim "tests passed" line, failed test names' },
      cross_build: { type: 'string', description: 'command, exit code, warnings' },
      identity: { type: 'string', description: 'how you showed that an uncancelled run is byte-identical (tests, dump hashes before and after), with the output lines' },
      mutants: { type: 'array', items: { type: 'string' }, description: 'one line per mutant: the edit, the test, the failing line it produced; or SURVIVED with what you then changed' },
      deviation_or_stop: { type: 'string' },
    }, required: ['step', 'status', 'named_tests', 'battery', 'cross_build', 'identity', 'mutants', 'deviation_or_stop'] } },
    usage: { type: 'string', description: 'command-line forms you added or changed (the probe modes), with the output lines of one small run each and the exit codes; "none" if you added none' },
    contract_header_lines: { type: 'array', items: { type: 'string' }, description: 'every line you changed in a public header (conduction.hpp, plate headers, solver_thread.hpp, the run window headers): file:line and the new text' },
    user_texts: { type: 'array', items: { type: 'string' }, description: 'every string a user can see that you added, changed or removed, verbatim, with file:line' },
    plan_conflicts: { type: 'array', items: { type: 'string' }, description: 'where the plan, a ruling and the code disagree; what you did and why' },
    stale_documents: { type: 'array', items: { type: 'string' }, description: 'documents under docs/ that your change makes stale: path, line, what is now untrue (not edited); and documents under native/ that you edited' },
    stopped: { type: 'string', description: 'none, or the real blocker' },
    not_verified: { type: 'array', items: { type: 'string' } },
  },
  required: ['head', 'commits', 'tree_clean', 'steps', 'usage', 'contract_header_lines', 'user_texts', 'plan_conflicts', 'stale_documents', 'stopped', 'not_verified'],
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
      failure_scenario: { type: 'string', description: 'concrete input, timing or state, and the wrong behaviour it gives: a changed byte in an uncancelled run, a crash, a hang, a deadlock, a std::terminate, a bar or a text that lies, a Cancel that does not stop, a result published after a cancel, memory not freed, a probe that reports a wrong time or exit code' },
      how_checked: { type: 'string', description: 'the reading, or a small standalone program or a run of a binary copy with its output; say "by reading, not run" when so' },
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
    usage: { type: 'string', description: 'the probe\'s command-line forms and output lines as they are at your HEAD, every mode' },
    contract_header_lines: { type: 'array', items: { type: 'string' } },
    user_texts: { type: 'array', items: { type: 'string' } },
    stale_documents: { type: 'array', items: { type: 'string' } },
    left_for_lead: { type: 'array', items: { type: 'string' } },
    not_verified: { type: 'array', items: { type: 'string' } },
  },
  required: ['head', 'commits', 'tree_clean', 'findings', 'gates', 'usage', 'contract_header_lines', 'user_texts', 'stale_documents', 'left_for_lead', 'not_verified'],
}

const TIP = (args && args.tip) || 'unknown'
const BASE = (args && args.base) || 'unknown'

const FACTS = `CONTEXT. Cryo Studio is a native C++20 / Vulkan / Dear ImGui desktop app with a voxel conduction solver for cold plates (sources under native/; the web app under src/ is frozen and never touched). The default voxel cell caps were removed, so a user can start runs of tens of millions of cells that take minutes. The owner then asked (2026-12-11, verbatim, typos theirs): "if we can have a PO up window with a real (not placebo) progress bar, plus a button to cancel, it'd be breat". Round 1 of that work is on the branch agent/e19/run-window at ${TIP} (pushed; draft pull request #176): a solve monitor in the conduction contract, per-iteration reports on the CPU and per-chunk reports on the GPU, a cancel that throws cryo::conduction::SolveCancelled, the worker's plate-auto lane freeing the run's memory, an ImGui-free window model with its modal, and a headless cancel probe (--plate-cancel-probe) on the plate command line. THIS IS ROUND 2: the cancel becomes fast on the GPU (P10) and reaches inside coupled, loop and transient solves (P7, P8) and inside grid preparation (P9), plus a small UI step.

READ THESE FIRST:
1. /home/jiachengliu/e19-scratch/runwin/lead-rulings.md, whole (about 430 lines): the owner's words, the lead's rulings 1 to 45, "How every builder works", "Notes for round 2", the measured click-to-stop table of round 1, and "Rulings for round 2" (39 to 45), which are the newest and are your specification together with the plan. It binds you. Where it departs from the plan, it wins.
2. /home/jiachengliu/e19-scratch/runwin/plan.md: "Requirements", "Design" sections 1 to 6, the steps P7, P8, P9 and G2, the behaviour table (its bracketed entries are round 2) and "Texts". The "Scores" section is history; skip it.
3. /home/jiachengliu/e19-scratch/runwin/throw-safety.json when your step makes more code throw (which frames a SolveCancelled may cross).
4. For what round 1 built and why: /home/jiachengliu/e19-scratch/runwin/round1-results.json and round1-close-results.json (JSON arrays of the agents' reports). Read what bears on your step.

THIS MACHINE. DGX Spark, aarch64, 20 cores, 128 GiB unified memory, NVIDIA GB10 (Vulkan), GCC 13.3, CMake 3.28, Ninja. The same commits are built afterwards on Windows (i9-10900K, TITAN RTX) with GCC 16.1 and -Wall -Wextra -Werror: see the list in "How every builder works" and the plan's "GCC 16.1 precautions". State at ${TIP}: ctest -N lists 340 tests; the whole battery prints "100% tests passed, 0 tests failed out of 311" (29 spirv_current tests are disabled); ctest -L gpu 31 of 31 on the GB10; llvmpipe alone is selected with VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json.

RULES THAT HOLD FOR EVERYONE. No push, no pull request, no CI. Nothing under docs/, src/, validation/ or .github/ is edited; a document under docs/ that your work makes stale is listed, not edited (documents under native/ follow ruling 44). No golden, fixture, pin or .sha256 file is edited, and no engine version is bumped: AN UNCANCELLED RUN STAYS BYTE-IDENTICAL, and you show it. types.hpp and app_state.hpp are not changed; conduction.hpp only as ruling 39 says. Solver knowledge never goes into a UI file. Never run "pkill -f" or any kill by pattern. Never use a bare "git stash". Run nothing above 5 million cells (the lead measures the large sizes). Commit messages say what and why in plain words and end with the line "Claude-Session: https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K".`

const BUILDER = (key) => `YOU ARE A BUILDER, in /home/jiachengliu/cryo-wt/e19 on branch agent/e19/run-window. You are the only one who edits, builds or runs ctest in that folder now. Before you start: git status --porcelain must print nothing and git log must contain ${TIP}; say what HEAD is. If the tree is not clean, stop and say so.

HOW YOU WORK. Small commits, each leaving the tests green. Every behaviour you add gets a test that fails without it; show it with mutants (stage your real edit with git add before you restore a mutant with git checkout: ruling 24). GATES on your final HEAD, each logged under /home/jiachengliu/e19-scratch/runwin/logs/ with a name starting "r2-${key}-" (never reuse a log name), each log carrying the commit, git status --porcelain and the exit code: ninja -C native/build/dev-linux-gcc -j 8; the tests your step names; the whole battery (ctest --test-dir native/build/dev-linux-gcc -j 6 --output-on-failure); ctest --test-dir native/build/dev-linux-gcc -L gpu; the mingw cross build (cd native && cmake --preset check-mingw-cross && cmake --build --preset check-mingw-cross -j 8; no new warnings beyond the 6 known -Wstringop-overflow ones of primitives.cpp); and git diff --stat ${BASE}..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation docs src .github native/libs/core/include/cryo/types.hpp native/libs/app/include/cryo/app/app_state.hpp (must print nothing). If a gate fails twice for a reason you cannot fix inside your step, stop and report both attempts. In "stopped" write "none" unless a real blocker remains; a step dropped by its own drop rule (rulings 39, 40) is reported as dropped, with the revert, and "stopped" stays "none".`

const brief = (r) => r ? JSON.stringify({ head: r.head, commits: r.commits, stopped: r.stopped, steps: r.steps.map(s => ({ step: s.step, status: s.status, deviation_or_stop: s.deviation_or_stop })), usage: r.usage, contract_header_lines: r.contract_header_lines, user_texts: r.user_texts, plan_conflicts: r.plan_conflicts }) : 'this builder returned nothing (its agent failed); check git log to see whether it committed anything'
const ok = (r) => !!r && typeof r.stopped === 'string' && r.stopped.trim().toLowerCase().startsWith('none')
const opts = (label, ph, schema) => ({ label, phase: ph, schema, model: 'opus', effort: 'high' })

phase('Build')

const p10 = await agent(`${FACTS}

${BUILDER('p10')}

YOUR STEP: P10, lead ruling 39 (read it whole; it is the specification). On the GPU a coarse chunk of 50 iterations cannot be interrupted once submitted; the lead measured click-to-stop times of up to 1.9 s at 20 million cells and 3.8 s at 40 million on the GB10, the largest wait a user sees. With a monitor installed, submit the coarse chunk as fine sub-chunks and report (and take a cancel) at each sub-boundary, with every exit test, the residual history, the statistics and the executed iteration count exactly as without a monitor.

Where: native/libs/conduction/src/vk/cg_gpu.cpp (the run loop near "---- run: chunks of K iterations", the recording near "---- record: one chunk", the schedule latch near "Chunk-schedule latch (R3)"), cg_gpu.hpp, the test native/libs/conduction/tests for gpu::cg_monitor (and gpu::cg_chunk / gpu::cg_determinism as references for how equality is tested), native/libs/conduction/include/cryo/conduction.hpp (one sentence in SolveMonitor's doc comment, nothing else), native/apps/cryostudio/run_progress.hpp (the doc line "1 only on that solve's last report") and its test if it pins that. Read native/shaders/CG_KERNELS.md's determinism invariants before you touch the loop; this change must not break one, and a sentence there that becomes untrue is corrected (ruling 44).

Points to settle from the code and report: how timestamps (the query pool reset and the two timestamps each command buffer writes) add up over sub-submissions so chunkMs stays one entry per coarse chunk; that the sub-boundary report reads rr from the fine command buffer's own copy-out; that a SolveCancelled thrown from a sub-boundary report leaves the device idle and the arena reusable (run a second solve on the same backend after such a cancel and compare it bitwise with a fresh backend's solve); what happens with maxIterations not a multiple of 50 (the loop condition is unchanged: sub-chunks never run more or fewer iterations than the coarse chunk would); that the app's SolveTracker and the probe's "went-on" check behave with reports every 10 iterations (run cryostudio::run_progress, cryostudio::solver_thread, gpu::solver_thread_cancel, gpu::plate_cancel_probe); and whether any test or text pins "reports at chunk boundaries 10, 20, 30, 40, 50, 100, …" (the run window's plan table says the GPU detail line moves in chunk steps; a test that pins the old sequence is updated to the new one, and you list it).

Identity, required: the tests of ruling 39 on the GB10 and gpu::cg_monitor on llvmpipe alone; plus, before and after your change, the dump of native/build/dev-linux-gcc/apps/cryostudio/cryostudio --open /home/jiachengliu/e19-scratch/w3c/probe-0p175mm.design.json --plate-use-sample --run-plate --plate-backend gpu --cpu-threads 0 --dump-plate-json <out> must have sha256 c21d2fe84a9bb3a2f279731f4453f2ff9db17994834e47ef5b099c3830112455 (that path has no monitor, so it shows the no-monitor path is untouched), and the same design through --plate-async with --plate-backend gpu must still print "matches sync=1" if that form supports the GPU (say what you ran). Then one probe run on the GB10 on the small design /home/jiachengliu/e19-scratch/runwin/shots/plate-e14-die-region-v250um.design.json with --plate-cancel-probe fraction:0.5 before and after, and report the two "stopped after" lines (machine loaded, so evidence of the mechanism only).

Mutants at least: an exit test evaluated at a sub-boundary (the identity test must fail on a problem that converges between coarse boundaries: build or find one); residualHistory pushed at sub-boundaries; the split taken without a monitor; the last sub-submission followed by a second rr report.`, opts('build:P10', 'Build', STAGE))

const p7 = await agent(`${FACTS}

${BUILDER('p7')}

YOUR STEP: P7 of the plan (coupled and loop lanes), with the round-2 note for P7 ("never widen runCoupledPlate's catch; never pass a throwing callback into the stage-1 thread's work"), ruling 13 (SolveCancelled is never turned into a result the user sees), ruling 41 (the probe learns the loop and the coupled lane: find the command-line forms, today refused as usage errors with --plate-cancel-probe, and how the app submits those kinds to the worker) and ruling 43 (the Adaptive executor's arena after a cancel). The pattern is P4's plate-auto lane in apps/cryostudio/solver_thread.cpp as round 1 and its two fix passes left it (MonitorScope, a throwing onProgress, catch of SolveCancelled, the release for any cancelled token before the job is dropped, plateJobLive): read that lane and its tests in solver_thread_test.cpp first, including the late-cancel hook test, and give the coupled and loop lanes the same guarantees with the same kind of tests. The window model's Loop detail line is populated from what the lane now publishes (the UI wiring beyond the model's input is the UI builder's; publish the solve progress under the lane's token the way plate-auto does).

The builder before you (P10, GPU sub-chunks) reported: ${brief(p10)}

Before you write: list every frame a SolveCancelled thrown inside a loop station's or a coupled probe's solve crosses on its way to the lane (threads, noexcept functions, catch-alls, pool bodies), from throw-safety.json and the code, and say for each why it is safe; put that list into your report under plan_conflicts if anything differs from the plan. The e2e pins the plan names (EXPECT_ITER, plateSolves == 40) and every loop and coupled test stay green. Identity: a worker loop result and a worker coupled result, uncancelled, equal the direct library calls' canonical dumps (plan test (c)), and the existing loop and coupled command-line dumps keep their sha256 before and after (pick one loop and one coupled form the tests already run and compare).`, opts('build:P7', 'Build', STAGE))

const p8 = await agent(`${FACTS}

${BUILDER('p8')}

YOUR STEP: P8 of the plan (transient in-step cancel), with lead ruling 25 (what a cancel during the seed keeps: read it whole, it settles the retention rule) and the round-2 note for P8 (the catch leaves the step loop; solveWaterStep's hand-written set and reset of args.tecFold and args.prevT gets a small RAII restorer; the transient lane gets a SolveCancelled catch as a backstop; onSetupPhase and onStep stay non-throwing; tests run something on the same backend after a mid-step cancel), and ruling 41 (the probe learns the transient lane: find the command-line form of a march, today refused with --plate-cancel-probe, and how the app submits a march; a cancelled march publishes its completed steps, so its end line is "plate-probe: stopped after X ms; published=1 cancelled=1 steps=K"). The window's Transient detail line is populated from the solve progress the lane publishes under the transient token (the UI wiring beyond the model's input is the UI builder's).

The builders before you reported. P10 (GPU sub-chunks): ${brief(p10)}
P7 (coupled and loop lanes): ${brief(p7)}

Identity: testByteReplay and testPoolByteReplay unchanged; transient_cli's "byte-replay(threads 1 vs 4)=MATCH" and the native-transient goldens unchanged (run the tests that check them and name them); one march dump from the command line before and after your change with the same sha256.`, opts('build:P8', 'Build', STAGE))

let p9 = null
if (ok(p7) && ok(p8)) {
  p9 = await agent(`${FACTS}

${BUILDER('p9')}

YOUR STEP: P9 of the plan (cancel inside voxelization and cavity classification), with the round-2 note for P9 (the throw starts only after columns.run has returned: a throw inside a pool body, block 0 included, breaks the pool; in classifyVoids the poll is only in the serial seed loop and the DFS; the legacy plate lane gets a SolveCancelled catch, or passes no predicate, before preparePlate throws) and lead ruling 40 (the drop rule: every uncancelled result stays byte-identical; if a byte changes and you cannot find why within the step, revert P9 and report it as dropped). Do the plan's "Before starting" grep first and report what it found. The lead measured the preparation phases of the sample plate at 0.1 to 0.45 s each at 40 million cells, so this step is for large meshes and very large grids: also make one mesh with many triangles (for example a finely tessellated copy of a fixture's geometry, generated in a test or under the scratch folder, never added as a fixture file) to show the bucket loop's poll count and a cancel inside it.

The builders before you reported. P10: ${brief(p10)}
P7: ${brief(p7)}
P8: ${brief(p8)}

Identity, required: the plan's tests (a), (d) and (e); cryostudio::plate_repeat_large; and before and after your change the sha256 of these two dumps, which must stay 5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3 and d84ff266bcc4a13164f370aebb700c2527c71de8d8b7251c66b2895514cdae08: cryostudio --open /home/jiachengliu/e19-scratch/probe-0p25mm-nokeys.design.json --plate-use-sample --run-plate --cpu-threads 0 --dump-plate-json <out>, and the same with /home/jiachengliu/e19-scratch/w3c/probe-0p175mm.design.json; each also once with CRYO_HOST_THREADS=1 and --cpu-threads 1. Then the probe on the small design /home/jiachengliu/e19-scratch/runwin/shots/plate-e14-die-region-v250um.design.json with note:voxelizing mesh and note:classifying voids, before and after, with the "stopped after" lines (evidence of the mechanism only).`, opts('build:P9', 'Build', STAGE))
} else {
  log(`P9 skipped: it needs P7 and P8 (P7 ${ok(p7) ? 'ok' : 'stopped or missing'}, P8 ${ok(p8) ? 'ok' : 'stopped or missing'})`)
}

const ui = await agent(`${FACTS}

${BUILDER('ui')}

YOUR STEP: the small UI step, lead ruling 42 (read it whole): (a) the Builder canvas ignores Delete and Backspace while a run is tracked, fed from the same value as the Workshop (look at how round 1's closing pass fed WorkshopViewDeps::documentKeysBlocked from runTracked in window_app.cpp and at ui/builder/builder_canvas.cpp near its Delete/Backspace handling), with the text pin tests/workshop_delete_gate.cmake extended or a sibling added; (b) while the tracker is stopping, the status bar's engine segment shows "Cancelling…" (the model's existing text constant) and not "engine ready": the decision is a function of the ImGui-free model (apps/cryostudio/ui/run_window_model.{hpp,cpp}) with a test in cryostudio::run_window_model, and ui/status_bar.cpp only draws what it is given; (c) the Loop and Transient windows show the detail line of the solve in progress from what P7 and P8 now publish (skip the kind whose builder stopped, and say so); (d) native/apps/cryostudio/README.md is brought up to date: a short paragraph on the run window (what it shows per run kind, that every value is measured, what Cancel does and how fast, that Escape does not cancel), the keys ignored during a run next to "The shortcuts work in every view", and --plate-cancel-probe with every mode that exists at your HEAD in the scripting table. Check what cryostudio::help_docs and any other test pins in that README or in docs/user before you write, and keep the README's style (short sentences; no mathematics beyond arithmetic outside code spans).

The builders before you reported. P10 (GPU sub-chunks: reports now come every 10 iterations on the GPU): ${brief(p10)}
P7 (coupled and loop lanes): ${brief(p7)}
P8 (transient lane): ${brief(p8)}
P9 (cancel inside preparation): ${p9 ? brief(p9) : 'skipped or missing'}

Then look at the real window once, the way round 1 did: /home/jiachengliu/e19-scratch/runwin/shots/tools/shot3.py <tag> <frames> <plan> <exe> <design> <outdir> drives cryostudio --plate-demo on DISPLAY :1 (plan items s@T screenshot, c@T@X@Y click at window point, r@T memory reading; in a 1280x800 window the modal's Cancel button was at about 805,467 when the detail line is shown). Copy your built binary to /home/jiachengliu/e19-scratch/runwin/shots/r2/ and run the copy on /home/jiachengliu/e19-scratch/w3c/probe-0p175mm.design.json (about 5 million cells; the solve takes about 15 s on the CPU): capture the status bar while the window says "Cancelling…" and after the stop. Look at the screenshots yourself (Read the PNG files) and say what each shows; if the stopping state is too short to catch at this size, say so rather than guessing.

Mutants at least: the Builder gate removed; the status bar fed "engine ready" while stopping; the Loop detail line dropped.`, opts('build:UI', 'Build', STAGE))

const builds = { P10: p10, P7: p7, P8: p8, P9: p9, UI: ui }
const built = Object.entries(builds).map(([k, r]) => `${k}: ${brief(r)}`).join('\n')

phase('Review')
const REVIEWER = `YOU ARE A REVIEWER, and your task is to find what is wrong, not to confirm. Round 2's builders have finished; their commits are git log ${TIP}..HEAD in /home/jiachengliu/cryo-wt/e19. READ-ONLY there: do not edit, build or run ctest in the folder, and run no git command that writes. You may copy built binaries from native/build/dev-linux-gcc to a folder of your own under /home/jiachengliu/e19-scratch/runwin/review3/ and run the COPIES (nothing above 5 million cells, at most two runs at a time), and compile small standalone programs there. Return findings with a concrete failure scenario each; a suspicion you could not make concrete goes to not_checked, not to findings.

THE BUILDERS' REPORTS (short form):
${built}`

const reviews = (await parallel([
  () => agent(`${FACTS}

${REVIEWER}

YOUR LENS: the engine. Set lens to "engine: byte identity, threads, the GPU schedule".
(a) P10 in libs/conduction/src/vk/cg_gpu.cpp against ruling 39 and native/shaders/CG_KERNELS.md's determinism invariants: is any exit test, residual-history entry, statistic or iteration count different with a monitor installed; can the sub-chunk path run more or fewer iterations than the coarse chunk (maxIterations not a multiple of 50 or of 10, the fine prefix, CRYO_GPU_CHUNK=uniform and twotier:fine=F,prefix=P with other F); is rr at a sub-boundary read from a copy-out that the fine command buffer really wrote; timestamps; what a SolveCancelled thrown at a sub-boundary leaves behind (device idle? arena reusable? fallbackReason?) and whether the next solve on the same backend is bitwise right; a device failure (submit returns an error) in the middle of the sub-chunks; the non-finite-residual exit with a monitor. Run the copied test binaries on the GB10 and on llvmpipe alone and compare a solve with and without a monitor yourself if the tests leave a gap.
(b) P9 in libs/plate/src/voxelize.cpp, libs/conduction/src/faces.cpp, libs/plate/src/channels/label.cpp, simulate_prep.hpp: is the predicate ever called on a pool thread; can a throw start inside a pool body or before columns.run has joined; does an early break of the blocks leave a partially written mask that anything reads afterwards; are the per-block sums and their combine order unchanged (a changed float sum is a changed byte); do the polls change any iteration order of the DFS or the seed loop; does every caller that now can see a SolveCancelled catch it or let it reach a lane that does (the legacy plate lane, the UI thread's own voxelize callers in app_state and the region editor, the CLIs, scrub and remarchFieldAtStep); what a default-constructed predicate costs in the hot loops.
(c) P8's engine part in libs/plate/src/transient.cpp: the state after a throw inside a step (args.tecFold, args.prevT, the series, the scrub context), ruling 25's shapes, catch(...) anywhere near, and that the completed steps of a cancelled march are bitwise the steps an uncancelled march produces.
(d) GCC 16.1 with -Wall -Wextra -Werror on Windows for the engine files changed in round 2.`, opts('review:engine', 'Review', REVIEW)),

  () => agent(`${FACTS}

${REVIEWER}

YOUR LENS: the worker's lanes. Set lens to "worker lanes: coupled, loop, transient".
Read apps/cryostudio/solver_thread.{hpp,cpp} whole for the coupled lane, the loop lane, the transient lane and the plate-auto lane they copy, with solver_thread_test.cpp. For each lane look for an interleaving of a cancel request, a second submit (same or new token, a coalesced job), a backend preference or injected-backend change during the job, a scrub during or after a cancelled march, and the destructor, that: publishes a cancelled job's result as a completed one; drops an uncancelled job's result; turns a SolveCancelled into a result the user sees (ruling 13) or into std::terminate (a thread that is not the job's own, a noexcept frame, the stage-1 thread of a coupled run); releases the retained memory of a backend another job is using, or does not release after an accepted cancel where the lane's rule says it does; breaks ruling 25's retention rule for marches (what the scrub context is after a cancel in the seed and after a cancel inside step k); leaves the lane's "live" state true forever (the window would say "Cancelling…" forever) or false before the job is really gone; holds a lock across a backend call or a release. Is the loop's sequence cancel (loopCancelSeq_) still honoured together with the token cancel? Does the progress the lanes publish (the solve index, the token it is published under) let the window show a detail line of the wrong run? Then the tests: does each new test fail for the defect it is named for and only for it; is any timing-dependent (a sleep as a condition, a bound that a loaded or a very fast machine breaks)? And the Adaptive executor's arena after a cancel (ruling 43), if the builder touched it. Run copies of the test binaries under load (two at a time, repeated) if you suspect a race, and report the command and the count of runs.`, opts('review:lanes', 'Review', REVIEW)),

  () => agent(`${FACTS}

${REVIEWER}

YOUR LENS: what the user sees, and the probe. Set lens to "the window, the status bar, the keys, the probe, the README".
(a) The run window model and its use (apps/cryostudio/ui/run_window_model.{hpp,cpp}, ui/run_window.cpp, window_app.cpp, ui/status_bar.cpp, ui/transient/transient_panel.cpp, ui/platelab/loop_panel.cpp, ui/builder/builder_canvas.cpp): with reports every 10 iterations on the GPU and solve progress now published by the loop, coupled and transient lanes, can anything shown be untrue: a bar that moves backwards within what it names, a percentage for a run whose number of solves is unknown, a detail line of a solve that belongs to another run or to a finished solve, "Cancelling…" in the status bar or the window for a run that has stopped or forever, "engine ready" while a job is still stopping, an enabled Cancel after the cancel was sent, a notice for the wrong run. Drive the model with a standalone program through sequences across kinds (a sweep's plate point, a loop, a march started right after a cancelled plate run) and print what it says. Is every decision in the ImGui-free model and tested there, and is anything clock-driven except the opening delay and the notice lifetime? Are the Builder's and the Workshop's document keys fed from one value?
(b) The probe's new modes (ruling 41) in apps/cryostudio: for each mode, from which instant to which is "stopped after X ms" taken; can it exit 0 although the cancel did not stop the run (finished by itself, refused, never started, fell back from the GPU, a march that published an uncancelled result); do the plate mode's lines and exit codes still read exactly as at ${TIP} (the Windows session is using them: compare the plate mode's output of a copy of the binary with /home/jiachengliu/e19-scratch/runwin/logs/c2-c-probe-repro-1.log); malformed and conflicting option combinations; with the option absent, is every existing command line byte-identical in output and exit code. Run the modes on copies at small sizes on the CPU and the GB10.
(c) native/apps/cryostudio/README.md as changed: is every sentence true of the code at HEAD (per run kind: what is shown, what Cancel stops and how fast; the keys; the probe's forms and exit codes)? Does it claim a time the lead has not measured?
(d) The source-scan tests (progress_bar_guard, workshop_delete_gate and its sibling, single_solve_note_pin): one concrete edit each that breaks the behaviour and that the scan would not catch.
(e) GCC 16.1 with -Wall -Wextra -Werror and Windows itself for the app files changed in round 2 (format strings, chrono, POSIX-only calls, names that collide with windows.h macros).`, opts('review:ui-probe', 'Review', REVIEW)),
])).filter(Boolean)

const findings = reviews.flatMap(r => r.findings.map(f => ({ lens: r.lens, ...f })))
log(`findings: ${findings.length} (${findings.filter(f => f.severity !== 'minor').length} above minor); reviewers returned: ${reviews.length} of 3`)
if (findings.length === 0) return { stage: 'complete, nothing to fix', builds, reviews, fixed: null }

phase('Fix')
const fixed = await agent(`${FACTS}

YOU ARE THE FIXER, in /home/jiachengliu/cryo-wt/e19 on branch agent/e19/run-window (you are the only one who edits, builds or runs ctest there now; check git status --porcelain is empty first). Three reviewers read round 2 (git log ${TIP}..HEAD). Their findings are below, with the builders' reports.

For each finding, in order of severity: run its probe in the folder (a mutant and the test that should catch it, or the command it names) and say what it printed. If it is real, fix it with a test that fails without the fix (stage your real edit with git add before you restore a mutant with git checkout); if the probe refutes it, say so and change nothing; if the fix needs a decision that is not yours (a user-visible text beyond the plan's "Texts", a change of a contract header beyond ruling 39, a behaviour the rulings do not cover, anything that changes a byte of an uncancelled run), leave it for the lead with the options. A finding that shows a changed byte in an uncancelled run, a std::terminate or a deadlock comes first; if it is in P9 or P10 and cannot be fixed cleanly, apply that step's drop rule (rulings 39, 40): revert the step's commits with git revert (never a reset of pushed history; nothing here is pushed by you) and report it. Keep fixes small and inside the scope of the finding. Group related fixes into a few commits; each message says what and why and ends with the Claude-Session line.

Then the gates on your final HEAD, each logged under /home/jiachengliu/e19-scratch/runwin/logs/ with a name starting "r2-fix-" (never reuse a log name), with the commit, git status --porcelain and the exit code: ninja -C native/build/dev-linux-gcc -j 8; the whole battery (ctest --test-dir native/build/dev-linux-gcc -j 6 --output-on-failure); ctest --test-dir native/build/dev-linux-gcc -L gpu; gpu::cg_monitor on llvmpipe alone (VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json); the mingw cross build (cd native && cmake --preset check-mingw-cross && cmake --build --preset check-mingw-cross -j 8; no new warnings); git diff --stat ${BASE}..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation docs src .github native/libs/core/include/cryo/types.hpp native/libs/app/include/cryo/app/app_state.hpp (must print nothing); and the two identity dumps: cryostudio --open /home/jiachengliu/e19-scratch/probe-0p25mm-nokeys.design.json --plate-use-sample --run-plate --cpu-threads 0 --dump-plate-json <out> must have sha256 5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3, and cryostudio --open /home/jiachengliu/e19-scratch/w3c/probe-0p175mm.design.json --plate-use-sample --run-plate --plate-backend gpu --cpu-threads 0 --dump-plate-json <out> must have sha256 c21d2fe84a9bb3a2f279731f4453f2ff9db17994834e47ef5b099c3830112455. If a gate fails twice for a reason you cannot fix, stop and report both attempts. Run nothing above 5 million cells.

THE BUILDERS' REPORTS (short form):
${built}

THE FINDINGS: ${JSON.stringify(findings)}`, opts('fix', 'Fix', FIXED))
return { stage: 'complete', builds, reviews, fixed }