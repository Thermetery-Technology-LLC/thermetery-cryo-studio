// ============================================================================================
// loop_panel_model.hpp - pure, display-ready Loop-of-plates card + results presentation
// (E13/P2, D-E13-17). Renderers own layout only; this model owns every string, threshold,
// note and row. ImGui-free. No web twin — D-E13-11.
//
// Link contract: cryo_app (the plain cryo/plate_loop.hpp types — never the CoolProp-gated
// cryo_coupled entry point), plus, since E18 2F.2, cryo_coolant (the CoolProp-free
// cryo::coolantLibrary() registry behind loopCoolantOptions) and cryo_core's PRIVATE src
// headers coolant_fluid_json.hpp / secondary_loop_json.hpp (header-only, nlohmann through
// cryo_core), which the section setters use to refuse a value the design-file parser would drop.
// A consumer adds "${CMAKE_SOURCE_DIR}/libs/core/src" to its include path (the cryostudio target
// already does). Since E18 2F.6 a consumer also links ui/platelab/results_panel_model.cpp (and the
// plate_panel_model.cpp it needs, with cryo_plate and libs/plate/src): an Evaporator Apply refusal
// is presented through presentPlateApplyStatus.
// Since E18 2F.8 a consumer also links ui/platelab/number_field_model.cpp: loopFieldShownText formats with formatNumberFieldValue.
//
// E18 2F.2 (spec 2F, "Panel model"): the chiller-loop toggle, the loop's own coolant options and
// label, the Fluid / Pump / Lines / Chiller section views, the Apply button view and their
// strings. Transitions are pure functions of (PlateLoopUI, sink stash); every AppState-taking
// setter below is a USER MUTATOR: it marks the open document transaction through
// AppState::markUserEdit (E17 1B, [F] rulings 32 and 38), writes plate.loop and advances
// plateInputRevision once, so inside one shell transaction one call is one undo step. A setter
// that changes nothing, or refuses, marks nothing and advances nothing. The sink stash is
// non-persisted UI state: the caller owns it (2F.3 keeps it in PlateLabUiState), and it never
// enters plate.loop, the history snapshots or serializeDesign().
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/plate_loop_config.hpp"
#include "cryo/plate_loop.hpp"
#include "ui/platelab/results_panel_model.hpp"

namespace cryostudio::ui {

/// "{B} × {S} = {N} station(s) · {single station|series|parallel manifold|parallel branches of
/// series stations}". Non-positive counts clamp to 1.
std::string loopTopologyLabel(int branches, int stationsPerBranch);

/// The FromCycle inlet line: "from cycle: {refrigerant} · {ṁ g/s} · {P4 bar} · h {h4 kJ/kg}"
/// read off cycleResult.loops[0] + state point "4" (the app_state FromCycle rule), or the
/// "No solved cycle …" advisory when no solved loop / no p4 is available. Manual ⇒ nullopt.
/// `source` is passed explicitly: the persisted `plate.loop` block is WP-B's (the panel hands
/// `st.plate.loop->source`).
std::optional<std::string> loopInletReadout(const cryo::app::AppState& st,
                                            cryo::app::LoopInletSource source);

/// Present-IFF the loop has MORE than four stations: names the cost class of a loop run.
std::optional<std::string> loopCostNote(int branches, int stationsPerBranch);

/// One station of the 7-column loop table (branch-major). A FAILED station (plate.ok == false)
/// keeps its id / ṁ / T in (the inlet state was resolved before the solve) and em-dashes the
/// rest; tone Warning.
struct LoopStationRow {
  std::string id;
  std::string mdotGs;
  std::string tIn;
  std::string tOut;
  std::string deltaPKpa;
  std::string dutyW;
  std::string tMax;
  bool failed{false};
  PlateResultTone tone{PlateResultTone::Default};
};

struct LoopResultsView {
  std::string title;                        ///< "Loop of plates ({B} × {S})"
  /// Whole-loop rows: Total duty / Common ΔP / Split (chip) / Flow ratio / [Ledinegg chip] /
  /// Mixed exit. EMPTY when the loop result is not ok (see `error`).
  std::vector<PlateResultRow> rows;
  std::vector<LoopStationRow> table;        ///< branch-major, every recorded station
  std::vector<std::string> stationChoices;  ///< id + " (hottest)" on the hottest station
  int selected{0};                          ///< clamped into [0, table.size() − 1] (0 when empty)
  std::vector<cryo::SimWarning> warnings;   ///< the LOOP_* list, verbatim and unreordered
  /// Present IFF the loop result is not ok (the engine's message, "Unknown error" fallback).
  std::optional<std::string> error;
};

/// Pure presentation of a PlateLoopResult. `phase` picks the two-phase ("x …") or sensible
/// (temperature) exit forms; `selected` is the branch-major station index to clamp.
LoopResultsView presentLoopResults(const cryo::PlateLoopResult& result, int selected,
                                   cryo::LoopPhase phase);

// ============================================================================================
// E18 2F.2 — the chiller loop (a secondary coolant loop: the sink closes it, D-E15-11)
// ============================================================================================

/// The Loop card checkbox that turns the chiller loop on and off, and its tooltip.
inline constexpr const char* kChillerLoopToggleLabel = "Chiller loop";
std::string chillerLoopToggleTooltip();
/// The notice disableChillerLoop's user mutator returns (spec 2F, "Data model and validation").
std::string chillerLoopDisabledNotice();
/// Undo-step labels of the two toggles.
inline constexpr const char* kEnableChillerLoopLabel = "Enable chiller loop";
inline constexpr const char* kDisableChillerLoopLabel = "Disable chiller loop";

/// Pure transition: the chiller loop ON. Restores `stash` into ui.sink and clears the stash, or,
/// with no stash, creates {setpoint, supplyT = temperatureManual}. Sets fluid {coolprop, Water}
/// only when fluid is absent and pump {fixedFlow, mdot = mdotManual} only when pump is absent, so
/// an authored fluid and pump are kept as they are and the derived inlet ṁ does not move. Sets
/// source Manual and phase SinglePhase. Already on (a sink present): nothing changes and the stash
/// is left alone.
void enableChillerLoop(cryo::app::PlateLoopUI& ui, std::optional<cryo::SinkSpec>& stash);
/// Pure transition: the chiller loop OFF. Moves ui.sink into `stash` (replacing what it held) and
/// keeps fluid, lines and pump. Source and phase are NOT restored (the inlet stays single-phase
/// manual). Already off: nothing changes.
void disableChillerLoop(cryo::app::PlateLoopUI& ui, std::optional<cryo::SinkSpec>& stash);

/// What one panel setter did. `changed` IFF plate.loop was written (one mark, one revision bump).
/// `refusal` is set IFF the value was refused: nothing was written or marked, and the text says
/// why (for a value the design-file parser would drop, the matching secondaryLoopIssues text).
/// `notice` carries a one-line message for the card (disabling the chiller loop).
struct LoopCommit {
  bool changed{false};
  std::optional<std::string> refusal;
  std::optional<std::string> notice;
};

/// User mutator: the chiller-loop toggle. `on` runs enableChillerLoop, `!on` disableChillerLoop
/// (whose notice is returned). No loop block, or the toggle already in that state: nothing.
LoopCommit setChillerLoop(cryo::app::AppState& st, std::optional<cryo::SinkSpec>& stash, bool on);

// ---- Fluid ---------------------------------------------------------------------------------

/// One row of the loop's own coolant list: one per cryo::coolantLibrary() row, in its order, and
/// EVERY row carries an explicit spec, Water included ({coolprop, "Water"}): the loop never
/// relies on the absent-fluid fallback, which takes the inlet name (fluidManual), not Water. An
/// INCOMP solution row carries kLoopDefaultMassFraction.
struct LoopCoolantOption {
  std::string label;
  cryo::CoolantFluidSpec spec;
};
inline constexpr double kLoopDefaultMassFraction = 0.3;
std::vector<LoopCoolantOption> loopCoolantOptions();
/// The combo row after the library rows. It is not a loopCoolantOptions() row: it opens the
/// custom-fluid editor (2F.4), which writes the fluid only once it is complete.
std::string loopCoolantCustomRow();
/// The combo preview: the matching library row's label, "Custom: <label>" ("Custom: unnamed
/// fluid" without one), the fluid's display name when no row matches, and with fluid ABSENT the
/// inlet name the run actually uses: "<fluidManual> (legacy: taken from the inlet name)".
std::string loopCoolantLabel(const cryo::app::PlateLoopUI& ui);
/// The undo label of every coolant setter, the custom-fluid editor's commit included (2F.8: one
/// definition for both models).
inline constexpr const char* kEditCoolantLabel = "Edit coolant";
/// User mutator: pick a library row. A fluid of the same kind and name is kept as it is (its
/// mass fraction included), so re-picking the current row changes nothing. Label "Edit coolant".
LoopCommit selectLoopCoolant(cryo::app::AppState& st, const LoopCoolantOption& option);
/// User mutator: an INCOMP solution's mass fraction, in percent. Refused unless finite and in
/// (0, 100); CoolProp's fitted range is checked by the run and the preview, not here. A pure
/// INCOMP fluid (no mass fraction) or a non-INCOMP fluid: nothing.
LoopCommit setLoopCoolantMassFraction(cryo::app::AppState& st, double percent);

// ---- Pump ----------------------------------------------------------------------------------

/// The pump numbers, in the units the Pump section shows them in. VolumeFlow is L/min (stored
/// m³/s), Mdot g/s (stored kg/s), A0 kPa (stored Pa); A1 and A2 keep the stored mass-flow form
/// (Pa per kg/s and Pa per (kg/s)²); Efficiency is the stored fraction (0, 1].
enum class LoopPumpField : std::uint8_t { VolumeFlow, Mdot, A0, A1, A2, Efficiency };
/// User mutator ("Add pump"): pump {fixedFlow, mdot = mdotManual} when no pump is authored.
LoopCommit addLoopPump(cryo::app::AppState& st);
/// User mutator: fixed flow or curve. The other kind's numbers are kept (switching back restores
/// them; the run reads only what its kind needs). Label "Edit pump".
LoopCommit setLoopPumpKind(cryo::app::AppState& st, cryo::PumpKind kind);
/// User mutator: one pump number in display units; nullopt clears the key. Writing VolumeFlow
/// clears mdot and writing Mdot clears volumeFlow (a pump takes one of them). Refused when the
/// value is not finite (the parser drops the whole pump). Gate problems (a0 <= 0, a1 > 0, an
/// efficiency outside (0, 1], no flow) are written and listed as Pump issues: Run is blocked and
/// the values are kept. No pump: nothing. Label "Edit pump".
LoopCommit setLoopPumpNumber(cryo::app::AppState& st, LoopPumpField field,
                             std::optional<double> value);
/// User mutator: pump heat to the fluid (curve pumps). false clears the key (absent ⇒ false).
LoopCommit setLoopPumpHeatToFluid(cryo::app::AppState& st, bool on);

// ---- Lines ---------------------------------------------------------------------------------

enum class LoopLineEnd : std::uint8_t { Supply, Return };
/// The line numbers, in display units: Length m, InnerDiameter mm, Bends count, HeatGain W,
/// AmbientUA W/K, AmbientT °C.
enum class LoopLineField : std::uint8_t { Length, InnerDiameter, Bends, HeatGain, AmbientUA, AmbientT };
inline constexpr double kLoopDefaultLineLengthM = 1.0;     ///< a new line: 1 m ...
inline constexpr double kLoopDefaultLineDiameterM = 0.019; ///< ... of 19 mm (3/4 in) bore
/// User mutator ("Add supply line" / "Add return line"): a line of the defaults above.
LoopCommit addLoopLine(cryo::app::AppState& st, LoopLineEnd end);
/// User mutator: remove one line; removing the last one clears `lines`.
LoopCommit removeLoopLine(cryo::app::AppState& st, LoopLineEnd end);
/// User mutator: one line number in display units; nullopt clears an optional key (HeatGain,
/// AmbientUA, AmbientT; Bends clears to 0). Refused whenever the parser would drop the line on
/// reload: a length below 0, an inner diameter of 0 or less, a negative bend count, a value that
/// is not finite, clearing length or diameter, an ambient UA with no ambient temperature, or
/// clearing the temperature under an ambient UA. The refusal is the matching issue text. No such
/// line: nothing. Label "Edit loop lines".
LoopCommit setLoopLineNumber(cryo::app::AppState& st, LoopLineEnd end, LoopLineField field,
                             std::optional<double> value);

// ---- Chiller -------------------------------------------------------------------------------

/// The sink numbers, in display units: SupplyT °C, UA W/K, Tsat °C.
enum class LoopSinkField : std::uint8_t { SupplyT, UA, Tsat };
/// User mutator: setpoint, evaporator UA or from the Builder cycle. The other kinds' numbers are
/// kept. No sink: nothing. Label "Edit chiller".
LoopCommit setLoopSinkKind(cryo::app::AppState& st, cryo::SinkKind kind);
/// User mutator: one sink number in display units; nullopt clears it. Refused when not finite.
LoopCommit setLoopSinkNumber(cryo::app::AppState& st, LoopSinkField field,
                             std::optional<double> value);

// ---- Section views -------------------------------------------------------------------------

/// One numeric field: its label, its unit suffix ("" for none), the value in that unit (absent ⇒
/// the key is not authored) and the digits it shows.
struct LoopNumberField {
  std::string label;
  std::string unit;
  std::optional<double> value;
  int digits{2};
  /// E18 2F.3: an emptied field passes nullopt to its setter (which clears the key, or refuses
  /// with the issue text). False only where the setter takes no "clear" (the mass fraction).
  bool clearable{true};
};

struct LoopFluidSectionView {
  std::string title;                       ///< "Fluid"
  std::string comboLabel;                  ///< loopCoolantLabel
  std::vector<std::string> options;        ///< loopCoolantOptions() labels, in order
  int selected{-1};                        ///< index of the matching row, −1 when none
  std::string customRow;                   ///< loopCoolantCustomRow()
  bool showMassFraction{false};            ///< an INCOMP solution (a pure INCOMP fluid has none)
  LoopNumberField massFraction;            ///< %
  std::string hint;                        ///< what kind of property source this is
  std::vector<std::string> notes;          ///< freeze guard, E0 hCoolant, channels fluid
  std::vector<std::string> issues;         ///< the Fluid issues, run-gate text
};

struct LoopPumpSectionView {
  std::string title;                       ///< "Pump"
  bool present{false};                     ///< a pump object is authored
  std::string addButton;                   ///< "Add pump" (shown when !present)
  std::optional<std::string> absentNote;   ///< with no pump: fixed flow at the inlet ṁ
  std::vector<std::string> kindChoices;    ///< {"Fixed flow", "Pump curve"}
  int kindSelected{0};
  LoopNumberField volumeFlow;              ///< L/min
  LoopNumberField mdot;                    ///< g/s
  std::string flowNote;                    ///< what the flow means for this kind
  bool showCurve{false};                   ///< a0, a1, a2, efficiency
  bool showHeatToFluid{false};             ///< curve pump, or any pump whose heatToFluid is set
                                           ///< (a fixed-flow pump with it set is a Run-blocking Pump
                                           ///< issue: the control stays so the user can clear it)
  LoopNumberField a0;                      ///< kPa
  LoopNumberField a1;                      ///< Pa/(kg/s)
  LoopNumberField a2;                      ///< Pa/(kg/s)²
  LoopNumberField efficiency;              ///< fraction
  std::string curveNote;                   ///< the stored mass-flow form
  std::string heatToFluidLabel;
  bool heatToFluid{false};
  std::vector<std::string> issues;
};

struct LoopLineView {
  std::string title;                       ///< "Supply line" / "Return line"
  bool present{false};
  std::string addButton;                   ///< "Add supply line" / "Add return line"
  std::string removeButton;                ///< "Remove supply line" / "Remove return line"
  LoopNumberField length;                  ///< m
  LoopNumberField innerDiameter;           ///< mm
  LoopNumberField bends;                   ///< count
  LoopNumberField heatGain;                ///< W
  LoopNumberField ambientUA;               ///< W/K
  LoopNumberField ambientT;                ///< °C
};

struct LoopLinesSectionView {
  std::string title;                       ///< "Lines"
  LoopLineView supply;
  LoopLineView ret;
  std::string hint;
  std::vector<std::string> issues;
};

struct LoopChillerSectionView {
  std::string title;                       ///< "Chiller"
  std::vector<std::string> kindChoices;    ///< {"Setpoint", "Evaporator UA", "From Builder cycle"}
  int kindSelected{0};
  bool showSupplyT{false};
  LoopNumberField supplyT;                 ///< °C
  bool showUA{false};                      ///< UA and Tsat
  LoopNumberField UA;                      ///< W/K
  LoopNumberField Tsat;                    ///< °C
  std::optional<std::string> fromCycleNote;
  std::vector<std::string> issues;
};

/// The chiller-loop part of the Loop card. `chillerOn` IFF a sink is authored; the four sections
/// are filled only then. With the chiller loop on, the card hides the source radio, refrigerant,
/// phase, mass flow and inlet temperature/quality (`hideInletFields`) and relabels the pressure.
struct LoopChillerCardView {
  std::string toggleLabel;                 ///< kChillerLoopToggleLabel
  std::string toggleTooltip;
  bool chillerOn{false};
  bool hideInletFields{false};
  std::string pressureLabel;               ///< "Pump discharge pressure" / "Loop inlet pressure"
  std::optional<std::string> datumNote;    ///< D-E15-11: authored inlet values kept, not used
  std::optional<std::string> ignoredNote;  ///< fluid, lines or pump with no sink
  LoopFluidSectionView fluid;
  LoopPumpSectionView pump;
  LoopLinesSectionView lines;
  LoopChillerSectionView chiller;
};

/// Pure presentation of st.plate.loop (no loop block ⇒ a default view, chillerOn false). The
/// section issues are st.secondaryLoopIssues() split by LoopIssue::section, in order.
LoopChillerCardView presentLoopChillerCard(const cryo::app::AppState& st);

/// The Apply buttons under the loop results. With a sink the DX button (duty and ΔP into the DX
/// cold-plate part) is hidden; the Evaporator button shows only for evaporator-UA and fromCycle
/// sinks, the two that carry a capacity rate. No loop block or no sink: the DX button only.
struct LoopApplyButtonsView {
  bool showDxApply{false};
  std::string dxApplyLabel;
  bool showEvaporatorApply{false};
  std::string evaporatorApplyLabel;
  std::string evaporatorApplyTooltip;
};
LoopApplyButtonsView presentLoopApplyButtons(const std::optional<cryo::app::PlateLoopUI>& loop);

// ============================================================================================
// E18 2F.3 — what the authoring renderer (loop_panel.cpp) needs beyond the views above
// ============================================================================================

/// The text a section number field shows while it is not being edited: "" for an absent key,
/// else formatNumberFieldValue(value, digits), the plate NumberField's display rule. The
/// renderer draws this text and passes it to resolveLoopFieldBlur as `shown` (2F.8).
std::string loopFieldShownText(const LoopNumberField& field);

/// One blur of a section number field. The renderer shows `shown` (loopFieldShownText) in the
/// text box while the field is not being edited and hands the edited text back here when the box
/// loses focus.
///  - Unchanged: the text equals `shown`, or the box was emptied over an absent key. No setter.
///  - Invalid: no number could be read, the number read is not finite (1e999, "inf", "nan"), or
///    the box was emptied over a field that is not clearable. No setter; the box reverts to
///    `shown`.
///  - Clear: emptied over an authored, clearable key. The setter gets nullopt.
///  - Commit: std::strtod of the text after leading spaces and tabs, with any trailing text
///    ignored ("3.5x" commits 3.5). The setter gets it; a value it refuses comes back as
///    LoopCommit::refusal. This is not the plate field's own parser (parseFloatPrefix in
///    number_field_model.cpp): strtod also reads a hexadecimal number such as "0x10", which the
///    plate field reads as 0.
enum class LoopFieldBlurKind : std::uint8_t { Unchanged, Invalid, Clear, Commit };
struct LoopFieldBlur {
  LoopFieldBlurKind kind{LoopFieldBlurKind::Unchanged};
  std::optional<double> value;  ///< set IFF kind == Commit
};
LoopFieldBlur resolveLoopFieldBlur(std::string_view raw, std::string_view shown,
                                   const LoopNumberField& field);

/// The kind behind a row of LoopPumpSectionView::kindChoices / LoopChillerSectionView::kindChoices
/// (an index outside the list maps to the first row).
cryo::PumpKind loopPumpKindAt(int index);
cryo::SinkKind loopSinkKindAt(int index);

/// The one-line message the card shows under the chiller sections: the refusal of the last
/// refused value, or the notice of the last disable. It belongs to the plateInputRevision it was
/// recorded at and is shown only while that revision stands, so the next edit by any route
/// (another field, undo, redo, a design load) hides it. Non-persisted UI state
/// (PlateLabUiState::loopCardMessage); never part of plate.loop or of an undo step.
struct LoopCardMessage {
  std::string text;
  bool refusal{false};          ///< a refusal (warning tone) rather than a notice
  std::uint64_t revision{0};    ///< plateInputRevision after the commit
};
/// Record one setter's result: a refusal or a notice replaces the slot; a plain change clears it;
/// a call that did nothing leaves it as it is.
void recordLoopCommit(std::optional<LoopCardMessage>& slot, const LoopCommit& commit,
                      std::uint64_t revisionAfter);
/// The slot's message while its revision is current, else nullopt.
std::optional<LoopCardMessage> visibleLoopCardMessage(const std::optional<LoopCardMessage>& slot,
                                                      std::uint64_t revisionNow);

// ============================================================================================
// E18 2F.5 — the coolant property preview (spec 2F, "Custom editor and property preview")
//
// Before a run the Fluid section shows density, cp, viscosity, conductivity and the freeze
// point at the chiller anchor temperature, read off knot 0 of the table the run's prep builds
// (previewCoolant in solver_thread.hpp; the prep anchors that knot at the same temperature).
// CoolProp and INCOMP fluids are previewed on the solver thread, which owns PropsAPI (the
// coalescing submitCoolantPreview / takeCoolantPreview mailbox); library and custom fluids on
// the UI thread, because their builders are CoolProp-free. A preview is display only: no engine
// claim, no run record or ledger entry, no user edit, so it never dirties the document and
// never adds an undo step. The data types live here (plain cryo types, no CoolProp linkage) so
// PlateLabUiState, the worker mailbox and the presenter share one definition.
// ============================================================================================

/// The temperature the preview is read at: the setpoint of a setpoint sink, the evaporator
/// saturation temperature of an evaporator-UA sink, the solved cycle's Te for a fromCycle sink
/// (which is NOT the run's anchor: the run anchors at its own estimate of the coupled Te minus a
/// margin, so the card says so).
enum class CoolantPreviewAnchor : std::uint8_t { Setpoint, EvaporatorTsat, SolvedCycleTe };

/// One preview request: the loop fluid as the prep reads it (the loop's `fluid` object, else the
/// HEOS liquid named by the inlet fluid), the loop pressure datum and the anchor temperature.
/// Requests compare by value; the card shows a result only for the request it waits for.
struct CoolantPreviewRequest {
  cryo::CoolantFluidSpec fluid;
  double pressure{0};  ///< Pa (the authored pressure, read as the pump discharge datum).
  double anchorK{0};   ///< K
  CoolantPreviewAnchor anchor{CoolantPreviewAnchor::Setpoint};
  bool operator==(const CoolantPreviewRequest&) const = default;
};

/// True for the kinds whose table needs PropsAPI (CoolProp HEOS and INCOMP): those go to the
/// worker. Library and custom tables are built on the UI thread.
inline bool coolantPreviewOnWorker(const cryo::CoolantFluidSpec& fluid) {
  return fluid.kind == cryo::CoolantFluidKind::CoolProp ||
         fluid.kind == cryo::CoolantFluidKind::Incomp;
}

/// Knot 0 of the liquid table (SI): the state the prep anchors the run at.
struct CoolantPreviewKnot {
  double T{0};    ///< K
  double rho{0};  ///< kg/m³
  double cp{0};   ///< J/(kg·K)
  double mu{0};   ///< Pa·s
  double k{0};    ///< W/(m·K)
  bool operator==(const CoolantPreviewKnot&) const = default;
};

/// What previewCoolant returns: the inputs it was computed for (the identity the card compares
/// when it takes a result), knot 0, the freeze point, the validity ceiling of a dome-less table,
/// and the builder's own COOLANT_* rows. `knot` is absent when no table could be built (the rows
/// say why); `unavailable` is set when no preview could be attempted (CoolProp is not built in,
/// or its backend failed to start).
struct CoolantPreview {
  cryo::CoolantFluidSpec fluid;
  double pressure{0};
  double anchorK{0};
  std::string fluidName;                  ///< the table's fluid name (coolantFluidName otherwise)
  std::optional<CoolantPreviewKnot> knot;
  std::optional<double> freezeT;          ///< K; absent for HEOS liquids (no freeze guard)
  std::optional<double> ceilingT;         ///< K; the dome-less table's validity ceiling
  std::vector<cryo::SimWarning> rows;     ///< COOLANT_* rows, in the builder's order
  std::optional<std::string> unavailable;
};

/// The card's preview state (PlateLabUiState::coolantPreview; non-persisted, never in an undo
/// snapshot). `wanted` is the request the card shows or waits for; `pendingTicket` the worker
/// ticket that will answer it (submitCoolantPreview mints tickets, never reused); `shown` the
/// preview of exactly `wanted`, never of another request. A document replace resets it, so a
/// completion from before the replace matches no ticket and is dropped.
struct CoolantPreviewState {
  std::optional<CoolantPreviewRequest> wanted;
  std::optional<std::uint64_t> pendingTicket;
  std::optional<CoolantPreview> shown;
  bool workerBusy{false};  ///< the shell's per-frame SolverThread::busy() (a run holds the worker)
};

/// The current request of st.plate.loop: nullopt without a chiller loop (no loop block or no
/// sink), for a fromCycle sink without a solved cycle, or when the pressure or the anchor is not
/// a finite positive number (the section issues already say why).
std::optional<CoolantPreviewRequest> coolantPreviewRequest(const cryo::app::AppState& st);

struct LoopCoolantPreviewRow {
  std::string label;
  std::string value;
};

/// The preview block under the Fluid section. `show` IFF a request exists. While the result for
/// the current request has not arrived, `pendingNote` is set and no numbers are shown (never
/// stale ones). `advisory` is the freeze verdict: critical at or below the freezing point (Run
/// refuses it with COOLANT_BELOW_FREEZE), a warning inside the kCoolantFreezeMarginK band.
struct LoopCoolantPreviewView {
  bool show{false};
  std::string title;                       ///< "Properties at the chiller setpoint"
  std::string anchorLine;                  ///< "−15.0 °C, 2.00 bar"
  std::optional<std::string> anchorNote;   ///< the fromCycle "not the run anchor" note
  std::optional<std::string> pendingNote;
  std::vector<LoopCoolantPreviewRow> rows;
  std::optional<std::string> advisory;
  bool advisoryCritical{false};
  std::vector<std::string> messages;       ///< "<CODE>: <message>" per builder row, or unavailable
};

/// Pure presentation: `current` is coolantPreviewRequest(st) at draw time, so an edit made this
/// frame shows the pending note until its own preview arrives.
LoopCoolantPreviewView presentLoopCoolantPreview(const std::optional<CoolantPreviewRequest>& current,
                                                 const CoolantPreviewState& state);

// ============================================================================================
// E18 2F.6 — the chiller loop's results: secondary rows, the pressure-drop bar, the pump-curve
// plot and the Evaporator Apply status (spec 2F, "User interface"; D-E15-13). Inputs stay SI;
// every unit conversion happens here, at the presentation boundary.
// ============================================================================================

/// A loop pressure drop with its unit, the plate results' rule (E18 2D.7, [F] ruling 40): Pa
/// below 1 kPa ("63.5 Pa"), else kPa at one decimal ("67.5 kPa"). The threshold sits at
/// 999.95 Pa so a value that rounds to 1000.0 Pa is written "1 kPa".
std::string fmtLoopDeltaP(double pascals);

/// One segment of the stacked pressure-drop bar, in bar order: supply line, plates (the
/// manifold's dPCommon), return line. `share` is pascals / (sum of the three); the shares sum
/// to 1 up to round-off.
struct LoopDpSegment {
  std::string label;   ///< "supply line" / "plates" / "return line"
  double pascals{0};
  double share{0};
  std::string value;   ///< fmtLoopDeltaP(pascals) + " (" + percent + ")"
};

/// The stacked ΔP bar under the secondary rows. Present IFF the three parts are finite, none is
/// negative and their sum is positive.
struct LoopDpBarView {
  std::string title;    ///< "Pump ΔP " + fmtLoopDeltaP(sum)
  std::string tooltip;  ///< what the bar shows (and that the pump supplies the sum)
  std::vector<LoopDpSegment> segments;
};

/// The curve pump's plot: ΔP_pump(ṁ) = a0 + a1·ṁ + a2·ṁ² sampled on [0, xMax] (the stored
/// mass-flow form, SI), the operating point the run reported and the system ΔP there. The
/// renderer maps the samples into its rectangle with xMax / yMax and prints the labels; it
/// computes nothing.
struct LoopPumpCurvePlot {
  std::vector<double> mdotKgS;  ///< sample abscissae, ascending, first 0, last xMax
  std::vector<double> dpPa;     ///< the curve at each sample (clipped at 0 past runout)
  double xMax{0};               ///< kg/s
  double yMax{0};               ///< Pa (a0 or the largest plotted value, with headroom)
  double operatingMdot{0};      ///< kg/s: the run's ṁ
  double operatingDp{0};        ///< Pa: pumpCurveDP at that ṁ
  double systemDp{0};           ///< Pa: the system's pumpDP at that ṁ
  std::string title;            ///< "Pump curve"
  std::string xLabel;           ///< "ṁ (g/s)"
  std::string yLabel;           ///< "ΔP" (no unit: yMaxLabel carries it, Pa or kPa)
  std::string xMaxLabel;        ///< the value at the right edge, in g/s
  std::string yMaxLabel;        ///< the value at the top edge, as fmtLoopDeltaP
  std::string operatingLabel;   ///< "operating point: <g/s> · <ΔP>"
  std::string caption;          ///< what the curve, dot and cross are
};

/// The secondary block under the loop rows. Present IFF result.secondary is.
struct LoopSecondaryResultsView {
  std::string title;                          ///< "Chiller loop"
  /// The D-E15-13 rows: supply / return / chiller-outlet T, coolant ṁ, chiller duty, pump ΔP,
  /// pump power, line heat gain, Reynolds (Warning tone when a line is laminar), inventory, freeze
  /// margin, closure; then the sink's own rows (evaporator UA: ṁ·cp, effectiveness, residual;
  /// fromCycle: Te, Qevap, COP, cycle solves) and the pump heat when present.
  std::vector<PlateResultRow> rows;
  std::optional<LoopDpBarView> dpBar;
  /// Present only with pumpCurveDP: operating point, curve minus system, bisection probes.
  std::vector<PlateResultRow> curveRows;
  /// Present with pumpCurveDP when `pump` is a curve pump with a0 and the result is current.
  std::optional<LoopPumpCurvePlot> curvePlot;
  /// Set with pumpCurveDP when no plot is drawn: why (stale result, or no curve coefficients).
  std::optional<std::string> curvePlotNote;
};

/// Number of samples on the plotted pump curve.
inline constexpr int kLoopPumpCurveSamples = 49;

/// Pure presentation of result.secondary. `pump` is the authored pump (st.plate.loop->pump): the
/// result does not carry the curve coefficients. `resultCurrent` is plateLoopResultCurrent(): a
/// stale result plots no curve, because the authored curve may no longer be the one that ran.
std::optional<LoopSecondaryResultsView> presentLoopSecondaryResults(
    const cryo::PlateLoopResult& result, const std::optional<cryo::PumpSpec>& pump,
    bool resultCurrent);

/// The Evaporator Apply status line under the button: success in its own words (the DX text
/// names the cold-plate node), a refusal through presentPlateApplyStatus (spec 2F, "Failure
/// handling and web"). nullopt until the button was pressed.
std::optional<PlateApplyStatusPresentation> presentEvaporatorApplyStatus(
    const std::optional<cryo::app::AppState::ApplyResult>& status);

}  // namespace cryostudio::ui
