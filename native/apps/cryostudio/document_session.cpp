// ============================================================================================
// document_session.cpp — see document_session.hpp for the policy.
// ============================================================================================
#include "document_session.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "cryo/app/project_file_io.hpp"

#ifdef _WIN32
#include <windows.h>
#ifdef DocumentEvent
#undef DocumentEvent
#endif
#endif

namespace cryostudio {

namespace {

constexpr std::size_t kRecentFileLimit = 10;

std::filesystem::path pathFromUtf8(const std::string& path) {
  return std::filesystem::path(std::u8string(path.begin(), path.end()));
}

std::string pathToUtf8(const std::filesystem::path& path) {
  const auto utf8 = path.u8string();
  return std::string(utf8.begin(), utf8.end());
}

std::optional<std::string> normalizedRecentPath(const std::string& value) {
  if (value.find('\0') != std::string::npos) return std::nullopt;
  try {
    const auto native = pathFromUtf8(value);
    if (native.is_absolute()) return pathToUtf8(native.lexically_normal().make_preferred());
  } catch (const std::filesystem::filesystem_error&) {
    // A malformed stored path cannot block opening the application.
  }
  return std::nullopt;
}

bool sameRecentPath(const std::string& first, const std::string& second) {
#ifdef _WIN32
  const auto firstPath = pathFromUtf8(first);
  const auto secondPath = pathFromUtf8(second);
  return CompareStringOrdinal(firstPath.c_str(), -1, secondPath.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
  return first == second;
#endif
}

// `path` is taken by value: callers may pass a reference into `paths` itself, and erase_if moves
// the elements the predicate compares against.
void eraseRecentPath(std::vector<std::string>& paths, std::string path) {
  std::erase_if(paths, [&](const std::string& entry) { return sameRecentPath(entry, path); });
}

// A recent.json larger than this is treated as unparseable rather than read into memory.
constexpr std::uintmax_t kRecentFileMaxBytes = 8u * 1024u * 1024u;
constexpr std::string_view kReplacementChar = "\xEF\xBF\xBD";  // U+FFFD

// Length of the well-formed UTF-8 sequence at the start of `text` (RFC 3629: no overlongs, no
// surrogates, nothing above U+10FFFF), or 0 when the first byte does not start one.
std::size_t utf8SequenceLength(std::string_view text) {
  const auto at = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
  const auto cont = [&](std::size_t i) { return i < text.size() && (at(i) & 0xC0) == 0x80; };
  const unsigned lead = at(0);
  if (lead < 0x80) return 1;
  if (lead >= 0xC2 && lead <= 0xDF) return cont(1) ? 2 : 0;
  if (lead >= 0xE0 && lead <= 0xEF) {
    if (!cont(1) || !cont(2)) return 0;
    if (lead == 0xE0 && at(1) < 0xA0) return 0;
    if (lead == 0xED && at(1) > 0x9F) return 0;
    return 3;
  }
  if (lead >= 0xF0 && lead <= 0xF4) {
    if (!cont(1) || !cont(2) || !cont(3)) return 0;
    if (lead == 0xF0 && at(1) < 0x90) return 0;
    if (lead == 0xF4 && at(1) > 0x8F) return 0;
    return 4;
  }
  return 0;
}

// The JSON parser rejects a whole document for one invalid UTF-8 byte. Replace each such byte with
// U+FFFD first, so the valid entries survive; an entry that then contains U+FFFD is dropped.
std::string replaceInvalidUtf8(const std::string& bytes) {
  std::string out;
  out.reserve(bytes.size());
  const std::string_view view(bytes);
  for (std::size_t i = 0; i < view.size();) {
    const std::size_t length = utf8SequenceLength(view.substr(i));
    if (length == 0) {
      out += kReplacementChar;
      ++i;
    } else {
      out.append(view.substr(i, length));
      i += length;
    }
  }
  return out;
}

std::optional<std::string> currentPathOf(const DocumentPorts& ports) {
  return ports.currentPath ? ports.currentPath() : std::nullopt;
}

void report(const DocumentPorts& ports, const std::string& error, const char* fallback) {
  if (ports.reportError) ports.reportError(error.empty() ? std::string(fallback) : error);
}

}  // namespace

std::filesystem::path resolveStateDirectory(const std::string& overridePath, bool frameLimited) {
  if (!overridePath.empty()) return pathFromUtf8(overridePath);
  if (frameLimited) return {};
#ifdef _WIN32
  if (const wchar_t* appdata = _wgetenv(L"APPDATA"); appdata && *appdata) {
    return std::filesystem::path(appdata) / "CryoStudio";
  }
#else
  // The XDG Base Directory specification says a relative XDG_STATE_HOME is invalid and ignored.
  // A relative HOME would make the folder depend on the working directory, so it is no base either.
  if (const char* xdg = std::getenv("XDG_STATE_HOME"); xdg && *xdg) {
    const std::filesystem::path base(xdg);
    if (base.is_absolute()) return base / "CryoStudio";
  }
  if (const char* home = std::getenv("HOME"); home && *home) {
    const std::filesystem::path base(home);
    if (base.is_absolute()) return base / ".local" / "state" / "CryoStudio";
  }
#endif
  return {};
}

void RecentFiles::load(const std::filesystem::path& stateDirectory) {
  paths_.clear();
  file_.clear();
  keepFile_ = false;
  if (stateDirectory.empty()) return;
  file_ = stateDirectory / "recent.json";
  try {
    // Open only a regular file: opening a directory succeeds and then throws on the first read,
    // and opening a FIFO blocks. Anything else at this path is left alone (see persist()).
    std::error_code statusError;
    const auto type = std::filesystem::status(file_, statusError).type();
    if (type == std::filesystem::file_type::not_found) return;
    if (type != std::filesystem::file_type::regular) {
      keepFile_ = true;
      return;
    }
    std::error_code sizeError;
    const auto size = std::filesystem::file_size(file_, sizeError);
    if (!sizeError && size > kRecentFileMaxBytes) return;  // not something this app wrote
    std::ifstream input(file_, std::ios::binary);
    if (!input) {
      keepFile_ = true;  // exists but cannot be read: do not replace what we could not look at
      return;
    }
    const std::string bytes((std::istreambuf_iterator<char>(input)),
                            std::istreambuf_iterator<char>());
    if (input.bad()) {
      keepFile_ = true;
      return;
    }
    const std::string cleaned = replaceInvalidUtf8(bytes);
    const bool repaired = cleaned != bytes;
    const auto saved = nlohmann::json::parse(cleaned, nullptr, false);
    if (!saved.is_array()) return;

    for (const auto& item : saved) {
      if (!item.is_string()) continue;
      const auto& text = item.get_ref<const std::string&>();
      // Only a repaired file loses its U+FFFD entries; a genuine U+FFFD in valid UTF-8 round-trips.
      if (repaired && text.find(kReplacementChar) != std::string::npos) continue;
      auto normalized = normalizedRecentPath(text);
      if (normalized && std::ranges::none_of(paths_, [&](const std::string& entry) {
            return sameRecentPath(entry, *normalized);
          })) {
        paths_.push_back(std::move(*normalized));
        if (paths_.size() == kRecentFileLimit) break;
      }
    }
  } catch (...) {
    // Auxiliary state never stops the app: keep what was read before the failure.
    keepFile_ = true;
  }
}

bool RecentFiles::record(const std::string& path, std::string& error) {
  error.clear();
  if (file_.empty()) return true;
  try {
    auto normalized = normalizedRecentPath(path);
    if (!normalized) {
      error = "expected a valid absolute document path";
      return false;
    }
    // Validate before changing the list, so one unrepresentable path cannot poison later writes.
    (void)nlohmann::json(*normalized).dump();
    eraseRecentPath(paths_, *normalized);
    paths_.insert(paths_.begin(), std::move(*normalized));
    if (paths_.size() > kRecentFileLimit) paths_.pop_back();
    return persist(error);
  } catch (const std::exception& exception) {
    error = exception.what();
    return false;
  }
}

bool RecentFiles::targetMissing(const std::string& path) {
  try {
    std::error_code statusError;
    return std::filesystem::status(pathFromUtf8(path), statusError).type() ==
           std::filesystem::file_type::not_found;
  } catch (const std::exception&) {
    return false;
  }
}

bool RecentFiles::removeMissing(const std::string& path, std::string& error) {
  error.clear();
  if (paths_.empty()) return true;
  try {
    if (!targetMissing(path)) return true;
    const auto before = paths_.size();
    eraseRecentPath(paths_, path);
    return paths_.size() == before || persist(error);
  } catch (const std::exception& exception) {
    error = exception.what();
    return false;
  }
}

bool RecentFiles::persist(std::string& error) const {
  if (keepFile_) return true;  // the list lives in memory for this session
  // Write only when the path is absent or a regular file. A directory, FIFO or other object at
  // recent.json is left alone, and is not an error worth a dialog on every record.
  std::error_code statusError;
  const auto type = std::filesystem::status(file_, statusError).type();
  if (type != std::filesystem::file_type::not_found &&
      type != std::filesystem::file_type::regular) {
    return true;
  }
  std::error_code directoryError;
  const bool created = std::filesystem::create_directories(file_.parent_path(), directoryError);
  if (directoryError) {
    error = directoryError.message();
    return false;
  }
#ifndef _WIN32
  // The recent paths reveal file names: a folder this app creates is private to its owner.
  if (created) {
    std::error_code permissionError;
    std::filesystem::permissions(file_.parent_path(), std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::replace, permissionError);
  }
#else
  (void)created;
#endif
  const auto bytes = nlohmann::json(paths_).dump(2);
  return cryo::app::writeProjectFileAtomic(pathToUtf8(file_), bytes + '\n', error);
}

bool DocumentSession::requestOpenRecent(std::string path, RecentFiles& recent,
                                        const DocumentPorts& ports) {
  if (pending_.has_value()) return false;
  if (RecentFiles::targetMissing(path)) {
    // A stale entry is reported and dropped now, before the save prompt and before any
    // beforeDocumentReplace hook, so it can neither ask to save changes nor cancel a sweep.
    std::string message = "Cannot open " + path + ": the file no longer exists.";
    std::string recentError;
    if (!recent.removeMissing(path, recentError)) {
      message += "\nOpen Recent: cannot save recent.json: " + recentError;
    }
    report(ports, message, "Cannot open the recent file.");
    return false;
  }
  return request(PendingAction::OpenRecent, path);
}

bool DocumentSession::request(PendingAction action, std::string argument) {
  if (pending_.has_value()) return false;
  pending_ = PendingRequest{action, std::move(argument)};
  prompting_ = false;
  return true;
}

ActionOutcome DocumentSession::resolve(const DocumentPorts& ports) {
  if (!pending_.has_value() || prompting_) return ActionOutcome::Idle;
  if (ports.modified && ports.modified()) {
    prompting_ = true;
    return ActionOutcome::Prompted;
  }
  return run(ports);
}

ActionOutcome DocumentSession::answer(PromptChoice choice, const DocumentPorts& ports) {
  if (!pending_.has_value() || !prompting_) return ActionOutcome::Idle;
  prompting_ = false;
  switch (choice) {
    case PromptChoice::Cancel:
      pending_.reset();
      return ActionOutcome::Cancelled;
    case PromptChoice::DontSave:
      return run(ports);
    case PromptChoice::Save:
      if (save(SaveMode::Save, ports) != SaveOutcome::Saved) {
        pending_.reset();
        return ActionOutcome::Cancelled;
      }
      return run(ports);
  }
  pending_.reset();
  return ActionOutcome::Cancelled;
}

SaveOutcome DocumentSession::save(SaveMode mode, const DocumentPorts& ports) {
  const std::optional<std::string> previous = currentPathOf(ports);
  std::optional<std::string> target = previous;
  if (mode == SaveMode::SaveAs || !target.has_value()) {
    target = ports.chooseSavePath ? ports.chooseSavePath(mode) : std::nullopt;
    if (!target.has_value()) return SaveOutcome::Cancelled;
  }
  std::string error;
  if (!ports.writeDesign || !ports.writeDesign(*target, error)) {
    report(ports, error, "design save failed");
    return SaveOutcome::Failed;
  }
  std::optional<std::string> saved = currentPathOf(ports);
  if (!saved.has_value()) saved = target;
  fire(afterDocumentSaved,
       DocumentEvent{mode == SaveMode::SaveAs ? DocumentEventKind::SaveAs : DocumentEventKind::Save,
                     previous, saved});
  return SaveOutcome::Saved;
}

ActionOutcome DocumentSession::run(const DocumentPorts& ports) {
  const PendingRequest request = *pending_;
  pending_.reset();
  prompting_ = false;

  const std::optional<DocumentEventKind> kind = documentEventKind(request.action);
  if (!kind.has_value()) {  // Close: no replace hook
    if (ports.approveClose) ports.approveClose();
    return ActionOutcome::Completed;
  }

  const std::optional<std::string> previous = currentPathOf(ports);
  std::optional<std::string> target;
  if (request.action == PendingAction::Open) {
    target = ports.chooseOpenPath ? ports.chooseOpenPath() : std::nullopt;
    if (!target.has_value()) return ActionOutcome::Cancelled;
  } else if (request.action == PendingAction::OpenRecent) {
    target = request.argument;
  }

  fire(beforeDocumentReplace, DocumentEvent{*kind, previous, target});
  std::string error;
  if (!ports.replaceDocument || !ports.replaceDocument(request, target, error)) {
    report(ports, error, "the design could not be replaced");
    return ActionOutcome::Failed;
  }
  fire(afterDocumentReplaced, DocumentEvent{*kind, previous, currentPathOf(ports)});
  return ActionOutcome::Completed;
}

void DocumentSession::fire(const std::vector<DocumentHook>& hooks,
                           const DocumentEvent& event) const {
  // Iterate a copy: a hook may register another hook in the same list while it runs (the new
  // hook runs from the next event on).
  const std::vector<DocumentHook> snapshot = hooks;
  for (const DocumentHook& hook : snapshot) {
    if (hook) hook(event);
  }
}

std::optional<DocumentEventKind> documentEventKind(PendingAction action) {
  switch (action) {
    case PendingAction::Open: return DocumentEventKind::Open;
    case PendingAction::OpenRecent: return DocumentEventKind::OpenRecent;
    case PendingAction::New: return DocumentEventKind::New;
    case PendingAction::LoadDemo: return DocumentEventKind::LoadDemo;
    case PendingAction::Recover: return DocumentEventKind::Recover;
    case PendingAction::Close: break;
  }
  return std::nullopt;
}

std::string documentDisplayName(const std::optional<std::string>& path) {
  if (!path.has_value() || path->empty()) return "Untitled";
  const std::string name = pathToUtf8(pathFromUtf8(*path).filename());
  if (name.empty()) return "Untitled";
  return name;
}

std::string formatWindowTitle(const std::optional<std::string>& documentPath, bool modified,
                              const std::optional<std::string>& recoveredFrom) {
  std::string title;
  if (documentPath.has_value() && !documentPath->empty()) {
    title = documentDisplayName(documentPath);
  } else if (recoveredFrom.has_value() && !recoveredFrom->empty()) {
    title = documentDisplayName(recoveredFrom) + " (recovered)";
  } else {
    title = "Untitled";
  }
  if (modified) title += '*';
  title += " - Cryo Studio";
  return title;
}

}  // namespace cryostudio
