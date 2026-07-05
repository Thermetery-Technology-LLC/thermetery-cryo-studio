// ============================================================================================
// lineSegments.cpp — 1:1 transliteration of src/engine/cycle/lineSegments.ts.
//
// Line-locked against lineSegments.ts (the module the F reviewer diffs). Arithmetic association,
// clamped-x flash policy, per-role anchoring, segment-0 inlet-props identity, heat-gain length
// share and suction pFloor are transliterated verbatim; `double` everywhere; section-anchor
// comments preserved. Viscosity lookups mirror the caller-supplied fallback constant + onFallback
// callback; the march itself emits NO warnings (residual path).
// ============================================================================================
#include "cryo/cycle/lineSegments.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "cryo/cycle/lineLoss.hpp"     // singlePhaseDP, twoPhaseDP
#include "cryo/cycle/solverUtils.hpp"  // clamp

namespace cryo::cycle {

namespace {

// JS Math.PI is the IEEE-754 double nearest π; this literal is the identical bit pattern so the
// (π/4)·ID²·L volume arithmetic matches charge.ts / lineLoss.ts byte-for-byte.
constexpr double PI = 3.141592653589793;

// lineSegments.ts:97-100 — circular-tube internal volume, m³ (mirrors charge.ts::lineVolume).
double segmentVolume(double innerDiameter, double length) {
  return (PI / 4) * innerDiameter * innerDiameter * length;
}

// lineSegments.ts:108-115 — per-segment LineSpec view for the pure ΔP correlations. Only the
// fields equivalentLength/singlePhaseDP read are copied, VERBATIM from the LineSegment so the
// arithmetic in lineLoss is bit-identical to the lumped call.
cryo::LineSpec segmentSpec(const cryo::LineSegment& seg) {
  cryo::LineSpec spec;
  spec.length = seg.length;
  spec.innerDiameter = seg.innerDiameter;
  spec.bendCount = seg.bendCount;
  spec.totalBendAngle = seg.totalBendAngle;
  return spec;
}

// lineSegments.ts:293-312 — saturated-phase viscosity with fallback: V at (P, Q=q), fallback
// constant on PropsError.
double muWithFallback(cryo::PropsAPI& props, const std::string& fluid, double q, double P,
                      double fallback, const LineMarchOpts& opts) {
  try {
    return props.props("V", "P", P, "Q", q, fluid);
  } catch (const cryo::PropsError&) {
    if (opts.onFallback) opts.onFallback();
    return fallback;
  }
}

// lineSegments.ts:314-332 — single-phase viscosity with fallback: V at (P, H), fallback constant
// on PropsError.
double muWithFallbackPH(cryo::PropsAPI& props, const std::string& fluid, double P, double h,
                        double fallback, const LineMarchOpts& opts) {
  try {
    return props.props("V", "P", P, "H", h, fluid);
  } catch (const cryo::PropsError&) {
    if (opts.onFallback) opts.onFallback();
    return fallback;
  }
}

// lineSegments.ts:122-142 — vapor roles (suction/discharge): density and viscosity from the
// local (P, h). Viscosity failure falls back to the vapor constant and raises the caller's flag.
// (rho is unused at call sites — mu is the only field read — but kept for line-lock fidelity.)
double vaporPropsMu(cryo::PropsAPI& props, const std::string& fluid, double P, double h,
                    const LineMarchOpts& opts) {
  double mu;
  try {
    mu = props.props("V", "P", P, "H", h, fluid);
  } catch (const cryo::PropsError&) {
    if (opts.onFallback) opts.onFallback();
    mu = opts.vaporMuFallback;
  }
  return mu;
}

// lineSegments.ts:275-279 — clamped inlet quality for a liquid/two-phase boundary point, [0, 1].
// Uses the same hF/hG span as the ΔP model. Returns 0 when the flash denominator collapses.
double inletQuality(cryo::PropsAPI& props, const std::string& fluid, double P, double h) {
  const double hF = props.props("H", "P", P, "Q", 0, fluid);
  const double hG = props.props("H", "P", P, "Q", 1, fluid);
  return clamp((h - hF) / std::max(hG - hF, 1e-9), 0, 1);
}

// lineSegments.ts:281-291 — boundary density for a liquid/two-phase point: (P,h) flash,
// homogeneous in the wet region.
double boundaryRho(cryo::PropsAPI& props, const std::string& fluid, double P, double h) {
  const double hF = props.props("H", "P", P, "Q", 0, fluid);
  const double hG = props.props("H", "P", P, "Q", 1, fluid);
  const double x = clamp((h - hF) / std::max(hG - hF, 1e-9), 0, 1);
  if (x <= 0) return props.props("D", "P", P, "H", h, fluid);
  const double rhoF = props.props("D", "P", P, "Q", 0, fluid);
  const double rhoG = props.props("D", "P", P, "Q", 1, fluid);
  const double invRho = x / rhoG + (1 - x) / rhoF;
  return invRho > 0 ? 1 / invRho : rhoF;
}

}  // namespace

// lineSegments.ts:157-268
LineMarchResult marchLine(cryo::PropsAPI& props, const std::string& fluid, LineRole role,
                          double mdot, const std::vector<cryo::LineSegment>& segments,
                          const LineMarchInlet& inlet, const LineMarchOpts& opts) {
  const bool vapor = role == LineRole::Suction || role == LineRole::Discharge;
  // Suction/liquid march DOWNSTREAM (pressure falls with flow); discharge and twoPhase are
  // anchored at the condenser/evaporator inlet and marched AGAINST flow. Either way dP
  // accumulates as a positive magnitude and the caller applies the sign.
  const double pFloor = role == LineRole::Suction && opts.pFloorFrac.has_value()
                            ? *opts.pFloorFrac * inlet.P
                            : -std::numeric_limits<double>::infinity();

  // Heat-gain distribution: per-segment heatGain is authoritative when ANY segment carries it;
  // otherwise LineSpec.heatGain is split by length share (deterministic — array-index order,
  // length-weighted).
  const int n = static_cast<int>(segments.size());
  bool anySegHeat = false;
  for (const auto& s : segments)
    if (s.heatGain.has_value()) anySegHeat = true;
  double totalLen = 0;
  for (int i = 0; i < n; i++) totalLen += segments[static_cast<std::size_t>(i)].length;
  const auto heatGainOf = [&](int i) -> double {
    const cryo::LineSegment& seg = segments[static_cast<std::size_t>(i)];
    if (anySegHeat) return seg.heatGain.value_or(0);
    const double total = opts.heatGain.value_or(0);
    if (total == 0 || totalLen <= 0) return 0;
    return total * (seg.length / totalLen);
  };

  LineMarchResult out;
  std::vector<cryo::LineProfilePoint>& boundaries = out.boundaries;
  std::vector<LineMarchSegment>& perSegment = out.perSegment;

  double P = inlet.P;
  double h = inlet.h;
  double s = 0;
  double dPtotal = 0;

  // Boundary 0 — the flow inlet. x is null in vapor roles; in liquid/twoPhase roles it is the
  // clamped inlet quality (continuous across flash onset).
  {
    cryo::LineProfilePoint b0;
    b0.s = s;
    b0.P = P;
    b0.h = h;
    b0.x = vapor ? std::nullopt : std::optional<double>(inletQuality(props, fluid, P, h));
    b0.rho = inlet.rho;
    boundaries.push_back(b0);
  }

  for (int i = 0; i < n; i++) {
    const cryo::LineSegment& seg = segments[static_cast<std::size_t>(i)];
    const cryo::LineSpec spec = segmentSpec(seg);

    // Local properties: segment 0 uses the caller inlet ρ/μ verbatim (identity construction);
    // segments ≥ 1 re-evaluate at (P_i, h_i).
    double dPi;
    double meanRho;
    if (vapor) {
      const double rho = i == 0 ? inlet.rho : props.props("D", "P", P, "H", h, fluid);
      const double mu = i == 0 ? inlet.mu : vaporPropsMu(props, fluid, P, h, opts);
      dPi = singlePhaseDP(mdot, spec, rho, mu);
      meanRho = rho;
    } else {
      // Liquid / two-phase: ALWAYS-clamped quality x_i so the switch to twoPhaseDP is continuous
      // at flash onset (no C⁰ kink for the FD Jacobian).
      const double hF = props.props("H", "P", P, "Q", 0, fluid);
      const double hG = props.props("H", "P", P, "Q", 1, fluid);
      const double x = clamp((h - hF) / std::max(hG - hF, 1e-9), 0, 1);
      if (x > 0) {
        const double rhoF = props.props("D", "P", P, "Q", 0, fluid);
        const double rhoG = props.props("D", "P", P, "Q", 1, fluid);
        const double muF = muWithFallback(props, fluid, 0, P, opts.liquidMuFallback, opts);
        const double muG = muWithFallback(props, fluid, 1, P, opts.vaporMuFallback, opts);
        dPi = twoPhaseDP(mdot, spec, rhoF, rhoG, muF, muG, x);
        // Homogeneous mixture density (charge-mean input, matches twoPhaseDP).
        const double invRho = x / rhoG + (1 - x) / rhoF;
        meanRho = invRho > 0 ? 1 / invRho : rhoF;
      } else {
        // Single-phase liquid: segment 0 uses inlet ρ/μ verbatim, else re-evaluate.
        const double rho = i == 0 ? inlet.rho : props.props("D", "P", P, "H", h, fluid);
        const double mu =
            i == 0 ? inlet.mu
                   : muWithFallbackPH(props, fluid, P, h, opts.liquidMuFallback, opts);
        dPi = singlePhaseDP(mdot, spec, rho, mu);
        meanRho = rho;
      }
    }

    // Pressure walk anchored per role; magnitude accumulates positively.
    dPtotal += dPi;
    if (role == LineRole::Suction || role == LineRole::Liquid) {
      P = std::max(P - dPi, pFloor);
    } else {
      // discharge / twoPhase: against flow from the HX-inlet anchor.
      P = P + dPi;
    }

    // Enthalpy walk: h_{i+1} = h_i + heatGain_i / mdot (adiabatic ⇒ heatGain 0).
    const double dh = mdot > 0 ? heatGainOf(i) / mdot : 0;
    h = h + dh;
    s += seg.length;

    cryo::LineProfilePoint bp;
    bp.s = s;
    bp.P = P;
    bp.h = h;
    bp.x = vapor ? std::nullopt : std::optional<double>(inletQuality(props, fluid, P, h));
    bp.rho = vapor ? props.props("D", "P", P, "H", h, fluid) : boundaryRho(props, fluid, P, h);
    boundaries.push_back(bp);

    perSegment.push_back({dPi, meanRho, segmentVolume(seg.innerDiameter, seg.length)});
  }

  out.dP = dPtotal;
  return out;
}

}  // namespace cryo::cycle
