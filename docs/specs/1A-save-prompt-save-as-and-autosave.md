# 1A · Save prompt, Save As and autosave

The native app gets a modified marker, a Save / Don't Save / Cancel prompt before anything replaces or closes the design, New, Save As, Recent files, and a timed autosave offered back after a crash. A thermal engineer stops losing a morning of plate and loop setup to a stray click on X, a demo pick or a driver crash.

**Size:** L, 9.5 to 13 engineer-days. **Depends on:** no other spec.

Basis for the estimate: Six PRs; the cost is newDesign under running jobs, the deferred prompt, lifecycle hooks and close hook, and the autosave writer, lock and recovery lifecycle, while the key reuses existing serializers. The hooks, the serializer export and the combined ledger block add about half a day to one day.

## What the user gets

- The title bar reads '\<file name>\* - Cryo Studio' while there are unsaved changes. The '\*' goes away after Save, or after undoing back to the saved state.
- Close, Exit, Open, Open Recent, New or a demo on a modified design asks 'Save changes?' with Save, Don't Save and Cancel. Cancel leaves the design, path and view unchanged.
- File menu: New (Ctrl+N), Open (Ctrl+O), Open Recent (10 entries), Save (Ctrl+S), Save As (Ctrl+Shift+S), Export (filled by spec 1C), Exit.
- A demo opens as a clean Untitled design with default plate settings. It no longer inherits the previous design's plate and Workshop layout.
- After a crash or a forced kill, the next launch offers Recover, Discard or Later for the last autosave (at most about 60 s old).
- Web: closing the tab, Load or a demo on a modified design asks for confirmation first.

## How it works today

| Behaviour | Code |
| --- | --- |
| The main loop exits as soon as GLFW reports a close request. Nothing checks for unsaved work. | [window_app.cpp:1963](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1963), [window_app.cpp:1966](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1966), [gpu_window.cpp:273](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/gpu_window.cpp#L273) |
| The File menu has only 'Open design...' and 'Save design...'. Save writes silently to the last path. The Ctrl+S check ignores Shift, so Ctrl+Shift+S also saves. | [window_app.cpp:1648](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1648), [window_app.cpp:1652](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1652), [window_app.cpp:466](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L466), [window_app.cpp:1619](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1619) |
| The menu bar order is File, Edit, Simulate, View, Help. Simulate holds only 'Transient load...'. Help holds only 'About / Credits'. | [window_app.cpp:1648](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1648), [window_app.cpp:1655](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1655), [window_app.cpp:1666](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1666), [window_app.cpp:1670](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1670), [window_app.cpp:1681](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1681) |
| Open and demo replace the design with no prompt. A demo only calls setGraph and clears the path, so ambient, plate, Workshop and the backing document carry over. | [window_app.cpp:482](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L482), [window_app.cpp:506](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L506), [window_app.cpp:511](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L511), [app_state.cpp:1259](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1259) |
| Only two handlers replace the document, onLoadDesign and onLoadDemo. Each flushes Workshop writes first. Save flushes them before writing. | [window_app.cpp:465](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L465), [window_app.cpp:469](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L469), [window_app.cpp:486](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L486), [window_app.cpp:509](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L509) |
| The window title is fixed at 'Cryo Studio'. GpuWindow has no title setter. | [window_app.cpp:1817](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1817), [gpu_window.hpp:73](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/gpu_window.hpp#L73) |
| No dirty flag exists. The input revisions only track solver ownership: moveNode does not advance them, and any advance drops an in-flight plate result. NUX-01's idea of reusing them as the dirty flag does not work. | [app_state.hpp:605](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/app_state.hpp#L605), [app_state.hpp:640](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/app_state.hpp#L640), [app_state.cpp:1122](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1122), [app_state.cpp:2298](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2298) |
| A value-compared, plate-only edit history exists. It compares geometry by shared_ptr identity and commits once per gesture at the end of buildUi. | [app_state.cpp:902](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L902), [app_state.cpp:922](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L922), [app_state.cpp:1965](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1965), [window_app.cpp:1800](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1800) |
| The plate authoring fields are listed once, in copyPlateAuthoring. plateAuthoringKey copies through it and serializes through plateSectionToOjson, the same function the save path uses. | [app_state.cpp:873](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L873), [app_state.cpp:589](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L589), [app_state.cpp:907](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L907), [app_state.cpp:3079](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L3079) |
| buildNodeObject and buildEdgeObject sit inside graph_io's anonymous namespace, so no other file can call them. buildNodeObject writes the node position. | [graph_io.cpp:27](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/graph_io.cpp#L27), [graph_io.cpp:217](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/graph_io.cpp#L217), [graph_io.cpp:221](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/graph_io.cpp#L221), [graph_io.cpp:350](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/graph_io.cpp#L350), [graph_io.cpp:393](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/graph_io.cpp#L393) |
| app_state.hpp is an [F]-owned contract header. Changes to it go through an [F] work item. | [CMakeLists.txt:10](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/CMakeLists.txt#L10), [CLAUDE.md:207](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/CLAUDE.md#L207) |
| The crash handler writes only a .txt report and a .dmp minidump, then terminates. The design is not saved. | [crash_handler.hpp:6](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/crash_handler.hpp#L6), [crash_handler.cpp:268](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/crash_handler.cpp#L268) |
| Save uses an atomic writer: flushed temp file, then MoveFileExW. The saved design embeds imported geometry as a float array. | [project_file_io.cpp:28](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/project_file_io.cpp#L28), [project_file_io.cpp:72](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/project_file_io.cpp#L72), [project_file_io.cpp:109](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/project_file_io.cpp#L109), [app_state.cpp:786](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L786), [geometry_document_json.hpp:60](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/geometry_document_json.hpp#L60) |
| Two shell states reach AppState late. Workshop seeds transforms and routes every mounted frame, with a 300 ms route writeback. The transient spec draft reaches plate.transient only when Run is pressed. | [workshop_view.cpp:572](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/workshop/workshop_view.cpp#L572), [workshop_view.cpp:598](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/workshop/workshop_view.cpp#L598), [workshop_view.cpp:602](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/workshop/workshop_view.cpp#L602), [window_app.cpp:915](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L915) |
| Web: no beforeunload handler. localStorage holds only the renderer preference. Load and demo replace the design at once; a demo only calls setGraph. | [renderer.ts:80](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/workshop/renderer.ts#L80), [renderer.ts:93](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/workshop/renderer.ts#L93), [TopBar.tsx:90](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/layout/TopBar.tsx#L90), [TopBar.tsx:106](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/layout/TopBar.tsx#L106) |

## Design

### Data model (AppState, owned by 1A)

`std::string documentKey() const` dumps one canonical JSON of what serializeDesign writes (app_state.cpp:3070). It has four named sections: graph, ambient, workshop and plate. graph is a new graph_io::graphKey(nodes, edges, includePositions) built from buildNodeObject/buildEdgeObject (graph_io.cpp:217, :350). 1A's first PR moves both functions out of the anonymous namespace (graph_io.cpp:27-393), once. documentKey passes includePositions=true. Spec 1B's physics key is graphKey(..., includePositions=false) plus ambient, and 1B makes no graph_io change of its own. workshop comes from a helper factored out of patchWorkshop (graph_io.cpp:682-699). plate is plateDocumentKey(plate). plateDocumentKey is plateAuthoringKey (app_state.cpp:902) without \_solveFor and \_geometryNotice, which are never saved. plateAuthoringKey then calls it and adds those two back. Geometry enters as a pointer token (rawImport, else mesh), the samePlateAuthoring rule (:923). A string keeps nlohmann out of the public header.

`markDocumentSaved()` stores documentKey(). `markDocumentUnsaved()` clears it. `documentDirty() const` recomputes and compares. Nothing is cached, and no member touches an input revision.

loadDesign ends with markDocumentSaved. `newDesign(PlateCreationPolicy)` builds a local fresh AppState and takes its nodes, edges, ambient, Workshop, doc\_ and plate authoring fields (copyPlateAuthoring, :873). It then runs loadDesign's reset tail (:3349-3391), factored out as a private resetForDocumentReplace(). Revisions go up, results and job tokens reset, history clears and nodeCounter\_ returns to 1. Like Open, it keeps engineCoordinator, fluids and plate.running.

Values, not a counter: panels write AppState fields directly (window_app.cpp:627-631). A value compare cannot miss a writer. The transient staleness snapshot already relies on this (window_app.cpp:191-195). documentDirty() is the only dirty mechanism in the ten specs. A solver run does not mark the design modified, because results are not in the key.

### Document state registry (owned by 1A)

copyPlateAuthoring (app_state.cpp:873) plus plateSectionToOjson (app_state.cpp:589, called at :907) is the only plate registry. Spec 1B's undo snapshot slices are exactly documentKey's four sections: graph, ambient, workshop and plate. A new persisted field joins copyPlateAuthoring and plateSectionToOjson, or a named section, in the same PR. That PR adds one row to the mutation-family test; spec 2A's plate.generator is the first such row. 2A's generator then reaches documentKey and 1B's snapshots with no change here. Non-persisted UI state, such as spec 2F's sink stash, stays out of both the key and the slices. Spec 2E's .cryoruns sidecar is outside the design file and outside the key. The tie that binds all of this: documentDirty() equals (serializeDesign() != saved bytes).

### Interface for 1B (undo)

Dirty stays correct with no call from 1B. 1B never calls markDocumentSaved or markDocumentUnsaved. If 1B keeps documentEditSerial(), it is an internal history identity only and never feeds dirty. markUserEdit marks 1B's undo steps; it does not feed dirty either. Derived writers such as routeSync and the route writeback still change the key when they change saved values. 1B may compare documentKey() strings to drop no-op entries. A restore must reuse the saved geometry shared_ptr, so undoing to the saved state reads clean. 1B owns the test that undo back to the save point gives documentDirty() == false. loadDesign and newDesign stay history boundaries (app_state.cpp:3391). A demo is a document replace behind the save prompt, not an undo entry. resetForDocumentReplace() clears plateEditHistory\_ today. 1B adds the clear of its DocumentHistory to that same function, so every replace path clears both.

### Shell control flow

modified = app.documentDirty() or a pending transient draft. The draft is pending when transientConfigFromDraft(normalizeSpecDraft(draft)) differs, by transientConfigsEquivalent, from the config captured at its last seed. Save commits a pending draft exactly as Run does (window_app.cpp:914-916). The title refreshes modified at most every 250 ms. Prompts, saves and autosaves evaluate it exactly.

WindowDocumentSession stays path-only, so existing test targets keep linking (CMakeLists.txt:630, :638-642). saveWindowDesign takes AppState& and calls markDocumentSaved on success. A new openWindowDemo runs newDesign, setGraph and markDocumentSaved for both the menu and staging. ImGui-free document_session.\* holds PendingAction {Close, Open, OpenRecent, New, LoadDemo, Recover}, the lifecycle hooks, the title format, the recent list and the autosave scheduler.

Every replace or close reuses the Ctrl+S deferral: ClearActiveID, then act next frame (window_app.cpp:1619-1620, :1802-1805). A clean design runs the action. A modified one opens the prompt. Save on Untitled opens the dialog, and a cancelled dialog or failed write cancels the action. A close request calls a new GpuWindow::cancelClose and queues Close. Ctrl+Shift+S is Save As. After a replace, the shell's afterDocumentReplaced hook repeats what Open and undo do today: resetTransientForDesignLoad, viewport resets and setView(Builder) (window_app.cpp:497-498, :1628-1632). Workshop seeding on mount counts as an edit.

### Document lifecycle hooks (owned by 1A)

document_session holds three hook lists: beforeDocumentReplace, afterDocumentReplaced and afterDocumentSaved. Each hook receives a DocumentEvent {kind, previousPath, newPath}. Today only two handlers replace the document (window_app.cpp:482-516), and Save writes at window_app.cpp:465-476.

Every replace (Open, Open Recent, New, demo, Recover) runs, in order: the prompt, beforeDocumentReplace, the AppState replace, then afterDocumentReplaced. Every successful Save or Save As runs afterDocumentSaved after markDocumentSaved. The shell registers flushWorkshopWrites as the first before hook, replacing the inline calls (window_app.cpp:486, :509).

Other specs register here instead of adding their own paths. Spec 1B clears DocumentHistory. Spec 2E cancels sweeps, adopts or clears its sidecar on replace, and persists it after a save. Spec 2F resets its PlateLabUiState fields. Spec 1C may register too.

A cancelled prompt runs no hook. A failed Open or a failed save runs no after hook, so before hooks must leave the current design valid. Close and Exit run no replace hook. Autosave never fires a hook and never touches a sidecar.

### User interface

GpuWindow::setTitle wraps glfwSetWindowTitle and runs only when the text changes: '\<file>\*', 'Untitled\*' or '\<file> (recovered)\*', each followed by ' - Cryo Studio'. The top-bar button becomes 'Save\*###save', and clusterWidth counts the '\*' (top_bar.cpp:121, :175). recent.json (10 entries) lives in the state dir and is written with writeProjectFileAtomic. A missing entry is dropped with showFileError. De-duplication ignores case on Windows only.

Menu bar order (1A owns it) stays File, Edit, Simulate, View, Help (window_app.cpp:1648-1681). File: New, Open, Open Recent, Save, Save As, Export, Exit; spec 1C fills the Export submenu. Edit holds spec 1B's labelled Undo and Redo. Simulate keeps 'Transient load...' (window_app.cpp:1666), then spec 2E's Sweep. Help holds spec 1D's guides and forms, then About. Merge order is 1A, then 1B, then 1C's Export submenu, then 1D.

1A renames 'Open design...' and 'Save design...' (window_app.cpp:1651-1652). docs/user does not exist yet, so spec 1D's guides quote the new labels. Any later rename of a label quoted in docs/user updates docs/user in the same commit, or cryostudio::help_docs fails.

### Autosave and recovery

The state dir is --state-dir, else %APPDATA%\CryoStudio read with \_wgetenv; the narrow getenv in resolveIniPath fails on non-ASCII profiles (window_app.cpp:96). Session id = \<pid>-\<start time>. Files: autosave\session-\<id>.autosave.cryostudio.json, session-\<id>.meta.json {originalPath, savedAt} and session-\<id>.lock, held with CreateFileW share 0 (project_file_io.cpp:43).

The shell passes ImGui::GetTime into the scheduler, as showFileError does (window_app.cpp:333-336). An autosave fires when modified, the key changed since the last autosave, no item is active and no write is in flight. serializeDesign runs on the UI thread because it patches doc\_. One worker writes the autosave, then meta. The interval is max(60 s, 50 x last serialize time), and each autosave logs bytes and ms. The autosave writer never touches a 2E sidecar and fires no lifecycle hook.

Save, Don't Save, a replace and a clean exit drop the queued write, wait for the in-flight one, then delete autosave, meta and lock in that order. At startup, a session is offered when meta and autosave exist and its lock is missing or opens exclusively. The scanner holds that lock until Recover, Discard or Later. Unpaired files and their .cryo-tmp-\* leftovers are deleted. Recover runs loadDesign then markDocumentUnsaved, with an empty path. The title shows the original file name, and Save As offers meta.originalPath as its default. Under --frames both features are off unless --state-dir is given. Windows only.

### Contract headers and process ledger (1A owns the ledger)

app_state.hpp is [F]-owned (native/libs/app/CMakeLists.txt:10-11). Phase 1 opens one [F] work item that lists every header change from 1A and 1B. One adversarial review runs before the phase-1 gate (CLAUDE.md:207-208).

1A writes one combined 'document state' rule block in CLAUDE.md and mirrors it byte for byte in AGENTS.md in the same commit (CLAUDE.md:12). The block says: new persisted state joins copyPlateAuthoring/plateSectionToOjson or a named documentKey section; derived writers never mark user edits; .cryoruns is outside the design file. Spec 1B adds its markUserEdit sentence inside the same block, not a new one. Later specs edit that block too.

1A appends a dated amendment to docs/PLAN-v2.md that opens phase 1; amendments stay append-only. Epic and decision numbers are assigned at kickoff in landing order. A docs/RELEASE-NOTES.md entry under Unreleased records the user-visible File menu, prompt and autosave.

### Web minimum

src/store/documentBaseline.ts keeps the serializeDesign() string after load, Save click and demo. isDirty() recomputes only on demand. TopBar confirms before opening the file picker and before a demo. App.tsx adds beforeunload with preventDefault and returnValue = ''. Web Workshop seeding also counts as an edit. Web demos keep today's carry-over, and the baseline is taken after it; this difference from native is recorded. 1A adds no native-only design block, so spec 2A's raw-preserve pattern is not needed here.

## Design file

- **Change:** None. The design file stays v5 and serializeDesign is unchanged. Autosave files are ordinary v5 designs. The meta file, the lock and recent.json live outside design files.
- **Versioning:** No version bump, no golden regeneration, no engine-version bump. Older files open as today. The baseline is taken after loadDesign's adoption rules, so a file that adoption sanitizes opens clean.
- **Web app:** None for round-trip. The web can open native autosave files like any design. The web only adds the baseline string, confirm prompts and the beforeunload guard.

## Changes by file

| File | Kind | Change |
| --- | --- | --- |
| `native/libs/app/include/cryo/app/app_state.hpp` | modify | Declare documentKey, markDocumentSaved, markDocumentUnsaved, documentDirty, newDesign and private resetForDocumentReplace and savedKey\_. Listed in the phase-1 [F] work item. |
| `native/libs/app/src/app_state.cpp` | modify | Add plateDocumentKey and have plateAuthoringKey call it; implement the members; factor loadDesign's reset tail into resetForDocumentReplace, which clears plateEditHistory\_ (1B adds its DocumentHistory clear there); markDocumentSaved at the end of loadDesign. |
| `native/libs/app/src/graph_io.hpp` | modify | Declare buildNodeObject, buildEdgeObject, graphKey(nodes, edges, includePositions) and workshopSectionToOjson. |
| `native/libs/app/src/graph_io.cpp` | modify | Move buildNodeObject and buildEdgeObject out of the anonymous namespace (:27-393); implement graphKey; move patchWorkshop's desired-subtree build into workshopSectionToOjson. |
| `native/libs/app/tests/document_revision_test.cpp` | add | Dirty key, graphKey, mutation-family table, undo contract and newDesign tests. |
| `native/libs/app/CMakeLists.txt` | modify | Add document_revision to the app test foreach list (line 101). |
| `native/apps/cryostudio/document_session.hpp` | add | PendingAction, DocumentEvent and the three lifecycle hook lists, title formatter, recent list, autosave scheduler and writer, recovery scan and lock. No ImGui or Vulkan. |
| `native/apps/cryostudio/document_session.cpp` | add | Implementation, with a test hook to delay the writer. |
| `native/apps/cryostudio/tests/document_session_test.cpp` | add | Policy, lifecycle hook, title, recent list, autosave, orphan and delete-during-write tests. |
| `native/apps/cryostudio/window_startup.hpp` | modify | saveWindowDesign takes AppState&; declare openWindowDemo. |
| `native/apps/cryostudio/window_startup.cpp` | modify | markDocumentSaved after a successful save; openWindowDemo = newDesign + setGraph + markDocumentSaved + clear path. |
| `native/apps/cryostudio/window_staging.cpp` | modify | stageDemo uses openWindowDemo. No rebase after the mesh import. |
| `native/apps/cryostudio/window_app.cpp` | modify | File menu in the agreed order with an Export slot, shortcuts, deferred PendingAction, prompt and recovery modals, title refresh, draft-pending check, lifecycle hook registration (flushWorkshopWrites before, transient and view reset after), close interception, autosave tick, shutdown cleanup. |
| `native/apps/cryostudio/gpu_window.hpp` | modify | Add setTitle, cancelClose and requestClose. |
| `native/apps/cryostudio/gpu_window.cpp` | modify | Implement with glfwSetWindowTitle and glfwSetWindowShouldClose. |
| `native/apps/cryostudio/ui/chrome_state.hpp` | modify | Add onNewDesign, onSaveDesignAs, onOpenRecent and a modified flag to ChromeActions. |
| `native/apps/cryostudio/ui/top_bar.cpp` | modify | 'Save\*###save' label and width. |
| `native/apps/cryostudio/cli_options.hpp` | modify | Add stateDir and simulateCloseAt. |
| `native/apps/cryostudio/cli_options.cpp` | modify | Parse --state-dir and hidden --simulate-close-at N (requires --frames). |
| `native/apps/cryostudio/tests/cli_options_test.cpp` | modify | Parse and rejection cases for both flags. |
| `native/apps/cryostudio/tests/window_startup_test.cpp` | modify | Save As, failed save and demo cases. |
| `native/apps/cryostudio/tests/window_staging_test.cpp` | modify | Modified-at-start cases per startup source. |
| `native/apps/cryostudio/window_lifecycle_e2e.cmake` | modify | Recovery scan and simulated close cases. |
| `native/apps/cryostudio/CMakeLists.txt` | modify | Add document_session.cpp to cryostudio; add cryostudio_document_session_test (labels cpu;app). |
| `native/apps/cryostudio/README.md` | modify | File menu, autosave location, --state-dir. |
| `CLAUDE.md` | modify | One combined 'document state' rule block: persisted state joins copyPlateAuthoring/plateSectionToOjson or a named documentKey section; derived writers never mark user edits; .cryoruns is outside the design file. 1B adds its markUserEdit sentence inside this block. |
| `AGENTS.md` | modify | Mirror the CLAUDE.md block byte for byte in the same commit. |
| `docs/PLAN-v2.md` | modify | Append a dated amendment opening phase 1 and its [F] work item. Epic and decision numbers assigned at kickoff in landing order. |
| `docs/RELEASE-NOTES.md` | modify | Unreleased entry for the File menu, save prompt, demo reset and autosave recovery. |
| `src/store/documentBaseline.ts` | add | markClean, isDirty. |
| `src/store/documentBaseline.test.ts` | add | Vitest (node environment). |
| `src/ui/layout/TopBar.tsx` | modify | Confirm before picker and demo; markClean after load, save and demo. |
| `src/App.tsx` | modify | beforeunload guard. |

## Build steps

1. **Document key and newDesign in AppState** (2.5-3 days). Export buildNodeObject and buildEdgeObject once; add graphKey(nodes, edges, includePositions), which 1B then reuses. plateDocumentKey, workshopSectionToOjson, the dirty members, resetForDocumentReplace, newDesign, document_revision_test. List the app_state.hpp changes in the phase-1 [F] work item. No UI change.
2. **Prompt, title, New, Save As, Exit, demo, lifecycle hooks** (3-3.5 days). document_session policy and the three lifecycle hook lists, GpuWindow hooks, deferred actions, modals, draft-pending check, openWindowDemo, File menu in the agreed order with an Export slot, --simulate-close-at with its e2e case. Extend window_startup and window_staging tests. Merge before 1B's Edit menu and 1C's Export submenu.
3. **Recent files and state dir** (0.5-1 days). recent.json, Open Recent submenu, \_wgetenv resolution, --state-dir.
4. **Autosave and recovery** (2.5-3.5 days). Scheduler, worker and delete ordering, lock and meta, startup scan, recovery modal, serialize-time logging. Measure on the largest validation design with geometry before merging.
5. **Web minimum** (0.5-1 days). documentBaseline.ts, TopBar confirms, beforeunload, vitest.
6. **Docs, ledger and manual pass** (0.5-1 days). README; the combined CLAUDE.md block mirrored in AGENTS.md in one commit; dated PLAN-v2 amendment; RELEASE-NOTES entry; run the manual script. The phase-1 adversarial review runs before the gate.

## Acceptance tests

1. **Dirty is value-based, solver-neutral and undo-safe** (unit)
    - Where: native/libs/app/tests/document_revision_test.cpp (ctest app::document_revision, -L app)
    - How: Fresh AppState(NativeQualifiedDefaults), markDocumentSaved, moveNode to P1, then back to P0. Separately setView and setSelectedNode. Then load a waterblock preset, markDocumentSaved, change voxelSize with beginPlateEdit/markPlateInputChanged/commitPlateEdit, then undoPlateEdit.
    - Passes when: documentDirty is true at P1 and false at P0. graphKey(nodes, edges, false) is the same at P0 and P1. View and selection leave it false. Both input revisions are equal before and after markDocumentSaved. Dirty is true after the commit and false after the undo.
2. **Every mutation family matches saved bytes** (unit)
    - Where: native/libs/app/tests/document_revision_test.cpp
    - How: Table-driven, each case from a saved baseline: addPart, setAmbient, setEdgeLine, workshop transform write, load-rect edit, component rename, importPlateMesh, transient profile edit on a labelled source, plate.loop edit, solveFor toggle. Each later spec that adds a persisted field adds one row in its own PR (2A: plate.generator).
    - Passes when: For every case documentDirty() equals (serializeDesign() != baseline bytes). The solveFor case changes neither.
3. **newDesign drops in-flight work** (unit)
    - Where: native/libs/app/tests/document_revision_test.cpp
    - How: engineReady with one fluid, load waterblock preset, commit one voxelSize edit, beginRunPlate, newDesign(NativeQualifiedDefaults), finishRunPlate(token, ok result).
    - Passes when: finishRunPlate returns false and plate.result is null. serializeDesign equals a fresh AppState(NativeQualifiedDefaults). fluids is kept, plateInputRevision increased, documentDirty is false, canUndoPlateEdit is false.
4. **Save, Save As and demo** (unit)
    - Where: native/apps/cryostudio/tests/window_startup_test.cpp (ctest cryostudio::window_startup)
    - How: Open a file, edit ambient, Save As to a second path. Save to a missing directory. Then openWindowDemo('r290-chiller-1kw') on a design with ambient 310 K and a plate mesh.
    - Passes when: The first file is byte-unchanged and the path is the second file. After the failed save, dirty stays true and the path is unchanged. After the demo, the path is empty, dirty is false, ambient.T is 298.15 K and plate.mesh is null.
5. **Modified state at startup** (unit)
    - Where: native/apps/cryostudio/tests/window_staging_test.cpp (ctest cryostudio::window_staging)
    - How: stageWindowStartup with --open D; --open D --mesh M; --load-demo; --plate-demo with the sample mesh.
    - Passes when: --open and --load-demo are clean. --open --mesh and --plate-demo are dirty.
6. **Prompt policy, title and recent list** (unit)
    - Where: native/apps/cryostudio/tests/document_session_test.cpp (ctest cryostudio::document_session)
    - How: Drive each PendingAction through clean, Save, Save with dialog cancelled, Don't Save, Cancel. Add 12 recent paths including a case-only duplicate.
    - Passes when: The action runs only for clean, successful Save and Don't Save. Titles match the three formats. The list has 10 entries, newest first, no duplicate on Windows.
7. **Lifecycle hooks fire once per replace and save** (unit)
    - Where: native/apps/cryostudio/tests/document_session_test.cpp
    - How: Register recording hooks. Drive Open, Open Recent, New, LoadDemo and Recover to completion, then a failed Open, a Cancel, Save, Save As, a failed save and an autosave.
    - Passes when: Each completed replace logs before then after once, with its kind. The failed Open logs before only. Save and Save As log afterDocumentSaved once; Save As carries both paths. Cancel, the failed save and the autosave log nothing.
8. **Autosave files, orphan rule and delete ordering** (unit)
    - Where: native/apps/cryostudio/tests/document_session_test.cpp
    - How: Autosave into a temp state dir with a 500 ms writer delay, delete during the write. Scan from a second session with the lock held, then released. Recover, then Discard.
    - Passes when: No autosave file exists after the delete returns. 0 candidates while locked, 1 after release. Recovered bytes reserialize equal. Discard leaves no session files and no .cryo-tmp-\* file.
9. **Window lifecycle: recovery and close** (headless)
    - Where: native/apps/cryostudio/window_lifecycle_e2e.cmake (ctest gpu::window_lifecycle, -L gpu)
    - How: Plant an orphan triple in a temp --state-dir. Run --open OPEN_DESIGN --mesh OPEN_MESH --frames 8 --simulate-close-at 2 --state-dir \<dir>. Then --open OPEN_DESIGN --frames 8 --simulate-close-at 2.
    - Passes when: Run 1 prints 'recovery: 1 candidate', 'close: unsaved prompt' and 'rendered 8 frames'; the planted triple is untouched and no file of its own session remains. Run 2 prints 'close: clean exit' and 'shutdown clean'.
10. **Web baseline** (unit)
    - Where: src/store/documentBaseline.test.ts (npx vitest run src/store/documentBaseline.test.ts)
    - How: loadDesign a file without a workshop section, markClean; edit ambient; revert; run workshopStore.syncToGraph; then setGraph a demo and markClean.
    - Passes when: isDirty is false, true, false, then true after seeding, then false after the demo.
11. **Thermal engineer walk-through (under 10 minutes)** (manual-gui)
    - Where: Built cryostudio.exe
    - How: 1) Launch; title 'Untitled - Cryo Studio'. 2) Demos > any; drag a part. 3) File > Save As test-a.cryostudio.json. 4) Plate Lab: change voxel size, then Ctrl+Z. 5) Change ambient T, click window X, choose Cancel. 6) File > New, choose Don't Save. 7) File > Open Recent > test-a. 8) Edit ambient T, wait 70 s, end cryostudio.exe in Task Manager, relaunch, choose Recover.
    - Passes when: Step 2 shows '\*'. Step 3 clears it. Step 4 shows '\*' then clears it. Step 5 stays open with '\*'. Step 6 shows an empty Builder titled Untitled. Step 7 shows the saved ambient T. Step 8 shows 'test-a.cryostudio.json (recovered)\*' and the edited ambient T.

## Edge cases

- Opening Workshop on an older file seeds transforms and routes, so the design reads modified. The web does the same.
- --open --mesh, --plate-demo with the sample mesh and --import-stl start modified. --open, --load-demo and --demo-run start clean.
- Transient Run writes plate.transient and marks the design modified.
- Save commits a pending transient draft and advances plateInputRevision, as Run does. An in-flight steady plate result is then dropped. Without a pending draft, Save never drops a result.
- An uncommitted transient draft is not in the autosave.
- Solve-for settings are not saved and do not mark the design modified.
- A transient profile whose label matches no source reads modified but is not saved; the save warning stays (app_state.cpp:642).
- PID reuse: the session id includes the start time.
- Two new instances cannot both recover one orphan: the first holds its lock.
- A second close request while a prompt or file dialog is open is ignored.
- A 2E sweep still running at New, Open Recent or Recover is cancelled by 2E's before hook, so no row reaches the new design's history.
- Web Save is a download. The baseline is set on click even if the browser download is cancelled.

## Risks

| Risk | Mitigation |
| --- | --- |
| Another spec adds persisted state outside graph, ambient, Workshop and plate, or a plate field outside copyPlateAuthoring (for example 2A plate.generator), and the key misses it. | The mutation-family test compares dirty with serializeDesign bytes and gets one row per new field. Add the combined CLAUDE.md and AGENTS.md block. |
| documentKey cost on large load maps or graphs slows frames. | Refresh the title at most every 250 ms. Add a key-computation counter beside plateEditHistoryStats. |
| Serializing a large embedded mesh stalls the UI at each autosave. | Adaptive interval from measured serialize time, per-autosave log line, and a measurement on the largest validation design before step 4 merges. |
| The lock cannot be created on a redirected or network %APPDATA%. | Disable autosave for the session and show a banner once. Never offer a session whose lock state is unknown. |
| A later spec adds its own replace or save path and bypasses the lifecycle hooks. | Every PendingAction goes through document_session; the hook test covers each kind. Specs 1B, 2E and 2F register hooks instead of editing handlers. |

## Out of scope

- Undo and redo outside Plate Lab (spec 1B).
- Web autosave to IndexedDB.
- Emergency save from the crash handler; serializing in a crashed process is unsafe.
- Rolling .bak backups and multiple autosave generations.
- Multiple open documents.
- Headless writers --save-roundtrip and --save-plate-project (cli_options.cpp:65, :146); they have no interactive document.
- Cancel-button placement and the stale-result notice from CPJ-07.
- Status rows in docs/design/e2-native-app-status.md:32; they are historical N3.1 evidence.
- The Export submenu contents (spec 1C), Sweep (spec 2E), Help guides and forms (spec 1D), and the run-history sidecar itself (spec 2E).

## Open questions

1. Is a 60 s autosave floor acceptable, or is a user setting required? Recommended: use the fixed adaptive floor, max(60 s, 50 x serialize time).
2. Should a recovered design stay Untitled, or keep its original file as the Ctrl+S target? Recommended: recover as Untitled, show the original path in the title, and offer it as the Save As default; 2E's sidecar merge then handles history.
3. Is beforeunload plus confirm enough for the web in phase 1, or is IndexedDB autosave required? Recommended: beforeunload plus confirm only; do not count HVJ-04 as closed on the web.
4. Native demos now reset plate and Workshop. Should the web match in this phase, or keep its carry-over? Recommended: keep the web carry-over and record it.

## Shared with other specs

- native/apps/cryostudio/window_app.cpp buildUi and the menu bar, whose order 1A owns (1B Edit menu, 1C Export submenu, 1D Help menu, 2E Simulate > Sweep)
- Lifecycle hooks beforeDocumentReplace, afterDocumentReplaced and afterDocumentSaved in native/apps/cryostudio/document_session.hpp (1B history clear, 2E sweep cancel and sidecar, 2F PlateLabUiState reset, 1C)
- AppState document interface in native/libs/app/include/cryo/app/app_state.hpp, an [F] header in the phase-1 work item (1B consumes it; 2A, 2B, 2F add mutations it must see)
- copyPlateAuthoring/plateSectionToOjson, the single plate registry, and plateAuthoringKey/plateDocumentKey in native/libs/app/src/app_state.cpp (1B history, 2A generator)
- graph_io::buildNodeObject, buildEdgeObject and graphKey in native/libs/app/src/graph_io.\* (1B physics key uses includePositions=false)
- resetForDocumentReplace in native/libs/app/src/app_state.cpp (1B adds its DocumentHistory clear)
- ChromeActions in native/apps/cryostudio/ui/chrome_state.hpp and ui/top_bar.cpp (1C)
- Design-file sections read by documentKey (2F plate.loop, 2A generator geometry); 2E's .cryoruns sidecar stays outside
- Combined 'document state' block in CLAUDE.md and AGENTS.md, PLAN-v2 amendments and RELEASE-NOTES (all specs)
- native/apps/cryostudio/cli_options.\* and the README flag table (1C export flags, 2E sweep flags)
- src/ui/layout/TopBar.tsx (web side of 1B and 1C)

## Not verified

These points could not be confirmed without building or running the app.

- Whether glfwSetWindowShouldClose(false) cancels Alt+F4 and the taskbar close on Windows.
- documentKey and serializeDesign timings on the largest designs; nothing was built or run.
- Whether buildNodeObject captures every field patchGraph writes for existing nodes; the mutation-family test will show it.
- How an ImGui modal behaves under --frames with --simulate-close-at.
- CreateFileW share-0 lock behaviour on a redirected %APPDATA%.
