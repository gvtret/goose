# libgs_c S7 POSIX Completion Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Close the deferred POSIX surface (sockets, poll/select, processes, terminal, semaphores, rwlocks, barriers, atexit, `%n`) for both Linux targets of `libgs_c`.

**Architecture:** New code lives in `src/libgs_c/os/linux/` (syscall wrappers), `src/libgs_c/thread/` (futex sync), `src/libgs_c/core/` (atexit), `src/libgs_c/stdio/` (`%n`) and new headers under `src/libgs_c/include/`; bare-target source lists are untouched. Acceptance extends `posix_selftest` groups and `check.py` (`POSIX_SYMBOLS` with separate chroot/full sets).

**Tech Stack:** Freestanding C11 + GNU as (per-arch fork trampolines), Linux syscalls only (`__gs_syscall6`), futex2-style `SYS_futex`; gates run natively (x86-64) and under `qemu-aarch64`.

**Spec:** `docs/design/freestanding_libgs_c_s7_posix.md` (approved; section 4 decisions are binding).

## Global Constraints

- ASCII + Cyrillic only in all files; no special symbols.
- One commit per task; subject <= 72 chars, body <= 2 sentences; format `libc: ...` / `docs: ...`.
- No push, no merge, no PR.
- No third-party code is vendored in S7 (no musl changes; `locale`/`dlopen`/`aio` stay out).
- New library code only under `src/libgs_c/{os/linux,thread,core,stdio,include,arch}`; bare target lists (`GS_TARGET_AARCH64_NONE_LIB_SOURCES`, `GS_TARGET_RISCV32_NONE_LIB_SOURCES`, `GS_TARGET_ESP32_NONE_LIB_SOURCES`) and `arch/{riscv32,xtensa}` are not touched.
- Every task's gates: x86-64 native and aarch64-linux under `qemu-aarch64` must pass; `source ~/esp-idf/export.sh` is required for the riscv32 gate only.
- Every blocking call returns `EINTR` to the caller (no libc retry), except the sem acquisition-after-wakeup rule (design 4.11).
- Reports go to `.superpowers/sdd/2026-12-01-libgs_c-s7-posix/task-N-report.md`.

## Review Focus

1. **EINTR swallowed by a retry loop** - a person pressing Ctrl-C during `poll`/`accept`/`sem_wait` must see `EINTR`, not a silent resume. Test: signal-self during a blocking `ppoll` and assert `EINTR` (Task 3, step "EINTR probe").
2. **fork inside a threaded/multi-fd program losing state** - after `fork`, the child must still write to inherited fds and must not double-run atexit handlers. Test: fork in Task 5's group, child `_exit`s, parent's `atexit` count unchanged (Task 7 test covers the handler side).
3. **Resolver reading real `/etc` files in tests** - the gate must stay hermetic: `GS_LIBC_HOSTS_FILE`/`GS_LIBC_RESOLV_FILE` set by the test, never the host's files. Test: hosts lookup with a temp file (Task 4).
4. **`sem_unlink` while another process holds the semaphore** - POSIX requires the name disappear but the object live until the last `sem_close`. Test: fork, unlink in parent, child still posts (Task 7).
5. **`%n` miscounting under truncation** - `snprintf("abc%n", &n)` with a tiny buffer must report the bytes that fit, not the would-be length. Test: Task 7's format lines.

---

### Task 1: Spike - syscall numbers, fork shape, `%n` baseline

**Files:**
- Create: `.superpowers/sdd/2026-12-01-libgs_c-s7-posix/task-1-report.md` (no repo source change)

**Interfaces:**
- Produces: the verified syscall-number table and the fork-trampoline prototype that Tasks 3, 5 and 7 cite; the decision record for `%n` insertion point in `stdio/printf.c`.

- [ ] **Step 1: Number table.** From `/usr/include/x86_64-linux-gnu/asm/unistd_64.h` and `/usr/include/asm-generic/unistd.h` (aarch64), record per architecture: `socket, bind, listen, accept, connect, sendto, recvfrom, sendmsg, recvmsg, shutdown, getsockname, getpeername, socketpair, setsockopt, getsockopt`, `pipe, pipe2, wait4, clone, execve, dup2/dup3, futex, ppoll, pselect6, ioctl`. Do not assume the x86-64 numbers hold on aarch64 (asm-generic is a different numbering; e.g. futex is 202 on x86-64 and 98 on aarch64, and aarch64 has `dup3` but no `dup2`); confirm the socket family is direct syscalls there, no `socketcall`, and record any mismatch.
- [ ] **Step 2: fork prototype.** In `/tmp/opencode/s7spike`, build a freestanding probe: `arch/x86_64`-style asm trampoline calling `clone(SIGCHLD, 0)` and returning twice (child path calls a C hook then returns 0); compile with `gcc -nostdlib`, run natively, verify parent gets pid, child gets 0, child can `_exit(7)`, parent `wait4` sees status 0x700. Repeat the argument-order check for aarch64 under `qemu-aarch64` with `aarch64-linux-gnu-gcc`.
- [ ] **Step 3: `%n` baseline.** Confirm `stdio/printf.c` has no `%n` today and note the exact function and line where conversions are dispatched (grep `case`), so Task 7 names the insertion point.
- [ ] **Step 4: Report.** Write `task-1-report.md`: the table, the trampoline shape, the `printf.c` anchor, and any mismatch with the design's assumptions. No commit.

### Task 2: Headers, `POSIX_SYMBOLS` skeleton, selftest groups

**Files:**
- Create: `src/libgs_c/include/sys/socket.h`, `src/libgs_c/include/sys/un.h`, `src/libgs_c/include/netinet/in.h`, `src/libgs_c/include/netdb.h`, `src/libgs_c/include/poll.h`, `src/libgs_c/include/sys/select.h`, `src/libgs_c/include/sys/wait.h`, `src/libgs_c/include/termios.h`, `src/libgs_c/include/semaphore.h`
- Modify: `src/libgs_c/include/unistd.h` (add `fork, execv, execve, execl, execvp, pipe, isatty` declarations if absent), `src/libgs_c/include/stdio.h` (`popen, pclose`), `src/libgs_c/include/stdlib.h` (`atexit, system`), `test/freestanding/check.py` (`POSIX_SYMBOLS`, chroot/full sets), `test/freestanding/posix_selftest.c` (new groups printing the lines below)
- Modify: `src/libgs_c/CMakeLists.txt` - only if a new source file needs wiring (none yet; Task 3 wires its own)

**Interfaces:**
- Produces: the exact ok-lines every later task must print (listed below); the two expected sets in `check.py` (`POSIX_SYMBOLS` = full, `POSIX_SYMBOLS_CHROOT` = full minus system/popen/DNS/sem_open lines); `SA_RESTART`-free contract untouched.

Ok-lines (group -> lines):
- `net`: `ok net: socketpair`, `ok net: udp sendto recvfrom`, `ok net: tcp loopback`, `ok net: setsockopt getsockopt`, `ok net: poll`, `ok net: select`, `ok net: inet_pton_ntop`, `ok net: getaddrinfo numeric`, `ok net: getaddrinfo hosts`, `ok net: getnameinfo numeric`, `ok net: dns optional`
- `process`: `ok process: fork wait`, `ok process: fork exit code`, `ok process: exec self`, `ok process: execvp enoent`, `ok process: pipe`, `ok process: dup2`, `ok process: system`, `ok process: popen`
- `termios`: `ok termios: isatty`, `ok termios: tcgetattr enotty`, `ok termios: cfmakeraw`
- `sync2`: `ok sync2: sem init post wait`, `ok sync2: sem trywait`, `ok sync2: sem timedwait timeout`, `ok sync2: sem open close unlink`, `ok sync2: sem cross process`, `ok sync2: rwlock`, `ok sync2: barrier`, `ok sync2: atexit`
- `format`: `ok format: %n`, `ok format: %hn`, `ok format: %hhn`, `ok format: %n snprintf truncation`

Chroot/full split: `system`, `popen`, `sem open close unlink` and `dns optional` lines exist only in the full set; every other line is mandatory in both runs.

- [ ] **Step 1: RED.** Add the groups to `POSIX_SYMBOLS` (full set) and `POSIX_SYMBOLS_CHROOT`; add `#ifdef`-free stub groups to `posix_selftest.c` that print nothing yet. Run `python3 test/freestanding/check.py --exe build/goose`; expected FAIL naming the first missing ok-line.
- [ ] **Step 2: check.py dual sets.** Restructure the selftest comparison so the chroot run compares against `POSIX_SYMBOLS_CHROOT` and a new non-chroot run (built via `run.py --exe`, executed directly, no chroot) compares against `POSIX_SYMBOLS` in full. The non-chroot run is a new mandatory gate step; chroot stays byte-exact.
- [ ] **Step 3: Headers.** Write the nine headers: constants (`AF_*, SOCK_*, MSG_*, SOL_*, SO_*`, `shut_rd/wr/rdwr`), structs (`sockaddr`, `sockaddr_in{,6}`, `sockaddr_un`, `in_addr`, `in6_addr`, `pollfd`, `fd_set` with `FD_SETSIZE 1024`, `timeval`, `timespec`, `winsize`, `termios` matching kernel `struct termios`, `sem_t` as `struct { unsigned long sem[4]; }` opaque), prototypes per design section 3, `EAI_*`/`AI_*`/`NI_*` constants in `netdb.h`.
- [ ] **Step 4: Build.** `cmake --build build -j8` must stay green (headers only, no new sources yet).
- [ ] **Step 5: Commit.** `libc: add the s7 posix headers and selftest skeleton`.

### Task 3: Sockets and multiplexing

**Files:**
- Create: `src/libgs_c/os/linux/net.c`
- Modify: `src/libgs_c/CMakeLists.txt` (wire `os/linux/net.c` into the host and aarch64-linux stage lists, following how `os/linux/file.c` is wired)
- Test: `test/freestanding/posix_selftest.c` (`net` group except `getaddrinfo`/`getnameinfo`/`dns` lines, which Task 4 fills)

**Interfaces:**
- Consumes: `__gs_syscall6` (`os/linux/syscalls.c`), headers from Task 2.
- Produces: POSIX functions `socket socketpair bind listen accept connect shutdown getsockname getpeername setsockopt getsockopt send recv sendto recvfrom sendmsg recvmsg poll ppoll select pselect htons htonl ntohs ntohl inet_pton inet_ntop` with signatures from the headers; `errno` set on failure, `-1` return.

- [ ] **Step 1: RED.** Implement the `net` group's first test (`ok net: socketpair`) in `posix_selftest.c`; run `check.py --exe build/goose`; expected FAIL (undefined `socketpair`).
- [ ] **Step 2: Implement.** Thin wrappers over the Task 1 numbers; `accept` without `sockaddr` passthrough param may pass NULL; `select` builds its own `fd_set` copy semantics over `pselect6` with a NULL sigmask; `FD_*` macros in `sys/select.h`.
- [ ] **Step 3: GREEN tests.** Add and pass: `socketpair`, `udp sendto recvfrom` (loopback, unbound ephemeral), `tcp loopback` (listen/accept/connect/echo/close), `setsockopt getsockopt` (`SO_REUSEADDR` round-trip), `poll` (POLLOUT on a connected socket, POLLIN on a pipe... pipe is Task 5 - use a socketpair), `select` (writable fd), `inet_pton_ntop` (v4 and v6 round-trips, invalid inputs fail).
- [ ] **Step 4: EINTR probe.** Install a SIGWINCH-free self-signal (`raise(SIGALRM)` after `ualarm(50000, 0)` or a signal via `sigaction`+`kill`), block in `ppoll` on a socketpair with no data, assert `EINTR` (not a retry).
- [ ] **Step 5: Gates.** `check.py --exe build/goose` (x86, new expected count recorded in the report) and `check.py --target aarch64-linux --exe build/goose` both PASS.
- [ ] **Step 6: Commit.** `libc: add the posix socket layer`.

### Task 4: getaddrinfo, getnameinfo, resolver

**Files:**
- Create: `src/libgs_c/os/linux/resolver.c`
- Modify: `src/libgs_c/CMakeLists.txt` (wire the new source), `test/freestanding/posix_selftest.c` (`getaddrinfo numeric`, `getaddrinfo hosts`, `getnameinfo numeric`, `dns optional` lines)

**Interfaces:**
- Consumes: Task 3 sockets (UDP socket for DNS), Task 2 `netdb.h`.
- Produces: `getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)`, `freeaddrinfo(struct addrinfo *)`, `getnameinfo(...)` per `netdb.h`; `struct addrinfo` own layout (`ai_flags, ai_family, ai_socktype, ai_protocol, ai_addrlen, ai_addr, ai_canonname, ai_next`).

- [ ] **Step 1: RED.** `getaddrinfo numeric` test: `getaddrinfo("127.0.0.1", "80", hints(AI_NUMERICHOST), &res)` returns 0, `res->ai_addr` is the right `sockaddr_in`; expected FAIL (undefined symbol).
- [ ] **Step 2: Implement.** Per design 4.1: numeric -> `GS_LIBC_HOSTS_FILE` (or `/etc/hosts`) -> DNS over UDP with `GS_LIBC_RESOLV_FILE` (or `/etc/resolv.conf`); service is `strtoul`-only, non-numeric -> `EAI_SERVICE`; `AI_ADDRCONFIG` probes `socket(AF_INET6)`/`socket(AF_INET)`; CNAME chase limit 8; `getnameinfo` numeric only, `NI_NAMEREQD` without name -> `EAI_NONAME`.
- [ ] **Step 3: GREEN tests.** `getaddrinfo hosts`: write a temp hosts file (cwd), point `GS_LIBC_HOSTS_FILE` at it, resolve a made-up name to the pinned address, then `unsetenv` restores the default path behavior (the lookup fails with `EAI_NONAME` against the missing `/etc/hosts` of the chroot - allowed failure there). `getnameinfo numeric`: v4 and v6 strings. `dns optional`: only when `GS_LIBC_RESOLV_FILE` points at a real resolv.conf and the network is up; the test prints its line only in the full run.
- [ ] **Step 4: Hermeticity check.** Run the chroot gate and confirm no read of the host's `/etc/hosts`/`/etc/resolv.conf` happens (the chroot has no `/etc`; the gate passing is the evidence).
- [ ] **Step 5: Gates + commit.** Both arch gates PASS; `libc: add getaddrinfo and the resolver`.

### Task 5: Processes - fork, exec, wait, pipe, system, popen

**Files:**
- Create: `src/libgs_c/arch/x86_64/fork.S`, `src/libgs_c/arch/aarch64/fork.S`, `src/libgs_c/os/linux/process.c`
- Modify: `src/libgs_c/CMakeLists.txt` (wire the two `.S` and the `.c`), `test/freestanding/posix_selftest.c` (`process` group)

**Interfaces:**
- Consumes: Task 1 trampoline shape; `__gs_syscall6`; Task 2 `sys/wait.h`.
- Produces: `pid_t fork(void)` (twice-returning trampoline `__gs_fork` + C hook `__gs_fork_child(void)`), `int execv/execl/execvp/execve(...)`, `pid_t waitpid(pid_t, int *, int)` and `wait(int *)`, `int pipe(int [2])` and `int pipe2(int [2], int)` via `pipe2`, `int dup2(int, int)`, `int system(const char *)`, `FILE *popen(const char *, const char *)`, `int pclose(FILE *)`.

- [ ] **Step 1: RED.** `ok process: fork wait` test fails to link (`undefined fork`).
- [ ] **Step 2: fork trampolines.** Per Task 1 shape: `fork.S` for each arch (x86-64: `mov $56, %eax; mov $SIGCHLD, %edi; xor %esi,%esi; xor %edx,%edx; syscall`, child jumps to `__gs_fork_child` and returns 0; aarch64: `fn`/`stack` argument order per S4), `__gs_fork_child` in `process.c` (returns 0; clears the deferred-free list counters inherited from the parent per design 4.8 note in the base design).
- [ ] **Step 3: exec family.** `execve` wrapper; `execv/execl` build argv; `execvp` walks `PATH`, remembers `EACCES`, returns -1 with it; on failure inside a forked child the selftest calls `_exit(127)`.
- [ ] **Step 4: wait/pipe/dup2.** `wait4`-based `waitpid` with `WNOHANG`; status macros in `sys/wait.h`; `pipe2` wrapper; `dup2` via `SYS_dup2` on x86-64 and `SYS_dup3(newfd, oldfd-1...)`-equivalent `dup3(oldfd, newfd, 0)` on aarch64 (no `dup2` syscall there) - the wrapper keeps the POSIX `dup2(oldfd, newfd)` signature.
- [ ] **Step 5: system/popen.** `/bin/sh -c` via fork+exec; `pipe2(O_CLOEXEC)` for popen; `pclose` = `waitpid` + `fclose`; `system` returns 127 when `/bin/sh` is missing.
- [ ] **Step 6: GREEN tests.** `fork wait`, `fork exit code` (child `_exit(42)`, parent checks `WEXITSTATUS`), `exec self` (`execve(argv[0], ...)` with `--selftest-child`, per design 4.12), `execvp enoent` (`EACCES`/`ENOENT` contract), `pipe` (write/read across fork), `dup2` (redirect fd 1 to a file, write, restore), `system` and `popen` (non-chroot set only).
- [ ] **Step 7: Gates + commit.** Both arch gates PASS including the chroot run (no `/bin/sh` dependency); `libc: add fork exec and wait`.

### Task 6: Terminal - termios, isatty

**Files:**
- Create: `src/libgs_c/os/linux/termios.c`
- Modify: `src/libgs_c/CMakeLists.txt`, `test/freestanding/posix_selftest.c` (`termios` group)

**Interfaces:**
- Consumes: `SYS_ioctl` (`TCGETS 0x5401`, `TCSETS 0x5402`, `TCSETSW 0x5403`, `TCSETSF 0x5404`, `TCSBRK 0x5405`, `TCXONC 0x5406`, `TCFLSH 0x5407`, `TIOCGWINSZ 0x5413`); Task 2 `termios.h` (kernel `struct termios` layout: 4x `tcflag_t`, `cc_t c_cc[NCCS]`, `speed_t`).
- Produces: `tcgetattr tcsetattr tcsendbreak tcdrain tcflush tcflow isatty cfmakeraw cfgetispeed cfsetispeed cfgetospeed cfsetospeed tcgetattr`-style speed helpers.

- [ ] **Step 1: RED.** `ok termios: isatty` fails to link.
- [ ] **Step 2: Implement.** `isatty` = `ioctl(fd, TCGETS)` succeeds; `cfmakeraw` is a pure function on the struct; speeds are the `CBAUD` field encoding.
- [ ] **Step 3: GREEN tests.** `isatty` on a pipe fd returns 0; on fd 0 returns whatever the harness gives (do not assert); `tcgetattr enotty` asserts `ENOTTY` on a socketpair fd; `cfmakeraw` mutates a struct deterministically (assert specific flags cleared/set).
- [ ] **Step 4: Gates + commit.** Both arch gates PASS; `libc: add termios and isatty`.

### Task 7: Semaphores, rwlocks, barriers, atexit, %n

**Files:**
- Create: `src/libgs_c/os/linux/sem.c`
- Modify: `src/libgs_c/thread/sync.c` (rwlock, barrier), `src/libgs_c/core/start.c` (atexit registration + exit path), `src/libgs_c/stdio/printf.c` (`%n/%hn/%hhn` at the Task 1 anchor), `src/libgs_c/include/semaphore.h` (final `sem_t` layout), `test/freestanding/posix_selftest.c` (`sync2`, `format` groups)

**Interfaces:**
- Consumes: `SYS_futex` (`FUTEX_WAIT 0, FUTEX_WAKE 1, FUTEX_WAIT_BITSET 9, FUTEX_CLOCK_REALTIME 256`), the existing mutex/cond futex idioms in `thread/sync.c`, the `exit` path in `core/start.c`, the Task 1 printf anchor.
- Produces: `sem_init sem_destroy sem_wait sem_trywait sem_timedwait sem_post sem_getvalue sem_open sem_close sem_unlink` (layout `refcount,value,waiters` per design 4.6), `pthread_rwlock_*` (writer-preference), `pthread_barrier_*`, `atexit`, `%n` conversions.

- [ ] **Step 1: RED.** `ok sync2: sem init post wait` fails to link (`undefined sem_init`).
- [ ] **Step 2: Unnamed semaphores.** futex word layout; `sem_trywait` CAS; `sem_timedwait` on `FUTEX_WAIT_BITSET|FUTEX_CLOCK_REALTIME`; post-signal acquisition returns success, not `EINTR` (design 4.11).
- [ ] **Step 3: Named semaphores.** `/dev/shm/sem.<name>`, `MAP_SHARED`, refcount in the mapped header, deferred unlink; all four lines (`open close unlink`, `cross process` via fork) skip silently when `/dev/shm` is unavailable.
- [ ] **Step 4: rwlock + barrier.** futex state machines in `thread/sync.c`; writer-preference documented in a comment and pinned by the test (pending writer blocks new readers).
- [ ] **Step 5: atexit.** Registration array `{fn, arg}` x32 + overflow list; `exit` runs LIFO before stdio flush; the test registers three handlers and asserts reverse order into a file.
- [ ] **Step 6: %n.** `%n/%hn/%hhn` store the running output count with the given width; `snprintf` truncation counts bytes that fit (Review Focus 5 test).
- [ ] **Step 7: Gates + commit.** Both arch gates PASS; `libc: add semaphores rwlocks and atexit`.

### Task 8: Docs and final regression

**Files:**
- Modify: `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`, `docs/design/freestanding_libgs_c.md` (stage table row S7 + section 6 "deferred" list shrinks to locale/dlopen/aio), `docs/design/freestanding_libgs_c_s7_posix.md` (status -> done)

**Interfaces:**
- Consumes: all previous tasks; the final PASS counts recorded in each task report.

- [ ] **Step 1: Docs.** Name the new surfaces, the resolver policy, the chroot/full expected-set split, and the still-deferred list (`locale`, `dlopen`, `aio`).
- [ ] **Step 2: Final gates.** `cmake --build build -j8`; `check.py --exe build/goose`; `check.py --target aarch64-linux --exe build/goose`; `check.py --target aarch64-none` (6 PASS); `check.py --target esp32-none` (6 PASS); `check.py --target riscv32-none` (7 PASS, ESP-IDF sourced); `targets_test.py` + `--check-git`; `gen_targets.py --check`; `libc_discover_test.py`; `harness_target_test.py`; `git diff --check`. Record the new PASS count (it grows from 134).
- [ ] **Step 3: Commit.** `docs: record the s7 posix surface`.

## Self-review notes

- Spec coverage: every design section-3 group maps to Task 3 (sockets/mux), 4 (resolver), 5 (processes), 6 (termios), 7 (sem/rwlock/barrier/atexit/%n); acceptance changes live in Tasks 2-7 and Task 8 docs.
- The exact PASS number is deliberately not fixed in the plan; each task records its count and Task 8 pins the final one (design section 5 allows this).
- All names referenced across tasks (`__gs_fork`, `__gs_fork_child`, ok-lines, `GS_LIBC_HOSTS_FILE`) are defined once, in Task 2 or the task that owns them.
