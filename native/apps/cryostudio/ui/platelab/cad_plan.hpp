// ============================================================================================
// cad_plan.hpp — pure native mirror of src/ui/platelab/viewportModel.ts buildCadPlan.
//
// Turns the derived plate geometry (merged mesh + per-body split + hidden-body indices) into the
// list of translucent CAD surfaces the viewport rasterizes. No ImGui / render dependency beyond
// the borrowed CadSurfaceRef struct, so the selection policy is unit-testable on its own.
//
// E13/P2 (D-E13-18, NATIVE-ONLY — the web neither authors nor draws source bodies): the 5-arg
// overload also emits one tinted box per 3-D source body, so the dies are visible BEFORE a solve
// (the whole point of authoring them in the load map). Those boxes are GENERATED, not borrowed,
// so the plan OWNS them — see CadPlan::owned for the pointer-stability rule.
// ============================================================================================
#pragma once

#include <array>
#include <optional>
#include <vector>

#include "cryo/types.hpp"  // TriangleMesh, SourceBodySpec
#include "render3d.hpp"    // CadSurfaceRef

namespace cryostudio::ui {

enum class CadSource { None, Merged, Bodies };

struct CadPlan {
  CadSource source{CadSource::None};
  /// Surfaces borrow the mesh/body `positions` — the caller owns the meshes and must outlive use.
  std::vector<CadSurfaceRef> surfaces;
  /// E13/P2: meshes the PLAN itself owns (the generated source-body boxes). `surfaces` points
  /// into these, so the vector is RESERVED to its final size before the first ref is taken and
  /// never grows afterwards; moving the plan moves the element buffer, leaving those pointers
  /// valid. Copying would not (the copy's elements live elsewhere), so copying is deleted.
  std::vector<cryo::TriangleMesh> owned;
  /// E14/M5: index in `surfaces` where the OWNED source-body boxes begin; == surfaces.size()
  /// when there are none (so the 3-arg plan and the empty-bodies 5-arg plan both report "no
  /// source-body surfaces" without a second flag). It is what disambiguates `CadSurfaceRef::
  /// bodyIndex`: below this cut the index is a split-COMPONENT index, at or above it an index
  /// into the `sourceBodies` array. Purely descriptive — no renderer reads it.
  std::size_t sourceBodyFirst{0};
  std::optional<std::size_t> ihsSurface; // exact authored slab, independent of solver cells

  CadPlan() = default;
  CadPlan(const CadPlan&) = delete;
  CadPlan& operator=(const CadPlan&) = delete;
  CadPlan(CadPlan&&) = default;
  CadPlan& operator=(CadPlan&&) = default;
};

/// Split imported bodies take precedence when the array is non-empty. Empty bodies are skipped,
/// and a non-empty bodies array never falls back to the merged mesh even when every body is empty
/// (the current viewport contract). Hidden bodies are kept but flagged `ghost`, byte-for-byte
/// matching the web buildCadPlan.
CadPlan buildCadPlan(const cryo::TriangleMesh* mesh, const std::vector<cryo::TriangleMesh>& bodies,
                     const std::vector<int>& hiddenBodies);

/// E13/P2 (D-E13-18): the 12-triangle box (CCW outward) a source body occupies in WORLD space —
/// [min.x + x, +w] × [min.y + y, +d] × [min.z − h, min.z]. The body hangs DOWNWARD from the
/// mating plane, which is the plate's bottom bbox plane (D-E13-2). Absent bounds ⇒ a zero origin
/// (the plate-local and world frames coincide).
cryo::TriangleMesh sourceBodyBoxMesh(
    const cryo::SourceBodySpec& body,
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds);

/// E13/P2: the 3-arg plan PLUS one OWNED, tinted box per source body. `source` is whatever the
/// 3-arg call produced — a design with bodies but no mesh is still CadSource::None, it just has
/// dies to preview. The 3-arg overload forwards here with no bodies, so its pins are untouched.
CadPlan buildCadPlan(const cryo::TriangleMesh* mesh, const std::vector<cryo::TriangleMesh>& bodies,
                     const std::vector<int>& hiddenBodies,
                     const std::vector<cryo::SourceBodySpec>& sourceBodies,
                     const std::optional<std::array<std::array<double, 3>, 2>>& bounds,
                     const std::optional<cryo::IhsBlockSpec>& ihs = std::nullopt);

/// The die tint: the load-map's --hot orange at the CAD surface's own translucency, so a die
/// reads as the same object in the 2-D map and the 3-D preview.
inline constexpr std::array<float, 4> kSourceBodyTint{1.0f, 0.54f, 0.24f, 0.55f};

}  // namespace cryostudio::ui
