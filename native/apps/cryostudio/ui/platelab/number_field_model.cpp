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

// Number.prototype.toFixed rounds the exact binary value half-away-from-zero on magnitude,
// unlike printf's half-even tie rule. This is the app-lane copy of the independently pinned
// flooded-warning formatter algorithm; Plate UI must not depend on an engine implementation.
std::string jsToFixed(double value, int digits) {
  assert(digits >= 0 && digits <= 100);
  if (std::fabs(value) >= 1e21) return cryo::app::jsNumberString(value);

  char wide[512];
  std::snprintf(wide, sizeof(wide), "%.*f", digits + 20, std::fabs(value));
  const std::string expansion = wide;
  const std::size_t dot = expansion.find('.');
  bool tie = dot != std::string::npos &&
             dot + static_cast<std::size_t>(digits) + 1 < expansion.size() &&
             expansion[dot + static_cast<std::size_t>(digits) + 1] == '5';
  for (std::size_t i = dot + static_cast<std::size_t>(digits) + 2;
       tie && i < expansion.size(); ++i) {
    tie = expansion[i] == '0';
  }
  if (!tie) {
    char rounded[256];
    std::snprintf(rounded, sizeof(rounded), "%.*f", digits, value);
    return std::string(rounded);
  }

  std::string rounded =
      digits > 0 ? expansion.substr(0, dot + 1 + static_cast<std::size_t>(digits))
                 : expansion.substr(0, dot);
  int i = static_cast<int>(rounded.size()) - 1;
  for (; i >= 0; --i) {
    if (rounded[static_cast<std::size_t>(i)] == '.') continue;
    if (rounded[static_cast<std::size_t>(i)] != '9') {
      ++rounded[static_cast<std::size_t>(i)];
      break;
    }
    rounded[static_cast<std::size_t>(i)] = '0';
  }
  if (i < 0) rounded.insert(rounded.begin(), '1');
  return (value < 0.0 ? "-" : "") + rounded;
}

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
  assert(digits >= 0 && digits <= 100);
  if (!std::isfinite(value)) return {};
  const std::string fixed = jsToFixed(value, digits);
  char* end = nullptr;
  const double rounded = std::strtod(fixed.c_str(), &end);
  assert(end != fixed.c_str() && *end == '\0');
  return cryo::app::jsNumberString(rounded);
}

NumberFieldBlurResult resolveNumberFieldBlur(std::string_view raw, double currentValue,
                                             const NumberFieldRules& rules) {
  assert(rules.digits >= 0 && rules.digits <= 100);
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
