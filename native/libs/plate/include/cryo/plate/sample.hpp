// ============================================================================================
// cryo/plate/sample.hpp — sample-plate mesh generator (1:1 port of src/engine/plate/sample.ts).
//
// generateSamplePlate(): the 5-bore reference cold plate the validation ledger and the module
// goldens are built on. makeBoxMesh(): an axis-aligned box as 12 triangles (36 f32) — the
// primitive generateSamplePlate composes. Vertex/triangle emission order is load-bearing for
// voxel parity (the winding and vertex order feed the signed-crossing rasterizer verbatim).
// ============================================================================================
#pragma once

#include <array>

#include "cryo/types.hpp"  // TriangleMesh

namespace cryo::plate {

using V3 = std::array<double, 3>;

/// The reference sample plate (meters). Deterministic, argument-free.
cryo::TriangleMesh generateSamplePlate();

/// E8/α Gate-α rig: the memo §2.3 Threadripper cold plate — 88×72×8 mm with SIX channels (same
/// section/topology/emission order as generateSamplePlate). Reproduces the memo's
/// generateChanneledPlate(0.088, 0.072, …) byte-for-byte. 1:1 port of sample.ts.
cryo::TriangleMesh generateThreadripperPlate();

/// Axis-aligned box [min,max] as a closed triangle soup (12 triangles), meters.
cryo::TriangleMesh makeBoxMesh(const V3& min, const V3& max);

/// The sample plate plus a fully detached solid island (a standalone box past the plate's x end).
/// In internalChannels mode the island has no wetted face, so its component is excluded from the
/// solve — the topology that exercises ISOLATED_SOLID / POWER_DROPPED (case plate-e1-detached-solid).
cryo::TriangleMesh generateSamplePlateDetached();

/// The E7α bath POT (1:1 port of sample.ts generateBathPot): a 40x40x24 mm copper block with a
/// 28x28 mm interior cavity carved from the top to a 6 mm floor (6 mm walls). The die bolts to the
/// exterior base; coolant fills the OPEN-top interior cavity (bath solves seal the rim so it
/// classifies VOID_INTERNAL, D-E7-18). Vertex/triangle order is load-bearing for voxel parity.
cryo::TriangleMesh generateBathPot();

/// Parametric bath POT (E7δ preset generator, D-E7-16; 1:1 port of sample.ts generateBathPotMesh).
/// Outer px x py x pz block, wall-thick sides, floor-thick base, cavity carved from the top. The
/// caller seals the rim so the interior classifies VOID_INTERNAL. generateBathPot stays frozen for
/// the α goldens. Vertex/triangle order is load-bearing for voxel parity.
cryo::TriangleMesh generateBathPotMesh(double px, double py, double pz, double wall, double floor);

/// Parametric single straight-through-channel WATERBLOCK (E7δ preset generator, D-E7-16; Q-E7-3
/// v1; 1:1 port of sample.ts generateWaterblockMesh). An x×y×z copper slab with ONE channel bored
/// along x (width chW, centered in y, z ∈ [chZ0, chZ1]), inset from both x-ends (x ∈ [chX0, chX1])
/// so the channel is a fully ENCLOSED VOID_INTERNAL cavity fed through two ports. Vertex/triangle
/// order is load-bearing for voxel parity.
cryo::TriangleMesh generateWaterblockMesh(double x, double y, double z, double chW, double chX0,
                                          double chX1, double chZ0, double chZ1);

}  // namespace cryo::plate
