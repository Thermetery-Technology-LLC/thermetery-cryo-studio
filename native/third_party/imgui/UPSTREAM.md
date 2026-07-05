# Dear ImGui (docking branch)

- **Upstream:** https://github.com/ocornut/imgui (branch `docking`)
- **Version / tag:** docking branch, pinned commit
- **Commit:** `4be08b1ecf7709f15e4274fb2ddac37e121d7d9a`
- **License:** MIT (see `LICENSE`)
- **Archive fetched:** `https://github.com/ocornut/imgui/archive/4be08b1ecf7709f15e4274fb2ddac37e121d7d9a.tar.gz`
  — SHA256 `9bdb09b5ff3f5f24c44aa18030abdaa77e51db83dcaef0fb5a0e501d2363c9d8`

## Trim description

Kept (core, required to compile the library + our two backends):
- `imconfig.h`, `imgui.h`, `imgui.cpp`, `imgui_internal.h`, `imgui_draw.cpp`,
  `imgui_tables.cpp`, `imgui_widgets.cpp`
- `imstb_rectpack.h`, `imstb_textedit.h`, `imstb_truetype.h` (bundled stb deps used by core)
- `backends/imgui_impl_glfw.{h,cpp}`, `backends/imgui_impl_vulkan.{h,cpp}`

Dropped: `imgui_demo.cpp`, all other `backends/*`, `backends/vulkan/` (the impl `.cpp` already
embeds the compiled font-shader SPIR-V), `docs/`, `examples/`, `misc/`.

The Vulkan backend is built with `IMGUI_IMPL_VULKAN_USE_VOLK` so it uses our vendored volk loader
(no Vulkan import library, matches the probe's dynamic-loading model). Needed at N3; vendored now
and compile-checked from day one.
