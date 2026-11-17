// cryo/app/csv_format.hpp implementation — see the header for the contract.
#include "cryo/app/csv_format.hpp"

#include <cmath>
#include <cstdio>

namespace cryo::app {

std::string csvField(const std::string& s) {
  if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
  std::string out = "\"";
  for (char c : s) {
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
    for (char c : kv.second) out.push_back(c == '\r' || c == '\n' ? ' ' : c);
    out += "\n";
  }
  return out;
}

}  // namespace cryo::app
