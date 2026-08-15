// ============================================================================================
// bath.cpp — E7α bath family closure. 1:1 transliteration of
// src/engine/plate/bath/{fill,closures,couple,outputs,warnings}.ts (see bath.hpp).
//
// A CONTROLLED DUPLICATE of flooded.cpp's wall-field solve with the per-face closure INJECTED
// and the level taken from the cavity-restricted poured-amount fill. Robin/level builders are
// reused from flooded.hpp (buildFloodedRobin / classifySubmerged / floodedZLevel) and the
// free-volume inverse from level.hpp (freeVolumeBelow) READ-ONLY.
//
// Determinism: fixed caps, no chrono/rand; tolerance exits data-deterministic. Warning MESSAGES
// byte-copied from bath/warnings.ts (toFixed/toExponential mirror JS, copied from flooded.cpp).
// ============================================================================================
#include "bath.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <unordered_set>

#include "bath_fluids.hpp"                       // E7ε registry: floors, verdict, envelope constants
#include "cryo/plate/channels/correlations.hpp"  // cooperPoolH, zuberCHF, rayleigh, churchillChu…
#include "cryo/plate/channels/satTable.hpp"      // SatInterp / SatSample
#include "flooded.hpp"                           // buildFloodedRobin, classifySubmerged, floodedZLevel
#include "level.hpp"                             // FreeVolumeProfile, freeVolumeBelow, LEVEL_BISECT_TOL
#include "tec.hpp"                               // E7γ TecFold (folded-TEC seam)

namespace cryo::plate {

namespace {

namespace cc = cryo::conduction;
using cryo::SimWarning;
using cryo::WarningSeverity;

// --- per-family relaxation + tolerances (mirror bath/couple.ts) -----------------------------
constexpr double PICARD_OMEGA_NUCLEATE = 0.4;
constexpr double PICARD_OMEGA_NATURAL = 1.0;
constexpr double SAFEGUARD_OMEGA = 0.25;
constexpr double W_TOL_K = 0.05;
constexpr double Q_TOL_REL = 0.01;
constexpr double LADDER_TOL = 1e-5;
constexpr double FINAL_TOL = 1e-6;

// Cooper (1984) fitted envelope (reused from flooded for the LN2 pool). The LOW-pr bound moved to
// COOPER_PR_FLOOR (bath_fluids.hpp) + BATH_LOWPR_COOPER at ε; HIGH-pr + molar-mass stay here.
constexpr double COOPER_PR_HI = 0.9;
constexpr double COOPER_M_LO = 2;
constexpr double COOPER_M_HI = 200;

constexpr double INF = std::numeric_limits<double>::infinity();

// BATH_WARNING_CODES (kept in exact sync with warnings.ts / warnings_registry.cpp).
constexpr const char* BATH_TABLE_MISSING = "BATH_TABLE_MISSING";
constexpr const char* BATH_POURED_AMBIGUOUS = "BATH_POURED_AMBIGUOUS";
constexpr const char* BATH_EMPTY = "BATH_EMPTY";
constexpr const char* BATH_OVERFILLED = "BATH_OVERFILLED";
constexpr const char* BATH_NO_SUBMERGED = "BATH_NO_SUBMERGED";
constexpr const char* BATH_OUTER_NOT_CONVERGED = "BATH_OUTER_NOT_CONVERGED";
constexpr const char* BATH_CHF_MARGIN = "BATH_CHF_MARGIN";
constexpr const char* BATH_FILM_BOILING_RISK = "BATH_FILM_BOILING_RISK";
constexpr const char* BATH_OPEN_ATMOSPHERE = "BATH_OPEN_ATMOSPHERE";
constexpr const char* BATH_SLURRY_UNCERTAINTY = "BATH_SLURRY_UNCERTAINTY";
constexpr const char* BATH_IPA_PROPS_RANGE = "BATH_IPA_PROPS_RANGE";
constexpr const char* COOPER_RANGE = "COOPER_RANGE";
// E7ε loop discriminant + pressure semantics + fluid floors.
constexpr const char* BATH_CONDENSER_ASSUMED = "BATH_CONDENSER_ASSUMED";
constexpr const char* BATH_SUBAMBIENT_PUMPED = "BATH_SUBAMBIENT_PUMPED";
constexpr const char* BATH_PRESSURIZED = "BATH_PRESSURIZED";
constexpr const char* BATH_LOOP_INVALID = "BATH_LOOP_INVALID";
constexpr const char* BATH_LOWPR_COOPER = "BATH_LOWPR_COOPER";
constexpr const char* BATH_BELOW_FLUID_FLOOR = "BATH_BELOW_FLUID_FLOOR";
constexpr const char* BATH_NEAR_FLUID_FLOOR = "BATH_NEAR_FLUID_FLOOR";

// JS Number.prototype.toFixed / toExponential (byte-copied from flooded.cpp — see the long
// note there on the half-away-from-zero tie handling and the minimum-width exponent).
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

std::string toExponential(double v, int digits) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*e", digits, v);
  std::string s = buf;
  const std::size_t e = s.find('e');
  if (e != std::string::npos && e + 2 < s.size()) {
    std::size_t d = e + 2;
    std::size_t nz = d;
    while (nz + 1 < s.size() && s[nz] == '0') ++nz;
    if (nz > d) s.erase(d, nz - d);
  }
  return s;
}

// --- warnings.ts factories (byte-pinned) -----------------------------------------------------

SimWarning bathTableMissing(const std::string& fluid) {
  return {BATH_TABLE_MISSING, WarningSeverity::Critical,
          "bath needs a fluid property table — the " + fluid +
              " saturation/liquid table is unavailable"};
}
SimWarning bathPouredAmbiguous() {
  return {BATH_POURED_AMBIGUOUS, WarningSeverity::Info,
          "bath poured amount gives both a volume and a mass — using the volume"};
}
SimWarning bathEmpty() {
  return {BATH_EMPTY, WarningSeverity::Critical,
          "bath poured amount is zero — no liquid in the pot (level 0)"};
}
SimWarning bathOverfilled() {
  return {BATH_OVERFILLED, WarningSeverity::Warning,
          "bath poured amount exceeds the interior cavity free volume — filled to the brim (level 1)"};
}
SimWarning bathNoSubmerged() {
  return {BATH_NO_SUBMERGED, WarningSeverity::Critical,
          "bath: the poured amount leaves no submerged faces and the vapor space is adiabatic — "
          "nothing to solve"};
}
SimWarning bathChfMargin(const std::string& label, double ratio) {
  const WarningSeverity severity =
      ratio >= 1.0 ? WarningSeverity::Critical : WarningSeverity::Warning;
  return {BATH_CHF_MARGIN, severity,
          label + ": peak pool flux is " + toFixed(ratio * 100, 2) +
              "% of Zuber CHF — film-boiling / dryout risk (threshold check, not a prediction)"};
}
SimWarning bathFilmBoilingRisk(const std::string& label, double peakSuperheatK, double thresholdK) {
  return {BATH_FILM_BOILING_RISK, WarningSeverity::Warning,
          label + ": peak wall superheat " + toFixed(peakSuperheatK, 1) +
              " K exceeds the nucleate-boiling validity threshold (~" + toFixed(thresholdK, 0) +
              " K) — the pool is likely in film/transition boiling, which E7 does not model; the "
              "reported h is an over-extrapolation."};
}
SimWarning bathOpenAtmosphere(const std::string& label) {
  return {BATH_OPEN_ATMOSPHERE, WarningSeverity::Info,
          label +
              " is open to atmosphere: the vapor space is adiabatic and boil-off leaves the "
              "system — time-to-dry is a quasi-static snapshot, not a burn-time countdown."};
}
SimWarning bathSlurryUncertainty() {
  return {BATH_SLURRY_UNCERTAINTY, WarningSeverity::Info,
          "dry-ice/IPA slurry: the bath temperature (default 194.7 K, the CO₂ sublimation point) "
          "is an idealization — a real crushed-dry-ice slurry sits slightly warmer and is "
          "spatially non-uniform; the tabulated properties carry that uncertainty."};
}
SimWarning bathIpaPropsRange() {
  return {BATH_IPA_PROPS_RANGE, WarningSeverity::Info,
          "dry-ice/IPA bath: a film temperature left the tabulated IPA liquid band (~184-300 K) — "
          "the natural-convection properties there are edge-clamped extrapolations, not tabulated "
          "values."};
}

// --- E7ε factories (byte-pinned twins of bath/warnings.ts) -----------------------------------

SimWarning bathCondenserAssumed() {
  return {BATH_CONDENSER_ASSUMED, WarningSeverity::Info,
          "closed loop: an ideal condenser returns the vapor as saturated condensate at pool "
          "pressure — condenser duty equals pool duty by definition; the boil-off rate is the "
          "vapor-generation rate, and there is no time-to-dry (the loop does not deplete)."};
}
SimWarning bathSubambientPumped(double pressurePa) {
  return {BATH_SUBAMBIENT_PUMPED, WarningSeverity::Info,
          "sub-ambient pot (" + toFixed(pressurePa / 1000, 2) +
              " kPa): a sealed, pump-evacuated pool — boil-off leaves through the vacuum pump. The "
              "pressure is a quasi-static boundary; pump capacity is not modeled."};
}
SimWarning bathPressurized(double pressurePa) {
  return {BATH_PRESSURIZED, WarningSeverity::Info,
          "pressurized pot (" + toFixed(pressurePa / 1000, 2) +
              " kPa): a sealed vessel above atmospheric pressure — the saturation state follows the "
              "elevated pressure."};
}
SimWarning bathLoopInvalid() {
  return {BATH_LOOP_INVALID, WarningSeverity::Critical,
          "bath: a closed loop is only valid for a nucleate-pool (boiling) bath — a "
          "natural-convection slurry bath has no vapor loop to close; the bath is not solved."};
}
SimWarning bathLowPrCooper(double pr, double floor) {
  return {BATH_LOWPR_COOPER, WarningSeverity::Warning,
          "nucleate pool: reduced pressure pr = " + toExponential(pr, 2) +
              " is below the Cooper correlation floor (" + toExponential(floor, 2) +
              ") — the boiling coefficient is an extrapolation below the fitted database and is "
              "reported as such."};
}
SimWarning bathBelowFluidFloor(const std::string& fluid, double pressurePa, double floorPa) {
  return {BATH_BELOW_FLUID_FLOOR, WarningSeverity::Critical,
          "bath: pressure " + toFixed(pressurePa / 1000, 3) + " kPa is below the " + fluid +
              " floor (" + toFixed(floorPa / 1000, 3) +
              " kPa — freezing / end of tabulated data); the bath is not solved."};
}
SimWarning bathNearFluidFloor(const std::string& fluid, double pressurePa, double floorPa,
                              bool usesTable) {
  // A table fluid's floor is the cited-band low, not a triple point (Novec 649 freezes ~165 K, far
  // below any in-band state), so "near freezing" is physically wrong for it (review physics#3).
  const std::string edge =
      usesTable ? "the low end of the tabulated band" : "freezing / the edge of the tabulated data";
  return {BATH_NEAR_FLUID_FLOOR, WarningSeverity::Info,
          "bath: pressure " + toFixed(pressurePa / 1000, 3) + " kPa is close to the " + fluid +
              " floor (" + toFixed(floorPa / 1000, 3) + " kPa) — the pool is near " + edge + "."};
}

// --- fill.ts ---------------------------------------------------------------------------------

/// Interior-cavity free-volume profile: per layer k, V_k = (VOID_INTERNAL count)·dx³ (D-E7-3/18).
FreeVolumeProfile buildCavityFreeVolumeProfile(int64_t nx, int64_t ny, double dx,
                                               const std::vector<uint8_t>& cls, int64_t kminSolid,
                                               int64_t kmaxSolid) {
  const int64_t nxny = nx * ny;
  const double cellVolume = dx * dx * dx;
  FreeVolumeProfile p;
  p.kminSolid = kminSolid;
  p.kmaxSolid = kmaxSolid;
  p.dx = dx;
  p.layerFreeVolume.assign(static_cast<std::size_t>(kmaxSolid - kminSolid + 1), 0.0);
  double total = 0;
  for (int64_t k = kminSolid; k <= kmaxSolid; ++k) {
    int64_t internalCount = 0;
    for (int64_t c = k * nxny; c < (k + 1) * nxny; ++c) {
      if (cls[static_cast<std::size_t>(c)] == cc::VOID_INTERNAL) internalCount++;
    }
    const double v = static_cast<double>(internalCount) * cellVolume;
    p.layerFreeVolume[static_cast<std::size_t>(k - kminSolid)] = v;
    total += v;
  }
  p.totalFreeVolume = total;
  return p;
}

enum class FillEdge { None, Empty, Overfilled };

struct PouredResolution {
  double volumeM3{0};
  double massKg{0};
  bool ambiguous{false};
};

/// Resolve the discriminated poured choice to a volume AND a mass at the bath liquid density
/// (D-E7-3 / D-E7-3a). volumeM3 wins when both are present (ambiguous set); a mass converts by
/// V = m/ρ. Neither/non-positive ⇒ volume 0. ρ ≤ 0 ⇒ mass cannot convert (volume 0).
PouredResolution resolvePouredVolume(const cryo::BathPoured& poured, double rhoLiq) {
  const bool hasVol = poured.volumeM3.has_value() && *poured.volumeM3 > 0;
  const bool hasMass = poured.massKg.has_value() && *poured.massKg > 0;
  const bool ambiguous = hasVol && hasMass;
  if (hasVol) {
    const double volumeM3 = *poured.volumeM3;
    return {volumeM3, rhoLiq > 0 ? volumeM3 * rhoLiq : 0, ambiguous};
  }
  if (hasMass && rhoLiq > 0) {
    const double massKg = *poured.massKg;
    return {massKg / rhoLiq, massKg, ambiguous};
  }
  return {0, 0, ambiguous};
}

struct BathLevelResult {
  double levelFraction{0};
  FillEdge edge{FillEdge::None};
};

/// Smallest L with freeVolumeBelow(profile, L) = V_pour by monotone bisection on [0,1]. Pinned
/// edges: V_pour ≤ 0 ⇒ level 0 (Empty); V_pour ≥ totalFree ⇒ level 1 (Overfilled).
BathLevelResult solveBathLevel(const FreeVolumeProfile& profile, double vPour) {
  const double vTotal = profile.totalFreeVolume;
  if (!(vPour > 0) || !(vTotal > 0)) return {0, FillEdge::Empty};
  if (vPour >= vTotal) return {1, FillEdge::Overfilled};
  double lo = 0;
  double hi = 1;
  while (hi - lo > LEVEL_BISECT_TOL) {
    const double mid = 0.5 * (lo + hi);
    if (freeVolumeBelow(profile, mid) - vPour >= 0) hi = mid;
    else lo = mid;
  }
  return {0.5 * (lo + hi), FillEdge::None};
}

// --- couple.ts helpers -----------------------------------------------------------------------

/// A closure-pluggable per-face h map (mirror of the web BathClosure).
struct BathClosure {
  double TfluidRef{0};
  /// nullptr ⇒ bootstrap (uniform seed), else the exact per-face closure at the lagged field.
  std::function<std::vector<double>(const std::vector<double>*)> h;
};

/// One evaluation of the fixed-point map G (mirror of the web Evaluation).
struct Evaluation {
  std::vector<double> wNext;
  cc::ConductionSolution sol;
  std::vector<cc::RobinFace> robin;
  std::vector<double> h;
  double Q{0};
  double qRes{INF};
  double fNorm{INF};
};

/// Horizontal characteristic length A_s/P from the submerged HORIZONTAL faces (dir 4/5), D-E7-6:
/// L_c = (|footprint|·dx²)/(edges·dx) — plate-scale, NOT a per-voxel dx² face. 0 when empty.
double horizontalCharacteristicLength(int64_t nx, int64_t ny, double dx,
                                      const std::vector<int64_t>& wetted,
                                      const std::vector<int64_t>& dir,
                                      const std::vector<uint8_t>& sub) {
  const int64_t nxny = nx * ny;
  std::unordered_set<int64_t> footprint;
  for (std::size_t i = 0; i < wetted.size(); ++i) {
    if (sub[i] != 1) continue;
    if (dir[i] != 4 && dir[i] != 5) continue;
    const int64_t c = wetted[i];
    footprint.insert(c % nxny);  // z-independent column index
  }
  if (footprint.empty()) return 0;
  int64_t edges = 0;
  for (const int64_t col : footprint) {
    const int64_t ci = col % nx;
    const int64_t cj = (col - ci) / nx;
    if (ci == 0 || footprint.find(col - 1) == footprint.end()) edges++;
    if (ci == nx - 1 || footprint.find(col + 1) == footprint.end()) edges++;
    if (cj == 0 || footprint.find(col - nx) == footprint.end()) edges++;
    if (cj == ny - 1 || footprint.find(col + nx) == footprint.end()) edges++;
  }
  if (edges == 0) return 0;
  return (static_cast<double>(footprint.size()) * dx * dx) / (static_cast<double>(edges) * dx);
}

/// Bath provenance (D-E7-15): the E7 bath engine versions ITSELF here (result.provenance), NEVER
/// in the shared golden engine block. Residuals clamped finite (bootstrap fNorm = ∞ → 0) or the
/// canonicalizer throws.
cryo::ResultProvenance bathProvenance(int evals, bool converged, const Evaluation& accepted,
                                      const cc::ConductionSolution& sol,
                                      const cryo::PlateSimInput& input) {
  const double outerRes = std::isfinite(accepted.fNorm) ? accepted.fNorm : 0;
  const double cgRes = std::isfinite(sol.residual) ? sol.residual : 0;
  cryo::ResultProvenance provenance;
  provenance.backend = cryo::Backend::Native;
  provenance.precisionF64 = true;
  provenance.deterministicByte = true;
  provenance.engineVersion = cryo::E7_BATH_ENGINE_VERSION;
  provenance.audits = {
      {cryo::AuditLevel::OuterCHT, evals, BATH_MAX_OUTER, outerRes, converged},
      {cryo::AuditLevel::Cg, static_cast<int>(sol.iterations), input.maxIterations.value_or(5000),
       cgRes, sol.ok}};
  return provenance;
}

}  // namespace

// Exposed (bath.hpp) for the parity message test — see the anon-namespace factories above for the
// rest. Defined here in cryo::plate so it has external linkage; it still reaches the anon-namespace
// toExponential/BATH_OUTER_NOT_CONVERGED of this TU by ordinary lookup.
cryo::SimWarning bathOuterNotConverged(double fNormK, int iterations) {
  return {BATH_OUTER_NOT_CONVERGED, cryo::WarningSeverity::Warning,
          "bath: outer CHT loop did not converge after " + std::to_string(iterations) +
              " iterations (wall-field residual " + toExponential(fNormK, 2) +
              " K) — reporting the best-iterate fallback rather than a converged solution."};
}

// --------------------------------------------------------------------------------------------
// couple.ts — runBath
// --------------------------------------------------------------------------------------------

BathOutcome runBath(const BathArgs& args) {
  const cryo::PlateSimInput& input = args.input;
  const VoxelGrid& grid = args.grid;
  const std::vector<uint8_t>& cls = args.cls;
  const cc::BoundaryFaces& faces = args.faces;
  std::vector<SimWarning> warnings;

  auto progress = [&](std::optional<double> pct, const std::string& note) {
    if (args.onProgress) args.onProgress(pct, note);
  };

  BathOutcome out;
  if (!input.bath.has_value()) {
    out.ok = false;
    out.error = "bath spec absent";
    out.warnings = std::move(warnings);
    return out;
  }
  const cryo::BathSpec& bath = *input.bath;

  // E7ε (D-E7-22): a closed vapor loop is valid ONLY for a nucleate-pool bath — refuse
  // closed+naturalConvection (BATH_LOOP_INVALID, critical). Absent loop ⇒ Open ⇒ never trips.
  const bool loopClosed = bath.loop.has_value() && *bath.loop == cryo::BathLoop::Closed;
  if (loopClosed && bath.family != cryo::BathFamily::NucleatePool) {
    const SimWarning w = bathLoopInvalid();
    warnings.push_back(w);
    out.ok = false;
    out.error = w.message;
    out.warnings = std::move(warnings);
    return out;
  }

  const int64_t nx = grid.nx, ny = grid.ny, nz = grid.nz;
  const double dx = grid.dx;
  const std::vector<uint8_t>& solid = grid.solid;
  const int64_t nxny = nx * ny;
  const double faceArea = dx * dx;
  const std::vector<int64_t>& wetted = faces.wetted;
  const std::size_t nFaces = wetted.size();

  // Conduction engine: caller-supplied backend, else a fresh CPU-f64 backend.
  std::unique_ptr<cc::ConductionBackend> ownedBackend;
  cc::ConductionBackend* backend = args.backend;
  if (backend == nullptr) {
    ownedBackend = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    backend = ownedBackend.get();
  }

  // --- solid z-extent (mirrors flooded) ------------------------------------------------------
  const auto layerHasSolid = [&](int64_t k) -> bool {
    for (int64_t c = k * nxny; c < (k + 1) * nxny; ++c) {
      if (solid[static_cast<std::size_t>(c)] == 1) return true;
    }
    return false;
  };
  int64_t kminSolid = 0;
  for (int64_t k = 0; k < nz; ++k) {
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

  // --- pool state + liquid density (family-specific) -----------------------------------------
  const cryo::BathFamily family = bath.family;
  double TfluidRef = 0;
  double rhoLiq = 0;
  // nucleatePool raw data:
  double Tsat = 0, hfg = 0, pr = 0, molarG = 0, satRhoF = 0, satRhoG = 0, satSigma = 0;
  double poolPressurePa = 0;  // E7ε: pool pressure (decoration matrix input)
  // naturalConvection:
  double Tbath = 0;
  const BathLiquidProps* naturalProps = nullptr;

  if (family == cryo::BathFamily::NucleatePool) {
    if (!args.table.has_value()) {
      const SimWarning w = bathTableMissing(bath.fluid);
      warnings.push_back(w);
      out.ok = false;
      out.error = w.message;
      out.warnings = std::move(warnings);
      return out;
    }
    const double P = bath.pressure.value_or(BATH_DEFAULT_PRESSURE);
    poolPressurePa = P;
    // E7ε (D-E7-24 rev): per-fluid pressure floor. Below the triple-point / cited-band floor the
    // liquid would freeze / the data ends — REFUSE (BATH_BELOW_FLUID_FLOOR, critical). Within a
    // named margin above it, caveat (BATH_NEAR_FLUID_FLOOR, info).
    const BathFloorVerdict floorVerdict = bathPressureFloorVerdict(bath.fluid, P);
    if (floorVerdict == BathFloorVerdict::Below) {
      const SimWarning w = bathBelowFluidFloor(bath.fluid, P, bathFluidFloorPa(bath.fluid));
      warnings.push_back(w);
      out.ok = false;
      out.error = w.message;
      out.warnings = std::move(warnings);
      return out;
    }
    if (floorVerdict == BathFloorVerdict::Near) {
      warnings.push_back(bathNearFluidFloor(bath.fluid, P, bathFluidFloorPa(bath.fluid),
                                            bathFluidUsesTable(bath.fluid)));
    }
    SatInterp interp(*args.table);
    const SatSample sat = interp.at(P);
    Tsat = sat.Tdew;
    hfg = sat.hfg;
    pr = P / args.table->Pcrit;
    molarG = args.table->molarMass * 1000.0;  // SatTable stores kg/mol; Cooper needs g/mol.
    satRhoF = sat.rhoF;
    satRhoG = sat.rhoG;
    satSigma = sat.sigma;
    rhoLiq = sat.rhoF;
    TfluidRef = Tsat;
  } else {
    if (!args.naturalProps.has_value()) {
      const SimWarning w = bathTableMissing(bath.fluid);
      warnings.push_back(w);
      out.ok = false;
      out.error = w.message;
      out.warnings = std::move(warnings);
      return out;
    }
    naturalProps = &(*args.naturalProps);
    Tbath = bath.bathTemp.value_or(BATH_DEFAULT_TBATH);
    rhoLiq = naturalProps->at(Tbath).rho;
    TfluidRef = Tbath;
  }

  // --- poured amount → fill level on the interior-cavity profile (D-E7-3) ---------------------
  const PouredResolution poured = resolvePouredVolume(bath.poured, rhoLiq);
  if (poured.ambiguous) warnings.push_back(bathPouredAmbiguous());
  const FreeVolumeProfile profile =
      buildCavityFreeVolumeProfile(nx, ny, dx, cls, kminSolid, kmaxSolid);
  const BathLevelResult level = solveBathLevel(profile, poured.volumeM3);
  if (level.edge == FillEdge::Empty) warnings.push_back(bathEmpty());
  else if (level.edge == FillEdge::Overfilled) warnings.push_back(bathOverfilled());
  const double levelFraction = level.levelFraction;
  const double zLevel = floodedZLevel(kminSolid, kmaxSolid, dx, levelFraction);
  const double levelHeightM = zLevel;

  // --- submerged interior faces --------------------------------------------------------------
  const std::vector<uint8_t> sub = classifySubmerged(nx, ny, dx, wetted, zLevel);
  int64_t nSubmerged = 0;
  for (std::size_t i = 0; i < nFaces; ++i) {
    if (sub[i] == 1) nSubmerged++;
  }
  const double submergedArea = static_cast<double>(nSubmerged) * faceArea;
  const double mPoured = poured.massKg;

  // Minimal readouts for a hard-failed bootstrap solve (no usable field to diagnose).
  const auto baseReadouts = [&]() -> BathSolveReadouts {
    BathSolveReadouts r;
    r.family = family;
    r.levelFraction = levelFraction;
    r.levelHeightM = levelHeightM;
    r.submergedArea = submergedArea;
    r.poolDuty = 0;
    r.mPoured = mPoured;
    r.rhoLiq = rhoLiq;
    r.fluid = bath.fluid;
    if (family == cryo::BathFamily::NucleatePool) {
      r.Tsat = Tsat;
      r.hfg = hfg;
    } else {
      r.Tbath = Tbath;
    }
    return r;
  };

  if (nSubmerged == 0) {
    const SimWarning w = bathNoSubmerged();
    warnings.push_back(w);
    out.ok = false;
    out.error = w.message;
    out.warnings = std::move(warnings);
    return out;
  }

  // --- Cooper-envelope advisory (nucleatePool only, reused code) ------------------------------
  // E7ε (D-E7-24 rev): the LOW-pr branch moved to BATH_LOWPR_COOPER (in the decoration); the
  // HIGH-pr + molar-mass branches stay here (the latter is the Novec 649 M ≈ 316 g/mol caveat).
  if (family == cryo::BathFamily::NucleatePool &&
      (pr > COOPER_PR_HI || molarG < COOPER_M_LO || molarG > COOPER_M_HI)) {
    // Inlined (mirror bath/couple.ts) — same code + message as flooded's cooperRange(), duplicated
    // here so the bath module stays a self-contained controlled duplicate (D-E7-2).
    // ε dropped the pr < 0.001 branch (now BATH_LOWPR_COOPER); the message must not advertise the
    // removed "0.001-" low bound (review parity#3).
    warnings.push_back({COOPER_RANGE, WarningSeverity::Info,
                        "pool state outside the Cooper envelope (pr up to 0.9, M 2-200 g/mol — a "
                        "low-pr pool is flagged separately as BATH_LOWPR_COOPER) — extrapolated"});
  }

  // --- closure (per-family, D-E7-2/D-E7-6) ---------------------------------------------------
  BathClosure closure;
  if (family == cryo::BathFamily::NucleatePool) {
    // K = 55·pr^0.12·(−log10 pr)^−0.55·M^−0.5, reused from cooperPoolH at q = 1 (1^0.67 = 1).
    const double K = cooperPoolH(pr, molarG, 1);
    const double appliedPower = args.appliedPower;
    closure.TfluidRef = Tsat;
    closure.h = [nFaces, &sub, K, Tsat, appliedPower, nSubmerged, faceArea, pr, molarG](
                    const std::vector<double>* w) -> std::vector<double> {
      std::vector<double> h(nFaces, 0.0);
      if (w == nullptr) {
        const double qpp0 =
            std::max(0.0, appliedPower) / (static_cast<double>(nSubmerged) * faceArea);
        const double h0 = cooperPoolH(pr, molarG, qpp0);
        for (std::size_t i = 0; i < nFaces; ++i) {
          if (sub[i] == 1) h[i] = h0;
        }
        return h;
      }
      for (std::size_t i = 0; i < nFaces; ++i) {
        if (sub[i] != 1) continue;
        const double dT = (*w)[i] - Tsat;
        if (dT > 0) {
          const double q = std::pow(K * dT, 1 / 0.33);
          h[i] = q / dT;
        }
      }
      return h;
    };
  } else {
    // Vertical Churchill-Chu L_c origins at the CAVITY FLOOR — the interior void's lowest wetted z
    // — NOT the pot's exterior base (kminSolid·dx). The solid below the cavity floor is not a
    // wetted vertical plate, so seating L there overstates the vertical L_c and biases Rjc high
    // (rev. 2026-07-16 post-α-review, physics#1 / D-E7-6). kFloorCavity = the lowest layer holding
    // an interior VOID_INTERNAL cell (same interior-cavity scan as buildCavityFreeVolumeProfile).
    int64_t kFloorCavity = kmaxSolid;
    for (int64_t k = kminSolid; k <= kmaxSolid; ++k) {
      bool hasInternal = false;
      for (int64_t c = k * nxny; c < (k + 1) * nxny; ++c) {
        if (cls[static_cast<std::size_t>(c)] == cc::VOID_INTERNAL) {
          hasInternal = true;
          break;
        }
      }
      if (hasInternal) {
        kFloorCavity = k;
        break;
      }
    }
    const double zBottom = static_cast<double>(kFloorCavity) * dx;
    const double Lvertical = zLevel - zBottom;
    const double Lhorizontal = horizontalCharacteristicLength(nx, ny, dx, wetted, faces.dir, sub);
    const std::vector<int64_t>& dirArr = faces.dir;
    const BathLiquidProps* props = naturalProps;
    closure.TfluidRef = Tbath;
    closure.h = [nFaces, &sub, &dirArr, props, Tbath, Lvertical, Lhorizontal](
                    const std::vector<double>* w) -> std::vector<double> {
      std::vector<double> h(nFaces, 0.0);
      const double bootstrapT = Tbath + BATH_NAT_BOOTSTRAP_DT;
      const auto faceH = [&](double wallT, int64_t dir) -> double {
        const double dT = wallT - Tbath;
        if (!(dT > 0)) return 0;
        const double Lc = dir <= 3 ? Lvertical : Lhorizontal;
        if (!(Lc > 0)) return 0;
        const double Tf = 0.5 * (wallT + Tbath);
        const BathLiquidState p = props->at(Tf);
        if (!(p.rho > 0) || !(p.mu > 0) || !(p.k > 0)) return 0;
        const double nu = p.mu / p.rho;
        const double Pr = (p.mu * p.cp) / p.k;
        const double Ra = rayleigh(p.beta, dT, Lc, Pr, nu);
        const double Nu = dir <= 3 ? churchillChuVerticalNu(Ra, Pr) : horizontalPlateNu(Ra, dir == 5);
        return (Nu * p.k) / Lc;
      };
      for (std::size_t i = 0; i < nFaces; ++i) {
        if (sub[i] != 1) continue;
        const double wallT = w == nullptr ? bootstrapT : (*w)[i];
        h[i] = faceH(wallT, dirArr[i]);
      }
      return h;
    };
  }
  const double picardOmega =
      family == cryo::BathFamily::NucleatePool ? PICARD_OMEGA_NUCLEATE : PICARD_OMEGA_NATURAL;

  // --- conduction solve helper ---------------------------------------------------------------
  // E7γ folded TEC (D-E7-13): when args.tecFold is present the TEC rects' Neumann load is re-solved
  // from the latest field each iterate (tecNeumann below), folded into THIS outer loop (no nested
  // loop). Absent ⇒ tecNeumann == args.neumann and the solve is byte-identical.
  std::vector<cc::NeumannSource> tecNeumann =
      args.tecFold != nullptr ? args.tecFold->neumannFor(nullptr) : args.neumann;
  // One frozen mask for every iterate of this Picard loop: it retires the per-iterate mask copy
  // and lets the backend's AssemblyCache match the topology by pointer identity rather than
  // content-scanning the mask on each solve (assemble.cpp topologyMatches).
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
    problem.neumann = tecNeumann;
    problem.tolerance = tolerance;
    problem.maxIterations = input.maxIterations.value_or(5000);
    problem.initialT = cc::freezeField(std::vector<double>(initialT));  // empty ⇒ absent
    return backend->solve(problem, args.threadCount);
  };

  auto buildRobin = [&](const std::vector<double>& hFace) -> std::vector<cc::RobinFace> {
    FloodedRobinArgs ra;
    ra.nx = nx;
    ra.ny = ny;
    ra.dx = dx;
    ra.wetted = &wetted;
    ra.kminSolid = kminSolid;
    ra.kmaxSolid = kmaxSolid;
    ra.floodLevel = levelFraction;
    ra.floodVaporH = 0;  // open pot: vapor space adiabatic (D-E7-4)
    ra.Tsat = TfluidRef;
    ra.hFace = &hFace;
    return buildFloodedRobin(ra);
  };

  // --- one evaluation of G (w == nullptr ⇒ bootstrap) ----------------------------------------
  std::vector<double> prevT;  // empty ⇒ constant-guess warm start (TS undefined)
  double prevQ = 0;
  bool hasPrevQ = false;
  auto evalG = [&](const std::vector<double>* w) -> Evaluation {
    // E7γ folded TEC: advance the relaxed Qh from the PREVIOUS field before this solve, so the wall
    // fNorm reflects the combined wall + TEC-load convergence (one loop). Bootstrap (prevT empty)
    // keeps the die-power Qh initialised above.
    if (args.tecFold != nullptr && !prevT.empty()) tecNeumann = args.tecFold->neumannFor(&prevT);
    Evaluation ev;
    ev.h = closure.h(w);
    ev.robin = buildRobin(ev.h);
    ev.sol = solve(ev.robin, LADDER_TOL, prevT);
    prevT = ev.sol.T;
    ev.wNext.assign(nFaces, 0.0);
    for (std::size_t i = 0; i < nFaces; ++i) {
      if (sub[i] == 1) {
        const double v = ev.sol.T[static_cast<std::size_t>(wetted[i])];
        ev.wNext[i] = std::isfinite(v) ? v : TfluidRef;
      } else {
        ev.wNext[i] = TfluidRef;
      }
    }
    double Q = 0;
    for (std::size_t i = 0; i < nFaces; ++i) {
      if (sub[i] == 1) Q += ev.h[i] * faceArea * (ev.wNext[i] - TfluidRef);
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

  // --- bootstrap + damped Picard fixed point -------------------------------------------------
  progress(26, "bath bootstrap conduction solve");
  int evals = 0;
  Evaluation boot = evalG(nullptr);
  evals++;
  if (!boot.sol.ok && !boot.sol.error.empty()) {
    out.ok = true;
    out.sol = std::move(boot.sol);
    out.robin = std::move(boot.robin);
    out.TfluidRef = TfluidRef;
    out.readouts = baseReadouts();
    out.provenance = bathProvenance(evals, false, boot, out.sol, input);
    out.warnings = std::move(warnings);
    return out;
  }
  std::vector<double> w = boot.wNext;
  Evaluation accepted;
  bool haveAccepted = false;
  Evaluation best;
  bool haveBest = false;
  int growthStreak = 0;
  double prevFNorm = INF;

  while (evals < BATH_MAX_OUTER) {
    progress(30 + std::floor((55.0 * evals) / BATH_MAX_OUTER + 0.5),  // TS Math.round
             "bath outer evaluation " + std::to_string(evals + 1) + "/" +
                 std::to_string(BATH_MAX_OUTER));
    Evaluation ev = evalG(&w);
    evals++;
    if (!haveBest || ev.fNorm < best.fNorm) {
      best = ev;
      haveBest = true;
    }
    if (ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL) {
      accepted = ev;
      haveAccepted = true;
      break;
    }
    if (ev.fNorm > prevFNorm) growthStreak++;
    else growthStreak = 0;
    prevFNorm = ev.fNorm;
    const double omega = growthStreak >= 2 ? SAFEGUARD_OMEGA : picardOmega;
    std::vector<double> wNew(nFaces);
    for (std::size_t i = 0; i < nFaces; ++i) wNew[i] = w[i] + omega * (ev.wNext[i] - w[i]);
    w = std::move(wNew);
    if (growthStreak >= 2) growthStreak = 0;
  }

  const bool converged = haveAccepted;
  if (!haveAccepted) {
    accepted = best;
    haveAccepted = true;
    warnings.push_back(bathOuterNotConverged(accepted.fNorm, evals));
    // E7γ contracts MINOR 3: outer loop CAPPED with the TEC load folded in — emit TEC_NOT_CONVERGED
    // alongside BATH_OUTER_NOT_CONVERGED (the honest "reported Qh may lag the applied load" signal).
    // Distinct from the E0 algebraic TEC_THERMAL_RUNAWAY; never fires on a converged exit (the qRes
    // gate bounds the Qh step). Mirror of bath/couple.ts.
    if (args.tecFold != nullptr) {
      const auto tecW = args.tecFold->notConvergedWarnings();
      warnings.insert(warnings.end(), tecW.begin(), tecW.end());
    }
  }

  // --- final polish solve at 1e-6 with the accepted robin set --------------------------------
  progress(90, "bath final conduction solve");
  cc::ConductionSolution solF =
      solve(accepted.robin, std::min(FINAL_TOL, input.tolerance.value_or(FINAL_TOL)),
            accepted.sol.T);

  // --- post-solve diagnostics: pool duty, peak flux/superheat, Zuber CHF ----------------------
  double peakQpp = 0;
  double QFinal = 0;
  double peakSuperheat = 0;
  bool ipaFilmTOutOfBand = false;
  const bool bandCheck =
      family == cryo::BathFamily::NaturalConvection && naturalProps && naturalProps->inBand;
  for (std::size_t i = 0; i < nFaces; ++i) {
    if (sub[i] != 1) continue;
    const double Tc = solF.T[static_cast<std::size_t>(wetted[i])];
    if (!std::isfinite(Tc)) continue;
    const double qpp = accepted.h[i] * (Tc - TfluidRef);
    QFinal += qpp * faceArea;
    if (qpp > peakQpp) peakQpp = qpp;
    const double superheat = Tc - TfluidRef;
    if (superheat > peakSuperheat) peakSuperheat = superheat;
    if (bandCheck) {
      const double filmT = 0.5 * (Tc + TfluidRef);  // TfluidRef = Tbath for naturalConvection
      if (!naturalProps->inBand(filmT)) ipaFilmTOutOfBand = true;
    }
  }

  BathSolveReadouts readouts;
  readouts.family = family;
  readouts.levelFraction = levelFraction;
  readouts.levelHeightM = levelHeightM;
  readouts.submergedArea = submergedArea;
  readouts.poolDuty = QFinal;
  readouts.mPoured = mPoured;
  readouts.rhoLiq = rhoLiq;
  readouts.fluid = bath.fluid;
  if (family == cryo::BathFamily::NucleatePool) {
    readouts.Tsat = Tsat;
    readouts.hfg = hfg;
    readouts.peakWallSuperheat = peakSuperheat;
    readouts.peakQpp = peakQpp;
    const double qCHF = zuberCHF(satRhoF, satRhoG, hfg, satSigma);
    readouts.qCHF = (std::isfinite(qCHF) && qCHF > 0) ? qCHF : 0;
    // E7ε: pressure-semantics + loop decoration inputs (D-E7-22/24 rev).
    readouts.pressurePa = poolPressurePa;
    readouts.pr = pr;
    readouts.loopClosed = loopClosed;
  } else {
    readouts.Tbath = Tbath;
    if (ipaFilmTOutOfBand) readouts.ipaFilmTOutOfBand = true;
  }

  out.ok = true;
  out.sol = std::move(solF);
  out.robin = accepted.robin;
  out.TfluidRef = TfluidRef;
  out.readouts = std::move(readouts);
  out.provenance = bathProvenance(evals, converged, accepted, out.sol, input);
  out.warnings = std::move(warnings);
  return out;
}

// --------------------------------------------------------------------------------------------
// outputs.ts — decorateBathResult
// --------------------------------------------------------------------------------------------

BathDecoration decorateBathResult(const BathSolveReadouts& r) {
  BathDecoration dec;
  cryo::BathResult& result = dec.result;
  result.family = r.family;
  result.levelFraction = r.levelFraction;
  result.levelHeightM = r.levelHeightM;
  result.submergedArea = r.submergedArea;
  result.poolDuty = r.poolDuty;

  if (r.family == cryo::BathFamily::NaturalConvection) {
    if (r.Tbath.has_value() && std::isfinite(*r.Tbath)) result.Tbath = *r.Tbath;
    if (r.ipaFilmTOutOfBand) dec.warnings.push_back(bathIpaPropsRange());
    dec.warnings.push_back(bathSlurryUncertainty());
    return dec;
  }

  // nucleatePool: the D-E7-24-rev loop + pressure-semantics matrix REPLACES the α unconditional
  // open-atmosphere emission. Exactly ONE caveat in the α slot (position preserved so the pre-ε
  // goldens, open @ 101325 Pa, stay byte-identical).
  const bool closed = r.loopClosed;
  const double P = r.pressurePa.value_or(BATH_DEFAULT_PRESSURE);
  // Per-fluid vessel label so the caveats name the actual fluid (review physics#1). Nitrogen ⇒
  // "LN2 pot" (byte-preserves the pre-ε goldens); fluid-less ⇒ "nucleate pool".
  const std::string label = bathFluidLabel(r.fluid);
  if (closed) {
    dec.warnings.push_back(bathCondenserAssumed());
  } else if (P >= BATH_OPEN_ATM_P_LO && P <= BATH_OPEN_ATM_P_HI) {
    dec.warnings.push_back(bathOpenAtmosphere(label));
  } else if (P < BATH_OPEN_ATM_P_LO) {
    dec.warnings.push_back(bathSubambientPumped(P));
  } else {
    dec.warnings.push_back(bathPressurized(P));  // P > BATH_OPEN_ATM_P_HI
  }
  // Correlation-envelope floor (D-E7-24 rev): pr below the Cooper fitted database.
  if (r.pr.has_value() && *r.pr < COOPER_PR_FLOOR) {
    dec.warnings.push_back(bathLowPrCooper(*r.pr, COOPER_PR_FLOOR));
  }

  if (r.peakWallSuperheat.has_value() && std::isfinite(*r.peakWallSuperheat)) {
    result.peakWallSuperheat = *r.peakWallSuperheat;
    const double filmThresholdK = bathFilmBoilingSuperheatK(r.fluid, BATH_FILM_BOILING_SUPERHEAT_K);
    if (*r.peakWallSuperheat > filmThresholdK) {
      dec.warnings.push_back(bathFilmBoilingRisk(label, *r.peakWallSuperheat, filmThresholdK));
    }
  }

  // Boil-off (kg/s + L/h) anchored to the polished pool duty (D-E7-7). For a CLOSED loop these are
  // kept but reinterpreted as the vapor-generation rate, and time-to-dry is ABSENT (D-E7-22).
  if (r.hfg.has_value() && *r.hfg > 0) {
    const double mdotBoil = r.poolDuty / *r.hfg;
    if (std::isfinite(mdotBoil)) {
      result.boiloffKgS = mdotBoil;
      if (r.rhoLiq > 0) {
        const double boiloffLh = (mdotBoil / r.rhoLiq) * 1000 * 3600;
        if (std::isfinite(boiloffLh)) result.boiloffLh = boiloffLh;
      }
      if (!closed) {
        const double timeToDryS = r.mPoured / mdotBoil;
        if (std::isfinite(timeToDryS)) result.timeToDryS = timeToDryS;
      }
    }
  }

  // CHF margin (peak pool flux / Zuber CHF); non-finite when CHF unavailable (D-E7-21).
  // qCHF = 0 for Novec 649 (no σ in this CoolProp build ⇒ Zuber CHF unavailable) ⇒ chfRatio is
  // ABSENT on a Novec result while present on Water/Nitrogen — deliberate, not an omission bug.
  if (r.peakQpp.has_value() && r.qCHF.has_value() && *r.qCHF > 0) {
    const double chfRatio = *r.peakQpp / *r.qCHF;
    if (std::isfinite(chfRatio)) {
      result.chfRatio = chfRatio;
      if (chfRatio >= BATH_CHF_WARN_RATIO) dec.warnings.push_back(bathChfMargin(label, chfRatio));
    }
  }

  return dec;
}

}  // namespace cryo::plate
