#pragma once
#include "cryo/plate/adaptive_plate.hpp"

namespace cryo::plate {
// Converged fixed-pressure reservoir closure, reusable unchanged by a frozen transient.
// Physical face clipping determines submerged area; no voxel-centre liquid-level substitute.
struct AdaptivePoolState {
  bool bath{false};
  BathFamily family{BathFamily::NucleatePool};
  std::string fluid;
  bool loopClosed{false};
  double TfluidRef{0}, levelHeight{0}, levelFraction{0}, submergedArea{0}; // levelHeight is world z, m
  double mPoured{0}, rhoLiquid{0}, hfg{0}, pressure{0}, pr{0}, qCHF{0};
  bool ipaOutOfBand{false};
  bool closureConverged{false};
  int outerIterations{0};
  double wallResidual{0};
  std::vector<double> wetFraction;
  std::vector<double> liquidH; // W/(m² K), before wet-area fraction
};
struct AdaptivePoolOutcome {
  bool ok{false};
  AdaptivePlatePreparation preparation;
  conduction::adaptive::DiffusionResult solution;
  AdaptivePoolState state;
  std::vector<SimWarning> warnings;
  std::string error;
};
AdaptivePoolOutcome solveAdaptivePool(AdaptivePlatePreparation,
    const std::optional<SatTable>& table = std::nullopt,
    const std::function<bool()>& cancelled = {});
struct AdaptivePoolIteration {
  int iteration{0};
  double wallResidualK{0}, dutyW{0}, relativeDutyChange{0};
};
using AdaptivePoolObserver=std::function<void(const AdaptivePoolIteration&)>;
// Diagnostic observer only; absent observation leaves numerical decisions unchanged.
AdaptivePoolOutcome solveAdaptivePool(AdaptivePlatePreparation,const std::optional<SatTable>&,
    const std::function<bool()>& cancelled,const AdaptivePoolObserver&);
PlateSimResult publishAdaptivePool(const AdaptivePlatePreparation&,
    const conduction::adaptive::DiffusionResult&, const AdaptivePoolState&,
    const std::vector<SimWarning>& warnings = {});
} // namespace cryo::plate
