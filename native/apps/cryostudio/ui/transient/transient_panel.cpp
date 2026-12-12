// ============================================================================================
// ui/transient/transient_panel.cpp — Surface 2: transient controls (NATIVE-ONLY). Duration, dt
// policy, frame budget, junction limit; Run → submit; CANCEL live during a march; progress from
// the mailbox. Disabled-state logic via transientRunGate (transient_view_model). See
// transient_panels.hpp.
// ============================================================================================
#include "ui/transient/transient_panels.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

#include "cryo/app/plate_material.hpp"  // E9 (D-E9-6) catalog resolution for the run gate
#include "cryo/app/units.hpp"
#include "ui/platelab/plate_panel_widgets.hpp"
#include "ui/run_window.hpp"
#include "ui/ui_scale.hpp"

namespace cryostudio::ui {

namespace {
namespace panel = plate_panel_detail;
namespace ca = cryo::app;
constexpr double kKelvinOffset = 273.15;
}  // namespace

void drawTransientControls(cryo::app::AppState& st, TransientUiState& ui,
                           const TransientController& controller, const TransientLiveData& live) {
  const float us = cryostudio::ui::uiScale();
  TransientSpecDraft& d = ui.spec;
  const float fieldW = 92.0f;

  const auto labeledField = [&](const char* label, const char* id, double value, int digits,
                                std::optional<double> minV, std::optional<double> maxV,
                                const char* suffix, const char* tip) -> std::optional<double> {
    panel::mutedText(label);
    if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    ImGui::SameLine();
    return transientNumberField(ui, id, value, digits, minV, maxV, suffix, false, fieldW, tip);
  };

  // Row 1: duration — the one numeric a first-run user must touch stays primary.
  if (auto v = labeledField("Duration", "##dur", d.durationS, 1, 0.001, std::nullopt, "s",
                            "Total simulated time of the march"))
    d.durationS = *v;

  // [QW-8] "Numerics & memory" — the six determinism knobs (dt max / max steps / keyframe
  // stride / frame budget / refine + count / keep peak) fold behind a collapsed-by-default
  // disclosure. DO-NOT-BREAK: every knob stays user-visible under the labeled header and stays
  // file-persisted — this moves them out of the primary path, it never hides their existence.
  if (ImGui::TreeNodeEx("Numerics & memory##transient_numerics",
                        ImGuiTreeNodeFlags_SpanAvailWidth)) {
    if (auto v = labeledField("dt max", "##dtmax", d.dtMaxS, 3, 1e-4, std::nullopt, "s",
                              "Largest substep; each PWL segment subdivides into "
                              "ceil(segLen/dtMax)"))
      d.dtMaxS = *v;
    ImGui::SameLine(0.0f, 16.0f * us);
    if (auto v = labeledField("Max steps", "##maxsteps", static_cast<double>(d.maxSteps), 0, 1.0,
                              std::nullopt, nullptr, "Structural ceiling on the march length"))
      d.maxSteps = static_cast<int>(std::lround(*v));

    if (auto v = labeledField("Keyframe stride", "##kfstride",
                              static_cast<double>(d.keyframeStride), 0, 0.0, std::nullopt, nullptr,
                              "Keep 1 full field every N steps (0 = auto from the frame budget; "
                              "breakpoints + peak always kept)"))
      d.keyframeStride = static_cast<int>(std::lround(*v));
    ImGui::SameLine(0.0f, 16.0f * us);
    const double budgetMB = d.frameBudgetBytes / (1024.0 * 1024.0);
    if (auto v = labeledField("Frame budget", "##budget", budgetMB, 0, 8.0, std::nullopt, "MB",
                              "Byte budget for the decimated keyframe ring"))
      d.frameBudgetBytes = *v * 1024.0 * 1024.0;

    panel::checkboxLine("##refine", "Refine after breakpoint", d.refineAfterBreakpoint,
                        "Add geometrically-refined substeps just after each breakpoint");
    if (d.refineAfterBreakpoint) {
      // F-5: the COUNT is visible and editable so a persisted refineAfterBreakpoint (e.g. 2 from
      // a hand/CLI-authored design) is seen and preserved, never silently rewritten.
      ImGui::SameLine();
      if (auto v = transientNumberField(ui, "##refinecount", static_cast<double>(d.refineCount), 0,
                                        0.0, 32.0, nullptr, false, 56.0f,
                                        "Refinement node count per breakpoint (0-32)"))
        d.refineCount = static_cast<int>(std::lround(*v));
    }
    ImGui::SameLine(0.0f, 12.0f * us);
    panel::checkboxLine("##keeppeak", "Keep peak", d.keepPeak,
                        "Always retain the peak-Tj step's full field for scrubbing");
    ImGui::TreePop();
  }

  // Row 3.5 (E9/β, D-E9β-9): pool posture — a SPEC choice, persisted with the block.
  panel::checkboxLine("##pooldyn", "Dynamic pool (\xCE\xB2)", d.poolDynamic,
                      "Pool inventory and saturation physics advance every dt; only the attached "
                      "cycle operating point is refreshed every K steps and at profile "
                      "breakpoints (floodedPool rigs only)");
  if (d.poolDynamic) {
    ImGui::SameLine();
    if (auto v = transientNumberField(ui, "##poolk", static_cast<double>(d.poolMacroStepK), 0,
                                      std::nullopt, std::nullopt, nullptr, false, 56.0f,
                                      "Cycle cadence: refresh only the cycle operating point "
                                      "every K steps (and at every profile breakpoint); pool "
                                      "physics still advance every dt"))
      d.poolMacroStepK = static_cast<int>(std::lround(*v));
  }
  panel::hintText(transientPoolPostureNote(d.poolDynamic));

  // Row 3.6 (E9/γ, D-E9γ-7): the EXPERIMENTAL flag. Enabled to TOGGLE ON only with a dynamic
  // pool (γ physics is meaningless against a frozen pool — the engine refuses); an already-on
  // flag can always be toggled off. Knobs are design-file-only (transient.gamma) and ride the
  // draft faithfully — never dropped or rewritten by Run.
  ImGui::BeginDisabled(!d.poolDynamic && !d.gammaEnabled);
  panel::checkboxLine("##gammaexp", "Film boiling + loop dynamics (\xCE\xB3)", d.gammaEnabled,
                      "EXPERIMENTAL (research-grade): per-face film-boiling regime switch "
                      "(nucleate \xE2\x86\x92 CHF \xE2\x86\x92 transition/film with re-wet "
                      "hysteresis) + reduced-order refrigerant-side dynamics (pulldown/"
                      "condenser lags, evaporator wall mass, lumped loop inventory). Research-"
                      "grade knobs live in the design file's transient.gamma block.");
  ImGui::EndDisabled();
  if (d.gammaEnabled) {
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.94f, 0.71f, 0.16f, 1.0f));
    ImGui::TextUnformatted("EXPERIMENTAL");
    ImGui::PopStyleColor();
    if (d.poolDynamic) {
      panel::hintText("Research-grade \xCE\xB3 physics — every \xCE\xB3 readout is "
                      "EXPERIMENTAL (badged on the march).");
    } else {
      panel::hintText("\xCE\xB3 requires the Dynamic pool posture — the engine refuses this "
                      "spec (TRANSIENT_BAD_SPEC).");
    }
  }

  // Row 4: junction limit.
  panel::checkboxLine("##hasjl", "Junction limit", d.hasJunctionLimit,
                      "Flag time-to-limit / time-above-limit against a junction temperature");
  if (d.hasJunctionLimit) {
    ImGui::SameLine();
    const double degC = d.junctionLimitK - kKelvinOffset;
    if (auto v = transientNumberField(ui, "##jl", degC, 1, std::nullopt, std::nullopt,
                                      "\xC2\xB0\x43", false, fieldW,
                                      "Junction temperature limit"))
      d.junctionLimitK = *v + kKelvinOffset;
  }

  // Estimated step count (the honest UI estimate; Lane B owns the authoritative schedule).
  // Breakpoints come from the PERSISTED label-keyed store (the E9α integration repoint).
  const std::vector<double> bkTimes =
      transientBreakpointTimes(st.plate.transientProfiles, d.durationS);
  const int estSteps = estimateTransientSteps(d, bkTimes);
  panel::hintText("Estimated steps: " + std::to_string(estSteps) +
                  (estSteps >= d.maxSteps ? "  (capped at max steps)" : ""));

  ImGui::Dummy(ImVec2(0.0f, 4.0f * us));

  // --- Run / CANCEL + progress -------------------------------------------------------------
  const bool hasMesh = st.plate.mesh != nullptr;
  const bool hasLoad = !st.plate.load.sources.empty();
  // E9 (D-E9-6) catalog resolution — NOT a raw density/cp presence check: the store default and
  // every design that merely REFERENCES a preset (`{"name":"Copper","k":390}`) carry no
  // density/cp, and before this predicate the only way to populate them was a material-combo
  // round-trip (Custom… → Copper). materialTransientCapable resolves the preset the same way the
  // combo does; a truly custom material without both still fails the gate below.
  const bool matCapable = cryo::app::materialTransientCapable(st.plate.material);
  // [QW-6] the store already holds the saved design's mesh name — the no-mesh reason names it.
  const TransientRunGate gate = transientRunGate(d, hasMesh, hasLoad, matCapable, live.running,
                                                 st.plate.expectedMeshName,
                                                 st.emptyPlateImportReason());

  if (!live.running) ui.cancelRequested = false;
  if (live.running) {
    // Snapshot the latch used to open ImGui's disabled scope. The click may set the live latch
    // below, but BeginDisabled/EndDisabled must remain balanced for this frame.
    const bool cancellingAtFrameStart = ui.cancelRequested;
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.20f, 0.20f, 1.0f));
    if (cancellingAtFrameStart) ImGui::BeginDisabled();
    if (ImGui::Button(cancellingAtFrameStart ? "Cancelling\xE2\x80\xA6" : "CANCEL") &&
        !cancellingAtFrameStart && controller.cancel) {
      // Latch before the worker can publish: the overlay below changes in THIS frame, and the
      // next frame renders a disabled Cancelling… button while one in-flight operation winds down.
      ui.cancelRequested = true;
      controller.cancel();
    }
    if (cancellingAtFrameStart) ImGui::EndDisabled();
    ImGui::PopStyleColor();
    ImGui::SameLine();
    // Progress bar + "step k / N · t = … s".
    const std::optional<double> frac =
        live.progressPct.has_value() ? std::optional<double>(*live.progressPct / 100.0) : std::nullopt;
    std::string overlay = ui.cancelRequested
                              ? "Cancelling\xE2\x80\xA6 waiting for the current operation to finish"
                              : live.progressNote;
    if (!ui.cancelRequested && live.progressPct.has_value() && live.totalSteps > 0) {
      const int k = static_cast<int>(std::lround(*live.progressPct / 100.0 * live.totalSteps));
      overlay = "step " + std::to_string(k) + " / " + std::to_string(live.totalSteps) +
                (live.progressNote.empty() ? "" : "  \xC2\xB7  " + live.progressNote);
    }
    if (frac.has_value()) {
      drawMeasuredBar(*frac, -1.0f, overlay.c_str());
    } else {
      // E19: no step fraction is measured yet (set-up): text only, no clock-driven bar.
      ImGui::TextUnformatted(overlay.empty() ? "working\xE2\x80\xA6" : overlay.c_str());
    }
  } else {
    ImGui::BeginDisabled(!gate.canRun);
    if (ImGui::Button("Run transient march") && controller.submit) controller.submit();
    ImGui::EndDisabled();
    if (!gate.canRun && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      std::string why;
      for (const std::string& r : gate.reasons) why += (why.empty() ? "" : "\n") + std::string("• ") + r;
      ImGui::SetTooltip("%s", why.c_str());
    }
    for (const std::string& r : gate.reasons) panel::hintText(r);
  }
}

}  // namespace cryostudio::ui
