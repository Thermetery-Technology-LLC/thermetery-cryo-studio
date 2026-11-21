// ============================================================================================
// document_session.cpp — see document_session.hpp for the policy.
// ============================================================================================
#include "document_session.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <fstream>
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

void eraseRecentPath(std::vector<std::string>& paths, const std::string& path) {
  std::erase_if(paths, [&](const std::string& entry) { return sameRecentPath(entry, path); });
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
  if (const char* xdg = std::getenv("XDG_STATE_HOME"); xdg && *xdg) {
    return std::filesystem::path(xdg) / "CryoStudio";
  }
  if (const char* home = std::getenv("HOME"); home && *home) {
    return std::filesystem::path(home) / ".local" / "state" / "CryoStudio";
  }
#endif
  return {};
}

void RecentFiles::load(const std::filesystem::path& stateDirectory) {
  paths_.clear();
  file_.clear();
  if (stateDirectory.empty()) return;
  file_ = stateDirectory / "recent.json";
  std::ifstream input(file_, std::ios::binary);
  if (!input) return;
  const auto saved = nlohmann::json::parse(input, nullptr, false);
  if (!saved.is_array()) return;

  for (const auto& item : saved) {
    if (!item.is_string()) continue;
    auto normalized = normalizedRecentPath(item.get_ref<const std::string&>());
    if (normalized && std::ranges::none_of(paths_, [&](const std::string& entry) {
          return sameRecentPath(entry, *normalized);
        })) {
      paths_.push_back(std::move(*normalized));
      if (paths_.size() == kRecentFileLimit) break;
    }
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

bool RecentFiles::removeMissing(const std::string& path, std::string& error) {
  error.clear();
  if (paths_.empty()) return true;
  try {
    std::error_code statusError;
    if (std::filesystem::status(pathFromUtf8(path), statusError).type() !=
        std::filesystem::file_type::not_found) return true;
    const auto before = paths_.size();
    eraseRecentPath(paths_, path);
    return paths_.size() == before || persist(error);
  } catch (const std::exception& exception) {
    error = exception.what();
    return false;
  }
}

bool RecentFiles::persist(std::string& error) const {
  std::error_code directoryError;
  std::filesystem::create_directories(file_.parent_path(), directoryError);
  if (directoryError) {
    error = directoryError.message();
    return false;
  }
  const auto bytes = nlohmann::json(paths_).dump(2);
  return cryo::app::writeProjectFileAtomic(pathToUtf8(file_), bytes + '\n', error);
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
