// ============================================================================================
// win32_dialog.hpp — native Win32 file open/save dialogs (IFileOpenDialog / IFileSaveDialog).
//
// Thin COM wrapper used by File > Open / File > Save. Returns a UTF-8 path (or nullopt if the user
// cancelled / the dialog failed). `owner` is the GLFW window's HWND (may be null). Non-Windows
// builds use zenity (see win32_dialog.cpp).
//
// N5.2: filters are parameterized. FileFilter::pattern is the Win32 spec form passed straight to
// IFileDialog::SetFileTypes, e.g. "*.cryostudio.json;*.json" or "*.stl". openFileDialog /
// saveFileDialog are the general entry points (any caller supplies its own filter list);
// openDesignDialog / saveDesignDialog are thin wrappers over them with the design filters, kept
// with their exact original signatures so existing window-shell callers compile unchanged. N7 will
// pass an STL filter through the general entry points directly — no STL-specific wrapper needed.
// ============================================================================================
#pragma once

#include <functional>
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

// ---- E17 1D.2: opening links and local files in the system's own program ----------------------
//
// openExternal never passes a string to a shell. The decision of what would be opened
// (planOpenExternal, pure) is separate from the act of opening it. A target is accepted only as
//   * an http:// or https:// URL, printable ASCII without space and without any of  " ' ` \ < > ^ | { }
//   * or an absolute path to an existing file strictly under the executable's directory
//     (no "." or ".." component; symbolic links are not resolved).
// Anything else, and any control character, is refused and nothing is started. An accepted target
// reaches the system as ONE argument: Linux execvp("xdg-open", {"xdg-open", target}); Windows one
// wide string as lpFile of ShellExecuteW with no parameters. Spaces, quotes and shell characters
// in a path are therefore plain bytes of that one argument. Callers pass only constant table
// entries (ui/help_links) and exe-relative paths, never user text.
// E17 1D.13, the one exception on Windows: when the shell reports that no program is associated
// with a planned .md or .txt FILE, openExternal starts Notepad by its full path from the system
// folder, with the path as the one quoted parameter (notepadFallbackParameters). The rule holds:
// no shell command line is built, the program is a fixed path and not a lookup, and the parameter
// is the already accepted path in double quotes, which a Windows file name cannot contain.
struct OpenPlan {
  enum class Kind { Url, File };
  Kind kind;
  std::string target;  // the caller's string, unchanged
};
std::optional<OpenPlan> planOpenExternal(const std::string& target, const std::string& exeDir,
                                         const std::function<bool(const std::string&)>& exists);

// E17 1D.13: the parameter text for Notepad when the system opener failed for a planned file.
// `shellResultCode` is the failed ShellExecuteW result as an int (no Windows constants, so this
// compiles and is tested on both platforms). Notepad is wanted only when the plan is a File, the
// code is kShellNoAssoc or kShellAssocIncomplete (no other failure), the file name ends in .md or
// .txt (any case) and the path holds no double quote. The text is the path between double quotes.
// POSIX is unchanged on purpose: xdg-open decides there.
inline constexpr int kShellNoAssoc = 31;          // SE_ERR_NOASSOC
inline constexpr int kShellAssocIncomplete = 27;  // SE_ERR_ASSOCINCOMPLETE
std::optional<std::string> notepadFallbackParameters(const OpenPlan& plan, int shellResultCode);

// True when `utf8Path` names an existing regular file.
bool fileExists(const std::string& utf8Path);

// UTF-8 directory of the running executable (no trailing separator); empty when it cannot be
// found. Windows: GetModuleFileNameW. Linux: /proc/self/exe.
std::string executableDirectory();

// Plan, then hand the target to the system opener. True when the opener was started and did not
// report failure (Linux: xdg-open exited 0, or was still running after 1.5 s; Windows: ShellExecuteW
// returned above 32). False means nothing visible happened and the caller shows its fallback.
bool openExternal(const std::string& target);

#ifndef _WIN32
// The Linux path of openExternal with the opener program chosen by the caller (tests pass a script
// that records its arguments; openExternal passes "xdg-open"). `program` is looked up on PATH.
bool openExternalWith(const std::string& program, const std::string& target,
                      const std::string& exeDir, int timeoutMs = 1500);

// ---- E17 1C.7 (review note X5): the POSIX save dialog -------------------------------------------
// saveFileDialog off Windows runs zenity with zenitySaveArgs(defaultName, filters) and passes the
// name it returns through withDefaultExtension, as the Win32 IFileSaveDialog confirms an overwrite
// and applies SetDefaultExtension. Both serve every export and Save As of a design.

// argv of the zenity call: --file-selection --save --confirm-overwrite --title=Save, then
// --filename=<defaultName> when it is not empty, then one --file-filter per filter. zenity 4
// always confirms and ignores --confirm-overwrite with a deprecation note; zenity 3 needs it.
std::vector<std::string> zenitySaveArgs(const std::string& defaultName,
                                        const std::vector<FileFilter>& filters);

// `path` with "." + defaultExt appended when its last component (after the last '/') has no '.'
// past its first character and defaultExt is not empty; a leading '.' of defaultExt is not
// doubled. Otherwise `path` unchanged.
std::string withDefaultExtension(const std::string& path, const std::string& defaultExt);

// zenity asked about an overwrite only for the name it returned. When withDefaultExtension
// changed that name (`returned` != `finalPath`) and `finalPath` exists, the user has not yet been
// asked about it: true, and saveFileDialog then asks with zenityReplaceArgs(finalPath) and returns
// nothing on No or cancel. False when the name was not extended (zenity already asked) or the
// extended file does not exist.
bool needsReplaceConfirm(const std::string& returned, const std::string& finalPath,
                         bool finalExists);

// argv of that question: zenity --question --title=Save --text=<last component of path> already
// exists. Replace it? (no markup: --no-markup, so a name with '<' or '&' is shown as it is).
std::vector<std::string> zenityReplaceArgs(const std::string& path);
#endif

}  // namespace cryostudio
