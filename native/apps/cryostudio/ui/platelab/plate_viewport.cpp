// ============================================================================================
// plate_viewport.cpp — native Plate Lab field presentation and thin ImGui interaction adapter.
// ============================================================================================
#include "ui/platelab/plate_viewport.hpp"

#include "plate_visualization.hpp"  // colorizeSliceData (the byte-pinned web-paint twin)
#include "plate_surface_scene.hpp"
#include "render3d.hpp"
#include "ui/platelab/cad_plan.hpp"
#include "ui/platelab/die_handle_overlay.hpp"
#include "ui/platelab/plate_camera_controls.hpp"
#include "ui/platelab/plate_frame_selection.hpp"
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
#include "cryo/plate/adaptive_plate.hpp"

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
      geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies, geometry.bounds, geometry.ihs);
}

// What the placement preview reads, from the shell's geometry and deps (borrowed for the frame).
PlacementPreviewInputs placementPreviewInputsFor(const PlateViewportGeometry& geometry,
                                                 const PlateViewportDeps& deps) {
  return makePlacementPreviewInputs(
      geometry.meshOwner, geometry.mesh, deps.voxelSize,
      geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies, geometry.bodies,
      geometry.hiddenBodies, deps.maxTotalCells, deps.maxSolidCells, deps.ihsBlock);
}

bool applyViewportEditDraft(ViewportEditState& edit, PlateViewportCache&,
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
    // Exact authored dimensions belong to the physical assignment. Preparation/solve
    // diagnoses unresolved geometry; a retained manual voxel size cannot block an edit.
    deps.updateLoad(edit.selected->index, edit.load);
  }
  edit.dirty = false;
  edit.message = "Updated.";
  return true;
}

bool drawViewportEditInspector(PlateViewportState& state, PlateViewportCache& cache,
    const PlateViewportGeometry& geometry, const PlateViewportDeps& deps) {
  auto& edit = state.directEdit;
  const auto& bodies = geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies;
  const auto& sources = geometry.sourceRects ? *geometry.sourceRects : kNoSources;
  if (!syncViewportEditSelection(edit, sources, bodies, geometry.inputRevision)) return false;
  bool applied=false;
  const bool region = edit.selected->region;
  ImGui::PushID("viewport_edit");
  ImGui::TextWrapped("Selected %s: %s", region ? "region" : "load",
               edit.identity.empty() ? "unnamed" : edit.identity.c_str());
  if (ImGui::SmallButton("Deselect")) { edit = {}; ImGui::PopID(); return false; }
  const bool liveDie = !region && edit.drag.has_value();
  const auto field = [&](const char* name, double& metres) {
    double mm = metres * 1000;
    ImGui::SetNextItemWidth(105 * uiScale());
    if (liveDie) {
      ImGui::InputDouble(name, &mm, 0, 0, "%.7g", ImGuiInputTextFlags_ReadOnly);
    } else if (ImGui::InputDouble(name, &mm, 0, 0, "%.17g")) {
      metres = mm * 0.001;
      edit.dirty = true;
      edit.message.clear();
    }
  };
  if (region) {
    ImGui::BeginDisabled(edit.drag.has_value());
    ImGui::TextWrapped("Offsets are body-local. Depth follows the downward axis.");
    field("X offset mm", edit.region.x); field("Y offset mm", edit.region.y);
    field("Z depth mm", edit.region.z);
    field("width mm", edit.region.w); field("depth span mm", edit.region.d);
    field("thickness mm", edit.region.h);
    ImGui::EndDisabled();
  } else {
    const auto axes = loadFaceInPlaneAxes(edit.selected->dir);
    if(geometry.bounds) if(const auto attachment=cryo::plate::describePlateSourceAttachment(edit.load,
        (*geometry.bounds)[0],(*geometry.bounds)[1],deps.ihsBlock))
      ImGui::TextWrapped("Authored attachment: %s, %c = %.9g mm",attachment->surfaceId.c_str(),worldAxisChar(attachment->axis),attachment->min[attachment->axis]*1000);
    ImGui::TextDisabled("Face %s; u = %c, v = %c", cryo::toString(
        static_cast<cryo::LoadFaceDir>(edit.selected->dir)), worldAxisChar(axes[0]), worldAxisChar(axes[1]));
    const std::string u=std::string(1,worldAxisChar(axes[0]))+" offset mm";
    const std::string v=std::string(1,worldAxisChar(axes[1]))+" offset mm";
    field(u.c_str(),edit.load.x);field(v.c_str(),edit.load.y);
    ImGui::TextWrapped("The authored attachment fixes the %c coordinate.",worldAxisChar(edit.selected->dir/2));
    field("width mm", edit.load.w); field("height mm", edit.load.d);
  }
  ImGui::BeginDisabled(edit.drag.has_value());
  double& watts = region ? edit.region.power : edit.load.power;
  ImGui::SetNextItemWidth(105 * uiScale());
  if (ImGui::InputDouble("Power W", &watts, 0, 0, "%.17g")) edit.dirty = true;
  ImGui::BeginDisabled(!edit.dirty);
  if (ImGui::Button("Apply")) applied=applyViewportEditDraft(edit, cache, geometry, deps);
  ImGui::EndDisabled();
  ImGui::EndDisabled();
  if (!edit.message.empty()) ImGui::TextWrapped("%s", edit.message.c_str());
  ImGui::PopID();
  return applied;
}

const char* cadToolLabel(PlacementTool tool) {
  switch (tool) {
    case PlacementTool::Orbit: return "Select";
    case PlacementTool::Load: return "Place load";
    case PlacementTool::Region: return "Place region";
    case PlacementTool::Inlet: return "Place inlet";
    case PlacementTool::Outlet: return "Place outlet";
    case PlacementTool::Measure: return "Measure";
  }
  return "Select";
}

void drawViewportContextMenu(PlateViewportState& state, const PlateViewportGeometry& geometry,
                             const PlateViewportDeps& deps) {
  if (!ImGui::BeginPopup("CAD object actions")) {
    state.contextRevision.reset();
    return;
  }
  const auto& bodies = geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies;
  const auto& sources = geometry.sourceRects ? *geometry.sourceRects : kNoSources;
  const bool current = state.contextRevision == geometry.inputRevision;
  const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& item) {
    return state.selectedBodyId && item.id == *state.selectedBodyId;
  });
  if (current && body != bodies.end()) {
    ImGui::TextUnformatted(body->id.c_str());
    if (ImGui::MenuItem("Delete body", nullptr, false, static_cast<bool>(deps.removeBody))) {
      deps.removeBody(static_cast<size_t>(body - bodies.begin()));
      state.selectedBodyId.reset();
    }
  } else if (current && viewportEditContextMatches(state.directEdit, sources, bodies,
                                                   *state.contextRevision, geometry.inputRevision)) {
    const auto selected = *state.directEdit.selected;
    const bool removable = selected.region ? static_cast<bool>(deps.removeRegion) : static_cast<bool>(deps.removeLoad);
    ImGui::TextUnformatted(selected.region ? "Heat region" : "Surface load");
    if (ImGui::MenuItem(selected.region ? "Delete region" : "Delete load", nullptr, false, removable)) {
      if (selected.region) deps.removeRegion(selected.bodyIndex, selected.index);
      else deps.removeLoad(selected.index);
      state.directEdit = {};
    }
  } else {
    ImGui::TextDisabled("Selection changed. Select the object again.");
  }
  ImGui::EndPopup();
}

void drawSourceBodyInspector(PlateViewportState& state, const PlateViewportGeometry& geometry,
                             const PlateViewportDeps& deps, std::size_t index) {
  const auto& source = (*geometry.sourceBodies)[index];
  if (state.bodyDraftRevision != geometry.inputRevision || state.contextBodyDraft.id != source.id) {
    state.contextBodyDraft = source;
    state.bodyDraftRevision = geometry.inputRevision;
  }
  auto& body = state.contextBodyDraft;
  ImGui::TextWrapped("Source body: %s", body.id.c_str());
  if (ImGui::SmallButton("Deselect")) { state.selectedBodyId.reset(); return; }
  ImGui::TextWrapped("%s", body.component ? "Imported component. Its geometry follows the CAD file." :
      "Attached below the plate. Z follows its thickness and mating plane.");
  const auto field = [](const char* name, double& metres) {
    double mm = metres * 1000;
    ImGui::SetNextItemWidth(100 * uiScale());
    if (ImGui::InputDouble(name, &mm, 0, 0, "%.17g")) metres = mm * .001;
  };
  ImGui::BeginDisabled(body.component.has_value());
  field("X offset mm", body.x); field("Y offset mm", body.y);
  field("X extent mm", body.w); field("Y extent mm", body.d); field("Thickness mm", body.h);
  ImGui::EndDisabled();
  ImGui::SetNextItemWidth(100 * uiScale());
  ImGui::InputDouble("Power W", &body.power, 0, 0, "%.17g");
  const bool valid = std::isfinite(body.x) && std::isfinite(body.y) && std::isfinite(body.w) &&
      std::isfinite(body.d) && std::isfinite(body.h) && std::isfinite(body.power) &&
      body.x >= 0 && body.y >= 0 && body.w > 0 && body.d > 0 && body.h > 0 && body.power >= 0;
  const bool changed = body.x != source.x || body.y != source.y || body.w != source.w ||
      body.h != source.h || body.d != source.d || body.power != source.power;
  ImGui::BeginDisabled(!valid || !changed || !deps.updateBody);
  if (ImGui::Button("Apply body edit")) deps.updateBody(index, body);
  ImGui::EndDisabled();
}

void drawPreparedMeshGeometry(const PlateViewportGeometry& geometry,PlateViewportState& state,PlateViewportCache& cache) {
  if(!geometry.preparedGeometry){cache.preparedSectionField.reset();cache.preparedSectionRects.clear();return;}
  ImGui::Checkbox("Inspect prepared mesh geometry",&state.showPreparedMesh);
  if(!state.showPreparedMesh)return;
  const bool current=geometry.preparationRevision==geometry.inputRevision;
  ImGui::TextWrapped(current?"Prepared geometry only; no solved temperature or thermal-resolution claim.":
      "Earlier-input prepared geometry; prepare again after edits. No solved temperature.");
  const auto& field=*geometry.preparedGeometry;
  const auto bounds=plateAdaptiveDisplayBounds(field);
  for(const auto axis:{SliceAxis::X,SliceAxis::Y,SliceAxis::Z}) {
    if(axis!=SliceAxis::X)ImGui::SameLine();
    if(ImGui::RadioButton(axis==SliceAxis::X?"Mesh X":axis==SliceAxis::Y?"Mesh Y":"Mesh Z",state.sliceAxis==axis))state.sliceAxis=axis;
  }
  const size_t normal=state.sliceAxis==SliceAxis::X?0:state.sliceAxis==SliceAxis::Y?1:2;
  const size_t col=normal==0?1:0,row=normal==2?1:2;
  double plane=platePhysicalSlicePosition(state,bounds),mm=plane*1000;
  ImGui::SetNextItemWidth(130*uiScale());
  if(ImGui::InputDouble("Prepared plane mm",&mm,0,0,"%.9g")) {
    state.physicalSlicePosition[normal]=mm*.001;plane=platePhysicalSlicePosition(state,bounds);
  }
  if(cache.preparedSectionField!=geometry.preparedGeometry || cache.preparedSectionAxis!=state.sliceAxis || cache.preparedSectionPlane!=plane) {
    cache.preparedSectionRects=preparedMeshSection(field,state.sliceAxis,plane);
    cache.preparedSectionField=geometry.preparedGeometry;cache.preparedSectionAxis=state.sliceAxis;cache.preparedSectionPlane=plane;
  }
  const double width=bounds[1][col]-bounds[0][col],height=bounds[1][row]-bounds[0][row];
  if(!(width>0 && height>0))return;
  const float fit=static_cast<float>(std::min(ImGui::GetContentRegionAvail().x/width,230*uiScale()/height));
  const ImVec2 origin=ImGui::GetCursorScreenPos(),size(static_cast<float>(width)*fit,static_cast<float>(height)*fit);
  auto* draw=ImGui::GetWindowDrawList();draw->AddRectFilled(origin,{origin.x+size.x,origin.y+size.y},IM_COL32(22,26,32,255));
  draw->PushClipRect(origin,{origin.x+size.x,origin.y+size.y},true);
  const auto point=[&](double x,double y){return ImVec2(origin.x+static_cast<float>((x-bounds[0][col])/width)*size.x,
      origin.y+static_cast<float>((bounds[1][row]-y)/height)*size.y);};
  for(const auto& rectangle:cache.preparedSectionRects) {
    const auto a=point(rectangle[0],rectangle[3]),b=point(rectangle[2],rectangle[1]);
    draw->AddRectFilled(a,b,IM_COL32(63,72,82,255));draw->AddRect(a,b,IM_COL32(165,185,200,255));
  }
  if(state.diagnosticLocation) {
    const auto& location=*state.diagnosticLocation;const auto p=point(location[col],location[row]);
    draw->AddLine({p.x-8,p.y},{p.x+8,p.y},IM_COL32(255,200,55,255),2);
    draw->AddLine({p.x,p.y-8},{p.x,p.y+8},IM_COL32(255,200,55,255),2);
  }
  draw->PopClipRect();ImGui::Dummy(size);
  ImGui::Text("%zu leaf intersections; geometric cell outlines (not display pixels)",cache.preparedSectionRects.size());
  if(state.diagnosticLocation)ImGui::Text("Diagnostic world location: %.6g, %.6g, %.6g mm",
      (*state.diagnosticLocation)[0]*1000,(*state.diagnosticLocation)[1]*1000,(*state.diagnosticLocation)[2]*1000);
}

const char* comparisonValidity(cryo::app::PlateFieldValidity validity) {
  switch(validity) {
    case cryo::app::PlateFieldValidity::Valid:return "valid";
    case cryo::app::PlateFieldValidity::Outside:return "outside";
    case cryo::app::PlateFieldValidity::Void:return "void";
    case cryo::app::PlateFieldValidity::Excluded:return "excluded";
    case cryo::app::PlateFieldValidity::Unavailable:return "unavailable";
  }
  return "unavailable";
}
void drawComparisonRunLabel(const char* label,const std::optional<PlateCompletedFieldCapture>& capture,
                            const PlateViewportDeps& deps) {
  ImGui::TextUnformatted(label);
  if(!capture){ImGui::TextDisabled("No completed run kept.");return;}
  const auto& id=capture->identity;
  // E18 2E.4 (spec 2E): the kept field's status by the history rows' fingerprint rule, not its
  // per-process input revision. A loop station or a transient frame has no current-state hash
  // (run_fingerprint.hpp), so it prints the method only.
  const bool hashed=deps.retainedResultFacts && !id.station && capture->result &&
      !(capture->result->adaptive && capture->result->adaptive->transientFrame);
  const std::string status=hashed?retainedResultStatusText(deps.retainedResultFacts(capture->result)):std::string();
  if(status.empty())ImGui::TextUnformatted(id.method==cryo::app::PlateFieldMethod::Adaptive?"Adaptive":"Uniform");
  else ImGui::Text("%s; %s",id.method==cryo::app::PlateFieldMethod::Adaptive?"Adaptive":"Uniform",status.c_str());
  if(id.station)ImGui::Text("Station: %s",id.station->c_str());
  if(id.frame)ImGui::Text("Frame: %llu",static_cast<unsigned long long>(*id.frame));
  const auto& result=*capture->result;
  if(result.adaptive) {
    const auto& field=*result.adaptive;
    const char* resolution="not checked";
    switch(field.resolution) {
      case cryo::AdaptiveResolutionState::NotChecked:break;
      case cryo::AdaptiveResolutionState::TargetMet:resolution="target met";break;
      case cryo::AdaptiveResolutionState::BudgetExhausted:resolution="budget exhausted";break;
      case cryo::AdaptiveResolutionState::Unresolved:resolution="unresolved";break;
      case cryo::AdaptiveResolutionState::Cancelled:resolution="cancelled";break;
    }
    ImGui::Text("%zu leaves; %.5g .. %.5g mm",field.cells.size(),field.minCellSize*1000,field.maxCellSize*1000);
    ImGui::Text("Resolution: %s",resolution);
  } else {
    ImGui::Text("%d x %d x %d; %.5g mm cells",result.grid.nx,result.grid.ny,result.grid.nz,result.grid.dx*1000);
    ImGui::TextWrapped("Resolution: manual; not independently assessed");
  }
}
void drawPlateRunComparison(const std::shared_ptr<const cryo::PlateSimResult>& displayed,
    const PlateViewportGeometry& geometry,PlateViewportState& viewport,PlateViewportCache& cache,
    const PlateViewportDeps& deps) {
  if(!ImGui::CollapsingHeader("Compare completed runs"))return;
  auto& state=viewport.comparison;
  bool available=false;
  if(displayed && displayed->ok) {
    cryo::app::PlateFieldIdentity identity;
    identity.method=displayed->adaptive?cryo::app::PlateFieldMethod::Adaptive:cryo::app::PlateFieldMethod::Uniform;
    identity.physicalRevision=geometry.resultInputRevision?std::to_string(*geometry.resultInputRevision):"unknown";
    identity.topology=displayed->adaptive?displayed->adaptive->meshFingerprint:"uniform-grid";
    identity.field="temperature";identity.run="completed:"+std::to_string(reinterpret_cast<uintptr_t>(displayed.get()));
    identity.station=geometry.station;identity.frame=geometry.frame;
    if(displayed->adaptive && displayed->adaptive->transientFrame) {
      identity.run=displayed->adaptive->transientFrame->runFingerprint;
      if(displayed->adaptive->transientFrame->stepIndex>=0)
        identity.frame=static_cast<uint64_t>(displayed->adaptive->transientFrame->stepIndex);
    }
    available=observePlateComparisonRun(state,displayed,std::move(identity),geometry.resultInputRevision);
  }
  ImGui::BeginDisabled(!available);
  if(ImGui::Button("Keep for comparison"))(void)keepPlateComparisonReference(state);
  ImGui::EndDisabled();
  ImGui::TextWrapped("Both runs use the same world probe, section plane and color scale. Samples are display pixels; differences do not establish accuracy.");
  if(!state.bounds || !state.current)return;
  ImGui::PushID("completed-comparison");
  for(size_t axis=0;axis<3;++axis) {
    double millimetres=state.probe[axis]*1000;
    const char* label=axis==0?"Probe X mm":axis==1?"Probe Y mm":"Probe Z mm";
    ImGui::SetNextItemWidth(105*uiScale());
    if(ImGui::InputDouble(label,&millimetres,0,0,"%.9g"))state.probe[axis]=millimetres*.001;

  }
  for(const auto axis:{SliceAxis::X,SliceAxis::Y,SliceAxis::Z}) {
    if(axis!=SliceAxis::X)ImGui::SameLine();
    if(ImGui::RadioButton(axis==SliceAxis::X?"Plane X":axis==SliceAxis::Y?"Plane Y":"Plane Z",state.axis==axis))state.axis=axis;
  }
  double plane=state.plane*1000;ImGui::SetNextItemWidth(130*uiScale());
  if(ImGui::InputDouble("World plane mm",&plane,0,0,"%.9g"))state.plane=plane*.001;
  bool negative=state.side==cryo::app::PlateProbeSide::Negative;
  if(ImGui::Checkbox("Negative contact side",&negative))state.side=negative?cryo::app::PlateProbeSide::Negative:cryo::app::PlateProbeSide::Positive;
  double low=cryo::app::toC(state.colorDomainK[0]),high=cryo::app::toC(state.colorDomainK[1]);
  ImGui::SetNextItemWidth(105*uiScale());if(ImGui::InputDouble("Shared min C",&low,0,0,"%.9g"))state.colorDomainK[0]=cryo::app::fromC(low);
  ImGui::SetNextItemWidth(105*uiScale());if(ImGui::InputDouble("Shared max C",&high,0,0,"%.9g"))state.colorDomainK[1]=cryo::app::fromC(high);
  ImGui::SliderInt("Display samples",&state.displaySamples,16,96);
  const PlateComparisonRasterKey key{state.current->result.get(),state.reference?state.reference->result.get():nullptr,
      state.bounds,state.axis,state.plane,state.side,state.displaySamples};
  if(!cache.comparisonKey || *cache.comparisonKey!=key) {
    cache.comparisonSamples=samplePlateRunComparison(state,state.displaySamples,state.displaySamples);
    cache.comparisonKey=key;
  }
  cryo::app::PlatePhysicalProbe probe;probe.position=state.probe;probe.side.fill(state.side);
  const auto current=state.current->view->probe(probe);
  const auto reference=state.reference?state.reference->view->probe(probe):cryo::app::PlateFieldSample{};
  if(current.temperature && reference.temperature)ImGui::Text("Probe difference (displayed - kept): %.9g K",*current.temperature-*reference.temperature);
  const bool validScale=std::isfinite(state.colorDomainK[0])&&std::isfinite(state.colorDomainK[1])&&state.colorDomainK[1]>=state.colorDomainK[0];
  if(!validScale)ImGui::TextWrapped("Shared color limits must be finite and ordered.");
  if(ImGui::BeginTable("physical-comparison",2,ImGuiTableFlags_SizingStretchSame)) {
    const auto panel=[&](const char* label,const auto& capture,const auto& sample,const auto& section) {
      ImGui::TableNextColumn();drawComparisonRunLabel(label,capture,deps);
      if(sample.temperature)ImGui::Text("Probe: %s",cryo::app::fmtT(*sample.temperature,5).c_str());
      else ImGui::Text("Probe: %s",comparisonValidity(sample.validity));
      if(!section || section->raster.status!=cryo::app::PlateRasterStatus::Complete)return;
      const size_t col=state.axis==SliceAxis::X?1:0,row=state.axis==SliceAxis::Z?1:2;
      const double width=(*state.bounds)[1][col]-(*state.bounds)[0][col],height=(*state.bounds)[1][row]-(*state.bounds)[0][row];
      const float fit=static_cast<float>(std::min(ImGui::GetContentRegionAvail().x/width,170*uiScale()/height));
      const ImVec2 size(static_cast<float>(width)*fit,static_cast<float>(height)*fit),origin=ImGui::GetCursorScreenPos();
      auto* draw=ImGui::GetWindowDrawList();
      const auto cols=section->raster.section.width,rows=section->raster.section.height;
      for(size_t y=0;y<rows;++y)for(size_t x=0;x<cols;++x) {
        const auto& value=section->raster.samples[y*cols+x];ImU32 color=IM_COL32(30,34,42,255);
        if(validScale && value.validity==cryo::app::PlateFieldValidity::Valid && value.temperature) {
          const double span=state.colorDomainK[1]-state.colorDomainK[0];
          const auto rgb=cryo::plate::viz::tempColor(span>0?std::clamp((*value.temperature-state.colorDomainK[0])/span,0.0,1.0):.5);
          color=IM_COL32(static_cast<int>(rgb[0]*255+.5),static_cast<int>(rgb[1]*255+.5),static_cast<int>(rgb[2]*255+.5),255);
        }
        const float x0=origin.x+size.x*static_cast<float>(x)/cols,y0=origin.y+size.y*static_cast<float>(rows-y-1)/rows;
        draw->AddRectFilled({x0,y0},{origin.x+size.x*static_cast<float>(x+1)/cols,origin.y+size.y*static_cast<float>(rows-y)/rows},color);
      }
      ImGui::Dummy(size);
    };
    panel("Displayed completed run",state.current,current,cache.comparisonSamples.currentSection);
    panel("Kept reference",state.reference,reference,cache.comparisonSamples.referenceSection);
    ImGui::EndTable();
  }
  ImGui::TextDisabled("World section bounds and shared scale stay fixed when a new mesh arrives.");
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
    double h = geometry.ihs && std::isfinite(geometry.ihs->thicknessMm)?std::max(0.0,geometry.ihs->thicknessMm*.001):0.0;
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
                          const PlateViewportGeometry& authoredGeometry, const PlateViewportState& state,
                          const PlateViewportDeps& deps, int renderWidth, int renderHeight,
                          const cryostudio::OrbitCamera* camera) {
  const auto geometry=plateViewportThermalGeometry(authoredGeometry);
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
  if(deps.adaptiveAuthoring)return;
  refreshRegionCellCounts(cache.placement, placementPreviewInputsFor(geometry, deps),
                          geometry.inputRevision);
}

namespace {
bool currentSelectionMatchesResult(const PlateViewportDeps& deps, const PlateViewportGeometry& geometry,
    const std::shared_ptr<const cryo::PlateSimResult>& result) {
  if (geometry.station || geometry.frame) return false;
  if (deps.retainedResultFacts) {
    const auto status = retainedResultStatus(deps.retainedResultFacts(result));
    if (status) return *status == cryo::app::RunStatus::Current;
  }
  return geometry.resultInputRevision == geometry.inputRevision;
}

bool drawViewportCameraControls(PlateViewportState& state, const PlateViewportGeometry& geometry,
    PlateViewportCache& cache,
    const OrbitCamera& camera, int width, int height, ImVec2 pos, ImVec2 size,
    bool canUseAuthoredSelection, bool heightfield = false) {
  const auto* quads = cache.placement.quadRevision == geometry.inputRevision
      ? &cache.placementQuadCache : nullptr;
  const auto bounds = canUseAuthoredSelection
      ? plateFrameSelectionBounds(state, geometry, cache.frameSelection, quads) : std::nullopt;
  const auto actions = drawPlateCameraControls(state, camera, width, height, pos, size,
                                              bounds.has_value(), heightfield);
  if (actions.togglePan) {
    endRulerDrag(state.ruler, true);
    cancelViewportEditDrag(state.directEdit);
    selectPlacementTool(state.editor, PlacementTool::Orbit);
    state.panTool = !state.panTool;
  }
  if (actions.frameSelection && bounds)
    frameOrbitSelection(state.navigation, camera, width, height, *bounds);
  return actions.ownsMouse;
}

PlateCanvasDragStep advanceViewportNavigation(PlateViewportState& state,
    const std::array<double, 2>& position, bool leftToolCaptured) {
  std::array<PlateCanvasDragStep, 3> steps{};
  for (int button = 0; button < 3; ++button)
    steps[button] = advancePlateCanvasDrag(state.pointerNavigation, button,
        ImGui::IsMouseDown(button), ImGui::IsMouseReleased(button), leftToolCaptured,
        position, ImGui::GetIO().MouseDragThreshold);
  if (steps[2].action == PlateCanvasDrag::Pan) return steps[2];
  if (steps[0].action == PlateCanvasDrag::Pan) return steps[0];
  if (steps[1].action == PlateCanvasDrag::Orbit) return steps[1];
  return steps[0];
}

void drawAdaptivePlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
    const PlateViewportGeometry& geometry, PlateViewportState& state, PlateViewportCache& cache,
    const PlateViewportDeps& deps) {
  const auto& f=*result->adaptive;
  const auto bounds=plateAdaptiveDisplayBounds(f);
  if(cache.adaptiveResult.lock()!=result || !cache.adaptiveField ||
     cache.adaptiveField->identity().frame!=geometry.frame ||
     cache.adaptiveField->identity().station!=geometry.station) {
    cryo::app::PlateFieldIdentity identity;
    identity.method=cryo::app::PlateFieldMethod::Adaptive;
    identity.physicalRevision=f.physicalFingerprint.empty()?std::to_string(geometry.inputRevision):f.physicalFingerprint;
    identity.topology=f.meshFingerprint;identity.field="temperature";
    identity.run=geometry.runSequence?std::to_string(*geometry.runSequence):
        "published:"+std::to_string(reinterpret_cast<uintptr_t>(result.get()));
    identity.station=geometry.station;identity.frame=geometry.frame;
    const auto built=cryo::app::makeAdaptivePlateFieldView(result,std::move(identity));
    if(!built.view) { ImGui::TextWrapped("Adaptive field cannot be displayed: invalid stored field or topology.");return; }
    cache.adaptiveResult=result;cache.adaptiveField=built.view;cache.adaptiveSlice.reset();
    cache.lastRenderKey.reset();cache.surfaceKey.reset();cache.legendRange.reset();
    double lo=std::numeric_limits<double>::infinity(),hi=-lo;
    for(const auto& c:f.cells) if(!c.excluded && std::isfinite(c.temperature)) {
      lo=std::min(lo,c.temperature);hi=std::max(hi,c.temperature);
    }
    if(hi>=lo) cache.legendRange=std::array<double,2>{lo,hi};
  }
  ImGui::Text("Adaptive: %zu solved leaves, %llu unknowns",f.cells.size(),
              static_cast<unsigned long long>(f.dofs));
  ImGui::TextDisabled("Sections sample the solved field in world coordinates; display pixels add no solved accuracy.");
  ImGui::Checkbox("3D surface view",&state.view3d);
  if(state.view3d) {
    if(!cache.cad.surfaces.empty()) { ImGui::SameLine();ImGui::Checkbox("CAD surface",&state.showCad); }
  } else {
    if(ImGui::RadioButton("X · side",state.sliceAxis==SliceAxis::X)) state.sliceAxis=SliceAxis::X;
    ImGui::SameLine();if(ImGui::RadioButton("Y · front",state.sliceAxis==SliceAxis::Y)) state.sliceAxis=SliceAxis::Y;
    ImGui::SameLine();if(ImGui::RadioButton("Z · plan",state.sliceAxis==SliceAxis::Z)) state.sliceAxis=SliceAxis::Z;
    const size_t axis=state.sliceAxis==SliceAxis::X?0:state.sliceAxis==SliceAxis::Y?1:2;
    double posMm=platePhysicalSlicePosition(state,bounds)*1000;
    const double loMm=bounds[0][axis]*1000,hiMm=bounds[1][axis]*1000;
    if(ImGui::SliderScalar("Section position (mm)",ImGuiDataType_Double,&posMm,&loMm,&hiMm,"%.6f"))
      state.physicalSlicePosition[axis]=posMm/1000;
    if(ImGui::RadioButton("Positive contact side",state.physicalProbeSide==cryo::app::PlateProbeSide::Positive))
      state.physicalProbeSide=cryo::app::PlateProbeSide::Positive;
    ImGui::SameLine();
    if(ImGui::RadioButton("Negative contact side",state.physicalProbeSide==cryo::app::PlateProbeSide::Negative))
      state.physicalProbeSide=cryo::app::PlateProbeSide::Negative;
    ImGui::SliderInt("Display samples (long side)",&state.physicalSectionPixels,32,512);
    ImGui::Checkbox("Interpolate display pixels",&state.showSmooth);
  }
  const auto avail=ImGui::GetContentRegionAvail();
  if(avail.x<=0||avail.y<=0) return;
  const auto fb=ImGui::GetIO().DisplayFramebufferScale;
  const auto dimensions=plateViewportRenderSize(avail.x,avail.y,fb.x,fb.y,state.renderScale);
  const int mode=state.view3d?(state.showCad?3:2):1;
  const auto key=makePlateRenderKey(result.get(),geometry,cache.cad.surfaces.size(),state,mode,
                                    dimensions[0],dimensions[1]);
  std::array<double,3> center{};
  for(size_t a=0;a<3;++a) center[a]=bounds[0][a]+(bounds[1][a]-bounds[0][a])*0.5;
  const auto camera=cryostudio::makeOrbitCamera(center,
      std::max({bounds[1][0]-bounds[0][0],bounds[1][1]-bounds[0][1],bounds[1][2]-bounds[0][2]}),
      dimensions[0],dimensions[1],state.camAz,state.camEl,state.navigation);
  auto texture=state.view3d?cache.surfaceTexture:
      deps.currentTexture?deps.currentTexture():PlateViewportTextureView{};
  if(!cache.lastRenderKey || *cache.lastRenderKey!=key || texture.textureId==ImTextureID{}) {
    try {
      if(state.view3d) {
        if(!deps.renderSurface) { ImGui::TextWrapped("Adaptive surface renderer unavailable. Use a physical section.");return; }
        const auto sceneKey=makePlateSurfaceSceneKey(result.get(),cache.cadRevision,state,mode);
        if(!cache.surfaceKey || *cache.surfaceKey!=sceneKey || !cache.surfaceScene ||
           cache.surfaceResult.lock()!=result) {
          cache.surfaceScene=std::make_shared<const cryostudio::SurfaceScene>(buildPlateSurfaceScene(
              result.get(),cache.cad.surfaces,state.showCad?PlateSurfaceMode::TemperatureWithCad:
                                                         PlateSurfaceMode::Temperature));
          cache.surfaceKey=sceneKey;cache.surfaceResult=result;
        }
        cache.surfaceTexture=deps.renderSurface(cache.surfaceScene,camera,dimensions[0],dimensions[1]);
        texture=cache.surfaceTexture;
      } else {
        const size_t ca=state.sliceAxis==SliceAxis::X?1:0;
        const size_t ra=state.sliceAxis==SliceAxis::Z?1:2;
        const double w=bounds[1][ca]-bounds[0][ca],h=bounds[1][ra]-bounds[0][ra];
        const int side=std::clamp(state.physicalSectionPixels,32,512);
        const int cols=std::max(1,static_cast<int>(std::round(side*w/std::max(w,h))));
        const int rows=std::max(1,static_cast<int>(std::round(side*h/std::max(w,h))));
        cache.adaptiveSlice=extractPlatePhysicalSlice(*cache.adaptiveField,bounds,state.sliceAxis,
            platePhysicalSlicePosition(state,bounds),cols,rows,state.physicalProbeSide);
        if(cache.adaptiveSlice->raster.status!=cryo::app::PlateRasterStatus::Complete) {
          ImGui::TextWrapped("Physical section could not be sampled within the display budget.");return;
        }
        const auto& slice=cache.adaptiveSlice->slice;
        if(deps.upload) deps.upload(slice.cols,slice.rows,colorizeSliceData(slice,cache.legendRange));
        texture=deps.currentTexture?deps.currentTexture():PlateViewportTextureView{};
      }
      cache.lastRenderKey=key;cache.renderError.clear();
    } catch(const std::exception& e) { cache.renderError=std::string("Adaptive display failed: ")+e.what(); }
  }
  if(!cache.renderError.empty()) { ImGui::TextWrapped("%s",cache.renderError.c_str());return; }
  if(texture.textureId==ImTextureID{} || texture.width<=0 || texture.height<=0) return;
  const float scale=std::min(avail.x/texture.width,avail.y/texture.height);
  ImVec2 size(texture.width*scale,texture.height*scale);
  if(!state.view3d) {
    const size_t ca=state.sliceAxis==SliceAxis::X?1:0,ra=state.sliceAxis==SliceAxis::Z?1:2;
    const double w=bounds[1][ca]-bounds[0][ca],h=bounds[1][ra]-bounds[0][ra];
    const double fit=std::min(avail.x/w,avail.y/h);
    size=ImVec2(static_cast<float>(w*fit),static_cast<float>(h*fit));
  }
  const ImVec2 pos=ImGui::GetCursorScreenPos();
  auto* draw=ImGui::GetWindowDrawList();
  drawImageWithSampler(draw,state.view3d||!state.showSmooth?ViewportSampler::Nearest:ViewportSampler::Linear,
      texture.setSamplerNearest,[&]{draw->AddImage(texture.textureId,pos,ImVec2(pos.x+size.x,pos.y+size.y));});
  if(cache.legendRange) drawPlateLegend(pos,size,*cache.legendRange);
  const bool controlsOwnMouse = state.view3d && drawViewportCameraControls(state, geometry, cache, camera,
      dimensions[0], dimensions[1], pos, size, currentSelectionMatchesResult(deps, geometry, result));
  ImGui::InvisibleButton("##adaptive_field",size,ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonMiddle|ImGuiButtonFlags_MouseButtonRight);
  const bool canvasHovered = ImGui::IsItemHovered() && !controlsOwnMouse;
  const auto mouse = ImGui::GetMousePos();
  PlateCanvasDragStep step;
  if (state.view3d) {
    const std::array<double,2> position{mouse.x, mouse.y};
    for (int button = 0; button < 3; ++button) if (ImGui::IsMouseClicked(button))
      beginPlateCanvasDrag(state.pointerNavigation, button, canvasHovered, ImGui::GetIO().KeyShift,
                           true, false, position, state.panTool);
    step = advanceViewportNavigation(state, position, false);
    if (step.action == PlateCanvasDrag::Pan)
      panOrbitNavigation(state.navigation, camera,
          step.delta[0] * dimensions[0] / size.x, step.delta[1] * dimensions[1] / size.y);
    else if (step.action == PlateCanvasDrag::Orbit)
      orbitPlateViewport(state, step.delta[0], step.delta[1]);
  }
  if(canvasHovered && step.action == PlateCanvasDrag::None) {
    if(state.view3d) {
      const double wheel=ImGui::GetIO().MouseWheel;
      if(wheel!=0) cryostudio::zoomOrbitNavigation(state.navigation,camera,dimensions[0],dimensions[1],
          (mouse.x-pos.x)*dimensions[0]/size.x,(mouse.y-pos.y)*dimensions[1]/size.y,std::pow(1.12,wheel));
      const auto ray=cryostudio::cursorRay(camera,dimensions[0],dimensions[1],
          (mouse.x-pos.x)*dimensions[0]/size.x,(mouse.y-pos.y)*dimensions[1]/size.y);
      const cryo::AdaptivePlatePatch* hit=nullptr;
      std::array<double,3> point{};
      double closest=std::numeric_limits<double>::infinity();
      for(const auto& patch:f.patches) {
        if(patch.b>=0 || patch.a>=f.cells.size() || f.cells[patch.a].excluded || patch.axis>2 ||
           ray.dir[patch.axis]==0) continue;
        const double distance=(patch.min[patch.axis]-ray.origin[patch.axis])/ray.dir[patch.axis];
        if(!(distance>=0) || distance>=closest) continue;
        std::array<double,3> candidate{};bool inside=true;
        for(size_t a=0;a<3;++a) {
          candidate[a]=a==patch.axis?patch.min[a]:ray.origin[a]+distance*ray.dir[a];
          if(a!=patch.axis && (candidate[a]<patch.min[a] || candidate[a]>patch.max[a])) inside=false;
        }
        if(inside) {closest=distance;hit=&patch;point=candidate;}
      }
      if(hit) {
        ImGui::BeginTooltip();ImGui::Text("x %.6f, y %.6f, z %.6f mm",point[0]*1000,point[1]*1000,point[2]*1000);
        ImGui::Text("Surface trace: %s",cryo::app::fmtT(hit->traceA,3).c_str());
        ImGui::Text("Patch outward heat rate: %.6g W",hit->heatRateA);
        const double physicalArea=hit->exchangeArea.value_or(hit->area);
        if(physicalArea>0) ImGui::Text("Patch outward heat flux: %.6g W/m2",hit->heatRateA/physicalArea);
        else ImGui::TextUnformatted("No modeled exchange; heat flux unavailable");
        ImGui::Text("Exchange area: %.6g m2%s",physicalArea,hit->exchangeArea ? " (physical coolant surface)" : "");
        const auto& cell=f.cells[hit->a];
        if(cell.heatFlux) ImGui::Text("Leaf reconstructed heat flux: (%.6g, %.6g, %.6g) W/m2",
            (*cell.heatFlux)[0],(*cell.heatFlux)[1],(*cell.heatFlux)[2]);
        ImGui::EndTooltip();
      }
    } else if(cache.adaptiveSlice) {
      const auto& slice=cache.adaptiveSlice->slice;
      const auto hover=plateSliceHover((mouse.x-pos.x)/size.x,(mouse.y-pos.y)/size.y,slice.cols,slice.rows);
      if(hover.inside) {
        const auto& section=cache.adaptiveSlice->raster.section;
        cryo::app::PlatePhysicalProbe request;request.side=section.side;
        for(size_t a=0;a<3;++a) request.position[a]=section.origin[a]+
            (mouse.x-pos.x)/size.x*section.spanU[a]+(1-(mouse.y-pos.y)/size.y)*section.spanV[a];
        const auto sample=cache.adaptiveField->probe(request);
        if(sample.temperature) {
          ImGui::BeginTooltip();ImGui::Text("x %.6f, y %.6f, z %.6f mm",request.position[0]*1000,
              request.position[1]*1000,request.position[2]*1000);
          ImGui::Text("%s",cryo::app::fmtT(*sample.temperature,3).c_str());
          if(sample.heatFlux) ImGui::Text("Leaf reconstructed heat flux: (%.6g, %.6g, %.6g) W/m2",
              (*sample.heatFlux)[0],(*sample.heatFlux)[1],(*sample.heatFlux)[2]);
          ImGui::EndTooltip();
        }
      }
    }
  }
}
} // namespace

void selectPlateViewportTool(PlateViewportState& state, PlacementTool tool) {
  state.panTool = false;
  endRulerDrag(state.ruler, true);
  cancelViewportEditDrag(state.directEdit);
  selectPlacementTool(state.editor, tool);
  state.selectedPort.reset();
}

void selectPlateCadObject(PlateViewportState& state, const PlateViewportGeometry& geometry,
    std::optional<ViewportEditSelection> selection, std::optional<std::string> sourceBodyId) {
  selectPlateViewportTool(state, PlacementTool::Orbit);
  state.directEdit = {};
  state.selectedBodyId.reset();
  state.bodyDraftRevision.reset();
  const auto& bodies = geometry.sourceBodies ? *geometry.sourceBodies : kNoSourceBodies;
  const auto& sources = geometry.sourceRects ? *geometry.sourceRects : kNoSources;
  if (selection && selectViewportEditObject(state.directEdit, *selection, sources, bodies,
                                             geometry.inputRevision)) {
    state.adaptiveAuthoring = true;
  } else if (sourceBodyId && std::any_of(bodies.begin(), bodies.end(), [&](const auto& body) {
               return body.id == *sourceBodyId;
             })) {
    state.selectedBodyId = std::move(sourceBodyId);
    state.adaptiveAuthoring = true;
  }
}

void selectPlateCadPort(PlateViewportState& state, const PlateViewportGeometry& geometry, PortEnd end) {
  selectPlateCadObject(state, geometry, std::nullopt);
  state.selectedPort = end;
  state.adaptiveAuthoring = true;
}

bool drawPlateCadInspector(const PlateViewportGeometry& geometry, PlateViewportState& state,
                           PlateViewportCache& cache, const PlateViewportDeps& deps) {
  if (geometry.station && !state.adaptiveAuthoring) return false;
  auto& editor = state.editor;
  if (editor.tool == PlacementTool::Measure) {
    ImGui::TextUnformatted("Measure");
    if (state.ruler.points == 2) ImGui::Text("Distance: %.9g mm", rulerLength(state.ruler) * 1000);
    ImGui::TextWrapped("%s", state.ruler.points == 2 ? "Drag an endpoint to revise the measurement." :
        state.ruler.points == 1 ? "Pick the second point." : "Pick a point on the surface.");
    ImGui::BeginDisabled(state.ruler.points == 0);
    if (ImGui::Button("Clear ruler")) clearRuler(state.ruler);
    ImGui::EndDisabled();
    return true;
  }
  if (editor.tool != PlacementTool::Orbit) {
    ImGui::TextUnformatted(cadToolLabel(editor.tool));
    if (!portEndForTool(editor.tool)) {
      ImGui::SetNextItemWidth(100 * uiScale());
      ImGui::InputDouble("Power W", &editor.power, 0, 0, "%.17g");
    }
    const auto sizeField = [](const char* label, double& value) {
      ImGui::SetNextItemWidth(100 * uiScale());
      ImGui::InputDouble(label, &value, 0, 0, "%.17g");
    };
    sizeField("Width mm", editor.widthMm); sizeField("Height mm", editor.heightMm);
    if (editor.tool == PlacementTool::Region) sizeField("Thickness mm", editor.thicknessMm);
    clampPlacementFields(editor);
    ImGui::TextWrapped("%s", placementToolHint(editor.tool));
    if (!editor.message.empty()) ImGui::TextWrapped("%s", editor.message.c_str());
    const auto note = placementPreviewNote(cache.placement.grid.get());
    if (!note.empty()) ImGui::TextWrapped("%s", note.c_str());
    return true;
  }
  if (state.directEdit.selected) {
    drawViewportEditInspector(state, cache, geometry, deps);
    return state.directEdit.selected.has_value();
  }
  if (state.selectedBodyId && geometry.sourceBodies) {
    const auto& bodies = *geometry.sourceBodies;
    const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& item) {
      return item.id == *state.selectedBodyId;
    });
    if (body != bodies.end()) {
      drawSourceBodyInspector(state, geometry, deps, static_cast<size_t>(body - bodies.begin()));
      return true;
    }
    state.selectedBodyId.reset();
  }
  return false;
}

void drawPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& retainedResult,
                       const PlateViewportGeometry& authoredGeometry, PlateViewportState& state,
                       PlateViewportCache& cache, const PlateViewportDeps& deps, double materialK) {
  drawPreparedMeshGeometry(authoredGeometry.station && !state.adaptiveAuthoring?
      plateViewportThermalGeometry(authoredGeometry):authoredGeometry,state,cache);
  if ((retainedResult && retainedResult->ok) || state.comparison.reference)
    drawPlateRunComparison(retainedResult, authoredGeometry, state, cache, deps);
  const bool stationView=retainedResult && retainedResult->ok && authoredGeometry.station.has_value();
  if(stationView) {
    ImGui::Text("Station result: %s",authoredGeometry.station->c_str());
    if(ImGui::RadioButton("Station thermal result",!state.adaptiveAuthoring))state.adaptiveAuthoring=false;
    ImGui::SameLine();if(ImGui::RadioButton("Edit current/base plate",state.adaptiveAuthoring))state.adaptiveAuthoring=true;
    ImGui::TextWrapped(state.adaptiveAuthoring ?
        "Editing the current/base plate CAD and assignments. The retained station field is unchanged." :
        "Station field only. Global/base CAD and load assignments are not overlaid or editable here.");
  } else if (retainedResult && retainedResult->ok) {
    if (ImGui::RadioButton("Thermal results", !state.adaptiveAuthoring)) state.adaptiveAuthoring = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("CAD authoring", state.adaptiveAuthoring)) state.adaptiveAuthoring = true;
  }
  const bool editingBase=stationView && state.adaptiveAuthoring;
  auto geometry=stationView && !editingBase?plateViewportThermalGeometry(authoredGeometry):authoredGeometry;
  if(editingBase)geometry.station.reset();
  if(authoredGeometry.resultInputRevision)state.publishedResultRevision=authoredGeometry.resultInputRevision;
  const std::shared_ptr<const cryo::PlateSimResult> result =
      editingBase || plateViewportUsesCadAuthoring(state, retainedResult.get()) ? nullptr : retainedResult;
  const bool haveResult = result && result->ok;
  if (haveResult && state.directEdit.drag && state.directEdit.drag->dieHandle)
    cancelViewportEditDrag(state.directEdit);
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
  if(state.diagnosticNeedsFrame && state.diagnosticLocation && cache.cadBounds && !geometry.station) {
    for(size_t axis=0;axis<3;++axis)state.navigation.targetOffset[axis]=(*state.diagnosticLocation)[axis]-
        ((*cache.cadBounds)[0][axis]+(*cache.cadBounds)[1][axis])*.5;
    state.diagnosticNeedsFrame=false;
  }
  const CadPlan& cad = cache.cad;
  const bool haveCad = !cad.surfaces.empty();

  if (cache.rulerMesh != geometry.mesh ||
      cache.rulerGeometry.owner_before(geometry.meshOwner) ||
      geometry.meshOwner.owner_before(cache.rulerGeometry)) {
    clearRuler(state.ruler);
    // A tree click made this frame already refers to the newly installed document.
    if (state.directEdit.revision != geometry.inputRevision) state.directEdit = {};
    cache.rulerGeometry = geometry.meshOwner;
    cache.rulerMesh = geometry.mesh;
  }

  if (haveResult && result->adaptive) {
    if (state.editor.tool != PlacementTool::Orbit) selectPlateViewportTool(state, PlacementTool::Orbit);
    drawAdaptivePlateViewport(result,geometry,state,cache,deps);
    return;
  }
  if (!retainedResult || !retainedResult->adaptive) {
    cache.adaptiveField.reset();cache.adaptiveResult.reset();cache.adaptiveSlice.reset();
  }

  if (haveResult && cache.legendResult.lock() != result) {
    cache.legendResult = result;
    cache.legendRange = cryo::plate::viz::finiteTempRange(result->solid, result->T);
  }

  if (haveResult) {
    if (ImGui::Button("Field display")) ImGui::OpenPopup("##uniform-field-display");
    if (ImGui::BeginPopup("##uniform-field-display")) {
      ImGui::Checkbox("3D surface view", &state.view3d);
      if (state.view3d) {
        const int nz = std::max(1, result->grid.nz);
        int layers = effectivePlateViewportLayers(state, nz);
        ImGui::SetNextItemWidth(175 * uiScale());
        if (ImGui::SliderInt("##zcutoff", &layers, 1, nz)) setPlateViewportLayers(state, layers, nz);
        const double zTop = result->grid.origin[2] + layers * result->grid.dx;
        ImGui::Text("Z slice ≤ %s", cryo::app::fmtMm(zTop, 1).c_str());
        if (haveCad) ImGui::Checkbox("CAD surface", &state.showCad);
      } else {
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
        ImGui::SetNextItemWidth(175 * uiScale());
        if (ImGui::SliderInt("##slicepos", &k, 0, std::max(0, count - 1))) state.sliceK = k;
        ImGui::Checkbox("Heightfield (3D relief)", &state.heightfield);
        ImGui::BeginDisabled(state.heightfield);
        ImGui::Checkbox("Heat flux streamlines", &state.showStreamlines);
        ImGui::Checkbox("Smooth shading", &state.showSmooth);
        if (ImGui::Button("Fit section")) {
          state.zoom2d = 1.0;
          state.panPx2dX = state.panPx2dY = 0.0;
        }
        ImGui::EndDisabled();
      }
      ImGui::EndPopup();
    }
    if (ImGui::GetWindowWidth() > 330 * uiScale()) ImGui::SameLine();
    if (!state.view3d) {
      const auto axis = static_cast<std::size_t>(state.sliceAxis);
      const int index = clampPlateSliceIndex(result->grid, state.sliceAxis, state.sliceK);
      const double position = result->grid.origin[axis] + (index + .5) * result->grid.dx;
      ImGui::TextWrapped("%s · %c = %s · %d/%d", state.heightfield ? "Temperature relief" : "Temperature section",
          "XYZ"[axis], cryo::app::fmtMm(position, 1).c_str(), index + 1, plateSliceCount(result->grid, state.sliceAxis));
    } else if (state.cutoff3d < 0) {
      ImGui::TextUnformatted("Temperature surface · full solid");
    } else {
      const int layers = effectivePlateViewportLayers(state, std::max(1, result->grid.nz));
      ImGui::TextWrapped("Temperature surface · Z ≤ %s",
          cryo::app::fmtMm(result->grid.origin[2] + layers * result->grid.dx, 1).c_str());
    }
  }

  const int mode = viewportMode(haveResult, haveCad, state);
  // The CAD preview never draws through the z-cutoff (its slider exists only post-solve), so a
  // cutoff left over from a dropped result must not switch its picker off.
  const int pickCutoff = placementPickCutoff(mode == 4, state.cutoff3d);

  const bool cadPreview = mode == 4;
  const bool section2d = mode == 1;
  const bool heightfield3d = mode == 5;
  const bool viewCanOrbit = mode >= 2;
  const bool surfaceView = mode == 2 || mode == 3 || cadPreview;
  const bool fullSurface = surfaceView && pickCutoff < 0;
  const bool authoringAvailable = !geometry.station && surfaceView &&
      (deps.placeLoad || deps.placeRegion || deps.placePort);
  const bool portToolsEnabled = deps.placePort && geometry.channelsAuthorable;
  const auto toolAvailable = [&](PlacementTool tool) {
    switch (tool) {
      case PlacementTool::Orbit: return true;
      case PlacementTool::Measure: return fullSurface;
      case PlacementTool::Load: return fullSurface && authoringAvailable && deps.placeLoad;
      case PlacementTool::Region: return fullSurface && authoringAvailable && deps.placeRegion;
      case PlacementTool::Inlet:
      case PlacementTool::Outlet: return fullSurface && authoringAvailable && portToolsEnabled;
    }
    return false;
  };
  if (!toolAvailable(state.editor.tool)) selectPlateViewportTool(state, PlacementTool::Orbit);
  if (fullSurface) {
    ImGui::SetNextItemWidth(138 * uiScale());
    if (ImGui::BeginCombo("##cad-tool", state.panTool ? "Pan" : cadToolLabel(state.editor.tool))) {
      for (auto tool : {PlacementTool::Orbit, PlacementTool::Load, PlacementTool::Region,
                        PlacementTool::Inlet, PlacementTool::Outlet, PlacementTool::Measure}) {
        if (!authoringAvailable && tool != PlacementTool::Orbit && tool != PlacementTool::Measure) continue;
        if (portEndForTool(tool) && !deps.placePort) continue;
        const bool available = toolAvailable(tool);
        ImGui::BeginDisabled(!available);
        if (ImGui::Selectable(cadToolLabel(tool), !state.panTool && state.editor.tool == tool))
          selectPlateViewportTool(state, tool);
        ImGui::EndDisabled();
        if (!available && portEndForTool(tool) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("%s", kPortGeneratorLockTooltip);
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Active canvas tool");
    if (!authoringAvailable && state.editor.tool == PlacementTool::Measure) {
      ImGui::SameLine();
      if (ImGui::SmallButton("Clear ruler")) clearRuler(state.ruler);
    }
    if (ImGui::GetContentRegionAvail().x > 0 && ImGui::GetWindowWidth() > 270 * uiScale()) ImGui::SameLine();
  }
  if (viewCanOrbit) {
    auto& navigation = heightfield3d ? state.hfNavigation : state.navigation;
    if (ImGui::Button("View options")) ImGui::OpenPopup("CAD view options");
    if (ImGui::BeginPopup("CAD view options")) {
      ImGui::Checkbox("Orthographic", &navigation.orthographic);
      if (fullSurface && authoringAvailable) {
        ImGui::Checkbox("Select through surfaces", &state.selectThroughSurfaces);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Allow selection of loads or regions hidden behind the model.");
      }
      float renderScale = static_cast<float>(state.renderScale * 100.0);
      ImGui::SetNextItemWidth(130 * uiScale());
      if (ImGui::SliderFloat("Render scale", &renderScale, 25, 100, "%.0f%%"))
        state.renderScale = renderScale / 100.0;
      if (cache.lastRenderKey) ImGui::TextDisabled("%d x %d px - %s", cache.lastRenderKey->renderWidth,
          cache.lastRenderKey->renderHeight, deps.renderSurface ? "GPU" : "CPU");
      if (ImGui::Button("Reset view")) resetPlateViewportCamera(state);
      ImGui::EndPopup();
    }
  }
  if (state.editor.tool != PlacementTool::Orbit && placementEscapeCancels(
      ImGui::IsKeyPressed(ImGuiKey_Escape, false),
      ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows),
      ImGui::GetIO().WantTextInput)) {
    if (state.ruler.drag != RulerHandle::None) endRulerDrag(state.ruler, true);
    else selectPlateViewportTool(state, PlacementTool::Orbit);
  }
  if (surfaceView && !fullSurface) {
    cancelViewportEditDrag(state.directEdit);
    ImGui::TextWrapped("Show the full solid to measure or edit surface objects.");
  } else if (fullSurface) {
    const char* hint = nullptr;
    switch (state.editor.tool) {
      case PlacementTool::Orbit:
        hint = cadPreview && state.directEdit.selected && !state.directEdit.selected->region
            ? "Drag the center to move the die. Drag an edge or corner to resize. Esc cancels."
            : authoringAvailable ? "Select an object. Right-drag to orbit; middle-drag or Shift-drag to pan."
                                  : "Right-drag to orbit; middle-drag or Shift-drag to pan.";
        break;
      case PlacementTool::Measure: hint = "Pick two surface points. Esc returns to Select."; break;
      case PlacementTool::Region: hint = "Click or drag a source body face to place a region. Esc cancels."; break;
      case PlacementTool::Load: hint = "Click or drag a plate face to place a load. Esc cancels."; break;
      case PlacementTool::Inlet:
      case PlacementTool::Outlet: hint = "Pick the plate face over a channel. Drag to size the port. Esc cancels."; break;
    }
    ImGui::TextWrapped("%s", state.panTool ? "Drag to pan. Right-drag to orbit." :
                       state.editor.message.empty() ? hint : state.editor.message.c_str());
    if (cadPreview && authoringAvailable && deps.updateLoad && state.editor.tool == PlacementTool::Orbit)
      drawDieSnapControls(state.dieSnapEnabled, state.dieSnapSpacing);
  }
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
    const bool controlsOwnMouse = frameCamera && viewCanOrbit && drawViewportCameraControls(
        state, geometry, cache, *frameCamera, renderWidth, renderHeight, imagePosition, size,
        fullSurface && (!haveResult || currentSelectionMatchesResult(deps, geometry, result)), heightfield3d);
    ImGui::InvisibleButton("##plate_viewport_image", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                           ImGuiButtonFlags_MouseButtonMiddle);
    const bool canvasHovered = ImGui::IsItemHovered() && !controlsOwnMouse;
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

    if(state.diagnosticLocation && frameCamera && !geometry.station) {
      const auto screen=cryostudio::projectScreenPoint(*frameCamera,*state.diagnosticLocation,renderWidth,renderHeight);
      if(screen.ok) {
        const ImVec2 p(imagePosition.x+static_cast<float>(screen.sx/renderWidth)*size.x,
                       imagePosition.y+static_cast<float>(screen.sy/renderHeight)*size.y);
        imgDl->PushClipRect(imagePosition,{imagePosition.x+size.x,imagePosition.y+size.y},true);
        imgDl->AddLine({p.x-9,p.y},{p.x+9,p.y},IM_COL32(255,200,55,255),2);
        imgDl->AddLine({p.x,p.y-9},{p.x,p.y+9},IM_COL32(255,200,55,255),2);
        imgDl->PopClipRect();
      }
    }
    const bool rulerArmed = state.editor.tool == PlacementTool::Measure && fullSurface;
    const bool armed = authoringAvailable && !rulerArmed && state.editor.tool != PlacementTool::Orbit;
    const bool leftToolHadCapture = state.directEdit.drag.has_value() || state.editor.dragStart.has_value() ||
                                      state.ruler.drag != RulerHandle::None;
    bool leftToolCapturedThisFrame = leftToolHadCapture;
    bool dieHandleOwnsPointer = false;
    const auto navigationMouse = ImGui::GetMousePos();
    const std::array<double, 2> navigationPosition{navigationMouse.x, navigationMouse.y};
    for (int button = 0; button < 3; ++button) if (ImGui::IsMouseClicked(button))
      beginPlateCanvasDrag(state.pointerNavigation, button, canvasHovered, ImGui::GetIO().KeyShift,
          viewCanOrbit, armed || rulerArmed || leftToolHadCapture, navigationPosition,
          viewCanOrbit && state.panTool);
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
        if (!deps.adaptiveAuthoring && (!sources.empty() ||
            std::any_of(bodies.begin(), bodies.end(),
                        [](const auto& b) { return b.component && !b.regions.empty(); })))
          ensurePlacementGrid();
        // The counts the quads (and the load-map advisory, see refreshPlateRegionCells) read.
        if(!deps.adaptiveAuthoring)refreshRegionCellCounts(cache.placement, previewInputs, geometry.inputRevision);
        const PlacementPreview* preview = currentPreview();
        const auto* placementGrid = !deps.adaptiveAuthoring && preview && preview->ok ? &preview->grid : nullptr;
        if (cache.placement.quadRevision != geometry.inputRevision) {
          cache.placementQuadCache = placementQuads(*geometry.bounds, bodies, sources,
              geometry.bodies, placementGrid, geometry.hiddenBodies,
              deps.adaptiveAuthoring?nullptr:&cache.placement.regionCells,deps.ihsBlock);
          cache.placement.quadRevision = geometry.inputRevision;
        }
        auto& edit = state.directEdit;
        const bool canEdit = !armed && !rulerArmed && (deps.updateLoad || deps.updateRegion);
        const auto snapSpacing = state.dieSnapEnabled ? std::optional{state.dieSnapSpacing} : std::nullopt;
        const auto selectedDiePlane = [&]() -> std::optional<DieHandlePlane> {
          if (!canEdit || !cadPreview || !deps.updateLoad || !edit.selected || edit.selected->region ||
              state.panTool) return std::nullopt;
          if (edit.drag && edit.drag->dieHandle) return edit.drag->dieHandle->plane;
          auto plane = dieHandlePlane(edit.load, *geometry.bounds, deps.ihsBlock);
          if (plane && placementGrid) {
            // A uniform-grid face can be recessed or stepped. Draw a single rectangular
            // grip frame on its outermost realized contact plane, then keep it fixed on press.
            const int normal = plane->dir / 2;
            if (edit.drag) plane->origin[normal] = edit.drag->anchor[normal];
            else if (!edit.dirty) {
              const auto realized = plateFrameSelectionBounds(state, geometry, cache.frameSelection,
                                                              &cache.placementQuadCache);
              if (realized) plane->origin[normal] = (*realized)[plane->dir % 2][normal];
            }
          }
          return plane;
        };
        const auto dieOverlay = [&](const DieHandlePlane& plane) {
          return layoutDieHandles(*placementCamera, renderWidth, renderHeight,
                                  imagePosition, size, plane, edit.load);
        };
        if (canEdit) {
          (void)syncViewportEditSelection(edit, sources, bodies, geometry.inputRevision);
          const auto mouse = ImGui::GetMousePos();
          const auto ray = cryostudio::cursorRay(*placementCamera, renderWidth, renderHeight,
              (mouse.x - imagePosition.x) / size.x * renderWidth,
              (mouse.y - imagePosition.y) / size.y * renderHeight);
          const auto releasedClick = [&](int button) {
            return canvasHovered && !ImGui::GetIO().KeyShift && ImGui::IsMouseReleased(button) &&
                plateCanvasClick(state.pointerNavigation, button, navigationPosition,
                                 ImGui::GetIO().MouseDragThreshold);
          };
          const bool contextClick = releasedClick(ImGuiMouseButton_Right);
          const bool selectClick = !state.panTool && releasedClick(ImGuiMouseButton_Left);
          const bool selectPress = canvasHovered && !state.panTool && !ImGui::GetIO().KeyShift &&
              ImGui::IsMouseClicked(ImGuiMouseButton_Left);
          if (selectPress && !edit.drag) {
            if (const auto plane = selectedDiePlane()) {
              if (const auto handle = hitDieHandle(dieOverlay(*plane), mouse)) {
                const auto grab = dieHandlePlaneHit(*plane, ray);
                if (grab && beginSelectedDieHandleDrag(edit, {*edit.selected, *grab, 0.0},
                                                      sources, bodies, geometry.inputRevision)) {
                  edit.drag->dieHandle = DieHandleDrag{handle->handle, *plane, snapSpacing};
                  edit.drag->screenStart = navigationPosition;
                  leftToolCapturedThisFrame = true;
                }
              }
            }
          }
          if (!edit.drag && (contextClick || selectClick || selectPress)) {
            const auto surface = pickCadSurfaces(cad.surfaces, ray.origin, ray.dir);
            // Authored surfaces and float CAD triangles can differ by floating-point roundoff.
            // A numerical tolerance also keeps the far face of a thin region truly occluded.
            const std::optional<double> visibleDepth = surface.hit
                ? std::optional<double>{surface.t} : std::nullopt;
            const double tolerance = surface.hit ? std::max(1e-9, std::abs(surface.t) * 1e-7) : 0.0;
            const auto hit = pickViewportEditQuad(cache.placementQuadCache, ray, visibleDepth,
                                                   state.selectThroughSurfaces, tolerance);
            const auto port = pickPlatePort(geometry.inlet, geometry.outlet, (*geometry.bounds)[0], ray,
                                            visibleDepth, state.selectThroughSurfaces, tolerance);
            const bool portFirst = port && (!hit || port->distance < hit->distance - tolerance);
            // Editable footprints capture on press. Every other left press may still turn
            // into an orbit, so commit its selection (including deselection) on click release.
            if (!portFirst && hit &&
                (hit->selection.region ? static_cast<bool>(deps.updateRegion) : static_cast<bool>(deps.updateLoad)) &&
                beginViewportEditDrag(edit, *hit, sources, bodies, geometry.inputRevision)) {
              state.selectedPort.reset();
              state.selectedBodyId.reset();
              if (deps.selectComponent) deps.selectComponent(std::nullopt);
              if (selectPress) {
                // A direct drag inside the die uses the same grid and the actual picked
                // surface plane. Free dragging keeps the existing translation behavior.
                if (snapSpacing && !hit->selection.region) {
                  if (const auto plane = selectedDiePlane())
                    edit.drag->dieHandle = DieHandleDrag{DieHandle::Move, *plane, snapSpacing};
                }
                edit.drag->screenStart = navigationPosition;
                leftToolCapturedThisFrame = true;
              } else edit.drag.reset();
            } else if (contextClick || selectClick) {
              std::optional<std::size_t> selectedComponent;
              if (portFirst) {
                selectPlateCadPort(state, geometry, port->end);
              } else {
                const auto owner = surface.hit ? cadPickOwner(cad, surface.surface, bodies) : Pick3dOwner{};
                edit = {};
                state.selectedPort.reset();
                if (owner.kind == PickOwnerKind::SourceBody && owner.index >= 0 &&
                    static_cast<std::size_t>(owner.index) < bodies.size()) {
                  state.selectedBodyId = bodies[static_cast<std::size_t>(owner.index)].id;
                  state.bodyDraftRevision.reset();
                } else {
                  state.selectedBodyId.reset();
                  if (owner.kind == PickOwnerKind::ImportedComponent && owner.index >= 0)
                    selectedComponent = static_cast<std::size_t>(owner.index);
                }
              }
              if (deps.selectComponent) deps.selectComponent(selectedComponent);
            }
            if (contextClick && (edit.selected || state.selectedBodyId)) {
              state.contextRevision = geometry.inputRevision;
              ImGui::OpenPopup("CAD object actions");
            }
          }
          if (edit.drag) {
            if ((!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) ||
                ImGui::GetIO().KeyShift || ImGui::IsMouseDown(ImGuiMouseButton_Middle) ||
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
        const auto gripPlane = selectedDiePlane();
        if (gripPlane && snapSpacing)
          drawDieSnapGrid(*placementCamera, renderWidth, renderHeight, imagePosition, size,
                          *gripPlane, *snapSpacing);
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
        // E18 2B: each port as a 12-edge wireframe (inlet blue, outlet orange), plate-local
        // ports offset by the bounds min, projected like the load quads above.
        for (const auto end : {PortEnd::Inlet, PortEnd::Outlet}) {
          const auto& port = end == PortEnd::Inlet ? geometry.inlet : geometry.outlet;
          if (!port) continue;
          const bool selected = state.selectedPort == end;
          const auto colour = selected ? IM_COL32(90, 235, 255, 255) : end == PortEnd::Inlet
              ? IM_COL32(70, 150, 255, 255) : IM_COL32(255, 150, 40, 255);
          for (const auto& edge : portWireframeEdges(*port, (*geometry.bounds)[0])) {
            const auto a = cryostudio::projectScreenPoint(*placementCamera, edge[0], renderWidth, renderHeight);
            const auto b = cryostudio::projectScreenPoint(*placementCamera, edge[1], renderWidth, renderHeight);
            if (!a.ok || !b.ok) continue;
            imgDl->AddLine(
                ImVec2(imagePosition.x + static_cast<float>(a.sx / renderWidth) * size.x,
                       imagePosition.y + static_cast<float>(a.sy / renderHeight) * size.y),
                ImVec2(imagePosition.x + static_cast<float>(b.sx / renderWidth) * size.x,
                       imagePosition.y + static_cast<float>(b.sy / renderHeight) * size.y),
                colour, (selected ? 3.5f : 1.5f) * uiScale());
          }
        }
        if(state.selectedBodyId) {
          const auto body=std::find_if(bodies.begin(),bodies.end(),[&](const auto& b){return b.id==*state.selectedBodyId;});
          if(body==bodies.end()) state.selectedBodyId.reset();
          else {
            const auto bodyIndex=static_cast<size_t>(body-bodies.begin());
            for(size_t surfaceIndex=0;surfaceIndex<cad.surfaces.size();++surfaceIndex) {
              const auto& surface=cad.surfaces[surfaceIndex];
              const bool matches=surface.bodyIndex && (surfaceIndex>=cad.sourceBodyFirst ?
                  *surface.bodyIndex==static_cast<int>(bodyIndex) : body->component && *surface.bodyIndex==*body->component);
              if(!matches || !surface.positions)continue;
              const auto& vertices=*surface.positions;
              for(size_t triangle=0;triangle+8<vertices.size();triangle+=9) {
                ImVec2 points[3];bool visible=true;
                for(size_t vertex=0;vertex<3;++vertex) {
                  const auto offset=triangle+vertex*3;
                  const auto screen=cryostudio::projectScreenPoint(*placementCamera,
                      {vertices[offset],vertices[offset+1],vertices[offset+2]},renderWidth,renderHeight);
                  visible &= screen.ok;
                  points[vertex]=ImVec2(imagePosition.x+static_cast<float>(screen.sx/renderWidth)*size.x,
                      imagePosition.y+static_cast<float>(screen.sy/renderHeight)*size.y);
                }
                if(visible)imgDl->AddTriangle(points[0],points[1],points[2],IM_COL32(90,235,255,255),1.5f*uiScale());
              }
            }
          }
        }
        if (gripPlane) {
          const auto overlay = dieOverlay(*gripPlane);
          const auto hoveredHandle = canvasHovered && !ImGui::GetIO().KeyShift
              ? hitDieHandle(overlay, ImGui::GetMousePos()) : std::nullopt;
          const auto activeHandle = edit.drag ? std::optional{edit.drag->dieHandle
              ? edit.drag->dieHandle->handle : DieHandle::Move} : std::nullopt;
          drawDieHandles(overlay, edit.load,
              hoveredHandle ? std::optional{hoveredHandle->handle} : std::nullopt, activeHandle);
          dieHandleOwnsPointer = hoveredHandle.has_value() || activeHandle.has_value();
        }
        imgDl->PopClipRect();
        auto& editor = state.editor;
        if (ImGui::GetIO().KeyShift || ImGui::IsMouseDown(ImGuiMouseButton_Middle) ||
            ImGui::IsMouseDown(ImGuiMouseButton_Right)) editor.dragStart.reset();
        if (armed && !ImGui::GetIO().KeyShift &&
            !pick3dDisabledReason(pickCutoff)) {
          const ImVec2 mouse = ImGui::GetMousePos();
          const auto ray = cryostudio::cursorRay(*placementCamera, renderWidth, renderHeight,
              static_cast<double>(mouse.x - imagePosition.x) / size.x * renderWidth,
              static_cast<double>(mouse.y - imagePosition.y) / size.y * renderHeight);
          const auto hit = pickCadSurfaces(cad.surfaces, ray.origin, ray.dir);
          const auto owner = cadPickOwner(cad, hit.surface, bodies);
          const auto portEnd = portEndForTool(editor.tool);
          if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            editor.message.clear();
            // Port presses refuse through portClickRefusal alone (port_placement_model).
            const std::optional<std::string> why = portEnd
                ? portClickRefusal(*portEnd, hit, owner, cad.ihsSurface)
                : [&]() -> std::optional<std::string> {
                    const char* reason = placementClickRefusal(editor.tool, hit, owner);
                    return reason ? std::optional<std::string>(reason) : std::nullopt;
                  }();
            if (why) {
              editor.message = *why;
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
          if (editor.dragStart && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && portEnd) {
            // Port tools: every decision lives in portCommit (port_placement_model, its ctest).
            const auto start = *editor.dragStart;
            editor.dragStart.reset();
            PortCommit commit = portCommit(editor, start, hit, owner, canvasHovered,
                geometry.mesh, geometry.bounds, cad.ihsSurface, geometry.inlet, geometry.outlet,
                static_cast<bool>(deps.placePort));
            if (commit.place) deps.placePort(commit.end, commit.box);
            editor.message = std::move(commit.message);
          } else if (editor.dragStart && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            const auto start = *editor.dragStart;
            editor.dragStart.reset();
            if (editor.tool == PlacementTool::Load && !deps.adaptiveAuthoring) ensurePlacementGrid();
            PlacementCommit commit = placementCommit(editor, start, hit, owner,
                canvasHovered, bodies, sources, (*geometry.bounds)[0], geometry.bodies,
                currentPreview(), static_cast<bool>(deps.placeRegion),
                static_cast<bool>(deps.placeLoad),deps.adaptiveAuthoring?geometry.bounds:std::nullopt,deps.ihsBlock);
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
    const bool rulerCapturesPointer = rulerArmed && frameCamera &&
        drawPlateRuler(state.ruler, *frameCamera, imagePosition, size,
                        renderWidth, renderHeight, hovered, cad.surfaces, fieldPicker);
    const bool leftToolCaptured = leftToolCapturedThisFrame || armed || rulerCapturesPointer ||
        state.directEdit.drag.has_value() || state.editor.dragStart.has_value();
    // Absolute screen deltas cover motion arriving only with mouse-up. ImGui's maximum
    // drag distance may still be zero then, so its drag threshold/delta helpers cannot be used.
    const auto step = advanceViewportNavigation(state, navigationPosition, leftToolCaptured);
    if (step.action != PlateCanvasDrag::None && ImGui::IsMousePosValid(&navigationMouse)) {
      const ImVec2 delta(static_cast<float>(step.delta[0]), static_cast<float>(step.delta[1]));
      if (delta.x != 0 || delta.y != 0) {
        if (step.action == PlateCanvasDrag::Pan) {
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
    if (haveResult && state.view3d && !rulerArmed && step.action == PlateCanvasDrag::None && canvasHovered &&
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
    if (cadPreview && !rulerArmed && !dieHandleOwnsPointer && step.action == PlateCanvasDrag::None && canvasHovered &&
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
    if (!geometry.station) drawViewportContextMenu(state, geometry, deps);
    else state.contextRevision.reset();
  } else {
    ImGui::TextUnformatted("Run a solve to see the temperature field.");
  }
}

}  // namespace cryostudio::ui
