// ============================================================================================
// projection.hpp - the incremental pseudo-time projection of plan 2.6 and the steadiness rules of
// 2.10, as ruled by the lead (item 17, option b: the stall flag is recorded and never stops the
// run; the run stops on convergence, on the plateau rule or at the cap; the status is classified
// after the run).
//
// One pseudo-step n -> n+1: assemble and solve the three momentum systems with p^n (warm
// BiCGStab), extrapolate the outflow faces (zero gradient), the Poisson for phi with
// Q_P = -(1/dtau) sum_f m*_f (warm), correct the fluxes, p^{n+1} = p^n + phi. Row n of the
// history is the state after step n; row 0 is the step-0 field.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "convection.hpp"
#include "geometry.hpp"
#include "mac.hpp"
#include "momentum.hpp"
#include "poisson.hpp"

namespace e19a {

// ---- the steadiness monitor (2.10; V6 feeds it synthetic sequences) --------------------------------
struct MonitorControls {
  int window = 50;           ///< --stall-window
  double stallFactor = 0.5;  ///< --stall-factor
  double momTol = 1e-8;      ///< rMom(n) <= momTol rMom(0)
  double contTol = 1e-10;    ///< rCont <= contTol
  int maxSteps = 3000;       ///< the cap
  bool noStop = false;       ///< time-accurate probe: no convergence or plateau stop
  double probeGuard = 0.0;   ///< |delta probe| must exceed this to count (10^-8 U_b)
};

enum class MonitorDecision { Continue, Converged, Plateau, Cap };

class SteadinessMonitor {
 public:
  explicit SteadinessMonitor(const MonitorControls& c) : c_(c) {}
  /// Row n (0 = the step-0 field, then 1, 2, ... in order). Returns what the run does next.
  MonitorDecision push(int n, double rMom, double rCont, const std::array<double, 3>& probes);
  /// True when the window test fired at the row just pushed (the history's stallFlag column).
  bool flagNow() const { return flagNow_; }
  int firstStallStep() const { return firstStall_; }
  /// m_k / m_{k-1} of the last complete window pair, -1 when fewer than two windows completed.
  double lastRatio() const { return lastRatio_; }
  /// The final status after a stop: converged, oscillating, stalled or cap.
  std::string classify(MonitorDecision stop) const;
  /// Number of sign changes of successive significant probe differences over the last window,
  /// per probe (for the report).
  std::array<int, 3> lastWindowSignChanges() const;
  /// Per probe, max - min over the rows of one window of W rows counted from the end (back = 0:
  /// the last W rows, back = 1: the W rows before them); row 0 (the step-0 field) is never used.
  /// -1 when the rows do not exist.
  std::array<double, 3> probeSwing(int back) const;

 private:
  MonitorControls c_;
  double rMom0_{0};
  double winMin_{0};
  std::vector<double> mins_;  ///< m_k of completed windows
  std::vector<std::array<double, 3>> probes_;
  bool flagNow_{false};
  int firstStall_{-1};
  double lastRatio_{-1};
};

// ---- the pseudo-time step rule (2.10) ------------------------------------------------------------
/// cfl: dtau = C dx / U_b with U_b = mdot_b / (rho A_c), A_c = (4 mm)^2;
/// visc: dtau = c rho D_h^2 / mu with D_h = 4 mm.
double dtauFromRule(bool viscRule, double c, double mdotBore, const Props& props, double dx);
constexpr double kChannelArea = 16e-6;  ///< A_c = (4 mm)^2
constexpr double kChannelDh = 4e-3;     ///< D_h of the 4 mm bores
constexpr double kChannelPerimeter = 16e-3;

// ---- the run -----------------------------------------------------------------------------------------
struct FlowControls {
  Scheme scheme = Scheme::VanLeer;
  bool viscRule = false;
  double dtauC = 0;
  int maxSteps = 3000;
  int stallWindow = 50;
  double stallFactor = 0.5;
  double momTol = 1e-8;
  double contTol = 1e-10;
  double poissonTol = 1e-10;
  int coldProbeEvery = 100;
  double bicgTol = 1e-10;
  int bicgMax = 5000;
  bool noStop = false;      ///< time-accurate probe: no convergence or plateau stop (B14)
  double dtauFixedS = 0;    ///< > 0 overrides the rule (time-accurate probe, B14)
  const Flow* restart = nullptr;
  double perturbA = 0;
};

struct AxisKrylov {
  int64_t total{0};
  int64_t max{0};
};

/// Everything result.json of a flow run needs from the loop (6.2).
struct FlowRun {
  Flow flow;
  std::string status;   ///< converged, stalled, oscillating, cap (or nonfinite)
  int steps{0};
  int firstStallStep{-1};
  std::array<int, 3> stepsToNorm{{-1, -1, -1}};  ///< first step with rMom / (mdot U_b) below 1e-6, 1e-8, 1e-10
  double dtau{0};
  double alphaU{0};                             ///< SIMPLEC relaxation, zero for projection
  double mdotTotal{0}, mdotBore{0}, Ub{0};
  std::vector<double> uIn;                      ///< per bore
  double rMom0{0}, rMomFinal{0}, rMomNormFinal{0}, rContFinal{0};
  double bNormFinal{0};                         ///< |b| of the last step's three momentum systems
  double momFloorMargin{0};                     ///< 1e-8 rMom(0) / (bicgTol |b|_final)
  std::vector<double> massImbalanceRel;         ///< per bore, final |in - out| / mdot_b
  double telescopeMaxRel{0};                    ///< max over steps and bores of the V8 identity, / mdot_b
  // Poisson
  int64_t coldStep0{0};
  std::vector<std::pair<int, int64_t>> coldProbes;
  int64_t warmTotal{0}, warmMax{0};
  double warmMean{0}, warmOverCold{0};
  int64_t poissonTotal{0};
  int poissonFailures{0};
  // BiCGStab
  std::array<AxisKrylov, 3> bicg{};
  int64_t breakdownRestarts{0}, residualRestarts{0};
  int breakdowns{0}, stagnated{0}, maxReached{0}, nonFinite{0};
  // V8
  MatrixViolations mMatrix;
  int64_t outletBackflowFaces{0};
  double rContStepMax{0};                       ///< max over steps n >= 1 of rCont (0 when no step ran)
  std::array<double, 3> probesFinal{};
  bool growthMeasured = false;
  double growthRate = 0, period = 0, detectionThreshold = 0;
  double stallLastRatio{-1};
  /// Swing (max - min) of each probe over the last complete window and over the window before
  /// it (-1 when that window does not exist): tells a shrinking overshoot from a sustained
  /// oscillation in a run classified "oscillating" (recorded, not a rule).
  std::array<double, 3> probeSwingLast{{-1, -1, -1}}, probeSwingPrev{{-1, -1, -1}};
};

/// Test hook of the one-step projection identity check (check `proj`); null in every production
/// path. runProjection copies, for each of its first `steps` pseudo-steps n, the field before the
/// step (m^n, p^n), the predictor after the outflow extrapolation (m*, with p^n), and the field
/// after the correction (m^{n+1}, p^{n+1}).
struct ProjectionStepRecord {
  int n{0};
  Flow before, star, after;
};
struct ProjectionTestHook {
  int steps{0};
  std::vector<ProjectionStepRecord> rec;
};

/// The three probe faces of 6.2 (the nearest x-face to each point; ties to the lower face index).
std::array<int32_t, 3> probeFaces(const Geometry& g, const Mac& mac);

/// The history columns of 6.2.
const std::vector<std::string>& historyHeader(bool restart = false);

/// Step 0 then pseudo-steps until a stop (2.10). history may be null (no file). hook: test only.
FlowRun runProjection(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, double mdotTotal,
                      const FlowControls& c, PoissonWrapper& pw, TsvWriter* history,
                      ProjectionTestHook* hook = nullptr);

// ---- pressure outputs (2.6: shifted per bore at output) ----------------------------------------------
/// Area mean per bore of the extrapolated face pressure p_P + (p_P - p_P')/2 on the inflow
/// (which = 0) or outflow (which = 1) faces, P' the next fluid cell inward.
std::vector<double> portFacePressure(Pool& pool, const Geometry& g, const std::vector<double>& p, int which);
/// p shifted per bore so that the outflow-face mean is zero.
std::vector<double> shiftedPressure(Pool& pool, const Geometry& g, const std::vector<double>& p);
/// Per bore: inflow-face mean minus outflow-face mean (D-E19-10's core drop).
std::vector<double> dpCore(Pool& pool, const Geometry& g, const std::vector<double>& p);

// ---- the files of a flow run (6.2) ------------------------------------------------------------------
struct FlowOutputs {
  std::vector<double> dpCorePa;           ///< per bore
  std::vector<double> passMidPressurePa;  ///< the shifted section mean at x = 40 mm per pass (per bore on par/bore)
  double recirculationFaceFraction{0};    ///< x-faces in 9 < x < 71 mm whose flux opposes the pass direction
  int64_t recirculationFaces{0}, straightFaces{0};
};
FlowOutputs flowOutputs(Pool& pool, const Geometry& g, const Mac& mac, const Flow& flow);

/// result.json of a flow run (schema e19-alpha-flow-2, keys in the order of 6.2, then an
/// "extra" object with the spike's additional numbers).
std::string flowResultJson(const Geometry& g, const Mac& mac, const Props& props, const FlowControls& c,
                           const FlowRun& r, const FlowOutputs& o);

/// admission.json (not compared): the gate temperature and Reynolds number at 100 and 200 W with
/// the Vogel fit of plan 2.1 (a libm pow).
std::string admissionJson(const Geometry& g, const Props& props, double mdotTotal);

}  // namespace e19a
