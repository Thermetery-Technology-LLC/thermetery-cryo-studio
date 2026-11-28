# Cross-compile CHECK for the Windows side of the native app, run from a Linux machine.
#
# Purpose: compile and link every target for x86_64 Windows with the distribution's mingw-w64
# GCC, so the `#ifdef _WIN32` branches are compiled and linked on any Linux box. Nothing is
# executed: the .exe files are never run here, and no test preset exists for this toolchain.
#
# This is NOT the repository's Windows toolchain. The real one is toolchain-w64devkit.cmake
# (w64devkit, GCC 16.1), which runs only on Windows. This file uses GCC 13 on Ubuntu 24.04
# and proves nothing about MSVC. Use it through the `check-mingw-cross` presets.
#
# Packages (Ubuntu): g++-mingw-w64-x86-64-posix (it pulls in gcc-mingw-w64-x86-64-posix,
# binutils-mingw-w64-x86-64 and mingw-w64-x86-64-dev). This file names the -posix compilers,
# so the posix-thread variant is required. It is the variant this check was verified with; the
# win32 thread variant was not tried on the whole tree.
#
# The three allowances below are the only differences from a plain mingw cross build. None of
# them needs a source change.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER   x86_64-w64-mingw32-gcc-posix)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)
set(CMAKE_RC_COMPILER  x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# Allowance 1: forwarding headers for mixed-case Windows includes. The mingw-w64 headers on
# Linux are all lower-case, and the file system is case-sensitive, but some sources (CoolProp
# includes "Windows.h") use the Windows SDK spelling. Only Windows.h is used in the tree today;
# the other spellings are kept as future-proofing. The loop writes one forwarding header per
# spelling into the build directory and puts that directory on the system include path.
# file(CONFIGURE) leaves an unchanged file untouched, so a reconfigure does not make ninja
# rebuild everything (the compiler's dependency files list -isystem headers).
set(_cryo_shim "${CMAKE_BINARY_DIR}/winshim")
foreach(_h Windows:windows Shlobj:shlobj ShlObj:shlobj Shellapi:shellapi ShellAPI:shellapi
           WinSock2:winsock2 Winsock2:winsock2 WS2tcpip:ws2tcpip)
  string(REPLACE ":" ";" _p "${_h}")
  list(GET _p 0 _from)
  list(GET _p 1 _to)
  file(CONFIGURE OUTPUT "${_cryo_shim}/${_from}.h" CONTENT "#include <${_to}.h>\n" @ONLY)
endforeach()

# Allowance 2: GCC 13 at -O3 (CMake's default Release flags) reports a false-positive
# -Wstringop-overflow inside libstdc++'s vector::push_back, reached from
# native/libs/app/src/workshop/primitives.cpp. The project builds its own code with -Werror
# (cmake/Warnings.cmake), so keep the warning visible and stop it from failing the build. Every
# other warning stays an error.
set(CMAKE_C_FLAGS_INIT   "-isystem ${_cryo_shim} -Wno-error=stringop-overflow")
set(CMAKE_CXX_FLAGS_INIT "-isystem ${_cryo_shim} -Wno-error=stringop-overflow")

# Allowance 3: link the runtime statically, so the link step needs no mingw-w64 DLLs (libgcc,
# libstdc++, libwinpthread) at all. This also matches how the shipped exe is meant to run:
# self-contained.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static -static-libgcc -static-libstdc++")
