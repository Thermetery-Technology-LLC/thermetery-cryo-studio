#include <cstdio>
#include <string>
#include <vector>

#include "coupled_internal.hpp"
#ifndef CRYO_STAGE1_CANCEL_HELPERS_ONLY
#include "cryo/coupled/transient_pool.hpp"
#endif

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

#ifndef CRYO_STAGE1_CANCEL_HELPERS_ONLY
class NoAccessProps final : public cryo::PropsAPI {
 public:
  double props(const std::string&, const std::string&, double, const std::string&, double,
               const std::string&) override {
    accessed = true;
    return 0.0;
  }
  double TdewAtP(const std::string&, double) override {
    accessed = true;
    return 0.0;
  }
  double TbubbleAtP(const std::string&, double) override {
    accessed = true;
    return 0.0;
  }
  double PdewAtT(const std::string&, double) override {
    accessed = true;
    return 0.0;
  }
  double PbubbleAtT(const std::string&, double) override {
    accessed = true;
    return 0.0;
  }
  double Tcrit(const std::string&) override {
    accessed = true;
    return 0.0;
  }
  double Pcrit(const std::string&) override {
    accessed = true;
    return 0.0;
  }
  double Tmin(const std::string&) override {
    accessed = true;
    return 0.0;
  }
  double Pmin(const std::string&) override {
    accessed = true;
    return 0.0;
  }
  cryo::SaturationDome saturationDome(const std::string&, int) override {
    accessed = true;
    return {};
  }
  std::vector<cryo::FluidInfo> fluids() override {
    accessed = true;
    return {};
  }

  bool accessed{false};
};
#endif

}  // namespace

int main() {
  using namespace cryo::coupled::detail;

  // Capacity cancellation is observed after the currently running feasibility probe and before
  // a third probe starts: latency is bounded by one probe, not the rest of stage 1.
  int capacityProbes = 0;
  const auto capacityFeasible = [&](double) {
    ++capacityProbes;
    return true;
  };
  const auto cancelCapacity = [&]() { return capacityProbes >= 2; };
  const LoopCap cap = loopCapacity(capacityFeasible, 100.0, cancelCapacity);
  check(cap.cancelled, "capacity search reports cooperative cancellation");
  check(capacityProbes == 2, "capacity search stops before another feasibility probe");

  // The independent turndown search has the same checkpoint discipline.
  int floorProbes = 0;
  const auto floorFeasible = [&](double) {
    ++floorProbes;
    return true;
  };
  const auto cancelFloor = [&]() { return floorProbes >= 2; };
  const TurndownFloor floor = turndownFloorOf(floorFeasible, 100.0, cancelFloor);
  check(floor.cancelled, "turndown search reports cooperative cancellation");
  check(floorProbes == 2, "turndown search stops before another feasibility probe");

#ifndef CRYO_STAGE1_CANCEL_HELPERS_ONLY
  // Public transient capacity evaluation distinguishes cancellation from cycle failure and can
  // acknowledge a pre-start cancel without touching the property backend.
  NoAccessProps props;
  const cryo::coupled::TransientLoopCapacity cancelled =
      cryo::coupled::evaluateTransientLoopCapacity({}, props, []() { return true; });
  check(cancelled.cancelled && !cancelled.ok && cancelled.error.empty(),
        "public capacity evaluation returns cancellation, not failure");
  check(!props.accessed, "pre-start cancellation avoids all property work");
#endif

  return failures == 0 ? 0 : 1;
}
