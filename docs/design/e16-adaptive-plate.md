# E16 integrated adaptive plate — implementation and verification

Implementation and qualification, 2026-11-01. Gate disposition is recorded in the status ledger. The selected
production direction remains Adaptive with explicit Uniform/manual recovery; absent mode retains
legacy Uniform arithmetic. The new execution path does not allocate a synthetic uniform field.

The composition root is `native/libs/plate/src/adaptive_plate.cpp`. It validates independent
solids, builds a padded cubic adaptive partition, extracts active leaves, retains the void graph,
and assigns conductivity, actual cell capacity, sources and interfaces in physical coordinates.
Geometry limitations remain those in `adaptive_geometry.hpp`: whole cells, closed oriented
manifold surfaces, conservative refusals for unresolved sheets/gaps and overlapping body bounds.
Exact subdivision at existing collinear triangle-edge vertices preserves the authored surface;
it does not heal near-coincident imported vertices or repair inconsistent winding.

Rectangular Neumann loads subdivide boundary patches at their authored edges. A subcell source
therefore acts on its physical finite footprint rather than the entire leaf face. Missing or
partial footprints refuse. Body heat regions intersect actual cell volumes, preserve all watts,
and refuse overlaps and oversubscribed power. Contact interfaces split traces and apply the
authored resistance in the matrix. Per-source junctions and per-body temperatures are engine
observables; adaptive clients never re-create them by walking voxel indices.

The active solid field contains cell temperatures, engine heat-flux reconstruction and each
patch's independently evaluated trace and heat rate on both sides. Legacy `grid`, `solid` and
`T` storage stays empty on this opted-in path. Canonical JSON exports the actual leaves, patches,
policy, fingerprints, resolution levels and solver provenance. Image sampling is display work.

## Independent numerical checks

`plate::adaptive_plate` uses an analytical one-dimensional slab, an independently calculated
contact drop, repeated public-dispatch solves, assignment failures, and a finite-source cosine
series with insulated lateral walls and uniform Robin cooling on the opposite plane. The latter
is independent of HMM assembly and the uniform voxel solver.

For cosine mode indices `m` and `n`, use `\lambda=\sqrt{(m\pi/L_x)^2+(n\pi/L_y)^2}`.
The mode's bottom-temperature/flux resistance is
`R_{mn}=\frac{1+[h/(k\lambda)]\tanh(\lambda H)}{k\lambda\tanh(\lambda H)+h}`;
the constant mode uses `R_{00}=H/k+1/h`. Integrating each cosine over both the authored source
and its observation footprint gives the footprint-average temperature rise. The test compares
256 and 384 modes per axis to bound truncation below 0.01% of the rise.

Executed focused Release test, GCC 16.1.0, strict floating-point contraction disabled:

| Source x offset | Requested surface target | Active cells | Relative source-mean rise error | Relative finite-area peak rise error |
| --- | --- | --- | --- | --- |
| 0 mm | 2 mm | 128 | 4.8368% | 3.43267% |
| 0 mm | 1 mm | 1,024 | 1.85124% | 0.636353% |
| 0 mm | 0.5 mm | 8,192 | 0.585146% | 0.141129% |
| 0.35 mm | 2 mm | 128 | 4.89819% | 3.48258% |
| 0.35 mm | 1 mm | 1,024 | 1.73676% | 0.747874% |
| 0.35 mm | 0.5 mm | 8,192 | 0.557136% | 0.189342% |

The 16 × 16 × 4 mm slab uses conductivity 100 W/(m K), cooling coefficient 1,000 W/(m² K),
and a 10 W, 4 × 5 mm source. Geometry and source dimensions stay fixed through refinement.
The numerical study requests refinement over the physical solid, leaving padded void coarse.
This holds the spatial sequence fixed after the resolved-flat-surface optimization. The second sequence moves the source inside the fixed slab, rather than translating the entire
grid with its bounding box. The finest tested mean meets the proposed 2% criterion. This does
not certify arbitrary peak temperatures, curved geometry, coolant correlations or real devices.
The independently summed outward heat is checked to 0.00001 W in these cases.

The finite-area peak is explicitly the maximum of the nine mean rises on equal subrectangles
in a fixed three-by-three partition of the source footprint. The independent series uses the
source cosine average multiplied by each observation-subrectangle cosine average; it does not
reuse the source-average square for a different observation region. Numerically, every actual
source boundary patch is clipped against each physical observation rectangle and its solved
trace temperature is weighted by that intersection area. Coverage of each rectangle is checked.
The hottest of these nine means is compared with the corresponding analytical maximum, rather
than with a cell-centre or singular mathematical point maximum.

The analytical finite-area peak rises are approximately 50.5530 K and 50.3497 K at the two
offsets. The largest 256-versus-384-mode observation difference is below 0.000461% of the peak
rise, materially below the tested 5% finite-area target. Both finest results pass that unchanged
target. This additional strict isolated test run passed against the final production libraries;
it changes test/reference calculations only and does not change the solver or published peak
definition. It supplements, rather than retroactively enlarges, earlier full-regression runs.

A separate annulus uses 64-sided inner/outer CAD shells, inner Robin cooling, insulated end/outer
walls and one watt of uniform volume generation. Its circular radial analytical solution is
independent of both solvers. Inner radius 2 mm, outer radius 4 mm, length 8 mm, conductivity
390 W/(m K) and coefficient 1,000 W/(m² K) give nonsingular outer peak-rise errors of 5.85861%,
1.37006% and 1.27863% at requested 1, 0.5 and 0.25 mm targets (320, 1,824 and 8,128 leaves).
The polygonal reference's volume/area discrepancy is below 0.2%. The finest result meets the
qualified 2% radial peak-rise criterion and the kickoff's 5% nonsingular peak criterion; it
does not establish a universal 1% curved-wall claim. The finest pair is not used to infer an
asymptotic order or extrapolated error bar.

## Resolution and resource semantics

Geometry targets refine independently of thermal gradients. Outer passes also mark physical
boxes with changing reconstructed gradients; constant affine gradients do not trigger these
marks. Marks are stable-sorted, bounded and clipped to the next requested minimum. Every earlier
physical box and its tightest requested size persist through later passes. Reaching the 8,192
physical-request cap reports a resource stop instead of dropping lower-priority requests. Their
kelvin-valued activity indicator is recorded separately from inter-level temperature change.
It is not an a-posteriori error bound.

The workflow target requires at least three distinct completed levels, two consecutive
temperature changes within the authored tolerance, consistent signed trends, stable physical
topology/observable identities, and two stable wetted-area changes. Temperature change
includes each source mean/peak and body mean/peak/mating temperature as well as global aggregates.
Oscillatory sequences cannot pass just because both absolute changes are small. A tiny tie band
only absorbs floating-point noise; it is not an error estimate. This is empirical resolution
evidence; no Richardson order or GCI is inferred. Exhausted limits, unresolved geometry,
failed solves and cancellation remain distinct and retain only completed prior levels.

The first CPU implementation budgets cells, traces and sparse entries separately. It currently
supports at most 20 outer passes, 2 million cell/trace unknowns and 40 million sparse entries;
these are allocation guards, not accepted interactive performance budgets. Allocation failures
refuse explicitly. The latest complete field is stored before allocating indicators/history,
and survives a later allocation exception. Fields are amended only before publication and only
under unique ownership; retained application results remain immutable. Performance and packaging
evidence belongs to phase η, separately from these deterministic allocation guards.

## Executed integration checks

The first focused integration build passed
`cpu::adaptive_mesh`, `cpu::adaptive_diffusion`, `cpu::adaptive_transient`,
`plate::adaptive_plate`, and `plate::adaptive_transient`: five tests, no failures, 0.35 seconds.
That early run does not cover later additions. On final production source `653ed77`, the full
native non-GPU battery passed all 223 tests in 109.91 seconds, followed by all 18 local GPU gates
in 26.48 seconds. The tracked-source clean build had also passed all 241 enabled native tests
at `c167041`; final-source affected checks passed separately. The later test-only finite-area
peak supplement was rebuilt and `plate::adaptive_plate` passed in 2.67 seconds. No production
numerical source changed for that supplement.

## Amendment, 2026-11-24 (E17 1D.8, [F] ruling 51)

Two changes to "Resolution and resource semantics" above, and the algorithm version
`adaptive-hmm-0.1.2` for both.

The tie band of the trend test is now `\max(10^{-8},\ 0.01\,T_{tol})` kelvin, in place of
`\min(10^{-8},\ 10^{-6}\,T_{tol})`, where `T_{tol}` is the temperature tolerance. A reversal
between three levels counts as oscillation only when both of its legs exceed 1% of the target.
This amends "Oscillatory sequences cannot pass just because both absolute changes are small" and
E16's record that oscillation cannot earn TargetMet, for reversals with a leg under 1% of the
target only: a reversal whose legs both exceed 1% of the target still fails, as before. The band is
still not an error estimate. The reversals it now absorbs on the default bath templates were 0.46
and 0.05 mK, against an outer-loop wall residual of 0.026 K on `dry-ice-pot`. The magnitude test,
the three-level rule, the distinct-mesh rule and the wetted-area test with its own band are
unchanged.

The adaptive policy has an optional `markingFraction`, above 0 and at most 1, absent meaning 1. A
box is marked for refinement when its activity indicator exceeds `f_{mark}\,T_{tol}`, where
`f_{mark}` is the marking fraction; the levels are still assessed against `T_{tol}`. With the key
absent, marking uses the tolerance as before and the fingerprint is unchanged; the levels and
field are those of the tree before unless the tie band above now meets the target at an earlier
level, which stops the march there. Marking at the target let refinement stall once the indicator fell under it, so that
a small last step showed the stall and not convergence; marking at half of it removes that on the
four bath templates, which author 0.5 with a 0.125 mm minimum cell and 5 passes. It is a fraction
and not a second tolerance in kelvin so that it stays below the target when the tolerance is
edited. It is not the default for every Adaptive run: on the 404a template marking at half the
target reaches the request budget at 1 mm and returns a coarser field. The measured first runs are
in the 1D.8 entry of [the E17 status ledger](e17-document-workflow-status.md).

## Amendment, 2026-12-08 (E17 1D.12, [F] ruling 63)

One change to "Resolution and resource semantics" above, and the algorithm version
`adaptive-hmm-0.1.3` for it.

"Reaching the 8,192 physical-request cap reports a resource stop" now holds for a level above the
floor only. On the level built with the policy's minimum cell size (the floor level, the last one
a run builds) a marked cell makes a request only if the mesher would split it for that request.
The test is `exceedsTarget` of `cryo/adaptive_mesh.hpp`, the one `buildMesh` applies to every
leaf. A cell that is already at the floor makes no request, so it is not stored and not counted
in `levels[].markedCells`. A run whose latest completed level is the floor level ends with its
Resolution assessment: the target met, or `E16_RESOLUTION_UNMET` with its reason. It no longer
ends with `E16_RESOURCE_LIMIT` for requests that no further level could use. On a level above the
floor nothing changes: every earlier box and its tightest requested size persist, and reaching
the cap there is still a resource stop.

What does not change is the mesh, the temperatures and the warnings of a run that completed
before with the cap untouched. Ten cases were compared as whole canonical dumps, before and
after; only the version string and the values of `markedCells` differ. The measurement is in the
1D.12 entry of [the E17 status ledger](e17-document-workflow-status.md).
