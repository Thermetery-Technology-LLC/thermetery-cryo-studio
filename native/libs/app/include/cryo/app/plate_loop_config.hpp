// ============================================================================================
// cryo/app/plate_loop_config.hpp — E13/P2 (D-E13-17): the app-level PERSISTED `plate.loop` block
// (identical plates × per-station power scale, one manifold inlet) + the pure lowering helpers
// that instantiate N × M PlateLoopStationSpecs from the SINGLE plate document.
//
// Plain types (the plate_transient_config.hpp precedent); no app_state.hpp include. SI in the
// store (kg/s, Pa, K); presentation units live at the NumberField boundary. Reader/writer/patch
// chain live in app_state.cpp / plate_document_patch.cpp (present-IFF `plate.loop.has_value()`,
// slot after `interfaces` and before `transient`; malformed ⇒ absent; presets clear).
// NATIVE-ONLY — the web preserves the block raw (D-E13-19) and never executes it.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate_loop.hpp"
#include "cryo/types.hpp"

namespace cryo::app {

enum class LoopInletSource : std::uint8_t { FromCycle, Manual };

/// SI in the store. Every manual key persists regardless of `source` (the PlateChannelsUI
/// discipline), so switching the radio never loses an authored value.
struct PlateLoopUI {
  bool enabled{true};
  int branches{1};                   ///< 1..kLoopMaxBranches (parallel off one header).
  int stationsPerBranch{1};          ///< 1..kLoopMaxStationsPerBranch (series per branch).
  LoopInletSource source{LoopInletSource::FromCycle};
  std::string fluidManual{"R134a"};
  cryo::LoopPhase phaseManual{cryo::LoopPhase::TwoPhase};
  double mdotManual{0.02};           ///< kg/s
  double pressureManual{3e5};        ///< Pa
  double qualityManual{0.2};         ///< 0..1 (TwoPhase)
  double temperatureManual{300.0};   ///< K (SinglePhase)
  cryo::E0Reference e0Reference{cryo::E0Reference::Inlet};
  /// Branch-major, size branches·stationsPerBranch; EMPTY ⇒ every scale 1 (the canonical form).
  std::vector<double> powerScales;
  // E15/M1 (D-E15-11): the secondary-loop sub-objects, persisted as `plate.loop.{fluid, lines,
  // pump, sink}` AFTER `inlet` and before `e0Reference`, each present-IFF authored and adopted
  // ALL-OR-NOTHING on load (one malformed member drops THAT sub-object only). `sink` present ⇒
  // the run carries `PlateLoopSpec::secondary` (the sink closes the loop); the authored manual
  // inlet keys persist regardless and are SHADOWED by the derived state. Declared LAST.
  std::optional<cryo::CoolantFluidSpec> fluid;
  std::optional<cryo::SecondaryLinesSpec> lines;
  std::optional<cryo::PumpSpec> pump;
  std::optional<cryo::SinkSpec> sink;
};

/// E15/M1: the loop runs as a SECONDARY coolant loop IFF a sink is authored (D-E15-11).
inline bool loopHasSecondary(const PlateLoopUI& ui) { return ui.sink.has_value(); }

// --------------------------------------------------------------------------------------------
// E18 2F.1 (spec 2F, "Data model and validation"): the secondary-loop admission checks as ONE
// pure function. AppState::loopRunBlocker's secondary branch returns the FIRST issue's text, and
// the Loop card lists every issue under its section, so the panel and the run gate cannot drift.
// --------------------------------------------------------------------------------------------

/// The Loop card section an issue belongs to. The inlet-source and phase admissions are Chiller
/// issues: enabling the chiller loop sets both (spec 2F, edge case "a loaded fromCycle inlet
/// source with a sink: the Chiller section shows the existing blocker").
enum class LoopSection : std::uint8_t { Fluid, Pump, Lines, Chiller };

struct LoopIssue {
  LoopSection section{LoopSection::Chiller};
  std::string text;  ///< The run-gate string, byte for byte (loopRunBlocker returns the first).
  bool operator==(const LoopIssue&) const = default;
};

/// What the fromCycle sink admission needs from outside the loop block. `graphCompiles` and
/// `thermalEvaporator` are read only when `cycleSolved`; `thermalEvaporator` only when
/// `graphCompiles` (each check presupposes the one before it).
struct SecondaryLoopContext {
  bool cycleSolved{false};        ///< a cycle result that is ok and has at least one loop
  bool graphCompiles{false};      ///< compileGraph(nodes, edges) produced a spec
  bool thermalEvaporator{false};  ///< loops[0]'s absorber is a thermal Evaporator part
};

/// The secondary-loop issues of `ui`, in the run gate's order: Chiller (inlet source, phase,
/// sink), then Pump, then Lines, with today's loopRunBlocker strings byte for byte, followed by
/// the invariants the design-file parser enforces (`secondary_loop_json.hpp`), again Chiller,
/// Pump, Lines: every set sink and pump number finite, and per line a finite length >= 0, a
/// finite inner diameter > 0, a finite bend count >= 0, finite optional numbers, and `uaAmbient`
/// only with `tAmbient`. A value that breaks one of those would be dropped on reload (the whole
/// `sink`, `pump` or `lines` object goes), so it is an issue before it can be saved. EMPTY when
/// `ui` carries no sink (no secondary loop: fluid, lines and pump are then ignored by the run).
/// Independent checks are all listed; a check that presupposes another is skipped when that one
/// fails, so the FIRST issue is always the string the early-return gate gave.
std::vector<LoopIssue> secondaryLoopIssues(const PlateLoopUI& ui, const SecondaryLoopContext& ctx);

inline constexpr int kLoopMaxBranches = 16;
inline constexpr int kLoopMaxStationsPerBranch = 8;

std::string loopBranchId(int branch1);                       ///< "b{branch}" (1-based)
std::string loopStationId(int branch1, int station1);        ///< "b{branch}s{station}"
int loopStationCount(const PlateLoopUI& ui);                 ///< branches·stationsPerBranch
double powerScaleAt(const PlateLoopUI& ui, int branch1, int station1);   ///< 1 when empty
/// Re-shape a branch-major scale vector from (oldB × oldS) to (B × S): entries whose (b, s)
/// still exists are kept, new slots pad 1.0.
std::vector<double> resizedPowerScales(const std::vector<double>& old, int oldB, int oldS, int B,
                                       int S);
std::vector<double> canonicalPowerScales(std::vector<double> scales);   ///< all 1 ⇒ empty
/// N×M copies of `base` with load.sources[].power AND sourceBodies[].power multiplied by the
/// scale (a scale of exactly 1 leaves the bytes untouched). Ids: loopBranchId / loopStationId.
std::vector<cryo::PlateLoopBranchSpec> instantiateLoopStations(const cryo::PlateSimInput& base,
                                                               const PlateLoopUI& ui);
/// Branch-major flat index ↔ station; nullptr / −1 when out of range.
const cryo::PlateLoopStationResult* loopStationAt(const cryo::PlateLoopResult& r, int flatIndex);
int hottestLoopStation(const cryo::PlateLoopResult& r);      ///< argmax plate.Tmax over ok stations; ties lowest; 0 if none
int loopStationCount(const cryo::PlateLoopResult& r);

}  // namespace cryo::app
