// ============================================================================================
// hField.cpp — single-phase per-face h/Tf field
// (1:1 transliteration of src/engine/plate/channels/singlePhase/hField.ts).
// ============================================================================================
#include "cryo/plate/channels/singlePhase/hField.hpp"

#include "cryo/plate/channels/correlations.hpp"  // singlePhaseNu

namespace cryo::plate {

namespace {
/// Single-phase h on the local liquid state (full-flow Re; ρ is not in the Nu correlation).
double liquidH(double G, double Dh, double mu, double k, double cp) {
  const double Re = (G * Dh) / mu;
  const double Pr = (cp * mu) / k;
  return (singlePhaseNu(Re, Pr) * k) / Dh;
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

    SinglePhaseHFieldChannelOut out;
    out.h.assign(nf, 0.0);
    out.Tf.assign(nf, 0.0);
    std::vector<double> hBinSum(static_cast<std::size_t>(bins.nBins), 0.0);
    std::vector<double> hBinCount(static_cast<std::size_t>(bins.nBins), 0.0);

    // Per-bin memo of the local liquid state (props at the bin's local fluid T).
    std::vector<char> haveSt(static_cast<std::size_t>(bins.nBins), 0);
    std::vector<LiquidState> stByBin(static_cast<std::size_t>(bins.nBins));

    for (std::size_t f = 0; f < nf; ++f) {
      const int16_t j0 = binOfFace[f];
      const std::size_t j = static_cast<std::size_t>(j0 < 0 ? bins.nBins - 1 : j0);
      const double G = march.G[j];
      const double Dh = bins.Dh[j];
      if (!haveSt[j]) {
        stByBin[j] = interp->atT(march.T[j]);
        haveSt[j] = 1;
      }
      const LiquidState& st = stByBin[j];
      const double hf = liquidH(G, Dh, st.mu, st.k, st.cp);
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
