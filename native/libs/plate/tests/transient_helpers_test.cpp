// Focused regression coverage for transient modules split from the stateful march.
#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "transient_frames.hpp"
#include "transient_profile_schedule.hpp"

namespace cp = cryo::plate;
namespace td = cryo::plate::transient_detail;

namespace {

int failures = 0;

void check(bool pass, const std::string& what) {
  if (pass) return;
  std::cerr << "FAIL: " << what << '\n';
  ++failures;
}

void testProfileAndSchedule() {
  const cp::PowerProfile jump{{{0.0, 5.0}, {0.0, 1.0}, {1.0, 3.0}}};
  check(cp::evalProfileLeft(jump, 0.0) == 5.0,
        "transient helpers: profile jump remains left-continuous");
  check(cp::evalProfileLeft(jump, 0.5) == 2.0,
        "transient helpers: profile interpolation remains unchanged");

  cp::TransientInput input;
  cp::TransientSpec spec;
  spec.durationS = 1.0;
  spec.step.dtMaxS = 0.5;
  const cp::TransientSchedule schedule = cp::buildTransientSchedule(input, spec);
  check(schedule.ok && schedule.totalSteps == 2 &&
            schedule.timeS == std::vector<double>({0.5, 1.0}),
        "transient helpers: schedule retains exact equal-substep nodes");
}

void testFramePlanAndReplaySelection() {
  cp::TransientSchedule schedule;
  schedule.totalSteps = 8;
  schedule.forcedNode = {0, 1, 0, 0, 1, 0, 0, 1};
  cp::TransientFramesSpec frames;
  frames.keyframeStride = 3;
  frames.keepPeak = false;
  const std::vector<uint8_t> keep = td::planKeyframes(schedule, frames, 1);
  const std::vector<uint8_t> expected = {1, 0, 1, 1, 0, 1, 1, 0, 1};
  check(keep == expected, "transient helpers: static frame plan stays byte-for-byte stable");

  schedule.macroBoundary = {0, 1, 0, 1, 0, 1, 0, 1};
  frames.keyframeStride = 1;
  const std::vector<uint8_t> dynamicKeep = td::planKeyframes(schedule, frames, 1);
  const std::vector<uint8_t> dynamicExpected = {1, 0, 1, 0, 1, 1, 1, 0, 1};
  check(dynamicKeep == dynamicExpected,
        "transient helpers: dynamic frame plan retains macro-boundary selection");

  const std::vector<cp::TransientKeyframe> unsorted = {
      {2, 2.0, {2.0}}, {5, 5.0, {5.0}}, {3, 3.0, {3.0}}};
  const cp::TransientKeyframe* selected = td::nearestKeyframeAtOrBefore(unsorted, 4);
  check(selected != nullptr && selected->stepIndex == 3,
        "transient helpers: replay lookup preserves unsorted linear-scan semantics");
}

void testReadouts() {
  const std::vector<double> timeS = {0.0, 2.0, 4.0};
  const std::vector<double> values = {0.0, 2.0, 0.0};
  const std::optional<double> crossing = td::firstCrossing(timeS, values, 1.0);
  check(crossing.has_value() && *crossing == 1.0,
        "transient helpers: crossing interpolation remains unchanged");
  check(td::timeAbove(timeS, values, 1.0) == 2.0,
        "transient helpers: time-above triangular measure remains unchanged");
}

void testGammaPostChfCurve() {
  cp::GammaBoilingCurve curve;
  curve.qCHF = 120.0;
  curve.qMin = 30.0;
  curve.dTchf = 10.0;
  curve.dTmfb = 20.0;
  check(cp::gammaPostChfFlux(curve, 0.0) == 0.0,
        "transient helpers: non-positive gamma superheat has no flux");
  check(cp::gammaPostChfFlux(curve, 5.0) == 60.0,
        "transient helpers: gamma deadband keeps the CHF-point h");
  check(cp::gammaPostChfFlux(curve, 20.0) == 30.0,
        "transient helpers: gamma MFB joins the film branch");
  check(cp::gammaPostChfFlux(curve, 40.0) == 30.0 * std::pow(2.0, 0.75),
        "transient helpers: gamma film branch retains its 3/4 exponent");
}

}  // namespace

int main() {
  testProfileAndSchedule();
  testFramePlanAndReplaySelection();
  testReadouts();
  testGammaPostChfCurve();
  return failures == 0 ? 0 : 1;
}
