// export_write.cpp — see export_write.hpp.
#include "export_write.hpp"

#include "cryo/app/project_file_io.hpp"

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

}  // namespace cryostudio
