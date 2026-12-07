# libgs_c S7 POSIX Completion Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Close the deferred POSIX surface (sockets, poll/select, processes, terminal, semaphores, rwlocks, barriers, atexit, `%n`) for both Linux targets of `libgs_c`.

**Architecture:** New code lives in `src/libgs_c/os/linux/` (syscall wrappers), `src/libgs_c/thread/` (futex sync), `src/libgs_c/stdio/` (`%n`) and new headers under `src/libgs_c/include/`; bare-target source lists are untouched. Acceptance extends `posix_selftest` groups and `check.py` (`POSIX_SYMBOLS` full set, `POSIX_SYMBOLS_CHROOT` subset); each task adds only its own group's lines, so every task's gates are green at its commit.

**Tech Stack:** Freestanding C11 + GNU as (per-arch fork trampolines), Linux syscalls only (`__gs_syscall6`); gates run natively (x86-64) and under `qemu-aarch64`.

**Spec:** `docs/design/freestanding_libgs_c_s7_posix.md` (approved; section 4 decisions are binding). Expert reviews folded in: `.superpowers/sdd/2026-12-01-libgs_c-s7-posix/design-expert-review.md`, `plan-expert-review.md`.

## Global Constraints

- ASCII + Cyrillic only in all files; no special symbols.
- One commit per task; subject <= 72 chars, body <= 2 sentences; format `libc: ...` / `docs: ...`.
- No push, no merge, no PR.
- No third-party code is vendored in S7; `locale`/`dlopen`/`aio` stay out.
- New library code only under `src/libgs_c/{os/linux,thread,core,stdio,include,arch}`; bare target lists (`GS_TARGET_AARCH64_NONE_LIB_SOURCES`, `GS_TARGET_RISCV32_NONE_LIB_SOURCES`, `GS_TARGET_ESP32_NONE_LIB_SOURCES`) and `arch/{riscv32,xtensa}` are not touched.
- A task's gates are both Linux `check.py` runs (x86-64 native, aarch64-linux under `qemu-aarch64`) and must be green at that task's commit; the bare gates (aarch64-none, riscv32, esp32) run once in Task 8 (`source ~/esp-idf/export.sh` for riscv32).
- Every blocking call returns `EINTR` to the caller (no libc retry), except the sem acquisition-after-wakeup rule (design 4.11).
- Syscall-bound structs (`sockaddr*`, `pollfd`, `fd_set`, `termios`, `msghdr`/`iovec`) live in our headers but carry kernel-compatible layouts; verified by compile-time `offsetof`/`sizeof` asserts (Task 1 spike, Task 2 headers).
- Reports go to `.superpowers/sdd/2026-12-01-libgs_c-s7-posix/task-N-report.md`.

## Review Focus

1. **EINTR swallowed by a retry loop** - a person pressing Ctrl-C during `poll`/`accept`/`sem_wait` must see `EINTR`, not a silent resume. Test: helper thread raises SIGALRM during a blocking `ppoll`; assert `EINTR` (Task 3).
2. **fork in a threaded program** - the child must not run the parent's atexit handlers and must not signal wrong semantics. Test: SIGCHLD delivery check in the Task 1 spike; fork tests in Task 5.
3. **Resolver reading real `/etc` files in tests** - the gate must stay hermetic: `GS_LIBC_HOSTS_FILE`/`GS_LIBC_RESOLV_FILE` set by the test (the negative hosts test also points `GS_LIBC_RESOLV_FILE` at an empty temp file so no real DNS goes out). Test: Task 4.
4. **`sem_unlink` while another process holds the semaphore** - the name disappears, the object lives until the last `sem_close`. Test: fork + unlink + child posts (Task 7, full run only).
5. **`%n` miscounting under truncation** - `snprintf` with a tiny buffer must report the bytes that fit. Test: Task 7's format lines.

---

### Task 1: Spike - syscall numbers, fork shape, struct layouts, `%n` anchor

**Files:**
- Create: `.superpowers/sdd/2026-12-01-libgs_c-s7-posix/task-1-report.md` (no repo source change)

**Interfaces:**
- Produces: the verified per-arch syscall table, the fork-trampoline prototypes, the kernel-layout check list, and the `%n` insertion anchor that Tasks 3, 5, 7 cite.

- [ ] **Step 1: Number table.** From `/usr/include/x86_64-linux-gnu/asm/unistd_64.h` and `/usr/include/asm-generic/unistd.h`, record per architecture: socket family (direct syscalls on both; x86-64 41-55, aarch64 198-212), `pipe2` (293/59), `wait4` (61/260), `clone` (56/220), `execve` (59/221), `dup2` (33, x86-64 only; aarch64 has `dup3` 24), `futex` (202/98), `ppoll` (271/73), `pselect6` (270/72), `ioctl` (16/29). Record any mismatch with these values.
- [ ] **Step 2: fork prototypes.** In `/tmp/opencode/s7spike`: x86-64 trampoline (`clone(SIGCHLD,0)`, child path calls a C hook then returns 0) compiled `gcc -O2 -nostdlib -static`, run natively; aarch64 trampoline with the wire format `(flags, stack, parent_tidptr, tls, child_tidptr)` (x0=SIGCHLD, rest 0) compiled `aarch64-linux-gnu-gcc -O2 -nostdlib -static`, run under `qemu-aarch64`. Both must show: parent gets the child pid, child gets 0, child `_exit(7)` yields wait4 status 0x700, and a `sigaction`-installed SIGCHLD handler fires in the parent when the child exits (this pins the flags argument - a wrong-flags clone passes the wait tests but silently drops SIGCHLD).
- [ ] **Step 3: Struct layout checks.** Compile-time `offsetof`/`sizeof` probes for `sockaddr_in`, `sockaddr_in6`, `pollfd`, `termios` (kernel: 4x `tcflag_t`, `cc_t c_line`, `cc_t c_cc[19]`, no trailing speeds, sizeof == 36 on 64-bit), `msghdr`/`iovec` against the kernel UAPI (`asm-generic/termbits.h`, `ioctls.h`; `linux/socket.h`); record the constants.
- [ ] **Step 4: `%n` anchor.** Confirm `stdio/printf.c` has no `%n` today; record the conversion-dispatch function and line for Task 7.
- [ ] **Step 5: Report.** Write `task-1-report.md`. No commit.

### Task 2: Headers, dual expected sets, selftest group stubs

**Files:**
- Create: `src/libgs_c/include/sys/socket.h` (incl. kernel-layout `msghdr`), `src/libgs_c/include/sys/uio.h` (`iovec`), `src/libgs_c/include/sys/un.h`, `src/libgs_c/include/netinet/in.h`, `src/libgs_c/include/netdb.h`, `src/libgs_c/include/poll.h`, `src/libgs_c/include/sys/select.h`, `src/libgs_c/include/sys/wait.h`, `src/libgs_c/include/termios.h`
- Modify: `src/libgs_c/include/unistd.h` (`fork, execv, execve, execl, execvp, pipe, isatty` if absent), `src/libgs_c/include/stdio.h` (`popen, pclose`), `src/libgs_c/include/stdlib.h` (`atexit, system`), `test/freestanding/check.py` (dual expected sets), `test/freestanding/posix_selftest.c` (group stubs that print nothing yet)

**Interfaces:**
- Produces: the dual-set mechanism in `check.py`; the ok-line contract below; `sem_t` as an opaque placeholder `struct { unsigned long sem[4]; }` (Task 7 finalizes it with a pointer to shared words); `EAI_*`/`AI_*`/`NI_*` constants with the numeric values taken from `/usr/include/netdb.h` and pinned in the header comment.

Ok-line contract (group -> lines; the owning task adds its lines to both sets in the same commit):
- `net` (Task 3): `ok net: socketpair`, `ok net: udp sendto recvfrom`, `ok net: tcp loopback`, `ok net: setsockopt getsockopt`, `ok net: poll`, `ok net: select`, `ok net: inet_pton_ntop`, `ok net: getaddrinfo numeric`, `ok net: getaddrinfo hosts`, `ok net: getnameinfo numeric`, `ok net: ppoll eintr` (EINTR probe, both runs), `ok net: ppoll sigmask` (Task 3 fix round 1: pending blocked signal must not interrupt ppoll, sigsetsize sixth-argument path)
- `net` (Task 4): `ok net: dns optional`, `ok net: getaddrinfo null v4`, `ok net: getaddrinfo null v6`, `ok net: unsetenv path`, `ok net: getnameinfo short salen`
- `process` (Task 5): `ok process: fork wait`, `ok process: fork exit code`, `ok process: exec self`, `ok process: execvp enoent`, `ok process: pipe`, `ok process: dup2`, `ok process: dup2 same fd`, `ok process: system`, `ok process: popen`
- `termios` (Task 6): `ok termios: isatty`, `ok termios: tcgetattr enotty`, `ok termios: cfmakeraw`, `ok termios: tcgets real`
- `sync2` (Task 7): `ok sync2: sem init post wait`, `ok sync2: sem trywait`, `ok sync2: sem timedwait timeout`, `ok sync2: sem open close unlink`, `ok sync2: sem cross process`, `ok sync2: rwlock`, `ok sync2: barrier`, `ok sync2: atexit`
- `format` (Task 7): `ok format: %n`, `ok format: %hn`, `ok format: %hhn`, `ok format: %ln`, `ok format: %n snprintf truncation`

Full-only lines (never in the chroot set): `ok process: system`, `ok process: popen`, `ok sync2: sem open close unlink`, `ok sync2: sem cross process` (named semaphore needs `/dev/shm`, absent in chroot), `ok net: dns optional`.

- [ ] **Step 1: Dual sets.** In `check.py`: rename the selftest comparison to use `POSIX_SYMBOLS` (full) and `POSIX_SYMBOLS_CHROOT` (subset); the chroot run compares as a set against `POSIX_SYMBOLS_CHROOT` (today it compares against the union - keep set semantics, not byte-exact); add a mandatory non-chroot selftest run comparing against `POSIX_SYMBOLS` (x86-64 executed directly; aarch64 through `run.py`'s qemu prefix). Both sets initially contain only the existing groups.
- [ ] **Step 2: RED.** Add a `net` stub group to `posix_selftest.c` printing nothing and one placeholder line to `POSIX_SYMBOLS`; run `python3 test/freestanding/check.py --exe build/goose`; expected FAIL naming the missing line. Remove the placeholder within this task (the mechanism is proven).
- [ ] **Step 3: Headers.** Write the headers: constants (`AF_*, SOCK_*, MSG_*, SOL_*, SO_*`, `SHUT_*`), kernel-layout structs (`sockaddr`, `sockaddr_in{,6}`, `sockaddr_un`, `in_addr`, `in6_addr`, `iovec`, `msghdr` identical to kernel `user_msghdr`, `pollfd`, `fd_set` with `FD_SETSIZE 1024`, `timeval`, `timespec`, `termios` = 4x `tcflag_t`, `cc_t c_line`, `cc_t c_cc[19]`, `_Static_assert(sizeof == 36)`), `EAI_*`/`AI_*`/`NI_*` with pinned values, prototypes per design section 3. No `winsize` (no public `ioctl` in S7).
- [ ] **Step 4: Build.** `cmake --build build -j8` stays green; both `check.py` runs pass with the unchanged groups.
- [ ] **Step 5: Commit.** `libc: add the s7 posix headers and selftest skeleton`.

### Task 3: Sockets and multiplexing

**Files:**
- Create: `src/libgs_c/os/linux/net.c`
- Modify: `src/libgs_c/CMakeLists.txt` (wire `os/linux/net.c` into the host and aarch64-linux stage lists, following how `os/linux/file.c` is wired), `test/freestanding/check.py` (add the Task 3 `net` lines to both sets), `test/freestanding/posix_selftest.c` (net tests except the Task 4 lines)

**Interfaces:**
- Consumes: `__gs_syscall6`, Task 2 headers.
- Produces: `socket socketpair bind listen accept connect shutdown getsockname getpeername setsockopt getsockopt send recv sendto recvfrom sendmsg recvmsg poll ppoll select pselect htons htonl ntohs ntohl inet_pton inet_ntop`; `errno` set, `-1` on failure.

- [ ] **Step 1: RED.** Implement `ok net: socketpair`; `check.py --exe build/goose` FAILs (undefined `socketpair`).
- [ ] **Step 2: Implement.** Thin wrappers over the Task 1 numbers; `select` maps onto `pselect6` (recompute and store the remaining timeout on return - Linux modifies it; document the deviation from POSIX "unspecified" in a comment); `FD_*` macros in `sys/select.h`.
- [ ] **Step 3: GREEN tests.** `socketpair`, `udp sendto recvfrom` (loopback), `tcp loopback` (listen/accept/connect/echo/close), `setsockopt getsockopt` (`SO_REUSEADDR` round-trip), `poll` (POLLIN/POLLOUT on a socketpair), `select` (writable fd), `inet_pton_ntop` (v4/v6 round-trips, invalid inputs fail).
- [ ] **Step 4: EINTR probe.** Helper thread: `nanosleep` 50 ms then `kill(getpid(), SIGALRM)` (`alarm`/`ualarm` are not in the library and are not added); main thread blocks in `ppoll` on a socketpair with no data; assert `EINTR`.
- [ ] **Step 5: Gates + commit.** Both `check.py` runs PASS with the new `net` lines; `libc: add the posix socket layer`.

### Task 4: getaddrinfo, getnameinfo, resolver

**Files:**
- Create: `src/libgs_c/os/linux/resolver.c`
- Modify: `src/libgs_c/os/linux/env.c` (`setenv`, `unsetenv`), `src/libgs_c/CMakeLists.txt` (wire resolver.c), `test/freestanding/check.py` (add `getaddrinfo numeric/hosts`, `getnameinfo numeric` lines to both sets; `dns optional` to the full set only), `test/freestanding/posix_selftest.c`

**Interfaces:**
- Consumes: Task 3 sockets (UDP for DNS), Task 2 `netdb.h`.
- Produces: `getaddrinfo`, `freeaddrinfo`, `getnameinfo` per `netdb.h`; `setenv(const char *, const char *, int)` and `unsetenv(const char *)` in `env.c` (used by the tests, part of the POSIX surface).

- [ ] **Step 1: RED.** `getaddrinfo numeric` test FAILs (undefined `getaddrinfo`).
- [ ] **Step 2: Implement.** Per design 4.1: numeric -> `GS_LIBC_HOSTS_FILE` (or `/etc/hosts`) -> DNS over UDP with `GS_LIBC_RESOLV_FILE` (or `/etc/resolv.conf`); service `strtoul`-only, non-numeric -> `EAI_SERVICE`; `AI_ADDRCONFIG` = `socket(AF_INET/AF_INET6, SOCK_DGRAM)` + `connect()` to that family's loopback address (`127.0.0.1` / `::1`); success keeps the family, `ENETUNREACH`/`EADDRNOTAVAIL` drops it; CNAME chase limit 8, then `EAI_FAIL`; `getnameinfo` numeric only, `NI_NAMEREQD` without name -> `EAI_NONAME`; `EAI_SYSTEM` sets `errno`.
- [ ] **Step 3: DNS-optional contract.** The test prints `ok net: dns optional` only when `GS_LIBC_S7_DNS=1` is set in the environment AND the query succeeds; `check.py` expects the line in the full set only when `GS_LIBC_S7_DNS=1`. The resolver's total cost is bounded (2 attempts x 2 s per server), so the gate cannot hang.
- [ ] **Step 4: GREEN tests.** `getaddrinfo numeric`; `getaddrinfo hosts` (temp hosts file via `setenv`, then a negative lookup with `GS_LIBC_RESOLV_FILE` pointed at an empty temp file - no real DNS); `getnameinfo numeric` (v4/v6); `dns optional` (full run, opt-in).
- [ ] **Step 5: Hermeticity.** The chroot run passes without any read of the host's `/etc` (the chroot has none - the passing gate is the evidence).
- [ ] **Step 6: Gates + commit.** Both runs PASS; `libc: add getaddrinfo and the resolver`.

### Task 5: Processes - fork, exec, wait, pipe, dup2, system, popen

**Files:**
- Create: `src/libgs_c/arch/x86_64/fork.S`, `src/libgs_c/arch/aarch64/fork.S`
- Modify: `src/libgs_c/os/linux/process.c` (file already exists: getpid/getppid/sysconf/getentropy/getrlimit/rand - do not overwrite), `src/libgs_c/CMakeLists.txt` (wire the two `.S`), `test/freestanding/check.py` (add the `process` lines; `system`/`popen` full-only), `test/freestanding/posix_selftest.c`

**Interfaces:**
- Consumes: Task 1 trampoline prototypes; Task 2 `sys/wait.h`.
- Produces: `pid_t fork(void)` via `__gs_fork` (asm) + `__gs_fork_child(void)` (C hook, returns 0); `int execv/execl/execvp/execve(...)`; `pid_t waitpid(pid_t, int *, int)`, `pid_t wait(int *)`; `int pipe(int [2])` via `pipe2`; `int dup2(int, int)`; `int system(const char *)`; `FILE *popen(const char *, const char *)`, `int pclose(FILE *)`.

- [ ] **Step 1: RED.** `ok process: fork wait` FAILs to link (`undefined fork`).
- [ ] **Step 2: fork trampolines.** x86-64: `mov $56, %eax; mov $SIGCHLD, %edi; xor %esi,%esi; xor %edx,%edx; syscall`; child jumps to `__gs_fork_child` and returns 0. aarch64 wire format `(flags, stack, parent_tidptr, tls, child_tidptr)` - x0=SIGCHLD, the rest 0 (per S4 design 4.3 and `arch/aarch64/thread_start.S:17-19`; there is no fn/arg on arm64). The Task 1 SIGCHLD-delivery check covers the flags argument.
- [ ] **Step 3: exec family.** `execve` wrapper; `execv/execl` build argv; `execvp` walks `PATH`, remembers `EACCES` (returned if any component had it), returns -1; a failed exec inside a forked child calls `_exit(127)`.
- [ ] **Step 4: wait/pipe/dup2.** `wait4`-based `waitpid` with `WNOHANG`; status macros in `sys/wait.h`; `pipe2` wrapper; `dup2`: x86-64 `SYS_dup2`, aarch64 `SYS_dup3(oldfd, newfd, 0)`; early return when `oldfd == newfd` after validating `oldfd` with `fcntl(oldfd, F_GETFD)` (POSIX: return newfd, do not close).
- [ ] **Step 5: system/popen.** `/bin/sh -c` via fork+exec; `popen` validates the mode (`"r"`/`"w"`, else `EINVAL`), `pipe2(O_CLOEXEC)`, and records `{FILE *, pid}` in a static table (linear search); `pclose` waits for that exact pid (never `waitpid(-1)`), returns -1 with `ECHILD` for an unknown stream or a double `pclose`.
- [ ] **Step 6: GREEN tests.** `fork wait`, `fork exit code` (`_exit(42)` -> `WEXITSTATUS`), `exec self` (`execve(argv[0], ["...", "--selftest-child"])` per design 4.12), `execvp enoent`, `pipe` (write/read across fork), `dup2` (redirect fd 1 to a file, write, restore) and `dup2 same fd` (`dup2(5,5)` returns 5), `system` and `popen` (full run only).
- [ ] **Step 7: Gates + commit.** Both runs PASS including chroot; `libc: add fork exec and wait`.

### Task 6: Terminal - termios, isatty

**Files:**
- Create: `src/libgs_c/os/linux/termios.c`
- Modify: `src/libgs_c/CMakeLists.txt`, `test/freestanding/check.py` (add the `termios` lines; `tcgets real` full-only), `test/freestanding/posix_selftest.c`

**Interfaces:**
- Consumes: `SYS_ioctl`; ioctl requests per kernel `asm-generic/ioctls.h`: `TCGETS 0x5401, TCSETS 0x5402, TCSETSW 0x5403, TCSETSF 0x5404, TCSBRK 0x5409, TCXONC 0x540A, TCFLSH 0x540B` (0x5405-0x5408 are the TCGETS2 family - not used); `TIOCGWINSZ 0x5413` is not used (no public `ioctl`).
- Produces: `tcgetattr tcsetattr tcsendbreak tcdrain tcflush tcflow isatty cfmakeraw cfgetispeed cfsetispeed cfgetospeed cfsetospeed` (speeds work on `c_cflag & CBAUD`, constants `B0`-`B4000000` from `asm-generic/termbits.h`; `termios2`/`TCGETS2` are not used).

- [ ] **Step 1: RED.** `ok termios: isatty` FAILs to link.
- [ ] **Step 2: Implement.** `isatty` = `ioctl(fd, TCGETS)` succeeds; `cfmakeraw` is a pure function on the kernel-layout struct; the header's `_Static_assert(sizeof == 36)` pins the layout.
- [ ] **Step 3: GREEN tests.** `isatty` on a pipe fd returns 0 (fd 0's value is not asserted); `tcgetattr enotty` asserts `ENOTTY` on a socketpair fd, and `tcsendbreak/tcflow/tcflush` on that fd also fail with `ENOTTY` (the ioctl numbers are exercised); `cfmakeraw` asserts specific flags cleared/set; `tcgets real` (full run only): if `isatty(0)`, `tcgetattr(0)` succeeds and the struct is filled (sizeof already pinned).
- [ ] **Step 4: Gates + commit.** Both runs PASS; `libc: add termios and isatty`.

### Task 7: Semaphores, rwlocks, barriers, atexit, %n

**Files:**
- Create: `src/libgs_c/os/linux/sem.c`
- Modify: `src/libgs_c/thread/sync.c` (rwlock, barrier), `src/libgs_c/os/linux/syscalls.c` (the `exit()` at line 38 gains the atexit LIFO run before `fflush(NULL)`; `core/start.c` is touched only if `exit` is moved, which is not planned), `src/libgs_c/include/semaphore.h` (final layout), `src/libgs_c/stdio/printf.c` (`%n/%hn/%hhn/%ln` at the Task 1 anchor), `test/freestanding/check.py` (add `sync2` + `format` lines; the two named-sem lines full-only), `test/freestanding/posix_selftest.c`

**Interfaces:**
- Consumes: `SYS_futex` (202/98) with `FUTEX_WAIT 0, FUTEX_WAKE 1, FUTEX_WAIT_BITSET 9, FUTEX_CLOCK_REALTIME 256`; the existing mutex/cond idioms in `thread/sync.c`; the `exit` path in `os/linux/syscalls.c`.
- Produces: `sem_init sem_destroy sem_wait sem_trywait sem_timedwait sem_post sem_getvalue sem_open sem_close sem_unlink`; `pthread_rwlock_*` (writer-preference), `pthread_barrier_*`; `atexit`; `%n/%hn/%hhn/%ln`.
- Final `sem_t` layout (decided here, replacing the Task 2 placeholder): unnamed semaphores keep the words inline (`uint32_t value; uint32_t waiters;`); named semaphores carry a pointer to the `MAP_SHARED` block (`uint32_t *word; int fd; uint32_t *refcount;`) - the object must reference shared memory, not copy it; `sem_getvalue` returns `0 + value`, never negative (POSIX allows both - this one is fixed).

- [ ] **Step 1: RED.** `ok sync2: sem init post wait` FAILs to link (`undefined sem_init`).
- [ ] **Step 2: Unnamed semaphores.** futex word state machine; `sem_trywait` CAS; `sem_timedwait` on `FUTEX_WAIT_BITSET|FUTEX_CLOCK_REALTIME`; if the futex wake-up races a signal, the acquisition wins and the call returns success, not `EINTR` (design 4.11).
- [ ] **Step 3: Named semaphores.** `/dev/shm/sem.<name>`, `MAP_SHARED` header `{refcount, value, waiters}`, refcount maintained by `sem_open`/`sem_close`, `sem_unlink` defers removal until the last `sem_close`; all named-sem lines skip silently when `/dev/shm` is unavailable (full run only).
- [ ] **Step 4: rwlock + barrier.** futex state machines in `thread/sync.c`; writer-preference documented in a comment and pinned by the test (a pending writer blocks new readers).
- [ ] **Step 5: atexit.** Registration array `{fn, arg}` x32 + overflow list; `exit` (os/linux/syscalls.c:38) runs handlers LIFO before `fflush(NULL)` and `_exit`; the test registers three handlers and asserts the reverse order into a file.
- [ ] **Step 6: %n.** `%n/%hn/%hhn/%ln` store the running output count with the given width; under `snprintf` truncation the count keeps the format position (glibc-compatible), and the return value stays the untruncated length (Review Focus 5).
- [ ] **Step 7: Gates + commit.** Both runs PASS; `libc: add semaphores rwlocks and atexit`.

### Task 8: Docs and final regression

**Files:**
- Modify: `docs/command_line.md`, `docs/implementation.md`, `docs/testing.md`, `docs/design/freestanding_libgs_c.md` (stage table row S7; the section-6 deferred list shrinks to `locale`, `dlopen`, `aio`), `docs/design/freestanding_libgs_c_s7_posix.md` (status -> done)

**Interfaces:**
- Consumes: all previous tasks; the final PASS counts recorded in each task report.

- [ ] **Step 1: Docs.** Name the new surfaces, the resolver policy, the dual expected sets, the `select` timeout deviation, `sem_getvalue` semantics, and the still-deferred list (`locale`, `dlopen`, `aio`).
- [ ] **Step 2: Final gates.** `cmake --build build -j8`; `check.py --exe build/goose`; `check.py --target aarch64-linux --exe build/goose`; `check.py --target aarch64-none` (6 PASS); `check.py --target esp32-none` (6 PASS); `check.py --target riscv32-none` (7 PASS, ESP-IDF sourced); `targets_test.py` + `--check-git`; `gen_targets.py --check`; `libc_discover_test.py`; `harness_target_test.py`; `git diff --check`. Record the new PASS count (it grows from 134).
- [ ] **Step 3: Commit.** `docs: record the s7 posix surface`.

## Self-review notes

- Spec coverage: every design section-3 group maps to Task 3 (sockets/mux), 4 (resolver, setenv/unsetenv), 5 (processes), 6 (termios), 7 (sem/rwlock/barrier/atexit/%n); acceptance machinery is Task 2, docs are Task 8.
- Expected-set growth is per-task (C1 fix): each task adds only its own group's lines, so every commit's gates are green.
- The exact PASS number is deliberately not fixed in the plan; each task records its count and Task 8 pins the final one.
- Names used across tasks (`__gs_fork`, `__gs_fork_child`, ok-lines, `GS_LIBC_HOSTS_FILE`, `GS_LIBC_RESOLV_FILE`, `GS_LIBC_S7_DNS`) are each defined once, in the task that owns them.
