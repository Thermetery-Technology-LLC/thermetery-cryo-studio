#include "cryo/app/app_state.hpp"
#include "cryo/app/project_file_io.hpp"
#include "golden.hpp"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
std::string read(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void run() {
  namespace fs = std::filesystem;
  using cryo::testing::check;
  const auto directory = fs::temp_directory_path() / "cryo-project-save-atomic-test";
  fs::create_directories(directory);
  const auto destination = directory / "project.design.json";
  const std::string original = "previous project bytes\n";
  std::string error;
  check(cryo::app::writeProjectFileAtomic(destination.string(), original, error), "atomic save creates a project", error);
  check(read(destination) == original, "atomic save writes exact bytes");

  cryo::app::AppState app;
  app.plate.material.name = std::string(1, static_cast<char>(0xff));
  check(!cryo::app::saveDesignFileAtomic(app, destination.string(), error) && !error.empty() &&
      read(destination) == original, "serialization failure preserves the existing project before opening any output file");

#ifdef _WIN32
  HANDLE locked = CreateFileW(destination.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  check(locked != INVALID_HANDLE_VALUE, "test locks the destination against replacement");
  if (locked != INVALID_HANDLE_VALUE) {
    check(!cryo::app::writeProjectFileAtomic(destination.string(), "replacement", error) &&
        read(destination) == original, "replacement failure preserves previous project bytes");
    CloseHandle(locked);
  }
#endif
  std::size_t files = 0;
  for (const auto& entry : fs::directory_iterator(directory)) {
    (void)entry;
    ++files;
  }
  check(files == 1, "failed saves leave no temporary files behind");
  check(cryo::app::writeProjectFileAtomic(destination.string(), "replacement", error) &&
      read(destination) == "replacement", "successful save atomically replaces an existing project");
  app.plate.material.name = "Copper";
  check(cryo::app::saveDesignFileAtomic(app, destination.string(), error) &&
      read(destination).find("cryo-studio") != std::string::npos,
      "shared design save helper writes a complete encoded project");
  const auto unicodeDestination = directory / fs::path(u8"冷板项目.design.json");
  const auto utf8 = unicodeDestination.u8string();
  const std::string unicodePath(reinterpret_cast<const char*>(utf8.data()), utf8.size());
  check(cryo::app::writeProjectFileAtomic(unicodePath, original, error) && read(unicodeDestination) == original,
      "UTF-8 dialog paths save exact bytes to a Unicode filename", error);
  check(cryo::app::writeProjectFileAtomic(unicodePath, "Unicode replacement", error) &&
      read(unicodeDestination) == "Unicode replacement", "Unicode destinations support atomic replacement", error);
  fs::remove(unicodeDestination);
  fs::remove(destination);
  fs::remove(directory);
}
}
int main() {
  try { run(); } catch (const std::exception& error) { cryo::testing::fail("atomic project save test threw", error.what()); }
  return cryo::testing::exitCode();
}
