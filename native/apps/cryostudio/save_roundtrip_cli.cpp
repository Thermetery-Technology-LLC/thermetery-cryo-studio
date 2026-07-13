// ============================================================================================
// save_roundtrip_cli.cpp — AppState document-flow persistence self-test.
// ============================================================================================
#include "save_roundtrip_cli.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "cryo/app/app_state.hpp"

namespace cryostudio {

int runSaveRoundTrip(const std::string& inputPath, const std::string& outputPath) {
  std::ifstream f(inputPath, std::ios::binary);
  if (!f) {
    std::fprintf(stderr, "save-rt open: cannot open %s\n", inputPath.c_str());
    return 1;
  }
  std::ostringstream ss;
  ss << f.rdbuf();
  const std::string bytes = ss.str();

  cryo::app::AppState src;
  cryo::app::AppState::LoadResult lr = src.loadDesign(bytes);
  if (!lr.ok) {
    std::fprintf(stderr, "save-rt open: %s\n", lr.error.c_str());
    return 1;
  }

  // Reference plate scalars come from the loaded store; a reopened save must reproduce them.
  auto scalarsMatch = [&](const cryo::app::AppState& re) -> bool {
    return re.plate.material.k == src.plate.material.k &&
           re.plate.hCoolant == src.plate.hCoolant &&
           re.plate.tcoolantManual == src.plate.tcoolantManual &&
           re.plate.voxelSize == src.plate.voxelSize &&
           re.plate.load.sources.size() == src.plate.load.sources.size() &&
           (src.plate.load.sources.empty() ||
            re.plate.load.sources[0].power == src.plate.load.sources[0].power);
  };
  auto reopenMatches = [&](const std::string& saved, const std::string& path) -> bool {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
      std::fprintf(stderr, "save-rt write %s failed\n", path.c_str());
      return false;
    }
    out << saved;
    if (!out) {
      std::fprintf(stderr, "save-rt write %s failed\n", path.c_str());
      return false;
    }
    cryo::app::AppState re;
    cryo::app::AppState::LoadResult rr = re.loadDesign(saved);
    if (!rr.ok) {
      std::fprintf(stderr, "save-rt reopen %s: %s\n", path.c_str(), rr.error.c_str());
      return false;
    }
    return scalarsMatch(re);
  };

  // Document-preserving: serialize the loaded store (backing doc = the opened file).
  const std::string docSave = src.serializeDesign();
  const bool okDoc = reopenMatches(docSave, outputPath);
  // Fresh-build: a new store's empty backing document holding the loaded plate state.
  cryo::app::AppState fresh;
  fresh.plate = src.plate;
  const std::string freshSave = fresh.serializeDesign();
  const bool okFresh = reopenMatches(freshSave, outputPath + ".fresh.json");
  std::printf("save-roundtrip: doc-preserving=%d fresh-build=%d\n", okDoc ? 1 : 0,
              okFresh ? 1 : 0);
  return (okDoc && okFresh) ? 0 : 1;
}

}  // namespace cryostudio
