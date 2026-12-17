// Robin exchange on a fixed flow field (plan 3.1-3.5).
#pragma once

#include <array>
#include <string>
#include <vector>

#include "common.hpp"
#include "cryo/conduction.hpp"
#include "mac.hpp"

namespace e19a {

struct SeamControls {
  double ks = 390;
  double alphaF = 1;
  double powerW = 100;
  std::array<double, 4> dieMm{{30, 20, 20, 20}};
  double solidTol = 1e-12;
  double energyTol = 1e-12;
  double stopK = 1e-7;
  int guard = 1000;
  double floorK = 1e-5;
  double sweepTolK = 1e-10;
  bool dcLagged = false;
  bool production = false;
  int solidMaxIt = 200000;
};

struct EnergyResult;

struct SeamRun {
  std::string status = "not converged";
  int steps = 0, kProduction = -1, kTight = -1, safeguards = 0;
  int64_t bootstrapIterations = 0, polishIterations = 0, loadedCells = 0;
  int bicgFailures = 0, sweepCaps = 0;
  bool partialBalances = true, finalBalance = false, polishBalance = false;
  double fNorm = 0, lambdaAsym = 0, lambdaMax = 0;
  int lambdaCount = 0;
  std::vector<double> afterSafeguard;
  double peakSolidTheta = 0, outletMixedK = 0;
  double ledgerProduction = 0, ledgerFinal = 0, solidLedgerPolish = 0;

  // A lagged evaluation deliberately takes exactly one sweep (S5L).
  bool recordEnergy(const EnergyResult& energy, bool dcLagged);
  bool v10() const {
    return sweepCaps == 0 && bicgFailures == 0 && partialBalances && (status == "not converged" || finalBalance);
  }
};

std::vector<std::string> outerHeader(int bores);
SeamRun runSeam(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, const Flow& flow,
                const SeamControls& c, cryo::conduction::ConductionBackend& solid, int threads, TsvWriter& outer);
std::string seamResultJson(const Geometry& g, const SeamControls& c, const SeamRun& r, double mdot);

}  // namespace e19a
