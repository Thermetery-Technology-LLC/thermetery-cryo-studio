// ============================================================================================
// flowSplit.cpp (singlePhase) — specialized transliteration of splitFlow over
// SinglePhaseMarchResult. Arithmetic is byte-for-byte identical to flowSplit.cpp; see the header
// for the recorded deviation (web reuses the generic; native specializes to avoid editing frozen
// two-phase files).
// ============================================================================================
#include "cryo/plate/channels/singlePhase/flowSplit.hpp"

#include <cmath>   // std::abs
#include <limits>  // std::numeric_limits

namespace cryo::plate {

namespace {
constexpr double DAMPING = 0.7;
constexpr double FD_REL_STEP = 1e-3;
constexpr double CLAMP_FRAC = 0.5;
constexpr double FLOOR_FRAC = 0.02;
}  // namespace

SinglePhaseSplitResult splitFlowSinglePhase(
    double mdotTotal, const std::vector<double>& meanAreas,
    const std::function<SinglePhaseMarchResult(int, double)>& evalChannel,
    const SplitOptions& opts) {
  const int n = static_cast<int>(meanAreas.size());
  const int cap = opts.maxIterations.has_value() ? *opts.maxIterations : 12;
  const double tol = opts.spreadTol.has_value() ? *opts.spreadTol : 1e-3;

  std::vector<double> mdot(static_cast<std::size_t>(n));
  std::vector<double> dP(static_cast<std::size_t>(n));
  std::vector<SinglePhaseMarchResult> results(static_cast<std::size_t>(n));

  // Trivial single-channel assignment — zero iterations by contract.
  if (n == 1) {
    mdot[0] = mdotTotal;
    results[0] = evalChannel(0, mdotTotal);
    dP[0] = results[0].dP;
    SinglePhaseSplitResult out;
    out.mdot = mdot;
    out.results = results;
    out.dP = dP;
    out.dPCommon = dP[0];
    out.spread = 0;
    out.iterations = 0;
    out.converged = true;
    out.ledinegg = false;
    out.ratio = 1;
    return out;
  }

  const std::optional<std::vector<double>>& init = opts.initialMdot;
  bool warmValid = init.has_value() && static_cast<int>(init->size()) == n;
  if (warmValid && init.has_value()) {
    for (int i = 0; i < n; i++) {
      if (!((*init)[static_cast<std::size_t>(i)] > 0) ||
          !std::isfinite((*init)[static_cast<std::size_t>(i)])) {
        warmValid = false;
        break;
      }
    }
  }
  if (warmValid && init.has_value()) {
    double s = 0;
    for (int i = 0; i < n; i++) s += (*init)[static_cast<std::size_t>(i)];
    for (int i = 0; i < n; i++)
      mdot[static_cast<std::size_t>(i)] = (mdotTotal * (*init)[static_cast<std::size_t>(i)]) / s;
  } else {
    double areaSum = 0;
    for (int i = 0; i < n; i++) areaSum += meanAreas[static_cast<std::size_t>(i)];
    for (int i = 0; i < n; i++)
      mdot[static_cast<std::size_t>(i)] = (mdotTotal * meanAreas[static_cast<std::size_t>(i)]) / areaSum;
  }

  bool ledinegg = false;
  bool converged = false;
  double spread = std::numeric_limits<double>::infinity();
  double dPCommon = 0;
  int iterations = 0;
  const double floor = (FLOOR_FRAC * mdotTotal) / n;

  for (int k = 0; k < cap; k++) {
    iterations = k + 1;

    std::vector<double> slope(static_cast<std::size_t>(n));
    double dPMin = std::numeric_limits<double>::infinity();
    double dPMax = 0;
    double dPMean = 0;
    for (int i = 0; i < n; i++) {
      const SinglePhaseMarchResult r = evalChannel(i, mdot[static_cast<std::size_t>(i)]);
      results[static_cast<std::size_t>(i)] = r;
      dP[static_cast<std::size_t>(i)] = r.dP;
      const double dm = FD_REL_STEP * mdot[static_cast<std::size_t>(i)];
      const SinglePhaseMarchResult rPlus = evalChannel(i, mdot[static_cast<std::size_t>(i)] + dm);
      double s = (rPlus.dP - r.dP) / dm;
      if (s <= 0) {
        ledinegg = true;
        s = std::abs(s);
      }
      const double sFloor = (1e-9 * std::max(r.dP, 1.0)) / mdot[static_cast<std::size_t>(i)];
      slope[static_cast<std::size_t>(i)] = std::max(s, sFloor);
      if (r.dP < dPMin) dPMin = r.dP;
      if (r.dP > dPMax) dPMax = r.dP;
      dPMean += r.dP;
    }
    dPMean /= n;

    double wSum = 0;
    double wdSum = 0;
    for (int i = 0; i < n; i++) {
      const double w = 1 / slope[static_cast<std::size_t>(i)];
      wSum += w;
      wdSum += w * dP[static_cast<std::size_t>(i)];
    }
    dPCommon = wdSum / wSum;
    spread = (dPMax - dPMin) / std::max(dPMean, 1.0);
    if (spread < tol) {
      converged = true;
      break;
    }
    if (k == cap - 1) break;

    for (int i = 0; i < n; i++) {
      double dm = (DAMPING * (dPCommon - dP[static_cast<std::size_t>(i)])) / slope[static_cast<std::size_t>(i)];
      const double clamp = CLAMP_FRAC * mdot[static_cast<std::size_t>(i)];
      if (dm > clamp) dm = clamp;
      else if (dm < -clamp) dm = -clamp;
      mdot[static_cast<std::size_t>(i)] += dm;
      if (mdot[static_cast<std::size_t>(i)] < floor) mdot[static_cast<std::size_t>(i)] = floor;
    }
    double sum = 0;
    for (int i = 0; i < n; i++) sum += mdot[static_cast<std::size_t>(i)];
    const double scale = mdotTotal / sum;
    for (int i = 0; i < n; i++) mdot[static_cast<std::size_t>(i)] *= scale;
  }

  double mMin = std::numeric_limits<double>::infinity();
  double mMax = 0;
  for (int i = 0; i < n; i++) {
    if (mdot[static_cast<std::size_t>(i)] < mMin) mMin = mdot[static_cast<std::size_t>(i)];
    if (mdot[static_cast<std::size_t>(i)] > mMax) mMax = mdot[static_cast<std::size_t>(i)];
  }

  SinglePhaseSplitResult out;
  out.mdot = mdot;
  out.results = results;
  out.dP = dP;
  out.dPCommon = dPCommon;
  out.spread = spread;
  out.iterations = iterations;
  out.converged = converged;
  out.ledinegg = ledinegg;
  out.ratio = mMax / mMin;
  return out;
}

}  // namespace cryo::plate
