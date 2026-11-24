// ============================================================================================
// plate_lab_view_model_test.cpp - Plate Lab component-lifetime and instance-ownership contract.
// ============================================================================================
#include <cstdio>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "ui/platelab/plate_lab_view_model.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

}  // namespace

int main() {
  using cryostudio::ui::MeshUnit;
  using cryostudio::ui::PlateDraftDomain;
  using cryostudio::ui::PlateLabUiState;

  PlateLabUiState first;
  PlateLabUiState second;
  check(first.stlUnit == MeshUnit::Mm && !first.geoError.has_value() &&
            !first.loadmap.drag.has_value() && !first.loadmap.marquee.has_value() &&
            first.loadmap.selected.empty() && first.loadmap.presetId.empty() &&
            first.loadmap.presetPower == 400.0 && !first.loadmap.presetWarn.has_value() &&
            !first.applyStatus.has_value() && !first.bodyPresentation.keyed &&
            !first.resultsPresentation.view.has_value() && first.adapter.numberFields.empty(),
        "defaults mirror freshly mounted React components");

  cryostudio::ui::PlateFieldDraft& draft = cryostudio::ui::plateFieldDraft(first, 17);
  draft.buf[0] = '9';
  draft.editing = true;
  check(&draft == &cryostudio::ui::plateFieldDraft(first, 17),
        "one mounted view reuses a field draft by scoped id");
  check(second.adapter.numberFields.empty(),
        "separate Plate Lab state instances do not share adapter drafts");

  // Conditional-child lifetime: a field omitted in the next pass is an unmounted React child,
  // not an indefinitely-live immediate-mode edit buffer.
  cryostudio::ui::beginPlateDraftDomain(first, PlateDraftDomain::Controls);
  cryostudio::ui::plateFieldDraft(first, 31).editing = true;
  cryostudio::ui::plateFieldDraft(first, 32).editing = true;
  cryostudio::ui::endPlateDraftDomain(first, PlateDraftDomain::Controls);
  cryostudio::ui::beginPlateDraftDomain(first, PlateDraftDomain::Controls);
  (void)cryostudio::ui::plateFieldDraft(first, 32);
  cryostudio::ui::endPlateDraftDomain(first, PlateDraftDomain::Controls);
  check(first.adapter.numberFields.count(31) == 0 &&
            first.adapter.numberFields.count(32) == 1,
        "ending a draft pass drops fields omitted by a conditional subtree");

  // Structural source changes get a fresh semantic generation. Preset-local input state is a
  // separate component domain and must survive a source-list replacement.
  cryostudio::ui::beginPlateDraftDomain(first, PlateDraftDomain::LoadMapPreset);
  cryostudio::ui::plateFieldDraft(first, 41).editing = true;
  cryostudio::ui::endPlateDraftDomain(first, PlateDraftDomain::LoadMapPreset);
  cryostudio::ui::beginPlateDraftDomain(first, PlateDraftDomain::LoadMapSources);
  cryostudio::ui::plateFieldDraft(first, 42).editing = true;
  cryostudio::ui::endPlateDraftDomain(first, PlateDraftDomain::LoadMapSources);
  const std::uint64_t oldSourceGeneration =
      cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::LoadMapSources);
  cryostudio::ui::invalidatePlateDraftDomain(first, PlateDraftDomain::LoadMapSources);
  check(cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::LoadMapSources) ==
                oldSourceGeneration + 1 &&
            first.adapter.numberFields.count(42) == 0 &&
            first.adapter.numberFields.count(41) == 1,
        "source replacement advances only the source-row draft generation");

  cryo::HeatSourceRect edited;
  edited.x = 0.005;
  edited.y = 0.006;
  edited.w = 0.010;
  edited.d = 0.011;
  edited.power = 321.0;
  edited.label = "post-blur";
  edited.contactResistance = 17.0;
  cryo::HeatSourceRect other = edited;
  other.power = 88.0;
  other.label = "other";
  const std::vector<cryo::HeatSourceRect> postBlurSources{edited, other};
  const auto duplicated = cryostudio::ui::applyLoadMapStructuralIntent(
      postBlurSources, {0},
      {cryostudio::ui::LoadMapStructuralKind::Duplicate, 0, {}}, 0.060, 0.060);
  check(duplicated.applied && duplicated.sources.size() == 3 &&
            duplicated.sources.back().power == 321.0 &&
            duplicated.sources.back().contactResistance == std::optional<double>(17.0),
        "duplicate consumes the latest post-blur row values");

  cryo::HeatSourceRect preset = other;
  preset.power = 777.0;
  const auto replaced = cryostudio::ui::applyLoadMapStructuralIntent(
      postBlurSources, {0, 1},
      {cryostudio::ui::LoadMapStructuralKind::Replace, 0, {preset}}, 0.060, 0.060);
  check(replaced.applied && replaced.sources.size() == 1 &&
            replaced.sources[0].power == 777.0 && replaced.selected.empty(),
        "preset replacement wins after old row blur and clears selection");

  const auto removed = cryostudio::ui::applyLoadMapStructuralIntent(
      postBlurSources, {0, 1},
      {cryostudio::ui::LoadMapStructuralKind::Remove, 0, {}}, 0.060, 0.060);
  check(removed.applied && removed.sources.size() == 1 &&
            removed.sources[0].power == 88.0 && removed.selected == std::set<int>{0},
        "remove consumes post-blur rows and reindexes selection without identity reuse");

  cryostudio::ui::PlateLabFrameCommands frameCommands;
  cryostudio::ui::requestPlateRun(frameCommands);
  cryostudio::ui::requestPlateRun(frameCommands);
  check(cryostudio::ui::takePlateRunRequest(frameCommands),
        "Plate Lab frame coalesces Run intent until every sibling has submitted");
  check(!cryostudio::ui::takePlateRunRequest(frameCommands),
        "Plate Lab frame drains a Run command exactly once");

  // E13/P2 (D-E13-17/18): the body list and the Loop card are their own draft domains — a
  // structural change in one never advances another's generation (index-reused rows would
  // otherwise rebind drafts across domains).
  const std::uint64_t sourcesGen =
      cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::LoadMapSources);
  const std::uint64_t loopGen = cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::Loop);
  cryostudio::ui::invalidatePlateDraftDomain(first, PlateDraftDomain::LoadMapBodies);
  check(cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::LoadMapBodies) == 1 &&
            cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::LoadMapSources) ==
                sourcesGen &&
            cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::Loop) == loopGen,
        "body-list replacement advances only the LoadMapBodies generation");
  cryostudio::ui::invalidatePlateDraftDomain(first, PlateDraftDomain::Loop);
  check(cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::Loop) == loopGen + 1 &&
            cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::LoadMapBodies) == 1 &&
            cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::LoadMapSources) ==
                sourcesGen,
        "loop-card replacement advances only the Loop generation");
  cryostudio::ui::requestPlateLoopRun(frameCommands);
  cryostudio::ui::requestPlateLoopRun(frameCommands);
  check(!cryostudio::ui::takePlateRunRequest(frameCommands),
        "a Run-loop request never reads as a plain Run request");
  check(cryostudio::ui::takePlateLoopRunRequest(frameCommands),
        "Plate Lab frame coalesces Run-loop intent until every sibling has submitted");
  check(!cryostudio::ui::takePlateLoopRunRequest(frameCommands),
        "Plate Lab frame drains a Run-loop command exactly once");
  first.loopApplyStatus = cryo::app::AppState::ApplyResult{true, {}};

  first.stlUnit = MeshUnit::Inch;
  first.geoError = "old document import error";
  first.loadmap.drag = cryo::app::LoadMapDrag{};
  first.loadmap.marquee = cryo::app::LoadMapMarquee{};
  first.loadmap.selected = {1, 3};
  first.loadmap.presetId = "a100";
  first.loadmap.presetPower = 950.0;
  first.loadmap.presetWarn = "old footprint warning";
  first.applyStatus = cryo::app::AppState::ApplyResult{true, {}};

  cryostudio::ui::setPlateChannelsResultsMounted(first, true);
  check(first.applyStatus.has_value(),
        "a mounted ChannelsResults child retains its feedback across channel results");
  cryostudio::ui::setPlateChannelsResultsMounted(first, false);
  check(!first.applyStatus.has_value() && first.stlUnit == MeshUnit::Inch &&
            first.loadmap.presetId == "a100",
        "unmounting ChannelsResults clears only its local feedback");

  first.applyStatus = cryo::app::AppState::ApplyResult{false, "old graph"};
  first.bodyPresentation.keyed = true;
  first.bodyPresentation.generation = 7;
  first.resultsPresentation.view =
      cryostudio::ui::PlateResultsEmptyView{"cached result presentation"};
  cryostudio::ui::plateLabViewUnmounted(first);
  check(first.stlUnit == MeshUnit::Mm && !first.geoError.has_value(),
        "Plate Lab unmount resets MeshPanel locals");
  check(!first.loadmap.drag.has_value() && !first.loadmap.marquee.has_value() &&
            first.loadmap.selected.empty() && first.loadmap.presetId.empty() &&
            first.loadmap.presetPower == 400.0 && !first.loadmap.presetWarn.has_value(),
        "Plate Lab unmount resets every LoadMapEditor local");
  check(!first.applyStatus.has_value() && !first.bodyPresentation.keyed &&
            first.bodyPresentation.generation == 0 &&
            !first.resultsPresentation.view.has_value() && first.adapter.numberFields.empty(),
        "Plate Lab unmount drops presentation caches, result feedback, and adapter drafts");
  check(!first.loopApplyStatus.has_value() &&
            cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::LoadMapBodies) == 0 &&
            cryostudio::ui::plateDraftGeneration(first, PlateDraftDomain::Loop) == 0,
        "Plate Lab unmount drops the loop apply status and the E13/P2 draft generations");
  // E18 2F.4: the custom-fluid editor draft defaults to closed (nullopt), and an unmount drops an
  // open draft. (Its reset on a document replace is 2F.5's afterDocumentReplaced work.)
  check(!cryostudio::ui::PlateLabUiState{}.customFluidDraft.has_value(),
        "the custom-fluid editor draft defaults to closed");
  first.customFluidDraft = cryostudio::ui::CustomFluidDraft{};
  first.customFluidDraft->T0 = 300.0;
  cryostudio::ui::plateLabViewUnmounted(first);
  check(!first.customFluidDraft.has_value(), "Plate Lab unmount drops an open custom-fluid draft");
  check(second.stlUnit == MeshUnit::Mm && second.adapter.numberFields.empty(),
        "unmounting one Plate Lab instance leaves another instance untouched");

  return failures == 0 ? 0 : 1;
}
