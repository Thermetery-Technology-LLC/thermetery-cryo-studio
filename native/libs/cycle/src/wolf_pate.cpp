// ============================================================================================
// wolf_pate.cpp — Wolf & Pate (2002) Eqs. (5)/(6) cross-check evaluator (see wolf_pate.hpp
// for the full provenance and the π11-denominator decision record). NATIVE-ONLY, cross-check
// role only — never the solver's flow model.
// ============================================================================================
#include "cryo/cycle/wolf_pate.hpp"

#include <cmath>
#include <cstdio>

namespace cryo::cycle {

namespace {

// Table 4 fitted envelope (2014 SI Handbook, p. 11.31). SI units here (m, K). Bounds are
// INCLUSIVE while the Handbook prints the ΔTsc/x ranges as strict inequalities — at a
// boundary-exact input the distinction is beneath measurement precision, and these checks are
// diagnostic-grade (callers gate on "violations empty", never on a boundary hairline).
constexpr double kDcMin = 0.66e-3, kDcMax = 1.1e-3;
constexpr double kLcMin = 2.032, kLcMax = 4.572;
constexpr double kLhxMin = 0.508, kLhxMax = 2.540;
constexpr double kTscMin = 1.0, kTscMax = 17.0;
constexpr double kTshMin = 3.0, kTshMax = 22.0;
constexpr double kXMin = 0.02, kXMax = 0.10;
// RP-948 experimental facility range. Li and Ds were statistically insignificant only
// within this tested geometry; they remain required applicability context.
constexpr double kLiMin = 0.1524, kLiMax = 0.6096;
constexpr double kDsMin = 4.9276e-3, kDsMax = 8.1026e-3;

void addViolation(std::vector<std::string>& out, const char* name, double value, double lo,
                  double hi, const char* unit) {
  if (value >= lo && value <= hi) return;
  char buf[128];
  std::snprintf(buf, sizeof(buf), "%s %.4g %s outside fitted range %.4g-%.4g %s", name, value,
                unit, lo, hi, unit);
  out.emplace_back(buf);
}

void addRequiredViolation(std::vector<std::string>& out, const char* name,
                          const std::optional<double>& value, double scale, double lo,
                          double hi, const char* unit) {
  if (!value.has_value()) {
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%s missing; source applicability requires %.4g-%.4g %s",
                  name, lo * scale, hi * scale, unit);
    out.emplace_back(buf);
    return;
  }
  addViolation(out, name, *value * scale, lo * scale, hi * scale, unit);
}

}  // namespace

std::vector<std::string> wolfPateEq5RangeViolations(const WolfPateSubcooledInputs& in) {
  std::vector<std::string> v;
  addViolation(v, "Dc", in.Dc * 1e3, kDcMin * 1e3, kDcMax * 1e3, "mm");
  addViolation(v, "Lc", in.Lc, kLcMin, kLcMax, "m");
  addViolation(v, "Lhx", in.Lhx, kLhxMin, kLhxMax, "m");
  addViolation(v, "dTsc", in.dTsc, kTscMin, kTscMax, "K");
  addViolation(v, "dTsh", in.dTsh, kTshMin, kTshMax, "K");
  addRequiredViolation(v, "Li", in.Li, 1.0, kLiMin, kLiMax, "m");
  addRequiredViolation(v, "Ds", in.Ds, 1e3, kDsMin, kDsMax, "mm");
  return v;
}

std::vector<std::string> wolfPateEq6RangeViolations(const WolfPateQualityInputs& in) {
  std::vector<std::string> v;
  addViolation(v, "Dc", in.Dc * 1e3, kDcMin * 1e3, kDcMax * 1e3, "mm");
  addViolation(v, "Lc", in.Lc, kLcMin, kLcMax, "m");
  addViolation(v, "x", in.x, kXMin, kXMax, "-");
  addViolation(v, "dTsh", in.dTsh, kTshMin, kTshMax, "K");
  addRequiredViolation(v, "Li", in.Li, 1.0, kLiMin, kLiMax, "m");
  addRequiredViolation(v, "Ds", in.Ds, 1e3, kDsMin, kDsMax, "mm");
  return v;
}

double wolfPateEq5MassFlow(cryo::PropsAPI& props, const std::string& fluid,
                           const WolfPateSubcooledInputs& in) {
  // Table 4 preamble: all properties at the SATURATION state at the capillary-tube inlet
  // temperature (subcooled inlet ⇒ Tin below the bubble point at inlet pressure).
  const double Tin = props.TbubbleAtP(fluid, in.Pcapin) - in.dTsc;
  const double muF = props.props("V", "T", Tin, "Q", 0, fluid);
  const double muG = props.props("V", "T", Tin, "Q", 1, fluid);
  const double nuF = 1.0 / props.props("D", "T", Tin, "Q", 0, fluid);
  const double cpF = props.props("C", "T", Tin, "Q", 0, fluid);

  const double pi1 = in.Lc / in.Dc;
  const double pi3 = in.Lhx / in.Dc;
  const double pi5 = in.Pcapin * in.Dc * in.Dc / (muF * muF * nuF);
  const double pi6 = in.Psuctin * in.Dc * in.Dc / (muF * muF * nuF);
  const double pi7 = in.dTsc * cpF * in.Dc * in.Dc / (muF * muF * nuF * nuF);
  const double pi8 = in.dTsh * cpF * in.Dc * in.Dc / (muF * muF * nuF * nuF);
  // μgc denominator — direct reconstruction of RP-948 Appendix-I predictions; see header.
  const double pi11 = (muF - muG) / muG;

  const double pi9 = 0.07602 * std::pow(pi1, -0.4583) * std::pow(pi3, 0.07751) *
                     std::pow(pi5, 0.7342) * std::pow(pi6, -0.1204) * std::pow(pi7, 0.03774) *
                     std::pow(pi8, -0.04085) * std::pow(pi11, 0.1768);
  return pi9 * in.Dc * muF;  // π9 = ṁ/(Dc·μfc)
}

double wolfPateEq6MassFlow(cryo::PropsAPI& props, const std::string& fluid,
                           const WolfPateQualityInputs& in) {
  // Quality inlet ⇒ the capillary-tube inlet temperature is the bubble point itself.
  const double Tin = props.TbubbleAtP(fluid, in.Pcapin);
  const double muF = props.props("V", "T", Tin, "Q", 0, fluid);
  const double nuF = 1.0 / props.props("D", "T", Tin, "Q", 0, fluid);
  const double cpF = props.props("C", "T", Tin, "Q", 0, fluid);

  const double pi1 = in.Lc / in.Dc;
  const double pi5 = in.Pcapin * in.Dc * in.Dc / (muF * muF * nuF);
  const double pi6 = in.Psuctin * in.Dc * in.Dc / (muF * muF * nuF);
  const double pi7 = 1.0 - in.x;
  const double pi8 = in.dTsh * cpF * in.Dc * in.Dc / (muF * muF * nuF * nuF);

  const double pi9 = 0.01960 * std::pow(pi1, -0.3127) * std::pow(pi5, 1.059) *
                     std::pow(pi6, -0.3662) * std::pow(pi7, 4.759) * std::pow(pi8, -0.04965);
  return pi9 * in.Dc * muF;  // π9 = ṁ/(Dc·μfc)
}

}  // namespace cryo::cycle
