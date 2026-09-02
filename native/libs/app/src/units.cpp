// ============================================================================================
// units.cpp — 1:1 transliteration of src/ui/units.ts (conversions are inline in units.hpp;
// this file ports the `nf`/`fmt` formatter and the labeled fmtX wrappers).
//
// fmt() must match Intl.NumberFormat('en-US', {maximumFractionDigits, minimumFractionDigits:0})
// exactly, including on the classic FP-rounding traps (0.145 at 2 digits -> "0.15" even though
// the EXACT binary value of 0.145 is 0.14499999999999999001..., i.e. slightly below half).
// ECMA-402 rounds the number's shortest round-trip decimal representation (the same digit
// string `Number.prototype.toString()` would produce), not the exact binary value — so we
// derive that shortest digit string ourselves (std::to_chars, scientific, no precision spec
// -> shortest round-trip mantissa, bit-for-bit the same algorithm V8 uses) and then round
// THAT decimal digit string with half-away-from-zero (halfExpand). Using printf/to_chars
// fixed-precision rounding here would be wrong: that rounds the exact binary value with
// round-half-to-even (e.g. 0.145 -> "0.14"), which disagrees with Intl on exact ties and near
// ties alike.
// ============================================================================================
#include "cryo/app/units.hpp"

#include <cassert>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>

namespace cryo::app {

namespace {

// Shortest round-trip decimal digits of |v| (v finite, v > 0), as a plain digit string, plus
// the decimal exponent such that the value equals 0.<digits> * 10^exp10 (i.e. exp10 is the
// number of digits before the decimal point when digits is left-aligned at the top).
struct Decimal {
  std::string digits;  ///< no sign, no leading/trailing zeros beyond what to_chars emits
  int exp10;            ///< value = 0.digits * 10^exp10
};

Decimal shortestDecimal(double absV) {
  char buf[64];
  auto res = std::to_chars(buf, buf + sizeof(buf), absV, std::chars_format::scientific);
  const std::string s(buf, res.ptr);

  // Parse "D[.DDD]e[+-]EE".
  const size_t ePos = s.find('e');
  std::string mantissa = s.substr(0, ePos);
  const int exp = std::stoi(s.substr(ePos + 1));

  std::string digits;
  digits.reserve(mantissa.size());
  for (char c : mantissa) {
    if (c != '.') digits.push_back(c);
  }
  // mantissa is "D" or "D.DDD" with exactly one digit before the point, i.e. value =
  // digits (as 0.digits) * 10^(exp+1).
  return Decimal{digits, exp + 1};
}

// Round `dec` to `digits` fractional decimal places using half-away-from-zero, returning the
// resulting digit string and its decimal exponent in the same 0.digits * 10^exp10 convention
// (digits may now be empty, representing zero).
Decimal roundDecimal(const Decimal& dec, int digits) {
  // Position (0-based, from the start of `digits`) of the first digit to DROP.
  const int keep = dec.exp10 + digits;
  if (keep >= static_cast<int>(dec.digits.size())) {
    // Nothing to round away; already exact at this precision (or fewer significant digits).
    return dec;
  }
  if (keep < 0) {
    // Rounds entirely to zero.
    return Decimal{"", 0};
  }

  std::string kept = dec.digits.substr(0, static_cast<size_t>(keep));
  const char firstDropped = dec.digits[static_cast<size_t>(keep)];
  const bool roundUp = firstDropped >= '5';

  if (!roundUp) {
    return Decimal{kept, dec.exp10};
  }

  // Propagate a +1 carry from the last kept digit (or from an empty `kept`, i.e. all digits
  // dropped: 0.0XXX rounding up to 1 at the front).
  int i = static_cast<int>(kept.size()) - 1;
  bool carry = true;
  while (i >= 0 && carry) {
    if (kept[static_cast<size_t>(i)] == '9') {
      kept[static_cast<size_t>(i)] = '0';
    } else {
      kept[static_cast<size_t>(i)] += 1;
      carry = false;
    }
    --i;
  }
  int exp10 = dec.exp10;
  if (carry) {
    // All kept digits were '9' (or kept was empty): prepend a leading '1' and bump the
    // exponent (0.999.. -> 1.00.. * 10^(exp10+1)).
    kept.insert(kept.begin(), '1');
    ++exp10;
  }
  return Decimal{kept, exp10};
}

// Insert US thousands separators into a plain (unsigned) integer digit string.
std::string groupInteger(const std::string& intDigits) {
  if (intDigits.size() <= 3) return intDigits.empty() ? "0" : intDigits;
  std::string out;
  const int n = static_cast<int>(intDigits.size());
  const int firstGroup = n % 3 == 0 ? 3 : n % 3;
  out.append(intDigits, 0, static_cast<size_t>(firstGroup));
  for (int pos = firstGroup; pos < n; pos += 3) {
    out.push_back(',');
    out.append(intDigits, static_cast<size_t>(pos), 3);
  }
  return out;
}

}  // namespace

// units.ts:22-26 (nf/fmt)
std::string fmt(double v, int digits) {
  if (!std::isfinite(v)) return "—";  // '—'

  const bool negative = std::signbit(v);
  const double absV = negative ? -v : v;

  Decimal dec = absV > 0 ? shortestDecimal(absV) : Decimal{"", 0};
  dec = roundDecimal(dec, digits);

  // Split dec.digits at dec.exp10 into integer / fraction parts (0.digits * 10^exp10).
  std::string intPart;
  std::string fracPart;
  if (dec.digits.empty()) {
    intPart = "0";
  } else if (dec.exp10 <= 0) {
    intPart = "0";
    fracPart.assign(static_cast<size_t>(-dec.exp10), '0');
    fracPart += dec.digits;
  } else if (static_cast<size_t>(dec.exp10) >= dec.digits.size()) {
    intPart = dec.digits;
    intPart.append(static_cast<size_t>(dec.exp10) - dec.digits.size(), '0');
  } else {
    intPart = dec.digits.substr(0, static_cast<size_t>(dec.exp10));
    fracPart = dec.digits.substr(static_cast<size_t>(dec.exp10));
  }

  // minimumFractionDigits: 0 -> strip trailing fraction zeros entirely (never pad).
  while (!fracPart.empty() && fracPart.back() == '0') fracPart.pop_back();

  std::string out;
  if (negative) out.push_back('-');
  out += groupInteger(intPart);
  if (!fracPart.empty()) {
    out.push_back('.');
    out += fracPart;
  }
  return out;
}

// units.ts:28
std::string fmtT(double K, int digits) { return fmt(toC(K), digits) + " °C"; }
// units.ts:29
std::string fmtP(double Pa, int digits) { return fmt(toBar(Pa), digits) + " bar"; }
// units.ts:30-31
std::string fmtQ(double W, int digits) {
  return std::abs(W) >= 10000 ? fmt(W / 1000, 2) + " kW" : fmt(W, digits) + " W";
}
// units.ts:32
std::string fmtH(double Jkg, int digits) { return fmt(toKJkg(Jkg), digits) + " kJ/kg"; }
// units.ts:33
std::string fmtMdot(double kgs, int digits) { return fmt(toGs(kgs), digits) + " g/s"; }
// units.ts:34
std::string fmtUA(double WK, int digits) { return fmt(WK, digits) + " W/K"; }
// units.ts:35
std::string fmtCOP(double v, int digits) { return fmt(v, digits); }
// units.ts:36
std::string fmtK(double K, int digits) { return fmt(K, digits) + " K"; }
// units.ts:37
std::string fmtMm(double m, int digits) { return fmt(toMm(m), digits) + " mm"; }
// units.ts:38
std::string fmtRes(double KW, int digits) { return fmt(KW, digits) + " K/W"; }
// units.ts:40
std::string fmtDeltaP(double Pa, int digits) { return fmt(toKPa(Pa), digits) + " kPa"; }

// E7δ bath readouts (mirror src/ui/units.ts).
std::string fmtBoiloff(double Lh, int digits) { return fmt(Lh, digits) + " L/h"; }

std::string fmtTimeToDry(double s) {
  if (!std::isfinite(s)) return "—";
  if (s >= 3600) return fmt(s / 3600.0, 1) + " h";
  if (s >= 60) return fmt(s / 60.0, 1) + " min";
  return fmt(s, 0) + " s";
}

std::string fmtChfRatio(double ratio, int digits) { return fmt(ratio, digits); }

// Number.prototype.toFixed(digits) (ES2024 21.1.3.3). Rounds the EXACT binary value
// half-away-from-zero on magnitude, unlike printf's half-even tie rule, and KEEPS trailing
// fraction zeros — the opposite of fmt()'s Intl contract, which is why this cannot be expressed
// in terms of it. Strategy: expand to digits+20 places (enough to see whether the discarded tail
// is an exact half), and take printf's own rounding whenever it is NOT a tie; on a tie, truncate
// and increment the last kept digit by hand.
//
// (E12β: promoted here from number_field_model.cpp's anonymous namespace — the jet-CHF ceiling
// strings must be byte-equal to the web's `.toFixed(2)`, and a second copy of this algorithm is
// exactly the drift the single-source discipline exists to prevent.)
std::string jsToFixed(double value, int digits) {
  assert(digits >= 0 && digits <= 100);
  if (std::fabs(value) >= 1e21) return jsNumberString(value);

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

// Inspector.tsx:26-29 (roundTo). JS Math.round is ⌊x+½⌋ on the exact value — computing
// floor(x + 0.5) in doubles would round 0.49999999999999994 UP (x+0.5 == 1.0 exactly in FP),
// where V8 returns 0; comparing the fractional part against 0.5 avoids that FP carry.
double jsRoundTo(double v, int digits) {
  if (!std::isfinite(v)) return v;
  const double f = std::pow(10.0, digits);
  const double x = v * f;
  const double fl = std::floor(x);
  const double rounded = (x - fl >= 0.5) ? fl + 1 : fl;
  return rounded / f;
}

// ECMAScript Number::toString(x, 10) for finite x (ES2024 6.1.6.1.20): with s the shortest
// round-trip digit string (k digits) and n the decimal exponent (value = 0.s * 10^n):
//   k <= n <= 21 : s zero-padded to n integer digits          ("1230000")
//   0 < n <= 21  : point inserted n digits in                  ("12.3")
//   -6 < n <= 0  : "0." + (-n zeros) + s                       ("0.00123")
//   otherwise    : exponential d[.ddd]e±(n-1)                  ("1.23e-7", "1.23e+21")
std::string jsNumberString(double v) {
  const bool negative = std::signbit(v) && v != 0;  // -0 prints "0"
  const double absV = negative ? -v : v;
  if (absV == 0) return "0";

  const Decimal dec = shortestDecimal(absV);
  const std::string& s = dec.digits;
  const int k = static_cast<int>(s.size());
  const int n = dec.exp10;

  std::string out;
  if (negative) out.push_back('-');
  if (k <= n && n <= 21) {
    out += s;
    out.append(static_cast<size_t>(n - k), '0');
  } else if (0 < n && n <= 21) {
    out.append(s, 0, static_cast<size_t>(n));
    out.push_back('.');
    out.append(s, static_cast<size_t>(n), std::string::npos);
  } else if (-6 < n && n <= 0) {
    out += "0.";
    out.append(static_cast<size_t>(-n), '0');
    out += s;
  } else {
    out += s.substr(0, 1);
    if (k > 1) {
      out.push_back('.');
      out.append(s, 1, std::string::npos);
    }
    out.push_back('e');
    out.push_back(n - 1 >= 0 ? '+' : '-');
    out += std::to_string(std::abs(n - 1));
  }
  return out;
}

}  // namespace cryo::app
