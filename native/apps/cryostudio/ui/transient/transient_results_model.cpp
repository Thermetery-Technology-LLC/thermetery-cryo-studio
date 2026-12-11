// ============================================================================================
// ui/transient/transient_results_model.cpp — see transient_results_model.hpp. ImGui-free.
// ============================================================================================
#include "ui/transient/transient_results_model.hpp"

#include <cmath>

#include "cryo/app/csv_format.hpp"
#include "cryo/app/units.hpp"
#include "cryo/plate/transient.hpp"

namespace cryostudio::ui {

namespace {
namespace ca = cryo::app;

TransientResultRow row(std::string label, std::string value, TransientTone tone,
                       std::optional<std::string> tooltip = std::nullopt,
                       std::optional<std::string> caption = std::nullopt) {
  return TransientResultRow{std::move(label), std::move(value), tone, std::move(tooltip),
                            std::move(caption)};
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

  if (s.cancelledDuringSetup) {
    rows.push_back(row("Status", "Cancelled during setup", TransientTone::Warning,
                       "Cancellation was acknowledged before the t = 0 seed or any march step "
                       "completed; no transient series or field was produced."));
    if (!s.runStampText.empty()) {
      rows.push_back(row("Run at", s.runStampText, TransientTone::Default,
                         "Wall-clock time this march was submitted."));
    }
    if (!s.specEchoText.empty()) {
      rows.push_back(row("Spec", s.specEchoText, TransientTone::Default,
                         "The submitted spec whose setup was cancelled."));
    }
    return rows;
  }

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
  // [QW-9] the cp-300K late-read caveat is PROMOTED from hover-only to a visible caption under
  // each limit row (audit T1-F6 — for a sub-zero rig it is the load-bearing caveat). The
  // tooltips keep the fuller text.
  if (s.hasJunctionLimit) {
    rows.push_back(row("Junction limit", ca::fmtT(s.junctionLimitK), TransientTone::Default));
    if (s.timeToLimitS.has_value()) {
      rows.push_back(row("Time to limit", ca::fmtTimeToDry(*s.timeToLimitS), TransientTone::Critical,
                         "When the junction first crossed the limit. cp is the 300 K constant: "
                         "below ~250 K the modeled rise is slower than reality, so this reads "
                         "LATE — an optimistic upper bound, not a conservative margin.",
                         "cp is the 300 K constant — below ~250 K this reads LATE (an "
                         "optimistic upper bound, not a conservative margin)."));
    } else {
      rows.push_back(row("Time to limit", "not reached", TransientTone::Ok,
                         "The junction stayed under the limit for the whole march. cp is the "
                         "300 K constant: below ~250 K the modeled rise is slower than reality, "
                         "so a near-miss can still cross in reality.",
                         "cp is the 300 K constant — a near-miss here can still cross in "
                         "reality."));
    }
    if (s.timeAboveLimitS.has_value()) {
      const double above = *s.timeAboveLimitS;
      rows.push_back(row("Time above limit", ca::fmtTimeToDry(above),
                         above > 0.0 ? TransientTone::Warning : TransientTone::Ok,
                         "Total time the junction spent above the limit. cp is the 300 K "
                         "constant, so this is phase-dependent: an episode still above the "
                         "limit at the end of the horizon UNDER-reads (optimistic); it is "
                         "conservative only when the episode ends by cool-down in the run.",
                         "cp is the 300 K constant — an episode still above the limit at the "
                         "horizon's end UNDER-reads."));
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
  if (s.waterHeatW) rows.push_back(row("Last water heat pickup", ca::fmtQ(*s.waterHeatW, 1), TransientTone::Default));
  if (s.tecElectricalW) rows.push_back(row("Last TEC electrical input", ca::fmtQ(*s.tecElectricalW, 1), TransientTone::Default));
  if (s.waterOutletK) rows.push_back(row("Last mixed outlet", ca::fmtT(*s.waterOutletK), TransientTone::Default));

  // --- E9/β dynamic pool (D-E9β-9) — shown IFF the march ran a dynamic pool ---
  if (s.hasPool) {
    rows.push_back(row("Pool pressure",
                       ca::fmt(s.poolPressure0Pa / 1000.0, 1) + " → " +
                           ca::fmt(s.poolPressureEndPa / 1000.0, 1) + " kPa (peak " +
                           ca::fmt(s.poolPeakPressurePa / 1000.0, 1) + ")",
                       s.poolPeakPressurePa > s.poolPressure0Pa * 1.02 ? TransientTone::Warning
                                                                       : TransientTone::Default,
                       "Pool saturation pressure over the march (window-start states; the peak "
                       "includes the final window's update)."));
    rows.push_back(row("Pool T_sat", ca::fmtT(s.poolTsat0K) + " → " + ca::fmtT(s.poolTsatEndK),
                       TransientTone::Default,
                       "Pool saturation temperature follows the pressure — the junction rides "
                       "above it."));
    rows.push_back(row("Boil-off", ca::fmt(s.poolBoilOffKg * 1000.0, 2) + " g",
                       s.poolBoilOffKg > 0.0 ? TransientTone::Warning : TransientTone::Ok,
                       "Net liquid inventory converted to vapor (negative = the cycle "
                       "re-condensed inventory). Exact closure here is MASS BOOKKEEPING only "
                       "(∫ṁ dt = m₀ − m by construction, with ṁ derived from the damped "
                       "pressure update) — ENERGY closure is the Pool energy defect row."));
    // F-1 (β+γ review): the energy books, surfaced on every dynamic march. On a γ march the
    // γ ledger-defect row below carries the same number — this row self-hides there.
    if (s.poolEnergyDefectJ.has_value() && !s.hasGamma) {
      const double defect = *s.poolEnergyDefectJ;
      const double frac = s.poolAbsNetJ > 0.0 ? std::fabs(defect) / s.poolAbsNetJ : 0.0;
      rows.push_back(row(
          "Pool energy defect",
          formatTransientEnergy(defect) + " (" + ca::fmt(frac * 100.0, 1) + " % of ∫|Q_net|)",
          frac > 0.25 ? TransientTone::Warning : TransientTone::Default,
          "Energy the per-window ledger moved off the plate that never landed in the pool "
          "state: ∫Q_net dt − (latent + sensible). On windows long against the pool "
          "relaxation time the semi-implicit update damps the pressure move, so the pool "
          "series TRACKS the moving quasi-static equilibrium rather than conservatively "
          "integrating the imbalance — a large defect means open books (honest tracking), "
          "not a demonstrated wrong state. Mass bookkeeping (Boil-off) still closes "
          "exactly."));
    }
    rows.push_back(row("Liquid level",
                       ca::fmt(s.poolLevel0, 3) + " → " + ca::fmt(s.poolLevelEnd, 3),
                       TransientTone::Default,
                       "Pool level as a fraction of the solid z-extent (from the inventory via "
                       "the free-volume profile)."));
    if (s.loopCapacityW.has_value()) {
      rows.push_back(row("Loop capacity", ca::fmtQ(*s.loopCapacityW), TransientTone::Default,
                         "Stage-1 x: the largest load with a sub-critical cycle operating "
                         "point (the v0.6 strict feasibility predicate)."));
      if (s.capacityExceededDurationS.has_value() && *s.capacityExceededDurationS > 0.0) {
        rows.push_back(row(
            "Capacity exceeded",
            "from " + ca::fmtTimeToDry(s.capacityExceededEnterS.value_or(0.0)) + ", " +
                ca::fmtTimeToDry(*s.capacityExceededDurationS) + " total",
            TransientTone::Warning,
            "Windows where the pool duty exceeded the loop capacity — no equilibrium exists "
            "there, the pool MUST climb; the transient headroom is physical but bounded."));
      } else {
        rows.push_back(row("Capacity exceeded", "never", TransientTone::Ok));
      }
    }
  }

  // --- E9/γ EXPERIMENTAL (D-E9γ-7) — shown IFF the march ran with the γ flag ---
  if (s.hasGamma) {
    rows.push_back(row("\xCE\xB3 regime switch", "EXPERIMENTAL", TransientTone::Warning,
                       "Research-grade: per-face film-boiling regime switch + reduced-order "
                       "refrigerant-side dynamics. Correlations are literature forms (Zuber "
                       "CHF, Berenson minimum film boiling, log-log transition) at "
                       "research-grade confidence — every \xCE\xB3 readout below shares this "
                       "badge."));
    if (s.gammaFilmOnsetS.has_value()) {
      rows.push_back(row("Film-boiling onset", ca::fmtTimeToDry(*s.gammaFilmOnsetS),
                         TransientTone::Critical,
                         "EXPERIMENTAL. First window with submerged area past CHF — the "
                         "boiling curve collapses onto the transition/film branch there and "
                         "the wall shows the honest excursion (nucleate-forever would "
                         "under-read it)."));
      rows.push_back(row("Peak film area", ca::fmt(s.gammaPeakFilmAreaFrac * 100.0, 1) + " %",
                         TransientTone::Warning,
                         "EXPERIMENTAL. Largest fraction of the submerged wetted area riding "
                         "the post-CHF curve at once."));
      if (s.gammaRewetS.has_value()) {
        rows.push_back(row("Re-wet", ca::fmtTimeToDry(*s.gammaRewetS), TransientTone::Ok,
                           "EXPERIMENTAL. End of the LAST film episode — every face back to "
                           "nucleate for the remainder of the march (the re-wet deadband "
                           "crossed downward everywhere; transient re-wet gaps between "
                           "earlier episodes show as separate chart bands)."));
      } else {
        rows.push_back(row("Re-wet", "not reached", TransientTone::Warning,
                           "EXPERIMENTAL. Some area was still in film/transition at the end "
                           "of the horizon — film is sticky (the Leidenfrost hysteresis)."));
      }
    } else {
      rows.push_back(row("Film-boiling onset", "never", TransientTone::Ok,
                         "EXPERIMENTAL. No submerged face crossed CHF — the \xCE\xB3 march "
                         "stayed nucleate throughout (bitwise the \xCE\xB2 trajectory when "
                         "the dynamics knobs are zero)."));
    }
    const double gFrac =
        s.poolAbsNetJ > 0.0 ? std::fabs(s.gammaDefectJ) / s.poolAbsNetJ : 0.0;
    rows.push_back(row("\xCE\xB3 ledger defect",
                       formatTransientEnergy(s.gammaDefectJ) + " (" +
                           ca::fmt(gFrac * 100.0, 1) + " % of \xE2\x88\xAB|Q_net|)",
                       gFrac > 0.25 ? TransientTone::Warning : TransientTone::Default,
                       "EXPERIMENTAL. Energy-conservation residue of the semi-implicit pool "
                       "update (\xE2\x86\x92 0 at equilibrium) — dominantly the implicit "
                       "denominator on windows long against the pool relaxation time (the "
                       "slew clamp is separate and badged when it engages): where this is "
                       "large the pool series is quasi-static tracking, not conservative "
                       "integration. An honesty readout, not a physical reservoir."));
  }

  // --- march metadata ---
  rows.push_back(row("Steps", std::to_string(s.steps), TransientTone::Default));
  rows.push_back(row("dt range", ca::fmt(s.dtMinS, 3) + " – " + ca::fmt(s.dtMaxS, 3) + " s",
                     TransientTone::Default, "Substep size range across the schedule."));
  rows.push_back(row("Keyframes kept", std::to_string(s.keyframesKept), TransientTone::Default,
                     "Full-field snapshots retained in the decimated ring for scrubbing."));
  // [QW-4] run identity echo — when the shell stamped this summary, say WHEN it ran and WITH
  // WHAT spec, so back-to-back runs stay attributable.
  if (!s.runStampText.empty()) {
    rows.push_back(row("Run at", s.runStampText, TransientTone::Default,
                       "Wall-clock time this march was submitted."));
  }
  if (!s.specEchoText.empty()) {
    rows.push_back(row("Spec", s.specEchoText, TransientTone::Default,
                       "The submitted spec, echoed for comparison against the previous march."));
  }

  return rows;
}

// [QW-5] / E17 1C.2 — see the header contract.
std::vector<TransientCsvColumn> transientCsvColumns(
    const std::vector<TransientCsvSeriesK>& seriesK, const cryo::plate::TransientResult* result) {
  std::vector<TransientCsvColumn> cols;
  for (const TransientCsvSeriesK& s : seriesK) {
    TransientCsvColumn c;
    c.header = s.label + "_C";
    if (s.valuesK != nullptr) {
      c.values.reserve(s.valuesK->size());
      for (double k : *s.valuesK) c.values.push_back(ca::toC(k));
    }
    cols.push_back(std::move(c));
  }
  if (result != nullptr) {
    if (!result->energyLedger.empty() && result->energyLedger.front().waterEnthalpyGainW) {
      TransientCsvColumn heat{"heat_to_plate_W", {}}, water{"water_enthalpy_gain_W", {}};
      TransientCsvColumn stored{"solid_storage_change_J", {}}, electrical{"tec_electrical_W", {}};
      const bool hasTec = result->energyLedger.front().tecElectricalW.has_value();
      for (const auto& step : result->energyLedger) {
        heat.values.push_back(step.qInW);
        water.values.push_back(step.waterEnthalpyGainW.value_or(NAN));
        stored.values.push_back(step.dStoredJ);
        if (hasTec) electrical.values.push_back(step.tecElectricalW.value_or(NAN));
      }
      cols.push_back(std::move(heat));
      cols.push_back(std::move(water));
      cols.push_back(std::move(stored));
      if (!electrical.values.empty()) cols.push_back(std::move(electrical));
    }
    if (!result->poolPressurePa.empty()) {
      cols.push_back({"pool_pressure_Pa", result->poolPressurePa});
      cols.push_back({"pool_level_frac", result->poolLevelFraction});
      cols.push_back({"pool_Qevap_pumped_W", result->poolQevapPumpedW});
    }
    if (!result->gammaFilmAreaFrac.empty())
      cols.push_back({"gamma_film_area_frac_EXPERIMENTAL", result->gammaFilmAreaFrac});
  }
  return cols;
}

std::string transientMarchCsv(const std::vector<double>& timeS,
                              const std::vector<TransientCsvColumn>& columns,
                              const ca::CsvStampLines& stampLines) {
  std::string out = ca::writeStampLines(stampLines);
  out += "t_s";
  for (const TransientCsvColumn& c : columns) out += "," + ca::csvField(c.header);
  out += "\n";
  for (std::size_t i = 0; i < timeS.size(); ++i) {
    out += ca::csvNumber(timeS[i]);
    for (const TransientCsvColumn& c : columns) {
      out += ",";
      if (i < c.values.size()) out += ca::csvNumber(c.values[i]);
    }
    out += "\n";
  }
  return out;
}

void appendTransientCancelledStamp(ca::CsvStampLines& lines, bool cancelled, double reachedS,
                                   double requestedDurationS) {
  if (!cancelled) return;
  lines.emplace_back("cancelled", "true; partial; reached_t_s=" + ca::csvNumber(reachedS) +
                                      "; requested_duration_s=" +
                                      ca::csvNumber(requestedDurationS));
}

// [QW-4] — see the header contract.
std::string previousMarchLine(const TransientResultsSummary& s) {
  std::string line = "peak " + ca::fmtT(s.peakTjK) + " @ " + ca::fmtTimeToDry(s.peakTimeS);
  if (s.hasJunctionLimit) {
    line += s.timeToLimitS.has_value()
                ? (", limit at " + ca::fmtTimeToDry(*s.timeToLimitS))
                : std::string(", limit not reached");
  }
  if (s.cancelled) line += " (cancelled \xE2\x80\x94 partial)";
  if (!s.runStampText.empty()) line += "  \xC2\xB7  run " + s.runStampText;
  return line;
}

}  // namespace cryostudio::ui
