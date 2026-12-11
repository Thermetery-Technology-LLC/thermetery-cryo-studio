// ============================================================================================
// crash_handler.hpp — process-wide crash capture for the Cryo Studio shell (Windows).
//
// Installs (a) an SEH unhandled-exception filter, (b) a std::terminate handler, and (c) a
// SIGABRT hook. On any of them a crash report is written to
//   %APPDATA%\CryoStudio\crashes\crash-YYYYMMDD-HHMMSS-<pid>.txt   (human-readable report)
//   %APPDATA%\CryoStudio\crashes\crash-YYYYMMDD-HHMMSS-<pid>.dmp   (minidump, WinDbg-loadable)
// The .txt carries the build tag, the failure reason (exception code + faulting address, or
// the uncaught exception's type/what()), the last solver breadcrumb (see setBreadcrumb), and
// a raw stack of module+offset frames decodable offline with addr2line against the exact exe.
//
// The minidump (kCrashDumpType) holds the stack memory of every thread, each thread's registers,
// the loaded and unloaded modules with their paths, and the exception. It holds no heap memory.
// After the app's filter (below), the dump is meant to still give the call stack of each thread;
// no one has yet checked this in a debugger.
// Reason: E17 [F] ruling 66, the dump holds no design data, whatever the crash recovery option
// says (step 1A.10). The type asks the library for MiniDumpFilterMemory. In the first run of the
// crash dump test on a Windows machine, on 2026-12-10, the library's flag alone left a 512-byte
// test pattern whole in the stack memory of one thread; the report of that run gives no Windows
// version and does not say which thread raised the exception. Since step 1A.11 the app filters
// the memory of the dump itself (minidump_stack_filter.hpp) before it keeps the dump: a stack word
// stays only when its value is an address inside a loaded module or inside a thread's stack, so a
// number of a design that happens to equal such an address stays as well, and every other memory
// range of the dump is set to zero. The registers of every thread stay, the floating-point and
// vector registers included; they can hold numbers a thread was computing with. When the filter
// refuses a dump, no .dmp is written, and the text report's "minidump:" line says why. The app's
// filter has not yet run on Windows.
//
// App-shell plumbing only — no solver library is touched, no web twin exists for this file
// (the same category as gpu_window/win32_dialog). Non-Windows builds compile to no-ops.
// ============================================================================================
#pragma once

#include <cstdint>

namespace cryostudio::crash {

/// MINIDUMP_TYPE bits, as plain numbers so a test on any platform can read them (values from
/// Microsoft's MINIDUMP_TYPE documentation; crash_handler.cpp static_asserts each one against
/// <dbghelp.h> on Windows). Only the bits this file names are listed.
namespace minidump {
inline constexpr unsigned long long kNormal = 0x0;
inline constexpr unsigned long long kWithDataSegs = 0x1;
inline constexpr unsigned long long kWithFullMemory = 0x2;
inline constexpr unsigned long long kFilterMemory = 0x8;
inline constexpr unsigned long long kWithUnloadedModules = 0x20;
inline constexpr unsigned long long kWithIndirectlyReferencedMemory = 0x40;
inline constexpr unsigned long long kWithProcessThreadData = 0x100;
inline constexpr unsigned long long kWithPrivateReadWriteMemory = 0x200;
inline constexpr unsigned long long kWithThreadInfo = 0x1000;
inline constexpr unsigned long long kWithFullAuxiliaryState = 0x8000;
inline constexpr unsigned long long kWithPrivateWriteCopyMemory = 0x10000;
}  // namespace minidump

/// The dump type the handler passes to MiniDumpWriteDump (E17 1A.10, [F] ruling 66).
inline constexpr unsigned long long kCrashDumpType =
    minidump::kNormal | minidump::kWithThreadInfo | minidump::kWithUnloadedModules |
    minidump::kFilterMemory;

/// The type written before step 1A.10, kept as the control of the crash_dump test.
inline constexpr unsigned long long kFormerCrashDumpType =
    minidump::kNormal | minidump::kWithThreadInfo | minidump::kWithUnloadedModules |
    minidump::kWithIndirectlyReferencedMemory;

/// The bits that put process memory (heap, globals, every writable page, provider state) into a
/// dump. None of them may be set in kCrashDumpType.
inline constexpr unsigned long long kDumpProcessMemoryBits =
    minidump::kWithDataSegs | minidump::kWithFullMemory |
    minidump::kWithIndirectlyReferencedMemory | minidump::kWithProcessThreadData |
    minidump::kWithPrivateReadWriteMemory | minidump::kWithFullAuxiliaryState |
    minidump::kWithPrivateWriteCopyMemory;

/// True when a dump type (or a dump header's Flags) filters stack memory and sets no bit of
/// kDumpProcessMemoryBits: the rule of ruling 66 for what a crash dump may hold.
constexpr bool dumpTypeHoldsNoDesignMemory(unsigned long long type) {
  return (type & minidump::kFilterMemory) != 0 && (type & kDumpProcessMemoryBits) == 0;
}

static_assert(dumpTypeHoldsNoDesignMemory(kCrashDumpType));

/// The test seam of the app's own filter (E17 1A.11). The handler keeps a 32-bit seam value that
/// is 0 in the app. The app's filter is off only when that value equals kAppFilterOffForTest,
/// which only the child process of cryostudio::crash_dump sets. Every other value means on, so a
/// stray write into the value (one zero byte, for example) cannot turn the filter off.
inline constexpr std::uint32_t kAppFilterOffForTest = 0x7E3AC95Bu;

/// True when a seam value turns the app's filter off.
constexpr bool appFilterOffForTest(std::uint32_t seamValue) {
  return seamValue == kAppFilterOffForTest;
}

/// Install the process-wide handlers. Call FIRST in main(), before any thread is spawned.
/// `buildTag` is copied and included verbatim in every report.
void installCrashHandler(const char* buildTag);

/// Record the most recent activity (bounded copy, lock-free, safe from any thread). Included
/// in crash reports so a report says WHAT the app was doing (e.g. "plate 90% final conduction
/// solve"). Torn reads under concurrent crash are acceptable — diagnostics, not state.
void setBreadcrumb(const char* text);

}  // namespace cryostudio::crash
