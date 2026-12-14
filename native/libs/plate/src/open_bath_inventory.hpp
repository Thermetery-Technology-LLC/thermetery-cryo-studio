// Internal E20 Alpha. Net heat is prescribed directly to saturated, freely vented liquid.
#pragma once

#include "cryo/types.hpp"
#include <optional>
#include <string>
#include <vector>

namespace cryo::plate {
struct OpenBathGeometry;

// R-728 at 101325 Pa. E20-R728-verification.xlsx, Reference rows 5-8 (rounded NIST data).
inline constexpr double openBathDensityKgM3 = 806.087887;
inline constexpr double openBathLatentJkg = 199179.1094858618;
inline constexpr double openBathTsatK = 77.355;
inline constexpr double openBathPressurePa = 101325.0;
inline constexpr double openBathTipDepthM = .020;

struct OpenBathHeating {
  double netFluidW{}, stepS{}, durationS{};
  double densityKgM3{openBathDensityKgM3}, latentJkg{openBathLatentJkg};
};

enum class OpenBathStatus { Active, Complete, Depleted, Refused };

struct OpenBathBalanceRow {
  double timeS{}, dtS{}, pressurePa{openBathPressurePa}, tsatK{openBathTsatK}, netFluidW{};
  double liquidKg{}, ventedKg{}, volumeM3{}, heatInJ{}, latentJ{}, massResidualKg{}, energyResidualJ{};
  OpenBathStatus status{OpenBathStatus::Active};
  bool operator==(const OpenBathBalanceRow&) const = default;
};

struct OpenBathInventoryRow : OpenBathBalanceRow {
  double depthM{}, submergedAreaM2{};
  bool operator==(const OpenBathInventoryRow&) const = default;
};

template<class Row>
struct OpenBathTrace {
  std::vector<Row> rows;
  std::optional<double> crossing20mmS;
  std::string error;
  OpenBathStatus status() const { return rows.empty() ? OpenBathStatus::Refused : rows.back().status; }
};

// A separate balance permits an independent CAD-volume event control without synthetic wet areas.
OpenBathTrace<OpenBathBalanceRow> openBathBalance(const BathSpec&, const OpenBathHeating&,
                                                double volumeAt20mmM3);
OpenBathTrace<OpenBathInventoryRow> openBathInventory(const BathSpec&, const OpenBathHeating&,
                                                    const OpenBathGeometry&);
}  // namespace cryo::plate
