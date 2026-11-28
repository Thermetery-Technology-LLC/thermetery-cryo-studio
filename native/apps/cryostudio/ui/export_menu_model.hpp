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
//   - 1C.6 appended its PNG members to ExportMenuItem (after TransientMarch). Their rules sit in
//     exportImageEntries, beside exportMenuEntries, because they read window facts AppState does
//     not hold (the capture capability, the framebuffer, the viewport the shell drew); the shell
//     draws both lists in one submenu, the image group last.
//   - exportStampFor decides inputs_current of a menu export. Since E18 2E.2b the cycle items and
//     the plain plate items read the fingerprint rule (D-E17-8, spec 2E "Validity"):
//     fingerprintInputsCurrent(inputHash, currentCycleFingerprint(app) or
//     currentPlateFingerprint(app)), so an undo back to the run's inputs reads true again and a
//     result published with no ledger entry (inputHash nullopt) reads false. exportImageStampFor
//     calls it for the live results and decides the retained-result branch itself.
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

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "export_stamp.hpp"

namespace cryostudio::ui {

/// The File > Export items in menu order (the spec's). The two PNG items (1C.6) come last.
enum class ExportMenuItem {
  CycleStatePoints,
  CycleSummary,
  PlateSummary,
  PlateChannelMarch,
  PlateSources,
  TemperatureField,
  TransientMarch,
  WindowImage,
  PlateViewportImage,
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
/// (YYYY-MM-DD) and ".csv"; ".vtk" for TemperatureField (temperature-field-YYYY-MM-DD.vtk);
/// window-image-YYYY-MM-DD.png and plate-viewport-image-YYYY-MM-DD.png for the PNG items. ASCII.
std::string exportDefaultFileName(ExportMenuItem item, const std::string& localDate);

/// The stamp of a cycle or plate item: buildIdentityStamp() plus the sources in the header
/// comment. `inputHash` is publishedFingerprint of the exported owner, nullopt when the ledger
/// has no entry (then kStampUnavailable, and a cycle or plain plate item stamps inputs_current
/// false). The current-state fingerprint is computed here, at export time. For the transient
/// item (whose stamp stays in its
/// handler), or when the result the item exports is absent, only the identity, the hash and
/// exportedUtc are set. The PNG items take their stamp from exportImageStampFor.
ExportStamp exportStampFor(const cryo::app::AppState& app, ExportMenuItem item,
                           const std::optional<std::string>& inputHash,
                           const std::string& exportedUtc);

// ---- the PNG items (E17 1C.6, spec 1C "Image export", docs/export-formats.md "Images: PNG") ----

/// What the shell knows about the window that AppState does not. Plain values, gathered each
/// frame the submenu is open.
struct ExportImageFacts {
  bool swapchainTransferSrc{false};  ///< GpuWindow::swapchainTransferSrc()
  bool captureSupported{false};      ///< GpuWindow::canCapture(): usage and a format cropToRgb reads
  bool framebufferVisible{false};    ///< not minimized: the framebuffer has pixels
  bool plateViewportShown{false};    ///< the Plate viewport child was drawn in the last frame
  /// The result that viewport draws: retainedPlateViewportResult(plate.result,
  /// plate.lastCompletedResult), the same call the shell passes to drawPlateViewport.
  std::shared_ptr<const cryo::PlateSimResult> plateViewportResult;
};

/// The two PNG entries, "Window image (PNG)" then "Plate viewport image (PNG)", the first with a
/// separator before it (they follow the transient item). Both need a capture the window supports
/// and a visible framebuffer. The window image needs no result: without one its footer says
/// "result: none". The viewport image needs the viewport on screen and an ok result in it; a
/// retained lastCompletedResult counts (stamped not current).
std::vector<ExportMenuEntry> exportImageEntries(const cryo::app::AppState& app,
                                                const ExportImageFacts& facts);

/// Which result an image shows, named in its footer as "result: <cycle|plate|none>".
enum class ExportImageResult { None, Cycle, Plate };

struct ExportImageSource {
  ExportImageResult kind{ExportImageResult::None};
  std::shared_ptr<const cryo::SystemResult> cycle;     ///< set when kind is Cycle
  std::shared_ptr<const cryo::PlateSimResult> plate;   ///< set when kind is Plate
};

/// The result a PNG item stamps (draft "Which result stamps the image"). Plate viewport image: the
/// viewport's ok result. Window image: the active view's result, the ok cycle result in Builder and
/// Results, the viewport rule in Plate Lab, and none in Workshop or when there is no ok result.
ExportImageSource exportImageSource(const cryo::app::AppState& app, ExportMenuItem item,
                                    const ExportImageFacts& facts);

/// The stamp of an image. Cycle: exportStampFor's cycle stamp. Plate: when the image shows
/// plate.result, exportStampFor's plate stamp (a loop station included); a retained
/// lastCompletedResult is stamped from that result (engineStamp, meshDescriptor) with
/// inputsCurrent false (spec 1C "Edge cases"). None: identity and exportedUtc only.
/// `inputHash` is publishedFingerprint of the shown result, nullopt when the ledger has none.
ExportStamp exportImageStampFor(const cryo::app::AppState& app, const ExportImageSource& source,
                                const std::optional<std::string>& inputHash,
                                const std::string& exportedUtc);

/// The one-line footer the capture frame draws at the bottom of the captured area:
/// "<releaseLine> | result: <cycle|plate> | <input_hash> | <mesh> | <exported_utc>", then
/// " | inputs_current: false" for a stale result (D-E17-8); "<releaseLine> | result: none |
/// <exported_utc>" without a result (no hash, no mesh). Every value comes from the stamp, so no
/// clock reaches the file except exportedUtc.
std::string exportImageFooter(const std::string& releaseLine, const ExportStamp& stamp,
                              ExportImageResult kind);

}  // namespace cryostudio::ui
