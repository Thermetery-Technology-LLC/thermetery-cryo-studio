// ============================================================================================
// headless_runner.cpp — exhaustive native headless-command execution.
// ============================================================================================
#include "headless_runner.hpp"

#include <cstdio>
#include <cryo/conduction.hpp>

#include "builder_layout_cli.hpp"
#include "coolant_table_cli.hpp"
#include "credits.hpp"
#include "cycle_cli.hpp"
#include "headless_dispatch.hpp"
#include "legacy_plate_cli.hpp"
#include "plate_e2e_cli.hpp"
#include "save_roundtrip_cli.hpp"
#include "slhx_check_cli.hpp"
#include "sweep_cli.hpp"
#include "transient_cli.hpp"
#include "workshop_command.hpp"
#include "workshop_renderer.hpp"
#include "plate_preview_benchmark.hpp"

namespace cryostudio {

std::optional<int> runHeadlessCommand(const Options& opts) {
  const std::optional<HeadlessCommand> command = selectHeadlessCommand(opts);
  if (!command.has_value()) return std::nullopt;

  switch (*command) {
    case HeadlessCommand::ListPlateDevices: {
      const auto devices = cryo::conduction::listConductionDevices();
      if (devices.empty()) std::puts("No compatible Vulkan compute GPU found.");
      for (const auto& device : devices)
        std::printf("%s\t%s\n", device.id.c_str(), device.name.c_str());
      return 0;
    }
    case HeadlessCommand::WorkshopSmoke:
      return smokeWorkshopRenderer();
    case HeadlessCommand::SurfaceSmoke:
      return smokeSurfaceRenderer();
    case HeadlessCommand::PreviewBenchmark:
      return benchmarkPlatePreview();
    case HeadlessCommand::FieldDump:
      return runFieldDumpCommand(opts);
    case HeadlessCommand::Surface3dDump:
      return runSurface3dDumpCommand(opts);
    case HeadlessCommand::LegacyPlateAsync:
      return runLegacyPlateAsyncCommand(opts);
    case HeadlessCommand::SaveRoundTrip:
      return runSaveRoundTrip(opts.saveRtIn, opts.saveRtOut);
    case HeadlessCommand::PlateE2e:
      return runPlateE2eCommand(opts);
    case HeadlessCommand::Transient:
      return runTransientCommand(opts);
    case HeadlessCommand::Sweep:
      return runSweepCommand(opts);
    case HeadlessCommand::TransientGoldens:
      return runTransientGoldensCommand(opts);
    case HeadlessCommand::SlhxValidation:
      return runSlhxValidationCommand(opts);
    case HeadlessCommand::CoolantTable:
      return runCoolantTableCommand(opts);
    case HeadlessCommand::BuilderLayout:
      return runBuilderLayoutCommand(opts);
    case HeadlessCommand::Workshop:
      return runWorkshopCommand(opts);
    case HeadlessCommand::Cycle:
      return runCycleCommand(opts);
    case HeadlessCommand::Credits:
      return runCreditsCli();
  }

  std::fprintf(stderr, "internal error: selected headless command has no runner\n");
  return 2;
}

}  // namespace cryostudio
