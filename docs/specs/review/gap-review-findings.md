> Exported on 2026-11-16 from the Claude doc "Cryo Studio gap review, tab Findings" (https://claude.ai/artifact/F34UtWYeYDFWsHoUtyY32S). The live doc is the current copy. Drawings are not in this export, and links to other tabs appear as plain words.

# Cryo Studio: gaps to replacing SolidWorks and ANSYS

Nov 15, 2026 · @Jiacheng Liu

Cryo Studio cannot yet replace SolidWorks or ANSYS for cold-plate and HVAC work. Every geometry change still needs a CAD round trip, and the coolant side has no flow solver. No result has been checked against a measurement or a CFD run. The usability problems visible in the code are basic ones. Work is lost without warning, results cannot be exported or compared, and there is no user guide. This review read the code, docs, issues and releases at commit 195252e (31 Oct 2026). A second reviewer re-checked all 124 findings against the code; neither app was run.

## Top gaps

Thirteen gaps explain most of the work that still goes back to SolidWorks or ANSYS. Blockers come first.

| # | Gap | Keeps us on | Severity | Effort |
| --- | --- | --- | --- | --- |
| 1 | A plate dimension cannot be changed in the tool; every change is a CAD round trip | SolidWorks | Blocker | L |
| 2 | Manifold, pin-fin and skived-fin plates are solved as one 1-D duct with an equal flow split | ANSYS | Blocker | L to XL |
| 3 | Coolant pressure drop assumes a round pipe and has no bend, port or header losses | ANSYS | Blocker | M |
| 4 | Laminar heat transfer is a constant Nu = 4.36 with no entrance effect | ANSYS | Blocker | M |
| 5 | Fins and gaps thinner than one voxel vanish with no warning | ANSYS | Blocker | L to XL |
| 6 | No result has been compared with a measurement or another solver | ANSYS | Blocker | M to L |
| 7 | Results cannot be exported, saved with the design or turned into a report | ANSYS, Excel | Blocker | M |
| 8 | Heat exchangers are a typed-in UA, with no coil geometry, air side, fan or humidity | ANSYS, coil tools | Blocker | L |
| 9 | Compressors have no manufacturer map, and the parts library is empty | Vendor tools | Blocker | M |
| 10 | Inlet and outlet ports can only be auto-placed at the ends of the longest axis | ANSYS | Major | M |
| 11 | No parameter sweep, and run comparison is one probe point | ANSYS | Major | M |
| 12 | The pump and chiller coolant loop is solved but has no screen to set it up | ANSYS | Major | M |
| 13 | Unsaved work is lost without warning, undo covers Plate Lab only, and there is no user guide | Both | Major | S to M |

A blocker means the job cannot be done in the tool. Major means it needs heavy workarounds. Effort is a rough estimate from reading the code: S is days, M is weeks, L is months, XL is several quarters.

A step-by-step view of both jobs is in Workflow coverage.

## Why SolidWorks is still needed

SolidWorks stays in every design loop because Cryo Studio cannot create or change plate geometry. Import works, but only for STL meshes. The larger cost is iteration: changing a base thickness or channel width means editing in CAD, exporting, re-importing and re-running.

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| No dimension can be edited in the tool. Presets are fixed-size, and the native app says "Revise CAD to move or resize it." | Both | Blocker | [plate\_viewport.cpp:201](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L201), [designPresets.ts:274](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/domain/plate/designPresets.ts#L274) |
| Import is STL only. There is no STEP, IGES, Parasolid or SolidWorks reader, and the design docs put STEP out of scope. | Both | Major | [window\_app.cpp:779](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L779), [native-cad-document.md:6](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/native-cad-document.md#L6) |
| Heat loads and ports do not follow a revised part. They are stored as offsets from the bounding box and shift silently when it changes. | Both | Major | [types.hpp:882](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L882) |
| Web projects do not store geometry. A colleague needs the same STL file, and import settings are reused by file name alone. | Web | Major | [plateMeshState.ts:222](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/plateMeshState.ts#L222) |
| There is no mesh repair. The native adaptive mesher refuses open or non-manifold STLs and caps input at 200,000 triangles. | Native | Major | [adaptive\_geometry.hpp:31](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/adaptive_geometry.hpp#L31) |
| No guide explains how to export from SolidWorks (units, tessellation, orientation). The E14 plan calls this the zero-cost path. | Repo | Major | [PLAN-E14-kickoff.md:234](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/PLAN-E14-kickoff.md#L234) |
| A revised STL can block the solve. Native matches parts by exact geometry, so a changed tagged body must be re-bound by hand. | Native | Minor | [app\_state.cpp:1868](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1868) |
| Imported bodies arrive as "Body 1..N". CAD part names and materials are lost. | Both | Minor | [stl.cpp:397](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/stl.cpp#L397) |
| Starting templates are LN2 pots, baths and one straight-channel waterblock. None is a serpentine, pin-fin or skived-fin plate. | Both | Minor | [designPresets.ts:269](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/domain/plate/designPresets.ts#L269) |

What would fix it:

- **A parametric cold-plate generator.** Editable base, channel, fin and port dimensions would remove most round trips without building a CAD system. Some presets already hold such parameters internally.
- **STEP import.** Tessellate each solid into the existing mesh path and keep its part name. The E14 plan already describes this option.
- **Anchored loads and ports.** Attach them to named parts or faces, and show a revision diff on re-import.
- **A one-page SolidWorks export guide.** This costs about a day and can ship now.

## Why ANSYS is still needed

ANSYS stays because Cryo Studio models the coolant as a 1-D duct with textbook correlations, not as a flow field. This is by design. The solid is solved in 3-D, each channel is marched in 1-D, and full CFD is recorded as out of scope ([SCOPE-STATUS.md:113](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/SCOPE-STATUS.md#L113)). The approach suits simple channels. The findings below show where it breaks down on real plates.

### Cold plates

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| A manifold, pin-fin or skived-fin cavity is solved as one duct with an equal flow split. Maldistribution is never computed, and the only signal is an Info message. | Both | Blocker | [geodesic.cpp:420](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/geodesic.cpp#L420), [warnings.cpp:109](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/warnings.cpp#L109) |
| Pressure drop rebuilds the flow area as a round pipe from the hydraulic diameter. No bend, port, header, contraction or expansion loss exists. | Both | Blocker | [march.cpp:60](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/march.cpp#L60), [lineLoss.cpp:61](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/cycle/src/lineLoss.cpp#L61) |
| Laminar heat transfer uses a constant Nu = 4.36, with no entrance-length or aspect-ratio effect. The code notes this over-predicts die temperature in short channels. | Both | Blocker | [correlations.cpp:108](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/correlations.cpp#L108), [hField.ts:14](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/plate/channels/singlePhase/hField.ts#L14) |
| Thin features disappear. The uniform grid defaults to 1 mm voxels and a 2.5 M cell cap, and nothing warns when a fin is thinner than a voxel. | Both | Blocker | [voxelize.hpp:25](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/voxelize.hpp#L25) |
| The native adaptive mesher refuses serpentine, branched and fin-array channels. It does not fall back to the uniform grid on its own. | Native | Major | [adaptive\_channels.hpp:69](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/adaptive_channels.hpp#L69) |
| There is no fin-array, porous-media or single-phase jet model. Jet impingement only raises a boiling limit in flooded pools. | Both | Major | [jetChf.hpp:7](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/channels/jetChf.hpp#L7) |
| The only port tool is "Auto-propose", which bands the two ends of the longest axis. A top-face fitting or U-flow layout cannot be placed. | Both | Major | [controls\_panel.cpp:356](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L356) |
| Any plate with coolant channels is refused in transient runs. | Native | Major | [transient.cpp:161](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/transient.cpp#L161) |
| The plate is one isotropic material with constant k. Per-part materials exist only through native source bodies, and contacts only join a body to the plate. | Both | Major | [types.hpp:920](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L920) |
| The web coolant is water only. Native has glycols and brines, but no dielectric fluid and no editor for a custom fluid. | Both | Major | [ChannelsCard.tsx:228](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/ChannelsCard.tsx#L228), [coolant\_fluids.cpp:87](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/props/src/coolant_fluids.cpp#L87) |
| The native engine solves a pump, lines and chiller loop, but it can only be set up by editing the design file. | Native | Major | [e15-coolant-loop-status.md:36](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e15-coolant-loop-status.md#L36) |
| The outside of the plate takes one h and one ambient temperature. There is no radiation or per-face condition. | Both | Minor | [types.hpp:1324](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L1324) |

By the formulas in the code, the round-pipe assumption over-predicts laminar pressure drop. The excess is about 1.4 times for square channels and about 3 times for 10:1 flat channels. These figures are hand estimates, not tool runs.

### HVAC and refrigeration systems

SolidWorks and ANSYS do not simulate refrigeration cycles either. Most gaps in this table send engineers to vendor selection software, EES or spreadsheets. Only coil and air-side work maps to ANSYS.

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| Condensers and evaporators are a hand-entered UA. There is no coil geometry, air-side correlation, fan curve or fan power. | Both | Blocker | [hx.ts:16](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/cycle/hx.ts#L16), [condenserThermal.ts:31](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/domain/graph/condenserThermal.ts#L31) |
| There are no psychrometrics. Humidity only triggers a dew-point warning, so latent load, wet coils, condensate and frost are not modelled. | Both | Blocker | [env.ts:4](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/cycle/env.ts#L4) |
| The compressor is displacement, speed and fixed efficiencies. There is no AHRI 540 map, electrical power or operating envelope, and the parts library holds no records. | Both | Blocker | [compressor.ts:26](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/cycle/compressor.ts#L26), [schema.ts:4](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/data/partsdb/schema.ts#L4) |
| A loop allows one compressor, condenser, expansion device and evaporator, and a system allows two loops. Receivers, accumulators, EEVs, economisers and multi-evaporator systems cannot be built. | Both | Blocker | [compile.ts:443](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/domain/graph/compile.ts#L443) |
| Transcritical CO2 cannot be solved, because condensing pressure is capped at 95% of critical. | Both | Major | [loopModel.ts:474](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/cycle/loopModel.ts#L474) |
| Each run is one steady operating point. Part-load, capacity control, sweeps and seasonal ratings are absent. | Both | Major | [SCOPE-STATUS.md:75](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/SCOPE-STATUS.md#L75) |
| The web app lists 15 refrigerants and native 21. R-454B, R-513A, R-448A, R-449A and R-1233zd(E) are missing, and custom blends are not possible. | Both | Major | [props/index.ts:54](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/props/index.ts#L54) |
| Line sizing has no elevation and no oil-return check, and tube sizes stop at 7/8 in. Line length can only come from drawing tubes in 3-D. | Both | Major | [gauges.hpp:46](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/tubes/gauges.hpp#L46), [tube\_inspector.cpp:113](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/workshop/tube_inspector.cpp#L113) |
| Charge is an output estimate that leaves out coil volumes. It does not set subcooling. | Both | Major | [charge.ts:29](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/cycle/charge.ts#L29) |
| A channel cold plate reaches the cycle through a manual, one-shot "Apply" button. Nothing iterates the two to convergence. | Both | Major | [results\_panel.cpp:145](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/results_panel.cpp#L145) |
| The capillary-tube flow model is an ad-hoc power law rated at about ±25%. The TXV is an ideal superheat constraint. | Both | Major | [captube.ts:30](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/cycle/captube.ts#L30) |
| There is no load side: no leaving air or water temperature, zones or ducts. | Both | Major | [graphTypes.ts:55](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/graphTypes.ts#L55) |

What would fix it:

- **Correct the channel correlations.** Use the true flow area, an aspect-ratio friction factor, minor losses and a developing-flow Nu. This is weeks of work in each engine.
- **Add a flow-network tier.** Split a branched cavity into headers and legs and balance pressure, reusing the existing flow-split solver.
- **Add fin-array models.** Treat pin-fin and skived-fin fields as a sub-grid exchange, so fins need not be resolved voxel by voxel.
- **Check thin features before solving.** Measure the minimum wall and gap, then warn or offer a voxel size.
- **Ship the loop panel and port picking.** Both unlock engine capability that already exists.
- **For HVAC, start with compressor maps and parts data.** Then add a geometry-based coil with an air side and a wet-coil model.

## Can the numbers be trusted

Not yet: no Cryo Studio prediction has been compared with a measurement or with another solver. The code is careful about its own consistency. An engineer still has no evidence for when a result is close enough to skip ANSYS.

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| The bench-comparison harness ships with synthetic example data only, and it is not a release gate. | Repo | Blocker | [validation.md:187](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/validation.md#L187) |
| No comparison with ANSYS, OpenFOAM or a published benchmark is committed. The E16 release record claims no measured cold-plate validation. | Both | Blocker | [e16-release-qualification.md:6](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e16-release-qualification.md#L6) |
| Tmax and Rjc appear as single values. The ±20–25% correlation class shows only as a text chip on h. | Both | Major | [resultsPanelModel.ts:227](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/resultsPanelModel.ts#L227) |
| The web app has no mesh-refinement check, and its convective face has no half-cell correction. | Web | Major | [fdm.ts:9](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/plate/fdm.ts#L9) |
| Native adaptive runs report whether the mesh target was met. In the recorded qualification, all 8 template runs ended with it unmet. | Native | Major | [e16-default-workload-evidence.json:313](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e16-default-workload-evidence.json#L313) |
| The capillary-tube flow model is recorded as far below the ASHRAE chart at household-fridge geometry. The published Wolf and Pate correlation exists in native code only as a cross-check. | Both | Major | [slhx\_check\_cli.cpp:147](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/slhx_check_cli.cpp#L147) |
| Engineers cannot load their own test data to compare. The comparison script's "predict" step is a stub. | Both | Major | [validate-bench.mjs:310](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/validate-bench.mjs#L310) |
| Cycle tests check energy balance and a COP sanity band of 1.5 to 4.5, not catalog or rig data. | Both | Major | [cycle.test.ts:202](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/cycle/cycle.test.ts#L202) |
| The 48 "golden" cases hold the engine's own earlier output. They detect change, not error, yet the folder is titled "Validation ledger". | Repo | Minor | [validation/README.md:1](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/validation/README.md#L1), [PLAN-E16-kickoff.md:392](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/PLAN-E16-kickoff.md#L392) |
| The suction-line heat-exchanger constant under-predicted suction outlet temperature by about 4.5 K in a first check against 15 licensed test runs. | Native | Minor | [rp948-slhx-calibration.md:137](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/validation/rp948-slhx-calibration.md#L137) |
| The README lists validation/ as holding measured-vs-predicted data. It also calls the suction-line model "validated" while its recalibration is pending. | Repo | Minor | [README.md:110](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/README.md#L110), [README.md:67](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/README.md#L67) |

What would fix it:

- **Run the bench campaign already written in docs/validation.md.** Use two or three representative plates: pressure drop against flow first, then Rjc at three or more loads.
- **Build three to five ANSYS twins.** Start from models the team already trusts, and commit the comparison.
- **Show a band, not a point.** Report Tmax and Rjc with a low and a high value from the correlation class. This was designed but never built.
- **Publish a one-page validity statement.** Say what has and has not been validated, and link it from the results panel.

## Usability of the apps

The apps lack the basics that protect work and guide a new user. The team's own reports are not recorded in the repo, so this list comes from the code.

### Losing work

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| Closing the window, opening a file or picking a demo discards unsaved changes with no prompt. There is no autosave or crash recovery. | Both | Major | [window\_app.cpp:1966](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1966) |
| The File menu has only Open and Save. There is no New, Save As or Recent list, and Save silently overwrites the open file. | Native | Major | [window\_app.cpp:1651](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1651) |
| Undo works only in Plate Lab. Deleting a Builder part or a routed tube cannot be undone, and the web app has no undo at all. | Both | Major | [window\_app.cpp:1656](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1656), [builder\_canvas.cpp:637](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/builder/builder_canvas.cpp#L637) |
| Dropping a wire on an occupied port silently deletes the old line and its hand-routed tube. | Both | Major | [app\_state.cpp:1156](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1156) |

### Finding your way

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| There is no user guide, tutorial or in-app help. The Help menu holds only About. | Both | Major | [window\_app.cpp:1682](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1682) |
| The prominent Run button always solves the refrigeration cycle. The plate Run sits at the bottom of a long side column. | Native | Major | [top\_bar.cpp:214](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/top_bar.cpp#L214), [controls\_panel.cpp:1183](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L1183) |
| All inputs and readouts are metric. There is no °F, psi, Btu/h, tons, CFM or GPM. | Both | Major | [units.hpp:43](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/units.hpp#L43) |
| A new plate starts with channels switched off, two-phase selected and a -20 °C fallback coolant. A water cold plate takes three extra actions. | Both | Minor | [app\_state.hpp:125](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/app_state.hpp#L125) |
| Out-of-range entries are clamped without a message, and unparseable text silently reverts. | Native | Minor | [number\_field\_model.cpp:95](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/number_field_model.cpp#L95) |
| Some user-facing text carries internal tags, such as "(native-only, E13/P2)". | Native | Minor | [loop\_panel.cpp:157](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/loop_panel.cpp#L157) |

### Dead ends

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| A cycle that fails to converge shows only a residual. No part is named, the unconverged state is hidden, and the last good result is discarded. | Both | Major | [report.cpp:292](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/cycle/src/report.cpp#L292) |
| Errors and warnings name parts in text but cannot highlight or jump to them. | Both | Minor | [types.hpp:424](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L424) |
| A stale plate result is reported as internal revision numbers, away from the Apply button it blocks. | Native | Minor | [plate\_viewport.cpp:772](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L772) |

### Two apps, one design file

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| The web app opens native designs and solves them without their source bodies, plate loops or transient profiles. It shows no notice. | Web | Major | [plateInput.ts:300](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/plateInput.ts#L300) |
| The web app drops native-only part fields on load, and a later save removes them from the file. | Web | Major | [designFile.ts:105](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/designFile.ts#L105) |
| The web app applies stale plate results to the cycle with no warning. Native refuses. | Web | Major | [plateSlice.ts:452](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/store/plateSlice.ts#L452), [app\_state.cpp:2563](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2563) |
| A web plate solve has no Cancel. Reloading the page is the only way out, and it loses the design. | Web | Major | [ControlsPanel.tsx:860](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/ControlsPanel.tsx#L860) |
| New native plates default to adaptive meshing, which the web app refuses to run. | Both | Major | [app\_state.cpp:1087](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1087), [discretization.ts:20](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/plate/discretization.ts#L20) |
| No page says which app to use. Transient, adaptive meshing, GPU, loops, source bodies and cancel are native-only. | Repo | Major | [README.md:22](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/README.md#L22) |

### Install and setup

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| Native ships as a portable zip with no installer, signing step or update check. The web app is not hosted anywhere. | Both | Major | [release.ps1:3](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/native/release.ps1#L3) |
| The native window needs a Vulkan 1.2 driver. Without one it exits with no visible message. | Native | Minor | [window\_app.cpp:1819](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1819) |
| Saved designs and crash logs do not record the app version. | Both | Minor | [design\_file.cpp:598](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/src/design_file.cpp#L598) |

What would fix it:

- **Protect work first.** Add an unsaved-changes prompt, autosave, Save As and undo across Builder and Workshop. Each is days of work.
- **Make the first run obvious.** Add a "Liquid cold plate" starting mode, a Run button that follows the active view, and a guide with two worked examples.
- **Explain failures.** Name the balance that failed, show the unconverged state, and keep the last good result.
- **Settle the web app's role.** Either make it refuse what it cannot solve, or label it a viewer and point to the desktop app.

## Results and reporting

Results cannot leave the app or be compared, so reports and what-if studies go back to ANSYS and Excel.

| Finding | App | Severity | Evidence |
| --- | --- | --- | --- |
| The only export in either GUI is the native transient time series as CSV. There is no table, image, field or report export. | Both | Blocker | [transient\_results.cpp:91](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/transient/transient_results.cpp#L91), [TopBar.tsx:41](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/layout/TopBar.tsx#L41) |
| Results are not saved. Opening a design, re-importing a mesh or pressing undo clears them, so a colleague must re-run to see a number. | Both | Major | [app\_state.cpp:3383](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L3383), [app\_state.cpp:2018](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L2018) |
| There is no sweep, so no pressure-drop or resistance curve against flow. A sweep can only be scripted outside the app through the headless command line. | Both | Major | [native README:104](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/README.md#L104) |
| Native keeps one earlier run in memory and shows one probe-point difference. There is no Tmax, pressure-drop or resistance delta, and the web app has no comparison. | Both | Major | [plate\_viewport.cpp:337](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L337), [plate\_viewport.cpp:370](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L370) |
| The colour scale is always automatic, with two end labels. It cannot be locked, and it rescales on every frame of a transient replay. | Both | Major | [plate\_viewport.cpp:828](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L828), [SliceView.tsx:101](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/SliceView.tsx#L101) |
| There is no plot along a line and no saved probe points, only hover readouts and one typed probe. | Both | Major | [plate\_viewport.cpp:344](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_viewport.cpp#L344), [viewportHover.ts:45](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/viewportHover.ts#L45) |
| Per-source junction rows are computed only for uniform-grid results. They vanish on adaptive results, which is the native default. | Native | Major | [results\_panel\_model.cpp:295](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/results_panel_model.cpp#L295) |
| Native result numbers are drawn as table text that cannot be selected or copied. | Native | Minor | [results\_panel.cpp:252](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/results_panel.cpp#L252) |
| Results carry no app version, input hash or cell count. Design files record only the schema version. | Both | Minor | [design\_file.cpp:598](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/src/design_file.cpp#L598) |

What would fix it:

- **Add an Export menu.** The headless dump already gathers the full input and result, so CSV tables, PNG views and a VTK field are mostly wiring.
- **Save results beside the design.** Mark them valid or stale when the file is opened.
- **Add a one-input sweep.** Plot Tmax, Rjc, pressure drop and outlet temperature against the swept value, with CSV export.
- **Keep a run history.** Show key results in a table, with deltas against a pinned baseline.
- **Let users lock the colour range.** Default a transient replay to the range of the whole run.

## Focus and process

The repo has no channel for the team's feedback and no list of the jobs the tool is meant to take over. The product is aimed at cold-plate work, and recent epics show it. What is missing is a measure of progress against the incumbent tools.

| Finding | Severity | Evidence |
| --- | --- | --- |
| No document names SolidWorks, ANSYS or the tasks done in them. The README tagline is still "PC Building Simulator for HVAC / phase-change". | Major | [README.md:3](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/README.md#L3) |
| The tracker holds 8 issues, all opened by the maintainer account and all closed. The team's usability reports appear nowhere. | Major | GitHub issue list |
| 1,024 of 1,040 commits come from one maintainer working with AI agents. Only 2 of 73 pull requests have a review, and no thermal-engineer review is recorded. | Major | Git history and pull-request list |
| Features land engine-first. The coolant-loop engine merged in milestones M0 to M4, and its panel has not started. | Major | [e15-coolant-loop-status.md:36](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e15-coolant-loop-status.md#L36) |
| GUI acceptance lags merges. The E14 load-placement walkthrough was never performed, and headless checks stood in for it. | Major | [e14-load-placement-status.md:87](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e14-load-placement-status.md#L87) |
| There is no user guide. About 20,200 lines of plans and design records sit beside about 650 lines of user-facing text. | Major | Line counts under docs/ and the READMEs |
| Release notes stop at 0.8.0, although 0.9.0, 0.10.0 and a 0.11.0 preview shipped. The scope ledger still calls the coolant loop "proposed". | Minor | [RELEASE-NOTES.md:240](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/RELEASE-NOTES.md#L240), [SCOPE-STATUS.md:31](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/SCOPE-STATUS.md#L31) |
| Two engines split the effort and no longer promise parity. Since 1 September, 142 commits touched native and 17 touched web. | Minor | [README.md:22](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/README.md#L22) |
| Rewording a warning on the web path counts as a numeric change and needs an engine-version bump. This makes interface text costly to improve. | Minor | [AGENTS.md:139](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/AGENTS.md#L139) |
| Cloud CI runs only on manual dispatch. Gates and releases run on developer machines. | Minor | [ci.yml:10](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/.github/workflows/ci.yml#L10) |

What would fix it:

- **Write a one-page charter.** Name the five to eight tasks the tool must take over, and turn each into a timed acceptance script run at every release.
- **Open a feedback channel.** Add issue forms for usability reports and for "had to go back to SolidWorks or ANSYS because…".
- **Name an engineering owner.** A thermal engineer from the user team signs off interface-facing work and helps set priorities.
- **Change the definition of done.** A capability counts only when an engineer can set it up and check it in the GUI.
- **Separate wording from the numeric gates.** Compare warning codes and numbers, not message text.

## What already works well

The solver core is sound and honest about its limits, and it is worth building on.

- **Coupled solid and coolant.** The solid is solved in 3-D against an energy-exact 1-D coolant march, and non-convergence is reported, not hidden ([warnings.cpp:73](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/warnings.cpp#L73)).
- **Automatic fluid volume.** Channels are found by flood fill from the ports, with no manual volume extraction ([label.ts:6](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/plate/channels/label.ts#L6)).
- **Flow split between separate channels.** Separately sealed parallel channels get a pressure-balanced split and a Ledinegg instability flag ([flowSplit.cpp:95](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/flowSplit.cpp#L95)).
- **Refrigeration cycle solver.** Pressure unknowns handle glide blends correctly, and both apps solve cascades and draw a P-h diagram ([ARCHITECTURE.md:69](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/ARCHITECTURE.md#L69)).
- **Honest results.** Every result shows its energy balance, stale results are marked, and unsupported combinations are refused by name ([status\_bar.cpp:206](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/status_bar.cpp#L206)).
- **Native document handling.** Projects embed their geometry, saves are atomic, and a CAD revision never silently moves power to the wrong part ([native-cad-document.md:45](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/native-cad-document.md#L45)).
- **Native solve experience.** Plate solves show progress and can be cancelled, and the CPU solver is benchmarked to 16 M cells ([window\_app.cpp:1468](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1468), [native-cpu-multicore.md:171](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/native-cpu-multicore.md#L171)).
- **Coolant library and loop engine.** Native has glycols and brines with mass fraction, and already solves a pump curve, lines and chiller coupling ([secondary\_loop.cpp:5](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/coupled/src/secondary_loop.cpp#L5)).
- **Headless command line.** Cycle, plate, loop and transient runs write full JSON, a ready base for export and sweeps ([native README:103](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/README.md#L103)).
- **Adaptive verification.** Adaptive conduction is tested against independent analytic solutions to 2% at the finest level ([adaptive\_plate\_test.cpp:366](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/tests/adaptive_plate_test.cpp#L366)).
- **Validation tooling.** The bench harness demands at least 8 points over a 3-times flow range and is ready for real data ([validation.md:213](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/validation.md#L213)).
- **Fast response to captured feedback.** One hands-on review session became eight tracked fixes within days, and v0.7.1 shipped ten usability quick wins ([PLAN-E9-transient.md:1040](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/PLAN-E9-transient.md#L1040)).

## Recommended order of work

Protect work and prove simple plates before widening coverage. Each phase ends at a gate that states the evidence needed to move on.

&#91;embedded content: roadmap · 4 phases, 4 gates\]

| Phase | Work | Top gaps it addresses |
| --- | --- | --- |
| 1. Protect work | Save prompt and autosave, Save As, undo in every view, export of tables and images, a SolidWorks export guide, feedback issue forms | 7 and 13 |
| 2. Iterate faster | Parametric plate generator, click-to-place ports, thin-feature warning, corrected pressure drop and laminar heat transfer, run history, flow sweep, coolant loop panel | 1, 3, 4, 10, 11 and 12 |
| 3. Earn trust | Bench campaign on two or three plates, three to five ANSYS twins, an error band on results, a validity page and report export | 6 and 7 |
| 4. Widen coverage | Flow network for manifolds, fin-array models, STEP import, compressor maps and parts data, coil and air-side models | 2, 5, 8 and 9 |

Phases 1 and 2 now have build specs: Cryo Studio: build specs for phases 1 and 2. It holds ten specs with the files to change, acceptance tests and a size for each, about 110 to 153 engineer-days in total. None of it has been built or run yet.

Two decisions run alongside the phases. Choose native as the engineering tool and state what the web app is for. Decide which jobs stay in ANSYS on purpose: the repo treats full 3-D CFD as a lasting boundary.

## Open questions for the team

The answers to these questions decide the order of the work above.

1. **Which jobs define "replaced"?** List the five to eight tasks done in SolidWorks and ANSYS today, and which ANSYS product each one uses.
2. **What HVAC work runs in ANSYS now?** Cryo Studio has no airflow model at all. Coil, duct and enclosure airflow would need new physics, while cycle sizing mostly needs component data.
3. **Which plate types matter most?** Tube and serpentine plates need the corrected correlations. Manifold, skived-fin and pin-fin plates need the flow network and fin models.
4. **Which jobs stay in ANSYS on purpose?** Jets, turbulence detail and flow visualisation need full CFD, which the repo rules out.
5. **Is rig time available, and which ANSYS models can serve as twins?** Agree the acceptable error on pressure drop and junction temperature before the campaign starts.
6. **Is native the single engineering tool?** If so, the web app can become a viewer and stop absorbing parity work.
7. **Is STEP import still needed** once a parametric generator covers concept work and a guide covers STL export?
8. **Who is the engineering owner** who signs off interface-facing work?
9. **What exactly was the usability feedback?** It is not in the repo. Specific tasks and screens would re-rank the usability list.
