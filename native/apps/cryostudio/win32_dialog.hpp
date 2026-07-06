// ============================================================================================
// win32_dialog.hpp — native Win32 file open/save dialogs (IFileOpenDialog / IFileSaveDialog).
//
// Thin COM wrapper used by File > Open / File > Save. Returns a UTF-8 path (or nullopt if the user
// cancelled / the dialog failed). `owner` is the GLFW window's HWND (may be null). Non-Windows
// builds return nullopt (the app is Windows-only, but the guard keeps the TU portable).
// ============================================================================================
#pragma once

#include <optional>
#include <string>

namespace cryostudio {

std::optional<std::string> openDesignDialog(void* owner);
std::optional<std::string> saveDesignDialog(void* owner, const std::string& defaultName);

}  // namespace cryostudio
