// ============================================================================================
// plate_loop_config.cpp — E13/P2 (D-E13-17): the persisted `plate.loop` block's pure helpers +
// the N × M station instantiation off the SINGLE plate document. Native-only (no web twin).
//
// Every helper is a pure function of its arguments: no AppState, no document, no engine. The
// station ids are the ASCII `b{i}s{j}` (1-based) the dumps and the LOOP_* warnings name
// (D-E13-12). A power scale of EXACTLY 1 leaves the copied input's bytes untouched (the
// canonical form of "no scale"), so a 1 × 1 loop with no scales carries the plain plate input.
// ============================================================================================
#include "cryo/app/plate_loop_config.hpp"

#include <algorithm>
#include <cstddef>
#include <string>

namespace cryo::app {

std::string loopBranchId(int branch1) { return "b" + std::to_string(branch1); }

std::string loopStationId(int branch1, int station1) {
  return "b" + std::to_string(branch1) + "s" + std::to_string(station1);
}

int loopStationCount(const PlateLoopUI& ui) { return ui.branches * ui.stationsPerBranch; }

double powerScaleAt(const PlateLoopUI& ui, int branch1, int station1) {
  if (ui.powerScales.empty()) return 1.0;  // the canonical form: every scale is 1
  if (branch1 < 1 || station1 < 1 || branch1 > ui.branches || station1 > ui.stationsPerBranch) {
    return 1.0;
  }
  const std::size_t index = static_cast<std::size_t>(branch1 - 1) *
                                static_cast<std::size_t>(ui.stationsPerBranch) +
                            static_cast<std::size_t>(station1 - 1);
  if (index >= ui.powerScales.size()) return 1.0;
  return ui.powerScales[index];
}

std::vector<double> resizedPowerScales(const std::vector<double>& old, int oldB, int oldS, int B,
                                       int S) {
  if (B < 1 || S < 1) return {};
  std::vector<double> out(static_cast<std::size_t>(B) * static_cast<std::size_t>(S), 1.0);
  for (int b = 0; b < B; ++b) {
    for (int s = 0; s < S; ++s) {
      if (b >= oldB || s >= oldS) continue;  // a NEW slot pads 1.0
      const std::size_t from =
          static_cast<std::size_t>(b) * static_cast<std::size_t>(oldS) + static_cast<std::size_t>(s);
      if (from >= old.size()) continue;
      out[static_cast<std::size_t>(b) * static_cast<std::size_t>(S) + static_cast<std::size_t>(s)] =
          old[from];
    }
  }
  return out;
}

std::vector<double> canonicalPowerScales(std::vector<double> scales) {
  const bool allOnes =
      std::all_of(scales.begin(), scales.end(), [](double v) { return v == 1.0; });
  if (allOnes) return {};
  return scales;
}

std::vector<cryo::PlateLoopBranchSpec> instantiateLoopStations(const cryo::PlateSimInput& base,
                                                               const PlateLoopUI& ui) {
  const int B = std::clamp(ui.branches, 1, kLoopMaxBranches);
  const int S = std::clamp(ui.stationsPerBranch, 1, kLoopMaxStationsPerBranch);
  std::vector<cryo::PlateLoopBranchSpec> branches;
  branches.reserve(static_cast<std::size_t>(B));
  for (int b = 1; b <= B; ++b) {
    cryo::PlateLoopBranchSpec branch;
    branch.id = loopBranchId(b);
    branch.stations.reserve(static_cast<std::size_t>(S));
    for (int s = 1; s <= S; ++s) {
      cryo::PlateLoopStationSpec station;
      station.id = loopStationId(b, s);
      station.input = base;
      // Multiply ONLY when the scale differs from 1: `x * 1.0` is bit-exact for every finite x,
      // but the rule is stated on the bytes, so it is honored on the bytes (no arithmetic at all).
      const double scale = powerScaleAt(ui, b, s);
      if (scale != 1.0) {
        for (cryo::HeatSourceRect& rect : station.input.load.sources) rect.power *= scale;
        for (cryo::SourceBodySpec& body : station.input.sourceBodies) {
          body.power *= scale;
          // E14/M1 (D-E14-4): region watts are ABSOLUTE, so they must ride the SAME guarded
          // branch. Without this a scaled station either under-applies (Σ regions unscaled
          // against a scaled body) or trips SOURCE_BODY_REGION_OVERSUBSCRIBED on scale < 1.
          for (cryo::HeatRegionSpec& region : body.regions) region.power *= scale;
        }
      }
      branch.stations.push_back(std::move(station));
    }
    branches.push_back(std::move(branch));
  }
  return branches;
}

const cryo::PlateLoopStationResult* loopStationAt(const cryo::PlateLoopResult& r, int flatIndex) {
  if (flatIndex < 0) return nullptr;
  int remaining = flatIndex;
  for (const cryo::PlateLoopBranchResult& branch : r.branches) {
    const int count = static_cast<int>(branch.stations.size());
    if (remaining < count) return &branch.stations[static_cast<std::size_t>(remaining)];
    remaining -= count;
  }
  return nullptr;
}

int hottestLoopStation(const cryo::PlateLoopResult& r) {
  int best = 0;
  bool haveBest = false;
  double bestTmax = 0;
  int flat = 0;
  for (const cryo::PlateLoopBranchResult& branch : r.branches) {
    for (const cryo::PlateLoopStationResult& station : branch.stations) {
      // Strict `>` keeps the LOWEST flat index on a tie; a NaN Tmax never wins a comparison.
      if (station.plate.ok && (!haveBest || station.plate.Tmax > bestTmax)) {
        haveBest = true;
        bestTmax = station.plate.Tmax;
        best = flat;
      }
      ++flat;
    }
  }
  return haveBest ? best : 0;
}

int loopStationCount(const cryo::PlateLoopResult& r) {
  int count = 0;
  for (const cryo::PlateLoopBranchResult& branch : r.branches) {
    count += static_cast<int>(branch.stations.size());
  }
  return count;
}

}  // namespace cryo::app
