# E16 adaptive CAD geometry candidate

2026-10-31. This records the implemented geometry adapter in
`native/libs/plate/{include/cryo/plate,src}/adaptive_geometry.*` and its isolated
`plate::adaptive_geometry` checks. It describes a qualification candidate, not an arbitrary-CAD
certificate. The E16 β geometry gate and all dependent [F] gates remain open pending the complete
native battery, representative physical comparisons, resource evidence and adversarial review.
The current status ledger remains the authority for gate closure.

## Representation and choice

The adapter validates authored triangle surfaces, creates a balanced cubic dyadic partition,
then classifies each leaf centre as void or one solid owner. The thermal domain consists of
whole Cartesian bricks with physical rectangular face patches, including coarse/fine patches.
It has no cut-cell volume fractions, clipped solid centroids or curved embedded thermal faces.
The original CAD remains immutable and separately identified. The full partition and owner mask
remain available for cavity and port classification; extracting active solid leaves does not
create a uniform-grid temperature facade.

The padded root cube is anchored to the first body's bounding-box minimum. Its origin is snapped
down by minimum-target steps to cover the union, and its span is a power-of-two multiple of that
target. Padding is classified void. This keeps authored geometry in place while avoiding thin
plate aspect ratios throughout the hierarchy. Physical refinement regions and temperature-driven
requests can refine the same partition independently of display sampling. Dyadic target rounding
and face balance are defined in [the partition contract](e16-adaptive-mesh.md).

Whole-cell geometry was selected as the first reviewable candidate because closed brick moments,
face patches and owner adjacency can be validated independently of the coolant closures. The
hybrid diffusion operator uses those actual brick faces; its consistency and conservation checks
are described in [the diffusion design](e16-adaptive-diffusion.md). This choice leaves geometric
boundary-position and volume error to refinement. A corrected exchange measure does not remove
those errors or turn the representation into a body-fitted mesh.

## Validation, normalization and refinement

Vertices are welded only when their supplied float32 coordinates are exactly equal. Input must
be finite, nondegenerate, closed and consistently oriented, with two oppositely directed uses of
each edge and a connected manifold fan at each vertex. Nonadjacent surface intersections and
invalid winding refuse preparation. Each body is validated separately, so coincident contact
surfaces are not concatenated into one nonmanifold triangle soup.

Native procedural meshes can contain tessellation T-junctions: an existing CAD vertex lies
exactly on another triangle's edge. Normalization inserts those existing, exactly collinear
vertices into the incident edge tessellations and triangulates the resulting planar polygon.
It moves no point, closes no opening, merges no nearby vertices and changes no physical surface.
Diagnostics retain original triangle IDs. This is surface-preserving conformity, not a tolerance
weld or imported-CAD repair. The separately authorized
[BathPot winding correction](e16-bath-pot-winding.md) fixes the native generator itself; legacy
embedded meshes with that invalid winding are still refused by Adaptive.

A deterministic triangle BVH supplies bounded triangle/box queries. Triangle/AABB overlap uses
separating axes, as described in Akenine-Möller's primary paper
[Fast 3D Triangle-Box Overlap Testing](https://fileadmin.cs.lth.se/cs/Personal/Tomas_Akenine-Moller/pubs/tribox.pdf).
The implementation uses conservative floating-point predicates and extended intermediates; it
does not claim an exact-arithmetic CAD kernel. Leaf-centre classification casts alternative
deterministic ray directions at the same physical point. It never jitters that point across a
thin wall. Two unambiguous rays must agree; unresolved hits or invalid winding refuse.

Surface intersections normally request the minimum target. An exact axis-aligned surface
already on a leaf boundary does not need that refinement. The callback skips its surface request
only when every entire intersected triangle is axis-coplanar on a leaf boundary. The coincidence
allowance is capped by four float32 coordinate ULPs and 64 float32 epsilons times the local axis
width, with a small double-roundoff term. The cap is local, rather than a tolerance growing with
distance from the world origin. Interior sheets and nonaligned or curved facets still request
the minimum target. Explicit physical refinement regions can still refine an aligned boundary.
Component, cavity, contact and Euler checks remain enabled after this optimization.

Logical bath seals also supply a physical refinement request. A flat open rim can already be
represented exactly while a coarse void leaf at its mouth has its centre below the authored
seal collar. The centre-mask flood-fill would then leak through that leaf even after a smaller
minimum target was requested elsewhere. The seal request clips its declared bounds to the CAD
bounds and targets half the narrowest clipped collar dimension, subject to the current minimum.
It refines no padding above the CAD, consumes the explicit physical-request budget, and does not
change centre-mask or rectangular-floor admission rules. Independent procedural tests recover
23.04 mL for the dry-ice pot and 14.112 mL for the LN2/Novec/water pot geometry, together with
their floor-plus-four-wall submerged areas. The actual 15 mL dry-ice fixture reaches a liquid
height of 12.5104167 mm above the base without a false overfill warning.

The isolated aligned-unit-box test uses eight leaves even with a much finer minimum target.
The procedural five-cavity sample uses 7,183 partition leaves with maximum size 8 mm and minimum
size 1 mm; changing only the minimum to 0.25 mm gives the identical partition fingerprint.
All 28,800 legacy 1 mm occupancy probes agree in that fixture. This test-only comparison does
not put a uniform raster in the Adaptive preparation path. The aligned 8 mm plate, 2 mm source
and 1 mm IHS fixture uses 9,304 partition leaves, 4,368 active leaves and 96,560 triangle queries
at a 0.25 mm minimum. These are geometry counts, not timing or accuracy claims.

## Topology and real contact

At the finest realized leaves, disconnected intersecting sheets and a wholly enclosed subcell
shell produce explicit unresolved diagnostics rather than disappearing or joining silently.
Connected solid and enclosed-void component counts are checked against the oriented CAD shells.
Those counts alone do not detect a vanished through-hole. Therefore each owner's whole-cell
boundary is also constructed as a conforming rectangle complex on the exact dyadic lattice.
Coarse/fine edges are split at existing boundary vertices, every edge must have two boundary-face
incidences, and its Euler characteristic `\chi=V-E+F` must match the validated triangulated CAD.
The narrow offset through-tunnel regression exercises a genus loss that leaves one solid
component and zero enclosed cavities, and requires preservation or explicit refusal.

This establishes agreement of tested component counts and a global topological invariant. It
does not establish isotopy, the position or identity of every handle, port accessibility, minimum
feature separation, or preservation of two local changes whose global invariants cancel.
Successful checks must not be presented as an arbitrary-CAD topology certificate.

The current multi-body subset requires disjoint body-AABB interiors. Positive AABB overlap is
explicitly refused as unsupported interlocking geometry; it is not reported as proven material
interference. Plane touching is supported only when each actual cross-owner face patch is fully
covered by coplanar CAD triangles on both owners. Bounded BVH queries and rectangle clipping
measure that coverage. The capped float32 quantization allowance does not authorize bridging a
physical gap: the two owners' stored CAD plane coordinates must first be exactly equal. Only
that common plane may be compared with a nearby dyadic grid plane using the allowance. Translated
regressions accept exact contact at 1.5 m, refuse a one-float32-ULP gap, and refuse a one-ULP
positive interior overlap. A pyramid tip touching a plane refuses instead of becoming finite-area contact;
partially covered and nonaligned contact patches can also refuse at the minimum target. Fully
covered aligned box contacts pass. Contact conductance remains a thermal input on this accepted
area, not a consequence inferred from a bounding box.

## CAD-normal exchange measure

Raw staircase area is unsuitable as Euclidean wetted area. For a locally planar unit CAD normal,
the staircase area in coordinate direction d approaches
`A_d \approx A_{\mathrm{CAD}}|n_d|`; summing those raw areas approaches a taxicab measure.
The candidate instead assigns each accepted solid/void patch
`A_{\mathrm{ex},d}=A_{\mathrm{grid},d}|n_d|`.
For a locally resolved plane this gives
`\sum_d A_{\mathrm{ex},d}\approx A_{\mathrm{CAD}}\sum_d n_d^2=A_{\mathrm{CAD}}`.
This elementary planar argument motivates the model; it is not a convergence proof at corners,
strong curvature, changing nearest facets or unresolved surface offsets.

An owner-specific nearest-triangle BVH query provides the oriented CAD unit normal. Incompatible
equally near normals refuse with physical-region and triangle diagnostics. A zero normal component
gives zero exchange area and an adiabatic thermal patch. No artificial positive area is inserted.
`AdaptivePlatePatch.exchangeArea` carries the modeled measure separately from the geometric face
area. The HMM operator retains the latter for its moments and local energy. Scalar and coolant
closures use `h_{\mathrm{grid}}=h A_{\mathrm{ex}}/A_{\mathrm{grid}}`, so their Robin energy exchanges
the modeled area without changing the brick geometry. Source and accepted material-contact areas
are not silently replaced by this wall-exchange correction.

The swept, piecewise-planar square-channel fixture compares modeled wall area with the actual
Euclidean triangle area, including orientation groups and fixed physical axial bins. At 1, 0.5
and 0.25 mm, the unshifted total errors are 0.581%, 0.0457% and 0.0457%; worst-bin errors are
13.67%, 6.05% and 2.92%. A 0.1 mm internal-feature offset gives total errors 0.0065%, 0.0457% and
0.962%, and worst-bin errors 13.67%, 4.88% and 3.97%. Global cancellation is visibly nonmonotone.
The candidate fixture envelopes are 5% total, 25% orientation-group and 20% bin error, with
coarse-to-fine worst-bin improvement. They are not universal engineering tolerances. An exactly
ambiguous 0.125 mm offset at a 0.25 mm target explicitly refuses. Three-phase coolant energy
ledgers are tested separately; matching an area total does not establish a local heat-transfer
coefficient or a thermal convergence order.

## Bounded resources and remaining release evidence

Preparation has deterministic operation and allocation-related limits; it does not change its
answer according to measured elapsed time or available RAM.

| Limit | Current default / meaning |
| --- | --- |
| Input or normalized triangles | 200,000 |
| Independent solids | 256 |
| Physical refinement regions | 8,192 |
| Charged triangle queries | 20,000,000 |
| Whole-cell topology faces | 1,000,000 |
| Topology edge visits, including repeated incidence | 4,000,000 |
| Requested partition leaves | `AdaptiveDiscretizationPolicy.maxCells`, default 600,000 |
| Partition depth | 20; otherwise explicit unresolved/budget failure |

Budgets include normalization and geometry/topology work rather than only accepted solid cells.
Cancellation, allocation failure and budget exhaustion return structured failures with no
publishable partial partition or occupancy mask. These caps bound work counts; they are not a
complete peak-byte estimate for the BVH, topology maps, thermal matrix, retained refinement
levels or exported JSON. The diffusion solver has separate DOF/nonzero/iteration limits.

Hardware-specific wall-time and process-memory acceptance budgets are not established by these
unit tests. The local host reports an Intel Core i9-13900K, 24 cores / 32 logical processors and
51,351,650,304 bytes of OS-visible physical memory (`Win32_Processor` / `Win32_ComputerSystem`,
2026-10-31). This identifies the development host, not an accepted runtime or RAM limit.
The representative benchmark record must identify CPU, RAM, compiler/build flags,
executable and input identities, end-to-end timing scope, sampled-memory method, accepted limits,
and both successful and refused requests before η can close. The
[Uniform baseline](e16-baseline-workloads.md) is an observation, not an accepted resource budget.
The proposed, still provisional envelope is a 5-second median and 512 MiB whole-process memory
for the three named steady workloads: scalar-cooled plate, channel plate and component/contact
plate, on this i9-13900K host. It becomes acceptance evidence only after repeated, frozen-build
end-to-end runs with explicit input identities and measurement scope. It is not yet an accepted
capacity guarantee and must not be obtained by weakening numerical targets.
The development observation of roughly 10.4 seconds and 1.38 GB for a pre-optimization sample
Auto run included JSON and ended at a finer-level budget refusal; it must not be used as a
post-optimization measurement or an Adaptive speedup claim. The aligned-flat optimization
requires a new independently recorded run.

## Cut-cell alternative and scope

A cut-cell method would represent boundary position and solid volume more directly. The
[AMReX embedded-boundary documentation](https://amrex-codes.github.io/amrex/docs_html/EB.html)
describes a separate geometric database built from implicit geometry or STL. Berger's primary
[embedded-boundary project description](https://cs.nyu.edu/~berger/embedbdry/embedbdry.html)
describes retaining cut-cell volumes, face centroids and intersecting surface triangles, and
identifies discretization near irregular cut cells as a central difficulty. Adopting such a
representation here would require independently qualified clipping, disconnected fragments,
face apertures, interface/contact integration and an operator consistent with those moments.
The present brick HMM validation cannot simply be reused unchanged. No cut-cell prototype has
been implemented or benchmarked in this work. The explicit-time small-cell CFL difficulty in
that literature is not evidence that an implicit thermal formulation is impossible.

Whole cells plus CAD-normal exchange remain the selected candidate for a bounded qualification
subset, with explicit refusals where the geometry contract cannot be met. Broader concave
interlocking assemblies, arbitrary multi-fragment cells, general curved contacts, topology
certification and universal curved-wall accuracy remain outside that claim. Refinement studies
must assess volume, temperature, local exchange and physical outputs as well as total area.
Neither successful toy geometries nor an end-to-end solve alone closes those requirements.
