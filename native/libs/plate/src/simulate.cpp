// ============================================================================================
// simulate.cpp — 1:1 port of runPlateSim + finalizeResult from src/engine/plate/index.ts. See
// simulate.hpp. Warning codes/severities carried verbatim (goldens gate the order-normalized
// multiset); message text is report-only.
// ============================================================================================
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/adaptive_plate.hpp"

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
#include "cryo/plate/solve_for.hpp"  // D-V5-1: kSolveFor* + measureJunction/poolBurnoutKind/measureBurnout (single-sourced)
#include "cryo/plate/voxelize.hpp"          // voxelize, VoxelGrid
#include "faces.hpp"  // cryo::conduction::{GridView, LoadRect, WettedMode, classifyVoids, collectBoundaryFaces, findLoadedCells}
#include "flooded.hpp"  // runFloodedPool, floodedSourceMissing, floodedTableMissing (E4/P2)
#include "simulate_prep.hpp"  // E9/α (D-E9-8): shared prep + finalize, factored (pure code motion)
#include "tec.hpp"  // E7γ TEC: runTecE0 (E0 direct solve) + TecFold (folded bath seam)

namespace cryo::plate {

namespace {

namespace cc = cryo::conduction;
using cryo::SimWarning;
using cryo::WarningSeverity;

// E9/α (D-E9-8): the per-solve prep (guards → voxelize → IHS → classify → faces → E0 Robin →
// loads), finalizeResult, and their helpers moved VERBATIM to simulate_prep.hpp so the
// transient orchestrator (transient.cpp) shares them without forking the pipeline. The
// using-declarations keep every remaining call site textually unchanged (byte-identical
// forward path — the plate goldens gate it).
using simprep::ContactTrack;
using simprep::MeshedContact;
using simprep::PreparedPlate;
using simprep::W;
using simprep::emptyResult;
using simprep::finalizeResult;
using simprep::gridResult;
using simprep::preparePlate;
using simprep::qnan;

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
    const std::optional<cryo::SupercriticalPropTable>& scTable,
    const std::function<bool()>& cancelled,
    ThinFeatureMeasurementCache* thinFeatureCache) {
  if (input.discretization && input.discretization->mode == cryo::DiscretizationMode::Adaptive)
    return simulateAdaptivePlate(input, table, onProgress, liquidTable, scTable, cancelled, backend,
                                 thinFeatureCache);
  const auto progress = [&](double pct, const std::string& note) {
    if (onProgress) onProgress(std::optional<double>(pct), note);
  };

  // E9/α (D-E9-8): the whole prep block (guards → voxelize → IHS augment → classify voids →
  // boundary faces → E0 uniform-h Robin → heat loads) moved VERBATIM to simulate_prep.hpp
  // (preparePlate) so transient.cpp shares it. The bindings below keep every remaining call
  // site textually unchanged — the forward path is byte-identical (plate goldens gate it).
  PreparedPlate prep = preparePlate(input, table, progress, thinFeatureCache, {}, cancelled);
  if (prep.refusal.has_value()) return std::move(*prep.refusal);
  std::vector<SimWarning> warnings = std::move(prep.warnings);

  const VoxelGrid& grid = prep.grid();
  const bool ihsActive = prep.ihsActive;
  const int64_t addedLayers = prep.addedLayers;
  // E18 2A.7: the couples' port-resolve layers, from the rule the native port check shares.
  const ChannelPortLayers portLayers =
      channelPortLayers(prep.bodiesActive, addedLayers, prep.vox.grid.nz);
  const bool isBath = prep.isBath;
  const std::vector<uint8_t>& cls = prep.cls;
  const cc::BoundaryFaces& faces = prep.faces;
  const double faceArea = prep.faceArea;
  const double wettedArea = prep.wettedArea;
  const std::vector<cc::RobinFace>& robin = prep.robin;
  const std::vector<cc::NeumannSource>& neumann = prep.neumann;
  const std::map<int64_t, double>& loadedCellPower = prep.loadedCellPower;
  const std::vector<ContactTrack>& contactTracks = prep.contactTracks;
  const std::vector<TecTrack>& tecTracks = prep.tecTracks;
  const std::vector<cc::NeumannSource>& nonTecNeumann = prep.nonTecNeumann;
  double appliedPower = prep.appliedPower;
  double droppedPower = prep.droppedPower;
  // E14 (D-E14-11): realized per-placement footprints, present-IFF-PLACED. nullptr on every
  // pre-E14 design (no rect carries a non-default face) ⇒ no new result block, byte-identical.
  const std::vector<cryo::LoadPlacementResult>* placements =
      prep.loadPlacements.empty() ? nullptr : &prep.loadPlacements;

  // E8/α (D-E8-4, review engine MAJOR-1): stamp e8-ihs present-IFF-ihsBlock-active on EVERY
  // solved path. When another block owns the top level (bath/E1/sp/sc, or TEC-on-E0), the IHS
  // version rides the ihsEngineVersion sub-field (the D-E7-15 tecEngineVersion precedent); the
  // plain-E0 standalone creation below stays byte-identical. Mirror of index.ts stampIhsProvenance.
  const auto stampIhsProvenance = [ihsActive](cryo::PlateSimResult& result) {
    if (ihsActive && result.provenance.has_value()) {
      result.provenance->ihsEngineVersion = cryo::E8_IHS_ENGINE_VERSION;
    }
  };

  // Conduction engine: caller-supplied, else a fresh CPU-f64 backend (shared for E0/E1/E4).
  std::unique_ptr<cc::ConductionBackend> owned;
  cc::ConductionBackend* be = backend;
  if (be == nullptr) {
    owned = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    be = owned.get();
  }
  // E19 no-cap: release retained backend state only if it is in the way, and hand the backend
  // the headroom this admitted run leaves (no budget ⇒ none).
  simprep::applyHostHeadroom(input, prep, *be);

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
                       haveTecStages ? &bathTecCold : nullptr, nullptr, placements);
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
    progress(100, kDoneProgressNote);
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
                       appliedPower, droppedPower, wettedArea, faceArea, warnings, outcome.Tsat,
                       nullptr, nullptr, placements);
    // E4/P3 M2: level-from-charge readouts — present IFF the input carried
    // flooded.chargeInverse (mirrors the result.channels presence rule; the M1
    // user-set-level path never sets outcome.charge, keeping P2 results byte-identical).
    if (outcome.charge.has_value()) result.flooded = outcome.charge;
    // D-V4-8: stash the accepted solve's CHF feasibility for the solve-for orchestrator (NOT
    // serialized — the M1 flooded goldens stay byte-frozen; mirror of index.ts stashFloodedChf).
    // E12: the jet diagnostics ride the SAME stash, next to chfEvaluable — `chfRatio` is now the
    // EFFECTIVE-CHF ratio (jet-multiplied inside the footprint), which is exactly what makes the
    // solve-for CHF-margin resolution exit inherit the jet ceiling with zero code change.
    result.solveForFloodedChf = cryo::PlateSimResult::SolveForFloodedChf{
        outcome.chfEvaluable, outcome.chfRatio, outcome.jetChfApplied, outcome.jetChfMultiplier,
        outcome.jetChfCapped, outcome.jetChfFloored};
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
    progress(100, kDoneProgressNote);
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
        std::optional<TecFold> channelTec;
        if (!tecTracks.empty()) channelTec.emplace(tecTracks, nonTecNeumann, 1.0);
        SinglePhaseCoupleArgs spargs;
        spargs.input = input;
        spargs.grid = grid;
        spargs.table = *liquidTable;
        spargs.neumann = neumann;
        spargs.appliedPower = appliedPower;
        spargs.backend = be;
        if (channelTec) {
          spargs.tecFold = &*channelTec;
          spargs.cancelled = cancelled;
        }
        // The orchestrator re-collects faces after sealing ports. Keep the prep's
        // directional exclusion there too, including the ambient Robin set.
        spargs.loadFaceMask = prep.loadFaceMask.empty() ? nullptr : &prep.loadFaceMask;
        // E14/M0 (D-E13-21): the body trio, fed ONLY when bodies were actually placed. The gate is
        // `bodiesActive`, NOT `addedLayers > 0`: an IHS slab also augments the grid, and the
        // coupled orchestrators have always run it at baseLayers = 0 — feeding them the IHS
        // addedLayers would MOVE a shipped population. Bodies refuse alongside an IHS slab
        // (simulate_prep.hpp), so under `bodiesActive` addedLayers is purely the body augment.
        if (prep.bodiesActive) {
          spargs.addedLayers = portLayers.addedLayers;  // E18 2A.7: channelPortLayers
          spargs.cellK = prep.cellK;
          spargs.interfaces = prep.interfaceFaces;
          // E14/M4: the original plate's upper bound, passed whenever bodies are placed. A
          // component grid can carry room-air rows above the plate even when that component
          // later dropped (SOURCE_BODY_OVERLAP); every other body grid ends at the plate top,
          // where the bound equals nz and the port seal and leak scan are the shipped ones.
          spargs.plateTopLayer = portLayers.plateTopLayer;
        }
        if (onProgress) spargs.onProgress = onProgress;
        SinglePhaseCoupleOutcome outcome = runSinglePhaseChannels(spargs);
        for (const auto& w : outcome.warnings) warnings.push_back(w);
        if (outcome.ok) {
          appliedPower = outcome.appliedPower;
          if (channelTec && prep.anyFaceLoad) {
            std::size_t stage = 0;
            for (std::size_t i = 0; i < prep.loadTracks.size(); ++i) {
              if (!prep.loadTracks[i].rect->tec) continue;
              auto& placement = prep.loadPlacements[i];
              placement.appliedPower = outcome.depositedStageWatts[stage++];
              placement.fluxDensity = placement.appliedPower / placement.landedArea;
            }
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
          cryo::PlateSimResult result = finalizeResult(
              input, grid, outcome.sol, outcome.robin, loadedCellPower, contactTracks, appliedPower,
              droppedPower, outcome.wettedArea, faceArea, warnings,
              // Rjc against the coolant inlet temperature (the meaningful single-phase reference).
              input.channels->inletTemperature,
              channelTec ? &outcome.coldByRect : nullptr, &prep.bodyTracks,
              // E14 INTEGRATION (M0 × M1 × M2): M1 wired `placements` to the plain-E0 site only,
              // on the then-true reasoning that "regions live on bodies, which every other mode
              // refuses" — M0 lifted exactly that refusal. A region on a body under channels now
              // returns through THIS site, so the readout must ride it too. Empty ⇒ nullptr ⇒
              // absent, so the byte freeze is untouched.
              placements);
          progress(100, kDoneProgressNote);
          result.channels = outcome.channels;
          result.provenance = outcome.provenance;
          if (channelTec) result.tecStages = std::move(outcome.tecStages);
          stampIhsProvenance(result);  // E8/α: slab on a coupled base rides ihsEngineVersion
          return result;
        }
        if (channelTec) {
          const std::string msg = warnings.empty() ? "The water-cooled TEC solve failed." : warnings.back().message;
          return gridResult(grid, std::move(warnings), msg);
        }
      } else {
        if (!tecTracks.empty()) {
          const std::string msg = "An active water-cooled TEC requires a single-phase liquid-property table.";
          warnings.push_back(W("SP_PROPS_RANGE", WarningSeverity::Critical, msg));
          return gridResult(grid, std::move(warnings), msg);
        }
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
        scargs.loadFaceMask = prep.loadFaceMask.empty() ? nullptr : &prep.loadFaceMask;
        if (prep.bodiesActive) {  // E14/M0 (D-E13-21) — see the single-phase branch above.
          scargs.addedLayers = portLayers.addedLayers;  // E18 2A.7: channelPortLayers
          scargs.cellK = prep.cellK;
          scargs.interfaces = prep.interfaceFaces;
          scargs.plateTopLayer = portLayers.plateTopLayer;
        }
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
              input.channels->inletTemperature,
              nullptr, &prep.bodyTracks,  // E14/M0 (D-E13-21 breakage 3) — empty ⇒ no block.
              placements);  // E14 INTEGRATION — see the single-phase site above.
          progress(100, kDoneProgressNote);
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
      cargs.loadFaceMask = prep.loadFaceMask.empty() ? nullptr : &prep.loadFaceMask;
      if (prep.bodiesActive) {  // E14/M0 (D-E13-21) — see the single-phase branch above.
        cargs.addedLayers = portLayers.addedLayers;  // E18 2A.7: channelPortLayers
        cargs.cellK = prep.cellK;
        cargs.interfaces = prep.interfaceFaces;
        cargs.plateTopLayer = portLayers.plateTopLayer;
      }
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
                           faceArea, warnings, std::nullopt, nullptr,
                           // E14/M0 (D-E13-21 breakage 3) — empty bodyTracks ⇒ no block.
                           &prep.bodyTracks,
                           placements);  // E14 INTEGRATION — see the single-phase site above.
        progress(100, kDoneProgressNote);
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
    progress(30, kSingleSolveProgressNote);
    cc::ConductionProblem problem;
    problem.nx = grid.nx;
    problem.ny = grid.ny;
    problem.nz = grid.nz;
    problem.dx = grid.dx;
    problem.solid = cc::freezeMask(std::vector<std::uint8_t>(grid.solid));
    problem.k = input.material.k;
    // E13/P1 (D-E13-6/7): per-body materials + in-matrix interfaces ride the per-face operator
    // (prep builds them only when a body carries a material or an interface applies); both absent
    // ⇒ the scalar path, byte-identical.
    problem.cellK = prep.cellK;
    problem.interfaces = prep.interfaceFaces;
    problem.robin = robin;
    problem.neumann = neumann;
    problem.tolerance = input.tolerance.value_or(1e-6);
    problem.maxIterations = input.maxIterations.value_or(5000);
    // R2 (2026-08-15, native-0.1.4): honor the v0.7 cross-solve warm start on the E0 uniform-h
    // branch too — the flooded.cpp consumption pattern verbatim (length is the whole geometry
    // guard; a wrong-length field is ignored, never refused; non-finite entries fall back to
    // the constant guess PER CELL inside assembly). warmStart is runtime-only and set ONLY by
    // the solve-for controllers (the plate-local orchestrator below and libs/coupled), so every
    // plain forward solve keeps the ABSENT ⇒ byte-identical contract (types.hpp). NATIVE-ONLY:
    // the web plate controller stays cold (2026-08-04 open-core policy — no mirror).
    if (input.warmStart.has_value() &&
        input.warmStart->T.size() ==
            static_cast<std::size_t>(grid.nx * grid.ny * grid.nz)) {
      problem.initialT = cc::freezeField(std::vector<double>(input.warmStart->T));
    }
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
                     tecTracks.empty() ? nullptr : &tecColdByRect,
                     // E13/P0: body readouts ride the plain-E0 base only (prep refuses bodies
                     // elsewhere); an empty track list keeps the result byte-identical.
                     prep.bodyTracks.empty() ? nullptr : &prep.bodyTracks,
                     // E14 (D-E14-11): per-placement footprints — region rows (M1) and
                     // face-load rect rows (M2) in the one block. Empty ⇒ no result key ⇒
                     // byte-identical.
                     placements);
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
  progress(100, kDoneProgressNote);
  return result;
}

// --------------------------------------------------------------------------------------------
// E5γ (D-E5-6): solve-for-power orchestrator — 1:1 mirror of the web wrapper (index.ts).
// --------------------------------------------------------------------------------------------

// D-V5-1: the fixed root-find policy constants (kSolveFor*) + the solve-for FEASIBILITY helpers
// (measureJunction / poolBurnoutKind / measureBurnout + the PoolBurnout enum / BurnoutState struct)
// were lifted VERBATIM to cryo/plate/solve_for.hpp so the v0.5 coupled module (libs/coupled) reuses
// the SAME numeric policy — see the include at the top of this file. simulate.cpp keeps calling them
// unqualified (it is in namespace cryo::plate); the definitions live in src/solve_for.cpp. PURE
// refactor — byte-identical forward + solve-for results (the plate goldens + plate::system gate it).

}  // namespace

ChannelPortLayers channelPortLayers(bool bodiesActive, std::int64_t addedLayers,
                                    std::int64_t plateGridNz) {
  ChannelPortLayers out;
  if (!bodiesActive) return out;
  out.addedLayers = addedLayers;
  out.plateTopLayer = addedLayers + plateGridNz;
  return out;
}

std::optional<cryo::PlateSimResult> plateDiscretizationRefusal(const cryo::PlateSimInput& input) {
  return simprep::discretizationRefusal(input);
}

std::optional<cryo::PlateSimResult> hostMemoryStageARefusal(const cryo::PlateSimInput& input) {
  std::vector<cryo::SimWarning> warnings;
  return simprep::memoryStageARefusal(input, simprep::AdmissionExtras{}, warnings);
}

cryo::PlateSimResult simulatePlate(
    const cryo::PlateSimInput& input, const std::optional<cryo::SatTable>& table,
    cc::ConductionBackend* backend,
    const std::function<void(std::optional<double>, const std::string&)>& onProgress,
    const std::optional<cryo::LiquidPropTable>& liquidTable,
    const std::optional<cryo::SupercriticalPropTable>& scTable,
    const std::function<bool()>& cancelled,
    ThinFeatureMeasurementCache* thinFeatureCache) {
  if (auto refusal = plateDiscretizationRefusal(input)) return std::move(*refusal);
  if (!input.solveFor.has_value())
    return simulatePlateForward(input, table, backend, onProgress, liquidTable, scTable, cancelled,
                                thinFeatureCache);
  const cryo::SolveForSpec& spec = *input.solveFor;
  // Step 2C.5b (spec 2C's risks table): every probe, the verification replay and any fallback
  // forward solve below prepare the same mesh, so they share one thin-feature measurement — the
  // caller's cache when it passed one (a cycle-coupled search), else this controller's own.
  ThinFeatureMeasurementCache ownThinFeatures;
  ThinFeatureMeasurementCache* const thin =
      thinFeatureCache != nullptr ? thinFeatureCache : &ownThinFeatures;

  // --- designation validation: the label must match EXACTLY ONE source (mirror index.ts) ----
  std::vector<std::size_t> matches;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i) {
    const auto& label = input.load.sources[i].label;
    if (label.has_value() && *label == spec.label) matches.push_back(i);
  }
  if (matches.size() != 1 || !std::isfinite(spec.maxJunctionTemp)) {
    cryo::PlateSimResult result =
        simulatePlateForward(input, table, backend, onProgress, liquidTable, scTable, cancelled, thin);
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
  const bool adaptive = input.discretization && input.discretization->mode == cryo::DiscretizationMode::Adaptive;
  const bool affineExact = pureE0 && !otherPoweredSource && !ambientGradient && !adaptive;
  const std::string method = affineExact ? "affine" : "bisection";

  // D-V4-8: the pool-boiling burnout kind (None ⇒ non-pool ⇒ Tj-only, no bindingConstraint). STATIC
  // / input-determined (identical both engines) — pool modes never take the affine path.
  const PoolBurnout poolKind = poolBurnoutKind(input);

  // One working copy; probes mutate only the designated rect's power (the forward solve never
  // mutates its input). Probe solves run with NO progress; only the final solve reports it.
  cryo::PlateSimInput work = input;
  // R2 hardening: the controller OWNS work.warmStart from here on. No production caller passes
  // warmStart together with solveFor (warmStart is runtime-only, assembled by the solve-for
  // orchestrators themselves), but a hypothetical one would otherwise leak its stale field
  // into every pool-mode probe and into the pre-warmField probes, while notConverged() —
  // which replays the pristine `input` — would NOT see it. Clearing at entry closes that
  // asymmetry: probes/finish start from a field this controller captured or nothing.
  work.warmStart.reset();
  int solves = 0;
  // R2 (2026-08-15, native-0.1.4) — PROBE warm start, the coupled controller's v0.7 idiom
  // (libs/coupled/src/coupled.cpp keepWarm): each probe starts from the MOST RECENT solved
  // field (f32 published T widened to f64 — the PlateWarmStart "approximate by design"
  // contract), captured after every probe with no assumption about probe order or count (the
  // R1 probe-reduction arc composes freely). Consumed by the E0 uniform-h branch; ignored by
  // bath/TEC/E1/sp/sc (they own their internal warm chains). An EMPTY-shaped refusal result
  // leaves the previous field in place — a guess is never worse for being one probe stale
  // (the full-length all-NaN refusal shape is covered below keepWarm). NATIVE-ONLY divergence
  // from the web twin (index.ts probes stay cold; 2026-08-04 open-core policy).
  //
  // NON-POOL PROBES ONLY (measured 2026-08-15; RE-MEASURED 2026-08-17 post-CHF-exit, decision
  // rule branch (ii) — the scoping STAYS): a warm-started FLOODED probe changes which Picard
  // iterate clears the closure's 0.05 K wall tolerance, so the probe's Tj/chfRatio move at the
  // closure's own resolution and the apparent CHF crossing displaces ~1.2e-3 relative. The
  // junction signal now has its absorber (tjResolved, R1/C4 — the armed rig held its band warm:
  // 5.07e-4 rel power, dTj 6.1e-3 K) and the burnout signal has one too (chfResolved,
  // native-0.3.0) — but the CHF exit lands `lo`-side, so a warm-displaced verdict at the probe
  // adjacent to the crossing flips one late bracket move and the landing then FREEZES a full
  // exit quantum (~kSolveForChfResolutionRel/slope ≈ 4.3e-3 rel) away from the cold landing:
  // measured warm vs the regenerated r1150 gate, 367.1875 vs 365.625 W = +4.27e-3 rel, an 8.5×
  // breach of the 5e-4 gate (the synthetic CHF rig reproduces it: +4.26e-3). No resolution-band
  // constant absorbs a POWER-equality gate under a lo-side landing — widening the band widens
  // the quantum, narrowing it below the closure displacement revives the noise-bisection — so
  // un-scoping would need a side-independent landing (ratio-interpolated crossing: CHF-margin
  // interpolation, deprioritized) or a ratio-metric gate. Pool probes stay COLD; the exit still
  // pays cold (17 → 11 / 18 → 13 probes on the committed CHF rigs). The pool paths were never
  // the profiled bottleneck (the cold-probe fingerprint is the E0 branch); the production
  // flooded solve-for route is the coupled module, which owns its own warm start.
  //
  // keepWarm's empty-T guard covers the EMPTY-shaped refusals (emptyResult); the OTHER refusal
  // shape — gridResult's full-length all-NaN field — is deliberately allowed through: an
  // all-NaN warm start is harmless because assembly overlays initialT per cell only where the
  // entry is finite (assemble.cpp), so it degrades to the cold constant guess, and the next
  // successful probe overwrites it.
  std::optional<std::vector<double>> warmField;
  const auto keepWarm = [&](const cryo::PlateSimResult& r) {
    if (!r.T.empty()) warmField = std::vector<double>(r.T.begin(), r.T.end());
  };
  const bool warmStartProbes = (poolKind == PoolBurnout::None);
  // A probe's junction objective + pool-burnout state (`over` ⇒ burnt out; `evaluable` ⇒ the burnout
  // bound could be computed; `chfRatio` = the SAME stashed ratio the `over` verdict was decided from,
  // NaN off the Chf path — the CHF-resolution exit's signal). Non-pool probes are
  // { over=false, evaluable=true }. Mirror of solveFor.ts.
  struct Probe {
    double Tj{0};
    bool over{false};
    bool evaluable{true};
    double chfRatio{std::numeric_limits<double>::quiet_NaN()};
  };
  const bool waterTecSearch = input.channels && input.channels->phase == ChannelPhase::SinglePhase &&
      std::any_of(input.load.sources.begin(), input.load.sources.end(),
                  [](const HeatSourceRect& s) { return s.tec.has_value(); });
  std::string waterTecProbeError;
  const auto probe = [&](double power) -> Probe {
    work.load.sources[index].power = power;
    // R2: non-pool probes warm-start; the probe's own field then seeds the next one (keepWarm).
    if (warmStartProbes && warmField.has_value())
      work.warmStart = cryo::PlateWarmStart{*warmField};
    const cryo::PlateSimResult r =
        simulatePlateForward(work, table, backend, {}, liquidTable, scTable, cancelled, thin);
    solves++;
    if (waterTecSearch && !r.ok) waterTecProbeError = r.error.value_or("coupled TEC and channel solve failed");
    if (warmStartProbes) keepWarm(r);  // pool probes never consume it — skip the copy too
    const double Tj = measureJunction(r, work.load.sources[index]);
    if (poolKind == PoolBurnout::None) return {Tj, false, true};
    const BurnoutState b = measureBurnout(r, input, poolKind);
    return {Tj, b.over, b.evaluable, b.chfRatio};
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
    // R2: the verification replay stays COLD — the returned result must remain byte-identical
    // to a plain user-runnable forward solve at the found power (the strong-equivalence
    // contract, solvefor_test checkForwardEquivalence; warmStart is runtime-only, so a user
    // re-running forward cannot supply one). This deliberately diverges from the coupled
    // controller's loField replay (coupled.cpp finish), which has no such equivalence gate.
    work.warmStart.reset();
    cryo::PlateSimResult r =
        simulatePlateForward(work, table, backend, onProgress, liquidTable, scTable, cancelled, thin);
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
    if (waterTecSearch && (!r.ok || !std::isfinite(achieved))) {
      sfr.converged = false;
      r.solveForResult = std::move(sfr);
      r.warnings.push_back(W("SOLVEFOR_NOT_CONVERGED", WarningSeverity::Warning,
                             "The final coupled TEC and channel run could not verify an allowable power."));
      return r;
    }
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
        simulatePlateForward(input, table, backend, onProgress, liquidTable, scTable, cancelled, thin);
    solves++;
    r.warnings.push_back(W("SOLVEFOR_NOT_CONVERGED", WarningSeverity::Warning,
                           "solveFor could not determine an allowable power (" +
                               (waterTecProbeError.empty() ? why : waterTecProbeError) +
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
  if (waterTecSearch && !zeroKnown) return notConverged("the zero-load TEC and channel run failed");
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
  // R1/C4: Tj AT `lo`, for the flooded tail's value-informed policy below (NaN when unknown —
  // the zero-flux closure refusal leaves Tj(0) unknowable). Follows every lo update.
  double loTj = zeroKnown ? t0.Tj : std::numeric_limits<double>::quiet_NaN();
  // CHF-resolution exit: the stashed chfRatio AT `lo` (NaN off the Chf path / when inevaluable).
  // Follows every lo update, exactly like loTj.
  double loRatio = t0.chfRatio;
  // Review NOTE-3 (γ adversarial review): the initial bracket is clamped to the cap so the
  // 1e6 W invariant holds even when the authored power exceeds it (and the cap-reached
  // NOT_CONVERGED message stays accurate — it reports the cap, never the authored power).
  double hi = std::min(rect.power > 0 ? rect.power : kSolveForDefaultHiW, kSolveForPowerCapW);
  Probe th = probe(hi);
  if (!std::isfinite(th.Tj)) return notConverged("a probe junction temperature is not finite");
  while (bracketFeasible(th) && hi < kSolveForPowerCapW) {
    lo = hi;
    loFeasible = true;
    loTj = th.Tj;
    loRatio = th.chfRatio;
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
  // bindingConstraint classification (no extra solve).
  //
  // R1/C4 (native-0.2.0, NATIVE-ONLY): the tail stays the pure width()-exit midpoint — count-
  // stable, signal-blind — for every path EXCEPT a floodedPool (Chf) bracket whose upper endpoint
  // is infeasible ON THE JUNCTION. There it ports the coupled module's two v0.7/0.7.2 lessons:
  //   * VALUE-INFORMED PROBES (guarded Illinois): Tj is near-affine in the designated power, so
  //     the false-position point through (lo, Tj(lo))–(hi, Tj(hi)) lands near the root while
  //     midpoint ignores both measurements it already paid for. The classic Illinois stale-
  //     endpoint halving keeps BOTH endpoints moving; the guard band clamps every interpolated
  //     probe to [lo + f·span, hi − f·span] (each removes ≥ 10 % of the bracket); and at most
  //     kSolveForMaxInterpStreak interpolated probes run before one midpoint is FORCED. The
  //     adversarial worst case is EXACTLY 2.31× pure bisection (an I,I,M cycle shrinks by
  //     ≥ 0.405 per 3 probes — see the constants' derivation in solve_for.hpp), which is why the
  //     ARMED path carries its own kSolveForMaxBisectionsValueInformed = 79 cap: under the shared
  //     40-probe cap an adversarially concave rig could have returned SOLVEFOR_NOT_CONVERGED
  //     where pre-C4 midpoint (≤ 34 probes on the default bracket) always converged.
  //   * A RESOLUTION EXIT (tjResolved): the flooded closure accepts a wall field once it moves
  //     less than W_TOL_K = 0.05 K (flooded.cpp), so once the bracket's Tj SPAN is inside
  //     kSolveForTjResolutionK both endpoints are the same operating point as far as the pool
  //     solve resolves — the measured pre-R1 fingerprint (the published field frozen from
  //     probe #7 while the tail kept halving toward a 1e-4-relative POWER width) was bisecting
  //     that noise. This is a CONVERGED exit: the landing is unchanged in kind (`lo`, the
  //     feasible side) and classify(hiProbe) necessarily reads 'junction' under the guard.
  //   Junction-signal brackets ONLY — an `over` upper endpoint's Tj is not the binding function
  //   (the coupled 0.7.2 tjResolved exclusion), so CHF-bound brackets keep the pure MIDPOINT
  //   probe policy (no CHF-margin interpolation — R1 deprioritized it on the C3 tightening
  //   evidence), and non-pool paths (E0/E1/bath) never enter the guarded branch. What CHF-bound
  //   brackets DID gain (2026-08-17, the recorded prerequisite from the pool warm-start negative
  //   result) is a TERMINATION of their own — chfResolved below, the burnout-signal analogue of
  //   tjResolved: once the bracket's stashed-chfRatio span is inside kSolveForChfResolutionRel
  //   (see solve_for.hpp for the measured + analytic derivation), both endpoints are the same
  //   operating point as far as the closure resolves its CHF margin, and `lo` is the honest
  //   CONVERGED landing. Unlike the Tj exit this one is BOTH-ENGINES (solveFor.ts carries the
  //   identical exit; the wasm-cpu oracle regenerated, native-0.3.0): it moves the landing of
  //   plate-flooded-solvefor-chf-r1150, whose native output is gated on the web oracle at 5e-4
  //   rel — the 0.7.x/coupled-0.8.x output-moving precedent, not revived mirror doctrine.
  //   DELIBERATELY ARMED (adversarial-review disposition): the σ-unavailable flooded degeneracy —
  //   measureBurnout {over:false, evaluable:false}, the SOLVEFOR_BURNOUT_UNBOUNDED path — arms the
  //   tail, because with the burnout bound unevaluable Tj IS the only signal and the search is
  //   Tj-only by declaration; its solve-for is therefore value-informed too (pinned in
  //   solvefor_test's sigma-unavailable case), not part of the byte-frozen set.
  // The verification replay stays COLD (the R2 strong-equivalence contract, RecordingBackend-
  // pinned). The VALUE-INFORMED half (Illinois + tjResolved) remains a NATIVE-ONLY divergence
  // from the web twin (2026-08-04 open-core policy; R1 ledger amendment); the CHF-resolution
  // exit is both-engines (see above). The pool-warm-start un-scoping this exit was the recorded
  // prerequisite for stays a separate, measured decision (the warmStartProbes scoping comment).
  Probe hiProbe = th;
  int iter = 0;
  const auto width = [&]() { return std::max(kSolveForIntervalRel * hi, kSolveForIntervalAbsW); };
  // Illinois working values: f = Tj − Tlimit per endpoint, HALVED on the stale side when the
  // other side updates twice consecutively (the classic anti-stall). tjResolved reads the RAW
  // endpoint temperatures (loTj / hiProbe.Tj), never the scaled working values.
  double fLo = loTj - Tlimit;  // NaN when Tj(lo) is unknown — the guard falls back to midpoint
  double fHi = th.Tj - Tlimit;
  int loStreak = 0;
  int hiStreak = 0;
  int interpStreak = 0;
  const bool valueInformed = poolKind == PoolBurnout::Chf;
  const auto tjResolved = [&]() -> bool {
    if (!valueInformed || hiProbe.over) return false;
    if (!(std::isfinite(loTj) && std::isfinite(hiProbe.Tj))) return false;
    if (!(hiProbe.Tj > Tlimit)) return false;  // not a junction-signal bracket
    return hiProbe.Tj - loTj < kSolveForTjResolutionK;
  };
  // The CHF-margin resolution exit (both engines; mirror of solveFor.ts chfResolved): fires only
  // on the population tjResolved refuses — a burnout-signal (`over`) bracket — once the span of
  // the STASHED chfRatio across the bracket is inside the closure's own margin resolution. The
  // ratios are the same values the `over` verdicts were decided from (measureBurnout's stash —
  // the jet-arc composition invariant), so `over(hi)` ⇒ ratio(hi) ≥ 1 and feasible `lo` ⇒
  // ratio(lo) < 1: the span is positive and the landing's ratio sits in (1 − band, 1). An
  // inevaluable endpoint (NaN — the SOLVEFOR_BURNOUT_UNBOUNDED degeneracy) falls through to the
  // width() rule. This is a CONVERGED exit landing `lo`, exactly the tjResolved semantics.
  const auto chfResolved = [&]() -> bool {
    if (poolKind != PoolBurnout::Chf || !hiProbe.over) return false;
    if (!(std::isfinite(loRatio) && std::isfinite(hiProbe.chfRatio))) return false;
    return hiProbe.chfRatio - loRatio < kSolveForChfResolutionRel;
  };
  const auto nextProbe = [&]() -> double {
    const double span = hi - lo;
    const double mid = 0.5 * (lo + hi);
    if (!valueInformed || hiProbe.over || interpStreak >= kSolveForMaxInterpStreak ||
        !(std::isfinite(fLo) && std::isfinite(fHi)) || !(fLo < 0.0) || !(fHi > 0.0)) {
      interpStreak = 0;
      return mid;
    }
    const double illinois = lo - (fLo * span) / (fHi - fLo);
    if (!std::isfinite(illinois)) {
      interpStreak = 0;
      return mid;
    }
    const double guard = kSolveForSecantGuardFraction * span;
    interpStreak++;
    return std::min(std::max(illinois, lo + guard), hi - guard);
  };
  // R1 remediation: the ARMED tail's proved worst case is 2.31× midpoint's, so it carries its own
  // cap (79 = ceil(2.31 · 34)); disarmed paths keep kSolveForMaxBisections verbatim. Byte-neutral
  // for every committed rig — realized tail iterations top out at 17.
  const int iterCap = valueInformed ? kSolveForMaxBisectionsValueInformed : kSolveForMaxBisections;
  while (hi - lo > width() && !tjResolved() && !chfResolved() && iter < iterCap) {
    const double mid = nextProbe();
    const Probe tm = probe(mid);
    if (!std::isfinite(tm.Tj)) return notConverged("a probe junction temperature is not finite");
    if (tm.Tj <= Tlimit && !tm.over) {
      lo = mid;
      loFeasible = true;
      loTj = tm.Tj;
      loRatio = tm.chfRatio;
      fLo = tm.Tj - Tlimit;
      loStreak++;
      hiStreak = 0;
      if (loStreak >= 2) fHi *= 0.5;  // Illinois: the hi endpoint is stale — halve its pull
    } else {
      hi = mid;
      hiProbe = tm;
      fHi = tm.Tj - Tlimit;
      hiStreak++;
      loStreak = 0;
      if (hiStreak >= 2) fLo *= 0.5;  // Illinois: the lo endpoint is stale — halve its pull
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
  if (hi - lo > width() && !tjResolved() && !chfResolved()) {
    // Kept as a hard determinism guard. UNREACHABLE on the disarmed paths (pure midpoint closes
    // the default bracket in <= 34 halvings from the 1e6 W cap to the 1e-4 W floor, under the
    // 40-probe cap) AND on the armed path (the guarded scheme's proved worst case is
    // ceil(2.31 * 34) = 79 probes, exactly its cap — see solve_for.hpp's derivation; the pre-
    // remediation shared 40-probe cap made this reachable on an adversarially concave armed rig,
    // which would have been a NEW NOT_CONVERGED class vs pre-C4). R1/C4: guarded by
    // !tjResolved() too, exactly the coupled pattern — a resolution-exit landing is CONVERGED,
    // not a give-up; !chfResolved() joins it for the same reason (the coupled pattern's
    // NOT_CONVERGED guard clause).
    return finish(lo, false,
                  W("SOLVEFOR_NOT_CONVERGED", WarningSeverity::Warning,
                    "solveFor: the bisection iteration cap was reached; the reported allowable "
                    "power is the best feasible iterate."),
                  classify(hiProbe));
  }
  // P* = lo, the FEASIBLE side: the returned solve satisfies BOTH the limit and the burnout bound —
  // reached because the POWER bracket closed (width()), the Tj span closed inside the flooded
  // closure's own resolution (tjResolved, R1/C4), or the chfRatio span closed inside the closure's
  // own CHF-margin resolution (chfResolved, both engines).
  return finish(lo, true, std::nullopt, classify(hiProbe));
}

}  // namespace cryo::plate
