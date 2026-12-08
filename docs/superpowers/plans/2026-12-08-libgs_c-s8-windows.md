# libgs_c S8 Windows Layer Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add the `x86_64-windows` PE target to `libgs_c` (core v1 + Winsock2 sockets), cross-compiled with mingw-w64 gcc, linked with direct kernel32/ws2_32 DLL imports, accepted under Wine with a real-Windows interop check.

**Architecture:** New `os/windows/` layer (fd table, net, process/thread glue) and `arch/x86_64_windows/` (crt0.S, argv parser, setjmp.S); `thread/` stays Linux-only, Windows gets its own `os/windows/pthread.c`/`sync.c` on SRWLock/ConditionVariable; `core/malloc.c` gains a VirtualAlloc-backed `gs_os_alloc/free`. Public POSIX headers keep Linux constant values; `os/windows/net.c` translates at the boundary.

**Tech Stack:** `x86_64-w64-mingw32-gcc` (apt `gcc-mingw-w64-x86-64`) with `-ffreestanding -nostdinc -nostdlib`; GNU ld PE direct DLL linking (`kernel32.dll`, `ws2_32.dll` from Wine via `GS_WIN_DLL_DIR`); gates under Wine 10.0, interop control on real Windows via WSL2.

**Spec:** `docs/design/freestanding_libgs_c_s8_windows.md` (approved; section 4 decisions are binding).

## Global Constraints

- ASCII + Cyrillic only in all files; no special symbols.
- One commit per task; subject <= 72 chars, body <= 2 sentences; format `libc: ...` / `docs: ...`.
- No push, no merge, no PR (branch stays local until the user says otherwise).
- Imports: ONLY `kernel32.dll` and `ws2_32.dll` (direct DLL linking; no mingw .a, no CRT, no msvcrt, no ucrtbase, no shell32/advapi32/bcrypt).
- Public POSIX headers keep Linux constant values (AF_INET6=10, SOL_SOCKET=1, ...); `os/windows/net.c` translates at the boundary.
- `thread/` (futex S7 core) stays Linux-only; Windows gets `os/windows/pthread.c` + `os/windows/sync.c`.
- Bare-target lists and `arch/{riscv32,xtensa,aarch64_none}` are not touched.
- `goose build --target x86_64-windows` (driver PE support) is NOT in S8.
- Windows-excluded ok-lines (`POSIX_SYMBOLS_WINDOWS_EXCLUDED`, ~23 lines: all signals, getentropy, getppid, fork/exec group, system/popen, all termios, openat, readlink, sem cross process, ppoll eintr, ppoll sigmask) never print on the windows target; the exact list is pinned in Task 2.
- Reports go to `.superpowers/sdd/<libgs_c-s8-windows-dir>/task-N-report.md` (ledger dir created in Task 2).

## Review Focus

1. **fd-table lifetime**: an fd closed by `close(fd)` must not be reused by `socket()` mid-test; the fd table must be protected against concurrent `pthread` close/open (the S7 `flockfile`-style lock or a dedicated one). Test: Task 3's fd stress step.
2. **PE-TLS without emutls**: `__thread int` must compile without `__emutls_get_address` (grep the object with `nm`), TLS directory present in the PE, two threads see distinct `errno` addresses. Test: Task 1 spike + Task 2 check.py assert.
3. **WSAStartup laziness**: no WSAStartup call before the first socket API; `WSACleanup` never called in the fixture lifetime. Test: Task 7 strace/Wine-trace or code review anchor.
4. **Wide-string conversion**: UTF-8 filenames with Cyrillic must round-trip through `MultiByteToWideChar(CP_UTF8)` without mojibake. Test: Task 4's non-ASCII filename test.
5. **`sem_getvalue` named deviation**: returns -1/EINVAL for named semaphores; unnamed returns the real value. Test: Task 7's sync2 lines.

---

### Task 1: Spike - mingw toolchain, PE probe, DLL linking, Wine, TLS

**Files:**
- Create: `.superpowers/sdd/2026-12-08-libgs_c-s8-windows/task-1-report.md` (no repo change)

**Interfaces:**
- Produces: verified mingw toolchain install, direct-DLL link command line, PE-TLS model confirmation, Wine/interop run recipes, and the `GS_WIN_DLL_DIR` source path that Tasks 2-7 cite.

- [ ] **Step 1: Install.** `sudo apt install -y gcc-mingw-w64-x86-64`; record `x86_64-w64-mingw32-gcc --version` and binutils version in the report.
- [ ] **Step 2: PE probe.** In `/tmp/opencode/s8spike`: freestanding PE with `_start` (win64: reserve shadow space via `sub rsp,32` before any call, `and rsp,-16` alignment discipline), calling `ExitProcess` from kernel32 - linked with `-nostdlib -Wl,-e,_start -Wl,--subsystem,console /usr/lib/wine/x86_64-windows/kernel32.dll` (or the actual Wine DLL path; record it as `GS_WIN_DLL_DIR`). Verify: `file` reports PE32+ console; runs under `wine`; import table via `objdump -x` lists only kernel32.
- [ ] **Step 3: Interop.** Copy the exe through `wslpath -w` and run via `cmd.exe /c` from the repo - record the exact command line that works and its output.
- [ ] **Step 4: PE-TLS probe.** `__thread int` in a freestanding mingw compile: confirm no `__emutls_get_address` in `nm` output (add `-mno-tls-direct-seg-refs` if needed - record which), TLS directory visible via `objdump -x`, two threads (Windows `CreateThread`) see distinct addresses.
- [ ] **Step 5: Report.** `task-1-report.md`: toolchain versions, working link command line, DLL source path (`GS_WIN_DLL_DIR` default), TLS model confirmation, interop recipe, any deviations. No commit.

### Task 2: Target table, crt0, argv, hello under Wine

**Files:**
- Modify: `src/targets.json` (new target `x86_64-windows`, new field `import_dlls: ["kernel32.dll", "ws2_32.dll"]`, `import_dlls_dir_env: "GS_WIN_DLL_DIR"`), regenerated views (`src/targets.h`, `cmake/targets.cmake`, `test/freestanding/targets.py`)
- Create: `src/libgs_c/arch/x86_64_windows/crt0.S`, `src/libgs_c/arch/x86_64_windows/argv.c`
- Create: `src/libgs_c/include/win/win_base.h` (types, prototypes for kernel32 functions used so far)
- Modify: `scripts/gen_targets.py` (new fields pass-through), `test/freestanding/targets_test.py` (six targets), `test/freestanding/check.py` + `test/freestanding/run.py` (windows runner: wine command, PE checks instead of ELF checks, `POSIX_SYMBOLS_WINDOWS_EXCLUDED` empty placeholder), CMake wiring for the new arch dir
- Test: `test/freestanding/t_hello.goose` is Linux-only; windows fixture list starts with a C fixture `t_hello` compiled by run.py directly (no driver) - Task 2 prints `ok windows: hello`

**Interfaces:**
- Consumes: Task 1 recipes.
- Produces: target `x86_64-windows` with `default_cc x86_64-w64-mingw32-gcc`, `import_dlls`, runner `wine`; `check.py --target x86_64-windows` gate shape (PE checks + ok-line set comparison); `t_hello` green under Wine and via interop (manual note).

- [ ] **Step 1: Target table.** Add `x86_64-windows` (`arch: x86_64`, `os: windows`, `default_cc: x86_64-w64-mingw32-gcc`, `import_dlls`, `crt0_src: arch/x86_64_windows/crt0.S`, `lib_sources` starting with the windows glue); regenerate views; `targets_test.py` extended to six targets (RED first).
- [ ] **Step 2: crt0.S + argv.c.** `_start`: align stack, call `gs_windows_argv_get` (parser per design 4.2, UTF-16 -> UTF-8), call `main(argc, argv)`, `exit(ret)`. Shadowspace discipline per Task 1.
- [ ] **Step 3: Runner.** `run.py --target x86_64-windows` compiles with mingw (link line from Task 1 with `GS_WIN_DLL_DIR`) and executes under `wine`; `check.py --target x86_64-windows` performs PE checks (file type, import table only kernel32/ws2_32, no export, subsystem console, TLS directory present) and the ok-line set comparison against `POSIX_SYMBOLS_WINDOWS` (= full minus `POSIX_SYMBOLS_WINDOWS_EXCLUDED`, pinned empty in this task).
- [ ] **Step 4: t_hello.** C fixture printing `ok windows: hello` - green under Wine; interop run recorded manually in the report.
- [ ] **Step 5: Gates.** All Linux gates unchanged (x86 135, aarch64 135, bare 6, targets_test six targets, gen --check, discover, harness); `git diff --check`.
- [ ] **Step 6: Commit.** `libc: add the x86_64-windows pe target`.

### Task 3: fd table + memory (VirtualAlloc)

**Files:**
- Create: `src/libgs_c/os/windows/fd.c`, `src/libgs_c/os/windows/mman.c`
- Modify: `src/libgs_c/core/malloc.c` (gs_os_alloc/gs_os_free windows branch or separate `os/windows/alloc.c` - implementer's choice, documented), `src/libgs_c/core/errno.c`-style errno glue if needed, fixture `t_mem` windows path
- Test: `t_mem` windows variant: malloc/calloc/realloc/free + aligned_alloc + fd-stress (open/close churn)

**Interfaces:**
- Consumes: Task 2 target/runner; Task 1 DLL linking recipe.
- Produces: `gs_os_alloc/gs_os_free` (VirtualAlloc-backed), fd table API `gs_win_fd_alloc_handle/gs_win_fd_get/gs_win_fd_close` (int fd -> HANDLE, kind), used by every later task.

- [ ] **Step 1: RED.** `t_mem` windows run FAILs (missing malloc backend).
- [ ] **Step 2: mman.** VirtualAlloc reserve+commit 64 MiB chunks like the Linux `gs_os_alloc`; VirtualFree on free; document granularity.
- [ ] **Step 3: fd table.** `os/windows/fd.c`: int fd -> {HANDLE, kind (file/socket/std), flags} with a lock; std fds 0/1/2 from GetStdHandle.
- [ ] **Step 4: fd stress.** `t_mem` grows a `ok windows: fd churn` line: 200 open/close cycles with concurrent thread doing get-lookup (no reuse collision).
- [ ] **Step 5: Gates.** x86/aarch64 unchanged; windows `t_mem` PASS under Wine; commit `libc: add the windows fd table and allocator`.

### Task 4: stdio and files (W-API, UTF conversion)

**Files:**
- Create: `src/libgs_c/os/windows/file.c`, `src/libgs_c/os/windows/conv.c`, `src/libgs_c/include/win/win_conv.h` (declared Task 2)
- Modify: `src/libgs_c/include/stdio.h` windows branch hooks, fixture `t_stdio`/`t_file` windows expected lines
- Test: `t_stdio`/`t_file` windows runs, non-ASCII filename round-trip

**Interfaces:**
- Consumes: Task 3 fd table; Task 2 runner.
- Produces: stdio/file functions operating through the fd table; `gs_win_utf8_to_utf16/gs_win_utf16_to_utf8` converters.

- [ ] **Step 1: RED.** `t_stdio` windows run FAILs (undefined printf sink glue).
- [ ] **Step 2: conv.c.** UTF-8 <-> UTF-16 via MultiByteToWideChar/WideCharToMultiByte (CP_UTF8); unit cases in the fixture (Cyrillic string round-trip - Review Focus 4).
- [ ] **Step 3: file glue.** GetStdHandle for std fds; CreateFileW mapping from O_* flags; ReadFile/WriteFile/SetFilePointer/CloseHandle through the fd table; `fopen/fdopen/fclose/fread/fwrite/fflush/ferror` reuse `stdio/file.c` logic via the gs_os_* hooks.
- [ ] **Step 4: Non-ASCII test.** `ok windows: unicode path` - a file with a Cyrillic name, write/read/remove round-trip.
- [ ] **Step 5: Gates + commit.** Both windows runs green; Linux gates unchanged; `libc: add the windows stdio and file layer`.

### Task 5: Time

**Files:**
- Create: `src/libgs_c/os/windows/time.c`
- Modify: fixture `t_time` windows expected lines
- Test: `t_time` windows runs

**Interfaces:**
- Produces: `clock_gettime(CLOCK_MONOTONIC/CLOCK_REALTIME)`, `nanosleep`, `time`.

- [ ] **Step 1: RED.** `t_time` windows run FAILs.
- [ ] **Step 2: Implement.** QPC/Frequency for MONOTONIC (integer 100ns math, no float); GetSystemTimePreciseAsFileTime for REALTIME (FILETIME epoch shift 11644473600e9); nanosleep via Sleep(ms) - documented ms granularity; `time` via realtime.
- [ ] **Step 3: Gates + commit.** `t_time` windows PASS (monotonic monotonicity check: two reads ordered; realtime within tolerance of `date`); `libc: add the windows time layer`.

### Task 6: Threads, TLS in practice, sync primitives

**Files:**
- Create: `src/libgs_c/os/windows/pthread.c`, `src/libgs_c/os/windows/sync.c`, `src/libgs_c/os/windows/sem.c`
- Modify: `src/libgs_c/include/pthread.h`/`semaphore.h` windows guards if needed, fixtures `t_thread`/`t_sync` windows expected lines
- Test: `t_thread`/`t_sync` windows runs

**Interfaces:**
- Consumes: Task 3 fd table (not needed here), Task 2 TLS model (gs_tcb as __thread), Task 1 CreateThread recipe.
- Produces: `pthread_create/join/detach/self/equal/exit`, `mutex_*` (SRWLock), `cond_*` (SleepConditionVariableSRW, condattr_setclock CLOCK_MONOTONIC only), `once`, `key_*` (gs_tcb.key[]), `sem_*` unnamed (SRW+CV counting) and named (CreateSemaphoreW/OpenSemaphoreW; sem_getvalue named -> -1/EINVAL per design 4.14), `pthread_rwlock_*` (SRWLock), `pthread_barrier_*` (own counter + SleepConditionVariableSRW).

- [ ] **Step 1: RED.** `t_thread` windows run FAILs to link.
- [ ] **Step 2: pthread.c.** CreateThread(dwStackSize from attr), join via WaitForSingleObject+CloseHandle, pthread_self = pseudo-handleGetCurrentThread? No - store the thread id; detach = CloseHandle; pthread_exit = ExitThread; mutex = SRWLOCK; cond = SleepConditionVariableSRW (ms granularity documented); once/key_* per S7 semantics on gs_tcb.
- [ ] **Step 3: sync.c + sem.c.** rwlock = SRWLock (writer preference inherent), barrier = counter + SleepConditionVariableSRW, sem unnamed = counting SRW+CV; sem named = CreateSemaphoreW/OpenSemaphoreW, sem_getvalue named -> -1/EINVAL (documented deviation).
- [ ] **Step 4: Gates + commit.** `t_thread`/`t_sync` windows PASS; `libc: add the windows threads and sync layer`.

### Task 7: Sockets (ws2_32)

**Files:**
- Create: `src/libgs_c/os/windows/net.c`, `src/libgs_c/include/win/win_sock.h` (constants, WSA structures)
- Modify: fixture `t_net` windows expected lines, check.py net lines window-set membership
- Test: `t_net` windows runs (loopback TCP/UDP)

**Interfaces:**
- Consumes: Task 3 fd table (SOCKET entries), Task 2 runner.
- Produces: `socket/bind/listen/accept/connect/shutdown/getsockname/getpeername/setsockopt/getsockopt/send/recv/sendto/recvfrom/poll` + `getaddrinfo/freeaddrinfo` (ws2_32), constants translated per design 4.11, WSAStartup lazy once.

- [ ] **Step 1: RED.** `t_net` windows run FAILs to link.
- [ ] **Step 2: Implement.** Boundary translation tables (design 4.11); WSAStartup lazy once (design 4.8); closesocket not close; WSAGetLastError -> E* mapping; poll via WSAPoll.
- [ ] **Step 3: GREEN tests.** `socketpair` via loopback TCP pair, `udp sendto recvfrom`, `tcp loopback`, `poll`, `inet_pton_ntop` - the windows subset of the S7 net lines (the full-only Linux lines excluded per the Task 2 list).
- [ ] **Step 4: Gates + commit.** `t_net` windows PASS; `libc: add the windows socket layer`.

### Task 8: Docs and final regression

**Files:**
- Modify: `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`, `docs/design/freestanding_libgs_c.md` (S8 stage row), `docs/design/freestanding_libgs_c_s8_windows.md` (status -> done)

**Interfaces:**
- Consumes: all previous tasks; final gate results recorded in the task reports.

- [ ] **Step 1: Docs.** Windows target, Wine gate, interop control, excluded lines, deviations (sem_getvalue named, nanosleep ms granularity, no signals).
- [ ] **Step 2: Final gates.** Sequential: build; x86 135; aarch64 135; aarch64-none 6; esp32 6; riscv32 7; `check.py --target x86_64-windows` (windows count recorded); targets_test (six targets); gen --check; discover; harness; `git diff --check`.
- [ ] **Step 3: Interop control.** The hello exe and the selftest exe run through `cmd.exe /c` on the real Windows; outputs match Wine; recorded in the report.
- [ ] **Step 4: Commit.** `docs: record the s8 windows layer`.

## Self-review notes

- Spec coverage: every design section-3 group maps to Task 3 (fd/mman), 4 (stdio/files/conv), 5 (time), 6 (threads/sync/sem), 7 (sockets); target/table/runner is Task 2; docs and the interop control are Task 8.
- The windows ok-line exclusion list is pinned in Task 2 (empty placeholder mechanism) and finalized in Task 8 docs; every owning task adds only its own lines.
- `fork`/`exec`/`waitpid`/`system`/`popen` are absent on the windows target by design (no N/A lines - the lines do not exist in the windows expected set at all; only implemented symbols print).
- Names used across tasks (`gs_windows_argv_get`, `gs_win_fd_*`, `GS_WIN_DLL_DIR`, `GS_LIBC_S7_DNS`-style opt-in not needed - no DNS opt-in on windows: getaddrinfo via ws2_32 works out of the box) are each defined once.
