# 1B · Undo and redo in every view

The native app gets one undo history for the whole design: Builder graph, inspector and ambient edits, Workshop part moves and tube routes, and Plate Lab. An engineer can delete a part, rewire a port or reshape a tube, check the effect, and step back without losing hand-routed work or file content.

**Size:** M, 9.5 to 13 engineer-days. **Depends on:** 1A.

Basis for the estimate: Snapshot, transaction and bound code exists for Plate Lab; new work is four slices, marks, document preservation, settle and restore order, and shell wiring, all testable in the app ctest harness. The graph_io export and the demo entry moved to 1A; the save-point dirty test and the replace-hook clear moved in. Net effort is unchanged.

## What the user gets

- Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z work in Builder, Workshop, Plate Lab and Results, and Edit > Undo and Redo are enabled in every view.
- Menu items name the action, for example 'Undo Delete condenser' or 'Undo Move tube route'.
- Undoing a delete or a rewire brings back the part, its wires, its 3-D position and the tube's waypoints and gauge, even after a save in between.
- One drag, one committed number field or one Delete press is one step. Opening a view, auto-routing and tube line updates never add steps.
- After a physics undo the results show as stale and a running solve cannot publish. Undoing a pure layout move leaves results and running solves alone.
- Undo of an edit made in another view shows a 4 s notice in the top bar.

## How it works today

| Behaviour | Code |
| --- | --- |
| Plate Lab history stores immutable snapshots of authored plate fields only; imported geometry is shared. It is capped at 64 entries and 128 MiB of distinct geometry. | [app_state.cpp:860](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L860), [app_state.cpp:873](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L873), [app_state.cpp:898](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L898), [app_state.cpp:955](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L955) |
| A transaction is opened every frame and committed at frame end when no mouse button is down and no widget is active. Plate undo resets Plate Lab drafts and the transient run. | [window_app.cpp:1624](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1624), [window_app.cpp:1625](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1625), [window_app.cpp:1800](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1800) |
| Edit shows 'Undo plate edit' and 'Redo plate edit'. Menu items and shortcuts are enabled only in Plate Lab. | [window_app.cpp:1635](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1635), [window_app.cpp:1656](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1656) |
| Builder edits write AppState with no history: canvas Delete, wire drop, node drag on every mouse move, palette add, inspector data and ambient fields, and the Delete part button. | [builder_canvas.cpp:637](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/builder/builder_canvas.cpp#L637), [builder_interaction.cpp:170](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/builder_interaction.cpp#L170), [builder_interaction.cpp:131](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/builder_interaction.cpp#L131), [builder_interaction.cpp:97](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/builder_interaction.cpp#L97), [builder_palette.cpp:242](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/builder/builder_palette.cpp#L242), [inspector.cpp:436](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/builder/inspector.cpp#L436), [inspector.cpp:516](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/builder/inspector.cpp#L516), [inspector.cpp:615](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/builder/inspector.cpp#L615) |
| Workshop edits have no history: one setTransform per part drag, waypoint commit and double-click insert (both freeze the route), port-click connect, Delete of tube, waypoint or part, and the tube inspector gauge change and delete. | [interaction.cpp:365](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/workshop/interaction.cpp#L365), [interaction.cpp:194](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/workshop/interaction.cpp#L194), [interaction.cpp:181](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/workshop/interaction.cpp#L181), [interaction.cpp:232](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/workshop/interaction.cpp#L232), [interaction.cpp:467](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/workshop/interaction.cpp#L467), [tube_inspector.cpp:179](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/workshop/tube_inspector.cpp#L179) |
| HVJ-04 is confirmed on both apps: a wire onto an occupied handle silently removes the old edge. Its route is pruned on the next mounted Workshop frame by syncToGraph. | [app_state.cpp:1156](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1156), [graphActions.ts:96](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/graphActions.ts#L96), [workshop_state.cpp:153](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/workshop_state.cpp#L153), [workshop_view.cpp:572](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/workshop/workshop_view.cpp#L572), [workshop_state.hpp:41](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/workshop_state.hpp#L41) |
| Derived writes happen in later frames: routeSync regenerates auto-routes and schedules a 300 ms writeback that derives the line at schedule time. deleteTubeEdge cancels pending writes; unmount flushes them. | [workshop_view.cpp:598](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/workshop/workshop_view.cpp#L598), [writeback.hpp:35](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/tubes/writeback.hpp#L35), [deleteTube.cpp:23](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/tubes/deleteTube.cpp#L23), [workshop_view.cpp:672](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/workshop/workshop_view.cpp#L672) |
| moveNode touches no revision. setAmbient advances only cycleInputRevision. Structural and data edits call invalidateGraphInputs. applyLoadSources advances the plate revision and writes Q into the linked cold-plate node. | [app_state.cpp:1122](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1122), [app_state.cpp:1287](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1287), [app_state.hpp:822](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/app_state.hpp#L822), [loadmap.cpp:1030](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/loadmap.cpp#L1030) |
| finishRunCycle discards a result whose captured revision is stale, and bumps plateInputRevision on publish. Plate undo resets plate results; its revision bump comes only from applyLoadSources. | [app_state.cpp:1318](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1318), [app_state.cpp:1327](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1327), [app_state.cpp:2018](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2018) |
| serializeDesign is const but patches the backing document; patchGraph erases removed ids and appends unknown ids at the tail. Opening a file clears history; Load Demo only calls setGraph. Web: no undo, Load Demo replaces at once. | [app_state.cpp:3070](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L3070), [graph_io.cpp:499](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/graph_io.cpp#L499), [app_state.cpp:3391](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L3391), [window_app.cpp:511](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L511), [TopBar.tsx:110](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/layout/TopBar.tsx#L110) |

## Design

### Data model: snapshots, not commands

Generalise PlateEditHistory (app_state.cpp:860) into DocumentHistory in new private files libs/app/src/edit_history.{hpp,cpp}. Each entry is a DocumentSnapshot of immutable shared slices that are exactly 1A's documentKey sections: graph (nodes, edges), ambient, workshop (transforms, routes) and plate. The plate slice uses the single plate registry, copyPlateAuthoring plus plateSectionToOjson (app_state.cpp:873-907), through today's capturePlateAuthoring. A doc companion holds copies of the backing document's nodes, edges and workshop subtrees. It is the byte backing of those sections, not a new section. An unchanged slice reuses its pointer. Selection, cameras, collisions, results and nodeCounter\_ stay out, so ids stay monotonic. A new persisted field joins copyPlateAuthoring and plateSectionToOjson, or a named slice, in the same PR. Non-persisted UI state, such as 2F's sink stash, stays out of both. Snapshots win because the state is small: the 4-node Workshop fixture is 10,129 bytes and geometry is shared. Commands would need inverses for about 15 mutators and their side effects, which is where HVJ-04 loses data.

### Recording: explicit edit marks

AppState::markUserEdit(label) keeps the first label and app.view while a transaction is open, and does nothing otherwise, so headless paths are unchanged. moveNode, deleteNode, deleteEdge, onConnect, addPart, updateNodeData and setAmbient mark themselves; setEdgeLine never does. setGraph does not mark: it is a replace primitive, used by 1A's demo path and window_staging.cpp:68. Workshop sites mark explicitly: part drag release, commitWaypoints, insertWaypointAt, waypoint delete and the gauge change. The three apply methods mark first, so their label wins: applyPlateToLoop (app_state.cpp:2562), applyPlateLoopToLoop (:3005) and applySecondaryLoopToEvaporator (:3032). So 2F's Evaporator Apply is one undoable step. Rule for every spec: user mutators mark themselves; derived writers (routeSync, writeback, finishRun\*, 2A port derivation) never mark. One committed 2A generator field, one 2B port pick and one Evaporator Apply each make exactly one step. commitDocumentEdit pushes when a mark is set and a slice differs by value, or when today's plate check fires. Otherwise it refreshes changed slices in place. So syncToGraph, routeSync, writeback ticks, async completions and finishRunCycle never add steps. The Select Uniform pair (window_app.cpp:1429) becomes a document commit.

### Settled lines and document preservation

Before a marked commit the shell calls flushWorkshopWrites, so each entry's edge.line matches its routes. Restore then runs a synchronous settle (settleWorkshop at workshop_cli.cpp:112, without syncToGraph) when routes exist. That covers auto-routes regenerated after a commit. AppState keeps a mutable docGeneration\_, bumped by serializeDesign and loadDesign. A snapshot copies doc subtrees only when it moved. Restore writes them back, so a re-added node returns at its old index with its unknown keys.

### Restore, staleness and solves

undoEdit and redoEdit return a RestoreReport {plateChanged, physicsChanged, label, view}. Order: plate first (today's sequence with applyLoadSources), then graph, ambient, workshop and doc slices, then settle, then staleness once. plateChanged uses samePlateAuthoring, not pointers. physicsChanged compares graph_io::graphKey(nodes, edges, includePositions=false) plus ambient, before against after. 1A's first PR exports buildNodeObject and buildEdgeObject and adds graphKey. Today both sit in graph_io.cpp's anonymous namespace (:27-393, definitions at :217 and :350). 1B changes no graph_io code. If either is true, call markPlateInputChanged and invalidateGraphInputs explicitly and set cycleStale = (cycleResult != nullptr). A layout-only undo bumps nothing, so a running solve still publishes. Results are never revived. The shell resets Plate Lab drafts and the transient run only when plateChanged.

### User interface

One global linear history, because the domains write each other. Edit shows 'Undo \<label>' and 'Redo \<label>' in all views with Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z under today's guard; a focused text field keeps its own Ctrl+Z. The restore lambda flushes writes, restores, calls workshopViewUnmounted and a new builderEditRestored (clears wire, drag, drafts and dangling selections; keeps pan and zoom), then begins a transaction. Undo never switches view. If the entry's view differs, ChromeState shows a 4 s notice using the loadError banner pattern. Edit keeps its place between File and Simulate (window_app.cpp:1655, :1666). Menu merge order is 1A, then 1B, then 1C's Export submenu, then 1D's Help. Load Demo is 1A's document replace behind the save prompt; it adds no entry. No docs/user page exists today. If one quotes 'Undo plate edit' when 1B merges, 1B updates it in the same commit.

### Bounds, serial and boundaries

Keep 64 entries and 128 MiB of geometry (trimPlateHistory), plus a 16 MiB budget for other slices from estimates fixed at capture. Every document replace clears DocumentHistory: Open, Open Recent, New, demo and Recover. The clear replaces plateEditHistory\_.reset() in loadDesign's reset tail (app_state.cpp:3391). 1A's resetForDocumentReplace() reuses that tail through afterDocumentReplaced, so it clears DocumentHistory too. Saves keep history; 1B does nothing in afterDocumentSaved. setGraph alone does not clear history. documentEditSerial() is an internal history identity only: commit creates one, undo and redo restore the stored one, derived refreshes keep it. It is not a dirty signal. 1A's value-based documentDirty() is the only dirty mechanism, and 1B never calls markDocumentSaved. Undo to the save point reads clean because restore reproduces the saved bytes. The \*PlateEdit methods stay as wrappers; cancelPlateEdit stays plate-only because only a test calls it. app_state.hpp is [F]-owned (libs/app/CMakeLists.txt:10). 1B's header changes join phase 1's single [F] work item with 1A's. One adversarial review runs before gate 1 (CLAUDE.md:207-208).

## Design file

- **Change:** None. History is session state and is never written to the design file.
- **Versioning:** No version bump. Older and web-authored v5 files load as today; opening a file starts an empty history.
- **Web app:** No key is added, so round-trip and solving are unaffected. The web gets no undo in this spec and keeps the HVJ-04 silent replacement (src/store/graphActions.ts:96-108) and instant Load Demo (src/ui/layout/TopBar.tsx:110). Phase-1 sign-off must not treat HVJ-04 as closed on the web.

## Changes by file

| File | Kind | Change |
| --- | --- | --- |
| `native/libs/app/src/edit_history.hpp` | add | DocumentSnapshot slices (graph, ambient, workshop, plate, doc companion), DocumentHistory, RestoreReport, physics key over 1A's graph_io::graphKey, byte estimate, settle helper. |
| `native/libs/app/src/edit_history.cpp` | add | Implementation, generalised from the PlateEditHistory block at app_state.cpp:860-970. |
| `native/libs/app/src/app_state.cpp` | modify | begin/commit/undo/redo document edits replacing :1956-2041; marks in graph mutators (not setGraph) and the three apply methods (:2562, :3005, :3032); DocumentHistory clear replacing plateEditHistory\_.reset() at :3391, reused by 1A's resetForDocumentReplace(); docGeneration\_ in serializeDesign and loadDesign; plate wrappers. |
| `native/libs/app/include/cryo/app/app_state.hpp` | modify | [F] API: beginDocumentEdit, commitDocumentEdit, markUserEdit, hasPendingUserEdit, undoEdit, redoEdit, canUndo, canRedo, undoLabel, redoLabel, documentEditSerial (history identity only), EditHistoryStats. Listed in phase 1's single [F] work item with 1A. |
| `native/libs/app/src/workshop/interaction.cpp` | modify | markUserEdit at part drag release, commitWaypoints, insertWaypointAt and waypoint delete. |
| `native/apps/cryostudio/ui/workshop/tube_inspector.cpp` | modify | markUserEdit('Change tube gauge') before applyTubeGaugeChangePlan. |
| `native/libs/app/CMakeLists.txt` | modify | Add edit_history to the source list and the test foreach list (:101-113). |
| `native/libs/app/tests/edit_history_test.cpp` | add | New ctest app::edit_history. |
| `native/libs/app/tests/interaction_test.cpp` | modify | Gesture, gauge change and port-click connect cases inside transactions. |
| `native/apps/cryostudio/window_app.cpp` | modify | Document transaction, flush before marked commit, shortcuts in all views, labelled Edit menu, restore lambda, notice, Select Uniform pair. No demo code: 1A's replace hooks clear DocumentHistory. |
| `native/apps/cryostudio/ui/builder/builder_view_model.hpp` | modify | Declare builderEditRestored. |
| `native/apps/cryostudio/ui/builder/builder_view_model.cpp` | modify | builderEditRestored beside builderViewUnmounted (:102). |
| `native/apps/cryostudio/tests/builder_view_model_test.cpp` | modify | builderEditRestored keeps the view and clears dangling selection. |
| `native/apps/cryostudio/ui/chrome_state.hpp` | modify | Undo notice text and deadline. |
| `native/apps/cryostudio/ui/top_bar.cpp` | modify | Draw and expire the notice. |
| `native/apps/cryostudio/README.md` | modify | 'Editing and undo' section: scope, shortcuts, exclusions. |
| `docs/PLAN-v2.md` | modify | Dated, append-only amendment recording the [F] decisions; epic and decision numbers come from the kickoff owner. |
| `CLAUDE.md` | modify | Add the markUserEdit sentences to 1A's combined 'document state' block: user mutators call markUserEdit; derived writers never do. No separate 1B rule. |
| `AGENTS.md` | modify | Same edit, byte-identical below the header line, in the same commit (CLAUDE.md:12). |

## Build steps

1. **History core with graph, ambient and plate slices** (3-4 days). edit_history files, marks in AppState mutators, commit and restore, serial, bounds, plate wrappers. No 1A prerequisite. Test: app::edit_history graph cases; app::geometry_document and app::app_state stay green unedited.
2. **Document subtree preservation** (1-1.5 days). docGeneration\_, copy-on-change doc slice, write-back on restore. Test: byte-equality with a save between edit and undo, plus an unknown-key node. The save-point dirty test needs 1A's documentDirty().
3. **Workshop slice and settled lines** (2-2.5 days). Workshop slice, explicit marks in interaction.cpp and tube_inspector.cpp, settle on restore. Test: app::interaction cases and the settled-line case.
4. **Restore order and staleness** (1-1.5 days). RestoreReport, plate-first order, physics versus layout key, explicit revision bumps. Needs graph_io::graphKey from 1A's first PR. Test: solve publication cases.
5. **Shell integration** (2-2.5 days). Menu, shortcuts, flush before marked commit, restore lambda, builderEditRestored, notice. Needs 1A's File menu, newDesign and replace hooks, which clear DocumentHistory. Merge after 1A and before 1C's Export submenu and 1D. Test: cryostudio::builder_view_model, the replace-boundary case and the manual script.
6. **Docs and [F] review** (0.5-1 days). README, dated PLAN-v2 amendment, markUserEdit sentences in 1A's combined CLAUDE.md and AGENTS.md block. List header changes in phase 1's single [F] item; one adversarial review before gate 1.

## Acceptance tests

1. **Delete, save, undo restores file bytes** (unit)
    - Where: native/libs/app/tests/edit_history_test.cpp (ctest app::edit_history, labels cpu;app); fixture via CRYO_NATIVE_FIXTURES_DIR as in body_material_test.cpp:131-134
    - How: Load native-workshop-edited-precision.design.json with "vendorNote":"keep" added to the demo1-cond node. Run the settle helper, S0 = serializeDesign(). Transaction: deleteNode demo1-cond, commit. S1 = serializeDesign(). undoEdit, then redoEdit.
    - Passes when: After undo, serializeDesign() equals S0 byte for byte, demo1-cond is the 2nd node and vendorNote is present. After redo it equals S1.
2. **Undo to the save point reads clean** (unit)
    - Where: app::edit_history (needs 1A's documentDirty() and afterDocumentSaved)
    - How: Same fixture, settled. Record a save through 1A's save path. Transaction: deleteNode demo1-cond, commit. Check documentDirty(). undoEdit, check again. redoEdit, check again.
    - Passes when: documentDirty() is true after the delete, false after undo with serializeDesign() equal to the saved bytes, and true after redo. 1B never calls markDocumentSaved.
3. **Rewire onto an occupied port is reversible (HVJ-04)** (unit)
    - Where: app::edit_history
    - How: Same fixture. begin; onConnect demo1-plate:out to demo1-cond:in; commit. begin; syncToGraph; commit. undoEdit.
    - Passes when: First commit returns true, second false, one entry total. Route demo1-e-comp-cond has 3 waypoints, gaugeId '1/2', autoRouted false; the new edge id is absent.
4. **Coalescing and derived writes add no steps** (unit)
    - Where: app::edit_history
    - How: One transaction with 200 moveNode calls, commit. Then 250 idle frames. Then frames with only syncToGraph, a writeback tick, and finishRunCycle.
    - Passes when: Exactly one entry. EditHistoryStats captures and key builds do not rise on idle frames (the geometry_document_test.cpp:212-226 pattern). canUndo label stays 'Move ...'.
5. **Settled line after quick successive drags** (unit)
    - Where: app::edit_history
    - How: handlePointer DragWaypoint on edge A at t=0, commit with flush; drag a second waypoint at t=100 ms, commit with flush. Destroy the writeback (Builder view). undoEdit.
    - Passes when: For every routed edge, edge.line equals deriveLineSpec of its resolved route.
6. **Solves after layout and physics undo** (unit)
    - Where: app::edit_history
    - How: engineReady({}); publish result R1 via beginRunCycle and finishRunCycle. Start run 2; moveNode, commit, undo; finish run 2 with R2. Start run 3; updateNodeData, commit, undo; finish run 3 with R3.
    - Passes when: After run 2, cycleResult is R2. After run 3, cycleResult is R2 and cycleStale is true. plate.result is untouched by both undos.
7. **Workshop gestures are undoable with labels** (unit)
    - Where: native/libs/app/tests/interaction_test.cpp (ctest app::interaction), FakeWriteback harness at :99-106
    - How: Inside separate transactions: DragWaypoint Down, Move, Up; double-click insert; port-click connect; handleKey Delete on a tube. Undo each.
    - Passes when: Each yields one entry with labels 'Move tube route', 'Insert waypoint', 'Connect ...', 'Delete tube'. After each undo, routes and edges equal the pre-gesture values.
8. **Bounds, boundaries and serial** (unit)
    - Where: app::edit_history
    - How: Commit 80 edits. Record serial K, edit, undo, redo. loadDesign. Separately, edit, then run 1A's demo replace path (resetForDocumentReplace).
    - Passes when: 64 undo entries. Serial after undo differs from K's successor and equals K; redo restores the successor. loadDesign leaves canUndo and canRedo false. The demo replace also leaves canUndo and canRedo false.
9. **Builder restore keeps the view** (unit)
    - Where: native/apps/cryostudio/tests/builder_view_model_test.cpp (ctest cryostudio::builder_view_model)
    - How: Set pan, zoom, a wire, a drag and selectedEdgeId naming a missing edge. Call builderEditRestored.
    - Passes when: Pan and zoom are unchanged; wire, drag, inspector drafts and selectedEdgeId are cleared.
10. **Existing plate history unchanged** (headless)
    - Where: ctest -L app plus -R plate_panel_model and plate_import
    - How: Run app::geometry_document, app::app_state, cryostudio::plate_panel_model and cryostudio::plate_import without editing them.
    - Passes when: All pass with no change to the test sources.
11. **Manual undo walk-through (under 10 minutes)** (manual-gui)
    - Where: Built cryostudio.exe
    - How: 1) Load the first demo and click Run. 2) In Builder, drag the condenser and check the result is not stale. 3) Delete the evaporator, edit compressor displacement. 4) Press Ctrl+Z three times, reading the Edit menu before each. 5) In Workshop, drag a waypoint, Ctrl+Z. 6) In Builder, wire onto an occupied port, open Workshop, return, Ctrl+Z. 7) In Plate Lab, change power, Ctrl+Z, Ctrl+Y. 8) Save, delete a part, Save, Ctrl+Z, Save.
    - Passes when: Labels name each edit. The node drag undo leaves results fresh; the delete undo marks them stale. The waypoint and the old wire's tube shape return. A notice appears when undoing a Builder edit from Workshop. The last saved file equals the first save.

## Edge cases

- Undo within 300 ms of a tube edit: the restore lambda flushes first, so the flushed line joins the open entry.
- Undo of addPart, then a new addPart: the new part gets a fresh id and the redo branch is dropped.
- A Builder delete leaves the part's transform until the next Workshop mount; undo restores the transform either way.
- Apply to loop from Plate Lab is one entry labelled 'Apply plate to loop'.
- A transient Run persists the draft and stays one plate entry, as today.
- Ctrl+Z in a focused number field is the field's own text undo.
- Load Demo then Ctrl+Z: nothing to undo. The demo is 1A's replace behind the save prompt and a history boundary.
- A pre-segments line migration is a derived write and changes neither history nor the serial.
- Ctrl+Z while the mouse is held mid-drag is ignored by the guard.

## Risks

| Risk | Mitigation |
| --- | --- |
| A user mutation site that does not mark merges silently into the next step. | Marks live inside AppState mutators; the five Workshop sites are listed and each has a test. The CLAUDE.md document-state block covers new sites. |
| An authored field missing from every slice is not undone. | Byte-compare tests after undo. A new persisted field joins copyPlateAuthoring and plateSectionToOjson, or a named slice, in the same PR, so 2A's generator is picked up automatically. 1A's mutation-family test gets one row per new field. |
| Restore settle changes a restored state that was not a routeSync fixpoint. | Settle writes are derived and absorbed; tests settle the fixture before taking S0. |
| Per-frame compare cost on large designs. | Idle frames compare revisions, positions and OrderedRecord values only; stats counters prove no key builds. |
| Merge conflicts in the buildUi menu block with 1A, 1C and 1D. | Land in the agreed order: 1A, then 1B, then 1C's Export submenu, then 1D. |

## Out of scope

- Web undo and redo (WUX-04, web half).
- Prompting before replacing an occupied port, or carrying the old route to the new wire (rest of HVJ-04).
- Dirty flag, save prompt, autosave and the document replace hooks (spec 1A).
- Demo load as an undo step; a demo is 1A's document replace and a history boundary.
- History for the transient window draft before Run.
- Undo of selection, camera or dock layout; a history panel; history saved across sessions.
- Time-based merging of repeated button clicks.

## Open questions

1. Is undo enough for HVJ-04 in phase 1, or must the port-replacement prompt or route carry-over also ship? Recommended: undo is enough; defer the HVJ-04 prompt to phase 3.
2. Should undo switch to the view where the edit was made instead of showing a notice? Recommended: keep the notice.
3. Is a depth of 64 steps enough, or should it be higher, for example 200? Recommended: keep depth 64.
4. Should a transient Run, which persists the draft, count as an undo step? Recommended: keep a transient Run as one plate step.
5. Does the web get any undo in phase 1? Recommended: no; beforeunload plus confirm only (1A), keep web demo carry-over and record it, and do not count HVJ-04 as closed on the web.

## Shared with other specs

- native/apps/cryostudio/window_app.cpp buildUi menu bar and Ctrl+S handling; merge order 1A, 1B, 1C's Export submenu, 1D. onLoadDemo becomes 1A's replace path.
- 1A's documentDirty() and lifecycle hooks (beforeDocumentReplace, afterDocumentReplaced, afterDocumentSaved). 1B clears DocumentHistory on replace and never writes the saved state.
- 1A's graph_io::graphKey and the exported buildNodeObject and buildEdgeObject (graph_io.cpp:217, :350), used for 1B's physics key.
- copyPlateAuthoring plus plateSectionToOjson, the single plate registry under 1A's document-state rule: new plate fields from 2A, 2B, 2D; 2F's sink stash stays out.
- AppState graph mutators and onConnect. markUserEdit contract owned by 1B: a 2A generator field, a 2B port pick and 2F's Evaporator Apply each make one step.
- plate.lastCompletedResult and the plate.result reset on undo (2E run history).
- app_state.hpp [F] contract header: one phase-1 [F] work item shared with 1A.
- native/apps/cryostudio/ui/top_bar.cpp and chrome_state.hpp (1A, 1D).
- CLAUDE.md and AGENTS.md: 1A's combined document-state block, mirrored byte for byte.

## Not verified

These points could not be confirmed without building or running the app.

- Per-frame compare cost on the largest real designs; nothing was built or run.
- Whether a Workshop part drag always ends in one commit, given that the gizmo release and ImGui mouse state can fall in different frames.
- Whether the native Workshop fixture's auto-routes are already a settle fixpoint.
- Whether patchWorkshop's two-step guard keeps the workshop subtree byte-identical after a restored doc slice in every fixture.
- The 16 MiB non-geometry budget; it rests on the 10,129-byte fixture and struct sizes, not measurement.
- Whether ImGui consumes Ctrl+Z while a main-menu popup is open.
- 1A's documentDirty(), graph_io::graphKey, resetForDocumentReplace() and lifecycle hooks do not exist yet; this spec relies on 1A's stated interface.
