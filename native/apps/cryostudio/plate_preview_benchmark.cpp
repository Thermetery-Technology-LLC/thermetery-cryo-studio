#include "plate_preview_benchmark.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/stl.hpp"
#include "plate_surface_scene.hpp"
#include "render3d.hpp"
#include "workshop_renderer.hpp"

namespace cryostudio {

// Diagnostic boundary only: no timings influence geometry, camera inputs, physics or test
// acceptance. Measure the old software raster and the resident-GPU path on identical views.
int benchmarkPlatePreview() {
  using Clock = std::chrono::steady_clock;
  const auto elapsedMs = [](Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
  };
  std::string error;
  auto renderer = WorkshopRenderer::createSurfaceless(error);
  if (!renderer) { std::fprintf(stderr, "surface benchmark unavailable: %s\n", error.c_str()); return 125; }
  const auto mesh = cryo::plate::generateSamplePlate();
  const auto bounds = cryo::plate::meshBounds(mesh);
  const std::vector<CadSurfaceRef> surfaces{{&mesh.positions, false}};
  const auto scene = std::make_shared<const SurfaceScene>(ui::buildPlateSurfaceScene(
      nullptr, surfaces, ui::PlateSurfaceMode::CadPreview));
  const std::array<double, 3> center{(bounds.min[0] + bounds.max[0]) / 2,
      (bounds.min[1] + bounds.max[1]) / 2, (bounds.min[2] + bounds.max[2]) / 2};
  const double extent = std::max({bounds.max[0] - bounds.min[0],
      bounds.max[1] - bounds.min[1], bounds.max[2] - bounds.min[2]});
  constexpr int cpuFrames = 16, gpuFrames = 120;
  std::printf("sample triangles: %zu; GPU geometry vertices: %zu\n", mesh.positions.size() / 9,
                scene->vertices.size());
  for (const auto dimensions : {std::array<int, 2>{1280, 720}, std::array<int, 2>{1920, 1080}}) {
    const int w = dimensions[0], h = dimensions[1];
    auto cameraAt = [&](int i) {
      return makeOrbitCamera(center, extent, w, h, 35.0 + 0.75 * i, 33.0,
                               OrbitNavigation{1, {}, false, true});
    };
    std::vector<double> cpuMs;
    std::uint64_t checksum = 0;
    for (int i = -1; i < cpuFrames; ++i) {
      const auto camera = cameraAt(std::max(i, 0));
      const auto start = Clock::now();
      const auto pixels = renderCadPreview3D(surfaces, bounds.min, bounds.max, w, h,
                                               35 + 0.75 * std::max(i, 0), 33, &camera);
      const double ms = elapsedMs(start);
      if (i >= 0) cpuMs.push_back(ms);
      for (std::size_t j = 0; j < pixels.size(); j += 4096) checksum += pixels[j][0];
    }
    if (!renderer->resize(w, h, error) || !renderer->renderSurfaceScene(scene, cameraAt(0), error)) {
      std::fprintf(stderr, "%s\n", error.c_str()); return 1;
    }
    std::vector<std::array<std::uint8_t, 4>> pixels;
    int rw = 0, rh = 0;
    if (!renderer->readback(pixels, rw, rh, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    const auto before = renderer->surfaceStats();
    const auto start = Clock::now();
    for (int i = 0; i < gpuFrames; ++i) {
      if (!renderer->renderSurfaceScene(scene, cameraAt(i % cpuFrames), error)) {
        std::fprintf(stderr, "%s\n", error.c_str()); return 1;
      }
    }
    const auto afterOrbit = renderer->surfaceStats();
    // Drain actual GPU work once. This deliberately includes the final diagnostic readback
    // cost in the GPU mean; the interactive path performs no readback at all.
    if (!renderer->readback(pixels, rw, rh, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    const double gpuMs = elapsedMs(start) / gpuFrames;
    if (afterOrbit.geometryUploads != before.geometryUploads ||
        afterOrbit.geometryBytesUploaded != before.geometryBytesUploaded ||
        afterOrbit.readbacks != before.readbacks || rw != w || rh != h) {
      std::fprintf(stderr, "FAIL: orbit rebuilt/uploaded/read back geometry or changed resolution\n");
      return 1;
    }
    std::sort(cpuMs.begin(), cpuMs.end());
    const double median = (cpuMs[cpuFrames / 2 - 1] + cpuMs[cpuFrames / 2]) / 2;
    std::printf("%d x %d: CPU raster median %.3f ms (p95 %.3f); GPU orbit mean %.3f ms; "
                "orbit geometry uploads 0, image readbacks 0, uniform bytes/frame %llu; checksum %llu\n",
        w, h, median, cpuMs.back(), gpuMs,
        static_cast<unsigned long long>((afterOrbit.uniformBytesUploaded - before.uniformBytesUploaded) / gpuFrames),
        static_cast<unsigned long long>(checksum));
  }
  return 0;
}

}  // namespace cryostudio
