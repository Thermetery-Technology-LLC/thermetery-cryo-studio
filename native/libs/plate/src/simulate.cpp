// ============================================================================================
// simulate.cpp — 1:1 port of runPlateSim + finalizeResult from src/engine/plate/index.ts. See
// simulate.hpp. Warning codes/severities carried verbatim (goldens gate the order-normalized
// multiset); message text is report-only.
// ============================================================================================
#include "cryo/plate/simulate.hpp"

#include <cmath>
#include <limits>
#include <map>
#include <memory>

#include "bath.hpp"          // runBath, decorateBathResult (E7α bath family)
#include "bath_fluids.hpp"   // bathFilmBoilingSuperheatK (D-V4-8 film-boiling feasibility)
#include "bath_ipa_props.hpp"  // ipaLiquidProps (naturalConvection IPA liquid table, E7α.3)
#include "bath_sat_table.hpp"  // bathSatTableFor (E7ε embedded Novec 649 table)
#include "cryo/plate/channels/couple.hpp"  // runCoupledChannels
#include "cryo/plate/channels/singlePhase/couple.hpp"  // runSinglePhaseChannels (E7β)
#include "cryo/plate/channels/supercritical/couple.hpp"  // runSupercriticalChannels (E7ζ)
#include "cryo/plate/channels/singlePhase/warnings.hpp"  // spPropsRange (E7β)
#include "cryo/plate/channels/label.hpp"    // classifyVoidsSealed (E7α bath interior cavity)
#include "cryo/plate/voxelize.hpp"          // voxelize, VoxelGrid
#include "faces.hpp"  // cryo::conduction::{GridView, LoadRect, WettedMode, classifyVoids, collectBoundaryFaces, findLoadedCells}
#include "flooded.hpp"  // runFloodedPool, floodedSourceMissing, floodedTableMissing (E4/P2)
#include "tec.hpp"  // E7γ TEC: runTecE0 (E0 direct solve) + TecFold (folded bath seam)

namespace cryo::plate {

namespace {

namespace cc = cryo::conduction;
using cryo::SimWarning;
using cryo::WarningSeverity;

SimWarning W(const char* code, WarningSeverity sev, std::string msg) {
  return {code, sev, std::move(msg)};
}
double qnan() { return std::numeric_limits<double>::quiet_NaN(); }
float fnan() { return std::numeric_limits<float>::quiet_NaN(); }

cryo::PlateSimResult emptyResult(std::string error, std::vector<SimWarning> warnings) {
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

cryo::PlateSimResult gridResult(const VoxelGrid& grid, std::vector<SimWarning> warnings,
                                std::string error) {
  cryo::PlateSimResult r = emptyResult(std::move(error), std::move(warnings));
  r.grid = grid;  // slices VoxelGrid -> VoxelGridInfo (nx/ny/nz/dx/origin)
  r.solid = grid.solid;
  r.T.assign(static_cast<std::size_t>(grid.nx) * static_cast<std::size_t>(grid.ny) *
                 static_cast<std::size_t>(grid.nz),
             fnan());
  return r;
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

// Shared post-processing for E0 and E1 (finalizeResult, index.ts:75-170).
// TfluidRef: fluid reference temperature for Rjc, K. Defaults to input.Tcoolant (E0/E1); the
// floodedPool branch passes the pool Tsat instead — hCoolant/Tcoolant are unused (and
// unvalidated) in that mode (mirrors the web finalizeResult TfluidRef rule).
cryo::PlateSimResult finalizeResult(const cryo::PlateSimInput& input, const VoxelGrid& grid,
                                    const cc::ConductionSolution& sol,
                                    const std::vector<cc::RobinFace>& robin,
                                    const std::map<int64_t, double>& loadedCellPower,
                                    const std::vector<ContactTrack>& contactTracks,
                                    double appliedPower, double droppedPower, double wettedArea,
                                    double faceArea, std::vector<SimWarning>& warnings,
                                    std::optional<double> TfluidRefOpt = std::nullopt,
                                    const std::map<const cryo::HeatSourceRect*, double>* tecColdByRect = nullptr) {
  const double TfluidRef = TfluidRefOpt.value_or(input.Tcoolant);
  const std::size_t total = static_cast<std::size_t>(grid.nx) * static_cast<std::size_t>(grid.ny) *
                            static_cast<std::size_t>(grid.nz);
  std::vector<float> T(total);
  for (std::size_t i = 0; i < total; ++i) T[i] = static_cast<float>(sol.T[i]);  // NaN preserved

  double Tmax = -std::numeric_limits<double>::infinity();
  int64_t TmaxIdx = -1;
  for (std::size_t idx = 0; idx < total; ++idx) {
    const double v = sol.T[idx];
    if (std::isfinite(v) && v > Tmax) {
      Tmax = v;
      TmaxIdx = static_cast<int64_t>(idx);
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
  return r;
}

// E5γ (D-E5-6): the FORWARD solve — the whole pre-γ dispatcher body, unchanged (1:1 mirror of
// runPlateSimForward, index.ts). The public simulatePlate below delegates here directly when
// `solveFor` is absent (byte-identical fast path) and orchestrates probe/verification calls
// into it when present. This function never reads input.solveFor. Stays inside the anonymous
// namespace opened above (TU-local, like the other helpers).
cryo::PlateSimResult simulatePlateForward(
    const cryo::PlateSimInput& input, const std::optional<cryo::SatTable>& table,
    cc::ConductionBackend* backend,
    const std::function<void(std::optional<double>, const std::string&)>& onProgress,
    const std::optional<cryo::LiquidPropTable>& liquidTable,
    const std::optional<cryo::SupercriticalPropTable>& scTable) {
  const auto progress = [&](double pct, const std::string& note) {
    if (onProgress) onProgress(std::optional<double>(pct), note);
  };
  std::vector<SimWarning> warnings;

  if (input.mesh.positions.empty()) {
    warnings.push_back(W("EMPTY_MESH", WarningSeverity::Critical, "The mesh has no triangles."));
    return emptyResult("Empty mesh", std::move(warnings));
  }
  // hCoolant/Tcoolant are unused in floodedPool and bath (the pool state comes from
  // input.flooded / input.bath); validate them only for the modes that consume them (mirrors
  // plate/index.ts, E4/P2 + E7α).
  if (input.wettedMode != cryo::WettedMode::FloodedPool &&
      input.wettedMode != cryo::WettedMode::Bath &&
      (!(input.hCoolant > 0) || !std::isfinite(input.Tcoolant))) {
    warnings.push_back(W("BAD_COOLANT_BC", WarningSeverity::Critical, "Invalid coolant BC."));
    return emptyResult("Invalid coolant boundary condition", std::move(warnings));
  }

  // --- voxelize ------------------------------------------------------------------------------
  progress(2, "voxelizing mesh");
  // D-V4-2/D-V4-7: pass the optional total- and solid-cell cap overrides through (both absent ⇒
  // MAX_TOTAL_CELLS / MAX_SOLID_CELLS, byte-identical).
  const VoxelizeOutcome vox = voxelize(input.mesh, input.voxelSize, input.maxTotalCells, input.maxSolidCells);
  for (const auto& w : vox.warnings) warnings.push_back(w);
  if (!vox.ok) return emptyResult(vox.error, std::move(warnings));
  if (vox.solidCount == 0) {
    warnings.push_back(W("NO_SOLID_VOXELS", WarningSeverity::Critical, "No solid voxels."));
    return gridResult(vox.grid, std::move(warnings), "No solid voxels");
  }

  // E8/α (D-E8-1/2): meshed-IHS pre-placement check + voxel augmentation, AFTER voxelization and
  // BEFORE void classification. The non-IHS path keeps a zero-copy reference to vox.grid; only an
  // active slab pays for the augmented copy. Absent ⇒ byte-identical. Mirror of plate/index.ts.
  VoxelGrid gridStorage;
  const VoxelGrid* gridPtr = &vox.grid;
  bool ihsActive = false;
  double ihsT = 0;
  // D-E8γ-1/2: slab layers below the plate (0 when no slab). Drives the collectBoundaryFaces
  // load-face-region exclusion and the flooded level datum. Hoisted so both consumers see it.
  int64_t addedLayers = 0;
  if (input.ihsBlock.has_value()) {
    const cryo::IhsBlockSpec& ib = *input.ihsBlock;
    // D-E8γ-3: the D-E8-2 wetted-mode guard is DELETED — all four wetted modes now support a
    // meshed slab, the slab and mounting annulus being adiabatic load-face-region faces
    // (collectBoundaryFaces baseLayers, D-E8γ-1). The coverage / thin-grid guards below stand.
    // D-E8-2 coverage guard (dedicated pre-placement check): every source fully inside or fully
    // outside the slab footprint; a partial overlap emits IHS_PARTIAL_OVERLAP per offending source
    // then refuses. VOXEL resolution (review engine MINOR-1): a continuously-'inside' source must
    // ALSO land every eps-inclusive loaded column on an eps-exclusive slab-fill column — an
    // edge-flush source would otherwise load the lifted plate base (z-level mixing). Column
    // geometry (nx/ny/dx) is identical before and after augmentation. Mirror of index.ts.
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
    if (anyPartial)
      return gridResult(vox.grid, std::move(warnings), "Heat source partially overlaps the IHS slab");
    // Augment: extend the grid downward, shift origin.z, fill the slab under the footprint.
    ihsT = ib.thicknessMm * 1e-3;
    AugmentedGrid aug = augmentGridForIhs(vox.grid, ib);
    addedLayers = aug.addedLayers;
    gridStorage = std::move(aug.grid);
    gridPtr = &gridStorage;
    ihsActive = true;
    // D-E8-2 thin-grid guard (once per solve, non-refusing): the slab must be ≥ 2 voxel layers.
    if (aug.addedLayers < 2)
      warnings.push_back(W("IHS_THIN_GRID", WarningSeverity::Warning,
                           "IHS slab is under 2 voxel layers thick; through-thickness under-resolved."));
  }
  const VoxelGrid& grid = *gridPtr;
  // E8/α (D-E8-4, review engine MAJOR-1): stamp e8-ihs present-IFF-ihsBlock-active on EVERY
  // solved path. When another block owns the top level (bath/E1/sp/sc, or TEC-on-E0), the IHS
  // version rides the ihsEngineVersion sub-field (the D-E7-15 tecEngineVersion precedent); the
  // plain-E0 standalone creation below stays byte-identical. Mirror of index.ts stampIhsProvenance.
  const auto stampIhsProvenance = [ihsActive](cryo::PlateSimResult& result) {
    if (ihsActive && result.provenance.has_value()) {
      result.provenance->ihsEngineVersion = cryo::E8_IHS_ENGINE_VERSION;
    }
  };

  cc::GridView gv{grid.nx, grid.ny, grid.nz, grid.dx, &grid.solid};

  // E7α bath source guard — like the floodedPool guards below, checked before the mode does any
  // classification so it never falls back to another wetted mode. Placed early because the bath
  // interior-cavity classification needs the seal from input.bath (mirrors plate/index.ts).
  const bool isBath = input.wettedMode == cryo::WettedMode::Bath;
  if (isBath && !input.bath.has_value()) {
    const std::string msg = "bath source unresolved — set a bath family, fluid and poured amount";
    warnings.push_back(W("BATH_SOURCE_MISSING", WarningSeverity::Critical, msg));
    return gridResult(grid, std::move(warnings), msg);
  }

  // --- classify voids + boundary faces -------------------------------------------------------
  progress(15, "classifying voids");
  // E7α bath (D-E7-18): seal the pot rim so the interior cavity classifies VOID_INTERNAL (the E1
  // seal mechanism, classifyVoidsSealed). The single logical top-seal is passed for both port
  // slots (the seal mask ORs them). Every other mode uses the plain boundary flood fill.
  const std::vector<uint8_t> cls =
      isBath ? classifyVoidsSealed(grid, input.bath->seal, input.bath->seal) : cc::classifyVoids(gv);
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
  const cc::BoundaryFaces faces = cc::collectBoundaryFaces(gv, cls, mode, addedLayers);
  const double faceArea = grid.dx * grid.dx;
  const double wettedArea = static_cast<double>(faces.wetted.size()) * faceArea;
  // E7α bath (D-E7-18): no enclosed interior cavity ⇒ BATH_NO_INTERIOR_VOID (critical) + a bare
  // grid result — NO bath solve, NO silent immersion fallback. Checked before the generic
  // PLATE_NOT_WETTED so bath gets its own honest message.
  if (isBath && faces.wetted.empty()) {
    const std::string msg =
        "bath: no enclosed interior cavity found — add a top-seal over the pot rim so the "
        "interior classifies as an internal void; the bath is not solved (no immersion fallback)";
    warnings.push_back(W("BATH_NO_INTERIOR_VOID", WarningSeverity::Critical, msg));
    return gridResult(grid, std::move(warnings), msg);
  }
  if (faces.wetted.empty()) {
    warnings.push_back(W("PLATE_NOT_WETTED", WarningSeverity::Critical, "Plate is not wetted."));
    return gridResult(grid, std::move(warnings), "Plate is not wetted");
  }

  // E4/P2 floodedPool guards — checked at the Robin-build site so the mode NEVER falls back
  // to another wetted mode (and never builds the uniform-h Robin set below, which reads the
  // unused hCoolant/Tcoolant). Messages byte-copied from the web (flooded/warnings.ts).
  if (input.wettedMode == cryo::WettedMode::FloodedPool && !input.flooded.has_value()) {
    const SimWarning w = floodedSourceMissing();
    warnings.push_back(w);
    return gridResult(grid, std::move(warnings), w.message);
  }
  if (input.wettedMode == cryo::WettedMode::FloodedPool && !table.has_value()) {
    const SimWarning w = floodedTableMissing();
    warnings.push_back(w);
    return gridResult(grid, std::move(warnings), w.message);
  }

  // --- E0 uniform-h Robin set (+ ambient) — skipped for floodedPool (flooded.cpp owns its
  //     Robin sets; the ambient BC is not part of that mode, mirroring plate/index.ts) -------
  std::vector<cc::RobinFace> robin;
  if (input.wettedMode != cryo::WettedMode::FloodedPool && !isBath) {
    robin.reserve(faces.wetted.size());
    for (int64_t cell : faces.wetted) robin.push_back({cell, input.hCoolant, input.Tcoolant});
    const bool hasAmbient = input.hAmbient.has_value() || input.Tambient.has_value();
    const bool ambientValid = input.hAmbient.has_value() && input.Tambient.has_value() &&
                              *input.hAmbient > 0 && std::isfinite(*input.Tambient);
    if (hasAmbient && !ambientValid)
      warnings.push_back(W("AMBIENT_BC_INCOMPLETE", WarningSeverity::Info, "Ambient BC ignored."));
    if (ambientValid)
      for (int64_t cell : faces.exteriorUnwetted)
        robin.push_back({cell, *input.hAmbient, *input.Tambient});
  }

  // --- heat loads ----------------------------------------------------------------------------
  progress(26, "applying heat loads");
  std::vector<cc::NeumannSource> neumann;
  std::map<int64_t, double> loadedCellPower;
  std::vector<ContactTrack> contactTracks;  // E5/α — per-rect, beside the aggregate dedup
  // E7γ: rects carrying a usable `tec` (driven by the solved Qh) + the NON-TEC loads only (the E0
  // direct solve needs the non-TEC baseline field separately). `neumann` still carries every rect
  // at its die power so the non-TEC modes + aggregate accounting are byte-unchanged. Composition is
  // wired for E0 (runTecE0) and the BATH base (TecFold); E1/sp/sc/E4 folding is deferred (mirror of
  // index.ts — a `tec` rect on those applies as a plain die load, no tecStages).
  std::vector<TecTrack> tecTracks;
  std::vector<cc::NeumannSource> nonTecNeumann;
  double appliedPower = 0;
  double droppedPower = 0;
  for (const cryo::HeatSourceRect& rect : input.load.sources) {
    if (!(rect.power >= 0) || !(rect.w > 0) || !(rect.d > 0)) {
      warnings.push_back(W("BAD_LOAD_RECT", WarningSeverity::Warning, "Heat source skipped (invalid)."));
      continue;
    }
    const std::vector<int64_t> cells = cc::findLoadedCells(gv, cc::LoadRect{rect.x, rect.y, rect.w, rect.d});
    if (cells.empty()) {
      droppedPower += rect.power;
      warnings.push_back(W("LOAD_OUTSIDE_PLATE", WarningSeverity::Warning, "Heat source covers no solid column."));
      continue;
    }
    const double perCell = rect.power / static_cast<double>(cells.size());
    for (int64_t cell : cells) {
      neumann.push_back({cell, perCell});
      loadedCellPower[cell] += perCell;
    }
    appliedPower += rect.power;
    // E8/α (D-E8-3): meshed split-TIM (on-slab) vs E5α lumped R″ (off-slab / no slab). The two
    // representations never mix on one source. Partial overlaps were already refused, so a rect is
    // inside-or-outside here. Mirror of plate/index.ts.
    const bool onSlab = ihsActive && input.ihsBlock.has_value() &&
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
      const double spreadRatio = ihsSpreadRatio(rect.x, rect.y, rect.w, rect.d, *input.ihsBlock, ihsT);
      contactTracks.push_back({&rect, cells, MeshedContact{spreadRatio, tim1, tim2}});
    } else {
      if (hasSplit)
        warnings.push_back(W("IHS_TIM_SPLIT_IGNORED", WarningSeverity::Warning,
                             "Heat source \"" + rect.label.value_or("unnamed") +
                                 "\": split TIMs apply only to an on-slab source; ignored."));
      if (rect.contactResistance.has_value()) {
        if (std::isfinite(*rect.contactResistance) && *rect.contactResistance >= 0) {
          contactTracks.push_back({&rect, cells, std::nullopt});
        } else {
          warnings.push_back(W("BAD_CONTACT_RESISTANCE", WarningSeverity::Warning,
                               "Invalid contact resistance ignored (must be finite and >= 0)."));
        }
      }
    }
    if (rect.tec.has_value() && tecSpecUsable(*rect.tec)) {
      tecTracks.push_back({&rect, cells, rect.power, moduleFor(rect)});
    } else {
      if (rect.tec.has_value()) warnings.push_back(tecDatasheetUnusable(rect.label));
      for (int64_t cell : cells) nonTecNeumann.push_back({cell, perCell});
    }
  }
  if (appliedPower <= 0)
    warnings.push_back(W("NO_LOAD", WarningSeverity::Info, "No heat load applied."));

  // Conduction engine: caller-supplied, else a fresh CPU-f64 backend (shared for E0/E1/E4).
  std::unique_ptr<cc::ConductionBackend> owned;
  cc::ConductionBackend* be = backend;
  if (be == nullptr) {
    owned = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    be = owned.get();
  }

  // --- E7α bath branch (LN2 pot / dry-ice bath) ------------------------------------------------
  // The interior-cavity wetted set was collected above (Bath -> InternalChannels on the sealed
  // classification; BATH_NO_INTERIOR_VOID already refused the empty-cavity case). Heat loads
  // were built exactly as for E0/flooded. The bath family owns its Robin sets + closure-pluggable
  // outer loop (bath.cpp); this branch intercepts Bath so it never falls through to the uniform-h
  // path. nucleatePool consumes the Nitrogen SatTable (`table`); naturalConvection consumes the
  // hardcoded IPA liquid table (bath_ipa_props). This mode never falls back (mirrors plate/index.ts).
  if (isBath) {
    // E7γ (D-E7-13): TEC composes with the bath via the FOLDED nonlinear seam — the TEC rects' Qh
    // load is re-solved from the latest base temps inside the bath outer Picard (one loop).
    std::optional<TecFold> bathTecFold;
    if (!tecTracks.empty()) bathTecFold.emplace(tecTracks, nonTecNeumann);
    BathArgs bargs;
    bargs.input = input;
    bargs.grid = grid;
    bargs.cls = cls;
    bargs.faces = faces;
    // E7ε: a table-source nucleatePool fluid (e.g. Novec 649) rides an embedded BathSatTable
    // (CoolProp-free, like IPA for naturalConvection); a CoolProp fluid rides the caller's table.
    // Table source overrides so an embedded fluid never touches CoolProp (mirror plate/index.ts).
    std::optional<cryo::SatTable> embedded = bathSatTableFor(input.bath->fluid);
    if (embedded.has_value()) bargs.table = *embedded;
    else if (table.has_value()) bargs.table = *table;
    // naturalConvection: IPA liquid table (CoolProp has no isopropanol). nucleatePool ignores it.
    if (input.bath->family == cryo::BathFamily::NaturalConvection)
      bargs.naturalProps = ipaLiquidProps();
    bargs.neumann = neumann;
    bargs.appliedPower = appliedPower;
    bargs.backend = be;
    if (bathTecFold.has_value()) bargs.tecFold = &*bathTecFold;
    if (onProgress) bargs.onProgress = onProgress;
    const BathOutcome outcome = runBath(bargs);
    for (const auto& w : outcome.warnings) warnings.push_back(w);
    if (!outcome.ok) return gridResult(grid, std::move(warnings), outcome.error);
    // E7γ: fold decoration from the converged field (stages/coldByRect/honesty warnings + the
    // Qh-based applied power the plate actually rejects).
    bool haveTecStages = false;
    std::vector<cryo::TecStageResult> bathTecStages;
    std::map<const cryo::HeatSourceRect*, double> bathTecCold;
    if (bathTecFold.has_value()) {
      TecFold::FinalizeResult tf = bathTecFold->finalize(outcome.sol.T);
      for (const auto& w : tf.warnings) warnings.push_back(w);
      bathTecStages = std::move(tf.stages);
      bathTecCold = std::move(tf.coldByRect);
      appliedPower = tf.appliedPower;
      haveTecStages = true;
    }
    if (outcome.sol.excludedSolidCells > 0) {
      warnings.push_back(
          W("ISOLATED_SOLID", WarningSeverity::Warning, "Isolated solid island(s) excluded."));
      appliedPower -= outcome.sol.excludedPower;
      droppedPower += outcome.sol.excludedPower;
    }
    if (!outcome.sol.ok)
      warnings.push_back(W("NO_CONVERGENCE", WarningSeverity::Critical,
                           outcome.sol.error.empty() ? "Conduction solve did not converge."
                                                     : outcome.sol.error));
    // E7α.2 bath decoration: finite-guarded BathResult + family caveat/honesty warnings. Pushed
    // BEFORE finalizeResult so the bath caveats precede the energy-balance warnings.
    const BathDecoration dec = decorateBathResult(outcome.readouts);
    for (const auto& w : dec.warnings) warnings.push_back(w);
    progress(99, "post-processing");
    cryo::PlateSimResult result =
        finalizeResult(input, grid, outcome.sol, outcome.robin, loadedCellPower, contactTracks,
                       appliedPower, droppedPower, wettedArea, faceArea, warnings, outcome.TfluidRef,
                       haveTecStages ? &bathTecCold : nullptr);
    // Present IFF a bath solve produced a result (post-assigned, the channels/flooded presence
    // rule — early-error bath paths returned above and set nothing here).
    result.bath = dec.result;
    // D-E7-15: stamp the bath engine version onto result.provenance ONLY when the bath path ran.
    result.provenance = outcome.provenance;
    // E7γ: TEC composed over the bath base — the bath keeps its engineVersion, the TEC version
    // rides tecEngineVersion (D-E7-15/contracts#7); tecStages present-IFF a TEC solve ran.
    if (haveTecStages) {
      result.tecStages = std::move(bathTecStages);
      result.provenance->tecEngineVersion = cryo::E7_TEC_ENGINE_VERSION;
    }
    // E8/α: an active slab on the bath base rides ihsEngineVersion (review engine MAJOR-1).
    stampIhsProvenance(result);
    progress(100, "done");
    return result;
  }

  // --- E4/P2 flooded-pool branch ---------------------------------------------------------------
  // The pool closure owns the Robin sets and the outer Picard loop; loads were built above
  // exactly as for E0. Guards (missing flooded spec / table) were handled at the Robin-build
  // site — this mode never falls back to E0.
  if (input.wettedMode == cryo::WettedMode::FloodedPool && input.flooded.has_value() &&
      table.has_value()) {
    // BLOCKER 1 (γ-review): TEC does not compose with E4 flooded yet — rects ride their plain die
    // power. Emit a critical TEC_UNSUPPORTED_MODE per rect (never silent); finalizeResult gets no
    // tecColdByRect so the E5 contactSources decoration stays plain-anchored. Mirror of index.ts.
    for (const TecTrack& t : tecTracks) warnings.push_back(tecUnsupportedMode(t.rect->label, "flooded pool (E4)"));
    FloodedArgs fargs;
    fargs.input = input;
    fargs.grid = grid;
    fargs.cls = cls;
    fargs.faces = faces;
    fargs.table = *table;
    fargs.neumann = neumann;
    fargs.appliedPower = appliedPower;
    fargs.baseLayers = addedLayers;
    fargs.backend = be;
    if (onProgress) fargs.onProgress = onProgress;
    const FloodedOutcome outcome = runFloodedPool(fargs);
    for (const auto& w : outcome.warnings) warnings.push_back(w);
    if (!outcome.ok) return gridResult(grid, std::move(warnings), outcome.error);
    if (outcome.sol.excludedSolidCells > 0) {
      warnings.push_back(
          W("ISOLATED_SOLID", WarningSeverity::Warning, "Isolated solid island(s) excluded."));
      appliedPower -= outcome.sol.excludedPower;
      droppedPower += outcome.sol.excludedPower;
    }
    if (!outcome.sol.ok)
      warnings.push_back(W("NO_CONVERGENCE", WarningSeverity::Critical,
                           outcome.sol.error.empty() ? "Conduction solve did not converge."
                                                     : outcome.sol.error));
    progress(99, "post-processing");
    cryo::PlateSimResult result =
        finalizeResult(input, grid, outcome.sol, outcome.robin, loadedCellPower, contactTracks,
                       appliedPower, droppedPower, wettedArea, faceArea, warnings, outcome.Tsat);
    // E4/P3 M2: level-from-charge readouts — present IFF the input carried
    // flooded.chargeInverse (mirrors the result.channels presence rule; the M1
    // user-set-level path never sets outcome.charge, keeping P2 results byte-identical).
    if (outcome.charge.has_value()) result.flooded = outcome.charge;
    // D-V4-8: stash the accepted solve's CHF feasibility for the solve-for orchestrator (NOT
    // serialized — the M1 flooded goldens stay byte-frozen; mirror of index.ts stashFloodedChf).
    result.solveForFloodedChf = cryo::PlateSimResult::SolveForFloodedChf{outcome.chfEvaluable, outcome.chfRatio};
    // E8/γ (D-E8γ-3, review engine MAJOR-1): flooded now supports a meshed slab. Flooded carries no
    // base provenance of its own, so an active slab CREATES the standalone e8-ihs block (the E0-base
    // shape) — present-IFF-ihsBlock-active on this path too. Absent ⇒ byte-identical. Mirror of index.ts.
    if (ihsActive && !result.provenance.has_value()) {
      cryo::ResultProvenance prov;
      prov.backend = cryo::Backend::Native;
      prov.precisionF64 = true;
      prov.deterministicByte = true;
      prov.engineVersion = cryo::E8_IHS_ENGINE_VERSION;
      prov.audits = {{cryo::AuditLevel::Cg, static_cast<int>(outcome.sol.iterations),
                      static_cast<int>(input.maxIterations.value_or(5000)),
                      std::isfinite(outcome.sol.residual) ? outcome.sol.residual : 0.0, outcome.sol.ok}};
      result.provenance = prov;
    }
    progress(100, "done");
    return result;
  }

  // --- E7β single-phase (waterblock) branch + E1 coupled-channels branch ---------------------
  if (input.channels.has_value()) {
    // Exhaustive phase dispatch guard (review contracts#2): a future ChannelPhase must be handled
    // here, or this switch fails to compile (no default; -Werror=switch — the wettedMode precedent
    // at :247), so ζ 'supercritical' fails CLOSED instead of silently taking the two-phase branch.
    // Mirror of the web assertNever guard (plate/index.ts).
    const cryo::ChannelPhase phase = input.channels->phase.value_or(cryo::ChannelPhase::TwoPhase);
    switch (phase) {
      case cryo::ChannelPhase::SinglePhase:
      case cryo::ChannelPhase::TwoPhase:
      case cryo::ChannelPhase::Supercritical:
        break;
    }
    // E7β: channels.phase == singlePhase + a LiquidPropTable ⇒ the sensible march (boiling closure
    // never reached). Absent/twoPhase falls to the E1 branch (byte-identical). Mirror of index.ts.
    if (phase == cryo::ChannelPhase::SinglePhase) {
      if (liquidTable.has_value()) {
        SinglePhaseCoupleArgs spargs;
        spargs.input = input;
        spargs.grid = grid;
        spargs.table = *liquidTable;
        spargs.neumann = neumann;
        spargs.appliedPower = appliedPower;
        spargs.backend = be;
        if (onProgress) spargs.onProgress = onProgress;
        const SinglePhaseCoupleOutcome outcome = runSinglePhaseChannels(spargs);
        if (outcome.ok) {
          for (const auto& w : outcome.warnings) warnings.push_back(w);
          // BLOCKER-1 analogue (integration β+γ): TEC does not compose with the E7β single-phase
          // march yet — the third deferred composition beside E1/E4 (D-E7-14 rev.). Emit a critical
          // TEC_UNSUPPORTED_MODE per rect (never silent); no tecStages; finalizeResult gets no
          // tecColdByRect (plain-anchored contactSources). The fatal-sp fall-through to E0 below
          // legitimately runs the full TEC solve. Mirror of index.ts.
          for (const TecTrack& t : tecTracks)
            warnings.push_back(tecUnsupportedMode(t.rect->label, "single-phase channels (E7β)"));
          if (outcome.sol.excludedSolidCells > 0) {
            warnings.push_back(
                W("ISOLATED_SOLID", WarningSeverity::Warning, "Isolated solid island(s) excluded."));
            appliedPower -= outcome.sol.excludedPower;
            droppedPower += outcome.sol.excludedPower;
          }
          if (!outcome.sol.ok)
            warnings.push_back(W("NO_CONVERGENCE", WarningSeverity::Critical,
                                 outcome.sol.error.empty() ? "Conduction solve did not converge."
                                                           : outcome.sol.error));
          cryo::PlateSimResult result = finalizeResult(
              input, grid, outcome.sol, outcome.robin, loadedCellPower, contactTracks, appliedPower,
              droppedPower, outcome.wettedArea, faceArea, warnings,
              // Rjc against the coolant inlet temperature (the meaningful single-phase reference).
              input.channels->inletTemperature);
          progress(100, "done");
          result.channels = outcome.channels;
          result.provenance = outcome.provenance;
          stampIhsProvenance(result);  // E8/α: slab on a coupled base rides ihsEngineVersion
          return result;
        }
        for (const auto& w : outcome.warnings) warnings.push_back(w);  // fatal → fall through to E0
      } else {
        warnings.push_back(spPropsRange(input.channels->refrigerant, "liquid-property table unavailable"));
      }
    } else if (phase == cryo::ChannelPhase::Supercritical) {
      // E7ζ supercritical (sCO2) branch (D-E7-25/27 — EXPERIMENTAL). A present scTable means the
      // caller's prep validated P > Pcrit AND built the dense CO2 table ⇒ the Jackson march. A
      // null scTable ⇒ the prep already emitted the honest cause (SC_SUBCRITICAL_PRESSURE refusal
      // or SC_PROPS_RANGE build failure), so we fall through to the bare E0 result carrying
      // NEITHER e7-sc provenance NOR SC_EXPERIMENTAL. Mirror of runPlateSim (index.ts).
      if (scTable.has_value()) {
        SupercriticalCoupleArgs scargs;
        scargs.input = input;
        scargs.grid = grid;
        scargs.table = *scTable;
        scargs.neumann = neumann;
        scargs.appliedPower = appliedPower;
        scargs.backend = be;
        if (onProgress) scargs.onProgress = onProgress;
        const SupercriticalCoupleOutcome outcome = runSupercriticalChannels(scargs);
        if (outcome.ok) {
          for (const auto& w : outcome.warnings) warnings.push_back(w);
          // BLOCKER-1 analogue (integration ζ): TEC does not compose with the E7ζ supercritical
          // march yet — the fourth deferred composition beside E1/sp/E4 (D-E7-14 rev.). Emit a
          // critical TEC_UNSUPPORTED_MODE per rect (never silent); no tecStages; finalizeResult
          // gets no tecColdByRect (plain-anchored contactSources). The fatal-sc fall-through to E0
          // below legitimately runs the full TEC solve. Mirror of index.ts.
          for (const TecTrack& t : tecTracks)
            warnings.push_back(tecUnsupportedMode(t.rect->label, "supercritical channels (E7ζ)"));
          if (outcome.sol.excludedSolidCells > 0) {
            warnings.push_back(
                W("ISOLATED_SOLID", WarningSeverity::Warning, "Isolated solid island(s) excluded."));
            appliedPower -= outcome.sol.excludedPower;
            droppedPower += outcome.sol.excludedPower;
          }
          if (!outcome.sol.ok)
            warnings.push_back(W("NO_CONVERGENCE", WarningSeverity::Critical,
                                 outcome.sol.error.empty() ? "Conduction solve did not converge."
                                                           : outcome.sol.error));
          cryo::PlateSimResult result = finalizeResult(
              input, grid, outcome.sol, outcome.robin, loadedCellPower, contactTracks, appliedPower,
              droppedPower, outcome.wettedArea, faceArea, warnings,
              // Rjc against the coolant inlet temperature (the meaningful supercritical reference).
              input.channels->inletTemperature);
          progress(100, "done");
          result.channels = outcome.channels;
          result.provenance = outcome.provenance;
          stampIhsProvenance(result);  // E8/α: slab on a coupled base rides ihsEngineVersion
          return result;
        }
        for (const auto& w : outcome.warnings) warnings.push_back(w);  // fatal → fall through to E0
      }
    } else if (table.has_value()) {
      CoupleArgs cargs;
      cargs.input = input;
      cargs.grid = grid;
      cargs.table = *table;
      cargs.neumann = neumann;
      cargs.appliedPower = appliedPower;
      cargs.backend = be;
      if (onProgress) cargs.onProgress = onProgress;
      const CoupleOutcome outcome = runCoupledChannels(cargs);
      if (outcome.ok) {
        for (const auto& w : outcome.warnings) warnings.push_back(w);
        // BLOCKER 1 (γ-review): TEC does not compose with E1 coupled channels yet — rects ride
        // their plain die power. Emit a critical TEC_UNSUPPORTED_MODE per rect (the E1-SUCCESS path
        // defers; the fatal-E1 fall-through to E0 below legitimately runs the full TEC solve).
        // Mirror of index.ts; finalizeResult gets no tecColdByRect (plain-anchored contactSources).
        for (const TecTrack& t : tecTracks) warnings.push_back(tecUnsupportedMode(t.rect->label, "coupled channels (E1)"));
        // Isolated-solid reconciliation, identical to the E0/flooded branches:
        // couple.cpp owns its own conduction solves and returns outcome.sol with
        // the excluded-island accounting but never adjusts the caller's applied
        // power (mirrors plate/index.ts E1 fix; keeps Qin/Rjc/totalPower honest).
        if (outcome.sol.excludedSolidCells > 0) {
          warnings.push_back(
              W("ISOLATED_SOLID", WarningSeverity::Warning, "Isolated solid island(s) excluded."));
          appliedPower -= outcome.sol.excludedPower;
          droppedPower += outcome.sol.excludedPower;
        }
        if (!outcome.sol.ok)
          warnings.push_back(W("NO_CONVERGENCE", WarningSeverity::Critical,
                               outcome.sol.error.empty() ? "Conduction solve did not converge."
                                                         : outcome.sol.error));
        cryo::PlateSimResult result =
            finalizeResult(input, grid, outcome.sol, outcome.robin, loadedCellPower,
                           contactTracks, appliedPower, droppedPower, outcome.wettedArea,
                           faceArea, warnings);
        progress(100, "done");
        result.channels = outcome.channels;
        result.provenance = outcome.provenance;
        stampIhsProvenance(result);  // E8/α: slab on the E1 coupled base rides ihsEngineVersion
        return result;
      }
      for (const auto& w : outcome.warnings) warnings.push_back(w);  // fatal E1 → fall through to E0
    } else {
      warnings.push_back(W("CHANNEL_TABLE_MISSING", WarningSeverity::Critical,
                           "Per-channel simulation requested but no saturation table — uniform-h fallback."));
    }
  }

  // --- E0 uniform-h solve (TEC composes here via the DIRECT affine solve, D-E7-20) -----------
  cc::ConductionSolution sol;
  bool haveTecStages = false;
  std::vector<cryo::TecStageResult> tecStages;
  std::map<const cryo::HeatSourceRect*, double> tecColdByRect;
  std::optional<cryo::ResultProvenance> tecProvenanceBlock;
  if (!tecTracks.empty()) {
    progress(30, "solving conduction (TEC direct affine solve)");
    TecE0Args targs;
    targs.grid = grid;
    targs.k = input.material.k;
    targs.robin = robin;
    targs.Tcoolant = input.Tcoolant;
    targs.tolerance = input.tolerance;
    targs.maxIterations = input.maxIterations;
    targs.nonTecNeumann = nonTecNeumann;
    targs.tecTracks = tecTracks;
    targs.backend = be;
    const TecOutcome outcome = runTecE0(targs);
    sol = outcome.sol;
    for (const auto& w : outcome.warnings) warnings.push_back(w);
    haveTecStages = outcome.hasStages;
    if (outcome.hasStages) tecStages = outcome.stages;
    tecColdByRect = outcome.coldByRect;
    tecProvenanceBlock = outcome.provenance;
    // The plate rejects Qh (die power + electrical), not the die power — use the Qh-based applied
    // power for the energy balance / Rjc / totalPower (the load loop accumulated Q_die).
    appliedPower = outcome.appliedPower;
  } else {
    progress(30, "solving conduction (CG)");
    cc::ConductionProblem problem;
    problem.nx = grid.nx;
    problem.ny = grid.ny;
    problem.nz = grid.nz;
    problem.dx = grid.dx;
    problem.solid = grid.solid;
    problem.k = input.material.k;
    problem.robin = robin;
    problem.neumann = neumann;
    problem.tolerance = input.tolerance.value_or(1e-6);
    problem.maxIterations = input.maxIterations.value_or(5000);
    sol = be->solve(problem);
  }

  if (sol.excludedSolidCells > 0) {
    warnings.push_back(W("ISOLATED_SOLID", WarningSeverity::Warning, "Isolated solid island(s) excluded."));
    appliedPower -= sol.excludedPower;
    droppedPower += sol.excludedPower;
  }
  if (!sol.ok)
    warnings.push_back(W("NO_CONVERGENCE", WarningSeverity::Critical,
                         sol.error.empty() ? "Conduction solve did not converge." : sol.error));

  progress(99, "post-processing");
  cryo::PlateSimResult result =
      finalizeResult(input, grid, sol, robin, loadedCellPower, contactTracks, appliedPower,
                     droppedPower, wettedArea, faceArea, warnings, std::nullopt,
                     tecTracks.empty() ? nullptr : &tecColdByRect);
  // E7γ: present IFF a TEC solve produced valid stages (post-assigned; absent on runaway). TEC
  // provenance is present-IFF-tec.
  if (haveTecStages) result.tecStages = std::move(tecStages);
  if (tecProvenanceBlock.has_value()) result.provenance = tecProvenanceBlock;
  // E8/α (D-E8-4, rev. review engine MAJOR-1): on the plain E0 base an active IHS slab CREATES
  // the provenance block with engineVersion = E8_IHS_ENGINE_VERSION and NO ihsEngineVersion (the
  // α-golden standalone shape). When TEC-on-E0 already owns the block (above), the IHS version
  // rides the ihsEngineVersion sub-field instead. Mirror of index.ts.
  if (ihsActive && !result.provenance.has_value()) {
    cryo::ResultProvenance prov;
    prov.backend = cryo::Backend::Native;
    prov.precisionF64 = true;
    prov.deterministicByte = true;
    prov.engineVersion = cryo::E8_IHS_ENGINE_VERSION;
    prov.audits = {{cryo::AuditLevel::Cg, static_cast<int>(sol.iterations),
                    static_cast<int>(input.maxIterations.value_or(5000)),
                    std::isfinite(sol.residual) ? sol.residual : 0.0, sol.ok}};
    result.provenance = prov;
  } else {
    stampIhsProvenance(result);  // TEC-on-E0: the TEC block keeps engineVersion, IHS rides the sub-field
  }
  progress(100, "done");
  return result;
}

// --------------------------------------------------------------------------------------------
// E5γ (D-E5-6): solve-for-power orchestrator — 1:1 mirror of the web wrapper (index.ts).
// --------------------------------------------------------------------------------------------

// Fixed root-find policy (D-E5-6) — never adaptive, no wall clock, no randomness.
constexpr double kSolveForDefaultHiW = 100;
constexpr double kSolveForPowerCapW = 1e6;
constexpr double kSolveForIntervalRel = 1e-4;
constexpr double kSolveForIntervalAbsW = 1e-4;
constexpr int kSolveForMaxBisections = 40;

// Measure the designated source's junction temperature from a FORWARD result. A junction-bearing
// rect (lumped R″ or on-slab) reads the α decoration's own label-matched
// contactSources.junctionTempPeak — the FULL-PRECISION f64 PEAK objective (D-V4-1), bit-equal to
// what the returned result reports, with the D-E7-13 TEC cold-side anchoring already applied by
// the decoration. A rect WITHOUT a decoration entry: R″ = 0 (D-E5-6, a base-temperature limit)
// and the objective is the rect's PEAK base temperature (v0.4 gate review MAJOR-1) recomputed
// from the PUBLISHED f32 field (the ≤ 1e-5 K publish rounding is documented and identical in
// both engines), or the label-matched tecStages Tc for a usable-`tec` rect. A failed/empty
// forward result yields NaN, which the orchestrator maps to SOLVEFOR_NOT_CONVERGED. Mirror of
// measureJunction (index.ts).
double measureJunction(const cryo::PlateSimResult& r, const cryo::HeatSourceRect& rect) {
  // E8/α (D-E8-7 / D-E5-6 addendum): junction-bearing ⇔ lumped R″ present OR on-slab (meshed) —
  // both produce a label-matched contactSources entry whose junctionTemp is the full-precision f64
  // objective. Matching by the ENTRY (not by contactResistance) keeps a meshed source (tim splits
  // only) from silently reverting to the base-temperature limit (plan-review B2). Mirror of index.ts.
  if (r.contactSources.has_value()) {
    for (const cryo::ContactSourceResult& e : *r.contactSources) {
      // D-V4-1: the objective is the PEAK junction T (the UI limit is "Max junction temperature");
      // pre-V4 this fed the MEAN-anchored junctionTemp (the reported bug). Mirror of index.ts.
      if (e.label == rect.label) return e.junctionTempPeak;
    }
  }
  // R″-absent designated source: Tj ≡ the anchor (the R″ = 0 flux term vanishes, D-E5-6). This is a
  // BASE-temperature limit (no die stack) — and per the v0.4 gate review (lens 1 MAJOR-1 + lens 2
  // concurrence) it is PEAK-anchored: a mean-anchored bare-base limit under the "Max junction
  // temperature" label would be the D-V4-1 bug class in the one path the fix did not touch. Peak is
  // read from the PUBLISHED f32 field over the same loaded cells (max-over-finite, the finalizeResult
  // TbasePeak seam: -inf seed, n == 0 ⇒ NaN). Affine unchanged (bare single source: uniform P = 0
  // field ⇒ peak affine; multi-source bare already bisects). Mirror of index.ts.
  if (rect.tec.has_value() && tecSpecUsable(*rect.tec) && r.tecStages.has_value()) {
    for (const cryo::TecStageResult& s : *r.tecStages) {
      if (s.label == rect.label) return s.Tc;
    }
  }
  cc::GridView gv{r.grid.nx, r.grid.ny, r.grid.nz, r.grid.dx, &r.solid};
  const std::vector<int64_t> cells =
      cc::findLoadedCells(gv, cc::LoadRect{rect.x, rect.y, rect.w, rect.d});
  double maxT = -std::numeric_limits<double>::infinity();
  int64_t n = 0;
  for (int64_t cell : cells) {
    const double v = static_cast<double>(r.T[static_cast<std::size_t>(cell)]);
    if (std::isfinite(v)) {
      if (v > maxT) maxT = v;
      n++;
    }
  }
  return n > 0 ? maxT : qnan();
}

// D-V4-8: pool-boiling FEASIBILITY for solve-for-power (mirror of index.ts). A candidate power is
// infeasible when the pool burns out even under the junction limit — floodedPool: chfRatio ≥ 1;
// nucleatePool bath: peakWallSuperheat > the per-fluid film-boiling ceiling. Both monotone in power.
enum class PoolBurnout { None, Chf, FilmBoiling };
// The pool-boiling burnout kind for this input (None ⇒ non-pool ⇒ Tj-only, no bindingConstraint).
// STATIC / input-determined — pool modes never take the affine path. Mirror of poolBurnoutKind (index.ts).
PoolBurnout poolBurnoutKind(const cryo::PlateSimInput& input) {
  if (input.wettedMode == cryo::WettedMode::FloodedPool) return PoolBurnout::Chf;
  if (input.wettedMode == cryo::WettedMode::Bath && input.bath.has_value() &&
      input.bath->family == cryo::BathFamily::NucleatePool)
    return PoolBurnout::FilmBoiling;
  return PoolBurnout::None;
}
// `over` ⇒ infeasible (burnt out); `evaluable` ⇒ the bound could be computed (false ⇒ solve-for warns
// SOLVEFOR_BURNOUT_UNBOUNDED and stays Tj-only). IDENTICAL expressions to measureBurnout (index.ts).
struct BurnoutState {
  bool over{false};
  bool evaluable{false};
};
BurnoutState measureBurnout(const cryo::PlateSimResult& r, const cryo::PlateSimInput& input,
                            PoolBurnout kind) {
  if (kind == PoolBurnout::Chf) {
    if (!r.solveForFloodedChf.has_value() || !r.solveForFloodedChf->evaluable ||
        !std::isfinite(r.solveForFloodedChf->ratio))
      return {false, false};
    return {r.solveForFloodedChf->ratio >= 1.0, true};
  }
  // FilmBoiling (nucleatePool bath): the same peakWallSuperheat > per-fluid ceiling BATH_FILM_BOILING_RISK uses.
  if (!r.bath.has_value() || !r.bath->peakWallSuperheat.has_value() ||
      !std::isfinite(*r.bath->peakWallSuperheat))
    return {false, false};
  const std::string fluid = input.bath.has_value() ? input.bath->fluid : std::string();
  const double ceilingK = bathFilmBoilingSuperheatK(fluid, BATH_FILM_BOILING_SUPERHEAT_K);
  return {*r.bath->peakWallSuperheat > ceilingK, true};
}

}  // namespace

cryo::PlateSimResult simulatePlate(
    const cryo::PlateSimInput& input, const std::optional<cryo::SatTable>& table,
    cc::ConductionBackend* backend,
    const std::function<void(std::optional<double>, const std::string&)>& onProgress,
    const std::optional<cryo::LiquidPropTable>& liquidTable,
    const std::optional<cryo::SupercriticalPropTable>& scTable) {
  if (!input.solveFor.has_value())
    return simulatePlateForward(input, table, backend, onProgress, liquidTable, scTable);
  const cryo::SolveForSpec& spec = *input.solveFor;

  // --- designation validation: the label must match EXACTLY ONE source (mirror index.ts) ----
  std::vector<std::size_t> matches;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i) {
    const auto& label = input.load.sources[i].label;
    if (label.has_value() && *label == spec.label) matches.push_back(i);
  }
  if (matches.size() != 1 || !std::isfinite(spec.maxJunctionTemp)) {
    cryo::PlateSimResult result =
        simulatePlateForward(input, table, backend, onProgress, liquidTable, scTable);
    result.warnings.push_back(W(
        "SOLVEFOR_BAD_SOURCE", WarningSeverity::Critical,
        !std::isfinite(spec.maxJunctionTemp)
            ? "solveFor is invalid: maxJunctionTemp must be finite — solved forward at the input powers."
            : "solveFor label must match exactly one heat source — solved forward at the input powers."));
    return result;
  }
  const std::size_t index = matches[0];
  const cryo::HeatSourceRect& rect = input.load.sources[index];
  const double Tlimit = spec.maxJunctionTemp;

  // --- mode classification (STATIC, input-determined — D-E5-6 / D-V4-1; mirror index.ts) -----
  bool anyUsableTec = false;
  for (const cryo::HeatSourceRect& r : input.load.sources)
    anyUsableTec = anyUsableTec || (r.tec.has_value() && tecSpecUsable(*r.tec));
  const bool pureE0 = (input.wettedMode == cryo::WettedMode::InternalChannels ||
                       input.wettedMode == cryo::WettedMode::AllExceptBase) &&
                      !input.channels.has_value() && !anyUsableTec;
  // D-V4-1: the PEAK objective makes the affine two-probe EXACT only when the designated rect is the
  // sole heat entering the plate at P = 0 (no other powered source, no ambient gradient) ⇒ the P = 0
  // field is uniformly Tcoolant, the argmax cell is P-invariant, and the peak is affine. Multi-source
  // / ambient-gradient inputs take the exact bisection (a convex-secant overshoot would otherwise
  // report converged while exceeding the limit). STATIC conditions — identical both engines, no
  // runtime tolerance boundary. Mirror of index.ts.
  bool otherPoweredSource = false;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i)
    if (i != index && input.load.sources[i].power > 0.0) otherPoweredSource = true;
  const bool ambientGradient = input.hAmbient.has_value() && *input.hAmbient > 0.0;
  const bool affineExact = pureE0 && !otherPoweredSource && !ambientGradient;
  const std::string method = affineExact ? "affine" : "bisection";

  // D-V4-8: the pool-boiling burnout kind (None ⇒ non-pool ⇒ Tj-only, no bindingConstraint). STATIC
  // / input-determined (identical both engines) — pool modes never take the affine path.
  const PoolBurnout poolKind = poolBurnoutKind(input);

  // One working copy; probes mutate only the designated rect's power (the forward solve never
  // mutates its input). Probe solves run with NO progress; only the final solve reports it.
  cryo::PlateSimInput work = input;
  int solves = 0;
  // A probe's junction objective + pool-burnout state (`over` ⇒ burnt out; `evaluable` ⇒ the burnout
  // bound could be computed). Non-pool probes are { over=false, evaluable=true }. Mirror of index.ts.
  struct Probe {
    double Tj{0};
    bool over{false};
    bool evaluable{true};
  };
  const auto probe = [&](double power) -> Probe {
    work.load.sources[index].power = power;
    const cryo::PlateSimResult r =
        simulatePlateForward(work, table, backend, {}, liquidTable, scTable);
    solves++;
    const double Tj = measureJunction(r, work.load.sources[index]);
    if (poolKind == PoolBurnout::None) return {Tj, false, true};
    const BurnoutState b = measureBurnout(r, input, poolKind);
    return {Tj, b.over, b.evaluable};
  };
  // feasible(P) = (Tj ≤ L) ∧ (below burnout). Bracketing keeps the strict Tj<L boundary the pre-V4.2
  // Tj-only path used, AND-ing !over, so every non-pool (over===false) path is byte-identical.
  const auto bracketFeasible = [&](const Probe& p) { return p.Tj < Tlimit && !p.over; };
  // For a pool mode `bindingConstraint` is classified from the FINAL infeasible upper bracket:
  // junction over ⇒ "junction", else the pool-burnout kind. junction-first tie-break (mirror index.ts).
  const auto classify = [&](const Probe& hiP) -> std::optional<std::string> {
    if (poolKind == PoolBurnout::None) return std::nullopt;
    if (hiP.Tj > Tlimit) return std::string("junction");
    return std::string(poolKind == PoolBurnout::Chf ? "chf" : "filmBoiling");
  };

  // Final verification forward solve at `power` — the RETURNED result (warnings ride through). D-V4-8:
  // `bindingConstraint` is post-assigned (present-IFF a pool mode ran); an inevaluable pool burnout
  // bound (all-invalid σ) appends SOLVEFOR_BURNOUT_UNBOUNDED so the Tj-only fallback is never silent.
  const auto finish = [&](double power, bool converged, const std::optional<SimWarning>& extra,
                          const std::optional<std::string>& bindingConstraint) -> cryo::PlateSimResult {
    work.load.sources[index].power = power;
    cryo::PlateSimResult r =
        simulatePlateForward(work, table, backend, onProgress, liquidTable, scTable);
    solves++;
    const double achieved = measureJunction(r, work.load.sources[index]);
    // The burnout bound was requested (pool mode) but could not be evaluated at the returned solve
    // (qCHF non-finite / nothing submerged): the reported allowable is Tj-only — say so.
    if (poolKind != PoolBurnout::None && std::isfinite(achieved) &&
        !measureBurnout(r, input, poolKind).evaluable) {
      r.warnings.push_back(W("SOLVEFOR_BURNOUT_UNBOUNDED", WarningSeverity::Warning,
                             "solveFor: the pool-boiling burnout bound could not be evaluated "
                             "(critical heat flux unavailable at the pool state) — the allowable "
                             "power is limited by the junction temperature ONLY."));
    }
    if (extra.has_value()) r.warnings.push_back(*extra);
    cryo::SolveForResult sfr;
    sfr.label = spec.label;
    sfr.method = method;
    sfr.solves = solves;
    sfr.converged = converged;
    // Finite-guarded post-assigns (D-E7-21: the golden canonicalizer throws on non-finite).
    if (std::isfinite(power)) sfr.allowablePower = power;
    if (std::isfinite(achieved)) sfr.achievedJunctionTemp = achieved;
    // Present-IFF a pool mode ran solve-for (the presence rule — non-pool solve-for stays byte-frozen).
    if (bindingConstraint.has_value()) sfr.bindingConstraint = *bindingConstraint;
    r.solveForResult = std::move(sfr);
    return r;
  };

  // Degenerate designation (non-finite probe / slope): forward at the INPUT powers.
  const auto notConverged = [&](const std::string& why) -> cryo::PlateSimResult {
    cryo::PlateSimResult r =
        simulatePlateForward(input, table, backend, onProgress, liquidTable, scTable);
    solves++;
    r.warnings.push_back(W("SOLVEFOR_NOT_CONVERGED", WarningSeverity::Warning,
                           "solveFor could not determine an allowable power (" + why +
                               ") — solved forward at the input powers instead."));
    cryo::SolveForResult sfr;
    sfr.label = spec.label;
    sfr.method = method;
    sfr.solves = solves;
    sfr.converged = false;
    r.solveForResult = std::move(sfr);
    return r;
  };

  const auto unreachable = [&]() -> cryo::PlateSimResult {
    return finish(0, true,
                  W("SOLVEFOR_LIMIT_UNREACHABLE", WarningSeverity::Warning,
                    "solveFor: the junction limit is below the zero-power junction temperature "
                    "— no positive power satisfies it; the allowable power is 0 W."),
                  // The junction limit itself is unreachable ⇒ the junction binds (pool modes only).
                  poolKind == PoolBurnout::None ? std::optional<std::string>{} : std::optional<std::string>("junction"));
  };

  // --- shared leading probe at P = 0 (mirror index.ts) ---------------------------------------
  // A NON-finite zero-probe does NOT fail the solve on the bisection path: a closure-driven
  // mode whose h scales with q″ (the bath's nucleate pool) has no Robin anchor at exactly 0 W
  // and legitimately cannot solve there — feasibility at 0 stays UNKNOWN and the bracketing
  // below detects unreachability as "no probe was ever feasible" instead.
  const Probe t0 = probe(0);
  const bool zeroKnown = std::isfinite(t0.Tj);
  if (zeroKnown && t0.Tj > Tlimit) return unreachable();

  if (method == "affine") {
    // The pure-E0 forward is well-posed at 0 W (the uniform-h Robin set always anchors), so a
    // non-finite zero probe here is a genuine degeneracy (dropped/excluded designated rect).
    if (!zeroKnown) return notConverged("the zero-power junction temperature is not finite");
    // Two probes + superposition (fact #5): Tj(P) is affine on the pure-E0 path.
    const double P1 = rect.power > 0 ? rect.power : kSolveForDefaultHiW;
    const Probe t1 = probe(P1);
    if (!std::isfinite(t1.Tj)) return notConverged("a probe junction temperature is not finite");
    const double slope = (t1.Tj - t0.Tj) / (P1 - 0);
    if (!std::isfinite(slope) || slope <= 0)
      return notConverged("the junction temperature does not increase with power");
    const double pStar = (Tlimit - t0.Tj) / slope;
    if (!std::isfinite(pStar)) return notConverged("the closed-form power is not finite");
    if (pStar > kSolveForPowerCapW) {
      // Review NOTE-2 (γ adversarial review): the SAME over-range semantics as the bisection
      // bracket cap — an over-range limit reports the cap as a LOWER BOUND, not converged,
      // instead of a physically absurd "converged" closed-form power. Mirror of index.ts.
      return finish(kSolveForPowerCapW, false,
                    W("SOLVEFOR_NOT_CONVERGED", WarningSeverity::Warning,
                      "solveFor: the closed-form allowable power exceeds the bracketing cap — "
                      "the reported allowable power is a lower bound."),
                    std::nullopt);  // affine is pure-E0 (non-pool) — no bindingConstraint
    }
    return finish(pStar, true, std::nullopt, std::nullopt);
  }

  // --- generic deterministic bisection (every non-pure-E0 path; mirror index.ts) -------------
  double lo = 0;                // invariant once loFeasible: feasible(lo) (Tj ≤ Tlimit ∧ below burnout)
  bool loFeasible = zeroKnown;  // zeroKnown ⇒ Tj(0) ≤ Tlimit ∧ (0 W never burns out) — feasible
  // Review NOTE-3 (γ adversarial review): the initial bracket is clamped to the cap so the
  // 1e6 W invariant holds even when the authored power exceeds it (and the cap-reached
  // NOT_CONVERGED message stays accurate — it reports the cap, never the authored power).
  double hi = std::min(rect.power > 0 ? rect.power : kSolveForDefaultHiW, kSolveForPowerCapW);
  Probe th = probe(hi);
  if (!std::isfinite(th.Tj)) return notConverged("a probe junction temperature is not finite");
  while (bracketFeasible(th) && hi < kSolveForPowerCapW) {
    lo = hi;
    loFeasible = true;
    hi = std::min(hi * 2, kSolveForPowerCapW);
    th = probe(hi);
    if (!std::isfinite(th.Tj)) return notConverged("a probe junction temperature is not finite");
  }
  if (bracketFeasible(th)) {
    // Even the 1e6 W cap stays feasible: report the cap as a LOWER BOUND, not converged.
    return finish(hi, false,
                  W("SOLVEFOR_NOT_CONVERGED", WarningSeverity::Warning,
                    "solveFor: the junction limit is not reached even at the bracketing cap — "
                    "the reported allowable power is a lower bound."),
                  // Feasible all the way to the cap ⇒ nothing bound within range; junction was the target.
                  poolKind == PoolBurnout::None ? std::optional<std::string>{} : std::optional<std::string>("junction"));
  }
  // Bracketed: feasible(lo) and infeasible(hi). Retain the infeasible upper probe for the
  // bindingConstraint classification (no extra solve). Pure interval bisection; termination SOLELY
  // on the interval width (count-stable across engines — no function-value early exit).
  Probe hiProbe = th;
  int iter = 0;
  const auto width = [&]() { return std::max(kSolveForIntervalRel * hi, kSolveForIntervalAbsW); };
  while (hi - lo > width() && iter < kSolveForMaxBisections) {
    const double mid = 0.5 * (lo + hi);
    const Probe tm = probe(mid);
    if (!std::isfinite(tm.Tj)) return notConverged("a probe junction temperature is not finite");
    if (tm.Tj <= Tlimit && !tm.over) {
      lo = mid;
      loFeasible = true;
    } else {
      hi = mid;
      hiProbe = tm;
    }
    iter++;
  }
  if (!loFeasible) {
    // lo never left 0 and Tj(0) was unknowable (the zero-flux closure refusal above): no probe
    // above 0 W ever met the limit — the allowable power is 0, the definite infimum answer.
    return finish(0, true,
                  W("SOLVEFOR_LIMIT_UNREACHABLE", WarningSeverity::Warning,
                    "solveFor: no probed power above 0 W keeps the junction under the limit — "
                    "no positive power satisfies it; the allowable power is 0 W."),
                  classify(hiProbe));
  }
  if (hi - lo > width()) {
    // Unreachable with the fixed policy (<= 34 halvings from the 1e6 W cap to the 1e-4 W
    // floor) — kept as a hard determinism guard.
    return finish(lo, false,
                  W("SOLVEFOR_NOT_CONVERGED", WarningSeverity::Warning,
                    "solveFor: the bisection iteration cap was reached; the reported allowable "
                    "power is the best feasible iterate."),
                  classify(hiProbe));
  }
  // P* = lo, the FEASIBLE side: the returned solve satisfies BOTH the limit and the burnout bound.
  return finish(lo, true, std::nullopt, classify(hiProbe));
}

}  // namespace cryo::plate
