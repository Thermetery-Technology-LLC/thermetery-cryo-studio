// ============================================================================================
// win32_dialog.cpp — see win32_dialog.hpp.
// ============================================================================================
#include "win32_dialog.hpp"

#include <cctype>
#include <cstddef>
#include <vector>

// ---- E17 1D.2: the pure decision of what openExternal may open (both platforms) ----------------
namespace cryostudio {
namespace {

bool iequalsPrefix(const std::string& s, const char* prefix) {
  std::size_t i = 0;
  for (; prefix[i] != '\0'; ++i) {
    if (i >= s.size()) return false;
    char a = s[i], b = prefix[i];
    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

bool isUrlByte(unsigned char c) {
  if (c <= 0x20 || c >= 0x7F) return false;  // controls, space, DEL and every non-ASCII byte
  switch (c) {
    case '"': case '\'': case '`': case '\\': case '<': case '>': case '^': case '|': case '{': case '}':
      return false;
    default:
      return true;
  }
}

#ifdef _WIN32
constexpr bool kWindowsPaths = true;
#else
constexpr bool kWindowsPaths = false;
#endif

bool isAbsolutePath(const std::string& p) {
  if (p.empty()) return false;
  if (p[0] == '/') return true;
  if (!kWindowsPaths) return false;
  if (p[0] == '\\') return true;
  const bool drive = p.size() >= 3 && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) &&
                     p[1] == ':' && (p[2] == '\\' || p[2] == '/');
  return drive;
}

// Path components without empty and "." parts. Backslash separates only on Windows; on Linux it is
// an ordinary file name byte.
std::vector<std::string> pathParts(const std::string& p) {
  std::vector<std::string> parts;
  std::string cur;
  auto flush = [&] {
    if (!cur.empty() && cur != ".") parts.push_back(cur);
    cur.clear();
  };
  for (char c : p) {
    if (c == '/' || (kWindowsPaths && c == '\\')) flush();
    else cur.push_back(c);
  }
  flush();
  return parts;
}

bool sameName(const std::string& a, const std::string& b) {
  if (!kWindowsPaths) return a == b;
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
    if (x != y) return false;
  }
  return true;
}

}  // namespace

std::optional<OpenPlan> planOpenExternal(const std::string& target, const std::string& exeDir,
                                         const std::function<bool(const std::string&)>& exists) {
  if (target.empty()) return std::nullopt;
  for (unsigned char c : target) {
    if (c < 0x20 || c == 0x7F) return std::nullopt;  // newline, NUL, escape ...
  }
  const bool http = iequalsPrefix(target, "http://");
  const bool https = iequalsPrefix(target, "https://");
  if (http || https) {
    const std::size_t hostAt = https ? 8u : 7u;
    if (target.size() <= hostAt) return std::nullopt;  // nothing after the scheme
    const char first = target[hostAt];
    if (first == '/' || first == '?' || first == '#') return std::nullopt;  // no host
    for (unsigned char c : target) {
      if (!isUrlByte(c)) return std::nullopt;
    }
    return OpenPlan{OpenPlan::Kind::Url, target};
  }
  // Not a web URL: only an existing file strictly below the executable's directory.
  if (exeDir.empty() || !isAbsolutePath(target) || !isAbsolutePath(exeDir) || !exists) return std::nullopt;
  const std::vector<std::string> base = pathParts(exeDir);
  const std::vector<std::string> parts = pathParts(target);
  for (const std::string& part : parts) {
    if (part == "..") return std::nullopt;
  }
  for (const std::string& part : base) {
    if (part == "..") return std::nullopt;
  }
  if (parts.size() <= base.size()) return std::nullopt;
  for (std::size_t i = 0; i < base.size(); ++i) {
    if (!sameName(parts[i], base[i])) return std::nullopt;
  }
  if (!exists(target)) return std::nullopt;
  return OpenPlan{OpenPlan::Kind::File, target};
}

// E17 1D.13: see the header. The POSIX side has no such fallback: xdg-open decides there.
std::optional<std::string> notepadFallbackParameters(const OpenPlan& plan, int shellResultCode) {
  if (plan.kind != OpenPlan::Kind::File) return std::nullopt;
  if (shellResultCode != kShellNoAssoc && shellResultCode != kShellAssocIncomplete) return std::nullopt;
  if (plan.target.find('"') != std::string::npos) return std::nullopt;
  const std::size_t slash = plan.target.find_last_of("/\\");
  const std::string name = slash == std::string::npos ? plan.target : plan.target.substr(slash + 1);
  const std::size_t dot = name.find_last_of('.');
  if (dot == std::string::npos) return std::nullopt;
  std::string ext = name.substr(dot);
  for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  if (ext != ".md" && ext != ".txt") return std::nullopt;
  return "\"" + plan.target + "\"";
}

}  // namespace cryostudio

#ifdef _WIN32

#include <windows.h>
// <shobjidl.h> after <windows.h>: IFileDialog / IFileOpenDialog / IFileSaveDialog + the CLSIDs.
#include <shobjidl.h>

namespace cryostudio {
namespace {

std::string toUtf8(const wchar_t* w) {
  if (!w) return {};
  const int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  if (len <= 1) return {};
  std::string s(static_cast<std::size_t>(len - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), len, nullptr, nullptr);
  return s;
}

std::wstring toWide(const std::string& s) {
  if (s.empty()) return {};
  const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  if (len <= 1) return {};
  std::wstring w(static_cast<std::size_t>(len - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), len);
  return w;
}

std::optional<std::string> runDialog(void* owner, bool save, const std::wstring& defName,
                                      const std::vector<FileFilter>& filters,
                                      const std::wstring& defaultExt) {
  // COM per call on the UI thread. RPC_E_CHANGED_MODE means COM was already initialized in another
  // mode — tolerate it (don't uninitialize what we didn't initialize).
  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool didInit = SUCCEEDED(hrInit);

  std::optional<std::string> result;
  IFileDialog* dlg = nullptr;
  const CLSID clsid = save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog;
  const IID iid = save ? IID_IFileSaveDialog : IID_IFileOpenDialog;
  if (SUCCEEDED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, iid,
                                 reinterpret_cast<void**>(&dlg))) &&
      dlg != nullptr) {
    // Keep the wide-string backing storage alive until after SetFileTypes (COMDLG_FILTERSPEC only
    // stores pointers).
    std::vector<std::wstring> wideNames;
    std::vector<std::wstring> widePatterns;
    std::vector<COMDLG_FILTERSPEC> specs;
    wideNames.reserve(filters.size());
    widePatterns.reserve(filters.size());
    specs.reserve(filters.size());
    for (const FileFilter& f : filters) {
      wideNames.push_back(toWide(f.name));
      widePatterns.push_back(toWide(f.pattern));
    }
    for (std::size_t i = 0; i < filters.size(); ++i) {
      specs.push_back({wideNames[i].c_str(), widePatterns[i].c_str()});
    }
    if (!specs.empty()) dlg->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
    if (save && !defaultExt.empty()) dlg->SetDefaultExtension(defaultExt.c_str());
    if (save && !defName.empty()) dlg->SetFileName(defName.c_str());
    if (SUCCEEDED(dlg->Show(static_cast<HWND>(owner)))) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dlg->GetResult(&item)) && item != nullptr) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
          result = toUtf8(path);
          CoTaskMemFree(path);
        }
        item->Release();
      }
    }
    dlg->Release();
  }

  if (didInit) CoUninitialize();
  return result;
}

}  // namespace

std::optional<std::string> openFileDialog(void* owner, const std::vector<FileFilter>& filters) {
  return runDialog(owner, false, L"", filters, L"");
}

std::optional<std::string> saveFileDialog(void* owner, const std::string& defaultName,
                                           const std::vector<FileFilter>& filters,
                                           const std::string& defaultExt) {
  const std::wstring wname = toWide(defaultName);  // UTF-8, as every path here (E17 1A.8)
  return runDialog(owner, true, wname, filters, toWide(defaultExt));
}

std::optional<std::string> openDesignDialog(void* owner) {
  static const std::vector<FileFilter> kDesignFilters = {
      {"Cryo Studio design", "*.cryostudio.json;*.json"},
      {"All files", "*.*"},
  };
  return openFileDialog(owner, kDesignFilters);
}

std::optional<std::string> saveDesignDialog(void* owner, const std::string& defaultName) {
  static const std::vector<FileFilter> kDesignFilters = {
      {"Cryo Studio design", "*.cryostudio.json;*.json"},
      {"All files", "*.*"},
  };
  return saveFileDialog(owner, defaultName, kDesignFilters, "json");
}

// ---- E17 1D.2 (Windows): the exe directory and the shell opener --------------------------------

bool fileExists(const std::string& utf8Path) {
  const std::wstring w = toWide(utf8Path);
  if (w.empty()) return false;
  const DWORD attrs = GetFileAttributesW(w.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::string executableDirectory() {
  std::wstring buf(1024, L'\0');
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0) return {};
    if (n < buf.size()) {
      buf.resize(n);
      break;
    }
    if (buf.size() >= 32768) return {};
    buf.resize(buf.size() * 2);  // truncated: grow and ask again
  }
  const std::size_t cut = buf.find_last_of(L"\\/");
  if (cut == std::wstring::npos || cut == 0) return {};
  buf.resize(cut);
  return toUtf8(buf.c_str());
}

// E17 1D.13: the two result codes the Notepad decision knows are the shell's own. The header
// keeps them as plain ints so the decision is tested on every platform; this holds them equal.
static_assert(kShellNoAssoc == SE_ERR_NOASSOC && kShellAssocIncomplete == SE_ERR_ASSOCINCOMPLETE,
              "notepadFallbackParameters tests ShellExecuteW's result against these two codes");

bool openExternal(const std::string& target) {
  const auto plan = planOpenExternal(target, executableDirectory(), fileExists);
  if (!plan) return false;
  const std::wstring wide = toWide(plan->target);
  if (wide.empty()) return false;
  // COM per call on the UI thread, as runDialog does (ShellExecute may need an apartment for
  // shell extensions); RPC_E_CHANGED_MODE is tolerated and COM is released only if this call
  // initialised it, after both calls below. The target is the one lpFile string; no parameters,
  // no shell command line.
  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool didInit = SUCCEEDED(hrInit);
  const INT_PTR r = reinterpret_cast<INT_PTR>(
      ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
  bool opened = r > 32;
  if (!opened) {
    // E17 1D.13: no program for a .md or .txt file -> Notepad, by its full path in the system
    // folder (nothing named notepad.exe in the current folder or on PATH can take its place),
    // with the path as the one quoted parameter. If Notepad cannot start, the caller goes on.
    const auto params = notepadFallbackParameters(*plan, static_cast<int>(r));
    if (params) {
      std::wstring sys(MAX_PATH, L'\0');
      UINT n = GetSystemDirectoryW(sys.data(), static_cast<UINT>(sys.size()));
      if (n >= sys.size()) {  // the buffer was too small: n is the size needed, with the null
        sys.assign(n, L'\0');
        n = GetSystemDirectoryW(sys.data(), static_cast<UINT>(sys.size()));
      }
      const std::wstring wideParams = toWide(*params);
      if (n > 0 && n < sys.size() && !wideParams.empty()) {
        sys.resize(n);
        const std::wstring notepad = sys + L"\\notepad.exe";
        const INT_PTR np = reinterpret_cast<INT_PTR>(
            ShellExecuteW(nullptr, L"open", notepad.c_str(), wideParams.c_str(), nullptr, SW_SHOWNORMAL));
        opened = np > 32;
      }
    }
  }
  if (didInit) CoUninitialize();
  return opened;
}

}  // namespace cryostudio

#else  // !_WIN32

// POSIX file dialogs via zenity (a separate process, spawned with fork + execvp so no shell is
// involved — filter names and default paths are passed as argv, never interpolated into a command
// line). `owner` is unused: the GTK dialog is its own top-level window. A missing zenity, a user
// cancel, or empty output all map to nullopt, matching the Win32 "cancelled/failed" contract.

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <thread>

namespace cryostudio {
namespace {

// Runs zenity; its stdout (trailing newlines kept) when it exits 0, nullopt otherwise.
std::optional<std::string> runZenityRaw(const std::vector<std::string>& args) {
  int fds[2];
  if (pipe(fds) != 0) return std::nullopt;
  const pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    return std::nullopt;
  }
  if (pid == 0) {  // child: stdout -> pipe, then exec zenity
    dup2(fds[1], STDOUT_FILENO);
    close(fds[0]);
    close(fds[1]);
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    execvp("zenity", argv.data());
    _exit(127);  // zenity not installed
  }
  close(fds[1]);
  std::string out;
  char buf[512];
  ssize_t n;
  while ((n = read(fds[0], buf, sizeof(buf))) > 0) out.append(buf, static_cast<std::size_t>(n));
  close(fds[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return std::nullopt;  // cancel / no zenity
  return out;
}

std::optional<std::string> runZenity(const std::vector<std::string>& args) {
  std::optional<std::string> raw = runZenityRaw(args);
  if (!raw.has_value()) return std::nullopt;
  std::string out = std::move(*raw);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  if (out.empty()) return std::nullopt;
  return out;
}

// "*.a;*.b" (Win32 spec) -> "*.a *.b" (zenity glob list); "*.*" -> "*" (all files).
std::string toZenityPatterns(const std::string& winPattern) {
  std::string p = winPattern;
  for (char& c : p) {
    if (c == ';') c = ' ';
  }
  if (p == "*.*") return "*";
  return p;
}

void appendFilters(std::vector<std::string>& args, const std::vector<FileFilter>& filters) {
  for (const FileFilter& f : filters) {
    args.push_back("--file-filter=" + f.name + " | " + toZenityPatterns(f.pattern));
  }
}

}  // namespace

std::optional<std::string> openFileDialog(void*, const std::vector<FileFilter>& filters) {
  std::vector<std::string> args = {"zenity", "--file-selection", "--title=Open"};
  appendFilters(args, filters);
  return runZenity(args);
}

std::vector<std::string> zenitySaveArgs(const std::string& defaultName,
                                        const std::vector<FileFilter>& filters) {
  std::vector<std::string> args = {"zenity", "--file-selection", "--save", "--confirm-overwrite",
                                   "--title=Save"};
  if (!defaultName.empty()) args.push_back("--filename=" + defaultName);
  appendFilters(args, filters);
  return args;
}

std::string withDefaultExtension(const std::string& path, const std::string& defaultExt) {
  std::string ext = defaultExt;
  if (!ext.empty() && ext.front() == '.') ext.erase(0, 1);
  if (ext.empty()) return path;
  const std::size_t slash = path.find_last_of('/');
  const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  if (name.empty()) return path;  // a directory: nothing to name
  const std::size_t dot = name.find_last_of('.');
  if (dot != std::string::npos && dot > 0) return path;  // it has an extension
  return path + "." + ext;
}

std::optional<std::string> saveFileDialog(void*, const std::string& defaultName,
                                           const std::vector<FileFilter>& filters,
                                           const std::string& defaultExt) {
  std::optional<std::string> path = runZenity(zenitySaveArgs(defaultName, filters));
  if (!path.has_value()) return std::nullopt;
  std::string finalPath = withDefaultExtension(*path, defaultExt);
  struct stat st {};
  const bool finalExists = ::stat(finalPath.c_str(), &st) == 0;
  if (needsReplaceConfirm(*path, finalPath, finalExists)) {
    // zenity --question exits 0 on Yes and 1 on No or when closed; it prints nothing.
    if (!runZenityRaw(zenityReplaceArgs(finalPath)).has_value()) return std::nullopt;
  }
  return finalPath;
}

bool needsReplaceConfirm(const std::string& returned, const std::string& finalPath,
                         bool finalExists) {
  return finalExists && returned != finalPath;
}

std::vector<std::string> zenityReplaceArgs(const std::string& path) {
  const std::size_t slash = path.find_last_of('/');
  const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  return {"zenity", "--question", "--no-markup", "--title=Save",
          "--text=" + name + " already exists. Replace it?"};
}

std::optional<std::string> openDesignDialog(void* owner) {
  static const std::vector<FileFilter> kDesignFilters = {
      {"Cryo Studio design", "*.cryostudio.json;*.json"},
      {"All files", "*.*"},
  };
  return openFileDialog(owner, kDesignFilters);
}

std::optional<std::string> saveDesignDialog(void* owner, const std::string& defaultName) {
  static const std::vector<FileFilter> kDesignFilters = {
      {"Cryo Studio design", "*.cryostudio.json;*.json"},
      {"All files", "*.*"},
  };
  return saveFileDialog(owner, defaultName, kDesignFilters, "json");
}

// ---- E17 1D.2 (Linux): the exe directory and xdg-open, without a shell -------------------------

bool fileExists(const std::string& utf8Path) {
  struct stat st {};
  return !utf8Path.empty() && ::stat(utf8Path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string executableDirectory() {
  std::string buf(1024, '\0');
  for (;;) {
    const ssize_t n = ::readlink("/proc/self/exe", buf.data(), buf.size());
    if (n <= 0) return {};
    if (static_cast<std::size_t>(n) < buf.size()) {
      buf.resize(static_cast<std::size_t>(n));
      break;
    }
    if (buf.size() >= 65536) return {};
    buf.resize(buf.size() * 2);
  }
  const std::size_t cut = buf.find_last_of('/');
  if (cut == std::string::npos || cut == 0) return {};
  buf.resize(cut);
  return buf;
}

bool openExternalWith(const std::string& program, const std::string& target,
                      const std::string& exeDir, int timeoutMs) {
  const auto plan = planOpenExternal(target, exeDir, fileExists);
  if (!plan || program.empty()) return false;
  // argv = {program, target}: the target is exactly one argument and no shell parses it.
  std::vector<char*> argv = {const_cast<char*>(program.c_str()), const_cast<char*>(plan->target.c_str()),
                             nullptr};
  const int devNull = ::open("/dev/null", O_RDWR | O_CLOEXEC);
  // Looked up before the fork so the child makes only async-signal-safe calls.
  const long maxFdQuery = sysconf(_SC_OPEN_MAX);
  const int maxFd = maxFdQuery > 0 && maxFdQuery < 1048576 ? static_cast<int>(maxFdQuery) : 4096;
  const pid_t pid = fork();
  if (pid < 0) {
    if (devNull >= 0) ::close(devNull);
    return false;
  }
  if (pid == 0) {  // child: no terminal I/O, then exec the opener
    if (devNull >= 0) {
      dup2(devNull, STDIN_FILENO);
      dup2(devNull, STDOUT_FILENO);
      dup2(devNull, STDERR_FILENO);
      // If the parent had a stdio descriptor closed, open() may have returned one of 0-2 itself: dup2 onto
      // itself keeps O_CLOEXEC, so clear it or that stdio descriptor vanishes at exec.
      if (devNull <= STDERR_FILENO) fcntl(devNull, F_SETFD, 0);
    }
    // The opener must not inherit any parent descriptor (a session lock held by flock would outlive
    // the app): close everything from 3 up, close_range first, a loop where it is unavailable.
#ifdef __linux__
    if (close_range(3, ~0U, 0) != 0)
#endif
    {
      for (int fd = 3; fd < maxFd; ++fd) ::close(fd);
    }
    execvp(argv[0], argv.data());
    _exit(127);  // opener not installed
  }
  if (devNull >= 0) ::close(devNull);
  // xdg-open normally returns within milliseconds. Wait a bounded time for its status so a missing
  // opener or "no handler" reaches the caller; a still-running opener (a browser it started in the
  // foreground) counts as success and is reaped by a detached thread.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  for (;;) {
    int status = 0;
    const pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == pid) return WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (r < 0) return false;
    if (std::chrono::steady_clock::now() >= deadline) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  std::thread([pid] {
    int status = 0;
    waitpid(pid, &status, 0);
  }).detach();
  return true;
}

bool openExternal(const std::string& target) {
  return openExternalWith("xdg-open", target, executableDirectory());
}

}  // namespace cryostudio

#endif
