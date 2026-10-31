// ============================================================================================
// number_field_model.hpp - pure NumberField.tsx formatting and blur policy.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cryostudio::ui {

/// Shortest decimal spelling that round-trips the stored double, for authored geometry.
inline constexpr int kExactNumberFieldDigits = -1;

struct NumberFieldRules {
  int digits{3};
  std::optional<double> min;
  std::optional<double> max;
};

enum class NumberFieldBlurKind : std::uint8_t { Unchanged, Invalid, Commit };

struct NumberFieldBlurResult {
  NumberFieldBlurKind kind{NumberFieldBlurKind::Unchanged};
  double value{0.0};
};

/// Fixed display precision for digits >= 0; kExactNumberFieldDigits preserves all precision.
std::string formatNumberFieldValue(double value, int digits);

/// Resolve one blur against the LATEST value prop. A different textual spelling commits even
/// when it parses/clamps to the current numeric value, matching NumberField.tsx callback policy.
NumberFieldBlurResult resolveNumberFieldBlur(std::string_view raw, double currentValue,
                                             const NumberFieldRules& rules);

}  // namespace cryostudio::ui
