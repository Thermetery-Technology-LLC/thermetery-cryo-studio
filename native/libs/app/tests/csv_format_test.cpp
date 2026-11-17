// ============================================================================================
// csv_format_test.cpp — E17 1C.2 test 4: the CSV field rules of cryo/app/csv_format.hpp.
// ============================================================================================
#include <limits>
#include <string>

#include "cryo/app/csv_format.hpp"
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
  // ---- csvField: only comma, quote, CR and LF fields are quoted; quotes are doubled ----
  expectEq(csvField("plain text"), "plain text", "field: plain text is not quoted");
  expectEq(csvField(""), "", "field: empty stays empty");
  expectEq(csvField("a,b"), "\"a,b\"", "field: comma is quoted");
  expectEq(csvField("say \"hi\""), "\"say \"\"hi\"\"\"", "field: quote is quoted and doubled");
  expectEq(csvField("line1\nline2"), "\"line1\nline2\"", "field: LF is quoted");
  expectEq(csvField("a\rb"), "\"a\rb\"", "field: CR is quoted");
  expectEq(csvField("die \"A\", left"), "\"die \"\"A\"\", left\"", "field: comma and quote");
  expectEq(csvField("tab\there;semi"), "tab\there;semi", "field: tab and semicolon are plain");

  // ---- csvNumber: %.17g, non-finite is empty ----
  expectEq(csvNumber(0.1), "0.10000000000000001", "number: 0.1 is %.17g");
  expectEq(csvNumber(1.0), "1", "number: 1");
  expectEq(csvNumber(-0.5), "-0.5", "number: -0.5");
  expectEq(csvNumber(std::numeric_limits<double>::quiet_NaN()), "", "number: NaN is empty");
  expectEq(csvNumber(std::numeric_limits<double>::infinity()), "", "number: +inf is empty");
  expectEq(csvNumber(-std::numeric_limits<double>::infinity()), "", "number: -inf is empty");

  // ---- the integer and boolean helpers ----
  expectEq(csvInt(0), "0", "int: 0");
  expectEq(csvInt(-12), "-12", "int: -12");
  expectEq(csvInt(9007199254740993LL), "9007199254740993", "int: beyond 2^53 stays exact");
  expectEq(csvBool(true), "true", "bool: true");
  expectEq(csvBool(false), "false", "bool: false");

  // ---- a two-line table with the BOM on and off ----
  const CsvStampLines stamp = {{"format", "cryostudio-export-1"}, {"table", "demo"}};
  const std::string body = "a,b\n1,2\n";
  const std::string withBom = writeStampLines(stamp, true) + body;
  const std::string noBom = writeStampLines(stamp, false) + body;
  expectEq(withBom, std::string("\xEF\xBB\xBF") + "# format: cryostudio-export-1\n# table: demo\n" + body,
           "table: bom true bytes");
  expectEq(noBom, "# format: cryostudio-export-1\n# table: demo\n" + body, "table: bom false bytes");
  check(withBom.size() > 3 && static_cast<unsigned char>(withBom[0]) == 0xEF &&
            static_cast<unsigned char>(withBom[1]) == 0xBB &&
            static_cast<unsigned char>(withBom[2]) == 0xBF,
        "table: bom true starts with EF BB BF");
  check(!noBom.empty() && noBom[0] == '#', "table: bom false starts with '#'");
  expectEq(writeStampLines(stamp), writeStampLines(stamp, true), "bom defaults to true");

  // ---- writeStampLines: '# key: value', LF endings, no CR ----
  const std::string two = writeStampLines({{"k1", "v1"}, {"k2", "v 2"}}, false);
  expectEq(two, "# k1: v1\n# k2: v 2\n", "stamp: two pairs");
  check(two.find('\r') == std::string::npos, "stamp: LF only");
  expectEq(writeStampLines({{"k", "a\r\nb"}}, false), "# k: a  b\n",
           "stamp: a newline in a value cannot break the line");
  expectEq(writeStampLines({}, false), "", "stamp: no pairs, no bom is empty");

  return exitCode();
}
