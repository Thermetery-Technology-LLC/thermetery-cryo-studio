#include "ui/platelab/number_field_model.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>

namespace {
int failures = 0;

void check(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

void expectFormat(double value, int digits, const std::string& expected) {
  check(cryostudio::ui::formatNumberFieldValue(value, digits) == expected,
        "format " + std::to_string(value) + " at " + std::to_string(digits));
}

void expectKind(std::string_view raw, double current, const cryostudio::ui::NumberFieldRules& rules,
                cryostudio::ui::NumberFieldBlurKind kind, double expected = 0.0) {
  const auto result = cryostudio::ui::resolveNumberFieldBlur(raw, current, rules);
  check(result.kind == kind, "blur kind for '" + std::string(raw) + "'");
  if (kind == cryostudio::ui::NumberFieldBlurKind::Commit) {
    check(result.value == expected && std::signbit(result.value) == std::signbit(expected),
          "blur value for '" + std::string(raw) + "'");
  }
}
}  // namespace

int main() {
  using cryostudio::ui::NumberFieldBlurKind;
  using cryostudio::ui::NumberFieldRules;
  expectFormat(12.340, 3, "12.34");
  expectFormat(-0.0, 3, "0");
  expectFormat(std::numeric_limits<double>::quiet_NaN(), 2, "");
  expectFormat(std::numeric_limits<double>::infinity(), 2, "");
  expectFormat(-std::numeric_limits<double>::infinity(), 2, "");
  expectFormat(-1.25, 1, "-1.3");
  expectFormat(-0.5, 0, "-1");
  expectFormat(-0.05, 1, "-0.1");
  expectFormat(1.125, 2, "1.13");
  expectFormat(1.375, 2, "1.38");
  expectFormat(2.675, 2, "2.67");
  expectFormat(1.005, 2, "1");
  expectFormat(1e-7, 3, "0");
  expectFormat(1e21, 2, "1e+21");

  const NumberFieldRules exact{cryostudio::ui::kExactNumberFieldDigits, std::nullopt, std::nullopt};
  expectFormat(7.123456789, exact.digits, "7.123456789");
  expectFormat(0.0123456789, exact.digits, "0.0123456789");
  expectKind("7.123456789", 7.123456789, exact, NumberFieldBlurKind::Unchanged);
  expectKind("7.123456789123", 7.123456789, exact, NumberFieldBlurKind::Commit, 7.123456789123);
  const NumberFieldRules d2{2, std::nullopt, std::nullopt};
  expectKind("1", 1.0, d2, NumberFieldBlurKind::Unchanged);
  expectKind("1.00", 1.0, d2, NumberFieldBlurKind::Commit, 1.0);
  expectKind("01", 1.0, d2, NumberFieldBlurKind::Commit, 1.0);
  expectKind("1e0", 1.0, d2, NumberFieldBlurKind::Commit, 1.0);
  for (const std::string raw : {"", "-", ".", "e", "NaN", "Infinity", "1e309"}) {
    expectKind(raw, 1.0, d2, NumberFieldBlurKind::Invalid);
  }
  expectKind("  1.25junk", 1.0, d2, NumberFieldBlurKind::Commit, 1.25);
  expectKind("1e", 2.0, d2, NumberFieldBlurKind::Commit, 1.0);
  expectKind("0x10", 2.0, d2, NumberFieldBlurKind::Commit, 0.0);
  expectKind("1e-9999", 1.0, d2, NumberFieldBlurKind::Commit, 0.0);

  const NumberFieldRules bounded{2, 0.0, 10.0};
  expectKind("-2", 5.0, bounded, NumberFieldBlurKind::Commit, 0.0);
  expectKind("7", 5.0, bounded, NumberFieldBlurKind::Commit, 7.0);
  expectKind("12", 5.0, bounded, NumberFieldBlurKind::Commit, 10.0);
  expectKind("-1", 0.0, bounded, NumberFieldBlurKind::Commit, 0.0);
  expectKind("-0", 1.0, bounded, NumberFieldBlurKind::Commit, 0.0);
  const NumberFieldRules signedZero{2, -150.0, 150.0};
  expectKind("-0", 1.0, signedZero, NumberFieldBlurKind::Commit, -0.0);

  expectKind("", std::numeric_limits<double>::quiet_NaN(), d2,
             NumberFieldBlurKind::Unchanged);
  expectKind("1", std::numeric_limits<double>::quiet_NaN(), d2,
             NumberFieldBlurKind::Commit, 1.0);
  expectKind("2", 3.0, d2, NumberFieldBlurKind::Commit, 2.0);
  expectKind("3", 3.0, d2, NumberFieldBlurKind::Unchanged);

  if (failures != 0) {
    std::cerr << failures << " failure(s)\n";
    return 1;
  }
  std::cout << "number_field_model_test: ok\n";
  return 0;
}
