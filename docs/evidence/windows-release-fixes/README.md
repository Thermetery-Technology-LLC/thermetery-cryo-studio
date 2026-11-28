# Windows release fixes evidence

Code commit: `a2ebb58c`. See [the investigation](../../design/windows-release-blockers.md).

- `fix-candidate-repeat.log`: three complete invocations each of MG and Chebyshev,
  each checking three coupled GPU solves for byte identity, CPU/GPU accuracy and speed.
  All six invocations exercised the RTX 5080 (no skips or backend-unavailable passes).
  This run preceded only shader comments and a test display-label cleanup, not numerical changes.
- `fix-goldens-threads-{1,4,64}.log`: the two Windows reference tests at each thread budget.
- `windows-reference-comparison.json`: complete recursive comparison of Linux and Windows
  native single-phase canonical references, grouped by top-level member. No structural or
  discrete-value differences; the stored float32 field is identical.

Logs are converted from PowerShell UTF-16 to UTF-8; trailing whitespace is removed.
Final qualification on code commit `a2ebb58c`:

- `fix-final-build.log`: full incremental build succeeded.
- `fix-final-ctest.log`: **305/305 passed, 0 skipped**, 447.28 seconds, including all
  29 shader byte-current checks and 20 GPU tests.
- `fix-gpu-gates.log` and `gpu-a2ebb58c.json`: mandatory `run-gpu-gates.ps1`,
  **20/20 passed, 0 skipped**, 60.34 seconds. The report records the code commit.
  PowerShell used process-local `-ExecutionPolicy Bypass` to execute the repository script;
  no machine-wide policy changed.

The later commit adds documentation/evidence only; the tested numerical source is unchanged.

## Clean-release follow-up

The initial partially qualified shaders failed a later clean build (`preview-release-build.log`).
`release-strict-probe.log` records five fresh-process passes per GPU mode after applying the
complete arithmetic contract; `shader-contract-controls.log` records the compiled-binary
check passing the fix and rejecting the old shaders.

`preview-release-final.log` is the complete successful clean release lane for `0782eeb6`.
The adjacent `gpu-0782eeb6.json` and `parity-0782eeb-{cpu,gpu}.json` are the package's ledgers.
The final package passed 306 native tests, 20 GPU gates, both parity determinism runs and the
packaged EXE GPU smoke after deletion of the build clone. The PowerShell log's stderr wrapper
around the solver device announcement is informational; the release script exited 0.
