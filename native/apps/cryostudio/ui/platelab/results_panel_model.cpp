// ============================================================================================
// results_panel_model.cpp - pure Plate Results formatting/presentation policy.
// ============================================================================================
#include "ui/platelab/results_panel_model.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

#include "cryo/app/plate_geometry.hpp"
#include "cryo/app/units.hpp"
#include "cryo/coupled_htc_version.hpp"
#include "cryo/plate/adaptive_geometry.hpp"
#include "cryo/plate/bath_outputs.hpp"  // BATH_CHF_WARN_RATIO / BATH_CHF_CRIT_RATIO (ui F1)
#include "cryo/plate/channels/jetChf.hpp"  // E12β: kJetChfMultiplierCap (the cap is NEVER retyped)
#include "cryo/plate/channels/singlePhase/duct.hpp"  // E18 2D.7: kDuctModelTooltip (never retyped)
#include "ui/platelab/plate_panel_model.hpp"  // bathSelectionLabel (the ε bath title, single-sourced)
#include "ui/platelab/plate_warning_codes.hpp"  // warning-code constants (ui NOTE 7)

namespace cryostudio::ui {

namespace {

using cryo::app::fmt;
using cryo::app::fmtBoiloff;
using cryo::app::fmtChfRatio;
using cryo::app::fmtDeltaP;
using cryo::app::fmtK;
using cryo::app::fmtP;
using cryo::app::fmtQ;
using cryo::app::fmtRes;
using cryo::app::fmtT;
using cryo::app::fmtTimeToDry;
using cryo::app::jsToFixed;  // E12β: byte-exact `.toFixed(2)` for the jet-CHF ceiling strings

// Keep non-ASCII UI bytes explicit so the native literals are independent of the host source
// encoding. These are the byte-verbatim UTF-8 strings used by ResultsPanel.tsx.
const std::string kDelta = "\xCE\x94";
const std::string kEnDash = "\xE2\x80\x93";
const std::string kEmDash = "\xE2\x80\x94";
const std::string kEllipsis = "\xE2\x80\xA6";
const std::string kPlusMinus = "\xC2\xB1";
const std::string kMiddleDot = "\xC2\xB7";
const std::string kSuperscriptTwo = "\xC2\xB2";
const std::string kDoublePrime = "\xE2\x80\xB3";
const std::string kMultiply = "\xC3\x97";  // U+00D7 × (E8β meshed spread readout)
const std::string kAccuracyRange = kPlusMinus + "20" + kEnDash + "25%";
const std::string kSolving = "Solving" + kEllipsis;

// Both bounds describe the modeled cycle's operating envelope.
const std::string kLoopCapacityTooltip =
    "Highest total heat load at which the cycle search found a subcritical operating point.";
const std::string kTurndownFloorTooltip = "Numeric solver limit, not a validated compressor minimum.";

PlateResultRow row(std::string label, std::string value,
                   PlateResultTone tone = PlateResultTone::Default,
                   std::optional<std::string> tooltip = std::nullopt, bool chip = false,
                   bool tooltipOnValue = false) {
  return PlateResultRow{std::move(label), std::move(value), tone, std::move(tooltip), chip,
                        tooltipOnValue};
}

/// E18 2D.7: a channel pressure drop with its unit. Pa below 1 kPa, where the kPa figure of a
/// waterblock channel (tens of Pa) rounds to "0.1"; fmtDeltaP's kPa from there. The threshold sits
/// at 999.95 Pa so a value that rounds to 1000.0 Pa is written "1 kPa", never "1,000 Pa".
/// E18 2D.8 (phase-2 review notes): a value that rounds to zero prints without a sign ("0 Pa",
/// never "-0 Pa", which fmt gives for a tiny negative acceleration).
std::string fmtChannelDeltaP(double Pa) {
  if (std::isfinite(Pa) && std::abs(Pa) < 999.95) {
    std::string s = fmt(Pa, 1);
    if (!s.empty() && s[0] == '-' && s.find_first_of("123456789") == std::string::npos) s.erase(0, 1);
    return s + " Pa";
  }
  return fmtDeltaP(Pa);
}

/// E18 2D.7: the single-phase engine version the result was stamped with, for the accuracy chip's
/// tooltip: Adaptive stamps it beside its algorithm version (channelsEngineVersion), Uniform as
/// provenance.engineVersion. A result with neither falls back to the compiled version.
std::string singlePhaseEngineVersion(const cryo::PlateSimResult& result) {
  if (result.provenance.has_value()) {
    if (result.provenance->channelsEngineVersion.has_value())
      return *result.provenance->channelsEngineVersion;
    if (!result.adaptive && !result.provenance->engineVersion.empty())
      return result.provenance->engineVersion;
  }
  return cryo::E7_SP_ENGINE_VERSION;
}

/// Is `code` on this result's warning list? (E12β: a tooltip may only point at a warning that
/// actually fired — review A3/UB-2.)
bool hasWarning(const std::vector<cryo::SimWarning>& warnings, std::string_view code) {
  for (const cryo::SimWarning& w : warnings) {
    if (std::string_view(w.code) == code) return true;
  }
  return false;
}

PlateChannelsView presentChannels(
    const cryo::PlateChannelsResult& channels,
    const cryo::app::PlateResultPresentationProvenance* provenance,
    const std::string& singlePhaseVersion, bool hasTec) {
  PlateChannelsView view;
  // Result-level phase: the rows and the accuracy hint. E7ζ: the supercritical march is sensible
  // too (exit TEMPERATURE, no superheat/quality).
  const bool isSinglePhase =
      channels.phase.has_value() && *channels.phase == cryo::ChannelPhase::SinglePhase;
  const bool isSupercritical =
      channels.phase.has_value() && *channels.phase == cryo::ChannelPhase::Supercritical;
  const bool isSensible = isSensiblePhase(channels.phase);
  view.rows.push_back(row(hasTec ? "Heat to coolant" : "Plate duty",
                          fmtQ(channels.duty, hasTec ? 1 : 0)));

  const std::optional<cryo::app::PlateChannelCycleContext> context =
      provenance != nullptr ? provenance->channelCycleContext : std::nullopt;
  if (context.has_value()) {
    const double qLoop = context->loopQevap;
    const bool warn =
        qLoop > 0.0 && std::abs(channels.duty - qLoop) / qLoop > 0.05;
    view.rows.push_back(row(
        "vs loop Q_evap", "plate " + fmtQ(channels.duty) + " vs loop " + fmtQ(qLoop),
        warn ? PlateResultTone::Warning : PlateResultTone::Default,
        "Plate-computed refrigerant duty vs the cycle's evaporator load", false, true));
  }

  view.rows.push_back(row("Convergence", channels.converged ? "converged" : "not converged",
                          channels.converged ? PlateResultTone::Ok : PlateResultTone::Warning,
                          std::nullopt, true));
  // E18 2D.8: the channel rule (Pa below 1 kPa), like the split row under it and the table.
  view.rows.push_back(row("Total " + kDelta + "P", fmtChannelDeltaP(channels.totalDP)));
  // E18 2D.7 (spec 2D "Results and user interface"): the pressure-drop split of the channel with
  // the highest ΔP (the first one on a tie), read from its dPParts. A channel without dPParts shows
  // no split, and no other channel stands in for it: a floored channel keeps its
  // CHANNEL_MARCH_PRESSURE_FLOOR warning and nothing else ([F] rulings 30(c), 37).
  {
    const cryo::ChannelResult* highest = nullptr;
    for (const cryo::ChannelResult& channel : channels.channels)
      if (highest == nullptr || channel.dP > highest->dP) highest = &channel;
    if (highest != nullptr) {
      if (const auto split = channelDpSplit(*highest)) {
        std::string value;
        for (const ChannelDpSplitPart& part : *split) {
          if (!value.empty()) value += " " + kMiddleDot + " ";
          value += std::string(part.label) + " " + fmtChannelDeltaP(part.pascals);
        }
        view.rows.push_back(row(
            kDelta + "P split", value, PlateResultTone::Default,
            "Channel " + std::to_string(highest->id) + ", the channel with the highest " + kDelta +
                "P (" + fmtChannelDeltaP(highest->dP) +
                "): friction, inlet and outlet port losses and acceleration, which sum to its " +
                kDelta + "P."));
      }
    }
  }
  // E7β single-phase / E7ζ supercritical: the meaningful output is the mixed exit TEMPERATURE
  // (no superheat/quality).
  if (isSensible) {
    if (channels.mixedExitTemperature.has_value())
      view.rows.push_back(row("Mixed exit T", fmtT(*channels.mixedExitTemperature)));
  } else {
    view.rows.push_back(row("Mixed exit SH", fmtK(channels.mixedExitSuperheat)));
  }

  if (!isSensible && context.has_value() && context->txvSuperheat.has_value()) {
    const double setpoint = *context->txvSuperheat;
    view.txvLine = PlateResultHint{
        "exit SH vs TXV setpoint: " + fmtK(channels.mixedExitSuperheat) + " vs " +
            fmtK(setpoint) + " (" + fmtK(channels.mixedExitSuperheat - setpoint) + " off)",
        "Discrepancy against the TXV setpoint " + kEmDash +
            " a readout only; never written back to the valve.", false};
  }

  view.table.reserve(channels.channels.size());
  for (const cryo::ChannelResult& channel : channels.channels) {
    // E7β single-phase / E7ζ supercritical: exit column is the sensible exit temperature
    // (Tf.back()); dryout is inert. Decided per channel (the shared rule, effectiveChannelPhase),
    // which equals the result-level answer for every engine result.
    const std::optional<cryo::ChannelPhase> phase = effectiveChannelPhase(channel, channels);
    const bool sensible = isSensiblePhase(phase);
    const bool channelSupercritical =
        phase.has_value() && *phase == cryo::ChannelPhase::Supercritical;
    const bool channelSinglePhase =
        phase.has_value() && *phase == cryo::ChannelPhase::SinglePhase;
    const std::string exit =
        sensible
            ? fmt(channel.Tf.empty() ? std::nan("") : channel.Tf.back(), 1) + " K"
        : channel.exitQuality.has_value()
            ? "x " + fmt(*channel.exitQuality, 2)
            : "SH " + fmt(channel.exitSuperheat, 1) + " K";
    const bool dryoutChip = !sensible && channel.dryout;
    view.table.push_back(PlateChannelTableRow{
        std::to_string(channel.id), fmt(cryo::app::toGs(channel.mdot), 2),
        fmtChannelDeltaP(channel.dP), exit,
        dryoutChip ? "dryout" : kEmDash,
        channel.dryout ? PlateResultTone::Warning : PlateResultTone::Default,
        channelSupercritical ? "supercritical — no dryout"
        : channelSinglePhase ? "single-phase — no dryout"
                        : "dryout margin " + fmt(channel.dryoutMarginK, 1) + " K",
        dryoutChip, fmt(channel.hMean, 0), fmt(channel.charge * 1e3, 3)});
  }

  if (isSupercritical) {
    // E7ζ — the EXPERIMENTAL badge (no solver constants).
    view.accuracy = PlateResultHint{
        "supercritical h: Jackson correlation (EXPERIMENTAL)",
        "Supercritical sCO₂ h uses the Jackson property-ratio correlation " + kEmDash +
            " EXPERIMENTAL: near the pseudo-critical point and past the deterioration onset the "
            "uncertainty grows well beyond the two-phase correlation classes; treat the SC_* "
            "warnings as part of the answer.",
        true};
  } else if (isSinglePhase) {
    // E18 2D.7: the native duct-shape and entrance model (D-E18-6). The tooltip's model,
    // uncertainty and lower-bound text is duct.hpp's constant; this file adds only the engine
    // version the result carries. Native only: the web keeps its fully developed chip.
    view.accuracy = PlateResultHint{
        "single-phase h: developing laminar, duct shape",
        std::string(cryo::plate::kDuctModelTooltip) + " Single-phase engine " +
            singlePhaseVersion + ".",
        true};
  } else if (provenance == nullptr || !provenance->channelsCorrelation.has_value()) {
    view.accuracy = PlateResultHint{
        "boiling h: " + kAccuracyRange + " correlation class",
        "Flow-boiling correlation accuracy class", true};
  } else if (*provenance->channelsCorrelation == cryo::BoilingCorrelation::Kandlikar) {
    view.accuracy = PlateResultHint{"boiling h: Kandlikar " + kAccuracyRange + " class",
                                    "Kandlikar boiling-h correlation accuracy class", true};
  } else {
    view.accuracy = PlateResultHint{
        "boiling h: Gungor-Winterton " + kAccuracyRange + " class",
        "Gungor" + kEnDash + "Winterton boiling-h correlation accuracy class", true};
  }

  return view;
}

bool sameOwner(const std::weak_ptr<const cryo::PlateSimResult>& left,
               const std::shared_ptr<const cryo::PlateSimResult>& right) {
  const std::weak_ptr<const cryo::PlateSimResult> weakRight(right);
  return !left.owner_before(weakRight) && !weakRight.owner_before(left);
}

// D-V4-8 / D-V5-5: human label for the solve-for binding constraint. Byte-mirrored with the web
// bindingConstraintLabel (resultsPanelModel.ts); the four literals are manifest-pinned. 'loop' is
// the coupled binder — the die is under its junction limit and the loop capped the power.
std::string bindingConstraintLabel(const std::string& bc) {
  if (bc == "chf") return "critical heat flux";
  if (bc == "filmBoiling") return "film boiling";
  if (bc == "loop") return "loop capacity";
  return "junction temperature";
}

// D-V5-5: cycle-residual readout for the coupled loop block, matching JS Number.toExponential(2)
// byte-for-byte (mirror of results_view.cpp fmtResidual): C's %.2e zero-pads the exponent
// ("1.23e-05") while JS prints a minimum-width exponent ("1.23e-5"), so strip the leading zeros.
std::string fmtCycleResidual(double r) {
  if (!std::isfinite(r)) return kEmDash;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2e", r);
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

// D-V6-2/D-V6-3/D-V6-5: the coupled-forward loop readout — the honest floated cold-loop operating
// point at the imposed load. The header is a composed, load-qualified string ("Pool state (at N W)")
// so it names the load it describes (the two-"converged" coherence fix). The pool rows reuse the
// coupled loop-block labels + the same !cycleConverged em-dash suppression. `capacity` is absent on
// the forward path (one cycle solve, not the stage-1 bisection). Mirror of forwardLoopPresentation.
PlateForwardLoopView presentForwardLoop(const cryo::CoupledForwardLoop& loop, double totalPower) {
  const bool cycleConverged = loop.cycleConverged;
  std::vector<PlateResultRow> rows;
  rows.push_back(row("Pool pressure", cycleConverged ? fmtP(loop.poolPressure) : kEmDash));
  rows.push_back(row("Pool temperature", cycleConverged ? fmtT(loop.poolTemp) : kEmDash));
  rows.push_back(row("Cycle residual", fmtCycleResidual(loop.cycleResidual),
                     cycleConverged ? PlateResultTone::Default : PlateResultTone::Warning));
  if (loop.capacity.has_value())
    rows.push_back(row("Loop capacity", fmt(*loop.capacity, 0) + " W", PlateResultTone::Default,
                       kLoopCapacityTooltip));
  return PlateForwardLoopView{"Pool state (at " + fmt(totalPower, 0) + " W)", std::move(rows)};
}

// The no-result line. An import that left no plate geometry says why instead of asking for a mesh
// the user has already loaded (AppState::emptyPlateImportReason, passed in by the panel).
std::string noResultMessage(bool running, std::string_view noPlateReason) {
  if (running) return kSolving;
  return "No plate result yet. " +
         (noPlateReason.empty() ? std::string("Choose Run plate when the plate geometry is ready.")
                                : std::string(noPlateReason));
}

}  // namespace

std::optional<cryo::ChannelPhase> effectiveChannelPhase(const cryo::ChannelResult& channel,
                                                        const cryo::PlateChannelsResult& channels) {
  return channel.phase.has_value() ? channel.phase : channels.phase;
}

bool isSensiblePhase(const std::optional<cryo::ChannelPhase>& phase) {
  return phase.has_value() && (*phase == cryo::ChannelPhase::SinglePhase ||
                               *phase == cryo::ChannelPhase::Supercritical);
}

bool isSensibleChannel(const cryo::ChannelResult& channel,
                       const cryo::PlateChannelsResult& channels) {
  return isSensiblePhase(effectiveChannelPhase(channel, channels));
}

std::optional<std::array<ChannelDpSplitPart, 3>> channelDpSplit(const cryo::ChannelResult& channel) {
  if (!channel.dPParts.has_value()) return std::nullopt;
  const cryo::ChannelDpParts& parts = *channel.dPParts;
  return std::array<ChannelDpSplitPart, 3>{
      ChannelDpSplitPart{"dP_friction", "friction", parts.friction},
      ChannelDpSplitPart{"dP_ports", "ports", parts.ports},
      ChannelDpSplitPart{"dP_accel", "acceleration", parts.acceleration}};
}

PlateResultsView presentPlateResults(
    const cryo::PlateSimResult* result, bool running,
    const cryo::app::PlateResultPresentationProvenance* provenance,
    std::string_view noPlateReason) {
  if (result == nullptr) return PlateResultsEmptyView{noResultMessage(running, noPlateReason)};
  if (!result->ok) {
    return PlateResultsFailedView{result->error.value_or("Unknown error"), result->warnings};
  }

  PlateResultsReadyView view;
  const double balancePct = result->energyBalance.relError * 100.0;
  const bool balanceOk = std::isfinite(balancePct) && std::abs(balancePct) < 1.0;
  view.main = {
      row("T max", fmtT(result->Tmax), PlateResultTone::Hot),
      row("T base avg", fmtT(result->TbaseAvg)),
      row("R j" + kEnDash + "c", fmtRes(result->Rjc)),
      row(kDelta + "T to coolant", fmtK(result->Rjc * result->totalPower)),
      row(result->tecStages ? "Heat applied to plate" : "Total power",
          fmt(result->totalPower, result->tecStages ? 1 : 0) + " W"),
      row("Wetted area", fmt(result->wettedArea * 1e4, 1) + " cm" + kSuperscriptTwo),
      row("Energy balance", std::isfinite(balancePct) ? fmt(balancePct, 2) + " %" : kEmDash,
          balanceOk ? PlateResultTone::Ok : PlateResultTone::Warning),
  };
  if (result->tecStages && result->channels) {
    view.main.push_back(row("Coupling iterations", std::to_string(result->channels->outerIterations),
                            PlateResultTone::Default, "Iterations to settle the TEC, copper and coolant together."));
  } else {
    view.main.push_back(row("Iterations", fmt(static_cast<double>(result->iterations), 0)));
  }
  if (provenance && provenance->fixedCoolantCycleDutyW) {
    view.main.push_back(row("Fixed coolant temperature",
        "from " + fmtQ(*provenance->fixedCoolantCycleDutyW) + " cycle",
        PlateResultTone::Default, "This plate run held the coolant temperature from the earlier cycle run."));
  }

  if (result->adaptive) {
    const auto& field = *result->adaptive;
    view.main.push_back(row("Discretization", "Adaptive"));
    view.main.push_back(row("Solved leaves", std::to_string(field.cells.size())));
    view.main.push_back(row("Unknowns", std::to_string(field.dofs)));
    view.main.push_back(row("Realized cell sizes", cryo::app::fmtMm(field.minCellSize, 3) + " to " +
                            cryo::app::fmtMm(field.maxCellSize, 3)));
    std::string resolution;
    switch (field.resolution) {
      case cryo::AdaptiveResolutionState::NotChecked: resolution = "not checked"; break;
      case cryo::AdaptiveResolutionState::TargetMet: resolution = "target met"; break;
      case cryo::AdaptiveResolutionState::BudgetExhausted: resolution = "budget exhausted"; break;
      case cryo::AdaptiveResolutionState::Unresolved: resolution = "unresolved"; break;
      case cryo::AdaptiveResolutionState::Cancelled: resolution = "cancelled"; break;
    }
    // E16_RESOURCE_LIMIT covers several different stops. Only this reason identifies
    // the physical-region list; a cell limit or an allocation failure needs other advice.
    if (field.resolution == cryo::AdaptiveResolutionState::BudgetExhausted &&
        field.resolutionReason.starts_with("Physical refinement request budget exhausted")) {
      resolution = "refinement region limit reached";
      const auto& policy = field.requestedPolicy;
      std::ostringstream note;
      note << "Adaptive used all " << cryo::plate::GeometryPreparationLimits{}.maxPhysicalRegions
           << " refinement regions before confirming the " << policy.temperatureTolerance
           << " K target. Temperatures are from the last completed mesh. "
              "Cell budget limits the mesh cell count separately. ";
      if (policy.markingFraction.value_or(1.0) < 1.0)
        note << "In Simulation setup, raising Marking fraction toward 1 can request fewer regions at the same tolerance.";
      else
        note << "If a larger temperature change is acceptable, increase Temperature tolerance in Simulation setup and rerun.";
      view.resolutionNote = note.str();
    }
    view.main.push_back(row("Resolution check", resolution,
        field.resolution == cryo::AdaptiveResolutionState::TargetMet ? PlateResultTone::Ok : PlateResultTone::Warning,
        "Discretization evidence only; this does not validate coolant correlations or the physical model."));
    view.main.push_back(row("Adaptive algorithm", field.algorithmVersion));
    view.main.push_back(row("Adaptive execution", field.executionBackend));
    if(field.executionDevice)view.main.push_back(row("Compute device",*field.executionDevice));
    if(field.executionFallbackReason)view.main.push_back(row("Execution fallback",*field.executionFallbackReason));
  }

  // D-V6-5: critical-severity warnings on a SUCCESSFUL result ride a banner near the headline.
  for (const cryo::SimWarning& w : result->warnings)
    if (w.severity == cryo::WarningSeverity::Critical) view.criticalBanner.push_back(w);

  // D-V6-2/D-V6-3: the coupled-forward loop section — keyed on the store's `poolFromCycle` provenance
  // (the presenter is its FIRST reader; it was write-only until v0.6) AND the result's post-assigned
  // `forwardLoop`. Both must hold: a plate-local forward run carries no forwardLoop, and a
  // non-From-cycle pool never sets poolFromCycle. Mirror of resultsPanelModel.ts.
  if (provenance != nullptr && provenance->poolFromCycle && result->forwardLoop.has_value())
    view.forwardLoop = presentForwardLoop(*result->forwardLoop, result->totalPower);

  if (!result->adaptive && provenance != nullptr && !result->solid.empty() &&
      result->T.size() == result->solid.size()) {
    const std::vector<cryo::app::JunctionEstimate> junctions =
        cryo::app::junctionEstimates(result->grid, result->solid, result->T,
                                     result->grid.origin, provenance->loadSources);
    view.junctions.reserve(junctions.size());
    for (std::size_t si = 0; si < junctions.size(); ++si) {
      // E14/M6: the estimate walks a -z column (the lowest solid voxel under an XY footprint).
      // A +z or side-face load is reported by its placement row instead; walking it would read
      // its in-plane u/v as x/y and print an unrelated temperature under the source's label.
      const cryo::HeatSourceRect& source = provenance->loadSources[si];
      // The copper under a TEC is its hot face. Its stage and contact rows carry the die temperature.
      if (source.tec || (source.face && *source.face != cryo::LoadFaceDir::NegZ)) continue;
      const cryo::app::JunctionEstimate& junction = junctions[si];
      view.junctions.push_back(row(
          junction.label, junction.columns > 0 ? fmtT(junction.meanT) : kEmDash,
          PlateResultTone::Default,
          "mean of " + std::to_string(junction.columns) + " loaded voxel columns"));
    }
  }

  if (result->contactSources.has_value()) {
    view.contacts.emplace();
    view.contacts->reserve(result->contactSources->size());
    for (std::size_t index = 0; index < result->contactSources->size(); ++index) {
      const cryo::ContactSourceResult& contact = (*result->contactSources)[index];
      const std::string label = contact.label.has_value() && !contact.label->empty()
                                    ? *contact.label
                                    : "source " + std::to_string(index + 1);
      // D-V4-1: headline is the PEAK junction (the "Max junction temperature" the solve-for limit
      // constrains) with the MEAN alongside; the mean-base rise moves to the tooltip. Composed
      // readout ⇒ manifest-exempt (the slice-hover precedent), byte-mirrored to the web results
      // panel. junctionTempPeak ≥ junctionTemp always.
      const std::string value =
          fmtT(contact.junctionTempPeak) + " peak " + kMiddleDot + " " + fmtT(contact.junctionTemp) + " avg";
      const std::string dT = fmt(contact.junctionTemp - contact.TbaseAvg, 1);
      const std::string km2w = "K" + kMiddleDot + "mm" + kSuperscriptTwo + "/W";
      // E8β (D-E8-4): a meshed on-slab source shows its split TIMs + spread ratio (presence-gated
      // on onIhs) instead of a lumped R″; a second muted "on IHS" row surfaces the meshed extras.
      // The composed detail/tooltip strings ride the composed-with-variable string-gate exemption.
      if (contact.onIhs.has_value() && *contact.onIhs) {
        const std::string t1 = fmt(contact.tim1R.value_or(0.0), 1);
        const std::string t2 = fmt(contact.tim2R.value_or(0.0), 1);
        const std::string spread = fmt(contact.spreadRatio.value_or(1.0), 2);
        const std::string tooltip = "meshed IHS " + kMiddleDot + " TIM1 " + t1 + " / TIM2 " + t2 +
                                     " " + km2w + " " + kMiddleDot + " spread " + kMultiply +
                                     spread + " over " + fmt(contact.appliedPower, 1) + " W " +
                                     kMiddleDot + " +" + dT + " K over mean base";
        view.contacts->push_back(row(label, value, PlateResultTone::Hot, tooltip));
        view.contacts->push_back(row("on IHS",
                                     kMultiply + spread + " spread " + kMiddleDot + " TIM1 " + t1 +
                                         " / TIM2 " + t2 + " " + km2w,
                                     PlateResultTone::Default, tooltip));
      } else {
        view.contacts->push_back(row(
            label, value, PlateResultTone::Hot,
            "R" + kDoublePrime + " " + fmt(contact.contactResistance, 1) + " " + km2w + " over " +
                fmt(contact.appliedPower, 1) + " W " + kMiddleDot + " +" + dT + " K over mean base"));
      }
    }
  }

  // E13/P2 (D-E13-18) per-body readouts. Present IFF the engine emitted `sourceBodies` (the P0
  // presence rule: the input carried bodies) — a present-but-EMPTY vector is preserved, exactly
  // like `contacts`. An EXCLUDED body (cellCount 0: outside the plate, a non-planar mating face,
  // overlapped by an earlier body, or a tagged component that is missing or hidden) says so in
  // place of a temperature it does not have, and its tooltip names ONLY codes that actually fired
  // (the A3/UB-2 rule). The other component codes are refusals (see plate_warning_codes.hpp): a
  // refused solve is a Failed view, so no row here can name them.
  if (result->sourceBodies.has_value()) {
    view.sourceBodies.emplace();
    view.sourceBodies->reserve(result->sourceBodies->size() * 2);
    const std::string km2w = "K" + kMiddleDot + "mm" + kSuperscriptTwo + "/W";
    for (const cryo::SourceBodyResult& body : *result->sourceBodies) {
      if (body.cellCount == 0) {
        std::string codes;
        for (const std::string_view code :
             {kSourceBodyOutsidePlate, kSourceBodyMatingNonplanar, kSourceBodyOverlap,
              kSourceBodyComponentUnresolved}) {
          if (!hasWarning(result->warnings, code)) continue;
          if (!codes.empty()) codes += ", ";
          codes += std::string(code);
        }
        view.sourceBodies->push_back(
            row(body.id, kEmDash + " not placed", PlateResultTone::Warning,
                codes.empty() ? "not placed (see the warnings below)"
                              : "not placed " + kEmDash + " see: " + codes));
      } else {
        // Composed readout ⇒ manifest-exempt (the contacts-row precedent). junctionTemp ==
        // TpeakBody by the D-E13-5 contract, so "peak" is the honest label for it.
        view.sourceBodies->push_back(
            row(body.id,
                fmtT(body.junctionTemp) + " peak " + kMiddleDot + " " + fmtT(body.TmeanBody) +
                    " mean",
                PlateResultTone::Hot,
                fmt(body.appliedPower, 1) + " W over " + std::to_string(body.cellCount) +
                    " cells " + kMiddleDot + " mating " + fmtT(body.TmatingAvg) + " " +
                    kMiddleDot + " " + body.fidelity));
      }
      if (body.interfaceR.has_value()) {
        view.sourceBodies->push_back(row("interface",
                                         "R" + kDoublePrime + " " + fmt(*body.interfaceR, 1) +
                                             " " + km2w + " " + kMiddleDot + " drop " +
                                             fmtK(body.interfaceDrop)));
      }
    }
  }

  if (result->loadPlacements) {
    view.loadPlacements.emplace();
    const auto& rows = *result->loadPlacements;
    for (const auto& placement : rows) {
      // Name ONLY the codes that concern THIS row (the A3/UB-2 rule the body rows follow). The
      // per-placement codes quote the row's own key, so they are matched on it: `Heat source
      // "<key>" landed on N cell(s)` for a rect, `Heat region "<key>" lands on ...` / `...: heat
      // region "<key>" selects no voxel ...` for a region, anchored on the engine's own prefix
      // and the closing quote so a key cannot match inside another row's text. The engine makes
      // REGION keys unique, but rect rows keep the authored label, which can repeat (a source
      // duplicated twice, a deleted-and-re-added "src 2", a free-text rename, an older design).
      // Two rows that share a key are told apart by the engine's own text only where it differs
      // (a rect's cell count); where it does not, nothing is attributed to either row and the
      // tooltip points at the warnings list. REGION_OVERLAP / REGION_OVERSUBSCRIBED /
      // LOAD_FACE_UNSUPPORTED are refusals: the solve returns before any placement row exists, so
      // no row can name them. LOAD_FACE_UNWETTED is one aggregate note caused by the non -z face
      // loads; it belongs to those rect rows.
      const bool placed = placement.cellCount > 0;
      const bool region = placement.kind == "region";
      const bool sharedKey = std::any_of(rows.begin(), rows.end(), [&](const auto& other) {
        return &other != &placement && other.kind == placement.kind && other.key == placement.key;
      });
      const bool indistinct = std::any_of(rows.begin(), rows.end(), [&](const auto& other) {
        return &other != &placement && other.kind == placement.kind && other.key == placement.key &&
               (region || other.cellCount == placement.cellCount);
      });
      const std::string quantizedText =
          region ? "Heat region \"" + placement.key + "\" lands on "
                 : "Heat source \"" + placement.key + "\" landed on " +
                       std::to_string(placement.cellCount) + " cell(s)";
      const std::string emptyText = ": heat region \"" + placement.key + "\" selects no voxel";
      const auto firedForRow = [&](std::string_view code, const std::string& text) {
        if (indistinct) return false;
        for (const cryo::SimWarning& w : result->warnings)
          if (std::string_view(w.code) == code && w.message.find(text) != std::string::npos)
            return true;
        return false;
      };
      // A face-load note is attributed only when EVERY authored source of this name is a non -z
      // face load: a -z or 2-D twin of a +z source shares the key, and rows cannot be paired to
      // sources by order (an invalid or off-plate rect has no row).
      const auto faceLoadRow = [&]() {
        if (region || provenance == nullptr) return false;
        const auto& sources = provenance->loadSources;
        bool any = false;
        for (std::size_t si = 0; si < sources.size(); ++si) {
          const std::string key = sources[si].label.value_or("rect#" + std::to_string(si));
          if (key != placement.key) continue;
          if (!sources[si].face || *sources[si].face == cryo::LoadFaceDir::NegZ) return false;
          any = true;
        }
        return any;
      };
      std::string codes;
      const auto add = [&codes](std::string_view code) {
        if (!codes.empty()) codes += ", ";
        codes += code;
      };
      if (region && !placed && firedForRow(kRegionEmpty, emptyText)) add(kRegionEmpty);
      if (placed && firedForRow(kLoadFootprintQuantized, quantizedText)) add(kLoadFootprintQuantized);
      if (hasWarning(result->warnings, kLoadFaceUnwetted) && faceLoadRow()) add(kLoadFaceUnwetted);
      const std::string value = placed
          ? fmt(placement.appliedPower, 1) + " W " + kMiddleDot + " " +
                fmt(placement.landedArea * 1e6, 2) + " mm" + kSuperscriptTwo
          : kEmDash + " not placed";
      std::string tip = std::to_string(placement.cellCount) +
          (result->adaptive ? " intersected adaptive leaves; " : " cells; " + std::to_string(placement.depthSpanCells) + " layers; ") +
          fmt(placement.fluxDensity / 1e4, 2) + " W/cm" + kSuperscriptTwo;
      if (!codes.empty()) tip += ". See: " + codes;
      if (sharedKey)
        tip += ". Another row shares this name; see the warnings below for codes not attributed here";
      view.loadPlacements->push_back(row(placement.key + " (" + placement.kind + ")", value,
          placed ? PlateResultTone::Default : PlateResultTone::Warning, tip));
    }
    // Frozen aggregate metrics mix multiple heated faces/regions; avoid implying a per-die Rjc.
    view.main[1].tooltip = "Aggregate heated-cell average. Use per-body and placement rows for local loads.";
    view.main[2].tooltip = "Aggregate heated-cell resistance; not the junction resistance of one region or face.";
  }

  // E5γ (D-E5-6) solve-for-power readout. Present IFF the result carried `solveForResult` (the
  // engine's presence rule — the SOLVEFOR_BAD_SOURCE path emits none, so no section).
  // `allowablePower`/`achievedJunctionTemp` are finite-guarded optionals (absent on a degenerate
  // path). The SOLVEFOR_* warnings ride the standard warning list and are NOT duplicated here; the
  // honest not-converged framing is a short note echoing the warning's wording, never a restated
  // solver constant. Mirror of resultsPanelModel.ts solveForPresentation.
  if (result->solveForResult.has_value()) {
    const cryo::SolveForResult& sfr = *result->solveForResult;
    const auto& stamp = result->provenance;
    const bool coupledHtc = stamp && (stamp->engineVersion == cryo::COUPLED_HTC_ENGINE_VERSION ||
                                      stamp->coupledEngineVersion == cryo::COUPLED_HTC_ENGINE_VERSION);
    const bool coupled = sfr.loop.has_value() || coupledHtc ||
                         (stamp && (stamp->engineVersion == cryo::COUPLED_ENGINE_VERSION ||
                                    stamp->coupledEngineVersion.has_value()));
    PlateSolveForView sv;
    sv.rows.push_back(row(
        coupled ? "Allowable power" : "Plate-only power",
        sfr.allowablePower.has_value() ? fmt(*sfr.allowablePower, 0) + " W" : kEmDash,
        sfr.converged ? PlateResultTone::Default : PlateResultTone::Warning));
    sv.rows.push_back(row(
        "Achieved junction",
        sfr.achievedJunctionTemp.has_value() ? fmtT(*sfr.achievedJunctionTemp) : kEmDash));
    // A refrigeration or boiling limit can bind while the die is still below the junction target.
    if (sfr.bindingConstraint.has_value()) {
      sv.rows.push_back(row("Binding constraint", bindingConstraintLabel(*sfr.bindingConstraint),
                            *sfr.bindingConstraint == "junction" ? PlateResultTone::Default
                                                                 : PlateResultTone::Warning));
    }
    // A coupled solve reports its pool and residual here when it returned finite readouts.
    // MINOR-1 (v0.5 review): surface loop.cycleConverged — on the infeasible-at-zero edge the finish()
    // forward-solve re-solves the cycle at an INFEASIBLE load, so the loop block carries a diverged
    // Newton iterate whose poolPressure/poolTemp are NOT a real operating point. Suppress the pool rows
    // to an em dash when the cycle did not converge, and tone the Cycle residual as a warning — the
    // residual is then the honest non-converged tell. Mirror of resultsPanelModel.ts.
    if (sfr.loop.has_value()) {
      const bool cycleConverged = sfr.loop->cycleConverged;
      sv.rows.push_back(row(coupledHtc ? "Evaporating pressure" : "Pool pressure",
                            cycleConverged ? fmtP(sfr.loop->poolPressure) : kEmDash));
      sv.rows.push_back(row(coupledHtc ? "Evaporating temperature" : "Pool temperature",
                            cycleConverged ? fmtT(sfr.loop->poolTemp) : kEmDash));
      sv.rows.push_back(row("Cycle residual", fmtCycleResidual(sfr.loop->cycleResidual),
                            cycleConverged ? PlateResultTone::Default : PlateResultTone::Warning));
      // D-V6-2: the stage-1 loop capacity ceiling x + the turndown floor — CYCLE-ONLY quantities that
      // hold regardless of the final re-solve's convergence, so NOT gated by the em-dash suppression
      // above. Present-IFF the engine set them. Mirror of resultsPanelModel.ts.
      if (sfr.loop->capacity.has_value())
        sv.rows.push_back(row("Loop capacity", fmt(*sfr.loop->capacity, 0) + " W",
                              PlateResultTone::Default, kLoopCapacityTooltip));
      if (sfr.loop->turndownFloor.has_value())
        sv.rows.push_back(row("Loop turndown floor", fmt(*sfr.loop->turndownFloor, 0) + " W",
                              PlateResultTone::Default, kTurndownFloorTooltip));
    }
    sv.rows.push_back(row(
        "Method", sfr.method == "affine" ? "affine (closed form)" : "bisection"));
    sv.rows.push_back(row(coupledHtc ? "Plate solves" : "Solves", fmt(static_cast<double>(sfr.solves), 0)));
    sv.rows.push_back(row("Convergence", sfr.converged ? "converged" : "not converged",
                          sfr.converged ? PlateResultTone::Ok : PlateResultTone::Warning,
                          std::nullopt, true));
    if (!sfr.converged) {
      sv.note = sfr.allowablePower.has_value()
                    ? std::string("Not converged: the allowable power is a lower bound.")
                    : std::string("Not converged: solved at the input powers.");
    }
    if (sfr.loop.has_value()) {
      sv.advisory = "The refrigeration cycle was solved at each trial heat load.";
      if (sfr.bindingConstraint.has_value() && *sfr.bindingConstraint == "loop")
        sv.advisory += " The cycle search found no higher load with a subcritical operating point.";
    } else if (coupled) {
      sv.advisory = "The coupled solve reported no refrigeration operating point.";
    } else {
      sv.advisory = "Cooling follows the plate boundary conditions. This solve did not check refrigeration capacity.";
    }
    view.solveFor = std::move(sv);
  }

  if (result->channels.has_value()) {
    view.channels =
        presentChannels(*result->channels, provenance, singlePhaseEngineVersion(*result), result->tecStages.has_value());
  }

  if (result->flooded.has_value()) {
    const cryo::FloodedChargeResult& flooded = *result->flooded;
    view.flooded = PlateFloodedView{
        {
            row("Liquid level", fmt(flooded.levelFraction * 100.0, 1) + " %"),
            row("Swell", fmt(flooded.swellFraction * 100.0, 1) + " %"),
            row("Liquid mass", fmt(flooded.liquidMassKg * 1e3, 1) + " g"),
            row("CHF ratio", fmt(flooded.chfRatio * 100.0, 1) + " %"),
        },
        flooded.converged ? std::nullopt
                          : std::optional<std::string>("level did not converge")};
  }

  // E12β: the jet-impingement CHF readout, beside the flooded CHF-margin surface. Present IFF the
  // ACCEPTED run asked for a jet (provenance) AND the solve stashed its flooded-CHF diagnostics —
  // the result alone cannot distinguish "no jet authored" from "jet authored and DROPPED", and a
  // dropped credit is exactly the case a reader must not miss. Every value comes from existing
  // fields (jetApplied / jetMultiplier / jetCapped / jetFloored / ratio); the REASONS stay with the
  // engine's JET_CHF_* warnings, which already flow to the warning list unchanged.
  if (provenance != nullptr && provenance->jetRequested && result->solveForFloodedChf.has_value()) {
    const cryo::PlateSimResult::SolveForFloodedChf& chf = *result->solveForFloodedChf;
    // The ceiling can only be stated RELATIVE to Zuber: no result field publishes the Zuber value,
    // and recomputing it here would duplicate solver knowledge in the presentation layer.
    const std::string zuber = kMultiply + " Zuber";
    // TWO DECIMALS, ALWAYS (review UB-4): these strings are twins of the web readout's
    // `.toFixed(2)` and of the engine's own "clamped to the 3.00x cap" warning, and fmt()'s Intl
    // contract strips trailing zeros ("3", "1") — so jsToFixed, not fmt, is the formatter here.
    const std::string capText = jsToFixed(cryo::plate::kJetChfMultiplierCap, 2);
    // WHOSE NUMBER IS BEING CLAMPED (review A2, the C-3 misattribution at the presentation layer).
    // The stash says the cap or the floor bound the multiplier; only the input says whether the
    // number it bound came from the correlation or from an authored chfMultiplier. On the override
    // path no correlation is evaluated AT ALL (jetChf.hpp: "no correlation input is read"), and
    // the engine's own jetChfOverrideCapped / jetChfOverrideFloored warnings — sitting in the list
    // directly below this row — say so in as many words.
    const bool authored = provenance->jetOverride.has_value();
    const std::string subject = authored ? "the authored multiplier" : "the correlation";
    const std::string clampedValue = authored ? "the authored value" : "the correlation value";
    std::string ceiling;
    std::string state;
    PlateResultTone stateTone = PlateResultTone::Ok;
    std::string ceilingTip;
    if (!chf.jetApplied) {
      // NO CREDIT: multiplier is exactly 1.0 and the ceiling is the plain Zuber value on EVERY
      // face. Never claim a credit that was refused — and never point at a warning that did not
      // fire (review A3/UB-2): a HARD DROP names its reason in JET_CHF_DROPPED, but the VAPOR-ONLY
      // solve (no submerged face) returns before the jet warnings are merged (flooded.cpp:645-669),
      // so it carries no JET_CHF_* row at all. Same honest arm, two tooltips.
      ceiling = jsToFixed(1.0, 2) + zuber + " (no credit)";
      state = "not applied";
      stateTone = PlateResultTone::Warning;
      ceilingTip =
          hasWarning(result->warnings, kJetChfDropped)
              ? "no jet credit was granted — the effective ceiling is the plain Zuber value "
                "everywhere; the JET_CHF_DROPPED warning names the reason"
              : "no jet credit was granted, and this solve ran no CHF check at all (no submerged "
                "face — an empty or vapor-only pool), so the engine states no jet reason either; "
                "the ceiling is the plain Zuber value everywhere";
    } else if (chf.jetCapped) {
      // The cap is load-bearing machinery that fires in normal operation: the honest claim is the
      // CAP, not the value it clamped (the arc's honesty rule, jetChf.hpp).
      ceiling = "capped at " + capText + zuber;
      state = "applied, capped";
      ceilingTip = subject + " asked for more and was clamped to the " + capText + kMultiply +
                   " cap — the ceiling claim is the cap, not " + clampedValue;
    } else if (chf.jetFloored) {
      // applied == true with multiplier == 1.0 is a REAL third state: the credit was granted and
      // evaluated, it simply bought nothing.
      ceiling = "floored at " + jsToFixed(1.0, 2) + zuber;
      state = "applied, floored";
      ceilingTip = subject + " came out below 1 and was floored — a jet never lowers the ceiling, "
                   "so the claim is the plain Zuber value";
    } else if (authored) {
      // The FIFTH arm (review A5): an override that neither the cap nor the floor bound IS the
      // ceiling multiple, by definition — and the reader is owed the fact that no correlation
      // stands behind it. Web twin: resultsPanelModel.ts's 'applied, authored override'.
      ceiling = jsToFixed(chf.jetMultiplier, 2) + zuber;
      state = "applied, authored override";
      ceilingTip = "an authored multiplier in force — the correlation was not evaluated "
                   "(JET_CHF_OVERRIDE); inside the jet footprint only";
    } else {
      ceiling = jsToFixed(chf.jetMultiplier, 2) + zuber;
      state = "applied";
      ceilingTip = "inside the jet footprint only — faces outside it keep the plain Zuber ceiling";
    }
    PlateJetChfView jv;
    jv.rows.push_back(row("CHF ceiling", ceiling, PlateResultTone::Default, ceilingTip));
    jv.rows.push_back(row("Jet credit", state, stateTone));
    // The margin against that ceiling, untoned: the WARNING thresholds are the engine's and are
    // already carried by FLOODED_CHF_MARGIN (whose jet arm names the ceiling and the multiplier).
    if (chf.evaluable) {
      jv.rows.push_back(row("Peak flux / ceiling", fmtChfRatio(chf.ratio), PlateResultTone::Default,
                            "peak submerged-face flux over the effective ceiling (jet-multiplied "
                            "inside the footprint, plain Zuber outside)"));
    }
    jv.hint = "Threshold check with a jet-informed ceiling.";
    view.jetChf = std::move(jv);
  }

  // E7δ bath readouts (BathResult). Level/area/duty always; the LN2-only boil-off / time-to-dry /
  // CHF-margin / peak-superheat and the dry-ice-only bath temperature are present iff the solve
  // set them (the D-E7-7 present-IFF-family rule). Mirror of resultsPanelModel.ts bathPresentation.
  if (result->bath.has_value()) {
    const cryo::BathResult& bath = *result->bath;
    // E7ε: a CLOSED loop (BATH_CONDENSER_ASSUMED) reinterprets boil-off as a vapor-generation rate
    // and surfaces the condenser duty (derived ≡ poolDuty in the UI, never a new engine field).
    // Key on the registry code constant, not a bare string literal (ui NOTE 7).
    bool closed = false;
    for (const cryo::SimWarning& w : result->warnings) {
      if (std::string_view(w.code) == kBathCondenserAssumed) { closed = true; break; }
    }
    std::vector<PlateResultRow> rows;
    rows.push_back(row("Liquid level", fmt(bath.levelFraction * 100.0, 1) + " %"));
    rows.push_back(row("Submerged area", fmt(bath.submergedArea * 1e4, 1) + " cm" + kSuperscriptTwo));
    rows.push_back(row("Pool duty", fmtQ(bath.poolDuty)));
    if (closed)
      rows.push_back(row("Condenser duty", fmtQ(bath.poolDuty), PlateResultTone::Default,
                         "Ideal condenser: duty " + std::string("\xE2\x89\xA1") + " pool duty"));
    if (bath.boiloffLh.has_value())
      rows.push_back(row(closed ? "Vapor generation" : "Boil-off", fmtBoiloff(*bath.boiloffLh)));
    if (bath.timeToDryS.has_value())
      rows.push_back(row("Time to dry", fmtTimeToDry(*bath.timeToDryS)));
    if (bath.chfRatio.has_value()) {
      const PlateResultTone tone =
          *bath.chfRatio >= cryo::plate::BATH_CHF_CRIT_RATIO   ? PlateResultTone::Critical
          : *bath.chfRatio >= cryo::plate::BATH_CHF_WARN_RATIO ? PlateResultTone::Warning
                                                               : PlateResultTone::Default;
      rows.push_back(row("CHF margin", fmtChfRatio(*bath.chfRatio), tone));
    }
    if (bath.peakWallSuperheat.has_value())
      rows.push_back(row("Peak wall superheat", fmtK(*bath.peakWallSuperheat)));
    if (bath.Tbath.has_value()) rows.push_back(row("Bath temperature", fmtT(*bath.Tbath)));
    const std::string fluid = provenance != nullptr ? provenance->bathFluid : std::string();
    view.bath = PlateBathView{bathSelectionLabel(bath.family, fluid), std::move(rows)};
  }

  // E7γ TEC stage readouts (TecStageResult). Present IFF a TEC solve produced valid stages; on
  // THERMAL RUNAWAY the stages are absent and the finite degraded field is framed explicitly.
  if (result->tecStages.has_value() && !result->tecStages->empty()) {
    PlateTecView tecView;
    for (std::size_t s = 0; s < result->tecStages->size(); ++s) {
      const cryo::TecStageResult& stage = (*result->tecStages)[s];
      std::vector<PlateResultRow> rows = {
          row("Drive current", fmt(stage.current, 2) + " A"),
          row("T cold (die)", fmtT(stage.Tc)),
          row("T hot (plate)", fmtT(stage.Th)),
          row("Cooling lift", fmtK(stage.Th - stage.Tc),
              stage.Th - stage.Tc > 0.0 ? PlateResultTone::Ok : PlateResultTone::Warning),
          row("Cold-side die load", fmtQ(stage.Qc, 1)),
          row("Heat to plate", fmtQ(stage.Qh, 1)),
          row("Electrical power", fmtQ(stage.powerElec, 1)),
      };
      if (stage.COP.has_value()) rows.push_back(row("COP", fmt(*stage.COP, 2)));
      const std::string title = stage.label.has_value() && !stage.label->empty()
                                    ? *stage.label
                                    : "TEC stage " + std::to_string(s + 1);
      tecView.stages.push_back(PlateTecStageView{title, std::move(rows)});
    }
    view.tec = std::move(tecView);
  } else {
    // No valid stages, but a TEC may be configured: frame WHY it produced none so the configured
    // TEC never silently vanishes (ui NOTE 5). Both notes key on the registry code constants (NOTE 7).
    //  - THERMAL_RUNAWAY: no steady state (composed with kEmDash, so out of the string-parity gate).
    //  - UNSUPPORTED_MODE: the stage was omitted on a deferred composition.
    bool runaway = false;
    bool unsupported = false;
    for (const cryo::SimWarning& w : result->warnings) {
      const std::string_view code(w.code);
      if (code == kTecThermalRunaway) runaway = true;
      else if (code == kTecUnsupportedMode) unsupported = true;
    }
    if (runaway) {
      view.tec = PlateTecView{{}, std::string("TEC removed ") + kEmDash + " no steady state"};
    } else if (unsupported) {
      view.tec = PlateTecView{{}, "TEC not applied in this cooling mode"};
    }
  }

  view.warnings = result->warnings;
  return view;
}

std::optional<PlateApplyStatusPresentation> presentPlateApplyStatus(
    const std::optional<cryo::app::AppState::ApplyResult>& status) {
  if (!status.has_value()) return std::nullopt;
  if (status->ok) {
    return PlateApplyStatusPresentation{
        "Applied duty + " + kDelta + "P to the cold-plate node " + kEmDash +
            " re-run the cycle to see the effect.",
        PlateResultTone::Ok};
  }
  return PlateApplyStatusPresentation{
      status->reason.empty() ? "Could not apply to the loop." : status->reason,
      PlateResultTone::Critical};
}

const PlateResultsView& presentPlateResultsCached(
    PlateResultsPresentationCache& cache,
    const std::shared_ptr<const cryo::PlateSimResult>& result, bool running,
    const cryo::app::PlateResultPresentationProvenance* provenance,
    std::string_view noPlateReason) {
  if (!result) {
    cache.owner.reset();
    const std::string wanted = noResultMessage(running, noPlateReason);
    const auto* empty = cache.view.has_value()
                            ? std::get_if<PlateResultsEmptyView>(&*cache.view)
                            : nullptr;
    if (empty == nullptr || empty->message != wanted) {
      cache.view = presentPlateResults(nullptr, running, nullptr, noPlateReason);
    }
    return *cache.view;
  }

  if (!cache.view.has_value() || !sameOwner(cache.owner, result)) {
    cache.owner = result;
    cache.view = presentPlateResults(result.get(), running, provenance);
  }
  return *cache.view;
}

}  // namespace cryostudio::ui
