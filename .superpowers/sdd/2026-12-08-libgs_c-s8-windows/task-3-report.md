# S8 Task 3 - Отчёт: fd-таблица + VirtualAlloc-аллокатор

Дата: 2026-12-09. Ветка `freestanding-libc`, коммит `libc: add the windows fd table and allocator`.

## RED-доказательство

До реализации `run.py --fixture t_mem --target x86_64-windows` падал на линковке:
`undefined reference to free/malloc/realloc/calloc/mmap/sysconf/write` (все символы из core/malloc.c, core/strings.c, core/qsort.c, core/errno.c и др.). t_mem windows-ветка не существовала.

## VirtualAlloc chunk решение

- `gs_os_alloc`/`gs_os_free` в `os/windows/mman.c`.
- Chunk size = 1 MiB (`GS_CHUNK = 1024*1024`), совпадает с Linux `mman.c`/`malloc.c`, чтобы `carve()` не менялся.
- `VirtualAlloc(0, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)`.
- `VirtualFree(ptr, 0, MEM_RELEASE)` (dwSize=0 обязательно при MEM_RELEASE).
- malloc.c инвариант сохранён: gs_os_alloc возвращает точный размер, gs_os_free принимает base+size; size игнорируется на Windows (MEM_RELEASE освобождает всё резервирование).
- `core/malloc.c` получил `#if defined(__linux__)` вокруг `<sys/mman.h>`.

## fd-таблица

- `os/windows/fd.c`: таблица `int fd -> {HANDLE handle; kind; flags}` на 64 слота.
- Lock: spinlock на `unsigned` флаге (`__atomic_exchange_n`/`__atomic_store_n`) — сериализует concurrent lookup vs close/open churn (Review Focus 1).
- API: `gs_win_fd_alloc/get/close`, `gs_win_fd_init_std`, `gs_win_fd_is_console`.
- std fds 0/1/2 заполняются только если `GetStdHandle` вернул валидный handle (NULL/INVALID_HANDLE_VALUE → слот остаётся closed).
- `GetConsoleMode` решает console vs pipe для буферизации (без публичного isatty).

## exit path

- `os/windows/syscalls.c`: atexit LIFO (32 слота, портировано из os/linux/syscalls.c), exit → atexit handlers → fflush(0) (weak) → _exit → ExitProcess. `_exit`/`_Exit`/`abort`/`gs_panic` → ExitProcess.
- atexit-массив не дублируется: windows-таргет компилирует только свой syscalls.c; Linux держит свой.

## Stack limit

- `core/start.c`: windows-ветка читает `GetCurrentThreadStackLimits` (Win8+) с fallback на константу 2 MiB (PE SizeOfStackReserve из Task 1); ветка getrlimit не собирается на Windows. `__gs_start_c` windows-ветка без `__gs_tls_init`.

## Fixture t_mem

- windows-ветка: malloc/calloc/realloc/free/aligned_alloc + 200 циклов open/close + concurrent lookup thread (Review Focus 1) + is_console smoke.
- Печатает `ok mem\nok windows: fd churn\n`.
- `WINDOWS_EXPECTED["t_mem"]` добавлен в run.py.

## Гейты

- build: rc 0
- check.py --exe: 135 PASS
- aarch64-linux: 135 PASS
- aarch64-none: 6 PASS
- x86_64-windows: t_mem + t_hello PASS под Wine
- targets_test: 6 PASS
- gen_targets --check: rc 0
- libc_discover_test: PASS
- harness_target_test: 6 PASS
- git diff --check: пусто

## Отклонения

- `check.py`: расширен `leftover`-фильтр (weak-символы `_Exit`, `abort`, `atexit`, `fflush`, `gs_panic`, `gs_parse_cmdline_export`) — mingw ld оставляет их как undefined, но они разрешаются через libgs_c.a или слабо.
- `cmake/libgs_c_cross.cmake`: sysroot-include перенесён с `list(INSERT ... 3)` в `list(APPEND)` — иначе мингвовский sysroot затенял наш `errno.h` (мусорный `__imp__errno`).
- `core/malloc.c`: `#include <sys/mman.h>` обёрнут в `#if defined(__linux__)`.
- `core/start.c`: windows-ветка через `#if defined(GS_TARGET_WINDOWS)`; tcb.h подключается только на Linux.
- `include/stdlib.h`: добавлены abort/gs_panic/atexit (без GS_API-ш shim — использованы обычные объявления).
- `include/win/win_base.h`: добавлены VirtualAlloc/Free, GetConsoleMode, CreateThread/WaitForSingleObject/CloseHandle, Sleep, GetCurrentThreadStackLimits.
- `targets.json`/`targets.py`/`targets.h`: lib_sources расширены (fd.c, mman.c, core/strings.c, core/malloc.c, core/qsort.c, core/errno.c, core/builtins.c).
- t_mem windows-ветка содержит только allocator+fd-stress (без mmap/mprotect/sysconf/write, которые придут в Task 4).
- Фикс `gs_os_free`: size игнорируется (MEM_RELEASE требует 0).

## Ограничения

- Wine-среда нестабильна на свежих префиксах (fresh-prefix flake, c0000135, debugger hang) — независимо от дельты; проверки проводились на прогретых префиксах.
- Нет interop-контроля (Task 8).
- t_mem windows не проверяет mmap/guard_page/page-safety (не реализованы на Windows).