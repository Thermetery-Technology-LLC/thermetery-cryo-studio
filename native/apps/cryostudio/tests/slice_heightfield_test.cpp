// ============================================================================================
// slice_heightfield_test.cpp — ctest for the section-heightfield pure model (stride selection,
// downsampling, height/color normalization, vertex placement, void exclusion, camera framing)
// plus a raster smoke gate that the shared render3d projection actually paints the relief.
// ============================================================================================
#include "ui/platelab/slice_heightfield.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <optional>
#include <vector>

#include "cryo/types.hpp"
#include "ui/platelab/plate_viewport_model.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

bool approx(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }

/// A cols×rows section carrying a linear temperature ramp along the ROW axis, so every derived
/// quantity (range, normalized height, per-row ordering) is hand-checkable. Cells listed in
/// `voids` come back NaN, mirroring a channel opening.
cryostudio::ui::PlateSliceData makeSlice(int cols, int rows, double lo, double hi,
                                         const std::vector<int>& voids = {}) {
  cryostudio::ui::PlateSliceData slice;
  slice.cols = cols;
  slice.rows = rows;
  slice.values.assign(static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows),
                      std::nanf(""));
  double flo = std::numeric_limits<double>::infinity();
  double fhi = -std::numeric_limits<double>::infinity();
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      const std::size_t idx =
          static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) + static_cast<std::size_t>(c);
      bool isVoid = false;
      for (const int v : voids)
        if (static_cast<std::size_t>(v) == idx) isVoid = true;
      if (isVoid) continue;
      const double frac = rows > 1 ? static_cast<double>(r) / static_cast<double>(rows - 1) : 0.0;
      const double t = lo + (hi - lo) * frac;
      slice.values[idx] = static_cast<float>(t);
      flo = std::min(flo, t);
      fhi = std::max(fhi, t);
    }
  }
  if (fhi >= flo) slice.range = std::array<double, 2>{flo, fhi};
  return slice;
}

}  // namespace

int main() {
  using cryostudio::ui::buildSliceHeightfield;
  using cryostudio::ui::heightfieldCamera;
  using cryostudio::ui::heightfieldQuadCount;
  using cryostudio::ui::heightfieldStride;
  using cryostudio::ui::heightfieldVertex;
  using cryostudio::ui::HeightfieldMesh;
  using cryostudio::ui::kHeightfieldMaxQuads;
  using cryostudio::ui::kHeightfieldPlateauFrac;
  using cryostudio::ui::renderSliceHeightfield;

  // ---- stride selection: every k-th cell, capped at the per-axis quad budget ----------------
  {
    check(heightfieldStride(10, 10, 200) == 1, "stride: a small section is sampled 1:1");
    check(heightfieldStride(201, 201, 200) == 1, "stride: exactly 201 samples still fits 200 quads");
    check(heightfieldStride(202, 202, 200) == 2, "stride: one cell over the budget steps to 2");
    check(heightfieldStride(1000, 10, 200) == 5, "stride: driven by the LARGER axis (isotropic)");
    check(heightfieldStride(10, 1000, 200) == 5, "stride: row-dominant section picks the same k");
    check(heightfieldStride(0, 0, 200) == 1, "stride: degenerate input is safe");
    check(heightfieldStride(-4, -4, 200) == 1, "stride: negative dims are safe");
    // A zero/negative budget must not divide by zero — it floors at one quad per axis.
    check(heightfieldStride(100, 100, 0) == 50, "stride: a zero budget floors at a single quad");
    // The budget is a real cap: the sampled lattice never exceeds maxQuads+1 vertices per axis.
    for (const int n : {1, 2, 199, 200, 201, 202, 399, 400, 401, 999, 1000, 4096}) {
      const int s = heightfieldStride(n, n, kHeightfieldMaxQuads);
      const int samples = (n + s - 1) / s;
      check(samples <= kHeightfieldMaxQuads + 1, "stride: sampled lattice honours the quad cap");
      check(s >= 1, "stride: always positive");
    }
  }

  // ---- downsampling picks every k-th SOURCE cell --------------------------------------------
  {
    const cryostudio::ui::PlateSliceData slice = makeSlice(1000, 1000, 300.0, 400.0);
    const HeightfieldMesh mesh = buildSliceHeightfield(slice, kHeightfieldMaxQuads,
                                                       kHeightfieldPlateauFrac);
    check(mesh.stride == 5, "mesh: 1000-cell section downsamples with stride 5");
    check(mesh.cols == 200 && mesh.rows == 200, "mesh: sampled lattice is 200x200");
    check(mesh.sourceCols == 1000 && mesh.sourceRows == 1000, "mesh: source dims are retained");
    check(mesh.temps.size() == 200u * 200u, "mesh: one sample per lattice vertex");
    // Sample (c, r) must be SOURCE cell (5c, 5r) verbatim — not an average, not an offset.
    const double frac = 5.0 / 999.0;
    check(approx(static_cast<double>(mesh.temps[static_cast<std::size_t>(200)]),
                 300.0 + 100.0 * frac, 1e-3),
          "mesh: vertex (0,1) carries source cell (0,5)");
  }

  // ---- height normalizes to the SLICE range; color range is NOT baked into the mesh ---------
  {
    const cryostudio::ui::PlateSliceData slice = makeSlice(4, 4, 300.0, 360.0);
    const HeightfieldMesh mesh = buildSliceHeightfield(slice, kHeightfieldMaxQuads,
                                                       kHeightfieldPlateauFrac);
    check(mesh.stride == 1 && mesh.cols == 4 && mesh.rows == 4, "height: 4x4 stays 1:1");
    check(mesh.heightRange.has_value(), "height: a finite section has a height range");
    check(approx((*mesh.heightRange)[0], 300.0, 1e-3) && approx((*mesh.heightRange)[1], 360.0, 1e-3),
          "height: the range is the slice's own finite min/max");
    // Coldest row sits at the bottom of the plateau, hottest at the top, both centered on z=0.
    const std::array<double, 3> cold = heightfieldVertex(mesh, 0, 0);
    const std::array<double, 3> hot = heightfieldVertex(mesh, 0, 3);
    check(approx(cold[2], -0.5 * mesh.footprintZ, 1e-9), "height: slice min maps to the trough");
    check(approx(hot[2], 0.5 * mesh.footprintZ, 1e-9), "height: slice max maps to the peak");
    check(approx(hot[2] - cold[2], mesh.footprintZ, 1e-9),
          "height: peak-to-trough is exactly the plateau");
    check(approx(mesh.footprintZ, kHeightfieldPlateauFrac, 1e-12),
          "height: a square section's plateau is the fraction of the unit in-plane extent");
    // Monotone in temperature (the relief must not invert).
    check(heightfieldVertex(mesh, 0, 1)[2] < heightfieldVertex(mesh, 0, 2)[2],
          "height: hotter rows sit higher");
  }

  // ---- aspect preservation + origin centering (what keeps the camera framing constant) ------
  {
    const HeightfieldMesh wide =
        buildSliceHeightfield(makeSlice(40, 10, 300.0, 310.0), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    check(approx(wide.footprintX, 1.0) && approx(wide.footprintY, 0.25),
          "footprint: a 4:1 section keeps its aspect with the long side normalized to 1");
    check(approx(wide.footprintZ, kHeightfieldPlateauFrac),
          "footprint: the plateau tracks the LARGEST in-plane extent, so a thin section is not flattened");
    // Symmetric about the origin on both in-plane axes.
    const std::array<double, 3> first = heightfieldVertex(wide, 0, 0);
    const std::array<double, 3> last = heightfieldVertex(wide, wide.cols - 1, wide.rows - 1);
    check(approx(first[0], -last[0], 1e-12) && approx(first[1], -last[1], 1e-12),
          "footprint: the box is centered on the origin so the camera always targets {0,0,0}");
    // Row 0 (the section's axis MIN) is at -y, matching the flat paint's "row 0 at the bottom".
    check(heightfieldVertex(wide, 0, 0)[1] < heightfieldVertex(wide, 0, wide.rows - 1)[1],
          "footprint: row 0 (axis min) is placed at -y like the flat section's bottom row");
  }

  // ---- void cells are simply ABSENT ---------------------------------------------------------
  {
    // A 3x3 lattice is 4 quads; punching the CENTER cell void removes all four of them.
    const HeightfieldMesh holed =
        buildSliceHeightfield(makeSlice(3, 3, 300.0, 330.0, {4}), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    check(heightfieldQuadCount(holed) == 0,
          "voids: the center sample voids every quad that touches it");
    const HeightfieldMesh solidMesh =
        buildSliceHeightfield(makeSlice(3, 3, 300.0, 330.0), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    check(heightfieldQuadCount(solidMesh) == 4, "voids: the same lattice with no void emits 4 quads");
    // A corner void only removes the one quad it belongs to.
    const HeightfieldMesh corner =
        buildSliceHeightfield(makeSlice(3, 3, 300.0, 330.0, {0}), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    check(heightfieldQuadCount(corner) == 3, "voids: a corner void removes exactly one quad");
    // Void vertices carry a non-finite height so callers cannot place them by accident.
    check(!std::isfinite(heightfieldVertex(corner, 0, 0)[2]),
          "voids: a void sample's height is non-finite");
  }

  // ---- degenerate sections stay safe --------------------------------------------------------
  {
    const HeightfieldMesh empty =
        buildSliceHeightfield(makeSlice(0, 0, 300.0, 300.0), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    check(empty.cols == 0 && empty.rows == 0 && !empty.heightRange.has_value(),
          "degenerate: an empty section yields an empty mesh");
    check(heightfieldQuadCount(empty) == 0, "degenerate: an empty mesh emits no quads");

    // All-void: sampled, but no finite range and therefore nothing to draw.
    cryostudio::ui::PlateSliceData allVoid;
    allVoid.cols = 4;
    allVoid.rows = 4;
    allVoid.values.assign(16, std::nanf(""));
    const HeightfieldMesh voidMesh =
        buildSliceHeightfield(allVoid, kHeightfieldMaxQuads, kHeightfieldPlateauFrac);
    check(!voidMesh.heightRange.has_value(), "degenerate: an all-void section has no height range");
    check(heightfieldQuadCount(voidMesh) == 0, "degenerate: an all-void section emits no quads");

    // Isothermal: a real range of zero span must flatten, not divide by zero.
    const HeightfieldMesh flat =
        buildSliceHeightfield(makeSlice(4, 4, 310.0, 310.0), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    check(flat.heightRange.has_value(), "degenerate: an isothermal section still has a range");
    for (int r = 0; r < flat.rows; ++r)
      check(approx(heightfieldVertex(flat, 0, r)[2], 0.0, 1e-12),
            "degenerate: an isothermal section goes flat at mid-plateau (no divide by zero)");
  }

  // ---- camera framing: identical for every section shape ------------------------------------
  {
    const HeightfieldMesh square =
        buildSliceHeightfield(makeSlice(64, 64, 300.0, 340.0), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    const HeightfieldMesh thin =
        buildSliceHeightfield(makeSlice(64, 4, 300.0, 340.0), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    const cryostudio::OrbitCamera a = heightfieldCamera(square, 640, 480, 35.0, 33.0);
    const cryostudio::OrbitCamera b = heightfieldCamera(thin, 640, 480, 35.0, 33.0);
    check(approx(a.eye[0], b.eye[0]) && approx(a.eye[1], b.eye[1]) && approx(a.eye[2], b.eye[2]),
          "camera: the normalized box makes framing independent of the section's shape");
    // The orbit angles reach the camera (a drag must actually move the eye).
    const cryostudio::OrbitCamera turned = heightfieldCamera(square, 640, 480, 125.0, 33.0);
    check(!approx(a.eye[0], turned.eye[0]) || !approx(a.eye[1], turned.eye[1]),
          "camera: azimuth moves the eye");
  }

  // ---- raster smoke: the relief actually paints, and the colormap range drives the colors ---
  {
    const HeightfieldMesh mesh =
        buildSliceHeightfield(makeSlice(48, 48, 300.0, 360.0), kHeightfieldMaxQuads,
                              kHeightfieldPlateauFrac);
    const std::optional<std::array<double, 2>> colorRange = std::array<double, 2>{300.0, 360.0};
    const auto img = renderSliceHeightfield(mesh, colorRange, 160, 120, 35.0, 33.0);
    check(img.size() == 160u * 120u, "raster: the image is w*h RGBA8");
    std::size_t painted = 0;
    for (const auto& px : img)
      if (!(px[0] == 28 && px[1] == 28 && px[2] == 34)) ++painted;
    check(painted > 1000, "raster: the relief covers a real part of the frame");

    // Deterministic: the same inputs paint the same bytes (the painter's sort is stable).
    const auto again = renderSliceHeightfield(mesh, colorRange, 160, 120, 35.0, 33.0);
    check(img == again, "raster: deterministic for identical inputs");

    // Orbiting changes the image (the drag is not a no-op).
    const auto rotated = renderSliceHeightfield(mesh, colorRange, 160, 120, 125.0, 33.0);
    check(img != rotated, "raster: a different azimuth paints a different image");

    // Both ramp ends are present: a section spanning the full color range must show cool AND hot
    // pixels, which is what keeps the on-image legend honest.
    bool sawCool = false;
    bool sawHot = false;
    for (const auto& px : img) {
      if (px[0] == 28 && px[1] == 28 && px[2] == 34) continue;
      if (px[2] > px[0]) sawCool = true;  // blue-dominant
      if (px[0] > px[2]) sawHot = true;   // red-dominant
    }
    check(sawCool && sawHot, "raster: the blue→red ramp spans the relief");

    // An all-void mesh renders as the cleared background, never as garbage.
    cryostudio::ui::PlateSliceData allVoid;
    allVoid.cols = 8;
    allVoid.rows = 8;
    allVoid.values.assign(64, std::nanf(""));
    const auto blank = renderSliceHeightfield(
        buildSliceHeightfield(allVoid, kHeightfieldMaxQuads, kHeightfieldPlateauFrac), colorRange,
        32, 32, 35.0, 33.0);
    bool cleared = true;
    for (const auto& px : blank)
      if (!(px[0] == 28 && px[1] == 28 && px[2] == 34 && px[3] == 255)) cleared = false;
    check(cleared, "raster: an all-void section clears to the shared 3D background");

    // A zero-size image is not a crash.
    check(renderSliceHeightfield(mesh, colorRange, 0, 0, 35.0, 33.0).empty(),
          "raster: a zero-size target returns an empty image");

    // A missing color range still paints (falls back rather than dropping the surface).
    const auto noRange = renderSliceHeightfield(mesh, std::nullopt, 64, 64, 35.0, 33.0);
    std::size_t noRangePainted = 0;
    for (const auto& px : noRange)
      if (!(px[0] == 28 && px[1] == 28 && px[2] == 34)) ++noRangePainted;
    check(noRangePainted > 0, "raster: a nullopt color range still draws the relief");
  }

  if (failures != 0) {
    std::fprintf(stderr, "%d failure(s)\n", failures);
    return 1;
  }
  std::printf("slice_heightfield_test: ok\n");
  return 0;
}
