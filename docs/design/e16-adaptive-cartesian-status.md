# E16 adaptive Cartesian — status and evidence

Kickoff: [PLAN-E16-kickoff.md](../PLAN-E16-kickoff.md).
UI audit: [e16-ui-adaptation.md](e16-ui-adaptation.md).

Direction accepted 2026-10-31: Adaptive as the production direction, with an explicit
Uniform/manual override preserving the existing voxel solver and user-selected size.
Implementation is UNSTARTED. Native-first execution is the proposed sequence. Both applications
follow the Apache publication intent; this is not a return to the former closed-native policy.

This record distinguishes source inspection from executable evidence. No adaptive implementation,
performance experiment, numerical test, full gate battery or UI acceptance test was run for this
planning change. No phase gate is closed. Phase η prepares adoption; the final UI audit remains
phase θ prerequisite before promoting Adaptive for new projects. The θ code audit is recorded;
its implementation and usability acceptance tests have not started.

## Milestone ledger

| Phase | Scope | State | Verified evidence / required next evidence |
| --- | --- | --- | --- |
| α | Physical model, schema, compatibility and capabilities | NOT STARTED | Source seams inspected; requires reviewed schema, preservation tests, legacy byte-regression and capability inventory. |
| β | Geometry-driven adaptive representation/preview | NOT STARTED | No adaptive hierarchy found in the inspected solver. Requires prototype topology, fragment, alignment, diagnostics and determinism evidence. |
| γ | CPU steady operator, materials/contact | NOT STARTED | Existing uniform operator inspected only. Requires analytical/manufactured, coarse/fine patch, conservation, contact and CPU replay tests. |
| δ | Automatic refinement/resolution evidence | NOT STARTED | No adaptive estimator qualified. Requires deterministic refinement and independent convergence/offset evidence. |
| ε | Channel and plate/coolant-loop integration | NOT STARTED | Existing grid-index coupling and injected station evaluator inspected. Requires per-mode conservative physical-patch adapter tests. |
| ζ | Fixed-mesh transient | NOT STARTED | Existing orchestrator refusals inspected. Requires capacity/energy/time-space convergence and replay tests for the declared adaptive subset. |
| η | Performance, packaging, adoption readiness | NOT STARTED | No adaptive resource measurements. Requires agreed workload budgets, dependency/package checks and readiness review; final UI audit still required. |
| θ | UI integration, workflow acceptance, default adoption | NOT STARTED | Source audit recorded in `e16-ui-adaptation.md` against CAD PR #83. Requires the task matrix, numerical-display review, app/CLI regression evidence and η readiness before default promotion. |

## Read-only audit evidence — 2026-10-31

Commands below inspect source only. Their successful execution is not a numerical gate result.
Paths are repository-relative so another reviewer can reproduce the inspection from the root.

| Command / inspected source | Observation |
| --- | --- |
| `rg --files -g '*E16*' -g '*e16*' -g '!native/third_party/**' -g '!native/build/**'` before adding this plan | No previous E16-named files found. |
| `rg -n -i '\bE16\b\|e16/' docs native/libs native/apps/cryostudio src` before adding this plan | No prior E16 references found in the searched source/documentation. |
| `Get-Content docs/PLAN-E13-kickoff.md` | P3 recorded a future non-uniform/octree grid; that ledger entry was not evidence of implemented adaptation. |
| `Get-Content native/libs/conduction/include/cryo/conduction.hpp` | One `dx`, regular dimensions/full-grid fields; optional per-cell conductivity/contact and capacity primitives. |
| `Get-Content native/libs/plate/src/simulate_prep.hpp` | Source bodies support specified steady uniform-h/channel compositions; IHS/TEC/solve-for/pool/bath restrictions remain explicit. |
| `Get-Content native/libs/plate/src/transient.cpp` during preceding backend audit | Channel and source-body transients explicitly refused; existing transient capabilities must not be overclaimed. |
| `rg -n -i 'adaptive\|octree\|cartesian\|non.uniform\|multigrid\|amr' native/libs/conduction --glob '!*.json'` during preceding backend audit | Implemented multigrid is GPU preconditioning of the assembled problem, not adaptive physical cells. |
| `rg -n 'runPlateLoopWith\|PlateLoopStationEvaluator' native/libs/coupled/include/cryo/coupled/plate_loop.hpp` | Existing injected evaluator is an integration seam for new plate implementations. |
| `Get-Content native/libs/core/src/design_file.hpp` | Document-preserving v5 reader/writer contracts and typed plate views require additive migration care. |

The source snapshot contains ongoing geometry/UI work. The implementation PRs must record their
actual base revision and repeat any affected capability inspection. This planning record does
not claim all observations are immutable across future branches.

## PR split and UI-audit disposition — 2026-10-31

The planning PR targets `main` at `2db65c7e48ea9d17dbef3912674777ade1401dda` independently
of documentation/publication PR #82 and CAD PR #83. The UI audit pins the CAD source at
`554c66003d3fd1c10205e3e287036e15b7e31e80`; new CAD files are linked to that commit so the
audit remains reviewable before #83 merges. The audit justifies a separate θ phase while
placing shared contracts in α and incremental field adapters in γ, ε and ζ. η alone cannot
authorize default promotion. No adaptive implementation is included in any of these three PRs.

Planning adversarial review found two ambiguities and both were corrected before this update:
the new-project default is explicit (development/qualification opt-in precedes production
adoption; eligible new projects persist Adaptive after η and θ), and implementation lanes may
overlap so θ workflow delivery can support η measurements. Final gate order is η [F] then θ [F].
These are planning-review dispositions, not completed implementation or acceptance gates.

## Gate evidence template

Before closing any phase [F], replace its NOT STARTED state with evidence containing:

- Exact source revision, phase/capability subset, commands, environment and result artifacts.
- Analytical/reference provenance and uncertainty; qualified tolerances and normalization.
- Geometry/topology, energy/conservation and determinism results, including explicit failures.
- Resource measurements where relevant, separated into preprocessing, assembly and solve costs.
- Adversarial-review findings, fixes or explicitly accepted deviations.
- Remaining unsupported modes and the UI/CLI behavior that prevents silent substitution.

The kickoff's 1% slab, 2% average-rise, 5% finite-area-peak and 0.1% energy/coupling values are
PROVISIONAL targets. They are not passed checks, universal accuracy claims or certified error
bars. Qualify case definitions, reference uncertainty, dimensional floors and tolerances before
using them to judge an implementation. Legacy canonical regression remains a separate gate.

Local compilation and ctest are the native gates of record; affected web work runs its required
local correctness battery. GPU changes require the repository's local GPU gates. Do not trigger
cloud CI or add automatic CI triggers as part of this plan.
