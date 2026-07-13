// ============================================================================================
// credits.hpp — shared embedded dependency manifest and headless Credits runner.
// ============================================================================================
#pragma once

#include <nlohmann/json.hpp>

namespace cryostudio {

/// Parsed build-time third-party manifest. Returns an empty array only if embedded JSON is bad.
const nlohmann::json& creditsManifest();

/// Print the embedded manifest and return 0 when it is non-empty.
int runCreditsCli();

}  // namespace cryostudio
