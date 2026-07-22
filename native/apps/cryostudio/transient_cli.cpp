// ============================================================================================
// transient_cli.cpp — E9/α headless transient march (see transient_cli.hpp).
// ============================================================================================
#include "transient_cli.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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
#include "cryo/conduction.hpp"
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"        // generateSamplePlate
#include "cryo/plate/transient.hpp"   // TransientInput/TransientSpec/runTransient/remarch
#include "plate_import.hpp"           // importStlIntoApp
#include "solver_thread.hpp"          // preparePlateRun (CoolProp-gated pool seed table)

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/props.hpp"
#endif

namespace cryostudio {
namespace {

// FNV-1a 64-bit over the raw bytes of a f64 field — a stable, deterministic per-frame hash. Byte
// equality of the hash ⇔ byte equality of the field, so the byte-replay gate can compare fields
// compactly (a full-field dump would bloat the artifact 600k×).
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
  j["lastStep"] = std::move(last);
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
  const cryo::app::AppState::LoadResult loaded = app.loadDesign(designBytes);
  if (!loaded.ok) {
    std::fprintf(stderr, "transient: design load: %s\n", loaded.error.c_str());
    return 1;
  }

  if (opts.plateUseSample) {
    app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                     std::string(cryo::plate::kSampleMeshName));
  }
  if (!opts.importStl.empty()) {
    std::string importError;
    if (!importStlIntoApp(app, opts.importStl, importError)) {
      std::fprintf(stderr, "transient: import-stl: %s\n", importError.c_str());
      return 1;
    }
  }

  app.engineReady({});
  std::optional<cryo::app::PlateRunRequest> plateRun = app.beginRunPlate();
  if (!plateRun) {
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
  tin.profiles = lowerTransientProfiles(app.plate.transientProfiles);

  // Optional GPU backend for the CPU-vs-GPU tolerance comparison (skip-not-fail when absent).
  std::unique_ptr<cryo::conduction::ConductionBackend> gpuBackend;
  const bool wantGpu = opts.plateBackend == "gpu";
  if (wantGpu) {
    gpuBackend =
        cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Gpu);
    if (!gpuBackend->fallbackReason().empty()) {
      std::fprintf(stderr, "transient: SKIP GPU compare — %s\n",
                   gpuBackend->fallbackReason().c_str());
      return 125;  // no shaderFloat64 device — SKIP, never a spurious fail (SKIP_RETURN_CODE)
    }
  }

  // Pool seeds (floodedPool / nucleatePool bath) need the SatTable built here (the CLI owns props,
  // the plate_e2e sync-path discipline). E0 rigs need none; channels/TEC rigs are refused by
  // runTransient itself.
  std::optional<cryo::SatTable> seedTable;
  const bool needsBathPrep = tin.plate.wettedMode == cryo::WettedMode::Bath &&
                             tin.plate.bath.has_value() &&
                             tin.plate.bath->family == cryo::BathFamily::NucleatePool &&
                             !cryo::plate::bathFluidUsesTable(tin.plate.bath->fluid);
  const bool needsPrep = (tin.plate.wettedMode == cryo::WettedMode::FloodedPool &&
                          tin.plate.flooded.has_value()) ||
                         needsBathPrep;
  if (needsPrep) {
#ifdef CRYO_HAVE_COOLPROP
    std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    PlatePrepResult prep = preparePlateRun(*props, tin.plate);
    tin.plate = std::move(prep.input);
    seedTable = std::move(prep.table);
#else
    std::fprintf(stderr,
                 "transient: pool-mode seed needs CoolProp — rebuild with CRYO_BUILD_COOLPROP=ON, "
                 "or use an E0 (internalChannels/allExceptBase) rig\n");
    return 1;
#endif
  }

  // ---- CPU byte-replay across thread counts (D-N5): two marches must be byte-identical --------
  const cryo::plate::TransientResult r1 =
      cryo::plate::runTransient(tin, spec, {}, seedTable, nullptr, 1);
  const cryo::plate::TransientResult r4 =
      cryo::plate::runTransient(tin, spec, {}, seedTable, nullptr, 4);
  const std::string d1 = canonicalTransientResultJson(r1).dump();
  const std::string d4 = canonicalTransientResultJson(r4).dump();
  const bool replayOk = d1 == d4;

  std::printf("transient: ok=%d cancelled=%d steps=%zu peakTj=%.3f K; byte-replay(threads 1 vs 4)=%s\n",
              r1.ok ? 1 : 0, r1.cancelled ? 1 : 0, r1.timeS.size(), r1.peakTjK,
              replayOk ? "MATCH" : "MISMATCH");
  if (r1.error.has_value())
    std::printf("transient: result carries error/refusal: %s\n", r1.error->c_str());

  // ---- optional CPU-vs-GPU tolerance comparison (NATIVE_GATES precedent) ----------------------
  bool gpuOk = true;
  if (wantGpu && gpuBackend != nullptr) {
    const cryo::plate::TransientResult rGpu =
        cryo::plate::runTransient(tin, spec, {}, seedTable, gpuBackend.get(), 0);
    const double dTmax = seriesMaxAbsDiff(r1.TmaxK, rGpu.TmaxK);
    const double dTbase = seriesMaxAbsDiff(r1.TbaseAvgK, rGpu.TbaseAvgK);
    constexpr double kTolK = 1e-3;  // the conduction CPU-vs-GPU |ΔT|∞ gate
    gpuOk = dTmax <= kTolK && dTbase <= kTolK;
    std::printf("transient: CPU-vs-GPU |ΔTmax|=%.3g K |ΔTbase|=%.3g K (tol %.1g K) = %s\n", dTmax,
                dTbase, kTolK, gpuOk ? "OK" : "EXCEEDED");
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
  // TRANSIENT_MATERIAL_INCAPABLE / UNSUPPORTED_MODE refusals), so the gate fails ONLY on a
  // determinism defect: a byte-replay mismatch or a GPU tolerance breach. Numeric correctness is
  // gated by the additive plate-e9-* golden family (lands with Lane B's march).
  if (!replayOk) {
    std::fprintf(stderr, "transient: FAIL — byte-replay is NOT identical across thread counts\n");
    return 1;
  }
  if (!gpuOk) {
    std::fprintf(stderr, "transient: FAIL — CPU-vs-GPU tolerance exceeded\n");
    return 1;
  }
  return 0;
}

}  // namespace cryostudio
