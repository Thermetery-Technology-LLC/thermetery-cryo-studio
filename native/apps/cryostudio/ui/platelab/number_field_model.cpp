// ============================================================================================
// number_field_model.cpp - pure mirror of src/ui/platelab/numberFieldModel.ts.
// ============================================================================================
#include "ui/platelab/number_field_model.hpp"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "cryo/app/units.hpp"

namespace cryostudio::ui {
namespace {

// Number.prototype.toFixed lives in cryo::app::jsToFixed (units.cpp) — it was file-local here
// until E12β needed the same byte-exact `.toFixed(2)` for the jet-CHF ceiling strings, and two
// copies of a rounding algorithm are two chances to drift.
using cryo::app::jsToFixed;

std::optional<double> parseFloatPrefix(std::string_view raw) {
  std::size_t begin = 0;
  while (begin < raw.size() &&
         std::isspace(static_cast<unsigned char>(raw[begin])) != 0) {
    ++begin;
  }
  std::size_t cursor = begin;
  if (cursor < raw.size() && (raw[cursor] == '+' || raw[cursor] == '-')) ++cursor;

  const std::size_t integerBegin = cursor;
  while (cursor < raw.size() && std::isdigit(static_cast<unsigned char>(raw[cursor])) != 0) {
    ++cursor;
  }
  bool haveDigit = cursor != integerBegin;
  if (cursor < raw.size() && raw[cursor] == '.') {
    ++cursor;
    const std::size_t fractionBegin = cursor;
    while (cursor < raw.size() && std::isdigit(static_cast<unsigned char>(raw[cursor])) != 0) {
      ++cursor;
    }
    haveDigit = haveDigit || cursor != fractionBegin;
  }
  if (!haveDigit) return std::nullopt;

  const std::size_t mantissaEnd = cursor;
  if (cursor < raw.size() && (raw[cursor] == 'e' || raw[cursor] == 'E')) {
    std::size_t exponentCursor = cursor + 1;
    if (exponentCursor < raw.size() &&
        (raw[exponentCursor] == '+' || raw[exponentCursor] == '-')) {
      ++exponentCursor;
    }
    const std::size_t exponentBegin = exponentCursor;
    while (exponentCursor < raw.size() &&
           std::isdigit(static_cast<unsigned char>(raw[exponentCursor])) != 0) {
      ++exponentCursor;
    }
    if (exponentCursor != exponentBegin) cursor = exponentCursor;
    else cursor = mantissaEnd;
  }

  const std::string prefix(raw.substr(begin, cursor - begin));
  char* end = nullptr;
  const double value = std::strtod(prefix.c_str(), &end);
  if (end == prefix.c_str() || !std::isfinite(value)) return std::nullopt;
  return value;
}

}  // namespace

std::string formatNumberFieldValue(double value, int digits) {
  assert(digits >= -1 && digits <= 100);
  if (!std::isfinite(value)) return {};
  if (digits == kExactNumberFieldDigits) return cryo::app::jsNumberString(value);
  const std::string fixed = jsToFixed(value, digits);
  char* end = nullptr;
  const double rounded = std::strtod(fixed.c_str(), &end);
  assert(end != fixed.c_str() && *end == '\0');
  return cryo::app::jsNumberString(rounded);
}

NumberFieldBlurResult resolveNumberFieldBlur(std::string_view raw, double currentValue,
                                             const NumberFieldRules& rules) {
  assert(rules.digits >= -1 && rules.digits <= 100);
  assert(!rules.min.has_value() || !rules.max.has_value() || *rules.min <= *rules.max);
  if (raw == formatNumberFieldValue(currentValue, rules.digits)) {
    return {NumberFieldBlurKind::Unchanged, 0.0};
  }
  std::optional<double> parsed = parseFloatPrefix(raw);
  if (!parsed.has_value()) return {NumberFieldBlurKind::Invalid, 0.0};
  double value = *parsed;
  // fmax/fmin preserve JavaScript Math.max/Math.min signed-zero behavior.
  if (rules.min.has_value()) value = std::fmax(*rules.min, value);
  if (rules.max.has_value()) value = std::fmin(*rules.max, value);
  return {NumberFieldBlurKind::Commit, value};
}

}  // namespace cryostudio::ui
