// ============================================================================================
// plate_viewport.cpp — native Plate Lab field presentation and thin ImGui interaction adapter.
// ============================================================================================
#include "ui/platelab/plate_viewport.hpp"

#include "plate_visualization.hpp"  // colorizeSliceData (the byte-pinned web-paint twin)
#include "plate_surface_scene.hpp"
#include "render3d.hpp"
#include "ui/platelab/cad_plan.hpp"
#include "ui/platelab/pick3d_model.hpp"       // E14/M5 pre-solve face pick + hover readout
#include "ui/platelab/placement_preview.hpp"  // E14/M6 engine-built placement preview
#include "ui/platelab/ruler_overlay.hpp"
#include "ui/platelab/slice_heightfield.hpp"  // the section-as-3D-relief lane (native-only)
#include "ui/platelab/streamlines.hpp"
#include "ui/platelab/viewport_image_draw.hpp"  // drawImageWithSampler (D-V4-9 nearest wiring)
#include "ui/ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <exception>
#include <limits>
#include <memory>
#include <string>
#include <stdexcept>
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

const std::vector<cryo::TriangleMesh> kNoBodies{};
const std::vector<int> kNoHidden{};
const std::vector<cryo::SourceBodySpec> kNoSourceBodies{};
const std::vector<cryo::HeatSourceRect> kNoSources{};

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
      geometry.meshOwner, geometry.mesh, deps.voxelSize,
      geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies, geometry.bodies,
      geometry.hiddenBodies, deps.maxTotalCells, deps.maxSolidCells, deps.ihsBlock);
}

bool applyViewportEditDraft(ViewportEditState& edit, PlateViewportCache& cache,
    const PlateViewportGeometry& geometry, const PlateViewportDeps& deps) {
  if (!edit.selected || !geometry.bounds || !edit.dirty) return false;
  const auto& bodies = geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies;
  edit.message = viewportEditDraftRefusal(edit, *geometry.bounds, bodies);
  if (!edit.message.empty()) return false;
  if (edit.selected->region) {
    if (!deps.updateRegion) return false;
    deps.updateRegion(edit.selected->bodyIndex, edit.selected->index, edit.region);
  } else {
    if (!deps.updateLoad) return false;
    const auto* preview = ensurePlacementPreview(cache.placement,
                                                 placementPreviewInputsFor(geometry, deps));
    if (!preview || !preview->ok) {
      edit.message = "Cannot verify this move against the plate surface. Adjust the voxel size or geometry.";
      return false;
    }
    const auto& grid = preview->grid;
    if (const auto reason = loadPlanRefusal(edit.load, bodies, preview->ihs,
                                            grid.nx, grid.ny, grid.dx)) {
      edit.message = *reason;
      return false;
    }
    auto center = edit.facePoint;
    const auto axes = loadFaceInPlaneAxes(edit.selected->dir);
    center[axes[0]] = (*geometry.bounds)[0][axes[0]] + edit.load.x + 0.5 * edit.load.w;
    center[axes[1]] = (*geometry.bounds)[0][axes[1]] + edit.load.y + 0.5 * edit.load.d;
    const auto check = checkLoadPlacement(grid, grid.solid, (*geometry.bounds)[0], center,
                                          edit.load, &preview->cellOwner);
    if (!check.ok) { edit.message = check.reason; return false; }
    deps.updateLoad(edit.selected->index, edit.load);
  }
  edit.dirty = false;
  edit.message = "Updated.";
  return true;
}

void drawViewportEditInspector(PlateViewportState& state, PlateViewportCache& cache,
    const PlateViewportGeometry& geometry, const PlateViewportDeps& deps) {
  auto& edit = state.directEdit;
  const auto& bodies = geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies;
  const auto& sources = geometry.sourceRects ? *geometry.sourceRects : kNoSources;
  if (!syncViewportEditSelection(edit, sources, bodies, geometry.inputRevision)) return;
  const bool region = edit.selected->region;
  ImGui::PushID("viewport_edit");
  ImGui::Text("Selected %s: %s", region ? "region" : "load",
               edit.identity.empty() ? "unnamed" : edit.identity.c_str());
  ImGui::SameLine();
  if (ImGui::SmallButton("Deselect")) { edit = {}; ImGui::PopID(); return; }
  const auto field = [&](const char* name, double& metres) {
    if (ImGui::GetContentRegionAvail().x < 180 * uiScale()) ImGui::NewLine();
    double mm = metres * 1000;
    ImGui::SetNextItemWidth(105 * uiScale());
    if (ImGui::InputDouble(name, &mm, 0, 0, "%.17g")) {
      metres = mm * 0.001;
      edit.dirty = true;
      edit.message.clear();
    }
  };
  ImGui::BeginDisabled(edit.drag.has_value());
  if (region) {
    field("x mm", edit.region.x); ImGui::SameLine(); field("y mm", edit.region.y);
    ImGui::SameLine(); field("depth mm", edit.region.z);
    field("width mm", edit.region.w); ImGui::SameLine(); field("depth span mm", edit.region.d);
    ImGui::SameLine(); field("thickness mm", edit.region.h);
  } else {
    const auto axes = loadFaceInPlaneAxes(edit.selected->dir);
    ImGui::TextDisabled("Face %s; u = %c, v = %c", cryo::toString(
        static_cast<cryo::LoadFaceDir>(edit.selected->dir)), worldAxisChar(axes[0]), worldAxisChar(axes[1]));
    field("u mm", edit.load.x); ImGui::SameLine(); field("v mm", edit.load.y);
    field("width mm", edit.load.w); ImGui::SameLine(); field("height mm", edit.load.d);
  }
  double& watts = region ? edit.region.power : edit.load.power;
  ImGui::SetNextItemWidth(105 * uiScale());
  if (ImGui::InputDouble("Power W", &watts, 0, 0, "%.17g")) edit.dirty = true;
  ImGui::SameLine();
  ImGui::BeginDisabled(!edit.dirty);
  if (ImGui::Button("Apply")) (void)applyViewportEditDraft(edit, cache, geometry, deps);
  ImGui::EndDisabled();
  ImGui::EndDisabled();
  if (!edit.message.empty()) ImGui::TextWrapped("%s", edit.message.c_str());
  ImGui::PopID();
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

// One displayed camera for raster, picks and overlays, in physical render pixels.
std::optional<cryostudio::OrbitCamera> viewportCamera(
    const cryo::PlateSimResult* result, const PlateViewportGeometry& geometry, const CadPlan& cad,
    const PlateViewportState& state, int mode, int w, int h,
    const std::optional<std::array<std::array<double, 3>, 2>>& cachedCadBounds = {}) {
  if (mode == 5)
    return cryostudio::makeOrbitCamera({0, 0, 0}, 1.0, w, h, state.hfAz, state.hfEl,
                                       state.hfNavigation);
  std::array<double, 3> mn{}, mx{};
  if (mode == 4) {
    if (cachedCadBounds) { mn = (*cachedCadBounds)[0]; mx = (*cachedCadBounds)[1]; }
    else if (!cadPreviewBounds(geometry, cad, mn, mx)) return std::nullopt;
  } else if ((mode == 2 || mode == 3) && result) {
    const auto& g = result->grid;
    mn = g.origin;
    mx = {mn[0] + g.nx * g.dx, mn[1] + g.ny * g.dx, mn[2] + g.nz * g.dx};
  } else return std::nullopt;
  const std::array<double, 3> center{0.5 * (mn[0] + mx[0]), 0.5 * (mn[1] + mx[1]),
                                      0.5 * (mn[2] + mx[2])};
  return cryostudio::makeOrbitCamera(center,
      std::max({mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2], 1e-4}),
      w, h, state.camAz, state.camEl, state.navigation);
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
                          const PlateViewportDeps& deps, int renderWidth, int renderHeight,
                          const cryostudio::OrbitCamera* camera) {
  if (!deps.upload) return;
  const bool haveResult = result && result->ok;
  const CadPlan cad = buildViewportCadPlan(geometry);
  const bool haveCad = !cad.surfaces.empty();
  const int mode = viewportMode(haveResult, haveCad, state);

  const auto fallbackCamera = camera ? std::optional<cryostudio::OrbitCamera>{}
                                    : viewportCamera(result.get(), geometry, cad, state, mode,
                                                       renderWidth, renderHeight);
  if (!camera && fallbackCamera) camera = &*fallbackCamera;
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
          renderSurface3D(*result, renderWidth, renderHeight, state.camAz, state.camEl,
                          state.cutoff3d, overlay, camera);
      deps.upload(renderWidth, renderHeight, pixels);
      break;
    }
    case 4: {  // pre-solve translucent CAD preview
      std::array<double, 3> mn{};
      std::array<double, 3> mx{};
      if (!cadPreviewBounds(geometry, cad, mn, mx)) break;
      const PlateViewportPixels pixels = renderCadPreview3D(cad.surfaces, mn, mx, renderWidth,
                                                            renderHeight, state.camAz, state.camEl, camera);
      deps.upload(renderWidth, renderHeight, pixels);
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
      const PlateViewportPixels pixels = renderSliceHeightfield(mesh, range, renderWidth,
                                                                renderHeight, state.hfAz,
                                                                state.hfEl, camera);
      deps.upload(renderWidth, renderHeight, pixels);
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
  const auto cadKey = makePlateCadGeometryKey(geometry);
  const bool ownerChanged = cache.cadMeshOwner.owner_before(geometry.meshOwner) ||
      geometry.meshOwner.owner_before(cache.cadMeshOwner) ||
      cache.cadRawOwner.owner_before(geometry.rawImportOwner) ||
      geometry.rawImportOwner.owner_before(cache.cadRawOwner);
  if (!cache.cadKey || *cache.cadKey != cadKey || ownerChanged) {
    cache.cad = buildViewportCadPlan(geometry);
    cache.cadKey = cadKey;
    cache.cadMeshOwner = geometry.meshOwner;
    cache.cadRawOwner = geometry.rawImportOwner;
    cache.cadBounds.reset();
    std::array<double, 3> mn{}, mx{};
    if (cadPreviewBounds(geometry, cache.cad, mn, mx)) cache.cadBounds = {{mn, mx}};
    ++cache.cadRevision;
  }
  const CadPlan& cad = cache.cad;
  const bool haveCad = !cad.surfaces.empty();

  if (cache.rulerMesh != geometry.mesh ||
      cache.rulerGeometry.owner_before(geometry.meshOwner) ||
      geometry.meshOwner.owner_before(cache.rulerGeometry)) {
    clearRuler(state.ruler);
    state.directEdit = {};
    cache.rulerGeometry = geometry.meshOwner;
    cache.rulerMesh = geometry.mesh;
  }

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
      const char* label = tool == PlacementTool::Orbit ? "Select / orbit" :
                          tool == PlacementTool::Region ? "Place region" : "Place load";
      if (ImGui::RadioButton(label, editor.tool == tool)) {
        selectPlacementTool(editor, tool);
        cancelViewportEditDrag(state.directEdit);
      }
    }
    if (editor.tool != PlacementTool::Orbit) {
      ImGui::SetNextItemWidth(92.0f * uiScale());
      ImGui::InputDouble("W##placement", &editor.power, 0, 0, "%.1f");
      ImGui::SetNextItemWidth(92.0f * uiScale());
      ImGui::InputDouble("width mm", &editor.widthMm, 0, 0, "%.17g");
      ImGui::SetNextItemWidth(92.0f * uiScale());
      ImGui::InputDouble("height mm", &editor.heightMm, 0, 0, "%.17g");
      if (editor.tool == PlacementTool::Region) {
        ImGui::SetNextItemWidth(92.0f * uiScale());
        ImGui::InputDouble("thickness mm", &editor.thicknessMm, 0, 0, "%.17g");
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

  const bool cadPreview = mode == 4;
  const bool section2d = mode == 1;
  const bool heightfield3d = mode == 5;
  const bool viewCanOrbit = mode >= 2;
  if (viewCanOrbit) {
    auto& navigation = heightfield3d ? state.hfNavigation : state.navigation;
    if (ImGui::Button("Fit")) { navigation.zoom = 1.0; navigation.targetOffset = {}; }
    ImGui::SameLine();
    if (ImGui::Button("Reset view")) resetPlateViewportCamera(state);
    ImGui::SameLine();
    ImGui::Checkbox("Orthographic", &navigation.orthographic);
    const char* views[] = {"Isometric", "Top", "Bottom", "Front", "Back", "Left", "Right"};
    ImGui::SetNextItemWidth(125.0f * uiScale());
    if (ImGui::BeginCombo("##standardview", "Standard view")) {
      for (int i = 0; i < 7; ++i) if (ImGui::Selectable(views[i])) {
        const double az[] = {35, 0, 0, 0, 180, -90, 90};
        const double el[] = {33, 90, -90, 0, 0, 0, 0};
        if (heightfield3d) { state.hfAz = az[i]; state.hfEl = el[i]; }
        else setPlateViewportCamera(state, az[i], el[i]);
      }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    float renderScale = static_cast<float>(state.renderScale * 100.0);
    ImGui::SetNextItemWidth(130.0f * uiScale());
    if (ImGui::SliderFloat("Render scale", &renderScale, 25.0f, 100.0f, "%.0f%%"))
      state.renderScale = renderScale / 100.0;
    if (cache.lastRenderKey && cache.lastRenderKey->renderWidth > 0) {
      ImGui::SameLine();
      ImGui::TextDisabled("%d x %d px - %s", cache.lastRenderKey->renderWidth,
                           cache.lastRenderKey->renderHeight, deps.renderSurface ? "GPU" : "CPU");
    }
  } else if (mode == 1 && ImGui::Button("Fit section")) {
    state.zoom2d = 1.0;
    state.panPx2dX = state.panPx2dY = 0.0;
  }

  if ((mode == 2 || mode == 3 || mode == 4) && pickCutoff < 0) {
    drawPlateRulerControls(state.ruler);
    if (state.ruler.enabled) {
      cancelViewportEditDrag(state.directEdit);
      state.editor.dragStart.reset();
    }
    if (!state.ruler.enabled && state.editor.tool == PlacementTool::Orbit &&
        (deps.updateLoad || deps.updateRegion)) {
      ImGui::Checkbox("Select through surfaces", &state.selectThroughSurfaces);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Select embedded regions through the plate or body. Off: select only exposed objects.");
      ImGui::TextDisabled("Click a load or region to inspect; drag it to move. Escape cancels.");
    }
  } else if (mode == 2 || mode == 3) {
    cancelViewportEditDrag(state.directEdit);
    endRulerDrag(state.ruler, true);
    ImGui::TextDisabled("Show the full solid to measure or edit surface objects.");
  }
  if (cadPreview) ImGui::TextUnformatted("CAD surface - drag to orbit, middle/Shift-drag to pan, scroll to zoom");
  else if (state.view3d) ImGui::TextUnformatted("3D temperature - drag to orbit, middle/Shift-drag to pan, scroll to zoom");
  else if (heightfield3d) ImGui::TextUnformatted("Temperature relief - drag to orbit, middle/Shift-drag to pan, scroll to zoom");
  else if (mode == 1) ImGui::TextUnformatted("Temperature section - middle/Shift-drag to pan, scroll to zoom");
  if (mode >= 2 && !deps.renderSurface && !deps.surfaceUnavailableReason.empty())
    ImGui::TextWrapped("GPU preview unavailable; using CPU: %s", deps.surfaceUnavailableReason.c_str());
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 viewportSize(std::max(1.0f, avail.x),
                            std::max(1.0f, avail.y - 4.0f * uiScale()));
  const auto framebufferScale = ImGui::GetIO().DisplayFramebufferScale;
  const auto dimensions = plateViewportRenderSize(viewportSize.x, viewportSize.y,
      framebufferScale.x, framebufferScale.y, state.renderScale);
  const int renderWidth = dimensions[0], renderHeight = dimensions[1];
  const auto frameCamera = viewportCamera(result.get(), geometry, cad, state, mode,
                                            renderWidth, renderHeight, cache.cadBounds);
  const bool gpuSurface = mode >= 2 && static_cast<bool>(deps.renderSurface);

  // ---- re-render + upload only when the frame's render identity changed ----
  const PlateViewportTextureView beforeTexture = gpuSurface ? cache.surfaceTexture :
      deps.currentTexture ? deps.currentTexture() : PlateViewportTextureView{};
  const bool textureMissing = beforeTexture.textureId == ImTextureID{} ||
                              beforeTexture.width <= 0 || beforeTexture.height <= 0;
  const bool sceneOwnerChanged = gpuSurface && mode != 4 && cache.surfaceResult.lock() != result;
  if (mode != 0) {
    PlateViewportRenderKey key = makePlateRenderKey(result.get(), geometry,
        cad.surfaces.size(), state, mode, renderWidth, renderHeight);
    // Authored loads/regions are ImGui overlays. They must not rebuild/rasterize an unchanged
    // CAD shell, nor re-upload solved field geometry on every input revision.
    if (gpuSurface) key.inputRevision = (mode == 3 || mode == 4) ? cache.cadRevision : 0;
    if (cache.failedRenderKey && !(*cache.failedRenderKey == key)) {
      cache.failedRenderKey.reset();
      cache.renderError.clear();
    }
    if ((!cache.lastRenderKey.has_value() || !(*cache.lastRenderKey == key) || textureMissing || sceneOwnerChanged) &&
        (!cache.failedRenderKey || !(*cache.failedRenderKey == key))) {
      try {
        if (gpuSurface) {
          if (!frameCamera) throw std::runtime_error("No camera for the GPU surface");
          const auto sceneKey = makePlateSurfaceSceneKey(result.get(), cache.cadRevision, state, mode);
          if (!cache.surfaceKey || *cache.surfaceKey != sceneKey || !cache.surfaceScene ||
              (mode != 4 && cache.surfaceResult.lock() != result)) {
            cryostudio::SurfaceScene scene;
            if (mode == 5) {
              const auto slice = extractPlateSlice(result->grid, result->solid, result->T,
                                                    state.sliceAxis, state.sliceK);
              scene = buildPlateHeightfieldScene(
                  buildSliceHeightfield(slice, kHeightfieldMaxQuads, kHeightfieldPlateauFrac),
                  cache.legendRange);
            } else {
              const auto sceneMode = mode == 4 ? PlateSurfaceMode::CadPreview
                  : mode == 3 ? PlateSurfaceMode::TemperatureWithCad
                              : PlateSurfaceMode::Temperature;
              scene = buildPlateSurfaceScene(result.get(), cad.surfaces,
                                                          sceneMode, state.cutoff3d);
            }
            cache.surfaceScene = std::make_shared<const cryostudio::SurfaceScene>(std::move(scene));
            cache.surfaceKey = sceneKey;
            cache.surfaceResult = result;
          }
          cache.surfaceTexture = deps.renderSurface(cache.surfaceScene, *frameCamera,
                                                      renderWidth, renderHeight);
        } else {
          refreshPlateViewport(result, geometry, state, deps, renderWidth, renderHeight,
                                 frameCamera ? &*frameCamera : nullptr);
        }
        cache.lastRenderKey = key;
        cache.failedRenderKey.reset();
        cache.renderError.clear();
      } catch (const std::exception& e) {
        cache.failedRenderKey = key;
        cache.renderError = std::string("Viewport render failed: ") + e.what() +
            ". Lower Render scale or resize the viewport to retry.";
      }
    }
  }
  if (!cache.renderError.empty()) {
    ImGui::TextWrapped("%s", cache.renderError.c_str());
    return;
  }
  const PlateViewportTextureView texture = gpuSurface ? cache.surfaceTexture :
      deps.currentTexture ? deps.currentTexture() : PlateViewportTextureView{};
  if (mode != 0 && texture.textureId != ImTextureID{} && texture.width > 0 && texture.height > 0) {
    const float scale = std::min(viewportSize.x / texture.width, viewportSize.y / texture.height);
    const ImVec2 size = section2d ? ImVec2(texture.width * scale, texture.height * scale)
                                  : viewportSize;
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
    // The flat section transforms its image rectangle; 3D navigation transforms the shared camera.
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
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                           ImGuiButtonFlags_MouseButtonMiddle);
    const bool inspectorVisible = state.directEdit.selected && !state.directEdit.drag && !state.ruler.enabled &&
        state.editor.tool == PlacementTool::Orbit && pickCutoff < 0 &&
        (mode == 2 || mode == 3 || mode == 4);
    const ImVec2 inspectorPosition(imagePosition.x + 12 * uiScale(), imagePosition.y + 12 * uiScale());
    const ImVec2 inspectorSize(std::max(1.0f, std::min(440 * uiScale(), size.x - 24 * uiScale())),
        std::max(1.0f, std::min(210 * uiScale(), size.y - 24 * uiScale())));
    const bool overInspector = inspectorVisible && ImGui::IsMouseHoveringRect(inspectorPosition,
        ImVec2(inspectorPosition.x + inspectorSize.x, inspectorPosition.y + inspectorSize.y));
    const bool canvasHovered = ImGui::IsItemHovered() && !overInspector;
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

    const bool armed = authoringAvailable && state.editor.tool != PlacementTool::Orbit;
    const bool rulerArmed = state.ruler.enabled && !heightfield3d && pickCutoff < 0;
    const bool leftToolHadCapture = state.directEdit.drag.has_value() || state.editor.dragStart.has_value() ||
                                      state.ruler.drag != RulerHandle::None;
    bool leftToolCapturedThisFrame = leftToolHadCapture;
    const auto navigationMouse = ImGui::GetMousePos();
    const std::array<double, 2> navigationPosition{navigationMouse.x, navigationMouse.y};
    for (int button = 0; button < 3; ++button) if (ImGui::IsMouseClicked(button))
      beginPlateCanvasDrag(state.pointerNavigation, button, canvasHovered, ImGui::GetIO().KeyShift,
          viewCanOrbit, armed || rulerArmed || leftToolHadCapture, navigationPosition);
    // Use the same CAD owner and the same stable plate datum before and after a solve. The
    // augmented result origin is deliberately never used as the authored side-face datum.
    if (authoringAvailable && geometry.bounds && pickCutoff < 0 && size.x > 0 && size.y > 0) {
      const auto& placementCamera = frameCamera;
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
        if (!sources.empty() ||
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
        auto& edit = state.directEdit;
        const bool canEdit = !armed && !rulerArmed && (deps.updateLoad || deps.updateRegion);
        if (canEdit) {
          (void)syncViewportEditSelection(edit, sources, bodies, geometry.inputRevision);
          const auto mouse = ImGui::GetMousePos();
          const auto ray = cryostudio::cursorRay(*placementCamera, renderWidth, renderHeight,
              (mouse.x - imagePosition.x) / size.x * renderWidth,
              (mouse.y - imagePosition.y) / size.y * renderHeight);
          if (canvasHovered && !ImGui::GetIO().KeyShift &&
              ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            std::optional<double> nearestSurface;
            if (!state.selectThroughSurfaces) {
              nearestSurface = 0.0;
              if (cadPreview) {
                const auto surface = pickCadSurfaces(cad.surfaces, ray.origin, ray.dir);
                if (surface.hit) nearestSurface = surface.t;
              } else if (haveResult) {
                const auto surface = cryostudio::pickVoxelFace(ray.origin, ray.dir, result->grid,
                                                                result->solid, -1);
                if (surface.cell >= 0) nearestSurface = surface.t;
              }
            }
            const auto hit = pickViewportEditQuad(cache.placementQuadCache, ray, nearestSurface,
                0.51 * (placementGrid ? placementGrid->dx : deps.voxelSize));
            if (hit && (hit->selection.region ? static_cast<bool>(deps.updateRegion)
                                              : static_cast<bool>(deps.updateLoad))) {
              if (beginViewportEditDrag(edit, *hit, sources, bodies, geometry.inputRevision)) {
                edit.drag->screenStart = {static_cast<double>(mouse.x), static_cast<double>(mouse.y)};
                leftToolCapturedThisFrame = true;
              }
            }
            else edit = {};
          }
          if (edit.drag) {
            if (ImGui::GetIO().KeyShift || ImGui::IsMouseDown(ImGuiMouseButton_Middle) ||
                ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
                placementEscapeCancels(ImGui::IsKeyPressed(ImGuiKey_Escape, false),
                  ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) ||
                      ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows),
                  ImGui::GetIO().WantTextInput)) {
              cancelViewportEditDrag(edit);
            } else {
              (void)moveViewportEditDrag(edit, ray, *geometry.bounds, bodies,
                  edit.drag->moved || viewportEditPointerMoved(edit.drag->screenStart,
                      {static_cast<double>(mouse.x), static_cast<double>(mouse.y)},
                      ImGui::GetIO().MouseDragThreshold));
              if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                  finishViewportEditDrag(edit, canvasHovered, geometry.inputRevision,
                                           *geometry.bounds, bodies))
                (void)applyViewportEditDraft(edit, cache, geometry, deps);
            }
          }
        }
        imgDl->PushClipRect(imagePosition,
            ImVec2(imagePosition.x + size.x, imagePosition.y + size.y), true);
        const bool drawDraft = edit.dirty &&
            viewportEditDraftRefusal(edit, *geometry.bounds, bodies).empty();
        for (const auto& quad : cache.placementQuadCache) {
          const bool selected = edit.selected && viewportEditMatches(*edit.selected, quad);
          auto points = quad.points;
          if (selected && drawDraft) {
            std::array<double, 3> oldMin{}, oldSize{}, nextMin{}, nextSize{};
            if (quad.region && quad.bodyIndex < bodies.size() &&
                quad.regionIndex < bodies[quad.bodyIndex].regions.size()) {
              const auto& b = bodies[quad.bodyIndex];
              const auto& original = b.regions[quad.regionIndex];
              const auto datum = sourceBodyRegionDatum(b, (*geometry.bounds)[0], geometry.bodies);
              oldMin = {(*geometry.bounds)[0][0] + b.x + original.x,
                         (*geometry.bounds)[0][1] + b.y + original.y, datum[2] - original.z - original.h};
              oldSize = {original.w, original.d, original.h};
              nextMin = {(*geometry.bounds)[0][0] + b.x + edit.region.x,
                          (*geometry.bounds)[0][1] + b.y + edit.region.y,
                          datum[2] - edit.region.z - edit.region.h};
              nextSize = {edit.region.w, edit.region.d, edit.region.h};
            } else if (!quad.region && quad.sourceIndex < sources.size()) {
              const auto& original = sources[quad.sourceIndex];
              const auto axes = loadFaceInPlaneAxes(quad.dir);
              oldMin = nextMin = points[0];
              oldSize = nextSize = {1, 1, 1};
              oldMin[axes[0]] = (*geometry.bounds)[0][axes[0]] + original.x;
              oldMin[axes[1]] = (*geometry.bounds)[0][axes[1]] + original.y;
              nextMin[axes[0]] = (*geometry.bounds)[0][axes[0]] + edit.load.x;
              nextMin[axes[1]] = (*geometry.bounds)[0][axes[1]] + edit.load.y;
              oldSize[axes[0]] = original.w; oldSize[axes[1]] = original.d;
              nextSize[axes[0]] = edit.load.w; nextSize[axes[1]] = edit.load.d;
            }
            for (auto& p : points) for (int a = 0; a < 3; ++a)
              if (oldSize[a] > 0)
                p[a] = nextMin[a] + (p[a] - oldMin[a]) / oldSize[a] * nextSize[a];
          }
          ImVec2 corners[4];
          bool visible = true;
          for (int c = 0; c < 4; ++c) {
            const auto screen = cryostudio::projectScreenPoint(
                *placementCamera, points[c], renderWidth, renderHeight);
            visible &= screen.ok;
            corners[c] = ImVec2(imagePosition.x + static_cast<float>(screen.sx / renderWidth) * size.x,
                                 imagePosition.y + static_cast<float>(screen.sy / renderHeight) * size.y);
          }
          if (!visible) continue;
          if (!quad.outlineOnly)
            imgDl->AddQuadFilled(corners[0], corners[1], corners[2], corners[3],
                selected ? IM_COL32(65, 220, 255, 85) : quad.region ? IM_COL32(240, 76, 105, 40)
                                                                 : IM_COL32(255, 181, 64, 60));
          imgDl->AddQuad(corners[0], corners[1], corners[2], corners[3],
              selected ? IM_COL32(90, 235, 255, 255) : quad.region ? IM_COL32(240, 76, 105, 160)
                                                                 : IM_COL32(255, 181, 64, 180),
              selected ? 2.5f * uiScale() : 1.0f);
        }
        imgDl->PopClipRect();
        auto& editor = state.editor;
        if (armed && !rulerArmed && !ImGui::GetIO().KeyShift &&
            !pick3dDisabledReason(pickCutoff)) {
          const ImVec2 mouse = ImGui::GetMousePos();
          const auto ray = cryostudio::cursorRay(*placementCamera, renderWidth, renderHeight,
              static_cast<double>(mouse.x - imagePosition.x) / size.x * renderWidth,
              static_cast<double>(mouse.y - imagePosition.y) / size.y * renderHeight);
          const auto hit = pickCadSurfaces(cad.surfaces, ray.origin, ray.dir);
          const auto owner = cadPickOwner(cad, hit.surface, bodies);
          if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            editor.message.clear();
            if (const char* why = placementClickRefusal(editor.tool, hit, owner)) {
              editor.message = why;
            } else {
              editor.dragStart = hit;
              leftToolCapturedThisFrame = true;
              editor.dragOwner = owner;
              editor.dragMoved = false;
              state.placementScreenStart = {static_cast<double>(mouse.x), static_cast<double>(mouse.y)};
            }
          }
          if (editor.dragStart) {
            const double deltaX = mouse.x - state.placementScreenStart[0];
            const double deltaY = mouse.y - state.placementScreenStart[1];
            editor.dragMoved = editor.dragMoved ||
                std::hypot(deltaX, deltaY) >= ImGui::GetIO().MouseDragThreshold;
          }
          // Every decision between mouse-up and the store write lives in placementCommit
          // (region_editor_model, its own ctest); this only feeds it and dispatches the result.
          if (editor.dragStart && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            const auto start = *editor.dragStart;
            editor.dragStart.reset();
            if (editor.tool == PlacementTool::Load) ensurePlacementGrid();
            PlacementCommit commit = placementCommit(editor, start, hit, owner,
                canvasHovered, bodies, sources, (*geometry.bounds)[0], geometry.bodies,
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

    const bool hovered = canvasHovered;
    const std::function<std::optional<RulerPoint>(const RulerPoint&, const RulerPoint&)> fieldPicker =
        haveResult && state.view3d && pickCutoff < 0
        ? std::function<std::optional<RulerPoint>(const RulerPoint&, const RulerPoint&)>{
            [&](const RulerPoint& origin, const RulerPoint& dir) -> std::optional<RulerPoint> {
              const auto hit = cryostudio::pickVoxelFace(origin, dir, result->grid, result->solid, -1);
              if (hit.cell < 0) return std::nullopt;
              return RulerPoint{origin[0] + hit.t * dir[0], origin[1] + hit.t * dir[1],
                                  origin[2] + hit.t * dir[2]};
            }} : std::function<std::optional<RulerPoint>(const RulerPoint&, const RulerPoint&)>{};
    const bool rulerCapturesPointer = frameCamera && !heightfield3d && pickCutoff < 0 &&
        drawPlateRuler(state.ruler, *frameCamera, imagePosition, size,
                        renderWidth, renderHeight, hovered, cad.surfaces, fieldPicker);
    std::array<PlateCanvasDragStep, 3> navigationActions{};
    const bool leftToolCaptured = leftToolCapturedThisFrame || armed || rulerCapturesPointer ||
        state.directEdit.drag.has_value() || state.editor.dragStart.has_value();
    for (int button = 0; button < 3; ++button)
      navigationActions[button] = advancePlateCanvasDrag(state.pointerNavigation, button,
          ImGui::IsMouseDown(button), ImGui::IsMouseReleased(button), leftToolCaptured,
          navigationPosition, ImGui::GetIO().MouseDragThreshold);
    const int panButton = navigationActions[2].action == PlateCanvasDrag::Pan ? 2
        : navigationActions[0].action == PlateCanvasDrag::Pan ? 0 : -1;
    const int orbitButton = navigationActions[1].action == PlateCanvasDrag::Orbit ? 1
        : navigationActions[0].action == PlateCanvasDrag::Orbit ? 0 : -1;
    // Absolute screen deltas cover motion arriving only with mouse-up. ImGui's maximum
    // drag distance may still be zero then, so its drag threshold/delta helpers cannot be used.
    const int navigationButton = panButton >= 0 ? panButton : orbitButton;
    if (navigationButton >= 0 && ImGui::IsMousePosValid(&navigationMouse)) {
      const auto& step = navigationActions[navigationButton];
      const ImVec2 delta(static_cast<float>(step.delta[0]), static_cast<float>(step.delta[1]));
      if (delta.x != 0 || delta.y != 0) {
        if (panButton >= 0) {
          if (section2d) {
            state.panPx2dX += delta.x;
            state.panPx2dY += delta.y;
          } else if (frameCamera) {
            auto& navigation = heightfield3d ? state.hfNavigation : state.navigation;
            cryostudio::panOrbitNavigation(navigation, *frameCamera,
                delta.x * renderWidth / size.x, delta.y * renderHeight / size.y);
          }
        } else if (viewCanOrbit) {
          if (heightfield3d) orbitPlateHeightfield(state, delta.x, delta.y);
          else orbitPlateViewport(state, delta.x, delta.y);
        }
      }
    }
    if (hovered && frameCamera && ImGui::GetIO().MouseWheel != 0 &&
        state.ruler.drag == RulerHandle::None && !state.directEdit.drag) {
      const auto mouse = ImGui::GetMousePos();
      const double px = (mouse.x - imagePosition.x) / size.x * renderWidth;
      const double py = (mouse.y - imagePosition.y) / size.y * renderHeight;
      const auto ray = cryostudio::cursorRay(*frameCamera, renderWidth, renderHeight, px, py);
      std::optional<std::array<double, 3>> anchor;
      if (haveResult && state.view3d) {
        const auto hit = cryostudio::pickVoxelFace(ray.origin, ray.dir, result->grid,
                                                   result->solid, state.cutoff3d);
        if (hit.cell >= 0) anchor = std::array<double, 3>{ray.origin[0] + hit.t * ray.dir[0],
                                     ray.origin[1] + hit.t * ray.dir[1],
                                     ray.origin[2] + hit.t * ray.dir[2]};
      } else if (cadPreview) {
        const auto hit = pickCadSurfaces(cad.surfaces, ray.origin, ray.dir);
        if (hit.hit) anchor = hit.point;
      }
      auto& navigation = heightfield3d ? state.hfNavigation : state.navigation;
      cryostudio::zoomOrbitNavigation(navigation, *frameCamera, renderWidth, renderHeight,
          px, py, std::pow(1.15, ImGui::GetIO().MouseWheel), anchor);
    }

    // 3D surface-voxel hover readout (D-V4-5) — the native twin of the web three.js raycast.
    // Only when NOT dragging, so the tooltip never fights the orbit. Use the exact frame camera,
    // map the cursor into the physical raster, DDA-pick the first solid voxel, and format
    // with the web tooltip. The CAD overlay (mode 3) carries no field — the pick ignores it.
    if (haveResult && state.view3d && !state.ruler.enabled && navigationButton < 0 && canvasHovered &&
        !ImGui::IsMouseDragging(ImGuiMouseButton_Left) && size.x > 0 && size.y > 0) {
      const cryo::VoxelGridInfo& g = result->grid;
      const double dx3 = g.dx;
      const cryostudio::OrbitCamera& cam3 = *frameCamera;
      const ImVec2 mouse = ImGui::GetMousePos();
      const double tx = static_cast<double>(mouse.x - imagePosition.x) / size.x * renderWidth;
      const double ty = static_cast<double>(mouse.y - imagePosition.y) / size.y * renderHeight;
      // E14/M5: pickVoxelFace is the SIBLING of pickSurfaceVoxel's DDA — `cell` is gated
      // element-for-element against pickVoxelRay in render3d_test — so one walk now serves both
      // the shipped temperature line and the new face readout.
      const cryostudio::CursorRay ray3 =
          cryostudio::cursorRay(cam3, renderWidth, renderHeight, tx, ty);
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
    // through the SAME frameCamera the raster used this frame, so the pick cannot drift
    // from the picture. All the math lives in pick3d_model (ImGui-free, its own ctest).
    if (cadPreview && !state.ruler.enabled && navigationButton < 0 && canvasHovered &&
        !ImGui::IsMouseDragging(ImGuiMouseButton_Left) && size.x > 0 && size.y > 0) {
      if (frameCamera) {
        const cryostudio::OrbitCamera& camCad = *frameCamera;
        const ImVec2 mouse = ImGui::GetMousePos();
        const double tx = static_cast<double>(mouse.x - imagePosition.x) / size.x * renderWidth;
        const double ty = static_cast<double>(mouse.y - imagePosition.y) / size.y * renderHeight;
        const cryostudio::CursorRay ray =
            cryostudio::cursorRay(camCad, renderWidth, renderHeight, tx, ty);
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
    if (section2d && canvasHovered && size.x > 0 && size.y > 0) {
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
    if (state.directEdit.selected && !state.directEdit.drag && !state.ruler.enabled &&
        state.editor.tool == PlacementTool::Orbit && pickCutoff < 0 &&
        (mode == 2 || mode == 3 || mode == 4)) {
      const auto savedCursor = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(inspectorPosition);
      ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.06f, 0.09f, 0.96f));
      ImGui::BeginChild("##viewport_selection_inspector", inspectorSize, ImGuiChildFlags_Borders);
      drawViewportEditInspector(state, cache, geometry, deps);
      ImGui::EndChild();
      ImGui::PopStyleColor();
      ImGui::SetCursorScreenPos(savedCursor);
      // Register the restored layout position; ImGui requires an item after manually moving
      // the cursor beyond the child overlay's last item.
      ImGui::Dummy(ImVec2(0, 0));
    }
  } else {
    ImGui::TextUnformatted("Run a solve to see the temperature field.");
  }
}

}  // namespace cryostudio::ui
