# volk

- **Upstream:** https://github.com/zeux/volk
- **Version / tag:** 1.4.304
- **Commit:** tag `1.4.304`
- **License:** MIT (see `LICENSE`)
- **Files fetched (raw, per-file — no archive):**
  - `volk.h`  — SHA256 `45dc84d3055048e181516a7caa0029cc54d1db6d5dbc5e8ff1017ac0720bf0c1`
  - `volk.c`  — SHA256 `40a6ed31067b244b97c444e866876746574d3c3ad1c9bb9fac1588e2b4160628`
  - `LICENSE.md` (vendored as `LICENSE`) — SHA256 `e85b35831f01da6aa8c029f0a06a0468be143534babe9014e37ee03bf078bf36`

## Trim description

volk is a meta-loader for Vulkan; upstream ships only `volk.h`, `volk.c`, `CMakeLists.txt`,
`README.md`, and license. We vendor the two source files and the license only. The build wires
`volk.c` into a static library directly (see `native/CMakeLists.txt`); upstream CMake not needed.
`volk.h` includes `<vulkan/vulkan.h>` from our vendored `Vulkan-Headers`. Compiled globally with
`VK_NO_PROTOTYPES` — volk owns every entry point, replacing the probe's hand-rolled loader.
