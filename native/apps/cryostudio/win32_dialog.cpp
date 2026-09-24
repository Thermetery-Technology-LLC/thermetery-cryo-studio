// ============================================================================================
// win32_dialog.cpp — see win32_dialog.hpp.
// ============================================================================================
#include "win32_dialog.hpp"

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
  const std::wstring wname(defaultName.begin(), defaultName.end());  // ASCII default names only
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

}  // namespace cryostudio

#else  // !_WIN32

// POSIX file dialogs via zenity (a separate process, spawned with fork + execvp so no shell is
// involved — filter names and default paths are passed as argv, never interpolated into a command
// line). `owner` is unused: the GTK dialog is its own top-level window. A missing zenity, a user
// cancel, or empty output all map to nullopt, matching the Win32 "cancelled/failed" contract.

#include <sys/wait.h>
#include <unistd.h>

namespace cryostudio {
namespace {

std::optional<std::string> runZenity(const std::vector<std::string>& args) {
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

std::optional<std::string> saveFileDialog(void*, const std::string& defaultName,
                                           const std::vector<FileFilter>& filters,
                                           const std::string& /*defaultExt*/) {
  std::vector<std::string> args = {"zenity", "--file-selection", "--save", "--title=Save"};
  if (!defaultName.empty()) args.push_back("--filename=" + defaultName);
  appendFilters(args, filters);
  return runZenity(args);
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

}  // namespace cryostudio

#endif
