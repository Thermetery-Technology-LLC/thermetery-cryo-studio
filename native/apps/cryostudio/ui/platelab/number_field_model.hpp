// ============================================================================================
// number_field_model.hpp - pure NumberField.tsx formatting and blur policy.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cryostudio::ui {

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

/// Exact mirror of `String(Number(value.toFixed(digits)))` for finite JavaScript Numbers.
std::string formatNumberFieldValue(double value, int digits);

/// Resolve one blur against the LATEST value prop. A different textual spelling commits even
/// when it parses/clamps to the current numeric value, matching NumberField.tsx callback policy.
NumberFieldBlurResult resolveNumberFieldBlur(std::string_view raw, double currentValue,
                                             const NumberFieldRules& rules);

}  // namespace cryostudio::ui
