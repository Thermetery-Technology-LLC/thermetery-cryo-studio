// ============================================================================================
// plate_lab_view_model.cpp - pure Plate Lab component-lifetime transitions.
// ============================================================================================
#include "ui/platelab/plate_lab_view_model.hpp"

#include <algorithm>
#include <cassert>
#include <utility>

namespace cryostudio::ui {

namespace {

std::size_t domainIndex(PlateDraftDomain domain) {
  return static_cast<std::size_t>(domain);
}

}  // namespace

PlateFieldDraft& plateFieldDraft(PlateLabUiState& state, std::uint32_t fieldId) {
  PlateLabAdapterState& adapter = state.adapter;
  const PlateDraftDomain domain =
      adapter.activeDraftDomain.value_or(PlateDraftDomain::Controls);
  const std::uint64_t generation = adapter.draftGenerations[domainIndex(domain)];
  PlateFieldDraft& draft = adapter.numberFields[fieldId];
  if (draft.domain != domain || draft.generation != generation) {
    draft = PlateFieldDraft{};
    draft.domain = domain;
    draft.generation = generation;
  }
  draft.lastSeenPass = adapter.activeDraftPass;
  return draft;
}

void beginPlateDraftDomain(PlateLabUiState& state, PlateDraftDomain domain) {
  PlateLabAdapterState& adapter = state.adapter;
  assert(!adapter.activeDraftDomain.has_value());
  adapter.activeDraftDomain = domain;
  adapter.activeDraftPass = adapter.nextDraftPass++;
}

void endPlateDraftDomain(PlateLabUiState& state, PlateDraftDomain domain) {
  PlateLabAdapterState& adapter = state.adapter;
  assert(adapter.activeDraftDomain == std::optional<PlateDraftDomain>(domain));
  const std::uint64_t pass = adapter.activeDraftPass;
  for (auto it = adapter.numberFields.begin(); it != adapter.numberFields.end();) {
    if (it->second.domain == domain && it->second.lastSeenPass != pass)
      it = adapter.numberFields.erase(it);
    else
      ++it;
  }
  adapter.activeDraftDomain.reset();
  adapter.activeDraftPass = 0;
}

void invalidatePlateDraftDomain(PlateLabUiState& state, PlateDraftDomain domain) {
  PlateLabAdapterState& adapter = state.adapter;
  ++adapter.draftGenerations[domainIndex(domain)];
  for (auto it = adapter.numberFields.begin(); it != adapter.numberFields.end();) {
    if (it->second.domain == domain)
      it = adapter.numberFields.erase(it);
    else
      ++it;
  }
}

std::uint64_t plateDraftGeneration(const PlateLabUiState& state, PlateDraftDomain domain) {
  return state.adapter.draftGenerations[domainIndex(domain)];
}

LoadMapStructuralResult applyLoadMapStructuralIntent(
    const std::vector<cryo::HeatSourceRect>& sources, const std::set<int>& selected,
    const LoadMapStructuralIntent& intent, double plateW, double plateD) {
  LoadMapStructuralResult result{false, sources, selected};
  switch (intent.kind) {
    case LoadMapStructuralKind::Replace:
      result.sources = intent.replacement;
      result.selected.clear();
      result.applied = true;
      break;
    case LoadMapStructuralKind::Duplicate:
      if (intent.index < sources.size()) {
        result.sources = cryo::app::withDuplicatedSource(
            sources, static_cast<int>(intent.index), plateW, plateD);
        result.selected = {static_cast<int>(sources.size())};
        result.applied = true;
      }
      break;
    case LoadMapStructuralKind::Remove:
      if (intent.index < sources.size()) {
        result.sources.clear();
        result.sources.reserve(sources.size() - 1);
        for (std::size_t i = 0; i < sources.size(); ++i)
          if (i != intent.index) result.sources.push_back(sources[i]);
        result.selected =
            cryo::app::reindexAfterRemove(selected, static_cast<int>(intent.index));
        result.applied = true;
      }
      break;
    case LoadMapStructuralKind::Add:
      result.sources = cryo::app::withAddedSource(sources, plateW, plateD);
      result.selected = {static_cast<int>(sources.size())};
      result.applied = true;
      break;
  }
  return result;
}

void requestPlateRun(PlateLabFrameCommands& commands) { commands.runRequested = true; }

bool takePlateRunRequest(PlateLabFrameCommands& commands) {
  const bool requested = commands.runRequested;
  commands.runRequested = false;
  return requested;
}

// E13/P2 (D-E13-17): the Loop card's "Run loop" — the same coalesce-then-drain-once contract.
void requestPlateLoopRun(PlateLabFrameCommands& commands) { commands.loopRunRequested = true; }

bool takePlateLoopRunRequest(PlateLabFrameCommands& commands) {
  const bool requested = commands.loopRunRequested;
  commands.loopRunRequested = false;
  return requested;
}

PlateWorkspaceLayout plateWorkspaceLayout(float width, float scale, const PlateWorkspaceState& state) {
  width = std::max(1.0f, width);
  const float gap = 6.0f * scale;
  const bool modelFits = width >= 1040.0f * scale;
  const bool compact = width < 790.0f * scale;
  if (compact)
    return {false, true, 0.0f, state.compactInspector ? 0.0f : width,
            state.compactInspector ? width : 0.0f, gap};

  const float model = modelFits && state.showModel ?
      std::clamp(width * 0.15f, 168.0f * scale, 228.0f * scale) : 0.0f;
  const float inspector = state.showInspector ?
      std::clamp(width * 0.27f, 296.0f * scale, 420.0f * scale) : 0.0f;
  const float canvas = width - model - inspector - (model > 0 ? gap : 0) - (inspector > 0 ? gap : 0);
  return {modelFits, false, model, canvas, inspector, gap};
}

void plateLabViewUnmounted(PlateLabUiState& state) {
  const auto panes = state.workspace;
  state = PlateLabUiState{};
  state.workspace.showModel = panes.showModel;
  state.workspace.showInspector = panes.showInspector;
  state.workspace.compactInspector = panes.compactInspector;
}

void resetLoopUiOnDocumentReplace(PlateLabUiState& state) {
  state.chillerSinkStash.reset();
  state.loopCardMessage.reset();
  state.customFluidDraft.reset();
  state.coolantPreview = CoolantPreviewState{};
  state.evaporatorApplyStatus.reset();
  state.evaporatorApplyRequested = false;
}

void clearApplyStatusesAfterRestore(PlateLabUiState& state) {
  state.applyStatus.reset();
  state.loopApplyStatus.reset();
  state.evaporatorApplyStatus.reset();
}

void requestEvaporatorApply(PlateLabUiState& state) { state.evaporatorApplyRequested = true; }

bool takeEvaporatorApplyRequest(PlateLabUiState& state) {
  const bool requested = state.evaporatorApplyRequested;
  state.evaporatorApplyRequested = false;
  return requested;
}

namespace {
bool previewIsFor(const CoolantPreview& preview, const CoolantPreviewRequest& request) {
  return preview.fluid == request.fluid && preview.pressure == request.pressure &&
         preview.anchorK == request.anchorK;
}
}  // namespace

CoolantPreviewStep stepCoolantPreview(CoolantPreviewState& state,
                                      const std::optional<CoolantPreviewRequest>& current) {
  if (state.wanted == current) return CoolantPreviewStep::None;
  state.wanted = current;
  state.shown.reset();
  state.pendingTicket.reset();
  if (!current.has_value()) return CoolantPreviewStep::None;
  return coolantPreviewOnWorker(current->fluid) ? CoolantPreviewStep::SubmitToWorker
                                                : CoolantPreviewStep::ComputeHere;
}

void coolantPreviewSubmitted(CoolantPreviewState& state, std::uint64_t ticket) {
  state.pendingTicket = ticket;
}

bool acceptCoolantPreview(CoolantPreviewState& state, std::uint64_t ticket, CoolantPreview preview) {
  if (!state.pendingTicket.has_value() || *state.pendingTicket != ticket) return false;
  if (!state.wanted.has_value() || !previewIsFor(preview, *state.wanted)) return false;
  state.pendingTicket.reset();
  state.shown = std::move(preview);
  return true;
}

bool acceptLocalCoolantPreview(CoolantPreviewState& state, CoolantPreview preview) {
  if (state.pendingTicket.has_value()) return false;
  if (!state.wanted.has_value() || !previewIsFor(preview, *state.wanted)) return false;
  state.shown = std::move(preview);
  return true;
}

void setPlateChannelsResultsMounted(PlateLabUiState& state, bool mounted) {
  if (!mounted) state.applyStatus.reset();
}

}  // namespace cryostudio::ui
