// ============================================================================================
// cryo/app/tubes/gauges.hpp — 1:1 mirror of src/ui/workshop/tubes/gauges.ts (63 lines).
// N8.0 [F] contract + IMPLEMENTATION (header-only; the table is contract-grade data that
// sanitizeWorkshop (W1) needs on day one — function-local static per the partPorts precedent).
//
// Soft-copper ACR gauge table. PROVENANCE (web header): hand-authored typical ASTM B280
// annealed-coil values (Mueller Streamline / Cerro catalogs, retrieved 2026); OD exact
// (nominal ACR size = OD); minBendRadius = 3.5·od. Derived values below are written as the
// same expressions the web evaluates (odIn·0.0254 etc.) so the doubles agree bit-for-bit.
//
// Labels use U+2033 DOUBLE PRIME (″): "3/8″ ACR" — the glyph the font atlas gains in N8.0.
// ============================================================================================
#pragma once

#include <string>
#include <vector>

namespace cryo::app::tubes {

struct TubeGauge {
  std::string id;      ///< nominal ACR size string, e.g. "3/8" (stored in TubeRoute.gaugeId)
  std::string label;   ///< display label, e.g. "3/8″ ACR"
  double od{0};        ///< outside diameter, m
  double wall{0};      ///< wall thickness, m
  double minBendRadius{0};  ///< minimum centerline bend radius, m (= 3.5·od)
};

/// m per inch (web: const IN = 0.0254).
inline constexpr double kInch = 0.0254;

/// Default gauge for newly seeded routes.
inline constexpr const char* kDefaultGaugeId = "3/8";

/// Soft-copper ACR gauges, ascending OD — id/odIn/wallIn verbatim from gauges.ts:43-50:
/// ("1/4", 1/4, 0.030) ("3/8", 3/8, 0.032) ("1/2", 1/2, 0.032)
/// ("5/8", 5/8, 0.035) ("3/4", 3/4, 0.035) ("7/8", 7/8, 0.045)
inline const std::vector<TubeGauge>& tubeGauges() {
  static const std::vector<TubeGauge> kGauges = [] {
    auto gauge = [](const char* id, double odIn, double wallIn) {
      const double od = odIn * kInch;
      return TubeGauge{id, std::string(id) + "″ ACR", od, wallIn * kInch, 3.5 * od};
    };
    return std::vector<TubeGauge>{
        gauge("1/4", 1.0 / 4.0, 0.03),  gauge("3/8", 3.0 / 8.0, 0.032),
        gauge("1/2", 1.0 / 2.0, 0.032), gauge("5/8", 5.0 / 8.0, 0.035),
        gauge("3/4", 3.0 / 4.0, 0.035), gauge("7/8", 7.0 / 8.0, 0.045),
    };
  }();
  return kGauges;
}

/// Lookup by gauge id; nullptr for unknown ids (sanitizeWorkshop relies on this to DROP
/// routes with unknown gauges — web `gaugeById(id) === undefined`).
inline const TubeGauge* gaugeById(const std::string& id) {
  for (const auto& g : tubeGauges()) {
    if (g.id == id) return &g;
  }
  return nullptr;
}

/// Refrigerant-side inner diameter, m (feeds LineSpec.innerDiameter = od − 2·wall).
inline double innerDiameter(const TubeGauge& g) { return g.od - 2 * g.wall; }

}  // namespace cryo::app::tubes
