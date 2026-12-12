// ============================================================================================
// solver_thread.cpp — see solver_thread.hpp.
// ============================================================================================
#include "solver_thread.hpp"
#include "cryo/plate/adaptive_channels.hpp"  // E18 2B.5: prepareAdaptiveChannels (port verdict)
#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/adaptive_plate_transient.hpp"

#ifdef CRYO_HAVE_COOLPROP
#include "transient_pool_context.hpp"  // E9/β: the SHARED dynamic-pool run-context builder
#include "tec.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <new>  // std::bad_alloc (E19 no-cap)
#include <utility>

#include "crash_handler.hpp"  // solver-progress breadcrumb for crash reports

// bath_fluids.hpp is CoolProp-FREE (cryo_plate registry; libs/plate/src, reached via CMake — the
// plate_panel_model precedent). Included UNCONDITIONALLY: the doAuto needsPrep predicate consults
// bathFluidUsesTable on every build so a CoolProp-off dry-ice/Novec pot keeps its props-less solve.
#include "bath_fluids.hpp"
// E18 2F.5: the coolant table types and the CoolProp-free library/custom builders (cryo_coolant)
// behind the UI-thread property preview, in every configuration.
#include "cryo/coolant_table.hpp"

#ifdef CRYO_HAVE_COOLPROP
#include <cmath>  // std::isfinite, std::nan
#include "cryo/coupled/coupled.hpp"           // runCoupledPlate (v0.5 coupled solve-for-power — CoolProp lane)
#include "cryo/coupled/plate_loop.hpp"        // E13/P2: runPlateLoop (loops of plates — CoolProp lane)
#include "cryo/cycle/cycle.hpp"               // solveSystem (pulls cryo_cycle/cryo_props — CoolProp lane only)
#include "cryo/coolant_table.hpp"             // E15/M0: buildCoolantTable (the single-phase table builder)
#include "cryo/plate/channels/satTable.hpp"   // makeSatInterp / SatInterp / SatSample (COOLPROP-free)
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"
#include "cryo/plate/channels/supercritical/scTable.hpp"   // buildSupercriticalPropTable / ScPropsSource
#include "cryo/plate/channels/supercritical/warnings.hpp"  // scSubcriticalPressure / scPropsRange
#endif

namespace cryostudio {

namespace {
// E18 2B.5: the warning code solveAdaptiveChannels (adaptive_channels.cpp) gives a refusal of
// each status, so Prepare's port verdict carries the code the Adaptive run would refuse with.
const char* adaptiveChannelRefusalCode(cryo::plate::AdaptiveChannelStatus status) {
  using cryo::plate::AdaptiveChannelStatus;
  switch(status) {
    case AdaptiveChannelStatus::Cancelled: return "E16_CANCELLED";
    case AdaptiveChannelStatus::BudgetExceeded:
    case AdaptiveChannelStatus::AllocationFailed: return "E16_RESOURCE_LIMIT";
    case AdaptiveChannelStatus::Invalid: return "E16_PREPARATION_INVALID";
    case AdaptiveChannelStatus::Complete:
    case AdaptiveChannelStatus::UnsupportedTopology: break;
  }
  return "E16_ADAPTIVE_UNAVAILABLE";
}

std::optional<cryo::PlateSimResult> loopDiscretizationRefusal(const cryo::PlateLoopSpec& spec) {
  for (const auto& branch : spec.branches) for (const auto& station : branch.stations)
    if (auto refusal = cryo::plate::plateDiscretizationRefusal(station.input)) return refusal;
  return std::nullopt;
}
}  // namespace

// Geometry and assignment checks only: no property query or thermal solve.
cryo::app::PlatePreparationReport preparePlateReport(const cryo::PlateSimInput& input,
    const std::string& revision, const std::function<bool()>& cancelled) {
  using namespace cryo::app;
  PlatePreparationReport report; report.physicalRevision=revision;
  report.requestedMethod=PlateFieldMethod::Adaptive; report.completion=PlateSolveCompletion::Failed;
  if (!input.discretization || input.discretization->mode!=cryo::DiscretizationMode::Adaptive ||
      cryo::validateDiscretization(*input.discretization)) {
    PlatePreparationDiagnostic d; d.code="E16_DISCRETIZATION_INVALID";
    d.message="Prepare requires a valid explicit Adaptive policy.";
    d.physicalRevision=revision; d.severity=cryo::WarningSeverity::Critical;
    d.actions.push_back({PlateCorrectiveActionKind::ReviewBinding,{},{}});
    report.diagnostics.push_back(std::move(d)); return report;
  }
  auto prepared=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive,cancelled);
  for(const auto& source:prepared.preparationDiagnostics) {
    PlatePreparationDiagnostic d; d.code=source.code; d.message=source.message; d.severity=source.severity;
    d.physicalRevision=revision; d.entityId=source.entityId; d.patchId=source.patchId; d.worldLocation=source.worldLocation;
    for(const auto action:source.actions) {
      PlateCorrectiveActionKind kind=PlateCorrectiveActionKind::ReviewBinding;
      switch(action) {
        case cryo::plate::AdaptivePreparationAction::ReviewAssignment: kind=PlateCorrectiveActionKind::ReviewBinding; break;
        case cryo::plate::AdaptivePreparationAction::RepairGeometry: kind=PlateCorrectiveActionKind::RepairGeometry; break;
        case cryo::plate::AdaptivePreparationAction::RefineRegion: kind=PlateCorrectiveActionKind::RefineRegion; break;
        case cryo::plate::AdaptivePreparationAction::IncreaseBudget: kind=PlateCorrectiveActionKind::IncreaseCellBudget; break;
        case cryo::plate::AdaptivePreparationAction::SelectUniform: kind=PlateCorrectiveActionKind::SelectUniform; break;
        case cryo::plate::AdaptivePreparationAction::ReviewPhysics: kind=PlateCorrectiveActionKind::ReviewPhysicalModel; break;
      }
      d.actions.push_back({kind,source.entityId,source.patchId});
    }
    report.diagnostics.push_back(std::move(d));
  }
  if(cancelled && cancelled()) { report.completion=PlateSolveCompletion::Cancelled; return report; }
  if(!prepared.ok()) {
    if(report.diagnostics.empty() && prepared.refusal) for(const auto& warning:prepared.refusal->warnings) {
      PlatePreparationDiagnostic d; d.code=warning.code; d.message=warning.message; d.severity=warning.severity; d.physicalRevision=revision;
      report.diagnostics.push_back(std::move(d));
    }
    return report;
  }
  report.actualMethod=PlateFieldMethod::Adaptive;
  PlateMeshStatistics stats;
  stats.cells=prepared.partition ? prepared.partition->cells.size() : prepared.diffusion.mesh->cells.size();
  stats.solidCells=prepared.diffusion.mesh->cells.size();
  stats.minCellSize=prepared.geometryField->minCellSize; stats.maxCellSize=prepared.geometryField->maxCellSize;
  stats.estimatedDofs=prepared.estimatedDofs; report.mesh=stats;
  report.geometryPreview=prepared.geometryField;
  // E18 2B.5 (spec 2B "Validation"): the port verdict. With channels set, the Adaptive solve runs
  // solveAdaptiveChannels, whose first step is prepareAdaptiveChannels; Prepare runs that same
  // step here, after the geometry prepared, so a bad port is reported before Run. A refusal is
  // one Critical diagnostic with the engine's text and the code solveAdaptiveChannels gives the
  // same refusal, appended after the preparation diagnostics, and fails the report. The mesh
  // statistics and geometry preview stay: the geometry did prepare. Run is not blocked
  // (D-E18-3): the Adaptive run refuses with the same E16 code.
  if(input.channels) {
    const auto channels=cryo::plate::prepareAdaptiveChannels(prepared,cancelled);
    if(channels.status==cryo::plate::AdaptiveChannelStatus::Cancelled ||
       (cancelled && cancelled())) { report.completion=PlateSolveCompletion::Cancelled; return report; }
    if(!channels.ok()) {
      PlatePreparationDiagnostic d; d.code=adaptiveChannelRefusalCode(channels.status);
      d.message=channels.error; d.severity=cryo::WarningSeverity::Critical; d.physicalRevision=revision;
      report.diagnostics.push_back(std::move(d)); return report;
    }
  }
  report.completion=PlateSolveCompletion::Completed; return report;
}

void SolverThread::submitPlatePreparation(cryo::PlateSimInput input,
    cryo::app::EngineJobToken token, std::string revision) {
  {
    std::lock_guard<std::mutex> lk(m_);
    trackPlateTokenLocked(hasPreparationJob_ ? pendingPreparationToken_ : std::nullopt,token);
    pendingPreparationInput_=std::move(input); pendingPreparationToken_=token;
    pendingPreparationRevision_=std::move(revision); hasPreparationJob_=true;
    busy_.store(true,std::memory_order_release);
    publishProgress(std::nullopt,"preparing geometry and assignments",token,cryo::app::PlateBackendJobPhase::Preparing);
  }
  cv_.notify_one();
}
std::optional<SolverThread::PreparationDone> SolverThread::takePlatePreparationResult() {
  std::lock_guard<std::mutex> lk(m_);
  auto done=std::move(donePreparation_); donePreparation_.reset(); return done;
}

// -- E18 2F.5: the coolant property preview (both routes share the knot-0 extraction) ----------
namespace {
/// The preview span: the prep's minimum span (kSpMinSpanK below; static_assert'ed equal there).
/// Knot 0 sits at the span floor whatever the top, so the preview's knot 0 is the prep's.
constexpr double kCoolantPreviewSpanK = 10.0;

ui::CoolantPreview coolantPreviewShell(const cryo::CoolantFluidSpec& spec, double pressure,
                                       double anchorK) {
  ui::CoolantPreview out;
  out.fluid = spec;
  out.pressure = pressure;
  out.anchorK = anchorK;
  out.fluidName = cryo::coolantFluidName(spec);
  return out;
}

ui::CoolantPreview coolantPreviewUnavailable(const cryo::CoolantFluidSpec& spec, double pressure,
                                             double anchorK, std::string why) {
  ui::CoolantPreview out = coolantPreviewShell(spec, pressure, anchorK);
  out.unavailable = std::move(why);
  return out;
}

ui::CoolantPreview coolantPreviewFromBuild(const cryo::CoolantFluidSpec& spec, double pressure,
                                           double anchorK, cryo::CoolantTableBuild build) {
  ui::CoolantPreview out = coolantPreviewShell(spec, pressure, anchorK);
  out.rows = std::move(build.warnings);
  if (build.table.has_value() && !build.table->T.empty()) {
    const cryo::LiquidPropTable& t = *build.table;
    out.fluidName = t.fluid;
    out.knot = ui::CoolantPreviewKnot{t.T.front(), t.rho.front(), t.cp.front(), t.mu.front(),
                                      t.k.front()};
    out.freezeT = t.freezeT;
    if (build.domeless) out.ceilingT = t.Tsat;
  }
  return out;
}

bool coolantPreviewInputsFinite(double pressure, double anchorK) {
  return std::isfinite(pressure) && pressure > 0 && std::isfinite(anchorK) && anchorK > 0;
}
constexpr const char* kCoolantPreviewNotFinite =
    "Property preview needs a finite, positive loop pressure and anchor temperature.";
}  // namespace

std::optional<ui::CoolantPreview> previewCoolantWithoutProps(const cryo::CoolantFluidSpec& spec,
                                                             double pressure, double anchorK) {
  if (ui::coolantPreviewOnWorker(spec)) return std::nullopt;
  if (!coolantPreviewInputsFinite(pressure, anchorK)) {
    return coolantPreviewUnavailable(spec, pressure, anchorK, kCoolantPreviewNotFinite);
  }
  try {
    const double tHi = anchorK + kCoolantPreviewSpanK;
    return coolantPreviewFromBuild(
        spec, pressure, anchorK,
        spec.kind == cryo::CoolantFluidKind::Library
            ? cryo::buildLibraryCoolantTable(spec, pressure, anchorK, tHi)
            : cryo::buildCustomCoolantTable(spec, pressure, anchorK, tHi));
  } catch (const std::exception& e) {
    return coolantPreviewUnavailable(spec, pressure, anchorK,
                                     std::string("Property preview failed: ") + e.what());
  }
}

#ifdef CRYO_HAVE_COOLPROP
namespace {
// channelsPrep.ts RANGE_LO_FACTOR / RANGE_HI_FACTOR / DEFAULT_N.
constexpr double kRangeLoFactor = 0.4;
constexpr double kRangeHiFactor = 1.6;
constexpr int kSatTableKnots = 128;
// channelsPrep.ts CHANNEL_TABLE_MISSING.
const char* const kChannelTableMissing = "CHANNEL_TABLE_MISSING";
}  // namespace

// 1:1 port of channelsPrep.ts prepareChannelsRun (see solver_thread.hpp). NEVER throws.
ChannelsPrepResult prepareChannelsRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input) {
  ChannelsPrepResult out;
  if (!input.channels.has_value()) {  // TS: if (!channels) return { input, table: null, warnings: [] }
    out.input = input;
    return out;
  }
  const cryo::ChannelFlowSpec& channels = *input.channels;
  try {
    const double pLo = kRangeLoFactor * channels.inletPressure;
    const double pHi = kRangeHiFactor * channels.inletPressure;
    std::vector<cryo::SimWarning> warnings;
    // buildSatTable never throws for a property failure — it returns an EMPTY table (P empty) +
    // a critical warning, mirroring the TS `{ table: null }`. table.P.empty() ≡ TS `!table`.
    cryo::SatTable table =
        cryo::buildSatTable(props, channels.refrigerant, pLo, pHi, kSatTableKnots, warnings);
    if (table.P.empty()) {  // TS: if (!table) return { input, table: null, warnings }
      out.input = input;
      out.warnings = std::move(warnings);
      return out;
    }
    if (channels.inletQuality.has_value()) {  // resolve inletEnthalpy = hF + x·hfg on a COPY
      cryo::plate::SatInterp interp = cryo::plate::makeSatInterp(table);
      const cryo::plate::SatSample sample = interp.at(channels.inletPressure);
      const double x = std::min(1.0, std::max(0.0, *channels.inletQuality));
      const double h = sample.hF + x * sample.hfg;
      cryo::PlateSimInput copied = input;      // TS: { ...input, channels: { ...channels, ... } }
      copied.channels->inletEnthalpy = h;
      out.input = std::move(copied);
      out.table = std::move(table);
      out.warnings = std::move(warnings);
      return out;
    }
    out.input = input;
    out.table = std::move(table);
    out.warnings = std::move(warnings);
    return out;
  } catch (const std::exception& err) {  // TS catch: critical CHANNEL_TABLE_MISSING, solve as E0
    out.input = input;
    out.warnings.push_back({kChannelTableMissing, cryo::WarningSeverity::Critical,
                            std::string("prepareChannelsRun('") + channels.refrigerant +
                                "'): " + err.what()});
    return out;
  }
}

// 1:1 port of channelsPrep.ts prepareFloodedRun (E4/P2): builds the saturation table for
// `input.flooded` over the same relative pressure range (and 128-knot grid) the channels prep
// uses, centered on the pool pressure. NEVER throws.
//  - Not a floodedPool input (or `flooded` absent) ⇒ verbatim pass-through, no table, no
//    warnings. (A missing `flooded` on a floodedPool input is the engine's
//    FLOODED_SOURCE_MISSING case — diagnosed in simulatePlate, not here.)
//  - Table build failure ⇒ table nullopt + the builder's own warnings (same shape as
//    prepareChannelsRun); the engine dispatch turns a null table into a critical
//    FLOODED_TABLE_MISSING.
//  - Never mutates or copies the input (nothing to resolve — the pool spec is already in SI).
// File-local (the doAuto worker path is its only native caller); the web exports it from
// channelsPrep.ts for the engine.worker dispatch this mirrors.
ChannelsPrepResult prepareFloodedRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input) {
  ChannelsPrepResult out;
  if (input.wettedMode != cryo::WettedMode::FloodedPool || !input.flooded.has_value()) {
    out.input = input;  // TS: verbatim pass-through
    return out;
  }
  const cryo::FloodedPoolSpec& flooded = *input.flooded;
  try {
    const double pLo = kRangeLoFactor * flooded.pressure;
    const double pHi = kRangeHiFactor * flooded.pressure;
    std::vector<cryo::SimWarning> warnings;
    // buildSatTable returns an EMPTY table (P empty) + a critical warning on a property
    // failure, mirroring the TS `{ table: null }`. table.P.empty() ≡ TS `!table`.
    // D-E8γ-4: the flooded closure consumes NO transport column, so build in the 'eos' mode —
    // an EOS-only fluid (e.g. R1150) is unblocked; R134a etc. come out byte-identical. Mirror of
    // channelsPrep.ts prepareFloodedRun (channels/bath preps stay Full).
    cryo::SatTable table = cryo::buildSatTable(props, flooded.refrigerant, pLo, pHi, kSatTableKnots,
                                               warnings, cryo::SatTableColumns::Eos);
    out.input = input;
    if (!table.P.empty()) out.table = std::move(table);
    out.warnings = std::move(warnings);
    return out;
  } catch (const std::exception& err) {  // TS catch: critical CHANNEL_TABLE_MISSING
    out.input = input;
    out.warnings.push_back({kChannelTableMissing, cryo::WarningSeverity::Critical,
                            std::string("prepareFloodedRun('") + flooded.refrigerant +
                                "'): " + err.what()});
    return out;
  }
}

namespace {
// channelsPrep.ts BATH_DEFAULT_PRESSURE (D-E7-4, open atmosphere) — centers the pool SatTable
// when bath.pressure is absent; mirrors BATH_DEFAULT_PRESSURE in bath/couple.ts.
constexpr double kBathDefaultPressure = 101325;
}  // namespace

// 1:1 port of channelsPrep.ts prepareBathRun (see solver_thread.hpp). NEVER throws.
ChannelsPrepResult prepareBathRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input) {
  ChannelsPrepResult out;
  out.input = input;  // every branch passes the input through verbatim (never mutated)
  if (input.wettedMode != cryo::WettedMode::Bath || !input.bath.has_value()) {
    return out;  // TS: not a bath input ⇒ pass-through (BATH_SOURCE_MISSING is the engine's case)
  }
  const cryo::BathSpec& bath = *input.bath;
  if (bath.family != cryo::BathFamily::NucleatePool) {
    // naturalConvection: IPA liquid table (not CoolProp) — no SatTable to build here.
    return out;
  }
  if (cryo::plate::bathFluidUsesTable(bath.fluid)) {
    // E7ε: an embedded-table nucleatePool fluid (e.g. Novec 649) — the engine (simulate.cpp)
    // supplies the embedded BathSatTable, exactly as it supplies the IPA table for
    // naturalConvection. No CoolProp call here (its transport props are unavailable anyway).
    return out;
  }

  const double pressure = bath.pressure.value_or(kBathDefaultPressure);
  try {
    const double pLo = kRangeLoFactor * pressure;
    const double pHi = kRangeHiFactor * pressure;
    std::vector<cryo::SimWarning> warnings;
    // buildSatTable returns an EMPTY table (P empty) + a critical warning on a property failure,
    // mirroring the TS `{ table: null }` + the builder's own warnings riding through.
    cryo::SatTable table = cryo::buildSatTable(props, bath.fluid, pLo, pHi, kSatTableKnots, warnings);
    if (!table.P.empty()) out.table = std::move(table);
    out.warnings = std::move(warnings);
    return out;
  } catch (const std::exception& err) {  // TS catch: critical CHANNEL_TABLE_MISSING
    out.warnings.push_back({kChannelTableMissing, cryo::WarningSeverity::Critical,
                            std::string("prepareBathRun('") + bath.fluid + "'): " + err.what()});
    return out;
  }
}

namespace {
// channelsPrep.ts prepareSupercriticalRun RANGE policy constants (the worker band = the golden
// test's provenance-guarded band): tHi = max(Tin + 60, T(h_in + 1.5·ΣP/ṁ) + 100).
constexpr double kScRangeMargin = 1.5;
constexpr double kScWallAllowanceK = 100.0;
constexpr double kScMinSpanK = 60.0;

// channelsPrep.ts prepareSinglePhaseRun RANGE policy constants (SP_RANGE_MARGIN / SP_MIN_SPAN_K):
// tHi = Tin + max(10, 1.5·ΣP/(ṁ·cp(Tin))).
constexpr double kSpRangeMargin = 1.5;
constexpr double kSpMinSpanK = 10.0;
/// E15/M3 (D-E15-3/10): the fromCycle table floor sits this far BELOW the imposed-load estimate
/// of the coupled evaporating temperature (the closure's first iterates move T_e a few tenths of
/// a kelvin around the estimate; a chiller outlet that still undercuts the floor is disclosed as a
/// clamp and never counted as a fixed point). Fixed, data-deterministic.
constexpr double kFromCycleAnchorMarginK = 5.0;
/// E15/M3: when that margin reaches below the fluid's freezing point the floor is lifted to
/// freezeT + this (the estimate itself must still sit above freezeT, else the loop is frozen).
constexpr double kFromCycleFreezeLiftK = 0.5;
// liquidTable.ts buildLiquidPropTable constants (DEFAULT_N / TSAT_MARGIN_K / MIN_VALID_POINTS) now
// live in cryo/coolant_table.hpp (kCoolantTableN / kCoolantTsatMarginK / kCoolantMinValidPoints)
// beside the builder they parameterize (E15/M0).

// Native-only (E14/M4): the source-body watts the single-phase / supercritical table span counts
// in ΣP. A tagged component die carries ALL of its power as body power, so a design with a
// mesh-backed component body counts every body's finite positive watts (the plate_loop prep's
// rule below; regions only split it). Any other body is an analytic box, which v0.10.0 already
// solved under these channels with the rect-only span: it stays 0 here, so no shipped design's
// table moves (absent ⇒ byte-identical, no engine bump). Gated on `component`, NOT on `regions`:
// region-bearing box bodies shipped too.
double bodyPowerForTableSpan(const cryo::PlateSimInput& input) {
  const bool anyComponent =
      std::any_of(input.sourceBodies.begin(), input.sourceBodies.end(),
                  [](const cryo::SourceBodySpec& b) { return b.component.has_value(); });
  if (!anyComponent) return 0;
  double total = 0;
  for (const cryo::SourceBodySpec& b : input.sourceBodies)
    if (std::isfinite(b.power) && b.power > 0) total += b.power;
  return total;
}

// Only the table span uses this estimate. Duty and capacity always come from the coupled solve.
double tecElectricalAllowance(const cryo::HeatSourceRect& source, double inletK) {
  if (!source.tec || !cryo::plate::tecSpecUsable(*source.tec)) return 0.0;
  const auto& stage = *source.tec;
  const auto estimate = cryo::plate::tecColdSide(cryo::plate::deriveTecModule(stage),
      stage.current, source.power, std::max(inletK, stage.thRef));
  return std::isfinite(estimate.powerElec) ? std::max(0.0, estimate.powerElec) : 0.0;
}

double coldestBoundary(const cryo::PlateSimInput& input, double inletK) {
  double low = inletK;
  if (input.hCoolant > 0 && input.Tcoolant > 0) low = std::min(low, input.Tcoolant);
  if (input.hAmbient.value_or(0) > 0 && input.Tambient.value_or(0) > 0)
    low = std::min(low, *input.Tambient);
  return low;
}

// The former app-layer buildAppLiquidPropTable (the FAITHFUL port of liquidTable.ts
// buildLiquidPropTable with every source guard) MOVED VERBATIM to cryo_props as the kind-(a) arm
// of cryo::buildCoolantTable (libs/props/src/coolant_table.cpp, E15/M0 D-E15-2). The prep below
// reaches it with {coolprop, channels.refrigerant} when no fluid is authored — the same call,
// the same table, no warning (the β-review contracts#1 dedup: the engine dispatch emits the
// single terminal SP_PROPS_RANGE).

// E15/M0: the cp(T_in) read for the span estimate, per kind. HEOS/INCOMP go through the props
// door by name; the CoolProp-free kinds read it off a minimum-span build of their own table.
// Any failure ⇒ 0 (the minimum span still applies — the web PropsError catch).
double coolantCpAtInlet(cryo::PropsAPI& props, const cryo::CoolantFluidSpec& spec, double Tin,
                        double P) {
  try {
    switch (spec.kind) {
      case cryo::CoolantFluidKind::CoolProp:
        return props.props("C", "T", Tin, "P", P, spec.name);
      case cryo::CoolantFluidKind::Incomp:
        return props.props("C", "T", Tin, "P", P, cryo::coolantFluidName(spec));
      case cryo::CoolantFluidKind::Library:
      case cryo::CoolantFluidKind::Custom: {
        const cryo::CoolantTableBuild probe =
            cryo::buildCoolantTable(props, spec, P, Tin, Tin + kSpMinSpanK);
        return probe.table.has_value() ? probe.table->cp.front() : 0.0;
      }
    }
  } catch (const std::exception&) {
    // Mirror of the web PropsError catch — the minimum span still applies.
  }
  return 0.0;
}

// E15/M1: the ρ(T_in) twin of coolantCpAtInlet, for the volumeFlow → ṁ span estimate.
double coolantRhoAtInlet(cryo::PropsAPI& props, const cryo::CoolantFluidSpec& spec, double Tin,
                         double P) {
  try {
    switch (spec.kind) {
      case cryo::CoolantFluidKind::CoolProp:
        return props.props("D", "T", Tin, "P", P, spec.name);
      case cryo::CoolantFluidKind::Incomp:
        return props.props("D", "T", Tin, "P", P, cryo::coolantFluidName(spec));
      case cryo::CoolantFluidKind::Library:
      case cryo::CoolantFluidKind::Custom: {
        const cryo::CoolantTableBuild probe =
            cryo::buildCoolantTable(props, spec, P, Tin, Tin + kSpMinSpanK);
        return probe.table.has_value() ? probe.table->rho.front() : 0.0;
      }
    }
  } catch (const std::exception&) {
  }
  return 0.0;
}
}  // namespace

// 1:1 port of channelsPrep.ts prepareSinglePhaseRun (see solver_thread.hpp), except that ΣP also
// counts source-body power when a body is a mesh-backed component (native-only, E14/M4), and
// (E15/M0) an AUTHORED coolant fluid routes the build through its own kind. NEVER throws.
SinglePhasePrepResult prepareSinglePhaseRun(cryo::PropsAPI& props,
                                            const cryo::PlateSimInput& input,
                                            const cryo::CoolantFluidSpec* fluid, bool transient) {
  SinglePhasePrepResult out;
  out.input = input;
  // TS: channels absent OR phase !== 'singlePhase' ⇒ verbatim pass-through.
  if (!input.channels.has_value() ||
      input.channels->phase.value_or(cryo::ChannelPhase::TwoPhase) !=
          cryo::ChannelPhase::SinglePhase) {
    return out;
  }
  const cryo::ChannelFlowSpec& channels = *input.channels;
  // Absent ⇒ the shipped path: channels.refrigerant ("Water") through the HEOS arm.
  cryo::CoolantFluidSpec spec;
  if (fluid != nullptr) spec = *fluid;
  else spec.name = channels.refrigerant;
  const bool authored = fluid != nullptr;
  // Dedup (β-review contracts#1): every failure path returns a null table with NO warning — the
  // engine dispatch (simulate.cpp) is the sole emitter of the one critical SP_PROPS_RANGE. An
  // AUTHORED fluid additionally surfaces its builder's own COOLANT_* reason (prep warnings).
  if (!channels.inletTemperature.has_value() || !std::isfinite(*channels.inletTemperature)) {
    return out;
  }
  const double Tin = *channels.inletTemperature;
  try {
    const double P = channels.inletPressure;
    // Estimate the adiabatic ΔT for the table span; a cp read failure just uses the minimum span.
    double totalPower = 0;
    for (const cryo::HeatSourceRect& s : input.load.sources) {
      if (s.power > 0) totalPower += s.power;
      if (s.tec) totalPower += tecElectricalAllowance(s, Tin);
    }
    // Native-only: component-body watts heat the coolant too (bodyPowerForTableSpan; box-only body
    // designs keep the rect-only span they shipped with).
    totalPower += bodyPowerForTableSpan(input);
    double dTest = 0;
    const double cpIn = coolantCpAtInlet(props, spec, Tin, P);
    if (channels.mdotTotal > 0 && cpIn > 0) dTest = totalPower / (channels.mdotTotal * cpIn);
    const double tHi = Tin + std::max(kSpMinSpanK, kSpRangeMargin * dTest);

    const bool hasTec = std::any_of(input.load.sources.begin(), input.load.sources.end(),
                                    [](const cryo::HeatSourceRect& s) { return s.tec.has_value(); });
    const bool strict = transient || hasTec;
    const double tLo = strict ? coldestBoundary(input, Tin) : Tin;
    cryo::CoolantTableBuild build = cryo::buildCoolantTable(props, spec, P, tLo, tHi, strict);
    // A power search increases die watts after prep. Give its forward trials the full liquid
    // range; each trial still enforces the actual fluid ceiling and convergence checks.
    if (input.solveFor && hasTec && build.table && std::isfinite(build.table->Tsat) && tHi < build.table->Tsat)
      build = cryo::buildCoolantTable(props, spec, P, tLo, build.table->Tsat, true);
    if (authored) {
      for (cryo::SimWarning& w : build.warnings) out.warnings.push_back(std::move(w));
    }
    if (!build.table.has_value()) return out;  // build failed ⇒ null table (dedup on Water)
    cryo::LiquidPropTable& table = *build.table;
    if (!authored && !strict) {
      // Resolve inletTemperature → inletEnthalpy off the built table's low knot (T(h_in) = T_in).
      cryo::PlateSimInput copied = input;
      copied.channels->inletEnthalpy = table.h.front();
      out.input = std::move(copied);
      out.liquidTable = std::move(build.table);
      return out;
    }
    // Authored fluid (E15/M0): an inlet at or below the fluid's freezing point refuses
    // (COOLANT_BELOW_FREEZE, D-E15-3); an inlet the clipped span cannot anchor refuses
    // (COOLANT_TABLE_INVALID) rather than silently moving the inlet to the table floor.
    if (table.freezeT.has_value() && Tin <= *table.freezeT) {
      out.warnings.push_back({cryo::COOLANT_BELOW_FREEZE, cryo::WarningSeverity::Critical,
                              "Coolant " + table.fluid + ": the inlet temperature " +
                                  std::to_string(Tin) + " K is at or below the fluid's freezing point " +
                                  std::to_string(*table.freezeT) + " K — the loop would be frozen."});
      return out;
    }
    // A colder modeled boundary extends strict tables below the inlet. Preserve exact knot
    // anchoring for ordinary runs and interpolate the inlet only on a widened strict table.
    if (Tin < table.T.front() || Tin > table.T.back() || (!strict && table.T.front() != Tin)) {
      out.warnings.push_back({cryo::COOLANT_TABLE_INVALID, cryo::WarningSeverity::Critical,
                              "Coolant " + table.fluid + ": the inlet temperature " +
                                  std::to_string(Tin) + " K cannot be resolved on the usable table span [" +
                                  std::to_string(table.T.front()) + ", " +
                                  std::to_string(table.T.back()) + "] K — the inlet cannot be anchored."});
      return out;
    }
    cryo::PlateSimInput copied = input;
    copied.channels->inletEnthalpy = Tin == table.T.front() ? table.h.front() :
        cryo::plate::LiquidInterp(table).hAtT(Tin);
    out.input = std::move(copied);
    out.liquidTable = std::move(build.table);
    out.coolantDomeless = build.domeless;
    return out;
  } catch (const std::exception&) {
    // Any props throw ⇒ no table; the dispatch emits the single terminal SP_PROPS_RANGE (dedup).
    out.input = input;
    out.liquidTable.reset();
    return out;
  }
}

PlatePrepResult prepareTransientPlateRun(cryo::PropsAPI& props, const cryo::plate::TransientInput& input,
                                         const cryo::CoolantFluidSpec* fluid) {
  if (!input.plate.channels || input.plate.channels->phase != cryo::ChannelPhase::SinglePhase)
    return preparePlateRun(props, input.plate, fluid);
  // Size the water table for the full load program. Only the march may apply scheduled loads.
  auto sizing = input.plate;
  sizing.solveFor.reset();
  for (auto& source : sizing.load.sources) {
    for (const auto& binding : input.profiles) {
      if (source.label != binding.label) continue;
      for (const auto& point : binding.profile.breakpoints)
        if (std::isfinite(point.powerW)) source.power = std::max(source.power, point.powerW);
    }
  }
  auto prep = preparePlateRun(props, sizing, fluid, true);
  prep.input.load = input.plate.load;
  prep.input.solveFor = input.plate.solveFor;
  return prep;
}

void remapCoolantWarnings(const PlatePrepResult& prep, std::vector<cryo::SimWarning>& warnings) {
  if (!prep.coolantDomeless || !prep.liquidTable.has_value()) return;
  const cryo::LiquidPropTable& table = *prep.liquidTable;
  std::vector<cryo::SimWarning> kept;
  kept.reserve(warnings.size());
  for (cryo::SimWarning& w : warnings) {
    if (w.code == "SP_HIGH_EXIT_DT") continue;  // its "subcooling to Tsat" has no meaning here
    if (w.code == "SP_BOILING_ONSET") {
      // couple.cpp spBoilingOnset renders "... peak wall temperature %.2f K crossed ..."; carry
      // that number into the ceiling text when it parses, say "a channel wall" otherwise.
      double peak = 0;
      const std::string key = "peak wall temperature ";
      const std::string::size_type at = w.message.find(key);
      std::string peakText = "a channel wall temperature";
      if (at != std::string::npos &&
          std::sscanf(w.message.c_str() + at + key.size(), "%lf", &peak) == 1) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.2f", peak);
        peakText = "peak wall temperature " + std::string(buf) + " K";
      }
      char ceil[64];
      std::snprintf(ceil, sizeof(ceil), "%.2f", table.Tsat);
      w.code = cryo::COOLANT_TABLE_CEILING;
      w.severity = cryo::WarningSeverity::Warning;
      w.message = "Single-phase coolant " + table.fluid + ": " + peakText +
                  " crossed the fluid's property-validity ceiling T = " + ceil +
                  " K — this fluid has no boiling model; the property fit is extrapolated past "
                  "its range above the ceiling and h near the hottest bins is unqualified.";
    }
    kept.push_back(std::move(w));
  }
  warnings = std::move(kept);
}

// 1:1 port of channelsPrep.ts prepareSupercriticalRun (see solver_thread.hpp), except that ΣP also
// counts source-body power when a body is a mesh-backed component (native-only, E14/M4). NEVER
// throws.
SupercriticalPrepResult prepareSupercriticalRun(cryo::PropsAPI& props,
                                                const cryo::PlateSimInput& input) {
  SupercriticalPrepResult out;
  out.input = input;
  // TS: channels absent OR phase !== 'supercritical' ⇒ verbatim pass-through.
  if (!input.channels.has_value() ||
      input.channels->phase.value_or(cryo::ChannelPhase::TwoPhase) !=
          cryo::ChannelPhase::Supercritical) {
    return out;
  }
  const cryo::ChannelFlowSpec& channels = *input.channels;
  const std::string& fluid = channels.refrigerant;
  if (!channels.inletTemperature.has_value() || !std::isfinite(*channels.inletTemperature)) {
    out.warnings.push_back(cryo::plate::scPropsRange(fluid, "inlet temperature missing"));
    return out;
  }
  const double Tin = *channels.inletTemperature;
  const double P = channels.inletPressure;

  // --- P > Pcrit refusal (D-E7-25) ------------------------------------------------------------
  double Pcrit = 0;
  try {
    Pcrit = props.Pcrit(fluid);
  } catch (const std::exception& err) {
    out.warnings.push_back(
        cryo::plate::scPropsRange(fluid, std::string("could not read Pcrit — ") + err.what()));
    return out;
  }
  if (!(P > Pcrit)) {  // TS: return null table + SC_SUBCRITICAL_PRESSURE (the refusal)
    out.warnings.push_back(cryo::plate::scSubcriticalPressure(P, Pcrit));
    return out;
  }

  try {
    double totalPower = 0;
    for (const cryo::HeatSourceRect& s : input.load.sources)
      if (s.power > 0) totalPower += s.power;
    // Native-only: component-body watts too (the single-phase prep's rule above).
    totalPower += bodyPowerForTableSpan(input);
    // Band top from the ADIABATIC EXIT ENTHALPY (T(H,P) inverse — exact through the cp spike, where
    // a Q/(ṁ·cp_in) estimate collapses); the wall allowance then covers the Jackson wall lookups.
    double tExit = Tin;
    try {
      const double hIn = props.props("H", "T", Tin, "P", P, fluid);
      if (channels.mdotTotal > 0 && totalPower > 0) {
        const double hAdb = hIn + (kScRangeMargin * totalPower) / channels.mdotTotal;
        tExit = props.props("T", "H", hAdb, "P", P, fluid);
      }
    } catch (const std::exception&) {
      // PropsError → keep tExit = Tin (mirror of the web catch — minimum span still applies).
    }
    const double tHi = std::max(Tin + kScMinSpanK, tExit + kScWallAllowanceK);

    // Wrap CoolProp as the ScPropsSource (PropsError → NaN, the web row-drop equivalent) and run the
    // EXACT ported build (uniform base + accuracy/capture-driven refinement + the ≥90% assertion) —
    // the same adapter the golden test uses, so the app-path table == the engine-path table.
    cryo::plate::ScPropsSource src;
    src.Pcrit = Pcrit;
    cryo::PropsAPI* papi = &props;
    src.at = [papi, P, fluid](char output, double T) -> double {
      try {
        switch (output) {
          case 'C': return papi->props("C", "T", T, "P", P, fluid);
          case 'H': return papi->props("H", "T", T, "P", P, fluid);
          case 'D': return papi->props("D", "T", T, "P", P, fluid);
          case 'V': return papi->props("V", "T", T, "P", P, fluid);
          case 'L': return papi->props("L", "T", T, "P", P, fluid);
          default: return std::nan("");
        }
      } catch (...) {
        return std::nan("");
      }
    };
    cryo::plate::ScBuildResult built =
        cryo::plate::buildSupercriticalPropTable(src, fluid, Tin, tHi, P);
    if (!built.ok) {
      // Build failed (or cp-capture below floor) — this prep is the SOLE emitter, so surface the
      // critical SC_PROPS_RANGE (keep the build's own message; fall back if it produced none).
      out.warnings = !built.warnings.empty()
                         ? std::move(built.warnings)
                         : std::vector<cryo::SimWarning>{
                               cryo::plate::scPropsRange(fluid, "table build failed")};
      return out;
    }
    // Resolve inletTemperature → inletEnthalpy off the table's low knot (T(h_in) = T_in), on a COPY.
    cryo::PlateSimInput copied = input;
    copied.channels->inletEnthalpy = built.table.h.front();
    out.input = std::move(copied);
    out.scTable = std::move(built.table);
    return out;
  } catch (const std::exception& err) {
    out.warnings.push_back(
        cryo::plate::scPropsRange(fluid, std::string("table build threw — ") + err.what()));
    return out;
  }
}

// Unified channels/flooded prep dispatcher (see solver_thread.hpp). Mirror of engine.worker.ts
// runPlate's phase dispatch. NEVER throws.
PlatePrepResult preparePlateRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input,
                                const cryo::CoolantFluidSpec* fluid, bool transient) {
  PlatePrepResult out;
  if (auto refusal = cryo::plate::plateDiscretizationRefusal(input)) {
    out.input = input;
    out.warnings = std::move(refusal->warnings);
    return out;
  }
  if (input.channels.has_value()) {
    // EXHAUSTIVE phase switch (no default, -Werror=switch): a future ChannelPhase fails to compile
    // here rather than silently taking the two-phase branch (the review contracts#1 fix — the
    // native app previously ignored phase entirely, silently E0-ing a supercritical spec).
    const cryo::ChannelPhase phase = input.channels->phase.value_or(cryo::ChannelPhase::TwoPhase);
    switch (phase) {
      case cryo::ChannelPhase::Supercritical: {
        SupercriticalPrepResult sc = prepareSupercriticalRun(props, input);
        out.input = std::move(sc.input);
        out.scTable = std::move(sc.scTable);
        out.warnings = std::move(sc.warnings);
        return out;
      }
      case cryo::ChannelPhase::SinglePhase: {
        // E7β app wiring (the δ-final deferred BLOCKER, resolved at integration): the dedicated
        // Water LiquidPropTable build now runs app-side (prepareSinglePhaseRun above), so the
        // waterblock preset genuinely solves single-phase instead of degrading to E0 with
        // SP_PROPS_RANGE. A failed build still returns a null table and simulatePlate degrades
        // with the single terminal SP_PROPS_RANGE (the β-review contracts#1 dedup).
        SinglePhasePrepResult sp = prepareSinglePhaseRun(props, input, fluid, transient);
        out.input = std::move(sp.input);
        out.liquidTable = std::move(sp.liquidTable);
        out.warnings = std::move(sp.warnings);
        out.coolantDomeless = sp.coolantDomeless;
        return out;
      }
      case cryo::ChannelPhase::TwoPhase: {
        ChannelsPrepResult ch = prepareChannelsRun(props, input);
        out.input = std::move(ch.input);
        out.table = std::move(ch.table);
        out.warnings = std::move(ch.warnings);
        return out;
      }
    }
    return out;  // unreachable (switch is exhaustive over ChannelPhase)
  }
  if (input.wettedMode == cryo::WettedMode::Bath) {
    // Mirror of engine.worker.ts:75-79 — bath ⇒ the nucleatePool pool SatTable (naturalConvection
    // and embedded-table fluids pass through inside prepareBathRun). Cap-review MAJOR 1: this
    // branch was missing, so a Nitrogen/Water pot fell to prepareFloodedRun's pass-through and
    // runBath refused with BATH_TABLE_MISSING on every app/CLI seam.
    ChannelsPrepResult ba = prepareBathRun(props, input);
    out.input = std::move(ba.input);
    out.table = std::move(ba.table);
    out.warnings = std::move(ba.warnings);
    return out;
  }
  ChannelsPrepResult fl = prepareFloodedRun(props, input);
  out.input = std::move(fl.input);
  out.table = std::move(fl.table);
  out.warnings = std::move(fl.warnings);
  return out;
}

namespace {
// E13/P2 (D-E13-16): the single table-missing refusal code the loop prep emits.
const char* const kLoopTableMissing = "LOOP_TABLE_MISSING";
}  // namespace

// E13/P2 (D-E13-14) — see solver_thread.hpp. NEVER throws.
PlateLoopPrepResult preparePlateLoopRun(cryo::PropsAPI& props, const cryo::PlateLoopSpec& spec,
                                        const cryo::SystemSpec* cycleSpec) {
  PlateLoopPrepResult out;
  out.spec = spec;
  if (auto refusal = loopDiscretizationRefusal(spec)) {
    out.ok = false;
    out.warnings = std::move(refusal->warnings);
    return out;
  }
  const auto refuse = [&out](const std::string& message) {
    out.ok = false;
    out.warnings.push_back({kLoopTableMissing, cryo::WarningSeverity::Critical, message});
    return out;
  };
  const cryo::PlateLoopInlet& inlet = spec.inlet;
  try {
    if (inlet.phase == cryo::LoopPhase::TwoPhase) {
      // EXACTLY prepareChannelsRun's band/knots/columns, so a 1 × 1 channels loop builds the
      // IDENTICAL table (the D-E13-20(b) byte-identity proof).
      std::vector<cryo::SimWarning> warnings;
      cryo::SatTable table =
          cryo::buildSatTable(props, inlet.fluid, kRangeLoFactor * inlet.pressure,
                              kRangeHiFactor * inlet.pressure, kSatTableKnots, warnings);
      if (table.P.empty()) {
        out.warnings = std::move(warnings);
        return refuse(std::string("preparePlateLoopRun('") + inlet.fluid +
                      "'): the saturation table could not be built");
      }
      if (inlet.quality.has_value()) {  // h = hF + clamp(x, 0, 1)·hfg (the :66-70 rule verbatim)
        cryo::plate::SatInterp interp = cryo::plate::makeSatInterp(table);
        const cryo::plate::SatSample sample = interp.at(inlet.pressure);
        const double x = std::min(1.0, std::max(0.0, *inlet.quality));
        out.spec.inlet.enthalpy = sample.hF + x * sample.hfg;
      }
      out.tables.sat = std::move(table);
      out.warnings = std::move(warnings);
      out.ok = true;
      return out;
    }
    // SinglePhase: the liquid table is anchored at the AUTHORED inlet temperature — or, for a
    // secondary loop (E15/M1), at the sink SETPOINT, which effectiveLoopInlet carries in the same
    // field (the state the chiller hands the pump; a line that LOSES heat drives a state below
    // the floor, which the driver extrapolates for the freeze guard and discloses as a clamp).
    if (!inlet.temperature.has_value() || !std::isfinite(*inlet.temperature)) {
      return refuse("single-phase loop needs an inlet temperature");
    }
    double Tin = *inlet.temperature;
    const double P = inlet.pressure;
    const bool secondary = spec.secondary.has_value();
    const bool fromCycle =
        secondary && spec.secondary->sink.kind == cryo::SinkKind::FromCycle;
    // Σ over ALL stations of the loop (rects + bodies, finite positives): at the equal split the
    // LONGEST chain rides the whole authored power, so the span is widened by the branch count
    // rather than by one plate's rise (the kSpMinSpanK / kSpRangeMargin policy, one level up).
    double totalPower = 0;
    double electricalAllowance = 0;
    bool localSaturation = false;
    for (const cryo::PlateLoopBranchSpec& branch : spec.branches) {
      for (const cryo::PlateLoopStationSpec& station : branch.stations) {
        for (const cryo::HeatSourceRect& s : station.input.load.sources) {
          if (std::isfinite(s.power) && s.power > 0) totalPower += s.power;
          if (s.tec && station.input.channels) {
            localSaturation = true;
            electricalAllowance += tecElectricalAllowance(s, Tin);
          }
        }
        for (const cryo::SourceBodySpec& b : station.input.sourceBodies) {
          if (std::isfinite(b.power) && b.power > 0) totalPower += b.power;
        }
      }
    }
    const double branchCount = static_cast<double>(std::max<std::size_t>(spec.branches.size(), 1));
    if (fromCycle) {
      // E15/M3 (D-E15-3/10): the fromCycle anchor. The app hands the SOLVED cycle's Te as a
      // placeholder; the coupled T_e is set by the compressor's capacity at the plate's load,
      // so the floor is the evaporating temperature of an imposed-load solve at the authored
      // load (+ positive line gains, the same estimate the span uses) minus a fixed margin,
      // raised to just above the fluid's freezing point when that is higher (the loop would
      // be refused at the freeze guard anyway if its states sit there). A cycle that cannot
      // absorb the load refuses here, before any table is built.
      if (cycleSpec == nullptr) {
        return refuse("from-cycle sink needs the compiled Builder cycle — none was handed to "
                      "the prep");
      }
    }
    std::optional<double> teEst;  // fromCycle: the imposed-load estimate, solved below once the
                                  // authored line gains are in totalPower (review finding 2)
    // E15/M1: the loop's own `fluid` object (D-E15-11) when a secondary block is present —
    // absent ⇒ the same HEOS arm as the plain prep, by name ({coolprop, inlet.fluid}), byte for
    // byte (the M0 path, textually the same spec).
    cryo::CoolantFluidSpec loopFluid;
    loopFluid.name = inlet.fluid;
    if (secondary && spec.secondary->fluid.has_value()) loopFluid = *spec.secondary->fluid;
    if (secondary && spec.secondary->lines.has_value()) {
      // The lines' authored watts widen the span estimate with the plate power (an ambient UA
      // term's sign is not known before the table exists; the 1.5× margin covers it).
      const cryo::SecondaryLinesSpec& ln = *spec.secondary->lines;
      if (ln.supply.has_value() && ln.supply->line.heatGain.has_value() &&
          std::isfinite(*ln.supply->line.heatGain) && *ln.supply->line.heatGain > 0) {
        totalPower += *ln.supply->line.heatGain;
      }
      if (ln.ret.has_value() && ln.ret->line.heatGain.has_value() &&
          std::isfinite(*ln.ret->line.heatGain) && *ln.ret->line.heatGain > 0) {
        totalPower += *ln.ret->line.heatGain;
      }
    }
    if (fromCycle) {
      // The estimate at the SAME load the span uses (stations + positive authored line gains).
      teEst = cryo::coupled::evaporatingTemperatureAtLoad(*cycleSpec, totalPower, props);
      if (!teEst.has_value()) {
        return refuse("from-cycle sink: the Builder cycle does not solve with its cold loop "
                      "absorbing the loop's authored load (" + std::to_string(totalPower) +
                      " W) — change the compressor, the load or the sink");
      }
      Tin = *teEst - kFromCycleAnchorMarginK;
      out.spec.inlet.temperature = Tin;
    }
    totalPower += electricalAllowance;
    double dTest = 0;
    if (secondary) {
      // The kind-aware cp read (INCOMP / library / custom go through their own doors). A
      // volumeFlow pump sizes the span with ITS mass flow (volumeFlow × ρ(T_set)), not the
      // shadowed placeholder the app carries in inlet.mdotTotal; the engine converts once more
      // off the built table's low knot (the same sample), which is the value the result reports.
      const double cpIn = coolantCpAtInlet(props, loopFluid, Tin, P);
      double mdotEst = inlet.mdotTotal;
      if (spec.secondary->pump.has_value() && !spec.secondary->pump->mdot.has_value() &&
          spec.secondary->pump->volumeFlow.has_value() && *spec.secondary->pump->volumeFlow > 0) {
        const double rhoIn = coolantRhoAtInlet(props, loopFluid, Tin, P);
        if (rhoIn > 0) mdotEst = *spec.secondary->pump->volumeFlow * rhoIn;
      }
      if (mdotEst > 0 && cpIn > 0) dTest = totalPower * branchCount / (mdotEst * cpIn);
      // E15/M2 (D-E15-7(b)): under an evaporatorUA sink the anchor is Tsat and the RETURN sits
      // `Q/(\varepsilon C)` above it, not `Q/C` — the span is widened by `1/\varepsilon` with
      // `\varepsilon = 1 - e^{-UA/(\dot m c_p)}`. A UA that gives no effectiveness leaves the
      // estimate alone: the driver refuses it (LOOP_SINK_INCAPABLE) before any solve.
      if (spec.secondary->sink.kind == cryo::SinkKind::EvaporatorUA &&
          spec.secondary->sink.UA.has_value() && mdotEst > 0 && cpIn > 0) {
        const double eps = 1.0 - std::exp(-*spec.secondary->sink.UA / (mdotEst * cpIn));
        if (std::isfinite(eps) && eps > 0) dTest /= eps;
      }
      // E15/M3: the fromCycle return sits above the floor by the anchor margin as well.
      if (fromCycle) dTest += kFromCycleAnchorMarginK;
    } else {
      try {
        const double cpIn = props.props("C", "T", Tin, "P", P, inlet.fluid);
        if (inlet.mdotTotal > 0 && cpIn > 0) dTest = totalPower * branchCount / (inlet.mdotTotal * cpIn);
      } catch (const std::exception&) {
        // Mirror of the single-phase prep's PropsError catch — the minimum span still applies.
      }
    }
    const double tHi = Tin + std::max(kSpMinSpanK, kSpRangeMargin * dTest);
    cryo::CoolantTableBuild build = cryo::buildCoolantTable(props, loopFluid, P, Tin, tHi, localSaturation);
    if (fromCycle && build.table.has_value() && build.table->freezeT.has_value() &&
        Tin <= *build.table->freezeT && teEst.has_value() && *teEst > *build.table->freezeT) {
      // E15/M3: the margin reached below the freezing point while the estimate itself sits
      // above it — the floor is raised to just above freezeT (the builder clipped the first
      // table there, so its floor is not Tin) and the table rebuilt ONCE. An estimate at or
      // below freezeT falls through to the freeze refusal below.
      Tin = *build.table->freezeT + kFromCycleFreezeLiftK;
      out.spec.inlet.temperature = Tin;
      build = cryo::buildCoolantTable(props, loopFluid, P, Tin,
                                      Tin + std::max(kSpMinSpanK, kSpRangeMargin * dTest), localSaturation);
    }
    if (secondary) {
      // The builder's own rows (COOLANT_* refusals and clips) ride on the loop result.
      for (cryo::SimWarning& w : build.warnings) out.warnings.push_back(std::move(w));
      build.warnings.clear();
    }
    std::optional<cryo::LiquidPropTable> table = std::move(build.table);
    if (!table.has_value()) {
      return refuse(std::string("preparePlateLoopRun('") + inlet.fluid +
                    "'): the liquid property table could not be built");
    }
    if (secondary) {
      // E15/M1 (D-E15-3): a setpoint at or below the fluid's freezing point refuses HERE, before
      // the anchor check — a freezeT-clipped table floor would otherwise read as "cannot anchor"
      // when the honest answer is "frozen". The driver repeats the check for a hand-built table.
      // The refusal row goes FIRST: the mailbox / CLI name `warnings.front()` as the reason, and
      // a builder clip (COOLANT_TABLE_CLIPPED, already appended) must not mask it.
      // E15/M2: the anchor is named for what it is — the setpoint, or the evaporator saturation
      // temperature of a UA sink (the setpoint wording is pinned by the M1 e2e refusal arm).
      const char* anchorName = spec.secondary->sink.kind == cryo::SinkKind::EvaporatorUA
                                   ? "the evaporator saturation temperature Tsat "
                               : fromCycle ? "the evaporator anchor temperature "
                                           : "the chiller setpoint ";
      if (table->freezeT.has_value() && Tin <= *table->freezeT) {
        out.ok = false;
        out.warnings.insert(
            out.warnings.begin(),
            {cryo::COOLANT_BELOW_FREEZE, cryo::WarningSeverity::Critical,
             "Coolant " + table->fluid + ": " + anchorName + std::to_string(Tin) +
                 " K is at or below the fluid's freezing point " +
                 std::to_string(*table->freezeT) + " K — the loop would be frozen."});
        return out;
      }
      if (table->T.front() != Tin || Tin > table->T.back()) {
        out.ok = false;
        out.warnings.insert(
            out.warnings.begin(),
            {cryo::COOLANT_TABLE_INVALID, cryo::WarningSeverity::Critical,
             "Coolant " + table->fluid + ": " + anchorName + std::to_string(Tin) +
                 " K is not the floor of the usable table span [" +
                 std::to_string(table->T.front()) + ", " + std::to_string(table->T.back()) +
                 "] K — the loop cannot be anchored."});
        return out;
      }
    }
    out.spec.inlet.enthalpy = table->h.front();  // the :278 rule — T(h_in) = T_in at the low knot
    out.tables.liquid = std::move(table);
    out.coolantDomeless = secondary && build.domeless;
    out.ok = true;
    return out;
  } catch (const std::exception& err) {
    out.tables = cryo::PlateLoopTables{};
    out.ok = false;
    return refuse(std::string("preparePlateLoopRun('") + inlet.fluid + "'): " + err.what());
  }
}

void remapLoopCoolantWarnings(const PlateLoopPrepResult& prep, cryo::PlateLoopResult& result) {
  if (!prep.coolantDomeless || !prep.tables.liquid.has_value()) return;
  PlatePrepResult shim;
  shim.liquidTable = prep.tables.liquid;
  shim.coolantDomeless = true;
  for (cryo::PlateLoopBranchResult& b : result.branches) {
    for (cryo::PlateLoopStationResult& st : b.stations) remapCoolantWarnings(shim, st.plate.warnings);
  }
}

static_assert(kCoolantPreviewSpanK == kSpMinSpanK,
              "the property preview spans the prep's minimum table span");

ui::CoolantPreview previewCoolant(cryo::PropsAPI& props, const cryo::CoolantFluidSpec& spec,
                                  double pressure, double anchorK) {
  if (!coolantPreviewInputsFinite(pressure, anchorK)) {
    return coolantPreviewUnavailable(spec, pressure, anchorK, kCoolantPreviewNotFinite);
  }
  try {
    return coolantPreviewFromBuild(
        spec, pressure, anchorK,
        cryo::buildCoolantTable(props, spec, pressure, anchorK, anchorK + kSpMinSpanK));
  } catch (const std::exception& e) {
    return coolantPreviewUnavailable(spec, pressure, anchorK,
                                     std::string("Property preview failed: ") + e.what());
  }
}
#endif  // CRYO_HAVE_COOLPROP

namespace {
// Error-shaped PlateSimResult (ok=false, message) matching AppState::failRunPlate's field shape.
// Used by the plate-auto worker path when a channels solve cannot run (built without CoolProp, or
// the props backend failed to construct). Never reached by a gated path — the plate_e2e_ui ctest
// is COOLPROP-guarded — so its scalar values are not byte-compared against anything.
cryo::PlateSimResult errorPlateResult(const std::string& message) {
  constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
  cryo::PlateSimResult r;
  r.ok = false;
  r.grid = cryo::VoxelGridInfo{0, 0, 0, 0, {0, 0, 0}};
  r.Tmax = kNaN;
  r.TbaseAvg = kNaN;
  r.Rjc = kNaN;
  r.totalPower = 0;
  r.wettedArea = 0;
  r.energyBalance = cryo::PlateSimResult::EnergyBalance{0, 0, kNaN};
  r.iterations = 0;
  r.residual = kNaN;
  r.error = message;
  return r;
}

// E13/P2: the error-shaped PlateLoopResult the loop mailbox publishes when the lane cannot run
// at all (no CoolProp, a dead props backend, or a refused prep). The struct's own defaults are
// already the "nothing ran" shape — only ok/error carry information.
cryo::PlateLoopResult errorPlateLoopResult(const std::string& message,
                                           std::vector<cryo::SimWarning> warnings = {}) {
  cryo::PlateLoopResult r;
  r.ok = false;
  r.error = message;
  r.warnings = std::move(warnings);
  return r;
}

// E19 no-cap: a std::bad_alloc that escaped a run the host memory admission let through (the
// estimate was short, or other programs took the memory). Published as a failed run.
constexpr const char* kOutOfMemoryError = "Out of memory during the run";
std::vector<cryo::SimWarning> outOfMemoryWarnings() {
  return {cryo::SimWarning{"HOST_MEMORY_EXCEEDED", cryo::WarningSeverity::Critical,
                           "The run ran out of memory after it was admitted. Use a coarser voxel "
                           "size."}};
}
cryo::PlateSimResult outOfMemoryPlateResult() {
  cryo::PlateSimResult r = errorPlateResult(kOutOfMemoryError);
  r.warnings = outOfMemoryWarnings();
  return r;
}
cryo::plate::TransientResult outOfMemoryTransientResult() {
  cryo::plate::TransientResult r;
  r.ok = false;
  r.error = kOutOfMemoryError;
  r.warnings = outOfMemoryWarnings();
  r.lastStep = outOfMemoryPlateResult();
  return r;
}

// E19 run window: installs a solve monitor on a backend for one simulatePlate call and clears it
// when the scope ends. Declared INSIDE the lane's try, so it is destroyed during unwinding before
// any catch runs: a backend that a bad_alloc catch resets never holds a monitor, and the monitor
// (which captures lane locals declared before the try) never outlives them.
class MonitorScope {
 public:
  MonitorScope(cryo::conduction::ConductionBackend* backend, cryo::conduction::SolveMonitor monitor)
      : backend_(backend) {
    if (backend_ != nullptr) backend_->setSolveMonitor(std::move(monitor));
  }
  ~MonitorScope() {
    if (backend_ != nullptr) backend_->setSolveMonitor({});
  }
  MonitorScope(const MonitorScope&) = delete;
  MonitorScope& operator=(const MonitorScope&) = delete;

 private:
  cryo::conduction::ConductionBackend* backend_;
};
}  // namespace

SolverThread::SolverThread() { worker_ = std::thread([this] { run(); }); }

SolverThread::~SolverThread() {
  // Cancel everything in flight BEFORE asking the worker to stop. `stop_` is only read by run()'s
  // wait predicate — i.e. at the top of the NEXT batch — so a running job has only its own
  // cancel polls as an exit. Without them, closing the window mid-run blocked the UI thread
  // inside the join() below for the rest of the run, with the GLFW/Vulkan window still mapped
  // and no message pump — a "Not Responding" freeze. (`gpu` is declared before `ShellState` in
  // window_app.cpp, so the window outlives this destructor.) The in-flight results are discarded
  // either way. E19 run window: every known plate-family token is cancelled, so a plate-auto,
  // coupled or loop job stops at its next stage mark, CG iteration or GPU chunk and a legacy
  // plate job at its own checkpoints; the loop and transient sequences are cancelled as well (a
  // march stops after its current backward-Euler step). Idempotent for a worker with nothing in
  // flight.
  {
    std::lock_guard<std::mutex> lk(m_);
    cancelledPlateTokens_ = knownPlateTokens_;
  }
  requestPlateLoopCancel();
  requestTransientCancel();
  {
    std::lock_guard<std::mutex> lk(m_);
    stop_ = true;
  }
  cv_.notify_one();
  if (worker_.joinable()) worker_.join();
}

void SolverThread::trackPlateTokenLocked(std::optional<cryo::app::EngineJobToken> previous,
                                         std::optional<cryo::app::EngineJobToken> next) {
  if (previous) {
    std::erase(knownPlateTokens_, *previous); std::erase(cancelledPlateTokens_, *previous);
  }
  if (next && next->kind == cryo::app::EngineJobKind::Plate &&
      std::find(knownPlateTokens_.begin(), knownPlateTokens_.end(), *next) == knownPlateTokens_.end())
    knownPlateTokens_.push_back(*next);
}
bool SolverThread::requestPlateCancel(const cryo::app::EngineJobToken& token) {
  std::lock_guard<std::mutex> lock(m_);
  if (std::find(knownPlateTokens_.begin(), knownPlateTokens_.end(), token) == knownPlateTokens_.end()) return false;
  if (std::find(cancelledPlateTokens_.begin(), cancelledPlateTokens_.end(), token) == cancelledPlateTokens_.end())
    cancelledPlateTokens_.push_back(token);
  return true;
}
bool SolverThread::plateJobLive(const cryo::app::EngineJobToken& token) const {
  std::lock_guard<std::mutex> lock(m_);
  return std::find(knownPlateTokens_.begin(), knownPlateTokens_.end(), token) != knownPlateTokens_.end();
}
bool SolverThread::plateCancellationRequested(std::optional<cryo::app::EngineJobToken> token) const {
  if (!token) return false;
  std::lock_guard<std::mutex> lock(m_);
  return std::find(cancelledPlateTokens_.begin(), cancelledPlateTokens_.end(), *token) != cancelledPlateTokens_.end();
}
bool SolverThread::admitPlateToken(std::optional<cryo::app::EngineJobToken> token) {
  if (!token) return true;
  std::lock_guard<std::mutex> lock(m_);
  if (std::find(cancelledPlateTokens_.begin(), cancelledPlateTokens_.end(), *token) == cancelledPlateTokens_.end())
    return true;
  (void)finishPlateTokenLocked(token); return false;
}
bool SolverThread::finishPlateTokenLocked(std::optional<cryo::app::EngineJobToken> token) {
  if (!token) return true;
  const bool cancelled = std::find(cancelledPlateTokens_.begin(), cancelledPlateTokens_.end(), *token) != cancelledPlateTokens_.end();
  std::erase(knownPlateTokens_, *token); std::erase(cancelledPlateTokens_, *token);
  return !cancelled;
}

// -- plate mailbox (N3.3) — UNCHANGED --------------------------------------------------------
void SolverThread::submit(cryo::PlateSimInput input, std::optional<cryo::SatTable> table,
                           std::optional<cryo::app::EngineJobToken> token) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingInput_ = std::move(input);
    pendingEngines_.plate = requestedEngine_;
    pendingTable_ = std::move(table);
    trackPlateTokenLocked(hasJob_ ? pendingToken_ : std::nullopt, token);
    pendingToken_ = token;
    hasJob_ = true;  // coalesce: overwrite any prior not-yet-started job
    busy_.store(true, std::memory_order_release);
  }
  cv_.notify_one();
}

std::optional<SolverThread::Done> SolverThread::takeResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasResult_) return std::nullopt;
  hasResult_ = false;
  Done d{std::move(doneResult_), doneToken_, std::move(doneBackend_)};
  doneResult_.reset();
  doneToken_ = std::nullopt;
  return d;
}

// -- plate-auto mailbox (N7) — sat table built on the worker ---------------------------------
void SolverThread::submitPlateAuto(cryo::PlateSimInput input,
                                    std::optional<cryo::app::EngineJobToken> token,
                                    std::optional<cryo::CoolantFluidSpec> fluid) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingAutoInput_ = std::move(input);
    pendingEngines_.autoPlate = requestedEngine_;
    trackPlateTokenLocked(hasAutoJob_ ? pendingAutoToken_ : std::nullopt, token);
    pendingAutoToken_ = token;
    pendingAutoFluid_ = std::move(fluid);
    hasAutoJob_ = true;  // coalesce: overwrite any prior not-yet-started auto job
    busy_.store(true, std::memory_order_release);
    publishProgress(std::nullopt, {}, token);
  }
  // Clear the previous run's terminal progress NOW (N7 review): the frame poll forwards
  // progressSnapshot() while plate.running, and between this submit and the worker's own reset
  // it would otherwise read the prior solve's final 100%/"done" and flash a completed bar on a
  // freshly queued run. AUTO-path-only reset — the legacy submit()/submitCycle() slices stay
  // untouched (the --solve-async tripwire discipline).
  cv_.notify_one();
}

std::optional<SolverThread::Done> SolverThread::takePlateAutoResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasAutoResult_) return std::nullopt;
  hasAutoResult_ = false;
  Done d{std::move(doneAutoResult_), doneAutoToken_, std::move(doneAutoBackend_)};
  doneAutoResult_.reset();
  doneAutoToken_ = std::nullopt;
  return d;
}

// -- coupled mailbox (v0.5, D-V5-1) — cycle re-solves + sat tables built on the worker -------
void SolverThread::submitPlateCoupled(cryo::PlateSimInput input, cryo::SystemSpec cycleSpec,
                                      std::optional<double> commandedChargeKg,
                                      std::optional<cryo::app::EngineJobToken> token) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingCoupledInput_ = std::move(input);
    pendingEngines_.coupled = requestedEngine_;
    pendingCoupledSpec_ = std::move(cycleSpec);
    pendingCoupledCharge_ = commandedChargeKg;
    trackPlateTokenLocked(hasCoupledJob_ ? pendingCoupledToken_ : std::nullopt, token);
    pendingCoupledToken_ = token;
    hasCoupledJob_ = true;  // coalesce: overwrite any prior not-yet-started coupled job
    busy_.store(true, std::memory_order_release);
    // Clear the previous run's terminal progress NOW (the submitPlateAuto discipline): the frame
    // poll forwards progressSnapshot() while plate.running, so a freshly queued coupled run must
    // not flash the prior solve's final 100%/"done".
    publishProgress(std::nullopt, {}, token);
  }
  cv_.notify_one();
}

std::optional<SolverThread::Done> SolverThread::takeCoupledResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasCoupledResult_) return std::nullopt;
  hasCoupledResult_ = false;
  Done d{std::move(doneCoupledResult_), doneCoupledToken_, std::move(doneCoupledBackend_)};
  doneCoupledResult_.reset();
  doneCoupledToken_ = std::nullopt;
  return d;
}

// -- loop-of-plates mailbox (E13/P2, D-E13-17) — the worker builds the table set + marches -----
void SolverThread::submitPlateLoop(cryo::PlateLoopSpec spec,
                                   std::optional<cryo::app::EngineJobToken> token,
                                   std::optional<cryo::SystemSpec> cycleSpec) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingLoopSpec_ = std::move(spec);
    pendingEngines_.loop = requestedEngine_;
    trackPlateTokenLocked(hasLoopJob_ ? pendingLoopToken_ : std::nullopt, token);
    pendingLoopToken_ = token;
    pendingLoopCycleSpec_ = std::move(cycleSpec);
    hasLoopJob_ = true;  // coalesce: overwrite any prior not-yet-started loop job
    busy_.store(true, std::memory_order_release);
    // Mint this job's submit sequence (the submitTransient discipline — monotone, never reset),
    // so a cancel aimed at an earlier loop can never touch this one and a cancel recorded before
    // the worker captures this job still cancels it.
    const std::uint64_t seq = loopSubmitSeq_.load(std::memory_order_relaxed) + 1;
    loopSubmitSeq_.store(seq, std::memory_order_release);
    pendingLoopSeq_ = seq;
    // Clear the previous run's terminal progress now (the submitPlateAuto discipline).
    publishProgress(std::nullopt, {}, token);
  }
  cv_.notify_one();
}

std::optional<SolverThread::LoopDone> SolverThread::takePlateLoopResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasLoopResult_) return std::nullopt;
  hasLoopResult_ = false;
  LoopDone d{std::move(doneLoopResult_), doneLoopToken_};
  doneLoopResult_.reset();
  doneLoopToken_ = std::nullopt;
  return d;
}

void SolverThread::requestPlateLoopCancel() {
  // No lock, monotone store — the requestTransientCancel contract one mailbox over.
  loopCancelSeq_.store(loopSubmitSeq_.load(std::memory_order_acquire), std::memory_order_release);
}

// -- transient mailbox (E9/α, D-E9-12) — the worker builds the pool table + marches --------------
void SolverThread::submitTransient(cryo::plate::TransientInput input, cryo::plate::TransientSpec spec,
                                   std::optional<cryo::app::EngineJobToken> token,
                                   std::optional<cryo::SystemSpec> cycleSpec,
                                   std::optional<cryo::CoolantFluidSpec> fluid) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingTransientInput_ = std::move(input);
    pendingEngines_.transient = requestedEngine_;
    pendingTransientSpec_ = std::move(spec);
    pendingTransientCycleSpec_ = std::move(cycleSpec);
    pendingTransientFluid_ = std::move(fluid);
    pendingTransientToken_ = token;
    hasTransientJob_ = true;  // coalesce: overwrite any prior not-yet-started transient job
    busy_.store(true, std::memory_order_release);
    // Mint this job's submit sequence (monotone, never reset). A cancel recorded BEFORE this
    // point carries an older sequence and cannot touch this march; a cancel recorded after it
    // (even before the worker captures the job) carries this sequence and cancels it — the
    // whole clear-timing bug class (N-2 un-cancel / capture-point lost-cancel) is gone.
    const std::uint64_t seq = transientSubmitSeq_.load(std::memory_order_relaxed) + 1;
    transientSubmitSeq_.store(seq, std::memory_order_release);
    pendingTransientSeq_ = seq;
    // Clear the previous run's terminal progress now (the submitPlateAuto discipline) so a freshly
    // queued march does not flash the prior solve's final 100%/"done".
    publishProgress(std::nullopt, {}, token);
  }
  cv_.notify_one();
}

std::optional<SolverThread::TransientDone> SolverThread::takeTransientResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasTransientResult_) return std::nullopt;
  hasTransientResult_ = false;
  TransientDone d{std::move(doneTransientResult_), doneTransientCancelled_, doneTransientToken_};
  doneTransientResult_.reset();
  doneTransientCancelled_ = false;
  doneTransientToken_ = std::nullopt;
  return d;
}

void SolverThread::requestTransientCancel() {
  // No lock: record the NEWEST submit sequence at call time — every march submitted at or
  // before this call cancels at its next per-step poll (D-E9-12 — the running step completes,
  // then the march returns its partial); a march submitted AFTER this call carries a newer
  // sequence and is untouched. Idempotent (monotone store).
  transientCancelSeq_.store(transientSubmitSeq_.load(std::memory_order_acquire),
                            std::memory_order_release);
}

// -- scrub / re-march mailbox (E9/α) — coalescing; serviced from the retained last-run context ---
void SolverThread::submitScrub(int64_t stepIndex, std::optional<cryo::app::EngineJobToken> token) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingScrubStep_ = stepIndex;
    pendingEngines_.scrub = requestedEngine_;
    pendingScrubToken_ = token;
    hasScrubJob_ = true;  // coalesce: a scrub-drag sends many; only the latest index matters
    busy_.store(true, std::memory_order_release);
  }
  cv_.notify_one();
}

std::optional<SolverThread::ScrubDone> SolverThread::takeScrubResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasScrubResult_) return std::nullopt;
  hasScrubResult_ = false;
  ScrubDone d{doneScrubStep_, std::move(doneScrubField_), doneScrubToken_,
              std::move(doneScrubAdaptiveResult_)};
  doneScrubField_.reset();
  doneScrubStep_ = -1;
  doneScrubToken_ = std::nullopt;
  return d;
}

// -- cycle mailbox (N5.1) --------------------------------------------------------------------
void SolverThread::submitCycle(cryo::SystemSpec spec, std::vector<std::string> domesWanted,
                                std::optional<cryo::app::EngineJobToken> token) {
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingSpec_ = std::move(spec);
    pendingDomes_ = std::move(domesWanted);
    pendingCycleToken_ = token;
    hasCycleJob_ = true;  // coalesce: overwrite any prior not-yet-started cycle job
    busy_.store(true, std::memory_order_release);
  }
  cv_.notify_one();
}

std::optional<SolverThread::CycleDone> SolverThread::takeCycleResult() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasCycleResult_) return std::nullopt;
  hasCycleResult_ = false;
  CycleDone d{std::move(doneCycleResult_), std::move(doneCycleDomes_), doneCycleToken_};
  doneCycleResult_.reset();
  doneCycleDomes_.clear();
  doneCycleToken_ = std::nullopt;
  return d;
}

// -- boot / fluids (N5.1) --------------------------------------------------------------------
void SolverThread::submitBoot() {
  {
    std::lock_guard<std::mutex> lk(m_);
    hasBootJob_ = true;
    busy_.store(true, std::memory_order_release);
  }
  cv_.notify_one();
}

std::optional<SolverThread::BootDone> SolverThread::takeFluids() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasFluids_) return std::nullopt;
  hasFluids_ = false;
  BootDone d = std::move(doneFluids_);
  doneFluids_ = BootDone{};
  return d;
}

// -- coolant property preview mailbox (E18 2F.5) -----------------------------------------------
std::uint64_t SolverThread::submitCoolantPreview(cryo::CoolantFluidSpec spec, double pressure,
                                                 double anchorK) {
  std::uint64_t ticket = 0;
  {
    std::lock_guard<std::mutex> lk(m_);
    pendingPreviewSpec_ = std::move(spec);
    pendingPreviewPressure_ = pressure;
    pendingPreviewAnchorK_ = anchorK;
    ticket = ++previewTicketSeq_;
    pendingPreviewTicket_ = ticket;
    hasPreviewJob_ = true;  // coalesce: overwrite any prior not-yet-started preview
    // Not a run: busy_ and the progress transport are left alone.
  }
  cv_.notify_one();
  return ticket;
}

std::optional<SolverThread::CoolantPreviewDone> SolverThread::takeCoolantPreview() {
  std::lock_guard<std::mutex> lk(m_);
  if (!hasPreviewResult_) return std::nullopt;
  hasPreviewResult_ = false;
  CoolantPreviewDone d = std::move(donePreview_);
  donePreview_ = CoolantPreviewDone{};
  return d;
}

void SolverThread::discardCoolantPreview() {
  std::lock_guard<std::mutex> lk(m_);
  hasPreviewJob_ = false;
  pendingPreviewSpec_ = cryo::CoolantFluidSpec{};
  hasPreviewResult_ = false;
  donePreview_ = CoolantPreviewDone{};
}

SolverThread::ProgressSnapshot SolverThread::progressSnapshot() const {
  std::lock_guard<std::mutex> lk(progressM_);
  return progress_;
}

void SolverThread::publishProgress(
    std::optional<double> pct, std::string note,
    std::optional<cryo::app::EngineJobToken> token,
    std::optional<cryo::app::PlateBackendJobPhase> phase) {
  {
    // Crash-report breadcrumb: record the last solver activity so a crash report can say what
    // stage was running (e.g. "solver 90% final conduction solve"). Diagnostics only.
    char bc[352];
    if (pct.has_value()) {
      std::snprintf(bc, sizeof(bc), "solver %.0f%% %s", *pct, note.c_str());
    } else {
      std::snprintf(bc, sizeof(bc), "solver (no pct) %s", note.c_str());
    }
    crash::setBreadcrumb(bc);
  }
  std::optional<ProgressSnapshot> observed;
  {
    std::lock_guard<std::mutex> lk(progressM_);
    applyProgressNote(progress_, pct, std::move(note), token, phase);
    if (progressObserver_) observed.emplace(progress_);
  }
  if (observed) progressObserver_(*observed);
}

void SolverThread::applyProgressNote(ProgressSnapshot& snapshot, std::optional<double> pct,
                                     std::string note,
                                     std::optional<cryo::app::EngineJobToken> token,
                                     std::optional<cryo::app::PlateBackendJobPhase> phase) {
  const bool sameToken = snapshot.token == token;
  if (!phase && sameToken) phase = snapshot.phase;
  if (!sameToken) {
    snapshot.solve.reset();  // the solve in progress belongs to its own token
  } else if (snapshot.solve.has_value() && !snapshot.solve->singleSolve && note != snapshot.note) {
    // Lead ruling 49: a job with several solves moved to its next stage, station, probe or step,
    // so the solve shown has ended; the job's next measured report puts the new one in. Decided
    // by the note alone, never by the fraction (a GPU report can reach 1 before its solve ends).
    // A single solve keeps its bar through post-processing.
    snapshot.solve.reset();
  }
  snapshot.pct = pct;
  snapshot.note = std::move(note);
  snapshot.token = token;
  snapshot.phase = phase;
}

void SolverThread::publishSolve(std::optional<cryo::app::EngineJobToken> token,
                                const SolveProgress& solve) {
  // Called per CG iteration or GPU chunk: no breadcrumb here (publishProgress keeps the stage).
  std::optional<ProgressSnapshot> observed;
  {
    std::lock_guard<std::mutex> lk(progressM_);
    if (progress_.token != token) {
      progress_.pct.reset();
      progress_.note.clear();
      progress_.token = token;
      progress_.phase.reset();
    }
    progress_.solve.emplace(solve);
    if (progressObserver_) observed.emplace(progress_);
  }
  if (observed) progressObserver_(*observed);
}

void SolverThread::releaseAfterCancel() {
  if (backend_) backend_->releaseRetained();
  if (auto* injected = injectedBackend_.load(std::memory_order_acquire)) injected->releaseRetained();
}

// The end of a plate-family job. A cancelled job is dropped after it released the retained
// memory, outside m_. A token stays cancelled until finishPlateTokenLocked erases it, so a cancel
// that lands after the unlocked check is seen under the lock and the loop goes back to release
// first: plateJobLive turns false only after the release. A SolveCancelled is thrown only for a
// cancelled job (token or, on the loop lane, sequence); `solveCancelled` keeps its placeholder
// unpublished even if the token was retired meanwhile or was never cancelled.
bool SolverThread::retirePlateJob(std::optional<cryo::app::EngineJobToken> token, bool solveCancelled,
                                  std::unique_lock<std::mutex>& lock) {
  bool released = solveCancelled;  // the SolveCancelled catch released already
  for (;;) {
    if (!released && plateCancellationRequested(token)) {
      releaseAfterCancel();
      released = true;
    }
    if (plateAutoDropHook_) plateAutoDropHook_();
    lock = std::unique_lock<std::mutex>(m_);
    if (!released && token &&
        std::find(cancelledPlateTokens_.begin(), cancelledPlateTokens_.end(), *token) !=
            cancelledPlateTokens_.end()) {
      lock.unlock();
      continue;
    }
    return finishPlateTokenLocked(token) && !solveCancelled;
  }
}

// Reuse the worker's backend while the requested engine, GPU identity and CPU width match.
// Published fields and Adaptive replay checkpoints retain their original device independently.
cryo::conduction::ConductionBackend* SolverThread::conductionBackend(const EngineSettings& settings) {
  auto* injected = injectedBackend_.load(std::memory_order_acquire);
  if (!builtEngine_ || (injected == nullptr && *builtEngine_ != settings)) {
    if (injected == nullptr) {
      backend_.reset();
      backend_ = backendFactory_ ? backendFactory_()
                                 : cryo::conduction::makeConductionBackend(
                                       settings.preference, settings.cpuThreads, settings.deviceId);
    }
    builtEngine_ = settings;
    cryo::conduction::ConductionBackend* be = injected != nullptr ? injected : backend_.get();
    const std::string desc = be->describe();
    std::fprintf(stderr, "[solver] plate conduction engine: %s\n", desc.c_str());
    {
      std::lock_guard<std::mutex> lk(engineDescM_);
      engineDesc_ = desc;
    }
  }
  return injected != nullptr ? injected : backend_.get();
}

void SolverThread::resetBackendAfterOutOfMemory() {
  if (backend_) backend_->releaseRetained();  // a retained transient may share it
  backend_.reset();
  builtEngine_.reset();
  if (auto* injected = injectedBackend_.load(std::memory_order_acquire)) injected->releaseRetained();
}

// Re-publish the engine disclosure AFTER a job completes (worker thread only): describe() is
// per-solve-dynamic on the GPU engine (a mid-session device failure degrades that solve to the
// CPU engine and fallbackReason_ records it), so the UI line must reflect what actually RAN,
// not what was built (review 2026-08-10 finding).
void SolverThread::publishEngineDesc(const cryo::PlateSimResult* completed,bool adaptiveRequested) {
  if(completed && completed->adaptive) {
    const auto& field=*completed->adaptive;
    std::string desc="Adaptive HMM f64 — "+field.executionBackend;
    if(field.executionDevice && !field.executionDevice->empty())desc+=" — "+*field.executionDevice;
    if(field.executionFallbackReason && !field.executionFallbackReason->empty())
      desc+=" (CPU fallback: "+*field.executionFallbackReason+")";
    std::lock_guard<std::mutex> lk(engineDescM_);engineDesc_=std::move(desc);return;
  }
  if(adaptiveRequested) {
    std::lock_guard<std::mutex> lk(engineDescM_);engineDesc_="Adaptive — no completed solve";return;
  }
  cryo::conduction::ConductionBackend* injected = injectedBackend_.load(std::memory_order_acquire);
  cryo::conduction::ConductionBackend* be = injected != nullptr ? injected : backend_.get();
  if (be == nullptr) return;
  const std::string desc = be->describe();
  std::lock_guard<std::mutex> lk(engineDescM_);
  engineDesc_ = desc;
}

// Lazily create the thread-confined props backend (worker thread only). One attempt: a throw is
// recorded and never retried (matches the legacy CLI saturation-table builder). Returns nullptr
// when built without CoolProp or if creation threw.
cryo::PropsAPI* SolverThread::props() {
#ifdef CRYO_HAVE_COOLPROP
  if (!propsTried_) {
    propsTried_ = true;
    try {
      props_ = cryo::makeCoolPropBackend();
    } catch (...) {
      props_.reset();  // leave nullptr — callers publish an error-shaped result
    }
  }
  return props_.get();
#else
  propsTried_ = true;
  return nullptr;
#endif
}

// Lazily create the SECOND props backend, used ONLY as runCoupledPlate's `auxProps` (v0.7.2 Lane C).
// Same worker-thread-only, one-attempt policy as props(); a null return simply means the coupled run
// stays sequential (runCoupledPlate treats a null aux as "no concurrency"), never an error.
cryo::PropsAPI* SolverThread::auxProps() {
#ifdef CRYO_HAVE_COOLPROP
  if (!auxPropsTried_) {
    auxPropsTried_ = true;
    try {
      auxProps_ = cryo::makeCoolPropBackend();
    } catch (...) {
      auxProps_.reset();  // leave nullptr — the coupled lane degrades to the sequential stage 1
    }
  }
  return auxProps_.get();
#else
  auxPropsTried_ = true;
  return nullptr;
#endif
}

void SolverThread::run() {
  for (;;) {
    MailboxEngineSettings engines;
    // Snapshot which job(s) to run this wake. A cycle and a plate job may both be pending; run
    // cycle first, then plate — each is idempotent so order is immaterial. A boot job is a
    // fluids fetch that piggybacks on the same backend.
    bool doPreparation=false;
    cryo::PlateSimInput preparationInput;
    std::optional<cryo::app::EngineJobToken> preparationToken;
    std::string preparationRevision;
    bool doBoot = false;
    bool doCycle = false;
    bool doPlate = false;
    bool doAuto = false;
    bool doCoupled = false;
    bool doLoop = false;
    bool doTransient = false;
    bool doScrub = false;
    bool doPreview = false;  // E18 2F.5: display only — not a run (never sets busy_)
    cryo::CoolantFluidSpec previewSpec;
    double previewPressure = 0;
    double previewAnchorK = 0;
    std::uint64_t previewTicket = 0;

    cryo::PlateSimInput plateJob;
    std::optional<cryo::SatTable> plateTable;
    std::optional<cryo::app::EngineJobToken> plateToken;

    cryo::plate::TransientInput transientJob;
    cryo::plate::TransientSpec transientSpec;
    std::optional<cryo::SystemSpec> transientCycleSpec;
    std::optional<cryo::CoolantFluidSpec> transientFluid;
    std::optional<cryo::app::EngineJobToken> transientToken;
    std::uint64_t transientSeq = 0;

    int64_t scrubStep = 0;
    std::optional<cryo::app::EngineJobToken> scrubToken;

    cryo::PlateSimInput autoJob;
    std::optional<cryo::app::EngineJobToken> autoToken;
    std::optional<cryo::CoolantFluidSpec> autoFluid;  // E15/M0

    cryo::PlateSimInput coupledJob;
    cryo::SystemSpec coupledSpec;
    std::optional<double> coupledCharge;
    std::optional<cryo::app::EngineJobToken> coupledToken;

    cryo::PlateLoopSpec loopJob;
    std::optional<cryo::app::EngineJobToken> loopToken;
    std::optional<cryo::SystemSpec> loopCycleSpec;  // E15/M3: fromCycle sink only
    std::uint64_t loopSeq = 0;

    cryo::SystemSpec cycleSpec;
    std::vector<std::string> cycleDomes;
    std::optional<cryo::app::EngineJobToken> cycleToken;
    {
      std::unique_lock<std::mutex> lk(m_);
      cv_.wait(lk, [this] {
        return stop_ || hasPreparationJob_ || hasJob_ || hasAutoJob_ || hasCoupledJob_ || hasLoopJob_ || hasCycleJob_ ||
               hasBootJob_ || hasTransientJob_ || hasScrubJob_ || hasPreviewJob_;
      });
      if (stop_) return;
      engines = std::move(pendingEngines_);
      if (hasPreviewJob_) {
        doPreview = true;
        previewSpec = std::move(pendingPreviewSpec_);
        previewPressure = pendingPreviewPressure_;
        previewAnchorK = pendingPreviewAnchorK_;
        previewTicket = pendingPreviewTicket_;
        pendingPreviewSpec_ = cryo::CoolantFluidSpec{};
        hasPreviewJob_ = false;
      }
      if(hasPreparationJob_) {
        doPreparation=true; preparationInput=std::move(pendingPreparationInput_);
        preparationToken=pendingPreparationToken_; preparationRevision=std::move(pendingPreparationRevision_);
        hasPreparationJob_=false; pendingPreparationToken_.reset();
      }
      if (hasBootJob_) {
        doBoot = true;
        hasBootJob_ = false;
      }
      if (hasCycleJob_) {
        doCycle = true;
        cycleSpec = std::move(pendingSpec_);
        cycleDomes = std::move(pendingDomes_);
        cycleToken = pendingCycleToken_;
        pendingCycleToken_ = std::nullopt;
        hasCycleJob_ = false;
      }
      if (hasJob_) {
        doPlate = true;
        plateJob = std::move(pendingInput_);
        plateTable = std::move(pendingTable_);
        plateToken = pendingToken_;
        pendingToken_ = std::nullopt;
        hasJob_ = false;
      }
      if (hasAutoJob_) {
        doAuto = true;
        autoJob = std::move(pendingAutoInput_);
        autoToken = pendingAutoToken_;
        autoFluid = std::move(pendingAutoFluid_);
        pendingAutoFluid_ = std::nullopt;
        pendingAutoToken_ = std::nullopt;
        hasAutoJob_ = false;
      }
      if (hasCoupledJob_) {
        doCoupled = true;
        coupledJob = std::move(pendingCoupledInput_);
        coupledSpec = std::move(pendingCoupledSpec_);
        coupledCharge = pendingCoupledCharge_;
        coupledToken = pendingCoupledToken_;
        pendingCoupledCharge_ = std::nullopt;
        pendingCoupledToken_ = std::nullopt;
        hasCoupledJob_ = false;
      }
      if (hasLoopJob_) {
        doLoop = true;
        loopJob = std::move(pendingLoopSpec_);
        loopToken = pendingLoopToken_;
        loopCycleSpec = std::move(pendingLoopCycleSpec_);
        loopSeq = pendingLoopSeq_;
        pendingLoopSpec_ = cryo::PlateLoopSpec{};
        pendingLoopToken_ = std::nullopt;
        pendingLoopCycleSpec_ = std::nullopt;
        hasLoopJob_ = false;
      }
      if (hasTransientJob_) {
        doTransient = true;
        transientJob = std::move(pendingTransientInput_);
        transientSpec = std::move(pendingTransientSpec_);
        transientCycleSpec = std::move(pendingTransientCycleSpec_);
        transientFluid = std::move(pendingTransientFluid_);
        transientToken = pendingTransientToken_;
        transientSeq = pendingTransientSeq_;
        pendingTransientCycleSpec_ = std::nullopt;
        pendingTransientToken_ = std::nullopt;
        hasTransientJob_ = false;
      }
      if (hasScrubJob_) {
        doScrub = true;
        scrubStep = pendingScrubStep_;
        scrubToken = pendingScrubToken_;
        pendingScrubToken_ = std::nullopt;
        hasScrubJob_ = false;
      }
    }

    // A batch that holds only a property preview is not a run: busy_ stays as it is (false
    // unless a submit raised it since, which the end-of-batch recompute keeps).
    if (doPreparation || doBoot || doCycle || doPlate || doAuto || doCoupled || doLoop ||
        doTransient || doScrub) {
      busy_.store(true, std::memory_order_relaxed);
    }

    // ---- coolant property preview (E18 2F.5): display only, first in the batch (it is cheap,
    // and the run that follows rebuilds its own table, which the replay test pins) ------------
    if (doPreview) {
#ifdef CRYO_HAVE_COOLPROP
      cryo::PropsAPI* p = props();
      ui::CoolantPreview preview =
          p != nullptr
              ? previewCoolant(*p, previewSpec, previewPressure, previewAnchorK)
              : coolantPreviewUnavailable(
                    previewSpec, previewPressure, previewAnchorK,
                    "Property preview unavailable — the CoolProp backend failed to initialize.");
#else
      ui::CoolantPreview preview = coolantPreviewUnavailable(
          previewSpec, previewPressure, previewAnchorK,
          "Property preview unavailable — this shell was built without CoolProp. Rebuild with "
          "CRYO_BUILD_COOLPROP=ON.");
#endif
      std::lock_guard<std::mutex> lk(m_);
      donePreview_ = CoolantPreviewDone{previewTicket, std::move(preview)};
      hasPreviewResult_ = true;
    }

    // ---- boot: publish the curated fluid list once -----------------------------------------
    if (doBoot) {
      BootDone bd;
      cryo::PropsAPI* p = props();
      if (p != nullptr) {
        try {
          bd.fluids = p->fluids();
          bd.ok = true;
        } catch (const std::exception& e) {
          bd.ok = false;
          bd.error = std::string("fluids() failed: ") + e.what();
        }
      } else {
        bd.ok = false;
        bd.error = "engine unavailable (build with CRYO_BUILD_COOLPROP=ON)";
      }
      std::lock_guard<std::mutex> lk(m_);
      doneFluids_ = std::move(bd);
      hasFluids_ = true;
    }

    // ---- cycle: solveSystem + fetch missing domes ------------------------------------------
    if (doCycle) {
      auto result = std::make_shared<cryo::SystemResult>();
      std::map<std::string, cryo::SaturationDome> outDomes;
#ifdef CRYO_HAVE_COOLPROP
      cryo::PropsAPI* p = props();
      if (p != nullptr) {
        publishProgress(std::nullopt, "solving cycle...", cycleToken);
        *result = cryo::cycle::solveSystem(cycleSpec, *p);
        // Fetch the wanted domes not already cached this session (mirrors web runCycle: cached,
        // per-dome failure non-fatal — skip it, the Results view handles absence).
        for (const std::string& fluid : cycleDomes) {
          auto it = domeCache_.find(fluid);
          if (it == domeCache_.end()) {
            try {
              cryo::SaturationDome dome = p->saturationDome(fluid);
              it = domeCache_.emplace(fluid, std::move(dome)).first;
            } catch (...) {
              continue;  // per-dome failure is non-fatal
            }
          }
          outDomes.emplace(fluid, it->second);
        }
      } else {
        result->ok = false;
        result->error =
            "cycle engine unavailable — this shell was built without CoolProp. Rebuild with "
            "CRYO_BUILD_COOLPROP=ON to run the cycle solve.";
      }
#else
      result->ok = false;
      result->error =
          "cycle engine unavailable — this shell was built without CoolProp. Rebuild with "
          "CRYO_BUILD_COOLPROP=ON to run the cycle solve.";
      (void)cycleSpec;
      (void)cycleDomes;
#endif
      std::lock_guard<std::mutex> lk(m_);
      doneCycleResult_ = std::move(result);
      doneCycleDomes_ = std::move(outDomes);
      doneCycleToken_ = cycleToken;
      hasCycleResult_ = true;
    }

    if(doPreparation && admitPlateToken(preparationToken)) {
      auto report=preparePlateReport(preparationInput,preparationRevision,
          [this,preparationToken]{return plateCancellationRequested(preparationToken);});
      std::lock_guard<std::mutex> lk(m_);
      if(finishPlateTokenLocked(preparationToken) && preparationToken)
        donePreparation_=PreparationDone{std::move(report),*preparationToken};
    }

    // ---- plate: simulatePlate (N3.3 path — UNCHANGED) --------------------------------------
    // E19 run window (P9): simulatePlate's preparation throws SolveCancelled once the token's
    // cancel predicate turns true (voxelize, void classification, between those phases). This
    // lane installs no monitor and its onProgress never throws, so that is its only throw; the
    // catch keeps it inside the lane, and the placeholder is dropped with the cancelled token.
    if (doPlate && admitPlateToken(plateToken)) {
      publishProgress(std::nullopt, {}, plateToken, cryo::app::PlateBackendJobPhase::Solving);
      auto onProgress = [this, plateToken](std::optional<double> pct, const std::string& msg) {
        if (!plateCancellationRequested(plateToken)) publishProgress(pct, msg, plateToken);
      };

      std::shared_ptr<cryo::PlateSimResult> result;
      try {
        result = std::make_shared<cryo::PlateSimResult>(
            cryo::plate::simulatePlate(plateJob, plateTable, conductionBackend(engines.plate), onProgress,
                std::nullopt, std::nullopt, [this,plateToken]{return plateCancellationRequested(plateToken);}));
      } catch (const cryo::conduction::SolveCancelled&) {
        result = std::make_shared<cryo::PlateSimResult>(errorPlateResult("cancelled"));  // never published
      } catch (const std::bad_alloc&) {
        resetBackendAfterOutOfMemory();
        result = std::make_shared<cryo::PlateSimResult>(outOfMemoryPlateResult());
      }
      publishEngineDesc(result.get(),plateJob.discretization&&plateJob.discretization->mode==cryo::DiscretizationMode::Adaptive);

      std::lock_guard<std::mutex> lk(m_);
      if (finishPlateTokenLocked(plateToken)) {
        doneResult_ = std::move(result);
        doneBackend_ = engineDescription();
        doneToken_ = plateToken;
        hasResult_ = true;
      }
    }

    // ---- plate-auto: sat table built on the worker (channelsPrep), then simulatePlate ---------
    if (doAuto && admitPlateToken(autoToken)) {
      publishProgress(std::nullopt, {}, autoToken, cryo::app::PlateBackendJobPhase::Preparing);
      // E19 run window: once autoToken is cancelled, every stage mark (onProgress) and every CG
      // iteration or GPU chunk (the backend's monitor) throws SolveCancelled; both run on this
      // thread. An untokened job (the CLI's --plate-async) never throws, so its monitored path
      // is byte-compared against the synchronous solve. These locals are declared before the
      // try blocks below, so the MonitorScope inside each try dies first.
      SolveTracker tracker;
      std::string lastNote;  // the engine's last stage note (decides SolveProgress::singleSolve)
      bool solveCancelled = false;
      auto onProgress = [this, autoToken, &lastNote](std::optional<double> pct, const std::string& msg) {
        if (plateCancellationRequested(autoToken)) throw cryo::conduction::SolveCancelled{};
        lastNote = msg;
        publishProgress(pct, msg, autoToken);
      };
      const auto monitor = [this, autoToken, &tracker, &lastNote](const cryo::conduction::SolveIteration& report) {
        if (plateCancellationRequested(autoToken)) throw cryo::conduction::SolveCancelled{};
        if (const std::optional<SolveProgress> solve =
                tracker.onReport(report, lastNote == cryo::plate::kSingleSolveProgressNote))
          publishSolve(autoToken, *solve);
      };

      // A prep (and thus props) is needed when channels are present, OR a flooded pool spec
      // must resolve a saturation table (E4/P2), OR a nucleatePool bath needs its pool SatTable
      // from CoolProp (cap-review MAJOR 1 — E7α; naturalConvection and embedded-table fluids
      // stay props-LESS so a CoolProp-off build keeps solving dry-ice/Novec pots via the plain
      // branch, exactly as before). floodedPool WITHOUT a flooded spec / bath WITHOUT a bath spec
      // skip the prep — simulatePlate's own FLOODED_SOURCE_MISSING / BATH_SOURCE_MISSING guards
      // own those cases (mirrors the web prepare*Run pass-throughs).
      const bool needsBathPrep =
          autoJob.wettedMode == cryo::WettedMode::Bath && autoJob.bath.has_value() &&
          autoJob.bath->family == cryo::BathFamily::NucleatePool &&
          !cryo::plate::bathFluidUsesTable(autoJob.bath->fluid);
      const bool needsPrep =
          autoJob.channels.has_value() ||
          (autoJob.wettedMode == cryo::WettedMode::FloodedPool && autoJob.flooded.has_value()) ||
          needsBathPrep;
      std::shared_ptr<const cryo::PlateSimResult> result;
      std::string actualBackend;
      if (auto refusal = cryo::plate::plateDiscretizationRefusal(autoJob)) {
        result = std::make_shared<cryo::PlateSimResult>(std::move(*refusal));
      } else if (needsPrep) {
#ifdef CRYO_HAVE_COOLPROP
        cryo::PropsAPI* p = props();
        if (p != nullptr) {
          // Worker owns props: build the per-phase property table (+ resolve inlet enthalpy) here,
          // then solve; prep warnings are appended AFTER the solve's own
          // (result.warnings.push(...prep.warnings)). preparePlateRun mirrors the web engine.worker
          // runPlate dispatch (channels-by-phase incl. E7ζ supercritical | flooded), so a
          // supercritical spec builds its sc table instead of silently E0-ing (review contracts#1).
          PlatePrepResult prep =
              preparePlateRun(*p, autoJob, autoFluid.has_value() ? &*autoFluid : nullptr);
          publishProgress(std::nullopt, "solving plate", autoToken, cryo::app::PlateBackendJobPhase::Solving);
          cryo::PlateSimResult res;
          try {
            cryo::conduction::ConductionBackend* be = conductionBackend(engines.autoPlate);
            const MonitorScope scope(be, monitor);
            res = cryo::plate::simulatePlate(prep.input, prep.table, be, onProgress,
                                             prep.liquidTable, prep.scTable,
                                             [this,autoToken]{return plateCancellationRequested(autoToken);});
          } catch (const cryo::conduction::SolveCancelled&) {
            releaseAfterCancel();
            solveCancelled = true;
            res = errorPlateResult("cancelled");  // placeholder; never published
          } catch (const std::bad_alloc&) {
            resetBackendAfterOutOfMemory();
            res = outOfMemoryPlateResult();
          }
          remapCoolantWarnings(prep, res.warnings);  // E15/M0: no-op on the Water path
          for (cryo::SimWarning& w : prep.warnings) res.warnings.push_back(std::move(w));
          publishEngineDesc(&res,autoJob.discretization&&autoJob.discretization->mode==cryo::DiscretizationMode::Adaptive);
          actualBackend = engineDescription();
          result = std::make_shared<cryo::PlateSimResult>(std::move(res));
        } else {
          result = std::make_shared<cryo::PlateSimResult>(errorPlateResult(
              autoJob.channels.has_value()
                  ? "plate channels engine unavailable — the CoolProp backend failed to "
                    "initialize."
              : needsBathPrep
                  ? "plate bath engine unavailable — the CoolProp backend failed to initialize."
                  : "plate flooded-pool engine unavailable — the CoolProp backend failed to "
                    "initialize."));
        }
#else
        result = std::make_shared<cryo::PlateSimResult>(errorPlateResult(
            autoJob.channels.has_value()
                ? "plate channels (E1) unavailable — this shell was built without CoolProp. "
                  "Rebuild with CRYO_BUILD_COOLPROP=ON to solve channels, or disable channels "
                  "for an E0 solve."
            : needsBathPrep
                ? "plate bath (E7) unavailable for this fluid — this shell was built without "
                  "CoolProp. Rebuild with CRYO_BUILD_COOLPROP=ON to build the pool saturation "
                  "table, or pick a table/naturalConvection bath fluid."
                : "plate flooded pool (E4) unavailable — this shell was built without CoolProp. "
                  "Rebuild with CRYO_BUILD_COOLPROP=ON to build the pool saturation table, or "
                  "switch the wetted mode."));
#endif
      } else {
        // No prep needed ⇒ a plain solve; no props needed (works either build).
        publishProgress(std::nullopt, "solving plate", autoToken, cryo::app::PlateBackendJobPhase::Solving);
        cryo::PlateSimResult res;
        try {
          cryo::conduction::ConductionBackend* be = conductionBackend(engines.autoPlate);
          const MonitorScope scope(be, monitor);
          res = cryo::plate::simulatePlate(autoJob, std::nullopt, be, onProgress,
                                           std::nullopt,std::nullopt,
                                           [this,autoToken]{return plateCancellationRequested(autoToken);});
        } catch (const cryo::conduction::SolveCancelled&) {
          releaseAfterCancel();
          solveCancelled = true;
          res = errorPlateResult("cancelled");  // placeholder; never published
        } catch (const std::bad_alloc&) {
          resetBackendAfterOutOfMemory();
          res = outOfMemoryPlateResult();
        }
        publishEngineDesc(&res,autoJob.discretization&&autoJob.discretization->mode==cryo::DiscretizationMode::Adaptive);

        actualBackend = engineDescription();
        result = std::make_shared<cryo::PlateSimResult>(std::move(res));
      }

      // A cancelled job can also end without a throw (the Adaptive pass loop and the channel
      // closures check `cancelled` themselves; a cancel can land after the last stage mark):
      // retirePlateJob releases before it drops such a job.
      std::unique_lock<std::mutex> lk;
      if (retirePlateJob(autoToken, solveCancelled, lk)) {
        doneAutoResult_ = std::move(result);
        doneAutoBackend_ = std::move(actualBackend);
        doneAutoToken_ = autoToken;
        hasAutoResult_ = true;
      }
    }

    // ---- coupled: runCoupledPlate (cycle re-solves + sat tables + forward E4 on the worker) ----
    if (doCoupled && admitPlateToken(coupledToken)) {
      publishProgress(std::nullopt, {}, coupledToken, cryo::app::PlateBackendJobPhase::Preparing);
      // E19 run window (round 2), the plate-auto pattern: once coupledToken is cancelled, every
      // stage mark of the coupled module (onProgress) and every CG iteration or GPU chunk of its
      // probe and forward solves (the backend's monitor) throws SolveCancelled. Both run on this
      // thread: runCoupledPlate's stage-1 thread solves cycles only and gets neither (its
      // predicate is the non-throwing one below). runCoupledPlate converts only its own
      // CoupledCancelled, so the throw reaches the catch below. A coupled job runs several solves,
      // so none is declared a single solve. Declared before the try: the MonitorScope dies first.
      SolveTracker tracker;
      bool solveCancelled = false;
      // Lead ruling 50: a probe's (or the forward solve's) "done" is not the job's end, which is
      // what closes the window, so it is not published; it is still a cancel point.
      auto onProgress = [this, coupledToken](std::optional<double> pct, const std::string& msg) {
        if (plateCancellationRequested(coupledToken)) throw cryo::conduction::SolveCancelled{};
        if (msg == cryo::plate::kDoneProgressNote) return;
        publishProgress(pct, msg, coupledToken);
      };
      const auto monitor = [this, coupledToken, &tracker](const cryo::conduction::SolveIteration& report) {
        if (plateCancellationRequested(coupledToken)) throw cryo::conduction::SolveCancelled{};
        if (const std::optional<SolveProgress> solve = tracker.onReport(report, false))
          publishSolve(coupledToken, *solve);
      };
      std::shared_ptr<const cryo::PlateSimResult> result;
      std::string actualBackend;
      if (auto refusal = cryo::plate::plateDiscretizationRefusal(coupledJob)) {
        result = std::make_shared<cryo::PlateSimResult>(std::move(*refusal));
      } else {
#ifdef CRYO_HAVE_COOLPROP
      cryo::PropsAPI* p = props();
      if (p != nullptr) {
        // The coupled module owns props for the per-candidate cycle solve + EOS SatTable build;
        // the conduction backend is the session's (CPU by default; GPU opt-in via the Plate Lab
        // toggle or --plate-backend gpu — windowed-safe since the per-context dispatch
        // conversion).
        cryo::coupled::CoupledPlateArgs cargs;
        cargs.input = std::move(coupledJob);
        cargs.cycleSpec = std::move(coupledSpec);
        cargs.commandedChargeKg = coupledCharge;
        // v0.7.2 Lane C: hand the coupled module a SECOND worker-owned backend so its two stage-1
        // searches (loop-capacity ceiling, turndown floor) run concurrently instead of back to back.
        // Both backends are created and used only on this worker thread — the aux one is created
        // lazily right here, beside props(), and touched by nobody else. Results are byte-identical
        // to the sequential path (gated by coupled::coupled_parallel); a null aux (CoolProp off, or
        // the second backend failed to build) silently keeps the sequential stage 1.
        publishProgress(std::nullopt, "solving coupled plate", coupledToken, cryo::app::PlateBackendJobPhase::Solving);
        cryo::PlateSimResult res;
        try {
          cryo::conduction::ConductionBackend* be = conductionBackend(engines.coupled);
          const MonitorScope scope(be, monitor);
          res = cryo::coupled::runCoupledPlate(cargs, *p, be, onProgress, auxProps(),
                                               [this,coupledToken]{return plateCancellationRequested(coupledToken);});
        } catch (const cryo::conduction::SolveCancelled&) {
          releaseAfterCancel();
          solveCancelled = true;
          res = errorPlateResult("cancelled");  // placeholder; never published
        } catch (const std::bad_alloc&) {
          resetBackendAfterOutOfMemory();
          res = outOfMemoryPlateResult();
        }
        publishEngineDesc(&res,cargs.input.discretization&&cargs.input.discretization->mode==cryo::DiscretizationMode::Adaptive);
        actualBackend = engineDescription();
        result = std::make_shared<cryo::PlateSimResult>(std::move(res));
      } else {
        result = std::make_shared<cryo::PlateSimResult>(errorPlateResult(
            "coupled solve-for-power unavailable — the CoolProp backend failed to initialize."));
      }
#else
      (void)coupledJob;
      (void)coupledSpec;
      (void)coupledCharge;
      (void)onProgress;
      (void)monitor;
      result = std::make_shared<cryo::PlateSimResult>(errorPlateResult(
          "coupled solve-for-power unavailable — this shell was built without CoolProp. Rebuild "
          "with CRYO_BUILD_COOLPROP=ON to re-solve the cycle at each candidate load."));
#endif
      }
      std::unique_lock<std::mutex> lk;
      if (retirePlateJob(coupledToken, solveCancelled, lk)) {
        doneCoupledResult_ = std::move(result);
        doneCoupledBackend_ = std::move(actualBackend);
        doneCoupledToken_ = coupledToken;
        hasCoupledResult_ = true;
      }
    }

    // ---- loop of plates: build the ONE table set, then march the branches (E13/P2) -----------
    if (doLoop && admitPlateToken(loopToken)) {
      publishProgress(std::nullopt, {}, loopToken, cryo::app::PlateBackendJobPhase::Preparing);
      std::shared_ptr<const cryo::PlateLoopResult> result;
      bool solveCancelled = false;
      if (auto refusal = loopDiscretizationRefusal(loopJob)) {
        result = std::make_shared<cryo::PlateLoopResult>(errorPlateLoopResult(refusal->error.value_or("Discretization refused"),
                                 std::move(refusal->warnings)));
      } else {
#ifdef CRYO_HAVE_COOLPROP
      // A loop is cancelled by its token or by its sequence (requestPlateLoopCancel). The loop
      // drivers poll this predicate before every station solve and return a cancelled result.
      // E19 run window (round 2), the plate-auto pattern: once it is true, the station marks
      // (onProgress) and every CG iteration or GPU chunk of a Uniform station's solve (the
      // backend's monitor) throw SolveCancelled, on this thread; runPlateLoop and
      // runSecondaryLoop catch nothing, so it reaches the catch below and the job publishes
      // nothing. A loop runs one solve per station, so none is declared a single solve. Declared
      // before the try: the MonitorScope dies first.
      auto shouldCancel = [this, loopSeq, loopToken]() {
        return loopCancelSeq_.load(std::memory_order_acquire) >= loopSeq || plateCancellationRequested(loopToken);
      };
      SolveTracker tracker;
      // Lead ruling 50: an engine "done" is never published by the loop lane (the loop drivers
      // report station marks only today); the job's end is what closes the window.
      auto onProgress = [this, loopToken, &shouldCancel](std::optional<double> pct, const std::string& msg) {
        if (shouldCancel()) throw cryo::conduction::SolveCancelled{};
        if (msg == cryo::plate::kDoneProgressNote) return;
        publishProgress(pct, msg, loopToken);
      };
      const auto monitor = [this, loopToken, &shouldCancel, &tracker](const cryo::conduction::SolveIteration& report) {
        if (shouldCancel()) throw cryo::conduction::SolveCancelled{};
        if (const std::optional<SolveProgress> solve = tracker.onReport(report, false))
          publishSolve(loopToken, *solve);
      };
      cryo::PropsAPI* p = props();
      if (p != nullptr) {
        PlateLoopPrepResult prep =
            preparePlateLoopRun(*p, loopJob, loopCycleSpec ? &*loopCycleSpec : nullptr);
        if (!prep.ok) {
          const std::string message =
              prep.warnings.empty() ? std::string("loop property tables could not be built")
                                    : prep.warnings.front().message;
          result = std::make_shared<cryo::PlateLoopResult>(
              errorPlateLoopResult(message, std::move(prep.warnings)));
        } else {
          // E15/M3: a fromCycle sink takes the cycle door (the compiled graph + this worker's
          // props); every other spec runs the shipped door unchanged.
          const bool fromCycle = prep.spec.secondary.has_value() &&
                                 prep.spec.secondary->sink.kind == cryo::SinkKind::FromCycle &&
                                 loopCycleSpec.has_value();
          publishProgress(std::nullopt, "solving plate loop", loopToken, cryo::app::PlateBackendJobPhase::Solving);
          cryo::PlateLoopResult res;
          try {
            cryo::conduction::ConductionBackend* be = conductionBackend(engines.loop);
            const MonitorScope scope(be, monitor);
            res = fromCycle ? cryo::coupled::runSecondaryLoop(prep.spec, prep.tables, *loopCycleSpec,
                                                              *p, be, onProgress, shouldCancel)
                            : cryo::coupled::runPlateLoop(prep.spec, prep.tables, be, onProgress,
                                                          shouldCancel);
          } catch (const cryo::conduction::SolveCancelled&) {
            releaseAfterCancel();
            solveCancelled = true;
            res = errorPlateLoopResult("cancelled");  // placeholder; never published
          } catch (const std::bad_alloc&) {
            resetBackendAfterOutOfMemory();
            res = errorPlateLoopResult(kOutOfMemoryError, outOfMemoryWarnings());
          }
          remapLoopCoolantWarnings(prep, res);  // E15/M1: no-op on a HEOS table
          // Prep warnings ride AFTER the lane's own (the prepareChannelsRun append discipline).
          for (cryo::SimWarning& w : prep.warnings) res.warnings.push_back(std::move(w));
          const cryo::PlateSimResult* completedAdaptive=nullptr;
          bool adaptiveRequested=false;
          for(const auto& branch:prep.spec.branches)for(const auto& station:branch.stations)
            adaptiveRequested=adaptiveRequested||(station.input.discretization&&station.input.discretization->mode==cryo::DiscretizationMode::Adaptive);
          for(const auto& branch:res.branches)for(const auto& station:branch.stations)
            if(station.plate.adaptive)completedAdaptive=&station.plate;
          publishEngineDesc(completedAdaptive,adaptiveRequested);
          result = std::make_shared<cryo::PlateLoopResult>(std::move(res));
        }
      } else {
        result = std::make_shared<cryo::PlateLoopResult>(errorPlateLoopResult(
            "loop of plates unavailable — the CoolProp backend failed to initialize."));
      }
#else
      (void)loopJob;
      (void)loopCycleSpec;
      (void)loopSeq;
      result = std::make_shared<cryo::PlateLoopResult>(errorPlateLoopResult(
          "loop of plates unavailable — this shell was built without CoolProp. Rebuild with "
          "CRYO_BUILD_COOLPROP=ON."));
#endif
      }
      std::unique_lock<std::mutex> lk;
      if (retirePlateJob(loopToken, solveCancelled, lk)) {
        doneLoopResult_ = std::move(result);
        doneLoopToken_ = loopToken;
        hasLoopResult_ = true;
      }
    }

    // ---- transient: build the pool seed table (worker owns props), then march (E9/α) ----------
    if (doTransient) {
      publishProgress(std::nullopt, "preparing transient setup...", transientToken);
      const auto cancellationRequested = [this, transientSeq]() {
        return transientCancelSeq_.load(std::memory_order_acquire) >= transientSeq;
      };
      // Per-step progress + cooperative cancel (D-E9-12): pct = 100·stepIndex/totalSteps ("t=… s"
      // note). The publishProgress pct contract is 0..100 on EVERY lane (the plate/coupled solves
      // already publish 0..100; the transient lane published 0..1 until the 2026-08-10 review —
      // the crash-report breadcrumb and any cross-lane consumer read one scale now).
      // Returning false stops the march after this step ⇒ a well-formed partial (cancelled = true).
      auto onStep = [this, transientToken, transientSeq](
                        int64_t stepIndex, int64_t totalSteps, double tS,
                        const cryo::plate::TransientStepScalars&) -> bool {
        const double pct =
            totalSteps > 0 ? 100.0 * static_cast<double>(stepIndex) / static_cast<double>(totalSteps)
                           : 0.0;
        char note[48];
        std::snprintf(note, sizeof(note), "t = %.4g s", tS);
        publishProgress(pct, note, transientToken);
        // Sequence-scoped cancel: continue iff no cancel at/after THIS job's submit has fired.
        return transientCancelSeq_.load(std::memory_order_acquire) < transientSeq;
      };

      // Retain the resolved liquid inlet and table with the run so replay sees identical properties.
      cryo::plate::TransientInput runInput = std::move(transientJob);
      std::optional<cryo::SatTable> seedTable;
      const bool needsBathPrep = runInput.plate.wettedMode == cryo::WettedMode::Bath &&
                                 runInput.plate.bath.has_value() &&
                                 runInput.plate.bath->family == cryo::BathFamily::NucleatePool &&
                                 !cryo::plate::bathFluidUsesTable(runInput.plate.bath->fluid);
      const bool needsPrep = (runInput.plate.wettedMode == cryo::WettedMode::FloodedPool &&
                              runInput.plate.flooded.has_value()) ||
                             needsBathPrep || (runInput.plate.channels &&
                                 runInput.plate.channels->phase == cryo::ChannelPhase::SinglePhase);
#ifdef CRYO_HAVE_COOLPROP
      PlatePrepResult waterPrep;
#endif
      cryo::plate::PoolDynamics poolDynStorage;
      const cryo::plate::PoolDynamics* poolDyn = nullptr;
      bool cancelledDuringSetup = cancellationRequested();
      if (needsPrep && !cancelledDuringSetup &&
          !cryo::plate::plateDiscretizationRefusal(runInput.plate)) {
#ifdef CRYO_HAVE_COOLPROP
        cryo::PropsAPI* p = props();
        if (p != nullptr) {
          publishProgress(std::nullopt, "preparing transient property table...", transientToken);
          PlatePrepResult prep = prepareTransientPlateRun(*p, runInput, transientFluid ? &*transientFluid : nullptr);
          runInput.plate = std::move(prep.input);
          seedTable = std::move(prep.table);
          runInput.liquidTable = std::move(prep.liquidTable);
          if (runInput.plate.channels) {
            waterPrep.coolantDomeless = prep.coolantDomeless;
            if (prep.coolantDomeless) waterPrep.liquidTable = runInput.liquidTable;
            waterPrep.warnings = std::move(prep.warnings);
          }
          cancelledDuringSetup = cancellationRequested();
          // E9/β (D-E9β-2/6): a DYNAMIC pool march gets the SHARED run context — the wider
          // table + stage-1 capacity + Pe(Q)-inversion hook (one builder with the CLI, so
          // UI-Run and --run-transient agree). A failed capacity evaluation degrades to the
          // sealed-vessel march (the engine badges honestly) rather than wedging the worker.
          if (!cancelledDuringSetup &&
              transientSpec.pool.posture == cryo::plate::PoolPosture::Dynamic) {
            const auto onSetupPhase = [this, transientToken](const char* note) {
              publishProgress(std::nullopt, note, transientToken);
            };
            TransientPoolRunContext pctx =
                buildTransientPoolRunContext(*p, runInput.plate, transientCycleSpec,
                                             cancellationRequested, onSetupPhase);
            cancelledDuringSetup = pctx.cancelled || cancellationRequested();
            if (!pctx.capacityLine.empty())
              std::fprintf(stderr, "[solver] transient: %s\n", pctx.capacityLine.c_str());
            if (pctx.failed)
              std::fprintf(stderr, "[solver] transient: %s\n", pctx.error.c_str());
            if (pctx.table.has_value()) seedTable = std::move(pctx.table);
            if (!pctx.failed && pctx.haveDynamics) {
              poolDynStorage = std::move(pctx.dynamics);
              poolDyn = &poolDynStorage;
            }
          }
        }
#endif
      }

      cancelledDuringSetup = cancelledDuringSetup || cancellationRequested();
      cryo::plate::TransientResult res;
      bool outOfMemory = false;
      // E19 run window (round 2, P8): every conduction solve of the march (the seed's and each
      // step's) reports to this monitor on this thread. Once the march's sequence is cancelled it
      // throws SolveCancelled, which runTransient takes as a cancel of the seed (ok, cancelled,
      // empty series) or of the step it is in (the completed steps): the result is published
      // and retained as today's cancel between steps is, and nothing is released (the partial
      // keeps its scrub context; lead ruling 25). Each report is published under the transient
      // token as the solve in progress; a march runs one solve per step, so none is a single
      // solve. onStep and onSetupPhase stay non-throwing. Declared before the try: the
      // MonitorScope dies first.
      SolveTracker tracker;
      const auto monitor = [this, transientToken, &cancellationRequested,
                            &tracker](const cryo::conduction::SolveIteration& report) {
        if (cancellationRequested()) throw cryo::conduction::SolveCancelled{};
        if (const std::optional<SolveProgress> solve = tracker.onReport(report, false))
          publishSolve(transientToken, *solve);
      };
      bool stoppedBySolveCancel = false;
      if (cancelledDuringSetup) {
        // Setup has no completed seed/step to retain, but cancellation is still a successful
        // transport completion — never an error-shaped march failure.
        res.ok = true;
        res.cancelled = true;
        publishProgress(std::nullopt, "cancelled during setup", transientToken);
      } else {
        publishProgress(0.0, "marching transient...", transientToken);
        try {
          cryo::conduction::ConductionBackend* be = conductionBackend(engines.transient);
          const MonitorScope scope(be, monitor);
          if (runInput.plate.discretization &&
              runInput.plate.discretization->mode == cryo::DiscretizationMode::Adaptive)
            res = cryo::plate::runAdaptivePlateTransient(runInput, transientSpec, onStep, cancellationRequested, seedTable,be);
          else
            res = cryo::plate::runTransient(runInput, transientSpec, onStep, seedTable,
                                            be, 0, poolDyn, cancellationRequested);
        } catch (const cryo::conduction::SolveCancelled&) {
          // Backstop only (lead ruling 25): runTransient catches first, and the Adaptive march
          // calls no backend solve. If one ever arrives here it gets the set-up cancel's result
          // (ok, cancelled, empty) and, like it, retains no scrub context.
          res = cryo::plate::TransientResult{};
          res.ok = true;
          res.cancelled = true;
          stoppedBySolveCancel = true;
        } catch (const std::bad_alloc&) {
          resetBackendAfterOutOfMemory();
          res = outOfMemoryTransientResult();
          outOfMemory = true;  // nothing to replay: no scrub context is retained
        }
        publishEngineDesc(&res.lastStep,runInput.plate.discretization&&runInput.plate.discretization->mode==cryo::DiscretizationMode::Adaptive);
      }
#ifdef CRYO_HAVE_COOLPROP
      remapCoolantWarnings(waterPrep, res.warnings);
      remapCoolantWarnings(waterPrep, res.lastStep.warnings);
      res.warnings.insert(res.warnings.end(), waterPrep.warnings.begin(), waterPrep.warnings.end());
#endif
      auto shared = std::make_shared<cryo::plate::TransientResult>(std::move(res));

      // Retain the replay context for scrub re-marches (worker-thread-only; the pure re-march
      // rebuilds prep + frozen seed + schedule from these). The seed table rides along: pool
      // rigs re-run their frozen seed inside remarchFieldAtStep, and byte-equality requires the
      // SAME table the march used (Lane B's post-85d4d17 signature).
      if (!cancelledDuringSetup && !outOfMemory && !stoppedBySolveCancel) {
        lastTransientInput_ = std::move(runInput);
        lastWaterBackend_ = lastTransientInput_.liquidTable && !injectedBackend_.load() ? backend_ : nullptr;
        lastTransientSpec_ = transientSpec;
        lastTransientTable_ = std::move(seedTable);
        lastTransientResult_ = shared;
        lastTransientToken_ = transientToken;  // F-3: scrubs must present this token to be served
        hasLastTransient_ = true;
      }

      std::lock_guard<std::mutex> lk(m_);
      doneTransientCancelled_ = shared->cancelled;
      doneTransientResult_ = std::move(shared);
      doneTransientToken_ = transientToken;
      hasTransientResult_ = true;
    }

    // ---- scrub: re-march the full field at a series index from the retained last run (E9/α) ---
    if (doScrub) {
      std::vector<double> field;
      std::shared_ptr<const cryo::PlateSimResult> adaptiveResult;
      // F-3 stale-context guard: serve only a scrub minted for the retained march's run
      // generation (token equality; both-nullopt = legacy token-less pairing). A context
      // retained across a design load answers a new-generation scrub with the refusal shape
      // (empty field), never the old design's physics.
      if (hasLastTransient_ && lastTransientResult_ && scrubToken == lastTransientToken_) {
        if (lastTransientResult_->adaptiveRun) {
          // Replay uses the run's owned executor, independent of the worker's
          // current preference. Shutdown can interrupt a long remarch safely.
          auto replay=cryo::plate::replayAdaptivePlateTransient(*lastTransientResult_,scrubStep,[this] {
            std::lock_guard<std::mutex> lock(m_);return stop_;
          });
          publishEngineDesc(&replay,true);
          if (replay.ok) adaptiveResult=std::make_shared<const cryo::PlateSimResult>(std::move(replay));
        } else {
          field = cryo::plate::remarchFieldAtStep(lastTransientInput_, lastTransientSpec_,
                                                *lastTransientResult_, scrubStep,
                                                lastTransientTable_, lastWaterBackend_ ? lastWaterBackend_.get() :
                                                    conductionBackend(engines.scrub), 0, [this] {
                                                  std::lock_guard<std::mutex> lock(m_); return stop_;
                                                });
          publishEngineDesc();
        }
      }
      auto sharedField = std::make_shared<std::vector<double>>(std::move(field));
      std::lock_guard<std::mutex> lk(m_);
      doneScrubStep_ = scrubStep;
      doneScrubField_ = std::move(sharedField);
      doneScrubAdaptiveResult_ = std::move(adaptiveResult);
      doneScrubToken_ = scrubToken;
      hasScrubResult_ = true;
    }

    // Submission sets busy before returning. Keep it true across batch boundaries whenever
    // another mailbox was filled while this batch ran; only clear under the mailbox lock.
    {
      std::lock_guard<std::mutex> lk(m_);
      const bool pending = hasPreparationJob_ || hasJob_ || hasAutoJob_ || hasCoupledJob_ || hasLoopJob_ ||
                           hasCycleJob_ || hasBootJob_ || hasTransientJob_ || hasScrubJob_;
      busy_.store(pending, std::memory_order_release);
    }
  }
}

}  // namespace cryostudio
