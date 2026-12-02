// ============================================================================================
// incomp_table_test (labels cpu;coolprop) — E15/M0 acceptance (i), (ii), (v), (vi) on the
// CoolProp lane.
//   (i)  absent ⇒ byte-identical: buildCoolantTable({coolprop, "Water"}) on the waterblock
//        preset's operating point (300 K inlet, 2e5 Pa, the prep's 10 K minimum span) equals a
//        VERBATIM copy of the pre-E15 solver_thread.cpp buildAppLiquidPropTable body `==` on
//        every column, Tsat and knot count; freezeT absent; domeless false.
//   (ii) INCOMP::MEG-30% at 2e5 Pa over [253, 293] K: 64 knots, h ascending, ρ and μ decreasing
//        in T, freezeT present and REALIZED (pinned exact at 1e-9 rel — the pin below was frozen
//        from the first run on this box: win32, dev-w64devkit-full, CoolProp submodule
//        ba21c74f). 253 K sits below the freeze point, so the floor is clipped
//        (COOLANT_TABLE_CLIPPED) and the 64 knots cover [T_freeze, 293].
//   (v)  INCOMP::Water vs HEOS Water over [275, 350] K: the worst relative differences in ρ, cp
//        and μ are REALIZED (printed) and pinned as tolerances (PROVISIONAL bands until the first
//        run; then the realized values, rounded up).
//   (vi) refusals: an unknown INCOMP name ⇒ COOLANT_FLUID_UNKNOWN; a mass fraction outside
//        CoolProp's own fitted range ⇒ COOLANT_FRACTION_OUT_OF_RANGE (bounds read from CoolProp).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "cryo/coolant_table.hpp"
#include "cryo/props.hpp"
#include "test_util.hpp"

using cryotest::check;
using cryotest::checkRel;

namespace {

bool hasCode(const std::vector<cryo::SimWarning>& ws, const char* code) {
  for (const auto& w : ws)
    if (w.code == code) return true;
  return false;
}

// ---- The pre-E15 app builder, copied VERBATIM from solver_thread.cpp (2026-10-30, 18fd0cf) ----
constexpr int kSpTableN = 64;
constexpr double kSpTsatMarginK = 0.5;
constexpr int kSpMinValidPoints = 4;
std::optional<cryo::LiquidPropTable> buildAppLiquidPropTable(cryo::PropsAPI& props,
                                                             const std::string& fluid, double tLo,
                                                             double tHi, double pressure) {
  double Tsat = 0;
  try {
    Tsat = props.props("T", "P", pressure, "Q", 0, fluid);
  } catch (const std::exception&) {
    return std::nullopt;  // TS: SP_PROPS_RANGE (dropped by the prep's dedup rule)
  }
  const double lo = tLo;
  const double hi = std::min(tHi, Tsat - kSpTsatMarginK);
  if (!(lo > 0) || !(hi > lo)) return std::nullopt;  // TS: empty liquid range after clamping

  cryo::LiquidPropTable t;
  t.fluid = fluid;
  t.pressure = pressure;
  t.Tsat = Tsat;
  for (int i = 0; i < kSpTableN; ++i) {
    const double Ti = lo + ((hi - lo) * i) / (kSpTableN - 1);
    try {
      const double hi_ = props.props("H", "T", Ti, "P", pressure, fluid);
      const double rhoi = props.props("D", "T", Ti, "P", pressure, fluid);
      const double mui = props.props("V", "T", Ti, "P", pressure, fluid);
      const double ki = props.props("L", "T", Ti, "P", pressure, fluid);
      const double cpi = props.props("C", "T", Ti, "P", pressure, fluid);
      t.T.push_back(Ti);
      t.h.push_back(hi_);
      t.rho.push_back(rhoi);
      t.mu.push_back(mui);
      t.k.push_back(ki);
      t.cp.push_back(cpi);
    } catch (const std::exception&) {
      // Drop this grid point (all columns together so rows stay aligned) — the TS PropsError path.
    }
  }
  if (static_cast<int>(t.T.size()) < kSpMinValidPoints) return std::nullopt;
  return t;
}

bool sameColumns(const cryo::LiquidPropTable& a, const cryo::LiquidPropTable& b) {
  return a.fluid == b.fluid && a.pressure == b.pressure && a.Tsat == b.Tsat && a.T == b.T &&
         a.h == b.h && a.rho == b.rho && a.mu == b.mu && a.k == b.k && a.cp == b.cp;
}

// ---- (ii)/(v) pins. NaN ⇒ "not yet realized": the check prints and passes; replace with the
// realized value after the first run (the kickoff's realized-pin rule). ----
constexpr double kNotYetRealized = std::numeric_limits<double>::quiet_NaN();
constexpr double kMegFreezeTPin = 258.57422213921586;  // K, REALIZED 2026-10-30 (first run) — (ii)
// (v) realized 2026-10-30 (first run, PROVISIONAL bands were 1e-2 / 1e-2 / 5e-2): worst rel
// rho 3.104882e-03, cp 7.202700e-03, mu 1.380884e-02 (k 8.905133e-03, not gated). Pinned at the
// realized values rounded up one digit.
constexpr double kWaterRhoRelTol = 3.2e-3;
constexpr double kWaterCpRelTol = 7.5e-3;
constexpr double kWaterMuRelTol = 1.4e-2;

void absentIsVerbatim(cryo::PropsAPI& props) {
  // The waterblock preset's operating point through the prep's span rule: Tin = 300 K, P = 2e5 Pa,
  // span = Tin + max(10, 1.5·ΔT_est); the minimum span is exercised here (ΔT_est small).
  const std::optional<cryo::LiquidPropTable> old =
      buildAppLiquidPropTable(props, "Water", 300.0, 310.0, 2e5);
  cryo::CoolantFluidSpec water;  // the implicit default: {coolprop, "Water"}
  const cryo::CoolantTableBuild b = cryo::buildCoolantTable(props, water, 2e5, 300.0, 310.0);
  check(old.has_value() && b.table.has_value(), "absent: both builders produce a table");
  check(!b.domeless, "absent: Water is not dome-less");
  check(b.warnings.empty(), "absent: no warnings on the Water path");
  if (old && b.table) {
    check(sameColumns(*old, *b.table), "absent: table == the pre-E15 builder on every column");
    check(!b.table->freezeT.has_value(), "absent: freezeT absent on the HEOS kind");
    check(b.table->saturationByPressure.empty(), "absent: no pressure-dependent saturation knots");
    check(static_cast<int>(b.table->T.size()) == 64, "absent: 64 knots");
    std::printf("  [incomp_table] Water 2e5 Pa: Tsat %.17g K, %zu knots, h[0] %.17g J/kg\n",
                b.table->Tsat, b.table->T.size(), b.table->h.front());
  }
  // A wider span and a second HEOS liquid take the same verbatim arm.
  const std::optional<cryo::LiquidPropTable> oldE =
      buildAppLiquidPropTable(props, "Ethanol", 280.0, 330.0, 1.5e5);
  cryo::CoolantFluidSpec ethanol;
  ethanol.name = "Ethanol";
  const cryo::CoolantTableBuild bE = cryo::buildCoolantTable(props, ethanol, 1.5e5, 280.0, 330.0);
  check(oldE.has_value() && bE.table.has_value() && sameColumns(*oldE, *bE.table),
        "absent: Ethanol HEOS arm == the pre-E15 builder");
}

void waterSaturationByPressure(cryo::PropsAPI& props) {
  const auto build = cryo::buildCoolantTable(props, cryo::CoolantFluidSpec{}, 2e5, 300.0, 310.0, true);
  check(build.table && build.table->saturationByPressure.size() >= 2,
        "water: pressure-resolved table carries a bubble-point curve");
  if (!build.table || build.table->saturationByPressure.size() < 2) return;
  const auto& curve = build.table->saturationByPressure;
  check(curve.front()[0] == 1e5 && curve.back()[0] == 2e5 && curve.back()[1] - curve.front()[1] > 15,
        "water: the half-inlet pressure has a materially lower boiling temperature");
  bool monotone = true;
  double largestError = 0;
  for (std::size_t i = 0; i < curve.size(); ++i) {
    if (i) monotone = monotone && curve[i][0] > curve[i - 1][0] && curve[i][1] > curve[i - 1][1];
    const double direct = props.props("T", "P", curve[i][0], "Q", 0, "Water");
    largestError = std::max(largestError, std::abs(curve[i][1] - direct));
  }
  check(monotone && largestError < 1e-6, "water: every saturation knot agrees with the direct liquid bubble point");
}

void megThirtyPercent(cryo::PropsAPI& props) {
  cryo::CoolantFluidSpec meg;
  meg.kind = cryo::CoolantFluidKind::Incomp;
  meg.name = "MEG";
  meg.massFraction = 0.3;
  const cryo::CoolantTableBuild b = cryo::buildCoolantTable(props, meg, 2e5, 253.0, 293.0);
  for (const auto& w : b.warnings)
    std::printf("  [incomp_table] MEG-30%% warning %s: %s\n", w.code.c_str(), w.message.c_str());
  check(b.table.has_value(), "meg: table builds");
  check(b.domeless, "meg: dome-less");
  if (!b.table) return;
  const cryo::LiquidPropTable& t = *b.table;
  check(t.fluid == "INCOMP::MEG-30%", "meg: table name");
  check(static_cast<int>(t.T.size()) == 64, "meg: 64 knots");
  check(t.freezeT.has_value(), "meg: freezeT present");
  bool hAsc = true, rhoDec = true, muDec = true;
  for (std::size_t i = 1; i < t.T.size(); ++i) {
    hAsc = hAsc && t.h[i] > t.h[i - 1];
    rhoDec = rhoDec && t.rho[i] < t.rho[i - 1];
    muDec = muDec && t.mu[i] < t.mu[i - 1];
  }
  check(hAsc, "meg: h ascending");
  check(rhoDec, "meg: rho decreasing in T");
  check(muDec, "meg: mu decreasing in T");
  if (t.freezeT) {
    std::printf("  [incomp_table] MEG-30%% freezeT REALIZED = %.17g K (%.3f degC); span [%.17g, %.17g]; Tsat(ceiling) %.17g\n",
                *t.freezeT, *t.freezeT - 273.15, t.T.front(), t.T.back(), t.Tsat);
    check(*t.freezeT > 250.0 && *t.freezeT < 265.0,
          "meg: freeze point in the physically plausible band for 30 % EG (250–265 K)");
    if (!std::isnan(kMegFreezeTPin)) checkRel(*t.freezeT, kMegFreezeTPin, 1e-9, "meg: freezeT == pin (1e-9 rel)");
    // 253 K is below the freeze point ⇒ the floor was clipped there and the 64 knots start at it.
    check(hasCode(b.warnings, cryo::COOLANT_TABLE_CLIPPED), "meg: floor clipped ⇒ COOLANT_TABLE_CLIPPED");
    check(t.T.front() == *t.freezeT && t.T.back() == 293.0, "meg: knots cover [T_freeze, 293]");
  }
  check(t.Tsat > 293.0, "meg: validity ceiling (Tmax) above the span");
  std::printf("  [incomp_table] MEG-30%% at 263 K: rho %.6g cp %.6g mu %.6g k %.6g\n",
              t.rho[16], t.cp[16], t.mu[16], t.k[16]);
  // The same spec in a span fully inside the fit emits no clip.
  const cryo::CoolantTableBuild inside = cryo::buildCoolantTable(props, meg, 2e5, 263.0, 293.0);
  check(inside.table.has_value() && inside.warnings.empty(), "meg: in-range span emits no warning");
}

void incompVsHeosWater(cryo::PropsAPI& props) {
  cryo::CoolantFluidSpec heos;  // Water
  cryo::CoolantFluidSpec incomp;
  incomp.kind = cryo::CoolantFluidKind::Incomp;
  incomp.name = "Water";
  const cryo::CoolantTableBuild a = cryo::buildCoolantTable(props, heos, 2e5, 275.0, 350.0);
  const cryo::CoolantTableBuild b = cryo::buildCoolantTable(props, incomp, 2e5, 275.0, 350.0);
  for (const auto& w : b.warnings)
    std::printf("  [incomp_table] INCOMP::Water warning %s: %s\n", w.code.c_str(), w.message.c_str());
  check(a.table.has_value() && b.table.has_value(), "water: both tables build");
  if (!a.table || !b.table) return;
  check(a.table->T == b.table->T, "water: identical 64-knot grids (no clip on either side)");
  double wRho = 0, wCp = 0, wMu = 0, wK = 0;
  for (std::size_t i = 0; i < a.table->T.size() && i < b.table->T.size(); ++i) {
    wRho = std::max(wRho, cryotest::relErr(b.table->rho[i], a.table->rho[i]));
    wCp = std::max(wCp, cryotest::relErr(b.table->cp[i], a.table->cp[i]));
    wMu = std::max(wMu, cryotest::relErr(b.table->mu[i], a.table->mu[i]));
    wK = std::max(wK, cryotest::relErr(b.table->k[i], a.table->k[i]));
  }
  std::printf("  [incomp_table] INCOMP::Water vs HEOS Water [275, 350] K worst rel: rho %.6e cp %.6e mu %.6e k %.6e\n",
              wRho, wCp, wMu, wK);
  check(wRho <= kWaterRhoRelTol, "water: rho within the pinned tolerance");
  check(wCp <= kWaterCpRelTol, "water: cp within the pinned tolerance");
  check(wMu <= kWaterMuRelTol, "water: mu within the pinned tolerance");
  check(!b.table->freezeT.has_value() || *b.table->freezeT < 275.0,
        "water: INCOMP freezeT (if any) below the span");
}

void refusals(cryo::PropsAPI& props) {
  cryo::CoolantFluidSpec unknown;
  unknown.kind = cryo::CoolantFluidKind::Incomp;
  unknown.name = "NoSuchBrine";
  const cryo::CoolantTableBuild u = cryo::buildCoolantTable(props, unknown, 2e5, 260.0, 290.0);
  check(!u.table.has_value() && hasCode(u.warnings, cryo::COOLANT_FLUID_UNKNOWN),
        "refuse: unknown INCOMP name ⇒ COOLANT_FLUID_UNKNOWN");

  cryo::CoolantFluidSpec rich;
  rich.kind = cryo::CoolantFluidKind::Incomp;
  rich.name = "MEG";
  rich.massFraction = 0.9;  // CoolProp's MEG fit stops at 0.6
  const cryo::CoolantTableBuild r = cryo::buildCoolantTable(props, rich, 2e5, 260.0, 290.0);
  for (const auto& w : r.warnings)
    std::printf("  [incomp_table] MEG-90%% warning %s: %s\n", w.code.c_str(), w.message.c_str());
  check(!r.table.has_value() && hasCode(r.warnings, cryo::COOLANT_FRACTION_OUT_OF_RANGE),
        "refuse: fraction outside CoolProp's fitted range ⇒ COOLANT_FRACTION_OUT_OF_RANGE");

  cryo::CoolantFluidSpec hot = rich;
  hot.massFraction = 0.3;
  const cryo::CoolantTableBuild h = cryo::buildCoolantTable(props, hot, 2e5, 400.0, 450.0);
  check(!h.table.has_value() && hasCode(h.warnings, cryo::COOLANT_TABLE_INVALID),
        "refuse: span above Tmax ⇒ COOLANT_TABLE_INVALID");

  // The HEOS arm keeps its silent-nullopt contract (the engine dispatch owns SP_PROPS_RANGE).
  cryo::CoolantFluidSpec bogus;
  bogus.name = "NoSuchRefrigerant";
  const cryo::CoolantTableBuild hb = cryo::buildCoolantTable(props, bogus, 2e5, 300.0, 310.0);
  check(!hb.table.has_value() && hb.warnings.empty(), "refuse: HEOS unknown ⇒ nullopt, no warning (dedup)");
}

}  // namespace

int main() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  absentIsVerbatim(*props);
  waterSaturationByPressure(*props);
  megThirtyPercent(*props);
  incompVsHeosWater(*props);
  refusals(*props);
  return cryotest::summary("props::incomp_table");
}
