// ============================================================================================
// Pure, display-ready Plate Results presentation. Renderers own layout only; this model owns
// formatting, thresholds, solve-time provenance, and the one expensive junction-grid scan.
// Mirrors src/ui/platelab/resultsPanelModel.ts.
// ============================================================================================
#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"

namespace cryostudio::ui {

enum class PlateResultTone { Default, Hot, Ok, Warning, Critical };

struct PlateResultRow {
  std::string label;
  std::string value;
  PlateResultTone tone{PlateResultTone::Default};
  std::optional<std::string> tooltip;
  bool chip{false};
  bool tooltipOnValue{false};
};

struct PlateChannelTableRow {
  std::string id;
  std::string mdotGs;
  /// E18 2D.7: the channel's ΔP with its unit, "63.5 Pa" below 1 kPa and "12.3 kPa" from there
  /// (was the bare kPa number, which read "0.1" for a waterblock channel).
  std::string deltaP;
  std::string exit;
  std::string dryout;
  PlateResultTone dryoutTone{PlateResultTone::Default};
  std::string dryoutTooltip;
  bool dryoutChip{false};
  std::string hMean;
  std::string chargeG;
};

struct PlateResultHint {
  std::string text;
  std::optional<std::string> tooltip;
  bool chip{false};
};

struct PlateChannelsView {
  std::vector<PlateResultRow> rows;
  std::optional<PlateResultHint> txvLine;
  std::vector<PlateChannelTableRow> table;
  PlateResultHint accuracy;
};

struct PlateFloodedView {
  std::vector<PlateResultRow> rows;
  std::optional<std::string> hint;
};

/// E12β jet-impingement CHF readout. Present IFF the accepted run's pool spec CARRIED a jet
/// (provenance.jetRequested) AND the solve stashed its flooded-CHF diagnostics — so a jet-less
/// flooded run is byte-unchanged, and a DROPPED credit still shows (jetApplied alone cannot tell
/// "no jet" from "jet refused"). Two facts, no more: the EFFECTIVE CEILING as a multiple of Zuber
/// — the only honest form available, since no result field publishes the Zuber value itself — and
/// the credit's state, one of FIVE arms (review A5, twinned with resultsPanelModel.ts):
/// applied / applied, capped / applied, floored / applied, authored override / not applied.
/// The engine's JET_CHF_* warnings carry the REASONS; this section never restates or pre-empts
/// them, and never points at a warning that did not fire (review A3/UB-2).
struct PlateJetChfView {
  std::vector<PlateResultRow> rows;
  std::optional<std::string> hint;
};

/// E7δ/ε bath readouts (BathResult). Title is the (family, fluid) picker label ("LN2 pot" /
/// "Dry-ice bath" / "Water bath" / "Novec 649 bath"). Closed loops relabel boil-off → vapor gen.
struct PlateBathView {
  std::string title;
  std::vector<PlateResultRow> rows;
};

/// E7γ per-stage TEC readouts.
struct PlateTecStageView {
  std::string title;
  std::vector<PlateResultRow> rows;
};

/// E7γ TEC section. `stages` empty + `note` set ⇒ the degraded thermal-runaway framing
/// ("TEC removed — no steady state"). Absent (nullopt on the ready view) ⇒ no TEC on this result.
struct PlateTecView {
  std::vector<PlateTecStageView> stages;
  std::optional<std::string> note;
};

/// E5γ (D-E5-6) solve-for-power readout. `note` is the honest not-converged framing (nullopt on a
/// clean solve). Present (nullopt on the ready view otherwise) IFF the result carried
/// `solveForResult`. Mirror of resultsPanelModel.ts PlateSolveForPresentation.
struct PlateSolveForView {
  std::vector<PlateResultRow> rows;
  std::optional<std::string> note;
  /// D-V5-5: shown when the COUPLED module produced this result (the `loop` block is present) — the
  /// allowable already incorporates the loop capacity (the cycle was re-solved at each candidate
  /// load). When the loop capacity binds (bindingConstraint == "loop") a second sentence states the
  /// cycle has no sub-critical operating point above the load. nullopt otherwise (a plate-local
  /// solve-for carries no loop block). Mirror of PlateSolveForPresentation.advisory.
  std::optional<std::string> advisory;
};

/// D-V6-2/D-V6-3: coupled-FORWARD loop readout — the HONEST floated cold-loop operating point of a
/// plain (non-solve-for) From-cycle flooded-pool run. Present-IFF the store's `poolFromCycle`
/// provenance AND the result carried `forwardLoop`. `title` is a composed, load-qualified header
/// ("Pool state (at N W)") — the D-V6-5 coherence fix. Mirror of PlateForwardLoopPresentation.
struct PlateForwardLoopView {
  std::string title;
  std::vector<PlateResultRow> rows;
};

struct PlateResultsEmptyView {
  std::string message;
};

struct PlateResultsFailedView {
  std::string error;
  std::vector<cryo::SimWarning> warnings;
};

struct PlateResultsReadyView {
  std::vector<PlateResultRow> main;
  std::optional<std::string> resolutionNote;
  /// D-V6-5: critical-severity warnings on a SUCCESSFUL result — rendered as a banner near the
  /// headline so a confident "T max" value never sits above a buried critical caveat. Empty ⇒ no
  /// banner. Mirror of PlateResultsReadyPresentation.criticalBanner (null ⇔ empty here).
  std::vector<cryo::SimWarning> criticalBanner;
  /// D-V6-2/D-V6-3: coupled-forward loop readout — present-IFF poolFromCycle AND `forwardLoop`.
  std::optional<PlateForwardLoopView> forwardLoop;
  std::vector<PlateResultRow> junctions;
  /// nullopt means the optional engine result field was absent; an empty vector preserves a
  /// present-but-empty field, matching JavaScript array truthiness in ResultsPanel.tsx.
  std::optional<std::vector<PlateResultRow>> contacts;
  /// E13/P2 (D-E13-18): per-body readouts — present IFF the result carried `sourceBodies`, the
  /// same nullopt-vs-empty distinction `contacts` keeps. Two rows per body at most: the junction
  /// headline (or the "not placed" warning for an EXCLUDED body) and, when the body carried a
  /// contact interface, its effective R″ + measured drop.
  std::optional<std::vector<PlateResultRow>> sourceBodies;
  std::optional<std::vector<PlateResultRow>> loadPlacements;
  /// E5γ solve-for-power readout — present IFF the result carried `solveForResult`.
  std::optional<PlateSolveForView> solveFor;
  std::optional<PlateChannelsView> channels;
  std::optional<PlateFloodedView> flooded;
  /// E12β jet-impingement CHF readout — see PlateJetChfView. Renders beside the flooded
  /// CHF-margin surface; nullopt on every jet-less run.
  std::optional<PlateJetChfView> jetChf;
  std::optional<PlateBathView> bath;
  /// E7γ TEC stage readouts (or the degraded runaway framing). nullopt ⇒ no TEC on this result.
  std::optional<PlateTecView> tec;
  std::vector<cryo::SimWarning> warnings;
};

using PlateResultsView =
    std::variant<PlateResultsEmptyView, PlateResultsFailedView, PlateResultsReadyView>;

/// `noPlateReason` (AppState::emptyPlateImportReason) replaces "Load a mesh" in the no-result
/// message when an import left no plate geometry; it is read only for a null result at rest.
PlateResultsView presentPlateResults(
    const cryo::PlateSimResult* result, bool running,
    const cryo::app::PlateResultPresentationProvenance* provenance,
    std::string_view noPlateReason = {});

/// The one sensible-phase rule (E17 1C.2, [F] ruling 18), shared by the Plate results panel and
/// the plate_summary / plate_channel_march exports so screen and file agree.
///
/// Decided PER CHANNEL: a channel's own ChannelResult::phase, falling back to the result-level
/// PlateChannelsResult::phase when the channel carries none. The engine sets both together
/// (single-phase and supercritical couple), and a two-phase run leaves both absent, so for every
/// result the engine produces the per-channel answer equals the result-level one.
std::optional<cryo::ChannelPhase> effectiveChannelPhase(const cryo::ChannelResult& channel,
                                                        const cryo::PlateChannelsResult& channels);

/// SinglePhase and Supercritical are both "sensible": the exit is a temperature (Tf.back()), there
/// is no superheat or quality, and dryout is inert. Absent or TwoPhase is not sensible.
bool isSensiblePhase(const std::optional<cryo::ChannelPhase>& phase);

/// isSensiblePhase(effectiveChannelPhase(channel, channels)).
bool isSensibleChannel(const cryo::ChannelResult& channel,
                       const cryo::PlateChannelsResult& channels);

/// E18 2D.7: one part of a channel's pressure-drop split. `quantity` is the plate_summary export
/// quantity (dP_friction, dP_ports, dP_accel), `label` the panel's word for it, `pascals` the value
/// the engine stored in ChannelResult::dPParts, unconverted.
struct ChannelDpSplitPart {
  const char* quantity;
  const char* label;
  double pascals;
};

/// E18 2D.7: the pressure-drop split of one channel, in screen and file order (friction, ports,
/// acceleration), shared by the Plate results panel's 'ΔP split' row and the plate_summary export
/// so screen and file agree. Read from ChannelResult::dPParts and never computed here: nullopt when
/// the channel carries none, which is every two-phase and supercritical channel and a single-phase
/// channel the pressure floor acted on or whose drop was clamped at zero ([F] rulings 30(c), 37).
/// Where it is present the three parts sum to the channel's dP.
std::optional<std::array<ChannelDpSplitPart, 3>> channelDpSplit(const cryo::ChannelResult& channel);

struct PlateApplyStatusPresentation {
  std::string text;
  PlateResultTone tone{PlateResultTone::Default};
};

std::optional<PlateApplyStatusPresentation> presentPlateApplyStatus(
    const std::optional<cryo::app::AppState::ApplyResult>& status);

/// Small-view cache keyed by shared ownership identity. The weak key deliberately cannot retain
/// a result's voxel arrays after AppState releases them.
struct PlateResultsPresentationCache {
  std::weak_ptr<const cryo::PlateSimResult> owner;
  std::optional<PlateResultsView> view;
};

const PlateResultsView& presentPlateResultsCached(
    PlateResultsPresentationCache& cache,
    const std::shared_ptr<const cryo::PlateSimResult>& result, bool running,
    const cryo::app::PlateResultPresentationProvenance* provenance,
    std::string_view noPlateReason = {});

}  // namespace cryostudio::ui
