# E19 Windows worker (i9-10900K): W0, W1, W2, W7b and W7 at the cap base

Evidence of the session "E19 worker - 10900K", run on 2026-12-10 (UTC). It follows
`docs/design/e19-two-machine-runbook.md` at `268ff53365549ccc4fea9ad851435f6c0b7fd41d`
(branch `agent/e19/kickoff-draft`) on the base `546ef46567115c10a64302343e737d86b0125e0b`, which the
owner confirmed. Every value below comes from this session's own commands. The logs it quotes are in
this folder. This folder holds new files only: it edits no existing document and mints, re-mints,
widens or edits no pin, reference or fixture. The dumps are not committed; their hashes are, and the
files are kept on the machine under `D:\thermetery-wt-e19-scratch` (about 768 MB).

## Machine (W0)

- CPU: Intel(R) Core(TM) i9-10900K CPU @ 3.70GHz, 10 cores, 20 logical. Downclocked after overheating
  (owner, 2026-12-08): times are recorded and gate nothing.
- GPU: NVIDIA TITAN RTX, driver 621.24.
- Toolchain: w64devkit g++ (GCC) 16.1.0, CMake 4.3.2, Ninja 1.13.2, Python 3.14.4. Preset
  `dev-w64devkit-full`. `CRYO_HOST_THREADS`, `CRYO_SOLVER_THREADS` and `CRYO_SPV_DIR` unset.
- CoolProp at `ba21c74fd1c3a4934bbecbf459936983dec424c2` (v6.6.0), tree clean.
- Worktree `D:\thermetery-wt-e19`, detached at the base, `git status --porcelain` empty throughout.
- Other processes at every check: PID 10160, a `cryostudio.exe` from the wave-30 checkout, which the
  owner accepted for the process check. No other cryostudio, ctest, ninja, cmake or gcc.
- `query session` at every check before and after the GPU runs: `services 0 Disc`,
  `>console Administrator 1 Active`, `31c5ce94259d4... 65536 Listen`, `rdp-tcp 65537 Listen`. The
  session was not reattached, disconnected or locked.

## W1 baselines

| Item | Result | Log |
|---|---|---|
| Configure | exit 0, 5.5 s | `logs/configure.log` |
| Build | exit 0, 993 of 993, 327.3 s, no compiler warning; `-ffp-contract=off` in `build.ninja` | `logs/build.log` |
| `ctest -N` | 312 tests; 30 labelled shader, 20 labelled gpu | |
| Battery | exit 8, "99% tests passed, 1 tests failed out of 312", "Total Test time (real) = 469.82 sec"; nothing skipped or not run | `logs/ctest-base.log` |
| The one failure | `cryostudio::crash_dump`: 16 `LEAK` lines, bytes 0 to 511 of the stack pattern S; filtered dump 31074 bytes, flags 0x1028, 13 streams; control dump 110238 bytes, flags 0x1060 | `logs/ctest-base.log` |
| Rerun r1 (`document_session`, `plate_panel_model`, `crash_dump`, `window_lifecycle`) | exit 8, 15.15 s; `cryostudio::document_session` and `cryostudio::plate_panel_model` pass, `gpu::window_lifecycle` passes in 8.49 s, `cryostudio::crash_dump` fails with the same 16 `LEAK` lines (control dump 103201 bytes) | `logs/ctest-r1.log` |
| Rerun r2 (verbose, 7 tests) | exit 0, 7 of 7, 41.88 s | `logs/ctest-r2.log` |
| `shader::fp_contract` | "Checked NoContraction in 24 CG/MG shader binaries" | `logs/ctest-r2.log` |
| `canary::fp_contract` | PASS, bits=0x3e50000000000000 | `logs/ctest-r2.log` |
| O52a, P9 | `plate::singlephase_golden_test`: "native-sp: plate-sp-waterblock: byte-match (699169 bytes)" against the Windows x86-64 reference | `logs/ctest-r2.log` |
| O52b, P14 | `cryostudio::plate_e2e_generator` passes against `plate-generated-serpentine.windows-x86_64.sha256`; dump `fa25b415d074a7be4e2719fad79536ac9ae8704f57a763a9adf1cea007718c76` (9,057,684 bytes) equals the Windows pin and differs from the Linux pin `ee2e056e8df533723935eab9d37fd0a7e5a03af28f51a11b5dce2cc838dccc1f` | `w7/generator-sha256.txt` |
| GPU gate script | exit 0, 57.24 s, `status=pass passed=20 failed=0 skipped=0`, device "NVIDIA TITAN RTX" | `logs/gpu-gates.log`, `logs/gpu-546ef465.json` |

No `shaders\compiled` folder lies beside the built executable.

## W2 run-to-run byte repeat probe

- Probe design: the fixture `plate-e14-die-region.design.json` with `voxelSize` 0.00025,
  `maxSolidCells` 5,000,000 and `maxTotalCells` 10,000,000 (`w2/probe-0p25mm.design.json`, SHA-256
  `2321181329e2bcb63f07599d4a540c44d6631ad083322be711f414127580d456`, 1351 bytes, no CR byte).
- Solid cells 1,607,680 on a 240 by 240 by 40 grid of 2,304,000 cells. That is 1,484,800 plus the
  two source bodies of 61,440 cells each.
- Pre-run at default width: exit 0, 9.68 s, "ok=1 Tmax 293.93 K Rjc 0.1035 K/W 1091 iters".
- Ten runs at one thread (`CRYO_HOST_THREADS=1`, `--cpu-threads 1`), 13.19 to 13.54 s each; ten at
  default width, 9.52 to 9.73 s each. All exit 0.
- One hash group: `288ddbd04d7b98205cfb30587c05d4779c1375321b9d0b693feed0bc00f97a83`, 20 of 20 dumps,
  and the pre-run dump too (`w2/dump-sha256.txt`). No stop rule was hit.
- The DGX Spark worker reported the same probe hash, solid count and dump hash for its W2, so the two
  machines give the same bytes for this probe.

## W7b, where the pins first differ (stages A0 to A2 only)

- A0: CoolProp HEAD equals the gitlink `ba21c74f`, tree clean. `all_fluids_JSON.h`
  `968224e40278bd7c00d7d125e64dc80ac524d1a7e5a184d75d29ff6b893d2e30`. `gitrevision.h` and
  `cpversion.h` carry a generation time stamp, so their hashes differ on every machine.
- A1: `cryostudio --check-coolant-table` on `w7b/coolant-in.json` (SHA-256
  `24ce09e43c642d73187e7440711ad9716bf0f445946fdefe4b4a311d5cade170`): exit 0,
  "coolant-table: ok=1 fluid=Water n=64 Tsat=393.36009132797182 freezeT=none warnings=0"; output
  `w7b/coolant-out.json`, SHA-256 `7b90d716defe5625d6f8a031c793d1a5cab06c9dcf717f3289ca889e882f3221`,
  10376 bytes, no CR byte.
- A2: the executable imports GDI32, KERNEL32, msvcrt, ole32, SHELL32 and USER32. From `msvcrt.dll` it
  takes `_HUGE`, `_hypot`, `acos`, `asin`, `atan`, `cosh`, `frexp`, `log10`, `sinh`, `tan` and
  `tanh`. `pow`, `exp`, `log` and `cbrt` are not imports: they are static text symbols in the
  executable, defined in w64devkit's `lib/libmsvcrt.a` and `libmsvcrt-os.a`
  (`lib64_libmsvcrt_common_a-*.o`); that they come from there is an inference. `objdump -d` counts
  x87 `fyl2x` 7, `fyl2xp1` 3, `fscale` 3, `f2xm1` 2.

## W7, O52 follow-up (data only)

- O52f: `gpu::plate_couple_parity` and `gpu::plate_couple_cheb_parity` in 20 fresh ctest processes
  each (`w7/parity/iter-1.log` to `iter-20.log`; the runbook's command with `-V` added). 20 of 20
  pass for each, no FAIL line, the "NVIDIA TITAN RTX" header in 40 of 40 runs, no fallback or skip
  line, and every case line identical across the 20 iterations. Headroom at 0.5 mm: 1.384x with the
  mg preconditioner (`|\Delta T|_\infty` 7.225e-04 K), 1.814x with cheb (5.514e-04 K). Each
  iteration 38.40 to 39.19 s.
- O52d named tests: exit 0, 6 of 6, 158.16 s (`w7/ctest-w7-named.log`). `run_fingerprint` 145
  checks, 0 failures; `e16_defaults` 135.99 s (a time only); `solver_thread` 6.96 s;
  `plate_e2e_loop_secondary_ua` 0.33 s, `_cycle` 0.97 s, `_curve` 13.89 s, its clamp arm led by
  `PUMP_CURVE_NO_INTERSECTION`.
- P18: the seven loop dumps at 1 and 4 threads (`w7/p18-sha256.txt`; the heat-arm design is
  `w7/plate-e15-loop-secondary-curve-heat.design.json`, SHA-256
  `643d21e28eca72134225332ba658817bf1037143c0ea5485a38f758b71fa178d`). One thread equals four
  threads for all seven. Against the Linux values in the handoff:

| Case | Observed (Windows) | Linux expected | Same |
|---|---|---|---|
| setpoint | `a980124c8c1e569d2b6e01b520c4df330ddb4b231b2a56ea8659f723534cc5ce` | `7d6f621b…` | no |
| UA | `2a70acc02c60aab496b5ca3c5180d26dd7a09aa613602bfc0739b3b4291d9a31` | `925e82eb…` | no |
| cycle | `12557bffbbbd8057a1520904b3448366b1ece2b086aa1240352177d29d036ddd` | `3dba0a7a…` | no |
| curve | `6e2f2f7c60c05ba88f7628b3b7a500abd93906e85b6814211174abe6d841e2cd` | `8d4c6aa5…` | no |
| heat arm | `aea1b51492a40423602e973dffad10004787c592d326e785ea727b97e84e7077` | `3b9f915e…` | no |
| series-e0 | `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` | the same | yes |
| 2x1 | `43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f` | aarch64 `0b0cf7f8…` | equals the recorded x86-64 value |

  All seven equal the Windows values observed on 2026-11-25
  (`docs/design/e17-document-workflow-status.md:2146`, `docs/design/e15-coolant-loop-status.md:1039-1043`).
- O52a and O52b are in the W1 table. The single-phase golden and the Windows reference file hash
  `93e8594df1f4c10e8e27b81cdb78b682580012a5a0b9d1f1cbb47362206d02c0`
  (`validation/golden/expected/native-sp/plate-sp-waterblock.json`) and
  `cda8d9fb8b1ebfdcc6cdd8b73dcd43379d1c02d2986f65f9eec25012a3fb8987`
  (`native/tests/fixtures/native-sp/windows-x86_64/plate-sp-waterblock.json`); no `actual.json` was
  written.

## Not done here

W3, W5 and W6 belong to the DGX Spark worker and the owner. Peak RSS was not measured in these
stages. Done later and recorded separately: W4 on the cap branch (`w4/README.md` here), and the
Windows re-check of E17 step 1A.11 with its debugger check (branch `agent/10900k/e17-1a11-recheck`).
