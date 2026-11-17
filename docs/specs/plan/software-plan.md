> Exported on 2026-11-16 from the Claude doc "Cryo Studio: build specs for phases 1 and 2, tab Software plan" (https://claude.ai/artifact/GjR6Akd529xsBpHgydzsLf#97c4c3c9-aebe). The live doc is the current copy. Drawings are not in this export, and links to other tabs appear as plain words.

# Software plan while hardware is pending

All ten specs can be built, tested and released before any hardware exists. So can a first pass at gate 2, using an ANSYS twin in place of the bench. Only the bench comparison itself has to wait, and this plan prepares everything it needs in advance.

The plan assumes one person directing coding agents and reviewing their work, no date yet for the first physical build, and limited ANSYS time. Nothing in it has been built or run. Day figures are the specs' engineer-day sizes, so they show relative weight and not how long an agent takes. The specs, the gate check and the open decisions are in Overview.

## What can finish before hardware

| Goal | Before hardware? | What it needs |
| --- | --- | --- |
| All ten specs merged | Yes | The repo's local gates on a build machine |
| Gate 1: a new user solves a plate from the guide | Yes | Phase 1 merged, a release cut, a named tester |
| Gate 2, first pass: the plate matches an ANSYS twin | Yes | 2B.1 to 2B.3, 2C, 2D up to step 6, 1C.1 to 1C.3, the predict bridge and the twin results |
| Gate 2, final: the plate matches a bench measurement | No | A rig and a plate. Predictions, CSV templates and the comparison path are filed beforehand |

## The plan in one picture

&#91;embedded content: plan · 3 lanes, 2 gates, 1 step that waits for hardware\]

Each lane is one agent session at a time. A lane moves down as soon as its own work merges, and a gate does not hold the next row back. The lane tables below list every step, and their last column shows what a step needs from another lane.

## Before agents start

These six items are yours. An agent can draft items 3 and 5.

1. **A build machine with green gates.** The machine used for this review has no toolchain, so nothing has been compiled. On the machine the agents will use, run `npm run gates:web` and the native `ctest` on the current main branch and keep the output as the baseline. The repo forbids `npm install`, so settle how each parallel checkout gets its dependencies before three sessions start.
2. **The open decisions.** The Overview lists them with a recommended answer each. Accept the recommendations as they stand and change only the ones you disagree with. The table below shows which spec needs which.
3. **Specs and kickoff in the repo.** Commit the ten spec files, assign epic and decision numbers in landing order, and add the kickoff doc, the dated `docs/PLAN-v2.md` amendment and the status tables. The specs leave the numbers to one kickoff owner, which is you.
4. **Three names.** A gate-1 tester who has not used the app, the ANSYS engineer, and an owner for incoming feedback.
5. **The reference case.** Freeze it and send it to the ANSYS engineer. This is V1 in the validation track. ANSYS work then runs alongside the software work.
6. **GitHub labels.** Step 1D.1 needs its labels created first with `gh label create`.

| Before work starts on | Close these decisions |
| --- | --- |
| 1A | Autosave interval. Web scope in phase 1 |
| 1B | Undo details |
| 1C | CSV units. CSV delimiter. 3-D field coordinates. Version shown. Exporting a stale result |
| 1D | Where feedback is filed. Customer geometry in attachments |
| 2A | Load anchoring on resize. Serpentine and turn losses |
| 2B | Blocking Run on a failed port check |
| 2C | Thin-feature severity |
| 2D | Duct-shape and entrance model on desktop only. How users learn the numbers changed |
| 2E | Run-history scope |
| The web notes in phase 2 | Web parity in phase 2 |
| Validation track | Reference case for gate 2 |

Lanes 1 and 3 start with 1A and 1C, so close those two rows first.

## How each session runs

One session takes one build step and ends in one pull request. The repo's own rules cover most of the discipline. These parts shape the plan.

**Brief.** Give the session the spec file, the step number and a stop rule. A template:

```
Build step 1A.1 of the spec 1A-save-prompt-save-as-and-autosave.md.
Change only the files that step lists in the spec's change table.
Done when: the acceptance tests the step names pass, the local gates pass,
and the status table row carries the command output.
Stop and report if the spec and the code disagree. Do not work around it.
```

Filled-in briefs for the first step of each lane are in Briefs · 1A.1, 2B.1, 1C.1.

**Gates.** Local gates are the gates of record: `npm run gates:web` for web changes and `ctest` for native ones. Cloud CI stays off. A change to shaders or to `libs/conduction/src/vk/` also needs `scripts/native/run-gpu-gates.ps1`.

**Numbers.** A step that changes solver output bumps the engine version and regenerates the goldens in the same commit. That applies to 2B.1 on both engines, and then to 2D on the desktop engine only, in that order.

**Review.** Have a second agent check each pull request against its spec step before you read it. The repo also requires one adversarial review per phase before the gate. Phase 1's comes with 1B.6. Phase 2's comes after the last change to the two shared headers.

**Shared files.** Before starting a step, compare its change table with the open pull requests. Two changes to `window_app.cpp`, `app_state.cpp` or `app_state.hpp` run one after the other, never side by side.

| File | Specs that change it |
| --- | --- |
| `native/apps/cryostudio/CMakeLists.txt` | 9 of 10 |
| `native/apps/cryostudio/window_app.cpp` | 8: 1A, 1B, 1C, 1D, 2A, 2B, 2E, 2F |
| `docs/PLAN-v2.md` | 7 |
| `native/libs/app/src/app_state.cpp` | 6: 1A, 1B, 2A, 2B, 2E, 2F |
| `native/libs/app/CMakeLists.txt` | 6 |
| `native/libs/app/include/cryo/app/app_state.hpp` | 5: 1A, 1B, 2A, 2E, 2F |
| `docs/RELEASE-NOTES.md` and `native/apps/cryostudio/README.md` | 5 each |

The build lists, the plan ledger and the release notes mostly gain lines, so their conflicts are quick to resolve. The menu edits in `window_app.cpp` merge in a fixed order: 1A.2, 1B.5, 1C.5, 1C.6, 1D.2, then 2E.6.

## Lane 1: document and shell

35 to 49 days of spec size. Everything in phase 1 that touches the menus runs here, in the order the specs fix. Across the three lanes the steps add up to 118.5 to 140.75 days, inside the Overview's range of about 110 to 153.

| # | Step | Work | Days | Waits for |
| --- | --- | --- | --- | --- |
| 1 | 1A.1 | Document key and new design | 2.5 to 3 |  |
| 2 | 1A.2 | Save prompt, title, New, Save As, Exit, lifecycle hooks | 3 to 3.5 |  |
| 3 | 1A.3 | Recent files and state folder | 0.5 to 1 |  |
| 4 | 1A.4 | Autosave and recovery | 2.5 to 3.5 | A timing run on the largest validation design before merge |
| 5 | 1A.5 | Web minimum | 0.5 to 1 |  |
| 6 | 1A.6 | Docs, ledger and manual pass | 0.5 to 1 |  |
| 7 | 1B.1 | History core | 3 to 4 | Nothing. It can start earlier as a fourth session |
| 8 | 1B.2 | Document subtree preservation | 1 to 1.5 |  |
| 9 | 1B.3 | Workshop slice and settled lines | 2 to 2.5 |  |
| 10 | 1B.4 | Restore order and staleness | 1 to 1.5 |  |
| 11 | 1B.5 | Shell integration, with the Edit menu | 2 to 2.5 |  |
| 12 | 1B.6 | Docs and the phase-1 adversarial review | 0.5 to 1 |  |
| 13 | 1C.5 | File > Export menu | 1 to 1.5 | 1C.1 to 1C.4 in lane 3 |
| 14 | 1C.6 | PNG capture | 2 to 3 |  |
| 15 | 1D.2 | Help menu, opener, About line | 1 to 1.25 | 1C's version wiring in lane 3 |
| 16 | 1D.3 | Guides and README | 0.75 to 1 |  |
| 17 | 1D.5 | Packaging and release notes | 0.5 to 0.75 |  |
| 18 | Release | Release cut with `scripts/native/release.ps1` | Yours |  |
| 19 | 1D.6 | New-user run-through. This is gate 1 | 0.5 to 1 | The named tester |
| 20 | 2B.4 | Viewport tools and overlay | 2 to 3 | 2B.1 to 2B.3 in lane 2 |
| 21 | 2B.5 | Port checks and Channels card | 2.5 to 3.5 |  |
| 22 | 2B.6 | Web warning, docs, manual pass | 0.5 to 1 |  |
| 23 | 2A.3 | Create, apply and carry | 3 to 4 | 2A.1 and 2A.2 in lane 3 |
| 24 | 2A.4 | Generator UI | 2.25 to 3 | 2C.1 in lane 2 |

## Lane 2: solver

45.5 to 47.5 days of spec size. This lane carries the corrected model, which gate 2 depends on.

| # | Step | Work | Days | Waits for |
| --- | --- | --- | --- | --- |
| 1 | 2B.1 | Port frame fix on both engines, with the joint version bump | 2.5 to 3.5 |  |
| 2 | 2B.2 | Ports follow the plate | 1 to 1.5 |  |
| 3 | 2B.3 | Probe and box sizing | 1.5 to 2 |  |
| 4 | 2C.1 | Measurement module | 3 |  |
| 5 | 2C.2 | Uniform integration and warning codes | 2 |  |
| 6 | 2C.3 | Adaptive integration | 3 |  |
| 7 | 2C.4 | Headless fixture and end-to-end test | 1 |  |
| 8 | 2C.5 | Battery, timing, docs | 1.5 |  |
| 9 | 2D.1 | Duct module | 2 |  |
| 10 | 2D.2 | Momentum rewrite | 2 |  |
| 11 | 2D.3 | Heat-transfer field and transition | 1.5 |  |
| 12 | 2D.4 | Result plumbing | 2.5 | 1C.1 in lane 3 |
| 13 | 2C.6 | Hand-off check with 2D | 0.5 |  |
| 14 | 2D.5 | Self-golden | 1.5 |  |
| 15 | 2D.6 | Re-pins and qualification | 3 |  |
| 16 | 2D.7 | UI, release notes, docs | 3 | 1C.2 in lane 3 |
| 17 | 2F.1 | Issue extraction and shared constant | 2 |  |
| 18 | 2F.2 | Panel model | 2 | 1B in lane 1 |
| 19 | 2F.3 | Authoring renderer | 2 |  |
| 20 | 2F.4 | Custom-fluid editor | 1.5 |  |
| 21 | 2F.5 | Property preview | 2.5 | 1A in lane 1 |
| 22 | 2F.6 | Results, plot and Apply | 2 | 1B in lane 1 |
| 23 | 2F.7 | Web note, as its own pull request | 0.5 |  |
| 24 | 2F.8 | Docs, review, walkthrough | 1.5 |  |

2C has no prerequisites. If you can review a fourth session, start 2C.1 at once and let 2D follow 2B.3 directly. The corrected model then arrives about 10 days of spec size sooner.

## Lane 3: data and validation

38 to 44.25 days of spec size, plus 4 to 6 days for the validation steps marked V.

| # | Step | Work | Days | Waits for |
| --- | --- | --- | --- | --- |
| 1 | 1C.1 | Stamp plumbing | 3 to 3.5 |  |
| 2 | 1C.2 | CSV builders | 3 to 3.5 |  |
| 3 | 1C.3 | Headless twin of the exports | 1 to 1.5 |  |
| 4 | 1C.4 | VTK writer | 1.5 to 2 |  |
| 5 | 1D.1 | Issue forms | 0.25 | The labels |
| 6 | 1D.4 | Importer and Waterblock pins | 0.75 to 1 |  |
| 7 | V3 | Predict bridge, first version | 2 to 3 | V1 |
| 8 | V4 | First comparison: today's model against the twin | 0.5 | The twin results, V2 |
| 9 | 2A.1 | Generator core | 4 to 5 |  |
| 10 | 2A.2 | File block and lowering | 3 to 4 | 1A in lane 1 |
| 11 | 2E.1 | Run-record module | 2.5 |  |
| 12 | 2E.2 | Fingerprints | 2.5 | 2D.4 in lane 2 |
| 13 | 2E.3 | Recording and persistence | 2.5 | 1A.2 in lane 1 |
| 14 | 2E.4 | History UI | 2.5 |  |
| 15 | 2E.5 | Sweep runner | 4 |  |
| 16 | 2E.6 | Sweep window | 2.5 |  |
| 17 | 2E.7 | Headless sweep and docs | 2 |  |
| 18 | V5 | Twin comparison with the corrected model | 0.5 to 1 | 2D.6 in lane 2. Run it as soon as that merges |
| 19 | 2A.5 | Web preservation | 1.5 to 2 |  |
| 20 | 2A.6 | End-to-end gate and docs | 1.5 to 3 | 2A.3 and 2A.4 in lane 1 |
| 21 | V6 | Bench pack | 1 to 1.5 |  |

## Validation track

The specs build the tools. This track makes them answer gate 2. It is new work of 5 to 7 engineer-days, inside the 5 to 10 that the Overview's gate check allowed. ANSYS time and rig time come on top.

| # | Work | Who | Days | When |
| --- | --- | --- | --- | --- |
| V1 | Reference case: one sheet, one STL, one test matrix | You, from an agent's draft | 1 | Before agents start |
| V2 | ANSYS twin: 8 pressure-drop points and 3 load points | ANSYS engineer | ANSYS time | As soon as V1 is frozen |
| V3 | Predict bridge: app output into the harness's predicted CSV | Agent, lane 3 | 2 to 3 | After 1C.3 |
| V4 | First comparison, with today's model | Agent, you read it | 0.5 | When V2 and V3 exist |
| V5 | Twin comparison with the corrected model. Gate 2, first pass | Agent, you read it | 0.5 to 1 | When 2D.6 merges |
| V6 | Bench pack: metadata, CSV templates, predictions filed in advance | Agent | 1 to 1.5 | After 2E.7 |
| V7 | Bench campaign. Gate 2, final | You and the rig | Rig time | When hardware arrives |

**V1, reference case.** Use the parallel-channel plate at the dimensions of 2A's default spec, so the generator can later rebuild the same plate. The sheet fixes the plate and channel dimensions, port positions, material, water as the coolant, inlet temperature, heater footprint, sensor positions with a `sensor_layout_id`, and the flow and load points. The ANSYS engineer builds the geometry from the sheet and returns an STL. The app imports that STL, so the comparison does not wait for 2A.

A draft of the sheet is in Cryo Studio reference case for the ANSYS twin. It found that the generator's plate has closed channels and no manifolds, so the heated model uses the plate as it is and the pressure-drop model adds a plenum at each end.

**V2, twin matrix.** The Overview first recommended three flows and two loads. The harness does not accept that. Its pressure-drop check needs at least 8 points spanning a 3x flow range, and with fewer it reports the data as not adequate and exits with an error. The validation guide also asks for thermal resistance at 3 or more loads. So the sheet asks for 8 isothermal pressure-drop points on a fluid-only model and 3 heated points on a model of the plate. It adds one finer-mesh repeat per model, so the twin's own numerical error is known. That is 13 solves on two small models. Results come back in the two bench CSV layouts, marked as a twin and not as rig data. The Overview's decision row now says eight flows and three loads.

**V3, predict bridge.** The harness's `predict` command is a stub today. Spec 2E leaves the predicted CSV out on purpose, because its `test_id` values must match a measured file. The bridge fills that gap. It reads the test matrix, runs the desktop app headless at each point, and writes the `test_id,predicted_dP_Pa` and `test_id,predicted_Rjc_K_per_W` files with a `# source:` line naming the engine version and commit. It must use the desktop engine, because after 2D the web engine keeps the old model. The first version runs one headless solve per point with flags that exist today, such as `--open`, `--run-plate` and `--dump-plate-json`. It moves to 2E's `--sweep` and `--dump-sweep-csv` once 2E.7 lands. The reference-case sheet settles which outputs to use: the plate result's Rjc, which is the heater-average temperature less the inlet temperature, divided by the load, and the channels' total pressure drop.

**V4, first comparison.** Run today's model against the twin with `node scripts/validate-bench.mjs compare`. This proves the whole path early and records how far off today's model is. That gap is what 2D has to close.

**V5, twin comparison.** The same command with the corrected model. The harness passes a mean error within 15 % for pressure drop and within 25 % for thermal resistance. Start with those bands for the twin and record the raw error next to the verdict. A twin has no sensor noise, so a tighter band may be right later. That is your call. File the report under `validation/reports/`.

**V6, bench pack.** Everything the rig day needs, filed before the rig exists: the rig metadata file from the `rig-metadata-template.csv` template, measured-CSV templates with the `test_id` values already filled in, the sensor-layout map, and the predicted CSVs. Commit the predictions before any measurement. The harness never applies a calibration factor silently, and predictions filed first keep it that way.

**V7, when hardware arrives.**

1. Run the pressure-drop sweep with water: 8 or more points over a 3x flow range. Compare with `--kind dpflow`.
2. Only when that passes, measure thermal resistance at 3 or more loads. Compare with `--kind rjc`.
3. File the measured CSVs and the report.
4. Then settle 2D's open question on calibration multipliers, with real data.

## Checkpoints

| Checkpoint | When | What you decide |
| --- | --- | --- |
| Pace | After the first three merges | How many hours of your review one step costs. Project the rest from that, and choose three or four lanes |
| Gate 1 | After 1D.6 | Pass rule from the Overview: a new user solves a plate from the guide in 10 minutes, converged, with the energy balance within 1 %. Check first that the tester's PC has a Vulkan driver |
| First comparison | After V4 | Whether the comparison path works, before the model work depends on it |
| Gate 2, first pass | After V5 | Whether the corrected model agrees with the twin. A miss here costs less than a miss on the rig |
| Phase 2 close | After 2F.8 and 2A.6 | Phase-2 adversarial review, release, bench pack complete |
| Gate 2, final | After V7 | The bench verdict, and the calibration question |

## What this plan rests on

- Nothing has been built or run. The specs were not checked again after the third cross-check's corrections.
- The lanes, the order inside them and the validation track are my proposal. The step prerequisites come from the specs. Where 2D.4 says it needs 2B merged, I read that as 2B.1, the step that holds the changes it names.
- The validation sizes are my estimates. No agent pace has been measured, so the plan gives no calendar dates.
- V1 assumes the app's existing STL import can load the reference plate. V3 assumes today's headless flags can run and dump one plate solve per point. Neither was run. An agent should confirm both from the code first.
- An ANSYS twin is another model, not a measurement. Agreement with it shows that two models agree. Only the bench closes gate 2.
