// ============================================================================================
// streamlines.hpp — heat-flux streamlines over a temperature section (pure, tested, deterministic).
//
// Native twin of src/ui/platelab/streamlines.ts. Given an extracted PlateSliceData plus the voxel
// spacing dx (m) and the material conductivity k (W/(m·K)), builds the in-plane conductive flux
// field q = -k·∇T (central differences; one-sided at solid boundaries; void cells masked) and
// integrates streamlines with fixed-step RK2 from a FIXED, deterministic uniform seed lattice.
// Lines are returned in slice CELL coordinates (col, row) plus the flux-magnitude range so the
// renderer can map line intensity. The arithmetic is expression-for-expression identical to the web
// module so the two engines can be byte-gated later; k and dx are passed in at the call boundary
// (no solver constants live here). Deterministic — no chrono/rand.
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

/// RK2 step length, in cell units.
constexpr double kStreamStep = 0.5;
/// A streamline seeds/continues only where |q| exceeds this fraction of the field's peak |q|.
constexpr double kStreamMinMagFrac = 1e-6;

/// Deterministic seed spacing: ~eight seeds across the smaller slice dimension, min 2 cells.
int streamlineSeedSpacing(int cols, int rows);

/// Build q = -k·∇T and integrate the streamline set over the extracted section.
StreamlineField computeStreamlines(const PlateSliceData& slice, double dx, double k);

}  // namespace cryostudio::ui
