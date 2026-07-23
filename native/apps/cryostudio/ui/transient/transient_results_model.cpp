// ============================================================================================
// ui/transient/transient_results_model.cpp — see transient_results_model.hpp. ImGui-free.
// ============================================================================================
#include "ui/transient/transient_results_model.hpp"

#include <cmath>

#include "cryo/app/units.hpp"

namespace cryostudio::ui {

namespace {
namespace ca = cryo::app;

TransientResultRow row(std::string label, std::string value, TransientTone tone,
                       std::optional<std::string> tooltip = std::nullopt) {
  return TransientResultRow{std::move(label), std::move(value), tone, std::move(tooltip)};
}
}  // namespace

std::string formatTransientEnergy(double joules) {
  if (!std::isfinite(joules)) return "—";
  const double mag = std::fabs(joules);
  if (mag >= 1e6) return ca::fmt(joules / 1e6, 2) + " MJ";
  if (mag >= 1e3) return ca::fmt(joules / 1e3, 2) + " kJ";
  return ca::fmt(joules, 1) + " J";
}

std::vector<TransientResultRow> presentTransientResults(const TransientResultsSummary& s) {
  std::vector<TransientResultRow> rows;

  if (s.cancelled) {
    rows.push_back(row("Status", "Cancelled — partial result", TransientTone::Warning,
                       "The march was cancelled; series/frames are truncated at the cancel step."));
  }

  // --- peak junction ---
  rows.push_back(row("Peak T_j", ca::fmtT(s.peakTjK), TransientTone::Hot,
                     "Hottest junction reached across the whole march."));
  rows.push_back(row("Peak source",
                     s.peakSourceLabel.empty() ? "T_max (no designated source)" : s.peakSourceLabel,
                     TransientTone::Default));
  rows.push_back(row("Time of peak", ca::fmtTimeToDry(s.peakTimeS), TransientTone::Default));

  // --- junction-limit diagnostics ---
  if (s.hasJunctionLimit) {
    rows.push_back(row("Junction limit", ca::fmtT(s.junctionLimitK), TransientTone::Default));
    if (s.timeToLimitS.has_value()) {
      rows.push_back(row("Time to limit", ca::fmtTimeToDry(*s.timeToLimitS), TransientTone::Critical,
                         "When the junction first crossed the limit. cp is the 300 K constant: "
                         "below ~250 K the modeled rise is slower than reality, so this reads "
                         "LATE — an optimistic upper bound, not a conservative margin."));
    } else {
      rows.push_back(row("Time to limit", "not reached", TransientTone::Ok,
                         "The junction stayed under the limit for the whole march. cp is the "
                         "300 K constant: below ~250 K the modeled rise is slower than reality, "
                         "so a near-miss can still cross in reality."));
    }
    if (s.timeAboveLimitS.has_value()) {
      const double above = *s.timeAboveLimitS;
      rows.push_back(row("Time above limit", ca::fmtTimeToDry(above),
                         above > 0.0 ? TransientTone::Warning : TransientTone::Ok,
                         "Total time the junction spent above the limit. cp is the 300 K "
                         "constant, so this is phase-dependent: an episode still above the "
                         "limit at the end of the horizon UNDER-reads (optimistic); it is "
                         "conservative only when the episode ends by cool-down in the run."));
    }
  }

  // --- CHF (frozen-pool per-step diagnostic; γ owns the regime switch) ---
  if (s.timeToCHFS.has_value()) {
    rows.push_back(row("Time to CHF", ca::fmtTimeToDry(*s.timeToCHFS), TransientTone::Critical,
                       "When the boiling closure first approached the critical heat flux."));
  }

  // --- energy ledger ---
  rows.push_back(row("Energy in", formatTransientEnergy(s.energyInJ), TransientTone::Default,
                     "∫ q_in dt over the march."));
  rows.push_back(row("Energy out", formatTransientEnergy(s.energyOutJ), TransientTone::Default,
                     "∫ q_out dt to the coolant/pool over the march."));
  rows.push_back(row("Energy stored", formatTransientEnergy(s.energyStoredJ), TransientTone::Default,
                     "Σ ρcpV·ΔT — the change in the plate's stored thermal energy."));

  // --- march metadata ---
  rows.push_back(row("Steps", std::to_string(s.steps), TransientTone::Default));
  rows.push_back(row("dt range", ca::fmt(s.dtMinS, 3) + " – " + ca::fmt(s.dtMaxS, 3) + " s",
                     TransientTone::Default, "Substep size range across the schedule."));
  rows.push_back(row("Keyframes kept", std::to_string(s.keyframesKept), TransientTone::Default,
                     "Full-field snapshots retained in the decimated ring for scrubbing."));

  return rows;
}

}  // namespace cryostudio::ui
