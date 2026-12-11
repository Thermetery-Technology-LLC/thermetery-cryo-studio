// ============================================================================================
// export_write.hpp — the one write path of every export file (E17 1C.7, review finding X2).
//
// File > Export (writeExportBytes in window_app.cpp: CSV, VTK and PNG), the sweep CSV
// (--dump-sweep-csv) and the headless --export-dir writers of --run-plate and --run-cycle all
// write through writeExportFileAtomic. It is the 1A atomic save
// (cryo::app::writeProjectFileAtomic): the bytes
// go to a temporary file in the destination's directory, are flushed, and the temporary file is
// renamed over the final name. Binary: the CSV is LF-only with a BOM and the VTK and PNG payloads
// hold every byte value.
//
// On a failed write the destination keeps its earlier bytes (or stays absent), no partial file
// sits under the final name and the temporary file is removed. docs/export-formats.md, "Rules
// for every file".
// ============================================================================================
#pragma once

#include <optional>
#include <string>

namespace cryostudio {

/// Writes `bytes` to `utf8Path` through a temporary file and a rename. True on success. On
/// failure returns false and sets `error` to one line naming the step that failed (for example
/// "cannot create temporary file: No such file or directory"); never throws.
bool writeExportFileAtomic(const std::string& utf8Path, const std::string& bytes,
                           std::string& error);

/// A path argument of the command line in the encoding writeExportFileAtomic reads (UTF-8).
/// On Windows parseWindowsCommandLine gives the arguments in the ANSI code page: the bytes are
/// decoded with MultiByteToWideChar(CP_ACP) and encoded with WideCharToMultiByte(CP_UTF8), both
/// strict; nullopt when either step fails. (std::filesystem::path(narrow) is not used: with
/// mingw libstdc++ it decodes in the C locale, byte by byte, not in the ANSI code page.)
/// On POSIX the arguments are bytes already and `arg` is returned unchanged.
std::optional<std::string> nativeArgToUtf8(const std::string& arg);

/// True when `arg`, a --export-dir argument as given on the command line, names an existing
/// directory (E17 1C.8, ruling 50). The argument is decoded once with nativeArgToUtf8 and the
/// result is tested as a UTF-8 path (std::filesystem::path built from a std::u8string, as
/// writeProjectFileAtomic builds its path), so a directory with non-ASCII characters is found
/// under a double-byte Windows code page. False when the conversion returns nothing, when the
/// path does not exist and when it is not a directory; never throws.
bool exportDirectoryExists(const std::string& arg);

}  // namespace cryostudio
