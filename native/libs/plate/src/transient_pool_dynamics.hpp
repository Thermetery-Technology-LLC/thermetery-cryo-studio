// Internal deterministic pool/gamma state and Robin-rebuild ownership for transient marching.
#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/transient.hpp"
#include "cryo/plate/voxelize.hpp"
#include "level.hpp"

namespace cryo::plate::transient_detail {

struct PoolGeometry {
  FreeVolumeProfile profile;
  int64_t kminSolid{0};
  int64_t kmaxSolid{0};
  double molarG{0};
  double floodVaporH{0};
};

/// Dynamic state, owned by one march.  It deliberately contains no solver/backend state.
struct PoolRuntimeState {
  PoolGeometry geom;
  std::optional<SatInterp> interp;
  double P{0}, m{0}, m0{0}, level{0}, rhoMix{0}, Tsat{0}, cooperK{0};
  double Qpump{0}, mdotLoop{0};
  double lastStepQpool{0};
  double boilOff{0}, peakP{0};
  bool exceededBadged{false};
  std::optional<double> exceededEnterS;
  double exceededDurS{0};
  double capacity{std::numeric_limits<double>::quiet_NaN()};
  double gQs{0}, gLag1{0}, gLag2{0};
  double gFilmFrac{0};
  double ledLatentJ{0}, ledPoolSensJ{0}, ledWallSensJ{0}, ledDefectJ{0}, ledAbsNetJ{0};
  int64_t nSteps{0}, nSlewClamped{0};
};

/// Explicit march-owned references used by the dynamic pool closure.  Keeping ownership here
/// makes the state update independent of MarchContext while preserving the call-site ordering.
struct PoolMarchBindings {
  const cryo::PlateSimInput& input;
  const TransientSpec& spec;
  const cryo::SatTable& table;
  const PoolDynamics* dynamics;
  bool gammaOn;
  double seedAppliedW;
  const std::optional<cryo::FloodedChargeResult>& seedCharge;
  const VoxelGrid& grid;
  const std::vector<int64_t>& wettedFaces;
  int64_t addedLayers;
  double faceArea;
  std::vector<cryo::conduction::RobinFace>& frozenRobin;
  std::vector<uint8_t>& faceRegime;
  GammaBoilingCurve& gammaCurve;
  bool& chfEvaluable;
  double& qCHF;
  std::optional<double>& fluidReference;
  std::vector<cryo::SimWarning>& warnings;
  TransientResult& result;
};

PoolGeometry buildPoolGeometry(const cryo::PlateSimInput& input, const VoxelGrid& grid,
                               int64_t addedLayers, const cryo::SatTable& table);
double levelFromMass(const FreeVolumeProfile& profile, double rhoMix, double massKg);

void initializePoolRuntime(PoolRuntimeState& state, const PoolMarchBindings& bindings);
void appendPoolRow(TransientResult& result, const PoolRuntimeState& state, bool gammaOn,
                   double poolDutyW, double pumpDutyW, double quasiStaticDutyW);
bool advancePoolRuntime(PoolRuntimeState& state, const PoolMarchBindings& bindings,
                        int64_t stepIndex, double timeS, double dtS, double poolDutyW,
                        bool refreshCycle, const std::vector<double>& field,
                        std::string& error, const char*& warningCode);

std::vector<cryo::conduction::RobinFace> rebuildPoolRobin(
    const VoxelGrid& grid, const std::vector<int64_t>& wettedFaces, const PoolGeometry& geometry,
    double level, double Tsat, double cooperK, const std::vector<double>& field);
std::vector<cryo::conduction::RobinFace> rebuildPoolRobinGamma(
    const VoxelGrid& grid, const std::vector<int64_t>& wettedFaces, const PoolGeometry& geometry,
    double level, double Tsat, const GammaBoilingCurve& curve, const std::vector<double>& field,
    std::vector<uint8_t>& regime, bool evaluateFlips, double rewetFraction,
    double& filmFraction);

}  // namespace cryo::plate::transient_detail
