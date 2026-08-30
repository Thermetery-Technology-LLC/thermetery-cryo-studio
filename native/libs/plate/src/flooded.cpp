// ============================================================================================
// flooded.cpp — E4/P2 flooded pool-boiling evaporator closure + the E4/P3 M2 level-from-charge
// quasi-static outer loop. 1:1 transliteration of
// src/engine/plate/flooded/{robin,index,warnings}.ts (see flooded.hpp).
//
// Per-face exact Cooper closure, given lagged wall temp w_i:
//   dT_i = max(w_i − Tsat, 0)
//   Cooper h(q) = K·q^0.67 with K = 55·pr^0.12·(−log10 pr)^−0.55·M^−0.5
//   (K reused from cooperPoolH at q = 1 — never re-derived), and q = h·dT solves EXACTLY:
//   q_i = (K·dT_i)^(1/0.33); h_i = q_i / dT_i when dT_i > 0, else h_i = 0 (subcooled face →
//   no Robin entry, see buildFloodedRobin).
//
// Scheme: damped Picard on the wall field, ω = 0.4 (Cooper-dominated h ∝ ΔT² makes the raw
// Picard gain ≈ −2; at ω = 0.4 that mode contracts at |1 − ω + ω·(−2)| = 0.2), with the
// couple.cpp growth safeguard (2 consecutive ‖f‖∞ increases → one 0.25·f step). Bootstrap
// (evaluation 1) uses a uniform flux guess qpp0 = max(0, appliedPower)/(nSubmerged·dx²).
// Non-convergence keeps the best-fNorm iterate + FLOODED_OUTER_NOT_CONVERGED; the accepted
// Robin set gets a final polish solve at 1e-6.
//
// Determinism: fixed safeguard rule, fixed evaluation cap, no time()/rand(); tolerance exits
// are data-deterministic (rulebook, ARCHITECTURE-v2 §8).
//
// Warning MESSAGES are byte-copied from the web flooded/warnings.ts (parity compares warning
// sets verbatim): toFixed/toExponential mirror JS Number.prototype formatting incl. the
// minimum-width exponent (results_view.cpp fmtResidual, [F] gate fix N5.3) and the
// NaN/Infinity spellings.
// ============================================================================================
#include "flooded.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>

#include "cryo/plate/channels/correlations.hpp"  // cooperPoolH, zuberCHF
#include "cryo/plate/channels/jetChf.hpp"        // E12 jet-impingement effective-CHF multiplier
#include "cryo/plate/channels/satTable.hpp"      // SatInterp / makeSatInterp / SatSample
#include "level.hpp"                             // E4/P3 M2 level-from-charge inverse

namespace cryo::plate {

namespace {

namespace cc = cryo::conduction;
using cryo::SimWarning;
using cryo::WarningSeverity;

/// Fixed Picard step on the wall field. Cooper-dominated pool boiling has h ∝ ΔT² ⇒ raw
/// Picard gain ≈ −2 on the global-superheat mode; ω = 0.4 contracts it at 0.2 (couple.cpp
/// uses ω = 1.0 only because its E/S lag makes the channel map self-contractive — the pool
/// closure has no such lag).
constexpr double PICARD_OMEGA = 0.4;
/// Extra-damped step after two consecutive residual growths.
constexpr double SAFEGUARD_OMEGA = 0.25;
/// Wall-field convergence: ‖G(w) − w‖∞ below this, K.
constexpr double W_TOL_K = 0.05;
/// Pool-duty convergence: relative change of the total submerged duty.
constexpr double Q_TOL_REL = 0.01;
constexpr double LADDER_TOL = 1e-5;
constexpr double FINAL_TOL = 1e-6;
/// v0.7.2 warm-start ADEQUACY bound. The quotient appliedPower / sum(h_i*A_face)
/// is the uniform superheat the seeded Robin set would need to carry the load.
/// Nucleate pool boiling stays in the tens-of-kelvin band; 100 K is deliberately
/// loose, while the marginal stale fields this catches imply 1e3--1e5 K.
/// This is a starting-guess guard, not a physics limit.
constexpr double WARMSTART_MAX_IMPLIED_SUPERHEAT_K = 100;
/// A healthy first Picard step moves at most tens of kelvin; the weak-Robin
/// failure jumps by 1e3--1e5 K and cannot recover inside the evaluation cap.
/// This second layer catches nonuniform fields whose total conductance happens
/// to pass the adequacy check.
constexpr double WARMSTART_DIVERGENCE_FNORM_K = 1e3;


/// E4/P3 M2: outer convergence tolerance on |level_{i+1} − level_i|.
constexpr double LEVEL_OUTER_TOL = 0.005;

/// Cooper (1984) fitted envelope: reduced pressure.
constexpr double COOPER_PR_LO = 0.001;
constexpr double COOPER_PR_HI = 0.9;
/// Cooper (1984) fitted envelope: molar mass, g/mol.
constexpr double COOPER_M_LO = 2;
constexpr double COOPER_M_HI = 200;

/// Zuber-CHF margin warning threshold (peak qpp / q_CHF).
constexpr double CHF_WARN_RATIO = 0.7;

constexpr double INF = std::numeric_limits<double>::infinity();

// FLOODED_WARNING_CODES (kept in exact sync with the factories below / warnings.ts).
constexpr const char* FLOOD_LEVEL_CLAMPED = "FLOOD_LEVEL_CLAMPED";
constexpr const char* FLOODED_NO_WETTED = "FLOODED_NO_WETTED";
constexpr const char* FLOODED_NO_SUBMERGED = "FLOODED_NO_SUBMERGED";
constexpr const char* FLOODED_OUTER_NOT_CONVERGED = "FLOODED_OUTER_NOT_CONVERGED";
constexpr const char* FLOODED_TABLE_MISSING = "FLOODED_TABLE_MISSING";
constexpr const char* FLOODED_SOURCE_MISSING = "FLOODED_SOURCE_MISSING";
constexpr const char* FLOODED_CHF_MARGIN = "FLOODED_CHF_MARGIN";
constexpr const char* COOPER_RANGE = "COOPER_RANGE";
constexpr const char* FLOODED_CHARGE_INSUFFICIENT = "FLOODED_CHARGE_INSUFFICIENT";
constexpr const char* FLOODED_OVERCHARGED = "FLOODED_OVERCHARGED";
constexpr const char* FLOODED_VOLUME_MISMATCH = "FLOODED_VOLUME_MISMATCH";
constexpr const char* FLOODED_LEVEL_NOT_CONVERGED = "FLOODED_LEVEL_NOT_CONVERGED";
constexpr const char* JET_CHF_DROPPED = "JET_CHF_DROPPED";
constexpr const char* JET_CHF_TRANSFER = "JET_CHF_TRANSFER";
constexpr const char* JET_CHF_CAPPED = "JET_CHF_CAPPED";
constexpr const char* JET_CHF_FLOORED = "JET_CHF_FLOORED";
constexpr const char* JET_CHF_OVERRIDE = "JET_CHF_OVERRIDE";

// JS Number.prototype.toFixed(digits): "NaN"/"Infinity" spellings. V8 rounds the EXACT
// decimal expansion of the double half-AWAY-FROM-ZERO on the magnitude; C's %.*f rounds
// half-to-even — divergent exactly on decimal ties (1.125 → JS "1.13", printf "1.12";
// verified against the repo Node and w64devkit gcc — Gate-P2 adversarial finding; a
// file-supplied dyadic floodLevel like 1.125 reaches FLOOD_LEVEL_CLAMPED verbatim). Detect
// a genuine tie by inspecting the exact expansion (digits+20 window: a cascade-false-tie
// would need the true value within 10^-(digits+20) of the tie, below half an ulp for every
// representable magnitude here) and hand-round it away from zero; otherwise defer to %.*f.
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
  // Genuine tie: truncate the magnitude at `digits` decimals and increment with carry.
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

// JS Number.prototype.toExponential(digits): minimum-width exponent ("1.23e-5"); C's %.*e
// zero-pads it ("1.23e-05") — strip leading exponent zeros to byte-match the web (the
// results_view.cpp fmtResidual rule, [F] gate fix N5.3).
std::string toExponential(double v, int digits) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*e", digits, v);
  std::string s = buf;
  const std::size_t e = s.find('e');
  if (e != std::string::npos && e + 2 < s.size()) {
    std::size_t d = e + 2;  // first digit after the exponent sign
    std::size_t nz = d;
    while (nz + 1 < s.size() && s[nz] == '0') ++nz;
    if (nz > d) s.erase(d, nz - d);
  }
  return s;
}

/// One evaluation of the fixed-point map G.
struct Evaluation {
  std::vector<double> wNext;
  cc::ConductionSolution sol;
  std::vector<cc::RobinFace> robin;
  /// Per-face h snapshot used for this solve (parallel to faces.wetted).
  std::vector<double> h;
  /// Total submerged pool duty Σ h·A·(w − Tsat), W.
  double Q{0};
  double qRes{INF};
  double fNorm{INF};
};

}  // namespace

// --------------------------------------------------------------------------------------------
// robin.ts
// --------------------------------------------------------------------------------------------

double floodedZLevel(int64_t kminSolid, int64_t kmaxSolid, double dx, double floodLevel) {
  const double zBottom = static_cast<double>(kminSolid) * dx;
  const double zTop = static_cast<double>(kmaxSolid + 1) * dx;
  return zBottom + floodLevel * (zTop - zBottom);
}

double clampFloodLevel(double raw) {
  if (!(raw >= 0)) return 0;
  if (!(raw <= 1)) return 1;
  return raw;
}

std::vector<uint8_t> classifySubmerged(int64_t nx, int64_t ny, double dx,
                                       const std::vector<int64_t>& wetted, double zLevel) {
  const int64_t nxny = nx * ny;
  std::vector<uint8_t> sub(wetted.size(), 0);
  for (std::size_t i = 0; i < wetted.size(); ++i) {
    const int64_t c = wetted[i];
    const int64_t k = c / nxny;  // c >= 0 ⇒ trunc == floor (TS Math.floor)
    const double zc = (static_cast<double>(k) + 0.5) * dx;
    if (zc <= zLevel) sub[i] = 1;
  }
  return sub;
}

// E12 (D-E12-1): jet-footprint stamping. The column bounds below are the SAME expressions
// findLoadedCells (conduction/src/faces.cpp) uses to place a HeatSourceRect — same eps, same
// eps-INCLUSIVE ceil/floor on cell CENTRES, same grid clamp — so "aim the jet at the die's rect"
// covers exactly the columns that die loads, with no off-by-one between the two stampings.
std::vector<uint8_t> classifyJetFootprint(int64_t nx, int64_t ny, double dx,
                                           const std::vector<int64_t>& wetted,
                                           const std::vector<int64_t>& dir,
                                           const cryo::FloodedJetTarget& target) {
  std::vector<uint8_t> mask(wetted.size(), 0);
  const double eps = 1e-9 * dx;
  // E12ε F3, DEFENCE IN DEPTH. The four bounds below are floating→integral CONVERSIONS, and a
  // conversion whose truncated value will not fit the destination is UNDEFINED BEHAVIOUR
  // ([conv.fpint]/1) — the clamp two lines down never gets to run on a value that was never
  // produced. jetChfMultiplier now hard-drops any spec whose edges could reach here out of range
  // (kJetTargetEdgeMax / `targetRange`), so in the shipped path this helper is unreachable with a
  // bad rect; the saturating step exists because this function is also called directly (tests,
  // and any future caller that does not go through the resolver) and a geometry helper should not
  // have a UB precondition its signature does not state.
  //
  // `sat` clamps in DOUBLE, before the cast, to the grid range the next four lines would clamp to
  // anyway — so for every rect the old code handled correctly the result is bit-identical, and for
  // the rects it could not handle at all the answer is now the defined one (empty mask, via the
  // i0 > i1 test) instead of an unpredictable index.
  constexpr double kIdxLimit = 4.0e18;  // < INT64_MAX (9.22e18), room for the ±1 arithmetic below
  const double di0 = std::ceil((target.x - eps) / dx - 0.5);
  const double di1 = std::floor((target.x + target.w + eps) / dx - 0.5);
  const double dj0 = std::ceil((target.y - eps) / dx - 0.5);
  const double dj1 = std::floor((target.y + target.d + eps) / dx - 0.5);
  // A NaN bound describes no column at all — there is nothing to stamp and nothing to clamp to.
  if (std::isnan(di0) || std::isnan(di1) || std::isnan(dj0) || std::isnan(dj1)) return mask;
  auto sat = [](double v) -> int64_t {
    if (v > kIdxLimit) return static_cast<int64_t>(kIdxLimit);
    if (v < -kIdxLimit) return -static_cast<int64_t>(kIdxLimit);
    return static_cast<int64_t>(v);
  };
  int64_t i0 = sat(di0);
  int64_t i1 = sat(di1);
  int64_t j0 = sat(dj0);
  int64_t j1 = sat(dj1);
  if (i0 < 0) i0 = 0;
  if (j0 < 0) j0 = 0;
  if (i1 > nx - 1) i1 = nx - 1;
  if (j1 > ny - 1) j1 = ny - 1;
  if (i0 > i1 || j0 > j1) return mask;  // rect off the grid ⇒ nothing stamped (all zeros)
  const int64_t nxny = nx * ny;
  constexpr int64_t JET_IMPINGED_FACE_DIR = 5;  // canonical outward +z face direction
  // Per in-rect column, the winning (highest-k) +z face and its layer, or -1 for a column that
  // exposes none. One pass to elect, one pass to stamp — O(nFaces + columns), no per-face search.
  const int64_t wCols = i1 - i0 + 1;
  const std::size_t nCols = static_cast<std::size_t>(wCols * (j1 - j0 + 1));
  std::vector<int64_t> topFace(nCols, -1);
  std::vector<int64_t> topK(nCols, -1);
  for (std::size_t f = 0; f < wetted.size(); ++f) {
    if (dir[f] != JET_IMPINGED_FACE_DIR) continue;
    const int64_t c = wetted[f];
    const int64_t col = c % nxny;  // c >= 0 ⇒ the in-layer column index
    const int64_t i = col % nx;
    const int64_t j = col / nx;
    if (i < i0 || i > i1 || j < j0 || j > j1) continue;
    const int64_t k = c / nxny;  // c >= 0 ⇒ the layer index
    const std::size_t idx = static_cast<std::size_t>((j - j0) * wCols + (i - i0));
    if (k > topK[idx]) {
      topK[idx] = k;
      topFace[idx] = static_cast<int64_t>(f);
    }
  }
  for (std::size_t idx = 0; idx < nCols; ++idx) {
    if (topFace[idx] >= 0) mask[static_cast<std::size_t>(topFace[idx])] = 1;
  }
  return mask;
}

std::vector<cc::RobinFace> buildFloodedRobin(const FloodedRobinArgs& args) {
  const std::vector<int64_t>& wetted = *args.wetted;
  const std::vector<double>& hFace = *args.hFace;
  const double zLevel = floodedZLevel(args.kminSolid, args.kmaxSolid, args.dx, args.floodLevel);
  const std::vector<uint8_t> sub = classifySubmerged(args.nx, args.ny, args.dx, wetted, zLevel);
  std::vector<cc::RobinFace> robin;
  for (std::size_t i = 0; i < wetted.size(); ++i) {
    const int64_t cell = wetted[i];
    if (sub[i] == 1) {
      const double h = hFace[i];
      // Zero-h Robin face is a no-op — skip keeps the set minimal and pins the
      // subcooled-face rule.
      if (h == 0) continue;
      robin.push_back({cell, h, args.Tsat});
    } else if (args.floodVaporH > 0) {
      robin.push_back({cell, args.floodVaporH, args.Tsat});
    }
  }
  return robin;
}

// --------------------------------------------------------------------------------------------
// warnings.ts
// --------------------------------------------------------------------------------------------

SimWarning floodLevelClamped(double raw, double clamped) {
  return {FLOOD_LEVEL_CLAMPED, WarningSeverity::Warning,
          "flood level " + toFixed(raw, 2) + " is outside 0..1 — clamped to " +
              toFixed(clamped, 2)};
}

SimWarning floodedNoWetted() {
  return {FLOODED_NO_WETTED, WarningSeverity::Critical,
          "flood level leaves no submerged faces and the vapor space is adiabatic "
          "(floodVaporH = 0) — nothing to solve"};
}

SimWarning floodedNoSubmerged() {
  return {FLOODED_NO_SUBMERGED, WarningSeverity::Warning,
          "flood level leaves no submerged faces — solving vapor-space convection only"};
}

// The reported quantity is the WALL-FIELD residual in kelvin (fNorm), not a duty — the
// channels template's "heat-duty residual … W" label would misstate it (Gate-P2 finding).
SimWarning floodedOuterNotConverged(double fNormK, int iterations) {
  return {FLOODED_OUTER_NOT_CONVERGED, WarningSeverity::Warning,
          "flooded pool: Outer CHT loop did not converge after " + std::to_string(iterations) +
              " iterations (wall-field residual " + toExponential(fNormK, 2) +
              " K) — reporting the best-iterate fallback rather than a converged solution."};
}

SimWarning floodedTableMissing() {
  return {FLOODED_TABLE_MISSING, WarningSeverity::Critical,
          "floodedPool needs a pool refrigerant and pressure — saturation table unavailable"};
}

SimWarning floodedSourceMissing() {
  return {FLOODED_SOURCE_MISSING, WarningSeverity::Critical,
          "floodedPool pool source unresolved — set manual refrigerant + pressure or solve the "
          "cycle first"};
}

SimWarning floodedChfMargin(double ratio, bool jetApplied, double multiplier) {
  const WarningSeverity severity =
      ratio >= 1.0 ? WarningSeverity::Critical : WarningSeverity::Warning;
  // PLAIN-ZUBER ARM: BYTE-FROZEN. Do not reword, do not reformat, do not "unify" with the arm
  // below — 9 committed jet-absent goldens and 12 SHA-matrix legs carry this string verbatim.
  //
  // E12ε F4 — THE ARM IS CHOSEN BY THE EFFECTIVE STATE, NOT BY "was a jet authored". `applied` is
  // necessary but not sufficient: a FLOORED credit is applied with multiplier exactly 1.0, and at
  // M = 1.00 the effective ceiling inside the footprint IS the plain Zuber ceiling. The old
  // condition printed "of the jet-informed CHF ceiling (up to 1.00x Zuber inside the footprint)"
  // for it — dressing the plain pool limit as a jet result and quoting a multiplier that bought
  // nothing. That is B-1's error run backwards: B-1 was the sentence naming a denominator smaller
  // than the one used, this is the sentence naming a denominator that is not jet-informed at all.
  // Nothing is hidden by the change: JET_CHF_FLOORED is still emitted, still says a jet was
  // authored, and still names the sub-unity value the correlation (or the author) asked for.
  if (!jetApplied || !(multiplier > 1.0))
    return {FLOODED_CHF_MARGIN, severity,
            "peak pool flux is " + toFixed(ratio * 100, 2) +
                "% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)"};
  // JET ARM (review B-1/C-1): the denominator is the effective ceiling, so it is named and the
  // multiplier is quoted. "up to ... inside the footprint" because the ceiling is FACE-LOCAL —
  // faces outside the footprint keep their plain Zuber ceiling, and the ratio is a max over all
  // of them.
  return {FLOODED_CHF_MARGIN, severity,
          "peak pool flux is " + toFixed(ratio * 100, 2) +
              "% of the jet-informed CHF ceiling (up to " + toFixed(multiplier, 2) +
              "x Zuber inside the footprint) — fin-tip dryout risk (threshold check, not a "
              "prediction)"};
}

SimWarning cooperRange() {
  return {COOPER_RANGE, WarningSeverity::Info,
          "pool state outside the Cooper envelope (pr 0.001-0.9, M 2-200 g/mol) — extrapolated"};
}

// E4/P3 M2 level-from-charge factories — messages BYTE-COPIED from the landed web
// flooded/warnings.ts (the level tests pin them verbatim).

SimWarning floodedChargeInsufficient() {
  return {FLOODED_CHARGE_INSUFFICIENT, WarningSeverity::Critical,
          "commanded charge leaves no liquid in the evaporator (external inventory exceeds "
          "the commanded total) — flood level 0"};
}

SimWarning floodedOvercharged() {
  return {FLOODED_OVERCHARGED, WarningSeverity::Warning,
          "commanded charge exceeds the evaporator free volume — flood level 1 (liquid "
          "backing up the suction line is not modeled)"};
}

SimWarning floodedVolumeMismatch() {
  return {FLOODED_VOLUME_MISMATCH, WarningSeverity::Info,
          "evaporator z-profile volume differs from the cycle volumes.evaporator by more "
          "than 25% — level accuracy degraded"};
}

SimWarning floodedLevelNotConverged(int iterations, double deltaLevel) {
  return {FLOODED_LEVEL_NOT_CONVERGED, WarningSeverity::Warning,
          "flooded pool: level-from-charge loop did not converge after " +
              std::to_string(iterations) + " iterations (Δlevel " +
              toExponential(deltaLevel, 2) + ") — reporting the best-iterate level."};
}

// --- E12 jet-impingement effective CHF -------------------------------------------------------
// Messages are deliberately plain ASCII (the web twin byte-copies them; the existing flooded
// messages carry non-ASCII only where the web already did).

SimWarning jetChfDropped(const std::string& reason) {
  return {JET_CHF_DROPPED, WarningSeverity::Warning,
          "jet CHF: no jet credit applied (" + reason +
              ") - the effective ceiling stays at the Zuber value everywhere."};
}

// E12ε F2 — THE TRANSFER DISCLOSURE IS TWO CLAIMS, NOT ONE.
//
// The old single row listed `configurationTransfer` alongside the numeric-envelope reasons and
// closed with "+/-30-50% uncertainty". That band is the FITTED-DATABASE transfer figure (banner:
// MAE 16.66 %, RMSE 22.02 % over 320 points, read out as ±30–50 % transferred). It quantifies
// nothing at all about confinement. The confined→unconfined transfer has a DIRECTION from [P2]
// §2.1 ("confined jets typically give the highest CHF values") and NO magnitude anywhere in the
// literature or in this model — so lending it a number was the one thing the banner's own A-1
// section says the model must not do.
//
// Two rows, same JET_CHF_TRANSFER code and severity, different KIND of claim:
//   * jetChfConfigurationTransfer() — standing, directional, deliberately number-free;
//   * jetChfTransfer(reasons)       — the numeric-envelope reasons, text byte-unchanged.
// When configurationTransfer is the ONLY transfer reason (an in-database pool state), the second
// row is not emitted at all, which is the whole point of the split.

SimWarning jetChfConfigurationTransfer() {
  return {JET_CHF_TRANSFER, WarningSeverity::Info,
          "jet CHF: the correlation is fitted on CONFINED jets and this product is an unconfined "
          "submerged jet (configurationTransfer) - an UNQUANTIFIED bias, OPTIMISTIC for a "
          "ceiling; no numeric range is claimed."};
}

SimWarning jetChfTransfer(const std::string& reasons) {
  return {JET_CHF_TRANSFER, WarningSeverity::Info,
          "jet CHF: correlation transfer outside the fitted database (" + reasons +
              ") - the jet-informed ceiling carries +/-30-50% uncertainty."};
}

SimWarning jetChfCapped(double raw) {
  return {JET_CHF_CAPPED, WarningSeverity::Info,
          "jet CHF: multiplier clamped to the " + toFixed(kJetChfMultiplierCap, 2) +
              "x cap (correlation gave " + toFixed(raw, 2) +
              "x) - the ceiling claim is the cap, not the correlation value."};
}

SimWarning jetChfOverrideCapped(double authored) {
  return {JET_CHF_CAPPED, WarningSeverity::Info,
          "jet CHF: explicit chfMultiplier override " + toFixed(authored, 2) + "x clamped to the " +
              toFixed(kJetChfMultiplierCap, 2) +
              "x cap - the ceiling claim is the cap, not the authored value."};
}

SimWarning jetChfFloored(double raw) {
  return {JET_CHF_FLOORED, WarningSeverity::Info,
          "jet CHF: multiplier floored to 1.00x (correlation gave " + toFixed(raw, 2) +
              "x, below 1) - a jet never lowers the ceiling, so the claim is the plain Zuber "
              "value."};
}

SimWarning jetChfOverrideFloored(double authored) {
  return {JET_CHF_FLOORED, WarningSeverity::Info,
          "jet CHF: explicit chfMultiplier override " + toFixed(authored, 2) +
              "x floored to 1.00x - a jet never lowers the ceiling, so the claim is the plain "
              "Zuber value."};
}

SimWarning jetChfOverride(double authored) {
  return {JET_CHF_OVERRIDE, WarningSeverity::Info,
          "jet CHF: explicit chfMultiplier override " + toFixed(authored, 2) +
              "x in force - the correlation was not evaluated."};
}

// --------------------------------------------------------------------------------------------
// index.ts — runFloodedPool
// --------------------------------------------------------------------------------------------

FloodedOutcome runFloodedPool(const FloodedArgs& args) {
  const cryo::PlateSimInput& input = args.input;
  const VoxelGrid& grid = args.grid;
  const cryo::SatTable& table = args.table;
  const cc::BoundaryFaces& faces = args.faces;
  std::vector<SimWarning> warnings;

  // pct nullable (TS number | null): the charge outer loop reports indeterminate progress.
  auto progress = [&](std::optional<double> pct, const std::string& note) {
    if (args.onProgress) args.onProgress(pct, note);
  };

  if (!input.flooded.has_value()) {
    // Caller-checked; kept as a hard invariant rather than a warning path.
    FloodedOutcome out;
    out.ok = false;
    out.error = "floodedPool spec absent";
    out.warnings = std::move(warnings);
    return out;
  }

  // Conduction engine: caller-supplied backend, else a fresh CPU-f64 backend.
  std::unique_ptr<cc::ConductionBackend> ownedBackend;
  cc::ConductionBackend* backend = args.backend;
  if (backend == nullptr) {
    ownedBackend = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    backend = ownedBackend.get();
  }

  // --- pool state -----------------------------------------------------------------------------
  SatInterp interp(table);
  const double P = input.flooded->pressure;
  const SatSample sat = interp.at(P);
  const double Tsat = sat.Tdew;
  const double pr = P / table.Pcrit;
  // SatTable stores kg/mol; cooperPoolH takes GRAMS PER MOLE — the trap.
  const double molarG = table.molarMass * 1000.0;
  // Cooper prefactor K = 55·pr^0.12·(−log10 pr)^−0.55·M^−0.5, reused from cooperPoolH at
  // q = 1 (1^0.67 = 1) — constants never re-derived here.
  const double K = cooperPoolH(pr, molarG, 1);

  // --- vapor-space h ------------------------------------------------------------------------
  const double floodVaporH =
      (input.floodVaporH.has_value() && *input.floodVaporH > 0) ? *input.floodVaporH : 0.0;

  // --- geometry: solid z-extent -------------------------------------------------------------
  const int64_t nx = grid.nx, ny = grid.ny, nz = grid.nz;
  const double dx = grid.dx;
  const std::vector<uint8_t>& solid = grid.solid;
  const int64_t nxny = nx * ny;
  const double faceArea = dx * dx;
  const auto layerHasSolid = [&](int64_t k) -> bool {
    for (int64_t c = k * nxny; c < (k + 1) * nxny; ++c) {
      if (solid[static_cast<std::size_t>(c)] == 1) return true;
    }
    return false;
  };
  // Caller guarantees solidCount > 0 (NO_SOLID_VOXELS is checked upstream).
  // D-E8γ-2: the level datum is pinned to the PLATE — scan from k = baseLayers so a meshed-IHS
  // slab (k < baseLayers) never lowers the datum. baseLayers = 0 ⇒ scan from 0 (byte-identical).
  const int64_t baseLayers = args.baseLayers;
  int64_t kminSolid = baseLayers;
  for (int64_t k = baseLayers; k < nz; ++k) {
    if (layerHasSolid(k)) {
      kminSolid = k;
      break;
    }
  }
  int64_t kmaxSolid = nz - 1;
  for (int64_t k = nz - 1; k >= 0; --k) {
    if (layerHasSolid(k)) {
      kmaxSolid = k;
      break;
    }
  }

  const std::vector<int64_t>& wetted = faces.wetted;
  const std::size_t nFaces = wetted.size();

  // --- E12 (D-E12-1/3): the jet-impingement effective-CHF multiplier + its footprint ------------
  // Resolved ONCE per run: the multiplier depends only on the jet spec and the pool saturation
  // state, neither of which varies with the liquid level, and the footprint is pure geometry.
  // ABSENT SPEC ⇒ every value below stays at its identity (mask empty, multiplier 1, applied
  // false, no warnings), and the seam's per-face divisor is exactly qCHF — bit-for-bit the
  // pre-E12 path. That is the byte-frozen guarantee, and it is structural, not incidental.
  // What is resolved here is only what is LEVEL-INDEPENDENT: the multiplier (a function of the jet
  // spec and the pool saturation state) and the candidate footprint (pure geometry). ELIGIBILITY —
  // whether any candidate face is actually submerged, and therefore whether the credit is applied
  // at all — is NOT resolved here; it belongs to a level, and it is decided inside solveAtLevel.
  JetChfResult jetResolved;
  std::vector<uint8_t> jetCandidate;
  if (input.flooded->jet.has_value()) {
    jetResolved =
        jetChfMultiplier(*input.flooded->jet, JetChfSat{sat.rhoF, sat.rhoG, sat.hfg, sat.sigma});
    if (jetResolved.applied) {
      jetCandidate =
          classifyJetFootprint(nx, ny, dx, wetted, faces.dir, input.flooded->jet->target);
    }
  }
  // Warning surface (D-E12-5/6): hard-drop reasons are collected into ONE dropped warning
  // naming the first (they are mutually exclusive by construction — the resolver returns at
  // the first one); transfer reasons are collected into ONE transfer warning listing all of
  // them; cap, floor and override get their own advisory rows.
  //
  // OVERRIDE vs CORRELATION (review C-3). On the override path there is no correlation value at
  // all, so the clamp and the floor must quote the USER'S OWN authored number and must not use
  // the word "correlation": jetChfOverrideCapped / the authored `chfMultiplier` do exactly that.
  // The previous code did the opposite of what its comment claimed — it fed the authored value
  // into a "correlation gave Nx" sentence, which is the one thing the comment said to avoid.
  //
  // Built from the LEVEL'S OWN verdict (E12δ), so a withdrawn credit publishes the withdrawal and
  // a standing one publishes its advisories, on the same iterate that produced the ratio.
  auto buildJetWarnings = [&](const JetChfResult& jr) -> std::vector<SimWarning> {
    std::vector<SimWarning> out;
    const std::optional<double>& authored = input.flooded->jet->chfMultiplier;
    std::string transfer;
    bool configuration = false;  // E12ε F2: its own row, never folded into the quantified one
    for (JetChfReason r : jr.reasons) {
      if (isJetChfHardDrop(r)) {
        out.push_back(jetChfDropped(toString(r)));
      } else if (r == JetChfReason::ConfigurationTransfer) {
        configuration = true;
      } else if (r == JetChfReason::Override) {
        out.push_back(jetChfOverride(authored.value_or(0.0)));
      } else if (r == JetChfReason::Capped) {
        if (authored.has_value())
          out.push_back(jetChfOverrideCapped(*authored));
        else
          out.push_back(jetChfCapped(jr.rawMultiplier));
      } else if (r == JetChfReason::Floored) {
        if (authored.has_value())
          out.push_back(jetChfOverrideFloored(*authored));
        else
          out.push_back(jetChfFloored(jr.rawMultiplier));
      } else {
        if (!transfer.empty()) transfer += ", ";
        transfer += toString(r);
      }
    }
    // Standing claim first, quantified claim second — the reading order the banner uses, and the
    // order the resolver pushes the reasons in.
    if (configuration) out.push_back(jetChfConfigurationTransfer());
    if (!transfer.empty()) out.push_back(jetChfTransfer(transfer));
    return out;
  };

  // v0.7 cross-solve warm start. The length check is the whole geometry guard: a field from a
  // different grid is silently ignored (a wrong-length field cannot be sampled at all, and a
  // starting guess is never worth a refusal). Absent/mismatched ⇒ null ⇒ the pre-v0.7 cold path.
  const std::vector<double>* warmT = nullptr;
  if (input.warmStart.has_value() &&
      input.warmStart->T.size() == static_cast<std::size_t>(nx * ny * nz)) {
    warmT = &input.warmStart->T;
  }

  // One frozen mask for every solve this flooded run issues (the level ladder, the charge
  // inverse, the final polish): it retires the per-solve mask copy and lets the backend's
  // AssemblyCache match by pointer identity instead of content-scanning the mask each time.
  const auto solidShared = cc::freezeMask(std::vector<std::uint8_t>(solid));

  auto solve = [&](const std::vector<cc::RobinFace>& robin, double tolerance,
                   const std::vector<double>& initialT) -> cc::ConductionSolution {
    cc::ConductionProblem problem;
    problem.nx = nx;
    problem.ny = ny;
    problem.nz = nz;
    problem.dx = dx;
    problem.solid = solidShared;
    problem.k = input.material.k;
    problem.robin = robin;
    problem.neumann = args.neumann;
    problem.tolerance = tolerance;
    problem.maxIterations = input.maxIterations.value_or(5000);
    // empty ⇒ constant-guess start (TS undefined); a shared pointer to an EMPTY vector is the
    // absent-equivalent of null, so the pre-ownership behavior carries over verbatim.
    problem.initialT = cc::freezeField(std::vector<double>(initialT));
    return backend->solve(problem, args.threadCount);
  };

  // --- one full P2 flooded solve at a FIXED level ------------------------------------------------
  // Warnings go into the returned struct only (the charge path keeps just the accepted
  // iterate's). Mirrors the web CoreOutcome: kind 'error' ⇔ error == true.
  struct CoreOutcome {
    bool error{false};
    std::string errorMsg;  ///< Set iff error.
    cc::ConductionSolution sol;
    std::vector<cc::RobinFace> robin;
    std::vector<SimWarning> warnings;
    /// Total submerged pool duty at the FINAL (polished) field, W; 0 on the vapor-only path.
    double Q{0};
    /// Peak pool flux / Zuber CHF (0 when CHF is unavailable or nothing is submerged).
    double chfRatio{0};
    /// D-V4-8: qCHF finite & positive AND a face submerged ⇒ the Zuber-CHF bound is enforceable
    /// (solve-for feasibility). False ⇒ the all-invalid-σ / vapor-only case: solve-for must WARN
    /// rather than enforce a bogus bound. Mirror of the web CoreOutcome.chfEvaluable (index.ts).
    bool chfEvaluable{false};
    /// E12: the jet diagnostics for THIS solve (see FloodedOutcome). Level-independent by
    /// construction — the multiplier is resolved once per run — but carried per-core so the
    /// charge loop's accepted-iterate selection propagates them exactly like chfRatio.
    bool jetChfApplied{false};
    double jetChfMultiplier{1};
    bool jetChfCapped{false};
    bool jetChfFloored{false};
    /// True ⇒ the bootstrap conduction solve hard-failed (sol.ok is false).
    bool hardFailed{false};
  };

  // `useWarmStart` gates input.warmStart for THIS level solve (v0.7): true on the M1 path and on the
  // chargeInverse loop's FIRST level iterate only.
  auto solveAtLevel = [&](double floodLevel, bool useWarmStart) -> CoreOutcome {
    CoreOutcome core;
    const double zLevel = floodedZLevel(kminSolid, kmaxSolid, dx, floodLevel);
    const std::vector<uint8_t> sub = classifySubmerged(nx, ny, dx, wetted, zLevel);
    int64_t nSubmerged = 0;
    for (std::size_t i = 0; i < nFaces; ++i) {
      if (sub[i] == 1) nSubmerged++;
    }

    /**
     * Sample a full-grid temperature field at the wetted faces → a Picard wall field. Submerged faces
     * take their cell temperature (non-finite ⇒ Tsat, so a void/excluded cell cannot poison the
     * closure); non-submerged faces are pinned at Tsat because the Cooper closure and every
     * fNorm/duty sum below skip them. Extracted (v0.7) so the fixed-point map's own wall extraction
     * and the warm-start bootstrap use ONE expression — no second copy to drift.
     */
    auto sampleWall = [&](const std::vector<double>& T) -> std::vector<double> {
      std::vector<double> out(nFaces, 0.0);
      for (std::size_t i = 0; i < nFaces; ++i) {
        if (sub[i] == 1) {
          const double v = T[static_cast<std::size_t>(wetted[i])];
          out[i] = std::isfinite(v) ? v : Tsat;
        } else {
          out[i] = Tsat;
        }
      }
      return out;
    };

    auto buildRobin = [&](const std::vector<double>& hFace) -> std::vector<cc::RobinFace> {
      FloodedRobinArgs ra;
      ra.nx = nx;
      ra.ny = ny;
      ra.dx = dx;
      ra.wetted = &wetted;
      ra.kminSolid = kminSolid;
      ra.kmaxSolid = kmaxSolid;
      ra.floodLevel = floodLevel;
      ra.floodVaporH = floodVaporH;
      ra.Tsat = Tsat;
      ra.hFace = &hFace;
      return buildFloodedRobin(ra);
    };

    // --- degenerate cases (evaluated BEFORE the loop) --------------------------------------------
    if (nSubmerged == 0 && floodVaporH == 0) {
      const SimWarning w = floodedNoWetted();
      core.warnings.push_back(w);
      core.error = true;
      core.errorMsg = w.message;
      return core;
    }
    if (nSubmerged == 0) {
      // Vapor-only: h is level-independent, one solve at final tolerance suffices.
      core.warnings.push_back(floodedNoSubmerged());
      progress(30, "vapor-space conduction solve");
      const std::vector<double> zeroH(nFaces, 0.0);
      core.robin = buildRobin(zeroH);
      core.sol = solve(core.robin, std::min(FINAL_TOL, input.tolerance.value_or(FINAL_TOL)), {});
      // A hard-failed vapor-only solve is no more usable than a hard-failed submerged
      // bootstrap: flag it so the charge loop never attaches readouts to a failed iterate
      // (Gate-P3 finding; web index.ts mirror). Q = 0, chfRatio = 0.
      core.hardFailed = !core.sol.ok;
      return core;
    }

    // Cooper envelope check — pushed once per solve, only when the pool closure actually runs
    // (the vapor-only path above never evaluates Cooper).
    if (pr < COOPER_PR_LO || pr > COOPER_PR_HI || molarG < COOPER_M_LO || molarG > COOPER_M_HI) {
      core.warnings.push_back(cooperRange());
    }

    // --- E12δ (#57): THE ELIGIBILITY VERDICT IS THIS ITERATE'S OWN ------------------------------
    // The guard tests the ELIGIBLE set, not the footprint: the seam below walks SUBMERGED faces
    // only (`if (sub[i] != 1) continue;`), so the set that can actually receive the credit is
    // footprint ∧ submerged. Testing the footprint alone let a jet aimed at a DRY top face report
    // `applied` with a full transfer/cap/override advisory surface while no face received
    // anything — on a solid plate every `+z` face lives in the top layer, so ANY floodLevel < 1
    // made the credit structurally impossible.
    //
    // WHICH LEVEL — the DIRECTION GUARANTEE. The verdict is computed here, from THIS solve's own
    // `sub`, i.e. at exactly the level whose faces the seam is about to divide. That makes the
    // guarantee two-sided and unconditional on every arm, M1 and chargeInverse alike:
    // `applied` is true if and only if at least one face receives the credit at the level the run
    // reports. No credit that could have landed is dropped, AND no credit is reported that landed
    // on nothing. The charge loop's accepted iterate carries its own verdict out through
    // CoreOutcome, exactly as it carries its own chfRatio, so the accepted iterate's verdict is
    // the run's verdict. (The multiplier itself is still resolved once per run and is genuinely
    // level-independent; only eligibility moves.) On the M1 arm this is the same mask at the same
    // level as before — byte-identical.
    JetChfResult levelJet = jetResolved;
    std::vector<uint8_t> levelJetFace;
    if (levelJet.applied) {
      std::vector<uint8_t> candidate = jetCandidate;
      bool hasCreditedFace = false;
      for (std::size_t f = 0; f < candidate.size(); ++f) {
        if (sub[f] != 1) candidate[f] = 0;
        else if (candidate[f] == 1) hasCreditedFace = true;
      }
      if (hasCreditedFace) {
        levelJetFace = std::move(candidate);
      } else {
        // Withdraw the credit before warning construction: no override/transfer/cap advisory may
        // describe a ceiling that lands on no physical top-facing face, or on one above the
        // liquid line.
        levelJet.multiplier = 1.0;
        levelJet.applied = false;
        levelJet.capped = false;
        levelJet.floored = false;
        levelJet.reasons = {JetChfReason::TargetNoOverlap};
      }
    }
    // The per-face divisor scale. `applied` false ⇒ 1.0 exactly ⇒ q/1.0 == q in IEEE-754, so the
    // walk below is byte-identical to the pre-E12 walk on every jet-absent run.
    const double levelJetM = levelJet.applied ? levelJet.multiplier : 1.0;

    // E12: the jet warnings ride the SAME emission point as cooperRange — once per solve that
    // actually runs the pool closure, never on the vapor-only path above (no CHF check runs
    // there), so the charge loop's keep-only-the-accepted-iterate rule applies to them unchanged.
    if (input.flooded->jet.has_value()) {
      for (const SimWarning& jw : buildJetWarnings(levelJet)) core.warnings.push_back(jw);
    }
    core.jetChfApplied = levelJet.applied;
    core.jetChfMultiplier = levelJetM;
    core.jetChfCapped = levelJet.capped;
    core.jetChfFloored = levelJet.floored;

    // --- one evaluation of G (w == nullptr ⇒ bootstrap at uniform flux) -------------------------
    std::vector<double> prevT;  // empty ⇒ undefined (constant-guess warm start)
    double prevQ = 0;
    bool hasPrevQ = false;

    auto evalG = [&](const std::vector<double>* w) -> Evaluation {
      Evaluation ev;
      ev.h.assign(nFaces, 0.0);
      if (w == nullptr) {
        // Bootstrap: uniform flux guess over the submerged faces.
        const double qpp0 =
            std::max(0.0, args.appliedPower) / (static_cast<double>(nSubmerged) * faceArea);
        const double h0 = cooperPoolH(pr, molarG, qpp0);
        for (std::size_t i = 0; i < nFaces; ++i) {
          if (sub[i] == 1) ev.h[i] = h0;
        }
      } else {
        // Exact Cooper closure at the LAGGED wall field (lagged wall-flux Picard).
        for (std::size_t i = 0; i < nFaces; ++i) {
          if (sub[i] != 1) continue;
          const double dT = (*w)[i] - Tsat;
          if (dT > 0) {
            const double q = std::pow(K * dT, 1 / 0.33);
            ev.h[i] = q / dT;
          }
          // dT <= 0 ⇒ h stays 0: subcooled face, no Robin entry (buildFloodedRobin skip).
        }
      }
      ev.robin = buildRobin(ev.h);
      ev.sol = solve(ev.robin, LADDER_TOL, prevT);
      prevT = ev.sol.T;
      ev.wNext = sampleWall(ev.sol.T);
      double Q = 0;
      for (std::size_t i = 0; i < nFaces; ++i) {
        if (sub[i] == 1) Q += ev.h[i] * faceArea * (ev.wNext[i] - Tsat);
      }
      ev.Q = Q;
      ev.qRes = !hasPrevQ ? INF : std::abs(Q - prevQ) / std::max(std::abs(Q), 1e-12);
      prevQ = Q;
      hasPrevQ = true;
      double fNorm = INF;
      if (w != nullptr) {
        fNorm = 0;
        for (std::size_t i = 0; i < nFaces; ++i) {
          if (sub[i] == 1) fNorm = std::max(fNorm, std::abs(ev.wNext[i] - (*w)[i]));
        }
      }
      ev.fNorm = fNorm;
      return ev;
    };

    // --- bootstrap + damped Picard fixed point ---------------------------------------------------
    /// Hard solver failure (e.g. singular system): no wall field to iterate on. Hand the failed
    /// solution to the caller's post-processing (ok stays false there; floodedPool never falls back
    /// to another mode). Checked on the FIRST evaluation of whichever bootstrap ran.
    auto hardFailOutcome = [&](Evaluation& ev) -> CoreOutcome {
      core.sol = std::move(ev.sol);
      core.robin = std::move(ev.robin);
      core.Q = ev.Q;
      core.hardFailed = true;
      return core;
    };
    /**
     * Is a sampled warm wall field USABLE as a Picard bootstrap? First, at least one
     * submerged face sits ABOVE the new Tsat. That is the same `dT = w[i] - Tsat > 0` gate evalG
     * applies above, so "none" means the Cooper closure produces h = 0 at EVERY submerged face and
     * buildFloodedRobin emits no submerged entry at all. Second, appliedPower / hSum must stay
     * below the deliberately loose adequacy bound above.
     *
     * A warm field sampled from a COLDER pool state can sit entirely below the new Tsat (dT ≤ 0
     * everywhere ⇒ zero Robin faces ⇒ singular); the fallback is deterministic — a pure function of
     * the sampled field and Tsat — and reduces to the cold bootstrap exactly. The reverse direction
     * (hot field, colder pool) is benign and keeps the warm start. Found by the native transliteration
     * lane, 2026-08-12.
     *
     * The coupled search steps its candidates in LOAD, and each candidate re-solves the cycle for its
     * own pool pressure, so a low-load → high-load step raises Tsat above the previous candidate's
     * entire wall field — the inversion is a normal move in the search, not a pathology. With
     * floodVaporH = 0 (adiabatic vapor space) there are no vapor-side entries to mask it and the
     * conduction system is provably singular; with floodVaporH > 0 it is not singular but the warm
     * field still seeds ZERO pool Robin entries, which is strictly worse than the uniform-flux guess.
     * The conductance test covers both, and it is a deterministic property of the field.
     */
    auto warmWallUsable = [&](const std::vector<double>& wWarm) -> bool {
      double hSum = 0;
      for (std::size_t i = 0; i < nFaces; ++i) {
        if (sub[i] != 1) continue;
        const double dT = wWarm[i] - Tsat;
        if (dT > 0) {
          // The exact Cooper closure used by evalG: q=(K*dT)^(1/0.33), h=q/dT.
          const double q = std::pow(K * dT, 1 / 0.33);
          hSum += (q / dT) * faceArea;
        }
      }
      if (!(hSum > 0)) return false;  // zero conductance means zero pool Robin entries
      return std::max(0.0, args.appliedPower) / hSum <=
             WARMSTART_MAX_IMPLIED_SUPERHEAT_K;
    };

    int evals = 0;
    std::vector<double> w;
    /// True until the first fixed-point evaluation has been hard-failure-checked.
    bool firstEvalUnchecked = false;
    const bool haveWarm = useWarmStart && warmT != nullptr;
    const std::vector<double> wWarm = haveWarm ? sampleWall(*warmT) : std::vector<double>();
    if (haveWarm && warmWallUsable(wWarm)) {
      // v0.7 warm start: SAMPLING replaces the uniform-flux bootstrap EVALUATION (its only product is
      // the initial wall field), and the warm field also seeds the first ladder solve via prevT. So
      // `evals` legitimately starts at 0 — one fewer conduction solve, not one more.
      progress(26, "warm-start wall field");
      prevT = *warmT;
      w = wWarm;
      firstEvalUnchecked = true;
    } else {
      // Cold uniform-flux bootstrap — the EXACT pre-v0.7 path, reached when no warm field was offered
      // OR when the offered one is unusable (see warmWallUsable). `prevT` is deliberately left
      // untouched here so the first ladder solve starts from the constant-field guess, byte-identically.
      progress(26, "bootstrap conduction solve");
      Evaluation boot = evalG(nullptr);
      evals++;
      if (!boot.sol.ok && !boot.sol.error.empty()) return hardFailOutcome(boot);
      w = boot.wNext;
    }

    Evaluation accepted;
    bool haveAccepted = false;
    Evaluation best;
    bool haveBest = false;
    int growthStreak = 0;
    double prevFNorm = INF;

    while (evals < FLOODED_MAX_OUTER) {
      progress(30 + std::floor((55.0 * evals) / FLOODED_MAX_OUTER + 0.5),  // TS Math.round
               "outer evaluation " + std::to_string(evals + 1) + "/" +
                   std::to_string(FLOODED_MAX_OUTER));
      Evaluation ev = evalG(&w);
      evals++;
      if (firstEvalUnchecked) {
        // Warm path only (the cold path cleared this flag): give the warm start's first solve the SAME
        // hard-failure guard the uniform-flux bootstrap gets, so a singular system still bails at once
        // instead of burning the whole evaluation cap. Never taken on the cold path ⇒ byte-identical.
        firstEvalUnchecked = false;
        if (!ev.sol.ok && !ev.sol.error.empty()) return hardFailOutcome(ev);
        // v0.7.2 layer 2: a first step this large is a blow-up, not a slow start.
        // Discard every bit of warm-path state and run the exact cold uniform-flux
        // bootstrap. The rejected warm evaluation is extra work, so reset evals to
        // the post-bootstrap cold value rather than consuming its fixed-point budget.
        if (ev.fNorm > WARMSTART_DIVERGENCE_FNORM_K) {
          prevT.clear();
          prevQ = 0;
          hasPrevQ = false;
          Evaluation reboot = evalG(nullptr);
          evals = 1;
          if (!reboot.sol.ok && !reboot.sol.error.empty()) return hardFailOutcome(reboot);
          w = reboot.wNext;
          continue;
        }
      }

      if (!haveBest || ev.fNorm < best.fNorm) {
        best = ev;
        haveBest = true;
      }
      if (ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL) {
        accepted = ev;
        haveAccepted = true;
        break;
      }

      // Growth safeguard: two consecutive residual increases → one damped step.
      if (ev.fNorm > prevFNorm) growthStreak++;
      else growthStreak = 0;
      prevFNorm = ev.fNorm;

      const double omega = growthStreak >= 2 ? SAFEGUARD_OMEGA : PICARD_OMEGA;
      std::vector<double> wNew(nFaces);
      for (std::size_t i = 0; i < nFaces; ++i) wNew[i] = w[i] + omega * (ev.wNext[i] - w[i]);
      w = std::move(wNew);
      if (growthStreak >= 2) growthStreak = 0;
    }

    if (!haveAccepted) {
      accepted = best;
      haveAccepted = true;
      core.warnings.push_back(floodedOuterNotConverged(accepted.fNorm, evals));
    }

    // --- final polish solve at 1e-6 with the accepted robin set ----------------------------------
    progress(90, "final conduction solve");
    cc::ConductionSolution solF =
        solve(accepted.robin, std::min(FINAL_TOL, input.tolerance.value_or(FINAL_TOL)),
              accepted.sol.T);

    // --- post-solve diagnostics: peak pool flux vs the EFFECTIVE CHF ceiling ---------------------
    // E12 (D-E12-1) THE ONE SEAM. Each submerged face is ratioed against ITS OWN ceiling —
    // M_face·qCHF, with M_face the jet multiplier inside the jet footprint and 1 outside — which
    // is algebraically the peak of (qpp_i / M_face) over one qCHF, the form used here so the
    // jet-absent path keeps the pre-E12 expression exactly. With no jet, M_face is 1.0 for every
    // face, `peakEffQpp` takes the identical branch sequence `peakQpp` did, and `chfRatio` below
    // is bit-for-bit the pre-E12 value.
    //
    // NOTE what is NOT here: no feedback into `accepted.h` (the Cooper closure is untouched,
    // D-E12-2), no second scalar (chfRatio remains THE stashed value every downstream consumer
    // reads), and no change to QFinal — the jet moves a CEILING, never a duty.
    double peakEffQpp = 0;
    double QFinal = 0;
    for (std::size_t i = 0; i < nFaces; ++i) {
      if (sub[i] != 1) continue;
      const double Tc = solF.T[static_cast<std::size_t>(wetted[i])];
      if (!std::isfinite(Tc)) continue;
      const double qpp = accepted.h[i] * (Tc - Tsat);
      QFinal += qpp * faceArea;
      const double mFace = (!levelJetFace.empty() && levelJetFace[i] == 1) ? levelJetM : 1.0;
      const double effQpp = mFace == 1.0 ? qpp : qpp / mFace;
      if (effQpp > peakEffQpp) peakEffQpp = effQpp;
    }
    const double qCHF = zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
    double chfRatio = 0;
    // D-V4-8: qCHF finite & positive ⇒ the Zuber-CHF bound is enforceable; the all-invalid-σ case
    // leaves it UNenforceable with chfRatio 0 (mirror of index.ts). E12 composes with this rather
    // than around it: an inevaluable bound stays inevaluable, and the jet resolver independently
    // withdraws its credit when the Zuber ceiling is unavailable, so there is no state where a
    // jet-scaled bogus bound could be enforced.
    const bool chfEvaluable = std::isfinite(qCHF) && qCHF > 0;
    if (chfEvaluable) {
      chfRatio = peakEffQpp / qCHF;
      if (chfRatio >= CHF_WARN_RATIO)
        core.warnings.push_back(floodedChfMargin(chfRatio, levelJet.applied, levelJetM));
    }

    core.sol = std::move(solF);
    core.robin = accepted.robin;
    core.Q = QFinal;
    core.chfRatio = chfRatio;
    core.chfEvaluable = chfEvaluable;
    return core;
  };

  // --- E4/P3 M2: level-from-charge quasi-static outer loop ----------------------------------------
  if (input.flooded->chargeInverse.has_value()) {
    const cryo::FloodedChargeInverse& chargeSpec = *input.flooded->chargeInverse;
    // input.floodLevel is IGNORED on this path — the inverse owns the level (no
    // FLOOD_LEVEL_CLAMPED warning either; the key is never read).
    FreeVolumeGrid fvGrid;
    fvGrid.nx = nx;
    fvGrid.ny = ny;
    fvGrid.dx = dx;
    fvGrid.solid = &solid;
    const FreeVolumeProfile profile = buildFreeVolumeProfile(fvGrid, kminSolid, kmaxSolid);
    const double rhoF = sat.rhoF;
    const double rhoG = sat.rhoG;
    // hfg = hG − hF at the pool pressure (SatSample precomputes exactly that).
    const double hfg = sat.hfg;

    auto alphaAt = [&](double qLiq) -> double {
      return ziviVoidFraction(characteristicQuality(qLiq, chargeSpec.mdotTotal, hfg), rhoG,
                              rhoF);
    };
    auto levelAt = [&](double alpha) -> LevelSolveResult {
      LevelSolveArgs la;
      la.profile = &profile;
      la.rhoMix = mixtureDensity(alpha, rhoF, rhoG);
      la.rhoG = rhoG;
      la.commandedKg = chargeSpec.commandedKg;
      la.externalInventoryKg = chargeSpec.externalInventoryKg;
      return solveLevelFromCharge(la);
    };
    auto pushEdge = [&](LevelEdge edge) {
      if (edge == LevelEdge::Insufficient) warnings.push_back(floodedChargeInsufficient());
      else if (edge == LevelEdge::Overcharged) warnings.push_back(floodedOvercharged());
    };

    // Bootstrap: α from x_char at Q_liq = total applied load.
    LevelSolveResult cur = levelAt(alphaAt(std::max(0.0, args.appliedPower)));
    int iter = 0;
    struct BestIterate {
      double delta;
      CoreOutcome core;
      LevelSolveResult next;
      double alpha;
    };
    std::optional<BestIterate> best;
    bool converged = false;

    while (iter < FLOODED_CHARGE_MAX_OUTER) {
      progress(std::nullopt, "level-from-charge outer " + std::to_string(iter + 1) + "/" +
                                 std::to_string(FLOODED_CHARGE_MAX_OUTER));
      // v0.7: the warm start is a field from a solve at a DIFFERENT load (and therefore a different
      // level), so it earns its keep on the FIRST level iterate only; later iterates are already in
      // the neighborhood the previous iterate left behind.
      CoreOutcome core = solveAtLevel(cur.levelFraction, iter == 0);
      iter++;

      if (core.error) {
        // Degenerate level with no heat path (e.g. insufficient charge + adiabatic vapor
        // space): surface the edge that drove the level, then the P2 error.
        pushEdge(cur.edge);
        for (const SimWarning& w : core.warnings) warnings.push_back(w);
        FloodedOutcome out;
        out.ok = false;
        out.error = core.errorMsg;
        out.warnings = std::move(warnings);
        return out;
      }
      if (core.hardFailed) {
        // Conduction hard failure: propagate the P2 behavior (the caller posts
        // NO_CONVERGENCE on !sol.ok). No charge readouts — the inverse never reached a
        // usable iterate. Still surface the edge that drove the level (as the error
        // branch above does), so an insufficient/overcharged level is not silently
        // dropped when the solve also hard-fails.
        pushEdge(cur.edge);
        for (const SimWarning& w : core.warnings) warnings.push_back(w);
        FloodedOutcome out;
        out.ok = true;
        out.sol = std::move(core.sol);
        out.robin = std::move(core.robin);
        out.Tsat = Tsat;
        out.warnings = std::move(warnings);
        out.chfRatio = core.chfRatio;
        out.chfEvaluable = core.chfEvaluable;
        out.jetChfApplied = core.jetChfApplied;
        out.jetChfMultiplier = core.jetChfMultiplier;
        out.jetChfCapped = core.jetChfCapped;
        out.jetChfFloored = core.jetChfFloored;
        return out;
      }

      const double alphaNext = alphaAt(core.Q);
      const LevelSolveResult next = levelAt(alphaNext);
      const double delta = std::abs(next.levelFraction - cur.levelFraction);
      if (!best.has_value() || delta < best->delta) {
        best = BestIterate{delta, std::move(core), next, alphaNext};
      }
      if (delta < LEVEL_OUTER_TOL) {
        converged = true;
        break;
      }
      cur = next;
    }

    // best is engaged: the loop body ran at least once (cap ≥ 1) and every continue-path
    // iteration sets it.
    BestIterate& acc = *best;
    pushEdge(acc.next.edge);
    for (const SimWarning& w : acc.core.warnings) warnings.push_back(w);
    if (!converged) warnings.push_back(floodedLevelNotConverged(iter, acc.delta));

    // Readouts describe the accepted level-equation solve (charge balance closes exactly at
    // next.levelFraction with the accepted α); the temperature field is the P2 solve at the
    // PREVIOUS iterate's level, within LEVEL_OUTER_TOL of the reported level when converged.
    // levelHeightM is in grid-local z (origin-relative, like floodedZLevel): kminSolid·dx +
    // level·(solid z-extent), i.e. the solid z-min offset plus the level fraction of the
    // solid z-extent.
    cryo::FloodedChargeResult charge;
    charge.levelFraction = acc.next.levelFraction;
    charge.levelHeightM = floodedZLevel(kminSolid, kmaxSolid, dx, acc.next.levelFraction);
    charge.swellFraction = acc.alpha;
    charge.liquidMassKg = acc.next.liquidMassKg;
    charge.vaporMassKg = acc.next.vaporMassKg;
    charge.chfRatio = acc.core.chfRatio;
    charge.outerIterations = iter;
    charge.converged = converged;

    FloodedOutcome out;
    out.ok = true;
    out.sol = std::move(acc.core.sol);
    out.robin = std::move(acc.core.robin);
    out.Tsat = Tsat;
    out.warnings = std::move(warnings);
    out.charge = charge;
    out.chfRatio = acc.core.chfRatio;
    out.chfEvaluable = acc.core.chfEvaluable;
    out.jetChfApplied = acc.core.jetChfApplied;
    out.jetChfMultiplier = acc.core.jetChfMultiplier;
    out.jetChfCapped = acc.core.jetChfCapped;
    out.jetChfFloored = acc.core.jetChfFloored;
    return out;
  }

  // --- M1: user-set level (P2 behavior, byte-stable) ----------------------------------------------
  const double rawLevel = input.floodLevel.value_or(0.5);
  const double floodLevel = clampFloodLevel(rawLevel);
  if (floodLevel != rawLevel || !std::isfinite(rawLevel)) {
    warnings.push_back(floodLevelClamped(rawLevel, floodLevel));
  }

  CoreOutcome core = solveAtLevel(floodLevel, true);
  for (const SimWarning& w : core.warnings) warnings.push_back(w);
  if (core.error) {
    FloodedOutcome out;
    out.ok = false;
    out.error = core.errorMsg;
    out.warnings = std::move(warnings);
    return out;
  }
  FloodedOutcome out;
  out.ok = true;
  out.sol = std::move(core.sol);
  out.robin = std::move(core.robin);
  out.Tsat = Tsat;
  out.warnings = std::move(warnings);
  out.chfRatio = core.chfRatio;
  out.chfEvaluable = core.chfEvaluable;
  out.jetChfApplied = core.jetChfApplied;
  out.jetChfMultiplier = core.jetChfMultiplier;
  out.jetChfCapped = core.jetChfCapped;
  out.jetChfFloored = core.jetChfFloored;
  return out;
}

}  // namespace cryo::plate
