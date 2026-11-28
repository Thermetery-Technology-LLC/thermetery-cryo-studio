# 2A · Parametric cold-plate generator

The desktop app gains a "New cold plate" button that builds a parallel-bore or serpentine liquid cold plate from typed dimensions, and rebuilds it whenever a dimension changes. A thermal engineer can change cover thickness or channel count and re-solve in seconds, with no CAD round trip.

**Size:** L, 15.25 to 21 engineer-days. **Depends on:** 1A, 1B, 2B, 2C.

Basis for the estimate: The emitter and its qualification tests are new. The file, undo, lowering and UI work reuses the loopRaw, preset-seeding and OrderedPatch patterns, plus the parser and e2e gate work the review added. Reconciliation added the web run refusal (0.5 day); the registry test row is small. The second reconcile moved the port-lock gating code to 2B, taking 0.25-0.5 day off the native UI step.

## What the user gets

- Geometry card: "New cold plate" (Parallel or Serpentine) creates a plate with ports, single-phase water and a 200 W die. It solves on the first Run.
- Committing any field (size, channel count, width, depth, fin, cover, end wall, inlet end) rebuilds the 3-D plate. Ports stay on the channel mouths.
- Loads, the IHS block and analytic source bodies keep their offset from the plate centre. A notice names any load that now overhangs the plate.
- One committed edit is one undo step. Ctrl+Z restores the previous dimensions and mesh.
- Save and reopen restores the editable parameters. The headless CLI solves the saved file. A file with no embedded mesh is regenerated from its parameters.
- The web app keeps the parameter block when it saves, and says the plate needs the desktop app.

## How it works today

| Behaviour | Code |
| --- | --- |
| No dimension can be authored. The Geometry card offers only Import STL, Use sample plate and a one-shot preset combo. The CPJ-01 ref plate_viewport.cpp:201 is about imported source-body components, not plate geometry. | [geometry_panel.cpp:119](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/geometry_panel.cpp#L119), [geometry_panel.cpp:125](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/geometry_panel.cpp#L125), [geometry_panel.cpp:134](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/geometry_panel.cpp#L134), [plate_viewport.cpp:201](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L201) |
| Generator parameters exist only as hard-coded preset constants: bath pot px/py/pz/wall/floor and waterblock wbX..wbChZ1. No UI exposes them. GEO-02 and CPJ-01 are confirmed. | [app_state.hpp:450](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/app_state.hpp#L450), [app_state.hpp:467](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/app_state.hpp#L467), [app_state.cpp:1425](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1425), [designPresets.ts:164](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/domain/plate/designPresets.ts#L164) |
| generateSamplePlate (5 bores) and generateThreadripperPlate (6 bores) emit separate enclosed box bores, one closed shell each. quad() narrows every coordinate to float32. | [sample.hpp:25](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/sample.hpp#L25), [sample.cpp:28](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/sample.cpp#L28), [sample.cpp:83](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/sample.cpp#L83), [sample.cpp:124](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/sample.cpp#L124) |
| Adaptive channel coupling (E16, the adaptive Cartesian work) accepts only one convex section contour per channel, a monotone path, and ports that cover the full mouths. Separate straight bores qualify. The template creation method checks capability, not topology. | [adaptive_channels.cpp:137](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L137), [adaptive_channels.cpp:163](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L163), [adaptive_channels.cpp:315](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L315), [adaptive_channels_test.cpp:179](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/tests/adaptive_channels_test.cpp#L179), [app_state.cpp:1066](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1066) |
| Loads, the IHS block and source bodies are min-corner rectangles from the mesh bbox minimum. Ports are PortBox or PortSphere seals. Uniform tests cell centres in world coordinates (grid origin is the bbox minimum). Adaptive subtracts the plate bbox minimum. | [types.hpp:882](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L882), [types.hpp:1253](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L1253), [types.hpp:962](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L962), [label.cpp:54](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/label.cpp#L54), [adaptive_channels.cpp:51](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L51), [voxelize.cpp:122](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/voxelize.cpp#L122) |
| setPlateMesh replaces the mesh, clears the result and import state, and bumps the revision once. It leaves loads and ports at their old coordinates. | [app_state.cpp:1781](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1781), [app_state.cpp:1805](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1805), [app_state.cpp:1810](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1810) |
| The only carry function today is carrySideLoadsWithDatum in loadmap. It is a no-op without a live import, and setPlateMesh clears rawImport, so it never fires on a generated mesh. No carryPortsWithDatum exists yet; 2B adds it. | [loadmap.hpp:385](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/loadmap.hpp#L385), [loadmap.hpp:390](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/loadmap.hpp#L390), [loadmap.cpp:855](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/loadmap.cpp#L855), [app_state.cpp:1800](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1800), [app_state.cpp:2068](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2068) |
| The writer emits meshName, meshImport, geometry, channels. The patcher erases a modeled key the model omits. loadDesign resets jet and loop before adoption. Lowering uses embedded geometry or the sample sentinel, else errors. | [app_state.cpp:784](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L784), [plate_document_patch.cpp:63](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/plate_document_patch.cpp#L63), [app_state.cpp:3203](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L3203), [design_lower.cpp:299](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/design_lower.cpp#L299), [design_lower.cpp:305](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/design_lower.cpp#L305) |
| The shell opens one plate transaction per frame and commits it when idle. Snapshots copy an explicit field list. copyPlateAuthoring is that list, and plateAuthoringKey serializes it through plateSectionToOjson. | [window_app.cpp:1624](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1624), [window_app.cpp:1800](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1800), [app_state.cpp:873](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L873), [app_state.cpp:907](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L907), [app_state.cpp:1959](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1959) |
| Ports are also written by Auto-propose, Clear and the control-snapshot apply. Auto-propose and Clear are gated by canAutoPropose and canClearPorts in ChannelsCardPresentation. controls_panel.cpp builds that presentation, and makePlateViewportGeometry builds the viewport geometry. Neither has a generator input. | [controls_panel.cpp:334](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L334), [controls_panel.cpp:351](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L351), [controls_panel.cpp:92](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L92), [plate_panel_model.cpp:522](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L522), [plate_panel_model.cpp:526](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L526), [plate_panel_model.hpp:231](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.hpp#L231), [window_app.cpp:714](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L714) |
| The web carries native-only blocks verbatim (loopRaw) and clears them on preset load. It never writes plate.geometry. | [designFile.ts:511](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/designFile.ts#L511), [designFile.ts:630](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/designFile.ts#L630), [designFile.ts:642](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/designFile.ts#L642), [plateSlice.ts:229](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/plateSlice.ts#L229) |
| Web adoption keeps the previous session's mesh and only sets an expectedMeshName hint. runPlate then solves that old mesh. Refusal precedents exist: the discretization block in runPlate and selectFaceLoadBlock in canRun. | [plateMeshState.ts:275](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/plateMeshState.ts#L275), [plateMeshState.ts:290](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/plateMeshState.ts#L290), [MeshPanel.tsx:249](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/MeshPanel.tsx#L249), [plateSlice.ts:262](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/plateSlice.ts#L262), [plateSlice.ts:272](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/plateSlice.ts#L272), [ControlsPanel.tsx:122](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/ControlsPanel.tsx#L122) |
| floorToTwoSigFigs exists but is file-local: it sits in an anonymous namespace in the libs/app voxel advisor. | [voxel_advisor.cpp:20](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/voxel_advisor.cpp#L20), [voxel_advisor.cpp:101](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/voxel_advisor.cpp#L101) |

## Design

### Approach

Generate a TriangleMesh and pass it to setPlateMesh. Writing cells directly was rejected because Adaptive, the save file, lowering, the viewport and the Uniform voxelizer all consume TriangleMesh. Parallel generalizes generateThreadripperPlate: N separate enclosed bores. Adaptive qualifies that layout, and the pressure-balanced split handles it. Serpentine is one multi-pass void. Adaptive rejects it (several section contours), so a serpentine is created under Uniform with a notice. Headered manifolds were rejected for two reasons: Adaptive refuses them, and the Uniform solver forces an equal split across the legs.

### Data model

cryo::plate::ColdPlateSpec (cold_plate_generator.hpp) holds: version 1, pattern (Parallel | Serpentine), lengthX, widthY, heightZ, channelCount, channelWidth, channelDepth, finThickness, coverThickness, endWall, portDiameter, inletEnd (XMin | XMax) and firstPass (YMin | YMax, serpentine only). All lengths are in metres. Pitch, floor (heightZ minus depth minus cover), side wall (channels centred in y) and minimum feature are derived. parseColdPlateSpec and writeColdPlateSpec use nlohmann ordered_json and live in libs/plate, so loadDesign, plateSectionToOjson and lowerDesign share one parser. PlateLabState gains std::optional\<ColdPlateGeneratorBlock> generator, holding {optional\<ColdPlateSpec> spec; std::string verbatim}. verbatim keeps an unsupported version unchanged. generateColdPlate(spec) returns the mesh, inlet and outlet PortBox and minFeature, or a named error. Document-state rule (owner 1A): copyPlateAuthoring plus plateSectionToOjson is the only plate registry (app_state.cpp:873, :907). generator joins both in the same PR, so 1A's document key and 1B's plate slice pick it up with no extra code. generatorNotice is UI state and joins neither.

### Geometry and stable identities

The plate spans (0,0,0) to (L,W,H). Its bbox minimum is the origin, so Uniform world and Adaptive plate-local port coordinates agree. Channels run along x from endWall to L minus endWall, at z from floor to floor plus depth. A serpentine adds a turn rectangle, channelWidth long, at alternate ends. The cavity is the union of the rectangles on a breakpoint grid. It is emitted as inward quads, with walls split at every grid line, so there are no T-junctions. Emission uses the quad() float32 order. Ports are derived from roles, never stored as coordinates. Each port is a band x in [e - 0.5 mm, e + 2 mm] at the mouth, like the waterblock band (app_state.cpp:1430). For Parallel the band spans the full y and z. For Serpentine it spans the end pass plus or minus fin/2. Ports therefore follow resizes by construction. Port frame rule (owner 2B): ports are plate-local, relative to the plate bbox minimum, and every solver path reads them through 2B's resolveChannelPorts. A generated plate has exactly one inlet and one outlet. Bottom-face and top-face loads, the IHS block and analytic bodies shift by half the change in L and W. Side-face loads stay where they are and are listed in the notice. This shift is carryFootprintByCentre, the generator-resize row of 2B's carry trigger table. It lives in loadmap.{hpp,cpp} beside carrySideLoadsWithDatum (loadmap.hpp:390). It runs once per apply, and no other carry function moves the same item. 2B adds carryPortsWithDatum, which would otherwise move the derived bands. In its own PR, 2A adds a guard at its top: it returns at once while plate.generator is set. carrySideLoadsWithDatum stays idle because setPlateMesh clears rawImport (app_state.cpp:1800) and it is a no-op without a live import (loadmap.hpp:385).

### Control flow

createColdPlate(pattern) seeds the plate once. It sets the defaults, wettedMode InternalChannels, and Manual single-phase water at 300 K, 0.02 kg/s and 2e5 Pa (app_state.cpp:1716-1725). It adds a 20 x 20 mm, 200 W "die" when no load exists. It then calls nativePlateTemplateCreationMethod. "cold-plate-parallel" gives Adaptive with minCellSize 0.5 mm. "cold-plate-serpentine" gives Uniform at 0.5 mm with a notice, in a branch beside sco2-block. applyColdPlateGenerator(spec) runs on every edit. It validates and generates, records the old footprint, and calls setPlateMesh (which clears generator and bumps the revision once). It then assigns generator, the ports and the carried items, with no second bump. It never touches wettedMode or the channel settings. Under Uniform it runs presetVoidClassificationHolds, generalized to expect channelCount components (Parallel) or 1 (Serpentine). On failure it reuses the failed-result refusal. setPlateMesh and importPlateMesh clear generator. loadDesign resets generator beside jet and loop, then adopts the block. With no geometry it regenerates. Embedded geometry wins, and a mismatch raises a Regenerate notice. design_lower.cpp regenerates after the sample-sentinel branch. copyPlateAuthoring copies generator. The writer emits it after meshImport, and patch.member("generator") follows. Undo rule (owner 1B): createColdPlate, applyColdPlateGenerator, detachColdPlateGenerator and regenerateColdPlate are user mutators, so each calls 1B's markUserEdit once. Port derivation, the carry, loadDesign adoption and open-time regeneration are derived writes and never mark. One committed generator field is therefore exactly one undo step.

### User interface

geometry_panel.cpp adds "New cold plate" (Parallel or Serpentine) beside "Use sample plate". While a generator is active, a "Cold plate parameters" card shows mm NumberFields that commit on blur (number_field_model.hpp:34). It also shows derived readouts, a Detach button (keep the mesh, drop the block) and a Regenerate button (shown only after a mismatch). The shell transaction makes each blur one undo step. A pure coldPlateCardPresentation in plate_panel_model.cpp formats the card. Port lock rule (owner 2B): 2B adds the generatorActive input to channelsCardPresentation and channelsAuthorable to the viewport geometry. 2B writes all gating code. It disables Auto-propose, Clear, and 2B's Place inlet/outlet and typed port fields. The disabled tools carry the tooltip "Detach the generator to edit ports", which points at Detach. 2A supplies only the value: generatorActive = plate.generator.has_value(). 2A passes it at the channelsCardPresentation call (controls_panel.cpp:92) and in makePlateViewportGeometry (window_app.cpp:714). After a Detach the port tools return, starting from the derived bands. 2A renames no existing label. Its new labels go into section 3, "Your own plate", of 1D's docs/user/getting-started.md in the same commit, inside that guide's 900-word limit, so cryostudio::help_docs keeps matching the source literals.

### Failure handling

An invalid spec never replaces the plate. The error appears under the field. Errors cover non-finite values, any wall below kMinGeneratedWall, and channel length under 6 mm (the port bands would overlap). kMinGeneratedWall is 0.5 mm, the Adaptive minimum cell. Too many channels gives an error with the maximum count, floor((W - 1 mm + fin)/(w + fin)). An unsupported version makes the card read-only and keeps the embedded mesh. If geometry is also absent, lowering refuses with a named error. Resolution rule (owner 2C): kMinGeneratedWall stays a hard floor. A wall under two cells of the active cell size gives a soft hint, not an error. The hint calls kMinCellsAcross and floorToTwoSigFigs from 2C's cryo/plate/thin_features.hpp. Today floorToTwoSigFigs is file-local in libs/app (voxel_advisor.cpp:20, :101). 2C step 1 moves it, and that step merges before 2A step 4. 2A registers no warning code of its own.

### Contracts and process

app_state.hpp is [F]-owned (native/libs/app/CMakeLists.txt:10). 2A's header changes join phase 2's single [F] work item with 2B, 2D, 2E and 2F. One adversarial review runs before the phase gate (CLAUDE.md:207). 2A writes no CLAUDE.md rule; 1A's combined document-state rule, mirrored in AGENTS.md, covers generator. The epic number is assigned at kickoff in landing order, so files use E\<n> and 2A does not assume E17. The PLAN-v2 amendment is dated and append-only.

## Design file

- **Change:** New optional plate.generator: {kind:"coldPlate", version:1, pattern:"parallel"|"serpentine", lengthX, widthY, heightZ, channelCount, channelWidth, channelDepth, finThickness, coverThickness, endWall, portDiameter, inletEnd:"xMin"|"xMax", firstPass:"yMin"|"yMax" (serpentine only)}. It is present only while a generator is active, and sits after meshImport and before geometry. plate.geometry is still embedded. channels.inlet and channels.outlet are still written as derived values.
- **Versioning:** The design file stays at v5, and the block carries its own version. Without the block, output is byte-identical, so no golden is regenerated and no E1_ENGINE_VERSION bump is needed. An unsupported block version is kept verbatim and is read-only. A block with no geometry is regenerated on open.
- **Web app:** Web minimum pattern (owner 2A): the web parses the block into generatorRaw (the loopRaw pattern) and emits it between meshImport and channels. generatorRaw is cleared by preset load, replacePlateMesh and importPlateMeshState, and adoption of a file without the block clears it. MeshPanel shows a note that the plate needs the desktop app or an STL import. Today adoption keeps the previous mesh (plateMeshState.ts:275) and only hints (MeshPanel.tsx:249), so the web would solve another plate. So while generatorRaw is set, runPlate refuses with a named error beside the discretization block (plateSlice.ts:262), and Run is disabled (ControlsPanel.tsx:122). The web drops plate.geometry, so the native app regenerates the plate after a web save.

## Changes by file

| File | Kind | Change |
| --- | --- | --- |
| `native/libs/plate/include/cryo/plate/cold_plate_generator.hpp` | add | ColdPlateSpec, enums, GeneratedColdPlate, generateColdPlate, validateColdPlateSpec, defaultColdPlateSpec, parse/write, kMinGeneratedWall. |
| `native/libs/plate/src/cold_plate_generator.cpp` | add | Breakpoint-grid cavity emitter, role-derived port bands, validation, JSON parse/write. |
| `native/libs/plate/CMakeLists.txt` | modify | Add the source; add cold_plate_generator to the test foreach. |
| `native/libs/plate/tests/cold_plate_generator_test.cpp` | add | Adaptive, Uniform, geometry, determinism, validation and JSON tests. |
| `native/libs/plate/src/design_lower.cpp` | modify | Regenerate when geometry is absent and a supported block exists; refuse on an unsupported one. |
| `native/libs/app/include/cryo/app/app_state.hpp` | modify | ColdPlateGeneratorBlock, PlateLabState::generator and generatorNotice; createColdPlate, applyColdPlateGenerator, detachColdPlateGenerator, regenerateColdPlate. Listed in phase 2's single [F] work item. |
| `native/libs/app/src/app_state.cpp` | modify | Create/apply/carry; clear in setPlateMesh and importPlateMesh; loadDesign reset and adopt; copyPlateAuthoring; writer; creation-method ids; generalized invariant; markUserEdit in the four user mutators only. |
| `native/libs/app/src/plate_document_patch.cpp` | modify | patch.member(desired, "generator") between meshImport and geometry. |
| `native/libs/app/include/cryo/app/loadmap.hpp` | modify | Declare carryFootprintByCentre beside carrySideLoadsWithDatum, as the generator-resize row of 2B's carry trigger table. |
| `native/libs/app/src/loadmap.cpp` | modify | Implement the carry rule; return the labels of overhanging and unmoved loads. Add the generator guard at the top of 2B's carryPortsWithDatum: return at once while plate.generator is set. |
| `native/libs/app/CMakeLists.txt` | modify | Add cold_plate_state to the app test foreach. |
| `native/libs/app/tests/cold_plate_state_test.cpp` | add | Apply, carry, carryPortsWithDatum guard, revision, undo, mode preservation, load-clear. |
| `native/libs/app/tests/document_revision_test.cpp` | modify | File added by 1A. One generator row in its mutation-family table. |
| `native/libs/app/tests/geometry_document_test.cpp` | modify | Key order, regenerate parity with lowerDesign, unsupported-version round-trip. |
| `native/apps/cryostudio/ui/platelab/geometry_panel.cpp` | modify | New cold plate button, parameter card, Detach, Regenerate. |
| `native/apps/cryostudio/ui/platelab/plate_panel_model.hpp` | modify | ColdPlateCardPresentation and coldPlateCardPresentation only. 2B adds the generatorActive parameter. |
| `native/apps/cryostudio/ui/platelab/plate_panel_model.cpp` | modify | coldPlateCardPresentation with the two-cell hint, using kMinCellsAcross and floorToTwoSigFigs from 2C's cryo/plate/thin_features.hpp. |
| `native/apps/cryostudio/ui/platelab/controls_panel.cpp` | modify | Pass generatorActive = plate.generator.has_value() to channelsCardPresentation. 2B's gating does the disabling and the tooltip. |
| `native/apps/cryostudio/window_app.cpp` | modify | In makePlateViewportGeometry, pass generatorActive into 2B's channelsAuthorable. |
| `native/apps/cryostudio/tests/plate_panel_model_test.cpp` | modify | Card readouts, errors, two-cell hint. |
| `native/apps/cryostudio/plate_e2e_generator.cmake` | add | Open, check, save, reopen, solve, byte-compare (SOLVE flag). |
| `native/apps/cryostudio/CMakeLists.txt` | modify | Unguarded mesh test plus a CoolProp-guarded solve test. |
| `validation/designs/plate-generated-serpentine.design.json` | add | Generator block, no geometry, Uniform 0.5 mm, single-phase water (additive). |
| `src/store/designFile.ts` | modify | Parse and emit generatorRaw. |
| `src/store/plateInput.ts` | modify | generatorRaw on PlateInputState; webPlateGeneratorBlock(generatorRaw) returns the named refusal. |
| `src/store/designAdoption.ts` | modify | Adopt generatorRaw like loopRaw. |
| `src/store/plateSlice.ts` | modify | Clear on preset load; runPlate refuses while generatorRaw is set. |
| `src/store/plateMeshState.ts` | modify | Clear in replacePlateMesh and importPlateMeshState. |
| `src/ui/platelab/MeshPanel.tsx` | modify | Desktop-generated note: the plate needs the desktop app or an STL import. |
| `src/ui/platelab/ControlsPanel.tsx` | modify | canRun is false while generatorRaw is set. |
| `src/store/designFile.test.ts` | modify | Round-trip and absent-key byte tests. |
| `src/store/designAdoption.test.ts` | modify | Absent block clears generatorRaw. |
| `src/store/plateSlice.test.ts` | modify | Preset clears generatorRaw; runPlate refuses while it is set. |
| `src/store/plateMeshState.test.ts` | modify | Mesh replace and STL import clear generatorRaw. |
| `docs/PLAN-E<n>-kickoff.md` | add | Epic number assigned at kickoff. Decisions of record (mesh path, separate bores, Uniform serpentine, centre carry) and milestones. |
| `docs/design/e<n>-coldplate-generator-status.md` | add | Status table with command-verified rows. |
| `docs/design/native-cad-document.md` | modify | Document plate.generator beside plate.geometry. |
| `docs/PLAN-v2.md` | modify | Dated, append-only amendment opening the epic. |

## Build steps

1. **Generator core** (4-5 days). cold_plate_generator.{hpp,cpp} with JSON parse/write; plate::cold_plate_generator tests. No app wiring. Needs no prerequisite; it can start at phase-2 start.
2. **File block and lowering** (3-4 days). Writer, patch, loadDesign reset and adoption, design_lower regeneration, copyPlateAuthoring; geometry_document_test cases. Needs 1A: the generator row in its mutation-family test and its documentDirty contract.
3. **Create, apply and carry** (3-4 days). createColdPlate, applyColdPlateGenerator, carryFootprintByCentre in loadmap, the generator guard in 2B's carryPortsWithDatum, creation-method ids, generalized invariant, clear-on-replace; app::cold_plate_state. Needs 1B's markUserEdit, and 2B's carry trigger table and carryPortsWithDatum.
4. **Native UI** (2.25-3 days). Button, card, panel model, Detach and Regenerate; pass generatorActive at controls_panel.cpp and makePlateViewportGeometry; plate_panel_model_test. 2B owns the gating code. Needs 2B's Channels-card change and 2C step 1 (thin_features.hpp) to land first.
5. **Web preservation** (1.5-2 days). generatorRaw plumbing, note, runPlate refusal and Run disable, vitest cases.
6. **End-to-end gate and docs** (1.5-3 days). Fixture, cmake script and two registrations, kickoff with the assigned epic number, status table, CAD note, PLAN-v2 amendment, the new labels in 1D's getting-started.md. Header changes go through phase 2's [F] review.

## Acceptance tests

1. **Adaptive qualification is pinned** (unit)
    - Where: native/libs/plate/tests/cold_plate_generator_test.cpp (ctest plate::cold_plate_generator)
    - How: Use a 30 x 20 x 6 mm spec with minCellSize 0.5 mm. Run prepareAdaptivePlate, then prepareAdaptiveChannels: Parallel with N in {1,2,3}, and Serpentine with 3 passes.
    - Passes when: Parallel returns ok() with channels.size() == N. Serpentine returns status UnsupportedTopology.
2. **Uniform classification and ports follow resize** (unit)
    - Where: native/libs/plate/tests/cold_plate_generator_test.cpp
    - How: For the default spec of each pattern, run voxelize(0.5 mm), classifyVoidsSealed, labelComponents and resolvePorts. Then set lengthX 100 mm and widthY 70 mm, and test pointInRegion at every mouth centre.
    - Passes when: Component count is 8 (Parallel) or 1 (Serpentine). Every component is fed. No CHANNEL_PORT_LEAK or CHANNEL_PORT_UNMATCHED. All mouth centres lie inside their band after the resize.
3. **Geometry, determinism and validation** (unit)
    - Where: native/libs/plate/tests/cold_plate_generator_test.cpp
    - How: Check the bbox minimum and signed volume against a reference built from float-narrowed breakpoints. Generate twice. Feed six invalid specs. Write, then parse. Parse version 99.
    - Passes when: The bbox minimum is exactly (0,0,0). Volume is within 1e-9 relative. Positions are byte-equal. Each invalid spec returns its named error and an empty mesh. Parse(write(spec)) equals spec. Version 99 gives no spec and an unchanged verbatim string.
4. **Edit keeps loads, ports, mode and undo** (unit)
    - Where: native/libs/app/tests/cold_plate_state_test.cpp (ctest app::cold_plate_state)
    - How: createColdPlate(Parallel) and set wettedMode to AllExceptBase. Following geometry_document_test.cpp:164-172: beginPlateEdit, applyColdPlateGenerator with lengthX 100 mm, commitPlateEdit, then undoPlateEdit. For the guard, in a separate state, build 2B's datum-carry case (an imported plate plus a die, with one port set), set plate.generator by hand, and call carryPortsWithDatum(st, nextBodies, nextHidden) with the die tagged. Repeat with plate.generator cleared. Then loadDesign a legacy file.
    - Passes when: The die centre-to-plate-centre offset is unchanged. channels.inlet equals the generated band. The revision rose by exactly 1. Exactly one undo step was recorded. wettedMode is still AllExceptBase. Undo restores lengthX 80 mm and the old mesh pointer. With plate.generator set, carryPortsWithDatum leaves channels.inlet and channels.outlet unchanged; with it cleared, the same call moves them. After the legacy load, generator is absent and serializeDesign has no "generator".
5. **Document-state registry row** (unit)
    - Where: native/libs/app/tests/document_revision_test.cpp, 1A's mutation-family test
    - How: Add one row for generator: from a clean saved design, call applyColdPlateGenerator with one changed field, then undo.
    - Passes when: plateAuthoringKey changes and documentDirty() is true, equal to serializeDesign() != saved bytes. After undo both return to clean.
6. **Save, reopen and lowering parity** (unit)
    - Where: native/libs/app/tests/geometry_document_test.cpp (ctest app::geometry_document)
    - How: Save and reopen. Erase plate.geometry, then loadDesign and lowerDesign. Set version 99 and save.
    - Passes when: Keys are in the order meshName, meshImport, generator, geometry, channels. The app and lowering mesh positions are byte-equal to the saved ones. The version-99 subtree is byte-equal after save.
7. **Card presentation** (unit)
    - Where: native/apps/cryostudio/tests/plate_panel_model_test.cpp (ctest cryostudio::plate_panel_model)
    - How: Call coldPlateCardPresentation on the default spec, on finThickness 0, and on finThickness 0.75 mm at 0.5 mm cells. The port lock under generatorActive is tested in 2B's own plate_panel_model_test cases.
    - Passes when: Readouts are pitch 6 mm, floor 3 mm, side wall 7 mm. The fin-0 error names 0.5 mm. The 0.75 mm fin shows the two-cell hint and no error; the default spec shows no hint.
8. **Headless end-to-end** (headless)
    - Where: native/apps/cryostudio/plate_e2e_generator.cmake; ctest cryostudio::plate_e2e_generator_mesh (cpu;app;plate) and cryostudio::plate_e2e_generator (app;plate;coolprop, inside if(CRYO_BUILD_COOLPROP))
    - How: Run 1: --open fixture --save-plate-project OUT1.design.json --check-plate-mesh 80x60x10,0.001 --run-plate --check-input-vs-lower --dump-plate-json OUT1. Run 2: --open OUT1.design.json --run-plate --check-input-vs-lower --dump-plate-json OUT2. The mesh test stops after the save and check.
    - Passes when: Every exit code is 0. compare_files(OUT1, OUT2) is equal. file(READ) finds no CHANNEL_PORT_LEAK. OUT1.design.json contains both generator and geometry.
9. **Web preserves and clears the block** (unit)
    - Where: src/store/designFile.test.ts, designAdoption.test.ts, plateSlice.test.ts, plateMeshState.test.ts (vitest)
    - How: Round-trip a file with the block. Serialize a file without it. Adopt a file with the block and call runPlate. Then adopt one without. Load a preset. Replace the mesh.
    - Passes when: The block is emitted verbatim between meshImport and channels. The file without it is byte-identical to today. runPlate with generatorRaw set yields the named error result and posts nothing to the worker. The later adoptions, the preset load and the mesh replace each leave generatorRaw undefined.
10. **Manual: build and iterate** (manual-gui)
    - Where: cryostudio.exe, Plate lab
    - How: 1) Geometry > New cold plate > Parallel. 2) Run and note Tmax. 3) Set cover to 5 mm, tab out, Run. 4) Set channels to 10, Run. 5) Press Ctrl+Z twice. 6) Save, close, reopen. 7) Set fin to 0. 8) New cold plate > Serpentine, Run.
    - Passes when: Step 1 shows 8 bores and two port bands. Steps 3 and 4 rebuild the view and change Tmax. Step 5 shows 8 bores and a 3 mm cover. Step 6 shows the same values. Step 7 shows an error under the field and the plate is unchanged. Step 8 shows a Uniform notice and the run finishes without CHANNEL_PORT_LEAK.

## Edge cases

- A one-pass serpentine is a straight channel. An even pass count puts the outlet at the inlet end.
- Shrinking W below what N channels need is refused, and the message gives the largest N that fits.
- A load pushed fully off the plate is kept and listed. The solve then raises LOAD_OUTSIDE_PLATE (native/libs/plate/src/simulate_prep.hpp:1031).
- Side-face loads (face set to an x or y direction) are not moved, and the notice lists them.
- If wettedMode is switched away from InternalChannels, the generator stays. Edits rebuild only the mesh and ports.
- A web-saved file has no geometry, so the native app regenerates it.
- A generator design opened in the web refuses to run until an STL is imported or a preset is loaded, which clears generatorRaw.
- In a hand-edited file whose mesh differs from its parameters, the embedded mesh solves and a notice offers Regenerate.
- An edit during a solve bumps the revision, so existing coalescing discards the stale result.
- Undo past createColdPlate restores the previous mesh and leaves no generator.

## Risks

| Risk | Mitigation |
| --- | --- |
| Adaptive may refuse some Parallel sizes if the coarse cells at a mouth miss the band. | The qualification test sweeps N and sizes. The run refusal is E16's own, and Uniform remains selectable. |
| Uniform-only serpentines are coarser and slower than Adaptive plates. | The creation notice states this. Adaptive qualification is an open question. |
| Engineers may expect loads to stay fixed to an edge rather than the centre. | A notice lists moved loads, undo is one step, and the rule is an open question. |
| A port band is a seal, not a bore, so copper above the port stays. | The card hint says so, and portDiameter is stored for 2D and 2F. |
| Determinism could drift through float narrowing or emission order. | Use the quad() order and the byte-equality test. The libs/plate grep guards still apply. |

## Out of scope

- Pin-fin, skived-fin, U-flow and headered-manifold patterns.
- Physical port bores, bosses and fittings; non-rectangular outlines.
- Changes to adaptive_channels.cpp (multi-pass Adaptive qualification).
- Generating plates in the web app.
- Mesh export (1C), click-to-place ports (2B), thin-feature warning logic (2C), pressure-drop correlations (2D).
- Changing shipped presets or their goldens.

## Open questions

1. Should loads anchor to the plate centre (proposed), the minimum corner, or a per-load choice? Recommended: the plate centre for top and bottom faces, with the overhang notice, consistent with 2B's carry trigger table.
2. Should portDiameter later drive a real bore through the cover (Uniform-only), or stay as metadata for 2D and 2F?
3. Should serpentines stay Uniform-only, or should an Adaptive multi-pass qualification epic be scheduled? That epic is XL and touches gated code. Recommended: keep serpentines Uniform-only with ΔP labelled as a lower bound, use a parallel-bore plate for gate 2, and schedule 2D-B early in phase 3.
4. Should the web stay preserve-only, or get a TypeScript generator later? Recommended: preserve-and-note only, with the web refusing to solve a generator design that has no geometry.
5. Which epic number does this take, given that other phase-2 specs may claim one? Recommended: one owner assigns numbers at kickoff in landing order; 2A does not assume E17.

## Shared with other specs

- 2B: owns port authority, the carry trigger table, and all port-lock gating code: the generatorActive input to ChannelsCardPresentation and channelsAuthorable in the viewport geometry. 2A passes generatorActive = plate.generator.has_value() at controls_panel.cpp and makePlateViewportGeometry. 2A adds the generator guard inside 2B's carryPortsWithDatum. Port tools return after detachColdPlateGenerator. carryFootprintByCentre is the generator-resize row, in loadmap beside carrySideLoadsWithDatum. Ports go through resolveChannelPorts.
- 2C: GeneratedColdPlate::minFeature, kMinGeneratedWall (hard floor), the two-cell hint via kMinCellsAcross and floorToTwoSigFigs from cryo/plate/thin_features.hpp. 2C step 1 merges before 2A step 4.
- 2D and 2F: channelWidth, channelDepth, channelCount, portDiameter and PlateChannelsUI.
- 1B: copyPlateAuthoring, plateAuthoringKey, markUserEdit in the four user mutators, the window_app.cpp shell transaction, and phase 2's [F] work item and adversarial review.
- 1A: plateInputRevision, plateSectionToOjson, plate_document_patch.cpp, loadDesign, the generator row in the mutation-family test, and the combined document-state rule in CLAUDE.md and AGENTS.md.
- 1D: section 3 of docs/user/getting-started.md gains the new labels, inside 1D's 900-word limit; cryostudio::help_docs checks them.
- 1C: exporting the generated mesh. 2E sweeps no generator field; a geometry sweep through applyColdPlateGenerator is later work.
- Web: designFile.ts, designAdoption.ts, plateInput.ts, plateSlice.ts, plateMeshState.ts, MeshPanel.tsx and ControlsPanel.tsx.

## Not verified

These points could not be confirmed without building or running the app.

- That Adaptive cells at a generated mouth fall inside the 2 mm band (adaptive_channels.cpp:315). The first test pins this, but it was not run.
- That a long serpentine does not trip the volume-based CHANNEL_TOPOLOGY_BRANCHED heuristic (geodesic.cpp:420).
- Adaptive cell count and solve time for the default Parallel plate at 0.5 mm.
- Placement conventions for side-face loads under a resize.
- The default fin thickness and whether every default wall clears two 0.5 mm cells, so the two-cell hint stays quiet on the defaults.
