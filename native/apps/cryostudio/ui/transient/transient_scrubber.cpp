// ============================================================================================
// ui/transient/transient_scrubber.cpp — Surface 4: timeline scrubber (NATIVE-ONLY). A slider over
// the march timeline that drives the field-agnostic viewport: keyframe steps show immediately;
// non-keyframes request a re-march through Lane C's coalescing scrub mailbox (view-model
// coalescing via requestScrubStep/takeScrubRequest → controller.requestScrub) with a subtle
// pending indicator. Breakpoint + peak-Tj steps get tick marks. See transient_panels.hpp.
// ============================================================================================
#include "ui/transient/transient_panels.hpp"

#include <imgui.h>

#include <algorithm>
#include <string>
#include <vector>

#include "cryo/app/units.hpp"
#include "cryo/plate/transient.hpp"  // E9/β: pool-state series (read via live.result)
#include "ui/platelab/plate_panel_widgets.hpp"
#include "ui/ui_scale.hpp"

namespace cryostudio::ui {

namespace {
namespace panel = plate_panel_detail;
namespace ca = cryo::app;
}  // namespace

void drawTransientScrubber(TransientUiState& ui, const TransientController& controller,
                           const TransientLiveData& live) {
  const float us = cryostudio::ui::uiScale();
  TransientScrubberState& sc = ui.scrubber;

  if (live.totalSteps <= 0) {
    panel::hintText("No march to scrub yet — run a transient march above.");
    return;
  }

  // Keep the selection in range as the march length changes between runs.
  sc.selectedStep = std::clamp(sc.selectedStep, 0, live.totalSteps - 1);

  // The field the viewport currently holds arrived for `scrubbedStep`; sync + clear pending.
  if (live.scrubbedStep >= 0) {
    if (live.scrubbedStep == sc.selectedStep) {
      sc.shownStep = live.scrubbedStep;
      sc.remarchInFlight = false;
    }
  }

  // --- slider --------------------------------------------------------------------------------
  ImGui::SetNextItemWidth(-1.0f);
  int step = sc.selectedStep;
  const bool changed = ImGui::SliderInt("##scrub", &step, 0, live.totalSteps - 1, "step %d");
  const ImVec2 sliderMin = ImGui::GetItemRectMin();
  const ImVec2 sliderMax = ImGui::GetItemRectMax();

  if (changed) {
    const ScrubResolution res = resolveScrubStep(step, live.keyframeSteps, live.totalSteps);
    sc.selectedStep = step;
    if (res.kind == ScrubResolutionKind::Keyframe) {
      // The field is in the ring; the shell provides it immediately (scrubbedStep == step).
      sc.remarchInFlight = false;
    } else if (res.kind == ScrubResolutionKind::NeedsRemarch) {
      requestScrubStep(sc, step);  // view-model coalescing (records the latest request)
      sc.remarchInFlight = true;
    }
  }

  // Drain the coalesced request → Lane C's (also coalescing) scrub mailbox.
  if (std::optional<int> req = takeScrubRequest(sc)) {
    if (controller.requestScrub) controller.requestScrub(*req);
  }

  // --- tick marks (breakpoint + peak steps) --------------------------------------------------
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const std::vector<double> ticks = scrubberTickFractions(live.tickSteps, live.totalSteps);
  const float trackW = sliderMax.x - sliderMin.x;
  const float tickY0 = sliderMax.y + 1.0f * us;
  const float tickY1 = sliderMax.y + 6.0f * us;
  for (double f : ticks) {
    const float x = sliderMin.x + static_cast<float>(f) * trackW;
    dl->AddLine(ImVec2(x, tickY0), ImVec2(x, tickY1), IM_COL32(0xf0, 0xb4, 0x29, 255),
                1.0f * us);
  }
  ImGui::Dummy(ImVec2(0.0f, 7.0f * us));  // reserve the tick band

  // --- readout + pending indicator -----------------------------------------------------------
  std::string readout = "step " + std::to_string(sc.selectedStep) + " / " +
                        std::to_string(live.totalSteps - 1);
  if (sc.selectedStep < static_cast<int>(live.timeS.size())) {
    readout += "   \xC2\xB7   t = " +
               ca::fmt(live.timeS[static_cast<std::size_t>(sc.selectedStep)], 2) + " s";
  }
  // [QW-3] the scrubbed timeline belongs to a march whose inputs have since changed.
  if (live.stale) readout += "   \xC2\xB7   stale*";
  panel::mutedText(readout);

  const bool pending = sc.remarchInFlight && sc.shownStep != sc.selectedStep;
  if (pending) {
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.49f, 0.58f, 0.66f, 1.0f));
    ImGui::TextUnformatted("  \xE2\x8B\xAF re-marching\xE2\x80\xA6");  // ⋯ re-marching…
    ImGui::PopStyleColor();
  }

  // --- E9/β pool state AT THE SHOWN STEP (D-E9β-9 scrub coherence: the scrubbed instant shows
  // ITS OWN pool state, read from the per-step series — never lastStep leakage, the docket-#2
  // class). Present-IFF the march ran a dynamic pool (frozen ⇒ empty series ⇒ no row).
  if (live.result != nullptr && !live.result->poolPressurePa.empty() && sc.shownStep >= 0 &&
      static_cast<std::size_t>(sc.shownStep) < live.result->poolPressurePa.size()) {
    const auto i = static_cast<std::size_t>(sc.shownStep);
    const cryo::plate::TransientResult& r = *live.result;
    std::string line = "Pool @ shown step:  " + ca::fmt(r.poolPressurePa[i] / 1000.0, 1) +
                       " kPa   \xC2\xB7   T_sat " + ca::fmtT(r.poolTsatK[i]) +
                       "   \xC2\xB7   level " + ca::fmt(r.poolLevelFraction[i], 3) +
                       "   \xC2\xB7   pumped " + ca::fmt(r.poolQevapPumpedW[i], 1) + " W";
    // E9/γ (D-E9γ-7): the shown step's film-area fraction rides the same coherence rule
    // (present-IFF γ; EXPERIMENTAL).
    if (i < r.gammaFilmAreaFrac.size())
      line += "   \xC2\xB7   film " + ca::fmt(r.gammaFilmAreaFrac[i] * 100.0, 1) +
              " % (EXPERIMENTAL)";
    panel::mutedText(line);
  }
}

}  // namespace cryostudio::ui
