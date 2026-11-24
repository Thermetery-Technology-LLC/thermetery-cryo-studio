// export_menu_model.cpp — see export_menu_model.hpp (E17 1C.5; the fingerprint rule E18 2E.2b).
#include "export_menu_model.hpp"

#include <algorithm>
#include <memory>

#include "cryo/plate_loop.hpp"
#include "cryo/types.hpp"
#include "export_tables.hpp"
#include "run_fingerprint.hpp"

namespace cryostudio::ui {
namespace {

// Tooltips: the reason an item is greyed out, and what to do.
constexpr const char* kTipNoCycle = "No cycle result yet. Run the cycle first.";
constexpr const char* kTipCycleFailed =
    "The last cycle run failed, so there is no result to export. Fix the reported problem and "
    "run the cycle again.";
constexpr const char* kTipNoPlate = "No plate result yet. Run the plate simulation first.";
constexpr const char* kTipPlateFailed =
    "The last plate run failed, so there is no result to export. Fix the reported problem and "
    "run the plate simulation again.";
constexpr const char* kTipLoopFailed =
    "The last plate loop run failed, so there is no result to export. Fix the reported problem "
    "and run the loop again.";
constexpr const char* kTipNoStation =
    "The selected loop station is not in the loop result. Select another station or run the "
    "loop again.";
constexpr const char* kTipNoTransient = "No transient march yet. Run a transient march first.";
constexpr const char* kTipTransientFailed =
    "The last transient march failed, so there is no result to export. Fix the reported "
    "problem and run the march again.";
constexpr const char* kTipTransientEmpty =
    "The transient march has no samples to export. Run the march again.";
// PNG items (E17 1C.6).
constexpr const char* kTipNoTransferSrc =
    "This display driver does not let the app copy the window image (no TRANSFER_SRC on the "
    "swapchain), so PNG export is unavailable. CSV and VTK export still work.";
constexpr const char* kTipCaptureFormat =
    "The window's pixel format cannot be exported as PNG. CSV and VTK export still work.";
constexpr const char* kTipNoFramebuffer =
    "The window is minimized or has no pixels. Restore the window first.";
constexpr const char* kTipNoViewport = "Open Plate Lab so the plate viewport is on screen.";
constexpr const char* kTipNoViewportResult =
    "The plate viewport shows no result yet. Run the plate simulation first.";

/// Why the plate-side items (the three plate CSVs and the VTK) are or are not available, and the
/// facts the stamp needs.
struct PlateExport {
  const char* reason{nullptr};  ///< nullptr when exportable.
  bool loopStation{false};      ///< plate.result is a station of plate.loopResult.
  std::optional<std::string> station;
};

/// plate.result is a loop station when plate.loopResult is set and the two pointers share an
/// owner (neither is owner_before the other). "loopResult is set" alone is not the test:
/// setPlateMesh and the import paths reset plate.result without resetting loopResult.
bool sharesOwner(const std::shared_ptr<const cryo::PlateSimResult>& a,
                 const std::shared_ptr<const cryo::PlateLoopResult>& b) {
  return !a.owner_before(b) && !b.owner_before(a);
}

/// "<branch id>/<station id>" of the station at the branch-major flat index; nullopt when there
/// is none. The same walk as plate_e2e_cli.cpp.
std::optional<std::string> stationName(const cryo::PlateLoopResult& loop, int flatIndex) {
  int flat = 0;
  for (const cryo::PlateLoopBranchResult& branch : loop.branches) {
    for (const cryo::PlateLoopStationResult& station : branch.stations) {
      if (flat++ == flatIndex) return branch.id + "/" + station.id;
    }
  }
  return std::nullopt;
}

PlateExport plateExport(const cryo::app::AppState& app) {
  PlateExport out;
  if (!app.plate.result) {
    // A failed loop run publishes an error-shaped loopResult and leaves plate.result empty.
    out.reason = app.plate.loopResult && !app.plate.loopResult->ok ? kTipLoopFailed : kTipNoPlate;
    return out;
  }
  // The loop-station test comes first (E17 ruling 39): a station whose own plate result has
  // ok=false is a failed LOOP run for the user, so it gets the loop wording, not the plate one.
  if (app.plate.loopResult && sharesOwner(app.plate.result, app.plate.loopResult)) {
    out.loopStation = true;
    out.station = stationName(*app.plate.loopResult, app.plate.loopStationSelected);
    if (!app.plate.loopResult->ok || !app.plate.result->ok) {
      out.reason = kTipLoopFailed;
    } else if (!out.station) {
      out.reason = kTipNoStation;
    }
    return out;
  }
  if (!app.plate.result->ok) out.reason = kTipPlateFailed;
  return out;
}

const char* cycleReason(const cryo::app::AppState& app) {
  if (!app.cycleResult) return kTipNoCycle;
  if (!app.cycleResult->ok) return kTipCycleFailed;
  return nullptr;
}

const char* transientReason(const ExportTransientFacts& t) {
  if (!t.haveResult) return kTipNoTransient;
  if (!t.resultOk) return kTipTransientFailed;
  if (!t.hasSamples) return kTipTransientEmpty;
  return nullptr;
}

ExportMenuEntry entry(ExportMenuItem item, const char* label, const char* reason,
                      bool separatorBefore) {
  ExportMenuEntry e;
  e.item = item;
  e.label = label;
  e.enabled = reason == nullptr;
  if (reason != nullptr) e.tooltip = reason;
  e.separatorBefore = separatorBefore;
  return e;
}

}  // namespace

std::vector<ExportMenuEntry> exportMenuEntries(const cryo::app::AppState& app,
                                               const ExportTransientFacts& transient) {
  const char* cycle = cycleReason(app);
  const char* plate = plateExport(app).reason;
  std::vector<ExportMenuEntry> entries;
  entries.push_back(entry(ExportMenuItem::CycleStatePoints, "Cycle state points (CSV)", cycle, false));
  entries.push_back(entry(ExportMenuItem::CycleSummary, "Cycle summary (CSV)", cycle, false));
  entries.push_back(entry(ExportMenuItem::PlateSummary, "Plate summary (CSV)", plate, true));
  entries.push_back(entry(ExportMenuItem::PlateChannelMarch, "Coolant channel march (CSV)", plate, false));
  entries.push_back(entry(ExportMenuItem::PlateSources, "Per-source results (CSV)", plate, false));
  entries.push_back(entry(ExportMenuItem::TemperatureField, "Temperature field for ParaView (VTK)",
                          plate, false));
  entries.push_back(entry(ExportMenuItem::TransientMarch, "Transient march (CSV)",
                          transientReason(transient), true));
  return entries;
}

std::string exportDefaultFileName(ExportMenuItem item, const std::string& localDate) {
  const char* tableId = nullptr;
  switch (item) {
    case ExportMenuItem::CycleStatePoints: tableId = kTableCycleStatePoints; break;
    case ExportMenuItem::CycleSummary: tableId = kTableCycleSummary; break;
    case ExportMenuItem::PlateSummary: tableId = kTablePlateSummary; break;
    case ExportMenuItem::PlateChannelMarch: tableId = kTablePlateChannelMarch; break;
    case ExportMenuItem::PlateSources: tableId = kTablePlateSources; break;
    case ExportMenuItem::TemperatureField: tableId = "temperature_field"; break;
    case ExportMenuItem::TransientMarch: tableId = kTableTransientMarch; break;
    case ExportMenuItem::WindowImage: tableId = "window_image"; break;
    case ExportMenuItem::PlateViewportImage: tableId = "plate_viewport_image"; break;
  }
  std::string name = tableId != nullptr ? tableId : "export";
  std::replace(name.begin(), name.end(), '_', '-');
  name += "-" + localDate;
  if (item == ExportMenuItem::TemperatureField) name += ".vtk";
  else if (item == ExportMenuItem::WindowImage || item == ExportMenuItem::PlateViewportImage)
    name += ".png";
  else name += ".csv";
  return name;
}

ExportStamp exportStampFor(const cryo::app::AppState& app, ExportMenuItem item,
                           const std::optional<std::string>& inputHash,
                           const std::string& exportedUtc) {
  ExportStamp stamp = buildIdentityStamp();
  stamp.exportedUtc = exportedUtc;
  if (inputHash) stamp.inputHash = *inputHash;
  switch (item) {
    case ExportMenuItem::CycleStatePoints:
    case ExportMenuItem::CycleSummary:
      if (app.cycleResult) {
        stamp.engineVersion = engineStamp(*app.cycleResult);
        // The fingerprint rule (D-E17-8, spec 2E "Validity"): the run's admission fingerprint
        // equals what a cycle Run would be admitted with now. A result that is not ok is never
        // current, as before.
        stamp.inputsCurrent =
            app.cycleResult->ok && fingerprintInputsCurrent(inputHash, currentCycleFingerprint(app));
        stamp.mesh = kStampMeshNone;
      }
      break;
    case ExportMenuItem::PlateSummary:
    case ExportMenuItem::PlateChannelMarch:
    case ExportMenuItem::PlateSources:
    case ExportMenuItem::TemperatureField: {
      if (!app.plate.result) break;
      const PlateExport source = plateExport(app);
      stamp.mesh = meshDescriptor(*app.plate.result);
      if (source.loopStation) {
        stamp.engineVersion = engineStamp(*app.plate.loopResult, *app.plate.result);
        stamp.inputsCurrent = app.plate.result->ok && app.plateLoopResultCurrent();
        stamp.station = source.station;
      } else {
        // The fingerprint rule, as for the cycle items. A loop station above keeps the loop's
        // revision rule: there is no loop current-state hash.
        stamp.engineVersion = engineStamp(*app.plate.result);
        stamp.inputsCurrent = app.plate.result->ok &&
                              fingerprintInputsCurrent(inputHash, currentPlateFingerprint(app));
      }
      break;
    }
    case ExportMenuItem::TransientMarch:
    case ExportMenuItem::WindowImage:
    case ExportMenuItem::PlateViewportImage:
      break;
  }
  return stamp;
}

std::vector<ExportMenuEntry> exportImageEntries(const cryo::app::AppState& app,
                                                const ExportImageFacts& facts) {
  (void)app;
  const char* capture = nullptr;
  if (!facts.swapchainTransferSrc) capture = kTipNoTransferSrc;
  else if (!facts.captureSupported) capture = kTipCaptureFormat;
  else if (!facts.framebufferVisible) capture = kTipNoFramebuffer;

  const char* viewport = capture;
  if (viewport == nullptr) {
    if (!facts.plateViewportShown) viewport = kTipNoViewport;
    else if (!facts.plateViewportResult) viewport = kTipNoViewportResult;
    else if (!facts.plateViewportResult->ok) viewport = kTipPlateFailed;
  }
  std::vector<ExportMenuEntry> entries;
  entries.push_back(entry(ExportMenuItem::WindowImage, "Window image (PNG)", capture, true));
  entries.push_back(
      entry(ExportMenuItem::PlateViewportImage, "Plate viewport image (PNG)", viewport, false));
  return entries;
}

ExportImageSource exportImageSource(const cryo::app::AppState& app, ExportMenuItem item,
                                    const ExportImageFacts& facts) {
  ExportImageSource source;
  const auto viewportPlate = [&]() {
    if (facts.plateViewportResult && facts.plateViewportResult->ok) {
      source.kind = ExportImageResult::Plate;
      source.plate = facts.plateViewportResult;
    }
  };
  if (item == ExportMenuItem::PlateViewportImage) {
    viewportPlate();
  } else if (item == ExportMenuItem::WindowImage) {
    switch (app.view) {
      case cryo::app::AppView::Builder:
      case cryo::app::AppView::Results:
        if (app.cycleResult && app.cycleResult->ok) {
          source.kind = ExportImageResult::Cycle;
          source.cycle = app.cycleResult;
        }
        break;
      case cryo::app::AppView::Platelab:
        viewportPlate();
        break;
      case cryo::app::AppView::Workshop:
        break;
    }
  }
  return source;
}

ExportStamp exportImageStampFor(const cryo::app::AppState& app, const ExportImageSource& source,
                                const std::optional<std::string>& inputHash,
                                const std::string& exportedUtc) {
  switch (source.kind) {
    case ExportImageResult::Cycle:
      if (source.cycle && source.cycle == app.cycleResult)
        return exportStampFor(app, ExportMenuItem::CycleSummary, inputHash, exportedUtc);
      break;
    case ExportImageResult::Plate:
      if (!source.plate) break;
      if (source.plate == app.plate.result)
        return exportStampFor(app, ExportMenuItem::PlateSummary, inputHash, exportedUtc);
      {
        // A retained lastCompletedResult: stamped from that result, and current by the same rule
        // as plate.result (E18 2E.2b): its admission fingerprint equals the current-state one,
        // as after an undo back to the inputs it was run with.
        ExportStamp stamp = buildIdentityStamp();
        stamp.exportedUtc = exportedUtc;
        if (inputHash) stamp.inputHash = *inputHash;
        stamp.engineVersion = engineStamp(*source.plate);
        stamp.mesh = meshDescriptor(*source.plate);
        stamp.inputsCurrent = fingerprintInputsCurrent(inputHash, currentPlateFingerprint(app));
        return stamp;
      }
    case ExportImageResult::None:
      break;
  }
  ExportStamp stamp = buildIdentityStamp();
  stamp.exportedUtc = exportedUtc;
  return stamp;
}

std::string exportImageFooter(const std::string& releaseLine, const ExportStamp& stamp,
                              ExportImageResult kind) {
  std::string footer = releaseLine;
  switch (kind) {
    case ExportImageResult::None:
      footer += " | result: none | " + stamp.exportedUtc;
      return footer;
    case ExportImageResult::Cycle: footer += " | result: cycle"; break;
    case ExportImageResult::Plate: footer += " | result: plate"; break;
  }
  footer += " | " + stamp.inputHash + " | " + stamp.mesh + " | " + stamp.exportedUtc;
  if (!stamp.inputsCurrent) footer += " | inputs_current: false";
  return footer;
}

}  // namespace cryostudio::ui
