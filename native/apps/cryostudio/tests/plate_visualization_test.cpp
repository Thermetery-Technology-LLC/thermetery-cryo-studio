// ============================================================================================
// plate_visualization_test.cpp — exact native slice colorization contracts, BOTH renderers:
//   colorizePlateSlice — the legacy CLI/artifact path (no flip, opaque voids);
//   colorizeSliceData  — the viewport/web-twin path (row flip, void alpha 90) — byte-pinned
//                        here since section-slice review ui MINOR-1 (the CLI pin alone gave
//                        false confidence about the on-screen pixels).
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

  // ---- colorizeSliceData: the viewport/web-twin renderer (ui MINOR-1 pin) ---------------------
  // 3×2 section, whole-result range [250, 300]: slice row 0 (axis MIN) must land on the BOTTOM
  // image row (canvasRow = rows-1-r), voids recede at the shared tempColor neutral gray
  // ([0.35, 0.35, 0.4] -> {89, 89, 102}) with alpha 90, finite cells sample the exact ramp bytes.
  {
    cryostudio::ui::PlateSliceData slice;
    slice.cols = 3;
    slice.rows = 2;
    // row 0 (bottom of the physical section): 250 K, 275 K, void; row 1 (top): 300, 250, 275.
    slice.values = {250.0f, 275.0f, std::numeric_limits<float>::quiet_NaN(),
                    300.0f, 250.0f, 275.0f};
    const std::optional<std::array<double, 2>> range = std::array<double, 2>{250.0, 300.0};
    const auto px = cryostudio::colorizeSliceData(slice, range);
    check(px == std::vector<std::array<uint8_t, 4>>{
                    // image row 0 = slice row 1 (flip): red, blue, mid green.
                    {255, 0, 0, 255},
                    {0, 0, 255, 255},
                    {128, 255, 128, 255},
                    // image row 1 = slice row 0: blue, mid green, receding void gray @ alpha 90.
                    {0, 0, 255, 255},
                    {128, 255, 128, 255},
                    {89, 89, 102, 90},
                },
          "viewport slice renderer: row flip + exact ramp bytes + void gray at alpha 90");

    // Missing range degrades to the web fallback [0, 1] normalization (never divides by zero):
    // every finite cell far above 1 clamps to the ramp's hot end.
    const auto noRange = cryostudio::colorizeSliceData(slice, std::nullopt);
    check(noRange[0] == std::array<uint8_t, 4>{255, 0, 0, 255} &&
              noRange[5] == std::array<uint8_t, 4>{89, 89, 102, 90},
          "viewport slice renderer: absent range uses the [0,1] fallback and keeps void alpha");

    cryostudio::ui::PlateSliceData empty;
    check(cryostudio::colorizeSliceData(empty, range).empty(),
          "viewport slice renderer: empty section returns no pixels");
  }

  return failures == 0 ? 0 : 1;
}
