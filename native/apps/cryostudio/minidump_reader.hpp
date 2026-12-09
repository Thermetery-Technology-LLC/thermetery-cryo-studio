// ============================================================================================
// minidump_reader.hpp — a pure, bounds-checked reading of a Windows minidump's bytes (E17 1A.10).
//
// Reads the MINIDUMP_HEADER and its stream directory from a byte buffer, on any platform and with
// no Windows header, so the crash_dump test can check the dumps that crash_handler.cpp writes.
// Layout, from Microsoft's minidumpapiset documentation; all values are little-endian:
//   MINIDUMP_HEADER (32 bytes): Signature, Version, NumberOfStreams, StreamDirectoryRva,
//     CheckSum, TimeDateStamp (each 4 bytes), then Flags (8 bytes, the MINIDUMP_TYPE bits).
//   MINIDUMP_DIRECTORY (12 bytes each): StreamType, then a MINIDUMP_LOCATION_DESCRIPTOR
//     (DataSize, Rva; 4 bytes each).
// Every value is assembled byte by byte after a bounds check: a truncated or hostile buffer reads
// as not valid, never past its end. Only the directory is checked; the streams it points at are
// not read.
// ============================================================================================
#pragma once

#include <cstddef>
#include <span>

namespace cryostudio::crash {

/// What a minidump's header and stream directory say.
struct MinidumpSummary {
  /// The buffer starts with "MDMP", names at least one stream, and its stream directory lies
  /// wholly inside the buffer. Every other field is meaningful only when this is true.
  bool valid = false;
  unsigned long long flags = 0;  ///< MINIDUMP_HEADER::Flags, the dump type it was written with
  unsigned streamCount = 0;      ///< MINIDUMP_HEADER::NumberOfStreams
  bool hasThreadList = false;    ///< ThreadListStream (3)
  bool hasModuleList = false;    ///< ModuleListStream (4)
  bool hasMemoryList = false;    ///< MemoryListStream (5)
  bool hasException = false;     ///< ExceptionStream (6)
  bool hasSystemInfo = false;    ///< SystemInfoStream (7)
};

/// Read a minidump's header and stream directory from `bytes`.
MinidumpSummary readMinidumpSummary(std::span<const unsigned char> bytes);

/// True when `needle` occurs as a contiguous run anywhere in `haystack`. An empty needle occurs
/// in every buffer (true), as for std::search.
bool containsBytes(std::span<const unsigned char> haystack, std::span<const unsigned char> needle);

}  // namespace cryostudio::crash
