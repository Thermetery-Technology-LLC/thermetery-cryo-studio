# Maintainability audit — 2026-07-11

Scope: current web and native implementations after PR #9 (`856b6d1` base), with emphasis on change coupling,
duplicated policy, mixed responsibilities, and validation blind spots. Large deterministic solver files
were not classified as spaghetti merely because they are large.

## Executive finding

The codebase is not uniformly spaghetti. The physics kernels, contract types, and golden builders are
dense but mostly cohesive and heavily gated. The serious maintainability risk is concentrated at the
application seams. Store, native-shell composition, and Plate Lab presentation/rendering have now been
decomposed; the remaining risk is concentrated in worker mailboxes, the Workshop UI controller, and
fragmented validation ownership.

## Changes made in this pass

1. **Web design loading is validated before state mutation.** Unsupported versions no longer load, and
   malformed plate/load-map fields cannot poison typed simulation state. The pure validation rules live
   in `src/store/designValidation.ts`, outside the Zustand initializer. Unknown load/source extension
   keys remain round-trippable. Web/native missing-field defaults are aligned, and native rejects
   oversized numeric version tokens before narrowing them to `int`.
2. **Flooded-pool eligibility has one native owner.** `AppState::effectiveFloodedSpec()` now supplies both
   solver input and the Plate Lab's charge-derived-level state. This mirrors the existing web selector
   and removes an independent UI reimplementation.
3. **Native argv parsing, command selection, and execution are isolated and directly tested.**
   `cli_options.{hpp,cpp}` owns the flag contract; `headless_dispatch.{hpp,cpp}` is the single owner of
   observable first-match precedence; `headless_runner.{hpp,cpp}` exhaustively maps a selection to its
   app-local runner. Direct tests cover every selector, compound Plate/Workshop admission, the full
   priority chain, and executable reversed-argv-order wiring. Every selected command returns before
   `GpuWindow` creation.
4. **Native golden ownership is fail-closed.** `validation/golden/native-ownership.json` maps every
   system case to its primary ctest and aggregate-ledger mode. Shared discovery rejects missing, extra,
   or malformed ownership, and `cryoparity` now distinguishes executed cases from named delegations.
5. **Worker activity has one generation-owned coordinator in both implementations.** Availability
   (`booting`/`ready`/error) is separate from the active cycle-or-plate claim, and the familiar worker
   status is derived rather than independently mutated. Conflicting top-level solves are refused before
   entering the serial worker queue; stale progress/completion callbacks cannot release another
   generation's claim. Native `SolverThread` transports the AppState token with each interactive result,
   and its low-level `busy()` contract now covers queued mailboxes from submit through drain.

   Generation ownership is paired with monotonic input revisions: graph/ambient edits invalidate a
   captured cycle run, while graph/cycle/plate-input edits invalidate a captured plate run. Completion
   checks token + revision and commits result/error, navigation, running/progress cleanup, and claim
   release in one synchronous transition; an obsolete owner releases without publishing. Plate progress
   uses the same token + revision guard. Natively, `SolverThread` publishes `pct`/`note`/source token as
   one locked snapshot, closing the former untagged-progress attribution window.
6. **Graph compilation is domain-owned and workshop topology has one walker.** The web compiler now
   lives in `src/domain/graph/compile.ts`, removing the app-store-to-UI dependency. Its existing
   classified steps emit an internal edge-role trace without changing public `CompileOutput`; web and
   native workshop bindings consume that trace instead of rebuilding node/outlet indexes and replaying
   every loop. Failed compilation emits no partial trace.
7. **The tubing gauge contract is domain-owned.** The catalog and lookup now live in
   `src/domain/workshop/gauges.ts`; store sanitization, routing/writeback, and UI presentation consume
   the same neutral module. Persisted ids, SI dimensions, order, labels, derived expressions, and the
   native header mirror are unchanged and directly pinned by mirrored contract tests.
8. **Plate-run derivation is a pure, directly gated selector.** `src/store/plateInput.ts` now owns
   effective coolant temperature, load total, channel eligibility, flooded-source/charge assembly,
   and final `PlateSimInput` construction. `plateSlice.runPlate` retains only coordinator admission and
   async worker lifecycle. Unavailable optional branches are genuinely absent, matching native
   `AppState::plateInput()`; flooded controls and load-source optional-key presence are preserved.
9. **The web app store is decomposed into directly gated seams.** `src/store/appStore.ts` is now a
   small composition root instead of a 1,132-line policy container. Public contracts live in
   `appStoreTypes.ts`; graph transitions in `graphActions.ts`/`graphSlice.ts`; cycle lifecycle in
   `cycleSlice.ts`; imported-mesh transitions in `plateMeshState.ts`; Plate Lab lifecycle in
   `plateSlice.ts`; and design parsing, adoption, and cross-store commit in
   `designFile.ts`/`designAdoption.ts`/`persistenceSlice.ts`. Workshop persistence sanitization moved
   to the Zustand-free `workshopState.ts`. Each policy seam has direct tests; `appStore.test.ts` is
   retained only for composition and cross-store wiring.

   The extraction also closes adapter defects exposed by the transition matrices: React Flow
   node/edge add and replace events now stale cycle results just like removals, removing a selected node
   through React Flow clears selection, and malformed non-object `edge.data` is discarded instead of
   rejecting an otherwise usable design. The mirrored native node-id allocator now also checks its
   one-billion suffix cap before multiplication, so overflow-sized persisted ids are ignored without
   invoking signed-overflow undefined behavior.
10. **The native `main.cpp` milestone is complete.** The 18-line entrypoint parses options, prints the
    banner, invokes the exhaustive headless bridge, or transfers ownership to `runWindowedApp`.
    Credits, shared AppState source loading, Builder layout, save round-trip, Workshop, cycle, legacy
    field/3D/async Plate, and Plate E2E families now have cohesive app-local modules. Slice colorization,
    STL import, and the exact embedded-font initializer are shared rather than duplicated. Whole Plate
    input/result canonicalization lives in `plate_cli_json.{hpp,cpp}` in the app lane, with direct
    optional-presence and NaN-shape tests; no `PlateSimResult` adapter was added to `cryo_core`.

    `window_app.cpp` now owns the GLFW/Vulkan/ImGui session. Its RAII order flushes Workshop route
    writeback, device-idles and destroys ImGui textures, joins `SolverThread`, shuts down ImGui backends,
    then destroys `GpuWindow`. Run/Save flush visible debounced routes before consuming the graph;
    Load/Demo flush the old graph before replacement. Window startup has one fail-closed staging policy:
    `--open`/`--mesh` are no longer silently ignored, source modes are mutually exclusive, and the two
    demo Run latches submit only after successful engine boot. Cycle-completion navigation intent is
    stored beside its generation token instead of inferred from whichever tab is visible later.

    Worker readiness/error is read directly from `AppState`; the former shell/chrome mirrors and dead
    SolverThread labels/engine-description transport are gone. `WindowAsyncController` now applies an
    ordered value-event batch for boot, Plate completion/progress, staged runs, and cycle completion.
    `AppState` remains the sole token/revision acceptance authority; the controller emits only worker
    submissions, viewport-refresh intent, and diagnostics. Cycle admission structurally flushes pending
    Workshop writes before compilation, startup Run selection is one typed `None`/cycle/Plate value, and
    a missing cycle-navigation sidecar fails safe by preserving the current view and reporting the broken
    invariant. Window-facing completions require ownership tokens; a tokenless transport regression now
    fails the owned run loudly and releases the coordinator instead of stranding the UI in Busy.

    `window_frame_renderer` checks every fallible acquire/record/submit/present operation and reports
    `Presented`/`Rebuild`/`Fatal`; only a successful present advances `--frames`, and zero-extent bounded
    runs fail instead of spinning or false-greening. Native Save also reports create/write failures. One
    mirrored view registry now owns stable dock keys, tab labels, and window titles. A pure transition
    plan pins all view enter/exit combinations and leave-first Workshop flushing; first sight is an
    initial mount, fixing staged Plate Lab startup that previously overwrote a non-default `--cam` as a
    synthetic Builder-to-Plate transition. The residual window controller is 934 lines, down from the
    original 2,398-line `main.cpp`. Direct controller/transition tests and a real-window CTest pin basic,
    Workshop-unmount, startup-file/mesh staging, interactive-GPU-rejection, active-worker shutdown,
    post-init failure, and clean frame-presentation paths.
11. **Immediate-mode UI edits now have explicit transaction and component-lifetime policy.** Inspector
    structural controls (refrigerant, condenser mode/medium, Plate Lab link, flooded mode) are captured
    as typed intents, submitted after numeric blur, and applied to the current node payload. Plate Lab
    number drafts carry conditional domains, render-pass liveness, and structural generations, so a
    hidden field or index-reused heat-source row cannot resurrect stale text. Material, wetted-mode,
    channel-enable/source, preset, duplicate, remove, and add actions apply after the old subtree submits;
    their pure transitions are directly tested. Plate Run is coalesced in a frame-local command queue and
    drains only after Controls, Channels, Load Map, and Results have all processed blur.

    Load-map move/resize still uses pointer-down geometry, but now merges it over current metadata, so a
    label, power, or contact-resistance edit committed after pointer-down survives. That behavior is kept
    expression-for-expression in `loadMapModel.ts` and `loadmap.cpp`, with mirrored regression tests.
12. **Plate Lab presentation and native renderer boundaries are explicit.** Mirrored pure models now own
    Geometry body rows, voxel estimates, same-choice/no-op transitions, number-field parsing/lifetime,
    and the complete Results display matrix. The renderers consume display-ready strings, tones, chips,
    tooltips, optional sections, and apply-state policy instead of rediscovering them beside ImGui/JSX.

    Each accepted Plate run captures its paired load sources, actual channel correlation, and matching
    compiled-loop/TXV context. Completion publishes result and provenance atomically only while the
    token/revision owner is current; mesh replacement, re-derivation, and design adoption clear both.
    Junction estimates and channel comparisons therefore cannot silently use settings edited after the
    solve. Native body/results presentation caches use weak result/import ownership, retain no grids, and
    are cleared with the Plate Lab component state on unmount.

    The native `plate_panels.cpp` monolith is gone. Its adapter-only rendering is split into
    shared widgets, Geometry, Controls/Channels, and Results translation units, while Load Map depends
    directly on the view-model/widget seams instead of the panel facade. An adversarial source audit
    found no string, ImGui-id, order, card-nesting, deferred-transaction, linkage, or cache-lifetime drift.
13. **The Workshop Tube Inspector is a tested presentation/intent seam.** Mirrored pure models now own
    tube/waypoint selection, missing-edge/route states, endpoint naming, gauge options, all geometry/live
    readouts, bend/collision copy, and exact display formatting. Gauge edits produce an explicit no-op or
    owned route/writeback plan; adapters apply `setRoute` before scheduling and never retain record
    pointers across mutation. Unknown requested gauges are rejected, while a defensive invalid stored id
    now displays and resolves consistently through the declared 3/8-inch default.

    The native Inspector renderer lives in its own translation unit and applies frame intents only after
    the old ImGui subtree closes, re-reading the current edge/route first. Shared Workshop panel widgets
    have one owner, including the Tube-specific filled stale badge. Keyboard and button deletion now both
    call `deleteTubeEdge`, removing the obsolete inline copy of cancel → graph-delete → selection cleanup.
    The web component is a store/DOM adapter; `workshop_view.cpp` is down from 1,007 to 690 lines and now
    coordinates the focused Inspector adapter instead of deriving its policy inline.

Recorded, accepted: this extraction normalizes unavailable `channels`/`flooded` input fields from
own-properties holding `undefined` to true absence. Worker dispatch, solver results, canonical JSON,
and golden bytes are unchanged. Selector inputs are typed, sanitized store state; raw in-memory empty
manual refrigerant strings and NaN qualities remain outside that contract, so their pre-existing
web/native edge semantics are intentionally not expanded into this refactor.

Recorded, accepted: the app-local Plate CLI diagnostic schema retains its historical null/elision
contract: unavailable input `channels`/`flooded` and result `error`/`channels` serialize as `null`,
while result `flooded`/`contactSources` are absent unless their opt-in inputs produced them. This is
separate from the engine's optional-result presence contract and is byte-pinned in
`plate_cli_json_test.cpp`; the refactor does not silently normalize existing CLI artifacts.

Recorded, accepted: graph → workshop existence synchronization remains owned by the mounted
`WorkshopView`; design loading does not eagerly seed placement/routes. `persistenceSlice.ts` is the
only app-store cross-store commit seam. The web loader also retains its existing typed, narrow
unknown-key behavior, while native keeps its broader document-backed preservation; expanding those
formats into exact unknown-field parity is not part of this responsibility refactor.

Recorded, accepted: the store refactor intentionally removes raw mutable `workerStatus` and
`cycleRunning` fields from the web root state. Consumers migrate to `selectWorkerStatus` and
`selectCycleRunning`, both derived from `engineCoordinator`; native exposes equivalent derived methods.
This is a deliberate source-level selector API migration, not a claim of exact runtime state-shape
compatibility. The established action and type re-export surface otherwise remains composed at
`appStore.ts`.

These changes do not alter solver arithmetic, engine optional-result presence, canonical JSON schemas,
or golden bytes.

## Verification evidence

- `npm test`: 88 files, 1,131 tests passed.
- `npx tsc -b`: passed.
- `npm run lint`: passed with pre-existing warnings only.
- `npm run goldens:check`: all 14 system goldens matched.
- `npm run goldens:modules:check`: all 55 module goldens matched.
- `node scripts/export-design-fixtures.mjs --check`: all four fixtures matched.
- Full `dev-w64devkit-full` native build: passed.
- `ctest --test-dir native/build/dev-w64devkit-full -LE gpu --output-on-failure`: 130/130 passed.
- `ctest --test-dir native/build/dev-w64devkit-full -L gpu --output-on-failure`: 8/8 passed
  on an AMD Radeon RX 6800M.
- `CRYO_BUILD_COOLPROP=OFF` Cryo Studio build: passed; `--run-cycle` failed loudly with
  the intended exit code 1 diagnostic.
- `cryostudio.exe --frames 60`: rendered 60 frames and shut down cleanly.
- `git diff --check`: passed.

## Ranked remaining risks (three broad milestones)

### 1. Worker lifecycle and mailbox consolidation remain incomplete

The cross-engine readiness race is resolved by mirrored coordinators: cycle and plate requests share an
exclusive, generation-tagged claim, status is derived from availability plus ownership, and both conflict
directions are directly tested. Revision-owned completion and token-tagged progress also have direct web,
AppState, and `SolverThread` gates. Remaining web lifecycle gaps are timeout/cancellation policy and a
`messageerror` path. Native still has parallel boot/cycle/raw-plate/auto-plate mailboxes, one shared
token-tagged progress snapshot, and duplicated plate execution paths.

Next slice: add gates for worker decode failure and the legacy native `submit()` path, then consolidate the
native plate mailboxes behind a typed job envelope without changing coalescing or command precedence.

### 2. Workshop UI presentation, interaction, and mutation still share one controller

The Plate Lab and Tube Inspector seams are now decomposed and directly gated. `window_app.cpp` remains
934 lines, but its risky async, staging, transition, and frame policies are already extracted; most of
what remains is cohesive GLFW/Vulkan/ImGui lifetime and top-level composition. The remaining Workshop
hotspot is the 690-line `ui/workshop/workshop_view.cpp`: its HUD still derives a multi-state result matrix
and P-h metadata beside ImGui, while the viewport block combines rendering with pointer/keyboard input
translation. Direct UI-policy coverage remains thinner there than for the extracted Inspector.

Next slice: extract the mirrored, display-ready Workshop HUD presenter and focused renderer, then isolate
the viewport input adapter. Leave the cohesive Vulkan `workshop_renderer.cpp` and window-session RAII
intact unless behavior evidence identifies a concrete seam.

### 3. Validation and architecture documentation are accretive

`moduleGoldens.ts` contains generators for ten unrelated modules, while fixture-envelope construction is
duplicated by tests and scripts. Architecture documentation also contains older persistence/native-app
history interleaved with current contracts.

Next slices: split module-golden builders by module behind one registry, centralize envelope generation,
then continue the architecture truth pass from executable contracts and the current design version.

## Refactoring guardrails

- Preserve the TS-first/native-mirror arithmetic and optional-field presence rules.
- Treat canonical dumps and warning-code multisets as contracts, not convenience serializers.
- Prefer extracting pure policy/selectors before rearranging solver code.
- Require a focused behavior gate before consolidating any mailbox, traversal, or persistence path.
- Do not use line count alone: `types.ts`, `moduleGoldens.ts`, and the plate solvers are large for different
  reasons and need different treatment.
