// ============================================================================================
// run_fingerprint.hpp — the current-state input hashes of spec 2E "Validity" (E18 2E.2).
//
// A run's input fingerprint is 1C's submissionFingerprint() taken when the run was admitted (the
// WindowAsyncController ledger). The CURRENT-state fingerprint is the same function over what a
// Run would submit now: AppState::plateRunInputs() for a plate run, AppState::cycleRunInputs()
// for a cycle run. A result or a history row is current exactly when the two are equal, so an
// undo back to the run's inputs makes it current again. No hashing lives here: every byte stream
// is 1C's.
//
//  - currentPlateFingerprint / currentCycleFingerprint compute on demand (an export calls them
//    at export time). RunFingerprintCache keeps the last pair, keyed by the AppState's revision
//    pair, for a history panel that asks every frame.
//  - engineUpdated() is the "stale: engine updated" check over 1C's knownEngineVersions(); the
//    stamp is 1C's engineStamp(result), which names 2D's ;channels= member.
//  - There is no loop or loop-station hash: those exports keep the revision rule
//    (docs/specs/drafts/docs/export-formats.md, "inputs_current").
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "cryo/app/run_record.hpp"

namespace cryo::app {
class AppState;
}  // namespace cryo::app

namespace cryostudio {

/// submissionFingerprint over app.plateRunInputs(): the hash a plate Run would be admitted with
/// now. nullopt when there is no plate input (no mesh, or unresolved geometry bindings).
std::optional<std::string> currentPlateFingerprint(const cryo::app::AppState& app);

/// submissionFingerprint over app.cycleRunInputs()'s spec (ambient attached): the hash a cycle
/// Run would be admitted with now. nullopt when the graph does not compile.
std::optional<std::string> currentCycleFingerprint(const cryo::app::AppState& app);

/// The current-state fingerprints, recomputed only when the AppState or its revision pair
/// (cycleInputRevision, plateInputRevision) changed since the last call. Every input a Run
/// submits advances one of the two revisions when it changes (the AppState mutation contract;
/// finishRunCycle advances plateInputRevision because plate inputs read the cycle result), so a
/// cached value is the value a fresh computation would give. A visible history panel calls
/// plate() / cycle() each frame; an export calls the free functions above instead.
class RunFingerprintCache {
 public:
  const std::optional<std::string>& plate(const cryo::app::AppState& app);
  const std::optional<std::string>& cycle(const cryo::app::AppState& app);
  /// How many times each hash was computed (tests prove the cache holds across frames).
  uint64_t plateComputations() const { return plateComputations_; }
  uint64_t cycleComputations() const { return cycleComputations_; }

 private:
  struct Key {
    const cryo::app::AppState* app{nullptr};
    uint64_t cycleInputRevision{0};
    uint64_t plateInputRevision{0};
    bool operator==(const Key&) const = default;
  };
  static Key keyOf(const cryo::app::AppState& app);

  std::optional<Key> plateKey_;
  std::optional<std::string> plate_;
  std::optional<Key> cycleKey_;
  std::optional<std::string> cycle_;
  uint64_t plateComputations_{0};
  uint64_t cycleComputations_{0};
};

/// The engine-updated check: true when any ';'-separated component of `engineStamp` (1C's
/// engineStamp(result)), with a "key=" prefix stripped, is not one of 1C's
/// knownEngineVersions(). An empty stamp names no engine and is updated.
bool engineUpdated(const std::string& engineStamp);

/// A history row's status against the state now: 2E.1's runRecordStatus with the current
/// fingerprint of the record's kind and this build's knownEngineVersions(). A state with no
/// current fingerprint (no plate input, a graph that does not compile) reads "stale: inputs
/// changed" unless the engine check already fired.
cryo::app::RunStatus currentRunStatus(const cryo::app::RunRecord& record,
                                      const cryo::app::AppState& app);
/// The same, reading the current fingerprint through `cache`.
cryo::app::RunStatus currentRunStatus(const cryo::app::RunRecord& record,
                                      const cryo::app::AppState& app,
                                      RunFingerprintCache& cache);

}  // namespace cryostudio
