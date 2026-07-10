// ============================================================================================
// cryo/app/ph_scale.hpp — 1:1 port of src/ui/results/phScale.ts (N5.3).
//
// Pure scaling/axis math for the P-h diagram (results module). Inputs are strict SI (J/kg,
// Pa); outputs are SVG pixel coordinates or tick values. Free of any rendering dependency so
// it can be unit-tested directly — this file frames the native P-h diagram identically to the
// web (it IS the parity).
//
// Every function must be total: garbage in (NaN, Infinity, empty, degenerate domains) yields a
// safe finite result — the diagram must never emit NaN paths.
//
// TS `number[]` -> std::vector<double> per types.hpp mirroring conventions. The dome-shaped
// structural parameters (P/Tbubble/Tdew/hLiq/hVap) mirror cryo::SaturationDome (cryo/props.hpp)
// field-for-field but are taken as freestanding vectors here (matching the TS's anonymous
// `{ P, Tbubble, Tdew, hLiq, hVap }` object types) so this header does not need to include
// props.hpp for anything but documentation purposes.
// ============================================================================================
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace cryo::app {

// phScale.ts:10-17
struct PhDomain {
  /// Specific enthalpy range, J/kg.
  double hMin{0};
  double hMax{0};
  /// Pressure range, Pa (always > 0; y axis is log10).
  double pMin{0};
  double pMax{0};
};

// phScale.ts:19-24
struct PlotMargin {
  double left{0};
  double right{0};
  double top{0};
  double bottom{0};
};

// phScale.ts:26-34
struct PhScale {
  PhDomain domain;
  /// Plot rectangle in pixels: x0/y0 = left/top, x1/y1 = right/bottom.
  struct Plot {
    double x0{0};
    double x1{0};
    double y0{0};
    double y1{0};
  } plot;
  /// Enthalpy (J/kg) -> pixel x.
  std::function<double(double)> x;
  /// Pressure (Pa) -> pixel y (log10 axis, higher P is higher on screen).
  std::function<double(double)> y;
};

/// Used when no finite data exists at all (e.g. dome missing AND cycle empty). phScale.ts:37-42
inline constexpr PhDomain FALLBACK_DOMAIN{
    /*hMin=*/0,
    /*hMax=*/5e5,   // 0..500 kJ/kg
    /*pMin=*/0.5e5, // 0.5 bar
    /*pMax=*/50e5,  // 50 bar
};

/// Compute an autoscaled domain from any mix of dome/cycle/extra samples. Non-finite values
/// and non-positive pressures are ignored. Degenerate spans (single point, all-equal) are
/// expanded so the scale never divides by zero. phScale.ts:51-94
PhDomain computePhDomain(const std::vector<double>& hValues, const std::vector<double>& pValues);

/// Repair a domain so makePhScale can never produce NaN. phScale.ts:97-108
PhDomain sanitizePhDomain(const PhDomain& domain);

/// Build pixel mapping for a linear-h / log10-P plot area. phScale.ts:111-132
PhScale makePhScale(const PhDomain& rawDomain, double width, double height,
                     const PlotMargin& margin);

/// Pressure tick values in BAR for a log axis, 1-2-5 per decade (yields 0.5, 1, 2, 5, 10, 20,
/// 50 ... within range). Falls back to a finer integer-mantissa grid for narrow ranges, then to
/// the raw endpoints, so at least two ticks are returned for any valid range. phScale.ts:140-163
std::vector<double> pressureTicksBar(double pMinPa, double pMaxPa);

/// "Nice" enthalpy tick values in J/kg for a linear axis; aims for approximately `target`
/// ticks. Returns {} for degenerate input. phScale.ts:169-187
std::vector<double> enthalpyTicks(double hMin, double hMax, double target = 6);

/// Build an SVG path string from pixel points, silently dropping any non-finite point. Returns
/// '' when fewer than 2 valid points remain — callers can render nothing instead of a NaN path.
/// phScale.ts:194-201
std::string svgPath(const std::vector<std::pair<double, double>>& points, bool close = false);

/// Pressure floor for plotting a saturation dome. CoolProp domes extend down to the fluid's EOS
/// limit (nano-bar for propane), which would stretch a log axis into a wall of "0" ticks.
/// Anchor the floor a fixed factor below the lowest pressure that matters to the reader (cycle
/// points + cascade band), with an absolute floor for safety when no cycle exists.
/// phScale.ts:210-218
double domePressureFloor(const std::vector<double>& relevantPs, double factor = 6,
                          double absFloorPa = 2000);

/// Dome-shaped bundle of parallel arrays (P/Tbubble/Tdew/hLiq/hVap), matching the anonymous
/// object type phScale.ts uses for filterDomeToFloor/domeOutlinePoints. Field-for-field mirror
/// of cryo::SaturationDome minus fluid/Tcrit/Pcrit (those two functions never touch them).
struct PhDomeArrays {
  std::vector<double> P;
  std::vector<double> Tbubble;
  std::vector<double> Tdew;
  std::vector<double> hLiq;
  std::vector<double> hVap;
};

/// Dome arrays restricted to samples with P >= floorPa (order preserved). phScale.ts:220-235
PhDomeArrays filterDomeToFloor(const PhDomeArrays& dome, double floorPa);

/// Saturation dome outline as (h, P) pairs: bubble line from low P up to the critical region,
/// then dew line back down — the two branches join at the top. phScale.ts:237-251
std::vector<std::pair<double, double>> domeOutlinePoints(const std::vector<double>& P,
                                                           const std::vector<double>& hLiq,
                                                           const std::vector<double>& hVap);

}  // namespace cryo::app
