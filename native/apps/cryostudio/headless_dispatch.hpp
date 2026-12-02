// ============================================================================================
// headless_dispatch.hpp — pure first-match command selection for the native shell.
//
// Selection is deliberately separate from execution. This keeps the CLI precedence contract
// directly testable without linking GLFW, Vulkan, ImGui, CoolProp, or solver code.
// ============================================================================================
#pragma once

#include <optional>

#include "cli_options.hpp"

namespace cryostudio {

enum class HeadlessCommand {
  ListPlateDevices,
  WorkshopSmoke,
  SurfaceSmoke,
  PreviewBenchmark,
  FieldDump,
  Surface3dDump,
  LegacyPlateAsync,
  SaveRoundTrip,
  PlateE2e,
  Transient,
  Sweep,  ///< E18 2E.7: --sweep / --sweep-node / --dump-sweep-csv (headless one-input sweep)
  TransientGoldens,
  SlhxValidation,
  CoolantTable,  ///< E15/M0: --check-coolant-table <fluid.json> <out.json>
  BuilderLayout,
  Workshop,
  Cycle,
  Credits,
};

/// Return the command selected by main.cpp's historical first-match precedence. `nullopt`
/// means continue into the windowed shell; modifiers such as --frames and --check-layout do
/// not select a command on their own.
std::optional<HeadlessCommand> selectHeadlessCommand(const Options& opts);

}  // namespace cryostudio
