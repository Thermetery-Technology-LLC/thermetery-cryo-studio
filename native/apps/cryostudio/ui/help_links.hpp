// ============================================================================================
// ui/help_links.hpp — the Help menu table and the About release line (E17 1D.2, spec 1D).
//
// Pure: no ImGui, no windowing, no process spawning. The table lists every Help item that opens
// something (label, the guide's file under <exe>/docs, the URL). resolveHelpTarget decides which of
// the two a click opens; win32_dialog's openExternal does the opening. Step 1D.3 ships the guides;
// until then no docs folder exists beside any exe and every target resolves to its URL, so 1D.3
// changes files, not code.
// ============================================================================================
#pragma once

#include <array>
#include <functional>
#include <optional>
#include <string>

namespace cryostudio::ui {

/// The GitHub repository every URL in the table lives under (docs/PLAN-v2.md:671).
inline constexpr const char* kRepoUrl = "https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio";

struct HelpLink {
  const char* label;      // the menu text; docs/user quotes these (spec 1D, "quoted-label rule")
  const char* localFile;  // file under <exeDir>/docs, or "" for an item with no local copy
  const char* url;        // always set; the fallback when localFile is empty or missing
};

/// The four Help items before About / Credits, in menu order: two guides, then two issue forms.
const std::array<HelpLink, 4>& helpLinks();

/// The path of the local copy (<exeDir>/docs/<localFile>, native separators) when `link` has a
/// localFile, `exeDir` is not empty and exists() says the file is there; otherwise the URL.
std::string resolveHelpTarget(const HelpLink& link, const std::string& exeDir,
                              const std::function<bool(const std::string&)>& exists);

/// "name" from <exeDir>/RELEASE.json (a UTF-8 BOM is tolerated), or nullopt when the file is
/// missing, unreadable, not a JSON object, or has no non-empty string "name".
std::optional<std::string> releaseName(const std::string& exeDir);

/// "Release: <identity>" plus " (<name>)" when a non-empty name is given. `identity` is
/// build_info::releaseLine(), passed through unchanged.
std::string aboutReleaseLine(const std::string& identity, const std::optional<std::string>& name);

}  // namespace cryostudio::ui
