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
## Fix round 1 (2026-12-09)

Ответ на `task-3-review.md` (C1, I1-I3, M1-M8). База правок - `11ab0ab4`, ветка `freestanding-libc`.

### RED-доказательства до правки

- C1: компиляция `test/freestanding/t_mem.c` для x86_64-linux с `-Wall` дала 14 предупреждений `defined but not used` (`memcpy_sweep`, `memmove_sweep`, `memmove_overlap_sweep`, `memset_sweep`, `memcmp_sweep`, `memchr_sweep`, `strlen_sweep`, `memcmp_positions`, `memchr_positions`, `guard_page`, `large_sweep`, `alloc_mixed_stress`, `alloc_size_edges`, `alloc_realloc_classes`).
- I2: мутационная проверка ревью (`bad=83191`, exit 20) приложена к ревью; в этой правке фикстура получила собственный валидирующий lookup-поток (см. ниже).

### Правки по находкам

- **C1.** В `t_mem.c` выделена общая функция `common_main()` с 14 вызовами sweeps (коды 7..20), ее вызывают обе ветки `main`. `guard_page()` (единственная mmap-зависимая проверка) под `#if defined(__linux__)` и вызывается только в Linux-ветке; mmap/mprotect/munmap-проба осталась в Linux `main`. После правки `-Wall` для x86_64-linux: 0 предупреждений `defined but not used` (две несвязанные прежние: `fork` builtin из `unistd.h` и `-Walloc-size-larger-than` на `calloc` в `alloc_size_edges`).
- **I1.** Выбран вариант "убрать windows-ветку": `core/start.c` содержит только Linux-ветку `main_stack_size`/`__gs_start_c`; в шапке файла документировано, что stack-limit переезжает в Task 4 (PE `SizeOfStackReserve` 32 MiB через `-Wl,--stack,0x2000000`, 2 MiB - PE-дефолт; либо `GetCurrentThreadStackLimits`). `GetCurrentThreadStackLimits` в `win/win_base.h` исправлен на настоящую ABI: `void WINAPI GetCurrentThreadStackLimits(ULONG_PTR *low_limit, ULONG_PTR *high_limit)`, `typedef size_t ULONG_PTR`, структура `GS_STACK_LIMITS` удалена. Предупреждения `implicit exit` и `main_stack_size unused` ушли вместе с веткой (Linux-ветка `stdlib.h` уже подключает).
- **I2.** Lookup-поток валидирует инвариант: если `gs_win_fd_get` вернул 0, то kind - `GS_WIN_FD_FILE` или `GS_WIN_FD_STD`, handle не 0 и не `INVALID_HANDLE_VALUE`, flags == 0; нарушения копятся в `gs_win_fd_bad`. Поток ждет флага `churn_go` (спин), главный поток ставит его перед churn; churn идет до `churn_stop`, после join при `bad != 0` - выход с кодом 24. Мутант (лок вырезан + `Sleep(2)` между обнулением handle и kind в close, библиотека x86_64-windows пересобрана): `run.py --fixture t_mem` -> `FAIL: t_mem exited 24`, stdout пуст. На чистом дереве - PASS.
- **I3.** В `common_main` добавлены: `calloc(8, 8)` с проверкой всех 64 байт на 0 (не только `z[63]`), проверка выравнивания `(uintptr_t)p & 15` для malloc-блока, и large-путь `malloc(512 KiB + 1)` (порог `GS_CHUNK/2` в `malloc.c:61`) с записью/чтением и `free` (не-chunk base для `gs_os_free`).
- **M1.** `gs_win_fd_next` удален полностью (переменная, чтение в alloc, обновления в alloc/close).
- **M2.** `gs_win_fd_init_std` пишет таблицу под тем же локом.
- **M3.** `void abort(void) __attribute__((noreturn))` добавлен в `include/stdlib.h`; `gs_panic` - в `src/libgs_c/internal.h`, не в публичный заголовок: `src/runtime/runtime.h:219` объявляет `GS_API GS_NORETURN void gs_panic`, а `GS_API` по умолчанию `static` (`runtime.h:173`), из-за чего объявление в `stdlib.h` ломало `--compile-runtime` (`static declaration of 'gs_panic' follows non-static declaration` в `rt_divu.c`); перенос в `internal.h` устранил конфликт. `syscalls.c` теперь подключает `<stdlib.h>`.
- **M4.** В `check.py` на месте `leftover`-фильтра добавлен TODO со ссылкой на ревью (M4): для t_mem в Task 8 нужен symbol-aware фильтр/`--no-gc-sections`; сам фильтр не переделывался.
- **M5.** `GS_CHUNK` в `mman.c` удален; комментарий теперь указывает, что размер чанка задает `malloc.c` (1 MiB), а Windows granularity 64 KiB - делитель.
- **M6.** Завершающие переводы строки добавлены в `fd.c`, `mman.c`, `syscalls.c`, `core/start.c`; лишняя пустая строка в `stdlib.h` убрана; стухший комментарий "Task 7 implements atexit" исправлен на "Task 5 implements system"; противоречие "2 MiB default" снято вместе с windows-веткой `start.c`, факт про 32 MiB перенесен в шапку файла.
- **M7.** `CreateThread` с `th == NULL` -> `return 21` (падение, не вырождение в однопоточный прогон); барьер старта - спин на `churn_go`.
- **M8.** `enum gs_win_fd_kind` (`GS_WIN_FD_CLOSED/FILE/SOCKET/STD`) перенесён в `win/win_base.h`; `fd.c` и фикстура используют имена, не число 1.

### Дополнительный дефект, найденный гейтом (не из ревью)

- `src/libgs_c/core/malloc.c:floor_log2`: `sizeof(size_t)*8 - __builtin_clzl((unsigned long)value)`. На LLP64 (x86_64-windows) `unsigned long` 32-битный, `clzl` считает только младшую половину, и для `malloc(24)` экспонента выходила 37 вместо 5: класс-индекс 33 в 9-элементном `gs_bins`, `total = 0x20_00000020`, `gs_bump` уезжал за `gs_end`, второй malloc писал по адресу `-1` (page fault). Дефект есть и на базе `11ab0ab4` (проверено: тот же `p6`-пробник, собранный с библиотекой из worktree базы, падает так же; старый t_mem проходил из-за везения с OOB-чтением `gs_bins[33]`). Исправлено на `__builtin_clzll((unsigned long long)value)` с `sizeof(unsigned long long)`: это ширина `size_t` и на LP64, и на LLP64; Linux/aarch64-поведение не меняется.
- Сопутствующее окружение: `/tmp` был заполнен брошенными `gs-wineprefix-*` (по 768 MiB) от зависших wineboot/rundll32 (stale с 01:09); убраны, wine-серверы убиты. После чистки Wine-прогоны стабильны; первый `check.py --target x86_64-windows` упал по 60-секундному таймауту на холодном префиксе (известный fresh-prefix flake), повтор - PASS.

### Гейты (последовательно, финальное дерево)

- `cmake --build build -j8`: rc 0, предупреждений нет; для t_mem `defined but not used` - 0 (было 14).
- `check.py --exe build/goose`: 135 PASS, 0 FAIL.
- `check.py --target aarch64-linux`: 135 PASS.
- `check.py --target aarch64-none`: 6 PASS.
- `check.py --target x86_64-windows`: PASS (архив emutls + t_hello PE32+ console под Wine); первый прогон - таймаут холодного префикса, повтор PASS.
- `run.py --fixture t_mem --target x86_64-windows`: PASS дважды подряд (17 с), stdout `ok mem\nok windows: fd churn\n`.
- `run.py --fixture t_hello --target x86_64-windows`: PASS.
- `targets_test.py`: 8 PASS.
- `gen_targets.py --check`: rc 0.
- `libc_discover_test.py`: PASS.
- `harness_target_test.py`: PASS.
- `git diff --check`: пусто.
- Мутация fd.c (без лока + `Sleep(2)` в close): t_mem -> exit 24 (фикстура с зубами); после отката и пересборки - PASS.

### Остаточные ограничения

- Windows-ветка `__gs_start_c` и stack-limit - в Task 4 (решение документировано в `core/start.c`).
- `check_pe` для t_mem по-прежнему не включен (M4, Task 8); фильтр оставлен с TODO.
- Wine-флейки свежих префиксов (таймаут первого прогона) не относятся к дельте.
