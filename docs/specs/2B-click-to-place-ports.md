# 2B · Click-to-place ports

The native Plate Lab gets "Place inlet" and "Place outlet" tools and typed port fields, checked by the engine's own port logic in both Uniform and Adaptive mode. It also fixes a frame bug that misplaces ports on centred, rotated or offset imports in Uniform solves, so the modelled fitting is the real one.

**Size:** L, 10 to 14.5 engineer-days. **Depends on:** 1A, 1B.

Basis for the estimate: Pick, preview and engine port checks exist, but the work adds a two-engine frame fix with three version bumps and a stamp alias, a datum carry, a CAD probe, an Adaptive verdict, a generator lock and UI wiring.

## What the user gets

- With channels on, the 3-D view shows "Place inlet" and "Place outlet". A click on a plate face makes a box port reaching the cavity below, drawn at once (inlet blue, outlet orange).
- A click that finds no cavity, goes through the plate, hits a source body, the IHS slab, a tilted face or the other port writes nothing and shows a one-line reason.
- The Channels card shows editable min/max x, y, z in mm per port and a status line: "N channel(s) fed" or the engine's warning text (Uniform), or the Prepare / check Adaptive verdict (Adaptive).
- Ctrl+Z undoes a pick or a typed edit as one step. Tagging or hiding a component leaves ports where they are in the world.
- A Uniform solve of a centred or rotated import with auto-proposed ports feeds the channel instead of falling back with CHANNEL_PORT_UNMATCHED.
- While a 2A generator drives the plate, every port tool and field is disabled with the tooltip "Detach the generator to edit ports".

## How it works today

| Behaviour | Code |
| --- | --- |
| The only port controls are Auto-propose and Clear. Auto-propose writes two full-cross-section bands, each 6% of the longest horizontal extent, at its two ends. | [controls_panel.cpp:334](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L334), [plate_geometry.cpp:113](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/plate_geometry.cpp#L113), [proposePorts.ts:12](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/domain/plate/proposePorts.ts#L12), [ChannelsCard.tsx:394](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/ChannelsCard.tsx#L394) |
| Auto-propose and Clear are gated only by canAutoPropose and canClearPorts from channelsCardPresentation, which takes wettedMode, channels, hasMesh and hasCycle. No generator or lock input exists, and no plate.generator field exists. Its one app call site is controls_panel.cpp:92; makePlateViewportGeometry builds the viewport geometry at window_app.cpp:714. | [controls_panel.cpp:333](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L333), [controls_panel.cpp:349](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L349), [plate_panel_model.hpp:231](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.hpp#L231), [plate_panel_model.hpp:236](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.hpp#L236), [plate_panel_model.cpp:526](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L526), [controls_panel.cpp:92](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L92), [window_app.cpp:714](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L714) |
| ChannelFlowSpec holds exactly one inlet and one outlet (box or sphere), plate-local metres. Ports enter from presets, auto-propose, file load, undo restore, the panel snapshot and the headless lowerDesign path. | [types.hpp:952](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L952), [types.hpp:1069](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L1069), [design_file.cpp:533](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/src/design_file.cpp#L533), [app_state.cpp:160](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L160), [designFile.ts:259](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/designFile.ts#L259), [app_state.cpp:1724](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1724), [app_state.cpp:2015](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2015), [plate_panel_model.cpp:522](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L522), [design_lower.cpp:392](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/design_lower.cpp#L392) |
| Ports already live in plate.channels, which copyPlateAuthoring copies into undo snapshots and the plate authoring key. They are persisted and undoable today with no extra field. | [app_state.cpp:873](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L873), [app_state.cpp:882](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L882), [app_state.cpp:902](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L902) |
| Voxel path: port voids seal the outside flood fill, mouths join adjacent components, and CHANNEL_PORT_LEAK or CHANNEL_PORT_UNMATCHED is critical, so the couple returns to the uniform-h solve. The march bins each channel by geodesic distance from its inlet mouths. | [label.cpp:76](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/label.cpp#L76), [label.cpp:310](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/label.cpp#L310), [label.cpp:415](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/label.cpp#L415), [couple.cpp:135](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/couple.cpp#L135), [couple.cpp:199](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/couple.cpp#L199) |
| Frame bug (not in the audit). Writers store ports relative to the plate bbox minimum, but the voxel path tests them against grid.origin, the raw mesh minimum. Centring makes x/y minimum negative and load-face rotation negates axes, so only meshes starting at (0,0,0) agree. The web engine is the same; Adaptive subtracts the minimum and is correct. | [plate_geometry.cpp:110](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/plate_geometry.cpp#L110), [label.cpp:50](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/label.cpp#L50), [voxelize.cpp:414](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/voxelize.cpp#L414), [app_state.cpp:2080](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2080), [app_state.cpp:1026](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1026), [stl.cpp:353](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/stl.cpp#L353), [label.ts:58](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/plate/channels/label.ts#L58), [adaptive_channels.cpp:51](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L51) |
| Native single-phase results are stamped from E7_SP_ENGINE_VERSION_NATIVE, a second literal in singlePhase/couple.hpp. The app test compares the stamp with types.hpp's E7_SP_ENGINE_VERSION, so bumping only types.hpp breaks it. E7_SC is stamped from types.hpp directly. Native E1 is stamped only from channels/couple.hpp; types.hpp's TS_E1_ENGINE_VERSION is an unstamped web mirror. | [couple.hpp:32](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/channels/singlePhase/couple.hpp#L32), [couple.cpp:616](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/couple.cpp#L616), [types.hpp:62](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L62), [solver_thread_test.cpp:344](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/tests/solver_thread_test.cpp#L344), [couple.cpp:679](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/supercritical/couple.cpp#L679), [couple.hpp:34](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/channels/couple.hpp#L34), [couple.cpp:652](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/couple.cpp#L652), [types.hpp:53](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L53), [version.ts:12](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/plate/channels/singlePhase/version.ts#L12) |
| New GUI designs and presets use Adaptive. Adaptive builds no placement preview grid, and a bad port refuses the solve with no uniform-h substitution. Prepare / check Adaptive does not check channel ports today. | [app_state.cpp:1086](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1086), [geometry_panel.cpp:139](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/geometry_panel.cpp#L139), [plate_viewport.cpp:1237](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L1237), [adaptive_channels.cpp:275](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L275), [adaptive_channels.cpp:667](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L667), [solver_thread.cpp:53](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/solver_thread.cpp#L53) |
| E14, the 3-D load and region placement work, gives a CAD ray pick with face direction, a PlacementTool radio set, click refusals and placementCommit dispatched through PlateViewportDeps. Radios need placeLoad or placeRegion; the IHS slab is a Plate owner named "IHS slab". | [pick3d_model.hpp:45](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/pick3d_model.hpp#L45), [region_editor_model.hpp:24](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/region_editor_model.hpp#L24), [region_editor_model.cpp:74](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/region_editor_model.cpp#L74), [plate_viewport.cpp:893](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L893), [plate_viewport.cpp:1421](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L1421), [pick3d_model.cpp:109](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/pick3d_model.cpp#L109) |
| Tagging or hiding a component moves the plate bbox; side-face loads are carried with it, ports are not. | [loadmap.cpp:855](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/loadmap.cpp#L855), [loadmap.cpp:887](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/loadmap.cpp#L887), [app_state.cpp:2068](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2068), [design_lower.cpp:172](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/design_lower.cpp#L172) |
| Ports show only as text. Load and region quads are drawn by projecting world points onto the image draw list. Authored edits that bump plateInputRevision become one undo step per gesture. | [controls_panel.cpp:327](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L327), [plate_viewport.cpp:1349](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L1349), [app_state.hpp:640](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/app_state.hpp#L640), [window_app.cpp:1800](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1800) |

## Design

### Coordinate frame (ships first)

Ports stay plate-local, as types.hpp:952, proposePorts and the adaptive path already assume. Add cryo::plate::resolveChannelPorts(grid, inlet, outlet, meshMin, addedLayers, plateTopLayer) to channels/label.hpp/.cpp. It shifts a box's min/max or a sphere's centre by meshMin, then runs classifyVoidsSealed, labelComponents and resolvePorts, and returns all three results. The three native couple.cpp files replace their own trio with it, using meshBounds(args.input.mesh).min; the web mirrors it in label.ts and its three couple.ts files. One shared function, not a shift in simulate.cpp, because the UI check must run identical code.

### Engine versions (2B owns this rule)

Each stamped version string has one definition. 2B makes E7_SP_ENGINE_VERSION_NATIVE (singlePhase/couple.hpp:32) an alias of cryo::E7_SP_ENGINE_VERSION before bumping, so the bump reaches the stamp at singlePhase/couple.cpp:616. E7_SC already stamps from types.hpp (supercritical/couple.cpp:679). Native E1 stamps only from channels/couple.hpp:34; TS_E1_ENGINE_VERSION (types.hpp:53) is an unstamped web mirror and is bumped to stay true. Bumps are sequenced. 2B moves E1, E7_SP and E7_SC on both engines and regenerates; proposed values are e1-0.3.0, e7-sp-0.3.0 and e7-sc-0.2.0. 2D, the coolant pressure-drop spec, then moves only native single-phase; the web stays at the 2B value. Any warning text or byte change on a byte-gated fixture takes a recorded bump (CLAUDE.md:137-140, :165-167). 2B adds no provenance field, so 1C's engineStamp and 2E's run records see the change through engineVersion.

### Data model and datum

No new type or file key; exactly one inlet and one outlet. Multiple ports are out of scope: ChannelFlowSpec, resolvePorts and the adaptive check (adaptive_channels.cpp:275) each take one region per end, and splitting flow between inlets needs the CP-08 header model. One box may already span several mouths (label.ts:15). Port authority rule: ports are plate-local, every solver path goes through resolveChannelPorts, and there is one inlet and one outlet. Any per-port K that 2D adds attaches to these ChannelFlowSpec regions, not to a new port list. Add carryPortsWithDatum(AppState&, nextBodies, nextHidden) beside carrySideLoadsWithDatum, with the same arguments. It is called beside it at loadmap.cpp:887 and app_state.cpp:2068, before the store changes. Without a live import there is no datum change, so it does nothing. It shifts ports by the plate-bbox-minimum change on all three axes. Centre toggling is a rigid shift and needs nothing. A load-face change rotates the plate, so setMeshImport clears both ports and sets geometryImportNotice; Ctrl+Z restores them.

### Carry trigger table (2B owns this rule)

All carry functions live in loadmap.hpp/.cpp and plate_geometry, under one trigger table comment in loadmap.hpp. Datum shift from tagging or hiding a component: carryPortsWithDatum and carrySideLoadsWithDatum (loadmap.cpp:855). Generator resize: 2A's carryFootprintByCentre, anchored at the plate centre for top and bottom faces. Load-face rotation: ports are cleared with a notice. Centre toggle: nothing moves. No carry function moves an item a second time. 2B ships carryPortsWithDatum with no generator check, because plate.generator does not exist when 2B merges. 2A adds that guard inside carryPortsWithDatum in its own PR, because 2A re-derives the ports.

### Document state and undo

2B adds no persisted field. Ports already sit in plate.channels, which copyPlateAuthoring copies (app_state.cpp:882) and plateSectionToOjson writes, so 1A's registry and 1B's snapshots already cover them. The PortCheck cache is UI state and stays out of both. The placePort lambda and withPortField are user mutators and mark themselves through 1B's markUserEdit. carryPortsWithDatum, the load-face clear and the check refresh are derived writers and never mark. One pick or one committed typed field makes exactly one undo step.

### Picking

Add PlacementTool::Inlet and ::Outlet. authoringAvailable also accepts deps.placePort; the radios show when channels are on and wettedMode is InternalChannels. Port tools hide the W field and reuse the shared 5 mm footprint. On release, portCommit calls app::portBoxFromFacePick(plate.mesh, bounds, face, point, w, h) in plate_geometry.cpp. It probes inward along the face normal from the face's bbox plane through the footprint centre. Crossings closer than 1e-7 m merge, and parity gives the first void interval [a, b]. The box spans the clamped footprint and runs from the face plane to depth a + min((b−a)/2, min(w,h)/2). This covers closed lids and open bores alike, and a click down a bore still anchors at the mouth. A CAD probe beats voxel auto-depth: Adaptive has no preview grid, and no UI voxel pass runs.

### Refusals

portClickRefusal (port_placement_model) refuses: a tilted face; a SourceBody owner; hit.surface == plan.ihsSurface; no void under the point; a void reaching the opposite face; a box intersecting the other port. The -z face is allowed. Exterior air is not refused at pick time: an open-bore cavity stays exterior until both ports seal it (label.cpp:60), so the leak verdict comes from the check.

### Generator lock (shared with 2A)

While a generator is active, 2A, the parametric cold-plate generator, is the only port writer. 2B owns the gating code and both flags. It adds a generatorActive argument, defaulted false, to channelsCardPresentation (plate_panel_model.hpp:236) and echoes it in ChannelsCardPresentation. When true, canAutoPropose, canClearPorts and a new canEditPorts are false. PlateViewportGeometry gains channelsAuthorable, which makePlateViewportGeometry (window_app.cpp:714) sets false when generatorActive is true. So Auto-propose, Clear, Place inlet/outlet and the typed fields are all disabled. Each disabled writer shows the tooltip "Detach the generator to edit ports", which points to 2A's Detach. Port tools return after a Detach. 2A owns only the value: generatorActive = plate.generator.has_value(). 2A passes it at controls_panel.cpp:92 and in makePlateViewportGeometry. Until 2A lands, both sites pass false, so the lock is in place but dormant.

### Validation

Uniform: checkPorts runs resolveChannelPorts on the PlacementPreview grid. It passes addedLayers and plateTopLayer only when bodies are placed, mirroring simulate.cpp:301, so an IHS slab gets zero layers as in the solve. It is cached on (preview grid, inlet, outlet, wettedMode, enabled, method), not plateInputRevision. The check never claims the Engine Coordinator; if it moves off the UI thread, it uses a preparation mailbox as 2E specifies. Adaptive: preparePlateReport calls prepareAdaptiveChannels after a successful prepareAdaptivePlate (after solver_thread.cpp:72-78). 2C's diagnostics arrive earlier through preparationDiagnostics; 2B appends only its port verdict. A refusal adds a Critical diagnostic with the refusal text and the code solveAdaptiveChannels uses, and fails the report. Run stays enabled: Uniform falls back with critical warnings; Adaptive refuses with an E16 code.

### Fields and drawing

The Channels card replaces each readout with NumberFields (box min/max x, y, z; sphere centre and radius) through withPortField into intent.ports. It rejects max ≤ min, which the adaptive path also refuses. The status line shows the cached verdict, plus placementPreviewNote when the preview is coarsened. The viewport draws a 12-edge wireframe per port, offset by geometry.bounds min, following the load-quad overlay at plate_viewport.cpp:1349.

### Headers, ledger and guides

types.hpp is [F]-owned, and native/libs/app/CMakeLists.txt:10 applies the same rule to app_state.hpp. 2B's only [F] header change is the types.hpp bump. It goes in the single phase-2 [F] work item with 2A, 2D, 2E and 2F, and the phase-2 adversarial review covers it (CLAUDE.md:207-208). The two rules 2B owns join 1A's combined CLAUDE.md rule block, mirrored byte for byte in AGENTS.md (CLAUDE.md:12). PLAN-v2 amendments are dated and append-only. 2B renames no quoted label. If 1D's docs/user guides exist when 2B lands, the same commit adds "Place inlet" and "Place outlet" to section 3 of docs/user/getting-started.md, inside its 900-word limit.

## Design file

- **Change:** None. Ports remain PortBox/PortSphere in plate channels.inlet and channels.outlet, written by portRegionToOjson and read by sanitizePortRegion in both apps.
- **Versioning:** Design version stays v5; older files load unchanged. Meaning change: Uniform and headless --run-plate solves now read ports relative to the plate bbox minimum, so designs with a non-zero mesh minimum solve differently. The frame-fix commit first makes the native single-phase stamp an alias of types.hpp. It then bumps E1_ENGINE_VERSION (native couple.hpp, web couple.ts, TS_E1 mirror), E7_SP and E7_SC on both engines, and regenerates whatever moves. 2D later moves only native single-phase; the web E7_SP stays at the 2B value. Record each bump in RELEASE-NOTES and a PLAN-v2 amendment. Older runs show as engine-updated through 1C's engineStamp and 2E's run history.
- **Web app:** Same keys, no store change. The web engine (Uniform only, plateInput.ts:295) gets resolveChannelPorts, so it solves a native port in the same place. Exception: native strips component-tagged source bodies from the plate mesh and the web does not, so the minimum can differ; the web Channels card warns when both ports are set and sourceBodiesRaw holds a component-tagged body. No web picking. This follows 2A's web minimum pattern: 2B adds no native-only block, and the web never solves a differently placed port without saying so.

## Changes by file

| File | Kind | Change |
| --- | --- | --- |
| `native/libs/plate/include/cryo/plate/channels/label.hpp` | modify | Declare resolveChannelPorts and its result struct. |
| `native/libs/plate/src/channels/label.cpp` | modify | Implement resolveChannelPorts (frame shift, classify, label, resolve). |
| `native/libs/plate/src/channels/couple.cpp` | modify | Replace the trio at :127-141 with resolveChannelPorts. |
| `native/libs/plate/src/channels/singlePhase/couple.cpp` | modify | Same at :117-130. |
| `native/libs/plate/src/channels/supercritical/couple.cpp` | modify | Same at :127-140. |
| `native/libs/plate/include/cryo/plate/channels/couple.hpp` | modify | Bump E1_ENGINE_VERSION. |
| `native/libs/plate/include/cryo/plate/channels/singlePhase/couple.hpp` | modify | E7_SP_ENGINE_VERSION_NATIVE (:32) becomes an alias of cryo::E7_SP_ENGINE_VERSION; no literal of its own. |
| `native/libs/core/include/cryo/types.hpp` | modify | Bump TS_E1_ENGINE_VERSION, E7_SP_ENGINE_VERSION, E7_SC_ENGINE_VERSION. Listed in the phase-2 [F] work item. |
| `native/libs/plate/tests/label_test.cpp` | modify | Offset-grid port resolution case. |
| `native/libs/plate/tests/singlephase_unit_test.cpp` | modify | Translation-invariance solve case. |
| `native/libs/app/include/cryo/app/plate_geometry.hpp` | modify | Declare portBoxFromFacePick and PortPickResult. |
| `native/libs/app/src/plate_geometry.cpp` | modify | Implement the inward probe and box sizing. |
| `native/libs/app/tests/plate_geometry_test.cpp` | modify | Probe cases on the waterblock mesh. |
| `native/libs/app/CMakeLists.txt` | modify | Link app_plate_geometry_test to cryo_plate (generateWaterblockMesh). |
| `native/libs/app/include/cryo/app/loadmap.hpp` | modify | Declare carryPortsWithDatum(AppState&, nextBodies, nextHidden), the same arguments as carrySideLoadsWithDatum; add the carry trigger table comment. |
| `native/libs/app/src/loadmap.cpp` | modify | Implement it; call it in storeSourceBodies (:887). No generator check here: 2A adds that guard in its own PR. |
| `native/libs/app/src/app_state.cpp` | modify | setMeshImport: carry ports on hide/show; clear ports with notice on load-face change. |
| `native/libs/app/tests/app_state_test.cpp` | modify | Centred-import, datum-carry and load-face cases. |
| `native/apps/cryostudio/solver_thread.cpp` | modify | preparePlateReport runs prepareAdaptiveChannels when channels are set, after a successful prepare. |
| `native/apps/cryostudio/tests/solver_thread_test.cpp` | modify | Adaptive port verdict cases. |
| `native/apps/cryostudio/ui/platelab/port_placement_model.hpp` | add | PortEnd, portClickRefusal, portCommit, PortCheck cache, checkPorts, status text. |
| `native/apps/cryostudio/ui/platelab/port_placement_model.cpp` | add | Implementation; no clock or randomness (determinism_guard scans this folder). |
| `native/apps/cryostudio/tests/port_placement_model_test.cpp` | add | ctest cryostudio::port_placement_model. |
| `native/apps/cryostudio/CMakeLists.txt` | modify | Add the model to sources (:112 list) and register the test, LABELS cpu;app. |
| `native/apps/cryostudio/ui/platelab/region_editor_model.hpp` | modify | PlacementTool::Inlet, ::Outlet. |
| `native/apps/cryostudio/ui/platelab/region_editor_model.cpp` | modify | placementToolHint text for port tools. |
| `native/apps/cryostudio/ui/platelab/plate_viewport.hpp` | modify | PlateViewportDeps::placePort. |
| `native/apps/cryostudio/ui/platelab/plate_viewport_model.hpp` | modify | PlateViewportGeometry gains inlet, outlet, channelsAuthorable (false while generatorActive is true; 2B owns the flag). |
| `native/apps/cryostudio/ui/platelab/plate_viewport.cpp` | modify | authoringAvailable, radios, hidden W field, release dispatch, wireframe overlay. |
| `native/apps/cryostudio/window_app.cpp` | modify | placePort lambda beside placeLoad (:627), marked through 1B's markUserEdit; geometry ports (:728); channelsAuthorable in makePlateViewportGeometry (:714) from a generatorActive value fixed at false until 2A passes it; port-check refresh (:1485). |
| `native/apps/cryostudio/ui/platelab/plate_lab_view_model.hpp` | modify | PlateLabUiState holds the PortCheck cache. |
| `native/apps/cryostudio/ui/platelab/controls_panel.cpp` | modify | Port NumberFields and status line (:323-359); gate every port writer on the presentation and show the generator tooltip. The call at :92 keeps the default generatorActive; 2A passes the value. |
| `native/apps/cryostudio/ui/platelab/plate_panel_model.hpp` | modify | Declare withPortField; channelsCardPresentation gains a defaulted generatorActive argument; ChannelsCardPresentation gains generatorActive and canEditPorts. |
| `native/apps/cryostudio/ui/platelab/plate_panel_model.cpp` | modify | Implement withPortField and the generator lock in channelsCardPresentation (:526). |
| `native/apps/cryostudio/tests/plate_panel_model_test.cpp` | modify | Typed-field cases and generator-lock cases. |
| `src/engine/plate/channels/label.ts` | modify | resolveChannelPorts mirror. |
| `src/engine/plate/channels/couple.ts` | modify | Use it (:193-196); bump E1_ENGINE_VERSION (:96). |
| `src/engine/plate/channels/singlePhase/couple.ts` | modify | Use it (:156-159). |
| `src/engine/plate/channels/supercritical/couple.ts` | modify | Use it (:187-190). |
| `src/engine/plate/channels/singlePhase/version.ts` | modify | Bump E7_SP_ENGINE_VERSION. |
| `src/engine/plate/channels/supercritical/version.ts` | modify | Bump E7_SC_ENGINE_VERSION. |
| `src/engine/plate/channels/label.test.ts` | modify | Offset-grid case. |
| `src/ui/platelab/platePanelModel.ts` | modify | showSourceBodyPortFrameWarning flag. |
| `src/ui/platelab/ChannelsCard.tsx` | modify | Render that warning. |
| `src/ui/platelab/platePanelModel.test.ts` | modify | Flag cases. |
| `docs/RELEASE-NOTES.md` | modify | Port tools, frame fix, headless result change, each version bump. |
| `docs/PLAN-v2.md` | modify | Dated amendment: frame decision and version bumps. |
| `CLAUDE.md` | modify | In 1A's combined rule block: ports are plate-local through resolveChannelPorts; native stamp literals alias types.hpp. |
| `AGENTS.md` | modify | Byte-identical mirror of the CLAUDE.md change, same commit. |

## Build steps

1. **Port frame fix, both engines** (2.5-3.5 days). Alias E7_SP_ENGINE_VERSION_NATIVE to types.hpp, then resolveChannelPorts, six couple call sites, version bumps, label/singlephase/label.test cases, centred-import app_state case. Run the native ctest battery and npm run gates:web; regenerate goldens that move. Lands before 2D touches singlePhase/couple.cpp. Needs neither 1A nor 1B. Shippable alone.
2. **Ports follow the plate** (1-1.5 days). carryPortsWithDatum at both datum sites, the trigger table comment and the load-face clear, with app_state cases. No generator guard; 2A adds it inside carryPortsWithDatum in its own PR. Needs neither 1A nor 1B.
3. **Probe and box sizing** (1.5-2 days). portBoxFromFacePick with app::plate_geometry cases. Needs neither 1A nor 1B.
4. **Viewport tools and overlay** (2-3 days). PlacementTool values, portClickRefusal, portCommit, radios, placePort wiring, wireframe; port_placement_model refusal cases. Needs 1B's markUserEdit so one pick is one undo step.
5. **Checks and Channels card** (2.5-3.5 days). Uniform PortCheck cache, Adaptive prepare verdict, NumberFields, status line, generatorActive lock on every port writer and channelsAuthorable; solver_thread and plate_panel_model cases. Call sites pass false until 2A supplies plate.generator.has_value(). Needs 1B for typed-field undo. Must merge before 2A's Channels-card UI step.
6. **Web warning, docs, manual pass** (0.5-1 days). platePanelModel flag and card text, release note, PLAN-v2 amendment, CLAUDE.md and AGENTS.md lines, [F] work item entry, manual GUI script. Needs 1A's combined rule block; manual step 9 uses 1A's Save.

## Acceptance tests

1. **Ports resolve on an offset grid** (unit)
    - Where: native/libs/plate/tests/label_test.cpp (ctest plate::label)
    - How: Build a 32×16×8 grid directly with dx = 2^-10 m, one enclosed channel, origin (64dx, 64dx, 16dx). Author plate-local end-wall boxes and call resolveChannelPorts with meshMin = origin, then with meshMin = 0.
    - Passes when: With meshMin = origin: fedChannelIds == {0}, no Critical warning, mouth counts equal the origin-(0,0,0) run. With meshMin = 0: CHANNEL_PORT_UNMATCHED appears.
2. **Solve invariant to translation** (unit)
    - Where: native/libs/plate/tests/singlephase_unit_test.cpp (ctest plate::singlephase_unit)
    - How: generateWaterblockMesh with dimensions that are multiples of 2^-10 m, solved at the origin and translated by (2^-4, 2^-5, 2^-6) m with identical plate-local ports.
    - Passes when: Tmax and total ΔP differ by under 1e-9 relative; neither run has CHANNEL_PORT\_\* or CHANNEL_NONE_FED.
3. **Single-phase stamp has one definition** (unit)
    - Where: native/apps/cryostudio/tests/solver_thread_test.cpp:343-345 (ctest cryostudio::solver_thread), existing check
    - How: After the alias and the bump of cryo::E7_SP_ENGINE_VERSION in types.hpp only, run the existing app-path waterblock check.
    - Passes when: The stamp equals the bumped types.hpp value. Without the alias this check fails.
4. **Web mirror and goldens** (golden)
    - Where: src/engine/plate/channels/label.test.ts; npm run gates:web
    - How: Same offset-grid case in vitest, then goldens:check after the bumped regeneration.
    - Passes when: The vitest case passes and goldens:check reports zero byte differences.
5. **Probe builds the expected box** (unit)
    - Where: native/libs/app/tests/plate_geometry_test.cpp (ctest app::plate_geometry)
    - How: Waterblock mesh (60×20×8 mm, channel x 2-58, y 7.5-12.5, z 2-6 mm), 5 mm footprint. Picks: +z at (5, 10); -x at (y 10, z 4); +z at y = 1; -z at (5, 10); a mesh with a through slot.
    - Passes when: +z box x 2.5-7.5, y 7.5-12.5, z 4-8 mm (±1e-9 m); -x box x 0-4.5 mm; y = 1 refused "no cavity"; -z box z 0-4 mm; slot refused "through the plate".
6. **Centred import, datum carry, load face** (unit)
    - Where: native/libs/app/tests/app_state_test.cpp (ctest app::app_state)
    - How: (a) Import the waterblock with meshImport.center = true, auto-propose, resolveChannelPorts on voxelize(plateInput()->mesh, 0.5 mm). (b) Import plate plus a die below it, set a port, tag the die. (c) Change loadFace, then undoPlateEdit.
    - Passes when: (a) fedChannelIds == {0}. (b) port + plate bbox min is unchanged to 1e-12 m. (c) Ports are cleared with geometryImportNotice set; undo restores them.
7. **Refusals and Uniform check** (unit)
    - Where: native/apps/cryostudio/tests/port_placement_model_test.cpp (ctest cryostudio::port_placement_model)
    - How: portClickRefusal with a SourceBody owner, the IHS surface index and a box overlapping the other port. checkPorts on the waterblock preview with preset ports, with the inlet moved to y 0-2 mm, and with an IHS slab preview.
    - Passes when: Each refusal is non-null. Preset ports read "1 channel fed"; the moved inlet shows the label.cpp:417 text byte-equal; the IHS result equals resolveChannelPorts with zero layers.
8. **Adaptive prepare verdict** (unit)
    - Where: native/apps/cryostudio/tests/solver_thread_test.cpp (ctest cryostudio::solver_thread)
    - How: preparePlateReport on the Adaptive waterblock with preset ports, then with the inlet moved to y 0-2 mm.
    - Passes when: Preset: Completed, no channel diagnostic. Moved: Failed, one Critical diagnostic whose message equals adaptive_channels.cpp:275.
9. **Typed field reducer** (unit)
    - Where: native/apps/cryostudio/tests/plate_panel_model_test.cpp (ctest cryostudio::plate_panel_model)
    - How: withPortField sets inlet x max = 7 mm, then x max = 2 mm on a box with x min 3 mm.
    - Passes when: First stores 7.0/1000.0 exactly; second leaves the region unchanged and flags the field.
10. **Generator lock** (unit)
    - Where: native/apps/cryostudio/tests/plate_panel_model_test.cpp (ctest cryostudio::plate_panel_model)
    - How: channelsCardPresentation for InternalChannels with a mesh and both ports set, first with the default argument, then with generatorActive = true.
    - Passes when: Default: every existing field equals today's output and canEditPorts is true. Active: canAutoPropose, canClearPorts and canEditPorts are false.
11. **Web frame warning** (unit)
    - Where: src/ui/platelab/platePanelModel.test.ts
    - How: Presentation with both ports set and sourceBodiesRaw holding a body with component 0; then with no component.
    - Passes when: Flag true, then false.
12. **Manual GUI script (under 10 min)** (manual-gui)
    - Where: cryostudio.exe, Plate Lab
    - How: 1) Load the Waterblock design preset (Adaptive). 2) Clear. 3) Place inlet: click the top face near x 5, y 10 mm. 4) Place outlet: click the top near y 1 mm. 5) Place outlet near x 55, y 10 mm. 6) Ctrl+Z, then Ctrl+Y. 7) Prepare / check Adaptive, then Run. 8) Select Uniform/manual, Run. 9) Save, reopen.
    - Passes when: 3: blue box drawn. 4: refusal shown, nothing drawn. 6: outlet box disappears, then returns. 7: report Completed with no channel diagnostic; run gives no E16 refusal. 8: status reads "1 channel fed"; run has no CHANNEL_PORT\_\* warning and shows Total ΔP. 9: both boxes reappear in place.

## Edge cases

- Click straight down a bore: the probe starts at the bbox plane, so the box anchors at the mouth.
- Counterbore wider than the footprint: the check shows CHANNEL_PORT_LEAK; a drag widens the footprint.
- Footprint overhangs the plate: clamped to the bbox.
- Mesh replaced: ports keep coordinates and the status re-checks.
- Centre-on-origin toggled: plate-local ports need no change.
- Preview coarsened by caps: status adds placementPreviewNote.
- U-flow in Adaptive: mouths must separate along one axis (adaptive_channels.cpp:285); the prepare verdict says so.
- Sphere ports from old files: drawn and editable; a pick replaces them with a box.
- Flooded, bath, loop-station views or channels off: port tools hidden.
- Generator active: every port tool and field is disabled with the Detach tooltip; the guard 2A adds inside carryPortsWithDatum skips the carry, and 2A re-derives ports.

## Risks

| Risk | Mitigation |
| --- | --- |
| The frame fix moves results of existing Uniform and headless designs with a non-zero mesh minimum. | Those ports were misplaced. Bump E1, E7-SP and E7-SC on both engines, regenerate, and record it in RELEASE-NOTES and PLAN-v2. |
| A bump of types.hpp alone does not reach native single-phase results, which stamp from couple.hpp:32. | Alias first; the existing solver_thread check at :344 then fails if the two drift. |
| 2A lands after 2B and a generator edit overwrites a picked port. | 2B gates every port writer on one generatorActive flag; 2A only sets its value. The generator-lock test pins it. |
| A probe through a shared triangle edge double-counts a crossing. | Merge crossings within 1e-7 m; odd parity at the far face refuses with "geometry unreadable here". |
| The Uniform check stalls the UI on a large preview. | Cache on inputs it reads; if over 50 ms on the largest preview, move it to the SolverThread preparation mailbox. |
| Adaptive leaves too coarse to put a centre in a shallow port box. | Prepare shows the refusal; typed fields deepen the box. |
| Merge conflicts in controls_panel.cpp, plate_viewport.cpp and window_app.cpp. | Logic lives in plate_geometry and port_placement_model; UI files get thin call sites. |

## Out of scope

- More than one inlet or outlet and header flow-split physics (CP-08).
- Pressure-driven port boundaries.
- Port picking in the web app.
- Showing the extracted fluid volume as a body (GEO-07, second part).
- Re-proposing ports after re-import.
- Transforming ports through a load-face change (they are cleared instead).
- Bath seal frame at simulate_prep.hpp:871 and forward.ts:230; seals come only from presets.
- Preset checks (app_state.cpp:1620, designPresets.ts:209) keep calling classifyVoidsSealed: preset meshes start at the origin (sample.cpp:244).
- Generator state, port derivation and Detach (2A).
- The generatorActive value at its call sites and the generator guard inside carryPortsWithDatum (2A).
- Per-port loss coefficients and the native-only single-phase bump (2D).

## Open questions

1. On a load-face change, is clearing ports with a notice acceptable, or must they be rotated with the plate?
2. Should loading a Uniform design whose mesh minimum is non-zero and that has ports show a one-time notice that results changed? Recommended: release notes plus 2E's engine-updated status; add a one-time notice only for Uniform designs with a non-zero mesh minimum and ports.
3. Should Run be blocked when the port check fails, instead of today's fallback or refusal? Recommended: do not block; show the verdict on the Channels card.
4. Is web click-to-place wanted later? Recommended: preserve-and-note only for phase 2.
5. Should multi-port support (CP-08) be a phase-3 spec?

## Shared with other specs

- native/apps/cryostudio/ui/platelab/controls_panel.cpp Channels card (2A generator lock, 2D, 2F)
- channelsCardPresentation generatorActive flag and PlateViewportGeometry.channelsAuthorable (2B adds both; 2A passes plate.generator.has_value() at controls_panel.cpp:92 and in makePlateViewportGeometry)
- plate_viewport.cpp overlays and PlacementTool (2C, 1C image export)
- window_app.cpp (1A save, 1B undo, 1C export)
- AppState plate edit history, plateInputRevision and 1B's markUserEdit (1B)
- copyPlateAuthoring / plateSectionToOjson registry (1A; 2B adds no field)
- ChannelFlowSpec / PlateChannelsUI inlet and outlet (2A must write plate-local ports; 2D per-port K; 2F)
- loadmap carry functions and trigger table (2A carryFootprintByCentre; 2A adds the generator guard in carryPortsWithDatum)
- channels/\*/couple.cpp and web couple.ts (2D)
- E1, E7-SP, E7-SC engine versions and goldens (2D native bump after 2B; 1C engineStamp; 2E run history)
- solver_thread.cpp preparePlateReport (2E mailboxes, 2C preparationDiagnostics)
- types.hpp [F] work item for phase 2 (2A, 2D, 2F)
- CLAUDE.md / AGENTS.md combined rule block (1A); docs/user guides (1D)
- docs/RELEASE-NOTES.md, docs/PLAN-v2.md

## Not verified

These points could not be confirmed without building or running the app.

- That auto-proposed ports on a centred import actually fall back with CHANNEL_PORT_UNMATCHED today; inferred from code, not run.
- Which native fixtures and web goldens move with the version bumps.
- That Adaptive leaves at minCellSize 0.5 mm put centres inside a top-face port box on the waterblock.
- UI-thread cost of the Uniform check and the extra cost of prepareAdaptiveChannels in the prepare job.
- Whether singlephase_unit_test runs without CoolProp.
- Probe robustness on real STEP-derived meshes.
- Names of 1B's markUserEdit, 1C's engineStamp, 2A's generatorActive source and Detach, and 1D's docs/user and help_docs come from the other specs; none exist in the repo today.
