# GLFW

- **Upstream:** https://github.com/glfw/glfw
- **Version / tag:** 3.4
- **Commit:** release tag `3.4`
- **License:** Zlib/libpng (see `LICENSE`)
- **Archive fetched:** `https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip`
  — SHA256 `b5ec004b2712fd08e8861dc271428f048775200a2df719ccf575143ba749a3e9`

## Trim description

Kept (everything the upstream CMake needs to build the static library on Windows):
- `src/` (all platform sources — GLFW's own CMake compiles only the selected platform)
- `include/` (`GLFW/glfw3.h`, `GLFW/glfw3native.h`)
- `CMake/` (config/mapping templates referenced by the root `CMakeLists.txt`)
- `CMakeLists.txt`, `src/CMakeLists.txt`
- `LICENSE.md` (vendored as `LICENSE`)

Dropped: `docs/`, `examples/`, `tests/`, `deps/`, `README.md`, `CONTRIBUTORS.md`.

Built via `add_subdirectory` with `GLFW_BUILD_EXAMPLES/TESTS/DOCS=OFF` and `GLFW_BUILD_WAYLAND=OFF`
(Windows-only). Linked but not initialized by the N0.2 smoke app.
