# Phase 1 and 2 build specs

This folder holds the build specs for roadmap phases 1 and 2, the plan for building them with coding agents, and briefs for the first three agent sessions. Nothing here has been built or run. Everything was written on 2026-11-16 against commit `195252e`.

## What is here

| Path | What it is |
| --- | --- |
| `1A-*.md` to `2F-*.md` | The ten specs. Each has build steps, acceptance tests and a change table. |
| `briefs/` | Briefs for the first step of each lane: 1A.1, 2B.1 and 1C.1. Fill the four blanks first; `briefs/README.md` lists them. |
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
| Plan | Done. The open decisions stand at their recommended answers unless changed. |
| Briefs | 1A.1, 2B.1 and 1C.1 drafted, then checked against the code by a second agent. Four blanks to fill. |
| Reference case | Draft. Its open items are at the end of the sheet. |
| Code | Not changed. No gates run, because the machine used so far had no toolchain. |

## Next steps

These are the six setup items from `plan/software-plan.md`:

1. On the build machine, run `npm run gates:web` and the native `ctest` on main. Keep the output as the baseline.
2. Accept or change the open decisions in `plan/overview.md`.
3. Kickoff: assign epic and decision numbers, and add the kickoff doc, the dated `docs/PLAN-v2.md` amendment and the status tables. This folder is the spec commit.
4. Name a gate-1 tester, the ANSYS engineer and an owner for feedback.
5. Settle the reference case's open items and send it.
6. Create the GitHub labels that step 1D.1 needs.

Then fill the briefs' blanks and start the three sessions.

## Working preferences for Claude sessions

These were kept in local settings on the first machine and do not travel with the session.

- **Subagents.** Opus at high effort for analysis, and Haiku for mechanical edits that are fully decided. Do not use Mythos for subagents: it uses up the 5-hour usage limit fast.
- **Agents at once.** At most 3 on Fable or Mythos, 10 on Opus and 30 on Sonnet. Haiku has no limit. Run larger jobs in batches.
- **How the build runs.** One person directs coding agents and reviews their work. There is no date yet for hardware, and ANSYS time is limited. Plan in agent-sized steps, and give no calendar dates until a pace has been measured.
