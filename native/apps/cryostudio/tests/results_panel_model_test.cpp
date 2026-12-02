// ============================================================================================
// Direct contract tests for the pure native Plate Results presenter and weak-owner cache.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "cryo/coupled_htc_version.hpp"
#include "cryo/plate/channels/singlePhase/duct.hpp"  // kDuctModelTooltip (E18 2D.7)
#include "ui/platelab/results_panel_model.hpp"
#include "ui/platelab/plate_warning_codes.hpp"  // UI warning-code constants (ui NOTE 7)
#include "warnings_registry.hpp"                 // isRegisteredCode (core/src, public include path)

namespace {

int failures = 0;

const std::string kDegree = "\xC2\xB0";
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

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

cryo::PlateSimResult readyResult() {
  cryo::PlateSimResult result;
  result.ok = true;
  result.grid = cryo::VoxelGridInfo{2, 1, 1, 1.0, {10.0, 20.0, 30.0}};
  result.solid = {1, 1};
  result.T = {280.0f, 300.0f};
  result.Tmax = 300.0;
  result.TbaseAvg = 290.0;
  result.Rjc = 0.25;
  result.totalPower = 40.0;
  result.wettedArea = 0.01234;
  result.energyBalance = {40.0, 39.6, 0.00999};
  result.iterations = 12;
  return result;
}

cryo::PlateChannelsResult channelsResult() {
  cryo::ChannelResult channel;
  channel.id = 3;
  channel.mdot = 0.00125;
  channel.dP = 12345.0;
  channel.exitQuality = 0.0;
  channel.exitSuperheat = 8.0;
  channel.dryout = true;
  channel.dryoutMarginK = -1.25;
  channel.hMean = 2345.0;
  channel.charge = 0.004321;

  cryo::PlateChannelsResult channels;
  channels.channels = {channel};
  channels.totalDP = 12345.0;
  channels.mixedExitSuperheat = 7.0;
  channels.duty = 105.0;
  channels.converged = true;
  return channels;
}

}  // namespace

int main() {
  using cryostudio::ui::PlateResultTone;
  using cryostudio::ui::PlateResultsEmptyView;
  using cryostudio::ui::PlateResultsFailedView;
  using cryostudio::ui::PlateResultsPresentationCache;
  using cryostudio::ui::PlateResultsReadyView;
  using cryostudio::ui::PlateSolveForView;

  const auto idle = cryostudio::ui::presentPlateResults(nullptr, false, nullptr);
  const auto solving = cryostudio::ui::presentPlateResults(nullptr, true, nullptr);
  check(std::get<PlateResultsEmptyView>(idle).message ==
            "No plate result yet. Choose Run plate when the plate geometry is ready." &&
            std::get<PlateResultsEmptyView>(solving).message == "Solving" + kEllipsis,
        "empty states use exact idle/running messages");

  // E14 (D-E14-18): an import that left no plate geometry says why instead of asking for a mesh
  // the user has already loaded. Only a null result at rest reads the reason, and the cache
  // follows it when it appears or goes away.
  const std::string emptyImport = "Every visible imported component is hidden or tagged.";
  check(std::get<PlateResultsEmptyView>(
            cryostudio::ui::presentPlateResults(nullptr, false, nullptr, emptyImport)).message ==
                "No plate result yet. " + emptyImport &&
            std::get<PlateResultsEmptyView>(
                cryostudio::ui::presentPlateResults(nullptr, true, nullptr, emptyImport))
                    .message == "Solving" + kEllipsis,
        "an empty import's reason replaces 'Load a mesh' in the idle message only");
  {
    PlateResultsPresentationCache reasonCache;
    const std::shared_ptr<const cryo::PlateSimResult> none;
    const auto message = [&](std::string_view reason) {
      return std::get<PlateResultsEmptyView>(
                 cryostudio::ui::presentPlateResultsCached(reasonCache, none, false, nullptr,
                                                           reason)).message;
    };
    check(message("") == "No plate result yet. Choose Run plate when the plate geometry is ready." &&
              message(emptyImport) == "No plate result yet. " + emptyImport &&
              message("") == "No plate result yet. Choose Run plate when the plate geometry is ready.",
          "the cached empty view tracks the import reason in both directions");
  }

  cryo::PlateSimResult failed;
  failed.ok = false;
  failed.warnings.push_back({"BROKEN", cryo::WarningSeverity::Critical, "bad input"});
  auto failedView = cryostudio::ui::presentPlateResults(&failed, false, nullptr);
  check(std::get<PlateResultsFailedView>(failedView).error == "Unknown error" &&
            std::get<PlateResultsFailedView>(failedView).warnings.size() == 1,
        "failed state supplies fallback error and preserves warnings");
  failed.error = "worker failed";
  failedView = cryostudio::ui::presentPlateResults(&failed, false, nullptr);
  check(std::get<PlateResultsFailedView>(failedView).error == "worker failed",
        "failed state preserves explicit error");

  // D-V6-3: the coupled-forward OVERLOAD refusal (LOOP_CAPACITY_EXCEEDED, ok:false) renders through
  // the EXISTING failed path — the critical warning rides the failed view's warning list, and no
  // confident "T max" headline is produced. Mirror of the web resultsPanelModel.coupled.test.ts
  // refusal case (the 8 kW forward run).
  cryo::PlateSimResult refusedResult;
  refusedResult.ok = false;
  refusedResult.error = "Loop capacity exceeded";
  refusedResult.warnings.push_back(
      {"LOOP_CAPACITY_EXCEEDED", cryo::WarningSeverity::Critical, "the loop capacity is exceeded"});
  const auto refusedView = cryostudio::ui::presentPlateResults(&refusedResult, false, nullptr);
  check(std::holds_alternative<PlateResultsFailedView>(refusedView) &&
            std::get<PlateResultsFailedView>(refusedView).error == "Loop capacity exceeded" &&
            std::get<PlateResultsFailedView>(refusedView).warnings.size() == 1 &&
            std::get<PlateResultsFailedView>(refusedView).warnings[0].code ==
                "LOOP_CAPACITY_EXCEEDED",
        "D-V6-3: coupled-forward overload refusal renders via the failed path with "
        "LOOP_CAPACITY_EXCEEDED");

  cryo::app::PlateResultPresentationProvenance provenance;
  cryo::HeatSourceRect source;
  source.x = 0.0;
  source.y = 0.0;
  source.w = 1.0;
  source.d = 1.0;
  source.power = 40.0;
  source.label = "die";
  provenance.loadSources = {source};
  provenance.channelsCorrelation = cryo::BoilingCorrelation::Kandlikar;
  provenance.channelCycleContext =
      cryo::app::PlateChannelCycleContext{"loop-low", 100.0, 5.0};

  cryo::PlateSimResult result = readyResult();
  auto readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  const auto& ready = std::get<PlateResultsReadyView>(readyVariant);
  check(ready.main.size() == 8 && ready.main[0].label == "T max" &&
            ready.main[0].tone == PlateResultTone::Hot &&
            ready.main[3].value == "10 K" && ready.main[6].value == "1 %" &&
            ready.main[6].tone == PlateResultTone::Ok,
        "ready main rows own arithmetic, formatting, and strict balance tone");
  check(ready.junctions.size() == 1 && ready.junctions[0].label == "die" &&
            ready.junctions[0].value == "6.9 " + kDegree + "C" &&
            ready.junctions[0].tooltip ==
                std::optional<std::string>("mean of 1 loaded voxel columns"),
        "junction projection uses result origin plus solve-time local sources");
  {
    auto snapshot = provenance;
    snapshot.fixedCoolantCycleDutyW = 300.0;
    const auto held = cryostudio::ui::presentPlateResults(&result, false, &snapshot);
    const auto& rows = std::get<PlateResultsReadyView>(held).main;
    check(rows.size() == 9 && rows.back().label == "Fixed coolant temperature" &&
              rows.back().value == "from 300 W cycle",
          "the forward result identifies the cycle duty that supplied its fixed temperature");
  }

  result.energyBalance.relError = 0.01;
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).main[6].tone ==
            PlateResultTone::Warning,
        "exactly one-percent energy imbalance warns");
  result.energyBalance.relError = std::numeric_limits<double>::quiet_NaN();
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).main[6].value == kEmDash &&
            std::get<PlateResultsReadyView>(readyVariant).main[6].tone ==
                PlateResultTone::Warning,
        "non-finite energy balance never renders NaN");

  result = readyResult();
  source.x = 50.0;
  provenance.loadSources = {source};
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).junctions.size() == 1 &&
            std::get<PlateResultsReadyView>(readyVariant).junctions[0].value == kEmDash,
        "valid but off-grid sources retain an em-dash junction row");
  result.T.clear();
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).junctions.empty(),
        "mismatched result arrays suppress the junction scan");

  // E14/M6: the junction estimate is a -z column walk. A +z or side-face load is reported by its
  // placement row and gets NO junction row (its u/v would be read as x/y); the -z rows keep their
  // positional "source N" fallback labels.
  result = readyResult();
  {
    cryo::HeatSourceRect plain = source;
    plain.x = 0.0;
    plain.label = std::nullopt;
    cryo::HeatSourceRect top = plain;
    top.face = cryo::LoadFaceDir::PosZ;
    top.label = "top";
    cryo::HeatSourceRect side = plain;
    side.face = cryo::LoadFaceDir::PosX;
    side.label = "side";
    cryo::HeatSourceRect bottom = plain;
    bottom.face = cryo::LoadFaceDir::NegZ;
    bottom.x = 1.0;
    provenance.loadSources = {plain, top, side, bottom};
    const auto faceVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const auto& faceReady = std::get<PlateResultsReadyView>(faceVariant);
    check(faceReady.junctions.size() == 2 && faceReady.junctions[0].label == "source 1" &&
              faceReady.junctions[0].value == "6.9 " + kDegree + "C" &&
              faceReady.junctions[1].label == "source 4" &&
              faceReady.junctions[1].value == "26.9 " + kDegree + "C",
          "face loads get no -z junction row; -z rows keep their labels and columns");
  }

  result = readyResult();
  cryo::ContactSourceResult contact;
  contact.label = "";
  contact.TbaseAvg = 300.0;
  contact.appliedPower = 25.0;
  contact.contactResistance = 12.5;
  contact.junctionTemp = 303.0;
  contact.junctionTempPeak = 305.15;  // D-V4-1: peak 32 °C vs mean 29.9 °C
  result.contactSources = std::vector<cryo::ContactSourceResult>{contact};
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).contacts.has_value() &&
            (*std::get<PlateResultsReadyView>(readyVariant).contacts)[0].label == "source 1" &&
            (*std::get<PlateResultsReadyView>(readyVariant).contacts)[0].value ==
                "32 " + kDegree + "C peak " + kMiddleDot + " 29.9 " + kDegree + "C avg" &&
            (*std::get<PlateResultsReadyView>(readyVariant).contacts)[0].tooltip ==
                std::optional<std::string>("R" + kDoublePrime + " 12.5 K" + kMiddleDot +
                                           "mm" + kSuperscriptTwo + "/W over 25 W " + kMiddleDot +
                                           " +3 K over mean base"),
        "contact rows own fallback labels, PEAK/avg headline, and tooltip");
  result.contactSources = std::vector<cryo::ContactSourceResult>{};
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).contacts.has_value() &&
            std::get<PlateResultsReadyView>(readyVariant).contacts->empty(),
        "present-empty contact field remains distinct from absence");
  result.contactSources.reset();
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(!std::get<PlateResultsReadyView>(readyVariant).contacts.has_value(),
        "absent contact field remains absent");

  // E8β: a meshed on-slab source emits the junction row + an "on IHS" detail row (mirror of
  // resultsPanelModel.test.ts). The composed detail/tooltip ride the composed-with-variable gate
  // exemption; the "on IHS" literal is manifest-gated.
  {
    result = readyResult();
    cryo::ContactSourceResult meshed;
    meshed.label = "die";
    meshed.TbaseAvg = 315.15;
    meshed.appliedPower = 200.0;
    meshed.contactResistance = 0.0;  // ignored on-slab
    meshed.junctionTemp = 320.15;
    meshed.junctionTempPeak = 323.15;  // D-V4-1: peak 50 °C vs mean 47 °C
    meshed.onIhs = true;
    meshed.spreadRatio = 1.5;
    meshed.tim1R = 2.0;
    meshed.tim2R = 4.0;
    result.contactSources = std::vector<cryo::ContactSourceResult>{meshed};
    const auto meshedVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const auto& rows = *std::get<PlateResultsReadyView>(meshedVariant).contacts;
    const std::string km2w = "K" + kMiddleDot + "mm" + kSuperscriptTwo + "/W";
    const std::string tooltip = "meshed IHS " + kMiddleDot + " TIM1 2 / TIM2 4 " + km2w + " " +
                                kMiddleDot + " spread " + kMultiply + "1.5 over 200 W " + kMiddleDot +
                                " +5 K over mean base";
    check(rows.size() == 2, "E8β: one meshed source ⇒ two presentation rows");
    check(rows.size() == 2 && rows[0].label == "die" &&
              rows[0].value == "50 " + kDegree + "C peak " + kMiddleDot + " 47 " + kDegree + "C avg" &&
              rows[0].tooltip == std::optional<std::string>(tooltip),
          "E8β: the junction row carries the PEAK/avg headline + the meshed tooltip");
    check(rows.size() == 2 && rows[1].label == "on IHS" &&
              rows[1].value == kMultiply + "1.5 spread " + kMiddleDot + " TIM1 2 / TIM2 4 " + km2w &&
              rows[1].tooltip == std::optional<std::string>(tooltip),
          "E8β: the 'on IHS' detail row surfaces spread + split TIMs");
  }

  // ==========================================================================================
  // E13/P2 (D-E13-18) per-body result rows. Present-IFF the engine emitted `sourceBodies`; a
  // placed body gets the peak/mean headline (+ an interface row when it carried one) and an
  // EXCLUDED body says "not placed" with a tooltip naming ONLY codes that actually fired.
  // ==========================================================================================
  {
    const std::string km2w = "K" + kMiddleDot + "mm" + kSuperscriptTwo + "/W";
    result = readyResult();
    check(!std::get<PlateResultsReadyView>(
               cryostudio::ui::presentPlateResults(&result, false, nullptr))
               .sourceBodies.has_value(),
          "E13: an absent sourceBodies field stays absent");
    result.sourceBodies = std::vector<cryo::SourceBodyResult>{};
    {
      const auto emptyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      const auto& emptyReady = std::get<PlateResultsReadyView>(emptyVariant);
      check(emptyReady.sourceBodies.has_value() && emptyReady.sourceBodies->empty(),
            "E13: a present-but-empty sourceBodies field is preserved (the contacts rule)");
    }

    cryo::SourceBodyResult die;
    die.id = "gpu-0";
    die.appliedPower = 100.0;
    die.cellCount = 4800;
    die.TmeanBody = 311.15;   // 38 °C
    die.TpeakBody = 318.15;   // 45 °C
    die.TmatingAvg = 308.15;  // 35 °C
    die.interfaceR = 17.5;
    die.interfaceDrop = 2.4;
    die.junctionTemp = 318.15;
    die.fidelity = "p1-in-matrix";
    result.sourceBodies = std::vector<cryo::SourceBodyResult>{die};
    {
      const auto variant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      const auto& rows = *std::get<PlateResultsReadyView>(variant).sourceBodies;
      check(rows.size() == 2, "E13: a placed body with an interface ⇒ two rows");
      check(rows.size() == 2 && rows[0].label == "gpu-0" &&
                rows[0].tone == PlateResultTone::Hot &&
                rows[0].value == "45 " + kDegree + "C peak " + kMiddleDot + " 38 " + kDegree +
                                     "C mean",
            "E13: the body headline is peak · mean");
      check(rows.size() == 2 &&
                rows[0].tooltip ==
                    std::optional<std::string>("100 W over 4800 cells " + kMiddleDot +
                                               " mating 35 " + kDegree + "C " + kMiddleDot +
                                               " p1-in-matrix"),
            "E13: the body tooltip carries power, cells, the mating mean and the fidelity tier");
      check(rows.size() == 2 && rows[1].label == "interface" &&
                rows[1].tone == PlateResultTone::Default &&
                rows[1].value == "R" + kDoublePrime + " 17.5 " + km2w + " " + kMiddleDot +
                                     " drop 2.4 K",
            "E13: the interface row carries the EFFECTIVE R″ and the measured drop");
    }
    // No interface ⇒ no second row.
    {
      cryo::SourceBodyResult bare = die;
      bare.interfaceR.reset();
      bare.interfaceDrop = 0.0;
      bare.fidelity = "p0-geometry";
      result.sourceBodies = std::vector<cryo::SourceBodyResult>{bare};
      const auto variant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      check(std::get<PlateResultsReadyView>(variant).sourceBodies->size() == 1,
            "E13: the interface row is present-IFF interfaceR");
    }
    // Excluded (cellCount 0): the tooltip names only the codes that FIRED.
    {
      cryo::SourceBodyResult dropped;
      dropped.id = "gpu-1";
      dropped.cellCount = 0;
      result.sourceBodies = std::vector<cryo::SourceBodyResult>{dropped};
      result.warnings.clear();
      auto variant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      const auto& silent = *std::get<PlateResultsReadyView>(variant).sourceBodies;
      check(silent.size() == 1 && silent[0].value == kEmDash + " not placed" &&
                silent[0].tone == PlateResultTone::Warning &&
                silent[0].tooltip ==
                    std::optional<std::string>("not placed (see the warnings below)"),
            "E13: an excluded body with no matching warning points at the list, not a code");

      cryo::SimWarning overlap;
      overlap.code = std::string(cryostudio::ui::kSourceBodyOverlap);
      overlap.severity = cryo::WarningSeverity::Warning;
      cryo::SimWarning unrelated;
      unrelated.code = "SOURCE_BODY_TOO_THIN";  // fired, but NOT an exclusion reason
      unrelated.severity = cryo::WarningSeverity::Warning;
      result.warnings = {unrelated, overlap};
      variant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      const auto& named = *std::get<PlateResultsReadyView>(variant).sourceBodies;
      check(named.size() == 1 &&
                named[0].tooltip == std::optional<std::string>("not placed " + kEmDash +
                                                               " see: SOURCE_BODY_OVERLAP"),
            "E13: the excluded tooltip lists only FIRED exclusion codes (A3/UB-2)");

      cryo::SimWarning outside;
      outside.code = std::string(cryostudio::ui::kSourceBodyOutsidePlate);
      outside.severity = cryo::WarningSeverity::Warning;
      result.warnings = {overlap, outside};  // engine order is irrelevant — the list order is fixed
      variant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      const auto& both = *std::get<PlateResultsReadyView>(variant).sourceBodies;
      check(both.size() == 1 &&
                both[0].tooltip ==
                    std::optional<std::string>("not placed " + kEmDash +
                                               " see: SOURCE_BODY_OUTSIDE_PLATE, "
                                               "SOURCE_BODY_OVERLAP"),
            "E13: two fired codes join in the fixed OUTSIDE/NONPLANAR/OVERLAP order");
      // E14/M4: a tagged component that is missing or hidden is not placed with its own code (a
      // WARNING, so the solve ran and this row exists); the row names it instead of pointing at
      // the list. The four component refusals are Critical, so they only ever reach the Failed
      // view.
      cryo::SimWarning unresolved;
      unresolved.code = std::string(cryostudio::ui::kSourceBodyComponentUnresolved);
      unresolved.severity = cryo::WarningSeverity::Warning;
      result.warnings = {unresolved};
      variant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      check(std::get<PlateResultsReadyView>(variant).sourceBodies->at(0).tooltip ==
                std::optional<std::string>("not placed " + kEmDash +
                                           " see: SOURCE_BODY_COMPONENT_UNRESOLVED"),
            "E14: a missing or hidden component's row names SOURCE_BODY_COMPONENT_UNRESOLVED");
      result.warnings = {unresolved, overlap};
      variant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      check(std::get<PlateResultsReadyView>(variant).sourceBodies->at(0).tooltip ==
                std::optional<std::string>("not placed " + kEmDash +
                                           " see: SOURCE_BODY_OVERLAP, "
                                           "SOURCE_BODY_COMPONENT_UNRESOLVED"),
            "E14: the component code joins after the box exclusion codes");
      result.warnings.clear();
    }
    result.sourceBodies.reset();
  }

  const std::string plateOnlyAdvisory =
      "Cooling follows the plate boundary conditions. This solve did not check refrigeration capacity.";
  result = readyResult();
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(!std::get<PlateResultsReadyView>(readyVariant).solveFor.has_value(),
        "solve-for section is absent unless the result carried solveForResult");
  {
    cryo::SolveForResult sfr;
    sfr.label = "GPU die";
    sfr.method = "affine";
    sfr.solves = 3;
    sfr.converged = true;
    sfr.allowablePower = 247.498;
    sfr.achievedJunctionTemp = 275.0;
    result.solveForResult = sfr;
    readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const PlateSolveForView& view = *std::get<PlateResultsReadyView>(readyVariant).solveFor;
    check(view.rows.size() == 5 && view.rows[0].label == "Plate-only power" &&
              view.rows[0].value == "247 W" && view.rows[0].tone == PlateResultTone::Default &&
              view.rows[1].label == "Achieved junction" &&
              view.rows[1].value == "1.9 " + kDegree + "C" &&
              view.rows[2].label == "Method" && view.rows[2].value == "affine (closed form)" &&
              view.rows[3].label == "Solves" && view.rows[3].value == "3" &&
              view.rows[4].label == "Convergence" && view.rows[4].value == "converged" &&
              view.rows[4].chip && view.rows[4].tone == PlateResultTone::Ok &&
              !view.note.has_value() && view.advisory == plateOnlyAdvisory,
          "a converged standalone solve labels the wattage and explains the unchecked refrigeration capacity");
  }
  {
    cryo::SolveForResult sfr;
    sfr.label = "die";
    sfr.method = "bisection";
    sfr.solves = 3;
    sfr.converged = false;
    sfr.allowablePower = 1e6;
    result.solveForResult = sfr;
    readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const PlateSolveForView& view = *std::get<PlateResultsReadyView>(readyVariant).solveFor;
    check(view.rows[0].label == "Plate-only power" && view.advisory == plateOnlyAdvisory &&
              view.rows[0].value == "1,000,000 W" && view.rows[0].tone == PlateResultTone::Warning &&
              view.rows[1].value == kEmDash && view.rows[2].value == "bisection" &&
              view.rows[4].tone == PlateResultTone::Warning &&
              view.note == std::optional<std::string>(
                               "Not converged: the allowable power is a lower bound."),
          "not-converged lower-bound: warning tone + honest lower-bound note");
  }
  {
    cryo::SolveForResult sfr;
    sfr.label = "die";
    sfr.method = "bisection";
    sfr.solves = 4;
    sfr.converged = false;
    result.solveForResult = sfr;  // allowablePower + achievedJunctionTemp absent (degenerate)
    readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const PlateSolveForView& view = *std::get<PlateResultsReadyView>(readyVariant).solveFor;
    check(view.rows[0].label == "Plate-only power" && view.rows[0].value == kEmDash &&
              view.advisory == plateOnlyAdvisory &&
              view.note == std::optional<std::string>("Not converged: solved at the input powers."),
          "degenerate not-converged: no allowable power, solved-at-input-powers note");

    auto incompleteCoupled = result;
    incompleteCoupled.provenance.emplace().coupledEngineVersion = cryo::COUPLED_ENGINE_VERSION;
    const auto coupledVariant = cryostudio::ui::presentPlateResults(&incompleteCoupled, false, nullptr);
    const auto& coupled = *std::get<PlateResultsReadyView>(coupledVariant).solveFor;
    check(coupled.rows.size() == 5 && coupled.rows[0].label == "Allowable power" &&
              coupled.rows[0].value == kEmDash && coupled.note == view.note &&
              coupled.advisory == "The coupled solve reported no refrigeration operating point.",
          "a stamped coupled solve without a loop readout preserves nonconvergence and reports its missing operating point");
  }
  {
    // A local boiling limit can bind even when the input pool conditions came from a prior cycle.
    cryo::SolveForResult sfr;
    sfr.label = "die";
    sfr.method = "bisection";
    sfr.solves = 17;
    sfr.converged = true;
    sfr.allowablePower = 367.0;
    sfr.achievedJunctionTemp = 275.0;
    sfr.bindingConstraint = std::string("chf");
    result.solveForResult = sfr;
    const std::optional<cryo::app::PlateChannelCycleContext> savedCtx = provenance.channelCycleContext;
    provenance.channelCycleContext = std::nullopt;
    for (bool poolFromCycle : {true, false}) {
      provenance.poolFromCycle = poolFromCycle;
      readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
      const PlateSolveForView& view = *std::get<PlateResultsReadyView>(readyVariant).solveFor;
      // Row order: allowable, achieved, BINDING CONSTRAINT, method, solves, convergence (no loop rows).
      check(view.rows.size() == 6 && view.rows[2].label == "Binding constraint" &&
                view.rows[2].value == "critical heat flux" &&
                view.rows[2].tone == PlateResultTone::Warning,
            "plate-local CHF-binding: binding-constraint row (warning tone), no loop rows");
      check(view.rows[0].label == "Plate-only power" && view.advisory == plateOnlyAdvisory,
            "pool source provenance cannot turn a plate-only solve into a cycle capacity check");
    }
    provenance.channelCycleContext = savedCtx;
    provenance.poolFromCycle = false;
  }
  {
    // Follow a plate-local result through the app's flooded-from-cycle provenance path.
    cryo::app::AppState s;
    auto mesh = std::make_shared<cryo::TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("pool.stl"));
    s.plate.wettedMode = cryo::WettedMode::FloodedPool;
    s.plate.channels.source = cryo::app::ChannelsSource::FromCycle;
    auto cyc = std::make_shared<cryo::SystemResult>();
    cyc->ok = true;
    cryo::LoopResult loop;
    loop.loopId = "cascade-low";
    loop.refrigerant = "R1150";
    loop.Pe = 521600;
    loop.Te = 203.35;
    cyc->loops.push_back(loop);
    s.cycleResult = cyc;
    s.engineReady({});
    auto req = s.beginRunPlate();
    check(req.has_value(), "e2e: flooded-from-cycle beginRunPlate assembles");
    auto solved = std::make_shared<cryo::PlateSimResult>(readyResult());
    cryo::SolveForResult sfr;
    sfr.label = "die";
    sfr.method = "bisection";
    sfr.solves = 17;
    sfr.converged = true;
    sfr.allowablePower = 367.0;
    sfr.achievedJunctionTemp = 275.0;
    sfr.bindingConstraint = std::string("chf");
    solved->solveForResult = sfr;
    check(req.has_value() && s.finishRunPlate(req->token, solved), "e2e: finishRunPlate accepts");
    check(s.plate.resultPresentationProvenance.has_value() &&
              s.plate.resultPresentationProvenance->poolFromCycle,
          "e2e: the app-state-built provenance carries poolFromCycle");
    const auto e2eVariant = cryostudio::ui::presentPlateResults(
        s.plate.result.get(), false, &*s.plate.resultPresentationProvenance);
    const PlateSolveForView& e2eView = *std::get<PlateResultsReadyView>(e2eVariant).solveFor;
    check(e2eView.rows[0].label == "Plate-only power" && e2eView.advisory == plateOnlyAdvisory,
          "a saved result without a loop readout retains its plate-only scope");
  }
  {
    // D-V5-5: a COUPLED result carries the `loop` readout block. The presenter adds the Pool
    // pressure / Pool temperature / Cycle residual rows and the coupled advisory; when the loop
    // capacity binds it uses the "loop capacity" binding label (warning tone) and appends the
    // loop-binds sentence. The native presenter test hand-assembles the loop block by convention —
    // the REAL coupled run is gated in libs/coupled/tests + the web coupled presentation test
    // (resultsPanelModel.coupled.test.ts). Mirror of that web test.
    cryo::SolveForResult sfr;
    sfr.label = "die";
    sfr.method = "bisection";
    sfr.solves = 21;
    sfr.converged = true;
    sfr.allowablePower = 512.0;
    sfr.achievedJunctionTemp = 300.0;
    sfr.bindingConstraint = std::string("loop");
    cryo::SolveForLoopReadout loop;
    loop.poolPressure = 500000.0;  // fmtP → "5 bar"
    loop.poolTemp = 173.15;        // fmtT → "-100 °C"
    loop.cycleResidual = 1e-8;     // toExponential(2) → "1.00e-8"
    loop.cycleConverged = true;
    sfr.loop = loop;
    result.solveForResult = sfr;
    const auto loopVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const PlateSolveForView& lv = *std::get<PlateResultsReadyView>(loopVariant).solveFor;
    // Row order: allowable, achieved, BINDING, Pool pressure, Pool temperature, Cycle residual,
    // method, solves, convergence.
    check(lv.rows.size() == 9 && lv.rows[0].label == "Allowable power" && lv.rows[2].label == "Binding constraint" &&
              lv.rows[2].value == "loop capacity" && lv.rows[2].tone == PlateResultTone::Warning,
          "loop-binding coupled: 'loop capacity' binding row with warning tone");
    check(lv.rows[3].label == "Pool pressure" && lv.rows[3].value == "5 bar" &&
              lv.rows[4].label == "Pool temperature" &&
              lv.rows[4].value == "-100 " + kDegree + "C" &&
              lv.rows[5].label == "Cycle residual" && lv.rows[5].value == "1.00e-8",
          "coupled loop rows: pool pressure (bar), pool temperature (°C), cycle residual (exponential)");
    check(lv.advisory == "The refrigeration cycle was solved at each trial heat load. "
                         "The cycle search found no higher load with a subcritical operating point.",
          "loop-binding coupled: base advisory + loop-binds sentence");
    for (const bool nested : {false, true}) {
      auto htc = result;
      auto& stamp = htc.provenance.emplace();
      if (nested) stamp.coupledEngineVersion = cryo::COUPLED_HTC_ENGINE_VERSION;
      else stamp.engineVersion = cryo::COUPLED_HTC_ENGINE_VERSION;
      const auto htcVariant = cryostudio::ui::presentPlateResults(&htc, false, nullptr);
      const auto& hv = *std::get<PlateResultsReadyView>(htcVariant).solveFor;
      check(hv.rows[0].label == "Allowable power" && hv.rows[2].value == "loop capacity" &&
                hv.rows[3].label == "Evaporating pressure" && hv.rows[3].value == "5 bar" &&
                hv.rows[4].label == "Evaporating temperature" && hv.rows[4].value == "-100 " + kDegree + "C" &&
                hv.rows[7].label == "Plate solves",
            "both HTC engine stamp positions identify the cold-stage refrigerant at the accepted duty");
    }
    // A junction/chf coupled result (loop block present, binding not 'loop') keeps the loop rows but
    // shows only the BASE advisory.
    sfr.bindingConstraint = std::string("chf");
    result.solveForResult = sfr;
    const auto chfVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const PlateSolveForView& cv = *std::get<PlateResultsReadyView>(chfVariant).solveFor;
    check(cv.rows.size() == 9 && cv.rows[2].value == "critical heat flux" &&
              cv.rows[3].label == "Pool pressure" &&
              cv.advisory == "The refrigeration cycle was solved at each trial heat load.",
          "plate-bound coupled: loop rows present, base advisory only (no loop-binds sentence)");
  }
  {
    // MINOR-1 (v0.5 review): a coupled result whose final cycle did NOT converge (the
    // infeasible-at-zero edge — the finish() re-solve runs at an INFEASIBLE load, leaving a diverged
    // Newton iterate). The presenter SUPPRESSES the Pool pressure / Pool temperature rows to an em
    // dash (that iterate is not a real operating point) and tones the Cycle residual as a warning —
    // the residual is the honest non-converged tell. Hand-assembled by convention (NOTE-8: the native
    // presenter is a unit test); the REAL infeasible-at-zero run is gated web-side in
    // resultsPanelModel.coupled.test.ts. Mirror of that test's assertions.
    cryo::SolveForResult sfr;
    sfr.label = "die";
    sfr.method = "bisection";
    sfr.solves = 1;
    sfr.converged = true;
    sfr.allowablePower = 0.0;
    sfr.achievedJunctionTemp = 248.5;
    sfr.bindingConstraint = std::string("loop");
    cryo::SolveForLoopReadout loop;
    loop.poolPressure = 1209335.0;  // the diverged iterate — must NOT surface
    loop.poolTemp = 227.2;          // the diverged iterate — must NOT surface
    loop.cycleResidual = 0.9896;    // toExponential(2) → "9.90e-1" (still shown, toned warning)
    loop.cycleConverged = false;
    sfr.loop = loop;
    result.solveForResult = sfr;
    const auto ncVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const PlateSolveForView& ncv = *std::get<PlateResultsReadyView>(ncVariant).solveFor;
    check(ncv.rows.size() == 9 && ncv.rows[3].label == "Pool pressure" &&
              ncv.rows[3].value == kEmDash && ncv.rows[4].label == "Pool temperature" &&
              ncv.rows[4].value == kEmDash,
          "non-converged coupled loop: pool pressure/temperature suppressed to an em dash");
    check(ncv.rows[5].label == "Cycle residual" && ncv.rows[5].value == "9.90e-1" &&
              ncv.rows[5].tone == PlateResultTone::Warning,
          "non-converged coupled loop: cycle residual shown but toned as a warning");
  }
  {
    // D-V6-2: the coupled loop block carries the stage-1 loop capacity ceiling x + the turndown
    // floor. The presenter renders them as first-class rows AFTER the pool/residual rows and NOT
    // gated by the em-dash suppression (they are cycle-only quantities, valid regardless of the final
    // re-solve). The capacity is a Q_total (imposed-load ceiling), NOT the allowable — the tooltip
    // says so; the turndown floor is a numeric solver limit, not a validated compressor minimum.
    // Hand-assembled by the native presenter-test convention; the REAL two-stage run is gated
    // web-side in resultsPanelModel.coupled.test.ts. Mirror of that web test.
    cryo::SolveForResult sfr;
    sfr.label = "GPU die";
    sfr.method = "bisection";
    sfr.solves = 12;
    sfr.converged = true;
    sfr.allowablePower = 269.0;
    sfr.achievedJunctionTemp = 300.0;
    sfr.bindingConstraint = std::string("loop");
    cryo::SolveForLoopReadout loop;
    loop.poolPressure = 521600.0;
    loop.poolTemp = 203.35;
    loop.cycleResidual = 1e-9;
    loop.cycleConverged = true;
    loop.capacity = 329.4;      // stage-1 ceiling x (Q_total) → fmt(_, 0) = "329"
    loop.turndownFloor = 2.25;  // numeric solver limit → fmt(_, 0) = "2"
    sfr.loop = loop;
    result.solveForResult = sfr;
    const auto capVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const PlateSolveForView& cv = *std::get<PlateResultsReadyView>(capVariant).solveFor;
    // Row order: allowable, achieved, BINDING, Pool pressure, Pool temperature, Cycle residual,
    // Loop capacity, Loop turndown floor, method, solves, convergence.
    check(cv.rows.size() == 11 && cv.rows[6].label == "Loop capacity" && cv.rows[6].value == "329 W" &&
              cv.rows[6].tooltip ==
                  std::optional<std::string>(
                      "Highest total heat load at which the cycle search found a subcritical operating point."),
          "D-V6-2: coupled loop block renders the Loop capacity row (Q_total ceiling) with tooltip");
    check(cv.rows.size() == 11 && cv.rows[7].label == "Loop turndown floor" &&
              cv.rows[7].value == "2 W" &&
              cv.rows[7].tone == PlateResultTone::Default &&
              cv.rows[7].tooltip == std::optional<std::string>(
                                        "Numeric solver limit, not a validated compressor minimum."),
          "D-V6-2: coupled loop block renders the Loop turndown floor row (numeric-limit tooltip)");
  }
  result.solveForResult.reset();

  {
    // D-V6-3/D-V6-5: a coupled-forward result carries `forwardLoop`. The presenter renders a
    // load-labeled "Pool state (at N W)" section keyed on provenance.poolFromCycle (the presenter is
    // its FIRST reader — write-only until v0.6). Hand-assembled by convention; the REAL
    // coupled-forward run is gated web-side. Mirror of resultsPanelModel.coupled.test.ts.
    result = readyResult();  // totalPower = 40 → "Pool state (at 40 W)"
    cryo::CoupledForwardLoop fl;
    fl.poolPressure = 73300.0;
    fl.poolTemp = 164.05;
    fl.cycleResidual = 1e-9;  // fmtCycleResidual → "1.00e-9"
    fl.cycleConverged = true;
    result.forwardLoop = fl;
    provenance.poolFromCycle = true;
    const auto fwdVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
    const auto& fwdReady = std::get<PlateResultsReadyView>(fwdVariant);
    check(fwdReady.forwardLoop.has_value() &&
              fwdReady.forwardLoop->title == "Pool state (at 40 W)" &&
              fwdReady.forwardLoop->rows.size() == 3 &&
              fwdReady.forwardLoop->rows[0].label == "Pool pressure" &&
              fwdReady.forwardLoop->rows[1].label == "Pool temperature" &&
              fwdReady.forwardLoop->rows[2].label == "Cycle residual" &&
              fwdReady.forwardLoop->rows[2].value == "1.00e-9",
          "D-V6-3/5: coupled-forward result renders the load-labeled Pool state section");
    // The poolFromCycle READER gate: without the flag (or with absent provenance), no section.
    provenance.poolFromCycle = false;
    check(!std::get<PlateResultsReadyView>(
               cryostudio::ui::presentPlateResults(&result, false, &provenance))
               .forwardLoop.has_value(),
          "D-V6-3: forward-loop section suppressed when poolFromCycle is false");
    check(!std::get<PlateResultsReadyView>(
               cryostudio::ui::presentPlateResults(&result, false, nullptr))
               .forwardLoop.has_value(),
          "D-V6-3: forward-loop section suppressed when provenance is absent");
    result.forwardLoop.reset();
  }

  {
    // D-V6-5: critical-severity warnings on a SUCCESSFUL result surface as a banner near the headline
    // (the inspect-forward-honesty A4/C2 gap). Pure warning-filter logic; the real-run deep-vacuum
    // HIGH_PRESSURE_RATIO-critical case is gated web-side. Mirror of resultsPanelModel.test.ts.
    result = readyResult();
    cryo::SimWarning info{"SUBATMOSPHERIC_EVAP", cryo::WarningSeverity::Info, "below 1 atm"};
    cryo::SimWarning warn{"LOOP_DEEP_VACUUM", cryo::WarningSeverity::Warning, "deep vacuum"};
    cryo::SimWarning crit{"HIGH_PRESSURE_RATIO", cryo::WarningSeverity::Critical, "pressure ratio critical"};
    result.warnings = {info, warn};
    check(std::get<PlateResultsReadyView>(
              cryostudio::ui::presentPlateResults(&result, false, nullptr))
              .criticalBanner.empty(),
          "D-V6-5: a successful result with no critical warning shows no banner");
    result.warnings = {info, warn, crit};
    const auto bannerVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
    const auto& bannerReady = std::get<PlateResultsReadyView>(bannerVariant);
    check(bannerReady.criticalBanner.size() == 1 &&
              bannerReady.criticalBanner[0].code == "HIGH_PRESSURE_RATIO",
          "D-V6-5: a successful result with a critical warning surfaces it in the banner");
    result.warnings.clear();
  }

  result.channels = channelsResult();
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  const auto& channels = *std::get<PlateResultsReadyView>(readyVariant).channels;
  check(channels.rows.size() == 5 && channels.rows[1].tone == PlateResultTone::Default &&
            channels.rows[2].chip && channels.rows[2].tone == PlateResultTone::Ok,
        "five-percent duty boundary stays unflagged and convergence is a chip");
  check(channels.txvLine.has_value() &&
            channels.txvLine->text ==
                "exit SH vs TXV setpoint: 7 K vs 5 K (2 K off)",
        "TXV line uses captured matching-loop setpoint");
  check(channels.table.size() == 1 && channels.table[0].mdotGs == "1.25" &&
            channels.table[0].deltaP == "12.3 kPa" && channels.table[0].exit == "x 0" &&
            channels.table[0].dryout == "dryout" && channels.table[0].dryoutChip &&
            channels.table[0].dryoutTone == PlateResultTone::Warning &&
            channels.table[0].dryoutTooltip == "dryout margin -1.3 K" &&
            channels.table[0].chargeG == "4.321",
        "channel table owns union selection and SI-to-display conversions");
  check(channels.accuracy.text == "boiling h: Kandlikar " + kAccuracyRange + " class" &&
            channels.accuracy.chip,
        "accuracy badge names the solve-time Kandlikar correlation");
  provenance.channelsCorrelation = cryo::BoilingCorrelation::GungorWinterton;
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).channels->accuracy.text ==
            "boiling h: Gungor-Winterton " + kAccuracyRange + " class",
        "accuracy badge names the solve-time Gungor-Winterton correlation");
  provenance.channelsCorrelation = cryo::BoilingCorrelation::Kandlikar;

  result.channels->duty = 105.1;
  provenance.channelCycleContext->txvSuperheat.reset();
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).channels->rows[1].tone ==
            PlateResultTone::Warning &&
            !std::get<PlateResultsReadyView>(readyVariant).channels->txvLine.has_value(),
        "greater-than-five-percent warns while capillary context has no TXV line");
  provenance.channelCycleContext.reset();
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &provenance);
  check(std::get<PlateResultsReadyView>(readyVariant).channels->rows.size() == 4,
        "manual-source provenance omits loop comparison and TXV line");
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  check(std::get<PlateResultsReadyView>(readyVariant).channels->accuracy.text ==
            "boiling h: " + kAccuracyRange + " correlation class",
        "missing provenance uses a generic correlation badge");

  result.flooded = cryo::FloodedChargeResult{0.375, 0.0, 0.125, 0.0234, 0.0, 0.81, 3, false};
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  const auto& floodedReady = std::get<PlateResultsReadyView>(readyVariant);
  check(floodedReady.flooded.has_value() && floodedReady.flooded->rows.size() == 4 &&
            floodedReady.flooded->rows[0].value == "37.5 %" &&
            floodedReady.flooded->rows[2].value == "23.4 g" &&
            floodedReady.flooded->hint ==
                std::optional<std::string>("level did not converge"),
        "flooded view owns percentages, mass conversion, and convergence state");

  // E12β jet-impingement CHF readout. Present IFF the run ASKED for a jet (provenance) AND the
  // solve stashed its flooded-CHF diagnostics — the stash alone cannot tell "no jet authored" from
  // "jet authored and DROPPED", and the dropped case is the one a reader must not miss.
  {
    result.flooded.reset();
    cryo::PlateSimResult jetResult = readyResult();
    cryo::app::PlateResultPresentationProvenance jetProv;
    jetProv.loadSources = {cryo::HeatSourceRect{0.0, 0.0, 0.012, 0.024, 253.0, std::string("die")}};

    // A jet-LESS flooded run: the stash is there (every flooded solve carries it), the jet was
    // never asked for ⇒ NO section at all (the byte-unchanged jet-absent presentation).
    jetResult.solveForFloodedChf =
        cryo::PlateSimResult::SolveForFloodedChf{true, 0.62, false, 1.0, false, false};
    auto v0 = cryostudio::ui::presentPlateResults(&jetResult, false, &jetProv);
    check(!std::get<PlateResultsReadyView>(v0).jetChf.has_value(),
          "E12β: no jet readout when the run did not ask for a jet");
    // And asking for one without a stash (a non-flooded path) still shows nothing.
    jetProv.jetRequested = true;
    jetResult.solveForFloodedChf.reset();
    auto vNoStash = cryostudio::ui::presentPlateResults(&jetResult, false, &jetProv);
    check(!std::get<PlateResultsReadyView>(vNoStash).jetChf.has_value(),
          "E12β: no jet readout without the flooded-CHF stash");

    // APPLIED, uncapped: the ceiling is quoted as the multiple of Zuber the engine applied.
    jetResult.solveForFloodedChf =
        cryo::PlateSimResult::SolveForFloodedChf{true, 0.9993, true, 2.7353669643041076, false, false};
    auto v1 = cryostudio::ui::presentPlateResults(&jetResult, false, &jetProv);
    const auto& applied = *std::get<PlateResultsReadyView>(v1).jetChf;
    check(applied.rows.size() == 3 && applied.rows[0].label == "CHF ceiling" &&
              applied.rows[0].value == "2.74" + kMultiply + " Zuber" &&
              applied.rows[1].label == "Jet credit" && applied.rows[1].value == "applied" &&
              applied.rows[1].tone == PlateResultTone::Ok,
          "E12β: an applied credit states the effective ceiling as M × Zuber");
    check(applied.rows[2].label == "Peak flux / ceiling" && applied.rows[2].value == "1" &&
              applied.rows[2].tone == PlateResultTone::Default,
          "E12β: the margin row is UNTONED — the thresholds are the engine's warning, not the UI's");
    check(applied.hint == std::optional<std::string>("Threshold check with a jet-informed ceiling."),
          "E12β: the section claims a threshold check, never a prediction");

    // CAPPED: the honest claim is the CAP, not the value it clamped. The cap is read from the
    // engine constant — a UI-side retype could silently disagree with the solve — and it is
    // printed with TWO DECIMALS (review UB-4): the web readout and the engine's own
    // "clamped to the 3.00x cap" warning both say "3.00", so fmt()'s zero-stripping "3" was the
    // one string on this panel that broke native/web parity.
    jetResult.solveForFloodedChf =
        cryo::PlateSimResult::SolveForFloodedChf{true, 0.9965, true, 3.0, true, false};
    auto v2 = cryostudio::ui::presentPlateResults(&jetResult, false, &jetProv);
    const auto& capped = *std::get<PlateResultsReadyView>(v2).jetChf;
    check(capped.rows[0].value == "capped at 3.00" + kMultiply + " Zuber" &&
              capped.rows[1].value == "applied, capped" &&
              capped.rows[1].tone == PlateResultTone::Ok,
          "E12β: a capped ceiling says 'capped at 3.00× Zuber' (two decimals, web-twinned)");
    // ATTRIBUTION, arm 1 of 2 (review A2): no authored override on this run ⇒ the CORRELATION is
    // what asked for more.
    check(capped.rows[0].tooltip.has_value() &&
              capped.rows[0].tooltip->find("the correlation asked for more") != std::string::npos &&
              capped.rows[0].tooltip->find("not the correlation value") != std::string::npos,
          "E12β: a capped CORRELATION credit attributes the clamp to the correlation");

    // FLOORED: applied == true with multiplier == 1.0 is a real third state — the credit was
    // granted and bought nothing. It must not read like a hard drop.
    jetResult.solveForFloodedChf =
        cryo::PlateSimResult::SolveForFloodedChf{true, 0.44, true, 1.0, false, true};
    auto v3 = cryostudio::ui::presentPlateResults(&jetResult, false, &jetProv);
    const auto& floored = *std::get<PlateResultsReadyView>(v3).jetChf;
    check(floored.rows[0].value == "floored at 1.00" + kMultiply + " Zuber" &&
              floored.rows[1].value == "applied, floored" &&
              floored.rows[1].tone == PlateResultTone::Ok,
          "E12β: a floored ceiling says so and stays 'applied'");
    check(floored.rows[0].tooltip.has_value() &&
              floored.rows[0].tooltip->find("the correlation came out below 1") != std::string::npos,
          "E12β: a floored CORRELATION credit attributes the floor to the correlation");

    // ---- THE ESCAPE HATCH (review A2 + A5). Same stash, but the run AUTHORED a chfMultiplier:
    // on that path no correlation is evaluated at all, so every sentence naming one is false.
    {
      cryo::app::PlateResultPresentationProvenance ovProv = jetProv;
      ovProv.jetOverride = 7.0;
      // ATTRIBUTION, arm 2 of 2: the clamp bound the AUTHORED number. The engine's own
      // jetChfOverrideCapped warning is on the same screen saying exactly that.
      jetResult.solveForFloodedChf =
          cryo::PlateSimResult::SolveForFloodedChf{true, 0.9965, true, 3.0, true, false};
      auto o1 = cryostudio::ui::presentPlateResults(&jetResult, false, &ovProv);
      const auto& ovCapped = *std::get<PlateResultsReadyView>(o1).jetChf;
      check(ovCapped.rows[0].value == "capped at 3.00" + kMultiply + " Zuber" &&
                ovCapped.rows[0].tooltip.has_value() &&
                ovCapped.rows[0].tooltip->find("the authored multiplier asked for more") !=
                    std::string::npos &&
                ovCapped.rows[0].tooltip->find("not the authored value") != std::string::npos &&
                ovCapped.rows[0].tooltip->find("correlation") == std::string::npos,
            "E12β (C-3 at the panel): a capped OVERRIDE never says 'correlation'");
      jetResult.solveForFloodedChf =
          cryo::PlateSimResult::SolveForFloodedChf{true, 0.44, true, 1.0, false, true};
      auto o2 = cryostudio::ui::presentPlateResults(&jetResult, false, &ovProv);
      const auto& ovFloored = *std::get<PlateResultsReadyView>(o2).jetChf;
      check(ovFloored.rows[0].tooltip.has_value() &&
                ovFloored.rows[0].tooltip->find("the authored multiplier came out below 1") !=
                    std::string::npos &&
                ovFloored.rows[0].tooltip->find("correlation") == std::string::npos,
            "E12β (C-3 at the panel): a floored OVERRIDE never says 'correlation'");
      // THE FIFTH ARM (review A5): an unclamped authored override. The web already rendered this
      // state; the desktop used to fold it into a bare "applied".
      ovProv.jetOverride = 2.5;
      jetResult.solveForFloodedChf =
          cryo::PlateSimResult::SolveForFloodedChf{true, 0.62, true, 2.5, false, false};
      auto o3 = cryostudio::ui::presentPlateResults(&jetResult, false, &ovProv);
      const auto& ovApplied = *std::get<PlateResultsReadyView>(o3).jetChf;
      check(ovApplied.rows[0].value == "2.50" + kMultiply + " Zuber" &&
                ovApplied.rows[1].value == "applied, authored override" &&
                ovApplied.rows[1].tone == PlateResultTone::Ok &&
                ovApplied.rows[0].tooltip.has_value() &&
                ovApplied.rows[0].tooltip->find("the correlation was not evaluated") !=
                    std::string::npos,
            "E12β: an authored override is its OWN state arm, and says no correlation ran");
    }

    // HARD DROP: no credit. Warning tone, and the ceiling says plainly that none was granted.
    // The engine NAMED the reason here, so the tooltip may point at it.
    jetResult.solveForFloodedChf =
        cryo::PlateSimResult::SolveForFloodedChf{true, 2.0753, false, 1.0, false, false};
    jetResult.warnings.push_back(cryo::SimWarning{
        std::string(cryostudio::ui::kJetChfDropped), cryo::WarningSeverity::Warning,
        "jet CHF: credit withdrawn — the array does not fit inside its target footprint"});
    auto v4 = cryostudio::ui::presentPlateResults(&jetResult, false, &jetProv);
    const auto& dropped = *std::get<PlateResultsReadyView>(v4).jetChf;
    check(dropped.rows[0].value == "1.00" + kMultiply + " Zuber (no credit)" &&
              dropped.rows[1].value == "not applied" &&
              dropped.rows[1].tone == PlateResultTone::Warning,
          "E12β: a DROPPED credit reads as not applied, at the plain Zuber ceiling");
    check(dropped.rows[0].tooltip.has_value() &&
              dropped.rows[0].tooltip->find("JET_CHF_DROPPED warning names the reason") !=
                  std::string::npos,
          "E12β: a DROPPED credit's tooltip points at the warning that fired");

    // VAPOR-ONLY (review A3/UB-2): the SAME not-applied state, reached with NO JET_CHF_* warning
    // on the list at all — the vapor-only early return happens before the jet warnings are merged,
    // so the credit may even have been hard-dropped and still leave no row. Pointing the reader at
    // JET_CHF_DROPPED here sends them hunting for a warning that is not there.
    jetResult.warnings.clear();
    auto v4b = cryostudio::ui::presentPlateResults(&jetResult, false, &jetProv);
    const auto& noCheck = *std::get<PlateResultsReadyView>(v4b).jetChf;
    check(noCheck.rows[0].value == "1.00" + kMultiply + " Zuber (no credit)" &&
              noCheck.rows[1].value == "not applied" &&
              noCheck.rows[1].tone == PlateResultTone::Warning,
          "E12β: a vapor-only solve keeps the honest not-applied state");
    check(noCheck.rows[0].tooltip.has_value() &&
              noCheck.rows[0].tooltip->find("no CHF check at all") != std::string::npos &&
              noCheck.rows[0].tooltip->find("JET_CHF_DROPPED") == std::string::npos,
          "E12β: with no jet warning on the list the tooltip names none (web-twinned copy)");

    // A non-evaluable pool (no submerged face / no CHF) drops the margin row but keeps the state.
    jetResult.solveForFloodedChf =
        cryo::PlateSimResult::SolveForFloodedChf{false, 0.0, false, 1.0, false, false};
    auto v5 = cryostudio::ui::presentPlateResults(&jetResult, false, &jetProv);
    check(std::get<PlateResultsReadyView>(v5).jetChf->rows.size() == 2,
          "E12β: no margin row when the CHF bound is not evaluable");

    // E12γ (R2/R7) THE DISCLOSURE'S VISIBILITY PATH. The from-cycle resolution is surfaced with NO
    // result-schema change and NO new readout arm: the coupled layer pushes an INFO-severity
    // JET_FLOW_FROM_CYCLE row carrying the realized numbers, and the presenter passes the warning
    // list through untouched to the panel that renders it. This pins that path end to end, because
    // "the readout needs no new arms" is only true while the warning actually arrives.
    //
    // E12γ review, lens 4 finding 3 == lens 2 §2.5: this pin used to carry the R2 spec's DRAFT
    // wording ("… -> Un <u> m/s"), which no engine has ever emitted — no `array total`, no `rhoF`
    // term, six digits where the emitters print `%.4g`, and no terminal period. The string below
    // is the REALIZED one, byte-copied from coupled.cpp's own snprintf output on the committed
    // fixture (and byte-identical to the web twin's, which resultsPanelModel.test.ts pins from the
    // frozen golden).
    {
      const std::string kDisclosure =
          "jet flow from cycle: 5.81736e-07 m3/s array total (mdot 0.000601163 kg/s, x_in "
          "0.425001, CR 1.00, rhoF 594.2 kg/m3) - nozzle velocity 0.9259 m/s.";
      cryo::PlateSimResult withDisclosure = jetResult;
      withDisclosure.solveForFloodedChf = cryo::PlateSimResult::SolveForFloodedChf{
          true, 0.9979, true, 1.7031714539737577, false, false};
      withDisclosure.warnings = {
          cryo::SimWarning{"JET_CHF_TRANSFER", cryo::WarningSeverity::Info,
                           "correlation transfer outside the fitted database "
                           "(configurationTransfer, densityRatioTransfer)"},
          cryo::SimWarning{"JET_FLOW_FROM_CYCLE", cryo::WarningSeverity::Info, kDisclosure}};
      cryo::app::PlateResultPresentationProvenance cycleProv = jetProv;
      cycleProv.poolFromCycle = true;
      const auto vCycle = cryostudio::ui::presentPlateResults(&withDisclosure, false, &cycleProv);
      const auto& cycleReady = std::get<PlateResultsReadyView>(vCycle);
      check(cycleReady.warnings.size() == 2 &&
                cycleReady.warnings[1].code == "JET_FLOW_FROM_CYCLE" &&
                cycleReady.warnings[1].severity == cryo::WarningSeverity::Info &&
                cycleReady.warnings[1].message == kDisclosure,
            "E12γ (R2): the from-cycle disclosure reaches the panel's warning list VERBATIM — "
            "code, INFO severity, and the realized numbers, unfiltered and unreordered");
      // …and the jet-CHF readout is EXACTLY what a fixed-drive run of the same solve would show:
      // three rows, no fourth arm, nothing keyed on the drive.
      check(cycleReady.jetChf.has_value() && cycleReady.jetChf->rows.size() == 3 &&
                cycleReady.jetChf->rows[1].value == "applied",
            "E12γ (R7): the readout gains NO arm for the third drive — the disclosure IS the "
            "surface");
      // The disclosure is INFO, so it must not be promoted into the critical banner.
      check(cycleReady.criticalBanner.empty(),
            "E12γ: an info-severity disclosure never rides the critical banner");
    }
  }

  // E7δ bath readouts. LN2 pot: level/area/duty + boil-off / time-to-dry / CHF margin / superheat.
  result.flooded.reset();
  cryo::BathResult ln2;
  ln2.family = cryo::BathFamily::NucleatePool;
  ln2.levelFraction = 0.451;
  ln2.levelHeightM = 0.01;
  ln2.submergedArea = 0.00123;
  ln2.poolDuty = 40.0;
  ln2.boiloffLh = 2.5;
  ln2.timeToDryS = 7200.0;
  ln2.chfRatio = 0.55;
  ln2.peakWallSuperheat = 8.5;
  result.bath = ln2;
  // The shipping flow always captures provenance.bathFluid, so the (family, fluid) lookup resolves
  // the title exactly ("Nitrogen" ⇒ "LN2 pot"); the family-generic fallback is exercised below.
  cryo::app::PlateResultPresentationProvenance ln2Prov;
  ln2Prov.bathFluid = "Nitrogen";
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &ln2Prov);
  const auto& ln2Ready = std::get<PlateResultsReadyView>(readyVariant);
  check(ln2Ready.bath.has_value() && ln2Ready.bath->title == "LN2 pot" &&
            ln2Ready.bath->rows.size() == 7 && ln2Ready.bath->rows[0].value == "45.1 %" &&
            ln2Ready.bath->rows[1].value == "12.3 cm" + kSuperscriptTwo &&
            ln2Ready.bath->rows[2].value == "40 W" && ln2Ready.bath->rows[3].value == "2.5 L/h" &&
            ln2Ready.bath->rows[4].value == "2 h" && ln2Ready.bath->rows[5].value == "0.55" &&
            ln2Ready.bath->rows[6].value == "8.5 K",
        "LN2 pot bath view owns boil-off / time-to-dry / CHF margin / superheat rows");
  // ui#4: with no fluid provenance the title falls back to the FAMILY-GENERIC "Nucleate pool" —
  // never the fluid-specific "LN2 pot" (which would mislabel a Water/Novec nucleatePool bath).
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  check(std::get<PlateResultsReadyView>(readyVariant).bath.has_value() &&
            std::get<PlateResultsReadyView>(readyVariant).bath->title == "Nucleate pool",
        "ui#4: nucleatePool bath with absent fluid provenance titles family-generic, not LN2 pot");

  // Dry-ice bath: bath temperature (no boil-off); a runaway CHF ratio bands critical.
  cryo::BathResult dry;
  dry.family = cryo::BathFamily::NaturalConvection;
  dry.levelFraction = 0.6;
  dry.levelHeightM = 0.012;
  dry.submergedArea = 0.002;
  dry.poolDuty = 25.0;
  dry.Tbath = 195.15;
  result.bath = dry;
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  const auto& dryReady = std::get<PlateResultsReadyView>(readyVariant);
  check(dryReady.bath.has_value() && dryReady.bath->title == "Dry-ice bath" &&
            dryReady.bath->rows.size() == 4 && dryReady.bath->rows[3].label == "Bath temperature" &&
            dryReady.bath->rows[3].value == "-78 " + kDegree + "C",
        "dry-ice bath view owns the bath temperature row (no boil-off)");

  cryo::BathResult crit;
  crit.family = cryo::BathFamily::NucleatePool;
  crit.submergedArea = 0.001;
  crit.poolDuty = 100.0;
  crit.chfRatio = 1.1;
  result.bath = crit;
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  const auto& critReady = std::get<PlateResultsReadyView>(readyVariant);
  check(critReady.bath.has_value() && critReady.bath->rows.back().label == "CHF margin" &&
            critReady.bath->rows.back().tone == PlateResultTone::Critical,
        "bath CHF margin bands critical at ratio >= 1");
  result.bath.reset();

  // ---- E7ε bath closed-loop relabel + fluid title (mirror resultsPanelModel.test.ts) ----
  cryo::BathResult novec;
  novec.family = cryo::BathFamily::NucleatePool;
  novec.levelFraction = 0.5;
  novec.submergedArea = 0.004;
  novec.poolDuty = 20.0;
  novec.boiloffLh = 0.536;
  result.bath = novec;
  cryo::SimWarning condenserWarn;
  condenserWarn.code = "BATH_CONDENSER_ASSUMED";
  condenserWarn.severity = cryo::WarningSeverity::Info;
  result.warnings = {condenserWarn};
  cryo::app::PlateResultPresentationProvenance novecProv;
  novecProv.bathFluid = "Novec649";
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &novecProv);
  const auto& novecReady = std::get<PlateResultsReadyView>(readyVariant);
  {
    bool hasVaporGen = false, hasCondenser = false, hasBoiloff = false;
    for (const auto& r : novecReady.bath->rows) {
      if (r.label == "Vapor generation") hasVaporGen = true;
      if (r.label == "Condenser duty") hasCondenser = true;
      if (r.label == "Boil-off") hasBoiloff = true;
    }
    check(novecReady.bath->title == "Novec 649 bath" && hasVaporGen && hasCondenser && !hasBoiloff,
          "closed-loop Novec bath: fluid title, vapor-generation + condenser-duty relabel (E7ε)");
  }
  result.bath.reset();
  result.warnings.clear();

  // ---- E7γ TEC stage presentation (mirror resultsPanelModel.test.ts) ----
  cryo::TecStageResult stage;
  stage.label = "die TEC";
  stage.current = 3.0;
  stage.Tc = 280.6;
  stage.Th = 303.6;
  stage.Qc = 20.0;
  stage.Qh = 39.1;
  stage.powerElec = 19.1;
  stage.COP = 1.047;
  result.tecStages = std::vector<cryo::TecStageResult>{stage};
  cryo::app::PlateResultPresentationProvenance tecInputs;
  tecInputs.loadSources = {source};
  tecInputs.loadSources.front().tec.emplace();
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, &tecInputs);
  const auto& tecReady = std::get<PlateResultsReadyView>(readyVariant);
  check(tecReady.junctions.empty(), "the copper beneath a TEC is never presented as the die junction");
  check(tecReady.tec.has_value() && !tecReady.tec->note.has_value() &&
            tecReady.tec->stages.size() == 1 && tecReady.tec->stages[0].title == "die TEC" &&
            tecReady.tec->stages[0].rows.size() == 8 &&
            tecReady.tec->stages[0].rows[0].label == "Drive current" &&
            tecReady.tec->stages[0].rows[3].label == "Cooling lift" &&
            tecReady.tec->stages[0].rows.back().label == "COP",
        "TEC stage view renders current/Tc/Th/lift/Qc/Qh/power/COP (E7γ)");
  // COP omitted when P_elec = 0 (I = 0 compare-off).
  cryo::TecStageResult off = stage;
  off.current = 0.0;
  off.powerElec = 0.0;
  off.COP.reset();
  result.tecStages = std::vector<cryo::TecStageResult>{off};
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  check(std::get<PlateResultsReadyView>(readyVariant).tec->stages[0].rows.size() == 7,
        "TEC COP omitted when P_elec = 0 (E7γ)");
  result.tecStages.reset();

  // Thermal runaway: no stages + the degraded framing.
  cryo::SimWarning runaway;
  runaway.code = "TEC_THERMAL_RUNAWAY";
  runaway.severity = cryo::WarningSeverity::Critical;
  result.warnings = {runaway};
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  const auto& runawayReady = std::get<PlateResultsReadyView>(readyVariant);
  check(runawayReady.tec.has_value() && runawayReady.tec->stages.empty() &&
            runawayReady.tec->note == "TEC removed " + kEmDash + " no steady state",
        "thermal runaway renders 'TEC removed — no steady state' (E7γ)");
  result.warnings.clear();

  // ui NOTE 5: a TEC configured on a channels/single-phase/bath plate emits TEC_UNSUPPORTED_MODE and
  // no stages — frame it so the configured TEC never silently vanishes.
  cryo::SimWarning unsupported;
  unsupported.code = "TEC_UNSUPPORTED_MODE";
  unsupported.severity = cryo::WarningSeverity::Critical;
  result.warnings = {unsupported};
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  const auto& unsupportedReady = std::get<PlateResultsReadyView>(readyVariant);
  check(unsupportedReady.tec.has_value() && unsupportedReady.tec->stages.empty() &&
            unsupportedReady.tec->note == "TEC not applied in this cooling mode",
        "unsupported mode renders 'TEC not applied in this cooling mode' (ui NOTE 5)");
  result.warnings.clear();

  // ui NOTE 7: the result model keys the relabel/framing on these warning-code constants (not bare
  // literals). Assert each is a REGISTERED engine code (warnings_registry), so a rename that updates
  // the engine + registry but not plate_warning_codes.hpp fails loudly here rather than silently
  // breaking the closed-loop relabel / degraded-TEC framing.
  check(cryo::isRegisteredCode(std::string(cryostudio::ui::kBathCondenserAssumed)) &&
            cryo::isRegisteredCode(std::string(cryostudio::ui::kTecThermalRunaway)) &&
            cryo::isRegisteredCode(std::string(cryostudio::ui::kTecUnsupportedMode)) &&
            cryo::isRegisteredCode(std::string(cryostudio::ui::kJetChfDropped)),
        "UI warning-code constants are registered engine codes (ui NOTE 7)");
  // E13/P2 (D-E13-18): the four source-body codes the per-body rows and the pre-solve advisories
  // key on — same gate, so an engine-side rename fails here instead of silently muting a tooltip.
  check(cryo::isRegisteredCode(std::string(cryostudio::ui::kSourceBodyOutsidePlate)) &&
            cryo::isRegisteredCode(std::string(cryostudio::ui::kSourceBodyMatingNonplanar)) &&
            cryo::isRegisteredCode(std::string(cryostudio::ui::kSourceBodyOverlap)) &&
            cryo::isRegisteredCode(std::string(cryostudio::ui::kSourceBodyModeUnsupported)),
        "E13 source-body warning-code constants are registered engine codes");
  // No TEC configured ⇒ tec absent.
  check(!std::get<PlateResultsReadyView>(
             cryostudio::ui::presentPlateResults(&result, false, nullptr))
             .tec.has_value(),
        "no TEC on the result ⇒ tec view absent (E7γ)");

  // ---- E7β single-phase channel presentation (mirror resultsPanelModel.test.ts) ----
  cryo::PlateChannelsResult spChannels = channelsResult();
  spChannels.phase = cryo::ChannelPhase::SinglePhase;
  spChannels.mixedExitTemperature = 302.4;
  spChannels.channels[0].phase = cryo::ChannelPhase::SinglePhase;
  spChannels.channels[0].exitQuality.reset();
  spChannels.channels[0].dryout = false;
  spChannels.channels[0].Tf = {300.0, 302.4};
  result.channels = spChannels;
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  const auto& spReady = std::get<PlateResultsReadyView>(readyVariant);
  {
    bool hasMixedT = false, hasMixedSH = false;
    for (const auto& r : spReady.channels->rows) {
      if (r.label == "Mixed exit T") hasMixedT = true;
      if (r.label == "Mixed exit SH") hasMixedSH = true;
    }
    check(hasMixedT && !hasMixedSH && !spReady.channels->txvLine.has_value() &&
              spReady.channels->accuracy.text ==
                  "single-phase h: developing laminar, duct shape" &&
              spReady.channels->table[0].exit == "302.4 K" &&
              spReady.channels->table[0].dryout == kEmDash,
          "single-phase channels: mixed exit T, temperature exit column, sp accuracy (E7β)");
  }
  result.channels.reset();

  // ---- E18 2D.7: the duct-model chip, the ΔP split row and the channel ΔP units (spec 2D test 9)
  {
    const auto findRow = [](const std::vector<cryostudio::ui::PlateResultRow>& rows,
                            const std::string& label) -> const cryostudio::ui::PlateResultRow* {
      for (const auto& r : rows)
        if (r.label == label) return &r;
      return nullptr;
    };
    const std::string splitLabel = kDelta + "P split";
    // Two single-phase channels with their split (the self-golden's channel 0 values, Pa); the
    // second has the higher dP, so it is the one the row shows.
    cryo::PlateChannelsResult sp2 = spChannels;
    cryo::ChannelResult low = sp2.channels[0];
    low.id = 0;
    low.dP = 63.45164469850715;
    low.dPParts = cryo::ChannelDpParts{30.47235293808435, 29.057097207324457, 3.922194553211432};
    cryo::ChannelResult high = low;
    high.id = 4;
    high.dP = 63.467735007579904;
    high.dPParts = cryo::ChannelDpParts{30.51508196873442, 29.03551656293947, 3.9171364757711333};
    sp2.channels = {low, high};
    sp2.totalDP = 63.45687802216643;
    result.channels = sp2;
    const auto spView = cryostudio::ui::presentPlateResults(&result, false, nullptr);
    const auto& sp = *std::get<PlateResultsReadyView>(spView).channels;
    const std::string duct(cryo::plate::kDuctModelTooltip);
    check(sp.accuracy.text == "single-phase h: developing laminar, duct shape" && sp.accuracy.chip,
          "2D.7: single-phase chip names the developing laminar, duct-shape model");
    check(sp.accuracy.tooltip.has_value() &&
              *sp.accuracy.tooltip == duct + " Single-phase engine e7-sp-native-1.1.0.",
          "2D.7: the tooltip is duct.hpp's text plus the engine version (compiled, no provenance)");
    check(sp.accuracy.tooltip &&
              sp.accuracy.tooltip->find("+5 %/-20 %") != std::string::npos &&
              sp.accuracy.tooltip->find("Turn and header losses are not included") !=
                  std::string::npos &&
              sp.accuracy.tooltip->find("lower bound for serpentine") != std::string::npos,
          "2D.7: the tooltip gives the uncertainty and the lower-bound sentence");
    const auto* split = findRow(sp.rows, splitLabel);
    check(split != nullptr && split->value == "friction 30.5 Pa " + kMiddleDot + " ports 29 Pa " +
                                                  kMiddleDot + " acceleration 3.9 Pa",
          ("2D.7: the split row shows the highest-dP channel's three parts in Pa: " +
           std::string(split ? split->value : "<none>"))
              .c_str());
    check(split != nullptr && split->tooltip.has_value() &&
              split->tooltip->rfind("Channel 4, the channel with the highest " + kDelta +
                                        "P (63.5 Pa)",
                                    0) == 0,
          "2D.7: the split row's tooltip names channel 4 and its dP");
    // The row follows Total ΔP directly.
    for (std::size_t i = 0; i + 1 < sp.rows.size(); ++i)
      if (sp.rows[i].label == "Total " + kDelta + "P")
        check(sp.rows[i + 1].label == splitLabel, "2D.7: the split row follows Total dP");
    // E18 2D.8 (phase-2 review notes): Total ΔP follows the channel rule, Pa below 1 kPa, where it
    // read "0.1 kPa" above a split row in Pa; and a part that rounds to zero has no sign.
    const auto* total = findRow(sp.rows, "Total " + kDelta + "P");
    check(total != nullptr && total->value == "63.5 Pa",
          ("2D.8: Total dP reads Pa below 1 kPa: " + std::string(total ? total->value : "<none>")).c_str());
    {
      cryo::PlateChannelsResult tiny = sp2;
      tiny.channels[1].dPParts->acceleration = -2.908964366268671e-05;  // the F1 Adaptive probe
      result.channels = tiny;
      const auto tinyView = cryostudio::ui::presentPlateResults(&result, false, nullptr);
      const auto* row = findRow(std::get<PlateResultsReadyView>(tinyView).channels->rows, splitLabel);
      check(row != nullptr && row->value.find("acceleration 0 Pa") != std::string::npos &&
                row->value.find("-0") == std::string::npos,
            ("2D.8: a near-zero negative acceleration prints 0 Pa: " +
             std::string(row ? row->value : "<none>"))
                .c_str());
      result.channels = sp2;
    }
    // The shared helper (the export reads the same): parts in order, summing to the channel dP.
    const auto parts = cryostudio::ui::channelDpSplit(high);
    check(parts.has_value() && std::string((*parts)[0].quantity) == "dP_friction" &&
              std::string((*parts)[1].quantity) == "dP_ports" &&
              std::string((*parts)[2].quantity) == "dP_accel" &&
              std::abs((*parts)[0].pascals + (*parts)[1].pascals + (*parts)[2].pascals - high.dP) <=
                  0.1,
          "2D.7: channelDpSplit returns friction, ports, acceleration summing to dP within 0.1 Pa");
    check(sp.table.size() == 2 && sp.table[0].deltaP == "63.5 Pa" && sp.table[1].deltaP == "63.5 Pa",
          "2D.7: the channel table shows a waterblock dP in Pa");

    // The version is the result's own stamp: Adaptive channelsEngineVersion, Uniform engineVersion.
    result.provenance = cryo::ResultProvenance{};
    result.provenance->engineVersion = "e7-sp-uniform-sentinel";
    const auto uniformStamp = cryostudio::ui::presentPlateResults(&result, false, nullptr);
    check(std::get<PlateResultsReadyView>(uniformStamp).channels->accuracy.tooltip ==
              duct + " Single-phase engine e7-sp-uniform-sentinel.",
          "2D.7: a Uniform result's tooltip names its provenance engineVersion");
    result.provenance->channelsEngineVersion = "e7-sp-adaptive-sentinel";
    const auto adaptiveStamp = cryostudio::ui::presentPlateResults(&result, false, nullptr);
    check(std::get<PlateResultsReadyView>(adaptiveStamp).channels->accuracy.tooltip ==
              duct + " Single-phase engine e7-sp-adaptive-sentinel.",
          "2D.7: a result's channelsEngineVersion wins");
    result.provenance.reset();

    // A floored highest-dP channel ([F] rulings 30(c), 37): no dPParts, so no split row, and no
    // other channel stands in; its warning stays on the list.
    cryo::PlateChannelsResult floored = sp2;
    floored.channels[1].dPParts.reset();
    floored.channels[1].dP = 100000.0;
    result.channels = floored;
    const std::string floorCode = "CHANNEL_MARCH_PRESSURE_FLOOR";
    check(cryo::isRegisteredCode(floorCode), "2D.7: the floor code is registered");
    result.warnings = {{floorCode, cryo::WarningSeverity::Warning, "floored"}};
    const auto flooredView = cryostudio::ui::presentPlateResults(&result, false, nullptr);
    const auto& flooredReady = std::get<PlateResultsReadyView>(flooredView);
    check(findRow(flooredReady.channels->rows, splitLabel) == nullptr,
          "2D.7: a floored highest-dP channel shows no split row");
    check(flooredReady.warnings.size() == 1 &&
              flooredReady.warnings[0].code == floorCode,
          "2D.7: the floored channel keeps its warning");
    check(flooredReady.channels->table[1].deltaP == "100 kPa" &&
              flooredReady.channels->accuracy.text == "single-phase h: developing laminar, duct shape",
          "2D.7: the floored run keeps the chip and shows its dP in kPa");
    check(!cryostudio::ui::channelDpSplit(floored.channels[1]).has_value(),
          "2D.7: channelDpSplit is empty without dPParts");
    result.warnings.clear();

    // The Pa / kPa boundary: below 999.95 Pa in Pa, from there in kPa (never "1,000 Pa").
    cryo::PlateChannelsResult edge = sp2;
    edge.channels[0].dP = 999.94;
    edge.channels[1].dP = 999.96;
    edge.channels[1].dPParts.reset();
    result.channels = edge;
    const auto edgeView = cryostudio::ui::presentPlateResults(&result, false, nullptr);
    const auto& edgeTable = std::get<PlateResultsReadyView>(edgeView).channels->table;
    check(edgeTable[0].deltaP == "999.9 Pa" && edgeTable[1].deltaP == "1 kPa",
          ("2D.7: the Pa / kPa switch: " + edgeTable[0].deltaP + ", " + edgeTable[1].deltaP).c_str());
    result.channels.reset();

    // Two-phase and supercritical: no split row and their own chips.
    result.channels = channelsResult();
    const auto twoView = cryostudio::ui::presentPlateResults(&result, false, nullptr);
    const auto& two = *std::get<PlateResultsReadyView>(twoView).channels;
    check(findRow(two.rows, splitLabel) == nullptr &&
              two.accuracy.text != "single-phase h: developing laminar, duct shape",
          "2D.7: a two-phase result has no split row and not the duct chip");
    cryo::PlateChannelsResult scOnly = channelsResult();
    scOnly.phase = cryo::ChannelPhase::Supercritical;
    scOnly.channels[0].phase = cryo::ChannelPhase::Supercritical;
    scOnly.channels[0].exitQuality.reset();
    result.channels = scOnly;
    const auto scView = cryostudio::ui::presentPlateResults(&result, false, nullptr);
    const auto& scv = *std::get<PlateResultsReadyView>(scView).channels;
    check(findRow(scv.rows, splitLabel) == nullptr &&
              scv.accuracy.text == "supercritical h: Jackson correlation (EXPERIMENTAL)",
          "2D.7: a supercritical result has no split row and keeps its chip");
    result.channels.reset();
  }

  // ---- E7ζ supercritical channel presentation (integration Part 3; mirror of the web case) ----
  cryo::PlateChannelsResult scChannels = channelsResult();
  scChannels.phase = cryo::ChannelPhase::Supercritical;
  scChannels.mixedExitTemperature = 344.6;
  scChannels.channels[0].phase = cryo::ChannelPhase::Supercritical;
  scChannels.channels[0].exitQuality.reset();
  scChannels.channels[0].dryout = false;
  scChannels.channels[0].Tf = {305.0, 344.6};
  result.channels = scChannels;
  readyVariant = cryostudio::ui::presentPlateResults(&result, false, nullptr);
  const auto& scReady = std::get<PlateResultsReadyView>(readyVariant);
  {
    bool hasMixedT = false, hasMixedSH = false;
    for (const auto& r : scReady.channels->rows) {
      if (r.label == "Mixed exit T") hasMixedT = true;
      if (r.label == "Mixed exit SH") hasMixedSH = true;
    }
    check(hasMixedT && !hasMixedSH && !scReady.channels->txvLine.has_value() &&
              scReady.channels->accuracy.text ==
                  "supercritical h: Jackson correlation (EXPERIMENTAL)" &&
              scReady.channels->table[0].exit == "344.6 K" &&
              scReady.channels->table[0].dryout == kEmDash &&
              scReady.channels->table[0].dryoutTooltip == "supercritical — no dryout",
          "supercritical channels: mixed exit T, temperature exit column, EXPERIMENTAL badge (E7ζ)");
  }
  result.channels.reset();

  check(!cryostudio::ui::presentPlateApplyStatus(std::nullopt).has_value(),
        "absent apply status has no presentation");
  const auto applied = cryostudio::ui::presentPlateApplyStatus(
      cryo::app::AppState::ApplyResult{true, {}});
  const auto refused = cryostudio::ui::presentPlateApplyStatus(
      cryo::app::AppState::ApplyResult{false, {}});
  check(applied->tone == PlateResultTone::Ok && refused->tone == PlateResultTone::Critical &&
            applied->text ==
                "Applied duty + " + kDelta + "P to the cold-plate node " + kEmDash +
                    " re-run the cycle to see the effect." &&
            refused->text == "Could not apply to the loop.",
        "apply status owns exact success and fallback failure strings");

  PlateResultsPresentationCache cache;
  auto owned = std::make_shared<const cryo::PlateSimResult>(readyResult());
  const auto& cachedFirst = cryostudio::ui::presentPlateResultsCached(
      cache, owned, false, &provenance);
  const auto* firstReady = std::get_if<PlateResultsReadyView>(&cachedFirst);
  check(firstReady != nullptr && firstReady->main[0].value == "26.9 " + kDegree + "C",
        "cache builds the first small presentation");
  std::weak_ptr<const cryo::PlateSimResult> lifetime = owned;
  owned.reset();
  check(lifetime.expired() && cache.owner.expired(),
        "presentation cache does not retain the voxel result");
  const std::shared_ptr<const cryo::PlateSimResult> replacement =
      std::make_shared<const cryo::PlateSimResult>(result);
  const auto& cachedReplacement = cryostudio::ui::presentPlateResultsCached(
      cache, replacement, false, nullptr);
  check(std::get_if<PlateResultsReadyView>(&cachedReplacement) != nullptr,
        "new shared-owner identity rebuilds after an expired owner");
  const std::shared_ptr<const cryo::PlateSimResult> none;
  const auto& cachedEmpty =
      cryostudio::ui::presentPlateResultsCached(cache, none, true, nullptr);
  check(std::get<PlateResultsEmptyView>(cachedEmpty).message == "Solving" + kEllipsis &&
            cache.owner.expired(),
        "clearing the result clears the cache key and tracks running empty state");

  {
    auto placementsResult = readyResult();
    auto absent = cryostudio::ui::presentPlateResults(&placementsResult, false, nullptr);
    check(!std::get<PlateResultsReadyView>(absent).loadPlacements,
          "placement rows absent when engine optional absent");
    placementsResult.loadPlacements.emplace();
    auto empty = cryostudio::ui::presentPlateResults(&placementsResult, false, nullptr);
    check(std::get<PlateResultsReadyView>(empty).loadPlacements->empty(),
          "present empty placement list stays present empty");
    placementsResult.loadPlacements->push_back({"hot", "region", 0, 0, 0, 0, 0});
    // The engine's own wording (simulate_prep.hpp): the message quotes the row's key.
    placementsResult.warnings.push_back(
        {"SOURCE_BODY_REGION_EMPTY", cryo::WarningSeverity::Warning,
         "Source body \"gpu\": heat region \"hot\" selects no voxel at this grid resolution; its "
         "60.000000 W are dropped."});
    auto unresolved = cryostudio::ui::presentPlateResults(&placementsResult, false, nullptr);
    const auto& placement = std::get<PlateResultsReadyView>(unresolved).loadPlacements->front();
    check(placement.tone == PlateResultTone::Warning && placement.tooltip &&
              placement.tooltip->find("SOURCE_BODY_REGION_EMPTY") != std::string::npos &&
              placement.tooltip->find("SOURCE_BODY_REGION_OVERLAP") == std::string::npos,
          "unresolved placement names only actual warning codes");
    placementsResult.loadPlacements->front() = {"+z", "rect", 30, 25, 25e-6, 1200000, 1};
    auto placed = cryostudio::ui::presentPlateResults(&placementsResult, false, nullptr);
    const auto& placedView = std::get<PlateResultsReadyView>(placed);
    check(placedView.loadPlacements->front().value ==
              "30 W " + kMiddleDot + " 25 mm" + kSuperscriptTwo,
          "placement row reports power and landed area");
    check(placedView.main[2].tooltip && placedView.main[2].tooltip->find("Aggregate") == 0,
          "E14 mixed Rjc is identified as aggregate");
    // F27/F44: a row names only the codes that concern IT. Another region's REGION_EMPTY (still
    // on the list) must not leak onto a placed rect row.
    check(placedView.loadPlacements->front().tooltip ==
              std::optional<std::string>("25 cells; 1 layers; 120 W/cm" + kSuperscriptTwo),
          "a placed rect row names no code that fired for another placement");
  }
  {
    // Rows: a placed rect on +z, an empty region "hot", a placed region "cold". Warnings: the
    // region-empty for "hot", a quantization for the rect "+z" and one for an unrelated rect, and
    // the aggregate face-unwetted note.
    auto rows = readyResult();
    rows.loadPlacements.emplace();
    rows.loadPlacements->push_back({"+z", "rect", 30, 25, 25e-6, 1200000, 1});
    rows.loadPlacements->push_back({"hot", "region", 0, 0, 0, 0, 0});
    rows.loadPlacements->push_back({"cold", "region", 5, 4, 4e-6, 1250000, 1});
    rows.warnings = {
        {"SOURCE_BODY_REGION_EMPTY", cryo::WarningSeverity::Warning,
         "Source body \"gpu\": heat region \"hot\" selects no voxel at this grid resolution; its "
         "10.000000 W are dropped."},
        {"LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Warning,
         "Heat source \"+z\" landed on 25 cell(s); the realized area differs from the authored "
         "footprint by more than 5 %."},
        {"LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Warning,
         "Heat source \"other\" landed on 3 cell(s); the realized area differs from the authored "
         "footprint by more than 5 %."},
        {"LOAD_FACE_UNWETTED", cryo::WarningSeverity::Info,
         "Face loads removed 25 wetted face(s) (2.5e-05 m2): a loaded face is no longer a cooled "
         "face."}};
    cryo::app::PlateResultPresentationProvenance faceProv;
    cryo::HeatSourceRect topLoad;
    topLoad.w = 0.005;
    topLoad.d = 0.005;
    topLoad.power = 30.0;
    topLoad.label = "+z";
    topLoad.face = cryo::LoadFaceDir::PosZ;
    faceProv.loadSources = {topLoad};
    const auto rowsVariant = cryostudio::ui::presentPlateResults(&rows, false, &faceProv);
    const auto& rowsView = std::get<PlateResultsReadyView>(rowsVariant);
    const auto tip = [&](std::size_t i) { return rowsView.loadPlacements->at(i).tooltip.value_or(""); };
    check(tip(0) == "25 cells; 1 layers; 120 W/cm" + kSuperscriptTwo +
                        ". See: LOAD_FOOTPRINT_QUANTIZED, LOAD_FACE_UNWETTED",
          "the +z rect names its own quantization and the face-unwetted note, nothing else");
    check(tip(1) == "0 cells; 0 layers; 0 W/cm" + kSuperscriptTwo + ". See: SOURCE_BODY_REGION_EMPTY",
          "the empty region names only its own REGION_EMPTY");
    check(tip(2) == "4 cells; 1 layers; 125 W/cm" + kSuperscriptTwo,
          "a placed region names nothing that fired for other rows");
    // Without provenance a rect row cannot tell a face load from a -z one: no unwetted claim.
    const auto bareVariant = cryostudio::ui::presentPlateResults(&rows, false, nullptr);
    check(std::get<PlateResultsReadyView>(bareVariant).loadPlacements->at(0).tooltip ==
              std::optional<std::string>("25 cells; 1 layers; 120 W/cm" + kSuperscriptTwo +
                                         ". See: LOAD_FOOTPRINT_QUANTIZED"),
          "without provenance only key-quoted codes are named");
  }
  {
    // F24/F38: two bodies both carry a region "hot". The engine keeps the first key and
    // qualifies the repeat as "<bodyId>.<regionId>" in the row AND in its messages, so each row
    // stays distinguishable and names only its own codes ("hot" never matches "b.hot").
    auto twins = readyResult();
    twins.loadPlacements.emplace();
    twins.loadPlacements->push_back({"hot", "region", 5, 4, 4e-6, 1250000, 1});
    twins.loadPlacements->push_back({"b.hot", "region", 0, 0, 0, 0, 0});
    twins.warnings = {
        {"LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Warning,
         "Heat region \"hot\" lands on 4.000000 mm2 of an authored 5.000000 mm2; the flux the "
         "solve sees differs from the authored flux by more than 5 % (grid alignment, not "
         "resolution)."},
        {"SOURCE_BODY_REGION_EMPTY", cryo::WarningSeverity::Warning,
         "Source body \"b\": heat region \"b.hot\" selects no voxel at this grid resolution; its "
         "5.000000 W are dropped."}};
    const auto twinsVariant = cryostudio::ui::presentPlateResults(&twins, false, nullptr);
    const auto& twinRows = *std::get<PlateResultsReadyView>(twinsVariant).loadPlacements;
    check(twinRows.size() == 2 && twinRows[0].label == "hot (region)" &&
              twinRows[1].label == "b.hot (region)",
          "colliding region keys arrive qualified and label distinct rows");
    check(twinRows[0].tooltip.value_or("") ==
                  "4 cells; 1 layers; 125 W/cm" + kSuperscriptTwo + ". See: LOAD_FOOTPRINT_QUANTIZED" &&
              twinRows[1].tooltip.value_or("") ==
                  "0 cells; 0 layers; 0 W/cm" + kSuperscriptTwo + ". See: SOURCE_BODY_REGION_EMPTY",
          "each qualified region row names only the codes quoting its own key");
  }
  {
    // C6: the engine keeps the AUTHORED label on rect rows, and the app can produce duplicates (a
    // deleted-and-re-added "src 2", a source duplicated twice, a free-text rename, an older
    // design). Two rows keyed "src 2": a +z rect that landed on 30 cells (quantized) and a -z
    // rect that landed exactly on 25. Keyed on the label alone, the -z row would inherit the +z
    // row's LOAD_FOOTPRINT_QUANTIZED and, through the shared key, its LOAD_FACE_UNWETTED.
    const std::string shared =
        ". Another row shares this name; see the warnings below for codes not attributed here";
    const auto tipsFor = [&](std::vector<cryo::LoadPlacementResult> placementRows,
                             std::vector<cryo::SimWarning> warnings,
                             std::vector<std::optional<cryo::LoadFaceDir>> faces) {
      auto twins = readyResult();
      twins.loadPlacements = std::move(placementRows);
      twins.warnings = std::move(warnings);
      cryo::app::PlateResultPresentationProvenance twinProv;
      for (std::size_t i = 0; i < faces.size(); ++i) {
        cryo::HeatSourceRect source;
        source.w = 0.005;
        source.d = 0.005;
        source.power = 30.0;
        source.label = twins.loadPlacements->at(i).key;
        source.face = faces[i];
        twinProv.loadSources.push_back(source);
      }
      const auto variant = cryostudio::ui::presentPlateResults(&twins, false, &twinProv);
      std::vector<std::string> tips;
      for (const auto& placementRow : *std::get<PlateResultsReadyView>(variant).loadPlacements)
        tips.push_back(placementRow.tooltip.value_or(""));
      return tips;
    };
    const cryo::SimWarning quantized30{
        "LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Warning,
        "Heat source \"src 2\" landed on 30 cell(s); the realized area differs from the "
        "authored footprint by more than 5 %."};
    const cryo::SimWarning unwetted{
        "LOAD_FACE_UNWETTED", cryo::WarningSeverity::Info,
        "Face loads removed 30 wetted face(s): a loaded face is no longer a cooled face."};
    auto tips = tipsFor({{"src 2", "rect", 30, 30, 30e-6, 1000000, 1},
                         {"src 2", "rect", 25, 25, 25e-6, 1200000, 1}},
                        {quantized30, unwetted}, {cryo::LoadFaceDir::PosZ, cryo::LoadFaceDir::NegZ});
    check(tips.size() == 2 && tips[1].find("LOAD_FOOTPRINT_QUANTIZED") == std::string::npos &&
              tips[1].find("LOAD_FACE_UNWETTED") == std::string::npos,
          "the -z twin names neither the +z twin's quantization nor the face-unwetted note");
    check(tips.size() == 2 && tips[0].find("See: LOAD_FOOTPRINT_QUANTIZED") != std::string::npos &&
              tips[0].find("LOAD_FACE_UNWETTED") == std::string::npos,
          "the +z twin keeps the quantization its own cell count identifies, but not the "
          "face-unwetted note a -z twin of its name could equally own");
    check(tips.size() == 2 && tips[0].size() > shared.size() &&
              tips[0].compare(tips[0].size() - shared.size(), shared.size(), shared) == 0 &&
              tips[1].compare(tips[1].size() - shared.size(), shared.size(), shared) == 0,
          "both twins point at the warnings list");
    // Same name AND same cell count: nothing tells the rows apart, so neither is blamed.
    tips = tipsFor({{"src 2", "rect", 30, 30, 30e-6, 1000000, 1},
                    {"src 2", "rect", 30, 30, 30e-6, 1000000, 1}},
                   {quantized30, unwetted}, {cryo::LoadFaceDir::PosZ, cryo::LoadFaceDir::PosZ});
    check(tips.size() == 2 && tips[0].find("LOAD_FOOTPRINT_QUANTIZED") == std::string::npos &&
              tips[1].find("LOAD_FOOTPRINT_QUANTIZED") == std::string::npos,
          "indistinguishable twins are attributed no quantization");
    // A name that happens to contain the engine's own closing quote cannot borrow another row's
    // message: `Heat source "a" x" landed on 3 cell(s)` is row `a" x`, not row `a`.
    tips = tipsFor({{"a", "rect", 3, 3, 3e-6, 1000000, 1},
                    {"a\" x", "rect", 3, 3, 3e-6, 1000000, 1}},
                   {{"LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Warning,
                     "Heat source \"a\" x\" landed on 3 cell(s); the realized area differs."}},
                   {cryo::LoadFaceDir::PosZ, cryo::LoadFaceDir::PosZ});
    check(tips.size() == 2 && tips[0].find("See:") == std::string::npos &&
              tips[1].find("See: LOAD_FOOTPRINT_QUANTIZED") != std::string::npos,
          "a quote inside a key does not match another row's text");
    // Unique keys are unaffected: no note, and a row whose key prefixes another's is not confused.
    tips = tipsFor({{"src 2", "rect", 4, 4, 4e-6, 1000000, 1},
                    {"src 22", "rect", 4, 4, 4e-6, 1000000, 1}},
                   {{"LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Warning,
                     "Heat source \"src 22\" landed on 4 cell(s); the realized area differs."}},
                   {cryo::LoadFaceDir::PosZ, cryo::LoadFaceDir::PosZ});
    check(tips.size() == 2 && tips[0].find("See:") == std::string::npos &&
              tips[0].find("Another row") == std::string::npos &&
              tips[1].find("See: LOAD_FOOTPRINT_QUANTIZED") != std::string::npos,
          "distinct names keep per-row attribution and carry no shared-name note");
  }

  {
    auto adaptive=readyResult(); // deliberately carry bogus uniform data: adaptive must never use it
    auto field=std::make_shared<cryo::AdaptivePlateField>();
    field->cells.resize(2);field->dofs=7;field->minCellSize=0.001;field->maxCellSize=0.004;
    field->resolution=cryo::AdaptiveResolutionState::BudgetExhausted;adaptive.adaptive=field;
    cryo::ContactSourceResult contact;contact.label="cpu";contact.appliedPower=40;
    contact.TbaseAvg=290;contact.junctionTemp=301;contact.junctionTempPeak=305;
    adaptive.contactSources=std::vector<cryo::ContactSourceResult>{contact};
    cryo::SourceBodyResult body;body.id="die";body.cellCount=2;body.junctionTemp=310;
    body.TmeanBody=300;adaptive.sourceBodies=std::vector<cryo::SourceBodyResult>{body};
    adaptive.loadPlacements=std::vector<cryo::LoadPlacementResult>{{"cpu","rect",40,2,0.001,40000,1}};
    cryo::app::PlateResultPresentationProvenance provenance;
    cryo::HeatSourceRect source;source.label="cpu";source.w=2;source.d=1;source.power=40;
    provenance.loadSources={source};
    const auto view=cryostudio::ui::presentPlateResults(&adaptive,false,&provenance);
    const auto& ready=std::get<PlateResultsReadyView>(view);
    check(ready.junctions.empty(),"adaptive presenter refuses grid-derived junction estimates");
    check(ready.contacts && !ready.contacts->empty() && ready.sourceBodies &&
          !ready.sourceBodies->empty() && ready.loadPlacements && !ready.loadPlacements->empty(),
          "adaptive presenter consumes engine contact/body/load aggregates");
    bool budget=false;
    for(const auto& item:ready.main) if(item.label=="Resolution check")
      budget=item.value=="budget exhausted" && item.tone==PlateResultTone::Warning;
    check(budget,"adaptive budget exhaustion remains separate from successful solve status");
    check(!ready.resolutionNote, "an unspecified budget limit gets no physical-region advice");
    field->resolutionReason = "Physical refinement request budget exhausted; all earlier requests and the latest completed level are retained.";
    field->requestedPolicy.temperatureTolerance = 0.125;
    const auto summary = [&]() {
      return std::get<PlateResultsReadyView>(cryostudio::ui::presentPlateResults(&adaptive, false, &provenance));
    };
    const auto fixedLimit = summary();
    check(fixedLimit.resolutionNote && fixedLimit.resolutionNote->find("8192") != std::string::npos &&
          fixedLimit.resolutionNote->find("0.125 K") != std::string::npos &&
          fixedLimit.resolutionNote->find("Temperature tolerance") != std::string::npos,
          "physical-region exhaustion identifies the limit and this run's accuracy target");
    field->requestedPolicy.markingFraction = 0.5;
    const auto lowerFraction = summary();
    check(lowerFraction.resolutionNote && lowerFraction.resolutionNote->find("Marking fraction") != std::string::npos,
          "a sub-unit marking fraction can mark fewer regions without relaxing the target");
    field->resolutionReason = "Adaptive solve allocation failed; any last complete level is retained.";
    check(!summary().resolutionNote, "memory exhaustion is distinct from region request exhaustion");

  }
  return failures == 0 ? 0 : 1;
}
