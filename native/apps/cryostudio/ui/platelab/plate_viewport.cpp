// ============================================================================================
// plate_viewport.cpp — native Plate Lab field presentation and thin ImGui interaction adapter.
// ============================================================================================
#include "ui/platelab/plate_viewport.hpp"

#include "plate_visualization.hpp"  // colorizeSliceData (the byte-pinned web-paint twin)
#include "render3d.hpp"
#include "ui/platelab/cad_plan.hpp"
#include "ui/platelab/pick3d_model.hpp"       // E14/M5 pre-solve face pick + hover readout
#include "ui/platelab/placement_preview.hpp"  // E14/M6 engine-built placement preview
#include "ui/platelab/slice_heightfield.hpp"  // the section-as-3D-relief lane (native-only)
#include "ui/platelab/streamlines.hpp"
#include "ui/platelab/viewport_image_draw.hpp"  // drawImageWithSampler (D-V4-9 nearest wiring)
#include "ui/ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "cryo/app/units.hpp"
#include "cryo/plate/viz.hpp"
#include "cryo/plate/voxelize.hpp"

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

// Offscreen surface/preview render size (mirrors the prior refreshPlateViewport 3D dims).
constexpr int kSurfaceWidth = 640;
constexpr int kSurfaceHeight = 480;

const std::vector<cryo::TriangleMesh> kNoBodies{};
const std::vector<int> kNoHidden{};
const std::vector<cryo::SourceBodySpec> kNoSourceBodies{};

CadPlan buildViewportCadPlan(const PlateViewportGeometry& geometry) {
  return buildCadPlan(
      geometry.mesh, geometry.bodies ? *geometry.bodies : kNoBodies,
      geometry.hiddenBodies ? *geometry.hiddenBodies : kNoHidden,
      geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies, geometry.bounds);
}

// What the placement preview reads, from the shell's geometry and deps (borrowed for the frame).
PlacementPreviewInputs placementPreviewInputsFor(const PlateViewportGeometry& geometry,
                                                 const PlateViewportDeps& deps) {
  return makePlacementPreviewInputs(
      geometry.meshOwner.lock(), geometry.mesh, deps.voxelSize,
      geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies, geometry.bodies,
      geometry.hiddenBodies, deps.maxTotalCells, deps.maxSolidCells, deps.ihsBlock);
}

// Render-key mode ids: 0 empty / 1 slice2d / 2 voxel3d / 3 voxel3d+CAD overlay / 4 CAD preview /
// 5 section heightfield (the same 2D section drawn as a rotatable 3D relief — native-only).
int viewportMode(bool haveResult, bool haveCad, const PlateViewportState& state) {
  if (haveResult) {
    if (!state.view3d) return state.heightfield ? 5 : 1;
    return (state.showCad && haveCad) ? 3 : 2;
  }
  return haveCad ? 4 : 0;
}

// Bounding box for the pre-solve camera: meshBounds when present (the merged bbox the web frames
// on), else derived from the surfaces actually drawn so a ghost-only view still frames. False when
// there is nothing to bound.
bool cadPreviewBounds(const PlateViewportGeometry& geometry, const CadPlan& cad,
                      std::array<double, 3>& mn, std::array<double, 3>& mx) {
  // E13/P2 (D-E13-18): the source-body boxes hang BELOW the mesh bbox, so framing on the mesh
  // bounds alone would crop the dies out of the pre-solve preview. Drop z-min by the tallest
  // body; x/y are unchanged because a body's footprint is plate-clamped by the editor.
  const double deepestBody = [&geometry]() {
    double h = 0.0;
    if (geometry.sourceBodies == nullptr) return h;
    for (const cryo::SourceBodySpec& b : *geometry.sourceBodies) h = std::max(h, b.h);
    return h;
  }();
  if (geometry.bounds.has_value()) {
    mn = (*geometry.bounds)[0];
    mx = (*geometry.bounds)[1];
    mn[2] -= deepestBody;
    if (geometry.sourceBodies && std::any_of(geometry.sourceBodies->begin(),
        geometry.sourceBodies->end(), [](const auto& b) { return b.component.has_value(); })) {
      // Components may mate above or beside a plate; frame their actual geometry as well.
      for (const auto& surface : cad.surfaces) if (surface.positions && !surface.ghost) {
        for (std::size_t i = 0; i + 2 < surface.positions->size(); i += 3)
          for (int a = 0; a < 3; ++a) {
            mn[a] = std::min(mn[a], static_cast<double>((*surface.positions)[i + a]));
            mx[a] = std::max(mx[a], static_cast<double>((*surface.positions)[i + a]));
          }
      }
    }
    return true;
  }
  const double inf = std::numeric_limits<double>::infinity();
  mn = {inf, inf, inf};
  mx = {-inf, -inf, -inf};
  bool any = false;
  for (const CadSurfaceRef& surface : cad.surfaces) {
    if (!surface.positions) continue;
    const std::vector<float>& p = *surface.positions;
    for (std::size_t i = 0; i + 2 < p.size(); i += 3) {
      for (int a = 0; a < 3; ++a) {
        const double v = p[i + a];
        if (v < mn[a]) mn[a] = v;
        if (v > mx[a]) mx[a] = v;
      }
      any = true;
    }
  }
  return any;
}

// makeRenderKey moved to plate_viewport_model.cpp as makePlateRenderKey (ImGui-free, testable —
// P2 viz review MAJOR-1: the key now folds in geometry.inputRevision so a Load-face /
// Center-on-origin re-derive that reuses the bodies allocation still re-renders).

// Lowercase axis tag for the hover readout, matching the web SliceView (slice.colAxis / rowAxis are
// the raw 'x' | 'y' | 'z' values).
const char* sliceAxisChar(SliceAxis axis) {
  return axis == SliceAxis::X ? "x" : axis == SliceAxis::Y ? "y" : "z";
}

// colorizeSliceData (the web SliceView paint twin) moved to plate_visualization.cpp so it is
// byte-pinned by plate_visualization_test next to the deliberately-different CLI renderer
// (section-slice review ui MINOR-1; divergence recorded in plate_visualization.hpp).

}  // namespace

void refreshPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                          const PlateViewportGeometry& geometry, const PlateViewportState& state,
                          const PlateViewportDeps& deps) {
  if (!deps.upload) return;
  const bool haveResult = result && result->ok;
  const CadPlan cad = buildViewportCadPlan(geometry);
  const bool haveCad = !cad.surfaces.empty();
  const int mode = viewportMode(haveResult, haveCad, state);

  switch (mode) {
    case 1: {  // 2D temperature section (axis-aware — mirrors web SliceView)
      const auto range = cryo::plate::viz::finiteTempRange(result->solid, result->T);
      const PlateSliceData slice = extractPlateSlice(result->grid, result->solid, result->T,
                                                     state.sliceAxis, state.sliceK);
      const PlateViewportPixels pixels = colorizeSliceData(slice, range);
      deps.upload(slice.cols, slice.rows, pixels);
      break;
    }
    case 2:
    case 3: {  // 3D surface voxels, with the CAD overlay in mode 3
      const std::vector<CadSurfaceRef>* overlay = mode == 3 ? &cad.surfaces : nullptr;
      const PlateViewportPixels pixels =
          renderSurface3D(*result, kSurfaceWidth, kSurfaceHeight, state.camAz, state.camEl,
                          state.cutoff3d, overlay);
      deps.upload(kSurfaceWidth, kSurfaceHeight, pixels);
      break;
    }
    case 4: {  // pre-solve translucent CAD preview
      std::array<double, 3> mn{};
      std::array<double, 3> mx{};
      if (!cadPreviewBounds(geometry, cad, mn, mx)) break;
      const PlateViewportPixels pixels = renderCadPreview3D(cad.surfaces, mn, mx, kSurfaceWidth,
                                                            kSurfaceHeight, state.camAz, state.camEl);
      deps.upload(kSurfaceWidth, kSurfaceHeight, pixels);
      break;
    }
    case 5: {  // 2D section as a 3D temperature relief (native-only; same axis/scrub/colormap)
      const auto range = cryo::plate::viz::finiteTempRange(result->solid, result->T);
      const PlateSliceData slice = extractPlateSlice(result->grid, result->solid, result->T,
                                                     state.sliceAxis, state.sliceK);
      const HeightfieldMesh mesh =
          buildSliceHeightfield(slice, kHeightfieldMaxQuads, kHeightfieldPlateauFrac);
      // COLOR normalizes to the whole-result range (like the flat section paint and the legend);
      // HEIGHT normalizes to the slice's own range, which buildSliceHeightfield captured.
      const PlateViewportPixels pixels = renderSliceHeightfield(mesh, range, kSurfaceWidth,
                                                                kSurfaceHeight, state.hfAz,
                                                                state.hfEl);
      deps.upload(kSurfaceWidth, kSurfaceHeight, pixels);
      break;
    }
    default:
      break;  // nothing to draw
  }
}

void refreshPlateRegionCells(PlateViewportCache& cache, const PlateViewportGeometry& geometry,
                             const PlateViewportDeps& deps) {
  refreshRegionCellCounts(cache.placement, placementPreviewInputsFor(geometry, deps),
                          geometry.inputRevision);
}

void drawPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                       const PlateViewportGeometry& geometry, PlateViewportState& state,
                       PlateViewportCache& cache, const PlateViewportDeps& deps, double materialK) {
  const bool haveResult = result && result->ok;
  const CadPlan cad = buildViewportCadPlan(geometry);
  const bool haveCad = !cad.surfaces.empty();

  if (haveResult && cache.legendResult.lock() != result) {
    cache.legendResult = result;
    cache.legendRange = cryo::plate::viz::finiteTempRange(result->solid, result->T);
  }

  // ---- controls (post-solve only; the pre-solve preview has no field to slice) ----
  if (haveResult) {
    ImGui::Checkbox("3D surface view", &state.view3d);
    if (!state.view3d) {
      // Section axis selector — labels byte-verbatim with the web SliceView segmented control
      // (gated in bathStringParity.json; the separator is U+00B7 MIDDLE DOT). Selecting an axis
      // recenters the scrub to that axis's middle slice (setPlateSliceAxis, mirrors web).
      if (ImGui::RadioButton("X · side", state.sliceAxis == SliceAxis::X))
        setPlateSliceAxis(state, SliceAxis::X, result->grid);
      ImGui::SameLine();
      if (ImGui::RadioButton("Y · front", state.sliceAxis == SliceAxis::Y))
        setPlateSliceAxis(state, SliceAxis::Y, result->grid);
      ImGui::SameLine();
      if (ImGui::RadioButton("Z · plan", state.sliceAxis == SliceAxis::Z))
        setPlateSliceAxis(state, SliceAxis::Z, result->grid);

      const int count = plateSliceCount(result->grid, state.sliceAxis);
      int k = state.sliceK;
      if (ImGui::SliderInt("##slicepos", &k, 0, std::max(0, count - 1))) state.sliceK = k;
      ImGui::SameLine();
      // Position readout — same format as web: "<AXIS> = <mm> · <idx+1>/<count>".
      const PlateSliceData readout =
          extractPlateSlice(result->grid, result->solid, result->T, state.sliceAxis, state.sliceK);
      const char* axisUpper =
          state.sliceAxis == SliceAxis::X ? "X" : state.sliceAxis == SliceAxis::Y ? "Y" : "Z";
      ImGui::Text("%s = %s · %d/%d", axisUpper, cryo::app::fmtMm(readout.worldPos, 1).c_str(),
                  readout.index + 1, count);
      // Section heightfield toggle (native-only, no web twin — so NOT a gated parity string).
      // Offered here, alongside the flat section's controls and ONLY while "3D surface view" is
      // off, because it renders the very same section: the axis radios and the scrub slider above
      // keep driving it, live. Drawn first so it reads as a peer of the view itself rather than of
      // the two flat-view overlays below it.
      ImGui::Checkbox("Heightfield (3D relief)", &state.heightfield);
      // The two flat-section overlays below only mean anything on the flat paint: the streamline
      // polylines are laid out in the section's 2D cell space, and "Smooth shading" picks the
      // texture sampler for a section texture the relief does not upload. Disabled (not hidden)
      // under the heightfield so the control block never reflows as the toggle flips.
      ImGui::BeginDisabled(state.heightfield);
      // Heat-flux streamline overlay toggle (string byte-verbatim with web SliceView; gated).
      ImGui::Checkbox("Heat flux streamlines", &state.showStreamlines);
      // Smooth-shading toggle (D-V4-4; string byte-verbatim with web SliceView; gated). Selects the
      // linear vs nearest slice sampler at draw time — no re-upload, colormap unchanged.
      ImGui::Checkbox("Smooth shading", &state.showSmooth);
      ImGui::EndDisabled();
    } else {
      const int nz = std::max(1, result->grid.nz);
      int layers = effectivePlateViewportLayers(state, nz);
      if (ImGui::SliderInt("##zcutoff", &layers, 1, nz)) setPlateViewportLayers(state, layers, nz);
      ImGui::SameLine();
      const double zTop = result->grid.origin[2] + layers * result->grid.dx;
      ImGui::Text("Z slice ≤ %s", cryo::app::fmtMm(zTop, 1).c_str());
      // Web "CAD surface" overlay toggle (string byte-verbatim). Only meaningful over the 3D field.
      if (haveCad) ImGui::Checkbox("CAD surface", &state.showCad);
    }
  }

  const int mode = viewportMode(haveResult, haveCad, state);
  // The CAD preview never draws through the z-cutoff (its slider exists only post-solve), so a
  // cutoff left over from a dropped result must not switch its picker off.
  const int pickCutoff = placementPickCutoff(mode == 4, state.cutoff3d);

  // Authoring controls must precede the available-height measurement below.
  const bool authoringAvailable = (mode == 2 || mode == 3 || mode == 4) &&
                                  (deps.placeLoad || deps.placeRegion);
  if (authoringAvailable) {
    auto& editor = state.editor;
    for (const auto tool : {PlacementTool::Orbit, PlacementTool::Region, PlacementTool::Load}) {
      if (tool != PlacementTool::Orbit) ImGui::SameLine();
      const char* label = tool == PlacementTool::Orbit ? "Orbit" :
                          tool == PlacementTool::Region ? "Place region" : "Place load";
      if (ImGui::RadioButton(label, editor.tool == tool)) selectPlacementTool(editor, tool);
    }
    if (editor.tool != PlacementTool::Orbit) {
      ImGui::SetNextItemWidth(92.0f * uiScale());
      ImGui::InputDouble("W##placement", &editor.power, 0, 0, "%.1f");
      ImGui::SetNextItemWidth(92.0f * uiScale());
      ImGui::InputDouble("width mm", &editor.widthMm, 0, 0, "%.2f");
      ImGui::SetNextItemWidth(92.0f * uiScale());
      ImGui::InputDouble("height mm", &editor.heightMm, 0, 0, "%.2f");
      if (editor.tool == PlacementTool::Region) {
        ImGui::SetNextItemWidth(92.0f * uiScale());
        ImGui::InputDouble("thickness mm", &editor.thicknessMm, 0, 0, "%.2f");
      }
      clampPlacementFields(editor);
      ImGui::TextWrapped("%s", placementToolHint(editor.tool));
      if (const char* why = pick3dDisabledReason(pickCutoff)) ImGui::TextWrapped("%s", why);
      if (!editor.message.empty()) ImGui::TextWrapped("%s", editor.message.c_str());
      {
        const std::string note = placementPreviewNote(cache.placement.grid.get());
        if (!note.empty()) ImGui::TextWrapped("%s", note.c_str());
      }
      // WantTextInput still reports last frame's active field, so the Escape that cancels a
      // W / size edit here (or a field in another column) never also disarms the tool.
      if (placementEscapeCancels(ImGui::IsKeyPressed(ImGuiKey_Escape, false),
                                 ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) ||
                                     ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows),
                                 ImGui::GetIO().WantTextInput))
        selectPlacementTool(editor, PlacementTool::Orbit);
    }
  }

  // ---- re-render + upload only when the frame's render identity changed ----
  const PlateViewportTextureView beforeTexture =
      deps.currentTexture ? deps.currentTexture() : PlateViewportTextureView{};
  const bool textureMissing = beforeTexture.textureId == ImTextureID{} ||
                              beforeTexture.width <= 0 || beforeTexture.height <= 0;
  if (mode != 0) {
    const PlateViewportRenderKey key =
        makePlateRenderKey(result.get(), geometry, cad.surfaces.size(), state, mode);
    if (!cache.lastRenderKey.has_value() || !(*cache.lastRenderKey == key) || textureMissing) {
      refreshPlateViewport(result, geometry, state, deps);
      cache.lastRenderKey = key;
    }
  }

  // ---- field / preview image ----
  const PlateViewportTextureView texture =
      deps.currentTexture ? deps.currentTexture() : PlateViewportTextureView{};
  if (mode != 0 && texture.textureId != ImTextureID{} && texture.width > 0 && texture.height > 0) {
    const bool cadPreview = mode == 4;
    // The FLAT 2D temperature section is the only view that mouse-wheel zooms (native-only, no web
    // twin) — the 3D surface / CAD preview / heightfield keep drag-to-rotate only. Every 2D-only
    // affordance below (wheel zoom, pan, the streamline overlay, the per-voxel hover probe) keys
    // off this flag, so the heightfield's mode 5 opts out of all of them at once.
    const bool section2d = mode == 1;
    const bool heightfield3d = mode == 5;
    // Bug fix — the frame-to-frame "doubled/ghosted" legend: the caption line below must be
    // drawn BEFORE `avail` is measured, not after. The fit used to read GetContentRegionAvail()
    // first and print the caption second, so `avail.y` still counted the room this text line was
    // about to consume — the image below came out systematically one text line too TALL for the
    // space actually left. On a window whose height sits near this child's scroll threshold, that
    // overflow could trip the (default, scrolling) child's vertical scrollbar into showing; since
    // the image's own aspect-locked height shrinks whenever the scrollbar narrows the available
    // width, the scrollbar's appearance could then oscillate every frame — shown (narrower) -> a
    // shorter image -> content fits -> hidden next frame (wider) -> a taller image -> overflow
    // again -> shown again — moving the image, and the legend pinned to its bottom-right corner,
    // by the scrollbar's width on alternating frames. A single screenshot only ever catches one
    // side of that flip (looks clean); live, it reads as doubled/ghosted text. Measuring `avail`
    // AFTER the caption removes the systematic overflow that tripped the scrollbar in the first
    // place.
    if (cadPreview) {
      ImGui::TextUnformatted("CAD surface (drag to rotate)");
    } else if (state.view3d) {
      ImGui::TextUnformatted("3D surface voxels (temperature; drag to rotate)");
    } else if (heightfield3d) {
      ImGui::TextUnformatted("temperature relief (height + color = temperature; drag to rotate)");
    } else {
      ImGui::TextUnformatted("temperature section (blue=cool -> red=hot; scroll to zoom)");
    }
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float textureWidth = static_cast<float>(texture.width);
    const float textureHeight = static_cast<float>(texture.height);
    const float scale =
        std::min(avail.x / textureWidth, (avail.y - 4.0f * uiScale()) / textureHeight);
    const ImVec2 size(textureWidth * (scale > 0 ? scale : 1.0f),
                      textureHeight * (scale > 0 ? scale : 1.0f));
    const ImVec2 imagePosition = ImGui::GetCursorScreenPos();

    // Mouse-wheel zoom centered on the cursor, clamped 0.5x-8x: solve the pan (screen-px offset
    // of the drawn image from imagePosition) that keeps the same texel under the cursor after the
    // zoom step. Computed BEFORE the item below so the fraction-under-cursor read reflects last
    // frame's drawn rect, matching the hover math the item's IsItemHovered checks use afterward.
    if (section2d && size.x > 0 && size.y > 0 &&
        ImGui::IsMouseHoveringRect(imagePosition,
                                   ImVec2(imagePosition.x + size.x, imagePosition.y + size.y))) {
      const float wheel = ImGui::GetIO().MouseWheel;
      if (wheel != 0.0f) {
        const double oldZoom = state.zoom2d;
        const double newZoom =
            std::clamp(oldZoom * std::pow(1.1, static_cast<double>(wheel)), 0.5, 8.0);
        if (newZoom != oldZoom) {
          const ImVec2 mouse = ImGui::GetIO().MousePos;
          const double oldImgX = imagePosition.x + state.panPx2dX;
          const double oldImgY = imagePosition.y + state.panPx2dY;
          const double fracX = (mouse.x - oldImgX) / (size.x * oldZoom);
          const double fracY = (mouse.y - oldImgY) / (size.y * oldZoom);
          state.panPx2dX = (mouse.x - fracX * size.x * newZoom) - imagePosition.x;
          state.panPx2dY = (mouse.y - fracY * size.y * newZoom) - imagePosition.y;
          state.zoom2d = newZoom;
        }
      }
    }
    // Identity (imgPos==imagePosition, imgSize==size) outside the 2D section, so the 3D/CAD paths
    // paint byte-identically to before.
    const ImVec2 imgPos = section2d
                              ? ImVec2(imagePosition.x + static_cast<float>(state.panPx2dX),
                                       imagePosition.y + static_cast<float>(state.panPx2dY))
                              : imagePosition;
    const ImVec2 imgSize = section2d
                               ? ImVec2(size.x * static_cast<float>(state.zoom2d),
                                        size.y * static_cast<float>(state.zoom2d))
                               : size;

    // Reserve the ORIGINAL fit footprint as the hoverable/draggable item (so a zoomed section
    // never reflows the rest of the panel, and orbit/hover below keep testing the same rect they
    // always have), then paint the — possibly zoomed/panned — texture clipped to that footprint.
    ImGui::InvisibleButton("##plate_viewport_image", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    ImDrawList* imgDl = ImGui::GetWindowDrawList();
    imgDl->PushClipRect(imagePosition, ImVec2(imagePosition.x + size.x, imagePosition.y + size.y),
                        true);
    // Smooth shading (D-V4-4) applies to the 2D section only; the 3D and CAD previews are always
    // point-sampled. D-V4-9: the ImGui Vulkan backend ignores per-texture samplers and binds a
    // global LINEAR sampler, so LINEAR is the default and a NEAREST choice emits the backend's
    // SetSamplerNearest callback around the image, then resets to the backend default so the
    // legend/streamlines/fonts stay linear (drawImageWithSampler — the guarded wiring).
    drawImageWithSampler(
        imgDl, viewportImageSampler(state.view3d, state.showSmooth, cadPreview, heightfield3d),
        texture.setSamplerNearest,
        [&] {
          imgDl->AddImage(texture.textureId, imgPos,
                          ImVec2(imgPos.x + imgSize.x, imgPos.y + imgSize.y));
        });

    // Heat-flux streamline overlay: drawn over the section quad each frame (draw list, not part of
    // the uploaded texture). Cell (c,r) maps to the same flipped screen position as the painter,
    // through the zoomed image rect (imgPos/imgSize) so it tracks the zoom; clipped like the image.
    if (section2d && state.showStreamlines && size.x > 0 && size.y > 0) {
      const PlateSliceData slice =
          extractPlateSlice(result->grid, result->solid, result->T, state.sliceAxis, state.sliceK);
      const StreamlineField field = computeStreamlines(slice, result->grid.dx, materialK);
      const double mlo = field.magRange ? (*field.magRange)[0] : 0.0;
      const double mhi = field.magRange ? (*field.magRange)[1] : 1.0;
      const double mspan = mhi > mlo ? mhi - mlo : 1.0;
      ImDrawList* dl = imgDl;
      const float thickness = std::max(1.0f, 1.3f * uiScale());
      std::vector<ImVec2> pts;
      for (const Streamline& line : field.lines) {
        if (line.points.size() < 2) continue;
        const double norm = std::min(1.0, std::max(0.0, (line.seedMag - mlo) / mspan));
        const int alpha = static_cast<int>((0.35 + 0.5 * norm) * 255.0 + 0.5);
        const ImU32 col = IM_COL32(245, 245, 250, alpha);
        pts.clear();
        pts.reserve(line.points.size());
        for (const auto& p : line.points) {
          const float sx =
              imgPos.x + static_cast<float>((p[0] + 0.5) / slice.cols) * imgSize.x;
          const float sy = imgPos.y +
                           static_cast<float>((slice.rows - 1 - p[1] + 0.5) / slice.rows) * imgSize.y;
          pts.push_back(ImVec2(sx, sy));
        }
        dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, ImDrawFlags_None, thickness);
        // Direction cues (D-V4-3): filled arrowhead glyphs at fixed arc-length spacing, built in
        // cell space (tip + two barbs, centered on the anchor) and mapped through the SAME flipped
        // cell→screen transform as the polyline, so the flow direction reads correctly. Same color
        // as the line. Pure/deterministic; mirrors web SliceView.
        const double arrowHalf = kStreamArrowSize * 0.5;
        for (const StreamArrow& a : streamlineArrowheads(line.points, kStreamArrowSpacing)) {
          const double perpC = -a.dir[1];
          const double perpR = a.dir[0];
          const double tipC = a.pos[0] + a.dir[0] * arrowHalf;
          const double tipR = a.pos[1] + a.dir[1] * arrowHalf;
          const double baseC = a.pos[0] - a.dir[0] * arrowHalf;
          const double baseR = a.pos[1] - a.dir[1] * arrowHalf;
          auto toScreen = [&](double cc, double rr) {
            return ImVec2(
                imgPos.x + static_cast<float>((cc + 0.5) / slice.cols) * imgSize.x,
                imgPos.y +
                    static_cast<float>((slice.rows - 1 - rr + 0.5) / slice.rows) * imgSize.y);
          };
          dl->AddTriangleFilled(toScreen(tipC, tipR),
                                toScreen(baseC + perpC * arrowHalf, baseR + perpR * arrowHalf),
                                toScreen(baseC - perpC * arrowHalf, baseR - perpR * arrowHalf), col);
        }
      }
    }
    imgDl->PopClipRect();
    if (haveResult && cache.legendRange.has_value())
      drawPlateLegend(imagePosition, size, *cache.legendRange);

    // Drag-to-rotate, one idiom for every 3D view here. The heightfield writes its OWN camera
    // pair (hfAz/hfEl) so orbiting the relief never disturbs the surface-voxel framing, and vice
    // versa — otherwise the same gesture, the same degrees-per-pixel, the same pole clamps.
    const bool viewCanOrbit = (haveResult && state.view3d) || cadPreview || heightfield3d;
    // An armed tool takes the LEFT drag for authoring; right-drag still orbits (M6 iv).
    const bool armed = authoringAvailable && state.editor.tool != PlacementTool::Orbit;
    const OrbitDrag orbit = placementOrbitDrag(viewCanOrbit, armed,
                                               ImGui::IsMouseDragging(ImGuiMouseButton_Left),
                                               ImGui::IsMouseDragging(ImGuiMouseButton_Right));
    if (orbit != OrbitDrag::None && ImGui::IsItemHovered()) {
      const ImGuiMouseButton orbitButton =
          orbit == OrbitDrag::Right ? ImGuiMouseButton_Right : ImGuiMouseButton_Left;
      const ImVec2 delta = ImGui::GetMouseDragDelta(orbitButton);
      if (heightfield3d)
        orbitPlateHeightfield(state, static_cast<double>(delta.x), static_cast<double>(delta.y));
      else
        orbitPlateViewport(state, static_cast<double>(delta.x), static_cast<double>(delta.y));
      ImGui::ResetMouseDragDelta(orbitButton);
      // No direct refresh: the render-key check re-renders next frame (same latency as before).
    }

    // Use the same CAD owner and the same stable plate datum before and after a solve. The
    // augmented result origin is deliberately never used as the authored side-face datum.
    if (authoringAvailable && geometry.bounds && size.x > 0 && size.y > 0) {
      std::optional<cryostudio::OrbitCamera> placementCamera;
      if (cadPreview) {
        std::array<double, 3> mn{}, mx{};
        if (cadPreviewBounds(geometry, cad, mn, mx))
          placementCamera = cryostudio::makeCadPreviewCamera(
              mn, mx, kSurfaceWidth, kSurfaceHeight, state.camAz, state.camEl);
      } else if (haveResult) {
        const auto& g = result->grid;
        const std::array<double, 3> center{g.origin[0] + 0.5 * g.nx * g.dx,
                                          g.origin[1] + 0.5 * g.ny * g.dx,
                                          g.origin[2] + 0.5 * g.nz * g.dx};
        placementCamera = cryostudio::makeOrbitCamera(center,
            std::max({g.nx * g.dx, g.ny * g.dx, g.nz * g.dx}),
            kSurfaceWidth, kSurfaceHeight, state.camAz, state.camEl);
      }
      if (placementCamera) {
        const auto& bodies = geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies;
        const std::vector<cryo::HeatSourceRect> noSources;
        const auto& sources = geometry.sourceRects ? *geometry.sourceRects : noSources;
        // Keyed on what the preview READS, not on plateInputRevision: a label, watts or region
        // keystroke must not re-voxelize on the UI thread.
        const PlacementPreviewInputs previewInputs = placementPreviewInputsFor(geometry, deps);
        const auto currentPreview = [&]() {
          return currentPlacementPreview(cache.placement, previewInputs);
        };
        const auto ensurePlacementGrid = [&]() {
          (void)ensurePlacementPreview(cache.placement, previewInputs);
        };
        // Face tints need the realized skyline; component regions need the actual outline.
        if (std::any_of(sources.begin(), sources.end(),
                        [](const auto& r) { return r.face.has_value(); }) ||
            std::any_of(bodies.begin(), bodies.end(),
                        [](const auto& b) { return b.component && !b.regions.empty(); }))
          ensurePlacementGrid();
        // The counts the quads (and the load-map advisory, see refreshPlateRegionCells) read.
        refreshRegionCellCounts(cache.placement, previewInputs, geometry.inputRevision);
        const PlacementPreview* preview = currentPreview();
        const auto* placementGrid = preview && preview->ok ? &preview->grid : nullptr;
        if (cache.placement.quadRevision != geometry.inputRevision) {
          cache.placementQuadCache = placementQuads(*geometry.bounds, bodies, sources,
              geometry.bodies, placementGrid, geometry.hiddenBodies,
              &cache.placement.regionCells);
          cache.placement.quadRevision = geometry.inputRevision;
        }
        imgDl->PushClipRect(imagePosition,
            ImVec2(imagePosition.x + size.x, imagePosition.y + size.y), true);
        for (const auto& quad : cache.placementQuadCache) {
          ImVec2 corners[4];
          bool visible = true;
          for (int c = 0; c < 4; ++c) {
            const auto screen = cryostudio::projectScreenPoint(
                *placementCamera, quad.points[c], kSurfaceWidth, kSurfaceHeight);
            visible &= screen.ok;
            corners[c] = ImVec2(imagePosition.x + static_cast<float>(screen.sx / kSurfaceWidth) * size.x,
                                 imagePosition.y + static_cast<float>(screen.sy / kSurfaceHeight) * size.y);
          }
          if (!visible) continue;
          if (!quad.outlineOnly)
            imgDl->AddQuadFilled(corners[0], corners[1], corners[2], corners[3],
                                 quad.region ? IM_COL32(240, 76, 105, 40) : IM_COL32(255, 181, 64, 60));
          imgDl->AddQuad(corners[0], corners[1], corners[2], corners[3],
                         quad.region ? IM_COL32(240, 76, 105, 160) : IM_COL32(255, 181, 64, 180));
        }
        imgDl->PopClipRect();
        auto& editor = state.editor;
        if (armed && !pick3dDisabledReason(pickCutoff)) {
          const ImVec2 mouse = ImGui::GetMousePos();
          const auto ray = cryostudio::cursorRay(*placementCamera, kSurfaceWidth, kSurfaceHeight,
              static_cast<double>(mouse.x - imagePosition.x) / size.x * kSurfaceWidth,
              static_cast<double>(mouse.y - imagePosition.y) / size.y * kSurfaceHeight);
          const auto hit = pickCadSurfaces(cad.surfaces, ray.origin, ray.dir);
          const auto owner = cadPickOwner(cad, hit.surface, bodies);
          if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            editor.message.clear();
            if (const char* why = placementClickRefusal(editor.tool, hit, owner)) {
              editor.message = why;
            } else {
              editor.dragStart = hit;
              editor.dragOwner = owner;
            }
          }
          // Every decision between mouse-up and the store write lives in placementCommit
          // (region_editor_model, its own ctest); this only feeds it and dispatches the result.
          if (editor.dragStart && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            const auto start = *editor.dragStart;
            editor.dragStart.reset();
            if (editor.tool == PlacementTool::Load) ensurePlacementGrid();
            PlacementCommit commit = placementCommit(editor, start, hit, owner,
                ImGui::IsItemHovered(), bodies, sources, (*geometry.bounds)[0], geometry.bodies,
                currentPreview(), static_cast<bool>(deps.placeRegion),
                static_cast<bool>(deps.placeLoad));
            if (commit.kind == PlacementCommit::Kind::Region)
              deps.placeRegion(commit.bodyIndex, std::move(commit.region));
            else if (commit.kind == PlacementCommit::Kind::Load)
              deps.placeLoad(std::move(commit.load));
            editor.message = std::move(commit.message);
          }
        }
      }
    }

    // 3D surface-voxel hover readout (D-V4-5) — the native twin of the web three.js raycast.
    // Only when NOT dragging, so the tooltip never fights the orbit. Rebuild the SAME camera
    // renderSurface3D used this frame (grid center/extent, kSurface dims, live az/el), map the
    // cursor into the offscreen texture, DDA-pick the first solid voxel, and format byte-verbatim
    // with the web tooltip. The CAD overlay (mode 3) carries no field — the pick ignores it.
    if (haveResult && state.view3d && ImGui::IsItemHovered() &&
        !ImGui::IsMouseDragging(ImGuiMouseButton_Left) && size.x > 0 && size.y > 0) {
      const cryo::VoxelGridInfo& g = result->grid;
      const double dx3 = g.dx;
      const std::array<double, 3> center3{g.origin[0] + 0.5 * g.nx * dx3,
                                          g.origin[1] + 0.5 * g.ny * dx3,
                                          g.origin[2] + 0.5 * g.nz * dx3};
      const double maxExt3 = std::max({g.nx * dx3, g.ny * dx3, g.nz * dx3});
      const cryostudio::OrbitCamera cam3 = cryostudio::makeOrbitCamera(
          center3, maxExt3, kSurfaceWidth, kSurfaceHeight, state.camAz, state.camEl);
      const ImVec2 mouse = ImGui::GetMousePos();
      const double tx = static_cast<double>(mouse.x - imagePosition.x) / size.x * kSurfaceWidth;
      const double ty = static_cast<double>(mouse.y - imagePosition.y) / size.y * kSurfaceHeight;
      // E14/M5: pickVoxelFace is the SIBLING of pickSurfaceVoxel's DDA — `cell` is gated
      // element-for-element against pickVoxelRay in render3d_test — so one walk now serves both
      // the shipped temperature line and the new face readout.
      const cryostudio::CursorRay ray3 =
          cryostudio::cursorRay(cam3, kSurfaceWidth, kSurfaceHeight, tx, ty);
      const cryostudio::VoxelFacePick facePick =
          cryostudio::pickVoxelFace(ray3.origin, ray3.dir, g, result->solid, state.cutoff3d);
      const std::int32_t idx = facePick.cell;
      if (idx >= 0 && static_cast<std::size_t>(idx) < result->T.size()) {
        const float t = result->T[static_cast<std::size_t>(idx)];
        if (std::isfinite(t)) {
          const int i = idx % g.nx;
          const int j = (idx / g.nx) % g.ny;
          const int k = idx / (g.nx * g.ny);
          const double wx = g.origin[0] + (i + 0.5) * dx3;
          const double wy = g.origin[1] + (j + 0.5) * dx3;
          const double wz = g.origin[2] + (k + 0.5) * dx3;
          // The shipped line is byte-identical; the M5 face readout is a SECOND line, and under
          // a z-cutoff it is the pinned refusal (the cutoff pick can name an unpainted cell).
          const Pick3dReadout face = voxelPickReadout(g, facePick,
              geometry.bounds ? (*geometry.bounds)[0] : g.origin, state.cutoff3d);
          ImGui::BeginTooltip();
          ImGui::Text("x %s, y %s, z %s → %s", cryo::app::fmtMm(wx, 1).c_str(),
                      cryo::app::fmtMm(wy, 1).c_str(), cryo::app::fmtMm(wz, 1).c_str(),
                      cryo::app::fmtT(t, 2).c_str());
          if (!face.text.empty()) ImGui::TextUnformatted(face.text.c_str());
          ImGui::EndTooltip();
        }
      }
    }

    // E14/M5 — PRE-SOLVE face readout. Hover any face of the CAD preview and read back the
    // owner, the face, and the plate-local u/v in millimetres: exactly the numbers you would
    // type into the load map. The readout itself is READ-ONLY; M6 authoring (placementCommit,
    // above) reuses the same CAD pick and the same plate-bbox datum. The camera is rebuilt
    // through the SAME makeCadPreviewCamera the raster used this frame, so the pick cannot drift
    // from the picture. All the math lives in pick3d_model (ImGui-free, its own ctest).
    if (cadPreview && ImGui::IsItemHovered() &&
        !ImGui::IsMouseDragging(ImGuiMouseButton_Left) && size.x > 0 && size.y > 0) {
      std::array<double, 3> mn{};
      std::array<double, 3> mx{};
      if (cadPreviewBounds(geometry, cad, mn, mx)) {
        const cryostudio::OrbitCamera camCad = cryostudio::makeCadPreviewCamera(
            mn, mx, kSurfaceWidth, kSurfaceHeight, state.camAz, state.camEl);
        const ImVec2 mouse = ImGui::GetMousePos();
        const double tx = static_cast<double>(mouse.x - imagePosition.x) / size.x * kSurfaceWidth;
        const double ty = static_cast<double>(mouse.y - imagePosition.y) / size.y * kSurfaceHeight;
        const cryostudio::CursorRay ray =
            cryostudio::cursorRay(camCad, kSurfaceWidth, kSurfaceHeight, tx, ty);
        // The load map's plate-local datum is the mesh bbox MIN corner, NOT the framing box
        // (which cadPreviewBounds drops by the tallest body so the dies stay in frame).
        const std::array<double, 3> datum =
            geometry.bounds.has_value() ? (*geometry.bounds)[0] : std::array<double, 3>{0, 0, 0};
        const std::vector<cryo::SourceBodySpec>& bodies =
            geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies;
        const Pick3dReadout readout =
            cadPickReadoutFromRay(cad, bodies, datum, ray.origin, ray.dir, pickCutoff);
        if (!readout.text.empty()) ImGui::SetTooltip("%s", readout.text.c_str());
      }
    }

    // FLAT-section probe only (mode 1). Under the heightfield the image is a 3D render, so this
    // screen→cell mapping would name a voxel the cursor is not over; the relief has no probe.
    if (section2d && ImGui::IsItemHovered() && size.x > 0 && size.y > 0) {
      // Axis-aware per-voxel hover readout — mirrors web SliceView: map the cursor into the slice
      // cell (with the same row flip), then report the col/row world coordinates and temperature.
      // Mapped through imgPos/imgSize (the zoomed/panned rect) so a zoomed hover still lands on
      // the right voxel; plateSliceHover's `inside` rejects the letterboxed area outside it.
      const ImVec2 mouse = ImGui::GetMousePos();
      const PlateSliceData slice =
          extractPlateSlice(result->grid, result->solid, result->T, state.sliceAxis, state.sliceK);
      const PlateSliceHover hover =
          plateSliceHover((mouse.x - imgPos.x) / imgSize.x,
                          (mouse.y - imgPos.y) / imgSize.y, slice.cols, slice.rows);
      if (hover.inside) {
        const float t = slice.values[static_cast<std::size_t>(hover.row) *
                                         static_cast<std::size_t>(slice.cols) +
                                     static_cast<std::size_t>(hover.col)];
        if (std::isfinite(t)) {
          const double cw = slice.colOrigin + hover.col * result->grid.dx;
          const double rw = slice.rowOrigin + hover.row * result->grid.dx;
          ImGui::Text("%s %s, %s %s → %s", sliceAxisChar(slice.colAxis),
                      cryo::app::fmtMm(cw, 1).c_str(), sliceAxisChar(slice.rowAxis),
                      cryo::app::fmtMm(rw, 1).c_str(), cryo::app::fmtT(t, 2).c_str());
        }
      }
    }
  } else {
    ImGui::TextUnformatted("Run a solve to see the temperature field.");
  }
}

}  // namespace cryostudio::ui
