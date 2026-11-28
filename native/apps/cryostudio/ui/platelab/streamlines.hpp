// ============================================================================================
// streamlines.hpp — heat-flux streamlines over a temperature section (pure, tested, deterministic).
//
// Native twin of src/ui/platelab/streamlines.ts. Given an extracted PlateSliceData plus the voxel
// spacing dx (m) and the material conductivity k (W/(m·K)), builds the in-plane conductive flux
// field q = -k·∇T (central differences; one-sided at solid boundaries; void cells masked) and
// integrates streamlines with fixed-step RK2 from a FIXED, deterministic uniform seed lattice.
// Lines are returned in slice CELL coordinates (col, row) plus the flux-magnitude range so the
// renderer can map line intensity.
//
// Role of k (review math MINOR-2 — decision: keep + document honestly): k is GEOMETRICALLY INERT.
// Streamline direction is q/|q| = -∇T/|∇T| (k > 0 cancels) and every seed/termination threshold is
// relative to the field's own peak, so the line picture is identical for any k. k linearly scales
// only the reported magnitudes (seedMag, magRange), which are kept in true W/m² so a future
// magnitude readout/legend can surface them; the current renderers consume only the normalized
// intensity (seedMag − lo)/(hi − lo), in which k cancels again. Do not expect changing k to change
// the picture.
//
// The arithmetic began as an expression-for-expression copy of the web module and is gated by the
// native-owned reference native/tests/fixtures/sliceStreamlines.json (ctest
// cryostudio::slice_streamlines_parity; copied from the web file on 2026-11-24, and a deliberate
// change to this mathematics re-baselines it); k and dx are passed in at the call boundary
// (no solver constants live here). Deterministic — no time/randomness primitives.
// ============================================================================================
#pragma once

#include <array>
#include <optional>
#include <vector>

#include "ui/platelab/plate_viewport_model.hpp"  // PlateSliceData

namespace cryostudio::ui {

struct Streamline {
  /// Polyline vertices in slice cell coordinates (col, row); cell centers at integer coords.
  std::vector<std::array<double, 2>> points;
  /// |q| at the seed cell, W/m² — for optional line-intensity mapping against magRange.
  double seedMag{0.0};
};

struct StreamlineField {
  std::vector<Streamline> lines;
  /// [min, max] of |q| over the finite field, W/m². nullopt when the section carries no flux.
  std::optional<std::array<double, 2>> magRange;
  /// Seed lattice spacing actually used (cells) — surfaced for coverage tests.
  int seedSpacing{0};
};

/// A direction cue placed on a streamline (D-V4-3). PRESENTATION ONLY — derived purely from an
/// already-generated polyline's vertices; nothing here feeds the flux field or the parity fixture.
/// Twin of web StreamArrow. Positions are in the same slice CELL coordinates the polyline uses.
struct StreamArrow {
  /// Anchor point on the polyline, slice cell coordinates (col, row).
  std::array<double, 2> pos;
  /// Unit tangent along INCREASING arc length (heat-flux direction q = -k·∇T), cell space.
  std::array<double, 2> dir;
};

/// RK2 step length, in cell units.
constexpr double kStreamStep = 0.5;
/// A streamline seeds/continues only where |q| exceeds this fraction of the field's peak |q|.
/// NOTE this is RELATIVE to the field's own peak, so on its own it only excludes exactly-zero
/// gradients — the absolute noise floor below is what keeps quantization noise off the screen.
constexpr double kStreamMinMagFrac = 1e-6;
/// Absolute noise floor (review math MINOR-1): a section whose finite temperature spread
/// (max − min over finite cells, K) is below this renders NO streamlines. T is stored f32 and
/// central differencing amplifies storage quantization; on a near-isothermal section the peak |q|
/// is itself quantization noise, so the relative floor lets all of it through (measured: a 64×64
/// section isothermal to ~61 µK produced 60 streamlines). 1 mK is ≈ 33× the f32 ULP at 300 K
/// (≈ 3.05e-5 K; proportionally smaller cryogenic), unreachable by a few-ULP noise pattern, yet
/// below any real thermal-measurement resolution — flatter than this is thermally uniform and
/// honestly renders nothing. magRange stays populated (flux is measured, drawing suppressed).
/// Twin of web STREAM_MIN_SPREAD_K.
constexpr double kStreamMinSpreadK = 1e-3;

/// Arrowhead placement/geometry constants (D-V4-3). PRESENTATION ONLY — mirrored BYTE-FOR-BYTE with
/// the web twin (STREAM_ARROW_SPACING / STREAM_ARROW_SIZE). Both are in slice CELL units, so each
/// renderer multiplies by its own view scale (px per cell): the cue scales WITH the picture and
/// stays legible at any zoom.
/// Arc-length gap between successive arrowheads on one streamline (cells).
constexpr double kStreamArrowSpacing = 6.0;
/// Arrowhead glyph length along the tangent, centered on its anchor (cells); base half-width = size/2.
constexpr double kStreamArrowSize = 1.6;

/// Deterministic seed spacing: ~eight seeds across the smaller slice dimension, min 2 cells.
int streamlineSeedSpacing(int cols, int rows);

/// Build q = -k·∇T and integrate the streamline set over the extracted section.
StreamlineField computeStreamlines(const PlateSliceData& slice, double dx, double k);

/// Deterministic arrowheads along one streamline polyline (D-V4-3), spaced by ARC LENGTH: count =
/// floor(L / spacing) glyphs exactly `spacing` apart, centered on the line; a line shorter than one
/// interval gets EXACTLY ONE at its arc-length midpoint. Degenerate inputs (< 2 vertices, or a
/// zero-length polyline of coincident points) yield NONE and never produce NaN geometry. Pure;
/// expression-for-expression twin of web streamlineArrowheads.
std::vector<StreamArrow> streamlineArrowheads(const std::vector<std::array<double, 2>>& points,
                                              double spacing);

}  // namespace cryostudio::ui
