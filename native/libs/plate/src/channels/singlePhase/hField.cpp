// ============================================================================================
// hField.cpp — single-phase per-face h/Tf field
// (E7β transliteration of src/engine/plate/channels/singlePhase/hField.ts; Nu from the native
// duct-shape and entrance model since E18 2D.3, D-E18-6; the inlet port region's walls at the
// developed value since the E18 2D.8 amendment — see the banner of hField.hpp).
// ============================================================================================
#include "cryo/plate/channels/singlePhase/hField.hpp"

#include "cryo/plate/channels/singlePhase/duct.hpp"  // singlePhaseDuctNu(Developed), ductChannelDh

namespace cryo::plate {

namespace {
/// Single-phase h on the local liquid state over the bin [x_a, x_b] (full-flow Re; ρ is not in
/// the Nu correlation): the bin-mean duct-shape Nu with the thermal entrance and the transition.
double liquidH(double G, double Dh, double mu, double k, double cp, const DuctShape& shape,
               double xA, double xB) {
  const double Re = (G * Dh) / mu;
  const double Pr = (cp * mu) / k;
  return (singlePhaseDuctNu(Re, Pr, shape, Dh, xA, xB) * k) / Dh;
}
}  // namespace

SinglePhaseHFieldResult evaluateSinglePhaseHField(const std::vector<SinglePhaseFieldPack>& packs,
                                                  const SinglePhaseHFieldOptions& opts) {
  LiquidInterp* interp = opts.interp;
  SinglePhaseHFieldResult res;
  res.channels.reserve(packs.size());

  for (const SinglePhaseFieldPack& pack : packs) {
    const ChannelBins& bins = *pack.bins;
    const SinglePhaseMarchResult& march = *pack.march;
    const std::vector<int32_t>& faceSolidCell = *pack.faceSolidCell;
    const std::vector<int16_t>& binOfFace = *pack.binOfFace;
    const std::size_t nf = faceSolidCell.size();
    const double ds = bins.ds;

    // The channel's duct shape: the orchestrator's, else the one the bins give with no extra
    // length (the march's rule, so both read the same shape).
    const DuctShape ownShape = pack.duct ? DuctShape{} : ductShapeFromBins(bins, 0.0);
    const DuctShape& shape = pack.duct ? *pack.duct : ownShape;

    SinglePhaseHFieldChannelOut out;
    out.h.assign(nf, 0.0);
    out.Tf.assign(nf, 0.0);
    std::vector<double> hBinSum(static_cast<std::size_t>(bins.nBins), 0.0);
    std::vector<double> hBinCount(static_cast<std::size_t>(bins.nBins), 0.0);

    // Per-bin memo of the bin's h (props at the bin's local fluid T, Nu over the bin's edges).
    std::vector<char> haveH(static_cast<std::size_t>(bins.nBins), 0);
    std::vector<double> hByBin(static_cast<std::size_t>(bins.nBins), 0.0);
    // E18 2D.8 amendment: the developed h of the inlet port region's walls, per bin (in practice
    // bin 0 only: every inlet-port cell is a geodesic seed at s = 0), memoised the same way.
    const std::vector<uint8_t>* inletPortFace = pack.inletPortFace;
    std::vector<char> haveDev(inletPortFace ? static_cast<std::size_t>(bins.nBins) : 0, 0);
    std::vector<double> hDevByBin(inletPortFace ? static_cast<std::size_t>(bins.nBins) : 0, 0.0);
    const double dhC = inletPortFace ? ductChannelDh(bins) : 0.0;

    for (std::size_t f = 0; f < nf; ++f) {
      const int16_t j0 = binOfFace[f];
      const std::size_t j = static_cast<std::size_t>(j0 < 0 ? bins.nBins - 1 : j0);
      if (!haveH[j]) {
        const LiquidState st = interp->atT(march.T[j]);
        const double xA = static_cast<double>(j) * ds;
        const double xB = static_cast<double>(j + 1) * ds;
        // The channel flux on the voxel grid (E18 2D.8), else the march's per-bin flux.
        const double G = pack.channelG > 0 ? pack.channelG : march.G[j];
        hByBin[j] = liquidH(G, bins.Dh[j], st.mu, st.k, st.cp, shape, xA, xB);
        haveH[j] = 1;
      }
      double hf = hByBin[j];
      if (inletPortFace != nullptr && (*inletPortFace)[f] != 0) {
        // A wall of the inlet port region: h = Nu_dev k / Dh_c at Re = G_c Dh_c / mu, with the
        // properties of the bin whose Tf it reads (its heat still goes to that bin).
        if (!haveDev[j]) {
          const LiquidState st = interp->atT(march.T[j]);
          const double Gc = pack.channelG > 0 ? pack.channelG : march.G[j];
          const double Re = (Gc * dhC) / st.mu;
          const double Pr = (st.cp * st.mu) / st.k;
          hDevByBin[j] = (singlePhaseDuctNuDeveloped(Re, Pr, shape) * st.k) / dhC;
          haveDev[j] = 1;
        }
        hf = hDevByBin[j];
      }
      out.h[f] = hf;
      out.Tf[f] = march.T[j];
      hBinSum[j] += hf;
      hBinCount[j] += 1;
    }

    out.hBinMean.assign(static_cast<std::size_t>(bins.nBins), 0.0);
    for (int64_t j = 0; j < bins.nBins; ++j)
      out.hBinMean[static_cast<std::size_t>(j)] =
          hBinCount[static_cast<std::size_t>(j)] > 0
              ? hBinSum[static_cast<std::size_t>(j)] / hBinCount[static_cast<std::size_t>(j)]
              : 0.0;

    res.channels.push_back(std::move(out));
  }

  return res;
}

}  // namespace cryo::plate
