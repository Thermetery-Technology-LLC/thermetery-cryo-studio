// ============================================================================================
// plate_viewport.cpp — native Plate Lab field presentation and thin ImGui interaction adapter.
// ============================================================================================
#include "ui/platelab/plate_viewport.hpp"

#include "plate_visualization.hpp"
#include "render3d.hpp"
#include "ui/ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "cryo/app/units.hpp"
#include "cryo/plate/viz.hpp"

namespace cryostudio::ui {
namespace {

// Temperature legend overlaid on the field image's bottom-right corner — a 1:1 mirror of the
// web OverlayLegend temperature variant. The three multicolor segments sample the real
// temperature ramp at its four knots so painter and legend cannot drift apart.
void drawPlateLegend(ImVec2 imgPos, ImVec2 imgSize, const std::array<double, 2>& range) {
  const std::string lo = cryo::app::fmtT(range[0]);
  const std::string hi = cryo::app::fmtT(range[1]);
  const ImVec2 loSz = ImGui::CalcTextSize(lo.c_str());
  const ImVec2 hiSz = ImGui::CalcTextSize(hi.c_str());
  const float us = uiScale();
  const float gradW = 140.0f * us, gradH = 10.0f * us, gap = 8.0f * us, padX = 10.0f * us,
              padY = 6.0f * us;
  const float inset = 10.0f * us;
  const float rowH = std::max(gradH, std::max(loSz.y, hiSz.y));
  const ImVec2 pillSz(loSz.x + gap + gradW + gap + hiSz.x + 2 * padX, rowH + 2 * padY);
  const ImVec2 p1(imgPos.x + imgSize.x - inset, imgPos.y + imgSize.y - inset);
  const ImVec2 p0(p1.x - pillSz.x, p1.y - pillSz.y);
  if (p0.x < imgPos.x || p0.y < imgPos.y) return;

  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p0, p1, IM_COL32(8, 12, 18, 184), 6.0f * us);
  dl->AddRect(p0, p1, ImGui::GetColorU32(ImGuiCol_Border), 6.0f * us);
  const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
  float x = p0.x + padX;
  const float midY = p0.y + padY + rowH * 0.5f;
  dl->AddText(ImVec2(x, midY - loSz.y * 0.5f), text, lo.c_str());
  x += loSz.x + gap;
  const auto knot = [](double t) {
    const cryo::plate::viz::Color3 c = cryo::plate::viz::tempColor(t);
    return IM_COL32(static_cast<int>(c[0] * 255.0 + 0.5),
                    static_cast<int>(c[1] * 255.0 + 0.5),
                    static_cast<int>(c[2] * 255.0 + 0.5), 255);
  };
  const float y0 = midY - gradH * 0.5f, y1 = midY + gradH * 0.5f;
  for (int s = 0; s < 3; ++s) {
    const float sx0 = x + gradW * (static_cast<float>(s) / 3.0f);
    const float sx1 = x + gradW * (static_cast<float>(s + 1) / 3.0f);
    const ImU32 cl = knot(s / 3.0);
    const ImU32 cr = knot((s + 1) / 3.0);
    dl->AddRectFilledMultiColor(ImVec2(sx0, y0), ImVec2(sx1, y1), cl, cr, cr, cl);
  }
  x += gradW + gap;
  dl->AddText(ImVec2(x, midY - hiSz.y * 0.5f), text, hi.c_str());
}

}  // namespace

void refreshPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                          const PlateViewportState& state, const PlateViewportDeps& deps) {
  if (!result || !result->ok || !deps.upload) return;
  if (state.view3d) {
    constexpr int kWidth = 640;
    constexpr int kHeight = 480;
    const PlateViewportPixels pixels =
        renderSurface3D(*result, kWidth, kHeight, state.camAz, state.camEl, state.cutoff3d);
    deps.upload(kWidth, kHeight, pixels);
  } else {
    const PlateViewportPixels pixels = colorizePlateSlice(*result, state.sliceK);
    deps.upload(result->grid.nx, result->grid.ny, pixels);
  }
}

void drawPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                       PlateViewportState& state, PlateViewportCache& cache,
                       const PlateViewportDeps& deps) {
  const bool haveResult = result && result->ok;
  if (haveResult && cache.legendResult.lock() != result) {
    cache.legendResult = result;
    cache.legendRange = cryo::plate::viz::finiteTempRange(result->solid, result->T);
  }

  if (haveResult) {
    if (ImGui::Checkbox("3D surface view", &state.view3d)) {
      refreshPlateViewport(result, state, deps);
    }
    if (!state.view3d) {
      int k = state.sliceK;
      if (ImGui::SliderInt("z slice", &k, 0, std::max(0, result->grid.nz - 1))) {
        state.sliceK = k;
        refreshPlateViewport(result, state, deps);
      }
    } else {
      const int nz = std::max(1, result->grid.nz);
      int layers = effectivePlateViewportLayers(state, nz);
      if (ImGui::SliderInt("##zcutoff", &layers, 1, nz)) {
        setPlateViewportLayers(state, layers, nz);
        refreshPlateViewport(result, state, deps);
      }
      ImGui::SameLine();
      const double zTop = result->grid.origin[2] + layers * result->grid.dx;
      ImGui::Text("Z slice ≤ %s", cryo::app::fmtMm(zTop, 1).c_str());
    }
  }

  const PlateViewportTextureView texture =
      deps.currentTexture ? deps.currentTexture() : PlateViewportTextureView{};
  if (haveResult && texture.textureId != ImTextureID{} && texture.width > 0 &&
      texture.height > 0) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float textureWidth = static_cast<float>(texture.width);
    const float textureHeight = static_cast<float>(texture.height);
    const float scale =
        std::min(avail.x / textureWidth, (avail.y - 4.0f * uiScale()) / textureHeight);
    const ImVec2 size(textureWidth * (scale > 0 ? scale : 1.0f),
                      textureHeight * (scale > 0 ? scale : 1.0f));
    if (state.view3d) {
      ImGui::TextUnformatted("3D surface voxels (temperature; drag to rotate)");
    } else {
      ImGui::Text("temperature slice z=%d (blue=cool -> red=hot)", state.sliceK);
    }
    const ImVec2 imagePosition = ImGui::GetCursorScreenPos();
    ImGui::Image(texture.textureId, size);
    if (cache.legendRange.has_value()) drawPlateLegend(imagePosition, size, *cache.legendRange);

    if (state.view3d && ImGui::IsItemHovered() &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
      const ImVec2 delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
      orbitPlateViewport(state, static_cast<double>(delta.x), static_cast<double>(delta.y));
      ImGui::ResetMouseDragDelta(ImGuiMouseButton_Left);
      refreshPlateViewport(result, state, deps);
    }

    if (!state.view3d && ImGui::IsItemHovered() && size.x > 0 && size.y > 0) {
      const ImVec2 mouse = ImGui::GetMousePos();
      const PlateProbeIndex index = plateViewportProbeIndex(
          (mouse.x - imagePosition.x) / size.x, (mouse.y - imagePosition.y) / size.y,
          result->grid.nx, result->grid.ny, state.sliceK);
      const std::array<double, 3> point{
          result->grid.origin[0] + (index.i + 0.5) * result->grid.dx,
          result->grid.origin[1] + (index.j + 0.5) * result->grid.dx,
          result->grid.origin[2] + (index.k + 0.5) * result->grid.dx};
      const double temperature = cryo::plate::viz::probePoint(result->grid, result->T, point);
      if (std::isfinite(temperature)) {
        ImGui::Text("probe (%d,%d,%d): %.2f K", index.i, index.j, index.k, temperature);
      } else {
        ImGui::Text("probe (%d,%d,%d): void", index.i, index.j, index.k);
      }
    }
  } else {
    ImGui::TextUnformatted("Run a solve to see the temperature field.");
  }
}

}  // namespace cryostudio::ui
