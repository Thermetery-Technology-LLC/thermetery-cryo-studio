#include "open_bath_inventory.hpp"
#include "open_bath_geometry.hpp"
#include "cryo/plate/transient.hpp"

#include <algorithm>
#include <cmath>
#include <new>

namespace cryo::plate {
namespace {
bool nonnegative(double value) { return std::isfinite(value) && value >= 0; }
bool positive(double value) { return std::isfinite(value) && value > 0; }
}  // namespace

OpenBathTrace<OpenBathBalanceRow> openBathBalance(const BathSpec& bath, const OpenBathHeating& heat,
                                                double volumeAt20mmM3) try {
  if (bath.family != BathFamily::NucleatePool || bath.fluid != "Nitrogen" ||
      bath.loop.value_or(BathLoop::Open) != BathLoop::Open || bath.bathTemp ||
      bath.pressure.value_or(openBathPressurePa) != openBathPressurePa)
    return {{}, {}, "Only an open saturated nitrogen bath at 101325 Pa is supported."};
  if (!bath.poured.massKg || bath.poured.volumeM3 || !nonnegative(*bath.poured.massKg))
    return {{}, {}, "Specify one finite nonnegative mass and no volume."};
  if (!positive(heat.stepS) || !nonnegative(heat.durationS) || !nonnegative(heat.netFluidW))
    return {{}, {}, "Invalid interval, horizon or net liquid heat input."};
  if (!positive(heat.densityKgM3) || !positive(heat.latentJkg) ||
      heat.densityKgM3 != openBathDensityKgM3 || heat.latentJkg != openBathLatentJkg)
    return {{}, {}, "Expected the fixed positive R-728 density and latent heat."};

  const double initial = *bath.poured.massKg;
  const double markerKg = heat.densityKgM3 * volumeAt20mmM3;
  if (!positive(markerKg) || !nonnegative(initial * heat.latentJkg))
    return {{}, {}, "Invalid crossing volume or unrepresentable inventory."};
  OpenBathTrace<OpenBathBalanceRow> run;
  OpenBathBalanceRow row;
  row.liquidKg = initial;
  row.volumeM3 = initial / heat.densityKgM3;
  if (initial == 0) row.status = OpenBathStatus::Depleted;
  else if (heat.durationS == 0) row.status = OpenBathStatus::Complete;
  run.rows.push_back(row);

  // Constant duty makes the absolute empty and crossing times known. Use the
  // cumulative inventory for the clock so an event exactly on a step or horizon
  // cannot slip into another row because of repeated subtractions.
  const bool heating = heat.netFluidW > 0;
  const double dryS = heating ? initial * heat.latentJkg / heat.netFluidW : 0;
  const double crossingS = heating && initial > markerKg
      ? (initial - markerKg) * heat.latentJkg / heat.netFluidW : 0;
  while (row.status == OpenBathStatus::Active) {
    if (run.rows.size() > static_cast<size_t>(kTransientDefaultMaxSteps))
      return {{}, {}, "Open bath schedule exceeds the native step budget."};
    // Stop at the first event. Unused parts of the requested step supply no heat.
    const double plannedS = std::min(heat.durationS, static_cast<double>(run.rows.size()) * heat.stepS);
    // Multiplying a fractional step back by its count can undershoot dryS
    // by one ULP. Never extend a deliberately shorter horizon or the seed.
    const bool adjacent = plannedS > 0 && plannedS < dryS && std::isfinite(dryS) &&
                          std::nextafter(plannedS, dryS) == dryS;
    const bool empty = heating && dryS <= heat.durationS && (dryS <= plannedS || adjacent);
    const double endS = empty ? dryS : plannedS;
    const double dt = endS - row.timeS;
    if (!positive(dt) || !std::isfinite(endS) || !(endS > row.timeS))
      return {{}, {}, "Inventory step cannot advance the clock."};
    const double acceptedJ = heat.netFluidW * dt;
    const double lossKg = empty ? row.liquidKg : acceptedJ / heat.latentJkg;
    // A horizon just before depletion still has liquid. Recover its mass
    // from the remaining time to avoid cancellation in the last subtraction.
    const double liquidKg = adjacent && !empty
        ? (dryS - endS) * heat.netFluidW / heat.latentJkg : row.liquidKg - lossKg;
    if (!nonnegative(liquidKg) || (!empty && liquidKg == 0) ||
        (heat.netFluidW > 0 && !(liquidKg < row.liquidKg)))
      return {{}, {}, "Liquid change is not representable."};

    if (row.timeS < crossingS && crossingS <= endS) run.crossing20mmS = crossingS;

    row.timeS = endS;
    row.dtS = dt;
    row.netFluidW = heat.netFluidW;
    row.liquidKg = liquidKg;
    row.ventedKg += lossKg;
    row.volumeM3 = liquidKg / heat.densityKgM3;
    row.heatInJ += acceptedJ;
    row.latentJ = row.ventedKg * heat.latentJkg;
    row.massResidualKg = initial - liquidKg - row.ventedKg;
    row.energyResidualJ = row.heatInJ - row.latentJ;
    if (!nonnegative(row.heatInJ) || !nonnegative(row.latentJ))
      return {{}, {}, "Energy accumulation overflow."};
    if (empty) row.status = OpenBathStatus::Depleted;
    else if (endS == heat.durationS) row.status = OpenBathStatus::Complete;
    run.rows.push_back(row);
  }
  return run;
} catch (const std::bad_alloc&) {
  return {{}, {}, "Open bath balance allocation failed."};
}

OpenBathTrace<OpenBathInventoryRow> openBathInventory(const BathSpec& bath, const OpenBathHeating& heat,
                                                    const OpenBathGeometry& profile) try {
  if (!profile.ok() || !positive(profile.capacityM3) || !positive(profile.rimZ - profile.floorZ))
    return {{}, {}, profile.error.empty() ? "Invalid connected cavity." : profile.error};
  const double capacityKg = profile.capacityM3 * heat.densityKgM3;
  if (!positive(capacityKg) || (bath.poured.massKg && *bath.poured.massKg > capacityKg))
    return {{}, {}, "Invalid capacity or charge exceeds the connected volume."};
  const double marker = profile.volumeAt(openBathTipDepthM);
  if (!positive(marker) || marker > profile.capacityM3)
    return {{}, {}, "Invalid 20 mm volume on the admitted mesh."};
  const auto balance = openBathBalance(bath, heat, marker);
  if (!balance.error.empty()) return {{}, {}, balance.error};

  OpenBathTrace<OpenBathInventoryRow> run;
  run.rows.reserve(balance.rows.size());
  run.crossing20mmS = balance.crossing20mmS;
  for (const auto& state : balance.rows) {
    OpenBathInventoryRow row{state, 0, 0};
    if (state.liquidKg > 0) {
      // Compare in mass space first. An exact fill may round above capacity on division.
      if (state.liquidKg == capacityKg) row.volumeM3 = profile.capacityM3;
      row.depthM = profile.depthAt(row.volumeM3);
      if (!positive(row.depthM)) return {{}, {}, "Connected volume inversion failed."};
      row.submergedAreaM2 = profile.areaAt(row.depthM);
      if (!nonnegative(row.submergedAreaM2)) return {{}, {}, "Invalid submerged exchange area."};
    }
    run.rows.push_back(row);
  }
  return run;
} catch (const std::bad_alloc&) {
  return {{}, {}, "Open bath trajectory allocation failed."};
}

}  // namespace cryo::plate
