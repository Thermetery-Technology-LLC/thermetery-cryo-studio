#pragma once
#include <string>
namespace cryo::app {
class AppState;
// Encodes before touching the destination, then replaces it with a flushed same-directory
// temporary file. Paths are UTF-8 (the native dialog contract). Failures preserve the previous
// destination and remove the temporary file.
bool saveDesignFileAtomic(const AppState& app, const std::string& path, std::string& error);
bool writeProjectFileAtomic(const std::string& path, const std::string& bytes, std::string& error);
}  // namespace cryo::app
