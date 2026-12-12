// ============================================================================================
// simulate_prep.hpp — INTERNAL shared per-solve prep + finalize for the plate orchestrators
// (D-E9-8: src/-private BY DECISION — never a public PreparedPlate contract).
//
// PURE CODE MOTION out of simulate.cpp (E9/α, lane-e9b): the forward pipeline's prep block
// (guards → voxelize → IHS augment → classify voids → boundary faces → E0 uniform-h Robin →
// heat loads) and the shared finalizeResult post-processing now live here so transient.cpp
// (the E9 native-only march) reuses them without forking the pipeline. The moved bodies are
// textually identical to the pre-E9 simulate.cpp code — the forward fast path MUST stay
// byte-identical (the plate goldens are the proof; any behavioral edit here is a bug).
//
// E9 additions are ADDITIVE-ONLY and inert on the forward path: PreparedPlate.loadTracks
// records every applied rect's loaded cells (the march re-scales per-step powers over them);
// the forward path never reads it.
// ============================================================================================
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"         // ConductionBackend (E19 no-cap: headroom + retained state)
#include "cryo/conduction_memory.hpp"  // E19 no-cap: the Uniform memory model (one home of its bytes)
#include "cryo/plate/channels/label.hpp"  // classifyVoidsSealed (E7α bath interior cavity)
#include "cryo/plate/stl.hpp"             // meshBounds (E19 no-cap stage A estimate)
#include "cryo/plate/contact_materials.hpp"  // ContactLayer, contactLayerResistance (E13/P1 TIM)
#include "cryo/plate/heat_region.hpp"     // E14/M1 (D-E14-3): partitionBodyRegions
#include "cryo/plate/thin_features.hpp"   // E18/2C: measureThinFeatures, uniformThinFeatureWarnings, the 2C.5b cache
#include "cryo/plate/voxelize.hpp"        // voxelize, VoxelGrid, IHS helpers
#include "cryo/types.hpp"
#include "faces.hpp"    // cryo::conduction::{GridView, LoadRect, WettedMode, classifyVoids, ...}
#include "flooded.hpp"  // floodedSourceMissing, floodedTableMissing (E4/P2 guards)
#include "parallel.hpp"  // cryo::conduction::BlockedFor (deterministic fixed partition)
#include "tec.hpp"      // TecTrack, tecSpecUsable, moduleFor, tecDatasheetUnusable (E7γ)

namespace cryo::plate::simprep {

namespace cc = cryo::conduction;
using cryo::SimWarning;
using cryo::WarningSeverity;

inline SimWarning W(const char* code, WarningSeverity sev, std::string msg) {
  return {code, sev, std::move(msg)};
}
inline double qnan() { return std::numeric_limits<double>::quiet_NaN(); }
inline float fnan() { return std::numeric_limits<float>::quiet_NaN(); }

inline cryo::PlateSimResult emptyResult(std::string error, std::vector<SimWarning> warnings) {
  cryo::PlateSimResult r;
  r.ok = false;
  r.Tmax = qnan();
  r.TbaseAvg = qnan();
  r.Rjc = qnan();
  r.energyBalance = {0, 0, qnan()};
  r.residual = qnan();
  r.warnings = std::move(warnings);
  r.error = std::move(error);
  return r;
}

inline std::optional<cryo::PlateSimResult> discretizationRefusal(const cryo::PlateSimInput& input) {
  if (!input.discretization) return std::nullopt;
  const auto invalid = cryo::validateDiscretization(*input.discretization);
  if (!invalid) return std::nullopt;
  const char* code = "E16_DISCRETIZATION_INVALID";
  const std::string message = *invalid;
  return emptyResult(message, {W(code, WarningSeverity::Critical, message)});
}

// --------------------------------------------------------------------------------------------
// E19 no-cap: the host memory admission. A run is refused only when the machine cannot hold it:
// the estimate of cryo/conduction_memory.hpp against PlateSimInput::hostMemoryBudgetBytes, which
// the app sets from the machine (nothing in libs/plate reads it). Absent budget ⇒ no admission.
// --------------------------------------------------------------------------------------------

/// What a caller adds to the steady estimate (a transient's per-cell fields and keyframes).
struct AdmissionExtras {
  std::uint64_t perTotalCellBytes{0};
  std::uint64_t fixedBytes{0};
  bool timeMarch{false};  ///< the refusal says "This time march needs" instead of "This run needs"
};

inline std::uint64_t admissionExtraBytes(const AdmissionExtras& e, std::uint64_t totalCells) {
  namespace mem = cryo::conduction::memory;
  return mem::saturatingAdd(mem::saturatingMul(e.perTotalCellBytes, totalCells), e.fixedBytes);
}

/// The largest grid total whose lower bound (with the extras) fits the budget.
inline int64_t admissionTotalLimit(std::uint64_t budget, const AdmissionExtras& e) {
  namespace mem = cryo::conduction::memory;
  const std::uint64_t fixed = mem::saturatingAdd(mem::kBaseBytes, e.fixedBytes);
  if (budget < fixed) return 0;
  const std::uint64_t perCell = mem::saturatingAdd(mem::kBytesPerTotalCell, e.perTotalCellBytes);
  const std::uint64_t limit = (budget - fixed) / perCell;
  return limit > static_cast<std::uint64_t>(MAX_STRUCTURAL_CELLS) ? MAX_STRUCTURAL_CELLS
                                                                  : static_cast<int64_t>(limit);
}

/// 'Not enough memory for this run' with one HOST_MEMORY_EXCEEDED. solidCells absent ⇒ the
/// lower-bound text ("at least ... for N grid cells"), else the estimate text ("about ... (N grid
/// cells, S solid)").
inline cryo::PlateSimResult memoryRefusal(std::vector<SimWarning> warnings, const AdmissionExtras& e,
                                          std::uint64_t needBytes, std::uint64_t totalCells,
                                          std::optional<std::uint64_t> solidCells,
                                          std::uint64_t budget) {
  namespace mem = cryo::conduction::memory;
  std::string msg = e.timeMarch ? "This time march needs " : "This run needs ";
  if (solidCells)
    msg += "about " + mem::formatGigabytes(needBytes) + " GB of memory (" + std::to_string(totalCells) +
           " grid cells, " + std::to_string(*solidCells) + " solid)";
  else
    msg += "at least " + mem::formatGigabytes(needBytes) + " GB of memory for " +
           std::to_string(totalCells) + " grid cells";
  msg += "; this machine can give one run " + mem::formatGigabytes(budget) +
         " GB. Use a coarser voxel size or Adaptive meshing.";
  warnings.push_back(W("HOST_MEMORY_EXCEEDED", WarningSeverity::Critical, std::move(msg)));
  return emptyResult("Not enough memory for this run", std::move(warnings));
}

inline cryo::PlateSimResult gridResult(const VoxelGrid& grid, std::vector<SimWarning> warnings,
                                       std::string error) {
  cryo::PlateSimResult r = emptyResult(std::move(error), std::move(warnings));
  r.grid = grid;  // slices VoxelGrid -> VoxelGridInfo (nx/ny/nz/dx/origin)
  r.solid = grid.solid;
  r.T.assign(static_cast<std::size_t>(grid.nx) * static_cast<std::size_t>(grid.ny) *
                 static_cast<std::size_t>(grid.nz),
             fnan());
  return r;
}

// --------------------------------------------------------------------------------------------
// E14 / M2 (D-E14-5..11): face-directed load placement helpers. All of them are inert unless a
// rect carries a NON-DEFAULT face, which is what makes "absent ⇒ byte-identical" structural
// rather than tested.
// --------------------------------------------------------------------------------------------

/// D-E14-10: an explicit `NegZ` is NOT a face load — it must behave exactly like an absent tag
/// (the same load authored two ways agrees), so it takes the shipped findLoadedCells path, builds
/// no exclusion mask and records no placement.
inline bool isFaceLoad(const cryo::HeatSourceRect& rect) {
  return rect.face.has_value() && *rect.face != cryo::LoadFaceDir::NegZ;
}

/// The rect as `findLoadedCellsOnFace` wants it: GRID-local, in-plane ascending world-axis order.
/// D-E14-7 — for a SIDE face (dir 0..3) the in-plane vertical coordinate is a z, and plate-local
/// z is NOT stable: `augmentGridForBodies` / `augmentGridForIhs` shift origin[2] down by
/// addedLayers·dx while leaving origin x/y alone. Side-face rect z is therefore authored from the
/// PLATE's bottom bbox plane and compensated HERE. Without this one line a side load slides the
/// moment a source body is added, and no existing test would catch it (M2 acceptance (vi)).
inline cc::LoadRect faceLoadRect(const cryo::HeatSourceRect& rect, int64_t dir, int64_t addedLayers,
                                 double dx) {
  if (dir >= 4) return cc::LoadRect{rect.x, rect.y, rect.w, rect.d};  // ±z: the walk supplies z
  return cc::LoadRect{rect.x, rect.y + static_cast<double>(addedLayers) * dx, rect.w, rect.d};
}

/// How many cells deep along the sweep axis a placement reached: 1 on a flat face, > 1 on a
/// per-column skyline (a pedestal underside). Drives `depthSpanCells` and LOAD_FACE_NON_PLANAR.
inline int faceDepthSpan(const std::vector<int64_t>& cells, int64_t dir, const VoxelGrid& g) {
  if (cells.empty()) return 0;
  const int64_t nx = g.nx, nxny = static_cast<int64_t>(g.nx) * static_cast<int64_t>(g.ny);
  const int64_t axis = dir / 2;
  int64_t lo = 0, hi = 0;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    const int64_t idx = cells[i];
    const int64_t a = axis == 0 ? idx % nx : (axis == 1 ? (idx / nx) % g.ny : idx / nxny);
    if (i == 0 || a < lo) lo = a;
    if (i == 0 || a > hi) hi = a;
  }
  return static_cast<int>(hi - lo + 1);
}

// E5/α: rects that carry contactResistance (lumped), with their loaded cells — tracked per-rect
// ALONGSIDE the aggregate loadedCellPower dedup (D-E5-4; mirrors index.ts contactTracks). E8/α: an
// ON-SLAB source instead carries `meshed` (spreadRatio + split TIMs) and gets the D-E8-4 decoration.
struct MeshedContact {
  double spreadRatio;
  double tim1R;
  double tim2R;
};
struct ContactTrack {
  const cryo::HeatSourceRect* rect;
  std::vector<int64_t> cells;
  std::optional<MeshedContact> meshed;  // E8/α — present ⇒ on-slab meshed decoration
};

/// E9/α: one entry per APPLIED load rect (cells non-empty), in source order — the transient
/// march re-evaluates per-step powers over these fixed cells. Forward path: written, never read.
struct LoadTrack {
  const cryo::HeatSourceRect* rect;
  std::vector<int64_t> cells;
};

/// E13/P0 (D-E13-1/5): one entry per PLACED source body — every body cell plus the mating (top)
/// layer, in input order. The forward path reads it only in finalizeResult (per-body readouts).
struct BodyTrack {
  const cryo::SourceBodySpec* body;
  std::vector<int64_t> cells;
  std::vector<int64_t> matingCells;
  /// E13/P1 (D-E13-4): the EFFECTIVE R″ (contact + composed TIM layer) placed IN the matrix on the
  /// mating faces; absent ⇒ perfect contact. Declared with `{}` (brace-init arity stability).
  std::optional<double> interfaceR{};
  bool ownMaterial{false};  ///< E13/P1 (D-E13-7): the body's own valid k is in the matrix.
  std::vector<int64_t> matingNeighbours{};
  std::optional<std::array<double, 3>> regionDatum{};
  std::shared_ptr<const std::vector<double>> cellK{};
};

// Shared post-processing for E0 and E1 (finalizeResult, index.ts:75-170).
// TfluidRef: fluid reference temperature for Rjc, K. Defaults to input.Tcoolant (E0/E1); the
// floodedPool branch passes the pool Tsat instead — hCoolant/Tcoolant are unused (and
// unvalidated) in that mode (mirrors the web finalizeResult TfluidRef rule).
inline cryo::PlateSimResult finalizeResult(
    const cryo::PlateSimInput& input, const VoxelGrid& grid, const cc::ConductionSolution& sol,
    const std::vector<cc::RobinFace>& robin, const std::map<int64_t, double>& loadedCellPower,
    const std::vector<ContactTrack>& contactTracks, double appliedPower, double droppedPower,
    double wettedArea, double faceArea, std::vector<SimWarning>& warnings,
    std::optional<double> TfluidRefOpt = std::nullopt,
    const std::map<const cryo::HeatSourceRect*, double>* tecColdByRect = nullptr,
    const std::vector<BodyTrack>* bodyTracks = nullptr,
    // E14 (D-E14-11): realized per-placement footprint readouts — heat REGIONS (M1) and
    // face-directed RECTS (M2) share this ONE parameter and one result block. TRAILING and
    // defaulted (the bodyTracks precedent) so every existing call site stays valid; present
    // IFF non-empty (the channels/flooded/sourceBodies presence rule), hence nullptr and a
    // byte-identical document on every pre-E14 path.
    const std::vector<cryo::LoadPlacementResult>* loadPlacements = nullptr) {
  const double TfluidRef = TfluidRefOpt.value_or(input.Tcoolant);
  const std::size_t total = static_cast<std::size_t>(grid.nx) * static_cast<std::size_t>(grid.ny) *
                            static_cast<std::size_t>(grid.nz);
  std::vector<float> T(total);
  // PARALLEL (byte-neutral), ONE sweep doing both O(grid) passes — the f32 narrowing copy and
  // the Tmax argmax — because a BlockedFor owns its pool and two sweeps would pay for two.
  //   * T[i] is a per-cell narrowing cast: disjoint writes, no accumulation.
  //   * the argmax keeps the serial tie-break. Each block takes the FIRST strict maximum over
  //     its own contiguous range; the blocks fold in ASCENDING order under the same strict `>`
  //     the serial loop used, so an earlier block's value only loses to a strictly greater later
  //     one — exactly the serial sweep's outcome. TmaxIdx lands on the same cell (and
  //     TmaxLocation on the same coordinates) at any width. Max needs no rounding, so the value
  //     is bit-equal too.
  double Tmax = -std::numeric_limits<double>::infinity();
  int64_t TmaxIdx = -1;
  {
    cc::BlockedFor sweep(total);
    std::vector<double> blockMax(sweep.blocks(), -std::numeric_limits<double>::infinity());
    std::vector<int64_t> blockIdx(sweep.blocks(), -1);
    sweep.run([&](std::size_t block, std::size_t lo, std::size_t hi) {
      double best = -std::numeric_limits<double>::infinity();
      int64_t bestIdx = -1;
      for (std::size_t idx = lo; idx < hi; ++idx) {
        const double v = sol.T[idx];
        T[idx] = static_cast<float>(v);  // NaN preserved
        if (std::isfinite(v) && v > best) {
          best = v;
          bestIdx = static_cast<int64_t>(idx);
        }
      }
      blockMax[block] = best;
      blockIdx[block] = bestIdx;
    });
    for (std::size_t b = 0; b < sweep.blocks(); ++b) {
      if (blockIdx[b] >= 0 && blockMax[b] > Tmax) {
        Tmax = blockMax[b];
        TmaxIdx = blockIdx[b];
      }
    }
  }
  std::array<double, 3> TmaxLocation{0, 0, 0};
  if (TmaxIdx >= 0) {
    const int64_t nx = grid.nx, ny = grid.ny;
    const int64_t i = TmaxIdx % nx;
    const int64_t j = ((TmaxIdx - i) / nx) % ny;
    const int64_t k = (TmaxIdx - i - nx * j) / (nx * ny);
    TmaxLocation = {grid.origin[0] + (static_cast<double>(i) + 0.5) * grid.dx,
                    grid.origin[1] + (static_cast<double>(j) + 0.5) * grid.dx,
                    grid.origin[2] + (static_cast<double>(k) + 0.5) * grid.dx};
  } else {
    Tmax = qnan();
  }

  double baseSum = 0;
  int64_t baseN = 0;
  for (const auto& [cell, power] : loadedCellPower) {
    (void)power;
    const double v = sol.T[static_cast<std::size_t>(cell)];
    if (std::isfinite(v)) {
      baseSum += v;
      baseN++;
    }
  }
  const double TbaseAvg = baseN > 0 ? baseSum / static_cast<double>(baseN) : qnan();
  const double Rjc = appliedPower > 0 ? (TbaseAvg - TfluidRef) / appliedPower : qnan();

  double Qout = 0;
  for (const cc::RobinFace& f : robin) {
    const double v = sol.T[static_cast<std::size_t>(f.cell)];
    if (std::isfinite(v)) Qout += f.h * faceArea * (v - f.Tf);
  }
  const double Qin = appliedPower;
  const double relError = std::abs(Qin - Qout) / std::max(Qin, 1e-9);
  if (sol.ok && appliedPower > 0 && relError > 0.01)
    warnings.push_back(W("ENERGY_IMBALANCE", WarningSeverity::Warning, "Energy balance error."));
  if (droppedPower > 0)
    warnings.push_back(W("POWER_DROPPED", WarningSeverity::Info, "Requested load partly unapplied."));

  cryo::PlateSimResult r;
  r.ok = sol.ok;
  r.grid = grid;
  r.solid = grid.solid;
  r.T = std::move(T);
  r.Tmax = Tmax;
  r.TmaxLocation = TmaxLocation;
  r.TbaseAvg = TbaseAvg;
  r.Rjc = Rjc;
  r.totalPower = appliedPower;
  r.wettedArea = wettedArea;
  r.energyBalance = {Qin, Qout, relError};
  r.iterations = static_cast<int>(sol.iterations);
  r.residual = sol.residual;
  r.warnings = warnings;
  if (!sol.ok) r.error = sol.error.empty() ? std::string("Solve failed") : sol.error;

  // E14 (D-E14-11): what each load ACTUALLY landed on — heat REGION rows (M1) and face-directed
  // RECT rows (M2) share this ONE block. Deliberately NOT bolted onto ContactSourceResult, which
  // is present-IFF a rect carries contactResistance — a plain face load would then emit nothing,
  // i.e. the remedy would be absent in exactly the new case it was written for. Follows the
  // CODE's present-IFF-PLACED rule, not the header comment's present-IFF-AUTHORED wording
  // (types.hpp:1407-1409 vs simulate_prep.hpp:286). A design with neither a region nor a face
  // load records nothing ⇒ no key ⇒ byte-identical.
  if (loadPlacements != nullptr && !loadPlacements->empty()) r.loadPlacements = *loadPlacements;

  // E5/α decoration: per-source base T + implied junction T above the lumped TIM/IHS stack.
  // Present IFF any rect carried contactResistance — absent inputs keep results identical
  // to pre-E5 (mirrors index.ts finalizeResult; the channels/flooded presence rule).
  if (!contactTracks.empty()) {
    std::vector<cryo::ContactSourceResult> cs;
    cs.reserve(contactTracks.size());
    for (const ContactTrack& t : contactTracks) {
      double sum = 0;
      int64_t n = 0;
      // D-V4-1: TbasePeak = the PEAK finite base T over the SAME cells (max, not mean); -inf seed
      // so the first finite cell wins, and the n === 0 guard maps all-excluded to NaN like TbaseAvg.
      double maxT = -std::numeric_limits<double>::infinity();
      for (int64_t cell : t.cells) {
        const double v = sol.T[static_cast<std::size_t>(cell)];
        if (std::isfinite(v)) {
          sum += v;
          n++;
          if (v > maxT) maxT = v;
        }
      }
      const double TbaseSrc = n > 0 ? sum / static_cast<double>(n) : qnan();
      const double TbasePeak = n > 0 ? maxT : qnan();
      // E7γ (D-E7-13): a rect carrying `tec` anchors the junction on the TEC COLD side Tc, not the
      // plate-base TbaseSrc (the cells carry Qh ≈ the HOT side Th). Q_die = rect->power unchanged.
      double anchor = TbaseSrc;
      // D-V4-1: peak anchor — a TEC rect anchors on the SCALAR Tc (no field) so peak === mean
      // bit-for-bit; a plain rect uses TbasePeak. Mirror of index.ts.
      double anchorPeak = TbasePeak;
      if (tecColdByRect != nullptr) {
        const auto it = tecColdByRect->find(t.rect);
        if (it != tecColdByRect->end()) {
          anchor = it->second;
          anchorPeak = it->second;
        }
      }
      cryo::ContactSourceResult e;
      e.label = t.rect->label;
      e.TbaseAvg = anchor;
      e.appliedPower = t.rect->power;
      // E8/α (D-E8-4): meshed-IHS split-TIM decoration for an ON-SLAB source. The IHS through-
      // thickness resistance now lives in the mesh (anchor = slab-underside T); the die stack
      // splits into TIM1 at die flux and TIM2 at the post-spread flux. Same arithmetic as the web.
      if (t.meshed.has_value()) {
        const double qFlux = t.rect->power / (t.rect->w * t.rect->d);
        e.contactResistance = 0;  // the lumped R″ is ignored on-slab — the split TIMs replace it
        e.junctionTemp =
            anchor + qFlux * t.meshed->tim1R * 1e-6 + (qFlux / t.meshed->spreadRatio) * t.meshed->tim2R * 1e-6;
        // D-V4-1: identical split-TIM stack arithmetic on the PEAK anchor (byte-equal to
        // junctionTemp for a TEC-anchored on-slab source, since anchorPeak === anchor there).
        e.junctionTempPeak =
            anchorPeak + qFlux * t.meshed->tim1R * 1e-6 + (qFlux / t.meshed->spreadRatio) * t.meshed->tim2R * 1e-6;
        e.onIhs = true;
        e.spreadRatio = t.meshed->spreadRatio;
        e.tim1R = t.meshed->tim1R;
        e.tim2R = t.meshed->tim2R;
        cs.push_back(std::move(e));
        continue;
      }
      const double R = *t.rect->contactResistance;  // K·mm²/W, validated at load placement
      e.contactResistance = R;
      // (power / (w·d))·R″·1e-6 — kept as the same arithmetic expression as the web
      // source for exact FP parity; 1e-6 converts R″ mm²→m².
      e.junctionTemp = anchor + (t.rect->power / (t.rect->w * t.rect->d)) * R * 1e-6;
      // D-V4-1: same lumped expression on the PEAK anchor (byte-equal to junctionTemp for a
      // TEC-anchored rect, since anchorPeak === anchor there).
      e.junctionTempPeak = anchorPeak + (t.rect->power / (t.rect->w * t.rect->d)) * R * 1e-6;
      cs.push_back(std::move(e));
    }
    r.contactSources = std::move(cs);
  }
  // E13/P0 (D-E13-5): per-body readouts, present IFF bodies were placed. Means/peaks are over the
  // SOLVED field in fixed cell order (deterministic); the interface is the post-solve decoration
  // q″·R″·1e-6 on the mating-plane flux, added to the body peak (D-E13-4, P0 tier).
  if (bodyTracks != nullptr && !bodyTracks->empty()) {
    std::vector<cryo::SourceBodyResult> bodies;
    bodies.reserve(bodyTracks->size());
    for (const BodyTrack& t : *bodyTracks) {
      cryo::SourceBodyResult e;
      e.id = t.body->id;
      e.appliedPower = t.body->power;
      e.cellCount = static_cast<int64_t>(t.cells.size());
      double sum = 0;
      int64_t n = 0;
      double maxT = -std::numeric_limits<double>::infinity();
      for (int64_t cell : t.cells) {
        const double v = sol.T[static_cast<std::size_t>(cell)];
        if (std::isfinite(v)) {
          sum += v;
          n++;
          if (v > maxT) maxT = v;
        }
      }
      e.TmeanBody = n > 0 ? sum / static_cast<double>(n) : qnan();
      e.TpeakBody = n > 0 ? maxT : qnan();
      double msum = 0;
      int64_t mn = 0;
      for (int64_t cell : t.matingCells) {
        const double v = sol.T[static_cast<std::size_t>(cell)];
        if (std::isfinite(v)) {
          msum += v;
          mn++;
        }
      }
      e.TmatingAvg = mn > 0 ? msum / static_cast<double>(mn) : qnan();
      // E13/P1 (D-E13-4): the interface lives IN the matrix. The TIM-only drop is recovered from
      // the solved face fluxes: per mating face q_f = G_f·(T_below − T_above) with the SAME G_f
      // assembly built (conduction in series with R″), then ΔT_TIM,f = q_f·R″·1e-6/dx². The mean
      // over the faces equals q″·R″·1e-6 by conservation (all body power exits through them) —
      // a raw center-to-center ΔT would also carry the half-cell conduction term.
      if (t.interfaceR.has_value()) {
        e.interfaceR = *t.interfaceR;
        const int64_t nxny = static_cast<int64_t>(grid.nx) * static_cast<int64_t>(grid.ny);
        const double dx = grid.dx;
        const double Rf = *t.interfaceR * 1e-6 / (dx * dx);
        double dsum = 0;
        int64_t dn = 0;
        for (std::size_t face = 0; face < t.matingCells.size(); ++face) {
          const int64_t cell = t.matingCells[face];
          const int64_t mate = t.matingNeighbours.empty() ? cell + nxny : t.matingNeighbours[face];
          const double ka = t.cellK ? (*t.cellK)[static_cast<std::size_t>(cell)]
                                   : (t.ownMaterial ? t.body->material->k : input.material.k);
          const double kb = t.cellK ? (*t.cellK)[static_cast<std::size_t>(mate)] : input.material.k;
          const double kh = (ka == kb) ? ka : (2.0 * ka * kb) / (ka + kb);
          const double Gface = 1.0 / (1.0 / (kh * dx) + Rf);
          const double below = sol.T[static_cast<std::size_t>(cell)];
          const double above = sol.T[static_cast<std::size_t>(mate)];
          if (std::isfinite(below) && std::isfinite(above)) {
            dsum += Gface * (below - above) * Rf;
            dn++;
          }
        }
        e.interfaceDrop = dn > 0 ? dsum / static_cast<double>(dn) : qnan();
      }
      e.junctionTemp = e.TpeakBody;  // the drop already lives in the field
      e.fidelity = (t.interfaceR.has_value() || t.ownMaterial || t.body->component.has_value())
                       ? "p1-in-matrix" : "p0-geometry";
      bodies.push_back(std::move(e));
    }
    r.sourceBodies = std::move(bodies);
  }
  // (E14 loadPlacements is assigned once, above, next to the other present-IFF decorations —
  // M1 and M2 each added the same line and the merge kept one.)
  return r;
}

// --------------------------------------------------------------------------------------------
// PreparedPlate + preparePlate — the factored prep block (simulate.cpp lines "voxelize" through
// the NO_LOAD warning, moved verbatim; refusal returns become `refusal` assignments).
// --------------------------------------------------------------------------------------------

struct PreparedPlate {
  /// Set ⇒ the pipeline refused before the solve stage; the caller returns *refusal unchanged
  /// (its warnings are already inside). When set, no other field is meaningful.
  std::optional<cryo::PlateSimResult> refusal;
  /// Warnings accumulated through the prep (the caller takes ownership and keeps appending).
  std::vector<SimWarning> warnings;

  VoxelizeOutcome vox;
  VoxelGrid gridStorage;  ///< IHS-augmented grid (valid iff useAugmented).
  bool useAugmented{false};
  bool ihsActive{false};
  double ihsT{0};
  int64_t addedLayers{0};
  bool isBath{false};

  std::vector<uint8_t> cls;
  cc::BoundaryFaces faces;
  double faceArea{0};
  double wettedArea{0};

  std::vector<cc::RobinFace> robin;  ///< E0 uniform-h (+ambient); EMPTY for floodedPool/bath.
  std::vector<cc::NeumannSource> neumann;
  std::map<int64_t, double> loadedCellPower;
  std::vector<ContactTrack> contactTracks;
  std::vector<TecTrack> tecTracks;
  std::vector<cc::NeumannSource> nonTecNeumann;
  std::vector<LoadTrack> loadTracks;  ///< E9 additive — forward never reads it.
  /// E14 (D-E14-8): per-(cell, dir) wetting exclusion for placed face loads. EMPTY unless some
  /// rect carries a non-default face; `collectBoundaryFaces` is handed nullptr when it is.
  std::vector<std::uint8_t> loadFaceMask;
  bool anyFaceLoad{false};  ///< E14: ≥ 1 rect carries a NON-DEFAULT face (D-E14-10).
  bool anyComponentBody{false}; ///< E14/M4: body-owned exterior faces share the exclusion mask.
  /// E14 (D-E14-11): realized footprint of every placement, in placement order — face-directed
  /// RECT rows (M2) first, in source order, then heat REGION rows (M1) per body in input order
  /// and per region in input order. EMPTY unless some rect carries a non-default face or some
  /// body carries regions, so the result block stays absent ⇒ byte-identical.
  std::vector<cryo::LoadPlacementResult> loadPlacements;
  bool bodiesActive{false};           ///< E13/P0: ≥ 1 source body placed (grid augmented).
  std::vector<BodyTrack> bodyTracks;  ///< E13/P0: placed bodies, in input order.
  /// E13/P1 (D-E13-6/7): per-face operator inputs — built only when a body carries a valid
  /// material or an interface applies; both absent ⇒ the scalar path (byte-identical).
  std::shared_ptr<const std::vector<double>> cellK;
  std::vector<cc::InterfaceFace> interfaceFaces;
  bool perFace{false};
  double appliedPower{0};
  double droppedPower{0};
  /// E19 no-cap: the host estimate this preparation was admitted at (steady estimate of the
  /// final grid plus the caller's extras). 0 when no budget was given.
  std::uint64_t admittedBytes{0};

  /// The solve grid — the zero-copy semantics of the old gridStorage/gridPtr pair, made
  /// move-safe (re-derived per call instead of a stored pointer).
  const VoxelGrid& grid() const { return useAugmented ? gridStorage : vox.grid; }
};

/// E19 no-cap, stage A: before the mask exists, the lower bound (no solid cell) of the grid
/// voxelize would build, against input.hostMemoryBudgetBytes. Skipped without a budget, for an
/// invalid size or bounding box, and past the structural ceiling, so voxelize keeps those
/// refusals. Also skipped when the design's own cap keys refuse the grid (lead ruling 13): a key
/// above the ceiling (GRID_CAP_UNSUPPORTED) or a total key below the estimate (GRID_TOO_LARGE).
/// voxelize gives those refusals before it allocates the mask, so they read the same on every
/// machine. On a refusal `warnings` is moved into it. The app runs the same check before its own
/// work on the grid (cryo::plate::hostMemoryStageARefusal).
inline std::optional<cryo::PlateSimResult> memoryStageARefusal(const cryo::PlateSimInput& input,
                                                               const AdmissionExtras& extras,
                                                               std::vector<SimWarning>& warnings) {
  namespace mem = cryo::conduction::memory;
  const std::optional<std::uint64_t> budget = input.hostMemoryBudgetBytes;
  if (!budget || !std::isfinite(input.voxelSize) || !(input.voxelSize > 0)) return std::nullopt;
  if (input.maxTotalCells.value_or(0) > MAX_STRUCTURAL_CELLS ||
      input.maxSolidCells.value_or(0) > MAX_STRUCTURAL_CELLS)
    return std::nullopt;
  const MeshBounds bb = meshBounds(input.mesh);
  for (int a = 0; a < 3; a++)
    if (!std::isfinite(bb.min[static_cast<std::size_t>(a)]) ||
        !std::isfinite(bb.max[static_cast<std::size_t>(a)]))
      return std::nullopt;
  const VoxelGridEstimate e = voxelGridEstimate(
      {bb.max[0] - bb.min[0], bb.max[1] - bb.min[1], bb.max[2] - bb.min[2]}, input.voxelSize);
  if (e.total > MAX_STRUCTURAL_CELLS) return std::nullopt;
  if (input.maxTotalCells && e.total > *input.maxTotalCells) return std::nullopt;
  const auto t = static_cast<std::uint64_t>(e.total);
  const std::uint64_t need =
      mem::saturatingAdd(mem::uniformHostLowerBound(t), admissionExtraBytes(extras, t));
  if (need <= *budget) return std::nullopt;
  return memoryRefusal(std::move(warnings), extras, need, t, std::nullopt, *budget);
}

/// `thinFeatureCache` (step 2C.5b): the measurement shared by the repeated preparations of one
/// solve-for or one cycle-coupled search. Null (the default) measures in place, the behaviour
/// before the cache. Either way the measurement is classified against this preparation's own grid.
/// `extras` (E19 no-cap): what the caller adds to the steady memory estimate (the transient
/// march passes its per-cell fields and keyframe budget); inert without a budget.
/// `cancelled` (E19 run window, P9): polled on the calling thread inside voxelize and the void
/// classification (see there) and between the phases (after voxelize, before the void
/// classification, after the boundary faces). When it returns true preparePlate throws
/// cryo::conduction::SolveCancelled; nothing is returned. Empty, or never true: the prepared
/// plate is the same bytes as without it.
inline PreparedPlate preparePlate(
    const cryo::PlateSimInput& input, const std::optional<cryo::SatTable>& table,
    const std::function<void(double, const std::string&)>& progress,
    ThinFeatureMeasurementCache* thinFeatureCache = nullptr, AdmissionExtras extras = {},
    const std::function<bool()>& cancelled = {}) {
  namespace mem = cryo::conduction::memory;
  const auto checkpoint = [&cancelled] {
    if (cancelled && cancelled()) throw cryo::conduction::SolveCancelled{};
  };
  PreparedPlate p;
  if (auto refusal = discretizationRefusal(input)) {
    p.refusal = std::move(refusal);
    return p;
  }
  std::vector<SimWarning> warnings;
  const bool detailedLiquid = input.channels && input.channels->phase == cryo::ChannelPhase::SinglePhase;
  // The body compatibility check below owns the diagnostic for bodies combined with a TEC.
  if (detailedLiquid && input.sourceBodies.empty()) {
    for (const auto& rect : input.load.sources) {
      if (!rect.tec) continue;
      if (input.wettedMode != cryo::WettedMode::InternalChannels || !tecSpecUsable(*rect.tec) ||
          !std::isfinite(rect.tec->modules.value_or(1)) || !std::isfinite(rect.power) || rect.power < 0 ||
          !std::isfinite(rect.x) || !std::isfinite(rect.y) || !std::isfinite(rect.w) ||
          !std::isfinite(rect.d) || !(rect.w > 0) || !(rect.d > 0)) {
        const std::string msg = "Water-cooled TEC \"" + rect.label.value_or("unnamed") +
            "\" requires internal channels, a valid module and drive current, and a valid surface load.";
        p.refusal = emptyResult(msg, {W("TEC_UNSUPPORTED_MODE", WarningSeverity::Critical, msg)});
        return p;
      }
    }
  }

  if (input.mesh.positions.empty()) {
    warnings.push_back(W("EMPTY_MESH", WarningSeverity::Critical, "The mesh has no triangles."));
    p.refusal = emptyResult("Empty mesh", std::move(warnings));
    return p;
  }
  // hCoolant/Tcoolant are unused in floodedPool and bath (the pool state comes from
  // input.flooded / input.bath); validate them only for the modes that consume them (mirrors
  // plate/index.ts, E4/P2 + E7α).
  if (input.wettedMode != cryo::WettedMode::FloodedPool &&
      input.wettedMode != cryo::WettedMode::Bath &&
      (!(input.hCoolant > 0) || !std::isfinite(input.Tcoolant))) {
    warnings.push_back(W("BAD_COOLANT_BC", WarningSeverity::Critical, "Invalid coolant BC."));
    p.refusal = emptyResult("Invalid coolant boundary condition", std::move(warnings));
    return p;
  }

  // E19 no-cap, stage A (memoryStageARefusal, above).
  const std::optional<std::uint64_t> budget = input.hostMemoryBudgetBytes;
  if (auto refusal = memoryStageARefusal(input, extras, warnings)) {
    p.refusal = std::move(refusal);
    return p;
  }
  // E19 no-cap, stage B: the estimate of a built grid (total and solid). Runs after voxelize and
  // after each augmentation, before void classification and assembly.
  const auto stageB = [&](const VoxelGrid& g, std::uint64_t solidCount) -> bool {
    if (!budget) return true;
    const std::uint64_t t = static_cast<std::uint64_t>(g.nx) * static_cast<std::uint64_t>(g.ny) *
                            static_cast<std::uint64_t>(g.nz);
    const std::uint64_t need =
        mem::saturatingAdd(mem::uniformHostBytes(t, solidCount), admissionExtraBytes(extras, t));
    if (need > *budget) {
      p.refusal = memoryRefusal(std::move(warnings), extras, need, t, solidCount, *budget);
      return false;
    }
    p.admittedBytes = need;
    return true;
  };
  // An augmentation refused by its admission total: the stage-A text for the augmented total.
  const auto augmentRefusal = [&](int64_t refusedTotal) {
    const auto t = static_cast<std::uint64_t>(refusedTotal);
    const std::uint64_t need =
        mem::saturatingAdd(mem::uniformHostLowerBound(t), admissionExtraBytes(extras, t));
    p.refusal = memoryRefusal(std::move(warnings), extras, need, t, std::nullopt, *budget);
  };
  const std::optional<int64_t> admissionTotal =
      budget ? std::optional<int64_t>(admissionTotalLimit(*budget, extras)) : std::nullopt;

  // --- voxelize ------------------------------------------------------------------------------
  progress(2, "voxelizing mesh");
  // D-V4-2/D-V4-7: pass the optional total- and solid-cell cap keys through (E19 no-cap: absent ⇒
  // no cap below MAX_STRUCTURAL_CELLS).
  p.vox = voxelize(input.mesh, input.voxelSize, input.maxTotalCells, input.maxSolidCells,
                   cancelled);
  checkpoint();
  const VoxelizeOutcome& vox = p.vox;
  for (const auto& w : vox.warnings) warnings.push_back(w);
  if (!vox.ok) {
    p.refusal = emptyResult(vox.error, std::move(warnings));
    return p;
  }
  if (!stageB(vox.grid, static_cast<std::uint64_t>(vox.solidCount))) return p;
  // E18 / spec 2C (D-E18-4): thin-feature check. Measure the plate mesh itself (grid-independent)
  // and classify against the grid this solve just built, BEFORE the NO_SOLID_VOXELS guard so a
  // plate thinner than one voxel refuses with THIN_FEATURE_LOST beside it. Warning/Info only, once
  // per code; temperatures and every numeric result field are untouched. A cache serves the
  // measurement of a mesh it has already measured (2C.5b); the classification and text below run
  // per preparation, so the warnings are the same bytes with or without it.
  {
    const auto classify = [&](const ThinFeatureMeasurement& thin) {
      for (auto& w : uniformThinFeatureWarnings(input, thin, classifyThinFeatures(thin, vox.grid)))
        warnings.push_back(std::move(w));
    };
    if (thinFeatureCache != nullptr)
      classify(*thinFeatureCache->measure(input.mesh));
    else
      classify(measureThinFeatures(input.mesh));
  }
  if (vox.solidCount == 0) {
    warnings.push_back(W("NO_SOLID_VOXELS", WarningSeverity::Critical, "No solid voxels."));
    p.refusal = gridResult(vox.grid, std::move(warnings), "No solid voxels");
    return p;
  }

  // E8/α (D-E8-1/2): meshed-IHS pre-placement check + voxel augmentation, AFTER voxelization and
  // BEFORE void classification. The non-IHS path keeps a zero-copy reference to vox.grid; only an
  // active slab pays for the augmented copy. Absent ⇒ byte-identical. Mirror of plate/index.ts.
  if (input.ihsBlock.has_value()) {
    const cryo::IhsBlockSpec& ib = *input.ihsBlock;
    // Preflight before coverage's cell-index casts too: exact authored dimensions can be far
    // larger than the grid, and the legacy UI height ceiling is no longer an allocation guard.
    AugmentedGrid aug =
        augmentGridForIhs(vox.grid, ib, input.maxTotalCells, input.maxSolidCells, admissionTotal);
    if (aug.capExceeded) {
      const std::string msg = "IHS augmentation exceeds the total or solid cell cap or supported grid range; solve refused.";
      warnings.push_back(W("GRID_CAP_EXCEEDED_AFTER_AUGMENT", WarningSeverity::Critical, msg));
      p.refusal = gridResult(vox.grid, std::move(warnings), msg);
      return p;
    }
    if (aug.memoryRefusedTotal) {
      augmentRefusal(*aug.memoryRefusedTotal);
      return p;
    }
    if (budget && !stageB(aug.grid, static_cast<std::uint64_t>(std::count(
                                        aug.grid.solid.begin(), aug.grid.solid.end(), uint8_t{1}))))
      return p;
    // D-E8γ-3: the D-E8-2 wetted-mode guard is DELETED — all four wetted modes now support a
    // meshed slab, the slab and mounting annulus being adiabatic load-face-region faces
    // (collectBoundaryFaces baseLayers, D-E8γ-1). The coverage / thin-grid guards below stand.
    // D-E8-2 coverage guard (dedicated pre-placement check): every source fully inside or fully
    // outside the slab footprint; a partial overlap emits IHS_PARTIAL_OVERLAP per offending source
    // then refuses. VOXEL resolution (review engine MINOR-1): a continuously-'inside' source must
    // ALSO land every eps-inclusive loaded column on an eps-exclusive slab-fill column — an
    // edge-flush source would otherwise load the lifted plate base (z-level mixing). Column
    // geometry (nx/ny/dx) is identical before and after augmentation. Mirror of index.ts.
    // LIMITATION (recorded, accepted — shipped M2 behaviour, left as is): this loop, like the
    // `onSlab` classification below, holds EVERY rect's raw x/y/w/d to the slab's plan footprint,
    // face loads included. A +z rect (the far side from the slab) or a ±x/±y rect (whose x/y are
    // face-local (y,z)/(x,z)) is thus compared on the wrong plane: it can draw a spurious
    // IHS_PARTIAL_OVERLAP refusal or an "on-slab" MeshedContact decoration. 3-D load authoring
    // mirrors it (region_editor_model loadPlanRefusal, loadmap classifyRectSlab) so the editor
    // never offers what this prep refuses; skipping face loads here would move shipped refusals.
    bool anyPartial = false;
    for (const cryo::HeatSourceRect& rect : input.load.sources) {
      if (!(rect.w > 0) || !(rect.d > 0)) continue;
      const std::string label = rect.label.value_or("unnamed");
      const SlabCoverage coverage = rectSlabCoverage(rect.x, rect.y, rect.w, rect.d, ib);
      if (coverage == SlabCoverage::Partial) {
        warnings.push_back(W("IHS_PARTIAL_OVERLAP", WarningSeverity::Critical,
                             "Heat source \"" + label +
                                 "\" partially overlaps the IHS slab footprint; solve refused."));
        anyPartial = true;
      } else if (coverage == SlabCoverage::Inside &&
                 !ihsLandingContained(vox.grid.nx, vox.grid.ny, vox.grid.dx, rect.x, rect.y,
                                      rect.w, rect.d, ib)) {
        warnings.push_back(W("IHS_PARTIAL_OVERLAP", WarningSeverity::Critical,
                             "Heat source \"" + label +
                                 "\" is edge-flush with the IHS slab at this voxel size; solve refused."));
        anyPartial = true;
      }
    }
    if (anyPartial) {
      p.refusal =
          gridResult(vox.grid, std::move(warnings), "Heat source partially overlaps the IHS slab");
      return p;
    }
    // Augment: extend the grid downward, shift origin.z, fill the slab under the footprint.
    p.ihsT = ib.thicknessMm * 1e-3;
    p.addedLayers = aug.addedLayers;
    p.gridStorage = std::move(aug.grid);
    p.useAugmented = true;
    p.ihsActive = true;
    // D-E8-2 thin-grid guard (once per solve, non-refusing): the slab must be ≥ 2 voxel layers.
    if (aug.addedLayers < 2)
      warnings.push_back(W("IHS_THIN_GRID", WarningSeverity::Warning,
                           "IHS slab is under 2 voxel layers thick; through-thickness under-resolved."));
  }
  // E13/P0 (D-E13-1/2/3): source bodies — hung from the plate's bottom bbox plane AFTER
  // voxelization and BEFORE void classification (the IHS augment slot). Empty ⇒ this block is
  // inert and the grid untouched (byte-identical). Scope is the plain E0 uniform-h base PLUS
  // internal channels (E14/M0, D-E13-21 / owner Q5 2026-09-26); every other composition refuses
  // loudly rather than dropping heat (D-E13-3).
  if (!input.sourceBodies.empty()) {
    bool anyTec = false;
    for (const cryo::HeatSourceRect& rect : input.load.sources)
      if (rect.tec.has_value()) anyTec = true;
    // E14/M0: `input.channels` is NO LONGER an arm — bodies now compose with the E1 / single-phase
    // / supercritical orchestrators (they take `addedLayers` so body faces stay adiabatic, and
    // `cellK`/`interfaces` so per-body materials and TIM resistances reach the matrix). The IHS,
    // TEC, solve-for, flooded-pool and bath arms STAY: each is a composition no lane has earned
    // yet, and dropping one silently would drop heat. The transient march keeps its own refusal
    // (transient.cpp). A loop STATION no longer refuses bodies+channels either: plate_loop.cpp's
    // copy of this arm was lifted with it, so "solves standalone" and "solves as a station" say
    // the same thing (coupled::plate_loop gate (m)).
    if (input.ihsBlock.has_value() || input.solveFor.has_value() || input.bath.has_value() ||
        input.wettedMode == cryo::WettedMode::FloodedPool ||
        input.wettedMode == cryo::WettedMode::Bath || anyTec) {
      const std::string msg =
          "source bodies support the plain uniform-h base and internal channels only — not with "
          "an IHS slab, TEC, solve-for, flooded pool or bath; solve refused.";
      warnings.push_back(W("SOURCE_BODY_MODE_UNSUPPORTED", WarningSeverity::Critical, msg));
      p.refusal = gridResult(vox.grid, std::move(warnings), msg);
      return p;
    }
    // Spec validation + rect/footprint overlap guard: a rect over a body's footprint would land on
    // the die's BOTTOM face via findLoadedCells (lowest solid voxel) — ambiguous, so it refuses.
    std::vector<const cryo::SourceBodySpec*> valid;
    valid.reserve(input.sourceBodies.size());
    bool anyRectOverlap = false;
    for (const cryo::SourceBodySpec& b : input.sourceBodies) {
      const bool okBox = std::isfinite(b.x) && std::isfinite(b.y) && std::isfinite(b.w) &&
                         std::isfinite(b.d) && std::isfinite(b.h) && b.w > 0 && b.d > 0 && b.h > 0;
      const bool okGeom = !b.id.empty() && (b.component.has_value() || okBox) &&
                          std::isfinite(b.power) && b.power >= 0;
      if (!okGeom) {
        warnings.push_back(W("BAD_SOURCE_BODY", WarningSeverity::Warning,
                             "Source body \"" + b.id + "\" skipped (invalid geometry or power)."));
        continue;
      }
      for (const cryo::HeatSourceRect& rect : input.load.sources) {
        if (b.component.has_value()) continue;  // mask-column test after rasterization below
        // Only underside loads can land on a body's bottom face. A +z load is on
        // the opposite plate surface; a side rect uses (y,z) or (x,z), not (x,y).
        // Body-owned side faces are rejected after placement below.
        if (isFaceLoad(rect)) continue;
        if (!(rect.w > 0) || !(rect.d > 0)) continue;
        const bool separate = rect.x + rect.w <= b.x || b.x + b.w <= rect.x ||
                              rect.y + rect.d <= b.y || b.y + b.d <= rect.y;
        if (!separate) {
          warnings.push_back(W("SOURCE_BODY_RECT_OVERLAP", WarningSeverity::Critical,
                               "Source body \"" + b.id + "\" overlaps heat source \"" +
                                   rect.label.value_or("unnamed") + "\"; solve refused."));
          anyRectOverlap = true;
        }
      }
      valid.push_back(&b);
    }
    if (anyRectOverlap) {
      p.refusal = gridResult(vox.grid, std::move(warnings), "Source body overlaps a heat source");
      return p;
    }
    BodyAugmentation aug = augmentGridForBodies(vox.grid, valid, input.sourceBodyComponents,
                                                input.maxTotalCells, input.maxSolidCells,
                                                admissionTotal);
    if (aug.capExceeded) {
      const std::string msg = "Source-body augmentation exceeds the total or solid cell cap; solve refused.";
      warnings.push_back(W("GRID_CAP_EXCEEDED_AFTER_AUGMENT", WarningSeverity::Critical, msg));
      p.refusal = gridResult(vox.grid, std::move(warnings), msg);
      return p;
    }
    if (aug.memoryRefusedTotal) {
      augmentRefusal(*aug.memoryRefusedTotal);
      return p;
    }
    if (budget && !stageB(aug.grid, static_cast<std::uint64_t>(std::count(
                                        aug.grid.solid.begin(), aug.grid.solid.end(), uint8_t{1}))))
      return p;
    bool anyPlaced = false;
    for (std::size_t i = 0; i < valid.size(); ++i) {
      const cryo::SourceBodySpec& b = *valid[i];
      const BodyPlacement& pl = aug.placements[i];
      if (b.component.has_value() && pl.status == BodyPlacement::Placed) {
        // Membership of the selected first-solid cells, not a stale analytic envelope. An
        // underside rect below an upper component still charges the plate and is unambiguous.
        cc::GridView av{aug.grid.nx, aug.grid.ny, aug.grid.nz, aug.grid.dx, &aug.grid.solid};
        for (const cryo::HeatSourceRect& rect : input.load.sources) {
          if (isFaceLoad(rect) || !(rect.w > 0) || !(rect.d > 0)) continue;
          for (int64_t c : cc::findLoadedCells(av, {rect.x, rect.y, rect.w, rect.d})) {
            if (!std::binary_search(pl.cells.begin(), pl.cells.end(), c)) continue;
            const std::string msg = "Source body \"" + b.id + "\" overlaps heat source \"" +
                                    rect.label.value_or("unnamed") + "\"; solve refused.";
            warnings.push_back(W("SOURCE_BODY_RECT_OVERLAP", WarningSeverity::Critical, msg));
            p.refusal = gridResult(vox.grid, std::move(warnings), msg);
            return p;
          }
        }
      }
      // Tagged triangles left the plate mesh, so voxelize() never saw them: a component's own
      // unbalanced columns report here, with the plate's code, or the diagnostic would vanish.
      if (pl.parityColumns > 0)
        warnings.push_back(W("MESH_PARITY", WarningSeverity::Warning,
                             "Source body \"" + b.id + "\": component mesh may not be watertight"));
      switch (pl.status) {
        case BodyPlacement::Placed:
          anyPlaced = true;
          if (pl.layers < 2)
            warnings.push_back(W("SOURCE_BODY_TOO_THIN", WarningSeverity::Warning,
                                 "Source body \"" + b.id +
                                     "\" is under 2 voxel layers tall; through-thickness under-resolved."));
          break;
        case BodyPlacement::NoColumns:
        case BodyPlacement::NoMating:
          warnings.push_back(W("SOURCE_BODY_OUTSIDE_PLATE", WarningSeverity::Warning,
                               "Source body \"" + b.id + "\" has no plate above its footprint; not placed."));
          p.droppedPower += b.power;
          break;
        case BodyPlacement::NonPlanar:
          warnings.push_back(W("SOURCE_BODY_MATING_NONPLANAR", WarningSeverity::Warning,
                               "Source body \"" + b.id +
                                   "\": the plate underside over its footprint is recessed or stepped "
                                   "(P0 requires the bottom bbox plane); not placed."));
          p.droppedPower += b.power;
          break;
        case BodyPlacement::Overlap: {
          // A dropped component's triangles already left the plate mesh, so its volume leaves the
          // solve with its power; the shipped box text stays verbatim.
          std::string msg = "Source body \"" + b.id + "\" overlaps an earlier body; not placed.";
          if (b.component.has_value()) msg += " Its volume is excluded from the solve.";
          warnings.push_back(W("SOURCE_BODY_OVERLAP", WarningSeverity::Warning, msg));
          p.droppedPower += b.power;
          break;
        }
        case BodyPlacement::ComponentUnresolved:
          warnings.push_back(W("SOURCE_BODY_COMPONENT_UNRESOLVED", WarningSeverity::Warning,
                               "Source body \"" + b.id + "\": imported component is missing, hidden, or invalid; not placed."));
          p.droppedPower += b.power;
          break;
        case BodyPlacement::ComponentNotAdjacent:
        case BodyPlacement::ComponentOutsideGrid:
        case BodyPlacement::ComponentEmpty:
        case BodyPlacement::ComponentIntersectsPlate: {
          // Each would drop a component's power AND its volume (tagged triangles already left
          // the plate mesh), so each refuses loudly with its own reason (D-E14-18).
          const char* code = "SOURCE_BODY_COMPONENT_OUTSIDE_GRID";
          const char* why = "component extends outside the plate XY footprint; lateral grid "
                            "expansion is unsupported";
          if (pl.status == BodyPlacement::ComponentNotAdjacent) {
            code = "SOURCE_BODY_COMPONENT_NOT_ADJACENT";
            why = "every component voxel island must be face-adjacent to the plate";
          } else if (pl.status == BodyPlacement::ComponentEmpty) {
            code = "SOURCE_BODY_COMPONENT_EMPTY";
            why = "component contains no voxel centre at this voxel size (a part thinner than "
                  "about one voxel on some axis can fall between centres); lower the voxel size";
          } else if (pl.status == BodyPlacement::ComponentIntersectsPlate) {
            code = "SOURCE_BODY_COMPONENT_INTERSECTS_PLATE";
            why = "component interpenetrates the plate geometry (CAD interference), so its "
                  "volume would leave the solve";
          }
          const std::string msg = "Source body \"" + b.id + "\": " + why + "; solve refused.";
          warnings.push_back(W(code, WarningSeverity::Critical, msg));
          p.refusal = gridResult(vox.grid, std::move(warnings), msg);
          return p;
        }
        case BodyPlacement::Unplaced:
          break;
      }
    }
    if (anyPlaced) {
      p.addedLayers = aug.addedLayers;
      p.gridStorage = std::move(aug.grid);
      p.useAugmented = true;
      p.bodiesActive = true;
      for (std::size_t i = 0; i < valid.size(); ++i) {
        if (aug.placements[i].status != BodyPlacement::Placed) continue;
        p.bodyTracks.push_back({valid[i], aug.placements[i].cells, aug.placements[i].matingCells});
        p.bodyTracks.back().matingNeighbours = aug.placements[i].matingNeighbours;
        p.bodyTracks.back().regionDatum = aug.placements[i].regionDatum;
        if (valid[i]->component.has_value()) p.anyComponentBody = true;
      }
    }
    // Interfaces (D-E13-4, P1 IN-MATRIX): an entry must name a placed body, mate to "plate" and
    // carry a finite, non-negative R″; the first valid entry per body wins. An optional TIM layer
    // composes the E5 way (contactLayerResistance: t/k·1e3 K·mm²/W) and ADDS to the contact term.
    for (const cryo::InterfaceSpec& itf : input.interfaces) {
      BodyTrack* track = nullptr;
      for (BodyTrack& t : p.bodyTracks) {
        if (t.body->id == itf.a) {
          track = &t;
          break;
        }
      }
      if (track == nullptr || itf.b != "plate" || !std::isfinite(itf.resistance) ||
          itf.resistance < 0) {
        warnings.push_back(W("SOURCE_BODY_INTERFACE_IGNORED", WarningSeverity::Info,
                             "Interface \"" + itf.a + "\" -> \"" + itf.b +
                                 "\" ignored (unknown body, non-plate mate, or invalid resistance)."));
        continue;
      }
      if (track->interfaceR.has_value()) {
        warnings.push_back(W("SOURCE_BODY_INTERFACE_IGNORED", WarningSeverity::Info,
                             "Interface \"" + itf.a + "\": duplicate entry ignored (first wins)."));
        continue;
      }
      double R = itf.resistance;
      const bool hasT = itf.timThicknessMm.has_value();
      const bool hasK = itf.timK.has_value();
      if (hasT && hasK) {
        if (std::isfinite(*itf.timThicknessMm) && *itf.timThicknessMm > 0 &&
            std::isfinite(*itf.timK) && *itf.timK > 0) {
          R += contactLayerResistance(ContactLayer{*itf.timThicknessMm, *itf.timK});
        } else {
          warnings.push_back(W("SOURCE_BODY_TIM_IGNORED", WarningSeverity::Warning,
                               "Interface \"" + itf.a +
                                   "\": TIM layer ignored (thickness and k must be finite and > 0)."));
        }
      } else if (hasT || hasK) {
        warnings.push_back(W("SOURCE_BODY_TIM_IGNORED", WarningSeverity::Warning,
                             "Interface \"" + itf.a +
                                 "\": a TIM layer needs BOTH timThicknessMm and timK; ignored."));
      }
      track->interfaceR = R;
    }
    // Per-face operator inputs (D-E13-6/7): a per-cell k when any body owns a valid material, and
    // one interface face per mating cell (body top cell ↔ the plate cell directly above it, +z =
    // idx + nx·ny, solid by construction) for every body with an interface. Both absent ⇒ the
    // scalar operator, byte-identical to P0.
    if (p.bodiesActive) {
      const VoxelGrid& g = p.grid();
      const int64_t nxny = static_cast<int64_t>(g.nx) * static_cast<int64_t>(g.ny);
      bool anyMaterial = false;
      for (BodyTrack& t : p.bodyTracks) {
        if (!t.body->material.has_value()) continue;
        const cryo::PlateMaterial& mat = *t.body->material;
        if (std::isfinite(mat.k) && mat.k > 0) {
          t.ownMaterial = true;
          anyMaterial = true;
        } else {
          warnings.push_back(W("SOURCE_BODY_MATERIAL_INVALID", WarningSeverity::Warning,
                               "Source body \"" + t.body->id +
                                   "\": material k must be finite and > 0; plate material used."));
        }
      }
      if (anyMaterial) {
        std::vector<double> kCell(g.solid.size(), input.material.k);
        for (const BodyTrack& t : p.bodyTracks) {
          if (!t.ownMaterial) continue;
          for (int64_t c : t.cells) kCell[static_cast<std::size_t>(c)] = t.body->material->k;
        }
        p.cellK = cc::freezeField(std::move(kCell));
      }
      for (BodyTrack& t : p.bodyTracks) {
        t.cellK = p.cellK;
        if (!t.interfaceR.has_value()) continue;
        for (std::size_t f = 0; f < t.matingCells.size(); ++f)
          p.interfaceFaces.push_back({t.matingCells[f],
                                     t.matingNeighbours.empty() ? t.matingCells[f] + nxny
                                                                : t.matingNeighbours[f], *t.interfaceR});
      }
      p.perFace = (p.cellK != nullptr) || !p.interfaceFaces.empty();
    }
  }
  const VoxelGrid& grid = p.grid();

  cc::GridView gv{grid.nx, grid.ny, grid.nz, grid.dx, &grid.solid};

  // E7α bath source guard — like the floodedPool guards below, checked before the mode does any
  // classification so it never falls back to another wetted mode. Placed early because the bath
  // interior-cavity classification needs the seal from input.bath (mirrors plate/index.ts).
  const bool isBath = input.wettedMode == cryo::WettedMode::Bath;
  p.isBath = isBath;
  if (isBath && !input.bath.has_value()) {
    const std::string msg = "bath source unresolved — set a bath family, fluid and poured amount";
    warnings.push_back(W("BATH_SOURCE_MISSING", WarningSeverity::Critical, msg));
    p.refusal = gridResult(grid, std::move(warnings), msg);
    return p;
  }

  // --- classify voids + boundary faces -------------------------------------------------------
  checkpoint();
  progress(15, "classifying voids");
  // E7α bath (D-E7-18): seal the pot rim so the interior cavity classifies VOID_INTERNAL (the E1
  // seal mechanism, classifyVoidsSealed). The single logical top-seal is passed for both port
  // slots (the seal mask ORs them). Every other mode uses the plain boundary flood fill.
  p.cls = isBath ? classifyVoidsSealed(grid, input.bath->seal, input.bath->seal, std::nullopt,
                                       cancelled)
                 : cc::classifyVoids(gv, cancelled);
  const std::vector<uint8_t>& cls = p.cls;
  progress(22, "detecting wetted surfaces");
  // PINNED DECISION (E4/P2): cc::WettedMode STAYS 2-value — FloodedPool maps to
  // cc::AllExceptBase because the WETTED SET is identical (every exterior face except the
  // base; the web collectBoundaryFaces lands 'floodedPool' in the allExceptBase branch). The
  // liquid-level cutoff is plate policy applied at the Robin build in flooded.cpp, NOT a
  // conduction concern. Exhaustive switch, not a ternary: a silently mis-mapped new enum
  // value must fail to compile here.
  cc::WettedMode mode = cc::WettedMode::AllExceptBase;
  switch (input.wettedMode) {
    case cryo::WettedMode::InternalChannels:
      mode = cc::WettedMode::InternalChannels;
      break;
    case cryo::WettedMode::AllExceptBase:
      mode = cc::WettedMode::AllExceptBase;
      break;
    case cryo::WettedMode::FloodedPool:
      mode = cc::WettedMode::AllExceptBase;
      break;
    case cryo::WettedMode::Bath:
      // D-E7-18: bath wets the ENCLOSED interior cavity (collected internalChannels-style on
      // the sealed classification above), NOT allExceptBase.
      mode = cc::WettedMode::InternalChannels;
      break;
  }
  // --- E14 (D-E14-8/9): a loaded face may not also be a wetted face -------------------------
  // The exclusion mask must exist BEFORE collectBoundaryFaces, but loads are placed ~60 lines
  // below. Hoisting that loop would move BAD_LOAD_RECT / LOAD_OUTSIDE_PLATE ahead of
  // PLATE_NOT_WETTED / AMBIENT_BC_INCOMPLETE in the warnings vector, which is part of the result
  // and therefore part of byte identity. So this is a no-warning PRE-PASS: it emits nothing,
  // mutates no counter, and allocates nothing when no rect carries a non-default face. Cost is
  // one duplicated placement walk per non-default rect. The rect-validity filter is the SAME
  // predicate the placement loop uses, silently here (the loop below owns the warning).
  for (const cryo::HeatSourceRect& rect : input.load.sources)
    if (isFaceLoad(rect)) {
      p.anyFaceLoad = true;
      break;
    }
  if (p.anyFaceLoad || p.anyComponentBody) {
    p.loadFaceMask.assign(grid.solid.size(), 0);
    for (const BodyTrack& t : p.bodyTracks)
      if (t.body->component.has_value())
        for (int64_t cell : t.cells) p.loadFaceMask[static_cast<std::size_t>(cell)] = 0x3f;
    for (const cryo::HeatSourceRect& rect : input.load.sources) {
      if (!isFaceLoad(rect)) continue;
      if (!(rect.power >= 0) || !(rect.w > 0) || !(rect.d > 0)) continue;
      const int64_t dir = static_cast<int64_t>(*rect.face);
      // Per (cell, dir), never per cell: the RAM case loads ±x while +z stays wetted.
      for (int64_t cell :
           cc::findLoadedCellsOnFace(gv, faceLoadRect(rect, dir, p.addedLayers, grid.dx), dir))
        p.loadFaceMask[static_cast<std::size_t>(cell)] |=
            static_cast<std::uint8_t>(1u << static_cast<unsigned>(dir));
    }
  }
  p.faces = cc::collectBoundaryFaces(gv, cls, mode, p.addedLayers,
                                     p.loadFaceMask.empty() ? nullptr : &p.loadFaceMask);
  if (p.anyFaceLoad) {
    // The wetted-area delta, stated in m² rather than implied (risk register: "authoring a +z
    // region removes wetted area there, so Qout, wettedArea and Rjc all move relative to the
    // same design without it — correct physics, but it must be visible or it reads as a bug").
    // Measured against the SAME collection with the mask off; opt-in path only, so nothing
    // shipped pays for the second sweep.
    // Component faces are already adiabatic by ownership, independently of authored face loads.
    // Retain that exclusion in the counterfactual so the warning attributes ONLY the load's delta.
    std::vector<uint8_t> componentMask;
    if (p.anyComponentBody) {
      componentMask.assign(grid.solid.size(), 0);
      for (const BodyTrack& t : p.bodyTracks)
        if (t.body->component.has_value())
          for (int64_t c : t.cells) componentMask[static_cast<std::size_t>(c)] = 0x3f;
    }
    const cc::BoundaryFaces unmasked = cc::collectBoundaryFaces(
        gv, cls, mode, p.addedLayers, componentMask.empty() ? nullptr : &componentMask);
    const std::size_t removed = unmasked.wetted.size() - p.faces.wetted.size();
    if (removed > 0) {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%.6g",
                    static_cast<double>(removed) * grid.dx * grid.dx);
      warnings.push_back(W("LOAD_FACE_UNWETTED", WarningSeverity::Info,
                           "Face loads removed " + std::to_string(removed) +
                               " wetted face(s) (" + buf +
                               " m2): a loaded face is no longer a cooled face."));
    }
  }
  checkpoint();
  const cc::BoundaryFaces& faces = p.faces;
  p.faceArea = grid.dx * grid.dx;
  p.wettedArea = static_cast<double>(faces.wetted.size()) * p.faceArea;
  // E7α bath (D-E7-18): no enclosed interior cavity ⇒ BATH_NO_INTERIOR_VOID (critical) + a bare
  // grid result — NO bath solve, NO silent immersion fallback. Checked before the generic
  // PLATE_NOT_WETTED so bath gets its own honest message.
  if (isBath && faces.wetted.empty()) {
    const std::string msg =
        "bath: no enclosed interior cavity found — add a top-seal over the pot rim so the "
        "interior classifies as an internal void; the bath is not solved (no immersion fallback)";
    warnings.push_back(W("BATH_NO_INTERIOR_VOID", WarningSeverity::Critical, msg));
    p.refusal = gridResult(grid, std::move(warnings), msg);
    return p;
  }
  if (faces.wetted.empty()) {
    warnings.push_back(W("PLATE_NOT_WETTED", WarningSeverity::Critical, "Plate is not wetted."));
    p.refusal = gridResult(grid, std::move(warnings), "Plate is not wetted");
    return p;
  }

  // E4/P2 floodedPool guards — checked at the Robin-build site so the mode NEVER falls back
  // to another wetted mode (and never builds the uniform-h Robin set below, which reads the
  // unused hCoolant/Tcoolant). Messages byte-copied from the web (flooded/warnings.ts).
  if (input.wettedMode == cryo::WettedMode::FloodedPool && !input.flooded.has_value()) {
    const SimWarning w = floodedSourceMissing();
    warnings.push_back(w);
    p.refusal = gridResult(grid, std::move(warnings), w.message);
    return p;
  }
  if (input.wettedMode == cryo::WettedMode::FloodedPool && !table.has_value()) {
    const SimWarning w = floodedTableMissing();
    warnings.push_back(w);
    p.refusal = gridResult(grid, std::move(warnings), w.message);
    return p;
  }

  // --- E0 uniform-h Robin set (+ ambient) — skipped for floodedPool (flooded.cpp owns its
  //     Robin sets; the ambient BC is not part of that mode, mirroring plate/index.ts) -------
  if (input.wettedMode != cryo::WettedMode::FloodedPool && !isBath) {
    p.robin.reserve(faces.wetted.size());
    for (int64_t cell : faces.wetted) p.robin.push_back({cell, input.hCoolant, input.Tcoolant});
    const bool hasAmbient = input.hAmbient.has_value() || input.Tambient.has_value();
    const bool ambientValid = input.hAmbient.has_value() && input.Tambient.has_value() &&
                              *input.hAmbient > 0 && std::isfinite(*input.Tambient);
    if (hasAmbient && !ambientValid)
      warnings.push_back(W("AMBIENT_BC_INCOMPLETE", WarningSeverity::Info, "Ambient BC ignored."));
    if (ambientValid)
      for (int64_t cell : faces.exteriorUnwetted)
        p.robin.push_back({cell, *input.hAmbient, *input.Tambient});
  }

  // --- heat loads ----------------------------------------------------------------------------
  progress(26, "applying heat loads");
  // E7γ: rects carrying a usable `tec` (driven by the solved Qh) + the NON-TEC loads only (the E0
  // direct solve needs the non-TEC baseline field separately). `neumann` still carries every rect
  // at its die power so the non-TEC modes + aggregate accounting are byte-unchanged. Composition is
  // wired for E0 (runTecE0), bath and detailed single-phase channels (TecFold).
  for (const cryo::HeatSourceRect& rect : input.load.sources) {
    if (!(rect.power >= 0) || !(rect.w > 0) || !(rect.d > 0)) {
      warnings.push_back(W("BAD_LOAD_RECT", WarningSeverity::Warning, "Heat source skipped (invalid)."));
      continue;
    }
    // E14 (D-E14-5/10): a NON-DEFAULT face dispatches to the sibling walk; absent AND explicit
    // NegZ take the shipped call unchanged, so both spellings of "the underside" stay
    // byte-identical (at dir = 4 the sibling is element-for-element equal anyway — gate (ii)).
    const bool faceLoad = isFaceLoad(rect);
    const int64_t faceDir = faceLoad ? static_cast<int64_t>(*rect.face) : 4;
    const std::vector<int64_t> cells =
        faceLoad ? cc::findLoadedCellsOnFace(
                       gv, faceLoadRect(rect, faceDir, p.addedLayers, grid.dx), faceDir)
                 : cc::findLoadedCells(gv, cc::LoadRect{rect.x, rect.y, rect.w, rect.d});
    if (cells.empty()) {
      if (detailedLiquid && rect.tec) {
        const std::string msg = "Water-cooled TEC \"" + rect.label.value_or("unnamed") +
                                "\" has no footprint on the plate.";
        warnings.push_back(W("TEC_UNSUPPORTED_MODE", WarningSeverity::Critical, msg));
        p.refusal = gridResult(grid, std::move(warnings), msg);
        return p;
      }
      p.droppedPower += rect.power;
      warnings.push_back(W("LOAD_OUTSIDE_PLATE", WarningSeverity::Warning, "Heat source covers no solid column."));
      continue;
    }
    // D-E14-18: M2 retires LOAD_FACE_UNSUPPORTED for all six PLATE faces and M4 for faces owned
    // by a COMPONENT body (masked adiabatic, mated by derived six-neighbour faces). Side faces of
    // an analytic box body or the IHS slab stay ±z. A side rect authored below the plate's bottom
    // bbox plane is the only way to reach one (the datum compensation puts z >= 0 in plate rows),
    // and the shipped plan-view SOURCE_BODY_RECT_OVERLAP refusal cannot see it. Decided per
    // landed cell, so a component elsewhere in the design never un-refuses a box face.
    if (faceLoad && faceDir < 4 && p.addedLayers > 0) {
      const int64_t nxny = static_cast<int64_t>(grid.nx) * static_cast<int64_t>(grid.ny);
      bool bodyOwned = false;
      for (int64_t cell : cells) {
        if (cell / nxny >= p.addedLayers) continue;
        // Body cell lists are ascending (fixed scan order), so a binary search is exact.
        const bool componentOwned =
            std::any_of(p.bodyTracks.begin(), p.bodyTracks.end(), [cell](const BodyTrack& t) {
              return t.body->component.has_value() &&
                     std::binary_search(t.cells.begin(), t.cells.end(), cell);
            });
        if (!componentOwned) {
          bodyOwned = true;
          break;
        }
      }
      // D-E14-7 companion: solve-for's bare-die peak walk reads a PUBLISHED result, from which
      // the addedLayers shift is not recoverable — so a side-face rect on ANY augmented
      // solve-for grid is refused here rather than silently measured on the wrong z row.
      if (input.solveFor.has_value()) bodyOwned = true;
      if (bodyOwned) {
        const std::string msg =
            "Heat source \"" + rect.label.value_or("unnamed") + "\": a " +
            std::string(cryo::toString(*rect.face)) +
            " load on an augmented grid is not supported here — the side faces of an analytic box "
            "body or the IHS slab stay +/-z (tag an imported component to load its sides), and a "
            "side-face datum is not recoverable inside solve-for; solve refused.";
        warnings.push_back(W("LOAD_FACE_UNSUPPORTED", WarningSeverity::Critical, msg));
        p.refusal = gridResult(grid, std::move(warnings), msg);
        return p;
      }
    }
    const double perCell = rect.power / static_cast<double>(cells.size());
    for (int64_t cell : cells) {
      p.neumann.push_back({cell, perCell});
      p.loadedCellPower[cell] += perCell;
    }
    p.appliedPower += rect.power;
    p.loadTracks.push_back({&rect, cells});  // E9 additive — inert on the forward path
    // E14 (D-E14-11): the REALIZED footprint. Recorded only when the design actually uses a face
    // load (p.anyFaceLoad) so a pre-E14 result gains no block and no warning — the shipped
    // silent-clip hazard stays silent for designs that never opted in, and becomes visible the
    // moment one does. `landedArea` is the cells the field is actually charged over; the shipped
    // ContactSourceResult junction readout still divides by the AUTHORED w·d, which is exactly
    // the 4.5 K alignment gap this block exists to expose.
    if (p.anyFaceLoad) {
      cryo::LoadPlacementResult lp;
      lp.key = rect.label.value_or(
          "rect#" + std::to_string(static_cast<std::size_t>(&rect - input.load.sources.data())));
      lp.kind = "rect";
      lp.appliedPower = rect.power;
      lp.cellCount = static_cast<int64_t>(cells.size());
      lp.landedArea = static_cast<double>(cells.size()) * p.faceArea;
      lp.fluxDensity = lp.landedArea > 0 ? rect.power / lp.landedArea : qnan();
      lp.depthSpanCells = faceDepthSpan(cells, faceDir, grid);
      const double authored = rect.w * rect.d;
      if (authored > 0 && std::abs(lp.landedArea - authored) / authored > 0.05)
        warnings.push_back(
            W("LOAD_FOOTPRINT_QUANTIZED", WarningSeverity::Warning,
              "Heat source \"" + lp.key + "\" landed on " + std::to_string(lp.cellCount) +
                  " cell(s); the realized area differs from the authored footprint by more than "
                  "5 % — the flux the field actually sees is not the authored q\"."));
      if (lp.depthSpanCells > 1)
        warnings.push_back(W("LOAD_FACE_NON_PLANAR", WarningSeverity::Info,
                             "Heat source \"" + lp.key + "\" follows a " +
                                 std::to_string(lp.depthSpanCells) +
                                 "-cell-deep skyline on its face (the surface is not flat)."));
      p.loadPlacements.push_back(std::move(lp));
    }
    // E8/α (D-E8-3): meshed split-TIM (on-slab) vs E5α lumped R″ (off-slab / no slab). The two
    // representations never mix on one source. Partial overlaps were already refused, so a rect is
    // inside-or-outside here. Mirror of plate/index.ts.
    const bool onSlab = p.ihsActive && input.ihsBlock.has_value() &&
                        rectSlabCoverage(rect.x, rect.y, rect.w, rect.d, *input.ihsBlock) == SlabCoverage::Inside;
    const bool hasSplit = rect.tim1R.has_value() || rect.tim2R.has_value();
    if (onSlab) {
      if (rect.contactResistance.has_value())
        warnings.push_back(W("IHS_TIM_SPLIT_IGNORED", WarningSeverity::Warning,
                             "Heat source \"" + rect.label.value_or("unnamed") +
                                 "\": lumped contact resistance ignored on an on-slab source (split TIMs used)."));
      const double tim1 =
          (rect.tim1R.has_value() && std::isfinite(*rect.tim1R) && *rect.tim1R >= 0) ? *rect.tim1R : 0.0;
      const double tim2 =
          (rect.tim2R.has_value() && std::isfinite(*rect.tim2R) && *rect.tim2R >= 0) ? *rect.tim2R : 0.0;
      const double spreadRatio = ihsSpreadRatio(rect.x, rect.y, rect.w, rect.d, *input.ihsBlock, p.ihsT);
      p.contactTracks.push_back({&rect, cells, MeshedContact{spreadRatio, tim1, tim2}});
    } else {
      if (hasSplit)
        warnings.push_back(W("IHS_TIM_SPLIT_IGNORED", WarningSeverity::Warning,
                             "Heat source \"" + rect.label.value_or("unnamed") +
                                 "\": split TIMs apply only to an on-slab source; ignored."));
      if (rect.contactResistance.has_value()) {
        if (std::isfinite(*rect.contactResistance) && *rect.contactResistance >= 0) {
          p.contactTracks.push_back({&rect, cells, std::nullopt});
        } else {
          warnings.push_back(W("BAD_CONTACT_RESISTANCE", WarningSeverity::Warning,
                               "Invalid contact resistance ignored (must be finite and >= 0)."));
        }
      }
    }
    if (rect.tec.has_value() && tecSpecUsable(*rect.tec)) {
      p.tecTracks.push_back({&rect, cells, rect.power, moduleFor(rect)});
    } else {
      if (rect.tec.has_value()) warnings.push_back(tecDatasheetUnusable(rect.label));
      for (int64_t cell : cells) p.nonTecNeumann.push_back({cell, perCell});
    }
  }
  // E13/P0 (D-E13-1): body power — uniform volumetric q‴ scattered as per-cell power over every
  // body voxel through the SAME Neumann path a rect uses (b[m] += Q). Body cells also join
  // loadedCellPower so TbaseAvg/Rjc stay "over heated cells" when bodies are the only load.
  // E14/M1 (D-E14-3/4): heat regions PARTITION a body's cell list — a per-region perCell over
  // each region's member cells plus a remainder perCell over the unclaimed ones. Computed for
  // EVERY region-bearing body FIRST so a refusal (oversubscription, overlap) lands before a
  // single watt is scattered. Nothing here runs at zero regions: the guard below is a plain
  // emptiness test, and the scatter loop then takes the SHIPPED expression, division and push
  // order verbatim ⇒ absent ⇒ byte-identical BY CONSTRUCTION, not by test.
  std::vector<RegionPartition> regionParts;
  bool anyRegions = false;
  for (const BodyTrack& t : p.bodyTracks)
    if (!t.body->regions.empty()) {
      anyRegions = true;
      break;
    }
  if (anyRegions) {
    regionParts.resize(p.bodyTracks.size());
    bool refuse = false;
    for (std::size_t bi = 0; bi < p.bodyTracks.size(); ++bi) {
      const BodyTrack& t = p.bodyTracks[bi];
      if (t.body->regions.empty() || t.cells.empty()) continue;
      RegionPartition part = partitionBodyRegions(grid.nx, grid.ny, grid.dx, p.addedLayers,
                                                  *t.body, t.cells, t.regionDatum);
      for (std::size_t r = 0; r < t.body->regions.size(); ++r) {
        if (part.regionValid[r] == 0)
          warnings.push_back(W("BAD_HEAT_REGION", WarningSeverity::Warning,
                               "Source body \"" + t.body->id + "\": heat region \"" +
                                   t.body->regions[r].id +
                                   "\" skipped (w/d/h must be finite and > 0, z >= 0, power "
                                   "finite and >= 0); its watts stay with the body remainder."));
      }
      if (part.oversubscribed) {
        warnings.push_back(
            W("SOURCE_BODY_REGION_OVERSUBSCRIBED", WarningSeverity::Critical,
              "Source body \"" + t.body->id + "\": its heat regions claim " +
                  std::to_string(part.claimedPower) + " W of a " +
                  std::to_string(t.body->power) +
                  " W body; solve refused (region watts are absolute and are never renormalised)."));
        refuse = true;
      }
      if (part.overlap) {
        const std::string a = part.overlapA >= 0
                                  ? t.body->regions[static_cast<std::size_t>(part.overlapA)].id
                                  : std::string();
        const std::string b = part.overlapB >= 0
                                  ? t.body->regions[static_cast<std::size_t>(part.overlapB)].id
                                  : std::string();
        warnings.push_back(W("SOURCE_BODY_REGION_OVERLAP", WarningSeverity::Critical,
                             "Source body \"" + t.body->id + "\": heat regions \"" + a +
                                 "\" and \"" + b +
                                 "\" claim the same voxel; solve refused (regions are a "
                                 "partition, never superposed)."));
        refuse = true;
      }
      regionParts[bi] = std::move(part);
    }
    if (refuse) {
      const std::string msg = "Source body heat regions are oversubscribed or overlapping";
      p.refusal = gridResult(grid, std::move(warnings), msg);
      return p;
    }
    // Post-partition reporting, per body in input order then per region in input order: the
    // empty/quantized warnings and the present-IFF loadPlacements rows (D-E14-11).
    const double cellArea = grid.dx * grid.dx;
    // A region's key is its id, so a design whose keys never collide keeps its bytes. Only a key
    // already emitted in this block (an earlier rect row, or the same id on another body) is
    // qualified as "<bodyId>.<regionId>", then "#2", "#3", ... in emission order — deterministic,
    // and every REGION row stays addressable; rect rows keep the authored label, as shipped. A
    // linear scan: a block holds a handful of rows.
    const auto keyTaken = [&p](const std::string& key) {
      return std::any_of(p.loadPlacements.begin(), p.loadPlacements.end(),
                         [&key](const cryo::LoadPlacementResult& row) { return row.key == key; });
    };
    for (std::size_t bi = 0; bi < p.bodyTracks.size(); ++bi) {
      const BodyTrack& t = p.bodyTracks[bi];
      if (t.body->regions.empty() || t.cells.empty()) continue;
      const RegionPartition& part = regionParts[bi];
      for (std::size_t r = 0; r < t.body->regions.size(); ++r) {
        if (part.regionValid[r] == 0) continue;
        const cryo::HeatRegionSpec& g = t.body->regions[r];
        std::string key = g.id.empty() ? (t.body->id + "#region" + std::to_string(r)) : g.id;
        if (keyTaken(key)) {
          if (!g.id.empty()) key = t.body->id + "." + g.id;
          const std::string stem = key;
          for (int n = 2; keyTaken(key); ++n) key = stem + "#" + std::to_string(n);
        }
        if (part.regionCellCount[r] == 0) {
          warnings.push_back(W("SOURCE_BODY_REGION_EMPTY", WarningSeverity::Warning,
                               "Source body \"" + t.body->id + "\": heat region \"" + key +
                                   "\" selects no voxel at this grid resolution; its " +
                                   std::to_string(g.power) + " W are dropped."));
        }
        const double authoredArea = g.w * g.d;
        const double landedArea = static_cast<double>(part.regionColumnCount[r]) * cellArea;
        if (part.regionCellCount[r] > 0 && authoredArea > 0 &&
            std::abs(landedArea - authoredArea) / authoredArea > 0.05)
          warnings.push_back(
              W("LOAD_FOOTPRINT_QUANTIZED", WarningSeverity::Warning,
                "Heat region \"" + key + "\" lands on " + std::to_string(landedArea * 1e6) +
                    " mm² of an authored " + std::to_string(authoredArea * 1e6) +
                    " mm²; the flux the solve sees differs from the authored flux by more "
                    "than 5 % (grid alignment, not resolution)."));
        cryo::LoadPlacementResult lp;
        lp.key = key;
        lp.kind = "region";
        lp.appliedPower = part.regionApplied[r];
        lp.cellCount = part.regionCellCount[r];
        lp.landedArea = landedArea;
        lp.fluxDensity = landedArea > 0 ? part.regionApplied[r] / landedArea : 0.0;
        lp.depthSpanCells = part.regionDepthSpan[r];
        p.loadPlacements.push_back(std::move(lp));
      }
      p.droppedPower += part.droppedPower;
    }
  }
  for (std::size_t bi = 0; bi < p.bodyTracks.size(); ++bi) {
    const BodyTrack& t = p.bodyTracks[bi];
    if (t.cells.empty()) continue;
    if (t.body->regions.empty()) {
      const double perCell = t.body->power / static_cast<double>(t.cells.size());
      for (int64_t cell : t.cells) {
        p.neumann.push_back({cell, perCell});
        p.nonTecNeumann.push_back({cell, perCell});
        p.loadedCellPower[cell] += perCell;
      }
      p.appliedPower += t.body->power;
      continue;
    }
    // E14/M1: same path, same push order — only the per-cell VALUE changes (D-E14-3).
    const RegionPartition& part = regionParts[bi];
    for (std::size_t n = 0; n < t.cells.size(); ++n) {
      const int64_t cell = t.cells[n];
      const double perCell = part.cellPower[n];
      p.neumann.push_back({cell, perCell});
      p.nonTecNeumann.push_back({cell, perCell});
      p.loadedCellPower[cell] += perCell;
    }
    p.appliedPower += part.appliedPower;
  }
  if (p.appliedPower <= 0 && !(detailedLiquid && std::any_of(p.tecTracks.begin(), p.tecTracks.end(),
      [](const TecTrack& t) { return t.rect->tec->current > 0; })))
    warnings.push_back(W("NO_LOAD", WarningSeverity::Info, "No heat load applied."));

  p.warnings = std::move(warnings);
  return p;
}

/// E19 no-cap: after a successful preparation, before the solve. With a budget, the backend's
/// retained state from earlier solves is released only when it and this run would not fit
/// together, and the backend learns the headroom the run leaves (the GPU path checks its extra
/// host bytes against it and falls back to the CPU on a miss). Without one, no headroom.
inline void applyHostHeadroom(const cryo::PlateSimInput& input, const PreparedPlate& p,
                              cc::ConductionBackend& backend) {
  namespace mem = cryo::conduction::memory;
  if (!input.hostMemoryBudgetBytes) {
    backend.setHostHeadroom(std::nullopt);
    return;
  }
  const std::uint64_t budget = *input.hostMemoryBudgetBytes;
  if (mem::saturatingAdd(p.admittedBytes, backend.retainedHostBytes()) > budget)
    backend.releaseRetained();
  backend.setHostHeadroom(budget > p.admittedBytes ? budget - p.admittedBytes : 0);
}

}  // namespace cryo::plate::simprep
