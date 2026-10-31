# E16 adaptive Cartesian partition prototype

Implementation note, 2026-10-31. This records the geometry-independent partition primitive in
`native/libs/conduction/include/cryo/adaptive_mesh.hpp` and `src/adaptive_mesh.cpp`. It does not
close the E16 β geometry/topology gate or qualify an adaptive thermal solve.

## Representation and requests

The input domain is one finite, axis-aligned rectangular box in world metres. Each split divides
all three axes at their dyadic midpoint, producing eight children. An affine map from the unit
cube gives Cartesian bricks with the domain's aspect ratio; a nonsquare domain does not produce
cubic cells. Rotation, independent axis refinement and curved boundaries are not represented.

The global target and each physical refinement region constrain the longest cell edge. A region
has an entity identity, a world-coordinate box and a target size. Any positive-volume overlap
with a leaf applies its target; mere boundary touching does not. The tightest overlapping target
wins. Requests do not carry leaf indices, and duplicate/equivalent region ordering does not change
a completed mesh. Equal-target budget diagnostics choose a stable lexical entity identity.

`minCellSize` is the finest permitted **requested target**, rather than a lower bound on realized
edge lengths. Dyadic subdivision rounds downward: a unit cube with both target limits set to
0.3 m produces bricks with 0.25 m edges. The implementation supports at most 20 subdivision
levels. Unsupported target/depth combinations are refused; realized sizes must be reported
separately from requested targets.

After target refinement, face neighbours are balanced to differ by at most one level. This is
face 2:1 balance; there is no edge/corner balance guarantee. Stable depth-first traversal uses
x-fastest child order. Physical outer endpoints are preserved exactly, and nonrepresentable
volumes or face areas are refused.

## Exchange geometry and identity

Each interior physical patch appears once, directed from its owner cell toward its positive-axis
neighbour. Coarse/fine interfaces contain several patches. Exterior patches have no neighbour and
an outward axis direction. A patch carries its area and world centre, while a leaf carries its
actual bounds, volume, level and dyadic coordinates. The primitive supplies geometry for a later
discrete operator; it does not assign conductivity, temperature, source power or coolant physics.

The versioned `cartesian-tree-v1` fingerprint includes world-domain coordinates and the ordered
leaf hierarchy. It is a deterministic mesh identity, not a cryptographic guarantee, physical
assignment identity or authorization to rebind revised geometry. Moving the domain changes its
fingerprint even when connectivity is preserved.

## Resources, cancellation and refusal

`maxCells` is a fixed leaf-count budget. Subdivision and balancing both count against it. A
budget failure does not retry at a coarser resolution or substitute Uniform/manual. Invalid
policy, nonrepresentable geometry, allocation failure and cancellation return no publishable
cells, faces or fingerprint. The previous completed application result remains the caller's
responsibility.

Cancellation is checked between refinement/balancing passes and during face construction. It is
execution control, not an adaptive stopping criterion. Callback observation cannot alter the
identity of a completed mesh. There is no measured cancellation-latency or peak-memory guarantee;
one refinement pass scans leaves against all regions, and intermediate tree/face storage consumes
memory beyond the leaf budget. End-to-end resource qualification remains outstanding.

## Verified scope and remaining work

The local `adaptive_mesh_test.cpp` executable checks uniform and multilevel partitions, disjoint
leaf interiors, domain volume accounting, complete per-cell side coverage, signed area-vector
closure, exterior area, coarse/fine patch geometry, face 2:1 balance, local target satisfaction,
repeatability, equivalent region order, translation, dyadic target rounding, fixed budgets,
invalid policies, pathological floating-point geometry and cancellation without publication.
These checks verify a closed-box partition and its exchange geometry.

The primitive does **not** classify STL interiors, intersect triangles, create cut cells, detect
thin walls/gaps, preserve disconnected material fragments, resolve contact ownership, identify
ports, or certify CAD topology. A box refinement region is not evidence that any contained
physical feature was resolved. There is no preparation preview integrated with authored CAD,
no adaptive conduction operator, and no supported adaptive plate simulation supplied by this
primitive. Geometry classification and its adversarial offset/rotation cases remain separate
β work; conservation and consistency of a thermal operator remain γ work.
