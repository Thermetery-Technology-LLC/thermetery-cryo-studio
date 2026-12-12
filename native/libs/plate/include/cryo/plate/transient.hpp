// ============================================================================================
// cryo/plate/transient.hpp — E9 transient plate orchestrator (D-E9-2 module B).
//
// Backward-Euler march of the plate FDM using the D-E9-3 lumped-mass primitive
// (ConductionProblem rhoCp/dt/prevT) through the SAME shared assemble() the steady solver uses.
// α posture (D-E9-9): the pool/coolant boundary condition is FROZEN at the t = 0 seed state —
// the march re-solves conduction only. IHS inherits the plate ρcp (D-E9-10). This module is
// exposed as a native plate-engine surface; the public DTOs below remain stable application
// boundary types.
//
// Determinism: every schedule time is a PURE function of TransientSpec + the bound profiles
// (t = segStart + i·segDt, never accumulated; geometric refinement via ldexp — exact powers of
// two). Results are byte-reproducible across runs and thread counts (D-N5 rides the conduction
// backend). No clocks, no randomness (plate::determinism_guard covers this header's TU).
//
// COOLPROP-FREE: pool seeds use a caller-built SatTable. Detailed liquid channels use a
// caller-built LiquidPropTable for the initial state, the march, and frame replay.
// ============================================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"              // ConductionBackend
#include "cryo/plate/channels/satTable.hpp" // SatSample (E9/γ boiling-curve inputs)
#include "cryo/types.hpp"                   // PlateSimInput, PlateSimResult, SatTable, SimWarning

namespace cryo::plate {

/// D-E9-11: the E9 transient engine version. Stamped into TransientResult.provenance and onto
/// the additive plate-e9-* golden family. Bump + regenerate semantics match the other plate
/// engine-versioned outputs.
inline constexpr const char* E9_ENGINE_VERSION = "e9-0.2.0";
inline constexpr const char* E9_WATER_ENGINE_VERSION = "e9-water-1.0.0";

// --------------------------------------------------------------------------------------------
// Power profiles (the PWL primitive, D-E9-5)
// --------------------------------------------------------------------------------------------

/// One PWL breakpoint. Duplicated `tS` abscissae encode a JUMP: the profile takes the FIRST
/// duplicate's value approaching from the left and the LAST duplicate's value on the right.
struct ProfileBreakpoint {
  double tS{0};      ///< Time, s (nondecreasing across the breakpoint list).
  double powerW{0};  ///< Source power at tS, W (>= 0).
};

/// Piecewise-linear power profile. Before the first breakpoint the profile holds the first
/// value; after the last it holds the last value. A single breakpoint is a constant profile.
struct PowerProfile {
  std::vector<ProfileBreakpoint> breakpoints;
};

/// LEFT-CONTINUOUS evaluation — the ONE evaluator the march, the CSV resampler, and the seed
/// share. evalProfileLeft(p, t) = lim_{s→t⁻} p(s): interpolate on the segment whose OPEN end
/// is t, so a backward-Euler step ending exactly on a jump integrates the pre-jump segment,
/// and the t = 0 seed reads the profile's initial (pre-transient) value. Empty profile ⇒ 0.
double evalProfileLeft(const PowerProfile& p, double tS);

// Preset generators (D-E9-5) — every preset COMPILES DOWN to a plain PWL; the march knows only
// breakpoints.
/// Constant hold at powerW (a single breakpoint at t = 0).
PowerProfile constantProfile(double powerW);
/// beforeW until tStepS, then a jump to afterW (duplicated-abscissa breakpoint pair).
PowerProfile stepProfile(double beforeW, double afterW, double tStepS);
/// PL2 turbo burst for tauS seconds, then a jump down to the PL1 sustained limit.
PowerProfile pl1Pl2Profile(double pl2W, double pl1W, double tauS);
/// Square pulse train: highW for dutyFraction·periodS at the head of each period, lowW for the
/// rest, starting high at t = 0, generated out to durationS (breakpoint count capped — an
/// over-long train is truncated and the schedule caps refuse downstream).
PowerProfile pulseTrainProfile(double lowW, double highW, double periodS, double dutyFraction,
                               double durationS);

/// CSV → PWL compile (D-E9-5): parse "t,power" rows (comma- or whitespace-delimited, '.' decimal
/// point, '#' comments, optional non-numeric header row; float parsing is std::from_chars —
/// locale-INDEPENDENT by construction), then deterministically resample onto the canonical grid
/// t_k = k·dtResampleS (plus the exact durationS endpoint) with the shared left-continuous
/// evaluator. The RESAMPLED PWL is the persistable artifact; the raw CSV is never persisted.
/// Negative powers clamp to 0 (TRANSIENT_CSV_CLAMPED, once). Non-numeric rows after the header,
/// decreasing t, or fewer than 1 data row refuse (ok = false, TRANSIENT_CSV_MALFORMED).
struct CsvProfileOutcome {
  bool ok{false};
  PowerProfile profile;  ///< Valid iff ok — already resampled onto the canonical grid.
  std::vector<cryo::SimWarning> warnings;
  std::string error;  ///< Set iff !ok.
};
CsvProfileOutcome compileCsvProfile(const std::string& csvText, double durationS,
                                    double dtResampleS);

// --------------------------------------------------------------------------------------------
// Transient input / spec (D-E9-12)
// --------------------------------------------------------------------------------------------

/// A profile bound to one heat source by LABEL (the solveFor designation precedent: the label
/// must match exactly one source; an unmatched/ambiguous label warns TRANSIENT_PROFILE_UNMATCHED
/// and the binding is ignored). Sources without a bound profile hold their static rect power for
/// the whole march. Label-keyed bindings keep persisted design-file profile data independent of
/// the heat-source rectangle DTO and are lowered at the app boundary.
struct SourceProfile {
  std::string label;
  PowerProfile profile;
};

/// The engine-level transient input: the plate rig (its solveFor, if any, is IGNORED with an
/// info warning — the transient is a forward march) plus the per-source profile bindings.
struct TransientInput {
  cryo::PlateSimInput plate;
  std::vector<SourceProfile> profiles;
  /// Runtime property data for the prescribed single-phase inlet, retained for exact frame replay.
  std::optional<cryo::LiquidPropTable> liquidTable{};
};

// Cap defaults (D-E9-5; override precedent D-V4-2/D-V4-7 — absent ⇒ default, explicit > 0
// honored).
inline constexpr int64_t kTransientDefaultMaxSteps = 20000;
inline constexpr int64_t kTransientDefaultMaxStepCellProduct = 4000000000;  // steps × grid cells
inline constexpr int64_t kTransientDefaultFrameBudgetBytes = 512ll << 20;   // ~512 MB

struct TransientStepSpec {
  double dtMaxS{0};  ///< Max substep length, s (> 0). Each PWL segment subdivides into
                     ///< ceil(segLen/dtMax) EQUAL substeps (D-E9-5).
  /// Optional geometric refinement after every forced node (breakpoint): the first equal
  /// substep of each segment gains r extra nodes at segStart + segDt·2⁻ᵉ, e = r..1 (computed
  /// with ldexp — exact). Captures the fast post-step transient. Absent/0 ⇒ none.
  std::optional<int> refineAfterBreakpoint;
  std::optional<int64_t> maxSteps;  ///< Absent ⇒ kTransientDefaultMaxSteps. Exceeding REFUSES
                                    ///< (TRANSIENT_STEP_LIMIT) — never a silent truncation.
};

struct TransientFramesSpec {
  std::optional<int64_t> budgetBytes;     ///< Absent ⇒ kTransientDefaultFrameBudgetBytes.
  std::optional<int64_t> keyframeStride;  ///< Explicit stride between regular keyframes (in
                                          ///< steps); absent ⇒ derived from the byte budget.
  bool keepPeak{true};                    ///< Always retain the peak-Tj step's field.
};

// --- E9/β pool dynamics (D-E9β-1..6) --------------------------------------------------------

/// D-E9β-1: the pool posture is a SPEC CHOICE. Frozen (DEFAULT) = the α behavior, byte-identical
/// everywhere; Dynamic = the β quasi-static pool model (floodedPool rigs only — anything else
/// refuses TRANSIENT_BAD_SPEC loudly).
enum class PoolPosture : uint8_t { Frozen, Dynamic };

inline constexpr int64_t kTransientDefaultMacroStepK = 8;

struct TransientPoolSpec {
  PoolPosture posture{PoolPosture::Frozen};
  /// Expensive cycle re-solve cadence: refresh boundaries fall on every K-th schedule step ∪
  /// every forced node ∪ the horizon (a pure function of the schedule — D-E9β-3). The
  /// pressure/inventory/level, gamma lag/regime, and Robin boundary still advance after EVERY
  /// schedule step; K only controls cycleEval sampling. Absent ⇒ default; must be >= 1.
  std::optional<int64_t> macroStepK;
};

/// One quasi-static cycle evaluation at a pool state (D-E9β-6): what the attached loop pumps
/// with its suction at `poolPressurePa`. ok=false ⇒ the evaluation could not bracket a strict
/// operating point (treated as Q_pump = 0 until the next refresh, capacity badges unaffected).
struct PoolCycleEval {
  bool ok{false};
  double QevapW{0};   ///< Heat the loop absorbs at this suction, W.
  double mdotKgS{0};  ///< Cold-loop mass flow at that operating point (Zivi x_char), kg/s.
};

/// Caller-built hook: f(poolPressurePa, warmStartQW) → PoolCycleEval. MUST be deterministic.
/// A dynamic march invokes it once at the seed and after each nonterminal macroBoundary; forced
/// profile nodes are macro boundaries. It is never invoked merely to advance pool state or by
/// remarchFieldAtStep (re-marches replay the stored pool trajectory). libs/plate stays
/// CoolProp-free; the app/CLI builds this from cryo::coupled::transient_pool.
using PoolCycleHook =
    std::function<PoolCycleEval(double poolPressurePa, double warmStartQW)>;

/// Cycle-coupling context for a DYNAMIC march (D-E9β-6). Null/absent hook ⇒ sealed-vessel
/// semantics (Q_pump = 0, badged TRANSIENT_POOL_NO_CYCLE).
struct PoolDynamics {
  PoolCycleHook cycleEval;
  /// Stage-1 loop capacity ceiling x (STRICT v0.6 feasibility predicate), W. Present ⇒ the
  /// TRANSIENT_POOL_RISING regime badge + capacity-exceeded duration readout are armed.
  std::optional<double> capacityW;
  /// Stage-1 turndown floor, W (the inversion domain's lower clamp).
  std::optional<double> turndownFloorW;
};

// --- E9/γ EXPERIMENTAL: reduced-order loop dynamics + film-boiling regime switch (D-E9γ) ----

/// D-E9γ-1: the γ EXPERIMENTAL flag + research-grade knobs. `enabled == false` (the default /
/// absent design-file block) ⇒ NOT ONE BYTE of change on any α/β path — γ code is guarded,
/// never arithmetic-neutralized. Enabled requires pool.posture == Dynamic on a floodedPool rig
/// (TRANSIENT_BAD_SPEC otherwise) and badges TRANSIENT_GAMMA_EXPERIMENTAL on every march.
/// All-zero knobs are the exact β limiting case (gate D-E9γ-8a, bitwise); the film-boiling
/// regime switch is always armed when enabled.
struct TransientGammaSpec {
  bool enabled{false};
  double tauPulldownS{0};    ///< Compressor/control first-order lag on the pumped duty, s (0 = quasi-static).
  double tauCondenserS{0};   ///< Condenser-side cascaded first-order lag, s (0 = none).
  double evapWallJK{0};      ///< Lumped evaporator-wall capacity riding T_sat, J/K (0 = none).
  double loopVaporVolM3{0};  ///< Lumped two-phase loop inventory as an effective vapor volume, m³ (0 = none).
  double rewetFraction{0.90};  ///< Re-wet deadband: a POST_CHF face re-wets at ΔT ≤ f·ΔT_CHF (0 < f < 1).
};

/// D-E9γ-2: the boiling curve of record at one schedule-node pool state (all inputs from the march's
/// SatInterp; g = 9.81, the house constant). Exposed so the ctest can pin the branch values.
struct GammaBoilingCurve {
  double cooperK{0};  ///< Cooper prefactor at this P (the β closure's K).
  double qCHF{0};     ///< Zuber flat-plate CHF, W/m² (the β anchor, re-derived per step).
  double dTchf{0};    ///< Cooper superheat at the CHF point: q_CHF^0.33 / K.
  double qMin{0};     ///< Zuber/Berenson minimum film-boiling flux, W/m².
  double dTmfb{0};    ///< Berenson minimum-film-boiling (Leidenfrost) superheat, K
                      ///< (guarded ≥ 1.05·dTchf so the transition branch is well-formed).
};

/// Build the γ boiling curve at pool state P (Pa). `molarGramsPerMol` is the cooperPoolH unit
/// trap (grams per mole). Pure, deterministic.
GammaBoilingCurve gammaBoilingCurveAt(double P, double Pcrit, double molarGramsPerMol,
                                      const SatSample& sat);

/// Post-CHF flux at superheat dT (> 0): FILM branch (dT ≥ dTmfb, q = qMin·(dT/dTmfb)^(3/4)),
/// TRANSITION branch (dTchf < dT < dTmfb, log-log line (dTchf,qCHF)→(dTmfb,qMin)), deadband
/// continuation (0 < dT ≤ dTchf, constant h = qCHF/dTchf). C⁰ at both junctions.
double gammaPostChfFlux(const GammaBoilingCurve& c, double dT);

struct TransientSpec {
  double durationS{0};  ///< March horizon, s (> 0, finite).
  TransientStepSpec step;
  TransientFramesSpec frames;
  /// Junction-temperature limit, K — drives timeToLimitS / timeAboveLimitS readouts. Absent ⇒
  /// those readouts are absent.
  std::optional<double> junctionLimitK;
  /// D-E9-5 structural ceiling on totalSteps × total grid cells (memory × time). Absent ⇒
  /// kTransientDefaultMaxStepCellProduct; exceeding REFUSES (TRANSIENT_STEP_LIMIT).
  std::optional<int64_t> maxStepCellProduct;
  /// E9/β (D-E9β-1): pool posture + macro cadence. Default-constructed ⇒ FROZEN ⇒ the α
  /// behavior byte-identical.
  TransientPoolSpec pool;
  /// E9/γ (D-E9γ-1): EXPERIMENTAL reduced-order loop dynamics + film-boiling regime switch.
  /// Default-constructed ⇒ OFF ⇒ the α/β behavior byte-identical.
  TransientGammaSpec gamma;
};

// --------------------------------------------------------------------------------------------
// Schedule (a pure function of TransientInput + TransientSpec — D-E9-5)
// --------------------------------------------------------------------------------------------

/// The clock-free time grid. timeS holds the STEP END TIMES (ascending, timeS.back() ==
/// durationS); t = 0 is the implicit seed state and is NOT an entry. forcedNode[i] flags steps
/// that end exactly on a forced node (a profile breakpoint or the horizon) — the keyframe ring
/// always retains those.
struct TransientSchedule {
  bool ok{false};
  std::string error;  ///< Set iff !ok (spec/profile validation or a cap refusal).
  std::vector<cryo::SimWarning> warnings;
  std::vector<double> timeS;
  std::vector<uint8_t> forcedNode;  ///< 1:1 with timeS.
  /// E9/β (D-E9β-3): cycle-refresh boundary flags, 1:1 with timeS — every K-th step ∪
  /// forced nodes ∪ the final step. The terminal flag does not cause a useless cycleEval.
  /// Populated IFF spec.pool.posture == Dynamic (EMPTY for frozen; α shape is untouched).
  std::vector<uint8_t> macroBoundary;
  int64_t totalSteps{0};            ///< == timeS.size().
};

/// Build (and validate) the schedule. Deterministic: forced nodes = {profile breakpoints in
/// (0, durationS)} ∪ {durationS}; each segment [a, b] subdivides into n = ceil((b−a)/dtMaxS)
/// equal substeps at t = a + i·((b−a)/n) (i < n; the segment END is written EXACTLY as b);
/// optional geometric refinement per TransientStepSpec. Cap refusals (maxSteps /
/// maxStepCellProduct — the latter needs the grid size, so runTransient re-checks it) surface
/// here as ok = false where grid-independent.
TransientSchedule buildTransientSchedule(const TransientInput& input, const TransientSpec& spec);

// --------------------------------------------------------------------------------------------
// Result
// --------------------------------------------------------------------------------------------

/// Per-step energy-ledger terms (the transient analog of energyBalance, D-E9-13): over the step
/// (t_{n}, t_{n+1}] backward Euler balances qIn·dt − qOut·dt − dStored. relError reports the
/// defect relative to the largest term, including the independent liquid-march residual on water.
struct TransientLedgerStep {
  double qInW{0};      ///< Applied power at the step end time (post excluded-island drop), W.
  double qOutW{0};     ///< Heat rejected to the boundary, including the flowing water's enthalpy gain.
  double dStoredJ{0};  ///< Σ ρcp·dx³·(Tⁿ⁺¹ − Tⁿ) over active cells, J.
  double relError{0};  ///< |qIn·dt − qOut·dt − dStored| / max(|qIn·dt|, |qOut·dt|, |dStored|, 1e-9).
  std::optional<double> waterEnthalpyGainW{}; ///< Mixed outlet minus inlet enthalpy times total flow.
  std::optional<double> tecElectricalW{};     ///< Total electrical input at this endpoint, if TECs ran.
};

/// Per-source junction-temperature series, one per LABELED source. A contact-bearing source
/// (lumped R″ or on-slab split TIMs) uses the SAME peak-anchored stack arithmetic as
/// finalizeResult's junctionTempPeak; a plain source reads its peak finite base temperature
/// over its loaded cells (the measureJunction rule).
struct TransientSourceSeries {
  std::string label;
  std::vector<double> TjK;  ///< 1:1 with TransientResult.timeS.
};

/// One retained full-field snapshot. `T` is the FULL-GRID f64 field (length nx·ny·nz, NaN on
/// voids/excluded) — f64 BY CONTRACT: it is the re-march seed and must reproduce downstream
/// steps byte-exactly (an f32 frame could not). stepIndex 0 = the seed state (t = 0).
struct TransientKeyframe {
  int64_t stepIndex{0};
  double tS{0};
  std::vector<double> T;
};

/// The scalars handed to the per-step callback (and recorded into the series).
struct TransientStepScalars {
  double TmaxK{0};
  double TbaseAvgK{0};
  double TjPeakK{0};   ///< Max per-source Tj this step (NaN when the rig has no applied source).
  double residual{0};  ///< Uniform: relative CG residual; Adaptive: true free-equation L2 residual, W.
  double qInW{0};      ///< Applied power at this step's end time, W.
  double chfRatio{0};  ///< Frozen-pool CHF diagnostic (NaN when not evaluable / not a pool mode).
};

/// Per-step progress/cancel hook: return false ⇒ CANCEL (the march stops after this step and
/// returns a well-formed partial result with `cancelled = true`). stepIndex is 1-based over
/// totalSteps schedule entries; tS is the step end time.
using TransientStepCallback = std::function<bool(
    int64_t stepIndex, int64_t totalSteps, double tS, const TransientStepScalars& scalars)>;

struct AdaptivePlateTransientRun;

struct TransientResult {
  bool ok{false};
  std::shared_ptr<const AdaptivePlateTransientRun> adaptiveRun; // E16 physical replay context, absent legacy
  bool cancelled{false};  ///< True ⇒ the callback cancelled; series/keyframes are the completed
                          ///< prefix and lastStep is the finalize of the last completed step.
  /// Scalar series. Length nCompletedSteps + 1: index 0 is the t = 0 SEED state (the steady
  /// solve at the profiles' initial powers), then one entry per marched step. energyLedger[0]
  /// carries the steady inlet/outlet power balance on detailed liquid channels and qInW only
  /// on legacy modes. No interval precedes the seed, so its stored energy change is zero.
  std::vector<double> timeS;
  std::vector<double> TmaxK;
  std::vector<double> TbaseAvgK;
  std::vector<double> residual;
  std::vector<double> chfRatio;  ///< NaN entries when the diagnostic is not evaluable.
  std::vector<TransientLedgerStep> energyLedger;
  std::vector<TransientSourceSeries> TjBySource;  ///< One per labeled source, input order.
  // Derived readouts.
  double peakTjK{0};          ///< Max of the per-step TjPeak scalar over the whole march (NaN
                              ///< when never evaluable).
  int64_t peakTjStepIndex{0};  ///< Series index (0 = seed) of the peak — the retained keyframe.
  std::optional<double> timeToLimitS;    ///< First upward crossing of junctionLimitK (linear
                                         ///< interp within the step); absent when never crossed
                                         ///< or no limit given. 0 when the SEED already exceeds.
  std::optional<double> timeAboveLimitS; ///< Total time above the limit (piecewise-linear
                                         ///< measure); absent when no limit given.
  std::optional<double> timeToCHFS;      ///< First chfRatio ≥ 1 (linear interp); absent when
                                         ///< never reached / not evaluable.
  // --- E9/β pool-state series (D-E9β-7). Present-IFF spec.pool.posture == Dynamic (EMPTY
  // vectors / absent optionals otherwise — the present-IFF rule keeps frozen dumps byte-
  // identical to α). 1:1 with timeS: P/Tsat/mass/level are synchronized endpoint states,
  // advanced over every interval (t[i-1], t[i]]. Duty rows are the values held/used over that
  // completed interval; row 0 is the instantaneous seed state/duty.
  std::vector<double> poolPressurePa;
  std::vector<double> poolTsatK;
  std::vector<double> poolLiquidMassKg;   ///< swelled-column inventory m (the E4/P3 quantity)
  std::vector<double> poolLevelFraction;  ///< level over the solid z-extent, 0..1
  std::vector<double> poolQpoolW;         ///< plate→pool heat held over the completed interval
  std::vector<double> poolQevapPumpedW;   ///< delivered cycle duty used over that interval
  std::optional<double> poolBoilOffKg;       ///< Σ ṁ·Δτ over the march (net; exact ledger)
  std::optional<double> poolPeakPressurePa;  ///< max synchronized pool pressure reached
  std::optional<double> loopCapacityW;       ///< stage-1 x (present IFF supplied via PoolDynamics)
  std::optional<double> poolCapacityExceededEnterS;    ///< first interval start with Q_pool > x
  std::optional<double> poolCapacityExceededDurationS; ///< Σ interval lengths with Q_pool > x
  // --- F-1 (β+γ review): the pool energy books — present-IFF Dynamic, UNCONDITIONAL there
  // (β included; the γ-gated gamma* fields below mirror them on γ marches, keeping the
  // committed γ dump block byte-frozen). defect = Σ Q_net·Δτ − (latent + sensible + wall):
  // the semi-implicit stabilization residue — where it is large the pool series is
  // quasi-static TRACKING of the moving equilibrium, not conservative integration
  // (TRANSIENT_POOL_STABILIZED badges past 25% of poolAbsNetJ).
  std::optional<double> poolLatentJ;        ///< Σ ṁ·Δτ·h_fg
  std::optional<double> poolSensibleJ;      ///< Σ (m·cp_f + M_v·cp_g)·(dT_sat/dP)·ΔP
  std::optional<double> poolWallSensibleJ;  ///< Σ C_ev·(dT_sat/dP)·ΔP (identically 0 off-γ)
  std::optional<double> poolEnergyDefectJ;  ///< Σ Q_net·Δτ − (latent + sensible + wall)
  std::optional<double> poolAbsNetJ;        ///< Σ |Q_net|·Δτ — the defect's honesty scale
  // --- E9/γ series + readouts (D-E9γ-4). Present-IFF spec.gamma.enabled on a dynamic march
  // (EMPTY vectors / absent optionals otherwise — α and β dumps stay byte-identical). All
  // EXPERIMENTAL (research-grade), badged TRANSIENT_GAMMA_EXPERIMENTAL on the march.
  std::vector<double> gammaFilmAreaFrac;  ///< fraction of submerged wetted-face area in POST_CHF
                                          ///< after each endpoint rebuild; 1:1 with timeS
  std::vector<double> gammaQevapQsW;      ///< PRE-lag target held over the completed interval
                                          ///< (poolQevapPumpedW is its delivered lagged duty)
  std::optional<double> gammaFilmOnsetS;        ///< first series time with film area > 0
  std::optional<double> gammaRewetS;            ///< end of the LAST film episode: the first
                                                ///< film-free time after the final film sample
                                                ///< (absent while film persists at the horizon;
                                                ///< F-2 — NOT the first inter-episode gap)
  std::optional<double> gammaPeakFilmAreaFrac;  ///< max of the film-area series
  // γ energy-conservation ledger (D-E9γ-3): reservoir shares per the scheme's own linearized
  // accounting; defect = the semi-implicit-stabilization/trust-region residue (honesty readout).
  std::optional<double> gammaLatentJ;        ///< Σ ṁ·Δτ·h_fg
  std::optional<double> gammaPoolSensibleJ;  ///< Σ (m·cp_f + M_v·cp_g)·(dT_sat/dP)·ΔP
  std::optional<double> gammaWallSensibleJ;  ///< Σ C_ev·(dT_sat/dP)·ΔP
  std::optional<double> gammaDefectJ;        ///< Σ Q_net·Δτ − (latent + sensible + wall)
  /// D-E9γ-5: per-face regime state AFTER every schedule-step endpoint boundary rebuild
  /// (0 = NUCLEATE, 1 = POST_CHF; indexed over the prep's wetted-face ordering). The re-march
  /// REPLAYS these — transitions are never re-evaluated on a scrub.
  struct GammaRegimeRecord {
    int64_t stepIndex{0};
    std::vector<uint8_t> faceRegime;
  };
  std::vector<GammaRegimeRecord> gammaRegime;
  /// The keyframe ring: decimated under frames.budgetBytes; ALWAYS retains the seed (step 0),
  /// every forced-node step (budget permitting — breakpoints thin deterministically only when
  /// they alone exceed the budget), and the peak-Tj step. Ascending stepIndex. Every retained
  /// frame, including an arbitrary off-cadence peak frame, is a valid re-march base.
  std::vector<TransientKeyframe> keyframes;
  /// Full finalized plate result at the LAST COMPLETED step (the finalizeResult decoration —
  /// Tmax/TbaseAvg/Rjc/energyBalance/contactSources — at the final marched field and powers).
  /// On refusal paths this is the refusing error result.
  cryo::PlateSimResult lastStep;
  /// Orchestrator-level warnings (prep + seed + march). Mirrors lastStep.warnings on the happy
  /// path so lastStep stands alone as a well-formed PlateSimResult.
  std::vector<cryo::SimWarning> warnings;
  std::optional<std::string> error;  ///< Set iff !ok.
  /// Stamped when the march ran: backend native, f64, byte-deterministic, engineVersion =
  /// E9_ENGINE_VERSION or E9_WATER_ENGINE_VERSION for the detailed water march.
  std::optional<cryo::ResultProvenance> provenance;
};

// --------------------------------------------------------------------------------------------
// Entry points
// --------------------------------------------------------------------------------------------

/// Run the α transient march. Seed: the STEADY solve at the profiles' initial (t = 0⁻) powers —
/// its field is T⁰ and, for a pool mode, its converged Robin set is the FROZEN boundary
/// condition (D-E9-9). Supported rigs: E0 uniform-h (internalChannels / allExceptBase without
/// channels), floodedPool, bath, and prescribed detailed single-phase water. Water and optional
/// fixed-current TECs equilibrate at each solid time step. Other channel/TEC combinations
/// refuse with TRANSIENT_UNSUPPORTED_MODE. A material without
/// density AND cp refuses TRANSIENT_MATERIAL_INCAPABLE (D-E9-6, never a silent default).
/// `table` is required by the pool seeds exactly as simulatePlate requires it. `backend` null ⇒
/// a fresh CPU-f64 backend; `threadCount` steers the conduction parallel-for width ONLY (D-N5 —
/// the result is byte-identical at any value).
/// `poolDyn` (E9/β, D-E9β-6): cycle-coupling context consumed ONLY when spec.pool.posture ==
/// Dynamic — null there means a sealed vessel (Q_pump = 0, badged). Ignored entirely for
/// frozen marches (α behavior byte-identical).
/// A cryo::conduction::SolveCancelled thrown by the backend's solve monitor is a cancel, never
/// propagated: inside the seed it returns ok, cancelled and an empty series (the shape of a
/// set-up cancel); inside a step it returns the completed steps, as a cancel between steps does.
/// `cancelled` is also polled inside the plate preparation (voxelize, void classification and
/// between those phases, E19 P9); a true answer there gives the same set-up cancel's shape.
TransientResult runTransient(const TransientInput& input, const TransientSpec& spec,
                             const TransientStepCallback& perStep = {},
                             const std::optional<cryo::SatTable>& table = std::nullopt,
                             cryo::conduction::ConductionBackend* backend = nullptr,
                             int threadCount = 0, const PoolDynamics* poolDyn = nullptr,
                             const std::function<bool()>& cancelled = {});

/// Deterministic scrub re-march (D-E9-12): reproduce step k's FULL f64 field (series index k;
/// 0 = seed) from the nearest keyframe at/below k, byte-equal to the original march's field at
/// k. A pure function of (input, spec, table, result, k) — it rebuilds the prep, the frozen
/// seed BC (pool rigs re-run their seed, so pass the SAME `table` the march used), and the
/// schedule, then marches keyframe→k. DYNAMIC marches (D-E9β-8) REPLAY the stored pool-state
/// series for every post-step BC rebuild — the cycle hook is never invoked, and any nearest
/// keyframe at/below k is a valid base. Byte-equality holds for the same
/// backend kind (D-N5 covers thread counts; CPU-vs-GPU is tolerance territory). Returns empty
/// on invalid k / no usable keyframe / a rig that no longer preps, and when `cancelled` (polled
/// also inside the plate preparation, E19 P9) or a cryo::conduction::SolveCancelled thrown by the
/// backend's solve monitor stops it.
std::vector<double> remarchFieldAtStep(const TransientInput& input, const TransientSpec& spec,
                                       const TransientResult& result, int64_t k,
                                       const std::optional<cryo::SatTable>& table = std::nullopt,
                                       cryo::conduction::ConductionBackend* backend = nullptr,
                                       int threadCount = 0,
                                       const std::function<bool()>& cancelled = {});

}  // namespace cryo::plate
