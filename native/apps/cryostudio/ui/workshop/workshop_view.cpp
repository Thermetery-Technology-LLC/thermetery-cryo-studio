// ============================================================================================
// ui/workshop/workshop_view.cpp — N8 U1b: the composite Workshop view per the
// workshop_view.hpp contract. Port of src/ui/workshop/WorkshopView.tsx (+ hud/HudPanel.tsx,
// hud/LiveReadouts.tsx, hud/PhHud.tsx, tubes/TubeInspector.tsx).
//
// Layout (WorkshopView.tsx / workshop.css): full-bleed 3D viewport child (WorkshopRenderer
// offscreen target via ImGui::Image, FieldTexture precedent) + right dock column 264 px (the
// builder-inspector precedent pinned by the contract header; the web dock is 300 px —
// recorded). The dock switches Inspector vs TubeInspector on the workshop selection kind
// (tube/waypoint ⇒ TubeInspector, WorkshopView.tsx:87-90 — a WAYPOINT selection shows the
// TubeInspector EMPTY state exactly like the web, whose `edgeId` narrows on kind === 'tube').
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
//   - View-local adapter state (last framebuffer size, mouse latches, HUD collapse) lives in
//     a file-local static: the WorkshopViewState contract header is frozen and the shell has
//     exactly one workshop view. HUD collapse thereby survives tab switches like the web's
//     uiPrefsStore.hudCollapsed (session-scoped, not persisted — same class as the recorded
//     persistCamera deviation).
//   - HUD Run uses the chrome onRun (contract pin); the shell's finishRunCycle navigates to
//     Results (stay=false), unlike the web HUD's runCycle({stay:true}). The writeback IS
//     flushed before the run (web RunButton parity) so the compile sees the drawn geometry.
//   - '⚠' (U+26A0, the LiveReadouts condensation chip) is not in the embedded font atlas
//     (main.cpp addEmbeddedUiFont is outside U1b's allowed edits); the byte-verbatim string
//     is emitted and renders as the atlas fallback glyph.
//   - The HUD caret uses '▶' when collapsed ('▾' rotated -90° on the web; '▸' is not in the
//     atlas).
// ============================================================================================
// <cstdint> must precede the [F] contract headers: curves.hpp names uint8_t without
// including it (R1 stuckReports precedent — every consumer TU needs this pre-include).
#include <cstdint>

#include "ui/workshop/workshop_view.hpp"

#include "ui/ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/compile.hpp"                  // partName
#include "cryo/app/tubes/deleteTube.hpp"         // deleteTubeEdge
#include "cryo/app/tubes/gauges.hpp"             // tubeGauges, gaugeById, innerDiameter
#include "cryo/app/tubes/portPose.hpp"          // portWorldPose (pending-nub overlay)
#include "cryo/app/tubes/resolveRoute.hpp"       // resolveRoute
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

// --- src/index.css :root palette (hex-verbatim — same source as inspector.cpp/ph_diagram.cpp).
constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};    // --text
constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};   // --muted
constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f};  // --accent
constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f};  // --danger
constexpr ImU32 kBg = IM_COL32(0x0b, 0x0f, 0x14, 0xff);       // --bg (canvas backdrop)
constexpr ImU32 kPanel = IM_COL32(0x11, 0x18, 0x23, 0xff);    // --panel (dock background)
constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 0xff);   // --panel-2 (chip background)
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 0xff);   // --border
constexpr ImU32 kTextU32 = IM_COL32(0xd8, 0xe4, 0xef, 0xff);
constexpr ImU32 kMutedU32 = IM_COL32(0x7e, 0x93, 0xa9, 0xff);
constexpr ImU32 kAccentU32 = IM_COL32(0x53, 0xd7, 0xf0, 0xff);
constexpr ImU32 kWarnU32 = IM_COL32(0xf0, 0xb4, 0x29, 0xff);
// hud.css .ws-hud background: color-mix(--panel 88%, transparent).
constexpr ImU32 kHudBg = IM_COL32(0x11, 0x18, 0x23, 0xe0);
// workshop.css .ws-tube-violations background: color-mix(--danger 12%, transparent).
constexpr ImU32 kDangerBg12 = IM_COL32(0xff, 0x5c, 0x5c, 0x1f);
// workshop.css .ws-tube-live background: color-mix(--accent 6%, transparent).
constexpr ImU32 kAccentBg6 = IM_COL32(0x53, 0xd7, 0xf0, 0x0f);

constexpr double kPi = 3.14159265358979323846;

// LiveReadouts.tsx:16 — container title while stale.
constexpr const char* kStaleTitle =
    "Design changed since this solve — these readouts are stale; hit Run";

// TubeInspector.tsx SEGMENT_LABEL — verbatim (hud_format.hpp header block).
const char* segmentLabel(ws::SegmentRole r) {
  switch (r) {
    case ws::SegmentRole::Suction: return "Suction line";
    case ws::SegmentRole::Discharge: return "Discharge line";
    case ws::SegmentRole::Liquid: return "Liquid line";
    case ws::SegmentRole::TwoPhase: return "Two-phase line";
  }
  return "Suction line";
}

// View-local adapter state (see the RECORDED DEVIATIONS block in the file header).
struct ViewLocal {
  int lastW{-1}, lastH{-1};   ///< offscreen target size (resize-on-change)
  bool resizeFailed{false};
  bool lmbDown{false};        ///< LMB captured on the viewport (release may land outside)
  bool pendingDouble{false};  ///< double-click latched at press, dispatched AFTER the Up click
  bool panDown{false};        ///< RMB/MMB pan capture
  bool hudCollapsed{false};   ///< web uiPrefsStore.hudCollapsed (session-scoped)
};
ViewLocal& local() {
  static ViewLocal v;
  return v;
}

// cb-spin stand-in — same 4-phase glyph spinner as ui/top_bar.cpp (display-only).
const char* spinnerGlyph(double t) {
  static const char* kFrames[] = {"|", "/", "-", "\\"};
  int phase = static_cast<int>(std::fmod(t, 4.0 * 0.175) / 0.175);
  if (phase < 0) phase = 0;
  if (phase > 3) phase = 3;
  return kFrames[phase];
}

const ca::PartNode* findNode(const ca::AppState& app, const std::string& id) {
  for (const ca::PartNode& n : app.nodes) {
    if (n.id == id) return &n;
  }
  return nullptr;
}

const ca::PartEdge* findEdge(const ca::AppState& app, const std::string& id) {
  for (const ca::PartEdge& e : app.edges) {
    if (e.id == id) return &e;
  }
  return nullptr;
}

// --------------------------------------------------------------------------------------------
// small draw helpers
// --------------------------------------------------------------------------------------------

void mutedText(const char* s) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(s);
  ImGui::PopStyleColor();
}

void mutedTextWrapped(const char* s) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextWrapped("%s", s);
  ImGui::PopStyleColor();
}

/// One pill chip (.ws-hud-chip / .rv-chip): rounded rect, muted label + value. Emits an item
/// (Dummy) so tooltips/hover work. Pass an empty label for a value-only chip.
void pillChip(const char* label, const char* value, ImU32 borderCol, ImU32 bgCol,
              ImU32 labelCol, ImU32 valueCol) {
  const float padX = 8.0f * uiScale(), padY = 3.0f * uiScale(), gap = 5.0f * uiScale();
  const bool hasLabel = label != nullptr && label[0] != '\0';
  const bool hasValue = value != nullptr && value[0] != '\0';
  const ImVec2 lsz = hasLabel ? ImGui::CalcTextSize(label) : ImVec2(0, 0);
  const ImVec2 vsz = hasValue ? ImGui::CalcTextSize(value) : ImVec2(0, 0);
  const float innerW = lsz.x + ((hasLabel && hasValue) ? gap : 0.0f) + vsz.x;
  const ImVec2 size(padX * 2.0f + innerW, padY * 2.0f + std::max(lsz.y, vsz.y));
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  ImGui::Dummy(size);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float rounding = size.y * 0.5f;  // border-radius: 999px
  dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), bgCol, rounding);
  dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), borderCol, rounding);
  float x = pos.x + padX;
  if (hasLabel) {
    dl->AddText(ImVec2(x, pos.y + padY), labelCol, label);
    x += lsz.x + gap;
  }
  if (hasValue) dl->AddText(ImVec2(x, pos.y + padY), valueCol, value);
}

float pillChipWidth(const char* label, const char* value) {
  const bool hasLabel = label != nullptr && label[0] != '\0';
  const bool hasValue = value != nullptr && value[0] != '\0';
  float w = 16.0f * uiScale();  // 2 * padX
  if (hasLabel) w += ImGui::CalcTextSize(label).x;
  if (hasLabel && hasValue) w += 5.0f * uiScale();
  if (hasValue) w += ImGui::CalcTextSize(value).x;
  return w;
}

/// SameLine with flex-wrap: break the row when the next chip won't fit (gap 6px).
void chipSameLineWrap(float nextW) {
  ImGui::SameLine(0.0f, 6.0f * uiScale());
  if (ImGui::GetContentRegionAvail().x < nextW) ImGui::NewLine();
}

/// The refrigerant tag (.rv-chip): accent text in a bordered pill.
void fluidChip(const std::string& refrigerant) {
  pillChip(nullptr, refrigerant.c_str(), kBorder, kPanel2, kMutedU32, kAccentU32);
}

/// LiveReadouts/TubeInspector "stale" badge (warn-colored pill).
void staleBadge() { pillChip(nullptr, "stale", kWarnU32, kPanel2, kWarnU32, kWarnU32); }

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
  ViewLocal& L = local();
  const ImGuiStyle& style = ImGui::GetStyle();

  // Run-button width (top_bar precedent) + collapsed header width (hud.css width:max-content).
  const float runLabelW = app.cycleRunning
                              ? ImGui::CalcTextSize("Solving").x + ImGui::CalcTextSize("X ").x
                              : ImGui::CalcTextSize("▶ Run").x;
  const float runW = std::max(104.0f * uiScale(), runLabelW + style.FramePadding.x * 2.0f);
  const float caretTitleW = ImGui::CalcTextSize("▾").x + 6.0f * uiScale() +
                            ImGui::CalcTextSize("Live physics").x;
  const float headerW = style.WindowPadding.x * 2.0f + caretTitleW + 10.0f * uiScale() + runW;

  const float maxW = std::max(60.0f * uiScale(), viewSize.x - 24.0f * uiScale());
  const float maxH = std::max(60.0f * uiScale(), viewSize.y - 24.0f * uiScale());
  const float hudW = std::min(L.hudCollapsed ? headerW : maxW, maxW);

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
    mutedText(L.hudCollapsed ? "▶" : "▾");
    ImGui::SameLine(0.0f, 6.0f * uiScale());
    ImGui::PushStyleColor(ImGuiCol_Text, kText);
    ImGui::TextUnformatted("Live physics");
    ImGui::PopStyleColor();
    ImGui::EndGroup();
    if (ImGui::IsItemClicked()) L.hudCollapsed = !L.hudCollapsed;
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s", L.hudCollapsed ? "Expand HUD" : "Collapse HUD");
    }
    const float toggleW = ImGui::GetItemRectSize().x;

    // Run (RunButton, HudPanel.tsx:24-53): disabled mirrors TopBar's runDisabled (worker not
    // ready / already solving); deps.solverBusy adds the shell's solver-thread busy signal.
    const bool runDisabled = app.workerStatus != ca::WorkerStatus::Ready || app.cycleRunning ||
                             deps.solverBusy;
    ImGui::SameLine(0.0f, std::max(10.0f * uiScale(), rowAvail - toggleW - runW));
    ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccent);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.02f, 0.05f, 0.07f, 1.0f));
    if (runDisabled) ImGui::BeginDisabled();
    char runLabel[64];
    if (app.cycleRunning) {
      std::snprintf(runLabel, sizeof(runLabel), "%s Solving", spinnerGlyph(ImGui::GetTime()));
    } else {
      std::snprintf(runLabel, sizeof(runLabel), "▶ Run");
    }
    if (ImGui::Button(runLabel, ImVec2(runW, 0.0f))) {
      // Web RunButton: push pending debounced route writes into the graph FIRST so the
      // compile sees the drawn geometry, then run.
      if (state.writeback) state.writeback->flushAll();
      if (deps.onRun) deps.onRun();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("%s", app.workerStatus != ca::WorkerStatus::Ready
                                  ? "Engine is not ready"
                                  : "Compile the graph and solve the cycle");
    }
    if (runDisabled) ImGui::EndDisabled();
    ImGui::PopStyleColor(4);

    // ---- body (HudPanel.tsx:88-105): hint / solver error / readouts + P-h ------------------
    if (!L.hudCollapsed) {
      const cryo::SystemResult* result = app.cycleResult.get();
      if (result == nullptr) {
        mutedTextWrapped(!app.compileErrors.empty()
                             ? "System doesn\xE2\x80\x99t compile yet \xE2\x80\x94 fix the "
                               "graph errors, then Run."
                             : "No results yet \xE2\x80\x94 press Run to solve the cycle.");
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
// TubeInspector — tubes/TubeInspector.tsx (strings byte-verbatim per hud_format.hpp)
// --------------------------------------------------------------------------------------------

/// .ws-tube-readout row: muted dt left, value dd right-aligned.
void readoutRow(const char* dt, const std::string& dd) {
  const float startX = ImGui::GetCursorPosX();
  const float rowW = ImGui::GetContentRegionAvail().x;
  mutedText(dt);
  const float ddW = ImGui::CalcTextSize(dd.c_str()).x;
  ImGui::SameLine(std::max(startX, startX + rowW - ddW));
  ImGui::TextUnformatted(dd.c_str());
}

void drawTubeInspector(ca::AppState& app, WorkshopViewState& state,
                       const WorkshopViewDeps& deps, const ws::LiveBinding& binding) {
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * uiScale(), 6.0f * uiScale()));

  // <h3>Tube</h3>
  mutedText("Tube");

  // Web: edgeId narrows on kind === 'tube' only — a waypoint selection shows the empty state.
  const auto& sel = app.workshop.selected;
  const std::string edgeId =
      (sel.has_value() && sel->kind == ca::WorkshopSelection::Kind::Tube) ? sel->id : "";
  const ca::PartEdge* edge = edgeId.empty() ? nullptr : findEdge(app, edgeId);
  const ca::TubeRoute* routePtr = edgeId.empty() ? nullptr : app.workshop.routes.find(edgeId);
  if (edge == nullptr || routePtr == nullptr) {
    mutedTextWrapped("Select a tube to inspect it.");
    ImGui::PopStyleVar();
    return;
  }
  const ca::TubeRoute route = *routePtr;  // copy: the gauge combo may setRoute mid-frame

  // .ws-tube-run: "{sourceName} → {targetName}" (partName fallback: the raw id).
  const ca::PartNode* src = findNode(app, edge->source);
  const ca::PartNode* tgt = findNode(app, edge->target);
  const std::string run = (src != nullptr ? ca::partName(*src) : edge->source) +
                          " \xE2\x86\x92 " +
                          (tgt != nullptr ? ca::partName(*tgt) : edge->target);
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::TextWrapped("%s", run.c_str());
  ImGui::PopStyleColor();

  // ---- gauge picker (TubeInspector.tsx:95-108 + onGauge) --------------------------------
  const ca::tubes::TubeGauge* gaugePtr = ca::tubes::gaugeById(route.gaugeId);
  const ca::tubes::TubeGauge& gauge =
      gaugePtr != nullptr ? *gaugePtr : ca::tubes::tubeGauges().front();
  {
    const float startX = ImGui::GetCursorPosX();
    const float rowW = ImGui::GetContentRegionAvail().x;
    mutedText("Gauge");
    const float comboW = 110.0f * uiScale();
    ImGui::SameLine(std::max(startX, startX + rowW - comboW));
    ImGui::SetNextItemWidth(comboW);
    const char* preview = gaugePtr != nullptr ? gaugePtr->label.c_str() : route.gaugeId.c_str();
    if (ImGui::BeginCombo("##ws-tube-gauge", preview)) {
      for (const ca::tubes::TubeGauge& g : ca::tubes::tubeGauges()) {
        const bool selected = g.id == route.gaugeId;
        if (ImGui::Selectable(g.label.c_str(), selected) && !selected) {
          // onGauge: setRoute({...route, gaugeId}) then re-resolve against the NEW gauge and
          // schedule the debounced writeback so the engine sees the new inner diameter.
          ca::TubeRoute next = route;
          next.gaugeId = g.id;
          ca::setRoute(app.workshop, edgeId, next);
          const auto resolved =
              ca::tubes::resolveRoute(*edge, next, app.nodes, app.workshop.transforms);
          if (resolved.has_value() && state.writeback) {
            state.writeback->schedule(edgeId, resolved->geometry, resolved->gauge, deps.nowMs);
          }
        }
        if (selected) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
  }

  // ---- computed readouts (TubeInspector.tsx:110-135) -------------------------------------
  const auto resolved = ca::tubes::resolveRoute(*edge, route, app.nodes, app.workshop.transforms);
  const ca::tubes::RouteGeometry* geom = resolved.has_value() ? &resolved->geometry : nullptr;

  readoutRow("Inner ⌀", ca::fmtMm(ca::tubes::innerDiameter(gauge)));
  readoutRow("Min bend R", ca::fmtMm(gauge.minBendRadius));
  readoutRow("Developed length",
             geom != nullptr ? ca::fmtMm(geom->developedLength) : std::string("\xE2\x80\x94"));
  readoutRow("Bends", geom != nullptr
                          ? std::to_string(geom->bendCount) + " (" +
                                ca::fmt(geom->totalBendAngle * 180.0 / kPi, 0) + "\xC2\xB0)"
                          : std::string("\xE2\x80\x94"));
  readoutRow("Waypoints", std::to_string(route.waypoints.size()));
  readoutRow("Routing", route.autoRouted ? "auto" : "manual");

  // ---- live physics (TubeInspector.tsx:137-171) -------------------------------------------
  if (const ws::SegmentLive* live = binding.segments.find(edgeId)) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kAccentBg6);
    ImGui::PushStyleColor(ImGuiCol_Border, kBorder);
    if (ImGui::BeginChild("ws-tube-live", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                              ImGuiChildFlags_AlwaysUseWindowPadding)) {
      mutedText(segmentLabel(live->segment));
      if (binding.stale) {
        ImGui::SameLine(0.0f, 8.0f * uiScale());
        staleBadge();
      }
      readoutRow("Temperature", live->tStart == live->tEnd
                                    ? ca::fmtT(live->tPoint)
                                    : ca::fmtT(live->tStart) + " \xE2\x86\x92 " +
                                          ca::fmtT(live->tEnd));
      readoutRow("Pressure", ca::fmtP(live->pressure));
      if (live->pressureDrop.has_value()) {
        readoutRow("Line ΔP", ca::fmt(*live->pressureDrop / 1000.0, 2) + " kPa");
      }
      readoutRow("Mass flow", ca::fmtMdot(live->massFlow));
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    if (binding.stale) {
      mutedTextWrapped(
          "Design changed since the last solve \xE2\x80\x94 values are stale; re-run.");
    }
  }

  // ---- min-bend violations (TubeInspector.tsx:173-197) ------------------------------------
  const std::vector<ca::tubes::RouteViolation> violations =
      geom != nullptr ? geom->violations : std::vector<ca::tubes::RouteViolation>{};
  if (!violations.empty()) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kDangerBg12);
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertFloat4ToU32(kDanger));
    if (ImGui::BeginChild("ws-tube-violations", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                              ImGuiChildFlags_AlwaysUseWindowPadding)) {
      ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
      ImGui::TextUnformatted("Min-bend violations");
      ImGui::PopStyleColor();
      for (const ca::tubes::RouteViolation& v : violations) {
        const std::string label =
            v.waypointIndex < 0
                ? std::string("Start lead-out")
                : (v.waypointIndex >= static_cast<int>(route.waypoints.size())
                       ? std::string("End lead-out")
                       : "Waypoint " + std::to_string(v.waypointIndex + 1));
        const std::string line = "• " + label + ": radius " + ca::fmtMm(v.achievedRadius) +
                                 " < required " + ca::fmtMm(v.requiredRadius);
        ImGui::TextWrapped("%s", line.c_str());
      }
      mutedTextWrapped(
          "Bends tighter than the gauge minimum are painted red. They don't block simulation "
          "but aren't physically bendable at this radius.");
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
  } else if (geom != nullptr) {
    mutedTextWrapped("No min-bend violations.");
  } else {
    mutedTextWrapped("Tube endpoints are not placed yet.");
  }

  // ---- collisions (TubeInspector.tsx:201-217) ---------------------------------------------
  std::vector<const ca::TubeCollision*> mine;
  for (const ca::TubeCollision& c : app.workshop.collisions) {
    if (c.edgeId == edgeId) mine.push_back(&c);
  }
  if (!mine.empty()) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kDangerBg12);
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertFloat4ToU32(kDanger));
    if (ImGui::BeginChild("ws-tube-collisions", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                              ImGuiChildFlags_AlwaysUseWindowPadding)) {
      ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
      ImGui::TextUnformatted("Collisions");
      ImGui::PopStyleColor();
      for (const ca::TubeCollision* c : mine) {
        std::string line;
        if (c->kind == ca::TubeCollision::Kind::Part) {
          const ca::PartNode* other = findNode(app, c->otherId);
          line = "• Passes through " + (other != nullptr ? ca::partName(*other) : c->otherId) +
                 " \xE2\x80\x94 move the part or reroute";
        } else {
          line = "• Crosses another tube \xE2\x80\x94 offset a waypoint or change decks";
        }
        ImGui::TextWrapped("%s", line.c_str());
      }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
  }

  // ---- delete (TubeInspector.tsx:221-228): same action as Delete with the tube selected. ---
  ImGui::PushStyleColor(ImGuiCol_Button, kPanel2);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(0x2f, 0x28, 0x34, 0xff));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(0x2f, 0x28, 0x34, 0xff));
  ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
  const bool doDelete = ImGui::Button("Delete tube");
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Remove this tube (deletes the graph edge)");
  }
  ImGui::PopStyleColor(4);
  if (doDelete) {
    ca::tubes::deleteTubeEdge(app, app.workshop, edgeId, state.writeback.get());
  }

  ImGui::PopStyleVar();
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
  ViewLocal& L = local();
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
    if (w != L.lastW || h != L.lastH) {
      std::string err;
      if (state.renderer->resize(w, h, err)) {
        L.lastW = w;
        L.lastH = h;
        L.resizeFailed = false;
      } else {
        L.lastW = L.lastH = -1;
        L.resizeFailed = true;
        std::fprintf(stderr, "workshop: renderer resize failed: %s\n", err.c_str());
      }
    }
    if (!L.resizeFailed && L.lastW == w && L.lastH == h) {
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

    // LMB press: pointer Down (part selection / drag arm / orbit press). The double-click is
    // LATCHED here and dispatched AFTER the Up click, mirroring the DOM order (click fires
    // before dblclick — the web selects the tube, then the dblclick inserts the waypoint).
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      L.lmbDown = true;
      L.pendingDouble = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
      ws::PointerEvent ev;
      ev.type = ws::PointerEvent::Type::Down;
      ndcOf(io.MousePos, ev.ndcX, ev.ndcY);
      ev.textFieldActive = textActive;
      ws::handlePointer(state.interaction, ctx, ev);
    }

    // Pointer moves while captured: feed the machine (transient drag poses); Orbit-mode drags
    // move the camera here (the machine only tracks the gesture — interaction.cpp pin).
    if (L.lmbDown && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
      ws::PointerEvent ev;
      ev.type = ws::PointerEvent::Type::Move;
      ndcOf(io.MousePos, ev.ndcX, ev.ndcY);
      ev.textFieldActive = textActive;
      ws::handlePointer(state.interaction, ctx, ev);

      if (state.interaction.mode == ws::InteractionState::Mode::Orbit) {
        const double dx = static_cast<double>(io.MouseDelta.x);
        const double dy = static_cast<double>(io.MouseDelta.y);
        if (io.KeyShift) {
          applyPanDelta(state, dx, dy, static_cast<double>(h));
        } else {
          // three OrbitControls: rotateLeft(2π·dx/height), rotateUp(2π·dy/height).
          ws::OrbitDelta d;
          d.azimuth = -2.0 * kPi * dx / static_cast<double>(h);
          d.polar = -2.0 * kPi * dy / static_cast<double>(h);
          ws::applyOrbit(state.camera, d);
        }
      }
    }

    // LMB release: Up (click-vs-drag resolution + commits), then the latched DoubleClick.
    if (L.lmbDown && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
      ws::PointerEvent ev;
      ev.type = ws::PointerEvent::Type::Up;
      ndcOf(io.MousePos, ev.ndcX, ev.ndcY);
      ev.textFieldActive = textActive;
      ws::handlePointer(state.interaction, ctx, ev);
      if (L.pendingDouble) {
        ws::PointerEvent dbl;
        dbl.type = ws::PointerEvent::Type::DoubleClick;
        ndcOf(io.MousePos, dbl.ndcX, dbl.ndcY);
        dbl.textFieldActive = textActive;
        ws::handlePointer(state.interaction, ctx, dbl);
      }
      L.lmbDown = false;
      L.pendingDouble = false;
    }

    // RMB/MMB drag: view-plane pan (drei OrbitControls buttons).
    if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                    ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
      L.panDown = true;
    }
    if (L.panDown) {
      if (ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
          ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) {
          applyPanDelta(state, static_cast<double>(io.MouseDelta.x),
                        static_cast<double>(io.MouseDelta.y), static_cast<double>(h));
        }
      } else {
        L.panDown = false;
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
  state.mountedLastFrame = true;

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
      drawTubeInspector(app, state, deps, binding);
    } else {
      drawInspector(app);
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();

  ImGui::PopStyleVar();

  // ---- keyboard (window-level while mounted, WorkshopView.tsx:116-133): Escape deselects,
  //      Delete/Backspace deletes by selection precedence — NEVER while a text field is
  //      active (textFieldActive = ImGui WantTextInput, the isEditingTarget mirror). ---------
  {
    ViewLocal& L = local();
    const double aspect = (L.lastW > 0 && L.lastH > 0)
                              ? static_cast<double>(L.lastW) / static_cast<double>(L.lastH)
                              : 1.0;
    const ws::InteractionContext ctx = makeCtx(app, state, deps, aspect);
    const bool textActive = ImGui::GetIO().WantTextInput;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      ws::handleKey(state.interaction, ctx, {ws::KeyEvent::Key::Escape, textActive});
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
      ws::handleKey(state.interaction, ctx, {ws::KeyEvent::Key::Delete, textActive});
    }
  }
}

void workshopViewUnmounted(cryo::app::AppState& app, WorkshopViewState& state) {
  (void)app;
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
  local().lmbDown = false;
  local().pendingDouble = false;
  local().panDown = false;
  state.mountedLastFrame = false;
}

}  // namespace cryostudio::ui
