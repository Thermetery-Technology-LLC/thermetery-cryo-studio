# 2F · Coolant loop panel

The Plate Lab "Loop of plates" card gains a Chiller loop mode. It authors, validates and reports the pumped secondary coolant loop that the native engine already solves (E15, the secondary coolant loop work; this is its unbuilt milestone M5). A thermal engineer can size a glycol or brine loop between a chiller and cold plates without editing JSON or using CLI flags.

**Size:** L, 12.5 to 17.5 engineer-days. **Depends on:** 1A, 1B, 2D.

Basis for the estimate: The engine, persistence, apply and undo exist; the work is UI models, one validation extraction, one mailbox, a small web note and tests, against a kickoff estimate of about 600 lines for the core. Reconciliation adds the lifecycle reset, one undo test and the [F] listing (about 0.5 day).

## What the user gets

- A 'Chiller loop' toggle on the Loop card opens Fluid, Pump, Lines and Chiller sections. The refrigerant inlet fields that the loop ignores are hidden.
- Before a run, the Fluid section shows density, cp, viscosity, conductivity and the freeze point at the chiller supply temperature. It warns when the setpoint is within 5 K of freezing.
- Each section lists its own input problems. A value the design file would drop on reload can no longer be saved.
- A custom-fluid editor (T0 plus a value and slope per property) shows a COOLANT_TABLE_INVALID message before any run when a slope drives a property through zero.
- After a run the card shows supply, return and chiller-outlet temperatures, a pressure-drop bar (supply line, plates, return line), pump power, Reynolds numbers, inventory, freeze margin and, for a curve pump, the operating point on the curve.
- An 'Apply return T and ṁ·cp to Evaporator part' button does from the GUI what the --apply-loop-to-evaporator CLI flag does (the flag stays). With 1B in place, one Ctrl+Z undoes it. The web app shows a note naming the desktop-only loop.

## How it works today

| Behaviour | Code |
| --- | --- |
| The engine solves the closed loop: pump, supply line, plate manifold, return line and sink. The spec and result types are complete, including pump-curve fields. | [plate_loop.hpp:273](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/plate_loop.hpp#L273), [plate_loop.hpp:366](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/plate_loop.hpp#L366), [plate_loop.hpp:433](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/plate_loop.hpp#L433), [secondary_loop.cpp:5](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/coupled/src/secondary_loop.cpp#L5) |
| Persistence exists. parseLoopConfig reads plate.loop.{fluid, lines, pump, sink}, loopToOjson writes them, and patchLoop patches them in place. Both functions sit in an anonymous namespace, so tests outside app_state.cpp cannot call them. | [app_state.cpp:357](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L357), [app_state.cpp:385](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L385), [app_state.cpp:45](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L45), [plate_document_patch.cpp:404](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/plate_document_patch.cpp#L404) |
| The Loop card has no secondary-loop inputs. Its fluid combo lists the refrigerant list st.fluids. Mass flow, inlet temperature and pressure stay visible although a sink shadows them. The status record marks D-E15-15 and all M5 rows 'not started'. | [loop_panel.cpp:243](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/loop_panel.cpp#L243), [loop_panel.cpp:273](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/loop_panel.cpp#L273), [app_state.cpp:2643](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2643), [e15-coolant-loop-status.md:36](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e15-coolant-loop-status.md#L36), [e15-coolant-loop-status.md:254](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e15-coolant-loop-status.md#L254) |
| An absent loop fluid falls back to the inlet name fluidManual (default R134a), not to Water. The channels-card selector writes no spec for its Water row, and its absent-fluid label is 'Water (R718)'. | [app_state.cpp:2651](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2651), [plate_loop_config.hpp:33](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/plate_loop_config.hpp#L33), [solver_thread.cpp:728](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/solver_thread.cpp#L728), [plate_panel_model.cpp:377](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L377), [plate_panel_model.cpp:393](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L393) |
| Validation is the single string from loopRunBlocker(), shown above Run. The fromCycle checks need the cycle result and the compiled graph. The parser is stricter than the blocker: a line without tAmbient, or with ID <= 0, drops the whole lines object on load. | [app_state.cpp:2704](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2704), [app_state.cpp:2752](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2752), [app_state.cpp:2804](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2804), [secondary_loop_json.hpp:63](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/src/secondary_loop_json.hpp#L63), [secondary_loop_json.hpp:77](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/src/secondary_loop_json.hpp#L77), [loop_panel.cpp:350](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/loop_panel.cpp#L350) |
| The loop results view never reads result.secondary. The secondary warnings (LINE_LAMINAR, COOLANT_FREEZE_MARGIN, COOLANT_BELOW_FREEZE) do reach the warning list. The 5 K freeze band is a file-local constant, and its message hard-codes '5 K'. | [loop_panel_model.cpp:131](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/loop_panel_model.cpp#L131), [secondary_loop.cpp:549](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/coupled/src/secondary_loop.cpp#L549), [secondary_loop.cpp:77](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/coupled/src/secondary_loop.cpp#L77), [secondary_loop.cpp:603](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/coupled/src/secondary_loop.cpp#L603) |
| applySecondaryLoopToEvaporator() exists, but only the CLI calls it. The Inspector note names the CLI flag. The card's only Apply button writes duty and dPCommon into the DX cold-plate part, with no secondary-loop check. | [app_state.cpp:3032](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L3032), [plate_e2e_cli.cpp:254](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/plate_e2e_cli.cpp#L254), [builder_view_model.cpp:43](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/builder/builder_view_model.cpp#L43), [loop_panel.cpp:463](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/loop_panel.cpp#L463), [app_state.cpp:3005](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L3005) |
| No custom-fluid editor exists; the hint says to edit the design file. The parser drops a custom fluid that lacks T0, rho0, cp0, k0 or mu0. | [plate_panel_model.cpp:424](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L424), [coolant_fluid_json.hpp:84](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/src/coolant_fluid_json.hpp#L84) |
| Undo covers loop edits, because plate.loop lives in PlateLabState and the frame snapshots plate state. Builder apply calls updateNodeData on the graph, which plate history does not cover. | [app_state.hpp:396](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/app_state.hpp#L396), [window_app.cpp:1624](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1624), [window_app.cpp:1801](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1801), [app_state.cpp:1216](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1216) |
| The web keeps plate.loop raw and writes it back unchanged, but shows nothing about it. Native allows a single-plate Run with an enabled loop; only the loop run checks the blocker. The docs still call E15 proposed. | [designFile.ts:511](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/designFile.ts#L511), [designFile.ts:630](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/designFile.ts#L630), [ControlsPanel.tsx:121](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/ControlsPanel.tsx#L121), [app_state.cpp:2830](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2830), [SCOPE-STATUS.md:31](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/SCOPE-STATUS.md#L31), [README.md:74](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/README.md#L74), [PLAN-v2.md:1084](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/PLAN-v2.md#L1084) |

## Design

### Alignment and deviations

This follows the planned M5 and D-E15-15 (docs/PLAN-E15-kickoff.md:342, :530): four sections in the Loop card, every string in loop_panel_model, the renderer owning widget order only. Each deviation is recorded in the status doc. (1) The secondary admission checks move from loopRunBlocker to a pure libs/app function, with their strings unchanged. (2) The web gains a note, which breaks the 'src untouched' non-goal (kickoff:588); WUX-01 is the reason. (3) The walkthrough uses the committed MCA-28 % fixtures. The planned 40 % MPG at −25 °C is below that brine's freeze point (status:77 records a 0.418 K margin at 253 K). (4) Mass fraction is a numeric field checked against CoolProp's fitted range, not a 0–60 % slider. Rejected: pump and chiller Builder parts (SYS-09), per D-E15-1 (kickoff:179). HVJ-05 is stale for fromCycle, because the closure re-solves the cycle at each iterate (plate_loop.hpp:260). It still holds for DX plates. The panel never writes ports. Plates in the loop keep exactly one inlet and one outlet in the plate-local frame, resolved through 2B's resolveChannelPorts (a 2B addition, absent at 195252e). Multiple ports stay with 2B (CP-08).

### Data model and validation

No persisted key is added. The chiller-loop state is 'sink present' (loopHasSecondary, plate_loop_config.hpp:54). enableChillerLoop(ui, stash) restores the stashed sink, or else creates {setpoint, supplyT = temperatureManual}. It sets fluid {coolprop, Water} only when fluid is absent, and pump {fixedFlow, mdot = mdotManual} only when pump is absent; this leaves the derived inlet unchanged (app_state.cpp:2653). It sets source to Manual and phase to SinglePhase. disableChillerLoop moves the sink into a non-persisted stash in PlateLabUiState and keeps fluid, lines and pump. It does not restore source or phase. It prints 'Inlet left single-phase manual; Ctrl+Z restores it.' New pure secondaryLoopIssues(ui, SecondaryLoopContext{cycleSolved, graphCompiles, thermalEvaporator}) in plate_loop_config returns section-tagged issues. They come in today's order with today's strings, plus the parser invariants (ID > 0, length >= 0, bends >= 0, uaAmbient needs tAmbient). loopRunBlocker returns the first issue's text. kCoolantFreezeMarginK = 5.0 moves to coolant_table.hpp beside COOLANT_FREEZE_MARGIN, with an 'E15/M5 (NO BUMP)' note. secondary_loop.cpp uses it, and its message stays byte-identical. So PLATE_LOOP_ENGINE_VERSION stays plate-loop-0.1.0 (plate_loop.hpp:83). Under 2B's version rule, any changed warning text or loop-fixture byte would need a recorded bump sequenced after 2D's; 2F plans none. Registry (1A): plate.loop already sits in copyPlateAuthoring, the one plate registry (app_state.cpp:888). So it is saved, dirty-tracked and undoable with no new field. The sink stash is non-persisted UI state and stays out of that registry and out of 1B's snapshots. Dirty means serializeDesign() differs from the saved bytes. So disabling marks the design modified, and re-enabling from the stash can make it clean again. Undo (1B): enableChillerLoop, disableChillerLoop and each committed section field are user mutators. Each marks itself and makes exactly one undo step. Lifecycle (1A): on every document replace, 1A's afterDocumentReplaced hook resets the four new PlateLabUiState fields and drops a pending preview. Today Open and demo load reset only the transient shell state (window_app.cpp:482-516, :813). PlateLabUiState resets only on unmount or plate undo (plate_lab_view_model.cpp:125, window_app.cpp:1628). Without the hook, design A's sink stash would survive into design B. [F] headers: AppState::secondaryLoopIssues() changes app_state.hpp, an [F]-owned contract header (native/libs/app/CMakeLists.txt:10). It is listed in the one phase-2 [F] work item and covered by the phase-2 adversarial review (CLAUDE.md:207-208).

### User interface

With the chiller loop on, the card hides the source radio, refrigerant, phase, mass flow and inlet temperature/quality. It relabels pressure 'Pump discharge pressure' and prints the D-E15-11 note 'authored inlet values kept, not used'. Fluid: loopCoolantOptions() is the loop's own option list, and every row, Water included, carries an explicit spec. 'Custom…' opens the editor. With fluid absent, loopCoolantLabel shows fluidManual plus '(legacy: taken from the inlet name)'. Pump: fixed flow in L/min (volumeFlow) or g/s (mdot), or curve a0 [kPa], a1, a2, efficiency and heat to fluid. Coefficients keep the stored mass-flow form. Lines: length [m], ID [mm], bends, heat gain [W], ambient UA [W/K] and T. Chiller: setpoint, evaporator UA, or from Builder. Results: the D-E15-13 rows; a stacked ΔP bar (supply line, dPCommon, return line); and, for a curve pump, an ImDrawList plot of the curve with the operating point (the tj_chart_model precedent). With a sink, the DX Apply button is hidden. The Evaporator button shows only for UA and fromCycle sinks. Further notes: 'HEOS liquids have no freeze guard' (status:685) and 'E0 stations keep their authored hCoolant' (D-E15-14). 2F adds no CSV writer. If 1C's export covers the Loop card, the secondary rows go through csv_format with the stamp lines, as additive rows with no format bump. 2F renames one quoted label, the Builder Inspector note. Any docs/user guide quoting it is updated in the same commit, so 1D's help_docs check stays green.

### Custom editor and property preview

coolant_fluid_editor_model keeps a draft until T0, rho0, cp0, k0 and mu0 are all set, because the parser drops a partial custom fluid. It writes name 'custom' (coolant_fluid_json.hpp:60). A slope stays absent unless typed, and a loaded explicit zero stays explicit. The editor checks the fluid with buildCustomCoolantTable over [anchor, anchor + 10 K], the prep's minimum span (solver_thread.cpp:258), and prints customCoolantCeiling. The preview uses previewCoolant(props, spec, P, anchor), exported beside preparePlateLoopRun (solver_thread.hpp:204). It returns knot 0, freezeT and the COOLANT\_\* rows. Custom and library fluids are previewed on the UI thread, because their builders are CoolProp-free (coolant_table.hpp:113). CoolProp and INCOMP fluids use a coalescing submitCoolantPreview mailbox, because the worker owns PropsAPI. window_app polls it next to takePlateLoopResult (window_app.cpp:422). The preview is for display only. While a run holds the worker, it shows 'updates after the current run'. It never claims 2E's Engine Coordinator; only runs and sweep points do.

### Failure handling and web

The engine stays the authority. Run refusals come back as LOOP\_\* and COOLANT\_\* rows, and Apply refusals reuse presentPlateApplyStatus. Evaporator Apply edits the graph through updateNodeData, which plate history does not cover today (app_state.cpp:1216). With 1B, applySecondaryLoopToEvaporator (app_state.cpp:3032) is one of the three apply methods 1B marks. So the button makes exactly one undo step, and 2F adds no history code. Web: selectNativeLoopNote(loopRaw) in plateInput.ts returns a note when loopRaw.enabled === true, naming the chiller when a sink exists. ControlsPanel shows the note beside Run. Run is not blocked, because native also allows a single-plate run with a loop. The note says the web does not solve the loop and that desktop numbers differ. Save is unchanged. This follows 2A's web minimum pattern. loopRaw stays raw, and a preset still clears it (plateSlice.ts:229). A mesh replace keeps it, as native keeps plate.loop on import (app_state.cpp:1891) and the web transition spreads state (plateMeshState.ts:226).

## Design file

- **Change:** None. plate.loop.{fluid, lines, pump, sink} already have a parser, a writer and a document-preserving patcher. The panel writes only values the parser accepts.
- **Versioning:** Stays design-file v5. Older files without the keys open with the chiller loop off. A file saved by this build opens unchanged in the M4 build.
- **Web app:** loopRaw is still preserved verbatim. New: a Plate Lab note when the loop is enabled. The web still drops channels.fluid (an E15/M0 web gap, not changed here).

## Changes by file

| File | Kind | Change |
| --- | --- | --- |
| `native/libs/app/include/cryo/app/plate_loop_config.hpp` | modify | Declare LoopSection, LoopIssue, SecondaryLoopContext and secondaryLoopIssues(). |
| `native/libs/app/src/plate_loop_config.cpp` | modify | Implement secondaryLoopIssues with today's strings plus the parser invariants. |
| `native/libs/app/include/cryo/app/app_state.hpp` | modify | Declare AppState::secondaryLoopIssues() const. [F]-owned header: listed in the phase-2 [F] work item. |
| `native/libs/app/src/app_state.cpp` | modify | Build the context from cycleResult and compiledGraphForLoop; the loopRunBlocker secondary branch returns the first issue. |
| `native/libs/app/tests/secondary_loop_config_test.cpp` | modify | Pure issue rows per section. |
| `native/libs/app/tests/app_state_test.cpp` | modify | loopRunBlocker equals the first issue; reload round-trip for each parser invariant; one undo step each for the chiller toggle and Evaporator Apply (1B history). |
| `native/libs/props/include/cryo/coolant_table.hpp` | modify | Add kCoolantFreezeMarginK = 5.0 with an E15/M5 (NO BUMP) note. |
| `native/libs/coupled/src/secondary_loop.cpp` | modify | Use the shared constant (line 77); message text unchanged. |
| `native/apps/cryostudio/ui/platelab/loop_panel_model.hpp` | modify | Declare transitions, loopCoolantOptions/Label, section views, secondary results view, button view and curve samples; update the link-contract comment. |
| `native/apps/cryostudio/ui/platelab/loop_panel_model.cpp` | modify | Implement the above, with all strings and thresholds. |
| `native/apps/cryostudio/ui/platelab/coolant_fluid_editor_model.hpp` | add | Pure custom-fluid draft, verdict and ceiling. |
| `native/apps/cryostudio/ui/platelab/coolant_fluid_editor_model.cpp` | add | Calls buildCustomCoolantTable and customCoolantCeiling. |
| `native/apps/cryostudio/ui/platelab/loop_panel.cpp` | modify | Sections, hidden shadowed fields, results rows, ΔP bar, curve plot, button switch. |
| `native/apps/cryostudio/ui/platelab/plate_lab_view_model.hpp` | modify | PlateLabUiState gains evaporatorApplyStatus, chillerSinkStash, customFluidDraft and coolantPreview. |
| `native/apps/cryostudio/tests/plate_lab_view_model_test.cpp` | modify | Pin the reset of the new fields. |
| `native/apps/cryostudio/ui/platelab/plate_panel_model.cpp` | modify | Custom hint (line 424) points to the Loop card editor. |
| `native/apps/cryostudio/solver_thread.hpp` | modify | Declare previewCoolant and submitCoolantPreview/takeCoolantPreview. |
| `native/apps/cryostudio/solver_thread.cpp` | modify | Implement them; with CoolProp off, return an error preview. |
| `native/apps/cryostudio/window_app.cpp` | modify | Submit and poll the preview; wire Evaporator Apply; in 1A's afterDocumentReplaced hook, reset the new PlateLabUiState fields and drop a pending preview. |
| `native/apps/cryostudio/ui/builder/builder_view_model.cpp` | modify | The note names the Loop card button and keeps the CLI flag. |
| `native/apps/cryostudio/tests/builder_view_model_test.cpp` | modify | Update the pinned notes (lines 353, 369). |
| `native/apps/cryostudio/tests/loop_panel_model_test.cpp` | modify | Transitions, options, fixture round-trip, results and buttons. |
| `native/apps/cryostudio/tests/coolant_fluid_editor_model_test.cpp` | add | Editor verdict and spec equality (CoolProp-free). |
| `native/apps/cryostudio/tests/coolant_preview_test.cpp` | add | Preview against prep, plus replay (CoolProp-gated). |
| `native/apps/cryostudio/CMakeLists.txt` | modify | Add the editor model to the foreach list (line 111); link cryo_coolant and include libs/core/src for loop_panel_model_test (line 470); add two targets, coolant_preview modelled on e16_defaults (line 725). |
| `src/store/plateInput.ts` | modify | Add selectNativeLoopNote(loopRaw). |
| `src/store/plateInput.test.ts` | modify | Note cases. |
| `src/ui/platelab/ControlsPanel.tsx` | modify | Show the note beside Run. |
| `docs/design/e15-coolant-loop-status.md` | modify | M5 rows, deviations, walkthrough; LaTeX rule for any formula. |
| `docs/PLAN-v2.md` | modify | Dated, append-only amendment: E15 adopted, M0–M5 state, deviations. |
| `docs/PLAN-E15-kickoff.md` | modify | Status line (line 3). |
| `docs/SCOPE-STATUS.md` | modify | E15 no longer PROPOSED (line 31). |
| `README.md` | modify | Remove E15 from the proposals sentence (lines 74–75). |

## Build steps

1. **Issue extraction and shared constant** (2 days). secondaryLoopIssues in libs/app, loopRunBlocker delegation, parser invariants, kCoolantFreezeMarginK; app::(app_state|secondary_loop_config). The SHA re-dump runs after 2D has merged (needs 2D). List the app_state.hpp change in the phase-2 [F] work item.
2. **Panel model** (2 days). Transitions, loop options and label, section views, button view, strings; loop_panel_model_test incl. fixture round-trip. The one-step undo of each toggle needs 1B's markUserEdit (needs 1B).
3. **Authoring renderer** (2 days). Four sections, hidden fields, datum relabel, notes.
4. **Custom-fluid editor** (1.5 days). Editor model, UI, new ctest.
5. **Property preview** (2.5 days). previewCoolant, mailbox, window_app polling, coolant_preview ctest. Reset the new fields and drop a pending preview in afterDocumentReplaced (needs 1A).
6. **Results, plot and Apply** (2 days). Secondary rows, ΔP bar, curve plot, button switch, builder note and tests. The one-step undo of Evaporator Apply relies on 1B marking applySecondaryLoopToEvaporator (needs 1B).
7. **Web note (separate PR)** (0.5 days). plateInput.ts, ControlsPanel, vitest. Run gates:web on a machine with Node; the E15 box has none (status:15).
8. **Docs, review, walkthrough** (1.5 days). Ledger, status rows, adversarial review, recorded walkthrough. No CLAUDE.md rule is added. The PLAN-v2 amendment is dated and append-only. Any new D-E15 number comes from the kickoff numbering owner. Update any docs/user guide that quotes the changed Inspector note in the same commit. Record walkthrough values after 2D (needs 2D).

## Acceptance tests

1. **Issues equal the run gate** (unit)
    - Where: native/libs/app/tests/secondary_loop_config_test.cpp and app_state_test.cpp (app::secondary_loop_config, app::app_state)
    - How: Rows: both mdot and volumeFlow, a0 <= 0, a1 > 0, heatToFluid on fixed flow, efficiency 1.2, UA sink without Tsat, fromCycle without a cycle, ID 0, uaAmbient without tAmbient. Run each on a meshed uniform-h plate, and save then reload each parser-invariant row.
    - Passes when: loopRunBlocker() == issues.front().text for every row; each issue carries its expected section; the pre-existing blocker strings are byte-identical; no invariant row reaches a save.
2. **Chiller toggle rules** (unit)
    - Where: native/apps/cryostudio/tests/loop_panel_model_test.cpp (cryostudio::loop_panel_model)
    - How: Start from a default PlateLoopUI; enable; set supplyT 250 K; disable; enable. Repeat from a loop with an authored fluid and pump.
    - Passes when: After the first enable: sink setpoint at temperatureManual, fluid {coolprop, Water}, pump {fixedFlow, mdot 0.02}, Manual, SinglePhase. After off/on: supplyT == 250 K. An authored fluid and pump are == their originals.
3. **One undo step per toggle and Apply** (unit)
    - Where: native/libs/app/tests/app_state_test.cpp (app::app_state), with 1B's document history
    - How: On the cycle fixture: enable the chiller loop, disable it, run, then call applySecondaryLoopToEvaporator. Undo after each action.
    - Passes when: Each action adds exactly one history entry. Undo of Apply restores the Evaporator's mediumInletT and mediumFlowCapacity. The sink stash never appears in a history snapshot or in serializeDesign().
4. **Document replace resets loop UI state** (unit)
    - Where: native/apps/cryostudio/tests/plate_lab_view_model_test.cpp (cryostudio::plate_lab_view_model)
    - How: Fill the four new PlateLabUiState fields and a pending preview token; run the reset that 1A's afterDocumentReplaced hook calls.
    - Passes when: All four fields are at their defaults, and a preview completion from before the replace is dropped.
5. **Every fluid row is explicit** (unit)
    - Where: cryostudio::loop_panel_model
    - How: Select each loopCoolantOptions() row; label a loop with fluid absent and fluidManual 'R134a'.
    - Passes when: ui.fluid.has_value() for every row, Water included; the label contains 'R134a' and 'legacy'.
6. **Panel authoring reproduces the CLI fixture** (unit)
    - Where: cryostudio::loop_panel_model
    - How: Start from the fixture with the four sub-objects removed; author them through the model setters; serializeDesign().
    - Passes when: The parsed plate.loop JSON value equals the parsed fixture's plate.loop (native/tests/fixtures/plate-e15-loop-secondary-setpoint.design.json), compared as values.
7. **Custom-fluid editor** (unit)
    - Where: native/apps/cryostudio/tests/coolant_fluid_editor_model_test.cpp (new, CoolProp-free)
    - How: Enter coolant-custom-const.fluid.json values; then rhoSlope −50 at anchor 300 K and at 315 K.
    - Passes when: First case: spec == parseCoolantFluidSpec(fixture.fluid), with name 'custom'. Ceiling 320 K. At 300 K: no message. At 315 K: the text contains COOLANT_TABLE_INVALID.
8. **Preview equals the prep table** (unit)
    - Where: native/apps/cryostudio/tests/coolant_preview_test.cpp (new ctest cryostudio::coolant_preview, CRYO_BUILD_COOLPROP)
    - How: Build a 1x1 setpoint PlateLoopSpec (solver_thread_test pattern) with INCOMP MEG 0.3 at 2e5 Pa and 263.15 K; call preparePlateLoopRun and previewCoolant. Repeat at 255 K and with fraction 0.9. Then prep, preview MPG 0.4, and prep again.
    - Passes when: rho, cp, mu, k and freezeT == tables.liquid knot 0 and freezeT. At 255 K: prep refuses COOLANT_BELOW_FREEZE and the preview shows the setpoint below freezeT. At 0.9: COOLANT_FRACTION_OUT_OF_RANGE. The two prep tableHash values are equal.
9. **Results and buttons** (unit)
    - Where: cryostudio::loop_panel_model
    - How: Synthetic PlateLoopResult values for each sink kind, with and without pumpCurveDP.
    - Passes when: ΔP shares sum to 1 within 1e-12. Curve rows are present only with pumpCurveDP. Setpoint: no Apply button. UA and fromCycle: only the Evaporator button.
10. **No engine bytes move** (golden)
    - Where: ctest -R "cryostudio::(loop_panel_model|plate_panel_model|results_panel_model|plate_lab_view_model|builder_view_model|coolant_fluid_editor_model|coolant_preview|e16_defaults|save_roundtrip|determinism_guard|plate_e2e_loop.\*)|app::(app_state|loadmap|plate_loop_config|secondary_loop_config)|coupled::(secondary_loop|determinism_guard)"
    - How: Run after 2D has merged. Then run cryostudio::solver_thread alone. Re-dump the six loop fixtures with CRYO_HOST_THREADS=1, --open \<fixture> --plate-use-sample --run-plate-loop --cpu-threads 1 --dump-plate-loop-json.
    - Passes when: All pass. solver_thread times out only as recorded (status:303). The six SHAs equal the values the status record holds at merge time, after 2D re-pins them. Today's pre-2D values are bb192849, 6b895503, 5b66a929, 0e82f1f2, 43c38881 and 55ba4737 (status:293). 2F changes no \*\_ENGINE_VERSION. If 2F merges first, 2D re-dumps all six and updates the 2F status rows.
11. **Web loop note** (unit)
    - Where: src/store/plateInput.test.ts (vitest)
    - How: Pass the setpoint fixture's loop object, the same with enabled false, a loop without a sink, and undefined.
    - Passes when: Enabled with a sink: the note names the chiller loop and the desktop app. Plain loop: a loop note without the chiller. enabled false or undefined: null. designFile.test.ts loopRaw pins unchanged. The plateSlice.test.ts preset-clear pin (line 1015) is unchanged.
12. **Engineer walkthrough** (manual-gui)
    - Where: cryostudio.exe, preset dev-w64devkit-full
    - How: Run after 2D has merged. 1) Open native/tests/fixtures/plate-e15-loop-secondary-setpoint.design.json, then Plate Lab. 2) Read the sections. 3) Run loop. 4) Set the setpoint to −36 °C and read the advisory; set −40 °C and Run. 5) Press Ctrl+Z until the setpoint reads −15 °C. 6) Open plate-e15-loop-secondary-cycle.design.json, solve the cycle, Run loop, press the Evaporator Apply button, then re-solve the cycle.
    - Passes when: Step 2: MCA 28 %, freeze about 234.17 K, 30 L/min, 2 x 6 m of 19 mm, −15 °C, no refrigerant fields. Steps 3 and 6 match the values the status record holds at merge time, after 2D. Pre-2D they are: step 3 supply 258.150 K, return 258.265 K, 67.5 kPa, 33.7 W, margin 23.98 K, no warnings, no Apply button. Step 4: the advisory appears before the run, then COOLANT_BELOW_FREEZE. Step 6 (pre-2D): Inspector Medium inlet about 252.981 K; re-solved Te within 0.01 K of 251.897 K; COP about 2.537.

## Edge cases

- A loaded design with fluid, lines or pump but no sink runs as a plain loop. The card says these objects are ignored.
- A loaded fromCycle inlet source with a sink: the Chiller section shows the existing blocker; enabling sets Manual.
- A pump with both mdot and volumeFlow, or heatToFluid on fixed flow: the issue is shown, Run is blocked and the values are kept.
- A loaded loop with no pump object: the Pump section shows fixed flow at the inlet ṁ and an 'Add pump' button.
- An INCOMP pure fluid (no massFraction) shows no fraction field.
- A custom fluid with no label shows 'Custom: unnamed fluid'. A save must not add a name key (plate_document_patch.cpp:414).
- A HEOS liquid has no freezeT, so no advisory appears; the card says so.
- channels.fluid differs from the loop fluid: the loop fluid wins.
- After an edit the result is stale, or the closure did not converge: Apply is refused with the existing strings.
- A preview is requested while a long curve run holds the worker: the card shows a pending note, never stale numbers.
- fromCycle preview: labelled as being at the solved cycle Te, which is not the run anchor.
- A design is opened while the chiller loop is stashed off: the stash is dropped, and the new design shows only its own sink.

## Risks

| Risk | Mitigation |
| --- | --- |
| Panel validation drifts from the run gate. | One function feeds both, and the blocker returns its first entry. |
| A chiller loop is applied into the DX node and gives a wrong Te. | The DX button is hidden when a sink exists. |
| The preview disturbs the worker's cached CoolProp state. | A replay check pins the tableHash across a preview. |
| Spec 2D keeps the secondary lines on singlePhaseDP (secondary_lines.hpp:106), but its single-phase march moves the plate ΔP dPCommon (singlePhase/couple.cpp:245-259). That moves pumpDP (secondary_loop.cpp:524), the walkthrough numbers and the six loop SHAs. | Build 2D before 2F. Read the SHAs and walkthrough values from the status record at merge time. If 2F merges first, 2D re-dumps all six and updates the 2F status rows. The model tests use synthetic results. |
| The web change breaks the E15 'src untouched' rule. | Ship it as a separate PR with a recorded deviation. |

## Out of scope

- Pump, chiller or line parts in the Builder graph (D-E15-1).
- A system-curve plot over flow (needs a sweep; 2E).
- Pump curve fit from datasheet points.
- Web execution of any loop; web preservation of channels.fluid.
- Multiple ports per plate (CP-08; 2B).
- Coupled iteration for DX channel plates (HVJ-05).
- Builder undo machinery for Apply (1B provides it; 2F relies on it).
- Recording loop runs in run history and sweeping the pump flow (2E; phase-3 follow-up).

## Open questions

1. Does the owner accept the web note as a recorded deviation from the E15 'src untouched' non-goal? Recommended: accept it and ship it as a separate PR.
2. Is coefficient-only pump-curve entry acceptable for M5, or must a datasheet point fit ship with it? Recommended: coefficient-only for now.
3. Do pump and chiller Builder parts stay deferred despite SYS-09? Recommended: they stay deferred.
4. Should 2E record loop-of-plates runs and sweep the pump flow in phase 2? Recommended: a phase-3 follow-up, unless gate 2 uses the loop.

## Shared with other specs

- native/apps/cryostudio/window_app.cpp (1A, 1B, 1C)
- 1A's afterDocumentReplaced hook: resets the new PlateLabUiState fields (1A)
- solver_thread.hpp/.cpp mailboxes; the preview never claims 2E's Engine Coordinator (2E)
- PlateLabState and the beginPlateEdit/commitPlateEdit history; copyPlateAuthoring registry (1A, 1B)
- updateNodeData Builder edits; applySecondaryLoopToEvaporator marked by 1B (1B)
- app_state.hpp in the phase-2 [F] work item (1B, 2A, 2B, 2D)
- loop_panel.cpp results and loop_panel_model (1C export via csv_format, 2E history)
- dPCommon from singlePhase/couple.cpp, pumpDP and the six loop SHAs (2D)
- PLATE_LOOP_ENGINE_VERSION and the version sequencing (2B, 2D)
- resolveChannelPorts and the plate-local port frame (2B)
- src/ui/platelab/ControlsPanel.tsx and plateInput.ts; the loopRaw web minimum pattern (2A)
- docs/design/e15-coolant-loop-status.md, PLAN-v2 and the docs/user guides (1A ledger, 1D help_docs)

## Not verified

These points could not be confirmed without building or running the app.

- Nothing was built or run; ImGui layout at narrow widths is unchecked.
- Whether the MCA 28 % table builds at −36 °C (CoolProp Tmin) is unknown.
- Whether the GUI loads the sample plate for these fixtures without the CLI's --plate-use-sample.
- Whether preparePlateLoopRun accepts the minimal 1x1 spec the preview test builds.
- Which existing tests pin loopRunBlocker strings (not enumerated).
- Preview latency on the worker.
- Merge state of the M0–M4 PRs: only the code at 195252e was checked.
- resolveChannelPorts, the Engine Coordinator, the lifecycle hooks, csv_format, docs/user and help_docs are planned by other specs and absent at 195252e. Their names come from the cross-spec critic.
