// ============================================================================================
// crash_handler.cpp — see crash_handler.hpp.
//
// Report-writing rules (this code runs on a broken process, so it is deliberately primitive):
//  * One-shot: an interlocked guard lets the FIRST failure write; re-entry terminates.
//  * The .txt is written progressively (header/reason/breadcrumb first, FlushFileBuffers, then
//    the stack walk, then the minidump) so a fault inside the later stages cannot lose the
//    earlier lines.
//  * The minidump is written into a temporary file that Windows deletes when its handle closes
//    (also when the process dies here), read back into memory, filtered by the app
//    (minidump_stack_filter.hpp, E17 1A.11), written to <stem>.dmp.part and only then renamed to
//    the .dmp. A .dmp that exists is complete. No .dmp is created when any step fails.
//  * dbghelp.dll is loaded AT CRASH TIME (no link/import dependency; it is a system DLL).
//  * The stack walk is the standard x64 unwinder (RtlLookupFunctionEntry + RtlVirtualUnwind)
//    over the exception CONTEXT — frames print as "module.exe+0xOFFSET", which addr2line can
//    decode against the shipped exe.
// ============================================================================================
#include "crash_handler.hpp"

#ifdef _WIN32

#include <windows.h>
// dbghelp.h must follow windows.h.
#include <dbghelp.h>

#include <atomic>
#include <cstddef>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <exception>
#include <typeinfo>

#include "minidump_stack_filter.hpp"

namespace cryostudio::crash {
namespace {

char g_buildTag[128] = "unknown";
char g_crashDir[MAX_PATH] = "";

// Double-buffered breadcrumb (see header: torn reads acceptable).
std::atomic<unsigned> g_bcSeq{0};
char g_bc[2][320] = {{0}, {0}};

// One-shot guard: 0 = no crash yet, else the thread id that owns the report. A SECOND thread
// crashing concurrently parks forever (the winner's TerminateProcess ends it) instead of
// killing the winner mid-report; the OWNER re-entering (a fault inside the handler itself)
// terminates immediately (review 2026-08-10).
std::atomic<unsigned long> g_crashTid{0};

// Scratch for the terminate handler's exception description (single-shot by the guard above).
char g_terminateWhat[512] = "";

// The numbers of crash_handler.hpp held to <dbghelp.h>, so the cross-compile check catches a
// typo in either.
static_assert(minidump::kNormal == static_cast<unsigned long long>(MiniDumpNormal));
static_assert(minidump::kWithDataSegs == static_cast<unsigned long long>(MiniDumpWithDataSegs));
static_assert(minidump::kWithFullMemory ==
              static_cast<unsigned long long>(MiniDumpWithFullMemory));
static_assert(minidump::kFilterMemory == static_cast<unsigned long long>(MiniDumpFilterMemory));
static_assert(minidump::kWithUnloadedModules ==
              static_cast<unsigned long long>(MiniDumpWithUnloadedModules));
static_assert(minidump::kWithIndirectlyReferencedMemory ==
              static_cast<unsigned long long>(MiniDumpWithIndirectlyReferencedMemory));
static_assert(minidump::kWithProcessThreadData ==
              static_cast<unsigned long long>(MiniDumpWithProcessThreadData));
static_assert(minidump::kWithPrivateReadWriteMemory ==
              static_cast<unsigned long long>(MiniDumpWithPrivateReadWriteMemory));
static_assert(minidump::kWithThreadInfo ==
              static_cast<unsigned long long>(MiniDumpWithThreadInfo));
static_assert(minidump::kWithFullAuxiliaryState ==
              static_cast<unsigned long long>(MiniDumpWithFullAuxiliaryState));
static_assert(minidump::kWithPrivateWriteCopyMemory ==
              static_cast<unsigned long long>(MiniDumpWithPrivateWriteCopyMemory));
static_assert(kCrashDumpType ==
              static_cast<unsigned long long>(MiniDumpNormal | MiniDumpWithThreadInfo |
                                              MiniDumpWithUnloadedModules |
                                              MiniDumpFilterMemory));
static_assert(kFormerCrashDumpType ==
              static_cast<unsigned long long>(MiniDumpNormal | MiniDumpWithThreadInfo |
                                              MiniDumpWithUnloadedModules |
                                              MiniDumpWithIndirectlyReferencedMemory));

// The layout minidump_stack_filter.hpp reads, held to <dbghelp.h> (packed to 4 bytes).
static_assert(minidump_layout::kThreadListStream == ThreadListStream);
static_assert(minidump_layout::kModuleListStream == ModuleListStream);
static_assert(minidump_layout::kMemoryListStream == MemoryListStream);
static_assert(minidump_layout::kThreadExListStream == ThreadExListStream);
static_assert(minidump_layout::kMemory64ListStream == Memory64ListStream);
static_assert(sizeof(MINIDUMP_HEADER) == minidump_layout::kHeaderSize);
static_assert(offsetof(MINIDUMP_HEADER, NumberOfStreams) == minidump_layout::kStreamCountOffset);
static_assert(offsetof(MINIDUMP_HEADER, StreamDirectoryRva) ==
              minidump_layout::kDirectoryRvaOffset);
static_assert(sizeof(MINIDUMP_DIRECTORY) == minidump_layout::kDirectoryEntrySize);
static_assert(offsetof(MINIDUMP_THREAD_LIST, Threads) == minidump_layout::kListArrayOffset);
static_assert(offsetof(MINIDUMP_MODULE_LIST, Modules) == minidump_layout::kListArrayOffset);
static_assert(offsetof(MINIDUMP_MEMORY_LIST, MemoryRanges) == minidump_layout::kListArrayOffset);
static_assert(sizeof(MINIDUMP_THREAD) == minidump_layout::kThreadEntrySize);
static_assert(offsetof(MINIDUMP_THREAD, Stack) == minidump_layout::kThreadStackOffset);
static_assert(offsetof(MINIDUMP_THREAD, ThreadContext) == minidump_layout::kThreadContextOffset);
static_assert(sizeof(MINIDUMP_MODULE) == minidump_layout::kModuleEntrySize);
static_assert(offsetof(MINIDUMP_MODULE, SizeOfImage) == minidump_layout::kModuleSizeOffset);
static_assert(sizeof(MINIDUMP_MEMORY_DESCRIPTOR) == minidump_layout::kMemoryDescriptorSize);
static_assert(offsetof(MINIDUMP_MEMORY_DESCRIPTOR, Memory) == 8);
static_assert(offsetof(MINIDUMP_LOCATION_DESCRIPTOR, Rva) == 4);
static_assert(sizeof(MINIDUMP_LOCATION_DESCRIPTOR) == 8);
static_assert(minidump_layout::kExceptionStream == ExceptionStream);
static_assert(offsetof(MINIDUMP_THREAD, ThreadId) == minidump_layout::kThreadIdOffset);
static_assert(offsetof(MINIDUMP_MODULE, ModuleNameRva) == minidump_layout::kModuleNameRvaOffset);
static_assert(offsetof(MINIDUMP_MODULE, CvRecord) == minidump_layout::kModuleCvRecordOffset);
static_assert(offsetof(MINIDUMP_MODULE, MiscRecord) == minidump_layout::kModuleMiscRecordOffset);
static_assert(offsetof(MINIDUMP_STRING, Length) == 0);
static_assert(offsetof(MINIDUMP_STRING, Buffer) == 4);
static_assert(offsetof(MINIDUMP_EXCEPTION_STREAM, ThreadId) ==
              minidump_layout::kExceptionThreadIdOffset);

// The dump type of this process. Always kCrashDumpType in the app; only the child process of
// cryostudio::crash_dump changes it, through detail::setMiniDumpTypeForTest.
unsigned long long g_miniDumpType = kCrashDumpType;

// The seam value of the app's own filter (E17 1A.11). It is 0 in the app. The filter is off only
// when it equals kAppFilterOffForTest (crash_handler.hpp), which only the child process of
// cryostudio::crash_dump writes, through detail::setMiniDumpAppFilterSeamForTest. Any other
// value, also one changed by a stray write, leaves the filter on.
std::uint32_t g_appFilterSeam = 0;

// The largest temporary dump the handler reads back. A dump of kCrashDumpType is tens of
// kilobytes to a few megabytes; a larger one is not kept.
constexpr unsigned long long kMaxDumpBytes = 64ull * 1024ull * 1024ull;

// The buffer the dump is read back into when it fits. It is static, so reading the dump back
// needs no new memory: a crash caused by running out of memory should still leave a dump. A
// larger dump is read into memory from VirtualAlloc, which can fail in that case.
constexpr std::size_t kStaticDumpBytes = 4u * 1024u * 1024u;
unsigned char g_dumpBuffer[kStaticDumpBytes];

void boundedCopy(char* dst, size_t cap, const char* src) {
  size_t i = 0;
  for (; src != nullptr && src[i] != '\0' && i + 1 < cap; ++i) dst[i] = src[i];
  dst[i] = '\0';
}

// Resolve %APPDATA%\CryoStudio\crashes, creating both directories (mirrors the imgui.ini dir).
void resolveCrashDir() {
  char appdata[MAX_PATH] = "";
  const DWORD n = GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) {
    boundedCopy(g_crashDir, sizeof(g_crashDir), "crashes");  // cwd fallback
    CreateDirectoryA(g_crashDir, nullptr);
    return;
  }
  char base[MAX_PATH];
  std::snprintf(base, sizeof(base), "%s\\CryoStudio", appdata);
  CreateDirectoryA(base, nullptr);
  std::snprintf(g_crashDir, sizeof(g_crashDir), "%s\\crashes", base);
  CreateDirectoryA(g_crashDir, nullptr);
}

void writeLine(HANDLE f, const char* text) {
  DWORD written = 0;
  WriteFile(f, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
  WriteFile(f, "\r\n", 2, &written, nullptr);
}

// "module.exe+0xOFFSET" for an address (basename only; offset is module-relative).
void formatFrame(char* out, size_t cap, const void* addr) {
  HMODULE mod = nullptr;
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         static_cast<const char*>(addr), &mod) &&
      mod != nullptr) {
    char path[MAX_PATH] = "";
    GetModuleFileNameA(mod, path, MAX_PATH);
    const char* baseName = path;
    for (const char* p = path; *p != '\0'; ++p) {
      if (*p == '\\' || *p == '/') baseName = p + 1;
    }
    const unsigned long long off = reinterpret_cast<unsigned long long>(addr) -
                                   reinterpret_cast<unsigned long long>(mod);
    std::snprintf(out, cap, "%s+0x%llx", baseName, off);
  } else {
    std::snprintf(out, cap, "0x%llx", reinterpret_cast<unsigned long long>(addr));
  }
}

#if defined(_M_X64) || defined(__x86_64__)
// Standard x64 context unwinder. Returns the number of frames captured.
int captureStackFromContext(const CONTEXT& src, void** frames, int maxFrames) {
  CONTEXT ctx = src;
  int n = 0;
  while (n < maxFrames && ctx.Rip != 0) {
    frames[n++] = reinterpret_cast<void*>(ctx.Rip);
    DWORD64 imageBase = 0;
    PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
    if (rf == nullptr) {
      // Leaf function: the return address sits at Rsp.
      if (ctx.Rsp == 0) break;
      ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
      ctx.Rsp += 8;
    } else {
      PVOID handlerData = nullptr;
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, rf, &ctx, &handlerData,
                       &establisher, nullptr);
    }
  }
  return n;
}
#endif

using MiniDumpWriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                                          PMINIDUMP_EXCEPTION_INFORMATION,
                                          PMINIDUMP_USER_STREAM_INFORMATION,
                                          PMINIDUMP_CALLBACK_INFORMATION);

// Writes the minidump of this process (E17 1A.10 and 1A.11) and puts into `out` what happened,
// for the text report's "minidump:" line. Steps:
//  1. MiniDumpWriteDump writes into <stem>.dmp.tmp, a file created with share mode 0 and
//     FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE (and DELETE access). Windows deletes
//     it when its handle closes. The handle closes in step 3, or when the process ends, also when
//     the process dies inside this function. The file of unfiltered bytes stays as a file in two
//     cases: while the process hangs inside this function with the handle open (until the
//     process ends), and when the system stops (a power cut or a system crash) while the handle
//     is open. installCrashHandler removes a crash-*.dmp.tmp left by such a stop at the next
//     start of the app, unless another running instance holds it open. As with any deleted
//     file, the disk space the file used is not overwritten when it is removed. Windows may
//     have written some of its pages to the disk (FILE_ATTRIBUTE_TEMPORARY only asks it not
//     to), and those bytes can stay in free space until something else overwrites them.
//  2. The file is read back into memory: into a static buffer when it fits, else into memory from
//     VirtualAlloc (not the C++ heap, which may be what is broken). Where MiniDumpWriteDump
//     leaves the file position, and whether the file size equals the dump size, are not
//     documented: the read starts at offset 0, and the filter checks every offset against the
//     number of bytes actually read.
//  3. The temporary handle is closed, which removes the file.
//  4. The app's filter runs on those bytes. Only when it says ok are they written to
//     <stem>.dmp.part, flushed, closed, and renamed to <stem>.dmp. On any failure the .part file
//     is deleted and no .dmp is created: no dump is better than a dump with design data in it,
//     and a .dmp that exists is always complete.
void writeFilteredMinidump(MiniDumpWriteDumpFn writeDump, EXCEPTION_POINTERS* ex, DWORD pid,
                           const char* stem, char* out, size_t cap) {
  char dmpPath[MAX_PATH];
  std::snprintf(dmpPath, sizeof(dmpPath), "%s.dmp", stem);
  char tmpPath[MAX_PATH];
  std::snprintf(tmpPath, sizeof(tmpPath), "%s.dmp.tmp", stem);
  char partPath[MAX_PATH];
  std::snprintf(partPath, sizeof(partPath), "%s.dmp.part", stem);
  // Read once: every later decision of this function uses this value.
  const bool appFilterOn = !appFilterOffForTest(g_appFilterSeam);

  HANDLE tf = CreateFileA(tmpPath, GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
                          nullptr);
  if (tf == INVALID_HANDLE_VALUE) {
    std::snprintf(out, cap,
                  "not kept (the temporary file %s could not be created, GetLastError %lu; no "
                  "dump was written)",
                  tmpPath, static_cast<unsigned long>(GetLastError()));
    return;
  }

  MINIDUMP_EXCEPTION_INFORMATION mei;
  mei.ThreadId = GetCurrentThreadId();
  mei.ExceptionPointers = ex;
  mei.ClientPointers = FALSE;
  // The dump type (E17 1A.10, [F] ruling 66: the dump holds no design data, whatever the
  // crash recovery option says; this process is broken and reads no setting):
  //  * MiniDumpNormal: the stack memory and registers of every thread, the modules and the
  //    exception. The stack memory is what a debugger reads to rebuild a call stack. After the
  //    app's filter below, the call stack is meant to stay; no one has yet checked this in a
  //    debugger.
  //  * MiniDumpWithThreadInfo: thread state (times, start address, affinity), no memory.
  //  * MiniDumpWithUnloadedModules: recently unloaded modules, a list of names.
  //  * MiniDumpFilterMemory: asks the library to filter stack memory down to the pointer values
  //    a stack trace needs. In the first run of the crash dump test on a Windows machine, on
  //    2026-12-10, the library's flag alone left a 512-byte test pattern whole in the stack
  //    memory of one thread. The report of that run gives no Windows version and does not say
  //    which thread raised the exception. So the app now filters the memory of the dump itself,
  //    below (minidump_stack_filter.hpp, E17 1A.11). The flag stays set.
  //  * Not MiniDumpWithIndirectlyReferencedMemory (written before 1A.10): it adds the
  //    heap pages that stack values point to, where the geometry and arrays of an open
  //    design live. Nor any other bit of kDumpProcessMemoryBits (data segments, full,
  //    private read-write or write-copy memory, process/thread data, auxiliary state).
  const auto type = static_cast<MINIDUMP_TYPE>(g_miniDumpType);
  if (!writeDump(GetCurrentProcess(), pid, tf, type, ex != nullptr ? &mei : nullptr, nullptr,
                 nullptr)) {
    const DWORD err = GetLastError();
    CloseHandle(tf);
    std::snprintf(out, cap, "not kept (MiniDumpWriteDump failed, GetLastError 0x%08lx)",
                  static_cast<unsigned long>(err));
    return;
  }

  LARGE_INTEGER fileSize{};
  if (!GetFileSizeEx(tf, &fileSize)) {
    const DWORD err = GetLastError();
    CloseHandle(tf);
    std::snprintf(out, cap, "not kept (GetFileSizeEx failed on the temporary file, GetLastError %lu)",
                  static_cast<unsigned long>(err));
    return;
  }
  if (fileSize.QuadPart <= 0 ||
      static_cast<unsigned long long>(fileSize.QuadPart) > kMaxDumpBytes) {
    CloseHandle(tf);
    std::snprintf(out, cap, "not kept (the temporary dump is %lld bytes; the limit is %llu)",
                  static_cast<long long>(fileSize.QuadPart), kMaxDumpBytes);
    return;
  }
  const SIZE_T bufSize = static_cast<SIZE_T>(fileSize.QuadPart);
  const bool fromVirtualAlloc = bufSize > kStaticDumpBytes;
  unsigned char* buf = g_dumpBuffer;
  if (fromVirtualAlloc) {
    buf = static_cast<unsigned char*>(
        VirtualAlloc(nullptr, bufSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (buf == nullptr) {
      const DWORD err = GetLastError();
      CloseHandle(tf);
      std::snprintf(out, cap, "not kept (VirtualAlloc of %llu bytes failed, GetLastError %lu)",
                    static_cast<unsigned long long>(bufSize), static_cast<unsigned long>(err));
      return;
    }
  }
  LARGE_INTEGER zero{};
  if (!SetFilePointerEx(tf, zero, nullptr, FILE_BEGIN)) {
    const DWORD err = GetLastError();
    CloseHandle(tf);
    if (fromVirtualAlloc) VirtualFree(buf, 0, MEM_RELEASE);
    std::snprintf(out, cap, "not kept (SetFilePointerEx failed, GetLastError %lu)",
                  static_cast<unsigned long>(err));
    return;
  }
  SIZE_T got = 0;
  while (got < bufSize) {
    const SIZE_T left = bufSize - got;
    const DWORD want = left > (1u << 20) ? static_cast<DWORD>(1u << 20) : static_cast<DWORD>(left);
    DWORD n = 0;
    if (!ReadFile(tf, buf + got, want, &n, nullptr)) {
      const DWORD err = GetLastError();
      CloseHandle(tf);
      if (fromVirtualAlloc) VirtualFree(buf, 0, MEM_RELEASE);
      std::snprintf(out, cap, "not kept (ReadFile of the temporary file failed, GetLastError %lu)",
                    static_cast<unsigned long>(err));
      return;
    }
    if (n == 0) break;  // end of file
    got += n;
  }
  // The bytes are in memory now: closing the handle deletes the temporary file.
  CloseHandle(tf);

  StackFilterResult filtered;
  if (appFilterOn) {
    filtered = filterMinidumpStacks(buf, got);
    if (!filtered.ok()) {
      if (fromVirtualAlloc) VirtualFree(buf, 0, MEM_RELEASE);
      std::snprintf(out, cap,
                    "not kept (the app's filter refused the dump: %s; %llu bytes read; no dump "
                    "was written)",
                    stackFilterStatusText(filtered.status), static_cast<unsigned long long>(got));
      return;
    }
  }

  HANDLE df = CreateFileA(partPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL, nullptr);
  if (df == INVALID_HANDLE_VALUE) {
    const DWORD err = GetLastError();
    if (fromVirtualAlloc) VirtualFree(buf, 0, MEM_RELEASE);
    std::snprintf(out, cap, "not kept (%s could not be created, GetLastError %lu; no dump was "
                            "written)",
                  partPath, static_cast<unsigned long>(err));
    return;
  }
  // The step that failed, if one did, and its GetLastError.
  const char* failedStep = nullptr;
  DWORD stepErr = 0;
  SIZE_T put = 0;
  while (put < got) {
    const SIZE_T left = got - put;
    const DWORD want = left > (1u << 20) ? static_cast<DWORD>(1u << 20) : static_cast<DWORD>(left);
    DWORD n = 0;
    if (!WriteFile(df, buf + put, want, &n, nullptr) || n == 0) {
      stepErr = GetLastError();
      if (stepErr == 0) stepErr = ERROR_WRITE_FAULT;
      failedStep = "the write";
      break;
    }
    put += n;
  }
  if (failedStep == nullptr && !FlushFileBuffers(df)) {
    stepErr = GetLastError();
    failedStep = "the flush";
  }
  if (!CloseHandle(df) && failedStep == nullptr) {
    stepErr = GetLastError();
    failedStep = "the close";
  }
  if (fromVirtualAlloc) VirtualFree(buf, 0, MEM_RELEASE);
  if (failedStep == nullptr && !MoveFileExA(partPath, dmpPath, MOVEFILE_REPLACE_EXISTING)) {
    stepErr = GetLastError();
    failedStep = "the rename to .dmp";
  }
  if (failedStep != nullptr) {
    if (DeleteFileA(partPath)) {
      std::snprintf(out, cap,
                    "not kept (%s of %s failed, GetLastError %lu; %llu of %llu bytes were "
                    "written; the .part file was deleted; no .dmp was written)",
                    failedStep, partPath, static_cast<unsigned long>(stepErr),
                    static_cast<unsigned long long>(put), static_cast<unsigned long long>(got));
    } else {
      const DWORD delErr = GetLastError();
      std::snprintf(out, cap,
                    "not kept (%s of %s failed, GetLastError %lu; %llu of %llu bytes were "
                    "written; the .part file could not be deleted, GetLastError %lu; no .dmp "
                    "was written)",
                    failedStep, partPath, static_cast<unsigned long>(stepErr),
                    static_cast<unsigned long long>(put), static_cast<unsigned long long>(got),
                    static_cast<unsigned long>(delErr));
    }
    return;
  }
  if (appFilterOn) {
    char ignored[96] = "";
    if (filtered.modulesIgnored != 0) {
      std::snprintf(ignored, sizeof(ignored),
                    ", %u modules ignored (base below 0x10000 or size above 1 GiB)",
                    static_cast<unsigned>(filtered.modulesIgnored));
    }
    std::snprintf(out, cap,
                  "%s (written; filtered by the app: %llu stack words kept, %llu non-zero stack "
                  "words cleared, %llu other non-zero bytes cleared; %u threads, %u modules%s)",
                  dmpPath, static_cast<unsigned long long>(filtered.stackWordsKept),
                  static_cast<unsigned long long>(filtered.stackWordsCleared),
                  static_cast<unsigned long long>(filtered.otherBytesCleared),
                  static_cast<unsigned>(filtered.threads), static_cast<unsigned>(filtered.modules),
                  ignored);
  } else {
    std::snprintf(out, cap, "%s (written; not filtered by the app: test seam)", dmpPath);
  }
}

// The shared report writer. `ex` may be null (terminate/abort paths — a context is captured
// here instead so the stack still points at the caller).
void writeCrashReport(EXCEPTION_POINTERS* ex, const char* reason, const char* detail) {
  {
    const DWORD tid = GetCurrentThreadId();
    unsigned long expected = 0;
    if (!g_crashTid.compare_exchange_strong(expected, tid)) {
      if (expected == tid) TerminateProcess(GetCurrentProcess(), 0xDEAD0002);  // handler fault
      for (;;) Sleep(1000);  // another thread owns the report — park until it terminates us
    }
  }

  SYSTEMTIME st;
  GetLocalTime(&st);
  const DWORD pid = GetCurrentProcessId();
  char stem[MAX_PATH];
  std::snprintf(stem, sizeof(stem), "%s\\crash-%04u%02u%02u-%02u%02u%02u-%lu", g_crashDir,
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                static_cast<unsigned long>(pid));

  char txtPath[MAX_PATH];
  std::snprintf(txtPath, sizeof(txtPath), "%s.txt", stem);
  HANDLE f = CreateFileA(txtPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);

  char line[MAX_PATH + 600];
  if (f != INVALID_HANDLE_VALUE) {
    writeLine(f, "Cryo Studio crash report");
    std::snprintf(line, sizeof(line), "build: %s", g_buildTag);
    writeLine(f, line);
    std::snprintf(line, sizeof(line), "time: %04u-%02u-%02u %02u:%02u:%02u  pid: %lu", st.wYear,
                  st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                  static_cast<unsigned long>(pid));
    writeLine(f, line);
    std::snprintf(line, sizeof(line), "reason: %s", reason);
    writeLine(f, line);
    if (detail != nullptr && detail[0] != '\0') {
      std::snprintf(line, sizeof(line), "detail: %s", detail);
      writeLine(f, line);
    }
    if (ex != nullptr && ex->ExceptionRecord != nullptr) {
      char frame[MAX_PATH + 32];
      formatFrame(frame, sizeof(frame), ex->ExceptionRecord->ExceptionAddress);
      std::snprintf(line, sizeof(line), "exception: code=0x%08lx at %s",
                    static_cast<unsigned long>(ex->ExceptionRecord->ExceptionCode), frame);
      writeLine(f, line);
      if (ex->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
          ex->ExceptionRecord->NumberParameters >= 2) {
        std::snprintf(line, sizeof(line), "access violation: %s of address 0x%llx",
                      ex->ExceptionRecord->ExceptionInformation[0] == 0   ? "read"
                      : ex->ExceptionRecord->ExceptionInformation[0] == 1 ? "write"
                                                                          : "execute",
                      static_cast<unsigned long long>(
                          ex->ExceptionRecord->ExceptionInformation[1]));
        writeLine(f, line);
      }
    }
    const unsigned seq = g_bcSeq.load(std::memory_order_acquire);
    std::snprintf(line, sizeof(line), "last activity: %s", g_bc[seq & 1u]);
    writeLine(f, line);
    FlushFileBuffers(f);
  }

  // Heap-free section first: the context stack walk uses only RtlLookupFunctionEntry/
  // RtlVirtualUnwind + stack formatting into fixed buffers.
  if (f != INVALID_HANDLE_VALUE) {
#if defined(_M_X64) || defined(__x86_64__)
    void* frames[64];
    int n = 0;
    if (ex != nullptr && ex->ContextRecord != nullptr) {
      n = captureStackFromContext(*ex->ContextRecord, frames, 64);
    } else {
      CONTEXT here;
      RtlCaptureContext(&here);
      n = captureStackFromContext(here, frames, 64);
    }
    writeLine(f, "stack (module+offset; decode: addr2line -f -e cryostudio.exe 0xOFFSET):");
    for (int i = 0; i < n; ++i) {
      char frame[MAX_PATH + 32];
      formatFrame(frame, sizeof(frame), frames[i]);
      std::snprintf(line, sizeof(line), "  #%02d %s", i, frame);
      writeLine(f, line);
    }
#endif
    FlushFileBuffers(f);
  }

  // Minidump AFTER the heap-free stack walk (review 2026-08-10): LoadLibrary + dbghelp both
  // allocate and take loader/heap locks — exactly what can hang on a corrupted heap — so the
  // section that needs neither is written to disk first.
  char result[MAX_PATH + 512];
  if (HMODULE dbghelp = LoadLibraryA("dbghelp.dll")) {
    if (auto writeDump = reinterpret_cast<MiniDumpWriteDumpFn>(
            reinterpret_cast<void*>(GetProcAddress(dbghelp, "MiniDumpWriteDump")))) {
      writeFilteredMinidump(writeDump, ex, pid, stem, result, sizeof(result));
    } else {
      std::snprintf(result, sizeof(result),
                    "not kept (MiniDumpWriteDump not found in dbghelp.dll, GetLastError %lu)",
                    static_cast<unsigned long>(GetLastError()));
    }
  } else {
    std::snprintf(result, sizeof(result), "not kept (dbghelp.dll not loaded, GetLastError %lu)",
                  static_cast<unsigned long>(GetLastError()));
  }
  if (f != INVALID_HANDLE_VALUE) {
    std::snprintf(line, sizeof(line), "minidump: %s", result);
    writeLine(f, line);
    FlushFileBuffers(f);
  }

  if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}

LONG WINAPI unhandledFilter(EXCEPTION_POINTERS* ex) {
  writeCrashReport(ex, "unhandled SEH exception (hard fault)", "");
  return EXCEPTION_EXECUTE_HANDLER;  // die after reporting (no WER dialog hang)
}

void onTerminate() {
  // Describe the in-flight exception, when there is one.
  g_terminateWhat[0] = '\0';
  if (std::exception_ptr p = std::current_exception()) {
    try {
      std::rethrow_exception(p);
    } catch (const std::exception& e) {
      std::snprintf(g_terminateWhat, sizeof(g_terminateWhat), "%s: %s", typeid(e).name(),
                    e.what());
    } catch (...) {
      boundedCopy(g_terminateWhat, sizeof(g_terminateWhat), "(non-std::exception type)");
    }
  } else {
    boundedCopy(g_terminateWhat, sizeof(g_terminateWhat), "(terminate with no active exception)");
  }
  writeCrashReport(nullptr, "std::terminate (uncaught C++ exception)", g_terminateWhat);
  TerminateProcess(GetCurrentProcess(), 0xDEAD0001);
}

void onAbort(int) {
  writeCrashReport(nullptr, "abort() / SIGABRT", g_terminateWhat);
  TerminateProcess(GetCurrentProcess(), 0xDEAD0003);
}

// True when `name` ends with `suffix`.
bool endsWith(const char* name, const char* suffix) {
  const size_t n = std::strlen(name);
  const size_t s = std::strlen(suffix);
  return n >= s && std::strcmp(name + (n - s), suffix) == 0;
}

// Removes the crash-*.dmp.tmp and crash-*.dmp.part files that an earlier run left in the crash
// folder (E17 1A.11). A .dmp.tmp file holds unfiltered bytes. It is removed when its handle
// closes, so it stays only when the system stopped (a power cut or a system crash) while a crash
// handler had it open. A .dmp.part file holds filtered bytes, and it is not removed on close. It
// stays when the system stops during the .part steps, when the process dies or hangs during them
// (a fault inside the handler, or a user who ends the process), and when the handler's own
// delete of it fails. A file that another running instance holds open (share mode 0) cannot be
// deleted; that failure is ignored, and that instance removes its own file. One case is not
// handled: a .part that another instance has just closed and not yet renamed has no open
// handle, so this sweep can delete it. That instance's rename then fails, its minidump: line
// says that the rename failed, and it keeps no dump.
void removeLeftoverDumpFiles() {
  char pattern[MAX_PATH];
  const int pn = std::snprintf(pattern, sizeof(pattern), "%s\\crash-*.dmp.*", g_crashDir);
  if (pn < 0 || static_cast<size_t>(pn) >= sizeof(pattern)) return;
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(pattern, &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
    const char* name = fd.cFileName;
    if (std::strncmp(name, "crash-", 6) != 0) continue;
    if (!endsWith(name, ".dmp.tmp") && !endsWith(name, ".dmp.part")) continue;
    char path[MAX_PATH];
    const int n = std::snprintf(path, sizeof(path), "%s\\%s", g_crashDir, name);
    if (n < 0 || static_cast<size_t>(n) >= sizeof(path)) continue;
    DeleteFileA(path);  // fails for a file another instance holds open; that is ignored
  } while (FindNextFileA(h, &fd));
  FindClose(h);
}

}  // namespace

namespace detail {
// Test seam (E17 1A.10), in no header: sets the dump type of this process. Only the child
// process of cryostudio::crash_dump (tests/crash_dump_test.cpp, which declares it) may call it,
// to write the control dump with kFormerCrashDumpType. The app never calls it.
void setMiniDumpTypeForTest(unsigned long long type);
void setMiniDumpTypeForTest(unsigned long long type) { g_miniDumpType = type; }

// Test seam (E17 1A.11), in no header: sets the seam value of the app's own filter for this
// process. The filter is off only when the value equals kAppFilterOffForTest (crash_handler.hpp);
// every other value leaves it on. Only the child process of cryostudio::crash_dump
// (tests/crash_dump_test.cpp, which declares it) may call it: for the control dump (with the
// former type) and for the dump that shows what the library's MiniDumpFilterMemory does alone.
// The app never calls it.
void setMiniDumpAppFilterSeamForTest(std::uint32_t value);
void setMiniDumpAppFilterSeamForTest(std::uint32_t value) { g_appFilterSeam = value; }
}  // namespace detail

void installCrashHandler(const char* buildTag) {
  boundedCopy(g_buildTag, sizeof(g_buildTag), buildTag);
  resolveCrashDir();
  removeLeftoverDumpFiles();
  setBreadcrumb("(startup)");
  SetUnhandledExceptionFilter(unhandledFilter);
  std::set_terminate(onTerminate);
  std::signal(SIGABRT, onAbort);
  // Keep WER quiet so a crash writes our report and exits instead of hanging on a dialog.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
}

void setBreadcrumb(const char* text) {
  const unsigned s = g_bcSeq.load(std::memory_order_relaxed);
  char* slot = g_bc[(s + 1u) & 1u];
  boundedCopy(slot, sizeof(g_bc[0]), text);
  g_bcSeq.store(s + 1u, std::memory_order_release);
}

}  // namespace cryostudio::crash

#else  // !_WIN32

namespace cryostudio::crash {
void installCrashHandler(const char*) {}
void setBreadcrumb(const char*) {}
}  // namespace cryostudio::crash

#endif
