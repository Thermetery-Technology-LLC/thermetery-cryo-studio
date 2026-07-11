// ============================================================================================
// ui/results_view.cpp — N5.3 Results view. Port of src/ui/results/{ResultsView,StatePointTable,
// EnergyBalanceCard,WarningsPanel}.tsx (see results_view.hpp for the contract).
//
// Three top-level data states, exactly the web's switch: empty (cycleResult == nullptr) / error
// (!result->ok) / full dashboard. Reads app.cycleResult/cycleStale/domes/compileErrors; the only
// mutation performed is app.setView(Builder) from the empty state's "Open builder" button.
// ============================================================================================
#include "results_view.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/units.hpp"
#include "cryo/types.hpp"
#include "ph_diagram.hpp"
#include "ui_scale.hpp"

namespace cryostudio::ui {

namespace {

// src/index.css :root theme values (hex-verbatim — the SOLE definer of the CSS custom
// properties; the var(--X, <fallback>) hexes inside results.css are dead fallbacks that never
// apply). Matches ui/status_bar.cpp / ui/top_bar.cpp / ui/ph_diagram.cpp. [F] gate fix N5.3.
constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};    // --text
constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};  // --muted
constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f}; // --accent
constexpr ImVec4 kOk{0x43 / 255.0f, 0xd1 / 255.0f, 0x8a / 255.0f, 1.0f};     // --ok
constexpr ImVec4 kWarn{0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f};   // --warn
constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f}; // --danger
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);                  // --border

ImU32 withAlpha(ImVec4 col, float alpha) {
  col.w *= alpha;
  return ImGui::ColorConvertFloat4ToU32(col);
}

// rv-card: a bordered group. ImGui child auto-sizing needs a fixed height up front, which we
// don't know for variable content, so a plain BeginGroup/EndGroup + a manual AddRect border
// around the resulting item rect stands in for the CSS card look.
void beginCardGroup() { ImGui::BeginGroup(); }

void endCardGroup() {
  ImGui::EndGroup();
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  ImGui::GetWindowDrawList()->AddRect(min, max, kBorder, 6.0f * uiScale());
}

// rv-card-title: small, bold-ish, uppercase-intent muted label. (No small-caps font wired; the
// color match is the load-bearing part of the port, as elsewhere in this codebase.)
void cardTitle(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
}

void fluidChip(const std::string& fluid) {
  ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
  ImGui::PushStyleColor(ImGuiCol_Border, kAccent);
  ImGui::PushStyleColor(ImGuiCol_Button, withAlpha(kAccent, 0.08f));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 999.0f);
  ImGui::SmallButton(fluid.c_str());
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(3);
}

// .rv-section-title is a plain uppercase-intent heading — no horizontal rule in the web CSS.
void sectionTitle(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
}

// ---------------------------------------------------------------------------
// helpers (ResultsView.tsx)
// ---------------------------------------------------------------------------

std::vector<std::string> stageLabels(const cryo::SystemResult& result) {
  std::vector<std::string> labels;
  if (result.loops.size() == 2) {
    labels = {"Low stage", "High stage"};
    return labels;
  }
  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    if (result.loops.size() > 1) {
      labels.push_back("Loop " + std::to_string(i + 1));
    } else {
      labels.push_back("Loop");
    }
  }
  return labels;
}

struct TaggedWarning {
  cryo::SimWarning warning;
  std::string source;
};

std::vector<TaggedWarning> collectWarnings(const cryo::SystemResult& result) {
  const std::vector<std::string> labels = stageLabels(result);
  std::vector<TaggedWarning> tagged;
  for (const cryo::SimWarning& w : result.warnings) {
    tagged.push_back(TaggedWarning{w, "System"});
  }
  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    const cryo::LoopResult& loop = result.loops[i];
    const std::string label = i < labels.size() ? labels[i] : loop.loopId;
    for (const cryo::SimWarning& w : loop.warnings) {
      tagged.push_back(TaggedWarning{w, label + " (" + loop.refrigerant + ")"});
    }
  }
  return tagged;
}

// dischargeClass: '' | 'rv-warn-t' | 'rv-danger-t' as an optional color (nullopt = default text).
std::optional<ImVec4> dischargeClass(double dischargeT) {
  const double tC = cryo::app::toC(dischargeT);
  if (!std::isfinite(tC)) return std::nullopt;
  if (tC > 135.0) return kDanger;
  if (tC > 110.0) return kWarn;
  return std::nullopt;
}

double totalCompressorPower(const cryo::SystemResult& result) {
  double acc = 0.0;
  for (const cryo::LoopResult& l : result.loops) {
    if (std::isfinite(l.Wcomp)) acc += l.Wcomp;
  }
  return acc;
}

// ---------------------------------------------------------------------------
// small presentational pieces
// ---------------------------------------------------------------------------

void kpi(const char* label, const std::string& value, const char* sub) {
  beginCardGroup();
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(label);
  ImGui::PopStyleColor();
  ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
  ImGui::TextUnformatted(value.c_str());
  ImGui::PopStyleColor();
  if (sub != nullptr) {
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextUnformatted(sub);
    ImGui::PopStyleColor();
  }
  endCardGroup();
}

// StatRow: rv-stat-grid is a 2-col (label muted / value right-aligned) layout; approximated with
// a 2-column borderless table so values line up across rows.
void statRow(const char* label, const std::string& value, std::optional<ImVec4> valueColor = std::nullopt) {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(label);
  ImGui::PopStyleColor();
  ImGui::TableNextColumn();
  const float w = ImGui::CalcTextSize(value.c_str()).x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - w);
  ImGui::PushStyleColor(ImGuiCol_Text, valueColor.value_or(kText));
  ImGui::TextUnformatted(value.c_str());
  ImGui::PopStyleColor();
}

void loopCard(const cryo::LoopResult& loop, const std::string& title) {
  beginCardGroup();
  cardTitle(title.c_str());
  ImGui::SameLine();
  fluidChip(loop.refrigerant);

  // Bounded width ≈ the web's .rv-loop-card grid column, so the right-aligned values sit next
  // to their labels instead of at the far window edge ([F] gate fix N5.3).
  if (ImGui::BeginTable(("##stats" + loop.loopId).c_str(), 2, ImGuiTableFlags_SizingStretchProp,
                        ImVec2(460.0f * uiScale(), 0.0f))) {
    statRow("Te / Tc \xE2\x80\x94 evap/cond (dew)",
            cryo::app::fmtT(loop.Te) + " / " + cryo::app::fmtT(loop.Tc));
    statRow("Pe / Pc", cryo::app::fmtP(loop.Pe) + " / " + cryo::app::fmtP(loop.Pc));
    statRow("Mass flow", cryo::app::fmtMdot(loop.massFlow));
    statRow("Pressure ratio", cryo::app::fmt(loop.pressureRatio, 2));
    statRow("Discharge temp", cryo::app::fmtT(loop.dischargeT), dischargeClass(loop.dischargeT));
    statRow("Superheat / Subcool",
            cryo::app::fmt(loop.suctionSuperheat, 1) + " K / " + cryo::app::fmt(loop.subcooling, 1) + " K");
    statRow("Loop COP", cryo::app::fmtCOP(loop.COP));
    ImGui::EndTable();
  }
  endCardGroup();
}

void compileErrorList(const std::vector<std::string>& errors) {
  for (const std::string& e : errors) {
    ImGui::BulletText("%s", e.c_str());
  }
}

void staleBanner() {
  beginCardGroup();
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::TextWrapped("Design changed since this solve \xE2\x80\x94 these results are stale; hit Run to refresh them.");
  ImGui::PopStyleColor();
  endCardGroup();
}

// ---------------------------------------------------------------------------
// StatePointTable.tsx
// ---------------------------------------------------------------------------

void statePointTable(const std::vector<cryo::StatePoint>& points) {
  const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                 ImGuiTableFlags_SizingStretchProp;
  if (!ImGui::BeginTable("##statepoints", 8, flags)) return;

  ImGui::TableSetupColumn("Pt", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableSetupColumn("P (bar)", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("T (\xC2\xB0" "C)", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("h (kJ/kg)", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("s (kJ/kg\xC2\xB7K)", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("\xCF\x81 (kg/m\xC2\xB3)", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("x (\xE2\x80\x94)", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableHeadersRow();

  for (const cryo::StatePoint& p : points) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(p.id.c_str());
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextUnformatted(p.label.c_str());
    ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(cryo::app::fmt(cryo::app::toBar(p.P), 2).c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(cryo::app::fmt(cryo::app::toC(p.T), 1).c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(cryo::app::fmt(cryo::app::toKJkg(p.h), 1).c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(cryo::app::fmt(cryo::app::toKJkg(p.s), 3).c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(cryo::app::fmt(p.rho, 1).c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(p.quality.has_value() ? cryo::app::fmt(*p.quality, 3).c_str() : "\xE2\x80\x94");
  }
  if (points.empty()) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextUnformatted("No state points reported");
    ImGui::PopStyleColor();
    for (int col = 1; col < 8; ++col) ImGui::TableNextColumn();
  }
  ImGui::EndTable();
}

// ---------------------------------------------------------------------------
// EnergyBalanceCard.tsx
// ---------------------------------------------------------------------------

double gasWork(const cryo::LoopResult& loop) {
  std::optional<double> h1;
  std::optional<double> h2;
  for (const cryo::StatePoint& p : loop.statePoints) {
    if (p.id == "1") h1 = p.h;
    if (p.id == "2") h2 = p.h;
  }
  if (h1.has_value() && h2.has_value() && std::isfinite(*h1) && std::isfinite(*h2)) {
    return loop.massFlow * (*h2 - *h1);
  }
  return loop.Qcond - loop.Qevap;
}

ImVec4 closureClass(double pctAbs) {
  if (!std::isfinite(pctAbs)) return kMuted;
  if (pctAbs <= 0.5) return kOk;
  if (pctAbs <= 2.0) return kWarn;
  return kDanger;
}

std::string fmtResidual(double r) {
  if (!std::isfinite(r)) return "\xE2\x80\x94";
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2e", r);
  // JS toExponential(2) prints a minimum-width exponent ("1.23e-5"); C's %.2e zero-pads it
  // ("1.23e-05"). Strip leading exponent zeros to byte-match the web ([F] gate fix N5.3).
  std::string s = buf;
  const std::size_t e = s.find('e');
  if (e != std::string::npos && e + 2 < s.size()) {
    std::size_t d = e + 2;  // first digit after the exponent sign
    std::size_t nz = d;
    while (nz + 1 < s.size() && s[nz] == '0') ++nz;
    if (nz > d) s.erase(d, nz - d);
  }
  return s;
}

void energyBalanceCard(const cryo::SystemResult& result, const std::vector<std::string>& labels) {
  beginCardGroup();
  cardTitle("Energy balance");

  const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                 ImGuiTableFlags_SizingStretchProp;
  if (ImGui::BeginTable("##energybalance", 7, flags)) {
    ImGui::TableSetupColumn("Loop", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Q\xCC\x87 evap", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("\xE1\xBA\x86 shaft", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("\xE1\xBA\x86 gas", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Q\xCC\x87 evap + \xE1\xBA\x86 gas", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Q\xCC\x87 cond", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Closure", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();

    for (std::size_t i = 0; i < result.loops.size(); ++i) {
      const cryo::LoopResult& loop = result.loops[i];
      const std::string label = i < labels.size() ? labels[i] : loop.loopId;
      const double Wgas = gasWork(loop);
      const double lhs = loop.Qevap + Wgas;
      double closurePct = std::numeric_limits<double>::quiet_NaN();
      if (loop.Qcond != 0.0 && std::isfinite(loop.Qcond)) {
        closurePct = ((lhs - loop.Qcond) / std::abs(loop.Qcond)) * 100.0;
      }

      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
      ImGui::TextUnformatted(label.c_str());
      ImGui::PopStyleColor();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmtQ(loop.Qevap).c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmtQ(loop.Wcomp).c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmtQ(Wgas).c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmtQ(lhs).c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cryo::app::fmtQ(loop.Qcond).c_str());
      ImGui::TableNextColumn();
      const std::string closureText =
          std::isfinite(closurePct) ? cryo::app::fmt(closurePct, 2) + " %" : "\xE2\x80\x94";
      ImGui::PushStyleColor(ImGuiCol_Text, closureClass(std::abs(closurePct)));
      ImGui::TextUnformatted(closureText.c_str());
      ImGui::PopStyleColor();
    }
    ImGui::EndTable();
  }

  if (result.cascadeQ.has_value()) {
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextWrapped("Cascade HX transfer: %s (low-stage Q\xCC\x87" "cond \xE2\x86\x92 high-stage Q\xCC\x87" "evap)",
                        cryo::app::fmtQ(*result.cascadeQ).c_str());
    ImGui::PopStyleColor();
  }
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextWrapped("Solver: %s iterations \xC2\xB7 residual %s",
                      cryo::app::fmt(static_cast<double>(result.iterations), 0).c_str(),
                      fmtResidual(result.residual).c_str());
  ImGui::PopStyleColor();

  endCardGroup();
}

// ---------------------------------------------------------------------------
// WarningsPanel.tsx
// ---------------------------------------------------------------------------

const char* severityTitle(cryo::WarningSeverity s) {
  switch (s) {
    case cryo::WarningSeverity::Critical: return "Critical";
    case cryo::WarningSeverity::Warning: return "Warnings";
    case cryo::WarningSeverity::Info: return "Info";
  }
  return "Info";
}

ImVec4 severityGroupColor(cryo::WarningSeverity s) {
  switch (s) {
    case cryo::WarningSeverity::Critical: return kDanger;
    case cryo::WarningSeverity::Warning: return kWarn;
    case cryo::WarningSeverity::Info: return kMuted;
  }
  return kMuted;
}

// SeverityIcon: colored circular badge, '!' for critical/warning, 'i' for info.
void severityIcon(cryo::WarningSeverity s) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float d = ImGui::GetTextLineHeight();
  const float r = d * 0.5f;
  const ImVec2 center(p.x + r, p.y + r);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  switch (s) {
    case cryo::WarningSeverity::Critical:
      dl->AddCircleFilled(center, r, withAlpha(kDanger, 1.0f));
      break;
    case cryo::WarningSeverity::Warning:
      dl->AddCircleFilled(center, r, withAlpha(kWarn, 1.0f));
      break;
    case cryo::WarningSeverity::Info:
      dl->AddCircle(center, r, withAlpha(kMuted, 1.0f));
      break;
  }
  const char* glyph = (s == cryo::WarningSeverity::Info) ? "i" : "!";
  const ImVec2 textSize = ImGui::CalcTextSize(glyph);
  // Badge glyph on the filled badge is the page background --bg (index.css :root #0b0f14).
  ImU32 glyphColor = (s == cryo::WarningSeverity::Info) ? withAlpha(kMuted, 1.0f)
                                                         : IM_COL32(0x0b, 0x0f, 0x14, 255);
  dl->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f), glyphColor, glyph);
  ImGui::Dummy(ImVec2(d, d));
}

void warningsPanel(const std::vector<TaggedWarning>& warnings) {
  beginCardGroup();
  cardTitle("Warnings");

  if (warnings.empty()) {
    // Web: a green rv-sev-ok badge glyph + plain text ("✓ No warnings").
    ImGui::PushStyleColor(ImGuiCol_Text, kOk);
    ImGui::TextUnformatted("\xE2\x9C\x93");
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextUnformatted("No warnings");
  } else {
    static constexpr cryo::WarningSeverity kOrder[] = {
        cryo::WarningSeverity::Critical, cryo::WarningSeverity::Warning, cryo::WarningSeverity::Info};
    for (cryo::WarningSeverity sev : kOrder) {
      std::vector<const TaggedWarning*> group;
      for (const TaggedWarning& w : warnings) {
        if (w.warning.severity == sev) group.push_back(&w);
      }
      if (group.empty()) continue;

      ImGui::PushStyleColor(ImGuiCol_Text, severityGroupColor(sev));
      ImGui::Text("%s (%zu)", severityTitle(sev), group.size());
      ImGui::PopStyleColor();

      for (const TaggedWarning* w : group) {
        severityIcon(sev);
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::PushStyleColor(ImGuiCol_Text, kText);
        ImGui::TextWrapped("%s", w->warning.message.c_str());
        ImGui::PopStyleColor();
        ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
        ImGui::Text("%s \xC2\xB7 %s", w->source.c_str(), w->warning.code.c_str());
        ImGui::PopStyleColor();
        ImGui::EndGroup();
      }
    }
  }

  endCardGroup();
}

// ---------------------------------------------------------------------------
// top-level states
// ---------------------------------------------------------------------------

void drawEmptyState(cryo::app::AppState& app) {
  const std::vector<std::string>& compileErrors = app.compileErrors;

  // Roughly center the empty-state block (rv-empty: margin: auto; max-width: 460px).
  const float avail = ImGui::GetContentRegionAvail().x;
  const float blockWidth = std::min(avail, 460.0f * uiScale());
  const float indent = (avail - blockWidth) * 0.5f;
  if (indent > 0.0f) ImGui::Indent(indent);
  ImGui::Dummy(ImVec2(1.0f, 48.0f * uiScale()));

  ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
  ImGui::SetWindowFontScale(2.0f);
  ImGui::TextUnformatted("\xE2\x9D\x84");  // snowflake glyph (rv-empty-glyph)
  ImGui::SetWindowFontScale(1.0f);
  ImGui::PopStyleColor();

  if (!compileErrors.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, kText);
    ImGui::TextWrapped("System doesn\xE2\x80\x99t compile yet");
    ImGui::PopStyleColor();

    beginCardGroup();
    ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
    ImGui::TextUnformatted("Graph errors");
    ImGui::PopStyleColor();
    compileErrorList(compileErrors);
    endCardGroup();
  } else {
    ImGui::PushStyleColor(ImGuiCol_Text, kText);
    ImGui::TextWrapped("No results yet");
    ImGui::PopStyleColor();

    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextWrapped(
        "Assemble a refrigeration loop in the Builder \xE2\x80\x94 compressor, condenser, "
        "expansion device, evaporator \xE2\x80\x94 then press Run to solve the cycle.");
    ImGui::PopStyleColor();
  }

  ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
  ImGui::PushStyleColor(ImGuiCol_Border, kAccent);
  ImGui::PushStyleColor(ImGuiCol_Button, withAlpha(kAccent, 0.08f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, withAlpha(kAccent, 0.16f));
  if (ImGui::Button("Open builder")) {
    app.setView(cryo::app::AppView::Builder);
  }
  ImGui::PopStyleColor(4);

  if (indent > 0.0f) ImGui::Unindent(indent);
}

void drawErrorState(cryo::app::AppState& app, const cryo::SystemResult& result) {
  if (app.cycleStale) staleBanner();

  beginCardGroup();
  ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
  ImGui::TextUnformatted("Solver failed");
  ImGui::PopStyleColor();
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::TextWrapped("%s", result.error.value_or("Unknown solver error").c_str());
  ImGui::PopStyleColor();
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::Text("Solver: %s iterations \xC2\xB7 residual %s",
              cryo::app::fmt(static_cast<double>(result.iterations), 0).c_str(),
              fmtResidual(result.residual).c_str());
  ImGui::PopStyleColor();
  endCardGroup();

  warningsPanel(collectWarnings(result));
}

void drawFullResults(cryo::app::AppState& app, const cryo::SystemResult& result) {
  const std::vector<std::string> labels = stageLabels(result);
  const bool isCascade = result.loops.size() == 2;

  if (app.cycleStale) staleBanner();

  if (!app.compileErrors.empty()) {
    beginCardGroup();
    ImGui::PushStyleColor(ImGuiCol_Text, kText);
    ImGui::TextWrapped("Current graph doesn\xE2\x80\x99t compile \xE2\x80\x94 showing the last successful run.");
    ImGui::PopStyleColor();
    compileErrorList(app.compileErrors);
    endCardGroup();
  }

  // ---- KPI strip ----
  kpi("Net capacity", cryo::app::fmtQ(result.netCapacity), "cold-end Q\xCC\x87" "evap");
  ImGui::SameLine();
  kpi("System COP", cryo::app::fmtCOP(result.systemCOP), "Q\xCC\x87 / \xCE\xA3\xE1\xBA\x86" "shaft");
  ImGui::SameLine();
  kpi("Compressor power", cryo::app::fmtQ(totalCompressorPower(result)),
      isCascade ? "both stages, shaft" : "shaft");
  if (result.cascadeQ.has_value()) {
    ImGui::SameLine();
    kpi("Cascade HX", cryo::app::fmtQ(*result.cascadeQ), "inter-stage transfer");
  }

  // ---- per-loop summary cards ----
  // Stacked vertically ([F] gate fix N5.3): SameLine-chaining put the second card past the
  // window's right edge because each card's stat table consumes the full remaining line width.
  // The diagram/table cards below already stack; this matches them (content > pixel layout).
  //
  // ID discipline (fix 2026-07-11): every per-loop section scopes its iteration with a
  // SECTION-QUALIFIED PushID. Per-loop items repeat verbatim across iterations (the
  // "##ph_diagram" InvisibleButton, the fluidChip SmallButton whose label IS the refrigerant
  // string), so a cascade produced identical visible-item IDs and tripped ImGui's
  // id-conflict overlay — and a bare index PushID would still collide the fluidChip ACROSS
  // the three sections (same seed, same label). Section prefix + loop index is unique.
  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    const cryo::LoopResult& loop = result.loops[i];
    const std::string title = i < labels.size() ? labels[i] : loop.loopId;
    ImGui::PushID(("loopcard-" + std::to_string(i)).c_str());
    loopCard(loop, title);
    ImGui::PopID();
  }

  // ---- P-h diagrams ----
  sectionTitle("P\xE2\x80\x93h diagrams");
  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    const cryo::LoopResult& loop = result.loops[i];
    const std::string title = i < labels.size() ? labels[i] : loop.loopId;

    std::optional<OtherLoopBand> otherBand;
    if (isCascade) {
      const std::size_t otherIdx = 1 - i;
      const cryo::LoopResult& other = result.loops[otherIdx];
      const std::string otherLabel = otherIdx < labels.size() ? labels[otherIdx] : other.loopId;
      otherBand = OtherLoopBand{otherLabel + " Pe\xE2\x80\x93Pc (" + other.refrigerant + ")",
                                 other.Pe, other.Pc};
    }

    ImGui::PushID(("ph-" + std::to_string(i)).c_str());
    beginCardGroup();
    cardTitle(title.c_str());
    ImGui::SameLine();
    fluidChip(loop.refrigerant);

    const auto it = app.domes.find(loop.refrigerant);
    const cryo::SaturationDome* dome = (it != app.domes.end()) ? &it->second : nullptr;
    drawPhDiagram(loop, dome, otherBand.has_value() ? &*otherBand : nullptr);
    endCardGroup();
    ImGui::PopID();
  }

  // ---- state points ----
  sectionTitle("State points");
  for (std::size_t i = 0; i < result.loops.size(); ++i) {
    const cryo::LoopResult& loop = result.loops[i];
    const std::string title = i < labels.size() ? labels[i] : loop.loopId;
    ImGui::PushID(("statepts-" + std::to_string(i)).c_str());
    beginCardGroup();
    cardTitle(title.c_str());
    ImGui::SameLine();
    fluidChip(loop.refrigerant);
    statePointTable(loop.statePoints);
    endCardGroup();
    ImGui::PopID();
  }

  // ---- energy balance + warnings ----
  energyBalanceCard(result, labels);
  warningsPanel(collectWarnings(result));
}

}  // namespace

void drawResultsView(cryo::app::AppState& app) {
  if (!app.cycleResult) {
    drawEmptyState(app);
    return;
  }
  if (!app.cycleResult->ok) {
    drawErrorState(app, *app.cycleResult);
    return;
  }
  drawFullResults(app, *app.cycleResult);
}

}  // namespace cryostudio::ui
