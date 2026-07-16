// ============================================================================================
// scTable.cpp — supercritical property table build + C¹ interpolator
// (1:1 transliteration of src/engine/plate/channels/supercritical/propTable.ts).
//
// Build: uniform base grid + accuracy-based deterministic refinement (bisect the interval
// containing Tpc until the midpoint LINEAR cp interpolation error ≤ CP_REFINE_TOL or the depth
// budget is spent) + the ≥90% cp-capture assertion. All refinement inputs are (band, source)
// only — byte-deterministic. Interp: the LiquidInterp twin (same clamp + sticky-flag behavior).
// ============================================================================================
#include "cryo/plate/channels/supercritical/scTable.hpp"

#include <cmath>  // std::isfinite, std::abs

#include "cryo/plate/channels/satTable.hpp"  // fcTangents, hermite

namespace cryo::plate {

namespace {

constexpr int TPC_SCAN_N = 4096;
// The stop metric is the LINEAR midpoint error; runtime lookups use the FC cubic. The linear proxy
// is an intentional, CONSERVATIVE bound on the cubic error near the cp peak (FC flattens at a local
// max), backstopped by the ≥90% cp-capture assertion + the dense full-band refinement. Mirror of
// propTable.ts CP_REFINE_TOL (review physics#5).
constexpr double CP_REFINE_TOL = 0.02;
// Insertion budget for the FULL-BAND accuracy refinement (mirror of MAX_BAND_REFINE_NODES).
constexpr int MAX_BAND_REFINE_NODES = 192;
// The refinement ALSO keeps bisecting until the tabulated cp peak captures this fraction of the
// scanned cp maximum — a midpoint-error test alone can false-stop while the peak between the
// nodes is unresolved (the review-physics#3 miss; found by this port's [300,400]/32 test band).
// Mirror of CP_REFINE_CAPTURE (propTable.ts).
constexpr double CP_REFINE_CAPTURE = 0.95;
constexpr int MAX_REFINE_DEPTH = 24;
constexpr double CP_CAPTURE_MIN = 0.9;
constexpr int MIN_VALID_POINTS = 8;

const char* SC_PROPS_RANGE = "SC_PROPS_RANGE";

cryo::SimWarning crit(const std::string& msg) {
  return cryo::SimWarning{SC_PROPS_RANGE, cryo::WarningSeverity::Critical, msg};
}

struct Row {
  double h{0}, rho{0}, mu{0}, k{0}, cp{0};
  bool ok{false};
};

Row sampleRow(const ScPropsSource& props, double T) {
  Row r;
  r.h = props.at('H', T);
  r.rho = props.at('D', T);
  r.mu = props.at('V', T);
  r.k = props.at('L', T);
  r.cp = props.at('C', T);
  r.ok = std::isfinite(r.h) && std::isfinite(r.rho) && std::isfinite(r.mu) && std::isfinite(r.k) &&
         std::isfinite(r.cp);
  return r;
}

}  // namespace

ScBuildResult buildSupercriticalPropTable(const ScPropsSource& props, const std::string& fluid,
                                          double tLo, double tHi, double pressure, int nBase) {
  ScBuildResult out;
  const int count = nBase < 2 ? 2 : nBase;

  const double Pcrit = props.Pcrit;
  if (!std::isfinite(Pcrit) || !(Pcrit > 0)) {
    out.warnings.push_back(crit("buildSupercriticalPropTable('" + fluid + "'): could not read Pcrit"));
    return out;
  }

  if (!(tLo > 0) || !(tHi > tLo)) {
    out.warnings.push_back(crit("buildSupercriticalPropTable('" + fluid + "'): empty temperature range"));
    return out;
  }

  // --- fine deterministic scan for Tpc (argmax cp) AND the band cp maximum -------------------
  double Tpc = tLo;
  double cpMaxTrue = -1.0;
  for (int i = 0; i <= TPC_SCAN_N; i++) {
    const double T = tLo + ((tHi - tLo) * static_cast<double>(i)) / TPC_SCAN_N;
    const double cp = props.at('C', T);
    if (!std::isfinite(cp)) continue;
    if (cp > cpMaxTrue) {
      cpMaxTrue = cp;
      Tpc = T;
    }
  }
  if (!(cpMaxTrue > 0)) {
    out.warnings.push_back(crit("buildSupercriticalPropTable('" + fluid + "'): no valid cp over the band"));
    return out;
  }

  // --- uniform base grid ----------------------------------------------------------------------
  std::vector<double> T, h, rho, mu, k, cp;
  for (int i = 0; i < count; i++) {
    const double Ti = tLo + ((tHi - tLo) * static_cast<double>(i)) / (count - 1);
    const Row r = sampleRow(props, Ti);
    if (r.ok) {
      T.push_back(Ti);
      h.push_back(r.h);
      rho.push_back(r.rho);
      mu.push_back(r.mu);
      k.push_back(r.k);
      cp.push_back(r.cp);
    }
  }
  if (static_cast<int>(T.size()) < MIN_VALID_POINTS) {
    out.warnings.push_back(
        crit("buildSupercriticalPropTable('" + fluid + "'): too few computable base points"));
    return out;
  }

  // --- accuracy-based deterministic refinement: bisect the interval containing Tpc -------------
  auto insertAt = [&](double Tm, const Row& r) {
    std::size_t lo = 0;
    std::size_t hi = T.size() - 1;
    while (hi - lo > 1) {
      const std::size_t mid = (lo + hi) >> 1;
      if (T[mid] <= Tm) lo = mid;
      else hi = mid;
    }
    const std::size_t at = lo + 1;
    T.insert(T.begin() + static_cast<std::ptrdiff_t>(at), Tm);
    h.insert(h.begin() + static_cast<std::ptrdiff_t>(at), r.h);
    rho.insert(rho.begin() + static_cast<std::ptrdiff_t>(at), r.rho);
    mu.insert(mu.begin() + static_cast<std::ptrdiff_t>(at), r.mu);
    k.insert(k.begin() + static_cast<std::ptrdiff_t>(at), r.k);
    cp.insert(cp.begin() + static_cast<std::ptrdiff_t>(at), r.cp);
  };
  // --- FULL-BAND accuracy refinement (deterministic FIFO interval queue; mirror of propTable.ts:
  // the Gate-ζ closure check exposed 15-39% cp interpolation error on the spike FLANKS at the base
  // spacing — every interval whose midpoint cp error exceeds CP_REFINE_TOL is subdivided). --------
  {
    struct Iv {
      double a, b, cpA, cpB;
    };
    std::vector<Iv> queue;
    for (std::size_t j = 0; j < T.size() - 1; j++) queue.push_back({T[j], T[j + 1], cp[j], cp[j + 1]});
    std::size_t head = 0;
    int insertedBand = 0;
    while (head < queue.size() && insertedBand < MAX_BAND_REFINE_NODES) {
      const Iv iv = queue[head++];
      const double Tm = 0.5 * (iv.a + iv.b);
      const Row r = sampleRow(props, Tm);
      if (!r.ok) continue;  // source rejected the midpoint — leave this interval as-is.
      const double cpInterp = 0.5 * (iv.cpA + iv.cpB);
      if (std::abs(cpInterp - r.cp) / r.cp <= CP_REFINE_TOL) continue;
      insertAt(Tm, r);
      insertedBand++;
      queue.push_back({iv.a, Tm, iv.cpA, r.cp});
      queue.push_back({Tm, iv.b, r.cp, iv.cpB});
    }
  }
  // --- Tpc-targeted capture refinement (the D-E7-26 rev peak guarantee) ------------------------
  for (int d = 0; d < MAX_REFINE_DEPTH; d++) {
    std::size_t j = 0;
    while (j < T.size() - 1 && !(T[j] <= Tpc && Tpc <= T[j + 1])) j++;
    if (j >= T.size() - 1) break;
    const double Tm = 0.5 * (T[j] + T[j + 1]);
    const Row r = sampleRow(props, Tm);
    if (!r.ok) break;
    const double cpInterp = cp[j] + ((cp[j + 1] - cp[j]) * (Tm - T[j])) / (T[j + 1] - T[j]);
    // Stop only when the midpoint interpolates well AND the tabulated peak has converged onto the
    // scanned maximum (CP_REFINE_CAPTURE) — either alone can false-stop (mirror of propTable.ts).
    double cpTabMax = -1.0;
    for (std::size_t i = 0; i < cp.size(); ++i)
      if (cp[i] > cpTabMax) cpTabMax = cp[i];
    if (std::abs(cpInterp - r.cp) / r.cp <= CP_REFINE_TOL && cpTabMax >= CP_REFINE_CAPTURE * cpMaxTrue)
      break;
    insertAt(Tm, r);
  }

  // --- cp-capture assertion (D-E7-26 rev) -------------------------------------------------------
  double cpMaxTab = -1.0;
  for (std::size_t i = 0; i < cp.size(); ++i)
    if (cp[i] > cpMaxTab) cpMaxTab = cp[i];
  if (cpMaxTab < CP_CAPTURE_MIN * cpMaxTrue) {
    out.warnings.push_back(
        crit("buildSupercriticalPropTable('" + fluid + "'): cp-capture below the 90% floor"));
    return out;
  }

  const Row ipcRow = sampleRow(props, Tpc);
  if (!ipcRow.ok) {
    out.warnings.push_back(
        crit("buildSupercriticalPropTable('" + fluid + "'): could not read enthalpy at Tpc"));
    return out;
  }

  out.ok = true;
  out.table.fluid = fluid;
  out.table.pressure = pressure;
  out.table.Pcrit = Pcrit;
  out.table.Tpc = Tpc;
  out.table.cpMax = cpMaxTrue;
  out.table.ipc = ipcRow.h;
  out.table.T = std::move(T);
  out.table.h = std::move(h);
  out.table.rho = std::move(rho);
  out.table.mu = std::move(mu);
  out.table.k = std::move(k);
  out.table.cp = std::move(cp);
  return out;
}

// ---------------------------------------------------------------------------------------------
// SupercriticalInterp — the LiquidInterp twin (same clamp + sticky-flag behavior).
// ---------------------------------------------------------------------------------------------

SupercriticalInterp::SupercriticalInterp(const cryo::SupercriticalPropTable& table) {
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

std::size_t SupercriticalInterp::findInterval(const std::vector<double>& x, double xq) const {
  std::size_t lo = 0;
  std::size_t hi = x.size() - 1;
  while (hi - lo > 1) {
    const std::size_t mid = (lo + hi) >> 1;
    if (x[mid] <= xq) lo = mid;
    else hi = mid;
  }
  return lo;
}

SupercriticalState SupercriticalInterp::atT(double T) {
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
  SupercriticalState s;
  s.T = T;  // echo the requested temperature (matches the TS { T, ... }).
  s.rho = ev(1);
  s.mu = ev(2);
  s.k = ev(3);
  s.cp = ev(4);
  return s;
}

double SupercriticalInterp::hAtT(double T) {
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

double SupercriticalInterp::TfromH(double h) {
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

SupercriticalState SupercriticalInterp::atH(double h) { return atT(TfromH(h)); }

}  // namespace cryo::plate
