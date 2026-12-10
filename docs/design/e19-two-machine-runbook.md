# E19 two-machine runbook: DGX Spark and 10900K

## 1. Purpose and status

Draft of 2026-12-08, revised 2026-12-09, by the hub, sole writer of this file, `docs/PLAN-v2.md`,
the E19 kickoff and the E19 status tables; no step has run. It sets who does what, where and when
for W0 to W7 on the DGX Spark (Linux aarch64, dev-linux-gcc, build machine of record) and the
i9-10900K (w64devkit GCC, dev-w64devkit-full): the default voxel-cap change (ruled, not built,
`docs/PLAN-v2.md`, amendment "2026-12-08 — the default voxel caps rise", row CAP NOT STARTED), gate
α (`docs/PLAN-E19-kickoff.md:1155-1170`) and the Windows follow-up of handoff item O52. It rules on
nothing.

State on 2026-12-09, as the hub read it (sources named; nothing here is a worker's evidence):

- **The Spark.** The E17/E18 session finished waves 30 and 31 on `agent/e17/wave30` (steps 1D.11,
  1D.12, 1D.13, 1A.9 and 1A.10; E17 rulings 61 to 69) and announces any later build or battery to
  the hub. The process left by an older session (PID 2412186, `cryostudio --plate-demo`, started
  2026-09-26, about half the cores) was ended on 2026-12-09 on the owner's word in that session's
  chat; its load average fell from about 10 to 1.3. A Spark time taken before then, or while an
  announced E17/E18 build runs, is marked "loaded" and gates nothing.
- **The 10900K is downclocked** after overheating (owner, 2026-12-08). Its times are recorded and
  never a stop or a gate on their own; a missed time budget is reported, not acted on (9.8).
- **Peer-reported baselines.** The E17/E18 session reported 282 of 282 native tests passed at
  b4f1046 on the Spark (83 s, under load), 311 registered; and 283 of 283 at 25332578, the last code
  commit of the cap base (section 4), 312 registered, the new one `cryostudio::crash_dump`. The
  mingw cross check passed at both. The gap between registered and run is not explained here.
  `shader::fp_contract` and `gpu::plate_couple_parity` passed there; the parity test never failed on
  the Spark, so that says nothing about the GPU fix below. This is not a W1 result. E17 ruling 62
  (`agent/e17/wave30`, 5aa85130) corrects the E17 record on the next point.
- **O52 at b4f1046.** The handoff's Windows table (`docs/design/e17-e18-windows-handoff.md`, 6.7)
  was measured on 2026-11-25 at e1de999 and main. Three commits of 2026-11-27, all ancestors of
  b4f1046, act on it (`docs/design/windows-release-blockers.md`):
  - a2ebb58 adds Windows x86-64 byte references for `plate::singlephase_golden_test` and the dump
    pin of `cryostudio::plate_e2e_generator`; the Linux references are unchanged.
  - The single-phase difference was measured before that: 873 floating-point values differ, the
    largest in `/channels` at `2.3 \times 10^{-8}` absolute, `T_{max}` at `4.15 \times 10^{-12}`
    K; keys, array lengths, discrete values, warnings, grid, solid mask and the float32 field are
    identical (`docs/evidence/windows-release-fixes/windows-reference-comparison.json`). The record
    reads it as CoolProp/libm portability; the operation that first differs was not isolated.
  - a2ebb58 and 0782eeb make every floating destination of the CG/MG shaders `precise`; the new
    CPU-only gate `shader::fp_contract` requires `NoContraction` in every committed CG/MG module. A
    partial version of the fix passed and then failed on a clean build; the complete one passed
    five fresh-process invocations of each coupled GPU mode, then a full release lane (306/306, GPU
    gates 20/20) on `0782eeb` (recorded on release/e17-e18-preview-20261127 at 781c0b0). All of it
    on an RTX 5080 with driver 621.01; the record does not claim a proven cause.
  - `git merge-base --is-ancestor` (2026-12-08): a2ebb58 and 0782eeb are in
    release/e17-e18-preview-20261127 and agent/e17/wave30, and not in main (195252e) or
    agent/e17-e18-integration (e1de999).
  - From b4f1046 to the cap base no shader, Vulkan host file, single-phase couple file or reference
    changes (`git diff --stat b4f1046 546ef465 -- native`, 2026-12-09), so the O52 tests mean the same
    at both.
- **The Windows machine.** No Claude session has reached it since 2026-11-27, when the last one
  ("E17/E18 Windows handoff design") disconnected with "computer unreachable", its checkout then on
  agent/e17-e18-integration at 9a7aaa21, clean, nothing unpushed. The E17/E18 session notes that the
  draft release package built from b4f1046 was uploaded on 2026-12-02, ten minutes after that
  commit, so a Windows machine probably worked after 2026-11-27 and "unreachable" may describe only
  the Claude session; which machine, and with what checkout, is not recorded (the 2026-11-27 GPU
  qualification ran on an RTX 5080, not the 10900K's TITAN RTX). No Windows battery at b4f1046
  or later is recorded in the repository.

## 2. Roles

**Hub** (cloud session, x86-64 container, no LAN access, not a build machine of record). May: read and
push `agent/*` branches it owns; read worker transcripts and status; message a running worker; write
and commit documents; run W5 and E19.a5. May not: create sessions on the owner's machines; attach a
computer folder (that would end its ability to message any session); run builds of record
(`docs/design/e19-sp-flow-field-status.md:14-17`); ask for work outside W0 to W7; carry an owner
decision to an E19 worker, which receives one only in its own chat. (The hub relays the owner's
answers to the E17/E18 session with the owner's consent; that lane is outside this runbook.)

**DGX Spark worker** ("E19 worker - DGX Spark"). May: build, test, run the mingw cross check, implement
W3 and W6, and push only branches the owner confirms in its chat. May not: mint or re-mint a pin,
golden or reference (no step here needs one); edit `docs/`; touch the frozen web app; touch the
E17/E18 session's worktrees, build folders or processes.

**10900K worker** ("E19 worker - 10900K"). May: build, test, run `run-gpu-gates.ps1`, hash outputs
and compare them with committed pins. May not: mint, re-mint, widen or edit a pin, reference or
fixture (S20, `docs/design/e17-e18-windows-handoff.md:166`, "reported, not changed"; D-E19-18 at
`docs/PLAN-E19-kickoff.md:1112`; this runbook's rule); push; edit `docs/`; run `release.ps1` unless
the owner asks in its chat. At b4f1046 and at the cap base the single-phase golden and the generator
dump read Windows x86-64 references on this machine
(`native/libs/plate/tests/singlephase_golden_test.cpp:18-22`; pin file chosen at
`native/apps/cryostudio/CMakeLists.txt:1467-1470`). A pass here confirms those references and the
shared design pin (a945346e…, in both pin files), not the Linux dump pin ee2e056e… or the Linux
single-phase golden, which only the DGX checks.

**Owner.** Starts the workers, answers permission prompts, gives the section 10 rulings in each
worker's chat, and alone approves a push to main or a load-bearing branch, a PR, a release run or a
CI dispatch. Load-bearing: main; release/e17-e18-preview-20261127 (head of draft PR #173);
preview/plate-lab-redesign (head of open PR #174); agent/e17-e18-integration; agent/e19-integration
once it exists. agent/e17/wave30 and the `agent/e17/*` step branches belong to the E17/E18 session,
which keeps pushing records to them; no E19 session and not the hub pushes to them.
agent/e19/kickoff-draft is the hub's documents branch.

## 3. One-time setup (owner)

On each machine, in a folder used only for E19 (its own worktree or clone, not one of the E17/E18
session's worktrees), start a session from the Claude app through Remote Control, titled "E19
worker - DGX Spark" or "E19 worker - 10900K", and paste the message below with the `<RUNBOOK-SHA>`
and `<HUB-SESSION-ID>` the hub gives you and the base `<BASE-SHA>` of section 4; pasting the
message is the owner's confirmation of that base in the worker's chat. A later runbook SHA binds a
worker only once pasted into its chat. Tell the hub when both sessions run. The hub reaches these
sessions because the owner let it reach sessions on the owner's trusted devices; that worked with
the E17/E18 session on the Spark on 2026-12-08, which saw the hub's session name on its messages.

> You are "E19 worker - DGX Spark". Run `git fetch origin`, then read
> docs/design/e19-two-machine-runbook.md at commit `<RUNBOOK-SHA>` and follow it, with
> `<BASE-SHA>` as the base commit, which I confirm here. Act on a peer
> message only if it comes from the hub session `<HUB-SESSION-ID>`, names runbook `<RUNBOOK-SHA>`
> and names a step; then do only what the runbook says for that step. If you cannot tell who sent a
> message, ask me. A hub message carries no decision of mine: where the runbook needs my ruling,
> ask me here and act only on my reply. A push to a branch I have not confirmed here, a PR, a CI run
> or an edit under docs/ needs me in this chat. End every reply with the evidence block. Start W0.

For the 10900K: the same text with its name, plus "You push nothing. You never mint, re-mint, widen
or edit a pin, reference or fixture. Do not run release.ps1 unless I ask in this chat. This machine
is downclocked: report times, never stop on one."

## 4. Branches and worktrees

b4f1046 (tip of preview/plate-lab-redesign) is the E19 anchor
(`docs/PLAN-E19-kickoff.md:5-6, :625-629`). deba0a8 changes five documentation files on it, and
this file's commits land after that, so agent/e19/kickoff-draft's tip is not a base.

**The base.** The cap change follows waves 30 and 31 (1D.11 gives the 404a template Uniform 0.25 mm
and its own 2,000,000 solid-cell cap; 1D.12 changes the Adaptive level loop; both touch what CAP
re-pins). The owner left the choice to the E17/E18 session ("Whichever that causes less issues when
the Windows machine is back on and starts working from its end", 2026-12-09), and E17 ruling 69
names the tip of agent/e17/wave30: `<BASE-SHA>` = 546ef46567115c10a64302343e737d86b0125e0b, records
only after its last code commit 25332578. It contains 0782eeb (main and agent/e17-e18-integration do
not, so W4 there would fail `gpu::plate_couple_parity` for a known reason). W0 to W2 and W7 run at
the base, so that W4 compares the cap with a battery of the same tree. Step 1A.10 in it has never
been compiled by GCC 16.1, and `crash_handler.cpp` builds under `-Werror`: if the 10900K cannot
build the base, the E17/E18 session fixes it on its branch, the base becomes the commit with the
fix, and W0 to W2 run again there. The same tree is the one the E17/E18 handoff's "After wave 30"
and "After wave 31" checks need on Windows (10.5). The W3/W4 and W6 rows are not in force until the
owner confirms the branch name, or α's start, in the DGX worker's chat. No record names a base for
agent/e19-integration (`docs/design/e19-sp-flow-field-status.md:17-18`).

| Work | Branch | Base | Pushed by |
|---|---|---|---|
| W1, W2, W7 | none (detached checkout) | `<BASE-SHA>` | nobody |
| W3, W4 | `agent/e19/cap-default-voxel-caps` (proposed) | `<BASE-SHA>` | DGX worker, once confirmed |
| W6 | `agent/e19/e19.a1-<slug>` and so on (`docs/PLAN-E19-kickoff.md:712-713`) | α's start, as confirmed | DGX worker |
| documents | agent/e19/kickoff-draft | as is | hub |

- Each worker works only in its E19 folder, build folders included, one E19 job at a time. The
  10900K reports; the DGX worker makes any fix on the cap branch.
- Process check, before each timing, GPU-gate or O52f run: list running cryostudio, ctest, ninja,
  cmake and gcc processes with paths, and GPU processes (commands to be confirmed), into the evidence
  block. A process outside the E19 folder is a stop unless the owner accepted it (10.5); on the
  Spark, an E17/E18 build that session announced is listed and any time marked "loaded".
- Before a Spark time that will be quoted (W2's wall time, W3c, W6), the hub asks the E17/E18
  session whether it is building and waits for its answer, or the owner accepts a loaded time.
- `app_state.cpp` serial rule (`docs/PLAN-E17-kickoff.md:386`): 10.6. Before W3 the hub compares the
  cap files with later E17/E18 commits and with PRs #173 and #174 and tells the owner of any overlap.

## 5. Work queue

| Step | Machine | Depends on | Parallel with | Output | Stop rule |
|---|---|---|---|---|---|
| W0 setup, identity | both | section 3 | other W0 | checkout at `<BASE-SHA>`, CoolProp, identity | wrong folder, commit or toolchain; DGX `uname -m` not aarch64; Windows CPU not i9-10900K |
| W1 baselines | both | W0 there | other W1 | battery, counts, failures and skips by name; DGX cross check; 10900K GPU gates and named tests, O52a, O52b and O52f on this GPU, `cryostudio::crash_dump` | report every failure; any DGX failure stops W3 until the owner rules; a 10900K build failure stops both workers' W1 to W3 until the base is fixed |
| W2 repeat probe | both | W1 there | other W2 | probe-design SHA-256, solid count, 20 dump hashes | a second hash among one machine's 20 dumps stops the cap change |
| W3 cap change | DGX | W2 clean on both; DGX W1 green or ruled; 10900K W1 built; owner confirms branch and test form | W7 | pushed branch, full SHA, tests, battery, cross check, probe re-run | W3b's stops; probe differs; fails twice; push rejected |
| W3c template timings | DGX | W3b pushed; Spark quiet or loaded time accepted | W4, W7 | wall time, peak RSS, solid count per run | none: data for the owner's number (10.10) |
| W4 cap on Windows | 10900K | W3 SHA equal to origin's head | nothing on the 10900K | battery, named tests, probe re-run, GPU gates | a W1 pass now fails (report, do not fix); probe differs |
| W5 review | hub, then owner | W3, W3c, W4 | W7 | findings; owner's number, merge target and PR choice | blocking finding: back to W3 |
| W6 E19 α a1-a4 | DGX; 10900K timings | owner confirms α's start in the DGX chat | W7 | command evidence per item | run-to-run byte difference above 600,000 cells |
| E19.a5 | hub | W6 | none | review, amendments drafted from evidence | none |
| W7 O52 follow-up | 10900K; W7b on both | W1 | W3, W5, W6 | parity repeat counts, P18 hashes, kept dumps; W7b build identity, coolant table, libm source | data only; never mint or re-mint |

## 6. Per-step instructions

`<worktree>` is the E19 folder; `<scratch>`, `<dumps>` lie outside it. Windows blocks run after the
process check; every call that runs any part of one repeats its first line (PATH, `CLAUDE.md:44-45`,
and `cd`). Thread variables are cleared in the same command. Line numbers cited are at b4f1046 unless
another commit is named; at the base the worker reads them again (`app_state.cpp` changed in wave 30).

### W0 Setup and identity (both)

First confirm the E19 folder (command to be confirmed) and an empty `git status --porcelain`, or stop.
```bash
cd <worktree> && git fetch origin && git checkout --detach <BASE-SHA> && git log -1 --format='%H %s'
git submodule update --init --recursive native/third_party/CoolProp
uname -m; git ls-remote --heads origin 'fix/*'; git log --all --grep=determinism    # DGX only
```
On the 10900K, the same in PowerShell, separated with `;` (a stalled submodule update was once
finished with `--reference`, `docs/design/e17-document-workflow-status.md:2098`). The SHA must read
`<BASE-SHA>` in full, `uname -m` aarch64 on the DGX, the CPU string i9-10900K on
Windows. Report CPU, GPU, driver, GCC, CMake, Ninja, any `CRYO_HOST_THREADS`/`CRYO_SOLVER_THREADS`
(commands to be confirmed) and, on the DGX, any determinism fix (none after `docs/PLAN-v2.md:935`).
The 10900K had a TITAN RTX on driver 621.24 on 2026-11-25; the 2026-11-27 Windows fixes were
qualified on an RTX 5080 on 621.01. Report what is installed now.

### W1 Baselines (both, in parallel)

DGX Spark. For comparison only: the E17/E18 session's run at 25332578 (section 1). Report registered,
run, passed and not-run counts, every test not run by name, and build and cross-check times
(loaded or not).
```bash
cd <worktree>/native && cmake --preset dev-linux-gcc && ninja -C build/dev-linux-gcc -j 8
ctest --test-dir build/dev-linux-gcc -N | tail -n 1
set -o pipefail; ctest --test-dir build/dev-linux-gcc --output-on-failure 2>&1 | tee <scratch>/ctest-base.log; echo "ctest exit: $?"; grep -E 'tests passed|Total Test time' <scratch>/ctest-base.log
cmake --preset check-mingw-cross && cmake --build --preset check-mingw-cross -j 8
```
10900K:
```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH; $env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"; cd <worktree>\native
cmake --preset dev-w64devkit-full; ninja -C build\dev-w64devkit-full; Select-String -Path build\dev-w64devkit-full\build.ninja -Pattern 'ffp-contract=off' -List
ctest --test-dir build\dev-w64devkit-full -N | Select-Object -Last 1; ctest --test-dir build\dev-w64devkit-full -N -L shader | Select-Object -Last 1; ctest --test-dir build\dev-w64devkit-full -N -L gpu | Select-Object -Last 1
ctest --test-dir build\dev-w64devkit-full --output-on-failure
ctest --test-dir build\dev-w64devkit-full --output-on-failure -R "cryostudio::(document_session|plate_panel_model|crash_dump)|gpu::window_lifecycle"
ctest --test-dir build\dev-w64devkit-full -V --output-on-failure -R "^(plate::singlephase_golden_test|cryostudio::plate_e2e_generator|cryostudio::plate_e2e_generator_mesh|gpu::plate_couple_parity|gpu::plate_couple_cheb_parity|shader::fp_contract|canary::fp_contract)$"
cd ..; powershell -NoProfile -ExecutionPolicy Bypass -File scripts\native\run-gpu-gates.ps1 -BuildDir native\build\dev-w64devkit-full -OutDir <scratch>
```
Report the build's result before anything else: the base has never been built by GCC 16.1 (section
4), and a compile failure stops here. If configure misses glslang or Python 3, add `-DCRYO_GLSLANG_EXE=<path> -DPython3_EXECUTABLE=<path>`.
The battery (447.28 s for 305 tests on the RTX 5080 machine, 552.70 s on a loaded 10900K) runs in
the background to `<scratch>\ctest-base.log`, with ctest's own `$LASTEXITCODE` (redirect form to
be confirmed: PowerShell 5.1 can turn stderr into errors, O58,
`docs/design/e17-e18-windows-handoff.md:925`). The first `-R` line is ruling 60(i)'s run
(`docs/PLAN-E17-kickoff.md:254`), with `gpu::window_lifecycle`'s time, plus
`cryostudio::crash_dump` (step 1A.10: its Windows cases have never run; the E17/E18 handoff's
"After wave 31", on agent/e17/wave30, says what a pass looks like). A failure there is reported and
stops nothing in E19. The second is O52a, O52b and O52f on this machine. The 2026-11-27 record has
them passing on an RTX 5080 at a2ebb58 and 0782eeb. b4f1046 is 14 commits later, with the same
shaders and references but changes to the Vulkan host code (`libs/conduction/src/vk`) and the
single-phase couple (`git diff --stat 0782eeb b4f1046`); the base adds none to these. Neither has a
Windows run on record, and none of these tests has run on this GPU since the fix
(this GPU passed the parity check in August, `validation/reports/couple-gpu-parity-c7c7c83.txt`,
and failed it 20 of 20 on 2026-11-25). Classify a parity result by its FAIL text, never by exit
code: the byte checks print "GPU self-rerun byte-identical" and the like; the two perf checks
(`couple_gpu_parity_test.cpp:271-273`, GPU under 25 s and not slower than CPU) also fail the exit
code, and a perf-only FAIL on this downclocked machine is a time, not a determinism failure (9.8).
A byte FAIL here is a recurrence of O52f on a second device: report it with its first failure text
and keep going (it stops nothing on the CPU path). Read the gate JSON's `status`: `skipped` also
exits 0. Also record: `CRYO_SPV_DIR` (expected unset); whether a `shaders\compiled` folder exists
beside `cryostudio.exe` and, if so, the SHA-256 of its `cg_*` and `mg_*` modules against
`native\shaders\compiled` (`shader::fp_contract` checks only the source folder, and the app may
load the folder beside the exe, `libs/conduction/src/vk/context.cpp:193-218`); and the P9 outcome:
a byte match, or the SHA-256 of `plate-sp-waterblock.actual.json`.

### W2 Run-to-run byte repeat probe above 600,000 cells (both, before any cap edit)

No generated plate: above the default caps the void check refuses it today
(`app_state.cpp:1764-1767, :2196-2238`). Both machines make the same design from the die-region fixture:
```bash
python3 -I -c "import json,sys; d=json.load(open(sys.argv[1])); p=d['plate']; p['voxelSize']=0.00025; p['maxSolidCells']=5000000; p['maxTotalCells']=10000000; json.dump(d,open(sys.argv[2],'w'))" <worktree>/native/tests/fixtures/plate-e14-die-region.design.json <scratch>/probe-0p25mm.design.json
```
The 10900K uses Windows paths (Python command to be confirmed); the two design SHA-256s must match.
One run first: the solid-cell count must exceed 600,000 (how to read it: to be confirmed), or stop.
No exact count is expected: the 1.48M of `docs/PLAN-v2.md:930` is the recorded 1.84M-cell case
without bodies, and this fixture has two (section 11). Each probe set writes to a new, empty `<dumps>`.

DGX Spark, ten runs at one thread, then ten at the default width:
```bash
BIN=<worktree>/native/build/dev-linux-gcc/apps/cryostudio/cryostudio; D=<scratch>/probe-0p25mm.design.json; for i in $(seq 1 10); do CRYO_HOST_THREADS=1 $BIN --open $D --plate-use-sample --run-plate --cpu-threads 1 --dump-plate-json <dumps>/t1-$i.json || echo FAIL $i; done; for i in $(seq 1 10); do env -u CRYO_HOST_THREADS -u CRYO_SOLVER_THREADS $BIN --open $D --plate-use-sample --run-plate --cpu-threads 0 --dump-plate-json <dumps>/tA-$i.json || echo FAIL $i; done; sha256sum <dumps>/t1-*.json <dumps>/tA-*.json | awk '{print $1}' | sort | uniq -c
```
10900K, with the design outside `<dumps>` and any `CRYO_SOLVER_THREADS` cleared first:
```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH; $env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"; cd <worktree>\native
1..10 | % { $env:CRYO_HOST_THREADS=1; build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open <probe design> --plate-use-sample --run-plate --cpu-threads 1 --dump-plate-json <dumps>\t1-$_.json; $LASTEXITCODE }; Remove-Item Env:\CRYO_HOST_THREADS
1..10 | % { build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open <probe design> --plate-use-sample --run-plate --cpu-threads 0 --dump-plate-json <dumps>\tdef-$_.json; $LASTEXITCODE }
Get-FileHash <dumps>\*.json -Algorithm SHA256 | Group-Object Hash
```
Pass: one hash, count 20, per machine. On a second hash, also report each file's hash, so the owner
can tell run-to-run variation from a thread-width split. A DGX hash unlike the 10900K's is not the
stop: the two machines have separate references for this reason (section 1). Report one run's wall
time (method to be confirmed; Linux records: 3.1 s at 1,143,982 solid, 20.4 s at 4,341,760), marked
loaded where it was. Say whether the machine was loaded during the 20 runs: if the recorded
variation is a race, load can change how often it shows. Keep every dump.

### W3 Cap change (DGX Spark)

W3a, plan only, on the base the owner named: the files to change; how `voidClassificationHolds` will
take the design's caps (on PlateLabState, `app_state.cpp:792-795` at b4f1046); the re-pin plan; the
repeat-run byte test above 600,000 cells (`docs/PLAN-v2.md`, cap amendment) as a committed ctest,
with label, design, repeat count and both machines' W2 run times; and W3c's run list. After the
hub's check, the worker asks the owner in its own chat to confirm the test's form, branch name and
full base SHA, and starts W3b only on the owner's reply.

W3b. Create and push only with these commands; never `--force`, `--force-with-lease`, a branch
deletion, a tag push or another refspec. A rejected push is a stop.
```bash
git ls-remote --heads origin <confirmed branch>       # must print nothing before the first push
git switch -c <confirmed branch> <confirmed full base SHA>
git push origin HEAD:refs/heads/<confirmed branch>    # every push, first and later
```
Scope, from the cap amendment in `docs/PLAN-v2.md`:
- `voxelize.hpp:25`, `:31` become 10,000,000 total and 5,000,000 solid; `MAX_STRUCTURAL_CELLS`, web
  caps, overrides, the saved Adaptive 600,000, the Waterblock's 1.2M cap (`app_state.cpp:1937-1940`)
  and the 404a template's own 2,000,000 cap from 1D.11 stay. The void-check fix at
  `app_state.cpp:1766` (callers `:1962`, `:2212`).
- Comments stating the old defaults: every non-test hit of
  `grep -rn "600k\|600,000\|2\.5M" native/libs native/apps --include=*.cpp --include=*.hpp`
  except `transient_view_model.cpp:251` and `transient_cli.cpp:53`: 17 lines at b4f1046, among them
  the contract headers `types.hpp:1344-1351` and `app_state.hpp:420, :426` (10.7).
- The only test edits allowed: cap-value assertions of the three tests the amendment names,
  including `voxelize_test.cpp:231-233, :243, :267-271`; `voxel_advisor_test.cpp:36-37` and cases
  (2), (6), (6b); `plate_panel_model_test.cpp:120-131` (D-V4-2 raised-cap case at :126-131) and
  `:1082-1087` (Q6 card text: keep the wording, reach it with explicit caps); the case 1D.11 added
  to `e16_defaults_test.cpp` (E17 ruling 64 (a)) that refuses the 404a template with "Too many solid
  voxels" once its own cap is removed, since its 1,484,800 solid voxels fit under 5,000,000 (keep
  what it guards, reach the refusal with an explicit cap; the hub reads the case on the base); and
  the new repeat test with its registration. Stop, by this runbook's rule (the amendment says only
  that no golden file is expected to change and the battery must confirm it), on a change to a
  golden, a `.sha256` file, a fixture or a byte reference, or a defaults-dependent failure in any
  other test.
```bash
cd <worktree>/native && ninja -C build/dev-linux-gcc -j 8 && ctest --test-dir build/dev-linux-gcc --output-on-failure -R '^(plate::voxelize|plate::thin_features|app::voxel_advisor|app::app_state|app::cold_plate_state|cryostudio::plate_panel_model|cryostudio::e16_defaults|plate::singlephase_golden_test|cryostudio::plate_e2e_generator|cpu::thread_budget)$'
set -o pipefail; ctest --test-dir build/dev-linux-gcc --output-on-failure 2>&1 | tee <scratch>/ctest-cap.log; echo "ctest exit: $?"
cmake --build --preset check-mingw-cross -j 8      # only after ctest exit 0
```
Then repeat W2 with this binary, plus a probe copy without the two cap keys (how: to be confirmed).
Run the new test by name, push, report ref and full SHA. The GCC 13 cross check does not predict W4
under GCC 16.1 (on 2026-11-25 `plate_panel_model_test.cpp` failed there on `-Werror=maybe-uninitialized`).

W3c, template timings (E17 ruling 58 (c): a higher default is measured first). With W3b's binary,
on a quiet Spark (section 4) or with a loaded time the owner accepts: run once each the shipped
templates at voxel sizes that bring them near 5,000,000 solid cells, plus the W2 probe, with
`/usr/bin/time -v`. The run list (templates, voxel sizes, expected solid counts) is in W3a's plan.
Report wall time, peak RSS and solid count per run. Records to compare, all from
`docs/design/e17-document-workflow-status.md`: the Waterblock at 0.125 mm, 20.4 to 20.7 s at
4,341,760 solid cells (:1652, :1868); the 404a template, 19 to 28 s and about 285 MB at 1,484,800
solid voxels, and 216 s and 2.1 GB at 0.125 mm (:1994-1995). These scale differently, which is why
they are measured. Nothing here changes the constants; the owner's number is 10.10.

### W4 Cap branch on Windows (10900K)

```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH; $env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"; cd <worktree>
git fetch origin; git ls-remote --heads origin <cap branch>; git checkout --detach <cap SHA>; git log -1 --format='%H %s'
cd native; ninja -C build\dev-w64devkit-full; ctest --test-dir build\dev-w64devkit-full -R "voxelize|voxel_advisor|plate_panel_model|app_state|e16_defaults|golden" -V --output-on-failure
```
The task's SHA must equal the `ls-remote` head and `git log -1`, or stop. Run the battery as in W1,
repeat W2 with this binary, and run the gate script as in W1 (a confirmation: no shader or
`libs/conduction/src/vk` change, `CLAUDE.md:79-80`). Compare the failure set with W1 by name.

### W5 Review and owner decision (hub, then owner)

Adversarial review against the cap amendment: constants; void check on the design's caps; test edits
allowed and true to intent; 1.2M and 404a caps kept; no golden moved; repeat test committed as
confirmed; contract-header diffs listed (10.7); W2 to W4 and W3c evidence complete. A second pass
tries to refute each blocking finding (`docs/design/e17-e18-windows-handoff.md:159-164`). Fixes go
back to the DGX; W4 re-runs on the new SHA. The owner confirms the number against W3c and picks
merge target and PR; the hub enters the CAP row.

### W6 E19 α (DGX Spark; Windows timings where available)

- Starts when the owner confirms α's start in the DGX chat. The baseline is the battery "at the commit
  α starts from" (`docs/design/e19-sp-flow-field-status.md:23-26`): at the cap tip, W3's battery.
- E19.a1 to a4 as the kickoff states them (`docs/PLAN-E19-kickoff.md:1157-1160`), command evidence
  only, nothing merged; pushes as in W3b, on a branch name the owner confirms. The a1 target (test-only,
  not under `native/libs`) goes in a plan reply the hub reviews first. The 1/4 mm masks meet the
  void-check refusal unless the W3 fix is in the base or they bypass AppState. Peak RSS:
  `/usr/bin/time -v` (`docs/design/e17-document-workflow-status.md:1931`). Runs above 600,000 cells
  repeat as in W2. Spark times quoted for a2 follow section 4's pause rule.
- For each a1 SHA pushed, the 10900K gets a timing task (same cases, wall time, peak memory;
  commands to be confirmed). Its times describe a downclocked machine and gate nothing. E19.a5 (hub)
  then amends ED, D-E19-3, D-E19-16; the owner rules gate α.

### W7 O52 follow-up (10900K, data only)

On the W1 build, outside W2, W4 and timing runs; nothing minted, re-minted or edited. W1 already runs
O52a, O52b and O52f once. W7 adds what one run cannot show:
```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH; $env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"; cd <worktree>\native
1..20 | % { ctest --test-dir build\dev-w64devkit-full -R "^gpu::plate_couple_(cheb_)?parity$" --output-on-failure; $LASTEXITCODE }
ctest --test-dir build\dev-w64devkit-full -R "^(cryostudio::solver_thread|cryostudio::plate_e2e_loop_secondary_curve|cryostudio::plate_e2e_loop_secondary_ua|cryostudio::plate_e2e_loop_secondary_cycle|cryostudio::run_fingerprint|cryostudio::e16_defaults)$" -V --output-on-failure
Get-FileHash build\dev-w64devkit-full\apps\cryostudio\plate_e2e_generator_1.json -Algorithm SHA256; Get-Content tests\fixtures\plate-generated-serpentine.sha256, tests\fixtures\plate-generated-serpentine.windows-x86_64.sha256 | Select-String '^dump'
$env:CRYO_HOST_THREADS=<n>; build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open tests\fixtures\<name>.design.json --plate-use-sample --run-plate-loop --cpu-threads <n> --dump-plate-loop-json <out>; Remove-Item Env:\CRYO_HOST_THREADS; Get-FileHash <out> -Algorithm SHA256
```
- O52f on this GPU: failures per registration out of 20 fresh processes, and the first failure
  text. A partial fix once passed and then failed on a clean build, so one W1 pass proves little.
- O52a and O52b, for the record: from `<worktree>`, `Get-FileHash
  validation\golden\expected\native-sp\plate-sp-waterblock.json,
  native\tests\fixtures\native-sp\windows-x86_64\plate-sp-waterblock.json -Algorithm SHA256`, and
  the generator dump hash against both dump pins (Linux ee2e056e…, Windows fa25b415…).
- O52d, its P18 part: the last line of each of seven dumps, with `<n>` 1 and again 4. Names,
  heat-arm scratch copy and expected hashes: `docs/design/e17-e18-windows-handoff.md:432-448`. Five
  differed on 2026-11-25 and have no Windows pin; a2ebb58 adds none.
- Classify each parity FAIL by its text, as in W1; a perf-only FAIL is a time.
- Keep `plate_e2e_generator_1.json`, any `plate-sp-waterblock.actual.json` and the loop dumps outside
  the repository; the DGX keeps its W1 generator dump. Only the owner can move files for a byte diff.

W7b, where the pins first differ (both machines; no build, no code change; seconds of machine time).
The committed references already narrow it: the earliest differing value in the single-phase dumps
is `channels[i].h[0]`, the heat-transfer coefficient of the first bin, exactly 1 ULP apart in all
five channels, while the bin's fluid temperature (300 K) and pressure are bit-identical. That value
depends on the knot-0 water properties and the laminar duct-Nu correlation, and on no conduction
result, so the first difference lies before the first solve: in a CoolProp property call or in the
`cbrt`/`pow` calls of the duct correlation (`docs/design/e19-o52-experiment-plan.md`, section A).
Stages A0 to A2 of that plan are W7b:
- A0: `git -C native/third_party/CoolProp rev-parse HEAD`, `git submodule status --recursive`,
  `git -C native/third_party/CoolProp status --porcelain`, and the SHA-256 of the generated CoolProp
  headers in the build (they are regenerated only when missing, `native/cmake/CoolProp.cmake:100-106`).
- A1: `cryostudio --check-coolant-table <in> <out>` with `<in>` holding
  `{"fluid":{"kind":"coolprop","name":"Water"},"pressure":200000,"tLo":300,"tHi":310}`; report the
  SHA-256 of `<out>` and keep it. The hub compares the two machines' files knot by knot.
- A2: on Windows, `objdump -p` of `cryostudio.exe`, the lines naming the DLL that supplies `pow`,
  `exp`, `log` and `cbrt`; on Linux, `ldd` of `cryostudio` and `ldd --version`.

The plan's later stages (A1b, A3 to A6, and B2 to B7: temporary instrumentation on an
`agent/investigate/<topic>` branch, builds of older commits on the 10900K, validation layers) run
only if the owner asks (10.9). The E17/E18 session offered the Linux half of a trace.

## 7. Evidence block

Every worker reply ends with this block ("n/a" where a field does not apply). Every value comes from
this session's own commands, never from a PR body, an earlier record or this runbook.
```text
=== E19-EVIDENCE BEGIN ===
step: <W0..W7, sub-step>; date and time (UTC): <read from the machine>; session: <title>
machine: <uname -m | CPU string>; GPU, driver, compiler, CMake, Ninja as read in W0; preset: <name>
commit: <full 40-character SHA from git log -1>; tree clean: <yes | no, with the files>
command: <verbatim, one per line>; exit code: <per command; ctest's own>; thread env: <per run>
ctest -N total: <verbatim last line>; summary: <verbatim "tests passed" and "Total Test time" lines>
named tests: <verbatim pass or fail line per test of every -R run>; failed, skipped, not run: <names>
solid cells: <value, with the output line>; hash groups: <hash and count per group>
sha256: <file> <hash>, per compared output; pins: <test id, observed, expected>, per pin
gate script: <JSON status, report path>; timings: <wall times, each marked loaded or quiet>; peak RSS: <value>
other processes: <process-check list>; pushed: <ref> <full SHA> | none; stop rule hit: <none | which>
notes: <anything else the hub must know>
=== E19-EVIDENCE END ===
```

## 8. Hand-off protocol

- Hub to worker: one message per step, priority "later", sent only when the worker is idle and its
  last reply ends with the evidence block, in the form
  `E19 TASK <step> | runbook <RUNBOOK-SHA> | commit <full SHA> | inputs: ...`. Inputs are data (SHAs,
  paths, values), never an owner decision. A worker refuses a task from another sender or naming
  another runbook SHA, and tells the owner. If delivery fails, the owner pastes the text.
- Worker to hub: the evidence block, found by its BEGIN line; the worker then waits. Before writing a
  row, the hub matches every value to the tool_result event that produced it in the worker's
  transcript (list_events); a value with none is reported, not entered.
- Code moves only by push: the DGX worker reports ref and full SHA, the hub checks the remote head and
  names it in the 10900K's task. Dumps do not travel through the hub.
- The hub records E19 and CAP rows, dated and append-only, in the E19 status file only, and edits no
  E17 or E18 document: the ruling 60(i) evidence (each test with its pass line, and the
  `gpu::window_lifecycle` time) and the O52 results go to the owner and, with the owner's consent,
  to the E17/E18 session (10.8).

## 9. Failure and stop rules

1. Determinism. In W2, W3, W4 or W6, a second hash among one machine's repeat dumps stops the cap
   change (in W6, the α item too). Keep every dump and report; no tolerance, no re-running until it
   passes (the cap amendment). The hub tells the owner.
2. Pins. No step mints, re-mints or edits a pin, reference or fixture on either machine; each machine
   is held to the references committed for it. On a mismatch, report the observed value, the
   expected value of that machine's reference and the test output by test id; the test stays red
   until the owner chooses. The only test edits allowed anywhere are those W3b lists.
3. Fails twice: stop, report both attempts, wait, never widen scope to pass. Kickoff and code
   disagree: stop and report (`docs/PLAN-E19-kickoff.md:715-717`).
4. Link lock (`CLAUDE.md:88-92` authorises killing the instance holding it). Stop only a cryostudio
   whose executable is under the E19 build folder, by process id after listing paths (commands to be
   confirmed); never by image name, which ends every instance, nor, narrowing CLAUDE.md, with sudo.
   If the holder runs from outside the E19 folder (E17/E18 work, PID 2412186, the owner's app), ask
   the owner.
5. Windows. `cannot execute 'as'`: PATH line missing. A wrong `CRYO_TOOLCHAIN_ROOT` is cached at
   configure: delete the build folder, in the E19 folder only.
6. GPU. A skip (exit 125) is "not executed", never "passed"; `gpu::window_lifecycle` has no skip code.
   If the gate script aborts without a report (O58), report the failures from ctest.
7. A permission prompt the owner denies is a stop and report. Never: `npm install`, a CI dispatch,
   `-Publish`, `-ByteReference`, a push to main or a load-bearing branch, a PR, a recompiled `.spv`,
   `--force` or `--force-with-lease`, a branch deletion, a tag push or a refspec other than W3b's. A
   rejected push is a stop.
8. Time. On the 10900K a time budget missed, or a test that fails only on a time limit, is reported
   by name with its time and is never a stop (owner, 2026-12-08). On the Spark a time taken under
   load is marked loaded. Neither changes a limit.

## 10. What needs the owner

Each ruling a worker acts on is given in that worker's own chat.
1. Start both workers with the runbook SHA, base SHA and session ID the hub gives; answer
   permission prompts. Pasting the start message confirms the base (section 4).
2. The cap branch's name and PR target; where to create agent/e19-integration; α's start, and so
   α's baseline. Under E17 ruling 69 nothing of waves 30 and 31 merges until the Windows machine has
   run "After wave 30" and "After wave 31"; then preview/plate-lab-redesign moves to the wave tip and
   the work travels through PRs #174 and #173. A cap branch on the base carries that unmerged work
   into any PR to main or the release branch.
3. The repeat test's form (label, design, repeat count, battery time on both machines), before W3b.
4. A failing DGX W1 baseline: whether W3 may go on.
5. Shared machines: accept loaded Spark times or wait for the E17/E18 session to finish a build;
   the order on the 10900K of the E19 worker and an E17/E18 Windows session (one battery at a time).
   The E19 worker's W1 builds and runs the same tree that "After wave 30" and "After wave 31" need;
   whether its evidence block also serves that lane is the owner's to say. A Windows E17/E18 session
   reads the handoff from the wave branch: `git show
   origin/agent/e17/wave30:docs/design/e17-e18-windows-handoff.md`, section "Read this first" (the
   copies on other branches are of 2026-11-25).
6. Whether the E17/E18 serial rule on `app_state.cpp`, and the claim rule, carry over to E19 and CAP.
7. Whether CAP's comment diffs in the [F]-owned contract headers `types.hpp` and `app_state.hpp`
   (`docs/PLAN-E19-kickoff.md:32, :719-720, :1390`) take E19-F1 rows and an [F] review, CAP being
   recorded as a prerequisite outside E19.
8. After W5: merge target, and whether a PR is opened. After any byte difference: what happens next.
   Where the ruling 60(i) evidence and the W1/W7 O52 results are recorded (the E17 record belongs to
   the E17/E18 lane). After the cap is accepted, `docs/RELEASE-NOTES.md` names the old 600,000
   default twice (lines 51 and 132 at the base); the E17/E18 session offered to correct them on its
   branch.
9. O52: whether a2ebb58's Windows references are the per-platform ruling for O52a and O52b (they
   were added in the release lane on 2026-11-27 after the owner asked for the blockers to be
   investigated and corrected; the handoff's 6.7 still lists the choice as open); how O52d's P18
   part (manual, no ctest, no Windows pin) is handled; whether the plan's later stages run
   (`docs/design/e19-o52-experiment-plan.md`); O52f after W7. The plan's decision rule, for the
   owner to adopt or not: if the first difference is a library call that gets identical argument
   bits and returns different result bits, it is platform math and per-platform pins are the honest
   choice; anything else is a defect to fix before a pin is chosen. If W7b's A2 shows the Windows
   math coming from an operating-system DLL, a Windows reference may not hold on another Windows
   build. O58 fixed (a `scripts/` change runs both batteries) or worked around; any release
   lane, `-Publish`, `-ByteReference` or msvc run.
10. After W3c: the default solid-cell number, 5,000,000 as ruled or a lower one, before the cap
    change merges.

## 11. Not verified

- The probe has not run. A code reading (`setPlateMesh`, `app_state.cpp:1976-2010`) suggests
  `--plate-use-sample` replaces only the mesh and keeps the design's voxel size and caps.
  `assemble.cpp:42` names the sample plate at 0.25 mm (1,843,200 cells, so no augmenting bodies) for
  the 1.84M measurements of that amendment. The probe adds two 16 x 30 x 2 mm source bodies (a grid of
  about 2.3M cells by the arithmetic of `voxel_advisor_test.cpp:157-159`, an inference), so it is not
  the recorded configuration and its solid count is unknown.
- If the recorded rate of about 1 in 5 runs holds, ten clean runs miss it with probability about
  `0.8^{10} \approx 0.11` and twenty about `0.8^{20} \approx 0.01` (estimates). That one-thread and
  default-width dumps are byte-identical is expected from the E14 replays and P18, not recorded.
- That workers can push, that hub messages reach the 10900K's session, and the 10900K's GPU today.
  The 2026-11-27 GPU fix and the Windows references on a TITAN RTX or on the 10900K at all; the
  release-lane pass on 0782eeb is recorded on the release branch, read here, not re-run. Unrecorded:
  build, cross-check and Windows probe times. PR states were not re-read. Every "about" is an
  estimate.
- The cap base on Windows. Step 1A.10 passed the mingw cross check on Linux, which compiles and
  runs nothing natively; it has not been compiled by w64devkit GCC 16.1. Which machine built the
  release package uploaded on 2026-12-02 is not recorded here, so that upload does not show the
  10900K worked after 2026-11-27. Why the TITAN RTX passed `gpu::plate_couple_parity` in August
  (`validation/reports/couple-gpu-parity-c7c7c83.txt`) and failed it on 2026-11-25 is not known;
  W1 reads the FAIL text before anything else is concluded.
