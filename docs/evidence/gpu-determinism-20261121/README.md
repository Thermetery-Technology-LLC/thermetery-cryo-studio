# RTX 5080 GPU repeatability investigation

Recorded on Windows with NVIDIA 621.01 on 2026-11-21; archived on 2026-11-27.
The tested source was the local combined verification branch at `523f0bdb`.
PRs #100–#103 subsequently merged into `agent/e17-e18-integration` with further corrections.
These historical runs are not validation of those later changes.

## Findings

- The 0.5 mm coupled parity case fails its repeated-GPU byte-identity assertion with the
  default multigrid preconditioner and with standalone Chebyshev.
- Fresh GPU backend instances also differ. Backend reuse alone does not explain it.
- Repeating the same immutable conduction problem can differ by about one ten-trillionth
  of a kelvin with the same iteration count. Hashes of the assembled diagonal, right-hand
  side, initial field and neighbor table match; scalar conductance also matches.
- The Jacobi control passes the targeted parity test, including byte identity. This is
  experimental evidence narrowing the failing path, not a change to the shipped default.
- CPU/GPU numerical accuracy and performance gates pass in these experiments. The exact
  faulty kernel, synchronization behavior or driver behavior has not been established.

## Reproduction and evidence

Build the Windows `dev-w64devkit-full` preset with GCC 16.1 and CoolProp enabled. Run
`ctest --test-dir native/build/dev-w64devkit-full -R '^gpu::plate_couple_parity$' -V`.
For the construction-time controls, set `CRYO_GPU_PRECOND` to `cheb` or `jacobi` in the
test process environment; leave it unset for the shipped multigrid default.

The adjacent logs retain each experiment. `gpu-determinism-diagnostics.patch` contains
temporary diagnostic instrumentation against the tested source; it is archived, not applied.
It repeats identical solver inputs and hashes assembled buffers. Its numeric `changed`
counter includes inactive NaNs because NaN compares unequal to itself; use the byte-identity
assertion and finite maximum delta when interpreting the result. The investigation JSON
summarizes the controls. No solver tolerances, numerical code or defaults were changed.

The source, test and shader diff between this tested snapshot and integration `e1de999e`
is empty specifically for `native/libs/conduction/src/vk`, `native/shaders` and
`native/libs/plate/tests/couple_gpu_parity_test.cpp`. This does not replace running the
new integration tree on Windows. Fresh Windows regression evidence is recorded separately
for the release candidate. Keep the unresolved repeatability result visible in release notes.

## Follow-up disposition

The subsequent Windows blocker fix on code `a2ebb58c` resolved the tested repeatability
failure using explicit shader arithmetic qualification. Both MG and Chebyshev passed the
strengthened three-solve byte checks; full native 305/305 and GPU gates 20/20 passed.
See [the follow-up investigation](../../design/windows-release-blockers.md).
The logs above remain historical evidence, not the final candidate's status.
