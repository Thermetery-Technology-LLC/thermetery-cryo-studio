# Cryo Studio: gaps to replacing SolidWorks and ANSYS

> **Superseded first draft.** The verified write-up is at https://claude.ai/artifact/F34UtWYeYDFWsHoUtyY32S. A second review pass corrected several claims in this draft: plate solves can be cancelled, the adaptive solver has an optional GPU backend, and STL-only import is a major gap rather than the main blocker.

*Reviewed at commit `195252e` (main, 15 Nov 2026). This review comes from reading the code, docs, issues and releases. Neither app was built or run, so the usability points are inferred from the code, not observed.*


## Summary

The team feedback is accurate. Cryo Studio is a capable reduced-order thermal solver (3D voxel conduction coupled to 1D channel and refrigeration-cycle models), but it cannot yet stand in for either tool:

- **SolidWorks is still needed** because geometry only comes in as STL meshes and cannot be authored or revised in the app.
- **ANSYS is still needed** because there is no flow field, no fin or manifold modelling, the air side is minimal, and nothing has been validated against measured data.

On top of that, the application shell is thin: few menus, no user docs, partial undo and limited export. That lines up with the "poor usability" feedback.

Addressing the gaps in the order below would let cold-plate and loop sizing work move off ANSYS first. Detailed manifold and fin CFD would stay in ANSYS until a deliberate decision is made about it.

---

## 1. Geometry: why SolidWorks stays in the loop

| Finding | Evidence |
|---|---|
| Import is STL only. The Plate Lab open dialog filters on `*.stl`. | [`window_app.cpp:779`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L779) |
| STEP/B-rep, parametric feature trees and assembly constraints are explicitly out of scope. | [`native-cad-status.md:84`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/native-cad-status.md#L84) |
| No geometry authoring beyond a procedural sample plate and presets. | Plate Lab and Workshop UI |

**Impact:** each design iteration means editing in CAD, re-exporting STL, re-importing, and re-binding heat sources and boundary faces by hand. Mesh-level faces have no stable identity, so nothing carries over between revisions.

**Recommendation:** add STEP import (OpenCASCADE is the usual choice) with **persistent named bodies and faces**, so loads and boundary conditions survive a CAD revision. That costs far less than building CAD, and it removes most of the round-trip pain.

## 2. Physics: why ANSYS stays in the loop

| Finding | Evidence |
|---|---|
| Full CFD is a stated permanent product boundary. The coolant is a 1D per-channel march on correlations. | [`SCOPE-STATUS.md:113`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/SCOPE-STATUS.md#L113) |
| Branched channel topologies only raise an *Info*-level warning and are not solved as networks. | [`channels/warnings.cpp:107`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/warnings.cpp#L107) |
| There is no fin-area, fin-efficiency or confinement model. | [`RELEASE-NOTES.md:180`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/RELEASE-NOTES.md#L180) |
| The air side is one lumped ε-NTU condenser with constant air ρ·cp (1191 J/m³K). Humidity only drives a dew-point advisory. | [`condenserThermal.ts:31`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/domain/graph/condenserThermal.ts#L31) |
| The Builder has 7 part types (compressor, condenser, evaporator, cold plate, TXV, cap tube, cascade HX). It has no pump, fan, valve, receiver, accumulator or duct. | [`graph_types.hpp:39`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/include/cryo/app/graph_types.hpp#L39) |
| Bench validation data is synthetic. A real campaign waits on rig time, and the 48 golden cases guard against regressions, not against measured accuracy. | [`validation.md:185`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/validation.md#L185) |

**Impact:** manifolds, pin fins, skived fins and flow maldistribution are exactly where cold-plate design needs ANSYS. For HVAC there are no psychrometrics, fan or system curves, ducts, or coil geometry. And with no measured validation, results cannot be trusted for sign-off, so engineers re-check them in ANSYS anyway.

**Recommendations:**
- Build a **fin and manifold model library**: fin efficiency, pin-fin and skived-fin correlations, and a branched-channel flow network with pressure balance.
- Add **air-side models**: moist-air properties, fin-and-tube coil geometry, and fan curves against duct system curves.
- Add **pump, fan and valve** parts to the Builder. This completes the pumped-loop work already in progress (E15).
- Write down **explicitly what stays in ANSYS**, for example detailed manifold CFD, so the team knows when to switch tools.

## 3. Usability of the app itself

| Finding | Evidence |
|---|---|
| The menus are thin. File has only Open and Save design (no New, Recent or Export), and Help has only About/Credits. | [`window_app.cpp:1648`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1648,) [`:1681`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1681) |
| There is no user guide or tutorial among roughly 22,800 lines of docs, which are planning and design records. | `docs/` |
| Undo/redo only covers Plate Lab edits. Builder and Workshop have none. | Edit menu, `window_app.cpp` |
| Steady-state results cannot be exported from the GUI. Images and JSON come from CLI flags, and the only export button is the transient CSV. There is no report output. | [`transient_results.cpp:91`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/transient/transient_results.cpp#L91) |
| Display units are metric only, with no °F, BTU/h, CFM or psi. | No unit-system code found |
| Panels are dense and jargon-heavy. Plate Lab has about 87 input widgets and the engines define over 200 warning codes. Internal labels such as "E7ζ" and "EXPERIMENTAL" appear in user-facing text. | `ui/platelab/*.cpp` |
| There are no parametric sweeps or optimization. | No sweep UI found |
| The parts database is only a schema, with no component data, so every part is entered by hand. | [`docs/parts-db/schema.md`](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/parts-db/schema.md) |

**Recommendations:** add New/Recent/Export, undo in every workspace, one-click PNG/CSV/PDF reports for steady results, an imperial/SI toggle (needed for HVAC), a 30-minute getting-started guide built on two reference designs, plain-language warnings with codes moved to a details view, and a starter parts library of common pumps, fans and cold plates.

## 4. Focus and process

- **Two engines without parity.** The web (TypeScript) and native (C++) apps have different feature sets, so users have to know which app does what.
- **Effort has gone to exotic physics.** LN₂ pots, TEC stages, supercritical CO₂ and jet CHF shipped ahead of everyday cold-plate and loop features. The GitHub description still calls the product "Thermetery's HVAC studio simulation/game".
- **Team feedback isn't captured.** All 8 issues were filed by one account, and about 98% of the 1,040 commits come from one developer. The usability complaints are not tracked anywhere in the repo.

**Recommendations:** pick native as the product and freeze the web app as the open-source core. File the team's feedback as issues. Have 2–3 engineers run a real HVAC job and a real cold-plate job in the app, then fix what blocks them.

---

## Suggested order

1. **STEP import with persistent face and body binding.** This removes the main reason to open SolidWorks.
2. **A bench campaign on 3–5 real plates**, cross-checked against ANSYS, with the results published in the app. This builds the trust needed to stop re-checking in ANSYS.
3. **Shell basics:** export and reports, undo everywhere, imperial units, a getting-started guide, and team feedback filed as issues.
4. **A fin, manifold and air-side model library,** plus pump, fan and valve parts, and a written boundary for what stays in ANSYS.
5. **Choose native as the product** and stop splitting effort across two engines.

## Limitations of this review

- Neither app was run. The usability findings come from the UI code, not from hands-on sessions.
- A planned independent multi-agent verification pass did not finish (it hit the org spend limit). The citations above were rechecked by hand at commit `195252e`.
