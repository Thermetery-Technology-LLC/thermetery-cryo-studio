#include "cryo/app/plate_backend_contract.hpp"
#include <cstdio>
using namespace cryo::app;
namespace {
int failures = 0;
void check(bool ok, const char* message) {
  if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", message); }
}
PlateFieldIdentity field(const char* revision, const char* run) {
  return {PlateFieldMethod::Uniform, revision, "topology", "field", run, {}, {}};
}
}
int main() {
  PlateBackendJobModel jobs;
  const PlateBackendJobToken first{1, "revision-1"}, second{2, "revision-1"}, edit{3, "revision-2"};
  check(!jobs.state() && !jobs.lastCompleted(), "new model invents no job or result");
  check(!jobs.begin({0, "revision-1"}) && !jobs.begin({1, ""}), "job identity is required");
  check(jobs.begin(first), "first job starts Preparing");
  check(!jobs.advance(first, PlateBackendJobPhase::Checking, 0), "cannot skip solve to checking");
  check(!jobs.advance(first, PlateBackendJobPhase::Refining, 2), "cannot skip refinement pass");
  check(jobs.advance(first, PlateBackendJobPhase::Refining, 1) &&
        jobs.advance(first, PlateBackendJobPhase::Solving, 1), "first explicit refinement and solve");
  check(!jobs.advance(first, PlateBackendJobPhase::Refining, 1) &&
        !jobs.advance(first, PlateBackendJobPhase::Solving, 0), "stages and pass never regress");
  check(jobs.advance(first, PlateBackendJobPhase::Checking, 1) &&
        jobs.advance(first, PlateBackendJobPhase::Refining, 2) &&
        jobs.advance(first, PlateBackendJobPhase::Solving, 2) &&
        jobs.advance(first, PlateBackendJobPhase::Checking, 2), "refinement cycle increments pass explicitly");
  check(!jobs.canPublish(first, "revision-2"), "an edit invalidates completion publication");
  auto identity = field("revision-1", "run-1");
  check(!jobs.complete(first, "revision-2", identity) && !jobs.lastCompleted(),
        "stale completion cannot publish its field");
  check(jobs.complete(first, "revision-1", identity), "matching checked completion publishes");
  identity.run = "mutated caller";
  auto retained = jobs.lastCompleted();
  check(retained->run == "run-1", "published identity has immutable independent ownership");
  check(!jobs.cancel(first) && jobs.state()->phase == PlateBackendJobPhase::Completed,
        "late cancellation cannot rewrite a completed job");
  check(jobs.begin(second) && !jobs.cancel(first) && !jobs.fail(first),
        "late old-job cancellation/failure cannot affect a newer job");
  check(!jobs.complete(first, "revision-1", field("revision-1", "late")),
        "old completion cannot publish over a newer job");
  check(jobs.fail(second) && jobs.lastCompleted() == retained,
        "failure retains last completed field identity");
  check(jobs.begin(edit) && jobs.cancel(edit) && jobs.lastCompleted() == retained,
        "matching cancellation retains last completed field identity");
  check(!jobs.advance(edit, PlateBackendJobPhase::Solving, 0), "cancelled job cannot advance");
  const PlateBackendJobToken fourth{4, "revision-3"}, replacement{5, "revision-3"};
  check(jobs.begin(fourth) && jobs.begin(replacement), "new sequence can supersede active preparation");
  check(!jobs.cancel(fourth) && !jobs.canPublish(fourth, "revision-3"),
        "superseded cancellation cannot cancel replacement");
  check(!jobs.cancel({5, "wrong revision"}), "cancellation requires sequence AND revision");
  check(jobs.advance(replacement, PlateBackendJobPhase::Solving, 0) &&
        jobs.advance(replacement, PlateBackendJobPhase::Checking, 0), "Uniform uses initial pass zero");
  check(!jobs.complete(replacement, "revision-3", field("wrong revision", "bad")),
        "field identity must match job physical revision");
  check(jobs.complete(replacement, "revision-3", field("revision-3", "run-5")) &&
        retained->run == "run-1" && jobs.lastCompleted()->run == "run-5",
        "new completion replaces selection without mutating previously retained identity");

  const auto solved=jobs.lastCompleted();
  const PlateBackendJobToken preparation{6,"revision-4"};
  check(jobs.begin(preparation) && !jobs.completePreparation(preparation,"older") &&
        jobs.completePreparation(preparation,"revision-4") && jobs.lastCompleted()==solved &&
        !jobs.completePreparation(preparation,"revision-4"),
        "preparation completes once for current revision without publishing a thermal identity");
  PlatePreparationReport report;
  report.physicalRevision = "revision-3";
  report.requestedMethod = PlateFieldMethod::Adaptive;
  report.resolution = PlateResolutionStatus::BudgetExhausted;
  report.physics = PlatePhysicsApplicability::WithinDeclaredScope;
  report.completion = PlateSolveCompletion::Completed;
  check(!report.actualMethod && !report.mesh && report.resolution != PlateResolutionStatus::TargetMet,
        "completed solve or applicable physics never imply a mesh or resolution success");
  report.diagnostics.push_back({"UNRESOLVED_WALL", cryo::WarningSeverity::Critical,
      "revision-3", "body-id", "patch-id", std::array<double,3>{.01,.02,.03},
      {{PlateCorrectiveActionKind::RefineRegion, "body-id", "patch-id"}}});
  check(report.diagnostics[0].actions[0].kind == PlateCorrectiveActionKind::RefineRegion &&
        report.diagnostics[0].worldLocation->at(0) == .01,
        "structured diagnostics retain physical identity, SI location and typed correction");
  return failures ? 1 : 0;
}
