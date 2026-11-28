// ============================================================================================
// ui/help_links.cpp — see help_links.hpp.
// ============================================================================================
#include "ui/help_links.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>

#include <nlohmann/json.hpp>

namespace cryostudio::ui {
namespace {

#ifdef _WIN32
constexpr char kSep = '\\';
#else
constexpr char kSep = '/';
#endif

// Doc targets are the blob/main pages (open question 2 of spec 1D, decided provisionally by E17 [F] ruling 40:
// main, as built; a release-tag target would need only the URL strings here).
#define CRYO_REPO "https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio"
const std::array<HelpLink, 4> kLinks = {{
    {"Getting started guide", "getting-started.md", CRYO_REPO "/blob/main/docs/user/getting-started.md"},
    {"Exporting from SolidWorks", "solidworks-export.md", CRYO_REPO "/blob/main/docs/user/solidworks-export.md"},
    {"Report a usability problem\xE2\x80\xA6", "", CRYO_REPO "/issues/new?template=usability-report.yml"},
    {"I went back to SolidWorks or ANSYS\xE2\x80\xA6", "",
     CRYO_REPO "/issues/new?template=went-back-to-solidworks-ansys.yml"},
}};
#undef CRYO_REPO

}  // namespace

const std::array<HelpLink, 4>& helpLinks() { return kLinks; }

std::string resolveHelpTarget(const HelpLink& link, const std::string& exeDir,
                              const std::function<bool(const std::string&)>& exists) {
  const std::string local = link.localFile ? link.localFile : "";
  if (!local.empty() && !exeDir.empty() && exists) {
    std::string path = exeDir;
    if (path.back() != '/' && path.back() != '\\') path.push_back(kSep);
    path += "docs";
    path.push_back(kSep);
    path += local;
    if (exists(path)) return path;
  }
  return link.url;
}

std::optional<std::string> releaseName(const std::string& exeDir) {
  if (exeDir.empty()) return std::nullopt;
  std::string path = exeDir;
  if (path.back() != '/' && path.back() != '\\') path.push_back(kSep);
  path += "RELEASE.json";
  // UTF-8 bytes to a path without the ANSI code page (the Windows narrow-path trap).
  const std::filesystem::path fsPath{std::u8string(path.begin(), path.end())};
  std::ifstream in(fsPath, std::ios::binary);
  if (!in) return std::nullopt;
  constexpr std::size_t kMaxBytes = 1u << 20;  // a RELEASE.json is a few hundred bytes
  std::string text;
  text.resize(kMaxBytes + 1);
  in.read(text.data(), static_cast<std::streamsize>(text.size()));
  text.resize(static_cast<std::size_t>(in.gcount()));
  if (text.size() > kMaxBytes) return std::nullopt;
  if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);  // PowerShell 5.1 Out-File
  const nlohmann::json doc = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
  if (!doc.is_object()) return std::nullopt;
  const auto it = doc.find("name");
  if (it == doc.end() || !it->is_string()) return std::nullopt;
  std::string name = it->get<std::string>();
  if (name.empty()) return std::nullopt;
  // The name goes to the About line and the clipboard: one line of text, never a megabyte. A
  // newline or an embedded NUL would split or cut it, and ImGui draws it every frame.
  constexpr std::size_t kMaxNameBytes = 200;
  if (name.size() > kMaxNameBytes) return std::nullopt;
  for (const char ch : name) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c < 0x20 || c == 0x7F) return std::nullopt;  // C0 controls (newline, NUL, tab) and DEL
  }
  return name;
}

std::string aboutReleaseLine(const std::string& identity, const std::optional<std::string>& name) {
  std::string line = "Release: " + identity;
  if (name && !name->empty()) line += " (" + *name + ")";
  return line;
}

}  // namespace cryostudio::ui
