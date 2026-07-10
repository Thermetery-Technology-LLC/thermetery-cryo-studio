// ============================================================================================
// level.cpp — E4/P3 M2 level-from-charge inverse. 1:1 transliteration of
// src/engine/plate/flooded/level.ts (see level.hpp). Double precision throughout, same fold
// order and clamps as the web (the x_char NaN → 0 / +inf → 0.3 deterministic guards are
// pinned there); bisection to |ΔL| < LEVEL_BISECT_TOL with the interval midpoint reported.
// ============================================================================================
#include "level.hpp"

#include <algorithm>
#include <cmath>

namespace cryo::plate {

FreeVolumeProfile buildFreeVolumeProfile(const FreeVolumeGrid& grid, int64_t kminSolid,
                                         int64_t kmaxSolid) {
  const int64_t nxny = grid.nx * grid.ny;
  const double cellVolume = grid.dx * grid.dx * grid.dx;
  const int64_t nLayers = kmaxSolid - kminSolid + 1;
  const std::vector<uint8_t>& solid = *grid.solid;
  FreeVolumeProfile p;
  p.kminSolid = kminSolid;
  p.kmaxSolid = kmaxSolid;
  p.dx = grid.dx;
  p.layerFreeVolume.assign(static_cast<std::size_t>(nLayers), 0.0);
  double total = 0;
  for (int64_t k = kminSolid; k <= kmaxSolid; ++k) {
    int64_t solidCount = 0;
    for (int64_t c = k * nxny; c < (k + 1) * nxny; ++c) {
      if (solid[static_cast<std::size_t>(c)] == 1) solidCount++;
    }
    const double v = static_cast<double>(nxny - solidCount) * cellVolume;
    p.layerFreeVolume[static_cast<std::size_t>(k - kminSolid)] = v;
    total += v;
  }
  p.totalFreeVolume = total;
  return p;
}

// Same body, same argument order as cryo::cycle::ziviVoidFraction (lineLoss.cpp) — the
// deliberate local copy the level tests pin bit-identical on both sides.
double ziviVoidFraction(double x, double rhoG, double rhoF) {
  // JS Math.min/max PROPAGATE NaN while std::min/max return the first argument on an
  // unordered compare — mirror JS exactly (Gate-P3 finding: unreachable through
  // characteristicQuality's !(x > 0) guard, but the "same body" pin must hold for any
  // future caller).
  if (std::isnan(x)) return x;
  const double q = std::min(1.0, std::max(0.0, x));
  if (q <= 0) return 0;
  if (q >= 1) return 1;
  const double ratio = ((1 - q) / q) * std::pow(rhoG / rhoF, 2.0 / 3);
  return 1 / (1 + ratio);
}

double characteristicQuality(double qLiq, double mdotTotal, double hfg) {
  const double x = (X_CHAR_FACTOR * qLiq) / (mdotTotal * hfg);
  if (!(x > 0)) return 0;  // covers NaN (0/0) and non-positive
  return std::min(x, X_CHAR_MAX);
}

double mixtureDensity(double alpha, double rhoF, double rhoG) {
  return (1 - alpha) * rhoF + alpha * rhoG;
}

double freeVolumeBelow(const FreeVolumeProfile& profile, double levelFraction) {
  const std::size_t n = profile.layerFreeVolume.size();
  const double L = std::min(1.0, std::max(0.0, levelFraction));
  // Level plane in layer units above the bottom of kminSolid. TS keeps `full` a number and
  // prorates with (layers − full); trunc == floor here (layers >= 0).
  const double layers = L * static_cast<double>(n);
  const double fullD = std::floor(layers);
  const std::size_t full = static_cast<std::size_t>(fullD);
  double v = 0;
  for (std::size_t k = 0; k < full && k < n; ++k) v += profile.layerFreeVolume[k];
  if (full < n) v += (layers - fullD) * profile.layerFreeVolume[full];
  return v;
}

LevelSolveResult solveLevelFromCharge(const LevelSolveArgs& args) {
  const FreeVolumeProfile& profile = *args.profile;
  const double rhoMix = args.rhoMix;
  const double rhoG = args.rhoG;
  const double target = args.commandedKg - args.externalInventoryKg;
  const double vTotal = profile.totalFreeVolume;

  struct Masses {
    double liquid;
    double vapor;
  };
  const auto massesAt = [&](double L) -> Masses {
    const double vBelow = freeVolumeBelow(profile, L);
    return {vBelow * rhoMix, (vTotal - vBelow) * rhoG};
  };

  if (target - vTotal * rhoG <= 0) {
    const Masses m = massesAt(0);
    return {0, m.liquid, m.vapor, LevelEdge::Insufficient};
  }
  if (vTotal * rhoMix - target < 0) {
    const Masses m = massesAt(1);
    return {1, m.liquid, m.vapor, LevelEdge::Overcharged};
  }

  double lo = 0;
  double hi = 1;
  while (hi - lo > LEVEL_BISECT_TOL) {
    const double mid = 0.5 * (lo + hi);
    const Masses m = massesAt(mid);
    // f(mid) = liquid + vapor − target; monotone increasing in the level.
    if (m.liquid + m.vapor - target >= 0) hi = mid;
    else lo = mid;
  }
  const double L = 0.5 * (lo + hi);
  const Masses m = massesAt(L);
  return {L, m.liquid, m.vapor, LevelEdge::None};
}

}  // namespace cryo::plate
