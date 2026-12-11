# E17 step 1A.11: the Windows re-check on the i9-10900K (2026-12-11)

The re-check named in `docs/design/e17-e18-windows-handoff.md`, "After wave 31, for the Windows
machine", run by the session "E19 worker - 10900K". The owner wrote in that session's chat, "You need
to work with the Spark, and you have my permission to send messages directly", and the Linux session
had asked for this re-check. That session read the owner's words as the go-ahead the handoff asks
for. This folder holds new files only. It changes no code, pin, reference or fixture.

## Tree and machine

- `git merge-base --is-ancestor c13d9a26fbffb1d5ba4d7f4b408e25fd743ba8a0 origin/agent/e17/wave30`:
  exit 0.
- Worktree `D:\thermetery-wt-e17-w31`, a new folder, `git worktree add --detach` at
  `origin/agent/e17/wave30`. `git status --porcelain` printed nothing, `git branch --show-current`
  printed nothing and `git stash list` printed nothing. `git log -1`:
  `b88249c91c8b1c7f1f777a746939ecc8265b8279 E17 wave 32: ruling 74, step 1A.11 accepted on Linux; re-check for Windows`.
- CoolProp `ba21c74fd1c3a4934bbecbf459936983dec424c2`, initialised in that worktree.
- The build folder `native\build\dev-w64devkit-full` did not exist before the configure: the build
  ran from nothing. Its `build.ninja` is dated 2026-12-11 02:01:25 local time (10:01:25Z).
- CPU Intel(R) Core(TM) i9-10900K CPU @ 3.70GHz, downclocked (owner, 2026-12-08); GPU NVIDIA TITAN
  RTX, driver 621.24; w64devkit g++ (GCC) 16.1.0, CMake 4.3.2, Ninja 1.13.2; preset
  `dev-w64devkit-full`.
- Logon session: the console session, not Remote Desktop. `query session` before and after the
  battery printed the same lines: `services 0 Disc`, `>console Administrator 1 Active`,
  `31c5ce94259d4... 65536 Listen`, `rdp-tcp 65537 Listen`. The session was not moved, disconnected
  or locked.
- Other processes before the run: one `cryostudio.exe`, PID 10160, from
  `D:\thermetery-cryo-studio\.claude\worktrees\opus5-subagents-continuation-75cec5\native\build\dev-w64devkit-full\apps\cryostudio\`.
  It was started on 2026-12-10, it is outside this build folder, and it was left alone. No ctest,
  ninja, cmake or gcc ran. No other build or battery ran on the machine during this one.

## Build (`configure.log`, `build.log`)

`cmake --preset dev-w64devkit-full` exit 0, 4.9 s. `ninja -C build\dev-w64devkit-full` exit 0,
324.2 s, 993 of 993 steps, no line with `warning:` and no error. GCC 16.1.0 compiles the 1A.11 code
under `-Werror`.

## `cryostudio::crash_dump` alone (`ctest-crash-dump.log`, the whole output)

Passed in 0.22 s. In order, the lines the handoff names for a pass are all there:

- filtered: the report says "written; filtered by the app: 497 stack words kept, 1075 non-zero stack
  words cleared, 621 other non-zero bytes cleared; 3 threads, 13 modules". The dump is 32874 bytes,
  flags 0x1028, 13 streams. Its stacks hold 257 words into a module, 240 into a stack, 2182 zero and
  0 other.
- Thread 0 (id 0x1604): 251 words into a module, 232 into a stack, 1950 zero and 0 other. Threads 1
  and 2: 3 words into a module, 4 into a stack, 116 zero and 0 other each.
- The exception stream names thread 0 (id 0x1604).
- library: 32874 bytes, flags 0x1028, 13 streams. "the library alone left S in the dump (16 of 16
  32-byte pieces of S found, Flags 0x1028)".
- control: 105330 bytes, flags 0x1060, 13 streams.
- "crash_dump: 23 Windows cases ran and pass".
- "crash_dump: dump types, minidump reading, refusals, byte search, patterns and the app's stack
  filter pass".

No `FAIL:` line and no `LEAK` line. For comparison, at the base `546ef465` (step 1A.10 only) on this
machine on 2026-12-10 the same test printed 16 `LEAK` lines for the stack pattern S
(`docs/evidence/e19-10900k/logs/ctest-base.log` on `agent/e19/10900k-evidence`).

## The whole battery (`ctest-battery.log`)

`ctest --test-dir build\dev-w64devkit-full --output-on-failure`: exit 0, "100% tests passed, 0 tests
failed out of 312", "Total Test time (real) = 470.20 sec", from 10:07:06Z to 10:14:56Z. No test was
skipped or not run, and no line says "did not run" or "Skipped". `gpu::plate_couple_parity` passed
in 19.28 s, `gpu::window_lifecycle` in 9.17 s and `cryostudio::crash_dump` in 0.19 s. Label lines:

```text
adaptive       = 138.61 sec*proc (10 tests)
app            = 214.27 sec*proc (163 tests)
coolprop       = 287.81 sec*proc (47 tests)
coupled        =  99.75 sec*proc (10 tests)
cpu            = 371.89 sec*proc (221 tests)
cycle          =   0.03 sec*proc (1 test)
determinism    =   0.14 sec*proc (5 tests)
golden         =  14.11 sec*proc (5 tests)
gpu            =  57.95 sec*proc (20 tests)
plate          = 140.05 sec*proc (62 tests)
props          =   0.20 sec*proc (2 tests)
shader         =   0.29 sec*proc (30 tests)
smoke          =   0.12 sec*proc (1 test)
```

## Checks by hand (`byhand.log`, `cdb.log`)

The handoff's PowerShell blocks were run as written, with `$scratch = %TEMP%\cryo-1a11-dump`. A
second folder, `%TEMP%\cryo-1a11-libdump`, holds a dump taken with `--crash-dump-child library`,
because no scratch dump of the first run (2026-12-10) is left on this machine. Neither folder existed
before. Each child exits with code -524181238 (0xE0C1A10A, the exception it raises on purpose).

- Filtered folder: one `crash-20261211-021510-27212.dmp` (32874 bytes) and one `.txt` (818 bytes).
  No `.dmp.tmp` and no `.dmp.part`. The `minidump:` line reads "(written; filtered by the app: 497
  stack words kept, 1058 non-zero stack words cleared, 621 other non-zero bytes cleared; 3 threads, 13
  modules)".
- Library folder: one `.dmp` (32874 bytes) and one `.txt` (722 bytes). The `minidump:` line ends
  "(written; not filtered by the app: test seam)".
- `cdb -z <dmp> -c ".ecxr; k; ~*k; q"` (Windows Kits 10, x64). `_NT_SYMBOL_PATH` was set to the
  build's `apps\cryostudio` folder only, so no symbol server was contacted. Both dumps give the same
  call stacks:
  - `.ecxr; k` on the exception thread gives 7 frames: `KERNELBASE!RaiseException+0x69`, four frames
    in `cryostudio_crash_dump_test`, `kernel32!BaseThreadInitThunk+0x14` and
    `ntdll!RtlUserThreadStart+0x21`.
  - `~*k`, thread 0 (the dumping thread): one frame, `ntdll!NtGetContextThread+0x14`. This is the
    same in the library dump, so the app's filter does not cause it.
  - `~*k`, threads 1 and 2: 4 frames each, `ntdll!ZwWaitForWorkViaWorkerFactory`,
    `ntdll!TpReleaseCleanupGroupMembers`, `kernel32!BaseThreadInitThunk` and
    `ntdll!RtlUserThreadStart`. These are call stacks beyond the first frame.
  - The one difference: the filtered dump shows the instruction bytes at the current instruction as
    `0000` (`add byte ptr [rax],al`), where the library dump shows the real bytes (`c3 ret`,
    `0f1f440000 nop`). The app's filter zeroes that memory, as the handoff says, and the call stacks
    rebuild all the same.
- Removal at start: three empty files (`crash-leftover.dmp.tmp`, `crash-leftover.dmp.part`,
  `crash-leftover.txt`) went into the filtered crash folder, and the child ran once more. Afterwards
  `crash-leftover.dmp.tmp` and `crash-leftover.dmp.part` are gone, `crash-leftover.txt` is still
  there, and there is one more pair, `crash-20261211-021527-3168.dmp` (32874 bytes) and its `.txt`.
  That pair's `minidump:` line reads "(written; filtered by the app: 488 stack words kept, 1071
  non-zero stack words cleared, 621 other non-zero bytes cleared; 3 threads, 13 modules)".

The dumps are kept under `%TEMP%\cryo-1a11-dump` and `%TEMP%\cryo-1a11-libdump` on the machine.

## Not done

No check in the app's window (the handoff asks none for this step). No `release.ps1`, no push to any
branch but this report's own, and no pull request.
