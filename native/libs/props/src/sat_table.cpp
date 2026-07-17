// ============================================================================================
// sat_table.cpp — buildSatTable (contract) + the Fritsch–Carlson interpolator (sat_interp.hpp).
//
// 1:1 port of src/engine/plate/channels/satTable.ts. See that file for the full rationale; the
// mirroring is intentionally line-for-line so the columns come out knot-for-knot identical to
// the TS builder (Amendment 2: default n = 128).
//
// Determinism: no wall clock / RNG; fixed iteration counts; ascending scan orders; deterministic
// binary search for the interpolation interval. Per-pressure PropsError failures drop that whole
// grid row (rows stay aligned); a sigma-only failure keeps the row (sigma back-filled from the
// nearest valid neighbor). Failures surface as SimWarning — buildSatTable never throws out for a
// property failure (it returns an empty table + a critical warning, matching the TS
// `{ table: null }`).
// ============================================================================================
#include "sat_interp.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "cryo/props.hpp"

namespace cryo {
namespace {

constexpr int kDefaultN = 128;
constexpr double kPcritFraction = 0.95;     // stay this far below Pcrit.
constexpr double kDropWarnFraction = 0.1;   // fraction droppable before we warn.
constexpr int kMinValidPoints = 8;          // fewer valid rows ⇒ unusable (E0 fallback).

const char* const kChannelPropsRange = "CHANNEL_PROPS_RANGE";

// The interpolated columns, in a fixed order (matches satTable.ts COLUMN_KEYS). sigma is index
// 12 and handled specially during the build (nearest-neighbor fill when only sigma fails).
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

// Format a double in exponential form with 3 significant decimals, like JS toExponential(3),
// for warning text (never part of a parity gate).
std::string toExp3(double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.3e", v);
  return std::string(buf);
}

// Back-fill placeholders (rows where missing[i]) from the nearest valid neighbor. Ties resolve to
// the LEFT neighbor for determinism. If every row is missing, fill 0 and return false. Returns
// whether the column had at least one valid row. Verbatim from satTable.ts backfillColumn.
bool backfillColumn(std::vector<double>& col, const std::vector<bool>& missing) {
  const std::size_t nRows = col.size();
  bool anyValid = false;
  for (std::size_t i = 0; i < nRows; ++i) {
    if (!missing[i]) {
      anyValid = true;
      break;
    }
  }
  if (!anyValid) {
    for (std::size_t i = 0; i < nRows; ++i) col[i] = 0;
    return false;
  }
  for (std::size_t i = 0; i < nRows; ++i) {
    if (!missing[i]) continue;
    bool filled = false;
    for (std::size_t d = 1; d < nRows; ++d) {
      // left neighbor
      if (i >= d && !missing[i - d]) {
        col[i] = col[i - d];
        filled = true;
        break;
      }
      // right neighbor
      const std::size_t right = i + d;
      if (right < nRows && !missing[right]) {
        col[i] = col[right];
        filled = true;
        break;
      }
    }
    if (!filled) col[i] = 0;  // unreachable given anyValid, but keeps it finite
  }
  return true;
}

}  // namespace

// --------------------------------------------------------------------------------------------
// buildSatTable (declared in cryo/props.hpp)
// --------------------------------------------------------------------------------------------
SatTable buildSatTable(PropsAPI& props, const std::string& fluid, double pLo, double pHi, int n,
                       std::vector<SimWarning>& warnings, SatTableColumns columns) {
  const int count = std::max(2, n);
  // D-E8γ-4: in 'eos' the transport columns (muF/muG/kF/kG) are evaluated softly (like sigma),
  // not row-gating. 'full' (the default) is byte-identical to the pre-γ builder.
  const bool softTransport = columns == SatTableColumns::Eos;

  SatTable empty;  // returned (with fluid tag) on a fatal build failure.
  empty.fluid = fluid;

  // --- Scalars via the PropsAPI helpers. A failure here is fatal for the table. ---
  double Pcrit, Tcrit, molarMass;
  try {
    Pcrit = props.Pcrit(fluid);
    Tcrit = props.Tcrit(fluid);
    // PropsSI('M', …) returns molar mass in kg/mol. Evaluate at a saturated-liquid state on the
    // (unclamped) low bound so the call sits inside the dome; M is state-independent.
    molarMass = props.props("M", "P", pLo, "Q", 0, fluid);
  } catch (const PropsError& err) {
    warnings.push_back({kChannelPropsRange, WarningSeverity::Critical,
                        "buildSatTable('" + fluid +
                            "'): could not read critical point / molar mass — " + err.what()});
    return empty;
  }

  // --- Clamp the requested range into the fluid's usable window. ---
  double lo = pLo;
  double hi = pHi;
  try {
    const double pmin = props.Pmin(fluid);
    if (std::isfinite(pmin)) lo = std::max(lo, pmin);
  } catch (const PropsError&) {
    // Pmin is best-effort; a failure just means we keep the caller's pLo.
  }
  if (std::isfinite(Pcrit) && Pcrit > 0) hi = std::min(hi, kPcritFraction * Pcrit);

  if (!(lo > 0) || !(hi > lo)) {
    warnings.push_back({kChannelPropsRange, WarningSeverity::Critical,
                        "buildSatTable('" + fluid + "'): empty pressure range after clamping [" +
                            std::to_string(lo) + ", " + std::to_string(hi) + "] Pa (requested [" +
                            std::to_string(pLo) + ", " + std::to_string(pHi) + "])."});
    return empty;
  }

  // --- Log-spaced ascending pressure grid. ---
  const double lnLo = std::log(lo);
  const double lnHi = std::log(hi);

  std::vector<double> P;
  std::vector<double> cols[kNumCols];
  std::vector<bool> sigmaMissing;
  // D-E8γ-4: per-transport-column missing trackers (all false in 'full', where transport is
  // row-gating so a kept row always has valid transport). Parallel to the kept rows.
  std::vector<bool> transportMissing[4];  // muF, muG, kF, kG (in kMuF..kKG order)

  // Evaluate one soft property; a PropsError marks it missing (returns nullopt).
  const auto softProp = [&](const char* out, double q, double Pi) -> std::optional<double> {
    try {
      return props.props(out, "P", Pi, "Q", q, fluid);
    } catch (const PropsError&) {
      return std::nullopt;
    }
  };

  for (int i = 0; i < count; ++i) {
    const double lnP = lnLo + ((lnHi - lnLo) * i) / (count - 1);
    const double Pi = std::exp(lnP);

    // Evaluate every row-gating column first. If ANY throws, drop the whole grid point (rows stay
    // aligned). In 'full' the transport columns are row-gating too (evaluated here); in 'eos' they
    // carry a 0 placeholder here and are evaluated softly below.
    double row[kSigma];  // 12 non-sigma columns
    bool ok = true;
    try {
      row[kTbubble] = props.props("T", "P", Pi, "Q", 0, fluid);
      row[kTdew] = props.props("T", "P", Pi, "Q", 1, fluid);
      row[kHF] = props.props("H", "P", Pi, "Q", 0, fluid);
      row[kHG] = props.props("H", "P", Pi, "Q", 1, fluid);
      row[kRhoF] = props.props("D", "P", Pi, "Q", 0, fluid);
      row[kRhoG] = props.props("D", "P", Pi, "Q", 1, fluid);
      row[kMuF] = softTransport ? 0 : props.props("V", "P", Pi, "Q", 0, fluid);
      row[kMuG] = softTransport ? 0 : props.props("V", "P", Pi, "Q", 1, fluid);
      row[kKF] = softTransport ? 0 : props.props("L", "P", Pi, "Q", 0, fluid);
      row[kKG] = softTransport ? 0 : props.props("L", "P", Pi, "Q", 1, fluid);
      row[kCpF] = props.props("C", "P", Pi, "Q", 0, fluid);
      row[kCpG] = props.props("C", "P", Pi, "Q", 1, fluid);
    } catch (const PropsError&) {
      ok = false;  // drop this grid point
    }
    if (!ok) continue;

    // sigma is quality-independent; evaluate at Q=0. Failure keeps the row.
    const std::optional<double> sigmaOpt = softProp("I", 0, Pi);
    const bool sigMissing = !sigmaOpt.has_value();
    const double sigmaVal = sigmaOpt.value_or(0);  // placeholder; filled below

    // D-E8γ-4: transport columns — soft ONLY in 'eos'. In 'full' the row values above are
    // authoritative and every tracker stays false (no back-fill, no flag).
    bool mfMiss = false, mgMiss = false, kfMiss = false, kgMiss = false;
    if (softTransport) {
      const std::optional<double> mf = softProp("V", 0, Pi);
      const std::optional<double> mg = softProp("V", 1, Pi);
      const std::optional<double> kf = softProp("L", 0, Pi);
      const std::optional<double> kg = softProp("L", 1, Pi);
      if (!mf.has_value()) mfMiss = true;
      else row[kMuF] = *mf;
      if (!mg.has_value()) mgMiss = true;
      else row[kMuG] = *mg;
      if (!kf.has_value()) kfMiss = true;
      else row[kKF] = *kf;
      if (!kg.has_value()) kgMiss = true;
      else row[kKG] = *kg;
    }

    P.push_back(Pi);
    for (int c = 0; c < kSigma; ++c) cols[c].push_back(row[c]);
    cols[kSigma].push_back(sigmaVal);
    sigmaMissing.push_back(sigMissing);
    transportMissing[0].push_back(mfMiss);
    transportMissing[1].push_back(mgMiss);
    transportMissing[2].push_back(kfMiss);
    transportMissing[3].push_back(kgMiss);
  }

  const int valid = static_cast<int>(P.size());
  const int dropped = count - valid;

  if (valid < kMinValidPoints) {
    warnings.push_back({kChannelPropsRange, WarningSeverity::Critical,
                        "buildSatTable('" + fluid + "'): only " + std::to_string(valid) + "/" +
                            std::to_string(count) + " saturation points computable over [" +
                            toExp3(lo) + ", " + toExp3(hi) + "] Pa (need ≥ " +
                            std::to_string(kMinValidPoints) + ")."});
    return empty;
  }

  if (dropped > kDropWarnFraction * count) {
    warnings.push_back(
        {kChannelPropsRange, WarningSeverity::Warning,
         "buildSatTable('" + fluid + "'): dropped " + std::to_string(dropped) + "/" +
             std::to_string(count) + " saturation points (> " +
             std::to_string(static_cast<int>(std::lround(kDropWarnFraction * 100))) + "%) over [" +
             toExp3(lo) + ", " + toExp3(hi) + "] Pa; interpolation range narrowed."});
  }

  // --- Back-fill sigma at any kept row where sigma failed (sigma all-missing ⇒ 0-fill, no
  // warning: unlike transport, sigma is not gated). ---
  backfillColumn(cols[kSigma], sigmaMissing);

  // D-E8γ-4: back-fill each soft transport column ('eos' only — every tracker is false in 'full',
  // so this is a no-op there). A transport column with ZERO valid rows is zero-filled and named for
  // ONE aggregate warning; the table is then flagged transportValid = false.
  const int transportCol[4] = {kMuF, kMuG, kKF, kKG};
  const char* transportName[4] = {"muF", "muG", "kF", "kG"};
  std::string zeroValidTransport;
  for (int t = 0; t < 4; ++t) {
    const bool anyValid = backfillColumn(cols[transportCol[t]], transportMissing[t]);
    if (!anyValid) {
      if (!zeroValidTransport.empty()) zeroValidTransport += ", ";
      zeroValidTransport += transportName[t];
    }
  }
  if (!zeroValidTransport.empty()) {
    warnings.push_back({kChannelPropsRange, WarningSeverity::Warning,
                        "buildSatTable('" + fluid + "'): transport column(s) [" + zeroValidTransport +
                            "] have no valid saturation points over [" + toExp3(lo) + ", " +
                            toExp3(hi) +
                            "] Pa and were zero-filled — transport-dependent closures are "
                            "unavailable; the EOS/cp/sigma columns are usable."});
  }

  SatTable table;
  table.fluid = fluid;
  table.Pcrit = Pcrit;
  table.Tcrit = Tcrit;
  table.molarMass = molarMass;
  table.P = std::move(P);
  table.Tbubble = std::move(cols[kTbubble]);
  table.Tdew = std::move(cols[kTdew]);
  table.hF = std::move(cols[kHF]);
  table.hG = std::move(cols[kHG]);
  table.rhoF = std::move(cols[kRhoF]);
  table.rhoG = std::move(cols[kRhoG]);
  table.muF = std::move(cols[kMuF]);
  table.muG = std::move(cols[kMuG]);
  table.kF = std::move(cols[kKF]);
  table.kG = std::move(cols[kKG]);
  table.cpF = std::move(cols[kCpF]);
  table.cpG = std::move(cols[kCpG]);
  table.sigma = std::move(cols[kSigma]);
  // Post-assign the flag ONLY when a transport column was zero-filled — present-IFF-false keeps
  // every other table (all 'full' builds, every eos build with valid transport) byte-identical.
  if (!zeroValidTransport.empty()) table.transportValid = false;
  return table;
}

// --------------------------------------------------------------------------------------------
// Fritsch–Carlson monotone cubic (sat_interp.hpp)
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
SatInterp::SatInterp(const SatTable& table) {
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
  double xq = (std::isfinite(P) && P > 0) ? std::log(P) : xLo_;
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

}  // namespace cryo
