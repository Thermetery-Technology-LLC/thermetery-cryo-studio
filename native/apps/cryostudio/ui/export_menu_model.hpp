// ============================================================================================
// export_menu_model.hpp — the File > Export submenu's view-model (E17 1C.5, spec 1C "UI and
// failures"). Pure: a const AppState and a few transient facts in, the item list, the enable
// rules, the tooltips, the default file names and the cycle and plate stamps out. ImGui-free and
// window-free (a test calls it without a window), no clock (the date and the UTC time are
// arguments), no environment, no locale. It never changes the AppState: an export is not an edit.
//
// The shell (window_app.cpp) draws the entries, runs a handler per click and writes the bytes the
// export_tables builders, temperatureFieldVtk or the transient handler produce. Nothing here
// formats a number or builds file content.
//
// Contract for later steps (labels are quoted by docs/user and 1D.3's guides, so a label changes
// only with a docs update):
//   - 1C.6 appends its PNG members to ExportMenuItem (after TransientMarch) and their rules to
//     exportMenuEntries; no placeholder exists today.
//   - exportStampFor is the one place that decides inputs_current of a menu export. Since E18
//     2E.2b the cycle items and the plain plate items read the fingerprint rule (D-E17-8, spec
//     2E "Validity"): fingerprintInputsCurrent(inputHash, currentCycleFingerprint(app) or
//     currentPlateFingerprint(app)), so an undo back to the run's inputs reads true again and a
//     result published with no ledger entry (inputHash nullopt) reads false.
//
// Stamp sources (the 1C.3 sources, with 2E.2b's inputs_current; plate_e2e_cli.cpp and
// cycle_cli.cpp are the twins and still apply the revision rule, having no run ledger):
//   cycle items : engineVersion engineStamp(*cycleResult), inputsCurrent cycleResult ok and
//                 fingerprintInputsCurrent(inputHash, currentCycleFingerprint(app)), mesh
//                 kStampMeshNone, no station.
//   plate items, plain result : engineStamp(*plate.result), inputsCurrent plate.result ok and
//                 fingerprintInputsCurrent(inputHash, currentPlateFingerprint(app)), mesh
//                 meshDescriptor(*plate.result), no station.
//   plate items, loop station : engineStamp(*plate.loopResult, *plate.result), inputsCurrent
//                 plateLoopResultCurrent(), mesh meshDescriptor(*plate.result), station
//                 "<branch id>/<station id>" of the station at plate.loopStationSelected.
//   inputHash is the caller's, kStampUnavailable when it has none. The transient item's stamp
//   stays in its handler (the QW-3 stale expression); there is no loop or transient hash.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "export_stamp.hpp"

namespace cryostudio::ui {

/// The File > Export items in menu order (the spec's). 1C.6 appends the two PNG items.
enum class ExportMenuItem {
  CycleStatePoints,
  CycleSummary,
  PlateSummary,
  PlateChannelMarch,
  PlateSources,
  TemperatureField,
  TransientMarch,
};

/// What the shell knows about the transient march that AppState does not hold (ShellState is
/// local to window_app.cpp). Plain values, gathered from ShellState::transientRun.
struct ExportTransientFacts {
  bool haveResult{false};  ///< a TransientResult is retained.
  bool resultOk{false};    ///< that result's ok flag.
  bool hasSamples{false};  ///< the retained time axis is not empty.
};

struct ExportMenuEntry {
  ExportMenuItem item{ExportMenuItem::CycleStatePoints};
  std::string label;
  bool enabled{false};
  std::string tooltip;  ///< the reason, set only when !enabled; says what to do.
  bool separatorBefore{false};
};

/// One entry per item, in menu order. An item is enabled when the result it exports exists and
/// is ok. A stale result stays enabled (D-E17-8): it is exported, stamped inputs_current false.
std::vector<ExportMenuEntry> exportMenuEntries(const cryo::app::AppState& app,
                                               const ExportTransientFacts& transient);

/// The save dialog's default name: the table id with '_' replaced by '-', then "-" + localDate
/// (YYYY-MM-DD) and ".csv"; ".vtk" for TemperatureField (temperature-field-YYYY-MM-DD.vtk). ASCII.
std::string exportDefaultFileName(ExportMenuItem item, const std::string& localDate);

/// The stamp of a cycle or plate item: buildIdentityStamp() plus the sources in the header
/// comment. `inputHash` is publishedFingerprint of the exported owner, nullopt when the ledger
/// has no entry (then kStampUnavailable, and a cycle or plain plate item stamps inputs_current
/// false). The current-state fingerprint is computed here, at export time. For the transient
/// item (whose stamp stays in its
/// handler), or when the result the item exports is absent, only the identity, the hash and
/// exportedUtc are set.
ExportStamp exportStampFor(const cryo::app::AppState& app, ExportMenuItem item,
                           const std::optional<std::string>& inputHash,
                           const std::string& exportedUtc);

}  // namespace cryostudio::ui
