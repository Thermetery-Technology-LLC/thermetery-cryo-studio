// ============================================================================================
// units_test.cpp — display-only formatter/conversion port test for cryo::app (units.ts, N5.0).
//
// Not golden-gated (display strings never feed parity goldens); instead the expected values
// below were generated from the REAL V8 Intl.NumberFormat('en-US', {maximumFractionDigits,
// minimumFractionDigits: 0}) via node (see the module's header comment for the invocation).
// This is the important contract to nail: Intl rounds the SHORTEST round-trip decimal
// representation of a double with halfExpand (half away from zero) — not the exact binary
// value, and not round-half-to-even like printf/%.*f. Several cases below (0.145, 1.005,
// 2.675, 100.005, 0.125) exist specifically to catch an implementation that rounds the exact
// binary value instead of the shortest decimal string.
// ============================================================================================
#include <cmath>
#include <limits>
#include <string>

#include "cryo/app/units.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

void expectEq(const std::string& actual, const std::string& expected, const std::string& what) {
  check(actual == expected, what, "expected \"" + expected + "\" got \"" + actual + "\"");
}

}  // namespace

int main() {
  // ---- conversions (units.ts:8-19) ----
  expectEq(std::to_string(toC(300)), std::to_string(26.850000000000023), "toC(300)");
  check(std::abs(toC(300) - 26.850000000000023) < 1e-9, "toC(300) value");
  check(std::abs(fromC(25) - 298.15) < 1e-9, "fromC(25)");
  check(std::abs(toBar(250000) - 2.5) < 1e-12, "toBar(250000)");
  check(std::abs(fromBar(2.5) - 250000) < 1e-6, "fromBar(2.5)");
  check(std::abs(toKPa(15000) - 15) < 1e-9, "toKPa(15000)");
  check(std::abs(toKJkg(250000) - 250) < 1e-9, "toKJkg(250000)");
  check(std::abs(toGs(0.015) - 15) < 1e-9, "toGs(0.015)");
  check(std::abs(toMm(0.016) - 16) < 1e-9, "toMm(0.016)");
  check(std::abs(fromMm(16) - 0.016) < 1e-12, "fromMm(16)");
  check(std::abs(toCm3(1.6e-5) - 16) < 1e-9, "toCm3(1.6e-5)");
  check(std::abs(fromCm3(16) - 0.000016) < 1e-15, "fromCm3(16)");
  check(std::abs(toRpm(48.333333333333336) - 2900) < 1e-6, "toRpm(48.333...)");
  check(std::abs(fromRpm(2900) - 48.333333333333336) < 1e-9, "fromRpm(2900)");
  check(std::abs(KC - 273.15) < 1e-12, "KC constant");

  // ---- fmt(): grouping ----
  expectEq(fmt(1234.567, 2), "1,234.57", "fmt grouping 1234.567 d2");
  expectEq(fmt(1e6, 2), "1,000,000", "fmt 1e6 d2");
  expectEq(fmt(-1234567.891, 2), "-1,234,567.89", "fmt neg grouping d2");
  expectEq(fmt(-1234567.891, 0), "-1,234,568", "fmt neg grouping d0");

  // ---- fmt(): halfExpand on shortest-decimal (NOT exact-binary round-half-to-even) ----
  expectEq(fmt(0.5, 0), "1", "fmt halfExpand 0.5 d0");
  expectEq(fmt(2.5, 0), "3", "fmt halfExpand 2.5 d0");
  expectEq(fmt(-0.5, 0), "-1", "fmt halfExpand -0.5 d0");
  expectEq(fmt(1234.5, 0), "1,235", "fmt halfExpand 1234.5 d0");
  // Exact binary value of 0.145 is 0.14499999999999999001... (below half) yet the shortest
  // round-trip decimal is "0.145" and Intl rounds THAT up.
  expectEq(fmt(0.145, 2), "0.15", "fmt shortest-decimal trap 0.145 d2");
  expectEq(fmt(1.005, 2), "1.01", "fmt shortest-decimal trap 1.005 d2");
  expectEq(fmt(2.675, 2), "2.68", "fmt shortest-decimal trap 2.675 d2");
  expectEq(fmt(100.005, 2), "100.01", "fmt shortest-decimal trap 100.005 d2");
  // 0.125 is an EXACT binary tie; halfExpand still rounds away from zero (unlike
  // round-half-to-even, which would give 0.12).
  expectEq(fmt(0.125, 2), "0.13", "fmt exact-tie halfExpand 0.125 d2");

  // ---- fmt(): trailing-zero stripping (minimumFractionDigits: 0) ----
  expectEq(fmt(1.1, 2), "1.1", "fmt trailing-zero-strip 1.1 d2");
  expectEq(fmt(1, 2), "1", "fmt trailing-zero-strip 1 d2");

  // ---- fmt(): non-finite -> em dash ----
  expectEq(fmt(std::numeric_limits<double>::quiet_NaN(), 2), "\xE2\x80\x94", "fmt NaN");
  expectEq(fmt(std::numeric_limits<double>::infinity(), 2), "\xE2\x80\x94", "fmt +Infinity");
  expectEq(fmt(-std::numeric_limits<double>::infinity(), 2), "\xE2\x80\x94", "fmt -Infinity");

  // ---- fmt(): zero / negative-zero / rounds-to-zero sign handling ----
  expectEq(fmt(0.0, 2), "0", "fmt +0 d2");
  expectEq(fmt(-0.0, 2), "-0", "fmt -0 d2");
  expectEq(fmt(-0.001, 2), "-0", "fmt rounds-to-zero keeps sign");

  // ---- fmt(): integer boundary values used by fmtQ's kW switch ----
  expectEq(fmt(9999, 0), "9,999", "fmt 9999 d0");
  expectEq(fmt(10000, 0), "10,000", "fmt 10000 d0");

  // ---- labeled formatters: exact suffixes + default digits ----
  expectEq(fmtT(298.15), "25 °C", "fmtT(298.15)");
  expectEq(fmtT(0), "-273.2 °C", "fmtT(0) [0 K -> -273.2 C]");
  expectEq(fmtP(101325), "1.01 bar", "fmtP(101325)");
  expectEq(fmtH(123456), "123.5 kJ/kg", "fmtH(123456)");
  expectEq(fmtMdot(0.015), "15 g/s", "fmtMdot(0.015)");
  expectEq(fmtUA(250.3), "250.3 W/K", "fmtUA(250.3)");
  expectEq(fmtCOP(3.14159), "3.14", "fmtCOP(3.14159)");
  expectEq(fmtK(10.25), "10.3 K", "fmtK(10.25)");
  expectEq(fmtMm(0.016), "16 mm", "fmtMm(0.016)");
  expectEq(fmtRes(0.0001234), "0.0001 K/W", "fmtRes(0.0001234)");
  expectEq(fmtDeltaP(15000), "15 kPa", "fmtDeltaP(15000)");
  expectEq(fmtDeltaP(-15000), "-15 kPa", "fmtDeltaP(-15000)");

  // ---- fmtQ(): W/kW boundary switch at |W| >= 10000 ----
  expectEq(fmtQ(9999), "9,999 W", "fmtQ(9999) below boundary stays W");
  expectEq(fmtQ(10000), "10 kW", "fmtQ(10000) at boundary switches to kW");
  expectEq(fmtQ(-10000), "-10 kW", "fmtQ(-10000) negative at boundary");
  expectEq(fmtQ(-9999), "-9,999 W", "fmtQ(-9999) negative below boundary");
  expectEq(fmtQ(500), "500 W", "fmtQ(500) default digits 0");
  expectEq(fmtQ(500.5), "501 W", "fmtQ(500.5) rounds at digits 0");

  // ---- jsNumberString: Number.prototype.toString() mirror (N6 Inspector NumberField) ----
  // ECMAScript decimal/exponent placement (units.cpp comment): plain decimal for
  // 1e-6 <= |v| < 1e21, "d.ddde±n" otherwise; -0 prints "0". Boundaries: n = -6, -5, 21, 22.
  expectEq(jsNumberString(0.05), "0.05", "jsNumberString(0.05)");
  expectEq(jsNumberString(1500), "1500", "jsNumberString(1500)");
  expectEq(jsNumberString(0.145), "0.145", "jsNumberString(0.145)");
  expectEq(jsNumberString(0.0001), "0.0001", "jsNumberString(0.0001) n=-3");
  expectEq(jsNumberString(0.00001), "0.00001", "jsNumberString(0.00001) n=-4");
  expectEq(jsNumberString(0.000001), "0.000001", "jsNumberString(1e-6) n=-5 plain");
  expectEq(jsNumberString(1e-7), "1e-7", "jsNumberString(1e-7) n=-6 -> exponential");
  expectEq(jsNumberString(1.5e-7), "1.5e-7", "jsNumberString(1.5e-7)");
  expectEq(jsNumberString(1e20), "100000000000000000000", "jsNumberString(1e20) n=21 plain");
  expectEq(jsNumberString(1e21), "1e+21", "jsNumberString(1e21) n=22 -> exponential");
  expectEq(jsNumberString(-0.0), "0", "jsNumberString(-0) -> \"0\"");
  expectEq(jsNumberString(0.0), "0", "jsNumberString(+0) -> \"0\"");

  // ---- jsRoundTo: Math.round(v*10^d)/10^d on the EXACT double (half toward +Infinity) ----
  check(jsRoundTo(0.49999999999999994, 0) == 0.0,
        "jsRoundTo(0.4999...94,0) == 0 (V8 Math.round, not FP x+0.5)");
  check(jsRoundTo(2.5, 0) == 3.0, "jsRoundTo(2.5,0) == 3");
  check(jsRoundTo(-2.5, 0) == -2.0, "jsRoundTo(-2.5,0) == -2 (half toward +Infinity)");
  // 1.005*100 == 100.49999999999999 in IEEE-754 (< 100.5): rounds DOWN to 1.00, NOT 1.01.
  check(jsRoundTo(1.005, 2) == 1.0, "jsRoundTo(1.005,2) == 1 (exact-binary trap)");

  return exitCode();
}
