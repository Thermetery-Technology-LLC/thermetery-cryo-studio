# Items from the second cross-check

Each item names the specs involved, what was wrong, the evidence given, and the resolution that the named specs were then asked to apply.
Whether the specs now agree is NOT recorded here. That is the question.

## P1. (was only partly resolved)
- **conflict:** 1C/2E/2D: two engine stamps
- **status:** partly
- **note:** Design-level: engineStamp(result) in 1C's export_stamp is now the only stamp, and 2D says it adds channelsEngineVersion in the same PR. 1C's member-count probe pins 8, which matches ResultProvenance today (native/libs/core/include/cryo/types.hpp:482-501). Not finished: 2D has no change row for export_stamp.{hpp,cpp} or tests/export_stamp_test.cpp, so the count-8 pin breaks in 2D's PR with no planned edit. 1C does not say what engineStamp returns for an E0 result, whose provenance is optional and absent (types.hpp:1653). It also does not say what it returns for a SystemResult. 2E needs NATIVE_ENGINE_VERSION and CYCLE_ENGINE_VERSION in those cases. The list of 'versions this build defines' that 2E's check needs has no owner (see the new conflicts).

## P2. (was only partly resolved)
- **conflict:** 1C/2E: two CSV conventions and an inverted dependency
- **status:** partly
- **note:** Settled: csv_format is the only writer, GUI CSVs use screen units with the unit in each header, the headless --dump-sweep-csv stays SI, and 1C no longer depends on 2E. The edit created a layering break, listed as a new conflict. 2E's runRecordsCsv and its test sit in libs/app, but csv_format sits in apps/cryostudio. The bench predicted schema is now written by no spec, which is acceptable, but 1C's bom=false option then has no caller.

## P3. (was only partly resolved)
- **conflict:** 1C/1B/2E: two meanings of 'current'
- **status:** partly
- **note:** Phase 1 documents the revision rule and its undo/redo caveat in docs/export-formats.md. 2E step 2 says it switches inputs_current to fingerprint equality, and its fingerprint test checks agreement after undo and redo. But 2E has no change row for 1C's export handlers, export_stamp or docs/export-formats.md. run_fingerprint has only plate and cycle current-state hashes, so loop and loop-station exports stay on the revision rule. 2E recomputes the current hash only while a history panel is visible, but an export needs it on demand.

## N1. (new conflict)
- **specs:** 1C, 2E
- **problem:** Layering break. 2E puts RunRecord and runRecordsCsv in libs/app (run_record.hpp/.cpp, tested by app::run_record) and says they write 'through spec 1C's csv_format'. 1C puts csv_format in native/apps/cryostudio/csv_format.{hpp,cpp}. libs/app cannot include or link app-layer code, so the app::run_record CSV test cannot be built as specified.
- **evidence:** cryo_app links only PUBLIC cryo_core cryo_props_headers and PRIVATE nlohmann_json cryo_plate (native/libs/app/CMakeLists.txt:87-89). The layer is meant to stay window-free (:7-8). 1C changes row: 'native/apps/cryostudio/csv_format.hpp add'. 2E changes row: 'native/libs/app/tests/run_record_test.cpp ... CSV through csv_format in both unit modes'.
- **resolution:** 1C places csv_format (csvField, csvNumber, bom option, stamp-line writer) in libs/app as cryo/app/csv_format.hpp. It is dependency-free and sits beside cryo/app/units.hpp, which 2E already uses for unit conversion. apps/cryostudio export_tables keeps calling it. 2E needs no change.

## N2. (new conflict)
- **specs:** 2E, 1C, 1B
- **problem:** The current-state fingerprint needs request fields that only a non-const call computes. 2E's currentPlateFingerprint(app) must equal the admission fingerprint, which hashes coolantFluid, coupledCycleSpec and commandedChargeKg. AppState decides those inside beginRunPlate(), which also claims the coordinator and sets plate.running. 2E says 'no [F] contract header changes', so it would have to copy the routing rules into the app layer, where they can drift.
- **evidence:** PlateRunRequest carries coupledCycleSpec, commandedChargeKg and coolantFluid (native/libs/app/include/cryo/app/app_state.hpp:507-521). Only plateInput() is const (:686). beginRunPlate claims the job and sets running (native/libs/app/src/app_state.cpp:2119-2122), then applies the coolantFluid rule (:2160-2163) and the coupled routing (:2164 on). app_state.hpp is [F]-owned (native/libs/app/CMakeLists.txt:10-11).
- **resolution:** Add a const AppState::plateRunInputs() (and the cycle equivalent) that returns the request fields with no token. beginRunPlate builds its request from it. List it in the phase-2 [F] work item, owned by 2E. 1C's fingerprint overloads and 2E's current-state hash both call it. Keep 2E's 'Fingerprint equals submission' test on plate-flooded as the guard.

## N3. (new conflict)
- **specs:** 1C, 2E
- **problem:** The run ledger has no admission API for sweep points. 1C writes ledger entries only inside beginCycleRun, beginPlateRun and beginPlateLoopRun, which call AppState::begin*Run and so set plate.running. 2E's sweep points must not do that. 1C's ledger also keeps one pending entry per job kind and binds it to a published owner on acceptance. Sweep completions never publish. Plate and loop runs share EngineJobKind::Plate.
- **evidence:** beginPlateRun calls app.beginRunPlate() (native/apps/cryostudio/window_async_controller.cpp:75). That call sets plate.running and the backend job (native/libs/app/src/app_state.cpp:2122-2127). Loop and plate both claim EngineJobKind::Plate (window_async_controller.cpp:103-104). 2E design: points 'never set plate.running ... the controller admits each point and writes its ledger entry'.
- **resolution:** 1C's controller exposes admitWithFingerprint(token, kind, fingerprint) and a submissionFingerprint overload that takes PlateSimInput plus the request fields. 2E's sweep admission calls them. 1C's design states that sweep-owned entries are read through runLedgerEntry(token), removed by 2E's router and never bound to an owner. The window_async_controller test adds a sweep-point case.

## N4. (new conflict)
- **specs:** 1C, 2E, 2D
- **problem:** The engine-updated check has two owners and undefined inputs. 2E's 'stale: engine updated' needs the set of version strings the current build defines. 2E says that if 1C does not expose it, '2E adds knownEngineVersions() beside it in export_stamp', which means 2E would edit a 1C-owned file. 1C's engineStamp also does not define its output for a result without provenance or for a SystemResult.
- **evidence:** PlateSimResult::provenance is optional and absent on E0 paths (native/libs/core/include/cryo/types.hpp:1653). ResultProvenance has 8 members today (:482-501). 2E's notVerified names knownEngineVersions(). 2D adds channelsEngineVersion but has no change row on export_stamp.
- **resolution:** 1C owns knownEngineVersions() and specifies engineStamp for absent provenance (NATIVE_ENGINE_VERSION) and for SystemResult (CYCLE_ENGINE_VERSION). It adds a test that every string engineStamp can emit is in the list. 2D adds change rows for export_stamp.{hpp,cpp} and tests/export_stamp_test.cpp in its result-plumbing step: the count goes to 9 and the new field is named.

## N5. (new conflict)
- **specs:** 1C, 2D
- **problem:** The two specs disagree on where the ΔP split goes, and 2D has no rows for it. 1C says 2D's ΔP and dP split rows 'join plate_summary as additive rows'. 2D says it adds 'split columns in 1C's channel CSV'. 2D lists no change row for export_tables.{hpp,cpp}, export_tables_test.cpp or docs/export-formats.md, so the contract doc would not describe the new data.
- **evidence:** 1C design 'Builders and the headless twin' and 2D step 7 'split columns in 1C's channel CSV'. 2D changes list: no export_* or docs/export-formats.md entry.
- **resolution:** Use long-format rows in plate_summary (scope = channel id; quantities dP_friction, dP_ports, dP_accel). These are additive under 1C's rule, with no format bump. 2D adds change rows for export_tables.cpp, export_tables_test.cpp and docs/export-formats.md.

## N6. (new conflict)
- **specs:** 2A, 2C
- **problem:** 2A is missing a dependency, and the two specs place the helper in different files. 2A's two-cell wall hint and its card test call 2C's kMinCellsAcross and floorToTwoSigFigs, but 2A's dependsOn is [1A, 1B, 2B] and omits 2C. 2A also says 2C exports floorToTwoSigFigs 'from voxel_advisor.cpp:101'. 2C moves it into libs/plate thin_features.hpp. Today the function is file-local in libs/app.
- **evidence:** floorToTwoSigFigs sits in an anonymous namespace in libs/app (native/libs/app/src/voxel_advisor.cpp:20, :101). 2C changes row: thin_features.hpp declares kMinCellsAcross and floorToTwoSigFigs, and voxel_advisor calls cryo::plate::floorToTwoSigFigs. 2C step 1: 'Land the header early: 2A's wall hint calls it.' 2A card test: 'The 0.75 mm fin shows the two-cell hint'.
- **resolution:** Add 2C to 2A's dependsOn, needed only by step 4 (native UI). 2A cites cryo/plate/thin_features.hpp for both symbols. 2C step 1 merges before 2A step 4.

## N7. (new conflict)
- **specs:** 2A, 2B
- **problem:** Both specs claim the generator lock, and 2B's guard reads a field that does not exist yet. 2B implements generatorActive gating in plate_panel_model.cpp and controls_panel.cpp, and 2A's change rows also claim to 'disable Auto-propose, Clear and 2B's port tools'. 2B says carryPortsWithDatum does nothing while a generator is active, and sets channelsAuthorable false then. But 2B merges before 2A, so plate.generator does not exist yet. 2A lists neither the carry guard nor the channelsAuthorable value.
- **evidence:** Today Auto-propose and Clear are gated only by canAutoPropose/canClearPorts from channelsCardPresentation, which has no generator input (native/apps/cryostudio/ui/platelab/plate_panel_model.hpp:231, :236, per 2B's today row). 2B changes rows: loadmap.cpp 'no-op while a generator is active', and plate_viewport_model.hpp channelsAuthorable. 2A changes rows: plate_panel_model.cpp and controls_panel.cpp 'disable ...'. 2A step 4 and 2B step 5 both budget the lock.
- **resolution:** 2B owns the gating code and the flag in the presentation and viewport geometry. 2A owns only the value: generatorActive = plate.generator.has_value(), passed at the call sites. 2A adds the generator guard inside carryPortsWithDatum in its own PR. 2A's rows are reworded to 'pass generatorActive', and about 0.25-0.5 day comes off 2A step 4.

## N8. (new conflict)
- **specs:** 1C, 1D
- **problem:** Two functions are named releaseLine and return different strings. 1C's build_info::releaseLine() returns 'Cryo Studio <version> (<commit 12>)'. 1D's help_links releaseLine(identity, name) returns 'Release: <identity> (<name>)'. 1C says '1D's About calls releaseLine()'. 1D says window_app builds the identity from the macros. The About line could end up built two ways.
- **evidence:** 1C changes row build_info.hpp; 1D changes rows help_links.hpp/.cpp and its design 'Opener and release line'. The version macros are not visible to cryostudio today (native/CMakeLists.txt:194, :202).
- **resolution:** Rename 1D's function aboutReleaseLine(identity, name). window_app passes build_info::releaseLine() as the identity. The help_docs and export_stamp tests both assert the prefix 'Cryo Studio '.

## N9. (new conflict)
- **specs:** 1C, 1B
- **problem:** 1C's dependsOn does not match the agreed merge order. 1C lists only 1A, but its menu step merges 'after 1A's menu PR and 1B's Edit menu'.
- **evidence:** 1C step 5 detail and the shared menu rule (merge order 1A, 1B, 1C, 1D). 1C dependsOn ["1A"].
- **resolution:** Add 1B to 1C's dependsOn as a merge-order dependency of step 5 only. Steps 1-4 and the PNG capture plumbing stay free to start.
