# VulkanMemoryAllocator (VMA)

- **Upstream:** https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator
- **Version / tag:** v3.3.0
- **Commit:** tag `v3.3.0`
- **License:** MIT (see `LICENSE`)
- **Files fetched (raw, per-file — no archive):**
  - `include/vk_mem_alloc.h` — SHA256 `90ce12fc4a2466235a09ae02905dd0c13aee80c1bbf11b331ab61230c2ceb112`
  - `LICENSE.txt` (vendored as `LICENSE`) — SHA256 `8d70e4cf2a9941f6454da71cd60e38484dd3e34810c824760d550e982af6d97a`

## Trim description

VMA is header-only. We vendor the single public header `include/vk_mem_alloc.h` and the license.
Exactly one translation unit in the native tree defines `VMA_IMPLEMENTATION` before including it.
Documentation, samples, tests, and the upstream CMake are omitted.
