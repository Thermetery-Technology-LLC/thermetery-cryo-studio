// ============================================================================================
// coolprop_backend.cpp — cryo::PropsAPI implemented on the CoolProp static library.
//
// N2.1 port of src/engine/props/index.ts (the coolprop-wasm backend). SI units throughout.
//
// Error model (mirrors index.ts exactly)
// --------------------------------------
// The high-level CoolProp::PropsSI / Props1SI do NOT throw on a computation failure: they catch
// internally, return a non-finite sentinel (_HUGE / ±Infinity, or the legacy -9999999), and
// store the human-readable reason in the global errstring parameter. Reading it via
// get_global_param_string("errstring") returns and clears it. We convert each sentinel into an error.
//   - message = CoolProp's errstring (falling back to a generic text), and
//   - call    = the failing invocation rendered like PropsSI('H','P',101325,'Q',1,'R290')
// so call counts and the errstring→message mapping line up with the TS side. This backend never
// returns NaN/Infinity silently.
//
// Caching: props() itself is VALUE-uncached here (the cycle port wraps this backend with the
// props_cache memo — see props_cache.cpp / props_cache.hpp — mirroring the TS makeCachedProps
// layering). The trivial (Props1SI) scalars, Pmin, and the dome ARE cached in-backend, exactly
// as index.ts caches them (trivialCache / pminCache / domeCache), so those call counts match.
//
// AbstractState reuse (perf, 2026-08-10): props() dispatches through a per-fluid CACHED
// low-level AbstractState (HEOS) instead of string PropsSI. String PropsSI reconstructs the
// state on EVERY call — fluid re-parse, and for the predefined blends (R404A/R507A/...) a full
// mixture setup plus TWO backend clones for SatL/SatV — then discards it; measured ~13x that
// cost on a 128-knot saturation-table build. The low-level path runs the SAME HEOS flash
// (generate_update_pair → update → keyed_output is exactly what _PropsSImulti does), so values
// are bit-identical — gated by a byte-compare of the canonical coupled dump. A handle that
// throws mid-flash is DROPPED (recreated on next use) so no solver guess-state can survive a
// failure and leak call-history into later results. Unknown parameter names, trivial outputs,
// and unmappable input pairs fall back to the original string path unchanged. This backend is
// thread-confined (one instance per SolverThread / CLI run) — the handle cache is unlocked.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "AbstractState.h"    // low-level per-fluid state handles (the props() fast path)
#include "CoolProp.h"         // CoolProp::PropsSI, Props1SI, get_global_param_string
#include "DataStructures.h"   // get_parameter_index / generate_update_pair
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

// CoolProp's high-level string API and errstring are a single process-global
// failure channel. A function-static mutex avoids initialization order concerns
// while serializing the invocation-to-error-read transaction across backends.
std::mutex& coolPropStringPathMutex() {
  static std::mutex mutex;
  return mutex;
}

// ------------------------------------------------------------------------------------------
// Backend
// ------------------------------------------------------------------------------------------
class CoolPropBackend final : public PropsAPI {
 public:
  double props(const std::string& output, const std::string& n1, double v1, const std::string& n2,
               double v2, const std::string& fluid) override {
    // Low-level fast path (see the header note). Any unmappable name/pair falls through to the
    // string path below; any flash failure converts to the SAME PropsError the string path
    // raises (PropsSI stores e.what() in errstring — here the exception carries it directly).
    CoolProp::parameters op{};
    CoolProp::parameters ip1{};
    CoolProp::parameters ip2{};
    bool mapped = true;
    try {
      op = CoolProp::get_parameter_index(output);
      ip1 = CoolProp::get_parameter_index(n1);
      ip2 = CoolProp::get_parameter_index(n2);
    } catch (...) {
      mapped = false;
    }
    if (mapped) {
      // Trivial outputs are STATE-FREE and string PropsSI never runs the flash for them — e.g.
      // 'M' succeeds even at an out-of-range (P,Q) (the sat-table row gating probes range edges
      // exactly like that). Running the flash first would throw where the string path returns a
      // value, flipping caller behavior (observed: coupled::coupled rigs losing their pool
      // table). Mirror the short-circuit exactly.
      if (CoolProp::is_trivial_parameter(op)) {
        try {
          CoolProp::AbstractState& st = stateFor(fluid);
          const double value = st.trivial_keyed_output(op);
          if (isFailureValue(value)) {
            fail(propsCallText(output, n1, v1, n2, v2, fluid));
          }
          return value;
        } catch (const PropsError&) {
          throw;
        } catch (const std::exception& err) {
          stateCache_.erase(fluid);
          throw PropsError(err.what(), propsCallText(output, n1, v1, n2, v2, fluid));
        }
      }
      double o1 = 0;
      double o2 = 0;
      const CoolProp::input_pairs pair = CoolProp::generate_update_pair(ip1, v1, ip2, v2, o1, o2);
      if (pair != CoolProp::INPUT_PAIR_INVALID) {
        try {
          CoolProp::AbstractState& st = stateFor(fluid);
          st.update(pair, o1, o2);
          const double value = st.keyed_output(op);
          if (isFailureValue(value)) {
            fail(propsCallText(output, n1, v1, n2, v2, fluid));
          }
          return value;
        } catch (const PropsError&) {
          throw;
        } catch (const std::exception& err) {
          // Never reuse a handle after a failed flash — recreate on next use (determinism:
          // results must not depend on call history).
          stateCache_.erase(fluid);
          throw PropsError(err.what(), propsCallText(output, n1, v1, n2, v2, fluid));
        }
      }
    }
    const std::lock_guard<std::mutex> lock(coolPropStringPathMutex());
    const double value = CoolProp::PropsSI(output, n1, v1, n2, v2, fluid);
    if (isFailureValue(value)) {
      failLocked(propsCallText(output, n1, v1, n2, v2, fluid));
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
  // Caller holds coolPropStringPathMutex. Reading clears CoolProp's errstring.
  static std::string lastErrstringLocked() {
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

  [[noreturn]] static void failLocked(const std::string& call) {
    const std::string cpMsg = lastErrstringLocked();
    const std::string message =
        !cpMsg.empty() ? cpMsg : "CoolProp returned an invalid value for " + call;
    throw PropsError(message, call);
  }

  [[noreturn]] static void fail(const std::string& call) {
    const std::lock_guard<std::mutex> lock(coolPropStringPathMutex());
    failLocked(call);
  }

  // Trivial (state-independent) property via Props1SI, cached per fluid+key.
  double trivial(const std::string& fluid, const std::string& key) {
    const std::string cacheKey = fluid + " " + key;
    auto it = trivialCache_.find(cacheKey);
    if (it != trivialCache_.end()) return it->second;
    double value = 0;
    {
      const std::lock_guard<std::mutex> lock(coolPropStringPathMutex());
      value = CoolProp::Props1SI(fluid, key);
      if (isFailureValue(value)) failLocked(props1CallText(fluid, key));
    }
    trivialCache_.emplace(cacheKey, value);
    return value;
  }

  // Per-fluid low-level handle (see the header note; dropped on flash failure). Thread-confined.
  // E15/M0 (D-E15-2, the kind-aware factory): a fluid string carrying CoolProp's own "INCOMP::"
  // backend prefix builds an incompressible state — the name and an optional bracketed
  // fraction ("INCOMP::MEG[0.3]") are split by CoolProp's extract_fractions and the fraction is
  // set in the fluid's own composition basis (mass for the MEG/MPG/… solutions). EVERY other
  // string takes the shipped `factory("HEOS", fluid)` call unchanged, so no pre-E15 fluid's
  // handle construction moves (the coupled/conduction goldens are the byte proof).
  CoolProp::AbstractState& stateFor(const std::string& fluid) {
    auto it = stateCache_.find(fluid);
    if (it == stateCache_.end()) {
      static const std::string kIncompPrefix = "INCOMP::";
      std::shared_ptr<CoolProp::AbstractState> state;
      if (fluid.compare(0, kIncompPrefix.size(), kIncompPrefix) == 0) {
        std::vector<double> fractions;
        const std::string name =
            CoolProp::extract_fractions(fluid.substr(kIncompPrefix.size()), fractions);
        state.reset(CoolProp::AbstractState::factory("INCOMP", name));
        if (!fractions.empty()) {
          if (state->using_mass_fractions()) state->set_mass_fractions(fractions);
          else if (state->using_volu_fractions()) state->set_volu_fractions(fractions);
          else state->set_mole_fractions(fractions);
        }
      } else {
        state.reset(CoolProp::AbstractState::factory("HEOS", fluid));
      }
      it = stateCache_.emplace(fluid, std::move(state)).first;
    }
    return *it->second;
  }

  std::map<std::string, double> trivialCache_;
  std::map<std::string, double> pminCache_;
  std::map<std::string, SaturationDome> domeCache_;
  std::map<std::string, std::shared_ptr<CoolProp::AbstractState>> stateCache_;
};

}  // namespace

std::unique_ptr<PropsAPI> makeCoolPropBackend() { return std::make_unique<CoolPropBackend>(); }

}  // namespace cryo
