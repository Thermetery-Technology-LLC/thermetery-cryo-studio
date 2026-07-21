// ============================================================================================
// headless_dispatch.cpp — pure native-shell command precedence.
// ============================================================================================
#include "headless_dispatch.hpp"

namespace cryostudio {

std::optional<HeadlessCommand> selectHeadlessCommand(const Options& opts) {
  if (opts.wsSmoke) return HeadlessCommand::WorkshopSmoke;
  if (!opts.dumpFieldPath.empty()) return HeadlessCommand::FieldDump;
  if (!opts.dump3dPath.empty()) return HeadlessCommand::Surface3dDump;
  if (opts.solveAsync) return HeadlessCommand::LegacyPlateAsync;
  if (!opts.saveRtIn.empty()) return HeadlessCommand::SaveRoundTrip;
  if (opts.runPlateHeadless || opts.plateUseSample || !opts.dumpPlateJson.empty() ||
      opts.checkInputVsLower || opts.plateAsync || !opts.checkPlateMesh.empty() ||
      opts.plateCoupled) {
    return HeadlessCommand::PlateE2e;
  }
  if (!opts.dumpGraphLayout.empty()) return HeadlessCommand::BuilderLayout;
  if (opts.ws.anyHeadless()) return HeadlessCommand::Workshop;
  if (opts.runCycle) return HeadlessCommand::Cycle;
  if (opts.printCredits) return HeadlessCommand::Credits;
  return std::nullopt;
}

}  // namespace cryostudio
