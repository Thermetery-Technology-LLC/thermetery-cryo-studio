/**
 * M8 — per-face h/Tf evaluation ([F]-tier). Runs once per outer evaluation.
 *
 * Regimes by the march's bin-start quality x (design §4.4):
 *   x < 0            subcooled liquid — full-flow Re = G·Dh/μF, blended
 *                    laminar/Gnielinski Nu on liquid properties.
 *   0 ≤ x < 0.05     linear blend liquid → boiling(x=0.05) — kink removal.
 *   0.05 ≤ x < 0.95  saturated boiling: per-face wall-flux closure
 *                    (fixed-40 ln-bisection, wallFlux.ts) against the
 *                    proposed wall temperature. When no wall field exists yet
 *                    (outer 0) the correlation is evaluated directly at the
 *                    uniform lagged flux `fallbackQpp`.
 *   0.95 ≤ x < 1     linear ramp boiling(0.95) → vapor Gnielinski at x = 1.
 *                    Dryout is an honest constant threshold (x_di = 0.95),
 *                    always flagged — detected, not predicted.
 *   x ≥ 1            superheated vapor.
 *
 * COUPLING NOTE: this module returns the SECANT pair (h = q/ΔT against the
 * local fluid temperature). The boiling closure makes q a steep function of
 * wall superheat (Cooper-dominated states approach q ∝ ΔT³), so a plain
 * Picard outer loop on these pairs oscillates, and Newton-style tangent
 * linearization overshoots across the convex curve (both observed on the
 * sample plate). The stabilization lives one level up: couple.ts runs the
 * outer fixed point on the WALL-TEMPERATURE field as safeguarded Picard with
 * the closure's E/S factors frozen at the lagged bin flux (Anderson(3) was
 * tried and rejected — see couple.ts header). That Picard scheme is what the
 * native program's coupled CHT (N4.3) ports 1:1, so this TS implementation
 * doubles as its golden reference. This module stays a pure evaluation:
 * given a proposed wall field (per-face `TwFace` override or the full-grid
 * `Twall`), produce h/Tf per face.
 *
 * 1:1 transliteration of src/engine/plate/channels/hField.ts. Every arithmetic
 * association is preserved; no formula is re-bracketed (float association is
 * observable).
 */
#include "cryo/plate/channels/hField.hpp"

#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include "cryo/plate/channels/correlations.hpp"
#include "cryo/plate/channels/wallFlux.hpp"

namespace cryo::plate {

namespace {

/** Single-phase h on liquid properties (full-flow Re). */
double liquidH(double G, double Dh, const SatSample& s) {
  const double Re = (G * Dh) / s.muF;
  const double Pr = (s.cpF * s.muF) / s.kF;
  return (singlePhaseNu(Re, Pr) * s.kF) / Dh;
}

/** Single-phase h on vapor properties (full-flow Re). */
double vaporH(double G, double Dh, const SatSample& s) {
  const double Re = (G * Dh) / s.muG;
  const double Pr = (s.cpG * s.muG) / s.kG;
  return (singlePhaseNu(Re, Pr) * s.kG) / Dh;
}

struct BoilH {
  double h{0};
  bool chf{false};
  std::optional<GWFactors> factors;  ///< GW bundle (GW mode); nullopt in Kandlikar mode.
};

}  // namespace

HFieldResult evaluateHField(const std::vector<ChannelFieldPack>& packs, const HFieldOptions& opts) {
  ISatInterp* interp = opts.interp;
  const double* Twall = opts.Twall;
  bool correlationRangeHit = false;
  bool kandlikarFallback = false;

  const bool kandMode = opts.correlation == cryo::BoilingCorrelation::Kandlikar;
  const KandlikarFflResult ffl = kandMode ? kandlikarFfl(opts.fluid) : KandlikarFflResult{0, false};
  if (kandMode && ffl.fallback) kandlikarFallback = true;

  /**
   * Boiling h at (state, lagged bin flux, ΔT). GW: wall-flux closure with
   * E/S frozen at the lagged flux (wallFlux.ts model choice) — ΔT ≤ 0 or no
   * wall yet degenerates to the direct lagged-flux coefficient inside
   * solveWallFlux. Kandlikar: Bo at the lagged flux makes h ΔT-independent —
   * direct evaluation, no closure.
   */
  const auto boilH = [&](double xq, double G, double Dh, const SatSample& s, double P, double dT,
                         double qppLag, const std::optional<GWFactors>& cachedFactors) -> BoilH {
    const double pr = P / opts.Pcrit;
    if (!kandMode) {
      WallFluxInput in;
      in.Tw = std::isfinite(dT) ? dT : 0;  // only Tw − Tf matters
      in.Tf = 0;
      in.state.G = G;
      in.state.x = xq;
      in.state.Dh = Dh;
      in.state.rhoF = s.rhoF;
      in.state.rhoG = s.rhoG;
      in.state.muF = s.muF;
      in.state.muG = s.muG;
      in.state.kF = s.kF;
      in.state.PrF = (s.cpF * s.muF) / s.kF;
      in.state.hfg = s.hfg;
      in.state.pr = pr;
      in.state.mGramsPerMol = opts.molarMassGPerMol;
      in.state.horizontal = true;
      in.laggedQpp = qppLag;
      in.sigma = s.sigma;
      // Per-bin E/S/hL bundle: the GW factors depend only on the (per-bin)
      // state, so the caller freezes them once per bin (nullopt on first face).
      in.factors = cachedFactors;
      const WallFluxResult r = solveWallFlux(in);
      return {r.h, r.chf, r.factors};
    }
    const double ReL = std::max((G * (1 - xq) * Dh) / s.muF, 50.0);
    const double PrF = (s.cpF * s.muF) / s.kF;
    const double hL = (dittusBoelterNu(ReL, PrF) * s.kF) / Dh;
    const double Co = convectionNumber(xq, s.rhoG, s.rhoF);
    const double FrL = froudeL(G, s.rhoF, Dh);
    KandlikarInput kin;
    kin.Co = Co;
    kin.Bo = std::max(0.0, qppLag) / (G * s.hfg);
    kin.FrL = FrL;
    kin.hL = hL;
    kin.ffl = ffl.ffl;
    kin.horizontal = true;
    return {kandlikar(kin).h, false, std::nullopt};
  };

  HFieldResult result;
  result.channels.reserve(packs.size());
  for (const ChannelFieldPack& pack : packs) {
    const ChannelBins& bins = *pack.bins;
    const MarchResult& march = *pack.march;
    const std::vector<int32_t>& faceSolidCell = *pack.faceSolidCell;
    const std::vector<int16_t>& binOfFace = *pack.binOfFace;
    const std::vector<double>& qppBin = pack.qppBin;
    const double* TwFace = pack.TwFace;
    const std::size_t nf = faceSolidCell.size();
    std::vector<double> h(nf, 0.0);
    std::vector<double> Tf(nf, 0.0);
    std::vector<double> hBinSum(static_cast<std::size_t>(bins.nBins), 0.0);
    std::vector<double> hBinCount(static_cast<std::size_t>(bins.nBins), 0.0);
    bool chf = false;

    // Per-bin memo of the per-face-loop hoists (mirror of hField.ts). interp->at
    // is per-bin (P is) AND mutates the interpolator's sticky clamp flags, so the
    // sample is cached LAZILY — one at() call per bin a face touches, matching the
    // exact set of clamped pressures the per-face code produced (idempotent flags
    // ⇒ byte-identical). factorsByBin freezes the ΔT-independent GW E/S/hL bundle
    // per bin (GW mode only); all faces of a bin call boil() with the same
    // regime-clamped xq, so one solveWallFlux computes it and the rest reuse it.
    std::vector<std::optional<SatSample>> sByBin(static_cast<std::size_t>(bins.nBins));
    std::vector<std::optional<GWFactors>> factorsByBin(
        kandMode ? 0 : static_cast<std::size_t>(bins.nBins));

    for (std::size_t f = 0; f < nf; f++) {
      const int16_t j0 = binOfFace[f];
      const int64_t j = j0 < 0 ? bins.nBins - 1 : j0;
      const double x = march.x[static_cast<std::size_t>(j)];
      const double P = march.P[static_cast<std::size_t>(j)];
      const double G = march.G[static_cast<std::size_t>(j)];
      const double Dh = bins.Dh[static_cast<std::size_t>(j)];
      std::optional<SatSample>& sSlot = sByBin[static_cast<std::size_t>(j)];
      if (!sSlot.has_value()) sSlot = interp->at(P);
      const SatSample& s = *sSlot;
      const double TfBin = march.Tf[static_cast<std::size_t>(j)];
      const double Tw = TwFace ? TwFace[f]
                        : Twall ? Twall[static_cast<std::size_t>(faceSolidCell[f])]
                                : std::numeric_limits<double>::quiet_NaN();
      const double dT = Tw - TfBin;

      /** Boiling h at clamped quality xq, honoring wall availability. */
      const auto boil = [&](double xq) -> double {
        if (G < GW_G_MIN || G > GW_G_MAX || Dh < GW_DH_MIN) correlationRangeHit = true;
        const std::optional<GWFactors> cached =
            kandMode ? std::optional<GWFactors>{} : factorsByBin[static_cast<std::size_t>(j)];
        const BoilH b = boilH(xq, G, Dh, s, P, dT, qppBin[static_cast<std::size_t>(j)], cached);
        if (!kandMode && !cached.has_value()) factorsByBin[static_cast<std::size_t>(j)] = b.factors;
        if (b.chf) chf = true;
        return b.h;
      };

      double hf;
      if (x < 0) {
        hf = liquidH(G, Dh, s);
      } else if (x < X_ONSET) {
        const double t = x / X_ONSET;
        hf = (1 - t) * liquidH(G, Dh, s) + t * boil(X_ONSET);
      } else if (x < X_DRYOUT) {
        hf = boil(x);
      } else if (x < 1) {
        const double t = (x - X_DRYOUT) / (1 - X_DRYOUT);
        hf = (1 - t) * boil(X_DRYOUT) + t * vaporH(G, Dh, s);
      } else {
        hf = vaporH(G, Dh, s);
      }

      h[f] = hf;
      Tf[f] = TfBin;
      hBinSum[static_cast<std::size_t>(j)] += hf;
      hBinCount[static_cast<std::size_t>(j)] += 1;
    }

    std::vector<double> hBinMean(static_cast<std::size_t>(bins.nBins), 0.0);
    for (int64_t j = 0; j < bins.nBins; j++)
      hBinMean[static_cast<std::size_t>(j)] =
          hBinCount[static_cast<std::size_t>(j)] > 0
              ? hBinSum[static_cast<std::size_t>(j)] / hBinCount[static_cast<std::size_t>(j)]
              : 0;

    // Dryout statistics from the march profile (threshold model, honest).
    bool interior = false;
    std::optional<double> onsetS;
    double xMax = -std::numeric_limits<double>::infinity();
    for (int64_t j = 0; j < bins.nBins; j++) {
      const double x = march.x[static_cast<std::size_t>(j)];
      if (x > xMax) xMax = x;
      if (x >= X_DRYOUT) {
        if (!onsetS.has_value()) onsetS = (j + 0.5) * bins.ds;
        if (j < bins.nBins - 1) interior = true;
      }
    }
    const bool exitCross = march.x[static_cast<std::size_t>(bins.nBins - 1)] >= X_EXIT_WARN;
    const SatSample sExit = interp->at(march.exit.P);
    const double marginK = ((X_DRYOUT - xMax) * sExit.hfg) / sExit.cpG;
    ChannelDryout dryout;
    dryout.flag = interior || exitCross || chf;
    dryout.exitOnly = !interior && exitCross && !chf;
    dryout.onsetS = onsetS;
    dryout.marginK = chf ? 0 : marginK;

    HFieldChannelOut chan;
    chan.h = std::move(h);
    chan.Tf = std::move(Tf);
    chan.hBinMean = std::move(hBinMean);
    chan.dryout = dryout;
    chan.chf = chf;
    result.channels.push_back(std::move(chan));
  }

  result.correlationRangeHit = correlationRangeHit;
  result.kandlikarFallback = kandlikarFallback;
  return result;
}

}  // namespace cryo::plate
