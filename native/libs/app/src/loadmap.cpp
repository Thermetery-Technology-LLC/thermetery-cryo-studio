// loadmap.cpp — load-map editor pure layout + interaction (port of the non-rendering half
// of src/ui/platelab/LoadMapEditor.tsx). See loadmap.hpp.
//
// N7.0 STUB — Lane B [O] replaces every body with the 1:1 transliteration + ctests
// (tests/loadmap_test.cpp). Stubs return inert values so the tree links green;
// app::loadmap fails-as-expected until the port lands.
#include "cryo/app/loadmap.hpp"

namespace cryo::app {

LoadMapLayout layoutLoadMap(double availWpx, double availHpx, double Wmm, double Dmm) {
  (void)availHpx;
  (void)Wmm;
  (void)Dmm;
  (void)availWpx;
  return {};  // STUB
}

PlateFootprint plateFootprint(
    const std::optional<std::array<std::array<double, 3>, 2>>& meshBounds) {
  (void)meshBounds;
  return {};  // STUB (default 60×60 mm happens to be the no-mesh footprint)
}

std::optional<cryo::HeatSourceRect> dragRect(const LoadMapDrag& drag, std::size_t sourceCount,
                                             double pointerXmm, double pointerYmm,
                                             double plateW, double plateD) {
  (void)drag;
  (void)sourceCount;
  (void)pointerXmm;
  (void)pointerYmm;
  (void)plateW;
  (void)plateD;
  return std::nullopt;  // STUB
}

std::vector<cryo::HeatSourceRect> withAddedSource(std::vector<cryo::HeatSourceRect> sources,
                                                  double plateW, double plateD) {
  (void)plateW;
  (void)plateD;
  return sources;  // STUB
}

std::vector<cryo::HeatSourceRect> withDuplicatedSource(std::vector<cryo::HeatSourceRect> sources,
                                                       int idx, double plateW, double plateD) {
  (void)idx;
  (void)plateW;
  (void)plateD;
  return sources;  // STUB
}

std::optional<PresetApplication> applyPreset(const std::string& presetId, double presetPower,
                                             double plateW, double plateD) {
  (void)presetId;
  (void)presetPower;
  (void)plateW;
  (void)plateD;
  return std::nullopt;  // STUB
}

void applyLoadSources(AppState& st, std::vector<cryo::HeatSourceRect> next) {
  st.plate.load.sources = std::move(next);  // STUB — linked-node mirror lands with Lane B
}

}  // namespace cryo::app
