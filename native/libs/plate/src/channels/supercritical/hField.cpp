// ============================================================================================
// hField.cpp (supercritical) — per-face h/Tf field via the Jackson closure
// (1:1 transliteration of src/engine/plate/channels/supercritical/hField.ts).
// ============================================================================================
#include "cryo/plate/channels/supercritical/hField.hpp"

#include <cmath>   // std::isfinite
#include <limits>

#include "cryo/plate/channels/correlations.hpp"           // singlePhaseNu
#include "cryo/plate/channels/supercritical/jackson.hpp"  // jacksonNu, SC_TURBULENT_RE

namespace cryo::plate {

SupercriticalHFieldResult evaluateSupercriticalHField(
    const std::vector<SupercriticalFieldPack>& packs, const SupercriticalHFieldOptions& opts) {
  SupercriticalInterp* interp = opts.interp;
  const double Tpc = opts.Tpc;
  SupercriticalHFieldResult res;
  res.channels.reserve(packs.size());
  bool lowRe = false;
  double reMin = std::numeric_limits<double>::infinity();

  for (const SupercriticalFieldPack& pack : packs) {
    const ChannelBins& bins = *pack.bins;
    const SupercriticalMarchResult& march = *pack.march;
    const std::vector<int32_t>& faceSolidCell = *pack.faceSolidCell;
    const std::vector<int16_t>& binOfFace = *pack.binOfFace;
    const std::vector<double>& wallT = *pack.wallT;
    const std::size_t nf = faceSolidCell.size();

    SupercriticalHFieldChannelOut out;
    out.h.assign(nf, 0.0);
    out.Tf.assign(nf, 0.0);
    std::vector<double> hBinSum(static_cast<std::size_t>(bins.nBins), 0.0);
    std::vector<double> hBinCount(static_cast<std::size_t>(bins.nBins), 0.0);

    // Per-bin memo of the bulk state (props at the bin's local bulk fluid T).
    std::vector<char> haveSt(static_cast<std::size_t>(bins.nBins), 0);
    std::vector<SupercriticalState> stByBin(static_cast<std::size_t>(bins.nBins));

    for (std::size_t f = 0; f < nf; ++f) {
      const int16_t j0 = binOfFace[f];
      const std::size_t j = static_cast<std::size_t>(j0 < 0 ? bins.nBins - 1 : j0);
      const double G = march.G[j];
      const double Dh = bins.Dh[j];
      const double T_b = march.T[j];
      const double h_b = march.h[j];
      if (!haveSt[j]) {
        stByBin[j] = interp->atT(T_b);
        haveSt[j] = 1;
      }
      const SupercriticalState& st = stByBin[j];
      const double Re_b = (G * Dh) / st.mu;
      if (Re_b < reMin) reMin = Re_b;

      double hf;
      if (Re_b >= SC_TURBULENT_RE) {
        // CLAMP-CONSISTENCY (ζ.1 spurious-fixed-point regression): the wall lookups clamp to the
        // tabulated band, so the T_w fed to the Jackson c̄p denominator MUST be the clamped
        // temperature too — the raw-T_w/clamped-h_w pair collapses c̄p → 0 and converges a
        // spurious hot fixed point. The raw-T lookup still fires the sticky clamp flag.
        const double T_w_raw = wallT[f];
        const double rho_w = interp->atT(T_w_raw).rho;
        const double h_w = interp->hAtT(T_w_raw);
        const double T_w = T_w_raw < interp->bandLo()   ? interp->bandLo()
                           : T_w_raw > interp->bandHi() ? interp->bandHi()
                                                        : T_w_raw;
        JacksonInput ji;
        ji.Re_b = Re_b;
        ji.mu_b = st.mu;
        ji.k_b = st.k;
        ji.cp_b = st.cp;
        ji.h_b = h_b;
        ji.T_b = T_b;
        ji.rho_b = st.rho;
        ji.rho_w = rho_w;
        ji.h_w = h_w;
        ji.T_w = T_w;
        ji.Tpc = Tpc;
        const JacksonResult jr = jacksonNu(ji);
        hf = (jr.Nu * st.k) / Dh;
      } else {
        // Laminar fallback: bulk Pr, NO property-ratio factors (D-E7-27).
        lowRe = true;
        const double Pr = (st.cp * st.mu) / st.k;
        hf = (singlePhaseNu(Re_b, Pr) * st.k) / Dh;
      }
      out.h[f] = hf;
      out.Tf[f] = T_b;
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

  res.lowRe = lowRe;
  res.reMin = std::isfinite(reMin) ? reMin : 0.0;
  return res;
}

}  // namespace cryo::plate
