// ============================================================================================
// plate_e2e_cli.cpp — transform-aware Plate input, prep, solve, async, and dump gates.
// ============================================================================================
#include "plate_e2e_cli.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "bath_fluids.hpp"  // cryo::plate::bathFluidUsesTable (libs/plate/src, reached via CMake)
#include "cli_options.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/conduction.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "design_file.hpp"
#include "plate_cli_json.hpp"
#include "plate_import.hpp"
#include "solver_thread.hpp"

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/props.hpp"
#endif

namespace cryostudio {

int runPlateE2eCommand(const Options& opts) {
  if (opts.openPath.empty()) {
    std::fprintf(stderr, "plate-e2e: --open <design.json> is required\n");
    return 1;
  }
  std::ifstream file(opts.openPath, std::ios::binary);
  if (!file) {
    std::fprintf(stderr, "plate-e2e: cannot open design %s\n", opts.openPath.c_str());
    return 1;
  }
  std::ostringstream stream;
  stream << file.rdbuf();
  const std::string designBytes = stream.str();

  cryo::app::AppState app;
  cryo::app::AppState::LoadResult loaded = app.loadDesign(designBytes);
  if (!loaded.ok) {
    std::fprintf(stderr, "plate-e2e: design load: %s\n", loaded.error.c_str());
    return 1;
  }

  if (opts.plateUseSample) {
    app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                     std::string(cryo::plate::kSampleMeshName));
  }

  if (!opts.importStl.empty()) {
    std::string importError;
    if (!importStlIntoApp(app, opts.importStl, importError)) {
      std::fprintf(stderr, "plate-e2e: import-stl: %s\n", importError.c_str());
      return 1;
    }
  }

  if (!opts.checkPlateMesh.empty()) {
    double expectedWidth = 0;
    double expectedDepth = 0;
    double expectedHeight = 0;
    double tolerance = 0;
    if (std::sscanf(opts.checkPlateMesh.c_str(), "%lfx%lfx%lf,%lf", &expectedWidth,
                    &expectedDepth, &expectedHeight, &tolerance) != 4) {
      std::fprintf(stderr, "plate-e2e: --check-plate-mesh expects WxDxH,tol in mm\n");
      return 1;
    }
    if (!app.plate.meshBounds.has_value()) {
      std::fprintf(stderr, "plate-e2e: check-plate-mesh: no session mesh\n");
      return 1;
    }
    const auto& bounds = *app.plate.meshBounds;
    const double width = (bounds[1][0] - bounds[0][0]) * 1e3;
    const double depth = (bounds[1][1] - bounds[0][1]) * 1e3;
    const double height = (bounds[1][2] - bounds[0][2]) * 1e3;
    const bool matches = std::abs(width - expectedWidth) <= tolerance &&
                         std::abs(depth - expectedDepth) <= tolerance &&
                         std::abs(height - expectedHeight) <= tolerance;
    std::printf("plate-e2e: check-plate-mesh %s (%.1f x %.1f x %.1f mm vs %s)\n",
                matches ? "OK" : "FAIL", width, depth, height, opts.checkPlateMesh.c_str());
    if (!matches) return 1;
  }

  app.engineReady({});
  std::optional<cryo::app::PlateRunRequest> plateRun = app.beginRunPlate();
  if (!plateRun) {
    std::fprintf(stderr,
                 "plate-e2e: beginRunPlate returned nullopt (no mesh or engine busy; pass "
                 "--plate-use-sample)\n");
    return 1;
  }
  std::optional<cryo::PlateSimInput> input = plateRun->input;
  const cryo::app::EngineJobToken token = plateRun->token;

  if (opts.checkInputVsLower) {
    const std::optional<cryo::PlateSimInput>& uiInput = input;
    if (!uiInput) {
      std::fprintf(stderr,
                   "plate-e2e: check-input-vs-lower: beginRunPlate returned nullopt (no mesh — "
                   "pass --plate-use-sample)\n");
      return 1;
    }
    cryo::DesignFile design;
    const cryo::DesignOpenResult opened = design.open(designBytes);
    if (!opened.ok) {
      std::fprintf(stderr, "plate-e2e: lower open: %s\n", opened.error.c_str());
      return 1;
    }
    std::optional<cryo::TriangleMesh> lowerMesh;
    if (!opts.importStl.empty()) {
      if (!app.plate.mesh) {
        std::fprintf(stderr,
                     "plate-e2e: check-input-vs-lower: import produced no visible mesh\n");
        return 1;
      }
      lowerMesh = *app.plate.mesh;
    }
    const cryo::plate::DesignLowerResult lowered =
        cryo::plate::lowerDesign(design, std::move(lowerMesh));
    if (!lowered.ok) {
      std::fprintf(stderr, "plate-e2e: lowerDesign: %s\n", lowered.error.c_str());
      return 1;
    }
    const nlohmann::json uiJson = canonicalPlateInputJson(*uiInput);
    const nlohmann::json loweredJson = canonicalPlateInputJson(lowered.input);
    const bool matches = uiJson == loweredJson;
    std::printf("plate-e2e: check-input-vs-lower = %s\n", matches ? "MATCH" : "MISMATCH");
    if (!matches) {
      std::fprintf(stderr, "plate-e2e: new-UI-path input != lowerDesign input:\n%s\n",
                   nlohmann::json::diff(loweredJson, uiJson).dump(2).c_str());
      return 1;
    }
  }

  if (!input) {
    std::fprintf(stderr,
                 "plate-e2e: run-plate: beginRunPlate returned nullopt (no mesh — pass "
                 "--plate-use-sample)\n");
    return 1;
  }
  cryo::PlateSimInput solvedInput = *input;
  const bool needsFloodedPrep =
      input->wettedMode == cryo::WettedMode::FloodedPool && input->flooded.has_value();
  // Cap-review MAJOR 1 (E7α app wiring): a nucleatePool bath on a CoolProp-sourced fluid needs its
  // pool SatTable built by the prep; naturalConvection / embedded-table fluids stay props-less
  // (the plain branch), mirroring the doAuto worker predicate.
  const bool needsBathPrep = input->wettedMode == cryo::WettedMode::Bath &&
                             input->bath.has_value() &&
                             input->bath->family == cryo::BathFamily::NucleatePool &&
                             !cryo::plate::bathFluidUsesTable(input->bath->fluid);

  // This owner must outlive the nested SolverThread below. The worker receives only a non-owning
  // pointer so sync/async use one Vulkan context and one process-global volk dispatch table.
  std::unique_ptr<cryo::conduction::ConductionBackend> syncBackend;
  if (opts.plateBackend == "gpu") {
    syncBackend =
        cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Gpu);
    if (!syncBackend->fallbackReason().empty()) {
      std::fprintf(stderr, "plate-e2e: SKIP — %s\n", syncBackend->fallbackReason().c_str());
      return 125;
    }
  }

  if (input->channels.has_value() || needsFloodedPrep || needsBathPrep) {
#ifdef CRYO_HAVE_COOLPROP
    std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    // preparePlateRun mirrors the web engine.worker runPlate dispatch (channels-by-phase incl. E7ζ
    // supercritical | bath | flooded): a supercritical spec builds its dense CO2 table (or emits
    // the SC_SUBCRITICAL_PRESSURE refusal) and a nucleatePool bath builds its pool SatTable
    // instead of silently degrading (review contracts#1; cap-review MAJOR 1).
    PlatePrepResult prepared = preparePlateRun(*props, *input);
    solvedInput = prepared.input;
    cryo::PlateSimResult result = cryo::plate::simulatePlate(
        prepared.input, prepared.table, syncBackend.get(), {}, prepared.liquidTable,
        prepared.scTable);
    for (cryo::SimWarning& warning : prepared.warnings) {
      result.warnings.push_back(std::move(warning));
    }
    app.finishRunPlate(token, std::make_shared<cryo::PlateSimResult>(std::move(result)));
#else
    app.failRunPlate(
        token,
        input->channels.has_value()
            ? "plate channels (E1) unavailable — this shell was built without CoolProp. Rebuild "
              "with CRYO_BUILD_COOLPROP=ON to solve channels, or disable channels for an E0 solve."
        : needsBathPrep
            ? "plate bath unavailable for this fluid — this shell was built without CoolProp. "
              "Rebuild with CRYO_BUILD_COOLPROP=ON to build the pool saturation table, or pick a "
              "table/naturalConvection bath fluid."
            : "flooded pool unavailable — this shell was built without CoolProp. Rebuild with "
              "CRYO_BUILD_COOLPROP=ON to build the pool saturation table.");
#endif
  } else {
    cryo::PlateSimResult result =
        cryo::plate::simulatePlate(*input, std::nullopt, syncBackend.get());
    app.finishRunPlate(token, std::make_shared<cryo::PlateSimResult>(std::move(result)));
  }

  const std::shared_ptr<const cryo::PlateSimResult> sync = app.plate.result;
  if (!sync) {
    std::fprintf(stderr, "plate-e2e: run-plate produced no result\n");
    return 1;
  }
  std::printf("plate-e2e: run-plate ok=%d Tmax %.2f K Rjc %.4f K/W %d iters\n",
              sync->ok ? 1 : 0, sync->Tmax, sync->Rjc, sync->iterations);

  bool critical = false;
  for (const cryo::SimWarning& warning : sync->warnings) {
    critical = critical || warning.severity == cryo::WarningSeverity::Critical;
  }
  if (!sync->ok || critical ||
      (input->channels.has_value() && !sync->channels.has_value())) {
    std::fprintf(stderr,
                 "plate-e2e: FAIL — solve degraded (ok=%d critical=%d channels expected=%d "
                 "present=%d)\n",
                 sync->ok ? 1 : 0, critical ? 1 : 0, input->channels.has_value() ? 1 : 0,
                 sync->channels.has_value() ? 1 : 0);
    return 1;
  }

  const std::string syncJson = canonicalPlateResultJson(*sync).dump();
  if (opts.plateAsync) {
    SolverThread solver;
    if (syncBackend != nullptr) solver.setInjectedBackend(syncBackend.get());
    solver.submitPlateAuto(*input);
    std::optional<SolverThread::Done> done;
    for (int i = 0; i < 20000 && !done; ++i) {
      done = solver.takePlateAutoResult();
      if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!done || !done->result) {
      std::fprintf(stderr, "plate-e2e: async produced no result\n");
      return 1;
    }
    const std::string asyncJson = canonicalPlateResultJson(*done->result).dump();
    const bool bytesMatch = asyncJson == syncJson;
    std::printf("plate-e2e: async ok=%d; matches sync=%d\n", done->result->ok ? 1 : 0,
                bytesMatch ? 1 : 0);
    if (!bytesMatch) {
      std::fprintf(stderr, "plate-e2e: FAIL — async result is NOT byte-identical to sync\n");
      return 1;
    }
  }

  if (!opts.dumpPlateJson.empty()) {
    nlohmann::json document;
    document["input"] = canonicalPlateInputJson(solvedInput);
    document["result"] = canonicalPlateResultJson(*sync);
    std::ofstream output(opts.dumpPlateJson, std::ios::binary);
    if (!output) {
      std::fprintf(stderr, "plate-e2e: cannot open --dump-plate-json '%s'\n",
                   opts.dumpPlateJson.c_str());
      return 1;
    }
    output << document.dump() << '\n';
    if (!output) {
      std::fprintf(stderr, "plate-e2e: dump write failed\n");
      return 1;
    }
    std::printf("plate-e2e: wrote %s\n", opts.dumpPlateJson.c_str());
  }
  return 0;
}

}  // namespace cryostudio
