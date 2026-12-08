# E19 resolved single-phase coolant flow — status and evidence

Kickoff: [PLAN-E19-kickoff.md](../PLAN-E19-kickoff.md). Plan ledger: [PLAN-v2.md](../PLAN-v2.md),
amendments "2026-12-08 — E19 adopted: resolved single-phase laminar coolant flow (F2-SP)" and
"2026-12-08 — the default voxel caps rise (ruled, not built)".

E19 was adopted on 2026-12-08. Nothing has been built or run, and no baseline has been recorded:
every row below is NOT STARTED. A row leaves NOT STARTED only with a dated entry in the evidence log
that carries command-verified evidence (a ctest name with its pass line, a byte or SHA comparison,
a timing or peak RSS read from a run on the named machine), never a report copied from a pull
request. Diffs to the [F]-owned contract headers are listed in the kickoff's E19-F1 table, not
here.

Build machine of record: Linux aarch64, preset `dev-linux-gcc` (D-E19-18). The owner's Windows
machine is the other supported build: byte pins minted on Linux aarch64 await confirmation there,
and nothing is re-minted on Windows. Evidence from an unsupported machine, such as a cloud x86-64
container, names that machine and is not evidence of record. Integration branch:
`agent/e19-integration`, not yet created.

States: NOT STARTED, IN PROGRESS, IN REVIEW, MERGED (into the integration branch), BLOCKED.
Merging to main is the owner's.

## Baseline

Not recorded. Before α's first measurement, the native battery is run on the build machine at the
commit α starts from, and its result is entered here.

## Prerequisite outside E19

| Step | Scope | State | Verified evidence |
| --- | --- | --- | --- |
| CAP | Default voxel caps raised natively to 5,000,000 solid and 10,000,000 total cells, with a repeat-run byte test above 600,000 cells, the generated-plate void-check fix and the test re-pins (PLAN-v2 amendment of 2026-12-08). G9's 1/4 mm level (E19.k2) needs it, or both cap overrides. | NOT STARTED | — |

## Milestone ledger

| Item | Scope | Tier | State | Verified evidence |
| --- | --- | --- | --- | --- |
| E19.a1 | α · Prototype | [O] | NOT STARTED | — |
| E19.a2 | α · Cost measurements | [O] | NOT STARTED | — |
| E19.a3 | α · Seam measurement | [O] | NOT STARTED | — |
| E19.a4 | α · Steadiness map | [O] | NOT STARTED | — |
| E19.a5 | α · Re-baseline and review | [F] | NOT STARTED | — |
| E19.b1 | β · Contract types | [O] | NOT STARTED | — |
| E19.b2 | β · JSON, persistence and the user mutator | [O] | NOT STARTED | — |
| E19.b3 | β · Refusal arms | [O] | NOT STARTED | — |
| E19.b4 | β · Admission, port faces and dormant wiring | [O] | NOT STARTED | — |
| E19.b5 | β · Contract review and absent-path proof | [F] | NOT STARTED | — |
| E19.g1 | γ · Shared reductions | [O] | NOT STARTED | — |
| E19.g2 | γ · BiCGStab | [O] | NOT STARTED | — |
| E19.g3 | γ · Poisson path | [O] | NOT STARTED | — |
| E19.g4 | γ · MAC structures | [O] | NOT STARTED | — |
| E19.g5 | γ · Solver-contract review | [F] | NOT STARTED | — |
| E19.d1 | δ · Projection solver | [O] | NOT STARTED | — |
| E19.d2 | δ · Post-pass hook | [O] | NOT STARTED | — |
| E19.d3 | δ · Hydrodynamic verification | [O] | NOT STARTED | — |
| E19.d4 | δ · Numerics and gate review | [F] | NOT STARTED | — |
| E19.e1 | ε · `PlateSimResult::flow` | [O] | NOT STARTED | — |
| E19.e2 | ε · Canonical dump | [O] | NOT STARTED | — |
| E19.e3 | ε · Self-golden | [O] | NOT STARTED | — |
| E19.e4 | ε · VTK, stamp, history, cancel | [O] | NOT STARTED | — |
| E19.e5 | ε · Output review | [F] | NOT STARTED | — |
| E19.z1 | ζ · Field view | [O] | NOT STARTED | — |
| E19.z2 | ζ · Streamlines | [O] | NOT STARTED | — |
| E19.z3 | ζ · Opt-in control | [O] | NOT STARTED | — |
| E19.z4 | ζ · Results readout | [O] | NOT STARTED | — |
| E19.z5 | ζ · UI review | [F] | NOT STARTED | — |
| E19.h1 | η · Second table | [O] | NOT STARTED | — |
| E19.h2 | η · Energy solve | [O] | NOT STARTED | — |
| E19.h3 | η · Info diagnostics | [O] | NOT STARTED | — |
| E19.h4 | η · Energy review | [F] | NOT STARTED | — |
| E19.t1 | θ · In-place seam | [O] | NOT STARTED | — |
| E19.t2 | θ · Projection and ledgers | [O] | NOT STARTED | — |
| E19.t3 | θ · Monolithic oracle | [O] | NOT STARTED | — |
| E19.t4 | θ · Coupled golden | [O] | NOT STARTED | — |
| E19.t5 | θ · Seam review | [F] | NOT STARTED | — |
| E19.i1 | ι · FlowFieldCache | [O] | NOT STARTED | — |
| E19.i2 | ι · Injection points | [O] | NOT STARTED | — |
| E19.i3 | ι · Lift refusals | [O] | NOT STARTED | — |
| E19.i4 | ι · Reuse review | [F] | NOT STARTED | — |
| E19.k1 | κ · VC-1 example and TW-R runs | [O] | NOT STARTED | — |
| E19.k2 | κ · Grid study and report | [O] | NOT STARTED | — |
| E19.k3 | κ · Documents | [S] | NOT STARTED | — |
| E19.k4 | κ · Phase-wide adversarial review | [F] | NOT STARTED | — |

## Rulings still open at gates

| Gate | Open for the owner |
| --- | --- |
| α | D-E19-3 thresholds; the D-E19-16 envelope (run time and memory); the value of the fluid-cell admission cap and the name CFD_FLUID_CELLS_EXCEEDED (D-E19-19); the published VC-1 flow step (D-E19-14); projection or SIMPLEC (D-E19-6); each contingency (monolithic seam, Poisson coarse correction or multigrid). |
| θ | Whether the monolithic seam contingency applies (D-E19-7). |
| κ | Whether to re-open the Poisson contingency for the 1/4 mm level; accept or reject the value case. |

## Evidence log

No entries.
