#include "cryo/app/project_file_io.hpp"
#include "cryo/app/app_state.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <filesystem>
#include <memory>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace cryo::app {
namespace {
std::atomic<unsigned long long> temporaryCounter{0};
std::string systemFailure(const char* action, int code) {
  return std::string(action) + ": " + std::error_code(code, std::system_category()).message();
}
}  // namespace

bool writeProjectFileAtomic(const std::string& path, const std::string& bytes, std::string& error) {
  error.clear();
  std::filesystem::path temporary;
  bool temporaryOwned = false;
  try {
    const std::filesystem::path destination(std::u8string(path.begin(), path.end()));
#ifdef _WIN32
    const auto processId = GetCurrentProcessId();
#else
    const auto processId = getpid();
#endif
    temporary = destination;
    temporary += ".cryo-tmp-" + std::to_string(processId) + "-" + std::to_string(++temporaryCounter);
    auto cleanup = [&]() { std::error_code ignored; std::filesystem::remove(temporary, ignored); };
#ifdef _WIN32
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      error = systemFailure("Cannot create project temporary file", static_cast<int>(GetLastError()));
      return false;
    }
    temporaryOwned = true;
    std::unique_ptr<void, decltype(&CloseHandle)> scopedFile(file, CloseHandle);
    bool good = true;
    std::size_t offset = 0;
    while (offset < bytes.size()) {
      const DWORD count = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - offset, 1024 * 1024));
      DWORD written = 0;
      if (!WriteFile(file, bytes.data() + offset, count, &written, nullptr) || written != count) {
        error = systemFailure("Cannot write project temporary file", static_cast<int>(GetLastError()));
        good = false;
        break;
      }
      offset += written;
    }
    if (good && !FlushFileBuffers(file)) {
      error = systemFailure("Cannot flush project temporary file", static_cast<int>(GetLastError()));
      good = false;
    }
    if (!CloseHandle(scopedFile.release()) && good) {
      error = systemFailure("Cannot close project temporary file", static_cast<int>(GetLastError()));
      good = false;
    }
    if (!good) { cleanup(); return false; }
    if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      error = systemFailure("Cannot replace project file", static_cast<int>(GetLastError()));
      cleanup(); return false;
    }
#else
    const int file = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (file < 0) { error = systemFailure("Cannot create project temporary file", errno); return false; }
    temporaryOwned = true;
    struct ScopedFile {
      int value;
      ~ScopedFile() { if (value >= 0) close(value); }
    } scopedFile{file};
    bool good = true;
    std::size_t offset = 0;
    while (offset < bytes.size()) {
      const auto written = write(file, bytes.data() + offset, bytes.size() - offset);
      if (written < 0 && errno == EINTR) continue;
      if (written <= 0) { error = systemFailure("Cannot write project temporary file", errno); good = false; break; }
      offset += static_cast<std::size_t>(written);
    }
    if (good && fsync(file) != 0) { error = systemFailure("Cannot flush project temporary file", errno); good = false; }
    const int closed = close(scopedFile.value);
    scopedFile.value = -1;
    if (closed != 0 && good) { error = systemFailure("Cannot close project temporary file", errno); good = false; }
    if (!good) { cleanup(); return false; }
    std::error_code replaced;
    std::filesystem::rename(temporary, destination, replaced);
    if (replaced) { error = "Cannot replace project file: " + replaced.message(); cleanup(); return false; }
#endif
    return true;
  } catch (const std::exception& exception) {
    error = exception.what();
    if (temporaryOwned) { std::error_code ignored; std::filesystem::remove(temporary, ignored); }
    return false;
  }
}

bool saveDesignFileAtomic(const AppState& app, const std::string& path, std::string& error) {
  try {
    // E17 1B.7 ([F] ruling 49, K1): the backing document takes the save's patch only when the
    // write succeeded, so a failed save leaves it, and every later save's bytes, as they were.
    return app.writeDesignWith(
        [&](const std::string& bytes) { return writeProjectFileAtomic(path, bytes, error); });
  } catch (const std::exception& exception) {
    error = std::string("Cannot encode project: ") + exception.what();
    return false;
  }
}
}  // namespace cryo::app
