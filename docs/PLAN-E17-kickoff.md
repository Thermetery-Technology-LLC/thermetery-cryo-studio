# E17 kickoff — Document workflow: save, undo, export and guides (roadmap phase 1)

Status: OPENED 2026-11-17. No step has been built yet. The owner (Jiacheng Liu) instructed on 2026-11-17 that the phase 1 and 2 plan be executed by coding agents. E17 is roadmap phase 1, made of specs 1A to 1D. Phase 2 is E18 and has its own kickoff.

- Status table and evidence: [e17-document-workflow-status.md](design/e17-document-workflow-status.md)
- Build specs: [docs/specs/](specs/README.md), with [1A](specs/1A-save-prompt-save-as-and-autosave.md), [1B](specs/1B-undo-and-redo-in-every-view.md), [1C](specs/1C-export-menu-tables-images-and-fields.md) and [1D](specs/1D-guides-and-feedback-forms.md)
- [Overview](specs/plan/overview.md): spec sizes, shared mechanisms, the open decisions and the gate check
- [Software plan](specs/plan/software-plan.md): lanes, session rules, validation track and checkpoints

Spec IDs (1A to 1D) and step IDs (1A.1 and so on) are the primary labels in this epic. The Greek milestone tags follow landing order: α is 1A, β is 1B, γ is 1C and δ is 1D. Tiers follow `docs/PLAN-v2.md` section 4: [S] is Sonnet, [O] is Opus, and [F] is the top-tier model, which owns the contract headers and mentors any [S] or [O] agent that is stuck after two attempts.

## Outcome and scope

When E17 closes, a thermal engineer using the native app has a design that behaves like a document. The title bar shows unsaved changes, and Close, Exit, Open, Open Recent, New or a demo asks before discarding them. File holds New, Open, Open Recent, Save, Save As, Export and Exit. A timed autosave is offered back after a crash. One undo history covers Builder, the inspector, ambient, Workshop moves and tube routes, and Plate Lab, with each menu item naming its action. File > Export writes CSV tables, a PNG of the window or the plate viewport, and a legacy VTK temperature field for ParaView. Each CSV is stamped with app version, commit, engine version, input hash and mesh size; the PNG footer and the VTK title name the commit and the input hash ([F] ruling 33). A new Help menu opens a getting-started guide and a SolidWorks export guide, and two GitHub issue forms collect usability reports and "went back to SolidWorks or ANSYS" reports. About shows a release line that matches the export stamps. Gate 1 asks whether a new user can solve a plate from the guide.

The web app gets only a leave-page prompt and a confirm before Load or a demo replaces a modified design (D-E17-2).

E17 leaves out the following, taken from each spec's "Out of scope" section:

- 1A: web autosave to IndexedDB; an emergency save from the crash handler; rolling backups and several autosave generations; several open documents; the headless writers `--save-roundtrip` and `--save-plate-project`; the cancel-button placement and stale-result notice from CPJ-07; the historical status rows in `docs/design/e2-native-app-status.md`.
- 1B: web undo and redo; a prompt before replacing an occupied port, or carrying the old route to the new wire (the rest of HVJ-04); a demo load as an undo step; history for the transient draft before Run; undo of selection, camera or dock layout; a history panel; history saved across sessions; time-based merging of repeated clicks.
- 1C: web export; a unit preference; copying a table to the clipboard; HTML or PDF reports; STL or STEP export; result persistence in the design file; the loop-of-plates summary, which 2F owns; cycle line drops, charge and P1/P2 rows, and the flooded, bath, TEC, forward-loop and secondary-coolant-loop blocks; a transient input hash and transient field frames; any change to the existing `--dump-*` outputs.
- 1D: an installer, code signing and an update check; STEP or other CAD import; a unit plausibility warning or `--stl-unit` flag; a web Help link or web guide; a reference manual and guides for Builder, Workshop and Transient; renaming "Refrigerant channels" and a context-aware Run; the full text of the second worked example; a liquid cold-plate starting mode, which is 2A.

One item on the Overview's "Still open after both phases" list concerns phase 1: the web app gets no autosave, undo or export. The other items on that list belong to phase 2. 1B also leaves the rest of HVJ-04, a prompt before replacing an occupied port, to phase 3 (D-E17-11, 1B question 1).

## Execution environment and gates of record

The build machine for this execution is Linux aarch64 with GCC 13.3, CMake 3.28, Ninja 1.11 and Node 22.22. The native preset is `dev-linux-gcc` (build directory `native/build/dev-linux-gcc`). This is not the Windows w64devkit box that `CLAUDE.md` describes. The local gates of record on this machine are the native ctest battery on that preset and `npm run gates:web`. Cloud CI stays `workflow_dispatch` only, and no step dispatches it. The repo rule against `npm install` still holds.

The native baseline on main at `195252e` on this machine is 242 of 243 ctests passing in 79 s, GPU-labelled tests included. `plate::adaptive_channels` fails before any change, with "Curved channel section is nonconvex; branch/pocket topology is unqualified", and is the one recorded baseline exception. A step passes the native gate when the battery is green apart from that one test. The web gate baseline is recorded in the status table by the kickoff owner.

D-E17-12, decided by the owner later the same day, makes this platform a supported target and changes two things in this section. Platform step P1 fixed `plate::adaptive_channels` (PR #86), so the native gate is now the whole battery with no exception. Features the specs call Windows only get POSIX implementations whose acceptance tests execute here, so consequence 1 below covers the `_WIN32` branches alone and no longer excuses a test from running.

Three consequences of the machine follow, and every step records them where they apply:

1. Code inside `_WIN32` branches is compile-checked by a mingw-w64 cross build where that works, and is never executed here. In E17 this covers 1A's autosave lock (`CreateFileW` share 0), the `_wgetenv` state-folder lookup, the case-insensitive recent-list de-duplication, 1D's `openExternal` and `executableDirectory`, and the Windows file dialogs. 1A states that autosave and recovery are Windows only, so the recovery cases of acceptance tests 8 and 9 in 1A cannot pass here as written. A step that cannot execute an acceptance test here says so in its status row and does not mark the test passed.
2. `scripts/native/release.ps1`, `scripts/native/run-gpu-gates.ps1` and the `native-msvc` check cannot run here. They stay with the owner's Windows machine and run there before anything merges to main. In E17 this affects 1C.1 (its `release.ps1` edit), 1D.5 (a full release lane run), the release cut and the gate-1 run-through.
3. Web golden expected files are minted on win32/node24, so `goldens:check` here is a tolerance gate. Any expected file regenerated here must be re-minted on win32/node24 before it merges to main. No E17 spec bumps an engine version or regenerates a golden: 1A and 1B change no design-file field, and 1C keeps `--dump-*` output and the goldens byte-identical.

The manual GUI scripts in the specs (1A test 11, 1B test 11, 1C test 12) are written for `cryostudio.exe` on Windows, and 1A's uses Task Manager. They are outstanding for the owner's Windows machine unless a person runs an equivalent here and records it.

## Decisions of record

Decisions D-E17-1 to D-E17-10 are the ten "Before phase 1" decisions in the [Overview](specs/plan/overview.md#before-phase-1), in the order of the Software plan's "Before work starts on" table. Each decision states the Overview's recommendation and adds nothing to it; where a spec words the answer differently, a separate note says so, and the specs' own answers are in D-E17-11. Each was accepted by default on 2026-11-17 under the owner's instruction to execute the plan, and the owner may amend any of them. Where a recommendation contains a check only a person can do, the decision stays accepted and the check is listed as outstanding for the owner.

### D-E17-1 — Autosave interval, and where a recovered design saves

A fixed 60 s floor. A recovered design opens as Untitled, with the original path offered by Save As.

1A's open question 1 words the interval as "the fixed adaptive floor", `\max(60\ \mathrm{s},\ 50\, t_{\mathrm{serialize}})`. That keeps the 60 s floor and has no user setting, so this kickoff reads it as the spec's form of the same decision. If the owner meant a flat 60 s interval, 1A.4 needs that said before it merges.

- Blocks: 1A (1A.4).
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding: none.

### D-E17-2 — Web app scope in phase 1

A leave-page prompt and a confirm only. No web autosave or undo yet.

- Blocks: 1A (1A.5), 1B.
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding: none.

### D-E17-3 — Undo details

A notice when undo acts in another view, a depth of 64 steps, and a transient Run as one step.

- Blocks: 1B (1B.1, 1B.5).
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding: none.

### D-E17-4 — Units in exported CSV files

Screen units (°C, bar, kPa, g/s, mm) with the unit in every header. Headless dumps stay in SI.

- Blocks: 1C (1C.2), 2E.
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding: none.

### D-E17-5 — CSV delimiter for the team's Excel locale

Comma only. Check the list separator on one team PC before 1C merges.

- Blocks: 1C (1C.2, 1C.5), 2E.
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding for the owner: check the list separator on one team PC before 1C merges.

### D-E17-6 — Coordinates in the exported 3-D field

Metres, with an explicit units line. The ANSYS twin for gate 2 is the main consumer.

The specs disagree with this decision in two places: 1C's "Field export" section says "Coordinates are mm", and the drafted format contract (`docs/specs/drafts/docs/export-formats.md`) writes `units=mm,C` with mm origins and spacing. 1C's own open question 2 recommends metres. Under this decision 1C.4 writes metres and the committed `docs/export-formats.md` states metres.

- Blocks: 1C (1C.4).
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding: none.

### D-E17-7 — What version the app shows

The compiled version and commit are the identity. The release name is shown as a supplement.

- Blocks: 1C (1C.1), 1D (1D.2).
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding: none as a decision. `release.ps1` runs only on the owner's Windows machine (consequence 2).

### D-E17-8 — Exporting a result whose inputs have since changed

Allow it, stamped as not current.

- Blocks: 1C (1C.1, 1C.5), 2E.
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding: none.

### D-E17-9 — Where engineers file feedback

Settle repository visibility, GitHub accounts and a triage owner before the forms ship. The forms are useless to engineers without accounts.

- Blocks: 1D (1D.1).
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding for the owner: settle repository visibility (1D's open question 1 notes that `CLAUDE.md` calls the apps open source while `release.ps1:196` calls the repo private); settle GitHub accounts for the engineers; name the triage owner. All three come before the forms ship.

### D-E17-10 — Customer geometry in issue attachments

Forbid it in the forms. Route geometry through an internal share.

- Blocks: 1D (1D.1).
- Status: accepted by default, 2026-11-17, under the owner's instruction to execute the plan. The owner may amend it.
- Outstanding for the owner: name the internal share that takes geometry, so the forms and the triage owner can point to it.

### D-E17-11 — Each spec's open questions stand at its recommendation

Every question in the "Open questions" sections of 1A to 1D is resolved to that spec's recommended answer, except 1D question 2, for which the spec gives no recommendation. That one stays open for the owner, and an agent whose step needs the answer before the owner gives it stops and reports. Accepted by default on 2026-11-17 under the owner's instruction to execute the plan; the owner may amend any row. Several rows repeat D-E17-1 to D-E17-10, and where they overlap the numbered decision governs.

| Spec | Question | Recommended answer | Step it affects |
| --- | --- | --- | --- |
| 1A | 1. Is a 60 s autosave floor acceptable, or is a user setting required? | Use the fixed adaptive floor, `\max(60\ \mathrm{s},\ 50\, t_{\mathrm{serialize}})` (D-E17-1). | 1A.4 |
| 1A | 2. Should a recovered design stay Untitled, or keep its original file as the Ctrl+S target? | Recover as Untitled, show the original path in the title, and offer it as the Save As default; 2E's sidecar merge then handles history (D-E17-1). | 1A.4 |
| 1A | 3. Is `beforeunload` plus confirm enough for the web in phase 1, or is IndexedDB autosave required? | `beforeunload` plus confirm only; do not count HVJ-04 as closed on the web (D-E17-2). | 1A.5 |
| 1A | 4. Native demos now reset plate and Workshop. Should the web match in this phase, or keep its carry-over? | Keep the web carry-over and record it (D-E17-2). | 1A.5 |
| 1B | 1. Is undo enough for HVJ-04 in phase 1, or must the port-replacement prompt or route carry-over also ship? | Undo is enough; defer the HVJ-04 prompt to phase 3. | 1B.1 |
| 1B | 2. Should undo switch to the view where the edit was made instead of showing a notice? | Keep the notice (D-E17-3). | 1B.5 |
| 1B | 3. Is a depth of 64 steps enough, or should it be higher, for example 200? | Keep depth 64 (D-E17-3). | 1B.1 |
| 1B | 4. Should a transient Run, which persists the draft, count as an undo step? | Keep a transient Run as one plate step (D-E17-3). | 1B.1, 1B.5 |
| 1B | 5. Does the web get any undo in phase 1? | No; `beforeunload` plus confirm only (1A), keep the web demo carry-over and record it, and do not count HVJ-04 as closed on the web (D-E17-2). | 1A.5 |
| 1C | 1. Should the transient CSV switch to °C now, breaking `*_K` readers? | Switch now, behind the format line, with screen units and the unit in every header for all GUI CSVs (D-E17-4). | 1C.2 |
| 1C | 2. VTK coordinates in mm (screen) or m (ANSYS load mapping)? | m with an explicit units line, because gate 2's ANSYS twin is the main consumer and ParaView rescales easily (D-E17-6). | 1C.4 |
| 1C | 3. Who owns the app version: `release.ps1` defaults to 0.1.0? | The compiled version and commit are the identity, the `RELEASE.json` name is a supplement, and `release.ps1` is the only setter (D-E17-7). | 1C.1 |
| 1C | 4. Allow exporting a stale result with `inputs_current: false`, or block it? | Allow it, and stamp it from the fingerprint compare once 2E lands (D-E17-8). | 1C.1, 1C.5 |
| 1C | 5. Is comma CSV acceptable on the team's Excel locale, or is a `.tsv` option needed? | Comma only for phase 1; check one team PC's list separator before 1C merges (D-E17-5). | 1C.2, 1C.5 |
| 1D | 1. Is the GitHub repository public or private, and do all engineers get accounts? If not, which tracker takes reports? | Settle this before 1D step 1, because the forms are useless to engineers without accounts (D-E17-9). | 1D.1 |
| 1D | 2. Should the GitHub fallback for guide links target main or the release tag? | None in the spec, which notes only that a tag needs the release name, which `releaseName` now provides. Decided provisionally by [F] ruling 40 (2026-11-24): main. For the owner to confirm. | 1D.2 |
| 1D | 3. Who triages the two forms, how often, and should the monthly observed session (PRC-02) file under the same labels? | Name one triage owner and hold a weekly review (D-E17-9). | 1D.1 |
| 1D | 4. May issue attachments contain customer or proprietary geometry? | Forbid it in the forms and route geometry through an internal share (D-E17-10). | 1D.1 |

### D-E17-12 — Linux aarch64 is a supported build and test platform

Owner directive, 2026-11-17: "I don't mind that we add ARM64 compatibility, even adding that as part of the goal." Decided: Linux on aarch64 with the `dev-linux-gcc` preset is a supported platform for the native app, alongside Windows x86-64. This is the owner's decision, not a default acceptance, and it applies to E18 as well.

What it changes:

- A failure on this platform is a defect to fix, not an exception to record. Platform step P1 fixes the `plate::adaptive_channels` baseline failure. Once P1 merges, the native gate is the whole battery with no exception.
- A feature the specs describe with Windows APIs gets a POSIX implementation in the same step, behind the same interface, and its acceptance tests execute here. This overrides the specs wherever they say "Windows only". The mappings are: the state folder is `--state-dir`, else `$XDG_STATE_HOME/CryoStudio`, else `$HOME/.local/state/CryoStudio`; the autosave session lock is an exclusive, non-blocking `flock` on the lock file, held for the life of the session; `openExternal` runs `xdg-open` without a shell; `executableDirectory` reads `/proc/self/exe`; the recent list compares paths case-sensitively off Windows, as 1A already says.
- Windows behaviour stays exactly as the specs give it. The `_WIN32` branches are compile-checked here by the mingw-w64 cross build and executed only on the owner's Windows machine.
- Numerical code may not depend on the width of `long double`, which is 80-bit x87 on the Windows toolchain and 128-bit IEEE on aarch64. Platform step P2 audits this.

Blocks: 1A.3, 1A.4, 1D.2, 2E.3 and the platform steps P1 to P4. Status: DECIDED by the owner, 2026-11-17.

## [F] rulings, 2026-11-17

The kickoff check found places where the specs, the Overview and the Software plan disagree. So that no step stalls, the top-tier model ruled as follows. Each ruling stands until the owner amends it, and all are listed under "Outstanding for the owner" for confirmation.

1. Autosave interval (D-E17-1). The Overview says a fixed 60 s floor. Spec 1A, question 1, says `\max(60\,\mathrm{s},\ 50\,t_{serialize})`. Ruling: build 1A's form. It equals 60 s for any design that serializes in under 1.2 s, and it keeps autosave from dominating a slow save.
2. Field coordinates (D-E17-6). 1C's "Field export" section and the drafted `export-formats.md` say millimetres, and the decision says metres. Ruling: metres. 1C.4 writes metres and corrects both texts.
3. 1C step order. 1C.2, 1C.3 and 1C.4 build on 1C.1 and run after it. 1C.3 lands `cryostudio::export_e2e_plate` without the VTK line check, and 1C.4 adds that check when it adds the writer.
4. 1B.2 runs after 1A.2, because its test 2 needs 1A's save path and `afterDocumentSaved`.
5. Menu bar. The order is File, Edit, Simulate, View, Help. 1A owns the order and keeps today's View menu.
6. Quoted-label sentence. 1D.3 adds its one sentence inside 1A's "document state" block in `CLAUDE.md` and mirrors it in `AGENTS.md`.
7. Phase-1 adversarial review. It runs with 1B.6 and covers 1A and 1B. Any E17-F1 row added later is reviewed by [F] before gate 1.
8. Questions with no recommendation in a spec. When a step reaches one, [F] decides it provisionally, records the decision in this list with the reason, and the step proceeds. The owner confirms or amends it afterwards. This replaces "open for the owner" as a blocking state in D-E17-11.
9. Acceptance tests that name Windows-only behaviour run here against the POSIX implementation that D-E17-12 requires. A test that truly cannot execute here is reported as not executed, never as passed.
10. Evidence and gate commands. A step fills its ledger row and appends its evidence-log entry in its own pull request. On the build machine the gates are run through three wrappers kept outside the repo in `/home/jiachengliu/cryo-baseline/`: `gates.sh <worktree> native|web|all` (preset build, ctest battery, `npm run gates:web`) and `wincross.sh <worktree>` (mingw-w64 compile check of the whole tree). Platform step P4 brings the cross-compile check into the repo.

Added after wave 1 (1A.1, 1C.1 and P1 merged):

11. 1A.1 contract header. The two private members beyond the spec, `savedGeometry_` and `savedHadGeometry_`, are accepted. The spec's geometry pointer token can name a freed and reallocated mesh, and a `weak_ptr` closes that hole without keeping a mesh alive. It can only turn clean into dirty.
12. A freshly constructed `AppState` reads clean. Construction ends by establishing the saved baseline, so a plain launch shows no modified marker and a fresh state agrees with the result of `newDesign`. `markDocumentUnsaved` still makes it dirty until the next save.
13. What "modified" means. The document key defines it. Spec 1A's tie, that `documentDirty()` equals "the serialized bytes differ from the saved bytes", holds from a just-saved state for every mutation family, which test 2 proves. It does not hold after an intermediate `serializeDesign`, which normalises tokens in the backing document (an integer rewritten as a double, a re-added node moving to the tail). Those differences are not semantic. The phase-1 adversarial review revisits this, and 1A.4 is where it becomes reachable.
14. P1 solver change. The point-error term added to the convexity tolerance is accepted: orientation alone still refused a tilted, exactly planar wall in all three `long double` formats. The bound was re-derived by [F]. `AdaptivePlateField::algorithmVersion` moves once, to `adaptive-hmm-0.1.1`, when P2 lands, covering both steps.
15. Process, from wave 1: as E18 ruling 15. For a Sonnet-tier step, an Opus agent first writes a code-checked brief under `docs/specs/briefs/`, and the implementer commits it with the step.
16. Gate wrapper. The first wrapper set `CCACHE_BASEDIR`, which made `__FILE__` relative and failed `cryostudio::region_editor_model` on a cache hit. The setting is removed. No repo file was involved.

Added after wave 2:

17. Contract headers. A header whose own banner comment says it is [F]-owned counts as a contract header: see E18 ruling 16. `chrome_state.hpp` (1A.2) is listed in E17-F1 on that basis.
18. 1C.2, the sensible-phase rule. Acceptance test 5 puts a two-phase channel and a supercritical channel in one result and expects quality on the two-phase rows only. Ruling: decide per channel from `ChannelResult::phase`, and fall back to `PlateChannelsResult::phase` when the channel's own phase is absent. The engine sets both together today, so the screen is unchanged for every real result.
19. 1C.2, the transient engine version. `export_stamp` gains `engineStamp(const cryo::plate::TransientResult&)`, which applies the plate rule to the transient's own provenance, so a transient export names the transient engine that ran (E9 or E16). This adds `export_stamp.hpp`, `export_stamp.cpp` and `export_stamp_test.cpp` to 1C.2's files.
20. `csv_format` contract. `csvInt`, `csvBool` and the `CsvStampLines` alias, added beyond the three names the spec gives, are accepted and are part of the contract that 2D, 2E and 2F write through.
21. P2 direction. A portable double-double type in place of `long double` is accepted for the Adaptive geometry predicates: it gives every platform the same bits from IEEE double operations alone. Two conditions before it merges. The shared-vertex excuse in `adaptive_geometry.cpp` must be decided by an exact sign, because P2's review showed valid solids at small rotations are still refused. And the cost must be measured: Adaptive preparation time against a build with plain `double`, which bounds the slowdown on Windows, where x87 `long double` is hardware.
22. P4 had no separate brief. Its task text was complete and served as the brief; ruling 15 applies to the steps of the ten specs. The `-O2` wording in the build documentation, where every GCC Release preset actually gets `-O3`, is corrected by P3.

Added after wave 3 (1C.2, P2 and P3 merged):

23. P2 accepted. Both conditions of ruling 21 are met. The shared-vertex and shared-edge excuses and the T-junction collinearity test are decided by exact signs built from error-free transforms, and a 2,394-case probe refuses no valid solid as self-intersecting, against 26 with the old code on this machine, 101 under emulated x87 and 162 in plain `double`. [F] checked the double-double operations, the 192-term bound of the exact 3-D orientation and the corner test. `AdaptivePlateField::algorithmVersion` is now `adaptive-hmm-0.1.1`. The audit is [e17-long-double-audit.md](design/e17-long-double-audit.md).
24. The cost of P2, and platform step P5. Against the old code in hardware `double`, Adaptive geometry preparation is 3.2 to 7.2 times slower and whole automatic runs 1.5 to 2.1 times slower on the E16 benchmark; `cryostudio::e16_defaults` takes 57.3 s against 54.2 s. On Windows the old code ran on hardware x87, so a slowdown of that order is likely there. P5 adds filtered predicates: decide in `double` when the result is outside its error bound, and fall back to double-double only when it is not, with every output bit-identical to the unfiltered code.
25. 1C.2 was squash-merged (PR #95), because one merge commit on its branch lacked the session trailer. From wave 4 on, a step that must take in the integration branch does it by a merge commit whose message ends with the trailer.
26. Carried to 1A.6, which edits the same files, from P3's review: the Commands section of `CLAUDE.md` and `AGENTS.md` states the web-goldens tolerance point twice; the README's Python bullet should say configure stops without Python 3 even when the generated headers exist; and the `dev-linux-gcc` preset description still presents the transient-golden tolerance tier as specific to Linux.

Added 2026-11-23 (verification of PRs #100 to #103):

27. Two sessions build this plan. A second agent session on the owner's Windows machine (w64devkit GCC 16.1) opens pull requests against the integration branch as well. Each of its pull requests is verified on this machine before it merges: the gates of record on the pull request's head, then an independent review whose blocking findings a second agent tries to refute. Fixes go on the pull request's own branch as further commits. A step built here is listed for a run of the Windows battery in the same way. The first verification, of PRs #100 to #103, is recorded in the two status tables.
28. 1A.3, where spec 1A is silent on a damaged `recent.json` and on the POSIX environment. Reading the recent list can neither stop the app from starting nor block it: `RecentFiles::load` opens only a regular file, lets no exception out, keeps the valid entries of a partly valid list, and returns an empty list for anything else. `recent.json` is replaced only when the path is absent or a regular file; a directory, FIFO or other object at that path is left alone and the list stays in memory for the session. A relative `XDG_STATE_HOME` is ignored, as the XDG Base Directory specification requires, and a relative or empty `HOME` gives no default state folder. A recent entry whose file is gone is reported and dropped before the save prompt and before any before-replace hook runs, so a stale entry never asks the user to save first. Provisional, for the owner to confirm.
29. 1A.3, a change outside spec 1A's change table, accepted. On Windows `main.cpp` builds the argument list from `GetCommandLineW` through `parseWindowsCommandLine`, so `--state-dir` and `--open` accept paths outside the ANSI code page; the POSIX side keeps `parseArgs(argc, argv)`. The spec asked for `_wgetenv` for the same reason and missed the command line.

Added 2026-11-24 (the split between the two sessions, and the web app):

30. Claiming a step. Before a session starts a step, it fetches the integration branch, sets the step's State in the status table to `IN PROGRESS` with the session's name and the date, and pushes that. A session does not start a step that another session has claimed. `RESERVED` holds a row for the named session until that session claims or releases it. The reason: the two sessions built 1A.3, 2B.2b and 2C.3b twice. The split the owner agreed on 2026-11-24: the Linux session builds 1C.3, 2B.4, 2C.4 and P5, and the Windows session builds 1A.4, whose autosave lock and recovery need Windows to execute. The Linux session also claims 1B.1, because 2B.4 calls its `markUserEdit`, and 1C.4, which follows 1C.3 on the same lane and adds the VTK check that ruling 3 left out of test 10.
31. Web-only steps are on hold. The owner said on 2026-11-24 that the web app is likely to be retired, because parity with the native app costs more than it returns. That is a stated direction and not yet a decision. Until the owner decides, no session starts a step whose only output is web code: 1A.5, 2A.5, 2F.7 and the web half of 2B.6 (the release note, ledger lines and manual pass of 2B.6 are not held). The ruling that 1A.5 stopped on, how the web dirty check treats React Flow's view-state keys, is not made. D-E17-2 and D-E18-8 stand as written until the owner amends them. Retiring the web app would also remove the web gate, the tolerance gate on its goldens and the re-minting of the 48 expected files on win32/node24; that needs a dated amendment in `docs/PLAN-v2.md` and is the owner's to make.

Added 2026-11-24 (wave 6: 1B.1, 2B.4, 1C.3, 1C.4, 2C.4 and P5, PRs #104 to #109):

32. 1B.1, accepted with its header. `RestoreReport` sits in `app_state.hpp` and not in the private `edit_history.hpp`, because `undoEdit` and `redoEdit` return it to the shell. `editHistoryStats()` is the accessor for the spec's `EditHistoryStats`. Both are in E17-F1. Two interim behaviours follow from the split of spec 1B into steps. Until 1B.4, `physicsChanged` is true for any change of the graph or ambient by value, so undoing a part move marks results stale. Until 1B.5, the shell still opens the plate transaction every frame in every view, and that transaction is now the document transaction: a marked Builder edit becomes a step that only Plate Lab's undo reaches, with no notice. This is accepted on the integration branch only. No part of 1B merges to main before 1B.5, and the manual undo walk-through (test 11) waits for it. Carried to 1B.5: `canUndo()` is true while the open transaction holds only a revision bump with no change in value, and undo then does nothing, as `canUndoPlateEdit` always could. Carried to 1B.4, which owns restore and staleness: `applyLoadSources` and `storeSourceBodies` in `loadmap.cpp` mirror the load total into the linked cold plate through `updateNodeData`, which marks, so a Plate Lab load edit is labelled "Edit cold plate". A derived writer must not mark, so that mirror gets a path that does not.
33. 1C.3 and 1C.4, the VTK stamp. The legacy VTK format has one title line of at most 256 characters. `temperature_field.vtk` carries the release line (app version and commit), the input hash and `units=m,C` there, and not the engine version, the mesh line, `inputs_current` or the export time. Accepted: the commit fixes the engine version, `DIMENSIONS` and `SPACING` give the mesh, and the file's bytes depend only on the result and the build. The overview sentence of this kickoff is corrected to match. Carried to 1C.5, which exports from the window, where a result can be stale: D-E17-8 binds the VTK file too, so the title of a stale result gains the token `inputs_current=false` and the title of a current one is unchanged; and when a title would pass 255 bytes the release line is shortened, never the hash or the units token. Also carried to 1C.5: the sentence "Every file starts with a stamp" under "What the user gets" in spec 1C is true of the CSV files only. For the owner: on Windows `--export-dir` goes through the ANSI code page, like every flag except `--state-dir` and `--open` (ruling 29), so a folder name outside it fails.
34. P5, accepted. The [F] read covered the six filters against the double-double code each one short-cuts, and the derivation of every bound: the error model, the thirteen axes of the triangle and box test, the slab test, the four margins of the ray and triangle test, the prune and child-order tests, and the two lower bounds that let the nearest-normal search skip a triangle. A filter decides a comparison or skips work whose result would change nothing; it never produces a published value, and query counts are taken before each filter, so `triangleQueries` is unchanged. The identity evidence: the probe of 2,394 preparations and the corpus of 535 records are identical with the filters on and forced off, and `plate::adaptive_geometry` now holds an on and off identity case that also requires every filter to both decide and fall back. The evidence entry's "503 of 503" comparison was superseded by the 535-record run and cannot be reproduced from the harness as it stands. Costs accepted: 176 bytes more per triangle, about 35 MB at the budget of 200,000 triangles, and a test-only switch whose counters stay in the shipped library (the filters and their counters together take 0.8 percent of profile samples). Measured here against the old plain-double code: geometry preparation falls from 2.9 to 6.3 times its cost to 1.3 to 1.9 times, and the two whole automatic runs measured fall from 1.45 and 2.07 times to 1.05 and 1.17 times. The Windows timing is not measured. `AdaptivePlateField::algorithmVersion` stays `adaptive-hmm-0.1.1`.

Added 2026-11-24 (wave 7: 1B.3 stopped on its brief's stop rule):

35. 1B.3, the settle on restore derives lines and never re-routes. Spec 1B has a restore run `settleWorkshop` without `syncToGraph`. That pass also regenerates every auto-routed tube for the graph as it stands, and acceptance test 1 then cannot pass as the spec words it. Deleting `demo1-cond` breaks the loop, so the deck heights of the two auto-routed tubes that remain fall to the default; the redo's settle re-routes them (waypoint height 0.41 m and 0.47 m to 0.35 m, line lengths 1.2478 m to 1.1278 m and 2.0885 m to 1.8485 m), and the redone state no longer serializes to the bytes saved at S1. The same pass would mark results stale on a layout-only undo whenever an entry holds routes that a Builder edit left stale, and a save made with Workshop closed would read dirty after undo and redo. Ruling: a restore reproduces the routes its entry holds. `RouteSyncArgs` gains `regenerateAutoRoutes`, default true, and the restore's settle passes false: for each routed edge it derives the line from the restored route and the current port poses, and writes it only when it differs from the edge's line. That keeps the spec's reason for the settle, a line that matches its route in every restored entry. Auto-routes that a Builder edit left stale stay stale until Workshop next mounts and its per-frame sync regenerates them, as before 1B. Acceptance tests 1, 2 and 5 stand as the spec words them, and 1B.4 inherits this settle unchanged. `tubes/routeSync.hpp` is an [F] contract header (N8.0), so the new member gets an E17-F1 row. Not verified: no window was driven.
36. 1B.2, accepted. Its header change is one private member, `docGeneration_`, recorded in E17-F1. Carried to 1A.4: `serializeDesign()` is `const`, and it now advances that counter as well as patching the backing document, so the autosave writer serializes on the UI thread and hands the bytes to its worker; a serialize on another thread would race with the history. Carried to 1B.3, done there: tests 1 and 2 take S0 after the settle helper, as the spec words them. Not tested: a restore that erases a top-level `workshop` key puts it last in the file when a later save writes it again, which is where `serializeDesign` writes that section anyway.
37. 1B.3, accepted. It is built on ruling 35: `settleWorkshopRoutes` passes `regenerateAutoRoutes = false`, and with the flag forced to true the four checks of test 1 and the two checks added for the ruling fail, so the ruling's test is not empty. `tubes/routeSync.hpp` is in E17-F1. Test 7's redo check compares routes and transforms and not the graph, because the test's fake writeback never delivers a gesture's line. Carried to 1B.6: a stale comment in `app_state.hpp` still says 1B.3 "adds the workshop slice". Not verified: no window was driven, so whether a Workshop part drag always ends in one commit is checked only through the headless interaction machine.
38. 1B.4 and 1B.5, accepted. 1B.4: the [F] read covered `restoreFromHistory`, `physicsKey` and the load mirror. The plate is restored first, and the graph slice is written back after any plate restore, so the restored graph is the target's whatever the mirror derived. Staleness is decided once, from the physics key before the restore against the key after the settle, or from a plate change. `app_state.hpp` changed in comments only. Ruling 32's carried item is done: `mirrorPlateTotalToLinkedColdPlate` in `loadmap.cpp` makes `updateNodeData`'s writes without its mark. Recorded for the review that runs with 1B.6: if a restore's settle rewrote a line back to the value it had before the restore, the physics keys would be equal while `setEdgeLine` had advanced both revisions and set `cycleStale`; no test reaches this. Carried to 1B.6: the STORE RULE banner in `loadmap.hpp` still says the mirror goes through `updateNodeData`, and the mirror repeats the body of the private `invalidateGraphInputs` by hand. 1B.5: `chrome_state.hpp` gains `undoNotice` and `undoNoticeUntil`, and `builder_view_model.hpp` gains `builderEditRestored`; both are in E17-F1. The [F] read added one commit (`556c44b`): the notice is cleared when a later undo or redo acts on a step made in the current view, where before it could name the wrong step for up to 4 s. Ruling 32's interim behaviour ends with this step: the shell has one document transaction, and undo and redo act in every view. Recorded, accepted: while a mouse button is held or a text field has focus, the Edit menu's label can still show ruling 32's step that changes nothing, and no undo can act in those frames; test 8's demo-replace case repeats the three calls `openWindowDemo` makes, because a `libs/app` test cannot link the shell. Not verified: acceptance test 11, the manual undo walk-through, and any drive of the Edit menu, the shortcuts or the notice in a window.
39. 1C.5 and 1D.4, accepted. No [F]-owned header changed in either. 1C.5 builds `ui/export_menu_model` (`ExportMenuItem`, `exportMenuEntries`, `exportDefaultFileName`, `exportStampFor`); `exportStampFor` is the one place that decides `inputs_current` for a menu export. It was built beside 2E.2 and still applies the revision rule to cycle and plate items. E18 ruling 38 adds step 2E.2b, which switches it to 2E.2's fingerprint rule. Carried to 2E.2b: when `plate.result` is a loop station whose own plate result has `ok=false`, the menu tooltip says the plate run failed and to run the plate simulation again, although the user ran a loop; test the loop-station case first. Recorded, accepted: `exportFieldVtk` builds the whole file before the save dialog opens, so a large Adaptive result pauses the window and the work is lost on Cancel (to be judged in the walkthrough); `fieldVtkTitle` cuts an over-long title at a byte offset, which the compiled release line never reaches. 1D.4 adds tests 5, 6 and 7 and tightens the `e16_defaults` exit band to the value this machine gives. Carried to 1D.2: (a) in `e16_defaults_test.cpp` the test 7 checks sit inside `if (input->channels)` and `if (result.channels && result.adaptive)`, so they are skipped, not failed, if the Waterblock template loses its channels; make each absence a failure. (b) In `plate_import_test.cpp` the quads of `putBox` wind every face inward, and real exporters wind outward; wind them outward, since the test calls the file SolidWorks-style. Not verified, for the Windows machine: that a file written from the menu equals the file the command line writes, byte for byte (the claim rests on the shared builders and on the stamp fields); the Windows value of the 1D.4 exit rise; and everything the two evidence entries list.
40. 1D open question 2, decided provisionally under ruling 8: the GitHub fallback for the two guide links targets `blob/main`, as the spec's table gives it. Reason: the fallback is used only when the guide is missing beside the executable, and it must always resolve. A packaged build opens its own copy of the guide (1D.5 ships it), and that copy matches the build. A release-tag link is correct only if a tag of that exact name is published for every release, and `scripts/native/release.ps1` creates no tag today, so such a link could open a page that does not exist. If the owner wants tag links, two things are needed: the release cut publishes the tag, and `ui/help_links.cpp` builds the URL from the release name for a released build and keeps `blob/main` for a development build. Only the URL strings and one assertion in `help_docs_test.cpp` change. For the owner to confirm or amend.
41. 1C.6, accepted. No [F]-owned header changed. The step vendors `stb_image_write` v1.16 at upstream commit `a570af1f` under `native/third_party/stb`, with `LICENSE`, `UPSTREAM.md` and an entry in `native/third_party/MANIFEST.json`; the directory is a SYSTEM include for the one unit that compiles it. The reviewer checked the SHA-256 values of the pinned file. The [F] read checked the upstream history on 2026-11-24: upstream is at v1.19 (2026-11-19) and commit `91adb0ae` is in it, as `UPSTREAM.md` says. For the owner: spec 1C names v1.16. The later versions fix a memory leak after a failed PNG allocation and add image-size validation; image sizes here are bounded by the window's framebuffer. Stay at v1.16, or say so and a later step moves to v1.19. The merge. 2E.2b and 2E.3 merged first and three files conflicted (the app README, the header comment of `export_menu_model.hpp`, `export_tables_test.cpp`); both sides had appended at the same place and both are kept. 1C.6 and 2E.2b were built side by side, so the merge commit (`1bf225e`) also joins them, as the 1C.6 review carried: a retained `lastCompletedResult` in an image export reads `inputs_current` by `fingerprintInputsCurrent`, as `plate.result` does. Three checks of `imageModelChecks` pinned the revision rule with a made-up hash and failed on the merged tree; they now take the current-state fingerprints, and three cases cover a retained result that is current, not current, and without a ledger entry. Accepted in the step: the viewport rectangle is recorded where `window_app.cpp` begins the child window, so `plate_viewport.cpp` is unchanged; `exportImageEntries` sits beside `exportMenuEntries`; the footer adds `inputs_current: false` for a stale result and wraps in a narrow viewport; the PNG is encoded before the save dialog opens. Not verified, for the Windows machine, and the first of these matters most: the swapchain copy itself has not run anywhere. No test here drives the capture (`gpu::window_lifecycle` covers the window and the swapchain, not the copy), so the first real capture is the walkthrough. Also: the File > Export clicks, HiDPI crops where the framebuffer scale is not 1, the footer over the legend at 100, 125 and 150 percent scaling, `run-gpu-gates.ps1`, and the `_WIN32` branches at run time.
42. 1D.2, accepted. No [F]-owned header changed. It was built by a Sonnet agent without a separate brief, the first step done so (see the token measurement in ruling 43). The first review found no blocking defect and escalated 1D open question 2, which ruling 40 decides. The [F] read covered the opener in `win32_dialog.cpp`. `planOpenExternal` accepts an http or https URL that has a host and only URL bytes, or an existing file strictly below the executable's directory, compared part by part, with no `..`; everything else is refused. On Linux the target is the one argument of `xdg-open`, started by `fork` and `execvp` with its standard streams on `/dev/null`; on Windows it is the one file string of `ShellExecuteW`. No shell parses it, and a target cannot start with `-`, since it is a URL or an absolute path. Fixed after review: the opener's child process inherited every descriptor of the app that was not close-on-exec, which would have kept a session lock held after the app exits (D-E17-12's lock for 1A.4); the child now closes everything from 3 up, and a test checks it. Accepted: beyond the names the spec gives, the header declares `OpenPlan`, `planOpenExternal`, `fileExists` and the Linux seam `openExternalWith`, so the decision is tested without opening anything; symbolic links below the executable's directory are not resolved. Recorded: `openExternal` waits up to 1.5 s on the UI thread for the opener's exit status, so a Help click can freeze the window that long where the opener runs a browser in the foreground; to be judged in the walkthrough. `execvp` is called between `fork` and exec, which glibc supports without allocating. Carried to 1D.1: make the check in `help_docs_test.cpp` that each `template=` file exists under `.github/ISSUE_TEMPLATE` unconditional. Carried to 1D.3: the same for each `localFile` under `docs/user`. Until then each check runs only when its directory exists. The two test corrections of ruling 39 are in this step as their own commit (`2645c14`). Not verified, for the Windows machine: `ShellExecuteW` at run time, the Help menu on screen, the Open link window, and test 9, which is the owner's.
43. How the build is run, changed on 2026-11-24 after measuring token use over 218 subagents; the same text is E18 ruling 41. Measured at API list prices: Opus subagents were about 79 percent of the session, the orchestrating session 18 percent and Sonnet subagents 3 percent. An Opus build at high effort was the largest item, about 6 dollars each; a first review about 1.70; a later review 0.90; an Opus brief 4; a Sonnet build under 1. Changes, in `build-wave.js` on the build machine: effort is set per step (medium for UI, CLI and documentation steps; high for solver, concurrency, persistence and contract-header work); a fix round with no blocking finding goes to a Sonnet agent; a follow-up review runs at medium effort and reads only the commits since the round before; a Sonnet step with an explicit spec gets no separate Opus brief; a wording or comment problem is a note, not a finding that forces a fix round; one wave runs at a time. First wave under the new settings (wave 14, 20 agents, 7 steps): about 26 dollars, against 42 to 65 for earlier waves, with every step approved. It is one wave, two of its lanes were reviews only, and the steps differ in size, so this is an indication and not a measurement of the saving. One gate rule is corrected with this. The web gate was run only when `src/`, `validation/`, `scripts/` or the package files changed. Web tests also read these native files: `native/third_party/MANIFEST.json`, `native/apps/cryostudio/ui/platelab/controls_panel.cpp` and `plate_panel_model.cpp`, `native/libs/app/src/app_state.cpp` and `units.cpp`, `native/libs/coupled/src/coupled.cpp`, `native/libs/plate/tests/jet_seam_test.cpp` and `jet_chf_test.cpp`, and `native/tests/fixtures/modules/voxelize/voxelize-oversized-grid.json`. Several earlier merges changed `app_state.cpp` without a web gate run. The web gate on the wave 14 tree passed (2070 tests, all 48 goldens match), which covers every one of those changes as they stand now. From here the web gate also runs when a merge changes one of the listed files.
44. The saving that ruling 43 reported is corrected. Wave 16 was the first wave under the new settings that can be compared with the earlier ones: seven full Opus builds, 24 agents, every step approved. It cost 51.3 dollars at API list prices, about 7.30 a step against 9 to 10 before, so about a quarter less and not half. A build averaged 5.06 dollars (1.92 to 8.30, the highest at high effort), a first review about 1.70, a follow-up review 0.31 and a Sonnet fix round 0.22. The phase-2 adversarial review (ten Opus agents) and the one step of wave 17 ran together and count as one wave.

## Milestones

Each line is one build step, one branch named `agent/e17/<step-id-lowercase>-<short-slug>` (see the branch table below) and one pull request into `agent/e17-e18-integration`. The tests named are the spec's acceptance tests, numbered as in the spec. Tests listed first are the ones the spec's build step names; tests after "also" are this kickoff's mapping of the spec's "Acceptance tests" section onto the step that builds the code they test. "Needs" gives the spec's ordering sentences for the step; within one spec the steps land in number order, as the Software plan's lanes run them, and the cross-lane waits from the Software plan are in the lane table below. A step is done when its tests pass, the local gates pass against the baseline, and its status row carries the command output. Stop and report if the spec and the code disagree.

[O] marks steps judged clearly beyond [S]: 1A.2 (the deferred-action and close-interception control flow that every later replace path hooks into), 1A.4 (a background writer, a cross-process lock and crash recovery), 1B.1 (the history core every view relies on), 1B.2 (byte-exact document restore), 1B.4 (solve publication and staleness after undo), 1C.1 (build identity plus a token-keyed run ledger that 2E reuses) and 1C.6 (Vulkan swapchain capture that only a manual script checks).

### α — 1A Save prompt, Save As and autosave ([spec](specs/1A-save-prompt-save-as-and-autosave.md))

- [x] [S] 1A.1 — Document key and newDesign in AppState — Export `buildNodeObject` and `buildEdgeObject`, add `graph_io::graphKey`, `plateDocumentKey`, `workshopSectionToOjson`, the value-based dirty members, `resetForDocumentReplace` and `newDesign`, with no UI change; its `app_state.hpp` diff goes in E17-F1. Tests: `app::document_revision` (1 dirty is value-based, 2 every mutation family, 3 newDesign drops in-flight work). Needs: nothing.
- [x] [O] 1A.2 — Prompt, title, New, Save As, Exit, demo, lifecycle hooks — `document_session` with `PendingAction` and the three lifecycle hook lists, GpuWindow title and close hooks, deferred actions and the save prompt, the draft-pending check, `openWindowDemo`, and the File menu in the agreed order with an Export slot. Tests: `cryostudio::window_startup` (4), `cryostudio::window_staging` (5) and the close cases of `gpu::window_lifecycle` through `--simulate-close-at` (9); also `cryostudio::document_session` prompt, title and hook cases (6, 7). Needs: 1A.1. The spec says it merges before 1B's Edit menu and 1C's Export submenu.
- [x] [S] 1A.3 — Recent files and state dir — `recent.json` with 10 entries, the Open Recent submenu, `--state-dir`, and the `_wgetenv` lookup of the default state folder. Tests: none named by the step; also the recent-list part of `cryostudio::document_session` (6) and the `--state-dir` cases the change table adds to `cryostudio::cli_options`. Needs: 1A.2.
- [ ] [O] 1A.4 — Autosave and recovery — the scheduler on the D-E17-1 interval, the writer worker and its delete ordering, the session lock and meta file, the startup scan and the Recover, Discard or Later modal, with a log line per autosave. Tests: a serialize timing on the largest validation design with geometry, recorded before merge; also `cryostudio::document_session` autosave, orphan and delete-during-write cases (8) and the recovery cases of `gpu::window_lifecycle` (9). Needs: 1A.2, 1A.3.
- [ ] [S] 1A.5 — Web minimum — `src/store/documentBaseline.ts`, TopBar confirms before the file picker and a demo, and a `beforeunload` guard in `App.tsx`. Tests: `src/store/documentBaseline.test.ts` (10) and `npm run gates:web`. Needs: nothing.
- [ ] [S] 1A.6 — Docs, ledger and manual pass — the cryostudio README, the combined "document state" rule block in `CLAUDE.md` mirrored byte for byte in `AGENTS.md` in one commit, the dated `docs/PLAN-v2.md` amendment, the release-notes entry, and the manual script. Tests: the thermal engineer walk-through (11, manual GUI). Needs: 1A.1 to 1A.5.

Gate α: all six steps merged into the integration branch; 1A's tests 1 to 10 pass here, with the recovery and lock cases executed against the POSIX implementation D-E17-12 requires and the `_WIN32` branches compile-checked; the native battery matches the baseline; `gates:web` passes for 1A.5; 1A.1's E17-F1 row is filled; the 1A.4 timing is recorded. The manual walk-through (test 11) stays outstanding for the owner's Windows machine until run.

### β — 1B Undo and redo in every view ([spec](specs/1B-undo-and-redo-in-every-view.md))

- [x] [O] 1B.1 — History core with graph, ambient and plate slices — `DocumentHistory` and `DocumentSnapshot` in new `edit_history` files, `markUserEdit` in the AppState mutators and the three apply methods, commit and restore, the history serial, the bounds, and the plate wrappers; its `app_state.hpp` diff goes in E17-F1. Tests: `app::edit_history` graph cases (3 rewire onto an occupied port, 4 coalescing, 8 bounds and serial without its demo-replace part), and `app::geometry_document` and `app::app_state` green with no edit (part of 10). Needs: nothing; the spec says "No 1A prerequisite".
- [x] [O] 1B.2 — Document subtree preservation — `docGeneration_`, a copy-on-change doc slice and write-back on restore, so an undone delete returns the node at its old index with its unknown keys. Tests: `app::edit_history` byte-equality with a save between edit and undo (1) and undo to the save point reads clean (2). Needs: 1B.1 and 1A.1 (`documentDirty`); test 2 also uses 1A's save path and `afterDocumentSaved`, which land in 1A.2.
- [x] [S] 1B.3 — Workshop slice and settled lines — the workshop slice, explicit marks in `interaction.cpp` and `tube_inspector.cpp`, and a synchronous settle on restore. Tests: `app::interaction` gesture cases (7) and the `app::edit_history` settled-line case (5). Needs: 1B.1.
- [x] [O] 1B.4 — Restore order and staleness — `RestoreReport`, plate-first restore order, the physics key against the layout key, and explicit revision bumps, so a layout undo leaves results and running solves alone. Tests: `app::edit_history` solves after layout and physics undo (6). Needs: 1B.1 and 1A.1 (`graph_io::graphKey`).
- [x] [S] 1B.5 — Shell integration — the Edit menu with labelled Undo and Redo, the three shortcuts in every view, a flush before each marked commit, the restore lambda, `builderEditRestored` and the cross-view notice. Tests: `cryostudio::builder_view_model` (9), the replace-boundary case of `app::edit_history` (8), and the manual undo walk-through (11). Needs: 1A.2 (File menu and replace hooks), 1A.1 (`newDesign`) and 1B.1 to 1B.4. The spec says it merges after 1A and before 1C's Export submenu (1C.5) and 1D.
- [ ] [S] 1B.6 — Docs and [F] review — the README "Editing and undo" section, the dated `docs/PLAN-v2.md` amendment, and the `markUserEdit` sentences inside 1A's combined `CLAUDE.md` and `AGENTS.md` block; the E17-F1 adversarial review runs with this step. Tests: no acceptance test; the review's findings are fixed or recorded. Needs: 1B.1 to 1B.5 and 1A.6 (the rule block).

Gate β: all six steps merged; 1B's tests 1 to 10 pass here; the native battery matches the baseline; the 1B rows of E17-F1 are filled and reviewed; the adversarial review has run and its findings are fixed or recorded. The manual walk-through (test 11) stays outstanding for the owner's Windows machine until run.

### γ — 1C Export menu: tables, images and fields ([spec](specs/1C-export-menu-tables-images-and-fields.md))

- [x] [O] 1C.1 — Stamp plumbing — CMake defines `CRYO_GIT_SHA` before `apps/cryostudio` and adds `CRYO_APP_VERSION`, `release.ps1` passes it, and the step adds `build_info`, `fnv1a64.hpp`, the `MeshEncoding` parameter, `submissionFingerprint`, `engineStamp`, `knownEngineVersions` and the token-keyed run ledger in `WindowAsyncController`. Tests: `cryostudio::export_stamp` (1, 2), `cryostudio::window_async_controller` (3), and the existing plate dump ctests byte-unchanged. Needs: nothing.
- [x] [S] 1C.2 — CSV builders — `cryo/app/csv_format.hpp` in libs/app, the five `export_tables` builders, the named sensible-phase row helper in `results_panel_model`, and `transientCsvColumns` in °C with the stamp. Tests: `app::csv_format` (4), `cryostudio::export_tables` (5), `cryostudio::transient_results_model` (6). Needs: the spec says "No prerequisite", but the stamp lines and the transient stamp come from 1C.1, which lands first in lane 3; this kickoff treats 1C.1 as a prerequisite and records the gap under "Not verified".
- [x] [S] 1C.3 — Headless twin — `--export-dir` and `--export-time` on `--run-plate`, `--run-plate-loop` and `--run-cycle`, exporting through the same builders, with the README flag rows. Tests: `cryostudio::cli_options` (9), `cryostudio::export_e2e_plate` (10), `cryostudio::export_e2e_cycle` (11). Needs: the spec says "No prerequisite", but the step exports through 1C.1's stamp and 1C.2's builders, and the `temperature_field.vtk` check in test 10 needs 1C.4, which the Software plan runs after 1C.3. This kickoff treats 1C.1 and 1C.2 as prerequisites; 1C.3 either lands after 1C.4 or records that check as not yet executable.
- [x] [S] 1C.4 — VTK writer — legacy binary VTK, `STRUCTURED_POINTS` for uniform results and `VTK_VOXEL` cells for adaptive ones, written by the CLI as `temperature_field.vtk`, with coordinates in metres under D-E17-6. Tests: `cryostudio::export_field_vtk` (7). Needs: the spec says "No prerequisite", but the VTK title uses 1C.1's release line, so this kickoff treats 1C.1 as a prerequisite.
- [x] [S] 1C.5 — File > Export menu — the Export submenu after Save As, with enable rules, tooltips, dialogs and writes for the CSV, VTK and transient items. Tests: no automated test is named for this step; the engineer walkthrough (12) covers it. Needs: 1A.2 and 1B.5 (merge order) and 1C.1 to 1C.4.
- [x] [O] 1C.6 — PNG capture (own PR) — vendored `stb_image_write` 1.16 with its license entries, `TRANSFER_SRC` on the swapchain, the copy between two barriers, `vk_buffers`, a format-aware crop, the footer, and the two PNG menu items. Tests: `cryostudio::png_write` (8) and the engineer walkthrough (12). Needs: nothing for the capture plumbing; 1C.5 for the menu items.

Gate γ: all six steps merged; 1C's tests 1 to 11 pass here; existing `--dump-*` output is byte-identical to the baseline on this machine and no golden expected file changes; the native battery matches the baseline; the stb license entries are in place. The engineer walkthrough (test 12) and the Excel list-separator check (D-E17-5) stay outstanding for the owner until done.

### δ — 1D Guides and feedback forms ([spec](specs/1D-guides-and-feedback-forms.md))

- [ ] [S] 1D.1 — Issue forms — the two forms and `config.yml` under `.github/ISSUE_TEMPLATE/`, with the vitest form checks. Tests: issue-form structure in `src/docs/userGuides.test.ts` (4), and both forms appearing on the New issue page once on the default branch. Needs: nothing in code; the owner's labels and the D-E17-9 check before the forms ship.
- [x] [S] 1D.2 — Help menu, opener, About release line — the `ui/help_links` table, `openExternal` and `executableDirectory`, the Help items, the Open link fallback window, and the About release line with "Copy release line". Tests: `cryostudio::help_docs` table, target, release-name and release-line cases (1); also the `gpu::window_lifecycle` build smoke (8). Needs: 1C.1 (`build_info::releaseLine()` and the version wiring). The spec says it merges after 1A's File menu (1A.2), 1B's Edit menu (1B.5) and 1C's Export submenu (1C.5); the Software plan's fixed menu order also puts it after 1C.6.
- [ ] [S] 1D.3 — Guides and README (after 1A, 1B and step 2 merge) — `docs/user/getting-started.md` and `docs/user/solidworks-export.md` with labels as 1A and 1B left them, the README links, the `help_docs` label check and the vitest word and link checks. Tests: guide labels exist in native sources (2) and guide length, links and README (3). Needs: 1A, 1B and 1D.2.
- [x] [S] 1D.4 — Importer and Waterblock pins — `plate_import`, `plate_panel_model` and `e16_defaults` assertions; run `e16_defaults` once and tighten the exit band to the measured value plus or minus 0.02 K. Tests: `cryostudio::plate_import` (5), `cryostudio::plate_panel_model` (6), `cryostudio::e16_defaults` (7). Needs: nothing.
- [ ] [S] 1D.5 — Packaging and release notes — `release.ps1` copies `docs/user` into the package, the `RELEASE.json` note is reworded, and the release-notes entry is added. Tests: one full local release lane run, which needs the owner's Windows machine. Needs: 1C.1 and 1D.3.
- [ ] [S] 1D.6 — New-user run-through — the owner's named tester follows the getting-started guide from the release package; the [S] work is fixing the guide from the tester's report. The run-through itself is the owner's and is never marked done by an agent. Tests: new user solves a plate from the guide (9). Needs: a release cut after 1A, 1B and 1C land, 1D.3, 1D.5 and the named tester.

Gate δ is gate 1, below.

### Platform track — Linux aarch64 (D-E17-12)

- [x] [O] P1 — Curved-section crossing orientation — fix the `plate::adaptive_channels` failure. In the `sectionAt` lambda of `curvedCenterline` (`native/libs/plate/src/adaptive_channels.cpp`), each crossed triangle edge is ordered by vertex id and interpolated from the lower-id endpoint. Two crossings on one ruled wall can then differ by 1 ulp, and the convexity check rejects them, because its tolerance covers the rounding of the turn product and not error in the points. Orient each crossed edge by its axial coordinate, with the id as the tie-break, so collinear crossings are bit-identical in any `long double` format. Add a test that a truly concave section is still refused, if one can be built. The solver change is reviewed by [F]. Tests: `plate::adaptive_channels` and the whole battery. Needs: nothing. The diagnosis is in the status table's evidence log.
- [x] [O] P2 — `long double` and epsilon audit — list every use of `long double`, and of a tolerance scaled by `numeric_limits<long double>::epsilon()`, under `native/libs`. Classify each as independent of the type's width or dependent on it, then fix or record each dependent one. `adaptive_geometry.cpp` is the known case. Needs: P1.
- [x] [S] P3 — Linux build and gate documentation — `native/README.md` and the Commands section of `CLAUDE.md`, mirrored in `AGENTS.md`, gain the Linux commands for the `dev-linux-gcc` preset beside the PowerShell ones. Needs: P1.
- [x] [S] P4 — mingw-w64 cross-compile check in the repo — add the cross toolchain file and a compile-only configure preset, so any Linux machine can compile the `_WIN32` branches. Needs: nothing.
- [x] [O] P5 — Filtered predicates for the Adaptive geometry — in ray casting, the nearest-normal search and `triangleBox`, decide in `double` with a static error bound and fall back to double-double only when the bound does not decide. Every published value and every acceptance decision stays bit-identical to the unfiltered code, shown by the P2 audit's hash harness over its corpus and probe. Report preparation time before and after against the plain-`double` build. Tests: the whole battery, plus the hash comparison. Needs: P2. Added by [F] ruling 24.

Gate P: the native battery passes on this machine with no exception, and P2's list has no dependent item that is neither fixed nor recorded.

## E17-F1 — contract header changes

The [F]-owned contract headers are `native/libs/app/include/cryo/app/app_state.hpp`, `native/libs/app/include/cryo/app/graph_types.hpp` and `native/libs/core/include/cryo/types.hpp`. A step that changes one of them keeps its implementing tier, but it appends one row per header to the table below in its own pull request, and the top-tier model reviews that diff before the step merges. The reviewer fills the Reviewed column with the reviewer, the date and the verdict. Rows are append-only. From the change tables, phase 1 expects rows from 1A.1 and from 1B (both on `app_state.hpp`); no phase-1 spec lists a change to `graph_types.hpp` or `types.hpp`.

The [F] model also mentors any [S] or [O] agent that is stuck after two attempts. The stuck agent files a stuck-report (what it tried, the failing test, its hypothesis), and the mentor amends the step or takes it over, recording the change in the status table.

| Step | Header | Declarations added or changed | Reviewed |
| --- | --- | --- | --- |
| 1A.1 | `native/libs/app/include/cryo/app/app_state.hpp` | Public, in `AppState`: `std::string documentKey() const`, `void markDocumentSaved()`, `void markDocumentUnsaved()`, `bool documentDirty() const`, `void newDesign(PlateCreationPolicy creationPolicy)`. Private: `std::optional<std::string> savedKey_`, `std::weak_ptr<const TriangleMesh> savedGeometry_` and `bool savedHadGeometry_` (the last two are not in the spec; they stop a recycled mesh address from reading clean), and `void resetForDocumentReplace()`. Rule added after review: a freshly constructed `AppState` reads clean (the constructor ends with `markDocumentSaved()`), so `documentDirty()` is false at launch and agrees with `newDesign`; `markDocumentUnsaved()` still reads dirty until the next `markDocumentSaved()`, and `savedKey_` is empty only after `markDocumentUnsaved()`. No existing declaration, default or include changed. | [F] 2026-11-17: accepted, including savedGeometry_ and savedHadGeometry_ beyond the spec (guard against a recycled geometry address) and the clean-on-construction rule |
| 1A.2 | `native/apps/cryostudio/ui/chrome_state.hpp` (marked [F]-owned in its own header comment) | In `ChromeActions`: `onNewDesign`, `onSaveDesignAs`, `onOpenRecent(const std::string& path)` and `bool modified`, as spec 1A's change table lists. Comments on `onSaveDesign` and `onLoadDesign` updated. | [F] 2026-11-17: accepted. |
| 1B.1 | `native/libs/app/include/cryo/app/app_state.hpp` | Namespace scope, new: `struct EditHistoryStats` (captures, keyBuilds, jsonComparisons, unchangedCommits, undoDepth, redoDepth, geometryBytes, otherBytes) and `struct RestoreReport` {`plateChanged`, `physicsChanged`, `label`, `view`}, the latter here rather than in `edit_history.hpp` so callers read `undoEdit`'s return type. Forward declaration `struct PlateEditHistory;` replaced by `struct DocumentHistory;`; `#include <cstddef>` added. Public, in `AppState`: `void beginDocumentEdit()`, `bool commitDocumentEdit()`, `void markUserEdit(const std::string& label)`, `bool hasPendingUserEdit() const`, `RestoreReport undoEdit()`, `RestoreReport redoEdit()`, `bool canUndo() const`, `bool canRedo() const`, `std::string undoLabel() const`, `std::string redoLabel() const`, `uint64_t documentEditSerial() const`, `EditHistoryStats editHistoryStats() const` (accessor name not in the spec). Doc comment on the `*PlateEdit` methods updated (now wrappers); their signatures and `PlateEditHistoryStats` unchanged. Private: `std::unique_ptr<PlateEditHistory> plateEditHistory_` replaced by `std::unique_ptr<DocumentHistory> history_` (always allocated), and `RestoreReport restoreFromHistory(bool redo)` added. | [F] 2026-11-24: accepted (ruling 32). |
| 1B.2 | `native/libs/app/include/cryo/app/app_state.hpp` | Private, in `AppState`: `mutable uint64_t docGeneration_{0}`, advanced by `serializeDesign`, `loadDesign`, `newDesign` and a history restore's write-back of the doc companion (the spec names `serializeDesign` and `loadDesign`). The comment on the document edit history block now describes the doc companion. No public declaration, default or include changed. | [F] 2026-11-24: accepted (ruling 36). |
| 1B.3 | `native/libs/app/include/cryo/app/tubes/routeSync.hpp` (its banner says N8.0 [F] contract) | In `RouteSyncArgs`: new member `bool regenerateAutoRoutes{true}`, with a comment; the banner's item 3 now says the regeneration is skipped when it is false. Native-only, no web twin. Every existing caller keeps the default, so their behaviour and every headless output are byte-identical. Built under [F] ruling 35: `settleWorkshopRoutes` (a restore's settle) passes false, so a restore reproduces the routes its entry holds and only derives lines. | [F] 2026-11-24: accepted; the member is ruling 35's (ruling 37). |
| 1B.4 | `native/libs/app/include/cryo/app/app_state.hpp` | Comments only; no declaration, default or include changed. `RestoreReport::physicsChanged` now says it is the physics key (`graph_io::graphKey` without positions, plus ambient) before against after the restore, that results go stale and both input revisions advance on it and on `plateChanged`, and that a layout-only restore bumps nothing. `undoEdit`'s comment gives the restore order (plate, then graph, ambient, workshop and doc slices, then the settle, then staleness once) and the same staleness rule. The document history block's list of derived writers adds the Plate Lab load mirror into a linked cold plate. | [F] 2026-11-24: accepted, comments only (ruling 38). |
| 1B.5 | `native/apps/cryostudio/ui/chrome_state.hpp` (marked [F]-owned in its own header comment) | In `ChromeState`: `std::string undoNotice` and `double undoNoticeUntil{0.0}`, beside `loadError` and `loadErrorUntil`, and a line in the banner comment describing them (the 4 s undo notice, display timing only). No existing declaration, default or include changed. | [F] 2026-11-24: accepted (ruling 38). |

- [ ] [F] Adversarial review before gate 1. It runs with step 1B.6, as the Software plan places it. It covers every row of the table above, 1A's value-based dirty rule (`documentDirty()` equals "serialized bytes differ from the saved bytes"), the lifecycle hooks, the undo step rule, and the "document state" block in `CLAUDE.md` and `AGENTS.md`. Findings are fixed or recorded ("Recorded, accepted: …") before gate 1 closes. A row added to the table after the review is reviewed the same way before gate 1 closes.

## Landing order and shared files

The Software plan runs three lanes, each one agent session at a time. E17 occupies lane 1 and the start of lane 3; lane 2 holds only phase-2 steps. A lane moves on as soon as its own step merges, and a gate does not hold the next step back.

| Lane | E17 steps, in order | Waits on the other lane |
| --- | --- | --- |
| 1, document and shell | 1A.1, 1A.2, 1A.3, 1A.4, 1A.5, 1A.6, 1B.1, 1B.2, 1B.3, 1B.4, 1B.5, 1B.6, 1C.5, 1C.6, 1D.2, 1D.3, 1D.5, release cut (owner), 1D.6 | 1C.5 waits for 1C.1 to 1C.4; 1D.2 waits for 1C.1 |
| 3, data and validation | 1C.1, 1C.2, 1C.3, 1C.4, 1D.1, 1D.4 | 1D.1 waits for the owner's GitHub labels |

1B.1 has no 1A prerequisite and may start earlier as a fourth session if the owner can review one. Lane 3 continues into the validation track and phase 2, which are not E17 work items.

Branches, one per step:

| Step | Branch | Step | Branch |
| --- | --- | --- | --- |
| 1A.1 | `agent/e17/1a.1-document-key` | 1C.1 | `agent/e17/1c.1-stamp-plumbing` |
| 1A.2 | `agent/e17/1a.2-save-prompt` | 1C.2 | `agent/e17/1c.2-csv-builders` |
| 1A.3 | `agent/e17/1a.3-recent-files` | 1C.3 | `agent/e17/1c.3-headless-twin` |
| 1A.4 | `agent/e17/1a.4-autosave` | 1C.4 | `agent/e17/1c.4-vtk-writer` |
| 1A.5 | `agent/e17/1a.5-web-minimum` | 1C.5 | `agent/e17/1c.5-export-menu` |
| 1A.6 | `agent/e17/1a.6-docs-ledger` | 1C.6 | `agent/e17/1c.6-png-capture` |
| 1B.1 | `agent/e17/1b.1-history-core` | 1D.1 | `agent/e17/1d.1-issue-forms` |
| 1B.2 | `agent/e17/1b.2-doc-preservation` | 1D.2 | `agent/e17/1d.2-help-menu` |
| 1B.3 | `agent/e17/1b.3-workshop-slice` | 1D.3 | `agent/e17/1d.3-guides` |
| 1B.4 | `agent/e17/1b.4-restore-order` | 1D.4 | `agent/e17/1d.4-importer-pins` |
| 1B.5 | `agent/e17/1b.5-shell-integration` | 1D.5 | `agent/e17/1d.5-packaging` |
| 1B.6 | `agent/e17/1b.6-docs-review` | 1D.6 | `agent/e17/1d.6-guide-fixes` |

Every step is one pull request into `agent/e17-e18-integration`. Nothing merges to main without the owner.

The menu edits in `native/apps/cryostudio/window_app.cpp` merge in a fixed order: 1A.2, 1B.5, 1C.5, 1C.6, 1D.2, and then 2E.6 in phase 2. Two changes to `window_app.cpp`, `native/libs/app/src/app_state.cpp` or `native/libs/app/include/cryo/app/app_state.hpp` never run side by side; they run one after the other. Before a step starts, its agent compares the step's files with the open pull requests. The specs list changes by file, not by step, so the following is this kickoff's reading of which steps touch those three files: `window_app.cpp` in 1A.2, 1A.3, 1A.4, 1B.5, 1C.2 (the transient export calls `transientCsvColumns`), 1C.5, 1C.6 and 1D.2; `app_state.cpp` in 1A.1, 1B.1, 1B.2 and 1B.4; `app_state.hpp` in 1A.1 and 1B.1. So 1C.2 in lane 3 does not run beside a lane-1 step that edits `window_app.cpp`, and 1B.1 as a fourth session does not run beside 1A.1.

The other shared files (`native/apps/cryostudio/CMakeLists.txt`, `native/libs/app/CMakeLists.txt`, `docs/PLAN-v2.md`, `docs/RELEASE-NOTES.md` and the cryostudio README) mostly gain lines, so their conflicts are resolved at merge. `docs/PLAN-v2.md` amendments stay append-only. `CLAUDE.md` and `AGENTS.md` change only together and byte-identical below the header line.

## Gate 1

The pass rule is the Overview's: a new user solves a plate from the guide in 10 minutes, the solve is converged, and the energy balance is within 1 %. 1D's acceptance test 9 adds that Mixed exit T reads 29.0 to 29.4 °C (28.0 to 28.2 °C at 40 g/s), that the guide opens from the package's docs folder, and that the filed issue's version line matches the About line and the export stamp. The gate also needs the adversarial review in E17-F1 closed, and δ's tests 1 to 8 passing here.

What gate 1 still needs from the owner:

- a named tester who has not used the app, on a PC checked first for a Vulkan driver;
- the release cut with `scripts/native/release.ps1` on the Windows machine, after 1A, 1B and 1C land, with the package carrying `docs/user`;
- the GitHub labels and the D-E17-9 settlement, so the tester can file the usability form;
- the run-through itself (1D.6) and the owner's reading of its result.

## Outstanding for the owner

- Confirm or amend the [F] rulings of 2026-11-17, above the milestones.
- After P1 and P2 merge, run the native battery on the Windows machine. P1 can move curved-channel section points by 1 ulp there, so a byte-pinned Adaptive result may need re-recording.
- Amend any of D-E17-1 to D-E17-11 you disagree with.
- Confirm or amend ruling 40: 1D's open question 2 is decided provisionally as main (the guide links' GitHub fallback targets `blob/main`, not the release tag), because `release.ps1` publishes no tag today.
- Check the Windows list separator on one team PC before 1C merges to main (D-E17-5).
- Settle repository visibility and engineers' GitHub accounts, or name the tracker that takes reports instead (D-E17-9).
- Name the feedback triage owner (D-E17-9).
- Name the internal share for customer geometry (D-E17-10).
- Create the labels `usability`, `went-back` and `feedback` with `gh label create` before 1D.1 ships.
- Name the gate-1 tester.
- Cut the release with `scripts/native/release.ps1`, including the 1D.5 release lane run.
- Run the gate-1 run-through (1D.6) with the tester.
- On the Windows machine, before anything from E17 merges to main: run `release.ps1`, the `native-msvc` check, and `scripts/native/run-gpu-gates.ps1` where a step requires it; execute the `_WIN32` paths (autosave lock and recovery, `_wgetenv`, recent-list case folding, `openExternal`); run the manual GUI scripts (1A test 11, 1B test 11, 1C test 12).
- Re-mint on win32/node24 any web golden expected file regenerated on this machine (none is expected in E17).
- On the Windows machine, run the native battery on the integration tip after the fixes of 2026-11-23 to 1A.3, 2B.2b and 2C.3b (PRs #101 to #103). Their `_WIN32` paths were compiled here and not executed.
- Settle the Windows failure of `gpu::plate_couple_parity` (the 0.5 mm self-rerun byte identity). Run the test 20 times on main at `195252e` and 20 times on the integration tip with driver 621.01, logging `fallbackReason()`, the per-solve CG iteration counts and the final-temperature hash, and once each with `CRYO_GPU_PRECOND=cheb` and `CRYO_GPU_CHUNK=uniform`. If main fails too, the cause predates E17: the silent per-solve CPU fallback in `GpuBackend::solve` and the missing transfer-to-host barrier before the staging readbacks in `cg_gpu.cpp` are the two candidates found on 2026-11-23.
- Confirm or amend rulings 27 to 29.
- Decide whether the web app is retired (ruling 31). Until then 1A.5, 2A.5, 2F.7 and the web half of 2B.6 are on hold, and the items above that concern web goldens stay open.
- Confirm or amend rulings 30 and 31.
- On the Windows machine, run the native battery on the integration tip after wave 6 (PRs #104 to #109). Time Adaptive geometry preparation before and after P5 there: the speed-up is measured on Linux only (ruling 34). Run the manual checks that 2B.4 lists for the Place inlet and Place outlet tools (radios, hint, wireframe), and open `temperature_field.vtk` from a headless export in ParaView.
- Confirm or amend rulings 32 to 34.
- Confirm or amend rulings 35 to 38. Ruling 35 changes spec 1B's design: an undo or a redo restores the tube routes its step held and does not re-route them.
- Confirm or amend ruling 39 (1C.5 and 1D.4 accepted; two test corrections carried to 1D.2).
- Confirm or amend ruling 41 (1C.6 accepted). Two things in it are yours: whether to stay at `stb_image_write` v1.16, which spec 1C names, or move to v1.19; and the PNG capture has never run, so the walkthrough on Windows is its first test.
- Confirm or amend rulings 42 and 43. Ruling 42 accepts 1D.2. Ruling 43 records how the agents are now configured after the token measurement, and one corrected gate rule: the web gate also runs when a merge changes a native file that a web test reads.
- Ruling 44 corrects the saving ruling 43 reported: about a quarter less per step, not half. Nothing in it needs a decision.
- Plan-wide items that are not E17 steps but stay open: name the ANSYS engineer; freeze and send the reference case; the ANSYS twin results (V2) and the comparisons that need them (V4, V5); the bench campaign (V7).

## Not verified

This kickoff rests on the following, none of which was built or run for it:

- The native baseline (242 of 243, `plate::adaptive_channels` the one failure, 79 s) is taken from the owner's kickoff instruction and was not re-run for this document.
- The mapping of acceptance tests and files to steps is this kickoff's reading. The specs list changes by file, not by step, and the briefs README says the same of the first three briefs.
- The [O] tier choices are a judgement against the owner's rule of [S] unless clearly beyond it.
- No mingw-w64 cross-build preset exists in `native/CMakePresets.json`; `x86_64-w64-mingw32-g++` is installed on this machine, but whether the tree cross-compiles was not tried.
- How each parallel worktree gets its web dependencies without `npm install` (the Software plan's setup item 1) is not settled here.
- E17's opening is recorded in the dated `docs/PLAN-v2.md` amendment of 2026-11-17, "E17 and E18 opened: roadmap phases 1 and 2", appended at the end of [PLAN-v2.md](PLAN-v2.md).
- The specs were not checked again after their third cross-check's corrections, and several places still disagree with each other or with the plan:
  - The Overview recommends "a fixed 60 s floor" for autosave; 1A's open question 1 says "the fixed adaptive floor", `\max(60\ \mathrm{s},\ 50\, t_{\mathrm{serialize}})`. D-E17-1 reads the second as the spec's form of the first.
  - The Overview gives the menu bar as File, Edit, Simulate, Help; 1A keeps View between Simulate and Help. This kickoff follows 1A, the spec that owns the order.
  - 1C's "Field export" section and the drafted format contract say millimetres; D-E17-6 says metres.
  - 1C.2, 1C.3 and 1C.4 say "No prerequisite", yet use 1C.1's stamp, and 1C.3's test 10 checks the VTK file that 1C.4 adds while the Software plan runs 1C.3 first.
  - 1B.2's text names only 1A's `documentDirty()`, but its test 2 also needs 1A's save path and `afterDocumentSaved` from 1A.2.
  - 1D.3 hands a quoted-label sentence to 1A's `CLAUDE.md` block, but 1A.6 lands first and no change table in 1A, 1B or 1D lists that sentence.
  - The adversarial review is placed with 1B.6 by the Software plan, mentioned in 1A.6 as well, and steps 1C and 1D land after it.
