# Experiment plan: Windows pin difference and `gpu::plate_couple_parity`

Status: a proposal of 2026-12-08, written by a read-only investigation run from the E19 hub session
and adversarially checked; it rules on nothing and nothing in it has run. `RB` line numbers refer to
`docs/design/e19-two-machine-runbook.md` at commit 64f162e9; the runbook's W7b runs stages A0 to A2,
and every later stage (A1b, A3 to A6, B2 to B7) runs only if the owner asks (runbook 10.9). One item
of "Still unknown" is answered by a record this investigation did not read: the clean release-lane
rerun on `0782eeb` passed 306/306 with GPU gates 20/20 on the RTX 5080, recorded in
`docs/design/windows-release-blockers.md` on release/e17-e18-preview-20261127 (781c0b07).

Labels: [READ] seen in code or records; [INFERRED] reasoning; [UNKNOWN] not established. Path keys: `SP` = `native/libs/plate/src/channels/singlePhase`,
`VK` = `native/libs/conduction/src/vk`, `GT` = `native/libs/plate/tests/singlephase_golden_test.cpp`, `PT` = `native/libs/plate/tests/couple_gpu_parity_test.cpp`,
`RB` = `docs/design/e19-two-machine-runbook.md`, `WRB` = `docs/design/windows-release-blockers.md`, `E17` = `docs/design/e17-document-workflow-status.md`.
A bare file:line cite is [READ] unless marked otherwise. Hypothesis ids are the adversarially checked ones: Hn is the pins set in A, the GPU set in B.

## 0. Rules for both workers

- Machines [READ, RB:5-8, E17:2153]: DGX Spark (Linux aarch64, `dev-linux-gcc`, build machine of record) and i9-10900K (Windows 10, w64devkit GCC 16.1,
  `dev-w64devkit-full`, TITAN RTX; driver 621.24 on 2026-11-25, today's driver [UNKNOWN]). Read and record GPU, driver and compiler first, as in RB W0.
- Timing is not a pass criterion anywhere. The 10900K is downclocked after overheating; a missed time or a perf-only FAIL is reported by name with its
  time and is never a stop [READ, RB:20-21, :410-412]. Clock speed does not change IEEE results, so it is not a candidate cause of either difference [INFERRED].
- No golden, pin or reference is minted or re-minted, and no tolerance is widened [READ, RB:391-394]. Never pass `--gen` to the P9 test: it writes a
  missing reference (GT:192-208) [READ]. No `.spv` is recompiled (RB:406-409) [READ].
- Temporary instrumentation lives only on `agent/investigate/<topic>` (topics `pin-trace`, `gpu-repeat`). It is never merged and never opened as a PR.
  The DGX worker creates it and pushes it only after the owner confirms the name and full base SHA in that worker's chat, using W3b's commands
  (RB:59, :247-252). The 10900K may not push (RB:64-66) and checks out the same SHA detached. Both report `git rev-parse HEAD`, and the two must be equal [READ].
- Base: a full SHA that contains a2ebb58 and 0782eeb, e.g. b4f1046 (RB:28-46) [READ]. This read-only clone is at 64f162e9, docs-only above b4f1046 (git log) [READ].
- Before each GPU run, do the process check (RB:127-130). Keep artefacts outside the repository except as stated below. End every reply with the evidence
  block (RB:349-367). Report every result as an exact number or SHA-256, with the command that produced it, verbatim [READ].

## A. The pin difference (P9 first; P14 and P18 after)

Known: no record isolates the operation (WRB:21-22; `docs/evidence/windows-regression-20261127/README.md`:17-18). The earliest differing dumped value is
`channels[i].h[0]`: `0x1.2fbbcd4952d62p+11` (Linux) and `0x1.2fbbcd4952d61p+11` (Windows), 1 ULP in all 5 channels, recomputed from the files GT:186-190 selects. h[0] reads knot-0 mu, k and cp and the duct Nu, and no conduction result
(SP/hField.cpp:16-21, :72-81; SP/couple.cpp:551). So the first divergence is upstream of the first solve [INFERRED].

Artefact format, every stage, both machines: the program writes the file itself, opened in binary mode, one value per line as its 64-bit pattern in
`%016llx` (the form `knotHashFnv1a64` uses, `native/apps/cryostudio/coolant_table_cli.cpp`:116, :120). Never use `%a`, decimal printf or PowerShell
redirection, because the CRTs and the console encoding can differ [INFERRED]. Hash with `sha256sum` / `Get-FileHash -Algorithm SHA256` in the stage order
below; the first differing stage sets the classification, but A1 and A3 both run (pins H1 and H2 are not exclusive). Build both machines at code SHA C1.
The DGX commits its artefacts under `investigate/` in a child commit C2 that touches nothing else; the 10900K fetches C2 without rebuilding and reports
the first differing line and both values. Before any tracing, record each machine's uninstrumented P9 outcome: `byte-match`, or the SHA-256 of
`plate-sp-waterblock.actual.json` (GT:219-227). The 10900K's byte identity with its reference has never been recorded (E17:2113 holds six values).

1. **A0 build identity (no build):** run `git -C native/third_party/CoolProp rev-parse HEAD`, `git submodule status --recursive` and `git status --porcelain`,
   and take the SHA-256 of `include/all_fluids_JSON.h`, `gitrevision.h` and the other generated CoolProp headers. These are regenerated only when missing
   (`native/cmake/CoolProp.cmake`:100-106). Equal CoolProp HEAD and gitlink are required; a header-hash mismatch is only a flag for a content
   comparison, since a Windows-generated header may differ in line endings [INFERRED]. A content difference is H11, a stale build input.
2. **A1 property table (no instrumentation):** `cryostudio --check-coolant-table in.json out.json` (`native/apps/cryostudio/cli_options.cpp`:380-382) with
   `{"fluid":{"kind":"coolprop","name":"Water"},"pressure":200000,"tLo":300,"tHi":310}`. It calls Tsat, then H, D, V, L and C per knot, in the test's
   order (`native/libs/props/src/coolant_table.cpp`:54-73; GT:124-139) [READ]. nlohmann writes doubles with its own round-trip formatter, so equal text
   means equal bits [INFERRED]. Compare in call order: Tsat, then each knot's h, rho, mu, k, cp. A difference here is H1 (CoolProp); the echoed pressure,
   tLo and tHi also test parsing (H5). Expected: knot-0 h matches, because series-e0 hashes equal across platforms (`docs/design/e15-coolant-loop-status.md`:1044) [INFERRED from READ].
3. **A1b, only if A1 differs:** a throwaway probe on the branch writes the bit patterns of rhomolar, cpmass, viscosity and conductivity at (300 K, 2e5 Pa).
   It then descends into their sub-terms (Helmholtz residual log/pow/exp; water transport pow/exp) until identical argument bits give different result bits.
4. **A2 libm provenance (informational, H7):** on Windows, `objdump -p cryostudio.exe` (which DLL imports pow, exp, log, cbrt) and `objdump -d` counts of
   fyl2x, f2xm1 and fscale. On Linux, `ldd` and `ldd --version`. Not hashed and exempt from the stage order.
5. **A3 duct trace (instrumented, enabled only by `CRYO_TRACE_DIR`):** in the bootstrap evaluation, bin 0 first, record the arguments and results
   of every cbrt and pow in `ductLevequeNu`/`ductLaminarNu` (SP/duct.cpp:255-275) and of every pow and log in `churchillF`
   (`native/libs/cycle/src/lineLoss.cpp`:45-53), then h per bin. A ~30-line replay program on the branch, built with `-O3 -DNDEBUG -std=c++20
   -ffp-contract=off` (`native/CMakePresets.json`:8, :64), reads the Linux A3 file from C2 and recomputes each call on both machines.
   Replay differs: H2/H3 (libm). Replay agrees but A3 differs: the arguments differ upstream; go back to A1 or to project code.
6. **A4 solve hashes, only if A1 and A3 agree (H4):** per evaluation, FNV-1a of the Robin set after `evaluateSinglePhaseHField` and of `sol.T` after each
   solve (SP/couple.cpp:490-491, :622).
7. **A5 inertness control:** with tracing on, P9 must reproduce that machine's uninstrumented outcome (GT:216-220); if not, the trace is void.
8. **A6 P14 and P18:** P14 uses P9's table inputs and duct code [INFERRED; `validation/designs/plate-generated-serpentine.design.json`]. Its hash is taken in
   RB W7 (RB:331). For P18, run RB W7's seven loop dumps (RB:332, :340-342) and compare `secondary.tableHash` (`native/apps/cryostudio/plate_cli_json.cpp`:542).
   If it differs, repeat A1 with `{"kind":"incomp","name":"MCA","massFraction":0.28}` at that fixture's inlet temperature and pressure (H9).

**Decision rule.** If the first divergence is a libm call (A3 replay) or a CoolProp call (A1/A1b) that receives identical argument bits and returns
different result bits, it is platform math, and per-platform pins are the honest choice. That is the form of a2ebb58's committed Windows references
(WRB:24-31); whether they become the ruling stays the owner's (RB:433-438). Any other result is a defect to fix before any pin is chosen: a build-input
difference (A0, H11), a compile-time-folded call (H6: objdump the function on both builds), different bits from project code with identical inputs
(compiler, H4), order dependence, uninitialised data, or A5 failing. A parse difference (H5) goes to the owner unclassified. Workers recommend; they choose no pin.

## B. `gpu::plate_couple_parity` on the TITAN RTX (ranked)

Known [READ]: on 2026-11-25 at 621.24, 9a7aaa21 and 195252e failed 20/20, each run printing only `FAIL: 0.5mm: GPU self-rerun byte-identical`.
fallback was `''` on every solve, and the hash sequences were fixed across six processes and differed from solve 1 (E17:2163-2167). The TITAN passed the same
check in August (`validation/reports/couple-gpu-parity-c7c7c83.txt`:2, :23). The precise SPIR-V has passed only on an RTX 5080 (WRB:62-66, :91-95), and
nothing has run on this GPU at b4f1046 (RB:202-204). The cause is unproven (WRB:52-53, :96).

Classification [READ]: count only the byte FAILs at PT:185, :259 and :260. PT:271-273 (perf) also feed the exit code (PT:275), so never count by exit code.
Exit 125 means "not executed" (PT:159-162; RB:404). The per-solve hashing runs inside the timed `og` run (PT:234-236), so perf FAILs are expected in
instrumented builds [INFERRED].

Standard print (branch `gpu-repeat`, in `GpuBackend::solve`, as in E17:2164): the directory `resolveSpvDir` returns (VK/context.cpp:480) and the SHA-256
of the 24 modules (VK/context.cpp:51-60); the device line; per solve `fallbackReason()`, iterations and FNV-1a 64 of T; FNV-1a of the upload staging region
(VK/cg_gpu.cpp:627-658); whether the arena was rebuilt (VK/cg_gpu.cpp:801-803).

1. **B1 baseline, uninstrumented:** 20 fresh processes each of `^gpu::plate_couple_parity$` and `^gpu::plate_couple_cheb_parity$` at the base SHA. RB W7's run
   counts if it was at that SHA. 0 byte FAILs in 40: H1 (the precise remedy) holds on the TITAN; supported, not proven, since a partial fix once passed 3+3, 305/305
   and 20/20 before failing (WRB:62-66, :78-80). Any byte FAIL: H1 is refuted on this device, and this is the failing configuration for B5-B7.
2. **B2 instrumented at G1 (the `gpu-repeat` SHA), 10 per registration:** every solve `fallback=''` keeps H6 refuted (E17:2165). A solve-1 hash that is constant across processes refutes
   H8 (hardware instability); a varying one supports it. No stock-clock rerun.
3. **B3 onset (H9):** detached worktrees at 195252e and c7c7c83, same toolchain, `dev-w64devkit`, 20 runs each. Whether c7c7c83 builds with GCC 16.1 is
   [UNKNOWN]. If 195252e still fails, a failing configuration exists today. If it passes and B1 passed, none exists; stop B5-B7 and report. B5-B7 edits on 195252e go on their own `agent/investigate/<topic>` branch, same push rule.
   If c7c7c83 fails, the onset is environmental (driver, OS). If c7c7c83 passes and 195252e fails, bisect c3e41a8..195252e limited to `native/libs/conduction`,
   `native/shaders`, `native/libs/plate/src/channels` and PT.
4. **B4 shader set (H1 arm B):** B1's executable with `CRYO_SPV_DIR` pointed at a scratch copy of 195252e's committed `native/shaders/compiled`
   (`git show`, no recompile). Run it only if `git diff 195252e <base> -- native/shaders VK/context.cpp` shows nothing beyond `precise` and an unchanged kernel
   list, and only if the device line prints. Arm B fails while B1 passes: the shader set is the switch on this GPU. Arm B passes: the old host code matters (back to B3).
5. **B5 lifecycle on the failing configuration (H2, H3, H5, H10)**, after checking that the helpers exist at that commit. Arms: (a) `og`,
   `forceArenaTeardownForTest()` (VK/cg_gpu.hpp:216), `og2`; (b) `og2` on a new backend from `vk::makeGpuBackend` (VK/cg_gpu.cpp:280-285); (c) a discarded
   warm-up, then `og`/`og2`/`og3` (records run 2 versus run 3, never observed on the TITAN); (e) the reuse test at VK/cg_gpu.cpp:801-803 forced false; the 5080 RepeatProbe port
   (`docs/evidence/gpu-determinism-20261121/gpu-determinism-diagnostics.patch`:39-73). Reading: staging hash of `og` solve 1 differs from `og2` solve 1: H5.
   (a) or (e) restores identity: H3. Only (b) restores it: H2. All RepeatProbe pairs equal while `og`/`og2` differ: H10.
6. **B6 barrier (H4):** a TRANSFER->HOST barrier before the host reads (copies at VK/cg_gpu.cpp:1423-1424, :1479-1480, :1506-1509), and separately
   `vkQueueWaitIdle` followed by a re-read of xStaging. H4 is confirmed only if the re-read differs or the barrier alone removes the byte FAILs. It is unlikely: a stale read would be far more than 1-2 ULP [INFERRED].
7. **B7 validation layers (H7), only if the Vulkan SDK is installed [UNKNOWN]:** synchronization validation on the failing and the current shader sets.
   Hazards on CG/MG dispatches confirm H7. A clean run refutes it only partly, because workgroup-shared races are invisible to it.

**DGX Spark control (once):** B2's build at G1, 20 runs per registration. Expected: 0 byte FAILs, since the test has never failed there (RB:25-26) [READ].
The run records the device actually used, GB10 or llvmpipe (E17:385; VK/context.cpp:295-311), and shows that the prints do not break determinism. A byte FAIL here voids B2-B5.

## Still unknown

- The first differing operation in P9, and whether CoolProp V, L, C or D differ at any knot. Which library supplies pow, cbrt, exp and log on the GCC 16.1
  build, and whether it uses x87. The glibc version on the Spark.
- Whether Linux x86-64 matches aarch64 or Windows (pins H10; needs a third host). Whether the Windows references hold on another Windows OS build
  (the RTX 5080 machine's OS build is not recorded), and whether e1de999e has them.
- The P18 divergence sites (INCOMP knots, Gnielinski at an unknown plate Re, the pump coupling); the P18 Windows dumps are not committed. Whether
  b4f1046 passes on the TITAN at today's driver; which driver ran in August; whether E17:2078's 431.36 is an error. Which shader directory the 5080
  strict probe and release lanes loaded; the outcome of the clean release-lane rerun (WRB:94-95).
- Why the 28,800-cell fixtures stay deterministic while 0.5 mm fails; whether gfActive is set there; NVIDIA's f64 OpFDiv precision. The 5080 arms
  (RepeatProbe at 621.01, the two-component split) need that machine. Owner items: branch name and base SHA; pausing E17/E18 work (RB:424-425).
