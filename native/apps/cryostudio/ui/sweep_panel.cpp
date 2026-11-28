// ============================================================================================
// ui/sweep_panel.cpp — the Sweep window; drawing only (see sweep_panel.hpp).
// ============================================================================================
#include "sweep_panel.hpp"

#include <imgui.h>

#include <cstdio>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "ui_scale.hpp"

namespace cryostudio::ui {

namespace {

constexpr ImVec4 kMuted{0x9a / 255.0f, 0xa3 / 255.0f, 0xad / 255.0f, 1.0f};
constexpr ImVec4 kWarn{0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f};
constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f};

void drawForm(const cryo::app::AppState& app, bool sweepRunning, SweepWindowState& state,
              const SweepWindowActions& actions) {
  SweepForm& form = state.form;
  const SweepTarget target = sweepFieldTarget(form.field);

  // Target, then the field of that target.
  int targetIndex = target == SweepTarget::Plate ? 0 : 1;
  ImGui::BeginDisabled(sweepRunning);
  if (ImGui::RadioButton("Plate Lab input", &targetIndex, 0) && target != SweepTarget::Plate)
    form = sweepFormForField(app, form, sweepFieldsOf(SweepTarget::Plate).front());
  ImGui::SameLine();
  if (ImGui::RadioButton("Cycle input", &targetIndex, 1) && target != SweepTarget::Cycle)
    form = sweepFormForField(app, form, sweepFieldsOf(SweepTarget::Cycle).front());

  const float fieldWidth = 220.0f * uiScale();
  ImGui::SetNextItemWidth(fieldWidth);
  if (ImGui::BeginCombo("Input", sweepFieldLabel(form.field))) {
    for (SweepField f : sweepFieldsOf(sweepFieldTarget(form.field))) {
      if (ImGui::Selectable(sweepFieldLabel(f), f == form.field) && f != form.field)
        form = sweepFormForField(app, form, f);
    }
    ImGui::EndCombo();
  }

  if (sweepFieldTarget(form.field) == SweepTarget::Cycle) {
    const std::vector<SweepNodeChoice> nodes = sweepNodeChoices(app, form.field);
    std::string current = form.nodeId.empty() ? std::string("(none)") : form.nodeId;
    for (const SweepNodeChoice& c : nodes)
      if (c.id == form.nodeId) current = c.label;
    ImGui::SetNextItemWidth(fieldWidth);
    if (ImGui::BeginCombo("Node", current.c_str())) {
      for (const SweepNodeChoice& c : nodes) {
        if (ImGui::Selectable(c.label.c_str(), c.id == form.nodeId) && c.id != form.nodeId) {
          SweepForm moved = form;
          moved.nodeId = c.id;
          form = sweepFormForField(app, moved, form.field);
        }
      }
      ImGui::EndCombo();
    }
  }

  const std::string unit = sweepFieldScreenUnit(form.field);
  const float numberWidth = 120.0f * uiScale();
  ImGui::SetNextItemWidth(numberWidth);
  ImGui::InputDouble(("From (" + unit + ")").c_str(), &form.from, 0.0, 0.0, "%.6g");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(numberWidth);
  ImGui::InputDouble(("To (" + unit + ")").c_str(), &form.to, 0.0, 0.0, "%.6g");
  ImGui::SetNextItemWidth(numberWidth);
  ImGui::InputInt("Points", &form.points);
  ImGui::EndDisabled();

  const std::string heldFixed = sweepCycleHeldFixedNote(app, form.field);
  if (!heldFixed.empty()) ImGui::TextColored(kMuted, "%s", heldFixed.c_str());

  // The refusal is read through the cache: a plate field's check lowers the plate (and runs the
  // void check of a generated plate), so it runs only after an edit, never every frame.
  const std::optional<std::string>& refusal =
      sweepRunning ? std::optional<std::string>() : state.refusals.get(app, form);
  const SweepFormVerdict verdict = sweepFormVerdict(
      form, sweepRunning, app.engineCoordinator.active.has_value(), refusal);
  ImGui::BeginDisabled(!verdict.canRun);
  if (ImGui::Button("Run sweep") && verdict.canRun && actions.run)
    actions.run(sweepPlanFromForm(form));
  ImGui::EndDisabled();
  if (!verdict.message.empty()) {
    ImGui::SameLine();
    ImGui::TextColored(refusal.has_value() ? kWarn : kMuted, "%s", verdict.message.c_str());
  }
  if (!state.runRefusal.empty()) ImGui::TextColored(kDanger, "%s", state.runRefusal.c_str());
}

void drawStatus(const SweepRunner& sweep, const SweepWindowActions& actions) {
  const SweepStatusView status = sweepStatusView(sweep);
  ImGui::TextUnformatted(status.headline.c_str());
  if (status.showCancel) {
    const SweepCancelText cancel = sweepCancelText(sweep.target());
    ImGui::SameLine();
    if (ImGui::Button(cancel.label.c_str()) && actions.cancel) actions.cancel();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", cancel.tooltip.c_str());
  }
  if (!status.detail.empty()) ImGui::TextColored(kWarn, "%s", status.detail.c_str());
  if (status.noEffect) ImGui::TextColored(kWarn, "%s", sweepNoEffectText());
}

void drawTable(const SweepTable& table) {
  const int columns = 3 + static_cast<int>(table.columns.size());
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY |
                                ImGuiTableFlags_SizingFixedFit;
  const float height = 180.0f * uiScale();
  if (!ImGui::BeginTable("sweep-table", columns, flags, ImVec2(0, height))) return;
  ImGui::TableSetupScrollFreeze(2, 1);
  ImGui::TableSetupColumn("#");
  ImGui::TableSetupColumn(table.valueHeader.c_str());
  ImGui::TableSetupColumn("Status");
  for (const SweepTableColumn& c : table.columns) ImGui::TableSetupColumn(c.header.c_str());
  ImGui::TableHeadersRow();
  for (const SweepTableRow& row : table.rows) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(row.point.c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(row.value.c_str());
    ImGui::TableNextColumn();
    if (row.error) ImGui::TextColored(kDanger, "%s", row.status.c_str());
    else if (row.status == "ok") ImGui::TextUnformatted(row.status.c_str());
    else ImGui::TextColored(kMuted, "%s", row.status.c_str());
    for (const std::string& cell : row.cells) {
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cell.c_str());
    }
  }
  ImGui::EndTable();
}

void drawPlot(const SweepPlotSeries& s) {
  const float us = uiScale();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 size(avail.x > 200.0f * us ? avail.x : 200.0f * us, 200.0f * us);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::Dummy(size);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float left = 64.0f * us, bottom = 34.0f * us, top = 8.0f * us, right = 12.0f * us;
  const ImVec2 p0(origin.x + left, origin.y + top);
  const ImVec2 p1(origin.x + size.x - right, origin.y + size.y - bottom);
  const ImU32 frame = ImGui::GetColorU32(ImGuiCol_Border);
  const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
  const ImU32 grid = ImGui::GetColorU32(ImGuiCol_Border, 0.35f);
  const ImU32 line = ImGui::GetColorU32(ImGuiCol_PlotLines);
  dl->AddRect(p0, p1, frame);
  const auto px = [&](double x) {
    return p0.x + static_cast<float>((x - s.xMin) / (s.xMax - s.xMin)) * (p1.x - p0.x);
  };
  const auto py = [&](double y) {
    return p1.y - static_cast<float>((y - s.yMin) / (s.yMax - s.yMin)) * (p1.y - p0.y);
  };
  char buf[32];
  for (double t : s.xTicks) {
    const float x = px(t);
    dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), grid);
    std::snprintf(buf, sizeof(buf), "%g", t);
    dl->AddText(ImVec2(x - ImGui::CalcTextSize(buf).x * 0.5f, p1.y + 2.0f * us), text, buf);
  }
  for (double t : s.yTicks) {
    const float y = py(t);
    dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), grid);
    std::snprintf(buf, sizeof(buf), "%g", t);
    const ImVec2 ts = ImGui::CalcTextSize(buf);
    dl->AddText(ImVec2(p0.x - ts.x - 4.0f * us, y - ts.y * 0.5f), text, buf);
  }
  dl->AddText(ImVec2(p0.x, p1.y + 16.0f * us), text, s.xLabel.c_str());
  std::vector<ImVec2> pts;
  for (std::size_t i = 0; i < s.x.size(); ++i) pts.emplace_back(px(s.x[i]), py(s.y[i]));
  if (pts.size() >= 2)
    dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), line, ImDrawFlags_None, 2.0f * us);
  for (const ImVec2& p : pts) dl->AddCircleFilled(p, 3.0f * us, line);
}

}  // namespace

void drawSweepWindow(const cryo::app::AppState& app, const std::optional<SweepRunner>& sweep,
                     SweepWindowState& state, const SweepWindowActions& actions) {
  if (!state.open) return;
  if (!state.seeded) {
    state.form = sweepFormForField(app, state.form, state.form.field);
    state.seeded = true;
  }
  const float us = uiScale();
  ImGui::SetNextWindowSize(ImVec2(640.0f * us, 620.0f * us), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Sweep", &state.open)) {
    ImGui::End();
    return;
  }
  const bool running = sweep.has_value() && sweep->active();
  drawForm(app, running, state, actions);

  if (sweep.has_value()) {
    ImGui::Separator();
    drawStatus(*sweep, actions);
    const SweepTable table = sweepTable(*sweep);
    drawTable(table);

    // The plot: one metric against the swept value.
    bool known = false;
    for (const SweepTableColumn& c : table.columns) known = known || c.key == state.plotMetric;
    if (!known) state.plotMetric = sweepDefaultPlotMetric(table, sweep->target());
    if (!state.plotMetric.empty()) {
      std::string current = state.plotMetric;
      for (const SweepTableColumn& c : table.columns)
        if (c.key == state.plotMetric) current = c.header;
      ImGui::SetNextItemWidth(220.0f * us);
      if (ImGui::BeginCombo("Plot", current.c_str())) {
        for (const SweepTableColumn& c : table.columns)
          if (ImGui::Selectable(c.header.c_str(), c.key == state.plotMetric))
            state.plotMetric = c.key;
        ImGui::EndCombo();
      }
      drawPlot(sweepPlotSeries(*sweep, state.plotMetric));
    }

    const bool canExport = !running && sweepCsvAvailable(*sweep);
    ImGui::BeginDisabled(!canExport);
    if (ImGui::Button("Export CSV...") && canExport && actions.exportCsv) actions.exportCsv();
    ImGui::EndDisabled();
    if (!canExport && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", running ? "Export when the sweep has finished or was cancelled."
                                      : "No point has settled yet.");
  }
  ImGui::End();
}

}  // namespace cryostudio::ui
