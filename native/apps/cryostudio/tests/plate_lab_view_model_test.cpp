// ============================================================================================
// plate_lab_view_model_test.cpp - Plate Lab component-lifetime and instance-ownership contract.
// ============================================================================================
#include <cstdint>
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

// ---- E18 2F.5 -------------------------------------------------------------------------------
using cryostudio::ui::CoolantPreview;
using cryostudio::ui::CoolantPreviewRequest;
using cryostudio::ui::CoolantPreviewStep;

CoolantPreviewRequest incompRequest(const char* name, double fraction, double anchorK) {
  CoolantPreviewRequest r;
  r.fluid.kind = cryo::CoolantFluidKind::Incomp;
  r.fluid.name = name;
  r.fluid.massFraction = fraction;
  r.pressure = 2e5;
  r.anchorK = anchorK;
  return r;
}

CoolantPreview previewFor(const CoolantPreviewRequest& r, double rho) {
  CoolantPreview p;
  p.fluid = r.fluid;
  p.pressure = r.pressure;
  p.anchorK = r.anchorK;
  p.knot = cryostudio::ui::CoolantPreviewKnot{r.anchorK, rho, 3600.0, 4e-3, 0.45};
  p.freezeT = 258.0;
  return p;
}

// Acceptance test 4 (spec 2F): a document replace resets the loop UI state. One row per
// non-persisted Loop card field: how the test fills it and what its default is. A new field
// (2F.6: evaporatorApplyStatus) adds one row here and one line in resetLoopUiOnDocumentReplace.
struct LoopUiField {
  const char* name;
  void (*fill)(cryostudio::ui::PlateLabUiState&);
  bool (*atDefault)(const cryostudio::ui::PlateLabUiState&);
};

const LoopUiField kLoopUiFields[] = {
    {"chillerSinkStash",
     [](cryostudio::ui::PlateLabUiState& s) {
       s.chillerSinkStash = cryo::SinkSpec{cryo::SinkKind::Setpoint, 250.0, {}, {}};
     },
     [](const cryostudio::ui::PlateLabUiState& s) { return !s.chillerSinkStash.has_value(); }},
    {"loopCardMessage",
     [](cryostudio::ui::PlateLabUiState& s) {
       s.loopCardMessage = cryostudio::ui::LoopCardMessage{"refused", true, 9};
     },
     [](const cryostudio::ui::PlateLabUiState& s) { return !s.loopCardMessage.has_value(); }},
    {"customFluidDraft",
     [](cryostudio::ui::PlateLabUiState& s) {
       s.customFluidDraft = cryostudio::ui::CustomFluidDraft{};
       s.customFluidDraft->T0 = 300.0;
     },
     [](const cryostudio::ui::PlateLabUiState& s) { return !s.customFluidDraft.has_value(); }},
    {"coolantPreview",
     [](cryostudio::ui::PlateLabUiState& s) {
       const CoolantPreviewRequest a = incompRequest("MEG", 0.3, 263.15);
       (void)cryostudio::ui::stepCoolantPreview(s.coolantPreview, a);
       cryostudio::ui::coolantPreviewSubmitted(s.coolantPreview, 41);
       s.coolantPreview.shown = previewFor(a, 1050.0);
       s.coolantPreview.workerBusy = true;
     },
     [](const cryostudio::ui::PlateLabUiState& s) {
       return !s.coolantPreview.wanted.has_value() && !s.coolantPreview.pendingTicket.has_value() &&
              !s.coolantPreview.shown.has_value() && !s.coolantPreview.workerBusy;
     }},
    // E18 2F.6: the Evaporator Apply status and its frame request.
    {"evaporatorApplyStatus",
     [](cryostudio::ui::PlateLabUiState& s) {
       s.evaporatorApplyStatus = cryo::app::AppState::ApplyResult{true, {}};
     },
     [](const cryostudio::ui::PlateLabUiState& s) { return !s.evaporatorApplyStatus.has_value(); }},
    {"evaporatorApplyRequested",
     [](cryostudio::ui::PlateLabUiState& s) { cryostudio::ui::requestEvaporatorApply(s); },
     [](const cryostudio::ui::PlateLabUiState& s) { return !s.evaporatorApplyRequested; }},
};

// E18 2F.6: the Evaporator Apply request is taken once: the shell applies once per press.
void evaporatorApplyRequestIsTakenOnce() {
  cryostudio::ui::PlateLabUiState s;
  check(!cryostudio::ui::takeEvaporatorApplyRequest(s), "2F.6: no press, no apply");
  cryostudio::ui::requestEvaporatorApply(s);
  check(cryostudio::ui::takeEvaporatorApplyRequest(s), "2F.6: a press is taken");
  check(!cryostudio::ui::takeEvaporatorApplyRequest(s), "2F.6: a press is taken only once");
}

void documentReplaceResetsLoopUiState() {
  using cryostudio::ui::PlateLabUiState;
  const PlateLabUiState fresh;
  for (const LoopUiField& f : kLoopUiFields) {
    if (!f.atDefault(fresh)) {
      std::fprintf(stderr, "FAIL: 2F.5 test 4: %s is not at its default in PlateLabUiState{}\n",
                   f.name);
      ++failures;
    }
  }
  PlateLabUiState s;
  for (const LoopUiField& f : kLoopUiFields) f.fill(s);
  s.stlUnit = cryostudio::ui::MeshUnit::Inch;  // not a Loop card field: the reset leaves it
  for (const LoopUiField& f : kLoopUiFields) {
    if (f.atDefault(s)) {
      std::fprintf(stderr, "FAIL: 2F.5 test 4: filling %s left it at its default\n", f.name);
      ++failures;
    }
  }
  const std::uint64_t staleTicket = *s.coolantPreview.pendingTicket;
  const CoolantPreviewRequest staleRequest = *s.coolantPreview.wanted;

  cryostudio::ui::resetLoopUiOnDocumentReplace(s);  // what 1A's afterDocumentReplaced hook runs
  for (const LoopUiField& f : kLoopUiFields) {
    if (!f.atDefault(s)) {
      std::fprintf(stderr, "FAIL: 2F.5 test 4: the document-replace reset left %s set\n", f.name);
      ++failures;
    }
  }
  check(s.stlUnit == cryostudio::ui::MeshUnit::Inch,
        "2F.5 test 4: the loop reset touches only the Loop card fields");

  // A preview completion from before the replace is dropped, and stays dropped after design B
  // asks for the very same request (its new ticket differs).
  check(!cryostudio::ui::acceptCoolantPreview(s.coolantPreview, staleTicket,
                                              previewFor(staleRequest, 1050.0)) &&
            !s.coolantPreview.shown.has_value(),
        "2F.5 test 4: a preview completion from before the replace is dropped");
  check(cryostudio::ui::stepCoolantPreview(s.coolantPreview, staleRequest) ==
            CoolantPreviewStep::SubmitToWorker,
        "2F.5 test 4: design B's identical request is submitted afresh");
  cryostudio::ui::coolantPreviewSubmitted(s.coolantPreview, staleTicket + 1);
  check(!cryostudio::ui::acceptCoolantPreview(s.coolantPreview, staleTicket,
                                              previewFor(staleRequest, 1050.0)),
        "2F.5 test 4: the old ticket still answers nothing after design B submits");
  check(cryostudio::ui::acceptCoolantPreview(s.coolantPreview, staleTicket + 1,
                                             previewFor(staleRequest, 1051.0)) &&
            s.coolantPreview.shown.has_value() && s.coolantPreview.shown->knot->rho == 1051.0 &&
            !s.coolantPreview.pendingTicket.has_value(),
        "2F.5 test 4: design B's own completion is shown");

  // The full Plate Lab unmount (which the hook also runs) clears the preview state too.
  cryostudio::ui::plateLabViewUnmounted(s);
  for (const LoopUiField& f : kLoopUiFields) {
    if (!f.atDefault(s)) {
      std::fprintf(stderr, "FAIL: 2F.5: the Plate Lab unmount left %s set\n", f.name);
      ++failures;
    }
  }
}

// The preview identity rules: a newer request supersedes a pending one, a late answer to the old
// request is dropped, an answer must match its request's inputs, an unchanged request submits
// nothing, and library/custom fluids are computed on the UI thread.
// E17 1B.8 (U3): after an undo or a redo the three "Applied ..." lines go, and only they: a
// restore that did not change the plate keeps every other Plate Lab UI value, the Loop card's
// included.
void restoreClearsOnlyApplyStatuses() {
  using cryostudio::ui::PlateLabUiState;
  PlateLabUiState s;
  s.applyStatus = cryo::app::AppState::ApplyResult{true, ""};
  s.loopApplyStatus = cryo::app::AppState::ApplyResult{true, ""};
  s.evaporatorApplyStatus = cryo::app::AppState::ApplyResult{false, "no evaporator"};
  for (const LoopUiField& f : kLoopUiFields) {
    if (std::string(f.name) != "evaporatorApplyStatus") f.fill(s);
  }
  s.stlUnit = cryostudio::ui::MeshUnit::Inch;
  s.geoError = "bad face";
  s.loadmap.presetId = "gpu";
  s.loadmap.presetPower = 700.0;

  cryostudio::ui::clearApplyStatusesAfterRestore(s);
  check(!s.applyStatus.has_value(), "1B.8 U3: a restore clears applyStatus");
  check(!s.loopApplyStatus.has_value(), "1B.8 U3: a restore clears loopApplyStatus");
  check(!s.evaporatorApplyStatus.has_value(), "1B.8 U3: a restore clears evaporatorApplyStatus");
  for (const LoopUiField& f : kLoopUiFields) {
    if (std::string(f.name) == "evaporatorApplyStatus") continue;
    if (f.atDefault(s)) {
      std::fprintf(stderr, "FAIL: 1B.8 U3: a restore reset %s\n", f.name);
      ++failures;
    }
  }
  check(s.stlUnit == cryostudio::ui::MeshUnit::Inch && s.geoError == "bad face" &&
            s.loadmap.presetId == "gpu" && s.loadmap.presetPower == 700.0,
        "1B.8 U3: a restore keeps the rest of the Plate Lab UI state");
  const PlateLabUiState fresh;
  PlateLabUiState cleared = fresh;
  cryostudio::ui::clearApplyStatusesAfterRestore(cleared);
  check(!cleared.applyStatus && !cleared.loopApplyStatus && !cleared.evaporatorApplyStatus,
        "1B.8 U3: clearing a state with no status is harmless");
}

void coolantPreviewIdentity() {
  cryostudio::ui::CoolantPreviewState st;
  const CoolantPreviewRequest a = incompRequest("MEG", 0.3, 263.15);
  CoolantPreviewRequest b = a;
  b.anchorK = 265.15;  // the user edited the setpoint
  check(cryostudio::ui::stepCoolantPreview(st, std::nullopt) == CoolantPreviewStep::None,
        "2F.5: no request, nothing to preview");
  check(cryostudio::ui::stepCoolantPreview(st, a) == CoolantPreviewStep::SubmitToWorker,
        "2F.5: an INCOMP request goes to the worker");
  cryostudio::ui::coolantPreviewSubmitted(st, 1);
  check(cryostudio::ui::stepCoolantPreview(st, a) == CoolantPreviewStep::None,
        "2F.5: an unchanged request submits nothing");
  check(cryostudio::ui::stepCoolantPreview(st, b) == CoolantPreviewStep::SubmitToWorker &&
            !st.pendingTicket.has_value() && !st.shown.has_value(),
        "2F.5: a changed draft drops the pending ticket and the shown preview");
  cryostudio::ui::coolantPreviewSubmitted(st, 2);
  check(!cryostudio::ui::acceptCoolantPreview(st, 1, previewFor(a, 1050.0)) && !st.shown,
        "2F.5: a preview that arrives after its draft changed is dropped");
  check(!cryostudio::ui::acceptCoolantPreview(st, 2, previewFor(a, 1050.0)) && !st.shown,
        "2F.5: a completion whose inputs are not the wanted request's is dropped");
  check(cryostudio::ui::acceptCoolantPreview(st, 2, previewFor(b, 1049.0)) && st.shown &&
            st.shown->anchorK == 265.15,
        "2F.5: the current request's completion is shown");
  check(!cryostudio::ui::acceptCoolantPreview(st, 2, previewFor(b, 1.0)) &&
            st.shown->knot->rho == 1049.0,
        "2F.5: a ticket is answered once");
  check(cryostudio::ui::stepCoolantPreview(st, std::nullopt) == CoolantPreviewStep::None &&
            !st.wanted && !st.shown,
        "2F.5: the chiller loop turned off clears the preview");

  CoolantPreviewRequest custom;
  custom.fluid.kind = cryo::CoolantFluidKind::Custom;
  custom.fluid.name = "custom";
  custom.pressure = 2e5;
  custom.anchorK = 300.0;
  check(cryostudio::ui::stepCoolantPreview(st, custom) == CoolantPreviewStep::ComputeHere,
        "2F.5: a custom fluid is previewed on the UI thread");
  check(!cryostudio::ui::acceptLocalCoolantPreview(st, previewFor(a, 1.0)) && !st.shown,
        "2F.5: a local preview of another request is not shown");
  check(cryostudio::ui::acceptLocalCoolantPreview(st, previewFor(custom, 990.0)) && st.shown,
        "2F.5: the local preview of the current request is shown");
  CoolantPreviewRequest library = custom;
  library.fluid.kind = cryo::CoolantFluidKind::Library;
  library.fluid.name = "IPA";
  check(cryostudio::ui::stepCoolantPreview(st, library) == CoolantPreviewStep::ComputeHere,
        "2F.5: a library fluid is previewed on the UI thread");
  CoolantPreviewRequest heos = custom;
  heos.fluid = cryo::CoolantFluidSpec{};
  check(cryostudio::ui::stepCoolantPreview(st, heos) == CoolantPreviewStep::SubmitToWorker,
        "2F.5: a CoolProp HEOS liquid goes to the worker");
}

}  // namespace

int main() {
  using cryostudio::ui::MeshUnit;
  using cryostudio::ui::PlateDraftDomain;
  using cryostudio::ui::PlateLabUiState;

  // Scaled native workspaces keep the model usable without summing fixed rail widths
  // past the window edge. The same plan drives the actual ImGui child sizes.
  cryostudio::ui::PlateWorkspaceState workspace;
  const auto wide = cryostudio::ui::plateWorkspaceLayout(1280, 1, workspace);
  check(wide.modelWidth > 0 && wide.inspectorWidth > 0 && wide.canvasWidth > 700 &&
            wide.modelWidth + wide.inspectorWidth + wide.canvasWidth + wide.gap * 2 <= 1280.01f,
        "wide model, canvas and inspector fit and leave most of the work area to CAD");
  for (float dpi : {1.25f, 1.5f}) {
    const auto scaled = cryostudio::ui::plateWorkspaceLayout(1240, dpi, workspace);
    check(scaled.modelWidth == 0 && scaled.canvasWidth > 440 * dpi && scaled.inspectorWidth > 0,
          "125 and 150 percent layouts collapse the model rail before squeezing CAD");
  }
  const auto compact = cryostudio::ui::plateWorkspaceLayout(700, 1.5f, workspace);
  check(compact.compact && compact.canvasWidth == 700 && compact.inspectorWidth == 0,
        "compact workspace starts on a full-width canvas");
  workspace.compactInspector = true;
  const auto inspect = cryostudio::ui::plateWorkspaceLayout(700, 1.5f, workspace);
  check(inspect.inspectorWidth == 700 && inspect.canvasWidth == 0,
        "compact inspector replaces the canvas without reserving its width");
  workspace.showModel = workspace.showInspector = false;
  const auto focused = cryostudio::ui::plateWorkspaceLayout(1280, 1, workspace);
  check(focused.canvasWidth == 1280 && focused.modelWidth == 0 && focused.inspectorWidth == 0,
        "hiding both rails gives the canvas the full workspace");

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
  first.workspace.page = cryostudio::ui::PlateWorkspacePage::Component;
  first.workspace.component = 13;
  first.workspace.showModel = false;
  first.workspace.showInspector = false;
  first.workspace.compactInspector = true;
  cryostudio::ui::plateLabViewUnmounted(first);
  check(first.workspace.page == cryostudio::ui::PlateWorkspacePage::Geometry &&
            first.workspace.component == 0 && !first.workspace.showModel &&
            !first.workspace.showInspector && first.workspace.compactInspector,
        "changing documents drops the old object without reopening the user's panes");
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

  documentReplaceResetsLoopUiState();
  restoreClearsOnlyApplyStatuses();
  evaporatorApplyRequestIsTakenOnce();
  coolantPreviewIdentity();

  check(second.stlUnit == MeshUnit::Mm && second.adapter.numberFields.empty(),
        "unmounting one Plate Lab instance leaves another instance untouched");

  return failures == 0 ? 0 : 1;
}
