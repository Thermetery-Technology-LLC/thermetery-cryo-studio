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

}  // namespace cryostudio
