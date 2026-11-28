// ============================================================================================
// export_write_test.cpp — E17 1C.7 (review finding X2): every export write goes through a
// temporary file in the destination directory and a rename (export_write.hpp).
//
// Pinned: a write into a directory that does not exist fails and creates nothing; an overwrite
// replaces the bytes; an overwrite that fails (a directory the process may not write to, and a
// write cut off by the file-size limit, the reviewer's demonstration) keeps the earlier file's
// bytes, leaves no partial file under the final name and no temporary file behind. The two
// failing overwrites use POSIX means (chmod, setrlimit); the Windows branch of the shared writer
// is compile-checked only.
// ============================================================================================
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>

#include "export_write.hpp"

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (!condition) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  }
}

std::string readAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

[[maybe_unused]] void writePlain(const fs::path& p, const std::string& bytes) {
  std::ofstream out(p, std::ios::binary);
  out << bytes;
}

/// Only `keep` (by file name) may be in `dir`: no temporary file is left behind.
bool onlyEntry(const fs::path& dir, const std::string& keep) {
  std::error_code ec;
  for (const fs::directory_entry& e : fs::directory_iterator(dir, ec))
    if (e.path().filename().string() != keep) return false;
  return !ec;
}

std::string utf8(const fs::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

}  // namespace

int main() {
  std::error_code ec;
  const fs::path root = fs::temp_directory_path(ec) /
                        ("cryo-export-write-test-" + std::to_string(
#ifdef _WIN32
                                                         0
#else
                                                         static_cast<long long>(getpid())
#endif
                                                         ));
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);
  check(!ec, "setup: the test directory is created");

  // ---- a directory that does not exist: false, an error, nothing created --------------------
  {
    const fs::path missingDir = root / "no-such-dir";
    const fs::path target = missingDir / "plate_summary.csv";
    std::string error;
    check(!cryostudio::writeExportFileAtomic(utf8(target), "a,b\n", error),
          "missing dir: the write fails");
    check(!error.empty(), "missing dir: the error is set");
    check(error.find("project") == std::string::npos,
          "missing dir: the export error does not call the file a project: " + error);
    check(!fs::exists(missingDir), "missing dir: the directory is not created");
    check(fs::is_empty(root, ec), "missing dir: nothing written anywhere");
  }

  // ---- a new file and a successful overwrite ------------------------------------------------
  const fs::path dir = root / "out";
  fs::create_directories(dir, ec);
  const fs::path target = dir / "temperature_field.vtk";
  {
    std::string error;
    static const char kFirst[] = "\xEF\xBB\xBF# a\n\0\xFF\r\ntail";
    const std::string first(kFirst, sizeof(kFirst) - 1);  // a NUL and every byte kept
    check(cryostudio::writeExportFileAtomic(utf8(target), first, error) && error.empty(),
          "new file: the write succeeds");
    check(readAll(target) == first, "new file: the bytes are written unchanged (binary)");
    const std::string second = "second version\n";
    check(cryostudio::writeExportFileAtomic(utf8(target), second, error),
          "overwrite: the write succeeds");
    check(readAll(target) == second, "overwrite: the new bytes replace the old");
    check(onlyEntry(dir, "temperature_field.vtk"), "overwrite: no temporary file is left");
  }

#ifndef _WIN32
  const std::string earlier = "earlier good export\n";
  writePlain(target, earlier);

  // ---- an overwrite that fails: the directory may not be written to -------------------------
  if (geteuid() != 0) {  // root writes anywhere; the size-limit case below still runs
    chmod(dir.c_str(), 0555);
    std::string error;
    check(!cryostudio::writeExportFileAtomic(utf8(target), "replacement\n", error),
          "read-only dir: the overwrite fails");
    check(!error.empty(), "read-only dir: the error is set");
    chmod(dir.c_str(), 0755);
    check(readAll(target) == earlier, "read-only dir: the earlier bytes are kept");
    check(onlyEntry(dir, "temperature_field.vtk"), "read-only dir: no temporary file is left");
  }

  // ---- an overwrite cut off partway: the file-size limit (the reviewer's ulimit -f case) ----
  {
    struct rlimit saved {};
    getrlimit(RLIMIT_FSIZE, &saved);
    void (*previous)(int) = std::signal(SIGXFSZ, SIG_IGN);
    struct rlimit small = saved;
    small.rlim_cur = 4096;
    const bool limited = setrlimit(RLIMIT_FSIZE, &small) == 0;
    check(limited, "size limit: setrlimit(RLIMIT_FSIZE) applies");
    std::string error;
    const std::string big(100000, 'x');
    const bool wrote = cryostudio::writeExportFileAtomic(utf8(target), big, error);
    setrlimit(RLIMIT_FSIZE, &saved);
    std::signal(SIGXFSZ, previous);
    if (limited) {
      check(!wrote, "size limit: the overwrite fails");
      check(!error.empty(), "size limit: the error is set: " + error);
      check(readAll(target) == earlier,
            "size limit: the earlier bytes are kept, no cut-off file under the final name");
      check(onlyEntry(dir, "temperature_field.vtk"), "size limit: no temporary file is left");
    }
  }
#endif

  // nativeArgToUtf8: on POSIX a path argument is bytes already and comes back unchanged
  // (non-UTF-8 bytes included); on Windows it is MultiByteToWideChar(CP_ACP) then UTF-8.
#ifndef _WIN32
  {
    const std::string ascii = "out/dir";
    const std::string utf8Name = "/tmp/\xE7\x94\xA8\xE6\x88\xB7/out";
    const std::string rawBytes = "/tmp/\xD3\xC3\xBB\xA7/\x80";
    check(cryostudio::nativeArgToUtf8(ascii) == std::optional<std::string>(ascii),
          "native arg: ASCII is unchanged");
    check(cryostudio::nativeArgToUtf8(utf8Name) == std::optional<std::string>(utf8Name),
          "native arg: UTF-8 bytes are unchanged");
    check(cryostudio::nativeArgToUtf8(rawBytes) == std::optional<std::string>(rawBytes),
          "native arg: other bytes are unchanged on POSIX");
    check(cryostudio::nativeArgToUtf8("") == std::optional<std::string>(""),
          "native arg: empty stays empty");
  }
#endif

  // ---- exportDirectoryExists (E17 1C.8): the --export-dir check of --run-plate, --run-plate-loop
  // and --run-cycle -----------------------------------------------------------------------------
  {
    check(cryostudio::exportDirectoryExists(utf8(dir)),
          "export dir: an existing directory is found");
    check(!cryostudio::exportDirectoryExists(utf8(root / "no-such-dir")),
          "export dir: a missing directory is refused");
    check(!cryostudio::exportDirectoryExists(utf8(target)),
          "export dir: a file that is not a directory is refused");
    check(!cryostudio::exportDirectoryExists(""), "export dir: an empty argument is refused");
#ifndef _WIN32
    // On POSIX the argument is bytes already and nativeArgToUtf8 passes it through unchanged, so
    // a UTF-8 name reaches the filesystem as given. (On Windows the argument is in the ANSI code
    // page and a real double-byte directory needs a Windows machine; not run here.)
    const fs::path utf8Dir = root / fs::path(std::u8string(u8"\u7528\u6237-\u00E9t\u00E9"));
    fs::create_directories(utf8Dir, ec);
    check(!ec, "export dir: the non-ASCII directory is created");
    check(cryostudio::exportDirectoryExists(utf8(utf8Dir)),
          "export dir: a directory with non-ASCII UTF-8 characters is found");
    check(!cryostudio::exportDirectoryExists(utf8(utf8Dir) + "-missing"),
          "export dir: a missing non-ASCII directory is refused");
    std::string error;
    check(cryostudio::writeExportFileAtomic(utf8(utf8Dir / "sweep.csv"), "a\n", error),
          "export dir: a file is written into the non-ASCII directory");
#endif
  }

  fs::remove_all(root, ec);
  if (failures != 0) {
    std::fprintf(stderr, "export_write: %d check(s) failed\n", failures);
    return 1;
  }
  std::printf("export_write: all checks passed\n");
  return 0;
}
