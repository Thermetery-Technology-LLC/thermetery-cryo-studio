// ============================================================================================
// export_write.hpp — the one write path of every export file (E17 1C.7, review finding X2).
//
// File > Export (writeExportBytes in window_app.cpp: CSV, VTK and PNG), the sweep CSV and the
// headless --export-dir writers of --run-plate and --run-cycle all write through
// writeExportFileAtomic. It is the 1A atomic save (cryo::app::writeProjectFileAtomic): the bytes
// go to a temporary file in the destination's directory, are flushed, and the temporary file is
// renamed over the final name. Binary: the CSV is LF-only with a BOM and the VTK and PNG payloads
// hold every byte value.
//
// On a failed write the destination keeps its earlier bytes (or stays absent), no partial file
// sits under the final name and the temporary file is removed. docs/export-formats.md, "Rules
// for every file".
// ============================================================================================
#pragma once

#include <string>

namespace cryostudio {

/// Writes `bytes` to `utf8Path` through a temporary file and a rename. True on success. On
/// failure returns false and sets `error` to one line naming the step that failed (for example
/// "cannot create temporary file: No such file or directory"); never throws.
bool writeExportFileAtomic(const std::string& utf8Path, const std::string& bytes,
                           std::string& error);

}  // namespace cryostudio
