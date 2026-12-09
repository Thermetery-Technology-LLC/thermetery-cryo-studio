// ============================================================================================
// crash_dump_test.cpp — E17 1A.10 ([F] ruling 66): the Windows crash dump holds no design data.
//
// Everywhere: the dump type crash_handler.hpp names (FilterMemory set, no bit that puts process
// memory into a dump), the former type failing that same check, the bounds-checked reading of a
// minidump's bytes (minidump_reader.hpp) on synthetic dumps, and the byte search.
//
// Windows only: this executable is its own child. Started with "--crash-dump-child <mode>" it
// installs the crash handler, plants a stack pattern S and a heap pattern H, and raises an
// exception nothing handles. The parent runs it twice, with APPDATA pointing into a fresh temp
// folder: "filtered" (the dump as the app writes it) must hold no 32-byte piece of S or H, and
// "control" (the type written before 1A.10, set through a test seam) must hold both, so the test
// shows it can tell the two apart. On other platforms these cases are reported as skipped.
// ============================================================================================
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

#ifdef _WIN32
namespace cryostudio::crash::detail {
// Test seam (E17 1A.10), defined in crash_handler.cpp and declared in no header: the dump type
// of this process. Only the child process below calls it, for the control dump.
void setMiniDumpTypeForTest(unsigned long long type);
}  // namespace cryostudio::crash::detail
#endif

namespace {

using cryostudio::crash::containsBytes;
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

// The cases below, by name, so that a log from any platform says what ran or what did not.
constexpr std::array<const char*, 13> kWindowsCases = {
    "filtered: the child exits non-zero within 60 s",
    "filtered: one crash-*.txt and one crash-*.dmp",
    "filtered: the dump reads valid",
    "filtered: thread, module and exception streams present",
    "filtered: Flags have MiniDumpFilterMemory and no process-memory bit",
    "filtered: no 32-byte piece of S",
    "filtered: no 32-byte piece of H",
    "filtered: the .txt says the minidump was written",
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
    cryostudio::crash::detail::setMiniDumpTypeForTest(kFormerCrashDumpType);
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
  if (r.dmp.size() != 1) return false;
  r.dump = readFile(r.dmp[0]);
  const MinidumpSummary s = readMinidumpSummary(r.dump);
  check(s.valid, r.where() + ": expected a valid minidump (MDMP, directory inside the file)");
  std::printf("crash_dump: %s dump %s is %s bytes, flags %s, %s streams\n", mode,
              display(r.dmp[0]).c_str(), std::to_string(r.dump.size()).c_str(),
              hex(s.flags).c_str(), std::to_string(s.streamCount).c_str());
  return s.valid;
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
  bool written = false;
  if (r.txt.size() == 1) {
    const Bytes txt = readFile(r.txt[0]);
    const std::string text(txt.begin(), txt.end());
    std::size_t pos = 0;
    while (pos < text.size()) {
      std::size_t eol = text.find('\n', pos);
      if (eol == std::string::npos) eol = text.size();
      std::string line = text.substr(pos, eol - pos);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.rfind("minidump: ", 0) == 0 && line.size() >= 9 &&
          line.compare(line.size() - 9, 9, "(written)") == 0) {
        written = true;
      }
      pos = eol + 1;
    }
  }
  check(written, "[" + r.mode + "] " + (r.txt.size() == 1 ? display(r.txt[0]) : display(r.crashDir)) +
                     ": expected the line \"minidump: <path> (written)\" in the text report");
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
#ifdef _WIN32
  windowsChildDumps();
#else
  std::printf("crash_dump: %s Windows cases SKIPPED, not passed: they need Windows (a child "
              "process crashes and its minidump is searched)\n",
              std::to_string(kWindowsCases.size()).c_str());
#endif
  if (failures == 0) {
    std::printf("crash_dump: dump types, minidump reading, refusals, byte search and patterns "
                "pass\n");
  }
  return failures == 0 ? 0 : 1;
}
