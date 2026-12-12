// ============================================================================================
// transient_cli.cpp — E9/α headless transient march (see transient_cli.hpp).
// ============================================================================================
#include "transient_cli.hpp"
#include "plate_e2e_cli.hpp"  // runTransientCancelProbe (E19 run window, ruling 41)

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "bath_fluids.hpp"  // cryo::plate::bathFluidUsesTable
#include "cli_options.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/app/host_memory.hpp"  // E19 no-cap: the per-run host memory budget
#include "cryo/app/plate_material.hpp"  // E9 (D-E9-6) catalog resolution at the transient seam
#include "cryo/conduction.hpp"
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"        // generateSamplePlate
#include "cryo/plate/transient.hpp"   // TransientInput/TransientSpec/runTransient/remarch
#include "plate_import.hpp"           // importStlIntoApp
#include "plate_cli_json.hpp"
#include "solver_thread.hpp"          // preparePlateRun (CoolProp-gated pool seed table)

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/props.hpp"
#include "transient_pool_context.hpp"  // E9/β: the SHARED dynamic-pool run-context builder
#endif

// cryo_test_support is linked ONLY under CRYO_BUILD_TESTS AND CRYO_BUILD_COOLPROP (see
// apps/cryostudio/CMakeLists.txt), so this include — and everything in the golden-family gate
// that speaks ct:: — must be guarded or the app stops compiling COOLPROP-off (D-E3-5). Same
// posture as cycle_cli.cpp's --check-golden arm.
#ifdef CRYO_HAVE_TEST_SUPPORT
#include "golden.hpp"  // cryo_test_support: ownership ledger + fixture loaders
#endif

namespace cryostudio {
namespace {

// FNV-1a 64-bit over the raw bytes of a f64 field — a stable, deterministic per-frame hash. Byte
// equality of the hash ⇔ byte equality of the field, so the byte-replay gate can compare fields
// compactly (a full-field dump would bloat the artifact 600k×).
// E17 1C.1: the basis below is the TRUNCATED 1469598103934665603, not FNV's 14695981039346656037.
// It is pinned by the byte-replay goldens (here and in the gamma-regime hash further down), so do
// NOT switch these sites to fnv1a64.hpp — that would move every pinned "hash" value.
std::string fieldHash(const std::vector<double>& field) {
  uint64_t h = 1469598103934665603ULL;
  const auto* p = reinterpret_cast<const unsigned char*>(field.data());
  const std::size_t n = field.size() * sizeof(double);
  for (std::size_t i = 0; i < n; ++i) {
    h ^= p[i];
    h *= 1099511628211ULL;
  }
  char buf[19];
  std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
  return std::string(buf);
}

// Deterministic probe sample of a field at n evenly-spaced indices. NaN (voids/excluded) rides
// through — nlohmann serializes it to null (the canonical-JSON rule the goldens use).
nlohmann::json probeCells(const std::vector<double>& field, int n) {
  nlohmann::json out = nlohmann::json::array();
  if (field.empty() || n <= 0) return out;
  for (int i = 0; i < n; ++i) {
    const std::size_t idx = n > 1 ? (static_cast<std::size_t>(i) * (field.size() - 1)) /
                                        static_cast<std::size_t>(n - 1)
                                  : 0;
    out.push_back(field[idx]);
  }
  return out;
}

// Canonical dump: scalar series + derived readouts + per-source Tj + per-frame hashes/probes.
// Canonical-JSON discipline: absent optional ⇒ key absent; NaN ⇒ null (nlohmann default).
nlohmann::json canonicalTransientResultJson(const cryo::plate::TransientResult& r) {
  using nlohmann::json;
  auto series = [](const std::vector<double>& v) {
    json a = json::array();
    for (double x : v) a.push_back(x);  // NaN → null
    return a;
  };
  json j = json::object();
  j["ok"] = r.ok;
  j["cancelled"] = r.cancelled;
  if (r.error.has_value()) j["error"] = *r.error;
  if (r.provenance.has_value()) j["engineVersion"] = r.provenance->engineVersion;
  j["timeS"] = series(r.timeS);
  j["TmaxK"] = series(r.TmaxK);
  j["TbaseAvgK"] = series(r.TbaseAvgK);
  j["residual"] = series(r.residual);
  j["chfRatio"] = series(r.chfRatio);
  json ledger = json::array();
  for (const cryo::plate::TransientLedgerStep& s : r.energyLedger) {
    json e = json::object();
    e["qInW"] = s.qInW;
    e["qOutW"] = s.qOutW;
    e["dStoredJ"] = s.dStoredJ;
    e["relError"] = s.relError;
    if (s.waterEnthalpyGainW) e["waterEnthalpyGainW"] = *s.waterEnthalpyGainW;
    if (s.tecElectricalW) e["tecElectricalW"] = *s.tecElectricalW;
    ledger.push_back(std::move(e));
  }
  j["energyLedger"] = std::move(ledger);
  json tj = json::array();
  for (const cryo::plate::TransientSourceSeries& ts : r.TjBySource) {
    json e = json::object();
    e["label"] = ts.label;
    e["TjK"] = series(ts.TjK);
    tj.push_back(std::move(e));
  }
  j["TjBySource"] = std::move(tj);
  j["peakTjK"] = r.peakTjK;
  j["peakTjStepIndex"] = r.peakTjStepIndex;
  if (r.timeToLimitS.has_value()) j["timeToLimitS"] = *r.timeToLimitS;
  if (r.timeAboveLimitS.has_value()) j["timeAboveLimitS"] = *r.timeAboveLimitS;
  if (r.timeToCHFS.has_value()) j["timeToCHFS"] = *r.timeToCHFS;
  json frames = json::array();
  for (const cryo::plate::TransientKeyframe& kf : r.keyframes) {
    json e = json::object();
    e["stepIndex"] = kf.stepIndex;
    e["tS"] = kf.tS;
    e["hash"] = fieldHash(kf.T);
    e["probe"] = probeCells(kf.T, 8);
    frames.push_back(std::move(e));
  }
  j["keyframes"] = std::move(frames);
  json last = json::object();
  last["Tmax"] = r.lastStep.Tmax;
  last["TbaseAvg"] = r.lastStep.TbaseAvg;
  last["Rjc"] = r.lastStep.Rjc;
  if (r.lastStep.channels) {
    last["waterDutyW"] = r.lastStep.channels->duty;
    if (r.lastStep.channels->mixedExitTemperature)
      last["mixedOutletK"] = *r.lastStep.channels->mixedExitTemperature;
    if (r.lastStep.tecStages)
      last["tecStages"] = tecStagesJson(*r.lastStep.tecStages);
  }
  j["lastStep"] = std::move(last);
  // E9/β (D-E9β-7): the pool block, PRESENT-IFF the march ran a dynamic pool (frozen-posture
  // dumps stay BYTE-IDENTICAL to α — no key).
  if (!r.poolPressurePa.empty()) {
    json pool = json::object();
    pool["pressurePa"] = series(r.poolPressurePa);
    pool["TsatK"] = series(r.poolTsatK);
    pool["liquidMassKg"] = series(r.poolLiquidMassKg);
    pool["levelFraction"] = series(r.poolLevelFraction);
    pool["QpoolW"] = series(r.poolQpoolW);
    pool["QevapPumpedW"] = series(r.poolQevapPumpedW);
    if (r.poolBoilOffKg.has_value()) pool["boilOffKg"] = *r.poolBoilOffKg;
    if (r.poolPeakPressurePa.has_value()) pool["peakPressurePa"] = *r.poolPeakPressurePa;
    if (r.loopCapacityW.has_value()) pool["loopCapacityW"] = *r.loopCapacityW;
    if (r.poolCapacityExceededEnterS.has_value())
      pool["capacityExceededEnterS"] = *r.poolCapacityExceededEnterS;
    if (r.poolCapacityExceededDurationS.has_value())
      pool["capacityExceededDurationS"] = *r.poolCapacityExceededDurationS;
    // F-1 (β+γ review): the pool energy books ride the β dump. Present-IFF the march ran
    // WITHOUT γ — the γ dump already carries the identical ledger in its gamma block, and
    // pool keys there would move the committed plate-e9-gamma-film golden. The conscious
    // golden decision of record is ONE regen (plate-e9-dynpool-pulse gains these keys);
    // unify the two blocks at the next E9_ENGINE_VERSION touch. absNetJ (Σ|Q_net|·Δτ, the
    // defect's honesty scale) is new — the γ block predates it and stays frozen.
    if (r.gammaFilmAreaFrac.empty()) {
      if (r.poolLatentJ.has_value()) pool["latentJ"] = *r.poolLatentJ;
      if (r.poolSensibleJ.has_value()) pool["poolSensibleJ"] = *r.poolSensibleJ;
      if (r.poolEnergyDefectJ.has_value()) pool["defectJ"] = *r.poolEnergyDefectJ;
      if (r.poolAbsNetJ.has_value()) pool["absNetJ"] = *r.poolAbsNetJ;
    }
    j["pool"] = std::move(pool);
  }
  // E9/γ (D-E9γ-4): the gamma block, PRESENT-IFF the march ran with the EXPERIMENTAL flag
  // (α and β dumps stay BYTE-IDENTICAL — no key). Regime records ride compactly as
  // {stepIndex, postChfFaces, hash} (FNV-1a over the regime bytes — byte-replay-gated).
  if (!r.gammaFilmAreaFrac.empty()) {
    json gamma = json::object();
    gamma["filmAreaFrac"] = series(r.gammaFilmAreaFrac);
    gamma["QevapQsW"] = series(r.gammaQevapQsW);
    if (r.gammaFilmOnsetS.has_value()) gamma["filmOnsetS"] = *r.gammaFilmOnsetS;
    if (r.gammaRewetS.has_value()) gamma["rewetS"] = *r.gammaRewetS;
    if (r.gammaPeakFilmAreaFrac.has_value())
      gamma["peakFilmAreaFrac"] = *r.gammaPeakFilmAreaFrac;
    if (r.gammaLatentJ.has_value()) gamma["latentJ"] = *r.gammaLatentJ;
    if (r.gammaPoolSensibleJ.has_value()) gamma["poolSensibleJ"] = *r.gammaPoolSensibleJ;
    if (r.gammaWallSensibleJ.has_value()) gamma["wallSensibleJ"] = *r.gammaWallSensibleJ;
    if (r.gammaDefectJ.has_value()) gamma["defectJ"] = *r.gammaDefectJ;
    json regime = json::array();
    for (const cryo::plate::TransientResult::GammaRegimeRecord& rec : r.gammaRegime) {
      json e = json::object();
      e["stepIndex"] = rec.stepIndex;
      int64_t nFilm = 0;
      for (uint8_t v : rec.faceRegime) nFilm += v == 1 ? 1 : 0;
      e["postChfFaces"] = nFilm;
      uint64_t h = 1469598103934665603ULL;
      for (uint8_t v : rec.faceRegime) {
        h ^= v;
        h *= 1099511628211ULL;
      }
      char buf[19];
      std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
      e["hash"] = std::string(buf);
      regime.push_back(std::move(e));
    }
    gamma["regime"] = std::move(regime);
    j["gamma"] = std::move(gamma);
  }
  return j;
}

// Merge the persisted config (via the shared lowerTransientSpec) with the --transient-* flag
// override/fallback semantics — CLI-only policy on top of the shared lowering.
cryo::plate::TransientSpec lowerSpec(const std::optional<cryo::app::PlateTransientConfig>& cfg,
                                     const Options& opts, bool& haveSpec) {
  cryo::plate::TransientSpec spec;
  haveSpec = false;
  if (cfg.has_value()) {
    spec = lowerTransientSpec(*cfg);
    haveSpec = true;
  }
  if (opts.transientDurationS > 0) {
    spec.durationS = opts.transientDurationS;
    haveSpec = true;
  }
  if (opts.transientDtMaxS > 0) {
    spec.step.dtMaxS = opts.transientDtMaxS;
    haveSpec = true;
  }
  // E9/γ test-infra: --transient-gamma enables the EXPERIMENTAL flag with default knobs (the
  // design file's gamma block, when present, already rode the shared lowering above).
  if (opts.transientGamma) spec.gamma.enabled = true;
  return spec;
}

// Max abs difference between two scalar series (∞ if the lengths differ) — the CPU-vs-GPU gate.
double seriesMaxAbsDiff(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return std::numeric_limits<double>::infinity();
  double worst = 0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const double da = a[i], db = b[i];
    if (std::isnan(da) && std::isnan(db)) continue;  // NaN==NaN void rule
    worst = std::max(worst, std::fabs(da - db));
  }
  return worst;
}

// The D-E9β-libm tolerance-fallback helpers below are reached ONLY from the golden-family gate,
// so they share its CRYO_HAVE_TEST_SUPPORT guard (unguarded, they are -Wunused-function under
// the COOLPROP-off preset).
#ifdef CRYO_HAVE_TEST_SUPPORT

// D-E9β-libm: is this box the designated byte-reference (the machine whose OS libm froze the
// goldens)? Only there does a floodedPool case demand strict byte-identity; elsewhere its
// transcendental-seeded floats fall back to the numeric-tolerance compare below. Truthy = present
// and not one of {"", "0", "false"/"FALSE", "off"/"OFF"}.
bool envFlagSet(const char* name) {
  const char* v = std::getenv(name);
  if (v == nullptr) return false;
  const std::string s(v);
  return !(s.empty() || s == "0" || s == "false" || s == "FALSE" || s == "off" || s == "OFF");
}

// Full round-trip precision for the tolerance-fallback diagnostics (std::to_string's 6-decimal
// default hides ULP-scale drift).
std::string g17(double x) {
  char b[32];
  std::snprintf(b, sizeof(b), "%.17g", x);
  return std::string(b);
}

// D-E9β-libm: recursive numeric-tolerance JSON compare for the OFF-byte-reference transient
// fallback. ONLY non-integer numeric leaves get tolerance (|a-b| <= max(absFloor,
// relTol*max(|a|,|b|))). Everything else is EXACT: object shape/keys, array lengths, strings (incl.
// the E9_ENGINE_VERSION stamp), bools, null, and integer counts/indices. The one deliberate
// EXEMPTION is the `hash` key (see the skip below) — field-content hashes cannot survive a ULP and
// cannot be tolerance-compared, so they are not checked on this path. So libm ULP drift in the
// CoolProp/Cooper pool seed is tolerated, while a bumped engine version, a shifted count, a
// structural change, or an over-tolerance value all still fail loudly.
bool jsonNumericClose(const nlohmann::json& a, const nlohmann::json& b, double relTol,
                      double absFloor, const std::string& path, std::string& why) {
  if (a.is_number() && b.is_number()) {
    // Integer leaves (counts, indices, step numbers) are EXACT: libm drift cannot move an integer,
    // and a large count would otherwise hide an off-by-one inside the relative bound.
    if (a.is_number_integer() && b.is_number_integer()) {
      if (a == b) return true;
      why = path + ": integer " + a.dump() + " vs " + b.dump();
      return false;
    }
    const double da = a.get<double>(), db = b.get<double>();
    if (std::isnan(da) && std::isnan(db)) return true;
    if (std::isnan(da) != std::isnan(db)) {
      why = path + ": NaN topology (" + std::to_string(da) + " vs " + std::to_string(db) + ")";
      return false;
    }
    const double diff = std::fabs(da - db);
    const double bound = std::max(absFloor, relTol * std::max(std::fabs(da), std::fabs(db)));
    if (diff <= bound) return true;
    why = path + ": |" + g17(da) + " - " + g17(db) + "| = " + g17(diff) + " > " + g17(bound) +
          " (relDiff " + g17(diff / std::max(std::fabs(da), std::fabs(db))) + ")";
    return false;
  }
  if (a.type() != b.type()) {
    why = path + ": type " + std::string(a.type_name()) + " vs " + std::string(b.type_name());
    return false;
  }
  if (a.is_object()) {
    if (a.size() != b.size()) {
      why = path + ": object size " + std::to_string(a.size()) + " vs " + std::to_string(b.size());
      return false;
    }
    for (auto it = a.begin(); it != a.end(); ++it) {
      if (!b.contains(it.key())) {
        why = path + ": missing key '" + it.key() + "'";
        return false;
      }
      // D-E9β-libm: "hash" values are FNV byte-hashes of large f64 fields (keyframe temperature
      // fields, γ regime bytes) folded into the dump to keep it small. A libm ULP in the field
      // avalanches the hash, so it cannot match off the byte-reference and cannot be
      // tolerance-compared — it is NOT checked here (it stays exact on the byte-reference's strict
      // byte path). The key must still be PRESENT (checked above), and the scalar series — including
      // regime counts like postChfFaces, compared exactly as integers — certify physical
      // equivalence.
      if (it.key() == "hash") continue;
      // D-E9β-libm: `residual` and `energyLedger[*].relError` are CG-convergence telemetry (their
      // values track the solver residual / energy-imbalance), machine-dependent to ~5e-7 relative —
      // an order-of-magnitude 1e-3 sanity bound, vs the tight relTol for physical/derived leaves.
      const double childTol = (it.key() == "residual" || it.key() == "relError") ? 1e-3 : relTol;
      if (!jsonNumericClose(it.value(), b.at(it.key()), childTol, absFloor, path + "." + it.key(),
                            why))
        return false;
    }
    return true;
  }
  if (a.is_array()) {
    if (a.size() != b.size()) {
      why = path + ": array length " + std::to_string(a.size()) + " vs " + std::to_string(b.size());
      return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
      if (!jsonNumericClose(a[i], b[i], relTol, absFloor, path + "[" + std::to_string(i) + "]", why))
        return false;
    return true;
  }
  if (a != b) {
    why = path + ": " + a.dump() + " vs " + b.dump();
    return false;
  }
  return true;
}
#endif  // CRYO_HAVE_TEST_SUPPORT

}  // namespace

// Shared app→engine lowering (declared in transient_cli.hpp; used by the CLI below AND the
// windowed shell's transient controller — one definition, no drift).
cryo::plate::TransientSpec lowerTransientSpec(const cryo::app::PlateTransientConfig& cfg) {
  cryo::plate::TransientSpec spec;
  spec.durationS = cfg.durationS;
  spec.step.dtMaxS = cfg.dtMaxS;
  spec.step.refineAfterBreakpoint = cfg.refineAfterBreakpoint;
  spec.step.maxSteps = cfg.maxSteps;
  spec.frames.budgetBytes = cfg.frameBudgetBytes;
  spec.frames.keyframeStride = cfg.keyframeStride;
  spec.frames.keepPeak = cfg.keepPeak;
  spec.junctionLimitK = cfg.junctionLimitK;
  spec.maxStepCellProduct = cfg.maxStepCellProduct;
  // E9/β (D-E9β-1): the pool posture rides the ONE shared lowering (UI Run and CLI agree).
  if (cfg.poolDynamic) {
    spec.pool.posture = cryo::plate::PoolPosture::Dynamic;
    spec.pool.macroStepK = cfg.poolMacroStepK;
  }
  // E9/γ (D-E9γ-6): the EXPERIMENTAL gamma flag + knobs ride the same shared lowering; absent
  // knobs keep the engine defaults (the engine validates and refuses loudly).
  if (cfg.gammaEnabled) {
    spec.gamma.enabled = true;
    if (cfg.gammaTauPulldownS.has_value()) spec.gamma.tauPulldownS = *cfg.gammaTauPulldownS;
    if (cfg.gammaTauCondenserS.has_value()) spec.gamma.tauCondenserS = *cfg.gammaTauCondenserS;
    if (cfg.gammaEvapWallJK.has_value()) spec.gamma.evapWallJK = *cfg.gammaEvapWallJK;
    if (cfg.gammaLoopVaporVolM3.has_value())
      spec.gamma.loopVaporVolM3 = *cfg.gammaLoopVaporVolM3;
    if (cfg.gammaRewetFraction.has_value()) spec.gamma.rewetFraction = *cfg.gammaRewetFraction;
  }
  return spec;
}

std::vector<cryo::plate::SourceProfile> lowerTransientProfiles(
    const std::vector<cryo::app::PlateSourcePowerProfile>& src) {
  std::vector<cryo::plate::SourceProfile> out;
  out.reserve(src.size());
  for (const cryo::app::PlateSourcePowerProfile& sp : src) {
    cryo::plate::SourceProfile p;
    p.label = sp.label;
    for (const std::array<double, 2>& b : sp.breakpoints)
      p.profile.breakpoints.push_back({b[0], b[1]});
    out.push_back(std::move(p));
  }
  return out;
}

// ============================================================================================
// plate-e9-* golden family (D-E9-13 row 4) — cryostudio::transient_golden.
//
// The family's case files are ORDINARY kind:"plate" system cases in validation/golden/cases/
// (the web solves each as its STEADY t=0 seed, producing the usual wasm-cpu fixture — the whole
// existing ledger machinery applies), carrying an extra NATIVE-ONLY "transient" block (spec +
// label-keyed profiles) the web ignores. This gate, delegated ownership of every plate-e9-*
// case, marches each block with runTransient and BYTE-compares the canonical dump against the
// committed validation/golden/expected/native-transient/<caseId>.json — a NATIVE self-golden
// (the N6 builder-layout precedent: native-generated, byte-gated; D-N5 makes the march
// byte-deterministic, and the transient_cli replay gate proves it per-run). The engineVersion
// stamp (E9_ENGINE_VERSION) is inside the dump, so a version bump without regeneration
// byte-fails loudly. The constant-profile case additionally TIE-BACKS cross-engine: its marched
// final f64 keyframe must hold the WEB steady field (the wasm-cpu fixture) within tolerance —
// the D-E9-13 steady tie-back at the system-golden tier.
//
// --gen-transient-goldens writes MISSING expected files only (the goldens:gen refuse posture:
// an existing file is never overwritten — regeneration means deliberately deleting the stale
// file in the same commit that bumps E9_ENGINE_VERSION).
// ============================================================================================
#ifdef CRYO_HAVE_TEST_SUPPORT
namespace {

// Parse the sample-plate case input (the family's fixed rig shape). F-7 (discharged at the β
// family extension, the recorded precondition of this kE9FamilyCount bump): the parser is an
// input-key ALLOWLIST (an unknown/web-honored key the two engines would disagree about REFUSES
// loudly, never a silent divergence of the seed rig) and the wettedMode strings parse
// EXPLICITLY (β adds floodedPool; anything else refuses — no more silent InternalChannels).
bool buildE9CaseInput(const nlohmann::json& in, cryo::PlateSimInput& input, std::string& err) {
  const std::string gen = in.value("generator", std::string());
  if (gen != "samplePlate") {
    err = "generator '" + gen + "' not supported by the e9 family parser (samplePlate only)";
    return false;
  }
  // F-7 allowlist: every key this parser UNDERSTANDS; anything else refuses.
  for (auto it = in.begin(); it != in.end(); ++it) {
    const std::string& key = it.key();
    const bool known = key == "generator" || key == "voxelSize" || key == "material" ||
                       key == "hCoolant" || key == "Tcoolant" || key == "wettedMode" ||
                       key == "floodLevel" || key == "floodVaporH" || key == "flooded" ||
                       key == "load" || key == "satTableBuild";
    if (!known) {
      err = "case key '" + key + "' not in the e9 family parser ALLOWLIST — extend the parser "
            "deliberately (F-7)";
      return false;
    }
  }
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.material.k = in.at("material").at("k").get<double>();
  if (in.at("material").contains("density"))
    input.material.density = in.at("material").at("density").get<double>();
  if (in.at("material").contains("cp"))
    input.material.cp = in.at("material").at("cp").get<double>();
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  const std::string mode = in.at("wettedMode").get<std::string>();
  if (mode == "internalChannels") {
    input.wettedMode = cryo::WettedMode::InternalChannels;
  } else if (mode == "allExceptBase") {
    input.wettedMode = cryo::WettedMode::AllExceptBase;
  } else if (mode == "floodedPool") {
    input.wettedMode = cryo::WettedMode::FloodedPool;
  } else {
    err = "wettedMode '" + mode +
          "' not supported by the e9 family parser (internalChannels / allExceptBase / "
          "floodedPool) — F-7 refuses, never a silent default";
    return false;
  }
  if (input.wettedMode == cryo::WettedMode::FloodedPool) {
    if (!in.contains("flooded")) {
      err = "floodedPool e9 case needs a 'flooded' pool spec";
      return false;
    }
    cryo::FloodedPoolSpec pool;
    pool.refrigerant = in.at("flooded").at("refrigerant").get<std::string>();
    pool.pressure = in.at("flooded").at("pressure").get<double>();
    input.flooded = pool;
    if (in.contains("floodLevel")) input.floodLevel = in.at("floodLevel").get<double>();
    if (in.contains("floodVaporH")) input.floodVaporH = in.at("floodVaporH").get<double>();
  } else if (in.contains("flooded") || in.contains("floodLevel") || in.contains("floodVaporH") ||
             in.contains("satTableBuild")) {
    err = "pool keys (flooded/floodLevel/floodVaporH/satTableBuild) are only valid on a "
          "floodedPool e9 case";
    return false;
  }
  for (const nlohmann::json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>();
    r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>();
    r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    if (src.contains("label")) r.label = src.at("label").get<std::string>();
    input.load.sources.push_back(r);
  }
  return true;
}

// Parse the native-only "transient" block: spec (the design-file schema) + label-keyed profiles.
void parseE9TransientBlock(const nlohmann::json& tj, cryo::plate::TransientSpec& spec,
                           std::vector<cryo::plate::SourceProfile>& profiles) {
  const nlohmann::json& sj = tj.at("spec");
  spec.durationS = sj.at("durationS").get<double>();
  const nlohmann::json& st = sj.at("step");
  spec.step.dtMaxS = st.at("dtMaxS").get<double>();
  if (st.contains("refineAfterBreakpoint"))
    spec.step.refineAfterBreakpoint = st.at("refineAfterBreakpoint").get<int>();
  if (st.contains("maxSteps")) spec.step.maxSteps = st.at("maxSteps").get<int64_t>();
  if (sj.contains("frames")) {
    const nlohmann::json& fr = sj.at("frames");
    if (fr.contains("budgetBytes")) spec.frames.budgetBytes = fr.at("budgetBytes").get<int64_t>();
    if (fr.contains("keyframeStride"))
      spec.frames.keyframeStride = fr.at("keyframeStride").get<int64_t>();
    if (fr.contains("keepPeak")) spec.frames.keepPeak = fr.at("keepPeak").get<bool>();
  }
  if (sj.contains("junctionLimitK")) spec.junctionLimitK = sj.at("junctionLimitK").get<double>();
  if (sj.contains("maxStepCellProduct"))
    spec.maxStepCellProduct = sj.at("maxStepCellProduct").get<int64_t>();
  // E9/β (D-E9β-1): the pool posture block — only the spelled "dynamic" engages the β model.
  if (sj.contains("pool") && sj.at("pool").is_object()) {
    const nlohmann::json& pool = sj.at("pool");
    if (pool.value("posture", std::string()) == "dynamic")
      spec.pool.posture = cryo::plate::PoolPosture::Dynamic;
    if (pool.contains("macroStepK")) spec.pool.macroStepK = pool.at("macroStepK").get<int64_t>();
  }
  // E9/γ (D-E9γ-8g): the EXPERIMENTAL gamma block — extended DELIBERATELY for the γ golden
  // (only a literal-true "enabled" engages; the engine refuses malformed knobs loudly).
  if (sj.contains("gamma") && sj.at("gamma").is_object()) {
    const nlohmann::json& g = sj.at("gamma");
    if (g.value("enabled", false)) spec.gamma.enabled = true;
    if (g.contains("tauPulldownS")) spec.gamma.tauPulldownS = g.at("tauPulldownS").get<double>();
    if (g.contains("tauCondenserS"))
      spec.gamma.tauCondenserS = g.at("tauCondenserS").get<double>();
    if (g.contains("evapWallJK")) spec.gamma.evapWallJK = g.at("evapWallJK").get<double>();
    if (g.contains("loopVaporVolM3"))
      spec.gamma.loopVaporVolM3 = g.at("loopVaporVolM3").get<double>();
    if (g.contains("rewetFraction"))
      spec.gamma.rewetFraction = g.at("rewetFraction").get<double>();
  }
  for (const nlohmann::json& pj : tj.at("profiles")) {
    cryo::plate::SourceProfile p;
    p.label = pj.at("label").get<std::string>();
    for (const nlohmann::json& bp : pj.at("breakpoints"))
      p.profile.breakpoints.push_back({bp.at("tS").get<double>(), bp.at("powerW").get<double>()});
    profiles.push_back(std::move(p));
  }
}

}  // namespace

int runTransientGoldensCommand(const Options& opts) {
  namespace ct = cryo::testing;
  namespace fs = std::filesystem;
  auto cpuBackend = cryo::conduction::makeConductionBackend(
      cryo::conduction::BackendPreference::Cpu, opts.cpuThreads);
  const std::vector<std::string> caseIds = ct::systemCaseIdsForGate("cryostudio::transient_golden");
  // Count guard (the family's structural pin): the three E9α cases + the E9β dynamic-pool case
  // (D-E9β-10f; the F-7 allowlist flip landed as this bump's precondition) + the E9γ
  // EXPERIMENTAL film-boiling case (D-E9γ-8g; the E7ζ precedent goldens experimental
  // features). Extending the family = author the case + ownership entry + bump this constant
  // deliberately.
  constexpr std::size_t kE9FamilyCount = 5;
  if (caseIds.size() != kE9FamilyCount) {
    std::fprintf(stderr,
                 "transient-goldens: ownership ledger delegates %zu cases to "
                 "cryostudio::transient_golden (count guard expects %zu)\n",
                 caseIds.size(), kE9FamilyCount);
    return 1;
  }

  for (const std::string& caseId : caseIds) {
    const nlohmann::json doc = ct::loadSystemCase(caseId);
    if (!doc.contains("transient")) {
      ct::fail(caseId, "case has no native-only 'transient' block");
      continue;
    }
    cryo::PlateSimInput input;
    std::string err;
    if (!buildE9CaseInput(doc.at("input"), input, err)) {
      ct::fail(caseId, err);
      continue;
    }
    cryo::plate::TransientInput tin;
    tin.plate = std::move(input);
    cryo::plate::TransientSpec spec;
    parseE9TransientBlock(doc.at("transient"), spec, tin.profiles);

    // E9/β (D-E9β-10f, N-8 discharge): a floodedPool case builds its pool SatTable IN-GATE from
    // the case's exact satTableBuild span (CoolProp; deterministic — the same policy the seed
    // fixtures were generated with).
    std::optional<cryo::SatTable> table;
    if (tin.plate.wettedMode == cryo::WettedMode::FloodedPool) {
#ifdef CRYO_HAVE_COOLPROP
      if (!doc.at("input").contains("satTableBuild")) {
        ct::fail(caseId, "floodedPool e9 case has no satTableBuild block");
        continue;
      }
      const nlohmann::json& tb = doc.at("input").at("satTableBuild");
      std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
      std::vector<cryo::SimWarning> tw;
      cryo::SatTable built = cryo::buildSatTable(
          *props, tb.at("fluid").get<std::string>(), tb.at("pLo").get<double>(),
          tb.at("pHi").get<double>(), 128, tw, cryo::SatTableColumns::Eos);
      if (built.P.empty()) {
        ct::fail(caseId, "satTableBuild produced an empty table");
        continue;
      }
      table = std::move(built);
#else
      ct::fail(caseId,
               "pool-mode e9 case needs CoolProp in the gate (build with CRYO_BUILD_COOLPROP=ON)");
      continue;
#endif
    }

    const cryo::plate::TransientResult r =
        cryo::plate::runTransient(tin, spec, {}, table, cpuBackend.get());
    ct::check(r.ok, caseId + ": march ok", r.error.value_or(""));
    ct::check(r.provenance.has_value() &&
                  r.provenance->engineVersion == std::string(cryo::plate::E9_ENGINE_VERSION),
              caseId + ": provenance stamped E9_ENGINE_VERSION",
              r.provenance.has_value() ? r.provenance->engineVersion : "(absent)");
    if (!r.ok) continue;

    const std::string dump = canonicalTransientResultJson(r).dump() + "\n";
    const fs::path expDir = ct::validationRoot() / "golden" / "expected" / "native-transient";
    const fs::path expPath = expDir / (caseId + ".json");
    std::error_code ec;
    if (!fs::exists(expPath, ec)) {
      if (opts.genTransientGoldens) {
        fs::create_directories(expDir, ec);
        std::ofstream out(expPath, std::ios::binary);
        out << dump;
        if (!out) {
          ct::fail(caseId, "cannot write missing expected " + expPath.string());
        } else {
          std::printf("transient-goldens: %s: WROTE missing expected (%zu bytes)\n",
                      caseId.c_str(), dump.size());
        }
      } else {
        ct::fail(caseId, "missing committed expected " + expPath.string() +
                             " (generate with --gen-transient-goldens and commit)");
      }
    } else {
      std::ifstream in(expPath, std::ios::binary);
      std::ostringstream committed;
      committed << in.rdbuf();
      const std::string committedStr = committed.str();
      if (committedStr == dump) {
        std::printf("transient-goldens: %s: byte-match (%zu bytes)\n", caseId.c_str(),
                    dump.size());
      } else {
        // D-E9β-libm: the byte gate is a per-libm promise. internalChannels cases are IEEE-portable
        // (+ − × ÷ only) and stay a HARD byte gate everywhere. floodedPool cases seed from CoolProp
        // EOS + the Cooper correlation, whose libm transcendentals (pow/log10/tanh via the OS CRT)
        // differ by ULPs across machines — off the designated byte-reference box they fall back to a
        // numeric-tolerance compare that stays EXACT on the E9_ENGINE_VERSION stamp, structure, and
        // integer counts, and does NOT check field-content hashes (a bumped version without regen
        // still fails here as a string mismatch).
        const bool floodedPool = tin.plate.wettedMode == cryo::WettedMode::FloodedPool;
        const bool byteReference = envFlagSet("CRYO_GOLDEN_BYTE_REFERENCE");
        if (floodedPool && !byteReference) {
          const nlohmann::json expJson = nlohmann::json::parse(committedStr, nullptr, false);
          // Parse the ACTUAL from its dump STRING (not the in-memory object) so NaN→null
          // serialization is symmetric with the committed file — else an in-memory NaN double reads
          // as a number while the committed file's NaN reads as null (spurious type mismatch).
          const nlohmann::json actParsed = nlohmann::json::parse(dump, nullptr, false);
          std::string why;
          // Physical/derived leaves: relTol 1e-6, absFloor 1e-9 K/J — cleared by ≥1000× (worst
          // measured physical drift ~8e-10 rel). The two CG-convergence telemetry fields (residual,
          // energyLedger[*].relError) are machine-dependent to ~5e-7 rel and get a loose 1e-3 sanity
          // bound inside jsonNumericClose. Deliberately looser than the byte-reference's strict
          // gate: this is the SECONDARY cross-machine equivalence check, not the 1-ULP guard.
          if (expJson.is_discarded()) {
            ct::fail(caseId, "committed expected is not valid JSON for the libm-tolerance fallback: " +
                                 expPath.string());
          } else if (jsonNumericClose(expJson, actParsed, 1e-6, 1e-9, "$", why)) {
            // R-25: this used to claim "hashes exact" on the exact path that SKIPS every field
            // hash (jsonNumericClose drops `hash` keys — that is the whole point of the libm
            // fallback). Say what actually held.
            std::printf("transient-goldens: %s: tolerance-match off byte-reference "
                        "(libm ULP; engineVersion/structure/counts exact, field hashes SKIPPED)\n",
                        caseId.c_str());
          } else {
            ct::fail(caseId, "off-byte-reference numeric compare exceeds tolerance "
                             "(real drift, not libm ULP) at " + why);
          }
        } else {
          // Strict byte gate: internalChannels everywhere, floodedPool on the byte-reference box.
          // The engineVersion stamp lives inside the dump, so a bumped E9_ENGINE_VERSION without
          // regeneration lands here with a self-explanatory first divergence.
          std::size_t i = 0;
          while (i < committedStr.size() && i < dump.size() && committedStr[i] == dump[i]) ++i;
          ct::fail(caseId, "canonical dump differs from committed expected at byte " +
                               std::to_string(i) + " (committed ..." +
                               committedStr.substr(i > 40 ? i - 40 : 0, 80) + "... vs actual ..." +
                               dump.substr(i > 40 ? i - 40 : 0, 80) + "...)");
        }
      }
    }

    // Cross-engine steady tie-back (the constant-profile case): the marched FINAL f64 keyframe
    // must hold the WEB steady field (the case's wasm-cpu fixture) — |dT|inf <= 2e-3 K
    // (1e-3 native-vs-web steady parity + <1e-6 hold drift + f32 fixture quantization).
    if (caseId == "plate-e9-tieback-constant") {
      const nlohmann::json exWrap = ct::loadSystemExpected(caseId);
      const std::vector<float> webT = ct::loadF32Array(exWrap.at("result").at("T"));
      ct::check(!r.keyframes.empty(), caseId + ": keyframes present");
      if (!r.keyframes.empty()) {
        const cryo::plate::TransientKeyframe& last = r.keyframes.back();
        ct::check(last.stepIndex == static_cast<int64_t>(r.timeS.size()) - 1,
                  caseId + ": final keyframe is the last step");
        ct::check(last.T.size() == webT.size(), caseId + ": tie-back field size",
                  std::to_string(last.T.size()) + " vs " + std::to_string(webT.size()));
        if (last.T.size() == webT.size()) {
          double worst = 0.0;
          bool nanMismatch = false;
          for (std::size_t i = 0; i < last.T.size(); ++i) {
            const bool an = std::isnan(last.T[i]);
            const bool bn = std::isnan(static_cast<double>(webT[i]));
            if (an != bn) {
              nanMismatch = true;
              break;
            }
            if (!an) worst = std::max(worst, std::fabs(last.T[i] - static_cast<double>(webT[i])));
          }
          ct::check(!nanMismatch, caseId + ": tie-back NaN topology matches");
          ct::check(worst <= 2e-3, caseId + ": steady tie-back |dT|inf <= 2e-3 K",
                    "worst=" + std::to_string(worst));
          std::printf("transient-goldens: %s: tie-back |dT|inf = %.3g K\n", caseId.c_str(),
                      worst);
        }
      }
    }
  }
  return ct::exitCode();
}
#else
// COOLPROP-off / tests-off build: the gate's fixture loaders and check/fail state live in
// cryo_test_support, which is not linked here. Refuse loudly rather than silently passing.
int runTransientGoldensCommand(const Options&) {
  std::fprintf(stderr,
               "transient-goldens: --check-transient-goldens requires a CRYO_BUILD_TESTS + "
               "CRYO_BUILD_COOLPROP build (cryo_test_support not linked)\n");
  return 1;
}
#endif  // CRYO_HAVE_TEST_SUPPORT

int runTransientCommand(const Options& opts) {
  if (opts.openPath.empty()) {
    std::fprintf(stderr, "transient: --open <design.json> is required\n");
    return 1;
  }
  std::ifstream file(opts.openPath, std::ios::binary);
  if (!file) {
    std::fprintf(stderr, "transient: cannot open design %s\n", opts.openPath.c_str());
    return 1;
  }
  std::ostringstream stream;
  stream << file.rdbuf();
  const std::string designBytes = stream.str();

  cryo::app::AppState app;
  // E19 no-cap: this machine's per-run budget (CRYO_HOST_MEMORY_BYTES overrides it).
  app.hostMemoryBudget = cryo::app::hostRunBudgetFromEnvironment();
  const cryo::app::AppState::LoadResult loaded = app.loadDesign(designBytes);
  if (!loaded.ok) {
    std::fprintf(stderr, "transient: design load: %s\n", loaded.error.c_str());
    return 1;
  }

  if (opts.plateUseSample) {
    // E18 [F] ruling 35 (2A.4): keeps a generator design's block when loadDesign already
    // staged the sample that design names.
    app.stageSamplePlate();
  }
  if (!opts.importStl.empty()) {
    std::string importError;
    if (!importStlIntoApp(app, opts.importStl, importError, opts.acceptLegacyBindings)) {
      std::fprintf(stderr, "transient: import-stl: %s\n", importError.c_str());
      return 1;
    }
  }

  app.engineReady({});
  if (auto reason = app.singlePhaseChannelSetupBlocker(true)) {
    std::fprintf(stderr, "transient: %s\n", reason->c_str());
    return 1;
  }
  const std::shared_ptr<const cryo::PlateSimResult> resultBeforeRun = app.plate.result;
  std::optional<cryo::app::PlateRunRequest> plateRun = app.beginRunPlate();
  if (!plateRun) {
    // E14 (D-E14-18): name an import that left no plate geometry instead of "no mesh".
    const std::string emptyImport = app.emptyPlateImportReason();
    if (!emptyImport.empty()) {
      std::fprintf(stderr, "transient: beginRunPlate returned nullopt: %s\n",
                   emptyImport.c_str());
      return 1;
    }
    // E19 no-cap: a refused claim published its reason as the failed result; name it.
    if (app.plate.result != resultBeforeRun && app.plate.result &&
        app.plate.result->error.has_value()) {
      std::fprintf(stderr, "transient: beginRunPlate returned nullopt: %s\n",
                   app.plate.result->error->c_str());
      return 1;
    }
    // E18 2A.4: a generated plate that fails the void invariant is refused at Run; name it.
    if (const auto refusal = app.coldPlateGeneratorStatus().voidRefusal) {
      std::fprintf(stderr, "transient: beginRunPlate returned nullopt: %s\n", refusal->c_str());
      return 1;
    }
    std::fprintf(stderr,
                 "transient: beginRunPlate returned nullopt (no mesh or engine busy — pass "
                 "--plate-use-sample or --import-stl)\n");
    return 1;
  }

  bool haveSpec = false;
  cryo::plate::TransientSpec spec = lowerSpec(app.plate.transient, opts, haveSpec);
  if (!haveSpec || !(spec.durationS > 0) || !(spec.step.dtMaxS > 0)) {
    std::fprintf(stderr,
                 "transient: no runnable spec — the design has no plate.transient block and no "
                 "--transient-duration/--transient-dtmax given (need durationS>0 and dtMaxS>0)\n");
    return 1;
  }

  cryo::plate::TransientInput tin;
  tin.plate = plateRun->input;
  // E9 (D-E9-6) catalog resolution, TRANSIENT SEAM ONLY — the twin of the windowed shell's Run
  // (window_app.cpp), so the two seams cannot drift (the lowerTransientSpec discipline). A design
  // whose material merely REFERENCES a preset marches; one that carries neither density/cp nor a
  // preset identity still hits TRANSIENT_MATERIAL_INCAPABLE inside buildMarchContext.
  tin.plate.material = cryo::app::materialWithPresetThermalMass(tin.plate.material);
  tin.profiles = lowerTransientProfiles(app.plate.transientProfiles);

  // E19 run window (lead ruling 41): the cancel probe replaces the marches below. The worker
  // prepares the march's tables itself, as for the window, which submits the same input, the
  // compiled cycle for a dynamic pool, and the authored coolant (window_app.cpp).
  if (opts.plateCancelProbe.has_value()) {
    std::optional<cryo::SystemSpec> probeCycleSpec;
    if (spec.pool.posture == cryo::plate::PoolPosture::Dynamic) probeCycleSpec = app.transientCycleSpec();
    return runTransientCancelProbe(opts, std::move(tin), std::move(spec), std::move(probeCycleSpec),
                                   app.plate.channels.fluid);
  }

  // Optional GPU backend for the CPU-vs-GPU tolerance comparison (skip-not-fail when absent).
  std::unique_ptr<cryo::conduction::ConductionBackend> gpuBackend;
  const bool wantGpu = opts.plateBackend == "gpu";
  if (wantGpu) {
    gpuBackend =
        cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Gpu,
                                                opts.cpuThreads, opts.plateDevice);
    if (!gpuBackend->fallbackReason().empty()) {
      std::fprintf(stderr, "transient: SKIP GPU compare — %s\n",
                   gpuBackend->fallbackReason().c_str());
      return 125;  // no shaderFloat64 device — SKIP, never a spurious fail (SKIP_RETURN_CODE)
    }
  }

  // Use the worker's property preparation for the seed and the entire load schedule.
  std::optional<cryo::SatTable> seedTable;
  const bool poolDynamic = spec.pool.posture == cryo::plate::PoolPosture::Dynamic;
  const bool needsBathPrep = tin.plate.wettedMode == cryo::WettedMode::Bath &&
                             tin.plate.bath.has_value() &&
                             tin.plate.bath->family == cryo::BathFamily::NucleatePool &&
                             !cryo::plate::bathFluidUsesTable(tin.plate.bath->fluid);
  const bool needsPrep = (tin.plate.wettedMode == cryo::WettedMode::FloodedPool &&
                          tin.plate.flooded.has_value()) ||
                         needsBathPrep || (tin.plate.channels &&
                             tin.plate.channels->phase == cryo::ChannelPhase::SinglePhase);
  cryo::plate::PoolDynamics poolDynStorage;
  const cryo::plate::PoolDynamics* poolDyn = nullptr;
#ifdef CRYO_HAVE_COOLPROP
  std::unique_ptr<cryo::PropsAPI> props;
  PlatePrepResult prep;
  if (needsPrep || poolDynamic) props = cryo::makeCoolPropBackend();
  if (needsPrep) {
    prep = prepareTransientPlateRun(*props, tin, plateRun->coolantFluid ? &*plateRun->coolantFluid : nullptr);
    tin.plate = std::move(prep.input);
    seedTable = std::move(prep.table);
    tin.liquidTable = prep.liquidTable;
  }
  // E9/β (D-E9β-2/6): the SHARED dynamic-pool run context (wider table + capacity + hook) —
  // one builder for the CLI and the worker, so UI-Run and --run-transient agree. The cycle
  // spec comes from the v0.5 coupled seam (fromCycle pools) or the relaxed transientCycleSpec
  // (a MANUAL pool pressure is the initial condition; the attached graph still pumps).
  if (poolDynamic) {
    std::optional<cryo::SystemSpec> cycleSpec = plateRun->coupledCycleSpec;
    if (!cycleSpec.has_value()) cycleSpec = app.transientCycleSpec();
    TransientPoolRunContext pctx =
        buildTransientPoolRunContext(*props, tin.plate, cycleSpec);
    if (pctx.failed) {
      std::fprintf(stderr, "transient: %s\n", pctx.error.c_str());
      return 1;
    }
    if (!pctx.capacityLine.empty()) std::printf("transient: %s\n", pctx.capacityLine.c_str());
    if (pctx.table.has_value()) seedTable = std::move(pctx.table);
    if (pctx.haveDynamics) {
      poolDynStorage = std::move(pctx.dynamics);
      poolDyn = &poolDynStorage;
    }
  }
#else
  if (needsPrep || poolDynamic) {
    std::fprintf(stderr,
                 "transient: the selected coolant requires a build with CoolProp\n");
    return 1;
  }
#endif

  // ---- CPU byte-replay across thread counts (D-N5): two marches must be byte-identical --------
  // A DYNAMIC march replays through the REAL cycle hook both times (D-E9β-10c: the hook is part
  // of the determinism surface).
  const auto run = [&](cryo::conduction::ConductionBackend* backend, int threads) {
    auto r = cryo::plate::runTransient(tin, spec, {}, seedTable, backend, threads, poolDyn);
#ifdef CRYO_HAVE_COOLPROP
    if (tin.plate.channels) {
      remapCoolantWarnings(prep, r.warnings);
      remapCoolantWarnings(prep, r.lastStep.warnings);
      r.warnings.insert(r.warnings.end(), prep.warnings.begin(), prep.warnings.end());
    }
#endif
    return r;
  };
  const auto r1 = run(nullptr, 1);
  // Keep the established 1-vs-4 validation when no explicit width was requested.
  const int replayThreads = opts.cpuThreads > 0 ? opts.cpuThreads : 4;
  auto cpuBackend = cryo::conduction::makeConductionBackend(
      cryo::conduction::BackendPreference::Cpu, replayThreads);
  const auto r4 = run(cpuBackend.get(), 0);
  const std::string d1 = canonicalTransientResultJson(r1).dump();
  const std::string d4 = canonicalTransientResultJson(r4).dump();
  const bool replayOk = d1 == d4;

  std::printf("transient: ok=%d cancelled=%d steps=%zu peakTj=%.3f K; byte-replay(threads 1 vs %d)=%s\n",
              r1.ok ? 1 : 0, r1.cancelled ? 1 : 0, r1.timeS.size(), r1.peakTjK,
              replayThreads, replayOk ? "MATCH" : "MISMATCH");
  if (!r1.poolPressurePa.empty()) {
    std::printf(
        "transient: pool P %.0f -> %.0f Pa (peak %.0f), Tsat %.2f -> %.2f K, boil-off %.4g kg, "
        "level %.3f -> %.3f%s\n",
        r1.poolPressurePa.front(), r1.poolPressurePa.back(),
        r1.poolPeakPressurePa.value_or(r1.poolPressurePa.back()), r1.poolTsatK.front(),
        r1.poolTsatK.back(), r1.poolBoilOffKg.value_or(0.0), r1.poolLevelFraction.front(),
        r1.poolLevelFraction.back(),
        r1.poolCapacityExceededDurationS.has_value() && *r1.poolCapacityExceededDurationS > 0
            ? " [capacity exceeded]"
            : "");
    if (r1.poolCapacityExceededEnterS.has_value())
      std::printf("transient: pool capacity exceeded from t = %.3f s for %.3f s total\n",
                  *r1.poolCapacityExceededEnterS,
                  r1.poolCapacityExceededDurationS.value_or(0.0));
  }
  if (r1.error.has_value())
    std::printf("transient: result carries error/refusal: %s\n", r1.error->c_str());

  // ---- optional CPU-vs-GPU tolerance comparison (NATIVE_GATES precedent) ----------------------
  bool gpuOk = true;
  // E19 no-cap (ruling 18): the backend sets its fallback reason DURING a solve (the Uniform GPU
  // buffer guard, or a device failure), so it is read after the GPU march and its re-march. A
  // march that ran on the CPU is not GPU evidence: it SKIPs (125) where it would otherwise pass,
  // after the dump and every FAIL gate below. fallbackReason() reflects the backend's LAST solve
  // only, so a march whose early steps fell back and whose last solve ran on the GPU is not seen.
  std::string gpuFallback;
  if (wantGpu && gpuBackend != nullptr) {
    const auto rGpu = run(gpuBackend.get(), 0);
    const double dTmax = seriesMaxAbsDiff(r1.TmaxK, rGpu.TmaxK);
    const double dTbase = seriesMaxAbsDiff(r1.TbaseAvgK, rGpu.TbaseAvgK);
    constexpr double kTolK = 1e-3;  // the conduction CPU-vs-GPU |ΔT|∞ gate
    gpuOk = dTmax <= kTolK && dTbase <= kTolK;
    std::printf("transient: CPU-vs-GPU |ΔTmax|=%.3g K |ΔTbase|=%.3g K (tol %.1g K) = %s\n", dTmax,
                dTbase, kTolK, gpuOk ? "OK" : "EXCEEDED");
    // N-5 (β discharge): GPU-backed scrub byte-equality — every ring keyframe of the GPU march
    // must be reproduced BIT-FOR-BIT by a GPU re-march from the seed frame alone (ring vs
    // GPU-re-march, the exact gap the α review recorded: all byte gates were CPU-only).
    // The ring compare used to be gated on `rGpu.ok && !rGpu.keyframes.empty()`, which made it
    // self-disabling in two directions. (a) A design that refuses does so SYMMETRICALLY — every
    // refusal site is in buildMarchContext, before the backend is touched — so both marches
    // returned empty series, seriesMaxAbsDiff scored 0.0 (it returns +inf only on a SIZE
    // mismatch), the tolerance line printed "= OK", and this whole block was skipped: a pass with
    // nothing compared. (b) A mid-march abort returns ok=false WITH a populated ring, so `rGpu.ok`
    // also skipped a compare that could have run. Requiring a non-empty ring instead — and failing
    // if it is empty — closes both. The asymmetric case (a real shader/CG regression) was always
    // caught, because unequal series lengths give +inf.
    if (rGpu.keyframes.empty()) {
      std::fprintf(stderr,
                   "transient: FAIL — the GPU march produced no keyframe ring, so the N-5 "
                   "ring-vs-re-march byte gate could not run (ok=%d)\n",
                   rGpu.ok ? 1 : 0);
      gpuOk = false;
    }
    if (!rGpu.keyframes.empty()) {
      bool remarchOk = true;
      cryo::plate::TransientResult gpuSeedOnly = rGpu;
      gpuSeedOnly.keyframes.assign(1, rGpu.keyframes.front());
      for (const cryo::plate::TransientKeyframe& kf : rGpu.keyframes) {
        const std::vector<double> f = cryo::plate::remarchFieldAtStep(
            tin, spec, gpuSeedOnly, kf.stepIndex, seedTable, gpuBackend.get(), 0);
        const bool same =
            f.size() == kf.T.size() &&
            (f.empty() ||
             std::memcmp(f.data(), kf.T.data(), f.size() * sizeof(double)) == 0);
        remarchOk = remarchOk && same;
      }
      std::printf("transient: GPU ring-vs-re-march byte-equality over %zu keyframes = %s\n",
                  rGpu.keyframes.size(), remarchOk ? "MATCH" : "MISMATCH");
      gpuOk = gpuOk && remarchOk;
    }
    gpuFallback = gpuBackend->fallbackReason();
  }

  // ---- canonical dump ------------------------------------------------------------------------
  if (!opts.dumpTransientJson.empty()) {
    std::ofstream out(opts.dumpTransientJson, std::ios::binary);
    if (!out) {
      std::fprintf(stderr, "transient: cannot open --dump-transient-json '%s'\n",
                   opts.dumpTransientJson.c_str());
      return 1;
    }
    out << d1 << '\n';
    if (!out) {
      std::fprintf(stderr, "transient: dump write failed\n");
      return 1;
    }
    std::printf("transient: wrote %s\n", opts.dumpTransientJson.c_str());
  }

  // A refusal (ok=false) is a WELL-FORMED deterministic outcome to capture (e.g. the α
  // TRANSIENT_MATERIAL_INCAPABLE / UNSUPPORTED_MODE refusals), so this COMMAND fails only on a
  // determinism defect: a byte-replay mismatch or a GPU tolerance breach. Numeric correctness is
  // gated by the additive plate-e9-* golden family.
  //
  // NOTE the exit code is therefore NOT sufficient on its own, which is how
  // `cryostudio::transient_cli` sat green for an entire epic while comparing two identical
  // refusals. The ctest registrations now carry a PASS_REGULAR_EXPRESSION requiring
  // `ok=1 ... steps=[1-9]`, so a refusal (or a wrong-runner fallthrough that never marches) fails
  // the GATE even though the command still exits 0. Keep that pairing if you touch either side.
  if (!replayOk) {
    std::fprintf(stderr, "transient: FAIL — byte-replay is NOT identical across thread counts\n");
    return 1;
  }
  if (!gpuOk) {
    std::fprintf(stderr, "transient: FAIL — CPU-vs-GPU tolerance exceeded\n");
    return 1;
  }
  if (!gpuFallback.empty()) {
    std::fprintf(stderr, "transient: SKIP — %s\n", gpuFallback.c_str());
    return 125;
  }
  return 0;
}

}  // namespace cryostudio
