// ============================================================================================
// legacy_plate_cli.hpp — retained field/3D/async native Plate CLI family.
// ============================================================================================
#pragma once

namespace cryostudio {

struct Options;

int runFieldDumpCommand(const Options& opts);
int runSurface3dDumpCommand(const Options& opts);
int runLegacyPlateAsyncCommand(const Options& opts);

}  // namespace cryostudio
