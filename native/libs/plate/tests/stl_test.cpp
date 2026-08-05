// ============================================================================================
// stl_test.cpp (labels cpu;plate) — bit-exact golden gate for the STL parser port (N4.1).
//
// Loops native/tests/fixtures/modules/stl/*.json. For each case:
//   - format "ascii"/"binary": parseSTL(inputs.bytes) → TriangleMesh.
//   - format "error"          : parseSTL(inputs.bytes) → TriangleMesh (expected empty).
//   - the scale case          : build a mesh from inputs.positions (f32), apply scaleMesh
//                               with inputs.factor.
// Gate (BIT-EXACT):
//   - ok            : derived (positions non-empty) == expected.ok.
//   - positions     : bitEqualF32 vs loadF32Array(expected.positions) — identical
//                     double→float single-rounding. Absent expected.positions ⇒ empty.
//   - triangleCount : positions.size()/9 == expected.triangleCount (when present).
// Each case is run TWICE and the two position vectors are memcmp'd (determinism).
// ============================================================================================
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/stl.hpp"
#include "golden.hpp"

using cryo::TriangleMesh;
using cryo::plate::makeBoxMesh;
using cryo::plate::MeshBounds;
using cryo::plate::meshBounds;
using cryo::plate::parseSTL;
using cryo::plate::RotAxis;
using cryo::plate::rotateMesh90;
using cryo::plate::scaleMesh;
using cryo::plate::splitComponents;
using cryo::plate::translateMesh;
using cryo::testing::bitEqualF32;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadF32Array;
using cryo::testing::loadModuleCase;
using cryo::testing::loadU8Array;

namespace {

// Run the case's transform once, producing the mesh under test.
TriangleMesh runCase(const nlohmann::json& c) {
  const nlohmann::json& inputs = c.at("inputs");
  if (inputs.contains("factor")) {
    // scale case: mesh from inputs.positions (f32 store) → scaleMesh(factor).
    TriangleMesh in;
    in.positions = loadF32Array(inputs.at("positions"));
    const double factor = inputs.at("factor").get<double>();
    return scaleMesh(in, factor);
  }
  // ascii / binary / error: parse the raw bytes.
  const std::vector<uint8_t> bytes = loadU8Array(inputs.at("bytes"));
  return parseSTL(bytes);
}
// Build ASCII-STL bytes wrapping three vertices whose coord tokens are supplied verbatim
// (so we can feed pathological tokens the goldens don't cover). `prefix` is prepended raw
// (used to inject a UTF-8 BOM before "solid").
std::vector<uint8_t> asciiSTL(const std::string& vx, const std::string& vy, const std::string& vz,
                              const std::string& prefix = "") {
  std::string s = prefix;
  s += "solid t\n  facet normal 0 0 0\n    outer loop\n";
  s += "      vertex 0 0 0\n";
  s += "      vertex " + vx + " " + vy + " " + vz + "\n";
  s += "      vertex 1 0 0\n";
  s += "    endloop\n  endfacet\nendsolid t\n";
  return std::vector<uint8_t>(s.begin(), s.end());
}

// Concatenate mesh positions in order (mirrors the web test's concatMeshes helper).
TriangleMesh concatMeshes(const std::vector<TriangleMesh>& meshes) {
  size_t total = 0;
  for (const TriangleMesh& m : meshes) total += m.positions.size();
  std::vector<float> out;
  out.reserve(total);
  for (const TriangleMesh& m : meshes) out.insert(out.end(), m.positions.begin(), m.positions.end());
  return {std::move(out)};
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("stl");
    check(!ids.empty(), "stl: at least one golden case present",
          "found " + std::to_string(ids.size()));

    for (const std::string& id : ids) {
      const nlohmann::json c = loadModuleCase("stl", id);
      const nlohmann::json& expected = c.at("expected");

      // Expected positions (absent on error cases ⇒ empty).
      std::vector<float> expPos;
      if (expected.contains("positions")) expPos = loadF32Array(expected.at("positions"));

      // Run twice for determinism.
      const TriangleMesh m1 = runCase(c);
      const TriangleMesh m2 = runCase(c);

      // Determinism: byte-identical positions across two runs.
      bool det = m1.positions.size() == m2.positions.size();
      if (det && !m1.positions.empty())
        det = std::memcmp(m1.positions.data(), m2.positions.data(),
                          m1.positions.size() * sizeof(float)) == 0;
      check(det, id + ": deterministic (two runs memcmp-equal)",
            "sizes " + std::to_string(m1.positions.size()) + " vs " +
                std::to_string(m2.positions.size()));

      // ok = mesh has any surviving triangle (error cases expect ok=false / empty mesh).
      const bool ok = !m1.positions.empty();
      if (expected.contains("ok")) {
        const bool expOk = expected.at("ok").get<bool>();
        check(ok == expOk, id + ": ok flag matches",
              "got " + std::to_string(ok) + " expected " + std::to_string(expOk));
      }

      // positions bit-exact.
      check(bitEqualF32(m1.positions, expPos), id + ": positions bit-exact (f32 memcmp)",
            "got " + std::to_string(m1.positions.size()) + " floats, expected " +
                std::to_string(expPos.size()));

      // triangleCount exact (when the fixture records it).
      if (expected.contains("triangleCount")) {
        const uint64_t tc = expected.at("triangleCount").get<uint64_t>();
        const uint64_t got = static_cast<uint64_t>(m1.positions.size() / 9);
        check(got == tc, id + ": triangleCount exact",
              "got " + std::to_string(got) + " expected " + std::to_string(tc));
      }

      std::printf("[stl] %-32s ok=%d tris=%zu pos=%zu\n", id.c_str(), ok ? 1 : 0,
                  m1.positions.size() / 9, m1.positions.size());
    }

    // --------------------------------------------------------------------------------------
    // Native-only faithfulness assertions (audit follow-up). These are NOT goldens — they
    // pin JS Number()/BOM/meshBounds behaviors the fixtures don't exercise, computing the
    // expected value by the JS rule inline. The 8 goldens above stay the bit-exact gate.
    // --------------------------------------------------------------------------------------

    // (a) A vertex token "0x1p4" is a hex-FLOAT: JS Number("0x1p4") === NaN (only strtod
    //     parses it finite). parseASCII's !isFinite check throws → parseSTL returns EMPTY.
    {
      const TriangleMesh m = parseSTL(asciiSTL("0x1p4", "0", "0"));
      check(m.positions.empty(), "native: hex-float token 0x1p4 → empty mesh (JS NaN → throw)",
            "got " + std::to_string(m.positions.size()) + " floats");
    }

    // (b) Radix-prefixed INTEGER tokens parse per JS: Number("0b101")===5, Number("0o17")===15.
    //     Triangle (0,0,0)-(5,15,0)-(1,0,0) is non-degenerate, so it survives with the middle
    //     vertex carrying the decoded coords.
    {
      const TriangleMesh m = parseSTL(asciiSTL("0b101", "0o17", "0"));
      check(m.positions.size() == 9, "native: 0b101/0o17 tokens → one surviving triangle",
            "got " + std::to_string(m.positions.size()) + " floats");
      if (m.positions.size() == 9) {
        check(m.positions[3] == 5.0f && m.positions[4] == 15.0f,
              "native: 0b101→5.0, 0o17→15.0 (binary/octal integer literals)",
              "got x=" + std::to_string(m.positions[3]) + " y=" + std::to_string(m.positions[4]));
      }
    }

    // (c) A UTF-8 BOM (EF BB BF) before "solid": JS trimStart() strips U+FEFF so the ASCII path
    //     is taken. Triangle (0,0,0)-(0.5,1,0)-(1,0,0) is non-degenerate → non-empty result.
    {
      const TriangleMesh m = parseSTL(asciiSTL("0.5", "1", "0", "\xEF\xBB\xBF"));
      check(!m.positions.empty(), "native: BOM-prefixed ASCII solid → parsed (non-empty)",
            "got " + std::to_string(m.positions.size()) + " floats");
    }

    // (d) meshBounds on an empty mesh. DECISION: intentional native divergence — the TS THROWS
    //     ('meshBounds: empty mesh'); the C++ contract returns a value with no error channel,
    //     so we return an all-zeros MeshBounds. Assert the graceful-zeros behavior.
    {
      const MeshBounds b = meshBounds(TriangleMesh{});
      const bool zeros = b.min[0] == 0.0 && b.min[1] == 0.0 && b.min[2] == 0.0 &&
                         b.max[0] == 0.0 && b.max[1] == 0.0 && b.max[2] == 0.0;
      check(zeros, "native: meshBounds(empty) → all-zeros (intentional divergence; TS throws)");
    }
    std::printf("[stl] native faithfulness assertions (a-d) executed\n");

    // ----------------------------------------------------------------------------------------
    // Part A (E4/P1.3): rotateMesh90 / translateMesh / splitComponents. Transliterated 1:1
    // from src/engine/plate/stl.test.ts (lane P1.1's new helpers), plus one native-only weld
    // case (±0.0) pinned by the plate::splitComponents doc comment.
    // ----------------------------------------------------------------------------------------

    // rotateMesh90: one asymmetric triangle — vertex components are all distinct so a wrong
    // axis/sign shows up immediately.
    {
      const TriangleMesh mesh{std::vector<float>{1, 2, 3, 4, 5, 6, 7, 8, 9}};

      const TriangleMesh rx = rotateMesh90(mesh, RotAxis::X, 1);
      check(bitEqualF32(rx.positions, {1, -3, 2, 4, -6, 5, 7, -9, 8}),
            "rotateMesh90: 1 turn about x -> (x,-z,y)");

      const TriangleMesh ry = rotateMesh90(mesh, RotAxis::Y, 1);
      check(bitEqualF32(ry.positions, {3, 2, -1, 6, 5, -4, 9, 8, -7}),
            "rotateMesh90: 1 turn about y -> (z,y,-x)");

      const TriangleMesh rz = rotateMesh90(mesh, RotAxis::Z, 1);
      check(bitEqualF32(rz.positions, {-2, 1, 3, -5, 4, 6, -8, 7, 9}),
            "rotateMesh90: 1 turn about z -> (-y,x,z)");

      const TriangleMesh r4 = rotateMesh90(mesh, RotAxis::X, 4);
      check(bitEqualF32(r4.positions, mesh.positions),
            "rotateMesh90: 4 turns is the identity (exact values)");
      check(r4.positions.data() != mesh.positions.data(),
            "rotateMesh90: 4 turns still returns a fresh copy (not the same storage)");

      const TriangleMesh r0 = rotateMesh90(mesh, RotAxis::Z, 0);
      check(bitEqualF32(r0.positions, mesh.positions),
            "rotateMesh90: 0 turns returns a fresh copy with equal values");
      check(r0.positions.data() != mesh.positions.data(),
            "rotateMesh90: 0 turns never returns the same storage");

      for (RotAxis axis : {RotAxis::X, RotAxis::Y, RotAxis::Z}) {
        const TriangleMesh neg = rotateMesh90(mesh, axis, -1);
        const TriangleMesh pos3 = rotateMesh90(mesh, axis, 3);
        check(bitEqualF32(neg.positions, pos3.positions),
              "rotateMesh90: negative turns normalize mod 4 (turns -1 === turns 3)");
      }
    }

    // loadFaceRotation's pinned face->(axis,turns) table lives in the app layer (Part B); here
    // we pin rotateMesh90 itself against the SAME table values, sweeping a marker sitting on
    // each face's outward side to confirm it lands at min-z (pins signs, not just literals).
    {
      struct FaceCase {
        const char* face;
        RotAxis axis;
        int turns;
        std::array<float, 3> marker;
      };
      const FaceCase cases[] = {
          {"-z", RotAxis::X, 0, {0, 0, -1}}, {"+z", RotAxis::X, 2, {0, 0, 1}},
          {"-y", RotAxis::X, 1, {0, -1, 0}}, {"+y", RotAxis::X, 3, {0, 1, 0}},
          {"+x", RotAxis::Y, 1, {1, 0, 0}},  {"-x", RotAxis::Y, 3, {-1, 0, 0}},
      };
      for (const FaceCase& c : cases) {
        const auto [mx, my, mz] = c.marker;
        const TriangleMesh marker{std::vector<float>{mx, my, mz, mx, my, mz, mx, my, mz}};
        const TriangleMesh rotated = rotateMesh90(marker, c.axis, c.turns);
        check(rotated.positions[2] == -1.0f,
              std::string("rotateMesh90: brings the ") + c.face + " face's outward marker to min-z",
              "got z=" + std::to_string(rotated.positions[2]));
      }
    }

    // translateMesh
    {
      const TriangleMesh mesh = makeBoxMesh({0, 0, 0}, {1, 1, 1});
      const TriangleMesh moved = translateMesh(mesh, 1, 2, 3);
      check(moved.positions.data() != mesh.positions.data(),
            "translateMesh: returns a fresh copy");
      const MeshBounds mb = meshBounds(moved);
      check(mb.min[0] == 1 && mb.min[1] == 2 && mb.min[2] == 3,
            "translateMesh: min bound shifted by (dx,dy,dz)");
      check(mb.max[0] == 2 && mb.max[1] == 3 && mb.max[2] == 4,
            "translateMesh: max bound shifted by (dx,dy,dz)");
      const MeshBounds ob = meshBounds(mesh);
      check(ob.min[0] == 0 && ob.min[1] == 0 && ob.min[2] == 0,
            "translateMesh: original mesh untouched");
    }
    {
      const TriangleMesh mesh{std::vector<float>{1, 0, 0, 0, 0, 0, 0, 0, 0}};
      const TriangleMesh moved = translateMesh(mesh, 0.1, 0, 0);
      const float expected = static_cast<float>(static_cast<double>(mesh.positions[0]) + 0.1);
      check(moved.positions[0] == expected,
            "translateMesh: f32 store rounding matches static_cast<float>(f64 add)",
            "got " + std::to_string(moved.positions[0]) + " expected " + std::to_string(expected));
    }

    // splitComponents
    {
      const TriangleMesh cubeA = makeBoxMesh({0, 0, 0}, {1, 1, 1});
      const TriangleMesh cubeB = makeBoxMesh({10, 10, 10}, {11, 11, 11});
      const TriangleMesh combined = concatMeshes({cubeA, cubeB});
      const std::vector<TriangleMesh> parts = splitComponents(combined);
      check(parts.size() == 2,
            "splitComponents: two disjoint cubes split into two components",
            "got " + std::to_string(parts.size()));
      if (parts.size() == 2) {
        check(parts[0].positions.size() == cubeA.positions.size(),
              "splitComponents: component 0 has cubeA's triangle count");
        check(parts[1].positions.size() == cubeB.positions.size(),
              "splitComponents: component 1 has cubeB's triangle count");
        check(bitEqualF32(parts[0].positions, cubeA.positions),
              "splitComponents: component 0 order matches cubeA input order");
        check(bitEqualF32(parts[1].positions, cubeB.positions),
              "splitComponents: component 1 order matches cubeB input order");
      }
    }
    {
      // fan1 (t0,t1) and fan2 (t2,t3) bridge solely through the shared exact vertex (0,0,0).
      const std::vector<float> positions{
          0, 0, 0, 1, 0, 0,  1, 1, 0,  // t0
          0, 0, 0, 1, 1, 0,  0, 1, 0,  // t1
          0, 0, 0, 10, 0, 0, 10, 1, 0, // t2
          0, 0, 0, 10, 1, 0, 9, 1, 0,  // t3
      };
      const std::vector<TriangleMesh> parts = splitComponents(TriangleMesh{positions});
      check(parts.size() == 1,
            "splitComponents: two fans sharing one exact vertex union into one component",
            "got " + std::to_string(parts.size()));
      if (parts.size() == 1) {
        check(bitEqualF32(parts[0].positions, positions),
              "splitComponents: single-component input order preserved");
      }
    }
    {
      const std::vector<TriangleMesh> parts = splitComponents(TriangleMesh{});
      check(parts.empty(), "splitComponents: empty mesh -> []",
            "got " + std::to_string(parts.size()) + " components");
    }
    {
      const float a = static_cast<float>(1.0);
      const float b = static_cast<float>(1.0 + 1e-7);
      check(b != a, "splitComponents precondition: 1 and 1+1e-7 are distinguishable at f32");
      const std::vector<float> positions{
          100, 100, 100, 101, 100, 100, 100, 101, 100,  // t0: isolated
          a,   0,   0,   1,   5,   0,   1,   6,   0,    // t1: first vertex is `a`
          b,   0,   0,   2,   5,   0,   2,   6,   0,    // t2: first vertex is `b` (near a, not equal)
      };
      const std::vector<TriangleMesh> parts = splitComponents(TriangleMesh{positions});
      check(parts.size() == 3,
            "splitComponents: does NOT weld near-but-not-exact vertices (no epsilon)",
            "got " + std::to_string(parts.size()));
    }
    {
      // Native-only (weld-key hint, Part A brief): −0.0f welds with +0.0f, exactly like the
      // web's `${-0}` === "0" template-literal string key.
      const std::vector<float> positions{
          -0.0f, 0, 0, 1, 0, 0, 0, 1, 0,  // t0: first vertex is -0.0
          0.0f,  0, 0, 2, 0, 0, 0, 2, 0,  // t1: first vertex is +0.0 (same weld key)
      };
      const std::vector<TriangleMesh> parts = splitComponents(TriangleMesh{positions});
      check(parts.size() == 1, "splitComponents: -0.0f welds with +0.0f (normalized weld key)",
            "got " + std::to_string(parts.size()));
    }
    {
      const TriangleMesh cubeA = makeBoxMesh({0, 0, 0}, {1, 1, 1});
      const TriangleMesh cubeB = makeBoxMesh({10, 10, 10}, {11, 11, 11});
      const TriangleMesh combined = concatMeshes({cubeA, cubeB});
      const std::vector<TriangleMesh> first = splitComponents(combined);
      const std::vector<TriangleMesh> second = splitComponents(combined);
      check(first.size() == second.size(), "splitComponents: deterministic component count");
      bool same = first.size() == second.size();
      for (size_t i = 0; same && i < first.size(); i++) same = bitEqualF32(first[i].positions, second[i].positions);
      check(same, "splitComponents: deterministic across repeated calls (bit-exact)");
    }
    std::printf("[stl] rotateMesh90/translateMesh/splitComponents assertions executed\n");
  } catch (const std::exception& ex) {
    fail("stl_test threw", ex.what());
  }
  return exitCode();
}
