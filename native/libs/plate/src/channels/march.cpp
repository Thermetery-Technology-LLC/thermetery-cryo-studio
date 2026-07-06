// ============================================================================================
// march.cpp — single-channel forward two-phase march
// (1:1 transliteration of src/engine/plate/channels/march.ts — marchChannel).
//
// M8.1 — single-channel fixed-step hydraulic march ([F]-tier).
//
// Marches (P, h) along a channel's s-bins with a PRESCRIBED per-bin duty Q_j (design D4: the
// flow split runs "hydraulic" marches against the lagged wall duty; the boiling correlation is
// evaluated separately, once per outer iteration, in hField.ts). This keeps ΔP(ṁ) cheap and
// smooth for the split's finite differences.
//
// Numerics (determinism rulebook: a fixed N-step discretization, not an iteration — one forward
// pass, no convergence branch):
//  - Energy: h_{j+1} = h_j + Q_j/ṁ — exact by construction.
//  - Momentum: P_{j+1} = P_j − ΔP_fric − ΔP_acc. Friction reuses the cycle engine's
//    Churchill/homogeneous correlations (cycle/lineLoss) on a synthetic per-bin LineSpec
//    {length: ds, innerDiameter: Dh_j, bends: 0}, evaluated at the bin-mean quality with the
//    START pressure's saturation sample (lagged-P). Acceleration uses the homogeneous mixture
//    density at both bin edges. Gravity neglected.
//  - Local Tsat comes from the table at each P_j.
//  - Pressure floor: P is never allowed below `pFloor`. Undershoot clamps, sets
//    `pressureFloored`, and the march continues finite — never NaN.
//
// Charge per bin: Zivi mean density (two-phase) / ρF (liquid) / ρG (vapor) × bin volume.
// ============================================================================================
#include "cryo/plate/channels/march.hpp"

#include <algorithm>  // std::min, std::max

#include "cryo/cycle/lineLoss.hpp"  // singlePhaseDP / twoPhaseDP / ziviMeanDensity
#include "cryo/types.hpp"           // cryo::LineSpec

namespace cryo::plate {

/** Homogeneous two-phase mixture density; liquid/vapor endpoints outside the dome. */
static double homogeneousRho(double x, const SatSample& s) {
  if (x <= 0) return s.rhoF;
  if (x >= 1) return s.rhoG;
  return 1 / (x / s.rhoG + (1 - x) / s.rhoF);
}

/** Fluid temperature for a (h, sample) state per the regime formulas above. */
static double fluidT(double h, double x, const SatSample& s) {
  if (x <= 0) return s.Tbubble - (s.hF - h) / s.cpF;
  if (x >= 1) return s.Tdew + (h - s.hG) / s.cpG;
  return s.Tbubble + x * (s.Tdew - s.Tbubble);
}

MarchResult marchChannel(const MarchInput& inp) {
  const double mdot = inp.mdot;
  const ChannelBins& bins = *inp.bins;
  ISatInterp* interp = inp.interp;
  const double pFloor = inp.pFloor;
  const int64_t n = bins.nBins;
  const double ds = bins.ds;

  std::vector<double> P(static_cast<std::size_t>(n));
  std::vector<double> h(static_cast<std::size_t>(n));
  std::vector<double> x(static_cast<std::size_t>(n));
  std::vector<double> Tf(static_cast<std::size_t>(n));
  std::vector<double> G(static_cast<std::size_t>(n));

  bool pressureFloored = false;
  double charge = 0;

  double Pj = std::max(inp.inletP, pFloor);
  if (Pj != inp.inletP) pressureFloored = true;
  double hj = inp.inletH;

  // Reused per-bin synthetic line spec (no allocation in the loop body beyond
  // the sat samples the interpolator returns).
  cryo::LineSpec line;
  line.length = ds;
  line.innerDiameter = 1;
  line.bendCount = 0;

  for (int64_t j = 0; j < n; j++) {
    const SatSample s = interp->at(Pj);
    const double hfg = s.hfg;
    const double xj = (hj - s.hF) / hfg;

    P[static_cast<std::size_t>(j)] = Pj;
    h[static_cast<std::size_t>(j)] = hj;
    x[static_cast<std::size_t>(j)] = xj;
    Tf[static_cast<std::size_t>(j)] = fluidT(hj, xj, s);
    const double Gj = mdot / bins.A[static_cast<std::size_t>(j)];
    G[static_cast<std::size_t>(j)] = Gj;

    // Charge bookkeeping at the start state (bin volume = A_j·ds).
    const double rhoCharge =
        xj <= 0 ? s.rhoF
                : xj >= 1 ? s.rhoG
                          : cryo::cycle::ziviMeanDensity(std::min(1.0, std::max(0.0, xj)), s.rhoG, s.rhoF);
    charge += rhoCharge * bins.A[static_cast<std::size_t>(j)] * ds;

    // Energy update (exact).
    const double hNext = hj + inp.Q[static_cast<std::size_t>(j)] / mdot;

    // Bin-mean quality for friction, using the lagged-P sample (documented).
    const double xNext = (hNext - s.hF) / hfg;
    const double xMean = 0.5 * (xj + xNext);

    line.innerDiameter = bins.Dh[static_cast<std::size_t>(j)];
    double dPfric;
    if (xMean <= 0) {
      dPfric = cryo::cycle::singlePhaseDP(mdot, line, s.rhoF, s.muF);
    } else if (xMean >= 1) {
      dPfric = cryo::cycle::singlePhaseDP(mdot, line, s.rhoG, s.muG);
    } else {
      dPfric = cryo::cycle::twoPhaseDP(mdot, line, s.rhoF, s.rhoG, s.muF, s.muG, xMean);
    }

    // Acceleration: G²/ρh at bin end minus bin start (A may vary bin to bin).
    const double aNext = bins.A[static_cast<std::size_t>(std::min(j + 1, n - 1))];
    const double GNext = mdot / aNext;
    const double dPacc = (GNext * GNext) / homogeneousRho(xNext, s) - (Gj * Gj) / homogeneousRho(xj, s);

    double PNext = Pj - dPfric - dPacc;
    if (PNext < pFloor) {
      PNext = pFloor;
      pressureFloored = true;
    }

    Pj = PNext;
    hj = hNext;
  }

  // Exit state at the outlet (after the last bin), on the exit-pressure sample.
  const SatSample sExit = interp->at(Pj);
  const double xExit = (hj - sExit.hF) / sExit.hfg;
  const double superheat = xExit >= 1 ? (hj - sExit.hG) / sExit.cpG : 0;

  MarchResult r;
  r.P = std::move(P);
  r.h = std::move(h);
  r.x = std::move(x);
  r.Tf = std::move(Tf);
  r.G = std::move(G);
  r.exit.P = Pj;
  r.exit.h = hj;
  r.exit.quality = xExit >= 1 ? std::nullopt : std::optional<double>(xExit);
  r.exit.superheat = superheat;
  r.dP = std::max(0.0, inp.inletP - Pj);
  r.charge = charge;
  r.pressureFloored = pressureFloored;
  return r;
}

}  // namespace cryo::plate
