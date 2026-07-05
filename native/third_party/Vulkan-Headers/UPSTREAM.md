# Vulkan-Headers (C headers only)

- **Upstream:** https://github.com/KhronosGroup/Vulkan-Headers
- **Version / tag:** v1.4.356 (`VK_HEADER_VERSION 356`, matches the N0.1 probe)
- **Commit:** tag `v1.4.356`
- **License:** Apache-2.0 OR MIT (see `LICENSE`, `LICENSES/`)
- **Provenance — NOT downloaded:** copied from the pre-provisioned local toolchain checkout at
  `C:/Users/Administrator/tools/native-toolchain/vkheaders/Vulkan-Headers-main` (the same header
  set the N0.1 f64 probe compiled and linked against on the RX 6800M — see
  `docs/research/vulkan-f64-probe.md`). Version verified by `#define VK_HEADER_VERSION 356` in
  `vulkan_core.h`.
- **Content SHA256 (vendored set, deterministic manifest of copied files):**
  see `SHA256SUMS.txt` in this directory.

## Trim description

C headers only. Kept:
- `include/vulkan/*.h` (22 C headers incl. `vulkan.h`, `vulkan_core.h`, `vulkan_win32.h`,
  platform + ICD/layer headers)
- `include/vk_video/*.h` (12 video-codec C headers included transitively by `vulkan_core.h`)
- `LICENSE` (`LICENSE.md`) + `LICENSES/{Apache-2.0.txt,MIT.txt}`

Dropped: all C++ bindings (`vulkan.hpp`, `vulkan_raii.hpp`, `*.hpp`, `*.cppm`), the XML `registry/`,
`tests/`, and upstream build files. volk/VMA/the probe consume the C API exclusively.
