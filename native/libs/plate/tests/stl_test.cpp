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
  } catch (const std::exception& ex) {
    fail("stl_test threw", ex.what());
  }
  return exitCode();
}
