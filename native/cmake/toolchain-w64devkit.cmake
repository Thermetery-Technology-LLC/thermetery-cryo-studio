# Toolchain file for the local w64devkit GCC (the only compiler on this box) and the
# CI-fetched w64devkit. Compilers are resolved from CRYO_TOOLCHAIN_ROOT (env var),
# defaulting to D:/cryo-toolchain (the box root; it holds w64devkit/, glslang/, node/, gh/).
#
# Used by the dev-w64devkit{,-debug} and ci-gcc presets.
#
# The default below is what a fresh clone with no env var hits, so it must be a real path: a
# wrong root fails configure with "CMAKE_CXX_COMPILER ... is not a full path to an existing
# compiler tool". CRYO_TOOLCHAIN_ROOT is cached WITHOUT FORCE, so a failed configure bakes the
# stale value into CMakeCache.txt — delete the build dir before retrying.

# CRYO_TOOLCHAIN_ROOT: env var wins; else the box default.
if(DEFINED ENV{CRYO_TOOLCHAIN_ROOT})
  set(CRYO_TOOLCHAIN_ROOT "$ENV{CRYO_TOOLCHAIN_ROOT}" CACHE PATH "w64devkit toolchain root")
else()
  set(CRYO_TOOLCHAIN_ROOT "D:/cryo-toolchain" CACHE PATH "w64devkit toolchain root")
endif()

set(_w64bin "${CRYO_TOOLCHAIN_ROOT}/w64devkit/bin")

set(CMAKE_C_COMPILER   "${_w64bin}/gcc.exe" CACHE FILEPATH "" FORCE)
set(CMAKE_CXX_COMPILER "${_w64bin}/g++.exe" CACHE FILEPATH "" FORCE)

# w64devkit bundles Ninja beside the compilers; point CMake at it so a fresh box with no
# Ninja on PATH still configures. (Setting CMAKE_SYSTEM_NAME below puts CMake in a mode where
# it won't reliably discover Ninja from PATH, so make it explicit.)
if(EXISTS "${_w64bin}/ninja.exe")
  set(CMAKE_MAKE_PROGRAM "${_w64bin}/ninja.exe" CACHE FILEPATH "" FORCE)
endif()

# w64devkit is a mingw-w64 GNU toolchain natively hosting AND targeting this Windows box.
# It is not a cross-compile, so we deliberately do NOT set CMAKE_SYSTEM_NAME (which would
# switch CMake into cross mode and disable try-run / PATH-based tool discovery). The default
# platform detection correctly identifies Windows.

# Prefer the toolchain's own binutils (ar, ranlib, windres) so a fresh clone with no
# other GCC on PATH still links.
set(CMAKE_AR      "${_w64bin}/ar.exe"      CACHE FILEPATH "" FORCE)
set(CMAKE_RANLIB  "${_w64bin}/ranlib.exe"  CACHE FILEPATH "" FORCE)
set(CMAKE_RC_COMPILER "${_w64bin}/windres.exe" CACHE FILEPATH "" FORCE)

# glslang lives beside w64devkit under the same root; CompileShaders.cmake reads this.
set(CRYO_GLSLANG_DEFAULT "${CRYO_TOOLCHAIN_ROOT}/glslang/bin/glslang.exe" CACHE FILEPATH "" FORCE)
