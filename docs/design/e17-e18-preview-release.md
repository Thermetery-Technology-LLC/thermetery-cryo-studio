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

## Qualification and Windows package

**Experimental preview only. The GitHub release remains a draft prerelease.**

Clean packaged source: `0782eeb6d05950fed911365a9015b4ba398acc2e`, Windows x86-64,
GCC 16.1 / w64devkit, CoolProp/Vulkan, RTX 5080 on NVIDIA 621.01.

- Full clean-build native suite: **306/306 passed, no skips**.
- Mandatory GPU gates: **20/20 passed, no skips**.
- CPU/GPU parity determinism: repeated ledgers byte-identical; 7 direct cases passed
  and 41 delegated to the native gates in each ledger.
- Portable EXE GPU smoke passed after the clean build directory was deleted.

The clean release build exposed a recurrence after the initial partial GPU fix. The
packaged correction qualifies all CG/MG floating destinations, including storage buffers
and shared reductions, and checks the compiled SPIR-V arithmetic contract. Both coupled
GPU modes passed five fresh-process checks with three identical solves each. Separate
Windows exact references retain the Linux pins and all accuracy tolerances.
See [the investigation](windows-release-blockers.md) and
[the release evidence](../evidence/windows-release-fixes/README.md).

Download `cryostudio-0.12.0-e17-e18-preview.1-0782eeb.zip`, extract the entire archive,
and run `cryostudio.exe`. Keep the companion shaders and docs beside the EXE.
SHA-256: `b2e4f0c64b17194b03d709bfb64a339f8f797d18886789eac65a56f26765227b`.

This does not claim completion of all epic/manual acceptance, fresh Linux/MSVC execution
or a new web battery. Nothing is marked stable or production.
