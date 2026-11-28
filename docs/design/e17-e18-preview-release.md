# E17/E18 preview release draft

Proposed version: `0.12.0-e17-e18-preview.1`. Source baseline:
`e1de999e54949867a9133e22e7fb545288403ed8` from `agent/e17-e18-integration`.
This draft proposes promotion of the integration work to main; it does not merge or publish it.

## Included native work

- Document workflow: recent designs, state directory selection, autosave/recovery and
  undo/redo across views, with subsequent hardening and Windows portability corrections.
- Export and help workflows: CSV, VTK and PNG export, guides, help actions and packaging work.
- Plate authoring: channel port tools, generator workflows, corrected legacy import
  restoration and Adaptive thin-feature classification by cell widths along the probe.
- Native single-phase coolant improvements, run history, parameter sweeps and loop authoring.
- The web application remains frozen under the recorded project policy.

The detailed scope and remaining acceptance work are in
[the E17 ledger](e17-document-workflow-status.md) and
[the E18 ledger](e18-plate-authoring-status.md). Inclusion here is not a claim that all
manual acceptance or external-validation rows are complete.

## Qualification

Fresh Windows regression testing: **301 passed, 3 failed, 0 skipped** out of 304. See [the Windows report](../evidence/windows-regression-20261127/README.md). Failures are GPU self-repeat byte identity, the single-phase Linux self-golden, and the generated-plate Linux output hash. The latter two reproduce independently. The November 21 tests are historical only. The RTX 5080 is healthy on driver 621.01 after replacement of 617.42.
The GPU repeatability investigation remains unresolved: multigrid and Chebyshev can produce
non-byte-identical repeats despite passing the CPU/GPU accuracy checks; Jacobi passed the
control. See [the investigation record](../evidence/gpu-determinism-20261121/README.md).

Do not describe this candidate as fully qualified until the Windows results and remaining
release gates are resolved or explicitly dispositioned. No new executable package or release
assets have been produced for this draft, and the release remains unpublished.
