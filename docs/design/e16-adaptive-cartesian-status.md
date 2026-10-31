# E16 adaptive Cartesian — status and evidence

Kickoff: [PLAN-E16-kickoff.md](../PLAN-E16-kickoff.md).
UI audit: [e16-ui-adaptation.md](e16-ui-adaptation.md).

Direction accepted 2026-10-31: Adaptive as the production direction, with an explicit
Uniform/manual override preserving the existing voxel solver and user-selected size.
Implementation is IN PROGRESS on `codex/e16/alpha`. Native-first execution is underway. Both applications
follow the Apache publication intent; this is not a return to the former closed-native policy.

This record distinguishes the original source audit from the implementation evidence below.
The initial compatibility/field adapter and Cartesian partition primitive are implemented;
an adaptive plate thermal solve is not yet available. No phase [F] gate is closed. Phase η and
phase θ acceptance remain prerequisites before promoting Adaptive for eligible new projects.

## Milestone ledger

| Phase | Scope | State | Verified evidence / required next evidence |
| --- | --- | --- | --- |
| α | Physical model, schema, compatibility and capabilities | IN PROGRESS | Version-1 optional schema, persistence/history/lowering, web preservation and early refusals tested; Uniform physical field adapter plus structured preparation and revision-scoped job contracts implemented. Three Uniform baselines recorded. Full physical assignment and application wiring, broader baselines and final gate remain open. |
| β | Geometry-driven adaptive representation/preview | IN PROGRESS | Deterministic Cartesian box partition and explicit face patches tested. No STL classifier, cut cells, material/contact ownership or CAD topology qualification yet; see `e16-adaptive-mesh.md`. |
| γ | CPU steady operator, materials/contact | IN PROGRESS | Box-only hybrid HMM candidate passes affine coarse/fine, material/contact, independent heat-balance, SPD and three-level manufactured checks. Not integrated with CAD or plate orchestration; broader numerical/resource qualification and final gate remain open. |
| δ | Automatic refinement/resolution evidence | NOT STARTED | No adaptive estimator qualified. Requires deterministic refinement and independent convergence/offset evidence. |
| ε | Channel and plate/coolant-loop integration | NOT STARTED | Existing grid-index coupling and injected station evaluator inspected. Requires per-mode conservative physical-patch adapter tests. |
| ζ | Fixed-mesh transient | NOT STARTED | Existing orchestrator refusals inspected. Requires capacity/energy/time-space convergence and replay tests for the declared adaptive subset. |
| η | Performance, packaging, adoption readiness | IN PROGRESS | Three small Uniform workloads have fixed inputs/binary/output identities and qualified single-run observations. No Adaptive performance comparison or accepted workload budget yet; larger/curved cases, packaging and readiness remain open. |
| θ | UI integration, workflow acceptance, default adoption | IN PROGRESS | Mode selector, unavailable-Adaptive disclosure, explicit Uniform recovery/history and Uniform physical-field adapter implemented. Live recovery/undo/redo checked. Adaptive viewers, complete task matrix and η readiness remain open. |

## First implementation increment — 2026-10-31

Parent: local integration `413c31b6bb824b0491745dd1a6da80d0cead4231`, which preserves the three
independent review branches for PRs #82–#84. Tests below ran against the implementation working
tree after the final source rebuild, with the build's parent stamp `413c31b`. No cloud workflow
was dispatched. Contract detail: [e16-alpha-contracts.md](e16-alpha-contracts.md).

| Check | Executed evidence |
| --- | --- |
| Native Release build | GCC 16.1.0, CoolProp enabled, strict warnings; final full build passed. Toolchain at `C:/cryo-toolchain`, existing build `native/build/dev-w64devkit`. |
| Full native non-GPU suite | `ctest --test-dir native/build/dev-w64devkit --output-on-failure -LE gpu --parallel 8`: 209 enabled tests passed, 0 failed, 35.26 seconds. Log: `native/build/dev-w64devkit/e16-alpha-cpu.log`. |
| New native regressions | `cpu::adaptive_mesh`, `plate::discretization`, `app::plate_field_view` pass; extended app-state, worker, coupled/loop, panel-model and CLI-input tests pass in the full suite. |
| Local GPU gates | `scripts/native/run-gpu-gates.ps1 -BuildDir native/build/dev-w64devkit -OutDir native/build/dev-w64devkit/e16-alpha-gpu`: 18 passed, 0 failed/skipped, 20.36 seconds. Report: `gpu-413c31b.json` in that directory. |
| Shader freshness | 27 checks disabled by the existing `CRYO_GLSLANG=OFF` configuration. No shader or committed SPIR-V changes in this increment. |
| Live native workflow | Loaded sample plate; selected Adaptive and read unavailable disclosure; used Uniform/manual recovery; original 1 mm manual size returned. Ctrl+Z restored Adaptive and Ctrl+Y restored Uniform. Verification window closed afterward. |
| Full web correctness battery | `gates:web` exited 0: typecheck and lint passed; 134 files / 2,065 tests passed in 749.18 seconds; all 48 golden fixtures match. No engine-version or fixture changes. |
| Web focused follow-up | The later fixture-case propagation/refusal amendment passed typecheck/lint and 182 tests in seven focused files, including four added case-runner cases. The full-suite count above predates those four cases; they are not claimed as part of that full run. |
| Dependency setup | Checkout lacked web dependencies; pinned `npm ci` provisioned them. `package.json` and `package-lock.json` are unchanged. No `npm install` was run. |

Adversarial review covered native/web policy preservation and execution refusals, field storage
and one-sided probing, and the partition primitive. Fixed findings: integral JSON-number
spelling consistency; pre-property coupled/loop/worker guards; embedded-geometry lowering test
using its real load path; stable diagnostic tie-breaking; preserved outer mesh endpoints;
finite positive face areas; and collapsed interior world faces in the Uniform adapter.

The partition tests establish box partition volume/face accounting and face-neighbour balance,
not thermal conservation or CAD topology. Those β/γ gates remain open. The field adapter has
not replaced the existing viewport pipeline. This increment does not qualify the full α or θ
workflow, resolve fluid-model limitations, or enable Adaptive as the production default.

## Parallel contract and operator-candidate increment — 2026-10-31

The app now has structured preparation diagnostics/reports separating completion, resolution and
physical applicability, plus a pure sequence/revision-scoped job model. `app::plate_backend_contract`
tests stale completion, cancellation of later jobs, refinement-stage transitions and immutable
retention of prior completed identities. Existing workers are not yet migrated to this contract.

The box-only `adaptive_diffusion` candidate uses cell/patch-trace hybrid energies and serial
Jacobi-PCG. It supports scalar per-cell conductivity, cell watts, Dirichlet/Robin boundaries and
finite aligned contact resistance. Each side's flux is evaluated independently from its local
energy. Detail, formulas, limits and measured small-case errors are in
[e16-adaptive-diffusion.md](e16-adaptive-diffusion.md). No adaptive plate request is enabled.

| Check | Executed evidence |
| --- | --- |
| Integrated strict build | Final source build passed with GCC 16.1.0, CoolProp ON, warnings as errors; build stamp `2bf8938` plus this candidate working tree. |
| Full non-GPU regression | 211 enabled tests passed, 0 failed, 34.33 seconds; command as above, log `native/build/dev-w64devkit/e16-candidate-cpu.log`. Existing 27 shader freshness checks remain disabled. |
| Independent published-field residual follow-up | Strengthened `cpu::adaptive_diffusion` reconstructs free unknowns from published cell/trace values and independently evaluates CSR residual; rebuilt target and focused ctest passed after the full run. |
| Candidate numerical tests | Coarse/fine affine and tangential fields, heterogeneous/contact slabs, positive small-system Cholesky pivots, true residual, independent flux/cell balances, deterministic replay, invalid/budget/cancel cases and asymmetric three-level manufactured solution passed. |
| Uniform baseline workloads | Three one-thread CPU runs exited 0 with fixed binary hashes before/after each run. Source/design/geometry/input/output identities, timings and qualified sampled memory are in [e16-baseline-workloads.md](e16-baseline-workloads.md); no accepted performance budget or speedup is inferred. |

Independent review found no blocking issue within the candidate's declared box-only scope.
Remaining review requirements include material/aspect-ratio conditioning, observed-order/reference
criteria, allocation fault injection, peak memory and cancellation-latency qualification. Scalar
small-case Cholesky tests do not qualify arbitrary geometry or every future operator variant.
The full γ gate, CAD classification/topology, adaptive orchestration and UI adoption remain open.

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
