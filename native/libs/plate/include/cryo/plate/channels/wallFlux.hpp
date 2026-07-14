// ============================================================================================
// cryo/plate/channels/wallFlux.hpp — per-face wall-flux closure
// (1:1 port of src/engine/plate/channels/wallFlux.ts).
//
// Solve q″ = [E_lag·hL + S_lag·h_pool(q″)]·(Tw − Tf) for one face with a fixed 40 ln-bisections
// (no tolerance branch — data-deterministic). E/S/hL frozen at the LAGGED bin flux (the model
// choice that makes the closure well-posed in boiling-dominated states). Verbatim-carry (golden
// qpp/h ≤ 1e-9 rel; chf flag exact): Q_HARD_CAP 1e7, WALL_FLUX_BISECTIONS 40, bracket
// [0.1·hL·ΔT, min(1e7, 0.8·q_Zuber)], runaway/clamp semantics, ΔT ≤ 0 path.
// ============================================================================================
#pragma once

#include <functional>
#include <optional>

#include "cryo/plate/channels/correlations.hpp"  // GungorWintertonInput, GWFactors

namespace cryo::plate {

inline constexpr double Q_HARD_CAP = 1e7;
inline constexpr int WALL_FLUX_BISECTIONS = 40;

struct WallFluxInput {
  double Tw{0};  ///< Wall (solid-cell) temperature from the previous conduction solve, K.
  double Tf{0};  ///< Local fluid temperature (Tsat at the bin's pressure), K.
  /// GW state at this face's bin; `qpp` is the unknown here (ignored on input — the solver
  /// evaluates gwFactors at the lagged flux).
  GungorWintertonInput state;
  double laggedQpp{0};  ///< Lagged bin heat flux for the E/S factors, W/m².
  double sigma{0};      ///< Surface tension for the Zuber CHF bracket cap, N/m (≤ 0 disables).
  /// Pre-frozen per-BIN E/S/hL bundle. The GW factors are a pure function of `state` (at the
  /// lagged flux) and never depend on ΔT, so a caller evaluating many faces of one bin may
  /// compute the bundle ONCE and pass it here; the solver then skips its own gwFactors call.
  /// Absent ⇒ computed internally (identical value). Pure hoist — output stays byte-identical.
  std::optional<GWFactors> factors;
};

struct WallFluxResult {
  double qpp{0};        ///< Converged wall heat flux, W/m² (clamped to the cap when chf).
  double h{0};          ///< Robin coefficient q″/ΔT; lagged-flux GW value when ΔT ≤ 0.
  bool chf{false};      ///< Demanded flux exceeded the CHF-derived cap (runaway).
  GWFactors factors;    ///< E/S factors at the lagged flux (audits/diagnostics).
};

struct FluxBisectionResult {
  double q{0};
  bool runaway{false};
};

/// Generic fixed-count ln-bisection for q = h(q)·ΔT closures with concave h(q). Preconditions:
/// residual(qLo) < 0 and ΔT > 0; qHi ≤ qLo or residual(qHi) < 0 ⇒ runaway.
FluxBisectionResult solveFluxBisection(const std::function<double(double)>& hOfQ, double dT,
                                       double qLo, double qHi);

WallFluxResult solveWallFlux(const WallFluxInput& inp);

}  // namespace cryo::plate
