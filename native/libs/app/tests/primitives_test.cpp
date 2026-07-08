// ============================================================================================
// primitives_test.cpp — N8.0 [F] test contract for workshop/primitives.cpp (V2):
//   1. Per-kind table pins: primitive count, geom kinds (JSX child order), key dimensions,
//      local placement, and ColorSource classification (contract's "which mesh gets
//      applyTint -> Tint; fixed accent colors -> Fixed; else Base" rule applied to the .tsx
//      sources — see primitives.cpp's file header for the derivation).
//   2. Tessellator determinism: two tessellate() calls on the same spec produce byte-equal
//      MeshBuffers.
//   3. three.js@0.185.1 parity spot checks: one instance of each geometry kind (Cylinder,
//      Sphere, Box, Torus), at the exact ctor args a real part primitive uses, tessellated by
//      the app's OWN three.js build (node, repo root, three@0.185.1 — same provenance as
//      vec_math_test.cpp) via the node_modules junction trick (PLAN doctrine; the generator
//      script is NOT committed). Vertex/normal/index counts plus the first and last 5 vertices
//      (post Float32Array rounding, i.e. exactly what MeshBuffers stores) are pinned for exact
//      f32 equality, EXCEPT trig-cancellation residuals (sin/cos evaluated at angles on a
//      multiple of pi/2pi — cylinder theta=2pi, sphere thetaEnd=pi/2, torus v=2pi — whose true
//      value is 0): measured actual-vs-node divergence there is ~1e-16..1e-17 absolute but
//      several ULP relative (e.g. node 5.51091050576101e-18 vs this build's
//      5.5107285260262487e-18), the SAME accepted V8-vs-w64devkit libm divergence
//      vec_math_test.cpp documents for double precision, just visible here because these
//      components don't get diluted by a large sum before the f32 cast. Those specific
//      components are asserted "both effectively zero" (magnitude < kZeroEps) rather than
//      bit-exact; every other component (the overwhelming majority) stays bit-exact. The
//      epsilon is a judgment call — see the lane's stuckReports.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "cryo/app/workshop/primitives.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::workshop;
using cryo::testing::bitEqualF32;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

using Geom = PrimitiveSpec::Geom;

// Two components both "effectively zero" (see file header re: trig-cancellation residuals)
// compare equal regardless of their exact tiny bit pattern; everything else must be bit-exact.
// 1e-6 is ~1e10x the observed ~1e-16..1e-17 noise and ~1e3x smaller than the smallest real part
// dimension in these fixtures (TUBE_RADIUS 0.0025 m), so it cannot mask a genuine mismatch.
constexpr float kZeroEps = 1e-6f;

bool nearlyEqualF32(float actual, float expected) {
  if (actual == expected) return true;
  return std::fabs(actual) < kZeroEps && std::fabs(expected) < kZeroEps;
}

void checkSpec(const PrimitiveSpec& s, Geom geom, ColorSource src, uint32_t color,
              const std::string& what) {
  check(s.geom == geom, what + " geom");
  check(s.colorSource == src, what + " colorSource");
  check(s.color == color, what + " color");
}

// Compares the first/last 5 vertices (15 floats) of a MeshBuffers array against a reference
// three.js@0.185.1 Float32Array dump, plus total element count.
void checkEnds(const std::vector<float>& actual, size_t expectedCount,
               const float (&first15)[15], const float (&last15)[15], const std::string& what) {
  check(actual.size() == expectedCount, what + " count");
  if (actual.size() < 15 || expectedCount < 15) return;
  for (int i = 0; i < 15; ++i) {
    check(nearlyEqualF32(actual[static_cast<size_t>(i)], first15[i]),
          what + " first[" + std::to_string(i) + "]");
  }
  for (int i = 0; i < 15; ++i) {
    check(nearlyEqualF32(actual[actual.size() - 15 + static_cast<size_t>(i)], last15[i]),
          what + " last[" + std::to_string(i) + "]");
  }
}

void checkIdxEnds(const std::vector<uint32_t>& actual, size_t expectedCount,
                  const uint32_t (&first5)[5], const uint32_t (&last5)[5],
                  const std::string& what) {
  check(actual.size() == expectedCount, what + " idx count");
  if (actual.size() < 5 || expectedCount < 5) return;
  for (int i = 0; i < 5; ++i) {
    check(actual[static_cast<size_t>(i)] == first5[i],
          what + " idx first[" + std::to_string(i) + "]");
  }
  for (int i = 0; i < 5; ++i) {
    check(actual[actual.size() - 5 + static_cast<size_t>(i)] == last5[i],
          what + " idx last[" + std::to_string(i) + "]");
  }
}

}  // namespace

int main() {
  // ---------------------------------------------------------------------------------------
  // 1. Per-kind table pins
  // ---------------------------------------------------------------------------------------
  {
    const auto& v = partPrimitives(PartKind::Compressor);
    check(v.size() == 3, "compressor primitive count");
    checkSpec(v[0], Geom::Cylinder, ColorSource::Base, 0x24344a, "compressor foot");
    check(v[0].p0 == 0.1 && v[0].p1 == 0.1 && v[0].p2 == 0.015 && v[0].p3 == 24,
          "compressor foot dims");
    check(v[0].position.x == 0 && v[0].position.y == 0.0075 && v[0].position.z == 0,
          "compressor foot position");
    checkSpec(v[1], Geom::Cylinder, ColorSource::Tint, 0x182230, "compressor body");
    check(v[1].p0 == 0.09 && v[1].p1 == 0.09 && v[1].p2 == 0.22 && v[1].p3 == 32,
          "compressor body dims");
    check(v[1].position.y == 0.015 + 0.11, "compressor body position");
    checkSpec(v[2], Geom::Sphere, ColorSource::Tint, 0x182230, "compressor dome");
    check(v[2].p0 == 0.09 && v[2].p1 == 32 && v[2].p2 == 16 && v[2].p3 == 0 &&
              v[2].p4 == 3.141592653589793 * 2.0 && v[2].p5 == 0 &&
              v[2].p6 == 3.141592653589793 / 2.0,
          "compressor dome sphere args");
    check(v[2].position.y == 0.015 + 0.22, "compressor dome position");
  }
  {
    const auto& v = partPrimitives(PartKind::Condenser);
    check(v.size() == 10, "condenser primitive count (1 core + 9 fins)");
    checkSpec(v[0], Geom::Box, ColorSource::Tint, 0x182230, "condenser core");
    check(v[0].p0 == 0.28 && v[0].p1 == 0.18 && v[0].p2 == 0.09, "condenser core dims");
    for (size_t i = 1; i < v.size(); ++i) {
      checkSpec(v[i], Geom::Box, ColorSource::Fixed, 0x7e93a9, "condenser fin");
      const double expThickness = 0.004;
      check(v[i].p0 == expThickness && v[i].p1 == 0.18 * 1.05 && v[i].p2 == 0.09 * 1.15,
            "condenser fin dims");
    }
    const double span = 0.28 * 0.82;
    check(v[1].position.x == (0.0 / 8.0 - 0.5) * span, "condenser fin[0] x");
    check(v[9].position.x == (8.0 / 8.0 - 0.5) * span, "condenser fin[8] x");
  }
  {
    const auto& v = partPrimitives(PartKind::Evaporator);
    check(v.size() == 4, "evaporator primitive count (1 core + 3 coil rows)");
    checkSpec(v[0], Geom::Box, ColorSource::Tint, 0x182230, "evaporator core");
    check(v[0].p0 == 0.24 && v[0].p1 == 0.12 && v[0].p2 == 0.14, "evaporator core dims");
    for (size_t i = 1; i < v.size(); ++i) {
      checkSpec(v[i], Geom::Cylinder, ColorSource::Fixed, 0x53d7f0, "evaporator coil");
      check(v[i].p0 == 0.012 && v[i].p1 == 0.012 && v[i].p2 == 0.24 * 1.05 && v[i].p3 == 16,
            "evaporator coil dims");
      check(v[i].rotationXYZ.z == 3.141592653589793 / 2.0, "evaporator coil rotation");
    }
    const double span = 0.12 * 0.6;
    check(v[1].position.y == (0.0 / 2.0 - 0.5) * span, "evaporator coil[0] y");
    check(v[3].position.y == (2.0 / 2.0 - 0.5) * span, "evaporator coil[2] y");
  }
  {
    const auto& v = partPrimitives(PartKind::Coldplate);
    check(v.size() == 6, "coldplate primitive count (1 body + 5 grooves)");
    checkSpec(v[0], Geom::Box, ColorSource::Tint, 0xb87333, "coldplate body");
    check(v[0].p0 == 0.16 && v[0].p1 == 0.02 && v[0].p2 == 0.1, "coldplate body dims");
    for (size_t i = 1; i < v.size(); ++i) {
      checkSpec(v[i], Geom::Box, ColorSource::Fixed, 0x8a5726, "coldplate groove");
      check(v[i].p0 == 0.16 * 0.9 && v[i].p1 == 0.004 && v[i].p2 == 0.008,
            "coldplate groove dims");
      check(v[i].position.y == 0.02 / 2.0 - 0.004 / 2.0 + 0.0005, "coldplate groove y-offset");
    }
    const double span = 0.1 * 0.7;
    check(v[1].position.z == (0.0 / 4.0 - 0.5) * span, "coldplate groove[0] z");
    check(v[5].position.z == (4.0 / 4.0 - 0.5) * span, "coldplate groove[4] z");
  }
  {
    const auto& v = partPrimitives(PartKind::Txv);
    check(v.size() == 3, "txv primitive count");
    checkSpec(v[0], Geom::Box, ColorSource::Tint, 0x7e93a9, "txv body");
    check(v[0].p0 == 0.05 && v[0].p1 == 0.05 && v[0].p2 == 0.05, "txv body dims");
    checkSpec(v[1], Geom::Cylinder, ColorSource::Tint, 0x7e93a9, "txv bonnet (shares bodyMat)");
    check(v[1].p0 == 0.014 && v[1].p1 == 0.014 && v[1].p2 == 0.02 && v[1].p3 == 6,
          "txv bonnet dims");
    check(v[1].position.y == 0.05 / 2.0 + 0.02 / 2.0, "txv bonnet position");
    checkSpec(v[2], Geom::Cylinder, ColorSource::Base, 0x24344a, "txv bulb line");
    check(v[2].p0 == 0.003 && v[2].p1 == 0.003 && v[2].p2 == 0.03 && v[2].p3 == 8,
          "txv bulb dims");
    check(v[2].position.x == 0.018, "txv bulb x");
    check(v[2].position.y == 0.05 / 2.0 + 0.02 + 0.03 / 2.0, "txv bulb y");
    check(v[2].rotationXYZ.z == 3.141592653589793 / 10.0, "txv bulb rotation");
  }
  {
    const auto& v = partPrimitives(PartKind::Captube);
    check(v.size() == 6, "captube primitive count");
    const double span = 0.006 * 5.0;
    for (size_t i = 0; i < v.size(); ++i) {
      checkSpec(v[i], Geom::Torus, ColorSource::Tint, 0x7e93a9, "captube ring");
      check(v[i].p0 == 0.025 && v[i].p1 == 0.0025 && v[i].p2 == 8 && v[i].p3 == 24,
            "captube ring dims");
      check(v[i].rotationXYZ.x == 3.141592653589793 / 2.0, "captube ring rotation");
      check(v[i].position.y == static_cast<double>(i) * 0.006 - span / 2.0,
            "captube ring[" + std::to_string(i) + "] y");
    }
  }
  {
    const auto& v = partPrimitives(PartKind::Cascadehx);
    check(v.size() == 3, "cascadehx primitive count");
    checkSpec(v[0], Geom::Box, ColorSource::Fixed, 0xff8a3d, "cascadehx lower core");
    check(v[0].p0 == 0.18 && v[0].p1 == 0.05 && v[0].p2 == 0.12, "cascadehx lower dims");
    check(v[0].position.y == -(0.02 / 2.0 + 0.05 / 2.0), "cascadehx lower y");
    checkSpec(v[1], Geom::Box, ColorSource::Base, 0x24344a, "cascadehx band");
    check(v[1].p0 == 0.18 * 0.5 && v[1].p1 == 0.012 && v[1].p2 == 0.12 * 0.5,
          "cascadehx band dims");
    checkSpec(v[2], Geom::Box, ColorSource::Fixed, 0x53d7f0, "cascadehx upper core");
    check(v[2].p0 == 0.18 && v[2].p1 == 0.05 && v[2].p2 == 0.12, "cascadehx upper dims");
    check(v[2].position.y == 0.02 / 2.0 + 0.05 / 2.0, "cascadehx upper y");
  }

  // ---------------------------------------------------------------------------------------
  // 2. Tessellator determinism: two calls -> byte-equal buffers.
  // ---------------------------------------------------------------------------------------
  {
    const PrimitiveSpec& spec = partPrimitives(PartKind::Compressor)[1];  // body cylinder
    const MeshBuffers a = tessellate(spec);
    const MeshBuffers b = tessellate(spec);
    check(bitEqualF32(a.positions, b.positions), "determinism: positions byte-equal");
    check(bitEqualF32(a.normals, b.normals), "determinism: normals byte-equal");
    check(a.indices == b.indices, "determinism: indices equal");
  }

  // ---------------------------------------------------------------------------------------
  // 3. three.js@0.185.1 parity spot checks (reference values generated via node + the repo's
  //    own three build; see file header).
  // ---------------------------------------------------------------------------------------
  {
    // Cylinder — compressor foot [0.1, 0.1, 0.015, 24].
    PrimitiveSpec spec;
    spec.geom = Geom::Cylinder;
    spec.p0 = 0.1; spec.p1 = 0.1; spec.p2 = 0.015; spec.p3 = 24;
    const MeshBuffers m = tessellate(spec);
    const float firstPos[15] = {
        0.f, 0.007499999832361937f, 0.10000000149011612f,
        0.025881905108690262f, 0.007499999832361937f, 0.09659258276224136f,
        0.05000000074505806f, 0.007499999832361937f, 0.08660253882408142f,
        0.0707106813788414f, 0.007499999832361937f, 0.0707106813788414f,
        0.08660253882408142f, 0.007499999832361937f, 0.05000000074505806f};
    const float lastPos[15] = {
        -0.08660253882408142f, -0.007499999832361937f, 0.05000000074505806f,
        -0.0707106813788414f, -0.007499999832361937f, 0.0707106813788414f,
        -0.05000000074505806f, -0.007499999832361937f, 0.08660253882408142f,
        -0.025881905108690262f, -0.007499999832361937f, 0.09659258276224136f,
        -2.4492935397342132e-17f, -0.007499999832361937f, 0.10000000149011612f};
    const float firstNrm[15] = {
        0.f, 0.f, 1.f, 0.258819043636322f, 0.f, 0.9659258127212524f,
        0.5f, 0.f, 0.8660253882408142f, 0.7071067690849304f, 0.f, 0.7071067690849304f,
        0.8660253882408142f, 0.f, 0.5f};
    const float lastNrm[15] = {0.f, -1.f, 0.f, 0.f, -1.f, 0.f, 0.f, -1.f, 0.f,
                                0.f, -1.f, 0.f, 0.f, -1.f, 0.f};
    checkEnds(m.positions, 148 * 3, firstPos, lastPos, "cylinder(foot) positions");
    checkEnds(m.normals, 148 * 3, firstNrm, lastNrm, "cylinder(foot) normals");
    const uint32_t firstIdx[5] = {0, 25, 1, 25, 26};
    const uint32_t lastIdx[5] = {145, 121, 147, 146, 122};
    checkIdxEnds(m.indices, 288, firstIdx, lastIdx, "cylinder(foot) indices");
  }
  {
    // Sphere — compressor dome [0.09, 32, 16, 0, 2*PI, 0, PI/2].
    PrimitiveSpec spec;
    spec.geom = Geom::Sphere;
    spec.p0 = 0.09; spec.p1 = 32; spec.p2 = 16; spec.p3 = 0;
    spec.p4 = 3.141592653589793 * 2.0; spec.p5 = 0; spec.p6 = 3.141592653589793 / 2.0;
    const MeshBuffers m = tessellate(spec);
    const float firstPos[15] = {0.f, 0.09000000357627869f, 0.f, 0.f, 0.09000000357627869f, 0.f,
                                 0.f, 0.09000000357627869f, 0.f, 0.f, 0.09000000357627869f, 0.f,
                                 0.f, 0.09000000357627869f, 0.f};
    const float lastPos[15] = {
        -0.06363961100578308f, 5.51091050576101e-18f, -0.06363961100578308f,
        -0.07483226805925369f, 5.51091050576101e-18f, -0.050001319497823715f,
        -0.08314915746450424f, 5.51091050576101e-18f, -0.0344415083527565f,
        -0.08827067166566849f, 5.51091050576101e-18f, -0.017558129504323006f,
        -0.09000000357627869f, 5.51091050576101e-18f, -2.204364202304404e-17f};
    const float firstNrm[15] = {0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f,
                                 0.f, 1.f, 0.f, 0.f, 1.f, 0.f};
    const float lastNrm[15] = {
        -0.7071067690849304f, 6.123234262925839e-17f, -0.7071067690849304f,
        -0.8314695954322815f, 6.123234262925839e-17f, -0.5555702447891235f,
        -0.9238795042037964f, 6.123234262925839e-17f, -0.3826834261417389f,
        -0.9807852506637573f, 6.123234262925839e-17f, -0.19509032368659973f,
        -1.f, 6.123234262925839e-17f, -2.4492937051703357e-16f};
    checkEnds(m.positions, 561 * 3, firstPos, lastPos, "sphere(dome) positions");
    checkEnds(m.normals, 561 * 3, firstNrm, lastNrm, "sphere(dome) normals");
    const uint32_t firstIdx[5] = {0, 33, 34, 1, 34};
    const uint32_t lastIdx[5] = {526, 560, 526, 559, 560};
    checkIdxEnds(m.indices, 2976, firstIdx, lastIdx, "sphere(dome) indices");
  }
  {
    // Box — condenser core [0.28, 0.18, 0.09].
    PrimitiveSpec spec;
    spec.geom = Geom::Box;
    spec.p0 = 0.28; spec.p1 = 0.18; spec.p2 = 0.09;
    const MeshBuffers m = tessellate(spec);
    const float firstPos[15] = {
        0.14000000059604645f, 0.09000000357627869f, 0.04500000178813934f,
        0.14000000059604645f, 0.09000000357627869f, -0.04500000178813934f,
        0.14000000059604645f, -0.09000000357627869f, 0.04500000178813934f,
        0.14000000059604645f, -0.09000000357627869f, -0.04500000178813934f,
        -0.14000000059604645f, 0.09000000357627869f, -0.04500000178813934f};
    const float lastPos[15] = {
        0.14000000059604645f, -0.09000000357627869f, 0.04500000178813934f,
        0.14000000059604645f, 0.09000000357627869f, -0.04500000178813934f,
        -0.14000000059604645f, 0.09000000357627869f, -0.04500000178813934f,
        0.14000000059604645f, -0.09000000357627869f, -0.04500000178813934f,
        -0.14000000059604645f, -0.09000000357627869f, -0.04500000178813934f};
    const float firstNrm[15] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f,
                                 1.f, 0.f, 0.f, -1.f, 0.f, 0.f};
    const float lastNrm[15] = {0.f, 0.f, 1.f, 0.f, 0.f, -1.f, 0.f, 0.f, -1.f,
                                0.f, 0.f, -1.f, 0.f, 0.f, -1.f};
    checkEnds(m.positions, 24 * 3, firstPos, lastPos, "box(core) positions");
    checkEnds(m.normals, 24 * 3, firstNrm, lastNrm, "box(core) normals");
    const uint32_t firstIdx[5] = {0, 2, 1, 2, 3};
    const uint32_t lastIdx[5] = {22, 21, 22, 23, 21};
    checkIdxEnds(m.indices, 36, firstIdx, lastIdx, "box(core) indices");
  }
  {
    // Torus — captube ring [0.025, 0.0025, 8, 24].
    PrimitiveSpec spec;
    spec.geom = Geom::Torus;
    spec.p0 = 0.025; spec.p1 = 0.0025; spec.p2 = 8; spec.p3 = 24;
    const MeshBuffers m = tessellate(spec);
    const float firstPos[15] = {
        0.027499999850988388f, 0.f, 0.f,
        0.02656296081840992f, 0.0071175238117575645f, 0.f,
        0.02381569892168045f, 0.013749999925494194f, 0.f,
        0.01944543607532978f, 0.01944543607532978f, 0.f,
        0.013749999925494194f, 0.02381569892168045f, 0.f};
    const float lastPos[15] = {
        0.013749999925494194f, -0.02381569892168045f, -6.12323395273311e-19f,
        0.01944543607532978f, -0.01944543607532978f, -6.12323395273311e-19f,
        0.02381569892168045f, -0.013749999925494194f, -6.12323395273311e-19f,
        0.02656296081840992f, -0.0071175238117575645f, -6.12323395273311e-19f,
        0.027499999850988388f, -6.735557192910056e-18f, -6.12323395273311e-19f};
    const float firstNrm[15] = {
        1.f, 0.f, 0.f, 0.9659258127212524f, 0.258819043636322f, 0.f,
        0.8660253882408142f, 0.5f, 0.f, 0.7071067690849304f, 0.7071067690849304f, 0.f,
        0.5f, 0.8660253882408142f, 0.f};
    const float lastNrm[15] = {
        0.5f, -0.8660253882408142f, -2.4492937051703357e-16f,
        0.7071067690849304f, -0.7071067690849304f, -2.4492937051703357e-16f,
        0.8660253882408142f, -0.5f, -2.4492937051703357e-16f,
        0.9659258127212524f, -0.258819043636322f, -2.4492937051703357e-16f,
        1.f, -2.4492937051703357e-16f, -2.4492937051703357e-16f};
    checkEnds(m.positions, 225 * 3, firstPos, lastPos, "torus(ring) positions");
    checkEnds(m.normals, 225 * 3, firstNrm, lastNrm, "torus(ring) normals");
    const uint32_t firstIdx[5] = {25, 0, 26, 0, 1};
    const uint32_t lastIdx[5] = {198, 224, 198, 199, 224};
    checkIdxEnds(m.indices, 1152, firstIdx, lastIdx, "torus(ring) indices");
  }

  return exitCode();
}
