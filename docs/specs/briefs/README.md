# Briefs for the first three sessions

Each brief starts one session, one per lane: 1A.1, 2B.1 and 1C.1. The three steps share no source file, so the sessions can run at the same time. A brief names the step's files, what must hold at the end, the tests that prove it, and when to stop. Paste one whole brief as the session's task.

## Before sending

All three assume setup items 1 and 3 of the plan are done. The gates must pass on the build machine, and the specs, the kickoff doc and the status tables must be in the repo. Then fill four blanks in each brief.

| Blank | What goes there | Comes from |
| --- | --- | --- |
| `docs/specs/` | The folder that holds the ten spec files. It is already right if this folder stays where it is. | This commit |
| `<KICKOFF_DOC>` | The kickoff doc that holds the phase's [F] work item. The repo has none for these phases yet. | Kickoff |
| `<STATUS_TABLE>` | The status table file for the phase, under `docs/design/`. | Kickoff |
| `<BRANCH>` | The branch name, which carries the epic number. | Kickoff |

Every session adds a row to a status table, and 1A.1 and 2B.1 each add to an [F] work item. Expect small merge conflicts in those documents.

## What the briefs add to the specs

Each brief follows its spec. The parts below are the drafting agent's own reading or choice, so check them before sending.

| Choice | Why | Brief |
| --- | --- | --- |
| Which rows of the change table belong to step 1 | The specs list changes by file, not by step. The agent split them from each step's text. | All three |
| The version bumps are recorded in step 1, not step 6 | Results change when 2B.1 merges, and the plan puts 2B.6 after gate 1. The 2B.6 brief should extend these entries, not add second ones. | 2B.1 |
| The session reproduces the bug before fixing it | The spec inferred the bug from the code and did not run it. | 2B.1 |
| A fixture whose mesh starts at (0,0,0) should change only in its version string | Ports are tested against world-space cell centres, so a zero shift changes nothing. It lets the session tell a real change from a mistake. | 2B.1 |
| Tests that pin the old version strings are in scope | Eight places in six test files pin the old strings, and most of them fail after the bump. The spec's change table does not list them. | 2B.1 |
| Three notes on newDesign: reset lines, node counter, derived plate state | The spec leaves them implicit, and each is easy to get wrong in `loadDesign`. | 1A.1 |
| One more include path and the build definitions on test targets | The controller test target lacks the include path that `plate_cli_json.cpp` needs. | 1C.1 |

Nothing in the briefs has been built or run. A second agent checked them against the specs and the repo code at commit `195252e`, and its eight findings are folded in. The main ones were confirmed in the code: the pinned version strings, the missing include path, the golden generator's overwrite rule, and the mixed reset lines in `loadDesign`.

Two statements in the 2B.1 brief rest on that agent's reading alone. One is that every golden case with ports uses a mesh whose minimum is zero. The other is that no native fixture needs regenerating.
