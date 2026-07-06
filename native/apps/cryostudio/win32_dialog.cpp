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

std::optional<std::string> runDialog(void* owner, bool save, const std::wstring& defName) {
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
    const COMDLG_FILTERSPEC filters[] = {{L"Cryo Studio design (*.json)", L"*.json"},
                                         {L"All files (*.*)", L"*.*"}};
    dlg->SetFileTypes(2, filters);
    dlg->SetDefaultExtension(L"json");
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

std::optional<std::string> openDesignDialog(void* owner) { return runDialog(owner, false, L""); }

std::optional<std::string> saveDesignDialog(void* owner, const std::string& defaultName) {
  const std::wstring wname(defaultName.begin(), defaultName.end());  // ASCII default names only
  return runDialog(owner, true, wname);
}

}  // namespace cryostudio

#else  // !_WIN32

namespace cryostudio {
std::optional<std::string> openDesignDialog(void*) { return std::nullopt; }
std::optional<std::string> saveDesignDialog(void*, const std::string&) { return std::nullopt; }
}  // namespace cryostudio

#endif
