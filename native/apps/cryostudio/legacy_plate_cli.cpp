// ============================================================================================
// legacy_plate_cli.cpp — window-free retained Plate artifact and async self-test commands.
// ============================================================================================
#include "legacy_plate_cli.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "cli_options.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/app/host_memory.hpp"  // E19 no-cap: the per-run host memory budget
#include "cryo/app/plate_field_view.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/stl.hpp"
#include "design_file.hpp"
#include "plate_visualization.hpp"
#include "render3d.hpp"
#include "solver_thread.hpp"

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/plate/channels/satTable.hpp"
#include "cryo/props.hpp"
#endif

namespace cryostudio {
namespace {

bool writeBmp(const std::string& path, int width, int height,
              const std::vector<std::array<uint8_t, 4>>& rgba) {
  if (width <= 0 || height <= 0 ||
      rgba.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
    return false;
  }
  const int rowBytes = width * 3;
  const int padding = (4 - (rowBytes % 4)) % 4;
  const int imageSize = (rowBytes + padding) * height;
  const int fileSize = 54 + imageSize;
  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) return false;
  auto writeU16 = [&](int value) {
    const unsigned char bytes[2] = {static_cast<unsigned char>(value & 0xFF),
                                    static_cast<unsigned char>((value >> 8) & 0xFF)};
    std::fwrite(bytes, 1, 2, file);
  };
  auto writeU32 = [&](int value) {
    const unsigned char bytes[4] = {
        static_cast<unsigned char>(value & 0xFF),
        static_cast<unsigned char>((value >> 8) & 0xFF),
        static_cast<unsigned char>((value >> 16) & 0xFF),
        static_cast<unsigned char>((value >> 24) & 0xFF)};
    std::fwrite(bytes, 1, 4, file);
  };
  std::fputc('B', file);
  std::fputc('M', file);
  writeU32(fileSize);
  writeU16(0);
  writeU16(0);
  writeU32(54);
  writeU32(40);
  writeU32(width);
  writeU32(height);
  writeU16(1);
  writeU16(24);
  writeU32(0);
  writeU32(imageSize);
  writeU32(2835);
  writeU32(2835);
  writeU32(0);
  writeU32(0);
  const unsigned char zero[3] = {0, 0, 0};
  for (int row = height - 1; row >= 0; --row) {
    for (int column = 0; column < width; ++column) {
      const auto& color = rgba[static_cast<std::size_t>(column) +
                               static_cast<std::size_t>(width) *
                                   static_cast<std::size_t>(row)];
      const unsigned char bgr[3] = {color[2], color[1], color[0]};
      std::fwrite(bgr, 1, 3, file);
    }
    if (padding != 0) std::fwrite(zero, 1, static_cast<std::size_t>(padding), file);
  }
  std::fclose(file);
  return true;
}

cryo::PlateSimInput sampleInput() {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material.k = 390;
  input.material.name = "copper";
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect source;
  source.x = 0.01;
  source.y = 0.01;
  source.w = 0.04;
  source.d = 0.04;
  source.power = 200;
  input.load.sources.push_back(source);
  return input;
}

#ifdef CRYO_HAVE_COOLPROP
cryo::SatTable buildSaturationTable(cryo::PlateSimInput& input) {
  static std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  std::vector<cryo::SimWarning> warnings;
  if (!input.channels.has_value() && input.flooded.has_value()) {
    const cryo::FloodedPoolSpec& flooded = *input.flooded;
    // D-E8γ-4 (γ-review lens2 MINOR): the flooded prep builds in the 'eos' column mode exactly as
    // solver_thread.cpp does — an EOS-only fluid (R1150) must also solve on this legacy headless
    // path. The channels branch below stays Full (E1 needs transport).
    return cryo::buildSatTable(*props, flooded.refrigerant, 0.4 * flooded.pressure,
                               1.6 * flooded.pressure, 128, warnings,
                               cryo::SatTableColumns::Eos);
  }
  cryo::ChannelFlowSpec& channels = *input.channels;
  cryo::SatTable table = cryo::buildSatTable(*props, channels.refrigerant,
                                             0.4 * channels.inletPressure,
                                             1.6 * channels.inletPressure, 128, warnings);
  if (channels.inletQuality.has_value()) {
    cryo::plate::SatInterp interpolation = cryo::plate::makeSatInterp(table);
    const cryo::plate::SatSample sample = interpolation.at(channels.inletPressure);
    const double quality = std::min(1.0, std::max(0.0, *channels.inletQuality));
    channels.inletEnthalpy = sample.hF + quality * sample.hfg;
  }
  return table;
}
#endif

std::optional<cryo::PlateSimInput> inputFromDesign(const std::string& path,
                                                   const std::string& meshPath,
                                                   std::optional<cryo::SatTable>& table,
                                                   std::string& error) {
  table.reset();
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    error = "cannot open design file: " + path;
    return std::nullopt;
  }
  std::ostringstream bytes;
  bytes << file.rdbuf();
  cryo::DesignFile design;
  const cryo::DesignOpenResult opened = design.open(bytes.str());
  if (!opened.ok) {
    error = "design parse: " + opened.error;
    return std::nullopt;
  }

  // D-E14-19 (Q1, owner decision 2026-09-26): "no stored plate.meshImport block" is the
  // definition of a FRESH import here -- the design has never been through the import
  // pipeline (importPlateMesh / deriveImportedMesh) that would have persisted one, even at
  // its all-default shape. That is distinct from a design that DOES carry a meshImport block
  // whose fields happen to equal the identity spelling ("-z"/false/[]) -- that block is a
  // SAVED state (the struct's own absent/identity default, app_state.hpp:257) and must keep
  // meaning "no transform applied": flipping it would silently re-orient a saved design.
  bool hasMeshImportBlock = false;
  if (!meshPath.empty()) {
    const nlohmann::ordered_json& document = design.document();
    hasMeshImportBlock = document.contains("plate") && document["plate"].is_object() &&
                         document["plate"].contains("meshImport");
    if (hasMeshImportBlock) {
      const nlohmann::ordered_json& meshImport = document["plate"]["meshImport"];
      const bool identity =
          meshImport.is_object() &&
          (!meshImport.contains("loadFace") || meshImport["loadFace"] == "-z") &&
          (!meshImport.contains("center") || meshImport["center"] == false) &&
          (!meshImport.contains("hiddenBodies") ||
           (meshImport["hiddenBodies"].is_array() && meshImport["hiddenBodies"].empty()));
      if (!identity) {
        error = "design carries mesh-import transforms (plate.meshImport) that the raw --mesh "
                "override does not apply; import the STL in the app (or use --import-stl with the "
                "plate-e2e flags) so the saved rotation/visibility/centering take effect.";
        return std::nullopt;
      }
    }
  }

  std::optional<cryo::TriangleMesh> meshOverride;
  if (!meshPath.empty()) {
    std::ifstream meshFile(meshPath, std::ios::binary);
    if (!meshFile) {
      error = "cannot open mesh file: " + meshPath;
      return std::nullopt;
    }
    const std::vector<uint8_t> meshBytes((std::istreambuf_iterator<char>(meshFile)),
                                         std::istreambuf_iterator<char>());
    cryo::TriangleMesh mesh = cryo::plate::parseSTL(meshBytes);
    if (mesh.positions.size() < 9) {
      error = "mesh file has no triangles: " + meshPath;
      return std::nullopt;
    }
    if (!hasMeshImportBlock) {
      // Owner (2026-09-26, Q1): "anything that loads a STL/STEP loads by -y by default." This
      // is the legacy CLI's fresh-import door; unify it with the desktop app's fresh-import
      // default (geometry_panel.cpp, already NegY) instead of the engine's -z identity. A
      // design carrying an explicit meshImport block -- including one spelled "-z" -- is
      // never rotated here; see the identity check above.
      const cryo::app::FaceRotation freshImportRotation =
          cryo::app::loadFaceRotation(cryo::app::LoadFace::NegY);
      mesh = cryo::plate::rotateMesh90(mesh, freshImportRotation.axis, freshImportRotation.turns);
    }
    meshOverride = std::move(mesh);
  }

  cryo::plate::DesignLowerResult lowered =
      cryo::plate::lowerDesign(design, std::move(meshOverride));
  if (!lowered.ok) {
    error = lowered.error;
    return std::nullopt;
  }
  if (lowered.needsSatTable) {
#ifdef CRYO_HAVE_COOLPROP
    try {
      table = buildSaturationTable(lowered.input);
    } catch (const std::exception& exception) {
      error = std::string("saturation-table build failed: ") + exception.what();
      return std::nullopt;
    }
#else
    error = lowered.input.channels.has_value()
                ? "design enables channels (E1); this shell was built without CoolProp. Rebuild "
                  "with CRYO_BUILD_COOLPROP=ON to solve channels, or disable channels for an E0 "
                  "solve."
                : "design uses the floodedPool wetted mode (E4); this shell was built without "
                  "CoolProp. Rebuild with CRYO_BUILD_COOLPROP=ON to build the pool saturation "
                  "table, or switch the wetted mode.";
    return std::nullopt;
#endif
  }
  error.clear();
  return lowered.input;
}

std::optional<cryo::PlateSimInput> commandInput(const Options& opts,
                                                std::optional<cryo::SatTable>& table,
                                                const char* diagnosticPrefix) {
  // E19 no-cap: this machine's per-run budget (CRYO_HOST_MEMORY_BYTES overrides it).
  const std::optional<std::uint64_t> budget = cryo::app::hostRunBudgetFromEnvironment();
  cryo::PlateSimInput input = sampleInput();
  input.hostMemoryBudgetBytes = budget;
  if (opts.openPath.empty()) return input;
  std::string error;
  std::optional<cryo::PlateSimInput> loaded =
      inputFromDesign(opts.openPath, opts.meshPath, table, error);
  if (!loaded) {
    std::fprintf(stderr, "%s: %s\n", diagnosticPrefix, error.c_str());
    return std::nullopt;
  }
  loaded->hostMemoryBudgetBytes = budget;
  return loaded;
}

}  // namespace

int runFieldDumpCommand(const Options& opts) {
  std::optional<cryo::SatTable> table;
  std::optional<cryo::PlateSimInput> input = commandInput(opts, table, "dump");
  if (!input) return 1;
  if (!opts.openPath.empty()) {
    std::printf("opened design %s (%s)\n", opts.openPath.c_str(), table ? "E1" : "E0");
  }
  auto backend = cryo::conduction::makeConductionBackend(
      cryo::conduction::BackendPreference::Cpu, opts.cpuThreads);
  const cryo::PlateSimResult result = cryo::plate::simulatePlate(*input, table, backend.get());
  if (!result.ok) {
    std::fprintf(stderr, "dump: solve failed\n");
    return 1;
  }
  if(result.adaptive) {
    const auto& field=*result.adaptive;
    if(field.cells.empty()) {std::fprintf(stderr,"dump: adaptive field is empty\n");return 1;}
    std::array<std::array<double,3>,2> bounds{field.cells.front().min,field.cells.front().max};
    double low=std::numeric_limits<double>::infinity(),high=-low;
    for(const auto& cell:field.cells)if(!cell.excluded) {
      for(size_t d=0;d<3;++d){bounds[0][d]=std::min(bounds[0][d],cell.min[d]);bounds[1][d]=std::max(bounds[1][d],cell.max[d]);}
      if(std::isfinite(cell.temperature)){low=std::min(low,cell.temperature);high=std::max(high,cell.temperature);}
    }
    cryo::app::PlateFieldIdentity identity;
    identity.method=cryo::app::PlateFieldMethod::Adaptive;identity.physicalRevision=field.physicalFingerprint;
    identity.topology=field.meshFingerprint;identity.field="cli-result";identity.run="cli";
    auto view=cryo::app::makeAdaptivePlateFieldView(std::make_shared<const cryo::PlateSimResult>(result),identity);
    if(!view.view){std::fprintf(stderr,"dump: adaptive physical field validation failed\n");return 1;}
    const double spanX=bounds[1][0]-bounds[0][0],spanY=bounds[1][1]-bounds[0][1],longest=std::max(spanX,spanY);
    const int width=std::clamp(static_cast<int>(std::lround(512*spanX/longest)),1,512);
    const int height=std::clamp(static_cast<int>(std::lround(512*spanY/longest)),1,512);
    const double plane=bounds[0][2]+.5*(bounds[1][2]-bounds[0][2]);
    const auto section=ui::extractPlatePhysicalSlice(*view.view,bounds,ui::SliceAxis::Z,plane,width,height);
    if(section.raster.status!=cryo::app::PlateRasterStatus::Complete ||
        !writeBmp(opts.dumpFieldPath,width,height,colorizeSliceData(section.slice,std::array<double,2>{low,high}))) {
      std::fprintf(stderr,"dump: adaptive section write failed\n");return 1;
    }
    std::printf("dumped %dx%d display samples at world z=%.9g m to %s (Adaptive, %zu solved leaves)\n",
        width,height,plane,opts.dumpFieldPath.c_str(),field.cells.size());
    return 0;
  }
  const int slice = result.grid.nz / 2;
  const auto pixels = colorizePlateSlice(result, slice);
  if (!writeBmp(opts.dumpFieldPath, result.grid.nx, result.grid.ny, pixels)) {
    std::fprintf(stderr, "dump: BMP write failed\n");
    return 1;
  }
  std::printf("dumped %dx%d field slice z=%d to %s (Tmax %.2f K, Rjc %.4f K/W)\n",
              result.grid.nx, result.grid.ny, slice, opts.dumpFieldPath.c_str(), result.Tmax,
              result.Rjc);
  return 0;
}

int runSurface3dDumpCommand(const Options& opts) {
  std::optional<cryo::SatTable> table;
  std::optional<cryo::PlateSimInput> input = commandInput(opts, table, "dump-3d");
  if (!input) return 1;
  if (!opts.openPath.empty()) {
    std::printf("opened design %s (%s)\n", opts.openPath.c_str(), table ? "E1" : "E0");
  }
  auto backend = cryo::conduction::makeConductionBackend(
      cryo::conduction::BackendPreference::Cpu, opts.cpuThreads);
  const cryo::PlateSimResult result = cryo::plate::simulatePlate(*input, table, backend.get());
  if (!result.ok) {
    std::fprintf(stderr, "dump-3d: solve failed\n");
    return 1;
  }
  constexpr int kWidth = 900;
  constexpr int kHeight = 675;
  const std::vector<std::array<uint8_t, 4>> pixels =
      renderSurface3D(result, kWidth, kHeight, opts.camAz, opts.camEl);
  if (!writeBmp(opts.dump3dPath, kWidth, kHeight, pixels)) {
    std::fprintf(stderr, "dump-3d: BMP write failed\n");
    return 1;
  }
  std::printf("dumped %dx%d 3D %s render to %s (Tmax %.2f K)\n", kWidth, kHeight,
              result.adaptive ? "physical adaptive-patch" : "surface-voxel",opts.dump3dPath.c_str(), result.Tmax);
  return 0;
}

int runLegacyPlateAsyncCommand(const Options& opts) {
  std::optional<cryo::SatTable> table;
  std::optional<cryo::PlateSimInput> input = commandInput(opts, table, "async");
  if (!input) return 1;
  auto backend = cryo::conduction::makeConductionBackend(
      cryo::conduction::BackendPreference::Cpu, opts.cpuThreads);
  const cryo::PlateSimResult sync = cryo::plate::simulatePlate(*input, table, backend.get());

  SolverThread solver;
  solver.setCpuThreadCount(opts.cpuThreads);
  solver.submit(*input, table);
  std::optional<SolverThread::Done> done;
  for (int i = 0; i < 20000 && !done; ++i) {
    done = solver.takeResult();
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  if (!done || !done->result) {
    std::fprintf(stderr, "async: no result produced\n");
    return 1;
  }
  const cryo::PlateSimResult& result = *done->result;
  const bool matches = result.ok && sync.ok && result.Tmax == sync.Tmax &&
                       result.Rjc == sync.Rjc && result.iterations == sync.iterations;
  std::printf("async solve: ok=%d Tmax %.2f K Rjc %.4f K/W %d iters; matches sync=%d\n",
              result.ok ? 1 : 0, result.Tmax, result.Rjc, result.iterations, matches ? 1 : 0);
  return result.ok && matches ? 0 : 1;
}

}  // namespace cryostudio
