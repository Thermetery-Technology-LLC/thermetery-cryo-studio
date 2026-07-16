// ============================================================================================
// cad_plan.hpp — pure native mirror of src/ui/platelab/viewportModel.ts buildCadPlan.
//
// Turns the derived plate geometry (merged mesh + per-body split + hidden-body indices) into the
// list of translucent CAD surfaces the viewport rasterizes. No ImGui / render dependency beyond
// the borrowed CadSurfaceRef struct, so the selection policy is unit-testable on its own.
// ============================================================================================
#pragma once

#include <vector>

#include "cryo/types.hpp"  // TriangleMesh
#include "render3d.hpp"    // CadSurfaceRef

namespace cryostudio::ui {

enum class CadSource { None, Merged, Bodies };

struct CadPlan {
  CadSource source{CadSource::None};
  /// Surfaces borrow the mesh/body `positions` — the caller owns the meshes and must outlive use.
  std::vector<CadSurfaceRef> surfaces;
};

/// Split imported bodies take precedence when the array is non-empty. Empty bodies are skipped,
/// and a non-empty bodies array never falls back to the merged mesh even when every body is empty
/// (the current viewport contract). Hidden bodies are kept but flagged `ghost` (faint translucent
/// overlay), byte-for-byte matching the web buildCadPlan.
CadPlan buildCadPlan(const cryo::TriangleMesh* mesh, const std::vector<cryo::TriangleMesh>& bodies,
                     const std::vector<int>& hiddenBodies);

}  // namespace cryostudio::ui
