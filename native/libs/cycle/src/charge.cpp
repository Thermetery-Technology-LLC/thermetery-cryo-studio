// ============================================================================================
// charge.cpp — 1:1 transliteration of src/engine/cycle/charge.ts.
//
// Line-locked against charge.ts. QUADRATURE_POINTS, the Zivi wet-zone/void-fraction integrals,
// the three-zone condenser split, the M11 segmentMarches path and the one-ChargeItem-per-role
// invariant are transliterated verbatim; `double` everywhere; section-anchor comments preserved.
// Zivi correlations come from lineLoss.
// ============================================================================================
#include "cryo/cycle/charge.hpp"

#include <algorithm>

#include "cryo/cycle/lineLoss.hpp"  // ziviMeanDensity, ziviVoidFraction

namespace cryo::cycle {

namespace {

// charge.ts:41 — number of quadrature nodes for the evaporator/condenser wet-zone integrals.
constexpr int QUADRATURE_POINTS = 20;

// JS Math.PI bit pattern (see lineLoss.cpp / lineSegments.cpp).
constexpr double PI = 3.141592653589793;

// charge.ts:96 — one row of a segmented line's per-segment inventory breakdown.
struct ChargeSegRow {
  double length{0};
  double volume{0};
  double meanDensity{0};
  double mass{0};
};

// charge.ts:99-101 — circular-tube internal volume, m³.
double lineVolume(double innerDiameter, double length) {
  return (PI / 4) * innerDiameter * innerDiameter * length;
}

// charge.ts:113-139 — per-segment charge mean density (M11), consistent with the lumped Zivi
// policy: single-phase segment ⇒ trapezoid of boundary densities; two-phase segment ⇒ Zivi
// slip-corrected mean at the segment-mid quality.
double segmentMeanDensity(cryo::PropsAPI& props, const std::string& fluid, LineRole role,
                          const LineMarchResult& march, int i) {
  const cryo::LineProfilePoint& a = march.boundaries[static_cast<std::size_t>(i)];
  const cryo::LineProfilePoint& b = march.boundaries[static_cast<std::size_t>(i + 1)];
  const bool vapor = role == LineRole::Suction || role == LineRole::Discharge;
  if (!vapor) {
    const double Pmid = 0.5 * (a.P + b.P);
    const double hmid = 0.5 * (a.h + b.h);
    const double hF = props.props("H", "P", Pmid, "Q", 0, fluid);
    const double hG = props.props("H", "P", Pmid, "Q", 1, fluid);
    const double xMid = std::max(0.0, std::min(1.0, (hmid - hF) / std::max(hG - hF, 1e-9)));
    if (xMid > 0) {
      const double rhoFmid = props.props("D", "P", Pmid, "Q", 0, fluid);
      const double rhoGmid = props.props("D", "P", Pmid, "Q", 1, fluid);
      return ziviMeanDensity(xMid, rhoGmid, rhoFmid);
    }
  }
  // Single-phase: trapezoid of the boundary densities.
  return 0.5 * (a.rho + b.rho);
}

struct SegmentedLineItem {
  double volume{0};
  double mass{0};
  std::vector<ChargeSegRow> segments;
};

// charge.ts:145-164 — build the per-segment inventory + total mass for a segmented line role,
// mass = Σ V_i·ρ̄_i.
SegmentedLineItem segmentedLineItem(cryo::PropsAPI& props, const std::string& fluid, LineRole role,
                                    const LineMarchResult& march) {
  SegmentedLineItem out;
  for (int i = 0; i < static_cast<int>(march.perSegment.size()); i++) {
    const double V = march.perSegment[static_cast<std::size_t>(i)].volume;
    const double length = march.boundaries[static_cast<std::size_t>(i + 1)].s -
                          march.boundaries[static_cast<std::size_t>(i)].s;
    const double meanDensity = segmentMeanDensity(props, fluid, role, march, i);
    const double m = V * meanDensity;
    out.segments.push_back({length, V, meanDensity, m});
    out.volume += V;
    out.mass += m;
  }
  return out;
}

// charge.ts:172-188 — vapor quality of a (P, h) state, clamped to [0, 1]. `hint` disambiguates the
// single-phase side.
double qualityAt(cryo::PropsAPI& props, const std::string& fluid, double P, double h,
                 bool hintLiquid) {
  double q;
  try {
    q = props.props("Q", "P", P, "H", h, fluid);
  } catch (const cryo::PropsError&) {
    return hintLiquid ? 0 : 1;
  }
  if (q < 0 || q > 1) return hintLiquid ? 0 : 1;
  return q;
}

// charge.ts:196-211 — mean liquid volume fraction (1 − ᾱ) over quality x ∈ [xLo, xHi] using the
// Zivi void fraction and a composite trapezoidal rule with QUADRATURE_POINTS nodes.
double meanLiquidFraction(double xLo, double xHi, double rhoG, double rhoF) {
  const double lo = std::max(0.0, std::min(1.0, xLo));
  const double hi = std::max(0.0, std::min(1.0, xHi));
  if (hi <= lo) {
    return 1 - ziviVoidFraction(lo, rhoG, rhoF);
  }
  const int n = QUADRATURE_POINTS;
  double sum = 0;
  for (int i = 0; i <= n; i++) {
    const double x = lo + ((hi - lo) * i) / n;
    const double w = i == 0 || i == n ? 0.5 : 1;
    sum += w * (1 - ziviVoidFraction(x, rhoG, rhoF));
  }
  return sum / n;
}

// charge.ts:217-220 — density of a two-phase mixture at saturation pressure P given a liquid
// volume fraction: ρ = (1 − α)·ρf + α·ρg where α = 1 − liquidFraction.
double twoPhaseDensity(double rhoG, double rhoF, double liquidFraction) {
  const double lf = std::max(0.0, std::min(1.0, liquidFraction));
  return lf * rhoF + (1 - lf) * rhoG;
}

// charge.ts:413-430 — mean Zivi mixture density over a quality span [xLo, xHi], same composite
// trapezoidal rule. Used for the condenser wet (condensing) zone.
double meanZiviDensityOverSpan(double xLo, double xHi, double rhoG, double rhoF) {
  const double lo = std::max(0.0, std::min(1.0, xLo));
  const double hi = std::max(0.0, std::min(1.0, xHi));
  if (hi <= lo) return ziviMeanDensity(lo, rhoG, rhoF);
  const int n = QUADRATURE_POINTS;
  double sum = 0;
  for (int i = 0; i <= n; i++) {
    const double x = lo + ((hi - lo) * i) / n;
    const double w = i == 0 || i == n ? 0.5 : 1;
    sum += w * ziviMeanDensity(x, rhoG, rhoF);
  }
  return sum / n;
}

}  // namespace

// charge.ts:235-406
ChargeResult computeCharge(cryo::PropsAPI& props, const std::string& fluid,
                           const cryo::LoopSpec& spec, const ChargeStateInputs& state,
                           const std::optional<SegmentMarches>& segmentMarches) {
  std::vector<cryo::ChargeItem> items;
  const std::optional<cryo::LoopLines>& lines = spec.lines;
  const std::optional<cryo::ComponentVolumes>& volumes = spec.volumes;

  // Whether THIS loop carries at least one segmented line — decides the `model` tagging policy.
  const bool hasSegmented = segmentMarches.has_value() && segmentMarches->any();

  // Saturated-phase densities at the two heat-exchanger pressures.
  const double rhoGe = props.props("D", "P", state.Pe, "Q", 1, fluid);  // sat vapor @ Pe
  const double rhoFe = props.props("D", "P", state.Pe, "Q", 0, fluid);  // sat liquid @ Pe

  // Lumped push: the pre-M11 arithmetic. `model: 'lumped'` is stamped only when the loop has ≥1
  // segmented line; otherwise the field stays absent.
  const auto push = [&](cryo::ChargeSegment segment, double volume, double meanDensity) -> void {
    cryo::ChargeItem item;
    item.segment = segment;
    item.volume = volume;
    item.meanDensity = meanDensity;
    item.mass = volume * meanDensity;
    if (hasSegmented) item.model = "lumped";
    items.push_back(std::move(item));
  };

  // Segmented push: one item per line role, `model: 'segmented'` + breakdown.
  const auto pushSegmented = [&](cryo::ChargeSegment segment, LineRole role,
                                 const LineMarchResult& march) -> void {
    const SegmentedLineItem sli = segmentedLineItem(props, fluid, role, march);
    const double meanDensity = sli.volume > 0 ? sli.mass / sli.volume : 0;
    cryo::ChargeItem item;
    item.segment = segment;
    item.volume = sli.volume;
    item.meanDensity = meanDensity;
    item.mass = sli.mass;
    item.model = "segmented";
    std::vector<cryo::ChargeItem::SubSegment> subs;
    for (const ChargeSegRow& r : sli.segments) {
      subs.push_back({r.length, r.volume, r.meanDensity, r.mass});
    }
    item.segments = std::move(subs);
    items.push_back(std::move(item));
  };

  // Convenience active-line accessors (line present with positive length).
  const auto activeSuction = [&]() -> const cryo::LineSpec* {
    return lines.has_value() && lines->suction.has_value() && lines->suction->length > 0
               ? &(*lines->suction)
               : nullptr;
  };
  const auto activeDischarge = [&]() -> const cryo::LineSpec* {
    return lines.has_value() && lines->discharge.has_value() && lines->discharge->length > 0
               ? &(*lines->discharge)
               : nullptr;
  };
  const auto activeLiquid = [&]() -> const cryo::LineSpec* {
    return lines.has_value() && lines->liquid.has_value() && lines->liquid->length > 0
               ? &(*lines->liquid)
               : nullptr;
  };
  const auto activeTwoPhase = [&]() -> const cryo::LineSpec* {
    return lines.has_value() && lines->twoPhase.has_value() && lines->twoPhase->length > 0
               ? &(*lines->twoPhase)
               : nullptr;
  };
  const bool marchSuction = segmentMarches.has_value() && segmentMarches->suction.has_value();
  const bool marchDischarge = segmentMarches.has_value() && segmentMarches->discharge.has_value();
  const bool marchLiquid = segmentMarches.has_value() && segmentMarches->liquid.has_value();
  const bool marchTwoPhase = segmentMarches.has_value() && segmentMarches->twoPhase.has_value();

  // ---- Suction line ------------------------------------------------------
  if (const cryo::LineSpec* sl = activeSuction()) {
    if (marchSuction) {
      pushSegmented(cryo::ChargeSegment::SuctionLine, LineRole::Suction, *segmentMarches->suction);
    } else {
      const double rhoEo = props.props("D", "P", state.Pe, "H", state.hEvapOut, fluid);
      const double rho1 = props.props("D", "P", state.P1, "H", state.h1, fluid);
      const double mean = 0.5 * (rhoEo + rho1);
      push(cryo::ChargeSegment::SuctionLine, lineVolume(sl->innerDiameter, sl->length), mean);
    }
  }

  // ---- Discharge line ----------------------------------------------------
  if (const cryo::LineSpec* dl = activeDischarge()) {
    if (marchDischarge) {
      pushSegmented(cryo::ChargeSegment::DischargeLine, LineRole::Discharge,
                    *segmentMarches->discharge);
    } else {
      const double rho = props.props("D", "P", state.P2, "H", state.h2, fluid);
      push(cryo::ChargeSegment::DischargeLine, lineVolume(dl->innerDiameter, dl->length), rho);
    }
  }

  // ---- Liquid line -------------------------------------------------------
  // PHASE GUARD: decide the phase from enthalpy — h3 ≤ hLiq(Pmid) ⇒ subcooled (PT flash safe);
  // otherwise the line contents have begun to flash ⇒ Zivi slip-corrected mean density.
  if (const cryo::LineSpec* ll = activeLiquid(); ll != nullptr && marchLiquid) {
    pushSegmented(cryo::ChargeSegment::LiquidLine, LineRole::Liquid, *segmentMarches->liquid);
  } else if (ll != nullptr) {
    const double Pmid = state.Pc - 0.5 * state.dpLiquid;
    const double hLiqMid = props.props("H", "P", Pmid, "Q", 0, fluid);
    const double rhoFmid = props.props("D", "P", Pmid, "Q", 0, fluid);
    double rho;
    if (state.h3 > hLiqMid) {
      const double rhoGmid = props.props("D", "P", Pmid, "Q", 1, fluid);
      const double xMid = qualityAt(props, fluid, Pmid, state.h3, /*hintLiquid=*/true);
      rho = ziviMeanDensity(xMid, rhoGmid, rhoFmid);
    } else {
      try {
        rho = props.props("D", "P", Pmid, "T", state.T3, fluid);
      } catch (const cryo::PropsError&) {
        rho = rhoFmid;  // PT flash rejected at the exact saturation boundary
      }
      // Belt-and-braces: a (sub)cooled liquid can never be less dense than sat liquid at Pmid.
      if (rho < rhoFmid) rho = rhoFmid;
    }
    push(cryo::ChargeSegment::LiquidLine, lineVolume(ll->innerDiameter, ll->length), rho);
  }

  // ---- Two-phase line ----------------------------------------------------
  if (const cryo::LineSpec* tp = activeTwoPhase()) {
    if (marchTwoPhase) {
      pushSegmented(cryo::ChargeSegment::TwoPhaseLine, LineRole::TwoPhase,
                    *segmentMarches->twoPhase);
    } else {
      const double x4 = qualityAt(props, fluid, state.Pe, state.h4, /*hintLiquid=*/true);
      const double mean = ziviMeanDensity(x4, rhoGe, rhoFe);
      push(cryo::ChargeSegment::TwoPhaseLine, lineVolume(tp->innerDiameter, tp->length), mean);
    }
  }

  // ---- Evaporator internal volume ---------------------------------------
  if (volumes.has_value() && volumes->evaporator.has_value() && *volumes->evaporator > 0) {
    const double x4 = qualityAt(props, fluid, state.Pe, state.h4, /*hintLiquid=*/true);
    const double liquidFrac = meanLiquidFraction(x4, 1, rhoGe, rhoFe);
    const double mean = twoPhaseDensity(rhoGe, rhoFe, liquidFrac);
    push(cryo::ChargeSegment::Evaporator, *volumes->evaporator, mean);
  }

  // ---- Condenser internal volume ----------------------------------------
  if (volumes.has_value() && volumes->condenser.has_value() && *volumes->condenser > 0) {
    const double V = *volumes->condenser;
    const double hVapC = props.props("H", "P", state.Pc, "Q", 1, fluid);
    const double hLiqC = props.props("H", "P", state.Pc, "Q", 0, fluid);
    const double rhoGc = props.props("D", "P", state.Pc, "Q", 1, fluid);
    const double rhoFc = props.props("D", "P", state.Pc, "Q", 0, fluid);

    const double dhDesup = std::max(0.0, state.h2 - hVapC);
    const double dhCond = std::max(0.0, hVapC - hLiqC);
    const double dhSub = std::max(0.0, hLiqC - state.h3);
    const double dhTot = dhDesup + dhCond + dhSub;

    double mean;
    if (dhTot <= 0) {
      mean = ziviMeanDensity(0.5, rhoGc, rhoFc);
    } else {
      const double rhoDesup =
          0.5 * (props.props("D", "P", state.Pc, "H", state.h2, fluid) + rhoGc);
      const double rhoWet = meanZiviDensityOverSpan(0, 1, rhoGc, rhoFc);
      const double rhoSub = 0.5 * (rhoFc + props.props("D", "P", state.Pc, "H", state.h3, fluid));
      const double massPerVol =
          (dhDesup * rhoDesup + dhCond * rhoWet + dhSub * rhoSub) / dhTot;
      mean = massPerVol;
    }
    push(cryo::ChargeSegment::Condenser, V, mean);
  }

  double total = 0;
  for (const cryo::ChargeItem& it : items) total += it.mass;
  return {total, std::move(items)};
}

}  // namespace cryo::cycle
