// ============================================================================================
// march.cpp — single-channel SENSIBLE (single-phase) march
// (E7β transliteration of src/engine/plate/channels/singlePhase/march.ts — marchSinglePhaseChannel;
// the energy pass is unchanged, the momentum is native since E18 2D.2: apparent friction from the
// duct shape, plenum port losses and mid-flux acceleration; the channel flux on the voxel grid
// since E18 2D.8 — see the banner of march.hpp).
// ============================================================================================
#include "cryo/plate/channels/singlePhase/march.hpp"

#include <algorithm>  // std::min, std::max

#include "cryo/plate/channels/singlePhase/duct.hpp"  // DuctShape, F(x), port K

namespace cryo::plate {

SinglePhaseMarchResult marchSinglePhaseChannel(const SinglePhaseMarchInput& inp) {
  const double mdot = inp.mdot;
  const ChannelBins& bins = *inp.bins;
  LiquidInterp* interp = inp.interp;
  const double pFloor = inp.pFloor;
  const int64_t n = bins.nBins;
  const double ds = bins.ds;

  // The channel's duct shape: the orchestrator's, else the one the bins give with no extra length.
  const DuctShape ownShape = inp.duct ? DuctShape{} : ductShapeFromBins(bins, 0.0);
  const DuctShape& shape = inp.duct ? *inp.duct : ownShape;
  // Port losses are referenced to the channel's flux G_c = ṁ/A_c, never to a binned area.
  const double Gc = mdot / shape.areaC;
  const double Gc2 = Gc * Gc;

  std::vector<double> P(static_cast<std::size_t>(n));
  std::vector<double> h(static_cast<std::size_t>(n));
  std::vector<double> T(static_cast<std::size_t>(n));
  std::vector<double> G(static_cast<std::size_t>(n));
  std::vector<double> dTdiag(static_cast<std::size_t>(n));

  bool pressureFloored = false;
  double charge = 0;
  double dpFriction = 0;
  double dpPortIn = 0;
  double dpAccel = 0;

  double Pj = std::max(inp.inletP, pFloor);
  if (Pj != inp.inletP) pressureFloored = true;
  double hj = inp.inletH;

  for (int64_t j = 0; j < n; j++) {
    const std::size_t js = static_cast<std::size_t>(j);
    // Local liquid state resolved from enthalpy: T = T(h_j), props AT that T.
    const LiquidState st = interp->atH(hj);

    P[js] = Pj;
    h[js] = hj;
    T[js] = st.T;
    // The bin's flux: the channel flux on the voxel grid (E18 2D.8), else ṁ/A_j.
    const double Gj = inp.channelFlux ? Gc : mdot / bins.A[js];
    G[js] = Gj;

    // Charge bookkeeping at the local state (bin volume = A_j·ds).
    charge += st.rho * bins.A[js] * ds;

    // DIAGNOSTIC temperature step (NOT the state): q/(ṁ·cp) at the local cp.
    dTdiag[js] = inp.Q[js] / (mdot * st.cp);

    // Energy update (exact) — THE state.
    const double hNext = hj + inp.Q[js] / mdot;

    // Inlet port (plenum → channel, sharp entrance), charged in bin 0's step at the inlet state.
    const double dPport = j == 0 ? kPortKEntrance * Gc2 / (2 * st.rho) : 0.0;

    // Apparent friction between the bin edges, with this bin's Re, Dh, G and local ρ/μ.
    const double Dhj = bins.Dh[js];
    const double Rej = (Gj * Dhj) / st.mu;
    const double xA = static_cast<double>(j) * ds;
    const double xB = static_cast<double>(j + 1) * ds;
    const double Fa = ductApparentFrictionProduct(xA, Rej, Dhj, shape);
    const double Fb = ductApparentFrictionProduct(xB, Rej, Dhj, shape);
    const double dPfric = (Fb - Fa) * (Gj * Gj) / (2 * st.rho * Dhj);

    // Mid-flux acceleration from bin start j to bin start j+1 (A may vary; ρ tracks local T).
    const double aNext = bins.A[static_cast<std::size_t>(std::min(j + 1, n - 1))];
    const double GNext = inp.channelFlux ? Gc : mdot / aNext;
    const LiquidState stNext = interp->atH(hNext);
    const double dPacc = 0.5 * (Gj + GNext) * (GNext / stNext.rho - Gj / st.rho);

    dpPortIn += dPport;
    dpFriction += dPfric;
    dpAccel += dPacc;

    double PNext = Pj - dPport - dPfric - dPacc;
    if (PNext < pFloor) {
      PNext = pFloor;
      pressureFloored = true;
    }

    Pj = PNext;
    hj = hNext;
  }

  const LiquidState exitState = interp->atH(hj);

  // Outlet port (channel → plenum, exit), at the exit state; the floor applies after it too.
  const double dPportOut = kPortKExit * Gc2 / (2 * exitState.rho);
  Pj = Pj - dPportOut;
  if (Pj < pFloor) {
    Pj = pFloor;
    pressureFloored = true;
  }

  SinglePhaseMarchResult r;
  r.P = std::move(P);
  r.h = std::move(h);
  r.T = std::move(T);
  r.G = std::move(G);
  r.dTdiag = std::move(dTdiag);
  r.exit.P = Pj;
  r.exit.h = hj;
  r.exit.T = exitState.T;
  r.dP = std::max(0.0, inp.inletP - Pj);
  r.dpFriction = dpFriction;
  r.dpPorts = dpPortIn + dPportOut;
  r.dpAccel = dpAccel;
  r.charge = charge;
  r.pressureFloored = pressureFloored;
  return r;
}

}  // namespace cryo::plate
