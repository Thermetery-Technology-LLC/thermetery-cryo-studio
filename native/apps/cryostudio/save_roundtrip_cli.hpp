// ============================================================================================
// save_roundtrip_cli.hpp — headless native design-save round-trip runner.
// ============================================================================================
#pragma once

#include <string>

namespace cryostudio {

/// Load `inputPath`, exercise document-preserving and fresh-build AppState serialization, write
/// both artifacts, and verify that their Plate Lab scalars reopen unchanged.
int runSaveRoundTrip(const std::string& inputPath, const std::string& outputPath);

}  // namespace cryostudio
