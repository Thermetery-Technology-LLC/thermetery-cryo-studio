// ============================================================================================
// headless_dispatch.cpp — pure native-shell command precedence.
// ============================================================================================
#include "headless_dispatch.hpp"

namespace cryostudio {

std::optional<HeadlessCommand> selectHeadlessCommand(const Options& opts) {
  if (opts.listPlateDevices) return HeadlessCommand::ListPlateDevices;
  if (opts.wsSmoke) return HeadlessCommand::WorkshopSmoke;
  if (opts.surfaceSmoke) return HeadlessCommand::SurfaceSmoke;
  if (opts.previewBenchmark) return HeadlessCommand::PreviewBenchmark;
  if (!opts.dumpFieldPath.empty()) return HeadlessCommand::FieldDump;
  if (!opts.dump3dPath.empty()) return HeadlessCommand::Surface3dDump;
  if (opts.solveAsync) return HeadlessCommand::LegacyPlateAsync;
  if (!opts.saveRtIn.empty()) return HeadlessCommand::SaveRoundTrip;
  // E9/α: the plate-e9-* golden family gate — selected before Transient (its flags are disjoint
  // from --run-transient; first-match keeps the precedence explicit).
  if (opts.checkTransientGoldens) return HeadlessCommand::TransientGoldens;
  // E10β: the fail-closed SLHX validation gate — a dedicated flag with no operands, disjoint
  // from every other family (same posture as TransientGoldens).
  if (opts.checkSlhxValidation) return HeadlessCommand::SlhxValidation;
  // E15/M0: the coolant property-source gate — two operands, disjoint from every other family
  // (same posture as SlhxValidation; selected before Transient / PlateE2e).
  if (!opts.checkCoolantTableIn.empty()) return HeadlessCommand::CoolantTable;
  // E9/α: the transient command owns --run-transient / --dump-transient-json. Selected BEFORE
  // PlateE2e so its distinct flags never fall through to the steady plate runner.
  if (opts.runTransient || !opts.dumpTransientJson.empty()) return HeadlessCommand::Transient;
  // E18 2E.7: the headless sweep shares --open (and the plate-source modifiers) with PlateE2e,
  // so it is selected BEFORE PlateE2e and Cycle. parseArgs refuses a sweep line that also asks
  // for another run; this order is the contract for an Options value built directly.
  if (opts.sweep.has_value() || !opts.sweepNode.empty() || !opts.dumpSweepCsv.empty()) {
    return HeadlessCommand::Sweep;
  }
  // E13/P2: the loop flags join the PlateE2e family — the loop path lives inside plate_e2e_cli
  // (it reuses the same open/mesh/import prologue) and branches BEFORE the plain plate run.
  if (opts.runPlateHeadless || opts.plateUseSample || !opts.dumpPlateJson.empty() ||
      opts.checkInputVsLower || opts.plateAsync || !opts.checkPlateMesh.empty() ||
      opts.plateCoupled || opts.runPlateLoop || !opts.dumpPlateLoopJson.empty() || !opts.savePlateProject.empty()) {
    return HeadlessCommand::PlateE2e;
  }
  if (!opts.dumpGraphLayout.empty()) return HeadlessCommand::BuilderLayout;
  if (opts.ws.anyHeadless()) return HeadlessCommand::Workshop;
  if (opts.runCycle) return HeadlessCommand::Cycle;
  if (opts.printCredits) return HeadlessCommand::Credits;
  return std::nullopt;
}

}  // namespace cryostudio
