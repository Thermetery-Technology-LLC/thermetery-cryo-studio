// ============================================================================================
// cycle_wolf_pate_applicability_test — pure, no-CoolProp guards for the RP-948 source
// envelope. Li and Ds are applicability context, not Eq. (5)/(6) regression terms.
// ============================================================================================
#include <string>
#include <vector>

#include "cryo/cycle/wolf_pate.hpp"
#include "cycle_test_util.hpp"

namespace {

bool containsName(const std::vector<std::string>& violations, const std::string& name) {
  for (const std::string& violation : violations) {
    if (violation.starts_with(name + " ")) return true;
  }
  return false;
}

}  // namespace

int main() {
  using cryo::cycle::WolfPateQualityInputs;
  using cryo::cycle::WolfPateSubcooledInputs;
  using cryo::cycle::wolfPateEq5RangeViolations;
  using cryo::cycle::wolfPateEq6RangeViolations;

  WolfPateSubcooledInputs eq5{1.0e-3, 4.0, 1.8, 1.2e6, 210e3, 10.0, 10.0};

  // Missing source-geometry context fails closed even though every fitted Eq. (5) term is
  // in range. The correlation can still be evaluated as a pure equation, but the result is
  // not RP-948-qualified.
  {
    const std::vector<std::string> violations = wolfPateEq5RangeViolations(eq5);
    cyctest::check(violations.size() == 2, "Eq. (5) missing Li/Ds emits exactly two violations");
    cyctest::check(containsName(violations, "Li"), "Eq. (5) missing Li is named");
    cyctest::check(containsName(violations, "Ds"), "Eq. (5) missing Ds is named");
  }

  // The exact RP-948 facility bounds are inclusive.
  eq5.Li = 0.1524;
  eq5.Ds = 4.9276e-3;
  cyctest::check(wolfPateEq5RangeViolations(eq5).empty(),
                 "Eq. (5) accepts the inclusive Li/Ds lower bounds");
  eq5.Li = 0.6096;
  eq5.Ds = 8.1026e-3;
  cyctest::check(wolfPateEq5RangeViolations(eq5).empty(),
                 "Eq. (5) accepts the inclusive Li/Ds upper bounds");

  // Both guards reject extrapolation independently of the fitted terms.
  eq5.Li = 3.40;
  eq5.Ds = 10.0e-3;
  {
    const std::vector<std::string> violations = wolfPateEq5RangeViolations(eq5);
    cyctest::check(violations.size() == 2,
                   "Eq. (5) long entrance and large suction ID emit two violations");
    cyctest::check(containsName(violations, "Li"), "Eq. (5) long entrance is named");
    cyctest::check(containsName(violations, "Ds"), "Eq. (5) large suction ID is named");
  }

  // Eq. (6) has no Lhx term but shares the same experimental apparatus context.
  WolfPateQualityInputs eq6{0.76e-3, 2.032, 1.0e6, 239e3, 0.06, 5.0};
  eq6.Li = 0.3048;
  eq6.Ds = 6.35e-3;
  cyctest::check(wolfPateEq6RangeViolations(eq6).empty(),
                 "Eq. (6) accepts in-range Li/Ds context");
  eq6.Li.reset();
  {
    const std::vector<std::string> violations = wolfPateEq6RangeViolations(eq6);
    cyctest::check(violations.size() == 1, "Eq. (6) missing Li emits exactly one violation");
    cyctest::check(containsName(violations, "Li"), "Eq. (6) missing Li is named");
  }

  return cyctest::summary("cycle_wolf_pate_applicability_test");
}
