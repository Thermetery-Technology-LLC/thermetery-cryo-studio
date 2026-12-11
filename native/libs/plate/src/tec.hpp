// ============================================================================================
// tec.hpp — E7γ TEC (Peltier) stage. 1:1 transliteration of src/engine/plate/tec/{model,couple,
// fold,warnings}.ts (D-E7-11..21). Same arithmetic expressions as the web source (FP parity).
//
// Ideal single-stage model (Thomson neglected; Joule splits ½/½ hot/cold):
//   Qc = α·I·Tc − ½·I²·R − K·(Th − Tc)     Qh = α·I·Th + ½·I²·R − K·(Th − Tc) = Qc + P_elec
//   V  = α·(Th − Tc) + I·R                  P_elec = V·I = Qh − Qc
// The die dissipates Q_die at the cold face; steady state fixes Qc = Q_die and solves for Tc.
//
// Composition: the LINEAR E0 path is a DIRECT affine solve (runTecE0) — extract the exact
// rect-to-rect response A by linearized probe solves, solve (I − A·diag(C))·Th = A·d + b, and do
// a final solve at the resolved Qh. A non-positive Gaussian pivot is the PHYSICAL thermal-runaway
// signature (1 − A·C ≤ 0 scalar; ρ(A·diag C) ≥ 1 general) → TEC_THERMAL_RUNAWAY, not
// TEC_NOT_CONVERGED (D-E7-20). A nonlinear base (bath) folds the same TEC algebra into its existing
// outer Picard (TecFold) — one loop.
//
// Warning MESSAGES are byte-copied from tec/warnings.ts (parity compares CODE multisets only, but
// the text is kept verbatim); toFixed mirrors JS (copied from bath.cpp).
// ============================================================================================
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"      // ConductionSolution/RobinFace/NeumannSource/Backend
#include "cryo/plate/voxelize.hpp"  // VoxelGrid
#include "cryo/types.hpp"           // TecStageSpec, TecStageResult, HeatSourceRect, SimWarning, ResultProvenance

namespace cryo::plate {

// --------------------------------------------------------------------------------------------
// model.ts — derivation + affine algebra
// --------------------------------------------------------------------------------------------

/// Derived ideal-module constants (scaled by the module count) + the datasheet cross-check.
struct TecModule {
  double alpha{0};          ///< V/K (scaled by modules)
  double R{0};              ///< Ω (scaled)
  double K{0};              ///< W/K (scaled)
  double modules{1};        ///< effective count used
  double dtMax{0};          ///< datasheet ΔTmax (per module), K
  double iMax{0};           ///< datasheet Imax, A
  double qMaxDatasheet{0};  ///< datasheet qMax (per module), W
  double qMaxImplied{0};    ///< ideal max cooling at ΔT=0 implied by the derived (α,R), W
};

/// Relative tolerance for the qMax datasheet cross-check (D-E7-12).
inline constexpr double TEC_QMAX_REL_TOL = 0.15;
/// Unit probe load (W) for the isolated A-column solves (the map is exactly linear).
inline constexpr double TEC_PROBE_W = 1;
/// Warn margin: TEC_DELTA_T_EXCEEDED (warning) once the lift reaches this fraction of ΔTmax.
inline constexpr double TEC_DELTA_T_WARN_FRACTION = 0.9;
/// Relaxation on the folded Qh lag (nonlinear base modes).
inline constexpr double TEC_FOLD_OMEGA = 0.5;

TecModule deriveTecModule(const cryo::TecStageSpec& spec);
bool tecSpecUsable(const cryo::TecStageSpec& spec);
bool tecDatasheetInconsistent(const TecModule& m);

/// Cold-side state at a known plate-base temperature Th and fixed die load Q_die (D-E7-13).
struct TecColdSide {
  double Tc{0};
  double Qc{0};
  double Qh{0};
  double powerElec{0};
  double V{0};
  std::optional<double> COP;  ///< undefined when P_elec ≤ 0 (D-E7-21)
};
TecColdSide tecColdSide(const TecModule& m, double current, double Qdie, double Th);

/// TEC-side affine coefficients of Qh in Th at fixed current (D-E7-20): Qh = C·Th + d.
struct TecCoeff {
  double C{0};
  double d{0};
};
TecCoeff tecCoefficients(const TecModule& m, double current, double Qdie);

/// The DIRECT affine base-temperature solve (D-E7-20). `runaway` ⇒ ρ(A·diagC) ≥ 1 (a non-positive
/// Gaussian pivot): no steady state. `Th` is empty on runaway.
struct DirectSolveResult {
  std::vector<double> Th;
  bool runaway{false};
  /// Scalar feedback gain A·C (n = 1 only); NaN for n ≥ 2 (the criterion is a non-positive pivot).
  double feedbackGain{0};
  /// Matrix-case runaway signal (n ≥ 2, F2): the non-positive Gaussian pivot and the rect index
  /// where it tripped. has_value() only on a matrix runaway (the message reports these).
  std::optional<double> runawayPivot;
  std::optional<std::size_t> runawayIndex;
};
DirectSolveResult directSolveBaseTemps(const std::vector<std::vector<double>>& A,
                                       const std::vector<double>& b, const std::vector<double>& C,
                                       const std::vector<double>& d);

// --------------------------------------------------------------------------------------------
// couple.ts / fold.ts — orchestration
// --------------------------------------------------------------------------------------------

/// One TEC-carrying load rect with its solid cells and derived module constants.
struct TecTrack {
  const cryo::HeatSourceRect* rect{nullptr};
  std::vector<int64_t> cells;
  double Qdie{0};  ///< = rect->power (the fixed cold load), W
  TecModule mod;
};

struct TecE0Args {
  VoxelGrid grid;
  double k{0};
  std::vector<cryo::conduction::RobinFace> robin;  ///< E0 uniform-h Robin set
  double Tcoolant{0};                              ///< fluid temp the zero-load field equilibrates to
  std::optional<double> tolerance;
  std::optional<int64_t> maxIterations;
  std::vector<cryo::conduction::NeumannSource> nonTecNeumann;  ///< NON-TEC rect loads only
  std::vector<TecTrack> tecTracks;
  cryo::conduction::ConductionBackend* backend{nullptr};
  int threadCount{0};
};

struct TecOutcome {
  cryo::conduction::ConductionSolution sol;
  std::vector<cryo::conduction::RobinFace> robin;
  /// present IFF a valid steady solve — false on thermal runaway (no valid stages).
  bool hasStages{false};
  std::vector<cryo::TecStageResult> stages;
  /// rect → solved cold-side Tc for the TEC-aware contactSources decoration (D-E7-13).
  std::map<const cryo::HeatSourceRect*, double> coldByRect;
  /// Σ non-TEC loads + Σ Qh — the power the plate actually rejects (energy balance / Rjc).
  double appliedPower{0};
  std::vector<cryo::SimWarning> warnings;
  cryo::ResultProvenance provenance;
  bool runaway{false};
};

/// The E0 direct TEC solve (D-E7-20).
TecOutcome runTecE0(const TecE0Args& args);

/// TEC provenance on an E0 base (D-E7-15/contracts#7): E0 stamps none, so TEC CREATES the block
/// with engineVersion = E7_TEC_ENGINE_VERSION (no tecEngineVersion).
cryo::ResultProvenance tecProvenance(const cryo::conduction::ConductionSolution& sol,
                                     std::optional<int64_t> maxIterations);

/// Derive a TecModule for a rect carrying `tec` (shared by the E0 and folded paths).
TecModule moduleFor(const cryo::HeatSourceRect& rect);

/// The folded-TEC helper for a nonlinear base mode (D-E7-13). Stateful: neumannFor(T) advances the
/// relaxed Qh from a field and returns the full Neumann set; neumannFor(nullptr) returns the current
/// state without advancing (bootstrap). Mirror of the web makeTecFold closure.
class TecFold {
 public:
  TecFold(std::vector<TecTrack> tracks, std::vector<cryo::conduction::NeumannSource> nonTecNeumann,
          double omega = TEC_FOLD_OMEGA);
  std::vector<cryo::conduction::NeumannSource> neumannFor(const std::vector<double>* T);
  const std::vector<double>& depositedWatts() const { return qh_; }
  bool matchesDepositedHeat(const std::vector<double>& T, const std::vector<double>& watts) const;
  double appliedPower(const std::vector<double>& watts) const;
  /// TEC_NOT_CONVERGED honesty warnings (one per folded rect), emitted by the base-mode solver when
  /// its outer loop CAPS with the TEC load folded in (D-E7-14; contracts MINOR 3). Mirror of
  /// tec/fold.ts notConvergedWarnings.
  std::vector<cryo::SimWarning> notConvergedWarnings() const;

  struct FinalizeResult {
    std::vector<cryo::TecStageResult> stages;
    std::map<const cryo::HeatSourceRect*, double> coldByRect;
    std::vector<cryo::SimWarning> warnings;
    double appliedPower{0};
  };
  FinalizeResult finalize(const std::vector<double>& T) const;

 private:
  std::vector<TecTrack> tracks_;
  std::vector<cryo::conduction::NeumannSource> nonTec_;
  double omega_;
  std::vector<double> qh_;
  double nonTecTotal_{0};
};

// --------------------------------------------------------------------------------------------
// warnings.ts — byte-pinned message factories (exposed for the parity message test)
// --------------------------------------------------------------------------------------------

cryo::SimWarning tecOvercurrent(const std::optional<std::string>& label, double current, double iMax);
cryo::SimWarning tecDeltaTExceeded(const std::optional<std::string>& label, double deltaT, double dtMax, bool exceeded);
cryo::SimWarning tecNoCooling(const std::optional<std::string>& label, double lift);
cryo::SimWarning tecThermalRunaway(const std::optional<std::string>& label, double ac);
cryo::SimWarning tecThermalRunawayMatrix(const std::optional<std::string>& label, double pivot, std::size_t index);
cryo::SimWarning tecDatasheetInconsistentWarn(const std::optional<std::string>& label, double qMaxDatasheet, double qMaxImplied);
cryo::SimWarning tecDatasheetUnusable(const std::optional<std::string>& label);
cryo::SimWarning tecNotConverged(const std::optional<std::string>& label);
cryo::SimWarning tecUnsupportedMode(const std::optional<std::string>& label, const std::string& mode);

}  // namespace cryo::plate
