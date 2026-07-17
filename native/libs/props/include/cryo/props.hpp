// ============================================================================================
// cryo/props.hpp — C++ mirror of the fluid-property API contract (src/engine/props/api.ts).
//
// [F]-ONLY CONTRACT FILE. N2.1 implements it in libs/props/src/ on top of the CoolProp
// submodule (native/third_party/CoolProp, pinned to the same v6.6.0 the WASM build wraps —
// that version lock is what makes the <0.1% props-parity gate honest). SI units only.
//
// Contract obligations carried over from api.ts:
//   - props() throws PropsError (with CoolProp's message + the failing call rendered like
//     "PropsSI('H','P',101325,'Q',1,'R290')") on invalid input — it must NEVER return
//     NaN/Infinity silently.
//   - The implementation owns its own caching (the TS side caches exact-float keyed calls in
//     propsCache; the native port mirrors that policy so call counts — and therefore warning
//     emission sites — line up during cycle-port parity work).
// ============================================================================================
#pragma once

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "cryo/types.hpp"  // SatTable

namespace cryo {

/// Mirror of api.ts PropsError: message is CoolProp's; call is the failing invocation text.
class PropsError : public std::runtime_error {
 public:
  explicit PropsError(const std::string& message, std::optional<std::string> call = std::nullopt)
      : std::runtime_error(message), call_(std::move(call)) {}
  const std::optional<std::string>& call() const noexcept { return call_; }

 private:
  std::optional<std::string> call_;
};

enum class FluidCategory : uint8_t { Natural, HC, HFC, HFO, Blend, ULT };

inline constexpr const char* toString(FluidCategory c) {
  switch (c) {
    case FluidCategory::Natural: return "natural";
    case FluidCategory::HC: return "HC";
    case FluidCategory::HFC: return "HFC";
    case FluidCategory::HFO: return "HFO";
    case FluidCategory::Blend: return "blend";
    case FluidCategory::ULT: return "ULT";
  }
  return "blend";
}

struct FluidInfo {
  std::string name;   ///< CoolProp name, e.g. "R290".
  std::string label;  ///< Human label, e.g. "R-290 (propane)".
  FluidCategory category{FluidCategory::Natural};
  std::optional<double> typicalEvapMin;  ///< Rough UI guidance, K.
};

/// Sampled two-phase dome for P-h diagrams (plain vectors, mirrors api.ts number[]).
struct SaturationDome {
  std::string fluid;
  double Tcrit{0};  ///< K.
  double Pcrit{0};  ///< Pa.
  std::vector<double> P;        ///< Monotonic, low P → ~0.995·Pcrit.
  std::vector<double> Tbubble;  ///< K at each P.
  std::vector<double> Tdew;     ///< K.
  std::vector<double> hLiq;     ///< J/kg (Q=0).
  std::vector<double> hVap;     ///< J/kg (Q=1).
};

/// Abstract property backend — the native analogue of the worker-owned PropsAPI. Every
/// engine module takes a PropsAPI& (dependency injection, same as TS); nothing below the
/// props layer includes CoolProp headers.
class PropsAPI {
 public:
  virtual ~PropsAPI() = default;

  /// Raw PropsSI pass-through. Throws PropsError on invalid input; never NaN/Inf silently.
  virtual double props(const std::string& output, const std::string& n1, double v1,
                       const std::string& n2, double v2, const std::string& fluid) = 0;

  virtual double TdewAtP(const std::string& fluid, double P) = 0;     ///< K (Q=1).
  virtual double TbubbleAtP(const std::string& fluid, double P) = 0;  ///< K (Q=0).
  virtual double PdewAtT(const std::string& fluid, double T) = 0;     ///< Pa (Q=1).
  virtual double PbubbleAtT(const std::string& fluid, double T) = 0;  ///< Pa (Q=0).

  virtual double Tcrit(const std::string& fluid) = 0;
  virtual double Pcrit(const std::string& fluid) = 0;
  /// Safe lower bounds for cycle iteration (≳ triple point / EOS limit).
  virtual double Tmin(const std::string& fluid) = 0;
  virtual double Pmin(const std::string& fluid) = 0;

  /// Sampled two-phase dome. n ≈ 60 default; implementation caches per (fluid, n).
  virtual SaturationDome saturationDome(const std::string& fluid, int n = 60) = 0;

  /// Curated refrigerant list known to work with this backend (validated in tests).
  virtual std::vector<FluidInfo> fluids() = 0;
};

/// N2.1 factory: CoolProp-backed singleton-style backend (thread-confined — the solver
/// thread owns props, mirroring "the worker owns props"; see the N3.3 threading design).
std::unique_ptr<PropsAPI> makeCoolPropBackend();

/// E8/γ (D-E8γ-4) column-softness mode (mirrors satTable.ts SatTableColumns):
///  - Full (default): every non-sigma column is row-gating; only sigma is soft. Byte-identical to
///    the pre-γ builder.
///  - Eos: the four transport columns (muF/muG/kF/kG) become soft LIKE sigma — a transport-only
///    failure keeps the row (nearest-neighbor back-fill); a transport column with ZERO valid rows
///    is zero-filled and flags SatTable.transportValid = false (+ ONE warning). Used ONLY by the
///    floodedPool prep (whose closures consume no transport column — the R1150 unblock).
enum class SatTableColumns { Full, Eos };

/// N2.1: saturation-table builder — port of satTable.ts buildSatTable (log-spaced knots over
/// [pLo, pHi] clamped to [Pmin, 0.95·Pcrit]; per-pressure row-drop with sigma back-fill;
/// >10% dropped ⇒ warning, <8 valid ⇒ critical/E0-fallback semantics surfaced to the caller
/// via `warnings`). Default n = 128 mirrors the TS march table knot-for-knot (Amendment 2).
SatTable buildSatTable(PropsAPI& props, const std::string& fluid, double pLo, double pHi,
                       int n, std::vector<SimWarning>& warnings,
                       SatTableColumns columns = SatTableColumns::Full);

}  // namespace cryo
