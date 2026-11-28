# Windows release blocker investigation

**Clean-release follow-up:** the initial GPU fix below was incomplete. A later clean
release build reproduced MG repeat drift. See the follow-up at the end of this record.

## Scope and policy

Source baseline: `e1de999e`, release PR #173. Windows x86-64, GCC 16.1/w64devkit,
RTX 5080, NVIDIA 621.01. The 2026-11-27 baseline had 301 passed, 3 failed, no skips.
The owner requested investigation and correction of the release blockers on 2026-11-27.
This change adopts separate Windows byte references after measuring the differences;
it does not change the CPU physical model or relax byte-repeatability.

## CPU reference portability

The single-phase waterblock canonical output differs in 873 floating-point values.
Object keys, array lengths, integer/boolean/string values, warnings, grid, solid mask,
and the float32 temperature field match. Maximum-temperature difference is about
4.15 trillionths of a kelvin. The detailed grouped differences are in
`../evidence/windows-release-fixes/windows-reference-comparison.json`.
This is consistent with the already-documented CoolProp/libm portability limitation;
the exact differing transcendental operation was not isolated.

Windows x86-64 now reads its own full canonical reference in
`native/tests/fixtures/native-sp/windows-x86_64`. The Linux reference is unchanged.
The generator's saved design/mesh hash agrees across platforms; only the thermal
solution hash differs. CMake selects the Windows dump pin on Windows x86-64 while
retaining both exact hashes and the save/reopen byte comparison. Both gates pass with
1, 4 and 64 solver/host threads. Missing or changed references still fail; generation
never overwrites an existing reference. No engine version bump is needed because the
CPU model and its existing Linux reference did not change.

## GPU investigation

The prior investigation ruled out changing input assembly and confined the repeated
output drift to GPU execution. Jacobi passed its control. Arithmetic and buffer-access
experiments in this follow-up kept the solver algorithm, iterations and tolerances.

- Explicit source/destination branches in the three Chebyshev step shaders did not fix it.
- Precise arithmetic only in those step shaders did not fix the default MG failure.
- Precise CG reduction shaders individually did not fix the default MG failure.
- Precise arithmetic across solver shader locals passed five full default parity runs.
- Narrowing to the fine-level MG residual accumulator passed the default parity test.
- Standalone Chebyshev passed with precise init, step and reduction arithmetic together;
  individual init-only and reduction-only trials still failed. It has a separate
  permanent regression registration now, with three coupled solves checked for byte identity.
- Unavailable GPU hardware now returns CTest's skip code 125, rather than a false pass.

The shader source's fixed-order comments alone do not constrain arithmetic optimization.
GLSL `precise` constrains evaluation order and contraction; see the
[Khronos GLSL specification](https://docs.vulkan.org/glsl/latest/chapters/variables.html).
The experiments isolate an arithmetic-qualification remedy, not a demonstrated vendor
instruction-level cause. Do not claim a proven driver race.

The final candidate applies `precise` to the Chebyshev preconditioner chain and the
MG smoothing/residual accumulators, and regenerates the corresponding committed SPIR-V.
No change to solver defaults, fixed reduction shape, thread budgets, workspace ownership,
iteration limits or accuracy tolerances is involved.

## Final qualification

Final candidate: code commit `a2ebb58c`. Both GPU modes passed three complete test executions,
each comparing three GPU solves byte-for-byte. The rebuilt full Windows suite passed
**305/305 with no skips** in 447.28 seconds. The mandatory local GPU gate script then passed
**20/20 with no skips** in 60.34 seconds. All 29 shader recompilation checks passed.
[Full evidence](../evidence/windows-release-fixes/README.md).

Review of the final patch confirmed: Linux references are unchanged; Windows uses explicit
platform selection and missing references fail closed; the generator retains exact mesh and
save/reopen checks; no solver tolerances or defaults changed; the binary shader drift guard
passes; absent GPUs are no longer reported as successful executions. The three recorded
Windows blockers are resolved. This does not close unrelated epic acceptance rows.
No Linux execution, MSVC execution, fresh web battery, manual visual acceptance or portable
release package is claimed by this change. The release remains unpublished.

## Clean-release follow-up ? 2026-11-27

Building the version-stamped preview from clean commit `650b880f` passed 304/305 tests;
`gpu::plate_couple_parity` again failed both repeated-field byte checks. The earlier
passing runs were real but were not sufficient evidence of a complete repair. No
package was uploaded from that failed lane.

The partial fix left unqualified floating arithmetic in shader outputs and shared
reductions. The correction makes all floating-point destinations in the CG/MG shaders
precise, including storage-buffer members and shared arrays. The new CPU-only
`shader::fp_contract` gate parses every committed CG/MG SPIR-V module and requires
`NoContraction` on every floating binary arithmetic result. It passes the corrected
binaries and rejects the preceding partial binaries (first failure: cg_cheb_dot1).
No numerical tolerance, solver default, workgroup shape or iteration budget changes.

Using the **same clean release executables**, an isolated corrected shader directory
passed five fresh-process invocations of each coupled GPU mode: all 30 repeated solves
were byte-identical, and accuracy/performance gates passed. GPU 0.5 mm solves remained
about 2.9 seconds versus about 4 seconds on CPU. The complete clean release lane is being
rerun on the correction before packaging. This is an experimental preview, never a stable
or production release. The exact vendor instruction-level cause remains unproven.

## Packaged experimental preview ? 2026-11-27

The complete clean release lane passed on source `0782eeb6d05950fed911365a9015b4ba398acc2e`:
306/306 native tests, no skips (444.66 seconds); mandatory GPU gates 20/20, no skips
(52.56 seconds); CPU and GPU `cryoparity --check-determinism` each produced identical
repeated ledgers (7 direct cases passed, 41 delegated to native gates, no failures).
The build directory was deleted before the packaged EXE passed its GPU async/sync
byte-equality smoke. The EXE is Windows x86-64 and carries app version
`0.12.0-e17-e18-preview.1`.

Package: `cryostudio-0.12.0-e17-e18-preview.1-0782eeb.zip` (9,340,017 bytes).
SHA-256: `b2e4f0c64b17194b03d709bfb64a339f8f797d18886789eac65a56f26765227b`.
It contains `cryostudio.exe`, companion shaders, user guides, licenses, build manifest and
qualification reports. Extract the whole ZIP and run the EXE from the extracted folder.
The release stays an **experimental draft prerelease**, not stable or production.
