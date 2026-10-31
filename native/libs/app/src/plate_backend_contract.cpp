#include "cryo/app/plate_backend_contract.hpp"
#include <limits>
#include <utility>

namespace cryo::app {
namespace {
bool terminal(PlateBackendJobPhase phase) {
  return phase == PlateBackendJobPhase::Completed || phase == PlateBackendJobPhase::Failed ||
         phase == PlateBackendJobPhase::Cancelled;
}
}
bool PlateBackendJobModel::active(const PlateBackendJobToken& token) const {
  return state_ && state_->token == token && !terminal(state_->phase);
}
bool PlateBackendJobModel::begin(PlateBackendJobToken token) {
  if (token.sequence <= latestSequence_ || token.physicalRevision.empty()) return false;
  latestSequence_ = token.sequence;
  state_ = PlateBackendJobState{std::move(token), PlateBackendJobPhase::Preparing, 0};
  return true;
}
bool PlateBackendJobModel::advance(const PlateBackendJobToken& token, PlateBackendJobPhase phase,
                                   uint64_t pass) {
  if (!active(token)) return false;
  const auto previous = state_->phase;
  const auto currentPass = state_->refinementPass;
  const bool initial = previous == PlateBackendJobPhase::Preparing &&
      ((phase == PlateBackendJobPhase::Solving && pass == 0) ||
       (phase == PlateBackendJobPhase::Refining && pass == 1));
  const bool nextStage = pass == currentPass &&
      ((previous == PlateBackendJobPhase::Refining && phase == PlateBackendJobPhase::Solving) ||
       (previous == PlateBackendJobPhase::Solving && phase == PlateBackendJobPhase::Checking));
  const bool nextPass = previous == PlateBackendJobPhase::Checking &&
      phase == PlateBackendJobPhase::Refining && currentPass < std::numeric_limits<uint64_t>::max() &&
      pass == currentPass + 1;
  if (!initial && !nextStage && !nextPass) return false;
  state_->phase = phase;
  state_->refinementPass = pass;
  return true;
}
bool PlateBackendJobModel::cancel(const PlateBackendJobToken& token) {
  if (!active(token)) return false;
  state_->phase = PlateBackendJobPhase::Cancelled;
  return true;
}
bool PlateBackendJobModel::fail(const PlateBackendJobToken& token) {
  if (!active(token)) return false;
  state_->phase = PlateBackendJobPhase::Failed;
  return true;
}
bool PlateBackendJobModel::canPublish(const PlateBackendJobToken& token,
                                     const std::string& currentRevision) const {
  return active(token) && state_->phase == PlateBackendJobPhase::Checking &&
         token.physicalRevision == currentRevision;
}
bool PlateBackendJobModel::completePreparation(const PlateBackendJobToken& token,
                                               const std::string& currentRevision) {
  if (!active(token) || state_->phase != PlateBackendJobPhase::Preparing ||
      token.physicalRevision != currentRevision) return false;
  state_->phase = PlateBackendJobPhase::Completed;
  return true;
}
bool PlateBackendJobModel::complete(const PlateBackendJobToken& token,
                                    const std::string& currentRevision,
                                    const PlateFieldIdentity& identity) {
  if (!canPublish(token, currentRevision) || identity.physicalRevision != token.physicalRevision ||
      identity.topology.empty() || identity.field.empty() || identity.run.empty()) return false;
  auto immutable = std::make_shared<const PlateFieldIdentity>(identity);
  lastCompleted_ = std::move(immutable);
  state_->phase = PlateBackendJobPhase::Completed;
  return true;
}
}  // namespace cryo::app
