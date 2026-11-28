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

Windows x86-64 / GCC 16.1, full CoolProp/Vulkan build, RTX 5080 on NVIDIA 621.01:
**305/305 native tests passed, no skips**. The mandatory GPU gate script separately
passed **20/20, no skips**. Tested numerical code: `a2ebb58c`.
See [the fix investigation](windows-release-blockers.md) and
[the complete evidence](../evidence/windows-release-fixes/README.md).

The three previously recorded Windows blockers are resolved:

- Explicit precise preconditioner shader arithmetic restores the tested GPU repeatability.
  Default MG and standalone Chebyshev now each check three byte-identical GPU solves.
- Separate Windows byte-exact references cover the single-phase waterblock and generated
  plate solution. The Linux references and all accuracy tolerances remain unchanged.
- Unavailable GPU hardware is correctly reported as skipped rather than passed.

This draft is not a claim that all epic acceptance or release packaging gates are complete.
No new portable package or release assets have been produced. Manual visual acceptance,
fresh Linux/MSVC execution, the web battery and packaged-binary smoke were not run for
this follow-up. The release remains unpublished.
