// ============================================================================================
// submission_fingerprint.cpp — FNV-1a 64 over the raw mesh bytes + the envelope dump.
// ============================================================================================
#include "submission_fingerprint.hpp"

#include <bit>
#include <vector>

#include <nlohmann/json.hpp>

#include "coolant_fluid_json.hpp"  // cryo_core src: coolantFluidSpecToOjson
#include "fnv1a64.hpp"
#include "json_adapters.hpp"       // cryo_core src: to_json(SystemSpec) (ADL)
#include "plate_cli_json.hpp"

namespace cryostudio {

namespace {

static_assert(std::endian::native == std::endian::little,
              "the fingerprint hashes float32 buffers as little-endian bytes");

void hashFloats(Fnv1a64& h, const std::vector<float>& values) {
  h.update(values.data(), values.size() * sizeof(float));
}

void hashMeshBuffers(Fnv1a64& h, const cryo::PlateSimInput& input) {
  hashFloats(h, input.mesh.positions);
  for (const auto& component : input.sourceBodyComponents) {
    if (component) hashFloats(h, component->positions);
  }
}

// E18 2E.8 (review run-inputs F1): the solve-for designation is a run input (the solve, the
// coupled solve and the loop's station check all read it) that canonicalPlateInputJson does not
// write: that dump is also --dump-plate-json and the --check-input-vs-lower comparison, and a
// design file never carries solveFor, so it stays out of the dump and enters the envelope here.
// Present only when set, so a state without solve-for hashes to its pre-2E.8 bytes.
nlohmann::json solveForJson(const cryo::SolveForSpec& solveFor) {
  return nlohmann::json{{"label", solveFor.label}, {"maxJunctionTemp", solveFor.maxJunctionTemp}};
}

std::string finish(Fnv1a64& h, const nlohmann::json& envelope) {
  // The replace handler keeps a label with invalid UTF-8 from throwing at admission, after AppState
  // has claimed the engine job; for valid UTF-8 the bytes equal the default strict dump().
  h.update(envelope.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
  return "fnv1a64:" + h.hex();
}

}  // namespace

std::string submissionFingerprint(const cryo::PlateSimInput& input,
                                  const std::optional<cryo::SystemSpec>& coupledCycleSpec,
                                  const std::optional<double>& commandedChargeKg,
                                  const std::optional<cryo::CoolantFluidSpec>& coolantFluid) {
  Fnv1a64 h;
  hashMeshBuffers(h, input);
  nlohmann::json envelope;
  envelope["kind"] = "plate";
  envelope["input"] = canonicalPlateInputJson(input, MeshEncoding::Omit);
  if (coolantFluid.has_value()) {
    envelope["coolantFluid"] = nlohmann::json::parse(cryo::coolantFluidSpecToOjson(*coolantFluid).dump(
        -1, ' ', false, nlohmann::ordered_json::error_handler_t::replace));
  }
  if (coupledCycleSpec.has_value()) envelope["coupledCycleSpec"] = nlohmann::json(*coupledCycleSpec);
  if (commandedChargeKg.has_value()) envelope["commandedChargeKg"] = *commandedChargeKg;
  if (input.solveFor.has_value()) envelope["solveFor"] = solveForJson(*input.solveFor);
  return finish(h, envelope);
}

std::string submissionFingerprint(const cryo::app::PlateRunRequest& request) {
  return submissionFingerprint(request.input, request.coupledCycleSpec, request.commandedChargeKg,
                               request.coolantFluid);
}

std::string submissionFingerprint(const cryo::app::PlateLoopRunRequest& request) {
  Fnv1a64 h;
  nlohmann::json stationSolveFor = nlohmann::json::array();
  for (const cryo::PlateLoopBranchSpec& branch : request.spec.branches) {
    for (const cryo::PlateLoopStationSpec& station : branch.stations) {
      hashMeshBuffers(h, station.input);
      if (station.input.solveFor.has_value()) {
        stationSolveFor.push_back(
            {{"station", station.id}, {"solveFor", solveForJson(*station.input.solveFor)}});
      }
    }
  }
  nlohmann::json envelope;
  envelope["kind"] = "plateLoop";
  if (!stationSolveFor.empty()) envelope["stationSolveFor"] = std::move(stationSolveFor);
  envelope["spec"] = canonicalPlateLoopSpecJson(request.spec, MeshEncoding::Omit);
  if (request.cycleSpec.has_value()) envelope["cycleSpec"] = nlohmann::json(*request.cycleSpec);
  return finish(h, envelope);
}

std::string submissionFingerprint(const cryo::app::CycleRunRequest& request) {
  Fnv1a64 h;
  nlohmann::json envelope;
  envelope["kind"] = "cycle";
  envelope["spec"] = nlohmann::json(request.spec);
  return finish(h, envelope);
}

}  // namespace cryostudio
