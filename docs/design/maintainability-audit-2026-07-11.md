# Maintainability audit — 2026-07-11

Scope: current web and native implementations at `efbbb46`, with emphasis on change coupling,
duplicated policy, mixed responsibilities, and validation blind spots. Large deterministic solver files
were not classified as spaghetti merely because they are large.

## Executive finding

The codebase is not uniformly spaghetti. The physics kernels, contract types, and golden builders are
dense but mostly cohesive and heavily gated. The serious maintainability risk is concentrated at the
application seams: global stores, native shell dispatch, duplicated UI/store policy, worker mailboxes,
and fragmented validation ownership.

## Changes made in this pass

1. **Web design loading is validated before state mutation.** Unsupported versions no longer load, and
   malformed plate/load-map fields cannot poison typed simulation state. The pure validation rules live
   in `src/store/designValidation.ts`, outside the Zustand initializer. Unknown load/source extension
   keys remain round-trippable. Web/native missing-field defaults are aligned, and native rejects
   oversized numeric version tokens before narrowing them to `int`.
2. **Flooded-pool eligibility has one native owner.** `AppState::effectiveFloodedSpec()` now supplies both
   solver input and the Plate Lab's charge-derived-level state. This mirrors the existing web selector
   and removes an independent UI reimplementation.
3. **Native argv parsing is isolated and directly tested.** `cli_options.{hpp,cpp}` owns the flag
   contract; `main.cpp` retains observable command precedence and dispatch. This removes parser growth
   from the Vulkan/ImGui shell and gives every current flag family a window-free test.
4. **Native golden ownership is fail-closed.** `validation/golden/native-ownership.json` maps every
   system case to its primary ctest and aggregate-ledger mode. Shared discovery rejects missing, extra,
   or malformed ownership, and `cryoparity` now distinguishes executed cases from named delegations.

These changes do not alter solver arithmetic, optional-result presence, canonical JSON, or golden bytes.

## Verification evidence

- `npm test`: 60 files, 918 tests passed.
- `npx tsc -b`: passed.
- `npm run lint`: passed with pre-existing warnings only.
- `npm run goldens:check`: all 14 system goldens matched.
- `npm run goldens:modules:check`: all 55 module goldens matched.
- `node scripts/export-design-fixtures.mjs --check`: all four fixtures matched.
- Full `dev-w64devkit-full` native build: passed.
- `ctest --test-dir native/build/dev-w64devkit-full -LE gpu --output-on-failure`: 102/102 passed.

## Ranked remaining risks

### 1. The web app store remains a god object

`src/store/appStore.ts` still owns graph mutations, worker lifecycle, cycle and plate orchestration,
mesh derivation, persistence adoption, and cross-store synchronization. It also imports the graph
compiler from `ui/builder`, reversing the desired domain dependency direction.

Next slices:

- Continue moving design parsing/adoption into the new pure design-file module.
- Move graph compilation to a domain module consumed by both store and UI.
- Extract plate-input derivation as a pure selector with direct truth-table tests.

### 2. Native `main.cpp` remains a shell god object

After parser extraction it still combines headless validation runners, canonical dump construction,
golden comparison, window/Vulkan lifecycle, solver polling, and view composition. The existing
`workshop_cli.cpp` is the right precedent.

Next slice: introduce per-family headless runners behind
`std::optional<int> runHeadlessCommand(const Options&)`, preserving the current first-match precedence.
Keep whole-result plate canonicalization in the app lane; do not move it into `cryo_core`.

### 3. Solver activity/mailbox state has accreted independently

Web cycle runs update a global busy status while plate runs do not, yet the status bar and cycle controls
trust that global field. This is a concrete race, not only a presentation inconsistency: a plate solve can
start while the store still reports `ready`; if cycle and plate requests overlap, whichever completion
writes `ready` first can make the engine appear available while the other job is still queued or running.
Adding a second `busy` assignment would retain the race because the state is a shared boolean rather than
derived from active jobs. The web worker client also has no timeout, cancellation, or `messageerror` path.
Native `SolverThread` reports aggregate activity more truthfully, but has parallel
boot/cycle/raw-plate/auto-plate mailboxes, one shared progress/note channel, and duplicated plate execution
paths.

Next slice: specify a typed job coordinator with generation IDs, stale-result suppression, separate
availability and active-job state, and per-job progress. Disable or deliberately queue conflicting UI
actions from that derived state. Add gates for the legacy native `submit()` path before consolidating it.

### 4. Graph topology is replayed after compilation

`src/ui/workshop/bindings/segments.ts` calls `compileGraph` and then walks the graph again to recover edge
roles. The native workshop live-binding code mirrors the replay. Topology changes therefore require two
walkers on both platforms to remain synchronized.

Next slice: have the compiler emit an internal trace from its existing step/closing-edge data, without
changing the public `CompileOutput`; consume that trace in both workshop bindings.

### 5. Imperative UI controllers need pure state-machine seams

`Viewport3D.tsx` coordinates resource setup, disposal, recoloring, slicing, camera, and gizmo effects in
one component. `LoadMapEditor.tsx` combines a pointer state machine, CRUD/preset policy, store effects,
and rendering. Native already has a pure, tested load-map model.

Next slice: port the native load-map interaction/model boundary back to TypeScript and leave only DOM
binding and JSX in `LoadMapEditor.tsx`.

### 6. Validation and architecture documentation are accretive

`moduleGoldens.ts` contains generators for ten unrelated modules, while fixture-envelope construction is
duplicated by tests and scripts. `docs/ARCHITECTURE-v2.md` also describes older persistence and native-app
states as current.

Next slices: split module-golden builders by module behind one registry, centralize envelope generation,
then update architecture text from the executable contracts and current design version.

## Refactoring guardrails

- Preserve the TS-first/native-mirror arithmetic and optional-field presence rules.
- Treat canonical dumps and warning-code multisets as contracts, not convenience serializers.
- Prefer extracting pure policy/selectors before rearranging solver code.
- Require a focused behavior gate before consolidating any mailbox, traversal, or persistence path.
- Do not use line count alone: `types.ts`, `moduleGoldens.ts`, and the plate solvers are large for different
  reasons and need different treatment.
