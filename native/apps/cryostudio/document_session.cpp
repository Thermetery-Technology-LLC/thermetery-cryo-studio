// ============================================================================================
// document_session.cpp — see document_session.hpp for the policy.
// ============================================================================================
#include "document_session.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "cryo/app/project_file_io.hpp"
#include "window_startup.hpp"

#ifdef _WIN32
#include <windows.h>
#ifdef DocumentEvent
#undef DocumentEvent
#endif
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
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

// ============================================================================================
// Autosave and recovery (E17 1A.4). See document_session.hpp for the rules.
// ============================================================================================

namespace {

constexpr std::string_view kSessionPrefix = "session-";
constexpr std::string_view kAutosaveSuffix = ".autosave.cryostudio.json";
constexpr std::string_view kMetaSuffix = ".meta.json";
constexpr std::string_view kLockSuffix = ".lock";
// E17 1A.8: a POSIX session creates and locks its lock file under this prefix, then links it to
// its session name and removes this one.
constexpr std::string_view kStartingPrefix = "starting-";
constexpr std::string_view kTemporaryMarker = ".cryo-tmp-";  // writeProjectFileAtomic's names
// A meta file larger than this was not written by this code: it is read as unreadable.
constexpr std::uintmax_t kMetaMaxBytes = 64u * 1024u;
// The design-file limit (cryo::app::kMaxGeometryFileBytes, which loadDesign also enforces).
constexpr std::uintmax_t kAutosaveMaxBytes = 512ull * 1024ull * 1024ull;
constexpr std::size_t kSessionIdMaxLength = 64;

// Session ids are "<pid>-<start ms>": digits and '-' only. A name with any other id is never
// treated as a session file, so the scan never deletes it.
bool validSessionId(std::string_view id) {
  if (id.empty() || id.size() > kSessionIdMaxLength) return false;
  return std::all_of(id.begin(), id.end(),
                     [](char c) { return (c >= '0' && c <= '9') || c == '-'; });
}

bool allDigits(std::string_view text) {
  return !text.empty() &&
         std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool endsWith(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

enum class SessionFileKind { Autosave, Meta, Lock, Leftover };

struct SessionFileName {
  std::string sessionId;
  SessionFileKind kind{SessionFileKind::Autosave};
};

// "<pid>-<n>" after ".cryo-tmp-", as writeProjectFileAtomic names its temporary files.
bool validTemporaryTail(std::string_view tail) {
  const std::size_t dash = tail.find('-');
  return dash != std::string_view::npos && allDigits(tail.substr(0, dash)) &&
         allDigits(tail.substr(dash + 1));
}

std::optional<SessionFileName> parseSessionFileName(std::string_view name) {
  if (name.substr(0, kSessionPrefix.size()) != kSessionPrefix) return std::nullopt;
  std::string_view rest = name.substr(kSessionPrefix.size());
  SessionFileKind kind = SessionFileKind::Autosave;
  // A leftover is "<autosave or meta name>.cryo-tmp-<pid>-<n>".
  if (const std::size_t marker = rest.find(kTemporaryMarker); marker != std::string_view::npos) {
    if (!validTemporaryTail(rest.substr(marker + kTemporaryMarker.size()))) return std::nullopt;
    rest = rest.substr(0, marker);
    kind = SessionFileKind::Leftover;
    if (!endsWith(rest, kAutosaveSuffix) && !endsWith(rest, kMetaSuffix)) return std::nullopt;
  }
  std::string_view suffix;
  if (endsWith(rest, kAutosaveSuffix)) {
    suffix = kAutosaveSuffix;
  } else if (endsWith(rest, kMetaSuffix)) {
    suffix = kMetaSuffix;
    if (kind != SessionFileKind::Leftover) kind = SessionFileKind::Meta;
  } else if (kind != SessionFileKind::Leftover && endsWith(rest, kLockSuffix)) {
    suffix = kLockSuffix;
    kind = SessionFileKind::Lock;
  } else {
    return std::nullopt;
  }
  const std::string_view id = rest.substr(0, rest.size() - suffix.size());
  if (!validSessionId(id)) return std::nullopt;
  return SessionFileName{std::string(id), kind};
}

// "starting-<id>.lock" (E17 1A.8): the id, or nullopt for any other name.
std::optional<std::string> parseStartingLockName(std::string_view name) {
  if (name.substr(0, kStartingPrefix.size()) != kStartingPrefix) return std::nullopt;
  std::string_view rest = name.substr(kStartingPrefix.size());
  if (!endsWith(rest, kLockSuffix)) return std::nullopt;
  const std::string_view id = rest.substr(0, rest.size() - kLockSuffix.size());
  if (!validSessionId(id)) return std::nullopt;
  return std::string(id);
}

// A directory entry's file name as UTF-8. nullopt when it cannot be converted (on Windows a name
// that is not valid UTF-16 can throw here): that entry is not one this code wrote, and skipping it
// alone keeps the other entries of the listing (E17 1A.8, finding safety-4).
std::optional<std::string> entryName(const std::filesystem::directory_entry& entry) {
  try {
    const auto u8name = entry.path().filename().u8string();
    return std::string(u8name.begin(), u8name.end());
  } catch (...) {
    return std::nullopt;
  }
}

// A regular file, not followed through a symbolic link.
bool isRegularFile(const std::filesystem::path& path) {
  std::error_code ignored;
  return std::filesystem::symlink_status(path, ignored).type() ==
         std::filesystem::file_type::regular;
}

void removeQuietly(const std::filesystem::path& path) {
  std::error_code ignored;
  std::filesystem::remove(path, ignored);
}

// True when nothing is at `path` (E17 1A.9). A status error other than "not found" (a name that
// cannot be read) is not absence. Never throws: both overloads take an error code.
bool fileAbsent(const std::filesystem::path& path) {
  std::error_code ignored;
  return std::filesystem::symlink_status(path, ignored).type() ==
         std::filesystem::file_type::not_found;
}

// Delete `path` and say whether it is gone; a name that was already absent counts (E17 1A.9).
bool removeConfirmed(const std::filesystem::path& path) {
  removeQuietly(path);
  return fileAbsent(path);
}

// Read a regular file of at most `limit` bytes. Never throws.
bool readSmallFile(const std::filesystem::path& path, std::uintmax_t limit, std::string& bytes,
                   std::string& error) {
  try {
    if (!isRegularFile(path)) {
      error = "not a regular file";
      return false;
    }
    std::error_code sizeError;
    const auto size = std::filesystem::file_size(path, sizeError);
    if (sizeError) {
      error = sizeError.message();
      return false;
    }
    if (size > limit) {
      error = "the file is larger than " + std::to_string(limit) + " bytes";
      return false;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
      error = "cannot open the file";
      return false;
    }
    bytes.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    if (input.bad()) {
      error = "cannot read the file";
      return false;
    }
    return true;
  } catch (const std::exception& exception) {
    error = exception.what();
    return false;
  }
}

std::string utcNowText() {
  const std::time_t now = std::time(nullptr);
  std::tm utc{};
#ifdef _WIN32
  if (gmtime_s(&utc, &now) != 0) return {};
#else
  if (gmtime_r(&now, &utc) == nullptr) return {};
#endif
  char text[32] = {0};
  if (std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &utc) == 0) return {};
  return std::string(text);
}

std::string newSessionId() {
#ifdef _WIN32
  const unsigned long long processId = GetCurrentProcessId();
#else
  const unsigned long long processId = static_cast<unsigned long long>(getpid());
#endif
  const auto startMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
  return std::to_string(processId) + "-" + std::to_string(startMs < 0 ? 0 : startMs);
}

// One session's lock: held exclusively, or not at all. Move-only; destruction releases the lock
// and leaves the file (a crashed process leaves exactly this).
class SessionLock {
 public:
  enum class Outcome { Acquired, Busy, Failed };

  SessionLock() = default;
  SessionLock(const SessionLock&) = delete;
  SessionLock& operator=(const SessionLock&) = delete;
  SessionLock(SessionLock&& other) noexcept { swap(other); }
  SessionLock& operator=(SessionLock&& other) noexcept {
    if (this != &other) {
      release();
      swap(other);
    }
    return *this;
  }
  ~SessionLock() { release(); }

  bool held() const {
#ifdef _WIN32
    return handle_ != INVALID_HANDLE_VALUE;
#else
    return fd_ >= 0;
#endif
  }

  using Hook = std::function<void(const std::filesystem::path&)>;

  // Open (creating it when missing) and lock `path` exclusively without waiting. Busy: another
  // holder (or, on POSIX, the name now points to a different file than the one locked). `hook`
  // (tests only, POSIX only) runs between the open and the flock.
  Outcome acquire(const std::filesystem::path& path, std::string& error,
                  const Hook* hook = nullptr) {
    release();
#ifdef _WIN32
    (void)hook;
    // Share mode 0 is the lock. Null security attributes: the handle is not inheritable. DELETE
    // access lets releaseAndRemove mark the file for deletion before the handle closes.
    const HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0,
                                      nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
      const DWORD code = GetLastError();
      if (code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION) return Outcome::Busy;
      error = std::error_code(static_cast<int>(code), std::system_category()).message();
      return Outcome::Failed;
    }
    handle_ = handle;
    return Outcome::Acquired;
#else
    // O_CLOEXEC: a child started by fork and exec (the zenity dialog) never inherits the lock.
    // O_NONBLOCK: opening something that is not a regular file cannot block.
    int fd = -1;
    do {
      fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NONBLOCK, 0600);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
      error = std::error_code(errno, std::generic_category()).message();
      return Outcome::Failed;
    }
    return lockOpened(fd, path, error, hook);
#endif
  }

#ifndef _WIN32
  // E17 1A.8, finding safety-1: a starting session's own lock. Create `starting` (exclusively: the
  // name is this session's), lock it, then link it to `path` and unlink `starting`. The session
  // name therefore appears already locked, and no scan can find it unlocked between the create and
  // the flock. The scan never reads a starting-* name as a session, and deletes only an old one
  // whose flock is free.
  Outcome acquireNew(const std::filesystem::path& starting, const std::filesystem::path& path,
                     std::string& error, const Hook* hook = nullptr) {
    release();
    int fd = -1;
    do {
      fd = ::open(starting.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NONBLOCK, 0600);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
      const int code = errno;
      if (code == EEXIST) return Outcome::Busy;
      error = std::error_code(code, std::generic_category()).message();
      return Outcome::Failed;
    }
    const Outcome locked = lockOpened(fd, starting, error, hook);
    if (locked != Outcome::Acquired) return locked;  // the file stays: the name may not be ours
    // Put the name into place without replacing one that exists: rename(2) would silently replace
    // a live session's lock of the same id. link keeps the inode, so the flock stays held.
    if (::link(starting.c_str(), path.c_str()) == 0) {
      ::unlink(starting.c_str());
      return Outcome::Acquired;
    }
    const int linkCode = errno;
    // link(2) reports a filesystem without hard links as EPERM; EOPNOTSUPP, ENOTSUP and ENOSYS are
    // read the same way. Only then is rename used. Any other failure fails the start, because
    // rename replaces an existing name and link said nothing about whether one exists.
    bool noHardLinks = linkCode == EPERM || linkCode == EOPNOTSUPP || linkCode == ENOSYS;
#if ENOTSUP != EOPNOTSUPP
    noHardLinks = noHardLinks || linkCode == ENOTSUP;
#endif
    if (!noHardLinks) {
      releaseAndRemove(starting);  // held and checked: the starting name is ours
      if (linkCode == EEXIST) return Outcome::Busy;
      error = std::error_code(linkCode, std::generic_category()).message();
      return Outcome::Failed;
    }
    // No hard links here: rename, accepting that it replaces an existing name.
    if (::rename(starting.c_str(), path.c_str()) != 0) {
      const int code = errno;
      releaseAndRemove(starting);
      error = std::error_code(code, std::generic_category()).message();
      return Outcome::Failed;
    }
    return Outcome::Acquired;
  }
#endif

  // E17 1A.9, switching off: delete the file while it is still held and release it only when the
  // delete worked. A failed delete keeps the lock held, so another instance never finds the name
  // unlocked while this session still means to delete it; the caller tries again later.
  bool removeWhileHeld(const std::filesystem::path& path) {
    if (!held()) return false;
#ifdef _WIN32
    (void)path;  // the delete goes through the held handle
    FILE_DISPOSITION_INFO disposition{TRUE};
    if (!SetFileInformationByHandle(handle_, FileDispositionInfo, &disposition,
                                    sizeof(disposition))) {
      return false;
    }
#else
    if (::unlink(path.c_str()) != 0 && errno != ENOENT) return false;
#endif
    release();
    return true;
  }

  // Release and leave the file.
  void release() {
#ifdef _WIN32
    if (handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
#else
    if (fd_ >= 0) {
      ::close(fd_);
      fd_ = -1;
    }
#endif
  }

  // Delete the file while it is still held, then release it, so no other process can find the
  // name unlocked in between.
  void releaseAndRemove(const std::filesystem::path& path) {
    if (!held()) return;
#ifdef _WIN32
    FILE_DISPOSITION_INFO disposition{TRUE};
    const BOOL marked = SetFileInformationByHandle(handle_, FileDispositionInfo, &disposition,
                                                   sizeof(disposition));
    release();
    if (!marked) removeQuietly(path);
#else
    ::unlink(path.c_str());
    release();
#endif
  }

 private:
#ifndef _WIN32
  // Lock the open descriptor `fd` of `path` exclusively without waiting, and check that `path`
  // still names the locked file. Takes `fd`: it is held on success and closed otherwise.
  Outcome lockOpened(int fd, const std::filesystem::path& path, std::string& error,
                     const Hook* hook) {
    if (hook != nullptr && *hook) (*hook)(path);
    int locked = -1;
    do {
      locked = ::flock(fd, LOCK_EX | LOCK_NB);
    } while (locked != 0 && errno == EINTR);
    if (locked != 0) {
      const int code = errno;
      ::close(fd);
      if (code == EWOULDBLOCK) return Outcome::Busy;
      error = std::error_code(code, std::generic_category()).message();
      return Outcome::Failed;
    }
    // The holder before us may have unlinked the name between our open and our flock (it deletes
    // a lock while holding it). Then we hold a lock on a file nobody can find: not the session's.
    struct stat opened{};
    struct stat named{};
    if (::fstat(fd, &opened) != 0 || ::stat(path.c_str(), &named) != 0 ||
        opened.st_dev != named.st_dev || opened.st_ino != named.st_ino ||
        !S_ISREG(opened.st_mode)) {
      ::close(fd);
      return Outcome::Busy;
    }
    fd_ = fd;
    return Outcome::Acquired;
  }
#endif

  void swap(SessionLock& other) noexcept {
#ifdef _WIN32
    std::swap(handle_, other.handle_);
#else
    std::swap(fd_, other.fd_);
#endif
  }

#ifdef _WIN32
  HANDLE handle_{INVALID_HANDLE_VALUE};
#else
  int fd_{-1};
#endif
};

struct WriteJob {
  std::string bytes;
  std::string metaBytes;
  std::string autosavePath;  // UTF-8, for writeProjectFileAtomic
  std::string metaPath;
  double serializeMs{0.0};
  double intervalSeconds{0.0};
};

double millisecondsSince(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
      .count();
}

}  // namespace

std::string loadComputeDeviceId(const std::filesystem::path& stateDirectory) {
  if (stateDirectory.empty()) return {};
  std::string id, error;
  if (!readSmallFile(stateDirectory / "plate-device.txt", 32, id, error) || id.size() != 32 ||
      id.find_first_not_of("0123456789abcdef") != std::string::npos) return {};
  return id;
}

bool saveComputeDeviceId(const std::filesystem::path& stateDirectory, const std::string& id,
                         std::string& error) {
  error.clear();
  if (stateDirectory.empty()) return true;
  std::error_code ec;
  std::filesystem::create_directories(stateDirectory, ec);
  if (ec) {
    error = ec.message();
    return false;
  }
  return cryo::app::writeProjectFileAtomic(pathToUtf8(stateDirectory / "plate-device.txt"), id, error);
}

// E17 1A.9: the crash recovery option. Only the exact text "off" turns it off.
bool loadCrashRecoverySetting(const std::filesystem::path& stateDirectory) {
  if (stateDirectory.empty()) return true;
  std::string text, error;
  if (!readSmallFile(stateDirectory / "crash-recovery.txt", 16, text, error)) return true;
  return text != "off";
}

bool saveCrashRecoverySetting(const std::filesystem::path& stateDirectory, bool on,
                              std::string& error) {
  error.clear();
  if (stateDirectory.empty()) return true;
  try {
    std::error_code ec;
    const bool created = std::filesystem::create_directories(stateDirectory, ec);
    if (ec) {
      error = ec.message();
      return false;
    }
#ifndef _WIN32
    // A folder this app creates is private to its owner, as the recent list's is.
    if (created) {
      std::error_code permissionError;
      std::filesystem::permissions(stateDirectory, std::filesystem::perms::owner_all,
                                   std::filesystem::perm_options::replace, permissionError);
    }
#else
    (void)created;
#endif
    return cryo::app::writeProjectFileAtomic(pathToUtf8(stateDirectory / "crash-recovery.txt"),
                                             on ? "on" : "off", error);
  } catch (const std::exception& exception) {
    error = exception.what();
    return false;
  }
}

std::string autosaveFileName(const std::string& sessionId) {
  return std::string(kSessionPrefix) + sessionId + std::string(kAutosaveSuffix);
}

std::string autosaveMetaFileName(const std::string& sessionId) {
  return std::string(kSessionPrefix) + sessionId + std::string(kMetaSuffix);
}

std::string autosaveLockFileName(const std::string& sessionId) {
  return std::string(kSessionPrefix) + sessionId + std::string(kLockSuffix);
}

std::string autosaveStartingLockFileName(const std::string& sessionId) {
  return std::string(kStartingPrefix) + sessionId + std::string(kLockSuffix);
}

double autosaveIntervalSeconds(double serializeSeconds) {
  const double scaled = AutosaveSession::kSerializeFactor * serializeSeconds;
  // NaN and negative times fall to the floor (the comparison is false for NaN).
  return scaled > AutosaveSession::kFloorSeconds ? scaled : AutosaveSession::kFloorSeconds;
}

std::string autosaveMetaJson(const AutosaveMeta& meta) {
  nlohmann::ordered_json json;
  json["originalPath"] = meta.originalPath.has_value() ? nlohmann::ordered_json(*meta.originalPath)
                                                       : nlohmann::ordered_json(nullptr);
  json["savedAt"] = meta.savedAt;
  return json.dump(2) + '\n';
}

std::optional<AutosaveMeta> parseAutosaveMeta(const std::string& bytes) {
  const auto json = nlohmann::json::parse(bytes, nullptr, false);
  if (!json.is_object()) return std::nullopt;
  AutosaveMeta meta;
  if (const auto it = json.find("originalPath"); it != json.end() && it->is_string()) {
    meta.originalPath = it->get<std::string>();
  }
  if (const auto it = json.find("savedAt"); it != json.end() && it->is_string()) {
    meta.savedAt = it->get<std::string>();
  }
  return meta;
}

struct AutosaveSession::Impl {
  // Owned by the UI thread.
  bool enabled{false};  // writing: the lock is held and the writer runs
  std::string sessionId;
  std::filesystem::path directory;
  // E17 1A.9: the crash recovery option, the state folder given to start(), whether finish() ran,
  // and a delete made by switching off that failed and is retried from nextCleanup on.
  std::filesystem::path stateDirectory;
  bool crashRecovery{true};
  bool finished{false};
  bool cleanupPending{false};
  double nextCleanup{0.0};
  SessionLock ownLock;
  struct Held {
    RecoveryCandidate candidate;
    SessionLock lock;
  };
  std::vector<Held> held;
  std::vector<RecoveryCandidate> candidates;  // mirrors `held`, newest first
  double nextCheck{0.0};
  double lastSerializeSeconds{0.0};
  std::optional<std::string> lastKey;
  // This session's autosave or meta may be on disk: a write was queued, or a candidate adopted,
  // since the last delete (E17 1A.8: a clean due check deletes them).
  bool ownFilesMayExist{false};
  // Test hooks (E17 1A.8), set and run on the UI thread; empty in the app.
  std::function<void(int)> deleteHook;
  SessionLock::Hook lockHook;

  // Shared with the writer thread, under `mutex`.
  mutable std::mutex mutex;
  std::condition_variable wake;  // a job was queued, or stop
  std::condition_variable idle;  // the job in flight finished
  std::optional<WriteJob> queued;
  bool inFlight{false};
  bool stop{false};
  bool writeFailed{false};  // a write failed since the last tick: the next one may rewrite
  std::vector<AutosaveWriteReport> reports;
  std::function<void()> writerHook;
  std::thread worker;

  std::filesystem::path file(const std::string& name) const { return directory / name; }

  void rebuildCandidates() {
    candidates.clear();
    for (const Held& entry : held) candidates.push_back(entry.candidate);
  }

  std::vector<Held>::iterator findHeld(const std::string& id) {
    return std::find_if(held.begin(), held.end(),
                        [&](const Held& entry) { return entry.candidate.sessionId == id; });
  }

  void writerLoop() {
    std::unique_lock<std::mutex> lock(mutex);
    while (true) {
      wake.wait(lock, [&] { return stop || queued.has_value(); });
      if (stop) break;  // a queued write is dropped; nothing is in flight here
      WriteJob job = std::move(*queued);
      queued.reset();
      inFlight = true;
      const std::function<void()> hook = writerHook;
      lock.unlock();

      if (hook) hook();
      AutosaveWriteReport report;
      report.bytes = job.bytes.size();
      report.serializeMs = job.serializeMs;
      report.intervalSeconds = job.intervalSeconds;
      const auto started = std::chrono::steady_clock::now();
      std::string error;
      // The autosave first, then the meta (spec 1A): a crash between them leaves an autosave with
      // no meta, which the next scan treats as unpaired.
      report.ok = cryo::app::writeProjectFileAtomic(job.autosavePath, job.bytes, error) &&
                  cryo::app::writeProjectFileAtomic(job.metaPath, job.metaBytes, error);
      report.writeMs = millisecondsSince(started);
      report.error = std::move(error);

      lock.lock();
      inFlight = false;
      if (!report.ok) writeFailed = true;
      reports.push_back(std::move(report));
      idle.notify_all();
    }
  }

  void startWorker() {
    stop = false;
    worker = std::thread([this] { writerLoop(); });
  }

  void stopWorker() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      stop = true;
      queued.reset();
    }
    wake.notify_all();
    if (worker.joinable()) worker.join();
  }

  // Drop the queued write and wait for the one in flight.
  void drainWriter() {
    std::unique_lock<std::mutex> lock(mutex);
    queued.reset();
    idle.wait(lock, [&] { return !inFlight; });
  }

  void deleted(int step) const {
    if (deleteHook) deleteHook(step);
  }

  // Delete this session's autosave and then its meta, and forget the last key. The caller makes
  // sure no write is queued or in flight. The lock stays.
  void removeOwnFiles() {
    // The autosave first, then the meta: a scan never sees a meta paired with a stale autosave.
    removeQuietly(file(autosaveFileName(sessionId)));
    deleted(AutosaveSession::kDeletedAutosave);
    removeQuietly(file(autosaveMetaFileName(sessionId)));
    deleted(AutosaveSession::kDeletedMeta);
    lastKey.reset();
    ownFilesMayExist = false;
  }

  // E17 1A.9, switching off: this session's autosave, then its meta, then its lock, each checked
  // gone afterwards. The lock is deleted (removeWhileHeld) only once the autosave and the meta are
  // gone, and stays held when its own delete fails. `final` (finish()) releases and deletes the
  // lock as a clean exit does, whatever is left. True when nothing of the session is left. The
  // caller makes sure no write is queued or in flight. Never throws: every call here reports by
  // error code or return value.
  bool removeAllOwnFiles(bool final) {
    const std::filesystem::path autosavePath = file(autosaveFileName(sessionId));
    const std::filesystem::path metaPath = file(autosaveMetaFileName(sessionId));
    const std::filesystem::path lockPath = file(autosaveLockFileName(sessionId));
    const bool autosaveGone = removeConfirmed(autosavePath);
    deleted(AutosaveSession::kDeletedAutosave);
    const bool metaGone = removeConfirmed(metaPath);
    deleted(AutosaveSession::kDeletedMeta);
    lastKey.reset();
    ownFilesMayExist = false;
    if (!final && !(autosaveGone && metaGone)) return false;
    if (!ownLock.held()) {
      (void)removeConfirmed(lockPath);
    } else if (final) {
      ownLock.releaseAndRemove(lockPath);
    } else {
      (void)ownLock.removeWhileHeld(lockPath);
    }
    deleted(AutosaveSession::kDeletedLock);
    return autosaveGone && metaGone && fileAbsent(lockPath);
  }

  // The folder and the lock of a writing session, then the writer: start() with the option on,
  // and setCrashRecovery(true) (E17 1A.9). `id` is the session's id. Never throws.
  bool openWriting(const std::filesystem::path& state, const std::string& id, double now,
                   std::string& error) {
    // A lock this call did not take is not this call's to drop: switching on again while a
    // failed delete is still being retried arrives here with the lock held.
    const bool hadLock = ownLock.held();
    try {
      const std::filesystem::path folder = state / "autosave";
      std::error_code existsError;
      const bool stateExisted = std::filesystem::exists(state, existsError);
      std::error_code directoryError;
      const bool created = std::filesystem::create_directories(folder, directoryError);
      if (directoryError) {
        error = "cannot create " + pathToUtf8(folder) + ": " + directoryError.message();
        return false;
      }
      if (!std::filesystem::is_directory(folder, directoryError)) {
        error = pathToUtf8(folder) + " is not a folder";
        return false;
      }
#ifndef _WIN32
      // Autosaves hold the design and the meta names its file: folders this app creates are
      // private to their owner, as the recent list's folder is.
      if (created) {
        std::error_code permissionError;
        if (!stateExisted) {
          std::filesystem::permissions(state, std::filesystem::perms::owner_all,
                                       std::filesystem::perm_options::replace, permissionError);
        }
        std::filesystem::permissions(folder, std::filesystem::perms::owner_all,
                                     std::filesystem::perm_options::replace, permissionError);
      }
#else
      (void)created;
      (void)stateExisted;
#endif
      const std::filesystem::path lockPath = folder / autosaveLockFileName(id);
      // E17 1A.9: a lock kept held by a failed delete at switching off is still this session's.
      if (!ownLock.held()) {
        std::string lockError;
#ifdef _WIN32
        const SessionLock::Outcome outcome = ownLock.acquire(lockPath, lockError);
#else
        // E17 1A.8: created and locked as starting-<id>.lock, then linked into place.
        const SessionLock::Outcome outcome = ownLock.acquireNew(
            folder / autosaveStartingLockFileName(id), lockPath, lockError, &lockHook);
#endif
        switch (outcome) {
          case SessionLock::Outcome::Acquired: break;
          case SessionLock::Outcome::Busy:
            error = "the session lock " + pathToUtf8(lockPath) + " is held by another process";
            return false;
          case SessionLock::Outcome::Failed:
            error = "cannot create the session lock " + pathToUtf8(lockPath) + ": " + lockError;
            return false;
        }
      }
      sessionId = id;
      directory = folder;
      nextCheck = now + AutosaveSession::kFloorSeconds;
      lastSerializeSeconds = 0.0;
      lastKey.reset();
      ownFilesMayExist = false;
      {
        std::lock_guard<std::mutex> lock(mutex);
        writeFailed = false;
      }
      startWorker();
      enabled = true;
      return true;
    } catch (const std::exception& exception) {
      if (!hadLock) ownLock.release();
      error = std::string("autosave folder: ") + exception.what();
      return false;
    }
  }
};

AutosaveSession::AutosaveSession() : impl_(std::make_unique<Impl>()) {}

AutosaveSession::~AutosaveSession() {
  impl_->stopWorker();
  // The lock members close their handles without deleting anything.
}

bool AutosaveSession::start(const std::filesystem::path& stateDirectory, double now,
                            std::string& error, bool crashRecovery) {
  error.clear();
  Impl& s = *impl_;
  if (s.enabled) return true;
  s.crashRecovery = crashRecovery;
  s.finished = false;
  if (stateDirectory.empty()) return true;
  try {
    s.stateDirectory = stateDirectory;
    if (!crashRecovery) {
      // E17 1A.9: the option is off. The session knows its folder and its id and creates nothing:
      // no folder, no lock, no starting lock, no autosave and no meta.
      s.sessionId = newSessionId();
      s.directory = stateDirectory / "autosave";
      return true;
    }
    return s.openWriting(stateDirectory, newSessionId(), now, error);
  } catch (const std::exception& exception) {
    error = std::string("autosave folder: ") + exception.what();
    return false;
  }
}

bool AutosaveSession::enabled() const { return impl_->enabled; }

bool AutosaveSession::crashRecoveryOn() const { return impl_->crashRecovery; }

bool AutosaveSession::ownFilesMayRemain() const { return impl_->cleanupPending; }

bool AutosaveSession::setCrashRecovery(bool on, double now, std::string& error) {
  error.clear();
  Impl& s = *impl_;
  s.crashRecovery = on;
  if (s.stateDirectory.empty() || s.finished) return true;
  if (!on) {
    if (!s.enabled) return true;  // nothing of this session was written
    // Stop the writer: stopWorker drops the queued write and joins the thread, which first finishes
    // the write in flight (what discardOwnAutosave's drain does). Then delete the autosave, the
    // meta and the lock in finish()'s order.
    s.stopWorker();
    s.enabled = false;
    s.cleanupPending = !s.removeAllOwnFiles(false);
    s.nextCleanup = now + kRecheckSeconds;
    return true;
  }
  if (s.enabled) return true;
  // A leftover of a failed delete under this id: one more try now; what is still there is then
  // this session's again, overwritten by the next autosave or deleted by the normal rules.
  if (s.cleanupPending) s.cleanupPending = !s.removeAllOwnFiles(false);
  const bool leftover = s.cleanupPending;
  try {
    // The id stays for the session's life; a session whose start failed has none yet.
    const std::string id = s.sessionId.empty() ? newSessionId() : s.sessionId;
    if (!s.openWriting(s.stateDirectory, id, now, error)) return false;
  } catch (const std::exception& exception) {
    error = std::string("autosave folder: ") + exception.what();
    return false;
  }
  s.cleanupPending = false;
  s.ownFilesMayExist = leftover;
  return true;
}

const std::string& AutosaveSession::sessionId() const { return impl_->sessionId; }

const std::filesystem::path& AutosaveSession::directory() const { return impl_->directory; }

std::size_t AutosaveSession::scan() {
  Impl& s = *impl_;
  // E17 1A.9: a session with the option off scans too. A missing folder gives an empty listing
  // and nothing below creates it.
  if (s.directory.empty() || s.finished) return 0;
  try {
    struct Group {
      bool autosave{false};
      bool meta{false};
      bool lock{false};
      bool blocked{false};  // a session name that is not a regular file: leave the session alone
      std::vector<std::filesystem::path> leftovers;
    };
    std::map<std::string, Group> groups;
    std::vector<std::filesystem::path> starting;  // starting-<id>.lock names (POSIX)
    std::error_code iterationError;
    std::filesystem::directory_iterator it(s.directory, iterationError);
    const std::filesystem::directory_iterator end;
    for (; !iterationError && it != end; it.increment(iterationError)) {
      // One entry whose name cannot be converted is skipped alone (E17 1A.8).
      const std::optional<std::string> name = entryName(*it);
      if (!name.has_value()) continue;
      if (parseStartingLockName(*name).has_value()) {
        if (isRegularFile(it->path())) starting.push_back(it->path());
        continue;
      }
      const std::optional<SessionFileName> parsed = parseSessionFileName(*name);
      if (!parsed.has_value() || parsed->sessionId == s.sessionId) continue;
      if (s.findHeld(parsed->sessionId) != s.held.end()) continue;
      Group& group = groups[parsed->sessionId];
      if (!isRegularFile(it->path())) {
        group.blocked = true;
        continue;
      }
      switch (parsed->kind) {
        case SessionFileKind::Autosave: group.autosave = true; break;
        case SessionFileKind::Meta: group.meta = true; break;
        case SessionFileKind::Lock: group.lock = true; break;
        case SessionFileKind::Leftover: group.leftovers.push_back(it->path()); break;
      }
    }

    for (auto& [id, group] : groups) {
      if (group.blocked) continue;
      const std::filesystem::path lockPath = s.file(autosaveLockFileName(id));
      SessionLock lock;
      std::string lockError;
      // A lock held by a live process, or one that cannot be opened: its state is unknown, so
      // the session is neither offered nor touched.
      if (lock.acquire(lockPath, lockError, &s.lockHook) != SessionLock::Outcome::Acquired) continue;
      const std::filesystem::path autosavePath = s.file(autosaveFileName(id));
      const std::filesystem::path metaPath = s.file(autosaveMetaFileName(id));
      // Look again under the lock: the session may have finished between the listing and now.
      const bool paired = isRegularFile(autosavePath) && isRegularFile(metaPath);
      for (const auto& leftover : group.leftovers) removeQuietly(leftover);
      if (!paired) {
        if (isRegularFile(autosavePath)) removeQuietly(autosavePath);
        if (isRegularFile(metaPath)) removeQuietly(metaPath);
        lock.releaseAndRemove(lockPath);
        continue;
      }
      RecoveryCandidate candidate;
      candidate.sessionId = id;
      std::string metaBytes;
      std::string metaError;
      if (readSmallFile(metaPath, kMetaMaxBytes, metaBytes, metaError)) {
        if (const std::optional<AutosaveMeta> meta = parseAutosaveMeta(metaBytes)) {
          candidate.originalPath = meta->originalPath;
          candidate.savedAt = meta->savedAt;
        }
      }
      s.held.push_back(Impl::Held{std::move(candidate), std::move(lock)});
    }

#ifndef _WIN32
    // E17 1A.8: a starting-<id>.lock left by a crash before its name was removed. One that
    // is old enough and whose flock is free is deleted, so leftovers do not pile up; a young one
    // may be an instance starting right now, and a held one is in use. Neither is ever offered.
    for (const std::filesystem::path& path : starting) {
      std::error_code timeError;
      const auto written = std::filesystem::last_write_time(path, timeError);
      if (timeError) continue;
      const double age = std::chrono::duration<double>(
                             std::filesystem::file_time_type::clock::now() - written)
                             .count();
      if (!(age >= kStartingLeftoverSeconds)) continue;
      SessionLock lock;
      std::string lockError;
      if (lock.acquire(path, lockError, &s.lockHook) != SessionLock::Outcome::Acquired) continue;
      lock.releaseAndRemove(path);
    }
#else
    (void)starting;
#endif
    std::stable_sort(s.held.begin(), s.held.end(), [](const Impl::Held& a, const Impl::Held& b) {
      if (a.candidate.savedAt != b.candidate.savedAt) return a.candidate.savedAt > b.candidate.savedAt;
      return a.candidate.sessionId > b.candidate.sessionId;
    });
  } catch (...) {
    // A damaged autosave folder never stops or blocks startup: keep what was found so far.
  }
  s.rebuildCandidates();
  return s.candidates.size();
}

const std::vector<RecoveryCandidate>& AutosaveSession::candidates() const {
  return impl_->candidates;
}

bool AutosaveSession::readCandidate(const std::string& sessionId, std::string& bytes,
                                    std::string& error) const {
  error.clear();
  Impl& s = *impl_;
  if (s.findHeld(sessionId) == s.held.end()) {
    error = "the autosave is no longer available";
    return false;
  }
  const std::filesystem::path path = s.file(autosaveFileName(sessionId));
  std::string readError;
  if (!readSmallFile(path, kAutosaveMaxBytes, bytes, readError)) {
    error = "cannot read the autosave " + pathToUtf8(path) + ": " + readError;
    return false;
  }
  return true;
}

void AutosaveSession::discardCandidate(const std::string& sessionId) {
  Impl& s = *impl_;
  const auto it = s.findHeld(sessionId);
  if (it == s.held.end()) return;
  const std::filesystem::path autosavePath = s.file(autosaveFileName(sessionId));
  const std::filesystem::path metaPath = s.file(autosaveMetaFileName(sessionId));
  if (isRegularFile(autosavePath)) removeQuietly(autosavePath);
  if (isRegularFile(metaPath)) removeQuietly(metaPath);
  try {
    // Leftovers written after the scan cannot exist (the session is dead and its lock is ours),
    // but a leftover the listing missed is removed here too.
    std::error_code iterationError;
    std::filesystem::directory_iterator dir(s.directory, iterationError);
    const std::filesystem::directory_iterator end;
    for (; !iterationError && dir != end; dir.increment(iterationError)) {
      // One entry whose name cannot be converted is skipped alone (E17 1A.8).
      const std::optional<std::string> name = entryName(*dir);
      if (!name.has_value()) continue;
      const std::optional<SessionFileName> parsed = parseSessionFileName(*name);
      if (parsed && parsed->sessionId == sessionId && parsed->kind == SessionFileKind::Leftover &&
          isRegularFile(dir->path())) {
        removeQuietly(dir->path());
      }
    }
  } catch (...) {
    // Best effort: the lock is still removed below.
  }
  it->lock.releaseAndRemove(s.file(autosaveLockFileName(sessionId)));
  s.held.erase(it);
  s.rebuildCandidates();
}

void AutosaveSession::releaseCandidate(const std::string& sessionId) {
  Impl& s = *impl_;
  const auto it = s.findHeld(sessionId);
  if (it == s.held.end()) return;
  it->lock.release();
  s.held.erase(it);
  s.rebuildCandidates();
}

void AutosaveSession::releaseAllCandidates() {
  Impl& s = *impl_;
  for (Impl::Held& entry : s.held) entry.lock.release();
  s.held.clear();
  s.rebuildCandidates();
}

bool AutosaveSession::adoptCandidate(const std::string& sessionId, const std::string& recoveredKey,
                                     std::string& error) {
  error.clear();
  Impl& s = *impl_;
  const auto it = s.findHeld(sessionId);
  if (!s.enabled || it == s.held.end()) {
    error = "the autosave is no longer available";
    return false;
  }
  discardOwnAutosave();
  const RecoveryCandidate candidate = it->candidate;
  const std::filesystem::path ownAutosave = s.file(autosaveFileName(s.sessionId));
  const std::filesystem::path ownMeta = s.file(autosaveMetaFileName(s.sessionId));
  // The meta first: a crash after it and before the rename leaves this session's meta alone
  // (unpaired, deleted by the next scan) and the candidate whole (offered again).
  AutosaveMeta meta{candidate.originalPath,
                    candidate.savedAt.empty() ? utcNowText() : candidate.savedAt};
  std::string writeError;
  if (!cryo::app::writeProjectFileAtomic(pathToUtf8(ownMeta), autosaveMetaJson(meta), writeError)) {
    error = "cannot write " + pathToUtf8(ownMeta) + ": " + writeError;
    releaseCandidate(sessionId);
    return false;
  }
  std::error_code renameError;
  std::filesystem::rename(s.file(autosaveFileName(sessionId)), ownAutosave, renameError);
  if (renameError) {
    error = "cannot move the recovered autosave: " + renameError.message();
    removeQuietly(ownMeta);
    releaseCandidate(sessionId);
    return false;
  }
  s.lastKey = recoveredKey;
  s.ownFilesMayExist = true;
  discardCandidate(sessionId);  // its autosave is gone; removes its meta, leftovers and lock
  return true;
}

AutosaveTickResult AutosaveSession::tick(const AutosaveTickInputs& inputs) {
  Impl& s = *impl_;
  if (!s.enabled) {
    // E17 1A.9: a delete that failed at switching off is tried again, at most once per
    // kRecheckSeconds. Nothing is serialized or keyed and nothing is written.
    if (s.cleanupPending && inputs.now >= s.nextCleanup) {
      s.cleanupPending = !s.removeAllOwnFiles(false);
      s.nextCleanup = inputs.now + kRecheckSeconds;
    }
    const bool off = !s.crashRecovery && !s.stateDirectory.empty() && !s.finished;
    return off ? AutosaveTickResult::Off : AutosaveTickResult::Disabled;
  }
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.writeFailed) {
      s.writeFailed = false;
      s.lastKey.reset();  // the failed key was never written: the next due tick tries again
    }
    if (inputs.now < s.nextCheck) return AutosaveTickResult::NotDue;
    if (inputs.itemActive || s.queued.has_value() || s.inFlight) return AutosaveTickResult::Busy;
  }
  if (!inputs.modified || !inputs.modified()) {
    s.nextCheck = inputs.now + kRecheckSeconds;
    // E17 1A.8, finding safety-3: back at the saved state (an undo), so an autosave of an edited
    // state must not be offered after a crash. Nothing is queued or in flight here (checked
    // above, and only this thread queues), so the delete neither races a write nor waits.
    if (s.ownFilesMayExist) s.removeOwnFiles();
    return AutosaveTickResult::Clean;
  }
  const std::string key = inputs.documentKey ? inputs.documentKey() : std::string();
  if (s.lastKey.has_value() && *s.lastKey == key) {
    s.nextCheck = inputs.now + kRecheckSeconds;
    return AutosaveTickResult::Unchanged;
  }
  WriteJob job;
  try {
    if (!inputs.serialize) throw std::runtime_error("no serializer");
    const auto started = std::chrono::steady_clock::now();
    job.bytes = inputs.serialize();
    job.serializeMs = millisecondsSince(started);
    job.metaBytes = autosaveMetaJson(AutosaveMeta{inputs.originalPath, utcNowText()});
  } catch (const std::exception& exception) {
    s.nextCheck = inputs.now + autosaveIntervalSeconds(s.lastSerializeSeconds);
    std::lock_guard<std::mutex> lock(s.mutex);
    AutosaveWriteReport report;
    report.error = std::string("cannot serialize the design: ") + exception.what();
    s.reports.push_back(std::move(report));
    return AutosaveTickResult::Failed;
  }
  s.lastSerializeSeconds = job.serializeMs / 1000.0;
  job.intervalSeconds = autosaveIntervalSeconds(s.lastSerializeSeconds);
  job.autosavePath = pathToUtf8(s.file(autosaveFileName(s.sessionId)));
  job.metaPath = pathToUtf8(s.file(autosaveMetaFileName(s.sessionId)));
  s.nextCheck = inputs.now + job.intervalSeconds;
  s.lastKey = key;
  s.ownFilesMayExist = true;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.queued = std::move(job);
  }
  s.wake.notify_all();
  return AutosaveTickResult::Queued;
}

double AutosaveSession::intervalSeconds() const {
  return autosaveIntervalSeconds(impl_->lastSerializeSeconds);
}

bool AutosaveSession::writeInFlight() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->queued.has_value() || impl_->inFlight;
}

std::vector<AutosaveWriteReport> AutosaveSession::takeReports() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  std::vector<AutosaveWriteReport> reports = std::move(impl_->reports);
  impl_->reports.clear();
  return reports;
}

void AutosaveSession::discardOwnAutosave() {
  Impl& s = *impl_;
  if (!s.enabled) return;
  s.drainWriter();
  s.removeOwnFiles();
}

void AutosaveSession::finish() {
  Impl& s = *impl_;
  if (!s.enabled) {
    // E17 1A.9: a delete that failed at switching off is tried once more.
    if (s.cleanupPending) s.cleanupPending = !s.removeAllOwnFiles(true);
    releaseAllCandidates();
    s.finished = true;
    return;
  }
  discardOwnAutosave();
  // The lock last (spec 1A; [F] ruling 59 (b)).
  s.ownLock.releaseAndRemove(s.file(autosaveLockFileName(s.sessionId)));
  s.deleted(kDeletedLock);
  releaseAllCandidates();
  s.stopWorker();
  s.enabled = false;
  s.finished = true;
}

void AutosaveSession::setWriterHookForTest(std::function<void()> hook) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->writerHook = std::move(hook);
}

void AutosaveSession::setDeleteHookForTest(std::function<void(int step)> hook) {
  impl_->deleteHook = std::move(hook);
}

void AutosaveSession::setLockHookForTest(std::function<void(const std::filesystem::path& path)> hook) {
  impl_->lockHook = std::move(hook);
}

// ---- The shell's autosave bindings (E17 1A.8, moved from window_app.cpp) --------------------

AutosaveTickResult tickWindowAutosave(AutosaveSession& autosave, const cryo::app::AppState& app,
                                      const WindowDocumentSession& document,
                                      const std::optional<std::string>& recoveredFrom, double now,
                                      bool itemActive, bool documentEditOpen) {
  AutosaveTickInputs inputs;
  inputs.now = now;
  // A gesture whose document edit is still open (a drag on the canvas) counts as an active item.
  inputs.itemActive = itemActive || documentEditOpen;
  // Modified is the document key against the last save or load (E17 rulings 13 and 49); an
  // uncommitted transient draft is not in the autosave, so it does not count here.
  inputs.modified = [&app]() { return app.documentDirty(); };
  inputs.documentKey = [&app]() { return app.documentKey(); };
  inputs.serialize = [&app]() { return app.serializeDesignCopy(); };
  inputs.originalPath =
      document.activeDocumentPath.has_value() ? document.activeDocumentPath : recoveredFrom;
  return autosave.tick(inputs);
}

bool recoverWindowAutosave(AutosaveSession& autosave, cryo::app::AppState& app,
                           WindowDocumentSession& document,
                           std::optional<std::string>& recoveredFrom, const std::string& sessionId,
                           std::string& error, std::string& adoptError) {
  adoptError.clear();
  const auto& candidates = autosave.candidates();
  const auto candidate =
      std::find_if(candidates.begin(), candidates.end(),
                   [&](const RecoveryCandidate& c) { return c.sessionId == sessionId; });
  if (candidate == candidates.end()) {
    error = "Recover: the autosave is no longer available";
    return false;
  }
  const std::optional<std::string> originalPath = candidate->originalPath;
  std::string bytes;
  if (!autosave.readCandidate(sessionId, bytes, error)) {
    error = "Recover: " + error;
    return false;
  }
  const cryo::app::AppState::LoadResult loaded = app.loadDesign(bytes);
  if (!loaded.ok) {
    error = "Recover: the autosave cannot be opened: " + loaded.error;
    return false;
  }
  app.markDocumentUnsaved();
  document.activeDocumentPath.reset();
  recoveredFrom = originalPath;
  autosave.discardOwnAutosave();  // the replaced design's autosave goes, as on every replace
  if (autosave.crashRecoveryOn()) {
    // The design is recovered; only the hand-over of its autosave can fail here. The candidate
    // then stays on disk and is offered again at the next launch.
    (void)autosave.adoptCandidate(sessionId, app.documentKey(), adoptError);
  } else {
    // E17 1A.9: with the option off this session keeps no file, so the candidate is discarded
    // where it would be adopted. The design is loaded by now; a load that failed returned above
    // and left the candidate's files in place.
    autosave.discardCandidate(sessionId);
  }
  // One design at a time: any other candidate is left for a later launch (Later).
  autosave.releaseAllCandidates();
  error.clear();
  return true;
}

CrashRecoverySwitch switchWindowCrashRecovery(AutosaveSession& autosave,
                                              const std::filesystem::path& stateDirectory, bool on,
                                              double now) {
  CrashRecoverySwitch result;
  std::string banner;
  const auto say = [&banner](const std::string& line) {
    if (!banner.empty()) banner += '\n';
    banner += line;
  };
  std::string settingError;
  result.settingSaved = saveCrashRecoverySetting(stateDirectory, on, settingError);
  if (!result.settingSaved) {
    say("Could not save the crash recovery setting for the next session: " + settingError);
  }
  // The switch happens whether the setting was saved or not.
  std::string switchError;
  result.switched = autosave.setCrashRecovery(on, now, switchError);
  if (!result.switched) say("Autosave and recovery are off for this session: " + switchError);
  result.filesMayRemain = !on && autosave.ownFilesMayRemain();
  if (result.filesMayRemain) {
    say("A crash recovery file of this session could not be deleted yet from " +
        pathToUtf8(autosave.directory()) + ". Cryo Studio keeps trying.");
  }
  result.banner = std::move(banner);
  return result;
}

}  // namespace cryostudio
