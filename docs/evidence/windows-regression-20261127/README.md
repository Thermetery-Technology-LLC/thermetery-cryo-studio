# Windows regression qualification, 2026-11-27

Source: `e1de999e54949867a9133e22e7fb545288403ed8`.
Fresh `dev-w64devkit-full` Release build with GCC 16.1, CoolProp, Vulkan and glslang.
RTX 5080 on NVIDIA 621.01, device problem code 0. No preconditioner override.
All 961 build steps completed. Serial full ctest: **301 passed, 3 failed, 0 skipped**
out of 304 in 418.14 seconds. All 19 GPU tests executed (18 passed, 1 failed).

## Failures

- `gpu::plate_couple_parity`: existing 0.5 mm GPU self-rerun byte-identity failure.
  CPU/GPU accuracy checks and the performance gate passed (GPU 2.84 s, CPU 3.95 s).
  See the [historical controls](../gpu-determinism-20261121/README.md); the cause is unresolved.
- `plate::singlephase_golden_test`: native waterblock differs at byte 22 from the
  Linux aarch64 self-golden. Expected Rjc 0.11817267764116196 K/W; observed
  0.11817267764113865 K/W. Canonical lengths 699172 expected / 699169 actual.
  The same mismatch reproduces in the independent recheck. This establishes a
  Windows portability gap, not its precise cause or a demonstrated physics error.
- `cryostudio::plate_e2e_generator`: observed SHA-256
  `fa25b415d074a7be4e2719fad79536ac9ae8704f57a763a9adf1cea007718c76`, versus Linux pin
  `ee2e056e8df533723935eab9d37fd0a7e5a03af28f51a11b5dce2cc838dccc1f`.
  The independent recheck produces the same hash. The test stops at this pin failure;
  its later checks are not qualified by this run.

The two pin tests explicitly anticipated an owner decision if Windows differs.
Neither expected fixture, solver, tolerance nor byte-identity assertion was changed.
The recheck used `--repeat until-fail:3`: both failed on their first attempt, so this
is one additional execution of each, not three successful repeats.

## Commands and scope

From `native`, with the toolchain on PATH:

```powershell
cmake --preset dev-w64devkit-full -DCRYO_GLSLANG_EXE=C:/Users/Administrator.COPEGE/cryo-multicore-audit/tools/glslang/bin/glslang.exe -DPython3_EXECUTABLE=C:/Users/Administrator.COPEGE/cryo-multicore-audit/tools/python/python.exe
cmake --build build/dev-w64devkit-full --parallel 12
ctest --test-dir build/dev-w64devkit-full --output-on-failure
ctest --test-dir build/dev-w64devkit-full -R '^(plate::singlephase_golden_test|cryostudio::plate_e2e_generator)$' --repeat until-fail:3 --output-on-failure
```

Adjacent logs retain configuration, full suite and recheck output. Full build output is
retained locally in `cryo-multicore-audit/e17-e18-evidence/nov27-build.log`.
The Windows window-lifecycle, 3-D load-face GPU parity, document workflow, export,
loop and E16 default-model tests passed. No manual visual acceptance, fresh web battery,
portable release packaging, packaged-binary smoke or second-compiler run was performed.
This is not a green release gate; the PR and release remain drafts.
