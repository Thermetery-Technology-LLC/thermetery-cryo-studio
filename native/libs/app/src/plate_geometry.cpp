// plate_geometry.cpp — plate-lab UI geometry helpers (port of src/ui/platelab/geometry.ts,
// ported subset per plate_geometry.hpp). See the contract header.
//
// N7.0 STUB — Lane A [S] replaces every body with the 1:1 transliteration (tests:
// geometry.test.ts → tests/plate_geometry_test.cpp). Stubs return inert values so the tree
// links green; app::plate_geometry fails-as-expected until the port lands.
#include "cryo/app/plate_geometry.hpp"

#include <limits>

namespace cryo::app {

double snapM(double v, double step) {
  (void)step;
  return v;  // STUB
}

double clamp(double v, double lo, double hi) {
  (void)lo;
  (void)hi;
  return v;  // STUB
}

double fluxWcm2(const cryo::HeatSourceRect& s) {
  (void)s;
  return std::numeric_limits<double>::quiet_NaN();  // STUB
}

double totalPower(const std::vector<cryo::HeatSourceRect>& sources) {
  (void)sources;
  return 0;  // STUB
}

CenteredPreset centerPresetSources(const std::vector<cryo::HeatSourceRect>& sources,
                                   double presetW, double presetD, double plateW,
                                   double plateD) {
  (void)presetW;
  (void)presetD;
  (void)plateW;
  (void)plateD;
  return {sources, false};  // STUB
}

std::optional<ProposedPorts> proposePorts(const std::array<double, 3>& boundsMin,
                                          const std::array<double, 3>& boundsMax) {
  (void)boundsMin;
  (void)boundsMax;
  return std::nullopt;  // STUB
}

std::vector<JunctionEstimate> junctionEstimates(const cryo::VoxelGridInfo& grid,
                                                const std::vector<uint8_t>& solid,
                                                const std::vector<float>& T,
                                                const std::array<double, 3>& boundsMin,
                                                const std::vector<cryo::HeatSourceRect>& sources) {
  (void)grid;
  (void)solid;
  (void)T;
  (void)boundsMin;
  (void)sources;
  return {};  // STUB
}

}  // namespace cryo::app
