// cryo/app/csv_format.hpp implementation — see the header for the contract.
#include "cryo/app/csv_format.hpp"

#include <cmath>
#include <cstdio>

namespace cryo::app {

namespace {
/// The characters a spreadsheet reads as the start of a formula (E17 1C.7, X1).
bool startsLikeFormula(const std::string& s, std::size_t at) {
  if (at >= s.size()) return false;
  const char c = s[at];
  return c == '=' || c == '+' || c == '-' || c == '@' || c == '\t' || c == '\r';
}
}  // namespace

std::string csvField(const std::string& s) {
  // A text cell that starts like a formula is written as text: a leading single quote, then the
  // RFC 4180 rule on the result. Numbers never come here (csvNumber and csvInt output is written
  // as it is), so a negative number keeps its sign.
  const std::string text = startsLikeFormula(s, 0) ? "'" + s : s;
  if (text.find_first_of(",\"\r\n") == std::string::npos) return text;
  std::string out = "\"";
  for (char c : text) {
    if (c == '"') out += "\"\"";
    else out.push_back(c);
  }
  out += "\"";
  return out;
}

std::string csvNumber(double v) {
  if (!std::isfinite(v)) return std::string();
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return std::string(buf);
}

std::string csvInt(long long v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%lld", v);
  return std::string(buf);
}

std::string csvBool(bool v) { return v ? "true" : "false"; }

std::string writeStampLines(const CsvStampLines& lines, bool bom) {
  std::string out;
  if (bom) out += "\xEF\xBB\xBF";
  for (const auto& kv : lines) {
    out += "# ";
    out += kv.first;
    out += ": ";
    // A comma inside a value splits the line into cells in a spreadsheet; a piece after a comma
    // that starts like a formula, or with a double quote (a spreadsheet would read it as a quoted
    // field and evaluate a formula inside it), gets the leading quote csvField gives a text
    // cell. A CR or LF
    // is a space first, so the line stays one line.
    const std::string& v = kv.second;
    for (std::size_t i = 0; i < v.size(); ++i) {
      const char c = v[i];
      out.push_back(c == '\r' || c == '\n' ? ' ' : c);
      if (c == ',' && i + 1 < v.size() && v[i + 1] != '\r' &&
          (v[i + 1] == '"' || startsLikeFormula(v, i + 1)))
        out.push_back('\'');
    }
    out += "\n";
  }
  return out;
}

}  // namespace cryo::app
