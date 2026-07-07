// loadmap_editor.cpp — "Heat load map" card: ImDrawList painter + pointer plumbing.
// See loadmap_editor.hpp for the binding contract. ALL editor math lives in cryo/app/loadmap.hpp
// and is consumed here, never re-derived.
//
// Card / label / hint strings are byte-verbatim from src/ui/platelab/LoadMapEditor.tsx; colors
// mirror the .lm-* palette using src/index.css :root hexes (the N5.3 rule; matches
// ui/results_view.cpp / ui/builder/builder_canvas.cpp).
#include "loadmap_editor.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/plate_geometry.hpp"  // plateFootprint, totalPower, fluxWcm2
#include "cryo/app/units.hpp"           // toMm, fmt, fmtMm, fmtQ
#include "cryo/plate/presets.hpp"       // loadPresets (combo)
#include "plate_panels.hpp"             // plateNumberField

namespace cryostudio::ui {

namespace {

using cryo::HeatSourceRect;
namespace ca = cryo::app;

// src/index.css :root theme values (hex-verbatim). --panel/--panel-2/--border/--text/--muted/
// --accent/--hot map the .lm-* fills+strokes. rgba() overlays keep the CSS alpha.
constexpr ImU32 kPanel = IM_COL32(0x11, 0x18, 0x23, 255);   // --panel  (lm-outline fill)
constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 255);  // --panel-2 (lm-svg bg)
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);  // --border
constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};   // --text
constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};  // --muted
constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f}; // --accent
constexpr ImU32 kText32 = IM_COL32(0xd8, 0xe4, 0xef, 255);
constexpr ImU32 kAccent32 = IM_COL32(0x53, 0xd7, 0xf0, 255);
constexpr ImU32 kHot = IM_COL32(0xff, 0x8a, 0x3d, 255);  // --hot (lm-rect stroke)
// .lm-rect fill rgba(255,138,42, .26); .selected .42.
constexpr ImU32 kRectFill = IM_COL32(0xff, 0x8a, 0x2a, 66);       // 0.26 * 255 ≈ 66
constexpr ImU32 kRectFillSel = IM_COL32(0xff, 0x8a, 0x2a, 107);   // 0.42 * 255 ≈ 107

const ca::ColdPlateData* firstLinkedColdplate(const ca::AppState& st) {
  for (const ca::PartNode& n : st.nodes) {
    if (ca::kindOf(n.data) != ca::PartKind::Coldplate) continue;
    const ca::ColdPlateData& cpd = std::get<ca::ColdPlateData>(n.data);
    if (cpd.linkedToPlateLab) return &cpd;
  }
  return nullptr;
}

void textColored(const ImVec4& col, const char* s) {
  ImGui::PushStyleColor(ImGuiCol_Text, col);
  ImGui::TextUnformatted(s);
  ImGui::PopStyleColor();
}

}  // namespace

void drawLoadMapEditor(cryo::app::AppState& st, PlateLabUiState& ui) {
  ca::LoadMapUiState& lm = ui.loadmap;

  // Footprint (tsx:44-48) via the pure helper; Wmm/Dmm are the SVG viewBox extents.
  const bool hasMesh = st.plate.meshBounds.has_value();
  const ca::PlateFootprint fp = ca::plateFootprint(st.plate.meshBounds);
  const double plateW = fp.W;
  const double plateD = fp.D;
  const double Wmm = ca::toMm(plateW);
  const double Dmm = ca::toMm(plateD);

  std::vector<HeatSourceRect> sources = st.plate.load.sources;  // frame snapshot
  const double total = ca::totalPower(sources);

  // ---- panel head (tsx:171-179) ----
  textColored(kText, "Heat load map");
  if (firstLinkedColdplate(st) != nullptr) {
    const std::string chip = "→ drives Cold plate node (" + ca::fmtQ(total) + ")";
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    ImGui::PushStyleColor(ImGuiCol_Border, kAccent);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 999.0f);
    ImGui::SmallButton(chip.c_str());
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
  }

  // ---- no-mesh hint (tsx:181-183) ----
  if (!hasMesh) {
    textColored(kMuted, "No mesh loaded — editing on a default 60 × 60 mm footprint.");
  }

  // ============================================================================
  // SVG canvas (tsx:185-231). LoadMapLayout maps the mm viewBox into the card width;
  // height = width·(Dmm+6)/(Wmm+6) (the web intrinsic-aspect sizing).
  // ============================================================================
  const double vbW = Wmm + 6;
  const double vbH = Dmm + 6;
  float availW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
  float availH = static_cast<float>(availW * vbH / vbW);
  const ca::LoadMapLayout L = ca::layoutLoadMap(availW, availH, Wmm, Dmm);
  const ImVec2 canvasOrigin = ImGui::GetCursorScreenPos();

  // mm → screen px and its inverse (px = origin + (mm − viewMin)·pxPerMm, viewMin = −3).
  auto toScreen = [&](double mmX, double mmY) -> ImVec2 {
    return ImVec2(static_cast<float>(canvasOrigin.x + L.originX + (mmX + 3.0) * L.pxPerMm),
                  static_cast<float>(canvasOrigin.y + L.originY + (mmY + 3.0) * L.pxPerMm));
  };
  auto pointerMm = [&]() -> std::pair<double, double> {
    const ImVec2 m = ImGui::GetIO().MousePos;
    return {(m.x - canvasOrigin.x - L.originX) / L.pxPerMm - 3.0,
            (m.y - canvasOrigin.y - L.originY) / L.pxPerMm - 3.0};
  };

  // Background item first, allowing later rect/grip items to overlap it (grips submitted last are
  // hit-tested first — loadmap_editor.hpp). A background click with no item hit clears selection.
  ImGui::SetNextItemAllowOverlap();
  ImGui::SetCursorScreenPos(canvasOrigin);
  ImGui::InvisibleButton("##lm_canvas", ImVec2(availW, availH));
  const bool bgClicked = ImGui::IsItemClicked();
  bool itemHit = false;  // set when a rect/grip consumes the click

  // Per-source interaction items (rect = move, grip = resize; grip AFTER rect).
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const HeatSourceRect& s = sources[i];
    const double sx = ca::toMm(s.x);
    const double sy = Dmm - ca::toMm(s.y + s.d);
    const double sw = std::max(0.1, ca::toMm(s.w));
    const double sd = std::max(0.1, ca::toMm(s.d));

    ImGui::PushID(static_cast<int>(i));

    // rect (move)
    ImGui::SetNextItemAllowOverlap();
    ImGui::SetCursorScreenPos(toScreen(sx, sy));
    ImGui::InvisibleButton("##lm_rect",
                           ImVec2(static_cast<float>(sw * L.pxPerMm),
                                  static_cast<float>(sd * L.pxPerMm)));
    const bool rectAct = ImGui::IsItemActivated();
    const bool rectActive = ImGui::IsItemActive();
    const bool rectDeact = ImGui::IsItemDeactivated();
    if (ImGui::IsItemClicked()) itemHit = true;

    // grip (resize) — 2×2 mm at plate-local (x+w, y+d) = svg top-right corner.
    ImGui::SetCursorScreenPos(toScreen(sx + sw - 1.0, sy - 1.0));
    ImGui::InvisibleButton("##lm_grip",
                           ImVec2(static_cast<float>(2.0 * L.pxPerMm),
                                  static_cast<float>(2.0 * L.pxPerMm)));
    const bool gripAct = ImGui::IsItemActivated();
    const bool gripActive = ImGui::IsItemActive();
    const bool gripDeact = ImGui::IsItemDeactivated();
    if (ImGui::IsItemClicked()) itemHit = true;

    // start drag on activation (records LoadMapDrag with the mm pointer; selects the source).
    if (rectAct || gripAct) {
      const auto [mx, my] = pointerMm();
      ca::LoadMapDrag d;
      d.idx = static_cast<int>(i);
      d.mode = gripAct ? ca::DragMode::Resize : ca::DragMode::Move;
      d.startX = mx;
      d.startY = my;
      d.orig = s;
      lm.drag = d;
      lm.selected = static_cast<int>(i);
    }

    // Web parity (N7 review MAJOR fix): applySources fires on POINTERMOVE only — never on
    // pointer-down (the activation frame, where dxM=dyM=0 would snap an off-grid preset rect
    // on a bare select-click and spuriously re-stale a linked cycle) — and on EVERY move
    // event even when the snapped/clamped geometry is unchanged (the same-value
    // updateNodeData re-stale is part of the web contract; loadmap_test.cpp pins it).
    // ImGui mapping: item active, NOT the activation frame, mouse moved this frame.
    if ((rectActive || gripActive) && !(rectAct || gripAct) && lm.drag.has_value() &&
        lm.drag->idx == static_cast<int>(i)) {
      const ImVec2 md = ImGui::GetIO().MouseDelta;
      if (md.x != 0.0f || md.y != 0.0f) {
        const auto [mx, my] = pointerMm();
        std::optional<HeatSourceRect> nr =
            ca::dragRect(*lm.drag, sources.size(), mx, my, plateW, plateD);
        if (nr.has_value()) {
          std::vector<HeatSourceRect> next = sources;
          next[i] = *nr;
          ca::applyLoadSources(st, next);
          sources = st.plate.load.sources;  // reflect the update in this frame's paint
        }
      }
    }
    if ((rectDeact || gripDeact) && lm.drag.has_value() && lm.drag->idx == static_cast<int>(i)) {
      lm.drag.reset();
    }
    ImGui::PopID();
  }

  // Canvas-background click (no rect/grip hit) clears selection (tsx:190 svg onPointerDown).
  if (bgClicked && !itemHit) lm.selected.reset();

  // ---- paint the canvas (uses the possibly-updated snapshot) ----
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(canvasOrigin, ImVec2(canvasOrigin.x + availW, canvasOrigin.y + availH),
                    kPanel2, 6.0f);
  dl->AddRect(canvasOrigin, ImVec2(canvasOrigin.x + availW, canvasOrigin.y + availH), kBorder,
              6.0f);
  // plate outline (rounded rect, rx 1 mm), fill --panel / stroke --border.
  {
    const ImVec2 a = toScreen(0, 0);
    const ImVec2 b = toScreen(Wmm, Dmm);
    dl->AddRectFilled(a, b, kPanel, static_cast<float>(1.0 * L.pxPerMm));
    dl->AddRect(a, b, kBorder, static_cast<float>(1.0 * L.pxPerMm));
  }
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const HeatSourceRect& s = sources[i];
    const double sx = ca::toMm(s.x);
    const double sy = Dmm - ca::toMm(s.y + s.d);
    const double sw = std::max(0.1, ca::toMm(s.w));
    const double sd = std::max(0.1, ca::toMm(s.d));
    const bool sel = lm.selected.has_value() && *lm.selected == static_cast<int>(i);

    const ImVec2 a = toScreen(sx, sy);
    const ImVec2 b = toScreen(sx + sw, sy + sd);
    dl->AddRectFilled(a, b, sel ? kRectFillSel : kRectFill);
    dl->AddRect(a, b, kHot, 0.0f, 0, sel ? 2.0f : 1.0f);  // .selected -> heavier accent stroke

    // centered label (tsx:213-215) — s.label ?? `src {i+1}`: NULLISH coalescing, so an
    // empty-string label renders BLANK (web behavior; the truthy test is only for
    // duplicate/junction). N7 review MINOR fix.
    const std::string label =
        s.label.has_value() ? *s.label : ("src " + std::to_string(i + 1));
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
    const ImVec2 mid = toScreen(sx + sw / 2.0, sy + sd / 2.0);
    dl->AddText(ImVec2(mid.x - ts.x * 0.5f, mid.y - ts.y * 0.5f), kText32, label.c_str());

    // resize grip (2×2 mm), fill --accent.
    const ImVec2 g0 = toScreen(sx + sw - 1.0, sy - 1.0);
    const ImVec2 g1 = toScreen(sx + sw + 1.0, sy + 1.0);
    dl->AddRectFilled(g0, g1, kAccent32);
  }
  // advance the ImGui cursor past the canvas (InvisibleButton left it mid-canvas).
  ImGui::SetCursorScreenPos(ImVec2(canvasOrigin.x, canvasOrigin.y + availH + 8.0f));

  // ============================================================================
  // Preset row (tsx:233-263)
  // ============================================================================
  const std::vector<cryo::plate::LoadPreset>& presets = cryo::plate::loadPresets();
  {
    const char* preview = "Preset…";
    for (const cryo::plate::LoadPreset& p : presets) {
      if (p.id == lm.presetId) preview = p.name.c_str();
    }
    ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - 220.0f));
    if (ImGui::BeginCombo("##lm_preset", preview)) {
      if (ImGui::Selectable("Preset…", lm.presetId.empty())) lm.presetId.clear();
      for (const cryo::plate::LoadPreset& p : presets) {
        const bool selected = (p.id == lm.presetId);
        if (ImGui::Selectable(p.name.c_str(), selected)) lm.presetId = p.id;
        if (ImGui::IsItemHovered() && !p.description.empty())
          ImGui::SetTooltip("%s", p.description.c_str());
      }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    // Preset total power (NumberField.tsx: digits 0, min 1, max 100000, suffix "W"). Fixed
    // input width so Apply keeps fitting on the row (N7 gate fix — the fill-width default
    // pushed it past the column edge).
    std::optional<double> committed = plateNumberField("##lm_preset_pw", lm.presetPower, 0, 1.0,
                                                       100000.0, "W", false, 110.0f);
    if (committed.has_value()) lm.presetPower = *committed;
    ImGui::SameLine();
    const bool canApply = !lm.presetId.empty();
    ImGui::BeginDisabled(!canApply);
    if (ImGui::Button("Apply")) {
      std::optional<ca::PresetApplication> res =
          ca::applyPreset(lm.presetId, lm.presetPower, plateW, plateD);
      if (res.has_value()) {
        ca::applyLoadSources(st, res->sources);
        lm.presetWarn = res->warn;  // clears (nullopt) when the preset fits — tsx:161-165
        lm.selected.reset();
        sources = st.plate.load.sources;
      }
    }
    ImGui::EndDisabled();
  }
  if (presets.empty()) textColored(kMuted, "No presets available (plate engine not loaded).");
  if (lm.presetWarn.has_value()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f));
    ImGui::TextWrapped("%s", lm.presetWarn->c_str());
    ImGui::PopStyleColor();
  }

  // ============================================================================
  // Source list (tsx:265-320)
  // ============================================================================
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const HeatSourceRect& s = sources[i];
    ImGui::PushID(static_cast<int>(i));

    // label input (controlled: value = s.label ?? '', placeholder `src {i+1}`).
    char buf[128];
    const std::string cur = s.label.value_or("");
    std::snprintf(buf, sizeof(buf), "%s", cur.c_str());
    const std::string hint = "src " + std::to_string(i + 1);
    ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - 210.0f));
    if (ImGui::InputTextWithHint("##lm_label", hint.c_str(), buf, sizeof(buf))) {
      std::vector<HeatSourceRect> next = sources;
      next[i].label = std::string(buf);
      ca::applyLoadSources(st, next);
      sources = st.plate.load.sources;
    }
    if (ImGui::IsItemActivated()) lm.selected = static_cast<int>(i);

    // power NumberField (digits 1, min 0, max 100000, suffix "W"). Fixed input width so
    // dup/× keep fitting on the row (N7 gate fix).
    ImGui::SameLine();
    std::optional<double> pw =
        plateNumberField("##lm_power", s.power, 1, 0.0, 100000.0, "W", false, 108.0f);
    if (pw.has_value()) {
      std::vector<HeatSourceRect> next = sources;
      next[i].power = *pw;
      ca::applyLoadSources(st, next);
      sources = st.plate.load.sources;
    }

    // dup / remove (tsx:289-312).
    ImGui::SameLine();
    if (ImGui::SmallButton("dup")) {
      const std::size_t newIdx = sources.size();  // duplicate appends -> select the new last
      ca::applyLoadSources(st, ca::withDuplicatedSource(sources, static_cast<int>(i), plateW,
                                                        plateD));
      lm.selected = static_cast<int>(newIdx);
      sources = st.plate.load.sources;
      ImGui::PopID();
      continue;  // indices shifted intent: reflect on next frame (matches web re-render)
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("×")) {
      std::vector<HeatSourceRect> next;
      next.reserve(sources.size() - 1);
      for (std::size_t j = 0; j < sources.size(); ++j)
        if (j != i) next.push_back(sources[j]);
      ca::applyLoadSources(st, next);
      lm.selected.reset();
      sources = st.plate.load.sources;
      ImGui::PopID();
      continue;
    }

    // meta line: "{w} × {d} @ ({x}, {y}) — {flux} W/cm²".
    const std::string meta = ca::fmtMm(s.w, 1) + " × " + ca::fmtMm(s.d, 1) + " @ (" +
                             ca::fmtMm(s.x, 1) + ", " + ca::fmtMm(s.y, 1) + ") — " +
                             ca::fmt(ca::fluxWcm2(s), 1) + " W/cm²";
    textColored(kMuted, meta.c_str());
    ImGui::PopID();
  }
  if (sources.empty()) textColored(kMuted, "No heat sources — add one below.");

  // ============================================================================
  // Footer (tsx:322-327)
  // ============================================================================
  if (ImGui::Button("+ Add source")) {
    const std::size_t newIdx = sources.size();  // append -> select the new last index
    ca::applyLoadSources(st, ca::withAddedSource(sources, plateW, plateD));
    lm.selected = static_cast<int>(newIdx);
    sources = st.plate.load.sources;
  }
  ImGui::SameLine();
  const std::string totalStr = "Total: " + ca::fmtQ(ca::totalPower(sources));
  textColored(kText, totalStr.c_str());
}

}  // namespace cryostudio::ui
