// ============================================================================================
// file_dialog_test.cpp — E17 1C.7 (review note X5): the POSIX save dialog's zenity arguments and
// the default-extension rule (win32_dialog.hpp). The dialog itself needs a desktop and is not
// opened; the argument list and the name rule are pure. The Win32 dialog is unchanged and is
// compile-checked only, so on Windows this test has nothing to run.
// ============================================================================================
#include <cstdio>
#include <string>
#include <vector>

#include "win32_dialog.hpp"

namespace {
int failures = 0;
[[maybe_unused]] void check(bool condition, const std::string& message) {
  if (!condition) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  }
}
}  // namespace

int main() {
#ifndef _WIN32
  using cryostudio::withDefaultExtension;
  using cryostudio::zenitySaveArgs;

  // ---- the zenity argv: overwrite confirmation, the default name, the filters -----------------
  const std::vector<std::string> args = zenitySaveArgs(
      "plate-summary-2026-11-24.csv",
      {{"CSV (comma-separated)", "*.csv"}, {"All files (*.*)", "*.*"}});
  const std::vector<std::string> expected = {"zenity",
                                             "--file-selection",
                                             "--save",
                                             "--confirm-overwrite",
                                             "--title=Save",
                                             "--filename=plate-summary-2026-11-24.csv",
                                             "--file-filter=CSV (comma-separated) | *.csv",
                                             "--file-filter=All files (*.*) | *"};
  check(args == expected, "args: the export dialog's argv is pinned");
  const std::vector<std::string> design =
      zenitySaveArgs("", {{"Cryo Studio design", "*.cryostudio.json;*.json"}});
  check(design == std::vector<std::string>{"zenity", "--file-selection", "--save",
                                           "--confirm-overwrite", "--title=Save",
                                           "--file-filter=Cryo Studio design | *.cryostudio.json *.json"},
        "args: no default name, no --filename; the Save As design filter");

  // ---- the default extension ----------------------------------------------------------------
  check(withDefaultExtension("/home/u/summary", "csv") == "/home/u/summary.csv",
        "ext: a name without an extension gets the default");
  check(withDefaultExtension("/home/u/summary.csv", "csv") == "/home/u/summary.csv",
        "ext: a name with the extension is unchanged");
  check(withDefaultExtension("/home/u/summary.txt", "csv") == "/home/u/summary.txt",
        "ext: a name with another extension is kept as typed");
  check(withDefaultExtension("/home/u.d/summary", "vtk") == "/home/u.d/summary.vtk",
        "ext: a dot in a directory name does not count");
  check(withDefaultExtension("/home/u/.hidden", "png") == "/home/u/.hidden.png",
        "ext: a leading dot alone is not an extension");
  check(withDefaultExtension("/home/u/design", ".json") == "/home/u/design.json",
        "ext: a leading dot of the default is not doubled");
  check(withDefaultExtension("/home/u/summary", "") == "/home/u/summary",
        "ext: no default extension, no change");
  check(withDefaultExtension("/home/u/", "csv") == "/home/u/", "ext: a directory is unchanged");
#endif
  if (failures != 0) {
    std::fprintf(stderr, "file_dialog: %d check(s) failed\n", failures);
    return 1;
  }
  std::printf("file_dialog: all checks passed\n");
  return 0;
}
