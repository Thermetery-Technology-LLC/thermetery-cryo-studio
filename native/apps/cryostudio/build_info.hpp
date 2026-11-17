// ============================================================================================
// build_info.hpp — the compiled build identity (E17 1C.1, D-E17-7).
//
// The compiled app version and commit ARE the identity: export stamps, the PNG footer, the VTK
// title, 1D's About (aboutReleaseLine(identity, name) with releaseLine() as the identity) and the
// issue forms all read it from here. CRYO_APP_VERSION and CRYO_GIT_SHA come from native/
// CMakeLists.txt at configure time; scripts/native/release.ps1 is the only setter of the version.
// A dev build's commit is the one checked out when CMake last configured (accepted, 1C Risks).
// ============================================================================================
#pragma once

#include <string>

namespace cryostudio {

/// CRYO_APP_VERSION as compiled ("dev" unless release.ps1 configured the build).
std::string appVersion();

/// CRYO_GIT_SHA as compiled: 40 lowercase hex characters, or "unknown" (never empty).
std::string gitCommit();

/// "Cryo Studio <appVersion()> (<first 12 of gitCommit()>)"; "(unknown)" with no commit.
std::string releaseLine();

}  // namespace cryostudio
