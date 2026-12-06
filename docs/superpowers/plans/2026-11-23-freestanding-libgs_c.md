# libgs_c: план реализации freestanding-библиотеки goose

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Собрать `libgs_c` и профиль `goose --freestanding`, при которых goose-программа с памятью, файловым вводом-выводом и потоками является статическим non-PIE бинарником без libc, CRT и libgcc и проходит герметичный запуск.

> **Статус:** исполнен 2026-11-24; отчёты в `.superpowers/sdd/2026-11-23-freestanding-libgs_c/`; закрыт; итоги сведены в дизайн §8 (S1-S3). Чекбоксы шагов не отмечены задним числом - фактическое состояние см. в отчётах задач.

**Architecture:** Своя POSIX-совместимая библиотека из двух слоёв: core (память, строки, форматирование, qsort, errno) и Linux-слой (syscalls, файлы, каталоги, время, сигналы, pthread). Свой crt0 инициализирует TLS по `PT_TLS`, свой TCB и `arch_prctl(ARCH_SET_FS)`. Runtime goose компилируется теми же freestanding-флагами против наших заголовков; сборка идёт gcc/clang с `-nostdlib -static -no-pie`. Профиль opt-in, hosted-режим не меняется.

**Tech Stack:** C11 и x86-64 asm для библиотеки, C++20 для компилятора, CMake, Python для тестового стенда, gcc/clang, Linux x86-64.

**Spec:** `docs/design/freestanding_libgs_c.md`

## Global Constraints

- Только Linux x86-64; ARM/aarch64, macOS и Windows - вне этого плана.
- Компилятор и линкер - gcc/clang; `-nostdlib -nostartfiles -static -no-pie -Wl,-e,_start -Wl,--build-id=none -Wl,--gc-sections`; без CRT, libc и libgcc.
- Флаги компиляции: `-ffreestanding -fno-builtin -fno-stack-protector -U_FORTIFY_SOURCE -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-unwind-tables -fcf-protection=none -fno-ident -ftls-model=local-exec -ffunction-sections -fdata-sections -ffp-contract=off`.
- Заголовки: `-nostdinc`, затем внутренний include каталог выбранного компилятора, затем `-isystem src/libgs_c/include`. Внутренний каталог драйвер получает один раз через `<cc> -print-file-name=include` и кэширует в `Toolchain`; CMake - через `execute_process(COMMAND ${CMAKE_C_COMPILER} -print-file-name=include OUTPUT_VARIABLE ...)`. Shell-подстановка в тексте команды не используется: её не раскрывает ни CMake, ни `RunProcess`.
- Свои заголовки и POSIX-имена; layout `FILE`, `pthread_t`, `struct stat`, `errno` - только наш. Двоичная совместимость с glibc запрещена.
- Runtime goose не патчится в v1; dynamic externs, `--shared`, `--standalone`, JIT и native-части пакетов в профиле запрещены.
- Контракт ошибок: каждая syscall-обёртка при `r < 0` пишет `errno = -r` и возвращает `-1` (`mmap` возвращает `MAP_FAILED`); успешный вызов `errno` не трогает; `readdir` не меняет `errno` в конце каталога. `EEXIST` 17, `EINTR` 4, `ENOENT` 2, `EBADF` 9, `ENOSYS` 38, `ETIMEDOUT` 110.
- Закреплённые значения x86-64: `SA_RESTORER` `0x04000000` (glibc его не объявляет), `sizeof(struct stat)` 144 и `st_size` на смещении 48, `AT_PAGESZ` 6, `MINSIGSTKSZ` 2048 (нижняя граница для нашего `SIGSTKSZ`).
- `GS_NEED_THREADS = 1`; TLS и pthread обязательны.
- Hosted-сборки и существующие тесты остаются зелёными; новый профиль только опцией.
- Все новые файлы и комментарии в коде - на английском; документация - на русском.
- Каждый коммит содержит только свою задачу и проходит её тесты.
- Любая задача, добавляющая `.c`/`.S`, добавляет файл в список источников цели `libgs_c` в `src/libgs_c/CMakeLists.txt`; `internal.h` - приватный (`-I src/libgs_c`), публичные заголовки остаются в `include/`.
- Задача, чья C-фикстура печатает проверяемый stdout, добавляет её `EXPECTED`-запись в `test/freestanding/run.py`.

## Review Focus

- TLS/TCB: первое обращение к `__thread` и `errno` до и после `arch_prctl`; ошибка здесь даёт SIGSEGV без диагностики.
- Возврат из обработчика сигнала: без `SA_RESTORER` ядро уходит на NULL; altstack и `raise` должны работать.
- Отсоединённые потоки: runtime не зовёт `pthread_join`, стек и TLS-блок обязаны освобождаться, иначе утечка 8 MiB на поток.
- stdio: `snprintf(NULL,0,...)`, `%.*s`, `%lld`, сброс буферов при выходе из `main`.
- Замыкание линковки runtime: неиспользуемые символы не должны протекать, `nm -u` пуст, маркеров glibc нет.

---

## Файловая структура

- `src/libgs_c/CMakeLists.txt` - цели `libgs_c`, `crt0`, `libgs_c-sym`.
- `src/libgs_c/include/` - публичные заголовки (POSIX-имена, наши типы).
- `src/libgs_c/core/` - malloc, строки, qsort, errno, спинлок.
- `src/libgs_c/stdio/` - `FILE`, файловые потоки, форматтер.
- `src/libgs_c/os/linux/` - syscalls, файлы, каталоги, время, окружение, сигналы.
- `src/libgs_c/thread/` - TLS/TCB, pthread, синхронизация, отложенное освобождение.
- `src/libgs_c/math/` - ядро математики.
- `src/libgs_c/arch/x86_64/` - `crt0.S`, `start.c`, `syscall.S`, `sigreturn.S`, `setjmp.S`, `thread_start.S`.
- `test/freestanding/` - `run.py`, `check.py`, C-фикстуры `t_*.c`, goose-приложения `t_app_*.goose`.
- `src/build.h`, `src/main.cpp`, `CMakeLists.txt` - профиль и пути.
- `test/run_tests.py`, `.github/workflows/ci.yml` - исключение и новая job.

## Task 1: Вертикальный срез - crt0, syscalls, write, exit

**Files:**
- Create: `src/libgs_c/CMakeLists.txt`
- Create: `src/libgs_c/include/unistd.h`
- Create: `src/libgs_c/include/sys/types.h`
- Create: `src/libgs_c/include/sys/syscall.h`
- Create: `src/libgs_c/include/stdlib.h` (пока только `exit`, `_Exit`, `_exit`)
- Create: `src/libgs_c/arch/x86_64/crt0.S`
- Create: `src/libgs_c/arch/x86_64/syscall.S`
- Create: `src/libgs_c/arch/x86_64/start.c`
- Create: `src/libgs_c/os/linux/syscalls.c`
- Create: `test/freestanding/t_hello.c`
- Create: `test/freestanding/run.py`
- Modify: `CMakeLists.txt` (добавить `add_subdirectory(src/libgs_c)` и путь к артефактам)

**Interfaces:**
- Consumes: ничего.
- Produces: `long __gs_syscall6(long n, long a1, long a2, long a3, long a4, long a5, long a6)`; `void __gs_start_c(int argc, char **argv, char **envp, unsigned long stack_top, unsigned long *auxv)`; `ssize_t write(int fd, const void *buf, size_t n)`; `void _exit(int code)`; `void _Exit(int code)`; `void exit(int code)`; `void pause(void)`; `long syscall(long n, ...)`; `extern char **environ`; `extern unsigned long *__gs_auxv`; `sys/syscall.h` с номерами x86-64, минимум `SYS_sched_getaffinity` (204); символ `_start`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <unistd.h>
int main(int argc, char **argv) {
    const char msg[] = "ok hello\n";
    (void)argc; (void)argv;
    return write(1, msg, sizeof msg - 1) == (int)(sizeof msg - 1) ? 0 : 2;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_hello`
Expected: FAIL, `run.py --fixture t_hello` сообщает, что нет `build/libgs_c.a` или `build/crt0.o`. Каркас `run.py` с режимом `--fixture` (сборка через `cc` и запуск) создаётся на этом же шаге, до первого прогона.

- [ ] **Step 3: Реализовать срез**

`crt0.S`: из начального `%rsp` взять `argc`, `argv`, `envp`, `auxv` (сразу за `envp`), выровнять стек на 16, вызвать `__gs_start_c`, затем `ud2`. `start.c`: сохранить `environ = envp` и `__gs_auxv`, вызвать `main(argc, argv)`, затем `exit`. `syscall.S`: один вход `__gs_syscall6` с номером в `%rdi` и аргументами по SysV. `syscalls.c`: `write` - syscall 1, `_exit`/`_Exit` и `exit` - `exit_group` (231); `exit` пока без flush; `pause` - syscall 34; variadic `syscall(long n, ...)` собирает до шести аргументов через `stdarg.h` и зовёт `__gs_syscall6`. `sys/syscall.h` содержит номера x86-64, минимум `SYS_sched_getaffinity` 204. Заголовки содержат `ssize_t`/`size_t` и прототипы. `start.c` объявляет `extern int main(int, char **);` и входит в архив `libgs_c.a`; `crt0.o` собирается только из `crt0.S`, поэтому `__gs_start_c` и `environ` попадают в манифест. `src/libgs_c/CMakeLists.txt` вызывает `enable_language(ASM)`, задаёт C11, `-nostdinc`, внутренний include каталог из `execute_process(COMMAND ... -print-file-name=include)`, `-isystem include` и флаги из Global Constraints; собирает `libgs_c.a` и `crt0.o` в `build/`. Цель `libgs_c-sym` объявлена `add_custom_target(... ALL)` и пишет манифест через `sh -c "nm -g --defined-only build/libgs_c.a | awk 'NF==3 && $2 ~ /^[A-Za-z]$/ {print $3}' | sort -u > build/libgs_c.sym"` (конвейер без `sh -c` не выполнится). В `CMakeLists.txt` `add_subdirectory(src/libgs_c)` только при `CMAKE_SYSTEM_NAME=Linux` и x86_64; иначе цели не создаются.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_hello --check-elf`
Expected: exit 0, stdout `ok hello`, ELF: нет `INTERP`, нет `NEEDED`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding CMakeLists.txt
git commit -m "libc: add crt0, syscalls and a freestanding hello"
```

## Task 2: Профиль `--freestanding` в драйвере

**Files:**
- Modify: `src/build.h` (поле `BuildOptions`, `CFlags`, `SystemLibs`, `Link`, ключ кэша runtime)
- Modify: `src/main.cpp` (разбор флага, `BuildOptions` init, `RuntimeObjectSource`, запреты)
- Modify: `CMakeLists.txt` (сгенерировать `GOOSE_LIBC_PATH`, `GOOSE_LIBC_CRT0`, `GOOSE_LIBC_INCLUDE`)
- Create: `test/freestanding/native_pkg/native_pkg.goose`, `test/freestanding/native_pkg/native.c`, `test/freestanding/native_pkg/CMakeLists.txt`, `test/freestanding/native_pkg/native_pkg.build` (`cmake_target = "native_pkg";`, без него у пакета нет native-части)
- Modify: `test/freestanding/run.py` (режим `--profile`)

**Interfaces:**
- Consumes: `_start`, `libgs_c.a`, `crt0.o` из Task 1.
- Produces: `bool BuildOptions::freestanding`; `bool FindGsLibc(string &archive, string &crt0, string &include)`; `SystemLibs()` пуст при профиле; `CFlags()` и `Link()` с freestanding-флагами, включая `-ffunction-sections -fdata-sections -Wl,--gc-sections`; профиль допустим только на Linux x86-64 с gcc/clang и только для команды `build`; при `freestanding` и непустом `nativersps` - код 1 и текст `freestanding cannot link a native package`; при непустом `CodeGen::DlLibs()` - код 1 и текст `freestanding cannot use dynamic externs`; ключ кэша runtime: `RuntimeVersion() + tc.id + "-" + (debug ? "debug" : "release") + "-fs" + hash(libgs_c.a + все src/libgs_c/include/**/*.h)`.

- [ ] **Step 1: Написать падающий тест**

```python
def profile_case(goose):
    p = make_probe("probe.goose")
    code, out = run([goose, "build", "--freestanding", "--dry-run", p])
    require(code == 0, out)
    for frag in ("-nostdlib", "-static", "-no-pie", "_start", "crt0.o", "libgs_c.a",
                 "-ffunction-sections", "-Wl,--gc-sections"):
        require(frag in out, f"missing {frag}:\n{out}")
    for bad in (["--shared"], ["--standalone"], ["--jit"]):
        code, out = run([goose, "build", "--freestanding", *bad, p])
        require(code == 1 and "freestanding" in out, out)
    code, out = run([goose, "run", "--freestanding", p])
    require(code == 1 and "freestanding" in out, out)
    native = make_program("native_probe.goose",
                          'import std;\n'
                          'import native_pkg from "./native_pkg";\n'
                          'fn main() { print(native_pkg::twice(21)); }\n')
    code, out = run([goose, "build", "--freestanding", "--dry-run", native])
    require(code == 1 and "freestanding cannot link a native package" in out, out)
    dyn = make_program("dyn_probe.goose",
                       'import std;\n'
                       'extern "dyn" { fn f() -> i32; }\n'
                       'fn main() { print(f()); }\n')
    make_sidecar("dyn_probe.build", 'dylibs = ["dyn=libnosuch.so"];\n')
    code, out = run([goose, "build", "--freestanding", "--dry-run", dyn])
    require(code == 1 and "freestanding cannot use dynamic externs" in out, out)
```

`--dry-run` важна: кодогенерация выполняется, но компиляция программы не запускается, поэтому проверка ловит именно запрет, а не ошибку сборки нативного пакета или отсутствие заголовков. `make_sidecar` пишет рядом с `dyn_probe.goose` файл `dyn_probe.build` с `dylibs = ["dyn=libnosuch.so"];`; блок `extern "dyn"` в программе делает `DlLibs()` непустым, и драйвер обязан отказать до компиляции.

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --profile`
Expected: FAIL: `goose` отвечает `unknown option: --freestanding` (режим `--profile` в `run.py` создаётся на этом же шаге).

- [ ] **Step 3: Реализовать профиль**

Добавить `bool freestanding = false;` в `BuildOptions` и в инициализацию `BuildOptions { ... }`. Разбор `--freestanding` до `BuildOptions`; принять флаг только для команды `build` и только на Linux x86-64 с C-бэкендом gcc/clang, иначе диагностика и код 1. В `SystemLibs()` вернуть пустой список. В `CFlags()` добавить флаги из Global Constraints, включая `-ffunction-sections -fdata-sections`. В `Link()` добавить `-nostdlib -nostartfiles -static -no-pie`, `-Wl,-e,_start`, `-Wl,--gc-sections`, `crt0.o`, `libgs_c.a`; путь к артефактам искать через `GOOSE_LIBC_PATH`/`GOOSE_LIBC_CRT0`/`GOOSE_LIBC_INCLUDE` и рядом с бинарником. `RuntimeObjectSource()` получает заголовки через `-isystem`. Если `nativersps` непуст при `freestanding`, вернуть ошибку "freestanding cannot link a native package". Ключ кэша runtime: `RuntimeVersion() + tc.id + "-" + (debug ? "debug" : "release") + "-fs" + hash(libgs_c.a + все src/libgs_c/include/**/*.h)`; `debug` сохраняется, иначе `--debug` получит объект, собранный с `-O2`. После кодогенерации проверить `cg.DlLibs()`: непустой список при `freestanding` - ошибка. Запреты: `--shared`, `--standalone`, `--jit`, native-части пакетов и dynamic externs при `freestanding` дают диагностику и код 1.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --profile`
Expected: PASS, фрагменты найдены, запреты срабатывают.

- [ ] **Step 5: Коммит**

```bash
git add src/build.h src/main.cpp CMakeLists.txt test/freestanding/run.py
git commit -m "build: add the freestanding profile"
```

## Task 3: TLS главного потока и errno

**Files:**
- Create: `src/libgs_c/thread/tls.c`
- Create: `src/libgs_c/thread/tcb.h`
- Create: `src/libgs_c/include/errno.h` (`errno`, `__errno_location`, `EEXIST` 17, `EINTR` 4, `ENOENT` 2, `EBADF` 9, `ENOSYS` 38, `ETIMEDOUT` 110)
- Create: `src/libgs_c/core/errno.c`
- Modify: `src/libgs_c/arch/x86_64/crt0.S`, `src/libgs_c/arch/x86_64/start.c`
- Modify: `src/libgs_c/os/linux/syscalls.c` (`write`, `pause`, `syscall()` set `errno = -r` once `errno.h` exists)
- Modify: `src/libgs_c/include/unistd.h` (`int pause(void)` per POSIX)
- Create: `src/libgs_c/internal.h` (prototypes for `__gs_syscall6`, `__gs_start_c`, `__gs_auxv`)
- Modify: `src/libgs_c/CMakeLists.txt` (`-I ${CMAKE_CURRENT_SOURCE_DIR}` для `internal.h`; добавить `thread/tls.c`, `core/errno.c` в источники `libgs_c`)
- Create: `test/freestanding/t_tls.c`
- Modify: `test/freestanding/run.py` (EXPECTED `t_tls`: `ok tls`)

**Interfaces:**
- Consumes: `__gs_syscall6`, mmap из Task 4 ещё нет - использовать syscall 9 напрямую.
- Produces: `int pause(void)` with `-1`/`EINTR`; `struct gs_tcb { struct gs_tcb *self; void *tls_block; unsigned long stack_lo, stack_hi; int ctid; }`; `struct gs_tls_image { const void *vaddr; unsigned long filesz, memsz, align; }`; `void *__gs_tls_init(unsigned long stack_top)`; `const struct gs_tls_image *__gs_tls_image(void)`; `void *__gs_tcb_self(void)`; `int *__errno_location(void)`; `__thread int __gs_errno` plus `#define errno (*__errno_location())`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <errno.h>
#include <unistd.h>
static __thread int a = 42;
static __thread int b;
extern void *__gs_tcb_self(void);
int main(void) {
    if (a != 42 || b != 0) return 1;
    a = 7; b = 9;
    if (!__gs_tcb_self()) return 2;
    errno = 3;
    if (*__errno_location() != 3) return 3;
    write(1, "ok tls\n", 7);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_tls`
Expected: FAIL, `__gs_tcb_self` не определён или падение на TLS.

- [ ] **Step 3: Реализовать TLS**

`syscalls.c` переводит `write`, `pause` и `syscall()` на общий `result()`: отрицательный результат ядра даёт `errno = -r` и `-1`; `pause` меняет подпись на `int` и возвращает `-1`/`EINTR`. `internal.h` объявляет `__gs_syscall6`, `__gs_start_c` и `__gs_auxv`, чтобы C-прототипы не расходились с ассемблером. `__gs_tls_init` находит `__ehdr_start`, проходит `PT_TLS`, резервирует `p_memsz`, выровненный по `p_align`, плюс TCB, копирует `p_filesz`, зануляет остаток, кладёт TCB сразу после блока, пишет `self` и `stack_hi = stack_top`, вызывает `arch_prctl(ARCH_SET_FS, tcb)`; дескриптор `PT_TLS` сохраняет в `gs_tls_image` для worker-потоков. Если `PT_TLS` нет или `p_memsz == 0`, TLS не инициализируется и `arch_prctl` не вызывается. После появления `errno` `t_hello` сам содержит `PT_TLS` (memsz 4), поэтому отсутствие сегмента проверяется отдельной пробой вне CI; ветка остаётся защитной. `__gs_tcb_self` читает `%fs:0`. `errno` в заголовке - макрос `(*__errno_location())`, а сама переменная `__thread int __gs_errno`; `__errno_location` возвращает её адрес. Так `errno = 3` в тесте и в glibc-совместимом коде одинаков. `_start` передаёт `stack_top` в `__gs_start_c`, тот первым делом зовёт `__gs_tls_init`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_tls`
Expected: exit 0, stdout `ok tls`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_tls.c
git commit -m "libc: initialize main-thread TLS and errno"
```

## Task 4: Аллокатор и строки

**Files:**
- Modify: `src/libgs_c/include/stdlib.h` (`malloc/calloc/realloc/free`; файл создан в Task 1)
- Create: `src/libgs_c/include/string.h`, `src/libgs_c/include/sys/mman.h`
- Create: `src/libgs_c/core/lock.h`
- Create: `src/libgs_c/core/malloc.c`
- Create: `src/libgs_c/core/strings.c`
- Create: `src/libgs_c/os/linux/mman.c`
- Create: `test/freestanding/t_mem.c`
- Modify: `test/freestanding/run.py` (EXPECTED `t_mem`: `ok mem`)

**Interfaces:**
- Consumes: syscalls, TLS не обязателен.
- Produces: `void *malloc(size_t)`, `void *calloc(size_t,size_t)`, `void *realloc(void*,size_t)`, `void free(void*)`; `memcpy/memmove/memset/memcmp/memchr`; `strlen/strcmp/strncmp/strcpy/strncpy/strcat/strchr/strrchr/strstr/strdup/strerror`; `mmap/munmap/mprotect/madvise`; `void *gs_os_alloc(size_t)`, `void gs_os_free(void*,size_t)`; `MAP_FAILED`, `PROT_*`, `MAP_*`, `MADV_*`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
int main(void) {
    void *p = malloc(24);
    if (!p || ((unsigned long)p & 15)) return 1;
    for (int i = 0; i < 24; i++) ((char *)p)[i] = 0;
    char *q = realloc(p, 64);
    if (!q) return 2;
    char *z = calloc(8, 8);
    if (!z || z[63] != 0) return 3;
    free(q); free(z);
    char b[32];
    memcpy(b, "abc", 4);
    if (strcmp(b, "abc") || strlen(b) != 3) return 4;
    memmove(b + 1, b, 4);
    if (strcmp(b, "aabc")) return 5;
    void *r = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (r == MAP_FAILED) return 6;
    *(int *)r = 7;
    if (mprotect(r, 4096, PROT_READ)) return 7;
    if (munmap(r, 4096)) return 8;
    write(1, "ok mem\n", 7);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_mem`
Expected: FAIL, `malloc` не определён.

- [ ] **Step 3: Реализовать память и строки**

Аллокатор: чанки по 1 MiB через `gs_os_alloc`, списки свободных блоков по классам, крупные блоки отдельным `mmap`, выравнивание 16, `calloc` с проверкой переполнения, `realloc` с копированием. Спинлок на `__atomic_exchange_n` в `lock.h`, без pthread. `os/linux/mman.c` реализует `mmap/munmap/mprotect/madvise` и хуки `gs_os_alloc/gs_os_free`; core не вызывает syscall напрямую. Строковые функции - по семантике POSIX. Компиляция с `-ffreestanding -fno-builtin`, чтобы компилятор не превращал тела в рекурсивные вызовы. В `t_mem.c` дополнительно проверить `mmap` 4 KiB с записью, `mprotect(PROT_READ)` и `munmap`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_mem`
Expected: exit 0, stdout `ok mem`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_mem.c
git commit -m "libc: add the allocator and string functions"
```

## Task 5: Файловый ввод-вывод

**Files:**
- Create: `src/libgs_c/include/fcntl.h`, `src/libgs_c/include/sys/stat.h`
- Modify: `src/libgs_c/include/unistd.h`
- Create: `src/libgs_c/os/linux/file.c`
- Create: `test/freestanding/t_file.c`

**Interfaces:**
- Consumes: `__gs_syscall6`.
- Produces: `open/openat/close/read/write/lseek/fstat/stat/lstat/mkdir/unlink/rename/rmdir/fsync/fchmod/fcntl/readlink`, `struct stat` в ядровом layout x86-64, `O_*`, `S_IS*`, `SEEK_SET/SEEK_CUR/SEEK_END`; `rename` объявляется в `unistd.h` для этого теста; POSIX объявляет его и в `stdio.h`, и Task 6 добавляет туда то же объявление.

- [ ] **Step 1: Написать падающий тест**

```c
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
static void errno_set(int v) { errno = v; }
static int errno_get(void) { return errno; }
int main(void) {
    int fd = open("t_file.tmp", O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0) return 1;
    if (write(fd, "abcd", 4) != 4) return 2;
    close(fd);
    fd = open("t_file.tmp", O_RDONLY);
    char b[8];
    if (read(fd, b, 8) != 4 || b[1] != 'b') return 3;
    if (lseek(fd, 0, SEEK_SET) != 0) return 4;
    close(fd);
    struct stat st;
    if (stat("t_file.tmp", &st) || st.st_size != 4) return 5;
    if (rename("t_file.tmp", "t_file.ren") || unlink("t_file.ren")) return 6;
    errno_set(0);
    if (open("t_file.missing", O_RDONLY) != -1 || errno_get() != 2) return 7;
    int bad = 99;
    if (write(bad, "x", 1) != -1 || errno_get() != 9) return 8;
    write(1, "ok file\n", 8);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_file`
Expected: FAIL, `open` не определён.

- [ ] **Step 3: Реализовать файловый слой**

Обёртки syscall: `openat` (257), `close` (3), `read` (0), `write` (1), `lseek` (8), `newfstatat` (262), `mkdirat` (258), `unlinkat` (263), `renameat` (264), `fsync` (74), `fchmod` (91), `readlinkat` (267). `stat`/`lstat`/`fstat` используют ядровый `struct stat`. `open` переводит `O_*` в `openat(AT_FDCWD)`. `fcntl` - через syscall 72, поддержать `F_DUPFD` и `F_GETFL`. Каждая обёртка при `r < 0` пишет `errno = -r` и возвращает `-1` (контракт из Global Constraints); `stat`/`lstat`/`fstat` дают `EFAULT`/`ENOENT` как ядро, а не сырой код. В тесте `errno_set`/`errno_get` - тонкие хелперы теста над `errno`, чтобы не зависеть от макроса.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_file`
Expected: exit 0, stdout `ok file`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_file.c
git commit -m "libc: add file I/O"
```

## Task 6: stdio - FILE, потоки и базовый вывод

**Files:**
- Create: `src/libgs_c/include/stdio.h`
- Create: `src/libgs_c/stdio/file.c`
- Modify: `src/libgs_c/os/linux/syscalls.c` (exit со сбросом)
- Create: `test/freestanding/t_stdio.c`

**Interfaces:**
- Consumes: `open/read/write/close/lseek` (Task 5), `malloc/free` (Task 4).
- Produces: `typedef struct gs_file FILE`; `extern FILE *stdin, *stdout, *stderr`; `fopen/fdopen/fclose/fread/fwrite/fflush/ferror/fputc/fputs/setvbuf/flockfile/funlockfile/getc_unlocked`; `_IONBF`, `EOF`; `void exit(int)` со `fflush(NULL)`; повторное объявление `int rename(const char *, const char *)` по POSIX.

- [ ] **Step 1: Написать падающий тест**

```c
#include <stdio.h>
int main(void) {
    FILE *f = fopen("t_stdio.tmp", "w");
    if (!f) return 1;
    if (fputs("line\n", f) == EOF || fputc('x', f) != 'x') return 2;
    if (fclose(f) != 0) return 3;
    f = fopen("t_stdio.tmp", "r");
    char b[16];
    if (fread(b, 1, 6, f) != 6 || b[0] != 'l') return 4;
    if (ferror(f)) return 5;
    fclose(f);
    FILE *o = fopen("t_stdio.tmp2", "w");
    if (!o) return 6;
    if (setvbuf(o, 0, _IONBF, 0)) return 7;
    flockfile(o);
    if (fwrite("zz", 1, 2, o) != 2) { funlockfile(o); return 8; }
    funlockfile(o);
    fclose(o);
    FILE *w = fopen("t_stdio.tmp3", "wb");
    if (!w) return 9;
    if (fwrite("bin", 1, 3, w) != 3) return 10;
    fclose(w);
    FILE *r = fopen("t_stdio.tmp3", "rb");
    if (!r) return 11;
    char bb[4] = {0};
    if (fread(bb, 1, 3, r) != 3 || bb[0] != 'b') return 12;
    fclose(r);
    FILE *a = fopen("t_stdio.tmp3", "ab");
    if (!a) return 13;
    if (fwrite("!", 1, 1, a) != 1) return 14;
    fclose(a);
    fputs("ok stdio\n", stdout);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_stdio`
Expected: FAIL, `fopen` не определён.

- [ ] **Step 3: Реализовать stdio**

`FILE` хранит fd, флаги, буфер, длину, позицию и спинлок. `stdout`/`stderr` по умолчанию небуферизованы, `stdin` буферизуется по требованию. `fread/fwrite` работают блоками, `fflush` сбрасывает буфер, `setvbuf(_IONBF)` отключает буфер. `exit` вызывает `fflush(NULL)` и затем `exit_group`. `flockfile`/`funlockfile` берут замок потока рекурсивно: `FILE` хранит владельца и счётчик захватов, `fread`/`fwrite` блокируют только когда владелец не этот поток, иначе тест с `flockfile` вокруг `fwrite` зависнет на собственном замке. `fopen` принимает режимы `r/w/a`, `+` и необязательный `b` (`rb`, `wb`, `ab`), который на Linux ничего не меняет; runtime открывает файлы именно так. `getc_unlocked` читает из буфера без блокировки.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_stdio`
Expected: exit 0, stdout `ok stdio`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_stdio.c
git commit -m "libc: add stdio streams"
```

## Task 7: Форматтер printf

**Files:**
- Create: `src/libgs_c/stdio/printf.c`
- Modify: `src/libgs_c/include/stdio.h`
- Create: `test/freestanding/t_printf.c`

**Interfaces:**
- Consumes: `FILE`, `fwrite`, `stdout` (Task 6).
- Produces: `int printf(const char*,...)`; `int fprintf(FILE*,const char*,...)`; `int snprintf(char*,size_t,const char*,...)`; `int vsnprintf(char*,size_t,const char*,va_list)`; `int vfprintf(FILE*,const char*,va_list)`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <stdio.h>
#include <string.h>
int main(void) {
    char b[128];
    snprintf(b, sizeof b, "%d %u %x %o %c %s", -7, 7u, 0x2au, 36u, 'z', "q");
    if (strcmp(b, "-7 7 2a 44 z q")) return 1;
    snprintf(b, sizeof b, "%lld %llu %ld", -9000000000LL, 9000000000ULL, 123456789L);
    if (strcmp(b, "-9000000000 9000000000 123456789")) return 2;
    snprintf(b, sizeof b, "%.*s", 3, "abcdef");
    if (strcmp(b, "abc")) return 3;
    if (snprintf(0, 0, "%s", "abc") != 3) return 4;
    snprintf(b, sizeof b, "%.2f", 3.14159);
    if (strcmp(b, "3.14")) return 5;
    snprintf(b, sizeof b, "%+06d|%8.3f", 42, 3.14159);
    if (strcmp(b, "+00042|   3.142")) return 6;
    snprintf(b, sizeof b, "%p", (void *)0x1234);
    if (strcmp(b, "0x1234")) return 7;
    snprintf(b, sizeof b, "%e", 1000.0);
    if (strcmp(b, "1.000000e+03")) return 8;
    printf("ok printf\n");
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_printf`
Expected: FAIL, `snprintf` не определён.

- [ ] **Step 3: Реализовать форматтер**

Разбор флагов `-+ #0`, ширины, точности и `*`, длины `h/hh/l/ll/z`. Конверсии `%d %i %u %x %X %o %c %s %p %f %e %g`; `%n` не поддерживать. Целые - делением; float - через масштабирование и округление, базовая точность. Собственный вывод не должен зависеть от libc; проверить, что `nm -u` не содержит `snprintf`/`__*_chk`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_printf`
Expected: exit 0, stdout `ok printf`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_printf.c
git commit -m "libc: add the printf formatter"
```

## Task 8: Каталоги и qsort

**Files:**
- Create: `src/libgs_c/include/dirent.h`
- Modify: `src/libgs_c/include/stdlib.h` (`qsort`)
- Create: `src/libgs_c/os/linux/dir.c`
- Create: `src/libgs_c/core/qsort.c`
- Create: `test/freestanding/t_dir.c`

**Interfaces:**
- Consumes: `openat/open/mkdir/read/close` (Task 5), `malloc/free` (Task 4).
- Produces: `DIR*`, `struct dirent`, `opendir/readdir/closedir`; `void qsort(void*,size_t,size_t,int(*)(const void*,const void*))`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int cmp(const void *a, const void *b) {
    return *(const int*)a - *(const int*)b;
}
int main(void) {
    mkdir("t_dir.d", 0755);
    int fd = open("t_dir.d/a", O_CREAT | O_WRONLY, 0644);
    if (fd < 0) return 1;
    close(fd);
    DIR *d = opendir("t_dir.d");
    if (!d) return 2;
    int seen = 0;
    struct dirent *e;
    while ((e = readdir(d))) if (!strcmp(e->d_name, "a")) seen = 1;
    closedir(d);
    if (!seen) return 3;
    int v[5] = {3, 1, 4, 2, 0};
    qsort(v, 5, sizeof v[0], cmp);
    if (v[0] != 0 || v[4] != 4) return 4;
    write(1, "ok dir\n", 7);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_dir`
Expected: FAIL, `opendir` не определён.

- [ ] **Step 3: Реализовать каталоги и qsort**

`opendir` открывает `openat(AT_FDCWD, path, O_RDONLY|O_DIRECTORY)`, `readdir` вызывает `getdents64` (217) и возвращает все записи, включая `.` и `..`; фильтрация - на вызывающем. `qsort` - quicksort с медианой из трёх и вставками на малых отрезках.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_dir`
Expected: exit 0, stdout `ok dir`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_dir.c
git commit -m "libc: add directory iteration and qsort"
```

## Task 9: Время, окружение и процесс

**Files:**
- Create: `src/libgs_c/include/time.h`, `src/libgs_c/include/sys/resource.h`, `src/libgs_c/include/sys/random.h`, `src/libgs_c/include/sched.h`
- Modify: `src/libgs_c/include/stdlib.h`, `src/libgs_c/include/unistd.h` (`getpid`, `getppid`, `sysconf`, `environ`), `src/libgs_c/os/linux/syscalls.c`
- Create: `src/libgs_c/os/linux/time.c`, `env.c`, `process.c`
- Create: `test/freestanding/t_time.c`

**Interfaces:**
- Consumes: `__gs_syscall6`, `environ` из crt0.
- Produces: `clock_gettime`, `nanosleep`, `time`; `getpid`, `getppid`; `extern char **environ`, `getenv`; `sysconf(_SC_PAGESIZE,_SC_NPROCESSORS_ONLN)`; `sched_yield`; `getentropy`; `getrlimit(RLIMIT_STACK)`; `rand/srand`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <stdlib.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
int main(void) {
    struct timespec a, b;
    if (clock_gettime(CLOCK_MONOTONIC, &a)) return 1;
    nanosleep(&(struct timespec){0, 10000000}, 0);
    if (clock_gettime(CLOCK_MONOTONIC, &b)) return 2;
    if (b.tv_nsec == a.tv_nsec && b.tv_sec == a.tv_sec) return 3;
    if (getpid() <= 0) return 4;
    if (!getenv("GS_TEST_ENV")) return 5;
    if (sysconf(_SC_PAGESIZE) < 4096) return 6;
    unsigned char r[16];
    if (getentropy(r, sizeof r)) return 7;
    srand(1);
    int x = rand();
    srand(1);
    if (rand() != x) return 8;
    struct rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl)) return 9;
    write(1, "ok time\n", 8);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `GS_TEST_ENV=1 python3 test/freestanding/run.py --fixture t_time`
Expected: FAIL, `clock_gettime` не определён.

- [ ] **Step 3: Реализовать слой**

`clock_gettime` - syscall 228, `nanosleep` - 35, `time` - 201 (или через `clock_gettime`), `getpid` - 39, `getppid` - 110, `getentropy` - `getrandom` (318), `getrlimit` - 97. `sysconf(_SC_PAGESIZE)` берёт `AT_PAGESZ` из auxv, сохранённого crt0 (Task 1), иначе 4096; `_SC_NPROCESSORS_ONLN` - `sched_getaffinity` (204). `rand` - LCG, `srand` задаёт состояние. `environ` сохраняет crt0 (Task 1).

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `GS_TEST_ENV=1 python3 test/freestanding/run.py --fixture t_time`
Expected: exit 0, stdout `ok time`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_time.c
git commit -m "libc: add time, environment and process calls"
```

## Task 10: Сигналы и setjmp

**Files:**
- Create: `src/libgs_c/include/signal.h`, `src/libgs_c/include/setjmp.h`
- Create: `src/libgs_c/arch/x86_64/sigreturn.S`, `setjmp.S`
- Create: `src/libgs_c/os/linux/signal.c`
- Create: `test/freestanding/t_signal.c`

**Interfaces:**
- Consumes: syscalls, TLS/errno.
- Produces: `sigaction`, `sigaltstack`, `raise`, `kill`, `sigemptyset`, `sigaddset`, `sigprocmask`, `sigset_t`, `siginfo_t`, `stack_t`, `SA_SIGINFO`, `SA_ONSTACK`, `SA_RESTORER`, `SIGSTKSZ`; `jmp_buf`, `setjmp`, `_setjmp`, `longjmp`, `_longjmp`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <setjmp.h>
#include <signal.h>
#include <unistd.h>
static volatile int hit;
static char alt[8192];
static void on_usr1(int sig) {
    (void)sig;
    char local = 0;
    hit = &local >= alt && &local < alt + sizeof alt ? 1 : 2;
}
int main(void) {
    stack_t old;
    if (sigaltstack(0, &old) || !(old.ss_flags & SS_DISABLE)) return 1;
    stack_t ss = { .ss_sp = alt, .ss_size = sizeof alt, .ss_flags = 0 };
    if (sigaltstack(&ss, 0)) return 2;
    struct sigaction sa;
    for (unsigned i = 0; i < sizeof sa; i++) ((char *)&sa)[i] = 0;
    sa.sa_handler = on_usr1;
    sa.sa_flags = SA_ONSTACK;
    sa.sa_restorer = (void *)0xdead;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGUSR1, &sa, 0)) return 3;
    if (raise(SIGUSR1) || hit != 1) return 4;
    static jmp_buf jb;
    if (!_setjmp(jb)) _longjmp(jb, 1);
    write(1, "ok signal\n", 10);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_signal`
Expected: FAIL, `sigaction` не определён.

- [ ] **Step 3: Реализовать сигналы**

`rt_sigaction` (13) с ядровым `struct sigaction`; `sigaction` всегда ставит `SA_RESTORER` `0x04000000` и свой `__gs_restore_rt` из `sigreturn.S` (`mov $15,%rax; syscall`), а `sa_restorer` входной структуры игнорирует. `rt_sigprocmask` (14), `sigaltstack` (131) с запросом текущего значения (`sigaltstack(0, &ss)`, `SS_DISABLE`), `kill` (62), `raise` через `tgkill`. `setjmp.S` сохраняет `rbx, rbp, r12-r15, rsp, rip`; `_setjmp`/`_longjmp` без маски сигналов. `setjmp` и `longjmp` не могут быть C-обёртками над `_setjmp`: `setjmp` сохранил бы кадр самой обёртки, и `longjmp` вернулся бы в мёртвый кадр. Они объявляются макросами `#define setjmp(env) _setjmp(env)` и `#define longjmp(env, v) _longjmp(env, v)` в `setjmp.h`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_signal`
Expected: exit 0, stdout `ok signal`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_signal.c
git commit -m "libc: add signals and setjmp"
```

## Task 11: pthread - создание, TLS, join, detached

**Files:**
- Create: `src/libgs_c/include/pthread.h`
- Create: `src/libgs_c/thread/pthread.c`
- Create: `src/libgs_c/thread/deferred.c`
- Create: `src/libgs_c/arch/x86_64/thread_start.S`
- Modify: `src/libgs_c/thread/tcb.h`
- Modify: `src/libgs_c/thread/tls.c`
- Create: `test/freestanding/t_thread.c`

**Interfaces:**
- Consumes: TLS/TCB, mmap, malloc, syscalls.
- Produces: `pthread_t` (указатель на TCB), `pthread_attr_t`, `pthread_create/join/detach/self/equal/exit`, `pthread_attr_init/destroy/setdetachstate/setstacksize/getstacksize`, `size_t __gs_deferred_count(void)` (число записей, ожидающих освобождения), `size_t __gs_deferred_total(void)` (кумулятивное число постановок), `void __gs_deferred_drain(void)`; прототипы обоих `__gs_deferred_*` объявлены в `pthread.h`. В TCB добавляется поле `void *result`. `long __gs_thread_start(void *(*fn)(void *), void *arg, void *tcb, int flags)` - единственный вход в asm-обёртку потока.

- [ ] **Step 1: Написать падающий тест**

```c
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
static __thread int mine;
static int done;
static void *work(void *arg) {
    mine = (int)(long)arg;
    return (void *)(long)(mine * 2);
}
static void *detached_work(void *arg) {
    (void)arg;
    __atomic_fetch_add(&done, 1, __ATOMIC_SEQ_CST);
    return 0;
}
int main(void) {
    pthread_t t[32];
    for (long i = 0; i < 8; i++)
        if (pthread_create(&t[i], 0, work, (void *)i)) return 1;
    for (long i = 0; i < 8; i++) {
        void *r = 0;
        if (pthread_join(t[i], &r) || (long)r != i * 2) return 2;
    }
    pthread_attr_t da;
    pthread_attr_init(&da);
    pthread_attr_setdetachstate(&da, PTHREAD_CREATE_DETACHED);
    for (int i = 0; i < 32; i++)
        if (pthread_create(&t[i], &da, detached_work, 0)) return 3;
    /* done растёт в теле, а запись в список - уже в pthread_exit, поэтому
       ждём кумулятивное число постановок, а не count: иначе последний
       воркер может не успеть положить запись, и тест флейкует. */
    for (int spins = 0; __gs_deferred_total() < 32 && spins < 200000; spins++) sched_yield();
    if (__gs_deferred_total() < 32) return 4;
    __gs_deferred_drain();
    if (__gs_deferred_count() != 0) return 5;
    pthread_attr_destroy(&da);
    write(1, "ok thread\n", 10);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_thread`
Expected: FAIL, `pthread_create` не определён.

- [ ] **Step 3: Реализовать pthread**

`pthread_create`: `mmap` стек 8 MiB плюс guard `PROT_NONE`, `mmap` TCB плюс TLS-блок, копия исходного образа `.tdata` из `gs_tls_image`, затем вызов `__gs_thread_start` из `thread_start.S`. `clone` - сырой syscall: он возвращается и в родителе, и в ребёнке в одной точке после `syscall`, поэтому вызвать C-функцию потока прямо из `pthread_create` нельзя. `thread_start.S` сохраняет `fn` и `arg`, делает syscall 56 с флагами `CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD|CLONE_SYSVSEM|CLONE_SETTLS|CLONE_CHILD_SETTID|CLONE_CHILD_CLEARTID`; в ребёнке (`rax == 0`) выставляет `rsp` по SysV ABI, вызывает `fn(arg)`, результат кладёт в `TCB->result` и вызывает `pthread_exit`; в родителе возвращает tid. Поток завершается syscall 60 (`exit`), а не 231 (`exit_group`), иначе он убьёт весь процесс.

`ctid` содержит tid всё время жизни потока: `CLONE_CHILD_SETTID` пишет его при старте, `CLONE_CHILD_CLEARTID` обнуляет при выходе. Если бы был только `CLEARTID`, слово оставалось бы нулём и `join` вернулся бы до старта потока; запись tid родителем после `clone` гонялась бы с очень быстрым выходом ребёнка. `join` ждёт futex, пока `ctid != 0`, затем забирает `TCB->result` и освобождает стек и TCB joinable-потока. `detach` помечает поток detached; detached-поток перед завершением кладёт стек и TCB в список отложенного освобождения, который разбирается в `pthread_create` и `pthread_exit`; `__gs_deferred_total` считает постановки, `__gs_deferred_count` - неразобранные записи. `self` читает `fs:0`. TCB worker-потока сразу заполняет `stack_lo/stack_hi` границами mmap-блока.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_thread`
Expected: exit 0, stdout `ok thread`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_thread.c
git commit -m "libc: add pthread create, join and TLS"
```

## Task 12: Синхронизация

**Files:**
- Modify: `src/libgs_c/include/pthread.h`
- Modify: `src/libgs_c/thread/tcb.h`
- Modify: `src/libgs_c/thread/tls.c`
- Create: `src/libgs_c/thread/sync.c`
- Create: `test/freestanding/t_sync.c`

**Interfaces:**
- Consumes: futex, TCB, pthread core, `clock_gettime` (Task 9).
- Produces: `pthread_mutex_t`, `pthread_cond_t`, `PTHREAD_MUTEX_INITIALIZER`, `PTHREAD_COND_INITIALIZER`; `mutex_init/destroy/lock/trylock/unlock`; `cond_init/destroy/wait/timedwait/signal/broadcast`; `condattr_init/setclock/destroy`; `pthread_once`; `pthread_key_create/get/set/delete`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <pthread.h>
#include <time.h>
#include <unistd.h>
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t c = PTHREAD_COND_INITIALIZER;
static int counter, ready;
static void *bump(void *arg) {
    (void)arg;
    pthread_mutex_lock(&m);
    counter++;
    ready = 1;
    pthread_cond_signal(&c);
    pthread_mutex_unlock(&m);
    return 0;
}
int main(void) {
    pthread_t t;
    if (pthread_create(&t, 0, bump, 0)) return 1;
    pthread_mutex_lock(&m);
    while (!ready) pthread_cond_wait(&c, &m);
    pthread_mutex_unlock(&m);
    pthread_join(t, 0);
    if (counter != 1) return 2;
    /* Отдельная cond с явно заданными часами: иначе реализация с
       REALTIME по умолчанию и монотонным дедлайном истекает сразу,
       и тест проходит при неверной семантике. */
    pthread_cond_t mc;
    pthread_condattr_t ca;
    if (pthread_condattr_init(&ca)) return 3;
    if (pthread_condattr_setclock(&ca, CLOCK_MONOTONIC)) return 4;
    if (pthread_cond_init(&mc, &ca)) return 5;
    pthread_condattr_destroy(&ca);
    struct timespec t0, ts;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    ts = t0;
    ts.tv_nsec += 10000000;
    if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
    pthread_mutex_lock(&m);
    int rc = pthread_cond_timedwait(&mc, &m, &ts);
    struct timespec t1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    pthread_mutex_unlock(&m);
    if (rc != 110) return 6;
    long waited = (t1.tv_sec - t0.tv_sec) * 1000000000L + (t1.tv_nsec - t0.tv_nsec);
    if (waited < 5000000L || waited > 100000000L) return 7;
    pthread_cond_destroy(&mc);
    write(1, "ok sync\n", 8);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_sync`
Expected: FAIL, `pthread_mutex_lock` не определён.

- [ ] **Step 3: Реализовать синхронизацию**

Мьютекс: 32-битное futex-слово, `lock` - CAS, `unlock` - обмен и `FUTEX_WAKE`. Cond: счётчик последовательности и число ожидающих; `signal` будит одного, `broadcast` всех, `wait` добавляет ожидающего и `FUTEX_WAIT` на счётчике; `timedwait` - `FUTEX_WAIT_BITSET` с абсолютным временем: по умолчанию часы `CLOCK_REALTIME` и флаг `FUTEX_CLOCK_REALTIME`, а `pthread_condattr_setclock` переключает на `CLOCK_MONOTONIC` без этого флага; по таймауту вернуть `ETIMEDOUT` (110). `once` - атомарное состояние. Ключи TLS - массив указателей в TCB, `key_create` выдаёт индекс с деструктором.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_sync`
Expected: exit 0, stdout `ok sync`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_sync.c
git commit -m "libc: add mutexes, condvars and pthread keys"
```

## Task 13: Атрибуты стека для runtime

**Files:**
- Create: `src/libgs_c/thread/stackattr.c`
- Modify: `src/libgs_c/include/pthread.h`
- Modify: `src/libgs_c/arch/x86_64/start.c`
- Modify: `src/libgs_c/thread/pthread.c` (границы стека worker-потока в TCB)
- Create: `test/freestanding/t_stackattr.c`

**Interfaces:**
- Consumes: TCB, pthread core, `getrlimit`.
- Produces: `pthread_getattr_np(pthread_t, pthread_attr_t*)`, `pthread_attr_getstack(const pthread_attr_t*, void**, size_t*)`.

- [ ] **Step 1: Написать падающий тест**

```c
#include <pthread.h>
#include <stddef.h>
#include <unistd.h>
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t open = PTHREAD_COND_INITIALIZER;
static int go;
static void *waiter(void *arg) {
    (void)arg;
    pthread_mutex_lock(&gate);
    go = 1;
    pthread_cond_signal(&open);
    pthread_mutex_unlock(&gate);
    return 0;
}
int main(void) {
    pthread_attr_t a;
    void *lo = 0;
    size_t size = 0;
    if (pthread_getattr_np(pthread_self(), &a)) return 1;
    if (pthread_attr_getstack(&a, &lo, &size)) return 2;
    if (!lo || size < 4096) return 3;
    pthread_attr_destroy(&a);
    /* Runtime зовёт pthread_getattr_np и в worker-потоках, поэтому
       границы стека worker'а тоже обязаны быть заполнены. */
    pthread_t w;
    if (pthread_create(&w, 0, waiter, 0)) return 4;
    pthread_mutex_lock(&gate);
    while (!go) pthread_cond_wait(&open, &gate);
    pthread_mutex_unlock(&gate);
    if (pthread_getattr_np(w, &a)) return 5;
    lo = 0; size = 0;
    if (pthread_attr_getstack(&a, &lo, &size)) return 6;
    if (!lo || size < 4096) return 7;
    pthread_attr_destroy(&a);
    if (pthread_join(w, 0)) return 8;
    write(1, "ok stackattr\n", 13);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_stackattr`
Expected: FAIL, `pthread_getattr_np` не определён.

- [ ] **Step 3: Реализовать атрибуты**

TCB хранит `stack_lo` и `stack_hi`. Для главного потока crt0 записывает `hi = stack_top`, `lo = hi - min(RLIMIT_STACK, 8 MiB)`; для worker - границы mmap-блока. `pthread_getattr_np` заполняет attr этими значениями, `attr_getstack` возвращает `lo` и `hi - lo`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_stackattr`
Expected: exit 0, stdout `ok stackattr`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_stackattr.c
git commit -m "libc: add pthread stack attributes"
```

## Task 14: Ядро математики

**Files:**
- Create: `src/libgs_c/include/math.h`
- Create: `src/libgs_c/math/core.c`
- Create: `test/freestanding/t_math.c`

**Interfaces:**
- Produces: `fabs/fabsf`, `copysign/copysignf`, `floor/floorf`, `ceil/ceilf`, `trunc/truncf`, `round/roundf`, `fmod/fmodf`, `sqrt/sqrtf`, `fma/fmaf`, `frexp/frexp`, `ldexp/ldexp`, `isinf`, `isnan`, `INFINITY`, `NAN`. Объявления transcendental-функций из `runtime_ext.h` присутствуют в `math.h`, реализации - этап S3.

- [ ] **Step 1: Написать падающий тест**

```c
#include <math.h>
#include <unistd.h>
int main(void) {
    if (fabs(-2.5) != 2.5 || fabsf(-2.5f) != 2.5f) return 1;
    if (floor(2.9) != 2.0 || ceil(2.1) != 3.0 || trunc(-2.9) != -2.0) return 2;
    if (round(2.5) != 3.0 || copysign(2.0, -1.0) != -2.0) return 3;
    if (fmod(7.0, 3.0) != 1.0 || fmodf(7.0f, 3.0f) != 1.0f) return 4;
    if (sqrt(9.0) != 3.0 || sqrtf(9.0f) != 3.0f) return 5;
    if (fma(2.0, 3.0, 4.0) != 10.0) return 6;
    double m; int e;
    if (frexp(8.0, &e) != 0.5 || e != 4) return 7;
    if (ldexp(0.5, 4) != 8.0) return 8;
    if (!isinf(1.0 / 0.0) || !isnan(0.0 / 0.0) || !isnan(NAN)) return 9;
    write(1, "ok math\n", 8);
    return 0;
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --fixture t_math`
Expected: FAIL, `math.h` нет или `sqrt` не определён.

- [ ] **Step 3: Реализовать ядро**

`fabs/copysign/floor/ceil/trunc/round` - битовые операции над `double`/`float` без вызовов libm. `sqrt/sqrtf` - инструкции `sqrtsd`/`sqrtss` через inline asm. `fma/fmaf` - `vfmadd` при наличии FMA (проверка CPUID), иначе программная реализация с документированной погрешностью; корректное одинарное округление на всех путях - этап S3. `fmod` - цикл вычитания по частному. `frexp/ldexp` - манипуляция экспонентой. `isinf/isnan` - проверка битов. `-ffp-contract=off`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --fixture t_math`
Expected: exit 0, stdout `ok math`.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/t_math.c
git commit -m "libc: add the math core"
```

## Task 15: Компиляция runtime против libgs_c

**Files:**
- Modify: `test/freestanding/run.py` (режим `--compile-runtime`)
- Modify: `src/libgs_c/include/*` по мере нехватки объявлений
- Create: `src/libgs_c/include/dlfcn.h`
- Create: `src/libgs_c/os/linux/dlfcn.c` (заглушки `dlopen/dlsym/dlerror` с `RTLD_*`)

**Interfaces:**
- Consumes: все заголовки и символы Task 1-14.
- Produces: успешная компиляция `goose --emit-runtime` с freestanding-флагами; список `nm -u` без glibc-специфичных имён; `dlopen`/`dlsym`/`dlerror` возвращают ошибку и не тянут libdl.

- [ ] **Step 1: Написать падающий тест**

```python
def compile_runtime_case(goose, cc, include, workdir):
    src = workdir / "runtime.c"
    run([goose, "--emit-runtime", src])
    obj = workdir / "runtime.o"
    run([cc, *FREESTANDING_CFLAGS, "-nostdinc",
         "-isystem", gcc_include(cc), "-isystem", include,
         "-c", src, "-o", obj])
    syms = run(["nm", "-u", obj])[1]
    for bad in ("__libc_start_main", "__tls_get_addr", "__uflow", "__stack_chk_fail",
                "__popcountdi2", "__popcountsi2", "__udivti3", "__umodti3"):
        require(bad not in syms, f"{bad} in runtime object")
```

Тест прогоняется дважды: с `-O2` и с `-O0` (debug-профиль), потому что libgcc-хелперы появляются только при `-O0`.

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --compile-runtime`
Expected: FAIL: нет `dlfcn.h` (и, возможно, отдельных объявлений), либо в объекте есть glibc-имена или libgcc-хелперы (`__popcountdi2` при `-O0`).

- [ ] **Step 3: Довести заголовки**

Добавить `dlfcn.h` (заглушки `dlopen/dlsym/dlerror` с `RTLD_*`); `sys/mman.h` (Task 4), `sys/syscall.h` (Task 1), `math.h` (Task 14), `dirent.h` (Task 8), `setjmp.h` (Task 10), `sys/random.h` (Task 9) уже существуют. Реализовать `__popcountdi2` и `__popcountsi2` в `libgs_c`: при `-O0` gcc не встраивает `__builtin_popcountll`, и без этих символов debug-сборка программы с `popcount` не слинкуется. Никаких `__*_chk` и glibc-внутренних макросов. Если runtime использует GNU-расширение, реализовать его в libgs_c, а не патчить runtime.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --compile-runtime`
Expected: PASS, объект собран, запрещённых имён нет.

- [ ] **Step 5: Коммит**

```bash
git add src/libgs_c test/freestanding/run.py
git commit -m "libc: compile the goose runtime freestanding"
```

## Task 16: Линковка runtime и goose-приложение с памятью и I/O

**Files:**
- Create: `test/freestanding/t_app_io.goose`
- Modify: `test/freestanding/run.py` (режим `--goose-apps`)
- Modify: `src/libgs_c` по результатам линковки

**Interfaces:**
- Consumes: собранный runtime, `libgs_c.a`, `crt0.o`, профиль Task 2.
- Produces: `goose build --freestanding t_app_io.goose`; статический бинарник; вывод `ok app-io`.

- [ ] **Step 1: Написать падающий тест**

```goose
import std;
import os;
fn main() {
    var data: u8[>..] = [];
    data.append("hi");
    if !write_file("t_app_io.tmp", data) { write_stdout("FAIL write\n"); exit(1); }
    var back: u8[>..] = [];
    if !read_file("t_app_io.tmp", back) || back.len != 2 { write_stdout("FAIL read\n"); exit(1); }
    if !delete_file("t_app_io.tmp") { write_stdout("FAIL delete\n"); exit(1); }
    write_stdout("ok app-io\n");
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --goose-apps`
Expected: FAIL, линковка не находит символы libgs_c или runtime. Это интеграционный шаг: если линковка уже сходится, тест проходит сразу, и это нормально - шаг проверяет связку, а не новую функцию.

- [ ] **Step 3: Довести линковку**

Линковать `crt0.o`, объект программы, runtime-объект, `libgs_c.a`; проверить, что в командной строке есть `-Wl,--gc-sections`, а объект программы и runtime собраны с `-ffunction-sections`. При нехватке символов добавить реализацию или убедиться, что недостижимое удаляется. Проверить порядок архивов и отсутствие системных `-lm/-pthread/-ldl`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --goose-apps --check-elf`
Expected: exit 0, stdout `ok app-io`, ELF-проверки проходят.

- [ ] **Step 5: Коммит**

```bash
git add test/freestanding src/libgs_c
git commit -m "libc: link the runtime into a freestanding goose app"
```

## Task 17: Goose-приложение с потоками

**Files:**
- Create: `test/freestanding/t_app_threads.goose`
- Modify: `test/freestanding/run.py` (второе приложение)

**Interfaces:**
- Consumes: `thread_spawn/thread_wait`, pthread и TLS из Task 11-13.
- Produces: goose-приложение, которое запускает воркеров, ждёт их и печатает `ok app-threads`.

- [ ] **Step 1: Написать падающий тест**

```goose
import std;
import os;
struct Job { n: i32 }
struct Result { sum: i32 }
thread_fn worker() {
    loop {
        let j = qget<Job>();
        guard j.n >= 0 else { break; }
        var acc: i32 = 0;
        for i in 0..j.n { acc += i; }
        qput(Result { sum: acc });
    }
}
fn main() {
    qput(Job { n: 10 });
    qput(Job { n: 20 });
    qput(Job { n: -1 });
    qput(Job { n: -1 });
    let a = thread_spawn(worker);
    let b = thread_spawn(worker);
    if !thread_wait(a) || !thread_wait(b) { write_stdout("FAIL threads\n"); exit(1); }
    let r1 = qget<Result>();
    let r2 = qget<Result>();
    let ok = (r1.sum == 45 && r2.sum == 190) || (r1.sum == 190 && r2.sum == 45);
    if !ok { write_stdout("FAIL results\n"); exit(1); }
    write_stdout("ok app-threads\n");
}
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --goose-apps --fixture t_app_threads`
Expected: FAIL на линковке или на TLS worker-потока.

- [ ] **Step 3: Довести потоки**

Проверить `pthread_create` из runtime, TLS worker-потоков, `thread_wait` и освобождение отсоединённых стеков. Исправить найденные расхождения в libgs_c, не в runtime.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --goose-apps --fixture t_app_threads --check-elf`
Expected: exit 0, stdout `ok app-threads`, ELF-проверки.

- [ ] **Step 5: Коммит**

```bash
git add test/freestanding
git commit -m "libc: run goose threads freestanding"
```

## Task 18: Приёмка и CI

**Files:**
- Create: `test/freestanding/check.py`
- Create: `test/freestanding/t_stack_reserve.goose` (goose-фикстура с массивом 80 KB)
- Modify: `test/run_tests.py:1528` (исключить `freestanding`)
- Modify: `.github/workflows/ci.yml` (Linux-job `freestanding`)
- Modify: `test/freestanding/run.py` (флаг `--chroot`, `--manifest`)

**Interfaces:**
- Consumes: артефакты Task 1-17, `libgs_c.sym`.
- Produces: `python3 test/freestanding/check.py --exe build/goose`; CI-job, который падает на любой регрессии.

- [ ] **Step 1: Написать падающий тест**

```python
def hermetic_case(prog, manifest, expected):
    require(statically_linked(prog))
    require(no_dynamic_symbols(prog))
    require(no_glibc_markers(prog))
    got = defined_symbols(prog)
    extra = got - set(load(manifest))
    extra = {s for s in extra
             if s not in {"_start", "main", "__bss_start", "_edata", "_end", "environ"}
             and not s.startswith("gs_")
             and not s.endswith("_g")}
    require(not extra, f"symbols not from libgs_c: {extra}")
    require(run_in_chroot(prog, only=prog).stdout == expected)
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/check.py --exe build/goose`
Expected: FAIL: скелет `check.py` создан на этом же шаге и сообщает, что остаток символов не пуст или фикстура `t_stack_reserve` ещё не собрана.

- [ ] **Step 3: Реализовать приёмку**

`check.py` проверяет артефакты и запускает всё:

- `file` (statically linked), `readelf -l` (нет `INTERP`), `readelf -d` (нет `NEEDED`), `readelf -h` (`Type: EXEC`, не `DYN`), `readelf -SW` (нет `.plt`/`.rela.plt`), `nm -D` (no symbols, rc 0), `ldd` (not a dynamic executable, rc 1, текст в stderr), `nm -u` (пусто).
- Манифест: `nm -g --defined-only` по программе минус `libgs_c.sym` минус `_start`, `main`, `environ`, `*_g` программы, `gs_*` runtime и линкерные `__bss_start/_edata/_end`; остаток обязан быть пустым. `start.c` входит в `libgs_c.a`, поэтому `__gs_start_c` и `environ` уже в манифесте; исключение `environ` остаётся на случай иной раскладки.
- Маркеры: `__libc_start_main`, `_dl_`, `__tls_get_addr`, `GLIBC_` - пусто.
- `goose build --freestanding --dry-run` даёт ровно одно вхождение `-nostdlib` и оба `-ffunction-sections`/`-Wl,--gc-sections`.
- Chroot через `unshare -r -m -p -f` с fallback на sudo `chroot`; внутри нет `/proc` и `/dev`, поэтому тесты не вызывают `resource_dir`, а random идёт через `getrandom`. `strace -f -e trace=openat,execve` разбирается по PID: после `execve("/prog")` у этого PID нет успешного `openat` с путём `^/(lib|usr/lib)`; открытия самого `chroot` до `execve` не считаются.
- `t_stack_reserve.goose`:

```goose
import std;
fn main() {
    var big: u8[80000] = [0; 80000];
    big[0] = 1;
    big[79999] = 2;
    var sum: i64 = 0;
    for i in 0..big.len { sum += big[i]; }
    print(sum);
}
```

Массив 80 KB живёт на data stack, поэтому `--stack-reserve` влияет именно на него. Сборка `--stack-reserve 64K` под `ulimit -v 256M` даёт код 1 и строку `data stack overflow ... past the 64 KB reserved for it`; сборка без флага под тем же лимитом даёт код 0. `--stack-reserve 300T` отвергается CLI (rc 1), `-DGS_STACK_RESERVE=281474976710657` даёт `#error` на компиляции.
- `check.py` вызывает `run.py` для всех `t_*.c` и обоих goose-приложений.
- В `test/run_tests.py:1528` добавить `"freestanding"` в tuple; в `ci.yml` job `freestanding` на ubuntu ставит `strace`, собирает `libgs_c`, `t_app_io`, `t_app_threads` и запускает `check.py`.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/check.py --exe build/goose`
Expected: PASS, оба приложения и все C-фикстуры проходят герметичную проверку.

- [ ] **Step 5: Коммит**

```bash
git add test/freestanding test/run_tests.py .github/workflows/ci.yml
git commit -m "ci: add the freestanding acceptance job"
```

## Task 19: Доставка и документация профиля

**Files:**
- Modify: `scripts/package_release.py` (копировать `libgs_c.a`, `crt0.o`, `src/libgs_c/include/` в `out/libgs_c/`)
- Modify: `docs/command_line.md` (флаг, требования, ограничения)
- Modify: `docs/implementation.md` (профиль и libgs_c)
- Modify: `docs/testing.md` (job и check.py)
- Modify: `docs/design/freestanding_libgs_c.md` (статус и ссылки на реализацию)
- Modify: `test/freestanding/run.py` (режим `--docs`)

**Interfaces:**
- Consumes: реализованный профиль.
- Produces: релизный набор, в котором `goose --freestanding build` находит `libgs_c.a`, `crt0.o` и заголовки рядом с компилятором; документация, по которой пользователь может собрать freestanding-программу без чтения кода.

- [ ] **Step 1: Написать падающий тест**

```python
def docs_case(package_dir):
    text = read("docs/command_line.md")
    require("--freestanding" in text)
    require("libgs_c" in text)
    for name in ("libgs_c.a", "crt0.o"):
        require((Path(package_dir) / "libgs_c" / name).exists(), name)
    require((Path(package_dir) / "libgs_c" / "include" / "stdio.h").exists())
    # Компилятор обязан найти артефакты без GOOSE_LIBC_*: рядом с бинарником.
    env = {k: v for k, v in os.environ.items() if not k.startswith("GOOSE_LIBC_")}
    code, out = run([str(Path(package_dir) / "goose"), "build", "--freestanding",
                     "--dry-run", probe], env=env)
    require(code == 0, out)
    archive = extract_archive_path(out)
    require(str(archive).startswith(str(package_dir)), f"{archive} not in package")
```

- [ ] **Step 2: Убедиться, что тест падает**

Run: `python3 test/freestanding/run.py --docs`
Expected: FAIL: режим `--docs` создан на этом же шаге; документация без `--freestanding`, а в релизном наборе нет `libgs_c/`.

- [ ] **Step 3: Доставить артефакты и описать профиль**

`scripts/package_release.py` копирует `libgs_c.a`, `crt0.o` и `src/libgs_c/include/` в `out/libgs_c/` рядом с `goose`; компилятор ищет их по `GOOSE_LIBC_PATH`/`GOOSE_LIBC_CRT0`/`GOOSE_LIBC_INCLUDE`, затем в `exedir/`, `exedir/libgs_c/` и на три уровня выше, как stdlib. `install()` в CMake не добавляем: релизный набор собирается `package_release.py`, а дизайн требует только его. В `command_line.md`: что делает флаг, какие платформы, какие ограничения (без `--shared`, JIT, dynamic externs, native-пакетов), как проверить независимость. В `implementation.md`: два слоя библиотеки, crt0/TLS, pthread. В `testing.md`: `check.py` и CI-job. В дизайне обновить статус.

- [ ] **Step 4: Убедиться, что тест проходит**

Run: `python3 test/freestanding/run.py --docs --package DIR`
Expected: PASS, артефакты и документация на месте.

- [ ] **Step 5: Коммит**

```bash
git add docs scripts/package_release.py test/freestanding/run.py
git commit -m "docs: describe and ship the freestanding profile"
```

## Self-Review

- Покрытие спецификации: задачи 1-19 покрывают S1-S2 дизайна; S3 (полный POSIX, transcendental-математика, ARM) - отдельные планы. Приёмка - Task 18, доставка и документация - Task 19.
- Все шаги имеют проверяемый результат; каждый коммит содержит одну задачу.
- Интерфейсы Task 1-13 используются последующими задачами; имена совпадают, включая `__gs_thread_start`, `__gs_tls_image`, `__gs_deferred_total`, `gs_os_alloc`, `SA_RESTORER`.
- Review Focus покрыт тестами: TLS без `PT_TLS` и с ним (Task 3), TLS worker и `ctid` (Task 11), altstack и возврат из обработчика (Task 10), отсоединённые потоки и кумулятивный счётчик (Task 11), stdio с `flockfile`/режимами `b`/сбросом при выходе (Task 6), замыкание линковки и libgcc-хелперы (Task 15, 18).
