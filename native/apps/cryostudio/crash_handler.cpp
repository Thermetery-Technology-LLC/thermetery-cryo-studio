// ============================================================================================
// crash_handler.cpp — see crash_handler.hpp.
//
// Report-writing rules (this code runs on a broken process, so it is deliberately primitive):
//  * One-shot: an interlocked guard lets the FIRST failure write; re-entry terminates.
//  * The .txt is written progressively (header/reason/breadcrumb first, FlushFileBuffers, then
//    the minidump, then the stack walk) so a fault inside the later stages cannot lose the
//    earlier lines.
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
#include <csignal>
#include <cstdio>
#include <cstring>
#include <exception>
#include <typeinfo>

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

// The dump type of this process. Always kCrashDumpType in the app; only the child process of
// cryostudio::crash_dump changes it, through detail::setMiniDumpTypeForTest.
unsigned long long g_miniDumpType = kCrashDumpType;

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

  char line[640];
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
  char dmpPath[MAX_PATH];
  std::snprintf(dmpPath, sizeof(dmpPath), "%s.dmp", stem);
  if (HMODULE dbghelp = LoadLibraryA("dbghelp.dll")) {
    if (auto writeDump = reinterpret_cast<MiniDumpWriteDumpFn>(
            reinterpret_cast<void*>(GetProcAddress(dbghelp, "MiniDumpWriteDump")))) {
      HANDLE df = CreateFileA(dmpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
      if (df != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei;
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = ex;
        mei.ClientPointers = FALSE;
        // The dump type (E17 1A.10, [F] ruling 66: the dump holds no design data, whatever the
        // crash recovery option says; this process is broken and reads no setting):
        //  * MiniDumpNormal: the call stack of every thread, the modules and the exception.
        //  * MiniDumpWithThreadInfo: thread state (times, start address, affinity), no memory.
        //  * MiniDumpWithUnloadedModules: recently unloaded modules, a list of names.
        //  * MiniDumpFilterMemory: stack memory is filtered down to the pointer values a stack
        //    trace needs, so local variables (short strings and numbers of a design) are gone.
        //  * Not MiniDumpWithIndirectlyReferencedMemory (written before 1A.10): it adds the
        //    heap pages that stack values point to, where the geometry and arrays of an open
        //    design live. Nor any other bit of kDumpProcessMemoryBits (data segments, full,
        //    private read-write or write-copy memory, process/thread data, auxiliary state).
        const auto type = static_cast<MINIDUMP_TYPE>(g_miniDumpType);
        const BOOL ok = writeDump(GetCurrentProcess(), pid, df, type,
                                  ex != nullptr ? &mei : nullptr, nullptr, nullptr);
        CloseHandle(df);
        if (f != INVALID_HANDLE_VALUE) {
          std::snprintf(line, sizeof(line), "minidump: %s (%s)", dmpPath,
                        ok ? "written" : "FAILED");
          writeLine(f, line);
          FlushFileBuffers(f);
        }
      }
    }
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

}  // namespace

namespace detail {
// Test seam (E17 1A.10), in no header: sets the dump type of this process. Only the child
// process of cryostudio::crash_dump (tests/crash_dump_test.cpp, which declares it) may call it,
// to write the control dump with kFormerCrashDumpType. The app never calls it.
void setMiniDumpTypeForTest(unsigned long long type);
void setMiniDumpTypeForTest(unsigned long long type) { g_miniDumpType = type; }
}  // namespace detail

void installCrashHandler(const char* buildTag) {
  boundedCopy(g_buildTag, sizeof(g_buildTag), buildTag);
  resolveCrashDir();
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
