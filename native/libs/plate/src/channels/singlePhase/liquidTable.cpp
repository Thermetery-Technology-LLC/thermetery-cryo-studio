// ============================================================================================
// liquidTable.cpp — subcooled-liquid property interpolator
// (1:1 transliteration of src/engine/plate/channels/singlePhase/liquidTable.ts makeLiquidInterp).
//
// Two Fritsch–Carlson axes: props (h/rho/mu/k/cp) over the T grid, and T over the ascending h
// grid (the T↔h inverse). Clamp + sticky-flag behavior verbatim from the TS makeMultiInterp.
// ============================================================================================
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"

#include <cmath>  // std::isfinite

#include "cryo/plate/channels/satTable.hpp"  // fcTangents, hermite

namespace cryo::plate {

LiquidInterp::LiquidInterp(const cryo::LiquidPropTable& table) {
  xT_ = table.T;
  colsT_[0] = table.h;
  colsT_[1] = table.rho;
  colsT_[2] = table.mu;
  colsT_[3] = table.k;
  colsT_[4] = table.cp;
  for (std::size_t c = 0; c < kNumTCols; ++c) tanT_[c] = fcTangents(xT_, colsT_[c]);
  xTLo_ = xT_.front();
  xTHi_ = xT_.back();

  xH_ = table.h;
  colT_ = table.T;
  tanTH_ = fcTangents(xH_, colT_);
  xHLo_ = xH_.front();
  xHHi_ = xH_.back();
}

std::size_t LiquidInterp::findInterval(const std::vector<double>& x, double xq) const {
  std::size_t lo = 0;
  std::size_t hi = x.size() - 1;
  while (hi - lo > 1) {
    const std::size_t mid = (lo + hi) >> 1;
    if (x[mid] <= xq) lo = mid;
    else hi = mid;
  }
  return lo;
}

LiquidState LiquidInterp::atT(double T) {
  double xq;
  if (std::isfinite(T)) {
    xq = T;
  } else {
    xq = xTLo_;
    clampedLow_ = true;
  }
  if (xq <= xTLo_) {
    if (xq < xTLo_) clampedLow_ = true;
    xq = xTLo_;
  } else if (xq >= xTHi_) {
    if (xq > xTHi_) clampedHigh_ = true;
    xq = xTHi_;
  }
  const std::size_t seg = findInterval(xT_, xq);
  auto ev = [&](std::size_t c) {
    return hermite(xT_[seg], xT_[seg + 1], colsT_[c][seg], colsT_[c][seg + 1], tanT_[c][seg],
                   tanT_[c][seg + 1], xq);
  };
  LiquidState s;
  s.T = T;  // echo the requested temperature (matches the TS { T, ... }).
  s.rho = ev(1);
  s.mu = ev(2);
  s.k = ev(3);
  s.cp = ev(4);
  return s;
}

double LiquidInterp::hAtT(double T) {
  double xq;
  if (std::isfinite(T)) {
    xq = T;
  } else {
    xq = xTLo_;
    clampedLow_ = true;
  }
  if (xq <= xTLo_) {
    if (xq < xTLo_) clampedLow_ = true;
    xq = xTLo_;
  } else if (xq >= xTHi_) {
    if (xq > xTHi_) clampedHigh_ = true;
    xq = xTHi_;
  }
  const std::size_t seg = findInterval(xT_, xq);
  return hermite(xT_[seg], xT_[seg + 1], colsT_[0][seg], colsT_[0][seg + 1], tanT_[0][seg],
                 tanT_[0][seg + 1], xq);
}

double LiquidInterp::TfromH(double h) {
  double xq;
  if (std::isfinite(h)) {
    xq = h;
  } else {
    xq = xHLo_;
    clampedLow_ = true;
  }
  if (xq <= xHLo_) {
    if (xq < xHLo_) clampedLow_ = true;
    xq = xHLo_;
  } else if (xq >= xHHi_) {
    if (xq > xHHi_) clampedHigh_ = true;
    xq = xHHi_;
  }
  const std::size_t seg = findInterval(xH_, xq);
  return hermite(xH_[seg], xH_[seg + 1], colT_[seg], colT_[seg + 1], tanTH_[seg], tanTH_[seg + 1],
                 xq);
}

LiquidState LiquidInterp::atH(double h) { return atT(TfromH(h)); }

}  // namespace cryo::plate
