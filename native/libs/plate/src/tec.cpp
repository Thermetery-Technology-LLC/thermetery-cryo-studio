// ============================================================================================
// tec.cpp — E7γ TEC stage. 1:1 transliteration of src/engine/plate/tec/{model,couple,fold,
// warnings}.ts. Same arithmetic expressions as the web source (FP parity).
// ============================================================================================
#include "tec.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace cryo::plate {

namespace cc = cryo::conduction;

namespace {

// JS Number.prototype.toFixed (byte-copied from bath.cpp — messages aren't gated, but kept
// verbatim for the mirror discipline).
std::string toFixed(double v, int digits) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
  char wide[512];
  std::snprintf(wide, sizeof(wide), "%.*f", digits + 20, std::fabs(v));
  const std::string w = wide;
  const std::size_t dot = w.find('.');
  bool tie = dot != std::string::npos && dot + static_cast<std::size_t>(digits) + 1 < w.size() &&
             w[dot + digits + 1] == '5';
  for (std::size_t i = dot + digits + 2; tie && i < w.size(); ++i) tie = w[i] == '0';
  if (!tie) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", digits, v);
    return std::string(buf);
  }
  std::string s = digits > 0 ? w.substr(0, dot + 1 + digits) : w.substr(0, dot);
  int i = static_cast<int>(s.size()) - 1;
  for (; i >= 0; --i) {
    if (s[i] == '.') continue;
    if (s[i] != '9') {
      s[i] += 1;
      break;
    }
    s[i] = '0';
  }
  if (i < 0) s.insert(s.begin(), '1');
  return (v < 0 ? "-" : "") + s;
}

std::string tag(const std::optional<std::string>& label) { return label.value_or("unnamed"); }

double meanCellTemp(const std::vector<double>& T, const std::vector<int64_t>& cells) {
  double sum = 0;
  int64_t n = 0;
  for (int64_t c : cells) {
    const double v = T[static_cast<std::size_t>(c)];
    if (std::isfinite(v)) {
      sum += v;
      n++;
    }
  }
  return n > 0 ? sum / static_cast<double>(n) : std::numeric_limits<double>::quiet_NaN();
}

std::vector<cc::NeumannSource> spread(const std::vector<int64_t>& cells, double total) {
  const double perCell = total / static_cast<double>(cells.size());
  std::vector<cc::NeumannSource> out;
  out.reserve(cells.size());
  for (int64_t cell : cells) out.push_back({cell, perCell});
  return out;
}

double sumNeumann(const std::vector<cc::NeumannSource>& neumann) {
  double total = 0;
  for (const auto& s : neumann) total += s.Q;
  return total;
}

}  // namespace

// --------------------------------------------------------------------------------------------
// model.ts
// --------------------------------------------------------------------------------------------

TecModule deriveTecModule(const cryo::TecStageSpec& spec) {
  const double N = spec.modules.has_value() && *spec.modules > 0 ? *spec.modules : 1;
  const double Th = spec.thRef;
  const double dtMax = spec.dtMax;
  const double Imax = spec.iMax;
  const double Vmax = spec.vMax;
  const double alpha1 = Vmax / Th;
  const double R1 = ((Th - dtMax) * Vmax) / (Th * Imax);
  const double K1 = ((Th - dtMax) * Vmax * Imax) / (2 * Th * dtMax);
  const double qMaxImplied = alpha1 * Imax * Th - 0.5 * Imax * Imax * R1;
  TecModule m;
  m.alpha = N * alpha1;
  m.R = N * R1;
  m.K = N * K1;
  m.modules = N;
  m.dtMax = dtMax;
  m.iMax = Imax;
  m.qMaxDatasheet = spec.qMax;
  m.qMaxImplied = qMaxImplied;
  return m;
}

bool tecSpecUsable(const cryo::TecStageSpec& spec) {
  auto finite = [](double x) { return std::isfinite(x); };
  if (!(finite(spec.qMax) && finite(spec.dtMax) && finite(spec.iMax) && finite(spec.vMax) &&
        finite(spec.thRef) && finite(spec.current)))
    return false;
  if (!(spec.qMax > 0) || !(spec.dtMax > 0) || !(spec.iMax > 0) || !(spec.vMax > 0)) return false;
  if (!(spec.thRef > spec.dtMax)) return false;
  if (!(spec.current >= 0)) return false;
  if (spec.modules.has_value() && !(*spec.modules > 0)) return false;
  return true;
}

bool tecDatasheetInconsistent(const TecModule& m) {
  const double denom = std::max(std::abs(m.qMaxDatasheet), 1e-9);
  return std::abs(m.qMaxImplied - m.qMaxDatasheet) / denom > TEC_QMAX_REL_TOL;
}

TecColdSide tecColdSide(const TecModule& m, double current, double Qdie, double Th) {
  const double I = current;
  const double aI = m.alpha * I;
  TecColdSide c;
  c.Tc = (Qdie + 0.5 * I * I * m.R + m.K * Th) / (aI + m.K);
  c.Qc = Qdie;
  c.Qh = Qdie + aI * (Th - c.Tc) + I * I * m.R;
  c.powerElec = c.Qh - c.Qc;
  c.V = m.alpha * (Th - c.Tc) + I * m.R;
  if (c.powerElec > 0) c.COP = c.Qc / c.powerElec;
  return c;
}

TecCoeff tecCoefficients(const TecModule& m, double current, double Qdie) {
  const double I = current;
  const double aI = m.alpha * I;
  TecCoeff c;
  c.C = (aI * aI) / (aI + m.K);
  c.d = Qdie + I * I * m.R - (aI * (Qdie + 0.5 * I * I * m.R)) / (aI + m.K);
  return c;
}

DirectSolveResult directSolveBaseTemps(const std::vector<std::vector<double>>& A,
                                       const std::vector<double>& b, const std::vector<double>& C,
                                       const std::vector<double>& d) {
  const std::size_t n = b.size();
  DirectSolveResult res;
  if (n == 1) {
    const double ac = A[0][0] * C[0];
    if (1 - ac <= 0) {
      res.runaway = true;
      res.feedbackGain = ac;
      return res;
    }
    res.Th = {(A[0][0] * d[0] + b[0]) / (1 - ac)};
    res.feedbackGain = ac;
    return res;
  }
  std::vector<std::vector<double>> M(n, std::vector<double>(n));
  std::vector<double> rhs(n);
  for (std::size_t r = 0; r < n; ++r) {
    for (std::size_t s = 0; s < n; ++s) M[r][s] = (r == s ? 1.0 : 0.0) - A[r][s] * C[s];
    double adSum = 0;
    for (std::size_t s = 0; s < n; ++s) adSum += A[r][s] * d[s];
    rhs[r] = adSum + b[r];
  }
  // Forward elimination: the failing pivot is the spectral-radius-relevant quantity (pivot <= 0 <=>
  // rho(A*diagC) >= 1) — reported by the matrix runaway message, NOT a max diagonal gain (F2).
  res.feedbackGain = std::numeric_limits<double>::quiet_NaN();
  for (std::size_t p = 0; p < n; ++p) {
    const double pivot = M[p][p];
    if (pivot <= 0) {
      res.runaway = true;
      res.runawayPivot = pivot;
      res.runawayIndex = p;
      return res;
    }
    for (std::size_t r = p + 1; r < n; ++r) {
      const double factor = M[r][p] / pivot;
      for (std::size_t s = p; s < n; ++s) M[r][s] -= factor * M[p][s];
      rhs[r] -= factor * rhs[p];
    }
  }
  std::vector<double> Th(n);
  for (std::size_t ri = 0; ri < n; ++ri) {
    const std::size_t r = n - 1 - ri;
    double acc = rhs[r];
    for (std::size_t s = r + 1; s < n; ++s) acc -= M[r][s] * Th[s];
    Th[r] = acc / M[r][r];
  }
  res.Th = std::move(Th);
  return res;
}

TecModule moduleFor(const cryo::HeatSourceRect& rect) { return deriveTecModule(*rect.tec); }

// --------------------------------------------------------------------------------------------
// warnings.ts
// --------------------------------------------------------------------------------------------

cryo::SimWarning tecOvercurrent(const std::optional<std::string>& label, double current, double iMax) {
  return {"TEC_OVERCURRENT", WarningSeverity::Warning,
          "TEC \"" + tag(label) + "\": drive current " + toFixed(current, 2) +
              " A exceeds the datasheet Imax " + toFixed(iMax, 2) + " A — the module is over-driven."};
}
cryo::SimWarning tecDeltaTExceeded(const std::optional<std::string>& label, double deltaT, double dtMax, bool exceeded) {
  return {"TEC_DELTA_T_EXCEEDED", exceeded ? WarningSeverity::Critical : WarningSeverity::Warning,
          "TEC \"" + tag(label) + "\": hot-to-cold lift " + toFixed(deltaT, 2) + " K " +
              (exceeded ? "meets or exceeds" : "is near") + " the datasheet ΔTmax " +
              toFixed(dtMax, 2) + " K — net cooling collapses at ΔTmax."};
}
cryo::SimWarning tecNoCooling(const std::optional<std::string>& label, double lift) {
  return {"TEC_NO_COOLING", WarningSeverity::Warning,
          "TEC \"" + tag(label) + "\": no net cooling — the hot-to-cold lift " + toFixed(lift, 2) +
              " K ≤ 0, so the die sits at or above the plate base at this current."};
}
cryo::SimWarning tecThermalRunaway(const std::optional<std::string>& label, double ac) {
  return {"TEC_THERMAL_RUNAWAY", WarningSeverity::Critical,
          "TEC \"" + tag(label) + "\": thermal runaway — the plate/TEC feedback gain A·C " +
              toFixed(ac, 3) +
              " ≥ 1, so no steady state exists (raise plate cooling, lower current, or reduce "
              "modules)."};
}
cryo::SimWarning tecThermalRunawayMatrix(const std::optional<std::string>& label, double pivot, std::size_t index) {
  return {"TEC_THERMAL_RUNAWAY", WarningSeverity::Critical,
          "TEC \"" + tag(label) +
              "\": thermal runaway — the composed plate/TEC feedback is unstable (Gaussian pivot " +
              toFixed(pivot, 3) + " ≤ 0 at rect " + std::to_string(index) +
              ", so ρ(A·diag C) ≥ 1), no steady state exists (raise plate cooling, lower current, "
              "or reduce modules)."};
}
cryo::SimWarning tecDatasheetInconsistentWarn(const std::optional<std::string>& label, double qMaxDatasheet, double qMaxImplied) {
  return {"TEC_DATASHEET_INCONSISTENT", WarningSeverity::Info,
          "TEC \"" + tag(label) + "\": datasheet qMax " + toFixed(qMaxDatasheet, 2) +
              " W disagrees with the " + toFixed(qMaxImplied, 2) +
              " W implied by ΔTmax/Imax/Vmax — check the maxima."};
}
cryo::SimWarning tecDatasheetUnusable(const std::optional<std::string>& label) {
  return {"TEC_DATASHEET_INCONSISTENT", WarningSeverity::Info,
          "TEC \"" + tag(label) +
              "\": datasheet maxima are unusable (need positive Qmax/ΔTmax/Imax/Vmax and thRef > "
              "ΔTmax) — applied as a plain load."};
}
cryo::SimWarning tecNotConverged(const std::optional<std::string>& label) {
  return {"TEC_NOT_CONVERGED", WarningSeverity::Warning,
          "TEC \"" + tag(label) +
              "\": the base-mode outer loop did not converge with the TEC load folded in — the "
              "result is the best iterate."};
}
cryo::SimWarning tecUnsupportedMode(const std::optional<std::string>& label, const std::string& mode) {
  return {"TEC_UNSUPPORTED_MODE", WarningSeverity::Critical,
          "TEC \"" + tag(label) + "\": thermoelectric staging is not supported on the " + mode +
              " cooling mode — the stage was ignored and the rect applied as a plain die load, so "
              "the reported die temperature is NOT TEC-aware (no active cooling, no electrical "
              "load)."};
}

// --------------------------------------------------------------------------------------------
// couple.ts — runTecE0
// --------------------------------------------------------------------------------------------

cryo::ResultProvenance tecProvenance(const cc::ConductionSolution& sol, std::optional<int64_t> maxIterations) {
  cryo::ResultProvenance p;
  p.backend = cryo::Backend::Native;
  p.precisionF64 = true;
  p.deterministicByte = true;
  p.engineVersion = cryo::E7_TEC_ENGINE_VERSION;
  p.audits = {{cryo::AuditLevel::Cg, static_cast<int>(sol.iterations),
               static_cast<int>(maxIterations.value_or(5000)),
               std::isfinite(sol.residual) ? sol.residual : 0.0, sol.ok}};
  return p;
}

namespace {

/// One conduction solve of the TEC probe/assembly sequence. The mask and the warm start arrive
/// ALREADY FROZEN and are shared across every call: within one runTecE0 the mask never changes,
/// and every solve after the baseline warm-starts from the SAME baseline field, so both are
/// frozen once by the caller. Sharing the mask is what lets the backend's AssemblyCache match
/// the topology by pointer identity instead of content-scanning it on each of the n+2 solves.
/// A null `initialT` is the absent warm start (the baseline solve's cold start).
cc::ConductionSolution solveWith(const TecE0Args& args,
                                 const std::shared_ptr<const std::vector<std::uint8_t>>& solid,
                                 const std::vector<cc::NeumannSource>& neumann,
                                 const std::shared_ptr<const std::vector<double>>& initialT) {
  cc::ConductionProblem problem;
  problem.nx = args.grid.nx;
  problem.ny = args.grid.ny;
  problem.nz = args.grid.nz;
  problem.dx = args.grid.dx;
  problem.solid = solid;
  problem.k = args.k;
  problem.robin = args.robin;
  problem.neumann = neumann;
  problem.tolerance = args.tolerance.value_or(1e-6);
  problem.maxIterations = args.maxIterations.value_or(5000);
  problem.initialT = initialT;  // null ⇒ absent, exactly as an empty buffer was
  return args.backend->solve(problem, args.threadCount);
}

}  // namespace

TecOutcome runTecE0(const TecE0Args& args) {
  const std::size_t n = args.tecTracks.size();
  TecOutcome out;

  for (const TecTrack& t : args.tecTracks) {
    if (tecDatasheetInconsistent(t.mod))
      out.warnings.push_back(tecDatasheetInconsistentWarn(t.rect->label, t.mod.qMaxDatasheet, t.mod.qMaxImplied));
  }

  // Extract A (K/W) and baseline base temps b (K). F1 (γ-review math): A is a DIFFERENCE OF TWO
  // SOLVES (non-TEC baseline vs baseline + one unit probe) so it is exact for any Robin set —
  // subtracting Tcoolant was correct only when the zero-load field is uniformly Tcoolant, which an
  // ambient/heat-loss Robin face (Tambient != Tcoolant) breaks. Byte-identical where nonTecNeumann
  // is empty and T0 = Tcoolant (mirror of tec/couple.ts).
  // Frozen once for the whole TEC sequence (mask: every solve; warm start: every solve AFTER
  // the baseline, all of which start from the SAME baseline field — a pure copy of an
  // unchanging buffer, so sharing it is byte-identical and retires n+1 full-field copies).
  const auto solidShared = cc::freezeMask(std::vector<std::uint8_t>(args.grid.solid));
  const cc::ConductionSolution baseSol = solveWith(args, solidShared, args.nonTecNeumann, nullptr);
  const auto baseWarm = cc::freezeField(std::vector<double>(baseSol.T));
  std::vector<double> b(n);
  for (std::size_t r = 0; r < n; ++r) b[r] = meanCellTemp(baseSol.T, args.tecTracks[r].cells);
  std::vector<std::vector<double>> A(n, std::vector<double>(n, 0.0));
  for (std::size_t c = 0; c < n; ++c) {
    std::vector<cc::NeumannSource> probe = args.nonTecNeumann;
    const auto ps = spread(args.tecTracks[c].cells, TEC_PROBE_W);
    probe.insert(probe.end(), ps.begin(), ps.end());
    const cc::ConductionSolution probeSol = solveWith(args, solidShared, probe, baseWarm);
    for (std::size_t r = 0; r < n; ++r)
      A[r][c] = (meanCellTemp(probeSol.T, args.tecTracks[r].cells) - b[r]) / TEC_PROBE_W;
  }

  std::vector<double> C(n), d(n);
  for (std::size_t r = 0; r < n; ++r) {
    const TecCoeff co = tecCoefficients(args.tecTracks[r].mod, args.tecTracks[r].rect->tec->current,
                                        args.tecTracks[r].Qdie);
    C[r] = co.C;
    d[r] = co.d;
  }
  const DirectSolveResult direct = directSolveBaseTemps(A, b, C, d);

  if (direct.runaway) {
    // F2: scalar (n = 1) reports A·C; the matrix case reports the failing Gaussian pivot + rect
    // index (a max-diagonal gain would misreport "< 1 ≥ 1"), naming the rect where it tripped.
    if (direct.runawayPivot.has_value() && direct.runawayIndex.has_value()) {
      out.warnings.push_back(tecThermalRunawayMatrix(args.tecTracks[*direct.runawayIndex].rect->label,
                                                     *direct.runawayPivot, *direct.runawayIndex));
    } else {
      out.warnings.push_back(tecThermalRunaway(args.tecTracks[0].rect->label, direct.feedbackGain));
    }
    std::vector<cc::NeumannSource> degraded = args.nonTecNeumann;
    for (const TecTrack& t : args.tecTracks) {
      const auto s = spread(t.cells, t.Qdie);
      degraded.insert(degraded.end(), s.begin(), s.end());
    }
    out.sol = solveWith(args, solidShared, degraded, baseWarm);
    out.robin = args.robin;
    out.hasStages = false;
    out.appliedPower = sumNeumann(degraded);
    out.provenance = tecProvenance(out.sol, args.maxIterations);
    out.runaway = true;
    return out;
  }

  std::vector<cc::NeumannSource> finalNeumann = args.nonTecNeumann;
  for (std::size_t r = 0; r < n; ++r) {
    const TecTrack& t = args.tecTracks[r];
    const cryo::TecStageSpec& spec = *t.rect->tec;
    const TecColdSide cold = tecColdSide(t.mod, spec.current, t.Qdie, direct.Th[r]);
    out.coldByRect[t.rect] = cold.Tc;
    const auto s = spread(t.cells, cold.Qh);
    finalNeumann.insert(finalNeumann.end(), s.begin(), s.end());

    if (spec.current > spec.iMax) out.warnings.push_back(tecOvercurrent(t.rect->label, spec.current, spec.iMax));
    const double lift = direct.Th[r] - cold.Tc;
    if (lift <= 0) {
      out.warnings.push_back(tecNoCooling(t.rect->label, lift));
    } else if (lift >= t.mod.dtMax) {
      out.warnings.push_back(tecDeltaTExceeded(t.rect->label, lift, t.mod.dtMax, true));
    } else if (lift >= TEC_DELTA_T_WARN_FRACTION * t.mod.dtMax) {
      out.warnings.push_back(tecDeltaTExceeded(t.rect->label, lift, t.mod.dtMax, false));
    }

    cryo::TecStageResult stage;
    stage.label = t.rect->label;
    stage.current = spec.current;
    stage.alpha = t.mod.alpha;
    stage.R = t.mod.R;
    stage.K = t.mod.K;
    stage.Tc = cold.Tc;
    stage.Th = direct.Th[r];
    stage.Qc = cold.Qc;
    stage.Qh = cold.Qh;
    stage.powerElec = cold.powerElec;
    stage.COP = cold.COP;  // finite-guarded (nullopt when P_elec ≤ 0)
    out.stages.push_back(std::move(stage));
  }

  out.sol = solveWith(args, solidShared, finalNeumann, baseWarm);
  out.robin = args.robin;
  out.hasStages = true;
  out.appliedPower = sumNeumann(finalNeumann);
  out.provenance = tecProvenance(out.sol, args.maxIterations);
  out.runaway = false;
  return out;
}

// --------------------------------------------------------------------------------------------
// fold.ts — TecFold
// --------------------------------------------------------------------------------------------

TecFold::TecFold(std::vector<TecTrack> tracks, std::vector<cc::NeumannSource> nonTecNeumann, double omega)
    : tracks_(std::move(tracks)), nonTec_(std::move(nonTecNeumann)), omega_(omega) {
  qh_.reserve(tracks_.size());
  for (const TecTrack& t : tracks_) qh_.push_back(t.Qdie);
  for (const auto& s : nonTec_) nonTecTotal_ += s.Q;
}

std::vector<cryo::SimWarning> TecFold::notConvergedWarnings() const {
  std::vector<cryo::SimWarning> ws;
  ws.reserve(tracks_.size());
  for (const TecTrack& t : tracks_) ws.push_back(tecNotConverged(t.rect->label));
  return ws;
}

std::vector<cc::NeumannSource> TecFold::neumannFor(const std::vector<double>* T) {
  if (T != nullptr) {
    for (std::size_t i = 0; i < tracks_.size(); ++i) {
      const TecTrack& t = tracks_[i];
      const double Th = meanCellTemp(*T, t.cells);
      const double target = tecColdSide(t.mod, t.rect->tec->current, t.Qdie, Th).Qh;
      if (std::isfinite(target)) qh_[i] = qh_[i] + omega_ * (target - qh_[i]);
    }
  }
  std::vector<cc::NeumannSource> neumann = nonTec_;
  for (std::size_t i = 0; i < tracks_.size(); ++i) {
    const auto s = spread(tracks_[i].cells, qh_[i]);
    neumann.insert(neumann.end(), s.begin(), s.end());
  }
  return neumann;
}

bool TecFold::matchesDepositedHeat(const std::vector<double>& T, const std::vector<double>& watts) const {
  if (watts.size() != tracks_.size()) return false;
  for (std::size_t i = 0; i < tracks_.size(); ++i) {
    const TecTrack& t = tracks_[i];
    for (const int64_t cell : t.cells)
      if (!std::isfinite(T[static_cast<std::size_t>(cell)])) return false;
    const double Th = meanCellTemp(T, t.cells);
    const auto cold = tecColdSide(t.mod, t.rect->tec->current, t.Qdie, Th);
    // A field and its own heat source must agree per stage. The absolute 0.1 mW
    // floor also gives a well-defined test at zero current and zero payload.
    const double toleranceW = 1e-4 + 1e-5 * std::abs(watts[i]);
    if (!(Th > 0 && cold.Tc > 0 && std::isfinite(cold.Tc) && std::isfinite(cold.Qh) &&
          std::isfinite(watts[i]) && std::abs(cold.Qh - watts[i]) <= toleranceW))
      return false;
  }
  return true;
}

double TecFold::appliedPower(const std::vector<double>& watts) const {
  double total = nonTecTotal_;
  for (const double q : watts) total += q;
  return total;
}

TecFold::FinalizeResult TecFold::finalize(const std::vector<double>& T) const {
  FinalizeResult fr;
  fr.appliedPower = nonTecTotal_;
  for (const TecTrack& t : tracks_) {
    const cryo::TecStageSpec& spec = *t.rect->tec;
    const double Th = meanCellTemp(T, t.cells);
    const TecColdSide cold = tecColdSide(t.mod, spec.current, t.Qdie, Th);
    fr.coldByRect[t.rect] = cold.Tc;
    if (tecDatasheetInconsistent(t.mod))
      fr.warnings.push_back(tecDatasheetInconsistentWarn(t.rect->label, t.mod.qMaxDatasheet, t.mod.qMaxImplied));
    if (spec.current > spec.iMax) fr.warnings.push_back(tecOvercurrent(t.rect->label, spec.current, spec.iMax));
    const double lift = Th - cold.Tc;
    if (lift <= 0)
      fr.warnings.push_back(tecNoCooling(t.rect->label, lift));
    else if (lift >= t.mod.dtMax)
      fr.warnings.push_back(tecDeltaTExceeded(t.rect->label, lift, t.mod.dtMax, true));
    else if (lift >= TEC_DELTA_T_WARN_FRACTION * t.mod.dtMax)
      fr.warnings.push_back(tecDeltaTExceeded(t.rect->label, lift, t.mod.dtMax, false));

    cryo::TecStageResult stage;
    stage.label = t.rect->label;
    stage.current = spec.current;
    stage.alpha = t.mod.alpha;
    stage.R = t.mod.R;
    stage.K = t.mod.K;
    stage.Tc = cold.Tc;
    stage.Th = Th;
    stage.Qc = cold.Qc;
    stage.Qh = cold.Qh;
    stage.powerElec = cold.powerElec;
    stage.COP = cold.COP;
    fr.stages.push_back(std::move(stage));
    fr.appliedPower += cold.Qh;
  }
  return fr;
}

}  // namespace cryo::plate
