// ============================================================================================
// build_info.cpp — compiled build identity. The only TU that reads the CRYO_APP_VERSION /
// CRYO_GIT_SHA definitions (set on this source in apps/cryostudio/CMakeLists.txt).
// ============================================================================================
#include "build_info.hpp"

#ifndef CRYO_APP_VERSION
#define CRYO_APP_VERSION "dev"
#endif
#ifndef CRYO_GIT_SHA
#define CRYO_GIT_SHA "unknown"
#endif

namespace cryostudio {

namespace {
bool isFullSha(const std::string& s) {
  if (s.size() != 40) return false;
  for (char c : s) {
    const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!hex) return false;
  }
  return true;
}
}  // namespace

std::string appVersion() {
  const std::string v = CRYO_APP_VERSION;
  return v.empty() ? std::string("dev") : v;
}

std::string gitCommit() {
  const std::string sha = CRYO_GIT_SHA;
  return isFullSha(sha) ? sha : std::string("unknown");
}

std::string releaseLine() {
  const std::string commit = gitCommit();
  const std::string shortCommit = commit == "unknown" ? commit : commit.substr(0, 12);
  return "Cryo Studio " + appVersion() + " (" + shortCommit + ")";
}

}  // namespace cryostudio
