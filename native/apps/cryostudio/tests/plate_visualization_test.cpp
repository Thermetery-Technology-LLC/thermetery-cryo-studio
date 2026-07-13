// ============================================================================================
// plate_visualization_test.cpp — exact native slice mapping, range, clamp, and void contract.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

#include "cryo/plate/simulate.hpp"
#include "plate_visualization.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

}  // namespace

int main() {
  cryo::PlateSimResult result;
  result.grid.nx = 3;
  result.grid.ny = 1;
  result.grid.nz = 2;
  result.solid = {1, 1, 1, 1, 1, 1};
  result.T = {250.0f, 275.0f, 300.0f, std::numeric_limits<float>::quiet_NaN(), 250.0f,
              300.0f};

  const auto first = cryostudio::colorizePlateSlice(result, 0);
  check(first == std::vector<std::array<uint8_t, 4>>{{0, 0, 255, 255},
                                                     {128, 255, 128, 255},
                                                     {255, 0, 0, 255}},
        "slice uses the full-field finite range and exact temperature ramp bytes");

  const auto clamped = cryostudio::colorizePlateSlice(result, 99);
  check(clamped == std::vector<std::array<uint8_t, 4>>{{40, 40, 48, 255},
                                                       {0, 0, 255, 255},
                                                       {255, 0, 0, 255}},
        "slice index clamps and non-finite voxels use the pinned void gray");

  result.grid.nx = 0;
  check(cryostudio::colorizePlateSlice(result, 0).empty(), "invalid grid returns no pixels");
  return failures == 0 ? 0 : 1;
}
