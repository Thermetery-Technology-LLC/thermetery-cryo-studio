#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "ui/platelab/die_handle_model.hpp"
#include "ui/platelab/region_editor_model.hpp"

namespace cryostudio::ui {

struct ViewportEditSelection {
  bool region{false};
  std::size_t index{0};  // source index, or region index within bodyIndex
  std::size_t bodyIndex{0};
  int dir{-1};
  bool operator==(const ViewportEditSelection&) const = default;
};

struct ViewportEditHit {
  ViewportEditSelection selection;
  std::array<double, 3> point{};
  double distance{0};
};

struct DieHandleDrag {
  DieHandle handle;
  DieHandlePlane plane;
  std::optional<double> snapSpacing{};  // captured at press, in metres
};

struct ViewportEditDrag {
  std::array<double, 3> anchor{};
  std::array<double, 2> screenStart{};
  cryo::HeatSourceRect load;
  cryo::HeatRegionSpec region;
  bool moved{false};
  std::optional<DieHandleDrag> dieHandle{};
  bool wasDirty{false};
};

struct ViewportEditState {
  std::optional<ViewportEditSelection> selected;
  std::optional<ViewportEditDrag> drag;
  cryo::HeatSourceRect load;
  cryo::HeatRegionSpec region;
  std::string identity;
  std::string bodyIdentity;
  std::uint64_t revision{0};
  bool dirty{false};
  std::string message;
};

/// Nearest axis-aligned authored overlay face along the cursor ray. No hit on an unsupported
/// face, a parallel ray, or behind the ray origin. Fixed order breaks exact depth ties.
std::optional<ViewportEditHit> pickViewportEditQuad(const std::vector<PlacementQuad>& quads,
    const CursorRay& ray, std::optional<double> nearestSurface, bool selectThroughSurfaces,
    double surfaceTolerance = 0.0);
bool viewportEditPointerMoved(const std::array<double, 2>& start,
                              const std::array<double, 2>& current, double pixelThreshold);
bool viewportEditMatches(const ViewportEditSelection& selected, const PlacementQuad& quad);
bool syncViewportEditSelection(ViewportEditState& state,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies, std::uint64_t revision);
// A context command captures one exact authored revision; it cannot retarget after edits.
bool viewportEditContextMatches(const ViewportEditState&,
    const std::vector<cryo::HeatSourceRect>&, const std::vector<cryo::SourceBodySpec>&,
    std::uint64_t capturedRevision, std::uint64_t currentRevision);
bool discardViewportEditDraft(ViewportEditState&,
    const std::vector<cryo::HeatSourceRect>&, const std::vector<cryo::SourceBodySpec>&,
    std::uint64_t currentRevision);
/// Select from the tree or canvas and seed the inspector's draft without starting a gesture.
bool selectViewportEditObject(ViewportEditState& state, const ViewportEditSelection& selection,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies, std::uint64_t revision);
bool beginViewportEditDrag(ViewportEditState& state, const ViewportEditHit& hit,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies, std::uint64_t revision);
/// A handle belongs to the already selected die and starts from its current inspector draft.
bool beginSelectedDieHandleDrag(ViewportEditState& state, const ViewportEditHit& hit,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies, std::uint64_t revision);
/// Translation is relative to the original grab point, preserving both the grab offset and
/// normal coordinate. Drafts stay local until a valid release or explicit inspector Apply.
bool moveViewportEditDrag(ViewportEditState& state, const CursorRay& ray,
    const std::array<std::array<double, 3>, 2>& plateBounds,
    const std::vector<cryo::SourceBodySpec>& bodies, bool pastDragThreshold);
void cancelViewportEditDrag(ViewportEditState& state);
std::string viewportEditDraftRefusal(const ViewportEditState& state,
    const std::array<std::array<double, 3>, 2>& plateBounds,
    const std::vector<cryo::SourceBodySpec>& bodies);
/// Release outside the canvas, Escape, stale input, unsupported faces and simple selection
/// clicks never commit. The caller applies a successful draft once through its store callback.
bool finishViewportEditDrag(ViewportEditState& state, bool releasedOverViewport,
    std::uint64_t revision, const std::array<std::array<double, 3>, 2>& plateBounds,
    const std::vector<cryo::SourceBodySpec>& bodies);

}  // namespace cryostudio::ui
