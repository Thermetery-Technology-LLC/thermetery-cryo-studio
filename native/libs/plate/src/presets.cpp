// presets.cpp — load-map presets (port of src/engine/plate/presets.ts). See presets.hpp.
//
// N7.0 STUB — Lane A [S] replaces this body with the 1:1 port (uniform / threadripper /
// a100, constants + build functions verbatim). The stub returns an empty list so the tree
// links green; plate::presets ctest fails-as-expected until the port lands (N4 skeleton
// idiom).
#include "cryo/plate/presets.hpp"

namespace cryo::plate {

const std::vector<LoadPreset>& loadPresets() {
  static const std::vector<LoadPreset> presets;
  return presets;
}

}  // namespace cryo::plate
