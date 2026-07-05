// ============================================================================================
// stl_test.cpp (labels cpu;plate) — bit-exact golden gate for the STL parser port (N4.1).
//
// Loops validation/golden/modules/stl/*.json. For each case:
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
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "cryo/plate/stl.hpp"
#include "golden.hpp"

using cryo::TriangleMesh;
using cryo::plate::MeshBounds;
using cryo::plate::meshBounds;
using cryo::plate::parseSTL;
using cryo::plate::scaleMesh;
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
  } catch (const std::exception& ex) {
    fail("stl_test threw", ex.what());
  }
  return exitCode();
}
