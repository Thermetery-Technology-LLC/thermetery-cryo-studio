// ============================================================================================
// satTable.cpp — N4.2 [O] port target: the COOLPROP-FREE interpolator half of the SatTable.
//
// This is a FAITHFUL COPY of the proven props-lane interpolator (native/libs/props/src/
// sat_table.cpp, gated by props::sat_interp) — SatInterp / fcTangents / hermite — with ONLY the
// namespace changed (cryo → cryo::plate). Copied (not re-transliterated) to avoid drift: the
// props impl is a version-verified port of makeSatInterp() from src/engine/plate/channels/
// satTable.ts (Fritsch–Carlson monotone cubic in x = ln P, sticky clamp flags). The *build* side
// (buildSatTable) is NOT ported here — it stays in cryo_props; the plate lab is COOLPROP-free and
// every fixture embeds its SatTable verbatim.  makeSatInterp() is defined inline in the header.
//
// Determinism: no wall clock / RNG; ascending scan orders; deterministic binary search for the
// interpolation interval.
// ============================================================================================
#include "cryo/plate/channels/satTable.hpp"

#include <cmath>

namespace cryo::plate {
namespace {

// The interpolated columns, in a fixed order (matches satTable.ts COLUMN_KEYS). sigma is index 12.
enum Col {
  kTbubble = 0,
  kTdew,
  kHF,
  kHG,
  kRhoF,
  kRhoG,
  kMuF,
  kMuG,
  kKF,
  kKG,
  kCpF,
  kCpG,
  kSigma,
  kNumCols  // == 13
};

}  // namespace

// --------------------------------------------------------------------------------------------
// Fritsch–Carlson monotone cubic (satTable.hpp)
// --------------------------------------------------------------------------------------------
std::vector<double> fcTangents(const std::vector<double>& x, const std::vector<double>& y) {
  const std::size_t n = x.size();
  std::vector<double> m(n, 0.0);
  if (n == 1) {
    m[0] = 0;
    return m;
  }
  std::vector<double> d(n - 1);
  std::vector<double> h(n - 1);
  for (std::size_t i = 0; i < n - 1; ++i) {
    h[i] = x[i + 1] - x[i];
    d[i] = (y[i + 1] - y[i]) / h[i];
  }
  m[0] = d[0];
  m[n - 1] = d[n - 2];
  for (std::size_t i = 1; i < n - 1; ++i) {
    const double dPrev = d[i - 1];
    const double dCurr = d[i];
    if (dPrev * dCurr <= 0) {
      m[i] = 0;
    } else {
      const double w1 = 2 * h[i] + h[i - 1];
      const double w2 = h[i] + 2 * h[i - 1];
      m[i] = (w1 + w2) / (w1 / dPrev + w2 / dCurr);
    }
  }
  return m;
}

double hermite(double x0, double x1, double y0, double y1, double m0, double m1, double xq) {
  const double hSeg = x1 - x0;
  const double t = (xq - x0) / hSeg;
  const double t2 = t * t;
  const double t3 = t2 * t;
  const double h00 = 2 * t3 - 3 * t2 + 1;
  const double h10 = t3 - 2 * t2 + t;
  const double h01 = -2 * t3 + 3 * t2;
  const double h11 = t3 - t2;
  return h00 * y0 + h10 * hSeg * m0 + h01 * y1 + h11 * hSeg * m1;
}

// --------------------------------------------------------------------------------------------
// SatInterp
// --------------------------------------------------------------------------------------------
SatInterp::SatInterp(const cryo::SatTable& table) {
  const std::size_t nRows = table.P.size();
  x_.resize(nRows);
  for (std::size_t i = 0; i < nRows; ++i) x_[i] = std::log(table.P[i]);

  // Copy columns in the fixed COLUMN_KEYS order.
  const std::vector<double>* src[kNumCols] = {
      &table.Tbubble, &table.Tdew, &table.hF,  &table.hG,  &table.rhoF, &table.rhoG, &table.muF,
      &table.muG,     &table.kF,   &table.kG,   &table.cpF, &table.cpG,  &table.sigma};
  for (std::size_t c = 0; c < kNumCols; ++c) {
    cols_[c] = *src[c];
    tangents_[c] = fcTangents(x_, cols_[c]);
  }

  xLo_ = x_.front();
  xHi_ = x_.back();
}

// Deterministic binary search: largest i with x[i] <= xq, in [0, nRows-2].
std::size_t SatInterp::findInterval(double xq) const {
  std::size_t lo = 0;
  std::size_t hi = x_.size() - 1;
  while (hi - lo > 1) {
    const std::size_t mid = (lo + hi) >> 1;
    if (x_[mid] <= xq) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  return lo;
}

double SatInterp::evalColumn(std::size_t col, std::size_t seg, double xq) const {
  const std::vector<double>& y = cols_[col];
  const std::vector<double>& m = tangents_[col];
  return hermite(x_[seg], x_[seg + 1], y[seg], y[seg + 1], m[seg], m[seg + 1], xq);
}

SatSample SatInterp::at(double P) {
  double xq;
  if (std::isfinite(P) && P > 0) {
    xq = std::log(P);
  } else {
    // Invalid query (NaN or non-positive P): coerce to the low endpoint AND
    // flag the clamp so the caller emits PROPS_TABLE_CLAMP — an invalid input
    // is an out-of-range input, not a silent "exactly at row 0".
    xq = xLo_;
    clampedLow_ = true;
  }
  if (xq <= xLo_) {
    if (xq < xLo_) clampedLow_ = true;
    xq = xLo_;  // at or below the low endpoint ⇒ clamp to row 0 (segment 0, t=0).
  } else if (xq >= xHi_) {
    if (xq > xHi_) clampedHigh_ = true;
    xq = xHi_;
  }
  const std::size_t seg = findInterval(xq);

  SatSample s;
  s.Tbubble = evalColumn(kTbubble, seg, xq);
  s.Tdew = evalColumn(kTdew, seg, xq);
  s.hF = evalColumn(kHF, seg, xq);
  s.hG = evalColumn(kHG, seg, xq);
  s.rhoF = evalColumn(kRhoF, seg, xq);
  s.rhoG = evalColumn(kRhoG, seg, xq);
  s.muF = evalColumn(kMuF, seg, xq);
  s.muG = evalColumn(kMuG, seg, xq);
  s.kF = evalColumn(kKF, seg, xq);
  s.kG = evalColumn(kKG, seg, xq);
  s.cpF = evalColumn(kCpF, seg, xq);
  s.cpG = evalColumn(kCpG, seg, xq);
  s.sigma = evalColumn(kSigma, seg, xq);
  s.hfg = s.hG - s.hF;
  return s;
}

}  // namespace cryo::plate
