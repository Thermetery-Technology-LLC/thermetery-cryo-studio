// ============================================================================================
// level.hpp — E4/P3 M2 level-from-charge inverse: pure profile arithmetic + the pinned level
// equation. 1:1 transliteration of src/engine/plate/flooded/level.ts (PLAN E4/P3,
// user-approved deviation: bbox-minus-solid vessel approximation). Private header (faces.hpp
// idiom): flooded.cpp and the plate tests reach it through the src/ include path.
//
// The "vessel" holding the pool is the voxel-grid bounding box minus the solid cells: per
// z-layer k over the SOLID z-extent [kminSolid, kmaxSolid], the free volume is
// V_k = (nx·ny − solidCount_k)·dx³. The commanded charge fills that profile from the bottom
// with a two-phase mixture (density ρ_mix from the Zivi void fraction at a pinned
// characteristic quality) and tops the rest with saturated vapor (ρ_g). The level equation
//
//   f(L) = V_below(L)·ρ_mix − (commandedKg − externalInventoryKg
//                              − (V_total − V_below(L))·ρ_g) = 0
//
// is MONOTONE increasing in L (ρ_mix > ρ_g), so it is solved by bisection on [0, 1] to
// |ΔL| < 1e-6 (the inner bisection is cheap; the OUTER quasi-static loop in flooded.cpp has
// its own, looser tolerance).
//
// PURE module: no solver calls, no property lookups — everything arrives as plain doubles.
// Strict SI (m, m³, kg, kg/m³, W, J/kg).
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

namespace cryo::plate {

/// Structural subset of VoxelGrid the profile build needs (tests hand-build it).
struct FreeVolumeGrid {
  int64_t nx{0};
  int64_t ny{0};
  /// Voxel edge length, m.
  double dx{0};
  /// 1 = solid, 0 = void. Length ≥ nx·ny·(kmaxSolid+1), x-fastest.
  const std::vector<uint8_t>* solid{nullptr};
};

/// Per-layer free volume over the solid z-extent (index 0 ↔ layer kminSolid).
struct FreeVolumeProfile {
  /// Lowest solid k-layer index (inclusive) — caller-computed, as in flooded.cpp.
  int64_t kminSolid{0};
  /// Highest solid k-layer index (inclusive).
  int64_t kmaxSolid{0};
  /// Voxel edge length, m.
  double dx{0};
  /// V_k = (nx·ny − solidCount_k)·dx³ per layer, m³; index 0 ↔ layer kminSolid.
  std::vector<double> layerFreeVolume;
  /// Σ layerFreeVolume over the solid z-extent, m³.
  double totalFreeVolume{0};
};

/// Build the bbox-minus-solid free-volume profile over the solid z-extent.
/// kminSolid/kmaxSolid come from the caller (flooded.cpp already scans them).
FreeVolumeProfile buildFreeVolumeProfile(const FreeVolumeGrid& grid, int64_t kminSolid,
                                         int64_t kmaxSolid);

/// Zivi (1964) void fraction:
///   α = [1 + ((1−x)/x)·(ρg/ρf)^(2/3)]⁻¹
///
/// Slip-ratio S = (ρf/ρg)^(1/3) minimizing kinetic-energy flux. Returns 0 at x = 0 (all
/// liquid) and 1 at x = 1 (all vapor).
///
/// LOCAL copy of the cycle correlation (cryo::cycle::ziviVoidFraction — same body, same
/// argument order): the plate module must not depend on engine/cycle for this closure, so
/// the correlation is duplicated here by design and pinned by tests on both sides (mirrors
/// the web level.ts local-copy rule).
double ziviVoidFraction(double x, double rhoG, double rhoF);

/// PINNED characteristic-quality constants (PLAN E4/P3): x_char = clamp(0.5·Q/(ṁ·h_fg), 0, 0.3).
inline constexpr double X_CHAR_FACTOR = 0.5;
inline constexpr double X_CHAR_MAX = 0.3;

/// Characteristic quality of the below-level mixture column,
/// x_char = clamp(X_CHAR_FACTOR·Q_liq/(ṁ·h_fg), 0, X_CHAR_MAX).
///
/// The 0.5 factor reads x_char as the MID-COLUMN quality of a pool that takes the liquid
/// feed from ~0 at the bottom to the exit quality at the surface. Non-finite ratios degrade
/// deterministically: 0/0 → 0 (no duty ⇒ all liquid), Q > 0 with ṁ·h_fg = 0 → the
/// X_CHAR_MAX clamp.
double characteristicQuality(double qLiq, double mdotTotal, double hfg);

/// Mixture density of the swelled column: ρ_mix = (1−α)·ρf + α·ρg.
double mixtureDensity(double alpha, double rhoF, double rhoG);

/// Free volume below a level L (fraction of the solid z-extent): full layers below the
/// level plane plus the partial top layer prorated LINEARLY within its own free volume.
/// L is clamped into [0, 1].
double freeVolumeBelow(const FreeVolumeProfile& profile, double levelFraction);

/// Bisection exit tolerance on the level fraction (inner loop; pinned).
inline constexpr double LEVEL_BISECT_TOL = 1e-6;

/// Which pinned edge case (if any) the level solve hit (TS 'insufficient'|'overcharged'|null).
enum class LevelEdge : uint8_t { None, Insufficient, Overcharged };

struct LevelSolveResult {
  /// Solved level as a fraction of the solid z-extent, 0..1.
  double levelFraction{0};
  /// Mixture inventory below the level, V_below·ρ_mix, kg.
  double liquidMassKg{0};
  /// Vapor inventory above the level, (V_total − V_below)·ρ_g, kg.
  double vaporMassKg{0};
  /// Edge case hit: Insufficient ⇒ the evaporator target charge cannot even cover the vapor
  /// fill (level pinned to 0 — the reported vaporMassKg is the GEOMETRIC vapor fill
  /// V_total·ρ_g, which exceeds the available charge); Overcharged ⇒ even L = 1 cannot hold
  /// the target (level pinned to 1). The caller maps these to the pinned SimWarnings and
  /// CONTINUES the solve.
  LevelEdge edge{LevelEdge::None};
};

struct LevelSolveArgs {
  const FreeVolumeProfile* profile{nullptr};
  /// Below-level mixture density, kg/m³ (must exceed rhoG — table sanity).
  double rhoMix{0};
  /// Saturated-vapor density at the pool pressure, kg/m³.
  double rhoG{0};
  /// Commanded total system charge, kg.
  double commandedKg{0};
  /// Charge held outside the evaporator, kg.
  double externalInventoryKg{0};
};

/// Solve the level equation f(L) = 0 (module header) by bisection on [0, 1].
///
/// Pinned edge cases (checked BEFORE bisecting):
///  - insufficient: commandedKg − externalInventoryKg − V_total·ρ_g ≤ 0 ⇔ f(0) ≥ 0 ⇒ level 0.
///  - overcharged: V_total·ρ_mix < target ⇔ f(1) < 0 ⇒ level 1.
/// Otherwise f brackets zero on [0, 1] and the monotone bisection converges to
/// |ΔL| < LEVEL_BISECT_TOL (interval midpoint reported).
LevelSolveResult solveLevelFromCharge(const LevelSolveArgs& args);

}  // namespace cryo::plate
