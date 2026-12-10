// ============================================================================================
// crash_dump_test.cpp — E17 1A.10 and 1A.11 ([F] ruling 66): the Windows crash dump holds no
// design data.
//
// Everywhere: the dump type crash_handler.hpp names (FilterMemory set, no bit that puts process
// memory into a dump), the former type failing that same check, the bounds-checked reading of a
// minidump's bytes (minidump_reader.hpp) on synthetic dumps, the byte search, and (E17 1A.11)
// the app's own filter of a dump's stack memory (minidump_stack_filter.hpp) on synthetic dumps
// built byte by byte: what it keeps, what it clears, and every refusal.
//
// Windows only: this executable is its own child. Started with "--crash-dump-child <mode>" it
// installs the crash handler, plants a stack pattern S and a heap pattern H, and raises an
// exception nothing handles. The parent runs it three times, with APPDATA pointing into a fresh
// temp folder: "filtered" (the dump as the app writes it, filtered by the app) must hold no
// 32-byte piece of S or H; "library" (the app's dump type, the app's filter off through a test
// seam) must hold no piece of H, its text report must say that the app did not filter the dump,
// and only then does the test print whether the library alone removed S;
// "control" (the type written before 1A.10 and no filter by the app, through the test seams)
// must hold both, so the test shows it can tell the dumps apart. On other platforms these cases
// are reported as skipped.
// ============================================================================================
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#endif

#include "crash_handler.hpp"
#include "minidump_reader.hpp"
#include "minidump_stack_filter.hpp"

#ifdef _WIN32
namespace cryostudio::crash::detail {
// Test seam (E17 1A.10), defined in crash_handler.cpp and declared in no header: the dump type
// of this process. Only the child process below calls it, for the control dump.
void setMiniDumpTypeForTest(unsigned long long type);
// Test seam (E17 1A.11), defined in crash_handler.cpp and declared in no header: sets the seam
// value of the app's own filter. The filter is off only when the value is kAppFilterOffForTest.
// Only the child process below calls it, for the control dump and for the dump that shows what
// the library does alone.
void setMiniDumpAppFilterSeamForTest(std::uint32_t value);
}  // namespace cryostudio::crash::detail
#endif

namespace {

using cryostudio::crash::containsBytes;
using cryostudio::crash::filterMinidumpStacks;
using cryostudio::crash::MinidumpLayout;
using cryostudio::crash::MinidumpMemory;
using cryostudio::crash::readMinidumpLayout;
using cryostudio::crash::StackFilterResult;
using cryostudio::crash::StackFilterStatus;
using cryostudio::crash::stackFilterStatusText;
using cryostudio::crash::appFilterOffForTest;
using cryostudio::crash::kAppFilterOffForTest;
using cryostudio::crash::dumpTypeHoldsNoDesignMemory;
using cryostudio::crash::kCrashDumpType;
using cryostudio::crash::kDumpProcessMemoryBits;
using cryostudio::crash::kFormerCrashDumpType;
using cryostudio::crash::MinidumpSummary;
using cryostudio::crash::readMinidumpSummary;
namespace minidump = cryostudio::crash::minidump;

using Bytes = std::vector<unsigned char>;

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

std::string hex(unsigned long long v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "0x%llx", v);
  return buf;
}

// ---- the planted patterns -------------------------------------------------------------------
// 512 bytes each, every byte with its top bit set, so no 8 bytes of a pattern read as a user-mode
// pointer (MiniDumpFilterMemory keeps pointer values). The seeds are read through volatile, so
// the bytes are computed at run time and never stand as a literal in the image; the bytes are
// written one at a time through a volatile pointer, so they are not held in vector registers.
constexpr std::size_t kPatternSize = 512;
constexpr std::size_t kPieceSize = 32;    // the leak check's piece, taken at every multiple of 32
constexpr std::size_t kControlSize = 256;  // the control check's prefix
volatile std::uint32_t g_stackSeed = 0x2545F491u;
volatile std::uint32_t g_heapSeed = 0x9E3779B9u;

void fillPattern(volatile unsigned char* dst, std::uint32_t seed) {
  std::uint32_t x = seed;
  for (std::size_t i = 0; i < kPatternSize; ++i) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    dst[i] = static_cast<unsigned char>(0x80u | ((x >> 24) & 0x7Fu));
  }
}

Bytes pattern(std::uint32_t seed) {
  Bytes out(kPatternSize);
  fillPattern(out.data(), seed);
  return out;
}

std::span<const unsigned char> piece(const Bytes& b, std::size_t offset, std::size_t size) {
  return std::span<const unsigned char>(b).subspan(offset, size);
}

// ---- synthetic minidumps --------------------------------------------------------------------
void put32(Bytes& b, std::size_t at, std::uint32_t v) {
  for (std::size_t i = 0; i < 4; ++i) b[at + i] = static_cast<unsigned char>(v >> (8 * i));
}
void put64(Bytes& b, std::size_t at, std::uint64_t v) {
  for (std::size_t i = 0; i < 8; ++i) b[at + i] = static_cast<unsigned char>(v >> (8 * i));
}

// A header and a directory of `streams` at `rva`; the buffer ends exactly at the directory's end.
Bytes syntheticDump(const std::vector<std::uint32_t>& streams, std::uint64_t flags,
                    std::uint32_t rva = 32) {
  Bytes b(rva + streams.size() * 12, 0);
  b[0] = 'M'; b[1] = 'D'; b[2] = 'M'; b[3] = 'P';
  put32(b, 4, 0xA793u);  // MINIDUMP_VERSION in the low word
  put32(b, 8, static_cast<std::uint32_t>(streams.size()));
  put32(b, 12, rva);
  put64(b, 24, flags);
  for (std::size_t i = 0; i < streams.size(); ++i) {
    const std::size_t e = rva + i * 12;
    put32(b, e, streams[i]);
    put32(b, e + 4, 16);                                    // DataSize
    put32(b, e + 8, static_cast<std::uint32_t>(rva + i));  // Rva (not read)
  }
  return b;
}

bool readsInvalid(const Bytes& b) { return !readMinidumpSummary(b).valid; }

// ---- cases that run everywhere --------------------------------------------------------------
void dumpTypes() {
  check(kCrashDumpType == 0x1028u, "the written type is 0x1028, it is " + hex(kCrashDumpType));
  check(kFormerCrashDumpType == 0x1060u,
        "the former type is 0x1060, it is " + hex(kFormerCrashDumpType));
  check(kDumpProcessMemoryBits == 0x18343u,
        "the process-memory mask is 0x18343, it is " + hex(kDumpProcessMemoryBits));
  check((kCrashDumpType & minidump::kFilterMemory) != 0,
        "the written type has MiniDumpFilterMemory set");
  check((kCrashDumpType & kDumpProcessMemoryBits) == 0,
        "the written type has no bit of the process-memory mask, it has " +
            hex(kCrashDumpType & kDumpProcessMemoryBits));
  check(dumpTypeHoldsNoDesignMemory(kCrashDumpType), "the written type passes the rule");
  // The check bites: the former type, and the written type with any one mask bit or without
  // the filter, fail it.
  check(!dumpTypeHoldsNoDesignMemory(kFormerCrashDumpType),
        "the former type " + hex(kFormerCrashDumpType) + " fails the rule");
  check(!dumpTypeHoldsNoDesignMemory(kCrashDumpType & ~minidump::kFilterMemory),
        "the written type without MiniDumpFilterMemory fails the rule");
  for (unsigned bit = 0; bit < 64; ++bit) {
    const unsigned long long b = 1ull << bit;
    if ((kDumpProcessMemoryBits & b) == 0) continue;
    check(!dumpTypeHoldsNoDesignMemory(kCrashDumpType | b),
          "the written type with mask bit " + hex(b) + " fails the rule");
  }
}

void syntheticDumps() {
  // Several streams, an unknown type and a user stream among them, and flags with the top byte
  // set so all eight bytes of Flags are read.
  const std::uint64_t flags = 0x8100000000001028ull;
  const Bytes full = syntheticDump({3, 4, 9, 6, 7, 0x10000u}, flags);
  const MinidumpSummary s = readMinidumpSummary(full);
  check(s.valid, "a well-formed synthetic dump reads valid");
  check(s.flags == flags, "the flags read back as " + hex(flags) + ", got " + hex(s.flags));
  check(s.streamCount == 6, "the stream count reads back as 6, got " + std::to_string(s.streamCount));
  check(s.hasThreadList && s.hasModuleList && s.hasException && s.hasSystemInfo,
        "the thread, module, exception and system-info streams are found");
  check(!s.hasMemoryList, "an absent memory-list stream is not found");

  // A directory at an odd offset after some padding: no alignment is assumed.
  const MinidumpSummary odd = readMinidumpSummary(syntheticDump({5}, 0x8, 45));
  check(odd.valid && odd.hasMemoryList && !odd.hasThreadList && odd.flags == 0x8,
        "a one-stream dump with its directory at offset 45 reads valid with that stream");

  // Every truncation of the well-formed dump reads invalid (the buffer ends at the directory).
  bool allTruncationsInvalid = true;
  for (std::size_t n = 0; n < full.size(); ++n) {
    const Bytes cut(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(n));
    if (!readsInvalid(cut)) {
      allTruncationsInvalid = false;
      check(false, "a dump truncated to " + std::to_string(n) + " bytes reads invalid");
    }
  }
  check(allTruncationsInvalid, "every truncation of a well-formed dump reads invalid");
}

void refusals() {
  const Bytes good = syntheticDump({3, 4, 6}, kCrashDumpType);
  check(!readsInvalid(good), "the base of the refusal cases reads valid");

  Bytes sig = good;
  sig[3] = 'Q';
  check(readsInvalid(sig), "a wrong signature (MDMQ) reads invalid");
  Bytes reversed = good;
  reversed[0] = 'P'; reversed[1] = 'M'; reversed[2] = 'D'; reversed[3] = 'M';
  check(readsInvalid(reversed), "a byte-reversed signature (PMDM) reads invalid");

  check(readsInvalid(Bytes{}), "an empty buffer reads invalid");
  check(readsInvalid(Bytes(good.begin(), good.begin() + 31)),
        "a buffer one byte shorter than a header reads invalid");

  Bytes startsPast = good;
  put32(startsPast, 12, static_cast<std::uint32_t>(good.size() + 1));
  check(readsInvalid(startsPast), "a directory that starts past the buffer reads invalid");
  Bytes startsAtEnd = good;
  put32(startsAtEnd, 12, static_cast<std::uint32_t>(good.size()));
  check(readsInvalid(startsAtEnd), "a directory that starts at the buffer's end reads invalid");
  Bytes startsFar = good;
  put32(startsFar, 12, 0xFFFFFFF0u);
  check(readsInvalid(startsFar), "a directory at offset 0xFFFFFFF0 reads invalid");

  Bytes endsPast = good;
  put32(endsPast, 8, 4);  // one entry more than the buffer holds
  check(readsInvalid(endsPast), "a directory that ends past the buffer reads invalid");

  // 0x15555556 * 12 = 0x100000008: in 32-bit arithmetic the directory would end at rva + 8,
  // inside this buffer.
  Bytes wraps32 = good;
  put32(wraps32, 8, 0x15555556u);
  check(readsInvalid(wraps32), "a stream count whose byte size wraps 32 bits reads invalid");
  Bytes maxCount = good;
  put32(maxCount, 8, 0xFFFFFFFFu);
  put32(maxCount, 12, 0xFFFFFFFFu);
  check(readsInvalid(maxCount), "the largest stream count at the largest offset reads invalid");

  Bytes zero = good;
  put32(zero, 8, 0);
  check(readsInvalid(zero), "zero streams read invalid");
}

void byteSearch() {
  const Bytes hay = {1, 2, 3, 4, 5, 6, 7, 8};
  check(containsBytes(hay, Bytes{1, 2, 3}), "a needle at the start is found");
  check(containsBytes(hay, Bytes{6, 7, 8}), "a needle at the very end is found");
  check(containsBytes(hay, hay), "a needle equal to the buffer is found");
  check(!containsBytes(hay, Bytes{7, 8, 9}), "a needle that runs past the end is not found");
  check(!containsBytes(hay, Bytes{2, 4}), "an absent needle is not found");
  check(!containsBytes(hay, Bytes{1, 2, 3, 4, 5, 6, 7, 8, 9}),
        "a needle longer than the buffer is not found");
  check(!containsBytes(Bytes{}, Bytes{1}), "a needle in an empty buffer is not found");
  // An empty needle occurs in every buffer, the empty one too (as for std::search). The dump
  // checks never pass one: their needles are 32 or 256 bytes.
  check(containsBytes(hay, Bytes{}), "an empty needle is found");
  check(containsBytes(Bytes{}, Bytes{}), "an empty needle is found in an empty buffer");
}

void patterns() {
  const Bytes s = pattern(g_stackSeed);
  const Bytes h = pattern(g_heapSeed);
  check(s == pattern(g_stackSeed) && h == pattern(g_heapSeed),
        "the patterns are reproducible from their seeds (the parent recomputes the child's)");
  bool topBits = true;
  for (std::size_t i = 0; i < kPatternSize; ++i) topBits = topBits && s[i] >= 0x80 && h[i] >= 0x80;
  check(topBits, "every byte of S and H has its top bit set");
  check(s != h, "S and H differ");
  bool disjoint = true;
  for (std::size_t off = 0; off < kPatternSize; off += kPieceSize) {
    disjoint = disjoint && !containsBytes(h, piece(s, off, kPieceSize)) &&
               !containsBytes(s, piece(h, off, kPieceSize));
  }
  check(disjoint, "no 32-byte piece of S occurs in H and none of H in S");
}

// ---- E17 1A.11: synthetic whole dumps for the app's stack filter ----------------------------
std::uint64_t get64(const Bytes& b, std::size_t at) {
  std::uint64_t v = 0;
  for (std::size_t i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(b[at + i]) << (8 * i);
  return v;
}
std::uint32_t get32(const Bytes& b, std::size_t at) {
  std::uint32_t v = 0;
  for (std::size_t i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(b[at + i]) << (8 * i);
  return v;
}

// The index in the thread list of the thread that the exception stream (6) names, or -1 when
// the dump has no exception stream, the stream is shorter than its ThreadId or lies outside the
// dump, or no thread of the list has that ThreadId. `l` is the layout of `dump`.
std::int64_t exceptionThreadIndex(const Bytes& dump, const MinidumpLayout& l) {
  if (!l.ok()) return -1;
  for (std::uint32_t i = 0; i < l.streamCount; ++i) {
    const std::size_t e = static_cast<std::size_t>(l.directoryRva) + 12u * i;
    if (get32(dump, e) != cryostudio::crash::minidump_layout::kExceptionStream) continue;
    const std::uint64_t size = get32(dump, e + 4);
    const std::uint64_t rva = get32(dump, e + 8);
    if (size < 4 || rva + 4 > dump.size()) return -1;
    const std::uint32_t id = get32(dump, static_cast<std::size_t>(rva));
    for (std::uint32_t t = 0; t < l.threadCount; ++t) {
      if (cryostudio::crash::minidumpThreadId(dump.data(), l, t) == id) return t;
    }
    return -1;
  }
  return -1;
}

struct SynThread {
  std::uint64_t stackStart = 0;
  Bytes stack;     // the stack bytes, as the dump stores them
  Bytes context;   // stands for the CONTEXT record; the filter must not touch it
};
struct SynModule {
  std::uint64_t base = 0;
  std::uint32_t size = 0;
};
// Each module also gets a name string ("m<index>.dll" in UTF-16), a CodeView record of 24 bytes
// (0x52) and a misc record of 8 bytes (0x53), placed by the builder.
struct SynRange {
  std::uint64_t start = 0;
  Bytes data;
};
struct SynSpec {
  std::vector<SynThread> threads;
  std::vector<SynModule> modules;
  std::vector<SynRange> ranges;  // memory-list ranges besides the stacks
  bool threadList = true;
  bool moduleList = true;
  bool memoryList = true;
  std::vector<std::uint32_t> extraStreams;  // further directory entries, 16 bytes of 0x5A each
};

// Where the builder put everything, so a case can check or change it.
struct SynDump {
  Bytes bytes;
  std::size_t directoryRva = 0;
  std::size_t threadListRva = 0, moduleListRva = 0, memoryListRva = 0;
  std::vector<std::size_t> stackRva, contextRva, rangeRva, extraRva;
  std::vector<std::size_t> nameRva, nameSize, cvRva, miscRva;  // per module; nameSize with the
                                                               // length field and the null
  // The directory entry of stream `type` (the first one), or 0 when there is none.
  std::size_t entry(std::uint32_t type) const {
    const std::size_t n = static_cast<std::size_t>(bytes[8]) | (std::size_t{bytes[9]} << 8);
    for (std::size_t i = 0; i < n; ++i) {
      const std::size_t e = directoryRva + i * 12;
      if (bytes[e] == type && bytes[e + 1] == 0 && bytes[e + 2] == 0 && bytes[e + 3] == 0) return e;
    }
    return 0;
  }
  std::size_t threadEntry(std::size_t t) const { return threadListRva + 4 + t * 48; }
  std::size_t moduleEntry(std::size_t m) const { return moduleListRva + 4 + m * 108; }
  std::size_t memoryEntry(std::size_t r) const { return memoryListRva + 4 + r * 16; }
};

// Layout: header | directory | thread list | module list | memory list (each stack, then each
// range) | extra stream data | per module: name, CodeView record, misc record | contexts |
// 3 padding bytes | stacks | ranges. The buffer ends with the last byte the dump refers to, so
// every truncation cuts something the filter reads.
SynDump buildDump(const SynSpec& spec) {
  SynDump d;
  std::vector<std::uint32_t> streams;
  if (spec.threadList) streams.push_back(3);
  if (spec.moduleList) streams.push_back(4);
  if (spec.memoryList) streams.push_back(5);
  for (std::uint32_t x : spec.extraStreams) streams.push_back(x);
  const std::size_t nThreads = spec.threads.size();
  const std::size_t nModules = spec.modules.size();
  const std::size_t nRanges = nThreads + spec.ranges.size();

  std::size_t at = 32;
  d.directoryRva = at;
  at += streams.size() * 12;
  d.threadListRva = at;
  at += 4 + nThreads * 48;
  d.moduleListRva = at;
  at += 4 + nModules * 108;
  d.memoryListRva = at;
  at += 4 + nRanges * 16;
  for (std::size_t i = 0; i < spec.extraStreams.size(); ++i) {
    d.extraRva.push_back(at);
    at += 16;
  }
  for (std::size_t m = 0; m < nModules; ++m) {
    const std::string name = "m" + std::to_string(m) + ".dll";
    d.nameRva.push_back(at);
    d.nameSize.push_back(4 + 2 * name.size() + 2);
    at += 4 + 2 * name.size() + 2;
    d.cvRva.push_back(at);
    at += 24;
    d.miscRva.push_back(at);
    at += 8;
  }
  for (const SynThread& t : spec.threads) {
    d.contextRva.push_back(at);
    at += t.context.size();
  }
  const std::size_t padRva = at;
  at += 3;
  for (const SynThread& t : spec.threads) {
    d.stackRva.push_back(at);
    at += t.stack.size();
  }
  for (const SynRange& r : spec.ranges) {
    d.rangeRva.push_back(at);
    at += r.data.size();
  }

  Bytes& b = d.bytes;
  b.assign(at, 0);
  b[0] = 'M'; b[1] = 'D'; b[2] = 'M'; b[3] = 'P';
  put32(b, 4, 0xA793u);
  put32(b, 8, static_cast<std::uint32_t>(streams.size()));
  put32(b, 12, static_cast<std::uint32_t>(d.directoryRva));
  put64(b, 24, kCrashDumpType);
  std::size_t extra = 0;
  for (std::size_t i = 0; i < streams.size(); ++i) {
    const std::size_t e = d.directoryRva + i * 12;
    put32(b, e, streams[i]);
    std::size_t rva = 0, size = 0;
    switch (streams[i]) {
      case 3: rva = d.threadListRva; size = 4 + nThreads * 48; break;
      case 4: rva = d.moduleListRva; size = 4 + nModules * 108; break;
      case 5: rva = d.memoryListRva; size = 4 + nRanges * 16; break;
      default: break;
    }
    if (i >= streams.size() - spec.extraStreams.size()) {
      rva = d.extraRva[extra++];
      size = 16;
    }
    put32(b, e + 4, static_cast<std::uint32_t>(size));
    put32(b, e + 8, static_cast<std::uint32_t>(rva));
  }
  put32(b, d.threadListRva, static_cast<std::uint32_t>(nThreads));
  for (std::size_t t = 0; t < nThreads; ++t) {
    const std::size_t e = d.threadEntry(t);
    put32(b, e, static_cast<std::uint32_t>(0x100 + t));         // ThreadId
    put64(b, e + 16, 0x000000C0DE000000ull + t * 0x1000);       // Teb
    put64(b, e + 24, spec.threads[t].stackStart);
    put32(b, e + 32, static_cast<std::uint32_t>(spec.threads[t].stack.size()));
    put32(b, e + 36, static_cast<std::uint32_t>(d.stackRva[t]));
    put32(b, e + 40, static_cast<std::uint32_t>(spec.threads[t].context.size()));
    put32(b, e + 44, static_cast<std::uint32_t>(d.contextRva[t]));
  }
  put32(b, d.moduleListRva, static_cast<std::uint32_t>(nModules));
  for (std::size_t m = 0; m < nModules; ++m) {
    const std::size_t e = d.moduleEntry(m);
    for (std::size_t i = 0; i < 108; ++i) b[e + i] = 0x4D;  // the fields the filter does not read
    put64(b, e, spec.modules[m].base);
    put32(b, e + 8, spec.modules[m].size);
    put32(b, e + 20, static_cast<std::uint32_t>(d.nameRva[m]));
    put32(b, e + 76, 24);
    put32(b, e + 80, static_cast<std::uint32_t>(d.cvRva[m]));
    put32(b, e + 84, 8);
    put32(b, e + 88, static_cast<std::uint32_t>(d.miscRva[m]));
    const std::string name = "m" + std::to_string(m) + ".dll";
    put32(b, d.nameRva[m], static_cast<std::uint32_t>(2 * name.size()));
    for (std::size_t k = 0; k < name.size(); ++k) {
      b[d.nameRva[m] + 4 + 2 * k] = static_cast<unsigned char>(name[k]);
    }
    for (std::size_t k = 0; k < 24; ++k) b[d.cvRva[m] + k] = 0x52;
    for (std::size_t k = 0; k < 8; ++k) b[d.miscRva[m] + k] = 0x53;
  }
  put32(b, d.memoryListRva, static_cast<std::uint32_t>(nRanges));
  for (std::size_t t = 0; t < nThreads; ++t) {
    const std::size_t e = d.memoryEntry(t);
    put64(b, e, spec.threads[t].stackStart);
    put32(b, e + 8, static_cast<std::uint32_t>(spec.threads[t].stack.size()));
    put32(b, e + 12, static_cast<std::uint32_t>(d.stackRva[t]));
  }
  for (std::size_t r = 0; r < spec.ranges.size(); ++r) {
    const std::size_t e = d.memoryEntry(nThreads + r);
    put64(b, e, spec.ranges[r].start);
    put32(b, e + 8, static_cast<std::uint32_t>(spec.ranges[r].data.size()));
    put32(b, e + 12, static_cast<std::uint32_t>(d.rangeRva[r]));
  }
  for (std::size_t i = 0; i < d.extraRva.size(); ++i) {
    for (std::size_t k = 0; k < 16; ++k) b[d.extraRva[i] + k] = 0x5A;
  }
  for (std::size_t t = 0; t < nThreads; ++t) {
    std::copy(spec.threads[t].context.begin(), spec.threads[t].context.end(),
              b.begin() + static_cast<std::ptrdiff_t>(d.contextRva[t]));
    std::copy(spec.threads[t].stack.begin(), spec.threads[t].stack.end(),
              b.begin() + static_cast<std::ptrdiff_t>(d.stackRva[t]));
  }
  for (std::size_t k = 0; k < 3; ++k) b[padRva + k] = 0xEE;
  for (std::size_t r = 0; r < spec.ranges.size(); ++r) {
    std::copy(spec.ranges[r].data.begin(), spec.ranges[r].data.end(),
              b.begin() + static_cast<std::ptrdiff_t>(d.rangeRva[r]));
  }
  return d;
}

Bytes filled(std::size_t n, unsigned char v) { return Bytes(n, v); }

Bytes words(const std::vector<std::uint64_t>& values) {
  Bytes out(values.size() * 8, 0);
  for (std::size_t i = 0; i < values.size(); ++i) put64(out, i * 8, values[i]);
  return out;
}

std::string statusName(StackFilterStatus s) {
  return std::string(stackFilterStatusText(s)) + " (" +
         std::to_string(static_cast<unsigned>(s)) + ")";
}

// The first byte where two buffers differ, for a failure message.
std::string firstDifference(const Bytes& a, const Bytes& b) {
  if (a.size() != b.size()) {
    return "sizes " + std::to_string(a.size()) + " and " + std::to_string(b.size());
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i] != b[i]) {
      return "first difference at offset " + std::to_string(i) + ": " + hex(a[i]) + " and " +
             hex(b[i]);
    }
  }
  return "no difference";
}

// The addresses of the main synthetic dump.
constexpr std::uint64_t kM1Base = 0x00007FF6A0000000ull;
constexpr std::uint32_t kM1Size = 0x10000u;
constexpr std::uint64_t kM2Base = 0x00007FFB30000000ull;
constexpr std::uint32_t kM2Size = 0x2000u;
constexpr std::uint64_t kT1Start = 0x0000000000A0F000ull;  // 256 bytes, 32 words
constexpr std::uint64_t kT2Start = 0x0000000000B0E000ull;  // 64 bytes, 8 words
constexpr std::uint64_t kOutStart = 0x0000020000001000ull;  // outside every module

std::uint64_t doubleBits(double v) {
  std::uint64_t u = 0;
  std::memcpy(&u, &v, sizeof(u));
  return u;
}

std::uint64_t textBits(const char (&s)[9]) {
  std::uint64_t u = 0;
  for (std::size_t i = 0; i < 8; ++i) u |= static_cast<std::uint64_t>(static_cast<unsigned char>(s[i])) << (8 * i);
  return u;
}

// Two threads, two modules, a memory list with both stacks, one range inside a module, one range
// outside every module and one that crosses the end of a module. Each of the three ranges is
// cleared whole: a range that is not a stack is cleared, also inside a module. The words of T1,
// by index:
//   0-7  a planted pattern (64 bytes of S)              cleared
//   8    an address inside M1                           kept
//   9    an address inside T2's stack                   kept
//   10   M1's first address (base)                      kept
//   11   M1's last address (base + size - 1)            kept
//   12   M1's base + size                               cleared
//   13   M1's base - 1                                  cleared
//   14   T2's first address (start)                     kept
//   15   T2's last address (start + size - 1)           kept
//   16   T2's start + size                              cleared
//   17   T2's start - 1                                 cleared
//   18   a small integer (42)                           cleared
//   19   a double (273.15)                              cleared
//   20   eight bytes of text ("Fin 0.8m")               cleared
//   21   an address inside T1's own stack               kept
//   22   an address inside M2                           kept
//   23-31 zero                                          stay zero, not counted
// The words of T2: 0 an address inside M2 (kept), 1 a large number (cleared), 2 T1's start
// (kept), 3-7 zero (stay zero, not counted).
const std::vector<std::size_t> kT1Kept = {8, 9, 10, 11, 14, 15, 21, 22};
const std::vector<std::size_t> kT2Kept = {0, 2};

SynSpec mainSpec() {
  const Bytes s = pattern(g_stackSeed);
  std::vector<std::uint64_t> t1(32, 0);
  for (std::size_t i = 0; i < 8; ++i) t1[i] = get64(s, i * 8);
  t1[8] = kM1Base + 0x1234;
  t1[9] = kT2Start + 0x18;
  t1[10] = kM1Base;
  t1[11] = kM1Base + kM1Size - 1;
  t1[12] = kM1Base + kM1Size;
  t1[13] = kM1Base - 1;
  t1[14] = kT2Start;
  t1[15] = kT2Start + 64 - 1;
  t1[16] = kT2Start + 64;
  t1[17] = kT2Start - 1;
  t1[18] = 42;
  t1[19] = doubleBits(273.15);
  t1[20] = textBits("Fin 0.8m");
  t1[21] = kT1Start + 0x80;
  t1[22] = kM2Base + 0x10;
  std::vector<std::uint64_t> t2(8, 0);
  t2[0] = kM2Base + 0x100;
  t2[1] = 0x1122334455667788ull;
  t2[2] = kT1Start;

  SynSpec spec;
  spec.threads = {{kT1Start, words(t1), filled(32, 0xC1)}, {kT2Start, words(t2), filled(32, 0xC2)}};
  spec.modules = {{kM1Base, kM1Size}, {kM2Base, kM2Size}};
  spec.ranges = {{kM2Base + 0x100, filled(32, 0xCC)},                     // inside M2: cleared
                 {kOutStart, Bytes(s.begin() + 64, s.begin() + 112)},     // outside: cleared
                 {kM2Base + kM2Size - 16, filled(32, 0xCD)}};             // crosses M2's end
  return spec;
}

void filterKeepsAndClears() {
  const SynSpec spec = mainSpec();
  const SynDump d = buildDump(spec);
  Bytes b = d.bytes;
  const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
  check(r.ok(), "the main synthetic dump is filtered, status " + statusName(r.status));

  // The expected bytes: the input with every word that is not kept and every range that is not
  // a stack set to zero.
  Bytes expected = d.bytes;
  for (std::size_t w = 0; w < 32; ++w) {
    if (std::find(kT1Kept.begin(), kT1Kept.end(), w) == kT1Kept.end()) {
      put64(expected, d.stackRva[0] + 8 * w, 0);
    }
  }
  for (std::size_t w = 0; w < 8; ++w) {
    if (std::find(kT2Kept.begin(), kT2Kept.end(), w) == kT2Kept.end()) {
      put64(expected, d.stackRva[1] + 8 * w, 0);
    }
  }
  for (std::size_t k = 0; k < 32; ++k) expected[d.rangeRva[0] + k] = 0;
  for (std::size_t k = 0; k < 48; ++k) expected[d.rangeRva[1] + k] = 0;
  for (std::size_t k = 0; k < 32; ++k) expected[d.rangeRva[2] + k] = 0;

  const Bytes s = pattern(g_stackSeed);
  check(!containsBytes(b, piece(s, 0, 16)) && !containsBytes(b, piece(s, 64, 16)),
        "the planted pattern is gone from the stack and from the range outside every module");
  bool pointersKept = true;
  for (std::size_t w : kT1Kept) {
    pointersKept = pointersKept && get64(b, d.stackRva[0] + 8 * w) == get64(d.bytes, d.stackRva[0] + 8 * w);
  }
  for (std::size_t w : kT2Kept) {
    pointersKept = pointersKept && get64(b, d.stackRva[1] + 8 * w) == get64(d.bytes, d.stackRva[1] + 8 * w);
  }
  check(pointersKept, "every word that points into a module or a stack, bounds included, is "
                      "unchanged");
  bool othersZero = true;
  for (std::size_t w = 0; w < 32; ++w) {
    if (std::find(kT1Kept.begin(), kT1Kept.end(), w) != kT1Kept.end()) continue;
    if (get64(b, d.stackRva[0] + 8 * w) != 0) {
      othersZero = false;
      check(false, "T1 word " + std::to_string(w) + " is zero after the filter, it is " +
                       hex(get64(b, d.stackRva[0] + 8 * w)));
    }
  }
  check(othersZero, "every other word of T1 (pattern, base + size, base - 1, start + size, "
                    "start - 1, integer, double, text) is zero");
  bool insideZero = true;
  for (std::size_t k = 0; k < 32; ++k) insideZero = insideZero && b[d.rangeRva[0] + k] == 0;
  check(insideZero, "the range inside a module is zero (a module image also holds data)");
  bool outZero = true;
  for (std::size_t k = 0; k < 48; ++k) outZero = outZero && b[d.rangeRva[1] + k] == 0;
  for (std::size_t k = 0; k < 32; ++k) outZero = outZero && b[d.rangeRva[2] + k] == 0;
  check(outZero, "the range outside every module and the range across a module's end are zero");
  bool contexts = true;
  for (std::size_t t = 0; t < 2; ++t) {
    for (std::size_t k = 0; k < 32; ++k) {
      contexts = contexts && b[d.contextRva[t] + k] == d.bytes[d.contextRva[t] + k];
    }
  }
  check(contexts, "the thread contexts are unchanged");
  check(b == expected, "the filtered dump equals the expected bytes (every byte outside the "
                       "cleared words and ranges unchanged): " + firstDifference(b, expected));
  // Cleared counts only what was not zero: 15 words of T1 (8 of the pattern, 4 bounds, the
  // integer, the double, the text) and 1 of T2; the 14 zero words are not counted. The other
  // bytes are the three ranges (32 + 48 + 32), none of them zero.
  check(r.stackWordsKept == 10, "10 stack words kept, got " + std::to_string(r.stackWordsKept));
  check(r.stackWordsCleared == 16,
        "16 non-zero stack words cleared, got " + std::to_string(r.stackWordsCleared));
  check(r.otherBytesCleared == 112,
        "112 other non-zero bytes cleared (32 + 48 + 32), got " +
            std::to_string(r.otherBytesCleared));
  check(r.modulesIgnored == 0, "no module ignored, got " + std::to_string(r.modulesIgnored));
  check(r.threads == 2 && r.modules == 2, "2 threads and 2 modules counted, got " +
                                              std::to_string(r.threads) + " and " +
                                              std::to_string(r.modules));

  // Twice gives the same bytes as once, and the second run clears nothing.
  Bytes again = b;
  const StackFilterResult r2 = filterMinidumpStacks(again.data(), again.size());
  check(r2.ok() && again == b, "running the filter twice gives the same bytes as once: " +
                                   statusName(r2.status) + ", " + firstDifference(again, b));
  check(r2.stackWordsKept == 10 && r2.stackWordsCleared == 0 && r2.otherBytesCleared == 0,
        "the second run reports 10 kept, 0 cleared and 0 other bytes, got " +
            std::to_string(r2.stackWordsKept) + ", " + std::to_string(r2.stackWordsCleared) +
            " and " + std::to_string(r2.otherBytesCleared));

  // The layout code the Windows cases use reads the same dump.
  const MinidumpLayout l = readMinidumpLayout(d.bytes.data(), d.bytes.size());
  check(l.ok() && l.threadCount == 2 && l.moduleCount == 2 && l.memoryCount == 5,
        "the layout reads 2 threads, 2 modules and 5 memory ranges");
}

void filterAlignment() {
  // T1 starts 3 bytes past a multiple of 8: 5 bytes before the first aligned word (0xAA), then
  // three words (a module address, a large number, an address in T1's own stack), then 3 bytes
  // after the last whole word (0xBB). T2 is 4 bytes long and starts 7 bytes before a multiple
  // of 8, so the bytes before its first aligned word would be more than the stack holds: no
  // whole word, every byte cleared.
  const std::uint64_t start = 0x0000000000A0F003ull;
  Bytes t1(32, 0);
  for (std::size_t k = 0; k < 5; ++k) t1[k] = 0xAA;
  put64(t1, 5, kM1Base + 8);
  put64(t1, 13, 0x0123456789ABCDEFull);
  put64(t1, 21, start);
  for (std::size_t k = 29; k < 32; ++k) t1[k] = 0xBB;
  SynSpec spec;
  spec.threads = {{start, t1, filled(16, 0xC1)}, {0x0000000000B0E001ull, filled(4, 0xAB), filled(16, 0xC2)}};
  spec.modules = {{kM1Base, kM1Size}};
  const SynDump d = buildDump(spec);
  Bytes b = d.bytes;
  const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
  check(r.ok(), "a stack at an address that is not a multiple of 8 is filtered, status " +
                    statusName(r.status));
  Bytes expected = d.bytes;
  for (std::size_t k = 0; k < 5; ++k) expected[d.stackRva[0] + k] = 0;
  put64(expected, d.stackRva[0] + 13, 0);
  for (std::size_t k = 29; k < 32; ++k) expected[d.stackRva[0] + k] = 0;
  for (std::size_t k = 0; k < 4; ++k) expected[d.stackRva[1] + k] = 0;
  check(b == expected, "the words are aligned to the address: the 5 bytes before and the 3 bytes "
                       "after are zero, the module and stack addresses stay, the number is zero; "
                       "a 4-byte stack is zero: " + firstDifference(b, expected));
  check(r.stackWordsKept == 2 && r.stackWordsCleared == 1 && r.otherBytesCleared == 12,
        "2 words kept, 1 cleared, 12 other bytes cleared (5 + 3 + 4), got " +
            std::to_string(r.stackWordsKept) + ", " + std::to_string(r.stackWordsCleared) +
            ", " + std::to_string(r.otherBytesCleared));
  // A second run over the output: the bytes before and after the whole words are zero now, so
  // nothing is counted as cleared.
  Bytes again = b;
  const StackFilterResult r2 = filterMinidumpStacks(again.data(), again.size());
  check(r2.ok() && again == b && r2.stackWordsKept == 2 && r2.stackWordsCleared == 0 &&
            r2.otherBytesCleared == 0,
        "a second run over an unaligned stack changes nothing and reports 2 kept, 0 cleared and "
        "0 other bytes, got " + std::to_string(r2.stackWordsKept) + ", " +
            std::to_string(r2.stackWordsCleared) + " and " + std::to_string(r2.otherBytesCleared) +
            ", status " + statusName(r2.status) + ", " + firstDifference(again, b));
}

void filterEmptyCases() {
  {
    SynSpec spec;
    spec.modules = {{kM1Base, kM1Size}};
    spec.ranges = {{kOutStart, filled(24, 0x99)}};
    const SynDump d = buildDump(spec);
    Bytes b = d.bytes;
    const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
    Bytes expected = d.bytes;
    for (std::size_t k = 0; k < 24; ++k) expected[d.rangeRva[0] + k] = 0;
    check(r.ok() && r.threads == 0 && r.modules == 1 && r.stackWordsKept == 0 &&
              r.stackWordsCleared == 0 && r.otherBytesCleared == 24 && b == expected,
          "a dump with no thread is filtered: its range outside every module is zero, status " +
              statusName(r.status) + ", " + firstDifference(b, expected));
  }
  {
    // T2's stack has size 0: it is filtered as nothing, and an address equal to its start is not
    // inside it.
    SynSpec spec;
    spec.threads = {{kT1Start, words({kM1Base, kT2Start, kT1Start + 8}), filled(16, 0xC1)},
                    {kT2Start, Bytes{}, filled(16, 0xC2)}};
    spec.modules = {{kM1Base, kM1Size}};
    const SynDump d = buildDump(spec);
    Bytes b = d.bytes;
    const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
    Bytes expected = d.bytes;
    put64(expected, d.stackRva[0] + 8, 0);
    check(r.ok() && r.threads == 2 && r.stackWordsKept == 2 && r.stackWordsCleared == 1 &&
              r.otherBytesCleared == 0 && b == expected,
          "a thread whose stack size is 0 is accepted, and the address of its start is cleared "
          "from the other stack, status " + statusName(r.status) + ", " +
              firstDifference(b, expected));
  }
  {
    // A comment stream (CommentStreamA, 10) is left alone, like every stream the filter does
    // not name.
    SynSpec spec = mainSpec();
    spec.extraStreams = {10};
    const SynDump d = buildDump(spec);
    Bytes b = d.bytes;
    const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
    bool same = true;
    for (std::size_t k = 0; k < 16; ++k) same = same && b[d.extraRva[0] + k] == 0x5A;
    check(r.ok() && same, "a dump with a CommentStreamA (10) is filtered and that stream is "
                          "unchanged, status " + statusName(r.status));
  }
}

// One refusal: the filter returns `want` and changes no byte.
void expectRefusal(const std::string& what, Bytes b, StackFilterStatus want) {
  const Bytes before = b;
  const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
  check(r.status == want, "refusal, " + what + ": expected " + statusName(want) + ", got " +
                              statusName(r.status));
  check(b == before, "refusal, " + what + ": the buffer is unchanged, " +
                         firstDifference(b, before));
  check(r.stackWordsKept == 0 && r.stackWordsCleared == 0 && r.otherBytesCleared == 0,
        "refusal, " + what + ": no word or byte is counted");
}

// Moves the bytes of thread t's stack (in the thread entry and in its memory-list entry).
void setStackRva(SynDump& d, std::size_t t, std::uint32_t rva) {
  put32(d.bytes, d.threadEntry(t) + 36, rva);
  put32(d.bytes, d.memoryEntry(t) + 12, rva);
}

void filterRefusals() {
  using S = StackFilterStatus;
  const SynSpec spec = mainSpec();
  const SynDump good = buildDump(spec);
  {
    Bytes b = good.bytes;
    const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
    check(r.ok(), "the base of the filter's refusal cases is accepted");
  }
  // (d) The header or directory is not valid.
  {
    Bytes b = good.bytes;
    b[3] = 'Q';
    expectRefusal("a wrong signature (MDMQ)", b, S::kBadHeader);
    expectRefusal("a buffer of 31 bytes", Bytes(good.bytes.begin(), good.bytes.begin() + 31),
                  S::kBadHeader);
    const StackFilterResult r = filterMinidumpStacks(nullptr, 100);
    check(r.status == S::kBadHeader, "refusal, a null pointer: " + statusName(r.status));
  }
  {
    Bytes b = good.bytes;
    put32(b, 8, 0);
    expectRefusal("zero streams", b, S::kBadDirectory);
    b = good.bytes;
    put32(b, 12, static_cast<std::uint32_t>(good.bytes.size() - 20));
    expectRefusal("a directory that ends past the buffer", b, S::kBadDirectory);
    b = good.bytes;
    put32(b, 12, 0xFFFFFFFFu);
    put32(b, 8, 0xFFFFFFFFu);
    expectRefusal("the largest stream count at the largest offset", b, S::kBadDirectory);
  }
  // A list stream twice.
  for (std::uint32_t type : {3u, 4u, 5u}) {
    SynSpec twice = spec;
    twice.extraStreams = {type};
    expectRefusal("stream " + std::to_string(type) + " twice", buildDump(twice).bytes,
                  S::kDuplicateStream);
  }
  // A required stream is missing.
  {
    SynSpec s = spec;
    s.threadList = false;
    expectRefusal("no thread list", buildDump(s).bytes, S::kNoThreadList);
    s = spec;
    s.moduleList = false;
    expectRefusal("no module list", buildDump(s).bytes, S::kNoModuleList);
  }
  // Streams with memory the filter does not read.
  {
    SynSpec s = spec;
    s.extraStreams = {8};
    expectRefusal("a ThreadExListStream (8)", buildDump(s).bytes, S::kHasThreadExList);
    s.extraStreams = {9};
    expectRefusal("a Memory64ListStream (9)", buildDump(s).bytes, S::kHasMemory64List);
  }
  // A list, or an entry of it, outside the buffer or its stream.
  {
    Bytes b = good.bytes;
    put32(b, good.entry(3) + 4, static_cast<std::uint32_t>(good.bytes.size()));
    expectRefusal("a thread list that runs past the buffer", b, S::kThreadListOutside);
    b = good.bytes;
    put32(b, good.threadListRva, 3);
    expectRefusal("a thread count one more than its stream holds", b, S::kThreadListOutside);
    b = good.bytes;
    put32(b, good.entry(3) + 4, 3);
    expectRefusal("a thread list stream of 3 bytes (no room for the count)", b,
                  S::kThreadListOutside);
    b = good.bytes;
    put32(b, good.entry(4) + 8, static_cast<std::uint32_t>(good.bytes.size() - 8));
    expectRefusal("a module list that runs past the buffer", b, S::kModuleListOutside);
    b = good.bytes;
    put32(b, good.moduleListRva, 3);
    expectRefusal("a module count one more than its stream holds", b, S::kModuleListOutside);
    b = good.bytes;
    put32(b, good.entry(5) + 8, 0xFFFFFFF0u);
    expectRefusal("a memory list at offset 0xFFFFFFF0", b, S::kMemoryListOutside);
    b = good.bytes;
    put32(b, good.memoryListRva, 6);
    expectRefusal("a memory range count one more than its stream holds", b,
                  S::kMemoryListOutside);
    b = good.bytes;
    put32(b, good.threadListRva, 0xFFFFFFFFu);
    expectRefusal("a thread count of 0xFFFFFFFF", b, S::kThreadListOutside);
    // 0x05555556 * 48 = 0x100000020: in 32-bit arithmetic the entries would take 32 bytes and
    // fit in the stream of 100 bytes.
    b = good.bytes;
    put32(b, good.threadListRva, 0x05555556u);
    expectRefusal("a thread count whose byte size wraps 32 bits", b, S::kThreadListOutside);
  }
  {
    // 0x15555556 * 12 = 0x100000008: in 32-bit arithmetic the directory would take 8 bytes.
    Bytes b = good.bytes;
    put32(b, 8, 0x15555556u);
    expectRefusal("a stream count whose byte size wraps 32 bits", b, S::kBadDirectory);
  }
  // Bytes outside the buffer.
  {
    SynDump d = good;
    setStackRva(d, 1, static_cast<std::uint32_t>(good.bytes.size() - 8));
    expectRefusal("a stack whose bytes run 56 bytes past the buffer", d.bytes, S::kStackOutside);
    Bytes b = good.bytes;
    put32(b, good.threadEntry(0) + 32, 0xFFFFFFFFu);
    put32(b, good.threadEntry(0) + 36, 0xFFFFFFFFu);
    expectRefusal("a stack of 0xFFFFFFFF bytes at offset 0xFFFFFFFF", b, S::kStackOutside);
    b = good.bytes;
    put32(b, good.memoryEntry(3) + 12, static_cast<std::uint32_t>(good.bytes.size() - 1));
    expectRefusal("a memory range whose bytes run past the buffer", b, S::kRangeOutside);
  }
  // Address ranges that wrap the 64-bit space.
  {
    Bytes b = good.bytes;
    put64(b, good.threadEntry(1) + 24, 0xFFFFFFFFFFFFFFE0ull);  // + 64 passes 2^64
    put64(b, good.memoryEntry(1), 0xFFFFFFFFFFFFFFE0ull);
    expectRefusal("a stack whose addresses wrap", b, S::kAddressWraps);
    b = good.bytes;
    put64(b, good.moduleEntry(1), 0xFFFFFFFFFFFFF000ull);  // + 0x2000 passes 2^64
    expectRefusal("a module whose image wraps", b, S::kAddressWraps);
    b = good.bytes;
    put64(b, good.memoryEntry(3), 0xFFFFFFFFFFFFFFF0ull);  // + 48 passes 2^64
    expectRefusal("a memory range whose addresses wrap", b, S::kAddressWraps);
  }
  // A memory range that only partly overlaps a stack's bytes.
  {
    Bytes b = good.bytes;
    put32(b, good.memoryEntry(3) + 12, static_cast<std::uint32_t>(good.stackRva[0] + 8));
    expectRefusal("a memory range inside a stack's bytes", b, S::kRangePartlyStack);
    b = good.bytes;
    put32(b, good.memoryEntry(0) + 8, 128);  // T1's range: same offset, half the size
    expectRefusal("a memory range at a stack's offset with half its size", b,
                  S::kRangePartlyStack);
  }
  // Something the filter would change overlaps what it reads or must not touch.
  {
    SynDump d = good;
    setStackRva(d, 1, static_cast<std::uint32_t>(good.threadListRva));
    expectRefusal("a stack over the thread list", d.bytes, S::kOverlapsStructure);
    d = good;
    setStackRva(d, 1, 0);
    expectRefusal("a stack over the header", d.bytes, S::kOverlapsStructure);
    Bytes b = good.bytes;
    put32(b, good.memoryEntry(3) + 12, static_cast<std::uint32_t>(good.contextRva[0]));
    put32(b, good.memoryEntry(3) + 8, 16);
    expectRefusal("a range to clear over a thread context", b, S::kOverlapsStructure);
    b = good.bytes;
    put32(b, good.memoryEntry(3) + 12, static_cast<std::uint32_t>(good.directoryRva));
    put32(b, good.memoryEntry(3) + 8, 12);
    expectRefusal("a range to clear over the directory", b, S::kOverlapsStructure);
  }
  // Every truncation of the well-formed dump is refused and changes no byte.
  bool allRefused = true;
  for (std::size_t n = 0; n < good.bytes.size(); ++n) {
    Bytes cut(good.bytes.begin(), good.bytes.begin() + static_cast<std::ptrdiff_t>(n));
    const Bytes before = cut;
    const StackFilterResult r = filterMinidumpStacks(cut.data(), cut.size());
    if (r.ok() || cut != before) {
      allRefused = false;
      check(false, "a dump truncated to " + std::to_string(n) + " bytes is refused unchanged, "
                   "status " + statusName(r.status));
    }
  }
  check(allRefused, "every truncation of the main synthetic dump is refused and unchanged");
}

// Sets the file bytes of thread t's stack (in the thread entry and in its memory-list entry).
void setStack(SynDump& d, std::size_t t, std::size_t rva, std::size_t size) {
  put32(d.bytes, d.threadEntry(t) + 32, static_cast<std::uint32_t>(size));
  put32(d.bytes, d.threadEntry(t) + 36, static_cast<std::uint32_t>(rva));
  put32(d.bytes, d.memoryEntry(t) + 8, static_cast<std::uint32_t>(size));
  put32(d.bytes, d.memoryEntry(t) + 12, static_cast<std::uint32_t>(rva));
}

// Sets the file bytes of memory-list entry r.
void setRange(Bytes& b, const SynDump& d, std::size_t r, std::size_t rva, std::size_t size) {
  put32(b, d.memoryEntry(r) + 8, static_cast<std::uint32_t>(size));
  put32(b, d.memoryEntry(r) + 12, static_cast<std::uint32_t>(rva));
}

// A memory-list range with a stack's start address and size but file bytes of its own is not
// that stack: it is cleared whole. The same for a range whose addresses lie inside a stack.
void filterStackCopyRanges() {
  SynSpec spec = mainSpec();
  const Bytes s = pattern(g_stackSeed);
  spec.ranges.push_back({kT1Start, Bytes(s.begin(), s.begin() + 256)});  // T1's addresses, 256 bytes
  spec.ranges.push_back({kT2Start + 8, filled(16, 0x77)});             // inside T2's addresses
  const SynDump d = buildDump(spec);
  Bytes b = d.bytes;
  const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
  check(r.ok(), "a range with T1's start address and size but its own bytes is accepted, status " +
                    statusName(r.status));
  bool zero = true;
  for (std::size_t k = 0; k < 256; ++k) zero = zero && b[d.rangeRva[3] + k] == 0;
  for (std::size_t k = 0; k < 16; ++k) zero = zero && b[d.rangeRva[4] + k] == 0;
  check(zero, "a range with T1's start address and size but its own bytes, and a range inside "
              "T2's addresses, are cleared whole");
  check(!containsBytes(b, piece(s, 0, 32)) && !containsBytes(b, piece(s, 128, 32)),
        "no 32-byte piece of the pattern is left after the copy of T1's addresses is cleared");
  bool pointersKept = true;
  for (std::size_t w : kT1Kept) {
    pointersKept = pointersKept && get64(b, d.stackRva[0] + 8 * w) == get64(d.bytes, d.stackRva[0] + 8 * w);
  }
  check(pointersKept, "T1's own pointer words stay when a copy of its addresses is cleared");
  check(r.stackWordsKept == 10 && r.stackWordsCleared == 16 && r.otherBytesCleared == 112 + 256 + 16,
        "10 kept, 16 cleared and 384 other bytes (112 + 256 + 16), got " +
            std::to_string(r.stackWordsKept) + ", " + std::to_string(r.stackWordsCleared) + " and " +
            std::to_string(r.otherBytesCleared));
}

// A stack at an aligned address whose size is not a multiple of 8 has its last bytes cleared,
// and a range of fewer than 8 bytes outside every module is cleared.
void filterSmallPieces() {
  Bytes t1(19, 0);
  put64(t1, 0, kM1Base + 8);
  put64(t1, 8, 42);
  for (std::size_t k = 16; k < 19; ++k) t1[k] = 0xBB;
  SynSpec spec;
  spec.threads = {{kT1Start, t1, filled(16, 0xC1)}};
  spec.modules = {{kM1Base, kM1Size}};
  spec.ranges = {{kOutStart, filled(4, 0x77)}};
  const SynDump d = buildDump(spec);
  Bytes b = d.bytes;
  const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
  Bytes expected = d.bytes;
  put64(expected, d.stackRva[0] + 8, 0);
  for (std::size_t k = 16; k < 19; ++k) expected[d.stackRva[0] + k] = 0;
  for (std::size_t k = 0; k < 4; ++k) expected[d.rangeRva[0] + k] = 0;
  check(r.ok() && b == expected,
        "a 19-byte stack at an aligned address loses its last 3 bytes, and a 4-byte range outside "
        "every module is zero, status " + statusName(r.status) + ", " + firstDifference(b, expected));
  check(r.stackWordsKept == 1 && r.stackWordsCleared == 1 && r.otherBytesCleared == 7,
        "1 word kept, 1 cleared, 7 other bytes (3 + 4), got " + std::to_string(r.stackWordsKept) +
            ", " + std::to_string(r.stackWordsCleared) + ", " + std::to_string(r.otherBytesCleared));
  // A second run over the output: the last 3 bytes and the short range are zero now, so nothing
  // is counted as cleared.
  Bytes again = b;
  const StackFilterResult r2 = filterMinidumpStacks(again.data(), again.size());
  check(r2.ok() && again == b && r2.stackWordsKept == 1 && r2.stackWordsCleared == 0 &&
            r2.otherBytesCleared == 0,
        "a second run over a 19-byte stack changes nothing and reports 1 kept, 0 cleared and 0 "
        "other bytes, got " + std::to_string(r2.stackWordsKept) + ", " +
            std::to_string(r2.stackWordsCleared) + " and " + std::to_string(r2.otherBytesCleared) +
            ", status " + statusName(r2.status) + ", " + firstDifference(again, b));
}

// A module whose base is below 0x10000 or whose size is above 1 GiB keeps no value, and the
// filter counts it as ignored. The bounds themselves (base 0x10000, size 1 GiB) are used.
void filterIgnoredModules() {
  constexpr std::uint64_t kLowBase = 0x8000;             // below 0x10000: ignored
  constexpr std::uint64_t kEdgeBase = 0x10000;           // the lowest base used
  constexpr std::uint64_t kBigBase = 0x0000000100000000ull;
  constexpr std::uint32_t kBigSize = 0x40000001u;        // above 1 GiB: ignored
  constexpr std::uint64_t kGiBBase = 0x0000000200000000ull;
  constexpr std::uint32_t kGiBSize = 0x40000000u;        // 1 GiB: used
  SynSpec spec;
  spec.threads = {{kT1Start,
                   words({kLowBase + 0x10, kEdgeBase + 0x10, kBigBase + 0x10, kGiBBase + 0x10,
                          kGiBBase + kGiBSize - 1}),
                   filled(16, 0xC1)}};
  spec.modules = {{kLowBase, 0x1000}, {kEdgeBase, 0x100}, {kBigBase, kBigSize}, {kGiBBase, kGiBSize}};
  const SynDump d = buildDump(spec);
  Bytes b = d.bytes;
  const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
  Bytes expected = d.bytes;
  put64(expected, d.stackRva[0], 0);
  put64(expected, d.stackRva[0] + 16, 0);
  check(r.ok() && b == expected,
        "a word into a module with a base below 0x10000 or a size above 1 GiB is cleared, and a "
        "word into a module with base 0x10000 or size 1 GiB stays, status " +
            statusName(r.status) + ", " + firstDifference(b, expected));
  check(r.modulesIgnored == 2 && r.modules == 4,
        "2 of 4 modules ignored, got " + std::to_string(r.modulesIgnored) + " of " +
            std::to_string(r.modules));
  const MinidumpLayout l = readMinidumpLayout(d.bytes.data(), d.bytes.size());
  check(l.ok() && l.modulesIgnored == 2, "the layout counts 2 ignored modules");
}

// Builds a dump of n threads (each with an empty stack and no context) and m modules.
SynDump manyEntries(std::size_t n, std::size_t m) {
  SynSpec spec;
  spec.memoryList = false;
  for (std::size_t i = 0; i < n; ++i) spec.threads.push_back({kT1Start + 0x10000 * i, Bytes{}, Bytes{}});
  for (std::size_t i = 0; i < m; ++i) spec.modules.push_back({kM1Base + 0x10000 * i, 0x1000});
  return buildDump(spec);
}

void filterLimits() {
  using S = StackFilterStatus;
  {
    Bytes b = manyEntries(4096, 1).bytes;
    const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
    check(r.ok() && r.threads == 4096, "4096 threads are accepted, status " + statusName(r.status));
  }
  expectRefusal("4097 threads", manyEntries(4097, 1).bytes, S::kTooManyEntries);
  {
    Bytes b = manyEntries(1, 4096).bytes;
    const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
    check(r.ok() && r.modules == 4096, "4096 modules are accepted, status " + statusName(r.status));
  }
  expectRefusal("4097 modules", manyEntries(1, 4097).bytes, S::kTooManyEntries);
}

// Refusals added after the review of 2026-12-10. The base is the main dump with an exception
// stream (6).
void filterRefusalsAfterReview() {
  using S = StackFilterStatus;
  SynSpec spec = mainSpec();
  spec.extraStreams = {6};
  const SynDump good = buildDump(spec);
  {
    Bytes b = good.bytes;
    const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
    check(r.ok(), "the base of the later refusal cases is accepted, status " + statusName(r.status));
  }
  // A list whose last entry runs past its stream: the stream holds the count and 2 entries less
  // 2 bytes. Once inside the buffer, once with the list as the last bytes of the buffer.
  {
    Bytes b = good.bytes;
    put32(b, good.entry(3) + 4, 4 + 96 - 2);
    expectRefusal("a thread list stream 2 bytes shorter than its 2 entries", b,
                  S::kThreadListOutside);
    b = good.bytes;
    const std::size_t at = b.size();
    const Bytes list(good.bytes.begin() + static_cast<std::ptrdiff_t>(good.threadListRva),
                     good.bytes.begin() + static_cast<std::ptrdiff_t>(good.threadListRva + 98));
    b.insert(b.end(), list.begin(), list.end());
    put32(b, good.entry(3) + 4, 98);
    put32(b, good.entry(3) + 8, static_cast<std::uint32_t>(at));
    expectRefusal("a thread list 2 bytes short at the end of the buffer", b, S::kThreadListOutside);
  }
  // A stack over T2's context, over the module list, over the memory list.
  {
    SynDump d = good;
    setStack(d, 0, good.contextRva[1], 32);
    expectRefusal("a stack over T2's context", d.bytes, S::kOverlapsStructure);
    d = good;
    setStack(d, 1, good.moduleListRva, 64);
    expectRefusal("a stack over the module list", d.bytes, S::kOverlapsStructure);
    d = good;
    setStack(d, 1, good.memoryListRva, 64);
    expectRefusal("a stack over the memory list", d.bytes, S::kOverlapsStructure);
  }
  // A range to clear over T2's context, over the module list, over the memory list; a range that
  // partly overlaps T2's stack.
  {
    Bytes b = good.bytes;
    setRange(b, good, 3, good.contextRva[1], 16);
    expectRefusal("a range to clear over T2's context", b, S::kOverlapsStructure);
    b = good.bytes;
    setRange(b, good, 3, good.moduleListRva, 16);
    expectRefusal("a range to clear over the module list", b, S::kOverlapsStructure);
    b = good.bytes;
    setRange(b, good, 3, good.memoryListRva + 4, 16);
    expectRefusal("a range to clear over the memory list", b, S::kOverlapsStructure);
    b = good.bytes;
    setRange(b, good, 3, good.stackRva[1] + 8, 16);
    expectRefusal("a range inside T2's stack bytes", b, S::kRangePartlyStack);
  }
  // Every stream and every module record is protected: the exception stream, a module's name
  // (the length, the text and its null), its CodeView record and its misc record. Each as a range
  // to clear and as a stack.
  struct Target {
    const char* what;
    std::size_t rva, size;
  };
  const std::vector<Target> targets = {
      {"the exception stream (6)", good.extraRva[0], 16},
      {"M2's name", good.nameRva[1], good.nameSize[1]},
      {"the length field of M2's name", good.nameRva[1], 4},
      {"the null at the end of M2's name", good.nameRva[1] + good.nameSize[1] - 2, 2},
      {"M1's CodeView record", good.cvRva[0], 24},
      {"M2's misc record", good.miscRva[1], 8},
  };
  for (const Target& x : targets) {
    Bytes b = good.bytes;
    setRange(b, good, 3, x.rva, x.size);
    expectRefusal(std::string("a range to clear over ") + x.what, b, S::kOverlapsStructure);
    SynDump d = good;
    setStack(d, 1, x.rva, x.size);
    expectRefusal(std::string("a stack over ") + x.what, d.bytes, S::kOverlapsStructure);
  }
  // The stack bytes of two threads overlap.
  {
    SynDump d = good;
    setStack(d, 1, good.stackRva[0] + 8, 64);
    expectRefusal("T2's stack bytes inside T1's", d.bytes, S::kStacksOverlap);
    d = good;
    setStack(d, 1, good.stackRva[0], 64);
    expectRefusal("T2's stack at T1's offset with another size", d.bytes, S::kStacksOverlap);
    d = good;
    setStack(d, 1, good.stackRva[0], 256);
    put64(d.bytes, d.threadEntry(1) + 24, kT2Start + 4);
    put64(d.bytes, d.memoryEntry(1), kT2Start + 4);
    expectRefusal("T2's stack the same bytes as T1's, start addresses 4 apart modulo 8", d.bytes,
                  S::kStacksOverlap);
    // The earlier thread's bytes inside the later thread's: the check looks both ways. With no
    // memory list, no range can be refused first as partly a stack.
    {
      SynSpec noList = mainSpec();
      noList.memoryList = false;
      SynDump e = buildDump(noList);
      put32(e.bytes, e.threadEntry(0) + 32, 32);
      put32(e.bytes, e.threadEntry(0) + 36, static_cast<std::uint32_t>(e.stackRva[1] + 8));
      expectRefusal("T1's stack bytes inside T2's, no memory list", e.bytes, S::kStacksOverlap);
    }
    // The same bytes with start addresses equal modulo 8: both threads read the same words.
    d = good;
    setStack(d, 1, good.stackRva[0], 256);
    Bytes b = d.bytes;
    const StackFilterResult r = filterMinidumpStacks(b.data(), b.size());
    Bytes again = b;
    const StackFilterResult r2 = filterMinidumpStacks(again.data(), again.size());
    check(r.ok() && r2.ok() && again == b && r2.stackWordsCleared == 0 &&
              r2.otherBytesCleared == 0,
          "two threads with the same stack bytes and start addresses equal modulo 8 are accepted, "
          "and a second run changes nothing, status " + statusName(r.status) + " then " +
              statusName(r2.status) + ", " + firstDifference(again, b));
  }
}

// The exception stream names the thread that raised the exception (the Windows cases use this).
void exceptionThread() {
  SynSpec spec = mainSpec();
  spec.extraStreams = {6};
  const SynDump d = buildDump(spec);
  const auto indexFor = [&](std::uint32_t id) {
    Bytes b = d.bytes;
    put32(b, d.extraRva[0], id);
    return exceptionThreadIndex(b, readMinidumpLayout(b.data(), b.size()));
  };
  check(indexFor(0x101) == 1 && indexFor(0x100) == 0,
        "the exception stream's ThreadId 0x101 names thread 1 and 0x100 names thread 0");
  check(indexFor(0x999) == -1, "a ThreadId that no thread has names no thread");
  // The short stream starts with a ThreadId that thread 0 has, so only the size check can make
  // the answer -1.
  Bytes shortStream = d.bytes;
  put32(shortStream, d.extraRva[0], 0x100);
  put32(shortStream, d.entry(6) + 4, 3);
  check(exceptionThreadIndex(shortStream, readMinidumpLayout(shortStream.data(),
                                                            shortStream.size())) == -1,
        "an exception stream of 3 bytes names no thread");
  const SynDump none = buildDump(mainSpec());
  check(exceptionThreadIndex(none.bytes, readMinidumpLayout(none.bytes.data(), none.bytes.size())) ==
            -1,
        "a dump without an exception stream names no thread");
}

// The test seam of the handler: only one 32-bit value turns the app's filter off.
void appFilterSeam() {
  check(appFilterOffForTest(kAppFilterOffForTest), "the seam value turns the app's filter off");
  check(!appFilterOffForTest(0), "the value 0 (the app's own) leaves the filter on");
  bool everyOtherOn = true;
  bool noZeroByte = true;
  for (unsigned byte = 0; byte < 4; ++byte) {
    const unsigned shift = 8 * byte;
    noZeroByte = noZeroByte && ((kAppFilterOffForTest >> shift) & 0xFFu) != 0;
    for (std::uint32_t v = 0; v < 256; ++v) {
      const std::uint32_t changed =
          (kAppFilterOffForTest & ~(0xFFu << shift)) | (v << shift);
      if (changed == kAppFilterOffForTest) continue;
      everyOtherOn = everyOtherOn && !appFilterOffForTest(changed);
    }
  }
  check(noZeroByte, "the seam value has no zero byte");
  check(everyOtherOn, "every value that differs from the seam value in one byte leaves the "
                      "filter on (a stray byte cannot turn it off)");
}

void filterTexts() {
  bool distinct = true;
  for (unsigned i = 0; i <= static_cast<unsigned>(cryostudio::crash::kLastStackFilterStatus); ++i) {
    const std::string a = stackFilterStatusText(static_cast<StackFilterStatus>(i));
    distinct = distinct && !a.empty() && a != "unknown reason";
    for (unsigned j = 0; j < i; ++j) {
      distinct = distinct && a != stackFilterStatusText(static_cast<StackFilterStatus>(j));
    }
  }
  check(distinct, "every status of the filter has its own short text");
}

// The cases below, by name, so that a log from any platform says what ran or what did not.
constexpr std::array<const char*, 23> kWindowsCases = {
    "filtered: the child exits non-zero within 60 s",
    "filtered: one crash-*.txt and one crash-*.dmp",
    "filtered: the dump reads valid",
    "filtered: thread, module and exception streams present",
    "filtered: Flags have MiniDumpFilterMemory and no process-memory bit",
    "filtered: no 32-byte piece of S",
    "filtered: no 32-byte piece of H",
    "filtered: the .txt says the minidump was written",
    "filtered: the .txt says the app filtered the minidump",
    "filtered: the crash folder holds the .txt and the .dmp and nothing else",
    "filtered: the stack of the thread the exception stream names holds at least three words "
    "that point into a module",
    "filtered: every other non-zero stack word points into a module or a stack",
    "filtered: the app's filter run again returns ok, changes no byte and clears nothing",
    "library: the child exits non-zero within 60 s",
    "library: one crash-*.txt and one crash-*.dmp",
    "library: the dump reads valid",
    "library: the .txt says the app did not filter the minidump (test seam)",
    "library: no 32-byte piece of H",
    "control: the child exits non-zero within 60 s",
    "control: one crash-*.txt and one crash-*.dmp",
    "control: the dump reads valid",
    "control: the first 256 bytes of S are present",
    "control: the first 256 bytes of H are present",
};

#ifdef _WIN32
// ---- Windows: the child ---------------------------------------------------------------------
constexpr DWORD kChildExceptionCode = 0xE0C1A10Au;  // customer bit set; private to this test
constexpr const char* kChildFlag = "--crash-dump-child";
volatile unsigned char g_sink = 0;

#if defined(_MSC_VER)
#define CRYO_NOINLINE __declspec(noinline)
#else
#define CRYO_NOINLINE __attribute__((noinline))
#endif

// The stack array lives in this frame, and the heap block's address in a volatile local of this
// frame, when the exception is raised, so both are reachable from the stack the handler dumps.
CRYO_NOINLINE void plantPatternsAndRaise() {
  unsigned char stackPattern[kPatternSize];
  fillPattern(stackPattern, g_stackSeed);
  unsigned char* volatile heapBlock = new unsigned char[kPatternSize];
  fillPattern(heapBlock, g_heapSeed);
  RaiseException(kChildExceptionCode, EXCEPTION_NONCONTINUABLE, 0, nullptr);
  // Not reached; keeps both patterns alive against the optimizer.
  for (std::size_t i = 0; i < kPatternSize; ++i) g_sink = g_sink ^ stackPattern[i] ^ heapBlock[i];
  delete[] heapBlock;
}

int runChild(const char* mode) {
  cryostudio::crash::installCrashHandler("crash_dump_test child");
  if (std::strcmp(mode, "control") == 0) {
    // The dump as it was written before 1A.10: the former type, and no filter by the app.
    cryostudio::crash::detail::setMiniDumpTypeForTest(kFormerCrashDumpType);
    cryostudio::crash::detail::setMiniDumpAppFilterSeamForTest(
        cryostudio::crash::kAppFilterOffForTest);
  } else if (std::strcmp(mode, "library") == 0) {
    // The app's type with the app's filter off: what MiniDumpFilterMemory does alone.
    cryostudio::crash::detail::setMiniDumpAppFilterSeamForTest(
        cryostudio::crash::kAppFilterOffForTest);
  } else if (std::strcmp(mode, "filtered") != 0) {
    std::fprintf(stderr, "crash_dump child: unknown mode %s\n", mode);
    return 3;
  }
  plantPatternsAndRaise();
  return 4;  // not reached: the exception is unhandled
}

// ---- Windows: the parent --------------------------------------------------------------------
namespace fs = std::filesystem;

std::string display(const fs::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

std::wstring widen(const char* s) {
  std::wstring out;
  for (; *s != '\0'; ++s) out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*s)));
  return out;
}

// Restores the parent's APPDATA (or its absence) when it goes out of scope.
class AppDataRestore {
 public:
  AppDataRestore() {
    const DWORD n = GetEnvironmentVariableW(L"APPDATA", nullptr, 0);
    if (n > 0) {
      value_.resize(n);
      const DWORD got = GetEnvironmentVariableW(L"APPDATA", value_.data(), n);
      had_ = got > 0 && got < n;
      value_.resize(had_ ? got : 0);
    }
  }
  ~AppDataRestore() { SetEnvironmentVariableW(L"APPDATA", had_ ? value_.c_str() : nullptr); }
  AppDataRestore(const AppDataRestore&) = delete;
  AppDataRestore& operator=(const AppDataRestore&) = delete;

 private:
  bool had_ = false;
  std::wstring value_;
};

// Removes the test's temp folder when it goes out of scope.
class FolderRemove {
 public:
  explicit FolderRemove(fs::path root) : root_(std::move(root)) {}
  ~FolderRemove() {
    std::error_code ec;
    fs::remove_all(root_, ec);
    if (ec) std::fprintf(stderr, "crash_dump: could not remove %s\n", display(root_).c_str());
  }
  FolderRemove(const FolderRemove&) = delete;
  FolderRemove& operator=(const FolderRemove&) = delete;

 private:
  fs::path root_;
};

struct ChildRun {
  bool started = false;
  bool timedOut = false;
  DWORD exitCode = 0;
  DWORD startError = 0;
};

ChildRun runChildProcess(const std::wstring& exe, const char* mode) {
  ChildRun run;
  std::wstring cmd = L"\"" + exe + L"\" " + widen(kChildFlag) + L" " + widen(mode);
  std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back(L'\0');
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                      &si, &pi)) {
    run.startError = GetLastError();
    return run;
  }
  run.started = true;
  if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_TIMEOUT) {
    run.timedOut = true;
    TerminateProcess(pi.hProcess, 1);  // our own child, by its handle
    WaitForSingleObject(pi.hProcess, 10000);
  }
  GetExitCodeProcess(pi.hProcess, &run.exitCode);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return run;
}

Bytes readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The files one child left, and the context every failure message carries.
struct ModeResult {
  std::string mode;
  fs::path crashDir;
  std::vector<fs::path> txt;
  std::vector<fs::path> dmp;
  Bytes dump;
  std::string where() const {
    const std::string path = dmp.size() == 1 ? display(dmp[0]) : display(crashDir);
    return "[" + mode + "] " + path + " (" + std::to_string(dump.size()) + " bytes)";
  }
};

void listCrashFiles(ModeResult& r) {
  std::error_code ec;
  for (fs::directory_iterator it(r.crashDir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = display(it->path().filename());
    if (name.rfind("crash-", 0) != 0) continue;
    if (it->path().extension() == ".txt") r.txt.push_back(it->path());
    if (it->path().extension() == ".dmp") r.dmp.push_back(it->path());
  }
}

// The text report's "minidump:" line, or "" when there is none.
std::string minidumpLine(const ModeResult& r) {
  if (r.txt.size() != 1) return "";
  const Bytes txt = readFile(r.txt[0]);
  const std::string text(txt.begin(), txt.end());
  std::size_t pos = 0;
  while (pos < text.size()) {
    std::size_t eol = text.find('\n', pos);
    if (eol == std::string::npos) eol = text.size();
    std::string line = text.substr(pos, eol - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("minidump: ", 0) == 0) return line;
    pos = eol + 1;
  }
  return "";
}

// Runs one mode and checks what every mode must leave. Returns false when there is no single
// dump to look at.
bool runMode(const std::wstring& exe, const fs::path& root, const char* mode, ModeResult& r) {
  r.mode = mode;
  const fs::path appdata = root / mode;
  std::error_code ec;
  fs::create_directories(appdata, ec);
  r.crashDir = appdata / "CryoStudio" / "crashes";
  SetEnvironmentVariableW(L"APPDATA", appdata.wstring().c_str());
  const ChildRun run = runChildProcess(exe, mode);
  const std::string tag = "[" + r.mode + "] ";
  if (!run.started) {
    check(false, tag + "the child process did not start, CreateProcessW error " +
                     std::to_string(run.startError));
    return false;
  }
  check(!run.timedOut, tag + "the child did not end within 60 s and was ended");
  check(run.exitCode != 0 && run.exitCode != STILL_ACTIVE,
        tag + "the child exits non-zero, its exit code is " + hex(run.exitCode));
  listCrashFiles(r);
  // A child that left nothing most likely could not write where it was told to: the handler
  // reads APPDATA with GetEnvironmentVariableA into MAX_PATH characters, and without a usable
  // value it writes to a folder named crashes in its working folder. The message says so.
  const std::string hint =
      r.txt.empty() && r.dmp.empty()
          ? ". If the temp folder's path has characters outside the ANSI code page, or is close "
            "to MAX_PATH, the handler could not write there (it reads APPDATA with "
            "GetEnvironmentVariableA) and may have left its files in a folder named crashes in "
            "the test's working folder: set TEMP and TMP to a short ASCII folder and run again"
          : "";
  check(r.txt.size() == 1 && r.dmp.size() == 1,
        tag + "exactly one crash-*.txt and one crash-*.dmp in " + display(r.crashDir) +
            ", found " + std::to_string(r.txt.size()) + " and " + std::to_string(r.dmp.size()) +
            hint);
  // The handler's own account of the dump, so a log shows why a dump is missing.
  if (r.txt.size() == 1) {
    std::printf("crash_dump: %s report says: %s\n", mode, minidumpLine(r).c_str());
  }
  if (r.dmp.size() != 1) return false;
  r.dump = readFile(r.dmp[0]);
  const MinidumpSummary s = readMinidumpSummary(r.dump);
  check(s.valid, r.where() + ": expected a valid minidump (MDMP, directory inside the file)");
  std::printf("crash_dump: %s dump %s is %s bytes, flags %s, %s streams\n", mode,
              display(r.dmp[0]).c_str(), std::to_string(r.dump.size()).c_str(),
              hex(s.flags).c_str(), std::to_string(s.streamCount).c_str());
  return s.valid;
}

// The stack memory of the dump's threads, read with the filter's own layout code: the stack of
// the thread that the exception stream names holds at least 3 words that point into a module,
// and no other non-zero word is left in any stack. The 3 words are a sign that a call stack can
// still be rebuilt, not a proof of it: no one has yet checked a filtered dump in a debugger.
void stackWordChecks(const ModeResult& r) {
  const MinidumpLayout l = readMinidumpLayout(r.dump.data(), r.dump.size());
  check(l.ok(), r.where() + ": the filter's layout code reads the dump, status " +
                    statusName(l.status));
  if (!l.ok()) return;
  struct Counts {
    std::size_t intoModule = 0, intoStack = 0, zero = 0, other = 0;
  };
  std::vector<Counts> per(l.threadCount);
  Counts all;
  std::string examples;
  for (std::uint32_t t = 0; t < l.threadCount; ++t) {
    const MinidumpMemory m = cryostudio::crash::minidumpThreadStack(r.dump.data(), l, t);
    const std::uint64_t lead = std::min<std::uint64_t>((8u - (m.start & 7u)) & 7u, m.dataSize);
    const std::uint64_t n = (m.dataSize - lead) / 8;
    for (std::uint64_t w = 0; w < n; ++w) {
      const std::size_t at = static_cast<std::size_t>(m.rva + lead + 8 * w);
      const std::uint64_t v = get64(r.dump, at);
      if (v == 0) {
        ++per[t].zero;
      } else if (cryostudio::crash::minidumpPointsIntoModule(r.dump.data(), l, v)) {
        ++per[t].intoModule;
      } else if (cryostudio::crash::minidumpPointsIntoStack(r.dump.data(), l, v)) {
        ++per[t].intoStack;
      } else {
        if (all.other < 5) {
          examples += " thread " + std::to_string(t) + " address " + hex(m.start + lead + 8 * w) +
                      " value " + hex(v) + ";";
        }
        ++per[t].other;
        ++all.other;
      }
    }
    all.intoModule += per[t].intoModule;
    all.intoStack += per[t].intoStack;
    all.zero += per[t].zero;
  }
  std::printf("crash_dump: filtered dump stacks: %s threads, %s modules (%s ignored), %s words "
              "into a module, %s into a stack, %s zero, %s other\n",
              std::to_string(l.threadCount).c_str(), std::to_string(l.moduleCount).c_str(),
              std::to_string(l.modulesIgnored).c_str(), std::to_string(all.intoModule).c_str(),
              std::to_string(all.intoStack).c_str(), std::to_string(all.zero).c_str(),
              std::to_string(all.other).c_str());
  for (std::uint32_t t = 0; t < l.threadCount; ++t) {
    std::printf("crash_dump: filtered dump thread %s (id %s): %s words into a module, %s into a "
                "stack, %s zero, %s other\n",
                std::to_string(t).c_str(),
                hex(cryostudio::crash::minidumpThreadId(r.dump.data(), l, t)).c_str(),
                std::to_string(per[t].intoModule).c_str(), std::to_string(per[t].intoStack).c_str(),
                std::to_string(per[t].zero).c_str(), std::to_string(per[t].other).c_str());
  }
  const std::int64_t ex = exceptionThreadIndex(r.dump, l);
  check(ex >= 0, r.where() + ": expected the exception stream (6) to name a thread of the thread "
                             "list by its ThreadId");
  if (ex >= 0) {
    const std::size_t i = static_cast<std::size_t>(ex);
    std::printf("crash_dump: filtered dump: the exception stream names thread %s (id %s)\n",
                std::to_string(i).c_str(),
                hex(cryostudio::crash::minidumpThreadId(r.dump.data(), l,
                                                        static_cast<std::uint32_t>(i)))
                    .c_str());
    check(per[i].intoModule >= 3,
          r.where() + ": expected at least 3 words that point into a module in the stack of "
                      "thread " + std::to_string(i) + ", which the exception stream names (a "
                      "sign, not a proof, that a call stack can still be rebuilt), found " +
              std::to_string(per[i].intoModule));
  }
  check(all.other == 0, r.where() + ": expected every non-zero stack word to point into a module "
                                    "or a stack, " + std::to_string(all.other) + " do not:" +
                            examples);

  Bytes again = r.dump;
  const StackFilterResult rr = filterMinidumpStacks(again.data(), again.size());
  check(rr.ok() && again == r.dump && rr.stackWordsCleared == 0 && rr.otherBytesCleared == 0,
        r.where() + ": expected the app's filter run again to return ok, change no byte and clear "
                    "nothing, status " + statusName(rr.status) + ", " +
            firstDifference(again, r.dump) + ", " + std::to_string(rr.stackWordsCleared) +
            " words and " + std::to_string(rr.otherBytesCleared) + " other bytes cleared");
}

void filteredChecks(const ModeResult& r, const Bytes& s, const Bytes& h) {
  const MinidumpSummary sum = readMinidumpSummary(r.dump);
  check(sum.hasThreadList, r.where() + ": expected a ThreadListStream (3)");
  check(sum.hasModuleList, r.where() + ": expected a ModuleListStream (4)");
  check(sum.hasException, r.where() + ": expected an ExceptionStream (6)");
  check((sum.flags & minidump::kFilterMemory) != 0,
        r.where() + ": expected Flags with MiniDumpFilterMemory (0x8), Flags are " + hex(sum.flags));
  check((sum.flags & kDumpProcessMemoryBits) == 0,
        r.where() + ": expected Flags with no bit of " + hex(kDumpProcessMemoryBits) +
            ", Flags are " + hex(sum.flags) + ", the bits " +
            hex(sum.flags & kDumpProcessMemoryBits) + " are set");
  for (std::size_t off = 0; off < kPatternSize; off += kPieceSize) {
    check(!containsBytes(r.dump, piece(s, off, kPieceSize)),
          r.where() + ": LEAK, the dump holds bytes " + std::to_string(off) + " to " +
              std::to_string(off + kPieceSize - 1) + " of the stack pattern S");
    check(!containsBytes(r.dump, piece(h, off, kPieceSize)),
          r.where() + ": LEAK, the dump holds bytes " + std::to_string(off) + " to " +
              std::to_string(off + kPieceSize - 1) + " of the heap pattern H");
  }
  const std::string txtWhere =
      "[" + r.mode + "] " + (r.txt.size() == 1 ? display(r.txt[0]) : display(r.crashDir));
  const std::string line = minidumpLine(r);
  check(line.rfind("minidump: ", 0) == 0 && line.find(".dmp (written") != std::string::npos,
        txtWhere + ": expected the line \"minidump: <path>.dmp (written...\" in the text report, "
                   "found \"" + line + "\"");
  check(line.find("(written; filtered by the app: ") != std::string::npos,
        txtWhere + ": expected the minidump line to say \"filtered by the app\", found \"" + line +
            "\"");

  // The crash folder holds the .txt and the .dmp and nothing else (no temporary file is left).
  std::vector<std::string> names;
  std::error_code ec;
  for (fs::directory_iterator it(r.crashDir, ec), end; !ec && it != end; it.increment(ec)) {
    names.push_back(display(it->path().filename()));
  }
  std::string listed;
  for (const std::string& n : names) listed += (listed.empty() ? "" : ", ") + n;
  check(!ec && names.size() == 2 && r.txt.size() == 1 && r.dmp.size() == 1,
        "[" + r.mode + "] " + display(r.crashDir) +
            ": expected exactly the crash-*.txt and the crash-*.dmp, found " +
            std::to_string(names.size()) + " entries: " + listed);

  stackWordChecks(r);
}

void libraryChecks(const ModeResult& r, const Bytes& s, const Bytes& h) {
  std::size_t sPieces = 0;
  for (std::size_t off = 0; off < kPatternSize; off += kPieceSize) {
    if (containsBytes(r.dump, piece(s, off, kPieceSize))) ++sPieces;
    check(!containsBytes(r.dump, piece(h, off, kPieceSize)),
          r.where() + ": LEAK, the dump holds bytes " + std::to_string(off) + " to " +
              std::to_string(off + kPieceSize - 1) + " of the heap pattern H");
  }
  // The line about S is printed only when the text report says that the app's filter was off.
  // Otherwise it could credit the library with what the app's filter did.
  const std::string line = minidumpLine(r);
  const bool appFilterOff =
      line.rfind("minidump: ", 0) == 0 &&
      line.find(".dmp (written; not filtered by the app: test seam)") != std::string::npos;
  check(appFilterOff,
        "[" + r.mode + "] " + (r.txt.size() == 1 ? display(r.txt[0]) : display(r.crashDir)) +
            ": expected the minidump line to say \"(written; not filtered by the app: test "
            "seam)\", found \"" + line + "\"; nothing is said about S");
  if (!appFilterOff) return;
  // No assertion on S: this line records what the library's MiniDumpFilterMemory does alone on
  // this machine.
  const std::string total = std::to_string(kPatternSize / kPieceSize);
  if (sPieces > 0) {
    std::printf("crash_dump: the library alone left S in the dump (%s of %s 32-byte pieces of S "
                "found, Flags %s)\n",
                std::to_string(sPieces).c_str(), total.c_str(),
                hex(readMinidumpSummary(r.dump).flags).c_str());
  } else {
    std::printf("crash_dump: the library alone removed S (0 of %s 32-byte pieces of S found, "
                "Flags %s)\n",
                total.c_str(), hex(readMinidumpSummary(r.dump).flags).c_str());
  }
}

void controlChecks(const ModeResult& r, const Bytes& s, const Bytes& h) {
  check(containsBytes(r.dump, piece(s, 0, kControlSize)),
        r.where() + ": the control dump does not hold the first 256 bytes of the stack pattern S, "
                    "so the test cannot tell a filtered dump from an unfiltered one (not a leak: "
                    "the test itself is not shown to work)");
  check(containsBytes(r.dump, piece(h, 0, kControlSize)),
        r.where() + ": the control dump does not hold the first 256 bytes of the heap pattern H, "
                    "so the test cannot tell a filtered dump from an unfiltered one (not a leak: "
                    "the test itself is not shown to work)");
}

void windowsChildDumps() {
  const int before = failures;
  std::vector<wchar_t> exeBuf(32768);
  const DWORD n = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
  if (n == 0 || n >= exeBuf.size()) {
    check(false, "GetModuleFileNameW gave no path for this executable");
    return;
  }
  const std::wstring exe(exeBuf.data(), n);
  wchar_t tempBuf[MAX_PATH + 1];
  const DWORD tn = GetTempPathW(MAX_PATH + 1, tempBuf);
  if (tn == 0 || tn > MAX_PATH) {
    check(false, "GetTempPathW gave no temp folder");
    return;
  }
  const fs::path root = fs::path(tempBuf) / ("cryo-crash-dump-" + std::to_string(GetCurrentProcessId()) +
                                             "-" + std::to_string(GetTickCount64()));
  std::error_code ec;
  if (!fs::create_directory(root, ec) || ec) {
    check(false, "could not make a fresh temp folder " + display(root));
    return;
  }
  // Declared after the folder exists and before APPDATA changes: on every way out of this
  // function the environment is restored first, then the folder removed.
  FolderRemove removeRoot(root);
  AppDataRestore restoreAppData;
  // The child inherits the error mode: no Windows error dialog if the handler itself fails.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);

  const Bytes s = pattern(g_stackSeed);
  const Bytes h = pattern(g_heapSeed);
  ModeResult filtered;
  if (runMode(exe, root, "filtered", filtered)) filteredChecks(filtered, s, h);
  ModeResult library;
  if (runMode(exe, root, "library", library)) libraryChecks(library, s, h);
  ModeResult control;
  if (runMode(exe, root, "control", control)) controlChecks(control, s, h);
  if (failures == before) {
    std::printf("crash_dump: %s Windows cases ran and pass\n",
                std::to_string(kWindowsCases.size()).c_str());
  }
}
#endif  // _WIN32

}  // namespace

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
#ifdef _WIN32
  if (argc >= 3 && std::strcmp(argv[1], kChildFlag) == 0) return runChild(argv[2]);
#endif
  dumpTypes();
  syntheticDumps();
  refusals();
  byteSearch();
  patterns();
  filterKeepsAndClears();
  filterAlignment();
  filterEmptyCases();
  filterRefusals();
  filterStackCopyRanges();
  filterSmallPieces();
  filterIgnoredModules();
  filterLimits();
  filterRefusalsAfterReview();
  exceptionThread();
  appFilterSeam();
  filterTexts();
#ifdef _WIN32
  windowsChildDumps();
#else
  std::printf("crash_dump: %s Windows cases SKIPPED, not passed: they need Windows (a child "
              "process crashes and its minidump is searched)\n",
              std::to_string(kWindowsCases.size()).c_str());
#endif
  if (failures == 0) {
    std::printf("crash_dump: dump types, minidump reading, refusals, byte search, patterns and "
                "the app's stack filter pass\n");
  }
  return failures == 0 ? 0 : 1;
}
