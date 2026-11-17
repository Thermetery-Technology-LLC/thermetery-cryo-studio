# E18 plate authoring — status and evidence

Kickoff: [PLAN-E18-kickoff.md](../PLAN-E18-kickoff.md).
Specs: [docs/specs/](../specs/README.md), with the [Software plan](../specs/plan/software-plan.md)
and the [reference-case sheet](../specs/plan/reference-case-ansys-twin.md).

E18 opened on 2026-11-17 under the owner's instruction to execute the phase-1 and phase-2 plan with
coding agents. No step has been built. Every row below carries command-verified evidence (a ctest
name with its pass line, a vitest count, a byte or SHA comparison read from a run on the build
machine), never a report copied from a pull request. Header diffs to the [F]-owned contract headers
are listed in the kickoff's E18-F1 table, not here.

Build machine: Linux aarch64, GCC 13.3, CMake 3.28, Ninja 1.11, Node 22.22, native preset
`dev-linux-gcc`. `_WIN32` code is only compile-checked here; `release.ps1`, `run-gpu-gates.ps1` and
the `native-msvc` check run on the owner's Windows machine before anything merges to main; web
goldens regenerated here are re-minted on win32/node24 before main. Integration branch:
`agent/e17-e18-integration`.

States: NOT STARTED, IN PROGRESS, IN REVIEW, MERGED (into the integration branch), BLOCKED. A row
leaves NOT STARTED only with a dated entry in the evidence log. Merging to main is the owner's.

## Baseline

Main at `195252e`, recorded before any E17 or E18 change.

| Gate | Command | Result |
| --- | --- | --- |
| Native ctest (`dev-linux-gcc`) | `ctest --test-dir native/build/dev-linux-gcc --output-on-failure` | 242 of 243 pass in 79 s, GPU-labelled tests included. One recorded baseline exception: `plate::adaptive_channels` fails before any change with "Curved channel section is nonconvex; branch/pocket topology is unqualified". |
| Web gates | `npm run gates:web` | PASS on main at `195252e` (exit 0, 908 s). Typecheck and lint clean; vitest 135 files, 2069 tests passed; `goldens:check` reports all 48 goldens match, 17 byte-identical and 31 through the off-environment tolerance gate (linux/node22 against win32/node24). `npm ci` installed the dependencies from the lockfile without changing it. Log kept on the build machine at `/home/jiachengliu/cryo-baseline/gates-web.log`. |

## Milestone ledger

| Step | Scope | Tier | State | Verified evidence |
| --- | --- | --- | --- | --- |
| 2B.1 | α · Port frame fix, both engines | [O] | NOT STARTED | — |
| 2B.2 | α · Ports follow the plate | [O] | NOT STARTED | — |
| 2B.3 | α · Probe and box sizing | [O] | NOT STARTED | — |
| 2B.4 | α · Viewport tools and overlay | [O] | NOT STARTED | — |
| 2B.5 | α · Checks and Channels card | [O] | NOT STARTED | — |
| 2B.6 | α · Web warning, docs, manual pass | [S] | NOT STARTED | — |
| 2C.1 | β · Measurement module | [O] | NOT STARTED | — |
| 2C.2 | β · Uniform integration and codes | [O] | NOT STARTED | — |
| 2C.3 | β · Adaptive integration | [O] | NOT STARTED | — |
| 2C.4 | β · Headless fixture and e2e | [O] | NOT STARTED | — |
| 2C.5 | β · Battery, timing, docs | [O] | NOT STARTED | — |
| 2C.6 | β · Hand-off check with 2D | [O] | NOT STARTED | — |
| 2D.1 | γ · Duct module | [O] | NOT STARTED | — |
| 2D.2 | γ · Momentum rewrite | [O] | NOT STARTED | — |
| 2D.3 | γ · h field and transition | [O] | NOT STARTED | — |
| 2D.4 | γ · Result plumbing | [O] | NOT STARTED | — |
| 2D.5 | γ · Self-golden | [O] | NOT STARTED | — |
| 2D.6 | γ · Re-pins and qualification | [O] | NOT STARTED | — |
| 2D.7 | γ · UI, release notes, docs, review | [O] | NOT STARTED | — |
| 2A.1 | δ · Generator core | [O] | NOT STARTED | — |
| 2A.2 | δ · File block and lowering | [O] | NOT STARTED | — |
| 2A.3 | δ · Create, apply and carry | [O] | NOT STARTED | — |
| 2A.4 | δ · Native UI | [O] | NOT STARTED | — |
| 2A.5 | δ · Web preservation | [O] | NOT STARTED | — |
| 2A.6 | δ · End-to-end gate and docs | [O] | NOT STARTED | — |
| 2E.1 | ε · RunRecord module | [O] | NOT STARTED | — |
| 2E.2 | ε · Fingerprints | [O] | NOT STARTED | — |
| 2E.3 | ε · Recording and persistence (2E-a) | [O] | NOT STARTED | — |
| 2E.4 | ε · History UI (2E-a) | [O] | NOT STARTED | — |
| 2E.5 | ε · SweepRunner (2E-b) | [O] | NOT STARTED | — |
| 2E.6 | ε · Sweep window | [O] | NOT STARTED | — |
| 2E.7 | ε · Headless sweep and docs | [O] | NOT STARTED | — |
| 2F.1 | ζ · Issue extraction and shared constant | [O] | NOT STARTED | — |
| 2F.2 | ζ · Panel model | [O] | NOT STARTED | — |
| 2F.3 | ζ · Authoring renderer | [O] | NOT STARTED | — |
| 2F.4 | ζ · Custom-fluid editor | [O] | NOT STARTED | — |
| 2F.5 | ζ · Property preview | [O] | NOT STARTED | — |
| 2F.6 | ζ · Results, plot and Apply | [O] | NOT STARTED | — |
| 2F.7 | ζ · Web note (separate PR) | [S] | NOT STARTED | — |
| 2F.8 | ζ · Docs, review, walkthrough | [O] | NOT STARTED | — |
| V1 | Validation · Reference case: sheet, STL and test matrix | Owner | NOT STARTED | — |
| V2 | Validation · ANSYS twin: 8 pressure-drop and 3 load points | Owner (ANSYS engineer) | NOT STARTED | — |
| V3 | Validation · Predict bridge into the harness's predicted CSVs | [O] | NOT STARTED | — |
| V4 | Validation · First comparison, today's model against the twin | [O], owner reads | NOT STARTED | — |
| V5 | Validation · Twin comparison with the corrected model (gate 2, first pass) | [O], owner reads | NOT STARTED | — |
| V6 | Validation · Bench pack with predictions filed in advance | [O] | NOT STARTED | — |
| V7 | Validation · Bench campaign (gate 2, final) | Owner and the rig | NOT STARTED | — |

## Evidence log

Each step appends one dated subsection here when it has evidence, headed
`### <step ID> — <date>`. It names the branch, the base commit and the pull request, then lists
every command it ran with the output that proves the row (pass lines, counts, byte or SHA
comparisons), and says which gates were not run here and why. Entries are append-only; a later
correction is a new entry.
