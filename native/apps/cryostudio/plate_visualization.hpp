// ============================================================================================
// plate_visualization.hpp — shared native slice colorization for CLI artifacts and live UI.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace cryo {
struct PlateSimResult;
}

namespace cryostudio {

std::vector<std::array<uint8_t, 4>> colorizePlateSlice(const cryo::PlateSimResult& result,
                                                       int sliceK);

}  // namespace cryostudio
