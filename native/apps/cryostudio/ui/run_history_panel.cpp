// ui/run_history_panel.cpp — draws run_history_panel_model's view (E18 2E.4). No policy here:
// the rows, chips, deltas, stale causes and enabled actions come from runHistoryView, and a
// click becomes a RunHistoryAction applied after the table (applyRunHistoryAction).
#include "run_history_panel.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

#include "../run_fingerprint.hpp"
#include "../run_history_session.hpp"
#include "run_history_panel_model.hpp"
#include "ui_scale.hpp"

namespace cryostudio::ui {

namespace {

RunHistoryPanelContext* g_bound = nullptr;

constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};
constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};
constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f};
constexpr ImVec4 kOk{0x43 / 255.0f, 0xd1 / 255.0f, 0x8a / 255.0f, 1.0f};
constexpr ImVec4 kWarn{0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f};
constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f};

ImVec4 toneColor(RunChipTone tone) {
  switch (tone) {
    case RunChipTone::Ok: return kOk;
    case RunChipTone::Warn: return kWarn;
    case RunChipTone::Danger: return kDanger;
    case RunChipTone::Muted: return kMuted;
  }
  return kMuted;
}

ImVec4 deltaColor(RunDeltaSign sign) {
  switch (sign) {
    case RunDeltaSign::Positive: return kWarn;
    case RunDeltaSign::Negative: return kAccent;
    default: return kMuted;
  }
}

void chip(const RunHistoryChip& c) {
  const float us = uiScale();
  const ImVec2 pad(6.0f * us, 1.0f * us);
  const ImVec2 textSize = ImGui::CalcTextSize(c.text.c_str());
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 size(textSize.x + pad.x * 2.0f, textSize.y + pad.y * 2.0f);
  const ImU32 col = ImGui::ColorConvertFloat4ToU32(toneColor(c.tone));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRect(p0, ImVec2(p0.x + size.x, p0.y + size.y), col, size.y * 0.5f);
  dl->AddText(ImVec2(p0.x + pad.x, p0.y + pad.y), col, c.text.c_str());
  ImGui::Dummy(size);
}

void metricsTooltip(const RunHistoryRowView& row) {
  if (!ImGui::BeginItemTooltip()) return;
  if (!row.staleCause.empty()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
    ImGui::TextColored(toneColor(row.chip.tone), "%s", row.staleCause.c_str());
    ImGui::PopTextWrapPos();
  }
  if (!row.ok) ImGui::TextColored(kDanger, "Failed: %s", row.error.c_str());
  for (const RunMetricCell& m : row.all) {
    if (m.delta.has_value())
      ImGui::Text("%s  %s  (\xCE\x94 %s)", m.label.c_str(), m.value.c_str(), m.delta->c_str());
    else
      ImGui::Text("%s  %s", m.label.c_str(), m.value.c_str());
  }
  ImGui::EndTooltip();
}

}  // namespace

RunHistoryPanelBinding::RunHistoryPanelBinding(RunHistoryPanelContext& context)
    : previous_(g_bound) {
  g_bound = &context;
}

RunHistoryPanelBinding::~RunHistoryPanelBinding() { g_bound = previous_; }

void drawRunHistory(const cryo::app::AppState& app, cryo::app::RunKind kind) {
  if (g_bound != nullptr) drawRunHistory(app, kind, *g_bound);
}

void drawRunHistory(const cryo::app::AppState& app, cryo::app::RunKind kind,
                    RunHistoryPanelContext& context) {
  const bool plate = kind == cryo::app::RunKind::Plate;
  RunHistoryPanelState& state = plate ? context.plate : context.cycle;
  const cryo::app::RunHistory& history = context.session.history();

  std::size_t count = 0;
  for (const auto& r : history.records)
    if (r.kind == kind) ++count;

  ImGui::PushID(plate ? "runhistory-plate" : "runhistory-cycle");
  ImGui::Spacing();
  const std::string header = "Run history (" + std::to_string(count) + ")###runhistory";
  if (!ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PopID();
    return;
  }

  // The status of each row is 2E.2's currentRunStatus through the cache: it is computed only
  // while this section is open, and only when the revision pair changed.
  RunFingerprintCache& cache = context.fingerprints;
  const RunStatusOf statusOf = [&app, &cache](const cryo::app::RunRecord& record) {
    return currentRunStatus(record, app, cache);
  };
  const RunHistoryView view = runHistoryView(history, kind, statusOf,
                                             context.session.statusLine(), state.expandedSweeps);

  if (!view.statusLine.empty()) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(kWarn, "%s", view.statusLine.c_str());
    ImGui::PopTextWrapPos();
  }
  if (!view.emptyText.empty()) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(kMuted, "%s", view.emptyText.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopID();
    return;
  }
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextColored(kMuted, "%s", view.baselineNote.c_str());
  ImGui::PopTextWrapPos();

  std::optional<RunHistoryAction> action;
  std::optional<std::string> toggleGroup;

  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX |
                                ImGuiTableFlags_ScrollY;
  const float rowH = ImGui::GetFrameHeightWithSpacing();
  const float height = rowH * static_cast<float>(std::min<std::size_t>(view.rows.size(), 10) + 1);
  if (ImGui::BeginTable("##rows", 7, flags, ImVec2(0.0f, height))) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("#");
    ImGui::TableSetupColumn("Status");
    ImGui::TableSetupColumn("Label");
    ImGui::TableSetupColumn("Time");
    ImGui::TableSetupColumn("Result");
    ImGui::TableSetupColumn("\xCE\x94 baseline");
    ImGui::TableSetupColumn("Actions");
    ImGui::TableHeadersRow();

    for (const RunHistoryRowView& row : view.rows) {
      ImGui::PushID(row.id.c_str());
      ImGui::TableNextRow();

      ImGui::TableSetColumnIndex(0);
      if (row.group) {
        if (ImGui::SmallButton(row.expanded ? "-" : "+")) toggleGroup = row.id;
        ImGui::SameLine();
      }
      ImGui::TextUnformatted(row.index.c_str());

      ImGui::TableSetColumnIndex(1);
      if (row.depth > 0) ImGui::Indent();
      chip(row.chip);
      if (!row.staleCause.empty()) {
        ImGui::SetItemTooltip("%s", row.staleCause.c_str());
      }
      if (row.depth > 0) ImGui::Unindent();

      ImGui::TableSetColumnIndex(2);
      if (state.renamingId == row.id) {
        if (state.focusRename) {
          ImGui::SetKeyboardFocusHere();
          state.focusRename = false;
        }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
        if (ImGui::InputText("##rename", state.renameBuffer, sizeof(state.renameBuffer),
                             ImGuiInputTextFlags_EnterReturnsTrue)) {
          action = RunHistoryAction{RunHistoryActionKind::Rename, row.id, state.renameBuffer, {}};
          state.renamingId.reset();
        } else if (ImGui::IsItemDeactivated() && !ImGui::IsItemActive()) {
          state.renamingId.reset();
        }
      } else {
        const std::string text = (row.baseline ? "\xE2\x97\x86 " : "") + row.label;  // ◆
        ImGui::TextColored(row.labelIsPlaceholder ? kMuted : kText, "%s", text.c_str());
        if (row.baseline) ImGui::SetItemTooltip("Baseline: the \xCE\x94 column is against this run.");
      }

      ImGui::TableSetColumnIndex(3);
      ImGui::TextColored(kMuted, "%s", row.time.c_str());

      ImGui::TableSetColumnIndex(4);
      if (!row.group) {
        if (!row.ok) {
          ImGui::TextColored(kDanger, "failed");
        } else {
          std::string text;
          for (const RunMetricCell& m : row.headline) {
            if (!text.empty()) text += "  ";
            text += m.label + " " + m.value;
          }
          ImGui::TextUnformatted(text.c_str());
        }
        metricsTooltip(row);
      }

      ImGui::TableSetColumnIndex(5);
      if (!row.group) {
        if (row.baseline) {
          ImGui::TextColored(kMuted, "baseline");
        } else {
          bool any = false;
          for (const RunMetricCell& m : row.headline) {
            if (!m.delta.has_value()) continue;
            if (any) ImGui::SameLine();
            ImGui::TextColored(deltaColor(m.sign), "%s %s", m.label.c_str(), m.delta->c_str());
            any = true;
          }
          if (!any) ImGui::TextColored(kMuted, "\xE2\x80\x94");
        }
      }

      ImGui::TableSetColumnIndex(6);
      if (state.confirmDeleteId == row.id) {
        ImGui::TextColored(kDanger, row.group ? "Delete all points?" : "Delete?");
        ImGui::SameLine();
        if (ImGui::SmallButton("Yes")) {
          if (row.group)
            action = RunHistoryAction{RunHistoryActionKind::RemoveGroup, row.id, {}, row.memberIds};
          else
            action = RunHistoryAction{RunHistoryActionKind::Remove, row.id, {}, {}};
          state.confirmDeleteId.reset();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("No")) state.confirmDeleteId.reset();
      } else {
        if (row.actions.pin) {
          if (ImGui::SmallButton("Pin")) action = RunHistoryAction{RunHistoryActionKind::Pin, row.id, {}, {}};
          ImGui::SetItemTooltip("Make this run the baseline for the \xCE\x94 column.");
          ImGui::SameLine();
        }
        if (row.actions.unpin) {
          if (ImGui::SmallButton("Unpin")) action = RunHistoryAction{RunHistoryActionKind::Unpin, row.id, {}, {}};
          ImGui::SameLine();
        }
        if (row.actions.rename) {
          if (ImGui::SmallButton("Rename")) {
            state.renamingId = row.id;
            state.focusRename = true;
            const std::string current = runLabelEditPrefill(
                row.labelIsPlaceholder ? std::string() : row.label, sizeof(state.renameBuffer));
            std::snprintf(state.renameBuffer, sizeof(state.renameBuffer), "%s", current.c_str());
          }
          ImGui::SameLine();
        }
        if (row.actions.remove && ImGui::SmallButton("Delete")) state.confirmDeleteId = row.id;
        if (row.actions.remove)
          ImGui::SetItemTooltip("Deletes the row from the run history file. Edit > Undo does not "
                                "bring it back.");
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  if (toggleGroup.has_value()) {
    if (!state.expandedSweeps.erase(*toggleGroup)) state.expandedSweeps.insert(*toggleGroup);
  }
  if (action.has_value()) (void)applyRunHistoryAction(context.session, *action);
  ImGui::PopID();
}

}  // namespace cryostudio::ui
