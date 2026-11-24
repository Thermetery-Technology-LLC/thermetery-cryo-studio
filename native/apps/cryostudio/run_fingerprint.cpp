// ============================================================================================
// run_fingerprint.cpp — current-state fingerprints and the engine-updated check (E18 2E.2).
// ============================================================================================
#include "run_fingerprint.hpp"

#include <utility>

#include "cryo/app/app_state.hpp"
#include "export_stamp.hpp"
#include "submission_fingerprint.hpp"

namespace cryostudio {

std::optional<std::string> currentPlateFingerprint(const cryo::app::AppState& app) {
  const std::optional<cryo::app::PlateRunInputs> run = app.plateRunInputs();
  if (!run.has_value()) return std::nullopt;
  return submissionFingerprint(run->input, run->coupledCycleSpec, run->commandedChargeKg,
                               run->coolantFluid);
}

std::optional<std::string> currentCycleFingerprint(const cryo::app::AppState& app) {
  cryo::app::CompileOutput compiled = app.cycleRunInputs();
  if (!compiled.spec.has_value()) return std::nullopt;
  // The request overload hashes the spec only; the token is not an input.
  const cryo::app::CycleRunRequest request{std::move(*compiled.spec), cryo::app::EngineJobToken{}};
  return submissionFingerprint(request);
}

RunFingerprintCache::Key RunFingerprintCache::keyOf(const cryo::app::AppState& app) {
  return Key{&app, app.cycleInputRevision, app.plateInputRevision};
}

const std::optional<std::string>& RunFingerprintCache::plate(const cryo::app::AppState& app) {
  const Key key = keyOf(app);
  if (plateKey_ != key) {
    plate_ = currentPlateFingerprint(app);
    plateKey_ = key;
    ++plateComputations_;
  }
  return plate_;
}

const std::optional<std::string>& RunFingerprintCache::cycle(const cryo::app::AppState& app) {
  const Key key = keyOf(app);
  if (cycleKey_ != key) {
    cycle_ = currentCycleFingerprint(app);
    cycleKey_ = key;
    ++cycleComputations_;
  }
  return cycle_;
}

bool engineUpdated(const std::string& engineStamp) {
  // One rule: 2E.1's runRecordStatus decides "engine updated" before it looks at inputs.
  cryo::app::RunRecord probe;
  probe.engineStamp = engineStamp;
  return cryo::app::runRecordStatus(probe, std::string(), knownEngineVersions()) ==
         cryo::app::RunStatus::EngineUpdated;
}

namespace {

cryo::app::RunStatus statusAgainst(const cryo::app::RunRecord& record,
                                   const std::optional<std::string>& current) {
  // runRecordStatus reads an empty current fingerprint as "inputs changed".
  return cryo::app::runRecordStatus(record, current.value_or(std::string()),
                                    knownEngineVersions());
}

}  // namespace

cryo::app::RunStatus currentRunStatus(const cryo::app::RunRecord& record,
                                      const cryo::app::AppState& app) {
  return statusAgainst(record, record.kind == cryo::app::RunKind::Plate
                                   ? currentPlateFingerprint(app)
                                   : currentCycleFingerprint(app));
}

cryo::app::RunStatus currentRunStatus(const cryo::app::RunRecord& record,
                                      const cryo::app::AppState& app,
                                      RunFingerprintCache& cache) {
  return statusAgainst(record, record.kind == cryo::app::RunKind::Plate ? cache.plate(app)
                                                                        : cache.cycle(app));
}

}  // namespace cryostudio
