// ============================================================================================
// march.cpp (supercritical) — single-channel supercritical (sCO2) march
// (1:1 transliteration of src/engine/plate/channels/supercritical/march.ts —
//  marchSupercriticalChannel). The singlePhase march twin + Tmin/Tmax + dPacc reporting.
// ============================================================================================
#include "cryo/plate/channels/supercritical/march.hpp"

#include <algorithm>  // std::min, std::max
#include <limits>     // std::numeric_limits

#include "cryo/cycle/lineLoss.hpp"  // singlePhaseDP
#include "cryo/types.hpp"           // cryo::LineSpec

namespace cryo::plate {

SupercriticalMarchResult marchSupercriticalChannel(const SupercriticalMarchInput& inp) {
  const double mdot = inp.mdot;
  const ChannelBins& bins = *inp.bins;
  SupercriticalInterp* interp = inp.interp;
  const double pFloor = inp.pFloor;
  const int64_t n = bins.nBins;
  const double ds = bins.ds;

  std::vector<double> P(static_cast<std::size_t>(n));
  std::vector<double> h(static_cast<std::size_t>(n));
  std::vector<double> T(static_cast<std::size_t>(n));
  std::vector<double> G(static_cast<std::size_t>(n));
  std::vector<double> dTdiag(static_cast<std::size_t>(n));

  bool pressureFloored = false;
  double charge = 0;
  double dPaccTotal = 0;
  double Tmin = std::numeric_limits<double>::infinity();
  double Tmax = -std::numeric_limits<double>::infinity();

  double Pj = std::max(inp.inletP, pFloor);
  if (Pj != inp.inletP) pressureFloored = true;
  double hj = inp.inletH;

  cryo::LineSpec line;
  line.length = ds;
  line.innerDiameter = 1;
  line.bendCount = 0;

  for (int64_t j = 0; j < n; j++) {
    // Local state resolved from enthalpy: T = T(h_j), props AT that T.
    const SupercriticalState st = interp->atH(hj);

    P[static_cast<std::size_t>(j)] = Pj;
    h[static_cast<std::size_t>(j)] = hj;
    T[static_cast<std::size_t>(j)] = st.T;
    if (st.T < Tmin) Tmin = st.T;
    if (st.T > Tmax) Tmax = st.T;
    const double Gj = mdot / bins.A[static_cast<std::size_t>(j)];
    G[static_cast<std::size_t>(j)] = Gj;

    // Charge bookkeeping at the local state (bin volume = A_j·ds).
    charge += st.rho * bins.A[static_cast<std::size_t>(j)] * ds;

    // DIAGNOSTIC temperature step (NOT the state): q/(ṁ·cp) at the local cp.
    dTdiag[static_cast<std::size_t>(j)] = inp.Q[static_cast<std::size_t>(j)] / (mdot * st.cp);

    // Energy update (exact) — THE state.
    const double hNext = hj + inp.Q[static_cast<std::size_t>(j)] / mdot;

    // Momentum: single-phase friction at the local ρ/μ.
    line.innerDiameter = bins.Dh[static_cast<std::size_t>(j)];
    const double dPfric = cryo::cycle::singlePhaseDP(mdot, line, st.rho, st.mu);

    // Acceleration: Δ(G²/ρ) — large for sCO2 (density can halve). Same form as the β/E1 marches.
    const double aNext = bins.A[static_cast<std::size_t>(std::min(j + 1, n - 1))];
    const double GNext = mdot / aNext;
    const SupercriticalState stNext = interp->atH(hNext);
    const double dPacc = (GNext * GNext) / stNext.rho - (Gj * Gj) / st.rho;
    // Only bins whose ΔP is actually REALIZED (before the pressure floors) contribute to the
    // reported acceleration share (review physics#8) — keeps dPacc consistent with the floored dP.
    // Un-floored marches (the goldens) are byte-unchanged. Mirror of march.ts.
    if (!pressureFloored) dPaccTotal += dPacc;

    double PNext = Pj - dPfric - dPacc;
    if (PNext < pFloor) {
      PNext = pFloor;
      pressureFloored = true;
    }

    Pj = PNext;
    hj = hNext;
  }

  const SupercriticalState exitState = interp->atH(hj);
  if (exitState.T < Tmin) Tmin = exitState.T;
  if (exitState.T > Tmax) Tmax = exitState.T;

  SupercriticalMarchResult r;
  r.P = std::move(P);
  r.h = std::move(h);
  r.T = std::move(T);
  r.G = std::move(G);
  r.dTdiag = std::move(dTdiag);
  r.exit.P = Pj;
  r.exit.h = hj;
  r.exit.T = exitState.T;
  r.dP = std::max(0.0, inp.inletP - Pj);
  r.charge = charge;
  r.Tmin = Tmin;
  r.Tmax = Tmax;
  r.dPacc = dPaccTotal;
  r.pressureFloored = pressureFloored;
  return r;
}

}  // namespace cryo::plate
