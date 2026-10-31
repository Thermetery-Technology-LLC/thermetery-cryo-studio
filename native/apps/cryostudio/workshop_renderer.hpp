// ============================================================================================
// workshop_renderer.hpp — the FIRST native graphics pipeline (N8.0 [F] contract; lane V1
// implements workshop_renderer.cpp in the MAIN TREE — wall-clock critical).
//
// Architecture (pinned by the N8 design + this repo's proven precedents):
//   - OFFSCREEN render-to-texture: RGBA8 color (VK_FORMAT_R8G8B8A8_UNORM, usage
//     COLOR_ATTACHMENT | SAMPLED | TRANSFER_SRC) + D32 depth (VK_FORMAT_D32_SFLOAT — the
//     repo's first depth buffer), classic VkRenderPass + VkFramebuffer (no dynamic-rendering
//     precedent exists; stay classic), presented via ImGui_ImplVulkan_AddTexture →
//     ImGui::Image (field_texture.cpp lifecycle verbatim: RemoveTexture while the backend is
//     alive, destroy while the device is alive — window_app.cpp session teardown ordering).
//   - ONE instanced Lambert pipeline: per-vertex pos/normal/color (3+3+3 f32), per-instance
//     mat4 + rgba (16+4 f32, VK_VERTEX_INPUT_RATE_INSTANCE); UBO {mat4 viewProj, vec4
//     lightDir}. Shaders workshop_lambert.vert/.frag under native/shaders, committed SPIR-V
//     via the (stage-parametrized) cryo_compile_shader + cryo_finalize_shaders; V1 adds the
//     two registrations to the top-level shader list and bakes CRYO_SPV_DIR_DEFAULT into the
//     cryostudio target (only cryo_conduction defines it today).
//   - The Vulkan clip-space adaptation (Y flip + [0,1] depth) happens HERE (negative-height
//     viewport or projection fixup — V1's choice, recorded); the CPU-side Mat4 numbers stay
//     three.js-exact (vec_math contract).
//   - Shading = the web's practical look: Lambert diffuse with the WorkshopScene light rig
//     baked to constants (ambient 0.55; key light dir from [2.5, 4, 1.5] intensity 1.6; fill
//     from [-3, 2, -2] intensity 0.4 color 0x88bbff — V1 may fold the fill into the ambient
//     term, recorded deviation; fog/shadows omitted, dpr fixed 1). Bench plane + grid are
//     drawn by the renderer from constants (scene.hpp: renderer-only chrome).
//   - Sync: the historical Workshop path keeps its fence submit-and-wait behavior. Plate Lab
//     uses three command/uniform/fence slots and same-queue image barriers before ImGui samples
//     the target; camera-only rendering does not immediately fence-wait its new submission.
//   - SURFACELESS path (headless --ws-image): device creation per conduction
//     vk/context.cpp:89-214 (no surface/swapchain extensions, volk + VMA), rendering into
//     the same offscreen pass, then readback.
//   - Readback (--ws-image / BMP double-run tripwire): vkCmdCopyImageToBuffer of the color
//     target (the exact inverse of FieldTexture's upload copy) → workshop_cli's BMP writer.
//     GPU BMPs are a double-run byte-compare tripwire ONLY, never committed (cross-driver
//     variance — plan Phase E).
//   - Determinism seam: the renderer consumes the DisplayList (cryo/app/workshop/scene.hpp)
//     and NOTHING else — mesh order, transforms, and colors are decided upstream where
//     --dump-workshop reads them.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "imgui.h"

#include "cryo/app/workshop/camera.hpp"
#include "cryo/app/workshop/scene.hpp"
#include "render3d.hpp"
#include "surface_scene.hpp"

namespace cryostudio {

class GpuWindow;

class WorkshopRenderer {
 public:
  virtual ~WorkshopRenderer() = default;

  /// Windowed-path factory (shares the app device/queue/descriptor pool via GpuWindow).
  /// Returns nullptr with `err` set until V1 lands / on device failure — the view falls back
  /// to a placeholder note and the shell keeps running (loud in the status, never fatal).
  static std::unique_ptr<WorkshopRenderer> create(GpuWindow& gpu, std::string& err);

  /// SURFACELESS factory for headless --ws-image + the gpu:: renderer smoke: own instance +
  /// device per conduction vk/context.cpp (no surface/swapchain extensions, graphics queue,
  /// device apiVersion ≥ 1.1 required — the negative-viewport Y flip), no ImGui backend —
  /// textureId() is unused on this path (readback only). nullptr + err on any failure
  /// (callers exit 125-skippable in tests when no device exists).
  /// ⚠ PROCESS CONSTRAINT (gate review): volkLoadInstance/volkLoadDevice overwrite the
  /// process-GLOBAL dispatch tables shared with GpuWindow — NEVER create a surfaceless
  /// renderer while the windowed device is alive. Every current call site returns before
  /// window creation; keep it that way.
  static std::unique_ptr<WorkshopRenderer> createSurfaceless(std::string& err);

  /// (Re)create the offscreen RGBA8+D32 targets at this pixel size.
  virtual bool resize(int width, int height, std::string& err) = 0;

  /// Record + submit + fence-wait one Workshop frame (the historical path).
  virtual bool render(const cryo::app::workshop::DisplayList& list,
                      const cryo::app::workshop::WorkshopCamera& camera, std::string& err) = 0;

  /// Persistent Plate Lab geometry on this renderer's existing graphics device. Only a changed
  /// immutable scene owner uploads geometry. Camera frames update a small uniform and submit
  /// without waiting for that frame; bounded frame slots fence their own command/UBO reuse.
  virtual bool renderSurfaceScene(std::shared_ptr<const SurfaceScene> scene,
                                   const OrbitCamera& camera, std::string& err) = 0;
  virtual SurfaceRenderStats surfaceStats() const = 0;

  /// The sampled color target for ImGui::Image (valid after a successful resize+render).
  virtual ImTextureID textureId() const = 0;

  /// Copy the color target back to host RGBA (top-down row order; writeBmp flips).
  virtual bool readback(std::vector<std::array<uint8_t, 4>>& rgba, int& width, int& height,
                        std::string& err) = 0;
};

/// Headless, surfaceless renderer determinism smoke. Returns 125 when no suitable Vulkan
/// device is available so CTest can treat the environment as skipped.
int smokeWorkshopRenderer();
int smokeSurfaceRenderer();

}  // namespace cryostudio
