// ============================================================================================
// workshop/primitives.cpp — PrimitiveSpec tables (V2): a DOUBLE-precision, statement-for-
// statement transliteration of the JSX primitive lists in src/ui/workshop/parts/procedural/
// *.tsx (CompressorMesh, CondenserMesh, EvaporatorMesh, ColdPlateMesh, TxvMesh, CapTubeMesh,
// CascadeHxMesh) + the three.js@0.185.1 CPU tessellators (Cylinder/Sphere/Box/Torus
// BufferGeometry generators, vertex-for-vertex, transliterated from
// node_modules/three/src/geometries/*.js). See primitives.hpp for the contract's per-part
// dimension/color inventory.
//
// ColorSource classification rule (primitives.hpp): a primitive is Tint when the .tsx calls
// applyTint() on the material object that primitive's <mesh> uses (materials are shared
// across sibling primitives in three parts — CompressorMesh body+dome share shellMat, TxvMesh
// body+bonnet share bodyMat — so BOTH siblings tint together); Fixed when its material is
// never tinted and its base color is one of the six named "accent" family constants (--accent,
// --accent-2, --muted, --hot, COPPER, COPPER_DARK); else Base (never tinted, --panel-2/--border
// tone — --panel-2 only appears on Tint primitives in practice, so Base in this table means
// --border).
// ============================================================================================
#include "cryo/app/workshop/primitives.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace cryo::app::workshop {

namespace {

// JS Math.PI bit pattern (matches compile_test.cpp's kPi convention). kTwoPi is computed as
// kPi * 2.0 — an exact double operation (multiply-by-2 is a bit shift) — to bit-match the web's
// runtime `Math.PI * 2` default-argument expressions rather than an independently-rounded
// literal.
constexpr double kPi = 3.141592653589793;
constexpr double kTwoPi = kPi * 2.0;

// Theme fallback colors, baked verbatim from the cssColor(name, fallback) calls the procedural
// meshes make (src/ui/workshop/materials/index.ts cssColor: `document` is undefined in a
// headless/native context exactly like SSR/node tests, so the FALLBACK is the resolved value —
// there is no theme/DOM to consult). --border (0x24344a) is used by three fixed decorative
// sub-elements (CompressorMesh foot, TxvMesh bulb line, CascadeHxMesh band) but is absent from
// the contract header's fallback-color list; verified directly against the three .tsx sources
// (authoritative per doctrine) and recorded here + in the lane deviations.
constexpr uint32_t kPanel2 = 0x182230;      // --panel-2
constexpr uint32_t kAccent = 0x53d7f0;      // --accent
constexpr uint32_t kMuted = 0x7e93a9;       // --muted
constexpr uint32_t kHot = 0xff8a3d;         // --hot
constexpr uint32_t kBorder = 0x24344a;      // --border (see note above)
constexpr uint32_t kCopper = 0xb87333;      // COPPER (ColdPlateMesh, not a theme var)
constexpr uint32_t kCopperDark = 0x8a5726;  // COPPER_DARK (ColdPlateMesh, not a theme var)
// --accent-2 (0xb08d57, in the contract's fallback list) is not used by any of the seven
// procedural part meshes — it colors TubeMesh.tsx's routed-tube material, an R-lane concern
// outside partPrimitives(). No primitive below uses it; recorded as a deviation (informational).

using Geom = PrimitiveSpec::Geom;

PrimitiveSpec cylinder(double radiusTop, double radiusBottom, double height,
                       double radialSegments, Vec3 position, Vec3 rotationXYZ, uint32_t color,
                       ColorSource src) {
  PrimitiveSpec s;
  s.geom = Geom::Cylinder;
  s.p0 = radiusTop;
  s.p1 = radiusBottom;
  s.p2 = height;
  s.p3 = radialSegments;
  s.position = position;
  s.rotationXYZ = rotationXYZ;
  s.color = color;
  s.colorSource = src;
  return s;
}

PrimitiveSpec sphere(double radius, double widthSegments, double heightSegments, double phiStart,
                     double phiLength, double thetaStart, double thetaLength, Vec3 position,
                     Vec3 rotationXYZ, uint32_t color, ColorSource src) {
  PrimitiveSpec s;
  s.geom = Geom::Sphere;
  s.p0 = radius;
  s.p1 = widthSegments;
  s.p2 = heightSegments;
  s.p3 = phiStart;
  s.p4 = phiLength;
  s.p5 = thetaStart;
  s.p6 = thetaLength;
  s.position = position;
  s.rotationXYZ = rotationXYZ;
  s.color = color;
  s.colorSource = src;
  return s;
}

PrimitiveSpec box(double width, double height, double depth, Vec3 position, Vec3 rotationXYZ,
                  uint32_t color, ColorSource src) {
  PrimitiveSpec s;
  s.geom = Geom::Box;
  s.p0 = width;
  s.p1 = height;
  s.p2 = depth;
  s.position = position;
  s.rotationXYZ = rotationXYZ;
  s.color = color;
  s.colorSource = src;
  return s;
}

PrimitiveSpec torus(double radius, double tube, double radialSegments, double tubularSegments,
                    Vec3 position, Vec3 rotationXYZ, uint32_t color, ColorSource src) {
  PrimitiveSpec s;
  s.geom = Geom::Torus;
  s.p0 = radius;
  s.p1 = tube;
  s.p2 = radialSegments;
  s.p3 = tubularSegments;
  s.position = position;
  s.rotationXYZ = rotationXYZ;
  s.color = color;
  s.colorSource = src;
  return s;
}

// ---- CompressorMesh.tsx ----------------------------------------------------------------------
std::vector<PrimitiveSpec> buildCompressor() {
  constexpr double kBodyRadius = 0.09;
  constexpr double kBodyHeight = 0.22;
  constexpr double kFootHeight = 0.015;
  constexpr double kFootRadius = 0.1;
  std::vector<PrimitiveSpec> v;
  // foot ring — footMat (--border), never tinted.
  v.push_back(cylinder(kFootRadius, kFootRadius, kFootHeight, 24, Vec3(0, kFootHeight / 2, 0),
                        Vec3(0, 0, 0), kBorder, ColorSource::Base));
  // body shell — shellMat (--panel-2), applyTint'd.
  v.push_back(cylinder(kBodyRadius, kBodyRadius, kBodyHeight, 32,
                        Vec3(0, kFootHeight + kBodyHeight / 2, 0), Vec3(0, 0, 0), kPanel2,
                        ColorSource::Tint));
  // dome cap — shares shellMat, so it tints too.
  v.push_back(sphere(kBodyRadius, 32, 16, 0, kTwoPi, 0, kPi / 2,
                      Vec3(0, kFootHeight + kBodyHeight, 0), Vec3(0, 0, 0), kPanel2,
                      ColorSource::Tint));
  return v;
}

// ---- CondenserMesh.tsx ------------------------------------------------------------------------
std::vector<PrimitiveSpec> buildCondenser() {
  constexpr double kWidth = 0.28;
  constexpr double kHeight = 0.18;
  constexpr double kDepth = 0.09;
  constexpr int kFinCount = 9;
  constexpr double kFinThickness = 0.004;
  std::vector<PrimitiveSpec> v;
  // core box — coreMat (--panel-2), applyTint'd.
  v.push_back(box(kWidth, kHeight, kDepth, Vec3(0, 0, 0), Vec3(0, 0, 0), kPanel2,
                  ColorSource::Tint));
  // fin stack — finMat (--muted), never tinted.
  const double span = kWidth * 0.82;
  for (int i = 0; i < kFinCount; ++i) {
    const double t = (kFinCount == 1) ? 0.5 : static_cast<double>(i) / (kFinCount - 1);
    const double x = (t - 0.5) * span;
    v.push_back(box(kFinThickness, kHeight * 1.05, kDepth * 1.15, Vec3(x, 0, 0), Vec3(0, 0, 0),
                    kMuted, ColorSource::Fixed));
  }
  return v;
}

// ---- EvaporatorMesh.tsx -----------------------------------------------------------------------
std::vector<PrimitiveSpec> buildEvaporator() {
  constexpr double kWidth = 0.24;
  constexpr double kHeight = 0.12;
  constexpr double kDepth = 0.14;
  constexpr int kCoilRows = 3;
  constexpr double kCoilRadius = 0.012;
  std::vector<PrimitiveSpec> v;
  // fin-stack core — coreMat (--panel-2), applyTint'd.
  v.push_back(box(kWidth, kHeight, kDepth, Vec3(0, 0, 0), Vec3(0, 0, 0), kPanel2,
                  ColorSource::Tint));
  // coil-pass tube rows — coilMat (--accent), never tinted.
  const double span = kHeight * 0.6;
  for (int i = 0; i < kCoilRows; ++i) {
    const double t = (kCoilRows == 1) ? 0.5 : static_cast<double>(i) / (kCoilRows - 1);
    const double y = (t - 0.5) * span;
    v.push_back(cylinder(kCoilRadius, kCoilRadius, kWidth * 1.05, 16, Vec3(0, y, 0),
                          Vec3(0, 0, kPi / 2), kAccent, ColorSource::Fixed));
  }
  return v;
}

// ---- ColdPlateMesh.tsx ------------------------------------------------------------------------
std::vector<PrimitiveSpec> buildColdplate() {
  constexpr double kWidth = 0.16;
  constexpr double kHeight = 0.02;
  constexpr double kDepth = 0.1;
  constexpr int kGrooveCount = 5;
  constexpr double kGrooveWidth = 0.008;
  constexpr double kGrooveDepth = 0.004;
  std::vector<PrimitiveSpec> v;
  // body — bodyMat (COPPER), applyTint'd.
  v.push_back(box(kWidth, kHeight, kDepth, Vec3(0, 0, 0), Vec3(0, 0, 0), kCopper,
                  ColorSource::Tint));
  // channel grooves — grooveMat (COPPER_DARK), never tinted.
  const double span = kDepth * 0.7;
  for (int i = 0; i < kGrooveCount; ++i) {
    const double t = (kGrooveCount == 1) ? 0.5 : static_cast<double>(i) / (kGrooveCount - 1);
    const double z = (t - 0.5) * span;
    v.push_back(box(kWidth * 0.9, kGrooveDepth, kGrooveWidth,
                    Vec3(0, kHeight / 2 - kGrooveDepth / 2 + 0.0005, z), Vec3(0, 0, 0),
                    kCopperDark, ColorSource::Fixed));
  }
  return v;
}

// ---- TxvMesh.tsx ------------------------------------------------------------------------------
std::vector<PrimitiveSpec> buildTxv() {
  constexpr double kBodySize = 0.05;
  constexpr double kBonnetRadius = 0.014;
  constexpr double kBonnetHeight = 0.02;
  constexpr double kBulbLineRadius = 0.003;
  constexpr double kBulbLineHeight = 0.03;
  std::vector<PrimitiveSpec> v;
  // valve body — bodyMat (--muted), applyTint'd.
  v.push_back(box(kBodySize, kBodySize, kBodySize, Vec3(0, 0, 0), Vec3(0, 0, 0), kMuted,
                  ColorSource::Tint));
  // bonnet nub — SHARES bodyMat (same material object in the .tsx), so it tints too.
  v.push_back(cylinder(kBonnetRadius, kBonnetRadius, kBonnetHeight, 6,
                        Vec3(0, kBodySize / 2 + kBonnetHeight / 2, 0), Vec3(0, 0, 0), kMuted,
                        ColorSource::Tint));
  // sensing-bulb capillary stub — lineMat (--border), never tinted.
  v.push_back(cylinder(kBulbLineRadius, kBulbLineRadius, kBulbLineHeight, 8,
                        Vec3(0.018, kBodySize / 2 + kBonnetHeight + kBulbLineHeight / 2, 0),
                        Vec3(0, 0, kPi / 10), kBorder, ColorSource::Base));
  return v;
}

// ---- CapTubeMesh.tsx --------------------------------------------------------------------------
std::vector<PrimitiveSpec> buildCaptube() {
  constexpr double kCoilRadius = 0.025;
  constexpr double kTubeRadius = 0.0025;
  constexpr int kLoopCount = 6;
  constexpr double kLoopPitch = 0.006;
  std::vector<PrimitiveSpec> v;
  // ring stack — single tubeMat (--muted) shared by every ring, applyTint'd.
  const double span = kLoopPitch * (kLoopCount - 1);
  for (int i = 0; i < kLoopCount; ++i) {
    const double y = i * kLoopPitch - span / 2;
    v.push_back(torus(kCoilRadius, kTubeRadius, 8, 24, Vec3(0, y, 0), Vec3(kPi / 2, 0, 0), kMuted,
                      ColorSource::Tint));
  }
  return v;
}

// ---- CascadeHxMesh.tsx ------------------------------------------------------------------------
std::vector<PrimitiveSpec> buildCascadehx() {
  constexpr double kCoreWidth = 0.18;
  constexpr double kCoreHeight = 0.05;
  constexpr double kCoreDepth = 0.12;
  constexpr double kCoreGap = 0.02;
  constexpr double kBandHeight = 0.012;
  const double lowerY = -(kCoreGap / 2 + kCoreHeight / 2);
  const double upperY = kCoreGap / 2 + kCoreHeight / 2;
  std::vector<PrimitiveSpec> v;
  // lower core — hotMat (--hot). NO applyTint call anywhere in this file (selection-only).
  v.push_back(box(kCoreWidth, kCoreHeight, kCoreDepth, Vec3(0, lowerY, 0), Vec3(0, 0, 0), kHot,
                  ColorSource::Fixed));
  // coupling band — bandMat (--border).
  v.push_back(box(kCoreWidth * 0.5, kBandHeight, kCoreDepth * 0.5, Vec3(0, 0, 0), Vec3(0, 0, 0),
                  kBorder, ColorSource::Base));
  // upper core — coldMat (--accent).
  v.push_back(box(kCoreWidth, kCoreHeight, kCoreDepth, Vec3(0, upperY, 0), Vec3(0, 0, 0), kAccent,
                  ColorSource::Fixed));
  return v;
}

}  // namespace

const std::vector<PrimitiveSpec>& partPrimitives(PartKind kind) {
  static const std::vector<PrimitiveSpec> kCompressor = buildCompressor();
  static const std::vector<PrimitiveSpec> kCondenser = buildCondenser();
  static const std::vector<PrimitiveSpec> kEvaporator = buildEvaporator();
  static const std::vector<PrimitiveSpec> kColdplate = buildColdplate();
  static const std::vector<PrimitiveSpec> kTxv = buildTxv();
  static const std::vector<PrimitiveSpec> kCaptube = buildCaptube();
  static const std::vector<PrimitiveSpec> kCascadehx = buildCascadehx();
  switch (kind) {
    case PartKind::Compressor: return kCompressor;
    case PartKind::Condenser: return kCondenser;
    case PartKind::Evaporator: return kEvaporator;
    case PartKind::Coldplate: return kColdplate;
    case PartKind::Txv: return kTxv;
    case PartKind::Captube: return kCaptube;
    case PartKind::Cascadehx: return kCascadehx;
  }
  return kCompressor;
}

// ================================================================================================
// Tessellators — three.js@0.185.1 BufferGeometry generators, transliterated vertex-for-vertex
// from node_modules/three/src/geometries/{Cylinder,Sphere,Box,Torus}Geometry.js. Only the
// positions/normals/indices are reproduced (uv/groups are skipped per the contract — the
// DisplayList never consumes them). Every one of our .tsx call sites passes only the leading
// ctor args the PrimitiveSpec table stores; the trailing three.js defaults those calls never
// override (Cylinder heightSegments=1/openEnded=false/thetaStart=0/thetaLength=2π; Torus
// arc=2π/thetaStart=0/thetaLength=2π) are baked in below rather than added to PrimitiveSpec,
// since the contract's p0..p6 layout has no slot for them and no primitive ever varies them.
// ================================================================================================

namespace {

// three.js Vector3.normalize() semantics (zero vector stays zero) via the shared Vec3 kernel —
// reuses vec_math.hpp instead of re-deriving the same normalize/cross logic (repo convention).
void pushVertex(MeshBuffers& out, double x, double y, double z) {
  out.positions.push_back(static_cast<float>(x));
  out.positions.push_back(static_cast<float>(y));
  out.positions.push_back(static_cast<float>(z));
}

void pushNormal(MeshBuffers& out, double x, double y, double z) {
  out.normals.push_back(static_cast<float>(x));
  out.normals.push_back(static_cast<float>(y));
  out.normals.push_back(static_cast<float>(z));
}

// CylinderGeometry.js generateTorso() + generateCap(), heightSegments=1/openEnded=false/
// thetaStart=0/thetaLength=2π (the only configuration any of our seven meshes uses).
void tessellateCylinder(const PrimitiveSpec& spec, MeshBuffers& out) {
  const double radiusTop = spec.p0;
  const double radiusBottom = spec.p1;
  const double height = spec.p2;
  const int radialSegments = static_cast<int>(std::floor(spec.p3));
  constexpr int kHeightSegments = 1;
  constexpr double kThetaStart = 0.0;
  const double thetaLength = kTwoPi;
  const double halfHeight = height / 2.0;

  int index = 0;

  // generateTorso()
  {
    const double slope = (radiusBottom - radiusTop) / height;
    std::vector<std::vector<uint32_t>> indexArray;
    for (int y = 0; y <= kHeightSegments; ++y) {
      std::vector<uint32_t> indexRow;
      const double v = static_cast<double>(y) / kHeightSegments;
      const double radius = v * (radiusBottom - radiusTop) + radiusTop;
      for (int x = 0; x <= radialSegments; ++x) {
        const double u = static_cast<double>(x) / radialSegments;
        const double theta = u * thetaLength + kThetaStart;
        const double sinTheta = std::sin(theta);
        const double cosTheta = std::cos(theta);
        pushVertex(out, radius * sinTheta, -v * height + halfHeight, radius * cosTheta);
        Vec3 normal;
        normal.set(sinTheta, slope, cosTheta).normalize();
        pushNormal(out, normal.x, normal.y, normal.z);
        indexRow.push_back(static_cast<uint32_t>(index++));
      }
      indexArray.push_back(std::move(indexRow));
    }
    for (int x = 0; x < radialSegments; ++x) {
      for (int y = 0; y < kHeightSegments; ++y) {
        const uint32_t a = indexArray[static_cast<size_t>(y)][static_cast<size_t>(x)];
        const uint32_t b = indexArray[static_cast<size_t>(y + 1)][static_cast<size_t>(x)];
        const uint32_t c = indexArray[static_cast<size_t>(y + 1)][static_cast<size_t>(x + 1)];
        const uint32_t d = indexArray[static_cast<size_t>(y)][static_cast<size_t>(x + 1)];
        if (radiusTop > 0 || y != 0) {
          out.indices.push_back(a);
          out.indices.push_back(b);
          out.indices.push_back(d);
        }
        if (radiusBottom > 0 || y != kHeightSegments - 1) {
          out.indices.push_back(b);
          out.indices.push_back(c);
          out.indices.push_back(d);
        }
      }
    }
  }

  // generateCap(top)
  auto generateCap = [&](bool top) {
    const uint32_t centerIndexStart = static_cast<uint32_t>(index);
    const double radius = top ? radiusTop : radiusBottom;
    const double sign = top ? 1.0 : -1.0;
    for (int x = 1; x <= radialSegments; ++x) {
      pushVertex(out, 0.0, halfHeight * sign, 0.0);
      pushNormal(out, 0.0, sign, 0.0);
      ++index;
    }
    const uint32_t centerIndexEnd = static_cast<uint32_t>(index);
    for (int x = 0; x <= radialSegments; ++x) {
      const double u = static_cast<double>(x) / radialSegments;
      const double theta = u * thetaLength + kThetaStart;
      const double cosTheta = std::cos(theta);
      const double sinTheta = std::sin(theta);
      pushVertex(out, radius * sinTheta, halfHeight * sign, radius * cosTheta);
      pushNormal(out, 0.0, sign, 0.0);
      ++index;
    }
    for (int x = 0; x < radialSegments; ++x) {
      const uint32_t c = centerIndexStart + static_cast<uint32_t>(x);
      const uint32_t i = centerIndexEnd + static_cast<uint32_t>(x);
      if (top) {
        out.indices.push_back(i);
        out.indices.push_back(i + 1);
        out.indices.push_back(c);
      } else {
        out.indices.push_back(i + 1);
        out.indices.push_back(i);
        out.indices.push_back(c);
      }
    }
  };
  if (radiusTop > 0) generateCap(true);
  if (radiusBottom > 0) generateCap(false);
}

// SphereGeometry.js constructor body.
void tessellateSphere(const PrimitiveSpec& spec, MeshBuffers& out) {
  const double radius = spec.p0;
  const int widthSegments = std::max(3, static_cast<int>(std::floor(spec.p1)));
  const int heightSegments = std::max(2, static_cast<int>(std::floor(spec.p2)));
  const double phiStart = spec.p3;
  const double phiLength = spec.p4;
  const double thetaStart = spec.p5;
  const double thetaLength = spec.p6;
  const double thetaEnd = std::min(thetaStart + thetaLength, kPi);

  int index = 0;
  std::vector<std::vector<uint32_t>> grid;
  for (int iy = 0; iy <= heightSegments; ++iy) {
    std::vector<uint32_t> verticesRow;
    const double v = static_cast<double>(iy) / heightSegments;
    const double theta = thetaStart + v * thetaLength;
    const double y = radius * std::cos(theta);
    const double ringRadius = std::sqrt(radius * radius - y * y);
    for (int ix = 0; ix <= widthSegments; ++ix) {
      const double u = static_cast<double>(ix) / widthSegments;
      const double phi = phiStart + u * phiLength;
      const double vx = -ringRadius * std::cos(phi);
      const double vy = y;
      const double vz = ringRadius * std::sin(phi);
      pushVertex(out, vx, vy, vz);
      Vec3 normal(vx, vy, vz);
      normal.normalize();
      pushNormal(out, normal.x, normal.y, normal.z);
      verticesRow.push_back(static_cast<uint32_t>(index++));
    }
    grid.push_back(std::move(verticesRow));
  }

  for (int iy = 0; iy < heightSegments; ++iy) {
    for (int ix = 0; ix < widthSegments; ++ix) {
      const uint32_t a = grid[static_cast<size_t>(iy)][static_cast<size_t>(ix + 1)];
      const uint32_t b = grid[static_cast<size_t>(iy)][static_cast<size_t>(ix)];
      const uint32_t c = grid[static_cast<size_t>(iy + 1)][static_cast<size_t>(ix)];
      const uint32_t d = grid[static_cast<size_t>(iy + 1)][static_cast<size_t>(ix + 1)];
      if (iy != 0 || thetaStart > 0) {
        out.indices.push_back(a);
        out.indices.push_back(b);
        out.indices.push_back(d);
      }
      if (iy != heightSegments - 1 || thetaEnd < kPi) {
        out.indices.push_back(b);
        out.indices.push_back(c);
        out.indices.push_back(d);
      }
    }
  }
}

// BoxGeometry.js constructor body, specialized to widthSegments=heightSegments=depthSegments=1
// (the only configuration any of our seven meshes uses — no primitive passes segment args).
// u/v/w are axis indices (0=x,1=y,2=z) standing in for three.js's string-indexed Vector3
// component assignment (`vector[u] = ...`), so buildPlane stays the same six-call shape as the
// source instead of six hand-unrolled faces.
void tessellateBox(const PrimitiveSpec& spec, MeshBuffers& out) {
  const double width = spec.p0;
  const double height = spec.p1;
  const double depth = spec.p2;
  int numberOfVertices = 0;

  auto buildPlane = [&](int u, int v, int w, double udir, double vdir, double planeWidth,
                        double planeHeight, double planeDepth) {
    constexpr int kGridX = 1;
    constexpr int kGridY = 1;
    const double segmentWidth = planeWidth / kGridX;
    const double segmentHeight = planeHeight / kGridY;
    const double widthHalf = planeWidth / 2.0;
    const double heightHalf = planeHeight / 2.0;
    const double depthHalf = planeDepth / 2.0;
    constexpr int kGridX1 = kGridX + 1;
    constexpr int kGridY1 = kGridY + 1;
    int vertexCounter = 0;
    for (int iy = 0; iy < kGridY1; ++iy) {
      const double y = iy * segmentHeight - heightHalf;
      for (int ix = 0; ix < kGridX1; ++ix) {
        const double x = ix * segmentWidth - widthHalf;
        double vertex[3] = {0.0, 0.0, 0.0};
        vertex[u] = x * udir;
        vertex[v] = y * vdir;
        vertex[w] = depthHalf;
        pushVertex(out, vertex[0], vertex[1], vertex[2]);
        double normal[3] = {0.0, 0.0, 0.0};
        normal[w] = planeDepth > 0 ? 1.0 : -1.0;
        pushNormal(out, normal[0], normal[1], normal[2]);
        ++vertexCounter;
      }
    }
    for (int iy = 0; iy < kGridY; ++iy) {
      for (int ix = 0; ix < kGridX; ++ix) {
        const uint32_t a = static_cast<uint32_t>(numberOfVertices + ix + kGridX1 * iy);
        const uint32_t b = static_cast<uint32_t>(numberOfVertices + ix + kGridX1 * (iy + 1));
        const uint32_t c = static_cast<uint32_t>(numberOfVertices + (ix + 1) + kGridX1 * (iy + 1));
        const uint32_t d = static_cast<uint32_t>(numberOfVertices + (ix + 1) + kGridX1 * iy);
        out.indices.push_back(a);
        out.indices.push_back(b);
        out.indices.push_back(d);
        out.indices.push_back(b);
        out.indices.push_back(c);
        out.indices.push_back(d);
      }
    }
    numberOfVertices += vertexCounter;
  };

  buildPlane(2, 1, 0, -1, -1, depth, height, width);    // px
  buildPlane(2, 1, 0, 1, -1, depth, height, -width);    // nx
  buildPlane(0, 2, 1, 1, 1, width, depth, height);      // py
  buildPlane(0, 2, 1, 1, -1, width, depth, -height);    // ny
  buildPlane(0, 1, 2, 1, -1, width, height, depth);     // pz
  buildPlane(0, 1, 2, -1, -1, width, height, -depth);   // nz
}

// TorusGeometry.js constructor body, arc=2π/thetaStart=0/thetaLength=2π (the only configuration
// any of our seven meshes uses).
void tessellateTorus(const PrimitiveSpec& spec, MeshBuffers& out) {
  const double radius = spec.p0;
  const double tube = spec.p1;
  const int radialSegments = static_cast<int>(std::floor(spec.p2));
  const int tubularSegments = static_cast<int>(std::floor(spec.p3));
  const double arc = kTwoPi;
  constexpr double kThetaStart = 0.0;
  const double thetaLength = kTwoPi;

  for (int j = 0; j <= radialSegments; ++j) {
    const double v = kThetaStart + (static_cast<double>(j) / radialSegments) * thetaLength;
    for (int i = 0; i <= tubularSegments; ++i) {
      const double u = static_cast<double>(i) / tubularSegments * arc;
      const double vx = (radius + tube * std::cos(v)) * std::cos(u);
      const double vy = (radius + tube * std::cos(v)) * std::sin(u);
      const double vz = tube * std::sin(v);
      pushVertex(out, vx, vy, vz);
      const double cx = radius * std::cos(u);
      const double cy = radius * std::sin(u);
      Vec3 normal;
      normal.set(vx - cx, vy - cy, vz - 0.0).normalize();
      pushNormal(out, normal.x, normal.y, normal.z);
    }
  }

  for (int j = 1; j <= radialSegments; ++j) {
    for (int i = 1; i <= tubularSegments; ++i) {
      const uint32_t a = static_cast<uint32_t>((tubularSegments + 1) * j + i - 1);
      const uint32_t b = static_cast<uint32_t>((tubularSegments + 1) * (j - 1) + i - 1);
      const uint32_t c = static_cast<uint32_t>((tubularSegments + 1) * (j - 1) + i);
      const uint32_t d = static_cast<uint32_t>((tubularSegments + 1) * j + i);
      out.indices.push_back(a);
      out.indices.push_back(b);
      out.indices.push_back(d);
      out.indices.push_back(b);
      out.indices.push_back(c);
      out.indices.push_back(d);
    }
  }
}

}  // namespace

MeshBuffers tessellate(const PrimitiveSpec& spec) {
  MeshBuffers out;
  switch (spec.geom) {
    case Geom::Cylinder: tessellateCylinder(spec, out); break;
    case Geom::Sphere: tessellateSphere(spec, out); break;
    case Geom::Box: tessellateBox(spec, out); break;
    case Geom::Torus: tessellateTorus(spec, out); break;
  }
  return out;
}

}  // namespace cryo::app::workshop
