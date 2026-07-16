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

// E5/α: rects that carry contactResistance, with their loaded cells — tracked per-rect
// ALONGSIDE the aggregate loadedCellPower dedup (D-E5-4; mirrors index.ts contactTracks).
struct ContactTrack {
  const cryo::HeatSourceRect* rect;
  std::vector<int64_t> cells;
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
      for (int64_t cell : t.cells) {
        const double v = sol.T[static_cast<std::size_t>(cell)];
        if (std::isfinite(v)) {
          sum += v;
          n++;
        }
      }
      const double TbaseSrc = n > 0 ? sum / static_cast<double>(n) : qnan();
      const double R = *t.rect->contactResistance;  // K·mm²/W, validated at load placement
      // E7γ (D-E7-13): a rect carrying `tec` anchors the junction on the TEC COLD side Tc, not the
      // plate-base TbaseSrc (the cells carry Qh ≈ the HOT side Th). Q_die = rect->power unchanged.
      double anchor = TbaseSrc;
      if (tecColdByRect != nullptr) {
        const auto it = tecColdByRect->find(t.rect);
        if (it != tecColdByRect->end()) anchor = it->second;
      }
      cryo::ContactSourceResult e;
      e.label = t.rect->label;
      e.TbaseAvg = anchor;
      e.appliedPower = t.rect->power;
      e.contactResistance = R;
      // (power / (w·d))·R″·1e-6 — kept as the same arithmetic expression as the web
      // source for exact FP parity; 1e-6 converts R″ mm²→m².
      e.junctionTemp = anchor + (t.rect->power / (t.rect->w * t.rect->d)) * R * 1e-6;
      cs.push_back(std::move(e));
    }
    r.contactSources = std::move(cs);
  }
  return r;
}

}  // namespace

cryo::PlateSimResult simulatePlate(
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
  const VoxelizeOutcome vox = voxelize(input.mesh, input.voxelSize);
  for (const auto& w : vox.warnings) warnings.push_back(w);
  if (!vox.ok) return emptyResult(vox.error, std::move(warnings));
  const VoxelGrid& grid = vox.grid;
  if (vox.solidCount == 0) {
    warnings.push_back(W("NO_SOLID_VOXELS", WarningSeverity::Critical, "No solid voxels."));
    return gridResult(grid, std::move(warnings), "No solid voxels");
  }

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
  const cc::BoundaryFaces faces = cc::collectBoundaryFaces(gv, cls, mode);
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
    if (rect.contactResistance.has_value()) {
      if (std::isfinite(*rect.contactResistance) && *rect.contactResistance >= 0) {
        contactTracks.push_back({&rect, cells});
      } else {
        warnings.push_back(W("BAD_CONTACT_RESISTANCE", WarningSeverity::Warning,
                             "Invalid contact resistance ignored (must be finite and >= 0)."));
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
  progress(100, "done");
  return result;
}

}  // namespace cryo::plate
