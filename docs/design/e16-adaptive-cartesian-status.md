# E16 adaptive Cartesian — status and evidence

Kickoff: [PLAN-E16-kickoff.md](../PLAN-E16-kickoff.md).
UI audit: [e16-ui-adaptation.md](e16-ui-adaptation.md).

Direction accepted 2026-10-31: Adaptive as the production direction, with an explicit
Uniform/manual override preserving the existing voxel solver and user-selected size.
Implementation is IN PROGRESS on `codex/e16/alpha`. Native-first execution is underway. Both applications
follow the Apache publication intent; this is not a return to the former closed-native policy.

This record distinguishes the original source audit from the implementation evidence below.
The native adaptive plate solve now executes through the public dispatcher and publishes physical
leaves and boundary traces. Geometry, coolant, transient and UI integration are being qualified
in parallel. No phase [F] gate is closed. Phase η and
phase θ acceptance remain prerequisites before promoting Adaptive for eligible new projects.

## Milestone ledger

| Phase | Scope | State | Verified evidence / required next evidence |
| --- | --- | --- | --- |
| α | Physical model, schema, compatibility and capabilities | IN PROGRESS | Version-1 optional schema, persistence/history/lowering, web preservation and early refusals tested; Uniform physical field adapter plus structured preparation and revision-scoped job contracts implemented. Three Uniform baselines recorded. Full physical assignment and application wiring, broader baselines and final gate remain open. |
| β | Geometry-driven adaptive representation/preview | IN PROGRESS | Validated triangle solids, exact edge-conforming subdivision, BVH surface refinement, ownership, active-cell extraction and padded cubic partitions implemented. Thin sheet/gap, curved shell, cavity, component-contact and procedural fixtures tested. No cut-cell or arbitrary CAD repair claim. Preview and broader topology gate remain open. |
| γ | CPU steady operator, materials/contact | IN PROGRESS | HMM integrated with geometry, exact source-patch footprints, volumetric sources, materials/contact and engine observables. Independent slab, contact and localized finite-source analytical comparisons pass; see `e16-adaptive-plate.md`. Full qualification/review remains open. |
| δ | Automatic refinement/resolution evidence | IN PROGRESS | Deterministic outer levels and flux-gradient activity marks implemented. Three-level comparisons retain completed fields and separate unmet/cancelled/unresolved states. Activity is not a certified error bound; estimator/resource/offset review remains open. |
| ε | Channel and plate/coolant-loop integration | IN PROGRESS | Conservative physical-patch/bin coupling for straight rectangular channels passes focused single-phase/two-phase/supercritical checks. Curved-channel qualification and whole-loop fixed-mesh integration remain open. |
| ζ | Fixed-mesh transient | IN PROGRESS | Actual cell capacities, backward Euler, source schedules, independent energy ledger and immutable physical-field replay integrated. Uniform-h and frozen prescribed pool/bath focused tests pass. Dynamic pool, channels and source-body transients remain explicitly unsupported. Broader gate/review remains open. |
| η | Performance, packaging, adoption readiness | IN PROGRESS | Three small Uniform workloads have fixed inputs/binary/output identities and qualified single-run observations. No Adaptive performance comparison or accepted workload budget yet; larger/curved cases, packaging and readiness remain open. |
| θ | UI integration, workflow acceptance, default adoption | IN PROGRESS | Physical adaptive sections/probes/surfaces, engine aggregate readouts, CAD/results view toggle, scoped cancellation, stale Apply protection and physical transient replay implemented. Async preparation reports, full task matrix/live verification and η readiness remain open. No default promotion. |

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


## θ workflow implementation and scoped live evidence — 2026-10-31

This increment was verified in the E16 working tree based on
`efc68020ec4355fc92d0426ead87ecb4b4cda98a`; it does not close a phase gate. The local
GCC/CoolProp build is `native/build/dev-w64devkit`. The comparison/station increment compiled
with `cmake --build native/build/dev-w64devkit --parallel 8`. Its subsequent focused command was
`ctest --test-dir native/build/dev-w64devkit --output-on-failure -R "^(app::plate_field_view|cryostudio::plate_viewport_model|cryostudio::window_async_controller)$"`:
three tests passed, zero failed, 0.02 seconds. This is focused evidence, not a fresh full-suite
result. A later text-wrapping-only comparison-label change awaits the coordinated rebuild.

| Workflow / evidence type | Observed result and limit |
| --- | --- |
| Physical field comparison — model tests and live | A kept run owns its immutable result, field adapter, input revision, method, station and frame identity. Subsequent runs preserve the common world probe, section plane/bounds and shared color limits. Both methods sample through their field adapters. Live sample: kept Adaptive, switched to Uniform, then compared both at the same 4 mm world section and at the probe (30, 30, 1) mm. The independent legacy Uniform viewport slice was 4.5 mm; it is not used as the comparison plane. Differences are displayed without an accuracy inference. |
| Initial adaptive display — live | The sample's initial physical Z section was 4 mm and showed the plate field. Its padded partition extent did not initialize an empty 32 mm section. The result reported 10,922 leaves, 49,698 unknowns and budget-exhausted resolution; that completed result was not described as target-met. |
| Explicit method override/history — live | Adaptive to Uniform/manual, Ctrl+Z back to Adaptive, and Ctrl+Y back to Uniform retained the 1 mm manual size and authored geometry/load. The subsequent Uniform run showed a 60 by 60 by 8 grid. The kept comparison and physical inspection settings survived these edits. |
| Save/reopen — live plus file inspection | Launched the built app with `--open native/build/dev-w64devkit/e16-workflows/sample-e0.design.json`. The Save button wrote the opened path directly. Closed/reopened the same file: Uniform/manual 1 mm, embedded 60 by 60 by 8 mm geometry and 200 W source were retained. JSON preserved the inactive Adaptive policy (1 mm minimum, 4 mm maximum, 100,000-cell budget, four passes, 0.2 K tolerance). Ctrl+S did not save in that tested binary; a separate shortcut correction is pending verification. The ignored workflow file is evidence, not a committed reference fixture. |
| Station ownership — model tests/source review | Distinct-station thermal views strip global/base CAD, loads, source bodies and IHS overlays; no fingerprint equality authorizes editing. Explicit Edit current/base plate opens global authoring while retaining the station result unchanged. Tests use a station field at a different world origin, verify station/frame identity and preserve the original global geometry. Multi-station live selection remains to be exercised. |
| Direct load editing — focused model/application regressions | Tests cover exact supported-face axes, region world/body-local conversion, captured context identity/revision, release outside the viewport, Escape/Close draft discard, one transaction per completed drag, precise surface/volume dimensions and watts through save/reopen, and Delete/undo. These regressions do not substitute for the remaining contact/curved live task matrix. |
| Scoped prepare/job/publication — focused regressions | Async preparation returns actual leaves/DOF and typed diagnostics without creating a thermal result. Stale preparation/results, cancelled generations and stale replay are rejected; retained last-completed results remain immutable and stale Apply is refused. Live cancellation/rerun and transient scrub are not claimed by this increment. |
| Prepared new-project policy — application regressions | `NativeQualifiedDefaults` authors the SI Adaptive policy only through an explicit creation API; default `AppState`, shell startup and one-argument preset activation remain legacy Uniform. Tests cover first save/reopen, authoritative legacy loading, eligible presets despite coarse inactive manual voxel size, unsupported explicit Uniform presets with scope notice, and undo/recovery retention. Activation remains held for η and θ readiness. |

The load-authoring review confirms that the optional two-dimensional diagram filters exactly one
supported plate face, retains global source indices, and excludes separately attached IHS loads.
The Loads list remains accessible for every face and volume. Context actions bind the captured
entity and revision, validate finite nonnegative power and positive physical dimensions, and
reject out-of-face/out-of-body load or region drafts. Clicking outside a popup or pressing
Escape discards uncommitted drafts. Source-body geometry changes still require preparation to
assess region containment and model applicability; the UI does not certify geometry merely
because a numeric edit was accepted. Arbitrary curved-face source assignment, free normal
translation of attached surface sources, and free Z translation of attached source bodies are
not offered as supported features.

Remaining θ acceptance includes the complete representative live matrix (contact assembly,
curved cavity, preparation refusal/recovery, cancellation/rerun, station selection and transient
scrub), final adversarial review, the coordinated full regression/GPU/package evidence, and η
readiness. No production default has been promoted by this increment.


### θ source-audit follow-up — 2026-11-01 (validation pending)

The kickoff-to-code reconciliation found incomplete prepared-mesh inspection/diagnostic
selection and an Adaptive new-load path still gated by the inactive Uniform preview. Source
follow-ups add a revision-scoped immutable geometry-only preparation preview, neutral actual
leaf-section outlines, physical diagnostic crosshairs/camera framing, exact entity selection,
and actions focused on real global resolution controls. New Adaptive CAD loads validate the
supported authored plate/IHS plane without a Uniform voxel preview; an internal CAD face cannot
silently become an outer-face source. Adaptive source/region authoring no longer displays
Uniform-only resolution advice. New model/worker regressions cover these contracts.

These follow-ups are not yet command-verified and do not extend the preceding live pass scope.
The display-wrap fix is included in the same pending build. Detailed α–θ UI-path mapping and
scope decisions are in the UI audit's 2026-11-01 reconciliation. Final gates remain open.


### θ prepared-preview/Ctrl+S live follow-up — 2026-11-01

The subsequent full local build completed successfully (`e16-final-build-2.log`); focused
viewport/region/CLI checks were reported passing by the coordinating agent. The final
retained-Uniform fallback amendment below postdates that build and awaits the next coordinated
build/test. No final phase gate is closed here.

The rebuilt window was launched with the same sample workflow file. Entered `201.25` W in an
active source numeric field and pressed Ctrl+S without Enter: direct-path save completed and
file inspection retained exactly 201.25 W. A later Ctrl+S saved the explicit Adaptive request
and newly authored source. Closed/reopened through `--open`: the UI retained Adaptive, 1 mm
minimum/4 mm maximum, 100,000 cells, the bottom source and a new +Z 5 by 5 mm 30 W source.
The saved JSON also retained the inactive Uniform total-grid cap of one cell. The earlier
Ctrl+S failure belongs to the preceding binary and is superseded by this verified correction.

A completed Uniform solve was retained while switching to Adaptive. Explicit CAD authoring
worked with that retained Uniform field. With the inactive Uniform cap deliberately set to
one cell, clicking a supported CAD face still authored the new Adaptive source and disclosed
that preparation must assess assignment/resolution. Preparation completed with 9,941 partition
leaves and 4,034 solid leaves. Inspect prepared mesh geometry rendered 586 actual leaf
intersections on the physical 4 mm Z section, in neutral colors, labeled as geometry without
solved temperature or thermal-resolution qualification.

Reducing the Adaptive cell budget to one and preparing refused with `E16_RESOURCE_LIMIT` and
an explicit cannot-satisfy-resolution message. Review cell budget controls focused the actual
Discretization controls. Undo restored the preceding 100,000-cell policy. No failed preparation
was published as a temperature field. A remaining UI corner was found: after undo cleared the
current result pointer, the viewport fallback previously exposed retained Adaptive fields only.
The follow-up pure `retainedPlateViewportResult` helper now also retains completed Uniform
fields after a cleared/failed current attempt, with a model regression. This is display-only;
Apply/currentness guards remain unchanged. That last amendment is not claimed as live-tested.

Both verification windows were closed before releasing the application for the final rebuild.
This journey does not claim live contact/curved station selection, cancellation/rerun or transient
scrub, nor does the prepared geometry preview establish a successful new Adaptive thermal solve.
