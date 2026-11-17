## Conflicts
- [1A, 1B] Two dirty-flag mechanisms. 1A computes dirty by value: documentDirty() compares documentKey() with the saved key and touches no counter. 1B says 1A sets dirty = documentEditSerial() != savedSerial. 1A also says 1B never calls markDocumentSaved, so the serial route has no saved-serial writer.
  EVIDENCE: 1A design 'Data model' and 'Interface for 1B'; 1B design 'Bounds, serial and boundaries'. Panels write AppState fields directly, so a value compare cannot miss a writer (1A cites window_app.cpp:627-631). The plate key that both specs build on is plateAuthoringKey at native/libs/app/src/app_state.cpp:902-920.
  RESOLUTION: Keep 1A's value-based documentDirty() as the only dirty mechanism. Delete the 'Spec 1A sets dirty = serial' sentence from 1B. Keep documentEditSerial() only as an internal history identity, or drop it. 1B adds one test: undo back to the save point gives documentDirty() == false.
- [1A, 1B] Demo load is incompatible. 1A makes a demo a full document replace: a save prompt, then newDesign(), which runs loadDesign's reset tail and clears history. 1B makes a demo one undo entry, 'Load demo <name>', with a test that undo brings back the previous nodes.
  EVIDENCE: Today the demo handler only clears the path and calls setGraph (native/apps/cryostudio/window_app.cpp:506-516). setGraph does not touch history (native/libs/app/src/app_state.cpp:1259-1267). loadDesign ends with plateEditHistory_.reset() as a history boundary (app_state.cpp:3391). 1A's newDesign reuses that tail.
  RESOLUTION: Follow 1A. A demo is a replace behind the save prompt and a history boundary. 1B drops the 'Load demo' entry and its test. resetForDocumentReplace() must clear 1B's DocumentHistory, not only plateEditHistory_.
- [1A, 1B] Both specs export the same anonymous-namespace serializers and build overlapping graph keys. 1A adds graph_io::graphKey from buildNodeObject/buildEdgeObject and factors workshopSectionToOjson out of patchWorkshop. 1B moves the same two functions out of the anonymous namespace for its physics key.
  EVIDENCE: buildNodeObject and buildEdgeObject sit inside the anonymous namespace that opens at native/libs/app/src/graph_io.cpp:27 and closes at :393 (definitions at :217 and :350). patchWorkshop is at :669.
  RESOLUTION: 1A's first PR exports both functions once. It adds graphKey(nodes, edges, includePositions). 1B's physics key is graphKey(..., includePositions=false) plus ambient. 1B removes its own graph_io changes.
- [1A, 1B, 2A, 2E] Two registries list the same persisted state under different names: 1A's documentKey sections (graph, ambient, Workshop, plateDocumentKey) and 1B's snapshot slices (graph, workshop, plate, doc). Both specs also add a separate CLAUDE.md/AGENTS.md rule. 2A adds plate.generator, and 2E adds a sidecar file that sits outside both.
  EVIDENCE: Both plate views come from copyPlateAuthoring (native/libs/app/src/app_state.cpp:873-892), and plateAuthoringKey serializes through plateSectionToOjson (app_state.cpp:902-907). CLAUDE.md:12 requires that every edit to CLAUDE.md is mirrored in AGENTS.md.
  RESOLUTION: Make copyPlateAuthoring plus plateSectionToOjson the single plate registry. Make 1B's slices exactly 1A's key sections. Write one combined 'document state' rule in CLAUDE.md and AGENTS.md: new persisted state joins copyPlateAuthoring/plateSectionToOjson or a named slice; user mutators call markUserEdit; derived writers never do; .cryoruns is outside the design file. Then 2A's generator is picked up automatically.
- [1C, 2E] Both specs add a different parameter to the same function. 1C adds a bool, withPositions, to canonicalPlateInputJson and canonicalPlateLoopSpecJson. 2E adds an enum, MeshEncoding {Full, Hash}, to canonicalPlateInputJson only.
  EVIDENCE: Each function has one signature today: native/apps/cryostudio/plate_cli_json.hpp:18 and :25.
  RESOLUTION: 1C adds one enum, MeshEncoding {Full, Omit}, to both functions, defaulting to Full so dumps stay byte-identical. The fingerprint function hashes the mesh bytes separately, including component meshes. 2E uses this enum and adds no parameter of its own.
- [1C, 2E] Two input fingerprints and two per-token ledgers. 1C hashes raw mesh bytes plus a compact dump inside submitPlateSubmission and two new shell helpers, and keeps {token, hash} in ShellState. 2E hashes a MeshEncoding::Hash dump in WindowAsyncController::begin*Run and keeps {kind, inputFp} per token. The same run therefore gets an export input_hash that never equals its history-row fingerprint.
  EVIDENCE: Plate submissions go through submitPlateSubmission (native/apps/cryostudio/window_app.cpp:363-371). Startup-staged submissions are built inside the controller and sent at window_app.cpp:750, :753 and :764. Admission is in WindowAsyncController::beginCycleRun/beginPlateRun/beginPlateLoopRun (window_async_controller.hpp:125-130). The coupled and coolant fields that must be hashed are at window_async_controller.hpp:72-82.
  RESOLUTION: Build one submissionFingerprint() (1C's envelope plus fnv1a64.hpp), computed inside WindowAsyncController at admission. That also covers the staged runs built in advance(). The controller keeps per token {kind, fingerprint}. 1C binds result owners to it for export stamps, and 2E builds RunRecords from the same entry. Drop 1C's ShellState ledger and 2E's private hashing.
- [1C, 2E, 2D] Two engine stamps. 1C's ExportStamp carries one engineVersion plus mesh descriptors. 2E's engineStamp joins NATIVE, E1, E7_*, E8_IHS and COUPLED constants plus the adaptive algorithmVersion. 2D adds ResultProvenance::channelsEngineVersion for Adaptive single-phase results, which neither stamp names.
  EVIDENCE: Version constants live in native/libs/core/include/cryo/types.hpp:52-79 and :399. The native single-phase result is stamped from a separate literal (native/libs/plate/src/channels/singlePhase/couple.cpp:616, defined at native/libs/plate/include/cryo/plate/channels/singlePhase/couple.hpp:32).
  RESOLUTION: Put one engineStamp(result) in 1C's export_stamp. 2E uses it for 'stale: engine updated'. 2D adds channelsEngineVersion to it in the same PR that adds the field. Add a test that fails when a new provenance version field is not in the stamp.
- [1C, 2E] Two CSV conventions and an inverted dependency. 1C's CSV files use screen units (°C, bar, kPa, g/s, mm), a UTF-8 BOM, '#' stamp lines and csvNumber. 2E's CSV uses SI headers such as Tmax_K, written by its own runRecordsCsv(). 2E also says that 1C reuses runRecordsCsv, but 1C ships in phase 1, before 2E exists.
  EVIDENCE: The bench comparison harness reads a predicted CSV in SI: '# schema: cryobench-bench-predicted-v1', then 'test_id,predicted_dP_Pa' (validation/bench/example/dpflow-predicted-example.csv:1-3). Compare mode takes a predicted CSV produced out of band (docs/validation.md:257-264).
  RESOLUTION: Make 1C's csv_format plus stamp lines the only CSV writer. 2E's runRecordsCsv and its sweep CSV call it. Settle units once (see decisions). Recommended: GUI exports use screen units with the unit in every header; the headless --dump-sweep-csv uses SI and can emit the bench predicted schema.
- [2B, 2D] Both specs change the single-phase engine version and edit the same file. 2B bumps E7_SP in types.hpp and in the web to cover its port-frame fix. 2D renames the same constant to e7-sp-native-1.0.0 and says the web stays e7-sp-0.2.0. 2B misses that native single-phase results are stamped from a separate literal, so its native bump would not reach any result.
  EVIDENCE: types.hpp holds E7_SP_ENGINE_VERSION = "e7-sp-0.2.0" (native/libs/core/include/cryo/types.hpp:62). Single-phase results are stamped from E7_SP_ENGINE_VERSION_NATIVE = "e7-sp-0.2.0" (singlePhase/couple.hpp:32, used at singlePhase/couple.cpp:616). 2B edits the port block at singlePhase/couple.cpp:116-133. 2D edits the split and march calls at :248-259 and the result block. CLAUDE.md:83-85 lets each engine bump on its own.
  RESOLUTION: Land 2B first. 2B makes E7_SP_ENGINE_VERSION_NATIVE an alias of cryo::E7_SP_ENGINE_VERSION, bumps native and web together and regenerates. 2D then moves only native to e7-sp-native-1.0.0. Its text changes to 'web stays at the 2B value'. Record each bump in RELEASE-NOTES and a PLAN-v2 amendment.
- [2A, 2B] Two writers own the ports. 2A rebuilds ports from channel roles on every dimension edit and locks Auto-propose and Clear. 2B adds Place inlet/outlet and typed port fields, but never mentions a generator. A picked or typed port is overwritten by the next generator edit.
  EVIDENCE: Today Auto-propose and Clear sit in the Channels card (native/apps/cryostudio/ui/platelab/controls_panel.cpp:334 and :351). 2B replaces the readouts at :323-359, and 2A adds generatorActive to the same card.
  RESOLUTION: Add one generatorActive flag to channelsCardPresentation. It disables every port writer: Auto-propose, Clear, Place inlet/outlet and the typed fields. The tooltip reads 'Detach the generator to edit ports' and links to 2A's Detach. Port tools return after a Detach.
- [2D, 2F] Loop pins clash. 2F's 'no engine bytes move' test pins six secondary-loop dump SHAs and walkthrough numbers such as 67.5 kPa. 2D re-pins the plate_e2e_loop_secondary_* tests, because its single-phase march changes the plate ΔP inside the loop. 2F's risk text is half wrong: 2D keeps secondary lines on singlePhaseDP, but it does move dPCommon.
  EVIDENCE: The single-phase march is called from the split solver (native/libs/plate/src/channels/singlePhase/couple.cpp:245-259). 2D's own change list re-pins plate_e2e_loop_secondary_curve.cmake:136 and the EXPECT_ITER values.
  RESOLUTION: Build 2D before 2F. 2F reads the SHAs and walkthrough values from the status record when it merges, not from today's record. If 2F merges first, 2D re-dumps all six and updates the 2F status rows.
- [1A, 2E] Document replace paths are missed. 2E cancels a sweep and adopts or clears the sidecar only on Open and demo. 1A adds New, Open Recent, Recover and Save As. newDesign keeps engineCoordinator, and 2E routes sweep completions before AppState. So a sweep still running at New would append rows to the new design's history, and Save As never moves the sidecar.
  EVIDENCE: Today the only replace paths are onLoadDesign and onLoadDemo (native/apps/cryostudio/window_app.cpp:482-516). Save writes at window_app.cpp:465-476.
  RESOLUTION: 1A owns beforeDocumentReplace, afterDocumentReplaced and afterDocumentSaved hooks in document_session. Every PendingAction goes through them. 2E registers sweep cancel and sidecar adopt or clear there, plus sidecar persist after a save. The autosave writer never touches a sidecar.
- [1C, 1D] Two sources for the build's version. 1C compiles CRYO_APP_VERSION (default 'dev') and CRYO_GIT_SHA into export stamps. 1D's About window reads 'name' from RELEASE.json at run time, and both issue forms ask for that. A build-tree exe would show 'development build' in About but 'dev' plus a commit in its exports.
  EVIDENCE: CRYO_GIT_SHA is set after add_subdirectory(apps/cryostudio), so cryostudio cannot see it today (native/CMakeLists.txt:193-215). release.ps1 defaults Version to 0.1.0 (scripts/native/release.ps1:46) and writes RELEASE.json beside the exe (:165-175).
  RESOLUTION: 1C owns version identity. About prints CRYO_APP_VERSION and the short commit, both compiled in, plus the RELEASE.json name when that file is present. The forms ask users to paste the About 'Release' line.
- [1C, 1B, 2E] Two meanings of 'current'. 1C's inputs_current uses revision counters (cycleStale, plateResultCurrent). 2E's row status compares fingerprints. 1B bumps revisions on any physics undo, so after an undo-then-redo back to identical inputs, a 1C export says inputs_current: false while the 2E row says current.
  EVIDENCE: loadDesign and edits advance revisions through invalidateGraphInputs (native/libs/app/src/app_state.cpp:3357). setGraph does the same (app_state.cpp:1266).
  RESOLUTION: Once 2E lands, 1C computes inputs_current as fingerprint equality with the same function. Before then, the revision rule is documented in docs/export-formats.md.

## Shared design
- Document state registry (what is persisted, dirty and undoable) | owner 1A | users 1B, 2A, 2B, 2F, 2E
  RULE: copyPlateAuthoring plus plateSectionToOjson is the only plate registry (app_state.cpp:873-907). 1B's snapshot slices equal 1A's documentKey sections. A new persisted field joins one of them in the same PR. 1A's mutation-family test gets one row for each new field (2A generator). Non-persisted UI state (the 2F sink stash) stays out of both. Tie: documentDirty() equals (serializeDesign() != saved bytes).
- Document lifecycle hooks and PendingAction | owner 1A | users 1B, 1C, 2E, 2F
  RULE: Every replace (Open, Open Recent, New, demo, Recover) and every successful save (Save, Save As) goes through beforeDocumentReplace, afterDocumentReplaced and afterDocumentSaved. 1B clears DocumentHistory there. 2E cancels sweeps and adopts, clears or persists the sidecar there. 2F resets its PlateLabUiState fields there. Today only two handlers exist (window_app.cpp:482-516).
- Main menu bar layout | owner 1A | users 1B, 1C, 1D, 2E
  RULE: One agreed order. File: New, Open, Open Recent, Save, Save As, Export, Exit (1C fills Export). Edit: labelled Undo and Redo (1B). Simulate: Transient load (exists, window_app.cpp:1666), then Sweep (2E). Help: guides, forms, About (1D). Merge order is 1A, then 1B, then 1C's Export submenu, then 1D. Labels quoted by docs/user change only with a docs update.
- Undo transaction and markUserEdit | owner 1B | users 2A, 2B, 2F, 1A
  RULE: User mutators mark themselves. Derived writers (routeSync, writeback, finishRun*, 2A port derivation) never mark. One committed generator field, one port pick and one Evaporator Apply each make exactly one step. applySecondaryLoopToEvaporator (app_state.cpp:3032) is one of the three apply methods 1B marks, so 2F's Apply is undoable.
- Submission fingerprint, engine stamp and per-token run ledger | owner 1C | users 2E, 2D, 2B
  RULE: Computed once in WindowAsyncController at admission, for user and startup-staged runs. One FNV-1a 64 implementation (fnv1a64.hpp). canonicalPlateInputJson takes MeshEncoding {Full, Omit}. The mesh and every component mesh are hashed as raw bytes. engineStamp(result) covers every provenance version field, including 2D's channelsEngineVersion. Export stamps and RunRecords read the same entry.
- CSV writer, stamp header and export format contract | owner 1C | users 2E, 2D, 2F
  RULE: Every CSV goes through csv_format (non-finite becomes an empty field) and carries the stamp lines. docs/export-formats.md is the contract. Adding a column or a long-format row (2D dP split, 2E run metrics) is additive with no format bump. Removing or renaming one bumps cryostudio-export-N. One unit convention for all GUI CSVs.
- Version identity (app version, commit) | owner 1C | users 1D
  RULE: CRYO_APP_VERSION and CRYO_GIT_SHA are defined before add_subdirectory(apps/cryostudio). About, exports and issue forms all show the same string.
- Engine-version constants and golden regeneration | owner 2B | users 2D, 2C, 2E, 2F
  RULE: Each stamped version string has one definition: native stamp literals alias types.hpp (fixes singlePhase/couple.hpp:32). Bumps are sequenced: 2B (E1, E7_SP, E7_SC on both engines), then 2D (native single-phase only). Any warning text or byte change on a byte-gated native fixture takes a recorded bump (CLAUDE.md:137-140, :166-167). 2C must check its new warnings against 2D's native self-golden before that golden is first committed.
- Port authority and frame | owner 2B | users 2A, 2D, 2F
  RULE: Ports are plate-local (relative to the plate bbox minimum). All solver paths go through resolveChannelPorts. Exactly one inlet and one outlet. While a generator is active, 2A is the only port writer and every 2B tool is disabled. Any per-port K (a 2D option) must attach to the same ChannelFlowSpec regions, not a new port list.
- Placement carry when the plate frame changes | owner 2B | users 2A
  RULE: All carry functions live together in plate_geometry/loadmap with a trigger table. A datum shift from tagging or hiding a component uses carryPortsWithDatum and carrySideLoadsWithDatum (2B, E14). A generator resize uses carryFootprintByCentre (2A). A load-face rotation clears ports with a notice. No carry function moves an item a second time.
- Warning registry, parity filter and resolution rule | owner 2C | users 2A, 2D
  RULE: New codes are registered in warnings_registry.cpp. compareWarningSets drops only unexpected THIN_FEATURE_* entries, and 2D's web tie-back uses that filtered comparison. The two-cell rule and floorToTwoSigFigs are the only resolution rule. 2A keeps kMinGeneratedWall as a hard floor, and shows a soft hint when a wall is under two minimum cells.
- Worker mailboxes, Engine Coordinator claims and the prepare report | owner 2E | users 2F, 2B, 2C
  RULE: Only runs and sweep points claim the coordinator. 2F's coolant preview uses its own coalescing mailbox, shows 'updates after the current run' while the worker is busy, and never claims the coordinator. preparePlateReport (solver_thread.cpp:40-79) is extended in one place: 2C's diagnostics arrive through preparationDiagnostics, and 2B appends its port verdict after a successful prepare.
- Plate results panel model | owner 2D | users 1C, 2E, 2C
  RULE: Chip, ΔP column and dP split rows come from results_panel_model, with no strings in renderers. 2E embeds its history section below the existing warning list. 1C's CSV builders reuse the panel's row helpers, so screen and file agree.
- [F] contract headers and adversarial review | owner 1B | users 1A, 2A, 2B, 2D, 2F
  RULE: app_state.hpp and types.hpp are [F]-owned (native/libs/app/CMakeLists.txt:10). Each phase opens one [F] work item that lists every header change (1A and 1B in phase 1; 2A, 2B, 2D and 2F in phase 2). One adversarial review runs before each phase gate (CLAUDE.md:207-208).
- User guides and quoted labels | owner 1D | users 1A, 1B, 2A, 2B, 2C, 2D, 2F
  RULE: cryostudio::help_docs fails when a bold label in docs/user no longer matches a source literal. A spec that renames a quoted label updates docs/user in the same commit.
- Process ledger (CLAUDE.md/AGENTS.md, PLAN-v2, RELEASE-NOTES, epic and decision numbers) | owner 1A | users 1B, 1D, 2A, 2B, 2C, 2D, 2E, 2F
  RULE: Write one combined CLAUDE.md rule block and mirror it byte for byte in AGENTS.md in the same commit (CLAUDE.md:12). PLAN-v2 amendments are dated and append-only. Epic and decision numbers are assigned at kickoff in landing order, so 2A does not assume E17.
- Web minimum pattern | owner 2A | users 1A, 2B, 2D, 2F
  RULE: The web preserves native-only blocks raw (the loopRaw/generatorRaw pattern), clears them on preset or mesh replace, and shows a note. It never solves a design it cannot represent without saying so. Tooltip notes state that desktop numbers differ (2D).

## Build order
1. 1A (parallel with: 1C, 1D) It owns the document key, newDesign, the lifecycle hooks and the File menu that 1B, 1C, 1D and 2E build on. Its first PR also exports the graph_io serializers that 1B needs.
2. 1C (parallel with: 1A, 1B) Steps 1-4 (stamp, CSV, headless, VTK) do not touch the menu. Run them on the second developer from day one. Its fingerprint and CSV writer must exist before 2E. The Export submenu lands after 1A's File menu.
3. 1B (parallel with: 1C, 1D) It needs 1A's dirty contract, newDesign boundary and graphKey, and it should merge its Edit menu after 1A. It is the last big phase-1 item touching window_app.cpp.
4. 1D (parallel with: 1B, 1C) Issue forms and the Help menu can land early. The guides must land after 1A and 1B rename 'Save design...' and 'Undo plate edit'. The new-user run-through closes gate 1.
5. 2B (parallel with: 2C, 2A) The port-frame fix changes solver results and bumps E1, E7_SP and E7_SC on both engines. Doing it first means 2D's later native bump starts from a settled baseline and only one regeneration per engine path is reviewed at a time.
6. 2C (parallel with: 2B, 2A) Pure libs/plate work with no UI or file change. Its warnings must be in place before 2D commits a byte-gated native self-golden.
7. 2A (parallel with: 2B, 2C, 2D) The generator core and file block can start at phase-2 start. Its UI step must follow 2B's Channels-card change, so the port lock covers 2B's tools. It produces the simple plate needed for gate 2.
8. 2D (parallel with: 2A, 2E) It follows 2B in singlePhase/couple.cpp and in version sequencing. It must precede 2F, whose loop pins it moves, and gate 2, whose ΔP and h it defines.
9. 2E (parallel with: 2D, 2F) It reuses 1C's fingerprint and CSV, and its engine stamp must include 2D's channelsEngineVersion. Run history (2E-a) can start once 2D's provenance field exists. The sweep (2E-b) is needed for gate 2's ΔP-vs-flow curve.
10. 2F (parallel with: 2E) It records its loop pins after 2D moves them, and it shares the worker mailbox design with 2E. It has no downstream dependants inside phases 1 and 2.

## Phase effort
- Phase 1 (1A, 1B, 1C, 1D): 31 to 44 days. Raw sum is 32-45 days. Remove about 1 day of overlap: the graph_io export and graph key done once (1A and 1B), one combined CLAUDE.md/AGENTS.md rule, and 1B's dropped 'Load demo' undo entry. Add about 0.5 day to move 1C's ledger into WindowAsyncController. Merge cost on window_app.cpp is not double-counted but is real. With two developers, elapsed time is about 17-24 working days.
- Phase 2 (2A, 2B, 2C, 2D, 2E, 2F): 72 to 101 days. Raw sum is 75-105 days. Remove about 3-4 days: 2E's fingerprint and CSV reuse 1C's (about 1.5-2), one single-phase regeneration and re-pin cycle instead of two (2B and 2D, about 0.5-1), and the shared 2A/2B port-lock UI (about 0.5). Add about 0.5 day for the 2B alias fix, 2E's replace-hook wiring and 2F's re-recorded pins. Not included: gate-2 validation work, which no spec covers (about 5-10 extra days plus rig or ANSYS time).

## Decisions
- Unit convention for every user-facing CSV export | needed by 1C, 2E
  OPTIONS: Screen units (°C, bar, kPa, g/s, mm) for every CSV; SI (K, Pa, kg/s, m) for every CSV; screen units in the GUI and SI in headless dumps.
  RECOMMEND: Use screen units, with the unit in every header, for GUI exports. Headless --dump-sweep-csv stays SI and can write the bench predicted schema. Switch the transient CSV to °C now, behind the format line.
- VTK coordinates: mm or m | needed by 1C
  OPTIONS: mm (matches the screen) or m (matches ANSYS load mapping).
  RECOMMEND: Use m with an explicit units line. Gate 2's ANSYS twin is the main consumer, and ParaView rescales easily.
- Who owns the app version string, and what About shows | needed by 1C, 1D
  OPTIONS: Compiled CRYO_APP_VERSION plus commit; RELEASE.json name at run time; both.
  RECOMMEND: Use the compiled version and commit as the identity. Show the RELEASE.json name as a supplement. Make release.ps1 the only setter.
- Allow exporting a stale result | needed by 1C, 2E
  OPTIONS: Allow with inputs_current: false; block the export.
  RECOMMEND: Allow it, and stamp it from the fingerprint compare once 2E lands.
- CSV delimiter for the team's Excel locale | needed by 1C, 2E
  OPTIONS: Comma only; add a .tsv option.
  RECOMMEND: Comma only for phase 1. Check one team PC's list separator before 1C merges.
- Autosave interval and recovered-file target | needed by 1A
  OPTIONS: Fixed 60 s floor or a user setting. A recovered design stays Untitled, or keeps its original path as the Ctrl+S target.
  RECOMMEND: Use the fixed adaptive floor. Recover as Untitled, with the original path shown in the title and offered by Save As. 2E's sidecar merge then handles history.
- Web scope in phase 1 (autosave, undo, demo carry-over) | needed by 1A, 1B
  OPTIONS: beforeunload plus confirm only, or IndexedDB autosave and web undo. Native-matching demo reset on the web, or keep today's carry-over.
  RECOMMEND: beforeunload plus confirm only. Keep web demo carry-over and record it. Do not count HVJ-04 as closed on the web.
- Undo behaviour details | needed by 1B
  OPTIONS: Notice or view switch for cross-view undo. Depth 64 or 200. Whether a transient Run is an undo step. Whether HVJ-04 also needs a port-replacement prompt.
  RECOMMEND: Keep the notice, keep depth 64, keep a transient Run as one plate step, and defer the HVJ-04 prompt to phase 3.
- GitHub repository visibility, accounts and the triage owner | needed by 1D
  OPTIONS: Public repo; private repo with accounts for all engineers; another tracker.
  RECOMMEND: Settle this before 1D step 1. The forms are useless to engineers without accounts. Name one triage owner and a weekly review.
- Customer geometry in issue attachments | needed by 1D
  OPTIONS: Forbid it; allow it in a private repo only.
  RECOMMEND: Forbid it in the forms. Route geometry through an internal share.
- Load anchoring when a generated plate is resized | needed by 2A, 2B
  OPTIONS: Plate centre; minimum corner; a per-load choice.
  RECOMMEND: Use the plate centre for top and bottom faces, as 2A proposes, with the overhang notice. Keep it consistent with the 2B carry trigger table.
- Serpentine on Adaptive and turn losses (2D-B) | needed by 2A, 2D
  OPTIONS: Keep serpentines Uniform-only with ΔP as a lower bound; schedule an Adaptive multi-pass epic and 2D-B in phase 3; pull 2D-B into phase 2.
  RECOMMEND: Keep serpentines Uniform-only and labelled as a lower bound. Use a parallel-bore plate for gate 2. Schedule 2D-B early in phase 3.
- Supersede D-E7-8 natively, and the closure details | needed by 2D
  OPTIONS: Approve the native duct-shape and entrance model while the web keeps Nu 4.36. Choose H1 or a T/H1 midpoint. Choose a fixed plenum port K or an editable per-port K.
  RECOMMEND: Approve it with a PLAN-v2 amendment. Use H1, with the stated lower bound. Use a fixed K now; an editable K adds design-file keys and touches 2B's port model.
- How users are told that solver numbers changed | needed by 2B, 2D, 2E
  OPTIONS: Release notes only; a one-time notice on opening affected designs; rely on 2E 'stale: engine updated' rows.
  RECOMMEND: Release notes plus 2E's engine-updated status. Add a one-time notice only for Uniform designs with a non-zero mesh minimum and ports (2B).
- Block Run when the port check fails | needed by 2B
  OPTIONS: Keep today's fallback or refusal; block Run.
  RECOMMEND: Do not block. Show the verdict on the Channels card.
- THIN_FEATURE severity and the gap threshold | needed by 2C, 2A
  OPTIONS: LOST as Warning or Critical. Two or three cells across a coolant gap.
  RECOMMEND: Keep Warning and two cells for phase 2, so plate-e2e exit codes and the 2A defaults stay quiet. Revisit after the false-alarm count on cpu-evap.stl.
- Run history scope and hand-off | needed by 2E, 1A, 2F
  OPTIONS: Whether a run marks the design modified. Record cap. Bundling the sidecar on Save As. Recording loop-of-plates runs.
  RECOMMEND: A run does not mark the design modified (1A agrees). Cap at 500 records. No bundling yet. Record loop runs and sweep the pump flow in a phase-3 follow-up, unless gate 2 uses the loop.
- Web note and other E15 deviations | needed by 2F
  OPTIONS: Accept the web note as a recorded deviation from 'src untouched'; drop it.
  RECOMMEND: Accept it and ship it as a separate PR. Pump curve entry is coefficient-only for now. Pump and chiller Builder parts stay deferred.
- Web parity for phase-2 features | needed by 2A, 2B, 2C, 2D
  OPTIONS: Preserve-and-note only; port generator, picking, thin check and duct model to the web later.
  RECOMMEND: Preserve-and-note only. Check that the web refuses to solve a generator design with no geometry instead of solving another mesh.
- Epic and decision numbering for new work | needed by 2A, 2D, 1B, 2B, 2C, 2F
  OPTIONS: Each spec claims a number; one owner assigns at kickoff.
  RECOMMEND: One owner assigns numbers in landing order. 2A does not assume E17.
- Gate-2 reference case: bench rig or ANSYS twin | needed by 2A, 2D, 2E, 1C
  OPTIONS: A bench campaign through the existing compare harness; an ANSYS Fluent/Icepak twin of a 2A parallel plate; both.
  RECOMMEND: Start with an ANSYS twin of the default 2A parallel plate, at three flows and two loads. Run a single-phase water ΔP-vs-flow bench sweep when rig time allows, per docs/validation.md.

## Gate check
- Gate 1 (end of phase 1): a new user solves a plate from the guide | covered: partly | 1D supplies the guide, the Help menu and a timed run-through, but nothing in it has been run yet. Mixed exit T 29.2 °C comes from an energy balance, and the displayed number formats are unconfirmed. The guide must wait for 1A and 1B labels. First launch can still fail before the guide matters: the exe is a console app that prints 'fatal:' with no Vulkan driver, and SmartScreen behaviour is unchecked. The release package must copy docs/user, but RELEASE.json notes still say Vulkan is optional (scripts/native/release.ps1:173). Form access depends on the unresolved private-repo question (release.ps1:196). Missing: a named new-user tester and a written pass rule (10 minutes, converged, energy balance under 1 %, Mixed exit T in band).
- Gate 2 (end of phase 2): a simple plate matches a bench measurement or an ANSYS twin | covered: no | No spec delivers the comparison. The specs supply the pieces: a simple plate (2A), corrected ΔP and laminar h (2D), field export (1C) and a flow sweep (2E). Missing: a chosen reference case with matched boundary conditions; an ANSYS twin model or bench data; acceptance tolerances for Tmax, Rjc and ΔP; and a path from native output into the harness. The bench harness is web-only. Its compare mode takes an SI predicted CSV ('test_id,predicted_dP_Pa', validation/bench/example/dpflow-predicted-example.csv:3), and predict mode is a stub (docs/validation.md:349-354). 2E's sweep may refuse Adaptive plates (its notVerified list), and Adaptive is the default for 2A Parallel and Waterblock. 2D omits turn and header losses, so a serpentine reference would fail on ΔP. 1C's VTK is in mm while ANSYS mapping wants m. No calibration step (CP-09) or resolution band (VAL-05) is in scope.

## Gaps
- Gate 2 validation work: no spec owns the reference case, the ANSYS twin or the bench campaign, the tolerances, or a native-to-harness predicted CSV. The harness's predict mode is a stub (docs/validation.md:349-354).
- Flow sweep on Adaptive plates: 2E may refuse Adaptive sweeps if they need the prepare step. Adaptive is the default for new designs and for 2A Parallel plates, so the promised ΔP-vs-flow curve may be unavailable on the plates that matter.
- Flow sweep on the coolant loop: 2E refuses loop runs, and 2F defers the system-curve plot to 2E. No spec sweeps pump flow or setpoint.
- Loop-of-plates results export: 1C hands the loop summary (dPCommon, totalDuty, per-station table) to 2F, and 2F does not export it. The loop secondary results have no CSV.
- Run history skips loop-of-plates, solve-for, coupled and transient runs (2E out of scope). Unsaved history is lost on crash recovery, because 1A autosaves only the design.
- Undo in every view: the transient window draft before Run has no undo (1B), and the web has no undo at all. HVJ-04's silent edge replacement stays on the web.
- Autosave: native only. The web gets beforeunload and confirm, not autosave. An uncommitted transient draft is not autosaved.
- Export of tables and images: native only, with no web export (WUX-06). A sweep plot image is only reachable through the whole-window PNG.
- SolidWorks guide: covers STL from one assembly file only. A STEP route and a unit plausibility check (GEO-11) are deferred, so an inch export mistake shows only in the Bounding box readout.
- Feedback forms: required fields may not be enforced on a private repository, and engineers without GitHub accounts cannot file.
- Parametric generator: serpentines are Uniform-only. There are no pin-fin, headered or U-flow patterns, and the web cannot generate plates.
- Click-to-place ports: one inlet and one outlet only (CP-08 deferred). There is no web picking.
- Corrected pressure drop: turn, header, contraction and expansion losses are deferred to 2D-B, so serpentine ΔP is a lower bound. The web keeps the old round-pipe and Nu 4.36 model, so the same file solves differently in each app.
- Thin-feature warning: native only. There is no per-feature card or one-click fix.
- Cross-spec plumbing with no owner until this review: the document lifecycle hooks (2E needs them for New, Open Recent, Recover and Save As), the unified fingerprint and ledger, and the E7_SP native alias. Each is assigned above.
