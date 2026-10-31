# E16 UI adaptation audit and θ plan

Planning record, 2026-10-31. Companion to `docs/PLAN-E16-kickoff.md`.
The pinned-baseline audit below specifies the original proposed work. The implementation
addendum records scoped evidence; no final implementation gate is closed by this document.

## Load ownership amendment — 2026-10-31

The owner identified a usability defect in the combined projection of loads from all six faces
onto one two-dimensional map. θ now replaces that global projection with CAD authoring and a
Loads inspector showing the source's body, supported face or volume, power and profile.
Selecting a source highlights its actual physical assignment. A two-dimensional view is an
optional precision editor for the selected face; other faces and volumetric regions do not
appear on that plane. This is D-E16-16 in the kickoff.

The owner then specified the preferred editing workflow: click and drag a load directly in CAD,
undo a complete mouse drag with one Ctrl+Z, and right-click for exact offsets, dimensions,
wattage or Delete. Numeric edits and deletion share document history. Surface attachments remain
explicit; three-dimensional volume regions expose all three offsets and dimensions. The Loads
inspector is a supporting route to these same commands, not a required map-editing step.

Retain v5 load-file compatibility and the existing SI engine/store boundary. Current face
rectangles use six supported axis directions; choosing an arbitrary curved CAD triangle must
not imply that the solver supports a new physical source type. Volume sources remain body
regions. Implementation and workflow evidence for this amendment are still being collected.

## Evidence baseline and phase placement

The audit examines the CAD improvements in [PR #83](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/pull/83),
branch `codex/cad-project-usability`, at commit
[`554c66003d3fd1c10205e3e287036e15b7e31e80`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/commit/554c66003d3fd1c10205e3e287036e15b7e31e80).
The source links below pin that snapshot, including files introduced by the CAD PR, so this
planning document remains reviewable before that PR merges. A later implementation must
reconcile line references against its adopted base rather than assuming the snapshot is main.

**θ owns adaptive-grid UI integration and end-to-end adoption.** The audit finds substantial
dependencies on uniform cell indices, whole-grid arrays, voxel faces, and global voxel spacing;
changing the resolution selector alone cannot complete the transition. η remains performance
and engineering readiness. Neither η completion nor the existence of an adaptive solver may
switch the production default before θ's acceptance gate passes for the declared capability set.

θ is a completion gate, not a reason to postpone the interface work:

- **α:** define physical assignments, preparation diagnostics, job state, field access, and
  persistence/compatibility contracts; provide test doubles or a uniform adapter for UI work.
- **β:** expose geometry preparation, topology failures, resolution previews, and actionable
  diagnostics before a long solve is offered.
- **γ:** land the first steady adaptive field viewer, world-coordinate sections and probes,
  backend-owned observables, and the manual-uniform adapter with the conduction work.
- **δ:** expose refinement comparisons and honest resolution-check outcomes as the numerical
  capability arrives.
- **ε:** integrate channel/plate-loop patch identities, station selection, and capability
  diagnostics without losing the user's physical inspection locations.
- **ζ:** carry field/topology/run identity through transient display and replay; initially use
  one fixed adaptive mesh per transient run.
- **η:** measure the complete prepare/solve/display workflow and meet engineering gates.
- **θ:** finish workflow composition, adversarial review, task-based acceptance, documentation,
  and eligible-new-project default adoption. Existing projects retain their selected method.

Implementation lanes overlap: θ's prepare/run/cancel/check/compare workflow is available for η's
whole-workflow measurements before θ's final acceptance closes. Gate order remains η [F] then
θ [F], avoiding a dependency cycle between performance measurement and workflow delivery.

## Contracts and ownership

The contracts are conceptual responsibilities, not frozen C++ type names. α determines their
concrete types and versions. Their numeric inputs and stored state use SI units; presentation
converts units at the existing boundary.

| Contract | Backend/application responsibility | UI responsibility |
| --- | --- | --- |
| Physical model | Stable body, source, contact-pair, wetted-patch and port identities; geometry revision and binding validity; physical coordinates independent of cells. | Select and edit physical entities, preserve precise placement, provide explicit revision review and undo/redo. A remesh never moves or reassigns authored physics. |
| Resolution policy and capability | Method selection, adaptive policy, manual uniform size, supported compositions, deterministic preparation limits and resource estimates. | Present Adaptive and Uniform choices, retain advanced controls, explain capability failures and offer an explicit supported action. Do not infer solver capability from widget visibility. |
| Preparation report | Actual mesh statistics, feature/topology checks, resolved/unresolved assignments, structured diagnostics and corrective options tied to entity IDs. | Highlight the affected feature, display useful preparation stages and estimates, and let the user accept an offered change. Display settings do not change the physical mesh. |
| Solve job | Captured physical-input revision, resolution-policy revision, job identity, progress stages, cancellation checkpoints, completed/partial/failed outcome and publication rules. | Keep authoring/navigation responsive; show meaningful status; prevent a previous run from appearing current; label retained completed results and partial transient results honestly. |
| Result access | Method and topology identity, field sampling, physical surface/cut extraction, flux reconstruction, weighted observables, conservation/resolution diagnostics, and reproducibility metadata. | Display and compare results at persistent physical positions; distinguish display interpolation from computed resolution; format values without reimplementing physics. |

The adaptive backend owns coarse/fine and material-interface flux reconstruction. The UI must
not obtain an adaptive heat-flux field by applying the old single-conductivity, uniform-spacing
finite differences to a display raster. Source/contact averages and junction estimates likewise
need backend-owned definitions with the appropriate physical weights. Preserve the uniform
adapter's established outputs where the legacy compatibility contract requires them.

## Code audit and required adaptation

All changes below are proposed. Referenced code describes the pinned baseline, not new E16 work.

| Area | Current dependency and evidence | Required adaptation |
| --- | --- | --- |
| Resolution controls and advice | [`controls_panel.cpp:927`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L927) exposes one voxel size and grid caps; [`plate_panel_model.cpp:920`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L920) builds the uniform advisor input. | Present method-specific controls and backend-supplied preparation advice. Keep manual size/caps for uniform mode; derive adaptive estimates from the adaptive preparer. A preset or successful solve is not an accuracy certificate. |
| Store, history and lowering | [`app_state.hpp:340`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/libs/app/include/cryo/app/app_state.hpp#L340) stores a single voxel size. [`app_state.cpp:610`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/libs/app/src/app_state.cpp#L610), lines 877, 2046 and 3034 cover writing, edit snapshots, solver input and loading. | Store an explicit optional method/policy extension; retain the manual size independently. Update snapshot, revision, load-authoritative clearing, writer and app/CLI lowering together. Method changes are ordinary undoable physical-input edits. |
| Sections and cut planes | [`plate_viewport_model.hpp:57`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/plate_viewport_model.hpp#L57) stores `sliceK` and `cutoff3d`; [`plate_viewport_model.cpp:156`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/plate_viewport_model.cpp#L156) extracts rectangular slices from uniform-grid arrays. | Store section/cut positions in physical coordinates and sample through result access. Define void masking, material-side sampling at contacts, interpolation policy and out-of-domain behavior. Keep section positions when resolution or method changes. |
| Picking and placement preview | [`pick3d_model.cpp:196`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/pick3d_model.cpp#L196) reconstructs a pick from a uniform cell index. [`placement_preview.hpp:19`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/placement_preview.hpp#L19) inherits a voxelization outcome and per-cell ownership. | Keep authoring attached to physical geometry, with backend preparation used to assess landing/resolution. Persistent IDs cannot be voxel or adaptive leaf IDs. A solve-budget refusal must not prevent physical editing or silently alter assignment geometry. |
| GPU thermal surfaces and caching | [`plate_surface_scene.hpp:15`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/plate_surface_scene.hpp#L15) defines exposed voxel cut faces; [`plate_surface_scene.cpp:67`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/plate_surface_scene.cpp#L67) builds them. [`plate_viewport_model.hpp:246`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/plate_viewport_model.hpp#L246) defines scene/render keys. | Consume mesh-independent thermal surface/cut data and key caches on geometry, topology, field and display revisions. Retain the persistent GPU scene infrastructure; camera-only interaction must not rebuild solver-derived geometry. Test coarse/fine boundaries for holes or duplicate faces. |
| Flux streamlines | [`streamlines.cpp:24`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/streamlines.cpp#L24) reconstructs a flux field from a rectangular temperature raster, one spacing and one conductivity. | Adaptive display consumes a validated backend flux/reconstruction. Keep streamline drawing as presentation, with physical coordinates and explicit sampling validity. Do not extend the legacy stencil into a second adaptive physics implementation in UI files. |
| Junction readouts and placement diagnostics | [`results_panel_model.cpp:271`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/results_panel_model.cpp#L271) derives junction estimates from loaded voxel columns. At [line 381](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/platelab/results_panel_model.cpp#L381), placement warnings are attributed by message text and labels, with explicit duplicate-label ambiguity. | Consume backend weighted observables. Add structured diagnostic codes, stable entity/patch IDs, physical locations and suggested actions. Keep human messages for explanation, not identity matching. Separate solve completion, heat balance, resolution-check state and model-applicability warnings. |
| Progress, cancellation and publication | [`solver_thread.hpp:32`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/solver_thread.hpp#L32) records the absence of steady mid-solve cancellation; lines 282–298 describe loop/transient checkpoints. [`app_state.hpp:656`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/libs/app/include/cryo/app/app_state.hpp#L656) guards publication by token/revision. | Add real cancellation checkpoints for adaptive preparation/refinement/steady work, with sequence-scoped ownership. Report preparing/refining/solving/checking stages without fabricated completion percentages. Preserve publication guards and explicitly identify last completed or partial results. |
| Transient and loop inspection | [`transient_view_model.hpp:329`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/transient/transient_view_model.hpp#L329) reuses viewport state; [`transient_view.cpp:189`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/transient/transient_view.cpp#L189) draws a scrubbed result; [`transient_scrubber.cpp:41`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/ui/transient/transient_scrubber.cpp#L41) matches shown and requested steps. | Attach mesh/field/run identity to frames and selected stations. Use the same physical probe/section API. Keep stale replay rejection; capability presentation must not imply that adaptive meshing adds previously unsupported transient compositions. |
| CLI/export provenance | [`plate_cli_json.cpp:20`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/plate_cli_json.cpp#L20) writes voxel size and [line 162](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/554c66003d3fd1c10205e3e287036e15b7e31e80/native/apps/cryostudio/plate_cli_json.cpp#L162) serializes a grid-shaped result. | Add versioned adaptive result metadata, requested and realized policy, physical-input/geometry identity and resolution-check outcome. Preserve the legacy canonical result when adaptive fields are absent. Keep whole-result serialization in the app lane. |

## θ work items

| Item | Kind | Deliverable | Dependency / exit evidence |
| --- | --- | --- | --- |
| θ.1 | [S] | Finalize mode/policy persistence and the preparation/job/result view models; document supported combinations and absent-field behavior. | α contracts, β diagnostics, app/CLI lowering and round-trip fixtures. |
| θ.2 | [O] | Complete physical sections/probes, adaptive surface/cut rendering, picking and placement adapters while retaining the uniform adapter. | γ field access; γ/ε/ζ incremental adapters; pure view-model and geometry tests plus rendered inspection. |
| θ.3 | [O] | Complete prepare/run/cancel/check/compare workflow, structured feature selection, stored prior-run identity and reproducibility readouts. | δ resolution results, ε station and ζ frame identity; job-race and comparison tests. |
| θ.4 | [F] | Adversarial numerical-display and usability review, then end-to-end task acceptance and default-adoption decision for the declared capabilities. | η engineering gates plus all θ tasks; findings fixed or explicitly recorded before closure. |

The default decision is separate from reopening an existing design. Development/qualification
workflows can explicitly select Adaptive before production adoption. After η and θ close for the
qualified capability matrix, eligible newly created projects persist Adaptive as their default;
a saved Uniform design stays Uniform. An adaptive failure offers
a specific resolution/budget correction or explicit Uniform selection. No automatic method
substitution may present a different calculation as though it were the requested adaptive run.

## Compatibility and scope

Native continues reading web-authored v5 files and preserves unmodeled document extensions.
The new method/policy block must be optional and versioned. Absence selects the established
uniform path and leaves its canonical result unchanged. Switching away from Uniform retains
the user's manual voxel size for a later switch back. Load-authoritative semantics must clear
stale adaptive state when opening a legacy design, and unknown future versions require explicit
handling rather than accidental interpretation.

Web numerical AMR is not an E16 prerequisite. α must specify and test the compatibility behavior
of supported web readers/writers for the native extension: preserve it through supported
round-trips and disclose an unsupported adaptive request before an explicitly chosen uniform
web calculation. Do not assume already-distributed older web builds can enforce a new rule.
Record their compatibility limits. These safeguards do not establish a new cross-engine
physics-parity requirement.

CAD import, revision review, precise load placement, undo/redo, navigation and persistent GPU
preview from PR #83 remain useful independently. E16 should adapt their interfaces without
folding adaptive solver implementation into that CAD delivery. STEP import, general CFD and
dynamic transient regridding are not implied by these UI tasks.

## Acceptance task suite

Use a simple plate, a curved-channel plate, and a multi-body/contact assembly, supplemented by
deliberately unresolved and invalid geometry. Fixtures and exact numerical tolerances belong to
the applicable backend phase; θ verifies that their meaning survives presentation and workflow.

| Task | Required observable outcome |
| --- | --- |
| Reopen a legacy project | Uniform mode, manual voxel size, physical assignments and established result behavior are retained. No adaptive field is inserted merely by opening the file. |
| Switch methods, undo, redo, save and reopen | Physical selections and assignments remain unchanged; each method's settings return correctly; app and CLI lower the same chosen request. |
| Replace geometry with a revised import | Exact identities retain assignments; unresolved bindings select the affected bodies and require explicit review. Remeshing alone does not trigger reassignment. |
| Prepare a thin wall, small gap or small heat footprint | The user can locate the unresolved feature and understand the offered action. Budget exhaustion and invalid topology are distinct from material/input errors and from completed-but-unchecked resolution. |
| Run, cancel, edit and rerun | Stages describe actual work. A cancellation cannot cancel a later job, and an old completion cannot overwrite current results. Any retained last completed result has its original revision/method visible. |
| Refine and inspect the same location | Sections and probes retain physical coordinates; contact-side semantics are explicit; mesh/display sampling is distinguishable. Coarse/fine faces do not create cracks or double rendering. |
| Compare adaptive, finer adaptive and uniform runs | Compare identical physical assignments at fixed probes/sections and a shared color scale. Show temperature/heat-rate changes and resolution status; do not label disagreement as measured physical error. |
| Inspect heat flux and junction/contact quantities | Values come from backend definitions; no single-material uniform-display derivative or voxel-count average is presented as an adaptive physical observable. |
| Scrub a transient and select loop stations | Displayed field, time/station, topology, provenance and probes agree. Stale replay is rejected; unsupported compositions remain explicit. |
| Navigate a large prepared/result model | Camera-only frames retain cached GPU geometry. Preparation/solve/display costs and memory are measured separately; a smooth viewport is not evidence of solver speed. |
| Export and reproduce | Export identifies requested/actual method, policy version, physical-input/geometry identity and resolution-check outcome. Adaptive data do not change absent-field legacy dumps. |

No acceptance row is marked passed by this audit. Implementation evidence belongs in the E16
status ledger, with the exact tested revision, local commands and observed task outcomes.


## θ implementation addendum — 2026-10-31

The working implementation now uses physical Adaptive field adapters, engine-supplied flux and
aggregate observables, asynchronous revision-scoped preparation, retained completed results,
explicit CAD/results switching, and supported-face/volume CAD load editing. The historical
code-audit table remains pinned to the original baseline; it is not a description of the current
implementation. Exact commands and live pass scope are recorded in
[e16-adaptive-cartesian-status.md](e16-adaptive-cartesian-status.md#θ-workflow-implementation-and-scoped-live-evidence--2026-10-31).

The Loads inspector lists all physical owners. A collapsed selected-face diagram is optional;
it does not project side, top, bottom, body volumes or IHS assignments together. Direct CAD
click/drag and captured right-click context edits use the same document commands/history as the
inspector. Tangential surface offsets expose their real world axes and the fixed authored
attachment plane; body-region edits expose body-local X/Y/Z depth and dimensions. An IHS source
uses the engine's exact authored underside attachment helper and the CAD preview includes the
actual slab. Imported body components are not presented as freely movable analytic boxes.

Context drafts are bound to the original entity and input revision. A replacement at the same
array index cannot inherit a stale command. Invalid dimensions, non-finite/negative power and
out-of-owner load/region bounds prevent application. Escape, Close and popup dismissal discard
uncommitted numeric edits; an outside drag release does not commit. One completed drag is one
undo transaction. Geometry preparation remains responsible for unresolved physical geometry,
including source-body/region validity after a body resize. Acceptance of an edit is not a
successful preparation or solve.

A collapsed Compare completed runs panel keeps an immutable completed reference, labels each
run's method/revision/station/frame and actual resolution, and samples both fields at identical
world probes and section planes with one shared color scale. World bounds, plane, probe and
scale stay fixed across remeshing or method changes. Display pixels are explicitly separate from
solved leaves/cells. The legacy Uniform main viewport keeps its index-based behavior; physical
cross-method stability is provided by this comparison workflow. A temperature difference is
not labeled physical error or evidence of independent accuracy.

Station thermal inspection excludes global/base authoring overlays and edit hits. Edit
current/base plate is an explicit separate view, preserving the immutable selected-station
result. This avoids placing one station's thermal field under another plate's CAD or mutating
the wrong model. No mesh fingerprint is treated as authority for physical binding.

The live sample journey verified initial Adaptive section rendering, explicit Uniform override,
method undo/redo, a common physical comparison plane/probe, Save-button persistence, and reopening
the same embedded geometry/load with the selected method. The then-tested Ctrl+S shortcut did
not save; its correction and live verification are pending. Broader representative live tasks,
cancellation/rerun, station/transient journeys, final gates and new-project default activation
remain pending. The prepared NativeQualifiedDefaults API is tested but not activated by shell
startup or preset UI calls.

## Final θ acceptance — 2026-11-01

The [final ledger](e16-adaptive-cartesian-status.md#final-αθ-gate-disposition--2026-11-01)
supersedes the pending statements in the dated addenda. Qualified native creation and interactive
preset adoption are active. The packaged app visibly shows generic Adaptive 0.25 mm, balanced
waterblock Adaptive 0.5 mm, and explicit Uniform for the unqualified SC template with a notice.
Adaptive execution is disclosed as CPU; inactive Uniform GPU/thread preferences are retained
and disabled while Adaptive is selected. No UI correlation or solver tuning rule was introduced.

The delivered load workflow is CAD selection/drag, one undo step per complete drag, and a
captured context editor for exact offsets, dimensions, watts and deletion. Surface normal
coordinates identify the actual attachment plane; volume regions have independent axes.
Prepared geometry is neutral, and completed physical fields keep their original identities.
The release accepts the documented mixture of live journeys and executable model/worker/CLI
coverage; it does not relabel unperformed visual steps as live passes. Final numerical/resource,
package and adversarial evidence supports this bounded θ closure.


## α–θ UI-path reconciliation — 2026-11-01

This audit distinguishes implemented paths, new follow-ups awaiting compilation, and remaining
acceptance evidence. It does not mark phase checkboxes complete or accept a scope reduction.

| Phase obligation | Concrete path / qualified scope | Remaining evidence or disposition |
| --- | --- | --- |
| α physical assignments, compatibility, capability and view contracts | Optional mode/policy preserves absent Uniform behavior; raw web preservation/refusal; native history/load/lowering; typed preparation/job/physical-field contracts. The explicit new-creation policy API is prepared but its shell/preset activation is held. | Parent's final canonical/read-preserve/write/capability gate and final activation decision. |
| β prepared geometry, diagnostics and inspectable preview | Follow-up now carries immutable geometry-only preparation output in the revision-scoped report. An optional physical section displays actual neutral leaf outlines and a diagnostic location marker; it never supplies a thermal result. Diagnostics select captured source/body/region identities, frame a world location and set physical section coordinates. | Follow-up build/model tests and rendered preparation/refusal/recovery journey are pending. Preview is an inspectable planar mesh section, not a cut-cell or mesh-repair editor. |
| γ first usable adaptive field path | World probes/sections, sparse/void/excluded validity, one-sided contact semantics, exact boundary-patch thermal surfaces, engine cell flux and patch heat-rate/physical exchange-area readouts; engine source/contact/body observables. Uniform adapter and established Uniform overlays remain. | Parent's numerical/field gates and broader rendered review. Adaptive flux is shown numerically; legacy Uniform raster-derived streamlines are not enabled for Adaptive. |
| δ refinement/resolution and compare | Actual resolution status remains separate from completion/energy/applicability; completed runs can be kept and compared at fixed physical probes/sections and shared color limits. Geometry preparation does not claim thermal resolution. | Manual user-authored local-refinement UI is deferred for explicit gate disposition; no button claims to create a local request. The corrective action is labeled Review global minimum cell size and focuses actual global controls. Backend physical refinement requests/automatic indicators remain backend-owned. |
| ε channels/stations | Immutable selected-station field identity is preserved; thermal station inspection removes global CAD/load/body overlays and editing. A separate explicit base-plate authoring view preserves the selected result. | Multi-station live journey and parent engine matrix/energy qualification. The UI does not use mesh-fingerprint equality to authorize binding. |
| ζ transient frames/scrub | Full adaptive solved replay results flow through the worker with run/topology/frame identity and stale replay rejection; no Uniform vector surrogate. | Representative live scrub journey and parent's time/space/energy gate. Unsupported transient compositions remain explicit. |
| η resources, cancellation, provenance | Local benchmark observer/harness and scoped cancellation/publication paths exist; actual geometry/unknown counts appear in preparation. No time/memory promise is inferred from those counts. | Parent's frozen workload records, numerical/resource/package gates and reviewed adoption recommendation. |
| θ ownership, authoring, export and adoption | CAD load drag/context, full owner list, optional single-face diagram, precise surface/volume edit/history/persistence, comparison and authoring/results separation. Follow-up makes new Adaptive CAD loads use physical plate/IHS attachment planes and suppresses inactive Uniform-grid advisories. | Follow-up compilation and complete live task matrix. Steady physical JSON/image export is provided through the CLI workflow; no new steady GUI export button is claimed. GUI transient CSV remains available. New-project activation stays held. |

The physical-load audit found and fixed an additional source-level issue in the follow-up: new
CAD load placement had still required a legacy voxel preview even while Adaptive was selected.
Its Adaptive path now validates the supported authored plate/IHS plane and rectangle dimensions
without reading inactive Uniform voxel budgets. An internal stepped/cavity face is refused
instead of being reinterpreted as an outer-face assignment. Existing-load context/drag already
used physical dimensions. These changes await focused tests; they are not folded into the prior
live comparison evidence.

The following are bounded scope qualifications, requiring final ledger disposition rather than
silent acceptance: a two-dimensional neutral prepared-mesh section instead of a separate
three-dimensional mesher application; numeric backend flux readouts instead of new Adaptive
streamlines; CLI steady field/image export instead of a new GUI export action; and no manual
local-refinement authoring tool in this increment. They do not waive reproducible CLI export,
physical-region diagnostics, actual mesh inspection, or the required task outcomes for the
supported production matrix.


For the declared CLI steady-export route, run separate commands against the same saved input
and binary (the image flag has higher dispatch precedence than the JSON flag):

```powershell
$e16Exe = './native/build/dev-w64devkit/apps/cryostudio/cryostudio.exe'
$e16Design = './native/build/dev-w64devkit/e16-workflows/contact-assembly.design.json'
& $e16Exe --open $e16Design --cpu-threads 1 --run-plate --dump-plate-json './native/build/dev-w64devkit/e16-workflows/contact-result.json'
& $e16Exe --open $e16Design --cpu-threads 1 --dump-field './native/build/dev-w64devkit/e16-workflows/contact-section.bmp'
```

This is a reproduction recipe, not a new successful command claim. Preserve the input and binary
hashes with the outputs. The Adaptive bitmap is a sampled mid-height world-Z section, with its
physical plane and display dimensions printed by the command; it is not an exported solver
grid or an accuracy certificate. The canonical JSON carries the physical field/provenance.
The bitmap alone does not carry all JSON metadata. Existing Uniform bitmap semantics remain
legacy behavior.


The subsequent 2026-11-01 live follow-up verified the neutral prepared leaf section, one-cell
Adaptive resource refusal, real cell-budget action focus, explicit CAD editing with retained
Uniform results, new Adaptive face-load creation despite a one-cell inactive Uniform cap,
and Ctrl+S committing an active precise numeric draft to the opened path. A close/`--open`
reload retained the chosen Adaptive policy and both sources. Exact counts/pass scope are in
the status ledger. The earlier Ctrl+S limitation is superseded. The final display-only
retained-Uniform fallback regression awaits the next build; contact/curved/station/transient
live journeys are not inferred from this sample evidence.

## Final packaged UI disposition — 2026-11-01

Production code `653ed776a932f07e80caf5d3f895cff21eea17e7` activates the explicit native
creation policy after the η/θ readiness review. Packaged live checks observed a new native
window on Adaptive 0.25 mm, the Waterblock template on Balanced Adaptive 0.5 mm, and the
experimental supercritical CO2 template on explicit Uniform/manual with its unqualified-default-
operating-point notice. Adaptive execution is disclosed as CPU-only; disabled Uniform GPU/thread
preferences remain retained. These are creation decisions, not changes to authoritative loaded
files or to the implicit legacy/reference APIs.

The clean c167041 full battery passed all 241 enabled tests including 18 GPU tests. Final
653ed77 all-target rebuilding and 18 affected clean checks passed, and the final root batteries
passed 223 non-GPU and 18 GPU checks. The earlier pending retained-Uniform fallback note is
superseded by these model/application regressions. The 27 shader-freshness checks remain disabled.

The supplemental packaged legacy journey opened an absent-policy design and restored its
procedural sample geometry. Before the remaining Uniform selector/after-undo visual step,
computer use detected human input. UI actions stopped and the window was left available;
that last visual step is not claimed as passed. Authoritative legacy loading and immutable
retained-Uniform fallback have passing automated coverage, while earlier dated journeys cover
live method switching/undo/save/reopen. Exact artifact/pass scope is in the status ledger and
`releases/e16-qualification-653ed77/reports/live-smoke-scope.json`.

## Editor boundary follow-up — 2026-11-01

The follow-up working tree based on `d05a571cbc1d7cde92cdda9b24c9d9de14345ceb` adds reusable
variable-height object cards to the native editor. Distinct filled headers, padded body fills,
strong outlines, accent edges and spacing separate individual surface loads and source bodies;
regions, contact-stack controls and active TEC settings use nested cards. IHS and geometry-binding
review groups have explicit frames, and imported CAD bodies retain a framed list with row lines.
Stable card IDs are independent of editable object names. Existing mutation commands/history
remain in place. Outer Plate Sim/Refrigerant/Results frames also use a brighter default outline;
explicit warning colors retain their previous treatment.

The long valid-Adaptive capability paragraph is now collapsed under Capabilities and limits.
Policy refusals remain visible. Backend selection/device/fallback wording is owned by the GPU
integration and was not replaced with a CPU-only claim by this styling change.

Root coordinated the successful all-target build (`native/build/dev-w64devkit/e16-gpu-build.log`)
and the final app rebuild including outer frames. The inspected executable SHA-256 was
`1fc278cdc9610fa1673174a4f43e03fd037d64ae1969f4888396b492d3b40421`.
Actual rendering showed clearly separated adjacent surface-load cards and a body card containing
its hotspot region, with all region fields wrapping inside the nested boundary. Source duplicate
and a complete Ctrl+Z undo returned the CAD footprint/card state without a table-ID failure.
The layout-only fixture was not solved or treated as a qualified physical composition.

Native Sky captures are preserved locally (the capture API returned JPEG):

- `native/build/dev-w64devkit/e16-ui-cards-loads.jpg`
- `native/build/dev-w64devkit/e16-ui-cards-regions.jpg`

These are real application captures, not generated mockups or visual goldens. The window remained
1283 by 831 pixels; the attempted narrower resize did not take effect, so no narrower-window pass
is claimed. Expanded TEC/contact/IHS states were not separately live exercised in this interval.
Human input was detected during the remaining interaction. Automated input stopped and PID 28996
was left available untouched. An actual in-app Adaptive GPU solve was therefore not performed or
claimed here; its worker/coexist/CLI qualification is recorded separately by the GPU owner.
