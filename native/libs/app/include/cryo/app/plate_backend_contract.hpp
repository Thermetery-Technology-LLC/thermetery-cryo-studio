#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "cryo/app/plate_field_view.hpp"

namespace cryo::app {
// Revision-scoped worker preparation reports and physical field publication identity.
// Entity/patch IDs belong to the authored physical model, never to temporary mesh cells.
enum class PlateCorrectiveActionKind { ReviewBinding, RepairGeometry, RefineRegion,
                                       IncreaseCellBudget, SelectUniform, ReviewPhysicalModel };
struct PlateCorrectiveAction {
  PlateCorrectiveActionKind kind{PlateCorrectiveActionKind::ReviewBinding};
  std::optional<std::string> entityId;
  std::optional<std::string> patchId;
};
struct PlatePreparationDiagnostic {
  std::string code;
  WarningSeverity severity{WarningSeverity::Info};
  std::string physicalRevision;
  std::optional<std::string> entityId;
  std::optional<std::string> patchId;
  std::optional<std::array<double, 3>> worldLocation;  // m
  std::vector<PlateCorrectiveAction> actions;
  std::string message{};
};
struct PlateMeshStatistics {
  uint64_t cells{0};
  uint64_t solidCells{0};
  std::optional<double> minCellSize;  // m, actual mesh
  std::optional<double> maxCellSize;  // m, actual mesh
  std::optional<uint64_t> estimatedDofs{};
};
enum class PlateResolutionStatus { NotAssessed, Unresolved, TargetMet, BudgetExhausted, Unavailable };
enum class PlatePhysicsApplicability { NotAssessed, WithinDeclaredScope, Warnings, OutsideDeclaredScope };
enum class PlateSolveCompletion { NotStarted, InProgress, Completed, Failed, Cancelled };
struct PlatePreparationReport {
  std::string physicalRevision;
  PlateFieldMethod requestedMethod{PlateFieldMethod::Uniform};
  std::optional<PlateFieldMethod> actualMethod;
  std::optional<PlateMeshStatistics> mesh;
  PlateResolutionStatus resolution{PlateResolutionStatus::NotAssessed};
  PlatePhysicsApplicability physics{PlatePhysicsApplicability::NotAssessed};
  PlateSolveCompletion completion{PlateSolveCompletion::NotStarted};
  std::vector<PlatePreparationDiagnostic> diagnostics;
  // Geometry only: temperatures/fluxes are never interpreted as a solved result.
  std::shared_ptr<const cryo::AdaptivePlateField> geometryPreview{};
};

struct PlateBackendJobToken {
  uint64_t sequence{0};
  std::string physicalRevision;
  bool operator==(const PlateBackendJobToken&) const = default;
};
enum class PlateBackendJobPhase { Preparing, Refining, Solving, Checking, Completed, Failed, Cancelled };
struct PlateBackendJobState {
  PlateBackendJobToken token;
  PlateBackendJobPhase phase{PlateBackendJobPhase::Preparing};
  uint64_t refinementPass{0};  // zero = initial solve; explicit cycles increment at Refining
};
// Pure revision-scoped state machine, with no fabricated percentage or clock-derived truth.
// A newer sequence supersedes active work; old callbacks and cancellations cannot mutate it.
class PlateBackendJobModel {
 public:
  bool begin(PlateBackendJobToken token);
  bool advance(const PlateBackendJobToken&, PlateBackendJobPhase, uint64_t refinementPass);
  bool cancel(const PlateBackendJobToken&);
  bool fail(const PlateBackendJobToken&);
  bool canPublish(const PlateBackendJobToken&, const std::string& currentRevision) const;
  // Completion requires Checking and the CURRENT physical revision. Copies identity into
  // immutable ownership; failures/stale callbacks/cancellation never replace lastCompleted.
  bool complete(const PlateBackendJobToken&, const std::string& currentRevision,
                const PlateFieldIdentity& identity);
  // Geometry preparation completes without publishing a temperature field identity.
  bool completePreparation(const PlateBackendJobToken&, const std::string& currentRevision);
  const std::optional<PlateBackendJobState>& state() const { return state_; }
  const std::shared_ptr<const PlateFieldIdentity>& lastCompleted() const { return lastCompleted_; }
 private:
  bool active(const PlateBackendJobToken&) const;
  std::optional<PlateBackendJobState> state_;
  uint64_t latestSequence_{0};
  std::shared_ptr<const PlateFieldIdentity> lastCompleted_;
};
}  // namespace cryo::app
