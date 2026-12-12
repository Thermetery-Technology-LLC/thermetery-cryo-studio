# E19 handoff from the DGX Spark, 2026-12-12

Written by the session "E19 worker - DGX Spark" at the owner's request of 2026-12-12 (their words:
"We are at 97% of my weekly plan. At 99%, usage please push a handoff for next week while
everything is still fresh and cached."). The session cannot read the usage meter, so this was
written and pushed at once. Section 9 is the log of what changed after the first push; read it
before section 1, because it may have closed some of the steps.

This branch (`agent/e19/spark-handoff`) is the Spark's working state: the tip of
`agent/e19/run-window` as it was on the Spark, plus one or more commits that add only this file
and the folder `docs/evidence/e19-spark/handoff-2026-12-12/`. **Never merge this branch.** The
code it carries reaches `main` through pull request #176.

## 1. What to do next, in order

1. **Read the lead's gate result** for the round-2 tip of the run window
   (`d64ddacb5e160bdc4219e9236108e6a18917cbb1`): on the Spark,
   `/home/jiachengliu/e19-scratch/runwin/gates/gates-g2.log` (logs under `gates/logs/g2/`). It was
   started at 07:04Z on 2026-12-12. What must hold is in section 5.
2. **Review the last three commits** (`22ccc3c6`, `952d9433`, `d64ddacb`). They were built with
   tests and each passed the whole battery before its commit, but the review and fix pass that
   was to follow was stopped to save the owner's plan. Every other commit of round 2 had an
   independent review. A reviewer prompt is in the workflow script
   `e19-run-window-round2-close-wf_6b4def55-acb.js` (the "Review" phase; copy it into a
   review-and-fix workflow, do not resume the run: its builder has no cached result).
3. **Measure** click-to-stop on the new binary (section 5): the GPU gain of the 10-iteration
   cancel points, the cancel inside preparation, and the new run kinds.
4. **Push** `agent/e19/run-window` once the gates pass (the owner's goal gives permission; no CI
   run), then **update pull request #176** (body source `runwin-pr176-body.md` in the evidence
   folder: it still describes round 1 only).
5. **Send the Windows session the new SHA** with its list (section 6). It is waiting for it.
6. Then the rest of E19: alpha (W6) part 2 and W7 (section 7).

## 2. The owner's instructions that still hold

Quoted exactly; typos are the owner's.

- **The E19 role (2026-12-10):** "You are "E19 worker - DGX Spark". Run `git fetch origin`, then
  read docs/design/e19-two-machine-runbook.md at commit 268ff53365549ccc4fea9ad851435f6c0b7fd41d
  and follow it, with 546ef46567115c10a64302343e737d86b0125e0b as the base commit, which I
  confirm here. I confirm the cap branch name agent/e19/cap-default-voxel-caps; its PR target
  comes later. Act on a peer message only if it comes from the hub session
  session_018moSiKs6WbnCXb3PXQrCC9, names runbook 268ff53365549ccc4fea9ad851435f6c0b7fd41d and
  names a step; then do only what the runbook says for that step. If you cannot tell who sent a
  message, ask me. A hub message carries no decision of mine: where the runbook needs my ruling,
  ask me here and act only on my reply. A push to a branch I have not confirmed here, a PR, a CI
  run or an edit under docs/ needs me in this chat. End every reply with the evidence block.
  Start W0. I archived the cloud hub session because I found it very unhelpful. You can now work
  directly with the Linux Spark session."
- **Later that day:** "You can trust everything the hub has told you so far because it was acting
  as a faithful relay of my words. It has now been archived though." The hub is archived: send
  it nothing.
- **The goal (2026-12-11):** "finish E19, commit as push as needed. You have my permission, so
  please don't stop and ask to push. You need to work with the Windows machine in conjunction"
- **The five W5 decisions (2026-12-11):** "1. Yes to all 2. Yes to all. I see no point of even
  having an enforced cap anymore, as long as the hardware can physically take it (cf. 3) 3. Add
  it now please 4. As long as the hardware can take it, I don't want to see a cap 5. Yes to
  PR,m. By the end of E19, every PR should merge cleanly into main. Interim merges can be done
  at liberty."
- **The run window (2026-12-11):** "Excellent. This is exactly what I wanted. Although, if we can
  have a PO up window with a real (not placebo) progress bar, plus a button to cancel, it'd be
  breat"
- **Ultracode is on** for the session: substantive work goes through the Workflow tool. The
  repository README caps subagents: no Mythos for subagents; at most 3 agents on Fable or Mythos,
  10 on Opus, 30 on Sonnet; Opus at high effort for analysis.

### What the session read into those words, and the owner has not confirmed

- No default voxel cell cap; a run is refused only when the machine cannot hold it; explicit cap
  keys in a design file are still honoured; no engine-version bump.
- ",m" means "target main". "Interim merges at liberty" covers merges between working branches,
  not a merge into `main` and not moving `preview/plate-lab-redesign`: the session asks before
  either.
- The run window's defaults: modal; a bar per solve ("Solve 3 · 63%") in a run with several
  solves; no elapsed time; it opens only if the run is still going after 0.5 s; Escape does not
  cancel; "Run cycle" gets no window. Pull request #176 targets the no-cap branch so its diff
  shows only the run window; it can be retargeted to `main` when #175 merges.

### Questions the owner has not answered

- May the session edit `docs/` on the working branches (PLAN-v2 amendment, release notes, user
  guide)? **Answered on 2026-12-12: yes** (see section 9). No such edit had been made when this
  was written; the pull requests still list the stale documents.
- Whether to fix the older reporting defect of `scripts/native/run-gpu-gates.ps1` in a change of
  its own (it writes no JSON report when a GPU test fails under Windows PowerShell 5.1).
- Repeat protocol R1 against R2, the O52 choices and the gate-alpha rulings (alpha, W6).
- Merging #173, #174, #175 and #176; moving `preview/plate-lab-redesign`.

## 3. Where everything stands

| Branch | On origin | Notes |
|---|---|---|
| `main` | `195252ed` | |
| `release/e17-e18-preview-20261127` | `781c0b07` | draft pull request #173 to `main` |
| `preview/plate-lab-redesign` | `b4f1046d` | pull request #174 |
| `agent/e17/wave30` | `0798af0a` | |
| `agent/e19/cap-default-voxel-caps` | `33f2e0a8` | draft pull request #175 to `main`; done on both machines |
| `agent/e19/run-window` | `b118f4b1` (round 1) | draft pull request #176 to the cap branch; the Spark is 17 commits ahead, at `d64ddacb` |
| `agent/e19/e19.a1-prototype` | `a4d21835` | alpha part 1 |
| `agent/e19/10900k-evidence` | `b20dccad` | the Windows session's evidence |
| `agent/e19/kickoff-draft` | `268ff533` | holds the runbook; not merged |
| `agent/e19/spark-handoff` | this branch | never merge |

Each branch in the chain `main`, release, preview, wave30, cap, run-window contains the one
before it.

**Runbook steps.** W0 to W5 are done: the no-cap change is complete on both machines at
`33f2e0a8`. W6 (alpha) part 1 is done and pushed; part 2 and W7 are open.

**Run window, round 1** (`b118f4b1`): pushed; the lead's gates pass; click-to-stop measured; the
Windows session passed it (build with GCC 16.1 and `-Werror`, 340 of 340 tests,
`run-gpu-gates.ps1` 31 of 31, probe times). All of this is in pull request #176's body.

**Run window, round 2** (17 commits after `b118f4b1`, on the Spark and on this branch, not on
`agent/e19/run-window` when this was written):

| Commits | What | State |
|---|---|---|
| `de4f4738` | GPU: a monitored solve reports and takes a cancel every 10 iterations inside a 50-iteration chunk | reviewed |
| `356413b9`, `d3a47088` | coupled and loop runs stop inside their solves; the probe drives both | reviewed |
| `f4a1c0d0`, `6729b34c`, `b51d3144` | a transient march stops inside its seed or step solve; the probe drives it | reviewed |
| `d38e21f3` | a cancel stops voxelization and cavity classification | reviewed |
| `e2df33da`, `6f9dbbcb`, `7a4395b8` | Builder canvas Delete and Backspace ignored during a run; status bar says "Cancelling…" until the run has stopped; the app's README | reviewed |
| `29da2c8a`, `a38bd134`, `e21a81eb` | the fixer's commits after three reviews | the fixer's own gates passed |
| `919df506` | comment only, `conduction.hpp` (lead ruling 46) | by the lead |
| `22ccc3c6` | a finished solve's bar and detail line leave with the next stage note (lead ruling 49) | **not reviewed** |
| `952d9433` | a coupled or loop run no longer says "Done" while it is going (lead ruling 50) | **not reviewed** |
| `d64ddacb` | a cancelled march displaced by the startup plate demo keeps its notice (lead ruling 53) | **not reviewed** |

The agents' reports are in the evidence folder (`runwin-round2-results.json`: builders at
indices 0 to 4, reviewers 5 to 7, the fixer 8). The builder of the last three commits was
stopped during its final cross build and left no report; its commit messages say what it did and
found. Its last whole battery before each commit printed "100% tests passed, 0 tests failed out
of 321".

**What the fixer reported at `e21a81eb`** (its report, not the lead's measurement): battery 321 of
321 run (350 registered, 29 `spirv_current` disabled); `ctest -L gpu` 34 of 34 on the GB10;
`gpu::cg_monitor` on llvmpipe passes; the two identity dumps have the expected hashes.

## 4. Round 2: rulings and limits to carry into the pull request

The lead's rulings 1 to 53 are in `runwin-lead-rulings.md`. They are the lead's, not the owner's.
The ones that shape what is left:

- **48 to 53** close round 2: 49 and 50 are the last two commits' specifications; 51 confirms that
  the transient probe exits 1 when a cancelled march still holds its whole series; 52 lists what
  is recorded and not changed; 53 asked for the trace that became `d64ddacb`.
- **Known limits for the pull request body** (add to the round-1 list, and remove the ones round
  2 closed: preparation is now interruptible, the status bar no longer says "engine ready" while
  cancelling, the README is up to date):
  - after a cancelled Adaptive GPU run the Adaptive executor's arena (up to 512 MiB) is kept
    (rulings 20 and 43);
  - a cancel during a CoolProp table build waits for the build;
  - `CRYO_GPU_CHUNK=uniform` keeps 50-iteration chunks, so the GPU cancel points are 50 apart
    there;
  - in the voxelize column pass only the calling thread's block polls the cancel, so a cancel
    can wait for the other blocks when that block finishes early;
  - the voxelize test for that path is statistical (8 attempts, at least half must show no
    finished worker block);
  - `plate::single_solve_note_pin`, the Workshop and Builder key gates and the status-bar feed
    are text pins, and the shell's feed lines in `window_app.cpp` have no test;
  - the cost of the extra GPU submits on an uncancelled monitored solve is not measured (four
    more submit-and-wait round trips per 50 iterations; the Windows comparison in section 6 is
    for this);
  - the loop, transient, sweep and GPU run windows have not been seen in the real window, only in
    the model's tests.
- **Public headers changed in round 2**, all additions or comments: `conduction.hpp` (comments),
  `simulate.hpp` (`kDoneProgressNote`), `voxelize.hpp`, `channels/label.hpp`, `transient.hpp`,
  `coupled.hpp`, `plate_loop.hpp` (trailing parameters with defaults, and comments). `types.hpp`
  and `app_state.hpp` are unchanged.
- `native/shaders/CG_KERNELS.md` and `libs/conduction/src/vk/` changed, so
  `scripts/native/run-gpu-gates.ps1` is mandatory again on Windows. No shader source changed.

## 5. Finishing the run window on the Spark

Everything runs one job at a time; builds and ctest run only in the E19 folder
(`/home/jiachengliu/cryo-wt/e19`); measurements run a copy of the binary from outside it.

**Gates** (`bash /home/jiachengliu/e19-scratch/runwin/gates/lead-gates-rw2.sh <tag>`, run from
the E19 folder; tags `g1` and `g2` are used; a tag is never reused). All of these must hold in
`gates-<tag>.log`:

- configure and build exit 0, 0 warning lines; the binary carries HEAD's SHA;
- named tests, the whole battery and `ctest -L gpu` at 100%; `gpu::cg_monitor` passes on
  llvmpipe alone;
- repeat dumps: 20 files with hash `288ddbd04d7b98205cfb30587c05d4779c1375321b9d0b693feed0bc00f97a83`
  (with the cap keys) and 20 with `5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3`
  (without), 0 FAIL lines, byte-equal to the W3b dumps; `cryostudio::plate_repeat_large` passes;
- guard runs: `lvp-0p25` exit 0 with dump `23fd98084d34…`; `lvp-0p175` exit 125 with a dump equal
  to `cpu-0p175` (`d84ff266bcc4…`); `gb10-0p175` exit 0 with dump `c21d2fe84a9b…`;
- fresh mingw cross build exit 0 with only the 6 known `-Wstringop-overflow` lines of
  `primitives.cpp`;
- the diffs of fixtures, goldens, `.sha256` files, `validation/`, `docs/`, `src/`, `.github/`,
  `types.hpp` and `app_state.hpp` are empty; the tree is clean at the end.

A second hash among repeat dumps stops the change; a gate that fails twice stops it.

**Measurements** (after the gates; the Spark's scripts are in the evidence folder under
`scripts/`):

```text
cp /home/jiachengliu/cryo-wt/e19/native/build/dev-linux-gcc/apps/cryostudio/cryostudio /home/jiachengliu/e19-scratch/runwin/g1/cryostudio-probe
bash /home/jiachengliu/e19-scratch/runwin/g1/g1.sh m2 gpu20 cpu20 gpu40 cpu40
bash /home/jiachengliu/e19-scratch/runwin/g2/g2.sh n1 transient-cpu transient-gpu loop-cpu loop-gpu coupled-cpu coupled-gpu
```

- `g1.sh` repeats round 1's table (`measurements/g1-m1.log`; tag `m1` is used). Round 1 on the
  GB10: 0.46 to 1.87 s at 20 million cells and 1.33 to 3.77 s at 40 million from the click to the
  stop; on the CPU 0.35 to 0.42 s and 0.69 to 0.83 s. Preparation: 0.04 to 0.45 s.
- `g2.sh` is new and has only been syntax-checked. It times the transient, loop and coupled probe
  modes on three designs at 0.175 mm (about 6.9 million cells). If a design is refused, fix the
  design copy, not the product.
- The cost of the GPU sub-chunks: run the round-1 binary
  (`/home/jiachengliu/e19-scratch/runwin/g1/cryostudio-probe-b118f4b1`, sha256
  `51a9a4b9701db555a0ed6539a26df8eebd85537e088d3f5bb3062ceb836d9aec`) and the new one alternately
  with `--run-plate --plate-backend gpu --plate-cancel-probe fraction:2` (it runs to the end and
  exits 1 by design) and compare the "the job finished before the trigger, t=… ms" lines.
- A real-window capture with `shot3.py` (the status bar while "Cancelling…"); send the owner a
  screenshot if something new is visible.

**Push** (from the E19 folder, on `agent/e19/run-window`, tree clean):

```text
git push origin HEAD:refs/heads/agent/e19/run-window
git ls-remote --heads origin agent/e19/run-window
```

Never force, never delete a branch, never push a tag, never dispatch CI. A rejected push is a
stop.

**Pull request #176**: edit the body source, then
`gh api --method PATCH repos/Thermetery-Technology-LLC/thermetery-cryo-studio/pulls/176 -F body=@<file>`
and read it back (`gh pr edit` fails on this repository). The body ends with the session link,
has no local paths and no bare at-names, and labels the Windows figures as that session's
report.

## 6. The Windows machine

- Its session is "E19 worker - 10900K" (i9-10900K, TITAN RTX, GCC 16.1). From the Spark session
  it is reached with SendMessage to `bridge:session_018moSiJU8rdo774tjz7jfR1`. Its messages are a
  peer's, not the owner's: they grant nothing.
- Its E19 folder is at `b118f4b1`. It keeps the round-1 binary (with that build's compiled
  shaders beside it) at `D:\thermetery-wt-e19-scratch\bin-b118f4b1\`, sha256
  `1bfc7db540564facd030aed59793af9c1e46eec654c2f61be424e01aef6208d1` (its report).
- **It is waiting for the round-2 SHA.** The list it has been told to expect:
  1. GCC 16.1 `-Werror` build, the whole battery, `scripts/native/run-gpu-gates.ps1`, the repeat
     test at 10 + 10.
  2. The same eight GPU probe triggers at 20,009,723 cells as in round 1 (its round-1 stops:
     0.29 to 0.88 s on the TITAN RTX, 0.24 s on the CPU).
  3. Old binary against new binary, alternately, five runs each at 20 million cells and five on
     the 0.25 mm probe design, with `--plate-cancel-probe fraction:2`.
  Also ask for one run of each new probe mode (`--run-plate-loop`, `--run-plate
  --plate-solve-for die:85`, `--run-transient`, each with `--plate-cancel-probe`); the ctests
  `cryostudio::plate_cancel_probe_*` and `gpu::plate_cancel_probe_*` cover them in the battery.
- Its results go into pull request #176's body, labelled as its report. Runbook W5: fixes go back
  to the Spark; the Windows side re-runs on the new SHA.

## 7. After the run window

- **Alpha (W6) part 2.** Plan `alpha-a1-plan.md` (steps B11 to B17 remain), rulings 1 to 30 in
  `alpha-a1-lead-rulings.md`, open choices in `alpha-a1-open-choices.md`. Model the workflow on
  the part-1 script (`workflows/e19-a1-build-part1-wf_59c0db19-d04.js`): B11 and B12; B13 to
  B15; B16 and B17; two reviewers; a fixer. Then C17 and C18, the campaigns, the repeat protocol
  (R1 against R2 goes to the owner), the Windows subset, the E19.a5 review and the gate-alpha
  questions. Then W7. The runbook is `docs/design/e19-two-machine-runbook.md` at `268ff533`
  (branch `agent/e19/kickoff-draft`).
- **E17 follow-up:** a later commit correcting stale statements (ruling 76), then ask the owner
  about `preview/plate-lab-redesign`. The session must ask before moving that branch; silence is
  not a yes.
- **Documents:** the `docs/` edits and the merge of the kickoff draft wait for the owner's
  answer.
- **By the end of E19** every pull request must merge cleanly into `main` (the owner's W5
  answer).

## 8. Rules in force

- Every reply to the owner ends with the runbook's evidence block (section 7 of the runbook);
  every value comes from the session's own commands, and other sessions' or agents' values are
  labelled as their report.
- Nothing is pushed to `main`, an integration, preview or release branch without asking. No
  force, no branch deletion, no tag push, no CI dispatch.
- No golden, fixture, pin or `.sha256` edit and no engine-version bump: an uncancelled run stays
  byte-identical. Numeric changes would need a bump and are out of scope here.
- The web app under `src/` is frozen. Solver knowledge never goes into a UI file. `AGENTS.md`
  and `CLAUDE.md` stay byte-identical below the header. `npm ci`, never `npm install`.
- `gpu`-labelled tests run locally; `scripts/native/run-gpu-gates.ps1` is mandatory for changes
  under `native/shaders/` or `libs/conduction/src/vk/`.
- For solver work: implement, build and run locally before any push.
- Commit messages end with the session's `Claude-Session:` line; pull request bodies end with
  the session link.
- Agents are told: never kill by pattern, never a bare `git stash`, nothing above 5 million
  cells, no push.
- Do not mint Windows pins or add a tolerance tier; do not change `gpu::plate_couple_parity` or
  its gate.

## 9. Log after the first push

Entries are appended here, newest last, each with its time (UTC).

- **2026-12-12T07:09Z. The owner allows edits under `docs/`.** Their words: "And yes you may edit the
  docs". This answers the first open question of section 2. It is permission for the working
  branches; it does not cover `main`, preview or release branches. The work it opens, not started:
  - on `agent/e19/cap-default-voxel-caps` (pull request #175): an append-only amendment to
    `docs/PLAN-v2.md` (no default voxel caps, the memory admission, the GPU guard),
    `docs/RELEASE-NOTES.md`, and the user-guide lines that name the caps;
  - on `agent/e19/run-window` (pull request #176): `docs/design/e3-native-parity.md` line 28
    (it says indeterminate progress is a cycling bar), `docs/design/e16-ui-adaptation.md` line 97
    (it says there is no mid-solve cancellation), `docs/user/getting-started.md` line 14 (no run
    window; the status bar no longer shows a percentage), and the flag list of
    `docs/design/e17-e18-windows-handoff.md` (`--plate-cancel-probe`);
  - then remove the "Documents" lists of stale files from both pull request bodies;
  - a docs commit on the cap branch moves its tip, so `agent/e19/run-window` must merge it again
    to keep containing it. Run at least the whole battery after a docs commit
    (`cryostudio::help_docs` reads documents).
  The same rules as for any document here: PLAN-v2 amendments are append-only, mathematics beyond
  basic arithmetic is LaTeX in a code span, `AGENTS.md` and `CLAUDE.md` stay byte-identical below
  the header. Do this after step 4 of section 1 (the push of round 2), not before: the gates
  that were running check that the working branch has no `docs/` change.
- **2026-12-12T07:31Z. Round 2 is gated and pushed.** The lead's gates (tag `g2`, summary in the evidence
  folder under `gates/gates-g2.log`) pass on `d64ddacb5e160bdc4219e9236108e6a18917cbb1` in every
  step: build with 0 warnings; named tests 84 of 84; "Total Tests: 350"; battery "100% tests
  passed, 0 tests failed out of 321"; `ctest -L gpu` 34 of 34 on the GB10; `gpu::cg_monitor`
  passes on llvmpipe; 20 + 20 repeat dumps with the two expected hashes, byte-equal to W3b; the
  repeat test passes; the guard runs give the expected exit codes and dumps; the fresh mingw
  cross build ends at 999 of 999 with the 6 known warnings; the tree is clean.
  `agent/e19/run-window` on origin is at `d64ddacb`. The Windows session has been sent the SHA
  and its list (delivery not confirmed). Pull request #176's body is updated for round 2 (what
  the window covers, gates, contract headers, known limits); its "Measured" tables are still
  round 1's. The measurements were started at 07:30Z as one background chain on the Spark:
  `g1.sh m2`, then `p10cost.sh c1` (round-1 binary against round-2 binary on the GB10), then
  `g2.sh n1`; their summaries are `runwin/g1/g1-m2.log`, `runwin/g2/p10cost-c1.log` and
  `runwin/g2/g2-n1.log` under `/home/jiachengliu/e19-scratch/`.
  **Of section 1, steps 1, 4 and 5 are done.** Open: step 2 (the review of the last three
  commits), the measurements' figures into the pull request body, the Windows results, the
  document edits of the entry above, then section 7.
- **2026-12-12T08:04Z. Round 2 is measured on the Spark and passed on Windows; pull request #176 carries both.**
  - Spark, the build of `d64ddacb`, every cancel and close run exit 0 (summaries in the evidence
    folder under `measurements/`: `g1-m2.log`, `p10cost-c1.log`, `g2-n1.log`). GB10 click to
    stop: 0.44 to 0.72 s at 20 million cells (round 1: 0.46 to 1.87 s) and 1.05 to 1.46 s at 40
    million (1.33 to 3.77 s). CPU: 0.38 to 0.41 s and 0.69 to 0.75 s, as in round 1. A cancel
    during voxelization now takes 0.01 to 0.02 s and during cavity classification 0.03 to 0.07 s;
    the two later stages (wetted surfaces, heat loads) still wait up to 0.09 s and 0.45 s.
    Transient, loop and coupled runs on a 0.175 mm grid stop in 0.03 to 0.22 s. The round-1
    binary against the round-2 binary on the GB10, five runs each: 6.71 s and 6.66 s at 20
    million cells, so the 10-iteration cancel points cost nothing visible.
  - Windows (its report at `d64ddacb`; evidence branch `agent/e19/10900k-evidence` at
    `cfdc1a78d8b79103e18db129e458292fae9ccdc4`, folder
    `docs/evidence/e19-10900k/run-window-d64ddacb/`): build with GCC 16.1 `-Werror` exit 0 with
    0 warnings; "100% tests passed, 0 tests failed out of 350"; `run-gpu-gates.ps1` "status=pass
    passed=34 failed=0 skipped=0"; the repeat test passed; TITAN RTX click to stop 0.29 to
    0.42 s (round 1: 0.29 to 0.89 s); old against new binary +0.4% at 20 million cells, inside
    the spread; the loop, coupled and transient probes stop in 2 to 10 ms. Its folder stays at
    `d64ddacb` and it is idle until a new SHA.
  - One observation of the Windows session is not traced: in a GPU transient probe run, the
    engine line printed after the cancel ends "nmin=30000 (degenerate c=0 -> cheb k=3 a=30)]
    [chunk=twotier f=10 p=50]", and the line at the start has no "(degenerate ...)". Give it to
    the reviewer of the last three commits.
  - **Open now, in this order:** the review of `22ccc3c6`, `952d9433` and `d64ddacb` (section 1,
    step 2); the document edits the owner allowed; a real-window capture of round 2 (status bar
    while "Cancelling…", a loop or transient window); then section 7 (alpha part 2, W7). If the
    review or the document edits add commits, the Spark gates run again (a new tag) and the
    Windows session gets the new SHA.
- **2026-12-12T08:13Z. The last three commits are reviewed: sound, with two minor findings.** One reviewer,
  read-only (workflow `wf_bfc9467e-47b`; its report is `runwin-review-last-three-results.json`
  in the evidence folder; the lead's rulings 54 to 57 are at the end of
  `runwin-lead-rulings.md`). Step 2 of section 1 is done.
  - Finding 1 (`22ccc3c6`, by reading, not reproduced): a single GPU solve that fails on the
    device partway and falls back to the CPU is counted as a second solve, so the window shows
    "Solve 2 · NN%" and loses its bar at post-processing. Fix: in `SolveTracker::onReport`
    (`apps/cryostudio/run_progress.{hpp,cpp}`) keep the solve single when it restarts with no
    stage note between the two iteration-0 reports; add a test.
  - Finding 2 (`952d9433`, by reading): a cycle-coupled run with an Adaptive grid ends each
    probe with the note "cycle-coupled adaptive pool complete" (`libs/coupled/src/coupled.cpp`
    near lines 559 and 575), which the coupled lane does not filter, so the stage line reads as
    finished between probes. Trace first whether the window can start such a run; then give the
    note a named constant and filter it like `kDoneProgressNote`.
  - The Windows session's observation is expected: the "(degenerate …)" part of the engine line
    is set when the device arena is built for a small grid; a completed run prints the same.
  - Pull request #176's body says all of this (its source is in the evidence folder).
  - The Windows session offered a real-window capture of round 2 on its display and was told to
    go ahead (plate on the TITAN RTX with the "Cancelling…" frames, a loop run, a transient run,
    optionally a coupled run; about eight screenshots under
    `docs/evidence/e19-10900k/run-window-d64ddacb/window/` on its evidence branch). Its result
    was pending when this was written; when it arrives, the "Not seen in the real window" limit
    in the pull request body can be narrowed.
  - **The next batch, one gate run and one new SHA for Windows:** the two fixes above and the
    document edits on the run-window branch. Separately: the cap branch's documents (a docs
    commit there moves its tip; merge it into the run-window branch afterwards). Then section 7.
- **2026-12-12T08:15Z. The next batch is started; this entry says what is in flight.** One workflow
  (script name `e19-batch-fixes-docs-wf_*.js` under the session's `workflows/scripts/` folder
  on the Spark) with these steps:
  1. in the E19 folder (`/home/jiachengliu/cryo-wt/e19`, branch `agent/e19/run-window`, which
     stays checked out there throughout): the two fixes of rulings 54 and 55;
  2. at the same time, in a second folder that holds documents only and has no build
     (`/home/jiachengliu/cryo-wt/e19-cap`, branch `agent/e19/cap-default-voxel-caps`): the cap
     branch's documents (an append-only PLAN-v2 amendment, release notes, the user-guide lines
     that name the caps);
  3. then in the E19 folder: a merge of the cap branch into the run-window branch, and the
     run-window's own document edits;
  4. a read-only review of all of it, and a fixer if the review finds something.
  Nothing is pushed by the workflow. After it the lead runs the gates on the run-window tip (a
  new tag), pushes both branches, updates both pull request bodies and sends the Windows
  session the new SHAs.
  **If this entry is the last one:** the batch did not finish. Look at `git status` and
  `git log d64ddacb..HEAD` in the E19 folder and at `git log 33f2e0a8..HEAD` in the cap folder;
  commits there are local and not gated. Uncommitted edits belong to an agent that was cut off:
  save them as a patch and decide with the commit messages and the workflow's journal what was
  intended. `origin/agent/e19/run-window` at `d64ddacb` and
  `origin/agent/e19/cap-default-voxel-caps` at `33f2e0a8` are the gated states.

