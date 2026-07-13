// Direct contract gate for the header-only mirror of src/domain/workshop/gauges.ts.
#include <array>
#include <string>

#include "cryo/app/tubes/gauges.hpp"
#include "golden.hpp"

using cryo::app::tubes::TubeGauge;
using cryo::app::tubes::gaugeById;
using cryo::app::tubes::innerDiameter;
using cryo::app::tubes::kDefaultGaugeId;
using cryo::app::tubes::kInch;
using cryo::app::tubes::tubeGauges;
using cryo::testing::check;
using cryo::testing::exitCode;

int main() {
  constexpr std::array<const char*, 6> kIds{"1/4", "3/8", "1/2", "5/8", "3/4", "7/8"};
  constexpr std::array<double, 6> kOdIn{1.0 / 4.0, 3.0 / 8.0, 1.0 / 2.0,
                                        5.0 / 8.0, 3.0 / 4.0, 7.0 / 8.0};
  constexpr std::array<double, 6> kWallIn{0.03, 0.032, 0.032, 0.035, 0.035, 0.045};

  const auto& gauges = tubeGauges();
  check(gauges.size() == kIds.size(), "tubeGauges: six mirrored entries");
  for (std::size_t i = 0; i < gauges.size() && i < kIds.size(); ++i) {
    const TubeGauge& gauge = gauges[i];
    const double od = kOdIn[i] * kInch;
    check(gauge.id == kIds[i], "tubeGauges: id and order");
    check(gauge.label == std::string(kIds[i]) + "″ ACR", "tubeGauges: display label");
    check(gauge.od == od, "tubeGauges: exact outside-diameter expression");
    check(gauge.wall == kWallIn[i] * kInch, "tubeGauges: exact wall expression");
    check(gauge.minBendRadius == 3.5 * od, "tubeGauges: exact bend-radius expression");
  }

  check(std::string(kDefaultGaugeId) == "3/8", "default gauge id");
  const TubeGauge* selected = gaugeById(kDefaultGaugeId);
  check(selected == &gauges[1], "default lookup returns the catalog entry");
  if (selected != nullptr) {
    check(innerDiameter(*selected) == selected->od - 2 * selected->wall,
          "innerDiameter: exact mirrored expression");
  }
  check(gaugeById("unknown") == nullptr, "unknown gauge id is rejected");

  return exitCode();
}
