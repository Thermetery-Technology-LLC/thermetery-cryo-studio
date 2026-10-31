# E16 adaptive Cartesian — status and evidence

Kickoff: [PLAN-E16-kickoff.md](../PLAN-E16-kickoff.md).
UI audit: [e16-ui-adaptation.md](e16-ui-adaptation.md).

Direction accepted 2026-10-31: Adaptive as the production direction, with an explicit
Uniform/manual override preserving the existing voxel solver and user-selected size.
Implementation α–θ is COMPLETE for the bounded native-first release matrix on `codex/e16/alpha`.
Both applications follow the Apache publication policy.

This record distinguishes the original source audit from the implementation evidence below.
The native adaptive plate solve executes through the public dispatcher and publishes physical
leaves and boundary traces. All eight [F] gates close under the declared capability matrix and
recorded scope decisions in [release qualification](e16-release-qualification.md). Qualified
native creation now explicitly authors Adaptive; existing absent-mode files retain Uniform.
Earlier dated increments below are historical evidence, not the final gate disposition.

## Milestone ledger

| Phase | Scope | State | Verified evidence / required next evidence |
| --- | --- | --- | --- |
| α | Physical model, schema, compatibility and capabilities | COMPLETE | Strict optional schema; native v5 preservation/history/lowering; web preservation/refusal; physical field/preparation/job contracts; legacy canonical regressions and actual mode/save/reopen workflows pass. |
| β | Geometry-driven adaptive representation/preview | COMPLETE | Bounded CAD/topology/contact admission, deterministic balanced whole cells, physical source/seal targets, neutral inspectable prepared sections; thin/gap/curved/offset/malformed cases and explicit refusals pass. |
| γ | CPU steady operator, materials/contact | COMPLETE | Independent affine/MMS/slab/material/contact/IHS/annulus checks, localized mean and finite-area peak references, true residual and independently reconstructed flux/energy pass. Final peak supplement is recorded separately below. |
| δ | Automatic refinement/resolution evidence | COMPLETE | Persistent physical targets, deterministic bounded marking, three distinct compatible meshes and signed observable/area trends; oscillatory/identity/cancel/budget/allocation-retention regressions pass. No certified error-bound claim. |
| ε | Channel and plate/coolant-loop integration | COMPLETE | Admitted SP/TP/experimental-SC physical adapters, bounded curved ducts, conservative wall/bin transfer, fixed-mesh station/secondary/cycle caches and typed failures pass. The SC template remains explicit Uniform after its failed nominal trial. |
| ζ | Fixed-mesh transient | COMPLETE | Actual capacities, separate time/space studies, compact schedules, independent energy ledger, immutable physical frames and solved replay pass. Only prescribed/frozen admitted coolant modes qualify. |
| η | Performance, packaging, adoption readiness | COMPLETE | Three repeated E0 workloads plus eight isolated template runs pass named budgets; tracked-source clean build, local full regression/GPU gates, notices and portable CPU/GPU smoke pass. No equal-accuracy speedup claim. |
| θ | UI integration, workflow acceptance, default adoption | COMPLETE | CAD load drag/context/undo, Loads inspector, scoped preparation/jobs/results/comparisons/replay, exact save/reopen and tested capability notices; qualified native creation is active. Live and automated task coverage are distinguished below. |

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

## Final α–θ gate disposition — 2026-11-01

Production source: `653ed776a932f07e80caf5d3f895cff21eea17e7`; subsequent finite-area peak work
changes tests/documentation only. Combined implementation PR:
[PR #85](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/pull/85), against
`main`. The integration includes the still-separate, unmerged PRs #82–#84.

| Executed check | Result / exact scope |
| --- | --- |
| Final local Release build | GCC 16.1.0, CoolProp/GPU enabled, strict warnings and floating-point contraction off; all targets pass. Log `native/build/dev-w64devkit/e16-final-653ed77-build.log`. |
| Final native non-GPU battery | `ctest --test-dir native/build/dev-w64devkit --output-on-failure -LE gpu --parallel 8 --timeout 120`: 223 enabled tests passed, zero failures, 109.91 seconds; `e16-final-653ed77-cpu.log`. |
| Final local GPU gates | `scripts/native/run-gpu-gates.ps1 -BuildDir native/build/dev-w64devkit -OutDir native/build/dev-w64devkit/e16-653ed77-gpu`: all 18 passed, zero failures/skips, 26.48 seconds. Existing Uniform/rendering support; Adaptive executes on CPU. |
| Final web correctness | `gates:web` exits zero: typecheck/lint, 135 files / 2,069 tests, 828.37 seconds, all 48 goldens match; `e16-final-web.log`. No legacy engine-version/golden regeneration. |
| Tracked-source clean build | Offline local clone with 14 recursively exported tracked dependency archives, exact CoolProp/nested pins; full build passes. At `c167041`, all 241 enabled native tests, including all 18 GPU tests, passed serially in 367.73 seconds. |
| Final-source clean follow-up | Clean clone advanced to `653ed77`; all-target rebuild and 18 affected app/worker/physics/UI/startup/CLI checks pass in 87.66 seconds, including the stricter actual six-template worker matrix. |
| Independent finite-area peak supplement | Rebuilt final production libraries' `plate_adaptive_plate_test`; focused ctest passes in 2.67 seconds after the full battery. At the finest level, the two offset peak-rise errors are 0.141129% and 0.189342%, below the unchanged 5% criterion; reference truncation is below 0.000461%. This assertion was not retroactively included in the earlier full run. |
| Named resources/replay | All 36 prescribed-cooling success runs and three deliberate refusal runs pass; nine automatic runs meet resolution targets and same-method canonical outputs replay identically. All eight isolated template runs meet named memory/time/coupling/energy criteria. See both machine-readable evidence files. |
| License/notice checks | License gate exits zero; native manifest valid, known development-only warning retained. Notice generator includes all 15 components. No new dependency introduced. |
| Portable package | `releases/e16-qualification-653ed77`: executable, 27 tracked SPIRVs, project LICENSE/NOTICE, manifest and complete third-party notices. Executable SHA-256 `75e5c3b8a80e4fa059f44ea4052318dc9614669a6e3d89cdc1356c3fe439f922`. |
| Portable execution | Build-time clone shader directory temporarily hidden, override unset, temporary working directory and no toolchain PATH addition. Packaged Adaptive E0 runs CPU, TargetMet, 22,465 leaves, empty legacy grid. Packaged Uniform runs on RX 9070 XT GPU, exit zero, async equals sync; no degraded fallback. Shader source restored in `finally`. |
| Packaged creation UI | New window visibly selects Adaptive 0.25 mm; waterblock selects Balanced Adaptive 0.5 mm; experimental sCO₂ selects explicit Uniform with its qualification notice. CPU-only execution and retained inactive Uniform preferences are disclosed. |

The 27 existing shader-freshness checks remain disabled because glslang is absent; no shader or
committed SPIR-V changed. No MSVC/cloud workflow, merge, tag or release upload was performed.
The package is a local qualification artifact.

Adversarial findings are fixed or bounded in
[the review](e16-adversarial-review.md). In particular, correct cavity volume and seal ownership
are checked before any bath Ready/field claim; moments alone do not prove patch tiling; CG uses
the published solution's true residual; derived physical readouts must remain finite; all
earlier refinement requests persist; oscillation cannot earn TargetMet; allocation/cancellation
retains only completed fields; and transient schedules have deterministic payload bounds.
The final independent review found no remaining blocker in the declared matrix.

Recorded, accepted: task coverage combines executed live journeys with model/worker/CLI tests.
Direct load selection/drag/single undo, exact numeric context edits, volume contexts, active-draft
Ctrl+S, save/reopen, physical comparisons, neutral preparation and resource recovery were live
checked in the dated records above. Revised-geometry binding, cancellation/edit/rerun, station
identity, transient scrub/replay and retained Uniform selection after undo have automated
integration coverage. The last supplemental packaged Uniform-after-undo visual step was
interrupted by human input and was not claimed as a live pass; UI actions stopped. Its model
regression and the final clean/full batteries passed. The packaged window was left available.

Recorded, accepted: the concrete release scope is
[e16-release-qualification.md](e16-release-qualification.md). Six Adaptive template defaults
and three disclosed Uniform defaults are deliberate authored creation policies. Legacy loaded
absence/settings remain authoritative. Completed fields with unmet spatial targets retain
their actual warning/status; resource/coupling success does not certify spatial accuracy.
The local clean build/package and numerical resources establish η readiness; the reviewed UI
contracts, workflow evidence and packaged creation checks establish θ acceptance and activation.

Portable artifact details: `releases/e16-qualification-653ed77/QUALIFICATION.json` records the
full production source hash, binary/input/shader identities, clean/final gate sources and the
bounded live pass scope. `SHA256SUMS.txt` covers 57 staged files; `reports/portability-proof.json`
records shader-default isolation/restoration, and `reports/live-smoke-scope.json` separates four
completed packaged UI checks from the partial/interrupted legacy journey. The last verification
window was deliberately left available after human input; no further UI action or close was sent.

## GPU and object-editor follow-up — 2026-11-01

The owner's subsequent request adds optional Adaptive Vulkan f64 execution and more salient
object boundaries. Initial CPU-only qualification statements above remain historical; the GPU
option now executes the same assembled HMM system. Geometry/assembly/publication stay on CPU,
the CPU default/reference is preserved, and failure retries remain Adaptive with explicit
backend/device/fallback provenance. Retained transients own their executor for replay.

| Check | Executed result |
| --- | --- |
| Strict integrated build | All 625 build actions passed; final alternate-output rebuild also passed. The alternate `native/build/dev-w64devkit/gpu-cards-bin/` output avoids overwriting the executable currently being used by the reviewer. |
| Full non-GPU and shader suite | 253 tests passed, zero failures, 90.04 seconds. All 29 shader freshness checks are now enabled and pass with pinned glslang 16.3.0; no existing SPIR-V changed. |
| Mandatory local GPU gates | All 19 tests passed, zero failures/skips, 23.15 seconds; `e16-gpu-final-gates.log`. Includes real CSR hardware, cross-process exact device replay and renderer-dispatch coexistence. |
| Host/forwarding/replay regressions | 17 focused checks passed in 4.43 seconds: independently audited GPU candidates, byte-exact CPU absence/fallback, malformed-candidate refusal, typed cancellation, pool/channel/coupled forwarding, owned lifetime and replay after backend-wrapper destruction. |
| Actual Adaptive worker GPU | Curved E0 fixture uses GPU on RX 9070 XT, 688 physical leaves; synchronous and worker canonical results match exactly. `e16-adaptive-worker-gpu.log` and JSON record actual GPU execution. |
| Actual fallback | Deliberately missing shader directory returns a completed CPU Adaptive field with the same 688-leaf mesh and `E16_GPU_CPU_FALLBACK`; the benchmark refuses to count it as a GPU sample. Strict GPU CLI unavailability keeps its existing exit-125 semantics. |
| Observed automatic sample | Three processes per backend, same policy and 22,465-leaf mesh, TargetMet on both: medians 3,502.436 ms CPU / 1,087.592 ms GPU; maximum temperature difference 4.0194e-10 K; same-device outputs repeat exactly. Interactive reviewer window remained open, so this is an observation rather than an isolated SLA. |
| Actual card UI | Clear filled headers/body backgrounds, padded sibling cards, stronger outlines/accent edges and nested body-region groups were rendered. Duplicate/one-step undo passed. Screenshots and unperformed visual steps are recorded in the UI audit. |

The final independent audit caught a direct-executor tiny-norm underflow and early resource
allocation issue. Both are fixed and covered by the final actual GPU tests: stable host norms
cannot accept the zero solution for the tiny SPD counterexample, and the shared 512 MiB estimate
is checked before extra host/device allocations. The outer HMM host certificate already protected
physical publication. No tolerance was relaxed.

[GPU implementation/evidence](e16-adaptive-gpu.md) and
[timing observations](e16-gpu-performance-observations.json) give exact hashes and case scope.
Small fixed meshes can be slower on GPU because of setup/dispatch overhead; no universal speedup
or cross-device byte identity is claimed. The physical supported-mode matrix is unchanged.
No web source or web fixture changed in this follow-up; its previously recorded full gate remains
the evidence for that unchanged tree. No cloud workflow was dispatched.

Human input interrupted the remaining automated GUI interaction. The active window was left
untouched; an unperformed GPU-checkbox click/solve is not claimed as a live pass. Actual GPU
worker/CLI, device coexistence and physical/replay tests provide the integration evidence.
