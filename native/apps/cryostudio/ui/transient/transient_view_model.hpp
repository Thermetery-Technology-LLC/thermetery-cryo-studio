// ============================================================================================
// ui/transient/transient_view_model.hpp — E9/α transient UI view-model (NATIVE-ONLY).
//
// D-E9-2/D-E9-12: the transient UI is native-only with its OWN view-model/state slice. It is
// deliberately NOT a mirror of plate_panel_model/results_panel_model, and its strings are NOT in
// bathStringParity.json (native-only exemption per the approved design). This header owns the
// PURE, ImGui-free transitions the ctests pin: the PWL breakpoint-table invariants, the preset
// parameter normalization/validation (the compile-to-PWL itself is Lane B's generator; this is
// the seam + a preview fallback), the transient-spec draft clamp + run gate, and the scrubber
// step→keyframe resolution. Draw code (profile_editor.cpp / transient_panel.cpp / tj_chart.cpp /
// transient_results.cpp / transient_view.cpp) consumes these; the shell wires the run/cancel/
// scrub controller seam (transient_panels.hpp) against Lane C's SolverThread mailbox.
//
// Units: SI throughout the model (seconds, watts, kelvin). Editor fields convert at the
// presentation boundary (junction limit edited in °C, frame budget in MB) exactly like the rest
// of the app — those conversions live in the draw code, never here.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "cryo/app/engine_coordinator.hpp"       // EngineJobToken (F-3 run-generation stamps)
#include "cryo/app/plate_transient_config.hpp"   // PlateSourcePowerProfile (the persisted store)
#include "ui/platelab/plate_viewport_model.hpp"  // PlateViewportState (ImGui-free)
#include "cryo/types.hpp"                        // PlateSimInput (transientSubmitInput)

namespace cryo::app {
class AppState;
}

namespace cryostudio::ui {

// --------------------------------------------------------------------------------------------
// PWL power profile — the native-only view type. Shape mirrors Lane B's PowerProfile pts
// ({t seconds, powerW watts}); the orchestrator consumes an equivalent breakpoint list.
// --------------------------------------------------------------------------------------------
struct TransientBreakpoint {
  double t{0.0};       ///< seconds (>= 0)
  double powerW{0.0};  ///< watts (>= 0)
};
using TransientProfile = std::vector<TransientBreakpoint>;

/// Table invariant: non-decreasing in t, power clamped to >= 0. A stable sort keeps user row
/// order for equal-t entries (a duplicate t is a legitimate vertical jump for a step profile).
/// Non-finite t/power are dropped (a defensive guard — the number field never commits them).
TransientProfile normalizeProfile(TransientProfile profile);

/// Invariant predicate the ctests assert after every edit.
bool profileSortedNonNegative(const TransientProfile& profile);

/// Row edits — each returns a re-normalized profile (sorted-by-t, non-negative power). Index
/// edits that fall out of range return the input unchanged.
TransientProfile addProfileBreakpoint(TransientProfile profile, double t, double powerW);
TransientProfile removeProfileBreakpoint(TransientProfile profile, std::size_t index);
TransientProfile setBreakpointTime(TransientProfile profile, std::size_t index, double t);
TransientProfile setBreakpointPower(TransientProfile profile, std::size_t index, double powerW);

// --------------------------------------------------------------------------------------------
// Preset generators — parameterized in the UI, compiled to PWL. The COMPILE is Lane B's
// generator (D-E9-5); `compilePresetProfileFallback` is the UI-side preview + standalone
// fallback the controller seam defaults to until Lane B's generator is wired in. The four
// shapes are pure PWL geometry (no physics), so the fallback and Lane B's generator agree on
// the trivial cases the ctests pin; a divergence (e.g. Lane B adds post-breakpoint substep
// sampling) is reconciled at the seam, not here.
// --------------------------------------------------------------------------------------------
/// SinglePulse ([QW-2] v0.7.1): the XOC bread-and-butter shape ("W for N s, then 0") — listed
/// FIRST in the editor; compiles through the SAME authoritative step generator
/// (stepProfile(W, 0, widthS)) so no period/duty arithmetic is required of the user.
enum class TransientPresetKind : std::uint8_t { Constant, Step, Pl1Pl2, PulseTrain, SinglePulse };

const char* transientPresetLabel(TransientPresetKind kind);

struct TransientPresetParams {
  // Constant: `constantW` held for the whole duration.
  double constantW{400.0};
  // Step: `step0W` until `stepTimeS`, then `step1W`.
  double step0W{200.0};
  double step1W{800.0};
  double stepTimeS{10.0};
  // PL1/PL2 (Intel boost model): PL2 (boost) for [0, tauS], then PL1 (sustained) to the end.
  double pl2W{1000.0};  ///< PL2 boost power
  double pl1W{500.0};   ///< PL1 sustained power
  double tauS{28.0};    ///< Tau — the boost window
  // Pulse train: alternates `pulseHighW`/`pulseLowW` on `pulsePeriodS` at `pulseDuty` (0..1),
  // repeated across the duration.
  double pulseHighW{900.0};
  double pulseLowW{100.0};
  double pulsePeriodS{5.0};
  double pulseDuty{0.5};
  // Single pulse ([QW-2]): `singleW` from t = 0 for `singleWidthS`, then 0 to the end.
  double singleW{800.0};
  double singleWidthS{10.0};
};

/// Which param fields a kind uses — drives both the editor's field visibility and the tests.
struct TransientPresetFieldMask {
  bool constantW{false};
  bool step0W{false}, step1W{false}, stepTimeS{false};
  bool pl2W{false}, pl1W{false}, tauS{false};
  bool pulseHighW{false}, pulseLowW{false}, pulsePeriodS{false}, pulseDuty{false};
  bool singleW{false}, singleWidthS{false};  // [QW-2]
};
TransientPresetFieldMask transientPresetFieldMask(TransientPresetKind kind);

struct TransientPresetValidation {
  bool ok{false};
  std::vector<std::string> problems;
};
/// Reject negative powers, non-positive periods/tau, a step/tau outside (0, duration), and a
/// duty outside [0, 1] — only for the fields the kind actually uses.
TransientPresetValidation validatePresetParams(TransientPresetKind kind,
                                                const TransientPresetParams& params,
                                                double durationS);

/// The normalized parameter set handed to the generator (the tested "compile parameters"):
/// negative powers clamped to 0, times clamped into (0, durationS), duty into [0, 1]. Only the
/// kind's own fields are touched; the rest pass through unchanged.
TransientPresetParams normalizePresetParams(TransientPresetKind kind,
                                            const TransientPresetParams& params, double durationS);

/// UI-side preview / standalone fallback compile. Assumes `params` is already normalized.
TransientProfile compilePresetProfileFallback(TransientPresetKind kind,
                                              const TransientPresetParams& params, double durationS);

// --------------------------------------------------------------------------------------------
// Transient spec draft — the editable TransientSpec (D-E9-12). Frame budget is edited in MB and
// the junction limit in °C at the presentation boundary; this struct is SI (bytes/kelvin) so
// the run gate and the submit adapter read canonical values.
// --------------------------------------------------------------------------------------------
struct TransientSpecDraft {
  double durationS{60.0};
  double dtMaxS{1.0};
  bool refineAfterBreakpoint{false};
  /// Refinement COUNT applied when the toggle is on (review F-5: a persisted
  /// refineAfterBreakpoint count must survive the draft round-trip — the draft used to collapse
  /// any count to the constant 4, silently rewriting the file AND diverging UI-Run numerics
  /// from CLI --run-transient on the same design). 4 remains the default for a freshly
  /// toggled-on draft (Lane C's schema example value).
  int refineCount{4};
  int maxSteps{20000};
  double frameBudgetBytes{512.0 * 1024.0 * 1024.0};  ///< default ~512 MB (D-E9-12)
  /// Keyframe stride in steps; 0 = AUTO (elided from the persisted spec ⇒ the engine derives
  /// the stride from the byte budget — review F-5: the old pinned 8 was a real
  /// keyframe-retention behavior change vs the engine's absent default).
  int keyframeStride{0};
  bool keepPeak{true};
  bool hasJunctionLimit{false};
  double junctionLimitK{358.15};  ///< 85 °C — a conservative silicon default
  /// Persisted structural ceiling carried through the draft UNTOUCHED (no UI field — review
  /// F-5: Run must not silently DROP a hand-authored maxStepCellProduct from the design file).
  std::optional<std::int64_t> maxStepCellProduct;
  /// E9/β (D-E9β-1/9): pool posture. false = FROZEN (α — an unlimited boundary held at its
  /// t = 0 state); true = DYNAMIC (the β inventory + quasi-static cycle model). Persisted as
  /// `transient.pool { posture: "dynamic", macroStepK }` present-IFF dynamic.
  bool poolDynamic{false};
  /// Cycle operating-point refresh cadence (every K steps + at every breakpoint). Pool physics
  /// still advance every dt. Carried FAITHFULLY (the engine refuses < 1 loudly — the NEW-3
  /// posture). 8 = the engine default.
  int poolMacroStepK{8};
  /// E9/γ (D-E9γ-7): the EXPERIMENTAL flag — a toggle only; the research-grade knobs below are
  /// design-file-only (no UI fields) and ride the draft FAITHFULLY (the F-5
  /// maxStepCellProduct pattern: Run must never drop or rewrite them). The engine refuses
  /// γ + frozen pool and out-of-range knobs loudly (TRANSIENT_BAD_SPEC).
  bool gammaEnabled{false};
  std::optional<double> gammaTauPulldownS;
  std::optional<double> gammaTauCondenserS;
  std::optional<double> gammaEvapWallJK;
  std::optional<double> gammaLoopVaporVolM3;
  std::optional<double> gammaRewetFraction;
};

/// Clamp the draft to a runnable shape: duration/dtMax strictly positive, maxSteps >= 1,
/// keyframeStride >= 0 (0 = auto/budget-derived), frame budget at a sane floor, junction limit
/// finite-positive. refineCount and maxStepCellProduct are carried FAITHFULLY — a nonsensical
/// persisted value is the engine's to refuse loudly (TRANSIENT_BAD_SPEC), never silently
/// clamped or dropped here, so UI-Run and CLI --run-transient agree on the same design file
/// (review F-5 philosophy; delta-review NEW-3 removed the old [0, 32] refineCount clamp).
TransientSpecDraft normalizeSpecDraft(TransientSpecDraft draft);

// --------------------------------------------------------------------------------------------
// Persisted-config ⇄ draft mapping (review F-5 — ctest-pinned so Run can never silently rewrite
// the persisted transient spec). The DRAFT is the editable UI state; the persisted
// cryo::app::PlateTransientConfig (plate.transient, D-E9-7) is the design-file source of truth.
// Run writes the draft through transientConfigFromDraft, then lowers via the SAME shared
// lowering the headless CLI uses (transient_cli.hpp), so UI-Run and CLI marches of one design
// file agree. Round-trip contract: seed(config) then emit reproduces refineAfterBreakpoint /
// keyframeStride / junctionLimitK / maxStepCellProduct present-IFF and value-exact (maxSteps /
// frameBudgetBytes pin engine defaults when absent — recorded deviation N-1).
// --------------------------------------------------------------------------------------------
cryo::app::PlateTransientConfig transientConfigFromDraft(const TransientSpecDraft& d);
void seedDraftFromConfig(TransientSpecDraft& d, const cryo::app::PlateTransientConfig& cfg);

/// [QW-4] One-line echo of the spec a march was submitted with — "dur 60.0 s · dt ≤ 1.000 s ·
/// limit 85.0 °C · dynamic pool (K=8) · γ (EXPERIMENTAL)" — shown on the results' Spec row and
/// retained with the previous-run summary. Presentation-formatted (the units helpers), pure.
std::string transientSpecEcho(const TransientSpecDraft& d);

/// Copy contracts shared by the composed window and its focused panels. Kept pure so the
/// physically important posture/interpolation wording is ctest-pinned rather than buried in
/// ImGui-only code.
const char* transientScopeNote();
const char* transientPoolPostureNote(bool dynamic);
const char* transientPwlInterpolationNote();

/// [QW-7] Pre-seed the draft's junction limit from Plate Lab solve-for's Max junction
/// temperature so timeToLimit stops being invisible-by-default (audit T1-F5): IFF the draft
/// carries NO junction limit, solve-for is enabled, and the limit is finite-positive, flip
/// hasJunctionLimit on with that value. A limit the draft already holds (persisted or user-set)
/// is NEVER overwritten. Returns true when it seeded. Called by the shell on the window-open
/// transition and after a design-load reseed — the seeded value is visible + editable in the
/// spec panel before any Run persists it.
bool seedJunctionLimitFromSolveFor(TransientSpecDraft& d, bool solveForEnabled,
                                   double maxJunctionTempK);

/// Estimated march step count for the progress "k / N" display and the maxSteps warning — a
/// pure function of the spec + the profile breakpoints (Lane B owns the authoritative schedule;
/// this is the UI's honest estimate: sum over segments of ceil(segLen / dtMax), breakpoints
/// forced as nodes). `breakpointTimes` are the union of every source profile's breakpoint times
/// within (0, durationS), already sorted+deduped by the caller.
int estimateTransientSteps(const TransientSpecDraft& draft,
                           const std::vector<double>& breakpointTimes);

struct TransientRunGate {
  bool canRun{false};
  std::vector<std::string> reasons;  ///< why the Run button is disabled (empty ⇒ runnable)
};
/// The Run button's disabled-state logic, consistent with the plate panel idiom: needs a mesh, a
/// non-empty load, a transient-capable material (density AND cp — Lane A's D-E9-6 fields), a
/// positive duration, and no march already running. [QW-6] reasons are DEEP-LINKED: each names
/// the Plate Lab surface that fixes it, and when the design was saved with a mesh the no-mesh
/// reason names that mesh (`expectedMeshName` — the store already holds it). `emptyImportReason`
/// (AppState::emptyPlateImportReason) is the no-mesh reason after an import that left no plate
/// geometry: it replaces both "No mesh loaded" sentences, which would send the user to import a
/// mesh they have already loaded.
TransientRunGate transientRunGate(const TransientSpecDraft& draft, bool hasMesh, bool hasLoad,
                                  bool materialTransientCapable, bool running,
                                  const std::optional<std::string>& expectedMeshName = std::nullopt,
                                  const std::string& emptyImportReason = std::string());

/// E18 2A.7 (F1-gui-transient-bypasses-void): what the window's transient Run submits. The steady
/// Run (AppState::beginRunPlate), the sweep and --run-transient refuse a generated plate that
/// fails the generalised void invariant (E18 [F] rulings 39 and 40); the window's transient Run
/// refuses it here, with the same text (AppState::coldPlateGeneratorStatus().voidRefusal), before
/// anything is committed or submitted. Exactly one of the two is set when the plate can be
/// lowered: `refusal` for such a plate, else `input` = AppState::plateInput(). Both empty when
/// there is no plate input (no mesh; the run gate already blocks that). Generates and voxelizes
/// the plate when a generator block is set, so it is called once per Run, never per frame.
struct TransientSubmitInput {
  std::optional<cryo::PlateSimInput> input;
  std::optional<std::string> refusal;
};
TransientSubmitInput transientSubmitInput(const cryo::app::AppState& app);

// --------------------------------------------------------------------------------------------
// Scrubber — step→keyframe resolution + coalescing re-march request (D-E9-12). Keyframe steps
// are always kept for breakpoints + the peak-Tj step (Lane B); a scrubbed non-keyframe is
// re-marched from the nearest EARLIER keyframe (a deterministic pure fn of (spec, k)).
// --------------------------------------------------------------------------------------------
enum class ScrubResolutionKind : std::uint8_t { Keyframe, NeedsRemarch, OutOfRange };

struct ScrubResolution {
  ScrubResolutionKind kind{ScrubResolutionKind::OutOfRange};
  /// Keyframe: the resolved keyframe step (== the requested step). NeedsRemarch: the nearest
  /// earlier keyframe to march from (-1 ⇒ march from the t=0 initial state). OutOfRange: -1.
  int keyframeStep{-1};
};
/// `keyframeSteps` must be sorted ascending. `totalSteps` is the march length (valid steps are
/// 0..totalSteps-1).
ScrubResolution resolveScrubStep(int step, const std::vector<int>& keyframeSteps, int totalSteps);

/// Normalized slider tick positions (0..1) for a set of step indices (breakpoint + peak steps).
/// Out-of-range steps are dropped; totalSteps <= 1 yields no ticks.
std::vector<double> scrubberTickFractions(const std::vector<int>& steps, int totalSteps);

// --------------------------------------------------------------------------------------------
// Run-generation tokens (review F-3, MAJOR). Transient marches live OUTSIDE the engine-
// coordinator claim system (recorded α posture: the shell keeps its own running flag), but
// stale completions crossing a design load must still be attributable: the shell stamps every
// submitTransient/submitScrub with a token minted here from a shell-owned monotonic counter and
// adopts a TransientDone/ScrubDone ONLY when the echoed token matches the expected generation.
// The generation space is DISJOINT from coordinator-issued tokens (top bit set, and the
// coordinator's small monotonic generations can never reach it), so a transient-stamped
// progress snapshot leaking into the steady forward path can never satisfy ownsEngineJob.
// --------------------------------------------------------------------------------------------
inline constexpr std::uint64_t kTransientTokenGenerationBit = 1ull << 63;

/// The stamp for shell transient-run generation `generation` (>= 1; 0 is reserved for "none").
cryo::app::EngineJobToken transientJobToken(std::uint64_t generation);

/// True iff `token` is present and identifies exactly shell generation `generation`.
/// generation == 0 ("no march/result expected") matches nothing — every completion is stale.
bool transientTokenCurrent(const std::optional<cryo::app::EngineJobToken>& token,
                           std::uint64_t generation);

struct TransientScrubberState {
  int selectedStep{0};
  /// Coalescing latest-only re-march request (send newest wins — a scrub drag fires many).
  std::optional<int> pendingScrubStep;
  /// The step whose field is currently shown in the viewport (keyframe or re-march response).
  int shownStep{-1};
  /// A re-march is in flight for `pendingScrubStep` — drives the subtle pending indicator.
  bool remarchInFlight{false};
};
/// Record a scrub to `step` (coalescing: overwrites any pending request).
void requestScrubStep(TransientScrubberState& state, int step);
/// Pop the latest pending re-march request (returns + clears it).
std::optional<int> takeScrubRequest(TransientScrubberState& state);

// --------------------------------------------------------------------------------------------
// Number-field draft store — the number_field_model draft pattern (blur-commit buffering),
// self-contained so the transient slice never depends on PlateLabUiState. ImGui-free (ids are
// stored as their underlying integer); the draw helper `transientNumberField` owns the ImGui id
// computation + buffering (profile_editor.cpp).
// --------------------------------------------------------------------------------------------
struct TransientFieldDraft {
  std::string text;
  bool editing{false};
};

// --------------------------------------------------------------------------------------------
// The native-only transient UI state slice (held by the shell, ONE per app). ImGui-free so the
// pure transitions above stay ctest-able; the device-bound viewport texture cache lives in the
// shell (like plateViewportCache), never here.
// --------------------------------------------------------------------------------------------
struct TransientUiState {
  bool open{false};  ///< the "Transient load" dockable window is shown

  /// Latched synchronously by the CANCEL click and cleared when `live.running` falls false. This
  /// gives immediate UI acknowledgement while the worker finishes its one in-flight operation.
  bool cancelRequested{false};

  TransientSpecDraft spec;

  int selectedSource{0};  ///< which source the profile editor is editing

  /// Preset row state (the parameters gathered before the compile-to-PWL). Single pulse is
  /// the default + first-listed shape ([QW-2] — the XOC bread-and-butter).
  TransientPresetKind presetKind{TransientPresetKind::SinglePulse};
  TransientPresetParams presetParams;

  TransientScrubberState scrubber;

  /// The transient window's own field viewport preferences (2D slice / 3D orbit). The texture
  /// cache is shell-owned.
  PlateViewportState viewport;

  /// number_field_model draft buffers, keyed by the fully-scoped ImGui id.
  std::unordered_map<std::uint32_t, TransientFieldDraft> fieldDrafts;
};

// --- profile store accessors (LABEL-keyed — the INTEGRATION seam, repointed at E9α merge) ----
// The store is the PERSISTED cryo::app::PlateLabState::transientProfiles vector (Lane C's
// design-file source of truth): profiles bind to sources BY LABEL (Lane B's SourceProfile
// binding — an unlabeled source cannot hold a profile; the editor warns and disables the
// profile UI for it). Setters normalize (sorted-by-t, non-negative) before storing; an empty
// profile clears its entry. Conversion between the view TransientProfile ({t, powerW} rows) and
// the persisted {tS, powerW} array pairs happens here, at the accessor boundary.
using TransientProfileStore = std::vector<cryo::app::PlateSourcePowerProfile>;

bool hasTransientProfile(const TransientProfileStore& store, const std::string& label);
std::optional<TransientProfile> transientProfileFor(const TransientProfileStore& store,
                                                    const std::string& label);

/// F-6 rename-carry (review MINOR): editing a source's label must carry its label-keyed profile
/// entry along — otherwise the entry orphans and the design-file writer silently loses it on
/// the next save (it can only ride a source whose label still matches). Renames the entry keyed
/// `oldLabel` to `newLabel` in place IFF the move is unambiguous and lossless:
///  - `oldLabel` is non-empty and has an entry (nothing to carry otherwise);
///  - `newLabel` is non-empty (an empty label cannot key an entry — the profile stays under
///    `oldLabel`, orphaned, and the WRITER warns loudly rather than this hook guessing);
///  - no OTHER source still carries `oldLabel` (a shared duplicate label must not be stolen
///    from the sources that keep it — the duplicate-label mess itself is recorded N-9);
///  - no entry is already keyed `newLabel` (never silently clobber another source's profile).
/// Returns true when the entry was renamed.
bool renameTransientProfileLabel(TransientProfileStore& store, const std::string& oldLabel,
                                 const std::string& newLabel, bool otherSourceStillHasOldLabel);
void setTransientProfile(TransientProfileStore& store, const std::string& label,
                         TransientProfile profile);
void clearTransientProfile(TransientProfileStore& store, const std::string& label);

/// The union of every stored profile's breakpoint times within (0, durationS), sorted+deduped —
/// the forced schedule nodes for `estimateTransientSteps` and the scrubber tick marks.
std::vector<double> transientBreakpointTimes(const TransientProfileStore& store, double durationS);

// --------------------------------------------------------------------------------------------
// [QW-3] Staleness — VALUE equivalence over exactly what a Run consumes. The shell snapshots
// the emitted config + the profile store (+ plateInputRevision) at submit and compares each
// frame: any drift marks the displayed chart/results/scrubber stale (the cycle's asterisk
// idiom, which the transient window lacked — audit T4-F2). Value comparison (not edit
// instrumentation) so no edit site can be missed. Both are exact compares: any numeric drift
// IS staleness. Store equivalence is order-sensitive (edits preserve order; a pure reorder
// reading as stale is accepted — it cannot false-negative).
// --------------------------------------------------------------------------------------------
bool transientConfigsEquivalent(const cryo::app::PlateTransientConfig& a,
                                const cryo::app::PlateTransientConfig& b);
bool transientProfileStoresEquivalent(const TransientProfileStore& a,
                                      const TransientProfileStore& b);

}  // namespace cryostudio::ui
