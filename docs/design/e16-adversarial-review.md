# E16 final adversarial review — 2026-10-31 / 2026-11-01

Scope: independent review of the integrated α compatibility seams, γ physical-patch operator,
ζ fixed-mesh transient/replay, and the pool/cycle seams they consume. This supplements the
geometry/channel review and live workflow audit; it does not replace them. No [F] checkbox is
closed by this report. Findings below distinguish reproduced defects, explicit capability limits,
and acceptance evidence still needed for the selected release matrix.

## Findings and dispositions

| Severity | Counterexample / consequence | Disposition and evidence |
| --- | --- | --- |
| P1 | Per-cell-side boundary area and first moments can agree while rectangles overlap and leave holes. On a unit side, rectangles with tangential intervals `[0,.75]` / `[.25,1]` and common other interval `[1/6,5/6]` each have area .5. Their total area and centroid match the side, but they do not tile it. HMM consistency/SPD arguments cannot rely on those moments alone. | Fixed: strict pairwise positive tangential-overlap rejection precedes local assembly; bounded side incidence makes this inexpensive. Regression is in `adaptive_diffusion_test.cpp`; existing exact tilings, tiny physical patches and affine tests remain accepted. Root subsequently rebuilt/passed the focused operator suite. |
| P1 | A face-sized boundary replacement retained for every transient step makes the default-sized schedule grow with faces times steps, independently of the frame budget. A 1.2-million-face, 10,000-step schedule can retain hundreds of GB. | Fixed: `DiffusionNeumannProgram` retains one normalized footprint and endpoint scalar powers per source. The plate stores dt-only steps and one frozen base boundary. Generic schedule payload is checked before the owned replay snapshot; plate program/step payload is estimated before allocation and subtracted from the frame budget. Expanded schedules also have a deterministic cap. Compact/expanded field, flux, ledger and replay bytes agree in a fixture; a 512-cell, 100-step case fits the exact linear payload cap. |
| P1 | Coupled cycle/inverse searches previously had no scoped cancellation through their run cache. A cancelled worker could continue geometry/probe work and produce a late physical candidate. | Fixed: public defaulted callback after `auxProps`, run-cache checkpoints between stages, callback through geometry/pool/HMM, and a final checkpoint before return. Cancellation emits `E16_CANCELLED` without a candidate field. Tests exercise zero-property pre-cancel, cancellation before preparation, cancellation after one real pool solve, and an unaffected subsequent independently scoped run. One current cycle Newton solve or property-table build remains atomic; cancellation is cooperative rather than a hard real-time deadline. |
| P2 | Finite hostile property columns can overflow derived CHF; finite poured volume times density can overflow reported bath mass. A property-shape check alone does not establish representability of derived readouts. | Fixed: finite derived CHF, inventory and pool-duty checks; malformed physical-area/mask rejection; publication refuses incomplete/nonrepresentable pool readouts. Regressions cover finite extreme saturation columns, huge finite poured volume, and typed HMM resource failure. |
| P1, fixed; final resource disposition below | Flat-axis geometry optimization left the dry-ice mouth at a coarse cell whose center lies below the fractional logical seal. Flood classification connected the real cavity to exterior padding and retained only a thin rim component (floor 14 mm, .736 mL) instead of the authored 23.04 mL cavity with 6 mm floor. Natural-bath floor admission correctly refused; nucleate modes could otherwise solve a wrong wetted mask. | Geometry agent reproduced all requested minima giving the same wrong component, then verified local clipped seal-collar refinement restores 23.04 mL, the strict rectangular floor and 12.5104167 mm level for 15 mL. Bounded clipped seal refinement and a sealed-to-exterior/connected-reservoir admission guard are integrated. Independent multi-fluid cavity volume/wetted-area checks and the actual-pot regression pass; unresolved coarse natural/nucleate baths cannot claim Ready or publish a field. Final isolated actual-template runs are recorded below. |
| P2 | Runtime method policy could be lost by explicit allowlists, preset replacement, document patching, or standalone lowering. A policy mismatch could be hidden by an input-versus-lower comparison that omitted the field. | Fixed in α: canonical input includes policy iff present; authoritatively loaded absence clears prior policy; presets reset to absent legacy Uniform; app history and lowering share the strict schema; unknown document siblings survive patching. Tests cover malformed/future objects, integral-number spellings, mode/undo/reopen/lower and inactive manual resolution. |
| P1, fixed and qualified | The actual automatic default sample retained only its 2 mm completed level because the refined 1 mm solve reached the recursive CG stopping criterion but failed the true-residual check. Honest refusal prevented false success. | Fixed in `efc6802`: deterministic true-residual replacement/restart within the original iteration budget. Final controlled repeats complete four levels with TargetMet, median 3,537.745 ms and worst 389,390,336-byte process peak; canonical outputs replay identically. Full final native/clean regression and numerical references pass. Earlier coarse-only/exploratory timings are historical rather than acceptance evidence. |
| P2 | A small recursive CG residual can hide a larger residual of the actually published solution. Likewise, shared-face flux assigned by sign would make conservation tests tautological. | Integrated operator independently recomputes the true free-equation residual before success, and each cell side evaluates its flux from its own local energy. Existing operator tests reconstruct the published unknown vector and independently measure residual/balances. These checks do not establish spatial convergence by themselves. |

A further publication review found finite hostile contact/conductivity/temperature inputs could overflow derived junction/flux/resistance observables. The publication section now validates input field arrays and all derived physical observables before returning success; `plate::adaptive_publication` provides counterexamples. The five focused physics tests, including the new publication and actual-transient seed-refusal regressions, passed on 2026-11-01 (1.42 seconds).

The actual seven-preset worker check exposed two concrete default-creation admission gaps:
Novec's documented unavailable/unconsumed vapor cp is zero and was over-rejected; the dry-ice
pot's strict floor-plane admission stopped at the coarse level before a finer representation
could be attempted. The Novec zero-cp validator fix passed its actual worker rerun. Dry-ice refused after the initial retry fix; the subsequent physical-seal collar fix passed isolated actual-pot and multi-fluid cavity/wetted-area checks, with actual worker/resource reruns still required.
Five other presets returned complete physical fields with unmet/budget evidence, not TargetMet.
Channel and R404A pool timings require a separate resource/default-adoption disposition. See
[e16-transient-coupled-qualification.md](e16-transient-coupled-qualification.md).

No unfixed numerical defect is asserted from an unexecuted hypothetical. Resource budgets are
payload/DOF/step limits, not a promise that total process peak RAM equals the retained-frame budget:
assembly, mesh, current solve, publication and owned snapshots coexist. Peak process memory must
come from η measurements. Allocation-failure catches and deterministic budget tests are distinct
from exhaustive allocator fault injection.

## Supported matrix checked in source

These are implemented subsets, subject to geometry admission and executable qualification in the
status ledger. They are not authorization to combine every row arbitrarily.

| Surface | Implemented boundary | Explicit limits |
| --- | --- | --- |
| α documents | Optional version-1 Uniform/Adaptive schema; absent means legacy Uniform; inactive manual size/policy retained; strict safe-integer budgets; native v5 read/preserve/save and web preservation/refusal | Future/malformed policy refuses; native Adaptive does not become a web Uniform solve. Content fingerprints are provenance, not authority to rebind assignments. |
| γ solids | CPU HMM physical cells/traces, heterogeneous scalar conductivity, exact finite rectangle patch splitting/power allocation, material/contact interfaces, supported source bodies, engine-owned physical observables | No arbitrary tensor conductivity, cut-cell fragments, automatic CAD repair or CFD claim. TEC refuses. Source-body pool/bath and source-body inverse compositions refuse. IHS is the explicit supported slab adapter, not a general arbitrary assembly import. |
| γ/δ geometry | Deterministic geometry/solution refinement, explicit physical volumes/areas, independent source and shared-interface accounting, CAD-normal exchange-area correction | Whole-cell stair-step boundary placement remains an approximation. Normal-corrected area does not make the geometry cut-cell exact. Near-tangent/unresolved topology and budget exhaustion must remain explicit. A completed level and a small algebraic residual are not proof of resolution convergence. |
| ε channels | Physical void/port ownership, SP/TP/SC closures for the admitted channel geometry; fixed-mesh station evaluation and cycle-coupled prescribed-level flooded pool | Curved admission is bounded by an unambiguous inward shell, simple convex sections, monotone swept path with qualified tangent/area variation, and fixed query budgets. Arbitrary branched pockets are not covered. Cycle-coupled Adaptive excludes charge inverse, jet, channel, bath, source-body, IHS and TEC compositions. Fixed-mesh coupled searches report NotChecked, never thermal resolution convergence. |
| Pool/bath | Prescribed-level flooded Cooper closure; nucleate bath; open IPA natural convection using the shared correlations; physical clipped wet area and sealed-cavity volume | Pool/bath source bodies, IHS and TEC refuse; flooded charge inverse and jet refuse. Natural-convection bath requires one rectangular horizontal cavity floor. Correlation applicability warnings and nonconverged outer-closure audits remain visible. |
| ζ actual plate orchestration | One fixed adaptive mesh, authored cell capacities, steady initial seed, endpoint rectangle-power programs, uniform-h and frozen prescribed pool/bath boundary closures, independent interval energy ledger | Dynamic inventory/boil-off, evolving pool closure, experimental gamma posture, channel/source-body/IHS/TEC transients refuse. Generic heterogeneous-capacity tests do not enable these plate compositions. No dynamic regridding or energy-transfer claim. |
| ζ replay | Immutable owned mesh/schedule/programs; exact re-solve from a completed keyframe; seed is a real physical steady solve; run/frame content identity and UI job scope remain separate | No interpolation masquerades as a solved field. No uniform-grid surrogate vector is published. Cancellation exposes complete steps only. Content identity is deterministic provenance; separate sequence/revision guards prevent late UI publication. |
| Execution | Deterministic CPU adaptive solver and bounded resource checks; legacy Uniform path remains available | No adaptive GPU acceleration or thread-speedup claim. Existing Uniform GPU gates qualify that path only. |

## Acceptance evidence and remaining gate scope

The relevant kickoff criteria are separate: preservation, conservation, consistency, spatial error,
time error, physical-model applicability, resources and usability cannot certify each other.

| Gate | Evidence available to this reviewer | Evidence not earned by this report |
| --- | --- | --- |
| α [F] | Strict schema/persistence/history/lowering/refusal tests; absence contracts; canonical input policy; scoped job model and stale-publication tests | Final combined regression evidence after the last integration edits, physical-assignment/live workflow audit and the release capability inventory must be reconciled by the owner. Earlier increment results are historical rather than a final-tree certificate. |
| γ [F] | Independent slab/contact/localized-source checks, affine/MMS/operator tests, true residual, independent side fluxes, overlap counterexample and resource failures. Root reports a three-level annulus study plus localized and high-contrast/contact verification. | This report did not independently rerun every root analytical fixture or qualify every imported geometry. The annulus finest radial-rise error reported by root is 1.27828%; do not imply it passes a 1% target without a recorded applicable target/disposition. GCI is not established by three levels alone. |
| ζ [F] | Lumped backward-Euler recurrence; separate dt refinement against a semidiscrete slab mode; heterogeneous capacities; complete-step energy accounting; actual plate frozen-pool/bath replay; compact/expanded byte agreement; resource/cancel refusals | The new space-only continuous slab comparison passed its focused local run; the exact tested scope is recorded below. These numerical tests do not physically validate coolant correlations or enable dynamic pool/channel/body transient modes. |
| η [F] | Deterministic payload/DOF/step caps and cancellation paths are implemented; representative benchmarking and package work are owned by root | Accepted workload budgets, measured complete pipeline costs/peak memory, clean package and dependency/license evidence require the final η record. No default promotion follows from a successful small numerical test. |
| θ [F] | Worker-scoped cancellation/revision identities and immutable physical replay contract are implemented; UI owner is verifying direct CAD load manipulation and result workflows | The simple/curved/multi-body task matrix, direct drag/context/undo journey, stale cancel/edit/rerun, compare/export/save/reopen and numerical-display review need live evidence. Source coverage is not a substitute for those journeys. |

The space-only transient study keeps a small fixed timestep while refining the spatial mesh and
compares against the continuous sine-slab decay `T(x,t)=\sin(\pi x)\exp(-\pi^2 t)`.
The time-only study holds the mesh fixed and compares against the semidiscrete decay. This
separation prevents a favorable cancellation of time and space errors from serving as acceptance.

## Commands and observed evidence

Toolchain: GCC/w64devkit at `C:/cryo-toolchain`, existing local build
`native/build/dev-w64devkit`; no cloud run or publish was initiated.

- Targeted rebuild: `ninja -C native/build/dev-w64devkit plate_adaptive_pool_test adaptive_transient_test plate_adaptive_transient_test coupled_adaptive_test` passed after derived-property/resource/cancellation fixes.
- `ctest --test-dir native/build/dev-w64devkit -R '^(cpu::adaptive_transient|plate::adaptive_transient|plate::adaptive_pool|coupled::adaptive)$' --output-on-failure`: 4/4 passed, 2.57 seconds. This run includes compact-program and hostile-property regressions; it precedes the new space-only slab test.
- Subsequent `ninja -C native/build/dev-w64devkit adaptive_transient_test` and `ctest --test-dir native/build/dev-w64devkit -R '^cpu::adaptive_transient$' --output-on-failure` passed, 0.08 seconds, including the independent space-only slab study at 8/64/512 cells and fixed 40 steps of 0.25 ms.
- `git diff --check` on this review's coupled/conduction/transient source edits passed. Git emitted the existing line-ending conversion advisory for `coupled.cpp`; no whitespace error was reported.

Final integration/full regression, benchmark/package evidence and live acceptance are recorded in
[e16-adaptive-cartesian-status.md](e16-adaptive-cartesian-status.md). Keep this report's test scope
and those later results distinguishable when completing the gate ledger.

## Later UI and numerical follow-up — 2026-11-01

The UI agent executed the actual Ctrl+S path after the missing shortcut was added. An active
wattage draft was changed to 201.25 W and Ctrl+S pressed without Enter; the existing file
contained that exact value. Subsequent mode/source edits saved without a dialog and survived
close/reopen through `--open`, preserving Adaptive/manual settings and both 201.25 W / 30 W
sources. This is agent-reported live evidence, not a simulated shortcut/unit-test claim.

The latest five focused physics tests passed in 1.42 seconds: generic adaptive transient,
publication, pool, actual plate transient and coupled adaptive. The publication fixture explicitly
sets physical cooling and returns immediately if its primitive solve fails, preventing test
continuation into an invalid field. The guards reject finite-overflow junction/flux/resistance
observables and propagate seed publication refusal through actual transient orchestration.

The later 30-iteration SC worker case still failed outer convergence. A fresh .5 mm Balanced
trial also failed outer convergence and the proposed 30-second channel budget, despite a tiny
solid/fluid energy defect. It must not be promoted as an Adaptive default from that evidence.
Waterblock .5 mm converged in 24 iterations at 29.2228 seconds / 184,401,920 bytes peak in a
fresh process; its small time margin still needs final policy/repeat review. Four fresh prescribed
pool/bath runs met their scoped 60-second / 1 GiB resource candidate but retained their actual
unmet/budget and physical-model applicability warnings. Full values and frozen-binary identity
are in the qualification document; none earns TargetMet by passing a resource test.

The later seal-collar diagnosis supersedes the apparently successful bath resource observations
as qualification evidence for the physical wetted mask: numerical completion and small energy
defect do not prove that the intended cavity was sealed. The previous timings/hashes remain
historical observations. Use the corrected physical-cavity regression and new actual-template
runs before admitting bath defaults. No floor-plane/area tolerance was relaxed to hide this issue.

Before final fresh repeats, the engineering creation policy was narrowed: new waterblock uses
explicit Balanced .5 mm, while new SC templates remain explicit Uniform with an operating-point
qualification notice (no general SC engine refusal). Generic eligible creation remains .25 mm.
The shared app-tier creation method API and authoritative-load tests prevent this decision from
changing existing documents. Named final envelopes are 45 seconds / 512 MiB for waterblock,
60 seconds / 512 MiB for bath/pool, and the existing 5 seconds / 512 MiB E0 set. Final coupling,
corrected-mask, repeated-resource, regression and live evidence remain necessary for adoption.

With the correct dry-ice cavity, the default 12-step natural-convection bootstrap budget missed
the .05 K wall criterion at .0524757 K. The observer history demonstrated monotone healthy
contraction and stable 30 W duty; an Adaptive-only 24-step cap converged at iteration 13 and
.0262385 K without changing wall/duty tolerances or the Uniform cap. Nominal preset qualification
now explicitly requires the OuterCHT convergence audit and .1% steady energy for all bath/pool
cases, preventing a best-iterate `ok` field from passing that default gate.

## Final review disposition

The final independent source/scope sweep found no remaining blocker in the declared release
matrix. It identified one verification gap: the localized-source mean check did not separately
establish the proposed finite-area peak target. A test-only independent nine-subrectangle cosine
reference now closes it: the two finest offset errors are 0.141129% / 0.189342% against the
unchanged 5% criterion, with reference truncation below 0.000461%. The rebuilt focused test passes
after the full native battery; no production numerical source changed for this supplement.

Final source `653ed77` passes all 223 non-GPU and 18 GPU checks, final web correctness passes,
and the tracked-source clean build, affected final-source checks, isolated resource evidence and
portable execution proof pass. Qualified creation/CPU disclosure has packaged GUI evidence.
The [status ledger](e16-adaptive-cartesian-status.md#final-αθ-gate-disposition--2026-11-01)
reconciles these results and closes the gates. Earlier "pending" entries in this review are
dated intermediate boundaries, superseded by that disposition and its explicit scope limits.

## Final disposition within the admitted default matrix

The corrected-mask and diagnosed natural-convection implementation passed the final isolated
worker runs. Five fresh bath/pool cases converged their actual OuterCHT audit, met .1% steady
energy and stayed within the pre-recorded 60-second / 512 MiB envelope. Three fresh Balanced
waterblock runs converged in 24 iterations, met independent .1% solid/fluid and steady-energy
criteria and stayed within 45 seconds / 512 MiB (41.0863–41.1858 seconds; peak at most
184,033,280 bytes). Root explicitly reserved the CPU for these observations. Exact-image and
per-log hashes and all values are in the qualification document and its referenced summary.

The sealed-cavity P1 and the nominal natural-coupling budget finding are fixed with physical and
numerical regressions, not by relaxing geometric or convergence tolerances. The supercritical
nominal operating point remains unqualified and is intentionally excluded from Adaptive default
adoption; this is a disclosed supported-matrix boundary, not a hidden fallback. TEC and jet remain
explicit Uniform defaults. No unresolved reproduced correctness defect remains in this review's
admitted α/γ/ζ/prescribed-pool subset. This does not qualify arbitrary CAD, dynamic pool/channel/body
transients, every coolant operating point, or a universal .2 K spatial error bound.

All nominal final runs honestly retained unmet/budget spatial evidence; none was relabeled
TargetMet. Package, final-tree combined regressions and the full live θ workflow are owned by
the main acceptance ledger. This review does not independently close those [F] gates.

Committed machine-readable evidence: [e16-default-workload-evidence.json](e16-default-workload-evidence.json). It binds the exact frozen image and log hashes, relevant source hashes, measurement scope, pre-recorded budgets and all eight qualified outcomes. It contains repository-relative paths only and no machine or user name. Final combined gates and package acceptance remain owned by the main status ledger.
