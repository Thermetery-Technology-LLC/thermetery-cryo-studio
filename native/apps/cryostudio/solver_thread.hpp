// ============================================================================================
// solver_thread.hpp — N3.3: run the CHT solve OFF the UI thread; N5.1: run the CYCLE solve
// off it too ("the worker owns props").
//
// A single dedicated worker thread services independent coalescing mailbox families. The
// interactive AppState admits one top-level cycle-or-plate job at a time and sends its
// generation token through this transport; legacy headless gates may submit without a token.
//
//   PLATE (N3.3): pulls the latest submitted PlateSimInput (newest job wins — rapid param
//   edits don't pile up N solves), runs simulatePlate, and publishes the result as
//   shared_ptr<const PlateSimResult>. Progress (pct + note + source token) is published
//   atomically so a stale generation cannot be mistaken for the current owner.
//
//   CYCLE (N5.1): pulls the latest submitted SystemSpec (+ the refrigerants whose saturation
//   domes the caller wants for P-h diagrams), lazily creates the CoolProp props backend ONCE
//   (thread-confined to the worker — mirrors "the worker owns props"), runs solveSystem, then
//   fetches any not-yet-cached domes (per-dome failure is non-fatal, mirroring the web
//   runCycle), and publishes a CycleDone. A boot job publishes props->fluids() (N5.2 chrome).
//
// The job kinds have SEPARATE pending/done slots and coalesce independently: a plate and a
// cycle job may be pending at once. The single worker processes ONE job at a time; when both
// are pending it drains cycle first then plate (order does not matter — each is idempotent).
// The UI thread polls takeResult()/takeCycleResult()/takeFluids() once per frame; it NEVER
// touches Vulkan from the worker (the only cross-thread payloads are CPU-side results).
//
// CONDUCTION BACKEND: the worker owns one lazily-created conduction backend (default CPU;
// setBackendPreference(Gpu) (any time; applied at the next solve) opts a session into the Vulkan-f64
// engine, which degrades to CPU with a fallbackReason when no shaderFloat64 device exists —
// conduction.hpp D-N6). Results stay deterministic either way: the CPU engine is thread-count-
// invariant (D-N5) and the GPU engine is byte-deterministic per device, so a fixed preference
// byte-matches the synchronous solve made with the SAME preference (the --plate-async gate).
// Coalescing keeps each queue bounded to one pending job. N5.1 added the cycle solve strictly
// beside the plate solve; later ownership work added token metadata and atomic progress
// attribution without changing either solver's arithmetic.
//
// MID-SOLVE CANCEL (E19 run window): a cancelled plate-auto, coupled or loop job stops at its
// next stage mark, CG iteration (CPU) or chunk boundary (GPU). The lane installs a SolveMonitor
// on the conduction backend and both it and the progress callback throw
// cryo::conduction::SolveCancelled once the job is cancelled; the lane catches it, frees what the
// backend retained, and publishes nothing. The same monitor feeds the measured SolveProgress of
// the snapshot. A cancelled transient march stops the same way inside its seed or step solve
// (round 2, P8), but runTransient takes the throw as a cancel and the lane publishes the
// completed steps, as a cancel between steps does, and releases nothing. The legacy, scrub,
// cycle and boot lanes keep their own checkpoints (a running conduction solve there finishes);
// since P9 the legacy plate and scrub lanes also stop inside a Uniform plate preparation
// (voxelize, void classification), where simulatePlate and the re-march poll their predicate.
//
// COOLPROP: the cycle/boot paths need the props backend, guarded on CRYO_HAVE_COOLPROP. Built
// WITHOUT CoolProp, submitCycle still publishes an error-shaped SystemResult ("rebuild with
// CRYO_BUILD_COOLPROP=ON") and submitBoot fails the engine — the app compiles either way.
// cryo/props.hpp is a pure contract header (no CoolProp linkage) so the types are always
// available; only makeCoolPropBackend/solveSystem/saturationDome calls are guarded.
// ============================================================================================
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "cryo/app/engine_coordinator.hpp"
#include "cryo/app/plate_backend_contract.hpp"
#include "cryo/conduction.hpp"  // ConductionBackend + BackendPreference (D-N6 factory)
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/transient.hpp"  // E9/α: TransientInput/TransientSpec/TransientResult/runTransient
#include "cryo/plate_loop.hpp"  // E13/P2: PlateLoopSpec/Tables/Result (plain core types, CoolProp-free)
#include "cryo/props.hpp"  // PropsAPI, SaturationDome, FluidInfo (contract types — no CoolProp linkage)
#include "run_progress.hpp"  // E19 run window: SolveProgress (pure, ImGui-free)
#include "ui/platelab/loop_panel_model.hpp"  // E18 2F.5: ui::CoolantPreview (plain data, no ImGui)

namespace cryostudio {

#ifdef CRYO_HAVE_COOLPROP
// N7: worker-side channels prep — 1:1 port of engine.worker/channelsPrep.ts prepareChannelsRun.
// NEVER throws (all PropsAPI failures caught). When input.channels is present it builds the E1
// saturation table over [0.4·P, 1.6·P] via buildSatTable (default n = 128 knots, the DEFAULT_N
// channelsPrep.ts relies on) and, when channels.inletQuality is set, resolves inletEnthalpy =
// hF + x·hfg on a COPY of the input (the original is never mutated). A failed build returns
// table = nullopt (the caller solves E0) plus buildSatTable's own warnings; a thrown non-Props
// failure yields a critical CHANNEL_TABLE_MISSING warning ("prepareChannelsRun('{fluid}'):
// {message}"). Shared by the worker (submitPlateAuto) AND the headless --run-plate sync path.
struct ChannelsPrepResult {
  cryo::PlateSimInput input;             ///< the (possibly copied) input to hand simulatePlate.
  std::optional<cryo::SatTable> table;   ///< nullopt ⇒ E0 (absent channels or a failed build).
  std::vector<cryo::SimWarning> warnings;
};
ChannelsPrepResult prepareChannelsRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input);
// E4/P2: worker-side flooded prep — 1:1 port of channelsPrep.ts prepareFloodedRun. Builds the
// pool saturation table over the same [0.4·P, 1.6·P]/128-knot policy when the input is a
// floodedPool with a resolved pool spec; otherwise verbatim pass-through (no table, no
// warnings). Shared by the worker (submitPlateAuto) AND the headless --run-plate sync path
// (Gate-P2 review fix — the sync path previously prepped channels only, leaving flooded
// designs unable to run --run-plate/--plate-async/--check-input-vs-lower).
ChannelsPrepResult prepareFloodedRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input);

// E7α bath app wiring (cap-review MAJOR 1, resolved at integration): worker-side bath prep — 1:1
// port of channelsPrep.ts prepareBathRun (the prepareFloodedRun twin, D-E7-4). Not a bath input
// (or `bath` absent) ⇒ verbatim pass-through (the engine's BATH_SOURCE_MISSING case);
// naturalConvection (dry-ice/IPA) ⇒ pass-through (the IPA liquid table is hardcoded inside
// simulatePlate); an embedded-table nucleatePool fluid (E7ε, e.g. Novec 649) ⇒ pass-through (the
// engine supplies the embedded BathSatTable). Otherwise builds the nucleatePool pool SatTable
// over the same [0.4·P, 1.6·P]/128-knot policy as flooded/channels, centered on the open-pot
// pressure (absent ⇒ 101325 Pa). A build failure returns table = nullopt + the BUILDER's own
// warnings; a thrown failure yields a critical CHANNEL_TABLE_MISSING ("prepareBathRun('{fluid}'):
// {message}"). The ENGINE (runBath) owns the terminal BATH_TABLE_MISSING when the table is
// absent — this prep never emits it (mirror of the web discipline). NEVER throws.
ChannelsPrepResult prepareBathRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input);

// E7ζ: worker-side supercritical (sCO2) prep — 1:1 port of channelsPrep.ts
// prepareSupercriticalRun (D-E7-25/26, review contracts#1). Reads Pcrit(fluid); when the operating
// pressure is at/below it, emits a CRITICAL SC_SUBCRITICAL_PRESSURE and returns no table (the
// refusal — the engine dispatch then falls through to the bare E0 result carrying NEITHER e7-sc
// provenance NOR SC_EXPERIMENTAL, exactly as the web). Otherwise builds the dense deterministic
// SupercriticalPropTable over the worker RANGE band [Tin, max(Tin+60, T(h_in+1.5·ΣP/ṁ)+100)] via
// CoolProp wrapped as an ScPropsSource (PropsError → NaN, the web row-drop equivalent), resolves
// inletEnthalpy off the low knot on a COPY of the input, and returns the table. ΣP is rect PLUS
// source-body power ONLY when some body is a mesh-backed component (native-only, E14/M4 — the web
// has no bodies under channels; box-only body designs keep v0.10.0's rect-only band). This prep is
// the SOLE emitter of the SC no-table warnings (the recorded deviation from the
// dispatch-is-sole-emitter rule — it needs Pcrit, which the CoolProp-free plate module cannot
// read). NEVER throws.
struct SupercriticalPrepResult {
  cryo::PlateSimInput input;
  std::optional<cryo::SupercriticalPropTable> scTable;  ///< nullopt ⇒ E0 (refusal or failed build).
  std::vector<cryo::SimWarning> warnings;
};
SupercriticalPrepResult prepareSupercriticalRun(cryo::PropsAPI& props,
                                                const cryo::PlateSimInput& input);

// E7β app wiring (the δ-final deferred BLOCKER, resolved at integration): worker-side single-phase
// prep — 1:1 port of channelsPrep.ts prepareSinglePhaseRun (D-E7-8/D-E7-9). Builds the subcooled
// LiquidPropTable over [Tin, Tin + max(10, 1.5·ΣP/(ṁ·cp(Tin)))] K at the operating pressure (the
// worker RANGE policy, ΣP = rect plus source-body power when some body is a mesh-backed component,
// native-only E14/M4 — box-only body designs keep the rect-only span; the builder clamps the top
// to Tsat(P) − 0.5 K so every row is unambiguously liquid). FAITHFUL port including the guards
// the golden-test mirror deliberately omits (the lo>0 / hi>lo range refusal, the per-point
// props-failure row-drop, the ≥4-valid-points floor). Resolves
// inletTemperature → inletEnthalpy off the built table's low knot on a COPY (never mutates).
// DEDUP (β-review contracts#1): this prep NEVER emits SP_PROPS_RANGE — every failure path returns a
// null table (the caller's simulatePlate dispatch is the SOLE emitter of the one critical
// SP_PROPS_RANGE and degrades to the uniform-h solve). NEVER throws.
struct SinglePhasePrepResult {
  cryo::PlateSimInput input;
  std::optional<cryo::LiquidPropTable> liquidTable;  ///< nullopt ⇒ E0 (failed build / bad inputs).
  std::vector<cryo::SimWarning> warnings;  ///< empty on the Water path (the dedup rule); COOLANT_* on an authored fluid.
  /// E15/M0 (D-E15-3): true IFF the table was built for a dome-less kind (INCOMP / library /
  /// custom) — its Tsat is the validity ceiling and remapCoolantWarnings keys on it.
  bool coolantDomeless{false};
};
// E15/M0 (D-E15-2/4): `fluid` is the channels card's authored CoolantFluidSpec; nullptr ⇒ the
// shipped path — channels.refrigerant ("Water") through the HEOS arm, byte-identical.
SinglePhasePrepResult prepareSinglePhaseRun(cryo::PropsAPI& props,
                                            const cryo::PlateSimInput& input,
                                            const cryo::CoolantFluidSpec* fluid = nullptr,
                                            bool transient = false);

// Unified channels/flooded prep dispatcher — the native mirror of engine.worker.ts runPlate's
// phase dispatch (review contracts#1). Both native app seams (the doAuto worker path and the
// headless plate_e2e_cli sync path) call this so neither can silently E0 a phase-carrying spec:
//   * channels present ⇒ EXHAUSTIVE switch on channels.phase (no default — a future ChannelPhase
//     fails to compile): Supercritical ⇒ prepareSupercriticalRun (the sc table + refusal);
//     SinglePhase ⇒ prepareSinglePhaseRun (the Water LiquidPropTable — the δ-final BLOCKER wiring,
//     so the waterblock preset genuinely solves single-phase in the app instead of E0-ing);
//     TwoPhase ⇒ prepareChannelsRun (the two-phase SatTable).
//   * otherwise ⇒ prepareFloodedRun (the pool SatTable; pass-through when not a resolved pool).
// The result carries WHICHEVER table the phase produced; the caller passes all three slots into
// simulatePlate (at most one is engaged). Invalid/unavailable discretization refuses before
// property queries with an E16 critical warning; the caller returns that refusal. NEVER throws.
struct PlatePrepResult {
  cryo::PlateSimInput input;
  std::optional<cryo::SatTable> table;                  ///< two-phase / flooded path.
  std::optional<cryo::LiquidPropTable> liquidTable;     ///< E7β single-phase path.
  std::optional<cryo::SupercriticalPropTable> scTable;  ///< E7ζ supercritical path.
  std::vector<cryo::SimWarning> warnings;
  bool coolantDomeless{false};  ///< E15/M0: carried from SinglePhasePrepResult (see there).
};
PlatePrepResult preparePlateRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input,
                                const cryo::CoolantFluidSpec* fluid = nullptr, bool transient = false);
PlatePrepResult prepareTransientPlateRun(cryo::PropsAPI& props, const cryo::plate::TransientInput& input,
                                         const cryo::CoolantFluidSpec* fluid = nullptr);

// E15/M0 (D-E15-3): the prep-OWNED warning mapping for a dome-less coolant table, applied to the
// solve's own warnings at BOTH seams (the doAuto worker path and the headless plate_e2e_cli sync
// path) BEFORE the prep warnings are appended: SP_BOILING_ONSET (the closure's `peakWallT >
// table.Tsat` test, unchanged) becomes COOLANT_TABLE_CEILING — the wall crossed the fluid's
// property-validity ceiling, not a boiling point — and SP_HIGH_EXIT_DT (whose text names a
// subcooling to Tsat) is dropped. A no-op unless prep.coolantDomeless (the Water path is
// byte-identical). Exposed for cryostudio::solver_thread.
void remapCoolantWarnings(const PlatePrepResult& prep, std::vector<cryo::SimWarning>& warnings);

// E13/P2 (D-E13-14): the ONE table-build + inlet-resolution site for a loop of plates, beside
// preparePlateRun because this TU owns buildAppLiquidPropTable. ONE table set per loop:
//   * TwoPhase ⇒ buildSatTable over [0.4, 1.6]·P_in at 128 knots with Full columns (exactly
//     prepareChannelsRun's band, so a 1 × 1 channels loop is byte-identical to the plain run),
//     and an authored quality resolves as h = hF + clamp(x, 0, 1)·hfg off that table.
//   * SinglePhase ⇒ buildAppLiquidPropTable over [T_in, T_in + max(10, 1.5·ΔT_est)] where the
//     ΔT estimate is widened by the BRANCH COUNT (at the equal split the whole longest chain
//     must fit the table, not one plate's rise), then inlet.enthalpy = table->h.front().
// Property refusal is critical LOOP_TABLE_MISSING; method/schema refusal uses an E16 critical
// warning before querying props. Every refusal sets ok = false. NEVER throws.
struct PlateLoopPrepResult {
  cryo::PlateLoopSpec spec;                  ///< inlet.enthalpy resolved; stations untouched.
  cryo::PlateLoopTables tables;
  std::vector<cryo::SimWarning> warnings;    ///< LOOP_TABLE_MISSING (critical) on failure.
  bool ok{false};
  /// E15/M1: the loop's liquid table is dome-less (`Tsat` is a validity ceiling) — set by the
  /// secondary-loop prep from the builder's verdict; false on every pre-E15 path. Declared LAST.
  bool coolantDomeless{false};
};
/// E15/M3: `cycleSpec` (the compiled Builder graph) is REQUIRED for a `fromCycle` sink — the prep
/// anchors the coolant table at the evaporating temperature an imposed-load solve of the cycle
/// reaches at the loop's authored load, minus kFromCycleAnchorMarginK (the chiller outlet can
/// never undercut the coupled T_e, and that T_e is set by the compressor's capacity at the load,
/// not by the Builder's authored medium). Null on every other path (byte-identical).
PlateLoopPrepResult preparePlateLoopRun(cryo::PropsAPI& props, const cryo::PlateLoopSpec& spec,
                                        const cryo::SystemSpec* cycleSpec = nullptr);

// E15/M1: the loop twin of remapCoolantWarnings — applied to EVERY station's own `plate.warnings`
// (never hoisted) at both seams after runPlateLoop, a no-op unless prep.coolantDomeless (the
// shipped HEOS loop tables keep their bytes). The loop-level LOOP_* rows are untouched.
void remapLoopCoolantWarnings(const PlateLoopPrepResult& prep, cryo::PlateLoopResult& result);

// E18 2F.5 (spec 2F, "Custom editor and property preview"): the Loop card's property preview,
// beside preparePlateLoopRun because it reads the SAME table: buildCoolantTable(props, spec, P,
// anchor, anchor + kSpMinSpanK) — the prep's own builder, floor and minimum span — and returns its
// knot 0 (the state the prep anchors the run at; the knot grid starts at the floor, so knot 0 does
// not depend on the span top), its freezeT, its validity ceiling when dome-less, and the builder's
// COOLANT_* rows. It adds no refusal of its own: the card decides the freeze advisory from
// (anchor, freezeT). NEVER throws. Display only: called on the worker by the preview mailbox (the
// worker owns PropsAPI), never by a run.
ui::CoolantPreview previewCoolant(cryo::PropsAPI& props, const cryo::CoolantFluidSpec& spec,
                                  double pressure, double anchorK);
#endif  // CRYO_HAVE_COOLPROP

// E18 2F.5: the CoolProp-FREE preview route, built in every configuration: library and custom
// fluids, whose builders (cryo_coolant) need no PropsAPI, are previewed on the calling (UI)
// thread over the same [anchor, anchor + 10 K] span. nullopt for the CoolProp and INCOMP kinds,
// which only the worker may preview (ui::coolantPreviewOnWorker).
std::optional<ui::CoolantPreview> previewCoolantWithoutProps(const cryo::CoolantFluidSpec& spec,
                                                             double pressure, double anchorK);

cryo::app::PlatePreparationReport preparePlateReport(const cryo::PlateSimInput&,
    const std::string& physicalRevision, const std::function<bool()>& cancelled = {});

class SolverThread {
 public:
  SolverThread();
  ~SolverThread();
  SolverThread(const SolverThread&) = delete;
  SolverThread& operator=(const SolverThread&) = delete;

  struct PreparationDone {
    cryo::app::PlatePreparationReport report;
    cryo::app::EngineJobToken token;
  };
  void submitPlatePreparation(cryo::PlateSimInput, cryo::app::EngineJobToken, std::string physicalRevision);
  std::optional<PreparationDone> takePlatePreparationResult();

  // -- legacy explicit-sat-table plate mailbox (N3.3) -----------------------------------------
  // Submit a plate job (UI thread). Coalescing: replaces any not-yet-started pending plate job.
  // `table` is the E1 saturation table (nullopt ⇒ E0).
  void submit(cryo::PlateSimInput input, std::optional<cryo::SatTable> table,
              std::optional<cryo::app::EngineJobToken> token = std::nullopt);

  struct Done {
    std::shared_ptr<const cryo::PlateSimResult> result;
    std::optional<cryo::app::EngineJobToken> token;
    std::string backend{};  // actual execution; empty if preparation refused before solving
  };
  // Poll (UI thread): the most recently finished plate solve since the last call, or nullopt.
  // Clears the ready flag so each finished solve is returned exactly once.
  std::optional<Done> takeResult();

  // -- plate-auto mailbox (N7) — added BESIDE the plate mailbox -------------------------------
  // Submit a plate job whose E1 saturation table is built ON THE WORKER ("the worker owns
  // props"): when input.channels is present the worker runs prepareChannelsRun via its
  // thread-confined props backend, then simulatePlate with the prep result (prep warnings
  // appended AFTER the solve's own — result.warnings.push(...prep.warnings)). Channels absent ⇒
  // a plain E0 solve (no props needed). COOLPROP-off + channels present ⇒ an error-shaped result
  // (rebuild-with-CoolProp message). Coalescing: replaces any not-yet-started auto job. The
  // legacy submit()/takeResult() solve path above is byte-preserved (the --solve-async gate is
  // the tripwire); optional source-token metadata is additive.
  // E15/M0: `fluid` is the channels card's authored coolant (absent ⇒ the shipped Water path).
  void submitPlateAuto(cryo::PlateSimInput input,
                       std::optional<cryo::app::EngineJobToken> token = std::nullopt,
                       std::optional<cryo::CoolantFluidSpec> fluid = std::nullopt);
  // Poll (UI thread): the most recently finished plate-auto solve since the last call. Reuses
  // the Done shape (result + ownership token).
  std::optional<Done> takePlateAutoResult();
  // Cancels exactly a known queued/captured plate generation: its result is never published,
  // and a plate-auto, coupled or loop job stops at its next stage mark, CG iteration or GPU
  // chunk (the legacy plate lane stops inside a Uniform plate preparation or at its own
  // checkpoints; a running conduction solve there finishes).
  // An old/unknown token cannot cancel a later job. UI also releases its claim with
  // AppState::cancelRunPlate. Untokened legacy jobs are unaffected.
  bool requestPlateCancel(const cryo::app::EngineJobToken& token);
  /// True while `token` is queued or running on the worker. A cancelled job turns false exactly
  /// when the worker has dropped it (after it released what it held).
  bool plateJobLive(const cryo::app::EngineJobToken& token) const;

  // -- coupled solve-for-power mailbox (v0.5, D-V5-1) — beside the plate-auto mailbox ----------
  // Submit a coupled plate job: the worker runs cryo::coupled::runCoupledPlate, which owns the
  // whole pipeline ("the worker owns props") — the per-candidate cycle re-solve, the EOS pool
  // SatTable build, and the forward E4 plate solve — via the thread-confined props backend and the
  // session conduction backend (props() + conductionBackend()). `cycleSpec` is the compiled graph
  // (loops[COLD_LOOP_INDEX].evaporator overridden per candidate); `commandedChargeKg` = compressor
  // refrigerantCharge/1000 (nullopt ⇒ no per-candidate chargeInverse). COOLPROP-off ⇒ an
  // error-shaped result (rebuild-with-CoolProp message). Coalescing: replaces any not-yet-started
  // coupled job. The coupled module reports stage notes on its forward solves, and on every probe
  // of the cycle-backed solve-for (detail::solveCycleHtcPower passes onProgress into each probe's
  // simulatePlate, so those probes report "done" and the next probe's stage notes mid-run; the
  // other paths' probes are silent), carried through the same progress transport as the plate
  // paths; the solve progress (SolveProgress) of every probe and forward solve is published as
  // well, and a cancelled job's onProgress throws on any of them.
  void submitPlateCoupled(cryo::PlateSimInput input, cryo::SystemSpec cycleSpec,
                          std::optional<double> commandedChargeKg,
                          std::optional<cryo::app::EngineJobToken> token = std::nullopt);
  // Poll (UI thread): the most recently finished coupled solve since the last call. Reuses the
  // Done shape (result + ownership token).
  std::optional<Done> takeCoupledResult();

  // -- loop-of-plates mailbox (E13/P2, D-E13-17) — beside the coupled mailbox -----------------
  // Submit a loop of plates: the worker builds the ONE table set (preparePlateLoopRun — "the
  // worker owns props") and runs cryo::coupled::runPlateLoop over it with the session conduction
  // backend, publishing per-station progress through the same transport as the plate paths.
  // COOLPROP-off ⇒ an error-shaped PlateLoopResult (rebuild-with-CoolProp message). Coalescing:
  // replaces any not-yet-started loop job. The plate/coupled/transient paths are untouched.
  // E15/M3: `cycleSpec` rides with a fromCycle sink (PlateLoopRunRequest::cycleSpec) — the
  // worker's prep anchors the table from it and the closure re-solves it per iterate.
  void submitPlateLoop(cryo::PlateLoopSpec spec,
                       std::optional<cryo::app::EngineJobToken> token = std::nullopt,
                       std::optional<cryo::SystemSpec> cycleSpec = std::nullopt);
  struct LoopDone {
    std::shared_ptr<const cryo::PlateLoopResult> result;
    std::optional<cryo::app::EngineJobToken> token;
  };
  // Poll (UI thread): the most recently finished loop run since the last call, or nullopt.
  std::optional<LoopDone> takePlateLoopResult();
  // Cooperative cancel (UI thread), SEQUENCE-SCOPED exactly like requestTransientCancel: cancels
  // every loop submitted AT OR BEFORE this call. Between stations the loop driver returns its
  // cancelled result (published unless the token is cancelled too); inside a Uniform station's
  // solve the job stops at the next CG iteration or GPU chunk and publishes nothing. A cancel
  // never changes a completed station's bytes.
  void requestPlateLoopCancel();

  // -- transient run mailbox (E9/α, D-E9-12) — added BESIDE the coupled mailbox ----------------
  // Submit a transient march (UI thread). Coalescing: replaces any not-yet-started transient job.
  // The worker builds the pool SatTable when needed (floodedPool / nucleatePool bath — "the worker
  // owns props", the submitPlateAuto pattern; E0 modes need none), then runs
  // cryo::plate::runTransient with token-tagged setup phase notes and a per-step callback that
  // publishes pct = stepIndex/totalSteps + "t = … s". requestTransientCancel() is polled during
  // dynamic-pool setup between property-table operations and stage-1 cycle solves, between
  // marched steps, and (E19 run window, P8) by the backend's solve monitor at every CG iteration
  // or GPU chunk of the seed's and the steps' conduction solves, which also publishes each solve
  // in progress (SolveProgress) under the token. A setup or seed cancel publishes a successful
  // cancelled completion with no series; a march cancel publishes the well-formed partial result
  // of the completed steps.
  // Cancellation is sequence-scoped (see requestTransientCancel below), so a fresh submit is
  // never affected by a cancel aimed at an earlier march. The steady plate/coupled/cycle paths
  // are untouched.
  // E9/β (D-E9β-6): `cycleSpec` is the compiled graph for a DYNAMIC-pool march (the shell's
  // transientCycleSpec() / the CLI's PlateRunRequest.coupledCycleSpec). Consumed only when
  // spec.pool.posture == Dynamic on a flooded rig — the worker builds the wider pool table,
  // the stage-1 capacity, and the Pe(Q)-inversion hook via the SHARED
  // buildTransientPoolRunContext ("the worker owns props"). Absent ⇒ sealed-vessel semantics
  // (the engine badges TRANSIENT_POOL_NO_CYCLE); ignored entirely for frozen marches.
  void submitTransient(cryo::plate::TransientInput input, cryo::plate::TransientSpec spec,
                       std::optional<cryo::app::EngineJobToken> token = std::nullopt,
                       std::optional<cryo::SystemSpec> cycleSpec = std::nullopt,
                       std::optional<cryo::CoolantFluidSpec> fluid = std::nullopt);

  struct TransientDone {
    std::shared_ptr<const cryo::plate::TransientResult> result;
    bool cancelled{false};  ///< true ⇒ cancelled during setup or a partial captured mid-march.
    std::optional<cryo::app::EngineJobToken> token;
  };
  // Poll (UI thread): the most recently finished transient march since the last call, or nullopt.
  std::optional<TransientDone> takeTransientResult();

  // Cooperative cancel (UI thread). SEQUENCE-SCOPED (β-start N-2 discharge, delta-review NEW-1):
  // cancels every transient march submitted AT OR BEFORE this call — setup checkpoints and the
  // per-step callback of a march with submit sequence S poll `cancelSeq >= S`, and so does the
  // solve monitor, which stops a conduction solve at its next CG iteration or GPU chunk (E19 run
  // window, P8). An in-flight property-table operation or cycle solve completes, then setup
  // returns a cancelled completion or the march returns its partial result. Idempotent.
  // Properties the old clear-the-flag scheme lacked:
  //  - cancel(A) → submit(B): B's sequence is newer than the recorded cancel, so B runs — the
  //    N-2 un-cancel race (submit-time clear resurrecting A) AND its inverse (a stale cancel
  //    killing B) are both structurally impossible;
  //  - submit(B) → cancel before the worker captures B: the cancel records B's sequence, so B
  //    still cancels at its first poll — no lost-cancel window at the job-capture point (the
  //    reason this is a monotone sequence rather than the review's suggested capture-time clear;
  //    same guarantee, no clears at all).
  // No effect on any other mailbox.
  void requestTransientCancel();

  // -- scrub / re-march mailbox (E9/α) — coalescing (a scrub-drag sends many; only latest wins) --
  // Request the FULL f64 field at series index `stepIndex` (0 = seed), re-marched from the nearest
  // keyframe at/below it of the LAST completed transient run (a deterministic pure function per
  // cryo::plate::remarchFieldAtStep — byte-equal to the original march's field there). The worker
  // retains that run's (input, spec, result) replay context worker-confined; a scrub before any
  // completed run, or an invalid index, yields an EMPTY field. Stale-context guard (review F-3):
  // `token` must EQUAL the token of the retained march's submit (both-nullopt counts as equal) or
  // the scrub likewise yields an EMPTY field — a replay context retained for a previous run
  // generation (e.g. across a design load) can never service a newer scrub.
  void submitScrub(int64_t stepIndex, std::optional<cryo::app::EngineJobToken> token = std::nullopt);

  struct ScrubDone {
    int64_t stepIndex{-1};
    std::shared_ptr<const std::vector<double>> field;  ///< empty ⇒ no keyframe / no last run.
    std::optional<cryo::app::EngineJobToken> token;
    std::shared_ptr<const cryo::PlateSimResult> adaptiveResult; // physical adaptive frame, never field surrogate
  };
  // Poll (UI thread): the most recently finished scrub re-march since the last call, or nullopt.
  std::optional<ScrubDone> takeScrubResult();

  // -- cycle mailbox (N5.1) — added BESIDE the plate mailbox ----------------------------------
  // Submit a cycle job (UI thread). Coalescing: replaces any not-yet-started pending cycle job.
  // `domesWanted` = refrigerants whose saturation dome the caller wants for P-h diagrams (the
  // worker fetches each not already cached this run; per-dome failure is skipped).
  void submitCycle(cryo::SystemSpec spec, std::vector<std::string> domesWanted,
                   std::optional<cryo::app::EngineJobToken> token = std::nullopt);

  struct CycleDone {
    std::shared_ptr<const cryo::SystemResult> result;
    std::map<std::string, cryo::SaturationDome> domes;
    std::optional<cryo::app::EngineJobToken> token;
  };
  // Poll (UI thread): the most recently finished cycle solve since the last call, or nullopt.
  std::optional<CycleDone> takeCycleResult();

  // -- boot / fluids (N5.1) -------------------------------------------------------------------
  // Request the curated fluid list (props->fluids()). Publishes it once via takeFluids(); the
  // N5.2 chrome consumes it. Lazily creates the same thread-confined backend as the cycle path.
  // Without CoolProp this publishes an empty list flagged not-ok (see takeFluids()).
  void submitBoot();

  struct BootDone {
    bool ok{false};                     ///< false ⇒ engine unavailable (no CoolProp / props threw)
    std::vector<cryo::FluidInfo> fluids;
    std::string error;                  ///< set when !ok
  };
  // Poll (UI thread): the fluid list published by a boot job since the last call, or nullopt.
  std::optional<BootDone> takeFluids();

  // -- coolant property preview mailbox (E18 2F.5) ---------------------------------------------
  // Submit a preview of (spec, pressure, anchor) for the Loop card (UI thread). The worker runs
  // previewCoolant on its own PropsAPI ("the worker owns props"); without CoolProp, or if the
  // backend failed to start, it publishes an error preview (`unavailable` set). Coalescing, like
  // the plate, plate-auto and cycle mailboxes: a newer request replaces a waiting one. Returns the
  // request's ticket (monotone per SolverThread, never reused), which the completion carries; the
  // card shows a completion only when its ticket is the one it waits for (acceptCoolantPreview).
  // A preview is NOT a run: no engine claim, no token, no progress, and it never sets busy(), so
  // the Run buttons and the progress line ignore it. It is serviced between runs: while a run
  // holds the worker the request waits, and the card says so. The job holds only values (its
  // spec copy and the worker's own props), so shutdown (a waiting preview is discarded with the
  // mailbox) and a worker preference change (a preview never touches the conduction backend)
  // leave nothing behind that could touch freed state.
  std::uint64_t submitCoolantPreview(cryo::CoolantFluidSpec spec, double pressure, double anchorK);
  struct CoolantPreviewDone {
    std::uint64_t ticket{0};
    ui::CoolantPreview preview;
  };
  // Poll (UI thread): the most recently finished preview since the last call, or nullopt.
  std::optional<CoolantPreviewDone> takeCoolantPreview();
  // Drop a waiting preview request and an untaken completion (UI thread): the document-replace
  // hook calls it so nothing of the old design's preview is computed or kept. A preview already
  // running finishes; its completion carries an old ticket and is dropped by the card.
  void discardCoolantPreview();

  /// True from the moment submit returns until the active batch and queued mailboxes drain.
  bool busy() const { return busy_.load(std::memory_order_acquire); }
  struct ProgressSnapshot {
    std::optional<double> pct;  ///< nullopt = unknown/indeterminate.
    std::string note;
    std::optional<cryo::app::EngineJobToken> token;
    std::optional<cryo::app::PlateBackendJobPhase> phase{};
    /// E19 run window: the conduction solve in progress of a job (nullopt before its first
    /// measured report). Cleared for a new token. Under the same token a note that differs from
    /// the current one clears a solve that is not a single solve (that solve has ended: the
    /// job moved on to its next stage, station, probe or step), and the job's next measured
    /// report puts the new solve in; a single solve is kept through post-processing and "done";
    /// a note re-published with the same text keeps the solve (lead ruling 49).
    std::optional<SolveProgress> solve{};
  };
  /// One coherent copy of the last callback and the job generation that emitted it.
  ProgressSnapshot progressSnapshot() const;
  /// The rule every progress note is published with, applied to `snapshot` (publishProgress
  /// runs it under its lock; public so the rule is tested without a worker): pct, note, token
  /// and phase are replaced (a missing phase keeps the current one for the same token) and
  /// `solve` follows the rule on ProgressSnapshot::solve.
  static void applyProgressNote(ProgressSnapshot& snapshot, std::optional<double> pct, std::string note,
                                std::optional<cryo::app::EngineJobToken> token,
                                std::optional<cryo::app::PlateBackendJobPhase> phase);

  // Choose the conduction engine for plate solves. Default Cpu, so every existing headless
  // gate keeps its byte behavior. May be called at ANY time (UI thread included): the worker
  // compares the preference generation at each job start and rebuilds its backend between
  // jobs when the preference changed — a toggle takes effect on the NEXT solve. Gpu is now
  // windowed-safe: the conduction context owns per-context dispatch (vk/context.hpp) and
  // never touches the volk globals the GpuWindow render loop uses.
  void setBackendPreference(cryo::conduction::BackendPreference preference,
                            const std::string& preferredDeviceId = {}) {
    std::lock_guard<std::mutex> lock(m_);
    requestedEngine_.preference = preference;
    requestedEngine_.deviceId = preference == cryo::conduction::BackendPreference::Gpu
                                    ? preferredDeviceId : std::string{};
  }

  /// Session CPU solver width (0 = automatic). Applied between jobs, including GPU fallback.
  /// An injected backend retains its caller-owned execution settings.
  void setCpuThreadCount(int count) {
    std::lock_guard<std::mutex> lock(m_);
    requestedEngine_.cpuThreads = count < 0 ? 0 : (count > 256 ? 256 : count);
  }

  /// Engine disclosure for the UI (thread-safe copy): the active backend's describe() line
  /// ("cpu", "gpu — NVIDIA TITAN RTX", "cpu — gpu unavailable: ..."), or the pending
  /// preference ("cpu (next solve)" style is the caller's concern) when no backend exists yet.
  std::string engineDescription() const {
    std::lock_guard<std::mutex> lk(engineDescM_);
    return engineDesc_;
  }

  // Inject an EXTERNAL, non-owning conduction backend the worker uses instead of creating its
  // own. Call BEFORE the first plate submit; the pointee must outlive this SolverThread. This
  // exists for the headless --plate-async gpu gate: sync and async sides share ONE Vulkan
  // context, so there is never a second volkLoad* nor a teardown through another context's
  // dispatch pointers. The backend's solve() is used strictly sequentially (sync completes
  // before the async job is submitted).
  void setInjectedBackend(cryo::conduction::ConductionBackend* b) {
    injectedBackend_.store(b, std::memory_order_release);
  }

  /// Test seam (E19 no-cap): the worker builds its own backends with `factory` instead of
  /// makeConductionBackend. Call BEFORE the first plate submit.
  void setBackendFactoryForTesting(
      std::function<std::unique_ptr<cryo::conduction::ConductionBackend>()> factory) {
    backendFactory_ = std::move(factory);
  }

  /// Test seam (E19 run window): `hook` runs on the worker at the end of every plate-auto,
  /// coupled and loop job (retirePlateJob), after the lane's unlocked cancel check and before it
  /// takes m_ to drop or publish the job, so a test can land a cancel in that gap
  /// (requestPlateCancel from inside the hook). Call BEFORE the first plate submit.
  void setPlateAutoDropHookForTesting(std::function<void()> hook) { plateAutoDropHook_ = std::move(hook); }

  /// Test seam (E19 run window): `observer` gets a copy of the snapshot after every publish of a
  /// note or a solve, on the publishing thread (the worker; a submit's reset runs on the caller),
  /// in publish order. It must not call back into this SolverThread. Call BEFORE the first submit.
  void setProgressObserverForTesting(std::function<void(const ProgressSnapshot&)> observer) {
    progressObserver_ = std::move(observer);
  }
 private:
  struct EngineSettings {
    cryo::conduction::BackendPreference preference{cryo::conduction::BackendPreference::Cpu};
    std::string deviceId;  // empty selects a device automatically
    int cpuThreads{0};
    bool operator==(const EngineSettings&) const = default;
  };
  struct MailboxEngineSettings {
    EngineSettings plate, autoPlate, coupled, loop, transient, scrub;
  };
  void run();
  // Lazily create the worker-confined conduction backend for the claimed work. Called ONLY from
  // run(); logs the engine + any degradation reason to stderr once.
  cryo::conduction::ConductionBackend* conductionBackend(const EngineSettings& settings);
  // E19 no-cap: after a std::bad_alloc escaped a run, drop the backend (its caches may be half
  // built) so the next job builds a new one; an injected backend releases what it retains.
  void resetBackendAfterOutOfMemory();
  // Re-publish engineDesc_ after a job completes (worker only) — describe() is per-solve-dynamic
  // on the GPU engine (mid-session degradation must reach the UI disclosure line).
  void publishEngineDesc(const cryo::PlateSimResult* completed = nullptr, bool adaptiveRequested = false);
  // Lazily create the thread-confined props backend on the worker thread. Returns nullptr when
  // built without CoolProp. Called ONLY from run().
  cryo::PropsAPI* props();
  // Lazily create the SECOND, coupled-only props backend (v0.7.2 Lane C). Same worker-owned,
  // one-attempt shape as props(); returns nullptr when built without CoolProp or if creation threw.
  // Handed to runCoupledPlate as `auxProps` so its two stage-1 searches can run concurrently — the
  // worker owns BOTH backends and never uses this one for anything else. Called ONLY from run().
  cryo::PropsAPI* auxProps();
  void publishProgress(std::optional<double> pct, std::string note,
                       std::optional<cryo::app::EngineJobToken> token,
                       std::optional<cryo::app::PlateBackendJobPhase> phase = std::nullopt);
  // E19 run window: publish the solve in progress under progressM_ (no breadcrumb). A snapshot
  // of another token is first reset to this token with no pct, note or phase.
  void publishSolve(std::optional<cryo::app::EngineJobToken> token, const SolveProgress& solve);
  // E19 run window: after a cancelled plate-auto, coupled or loop job, free what the backend
  // retained (worker and injected); the backend object, and so the Vulkan context, is kept.
  void releaseAfterCancel();
  // E19 run window: the end of a plate-auto, coupled or loop job. Releases the retained memory
  // of a job whose token is cancelled (unless `solveCancelled`: its catch released), takes m_
  // into `lock` and retires the token; true when the job's result may be published (its token
  // was not cancelled and no SolveCancelled stopped it).
  bool retirePlateJob(std::optional<cryo::app::EngineJobToken> token, bool solveCancelled,
                      std::unique_lock<std::mutex>& lock);
  void trackPlateTokenLocked(std::optional<cryo::app::EngineJobToken> oldPending,
                             std::optional<cryo::app::EngineJobToken> next);
  bool finishPlateTokenLocked(std::optional<cryo::app::EngineJobToken> token);
  bool admitPlateToken(std::optional<cryo::app::EngineJobToken> token);
  bool plateCancellationRequested(std::optional<cryo::app::EngineJobToken> token) const;

  std::thread worker_;
  mutable std::mutex m_;  // guards BOTH mailboxes + BOTH done slots + the boot flags
  std::condition_variable cv_;
  bool stop_{false};
  std::vector<cryo::app::EngineJobToken> knownPlateTokens_;
  std::vector<cryo::app::EngineJobToken> cancelledPlateTokens_;

  // Legacy explicit-sat-table mailbox; optional token fields tag ownership without changing solve data.
  bool hasJob_{false};
  bool hasPreparationJob_{false};
  cryo::PlateSimInput pendingPreparationInput_;
  std::optional<cryo::app::EngineJobToken> pendingPreparationToken_;
  std::string pendingPreparationRevision_;
  std::optional<PreparationDone> donePreparation_;
  cryo::PlateSimInput pendingInput_;
  std::optional<cryo::SatTable> pendingTable_;
  std::optional<cryo::app::EngineJobToken> pendingToken_;
  bool hasResult_{false};
  std::shared_ptr<const cryo::PlateSimResult> doneResult_;
  std::string doneBackend_;
  std::optional<cryo::app::EngineJobToken> doneToken_;

  // plate-auto mailbox (N7) — sat table built on the worker; added beside the plate mailbox
  bool hasAutoJob_{false};
  cryo::PlateSimInput pendingAutoInput_;
  std::optional<cryo::app::EngineJobToken> pendingAutoToken_;
  std::optional<cryo::CoolantFluidSpec> pendingAutoFluid_;  ///< E15/M0 authored coolant (coalesces with the input).
  bool hasAutoResult_{false};
  std::shared_ptr<const cryo::PlateSimResult> doneAutoResult_;
  std::string doneAutoBackend_;
  std::optional<cryo::app::EngineJobToken> doneAutoToken_;

  // coupled mailbox (v0.5, D-V5-1) — cycle re-solves + EOS sat tables on the worker; beside the rest
  bool hasCoupledJob_{false};
  cryo::PlateSimInput pendingCoupledInput_;
  cryo::SystemSpec pendingCoupledSpec_;
  std::optional<double> pendingCoupledCharge_;
  std::optional<cryo::app::EngineJobToken> pendingCoupledToken_;
  bool hasCoupledResult_{false};
  std::shared_ptr<const cryo::PlateSimResult> doneCoupledResult_;
  std::string doneCoupledBackend_;
  std::optional<cryo::app::EngineJobToken> doneCoupledToken_;

  // loop-of-plates mailbox (E13/P2) — beside the coupled mailbox; worker builds the table set.
  // The cancel sequence mirrors the transient one (monotone, never cleared).
  bool hasLoopJob_{false};
  cryo::PlateLoopSpec pendingLoopSpec_;
  std::optional<cryo::app::EngineJobToken> pendingLoopToken_;
  std::optional<cryo::SystemSpec> pendingLoopCycleSpec_;  ///< E15/M3: fromCycle sink only
  bool hasLoopResult_{false};
  std::shared_ptr<const cryo::PlateLoopResult> doneLoopResult_;
  std::optional<cryo::app::EngineJobToken> doneLoopToken_;
  std::atomic<std::uint64_t> loopSubmitSeq_{0};  ///< newest minted loop submit sequence
  std::atomic<std::uint64_t> loopCancelSeq_{0};  ///< cancel every loop with seq <= this
  std::uint64_t pendingLoopSeq_{0};              ///< sequence of the pending loop (under m_)

  // transient mailbox (E9/α) — beside the coupled mailbox; worker builds the pool table
  bool hasTransientJob_{false};
  cryo::plate::TransientInput pendingTransientInput_;
  cryo::plate::TransientSpec pendingTransientSpec_;
  std::optional<cryo::SystemSpec> pendingTransientCycleSpec_;  ///< E9/β dynamic-pool coupling
  std::optional<cryo::CoolantFluidSpec> pendingTransientFluid_;
  std::optional<cryo::app::EngineJobToken> pendingTransientToken_;
  bool hasTransientResult_{false};
  std::shared_ptr<const cryo::plate::TransientResult> doneTransientResult_;
  bool doneTransientCancelled_{false};
  std::optional<cryo::app::EngineJobToken> doneTransientToken_;
  // Cooperative cancel, sequence-scoped (D-E9-12; N-2/NEW-1 discharge at β start). Every
  // submitTransient mints a monotonically increasing submit sequence (never reset, never
  // reused); requestTransientCancel records the newest sequence at call time; a march with
  // sequence S polls `transientCancelSeq_ >= S` during setup, between steps and in the solve
  // monitor of its conduction solves (E19 P8). NO clear exists
  // anywhere, so the
  // whole clear-timing bug class (submit-time un-cancel = N-2; capture-time lost-cancel) is
  // structurally gone. Atomics: the cancel writes and the per-step polls cross threads without
  // the mailbox lock; submits mutate pendingTransientSeq_ under m_ like the rest of the mailbox.
  std::atomic<std::uint64_t> transientSubmitSeq_{0};  ///< newest minted submit sequence
  std::atomic<std::uint64_t> transientCancelSeq_{0};  ///< cancel every march with seq <= this
  std::uint64_t pendingTransientSeq_{0};              ///< sequence of the pending job (under m_)

  // scrub / re-march mailbox (E9/α) — coalescing; serviced from the retained replay context below
  bool hasScrubJob_{false};
  int64_t pendingScrubStep_{0};
  std::optional<cryo::app::EngineJobToken> pendingScrubToken_;
  bool hasScrubResult_{false};
  int64_t doneScrubStep_{-1};
  std::shared_ptr<const std::vector<double>> doneScrubField_;
  std::shared_ptr<const cryo::PlateSimResult> doneScrubAdaptiveResult_;
  std::optional<cryo::app::EngineJobToken> doneScrubToken_;
  // Retained LAST transient run (worker-thread-only after a march completes) — the pure re-march
  // rebuilds the prep + frozen seed + schedule from (input, spec, table, result), so the scrub
  // mailbox needs only this context. hasLastTransient_ gates a scrub before any completed run.
  // lastTransientTable_ is the SAME pool SatTable the march seeded with (E9α integration:
  // remarchFieldAtStep gained the optional SatTable parameter — pool rigs re-run their frozen
  // seed, so byte-equality requires the identical table; E0 rigs retain nullopt).
  bool hasLastTransient_{false};
  cryo::plate::TransientInput lastTransientInput_;
  std::shared_ptr<cryo::conduction::ConductionBackend> lastWaterBackend_;
  cryo::plate::TransientSpec lastTransientSpec_;
  std::optional<cryo::SatTable> lastTransientTable_;
  std::shared_ptr<const cryo::plate::TransientResult> lastTransientResult_;
  // Token of the retained march's submit (review F-3): scrub requests are serviced ONLY when
  // their token equals this one, so a stale replay context can never answer a scrub minted for
  // a different run generation. Worker-thread-only, like the rest of the retained context.
  std::optional<cryo::app::EngineJobToken> lastTransientToken_;

  // cycle mailbox (N5.1)
  bool hasCycleJob_{false};
  cryo::SystemSpec pendingSpec_;
  std::vector<std::string> pendingDomes_;
  std::optional<cryo::app::EngineJobToken> pendingCycleToken_;
  bool hasCycleResult_{false};
  std::shared_ptr<const cryo::SystemResult> doneCycleResult_;
  std::map<std::string, cryo::SaturationDome> doneCycleDomes_;
  std::optional<cryo::app::EngineJobToken> doneCycleToken_;

  // coolant property preview mailbox (E18 2F.5) — values only; never sets busy_
  bool hasPreviewJob_{false};
  cryo::CoolantFluidSpec pendingPreviewSpec_;
  double pendingPreviewPressure_{0};
  double pendingPreviewAnchorK_{0};
  std::uint64_t pendingPreviewTicket_{0};
  std::uint64_t previewTicketSeq_{0};  ///< newest minted ticket (under m_)
  bool hasPreviewResult_{false};
  CoolantPreviewDone donePreview_;

  // boot / fluids (N5.1)
  bool hasBootJob_{false};
  bool hasFluids_{false};
  BootDone doneFluids_;

  // Dome cache — keyed by refrigerant; owned by the worker thread, so no lock needed inside
  // run(). Lets repeated cycle runs skip re-fetching a dome already built this session.
  std::map<std::string, cryo::SaturationDome> domeCache_;
  // Thread-confined props backend, created lazily on the worker thread (nullptr w/o CoolProp
  // or if creation threw). Worker-thread-only after construction — never touched from the UI.
  std::unique_ptr<cryo::PropsAPI> props_;
  bool propsTried_{false};  // guards a single creation attempt (a throw is not retried)
  // SECOND props backend, coupled-lane only (v0.7.2 Lane C): runCoupledPlate's optional `auxProps`,
  // which its stage-1 turndown search runs on while the capacity search uses props_. Created lazily
  // on the worker thread beside props_ and, like it, worker-thread-only for the rest of the session.
  // A PropsAPI is thread-confined by contract, so the concurrency needs two INSTANCES, not sharing.
  std::unique_ptr<cryo::PropsAPI> auxProps_;
  bool auxPropsTried_{false};  // same one-attempt policy as propsTried_

  EngineSettings requestedEngine_;      // guarded by m_; each submit snapshots its own settings
  MailboxEngineSettings pendingEngines_; // guarded by m_, coalesces with each respective mailbox
  std::optional<EngineSettings> builtEngine_;  // settings used for backend_, including a fallback
  mutable std::mutex engineDescM_;
  std::string engineDesc_;  // guarded by engineDescM_; written by the worker at backend build
  std::atomic<cryo::conduction::ConductionBackend*> injectedBackend_{nullptr};
  std::shared_ptr<cryo::conduction::ConductionBackend> backend_;
  std::function<std::unique_ptr<cryo::conduction::ConductionBackend>()> backendFactory_;  // tests
  std::function<void()> plateAutoDropHook_;  // tests: setPlateAutoDropHookForTesting
  std::function<void(const ProgressSnapshot&)> progressObserver_;  // tests: setProgressObserverForTesting

  std::atomic<bool> busy_{false};
  mutable std::mutex progressM_;
  ProgressSnapshot progress_;  // pct/note/token/phase/solve are always read and written as one unit
};

}  // namespace cryostudio
