# E18 kickoff — Plate authoring, corrected coolant model and run history (roadmap phase 2)

Status: OPENED 2026-11-17. No step has been built yet. Steps with no phase-1 prerequisite start
alongside E17.

Status table: [e18-plate-authoring-status.md](design/e18-plate-authoring-status.md).
Specs: [docs/specs/](specs/README.md). Overview: [overview.md](specs/plan/overview.md).
Software plan: [software-plan.md](specs/plan/software-plan.md). Reference case:
[reference-case-ansys-twin.md](specs/plan/reference-case-ansys-twin.md). Phase 1 is E17:
[PLAN-E17-kickoff.md](PLAN-E17-kickoff.md).

On 2026-11-17 the owner (Jiacheng Liu) instructed that the phase-1 and phase-2 plan be executed by
coding agents. E18 builds the six phase-2 specs. Spec IDs (2A to 2F) and step IDs (2B.1 and so on)
are the primary labels. The Greek milestone tags follow landing order: α = 2B, β = 2C, γ = 2D,
δ = 2A, ε = 2E, ζ = 2F. Work-item tiers follow the header of section 4 of
[PLAN-v2.md](PLAN-v2.md): [S] is Sonnet, [O] is Opus and [F] is the top-tier model, which owns the
contract headers and mentors an [S] or [O] agent that is stuck after two attempts.

| Tag | Spec | Engineer-days in the spec |
| --- | --- | --- |
| α | [2B · Click-to-place ports](specs/2B-click-to-place-ports.md) | 10 to 14.5 |
| β | [2C · Thin-feature warning](specs/2C-thin-feature-warning.md) | 10.5 to 13.5 |
| γ | [2D · Corrected coolant pressure drop and laminar heat transfer](specs/2D-corrected-coolant-pressure-drop-and-laminar-heat-transfer.md) | 13 to 18 |
| δ | [2A · Parametric cold-plate generator](specs/2A-parametric-cold-plate-generator.md) | 15.25 to 21 |
| ε | [2E · Run history and one-input sweep](specs/2E-run-history-and-one-input-sweep.md) | 15 to 22 |
| ζ | [2F · Coolant loop panel](specs/2F-coolant-loop-panel.md) | 12.5 to 17.5 |

The day figures show relative weight. They are not a forecast of agent time, and this document
gives no calendar dates.

## Outcome and scope

When E18 closes, a user of the desktop app can do the following.

- Build a parallel-bore or serpentine cold plate from typed dimensions with "New cold plate",
  change any dimension and re-solve without a CAD round trip, save it with its parameters and solve
  the saved file headless (2A).
- Place the inlet and outlet by clicking a plate face or typing coordinates, see the port check in
  both Uniform and Adaptive mode, and undo a pick in one step. Uniform solves of centred, rotated or
  offset imports put ports where the user placed them, because the frame bug is fixed on both
  engines (2B).
- See a warning, with location, thickness and a resolving cell size, when a fin, wall or coolant
  gap vanished in meshing or spans fewer than two cells (2C).
- Get single-phase channel pressure drop from the true flow area and duct shape, with developing
  flow and port losses, and laminar heat transfer that depends on duct shape and entrance length.
  The results panel shows the pressure-drop split per channel. This is native only; the web app
  keeps `Nu = 4.36` (2D).
- Read a run history of key results for every accepted plate or cycle solve, with deltas against a
  pinned baseline and a current or stale status that survives reopening, and run a one-input sweep
  with progress, cancel, a table, a plot and CSV, in the window or headless (2E).
- Author, validate and read the pumped secondary coolant loop from a "Chiller loop" mode on the
  Plate Lab "Loop of plates" card, which is E15's unbuilt milestone M5 (2F).

E18 also runs the first pass of roadmap gate 2 against an ANSYS twin and files the bench pack, so
the bench comparison can run as soon as hardware exists (see [Gate 2](#gate-2)).

E18 leaves out the following. Each spec's "Out of scope" section has the full list.

- Pin-fin, skived-fin, U-flow and headered-manifold plates; physical port bores and fittings;
  plate generation in the web app (2A).
- More than one inlet or outlet per plate and header flow-split physics (CP-08); pressure-driven
  port boundaries; port picking in the web app (2B).
- Sub-grid fin-array models, mesh repair, a per-feature thin-feature card and a web port of the
  thin check (2C).
- Turn, header, contraction and expansion losses (follow-up 2D-B); equal flow split within one
  connected cavity; user loss coefficients, roughness and calibration multipliers; a web port of the
  corrected model (2D).
- Two-input sweeps; recording or sweeping loop-of-plates, solve-for, coupled and transient runs;
  any web history or sweep UI (2E).
- Pump, chiller or line parts in the Builder graph; a system-curve plot; pump-curve fitting from
  datasheet points; web execution of any loop (2F).

The Overview lists what is still open after both phases. E18 does not close these:

- The flow sweep may refuse plates on the adaptive mesh, which is the default for new designs.
- The coolant loop gets a setup panel, but no sweep and no CSV export of its results.
- Serpentine pressure drop stays a lower bound until turn and header losses are added.
- The web app keeps the old pressure-drop and heat-transfer model, so one file gives different
  numbers in each app.
- The web app gets no autosave, undo, export, plate generator or port picking.
- A plate still has one inlet and one outlet.
- Run history skips loop, coupled and transient runs.

## Execution environment and gates of record

**Build machine.** Linux aarch64 with GCC 13.3, CMake 3.28, Ninja 1.11 and Node 22.22. The native
preset is `dev-linux-gcc` (Release, CoolProp ON, GPU ON, glslang OFF, build directory
`native/build/dev-linux-gcc`). This is not the Windows box that [CLAUDE.md](../CLAUDE.md)
describes.

**Baseline.** On main at `195252e`, the native ctest battery passes 242 of 243 tests in 79 s,
GPU-labelled tests included. `plate::adaptive_channels` fails before any change, with "Curved
channel section is nonconvex; branch/pocket topology is unqualified". It is the one recorded
baseline exception. A step that changes the outcome of that test records why in its evidence. The
web gate baseline is recorded by the kickoff owner in the status table.

**Gates of record.** The native ctest battery gates native changes and `npm run gates:web` gates web
changes, both run locally. Cloud CI is not dispatched, and `npm install` is never run. No phase-2
change table touches `native/shaders/**` or `native/libs/conduction/src/vk/**`.

Three consequences of the build machine are recorded:

1. Code inside `_WIN32` branches (for example the save dialog that 2E's sweep CSV export uses) is
   compile-checked by a mingw-w64 cross build where that works. It is never executed here. 1A
   states that autosave and recovery are Windows only, so the part of 2E's test 7 that runs 1A's
   autosave writer is recorded as not executed if it cannot run here, never as passed.
2. `scripts/native/release.ps1`, `scripts/native/run-gpu-gates.ps1` and the `native-msvc` check
   cannot run here. They stay with the owner's Windows machine and run there before anything merges
   to main.
3. Web golden expected files are minted on win32/node24. Here `goldens:check` is a tolerance gate,
   not a byte gate. Any expected file regenerated here must be re-minted on win32/node24 before it
   merges to main. 2B.1 is the phase-2 step that regenerates web goldens.

The `dev-linux-gcc` preset carries its own note that golden byte parity was seeded on Windows/x86
and may diverge here. Native byte-gated outputs first minted on this machine, namely 2D.5's native
self-golden and the E15 loop-fixture SHAs that 2D.6 re-records, are therefore listed as outstanding
for confirmation on the owner's Windows build (see [Outstanding for the owner](#outstanding-for-the-owner)).

**Engine versions.** A step that changes solver output bumps the engine version and regenerates
the goldens in the same commit. 2B owns this rule: each stamped version string has one definition,
so 2B.1 first makes `E7_SP_ENGINE_VERSION_NATIVE` an alias of `cryo::E7_SP_ENGINE_VERSION`. Bumps
land in order. 2B.1 bumps E1, E7-SP and E7-SC on both engines (proposed `e1-0.3.0`,
`e7-sp-0.3.0`, `e7-sc-0.2.0`). Then 2D bumps the desktop single-phase engine only, to
`e7-sp-native-1.0.0`, and the web stays at the 2B value. A warning-text change on a byte-gated
fixture counts as a numeric change. 2C, 2A, 2E and 2F plan no bump.

**Branches and pull requests.** Each build step is one pull request from a branch named
`agent/e18/<step-id-lowercase>-<short-slug>`, for example `agent/e18/2b.1-port-frame-fix`, into the
integration branch `agent/e17-e18-integration`. Nothing merges to main without the owner.

**How a step runs.** The agent receives the spec file, the step ID and a stop rule, using the brief
template in the Software plan. It changes only the files that step lists in the spec's change table.
It is done when the acceptance tests the step names pass, the local gates pass, and its status-table
row carries the command output. It stops and reports when the spec and the code disagree, and does
not work around the disagreement. A second agent checks each pull request against its spec step
before the owner reads it. An [S] or [O] agent that fails twice files a stuck report, and the [F]
model amends the spec or takes over. `validation/` changes stay additive within the epic.

## Decisions of record

The nine decisions below are the Overview's "Before phase 2" decisions. They are grouped by the
landing order of the phase-2 specs that the Overview's "Blocks" column names (2B, 2C, 2D, then 2E),
and the two decisions that the Software plan files under "the web notes in phase 2" and "validation
track" come last. Each decision states the Overview's recommendation and adds nothing to it; where a
spec differs, a separate note says so, and the specs' own answers are in D-E18-10. Each was accepted by default on 2026-11-17 under the
owner's instruction to execute the plan, and the owner may amend any of them. Where a
recommendation contains a check only a person can do, the decision stays accepted and the check is
listed as outstanding for the owner. D-E18-10 resolves each spec's own open questions.

The phase-1 decisions recorded in the [E17 kickoff](PLAN-E17-kickoff.md) also bind E18 where the
Overview's "Blocks" column names a phase-2 spec: D-E17-4 (CSV units), D-E17-5 (the CSV delimiter)
and D-E17-8 (exporting a stale result) bind 2E.

Each spec's dated PLAN-v2 amendment heads its entry with E18 and cites the decisions whose "Blocks"
line names that spec.

### D-E18-1 — Where loads anchor when a generated plate is resized

The plate centre, with a notice when a load overhangs.

- Blocks: 2A (2A.3) and 2B (the carry trigger table, 2B.2).
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it.
- Outstanding for the owner: nothing.

### D-E18-2 — How users learn that solver numbers changed

Release notes, plus an "engine updated" status on run-history rows.

- Blocks: 2B (the 2B.1 and 2B.6 release notes), 2D (the 2D.7 release notes) and 2E (the 2E.2
  engine-updated check).
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it.
- Outstanding for the owner: 2B's open question 2 recommends a one-time notice on top of this,
  which the Overview does not mention and 2D's "Out of scope" excludes. The owner decides whether
  that notice ships; see the 2B row under D-E18-10.

### D-E18-3 — Block Run when the port check fails

Do not block. Show the verdict on the Channels card.

- Blocks: 2B (2B.5).
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it.
- Outstanding for the owner: nothing.

### D-E18-4 — Thin-feature severity and threshold

Warning level, and two cells across a coolant gap. Revisit after counting false alarms on a real
plate.

- Blocks: 2A (the two-cell hint in 2A.4) and 2C (all steps).
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it.
- Outstanding for the owner: the revisit. 2C's risks table asks for the false-alarm count on
  `cpu-evap.stl` to be recorded before merge; the owner reads it and decides whether to change the
  severity or the threshold.

### D-E18-5 — Serpentine plates and turn losses

Keep serpentines on the uniform grid and label their pressure drop a lower bound. Use a
parallel-channel plate for gate 2. Schedule turn losses early in phase 3.

- Blocks: 2A (the serpentine creation method, 2A.3) and 2D (the lower-bound label, 2D.7).
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it.
- Outstanding for the owner: schedule the turn losses (2D's follow-up 2D-B) when phase 3 is planned.

### D-E18-6 — Approve the new duct-shape and entrance model on the desktop while the web keeps `Nu = 4.36`

Approve it with a dated plan amendment. Use the H1 wall condition (uniform heat input along the
channel) and a fixed port loss coefficient for now.

- Blocks: 2D.
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it. 2D.7 writes the dated amendment.
- Outstanding for the owner: nothing.

### D-E18-7 — Run history scope

A run does not mark the design modified. Cap history at 500 records. Record coolant-loop runs in a
later follow-up.

- Blocks: 1A (in E17), 2E (2E.1 and 2E.3) and 2F (no loop rows in history).
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it.
- Outstanding for the owner: nothing.

### D-E18-8 — Web app parity for phase 2 features

Keep-and-note only. Check that the web refuses a generated plate it has no geometry for.

- Blocks: 2A (2A.5), 2B (2B.6), 2C (no web change), 2D (the 2D.7 web tooltip sentence) and 2F
  (2F.7).
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it.
- Outstanding for the owner: nothing. The refusal check is 2A's acceptance test 9, run in 2A.5.
- Superseded on 2026-11-24: the owner froze the web app. 2A.5, 2F.7 and the web half of 2B.6 are
  struck, and the refusal this decision asked for is part of step W1 of the E17 kickoff ([F]
  ruling 46).

### D-E18-9 — Reference case for gate 2

Start with an ANSYS twin of the default parallel-channel plate at eight flows and three loads, the
least the bench harness accepts. Add a bench pressure-drop sweep when rig time allows.

The draft [reference-case sheet](specs/plan/reference-case-ansys-twin.md) carries this out.

- Blocks: 1C (in E17), 2A, 2D, 2E and the validation track (V1 to V7).
- Status: accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The
  owner may amend it.
- Outstanding for the owner: name the ANSYS engineer; settle the sheet's open items (end wall,
  heater position, whether load and flow change together, the twin's rig and sensor-layout names,
  the case-temperature definition, the pass bands and the size of the request); freeze the sheet and
  send it; arrange the ANSYS time; add the bench pressure-drop sweep when rig time allows.

### D-E18-10 — Each spec's open questions take that spec's recommendation

Every question in the "Open questions" section of 2A to 2F is resolved to the answer that spec
recommends. Where a spec gives no recommendation, or its recommendation leaves part of the question
unanswered, that part stays open for the owner. A step builds what its spec's design section says,
and an agent whose step needs an answer that the spec does not give stops and reports. This decision was accepted by default on 2026-11-17 under the owner's instruction to
execute the plan, and the owner may amend any row. Where a row repeats D-E18-1 to D-E18-9, the
numbered decision governs. Nothing in this table is outstanding for the owner except where a row
says "open for the owner".

| Spec | Question | Recommended answer | Step it affects |
| --- | --- | --- | --- |
| 2A | 1. Should loads anchor to the plate centre, the minimum corner, or a per-load choice? | The plate centre for top and bottom faces, with the overhang notice, consistent with 2B's carry trigger table (D-E18-1). | 2A.3 |
| 2A | 2. Should portDiameter later drive a real bore through the cover, or stay as metadata for 2D and 2F? | None in the spec. Open for the owner. The spec's "Out of scope" excludes physical port bores in phase 2. | 2A.1 |
| 2A | 3. Should serpentines stay Uniform-only, or should an Adaptive multi-pass qualification epic be scheduled? | Keep serpentines Uniform-only with pressure drop labelled a lower bound, use a parallel-bore plate for gate 2, and schedule 2D-B early in phase 3 (D-E18-5). | 2A.3 |
| 2A | 4. Should the web stay preserve-only, or get a TypeScript generator later? | Preserve-and-note only, with the web refusing to solve a generator design that has no geometry (D-E18-8). | 2A.5 |
| 2A | 5. Which epic number does this take? | One owner assigns numbers at kickoff in landing order; 2A does not assume E17. Assigned here: E18, milestone δ. | 2A.6 |
| 2B | 1. On a load-face change, is clearing ports with a notice acceptable, or must they be rotated with the plate? | None in the spec. Open for the owner. The spec's design clears them with a notice, and its "Out of scope" excludes transforming them through a load-face change. | 2B.2 |
| 2B | 2. Should loading a Uniform design whose mesh minimum is non-zero and that has ports show a one-time notice that results changed? | Release notes plus 2E's engine-updated status; add a one-time notice only for Uniform designs with a non-zero mesh minimum and ports. The Overview's D-E18-2 names only release notes and the run-history status, 2D's "Out of scope" excludes a one-time notice on opening designs, and no 2B build step names one. The notice part is open for the owner; until the owner decides, no step builds it. | 2B.6 |
| 2B | 3. Should Run be blocked when the port check fails? | Do not block; show the verdict on the Channels card (D-E18-3). | 2B.5 |
| 2B | 4. Is web click-to-place wanted later? | Preserve-and-note only for phase 2 (D-E18-8). | 2B.6 |
| 2B | 5. Should multi-port support (CP-08) be a phase-3 spec? | None in the spec. Open for the owner. | None in E18 (out of scope) |
| 2C | 1. Should THIN_FEATURE_LOST be Critical? | Keep Warning for phase 2, so plate-e2e exit codes and the 2A defaults stay quiet; revisit after the false-alarm count on `cpu-evap.stl` (D-E18-4). | 2C.2 |
| 2C | 2. Should coolant gaps need 3 cells across instead of 2? | Keep two cells for phase 2; revisit after the false-alarm count on `cpu-evap.stl` (D-E18-4). | 2C.1 |
| 2C | 3. Later: a per-feature card with Show and Apply, or feed the measurement into the E14 advisor? | None in the spec. Open for the owner. | None in E18 (out of scope) |
| 2C | 4. Should the web app get the check in a later phase? | Preserve-and-note only for phase 2; port the thin check to the web later. | None in E18 (no web change in 2C) |
| 2C | 5. Which epic and decision number does the 2C PLAN-v2 amendment carry? | One owner assigns numbers at kickoff in landing order. Assigned here: E18, D-E18-4. | 2C.5 |
| 2D | 1. Approve superseding D-E7-8 natively while the web keeps `Nu = 4.36`? | Approve it with a PLAN-v2 amendment (D-E18-6). | 2D.3, 2D.7 |
| 2D | 2. Schedule 2D-B (turns, headers, area changes), and which bend-K source for mm laminar channels? | Keep serpentines Uniform-only and labelled as a lower bound, use a parallel-bore plate for gate 2, and schedule 2D-B early in phase 3 (D-E18-5). The recommendation names no bend-K source; that part is open for the owner when 2D-B is planned. | 2D.7 |
| 2D | 3. Fixed plenum port K, or editable per-port K? | A fixed K now; an editable K adds design-file keys and touches 2B's port model. | 2D.2 |
| 2D | 4. H1 as the point value, or the midpoint of T and H1? | H1, with the stated lower bound. | 2D.3 |
| 2D | 5. Calibration multipliers now, or after bench data (CP-09)? | None in the spec. Open for the owner. The spec's "Out of scope" excludes calibration multipliers, and the Software plan settles the question with bench data in V7. | V7 |
| 2E | 1. Should a new run count as an unsaved change in 1A? | No; a run does not mark the design modified, and 1A agrees (D-E18-7). | 2E.3 |
| 2E | 2. Is 500 records the right cap, and should sweep points count against it? | Cap at 500 records (D-E18-7). The recommendation does not say whether sweep points count; that part is open for the owner. | 2E.1 |
| 2E | 3. Should Save As, or a "share" action, bundle the history into one file (CPJ-05)? | No bundling yet. | 2E.3 |
| 2E | 4. Should loop-of-plates runs be recorded in a follow-up? | Record loop runs and sweep the pump flow in a phase-3 follow-up, unless gate 2 uses the loop (D-E18-7). Gate 2's reference case is a single parallel-channel plate (D-E18-9), so it does not. | 2E.3, 2E.5 |
| 2E | 5. Should a read-only history view be ported to the web app later? | None in the spec. Open for the owner. | None in E18 (out of scope) |
| 2F | 1. Does the owner accept the web note as a recorded deviation from the E15 "src untouched" non-goal? | Accept it and ship it as a separate PR. | 2F.7 |
| 2F | 2. Is coefficient-only pump-curve entry acceptable for M5? | Coefficient-only for now. | 2F.3 |
| 2F | 3. Do pump and chiller Builder parts stay deferred despite SYS-09? | They stay deferred. | None in E18 (out of scope) |
| 2F | 4. Should 2E record loop-of-plates runs and sweep the pump flow in phase 2? | A phase-3 follow-up, unless gate 2 uses the loop (D-E18-7). Gate 2's reference case is a single plate (D-E18-9), so it does not. | 2E.3, 2F.8 |

2F.8 says that any new D-E15 number comes from the kickoff numbering owner. E18 assigns none: 2F
records its deviations in [e15-coolant-loop-status.md](design/e15-coolant-loop-status.md) as its
spec says, and cites D-E18-10 for the resolved questions.

Recorded, accepted: 2A.6's change table adds its own kickoff and status files
(`docs/PLAN-E<n>-kickoff.md`, `docs/design/e<n>-coldplate-generator-status.md`) and a PLAN-v2
amendment "opening the epic". Under the rule of one kickoff and one status table per epic, 2A.6
instead fills its rows in this kickoff and in
[e18-plate-authoring-status.md](design/e18-plate-authoring-status.md), and its amendment records 2A
inside E18.

## [F] rulings, 2026-11-17

The kickoff check found places where the specs, the Overview and the Software plan disagree. So that no step stalls, the top-tier model ruled as follows. Each ruling stands until the owner amends it.

1. Platform. [D-E17-12](PLAN-E17-kickoff.md) applies to E18. Linux aarch64 is a supported platform by the owner's decision of 2026-11-17: features get POSIX implementations whose tests execute here, platform failures are fixed and not excepted, and numerical code may not depend on the width of `long double`. Where this document calls `plate::adaptive_channels` a baseline exception, read "until platform step P1 merges".
2. 2D.4 needs 2B.1 only, as the Software plan reads it.
3. One-time results-changed notice (2B question 2). Not built. D-E18-2 stands: release notes, plus the "engine updated" status on run-history rows.
4. 2A.6 writes into this kickoff and its status table, and creates no kickoff of its own.
5. The `types.hpp` row in E18-F1 is added by 2B.1, when the header changes, and confirmed by 2B.6.
6. 2D.5 needs 2C.1 to 2C.5 merged and the 2C.6 hand-off run done.
7. 2A.3 needs 2B.2 (the carry trigger table and `carryPortsWithDatum`), as spec 2A says, as well as 2A.1 and 2A.2.
8. Byte gates on this machine. A test that byte-compares against a file minted on Windows is a tolerance gate here. A native golden first minted here (2D.5, and the E15 loop SHAs re-recorded in 2D.6) follows the repo's per-environment rule and is listed for a confirming run or a re-mint on the owner's Windows machine. Amended 2026-11-24 (rulings 34 and 37): the native single-phase self-golden of 2D.5 is not re-minted on Windows. If the Windows build does not reproduce its bytes, the owner decides between a golden per platform and the tolerance tier behind `CRYO_GOLDEN_BYTE_REFERENCE`; until then the test fails there and is reported, not changed.
9. Questions with no recommendation in a spec. When a step reaches one, [F] decides it provisionally, records the decision in this list with the reason, and the step proceeds. The owner confirms or amends it afterwards. This replaces "open for the owner" as a blocking state in D-E18-10.
10. Lanes. 2C runs as a fourth lane from the start, as the Software plan allows, so 2C.1 starts alongside 1A.1, 2B.1 and 1C.1.
11. The reference case's thermal resistance is `R_{jc} = \frac{\bar{T}_{heater} - T_{inlet}}{Q}`. V3 confirms from the code which result field carries it before the predict bridge uses it.
12. Evidence and gate commands: as E17 ruling 10.

Added after wave 1 (2B.1 and 2C.1 merged):

13. Bath-seal frame. 2B.1's review found that the bath seal (`plate.channels.bathSeal`) is tested against world coordinates in `simulate_prep.hpp`, so a bath design on an import whose mesh minimum is not zero may have the same frame mismatch that 2B.1 fixed for ports. Spec 2B does not cover the bath. It is recorded here as follow-up E18-FU1, not built, and listed for the owner: either add it to 2B.6 or open a separate fix.
14. Web mesh minimum. The web couples take the mesh minimum from a mesh that still includes component-tagged source bodies, which native strips. On such designs the web port frame can differ from native. 2B.6's web warning owns this.
15. Process, from wave 1. An implementer sets its status row to IN REVIEW and does not tick its kickoff checkbox. The orchestrator ticks the checkbox and writes MERGED with the pull request number when the step merges. Gates are run on the committed tree, after the code commit.

Added after wave 2 (2B.3 and 2C.2 merged):

16. Contract headers. A header whose own banner comment says it is [F]-owned counts as a contract header, as well as the three this kickoff lists. Any change to one gets an E18-F1 row and an [F] review. Today those are `plate_geometry.hpp`, `chrome_state.hpp`, `ph_diagram.hpp`, `results_view.hpp`, `plate_panels.hpp`, `loop_panel.hpp` and `presets.hpp`.
17. Adaptive version string. Platform step P2 moves `AdaptivePlateField::algorithmVersion` to `adaptive-hmm-0.1.1`. Where spec 2D says Adaptive stamps `adaptive-hmm-0.1.0`, read it as the value at the time the spec was written. 2D refers to the constant by name and pins no literal.
18. Carried to 2C.5 from 2C.2's review: the saturated cap clause is redundant, the cap clause checks the total cap only, `mmText` can print an exponent, and the `golden.hpp` comment does not mention the `THIN_FEATURE_*` filter. From 2C.3's review, also for 2C.5: the exponent fix must reach the Adaptive copies `thinMm` and `thinLocation` in `adaptive_plate.cpp`, ideally through one formatter exported from `thin_features.hpp`; `simulateAdaptivePlateImpl` measures before the early refusals and the first cancel check, so a refused or cancelled run still pays for the measurement; and the refusal suffix is added even when the refusal names a source body or the IHS slab.

Added after wave 3 (2B.2 and 2C.3 merged):

19. Spec 2B, open question 1. A load-face change clears both ports with a notice, as the spec's design text says, and undo restores them. Rotating the ports with the face is not built. Provisional, for the owner to confirm.
20. Follow-up E18-FU2, step 2B.2b (amended 2026-11-23). The legacy-bindings migration in `plate_import.cpp` restores the saved import settings. It does not replay them as a user edit. A design saved before geometry was embedded stores its ports and side-face loads in the frame of its saved `meshImport` (load face, hidden bodies, centring). Since 2B.2 the migration reaches them through `setMeshImport`, which treats the restore as an interactive change: with a saved hidden body it carries the saved ports and side-face loads by the datum a second time, so they shift silently, and when the STL was renamed it first applies the `-y` import default and clears both ports for a load-face change that ends on the saved face. Ruling: on the migration path the saved `meshImport` is assigned the way `loadDesign` adopts it, the `-y` call-site default is skipped, and the ports and side-face loads keep their saved values bit for bit. Nothing is carried and nothing is cleared, so the notice is the migration notice alone. The standing test is that the plate section after a migration equals the plate section `loadDesign` gives for the same design with its geometry embedded. Ruling 19 is unchanged: an interactive load-face change still clears both ports with a notice. First form (2026-11-17), withdrawn: this ruling and its step line asked only that the migration keep the port-clear sentence when it sets its own notice. PR #101 built that wording faithfully. Verification on 2026-11-23 showed that the sentence was the symptom and the carry and the clear were the defect. The side-face load shift on this path predates E18 (it dates from E14); the port shift arrived with 2B.2.
21. The two-cell rule on Adaptive (D-E18-4), step 2C.3b (amended 2026-11-23). Spec 2C takes the cell size `h` at the probe's midpoint. On a graded octree the midpoint often lies in a coarse interior leaf while finer leaves near the surface carry part of the thickness, so the midpoint rule reports walls that are two cells across. Measured on the integration tip at `8904c27`: the four pool presets (`ln2-pot`, `dry-ice-pot`, `novec-immersion`, `water-vacuum-bath`) warn about 6 mm walls whose probes cross a 2 mm leaf for 2 mm and a 4 mm leaf for 4 mm, and no offered action clears the warning. Ruling: on Adaptive, thickness is counted in cell widths along the probe, `S = \sum_i \ell_i / h_i`, where `\ell_i` is the length of the probe segment inside leaf `i` and `h_i` is that leaf's size. A feature is unresolved when `S + \epsilon / h_{min} < kMinCellsAcross`, where `\epsilon` is the measurement tolerance and `h_{min}` is the smallest leaf the probe crosses over a length greater than `\epsilon`. Where the leaves have one size this is the Uniform rule `t + \epsilon < 2h` exactly, so two cells means the same on both paths. The message says the feature spans fewer than `kMinCellsAcross` cells and names `h_{min}`. The Lost rule and Uniform are unchanged. On the measured cases the pool walls come to `S = 2.000` and stop warning; the `thermetery-2hp-404a-14900k` case (a 2 mm wall in 2 mm leaves, `S = 1.0`) and spec 2C's acceptance test 4(c) (`S = 1.6`) still warn. Provisional, for the owner to confirm with 2C.5's false-alarm count. First form (2026-11-17), withdrawn: it said the shipped Waterblock warns on every default run, and ruled that a feature is unresolved when its probe crosses fewer than `kMinCellsAcross` leaves. Both were wrong. The Waterblock's published pass never warned, on Linux or on Windows. A leaf count is not a cell count: it passes a wall 1.1 cells thick whenever the wall straddles a leaf face, which inverted acceptance test 4(c), and it changes with `10^{-10}` m of float32 rounding at a leaf face, so moving a one-cell wall by one cell changed the verdict. PR #102 built the first form faithfully; the cell-width sum replaces the count in the same step and keeps that PR's probe segment (`halfSegment`) and `classifyThinFeatureProbes`.
22. Carried from the 2B.2b and 2C.3b fix reviews (2026-11-23). For the owner, not built: a legacy design with saved ports and a saved `meshImport` but no hidden body and no component binding is not a legacy-bindings migration, so with a renamed STL it takes the fresh-import path even under `--accept-legacy-bindings`, and its ports are cleared with the port-clear notice (follow-up E18-FU3). For 2C.5: the Adaptive `Lost` text now names `h_{min}` in the spec's wording, the same as the unresolved text; `plate_adaptive_plate_test` takes about 1.3 s longer because of the added preparations, not because of classification; and the measured pool walls come to `S = 1.999999`, so they depend on the tolerance term exactly as Uniform's tie at `t = 2h` does. Process: an append-only status file merged from two branches is rebuilt from whole sections when the appended text shares lines, because a line-level union interleaves the sections.

Added 2026-11-24:

23. The claim rule and the hold on web-only steps are rulings 30 and 31 in `docs/PLAN-E17-kickoff.md`, and they apply to E18 steps as well. Claimed by the Linux session on 2026-11-24: 2B.4 and 2C.4. On hold until the owner decides whether the web app is retired: 2A.5, 2F.7 and the web half of 2B.6. D-E18-8 stands as written until the owner amends it.

Added 2026-11-24 (wave 6: 2B.4 and 2C.4, PRs #105 and #108):

24. 2B.4, accepted. It is built on 1B.1 (E17 ruling 32): `placePort` marks through `markUserEdit`, and one pick is one undo step in the transaction the shell has today. `portCommit` returns two messages of its own beside `portClickRefusal`'s list: the cancelled drag, which copies the rule for loads, and a missing plate mesh, which the shell cannot reach. Carried to 2B.5: a pick that reproduces the stored port still advances `plateInputRevision`, so the preview and the result read as stale when nothing changed, and `applyPortPlacement` should return early when the box is unchanged; the Orbit hint does not name the port tools because `cryostudio::region_editor_model` pins its text, and 2B.5 may change that string and its pinned copy together. Carried to the manual pass in 2B.6: the outlet wireframe's colour is close to the load outline's. The test for one pick making one undo step calls `applyPortPlacement` directly; the `placePort` lambda in `window_app.cpp` is a one-line delegate, checked by reading.
25. 2C.4, accepted. The design fixture names its mesh without embedding it, so opening it in the window shows the "Legacy design restored" notice; that is expected, and 2C.5 adds a line to the fixtures README. The driver's warning regex stops at the first `]`, which holds while no warning text contains a bracket. To reproduce the recorded SHA-256 of the STL, the end-cap quads are written rectangle by rectangle, each rectangle's `y = 0` quad and then its `y = 20` quad.
26. How 2D lands. 2D.2 changes native single-phase results, and spec 2D re-pins the tests that follow only in 2D.5 and 2D.6. To keep the integration branch passing, 2D.2 to 2D.6 are built as a chain on one lane and merge into the integration branch together, when the battery passes again. Inside the chain a step's native gate passes when the only failing tests are single-phase pins that the spec's change table re-pins in steps 5 and 6, each listed with the value it pinned and the value it now sees; no step edits such a test before the step that owns its re-pin. 2D.1 has no caller, changes no output and merges alone. Claimed by the Linux session on 2026-11-24 for wave 7: 2B.5, 2C.5, 2D.1 to 2D.3 and 2A.1 here, and 1B.2 to 1B.5 in E17.

Added 2026-11-24 (wave 7: 2A.1 escalated by its reviewer, 2C.5 stopped on the cost of the check):

27. 2A.1, a generated port band covers the mouth section of the cavity and nothing more. Spec 2A has the Parallel band span the full y and z of the plate, gives the serpentine band the end pass plus or minus half a fin, and has both reach 0.5 mm into the end wall. Uniform's leak scan (`resolvePorts` in `channels/label.cpp`) reports a Critical `CHANNEL_PORT_LEAK` when a cell whose centre is in a port region sits beside an outside cell, and the voxel grid has a layer of outside cells past any face whose extent is not a whole number of cells. So a sealed generated plate reports a leak: the default 80 x 60 x 10 mm plate of both patterns at 0.7 mm cells, a 59.7 mm width or a 10.2 mm height at 0.5 mm cells. I re-ran the reviewer's probe and saw the same five cases, each with every component fed. Ruling: in x a band runs from the mouth 2 mm into the channel, as the spec says; in y it spans the channels it feeds, which is every channel for Parallel and for a one-pass serpentine, and the end pass for a serpentine; in z it spans the channel depth. Each bound is then moved outward by `kPortBandPad`, 1 µm, which is well above the float32 rounding of the mesh (about 0.03 µm at 1 m) and far below any cell. A band cell is then beside an outside cell only when a wall is thinner than one cell and the grid misses it, which is a true leak in the voxel model. Both engines select port cells by cell centre (`inPort` in `adaptive_channels.cpp`), so the band still selects every void cell of each mouth. This amends three sentences of spec 2A's design: "For Parallel the band spans the full y and z", "plus or minus fin/2" and the 0.5 mm reach into the end wall. Test 2 gains the five probe cases and a thin end wall on a length that is not a whole number of cells. Carried to 2A.2: a Parallel spec does not keep `firstPass` through write and parse, so dirty and key comparisons compare written blocks and not `ColdPlateSpec` values. Carried to 2A.4: the pitch readout means nothing for one channel, and the card's two-cell hint compares `minFeature` with the minimum cell while an Adaptive run of a 30 x 20 x 6 mm plate warns about its 2 mm cover, so the card can stay silent while the run warns.
28. 2C.5, the cost of the thin-feature check, and new step 2C.5b. Spec 2C's risks table sets a line at 5 percent of run time for repeated preparations, and its mitigation is a cached measurement passed through a trailing `preparePlate` parameter. 2C.5 measured, on Linux aarch64 with other lanes running: 11.1 to 11.2 percent of the cycle-coupled searches on `cpu-evap.stl`, 6.8 to 8.2 percent of a plate-only solve-for at 1 mm and 81 to 83 percent at 3 mm; one measurement of that mesh takes 15 to 28 ms, and a single 1 mm Uniform run spends 4.5 to 8.8 percent on it on the CPU backend. The mitigation needs engine files outside 2C's change table, so it is step 2C.5b, [O], which also takes the engine items of ruling 18 that 2C.5 could not touch: the redundant saturated cap clause, the cap clause that checks only the total cap, one formatter for `mmText` and the Adaptive copies, the Adaptive measurement taken before the early refusals and the first cancel check, and the refusal suffix added when the refusal names a source body or the IHS slab. The cache must change no result and no warning byte, and the step re-times the three repeated cases. 2C.5 is reviewed and merged as built. 2D.5 commits its self-golden after 2C.5b merges, because 2C.5b may reword a thin-feature message. The single-run figure stays as measured; the Windows timing is the owner's.
29. Claimed by the Linux session on 2026-11-24 for wave 8: 2A.2, 2A.3, 2C.5b, 2D.4, 2E.1 and 2E.5 here; 1B.3 to 1B.5, 2A.1 and 2C.5 stay claimed.
30. 2D.1, accepted, and the questions 2D.1 to 2D.3 raised. 2D.2 and 2D.3 are approved by their reviewers and stay on their lane under ruling 26. The [F] read of 2D.1 covered the rectangle polynomials at the square (`f\,Re_{D} = 56.92`, `Nu_{H1} = 3.610`, `Nu_{T} = 2.979`) and at parallel plates, the shape factor `\gamma = (1+\alpha)^2/(4\alpha)` and its inverse, the Darcy form of the developing-flow term (`13.76 = 4 \times 3.44`), the Leveque coefficient scaled by wall shear (`1.302\,(96/64)^{1/3} = 1.490`, the parallel-plate value), the bin mean of `x^{-1/3}`, and continuity of the transition blend at Re 2300 and 4000; and in 2D.2 and 2D.3 the per-bin friction increment, the port terms, the mid-flux acceleration and the bin edges passed to the h field. Decided under ruling 9, for the owner to confirm. (a) `singlePhaseDuctNu` takes `Dh` as its fourth argument: the formula needs a length and `DuctShape` has none. (b) The spec's check value "nondecreasing in Re over 2000 to 5000" is read at a fixed physical bin, which is what the h field evaluates: for a given channel, h never falls as the flow rises. At fixed `x^{*}` the blend does fall, by up to 11 percent at `x^{*} = 10^{-3}` and 23 percent at `x^{*} = 10^{-4}` for Pr below about 2, because the laminar value is held at Re 2300 through the transition band. (c) A channel on which the pressure floor acted carries no split: `ChannelResult::dPParts` is post-assigned only when the floor did not act, so its parts always sum to the channel's pressure drop. (d) 2D.6 owns three tests that spec 2D's change table does not list and that now fail on a moved single-phase number (`plate::source_body`, `props::custom_table`, `cryostudio::plate_e2e_loop_secondary_setpoint`), and the clamp arm of `plate_e2e_loop_secondary_curve`, whose first refusal code changed from `LOOP_PRESSURE_BELOW_FLOOR` to `PUMP_CURVE_NO_INTERSECTION`. For the two realised-residual pins 2D.6 shows that the solver's own tolerance still holds before it re-pins; for the clamp arm it finds which code should lead by design and does not pin whichever code the bisection happens to give. What users will see when 2D lands, on the single-phase Waterblock golden: mean h rises from 628.5 to 2288.7 W/m²K, the peak temperature falls from 367.2 K to 325.1 K, and each channel's pressure drop rises from 29.1 Pa to 62.6 Pa (ports 28.0 Pa, friction 30.7 Pa against about 21.3 Pa, acceleration 3.9 Pa). Not verified: the Shah and London rectangular thermal-entry table, which could not be reached from this machine (the test's reference values come from a finite-volume solve that the reviewer reproduced to 0.05 percent with a separate solver), and the Muzychka and Yovanovich papers as primary sources. `std::cbrt` and `std::pow` are not correctly rounded by every C library, so the self-golden 2D.5 mints here is a per-environment pin (ruling 8) until the Windows session reproduces it.
31. 2B.5, accepted. No [F]-owned header changed. The generator lock is built and inactive until 2A.4 passes `generatorActive`. Recorded, accepted: when one port field is accepted and another refused in the same frame, the refusal line shows for one frame only. The ten manual window checks are in the 2B.5 evidence entry.
32. 2E.1, accepted. No [F]-owned header changed. Decided under ruling 9, for the owner to confirm: sweep points count against the 500-record cap of the run history, and the baseline is never evicted. A `.cryoruns` file that is unreadable, too large or written by a newer version is never overwritten, so the rows recorded in that session are lost at exit unless the user moves the file. Carried to 2E.3 and 2E.4: show a status line that tells the user to move or delete such a file; treat a 0-byte file as no history and not as unreadable; and drop a baseline that names no record when a version-1 file is read. A new key inside a version-1 record is not kept when the file is rewritten, so adding one needs a version bump.
33. 2C.5 and 2C.5b, accepted. 2C.5b builds the cache of ruling 28: `ThinFeatureMeasurementCache`, keyed on the exact bytes of the mesh positions and the triangle-test budget, passed through a trailing parameter of `preparePlate`, `simulatePlate` and `simulateAdaptivePlate`. Measured on Linux aarch64 with other lanes running: the check's share of the cycle-coupled searches on `cpu-evap.stl` falls from 11.4 percent to 3.2 percent, its share of a 1 mm solve-for from between 7 and 9 percent to under 1 percent, and a 3 mm solve-for takes 0.07 to 0.09 s where it took 0.35 to 0.38 s. Warnings are byte-identical with and without the cache. Of ruling 18's engine items, four are fixed and one is kept with its reason: the cap clause still checks the total cap only, because the solid-cell cap needs a voxelization at the recommended size and `voxelize` refuses an over-cap grid itself. Recorded, accepted: the test-only measurement count and cache switch sit in the public `thin_features.hpp` under `namespace detail`; the E15 station evaluators (`plate_loop.cpp`, `secondary_loop.cpp`) repeat `simulatePlate` on one mesh and do not pass a cache yet. Spec 2C still says the Adaptive run measures once before its pass loop; it now measures lazily. For the owner, from 2C.5: on `cpu-evap.stl` at 1 mm the check reports 62 groups, 3 of them real features under two cells and 59 slivers of 0.014 to 0.019 mm around the rim, and both warnings offer Adaptive although Adaptive refuses that mesh. The release note's "about 7 percent slower" for a 1 mm solve-for was the figure before the cache.
34. 2D.6, the clamp arm of `cryostudio::plate_e2e_loop_secondary_curve` (ruling 30(d), item 4). 2D.6 stopped on it and reported that the leading refusal code depends on which side of the pressure-floor boundary the 40th bisection probe lands. Reproduced before ruling, on the 2D.6 build with the arm's zero-length lines: a discharge of 29995 Pa leads with `LOOP_PRESSURE_BELOW_FLOOR`, 30000 Pa with `PUMP_CURVE_NO_INTERSECTION`, 30001 Pa with `LOOP_PRESSURE_BELOW_FLOOR`, 30010 Pa with `PUMP_CURVE_NO_INTERSECTION`. This is E15's recorded behaviour and not something 2D introduced: check "curve (iv'')" in `native/libs/coupled/tests/secondary_loop_test.cpp` accepts either code at a floor boundary and says so, and checks (iv'') and (iv''') pin each side with a mock. The end-to-end arm pinned one side. That held only through the position of the boundary under the old pressure-drop model, and it could not hold on two platforms, because the boundary's 40th binary digit depends on the last bits of the pressure drop. Decision: no engine change in 2D. The arm takes the unit test's form: the run refuses; the first row is either the march-floor `LOOP_PRESSURE_BELOW_FLOOR` row with no curve residual, or `PUMP_CURVE_NO_INTERSECTION` with a message that names the pressure floor; and the reported flow is never the curve runout. Spec 2D test 8's "refusal arms refuse with the same first code" is read, for this arm, as the same refusal class. The shutoff arm and the two floor arms keep their single code. Also accepted from 2D.6's report, subject to its review: the ceiling fixture raises flow as well as power (2 x 600 W at 0.04 kg/s), which the spec's risk table allows, because power alone runs past the table span and raises `SP_PROPS_RANGE`; and the IPA arm of `plate_e2e_loop_secondary.cmake` raises its load inside the script, under ruling 30(d). From 2D.5's review: ruling 8's "a confirming run or a re-mint on the owner's Windows machine" does not apply as written to the native self-golden `validation/golden/expected/native-sp/plate-sp-waterblock.json`. A re-mint on Windows would break the byte gate on Linux, so a Windows mismatch is an owner decision between a per-platform golden and the `CRYO_GOLDEN_BYTE_REFERENCE` tolerance tier.
35. 2A.1, 2A.2 and 2A.3, accepted. 2A.1 is built on ruling 27; its third review checked the zero-floor message fix and ran both gates on the final commit. 2A.2 adds `ColdPlateGeneratorBlock`, `PlateLabState::generator` and `PlateLabState::generatorNotice` to `app_state.hpp`, and 2A.3 adds `AppState::createColdPlate` and `AppState::applyColdPlateGenerator`; both rows are in E18-F1. The [F] read of the header added one commit (`20251ae`): the `generatorNotice` comment now says `copyPlateAuthoring` resets the notice, and the repeated reset in `newDesign` is gone. Decided under ruling 9, for the owner to confirm. (a) In lowering the generator block wins over a `--mesh` override. (b) Parameters that fail validation are treated like a block of an unsupported version: kept verbatim and never rewritten. A `generator` value that is not an object is an unreadable block, not an absent one. (c) The writer patches the block as an object and not as one member, so unknown keys inside a readable version-1 block survive an edit; a block that cannot be read is replaced whole. (d) A design whose mesh name is the sample's sentinel, with a generator block and no embedded geometry, uses the sample, because spec 2A places lowering's sample branch before its generator branch. Only a hand-edited file can carry both. (e) New cold plate adds the centred 200 W die only when the plate has no load, as the spec words it. A fresh design already has the default 30 x 30 mm, 400 W die at (15, 15) mm, so that die is kept. (f) New cold plate does not clear the previous design's IHS block, source bodies, interfaces, jet, loop, transient or material. (g) `generatorNotice` is not part of the history: undo, redo and a cancelled edit drop it, and redo does not bring back the notice of the redone edit. Carried to 2A.4. First, case (d) is not yet consistent: when a session mesh is loaded, `loadDesign` keeps it and the notice says the sample is used, while lowering solves the sample; and the sample staging in `window_staging.cpp`, `plate_e2e_cli.cpp` and `transient_cli.cpp` calls `setPlateMesh` after `loadDesign`, which drops the block. One rule for all paths: the sample is the plate, a session mesh is never kept, the block is kept and written back, and the notice says so. Second, the header of `cold_plate_generator.hpp` says a length within one picometre of zero prints as 0, and only `mmPast` does that. Third, the void-invariant refusal lives in `plate.result`, which undo and redo reset, and a later change of the cell size does not check it again. Carried to 2A.4 or 2A.6: a readable Parallel block replaced by New cold plate keeps the old block's unknown keys and its hand-written `firstPass`, because the file cannot tell a replacement from an edit.
36. 2E.5, accepted. No [F]-owned header changed. A sweep point keeps a `RunRecord` and not the full result. Decided under ruling 9, for the owner to confirm: the heat-load sweep scales each source body's heat regions as well as every rect and body power; cancelling a cycle point releases the coordinator claim at once while the worker still solves it, as plate cancel does; a refused admission uses up its token; and a token-missing event stops the sweep. Carried to 2E.2: `plateSweepBase` uses `plateInput()` plus a copy of `beginRunPlate`'s coolant-fluid rule, because `plateRunInputs()` does not exist yet; 2E.2 switches it to `plateRunInputs()` and deletes the copy. Carried to 2E.6: the wording of Cancel for a cycle point. Not verified: a sweep against a live solver thread (the tests drive the runner with synthetic completions; real solves come with 2E.7), and the memory saved by keeping records.
37. 2D.2 to 2D.6 and 2C.6, accepted, and merged together as ruling 26 requires. With 2D.6 the native battery passes again. The [F] read of 2D.4 covered `types.hpp` and its adapters: `ChannelDpParts`, `ChannelResult::dPParts`, `ResultProvenance::channelsEngineVersion` and the value `e7-sp-native-1.0.0`. Both new optionals are written by `writeOpt` and read by `readOpt`, so an absent value writes no key. The row is in E18-F1. Accepted, beyond the words of ruling 30(c): `dPParts` is also left off when the march's drop was clamped at zero, the one other case where the parts would not sum to `dP`; and `channelsEngineVersion` is stamped in `adaptive_channels.cpp` and not in `adaptive_plate.cpp`, because the loop-station evaluator (`libs/coupled/src/adaptive_station.cpp`) calls `solveAdaptiveChannels` directly. Accepted in 2D.2: the inlet port loss is charged inside bin 0's step, so the existing floor check covers it; the port-loss formula is written inline in `march.cpp` and a unit test checks it bit for bit against `ductPortLossDP`. 2C.6's hand-off check ran on a tree with 2C before the self-golden was committed, as its step line asks. The web gate was not run for this merge although `validation/` changed. The one change there is the new file `validation/golden/expected/native-sp/plate-sp-waterblock.json`. Checked before deciding: the web golden checks read `expected/wasm-cpu` only, `scripts/export-web-core.mjs` names the folders it copies and this is not one of them, and no web test walks `validation/`. Corrected in the records commit: the unit of the Leveque prefactor in the 2D.3 evidence entry, which is `m^{1/3}`. Carried to 2D.7. (a) The failure message in `plate_e2e_coolant.cmake` still says "the 600 W twin"; the fixture is now 1200 W. (b) The 2D.6 evidence entry gives the `EXPECT_ITER` lines as `:1316` and `:1335`; in the committed `CMakeLists.txt` they are `:1320` and `:1342`. (c) In `source_body_test.cpp` an older paragraph says `Qout` on a coupled run is the extracted duty; the RE-PINNED paragraph under it says it is summed over the final solve's Robin faces. Remove or mark the older one. (d) The header of `singlephase_golden_test.cpp` says the byte gate holds on every machine; it is applied on every machine, and whether Windows reproduces the bytes is not yet known. (e) `json_adapters.hpp` does not declare the `ChannelDpParts` adapters. (f) Ruling 30(c) is tested on the Uniform orchestrator only; `adaptive_channels.cpp` has its own copy of the condition and no test of a floored Adaptive channel. (g) Ruling 8's sentence about a re-mint on Windows needed the exception ruling 34 made for the native self-golden; ruling 8 is amended for it, so nothing is left for 2D.7 here. Recorded, accepted: the runout check in `plate_e2e_loop_secondary_curve.cmake` is a literal match on `"mdot":0.8485`, and the non-zero exit and the `ok=0` line already rule out an operating point; the script that recomputed the 2D.2 march by hand was not committed, and the reviewer recomputed each number independently. Not verified, for the Windows machine: every per-environment pin listed in the 2D.5 and 2D.6 evidence entries, among them the bytes of the self-golden, the curve suction, the two ceiling walls, the two residual pins, the E15 dump SHAs and the Waterblock time.
38. 2E.7, 2F.1 and 2E.2, accepted. 2E.2: the [F] read covered `app_state.hpp`: `PlateRunInputs`, `AppState::plateRunInputs() const` and `AppState::cycleRunInputs() const`. `beginRunPlate` and `beginRunCycle` build their requests from the two accessors, so the rules exist once. The row is in E18-F1. New step 2E.2b. 2E.2 was built beside 1C.5, so nothing joins them: `exportStampFor` (1C.5, `ui/export_menu_model.cpp`) still decides `inputs_current` of a cycle or plate export by the revision rule, and its comment says 2E.2 replaces that. 2E.2b switches the cycle items and the plain plate items to `fingerprintInputsCurrent` with `currentCycleFingerprint` and `currentPlateFingerprint`, keeps `plateLoopResultCurrent()` for a loop station and the transient expression for the transient item, as 2E.2's header comment says, and takes the loop-station tooltip item of E17 ruling 39. Tier [O]. Claimed by the Linux session on 2026-11-24. Recorded, accepted in 2E.2: the cache key of `RunFingerprintCache` holds the address of the AppState, and the window has one AppState for its whole life. 2F.1: the [F] read covered `AppState::secondaryLoopIssues() const` (row in E18-F1), the new header `plate_loop_config.hpp`, and the move of `kCoolantFreezeMarginK` to `coolant_table.hpp` with its value and warning text unchanged, so `PLATE_LOOP_ENGINE_VERSION` is not bumped. Corrected in the records commit: the 2F.1 evidence entry said the old gate compiled the graph under the same condition as `secondaryLoopIssues()`; the old gate also skipped the compile after an inlet-source or phase refusal. Recorded: the parser invariants of 2F.1 cover sink, pump and lines. A `plate.loop.fluid` object that `parseCoolantFluidSpec` drops raises no issue; that is left to the custom-fluid editor's verdict (2F.4) and to the panel's rule that an invalid draft is not committed (2F.2). 2E.7: no [F]-owned header changed. Carried to the next sweep step this session builds (2E.6, or 2E.4 if it comes first; the task will name the items). (a) The poll loop in `sweep_cli.cpp` has no bound: if the worker never posts a completion the command hangs until the ctest timeout; give it the bound the sibling CLIs use. (b) A plate point that is ok but carries a Critical warning prints `ok=1` and is still counted as not solved; make the per-point line and the summary agree. (c) `plateDegraded` has two of the three failure conditions of `--run-plate`; add the third, channels expected but absent in the result. (d) A `--sweep-node` id that does not exist is refused without naming the option. (e) `--mesh`, `--frames`, `--select`, `--demo-run`, `--plate-demo`, `--check-layout`, the `--transient-*` flags and `--check-workshop` are ignored without a message on a `--sweep` line. (f) Test 9's check that `netCapacity_W` differs between neighbouring rows rests on a difference of about `1.3 \times 10^{-9}` W, which is solver noise; replace it with a check on a column the swept input moves. (g) The README links the draft `docs/specs/drafts/docs/export-formats.md` and writes a unit as plain `W/m2K`. Not verified, for the Windows machine: the per-environment pins in the 2E.7 evidence entry and everything the three evidence entries list.
39. 2A.4, the reviewer's escalation: three additions to `app_state.hpp` that spec 2A does not list. All three are accepted. (a) `AppState::stageSamplePlate()`. The window, `plate_e2e_cli.cpp` and `transient_cli.cpp` stage the sample through this one function, so ruling 35's rule holds in all three: a design that names the sample and embeds no geometry keeps its generator block. (b) `AppState::ColdPlateGeneratorStatus` and `coldPlateGeneratorStatus() const`. Accepted as a function of the current state alone, which is what makes the card and Run agree after undo, redo and a change of cell size or method. It generates the plate and voxelizes it, so it must not be called every frame: the card reads it through `cachedColdPlateStatus`, and Run calls it once per run. (c) `beginRunPlate` and `beginRunPlateLoop` refuse a generated plate that fails the void check, publish the refusal as the failed `plate.result` and take no claim. Spec 2A refuses at apply only; without the check at Run, an undo or a larger cell size after apply would solve a plate whose wetted set is wrong. The check applies only while the mesh is the one its parameters generate. `detachColdPlateGenerator()` and `regenerateColdPlate()` are the spec's Detach and Regenerate and need no ruling. Before 2A.4 merges: (i) the reviewer's should_fix: typing the stored value back after a refused edit must not record an "Edit cold plate" undo step or clear the result; compare the attempt with the stored block in a pure `plate_panel_model` helper, with a test. (ii) The notice on the sentinel branch must not promise Regenerate for a block that cannot be read, and the read-only reason must not say the embedded mesh is used when the plate is the sample. (iii) The stale `generatorActive` comment in `plate_viewport_model.hpp`. (iv) A merge of the integration branch. 2E.2 rebuilt `beginRunPlate` on `plateRunInputs()`: the refusal stays in `beginRunPlate` and `beginRunPlateLoop`, before the claim, and `plateRunInputs()` stays const and does not refuse. (v) The sweep runner submits through `plateRunInputs()` and so passes the refusal by. A sweep point whose state is a generated plate that fails the void check is refused with the same text and not submitted, with a test in `cryostudio::sweep_runner`. Recorded, accepted: Detach advances `plateInputRevision` although the solve input does not change, as every authored plate write does; with 2E.2 the fingerprint rule reads such a result as current in the history, and with 2E.2b in exports. The Adaptive note is always shown on the default Parallel card. The E18-F1 row is filled when the step merges.
40. 2A.4, 2F.2, 2E.2b, 2E.3 and 2D.7, accepted. 2A.4: the five conditions of ruling 39 are met and the row is in E18-F1. The [F] read covered the merged `beginRunPlate` and `beginRunPlateLoop`: the refusal runs after `startEngineJob` returns and before its coordinator is assigned, so no claim is taken, and `beginRunPlate` builds its request from `plateRunInputs()`. Condition (v) is met in another way than ruling 39 worded it: `SweepRunner::create` refuses the whole sweep, with Run's text, when the state is a generated plate that fails the void check. Accepted: no plate sweep field changes the geometry, the cell size or the ports, so the check gives the same answer for every point. Recorded: a state that fails both the solve-for check and the void check gets one refusal text from the sweep and another from Run; both are correct. 2F.2: built on the uncommitted work a cut-off agent left, which the implementer read and the reviewer checked in full. No [F]-owned header changed. 2E.2b: accepted. The retained-result branch of the image stamp, which 1C.6 added, is joined in the 1C.6 merge commit (E17 ruling 41). Recorded: the evidence entry's list of paths that publish a result with no ledger entry leaves out the void refusals; they publish a result that is not ok, an export of it is disabled, and so no stamp is written. Carried, comments only, to the next step that edits `ui/export_menu_model.hpp`: the stamp-source line for a loop station omits that `plate.result->ok` is also required, and the comment on `exportStampFor` breaks a sentence across lines. 2E.3: accepted. No [F]-owned header changed. After review, solve-for and coupled plate runs add no record, as spec 2E's "Out of scope" says. The autosave part of test 7 is not built; whichever of 1A.4 and 2E.3 merges second adds it, and 2E.3 is now first. 2D.7: accepted, with items (a) to (f) of ruling 37 done; (g) was done in the 2D chain records. Accepted deviations: the native column header is `ΔP` and its entry left `bathStringParity.json`; a local formatter prints Pa below 1 kPa; `PlateChannelTableRow::deltaPKpa` is renamed `deltaP`; the draft `docs/specs/drafts/docs/export-formats.md` was edited because the final file does not exist yet. Not verified, and stated in `docs/design/sp-duct-model.md` itself after review: no citation detail in that note (authors, titles, journals, volumes, pages, years) was checked against the publications, and the coefficients are taken from spec 2D, which names the papers as their source. Someone with the papers should check them before the note is cited outside this repository. 2D.7 changed two files under `src/` (the pressure-drop column entry and one tooltip sentence). They are in because the hold of E17 ruling 31 covers web-only steps; the owner may drop the tooltip sentence if the web app is frozen. Not verified, for the Windows machine: every item the five evidence entries list, among them the GUI of the cold plate card, the loop panel strings on screen and the `.cryoruns` file behaviour on Windows paths.
41. How the build is run, changed on 2026-11-24 after measuring token use: see E17 ruling 43, which holds the text for both epics, including the corrected rule for when the web gate runs.
42. 2A.6 is built now, without one of its parts. Its step line asks for the new labels in `docs/user/getting-started.md`. Step 1D.3 creates that file, and 1D.3 waits for 1A.6, which waits for the owner's decision on the web app (E17 ruling 31). 2A.6 builds the generated serpentine fixture, `plate_e2e_generator.cmake` with its two registrations, the CAD note, the PLAN-v2 amendment and its rows here and in the status table. The labels go to 1D.3, which adds them when it writes the guide, as spec 2A's "Shared with other specs" describes; the line of 2B.6 already provides the same for the port labels. Test 10 (manual build and iterate) is the owner's and stays open.
43. 2F.3, 2F.4, 2F.5, 2F.6, 2E.4, 2E.6 and 2A.6, accepted. No [F]-owned header changed in any of them. The four 2F steps were built in one chain on one lane, and the two 2E steps in another, because each edits files the one before it wrote (E17 ruling 41 records what a side-by-side build cost). 2F.5: the [F] read covered the preview mailbox in `solver_thread.cpp`. The request, its ticket and the finished preview are written and read under the mailbox mutex; the worker copies the request out under the lock and computes outside it. A batch that holds only a preview does not set `busy()`, and the store at the end of a batch does not count a waiting preview, so the Run buttons and the progress line do not see it. The ticket only grows, and the card accepts a completion only for the ticket it waits for, so a preview of an old draft or of a replaced document is dropped. The document-replace hook resets the card state and then discards a waiting request and an untaken completion. Library and custom fluids, whose builders need no CoolProp, are previewed on the UI thread; CoolProp and INCOMP fluids only on the worker. Accepted. Recorded for 2F.5: `solver_thread.hpp` includes `ui/platelab/loop_panel_model.hpp` for the plain-data preview type, so the worker's header depends on a UI model header; `pollCoolantPreview` in `window_app.cpp` is not run by a test; the request does not look at `loop.enabled`, the source or the phase; two checks of `cryostudio::coolant_preview` depend on timing. 2F.3: accepted beyond the spec: `loopCardMessage` in `PlateLabUiState` (without it a refusal shows for one frame), a field helper that can clear an optional key, and three small model functions. Recorded: `resolveLoopFieldBlur` commits a non-finite value such as `1e999` where the plate number field reverts it; the setter then refuses it, so nothing is written, but the two fields answer differently. `chillerSinkStash` is wiped with the rest of `PlateLabUiState` on a plate-changing undo and on leaving Plate Lab, so turning the chiller loop on again after either creates a default sink and not the stashed one; spec 2F records that reset as today's behaviour. 2F.4: accepted: the commit path is `commitCustomFluid` in the editor model, with the same contract as the panel setters; the editor commits on a "Use this fluid" button and not on each blur. For a `fromCycle` sink the editor checks at the authored inlet temperature, while the run anchors near the imposed-load estimate, so a fluid can pass the editor and be refused by the run; the span line says so and the engine stays the authority. Ruling 38's case is covered: an invalid draft is never committed, with a test. Recorded: the undo label "Edit coolant" is defined in two files; a click on "Use this fluid" straight after typing the last value may need a second click, which nobody has seen on screen. 2F.6: accepted: the Evaporator Apply press is a frame request in `PlateLabUiState` that `window_app.cpp` drains, which leaves the [F]-owned `loop_panel.hpp` unchanged; the pump-curve plot uses the authored pump's coefficients, because `PlateLoopResult` does not carry them, and is drawn only while the loop result is current; `fmtLoopDeltaP` repeats 2D.7's rule for Pa below 1 kPa, because that formatter is local to another file. Carried to 2F.8, to be fixed there: the Reynolds row decides laminar flow with its own constant (`kLineLaminarReynolds`) and never reads the engine's `laminar.supply` and `laminar.ret`; a transition threshold is solver knowledge and must not be repeated in a UI model. Also carried to 2F.8, comments only: the label-length and span-text comments in `coolant_fluid_editor_model.hpp`, the `yLabel` comment in `loop_panel_model.hpp`, the comment in the `afterDocumentReplaced` hook, and the claim in `loop_panel_model.hpp` that `resolveLoopFieldBlur` uses the plate field's parse rule. 2E.4: accepted after three review rounds. Beyond spec 2E's change table: `plate_viewport.hpp` gains `PlateViewportDeps::retainedResultFacts`, so the viewport prints the stale cause from the shell's ledger and fingerprint cache; `runMetricScreenUnit` in `run_record.hpp` becomes public, so the panel and the CSV share one screen-unit rule (CSV bytes unchanged). No history action is a document edit: each is a write to the `.cryoruns` sidecar. The three items of ruling 32 are done: 2E.3 built the two reading rules (a 0-byte file, a baseline that names no record) and 2E.4 shows the status line for a blocked sidecar. 2E.6: accepted. The seven corrections (a) to (g) of ruling 38 are one commit (`466fcb5`) with tests, and the window is another. The Cancel text of ruling 36 never says the solve has stopped. Recorded: the window tells whether a sweep started by comparing the stop text and keeps its own counter beside the controller's sweep id, since the clean way needs `window_async_controller.hpp`; the plot draws no y-axis label; the CSV header of a compressor-speed sweep stays `sweep_value_rev_per_s`. 2A.6: accepted under ruling 42. It corrects ruling 35 and the 2A.2 and 2A.4 evidence on one point, which the reviewer showed with a probe: any readable version-1 block keeps its unknown keys under any replacement by New cold plate; a hand-written `firstPass` is kept only when a Parallel block replaces a Parallel block; only a block of another version or an unreadable block is replaced whole. Behaviour is unchanged. The two new tests compare SHA-256 values in `native/tests/fixtures/plate-generated-serpentine.sha256`, minted on Linux aarch64. Under ruling 8 they pin this environment: if Windows produces other bytes the two tests fail there, and what to do is the owner's decision, never a re-mint on that machine. The script passes `--check-plate-mesh` as spec 2A words it, but the CLI does not evaluate that flag on a save with no run flag, so the script checks the plate's extents from the saved positions. Carried to 1D.3: the on-screen labels that the 2A.6 evidence entry lists, and the new Builder note of 2F.6 if the guide quotes it. Not verified, for the Windows machine and the owner: nothing in these seven steps was drawn or seen in a window, so every layout, label, plot and click is untested; the walkthroughs (2A test 10, 2E test 10, 2F test 12) are the owner's; whether Windows reproduces the 2A.6 pins; and every `_WIN32` path at run time.
44. 2F.8, accepted, and the phase-2 adversarial review under E18-F1. 2F.8: no [F]-owned header changed and no engine byte moved. The five findings ruling 43 carried to it are fixed with tests: the Reynolds row reads the engine's `laminar.supply` and `laminar.ret` and the UI constant is deleted. Its PLAN-v2 amendment records E15 as adopted, as spec 2F's change table asks; the amendment carries no decision number. Test 12, the walkthrough, is written as a script and marked NOT RUN; the values beside it are headless values from Linux. The review ran on 2026-11-24 on the merged tree at `11496fa`, after every phase-2 step that is not on hold had merged. Five areas were each read by one Opus reviewer told to find defects, and each finding was then checked by a second reviewer told to refute it: the generator (2A), the run inputs and fingerprints (2E), the plate frame and ports (2B), the pressure drop (2D) and the heat transfer (2D). The reviewers ran probes against the built binaries and changed no file. They did not cover: anything drawn in a window, the web side, Windows, the primary sources of the correlations, the secondary-loop closure beyond what it reads from the plate, the transient's use of the single-phase closure, and the `.cryoruns` merge under concurrent writers. Confirmed: two blocking findings, seven that should be fixed, and twelve notes. Each is fixed in one of three new steps or recorded here. Blocking, 2E: `PlateSimInput::solveFor` (the designated source and the junction-temperature limit) is not in the plate fingerprint. A solve-for result exports `inputs_current=true` after its limit, its source or its on/off state changes, and a recorded forward run reads current while solve-for is on. Rulings 38 and 40 moved the exports to the fingerprint rule on the assumption that the hash covers every input; before them the revision rule answered this case correctly. Step 2E.8 fixes it, present only when set, so that a state without solve-for keeps its fingerprint and recorded histories stay valid; it also walks every field of `PlateSimInput` and `SystemSpec` once against what is hashed. Blocking, 2D: a connected cavity of several parallel legs, such as a headered manifold, sums its legs into each bin while the hydraulic diameter stays one leg's, so `\gamma = A_c / D_{h,c}^2` grows with the number of legs. Four square bores get the values of a flat duct: `\alpha = 0.064` where it is 1, a fully developed Nusselt number of 7.26 where it is 3.61, and friction about 1.55 times too high. The heat transfer coefficient is up to about twice too high, so the peak temperature is too low, with no warning. Before 2D this geometry used 4.36, so 2D made it worse. To be fixed, 2D: on the voxel grid every inlet-port cell is a geodesic seed at `s = 0`, so a port box `k` layers deep puts `k` layers into bin 0 and shortens `L`. `A_c = V/(L + dx)` is then too large, and the shape, the port loss and h move with the depth of the port box; the sample plate reads `\alpha` about 0.70 where it is 0.8, and the generated serpentine about 0.56 on a square channel. The mid-flux acceleration, at constant density, telescopes to `(G_{last}^2 - G_0^2)/(2\rho)`, so the first and last bins' areas are reported as acceleration: 3.9 Pa of 63.9 on the Waterblock and about 500 Pa of 4963 on the generated serpentine, with no heating. The [F] read of the reviewers' outputs found the same cause in the friction and in h: the binned areas give the march a mass flux per bin that jumps at empty and doubled bins and at turns. A straight bore shows pressure steps of +62 and -59 Pa beside a typical 1 Pa, and the friction of the sample plate moves by about 7 percent with the depth of the inlet box. Spec 2D kept the per-bin flux and listed the empty and doubled bins as an accepted edge case. Step 2D.8 corrects the model under D-E18-6, beyond spec 2D's letter, in four points. (i) `A_c` is the median cross-section of the stations between the port regions; a station is one voxel thick along the geodesic, so on a straight run it is the exact section. (ii) The number of legs `N` is the median number of connected components of a station, and the duct shape comes from one leg, `\gamma = (A_c/N)/D_{h,c}^2`, with an Info warning that names `N`, the equal split it assumes and that header losses are not modelled. A cavity the geodesic flags as branched keeps the square values. (iii) On the voxel grid the march runs at the channel flux `G_c = \dot{m}/A_c` in every bin, for the Reynolds number, the friction, h and the acceleration, which is then `G_c^2 (1/\rho_{out} - 1/\rho_{in})`. The per-bin hydraulic diameter stays. (iv) Adaptive keeps its per-bin flux, because its areas are CAD sections, and gets the same section and leg count. What this gives up is recorded: on the voxel grid a channel whose section truly changes along its length runs at its median section, and a header narrower than its legs has its friction under-predicted; header, turn, contraction and expansion losses were already left to follow-up 2D-B. The engine version goes to `e7-sp-native-1.1.0`; the self-golden, the loop fixtures, the 2A.6 dump pin and the walkthrough values that 2F.8 has just recorded all move and are re-minted with reasons. The two-phase and supercritical marches read the same binned areas; this review did not examine them, and 2D.8 must leave them byte-identical. The Waterblock figures of ruling 30 (2288.7 W/m²K, 325.1 K, 62.6 Pa) were taken before 2D.4 added `extraLength` and are superseded; after 2D.8 the figures of record are those in `docs/design/sp-duct-model.md`. To be fixed, 2A and 2B, in step 2A.7: `applyColdPlateGenerator` measures the load carry from the old block's parameters and not from the mesh in place, so loads drift when the two differ; apply keeps the sample's name on a generated plate, so a save without embedded geometry reopens as the sample; the window's transient Run does not apply the void refusal that the steady Run, the sweep and `--run-transient` apply (read from the code, not seen in a window); the stored ports of a generated plate are adopted on open and not derived from the block (the second reviewer rated this a note, because native saves always write the derived values; it is fixed anyway, since spec 2A says the ports are never stored as coordinates); and hiding a component carries the ports by the shift of the plate's bounding-box minimum but leaves the top- and bottom-face loads, the IHS block and the analytic bodies behind, so a die moves on the plate with no message. 2A.7 carries every plate-local item by the same shift. That changes what D-E14-7 left as it was for x and y; its reason covers tagging a component, which is refused outside the plate's lattice, and not hiding one. Notes fixed in the same steps: `cancelPlateEdit` restores inputs without advancing `plateInputRevision` (only a test calls it); the ambient attach to a cycle spec is written in four places; a face pick that is not on the bounding-box plane puts the port box in the air above the plate; `checkPorts` in a UI file repeats two rules of `simulate.cpp`; the split row prints "acceleration -0 Pa"; the Total ΔP row prints kPa above a split row in Pa; the 2D.6 entry gives a Reynolds number of 348 where the march's is about 990; and the banners of the three channel couples name old versions. Recorded, not fixed: after an undo back to a cycle result's exact inputs the Results banner says stale while the export and the history row say current, which spec 2E allows; and the one-component check of a serpentine cannot see passes merged by a coarse grid, which the reviewer did not show happening. E18-F1 stays open until 2D.8, 2E.8 and 2A.7 have merged and the reviewers' probes have been run again on the merged tree.
45. 2D.8, 2E.8 and 2A.7, accepted, and E18-F1 closed. The three steps answer the phase-2 adversarial review of ruling 44 and merged together on 2026-11-24. 2E.8 was approved in one round and changed no [F]-owned header. The solve-for designation, which is the source and the junction-temperature limit, enters the plate fingerprint's envelope only when it is set. A loop station's solve-for enters the loop fingerprint the same way, which the task did not name. A state without solve-for keeps its hash, so recorded histories stay valid. The walk of `PlateSimInput` and `SystemSpec` against what is hashed found no other gap. The ambient attach has one definition, `compileGraphForRun` in `compile.hpp`, a tier [O] header. The tests pin five fingerprint values, the first real ones in the native battery, and they were minted on Linux. 2D.8 was built as ruling 44 wrote it and then amended twice by [F]. The first build was cut off before it committed its evidence entry, and the [F] session committed that entry unchanged except for its web gate line. Two points of the first build are accepted as built. The generated serpentine reads `\alpha = 0.837` where test (e) asked for 1 within 0.05: `A_c` is exact, the median hydraulic diameter is 3.984 mm on a 4 mm channel, and `\alpha` has an infinite slope at `\gamma = 1`. `f\,Re` and the developed Nusselt number are within 1 percent of the square's, so the test asserts those and not `\alpha`. On Adaptive, point (iv) is built as `A_c = V/L` and `N = 1`, not as a station section and a leg count: the Adaptive centreline already refuses a channel with more than one section contour, no port cell is a geodesic seed there, and its dumps are byte-identical before and after. The first build did not remove the dependence on the depth of the inlet box. Every wall face inside the inlet port region sits at `s = 0` and took bin 0's entrance coefficient, which the channel flux had raised, so the sample plate's peak at 200 W fell 1.82 K from a one-layer to a five-layer box. Point 5 is added to the four of ruling 44: on the voxel grid a wall face whose void cell is an inlet-port cell takes the developed value `h = Nu_{dev}\,k/D_{h,c}`, at the channel flux and bin 0's properties, and the entrance origin stays at the port edge. A residual stays and is accepted: a deeper inlet box still lowers the peak by 0.015 to 0.029 K per layer on the cases measured (0.25 to 0.49 K before), which is 0.068 K from one to five layers on the sample plate. Its mechanism is measured in the tests. One more inlet layer changes the wall conductance by about `(h_{dev} - h(L))\,P\,\Delta x`, so the total falls by 0.8 percent per layer; the peak falls all the same, because the entrance profile moves one layer toward the hot spot and the coefficient under it rises by about 0.8 percent. Test (ii) is therefore a bound, 0.004 of the peak's rise above the inlet per layer, and it fails on the tree before the amendment. The first amendment had asked for a sign, which the build could not meet and which was wrong to ask. The alternative, measuring the entrance profile from the start of the port region, is rejected: the build agent measured the peak rising by 0.24 to 0.43 K per layer with it. What point 5 costs is recorded. With a one-layer inlet box the sample plate's peak rises from 339.55 to 340.74 K and its mean coefficient falls from 2295.8 to 2001.2 W/m²K; on the Waterblock golden the peak rises 1.65 K and Rjc by 10 percent. The mean coefficient now falls as the box deepens, by 3.5 percent from one to five layers, because it counts the port walls. The manifold peaks 0.21 K above the four separate bores at 0.02 kg/s and 200 W, where the first build had it 0.009 K below; its headers lie inside the channel and their flow and losses are not modelled. A real inlet plenum can have a higher coefficient on its walls than the developed value, so the rule errs to the warm side there. The engine version stays `e7-sp-native-1.1.0`, because the first build's values never merged. Re-minted with reasons: the native single-phase self-golden (SHA-256 `93e8594d…`, 699,172 bytes; Tmax 326.4179 K, Rjc 0.11817 K/W, ΔP 64.3 Pa), the `solver_thread` pin, the curve-arm suction pressure, the generated-serpentine dump pin and the E15 loop SHA-256 values with the walkthrough figures. The figures of record are those in `docs/design/sp-duct-model.md`. One figure is corrected: the first 2D.8 entry, and an [F] report made from it, gave the old movement as 1.40 K from one to five layers. That row was a four-layer box; from one to five the peak moved 1.82 K. The amendment entry appends the correction. The four E18-F1 rows of 2D.8 are the version value in `types.hpp` and three banner comments; no declaration changed. 2A.7 escalated twice. Its seven items are built as ruling 44 lists them, and [F] added three rules. (a) The datum carry. Plate-local items are measured from the minimum of the plate's bounding box, so a hide or a show of a component moves that datum and every placed coordinate is carried. One definition now carries the ports, the bath seal, the face loads, the IHS block, the analytic bodies and the jet target. Plain arithmetic does not return a value after a hide and a show, since `fl(fl(x - s) + s) \neq x` in general: 0.007 came back as 0.0069999999999999993. [F]'s first rule, a memo of the last datum and the last value, failed after the undo of a show, because undo restores the values from the document snapshot and not through the memo. The rule as built keeps, for each carried coordinate, a list of anchors `{axis, base, anchor}`. An anchor gives `base` when the datum equals `anchor` bit for bit, and `base - (d - anchor)` otherwise. A carry from the datum `before` to `after` takes the newest anchor on the coordinate's axis that gives the current value at `before` bit for bit, adds an anchor at the current value when none does, and writes what that anchor gives at `after`. A hide and a show in either order, with an undo, a redo or a cancelled edit between them, return every value bit for bit. The memo is session state and is not written to the design file. Not covered, and said in the release note: a design saved while a component is hidden and opened again starts from the saved values; and a carry that finds a different number of placed items empties the memo, so the values then present come back by plain arithmetic and can differ in the last digit. Items are matched by position, so a removal and an addition that leave the count unchanged are not detected. (b) The face pick. When the air above the picked face is walled in on four sides and an interior void lies under it, the pick is refused with `PortPickRefusal::RecessOverCavity`, because a click cannot tell an open bore from a recessed lid, and the user types the box. Walled in with no void under it keeps the bore reading; a blind recess then reads as a bore and the port check flags its box. A lower face that is not walled in puts the box at the void's roof. (c) The port notice of a generated plate appears only when the file states a port that differs from the derived one. The [F] read covered `app_state.hpp` (`PlateDatumCarryAnchor`, `PlateDatumCarryEntry`, `PlateDatumCarryMemo`, the member `plateDatumCarry` and two corrected comments), `plate_geometry.hpp` (the new refusal value, its text and the probe comment) and the carry code in `loadmap.cpp`. No engine version, golden or pin moved in 2A.7. E18-F1 is closed. Both conditions of ruling 44 are met: the three steps merged, and the reviewers' probes were run again on the merged build at `d6aab41`. The status table's wave 18 entry lists what each probe showed. Recorded, accepted: the three fix steps changed [F]-owned headers after the adversarial review. Each change has its E18-F1 row, was read by [F] and was reviewed in its own wave by a reviewer told to find defects; no second review of the whole phase was run. A later change to an [F]-owned header reopens E18-F1, and 2B.6 still confirms the `types.hpp` row of 2B.1 (ruling 5). One fault of the merge is recorded: the helper that unions table rows keyed the E18-F1 table by its first cell and dropped the second 2A.7 row. The row is restored from the step branch, and the helper now keys a table with several rows per step by its first two cells.
46. The web app is frozen: the owner's decision of 2026-11-24, in the `docs/PLAN-v2.md` amendment of that date and E17 ruling 45, which holds the reading for both epics. For E18: 2A.5 and 2F.7 are struck and not built. 2B.6 loses its web half (the frame-warning flag, its card text and test 11), keeps its release note, PLAN-v2 amendment, `CLAUDE.md` and `AGENTS.md` lines, the confirmation of the E18-F1 row and the manual script, and needs 1A.6a where it needed 1A.6. D-E18-8 is superseded; the refusal it asked for, of a generated plate the web has no geometry for, is part of step W1 in the E17 kickoff. Ruling 23's hold ends.
47. 2B.6, accepted. Merged on 2026-11-24 (wave 22), docs only, without its web half (ruling 46). It wrote the release note, the PLAN-v2 amendment "E18 2B: click-to-place ports" and two items in the "Document state" block of `CLAUDE.md` and `AGENTS.md`: ports are plate-local and resolve through `resolveChannelPorts` from the mesh bounding-box minimum, and a stamped engine version has one definition. It also confirmed the E18-F1 row of 2B.1 for `cryo/types.hpp`, which ruling 45 left to it: every declaration the row lists exists, and 2B added nothing to the header that the row omits. The row names `e7-sp-0.3.0` for the single-phase version and the header now holds `e7-sp-native-1.1.0`; rows 2D.4 and 2D.8 record that change, so the table is a complete chain and E18-F1 stays closed. Test 12, the manual GUI script, is written into the status table with the labels the code has, plus two steps from rulings 24 and 31, and is marked NOT RUN. The merge gate showed that one case of `cryostudio::coolant_preview` (2F.5) depends on thread timing; E17 ruling 46 records it, and it is carried to the fix step that follows the phase-1 review.
48. One test defect goes to a step. E17 ruling 46 recorded that a case of `cryostudio::coolant_preview` (2F.5) depends on thread timing: it asserts that the second of three previews is never computed, which holds only if the worker has taken the blocking plate run before the second preview is submitted. Step 2F.9 makes the case deterministic without weakening what it proves and without changing the mailbox. The phase-1 review (E17 ruling 49) found nothing in a phase-2 header; two of its fixes touch phase-2 state all the same: 1B.7 restores unknown keys of `plate.generator` across an undo, which E18 ruling 35 (c) makes part of the contract, and 1B.8 changes the save path of the transient draft.
49. 2F.9, accepted. Merged on 2026-11-24 (PR #160). The case of `cryostudio::coolant_preview` now waits until `SolverThread::progressSnapshot()` shows the plate run's token with a job phase before it submits the second preview. The worker publishes a phase for a token only after it has taken the job out of the mailbox, so from then on the two later previews can only replace each other. No product code changed and no check was weakened; a wait that never succeeds fails the test. The race did not reproduce on this machine: 0 failures in 600 runs under load before the change and 0 in 600 after. The evidence for the fix is therefore the argument from the worker's code, which the reviewer checked line by line, and not a failing run. One way to fail remains and an existing check catches it: the plate run could finish before the second preview is submitted. Two phase-1 fixes that touch phase-2 state have also merged (E17 ruling 50): with 1B.7 the unknown keys of `plate.generator` survive an undo across a save, which ruling 35 (c) makes part of the contract, and with 1B.8 a pending transient draft is committed as one labelled undo step on every save path and on a Run.
50. `cold-plate-parallel` is created Uniform (owner decision of 2026-11-24; E17 ruling 52 and step 1D.9). Spec 2A says that `createColdPlate` gives the parallel pattern Adaptive with a minimum cell size of 0.5 mm. E17 ruling 48 records the owner's rule that no template may have defaults whose first run ends with a resolution warning, and the investigation of E17 ruling 51 measured this template: the Adaptive default takes 111 s, reaches two levels and ends 0.89 K below a Uniform run at 0.25 mm, while Uniform at 0.5 mm ends 0.143 K below that run in 2.4 s. The owner decided on 2026-11-24 that it becomes a Uniform template ("sure, let's switch to uniform"). When step 1D.9 merges, `createColdPlate` gives the parallel pattern Uniform at 0.5 mm with a notice, as the serpentine pattern has. The spec is not edited; this ruling records the difference. What does not change: test 1 of spec 2A. The generated parallel plate must still prepare under Adaptive, which `plate::cold_plate_generator` pins, and the user can still choose Adaptive in Plate Lab. For V3 and gate 2: the reference case is a parallel-bore plate. The predict bridge must state the discretization of every predicted point and set it itself; it must not take whatever the template gives. A Uniform run has no Resolution check, so the twin comparison of V4 and V5 carries the resolution evidence for these runs: a predicted point is run at two voxel sizes and both are filed.
51. Step 1D.9 of E17 merged on 2026-11-24 (PR #167; E17 ruling 56), so ruling 50 is in effect: New cold plate > Parallel is created Uniform/manual at 0.5 mm, like the serpentine. Two things in that step touch E18. First, by E17 ruling 55 a creation through New cold plate now sets the voxel size to 0.5 mm whatever the mode and clears both cell caps every time; Regenerate and Apply of the generator keep what the document has. Second, the test of that ruling found that New cold plate keeps a non-empty `load` (by design since 2A.3), so a TEC stage of an earlier template is carried into the new cold plate and changes its creation notice, in 2 of 121 ordered pairs of templates; a `jet` array of the 404a jet template is carried too. Neither is changed. Whether a creation should start from a wholly fresh plate section is the owner's question in E17 ruling 55. The tooltip of New cold plate now reads "Both patterns solve on Uniform." Spec 2A is still not edited; where it says the parallel plate opens Adaptive, ruling 50 governs.

## Milestones

Each line is one build step and one pull request. "Tests" names the acceptance tests of the spec by
their number in that spec. Tests listed first are the ones the spec's build step names; tests after
"also" are this kickoff's mapping of the spec's "Acceptance tests" section onto the step that builds
the code they test. "Needs" lists the prerequisite steps the spec states; within one spec the steps
land in number order, and the cross-lane waits from the Software plan are in
[Landing order and shared files](#landing-order-and-shared-files). A milestone gate
closes when every row of that milestone in the status table carries verified evidence. It is not an
[F] gate; the phase-2 [F] gate is the adversarial review under [E18-F1](#e18-f1--contract-header-changes).

### α — 2B Click-to-place ports

Spec: [2B-click-to-place-ports.md](specs/2B-click-to-place-ports.md).

- [x] [O] 2B.1 — Port frame fix, both engines — alias the native single-phase stamp to `types.hpp`, add `resolveChannelPorts` and use it at the six native and web couple call sites, bump E1, E7-SP and E7-SC on both engines and regenerate what moves. Tests: 1 Ports resolve on an offset grid (`plate::label`); 2 Solve invariant to translation (`plate::singlephase_unit`); 4 Web mirror and goldens (`label.test.ts`, `npm run gates:web`); 6(a) centred import (`app::app_state`); the full native ctest battery; also 3 Single-phase stamp has one definition (`cryostudio::solver_thread`). Needs: nothing. Lands before 2D touches `singlePhase/couple.cpp`.
- [x] [O] 2B.2 — Ports follow the plate — `carryPortsWithDatum` at both datum sites, the carry trigger table comment, and ports cleared with a notice on a load-face change. Tests: 6(b) datum carry and 6(c) load face (`app::app_state`). Needs: nothing.
- [x] [O] 2B.2b — Follow-up E18-FU2 — in `plate_import.cpp`, the legacy-bindings migration restores the saved import settings as `loadDesign` adopts them, so saved ports and side-face loads keep their values and only the migration notice is shown, with `plate_import_test` cases for a hidden body, a renamed STL with a saved `-y` face, and equality with the embedded-geometry load. Tests: `cryostudio::plate_import`. Needs: 2B.2. Added by [F] ruling 20, amended 2026-11-23.
- [x] [O] 2B.3 — Probe and box sizing — `portBoxFromFacePick`, the inward CAD probe that sizes a port box from a face pick. Tests: 5 Probe builds the expected box (`app::plate_geometry`). Needs: nothing.
- [x] [O] 2B.4 — Viewport tools and overlay — Place inlet and Place outlet tools, click refusals, port commit, `placePort` wiring and the port wireframe. Tests: 7 Refusals, refusal cases (`cryostudio::port_placement_model`). Needs: 1B's `markUserEdit` (1B.1), so one pick is one undo step.
- [x] [O] 2B.5 — Checks and Channels card — Uniform port-check cache, Adaptive prepare verdict, typed port fields, status line, and the generator lock on every port writer, dormant until 2A. Tests: 8 Adaptive prepare verdict (`cryostudio::solver_thread`); 9 Typed field reducer and 10 Generator lock (`cryostudio::plate_panel_model`); also 7 Uniform check cases (`cryostudio::port_placement_model`). Needs: 1B, for typed-field undo. Must merge before 2A.4.
- [x] [S] 2B.6 — Docs, manual pass — release note, PLAN-v2 amendment, CLAUDE.md and AGENTS.md lines, confirmation of the E18-F1 row, manual GUI script; the web frame-warning flag, its card text and test 11 are struck ([F] ruling 46). Tests: 12 Manual GUI script. Needs: 1A.6a (the combined rule block) and 1A's Save for manual step 9; adds the port labels to `docs/user/getting-started.md` if 1D.3 has merged.

Gate α: tests 1 to 12 pass with evidence in the status table. The native battery shows no failure
beyond the baseline exception. `npm run gates:web` passes, with `goldens:check` as a tolerance gate
here, and every web expected file that 2B.1 regenerated is listed for re-minting on win32/node24.
The version bumps are in `docs/RELEASE-NOTES.md` and a dated PLAN-v2 amendment. The `types.hpp`
diff is in E18-F1.

### β — 2C Thin-feature warning

Spec: [2C-thin-feature-warning.md](specs/2C-thin-feature-warning.md).

- [x] [O] 2C.1 — Measurement module — `thin_features.{hpp,cpp}` with paired ray probes, grouping and the Lost or Unresolved rule; `kMinCellsAcross = 2`; `floorToTwoSigFigs` moved out of the voxel advisor. Tests: 1 Fin measured as one group and 2 Gap, rotated fin, plain box, determinism (`plate::thin_features`); `app::voxel_advisor` stays green. Needs: nothing. Lands early, because 2A.4 calls this header.
- [x] [O] 2C.2 — Uniform integration and codes — measure in `preparePlate` before the NO_SOLID_VOXELS guard, register the three codes, add the `compareWarningSets` filter. Tests: 3 Uniform Lost, Unresolved, clean, refusal (`plate::thin_features`); 6 Parity filter (`golden_support_test`); 8 Registry (`warnings_registry_test`). Needs: nothing. Must exist before 2D's web tie-back lands in 2D.5.
- [x] [O] 2C.3 — Adaptive integration — measure once per simulate, classify against the partition, Warning diagnostics with location, publish append and refusal suffix, with no edit to `preparePlateReport`. Tests: 4 Adaptive straddle, in-leaf refusal, unresolved (`plate::adaptive_plate`); 5 Adaptive bypass paths (`adaptive_rebind_test`, `cryostudio::solver_thread`). Needs: nothing.
- [x] [O] 2C.3b — Adaptive two-cell rule along the probe — classify by the cell widths the probe segment spans, `S = \sum_i \ell_i / h_i`, name the smallest crossed leaf in the message, and show that the four pool presets no longer warn by default while a one-cell wall, a 1.1-cell wall that straddles a leaf face and acceptance test 4(c) still do, with the verdict unchanged when a wall moves by whole leaves. Tests: `plate::adaptive_plate`, `cryostudio::e16_defaults`. Needs: 2C.3. Added by [F] ruling 21, amended 2026-11-23.
- [x] [O] 2C.4 — Headless fixture and e2e — thin-fin STL and design fixtures and `plate_e2e_thin.cmake`. Tests: 9 Headless end-to-end (`cryostudio::plate_e2e_thin`). Needs: nothing.
- [x] [O] 2C.5 — Battery, timing, docs — full local ctest, fixes to tests that assert exact warning lists, timing and false-alarm count on `cpu-evap.stl`, PLAN-v2 amendment and release note. Tests: 6 existing gates (`plate::system`, `plate::tec_golden`, coupled golden and `app::voxel_advisor` with no expected-file edits); the full native ctest battery. Needs: nothing.
- [x] [O] 2C.5b — Thin-measurement cache and carried engine notes ([F] ruling 28) — a cached thin-feature measurement passed through a trailing `preparePlate` parameter and reused by the solve-for and cycle-coupled orchestrators, with the engine items of ruling 18. Tests: a count of measurements across repeated preparations, warnings byte-identical with and without the cache, and the three repeated-preparation timings of 2C.5 taken again. Needs: 2C.5.
- [x] [O] 2C.6 — Hand-off check with 2D — run 2D's self-golden input on a tree with 2C before 2D.5 first commits that golden, and confirm any THIN_FEATURE entries are in it. Tests: 7 2D native self-golden hand-off. Needs: only 2D's golden input; the Software plan runs it after 2D.4 and before 2D.5. It is not a prerequisite of 2C.

Gate β: tests 1 to 9 pass, test 7 at the hand-off, and test 10 (thermal engineer GUI script), which
no step names, is recorded. Temperatures and every numeric result field are unchanged, so there is
no version bump. The timing and the false-alarm count on `cpu-evap.stl` are recorded for D-E18-4.

### γ — 2D Corrected coolant pressure drop and laminar heat transfer

Spec: [2D-corrected-coolant-pressure-drop-and-laminar-heat-transfer.md](specs/2D-corrected-coolant-pressure-drop-and-laminar-heat-transfer.md).

- [x] [O] 2D.1 — Duct module — `singlePhase/duct.{hpp,cpp}` with the duct shape, laminar friction, `Nu_{H1}` and `Nu_{T}`, apparent friction and `singlePhaseDuctNu`, with no caller yet, so every gate stays byte-identical. Tests: 1 Formula check values and 2 Shape from fixtures (`plate::duct`). Needs: nothing.
- [x] [O] 2D.2 — Momentum rewrite — the march charges apparent friction from the duct shape, port losses and mid-flux acceleration; single-phase pins break from here. Tests: 3 March identities (`plate::singlephase_unit`). Needs: nothing.
- [x] [O] 2D.3 — h field and transition — `liquidH` calls `singlePhaseDuctNu` with bin edges. Tests: `ctest -L plate` passes except the single-phase pins. Needs: nothing.
- [x] [O] 2D.4 — Result plumbing — duct shapes in both orchestrators, `ChannelResult::dPParts`, `ResultProvenance::channelsEngineVersion`, the native-only version `e7-sp-native-1.0.0`, JSON adapters, and `;channels=` in 1C's `engineStamp` with the member-count pin moved from 8 to 9. Tests: 5 Engine stamp covers channelsEngineVersion (`export_stamp_test`); the `plate_cli_json` presence-rule cases. Needs: 2B.1 (the spec says "2B merged"; the Software plan reads that as 2B.1) and 1C.1.
- [x] [O] 2D.5 — Self-golden — byte-gated native self-golden `plate-sp-waterblock.json` that fails when missing and is generated only when missing; `cryostudio::solver_thread` re-pinned from it. Tests: 4 Native self-golden (`plate::singlephase_golden_test`). Needs: 2C.1 to 2C.5 merged and the 2C.6 hand-off run.
- [x] [O] 2D.6 — Re-pins and qualification — curve cmake, both EXPECT_ITER pins, the ceiling fixture, the flow-split convergence check, the E16 Waterblock three-process rerun, and re-dumped loop fixtures with the E15 SHAs and walkthrough values re-recorded. Tests: 8 Loop and coolant e2e; 10 E16 Waterblock qualification. Needs: 2D.5. Lands before 2F.
- [x] [O] 2D.7 — UI, release notes, docs, review — model chip and tooltip, pressure-drop split row, channel-table units, string-manifest entry deleted, web tooltip sentence, split rows in 1C's `plate_summary`, `docs/export-formats.md`, `docs/design/sp-duct-model.md`, PLAN-v2 amendment and the D-E7-8 annotation. Tests: 6 Plate summary split rows (`export_tables_test`); 7 Other paths unchanged (`ctest -L plate`, `-L app`, `npm run gates:web`); also 9 Results presentation and 11 Manual GUI check. Needs: 1C.2 for the export rows, and 1D.3 if `docs/user` quotes the old chip.
- [x] [O] 2D.8 — Duct model corrections ([F] ruling 44) — section between the ports, shape per leg with an Info warning, channel flux on the voxel grid, the same section and leg count on Adaptive; engine version `e7-sp-native-1.1.0`, self-golden and pins re-minted with reasons; four notes of the review. Tests: port-depth invariance; adiabatic straight bore; manifold equals separate bores; a wide slot stays one leg; the generated serpentine reads a square duct. Needs: 2D.7.

Gate γ: tests 1 to 11 pass. Native single-phase results stamp `e7-sp-native-1.0.0` and the web stays
at the 2B value with no web expected-file change. Two-phase, supercritical, bath, E0 and transient
results pass unedited. The E15 loop SHAs and walkthrough values are re-recorded with the platform
they were minted on. The `types.hpp` diff is in E18-F1. V5 runs as soon as 2D.6 merges.

### δ — 2A Parametric cold-plate generator

Spec: [2A-parametric-cold-plate-generator.md](specs/2A-parametric-cold-plate-generator.md).

- [x] [O] 2A.1 — Generator core — `cold_plate_generator.{hpp,cpp}`: `ColdPlateSpec`, the breakpoint-grid cavity emitter, role-derived port bands, validation and JSON parse and write, with no app wiring. Tests: 1 Adaptive qualification is pinned, 2 Uniform classification and ports follow resize, and 3 Geometry, determinism and validation (`plate::cold_plate_generator`). Needs: nothing.
- [x] [O] 2A.2 — File block and lowering — `plate.generator` writer and patch, `loadDesign` reset and adoption, regeneration in lowering, and `copyPlateAuthoring`. Tests: 5 Document-state registry row (`document_revision_test`); 6 Save, reopen and lowering parity (`app::geometry_document`). Needs: 1A (the spec and the Software plan both say "1A"); the parts it names, the mutation-family test and the `documentDirty` contract, land in 1A.1.
- [x] [O] 2A.3 — Create, apply and carry — `createColdPlate`, `applyColdPlateGenerator`, `carryFootprintByCentre`, the generator guard inside `carryPortsWithDatum`, creation-method ids, the generalised void invariant and clear-on-replace. Tests: 4 Edit keeps loads, ports, mode and undo (`app::cold_plate_state`). Needs: 1B's `markUserEdit` (1B.1) and 2B.2 (carry trigger table and `carryPortsWithDatum`).
- [x] [O] 2A.4 — Native UI — "New cold plate" button, "Cold plate parameters" card, Detach and Regenerate, and `generatorActive` passed to 2B's lock. Tests: 7 Card presentation (`cryostudio::plate_panel_model`). Needs: 2B.5 and 2C.1.
- [O] 2A.5 — Struck on 2026-11-24 and not built: the web app is frozen ([F] ruling 46); its refusal is part of W1 in the E17 kickoff. Was: Web preservation — `generatorRaw` plumbing, the desktop-only note, the `runPlate` refusal and Run disabled while the block is set. Tests: 9 Web preserves and clears the block (vitest). Needs: nothing.
- [x] [O] 2A.6 — End-to-end gate and docs — generated serpentine fixture, `plate_e2e_generator.cmake` and its two registrations, CAD note, PLAN-v2 amendment, new labels in `docs/user/getting-started.md`, and 2A's rows in this kickoff and the E18 status table. Tests: 8 Headless end-to-end (`cryostudio::plate_e2e_generator_mesh`, `cryostudio::plate_e2e_generator`); 10 Manual build and iterate. Needs: 2A.3 and 2A.4, and 1D.3 for the guide labels. Under [F] ruling 42 the step is built without the guide labels, which go to 1D.3.
- [x] [O] 2A.7 — Generator and datum corrections ([F] ruling 44) — apply measures the carry from the mesh and follows Regenerate's name rule; the window's transient Run applies the void refusal; ports of a generated plate are derived on open; loads, the IHS block and analytic bodies follow a hide as the ports do; a face pick off the bounding-box plane; the port check's two engine rules. Tests: one per item, each failing before the fix. Needs: 2A.6 and 2E.8 (same lane).

Gate δ: tests 1 to 10 pass. A file without the generator block saves byte-identical, so no golden is
regenerated and no version is bumped. The web refuses a generated plate without geometry
(D-E18-8). The default parallel plate's dimensions are checked against the reference-case sheet,
which is one of V1's open items. The `app_state.hpp` diffs are in E18-F1.

### ε — 2E Run history and one-input sweep

Spec: [2E-run-history-and-one-input-sweep.md](specs/2E-run-history-and-one-input-sweep.md).
2E-a (2E.1 to 2E.4, history) may merge before 2E-b (2E.5 to 2E.7, sweep).

- [x] [O] 2E.1 — RunRecord module — `run_record.{hpp,cpp}`: extractors, deltas, CSV rows written through 1C's `csv_format` and stamp lines, and the `.cryoruns` sidecar JSON with merge and caps. Tests: 1 Record extraction, deltas, CSV and 2 Sidecar round-trip and limits (`app::run_record`). Needs: 1C.2 (`csv_format`).
- [x] [O] 2E.2 — Fingerprints — const `plateRunInputs()` and `cycleRunInputs()` on AppState, `run_fingerprint` current-state hashes, the engine-updated check, and 1C's `inputs_current` switched to fingerprint equality for plate and cycle exports. Tests: 3 Const run inputs equal the request (`app::app_state`); 4 Fingerprint equals submission (`cryostudio::run_fingerprint`); 1C's `export_stamp` test. Needs: 1C.1 and 2D.4 (`channelsEngineVersion` in the stamp).
- [x] [O] 2E.2b — Exports read the fingerprint rule ([F] ruling 38) — `exportStampFor` decides `inputs_current` of cycle and plain plate exports by `fingerprintInputsCurrent` against `currentCycleFingerprint` and `currentPlateFingerprint`; loop-station and transient items keep their rules; the loop-station tooltip item of E17 ruling 39. Tests: the `inputs_current` cases of `cryostudio::export_tables`, among them an undo back to the run's inputs. Needs: 1C.5 and 2E.2.
- [x] [O] 2E.3 — Recording and persistence (2E-a) — records built from 1C's per-token ledger, `effects.recordedRuns`, `run_history_session` as handlers for 1A's lifecycle hooks, and direct adoption after startup staging. Tests: 6 Controller recording, recording cases (`cryostudio::window_async_controller`); 7 History session adopt and merge (`cryostudio::run_history_session`). Needs: 1A.2 (hooks) and 1C.1 (ledger); test 7 also runs 1A.4's autosave writer, which 1A makes Windows-only (see consequence 1 above).
- [x] [O] 2E.4 — History UI (2E-a) — `drawRunHistory` in Plate Lab below the warning list and in the Results view, baseline deltas and stale-cause text. Tests: none named by the step; test 10 (engineer walkthrough) covers it. Needs: nothing beyond 2E.3.
- [x] [O] 2E.5 — SweepRunner (2E-b) — sweep plan, spacing, applicability, patch functions, direct coordinator claim, admission through 1C's `admitWithFingerprint`, ledger release, cancel and intercepts. Tests: 5 Sweep patch equals manual edit (`cryostudio::sweep_runner`); 6 Controller sweep routing (`cryostudio::window_async_controller`). Needs: 1C.1 (admission API).
- [x] [O] 2E.6 — Sweep window — Simulate > Sweep… after "Transient load…", with node picker, progress, table, plot and CSV in screen units. Tests: none named by the step; test 10 covers it. Needs: 1A.2 (menu). It is the last of the fixed menu edits.
- [x] [O] 2E.7 — Headless sweep and docs — `--sweep`, `--sweep-node` and `--dump-sweep-csv` with SI CSV, the `sweep_e2e` ctests and the app README. Tests: 8 Headless plate sweep (`cryostudio::sweep_plate_e0`); 9 Headless cycle sweep (`cryostudio::sweep_cycle_demo1`). Needs: nothing beyond 2E.5.
- [x] [O] 2E.8 — Fingerprint covers every run input ([F] ruling 44) — the solve-for designation enters the plate fingerprint, present only when set; a field-by-field table of `PlateSimInput` and `SystemSpec` against what is hashed; `cancelPlateEdit` advances the revision; one definition of the ambient attach. Tests: a pinned fingerprint without solve-for; solve-for on, source and limit each change it; an export and a history case. Needs: 2E.7.

Gate ε: tests 1 to 10 pass, test 10 being the engineer walkthrough. A run leaves the design-file
bytes unchanged, and neither headless paths nor autosave write a sidecar. The `app_state.hpp` diff is
in E18-F1.

### ζ — 2F Coolant loop panel

Spec: [2F-coolant-loop-panel.md](specs/2F-coolant-loop-panel.md).

- [x] [O] 2F.1 — Issue extraction and shared constant — pure `secondaryLoopIssues`, `loopRunBlocker` delegation, the parser invariants and `kCoolantFreezeMarginK`. Tests: 1 Issues equal the run gate (`app::secondary_loop_config`, `app::app_state`); the six-fixture SHA re-dump of test 10. Needs: 2D (2D.6) for the SHA re-dump.
- [x] [O] 2F.2 — Panel model — chiller-loop toggle transitions, the loop's own coolant options and label, section and button views, all strings. Tests: 2 Chiller toggle rules, 5 Every fluid row is explicit and 6 Panel authoring reproduces the CLI fixture (`cryostudio::loop_panel_model`); also 3, toggle cases (`app::app_state`). Needs: 1B's `markUserEdit` (1B.1).
- [x] [O] 2F.3 — Authoring renderer — the Fluid, Pump, Lines and Chiller sections, hidden shadowed inlet fields, the pump-discharge relabel and the notes. Tests: none named by the step; test 12 (engineer walkthrough) covers it. Needs: nothing.
- [x] [O] 2F.4 — Custom-fluid editor — draft model, verdict, ceiling and UI. Tests: 7 Custom-fluid editor (`coolant_fluid_editor_model_test`). Needs: nothing.
- [x] [O] 2F.5 — Property preview — `previewCoolant`, the coalescing preview mailbox, window polling, and the reset of the new UI fields in `afterDocumentReplaced`. Tests: 8 Preview equals the prep table (`cryostudio::coolant_preview`); also 4 Document replace resets loop UI state (`cryostudio::plate_lab_view_model`). Needs: 1A.2 (`afterDocumentReplaced`).
- [x] [O] 2F.6 — Results, plot and Apply — secondary result rows, the pressure-drop bar, the pump-curve plot, the button switch, the Evaporator Apply button and the Builder note. Tests: 9 Results and buttons (`cryostudio::loop_panel_model`) and the pinned builder-note cases in `builder_view_model_test`; also 3, Apply case (`app::app_state`). Needs: 1B, which marks `applySecondaryLoopToEvaporator`.
- [S] 2F.7 — Struck on 2026-11-24 and not built: the web app is frozen ([F] ruling 46). Was: Web note (separate PR) — `selectNativeLoopNote` and the note beside Run. Tests: 11 Web loop note (vitest); `npm run gates:web`. Needs: nothing.
- [x] [O] 2F.8 — Docs, review, walkthrough — E15 status M5 rows and deviations, PLAN-v2 amendment, E15 kickoff status line, `docs/SCOPE-STATUS.md` and README, review findings and the recorded walkthrough. Tests: 12 Engineer walkthrough, recorded; also 10 No engine bytes move. Needs: 2D, so walkthrough values are recorded after 2D.
- [x] [S] 2F.9 — The coolant preview test no longer depends on thread timing ([F] ruling 48) — the "a newer request replaces a waiting one" case of `cryostudio::coolant_preview` waits until the worker has started the blocking job before it submits the previews; no sleep as synchronisation, no product change. Tests: the case run 200 times under load, before and after. Branch `agent/e18/2f.9-preview-test-race`.

Gate ζ: tests 1 to 12 pass. No `*_ENGINE_VERSION` changes and `PLATE_LOOP_ENGINE_VERSION` stays
`plate-loop-0.1.0`. The six loop SHAs equal the values 2D.6 recorded. The web-note deviation is
recorded (D-E18-10, 2F question 1). The `app_state.hpp` diff is in E18-F1.

## Validation track

The validation track turns the specs' tools into an answer for gate 2. It comes from the Software
plan, which sizes it at 5 to 7 engineer-days plus ANSYS and rig time.

- [ ] Owner — V1 — Reference case: one sheet, one STL and one test matrix. The agent draft is [reference-case-ansys-twin.md](specs/plan/reference-case-ansys-twin.md). Waits for: the owner settling the sheet's open items and naming the ANSYS engineer. Once 2A.1 exists, an agent checks every dimension against the generator's default parallel plate.
- [ ] Owner (ANSYS engineer) — V2 — ANSYS twin: 8 pressure-drop points and 3 load points, plus one finer-mesh repeat per model, returned in the two bench CSV layouts, marked as a twin. Waits for: V1 frozen and sent, and ANSYS time.
- [ ] Agent [O] — V3 — Predict bridge: run the desktop app headless at each test-matrix point and write `test_id,predicted_dP_Pa` and `test_id,predicted_Rjc_K_per_W` with a `# source:` line naming the engine version and commit. The first version uses today's flags (`--open`, `--run-plate`, `--dump-plate-json`) and moves to `--sweep` and `--dump-sweep-csv` after 2E.7. It must use the desktop engine. The agent first confirms from the code that the app imports the reference STL and that the headless flags dump one solve per point. Waits for: 1C.3 and V1.
- [ ] Agent [O], owner reads — V4 — First comparison of today's model against the twin with `node scripts/validate-bench.mjs compare`. It proves the path and records the gap 2D has to close. Waits for: V2 and V3.
- [ ] Agent [O], owner reads — V5 — Twin comparison with the corrected model. This is gate 2, first pass. The report is filed under `validation/reports/`. Waits for: 2D.6, V2 and V3; it runs as soon as 2D.6 merges.
- [ ] Agent [O] — V6 — Bench pack: rig metadata from `rig-metadata-template.csv`, measured-CSV templates with `test_id` values filled in, the sensor-layout map, and the predicted CSVs, committed before any measurement. Waits for: 2E.7.
- [ ] Owner and the rig — V7 — Bench campaign. This is gate 2, final. Waits for: hardware, a bench plate and rig time.

## E18-F1 — contract header changes

[F] owns three contract headers: `native/libs/app/include/cryo/app/app_state.hpp`,
`native/libs/app/include/cryo/app/graph_types.hpp` and `native/libs/core/include/cryo/types.hpp`. A
step that changes one of them keeps its implementing tier. In the same pull request it appends one
row to the table below with its header diff, and the [F] model reviews that diff and fills in the
Reviewed column. Rows are append-only. 2B's spec places its entry in 2B.6; under this rule 2B.1
appends it and 2B.6 confirms it.

The specs expect these entries: 2B.1 bumps `TS_E1_ENGINE_VERSION`, `E7_SP_ENGINE_VERSION` and
`E7_SC_ENGINE_VERSION` in `types.hpp`; 2D.4 adds `ChannelDpParts`, `ChannelResult::dPParts`,
`ResultProvenance::channelsEngineVersion` and the native-only E7-SP version to `types.hpp`; 2A.2 and
2A.3 add `ColdPlateGeneratorBlock`, `PlateLabState::generator`, `generatorNotice` and the four
generator mutators to `app_state.hpp`; 2E.2 adds `plateRunInputs()` and `cycleRunInputs()` to
`app_state.hpp`; 2F.1 adds `AppState::secondaryLoopIssues()` to `app_state.hpp`. No phase-2 spec
changes `graph_types.hpp`.

| Step | Header | Declarations added or changed | Reviewed |
| --- | --- | --- | --- |
| 2B.1 | `native/libs/core/include/cryo/types.hpp` | Values only, no declaration added or renamed: `TS_E1_ENGINE_VERSION` `"e1-0.2.0"` → `"e1-0.3.0"`; `E7_SP_ENGINE_VERSION` `"e7-sp-0.2.0"` → `"e7-sp-0.3.0"`; `E7_SC_ENGINE_VERSION` `"e7-sc-0.1.0"` → `"e7-sc-0.2.0"`. `E7_SP_ENGINE_VERSION` is now also the single definition behind `cryo::plate::E7_SP_ENGINE_VERSION_NATIVE` (an alias in `singlePhase/couple.hpp`, not an [F] header). | [F] 2026-11-17: accepted. Three version constants change value only; `E7_SP_ENGINE_VERSION_NATIVE` becomes an alias of the one definition. |
| 2B.3 | `native/libs/app/include/cryo/app/plate_geometry.hpp` (marked an [F]-owned contract in its own banner) | Added, native-only: `portBoxFromFacePick`, `PortPickResult`, `PortPickRefusal`, `portPickRefusalText` and `kPortProbeMergeM`. Nothing existing changed. | [F] 2026-11-17: accepted. |
| 2C.5 | `native/tests/support/golden.hpp` (its banner says "[F]-AUTHORED SPEC"; listed in case that counts as [F]-owned under ruling 16) | Comment only, carried by ruling 18: the `compareWarningSets` doc comment now states the `THIN_FEATURE_*` filter that `golden.cpp` applies since 2C.2. No declaration added or changed. | [F] 2026-11-24: accepted (ruling 33). |
| 2A.2 | `native/libs/app/include/cryo/app/app_state.hpp` | Added: `struct ColdPlateGeneratorBlock { std::optional<cryo::plate::ColdPlateSpec> spec; std::string verbatim; }` (before `PlateLabState`); `PlateLabState::generator` (`std::optional<ColdPlateGeneratorBlock>`, after `meshImport`) and `PlateLabState::generatorNotice` (`std::optional<std::string>`, runtime only); `#include "cryo/plate/cold_plate_generator.hpp"`. Nothing existing changed. The include makes the plate headers part of `cryo_app`'s public interface, so `native/libs/app/CMakeLists.txt` links `cryo_plate_headers` PUBLIC (headers only; the `cryo_plate` library link stays PRIVATE). The four generator mutators are 2A.3's. | [F] 2026-11-24: accepted (ruling 35). |
| 2A.3 | `native/libs/app/include/cryo/app/app_state.hpp` | Added two `AppState` members after `importPlateMesh`: `void createColdPlate(cryo::plate::ColdPlatePattern pattern);` and `std::optional<cryo::plate::ColdPlateSpecError> applyColdPlateGenerator(const cryo::plate::ColdPlateSpec& spec);` (returns the validation error; nullopt when applied), each with its doc comment. Nothing existing changed; `setPlateMesh` and `importPlateMesh` keep their signatures and now clear `plate.generator` and `generatorNotice` in the .cpp. `detachColdPlateGenerator` and `regenerateColdPlate` are not added here: the 2A.3 brief leaves Detach and Regenerate to 2A.4. The carry (`FootprintCarryReport`, `carryFootprintByCentre`) is declared in `loadmap.hpp`, which is not a contract header. | [F] 2026-11-24: accepted (ruling 35). |
| 2D.4 | `native/libs/core/include/cryo/types.hpp` | Added, native-only: `struct ChannelDpParts { double friction, ports, acceleration; }` (before `ChannelResult`); `std::optional<ChannelDpParts> ChannelResult::dPParts` (last member; present only on a single-phase channel the pressure floor did not act on, [F] ruling 30(c)); `std::optional<std::string> ResultProvenance::channelsEngineVersion` (between `coupledEngineVersion` and `audits`; Adaptive single-phase only). Value changed: `E7_SP_ENGINE_VERSION` `"e7-sp-0.3.0"` → `"e7-sp-native-1.0.0"`, its comment stating that the web mirror (`version.ts`, still `e7-sp-0.3.0`) is broken on purpose; `E7_SP_ENGINE_VERSION_NATIVE` stays its alias. Both new optionals are written by `writeOpt` and absent ⇒ no key. | [F] 2026-11-24: accepted (ruling 37). |
| 2F.1 | `native/libs/app/include/cryo/app/app_state.hpp` | Added one `AppState` member after `loopRunBlocker()`: `std::vector<LoopIssue> secondaryLoopIssues() const;` with its doc comment (empty without a loop block or a sink; `loopRunBlocker`'s secondary branch returns its first entry). `LoopSection`, `LoopIssue`, `SecondaryLoopContext` and the pure `secondaryLoopIssues(const PlateLoopUI&, const SecondaryLoopContext&)` are declared in `plate_loop_config.hpp`, which `app_state.hpp` already includes and which is not a contract header. Nothing existing changed. | [F] 2026-11-24: accepted (ruling 38). |
| 2E.2 | `native/libs/app/include/cryo/app/app_state.hpp` | Added: `struct PlateRunInputs { PlateSimInput input; std::optional<SystemSpec> coupledCycleSpec; std::optional<double> commandedChargeKg; std::optional<CoolantFluidSpec> coolantFluid{}; }` (after `PlateRunRequest`: its fields without the token, in its order); `CompileOutput AppState::cycleRunInputs() const;` (after `beginRunCycle`: `compileGraph(nodes, edges)` with ambient attached to the spec, no claim, `compileErrors` not written); `std::optional<PlateRunInputs> AppState::plateRunInputs() const;` (after `plateInput`: `plateInput()`, the coolant-fluid rule and the coupled routing, nullopt exactly when `plateInput()` is). Changed in comments only: `beginRunPlate`'s doc comment now says it returns `plateRunInputs()` plus its claim. `beginRunPlate` and `beginRunCycle` keep their signatures; in the .cpp they build their requests from the two accessors, so the coolant rule, the coupled routing and the ambient attach each exist once. | [F] 2026-11-24: accepted (ruling 38). |
| 2A.4 | `native/libs/app/include/cryo/app/app_state.hpp` | Added four `AppState` members after `applyColdPlateGenerator`, each with its doc comment: `void detachColdPlateGenerator();` and `std::optional<cryo::plate::ColdPlateSpecError> regenerateColdPlate();` (the two mutators 2A.3 left to 2A.4); `void stageSamplePlate();` (E18 ruling 35: the shell's sample staging, which keeps a sample-sentinel design's block); and the nested `struct ColdPlateGeneratorStatus { bool readable; bool matchesParameters; std::optional<std::string> voidRefusal; }` with `ColdPlateGeneratorStatus coldPlateGeneratorStatus() const;` (ruling 35: the void invariant derived from the current state, read by the card and by Run). Doc comments only on `beginRunPlate` and `beginRunPlateLoop` (each now refuses a generated plate that fails the invariant; `beginRunPlate`'s keeps 2E.2's "returns `plateRunInputs()` plus its claim" after the merge). Ruling 39 accepted the three additions the spec does not list. Nothing existing renamed or removed. | [F] 2026-11-24: accepted (rulings 39 and 40). |
| 2D.8 | `native/libs/core/include/cryo/types.hpp` | Value and doc comment only, no declaration added or renamed: `E7_SP_ENGINE_VERSION` `"e7-sp-native-1.0.0"` → `"e7-sp-native-1.1.0"` ([F] ruling 44: the Uniform section between the ports, one leg's shape and the channel flux move the numbers), with two comment lines above it naming 2D.8 and what changed (`/// E18 2D.8 ([F] ruling 44): e7-sp-native-1.1.0. Uniform takes A_c from the section between the` / `/// ports, the duct shape from one of N parallel legs, and marches every bin at G_c = mdot/A_c.`). `cryo::plate::E7_SP_ENGINE_VERSION_NATIVE` follows it as the alias. | [F] 2026-11-24: accepted (ruling 45). |
| 2D.8 | `native/libs/plate/include/cryo/plate/channels/couple.hpp` (marked [F] in its own banner) | Banner comment only (phase-2 review note F1-2B-04): `couple.ts (e1-0.2.0)` becomes `couple.ts (version: E1_ENGINE_VERSION below)`, and the banner lines rewrap. No declaration changed. | [F] 2026-11-24: accepted (ruling 45). |
| 2D.8 | `native/libs/plate/include/cryo/plate/channels/singlePhase/couple.hpp` (marked [F] in its own banner) | Banner comment only (phase-2 review note F1-2B-04): `couple.ts (e7-sp-0.2.0)` becomes `couple.ts (version: E7_SP_ENGINE_VERSION_NATIVE below)`, and the banner lines rewrap. No declaration changed. | [F] 2026-11-24: accepted (ruling 45). |
| 2D.8 | `native/libs/plate/include/cryo/plate/channels/supercritical/couple.hpp` (marked [F] in its own banner) | Banner comment only (phase-2 review note F1-2B-04): `couple.ts (e7-sc-0.1.0)` becomes `couple.ts (version: cryo::E7_SC_ENGINE_VERSION)`, and the banner lines rewrap. No declaration changed. | [F] 2026-11-24: accepted (ruling 45). |
| 2A.7 | `native/libs/app/include/cryo/app/app_state.hpp` | [F] amendments A5 and 2 (rule A2'), added, native-only, each with its doc comment (the final declarations): `struct PlateDatumCarryAnchor { int axis{0}; double base{0.0}; double anchor{0.0}; };`, `struct PlateDatumCarryEntry { std::vector<PlateDatumCarryAnchor> anchors; };` and `struct PlateDatumCarryMemo { std::vector<PlateDatumCarryEntry> entries; };` (after `nativePlateTemplateCreationMethod`, before `class AppState`), and the member `PlateDatumCarryMemo plateDatumCarry;` (after `plateBackendJob`): per carried coordinate, the list of anchors of `carryPlateItemsWithDatum` (loadmap.hpp), oldest first; an anchor gives `base` at a datum equal to `anchor` bit for bit, else `base - (d - anchor)`; session state only, never saved, exported, snapshotted for undo or fingerprinted; cleared by `setPlateMesh`, `importPlateMesh` and `resetForDocumentReplace`. It is a member because the memo belongs to one state and must follow it through copies; a table outside AppState keyed by its address would outlive the state it describes. [F] amendment C2, comments only: `setMeshImport`'s comment said a changed hidden list carries the side-face loads (`carrySideLoadsWithDatum`, removed); it now says every plate-local item is carried (`carryPlateItemsWithDatum`). `regenerateColdPlate`'s comment said it rebuilds "exactly as applyColdPlateGenerator does, except that the footprint change is measured from the replaced mesh's bounding box"; it now says both measure the footprint change from the mesh in place (2A.7). Nothing existing renamed or removed. | [F] 2026-11-24: accepted (ruling 45). |
| 2A.7 | `native/libs/app/include/cryo/app/plate_geometry.hpp` (marked an [F]-owned contract in its own banner) | [F] amendment B2: `enum class PortPickRefusal` gains a last value, `RecessOverCavity` (the enum is now written one value per line; the existing values keep their order and numbers), with `portPickRefusalText` returning "The clicked face lies in a recess with a cavity under it, so a click cannot tell an open bore from a recessed lid. Type the port box in the min x y z and max x y z fields." Comment only, in the probe block: a paragraph for a face below the bbox plane (air not walled in: the probe starts on the picked face and the box runs from the void's roof; walled in with a void under it: `RecessOverCavity`; walled in with none: the bore reading, and a blind recess reads the same way and the port check flags its box), and `RecessOverCavity` in the refusal list. `portBoxFromFacePick`'s signature and `PortPickResult` are unchanged. | [F] 2026-11-24: accepted (ruling 45). |

- [x] [F] E18-F1 — the phase's single [F] work item. The top-tier model reviews each header diff
  above as its row is added, before that step merges, and runs the phase-2 adversarial review after
  the last change to the shared headers and before phase 2 closes. The review covers every row
  above, 2B's frame fix and version bumps, and 2D's model change. Each finding is fixed or recorded
  ("Recorded, accepted: …") before the gate closes, and the findings go in the status table's
  evidence log.

The [F] model also mentors any [S] or [O] agent that is stuck after two attempts: the stuck agent
files a stuck-report, and the mentor amends the step or takes it over, recording the change in the
status table.

## Landing order and shared files

Each lane is one agent session at a time. A lane moves on as soon as its own work merges, and a gate
does not hold the next step back. The lanes come from the Software plan; the prerequisites come from
the specs.

| Lane | E18 steps in order | What a step waits for from another lane |
| --- | --- | --- |
| 1. Document and shell | After E17's lane-1 rows (through the release cut and 1D.6): 2B.4, 2B.5, 2B.6, 2A.3, 2A.4 | 2B.4 waits for 2B.1 to 2B.3 (lane 2). 2A.3 waits for 2A.1 and 2A.2 (lane 3) and 2B.2 (lane 2). 2A.4 waits for 2C.1 (lane 2). |
| 2. Solver | Starts alongside E17: 2B.1, 2B.2, 2B.3, 2C.1 to 2C.5, 2D.1 to 2D.4, 2C.6, 2D.5 to 2D.7, 2F.1 to 2F.8 | 2D.4 waits for 1C.1 (lane 3). 2D.7 waits for 1C.2. 2F.2 and 2F.6 wait for 1B, and 2F.5 for 1A (lane 1). |
| 3. Data and validation | After E17's 1C.1 to 1C.4, 1D.1 and 1D.4: V3, V4, 2A.1, 2A.2, 2E.1 to 2E.7, V5, 2A.5, 2A.6, V6 | V3 waits for V1. V4 waits for V2. 2A.2 waits for 1A. 2E.2 waits for 2D.4 (lane 2). 2E.3 waits for 1A.2. V5 waits for 2D.6. 2A.6 waits for 2A.3 and 2A.4 (lane 1). |

2C has no prerequisites. If the owner can review a fourth session, 2C.1 starts at once and 2D
follows 2B.3 directly in lane 2. A gate does not hold the next row back: lane 1 moves on to 2B.4
once its own E17 work has merged, without waiting for gate 1 to pass.

Before starting a step, the agent compares its change table with the open pull requests. Changes to
`native/apps/cryostudio/window_app.cpp`, `native/libs/app/src/app_state.cpp` and
`native/libs/app/include/cryo/app/app_state.hpp` never run side by side: a second change to any of
them starts only after the first has merged. The menu edits in `window_app.cpp` merge in a fixed
order: 1A.2, 1B.5, 1C.5, 1C.6, 1D.2, then 2E.6.

`docs/specs/tools/hotfiles.py` lists the files that three or more specs change. The ones a phase-2
spec touches are:

| File | Specs that change it |
| --- | --- |
| `native/apps/cryostudio/CMakeLists.txt` | 1A, 1C, 1D, 2A, 2B, 2C, 2D, 2E, 2F |
| `native/apps/cryostudio/window_app.cpp` | 1A, 1B, 1C, 1D, 2A, 2B, 2E, 2F |
| `docs/PLAN-v2.md` | 1A, 1B, 2A, 2B, 2C, 2D, 2F |
| `native/libs/app/src/app_state.cpp` | 1A, 1B, 2A, 2B, 2E, 2F |
| `native/libs/app/CMakeLists.txt` | 1A, 1B, 1C, 2A, 2B, 2E |
| `native/libs/app/include/cryo/app/app_state.hpp` | 1A, 1B, 2A, 2E, 2F |
| `native/apps/cryostudio/README.md` | 1A, 1B, 1C, 1D, 2E |
| `docs/RELEASE-NOTES.md` | 1A, 1D, 2B, 2C, 2D |
| `native/libs/plate/CMakeLists.txt` | 2A, 2C, 2D |
| `native/libs/app/tests/app_state_test.cpp` | 2B, 2E, 2F |
| `native/apps/cryostudio/ui/platelab/plate_viewport.cpp` | 1C, 2B, 2E |
| `native/apps/cryostudio/ui/platelab/plate_panel_model.cpp` | 2A, 2B, 2F |
| `native/apps/cryostudio/tests/solver_thread_test.cpp` | 2B, 2C, 2D |
| `native/apps/cryostudio/tests/plate_panel_model_test.cpp` | 1D, 2A, 2B |
| `native/apps/cryostudio/tests/export_stamp_test.cpp` | 1C, 2D, 2E |
| `native/apps/cryostudio/tests/cli_options_test.cpp` | 1A, 1C, 2E |
| `native/apps/cryostudio/export_stamp.hpp` | 1C, 2D, 2E |
| `native/apps/cryostudio/cli_options.cpp` | 1A, 1C, 2E |
| `docs/export-formats.md` | 1C, 2D, 2E |
| `CLAUDE.md` and `AGENTS.md` | 1A, 1B, 2B |

Within phase 2, these pairs also change the same file and are ordered by the lanes above:
`singlePhase/couple.cpp`, `singlephase_unit_test.cpp` and `types.hpp` (2B then 2D);
`adaptive_plate.cpp` (2C then 2D); `loadmap.{hpp,cpp}`, `controls_panel.cpp` and
`plate_panel_model.hpp` (2B then 2A); `solver_thread.cpp` and `plate_lab_view_model.hpp` (2B then
2F); `results_panel.cpp` and `export_stamp.cpp` (2D and 2E); `e15-coolant-loop-status.md` (2D then
2F); and `src/store/plateInput.ts` and `src/ui/platelab/ControlsPanel.tsx` (2A and 2F). The build
lists, the plan ledger and the release notes mostly gain lines, so their conflicts are quick to
resolve.

## Gate 2

Roadmap gate 2 asks that a simple plate match a bench measurement or an ANSYS twin. The comparison
uses the bench harness, `node scripts/validate-bench.mjs compare --kind dpflow|rjc`. Its pass bands
are a mean relative error within 15 % for pressure drop and within 25 % for thermal resistance
(`PASS_BAND` in `src/engine/validation/bench.ts`). Thermal resistance is the heater's area-average
temperature less the coolant inlet temperature, divided by the load:
`R_{jc} = \frac{\bar{T}_{heater} - T_{in}}{Q}`.

**First pass, against the ANSYS twin (V5).** It needs 2B.1 to 2B.3, all of 2C, 2D through 2D.6,
1C.1 to 1C.3, the predict bridge (V3) and the twin results (V2). V5 starts with the harness bands
above and records the raw error next to each verdict. A twin has no sensor noise, so a tighter band
may be right later; that is the owner's call. Agreement with a twin shows that two models agree; it
does not close gate 2. From the owner it still needs: the ANSYS engineer named, the reference case
settled, frozen and sent, the ANSYS time for 13 solves, the reading of V4 and V5, and the decision
on whether to tighten the bands.

**Final, against the bench (V7).** It needs a rig, a bench plate and rig time, plus the bench pack
(V6) with predictions committed before any measurement. The pressure-drop sweep runs first, with
water, at 8 or more points over a 3x flow range, compared with `--kind dpflow`. Only when that
passes is thermal resistance measured at 3 or more loads and compared with `--kind rjc`, under the
same harness bands. The measured CSVs and the report are filed, and then 2D's open question on
calibration multipliers is settled with real data. From the owner it still needs: the hardware, the
choice of a bench plate (the reference sheet notes its plate's estimated 17 to 155 Pa total pressure
drop is small for a bench transducer, and that a bench plate needs real manifolds and fittings), the
rig time and the run itself.

## Outstanding for the owner

- Confirm or amend the [F] rulings of 2026-11-17, above the milestones.
- Name the ANSYS engineer. Naming the gate-1 tester and the feedback owner, the release cut after
  phase 1 and the gate-1 run-through (1D.6) are listed in the E17 kickoff.
- Settle the reference-case sheet's open items, freeze it and send it (V1, D-E18-9).
- Arrange ANSYS time for the 13 twin solves (V2), and read the V4 and V5 comparisons.
- Decide whether the twin pass bands should be tighter than the harness's 15 % and 25 %.
- Provide the hardware, a bench plate and rig time for the bench campaign (V7), and settle the
  calibration-multiplier question with its data.
- Run `scripts/native/release.ps1`, `scripts/native/run-gpu-gates.ps1` and the `native-msvc` check on
  the Windows machine before anything merges to main, and cut the release at phase-2 close.
- Re-mint on win32/node24 every web golden expected file regenerated here, starting with 2B.1's.
- 2B.1 regenerated all 48 web expected files under `validation/golden/expected/wasm-cpu/` on
  linux/node22. The fix itself moved no number: against a Linux regeneration of the tree before
  the fix, only the engine version strings differ. Against the win32/node24 files on main the
  new files do differ: 6,046 numeric values in 31 of the 48 files (the platform drift that the
  tolerance gate accepts), and one discrete output, `TmaxLocation[0]` of
  `coupled-singlestage-r290-jet-fromcycle-chf`, which is 0.0315 here and 0.0285 in the win32 file
  (recounted 2026-11-24 by comparing `588dd47^` with `588dd47`). All 48 need re-minting on
  win32/node24 before anything merges to main: `node scripts/generate-goldens.mjs --write --force`.
- Confirm on the Windows build the native byte-gated outputs first minted here: 2D.5's native
  self-golden, the E15 loop-fixture SHAs re-recorded in 2D.6, and 2A.6's two SHA-256 pins in
  `native/tests/fixtures/plate-generated-serpentine.sha256` (`ctest -R "plate_e2e_generator"`).
  A mismatch on the 2A.6 pins is your decision between a per-platform pin and a tolerance tier; do
  not re-mint them on Windows.
- Fill in the web gate baseline row in the status table.
- Answer the spec questions that D-E18-10 leaves open for the owner: 2A question 2, 2B questions 1
  and 5, the one-time notice in 2B question 2, 2C question 3, the bend-K source in 2D question 2,
  2D question 5, whether sweep points count against 2E's cap (question 2), and 2E question 5.
  Meanwhile the steps build what each spec's design section says, and no step builds the one-time
  notice until you decide it.
- Read the false-alarm count from 2C.5 and decide whether to revisit D-E18-4. The count is in ruling 33: 62 groups on `cpu-evap.stl` at 1 mm, 3 real and 59 slivers under 0.02 mm.
- Confirm or amend rulings 20 and 21 as amended on 2026-11-23, and decide follow-up E18-FU3 (ruling 22).
- Decided on 2026-11-24: the web app is frozen (ruling 46 and E17 ruling 45). 2A.5, 2F.7 and the web half of 2B.6 are struck. The two details to confirm or strike are in the E17 list; if you confirm that the linux/node22 web expected files stay, the two web re-mint items above close.
- Confirm or amend rulings 24 and 25.
- Confirm or amend rulings 26 to 37. Ruling 27 changes spec 2A's port bands, ruling 28 adds step 2C.5b, and ruling 30 decides four questions of spec 2D provisionally, among them how the transition check value is read.
- Confirm or amend rulings 38 and 39. Ruling 38 adds step 2E.2b, which makes the File > Export handlers read the fingerprint rule. Ruling 39 accepts three additions to `app_state.hpp` that spec 2A does not list; one of them makes Run refuse a generated plate that fails the void check.
- Confirm or amend ruling 40 (2A.4, 2F.2, 2E.2b, 2E.3 and 2D.7 accepted). One item in it needs a person: the citations in `docs/design/sp-duct-model.md` were not checked against the publications.
- Confirm or amend ruling 42 (2A.6 is built without the guide labels; 1D.3 adds them). Ruling 41 points to E17 ruling 43.
- Confirm or amend ruling 43 (2F.3 to 2F.6, 2E.4, 2E.6 and 2A.6 accepted). Two things in it are yours: none of the seven steps has been seen on screen, so the three walkthroughs are their first real test; and the two new 2A.6 tests pin bytes minted on Linux, so a failure of either on Windows needs your decision.
- Confirm or amend ruling 44 (the phase-2 adversarial review and its three fix steps). Three things in it are yours. The single-phase model on the voxel grid changes beyond spec 2D's letter, under D-E18-6: the section between the ports, the shape per leg and the channel flux. Loads, the IHS block and analytic bodies follow the plate when a component is hidden, which changes D-E14-7's behaviour for x and y. And after an undo back to a result's inputs the cycle Results banner can say stale while the export says current; it is left as it is until you have seen it.
- Confirm or amend ruling 51 (E17 step 1D.9 merged; New cold plate sets its own voxel size and clears the cell caps; a TEC stage and a jet array are still carried into a new cold plate).
- Confirm or amend ruling 50 (`cold-plate-parallel` is created Uniform, from your decision of 2026-11-24). What is yours in it: the predict bridge of V3 must set and state the discretization of each predicted point, and each point is run at two voxel sizes because a Uniform run has no resolution check.
- Confirm or amend ruling 49 (2F.9 accepted). The timing fault it answers never reproduced on the build machine, so the fix rests on reading the worker's code.
- Confirm or amend ruling 45 (2D.8, 2E.8 and 2A.7 accepted, E18-F1 closed). Three things in it are yours. The walls of the inlet port region take the developed heat transfer coefficient: that raises the sample plate's peak by 1.19 K at a one-layer inlet box and the Waterblock's by 1.65 K, and a deeper inlet box still lowers the peak by 0.015 to 0.029 K per layer. A face pick in a walled recess over a cavity is refused, and the port box is typed. And these byte pins were minted on Linux and need a run on Windows: 2E.8's five fingerprint pins (`ctest -R "run_fingerprint"`), and 2D.8's re-minted self-golden (now 699,172 bytes), `solver_thread` pin, generated-serpentine dump pin and E15 loop SHA-256 values. A mismatch is your decision between a per-platform pin and a tolerance tier; do not re-mint them on Windows.
- From ruling 34: decide whether a curve search that ends on a pressure-floor boundary should lead with one
  refusal code. Today a 1 Pa change of the discharge pressure can change the leading code and the message
  the user reads, and the `PUMP_CURVE_NO_INTERSECTION` message says "manifold inlet" when the floor that
  acted is a station's channel march. A change belongs to the loop engine (E15 code), not to 2D.
- If the Windows build does not reproduce the bytes of 2D.5's native self-golden
  (`ctest -R "plate::singlephase_golden_test"`, which passes on `byte-match (698991 bytes)`), choose between
  a per-platform golden and the `CRYO_GOLDEN_BYTE_REFERENCE` tolerance tier. Do not re-mint it on Windows.
- On the Windows machine, run the ten manual checks in the 2B.5 evidence entry.
- V1: the dimension check its step line asks for is done (status file, "V1 — agent check of the sheet against the generator"). Every dimension of the
  reference-case sheet equals the generator's default parallel plate, so the sheet's open items "End wall" and "Heater position" can be closed. The other
  open items of the sheet, the STL and naming the ANSYS engineer are still yours.
- From ruling 35: decide what New cold plate does with the loads and blocks of the design it replaces (items (e) and (f)).
  As built, a fresh design keeps its default 400 W die at the corner of the new plate, and the IHS block,
  source bodies, interfaces, jet, loop, transient and material of the previous plate stay.
- From ruling 35, carried to 2A.4 or 2A.6 and left as built by both: decide whether New cold plate
  over a design that holds a readable version-1 block should write a fresh block. Today it keeps the
  old block's unknown keys (any pattern) and, Parallel over Parallel only, a hand-written `firstPass`,
  because the writer cannot tell a replacement from an edit; the CAD note records it as known behaviour.
- Schedule 2D-B, turn and header losses, when phase 3 is planned (D-E18-5).
- Run the manual GUI scripts (2B test 12, 2C test 10, 2D test 11, 2A test 10, 2E test 10, 2F test
  12) wherever this machine cannot open the app window.
- Merge the integration branch to main.

## Not verified

- Nothing in E18 has been built or run. The specs were cross-checked three times but not checked
  again after the last round of corrections.
- The step-to-test mapping above is a reading of each spec's build steps. Some tests are named by no
  step (2C test 10, 2E test 10 and the walkthroughs that cover 2E.4, 2E.6 and 2F.3); they are placed
  at the milestone gate or the closing step.
- The lanes, their order and the reading of 2D.4's "2B merged" as 2B.1 come from the Software plan,
  not the specs.
- The baseline facts come from the owner's instruction. The ctest command line in the status table
  is reconstructed from the `dev-linux-gcc` preset.
- Whether a mingw-w64 cross build of the `_WIN32` branches works on this machine was not checked.
- Whether the native app opens its window on this machine, so that the manual GUI scripts can run
  here, was not checked. The scripts name `cryostudio.exe`, and 2F's names the `dev-w64devkit-full`
  preset.
- Whether native byte-gated outputs are identical between this aarch64 build and the Windows build
  was not checked; the preset note says they may diverge.
- The E16 Waterblock envelope (45 s and 512 MiB, 2D test 10) was qualified on the Windows box. A
  measurement here is not directly comparable.
- Whether `plate::adaptive_channels`, failing at baseline, interacts with 2A.1's Adaptive
  qualification test or with 2D's edits to `adaptive_channels.cpp` was not checked.
- The plate result's Rjc is `R_{jc} = \frac{T_{base,avg} - T_{coolant}}{P_{total}}` in `types.hpp`. Whether
  `T_{coolant}` equals the channel inlet temperature in channel mode, as the gate-2 definition
  needs, was not checked; V3 confirms it from the code before the bridge is trusted.
- V1 assumes the app's STL import loads the reference plate, and V3 assumes today's headless flags
  can run one plate solve per point. Neither was run.
- E18's opening is recorded in the dated amendment of 2026-11-17 at the end of
  [PLAN-v2.md](PLAN-v2.md), "E17 and E18 opened: roadmap phases 1 and 2".
