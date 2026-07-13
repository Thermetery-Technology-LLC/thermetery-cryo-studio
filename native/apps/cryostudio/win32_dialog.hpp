// ============================================================================================
// win32_dialog.hpp — native Win32 file open/save dialogs (IFileOpenDialog / IFileSaveDialog).
//
// Thin COM wrapper used by File > Open / File > Save. Returns a UTF-8 path (or nullopt if the user
// cancelled / the dialog failed). `owner` is the GLFW window's HWND (may be null). Non-Windows
// builds return nullopt (the app is Windows-only, but the guard keeps the TU portable).
//
// N5.2: filters are parameterized. FileFilter::pattern is the Win32 spec form passed straight to
// IFileDialog::SetFileTypes, e.g. "*.cryostudio.json;*.json" or "*.stl". openFileDialog /
// saveFileDialog are the general entry points (any caller supplies its own filter list);
// openDesignDialog / saveDesignDialog are thin wrappers over them with the design filters, kept
// with their exact original signatures so existing window-shell callers compile unchanged. N7 will
// pass an STL filter through the general entry points directly — no STL-specific wrapper needed.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace cryostudio {

// One entry of a Win32 file-type filter. `pattern` is the Win32 spec form, e.g.
// "*.cryostudio.json;*.json" (multiple masks separated by ';') or "*.*".
struct FileFilter {
  std::string name;
  std::string pattern;
};

// General entry points (N5.2): caller supplies the filter list.
std::optional<std::string> openFileDialog(void* owner, const std::vector<FileFilter>& filters);
std::optional<std::string> saveFileDialog(void* owner, const std::string& defaultName,
                                           const std::vector<FileFilter>& filters,
                                           const std::string& defaultExt);

// Design-file wrappers (unchanged signatures) — thin calls into the general entry points above
// with the Cryo Studio design filters.
std::optional<std::string> openDesignDialog(void* owner);
std::optional<std::string> saveDesignDialog(void* owner, const std::string& defaultName);

}  // namespace cryostudio
