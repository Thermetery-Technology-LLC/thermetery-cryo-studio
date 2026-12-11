> Exported on 2026-11-16 from the Claude doc "Cryo Studio: build specs for phases 1 and 2, tab Overview" (https://claude.ai/artifact/GjR6Akd529xsBpHgydzsLf). The live doc is the current copy. Drawings are not in this export, and links to other tabs appear as plain words.

# Cryo Studio: build specs for phases 1 and 2

Nov 16, 2026 · @Jiacheng Liu

Ten specs turn roadmap phases 1 and 2 of the gap review into work a developer can start. Each was drafted from the code at commit 195252e, attacked by a second reviewer, then corrected. The gaps they close are described in Doc.

## The ten specs

Phase 1 adds up to 34.25 to 46.25 engineer-days and phase 2 to 76.25 to 106.5. Both phases together are about 110 to 153 engineer-days for one engineer. Two to three of those days are counted twice between specs, in shared review steps and one shared re-record of reference results.

| Spec | What ships | Engineer-days | Needs first |
| --- | --- | --- | --- |
| 1A · Save and autosave | A modified marker, a Save / Don't Save / Cancel prompt, New, Save As, Recent files, and timed autosave with recovery after a crash. | 9.5 to 13 | Nothing |
| 1B · Undo everywhere | One undo history for the whole design: Builder, inspector, ambient, Workshop moves and tube routes, and Plate Lab. | 9.5 to 13 | 1A |
| 1C · Export menu | A File > Export submenu: CSV tables, a PNG of the window or plate viewport, and a VTK temperature field for ParaView. Each file is stamped with app version, commit, engine version, input hash and mesh size. | 11.5 to 15 | 1A; 1B for the menu step only |
| 1D · Guides and feedback | A SolidWorks export guide, a getting-started guide and two GitHub feedback forms, opened from a new Help menu. | 3.75 to 5.25 | 1A, 1B, 1C |
| 2A · Plate generator | A "New cold plate" button that builds a parallel-bore or serpentine plate from typed dimensions and rebuilds it on each change. | 15.25 to 21 | 1A, 1B, 2B; 2C for the native UI step only |
| 2B · Port placement | "Place inlet" and "Place outlet" tools plus typed port fields. It also fixes a frame bug that misplaces ports on centred, rotated or offset imports in Uniform solves. | 10 to 14.5 | 1A, 1B |
| 2C · Thin-feature warning | A warning when a fin, wall or coolant gap vanished in meshing or spans fewer than 2 cells, with its location and the cell size that resolves it. | 10.5 to 13.5 | Nothing |
| 2D · Pressure drop and Nu | Friction from true flow area and duct shape, developing-flow friction, port losses, and laminar heat transfer by duct shape and entrance length. Native app only; the web app keeps Nu = 4.36. | 13 to 18 | 2B, 2C; 1C for steps 4 and 7 only |
| 2E · Run history and sweep | One row of key results per accepted solve, with deltas against a pinned baseline, saved beside the design. Plus a one-input sweep with progress, cancel, table, plot and CSV. | 15 to 22 | 1A, 1C, 2D |
| 2F · Coolant loop panel | A "Chiller loop" mode on the Plate Lab "Loop of plates" card to author, validate and report the pumped secondary loop. | 12.5 to 17.5 | 1A, 1B, 2D |

Three files the specs call for are drafted in full: Draft · Export formats for 1C, and Draft · Getting started and Draft · SolidWorks export for 1D. The two feedback forms are written out in the 1D tab.

### How far these were checked

- **Code references.** A script checked all 973 file and line references against commit 195252e. 962 resolve. The other 11 are rows in 2A, 2D and 2E that edit files 1A or 1C creates first.
- **Formulas.** The friction and heat-transfer formulas in 2D were recomputed by hand, and the spec's check values reproduce.
- **Consistency.** Three cross-checks compared the specs with each other. The first found 12 conflicts and the second 9 narrower ones. The third found 4 of those still partly open and 19 new mismatches, most of them wording. All are now corrected. A few corrections set a rule no spec had stated, such as the run\_records table id and the ;channels= stamp key. Nothing was checked again after these corrections.
- **Not checked.** No spec has been built or run, and the three drafted guides have not been followed in the app. Each spec ends with a "Not verified" list.

## Build order

The step-by-step plan for building these with coding agents, while the hardware is pending, is in Software plan.

&#91;embedded content: build order · 10 specs, 2 gates\]

Solid arrows mean the earlier spec must land first. Dashed arrows mean only one step needs it. 2C needs nothing from phase 1, so a second engineer can start it on day one beside 1A.

## Shared mechanisms

Sixteen mechanisms are needed by more than one spec. Each has one owning spec, so nothing is built twice. The specs were written separately; a cross-check then assigned these owners and each spec was edited to match.

| Mechanism | Owner | Also used by | Rule |
| --- | --- | --- | --- |
| What counts as the document (saved, modified, undoable) | 1A | 1B, 2A, 2B, 2E, 2F | One registry of saved state. A new saved field joins it in the same change. The modified flag always equals "saved bytes differ". |
| Open, new, recover and save hooks | 1A | 1B, 1C, 2E, 2F | Every replace and every save runs through three hooks. Undo history, sweeps, run history and panel state reset there. |
| Menu bar layout | 1A | 1B, 1C, 1D, 2E | One agreed order: File, Edit, Simulate, Help. File holds New, Open, Open Recent, Save, Save As, Export and Exit. |
| Undo step rule | 1B | 1A, 2A, 2B, 2F | User edits mark themselves and derived writes never do. One committed field, one port pick or one Apply is exactly one undo step. |
| Run fingerprint, engine stamp and run ledger | 1C | 2B, 2D, 2E | Computed once, when a run is admitted. Export stamps and run-history rows read the same entry. |
| CSV writer and export format contract | 1C | 2D, 2E, 2F | Every CSV goes through one writer and carries the stamp lines. Adding a column is free. Renaming or removing one bumps the format number. |
| App version and commit | 1C | 1D | Compiled in once. About, exports and issue forms show the same string. |
| Engine-version constants and golden fixtures | 2B | 2C, 2D, 2E, 2F | Each version string has one definition. Bumps land in sequence: 2B on both engines, then 2D on the desktop engine only. |
| Port ownership and coordinate frame | 2B | 2A, 2D, 2F | Ports are plate-local, with one inlet and one outlet. While a generator is active, it is the only port writer. |
| Carrying loads and ports when the plate changes | 2B | 2A | All carry functions sit together with one trigger table. Nothing is moved twice. |
| Warning codes and the two-cell rule | 2C | 2A, 2D | New codes are registered in one place. Two cells across a feature is the only resolution rule. |
| Plate results panel model | 2D | 1C, 2C, 2E | Result rows come from one model, so the screen and the exported files agree. |
| Solver worker and run queue | 2E | 2B, 2C, 2F | Only runs and sweep points claim the solver. A preview waits and says so. |
| Guides and quoted labels | 1D | 1A, 1B, 2A, 2B, 2C, 2D, 2F | A test fails when a bold label in a guide no longer matches the code. |
| Contract header changes | 1B | 1A, 2A, 2B, 2D, 2F | Changes to the two shared headers are listed once per phase. One adversarial review runs before each gate, as the repo rules require. |
| Web app minimum | 2A | 1A, 2B, 2D, 2F | The web app keeps desktop-only blocks intact and shows a note. It never solves a design it cannot represent without saying so. |

## Decisions needed

Nineteen decisions block one or more specs: ten before phase 1 starts and nine before phase 2. Each row carries a recommendation. Set the status once the team agrees.

### Before phase 1

| Decision | Blocks | Recommendation | Status |
| --- | --- | --- | --- |
| Units in exported CSV files | 1C, 2E | Screen units (°C, bar, kPa, g/s, mm) with the unit in every header. Headless dumps stay in SI. | Open |
| Coordinates in the exported 3-D field: mm or m | 1C | Metres, with an explicit units line. The ANSYS twin for gate 2 is the main consumer. | Open |
| What version the app shows | 1C, 1D | The compiled version and commit are the identity. The release name is shown as a supplement. | Open |
| Exporting a result whose inputs have since changed | 1C, 2E | Allow it, stamped as not current. | Open |
| CSV delimiter for the team's Excel locale | 1C, 2E | Comma only. Check the list separator on one team PC before 1C merges. | Open |
| Autosave interval, and where a recovered design saves | 1A | A fixed 60 s floor. A recovered design opens as Untitled, with the original path offered by Save As. | Open |
| Web app scope in phase 1 | 1A, 1B | A leave-page prompt and a confirm only. No web autosave or undo yet. | Open |
| Undo details | 1B | A notice when undo acts in another view, a depth of 64 steps, and a transient Run as one step. | Open |
| Where engineers file feedback | 1D | Settle repository visibility, GitHub accounts and a triage owner before the forms ship. The forms are useless to engineers without accounts. | Open |
| Customer geometry in issue attachments | 1D | Forbid it in the forms. Route geometry through an internal share. | Open |

### Before phase 2

| Decision | Blocks | Recommendation | Status |
| --- | --- | --- | --- |
| Where loads anchor when a generated plate is resized | 2A, 2B | The plate centre, with a notice when a load overhangs. | Open |
| Serpentine plates and turn losses | 2A, 2D | Keep serpentines on the uniform grid and label their pressure drop a lower bound. Use a parallel-channel plate for gate 2. Schedule turn losses early in phase 3. | Open |
| Approve the new duct-shape and entrance model on the desktop while the web keeps Nu = 4.36 | 2D | Approve it with a dated plan amendment. Use the H1 wall condition (uniform heat input along the channel) and a fixed port loss coefficient for now. | Open |
| How users learn that solver numbers changed | 2B, 2D, 2E | Release notes, plus an "engine updated" status on run-history rows. | Open |
| Block Run when the port check fails | 2B | Do not block. Show the verdict on the Channels card. | Open |
| Thin-feature severity and threshold | 2A, 2C | Warning level, and two cells across a coolant gap. Revisit after counting false alarms on a real plate. | Open |
| Run history scope | 1A, 2E, 2F | A run does not mark the design modified. Cap history at 500 records. Record coolant-loop runs in a later follow-up. | Open |
| Web app parity for phase 2 features | 2A, 2B, 2C, 2D, 2F | Keep-and-note only. Check that the web refuses a generated plate it has no geometry for. | Open |
| Reference case for gate 2 | 1C, 2A, 2D, 2E | Start with an ANSYS twin of the default parallel-channel plate at eight flows and three loads, the least the bench harness accepts. Add a bench pressure-drop sweep when rig time allows. | Open |

## Gate check

Neither roadmap gate is covered by these specs alone. Gate 1 needs a real first-run test, and gate 2 needs a comparison that no spec owns.

| Gate | Covered | What is missing |
| --- | --- | --- |
| 1. A new user solves a plate from the guide (end of phase 1) | Partly | The guide is drafted from the code and has never been run. It needs a named new-user tester and a written pass rule: solved in 10 minutes, converged, energy balance within 1 %. The release package must ship the guide. First launch can still fail on a PC with no Vulkan driver. |
| 2. A simple plate matches a bench measurement or an ANSYS twin (end of phase 2) | No | The specs supply the plate (2A), the corrected model (2D), the field export (1C) and the flow sweep (2E). Nobody owns the reference case, the ANSYS twin or bench data, the tolerances, or the path from the app's output into the comparison harness. Allow 5 to 10 extra engineer-days, plus rig or ANSYS time. |

### Still open after both phases

- The flow sweep may refuse plates on the adaptive mesh, which is the default for new designs.
- The coolant loop gets a setup panel, but no sweep and no CSV export of its results.
- Serpentine pressure drop stays a lower bound until turn and header losses are added.
- The web app keeps the old pressure-drop and heat-transfer model, so one file gives different numbers in each app.
- The web app gets no autosave, undo, export, plate generator or port picking.
- A plate still has one inlet and one outlet.
- Run history skips loop, coupled and transient runs.
