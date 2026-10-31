// ============================================================================================
// slice_heightfield.hpp — NATIVE-ONLY 3D relief of the 2D temperature section (no web twin).
//
// The flat colormapped section, extruded: every section cell becomes a lattice sample whose
// HEIGHT is its temperature, and the resulting surface is drawn as flat-shaded quads colored by
// the SAME blue→red ramp (viz::tempColor) the flat section and its legend already use. Void
// cells (NaN) contribute no quad, so channel openings punch real holes through the relief.
//
// MACHINERY: this is the same lane as render3d.cpp — a CPU, host-side, deterministic painter's-
// algorithm raster into a row-major RGBA8 buffer that plate_viewport.cpp uploads through the
// shell's FieldTexture adapter and draws with one ImGui::AddImage. It shares render3d's
// OrbitCamera and its projection (projectScreenPoint), so the relief orbits with exactly the
// camera math the surface-voxel splat and the CAD raster orbit with. No Vulkan, no ImGui, no
// second projection.
//
// The pure mesh math (stride selection, downsampling, height normalization, vertex placement,
// camera framing) is exported separately from the raster and is ctest-pinned by
// tests/slice_heightfield_test.cpp — the tj_chart_model idiom.
//
// TWO RANGES, DELIBERATELY DIFFERENT (recorded divergence):
//   HEIGHT is normalized to the SLICE's own finite min/max, so a nearly-isothermal section still
//          shows its relief instead of collapsing flat.
//   COLOR  is normalized to the WHOLE-RESULT finite range, exactly like the flat section paint
//          (colorizeSliceData) — which is what keeps the on-image legend honest across slices.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "render3d.hpp"                          // OrbitCamera (shared with the voxel/CAD lanes)
#include "ui/platelab/plate_viewport_model.hpp"  // PlateSliceData (ImGui-free)

namespace cryostudio::ui {

/// Downsample budget: at most this many quads along either lattice axis (⇒ ≤ 201 samples, ≤ 200
/// quads, ≤ 80k triangles at the cap). This is a visualization — smoothness beats fidelity, and a
/// 0.25 mm plate section can otherwise carry thousands of cells per side.
inline constexpr int kHeightfieldMaxQuads = 200;

/// Peak-to-trough height of the relief, as a fraction of the mesh's largest in-plane extent (which
/// buildSliceHeightfield always normalizes to 1.0). The camera frames that same extent, so the
/// plateau lands at ~40% of the rendered viewport's framed dimension no matter which axis, grid
/// resolution, or temperature span the section carries — a fixed, recognizable relief.
inline constexpr double kHeightfieldPlateauFrac = 0.4;

/// Every k-th cell: the smallest stride whose sampled lattice fits `maxQuads` quads per axis.
/// ONE stride for both axes so the lattice stays isotropic (square cells) and the flat-shaded
/// normals do not skew on an elongated section. Degenerate inputs return 1.
int heightfieldStride(int cols, int rows, int maxQuads);

/// Downsampled lattice of section temperatures plus the world-space box it is placed in. Vertex
/// (c, r) samples SOURCE cell (c*stride, r*stride) — never clamped, because `cols`/`rows` are the
/// ceil-divided sample counts. Row 0 is the section's axis MIN, placed at -y, so +y/+z point the
/// same way the flat section paints them (row 0 at the bottom).
struct HeightfieldMesh {
  int cols{0};        ///< sampled vertex columns (ceil(sourceCols / stride))
  int rows{0};        ///< sampled vertex rows    (ceil(sourceRows / stride))
  int stride{1};      ///< source cells per lattice step, both axes
  int sourceCols{0};  ///< the section's cell columns (PlateSliceData::cols)
  int sourceRows{0};  ///< the section's cell rows    (PlateSliceData::rows)
  /// Sampled temperatures (K), row-major r*cols + c; NaN where the source cell is void.
  std::vector<float> temps;
  /// The SLICE's finite [min, max] (K) — the height mapping's domain. nullopt when the section is
  /// entirely void (⇒ nothing to draw).
  std::optional<std::array<double, 2>> heightRange;
  double footprintX{0.0};  ///< world extent along the column axis (aspect-preserving, max 1.0)
  double footprintY{0.0};  ///< world extent along the row axis    (aspect-preserving, max 1.0)
  double footprintZ{0.0};  ///< world peak-to-trough height of the temperature plateau
};

/// Sample `slice` onto the lattice and normalize it into the world box. `maxQuads` is the
/// per-axis quad budget (kHeightfieldMaxQuads in the app); `plateauFrac` is the relief height as a
/// fraction of the largest in-plane extent (kHeightfieldPlateauFrac). An empty or all-void section
/// yields a mesh with no finite samples (heightRange == nullopt) that renders as a cleared image.
HeightfieldMesh buildSliceHeightfield(const PlateSliceData& slice, int maxQuads,
                                      double plateauFrac);

/// World position of lattice vertex (c, r). The box is centered on the origin in all three axes,
/// so the camera always frames {0,0,0}. z is NaN when the sample is void — callers drop any quad
/// with a non-finite corner, which is what leaves channel openings as real holes.
std::array<double, 3> heightfieldVertex(const HeightfieldMesh& mesh, int c, int r);

/// Quads actually emitted (all four corners finite). Zero for an all-void or 1-sample-wide mesh.
std::size_t heightfieldQuadCount(const HeightfieldMesh& mesh);

/// The orbit camera the relief is drawn through: render3d's shared camera, framing the mesh's
/// origin-centered box. Exposed so any later pick/hover uses the SAME camera the raster used.
cryostudio::OrbitCamera heightfieldCamera(const HeightfieldMesh& mesh, int w, int h,
                                          double azimuthDeg, double elevationDeg);

/// Render the relief into a w*h row-major RGBA8 image over render3d's dark background.
/// `colorRange` is the WHOLE-RESULT finite temperature range (the legend's range); nullopt or a
/// degenerate span falls back to the neutral ramp start. Deterministic, host-side, no Vulkan.
std::vector<std::array<std::uint8_t, 4>> renderSliceHeightfield(
    const HeightfieldMesh& mesh, const std::optional<std::array<double, 2>>& colorRange, int w,
    int h, double azimuthDeg, double elevationDeg,
    const cryostudio::OrbitCamera* camera = nullptr);

}  // namespace cryostudio::ui
