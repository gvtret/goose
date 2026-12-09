# libgs_c S8 Windows Layer Implementation Plan (v2, post-review)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add the `x86_64-windows` PE target to `libgs_c` (core v1 + Winsock2 sockets), cross-compiled with mingw-w64 gcc, linked with direct kernel32/ws2_32 DLL imports, accepted under Wine with a real-Windows interop control.

**Architecture:** New `os/windows/` layer (fd table, net, process glue, syscalls/exit) and `arch/x86_64_windows/` (crt0.S with shadow space, argv parser, setjmp.S); `thread/` stays Linux-only - Windows gets `os/windows/pthread.c`/`sync.c`/`sem.c` on SRWLock/ConditionVariable; `core/malloc.c` gains a VirtualAlloc `gs_os_alloc/free`; `errno`/`gs_tcb` are `__thread` under native PE-TLS; S7's `__gs_tcb_self` (%fs:0) gets a windows version (GS segment, TEB layout).

**Tech Stack:** `x86_64-w64-mingw32-gcc` (apt `gcc-mingw-w64-x86-64`, metapackage pulls -posix and -win32; which one is selected is recorded in Task 1); GNU ld PE direct DLL linking against Wine's DLLs at `/usr/lib/x86_64-linux-gnu/wine/x86_64-windows/` via `GS_WIN_DLL_DIR`; gates under Wine 10.0 (`WINEPREFIX` in tmp, `WINEDEBUG=-all`), interop control on real Windows via WSL2 (`/mnt/c` copy - cmd.exe rejects UNC paths).

**Spec:** `docs/design/freestanding_libgs_c_s8_windows.md` (post-review `1c8aa638`; section 4 decisions binding).

## Global Constraints

- ASCII + Cyrillic only; one commit per task; `libc: ...`/`docs: ...` subject <=72, body <=2 sentences; no push/merge/PR.
- Imports: ONLY `kernel32.dll` + `ws2_32.dll` (direct DLL linking; no mingw .a, no CRT/msvcrt/ucrtbase, no shell32/advapi32/bcrypt).
- Public POSIX headers keep Linux constant values; `os/windows/net.c` translates at the boundary (AF_INET6=23, SOL_SOCKET=0xffff, WSA flags).
- `thread/` futex core stays Linux-only; Windows gets its own pthread/sync/sem in `os/windows/`.
- Bare targets and `arch/{riscv32,xtensa,aarch64-none}` untouched; Linux gates must stay green after every task.
- The windows expected set = `POSIX_SYMBOLS` (157 lines, 6 FULL_ONLY) minus `POSIX_SYMBOLS_WINDOWS_EXCLUDED` (~40 lines, pinned in Task 2 from the review appendix - signals, getentropy, getppid, fork/exec group, system/popen, all termios, openat, readlink, lstat, sem cross, ppoll eintr/sigmask, net select/socketpair/dns, getrlimit, syscall, t_tls-dependent); implemented windows lines from design 3.1 are assigned: env/process/sysconf/rand (Task 4), dirs/stat/fsync/fcntl/fchmod (Task 4), pipe/dup2 (Task 4), atexit (Task 6), exit/abort (Task 6), setjmp (Task 6).
- Compile-time marker `GS_TARGET_WINDOWS` defined by run.py for windows builds; fixture guards use it; check.py uses the same formula `POSIX_SYMBOLS_WINDOWS = POSIX_SYMBOLS - EXCLUDED` - one source of truth, no drift.
- Ledger dir (already exists): `.superpowers/sdd/2026-12-08-libgs_c-s8-windows/`.

## Review Focus

1. **fd lifetime**: close/open churn with a concurrent thread doing lookups - no reuse collision (Task 3 stress).
2. **TLS**: no `__emutls_get_address` in nm of any object; two threads distinct errno addresses; windows `__gs_tcb_self` reads TEB correctly (gs:[0x28]/[0x58] verified in Task 1 spike).
3. **WSAStartup lazy**: once, before the first socket call; never cleaned up.
4. **Unicode**: Cyrillic filename round-trip through CP_UTF8 conversion (Task 4).
5. **Named sem_getvalue**: -1/EINVAL documented deviation (Task 6).

---

### Task 1: Spike - toolchain, PE probe, DLL linking, Wine, TLS, chkstk

**Files:**
- Create: `.superpowers/sdd/2026-12-08-libgs_c-s8-windows/task-1-report.md` (no repo change)

**Interfaces:**
- Produces: verified toolchain (which metapackage variant), the exact link command line with the real Wine DLL path, TLS model facts (flag needed or not, emutls absent, two-thread errno distinctness), `___chkstk_ms` presence findings, Wine run recipe (WINEPREFIX in tmp, WINEDEBUG=-all), interop recipe (copy to /mnt/c, not UNC), `SizeOfStackReserve` behavior of `-Wl,--stack`.

- [ ] **Step 1: Install.** `sudo apt install -y gcc-mingw-w64-x86-64`; record gcc/binutils versions, which variant (-posix/-win32) the wrapper defaults to and why it matters (S7 pthread symbols not needed - `-nostdlib`; but document it).
- [ ] **Step 2: PE probe.** Freestanding PE in `/tmp/opencode/s8spike`: `_start` with `sub rsp,0x28` prologue, calling `gs_windows_argv_get` stub + `ExitProcess`; link `-nostdlib -Wl,-e,_start -Wl,--subsystem,console $GS_WIN_DLL_DIR/kernel32.dll $GS_WIN_DLL_DIR/ws2_32.dll` where `GS_WIN_DLL_DIR=/usr/lib/x86_64-linux-gnu/wine/x86_64-windows` (verify both DLLs with `file`); prove both import tables resolve: `objdump -x` slices + Wine run (WINEPREFIX=/tmp/opencode/wineprefix WINEARCH=win64 WINEDEBUG=-all).
- [ ] **Step 3: Interop recipe.** Copy exe to `/mnt/c/...` (NOT UNC `\\wsl$` - cmd.exe rejects it), run via `cmd.exe /c` from the copy's directory; record the working command sequence.
- [ ] **Step 4: TLS probe.** `__thread int` + two CreateThread threads reading distinct addresses: with and without `-mno-tls-direct-seg-refs` (expected: mingw native TLS, flag unnecessary or a no-op - record); `nm` shows no `__emutls_get_address`; `objdump -x` shows the TLS directory.
- [ ] **Step 5: chkstk probe.** TU with a >4 KiB local array at -O0: does `___chkstk_ms` appear in `nm`? If yes - the symbol must be provided (crt0 or core, decision recorded; mingw gcc accepts `-mno-stack-arg-probe`? record).
- [ ] **Step 6: Stack probe.** `-Wl,--stack,0x8000000` effect on `SizeOfStackReserve` in `objdump -x`; default value recorded; decision for `core/start.c` (windows branch reads a constant or `GetCurrentThreadStackLimits`, no getrlimit).
- [ ] **Step 7: Report.** `task-1-report.md` with all findings. No commit.

### Task 2: Target table, crt0, argv, runner, hello

**Files:**
- Modify: `src/targets.json` (target `x86_64-windows`: `arch x86_64`, `os windows`, `default_cc x86_64-w64-mingw32-gcc`, NEW fields `import_dlls: ["kernel32.dll","ws2_32.dll"]`, `import_dlls_dir_env: "GS_WIN_DLL_DIR"`, `qemu: "wine"` - the runner field doubles as the launch prefix so `qemu_prefix()` returns `["wine"]` and `elf_machine_ok` gets a PE branch instead), regenerate views
- Modify: `scripts/gen_targets.py` (new fields in FIELDS; TargetSpec exposure decision: harness-only, not into src/targets.h), `test/freestanding/targets_test.py` (six targets; import_dlls equality), `test/freestanding/run.py` (windows branch: compile mingw, run under wine with WINEPREFIX/WINEDEBUG discipline from Task 1, PE-aware check_elf branch), `test/freestanding/check.py` (`dis_for`/`required_tools` windows branch: `x86_64-w64-mingw32-objdump`; PE checks replacing ELF checks; `POSIX_SYMBOLS_WINDOWS_EXCLUDED` pinned to the full review list; fixture `posix_selftest` compiled with `-DGS_TARGET_WINDOWS`)
- Create: `src/libgs_c/arch/x86_64_windows/crt0.S` (shadow space prologue), `src/libgs_c/arch/x86_64_windows/argv.c`, `src/libgs_c/include/win/win_base.h`
- Modify: `cmake/libgs_c_cross.cmake` (os=windows rule: triple match `mingw32`, not the os string), `src/libgs_c/CMakeLists.txt` (windows archive assembly; archive `libgs_c.a` + `crt0.o` ARE produced for the driver stage)
- Test: `t_hello` C fixture (exists as C already - print `ok windows: hello` under `#ifdef GS_TARGET_WINDOWS`)

**Interfaces:**
- Produces: target with runner `wine`; PE gate shape; archive `build/libgs_c/x86_64-windows/{libgs_c.a,crt0.o}` (ready for the driver stage, S9); `GS_TARGET_WINDOWS` compile marker.

- [ ] **Step 1: Target + views.** Add the target with new fields; extend FIELDS; targets_test six targets (RED first).
- [ ] **Step 2: CMake os rule.** Fix the cross rule to match `mingw32` triple for os=windows; verify configure does not FATAL_ERROR.
- [ ] **Step 3: crt0 + argv.** Per design 4.2 with shadow space and `.intel_syntax noprefix` (mingw as default is AT&T); argv parser ~60 lines; `argv[0]` full name; interop recipe uses `/mnt/c/Windows/System32/cmd.exe` full path (cmd not on the WSL PATH).
- [ ] **Step 4: Runner + PE checks.** run.py windows branch; check.py PE branch + excluded list pinned; TLS marker: `nm` of the archive shows our `__emutls_get_address` (libgcc absent with -nostdlib); `t_hello` green under Wine.
- [ ] **Step 5: Gates.** Linux gates unchanged; windows t_hello PASS; interop run of t_hello recorded.
- [ ] **Step 6: Commit.** `libc: add the x86_64-windows pe target`.

### Task 3: fd table + memory

**Files:**
- Create: `src/libgs_c/os/windows/fd.c`, `src/libgs_c/os/windows/mman.c`, `src/libgs_c/os/windows/syscalls.c` (exit/_exit/abort/gs_panic -> ExitProcess; atexit mechanics moved/shared per design 3.3)
- Modify: `src/libgs_c/core/malloc.c` (windows gs_os_alloc/free branch: VirtualAlloc, chunk size documented - Linux uses 1 MiB; record the windows choice), `core/start.c` (windows stack-limit branch, no getrlimit), fixture `t_mem` windows lines
- Test: `t_mem` windows + fd stress

**Interfaces:**
- Produces: `gs_os_alloc/gs_os_free` (VirtualAlloc), fd table API, windows exit path with atexit.

- [ ] **Step 1: RED.** t_mem windows FAILs (no allocator). Note: `core/malloc.c` carries `__thread struct gs_cache gs_tcache` - the first emutls consumer; if TLS glue is broken, this task fails first (before t_thread).
- [ ] **Step 2: mman.** VirtualAlloc reserve+commit; chunk size documented (Linux 1 MiB - match it unless a reason differs); VirtualFree(MEM_RELEASE) by base address; malloc.c invariant (gs_os_alloc returns exact-size payloads) preserved.
- [ ] **Step 3: fd table.** int fd -> {HANDLE, kind, flags} with lock; std fds only if GetStdHandle returns a valid handle (NULL/INVALID -> fd stays closed, per grill Q8); GetConsoleMode decides console vs pipe for buffering (no public isatty).
- [ ] **Step 4: exit path.** atexit LIFO + fflush + ExitProcess; windows branch compiled instead of the Linux syscalls.c exit.
- [ ] **Step 5: fd stress.** `ok windows: fd churn` - 200 cycles + concurrent lookup thread.
- [ ] **Step 6: Gates + commit.** Linux unchanged; windows t_mem PASS; `libc: add the windows fd table and allocator`.

### Task 4: stdio, files, env, dirs, stat, pipe/dup2

**Files:**
- Create: `src/libgs_c/os/windows/file.c`, `src/libgs_c/os/windows/conv.c`, `src/libgs_c/os/windows/env.c`, `src/libgs_c/os/windows/dir.c`, `src/libgs_c/os/windows/stat.c`
- Modify: fixtures `t_stdio`/`t_file`/`t_dirs` windows lines; `test/freestanding/posix_selftest.c` (the windows branches of the files/env/dir/stat groups - the LLP64 header guards landed in the Task 2 fix round)
- Test: stdio/file/dirs/env windows runs + Cyrillic filename
- Fix round 1 (review): `test/freestanding/check.py` (check_pe parses the two-field `nm -u` PE records - the undefined-symbol gate works again), `test/freestanding/t_dir.c` (the >255-byte UTF-8 name publishes truncated, never empty; readdir sees a renamed file)

**Interfaces:**
- Produces: stdio via fd table; open/close/lseek/unlink/rename/mkdir/rmdir; opendir/readdir/closedir (Find*FileW); getenv/setenv/unsetenv/environ (GetEnvironmentStringsW); stat/fstat (GetFileInformationByHandle); fsync (FlushFileBuffers); fchmod (no-op 0); fcntl (F_GETFD/F_SETFD/F_GETFL on the fd table); fstat; pipe (CreatePipe); dup2 (DuplicateHandle); setjmp/longjmp (`arch/x86_64_windows/setjmp.S` - win64 callee-saved set).

- [ ] **Step 1: RED.** t_stdio/t_file/t_dirs windows FAILs.
- [ ] **Step 2: conv.** UTF-8<->UTF-16 (CP_UTF8) + Cyrillic round-trip test (`ok windows: unicode path`).
- [ ] **Step 3: file glue + env + dirs + stat.** Per design 3.1 table; openat/readlink/lstat are excluded lines (ENOSYS stubs where the symbol exists).
- [ ] **Step 4: pipe/dup2.** CreatePipe + DuplicateHandle; tests without fork.
- [ ] **Step 5: setjmp.** `arch/x86_64_windows/setjmp.S` (RBX/RBP/RDI/RSI/R12-R15/XMM6-15 + RIP) + t_setjmp check in the fixture.
- [ ] **Step 6: Gates + commit.** Linux unchanged; windows t_stdio/t_file/t_dirs PASS; `libc: add the windows stdio files and env layer`.
- [ ] **Step 7 (fix round 1):** case-insensitive env names, '='-record filtering, readdir truncation at the UTF-8 boundary, the check_pe PE parse, F_SETFL/fsync/sysconf errno fixes, the windows stage runs t_stdio/t_file/t_dir/t_setjmp; `libc: fix the windows env lookup and readdir truncation`.

### Task 5: Time

**Files:**
- Create: `src/libgs_c/os/windows/time.c`
- Test: `t_time` windows runs

**Interfaces:**
- Produces: `clock_gettime(CLOCK_MONOTONIC/CLOCK_REALTIME)`, `nanosleep`, `time`.

- [ ] **Step 1: RED.** t_time windows FAILs.
- [ ] **Step 2: Implement.** QPC/Frequency with overflow-safe integer math (`__int128` or split division - review M6); GetSystemTimePreciseAsFileTime epoch shift; nanosleep via Sleep with documented granularity; tolerance formula in tests (>= requested, <= requested + 2x granularity + 10ms).
- [ ] **Step 3: Gates + commit.** `libc: add the windows time layer`.

### Task 6: Threads, sync, sem, exit integration

**Files:**
- Create: `src/libgs_c/os/windows/pthread.c`, `src/libgs_c/os/windows/sync.c`, `src/libgs_c/os/windows/sem.c`
- Modify: `src/libgs_c/thread/tls.c` windows `__gs_tcb_self` (GS/TEB based), `stdio/file.c` file_lock via it, fixtures `t_thread`/`t_sync`/`t_tls` windows lines, `test/freestanding/posix_selftest.c` (the windows branches of the sync/sem/thread groups)
- Test: `t_thread`/`t_sync`/`t_tls` windows runs

**Interfaces:**
- Produces: pthread_create/join/detach/self/equal/exit (tcache flush before ExitThread), mutex SRW, cond CV (ms granularity documented, condattr_setclock CLOCK_MONOTONIC only), once, key_* (gs_tcb.key[]), rwlock (SRW), barrier (counter+CV), sem unnamed (SRW+CV) / named (CreateSemaphoreW; sem_getvalue named = -1/EINVAL), windows `__gs_tcb_self`.

- [ ] **Step 1: RED.** t_thread windows FAILs to link.
- [ ] **Step 2: tls.c windows self.** `__gs_tcb_self` reads the __thread gs_tcb address (no %fs:0); file_lock works.
- [ ] **Step 3: pthread + sync + sem + emutls runtime.** Our `__emutls_get_address` (per-thread malloc, TlsAlloc-slot cache, documented per-thread leak) lands in core here; pthread_t = HANDLE stored in gs_tcb; attr_getstacksize honored in CreateThread; attr_getattr_np/attr_getstack excluded or reimplemented on gs_tcb (decision documented); deferred mechanics not needed (no TCB unmap) - the fixture line excluded.
- [ ] **Step 4: Gates + commit.** `libc: add the windows threads and sync layer`.

### Task 7: Sockets (ws2_32)

**Files:**
- Create: `src/libgs_c/os/windows/net.c`, `src/libgs_c/include/win/win_sock.h`
- Modify: fixture `t_net` windows lines
- Test: `t_net` windows runs (loopback TCP/UDP)

**Interfaces:**
- Produces: socket family through ws2_32 with boundary translation; WSAStartup lazy once; poll via WSAPoll (files via WaitForSingleObject? no - WSAPoll covers sockets; file HANDLEs in poll are NOT supported on windows - poll restricted to sockets, documented); getaddrinfo/getnameinfo via ws2_32 (numeric + DNS; hosts-file mechanism is Linux-only - the hosts line excluded); no SIGPIPE.

- [ ] **Step 1: RED.** t_net windows FAILs to link.
- [ ] **Step 2: Implement.** Boundary tables; WSAStartup once; closesocket via fd kind; WSAGetLastError -> E* mapping.
- [ ] **Step 3: GREEN tests.** The windows subset of S7 net lines.
- [ ] **Step 4: Gates + commit.** `libc: add the windows socket layer`.

### Task 8: Docs and final regression

**Files:**
- Modify: `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`, `docs/design/freestanding_libgs_c.md` (S8 row), `docs/design/freestanding_libgs_c_s8_windows.md` (status -> done)

**Interfaces:**
- Consumes: all tasks; the review appendix 157-line map; the driver-stage boundary notes (archive ready, runtime object S9).

- [ ] **Step 1: Docs.** Windows target, Wine gate recipe (WINEPREFIX/WINEDEBUG), interop recipe (/mnt/c copy), excluded lines, deviations (named sem_getvalue, nanosleep ms, no signals, poll sockets-only).
- [ ] **Step 2: CI recipe only.** No workflow change (design 5); record the exact wine-job recipe (apt packages, env, command) for future enablement.
- [ ] **Step 3: Final gates, sequential.** build; x86 135; aarch64 135; aarch64-none 6; esp32 6; riscv32 7 (explicit); `check.py --target x86_64-windows` (count recorded; since the Task 4 fix round the windows stage also builds and runs t_stdio/t_file/t_dir/t_setjmp, not only t_hello); targets_test (6); gen --check; discover; harness; `git diff --check`. Prerequisite (Task 2 fix round): the selftest's windows compile, `run.py --fixture posix_selftest --target x86_64-windows --compile-only` - the ok-line printing itself only counts once Tasks 3-7 own the symbols.
- [ ] **Step 4: Interop control.** ALL `t_*.exe` + `posix_selftest.exe` copied to /mnt/c and run via cmd.exe; outputs compared to Wine; divergences -> blocker unless in the documented tolerance list (Sleep granularity, QPC).
- [ ] **Step 5: Commit.** `docs: record the s8 windows layer`.

## Self-review notes

- Spec coverage: all section-3 groups and 3.1/3.3-3.5 decisions map to tasks; 4.1a-4.20 decisions verified against the plan review (C1-C3, I1-I11 addressed); the excluded-line mechanism is one formula + one compile-time marker (grill Q2/Q1).
- The 157-line windows expected set is pinned from the review appendix in Task 2; every owning task adds only its own lines.
- Driver boundary (grill Q7): the archive + crt0.o are built and verified by ar/nm in Task 2; the runtime object and its cache are S9, documented as not-done.
- Wine hygiene (grill Q4): WINEPREFIX in tmp, WINEDEBUG=-all, wine presence check with a clear error, wineserver -k in finally - all in run.py Task 2.
- Interop honesty (grill Q5): all t_*.exe + selftest through /mnt/c; divergence policy = blocker unless documented tolerance.
