# Procedural bath-pot winding correction

2026-10-31. This is a native procedural CAD bug fix discovered by E16's oriented-manifold
validation. It does not authorize healing imported or embedded geometry.

`generateBathPot()` and `generateBathPotMesh()` promised cavity-facing normals in their comments,
but their four inner vertical wall quads pointed away from the cavity. The floor and rim already
had the correct orientation. Consequently the exact edge pairs between those walls and the
horizontal faces had inconsistent directed incidence.

The correction reverses each of the four inner wall quads. A previous quad emitted
`a,b,c,a,c,d`; the corrected quad emits `a,d,c,a,c,b`. Every vertex position, the diagonal joining
`a` and `c`, the physical surface, and every horizontal triangle remain unchanged. The corrected
inner walls point toward positive x at the left cavity wall, negative x at the right wall,
positive y at the front wall and negative y at the back wall.

The legacy Uniform voxelizer ignores these vertical triangles in its z-ray crossings. The new
regression reconstructs the exact old quad emissions and compares them with each corrected
generator at 2 mm Uniform voxel size. Both produce identical occupancy, solid counts, grid shape,
origin and warning presence. The unchanged masks and boundary geometry preserve the inputs to
Uniform conduction; the full existing bath/voxel regression battery remains the integration
check of record. No numerical golden was regenerated for this fix.

Adaptive preparation now accepts the corrected generated pot after exact edge conformity.
Legacy embedded meshes containing the old inconsistent winding still refuse Adaptive with an
orientation diagnostic. Preparation does not identify a mesh by fingerprint and silently repair
it, and the general imported-input orientation checks remain strict.

Separately, exact collinear T-junction normalization conforms the generated SamplePlate and
BathPot cap/side tessellations. It subdivides triangle edges at existing vertices and triangulates
the resulting convex polygons using those same vertices. It neither moves vertices nor closes
gaps, and it preserves original triangle IDs for diagnostics. Near-coincident vertices and open
edges remain explicit failures. Tests confirm generated SamplePlate, Waterblock and the corrected
BathPot prepare successfully; these examples alone do not close the broader CAD topology gate.
