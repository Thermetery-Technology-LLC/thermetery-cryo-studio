// ============================================================================================
// bath_string_parity_test.cpp — E7δ bath UI string-parity gate, NATIVE half (ui F2 / regress#8).
//
// Reads the SHARED manifest (src/ui/platelab/bathStringParity.json — the same file the web
// bathStringParity.test.ts reads) and asserts every mirrored bath string is present, byte-
// identical, in the native ImGui Plate-Lab UI sources (.cpp twins). A one-sided edit to any
// mirrored string makes that engine's source stop containing the manifest entry, so that side's
// gate fails until the manifest AND the other engine are updated too — the scratchpad Python
// cross-check the δ deviation recorded is now an in-tree gate on both sides.
//
// Normalization mirrors the web gate: collapse ASCII whitespace runs to a single space and remove
// adjacent-literal concatenation joins (' + ' / " + " / " "), so C++ literal splits and JSX line-
// wraps are format-agnostic. Special chars (U+2248, U+2212, U+00B0, U+2014) are raw UTF-8.
//
// Paths arrive via the CRYO_BATH_STRING_MANIFEST + CRYO_NATIVE_UI_DIR env vars (the
// CRYO_VALIDATION_DIR convention), set by the ctest registration.
// ============================================================================================
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

std::string readFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    std::fprintf(stderr, "FAIL: cannot open %s\n", path.c_str());
    ++failures;
    return {};
  }
  std::ostringstream stream;
  stream << file.rdbuf();
  return stream.str();
}

std::string collapseWhitespace(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  bool inWs = false;
  for (char c : s) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!inWs) out.push_back(' ');
      inWs = true;
    } else {
      out.push_back(c);
      inWs = false;
    }
  }
  return out;
}

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
  if (from.empty()) return s;
  std::size_t pos = 0;
  while ((pos = s.find(from, pos)) != std::string::npos) {
    s.replace(pos, from.size(), to);
    pos += to.size();
  }
  return s;
}

// Shared normalization: collapse whitespace + strip adjacent-literal concatenation joins.
std::string normalize(std::string s) {
  s = collapseWhitespace(s);
  s = replaceAll(s, "' + '", "");
  s = replaceAll(s, "\" + \"", "");
  s = replaceAll(s, "\" \"", "");
  return s;
}

const char* envOrEmpty(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

}  // namespace

int main() {
  const std::string manifestPath = envOrEmpty("CRYO_BATH_STRING_MANIFEST");
  const std::string uiDir = envOrEmpty("CRYO_NATIVE_UI_DIR");
  check(!manifestPath.empty(), "CRYO_BATH_STRING_MANIFEST env set");
  check(!uiDir.empty(), "CRYO_NATIVE_UI_DIR env set");
  if (manifestPath.empty() || uiDir.empty()) return 1;

  const std::string manifestText = readFile(manifestPath);
  if (manifestText.empty()) return 1;
  const nlohmann::json manifest = nlohmann::json::parse(manifestText, nullptr, false);
  check(!manifest.is_discarded(), "manifest parses as JSON");
  if (manifest.is_discarded()) return 1;

  // Build the normalized native haystack from every listed .cpp twin.
  std::string haystackRaw;
  for (const auto& src : manifest.at("nativeSources")) {
    haystackRaw += readFile(uiDir + "/" + src.get<std::string>());
    haystackRaw += "\n";
  }
  const std::string haystack = normalize(haystackRaw);

  const auto& strings = manifest.at("strings");
  check(strings.size() >= 20, "manifest lists the mirrored bath strings");
  for (const auto& entry : strings) {
    const std::string needle = collapseWhitespace(entry.get<std::string>());
    check(haystack.find(needle) != std::string::npos,
          "native UI sources contain manifest bath string (one-sided edit?): " + needle);
  }

  if (failures == 0) std::printf("bath_string_parity: OK (%zu strings)\n", strings.size());
  return failures == 0 ? 0 : 1;
}
