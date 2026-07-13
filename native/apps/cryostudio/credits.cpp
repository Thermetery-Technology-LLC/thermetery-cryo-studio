// ============================================================================================
// credits.cpp — one owner for the native About table and --credits output.
// ============================================================================================
#include "credits.hpp"

#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "credits_manifest.hpp"

namespace cryostudio {

const nlohmann::json& creditsManifest() {
  static const nlohmann::json manifest = [] {
    try {
      return nlohmann::json::parse(kCreditsManifestJson);
    } catch (...) {
      return nlohmann::json::array();
    }
  }();
  return manifest;
}

int runCreditsCli() {
  const nlohmann::json& manifest = creditsManifest();
  std::printf("Cryo Studio third-party components (%zu):\n", manifest.size());
  for (const auto& dependency : manifest) {
    std::printf("  %-32s %-26s %s\n", dependency.value("name", std::string("?")).c_str(),
                dependency.value("version", std::string("?")).c_str(),
                dependency.value("spdx", std::string("?")).c_str());
  }
  return manifest.empty() ? 1 : 0;
}

}  // namespace cryostudio
