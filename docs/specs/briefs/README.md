# Briefs for the first three sessions

The blanks in the three briefs were filled at kickoff on 2026-11-17. `<KICKOFF_DOC>` is `docs/PLAN-E17-kickoff.md` for 1A.1 and 1C.1 and `docs/PLAN-E18-kickoff.md` for 2B.1. `<STATUS_TABLE>` is `docs/design/e17-document-workflow-status.md` for the E17 briefs and `docs/design/e18-plate-authoring-status.md` for 2B.1. `<BRANCH>` is `agent/e17/1a.1-document-key`, `agent/e17/1c.1-stamp-plumbing` and `agent/e18/2b.1-port-frame-fix`. Each pull request targets `agent/e17-e18-integration`.

Each brief starts one session, one per lane: 1A.1, 2B.1 and 1C.1. The three steps share no source file, so the sessions can run at the same time. A brief names the step's files, what must hold at the end, the tests that prove it, and when to stop. Paste one whole brief as the session's task.

## Before sending

All three assume setup items 1 and 3 of the plan are done. Setup item 3 is done: the specs, the kickoff docs and the status tables are in the repo. Setup item 1 is half done: the native baseline on the build machine is 242 of 243 ctests, with `plate::adaptive_channels` the one recorded baseline exception, and the web gate baseline is still pending. The briefs had four blanks, filled at kickoff as follows.

| Blank | What went there | Comes from |
| --- | --- | --- |
| `docs/specs/` | The folder that holds the ten spec files. It was already right. | This commit |
| `<KICKOFF_DOC>` | The kickoff doc that holds the phase's [F] work item: `docs/PLAN-E17-kickoff.md` (E17-F1) or `docs/PLAN-E18-kickoff.md` (E18-F1). | Kickoff |
| `<STATUS_TABLE>` | The status table file for the phase: `docs/design/e17-document-workflow-status.md` or `docs/design/e18-plate-authoring-status.md`. | Kickoff |
| `<BRANCH>` | The step branch, `agent/e17/...` or `agent/e18/...`, with its pull request into `agent/e17-e18-integration`. | Kickoff |

Every session fills its step's row in a status table and adds an evidence-log entry, and 1A.1 and 2B.1 each add a row to an [F] work item. Expect small merge conflicts in those documents.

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
