// ============================================================================================
// sweep_cli_test.cpp — the decisions of the headless sweep's run loop (E18 [F] ruling 38 (a) to
// (c)), ctest cryostudio::sweep_cli. Header-only pieces of sweep_cli.hpp; no worker runs here
// (the live sweeps are cryostudio::sweep_plate_e0 and cryostudio::sweep_cycle_demo1).
// ============================================================================================
#include <cstdio>
#include <optional>
#include <string>

#include "sweep_cli.hpp"

namespace {

int failures = 0;
int checks = 0;

void check(bool condition, const std::string& message) {
  ++checks;
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

cryostudio::SweepPoint donePoint(bool recordOk) {
  cryostudio::SweepPoint p;
  p.status = cryostudio::SweepPointStatus::Done;
  cryo::app::RunRecord r;
  r.ok = recordOk;
  if (!recordOk) r.error = "solver error";
  p.record = r;
  return p;
}

}  // namespace

int main() {
  using cryostudio::SweepPointStatus;

  // (a) The poll bound: the sibling CLIs' 20000 polls, restarted by every completion.
  {
    check(cryostudio::kSweepPollLimit == 20000 && cryostudio::kSweepPollIntervalMs == 5,
          "the bound is the sibling CLIs' 20000 polls 5 ms apart");
    cryostudio::SweepPollBound bound;
    bool expired = false;
    for (int i = 0; i < cryostudio::kSweepPollLimit - 1; ++i) expired = expired || bound.idlePoll();
    check(!expired, "the bound holds for 19999 empty polls");
    bound.progressed();
    check(bound.idlePolls() == 0, "a completion restarts the count");
    for (int i = 0; i < cryostudio::kSweepPollLimit - 1; ++i) expired = expired || bound.idlePoll();
    check(!expired, "a point after a completion gets the whole bound again");
    check(bound.idlePoll(), "the 20000th empty poll in a row ends the wait");
  }

  // (b), (c) The --run-plate gate's three conditions, and one verdict for line and summary.
  {
    cryo::PlateSimResult clean;
    clean.ok = true;
    check(!cryostudio::sweepPlateDegradedReason(&clean, false).has_value(),
          "an ok result with no Critical warning passes");
    check(!cryostudio::sweepPlateDegradedReason(nullptr, false).has_value(),
          "no result is left to the record's error (not a degraded reason)");

    cryo::PlateSimResult critical = clean;
    critical.warnings.push_back({"SOME_CODE", cryo::WarningSeverity::Warning, "w"});
    check(!cryostudio::sweepPlateDegradedReason(&critical, false).has_value(),
          "a non-Critical warning passes");
    critical.warnings.push_back({"DRYOUT_RISK", cryo::WarningSeverity::Critical, "c"});
    const std::optional<std::string> why = cryostudio::sweepPlateDegradedReason(&critical, false);
    check(why.has_value() && why->find("DRYOUT_RISK") != std::string::npos,
          "a Critical warning fails the gate and is named");

    check(cryostudio::sweepPlateDegradedReason(&clean, true) ==
              std::optional<std::string>("channels expected but absent in the result"),
          "(c) channels expected but absent fails the gate");
    cryo::PlateSimResult withChannels = clean;
    withChannels.channels = cryo::PlateChannelsResult{};
    check(!cryostudio::sweepPlateDegradedReason(&withChannels, true).has_value(),
          "channels expected and present pass");

    // (b) An ok record with a Critical warning reads ok=0 on its line and counts as not solved.
    const cryostudio::SweepPoint ok = donePoint(true);
    const cryostudio::SweepPointVerdict pass = cryostudio::sweepPointVerdict(ok, std::nullopt);
    check(pass.ok && pass.error.empty(), "an ok point with no degraded reason is ok");
    const cryostudio::SweepPointVerdict degraded = cryostudio::sweepPointVerdict(ok, why);
    check(!degraded.ok && degraded.error == *why,
          "an ok record with a Critical warning is not ok, and its error names the warning");

    const cryostudio::SweepPointVerdict notOk =
        cryostudio::sweepPointVerdict(donePoint(false), std::nullopt);
    check(!notOk.ok && notOk.error == "solver error", "a not-ok record carries its error");

    cryostudio::SweepPoint failed;
    failed.status = SweepPointStatus::Failed;
    failed.error = "does not compile";
    const cryostudio::SweepPointVerdict f = cryostudio::sweepPointVerdict(failed, std::nullopt);
    check(!f.ok && f.error == "does not compile", "a failed point carries its error");

    for (SweepPointStatus s :
         {SweepPointStatus::Pending, SweepPointStatus::Running, SweepPointStatus::Cancelled}) {
      cryostudio::SweepPoint p;
      p.status = s;
      check(!cryostudio::sweepPointVerdict(p, std::nullopt).ok,
            "a point that did not settle is not solved");
    }
  }

  std::printf("sweep_cli: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
