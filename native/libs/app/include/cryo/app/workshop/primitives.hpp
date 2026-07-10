// ============================================================================================
// cryo/app/workshop/primitives.hpp — PrimitiveSpec tables replacing the R3F JSX part meshes
// (src/ui/workshop/parts/procedural/*.tsx) + CPU tessellators. N8.0 [F] contract; lane V2
// implements src/workshop/primitives.cpp (tables + tessellators + a determinism ctest).
//
// EVERY dimension constant transcribes verbatim from the web procedural meshes (inventory
// §4 is the authored map; the .tsx files are the source of truth):
//   CompressorMesh: BODY_RADIUS 0.09, BODY_HEIGHT 0.22, FOOT_HEIGHT 0.015, FOOT_RADIUS 0.1 —
//     foot cylinder [0.1, 0.1, 0.015, 24]; body cylinder [0.09, 0.09, 0.22, 32]; dome sphere
//     [0.09, 32, 16, 0, 2π, 0, π/2]. Tint on shell; base color --panel-2 #182230.
//   CondenserMesh: 0.28×0.18×0.09 core box; 9 fins box [0.004, 0.18·1.05, 0.09·1.15] spread
//     over WIDTH·0.82.
//   EvaporatorMesh: 0.24×0.12×0.14 core; 3 coil rows cylinder [0.012, 0.012, 0.24·1.05, 16]
//     rotated [0, 0, π/2], spanning HEIGHT·0.6; coil color --accent #53d7f0.
//   ColdPlateMesh: 0.16×0.02×0.1 body COPPER 0xb87333; 5 grooves box [0.16·0.9, 0.004,
//     0.008] COPPER_DARK 0x8a5726 spanning DEPTH·0.7, y-offset H/2 − 0.004/2 + 0.0005.
//   TxvMesh: body box 0.05³; bonnet cylinder [0.014, 0.014, 0.02, 6]; bulb stub cylinder
//     [0.003, 0.003, 0.03, 8] at x 0.018, rotation [0, 0, π/10].
//   CapTubeMesh: 6 torus rings [0.025, 0.0025, 8, 24] rotated [π/2, 0, 0] at y = i·0.006 −
//     span/2, span = 0.006·5; base --muted #7e93a9. (The web is ALREADY a ring stack, not a
//     swept helix — native mirrors the rings exactly; the plan's "helix → polyline" deviation
//     note is therefore moot and recorded as such.)
//   CascadeHxMesh: two cores box [0.18, 0.05, 0.12] at ∓(0.02/2 + 0.05/2) — lower --hot
//     #ff8a3d, upper --accent #53d7f0; band box [0.18·0.5, 0.012, 0.12·0.5]. NO tint
//     (selection emissive only).
//
// Tessellators MUST reproduce three.js@0.185.1 BufferGeometry generators (Cylinder/Sphere/
// Box/Torus) vertex-for-vertex in emission order — deterministic f32 buffers are the byte
// surface --dump-workshop/BMP double-run gates sit on. Transliterate from
// node_modules/three/src/geometries/*.js; positions/normals interleave NOT pinned — the
// DisplayList consumes separate arrays (see MeshBuffers).
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/vec_math.hpp"

namespace cryo::app::workshop {

/// How a primitive resolves its color at draw/dump time.
enum class ColorSource : uint8_t {
  Base,   ///< the part's authored base color (theme constant baked into the table)
  Tint,   ///< live temperature tint (tempToRGB over the loop range; falls back to Base)
  Fixed,  ///< always the table color (coil/groove/band accents)
};

/// One JSX primitive flattened to data. Geometry params mirror the three.js ctor args the
/// web passes; unused params are 0.
struct PrimitiveSpec {
  enum class Geom : uint8_t { Cylinder, Sphere, Box, Torus } geom{Geom::Box};
  /// Cylinder: radiusTop/radiusBottom/height/radialSegments.
  /// Sphere: radius/widthSegments/heightSegments/phiStart/phiLength/thetaStart/thetaLength.
  /// Box: width/height/depth. Torus: radius/tube/radialSegments/tubularSegments.
  double p0{0}, p1{0}, p2{0}, p3{0}, p4{0}, p5{0}, p6{0};
  /// Local placement within the part (position + Euler XYZ rotation as the JSX writes it —
  /// the only non-Y rotations are the fixed coil/ring/bulb rotations, baked here).
  Vec3 position;
  Vec3 rotationXYZ;
  /// 0xRRGGBB base color (theme fallback constants baked verbatim).
  uint32_t color{0xffffff};
  ColorSource colorSource{ColorSource::Base};
};

/// The flattened JSX primitive list for a part kind, in JSX child order (draw/dump order).
const std::vector<PrimitiveSpec>& partPrimitives(PartKind kind);

/// Tessellated triangle mesh, CPU-side; f32 at the GPU boundary by doctrine.
struct MeshBuffers {
  std::vector<float> positions;  ///< xyz triplets
  std::vector<float> normals;    ///< xyz triplets, same count
  std::vector<uint32_t> indices; ///< triangle list
  /// OPTIONAL per-vertex linear rgb triplets (same count as positions when present; empty =
  /// constant white). N8 use: the tube sweep's temperature gradient (tStart→tEnd along the
  /// developed length — the web TubeMesh temp paint; Gate N8's PrintWindow review lists
  /// "tube gradients" explicitly). Part primitives leave it empty (instance rgba carries
  /// their tint). The renderer multiplies vertexColor × instanceRGBA, so both compose.
  std::vector<float> colors;
};

/// Deterministic three.js-order tessellation of one primitive (see header block).
MeshBuffers tessellate(const PrimitiveSpec& spec);

}  // namespace cryo::app::workshop
