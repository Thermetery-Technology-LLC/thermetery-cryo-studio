export const meta = {
  name: 'e19-a1-build-part1',
  description: 'E19.a1 part 1: build the alpha spike flow solver (plan steps B0 to B10) on its own branch, review it from two sides, apply the findings; no push',
  phases: [
    { title: 'Build B0-B5', detail: 'skeleton, common kit, geometry, MAC layout, BiCGStab, Poisson wrapper, each with its check', model: 'opus' },
    { title: 'Build B6-B10', detail: 'convection and energy operator, momentum, projection loop, field file, flow mode', model: 'opus' },
    { title: 'Review', detail: 'two independent Opus reviewers: numerics against the plan; determinism, repository rules and Windows', model: 'opus' },
    { title: 'Fix', detail: 'one Opus agent applies the findings and re-runs the checks', model: 'opus' },
  ],
}

const STAGE = {
  type: 'object',
  properties: {
    head: { type: 'string', description: 'full SHA of HEAD at the end' },
    commits: { type: 'array', items: { type: 'string' }, description: 'full SHA and subject of each commit you made, oldest first' },
    tree_clean: { type: 'string', description: 'what git status --porcelain printed at the end' },
    steps: {
      type: 'array',
      items: {
        type: 'object',
        properties: {
          step: { type: 'string' },
          status: { type: 'string', enum: ['done', 'done with a deviation', 'stopped'] },
          check_command: { type: 'string' },
          check_output: { type: 'string', description: 'the lines the check printed that show pass or fail, verbatim' },
          cross_build: { type: 'string', description: 'the mingw cross build of this step: command, exit code, warnings' },
          deviation_or_stop: { type: 'string' },
        },
        required: ['step', 'status', 'check_command', 'check_output', 'cross_build', 'deviation_or_stop'],
      },
    },
    files: { type: 'array', items: { type: 'string' } },
    plan_conflicts: { type: 'array', items: { type: 'string' }, description: 'where the plan, the kickoff and the code disagree; what you did (stop, or a named deviation) and why' },
    numbers: { type: 'array', items: { type: 'string' }, description: 'measured numbers the lead needs now (counts table, orders of accuracy, iteration counts, margins), each with the command that printed it' },
    stopped: { type: 'string', description: 'none, or the step that stopped and why, with both attempts if it failed twice' },
    not_verified: { type: 'array', items: { type: 'string' } },
    notes: { type: 'array', items: { type: 'string' } },
  },
  required: ['head', 'commits', 'tree_clean', 'steps', 'files', 'plan_conflicts', 'numbers', 'stopped', 'not_verified', 'notes'],
}

const REVIEW = {
  type: 'object',
  properties: {
    lens: { type: 'string' },
    verdict: { type: 'string', enum: ['go on to the next build steps', 'go on after fixes', 'do not go on'] },
    findings: {
      type: 'array',
      items: {
        type: 'object',
        properties: {
          severity: { type: 'string', enum: ['blocking', 'should-fix', 'minor'] },
          where: { type: 'string' },
          problem: { type: 'string' },
          failure_scenario: { type: 'string', description: 'concrete input or state, and the wrong number, crash or byte difference it gives' },
          how_checked: { type: 'string', description: 'the command, mutant or reading that shows it' },
          proposed_fix: { type: 'string' },
        },
        required: ['severity', 'where', 'problem', 'failure_scenario', 'how_checked', 'proposed_fix'],
      },
    },
    checked_ok: { type: 'array', items: { type: 'string' } },
    not_checked: { type: 'array', items: { type: 'string' } },
  },
  required: ['lens', 'verdict', 'findings', 'checked_ok', 'not_checked'],
}

const FACTS = `CONTEXT. Cryo Studio is a native C++20 app with a voxel conduction solver for cold plates (repository worktree /home/jiachengliu/cryo-wt/e19). Epic E19 adds resolved single-phase laminar coolant flow. Its first milestone, alpha, is a SPIKE: a test-only prototype that is never merged, built to measure costs before any production code is written (kickoff item E19.a1; measurements a2 to a4 follow). You work on step E19.a1.

READ FIRST, in this order:
1. /home/jiachengliu/e19-scratch/alpha/a1-lead-rulings.md : the lead's rulings. Where they differ from the plan, they win.
2. /home/jiachengliu/e19-scratch/alpha/a1-plan.md : the checked plan, revision 2 (about 1,460 lines). Section 0 holds the ground rules, section 1 the target and the build commands, section 2 the discretization, section 5 the analytic checks, section 6 the run matrix and file formats, section 7 the build order (steps B0 to B17), section 9 the kickoff conflicts the builder must not work around, section 10 the risks.
3. The kickoff, for reference only (it is not in this worktree): /home/jiachengliu/e19-scratch/w3b/PLAN-E19-kickoff-at-268ff533.md ("Numerical method" and the alpha items near line 1155).
The plan's scratch estimators are in /home/jiachengliu/e19-scratch/alpha/scratch/ (est.cpp, duct.cpp, faces.cpp); they are naive references, not code to copy blindly.

WHERE YOU WORK. /home/jiachengliu/cryo-wt/e19, branch agent/e19/e19.a1-prototype, which the lead created from 0824370e682e3b52a1d90b979a89302b69cd7948 (the default-cap commit). Check with git branch --show-current before you write anything; if it is another branch, stop. All spike sources go under native/spikes/e19_alpha/. The only edit outside it is the option block in native/CMakeLists.txt (plan 1.2). Build folders: native/build/e19-alpha and native/build/e19-alpha-mingw (plan 1.3). Do NOT build in, clean or reconfigure native/build/dev-linux-gcc or native/build/check-mingw-cross. Run outputs and scratch files go under /home/jiachengliu/e19-scratch/alpha/runs/ (not into the repository).

HARD RULES (the rulings file has the full list).
- Nothing under native/libs, native/apps, native/tests, validation/, src/ or docs/ changes. No golden, fixture, .sha256 file, pin or engine version changes. No tolerance is added to make a check pass.
- Commit after every build step, on this branch, each message ending with the line
  Claude-Session: https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K
  Never push. Never amend, rebase or stash. Never touch another branch.
- A check of the plan that cannot pass as written, or a place where the plan, the kickoff and the code disagree: stop that step and report both sides. Do not weaken a check, and do not work around a disagreement. A named, small deviation that keeps the check's intent is allowed only when you say exactly what and why in your report. A step that fails twice is a stop, with both attempts reported.
- Never stop a process by a name pattern (no pkill -f, no killall); only your own process by its id.
- The code must be warning-free under -Wall -Wextra -Werror with GCC 13 here and must also compile under GCC 16.1 on Windows, which the mingw cross build (GCC 13) only partly predicts: no unused variable in any #if branch, exact format-string types, no signed and unsigned comparison, no possibly-uninitialised variable.
- Determinism is the point of half of this spike: follow plan section 0 exactly (fixed 256-block reductions, gathers not scatters inside parallel loops, no chrono, rand or hardware_concurrency in anything that feeds a compared output, compared files free of paths and widths).
- Report only what a command printed. An estimate is called an estimate.`

phase('Build B0-B5')
const s1 = await agent(`${FACTS}

YOUR TASK: build plan steps B0 to B5 (section 7), in order, each with its check and a commit.
- B0: the option block, native/spikes/e19_alpha/CMakeLists.txt, main.cpp printing usage and --version, README.md. The branch already exists; make no worktree. Check as the plan says (option OFF lists no e19_alpha target; ON builds; the mingw cross configure and build work; git diff --stat touches only native/CMakeLists.txt and native/spikes/).
- B1: common.hpp/.cpp and check v1.
- B2: geometry.hpp/.cpp, the geometry mode, and the counts table of plan 2.2 (exact) with the port faces of 2.3.
- B3: mac.hpp/.cpp and its checks.
- B4: bicgstab.hpp/.cpp and check v2.
- B5: poisson.hpp/.cpp and checks v3 and v4.
From B1 on, every step's check includes the mingw cross build of the target with no warning.
If the counts table of 2.2 does not match what voxelize gives (the plan's table comes from an analytic mask, see its section 11), that is a finding, not a failure of yours: report the real counts with the command, explain the difference if you can, and go on with the real counts unless the difference shows a geometry error.
Return the report. Put every number the lead needs now into "numbers".`, { label: 'build:B0-B5', phase: 'Build B0-B5', schema: STAGE, model: 'opus', effort: 'high' })
if (!s1 || (s1.stopped && s1.stopped.toLowerCase() !== 'none' && !s1.stopped.toLowerCase().startsWith('none'))) return { s1, s2: null, reviews: [], fixed: null }

phase('Build B6-B10')
const s2 = await agent(`${FACTS}

YOUR TASK: build plan steps B6 to B10 (section 7), in order, each with its check and a commit. An earlier agent built B0 to B5 and committed them on this branch; its report is below. Read its code first (native/spikes/e19_alpha/), build it (plan 1.3) and re-run its checks (check --which v1,v2,v3,v4) before you add anything; if one fails, stop and report.
- B6: convection.hpp (the limiter kernel) and energy.hpp/.cpp (the operator of plan 3.1, assembled for given fluxes and walls, wall sums as gathers), check v5.
- B7: momentum.hpp/.cpp (assembly of plan 2.5, the steady residual, projectStartField as step 0), check v12 and the two other conditions of the step.
- B8: projection.hpp/.cpp (the pseudo-step loop of 2.6, the stall flag, plateau stop and classification of 2.10 as ruled in item 17 of the rulings, the history writer, probes, mass checks), checks v6 and v7, and V8 on V7's runs.
- B9: fieldio.hpp/.cpp, check v9.
- B10: the flow mode on the generated plates; the F1-like run and the serp cpm 2 run at SP3 end with a status; V8; V11 for the flow half; momFloorMargin recorded in README.md.
Every step's check includes the mingw cross build of the target with no warning.
V7 (the straight-bore Poiseuille check against the 2-D discrete solution and the Richardson value) is the physics gate of this stage. If it does not pass, find the cause in the discretization; do not adjust its tolerance.
Runs for the checks are short; if one takes more than 30 minutes, stop it by its process id and report.
Return the report. Put every number the lead needs now into "numbers" (orders of accuracy, the V7 values, pseudo-steps and BiCGStab and PCG iteration counts of the B10 runs, momFloorMargin).

THE B0-B5 REPORT: ${JSON.stringify(s1)}`, { label: 'build:B6-B10', phase: 'Build B6-B10', schema: STAGE, model: 'opus', effort: 'high' })
if (!s2) return { s1, s2: null, reviews: [], fixed: null }

phase('Review')
const REVIEW_COMMON = `${FACTS}

YOU ARE A REVIEWER, not a builder. Two agents have built plan steps B0 to B10 on the branch (reports below). Before more machine time is spent (a calibration campaign of hours comes next, and measurements that an owner will use to decide the design), you look for what is wrong. Assume the builders' checks can pass while the code is wrong.
Work read-only in the repository: change no file there, make no commit, do not rebuild in native/build/e19-alpha (it is current; you may run the built binary native/build/e19-alpha/spikes/e19_alpha/e19_alpha or wherever the target lands, with outputs under your own folder). For a mutant or an experiment, copy native/spikes/e19_alpha to your own folder and build the copy there with the compile and link commands of the real target (ninja -C native/build/e19-alpha -t commands e19_alpha), output in your folder. Another reviewer works at the same time; keep your runs short and say which numbers were taken under load.
A finding needs a concrete failure scenario and how you checked it. Give the fix you propose. Do not report style.

THE B0-B5 REPORT: ${JSON.stringify(s1)}

THE B6-B10 REPORT: ${JSON.stringify(s2)}`

const reviews = (await parallel([
  () => agent(`${REVIEW_COMMON}

YOUR LENS: NUMERICS. Your folder: /home/jiachengliu/e19-scratch/alpha/review1/numerics/.
Read plan sections 2 and 5 and the code of geometry, mac, bicgstab, poisson, convection, energy, momentum, projection. Check that the code is the discretization the plan states: the staggered layout and face control volumes; the signs and the upwind choice of every convective flux, the lateral ones included; the wall ghost (the factor 2 mu dx) and the staircase rule; the inflow and the outflow fold; the Poisson wrapper's right-hand side sign and scaling and the pressure and velocity corrections of the incremental projection; the deferred correction and the limiter in division-free form; the BiCGStab recurrences, the breakdown guards and the true-residual exit; the steady residual and its normalisation; the stall, plateau and classification logic; the mass bookkeeping. Then test the checks themselves: for each of V3, V4, V5, V7 and V12 make at least one mutant that a correct check must catch (a flipped lateral flux sign, a wrong wall factor, a first-order stencil where second order is claimed, a missing 1/dtau scaling, an off-by-one in the outflow fold) and say whether the check failed on it. A check that passes on a wrong operator is a blocking finding. Also run one independent test of your own that the plan does not have (for example a rotated bore: the same Poiseuille case along another axis must give the same numbers; or a mirror-symmetric case must give a mirror-symmetric field to round-off).`, { label: 'review:numerics', phase: 'Review', schema: REVIEW, model: 'opus', effort: 'high' }),
  () => agent(`${REVIEW_COMMON}

YOUR LENS: DETERMINISM, REPOSITORY RULES AND WINDOWS. Your folder: /home/jiachengliu/e19-scratch/alpha/review1/determinism/.
(a) Determinism: read every loop that feeds a compared output. Find any sum that is not the fixed 256-block reduction, any scatter-add or shared write inside a parallel loop, any dependence on thread width, pointer values, iteration order of an unordered container, uninitialised padding in a written struct, or a path, width, time or SHA in a compared file. Then test it: run the flow mode on a small case (serp cpm 2 or the bore) at --threads 1 with CRYO_HOST_THREADS=1, at --threads 3, 8 and the default width, three times each, and compare every compared output file byte for byte; do the same for the checks' outputs where they write files. A difference is a blocking finding: keep the files.
(b) Repository rules: git diff --stat 0824370e682e3b52a1d90b979a89302b69cd7948 HEAD must touch only native/CMakeLists.txt and native/spikes/e19_alpha/; with the option OFF a configure in a folder of your own (cmake --preset dev-linux-gcc -B <your folder>, configure only) shows no e19_alpha target and the same test count as before (313); no chrono, rand, hardware_concurrency or atomics where the plan forbids them (grep, then read each hit); every commit message ends with the Claude-Session line; nothing was pushed (git ls-remote --heads origin agent/e19/e19.a1-prototype prints nothing).
(c) Windows: read the code as GCC 16.1 with -Wall -Wextra -Werror on mingw would: maybe-uninitialized, unused variables in #if branches, signed and unsigned comparisons, format strings with size_t or int64_t, min and max macros from windows.h, text-mode file output that would write CRLF (every compared file must be binary mode), long is 32 bits on Windows (any long, any %ld, any strtol on a 64-bit count is a bug there), path separators, and the --rss-file code. Run the mingw cross build of the target yourself in a folder of your own if you can do so without touching native/build/e19-alpha-mingw; otherwise read its last log.`, { label: 'review:determinism', phase: 'Review', schema: REVIEW, model: 'opus', effort: 'high' }),
])).filter(Boolean)

const findings = reviews.flatMap(r => r.findings)
if (findings.length === 0) return { s1, s2, reviews, fixed: s2 }

phase('Fix')
const fixed = await agent(`${FACTS}

YOUR TASK: apply review findings to plan steps B0 to B10, which two agents built on this branch and two reviewers have read. Their results are below. Build the branch first (plan 1.3) and re-run check --which v1,v2,v3,v4,v5,v6,v7,v9,v12 so that you know the state you start from.
- Apply every blocking and should-fix finding, and each minor one unless it is wrong or outside steps B0 to B10. Check each finding yourself before you act on it (reproduce the reviewer's command or mutant where one is given). If a finding is wrong, do not apply it and say why with evidence.
- Where a reviewer showed that a check passes on a wrong operator, strengthen the check so that the reviewer's mutant fails it, and say so. Never loosen a check.
- A finding whose fix would change the plan (not only the code) is not yours to decide: report it in plan_conflicts with both sides.
- After the fixes: rebuild, the mingw cross build with no warning, every check again, the B10 runs again, and the width comparison (flow mode on serp cpm 2 at --threads 1 with CRYO_HOST_THREADS=1 and at the default width: compared outputs byte-identical). New commits only, each ending with the Claude-Session line. Never push.
In "steps" give one entry per finding (step = the finding's place, status done or stopped, deviation_or_stop = applied, not applied with the reason, or needs the lead), and then one entry per re-run check. Put the numbers of the re-run B10 runs into "numbers".

THE B0-B5 REPORT: ${JSON.stringify(s1)}

THE B6-B10 REPORT: ${JSON.stringify(s2)}

THE REVIEWS: ${JSON.stringify(reviews)}`, { label: 'fix:B0-B10', phase: 'Fix', schema: STAGE, model: 'opus', effort: 'high' })
return { s1, s2, reviews, fixed }
