// ============================================================================================
// plate_visualization.cpp — deterministic solved-temperature slice colorization.
// ============================================================================================
#include "plate_visualization.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "cryo/plate/simulate.hpp"
#include "cryo/plate/viz.hpp"

namespace cryostudio {

std::vector<std::array<uint8_t, 4>> colorizePlateSlice(const cryo::PlateSimResult& result,
                                                       int sliceK) {
  const int nx = result.grid.nx;
  const int ny = result.grid.ny;
  const int nz = result.grid.nz;
  std::vector<std::array<uint8_t, 4>> pixels(static_cast<std::size_t>(std::max(0, nx)) *
                                             static_cast<std::size_t>(std::max(0, ny)));
  if (nx <= 0 || ny <= 0 || nz <= 0) return pixels;
  const int k = std::min(std::max(0, sliceK), nz - 1);
  const auto range = cryo::plate::viz::finiteTempRange(result.solid, result.T);
  const double low = range ? (*range)[0] : 0.0;
  const double high = range ? (*range)[1] : 1.0;
  const double span = high > low ? high - low : 1.0;
  for (int j = 0; j < ny; ++j) {
    for (int i = 0; i < nx; ++i) {
      const std::size_t index =
          static_cast<std::size_t>(i) +
          static_cast<std::size_t>(nx) *
              (static_cast<std::size_t>(j) +
               static_cast<std::size_t>(ny) * static_cast<std::size_t>(k));
      const std::size_t destination =
          static_cast<std::size_t>(i) + static_cast<std::size_t>(nx) * static_cast<std::size_t>(j);
      const float temperature = index < result.T.size() ? result.T[index] : std::nanf("");
      if (std::isfinite(temperature)) {
        const auto color =
            cryo::plate::viz::tempColor((static_cast<double>(temperature) - low) / span);
        pixels[destination] = {static_cast<uint8_t>(std::lround(color[0] * 255)),
                               static_cast<uint8_t>(std::lround(color[1] * 255)),
                               static_cast<uint8_t>(std::lround(color[2] * 255)), 255};
      } else {
        pixels[destination] = {40, 40, 48, 255};
      }
    }
  }
  return pixels;
}

// Viewport/web-twin section renderer — moved here from plate_viewport.cpp's anonymous namespace
// so it is byte-pinned by plate_visualization_test (section-slice review ui MINOR-1). Divergence
// from colorizePlateSlice above is BY DESIGN and recorded in the header.
std::vector<std::array<uint8_t, 4>> colorizeSliceData(
    const ui::PlateSliceData& slice, const std::optional<std::array<double, 2>>& range) {
  std::vector<std::array<uint8_t, 4>> pixels(static_cast<std::size_t>(std::max(0, slice.cols)) *
                                             static_cast<std::size_t>(std::max(0, slice.rows)));
  const double low = range ? (*range)[0] : 0.0;
  const double high = range ? (*range)[1] : 1.0;
  const double span = high > low ? high - low : 1.0;
  const auto toByte = [](double v) { return static_cast<uint8_t>(std::lround(v * 255.0)); };
  for (int r = 0; r < slice.rows; ++r) {
    const int canvasRow = slice.rows - 1 - r;  // physical up (mirror web canvasRow = rows-1-r)
    for (int c = 0; c < slice.cols; ++c) {
      const float t = slice.values[static_cast<std::size_t>(r) *
                                       static_cast<std::size_t>(slice.cols) +
                                   static_cast<std::size_t>(c)];
      const std::size_t dst = static_cast<std::size_t>(canvasRow) *
                                  static_cast<std::size_t>(slice.cols) +
                              static_cast<std::size_t>(c);
      if (std::isfinite(t)) {
        const auto color = cryo::plate::viz::tempColor((static_cast<double>(t) - low) / span);
        pixels[dst] = {toByte(color[0]), toByte(color[1]), toByte(color[2]), 255};
      } else {
        const auto gray = cryo::plate::viz::tempColor(std::nan(""));  // neutral no-data gray
        pixels[dst] = {toByte(gray[0]), toByte(gray[1]), toByte(gray[2]), 90};  // voids recede
      }
    }
  }
  return pixels;
}

}  // namespace cryostudio
