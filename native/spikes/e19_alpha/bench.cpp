// B11. K=0 does the same setup as K>0, including the start projection for momentum.
// Keep the benchmark problem fixed across solves. Only deterministic data go into result.json.
#include "bench.hpp"

#include <cstdint>
#include <stdexcept>
#include <vector>

#include "bicgstab.hpp"
#include "mac.hpp"
#include "momentum.hpp"
#include "poisson.hpp"
#include "projection.hpp"

namespace e19a {

std::string benchJson(Pool& pool, const Geometry& g, int threads, BenchKind kind, int repeat) {
  constexpr double mdot = 0.003;  // SP3, kg/s
  const FlowControls fc;
  const Mac mac = buildMac(g);
  Flow flow = initialFlow(g, mac, mdot);
  PoissonWrapper pw(g, threads);
  std::vector<double> rhs, x;
  std::vector<int64_t> iterations;
  std::vector<double> residuals;
  const bool poisson = kind == BenchKind::Poisson;
  if (poisson) {
    // The cold projection of the starting field (unit pseudo-step).
    cellDivergence(pool, g, mac, flow, rhs);
    for (double& q : rhs) q = -q;
    for (int k = 0; k < repeat; ++k) {
      const auto result = pw.solve(rhs, x, false, fc.poissonTol);
      if (!result.ok) throw std::runtime_error("bench-poisson failed to converge");
      iterations.push_back(result.iterations);
      residuals.push_back(result.relRes);
    }
  } else {
    // First u-momentum operator after projection. Reuse the operator and restart from
    // the same projected row velocities for every solve (ruling 24).
    const Props props;
    std::vector<double> phi;
    if (!projectStartField(pool, g, mac, pw, flow, fc.poissonTol, phi).ok)
      throw std::runtime_error("bench-bicgstab start projection failed");
    const auto topo = buildMomentumTopology(g, mac, 0);
    const double dtau = dtauFromRule(true, 0.03, mdot, props, g.dx);
    Op7 A;
    assembleMomentum(pool, g, mac, topo, props, flow, dtau, Scheme::VanLeer, A, rhs);
    const auto initial = rowVelocities(mac, props, g.dx, 0, flow);
    for (int k = 0; k < repeat; ++k) {
      x = initial;
      const auto result = bicgstab(pool, A, rhs.data(), x.data(), fc.bicgTol, fc.bicgMax);
      if (result.status != KrylovStatus::Converged)
        throw std::runtime_error(std::string("bench-bicgstab failed: ") + krylovStatusName(result.status));
      iterations.push_back(result.iterations);
      residuals.push_back(result.trueRelRes);
    }
  }

  int64_t total = 0;
  for (const auto it : iterations) total += it;
  const auto n = static_cast<int64_t>(rhs.size());
  JsonWriter j;
  j.kv("schema", "e19-alpha-bench-1");
  j.kv("mode", poisson ? "bench-poisson" : "bench-bicgstab");
  j.kv("case", caseName(g.kind));
  j.kv("cpm", g.cpm);
  j.kv("mdotTotal", mdot);
  j.kv("repeat", repeat);
  j.kv("unknowns", n);
  j.kv("tolerance", poisson ? fc.poissonTol : fc.bicgTol);
  j.kvArray("iterations", iterations);
  j.kv("totalIterations", total);
  j.kvArray("relativeResiduals", residuals);
  if (repeat) j.kv("solutionNorm", norm2Fixed(pool, x.data(), n));
  return j.finish();
}

}  // namespace e19a
