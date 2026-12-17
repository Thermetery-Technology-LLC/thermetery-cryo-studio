// Fixed-flow Robin exchange. The solid uses the production CPU backend and assembly cache.
#include "seam.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

#include "energy.hpp"
#include "faces.hpp"
#include "probe_math.hpp"

namespace e19a {
namespace {
namespace cc = cryo::conduction;

double total(Pool& pool, const std::vector<double>& x) {
  return sumFixed(pool, x.data(), static_cast<int64_t>(x.size()));
}

// Port mass fluxes are signed along the positive coordinate axis. Use the actual
// inflow term in the absolute-temperature run, including its measured mass imbalance.
std::vector<double> portDuty(Pool& pool, const Geometry& g, const Mac& mac, const Flow& flow,
                             const std::vector<double>& theta, const Props& props, double tin, double& mixedK) {
  std::vector<double> q(g.nBores), out(g.nBores), mass(g.nBores);
  for (int b = 0; b < g.nBores; ++b) {
    const auto& outlet = g.outflow[b];
    const auto& inlet = g.inflow[b];
    std::vector<double> m(outlet.size()), heat(outlet.size() + inlet.size());
    forEach(pool, static_cast<int64_t>(heat.size()), [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) {
        const auto j = static_cast<std::size_t>(i);
        const bool exiting = j < outlet.size();
        const auto& port = exiting ? outlet[j] : inlet[j - outlet.size()];
        const auto f = mac.cellFace[6LL * port.fluid + port.dir];
        const double mdot = (port.dir % 2 ? 1 : -1) * flow.m[port.dir / 2][f];
        if (exiting) m[j] = mdot;
        heat[j] = mdot * props.cp * (exiting ? theta[port.fluid] : tin);
      }
    });
    q[b] = total(pool, heat);
    out[b] = sumFixed(pool, heat.data(), static_cast<int64_t>(outlet.size()));
    mass[b] = total(pool, m);
  }
  const double mdot = total(pool, mass);
  if (!(mdot > 0)) throw std::runtime_error("seam: no net outflow");
  mixedK = props.Tin - tin + total(pool, out) / (mdot * props.cp);
  return q;
}

}  // namespace

bool SeamRun::recordEnergy(const EnergyResult& energy, bool dcLagged) {
  bicgFailures += energy.bicgFailures;
  if (energy.sweepCapReached && !(dcLagged && energy.sweeps == 1)) ++sweepCaps;
  return bicgFailures == 0 && sweepCaps == 0;
}

std::vector<std::string> outerHeader(int bores) {
  std::vector<std::string> h{"k", "fNorm", "lambda", "omega", "dThetaMax", "Qwall", "Qadv", "Qsolid",
                             "Pdie", "qRes", "heatClosed", "pcgIts", "pcgRelRes", "bicgIts", "sweeps",
                             "sweepCapReached", "bicgFailures", "fluidBalance", "solidBalance"};
  for (int b = 0; b < bores; ++b) {
    h.push_back("Qwall" + fmt(b));
    h.push_back("Qadv" + fmt(b));
    h.push_back("Qsolid" + fmt(b));
  }
  return h;
}

SeamRun runSeam(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, const Flow& flow,
                const SeamControls& c, cc::ConductionBackend& solid, int threads, TsvWriter& outer) {
  SeamRun r;
  const double tin = c.production ? props.Tin : 0;
  const double area = g.dx * g.dx;
  const double conductance = area / (g.dx / (2 * c.ks) + g.dx / (2 * props.kf));
  const int64_t nWet = static_cast<int64_t>(g.wettedSolid.size());
  cc::ConductionProblem p;
  p.nx = g.nx;
  p.ny = g.ny;
  p.nz = g.nz;
  p.dx = g.dx;
  p.k = c.ks;
  p.solid = g.solidFrozen;
  p.tolerance = c.solidTol;
  p.maxIterations = c.solidMaxIt;
  const auto& d = c.dieMm;
  const auto loaded = cc::findLoadedCells({g.nx, g.ny, g.nz, g.dx, p.solid.get()},
                                          {d[0] * 1e-3, d[1] * 1e-3, d[2] * 1e-3, d[3] * 1e-3});
  if (loaded.empty()) throw std::runtime_error("seam: die misses the plate");
  r.loadedCells = static_cast<int64_t>(loaded.size());
  const double watts = c.powerW / static_cast<double>(loaded.size());
  for (auto cell : loaded) p.neumann.push_back({cell, watts});

  // Geometry already has fed-channel order, preserving collectBoundaryFaces order within a bore.
  std::vector<int64_t> begin(g.nBores + 1);
  int64_t face = 0;
  for (int b = 0; b < g.nBores; ++b) {
    begin[b] = face;
    while (face < nWet && g.bore[g.wettedFluid[face]] == b) ++face;
    if (face == begin[b]) throw std::runtime_error("seam: empty Robin group");
  }
  if (face != nWet) throw std::runtime_error("seam: Robin order is not grouped by bore");
  begin.back() = nWet;
  const auto perBore = [&](const std::vector<double>& q) {
    std::vector<double> result(g.nBores);
    for (int b = 0; b < g.nBores; ++b)
      result[b] = sumFixed(pool, q.data() + begin[b], begin[b + 1] - begin[b]);
    return result;
  };
  p.robin.resize(nWet);
  std::vector<double> Gsf(nWet), wall(nWet), qWall(nWet), qSolid(nWet), delta(nWet);
  forEach(pool, nWet, [&](int64_t lo, int64_t hi) {
    for (int64_t f = lo; f < hi; ++f) {
      Gsf[f] = g.wettedIsCap[f] ? 0.0 : conductance;
      p.robin[f] = {g.wettedSolid[f], Gsf[f] / area, tin};
    }
  });

  // Bootstrap with no initial field, then consume each previous field as a frozen warm start.
  cc::ConductionSolution sol;
  const auto solveSolid = [&] {
    if (!sol.T.empty()) p.initialT = cc::freezeField(std::move(sol.T));
    sol = solid.solve(p, threads);
    p.initialT.reset();
    if (!sol.ok || sol.T.size() != g.solid.size() || sol.excludedPower != 0)
      throw std::runtime_error("seam: conduction failed or excluded power: " + sol.error);
    forEach(pool, nWet, [&](int64_t lo, int64_t hi) {
      for (int64_t f = lo; f < hi; ++f) {
        const auto& robin = p.robin[f];
        const double t = sol.T[robin.cell];
        delta[f] = t - wall[f];
        qSolid[f] = robin.h * area * (t - robin.Tf);
      }
    });
  };
  solveSolid();
  r.bootstrapIterations = sol.iterations;
  wall = delta;  // wall started at zero
  auto prevDuty = perBore(qSolid);

  EnergyControls ec;
  ec.energyTol = c.energyTol;
  ec.sweepTolK = c.sweepTolK;
  if (c.dcLagged) ec.maxSweeps = 1;
  EnergyExtras ex;
  std::array<std::vector<double>, 3> inflow;
  if (c.production) {
    for (int a = 0; a < 3; ++a) inflow[a].assign(mac.F[a].kind.size(), tin);
    ex.inflowTheta = &inflow;
  }
  std::vector<double> theta(g.fluidCells(), tin), used = theta, diff;
  std::vector<double> logLambda;
  bool zeroLambda = false;
  double prevNorm = std::numeric_limits<double>::infinity(), prevOmega = 1;
  int growth = 0, nondecreasing = 0;
  if (c.production) r.status = "refused";
  for (int k = 1; k <= (c.production ? 29 : c.guard); ++k) {
    diff = theta;
    const auto e = solveEnergy(pool, g, mac, props, flow, Gsf, wall, ec, theta, c.production ? &ex : nullptr);
    const bool energyOk = r.recordEnergy(e, c.dcLagged);
    forEach(pool, g.fluidCells(), [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) {
        diff[i] = theta[i] - diff[i];
        used[i] = c.alphaF * theta[i] + (1 - c.alphaF) * used[i];
      }
    });
    const double change = maxAbs(pool, diff.data(), g.fluidCells());
    if (!std::isfinite(change)) throw std::runtime_error("seam: nonfinite energy result");
    forEach(pool, nWet, [&](int64_t lo, int64_t hi) {
      for (int64_t f = lo; f < hi; ++f) {
        const auto i = g.wettedFluid[f];
        qWall[f] = Gsf[f] * (wall[f] - theta[i]);
        p.robin[f].Tf = used[i];
      }
    });
    solveSolid();
    r.steps = k;
    r.fNorm = maxAbs(pool, delta.data(), nWet);
    if (!std::isfinite(r.fNorm)) throw std::runtime_error("seam: nonfinite wall temperature");
    const double lambda = r.fNorm / prevNorm;
    if (prevOmega == 0.25) {
      r.afterSafeguard.push_back(lambda);
    } else if (prevNorm >= 1e-6 && prevNorm <= 1e-1) {
      ++r.lambdaCount;
      r.lambdaMax = std::max(r.lambdaMax, lambda);
      if (lambda == 0) zeroLambda = true;
      else logLambda.push_back(probe_math::logPositive(lambda));
    }
    growth = r.fNorm > prevNorm ? growth + 1 : 0;
    nondecreasing = r.fNorm >= prevNorm ? nondecreasing + 1 : 0;
    const double omega = growth >= 2 ? 0.25 : 1.0;
    if (omega == 0.25) {
      ++r.safeguards;
      growth = 0;
    }
    forEach(pool, nWet, [&](int64_t lo, int64_t hi) {
      for (int64_t f = lo; f < hi; ++f) wall[f] += omega * delta[f];
    });

    const auto fluid = perBore(qWall);
    const auto duty = perBore(qSolid);
    const auto adv = portDuty(pool, g, mac, flow, theta, props, tin, r.outletMixedK);
    const double qw = total(pool, fluid), qs = total(pool, duty), qa = total(pool, adv);
    bool heatClosed = true;
    double qRes = 0;
    for (int b = 0; b < g.nBores; ++b) {
      qRes = std::max(qRes, std::abs(duty[b] - prevDuty[b]) /
                                std::max(std::abs(prevDuty[b]), 0.02 * std::max(c.powerW, 1.0)));
      if (!(std::abs(fluid[b] - adv[b]) <= 1e-4 + 1e-3 * std::abs(fluid[b]))) heatClosed = false;
    }
    const bool fluidOk = std::abs(qw - qa) <= 1e-9 + 1e-8 * std::abs(qw);
    const bool solidOk = std::abs(c.powerW - qs) <= 1e-6 * c.powerW;
    r.partialBalances = r.partialBalances && fluidOk && solidOk;
    r.ledgerFinal = std::abs(c.powerW - qa);
    outer.col(k);
    outer.col(r.fNorm);
    if (k == 1) outer.col("null");
    else outer.col(lambda);
    outer.col(omega);
    outer.col(change);
    outer.col(qw);
    outer.col(qa);
    outer.col(qs);
    outer.col(c.powerW);
    outer.col(qRes);
    outer.col(int(heatClosed));
    outer.col(sol.iterations);
    outer.col(sol.residual);
    outer.col(e.bicgIterations);
    outer.col(e.sweeps);
    outer.col(int(r.sweepCaps != 0));
    outer.col(e.bicgFailures);
    outer.col(int(fluidOk));
    outer.col(int(solidOk));
    for (int b = 0; b < g.nBores; ++b) {
      outer.col(fluid[b]);
      outer.col(adv[b]);
      outer.col(duty[b]);
    }
    outer.endRow();
    prevNorm = r.fNorm;
    prevOmega = omega;
    prevDuty = duty;

    if (!energyOk) {
      // Keep the failed row in outer.tsv for diagnosis. A partially converged
      // fluid map cannot establish seam contraction or an acceptance count.
      r.kProduction = r.kTight = -1;
      r.lambdaCount = 0;
      r.afterSafeguard.clear();
      break;
    }
    if (r.kTight < 0 && r.fNorm < 1e-6) r.kTight = k;
    if (r.kProduction < 0 && r.fNorm < 0.05 && qRes < 0.01 && heatClosed) {
      r.kProduction = k;
      r.ledgerProduction = r.ledgerFinal;
      if (c.production) {
        solveSolid();  // polish with exactly the accepted Robin set, outside the evaluation cap
        r.polishIterations = sol.iterations;
        r.solidLedgerPolish = std::abs(c.powerW - total(pool, qSolid));
        r.polishBalance = r.ledgerFinal <= 1e-3 + 0.01 * c.powerW;
        if (r.polishBalance) r.status = "accepted";
        break;
      }
    }
    if (!c.production && (r.fNorm < c.stopK || (r.fNorm < c.floorK && nondecreasing >= 5))) {
      r.status = r.fNorm < c.stopK ? "converged" : "floor";
      break;
    }
  }
  if (r.lambdaCount && !zeroLambda)
    r.lambdaAsym = probe_math::expMean(total(pool, logLambda) / r.lambdaCount);
  for (std::size_t i = 0; i < sol.T.size(); ++i)
    if (g.solid[i]) r.peakSolidTheta = std::max(r.peakSolidTheta, sol.T[i] - tin);
  r.finalBalance = r.ledgerFinal <= 1e-6 * c.powerW;
  return r;
}

std::string seamResultJson(const Geometry& g, const SeamControls& c, const SeamRun& r, double mdot) {
  JsonWriter j;
  j.kv("schema", "e19-alpha-seam-1");
  j.kv("case", caseName(g.kind));
  j.kv("cpm", g.cpm);
  j.kv("mdotTotal", mdot);
  j.kv("production", c.production);
  j.kv("ks", c.ks);
  j.kv("alphaF", c.alphaF);
  j.kv("powerW", c.powerW);
  j.kvArray("dieMm", std::vector<double>(c.dieMm.begin(), c.dieMm.end()));
  j.kv("loadedCells", r.loadedCells);
  j.kv("robinGroupedByBore", countGeometry(g).robinGroupedByBore);
  j.kv("solidTol", c.solidTol);
  j.kv("energyTol", c.energyTol);
  j.kv("sweepTolK", c.sweepTolK);
  j.kv("dcLagged", c.dcLagged);
  j.kv("status", r.status);
  j.kv("steps", r.steps);
  j.kv("kProduction", r.kProduction);
  j.kv("evalsProduction", r.kProduction < 0 ? -1 : r.kProduction + 1);
  j.kv("kTight", r.kTight);
  j.kv("evalsTight", r.kTight < 0 ? -1 : r.kTight + 1);
  j.kv("fNormFinal", r.fNorm);
  j.kvRaw("floor", r.status == "floor" ? fmt(r.fNorm) : "null");
  j.kv("lambdaCount", r.lambdaCount);
  j.kvRaw("lambdaAsym", r.lambdaCount ? fmt(r.lambdaAsym) : "null");
  j.kvRaw("lambdaMax", r.lambdaCount ? fmt(r.lambdaMax) : "null");
  j.kvArray("lambdaAfterSafeguard", r.afterSafeguard);
  j.kv("safeguards", r.safeguards);
  j.kvRaw("predictedG7bK", r.lambdaCount && r.lambdaAsym < 1 ? fmt(0.05 * r.lambdaAsym / (1 - r.lambdaAsym)) : "null");
  j.kv("outletMixedK", r.outletMixedK);
  j.kv("peakSolidTheta", r.peakSolidTheta);
  j.kv("bootstrapIterations", r.bootstrapIterations);
  j.kv("bicgFailures", r.bicgFailures);
  j.kv("sweepCaps", r.sweepCaps);
  j.kvRaw("ledgerProductionW", r.kProduction < 0 ? "null" : fmt(r.ledgerProduction));
  j.kv("ledgerFinalW", r.ledgerFinal);
  j.kv("partialBalances", r.partialBalances);
  if (c.production && r.kProduction > 0) {
    j.kv("polishIterations", r.polishIterations);
    j.kv("solidLedgerPolishW", r.solidLedgerPolish);
    j.kv("polishBalance", r.polishBalance);
  }
  if (!c.production) j.kv("v10", r.v10());
  return j.finish();
}

}  // namespace e19a
