#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace cryostudio {

/// Immutable, camera-independent world-space SI geometry. The renderer retains the scene owner;
/// camera-only frames never rebuild, traverse or upload these arrays.
struct SurfaceVertex {
  std::array<float, 3> position{};
  std::array<float, 3> normal{};
  std::array<float, 3> color{1, 1, 1};
};
static_assert(sizeof(SurfaceVertex) == 9 * sizeof(float));

struct SurfaceDraw {
  std::uint32_t firstIndex{0};
  std::uint32_t indexCount{0};
  std::array<float, 4> rgba{1, 1, 1, 1};
  bool translucent{false};
  /// Object-level transparency sorting uses this center; vertex/index arrays remain untouched.
  std::array<double, 3> center{};
};

struct SurfaceScene {
  std::vector<SurfaceVertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<SurfaceDraw> draws;
  std::array<float, 4> clearColor{28.0f / 255.0f, 28.0f / 255.0f, 34.0f / 255.0f, 1};
  float ambient{0.32f};
};

struct SurfaceRenderStats {
  std::uint64_t geometryUploads{0};
  std::uint64_t geometryBytesUploaded{0};
  std::uint64_t renderSubmissions{0};
  std::uint64_t uniformBytesUploaded{0};
  std::uint64_t readbacks{0};
  std::uint64_t slotWaits{0};
};

}  // namespace cryostudio
