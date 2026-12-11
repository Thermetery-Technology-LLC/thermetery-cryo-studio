// export_write.cpp — see export_write.hpp.
#include "export_write.hpp"

#include <climits>
#include <cstddef>
#include <filesystem>
#include <system_error>

#include "cryo/app/project_file_io.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace cryostudio {

bool writeExportFileAtomic(const std::string& utf8Path, const std::string& bytes,
                           std::string& error) {
  error.clear();
  std::string detail;
  if (cryo::app::writeProjectFileAtomic(utf8Path, bytes, detail)) return true;
  // writeProjectFileAtomic is the design save's writer and names its steps "project ... file";
  // an export is not a project file, so that word is dropped from the step name.
  static const std::string kProject = "project ";
  const std::size_t at = detail.find(kProject);
  if (at != std::string::npos) detail.erase(at, kProject.size());
  if (!detail.empty()) detail[0] = static_cast<char>(detail[0] == 'C' ? 'c' : detail[0]);
  error = detail.empty() ? std::string("cannot write the file") : detail;
  return false;
}

std::optional<std::string> nativeArgToUtf8(const std::string& arg) {
#ifdef _WIN32
  if (arg.empty()) return std::string();
  if (arg.size() > static_cast<std::size_t>(INT_MAX)) return std::nullopt;
  const int narrowLen = static_cast<int>(arg.size());
  const int wideLen =
      MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, arg.data(), narrowLen, nullptr, 0);
  if (wideLen <= 0) return std::nullopt;
  std::wstring wide(static_cast<std::size_t>(wideLen), L'\0');
  if (MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, arg.data(), narrowLen, wide.data(),
                          wideLen) != wideLen) {
    return std::nullopt;
  }
  const int utf8Len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), wideLen,
                                          nullptr, 0, nullptr, nullptr);
  if (utf8Len <= 0) return std::nullopt;
  std::string utf8(static_cast<std::size_t>(utf8Len), '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), wideLen, utf8.data(),
                          utf8Len, nullptr, nullptr) != utf8Len) {
    return std::nullopt;
  }
  return utf8;
#else
  return arg;
#endif
}

bool exportDirectoryExists(const std::string& arg) {
  const std::optional<std::string> utf8Path = nativeArgToUtf8(arg);
  if (!utf8Path.has_value()) return false;
  try {
    const std::filesystem::path dir(std::u8string(utf8Path->begin(), utf8Path->end()));
    std::error_code ec;
    return std::filesystem::is_directory(dir, ec);
  } catch (...) {
    return false;
  }
}

}  // namespace cryostudio
