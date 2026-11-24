# E16 native release qualification

2026-11-01. This is the bounded release matrix and engineering decision record. Final command
results and gate disposition live in [the status ledger](e16-adaptive-cartesian-status.md).
The original kickoff remains the historical target; implementation choices below make its
scope concrete. No measured cold-plate validation or universal accuracy bound is claimed.

The owner's subsequent GPU request adds optional f64 CSR execution, qualified in
[the GPU follow-up](e16-adaptive-gpu.md). It supersedes the initial CPU-only execution limit
while preserving the physical capability matrix and CPU default/reference.

## Qualified implementation boundary

| Surface | Release scope | Boundary |
| --- | --- | --- |
| Geometry | Deterministic balanced whole-cell Cartesian hierarchy; exact stored-coordinate welding and edge-conforming subdivision; ownership, contact coverage, component/cavity/Euler checks | No cut cells, arbitrary CAD repair, arbitrary interlocking assembly, or isotopy certificate. Unresolved sheets, gaps, normals and contacts refuse. |
| Solid solve | CPU or Vulkan f64 HMM cell/trace operator, scalar materials, actual cell volumes, explicit surface watts, body-region watts and aligned contact resistance | Geometry/assembly/publication remain on CPU; no tensor conductivity. Uniform retains its own CPU/GPU operator. |
| IHS | Actual inherited-material slab, physical underside source attachment and existing split-TIM junction decoration | The generated slab has perfect matrix contact; arbitrary explicit IHS interface declarations and IHS/body or IHS/pool compositions are outside this release. |
| Resolution | Geometry plus gradient-variation physical targets; retained earlier targets; three distinct completed meshes, stable physical-observable/topology identities, two small consistent temperature/area changes | Empirical inter-level evidence, never a certified error bound. Budget, oscillation, cancellation and incomplete checks stay visible. |
| Channels | Conservative physical wall/bin exchange; bounded closed convex monotone ducts; separately exercised SP, TP and experimental SC closures | No branched full CFD, unrestricted curved ducts or channel transients. A completed solid field does not imply coupled convergence. |
| Loops/cycle | Structurally validated fixed-mesh station reuse; qualified prescribed-level flooded cycle seam | Mesh remains fixed inside a complete search; reports resolution NotChecked. Existing mode/composition refusals remain. |
| Transient | Actual capacities and backward Euler on one mesh; rectangle power programs; prescribed cooling or frozen admitted pool/bath seed; physical keyframe replay | Dynamic inventory, changing mesh, channel/body/IHS/TEC transients and experimental gamma posture remain explicit refusals. |
| UI | Direct CAD load editing, one-drag undo, captured context commands, Loads inspector, neutral prepared-leaf sections, physical result probes/sections/surfaces and comparisons | Surface loads retain their authored face anchor. Volume regions have independent three-axis offsets/dimensions. Arbitrary curved-face loading is outside the existing rectangle contract. |
| Export/web | Canonical physical leaf/patch/frame JSON and CLI section/surface images; web preserves native configuration and refuses Adaptive execution | GUI steady export, adaptive streamlines and a 3D clipping editor are deferred. Physical 2D sections and engine numeric flux readouts are supplied. Web remains an independent Uniform engine. |

Recorded, accepted: use whole cells with CAD-normal exchange measures instead of introducing
cut-cell geometry or a third-party mesher in E16. Independent radial/local-source checks qualify
the declared cases; projected area does not remove boundary-position error. No new dependency
or license is introduced.

Recorded, accepted: initial transient pool/bath operation freezes the accepted physical seed
closure. It conserves actual stored/boundary energy but does not march boil-off, inventory or
nonlinear closure evolution. Those require separate capability work.

Recorded, accepted: manual user-authored local refinement UI is deferred. Engine physical-region
requests and automatic marked regions are implemented; UI diagnostics focus actual global
minimum-size/budget controls and never offer a nonexistent local editor. Preparation preview is
an inspectable neutral physical section, distinct from a solved thermal result.

## New-project and template policy

Legacy absent-mode files, ordinary compatibility constructors and the implicit preset API retain
Uniform/absence. Loaded explicit policies are authoritative, including a more detailed policy
than a new-template recommendation. Runtime execution never changes the requested method or
coarsens its authored policy to recover from a failure.

The native creation boundary explicitly authors Adaptive with a 0.25 mm minimum, 4 mm maximum,
600,000-cell budget, four refinement passes and 0.2 K empirical inter-level target for qualified
new generic projects. New waterblock templates author the balanced 0.5 mm minimum with the same
other settings. Advanced controls retain the more detailed option. This is an initial authored
template specification, not an automatic downgrade of an existing project.

Six template candidates use Adaptive: LN2, dry ice/IPA, waterblock, Novec, vacuum-water bath and
the prescribed-level R404A pool. TEC and jet templates remain explicit Uniform. The experimental
sCO₂ template also remains explicit Uniform with an operating-point qualification notice:
its Adaptive 0.5 mm trial did not meet coupling convergence within the default iteration cap.
Small SC adapter tests remain supported and explicit Adaptive selection remains available;
the failed template trial does not become a false universal SC capability claim.

`nativePlateTemplateCreationMethod` owns this typed policy/notice in the app tier. The shell's
creation/preset call sites are activated only with the final η/θ acceptance record. Existing
manual voxel size and inactive Adaptive settings survive explicit mode changes and history.

## Resource protocol

The local qualification host is an Intel i9-13900K, 24 cores/32 logical processors, with
51,351,650,304 OS-visible RAM bytes. The Adaptive operator is serial CPU f64. Timed decisions
never enter the engine; budgets below judge named workflows on this host.

| Workload group | Engineering envelope | Evidence rule |
| --- | --- | --- |
| Prescribed-cooling sample, contact assembly, curved cavity | Median automatic solve path at most 5 seconds; every fresh-process peak at most 512 MiB; empirical resolution target met | Three fresh processes each; exact executable/input/output identities; fixed-mesh stage profiles separately recorded. |
| Balanced waterblock template | At most 45 seconds and 512 MiB per fresh process; coupling converged and independent solid/fluid transfer and steady energy discrepancies within 0.1% | Three fresh processes at the authored 0.5 mm template policy, after concurrent compilation/tests stop. |
| Qualified bath/pool templates | At most 60 seconds and 512 MiB per fresh process; valid complete fields and independent physical-cavity/assignment checks | One fresh process per named template, with honest resolution/applicability outcomes. This smaller repeat scope is explicit. |

The waterblock envelope was chosen after the 29.2228-second/184,401,920-byte balanced trial and
before its final repeats. The previous 0.25 mm trial took approximately 115 seconds; the balanced
creation policy addresses that demonstrated cost. No convergence tolerance was relaxed.
Bath measurements made before the seal-collar fix are superseded: a partial rim mask was not the
intended reservoir. Final bath evidence must use the corrected physical cavity and leak guard.

[Machine-readable prescribed-cooling evidence](e16-cpu-workload-evidence.json) retains 36 success
runs and three deliberate cancellation/resource refusals, including stage costs, physical probes,
process high-water counters and exact identities. Its automatic medians are 3,537.745, 69.639 and
179.468 ms; respective worst peaks are 389,390,336, 52,506,624 and 58,281,984 bytes. All nine
automatic runs meet their targets and same-method canonical outputs replay identically.

Whole-process memory includes fixtures and result serialization. It is not the frame payload or
matrix allocation alone. Uniform/manual 1 mm and finer 0.5 mm runs are recorded as differences;
equal accuracy/topology is not established for those performance pairs, so no speedup claim is
made. Independent analytical/MMS qualification belongs to γ/ζ, not to cross-method agreement.

Recorded, accepted at initial qualification: performance comparisons establish usability budgets
and reproducibility, not equal-accuracy superiority. CPU-only Adaptive was selected initially.
The subsequent user-requested GPU follow-up adds optional execution of the same HMM system,
with separate numerical/replay/coexistence checks. CPU remains the default/reference.

## Evidence required for final closure

Require the final committed native build/ctest battery, corrected six-template worker matrix,
fresh resource rows, scoped live workflows, adversarial dispositions, dependency notices and a
tracked-source clean build/package smoke. The 27 shader-freshness checks disabled by missing
glslang must remain disclosed; no shader/SPIR-V change is included. No cloud run, release upload,
tag or merge is part of this qualification.

## Final disposition

The [final status record](e16-adaptive-cartesian-status.md#final-αθ-gate-disposition--2026-11-01)
closes α–θ for this matrix. Final production source `653ed77` passes 223 non-GPU tests and all
18 local GPU gates; the full web gate passes 2,069 tests and all 48 goldens. A tracked-source
clean build/full regression and final-source affected checks pass. The local portable package
executes Adaptive CPU and Uniform GPU with the baked build-time shader path unavailable.

[Final template evidence](e16-default-workload-evidence.json) records all eight isolated runs.
Balanced waterblock repeats are 41.1431, 41.1858 and 41.0863 seconds; the worst process peak is
184,033,280 bytes. All five corrected bath/pool runs meet 60 seconds / 512 MiB, with converged
outer closures and steady energy defects below 0.1%. Their spatial targets remain honestly
unmet/budget. The initially slow natural-bath bootstrap has measured healthy contraction;
an Adaptive-only 24-step budget reaches the unchanged criterion at iteration 13.

**Waterblock rerun after E18 2D (2026-11-24).** E18 step 2D.6 reran the balanced waterblock under
the corrected single-phase model (`e7-sp-native-1.0.0`: duct-shape friction and `Nu`, thermal
entrance, port losses), because a higher entrance `h` could add outer iterations. Host: Linux
aarch64 (20 cores, GCC 13.3, `dev-linux-gcc` Release), not the i9-13900K above, with other build
lanes running, so the timings are not comparable with the Windows repeats and the protocol's
"after concurrent compilation/tests stop" did not hold. Five fresh processes of
`cryostudio_e16_defaults_test waterblock` (0.5 mm authored policy), each under `/usr/bin/time -v`:
29.8449, 28.3777, 29.4032, 27.9838 and 28.7959 seconds (minimum 27.9838, median 28.7959, spread
1.8611), worst maximum resident set 203,644 KiB (208,531,456 bytes; resident set stands in for the
Windows peak working set, which the test reads only on `_WIN32`). Every run: coupling converged in
24 outer iterations (as on Windows before 2D), solid/fluid transfer discrepancy
`3.43 \times 10^{-13}`, steady energy discrepancy `4.80 \times 10^{-12}`, 23,670 cells on 3
levels, `qualified=1`, the one `E16_RESOLUTION_UNMET` warning as before. Within the 45 s / 512 MiB
envelope on this host; the Windows repeat is outstanding for the owner. Machine-readable rows are
under `e18Step2D6WaterblockRerun` in the [template evidence](e16-default-workload-evidence.json).

Qualified shell/preset creation is active. Packaged GUI checks confirm generic Adaptive
0.25 mm, balanced waterblock Adaptive 0.5 mm and the disclosed Uniform SC template. Existing
authoritative-load behavior and manual override/history remain covered. Detailed live versus
automated coverage, the interrupted supplemental visual step and the 27 disabled shader
freshness checks are disclosed in the status record.
