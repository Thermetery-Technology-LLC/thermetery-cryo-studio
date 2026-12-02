// ============================================================================================
// ui/transient/transient_results.cpp — Surface 5: transient results section (NATIVE-ONLY). Peak
// T_j (+ source, + when), time-to-limit, time-above-limit, timeToCHF, energy ledger, march
// metadata. Formatting from the transient_results_model (own view-model); rows rendered with the
// shared plate_panel_detail::resRow idiom. See transient_panels.hpp.
// ============================================================================================
#include "ui/transient/transient_panels.hpp"

#include <imgui.h>

#include "ui/platelab/plate_panel_widgets.hpp"

namespace cryostudio::ui {

namespace {
namespace panel = plate_panel_detail;

ImVec4 toneColor(TransientTone tone) {
  switch (tone) {
    case TransientTone::Hot: return panel::kHot;
    case TransientTone::Ok: return panel::kOk;
    case TransientTone::Warning: return panel::kWarn;
    case TransientTone::Critical: return panel::kDanger;
    case TransientTone::Default: return panel::kText;
  }
  return panel::kText;
}
}  // namespace

void drawTransientResultsSection(const TransientLiveData& live,
                                 const TransientController& controller) {
  ImGui::PushStyleColor(ImGuiCol_Text, panel::kText);
  ImGui::TextUnformatted("Transient results");
  ImGui::PopStyleColor();

  // [QW-3] stale marker (the cycle's asterisk idiom): the rows below describe a march whose
  // inputs have since been edited.
  if (live.stale) {
    panel::warnText(
        "stale* \xE2\x80\x94 profile/spec/plate inputs changed since this march; run again.");
  }

  // E9α seam 2e: an honest refusal (ok=false — TRANSIENT_UNSUPPORTED_MODE / MATERIAL_INCAPABLE /
  // BAD_SPEC / …) must be SHOWN, never a silent nothing. Render it above everything else.
  if (live.error.has_value()) {
    ImGui::PushStyleColor(ImGuiCol_Text, panel::kDanger);
    if (live.summary) ImGui::TextWrapped("March stopped. Showing completed steps. %s", live.error->c_str());
    else ImGui::TextWrapped("March refused: %s", live.error->c_str());
    ImGui::PopStyleColor();
  }
  for (const std::string& w : live.warningLines) panel::warnText(w);

  if (live.summary == nullptr) {
    if (live.running) {
      panel::hintText("Marching\xE2\x80\xA6 results appear when the run completes.");
    } else if (!live.error.has_value()) {
      panel::hintText("Run a transient march to see peak T_j, time-to-limit, and the energy "
                      "ledger.");
    }
    // [QW-4] the retained previous march stays on screen while the next one runs (or after a
    // refusal) — the compare loop must not lose its reference point.
    if (live.previousSummary != nullptr) {
      panel::hintText("Last march: " + previousMarchLine(*live.previousSummary));
    }
    return;
  }

  const std::vector<TransientResultRow> rows = presentTransientResults(*live.summary);
  if (ImGui::BeginTable("##transient-res", 2, ImGuiTableFlags_SizingStretchProp)) {
    for (const TransientResultRow& r : rows) {
      panel::resRow(r.label, r.value, toneColor(r.tone),
                    r.tooltip.has_value() ? r.tooltip->c_str() : nullptr);
      // [QW-9] visible caveat caption under the row (muted, wrapped across the value column).
      if (r.caption.has_value()) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TableNextColumn();
        panel::styledWrapped(*r.caption, panel::kMuted);
      }
    }
    ImGui::EndTable();
  }

  // [QW-4] one previous-run line under the current rows — run N vs N-1 without a screenshot.
  if (live.previousSummary != nullptr) {
    panel::hintText("Last march: " + previousMarchLine(*live.previousSummary));
  }

  // [QW-5] the march series leaves the app as data, not a screenshot (the only CSV affordance
  // used to be profile IMPORT).
  if (controller.exportCsv && !live.timeS.empty()) {
    if (ImGui::Button("Export CSV\xE2\x80\xA6")) controller.exportCsv();
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip(
          "Save the march series as CSV: t, T_max, per-source T_j (\xC2\xB0" "C), pool state when "
          "dynamic (SI units), \xCE\xB3 film fraction when enabled, with the export stamp "
          "(full precision).");
    }
  }
}

}  // namespace cryostudio::ui
