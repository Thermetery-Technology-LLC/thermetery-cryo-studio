// ============================================================================================
// ui/view_registry.cpp — one owner for native view identity and presentation metadata.
// ============================================================================================
#include "view_registry.hpp"

namespace cryostudio::ui {

const std::array<ViewDescriptor, 4>& viewRegistry() {
  // The persisted dock titles and serialized workspace keys outlive display-label changes.
  static constexpr std::array<ViewDescriptor, 4> kViews{{
      {cryo::app::AppView::Builder, "builder", "Builder", "Builder"},
      {cryo::app::AppView::Workshop, "workshop", "Workshop", "Workshop"},
      {cryo::app::AppView::Platelab, "platelab", "Plate Lab", "Plate Lab"},
      {cryo::app::AppView::Results, "results", "Cycle results", "Results"},
  }};
  return kViews;
}

const ViewDescriptor& viewDescriptor(cryo::app::AppView view) {
  for (const ViewDescriptor& candidate : viewRegistry()) {
    if (candidate.view == view) return candidate;
  }
  // AppView is closed and every enumerator is pinned by view_registry_test. Retain a defined
  // fallback for corrupted/out-of-range values rather than indexing outside the registry.
  return viewRegistry().front();
}

}  // namespace cryostudio::ui
