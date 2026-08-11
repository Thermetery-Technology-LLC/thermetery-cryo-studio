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
// App-shell plumbing only — no solver library is touched, no web twin exists for this file
// (the same category as gpu_window/win32_dialog). Non-Windows builds compile to no-ops.
// ============================================================================================
#pragma once

namespace cryostudio::crash {

/// Install the process-wide handlers. Call FIRST in main(), before any thread is spawned.
/// `buildTag` is copied and included verbatim in every report.
void installCrashHandler(const char* buildTag);

/// Record the most recent activity (bounded copy, lock-free, safe from any thread). Included
/// in crash reports so a report says WHAT the app was doing (e.g. "plate 90% final conduction
/// solve"). Torn reads under concurrent crash are acceptable — diagnostics, not state.
void setBreadcrumb(const char* text);

}  // namespace cryostudio::crash
