// ============================================================================================
// coolant_fluid_editor_model.hpp - E18 2F.4 (spec 2F, "Custom editor and property preview"):
// the pure custom-fluid editor of the Loop card's Fluid section. It owns the draft, the verdict,
// the ceiling and every string; loop_panel.cpp only draws what it returns. ImGui-free.
//
// The draft is the editor's working copy of a custom (d) fluid. It is kept, never written, until
// T0, rho0, cp0, k0 and mu0 are all set, because parseCoolantFluidSpec drops a partial custom
// object. Every member is present IFF typed (or loaded): a slope stays absent unless typed, and a
// loaded explicit zero stays an explicit zero. The spec it builds is named "custom"
// (coolant_fluid_json.hpp) and carries the label only when one is typed.
//
// The verdict checks the built spec with buildCustomCoolantTable over [anchor, anchor + 10 K]
// (the prep's minimum single-phase span, kSpMinSpanK in solver_thread.cpp) and prints
// customCoolantCeiling. An invalid draft is never committed: commitCustomFluid refuses with the
// verdict's message and writes nothing (E18 [F] ruling 38: a plate.loop.fluid object the parser
// drops raises no secondaryLoopIssues row, and this verdict is what covers it).
//
// No CoolProp call and no solver-thread call: buildCustomCoolantTable and customCoolantCeiling
// are cryo_coolant's CoolProp-free builders. The property preview is step 2F.5.
//
// Link contract: cryo_app, cryo_coolant, and cryo_core's PRIVATE src header
// coolant_fluid_json.hpp (header-only; add "${CMAKE_SOURCE_DIR}/libs/core/src" to the include
// path). LoopCommit and LoopNumberField come from loop_panel_model.hpp as plain structs; this
// model calls no loop_panel_model function.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/plate_loop_config.hpp"
#include "cryo/plate_loop.hpp"
#include "ui/platelab/loop_panel_model.hpp"

namespace cryostudio::ui {

/// The span the verdict checks above the anchor, K: the prep's minimum single-phase table span.
inline constexpr double kCustomFluidCheckSpanK = 10.0;
/// The longest label, in bytes, the parser accepts (coolant_fluid_json.hpp refuses 80 or more).
inline constexpr std::size_t kCustomFluidLabelMaxBytes = 79;

/// The editor's working copy. Every member is in the stored SI unit (K, kg/m³, J/(kg·K), W/(m·K),
/// Pa·s, 1/K and their slopes per K).
struct CustomFluidDraft {
  std::optional<double> T0;
  std::optional<double> rho0;
  std::optional<double> rhoSlope;
  std::optional<double> cp0;
  std::optional<double> cpSlope;
  std::optional<double> k0;
  std::optional<double> kSlope;
  std::optional<double> mu0;
  std::optional<double> muLogSlope;
  std::optional<double> freezeT;
  std::optional<std::string> label;
  bool operator==(const CustomFluidDraft&) const = default;
};

/// The editor's fields, in the order they are drawn.
enum class CustomFluidField : std::uint8_t {
  T0, Rho0, RhoSlope, Cp0, CpSlope, K0, KSlope, Mu0, MuLogSlope, FreezeT
};

/// A draft seeded from the loop's fluid: a custom fluid's members copied verbatim (explicit zeros
/// included); any other fluid, or none, gives the empty draft.
CustomFluidDraft customFluidDraftFrom(const std::optional<cryo::CoolantFluidSpec>& fluid);

/// Set one member in its stored SI unit (nullopt clears it).
void setCustomFluidValue(CustomFluidDraft& draft, CustomFluidField field, std::optional<double> si);
/// Set one member from the value as the editor shows it (°C for T0 and freezeT, mPa·s for mu0,
/// the stored unit otherwise). nullopt clears it.
void setCustomFluidShown(CustomFluidDraft& draft, CustomFluidField field,
                         std::optional<double> shown);
/// The label as typed: empty (or spaces only) clears it, so the fluid shows "Custom: unnamed
/// fluid"; a label the parser would refuse is cut to kCustomFluidLabelMaxBytes bytes (on a UTF-8
/// character boundary).
void setCustomFluidLabel(CustomFluidDraft& draft, const std::string& text);

/// The required members the draft still lacks, by their editor names ("T0", "ρ0", ...).
std::vector<std::string> customFluidMissing(const CustomFluidDraft& draft);
/// The spec the draft stands for: nullopt until T0, rho0, cp0, k0 and mu0 are all set.
std::optional<cryo::CoolantFluidSpec> customFluidSpec(const CustomFluidDraft& draft);

/// The temperature the run anchors the loop's coolant table at: a setpoint sink's supply
/// temperature, an evaporator-UA sink's saturation temperature, otherwise (a fromCycle sink, whose
/// anchor is the solved cycle's Te, or no sink) the authored inlet temperature.
double customFluidAnchorK(const cryo::app::PlateLoopUI& loop);
/// What the anchor is, for the editor's span line.
std::string customFluidAnchorName(const cryo::app::PlateLoopUI& loop);

/// The editor's verdict on a draft at an anchor.
struct CustomFluidVerdict {
  std::optional<cryo::CoolantFluidSpec> spec;  ///< customFluidSpec(draft)
  bool canCommit{false};                       ///< complete, the table builds, survives a reload
  /// Why the draft cannot be committed: the missing members, or the builder's refusal as
  /// "<CODE>: <message>" (COOLANT_TABLE_INVALID). nullopt when it can.
  std::optional<std::string> message;
  std::vector<std::string> notes;  ///< non-refusing builder warnings ("<CODE>: <message>")
  /// customCoolantCeiling(spec), K (+∞ when no ρ/k/cp slope is negative); nullopt while
  /// incomplete.
  std::optional<double> ceilingK;
  std::string ceilingText;  ///< the ceiling line ("" while incomplete)
};
CustomFluidVerdict customFluidVerdict(const CustomFluidDraft& draft, double anchorK,
                                      double pressurePa);

/// One drawn field: which member, and its LoopNumberField (label, unit, shown value, digits).
struct CustomFluidFieldView {
  CustomFluidField field{CustomFluidField::T0};
  std::string id;  ///< stable widget id
  LoopNumberField number;
};

/// Everything the editor draws.
struct CustomFluidEditorView {
  std::string title;       ///< "Custom fluid"
  std::string intro;       ///< the form of the model, one line
  std::string labelLabel;  ///< "Name"
  std::string labelText;   ///< the typed label ("" when absent)
  std::string labelHint;   ///< shown under the name box
  std::vector<CustomFluidFieldView> fields;
  std::string spanText;    ///< e.g. "Checked over [258.15, 268.15] K: the chiller setpoint plus 10 K."
  CustomFluidVerdict verdict;
  std::string commitButton;  ///< "Use this fluid"
  std::string cancelButton;  ///< "Cancel"
};
CustomFluidEditorView presentCustomFluidEditor(const CustomFluidDraft& draft,
                                               const cryo::app::PlateLoopUI& loop);

/// User mutator ("Edit coolant"): write the draft's spec as plate.loop.fluid. No loop block:
/// nothing. A draft whose verdict cannot commit (incomplete, refused by the builder at the loop's
/// anchor, or dropped by a reload) is REFUSED with the verdict's message: nothing written,
/// marked or advanced, and the draft stays open. The same fluid as stored: nothing, and the
/// editor closes. Otherwise one mark, one write, one plateInputRevision bump, and the editor
/// closes (`draft` reset). A missing draft: nothing.
LoopCommit commitCustomFluid(cryo::app::AppState& st, std::optional<CustomFluidDraft>& draft);

/// Open the editor on the loop's current fluid (customFluidDraftFrom). No loop block: nothing.
void openCustomFluidEditor(const cryo::app::AppState& st, std::optional<CustomFluidDraft>& draft);

}  // namespace cryostudio::ui
