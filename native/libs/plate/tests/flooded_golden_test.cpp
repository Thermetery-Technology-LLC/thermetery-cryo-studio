// ============================================================================================
// flooded_golden_test.cpp (labels cpu;plate) — module gate for the E4/P2 flooded Robin builder
// against native-owned reference fixtures under
// native/tests/fixtures/modules/flooded/<case>.json. Authored by [F] at
// Gate P2, independently of the port lane (the gate must not be gameable by the executor).
//
// GATE (the §2.3 doctrine):
//   - hFace re-derivation through cooperPoolH (libm: pow/log10) : ≤ 2e-13 REL vs the fixture's
//     hFace inputs; qpp == 0 ⇒ exactly 0 (the cooperPoolH qpp<=0 guard).
//   - the Robin list itself is pure selection/copy over the fixture's own hFace: cell indices
//     EXACT, h and Tf BIT-EXACT vs expected.robin — any drift is a port bug, not libm.
// Each case runs TWICE and is re-compared (determinism doctrine; the builder is pure).
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/channels/correlations.hpp"
#include "flooded.hpp"
#include "golden.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

constexpr double kRelTol = 2e-13;

bool relOk(double a, double e) { return std::abs(a - e) <= kRelTol * std::max(1.0, std::abs(e)); }

std::vector<int64_t> loadI64Array(const json& arr) {
  std::vector<int64_t> out;
  out.reserve(arr.size());
  for (const json& v : arr) out.push_back(v.get<int64_t>());
  return out;
}
std::vector<cryo::conduction::RobinFace> buildFromCase(const json& in,
                                                       const std::vector<int64_t>& wetted,
                                                       const std::vector<double>& hFace) {
  cp::FloodedRobinArgs args;
  args.nx = in.at("nx").get<int64_t>();
  args.ny = in.at("ny").get<int64_t>();
  args.dx = in.at("dx").get<double>();
  args.wetted = &wetted;
  args.kminSolid = in.at("kminSolid").get<int64_t>();
  args.kmaxSolid = in.at("kmaxSolid").get<int64_t>();
  args.floodLevel = in.at("floodLevel").get<double>();
  args.floodVaporH = in.at("floodVaporH").get<double>();
  args.Tsat = in.at("Tsat").get<double>();
  args.hFace = &hFace;
  return cp::buildFloodedRobin(args);
}

}  // namespace

int main() {
  const std::vector<std::string> ids = ct::listModuleCaseIds("flooded");
  ct::check(!ids.empty(), "flooded module has at least one golden case");

  for (const std::string& id : ids) {
    const json c = ct::loadModuleCase("flooded", id);
    const json& in = c.at("inputs");

    const std::vector<int64_t> wetted = loadI64Array(in.at("wetted"));
    const std::vector<double> hFace = ct::loadF64Array(in.at("hFace"));
    ct::check(wetted.size() == hFace.size(), id + ": wetted/hFace parallel");

    // 1) hFace re-derivation through the native cooperPoolH at the fixture's pinned pool state.
    const double pr = in.at("cooperPr").get<double>();
    const double molarG = in.at("cooperMolarG").get<double>();
    const std::vector<double> qpp = ct::loadF64Array(in.at("qppPerFace"));
    ct::check(qpp.size() == hFace.size(), id + ": qppPerFace parallel");
    for (std::size_t i = 0; i < qpp.size(); ++i) {
      const double h = cp::cooperPoolH(pr, molarG, qpp[i]);
      if (qpp[i] <= 0) {
        ct::check(h == 0.0, id + ": cooperPoolH(qpp=0) exact 0 @" + std::to_string(i));
      } else {
        ct::check(relOk(h, hFace[i]), id + ": cooperPoolH rel @" + std::to_string(i),
                  "native=" + std::to_string(h) + " fixture=" + std::to_string(hFace[i]));
      }
    }

    // 2) The Robin list vs expected — exact/bit-exact (pure selection/copy of fixture inputs).
    const json& exp = c.at("expected").at("robin");
    const std::vector<cryo::conduction::RobinFace> r1 = buildFromCase(in, wetted, hFace);
    const std::vector<cryo::conduction::RobinFace> r2 = buildFromCase(in, wetted, hFace);
    ct::check(r1.size() == exp.size(), id + ": robin count",
              "native=" + std::to_string(r1.size()) + " expected=" + std::to_string(exp.size()));
    for (std::size_t i = 0; i < std::min(r1.size(), exp.size()); ++i) {
      const json& e = exp[i];
      ct::check(r1[i].cell == e.at("cell").get<int64_t>(),
                id + ": robin cell exact @" + std::to_string(i));
      ct::check(r1[i].h == e.at("h").get<double>(),
                id + ": robin h bit-exact @" + std::to_string(i),
                "native=" + std::to_string(r1[i].h));
      ct::check(r1[i].Tf == e.at("Tf").get<double>(),
                id + ": robin Tf bit-exact @" + std::to_string(i));
    }
    ct::check(r1.size() == r2.size(), id + ": determinism (size)");
    for (std::size_t i = 0; i < r1.size() && i < r2.size(); ++i) {
      ct::check(r1[i].cell == r2[i].cell && r1[i].h == r2[i].h && r1[i].Tf == r2[i].Tf,
                id + ": determinism @" + std::to_string(i));
    }
  }

  return ct::exitCode();
}
