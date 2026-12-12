// ============================================================================================
// ui/workshop/workshop_view.cpp — composite Workshop viewport/HUD and dock coordinator per
// workshop_view.hpp. The Tube Inspector presenter and ImGui adapter live in their focused
// tube_inspector_model / tube_inspector translation units.
//
// Layout (WorkshopView.tsx / workshop.css): full-bleed 3D viewport child (WorkshopRenderer
// offscreen target via ImGui::Image, FieldTexture precedent) + right dock column 264 px (the
// builder-inspector precedent pinned by the contract header; the web dock is 300 px —
// recorded). The dock switches Inspector vs TubeInspector on the workshop selection kind
// (tube/waypoint ⇒ TubeInspector, WorkshopView.tsx:87-90; both selection kinds resolve the
// selected edge so waypoint editing keeps the owning tube inspector visible).
//
// Per-frame while mounted (the mount rule): syncToGraph fixpoint sync; writeback created
// lazily on the first mounted frame (bound to app.setEdgeLine); syncRoutesToEngine runs EVERY
// FRAME — RECORDED CHOICE: the web runs it as an effect on committed transform/route/graph
// changes; the anti-loop guard (lineSpecEquals ⇒ writeback->cancel) makes a no-change pass a
// fixpoint no-op and bench-scale cost is trivial, so the per-frame call is behaviorally the
// effect mirror without a hand-rolled dirty flag. writeback->tick(deps.nowMs) drives the
// 300 ms debounce (the injected clock).
//
// Input translation (interaction.hpp: U1b is a thin adapter): an InvisibleButton over the
// viewport image (builder-canvas idiom) translates ImGui IO into NDC PointerEvents (x right,
// y UP); Orbit-mode drags call applyOrbit with drei-feel deltas (rotateLeft/rotateUp
// 2π·d/height; RMB/MMB or shift-drag pans 2·d·dist·tan(fov/2)/height; wheel dollies through
// the machine's 0.95^notches pin); Escape/Delete/Backspace → handleKey with textFieldActive =
// ImGui WantTextInput. Mid-gesture transients render through a PATCHED WorkshopState copy
// (the "only the renderer sees it" rule) — the store is written once on drag end by the
// machine.
//
// RECORDED DEVIATIONS (native adapter state + shell constraints):
//   - View-local adapter state is instance-owned by WorkshopViewState. Gesture captures die on
//     unmount; renderer sizing and HUD collapse survive tab switches. HUD collapse therefore
//     remains session-scoped like the web's uiPrefsStore.hudCollapsed (not design-persisted).
//   - HUD Run uses the shell action carrying stay=true, matching the web HUD's
//     runCycle({stay:true}). The writeback IS
//     flushed before the run (web RunButton parity) so the compile sees the drawn geometry.
//   - '⚠' (U+26A0, the LiveReadouts condensation chip) is not in the embedded font atlas
//     (`ui/ui_font.cpp` owns the shared initializer); the byte-verbatim string
//     is emitted and renders as the atlas fallback glyph.
//   - The HUD caret uses '▶' when collapsed ('▾' rotated -90° on the web; '▸' is not in the
//     atlas).
// ============================================================================================
// <cstdint> must precede the [F] contract headers: curves.hpp names uint8_t without
// including it (R1 stuckReports precedent — every consumer TU needs this pre-include).
#include <cstdint>

#include "ui/workshop/workshop_view.hpp"

#include "ui/ui_scale.hpp"
#include "ui/workshop/tube_inspector.hpp"
#include "ui/workshop/workshop_panel_widgets.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/tubes/portPose.hpp"          // portWorldPose (pending-nub overlay)
#include "cryo/app/tubes/routeSync.hpp"          // syncRoutesToEngine
#include "cryo/app/units.hpp"                    // fmt, fmtT, fmtP, fmtQ, fmtCOP, fmtMdot, fmtMm
#include "cryo/app/workshop/gizmo_transform.hpp" // transformFromMatrix (transient paint)
#include "cryo/app/workshop/hud_format.hpp"      // stageLabels, lineDropChips, chargeTotalLabel
#include "cryo/app/workshop/scene.hpp"           // SceneInputs, buildSceneList
#include "cryo/app/workshop/workshop_live.hpp"   // classifyEdges, liveEdgeValues, resolvePartTints
#include "ui/builder/inspector.hpp"              // drawInspector (part-selection dock pane)
#include "ui/ph_diagram.hpp"                     // drawPhDiagram (the native P-h painter)
#include "workshop_renderer.hpp"                 // WorkshopRenderer (V1)

namespace cryostudio::ui {
namespace {

namespace ca = cryo::app;
namespace ws = cryo::app::workshop;
using namespace workshop_panel_detail;

constexpr double kPi = 3.14159265358979323846;

// LiveReadouts.tsx:16 — container title while stale.
constexpr const char* kStaleTitle =
    "The cycle inputs have changed. Choose Run cycle to refresh these readouts.";

// cb-spin stand-in — same 4-phase glyph spinner as ui/top_bar.cpp (display-only).
const char* spinnerGlyph(double t) {
  static const char* kFrames[] = {"|", "/", "-", "\\"};
  int phase = static_cast<int>(std::fmod(t, 4.0 * 0.175) / 0.175);
  if (phase < 0) phase = 0;
  if (phase > 3) phase = 3;
  return kFrames[phase];
}

// --------------------------------------------------------------------------------------------
// HUD — HudPanel.tsx + LiveReadouts.tsx + PhHud.tsx
// --------------------------------------------------------------------------------------------

// LiveReadouts.tsx — per-loop KPI chip strip. Capacity/COP carry the trailing '*' and the
// whole block dims (opacity .6) + carries the stale title while app.cycleStale.
void drawLiveReadouts(const cryo::SystemResult& result, bool stale) {
  if (stale) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.6f);
  ImGui::BeginGroup();

  const std::vector<std::string> labels = ws::stageLabels(result);

  // Ambient / dew point / condensation advisory chips (LiveReadouts.tsx:28-51).
  if (result.ambient.has_value()) {
    const std::string ambientT = ca::fmtT(result.ambient->T);
    pillChip("ambient", ambientT.c_str(), kBorder, kPanel2, kMutedU32, kTextU32);
    if (result.ambient->dewPoint.has_value()) {
      const std::string dp = ca::fmtT(*result.ambient->dewPoint);
      chipSameLineWrap(pillChipWidth("dew point", dp.c_str()));
      pillChip("dew point", dp.c_str(), kBorder, kPanel2, kMutedU32, kTextU32);
    }
    bool condensation = false, frost = false;
    for (const cryo::SimWarning& w : result.warnings) {
      if (w.code == "FROST_RISK") frost = true;
      if (w.code == "CONDENSATION_RISK" || w.code == "FROST_RISK") condensation = true;
    }
    if (condensation) {
      const char* v = frost ? "frost risk" : "condensation";
      chipSameLineWrap(pillChipWidth("⚠", v));
      pillChip("⚠", v, kWarnU32, kPanel2, kWarnU32, kWarnU32);
      if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s",
                          "Cold surfaces sit below the ambient dew point — insulate the "
                          "suction side (see warnings in Results)");
      }
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f * uiScale()));
  }

  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    const cryo::LoopResult& loop = result.loops[i];

    // .ws-hud-loop-title: stage label + refrigerant chip + stale badge.
    const std::string& title = i < labels.size() ? labels[i] : loop.loopId;
    ImGui::PushStyleColor(ImGuiCol_Text, kText);
    ImGui::TextUnformatted(title.c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 8.0f * uiScale());
    fluidChip(loop.refrigerant);
    if (stale) {
      ImGui::SameLine(0.0f, 8.0f * uiScale());
      staleBadge();
    }

    // .ws-hud-chips (LiveReadouts.tsx:63-100).
    const std::string capacity = ca::fmtQ(loop.Qevap) + (stale ? "*" : "");
    pillChip("capacity", capacity.c_str(), kBorder, kPanel2, kMutedU32, kTextU32);
    const std::string cop = ca::fmtCOP(loop.COP) + (stale ? "*" : "");
    chipSameLineWrap(pillChipWidth("COP", cop.c_str()));
    pillChip("COP", cop.c_str(), kBorder, kPanel2, kMutedU32, kTextU32);
    const std::string teTc = ca::fmtT(loop.Te) + " / " + ca::fmtT(loop.Tc);
    chipSameLineWrap(pillChipWidth("Te / Tc", teTc.c_str()));
    pillChip("Te / Tc", teTc.c_str(), kBorder, kPanel2, kMutedU32, kTextU32);
    const std::string dis = ca::fmtT(loop.dischargeT);
    chipSameLineWrap(pillChipWidth("discharge T", dis.c_str()));
    pillChip("discharge T", dis.c_str(), kBorder, kPanel2, kMutedU32, kTextU32);
    for (const ws::LineDropChip& c : ws::lineDropChips(loop.lineDrops)) {
      chipSameLineWrap(pillChipWidth(c.label.c_str(), c.value.c_str()));
      pillChip(c.label.c_str(), c.value.c_str(), kBorder, kPanel2, kMutedU32, kTextU32);
    }
    const std::optional<std::string> chargeLabel = ws::chargeTotalLabel(
        loop.charge.has_value() ? std::optional<double>(loop.charge->total) : std::nullopt);
    if (chargeLabel.has_value()) {
      chipSameLineWrap(pillChipWidth("charge", chargeLabel->c_str()));
      pillChip("charge", chargeLabel->c_str(), kBorder, kPanel2, kMutedU32, kTextU32);
    }
    if (i + 1 < result.loops.size()) ImGui::Dummy(ImVec2(0.0f, 4.0f * uiScale()));
  }

  ImGui::EndGroup();
  if (stale) {
    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kStaleTitle);
  }
}

// PhHud.tsx — one P-h card per loop (cascade: the other loop's Pe–Pc band overlays faintly),
// reusing the NATIVE P-h painter (ui/ph_diagram.hpp drawPhDiagram — D-E3-6).
void drawPhHud(const ca::AppState& app, const cryo::SystemResult& result) {
  const std::vector<std::string> labels = ws::stageLabels(result);
  const bool isCascade = result.loops.size() == 2;

  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    const cryo::LoopResult& loop = result.loops[i];

    std::optional<OtherLoopBand> otherBand;
    if (isCascade) {
      const std::size_t o = 1 - i;
      const cryo::LoopResult& other = result.loops[o];
      const std::string otherLabel = o < labels.size() ? labels[o] : other.loopId;
      otherBand = OtherLoopBand{otherLabel + " Pe\xE2\x80\x93Pc (" + other.refrigerant + ")",
                                other.Pe, other.Pc};
    }

    // .ws-hud-ph-card: max-width 360px; the diagram scales to the card width.
    const float cardW = std::min(ImGui::GetContentRegionAvail().x, 360.0f * uiScale());
    const std::string childId = "ws-hud-ph-" + loop.loopId;
    if (ImGui::BeginChild(childId.c_str(), ImVec2(cardW, 0.0f), ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar)) {
      const std::string& title = i < labels.size() ? labels[i] : loop.loopId;
      ImGui::TextUnformatted(title.c_str());
      ImGui::SameLine(0.0f, 8.0f * uiScale());
      fluidChip(loop.refrigerant);
      const auto it = app.domes.find(loop.refrigerant);
      const cryo::SaturationDome* dome = (it != app.domes.end()) ? &it->second : nullptr;
      drawPhDiagram(loop, dome, otherBand.has_value() ? &*otherBand : nullptr);
    }
    ImGui::EndChild();
  }
}

// HudPanel.tsx — the collapsible overlay dock over the viewport. Drawn as a child window at
// left/top 12px inside the canvas child (hud.css); child windows take hover priority over
// the parent's viewport InvisibleButton, so HUD input never leaks into the 3D gesture layer.
void drawHud(ca::AppState& app, WorkshopViewState& state, const WorkshopViewDeps& deps,
             const ImVec2& viewMin, const ImVec2& viewSize) {
  WorkshopAdapterState& adapter = state.adapter;
  const ImGuiStyle& style = ImGui::GetStyle();

  // Run-button width (top_bar precedent) + collapsed header width (hud.css width:max-content).
  const float runLabelW = app.cycleRunning()
                              ? ImGui::CalcTextSize("Solving").x + ImGui::CalcTextSize("X ").x
                              : ImGui::CalcTextSize("Run cycle").x;
  const float runW = std::max(104.0f * uiScale(), runLabelW + style.FramePadding.x * 2.0f);
  const float caretTitleW = ImGui::CalcTextSize("▾").x + 6.0f * uiScale() +
                            ImGui::CalcTextSize("Live physics").x;
  const float headerW = style.WindowPadding.x * 2.0f + caretTitleW + 10.0f * uiScale() + runW;

  const float maxW = std::max(60.0f * uiScale(), viewSize.x - 24.0f * uiScale());
  const float maxH = std::max(60.0f * uiScale(), viewSize.y - 24.0f * uiScale());
  const float hudW = std::min(adapter.hudCollapsed ? headerW : maxW, maxW);

  ImGui::SetCursorScreenPos(ImVec2(viewMin.x + 12.0f * uiScale(), viewMin.y + 12.0f * uiScale()));
  ImGui::SetNextWindowSizeConstraints(ImVec2(hudW, 0.0f), ImVec2(hudW, maxH));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, kHudBg);
  ImGui::PushStyleColor(ImGuiCol_Border, kBorder);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f * uiScale());  // --radius
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * uiScale(), 6.0f * uiScale()));
  const bool open = ImGui::BeginChild(
      "ws-hud", ImVec2(hudW, 0.0f),
      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
  if (open) {
    // ---- header: caret + "Live physics" toggle, Run right-aligned -------------------------
    const float rowAvail = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    mutedText(adapter.hudCollapsed ? "▶" : "▾");
    ImGui::SameLine(0.0f, 6.0f * uiScale());
    ImGui::PushStyleColor(ImGuiCol_Text, kText);
    ImGui::TextUnformatted("Live physics");
    ImGui::PopStyleColor();
    ImGui::EndGroup();
    if (ImGui::IsItemClicked()) adapter.hudCollapsed = !adapter.hudCollapsed;
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s", adapter.hudCollapsed ? "Expand HUD" : "Collapse HUD");
    }
    const float toggleW = ImGui::GetItemRectSize().x;

    // Run (RunButton, HudPanel.tsx:24-53): disabled mirrors TopBar's runDisabled (worker not
    // ready / already solving); deps.solverBusy adds the shell's solver-thread busy signal.
    const bool runDisabled = app.workerStatus() != ca::WorkerStatus::Ready || app.cycleRunning() ||
                             deps.solverBusy;
    ImGui::SameLine(0.0f, std::max(10.0f * uiScale(), rowAvail - toggleW - runW));
    ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccent);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.02f, 0.05f, 0.07f, 1.0f));
    if (runDisabled) ImGui::BeginDisabled();
    char runLabel[64];
    if (app.cycleRunning()) {
      std::snprintf(runLabel, sizeof(runLabel), "%s Solving", spinnerGlyph(ImGui::GetTime()));
    } else {
      std::snprintf(runLabel, sizeof(runLabel), "Run cycle");
    }
    if (ImGui::Button(runLabel, ImVec2(runW, 0.0f))) {
      // Web RunButton: push pending debounced route writes into the graph FIRST so the
      // compile sees the drawn geometry, then run.
      if (state.writeback) state.writeback->flushAll();
      if (deps.onRun) deps.onRun();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("%s", app.workerStatus() != ca::WorkerStatus::Ready
                                  ? "Engine is not ready"
                                  : "Compile the graph and solve the cycle");
    }
    if (runDisabled) ImGui::EndDisabled();
    ImGui::PopStyleColor(4);

    // ---- body (HudPanel.tsx:88-105): hint / solver error / readouts + P-h ------------------
    if (!adapter.hudCollapsed) {
      const cryo::SystemResult* result = app.cycleResult.get();
      if (result == nullptr) {
        mutedTextWrapped(!app.compileErrors.empty()
                             ? "Fix the graph errors in Builder, then choose Run cycle."
                             : "Choose Run cycle to calculate the workshop readouts.");
      } else if (!result->ok) {
        const std::string msg = "Solver failed: " + (result->error.has_value()
                                                         ? *result->error
                                                         : std::string("Unknown solver error"));
        ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
        ImGui::TextWrapped("%s", msg.c_str());
        ImGui::PopStyleColor();
      } else {
        drawLiveReadouts(*result, app.cycleStale);
        drawPhHud(app, *result);
      }
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(2);
}

// --------------------------------------------------------------------------------------------
// Viewport — offscreen render + ImGui IO → interaction machine translation
// --------------------------------------------------------------------------------------------

ws::InteractionContext makeCtx(ca::AppState& app, WorkshopViewState& state,
                               const WorkshopViewDeps& deps, double aspect) {
  ws::InteractionContext ctx;
  ctx.app = &app;
  ctx.workshop = &app.workshop;
  ctx.camera = &state.camera;
  ctx.writeback = state.writeback.get();
  ctx.aspect = aspect;
  ctx.nowMs = deps.nowMs;
  return ctx;
}

/// Apply a drei-feel view-plane pan for a pixel delta (three OrbitControls pan():
/// 2 · d · dist · tan(fov/2) / clientHeight; screen-space panning, target follows).
void applyPanDelta(WorkshopViewState& state, double dx, double dy, double heightPx) {
  if (heightPx <= 0) return;
  const double dist =
      state.camera.position.clone().sub(state.camera.target).length();
  const double tanHalf = std::tan(ws::kCameraFovDeg * 0.5 * kPi / 180.0);
  const double perPx = 2.0 * dist * tanHalf / heightPx;
  ws::OrbitDelta d;
  d.panX = -dx * perPx;  // panLeft: content follows the cursor
  d.panY = dy * perPx;   // panUp
  ws::applyOrbit(state.camera, d);
}

void drawViewport(ca::AppState& app, WorkshopViewState& state, const WorkshopViewDeps& deps,
                  const ws::LiveBinding& binding,
                  const ca::OrderedRecord<ws::PartTintInfo>& partTints, const ImVec2& viewMin,
                  const ImVec2& viewSize) {
  WorkshopAdapterState& adapter = state.adapter;
  const int w = static_cast<int>(viewSize.x);
  const int h = static_cast<int>(viewSize.y);

  bool imageDrawn = false;
  if (state.renderer == nullptr) {
    // V1 create failed (or hasn't landed): loud placeholder note, never fatal (contract).
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * uiScale(), 6.0f * uiScale()));
    mutedTextWrapped(
        "Workshop renderer unavailable \xE2\x80\x94 the 3D viewport is disabled (see the "
        "startup log for the device error).");
    ImGui::PopStyleVar();
  } else if (w > 0 && h > 0) {
    // (Re)create the offscreen targets when the viewport size changed.
    if (w != adapter.renderWidth || h != adapter.renderHeight) {
      std::string err;
      if (state.renderer->resize(w, h, err)) {
        adapter.renderWidth = w;
        adapter.renderHeight = h;
        adapter.resizeFailed = false;
      } else {
        adapter.renderWidth = adapter.renderHeight = -1;
        adapter.resizeFailed = true;
        std::fprintf(stderr, "workshop: renderer resize failed: %s\n", err.c_str());
      }
    }
    if (!adapter.resizeFailed && adapter.renderWidth == w && adapter.renderHeight == h) {
      // ---- scene build: stores (+ mid-gesture transient patch — only the renderer sees it).
      const ca::WorkshopState* wsForScene = &app.workshop;
      ca::WorkshopState patched;
      if (state.interaction.mode == ws::InteractionState::Mode::DragPart &&
          app.selectedNodeId.has_value()) {
        patched = app.workshop;
        patched.transforms.upsert(
            *app.selectedNodeId,
            ws::transformFromMatrix(state.interaction.transientMatrix,
                                    state.interaction.dragBenchY,
                                    state.interaction.dragPrevRotationY));
        wsForScene = &patched;
      } else if (state.interaction.mode == ws::InteractionState::Mode::DragWaypoint &&
                 app.workshop.selected.has_value() &&
                 app.workshop.selected->kind == ca::WorkshopSelection::Kind::Waypoint) {
        patched = app.workshop;
        if (ca::TubeRoute* r = patched.routes.find(app.workshop.selected->id)) {
          r->waypoints = state.interaction.transientWaypoints;
          wsForScene = &patched;
        }
      }

      ws::SceneInputs in;
      in.nodes = &app.nodes;
      in.edges = &app.edges;
      in.workshop = wsForScene;
      in.selectedNodeId = app.selectedNodeId.has_value() ? *app.selectedNodeId : std::string();
      in.stale = app.cycleStale;
      in.live = &binding;
      in.partTints = &partTints;
      const ws::DisplayList list = ws::buildSceneList(in);

      std::string err;
      if (state.renderer->render(list, state.camera, err)) {
        ImGui::Image(state.renderer->textureId(), viewSize);
        imageDrawn = true;
        // Pending-connect nub highlight (gate-review fix: the web paints the armed OUTPUT
        // nub #53d7f0 emissive while the connect gesture waits for its second click,
        // TubesLayer.tsx:297-311; the DisplayList carries no pending latch — scene.cpp
        // recorded note — so the view overlays it in 2D over the projected nub).
        if (state.interaction.pending.has_value()) {
          const auto& pend = *state.interaction.pending;
          const ca::PartNode* pn = nullptr;
          for (const ca::PartNode& n : app.nodes) {
            if (n.id == pend.nodeId) { pn = &n; break; }
          }
          const ca::PartTransform* pt = app.workshop.transforms.find(pend.nodeId);
          if (pn != nullptr && pt != nullptr) {
            const auto pose =
                ca::tubes::portWorldPose(ca::kindOf(pn->data), pend.handle, *pt);
            if (pose.has_value()) {
              ca::Mat4 pv;
              pv.multiplyMatrices(
                  ws::projectionMatrix(state.camera,
                                       static_cast<double>(w) / static_cast<double>(h)),
                  ws::viewMatrix(state.camera));
              const ca::Vec3 ndc = ca::applyMatrix4(pose->position, pv);
              if (ndc.z < 1.0) {  // in front of the camera
                const float px = viewMin.x + static_cast<float>((ndc.x + 1.0) / 2.0) * viewSize.x;
                const float py = viewMin.y + static_cast<float>((1.0 - ndc.y) / 2.0) * viewSize.y;
                // Radius ≈ the projected 0.012 m nub scaled up like the web's emissive halo.
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddCircleFilled(ImVec2(px, py), 5.0f * uiScale(), IM_COL32(0x53, 0xd7, 0xf0, 0xb0));
                dl->AddCircle(ImVec2(px, py), 8.0f * uiScale(), kAccentU32, 0, 2.0f * uiScale());
              }
            }
          }
        }
      } else {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * uiScale(), 6.0f * uiScale()));
        ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
        ImGui::TextWrapped("Workshop render failed: %s", err.c_str());
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
      }
    }
  }

  // ---- input translation (interaction.hpp: ImGui IO → PointerEvents in NDC, y UP) ----------
  if (imageDrawn) {
    ImGui::SetCursorScreenPos(viewMin);
    ImGui::InvisibleButton("##ws-viewport-input", viewSize,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    const ws::InteractionContext ctx =
        makeCtx(app, state, deps, static_cast<double>(w) / static_cast<double>(h));
    const bool textActive = io.WantTextInput;

    const auto ndcOf = [&](const ImVec2& mp, double& outX, double& outY) {
      outX = (static_cast<double>(mp.x) - static_cast<double>(viewMin.x)) /
                 static_cast<double>(viewSize.x) * 2.0 -
             1.0;
      outY = -((static_cast<double>(mp.y) - static_cast<double>(viewMin.y)) /
                   static_cast<double>(viewSize.y) * 2.0 -
               1.0);
    };

    // LMB press: selection and entity drag arm. The double-click is
    // LATCHED here and dispatched AFTER the Up click, mirroring the DOM order (click fires
    // before dblclick — the web selects the tube, then the dblclick inserts the waypoint).
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyShift) {
      adapter.leftCaptured = true;
      adapter.doubleClickPending = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
      ws::PointerEvent ev;
      ev.type = ws::PointerEvent::Type::Down;
      ndcOf(io.MousePos, ev.ndcX, ev.ndcY);
      ev.textFieldActive = textActive;
      ws::handlePointer(state.interaction, ctx, ev);
    }

    // Captured left moves update transient entity poses; camera navigation is separate.
    if (adapter.leftCaptured && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
      ws::PointerEvent ev;
      ev.type = ws::PointerEvent::Type::Move;
      ndcOf(io.MousePos, ev.ndcX, ev.ndcY);
      ev.textFieldActive = textActive;
      ws::handlePointer(state.interaction, ctx, ev);
    }

    // LMB release: Up (click-vs-drag resolution + commits), then the latched DoubleClick.
    if (adapter.leftCaptured && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
      ws::PointerEvent ev;
      ev.type = ws::PointerEvent::Type::Up;
      ndcOf(io.MousePos, ev.ndcX, ev.ndcY);
      ev.textFieldActive = textActive;
      ws::handlePointer(state.interaction, ctx, ev);
      if (adapter.doubleClickPending) {
        ws::PointerEvent dbl;
        dbl.type = ws::PointerEvent::Type::DoubleClick;
        ndcOf(io.MousePos, dbl.ndcX, dbl.ndcY);
        dbl.textFieldActive = textActive;
        ws::handlePointer(state.interaction, ctx, dbl);
      }
      adapter.leftCaptured = false;
      adapter.doubleClickPending = false;
    }

    // RMB orbits; MMB and Shift-drag pan. Navigation never selects or moves an entity.
    if (hovered && !adapter.leftCaptured) {
      for (const int button : {ImGuiMouseButton_Left, ImGuiMouseButton_Right, ImGuiMouseButton_Middle}) {
        if (!ImGui::IsMouseClicked(button)) continue;
        const auto action = workshopPointerAction(button, io.KeyShift);
        if (action == WorkshopPointerAction::Select) continue;
        adapter.navigationButton = button;
        adapter.panCaptured = action == WorkshopPointerAction::Pan;
        adapter.orbitCaptured = action == WorkshopPointerAction::Orbit;
      }
    }
    if (adapter.panCaptured || adapter.orbitCaptured) {
      if (ImGui::IsMouseDown(adapter.navigationButton)) {
        const double dx = static_cast<double>(io.MouseDelta.x);
        const double dy = static_cast<double>(io.MouseDelta.y);
        if (dx != 0 || dy != 0) {
          if (adapter.panCaptured) applyPanDelta(state, dx, dy, static_cast<double>(h));
          else {
            ws::OrbitDelta delta;
            delta.azimuth = -2.0 * kPi * dx / static_cast<double>(h);
            delta.polar = -2.0 * kPi * dy / static_cast<double>(h);
            ws::applyOrbit(state.camera, delta);
          }
        }
      } else {
        adapter.panCaptured = adapter.orbitCaptured = false;
      }
    }

    // Wheel: dolly through the machine (0.95^notches, disabled during entity drags).
    if (hovered && io.MouseWheel != 0.0f) {
      ws::PointerEvent ev;
      ev.type = ws::PointerEvent::Type::Wheel;
      ndcOf(io.MousePos, ev.ndcX, ev.ndcY);
      ev.wheel = static_cast<double>(io.MouseWheel);
      ev.textFieldActive = textActive;
      ws::handlePointer(state.interaction, ctx, ev);
    }
  }

  // HUD overlay — always over the viewport (also over the placeholder note), HudPanel parity.
  drawHud(app, state, deps, viewMin, viewSize);
}

}  // namespace

// --------------------------------------------------------------------------------------------
// drawWorkshopView / workshopViewUnmounted
// --------------------------------------------------------------------------------------------

void drawWorkshopView(cryo::app::AppState& app, WorkshopViewState& state,
                      const WorkshopViewDeps& deps) {
  // MOUNT RULE: syncToGraph runs once per frame while mounted (fixpoint no-op — behaviorally
  // the web's mount-sync + graph subscription). It NEVER runs unmounted.
  ca::syncToGraph(app.workshop, app.nodes, app.edges);

  // One debounced route→engine writeback for the whole view, created lazily on the first
  // mounted frame and bound to the stable setEdgeLine action (WorkshopView.tsx:69-72).
  if (!state.writeback) {
    state.writeback = ca::tubes::createRouteWriteback(
        [&app](const std::string& edgeId, const std::optional<cryo::LineSpec>& line) {
          app.setEdgeLine(edgeId, line);
        });
  }
  // The web's routeSync effect mirror — run EVERY FRAME (recorded choice, file header): the
  // anti-loop guard (lineSpecEquals ⇒ cancel) makes an unchanged pass a fixpoint no-op.
  {
    ca::tubes::RouteSyncArgs args;
    args.edges = &app.edges;
    args.routes = &app.workshop.routes;
    args.nodes = &app.nodes;
    args.transforms = &app.workshop.transforms;
    args.setRoute = [&app](const std::string& edgeId, const ca::TubeRoute& r) {
      ca::setRoute(app.workshop, edgeId, r);
    };
    args.writeback = state.writeback.get();
    args.nowMs = deps.nowMs;
    args.setCollisions = [&app](std::vector<ca::TubeCollision> next) {
      ca::setCollisions(app.workshop, std::move(next));
    };
    ca::tubes::syncRoutesToEngine(args);
  }

  // Drive the 300 ms debounce with the shell's monotonic clock.
  state.writeback->tick(deps.nowMs);

  // Live-physics binding, shared by the tube paint, the HUD, and the TubeInspector
  // (useLiveBinding mirror: classifyEdges + liveEdgeValues + the node→loop tint join).
  const ca::OrderedRecord<ws::EdgeSegment> edgeSegments = ws::classifyEdges(app.nodes, app.edges);
  const ws::LiveBinding binding =
      ws::liveEdgeValues(app.cycleResult.get(), edgeSegments, app.cycleStale);
  const ca::OrderedRecord<ws::PartTintInfo> partTints =
      ws::resolvePartTints(app.nodes, app.edges, edgeSegments, app.cycleResult.get());

  // ---- layout: full-bleed viewport + right dock column (builder-window idiom) --------------
  const float kDockW = 264.0f * uiScale();  // CSS px × UI scale
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));

  const float canvasW = std::max(1.0f, ImGui::GetContentRegionAvail().x - kDockW);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, kBg);
  ImVec2 viewMin(0.0f, 0.0f), viewSize(0.0f, 0.0f);
  if (ImGui::BeginChild("ws-canvas-wrap", ImVec2(canvasW, 0.0f), ImGuiChildFlags_None,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
    viewMin = ImGui::GetCursorScreenPos();
    viewSize = ImGui::GetContentRegionAvail();
    drawViewport(app, state, deps, binding, partTints, viewMin, viewSize);
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();

  ImGui::SameLine();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, kPanel);
  if (ImGui::BeginChild("ws-dock", ImVec2(kDockW, 0.0f),
                        ImGuiChildFlags_AlwaysUseWindowPadding)) {
    // Dock switch (WorkshopView.tsx:87-90): tube/waypoint selection ⇒ TubeInspector, else the
    // builder part Inspector (reused unchanged).
    const auto& sel = app.workshop.selected;
    const bool showTube = sel.has_value() &&
                          (sel->kind == ca::WorkshopSelection::Kind::Tube ||
                           sel->kind == ca::WorkshopSelection::Kind::Waypoint);
    if (showTube) {
      // WorkshopView.tsx conditionally removes <Inspector/> in this same render. Drop its local
      // drafts now so returning to the same part cannot resurrect an abandoned edit.
      inspectorUnmounted(state.inspector);
      drawTubeInspector(app, state.writeback.get(), deps.nowMs, binding);
    } else {
      drawInspector(app, state.inspector);
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();

  ImGui::PopStyleVar();

  // ---- keyboard (window-level while mounted, WorkshopView.tsx:116-133): Escape deselects,
  //      Delete/Backspace deletes by selection precedence — NEVER while a text field is
  //      active (textFieldActive = ImGui WantTextInput, the isEditingTarget mirror). ---------
  {
    const WorkshopAdapterState& adapter = state.adapter;
    const double aspect = (adapter.renderWidth > 0 && adapter.renderHeight > 0)
                              ? static_cast<double>(adapter.renderWidth) /
                                    static_cast<double>(adapter.renderHeight)
                              : 1.0;
    const ws::InteractionContext ctx = makeCtx(app, state, deps, aspect);
    const bool textActive = ImGui::GetIO().WantTextInput;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      ws::handleKey(state.interaction, ctx, {ws::KeyEvent::Key::Escape, textActive});
    }
    // E19: while a run is tracked (the shell's Ctrl+N/O/Z/Y gate), Delete and Backspace do
    // not change the document.
    if (!deps.documentKeysBlocked &&
        (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace))) {
      ws::handleKey(state.interaction, ctx, {ws::KeyEvent::Key::Delete, textActive});
    }
  }
}

void workshopViewUnmounted(WorkshopViewState& state) {
  // Contract (WorkshopView.tsx:73-85): FLUSH (never drop) pending debounced writes — a route
  // commit inside the 300 ms window must still reach edge.line — then dispose.
  if (state.writeback) {
    state.writeback->flushAll();
    state.writeback->dispose();
    state.writeback.reset();
  }
  // Component state dies on unmount (web): reset the gesture machine + adapter latches so a
  // remount starts Idle with no stale transients.
  state.interaction = cryo::app::workshop::InteractionState{};
  state.adapter.resetGestureCapture();
  inspectorUnmounted(state.inspector);
}

}  // namespace cryostudio::ui
