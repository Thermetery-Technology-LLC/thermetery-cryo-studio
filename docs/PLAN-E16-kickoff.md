# E16 kickoff — Adaptive Cartesian thermal backend and resolution workflow

Status: α–θ COMPLETE for the qualified native release matrix, 2026-11-01. The owner selected adaptive
Cartesian discretization as the production direction, with an explicit override to the existing
uniform-voxel solver and its manually selected voxel size. The owner also requested that the
overhaul address usability alongside the ongoing UI work. This document makes that direction
reviewable; it does not certify an algorithm, dependency, numerical target, or completed gate.

Status/evidence: [e16-adaptive-cartesian-status.md](design/e16-adaptive-cartesian-status.md).
UI code audit and phase θ acceptance: [e16-ui-adaptation.md](design/e16-ui-adaptation.md).
The native-first implementation sequence below is complete within
[the bounded release qualification](design/e16-release-qualification.md). The status ledger
records final local gates, accepted scope and qualified creation-default activation. The first
increment remains recorded in [e16-alpha-contracts.md](design/e16-alpha-contracts.md) as history.
Both native and web are intended for Apache publication under the 2026-10-31 policy amendment;
the former closed-native and mandatory twin-implementation rules do not apply.

## Outcome and scope

A user imports or authors a cold plate, assigns materials, contacts, loads and coolant regions,
then runs a simulation without having to choose one globally tiny voxel size to represent a thin
wall or die. Adaptive resolution concentrates work where geometry and solution evidence require
it. The user can inspect what was resolved, what remains uncertain, and what a tighter budget
would change. Uniform/manual remains available as an explicit, reproducible method.

This is a discretization and workflow overhaul, not a promise of full CFD, automatic CAD repair,
STEP import, arbitrary multi-region assembly support, or improved validity of existing coolant
correlations. It does not silently enable combinations the current orchestrators refuse.
Conforming FE/FV may supply an independent numerical reference; it is not the selected production
replacement. Runtime mesh adaptation during a transient is deferred from the initial sequence.

No default promotion occurs merely because a linear solver works. The release decision requires
the capability, numerical, compatibility, resource and final UI/usability audit gates. Phase η
prepares that decision; phase θ's UI integration and workflow acceptance remain prerequisites.

## Original implementation audit — planning baseline

The audit below records source inspection before E16 implementation. Final architecture and
executed evidence are in the release qualification and status ledger; this historical table is
not a description of the completed Adaptive path.

| Surface | Current implementation and E16 implication |
| --- | --- |
| `native/libs/plate/src/voxelize.cpp`, `include/cryo/plate/voxelize.hpp` | One uniform cell size, binary solid mask, signed-winding ray crossings and deterministic jitter. Source bodies share the lattice; unresolved/interfering/nonadjacent placements can refuse. Geometry is not fractional-cell geometry. |
| `native/libs/conduction/include/cryo/conduction.hpp` | `ConductionProblem` carries grid dimensions, one `dx`, full-grid fields, implicit voxel-face Robin area and voxel-volume mass. It supports per-cell conductivity, contact faces and a per-cell heat-capacity primitive. A new mesh cannot simply implement the existing grid-shaped backend interface. |
| `native/libs/conduction/src/assemble.cpp` | Six-neighbour assembly, harmonic material conductances and symmetric series contact resistance. Existing uniform arithmetic and ordering are the regression baseline. |
| `native/libs/conduction/src/mg_hierarchy.hpp`, `src/vk/` | GPU multigrid preconditions the already assembled uniform problem. This is not physical local mesh refinement. Existing deterministic CPU and per-device GPU expectations remain relevant. |
| `native/libs/plate/src/simulate_prep.hpp`, `simulate.cpp` | Geometry, source-body placement, material/contact fields, sources and face selection are prepared before dispatch. Bodies compose with uniform cooling and steady internal channels, with explicit restrictions. |
| `native/libs/plate/include/cryo/plate/channels/{label,geodesic,hField,couple}.hpp` | Channel identity, geodesics, wetted ownership and coupling carry voxel indices and equal-area faces. They need a physical-patch adapter, not only a new solid linear solver. |
| `native/libs/coupled/include/cryo/coupled/plate_loop.hpp` | `PlateLoopStationEvaluator` and `runPlateLoopWith` provide an existing injection seam. Mesh adaptation must not change the station problem midway through loop convergence. |
| `native/libs/plate/src/transient.cpp`, `transient_step.cpp` | Native orchestrates backward-Euler uniform-h/pool/bath transients. Channel modes and source bodies are explicitly refused. Experimental reduced-order/film-boiling paths remain separately badged. A per-cell capacity primitive is not end-to-end multi-material transient support. |
| `native/libs/core/src/design_file.cpp`, `native/libs/app/src/app_state.cpp`, `plate_document_patch.cpp` | Document-preserving read/write and authored state are migration seams. Existing geometry-document work should be integrated through its reviewed contract, not duplicated in E16. |
| `src/engine/plate/{voxelize,fdm}.ts`, `src/store/designFile.ts` | The web remains an independent uniform engine. Its preservation and unsupported-mode behavior must be deliberate when reading native adaptive documents. |

## Decisions of record

### D-E16-1 — Two explicit discretization modes

The production direction is Adaptive; Uniform/manual retains the existing user-selected voxel
size and implementation. Selection is part of the physical calculation specification. Automatic
CPU/GPU degradation may change execution while preserving the selected discretization; changing
Adaptive to Uniform is an explicit user action. No hidden resolution downgrade or method switch.

### D-E16-2 — Compatibility precedes a new-project default

Absent new configuration means legacy uniform execution, including canonical result-field
presence and numerical behavior. Old designs do not acquire Adaptive merely by reopening or
saving. Before production adoption, explicit Adaptive selection is available to development and
qualification workflows. Once η and θ close for the qualified capability matrix, newly created
eligible projects explicitly persist Adaptive as their default. Switching modes retains
the inactive manual voxel size and physical assignments. New optional result data appears only
on its opted-in path. Native still reads web v5 documents and preserves unknown keys.

The precise additive schema is settled in α. Web preservation is required; execution of an
unsupported Adaptive specification must disclose/refuse that mode rather than silently presenting
uniform results as equivalent. This may require targeted web changes even in a native-first plan.

### D-E16-3 — Physical assignments outlive a mesh

Author bodies, SI geometry/transforms, material regions, contact pairs, source footprints,
wetted patches and ports against physical identities. Persisted assignments do not reference
temporary leaf-cell or element indices. Geometry revisions preserve an association only when
identity is established; ambiguous/missing bindings remain visible and require resolution.
Fingerprint equality alone must not authorize a binding. Remeshing must not move a source to a
different surface or silently drop power.

### D-E16-4 — Separate geometry, discretization, execution and presentation

The proposed boundary is: authored physical model; geometry validation and meshing; discrete
solid problem with explicit volumes/areas/interfaces; solver execution; physical result sampling
and presentation. Preserve the uniform implementation behind an adapter. Do not force irregular
adaptive fields into a fake full-grid temperature array. UI code requests operations and displays
diagnostics; numerical constants, refinement logic and correlations remain outside UI files.

### D-E16-5 — Adaptive does not imply cut cells

β must record the chosen hierarchy, balance rule, boundary representation and supported topology.
A balanced octree or block hierarchy is a candidate, not an already qualified dependency choice.
Locally refined whole cells and embedded-boundary/cut-cell geometry are distinct options. Compare
them on the motivating thin-wall/gap/curved-channel cases before freezing the representation.
If a cell contains multiple disconnected pieces that the representation cannot express, refine
or refuse; do not merge them. Imported triangle validity and physical connectivity must be
checked independently of thermal gradients.

### D-E16-6 — Conservation and consistency are separate gates

Every shared face uses one physical exchange recorded with opposite signs on its two sides.
Material discontinuities, contact jumps and coarse/fine interfaces must conserve heat. Require
linear-field patch tests and manufactured/analytical solutions as well: a conservative two-point
coarse/fine link may still be inconsistent. If PCG is retained, establish the operator properties
it needs for all supported coefficients and boundary conditions. Contact detection follows
physical pairing and overlap, not accidental cell adjacency alone.

### D-E16-7 — Geometry and solution indicators both drive refinement

Thin separators, small gaps, contact/source footprints and channel connectivity impose geometric
requirements even in nearly isothermal regions. Solution-based indicators supplement them.
Refinement policies, tolerances, tie-breaking and budgets are versioned and deterministic.
Stop on explicit criteria or fixed budgets, never elapsed time or hardware-dependent tiling.
Budget exhaustion reports unmet criteria and retains the last complete result; it is not proof
of mesh convergence. Resource allocation failure must not silently coarsen the physical problem.

### D-E16-8 — Stable meshes inside coupled and initial transient solves

Hold the mesh fixed throughout one converged channel/loop/cycle evaluation. Adapt outside that
evaluation, invalidate affected caches, and reconverge the complete coupled problem. Initial
transients use a fixed adaptive mesh with actual cell volumes and thermal capacities. Dynamic
transient regridding, conservative stored-energy transfer and replay/keyframe semantics require
a separate later decision and gate; they are not implicit in E16 ζ.

### D-E16-9 — Conservative physical-patch coolant exchange

Provide explicit wetted areas, ordered flow segments, port connectivity and ownership independent
of leaf indices. Transfer wall temperatures and integrated heat with a documented conservation
contract. Preserve the applicability limits and warning semantics of each coolant closure.
Changing the solid mesh neither creates resolved momentum equations nor validates a correlation.

### D-E16-10 — Reproducibility and provenance

Record the opted-in algorithm/version, physical-model revision, deterministic mesh fingerprint,
refinement settings, realized resolution, unmet targets, solver backend and convergence evidence.
CPU runs retain thread-count-independent numerical behavior; GPU results require per-device
replay and qualified CPU tolerance comparison. Cross-platform exact equality is not assumed.
Stable ordering covers refinement, assembly, diagnostics and physical result probes. Preserve
the repository's absent-input and canonical-output contracts on the legacy path.

### D-E16-11 — CPU correctness before adaptive GPU optimization

Develop and qualify the adaptive operator on CPU first. Measure preprocessing, assembly,
preconditioner setup, solve time and memory independently. Existing Vulkan kernels and uniform
multigrid cannot be assumed reusable. Adaptive GPU work is justified by measured bottlenecks and
must meet its own correctness, memory-failure and determinism gates. A CPU adaptive release is
possible if its agreed usability/resource targets pass; no unsupported speed promise is made.

### D-E16-12 — Native-first proposal and dependency posture

Propose the native backend as the first execution target, while keeping document preservation
and clear capability behavior on both applications. There is no mandatory simultaneous web
adaptive implementation. Prefer a small auditable dependency surface. Evaluate exact licenses,
transitive dependencies, Windows toolchain support and packaging before adopting a framework.
Apache publication of application code does not erase third-party obligations. The prototype
does not itself authorize bundling a mesher or CAD kernel.

### D-E16-13 — Resolution workflow is part of backend acceptance

Expose Adaptive and Uniform/manual clearly, with the manual voxel size only relevant to the
latter. Adaptive may offer named resource policies, local physical-region refinement requests
and advanced limits; names such as Detailed must not imply a certified error bound. Show what
was resolved, unresolved geometry, resource estimates, actual method and refinement evidence.
Preserve assignments on mode changes, invalidate stale results honestly, and retain completed
results on cancellation. Detailed UI acceptance is owned by phase θ and its code audit.

### D-E16-14 — Evidence before gate closure

Every [F] gate receives adversarial review. Findings are fixed or explicitly recorded before
closure. Code/solution verification, physical validation and usability evidence remain separate.
All implementation tests and compilation run locally where possible. Cloud CI remains manually
dispatched only, with no unsolicited runs. Documentation-only planning does not imply any solver
test has run or passed.

### D-E16-15 — θ owns UI integration and default adoption; contracts start in α

The source audit found uniform-grid assumptions in resolution controls, persistence, sections,
picking, placement previews, thermal surface extraction, heat-flux display, junction observables,
job state, transient/loop presentation and exported fields. This is a dedicated phase θ, not
performance polish inside η. The [UI adaptation audit](design/e16-ui-adaptation.md) records
source anchors, ownership, concrete tasks and acceptance journeys against CAD PR #83.

Define physical-assignment, preparation-report, solve-job and result-access contracts in α.
Land usable field/diagnostic adapters with γ, channel/station adapters with ε and frame adapters
with ζ. θ assembles and verifies the complete workflow; it is not permission to defer every UI
change until the end. η cannot promote Adaptive independently of θ. Production promotion needs
both gates plus the qualified capability matrix. Existing CAD improvements remain independently
shippable and retain the uniform solver.

Engine-owned observables and flux reconstruction must replace uniform-cell calculations on the
adaptive UI path. Structured diagnostics use stable entity/patch identities rather than matching
message strings or duplicate display labels. Render sampling, render scale and smoothing never
change physical discretization or imply additional solved accuracy.

### D-E16-16 — Physical loads use CAD ownership and contextual face editing

2026-10-31 usability amendment: the owner identified that projecting loads from all six faces
onto one two-dimensional load map obscures their physical meaning, and questioned the map's
purpose once three-dimensional assignment exists. The implementation direction is a CAD authoring
view with a Loads inspector. Sources name their physical body and supported face or volume;
selection and preview show that ownership in the model. Different faces never appear as
overlapping loads on one unqualified plane.

A two-dimensional editor remains a contextual precision tool for the selected supported face,
with its own coordinates, dimensions and orientation. It is not a second assignment model or a
global projection of the entire assembly. The persisted v5 `load.sources` representation stays
compatible; interface labels and interaction need not retain the global Load Map concept.
Current six-direction rectangle support does not authorize arbitrary curved CAD-face loading.
Volume sources retain their body/region semantics and are not flattened into face rectangles.

The owner's subsequent concrete interaction choice is direct manipulation: click a load in CAD,
drag to position it, and undo the entire drag with one Ctrl+Z action. Right-click the load for
precise offsets, dimensions, wattage and Delete. Deletion and numeric edits participate in normal
undo/history. Surface loads retain their face attachment, with the normal coordinate identified
as the anchor; volume regions expose three independent offsets and dimensions. The inspector
supports this workflow rather than requiring a separate map step.

## Capability matrix and rollout contract

The table below is the original planning inventory. The executed admitted matrix, explicit
refusals, template defaults and deferred scope are recorded in
[release qualification](design/e16-release-qualification.md); unsupported selections never
silently route to Uniform.

| Capability | Existing uniform baseline | Adaptive target / limitation |
| --- | --- | --- |
| Scalar steady solid with prescribed cooling | Available | γ initial qualification target. |
| Multiple source bodies, materials, plate contact interfaces | Available for supported steady uniform-h/internal-channel compositions | γ supported subset must be enumerated and gated; no general arbitrary assembly claim. |
| Thin walls, gaps, curved boundaries | Resolution/alignment sensitive | β representation/topology gate, then γ thermal verification; unresolved cases explicit. |
| Steady single-phase, two-phase and supercritical channels | Individual modes available with their present warnings/limits | ε separately qualifies each adapter and composition; experimental labels remain. |
| Plate/coolant loop orchestration | Existing station/branch/secondary-loop paths, each with its own restrictions | ε preserves those restrictions and qualifies fixed-mesh station exchange. |
| Uniform-h/pool/bath transient | Existing native modes | ζ fixed adaptive mesh; each boundary update and energy ledger gated separately. |
| Transient channels and source bodies | Explicitly refused by present plate orchestrator | Not promised by E16; separate capability work required. |
| IHS, TEC, solve-for, flooded pool and bath compositions | Existing dispatch supports specific combinations; source-body combinations remain restricted | Inventory in α; each supported Adaptive composition requires evidence before adoption. |
| Dynamic transient mesh changes | Not present | Deferred. |
| Web Adaptive execution | Not present | Not required by native-first proposal; document preservation and honest unsupported-mode behavior required. |
| STEP/CAD kernel and full CFD | Not supplied by this overhaul | Separate scope; neither follows from adaptive conduction. |

## Milestones and gates

Tags: [S] specification/design, [O] implementation/operational work, [F] acceptance gate. All
checkboxes originally started open and now close under the final status evidence. Branch phase names use `codex/e16/alpha` through `codex/e16/theta` or the
corresponding scoped implementation branches after the approved PR split. Implementation lanes
overlap as their contracts become available; these are acceptance scopes, not a requirement to
finish all code in one phase before starting the next. In particular, θ workflow implementation
must be available for η's end-to-end resource measurements. The final gate order is η [F] then
θ [F]. This is not a promise of one PR per phase or a calendar estimate.

### α — Physical model, compatibility and capability baseline

- [x] [S] Freeze the physical-assignment boundary, mode/default semantics, schema and capability
  inventory against current source; identify dependencies on ongoing geometry/UI work.
- [x] [S] Specify the four UI-facing contracts: physical assignments, preparation diagnostics,
  revision-scoped solve jobs, and physical result/field access. Include stable entity identities,
  units, field validity, capability errors and engine-owned observables.
- [x] [O] Add adapters and serialization only as needed, preserving the old uniform execution
  path and unknown fields. Add result invalidation and capability reporting at shared app seams.
- [x] [O] Record representative designs and baseline outputs/resources without changing physics.
- [x] [F] Adversarial review; old absent-mode canonical results unchanged; v5 read/preserve/save
  and mode-switch/undo/reopen tests pass; no unsupported mode silently executes another method.

### β — Geometry-driven adaptive representation and preview

- [x] [S] Compare locally refined whole cells and boundary-aware cells; choose hierarchy,
  balancing, fragment handling, contact ownership, indexing limits and deterministic budgets.
- [x] [O] Build geometry refinement and diagnostics with physical-region overlays and an
  inspectable mesh preview; no successful thermal-solve claim at this stage.
- [x] [O] Establish malformed-input, near-tangent, thin-wall, gap, multi-fragment and curved-channel
  tests, including alignment/rotation sweeps and deterministic mesh fingerprints.
- [x] [F] Adversarial review; declared resolved cases retain topology/assignments exactly;
  unsupported cases refuse actionably; no lost heat assignment or silently bridged channel.

### γ — CPU steady conduction, materials and contacts

- [x] [S] Specify face exchange, coarse/fine consistency, boundary placement, conditioning,
  disconnected-body behavior and supported matrix properties.
- [x] [O] Implement CPU steady conduction with explicit areas/volumes, materials, source powers
  and contact jumps. Keep uniform arithmetic unchanged behind its adapter.
- [x] [O] Supply physical-position sampling, sections/surfaces, supported flux reconstruction and
  weighted result observables for the first usable adaptive UI path; preserve the uniform adapter.
- [x] [O] Add analytical/manufactured cases, coarse/fine patch tests, material/contact limits,
  singular/insulated cases and independent refined-reference comparisons.
- [x] [F] Adversarial review; qualified γ benchmark criteria pass, including conservation and
  refinement/offset behavior; CPU replay is thread-count independent; memory failure is honest.

### δ — Automatic refinement and resolution evidence

- [x] [S] Qualify geometry and solution indicators, deterministic marking and stopping rules;
  distinguish algebraic residual, mesh change and physical-model uncertainty.
- [x] [O] Run refinement between completed steady solves; publish per-level evidence, unmet
  targets, local refinement requests and resource estimates without wall-clock truth decisions.
- [x] [O] Provide cancellable stages and retain the last complete result; make refinement
  comparisons use stable physical probes/regions rather than cell-by-cell identity.
- [x] [F] Adversarial review; independent benchmarks establish useful indicators; no false
  convergence on oscillatory/topology-changing sequences; repeated runs make identical decisions.

### ε — Channels and plate/coolant loops

- [x] [S] Specify physical wetted patches, flow-segment mapping and conservative exchange;
  enumerate each phase and composition rather than assuming one adapter qualifies all modes.
- [x] [O] Integrate through channel preparation/coupling and the station evaluator seam; freeze
  meshes during coupled iteration and reconverge after external refinement.
- [x] [O] Carry method, topology and revision identity through per-channel/station presentation;
  expose unsupported compositions and physical-model warnings through structured diagnostics.
- [x] [O] Verify prescribed-cooling solids first, then channel and loop conservation, ports,
  flow bins, pressure/enthalpy transfer and unchanged applicability warnings.
- [x] [F] Adversarial review; the qualified ε matrix and complete coupling energy ledger pass;
  no dropped body power, unowned wetted patch or noisy mesh change inside outer convergence.

### ζ — Fixed-mesh transient

- [x] [S] Specify variable-volume capacity, boundary updates, replay/keyframes, initial state
  transfer and separate spatial/time-step studies. Keep dynamic regridding out of this gate.
- [x] [O] Integrate only the declared transient modes using one mesh throughout each run;
  unsupported channel/source-body combinations retain explicit refusals.
- [x] [O] Supply the result-access contract for frames and scrub/replay, with topology and run
  identity so late replays cannot overwrite a different selected run or station.
- [x] [O] Verify slab steps/pulses and layered capacity primitives independently of orchestrator
  capabilities; audit energy stored and boundary energy over the complete interval.
- [x] [F] Adversarial review; qualified time/space convergence and energy targets pass; scrub
  replay is deterministic and does not substitute interpolated visualization for solved fields.

### η — Performance, packaging and adoption readiness

- [x] [S] Agree representative workloads, hardware/resource budgets and the exact supported
  matrix for release. Separate mesh/assembly/solve costs; compare at equal accuracy/topology.
- [x] [O] Profile and optimize only demonstrated bottlenecks. If adaptive GPU work is selected,
  qualify it independently and run the mandatory local GPU gates for relevant code changes.
- [x] [O] Verify dependency/license notices, clean local build/package behavior, resource failure,
  cancellation, preserved Uniform/manual behavior and complete result provenance.
- [x] [F] Adversarial review; numerical/capability/resource/packaging evidence is complete and
  reviewed. Prepare an adoption recommendation; do not promote the default before the final
  θ UI/workflow gate and its acceptance evidence. Record remaining unsupported modes explicitly.

### θ — UI integration, workflow acceptance and default adoption

- [x] [S] Finalize the audit's mode/policy, preparation, job and result view models against α.
  Keep physical assignment, manual voxel size, adaptive policy and render quality distinct.
- [x] [O] Replace the combined six-face load projection with CAD-based load ownership, a Loads
  inspector and a contextual selected-face precision editor (D-E16-16). Keep unsupported surface
  assignments explicit and preserve the existing file representation.
- [x] [O] Implement mode persistence/history/lowering; actionable preparation diagnostics;
  physical-coordinate sections/probes; picking/placement queries; adaptive surface/cut extraction;
  validated heat-flux display; engine-owned observables; transient/loop field presentation.
- [x] [O] Deliver prepare/run/cancel/check/compare/export workflows with revision-safe completion,
  stable probes/sections and comparison color scales. Preserve the last complete result with its
  actual revision and method. Distinguish completion, energy balance, resolution evidence and
  model applicability. Budget exhaustion never earns a resolution-pass badge.
- [x] [O] Exercise the audit's task matrix on a simple plate, curved-channel plate and
  multi-body/contact assembly, using only supported modes. Include legacy reopen, mode switch,
  undo/redo, revised geometry review, unresolved-wall recovery, cancel/edit/rerun, transient
  scrub/loop-station selection, save/reopen and export reproduction.
- [x] [F] Adversarial numerical-display and usability review; all task outcomes and affected
  app/CLI regressions pass with recorded evidence. Require η readiness and the qualified
  capability matrix before making Adaptive the persisted default for supported newly created
  designs. Older designs
  retain Uniform/manual absent-mode semantics; unsupported adaptive modes require an explicit
  user decision rather than a hidden fallback.

## Benchmark protocol and provisional criteria

The following values are proposed engineering targets, not standards, measured achievements or
existing gate results. Before each [F] gate, qualify the target and reference uncertainty against
its cases and record exact tolerances in the status ledger. If targets change, record the evidence
and decision before judging the candidate; do not silently relax a failing gate.

| Case family | Measurements and provisional target |
| --- | --- |
| Homogeneous/contact/two-material slabs | Analytical resistance and temperature within 1% on the finest qualified mesh; exact assignment accounting and paired contact flux checks. Include nonaligned interfaces and material contrast. |
| Localized source and thin lid | Footprint-average rise within 2% and a declared finite-area peak measure within 5% of an independently refined reference. A singular mathematical point maximum is not a useful acceptance quantity. Compare explicit layer, interface resistance and surface spreading models only within their stated applicability. |
| Curved/straight channels, narrow gaps, thin walls | Solid/channel connectivity, port identity and assignment preservation exact for declared resolved cases; otherwise explicit refusal. Quantify volume, wetted area and contact area as well as thermal results. |
| Steady energy and coupling | Initially target 0.1% total input/output imbalance and 0.1% solid/fluid transfer discrepancy. Specify a dimensional floor for zero/negligible-power cases before gating. Every applied watt and excluded region must be accounted for. |
| Transient step/pulse and layered capacity | Initially target 0.1% integrated input-minus-output-minus-storage imbalance, with a declared dimensional floor. Qualify temperature/time targets against analytical or independently refined references; separate spatial and temporal error. |
| Robustness and reproducibility | Repeated geometry/mesh/CPU results, diagnostics and refinement choices identical under the supported replay contract; topology failures are deterministic. GPU per-device replay and CPU comparison use separately qualified bands. |
| Resource/usability | Record preprocessing, assembly, setup, solve, total time, peak host/device memory, unknowns and iteration counts on specified hardware. Set pass budgets from representative use before η; no assumed speedup or universal RAM promise. |

Use at least three systematic refinement levels and multiple alignment offsets. Because the
current grid origin follows the bounding box, translating the entire model does not necessarily
change its grid phase: vary the grid origin or move an internal feature within a fixed outer box.
Hold physical geometry/assignments constant during numerical refinement. Normalize temperature
errors by meaningful temperature rise, not absolute Kelvin temperature. Reference uncertainty
must be materially below the target being tested.

Do not report a Richardson/GCI estimate as established when the sequence changes topology,
oscillates, or has not reached the relevant convergence regime. Small linear residuals do not
establish mesh convergence. Goldens establish regression behavior; independent analytical and
numerical comparisons establish verification. Measured cold-plate data, with known boundary
conditions and uncertainty, are needed for physical validation of the complete model.

## UI collaboration boundary

The ongoing UI path can improve physical selection/assignment, undo, geometry diagnostics,
job progress, cancellation and result provenance before the adaptive algorithm is finalized.
Those changes should consume physical identities and shared capabilities rather than embed
cell indices, refinement rules or correlation knowledge. E16 supplies engine-owned diagnostics
with physical locations and actionable causes; presentation chooses wording and interaction.

Minimum review journeys include import/revise geometry, resolve an ambiguous binding, place
load/contact/coolant regions, inspect refinement, solve/cancel, switch to Uniform/manual,
save/reopen, compare a stable physical probe and distinguish stale from current results. The
θ audit owns the complete workflow acceptance list and adoption recommendation. See
[e16-ui-adaptation.md](design/e16-ui-adaptation.md) for exact consumers and source evidence.

## Primary references and dependency research

These sources inform the design; none establishes Cryo Studio accuracy or performance.

- [NASA spatial convergence guidance](https://www.grc.nasa.gov/www/wind/valid/tutorial/spatconv.html)
  describes systematic refinement and the assumptions behind extrapolation/error estimates.
- [NASA verification and validation overview](https://www.grc.nasa.gov/www/wind/valid/tutorial/overview.html)
  distinguishes mathematical verification from comparison with physical reality.
- [AMReX embedded-boundary documentation](https://amrex-codes.github.io/amrex/docs_html/EB_Chapter.html)
  documents cut geometry, the current lack of multi-valued-cell support and small-cell concerns.
  These limitations are especially relevant to thin walls/gaps; adopting a framework does not
  discharge the topology gate.
- [AMReX linear solvers](https://amrex-codes.github.io/amrex/docs_html/LinearSolvers.html)
  is a candidate-framework reference, not evidence that Cryo contact/Robin interfaces are ready.
- [Gmsh documentation](https://gmsh.info/doc/texinfo/) and [MFEM](https://github.com/mfem/mfem)
  provide possible independent conforming-reference infrastructure. Review licenses and exact
  dependencies before distribution; no production integration is selected here.
- [OCCT introduction and license obligations](https://occt3d.com/dev/doc/overview/html/)
  informs any separate CAD-kernel decision. STEP access does not replace mesh verification.
- [COMSOL thin-layer model documentation](https://doc.comsol.com/6.3/doc/com.comsol.help.heat/heat_ug_ht_features.09.096.html)
  distinguishes normal resistance, tangential spreading and more general layer models. A scalar
  contact resistance does not automatically retain lateral conduction or transient storage.

## Open design questions to resolve in the phases

Questions 1–4 are resolved by the release qualification's implementation, scope and CPU resource
decision. Question 5 remains subsequent physical-validation work; E16 makes numerical
verification claims only.

1. Which hierarchy and boundary representation satisfy the motivating topology cases within
   practical memory limits? Resolve in β with a small prototype, not framework marketing.
2. Which estimator, marking strategy and resource policies provide useful, reproducible
   resolution evidence? Resolve in δ after γ reference cases exist.
3. Which current compositions belong in the first adaptive release? Inventory in α and qualify
   incrementally; the capability matrix and final UI audit control promotion.
4. Is adaptive GPU execution needed for the first usable release? Decide from η measurements.
5. Which measured cold plates can support subsequent physical validation, including coolant
   uncertainty? Numerical qualification alone does not answer this question.

The original planning draft accepted no implementation deviation. Final "Recorded, accepted"
choices and their gate effects are in the release qualification and status ledger: whole cells,
bounded CPU-first capability, frozen initial transient closures, CLI steady exports and deferred
manual local-refinement UI. The benchmark evidence and supported matrix qualify those choices.
