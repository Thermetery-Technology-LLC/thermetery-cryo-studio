// ============================================================================================
// minidump_stack_filter.hpp — the app's own filter of the memory of a Windows minidump
// (E17 1A.11, [F] ruling 66).
//
// Why. Step 1A.10 asked the library for MiniDumpFilterMemory. In the first run of the crash dump
// test on a Windows machine, on 2026-12-10, the dump written with that flag alone still held a
// 512-byte test pattern whole, in the stack memory of one thread. The report of that run gives no
// Windows version and does not say which thread raised the exception. The app therefore filters
// the memory of the dump itself, after MiniDumpWriteDump has written it and before the dump is
// kept (crash_handler.cpp). This filter has not yet run on Windows.
//
// What the rule keeps. The filter reads each thread's stack memory in 8-byte words, aligned to
// the address. A word stays when its value is an address inside the image of a module of the
// dump's module list (base <= value < base + size), or inside the stack memory of a thread of the
// dump's thread list (start <= value < start + size). Every other word is set to zero. So a
// number of a design that happens to equal such an address stays as well. A module whose base is
// below 0x10000, or whose size is above 1 GiB, is not used to keep a value; it is counted as
// ignored. Bytes before the first aligned word and after the last whole word of a stack are set
// to zero. A range of the memory list whose file bytes are exactly a thread's stack is filtered
// as that stack. Every other range of the memory list is set to zero whole, also when it lies
// inside a module image: a module image also holds data (.data and .bss), and a debugger takes
// code bytes from the module files.
//
// What the rule does not touch. The thread contexts stay as they were written: the registers of
// every thread stay, the floating-point and vector registers included, and they can hold numbers
// that a thread was computing with when the process crashed. The exception stream, the module
// list with its paths, and every other stream stay as well.
//
// It refuses, and changes no byte, when the dump is not one it can read completely: a header or
// stream directory that is not valid; a thread, module or memory list stream that is missing
// (thread and module lists are required), duplicated or outside the buffer; an entry outside its
// stream; more than 4096 threads or more than 4096 modules; a ThreadExListStream (8) or
// Memory64ListStream (9) (they hold memory this filter does not read); a stack or memory range
// whose bytes lie outside the buffer; an address range that wraps the 64-bit space; the stack
// bytes of two threads that overlap (unless both have the same offset and size and start
// addresses that are equal modulo 8); a memory range that only partly overlaps a thread's stack
// bytes; or a stack or range to be cleared that overlaps the header, the directory, the bytes of
// any stream of the directory, a thread context, or a module's name, CodeView record or misc
// record. Every check is done before the first byte changes.
//
// Counts. "Cleared" counts only stack words and other bytes that were not zero before. So a
// second run of the filter over its own output reports 0 cleared.
//
// Layout, from Microsoft's minidumpapiset documentation; all values little-endian; the structures
// are packed to 4 bytes (crash_handler.cpp static_asserts these numbers against <dbghelp.h>):
//   MINIDUMP_HEADER (32 bytes): Signature "MDMP", Version, NumberOfStreams, StreamDirectoryRva, ...
//   MINIDUMP_DIRECTORY (12 bytes): StreamType, DataSize, Rva.
//   MINIDUMP_THREAD_LIST / MODULE_LIST / MEMORY_LIST: a 4-byte count, the array at offset 4.
//   MINIDUMP_THREAD (48 bytes): ThreadId at 0, Stack (a memory descriptor) at 24, ThreadContext
//     (DataSize, Rva) at 40.
//   MINIDUMP_MODULE (108 bytes): BaseOfImage (8 bytes) at 0, SizeOfImage (4 bytes) at 8,
//     ModuleNameRva at 20, CvRecord (DataSize, Rva) at 76, MiscRecord (DataSize, Rva) at 84.
//   MINIDUMP_STRING: Length (4 bytes, the size of the text in bytes without the terminating
//     null), then the UTF-16 text and a 2-byte null.
//   MINIDUMP_MEMORY_DESCRIPTOR (16 bytes): StartOfMemoryRange (8), DataSize (4), Rva (4).
//   MINIDUMP_EXCEPTION_STREAM: ThreadId at 0.
//
// This code runs inside a process that has just crashed. It allocates nothing, throws nothing,
// and uses no stream, string or container: it works in place on a pointer and a size, and it
// reads every field byte by byte after a bounds check. Every sum of an offset and a size is
// done in 64-bit arithmetic on 32-bit values, or checked against wrap-around. Header-only, so
// every target that compiles crash_handler.cpp can use it without a change to its source list.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>

namespace cryostudio::crash {

namespace minidump_layout {
inline constexpr std::uint32_t kThreadListStream = 3;
inline constexpr std::uint32_t kModuleListStream = 4;
inline constexpr std::uint32_t kMemoryListStream = 5;
inline constexpr std::uint32_t kExceptionStream = 6;
inline constexpr std::uint32_t kThreadExListStream = 8;
inline constexpr std::uint32_t kMemory64ListStream = 9;

inline constexpr std::uint64_t kHeaderSize = 32;
inline constexpr std::uint64_t kStreamCountOffset = 8;
inline constexpr std::uint64_t kDirectoryRvaOffset = 12;
inline constexpr std::uint64_t kDirectoryEntrySize = 12;
inline constexpr std::uint64_t kListArrayOffset = 4;
inline constexpr std::uint64_t kThreadEntrySize = 48;
inline constexpr std::uint64_t kThreadIdOffset = 0;
inline constexpr std::uint64_t kThreadStackOffset = 24;
inline constexpr std::uint64_t kThreadContextOffset = 40;
inline constexpr std::uint64_t kModuleEntrySize = 108;
inline constexpr std::uint64_t kModuleSizeOffset = 8;
inline constexpr std::uint64_t kModuleNameRvaOffset = 20;
inline constexpr std::uint64_t kModuleCvRecordOffset = 76;
inline constexpr std::uint64_t kModuleMiscRecordOffset = 84;
inline constexpr std::uint64_t kMemoryDescriptorSize = 16;
inline constexpr std::uint64_t kExceptionThreadIdOffset = 0;

/// The most threads and the most modules the filter accepts. The keep test looks at every module
/// and every thread for each stack word, so these limits bound the work per stack word. They do
/// not bound the whole time the filter takes: the number of memory ranges and the number of
/// streams have no limit of their own, and the checks of each range run over every thread and
/// every stream. Those counts are bounded only by the size limit of the dump (64 MiB, in
/// crash_handler.cpp). No change for speed was made (step 1A.11, decision A5).
inline constexpr std::uint32_t kMaxThreads = 4096;
inline constexpr std::uint32_t kMaxModules = 4096;
/// A module below this base, or larger than this size, is not used to keep a value.
inline constexpr std::uint64_t kMinModuleBase = 0x10000;
inline constexpr std::uint64_t kMaxModuleSize = 1024ull * 1024ull * 1024ull;
}  // namespace minidump_layout

/// Why the filter refused a dump, or kOk. stackFilterStatusText gives a short fixed text.
enum class StackFilterStatus : std::uint32_t {
  kOk = 0,
  kBadHeader,              ///< shorter than a header, or no "MDMP" signature
  kBadDirectory,           ///< no stream, or the directory lies outside the buffer
  kDuplicateStream,        ///< a thread, module or memory list stream appears twice
  kNoThreadList,           ///< ThreadListStream (3) missing
  kNoModuleList,           ///< ModuleListStream (4) missing
  kHasThreadExList,        ///< ThreadExListStream (8) present
  kHasMemory64List,        ///< Memory64ListStream (9) present
  kThreadListOutside,      ///< the thread list, or one of its entries, outside the buffer/stream
  kModuleListOutside,      ///< the module list, or one of its entries, outside the buffer/stream
  kMemoryListOutside,      ///< the memory list, or one of its entries, outside the buffer/stream
  kStackOutside,           ///< a thread's stack bytes lie outside the buffer
  kRangeOutside,           ///< a memory list range's bytes lie outside the buffer
  kAddressWraps,           ///< a stack, module or memory range wraps the 64-bit address space
  kRangePartlyStack,       ///< a memory range only partly overlaps a thread's stack bytes
  kOverlapsStructure,      ///< a stack or range to clear overlaps the header, the directory, a
                           ///< stream, a thread context or a module's name or records
  kStacksOverlap,          ///< the stack bytes of two threads overlap
  kTooManyEntries,         ///< more than kMaxThreads threads or more than kMaxModules modules
};

/// The last status, for a test that walks every status.
inline constexpr StackFilterStatus kLastStackFilterStatus = StackFilterStatus::kTooManyEntries;

inline const char* stackFilterStatusText(StackFilterStatus s) noexcept {
  switch (s) {
    case StackFilterStatus::kOk: return "ok";
    case StackFilterStatus::kBadHeader: return "not a minidump header";
    case StackFilterStatus::kBadDirectory: return "the stream directory is empty or outside the dump";
    case StackFilterStatus::kDuplicateStream: return "a thread, module or memory list appears twice";
    case StackFilterStatus::kNoThreadList: return "no thread list stream";
    case StackFilterStatus::kNoModuleList: return "no module list stream";
    case StackFilterStatus::kHasThreadExList: return "a ThreadExListStream (8) is present";
    case StackFilterStatus::kHasMemory64List: return "a Memory64ListStream (9) is present";
    case StackFilterStatus::kThreadListOutside: return "the thread list lies outside the dump";
    case StackFilterStatus::kModuleListOutside: return "the module list lies outside the dump";
    case StackFilterStatus::kMemoryListOutside: return "the memory list lies outside the dump";
    case StackFilterStatus::kStackOutside: return "a thread's stack bytes lie outside the dump";
    case StackFilterStatus::kRangeOutside: return "a memory range's bytes lie outside the dump";
    case StackFilterStatus::kAddressWraps: return "an address range wraps the 64-bit space";
    case StackFilterStatus::kRangePartlyStack:
      return "a memory range partly overlaps a thread's stack bytes";
    case StackFilterStatus::kOverlapsStructure:
      return "a stack or range overlaps the header, the directory, a stream, a thread context or "
             "a module's name or records";
    case StackFilterStatus::kStacksOverlap: return "the stack bytes of two threads overlap";
    case StackFilterStatus::kTooManyEntries:
      return "more than 4096 threads or more than 4096 modules";
  }
  return "unknown reason";
}

/// A memory descriptor: an address range of the crashed process and where its bytes lie in the
/// file.
struct MinidumpMemory {
  std::uint64_t start = 0;     ///< StartOfMemoryRange
  std::uint32_t dataSize = 0;  ///< bytes in the file, and in the address range
  std::uint32_t rva = 0;       ///< file offset of the bytes
};

/// Where the lists lie in a dump that readMinidumpLayout accepted. Every offset and count is
/// checked against the buffer; the accessors below read entries [0, count).
struct MinidumpLayout {
  StackFilterStatus status = StackFilterStatus::kBadHeader;
  std::uint64_t total = 0;  ///< the size of the buffer
  std::uint64_t directoryRva = 0, directorySize = 0;
  std::uint32_t streamCount = 0;
  std::uint64_t threadListRva = 0, threadListSize = 0;
  std::uint64_t moduleListRva = 0, moduleListSize = 0;
  bool hasMemoryList = false;
  std::uint64_t memoryListRva = 0, memoryListSize = 0;
  std::uint32_t threadCount = 0, moduleCount = 0, memoryCount = 0;
  std::uint32_t modulesIgnored = 0;  ///< modules not used to keep a value (see the banner)
  bool ok() const noexcept { return status == StackFilterStatus::kOk; }
};

/// What the filter did.
struct StackFilterResult {
  StackFilterStatus status = StackFilterStatus::kBadHeader;
  std::uint64_t stackWordsKept = 0;     ///< whole aligned stack words left as they were
  std::uint64_t stackWordsCleared = 0;  ///< whole aligned stack words that were not zero, now zero
  /// Bytes that were not zero and are now zero, outside the whole stack words: the bytes before
  /// the first aligned word and after the last whole word of each stack, and the bytes of every
  /// memory range that is not a stack.
  std::uint64_t otherBytesCleared = 0;
  std::uint32_t threads = 0;
  std::uint32_t modules = 0;
  std::uint32_t modulesIgnored = 0;  ///< modules not used to keep a value (see the banner)
  bool ok() const noexcept { return status == StackFilterStatus::kOk; }
};

namespace minidump_detail {

// Little-endian reads. The caller has checked [offset, offset + width) is inside.
inline std::uint32_t read32(const unsigned char* b, std::uint64_t offset) noexcept {
  std::uint32_t v = 0;
  for (std::size_t i = 0; i < 4; ++i) {
    v |= static_cast<std::uint32_t>(b[static_cast<std::size_t>(offset) + i]) << (8 * i);
  }
  return v;
}

inline std::uint64_t read64(const unsigned char* b, std::uint64_t offset) noexcept {
  std::uint64_t v = 0;
  for (std::size_t i = 0; i < 8; ++i) {
    v |= static_cast<std::uint64_t>(b[static_cast<std::size_t>(offset) + i]) << (8 * i);
  }
  return v;
}

// Sets [offset, offset + count) to zero and returns how many of those bytes were not zero. The
// caller has checked the bytes are inside.
inline std::uint64_t clearBytes(unsigned char* b, std::uint64_t offset, std::uint64_t count) noexcept {
  std::uint64_t nonZero = 0;
  for (std::uint64_t i = 0; i < count; ++i) {
    unsigned char& c = b[static_cast<std::size_t>(offset + i)];
    if (c != 0) ++nonZero;
    c = 0;
  }
  return nonZero;
}

// True when [offset, offset + length) lies inside [0, total). No sum is formed, so nothing wraps.
inline bool fits(std::uint64_t offset, std::uint64_t length, std::uint64_t total) noexcept {
  return offset <= total && length <= total - offset;
}

// True when start + length does not pass 2^64 - 1.
inline bool addressRangeWraps(std::uint64_t start, std::uint64_t length) noexcept {
  return start > UINT64_MAX - length;
}

// True when value lies in [start, start + length), without forming the sum.
inline bool inAddressRange(std::uint64_t value, std::uint64_t start, std::uint64_t length) noexcept {
  return value >= start && value - start < length;
}

// True when the file intervals [a, a + al) and [b, b + bl) share a byte. The offsets are 32-bit
// values held in 64 bits, and the sizes are below 2^40 (the largest is the directory, 12 bytes
// times a 32-bit count), so the sums cannot wrap.
inline bool fileOverlap(std::uint64_t a, std::uint64_t al, std::uint64_t b, std::uint64_t bl) noexcept {
  return al != 0 && bl != 0 && a < b + bl && b < a + al;
}

}  // namespace minidump_detail

// ---- accessors (valid only on a layout with ok(), for an index below the count) -------------

inline MinidumpMemory minidumpThreadStack(const unsigned char* b, const MinidumpLayout& l,
                                          std::uint32_t i) noexcept {
  using namespace minidump_layout;
  const std::uint64_t e = l.threadListRva + kListArrayOffset + std::uint64_t{i} * kThreadEntrySize +
                          kThreadStackOffset;
  MinidumpMemory m;
  m.start = minidump_detail::read64(b, e);
  m.dataSize = minidump_detail::read32(b, e + 8);
  m.rva = minidump_detail::read32(b, e + 12);
  return m;
}

/// A thread's ThreadId.
inline std::uint32_t minidumpThreadId(const unsigned char* b, const MinidumpLayout& l,
                                      std::uint32_t i) noexcept {
  using namespace minidump_layout;
  return minidump_detail::read32(
      b, l.threadListRva + kListArrayOffset + std::uint64_t{i} * kThreadEntrySize + kThreadIdOffset);
}

/// A thread's context location: {DataSize, Rva}, as a MinidumpMemory with start 0.
inline MinidumpMemory minidumpThreadContext(const unsigned char* b, const MinidumpLayout& l,
                                            std::uint32_t i) noexcept {
  using namespace minidump_layout;
  const std::uint64_t e = l.threadListRva + kListArrayOffset + std::uint64_t{i} * kThreadEntrySize +
                          kThreadContextOffset;
  MinidumpMemory m;
  m.dataSize = minidump_detail::read32(b, e);
  m.rva = minidump_detail::read32(b, e + 4);
  return m;
}

/// A module image: start is BaseOfImage, dataSize is SizeOfImage, rva is 0.
inline MinidumpMemory minidumpModule(const unsigned char* b, const MinidumpLayout& l,
                                     std::uint32_t i) noexcept {
  using namespace minidump_layout;
  const std::uint64_t e = l.moduleListRva + kListArrayOffset + std::uint64_t{i} * kModuleEntrySize;
  MinidumpMemory m;
  m.start = minidump_detail::read64(b, e);
  m.dataSize = minidump_detail::read32(b, e + kModuleSizeOffset);
  return m;
}

/// True when a module may be used to keep a value: its base is at least 0x10000 and its size is
/// at most 1 GiB.
inline bool minidumpModuleUsable(const MinidumpMemory& m) noexcept {
  return m.start >= minidump_layout::kMinModuleBase &&
         m.dataSize <= minidump_layout::kMaxModuleSize;
}

inline MinidumpMemory minidumpMemoryRange(const unsigned char* b, const MinidumpLayout& l,
                                          std::uint32_t i) noexcept {
  using namespace minidump_layout;
  const std::uint64_t e =
      l.memoryListRva + kListArrayOffset + std::uint64_t{i} * kMemoryDescriptorSize;
  MinidumpMemory m;
  m.start = minidump_detail::read64(b, e);
  m.dataSize = minidump_detail::read32(b, e + 8);
  m.rva = minidump_detail::read32(b, e + 12);
  return m;
}

/// True when value is an address inside the image of a usable module of the module list.
inline bool minidumpPointsIntoModule(const unsigned char* b, const MinidumpLayout& l,
                                     std::uint64_t value) noexcept {
  for (std::uint32_t i = 0; i < l.moduleCount; ++i) {
    const MinidumpMemory m = minidumpModule(b, l, i);
    if (!minidumpModuleUsable(m)) continue;
    if (minidump_detail::inAddressRange(value, m.start, m.dataSize)) return true;
  }
  return false;
}

/// True when value is an address inside the stack memory of a thread of the thread list.
inline bool minidumpPointsIntoStack(const unsigned char* b, const MinidumpLayout& l,
                                    std::uint64_t value) noexcept {
  for (std::uint32_t i = 0; i < l.threadCount; ++i) {
    const MinidumpMemory m = minidumpThreadStack(b, l, i);
    if (minidump_detail::inAddressRange(value, m.start, m.dataSize)) return true;
  }
  return false;
}

/// True when memory range r of the memory list holds exactly the file bytes of a thread's stack
/// (the same file offset and size; the start address is not compared).
inline bool minidumpRangeIsAStack(const unsigned char* b, const MinidumpLayout& l,
                                  const MinidumpMemory& r) noexcept {
  for (std::uint32_t t = 0; t < l.threadCount; ++t) {
    const MinidumpMemory s = minidumpThreadStack(b, l, t);
    if (s.rva == r.rva && s.dataSize == r.dataSize) return true;
  }
  return false;
}

// ---- reading the layout ----------------------------------------------------------------------

namespace minidump_detail {

// The file interval of a module's name: a 4-byte length and the UTF-16 text with its 2-byte null.
// When the length field does not lie wholly inside the buffer, the interval is the length field.
inline void moduleNameInterval(const unsigned char* b, const MinidumpLayout& l, std::uint32_t i,
                               std::uint64_t& rva, std::uint64_t& size) noexcept {
  using namespace minidump_layout;
  const std::uint64_t e = l.moduleListRva + kListArrayOffset + std::uint64_t{i} * kModuleEntrySize;
  rva = read32(b, e + kModuleNameRvaOffset);
  size = 4;
  if (fits(rva, 4, l.total)) size = 4 + std::uint64_t{read32(b, rva)} + 2;
}

// True when the file interval [rva, rva + size) overlaps the header, the directory, the bytes of
// any stream of the directory, one of the three lists, a thread context, or a module's name,
// CodeView record or misc record.
inline bool overlapsStructure(const unsigned char* b, const MinidumpLayout& l, std::uint64_t rva,
                              std::uint64_t size) noexcept {
  using namespace minidump_layout;
  if (fileOverlap(rva, size, 0, kHeaderSize)) return true;
  if (fileOverlap(rva, size, l.directoryRva, l.directorySize)) return true;
  for (std::uint32_t i = 0; i < l.streamCount; ++i) {
    const std::uint64_t e = l.directoryRva + std::uint64_t{i} * kDirectoryEntrySize;
    if (fileOverlap(rva, size, read32(b, e + 8), read32(b, e + 4))) return true;
  }
  if (fileOverlap(rva, size, l.threadListRva, l.threadListSize)) return true;
  if (fileOverlap(rva, size, l.moduleListRva, l.moduleListSize)) return true;
  if (l.hasMemoryList && fileOverlap(rva, size, l.memoryListRva, l.memoryListSize)) return true;
  for (std::uint32_t t = 0; t < l.threadCount; ++t) {
    const MinidumpMemory c = minidumpThreadContext(b, l, t);
    if (fileOverlap(rva, size, c.rva, c.dataSize)) return true;
  }
  for (std::uint32_t i = 0; i < l.moduleCount; ++i) {
    std::uint64_t nameRva = 0, nameSize = 0;
    moduleNameInterval(b, l, i, nameRva, nameSize);
    if (fileOverlap(rva, size, nameRva, nameSize)) return true;
    const std::uint64_t e = l.moduleListRva + kListArrayOffset + std::uint64_t{i} * kModuleEntrySize;
    if (fileOverlap(rva, size, read32(b, e + kModuleCvRecordOffset + 4),
                    read32(b, e + kModuleCvRecordOffset))) {
      return true;
    }
    if (fileOverlap(rva, size, read32(b, e + kModuleMiscRecordOffset + 4),
                    read32(b, e + kModuleMiscRecordOffset))) {
      return true;
    }
  }
  return false;
}

// Reads a list stream's count and checks that the stream lies in the buffer and holds `count`
// entries of `entrySize` bytes.
inline bool readList(const unsigned char* b, std::uint64_t total, std::uint64_t rva,
                     std::uint64_t size, std::uint64_t entrySize, std::uint32_t& count) noexcept {
  if (!fits(rva, size, total)) return false;
  if (size < minidump_layout::kListArrayOffset) return false;
  count = read32(b, rva);
  // At most 2^32 - 1 entries of at most 108 bytes: the product fits in 64 bits.
  return std::uint64_t{count} * entrySize <= size - minidump_layout::kListArrayOffset;
}

}  // namespace minidump_detail

/// Reads and checks everything the filter needs, without changing a byte. status is kOk only when
/// the filter could run on this buffer.
inline MinidumpLayout readMinidumpLayout(const unsigned char* b, std::size_t sizeBytes) noexcept {
  using namespace minidump_layout;
  using namespace minidump_detail;
  MinidumpLayout l;
  const std::uint64_t total = sizeBytes;
  l.total = total;
  if (b == nullptr || total < kHeaderSize || b[0] != 'M' || b[1] != 'D' || b[2] != 'M' ||
      b[3] != 'P') {
    l.status = StackFilterStatus::kBadHeader;
    return l;
  }
  const std::uint32_t streams = read32(b, kStreamCountOffset);
  l.directoryRva = read32(b, kDirectoryRvaOffset);
  l.directorySize = std::uint64_t{streams} * kDirectoryEntrySize;
  if (streams == 0 || !fits(l.directoryRva, l.directorySize, total)) {
    l.status = StackFilterStatus::kBadDirectory;
    return l;
  }
  l.streamCount = streams;
  bool haveThreads = false, haveModules = false;
  for (std::uint32_t i = 0; i < streams; ++i) {
    const std::uint64_t e = l.directoryRva + std::uint64_t{i} * kDirectoryEntrySize;
    const std::uint32_t type = read32(b, e);
    const std::uint64_t size = read32(b, e + 4);
    const std::uint64_t rva = read32(b, e + 8);
    bool duplicate = false;
    switch (type) {
      case kThreadListStream:
        duplicate = haveThreads;
        haveThreads = true;
        l.threadListRva = rva;
        l.threadListSize = size;
        break;
      case kModuleListStream:
        duplicate = haveModules;
        haveModules = true;
        l.moduleListRva = rva;
        l.moduleListSize = size;
        break;
      case kMemoryListStream:
        duplicate = l.hasMemoryList;
        l.hasMemoryList = true;
        l.memoryListRva = rva;
        l.memoryListSize = size;
        break;
      case kThreadExListStream:
        l.status = StackFilterStatus::kHasThreadExList;
        return l;
      case kMemory64ListStream:
        l.status = StackFilterStatus::kHasMemory64List;
        return l;
      default:
        break;  // every other stream (a comment stream among them) is left alone
    }
    if (duplicate) {
      l.status = StackFilterStatus::kDuplicateStream;
      return l;
    }
  }
  if (!haveThreads) {
    l.status = StackFilterStatus::kNoThreadList;
    return l;
  }
  if (!haveModules) {
    l.status = StackFilterStatus::kNoModuleList;
    return l;
  }
  if (!readList(b, total, l.threadListRva, l.threadListSize, kThreadEntrySize, l.threadCount)) {
    l.status = StackFilterStatus::kThreadListOutside;
    return l;
  }
  if (l.threadCount > kMaxThreads) {
    l.status = StackFilterStatus::kTooManyEntries;
    return l;
  }
  if (!readList(b, total, l.moduleListRva, l.moduleListSize, kModuleEntrySize, l.moduleCount)) {
    l.status = StackFilterStatus::kModuleListOutside;
    return l;
  }
  if (l.moduleCount > kMaxModules) {
    l.status = StackFilterStatus::kTooManyEntries;
    return l;
  }
  if (l.hasMemoryList && !readList(b, total, l.memoryListRva, l.memoryListSize,
                                   kMemoryDescriptorSize, l.memoryCount)) {
    l.status = StackFilterStatus::kMemoryListOutside;
    return l;
  }
  for (std::uint32_t t = 0; t < l.threadCount; ++t) {
    const MinidumpMemory s = minidumpThreadStack(b, l, t);
    if (!fits(s.rva, s.dataSize, total)) {
      l.status = StackFilterStatus::kStackOutside;
      return l;
    }
    if (addressRangeWraps(s.start, s.dataSize)) {
      l.status = StackFilterStatus::kAddressWraps;
      return l;
    }
  }
  // The stack bytes of two threads share no byte, unless both threads list the same bytes with
  // the same 8-byte phase of the address, so that both read the same words.
  for (std::uint32_t t = 0; t < l.threadCount; ++t) {
    const MinidumpMemory s = minidumpThreadStack(b, l, t);
    for (std::uint32_t u = 0; u < t; ++u) {
      const MinidumpMemory v = minidumpThreadStack(b, l, u);
      const bool same = s.rva == v.rva && s.dataSize == v.dataSize &&
                        (s.start & 7u) == (v.start & 7u);
      if (!same && fileOverlap(s.rva, s.dataSize, v.rva, v.dataSize)) {
        l.status = StackFilterStatus::kStacksOverlap;
        return l;
      }
    }
  }
  for (std::uint32_t i = 0; i < l.moduleCount; ++i) {
    const MinidumpMemory m = minidumpModule(b, l, i);
    if (addressRangeWraps(m.start, m.dataSize)) {
      l.status = StackFilterStatus::kAddressWraps;
      return l;
    }
    if (!minidumpModuleUsable(m)) ++l.modulesIgnored;
  }
  for (std::uint32_t i = 0; i < l.memoryCount; ++i) {
    const MinidumpMemory r = minidumpMemoryRange(b, l, i);
    if (!fits(r.rva, r.dataSize, total)) {
      l.status = StackFilterStatus::kRangeOutside;
      return l;
    }
    if (addressRangeWraps(r.start, r.dataSize)) {
      l.status = StackFilterStatus::kAddressWraps;
      return l;
    }
  }
  // Every range is a stack's bytes exactly, or shares no byte with any stack's bytes.
  for (std::uint32_t i = 0; i < l.memoryCount; ++i) {
    const MinidumpMemory r = minidumpMemoryRange(b, l, i);
    for (std::uint32_t t = 0; t < l.threadCount; ++t) {
      const MinidumpMemory s = minidumpThreadStack(b, l, t);
      const bool exact = s.rva == r.rva && s.dataSize == r.dataSize;
      if (!exact && fileOverlap(r.rva, r.dataSize, s.rva, s.dataSize)) {
        l.status = StackFilterStatus::kRangePartlyStack;
        return l;
      }
    }
  }
  // Nothing the filter will change overlaps what it reads or what it must not touch. The
  // status is set to kOk first, because the accessors below are documented for an ok layout;
  // every bound they rely on has been checked above.
  l.status = StackFilterStatus::kOk;
  for (std::uint32_t t = 0; t < l.threadCount; ++t) {
    const MinidumpMemory s = minidumpThreadStack(b, l, t);
    if (overlapsStructure(b, l, s.rva, s.dataSize)) {
      l.status = StackFilterStatus::kOverlapsStructure;
      return l;
    }
  }
  for (std::uint32_t i = 0; i < l.memoryCount; ++i) {
    const MinidumpMemory r = minidumpMemoryRange(b, l, i);
    if (minidumpRangeIsAStack(b, l, r)) continue;  // checked above as that stack
    if (overlapsStructure(b, l, r.rva, r.dataSize)) {
      l.status = StackFilterStatus::kOverlapsStructure;
      return l;
    }
  }
  return l;
}

/// Filters the memory of the whole minidump in `bytes[0, size)`, in place (see the banner).
/// On a refusal no byte is changed and the result's status says why.
inline StackFilterResult filterMinidumpStacks(unsigned char* bytes, std::size_t size) noexcept {
  using namespace minidump_detail;
  StackFilterResult out;
  const MinidumpLayout l = readMinidumpLayout(bytes, size);
  out.status = l.status;
  if (!l.ok()) return out;
  out.threads = l.threadCount;
  out.modules = l.moduleCount;
  out.modulesIgnored = l.modulesIgnored;

  // (b) Every thread's stack, in words aligned to the address. The keep test reads only the
  // descriptors, which no cleared byte overlaps (checked above), so the order does not matter.
  for (std::uint32_t t = 0; t < l.threadCount; ++t) {
    const MinidumpMemory s = minidumpThreadStack(bytes, l, t);
    std::uint64_t lead = (8u - (s.start & 7u)) & 7u;
    if (lead > s.dataSize) lead = s.dataSize;
    out.otherBytesCleared += clearBytes(bytes, s.rva, lead);
    const std::uint64_t body = s.dataSize - lead;
    const std::uint64_t words = body / 8;
    for (std::uint64_t w = 0; w < words; ++w) {
      const std::uint64_t at = std::uint64_t{s.rva} + lead + 8 * w;
      const std::uint64_t value = read64(bytes, at);
      if (minidumpPointsIntoModule(bytes, l, value) || minidumpPointsIntoStack(bytes, l, value)) {
        ++out.stackWordsKept;
      } else if (value != 0) {
        clearBytes(bytes, at, 8);
        ++out.stackWordsCleared;
      }
    }
    const std::uint64_t tail = body - 8 * words;
    out.otherBytesCleared += clearBytes(bytes, std::uint64_t{s.rva} + lead + 8 * words, tail);
  }

  // (c) Every other range of the memory list is cleared whole.
  for (std::uint32_t i = 0; i < l.memoryCount; ++i) {
    const MinidumpMemory r = minidumpMemoryRange(bytes, l, i);
    if (minidumpRangeIsAStack(bytes, l, r)) continue;  // filtered above as that stack
    out.otherBytesCleared += clearBytes(bytes, r.rva, r.dataSize);
  }
  return out;
}

}  // namespace cryostudio::crash
