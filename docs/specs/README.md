# Phase 1 and 2 build specs

This folder holds the build specs for roadmap phases 1 and 2, the plan for building them with coding agents, and briefs for the first three agent sessions. Nothing here has been built or run. Everything was written on 2026-11-16 against commit `195252e`.

## What is here

| Path | What it is |
| --- | --- |
| `1A-*.md` to `2F-*.md` | The ten specs. Each has build steps, acceptance tests and a change table. |
| `briefs/` | Briefs for the first step of each lane: 1A.1, 2B.1 and 1C.1. Their blanks were filled at kickoff; `briefs/README.md` says with what. |
| `plan/software-plan.md` | The plan: three lanes of build steps, the validation track and the checkpoints. |
| `plan/overview.md` | Spec sizes, shared mechanisms, the 19 open decisions with a recommendation each, and the gate check. |
| `plan/reference-case-ansys-twin.md` | Draft sheet asking the ANSYS engineer for 13 solves. Not sent yet. |
| `review/` | The gap review the specs come from. |
| `drafts/` | Files the specs ask for, written in full: `docs/export-formats.md` for 1C, and the guides and issue forms for 1D. They move to their real paths in those steps. The issue forms sit under `drafts/github/` so GitHub does not load them yet. |
| `working-notes/` | Notes from writing and cross-checking the specs. Superseded. |
| `tools/` | Scripts used to read the specs, run as `python -I docs/specs/tools/<script> docs/specs ...`. |

The four scripts in `tools/`:

- `step1.py` prints one build step's text, the acceptance tests and the change table.
- `prereq.py` prints the ordering sentences of each step.
- `hotfiles.py` lists the files that several specs change.
- `matrix.py` prints the reference case's flows and pressure-drop estimates.

## Live copies

The plan, the Overview, the reference case and the gap review are also Claude docs, where comments go. The files in `plan/` and `review/` are exports and leave out the drawings.

- Build specs, Overview and Software plan: https://claude.ai/artifact/GjR6Akd529xsBpHgydzsLf
- Reference case for the ANSYS twin: https://claude.ai/artifact/247r8iHivG9AvmoULahGgb
- Gap review: https://claude.ai/artifact/F34UtWYeYDFWsHoUtyY32S

The spec files here were spot-checked against the doc's spec tabs on 2026-11-16, but not compared in full. The size lines of 2B and 2F, one paragraph of 1C, and the new release-line step in the getting-started draft all match. The rules from the last round of corrections appear in 2D and 2E. Agents read the files here. If you change a spec in one place, change it in the other.

## Where things stand

| Item | State |
| --- | --- |
| Specs | Written and cross-checked three times. Not checked again after the last round of corrections. |
| Plan | Done. The open decisions stand at their recommended answers, accepted by default on 2026-11-17 under the owner's instruction to execute the plan. The owner may amend them. |
| Kickoff | Done on 2026-11-17 as E17 ([kickoff](../PLAN-E17-kickoff.md)) and E18 ([kickoff](../PLAN-E18-kickoff.md)), with a status table for each. |
| Briefs | 1A.1, 2B.1 and 1C.1 drafted, checked against the code by a second agent, and their blanks filled at kickoff. |
| Build machine | Linux aarch64 (GCC 13.3, Node 22.22), preset `dev-linux-gcc`. Native baseline is 242 of 243 ctests, with one recorded exception, `plate::adaptive_channels`. The web baseline passes: 2069 tests, and all 48 goldens match, 31 of them through the off-environment tolerance gate. Linux aarch64 is a supported platform by the owner's decision of 2026-11-17 (D-E17-12), so the one native exception is being fixed, not kept. |
| Reference case | Draft. Its open items are at the end of the sheet. |
| Code | Not changed. No build step has been started or built, and no gate has been run for E17 or E18. |

## Next steps

Still with the owner:

1. Name the gate-1 tester, the ANSYS engineer and an owner for feedback.
2. Settle the reference case's open items, freeze it and send it.
3. Create the GitHub labels that step 1D.1 needs, if they do not exist yet.
4. Run Windows verification: `release.ps1`, `run-gpu-gates.ps1`, the `native-msvc` check and the `_WIN32` paths, before anything merges to main, and re-mint on win32/node24 any web golden expected file regenerated on the build machine.
5. Record the web gate baseline (`npm run gates:web` on main) in the status tables.
6. Later in the plan: the release cut, the gate-1 run-through (1D.6) with the named tester, the ANSYS twin results (V2), reading the comparisons that need them (V4, V5), and the bench campaign (V7). All are open.

Then start the three sessions from the briefs, on the branches they name.

## Working preferences for Claude sessions

These were kept in local settings on the first machine and do not travel with the session.

- **Subagents.** Opus at high effort for analysis, and Haiku for mechanical edits that are fully decided. Do not use Mythos for subagents: it uses up the 5-hour usage limit fast.
- **Agents at once.** At most 3 on Fable or Mythos, 10 on Opus and 30 on Sonnet. Haiku has no limit. Run larger jobs in batches.
- **How the build runs.** One person directs coding agents and reviews their work. There is no date yet for hardware, and ANSYS time is limited. Plan in agent-sized steps, and give no calendar dates until a pace has been measured.
