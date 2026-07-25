// ============================================================================================
// coolprop_backend.cpp — cryo::PropsAPI implemented on the CoolProp static library.
//
// N2.1 port of src/engine/props/index.ts (the coolprop-wasm backend). SI units throughout.
//
// Error model (mirrors index.ts exactly)
// --------------------------------------
// The high-level CoolProp::PropsSI / Props1SI do NOT throw on a computation failure: they catch
// internally, return a non-finite sentinel (_HUGE / ±Infinity, or the legacy -9999999), and
// store the human-readable reason in the global `errstring` parameter (cleared by the next
// successful call). We convert every non-finite / sentinel result into a cryo::PropsError whose
//   - message = CoolProp's errstring (falling back to a generic text), and
//   - call    = the failing invocation rendered like PropsSI('H','P',101325,'Q',1,'R290')
// so call counts and the errstring→message mapping line up with the TS side. This backend never
// returns NaN/Infinity silently.
//
// Caching: props() itself is uncached here (the cycle port wraps this backend with the
// props_cache memo — see props_cache.cpp / props_cache.hpp — mirroring the TS makeCachedProps
// layering). The trivial (Props1SI) scalars, Pmin, and the dome ARE cached in-backend, exactly
// as index.ts caches them (trivialCache / pminCache / domeCache), so those call counts match.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "CoolProp.h"  // CoolProp::PropsSI, Props1SI, get_global_param_string
#include "cryo/props.hpp"

namespace cryo {
namespace {

// --- Curated fluid list (verbatim from src/engine/props/index.ts FLUIDS). ------------------
// R508B is intentionally absent: unusable in the pinned build (see index.ts comment).
const std::vector<FluidInfo>& curatedFluids() {
  static const std::vector<FluidInfo> kFluids = {
      {"R600a", "R-600a (isobutane)", FluidCategory::HC, 258.0},
      {"R1234ze(E)", "R-1234ze(E)", FluidCategory::HFO, 258.0},
      {"R134a", "R-134a", FluidCategory::HFC, 248.0},
      {"R1234yf", "R-1234yf", FluidCategory::HFO, 248.0},
      {"R717", "R-717 (ammonia)", FluidCategory::Natural, 243.0},
      {"R290", "R-290 (propane)", FluidCategory::HC, 233.0},
      {"R407C", "R-407C", FluidCategory::Blend, 248.0},
      {"R404A", "R-404A", FluidCategory::Blend, 228.0},
      {"R410A", "R-410A", FluidCategory::Blend, 238.0},
      {"R507A", "R-507A", FluidCategory::Blend, 228.0},
      {"R1270", "R-1270 (propylene)", FluidCategory::HC, 225.0},
      {"R32", "R-32", FluidCategory::HFC, 233.0},
      {"R41", "R-41", FluidCategory::HFC, 225.0},
      {"R744", "R-744 (CO2)", FluidCategory::Natural, 223.0},
      {"R23", "R-23", FluidCategory::ULT, 188.0},
      {"R170", "R-170 (ethane)", FluidCategory::ULT, 183.0},
      {"R1150", "R-1150 (ethylene)", FluidCategory::ULT, 170.0},
      {"R14", "R-14", FluidCategory::ULT, 146.0},
      {"R50", "R-50 (methane)", FluidCategory::ULT,  110.0},
      {"R740", "R-740 (Argon)", FluidCategory::ULT,  88.0},
      {"R728", "R-728 (Nitrogen)", FluidCategory::ULT,  78.0},
  };
  return kFluids;
}

// Tuning constants (verbatim from index.ts).
constexpr double kTminMargin = 2.0;      // K above the EOS lower temperature limit.
constexpr double kTcritMargin = 0.15;    // K below Tcrit when sweeping the dome.
constexpr double kSentinelAbs = 1e300;   // |v| >= this ⇒ CoolProp failure sentinel.
constexpr double kSentinelNeg = -9999999;  // legacy CoolProp failure sentinel.

bool isFailureValue(double v) {
  return !std::isfinite(v) || std::fabs(v) >= kSentinelAbs || v == kSentinelNeg;
}

// Render numbers the way the TS template literal does (`${v}`): integers without a decimal
// point, otherwise the shortest round-tripping form. This only feeds the PropsError.call()
// text (never a parity gate on numbers), so an exact JS repr is not required — but keeping
// whole numbers integer-formatted matches the common cases (P=101325, Q=1, Q=0).
std::string numText(double v) {
  if (std::isfinite(v) && v == std::floor(v) && std::fabs(v) < 1e15) {
    return std::to_string(static_cast<long long>(v));
  }
  // Shortest form that round-trips; std::to_string is fine for the error text.
  std::string s = std::to_string(v);
  return s;
}

std::string propsCallText(const std::string& out, const std::string& n1, double v1,
                          const std::string& n2, double v2, const std::string& fluid) {
  return "PropsSI('" + out + "','" + n1 + "'," + numText(v1) + ",'" + n2 + "'," + numText(v2) +
         ",'" + fluid + "')";
}

std::string props1CallText(const std::string& fluid, const std::string& key) {
  return "Props1SI('" + fluid + "','" + key + "')";
}

// ------------------------------------------------------------------------------------------
// Backend
// ------------------------------------------------------------------------------------------
class CoolPropBackend final : public PropsAPI {
 public:
  double props(const std::string& output, const std::string& n1, double v1, const std::string& n2,
               double v2, const std::string& fluid) override {
    const double value = CoolProp::PropsSI(output, n1, v1, n2, v2, fluid);
    if (isFailureValue(value)) {
      fail(propsCallText(output, n1, v1, n2, v2, fluid));
    }
    return value;
  }

  double TdewAtP(const std::string& fluid, double P) override {
    return props("T", "P", P, "Q", 1, fluid);
  }
  double TbubbleAtP(const std::string& fluid, double P) override {
    return props("T", "P", P, "Q", 0, fluid);
  }
  double PdewAtT(const std::string& fluid, double T) override {
    return props("P", "T", T, "Q", 1, fluid);
  }
  double PbubbleAtT(const std::string& fluid, double T) override {
    return props("P", "T", T, "Q", 0, fluid);
  }

  double Tcrit(const std::string& fluid) override { return trivial(fluid, "TCRIT"); }
  double Pcrit(const std::string& fluid) override { return trivial(fluid, "PCRIT"); }

  // EOS lower temperature limit + safety margin, K.
  double Tmin(const std::string& fluid) override { return trivial(fluid, "TMIN") + kTminMargin; }

  // Dew pressure at Tmin(fluid) — the lowest pressure safely inside the EOS. Cached; on a
  // PropsError from PdewAtT (blend low edges can be flaky) fall back to the EOS PMIN limit.
  double Pmin(const std::string& fluid) override {
    auto it = pminCache_.find(fluid);
    if (it != pminCache_.end()) return it->second;
    double value;
    try {
      value = PdewAtT(fluid, Tmin(fluid));
    } catch (const PropsError&) {
      value = trivial(fluid, "PMIN");
    }
    pminCache_.emplace(fluid, value);
    return value;
  }

  SaturationDome saturationDome(const std::string& fluid, int n = 60) override {
    const std::string cacheKey = fluid + " " + std::to_string(n);
    auto it = domeCache_.find(cacheKey);
    if (it != domeCache_.end()) return it->second;

    const double Tc = Tcrit(fluid);
    const double Pc = Pcrit(fluid);
    const double Tlow = Tmin(fluid);  // includes kTminMargin
    const double Thigh = Tc - kTcritMargin;
    const int count = std::max(2, n);
    if (!(Thigh > Tlow)) {
      throw PropsError("saturationDome('" + fluid + "'): empty temperature range [" +
                           numText(Tlow) + ", " + numText(Thigh) + "] K",
                       "saturationDome('" + fluid + "'," + std::to_string(count) + ")");
    }

    SaturationDome dome;
    dome.fluid = fluid;
    dome.Tcrit = Tc;
    dome.Pcrit = Pc;
    const PropsError* lastError = nullptr;
    PropsError lastErrorStorage("");

    for (int i = 0; i < count; ++i) {
      const double T = Tlow + ((Thigh - Tlow) * i) / (count - 1);
      try {
        const double Pi = PdewAtT(fluid, T);
        // Enforce strict monotonicity in P (guard numerics).
        if (!dome.P.empty() && Pi <= dome.P.back()) continue;
        const double Tb = TbubbleAtP(fluid, Pi);
        const double Td = TdewAtP(fluid, Pi);
        const double hL = props("H", "P", Pi, "Q", 0, fluid);
        const double hV = props("H", "P", Pi, "Q", 1, fluid);
        dome.P.push_back(Pi);
        dome.Tbubble.push_back(Tb);
        dome.Tdew.push_back(Td);
        dome.hLiq.push_back(hL);
        dome.hVap.push_back(hV);
      } catch (const PropsError& err) {
        // Some blends fail near the EOS edges; skip the point rather than poison the dome.
        lastErrorStorage = err;
        lastError = &lastErrorStorage;
      }
    }

    const int minPoints = std::max(8, count / 2);
    if (static_cast<int>(dome.P.size()) < minPoints) {
      std::string msg = "saturationDome('" + fluid + "'): only " + std::to_string(dome.P.size()) +
                        "/" + std::to_string(count) + " points computable";
      if (lastError) msg += std::string(" — last failure: ") + lastError->what();
      throw PropsError(msg, "saturationDome('" + fluid + "'," + std::to_string(count) + ")");
    }

    auto [insertIt, _] = domeCache_.emplace(cacheKey, std::move(dome));
    return insertIt->second;
  }

  std::vector<FluidInfo> fluids() override { return curatedFluids(); }

 private:
  // CoolProp's last error message ('' when none). Reading may clear it.
  static std::string lastErrstring() {
    try {
      std::string s = CoolProp::get_global_param_string("errstring");
      // trim
      const auto b = s.find_first_not_of(" \t\r\n");
      if (b == std::string::npos) return "";
      const auto e = s.find_last_not_of(" \t\r\n");
      return s.substr(b, e - b + 1);
    } catch (...) {
      return "";
    }
  }

  [[noreturn]] static void fail(const std::string& call) {
    const std::string cpMsg = lastErrstring();
    const std::string message =
        !cpMsg.empty() ? cpMsg : "CoolProp returned an invalid value for " + call;
    throw PropsError(message, call);
  }

  // Trivial (state-independent) property via Props1SI, cached per fluid+key.
  double trivial(const std::string& fluid, const std::string& key) {
    const std::string cacheKey = fluid + " " + key;
    auto it = trivialCache_.find(cacheKey);
    if (it != trivialCache_.end()) return it->second;
    const double value = CoolProp::Props1SI(fluid, key);
    if (isFailureValue(value)) fail(props1CallText(fluid, key));
    trivialCache_.emplace(cacheKey, value);
    return value;
  }

  std::map<std::string, double> trivialCache_;
  std::map<std::string, double> pminCache_;
  std::map<std::string, SaturationDome> domeCache_;
};

}  // namespace

std::unique_ptr<PropsAPI> makeCoolPropBackend() { return std::make_unique<CoolPropBackend>(); }

}  // namespace cryo
